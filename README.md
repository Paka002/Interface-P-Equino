# Órtese ativa para prevenção de pé equino

Firmware para **ESP32‑S3 + adaptador FE‑URT‑2 + servo Feetech STS3250** que
movimenta o tornozelo do paciente no modo **ensinar e repetir** (*teach and
learn*):

1. o profissional **ensina** o movimento movendo o pé com o motor solto;
2. a órtese **salva** a trajetória na flash da ESP32;
3. a órtese **executa** o movimento quantas vezes forem pedidas, na velocidade
   escolhida.

A operação diária é feita pelo app em [`app/`](app/README.md) (celular Android
ligado por USB‑C, ou computador). O firmware também aceita comandos de texto
pelo Monitor Serial, para testes e engenharia.

## Sumário

- [Estrutura do repositório](#estrutura-do-repositório)
- [Hardware e ligações](#hardware-e-ligações)
- [Compilar e gravar](#compilar-e-gravar)
- [Como funciona](#como-funciona)
- [Arquitetura do firmware](#arquitetura-do-firmware)
- [Comandos seriais](#comandos-seriais)
- [Protocolo com o aplicativo](#protocolo-com-o-aplicativo)
- [Documentação do código (Doxygen)](#documentação-do-código-doxygen)
- [Segurança e estado atual](#segurança-e-estado-atual)

## Estrutura do repositório

| Pasta | Conteúdo |
|---|---|
| `include/`, `src/` | Firmware (PlatformIO, framework Arduino) |
| `app/` | Interface para o profissional de saúde (PWA: celular/computador via USB) |
| `desktop/` | Interface Python/Tkinter de engenharia |
| `examples/` | Programas isolados de teste do hardware |
| `Doxyfile` | Configuração da documentação do código |

## Hardware e ligações

O STS3250 é TTL e deve ser ligado à porta **TTL/SCS/STS de 3 pinos** da
FE‑URT‑2, nunca à porta RS‑485 de 4 pinos `A/B/V/GND`. No cabeçalho UART da
FE‑URT‑2, selecione nível lógico **3,3 V**:

| ESP32 | FE‑URT‑2 UART |
|---|---|
| GPIO 17 (TX) | `TXD` |
| GPIO 16 (RX) | `RXD` |
| GND | `GND` |

- Alimente o servo com **fonte externa regulada de 6–12 V**, dimensionada para a
  corrente do motor. Nunca pelo USB da ESP32.
- O app e o Monitor Serial usam a porta **USB nativa** da ESP32‑S3
  (`ARDUINO_USB_CDC_ON_BOOT=1`), a 115200 bps.
- Para validar ESP32 e FE‑URT‑2 sem o servo, use
  `examples/fe_urt2_uart_test.cpp`.

Pinos, baud rates e limites ficam em [`include/Config.h`](include/Config.h).

## Compilar e gravar

Com o [PlatformIO](https://platformio.org) instalado:

```sh
pio run --target upload          # compila e grava
pio device monitor --baud 115200 # abre o Monitor Serial
```

> O `platformio.ini` define `build_dir` com um caminho do Windows. Em outro
> sistema, sobrescreva com `PLATFORMIO_BUILD_DIR=/tmp/pio-build pio run`.

## Como funciona

| Etapa | Comando | O que acontece |
|---|---|---|
| Ensinar | `l` | Desliga o torque e lê o encoder a cada 100 ms (até 600 pontos = 60 s). |
| Concluir | `x` | Encerra a gravação e **salva na flash (NVS)**. A trajetória volta ao ligar a placa. |
| Executar | `r` | Leva o pé ao ponto inicial e reproduz a trajetória, repetindo conforme `rep` e na velocidade `vel`. |
| Parar | `x` | Para a execução; o motor segura a posição. |
| Emergência | `e` | Para tudo e **desliga o torque** (pé livre). |

Cada ponto guarda o tempo desde o início da gravação e a posição **contínua**
do encoder (4096 ticks por volta, sem saltos ao passar pelo zero). Na execução,
o firmware comanda o ponto seguinte no instante certo e calcula a velocidade
de cada trecho. Se o servo estiver atrasado, a velocidade aumenta para
recuperar.

## Arquitetura do firmware

O código é orientado a objetos: cada classe tem uma responsabilidade, e as
dependências são injetadas pelo construtor. Não há variáveis globais de
estado; `main.cpp` só cria o `OrthosisController`.

```mermaid
classDiagram
    direction LR
    class OrthosisController {
      +begin()
      +update()
    }
    class CommandReader { +poll(line) }
    class SerialProtocol { +telemetry() +info() +event() }
    class TrajectoryRecorder { +start() +update() +stop() }
    class TrajectoryPlayer { +start() +update() +stop() }
    class Trajectory { +append() +size() }
    class DeviceStorage { +saveTrajectory() +loadSettings() }
    class Sts3250 { +readTelemetry() +commandPosition() +setTorque() }
    class FeetechBus { +read() +write() +ping() }

    OrthosisController *-- CommandReader
    OrthosisController *-- SerialProtocol
    OrthosisController *-- TrajectoryRecorder
    OrthosisController *-- TrajectoryPlayer
    OrthosisController *-- Trajectory
    OrthosisController *-- DeviceStorage
    OrthosisController *-- Sts3250
    OrthosisController *-- FeetechBus
    TrajectoryRecorder --> Sts3250
    TrajectoryRecorder --> Trajectory
    TrajectoryPlayer --> Sts3250
    TrajectoryPlayer --> Trajectory
    DeviceStorage ..> Trajectory
    Sts3250 --> FeetechBus
```

| Classe / arquivo | Responsabilidade |
|---|---|
| `FeetechBus` | Protocolo binário Feetech SCS/STS: pacotes, checksum, leitura e escrita de registradores. |
| `Sts3250` | Servo: torque, posição, telemetria, modo multivolta e unidade de velocidade. |
| `Trajectory` | Buffer fixo de amostras (`TrajectorySample`): tempo, posição bruta e contínua. |
| `TrajectoryRecorder` | Modo ensinar: amostragem periódica e desenrolamento da posição. |
| `TrajectoryPlayer` | Modo executar: ida ao ponto inicial, reprodução, repetições e velocidade. |
| `DeviceStorage` | Flash (NVS): trajetória e `DeviceSettings` (neutro, sentido, velocidade, repetições). |
| `SerialProtocol` | Toda a saída serial: textos e linhas `@T`/`@I`/`@E`/`@D`. |
| `CommandReader` | Monta linhas de comando e converte argumentos. |
| `OrthosisController` | Liga os componentes, interpreta comandos e publica a telemetria. |
| `Config.h` | Pinos, temporizações e limites. |
| `PositionMath.h` | Conversões de ticks, graus e posição com sinal. |

Ciclo principal (`OrthosisController::update()`, chamado em `loop()`):

1. lê comandos completos da USB e os executa;
2. grava uma amostra, se estiver ensinando;
3. avança a reprodução, se estiver executando;
4. envia a posição ao vivo (`v`) e a telemetria `@T` a cada 250 ms.

Nada bloqueia além das transações com o servo (até 25 ms cada).

## Comandos seriais

Linhas terminadas em `\n` ou `\r`. Maiúsculas e minúsculas são equivalentes.

| Comando | Ação |
|---|---|
| `p` | Verifica se o servo responde (PING). |
| `a` / `v` | Mostra a posição atual / liga ou desliga a posição ao vivo. |
| `m 180` | Move para 180° (ângulo absoluto do servo, 0–360). `m` sozinho pede o ângulo na próxima linha. |
| `l` | Inicia a gravação (ensinar) com torque desligado. |
| `x` | Encerra a gravação (e salva) ou para a execução (motor segura a posição). |
| `r` / `r 10` / `r loop` | Executa com as repetições configuradas / 10 vezes / continuamente. |
| `e` | **Emergência**: para tudo e desliga o torque. |
| `vel 60` | Velocidade da execução, 10–100% da ensinada (salva na flash). |
| `rep 5` | Repetições padrão, 0 = contínuo (salva na flash). |
| `zero` | Define a posição atual como neutra (0° do tornozelo). |
| `inv 0` / `inv 1` | Inverte o sentido exibido (dorsiflexão ↔ plantiflexão). |
| `s` | Salva a trajetória na flash (normalmente automático). |
| `c` | Apaga a trajetória da RAM e da flash. |
| `d` | Imprime a trajetória em CSV. |
| `u` | Importa trajetória: envie linhas `tempo_ms,ticks_continuos` e termine com `fim`. |
| `info` | Envia o resumo `@I`. |
| `o` | Desliga o torque. |
| `h` | Mostra a ajuda. |

## Protocolo com o aplicativo

Além das mensagens de texto, o firmware envia linhas estruturadas que o app
(`app/js/protocol.js`) e a interface Python interpretam.

**`@T` (telemetria, a cada 250 ms)**, 22 campos na ordem:

`positionRaw, positionTicks, goalRaw, goalTicks, speedRaw, speedTicks, loadRaw,
loadPercent, voltage, temp, status, moving, torque, logging, playing,
sampleCount, nextSample, elapsedMs, repetition, repetitions, speedPercent,
movingToStart`

Com o servo sem resposta, os campos do servo vêm zerados e `status = 255`. Os 4
últimos campos foram acrescentados na versão 2; leitores antigos usam só os 18
primeiros.

**`@I` (resumo)**: `versão, amostras, duração_ms, min_ticks, max_ticks, salvo,
neutro_ticks, inverter, velocidade_%, repetições`. É enviado ao ligar, com
`info` e após qualquer mudança de trajetória ou ajuste.

**`@E,NOME,valor[,mensagem]` (eventos)**:

| Evento | Quando |
|---|---|
| `REC_START` / `REC_STOP,n` / `REC_ERROR` | Gravação iniciada / encerrada com *n* pontos / falhou |
| `SAVED,n` / `SAVE_ERROR` | Trajetória salva na flash / falha ao salvar |
| `REP_DONE,k` / `PLAY_DONE,k` | Repetição *k* concluída / execução concluída |
| `PLAY_STOP` / `PLAY_ERROR,0,msg` | Execução interrompida pelo usuário / por erro |
| `ESTOP,1` | Emergência acionada (1 = torque desligado com sucesso) |
| `UPLOAD_DONE,n` / `CLEARED` | Importação concluída / trajetória apagada |

**`@D,...` (diagnóstico)**: `REC` (cada ponto gravado), `PLAY_START`,
`PLAY_ALIGNED`, `PLAY` (cada ponto comandado: alvo, posição real e
velocidade), `PLAY_DONE`, `PLAY_ERROR`, `CONFIG`.

## Documentação do código (Doxygen)

Todas as classes, métodos e constantes públicas têm comentários Doxygen. Para
gerar o HTML com diagramas de classes:

```sh
sudo apt install doxygen graphviz   # uma vez
doxygen                             # na raiz do repositório
xdg-open docs/doxygen/html/index.html
```

Este README é a página inicial da documentação gerada. A saída
(`docs/doxygen/`) não é versionada.

## Segurança e estado atual

- A execução não pode exceder velocidade, torque, aceleração e limites
  mecânicos do STS3250. Teste primeiro **sem carga** e com movimentos lentos.
- O botão/comando **Emergência** (`e`) solta o motor imediatamente.
- A ida ao ponto inicial tem tempo limite (15 s); falhas de leitura interrompem
  a execução e geram `PLAY_ERROR`.
- Gravação e reprodução ainda não foram validadas com o STS3250 conectado.
  Valide primeiro a ponte serial com `examples/fe_urt2_uart_test.cpp`.
