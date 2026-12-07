/**
 * @file TrajectoryPlayer.cpp
 * @brief Implementação da reprodução de trajetória.
 */
#include "TrajectoryPlayer.h"

#include "Config.h"
#include "PositionMath.h"

TrajectoryPlayer::TrajectoryPlayer(Sts3250 &servo, const Trajectory &trajectory,
                                   const DeviceSettings &settings, SerialProtocol &protocol)
    : servo_(servo), trajectory_(trajectory), settings_(settings), protocol_(protocol) {}

uint32_t TrajectoryPlayer::elapsedMs() const {
  if (!playing_ || movingToStart_) return 0;
  return static_cast<uint32_t>(
      (static_cast<uint64_t>(millis() - startedAt_) * settings_.speedPercent) / 100);
}

bool TrajectoryPlayer::start() {
  currentRepetition_ = 1;
  if (settings_.repetitions == 0) {
    protocol_.message("Repeticao continua ativada. Use x para parar.");
  }
  if (!beginRepetition()) {
    currentRepetition_ = 0;
    return false;
  }
  return true;
}

void TrajectoryPlayer::stop() {
  playing_ = false;
  movingToStart_ = false;
  currentRepetition_ = 0;
}

bool TrajectoryPlayer::beginRepetition() {
  if (!trajectory_.playable()) {
    protocol_.message("Registre ao menos duas amostras antes de reproduzir.");
    return false;
  }
  // Também atualiza a unidade de velocidade após reset da placa ou importação.
  if (!servo_.ensurePathMode()) {
    protocol_.message("Falha ao confirmar o modo de trajeto antes da reproducao.");
    return false;
  }
  uint16_t raw = 0;
  if (!servo_.readPosition(raw)) {
    protocol_.message("Falha ao ler a posicao atual antes da reproducao.");
    return false;
  }

  const int32_t first = trajectory_[0].continuousTicks;
  const int32_t startTarget = position::nearestEquivalent(first, position::decodeSigned(raw));
  coordinateOffset_ = startTarget - first;
  if (!servo_.setTorque(true) || !servo_.commandPosition(startTarget, config::DEFAULT_SPEED)) {
    protocol_.message("Falha ao iniciar a reproducao.");
    return false;
  }

  playing_ = true;
  movingToStart_ = true;
  moveStartedAt_ = millis();
  lastFeedbackAt_ = 0;
  nextSample_ = 1;
  protocol_.messagef(
      "Indo ao ponto inicial (%ld ticks continuos). A reproducao iniciara ao chegar.\n",
      static_cast<long>(startTarget));
  protocol_.diagnostic(
      "PLAY_START,samples=%u,first=%ld,last=%ld,offset=%ld",
      static_cast<unsigned int>(trajectory_.size()), static_cast<long>(startTarget),
      static_cast<long>(trajectory_[trajectory_.size() - 1].continuousTicks + coordinateOffset_),
      static_cast<long>(coordinateOffset_));
  return true;
}

void TrajectoryPlayer::update() {
  if (!playing_) return;
  const uint32_t now = millis();
  if (movingToStart_) {
    updateMovingToStart(now);
  } else if (nextSample_ >= trajectory_.size()) {
    updateFinishing(now);
  } else {
    const uint32_t elapsed = elapsedMs();
    if (elapsed >= trajectory_[nextSample_].timeMs) commandNextSample(elapsed);
  }
}

void TrajectoryPlayer::updateMovingToStart(uint32_t now) {
  if (now - moveStartedAt_ > config::MOVE_TO_START_TIMEOUT_MS) {
    fail("Tempo esgotado ao ir para o ponto inicial.");
    return;
  }
  if (now - lastFeedbackAt_ < config::PLAYBACK_FEEDBACK_INTERVAL_MS) return;
  lastFeedbackAt_ = now;

  uint16_t raw = 0;
  if (!servo_.readPosition(raw)) {
    fail("Falha ao ler o feedback ao ir para o ponto inicial.");
    return;
  }
  const int32_t target = trajectory_[0].continuousTicks + coordinateOffset_;
  if (!isNear(raw, target)) return;

  movingToStart_ = false;
  startedAt_ = now;
  const long actual = position::nearestEquivalent(position::decodeSigned(raw), target);
  protocol_.messagef("Ponto inicial confirmado em %ld ticks continuos. Reproducao iniciada.\n",
                     actual);
  protocol_.diagnostic("PLAY_ALIGNED,actual=%ld", actual);
}

void TrajectoryPlayer::updateFinishing(uint32_t now) {
  if (now - lastFeedbackAt_ < config::PLAYBACK_FEEDBACK_INTERVAL_MS) return;
  lastFeedbackAt_ = now;

  uint16_t raw = 0;
  if (!servo_.readPosition(raw)) {
    fail("Falha ao ler o feedback ao finalizar a reproducao.");
    return;
  }
  const int32_t target = trajectory_[trajectory_.size() - 1].continuousTicks + coordinateOffset_;
  if (!isNear(raw, target)) return;

  playing_ = false;
  const long actual = position::nearestEquivalent(position::decodeSigned(raw), target);
  protocol_.diagnostic("PLAY_DONE,actual=%ld,target=%ld", actual, static_cast<long>(target));
  protocol_.event("REP_DONE", currentRepetition_);

  const uint16_t total = settings_.repetitions;
  if (total == 0 || currentRepetition_ < total) {
    ++currentRepetition_;
    protocol_.messagef("Repeticao %u concluida. Reiniciando pelo ponto inicial.\n",
                       currentRepetition_ - 1);
    beginRepetition();
  } else {
    protocol_.message("Reproducao concluida.");
    protocol_.event("PLAY_DONE", currentRepetition_);
    currentRepetition_ = 0;
  }
}

void TrajectoryPlayer::commandNextSample(uint32_t elapsed) {
  uint16_t raw = 0;
  if (!servo_.readPosition(raw)) {
    fail("Falha ao ler o feedback durante a reproducao.");
    return;
  }

  const TrajectorySample &previous = trajectory_[nextSample_ - 1];
  const TrajectorySample &current = trajectory_[nextSample_];
  const int32_t from = previous.continuousTicks + coordinateOffset_;
  const int32_t to = current.continuousTicks + coordinateOffset_;
  const int32_t actual = position::nearestEquivalent(position::decodeSigned(raw), from);
  // A duração real do trecho cresce quando a velocidade é < 100%.
  const uint32_t durationMs = (current.timeMs - previous.timeMs) * 100 / settings_.speedPercent;
  const uint16_t speed = segmentSpeed(actual, from, to, durationMs);
  if (!servo_.commandPosition(to, speed)) {
    fail("Falha durante a reproducao.");
    return;
  }
  protocol_.diagnostic("PLAY,%lu,index=%u,target=%ld,actual=%ld,speed=%u",
                       static_cast<unsigned long>(elapsed),
                       static_cast<unsigned int>(nextSample_), static_cast<long>(to),
                       static_cast<long>(actual), speed);
  ++nextSample_;
}

void TrajectoryPlayer::fail(const char *message) {
  playing_ = false;
  movingToStart_ = false;
  currentRepetition_ = 0;
  protocol_.diagnostic("PLAY_ERROR,%s", message);
  protocol_.event("PLAY_ERROR", 0, message);
  protocol_.message(message);
}

bool TrajectoryPlayer::isNear(uint16_t raw, int32_t target) const {
  const int32_t actual = position::nearestEquivalent(position::decodeSigned(raw), target);
  return position::distance(actual, target) <= config::PLAYBACK_TOLERANCE_TICKS;
}

uint16_t TrajectoryPlayer::segmentSpeed(int32_t actual, int32_t from, int32_t to,
                                        uint32_t durationMs) const {
  // A trajetória define a velocidade nominal; o feedback permite recuperar
  // atraso sem reduzir a velocidade quando o servo ainda não chegou ao ponto.
  const uint32_t distance = max(position::distance(from, to), position::distance(actual, to));
  if (distance == 0) return 1;

  const uint32_t safeDurationMs = durationMs == 0 ? 1 : durationMs;
  const float rpm = (static_cast<float>(distance) * 60000.0f) /
                    (static_cast<float>(position::MAX_TICKS) * safeDurationMs);
  const uint16_t maximum =
      servo_.usesFineSpeedUnit() ? config::MAX_PLAYBACK_SPEED_FINE : config::MAX_PLAYBACK_SPEED_COARSE;
  return constrain(static_cast<uint16_t>(rpm / servo_.speedUnitRpm()), 1, maximum);
}
