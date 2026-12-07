/**
 * @file OrthosisController.h
 * @brief Aplicação da órtese: liga os componentes e interpreta os comandos.
 */
#pragma once

#include <Arduino.h>

#include "CommandReader.h"
#include "DeviceStorage.h"
#include "FeetechBus.h"
#include "SerialProtocol.h"
#include "Sts3250.h"
#include "Trajectory.h"
#include "TrajectoryPlayer.h"
#include "TrajectoryRecorder.h"

/**
 * @brief Objeto principal do firmware.
 *
 * É dono de todos os componentes e os conecta:
 *
 * - FeetechBus → Sts3250: acesso ao servo;
 * - TrajectoryRecorder / TrajectoryPlayer: ensinar e executar;
 * - DeviceStorage: trajetória e ajustes na flash;
 * - CommandReader / SerialProtocol: entrada de comandos e saída serial.
 *
 * Os comandos aceitos estão em SerialProtocol::help() e no README.
 */
class OrthosisController {
 public:
  /**
   * @param console Porta de comandos e mensagens (USB CDC).
   * @param servoSerial UART ligada ao adaptador do servo.
   */
  OrthosisController(Stream &console, HardwareSerial &servoSerial);

  /// Inicializa hardware, carrega dados da flash e anuncia o estado.
  void begin();

  /// Executa um ciclo: comandos, gravação, reprodução e telemetria.
  void update();

 private:
  /// @name Interpretação de comandos
  /// @{
  void handleLine(String line);
  bool handleSettingCommand(const String &command);
  void handleUploadLine(const String &line);
  void handleMoveTarget(const String &text);
  void commandRecord();
  void commandPlay(const String &command);
  void commandStop();
  void commandEmergencyStop();
  void commandClear();
  void commandSave();
  void commandUpload();
  void commandTorqueOff();
  void commandPing();
  void commandShowAngle();
  void commandToggleLivePosition();
  void commandMove(const String &command);
  void commandSpeed(const String &command);
  void commandRepetitions(const String &command);
  void commandZero();
  void commandInvert(const String &command);
  /// @}

  /// @name Ações compartilhadas entre comandos
  /// @{
  bool stopActivity();
  void finishRecording(const char *reason);
  bool saveTrajectory();
  void loadTrajectory();
  void clearTrajectory(bool fromFlash);
  bool moveToDegrees(float degrees);
  /// @}

  /// @name Saída periódica
  /// @{
  void updateRecorder();
  void updateLivePosition();
  void updateTelemetry();
  void emitInfo();
  /// @}

  Stream &console_;
  SerialProtocol protocol_;
  CommandReader reader_;
  FeetechBus bus_;
  Sts3250 servo_;
  Trajectory trajectory_;
  DeviceStorage storage_;
  DeviceSettings settings_;
  TrajectoryRecorder recorder_;
  TrajectoryPlayer player_;
  ServoTelemetry telemetry_;

  bool trajectoryStored_ = false;    ///< A trajetória atual está na flash.
  bool uploading_ = false;           ///< Recebendo linhas do comando `u`.
  bool awaitingMoveTarget_ = false;  ///< `m` sem argumento: próximo envio é o ângulo.
  bool livePosition_ = false;        ///< Comando `v` ativo.
  uint32_t lastLivePositionAt_ = 0;
  uint32_t lastTelemetryAt_ = 0;
};
