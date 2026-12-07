/**
 * @file CommandReader.h
 * @brief Leitura de linhas de comando da serial e utilitários de parsing.
 */
#pragma once

#include <Arduino.h>

/**
 * @brief Junta caracteres recebidos em linhas completas.
 *
 * Aceita `\r` ou `\n` como fim de linha, trata backspace e ignora caracteres
 * não imprimíveis.
 */
class CommandReader {
 public:
  /// @param input Origem dos bytes (normalmente `Serial`).
  explicit CommandReader(Stream &input) : input_(input) {}

  /**
   * @brief Lê o que estiver disponível, sem bloquear.
   * @param[out] line Linha completa, se houver.
   * @return true se uma linha não vazia foi completada.
   */
  bool poll(String &line);

  /**
   * @brief Verifica se @p command começa pela palavra @p word.
   *
   * A palavra deve ser seguida de espaço ou do fim da linha; maiúsculas e
   * minúsculas são equivalentes (`VEL 50` = `vel 50`).
   *
   * @param command Linha recebida (já sem espaços nas pontas).
   * @param word Palavra-chave.
   * @return true se corresponder.
   */
  static bool startsWithWord(const String &command, const char *word);

  /**
   * @brief Extrai o argumento após os primeiros @p skip caracteres.
   * @param command Linha recebida.
   * @param skip Quantidade de caracteres do comando.
   * @return Argumento sem espaços nas pontas (pode ser vazio).
   */
  static String argument(const String &command, size_t skip);

  /**
   * @brief Converte um texto inteiro em número.
   * @param text Texto (ex.: "60").
   * @param[out] value Valor lido.
   * @return true se o texto inteiro for um número válido.
   */
  static bool parseInteger(const String &text, long &value);

  /**
   * @brief Converte um texto em número decimal.
   * @param text Texto (ex.: "12.5").
   * @param[out] value Valor lido.
   * @return true se o texto inteiro for um número válido.
   */
  static bool parseFloat(const String &text, float &value);

 private:
  Stream &input_;
  String buffer_;
};
