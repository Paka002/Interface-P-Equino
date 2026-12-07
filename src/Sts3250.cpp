/**
 * @file Sts3250.cpp
 * @brief Implementação das operações do servo STS3250.
 */
#include "Sts3250.h"

#include "Config.h"
#include "PositionMath.h"

namespace {
uint16_t word(const uint8_t *bytes) {
  return static_cast<uint16_t>(bytes[0]) | (static_cast<uint16_t>(bytes[1]) << 8);
}
}  // namespace

Sts3250::Sts3250(FeetechBus &bus, Print &log) : bus_(bus), log_(log) {}

bool Sts3250::readPosition(uint16_t &raw) { return bus_.readWord(ADDR_PRESENT_POSITION, raw); }

bool Sts3250::readTelemetry(ServoTelemetry &telemetry) {
  uint8_t data[TELEMETRY_LENGTH];
  if (!bus_.read(ADDR_PRESENT_POSITION, data, sizeof(data))) {
    telemetry.valid = false;
    return false;
  }
  // Mapa a partir do registrador 56 (posição atual).
  telemetry.positionRaw = word(&data[0]);
  telemetry.speedRaw = word(&data[2]);
  telemetry.loadRaw = word(&data[4]);
  telemetry.voltageDeciVolts = data[6];
  telemetry.temperatureCelsius = data[7];
  telemetry.status = data[9];
  telemetry.moving = data[10] != 0;
  telemetry.goalRaw = word(&data[11]);
  telemetry.valid = true;
  return true;
}

bool Sts3250::setTorque(bool enabled) {
  const uint8_t value = enabled ? 1 : 0;
  const bool success = bus_.write(ADDR_TORQUE_ENABLE, &value, 1);
  if (success) torqueEnabled_ = enabled;
  return success;
}

bool Sts3250::commandPosition(int32_t ticks, uint16_t speed) {
  if (ticks < -position::MAX_SIGNED_TICKS || ticks > position::MAX_SIGNED_TICKS) {
    log_.println("Posicao fora do intervalo suportado pelo servo.");
    return false;
  }

  // Aceleração, posição (2 bytes), tempo (0 = controle por velocidade), velocidade.
  const uint16_t encoded = position::encodeSigned(ticks);
  const uint8_t parameters[] = {
      config::DEFAULT_ACCELERATION,
      static_cast<uint8_t>(encoded & 0xFF),
      static_cast<uint8_t>(encoded >> 8),
      0,
      0,
      static_cast<uint8_t>(speed & 0xFF),
      static_cast<uint8_t>(speed >> 8),
  };
  const bool success = bus_.write(ADDR_ACCELERATION, parameters, sizeof(parameters));
  if (success) torqueEnabled_ = true;
  return success;
}

bool Sts3250::ensurePathMode() {
  uint8_t phase = 0;
  uint16_t minimumLimit = 0;
  uint16_t maximumLimit = 0;
  if (!bus_.readByte(ADDR_PHASE, phase) || !bus_.readWord(ADDR_MIN_POSITION_LIMIT, minimumLimit) ||
      !bus_.readWord(ADDR_MAX_POSITION_LIMIT, maximumLimit)) {
    log_.println("Falha ao ler a configuracao de trajeto do servo.");
    return false;
  }

  fineSpeedUnit_ = (phase & PHASE_FINE_SPEED) != 0;
  log_.printf("@D,CONFIG,phase=%u,min=%u,max=%u,speed_unit_rpm=%.4f\n", phase, minimumLimit,
              maximumLimit, speedUnitRpm());
  const bool fullFeedback = phase & PHASE_FULL_ANGLE_FEEDBACK;
  const bool multiTurn = minimumLimit == 0 && maximumLimit == 0;
  if (fullFeedback && multiTurn) return true;

  // Phase e limites ficam na EEPROM, protegida pela trava (Lock).
  const uint8_t unlock = 0;
  const uint8_t lock = 1;
  const uint8_t newPhase = phase | PHASE_FULL_ANGLE_FEEDBACK;
  const uint8_t zeroLimit[] = {0, 0};
  const bool configured = bus_.write(ADDR_LOCK_FLAG, &unlock, 1) &&
                          bus_.write(ADDR_PHASE, &newPhase, 1) &&
                          bus_.write(ADDR_MIN_POSITION_LIMIT, zeroLimit, 2) &&
                          bus_.write(ADDR_MAX_POSITION_LIMIT, zeroLimit, 2);
  const bool relocked = bus_.write(ADDR_LOCK_FLAG, &lock, 1);
  if (!configured || !relocked) {
    log_.println("Falha ao ativar o modo de trajeto com sentido.");
    return false;
  }

  log_.println("Modo de trajeto ativado: feedback completo e posicao multi-volta.");
  log_.printf("@D,CONFIG_APPLIED,phase=%u,min=0,max=0\n", newPhase);
  return true;
}
