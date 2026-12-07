/**
 * @file PositionMath.h
 * @brief Conversões de posição do encoder do STS3250.
 *
 * O servo representa posições com sinal usando o bit 15 (sinal + magnitude) e
 * 4096 ticks por volta. Durante a gravação, a posição é "desenrolada" em ticks
 * contínuos para que a passagem 4095 → 0 não pareça uma volta inteira.
 */
#pragma once

#include <Arduino.h>

/**
 * @namespace position
 * @brief Funções puras de conversão entre ticks, graus e formato do servo.
 */
namespace position {

constexpr uint16_t MAX_TICKS = 4095;                ///< Maior posição em uma volta.
constexpr int32_t TICKS_PER_TURN = MAX_TICKS + 1;   ///< Ticks em 360°.
constexpr int32_t MAX_SIGNED_TICKS = 32767;         ///< Limite do registrador com sinal.

/**
 * @brief Codifica ticks com sinal no formato do servo (bit 15 = negativo).
 * @param ticks Posição com sinal.
 * @return Valor de 16 bits pronto para o registrador.
 */
inline uint16_t encodeSigned(int32_t ticks) {
  return ticks < 0 ? static_cast<uint16_t>(0x8000 | -ticks) : static_cast<uint16_t>(ticks);
}

/**
 * @brief Decodifica um registrador de posição/velocidade com sinal.
 * @param raw Valor bruto (bit 15 = sinal, bits 0–14 = magnitude).
 * @return Valor com sinal.
 */
inline int32_t decodeSigned(uint16_t raw) {
  const int32_t magnitude = raw & 0x7FFF;
  return (raw & 0x8000) ? -magnitude : magnitude;
}

/**
 * @brief Converte ticks contínuos em graus.
 * @param ticks Posição em ticks.
 * @return Ângulo em graus.
 */
inline float ticksToDegrees(int32_t ticks) {
  return static_cast<float>(ticks) * 360.0f / MAX_TICKS;
}

/**
 * @brief Converte um registrador bruto de posição em graus.
 * @param raw Valor bruto lido do servo.
 * @return Ângulo em graus.
 */
inline float rawToDegrees(uint16_t raw) { return ticksToDegrees(decodeSigned(raw)); }

/**
 * @brief Converte graus (0–360) em ticks absolutos, arredondando.
 * @param degrees Ângulo em graus.
 * @return Posição em ticks.
 */
inline int32_t degreesToTicks(float degrees) {
  return static_cast<int32_t>((degrees * MAX_TICKS / 360.0f) + 0.5f);
}

/**
 * @brief Escolhe a representação de @p ticks (separada por voltas inteiras)
 *        mais próxima de @p reference.
 *
 * Evita que 0 e 4095 sejam interpretados como uma volta completa de diferença.
 *
 * @param ticks Posição a ajustar.
 * @param reference Posição de referência.
 * @return Posição equivalente mais próxima da referência.
 */
inline int32_t nearestEquivalent(int32_t ticks, int32_t reference) {
  while (ticks - reference > MAX_TICKS / 2) ticks -= TICKS_PER_TURN;
  while (reference - ticks > MAX_TICKS / 2) ticks += TICKS_PER_TURN;
  return ticks;
}

/**
 * @brief Distância absoluta entre duas posições.
 * @param a Primeira posição.
 * @param b Segunda posição.
 * @return |a − b|.
 */
inline uint32_t distance(int32_t a, int32_t b) {
  return a > b ? static_cast<uint32_t>(a - b) : static_cast<uint32_t>(b - a);
}

}  // namespace position
