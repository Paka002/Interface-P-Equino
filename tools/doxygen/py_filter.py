#!/usr/bin/env python3
"""Filtro de entrada do Doxygen para os scripts Python.

O Doxygen 1.9 cria uma "variável membro" para cada ``self.algo`` que encontra,
inclusive referências a métodos passadas como argumento (por exemplo
``self.after(50, self.process_events)``). Na interface Tkinter isso gera dezenas
de membros falsos (widgets e variáveis de tela), sem valor para a documentação.

Este filtro troca ``self.`` por ``self_.`` antes da leitura, para que o Doxygen
documente só as classes, os métodos e as constantes do módulo. O número de
linhas não muda, e o código exibido na documentação é o original.

Uso (configurado no Doxyfile)::

    FILTER_PATTERNS = *.py="python3 tools/doxygen/py_filter.py"
"""

import re
import sys


def main():
    with open(sys.argv[1], encoding="utf-8") as handle:
        source = handle.read()
    sys.stdout.write(re.sub(r"\bself\.", "self_.", source))


if __name__ == "__main__":
    main()
