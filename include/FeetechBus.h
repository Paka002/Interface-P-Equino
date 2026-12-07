/**
 * @file FeetechBus.h
 * @brief Protocolo binário Feetech SCS/STS sobre UART half-duplex.
 */
#pragma once

#include <Arduino.h>

/**
 * @brief Comunicação de baixo nível com um servo Feetech (SCS/STS).
 *
 * Monta pacotes `FF FF ID LEN INSTR PARAMS... CHECKSUM`, envia pela UART e
 * valida a resposta. Não conhece o significado dos registradores: isso fica com
 * a classe do servo (ver Sts3250).
 */
class FeetechBus {
 public:
  /**
   * @param serial UART ligada ao adaptador FE-URT-2.
   * @param servoId ID do servo endereçado por este barramento.
   * @param timeoutMs Tempo máximo de espera por uma resposta.
   */
  FeetechBus(HardwareSerial &serial, uint8_t servoId, uint32_t timeoutMs);

  /**
   * @brief Inicializa a UART.
   * @param baud Baud rate do barramento.
   * @param rxPin Pino RX da ESP32.
   * @param txPin Pino TX da ESP32.
   */
  void begin(uint32_t baud, int rxPin, int txPin);

  /**
   * @brief Envia PING.
   * @param[out] status Byte de erro devolvido pelo servo (0 = sem erro).
   * @return true se chegou uma resposta válida.
   */
  bool ping(uint8_t &status);

  /**
   * @brief Lê registradores consecutivos.
   * @param address Primeiro registrador.
   * @param[out] out Destino dos bytes lidos.
   * @param length Quantidade de bytes (até 13).
   * @return true se a resposta for válida e sem erro.
   */
  bool read(uint8_t address, uint8_t *out, uint8_t length);

  /**
   * @brief Lê um registrador de 8 bits.
   * @param address Registrador.
   * @param[out] value Valor lido.
   * @return true em caso de sucesso.
   */
  bool readByte(uint8_t address, uint8_t &value);

  /**
   * @brief Lê um registrador de 16 bits (little-endian).
   * @param address Primeiro byte do registrador.
   * @param[out] value Valor lido.
   * @return true em caso de sucesso.
   */
  bool readWord(uint8_t address, uint16_t &value);

  /**
   * @brief Escreve registradores consecutivos e aguarda a confirmação.
   * @param address Primeiro registrador.
   * @param data Bytes a escrever.
   * @param length Quantidade de bytes (até 9).
   * @return true se o servo confirmou sem erro.
   */
  bool write(uint8_t address, const uint8_t *data, uint8_t length);

 private:
  static constexpr uint8_t INST_PING = 0x01;
  static constexpr uint8_t INST_READ = 0x02;
  static constexpr uint8_t INST_WRITE = 0x03;
  static constexpr uint8_t MAX_WRITE_BYTES = 9;
  static constexpr uint8_t MAX_READ_BYTES = 13;

  /// Resposta decodificada: `data` contém erro, parâmetros e checksum.
  struct Response {
    uint8_t id;
    uint8_t length;
    uint8_t data[16];
  };

  /// Soma de verificação Feetech: complemento da soma dos bytes.
  static uint8_t checksum(const uint8_t *data, size_t length);

  void discardInput();
  void sendPacket(uint8_t instruction, const uint8_t *parameters = nullptr,
                  uint8_t parameterCount = 0);
  bool readResponse(Response &response);

  HardwareSerial &serial_;
  const uint8_t servoId_;
  const uint32_t timeoutMs_;
};
