#include <Arduino.h>

// Ligações no conector UART de 2,54 mm da FE-URT-2.
// Conforme a ligação UART indicada pela Feetech: MCU TX -> URT TX; MCU RX -> URT RX.
constexpr int URT_RX_PIN = 16;  // ESP32 RX <- TXD da FE-URT-2
constexpr int URT_TX_PIN = 17;  // ESP32 TX -> RXD da FE-URT-2
constexpr uint32_t URT_BAUD = 115200;
constexpr uint32_t ANNOUNCE_INTERVAL_MS = 2000;

HardwareSerial urt(1);
uint32_t lastAnnouncementAt = 0;
uint32_t sequence = 0;

void printHelp() {
  Serial.println("\nTeste de comunicacao ESP32 <-> FE-URT-2 (sem servo)");
  Serial.println("A FE-URT-2 deve estar tambem conectada ao PC por USB.");
  Serial.println("Abra o Monitor Serial da ESP32 e um terminal na porta USB da FE-URT-2.");
  Serial.println("A ESP32 envia uma mensagem a cada 2 segundos pela FE-URT-2.");
  Serial.println("Tudo digitado no terminal da FE-URT-2 sera mostrado aqui.");
  Serial.println("Comandos neste monitor: h = ajuda; t = enviar mensagem agora.");
}

void sendTestMessage() {
  ++sequence;
  urt.printf("ESP32 -> FE-URT-2: teste #%lu\r\n", sequence);
  urt.flush();
  Serial.printf("TX UART: teste #%lu\n", sequence);
}

void showReceivedByte(uint8_t value) {
  Serial.printf("RX UART: 0x%02X", value);
  if (value >= 32 && value <= 126) {
    Serial.printf(" ('%c')", static_cast<char>(value));
  }
  Serial.println();
}

void processUsbCommand() {
  if (!Serial.available()) {
    return;
  }

  const char command = static_cast<char>(Serial.read());
  while (Serial.available()) {
    Serial.read();  // descarta CR/LF restantes
  }

  if (command == 'h' || command == 'H') {
    printHelp();
  } else if (command == 't' || command == 'T') {
    sendTestMessage();
  }
}

void setup() {
  Serial.begin(115200);
  urt.begin(URT_BAUD, SERIAL_8N1, URT_RX_PIN, URT_TX_PIN);

  delay(300);
  printHelp();
  sendTestMessage();
}

void loop() {
  processUsbCommand();

  while (urt.available()) {
    const uint8_t value = static_cast<uint8_t>(urt.read());
    showReceivedByte(value);
  }

  if (millis() - lastAnnouncementAt >= ANNOUNCE_INTERVAL_MS) {
    lastAnnouncementAt = millis();
    sendTestMessage();
  }
}
