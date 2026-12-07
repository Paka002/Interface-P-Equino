/**
 * @file FeetechBus.cpp
 * @brief Implementação do protocolo Feetech SCS/STS.
 */
#include "FeetechBus.h"

FeetechBus::FeetechBus(HardwareSerial &serial, uint8_t servoId, uint32_t timeoutMs)
    : serial_(serial), servoId_(servoId), timeoutMs_(timeoutMs) {}

void FeetechBus::begin(uint32_t baud, int rxPin, int txPin) {
  serial_.begin(baud, SERIAL_8N1, rxPin, txPin);
}

uint8_t FeetechBus::checksum(const uint8_t *data, size_t length) {
  uint16_t sum = 0;
  for (size_t i = 0; i < length; ++i) sum += data[i];
  return static_cast<uint8_t>(~sum);
}

void FeetechBus::discardInput() {
  while (serial_.available()) serial_.read();
}

void FeetechBus::sendPacket(uint8_t instruction, const uint8_t *parameters,
                            uint8_t parameterCount) {
  const uint8_t length = parameterCount + 2;  // instrução + checksum
  uint8_t packet[24] = {0xFF, 0xFF, servoId_, length, instruction};
  for (uint8_t i = 0; i < parameterCount; ++i) packet[5 + i] = parameters[i];
  packet[5 + parameterCount] = checksum(&packet[2], parameterCount + 3);

  serial_.write(packet, parameterCount + 6);
  serial_.flush();
}

bool FeetechBus::readResponse(Response &response) {
  const uint32_t startedAt = millis();
  const auto timedOut = [&]() { return millis() - startedAt >= timeoutMs_; };
  uint8_t previous = 0;

  while (!timedOut()) {
    if (!serial_.available()) {
      delay(1);
      continue;
    }

    // Procura o cabeçalho FF FF.
    const uint8_t current = static_cast<uint8_t>(serial_.read());
    if (previous != 0xFF || current != 0xFF) {
      previous = current;
      continue;
    }

    while (serial_.available() < 2 && !timedOut()) delay(1);
    if (serial_.available() < 2) return false;

    response.id = static_cast<uint8_t>(serial_.read());
    response.length = static_cast<uint8_t>(serial_.read());
    if (response.id != servoId_ || response.length < 2 ||
        response.length > sizeof(response.data)) {
      return false;
    }

    while (serial_.available() < response.length && !timedOut()) delay(1);
    if (serial_.available() < response.length) return false;

    for (uint8_t i = 0; i < response.length; ++i) {
      response.data[i] = static_cast<uint8_t>(serial_.read());
    }

    uint8_t validation[18] = {response.id, response.length};
    for (uint8_t i = 0; i < response.length; ++i) validation[2 + i] = response.data[i];
    // O último byte é o checksum recebido; ele não entra no cálculo.
    return checksum(validation, response.length + 1) == response.data[response.length - 1];
  }
  return false;
}

bool FeetechBus::ping(uint8_t &status) {
  Response response{};
  discardInput();
  sendPacket(INST_PING);
  if (!readResponse(response)) return false;
  status = response.data[0];
  return true;
}

bool FeetechBus::read(uint8_t address, uint8_t *out, uint8_t length) {
  if (length == 0 || length > MAX_READ_BYTES) return false;
  const uint8_t parameters[] = {address, length};
  Response response{};
  discardInput();
  sendPacket(INST_READ, parameters, sizeof(parameters));

  // Resposta: erro + dados + checksum.
  if (!readResponse(response) || response.length != length + 2 || response.data[0] != 0) {
    return false;
  }
  memcpy(out, &response.data[1], length);
  return true;
}

bool FeetechBus::readByte(uint8_t address, uint8_t &value) {
  return read(address, &value, 1);
}

bool FeetechBus::readWord(uint8_t address, uint16_t &value) {
  uint8_t bytes[2];
  if (!read(address, bytes, 2)) return false;
  // STS transmite 16 bits com o byte menos significativo primeiro.
  value = static_cast<uint16_t>(bytes[0]) | (static_cast<uint16_t>(bytes[1]) << 8);
  return true;
}

bool FeetechBus::write(uint8_t address, const uint8_t *data, uint8_t length) {
  if (length > MAX_WRITE_BYTES) return false;
  uint8_t parameters[MAX_WRITE_BYTES + 1] = {address};
  for (uint8_t i = 0; i < length; ++i) parameters[i + 1] = data[i];

  discardInput();
  sendPacket(INST_WRITE, parameters, length + 1);

  // Com o nível de resposta padrão, o servo devolve uma confirmação.
  Response response{};
  return readResponse(response) && response.data[0] == 0;
}
