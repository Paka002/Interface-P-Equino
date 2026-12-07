/**
 * @file TrajectoryPlayer.h
 * @brief Modo "executar": reproduz a trajetória ensinada.
 */
#pragma once

#include <Arduino.h>

#include "DeviceStorage.h"
#include "SerialProtocol.h"
#include "Sts3250.h"
#include "Trajectory.h"

/**
 * @brief Reproduz a trajetória com repetições e velocidade ajustável.
 *
 * Cada repetição tem duas fases:
 * 1. **Ida ao ponto inicial**: comanda a primeira amostra e espera o servo
 *    chegar (com tolerância e tempo limite).
 * 2. **Reprodução**: no instante de cada amostra, comanda a posição seguinte
 *    com a velocidade necessária para chegar a tempo. O relógio da trajetória
 *    anda em `speedPercent`% do tempo real.
 *
 * Ao fim, espera o servo alcançar o último ponto e inicia a próxima repetição,
 * até completar `repetitions` (0 = contínuo).
 *
 * As coordenadas são deslocadas por voltas inteiras para que o primeiro ponto
 * fique o mais perto possível da posição atual.
 */
class TrajectoryPlayer {
 public:
  /**
   * @param servo Servo a comandar.
   * @param trajectory Trajetória a reproduzir.
   * @param settings Ajustes lidos a cada uso (velocidade e repetições).
   * @param protocol Saída de mensagens, eventos e diagnóstico.
   */
  TrajectoryPlayer(Sts3250 &servo, const Trajectory &trajectory, const DeviceSettings &settings,
                   SerialProtocol &protocol);

  /**
   * @brief Começa a execução a partir da primeira repetição.
   * @return true se a ida ao ponto inicial começou.
   */
  bool start();

  /// Deve ser chamado a cada `loop()`.
  void update();

  /// Interrompe a execução; o servo mantém a última posição comandada.
  void stop();

  /// @return true enquanto executa (inclui a ida ao ponto inicial).
  bool playing() const { return playing_; }

  /// @return true durante a ida ao ponto inicial.
  bool movingToStart() const { return movingToStart_; }

  /// @return Repetição atual (1…), ou 0 se parado.
  uint16_t currentRepetition() const { return currentRepetition_; }

  /// @return Índice da próxima amostra a comandar.
  size_t nextSample() const { return nextSample_; }

  /// @return Tempo da trajetória (na escala ensinada) já reproduzido.
  uint32_t elapsedMs() const;

 private:
  bool beginRepetition();
  void updateMovingToStart(uint32_t now);
  void updateFinishing(uint32_t now);
  void commandNextSample(uint32_t elapsed);
  void fail(const char *message);
  bool isNear(uint16_t raw, int32_t target) const;
  uint16_t segmentSpeed(int32_t actual, int32_t from, int32_t to, uint32_t durationMs) const;

  Sts3250 &servo_;
  const Trajectory &trajectory_;
  const DeviceSettings &settings_;
  SerialProtocol &protocol_;

  bool playing_ = false;
  bool movingToStart_ = false;
  uint16_t currentRepetition_ = 0;
  size_t nextSample_ = 0;
  int32_t coordinateOffset_ = 0;  ///< Deslocamento (voltas inteiras) somado às amostras.
  uint32_t startedAt_ = 0;        ///< Início da fase de reprodução.
  uint32_t moveStartedAt_ = 0;    ///< Início da ida ao ponto inicial.
  uint32_t lastFeedbackAt_ = 0;
};
