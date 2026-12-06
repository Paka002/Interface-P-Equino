# Controlador embarcado: ensinar e reproduzir com STS3250

Firmware para ESP32 + FE-URT-2 + servo Feetech **STS3250**. Ele registra a trajetória medida pelo encoder e a reproduz depois, preservando os tempos entre os pontos.

## Interface para o profissional de saúde

A interface principal é o app em [`app/`](app/README.md). Ele roda no celular
Android ligado à órtese por cabo USB‑C (ou no computador) e organiza o uso em
**Ensinar → Conferir → Executar**, com o tornozelo animado em tempo real, um
gráfico do movimento, o progresso das repetições e um botão de **Emergência**.
As opções de engenharia ficam na aba **Técnico**. A interface Python em
`desktop/` continua disponível para depuração.

## Funcionamento (ensinar e reproduzir)

1. **Ensinar** (`l`): o firmware desliga o torque e grava a posição a cada 100 ms
   (até 600 pontos = 60 s) enquanto o pé é movido manualmente.
2. **Concluir** (`x`): a trajetória é **salva automaticamente na flash (NVS)** da
   ESP32 e recarregada a cada inicialização.
3. **Executar** (`r`): leva o pé ao ponto inicial e repete o movimento com o
   número de repetições (`rep`) e a velocidade (`vel`, 10–100% da ensinada)
   configurados. Esses ajustes também ficam na flash.

Cada ponto guarda o tempo desde o início da gravação (`ms`) e a posição contínua
do encoder (ticks, 4096 por volta).

> A reprodução não pode exceder a velocidade, o torque, a aceleração e os limites
> mecânicos do STS3250. Comece com movimentos lentos e sem carga.

## Ligações

O STS3250 é TTL e deve ser conectado à porta **TTL/SCS/STS de 3 pinos** da FE-URT-2 — nunca à porta RS-485 de 4 pinos `A/B/V/GND`.

No cabeçalho UART da FE-URT-2, selecione nível lógico **3,3 V**:

| ESP32 | FE-URT-2 UART |
|---|---|
| GPIO 17 | `TXD` |
| GPIO 16 | `RXD` |
| GND | `GND` |

Use fonte externa regulada de 6–12 V para o servo, dimensionada para a corrente exigida. Não alimente o servo pelo ESP32/USB. Consulte `examples/fe_urt2_uart_test.cpp` para validar primeiro a ESP32 e a FE-URT-2 sem servo.

## Monitor Serial

Compile, envie e abra o monitor a 115200 bps:

```sh
pio run --target upload
pio device monitor --baud 115200
```

| Comando | Ação |
|---|---|
| `p` | verifica se o servo responde |
| `a` / `v` | mostra a posição atual / liga a posição ao vivo |
| `m 180` | move para 180° (ângulo absoluto do servo) |
| `l` | inicia a gravação (ensinar) com torque desligado |
| `x` | encerra a gravação (e salva na flash) ou para a reprodução |
| `r` / `r 10` / `r loop` | reproduz com as repetições configuradas / 10 vezes / contínuo |
| `e` | **emergência**: para tudo e desliga o torque |
| `vel 60` | velocidade da reprodução em % (10–100), salva na flash |
| `rep 5` | repetições padrão (0 = contínuo), salva na flash |
| `zero` | define a posição atual como neutra (0° do tornozelo) |
| `inv 0` / `inv 1` | inverte o sentido exibido (dorsi/plantiflexão) |
| `s` | salva manualmente a trajetória na flash |
| `c` | apaga a trajetória da RAM e da flash |
| `d` | imprime a trajetória em CSV |
| `u` | importa CSV (`tempo_ms,ticks_continuos`, finalize com `fim`) |
| `info` | resumo da trajetória e dos ajustes (`@I`) |
| `o` | desliga o torque |
| `h` | exibe ajuda |

## Estado atual de hardware

Como o servo ainda não está disponível, valide primeiro a ponte serial com `examples/fe_urt2_uart_test.cpp`. A implementação de gravação/reprodução não pode ser validada sem o STS3250 conectado.
