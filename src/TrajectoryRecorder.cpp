/**
 * @file TrajectoryRecorder.cpp
 * @brief Implementação da gravação de trajetória.
 */
#include "TrajectoryRecorder.h"

#include "PositionMath.h"

TrajectoryRecorder::TrajectoryRecorder(Sts3250 &servo, Trajectory &trajectory,
                                       SerialProtocol &protocol, uint32_t intervalMs)
    : servo_(servo), trajectory_(trajectory), protocol_(protocol), intervalMs_(intervalMs) {}

TrajectoryRecorder::StartResult TrajectoryRecorder::start() {
  // A trajetória deve refletir o movimento manual, sem o servo tentar segurar
  // ou corrigir a posição durante a gravação.
  if (!servo_.setTorque(false)) return StartResult::TorqueFailed;
  if (!servo_.ensurePathMode()) return StartResult::PathModeFailed;

  trajectory_.clear();
  hasSample_ = false;
  continuousTicks_ = 0;
  startedAt_ = millis();
  lastSampleAt_ = 0;
  active_ = true;
  return StartResult::Started;
}

TrajectoryRecorder::UpdateResult TrajectoryRecorder::update() {
  if (!active_ || millis() - lastSampleAt_ < intervalMs_) return UpdateResult::Idle;
  lastSampleAt_ = millis();
  return sample();
}

TrajectoryRecorder::UpdateResult TrajectoryRecorder::sample() {
  uint16_t raw = 0;
  if (!servo_.readPosition(raw)) {
    protocol_.message("Falha de leitura durante o registro.");
    return UpdateResult::Sampled;
  }
  if (trajectory_.full()) return UpdateResult::Full;

  const int32_t reported = position::decodeSigned(raw);
  continuousTicks_ = hasSample_ ? position::nearestEquivalent(reported, continuousTicks_) : reported;
  hasSample_ = true;

  const uint32_t timeMs = millis() - startedAt_;
  trajectory_.append({timeMs, raw, continuousTicks_});
  protocol_.diagnostic("REC,%lu,%u,%ld", static_cast<unsigned long>(timeMs), raw,
                       static_cast<long>(continuousTicks_));
  return UpdateResult::Sampled;
}
