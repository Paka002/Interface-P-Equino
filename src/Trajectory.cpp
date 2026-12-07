/**
 * @file Trajectory.cpp
 * @brief Implementação do buffer de trajetória.
 */
#include "Trajectory.h"

bool Trajectory::append(const TrajectorySample &sample) {
  if (full()) return false;
  samples_[count_++] = sample;
  return true;
}

void Trajectory::range(int32_t &minimum, int32_t &maximum) const {
  minimum = 0;
  maximum = 0;
  for (size_t i = 0; i < count_; ++i) {
    const int32_t ticks = samples_[i].continuousTicks;
    if (i == 0 || ticks < minimum) minimum = ticks;
    if (i == 0 || ticks > maximum) maximum = ticks;
  }
}
