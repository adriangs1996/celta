#undef NDEBUG
#include <assert.h>
#include <std/hash_map.h>
#include <std/memory.h>
#include <stdio.h>
#include <string.h>

typedef std::HashMap<uint64_t, bool> Seen;

generic<K: std::Key>
static void check_key(K key, K copy, K other) {
  assert(key.equal(&copy));
  assert(key.hash(41) == copy.hash(41));
  assert(!key.equal(&other));
}

static std::Buffer part(std::Buffer all, size_t start, size_t len) {
  std::Buffer out = {};

  assert(all.slice(start, len, &out) == std::OK);
  return out;
}

static void flip(std::Buffer key, size_t bit) {
  *key.at(bit / 8) ^= (uint8_t)(1U << bit % 8);
}

// Every block ends where its key does, so ASan sees any read outside.
static void placement(void) {
  std::Heap heap = {};
  uint8_t space[130];
  std::Buffer text = {space, sizeof space};

  for (size_t i = 0; i < text.len; ++i) {
    *text.at(i) = (uint8_t)(i % 5 * (i + 37));
  }

  assert(std::hash_bytes((std::Bytes){}, 9) == std::hash_mix(9));
  for (size_t len = 0; len <= text.len; ++len) {
    std::Buffer key = part(text, 0, len);
    uint64_t expected = std::hash_bytes(key.view(), 9);

    assert(std::hash_bytes(key.view(), 10) != expected);
    for (size_t shift = !len; shift < 9; ++shift) {
      auto chunk = heap.alloc(shift + len, 1);

      assert(chunk.data);
      std::Buffer copy = part((std::Buffer){chunk.data, chunk.size}, shift, len);

      memcpy(copy.data, key.data, len);
      assert(std::hash_bytes(copy.view(), 9) == expected);
      heap.free(&chunk);
    }
  }
}

// Zeros at the end count, and a length does not pass for another seed.
static void lengths(void) {
  std::Heap heap = {};
  Seen seen = {};
  uint8_t zeros[130] = {}, text[130] = "key";
  size_t keys = 0;

  for (uint64_t seed = 0; seed < 64; ++seed) {
    for (size_t len = 3; len <= sizeof zeros; ++len, keys += 2) {
      assert(seen.put(&heap, std::hash_bytes((std::Bytes){zeros, len}, seed), true) == std::OK);
      assert(seen.put(&heap, std::hash_bytes((std::Bytes){text, len}, seed), true) == std::OK);
    }
  }

  assert(seen.count == keys);
  seen.close(&heap);
}

// Includes bit 63 of two words, which cancel out if a word is only multiplied.
static void two_flips(void) {
  std::Heap heap = {};
  Seen seen = {};
  uint8_t space[40] = {};
  std::Buffer key = {space, sizeof space};
  size_t bits = key.len * 8;

  for (size_t i = 0; i < bits; ++i) {
    flip(key, i);
    assert(seen.put(&heap, std::hash_bytes(key.view(), 0), true) == std::OK);
    for (size_t j = 0; j < i; ++j) {
      flip(key, j);
      assert(seen.put(&heap, std::hash_bytes(key.view(), 0), true) == std::OK);
      flip(key, j);
    }

    flip(key, i);
  }

  assert(seen.count == bits * (bits + 1) / 2);
  seen.close(&heap);
}

// Any input bit changes half of the output, and any output bit changes half of the time.
static void avalanche(size_t len) {
  constexpr size_t ROUNDS = 256;
  uint8_t space[64] = {};
  std::Buffer key = part((std::Buffer){space, sizeof space}, 0, len);
  size_t outputs[64] = {};
  std::Span<size_t> flipped = {outputs, 64};

  for (size_t bit = 0; bit < len * 8; ++bit) {
    size_t total = 0;

    for (size_t round = 0; round < ROUNDS; ++round) {
      for (size_t i = 0; i < len; ++i) {
        *key.at(i) = (uint8_t)std::hash_mix(round * 64 + i + 1);
      }

      uint64_t before = std::hash_bytes(key.view(), round);

      flip(key, bit);
      uint64_t changed = before ^ std::hash_bytes(key.view(), round);

      for (size_t i = 0; i < 64; ++i) {
        size_t one = changed >> i & 1;

        *flipped.at(i) += one;
        total += one;
      }
    }

    assert(total > ROUNDS * 64 * 45 / 100 && total < ROUNDS * 64 * 55 / 100);
  }

  size_t all = len * 8 * ROUNDS;

  for (size_t i = 0; i < 64; ++i) {
    assert(*flipped.at(i) > all * 40 / 100 && *flipped.at(i) < all * 60 / 100);
  }
}

// As many keys as slots. At random they fill 63 % of them.
static void buckets(const char* format) {
  constexpr size_t SLOTS = 4096;
  static uint8_t loads[SLOTS];
  std::Buffer slots = {loads, SLOTS};
  size_t used = 0;

  memset(loads, 0, sizeof loads);
  for (uint64_t i = 0; i < SLOTS; ++i) {
    char text[96];
    std::Bytes key = {(const uint8_t*)&i, sizeof i};

    if (format) {
      key = (std::Bytes){(const uint8_t*)text, (size_t)snprintf(text, sizeof text, format, (int)i)};
    }

    uint8_t* load = slots.at(std::hash_bytes(key, 0) % SLOTS);

    used += !*load;
    assert(++*load <= 10);
  }

  assert(used > SLOTS * 60 / 100);
}

int main(void) {
  check_key(42, 42, 7);
  uint8_t a[] = {7, 0, 3}, b[] = {7, 0, 3};

  check_key((std::Bytes){a, 3}, (std::Bytes){b, 3}, (std::Bytes){b, 2});
  placement();
  lengths();
  two_flips();
  avalanche(1);
  avalanche(4);
  avalanche(8);
  avalanche(16);
  avalanche(24);
  avalanche(57);
  buckets(nullptr);
  buckets("https://github.com/example/project/blob/main/src/file_%d.c");
  buckets("/home/user/project/module_%d/index.ts");
  return 0;
}
