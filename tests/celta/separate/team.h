#pragma once
#include "ranking.h"

typedef struct Team Team;

impl Score for Team;

Team* team_open(int which);

// El tipo opaco también tiene operaciones propias.
impl Team {
  Team* open(int which);
}

long team_best(void);
