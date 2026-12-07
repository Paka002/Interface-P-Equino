/**
 * @file CommandReader.cpp
 * @brief Implementação da leitura de comandos.
 */
#include "CommandReader.h"

bool CommandReader::poll(String &line) {
  while (input_.available()) {
    const char character = static_cast<char>(input_.read());
    if (character == '\r' || character == '\n') {
      if (buffer_.length() != 0) {
        line = buffer_;
        buffer_ = "";
        return true;
      }
    } else if (character == '\b' || character == 127) {
      if (buffer_.length() != 0) buffer_.remove(buffer_.length() - 1);
    } else if (character >= 32 && character <= 126) {
      buffer_ += character;
    }
  }
  return false;
}

bool CommandReader::startsWithWord(const String &command, const char *word) {
  const size_t length = strlen(word);
  return command.length() >= length && command.substring(0, length).equalsIgnoreCase(word) &&
         (command.length() == length || command.charAt(length) == ' ');
}

String CommandReader::argument(const String &command, size_t skip) {
  String result = command.substring(skip);
  result.trim();
  return result;
}

bool CommandReader::parseInteger(const String &text, long &value) {
  if (text.length() == 0) return false;
  char *end = nullptr;
  value = strtol(text.c_str(), &end, 10);
  return end != text.c_str() && *end == '\0';
}

bool CommandReader::parseFloat(const String &text, float &value) {
  if (text.length() == 0) return false;
  char *end = nullptr;
  value = strtof(text.c_str(), &end);
  return end != text.c_str() && *end == '\0';
}
