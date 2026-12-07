#!/usr/bin/env python3
"""Filtro de entrada do Doxygen para os README em Markdown.

No GitHub, ``[Texto](#seção)`` aponta para o título "Seção" por meio de um
identificador gerado automaticamente. O Doxygen 1.9 não gera esses
identificadores e ainda recusa acentos neles. Este filtro:

* acrescenta ``{#id}`` a cada título, com o id do GitHub sem acentos;
* reescreve os links ``(#id-do-github)`` para o mesmo id sem acentos.

O arquivo continua com o mesmo número de linhas.

Uso (configurado no Doxyfile)::

    FILTER_PATTERNS = *.md="python3 tools/doxygen/md_filter.py"
"""

import re
import sys
import unicodedata

HEADING_RE = re.compile(r"^(#{1,6})\s+(.+?)\s*$")
LINK_RE = re.compile(r"\]\(#([^)\s]+)\)")


def github_slug(title):
    """Identificador que o GitHub gera para um título."""
    title = re.sub(r"[`*_]", "", title).strip().lower()
    title = re.sub(r"[^\w\- ]", "", title)
    return title.replace(" ", "-")


def doxygen_id(slug, prefix):
    """Versão ASCII do identificador, única por arquivo."""
    ascii_slug = unicodedata.normalize("NFKD", slug).encode("ascii", "ignore").decode()
    return f"{prefix}_{re.sub(r'[^A-Za-z0-9_]', '_', ascii_slug)}"


def main():
    path = sys.argv[1]
    prefix = "md_" + re.sub(r"[^A-Za-z0-9]", "_", path.replace("\\", "/").split("/")[-2] if "/" in path else "root")
    with open(path, encoding="utf-8") as handle:
        lines = handle.read().split("\n")

    in_code = False
    for index, line in enumerate(lines):
        if line.lstrip().startswith("```"):
            in_code = not in_code
            continue
        if in_code:
            continue
        match = HEADING_RE.match(line)
        # O primeiro título (nível 1) é o título da página: o Doxygen já o usa.
        if match and len(match.group(1)) > 1 and "{#" not in line:
            lines[index] = f"{line.rstrip()} {{#{doxygen_id(github_slug(match.group(2)), prefix)}}}"
        else:
            lines[index] = LINK_RE.sub(lambda m: f"](#{doxygen_id(m.group(1), prefix)})", line)

    sys.stdout.write("\n".join(lines))


if __name__ == "__main__":
    main()
