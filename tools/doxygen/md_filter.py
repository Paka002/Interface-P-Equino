#!/usr/bin/env python3
"""Filtro de entrada do Doxygen para os README em Markdown.

No GitHub, ``[Texto](#seção)`` aponta para o título "Seção" por meio de um
identificador gerado automaticamente. O Doxygen 1.9 não gera esses
identificadores e ainda recusa acentos neles. Este filtro:

* acrescenta ``{#id}`` a cada título, com o id do GitHub sem acentos;
* reescreve os links ``(#id-do-github)`` para o mesmo id sem acentos;
* troca a seção "Sumário" escrita à mão pelo índice automático (``[TOC]``);
* aponta links de pastas e de arquivos de código para o GitHub, já que o
  Doxygen só sabe linkar outras páginas Markdown;
* converte blocos ```` ```mermaid ```` em ``<pre class="mermaid">``, que o
  ``mermaid.js`` carregado em ``header.html`` desenha.

O arquivo continua com o mesmo número de linhas.

Uso (configurado no Doxyfile)::

    FILTER_PATTERNS = *.md="python3 tools/doxygen/md_filter.py"
"""

import os
import re
import sys
import unicodedata

HEADING_RE = re.compile(r"^(#{1,6})\s+(.+?)\s*$")
LINK_RE = re.compile(r"\]\(#([^)\s]+)\)")
SUMMARY_RE = re.compile(r"^##\s+(Sumário|Índice)\s*$")
# Links relativos para pastas e arquivos que não são páginas da documentação.
FILE_LINK_RE = re.compile(r"\]\((?!https?:|#|mailto:)([^)\s]+)\)")
REPO_URL = "https://github.com/Paka002/Interface-P-Equino/blob/master/"


def github_slug(title):
    """Identificador que o GitHub gera para um título."""
    title = re.sub(r"[`*_]", "", title).strip().lower()
    title = re.sub(r"[^\w\- ]", "", title)
    return title.replace(" ", "-")


def doxygen_id(slug, prefix):
    """Versão ASCII do identificador, única por arquivo."""
    ascii_slug = unicodedata.normalize("NFKD", slug).encode("ascii", "ignore").decode()
    return f"{prefix}_{re.sub(r'[^A-Za-z0-9_]', '_', ascii_slug)}"


def repo_dir(path):
    """Pasta do arquivo em relação à raiz do repositório (onde o Doxygen roda)."""
    root = os.path.abspath(os.getcwd())
    folder = os.path.dirname(os.path.abspath(path))
    rel = os.path.relpath(folder, root)
    return "" if rel == "." else rel.replace(os.sep, "/") + "/"


def repo_link(target, base):
    """Mantém links para README (páginas da documentação) e manda o resto ao GitHub."""
    if target.lower().endswith(".md") or target.lower().endswith(".md#") or ".md#" in target.lower():
        return f"]({target})"
    if target.startswith("docs/img/"):
        return f"]({target})"
    resolved = os.path.normpath(base + target).replace(os.sep, "/")
    return f"]({REPO_URL}{resolved})"


def main():
    path = sys.argv[1]
    prefix = "md_" + re.sub(r"[^A-Za-z0-9]", "_", path.replace("\\", "/").split("/")[-2] if "/" in path else "root")
    with open(path, encoding="utf-8") as handle:
        lines = handle.read().split("\n")

    base = repo_dir(path)
    in_code = in_mermaid = in_summary = False
    for index, line in enumerate(lines):
        stripped = line.strip()
        # Diagramas mermaid viram HTML que o mermaid.js (header.html) desenha.
        if not in_code and stripped == "```mermaid":
            in_mermaid = True
            lines[index] = '@htmlonly <pre class="mermaid">'
            continue
        if in_mermaid:
            if stripped.startswith("```"):
                in_mermaid = False
                lines[index] = "</pre> @endhtmlonly"
            continue
        if stripped.startswith("```"):
            in_code = not in_code
            continue
        if in_code:
            continue
        # O "Sumário" escrito à mão vira o índice automático do Doxygen.
        if SUMMARY_RE.match(line):
            in_summary = True
            lines[index] = "[TOC]"
            continue
        if in_summary:
            if line.startswith("## "):
                in_summary = False
            else:
                lines[index] = ""
                continue
        match = HEADING_RE.match(line)
        # O primeiro título (nível 1) é o título da página: o Doxygen já o usa.
        if match and len(match.group(1)) > 1 and "{#" not in line:
            lines[index] = f"{line.rstrip()} {{#{doxygen_id(github_slug(match.group(2)), prefix)}}}"
        else:
            line = LINK_RE.sub(lambda m: f"](#{doxygen_id(m.group(1), prefix)})", line)
            lines[index] = FILE_LINK_RE.sub(lambda m: repo_link(m.group(1), base), line)

    sys.stdout.write("\n".join(lines))


if __name__ == "__main__":
    main()
