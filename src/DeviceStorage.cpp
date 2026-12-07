/**
 * @file DeviceStorage.cpp
 * @brief Implementação da persistência em NVS.
 */
#include "DeviceStorage.h"

#include "Config.h"
#include "PositionMath.h"

bool DeviceStorage::begin(const char *name) { return preferences_.begin(name, false); }

bool DeviceStorage::saveTrajectory(const Trajectory &trajectory) {
  const size_t count = trajectory.size();
  for (size_t i = 0; i < count; ++i) {
    buffer_[i] = {trajectory[i].timeMs, trajectory[i].continuousTicks};
  }
  bool success = preferences_.putUInt(KEY_COUNT, count) == sizeof(uint32_t);
  if (count != 0) {
    const size_t bytes = count * sizeof(StoredSample);
    success = success && preferences_.putBytes(KEY_SAMPLES, buffer_, bytes) == bytes;
  } else {
    preferences_.remove(KEY_SAMPLES);
  }
  return success;
}

bool DeviceStorage::loadTrajectory(Trajectory &trajectory) {
  trajectory.clear();
  const uint32_t count = preferences_.getUInt(KEY_COUNT, 0);
  if (count == 0 || count > Trajectory::CAPACITY) return false;

  const size_t bytes = count * sizeof(StoredSample);
  if (preferences_.getBytesLength(KEY_SAMPLES) != bytes ||
      preferences_.getBytes(KEY_SAMPLES, buffer_, bytes) != bytes) {
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    trajectory.append({buffer_[i].timeMs, position::encodeSigned(buffer_[i].continuousTicks),
                       buffer_[i].continuousTicks});
  }
  return true;
}

void DeviceStorage::eraseTrajectory() {
  preferences_.remove(KEY_SAMPLES);
  preferences_.putUInt(KEY_COUNT, 0);
}

void DeviceStorage::loadSettings(DeviceSettings &settings) {
  settings.neutralTicks = preferences_.getInt(KEY_NEUTRAL, 0);
  settings.invertDirection = preferences_.getBool(KEY_INVERT, false);
  settings.speedPercent = constrain(preferences_.getUChar(KEY_SPEED, 100),
                                    config::MIN_SPEED_PERCENT, config::MAX_SPEED_PERCENT);
  settings.repetitions = preferences_.getUShort(KEY_REPETITIONS, 1);
}
