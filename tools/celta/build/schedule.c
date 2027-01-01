#include "bridge.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  BuildDriver* api;
  pthread_mutex_t lock;
  pthread_cond_t changed;
  size_t remaining;
  size_t linking;
  size_t* pending;
  size_t* users;
  size_t* offsets;
  size_t* ready;
  size_t count;
  int failure;
} Schedule;

static bool earlier(BuildJob* jobs, size_t a, size_t b) {
  int left = jobs[a].kind == Object ? 2 : jobs[a].kind != Link;
  int right = jobs[b].kind == Object ? 2 : jobs[b].kind != Link;
  if (left != right) {
    return left < right;
  }

  if (jobs[a].priority != jobs[b].priority) {
    return jobs[a].priority < jobs[b].priority;
  }

  return a < b;
}

static void enqueue(Schedule* s, size_t id) {
  size_t at = s.count++;

  while (at && earlier(s.api.jobs, id, s.ready[at - 1])) {
    s.ready[at] = s.ready[at - 1];
    --at;
  }

  s.ready[at] = id;
}

static void worker(void* opaque, unsigned number) {
  Schedule* s = opaque;
  BuildDriver* api = s.api;

  pthread_mutex_lock(&s.lock);
  while (s.remaining && !s.failure) {
    if (!s.count) {
      pthread_cond_wait(&s.changed, &s.lock);
      continue;
    }

    // Keep compiling while links compete for the same generic instances and ThinLTO workers.
    size_t at = 0;

    if (s.linking) {
      while (at < s.count && api.jobs[s.ready[at]].kind == Link) {
        ++at;
      }

      if (at == s.count) {
        at = 0;
      }
    }

    size_t i = s.ready[at];
    bool link = api.jobs[i].kind == Link;

    s.linking += link;
    --s.count;
    memmove(s.ready + at, s.ready + at + 1, (s.count - at) * sizeof(size_t));
    pthread_mutex_unlock(&s.lock);
    int status = 0;

    if (api.jobs[i].kind != Group && !api.current(api.driver, i)) {
      status = api.run(api.driver, i, number);
    }

    pthread_mutex_lock(&s.lock);
    s.linking -= link;
    if (status) {
      if (!s.failure) {
        s.failure = status;
      }
    } else {
      --s.remaining;
      for (size_t j = s.offsets[i]; j < s.offsets[i + 1]; ++j) {
        size_t user = s.users[j];
        if (!--s.pending[user]) {
          enqueue(s, user);
        }
      }
    }

    pthread_cond_broadcast(&s.changed);
  }

  pthread_mutex_unlock(&s.lock);
}

typedef struct {
  size_t id;
  size_t count;
  const char* path;
} Root;

static int bigger(const void* left, const void* right) {
  const Root* a = left;
  const Root* b = right;
  if (a.count != b.count) {
    return a.count > b.count ? -1 : 1;
  }

  return strcmp(a.path, b.path);
}

static size_t visit(BuildJob* jobs, size_t id, size_t rank) {
  BuildJob* job = &jobs[id];
  if (job.priority <= rank) {
    return 0;
  }

  job.priority = rank;
  size_t count = 1;

  for (size_t i = 0; i < job.count; ++i) {
    count += visit(jobs, job.inputs[i], rank);
  }

  return count;
}

static bool check(BuildJob* jobs, size_t i, unsigned char* state) {
  if (state[i] == 2) {
    return true;
  }

  if (state[i]) {
    fprintf(stderr, "celta: cycle: %s", jobs[i].path);
    return false;
  }

  state[i] = 1;
  for (size_t j = 0; j < jobs[i].count; ++j) {
    size_t dep = jobs[i].inputs[j];
    if (!check(jobs, dep, state)) {
      fprintf(stderr, " <- %s", jobs[i].path);
      return false;
    }
  }

  state[i] = 2;
  return true;
}

static void select_job(BuildJob* jobs, size_t i) {
  if (jobs[i].selected == 2) {
    return;
  }

  jobs[i].selected = 2;
  for (size_t j = 0; j < jobs[i].count; ++j) {
    select_job(jobs, jobs[i].inputs[j]);
  }
}

int celta_schedule(BuildDriver* driver) {
  if (driver.version != CELTA_PLAN_VERSION || driver.size != sizeof(BuildDriver)) {
    fprintf(stderr, "celta: incompatible build engine\n");
    return 1;
  }

  size_t n = driver.count;
  BuildJob* jobs = driver.jobs;
  Schedule s = {.api = driver, .lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER};
  Root* links = calloc(n + 1, sizeof(Root));
  unsigned char* state = calloc(n + 1, 1);
  size_t* scratch = calloc(3 * n + 1, sizeof(size_t));

  defer {
    free(links);
    free(state);
    free(scratch);
    free(s.users);
    pthread_cond_destroy(&s.changed);
    pthread_mutex_destroy(&s.lock);
  }

  if (!links || !state || !scratch) {
    return 1;
  }

  s.offsets = scratch;
  s.pending = scratch + n + 1;
  s.ready = s.pending + n;
  size_t count = 0;

  for (size_t i = 0; i < n; ++i) {
    if (!check(jobs, i, state)) {
      fprintf(stderr, "\n");
      return 1;
    }

    if (jobs[i].selected) {
      select_job(jobs, i);
    }

    jobs[i].priority = SIZE_MAX;
  }

  for (size_t i = 0; i < n; ++i) {
    if (!jobs[i].selected) {
      continue;
    }

    ++s.remaining;
    s.pending[i] = jobs[i].count;
    for (size_t j = 0; j < jobs[i].count; ++j) {
      ++s.offsets[jobs[i].inputs[j] + 1];
    }

    if (jobs[i].kind == Link) {
      links[count] = (Root){i, visit(jobs, i, n - count), jobs[i].path};
      ++count;
    }
  }

  qsort(links, count, sizeof(Root), bigger);
  for (size_t i = 0; i < n; ++i) {
    jobs[i].priority = SIZE_MAX;
  }

  for (size_t i = 0; i < count; ++i) {
    visit(jobs, links[i].id, i);
  }

  for (size_t i = 1; i <= n; ++i) {
    s.offsets[i] += s.offsets[i - 1];
  }

  s.users = calloc(s.offsets[n] + 1, sizeof(size_t));
  if (!s.users) {
    return 1;
  }

  for (size_t i = 0; i < n; ++i) {
    if (!jobs[i].selected) {
      continue;
    }

    for (size_t j = 0; j < jobs[i].count; ++j) {
      s.users[--s.offsets[jobs[i].inputs[j] + 1]] = i;
    }

    if (!s.pending[i]) {
      enqueue(&s, i);
    }
  }

  memmove(s.offsets, s.offsets + 1, n * sizeof(size_t));
  s.offsets[n] = 0;
  for (size_t i = 0; i < n; ++i) {
    s.offsets[n] += s.pending[i];
  }

  driver.parallel(driver.driver, worker, &s);
  return s.failure;
}
