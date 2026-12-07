/**
 * @file Sts3250.h
 * @brief Servo Feetech STS3250: registradores e operações de alto nível.
 */
#pragma once

#include <Arduino.h>

#include "FeetechBus.h"

/**
 * @brief Estado do servo lido de uma só vez (registradores 56 a 68).
 */
struct ServoTelemetry {
  bool valid = false;          ///< false se a última leitura falhou.
  uint16_t positionRaw = 0;    ///< Posição atual (sinal + magnitude).
  uint16_t goalRaw = 0;        ///< Posição alvo (sinal + magnitude).
  uint16_t speedRaw = 0;       ///< Velocidade atual (sinal + magnitude).
  uint16_t loadRaw = 0;        ///< Carga; bits 0–9 = magnitude em 0,1%.
  uint8_t voltageDeciVolts = 0;  ///< Tensão de alimentação em décimos de volt.
  uint8_t temperatureCelsius = 0;  ///< Temperatura interna.
  uint8_t status = 0;          ///< Byte de falhas do servo (0 = sem falhas).
  bool moving = false;         ///< true enquanto o servo se move.
};

/**
 * @brief Operações do STS3250 usadas pela órtese.
 *
 * Mantém o estado do torque e a unidade de velocidade configurada no servo.
 * Mensagens de diagnóstico são escritas em um `Print` injetado.
 */
class Sts3250 {
 public:
  /**
   * @param bus Barramento já inicializado.
   * @param log Saída para mensagens de diagnóstico (normalmente `Serial`).
   */
  Sts3250(FeetechBus &bus, Print &log);

  /**
   * @brief Verifica se o servo responde.
   * @param[out] status Byte de erro devolvido.
   * @return true se houve resposta.
   */
  bool ping(uint8_t &status) { return bus_.ping(status); }

  /**
   * @brief Lê a posição atual.
   * @param[out] raw Posição bruta (sinal + magnitude).
   * @return true em caso de sucesso.
   */
  bool readPosition(uint16_t &raw);

  /**
   * @brief Lê posição, velocidade, carga, tensão, temperatura e status.
   * @param[out] telemetry Estrutura preenchida; `valid` indica sucesso.
   * @return true em caso de sucesso.
   */
  bool readTelemetry(ServoTelemetry &telemetry);

  /**
   * @brief Liga ou desliga o torque.
   * @param enabled true para segurar a posição; false deixa o eixo livre.
   * @return true se o servo confirmou.
   */
  bool setTorque(bool enabled);

  /**
   * @brief Comanda uma posição com velocidade controlada.
   * @param ticks Alvo em ticks contínuos (−32767 a 32767).
   * @param speed Velocidade na unidade configurada no servo.
   * @return true se o servo confirmou. Liga o torque como efeito colateral.
   */
  bool commandPosition(int32_t ticks, uint16_t speed);

  /**
   * @brief Garante o modo de trajeto: feedback completo e posição multivolta.
   *
   * Lê a configuração da EEPROM e, se necessário, ativa o bit de feedback
   * completo e zera os limites de posição (0/0 = multivolta). Também atualiza
   * a unidade de velocidade (ver usesFineSpeedUnit()).
   *
   * @return true se o modo está ativo.
   */
  bool ensurePathMode();

  /// @return true se o último comando confirmou torque ligado.
  bool torqueEnabled() const { return torqueEnabled_; }

  /// @return true se o servo usa a unidade fina de velocidade (0,0146 RPM).
  bool usesFineSpeedUnit() const { return fineSpeedUnit_; }

  /// @return RPM representado por uma unidade de velocidade.
  float speedUnitRpm() const { return fineSpeedUnit_ ? 0.0146f : 0.732f; }

 private:
  static constexpr uint8_t ADDR_MIN_POSITION_LIMIT = 9;
  static constexpr uint8_t ADDR_MAX_POSITION_LIMIT = 11;
  static constexpr uint8_t ADDR_PHASE = 18;
  static constexpr uint8_t ADDR_TORQUE_ENABLE = 40;
  static constexpr uint8_t ADDR_ACCELERATION = 41;
  static constexpr uint8_t ADDR_LOCK_FLAG = 55;
  static constexpr uint8_t ADDR_PRESENT_POSITION = 56;
  static constexpr uint8_t TELEMETRY_LENGTH = 13;
  /// Bit 4 de Phase: feedback de ângulo completo (com sentido).
  static constexpr uint8_t PHASE_FULL_ANGLE_FEEDBACK = 0x10;
  /// Bit 2 de Phase: velocidade em 0,0146 RPM em vez de 0,732 RPM.
  static constexpr uint8_t PHASE_FINE_SPEED = 0x04;

  FeetechBus &bus_;
  Print &log_;
  bool torqueEnabled_ = false;
  bool fineSpeedUnit_ = false;
};
