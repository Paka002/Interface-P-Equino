/**
 * @file SerialProtocol.cpp
 * @brief Implementação da saída serial.
 */
#include "SerialProtocol.h"

#include <stdarg.h>

#include "Config.h"
#include "PositionMath.h"

void SerialProtocol::vprint(const char *prefix, const char *format, va_list args,
                            const char *suffix) {
  char buffer[256];
  vsnprintf(buffer, sizeof(buffer), format, args);
  out_.print(prefix);
  out_.print(buffer);
  out_.print(suffix);
}

void SerialProtocol::messagef(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vprint("", format, args, "");
  va_end(args);
}

void SerialProtocol::diagnostic(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vprint("@D,", format, args, "\n");
  va_end(args);
}

void SerialProtocol::event(const char *name, long value) {
  out_.printf("@E,%s,%ld\n", name, value);
}

void SerialProtocol::event(const char *name, long value, const char *text) {
  out_.printf("@E,%s,%ld,%s\n", name, value, text);
}

void SerialProtocol::telemetry(const TelemetrySnapshot &s) {
  const auto count = static_cast<unsigned int>(s.sampleCount);
  const auto next = static_cast<unsigned int>(s.nextSample);
  const auto elapsed = static_cast<unsigned long>(s.elapsedMs);

  if (!s.servo.valid) {
    // Servo sem resposta: status 255 e campos do servo zerados.
    out_.printf("@T,0,0,0,0,0,0,0,0,0,0,255,0,%u,%u,%u,%u,%u,%lu,%u,%u,%u,%u\n", s.torqueEnabled,
                s.recording, s.playing, count, next, elapsed, s.repetition, s.repetitions,
                s.speedPercent, s.movingToStart);
    return;
  }

  const ServoTelemetry &servo = s.servo;
  const float loadPercent = (servo.loadRaw & 0x03FF) / 10.0f;
  out_.printf("@T,%u,%ld,%u,%ld,%u,%ld,%u,%.1f,%.1f,%u,%u,%u,%u,%u,%u,%u,%u,%lu,%u,%u,%u,%u\n",
              servo.positionRaw, position::decodeSigned(servo.positionRaw), servo.goalRaw,
              position::decodeSigned(servo.goalRaw), servo.speedRaw,
              position::decodeSigned(servo.speedRaw), servo.loadRaw, loadPercent,
              servo.voltageDeciVolts / 10.0f, servo.temperatureCelsius, servo.status, servo.moving,
              s.torqueEnabled, s.recording, s.playing, count, next, elapsed, s.repetition,
              s.repetitions, s.speedPercent, s.movingToStart);
}

void SerialProtocol::info(const InfoSnapshot &s) {
  out_.printf("@I,%s,%u,%lu,%ld,%ld,%u,%ld,%u,%u,%u\n", config::FIRMWARE_VERSION,
              static_cast<unsigned int>(s.sampleCount), static_cast<unsigned long>(s.durationMs),
              static_cast<long>(s.minTicks), static_cast<long>(s.maxTicks), s.stored,
              static_cast<long>(s.neutralTicks), s.invertDirection, s.speedPercent, s.repetitions);
}

void SerialProtocol::trajectoryCsv(const Trajectory &trajectory) {
  out_.println("tempo_ms,ticks_brutos,ticks_continuos,angulo_continuo_graus");
  for (size_t i = 0; i < trajectory.size(); ++i) {
    const TrajectorySample &sample = trajectory[i];
    out_.printf("%lu,%u,%ld,%.3f\n", static_cast<unsigned long>(sample.timeMs), sample.rawTicks,
                static_cast<long>(sample.continuousTicks),
                position::ticksToDegrees(sample.continuousTicks));
  }
  out_.printf("# %u amostras\n", static_cast<unsigned int>(trajectory.size()));
}

void SerialProtocol::position(uint16_t raw, bool overwriteLine) {
  const long ticks = position::decodeSigned(raw);
  if (overwriteLine) {
    // Terminais ANSI (inclusive o monitor do PlatformIO) mantêm o valor em uma linha.
    out_.printf("\r\033[2KPosicao ao vivo: %ld ticks = %.2f graus (bruto: %u)", ticks,
                position::rawToDegrees(raw), raw);
  } else {
    out_.printf("Feedback: %ld ticks = %.2f graus (registro bruto: %u)\n", ticks,
                position::rawToDegrees(raw), raw);
  }
}

void SerialProtocol::help() {
  out_.printf("\nOrtese STS3250 + FE-URT-2 + ESP32 (firmware %s)\n", config::FIRMWARE_VERSION);
  static const char *const LINES[] = {
      "Comandos:",
      "  p          - verifica a comunicacao (PING)",
      "  a          - le e mostra o angulo atual do encoder",
      "  v          - liga/desliga a posicao ao vivo (atualiza a cada 100 ms)",
      "  m 180      - move para 180 graus (0 a 360)",
      "  m          - pede a posicao no proximo envio",
      "  l          - inicia o registro (ensinar); torque desligado",
      "  r          - reproduz com o numero de repeticoes configurado",
      "  r 10       - reproduz 10 vezes; r loop = continuo ate receber x",
      "  x          - para o registro ou a reproducao (servo segura a posicao)",
      "  e          - EMERGENCIA: para tudo e desliga o torque",
      "  d          - imprime as amostras em CSV no Monitor Serial",
      "  c          - apaga a trajetoria da RAM e da flash",
      "  s          - salva a trajetoria atual na flash",
      "  u          - importa CSV: envie tempo_ms,ticks_continuos e finalize com fim",
      "  o          - desabilita o torque do servo",
      "  vel 60     - velocidade da reproducao em % (10 a 100)",
      "  rep 5      - repeticoes padrao (0 = continuo)",
      "  zero       - define a posicao atual como neutra (0 graus)",
      "  inv 0|1    - inverte o sentido exibido do angulo",
      "  info       - resumo da trajetoria e ajustes (@I)",
      "  h          - mostra esta ajuda",
  };
  for (const char *line : LINES) out_.println(line);
}
