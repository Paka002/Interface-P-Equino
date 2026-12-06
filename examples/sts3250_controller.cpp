#include <Arduino.h>

// ESP32 UART2 <-> conector UART (2,54 mm) da FE-URT-2.
constexpr int SERVO_RX_PIN = 16;  // ESP32 RX <- TXD da FE-URT-2
constexpr int SERVO_TX_PIN = 17;  // ESP32 TX -> RXD da FE-URT-2
constexpr uint32_t SERVO_BAUD = 1000000;
constexpr uint8_t SERVO_ID = 1;

constexpr uint8_t INST_PING = 0x01;
constexpr uint8_t INST_READ = 0x02;
constexpr uint8_t INST_WRITE = 0x03;
constexpr uint8_t ADDR_TORQUE_ENABLE = 40;
constexpr uint8_t ADDR_ACC = 41;
constexpr uint8_t ADDR_GOAL_POSITION = 42;
constexpr uint8_t ADDR_PRESENT_POSITION = 56;
constexpr uint16_t MAX_POSITION_TICKS = 4095;
constexpr uint16_t DEFAULT_SPEED = 800;
constexpr uint8_t DEFAULT_ACCELERATION = 20;
constexpr uint32_t RESPONSE_TIMEOUT_MS = 25;
constexpr uint32_t LOG_INTERVAL_MS = 100;

struct ServoResponse {
  uint8_t id;
  uint8_t length;
  uint8_t data[16];  // erro, parâmetros e checksum
};

struct AngleSample {
  uint32_t timeMs;
  uint16_t ticks;
};

constexpr size_t MAX_SAMPLES = 600;  // 60 segundos a 10 amostras/s.
AngleSample samples[MAX_SAMPLES];
size_t sampleCount = 0;
bool logging = false;
uint32_t loggingStartedAt = 0;
uint32_t lastLogAt = 0;

HardwareSerial servoBus(1);

uint8_t calculateChecksum(const uint8_t *data, size_t length) {
  uint16_t sum = 0;
  for (size_t i = 0; i < length; ++i) {
    sum += data[i];
  }
  return static_cast<uint8_t>(~sum);
}

void discardServoInput() {
  while (servoBus.available()) {
    servoBus.read();
  }
}

void sendPacket(uint8_t instruction, const uint8_t *parameters = nullptr,
                uint8_t parameterCount = 0) {
  const uint8_t length = parameterCount + 2;  // instrução + checksum
  uint8_t packet[24] = {0xFF, 0xFF, SERVO_ID, length, instruction};

  for (uint8_t i = 0; i < parameterCount; ++i) {
    packet[5 + i] = parameters[i];
  }
  packet[5 + parameterCount] = calculateChecksum(&packet[2], parameterCount + 3);

  servoBus.write(packet, parameterCount + 6);
  servoBus.flush();
}

bool readResponse(ServoResponse &response) {
  const uint32_t startedAt = millis();
  uint8_t previous = 0;

  while (millis() - startedAt < RESPONSE_TIMEOUT_MS) {
    if (!servoBus.available()) {
      delay(1);
      continue;
    }

    const uint8_t current = static_cast<uint8_t>(servoBus.read());
    if (previous != 0xFF || current != 0xFF) {
      previous = current;
      continue;
    }

    while (servoBus.available() < 2 && millis() - startedAt < RESPONSE_TIMEOUT_MS) {
      delay(1);
    }
    if (servoBus.available() < 2) {
      return false;
    }

    response.id = static_cast<uint8_t>(servoBus.read());
    response.length = static_cast<uint8_t>(servoBus.read());
    if (response.id != SERVO_ID || response.length < 2 ||
        response.length > sizeof(response.data)) {
      return false;
    }

    while (servoBus.available() < response.length &&
           millis() - startedAt < RESPONSE_TIMEOUT_MS) {
      delay(1);
    }
    if (servoBus.available() < response.length) {
      return false;
    }

    for (uint8_t i = 0; i < response.length; ++i) {
      response.data[i] = static_cast<uint8_t>(servoBus.read());
    }

    uint8_t validation[18] = {response.id, response.length};
    for (uint8_t i = 0; i < response.length; ++i) {
      validation[2 + i] = response.data[i];
    }
    return calculateChecksum(validation, response.length + 2) ==
           response.data[response.length - 1];
  }
  return false;
}

bool pingServo() {
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_PING);
  if (!readResponse(response)) {
    return false;
  }
  Serial.printf("STS3250 ID %u respondeu (status 0x%02X).\n", SERVO_ID, response.data[0]);
  return response.data[0] == 0;
}

bool readPresentPosition(uint16_t &ticks) {
  const uint8_t parameters[] = {ADDR_PRESENT_POSITION, 2};
  ServoResponse response{};
  discardServoInput();
  sendPacket(INST_READ, parameters, sizeof(parameters));

  if (!readResponse(response) || response.length != 4 || response.data[0] != 0) {
    return false;
  }

  // STS transmite valores de 16 bits com o byte menos significativo primeiro.
  ticks = static_cast<uint16_t>(response.data[1]) |
          (static_cast<uint16_t>(response.data[2]) << 8);
  return true;
}

bool writeRegisters(uint8_t address, const uint8_t *data, uint8_t dataLength) {
  uint8_t parameters[10] = {address};
  for (uint8_t i = 0; i < dataLength; ++i) {
    parameters[i + 1] = data[i];
  }

  discardServoInput();
  sendPacket(INST_WRITE, parameters, dataLength + 1);

  // Com o nível de resposta padrão, o servo retorna uma confirmação.
  ServoResponse response{};
  return readResponse(response) && response.data[0] == 0;
}

bool setTorque(bool enabled) {
  const uint8_t value = enabled ? 1 : 0;
  return writeRegisters(ADDR_TORQUE_ENABLE, &value, 1);
}

bool moveToDegrees(float degrees) {
  if (degrees < 0.0f || degrees > 360.0f) {
    Serial.println("Angulo deve estar entre 0 e 360 graus.");
    return false;
  }

  const uint16_t ticks = static_cast<uint16_t>(
      (degrees * MAX_POSITION_TICKS / 360.0f) + 0.5f);
  const uint8_t parameters[] = {
      DEFAULT_ACCELERATION,
      static_cast<uint8_t>(ticks & 0xFF),
      static_cast<uint8_t>(ticks >> 8),
      0, 0,  // tempo: usar controle de velocidade
      static_cast<uint8_t>(DEFAULT_SPEED & 0xFF),
      static_cast<uint8_t>(DEFAULT_SPEED >> 8),
  };

  if (!setTorque(true)) {
    Serial.println("Falha ao habilitar torque.");
    return false;
  }
  if (!writeRegisters(ADDR_ACC, parameters, sizeof(parameters))) {
    Serial.println("Falha ao enviar o alvo de posicao.");
    return false;
  }

  Serial.printf("Alvo: %.2f graus (%u ticks).\n", degrees, ticks);
  return true;
}

float ticksToDegrees(uint16_t ticks) {
  return static_cast<float>(ticks) * 360.0f / MAX_POSITION_TICKS;
}

void showCurrentAngle() {
  uint16_t ticks = 0;
  if (!readPresentPosition(ticks)) {
    Serial.println("Falha ao ler o encoder. Verifique ID, baud rate e cabos.");
    return;
  }
  Serial.printf("Feedback: %u ticks = %.2f graus\n", ticks, ticksToDegrees(ticks));
}

void recordSample() {
  uint16_t ticks = 0;
  if (!readPresentPosition(ticks)) {
    Serial.println("Falha de leitura durante o registro.");
    return;
  }
  if (sampleCount >= MAX_SAMPLES) {
    logging = false;
    Serial.println("Buffer cheio; registro interrompido.");
    return;
  }

  samples[sampleCount++] = {millis() - loggingStartedAt, ticks};
}

void dumpSamplesAsCsv() {
  Serial.println("tempo_ms,ticks,angulo_graus");
  for (size_t i = 0; i < sampleCount; ++i) {
    Serial.printf("%lu,%u,%.3f\n", samples[i].timeMs, samples[i].ticks,
                  ticksToDegrees(samples[i].ticks));
  }
  Serial.printf("# %u amostras\n", static_cast<unsigned int>(sampleCount));
}

void printHelp() {
  Serial.println("\nTeste STS3250 + FE-URT-2 + ESP32");
  Serial.println("Comandos:");
  Serial.println("  p          - verifica a comunicacao (PING)");
  Serial.println("  a          - le e mostra o angulo atual do encoder");
  Serial.println("  m 180      - move para 180 graus (0 a 360)");
  Serial.println("  l          - inicia o registro do feedback em RAM");
  Serial.println("  x          - para o registro");
  Serial.println("  d          - imprime as amostras em CSV no Monitor Serial");
  Serial.println("  c          - apaga as amostras armazenadas");
  Serial.println("  o          - desabilita o torque do servo");
  Serial.println("  h          - mostra esta ajuda");
}

void processCommand() {
  if (!Serial.available()) {
    return;
  }

  String command = Serial.readStringUntil('\n');
  command.trim();
  if (command.length() == 0) {
    return;
  }

  const char action = tolower(command.charAt(0));
  switch (action) {
    case 'p':
      if (!pingServo()) Serial.println("Nenhuma resposta valida do servo.");
      break;
    case 'a':
      showCurrentAngle();
      break;
    case 'm':
      moveToDegrees(command.substring(1).toFloat());
      break;
    case 'l':
      sampleCount = 0;
      loggingStartedAt = millis();
      lastLogAt = 0;
      logging = true;
      Serial.println("Registro iniciado (100 ms por amostra). Use x para parar.");
      break;
    case 'x':
      logging = false;
      Serial.printf("Registro interrompido: %u amostras. Use d para CSV.\n",
                    static_cast<unsigned int>(sampleCount));
      break;
    case 'd':
      dumpSamplesAsCsv();
      break;
    case 'c':
      sampleCount = 0;
      Serial.println("Amostras apagadas.");
      break;
    case 'o':
      if (setTorque(false)) Serial.println("Torque desabilitado.");
      else Serial.println("Falha ao desabilitar torque.");
      break;
    case 'h':
      printHelp();
      break;
    default:
      Serial.println("Comando invalido. Digite h para ajuda.");
      break;
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(100);
  servoBus.begin(SERVO_BAUD, SERIAL_8N1, SERVO_RX_PIN, SERVO_TX_PIN);

  delay(300);
  printHelp();
  if (!pingServo()) {
    Serial.println("Servo nao encontrado. Confirme a alimentacao e a ligacao TTL.");
  }
}

void loop() {
  processCommand();

  if (logging && millis() - lastLogAt >= LOG_INTERVAL_MS) {
    lastLogAt = millis();
    recordSample();
  }
}
