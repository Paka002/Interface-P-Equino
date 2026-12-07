/**
 * @file TrajectoryRecorder.h
 * @brief Modo "ensinar": grava o movimento feito à mão.
 */
#pragma once

#include <Arduino.h>

#include "SerialProtocol.h"
#include "Sts3250.h"
#include "Trajectory.h"

/**
 * @brief Grava a trajetória lendo o encoder em intervalos fixos.
 *
 * O torque é desligado para que o profissional mova o pé livremente. Cada
 * leitura é "desenrolada" em ticks contínuos: como o intervalo é curto
 * (100 ms), uma troca 4095 ↔ 0 representa a passagem pelo zero, e não uma volta
 * inteira.
 */
class TrajectoryRecorder {
 public:
  /// Resultado de start().
  enum class StartResult {
    Started,         ///< Gravação em andamento.
    TorqueFailed,    ///< Não foi possível soltar o motor.
    PathModeFailed,  ///< O modo de trajeto (sentido da rotação) não pôde ser ativado.
  };

  /// Resultado de update().
  enum class UpdateResult {
    Idle,     ///< Nada a fazer (inativo ou fora do intervalo).
    Sampled,  ///< Uma amostra foi lida (ou a leitura falhou e foi relatada).
    Full,     ///< A trajetória encheu; a gravação deve ser encerrada.
  };

  /**
   * @param servo Servo a ler.
   * @param trajectory Destino das amostras.
   * @param protocol Saída de mensagens e de linhas `@D,REC`.
   * @param intervalMs Período de amostragem.
   */
  TrajectoryRecorder(Sts3250 &servo, Trajectory &trajectory, SerialProtocol &protocol,
                     uint32_t intervalMs);

  /**
   * @brief Solta o motor, apaga a trajetória atual e começa a gravar.
   * @return Resultado; a trajetória só é apagada se a gravação começar.
   */
  StartResult start();

  /**
   * @brief Deve ser chamado a cada `loop()`; amostra quando chega a hora.
   * @return O que aconteceu nesta chamada.
   */
  UpdateResult update();

  /// Interrompe a gravação (a trajetória gravada é mantida).
  void stop() { active_ = false; }

  /// @return true enquanto grava.
  bool active() const { return active_; }

 private:
  UpdateResult sample();

  Sts3250 &servo_;
  Trajectory &trajectory_;
  SerialProtocol &protocol_;
  const uint32_t intervalMs_;
  bool active_ = false;
  bool hasSample_ = false;
  int32_t continuousTicks_ = 0;
  uint32_t startedAt_ = 0;
  uint32_t lastSampleAt_ = 0;
};
