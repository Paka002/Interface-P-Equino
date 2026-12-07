/**
 * @file Trajectory.h
 * @brief Trajetória ensinada: sequência de amostras de tempo e posição.
 */
#pragma once

#include <Arduino.h>

#include "Config.h"

/**
 * @brief Um ponto da trajetória.
 */
struct TrajectorySample {
  uint32_t timeMs;          ///< Tempo desde o início da gravação.
  uint16_t rawTicks;        ///< Posição bruta lida do servo (sinal + magnitude).
  int32_t continuousTicks;  ///< Posição desenrolada, sem saltos de volta.
};

/**
 * @brief Buffer de tamanho fixo com as amostras da trajetória.
 *
 * Usa memória estática (sem alocação dinâmica), com capacidade
 * config::MAX_SAMPLES.
 */
class Trajectory {
 public:
  /// Capacidade máxima de amostras.
  static constexpr size_t CAPACITY = config::MAX_SAMPLES;

  /// Remove todas as amostras.
  void clear() { count_ = 0; }

  /**
   * @brief Acrescenta uma amostra ao final.
   * @param sample Amostra a acrescentar.
   * @return false se a trajetória já estiver cheia.
   */
  bool append(const TrajectorySample &sample);

  /// @return Quantidade de amostras.
  size_t size() const { return count_; }

  /// @return true se não houver amostras.
  bool empty() const { return count_ == 0; }

  /// @return true se a capacidade foi atingida.
  bool full() const { return count_ >= CAPACITY; }

  /// @return true se houver movimento a reproduzir (ao menos 2 amostras).
  bool playable() const { return count_ >= 2; }

  /**
   * @brief Acesso a uma amostra (sem verificação de limites).
   * @param index Índice de 0 a size() − 1.
   * @return Referência à amostra.
   */
  const TrajectorySample &operator[](size_t index) const { return samples_[index]; }

  /// @return Tempo da última amostra (duração total), ou 0 se vazia.
  uint32_t durationMs() const { return count_ ? samples_[count_ - 1].timeMs : 0; }

  /**
   * @brief Calcula os extremos de posição contínua.
   * @param[out] minimum Menor posição (0 se vazia).
   * @param[out] maximum Maior posição (0 se vazia).
   */
  void range(int32_t &minimum, int32_t &maximum) const;

 private:
  TrajectorySample samples_[CAPACITY];
  size_t count_ = 0;
};
