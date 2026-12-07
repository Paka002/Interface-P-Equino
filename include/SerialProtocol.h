/**
 * @file SerialProtocol.h
 * @brief Saída serial: mensagens para pessoas e linhas estruturadas para o app.
 *
 * Linhas estruturadas (uma por linha, campos separados por vírgula):
 * | Prefixo | Conteúdo |
 * |---|---|
 * | `@T` | telemetria periódica (ver TelemetrySnapshot) |
 * | `@I` | resumo da trajetória e dos ajustes (ver InfoSnapshot) |
 * | `@E,NOME,valor[,mensagem]` | evento pontual |
 * | `@D,...` | diagnóstico de gravação e reprodução |
 *
 * Qualquer outra linha é texto livre, para o Monitor Serial e o console do app.
 */
#pragma once

#include <Arduino.h>

#include "Sts3250.h"
#include "Trajectory.h"

/**
 * @brief Dados de uma linha `@T`.
 *
 * Os 18 primeiros campos são os da versão 1 do protocolo; os 4 últimos foram
 * acrescentados no final para manter compatibilidade com leitores antigos.
 */
struct TelemetrySnapshot {
  ServoTelemetry servo;        ///< Leitura do servo (campos zerados se inválida).
  bool torqueEnabled;          ///< Torque ligado.
  bool recording;              ///< Ensinando.
  bool playing;                ///< Reproduzindo (inclui a ida ao ponto inicial).
  size_t sampleCount;          ///< Amostras na trajetória.
  size_t nextSample;           ///< Próxima amostra a comandar na reprodução.
  uint32_t elapsedMs;          ///< Tempo da trajetória já reproduzido.
  uint16_t repetition;         ///< Repetição atual (1…), 0 se parado.
  uint16_t repetitions;        ///< Total de repetições (0 = contínuo).
  uint8_t speedPercent;        ///< Velocidade da reprodução.
  bool movingToStart;          ///< Indo ao ponto inicial.
};

/**
 * @brief Dados de uma linha `@I`.
 */
struct InfoSnapshot {
  size_t sampleCount;      ///< Amostras na trajetória.
  uint32_t durationMs;     ///< Duração da trajetória.
  int32_t minTicks;        ///< Menor posição contínua.
  int32_t maxTicks;        ///< Maior posição contínua.
  bool stored;             ///< Trajetória salva na flash.
  int32_t neutralTicks;    ///< Posição neutra (0°).
  bool invertDirection;    ///< Sentido invertido.
  uint8_t speedPercent;    ///< Velocidade configurada.
  uint16_t repetitions;    ///< Repetições configuradas.
};

/**
 * @brief Formata e envia tudo o que o firmware escreve na serial USB.
 */
class SerialProtocol {
 public:
  /// @param out Destino (normalmente `Serial`).
  explicit SerialProtocol(Print &out) : out_(out) {}

  /// @return O `Print` usado, para injetar em outras classes.
  Print &output() { return out_; }

  /**
   * @brief Escreve uma linha de texto livre.
   * @param text Texto sem quebra de linha.
   */
  void message(const char *text) { out_.println(text); }

  /**
   * @brief Escreve texto livre formatado (estilo `printf`); inclua o `\n`.
   * @param format Formato `printf`.
   */
  void messagef(const char *format, ...) __attribute__((format(printf, 2, 3)));

  /**
   * @brief Emite `@E,nome,valor`.
   * @param name Nome do evento (ex.: `REC_STOP`).
   * @param value Valor associado.
   */
  void event(const char *name, long value = 0);

  /**
   * @brief Emite `@E,nome,valor,mensagem`.
   * @param name Nome do evento.
   * @param value Valor associado.
   * @param text Mensagem legível.
   */
  void event(const char *name, long value, const char *text);

  /**
   * @brief Emite uma linha de diagnóstico `@D,...`.
   * @param format Formato `printf` do conteúdo após `@D,` (sem `\n`).
   */
  void diagnostic(const char *format, ...) __attribute__((format(printf, 2, 3)));

  /**
   * @brief Emite uma linha de telemetria `@T`.
   * @param snapshot Estado do servo e da aplicação neste instante.
   */
  void telemetry(const TelemetrySnapshot &snapshot);

  /**
   * @brief Emite o resumo `@I` da trajetória salva e dos ajustes.
   * @param snapshot Dados a publicar.
   */
  void info(const InfoSnapshot &snapshot);

  /**
   * @brief Imprime a trajetória em CSV, terminando com `# N amostras`.
   * @param trajectory Trajetória a exportar.
   */
  void trajectoryCsv(const Trajectory &trajectory);

  /**
   * @brief Mostra uma posição lida do encoder.
   * @param raw Posição bruta.
   * @param overwriteLine true para reescrever a mesma linha (modo ao vivo).
   */
  void position(uint16_t raw, bool overwriteLine);

  /// Imprime a lista de comandos.
  void help();

 private:
  void vprint(const char *prefix, const char *format, va_list args, const char *suffix);

  Print &out_;
};
