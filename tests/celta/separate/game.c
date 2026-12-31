#include "ranking.h"
#include "team.h"

typedef struct {
  float x;
  float y;
} Player;

impl Score for Player {
  long score(const Self* self) {
    return (long)(self->x * self->y);
  }
}

impl Score for int {
  long score(const Self* self) {
    return *self;
  }
}

int main(void) {
  std::Heap heap = {};
  Ranking<Player> players = {};
  if (players.last().x != 0 || players.best()) {
    return 1;
  }

  for (int i = 0; i < 9; ++i) {
    if (players.add(&heap, (Player){(float)i, (float)(9 - i)}) != std::OK) {
      return 2;
    }
  }

  if (players.best()->x != 4 || players.last().x != 8 || ranking_growths() != 3) {
    return 3;
  }

  players.close(&heap);

  Ranking<int> numbers = {};
  if (numbers.add(&heap, 7) != std::OK || *numbers.best() != 7 || ranking_growths() != 4) {
    return 4;
  }

  numbers.close(&heap);

  double a = 1, b = 2;
  const char* words[] = {"one", "two"};

  pick::swap(&a, &b);
  if (a != 2 || b != 1 || pick::last(words, 2) != words[1]) {
    return 5;
  }

  Pair<Player> both = pair((Player){2, 3}, (Player){4, 5});
  if (both.second.y != 5 || pair_score(both) != 26) {
    return 6;
  }

  int bonus = 4;
  if (total_score(both.first, &bonus) != 10) {
    return 8;
  }

  auto one = Ranking<Player>::of(&heap, (Player){5, 6});
  if (one.last().y != 6 || Ranking<int>::empty().best() || Team::open(1) != team_open(1)) {
    return 9;
  }

  one.close(&heap);

  // team_best usa un tipo privado con el mismo nombre que Player.
  return team_best() == 30 && pick::higher(team_open(1), team_open(2)) == team_open(2) ? 0 : 7;
}
