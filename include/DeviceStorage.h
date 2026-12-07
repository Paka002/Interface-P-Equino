/**
 * @file DeviceStorage.h
 * @brief Persistência na flash (NVS) da trajetória e dos ajustes.
 */
#pragma once

#include <Arduino.h>
#include <Preferences.h>

#include "Trajectory.h"

/**
 * @brief Ajustes que sobrevivem ao desligamento da órtese.
 */
struct DeviceSettings {
  int32_t neutralTicks = 0;      ///< Posição que corresponde a 0° do tornozelo.
  bool invertDirection = false;  ///< Inverte o sinal de dorsi/plantiflexão no app.
  uint8_t speedPercent = 100;    ///< Velocidade da reprodução (% da ensinada).
  uint16_t repetitions = 1;      ///< Repetições por execução (0 = contínuo).
};

/**
 * @brief Lê e grava trajetória e ajustes na partição NVS da ESP32.
 *
 * Cada amostra é guardada de forma compacta (tempo + posição contínua, 8 bytes).
 * A posição bruta é recalculada ao carregar.
 */
class DeviceStorage {
 public:
  /**
   * @brief Abre o namespace NVS.
   * @param name Nome do namespace (até 15 caracteres).
   * @return true se a NVS foi aberta.
   */
  bool begin(const char *name);

  /**
   * @brief Salva a trajetória inteira.
   * @param trajectory Trajetória a salvar (vazia apaga a anterior).
   * @return true se tudo foi gravado.
   */
  bool saveTrajectory(const Trajectory &trajectory);

  /**
   * @brief Carrega a trajetória salva.
   * @param[out] trajectory Destino; fica vazia se não houver dados válidos.
   * @return true se uma trajetória válida foi carregada.
   */
  bool loadTrajectory(Trajectory &trajectory);

  /// Apaga a trajetória salva.
  void eraseTrajectory();

  /**
   * @brief Carrega os ajustes, com valores padrão quando ausentes.
   * @param[out] settings Destino.
   */
  void loadSettings(DeviceSettings &settings);

  /// @name Gravação individual de cada ajuste
  /// @{

  /// @brief Salva a posição neutra. @param ticks Posição que corresponde a 0°.
  void saveNeutralTicks(int32_t ticks) { preferences_.putInt(KEY_NEUTRAL, ticks); }

  /// @brief Salva o sentido de exibição. @param invert true para inverter.
  void saveInvertDirection(bool invert) { preferences_.putBool(KEY_INVERT, invert); }

  /// @brief Salva a velocidade da reprodução. @param percent 10 a 100.
  void saveSpeedPercent(uint8_t percent) { preferences_.putUChar(KEY_SPEED, percent); }

  /// @brief Salva as repetições padrão. @param repetitions 0 = contínuo.
  void saveRepetitions(uint16_t repetitions) { preferences_.putUShort(KEY_REPETITIONS, repetitions); }

  /// @}

 private:
  /// Formato gravado de cada amostra.
  struct StoredSample {
    uint32_t timeMs;
    int32_t continuousTicks;
  };

  static constexpr const char *KEY_COUNT = "n";
  static constexpr const char *KEY_SAMPLES = "traj";
  static constexpr const char *KEY_NEUTRAL = "zero";
  static constexpr const char *KEY_INVERT = "inv";
  static constexpr const char *KEY_SPEED = "vel";
  static constexpr const char *KEY_REPETITIONS = "reps";

  Preferences preferences_;
  StoredSample buffer_[Trajectory::CAPACITY];
};
