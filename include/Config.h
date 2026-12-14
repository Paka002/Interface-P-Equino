/**
 * @file Config.h
 * @brief Constantes de configuração do firmware da órtese.
 *
 * Reúne pinos, temporizações e limites em um único lugar, para que ajustes de
 * hardware ou de comportamento não exijam procurar valores espalhados pelo
 * código.
 */
#pragma once

#include <Arduino.h>

/**
 * @namespace config
 * @brief Parâmetros fixos de hardware e de comportamento.
 */
namespace config {

/// Versão do firmware, informada ao aplicativo na linha `@I`.
constexpr const char *FIRMWARE_VERSION = "2.0.0";

/// Velocidade da porta USB (CDC) que fala com o app/computador.
constexpr uint32_t USB_BAUD = 115200;
/// Buffer de saída da USB nativa: cabe o CSV de 600 amostras do comando `d` (~15 KB).
constexpr size_t USB_TX_BUFFER_BYTES = 16 * 1024;

/// @name Barramento do servo (UART1 da ESP32 ligada à FE-URT-2)
/// @{
constexpr int SERVO_RX_PIN = 16;          ///< ESP32 RX <- TXD da FE-URT-2.
constexpr int SERVO_TX_PIN = 17;          ///< ESP32 TX -> RXD da FE-URT-2.
constexpr uint32_t SERVO_BAUD = 1000000;  ///< Baud rate padrão do STS3250.
constexpr uint8_t SERVO_ID = 1;           ///< ID do servo no barramento.
constexpr uint32_t RESPONSE_TIMEOUT_MS = 25;  ///< Espera máxima por resposta do servo.
/// @}

/// @name Movimento
/// @{
constexpr uint16_t DEFAULT_SPEED = 800;  ///< Velocidade (unidades do servo) dos movimentos manuais e da ida ao ponto inicial.
/// Velocidade máxima na reprodução com a unidade grossa (0,732 RPM).
constexpr uint16_t MAX_PLAYBACK_SPEED_COARSE = 1000;
/// Velocidade máxima na unidade fina: 5100 × 0,0146 RPM ≈ 74,5 RPM,
/// próximo da velocidade sem carga do STS3250.
constexpr uint16_t MAX_PLAYBACK_SPEED_FINE = 5100;
/// Aceleração: 100 × 8,79°/s² reduz o atraso nas inversões sem usar o máximo bruto.
constexpr uint8_t DEFAULT_ACCELERATION = 100;
/// Distância (ticks) para considerar que o servo chegou a um alvo.
constexpr uint16_t PLAYBACK_TOLERANCE_TICKS = 12;
/// @}

/// @name Temporizações (ms)
/// @{
constexpr uint32_t RECORD_INTERVAL_MS = 100;         ///< Período de amostragem ao ensinar.
constexpr uint32_t LIVE_POSITION_INTERVAL_MS = 100;  ///< Período do comando `v`.
constexpr uint32_t TELEMETRY_INTERVAL_MS = 250;      ///< Período das linhas `@T`.
constexpr uint32_t PLAYBACK_FEEDBACK_INTERVAL_MS = 50;  ///< Leitura de feedback ao aguardar alvos.
constexpr uint32_t MOVE_TO_START_TIMEOUT_MS = 15000;    ///< Limite para chegar ao ponto inicial.
/// @}

/// @name Trajetória e reprodução
/// @{
constexpr size_t MAX_SAMPLES = 600;          ///< 60 s a 10 amostras/s.
constexpr uint8_t MIN_SPEED_PERCENT = 10;    ///< Reprodução mais lenta permitida.
constexpr uint8_t MAX_SPEED_PERCENT = 100;   ///< Velocidade igual à ensinada.
constexpr uint16_t MAX_REPETITIONS = 999;    ///< Limite do comando `rep`.
/// @}

}  // namespace config
