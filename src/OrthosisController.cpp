/**
 * @file OrthosisController.cpp
 * @brief Implementação da aplicação da órtese.
 */
#include "OrthosisController.h"

#include "Config.h"
#include "PositionMath.h"

namespace {
constexpr const char *STORAGE_NAMESPACE = "ortese";
}  // namespace

OrthosisController::OrthosisController(Stream &console, HardwareSerial &servoSerial)
    : console_(console),
      protocol_(console),
      reader_(console),
      bus_(servoSerial, config::SERVO_ID, config::RESPONSE_TIMEOUT_MS),
      servo_(bus_, console),
      recorder_(servo_, trajectory_, protocol_, config::RECORD_INTERVAL_MS),
      player_(servo_, trajectory_, settings_, protocol_) {}

// ---------------------------------------------------------------------------
// Ciclo de vida
// ---------------------------------------------------------------------------

void OrthosisController::begin() {
  console_.setTimeout(100);
  bus_.begin(config::SERVO_BAUD, config::SERVO_RX_PIN, config::SERVO_TX_PIN);
  storage_.begin(STORAGE_NAMESPACE);
  storage_.loadSettings(settings_);
  loadTrajectory();

  delay(300);
  protocol_.help();
  uint8_t status = 0;
  if (!servo_.ping(status)) {
    protocol_.message("Servo nao encontrado. Confirme a alimentacao e a ligacao TTL.");
  }
  emitInfo();
}

void OrthosisController::update() {
  String line;
  while (reader_.poll(line)) handleLine(line);

  updateRecorder();
  player_.update();
  updateLivePosition();
  updateTelemetry();
}

// ---------------------------------------------------------------------------
// Interpretação de comandos
// ---------------------------------------------------------------------------

void OrthosisController::handleLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  // Sai da linha reescrita pelo modo ao vivo antes de responder.
  if (livePosition_) protocol_.message("");

  if (uploading_) return handleUploadLine(line);
  if (awaitingMoveTarget_) return handleMoveTarget(line);
  if (handleSettingCommand(line)) return;

  switch (tolower(line.charAt(0))) {
    case 'p': return commandPing();
    case 'a': return commandShowAngle();
    case 'v': return commandToggleLivePosition();
    case 'm': return commandMove(line);
    case 'l': return commandRecord();
    case 'r': return commandPlay(line);
    case 'x': return commandStop();
    case 'e': return commandEmergencyStop();
    case 'd': return protocol_.trajectoryCsv(trajectory_);
    case 'c': return commandClear();
    case 's': return commandSave();
    case 'u': return commandUpload();
    case 'o': return commandTorqueOff();
    case 'h': return protocol_.help();
    default: protocol_.message("Comando invalido. Digite h para ajuda.");
  }
}

bool OrthosisController::handleSettingCommand(const String &command) {
  if (CommandReader::startsWithWord(command, "info")) {
    emitInfo();
  } else if (CommandReader::startsWithWord(command, "vel")) {
    commandSpeed(command);
  } else if (CommandReader::startsWithWord(command, "rep")) {
    commandRepetitions(command);
  } else if (CommandReader::startsWithWord(command, "zero")) {
    commandZero();
  } else if (CommandReader::startsWithWord(command, "inv")) {
    commandInvert(command);
  } else {
    return false;
  }
  return true;
}

void OrthosisController::handleUploadLine(const String &line) {
  if (line.equalsIgnoreCase("fim")) {
    uploading_ = false;
    protocol_.messagef("Importacao concluida: %u amostras. Use r para reproduzir.\n",
                       static_cast<unsigned int>(trajectory_.size()));
    protocol_.event("UPLOAD_DONE", static_cast<long>(trajectory_.size()));
    if (trajectory_.playable()) saveTrajectory();
    emitInfo();
    return;
  }
  if (trajectory_.full()) {
    uploading_ = false;
    protocol_.message("Importacao interrompida: buffer cheio.");
    return;
  }

  const int comma = line.indexOf(',');
  if (comma < 1 || comma == static_cast<int>(line.length()) - 1) {
    protocol_.message("Amostra invalida. Use tempo_ms,ticks_continuos ou fim.");
    return;
  }
  char *end = nullptr;
  const String timeText = line.substring(0, comma);
  const uint32_t timeMs = strtoul(timeText.c_str(), &end, 10);
  if (*end != '\0') {
    protocol_.message("Tempo invalido na importacao.");
    return;
  }
  long ticks = 0;
  if (!CommandReader::parseInteger(line.substring(comma + 1), ticks) ||
      ticks < -position::MAX_SIGNED_TICKS || ticks > position::MAX_SIGNED_TICKS) {
    protocol_.message("Posicao invalida na importacao.");
    return;
  }
  trajectory_.append({timeMs, position::encodeSigned(ticks), static_cast<int32_t>(ticks)});
}

void OrthosisController::handleMoveTarget(const String &text) {
  awaitingMoveTarget_ = false;
  float degrees = 0;
  if (!CommandReader::parseFloat(text, degrees)) {
    protocol_.message("Posicao invalida. Use um numero entre 0 e 360.");
    return;
  }
  moveToDegrees(degrees);
}

void OrthosisController::commandPing() {
  uint8_t status = 0;
  if (servo_.ping(status)) {
    protocol_.messagef("STS3250 ID %u respondeu (status 0x%02X).\n", config::SERVO_ID, status);
    if (status == 0) return;
  }
  protocol_.message("Nenhuma resposta valida do servo.");
}

void OrthosisController::commandShowAngle() {
  uint16_t raw = 0;
  if (!servo_.readPosition(raw)) {
    protocol_.message("Falha ao ler o encoder. Verifique ID, baud rate e cabos.");
    return;
  }
  protocol_.position(raw, false);
}

void OrthosisController::commandToggleLivePosition() {
  livePosition_ = !livePosition_;
  lastLivePositionAt_ = 0;
  protocol_.message(livePosition_ ? "Posicao ao vivo ativada. Envie v novamente para parar."
                                  : "Posicao ao vivo desativada.");
}

void OrthosisController::commandMove(const String &command) {
  const String text = CommandReader::argument(command, 1);
  if (text.length() == 0) {
    awaitingMoveTarget_ = true;
    protocol_.message("Digite a posicao desejada em graus (0 a 360):");
    return;
  }
  float degrees = 0;
  if (!CommandReader::parseFloat(text, degrees)) {
    protocol_.message("Posicao invalida. Use, por exemplo, m 180.");
    return;
  }
  moveToDegrees(degrees);
}

void OrthosisController::commandRecord() {
  if (player_.playing()) {
    protocol_.message("Pare a reproducao antes de registrar.");
    return;
  }
  switch (recorder_.start()) {
    case TrajectoryRecorder::StartResult::TorqueFailed:
      protocol_.message("Falha ao desligar o torque; registro nao iniciado.");
      protocol_.event("REC_ERROR");
      return;
    case TrajectoryRecorder::StartResult::PathModeFailed:
      protocol_.message("Registro nao iniciado: o sentido da rotacao nao pode ser preservado.");
      protocol_.event("REC_ERROR");
      return;
    case TrajectoryRecorder::StartResult::Started:
      protocol_.message(
          "Torque desligado. Registro iniciado (100 ms por amostra). Use x para parar.");
      protocol_.event("REC_START");
      return;
  }
}

void OrthosisController::commandPlay(const String &command) {
  const String text = CommandReader::argument(command, 1);
  long repetitions = settings_.repetitions;
  if (text.equalsIgnoreCase("loop")) {
    repetitions = 0;
  } else if (text.length() != 0 &&
             (!CommandReader::parseInteger(text, repetitions) || repetitions < 0 ||
              repetitions > config::MAX_REPETITIONS)) {
    protocol_.message("Opcao de reproducao invalida. Use r, r 10 ou r loop.");
    return;
  }
  if (player_.playing()) {
    protocol_.message("Reproducao ja em andamento.");
    return;
  }
  if (recorder_.active()) {
    protocol_.message("Pare o registro antes de reproduzir.");
    return;
  }
  // `r N` vale para esta execução e para as próximas, mas não é salvo na flash.
  settings_.repetitions = static_cast<uint16_t>(repetitions);
  player_.start();
}

void OrthosisController::commandStop() {
  if (!stopActivity()) protocol_.message("Nada em execucao.");
}

void OrthosisController::commandEmergencyStop() {
  stopActivity();
  if (servo_.setTorque(false)) {
    protocol_.message("EMERGENCIA: movimento parado e torque desligado.");
  } else {
    protocol_.message("EMERGENCIA: movimento parado, mas falha ao desligar o torque!");
  }
  protocol_.event("ESTOP", servo_.torqueEnabled() ? 0 : 1);
}

void OrthosisController::commandClear() {
  if (recorder_.active() || player_.playing()) {
    protocol_.message("Pare o registro ou a reproducao antes de apagar.");
    return;
  }
  clearTrajectory(true);
  protocol_.message("Trajetoria apagada da RAM e da flash.");
  protocol_.event("CLEARED");
  emitInfo();
}

void OrthosisController::commandSave() {
  if (!trajectory_.playable()) {
    protocol_.message("Nada para salvar.");
  } else {
    saveTrajectory();
  }
  emitInfo();
}

void OrthosisController::commandUpload() {
  if (recorder_.active() || player_.playing()) {
    protocol_.message("Pare o registro ou a reproducao antes de importar.");
    return;
  }
  clearTrajectory(false);
  uploading_ = true;
  protocol_.message("Importacao iniciada. Envie tempo_ms,ticks_continuos; finalize com fim.");
}

void OrthosisController::commandTorqueOff() {
  protocol_.message(servo_.setTorque(false) ? "Torque desabilitado."
                                            : "Falha ao desabilitar torque.");
}

void OrthosisController::commandSpeed(const String &command) {
  long value = 0;
  if (!CommandReader::parseInteger(CommandReader::argument(command, 3), value) ||
      value < config::MIN_SPEED_PERCENT || value > config::MAX_SPEED_PERCENT) {
    protocol_.messagef("Use vel %u a %u.\n", config::MIN_SPEED_PERCENT, config::MAX_SPEED_PERCENT);
    return;
  }
  settings_.speedPercent = static_cast<uint8_t>(value);
  storage_.saveSpeedPercent(settings_.speedPercent);
  protocol_.messagef("Velocidade da reproducao: %u%%.\n", settings_.speedPercent);
  emitInfo();
}

void OrthosisController::commandRepetitions(const String &command) {
  long value = 0;
  if (!CommandReader::parseInteger(CommandReader::argument(command, 3), value) || value < 0 ||
      value > config::MAX_REPETITIONS) {
    protocol_.message("Use rep 0 a 999 (0 = continuo).");
    return;
  }
  settings_.repetitions = static_cast<uint16_t>(value);
  storage_.saveRepetitions(settings_.repetitions);
  protocol_.messagef("Repeticoes: %u.\n", settings_.repetitions);
  emitInfo();
}

void OrthosisController::commandZero() {
  uint16_t raw = 0;
  if (!servo_.ensurePathMode() || !servo_.readPosition(raw)) {
    protocol_.message("Falha ao ler a posicao para definir o neutro.");
    return;
  }
  settings_.neutralTicks = position::decodeSigned(raw);
  storage_.saveNeutralTicks(settings_.neutralTicks);
  protocol_.messagef("Posicao neutra definida em %ld ticks.\n",
                     static_cast<long>(settings_.neutralTicks));
  emitInfo();
}

void OrthosisController::commandInvert(const String &command) {
  long value = 0;
  if (!CommandReader::parseInteger(CommandReader::argument(command, 3), value) ||
      (value != 0 && value != 1)) {
    protocol_.message("Use inv 0 ou inv 1.");
    return;
  }
  settings_.invertDirection = value == 1;
  storage_.saveInvertDirection(settings_.invertDirection);
  protocol_.messagef("Sentido %s.\n", settings_.invertDirection ? "invertido" : "normal");
  emitInfo();
}

// ---------------------------------------------------------------------------
// Ações compartilhadas
// ---------------------------------------------------------------------------

bool OrthosisController::stopActivity() {
  bool stopped = false;
  if (recorder_.active()) {
    finishRecording("Registro encerrado");
    stopped = true;
  }
  if (player_.playing()) {
    player_.stop();
    stopped = true;
    protocol_.message("Reproducao interrompida.");
    protocol_.event("PLAY_STOP");
  }
  return stopped;
}

void OrthosisController::finishRecording(const char *reason) {
  recorder_.stop();
  protocol_.messagef("%s: %u amostras.\n", reason, static_cast<unsigned int>(trajectory_.size()));
  protocol_.event("REC_STOP", static_cast<long>(trajectory_.size()));
  // Duas amostras são o mínimo para haver movimento a reproduzir.
  if (trajectory_.playable()) saveTrajectory();
  emitInfo();
}

bool OrthosisController::saveTrajectory() {
  const bool success = storage_.saveTrajectory(trajectory_);
  trajectoryStored_ = success && !trajectory_.empty();
  if (success) {
    protocol_.messagef("Trajetoria salva na flash (%u amostras).\n",
                       static_cast<unsigned int>(trajectory_.size()));
    protocol_.event("SAVED", static_cast<long>(trajectory_.size()));
  } else {
    protocol_.message("Falha ao salvar a trajetoria na flash.");
    protocol_.event("SAVE_ERROR");
  }
  return success;
}

void OrthosisController::loadTrajectory() {
  trajectoryStored_ = storage_.loadTrajectory(trajectory_);
  if (trajectoryStored_) {
    protocol_.messagef("Trajetoria carregada da flash: %u amostras.\n",
                       static_cast<unsigned int>(trajectory_.size()));
  }
}

void OrthosisController::clearTrajectory(bool fromFlash) {
  trajectory_.clear();
  if (fromFlash) {
    storage_.eraseTrajectory();
    trajectoryStored_ = false;
  }
}

bool OrthosisController::moveToDegrees(float degrees) {
  if (degrees < 0.0f || degrees > 360.0f) {
    protocol_.message("Angulo deve estar entre 0 e 360 graus.");
    return false;
  }
  const int32_t ticks = position::degreesToTicks(degrees);
  if (!servo_.setTorque(true)) {
    protocol_.message("Falha ao habilitar torque.");
    return false;
  }
  if (!servo_.commandPosition(ticks, config::DEFAULT_SPEED)) {
    protocol_.message("Falha ao enviar o alvo de posicao.");
    return false;
  }
  protocol_.messagef("Alvo: %.2f graus (%ld ticks).\n", degrees, static_cast<long>(ticks));
  return true;
}

// ---------------------------------------------------------------------------
// Saída periódica
// ---------------------------------------------------------------------------

void OrthosisController::updateRecorder() {
  if (recorder_.update() == TrajectoryRecorder::UpdateResult::Full) {
    finishRecording("Tempo maximo atingido; registro encerrado");
  }
}

void OrthosisController::updateLivePosition() {
  if (!livePosition_ || millis() - lastLivePositionAt_ < config::LIVE_POSITION_INTERVAL_MS) return;
  lastLivePositionAt_ = millis();
  uint16_t raw = 0;
  if (servo_.readPosition(raw)) protocol_.position(raw, true);
}

void OrthosisController::updateTelemetry() {
  if (millis() - lastTelemetryAt_ < config::TELEMETRY_INTERVAL_MS) return;
  lastTelemetryAt_ = millis();
  servo_.readTelemetry(telemetry_);

  TelemetrySnapshot snapshot{};
  snapshot.servo = telemetry_;
  snapshot.torqueEnabled = servo_.torqueEnabled();
  snapshot.recording = recorder_.active();
  snapshot.playing = player_.playing();
  snapshot.sampleCount = trajectory_.size();
  snapshot.nextSample = player_.nextSample();
  snapshot.elapsedMs = player_.elapsedMs();
  snapshot.repetition = player_.currentRepetition();
  snapshot.repetitions = settings_.repetitions;
  snapshot.speedPercent = settings_.speedPercent;
  snapshot.movingToStart = player_.movingToStart();
  protocol_.telemetry(snapshot);
}

void OrthosisController::emitInfo() {
  InfoSnapshot snapshot{};
  snapshot.sampleCount = trajectory_.size();
  snapshot.durationMs = trajectory_.durationMs();
  trajectory_.range(snapshot.minTicks, snapshot.maxTicks);
  snapshot.stored = trajectoryStored_;
  snapshot.neutralTicks = settings_.neutralTicks;
  snapshot.invertDirection = settings_.invertDirection;
  snapshot.speedPercent = settings_.speedPercent;
  snapshot.repetitions = settings_.repetitions;
  protocol_.info(snapshot);
}
