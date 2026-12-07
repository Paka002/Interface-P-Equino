#include <Arduino.h>
#include <Preferences.h>

constexpr const char *FIRMWARE_VERSION = "2.0.0";

// ESP32 UART2 <-> conector UART (2,54 mm) da FE-URT-2.
constexpr int SERVO_RX_PIN = 16;  // ESP32 RX <- TXD da FE-URT-2
constexpr int SERVO_TX_PIN = 17;  // ESP32 TX -> RXD da FE-URT-2
constexpr uint32_t SERVO_BAUD = 1000000;
constexpr uint8_t SERVO_ID = 1;

constexpr uint8_t INST_PING = 0x01;
constexpr uint8_t INST_READ = 0x02;
constexpr uint8_t INST_WRITE = 0x03;
constexpr uint8_t ADDR_TORQUE_ENABLE = 40;
constexpr uint8_t ADDR_ACC = 41;
constexpr uint8_t ADDR_GOAL_POSITION = 42;
constexpr uint8_t ADDR_PRESENT_POSITION = 56;
constexpr uint16_t MAX_POSITION_TICKS = 4095;
constexpr int32_t MAX_SIGNED_POSITION_TICKS = 32767;
constexpr uint16_t DEFAULT_SPEED = 800;
constexpr uint16_t MAX_PLAYBACK_SPEED_COARSE = 1000;
// 5100 × 0,0146 RPM ≈ 74,5 RPM, próximo da velocidade sem carga do STS3250.
constexpr uint16_t MAX_PLAYBACK_SPEED_FINE = 5100;
// 100 × 8,79°/s² reduz o atraso nas inversões sem usar a aceleração máxima bruta.
constexpr uint8_t DEFAULT_ACCELERATION = 100;
constexpr uint32_t RESPONSE_TIMEOUT_MS = 25;
constexpr uint32_t LOG_INTERVAL_MS = 100;
constexpr uint32_t LIVE_POSITION_INTERVAL_MS = 100;
constexpr uint32_t TELEMETRY_INTERVAL_MS = 250;
constexpr uint32_t PLAYBACK_FEEDBACK_INTERVAL_MS = 50;
constexpr uint32_t MOVE_TO_START_TIMEOUT_MS = 15000;
constexpr uint16_t PLAYBACK_TOLERANCE_TICKS = 12;

struct ServoResponse {
  uint8_t id;
  uint8_t length;
  uint8_t data[16];  // erro, parâmetros e checksum
};

struct AngleSample {
  uint32_t timeMs;
  uint16_t ticks;
  int32_t continuousTicks;
};

constexpr size_t MAX_SAMPLES = 600;  // 60 segundos a 10 amostras/s.
AngleSample samples[MAX_SAMPLES];
size_t sampleCount = 0;
uint16_t previousRecordedTicks = 0;
int32_t recordedContinuousTicks = 0;
bool hasRecordedSample = false;
bool logging = false;
bool playing = false;
bool torqueEnabled = false;
bool uploadingSamples = false;
// O bit 2 de Phase seleciona 0,0146 RPM (fino) em vez de 0,732 RPM.
bool usesFineSpeedUnit = false;
bool movingToPlaybackStart = false;
bool trajectoryStored = false;
// Repetições: 0 = contínuo até receber x.
uint16_t playbackRepetitions = 1;
uint16_t currentRepetition = 0;
// Escala de tempo da reprodução (100% = velocidade ensinada).
uint8_t playbackSpeedPercent = 100;
constexpr uint8_t MIN_SPEED_PERCENT = 10;
constexpr uint8_t MAX_SPEED_PERCENT = 100;
// Posição neutra (0° do tornozelo) e sentido de exibição, salvos na flash.
int32_t neutralTicks = 0;
bool invertDirection = false;
Preferences storage;
bool awaitingMoveTarget = false;
uint32_t loggingStartedAt = 0;
uint32_t lastLogAt = 0;
uint32_t lastLivePositionAt = 0;
bool livePositionEnabled = false;
uint32_t lastTelemetryAt = 0;
uint32_t playbackStartedAt = 0;
uint32_t playbackMoveStartedAt = 0;
uint32_t lastPlaybackFeedbackAt = 0;
size_t nextPlaybackSample = 0;
int32_t playbackCoordinateOffset = 0;

struct ServoTelemetry {
  bool valid = false;
  uint16_t positionRaw = 0;
  uint16_t goalRaw = 0;
  uint16_t speedRaw = 0;
  uint16_t loadRaw = 0;
  uint8_t voltageDeciVolts = 0;
  uint8_t temperatureCelsius = 0;
  uint8_t status = 0;
  bool moving = false;
};

ServoTelemetry telemetry;
HardwareSerial servoBus(1);

uint8_t calculateChecksum(const uint8_t *data, size_t length) {
  uint16_t sum = 0;
  for (size_t i = 0; i < length; ++i) {
    sum += data[i];
  }
  return static_cast<uint8_t>(~sum);
}

void discardServoInput() {
  while (servoBus.available()) {
    servoBus.read();
  }
}

void sendPacket(uint8_t instruction, const uint8_t *parameters = nullptr,
                uint8_t parameterCount = 0) {
  const uint8_t length = parameterCount + 2;  // instrução + checksum
  uint8_t packet[24] = {0xFF, 0xFF, SERVO_ID, length, instruction};

  for (uint8_t i = 0; i < parameterCount; ++i) {
    packet[5 + i] = parameters[i];
  }
  packet[5 + parameterCount] = calculateChecksum(&packet[2], parameterCount + 3);

  servoBus.write(packet, parameterCount + 6);
  servoBus.flush();
}

bool readResponse(ServoResponse &response) {
  const uint32_t startedAt = millis();
  uint8_t previous = 0;

  while (millis() - startedAt < RESPONSE_TIMEOUT_MS) {
    if (!servoBus.available()) {
      delay(1);
      continue;
    }

    const uint8_t current = static_cast<uint8_t>(servoBus.read());
    if (previous != 0xFF || current != 0xFF) {
      previous = current;
      continue;
    }

    while (servoBus.available() < 2 && millis() - startedAt < RESPONSE_TIMEOUT_MS) {
      delay(1);
    }
    if (servoBus.available() < 2) {
      return false;
    }

    response.id = static_cast<uint8_t>(servoBus.read());
    response.length = static_cast<uint8_t>(servoBus.read());
    if (response.id != SERVO_ID || response.length < 2 ||
        response.length > sizeof(response.data)) {
      return false;
    }

    while (servoBus.available() < response.length &&
           millis() - startedAt < RESPONSE_TIMEOUT_MS) {
      delay(1);
    }
    if (servoBus.available() < response.length) {
      return false;
    }

    for (uint8_t i = 0; i < response.length; ++i) {
      response.data[i] = static_cast<uint8_t>(servoBus.read());
    }

    uint8_t validation[18] = {response.id, response.length};
    for (uint8_t i = 0; i < response.length; ++i) {
      validation[2 + i] = response.data[i];
    }
    // O último byte já é o checksum recebido; ele não entra no cálculo.
    return calculateChecksum(validation, response.length + 1) ==
           response.data[response.length - 1];
  }
  return false;
}

bool pingServo() {
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_PING);
  if (!readResponse(response)) {
    return false;
  }
  Serial.printf("STS3250 ID %u respondeu (status 0x%02X).\n", SERVO_ID, response.data[0]);
  return response.data[0] == 0;
}

bool readPresentPosition(uint16_t &ticks) {
  const uint8_t parameters[] = {ADDR_PRESENT_POSITION, 2};
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_READ, parameters, sizeof(parameters));

  if (!readResponse(response) || response.length != 4 || response.data[0] != 0) {
    return false;
  }

  // STS transmite valores de 16 bits com o byte menos significativo primeiro.
  ticks = static_cast<uint16_t>(response.data[1]) |
          (static_cast<uint16_t>(response.data[2]) << 8);
  return true;
}

bool writeRegisters(uint8_t address, const uint8_t *data, uint8_t dataLength) {
  uint8_t parameters[10] = {address};
  for (uint8_t i = 0; i < dataLength; ++i) {
    parameters[i + 1] = data[i];
  }

  discardServoInput();
  sendPacket(INST_WRITE, parameters, dataLength + 1);

  // Com o nível de resposta padrão, o servo retorna uma confirmação.
  ServoResponse response{};
  return readResponse(response) && response.data[0] == 0;
}

bool readByteRegister(uint8_t address, uint8_t &value) {
  const uint8_t parameters[] = {address, 1};
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_READ, parameters, sizeof(parameters));
  if (!readResponse(response) || response.length != 3 || response.data[0] != 0) {
    return false;
  }
  value = response.data[1];
  return true;
}

bool readWordRegister(uint8_t address, uint16_t &value) {
  const uint8_t parameters[] = {address, 2};
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_READ, parameters, sizeof(parameters));
  if (!readResponse(response) || response.length != 4 || response.data[0] != 0) {
    return false;
  }
  value = static_cast<uint16_t>(response.data[1]) |
          (static_cast<uint16_t>(response.data[2]) << 8);
  return true;
}

bool enableFullAngleFeedback() {
  constexpr uint8_t ADDR_MIN_POSITION_LIMIT = 9;
  constexpr uint8_t ADDR_MAX_POSITION_LIMIT = 11;
  constexpr uint8_t ADDR_PHASE = 18;
  constexpr uint8_t ADDR_LOCK_FLAG = 55;
  constexpr uint8_t FULL_ANGLE_FEEDBACK_BIT = 0x10;

  uint8_t phase = 0;
  uint16_t minimumLimit = 0;
  uint16_t maximumLimit = 0;
  if (!readByteRegister(ADDR_PHASE, phase) ||
      !readWordRegister(ADDR_MIN_POSITION_LIMIT, minimumLimit) ||
      !readWordRegister(ADDR_MAX_POSITION_LIMIT, maximumLimit)) {
    Serial.println("Falha ao ler a configuracao de trajeto do servo.");
    return false;
  }

  usesFineSpeedUnit = (phase & 0x04) != 0;
  Serial.printf("@D,CONFIG,phase=%u,min=%u,max=%u,speed_unit_rpm=%.4f\n", phase,
                minimumLimit, maximumLimit, usesFineSpeedUnit ? 0.0146f : 0.732f);
  const bool fullFeedbackEnabled = phase & FULL_ANGLE_FEEDBACK_BIT;
  const bool multiTurnEnabled = minimumLimit == 0 && maximumLimit == 0;
  if (fullFeedbackEnabled && multiTurnEnabled) {
    return true;
  }

  // Phase e os limites ficam na EEPROM. Limites 0/0 ativam posicao absoluta multi-volta.
  const uint8_t unlock = 0;
  const uint8_t lock = 1;
  const uint8_t fullAnglePhase = phase | FULL_ANGLE_FEEDBACK_BIT;
  const uint8_t zeroLimit[] = {0, 0};
  const bool configured = writeRegisters(ADDR_LOCK_FLAG, &unlock, 1) &&
                          writeRegisters(ADDR_PHASE, &fullAnglePhase, 1) &&
                          writeRegisters(ADDR_MIN_POSITION_LIMIT, zeroLimit, 2) &&
                          writeRegisters(ADDR_MAX_POSITION_LIMIT, zeroLimit, 2);
  const bool relocked = writeRegisters(ADDR_LOCK_FLAG, &lock, 1);
  if (!configured || !relocked) {
    Serial.println("Falha ao ativar o modo de trajeto com sentido.");
    return false;
  }

  Serial.println("Modo de trajeto ativado: feedback completo e posicao multi-volta.");
  Serial.printf("@D,CONFIG_APPLIED,phase=%u,min=0,max=0\n", fullAnglePhase);
  return true;
}

bool setTorque(bool enabled) {
  const uint8_t value = enabled ? 1 : 0;
  const bool success = writeRegisters(ADDR_TORQUE_ENABLE, &value, 1);
  if (success) torqueEnabled = enabled;
  return success;
}

bool commandPosition(int32_t ticks, uint16_t speed) {
  if (ticks < -MAX_SIGNED_POSITION_TICKS || ticks > MAX_SIGNED_POSITION_TICKS) {
    Serial.println("Posicao fora do intervalo suportado pelo servo.");
    return false;
  }

  // O STS usa bit 15 como sinal: 0x8000 | magnitude comanda o sentido negativo.
  const uint16_t encodedTicks = ticks < 0
      ? static_cast<uint16_t>(0x8000 | -ticks)
      : static_cast<uint16_t>(ticks);
  const uint8_t parameters[] = {
    DEFAULT_ACCELERATION,
    static_cast<uint8_t>(encodedTicks & 0xFF),
    static_cast<uint8_t>(encodedTicks >> 8),
    0, 0,  // tempo: usar controle de velocidade
    static_cast<uint8_t>(speed & 0xFF),
    static_cast<uint8_t>(speed >> 8),
  };
  const bool success = writeRegisters(ADDR_ACC, parameters, sizeof(parameters));
  if (success) torqueEnabled = true;
  return success;
}

uint16_t speedForSegment(int32_t actual, int32_t previousTarget, int32_t target,
                         uint32_t durationMs) {
  const uint32_t plannedDistance = previousTarget > target
      ? previousTarget - target : target - previousTarget;
  const uint32_t feedbackDistance = actual > target ? actual - target : target - actual;
  // A trajetória define a velocidade nominal; o feedback permite recuperar
  // atraso sem reduzir a velocidade quando o servo ainda não chegou ao ponto.
  const uint32_t distance = max(plannedDistance, feedbackDistance);
  if (distance == 0) return 1;

  const uint32_t safeDurationMs = durationMs == 0 ? 1 : durationMs;
  const float rpm = (static_cast<float>(distance) * 60000.0f) /
                    (static_cast<float>(MAX_POSITION_TICKS) * safeDurationMs);
  const float speedUnitRpm = usesFineSpeedUnit ? 0.0146f : 0.732f;
  const uint16_t maximumSpeed = usesFineSpeedUnit
      ? MAX_PLAYBACK_SPEED_FINE : MAX_PLAYBACK_SPEED_COARSE;
  return constrain(static_cast<uint16_t>(rpm / speedUnitRpm), 1, maximumSpeed);
}

bool moveToDegrees(float degrees) {
  if (degrees < 0.0f || degrees > 360.0f) {
    Serial.println("Angulo deve estar entre 0 e 360 graus.");
    return false;
  }

  const int32_t ticks = static_cast<int32_t>(
      (degrees * MAX_POSITION_TICKS / 360.0f) + 0.5f);
  if (!setTorque(true)) {
    Serial.println("Falha ao habilitar torque.");
    return false;
  }
  if (!commandPosition(ticks, DEFAULT_SPEED)) {
    Serial.println("Falha ao enviar o alvo de posicao.");
    return false;
  }

  Serial.printf("Alvo: %.2f graus (%ld ticks).\n", degrees, ticks);
  return true;
}

uint16_t encodeSignedPosition(int32_t ticks) {
  return ticks < 0 ? static_cast<uint16_t>(0x8000 | -ticks)
                   : static_cast<uint16_t>(ticks);
}

int32_t decodeSignedPosition(uint16_t encodedTicks) {
  const int32_t magnitude = encodedTicks & 0x7FFF;
  return (encodedTicks & 0x8000) ? -magnitude : magnitude;
}

float ticksToDegrees(uint16_t encodedTicks) {
  return static_cast<float>(decodeSignedPosition(encodedTicks)) * 360.0f /
         MAX_POSITION_TICKS;
}

float continuousTicksToDegrees(int32_t ticks) {
  return static_cast<float>(ticks) * 360.0f / MAX_POSITION_TICKS;
}

// Escolhe a representacao equivalente (separada por voltas inteiras) que fica
// mais perto da referencia. Isso evita que 0 e 4095 virem uma volta completa.
int32_t nearestEquivalentTicks(int32_t ticks, int32_t referenceTicks) {
  constexpr int32_t TICKS_PER_TURN = MAX_POSITION_TICKS + 1;
  while (ticks - referenceTicks > MAX_POSITION_TICKS / 2) {
    ticks -= TICKS_PER_TURN;
  }
  while (referenceTicks - ticks > MAX_POSITION_TICKS / 2) {
    ticks += TICKS_PER_TURN;
  }
  return ticks;
}

bool updateServoTelemetry() {
  const uint8_t parameters[] = {ADDR_PRESENT_POSITION, 13};
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_READ, parameters, sizeof(parameters));
  if (!readResponse(response) || response.length != 15 || response.data[0] != 0) {
    telemetry.valid = false;
    return false;
  }

  telemetry.positionRaw = static_cast<uint16_t>(response.data[1]) |
                          (static_cast<uint16_t>(response.data[2]) << 8);
  telemetry.speedRaw = static_cast<uint16_t>(response.data[3]) |
                       (static_cast<uint16_t>(response.data[4]) << 8);
  telemetry.loadRaw = static_cast<uint16_t>(response.data[5]) |
                      (static_cast<uint16_t>(response.data[6]) << 8);
  telemetry.voltageDeciVolts = response.data[7];
  telemetry.temperatureCelsius = response.data[8];
  telemetry.status = response.data[10];
  telemetry.moving = response.data[11] != 0;
  telemetry.goalRaw = static_cast<uint16_t>(response.data[12]) |
                      (static_cast<uint16_t>(response.data[13]) << 8);
  telemetry.valid = true;
  return true;
}

// Tempo da trajetória (na escala ensinada) já percorrido pela reprodução.
uint32_t playbackElapsedMs() {
  if (!playing || movingToPlaybackStart) return 0;
  return static_cast<uint32_t>(
      (static_cast<uint64_t>(millis() - playbackStartedAt) * playbackSpeedPercent) / 100);
}

void emitTelemetry() {
  if (!telemetry.valid) {
    Serial.printf("@T,0,0,0,0,0,0,0,0,0,0,255,0,%u,%u,%u,%u,%u,%lu,%u,%u,%u,%u\n",
                  torqueEnabled, logging, playing, static_cast<unsigned int>(sampleCount),
                  static_cast<unsigned int>(nextPlaybackSample),
                  static_cast<unsigned long>(playbackElapsedMs()), currentRepetition,
                  playbackRepetitions, playbackSpeedPercent, movingToPlaybackStart);
    return;
  }

  const int32_t speedTicks = decodeSignedPosition(telemetry.speedRaw);
  const int32_t loadMagnitude = telemetry.loadRaw & 0x03FF;
  const float loadPercent = loadMagnitude / 10.0f;
  Serial.printf("@T,%u,%ld,%u,%ld,%u,%ld,%u,%.1f,%.1f,%u,%u,%u,%u,%u,%u,%u,%u,%lu,%u,%u,%u,%u\n",
                telemetry.positionRaw, decodeSignedPosition(telemetry.positionRaw),
                telemetry.goalRaw, decodeSignedPosition(telemetry.goalRaw),
                telemetry.speedRaw, speedTicks, telemetry.loadRaw, loadPercent,
                telemetry.voltageDeciVolts / 10.0f, telemetry.temperatureCelsius,
                telemetry.status, telemetry.moving, torqueEnabled, logging, playing,
                static_cast<unsigned int>(sampleCount),
                static_cast<unsigned int>(nextPlaybackSample),
                static_cast<unsigned long>(playbackElapsedMs()), currentRepetition,
                playbackRepetitions, playbackSpeedPercent, movingToPlaybackStart);
}

void updateTelemetry() {
  if (millis() - lastTelemetryAt < TELEMETRY_INTERVAL_MS) return;
  lastTelemetryAt = millis();
  updateServoTelemetry();
  emitTelemetry();
}

void printPosition(uint16_t ticks, bool overwriteLine) {
  const int32_t signedTicks = decodeSignedPosition(ticks);
  if (overwriteLine) {
    // Terminais ANSI, inclusive o Monitor Serial do PlatformIO, mantem este
    // valor em uma unica linha para evitar inundar a tela.
    Serial.printf("\r\033[2KPosicao ao vivo: %ld ticks = %.2f graus (bruto: %u)",
                  signedTicks, ticksToDegrees(ticks), ticks);
  } else {
    Serial.printf("Feedback: %ld ticks = %.2f graus (registro bruto: %u)\n",
                  signedTicks, ticksToDegrees(ticks), ticks);
  }
}

void showCurrentAngle() {
  uint16_t ticks = 0;
  if (!readPresentPosition(ticks)) {
    Serial.println("Falha ao ler o encoder. Verifique ID, baud rate e cabos.");
    return;
  }
  printPosition(ticks, false);
}

void updateLivePosition() {
  if (!livePositionEnabled || millis() - lastLivePositionAt < LIVE_POSITION_INTERVAL_MS) {
    return;
  }

  lastLivePositionAt = millis();
  uint16_t ticks = 0;
  if (readPresentPosition(ticks)) {
    printPosition(ticks, true);
  }
}

// ---------------------------------------------------------------------------
// Persistência na flash (NVS) e mensagens estruturadas para o aplicativo.
// @I = informações da trajetória/ajustes; @E = eventos pontuais.
// ---------------------------------------------------------------------------
struct StoredSample {
  uint32_t timeMs;
  int32_t continuousTicks;
};

void emitEvent(const char *name, long value = 0) {
  Serial.printf("@E,%s,%ld\n", name, value);
}

void emitInfo() {
  int32_t minimumTicks = 0;
  int32_t maximumTicks = 0;
  for (size_t i = 0; i < sampleCount; ++i) {
    const int32_t ticks = samples[i].continuousTicks;
    if (i == 0 || ticks < minimumTicks) minimumTicks = ticks;
    if (i == 0 || ticks > maximumTicks) maximumTicks = ticks;
  }
  const uint32_t durationMs = sampleCount ? samples[sampleCount - 1].timeMs : 0;
  Serial.printf("@I,%s,%u,%lu,%ld,%ld,%u,%ld,%u,%u,%u\n", FIRMWARE_VERSION,
                static_cast<unsigned int>(sampleCount),
                static_cast<unsigned long>(durationMs), minimumTicks, maximumTicks,
                trajectoryStored, neutralTicks, invertDirection, playbackSpeedPercent,
                playbackRepetitions);
}

bool saveTrajectory() {
  static StoredSample buffer[MAX_SAMPLES];
  for (size_t i = 0; i < sampleCount; ++i) {
    buffer[i] = {samples[i].timeMs, samples[i].continuousTicks};
  }
  bool success = storage.putUInt("n", sampleCount) == sizeof(uint32_t);
  if (sampleCount != 0) {
    const size_t bytes = sampleCount * sizeof(StoredSample);
    success = success && storage.putBytes("traj", buffer, bytes) == bytes;
  } else {
    storage.remove("traj");
  }
  trajectoryStored = success && sampleCount != 0;
  if (success) {
    Serial.printf("Trajetoria salva na flash (%u amostras).\n",
                  static_cast<unsigned int>(sampleCount));
    emitEvent("SAVED", static_cast<long>(sampleCount));
  } else {
    Serial.println("Falha ao salvar a trajetoria na flash.");
    emitEvent("SAVE_ERROR");
  }
  return success;
}

void loadTrajectory() {
  static StoredSample buffer[MAX_SAMPLES];
  const uint32_t count = storage.getUInt("n", 0);
  sampleCount = 0;
  trajectoryStored = false;
  if (count == 0 || count > MAX_SAMPLES) return;

  const size_t bytes = count * sizeof(StoredSample);
  if (storage.getBytesLength("traj") != bytes || storage.getBytes("traj", buffer, bytes) != bytes) {
    Serial.println("Trajetoria da flash invalida; ignorada.");
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    samples[i] = {buffer[i].timeMs, encodeSignedPosition(buffer[i].continuousTicks),
                  buffer[i].continuousTicks};
  }
  sampleCount = count;
  trajectoryStored = true;
  Serial.printf("Trajetoria carregada da flash: %u amostras.\n",
                static_cast<unsigned int>(sampleCount));
}

void loadSettings() {
  neutralTicks = storage.getInt("zero", 0);
  invertDirection = storage.getBool("inv", false);
  playbackSpeedPercent = constrain(storage.getUChar("vel", 100), MIN_SPEED_PERCENT,
                                   MAX_SPEED_PERCENT);
  playbackRepetitions = storage.getUShort("reps", 1);
}

void clearTrajectory(bool fromFlash) {
  sampleCount = 0;
  previousRecordedTicks = 0;
  recordedContinuousTicks = 0;
  hasRecordedSample = false;
  if (fromFlash) {
    storage.remove("traj");
    storage.putUInt("n", 0);
    trajectoryStored = false;
  }
}

void finishRecording(const char *reason) {
  logging = false;
  Serial.printf("%s: %u amostras.\n", reason, static_cast<unsigned int>(sampleCount));
  emitEvent("REC_STOP", static_cast<long>(sampleCount));
  // Duas amostras são o mínimo para haver movimento a reproduzir.
  if (sampleCount >= 2) saveTrajectory();
  emitInfo();
}

void recordSample() {
  uint16_t ticks = 0;
  if (!readPresentPosition(ticks)) {
    Serial.println("Falha de leitura durante o registro.");
    return;
  }
  if (sampleCount >= MAX_SAMPLES) {
    finishRecording("Tempo maximo atingido; registro encerrado");
    return;
  }

  const int32_t reportedTicks = decodeSignedPosition(ticks);
  if (!hasRecordedSample) {
    recordedContinuousTicks = reportedTicks;
    hasRecordedSample = true;
  } else {
    // A amostragem é curta (100 ms), então uma troca 0 <-> 4095 representa
    // a passagem pelo zero, não uma volta inteira em um unico intervalo.
    recordedContinuousTicks = nearestEquivalentTicks(reportedTicks,
                                                      recordedContinuousTicks);
  }
  previousRecordedTicks = ticks;
  const uint32_t sampleTimeMs = millis() - loggingStartedAt;
  samples[sampleCount++] = {sampleTimeMs, ticks, recordedContinuousTicks};
  Serial.printf("@D,REC,%lu,%u,%ld\n", static_cast<unsigned long>(sampleTimeMs),
                ticks, recordedContinuousTicks);
}

void dumpSamplesAsCsv() {
  Serial.println("tempo_ms,ticks_brutos,ticks_continuos,angulo_continuo_graus");
  for (size_t i = 0; i < sampleCount; ++i) {
    Serial.printf("%lu,%u,%ld,%.3f\n", samples[i].timeMs, samples[i].ticks,
                  samples[i].continuousTicks,
                  continuousTicksToDegrees(samples[i].continuousTicks));
  }
  Serial.printf("# %u amostras\n", static_cast<unsigned int>(sampleCount));
}

bool isNearContinuousTarget(uint16_t rawTicks, int32_t targetTicks) {
  const int32_t actualTicks = nearestEquivalentTicks(decodeSignedPosition(rawTicks),
                                                      targetTicks);
  const int32_t difference = actualTicks - targetTicks;
  return (difference < 0 ? -difference : difference) <= PLAYBACK_TOLERANCE_TICKS;
}

void stopPlaybackWithError(const char *message) {
  playing = false;
  movingToPlaybackStart = false;
  currentRepetition = 0;
  Serial.printf("@D,PLAY_ERROR,%s\n", message);
  Serial.printf("@E,PLAY_ERROR,0,%s\n", message);
  Serial.println(message);
}

void startPlayback() {
  if (logging) {
    Serial.println("Pare o registro antes de reproduzir.");
    return;
  }
  if (sampleCount < 2) {
    Serial.println("Registre ao menos duas amostras antes de reproduzir.");
    return;
  }
  // Tambem atualiza a unidade de velocidade depois de um reset da placa ou
  // quando a trajetória foi importada de CSV.
  if (!enableFullAngleFeedback()) {
    Serial.println("Falha ao confirmar o modo de trajeto antes da reproducao.");
    return;
  }
  uint16_t actualRawTicks = 0;
  if (!readPresentPosition(actualRawTicks)) {
    Serial.println("Falha ao ler a posicao atual antes da reproducao.");
    return;
  }
  const int32_t actualTicks = decodeSignedPosition(actualRawTicks);
  const int32_t startTargetTicks = nearestEquivalentTicks(samples[0].continuousTicks,
                                                           actualTicks);
  playbackCoordinateOffset = startTargetTicks - samples[0].continuousTicks;
  if (!setTorque(true) || !commandPosition(startTargetTicks, DEFAULT_SPEED)) {
    Serial.println("Falha ao iniciar a reproducao.");
    return;
  }

  playing = true;
  movingToPlaybackStart = true;
  playbackMoveStartedAt = millis();
  lastPlaybackFeedbackAt = 0;
  nextPlaybackSample = 1;
  Serial.printf("Indo ao ponto inicial (%ld ticks continuos). A reproducao iniciara ao chegar.\n",
                startTargetTicks);
  Serial.printf("@D,PLAY_START,samples=%u,first=%ld,last=%ld,offset=%ld\n",
                static_cast<unsigned int>(sampleCount), startTargetTicks,
                samples[sampleCount - 1].continuousTicks + playbackCoordinateOffset,
                playbackCoordinateOffset);
}

void updatePlayback() {
  if (!playing) return;

  const uint32_t now = millis();
  if (movingToPlaybackStart) {
    if (now - playbackMoveStartedAt > MOVE_TO_START_TIMEOUT_MS) {
      stopPlaybackWithError("Tempo esgotado ao ir para o ponto inicial.");
      return;
    }
    if (now - lastPlaybackFeedbackAt < PLAYBACK_FEEDBACK_INTERVAL_MS) return;

    lastPlaybackFeedbackAt = now;
    uint16_t actualTicks = 0;
    if (!readPresentPosition(actualTicks)) {
      stopPlaybackWithError("Falha ao ler o feedback ao ir para o ponto inicial.");
      return;
    }
    const int32_t startTargetTicks = samples[0].continuousTicks + playbackCoordinateOffset;
    if (!isNearContinuousTarget(actualTicks, startTargetTicks)) return;

    movingToPlaybackStart = false;
    playbackStartedAt = now;
    const int32_t actualContinuousTicks = nearestEquivalentTicks(
        decodeSignedPosition(actualTicks), startTargetTicks);
    Serial.printf("Ponto inicial confirmado em %ld ticks continuos. Reproducao iniciada.\n",
                  actualContinuousTicks);
    Serial.printf("@D,PLAY_ALIGNED,actual=%ld\n", actualContinuousTicks);
    return;
  }

  if (nextPlaybackSample >= sampleCount) {
    if (now - lastPlaybackFeedbackAt < PLAYBACK_FEEDBACK_INTERVAL_MS) return;

    lastPlaybackFeedbackAt = now;
    uint16_t actualTicks = 0;
    if (!readPresentPosition(actualTicks)) {
      stopPlaybackWithError("Falha ao ler o feedback ao finalizar a reproducao.");
      return;
    }
    const int32_t finalTargetTicks = samples[sampleCount - 1].continuousTicks +
                                     playbackCoordinateOffset;
    if (isNearContinuousTarget(actualTicks, finalTargetTicks)) {
      playing = false;
      const int32_t finalActualTicks = nearestEquivalentTicks(
          decodeSignedPosition(actualTicks), finalTargetTicks);
      Serial.printf("@D,PLAY_DONE,actual=%ld,target=%ld\n", finalActualTicks,
                    finalTargetTicks);
      emitEvent("REP_DONE", currentRepetition);
      if (playbackRepetitions == 0 || currentRepetition < playbackRepetitions) {
        ++currentRepetition;
        Serial.printf("Repeticao %u concluida. Reiniciando pelo ponto inicial.\n",
                      currentRepetition - 1);
        startPlayback();
      } else {
        Serial.println("Reproducao concluida.");
        emitEvent("PLAY_DONE", currentRepetition);
        currentRepetition = 0;
      }
    }
    return;
  }

  // O relógio da trajetória anda mais devagar quando a velocidade é < 100%.
  const uint32_t elapsed = playbackElapsedMs();
  if (elapsed < samples[nextPlaybackSample].timeMs) return;

  uint16_t actualTicks = 0;
  if (!readPresentPosition(actualTicks)) {
    stopPlaybackWithError("Falha ao ler o feedback durante a reproducao.");
    return;
  }

  const AngleSample &previous = samples[nextPlaybackSample - 1];
  const AngleSample &current = samples[nextPlaybackSample];
  const int32_t previousTargetTicks = previous.continuousTicks + playbackCoordinateOffset;
  const int32_t currentTargetTicks = current.continuousTicks + playbackCoordinateOffset;
  const int32_t actualContinuousTicks = nearestEquivalentTicks(
      decodeSignedPosition(actualTicks), previousTargetTicks);
  const uint16_t speed = speedForSegment(
      actualContinuousTicks, previousTargetTicks, currentTargetTicks,
      (current.timeMs - previous.timeMs) * 100 / playbackSpeedPercent);
  if (!commandPosition(currentTargetTicks, speed)) {
    stopPlaybackWithError("Falha durante a reproducao.");
    return;
  }
  Serial.printf("@D,PLAY,%lu,index=%u,target=%ld,actual=%ld,speed=%u\n",
                static_cast<unsigned long>(elapsed),
                static_cast<unsigned int>(nextPlaybackSample), currentTargetTicks,
                actualContinuousTicks, speed);
  ++nextPlaybackSample;
}

void processUploadedSample(const String &line) {
  if (line.equalsIgnoreCase("fim")) {
    uploadingSamples = false;
    Serial.printf("Importacao concluida: %u amostras. Use r para reproduzir.\n",
                  static_cast<unsigned int>(sampleCount));
    emitEvent("UPLOAD_DONE", static_cast<long>(sampleCount));
    if (sampleCount >= 2) saveTrajectory();
    emitInfo();
    return;
  }
  if (sampleCount >= MAX_SAMPLES) {
    uploadingSamples = false;
    Serial.println("Importacao interrompida: buffer cheio.");
    return;
  }

  const int comma = line.indexOf(',');
  if (comma < 1 || comma == line.length() - 1) {
    Serial.println("Amostra invalida. Use tempo_ms,ticks_continuos ou fim.");
    return;
  }
  char *end = nullptr;
  const uint32_t timeMs = strtoul(line.substring(0, comma).c_str(), &end, 10);
  if (*end != '\0') {
    Serial.println("Tempo invalido na importacao.");
    return;
  }
  const int32_t ticks = strtol(line.substring(comma + 1).c_str(), &end, 10);
  if (*end != '\0' || ticks < -MAX_SIGNED_POSITION_TICKS ||
      ticks > MAX_SIGNED_POSITION_TICKS) {
    Serial.println("Posicao invalida na importacao.");
    return;
  }
  samples[sampleCount++] = {timeMs, encodeSignedPosition(ticks), ticks};
}

void printHelp() {
  Serial.printf("\nOrtese STS3250 + FE-URT-2 + ESP32 (firmware %s)\n", FIRMWARE_VERSION);
  Serial.println("Comandos:");
  Serial.println("  p          - verifica a comunicacao (PING)");
  Serial.println("  a          - le e mostra o angulo atual do encoder");
  Serial.println("  v          - liga/desliga a posicao ao vivo (atualiza a cada 100 ms)");
  Serial.println("  m 180      - move para 180 graus (0 a 360)");
  Serial.println("  m          - pede a posicao no proximo envio");
  Serial.println("  l          - inicia o registro (ensinar); torque desligado");
  Serial.println("  r          - reproduz com o numero de repeticoes configurado");
  Serial.println("  r 10       - reproduz 10 vezes; r loop = continuo ate receber x");
  Serial.println("  x          - para o registro ou a reproducao (servo segura a posicao)");
  Serial.println("  e          - EMERGENCIA: para tudo e desliga o torque");
  Serial.println("  d          - imprime as amostras em CSV no Monitor Serial");
  Serial.println("  c          - apaga a trajetoria da RAM e da flash");
  Serial.println("  s          - salva a trajetoria atual na flash");
  Serial.println("  u          - importa CSV: envie tempo_ms,ticks_continuos e finalize com fim");
  Serial.println("  o          - desabilita o torque do servo");
  Serial.println("  vel 60     - velocidade da reproducao em % (10 a 100)");
  Serial.println("  rep 5      - repeticoes padrao (0 = continuo)");
  Serial.println("  zero       - define a posicao atual como neutra (0 graus)");
  Serial.println("  inv 0|1    - inverte o sentido exibido do angulo");
  Serial.println("  info       - resumo da trajetoria e ajustes (@I)");
  Serial.println("  h          - mostra esta ajuda");
}

bool stopActivity() {
  bool stopped = false;
  if (logging) {
    finishRecording("Registro encerrado");
    stopped = true;
  }
  if (playing) {
    playing = false;
    movingToPlaybackStart = false;
    currentRepetition = 0;
    stopped = true;
    Serial.println("Reproducao interrompida.");
    emitEvent("PLAY_STOP");
  }
  return stopped;
}

// Lê "<palavra> <inteiro>"; devolve false se o argumento estiver ausente/inválido.
bool parseIntegerArgument(const String &command, size_t wordLength, long &value) {
  String argument = command.substring(wordLength);
  argument.trim();
  if (argument.length() == 0) return false;
  char *end = nullptr;
  value = strtol(argument.c_str(), &end, 10);
  return end != argument.c_str() && *end == '\0';
}

bool commandIs(const String &command, const char *word) {
  const size_t length = strlen(word);
  return command.length() >= length && command.substring(0, length).equalsIgnoreCase(word) &&
         (command.length() == length || command.charAt(length) == ' ');
}

// Comandos de palavra inteira (ajustes). Retorna true se tratou o comando.
bool executeSettingCommand(const String &command) {
  long value = 0;
  if (commandIs(command, "info")) {
    emitInfo();
    return true;
  }
  if (commandIs(command, "vel")) {
    if (!parseIntegerArgument(command, 3, value) || value < MIN_SPEED_PERCENT ||
        value > MAX_SPEED_PERCENT) {
      Serial.printf("Use vel %u a %u.\n", MIN_SPEED_PERCENT, MAX_SPEED_PERCENT);
      return true;
    }
    playbackSpeedPercent = static_cast<uint8_t>(value);
    storage.putUChar("vel", playbackSpeedPercent);
    Serial.printf("Velocidade da reproducao: %u%%.\n", playbackSpeedPercent);
    emitInfo();
    return true;
  }
  if (commandIs(command, "rep")) {
    if (!parseIntegerArgument(command, 3, value) || value < 0 || value > 999) {
      Serial.println("Use rep 0 a 999 (0 = continuo).");
      return true;
    }
    playbackRepetitions = static_cast<uint16_t>(value);
    storage.putUShort("reps", playbackRepetitions);
    Serial.printf("Repeticoes: %u.\n", playbackRepetitions);
    emitInfo();
    return true;
  }
  if (commandIs(command, "zero")) {
    uint16_t ticks = 0;
    if (!enableFullAngleFeedback() || !readPresentPosition(ticks)) {
      Serial.println("Falha ao ler a posicao para definir o neutro.");
      return true;
    }
    neutralTicks = decodeSignedPosition(ticks);
    storage.putInt("zero", neutralTicks);
    Serial.printf("Posicao neutra definida em %ld ticks.\n", neutralTicks);
    emitInfo();
    return true;
  }
  if (commandIs(command, "inv")) {
    if (!parseIntegerArgument(command, 3, value) || (value != 0 && value != 1)) {
      Serial.println("Use inv 0 ou inv 1.");
      return true;
    }
    invertDirection = value == 1;
    storage.putBool("inv", invertDirection);
    Serial.printf("Sentido %s.\n", invertDirection ? "invertido" : "normal");
    emitInfo();
    return true;
  }
  return false;
}

void executeCommand(String command) {
  command.trim();
  if (livePositionEnabled && command.length() != 0) {
    Serial.println();
  }
  if (command.length() == 0) {
    return;
  }

  if (uploadingSamples) {
    processUploadedSample(command);
    return;
  }

  if (awaitingMoveTarget) {
    awaitingMoveTarget = false;
    char *end = nullptr;
    const float degrees = strtof(command.c_str(), &end);
    if (end == command.c_str() || *end != '\0') {
      Serial.println("Posicao invalida. Use um numero entre 0 e 360.");
      return;
    }
    moveToDegrees(degrees);
    return;
  }

  if (executeSettingCommand(command)) return;

  const char action = tolower(command.charAt(0));
  switch (action) {
    case 'p':
      if (!pingServo()) Serial.println("Nenhuma resposta valida do servo.");
      break;
    case 'a':
      showCurrentAngle();
      break;
    case 'v':
      livePositionEnabled = !livePositionEnabled;
      lastLivePositionAt = 0;
      Serial.println(livePositionEnabled
          ? "Posicao ao vivo ativada. Envie v novamente para parar."
          : "Posicao ao vivo desativada.");
      break;
    case 'm': {
      String argument = command.substring(1);
      argument.trim();
      if (argument.length() == 0) {
        awaitingMoveTarget = true;
        Serial.println("Digite a posicao desejada em graus (0 a 360):");
        break;
      }
      char *end = nullptr;
      const float degrees = strtof(argument.c_str(), &end);
      if (end == argument.c_str() || *end != '\0') {
        Serial.println("Posicao invalida. Use, por exemplo, m 180.");
        break;
      }
      moveToDegrees(degrees);
      break;
    }
    case 'l':
      if (playing) {
        Serial.println("Pare a reproducao antes de registrar.");
        break;
      }
      // A trajetória deve refletir o movimento manual, sem o servo tentar
      // segurar ou corrigir a posição durante a gravação.
      if (!setTorque(false)) {
        Serial.println("Falha ao desligar o torque; registro nao iniciado.");
        emitEvent("REC_ERROR");
        break;
      }
      if (!enableFullAngleFeedback()) {
        Serial.println("Registro nao iniciado: o sentido da rotacao nao pode ser preservado.");
        emitEvent("REC_ERROR");
        break;
      }
      clearTrajectory(false);
      loggingStartedAt = millis();
      lastLogAt = 0;
      logging = true;
      Serial.println("Torque desligado. Registro iniciado (100 ms por amostra). Use x para parar.");
      emitEvent("REC_START");
      break;
    case 'r': {
      String argument = command.substring(1);
      argument.trim();
      long repetitions = playbackRepetitions;
      if (argument.equalsIgnoreCase("loop")) {
        repetitions = 0;
      } else if (argument.length() != 0) {
        char *end = nullptr;
        repetitions = strtol(argument.c_str(), &end, 10);
        if (end == argument.c_str() || *end != '\0' || repetitions < 0 || repetitions > 999) {
          Serial.println("Opcao de reproducao invalida. Use r, r 10 ou r loop.");
          break;
        }
      }
      if (playing) {
        Serial.println("Reproducao ja em andamento.");
        break;
      }
      playbackRepetitions = static_cast<uint16_t>(repetitions);
      currentRepetition = 1;
      if (repetitions == 0) Serial.println("Repeticao continua ativada. Use x para parar.");
      startPlayback();
      if (!playing) currentRepetition = 0;
      break;
    }
    case 'x':
      if (!stopActivity()) Serial.println("Nada em execucao.");
      break;
    case 'e':
      stopActivity();
      if (setTorque(false)) {
        Serial.println("EMERGENCIA: movimento parado e torque desligado.");
      } else {
        Serial.println("EMERGENCIA: movimento parado, mas falha ao desligar o torque!");
      }
      emitEvent("ESTOP", torqueEnabled ? 0 : 1);
      break;
    case 'd':
      dumpSamplesAsCsv();
      break;
    case 'c':
      if (logging || playing) {
        Serial.println("Pare o registro ou a reproducao antes de apagar.");
        break;
      }
      clearTrajectory(true);
      Serial.println("Trajetoria apagada da RAM e da flash.");
      emitEvent("CLEARED");
      emitInfo();
      break;
    case 's':
      if (sampleCount < 2) Serial.println("Nada para salvar.");
      else saveTrajectory();
      emitInfo();
      break;
    case 'u':
      if (logging || playing) {
        Serial.println("Pare o registro ou a reproducao antes de importar.");
        break;
      }
      clearTrajectory(false);
      uploadingSamples = true;
      Serial.println("Importacao iniciada. Envie tempo_ms,ticks_continuos; finalize com fim.");
      break;
    case 'o':
      if (setTorque(false)) Serial.println("Torque desabilitado.");
      else Serial.println("Falha ao desabilitar torque.");
      break;
    case 'h':
      printHelp();
      break;
    default:
      Serial.println("Comando invalido. Digite h para ajuda.");
      break;
  }
}

void processCommand() {
  static String inputBuffer;

  while (Serial.available()) {
    const char character = static_cast<char>(Serial.read());
    if (character == '\r' || character == '\n') {
      if (inputBuffer.length() != 0) {
        executeCommand(inputBuffer);
        inputBuffer = "";
      }
    } else if (character == '\b' || character == 127) {
      if (inputBuffer.length() != 0) inputBuffer.remove(inputBuffer.length() - 1);
    } else if (character >= 32 && character <= 126) {
      inputBuffer += character;
    }
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(100);
  servoBus.begin(SERVO_BAUD, SERIAL_8N1, SERVO_RX_PIN, SERVO_TX_PIN);
  storage.begin("ortese", false);
  loadSettings();
  loadTrajectory();

  delay(300);
  printHelp();
  if (!pingServo()) {
    Serial.println("Servo nao encontrado. Confirme a alimentacao e a ligacao TTL.");
  }
  emitInfo();
}

void loop() {
  processCommand();

  if (logging && millis() - lastLogAt >= LOG_INTERVAL_MS) {
    lastLogAt = millis();
    recordSample();
  }
  updatePlayback();
  updateLivePosition();
  updateTelemetry();
}
