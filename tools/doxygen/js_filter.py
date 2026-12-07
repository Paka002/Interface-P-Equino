#!/usr/bin/env python3
"""Filtro de entrada do Doxygen para os módulos JavaScript do app.

O Doxygen não entende JavaScript moderno (``export``, ``async``, arrow
functions, template strings). Este filtro reescreve cada arquivo ``.js`` como
declarações no estilo C++ que o Doxygen sabe ler, mantendo:

* os comentários ``/** ... */`` e ``///`` de documentação, sem alteração;
* o número de linhas (o corpo das funções vira linhas em branco), para que
  os links "definido na linha N" apontem para o lugar certo do arquivo.

Uso (configurado no Doxyfile)::

    FILTER_PATTERNS = *.js="python3 tools/doxygen/js_filter.py"

Também pode ser rodado à mão para ver o que o Doxygen recebe::

    python3 tools/doxygen/js_filter.py app/js/transport.js
"""

import re
import sys

IDENT = r"[A-Za-z_$][\w$]*"
# Depois destes caracteres, uma "/" abre uma expressão regular, não uma divisão.
REGEX_PRECEDERS = set("(,=:[!&|?{};+-*%<>~^")
REGEX_KEYWORDS = {"return", "typeof", "instanceof", "in", "of", "new", "delete", "void", "throw", "case", "do", "else"}

CLASS_RE = re.compile(rf"^(?:export\s+)?(?:default\s+)?class\s+({IDENT})(?:\s+extends\s+([\w$.]+))?$")
FUNCTION_RE = re.compile(
    rf"^(?:export\s+)?(?:default\s+)?(?:(static)\s+)?(?:(async)\s+)?(?:function\s*\*?\s*)?"
    rf"(?:(get|set)\s+)?(#?{IDENT})\s*\((.*)\)$",
    re.S,
)
ARROW_RE = re.compile(
    rf"^(?:export\s+)?(?:const|let|var)\s+({IDENT})\s*=\s*(async\s+)?(?:\((.*)\)|({IDENT}))\s*=>$", re.S
)
VARIABLE_RE = re.compile(rf"^(?:export\s+)?(?:(static)\s+)?(?:(const|let|var)\s+)?({IDENT})\s*(?:=\s*(.*))?$", re.S)
SIMPLE_VALUE_RE = re.compile(r"^(?:-?[\d.]+(?:e-?\d+)?|0x[\da-fA-F]+|\"[^\"\n]*\"|'[^'\n]*'|true|false|null)$")
CONTROL_WORDS = {"if", "else", "for", "while", "switch", "try", "catch", "finally", "do", "return"}


def split_top_level(text):
    """Divide ``text`` nas vírgulas que não estão dentro de (), [] ou {}."""
    parts, depth, current = [], 0, ""
    for char in text:
        if char in "([{":
            depth += 1
        elif char in ")]}":
            depth -= 1
        if char == "," and depth == 0:
            parts.append(current)
            current = ""
        else:
            current += char
    if current.strip():
        parts.append(current)
    return parts


def clean_params(text):
    """Converte a lista de parâmetros JS em parâmetros C++ do tipo ``var``.

    Sem um tipo, o Doxygen tomaria o nome do parâmetro por um tipo e não
    encontraria os ``@param``.
    """
    params = []
    for raw in split_top_level(" ".join(text.split())):
        name, _, default = raw.partition("=")
        name, default = name.strip(), default.strip()
        if name.startswith("{"):
            name = "options"
        elif name.startswith("["):
            name = "values"
        elif name.startswith("..."):
            name = name[3:] + "..."
        if default and SIMPLE_VALUE_RE.match(default):
            params.append(f"var {name} = {default}")
        else:
            params.append(f"var {name}")
    return ", ".join(params)


def function_decl(name, params, is_async=False, is_static=False, accessor=None, returns=False):
    """Declaração C++ de uma função ou método.

    O tipo de retorno vem do comentário: ``var`` (ou ``Promise``, se for
    ``async``) quando ele documenta ``@return``, senão ``void`` (``async void``).
    """
    if name == "constructor":
        return f"constructor({clean_params(params)});"
    words = ["static"] if is_static else []
    if accessor:
        words.append(accessor)
    if is_async:
        words += ["async", "Promise" if returns else "void"]
    else:
        words.append("var" if returns else "void")
    return " ".join(words + [f"{name}({clean_params(params)});"])


def declaration(header, opens_block, returns=False):
    """Traduz o cabeçalho de uma declaração JS para C++ (ou ``None``).

    @param header Texto da declaração até ``{`` ou ``;``.
    @param opens_block Se a declaração abre um bloco (classe ou corpo de função).
    @param returns Se o comentário de documentação descreve um valor de retorno.
    """
    header = " ".join(header.split())
    if not header:
        return None
    first_word = re.match(r"[\w$]*", header).group(0)
    if first_word in CONTROL_WORDS or first_word == "import":
        return None

    match = CLASS_RE.match(header)
    if match and opens_block:
        name, base = match.groups()
        return f"class {name}" + (f" : public {base}" if base else "") + " { public:"

    match = ARROW_RE.match(header)
    if match and opens_block:
        name, is_async, params, single = match.groups()
        return function_decl(name, params or single or "", is_async=bool(is_async), returns=returns)

    match = FUNCTION_RE.match(header)
    if match and opens_block:
        is_static, is_async, accessor, name, params = match.groups()
        return function_decl(name, params, bool(is_async), bool(is_static), accessor, returns or accessor == "get")

    match = VARIABLE_RE.match(header)
    if match:
        is_static, keyword, name, value = match.groups()
        if value and "=>" in value and not opens_block:
            arrow = re.match(rf"^(async\s+)?(?:\((.*)\)|({IDENT}))\s*=>", value, re.S)
            if arrow:
                return function_decl(name, arrow.group(2) or arrow.group(3) or "", bool(arrow.group(1)), returns=returns)
        words = [w for w in (is_static, keyword) if w]
        shown = f" = {value.strip()}" if value and SIMPLE_VALUE_RE.match(value.strip()) else ""
        if keyword or is_static:
            return " ".join(words + [f"{name}{shown};"])
    return None


class Filter:
    """Percorre o código JS e produz a versão filtrada, linha a linha."""

    def __init__(self, source):
        self.src = source
        self.out = []
        self.pos = 0
        # Pilha de contextos de chaves: "class" (corpo de classe, nível de
        # declaração) ou "hidden" (corpo de função/bloco, apagado).
        self.stack = []
        self.header = ""
        self.header_start = None  # índice em self.out onde a declaração começa
        self.nesting = 0  # parênteses/colchetes/chaves abertos dentro do cabeçalho
        self.last_sig = ""
        self.last_word = ""
        self.last_doc = ""  # último comentário de documentação no nível de declaração

    # -- saída -----------------------------------------------------------
    def at_declaration_level(self):
        return not self.stack or self.stack[-1] == "class"

    def emit_blank(self, text):
        self.out.append(re.sub(r"[^\n]", " ", text))

    def emit_code(self, text):
        """Código: guardado no cabeçalho se estiver no nível de declaração."""
        if self.at_declaration_level():
            if self.header_start is None and text.strip():
                self.header_start = len(self.out)
            if self.header_start is not None:
                self.header += text
        self.emit_blank(text)

    def finish_header(self, opens_block):
        returns = re.search(r"[@\\]returns?\b", self.last_doc) is not None
        decl = declaration(self.header, opens_block, returns) if self.header_start is not None else None
        self.last_doc = ""
        if decl:
            # Escreve a declaração na linha onde o cabeçalho começou.
            chunk = self.out[self.header_start]
            self.out[self.header_start] = decl + "\n" * chunk.count("\n")
        self.header, self.header_start, self.nesting = "", None, 0
        return decl

    # -- leitura ---------------------------------------------------------
    def run(self):
        src, n = self.src, len(self.src)
        while self.pos < n:
            char = src[self.pos]
            two = src[self.pos : self.pos + 2]
            if two == "/*":
                end = src.find("*/", self.pos + 2)
                end = n if end < 0 else end + 2
                self.comment(src[self.pos : end], doc=src.startswith("/**", self.pos) and two != "/**/")
                self.pos = end
            elif two == "//":
                end = src.find("\n", self.pos)
                end = n if end < 0 else end
                self.comment(src[self.pos : end], doc=src.startswith("///", self.pos))
                self.pos = end
            elif char in "'\"":
                self.pos = self.string(char)
            elif char == "`":
                self.pos = self.template()
            elif char == "/" and self.regex_allowed():
                self.pos = self.regex()
            else:
                self.code_char(char)
                self.pos += 1
        return "".join(self.out)

    def comment(self, text, doc):
        if doc and self.at_declaration_level() and self.header_start is None:
            self.out.append(text)
            self.last_doc = text
        else:
            self.emit_blank(text)

    def regex_allowed(self):
        return not self.last_sig or self.last_sig in REGEX_PRECEDERS or self.last_word in REGEX_KEYWORDS

    def string(self, quote):
        end = self.pos + 1
        while end < len(self.src) and self.src[end] != quote:
            end += 2 if self.src[end] == "\\" else 1
        end += 1
        self.emit_code(self.src[self.pos : end])
        self.last_sig, self.last_word = quote, ""
        return end

    def regex(self):
        end, in_class = self.pos + 1, False
        while end < len(self.src) and (self.src[end] != "/" or in_class) and self.src[end] != "\n":
            if self.src[end] == "\\":
                end += 1
            elif self.src[end] == "[":
                in_class = True
            elif self.src[end] == "]":
                in_class = False
            end += 1
        end += 1
        while end < len(self.src) and self.src[end].isalpha():
            end += 1
        self.emit_code(self.src[self.pos : end])
        self.last_sig, self.last_word = "/", ""
        return end

    def template(self):
        """Template string, incluindo expressões ``${...}`` aninhadas."""
        src, end, depth = self.src, self.pos + 1, 0
        while end < len(src):
            if src[end] == "\\":
                end += 2
                continue
            if depth == 0 and src[end] == "`":
                end += 1
                break
            if src.startswith("${", end):
                depth += 1
                end += 2
                continue
            if depth and src[end] == "}":
                depth -= 1
            elif depth and src[end] in "'\"`":
                # string dentro da expressão: pula até o fecho correspondente
                quote, end = src[end], end + 1
                while end < len(src) and src[end] != quote:
                    end += 2 if src[end] == "\\" else 1
            end += 1
        self.emit_code(src[self.pos : end])
        self.last_sig, self.last_word = "`", ""
        return end

    def code_char(self, char):
        level = self.at_declaration_level()
        if char == "{":
            if level and self.nesting == 0:
                decl = self.finish_header(opens_block=True)
                self.stack.append("class" if decl and decl.startswith("class ") else "hidden")
                self.emit_blank(char)
            else:
                if level:
                    self.nesting += 1
                    self.emit_code(char)
                else:
                    self.stack.append("hidden")
                    self.emit_blank(char)
        elif char == "}":
            if level and self.nesting > 0:
                self.nesting -= 1
                self.emit_code(char)
            else:
                if self.stack and self.stack[-1] == "class" and self.header_start is not None:
                    self.finish_header(opens_block=False)
                popped = self.stack.pop() if self.stack else None
                self.out.append("};" if popped == "class" else " ")
                if popped != "class" and self.at_declaration_level():
                    # fim do corpo de uma função/bloco no nível de declaração
                    self.header, self.header_start, self.nesting = "", None, 0
        elif char in "([" and level:
            self.nesting += 1
            self.emit_code(char)
        elif char in ")]" and level:
            self.nesting -= 1
            self.emit_code(char)
        elif char == ";" and level and self.nesting == 0:
            self.finish_header(opens_block=False)
            self.emit_blank(char)
        else:
            self.emit_code(char)

        if not char.isspace():
            self.last_sig = char
            if re.match(r"[\w$]", char):
                prev = self.src[max(0, self.pos - 40) : self.pos + 1]
                self.last_word = re.search(r"[\w$]+$", prev).group(0)
            else:
                self.last_word = ""


def main():
    path = sys.argv[1]
    with open(path, encoding="utf-8") as handle:
        source = handle.read()
    sys.stdout.write(Filter(source).run())


if __name__ == "__main__":
    main()
