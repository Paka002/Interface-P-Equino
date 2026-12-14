/**
 * @file main.cpp
 * @brief Ponto de entrada do firmware da órtese ativa (ESP32-S3 + STS3250).
 *
 * Toda a lógica está em OrthosisController; aqui só são criados os objetos
 * globais e repassados os ciclos `setup()`/`loop()` do Arduino.
 */
#include <Arduino.h>

#include "Config.h"
#include "OrthosisController.h"

/// UART1 da ESP32, ligada ao adaptador FE-URT-2 do servo.
HardwareSerial servoSerial{1};

/// Aplicação: comandos e mensagens pela USB (`Serial`), servo pela UART1.
OrthosisController controller(Serial, servoSerial);

/// Inicializa a USB e a aplicação (chamado uma vez pelo Arduino).
void setup() {
#if ARDUINO_USB_MODE && ARDUINO_USB_CDC_ON_BOOT
  // A USB nativa do ESP32-S3 (HWCDC) tem só 256 bytes de saída por padrão. Se
  // o celular atrasa a leitura, ela descarta os bytes mais antigos e as linhas
  // chegam cortadas (pontos errados no gráfico, CSV do `d` recusado pelo app).
  // Um buffer que comporta a trajetória inteira absorve esses atrasos.
  Serial.setTxBufferSize(config::USB_TX_BUFFER_BYTES);
#endif
  Serial.begin(config::USB_BAUD);
  controller.begin();
}

/// Ciclo principal: repassa o controle à aplicação.
void loop() { controller.update(); }
