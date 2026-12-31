#include "team.h"

struct Team {
  long wins;
};

impl Score for Team {
  long score(const Self* self) {
    return self->wins;
  }
}

Team* team_open(int which) {
  static Team teams[] = {{}, {.wins = 1}, {.wins = 2}};

  return &teams[which];
}

impl Team {
  Team* open(int which) {
    return team_open(which);
  }
}

typedef struct {
  char tag[3];
  char wins;
} Player;

impl Score for Player {
  long score(const Self* self) {
    return self->wins * 10;
  }
}

long team_best(void) {
  std::Heap heap = {};
  Ranking<Player> players = {};
  long best = -1;

  for (char i = 0; i < 4; ++i) {
    if (players.add(&heap, (Player){{}, i}) != std::OK) {
      return -1;
    }
  }

  best = players.best()->score();
  players.close(&heap);
  return best;
}
