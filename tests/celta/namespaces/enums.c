enum {
  RED = 7,
};

namespace panel {
  typedef enum {
    RED,
    BLUE = 3,
  } Color;

  enum {
    LIMIT = BLUE + 1,
  };

  typedef struct {
    enum {
      IDLE = 5,
      BUSY,
    } state;
  } Task;

  int own(void) {
    return RED + panel::BLUE;
  }
}

namespace alt {
  typedef enum {
    RED = 9,
  } Color;
}

namespace panel {
  Color last(void) {
    return BLUE;
  }
}

generic<T>
T scale(T value) {
  return value * panel::LIMIT;
}

static_assert(RED == 7 && panel::RED == 0 && alt::RED == 9);
static_assert(_Generic(panel::BLUE, typeof(RED): 1));

static int describe(panel::Color color) {
  switch (color) {
  case panel::RED:
    return 1;
  case panel::BLUE:
    return 2;
  }

  return 0;
}

int main(void) {
  int slots[panel::LIMIT] = {[panel::BLUE] = 1};
  panel::Task task = {panel::BUSY};
  if (slots[3] != 1 || task.state != 6 || panel::IDLE != 5) {
    return 1;
  }

  if (panel::own() != 3 || panel::last() != panel::BLUE || scale(2) != 8) {
    return 2;
  }

  return describe(panel::BLUE) != 2 || describe(panel::RED) != 1;
}
