# Órtese ativa para prevenção de pé equino

[![Pages](https://github.com/Paka002/Interface-P-Equino/actions/workflows/pages.yml/badge.svg)](https://github.com/Paka002/Interface-P-Equino/actions/workflows/pages.yml)

Sistema completo de uma **órtese ativa de tornozelo** que movimenta o pé do
paciente para prevenir o **pé equino**: o encurtamento do tríceps sural que
deixa o pé "apontado para baixo", em plantiflexão. O profissional de saúde
**ensina** o movimento com as próprias mãos e a órtese o **repete** quantas vezes
forem pedidas, na velocidade escolhida (*teach and repeat*).

O projeto tem três partes que conversam por um **cabo USB‑C**, sem Wi‑Fi nem
Bluetooth:

| Parte | Onde | O que faz |
|---|---|---|
| **Firmware** | [`include/`](include), [`src/`](src) | ESP32‑S3 que comanda o servo Feetech STS3250, grava e reproduz o movimento e guarda tudo na flash. |
| **App** | [`app/`](app/README.md) | Interface para o profissional de saúde, no celular Android ou no computador (PWA). |
| **App Android** | [`android-app/`](android-app/README.md) | O mesmo app empacotado como APK, com USB nativo: abre e conecta sozinho ao plugar a órtese. |

**Links:**
- App online: <https://paka002.github.io/Interface-P-Equino/>
- Documentação do código (Doxygen): <https://paka002.github.io/Interface-P-Equino/docs/>

## Sumário

- [Visão geral](#visão-geral)
- [Telas do app](#telas-do-app)
- [Início rápido](#início-rápido)
- [Guia de uso clínico](#guia-de-uso-clínico)
- [Estrutura do repositório](#estrutura-do-repositório)
- [Hardware](#hardware)
- [Firmware](#firmware)
- [Arquitetura do firmware](#arquitetura-do-firmware)
- [App web](#app-web)
- [App Android (APK)](#app-android-apk)
- [Interface desktop (Python)](#interface-desktop-python)
- [Comandos seriais](#comandos-seriais)
- [Protocolo com o aplicativo](#protocolo-com-o-aplicativo)
- [Documentação do código (Doxygen)](#documentação-do-código-doxygen)
- [Publicação no GitHub Pages](#publicação-no-github-pages)
- [Desenvolvimento](#desenvolvimento)
- [Solução de problemas](#solução-de-problemas)
- [Segurança](#segurança)
- [Estado atual e próximos passos](#estado-atual-e-próximos-passos)

## Visão geral

```mermaid
flowchart LR
    phone["Celular Android<br/>ou computador<br/>(app)"]
    esp["ESP32-S3<br/>(firmware)"]
    urt["Adaptador<br/>FE-URT-2"]
    servo["Servo STS3250<br/>(tornozelo)"]
    psu["Fonte externa<br/>6–12 V"]

    phone <-- "USB-C · 115200 bps<br/>comandos e telemetria" --> esp
    esp <-- "UART 1 Mbps<br/>protocolo Feetech" --> urt
    urt <-- "barramento TTL" --> servo
    psu -- "alimentação do motor" --> urt
```

1. **Ensinar**: o motor fica solto (sem torque). O profissional move o pé do
   paciente devagar pela amplitude desejada, e a ESP32 lê a posição do encoder
   a cada 100 ms, por até 60 s.
2. **Salvar**: ao concluir, a trajetória vai para a flash da ESP32 (NVS) e
   continua lá depois de desligar a órtese.
3. **Executar**: a órtese leva o pé até o ponto inicial e reproduz o movimento
   no mesmo ritmo do ensino, ou mais devagar, repetindo quantas vezes for
   pedido.
4. **Acompanhar**: o app mostra o tornozelo ao vivo, a amplitude ensinada, o
   gráfico do movimento e o progresso das repetições. O botão **Emergência**
   está sempre visível e solta o motor na hora.

Os ângulos são mostrados em relação à **posição neutra** (0°, pé a 90° da
perna), calibrável na aba Técnico. Positivo é **dorsiflexão** (ponta do pé para
cima) e negativo é **plantiflexão** (ponta para baixo).

## Telas do app

| Conectar | Ensinar | Executar |
|---|---|---|
| ![Tela de conexão](docs/img/01-conectar.png) | ![Ensinando o movimento](docs/img/02-ensinar.png) | ![Executando as repetições](docs/img/04-executar.png) |

| Conferir o movimento | Aba Técnico |
|---|---|
| ![Revisão do movimento](docs/img/03-revisar.png) | ![Aba técnica](docs/img/05-tecnico.png) |

As imagens são do **modo demonstração**, que simula a órtese inteira sem
hardware.

## Início rápido

**Para ver o app funcionando, sem hardware:** abra o
[app online](https://paka002.github.io/Interface-P-Equino/) e toque em
*Experimentar em modo demonstração*.

**Para usar com a órtese:**

1. Grave o firmware na ESP32‑S3 (veja [Firmware](#firmware)).
2. Ligue a fonte do servo e conecte o celular à porta **USB** da ESP32 com um
   cabo USB‑C (ou adaptador OTG).
3. Abra o app:
   - **APK (recomendado no celular)**: instale o `app-debug.apk` (veja
     [App Android](#app-android-apk)). Ao plugar a órtese, o Android oferece
     abrir o app, que conecta sozinho.
   - **Navegador**: abra o app online no Google Chrome e toque em
     *Conectar órtese*.
4. Siga o [Guia de uso clínico](#guia-de-uso-clínico).

**Para mexer no código:** veja [Desenvolvimento](#desenvolvimento).

## Guia de uso clínico

### Antes da sessão

1. Confira se a órtese está bem fixada na perna e no pé e se a fonte do motor
   está ligada.
2. Conecte o celular e abra o app. A faixa no topo deve mostrar **Pronto**.
3. **Primeira vez com esta órtese:** na aba **Técnico**, coloque o pé na
   posição neutra (90°) e toque em **Definir posição atual como 0°**. Se a
   dorsiflexão aparecer como negativa, ative **Inverter sentido**. Os dois
   ajustes ficam salvos na órtese.

### 1. Ensinar

1. Toque em **Começar a ensinar**. O motor fica solto.
2. Mova o pé do paciente **devagar**, pela amplitude desejada, no ritmo que a
   órtese deve repetir. O desenho do pé e o gráfico acompanham ao vivo.
3. Toque em **Concluir ensino**. O movimento é salvo na órtese automaticamente.

O limite é de 60 s por movimento. Ensinar de novo substitui o movimento salvo,
e o app pede confirmação antes.

### 2. Conferir

O app mostra a **dorsiflexão máxima**, a **plantiflexão máxima**, a
**amplitude** e a **duração**, com o gráfico ângulo × tempo e a faixa ensinada
desenhada em volta do pé. Confira se aparece **Salvo na órtese**.

### 3. Executar

1. Escolha as **repetições** (1, 5, 10, 20 ou contínuo) e a **velocidade**
   (10–100% da ensinada). O app mostra o tempo estimado.
2. Toque em **Iniciar execução**. A órtese primeiro vai ao ponto inicial
   (**Posicionando**) e depois reproduz o movimento (**Executando**).
3. Acompanhe a repetição atual, o progresso e o tempo restante.
   **Parar execução** interrompe, e o motor segura a posição.

### Leituras salvas

Cada ensino e cada execução ficam registrados no aparelho: ângulo, alvo, carga,
tensão e temperatura do motor, 4 vezes por segundo, mais o resultado
(concluída, interrompida, emergência). A lista fica na aba **Técnico →
Leituras salvas**, com as 40 sessões mais recentes. **Salvar CSV** exporta uma
sessão, e **Salvar todas** junta todas num arquivo. No APK, os arquivos vão
para `Download/Ortese`. Nenhum dado do paciente é guardado (LGPD).

### Emergência

O botão vermelho **EMERGÊNCIA** fica sempre visível. Ele para qualquer
gravação ou execução e **desliga o torque**: o pé fica livre na hora.

### Avisos na faixa de status

| Faixa | Significado | O que fazer |
|---|---|---|
| Órtese desconectada | Sem conexão USB | Plugue o cabo e toque em Conectar. |
| Motor sem resposta | A placa responde, mas o servo não | Verifique a fonte de 6–12 V e o cabo do motor. |
| Placa sem resposta | A placa parou de enviar dados por 3 s | Verifique o cabo USB e reconecte. |

## Estrutura do repositório

```
├── include/, src/          Firmware (PlatformIO + Arduino), uma classe por arquivo
├── examples/               Testes isolados do hardware (FE-URT-2, STS3250)
├── app/                    App web (PWA): HTML, CSS e JS sem build
│   ├── js/protocol.js      Protocolo do firmware e conversão para graus
│   ├── js/transport.js     Conexão: Web Serial, WebUSB, Android e simulador
│   ├── js/readings.js      Leituras salvas de cada sessão e exportação CSV
│   └── js/app.js           Telas e interação
├── android-app/            Projeto Capacitor que gera o APK a partir de app/
│   └── android/.../        Plugins nativos: UsbSerialPlugin (USB) e FileSaverPlugin (arquivos)
├── desktop/                Interface Python/Tkinter de engenharia
├── docs/img/               Imagens do README
├── tools/doxygen/          Filtros, tema e cabeçalho da documentação Doxygen
├── .github/workflows/      Publicação do app e da documentação no Pages
├── Doxyfile                Configuração da documentação do código
└── platformio.ini          Configuração do firmware
```

## Hardware

### Componentes

| Item | Observação |
|---|---|
| ESP32‑S3‑DevKitC‑1 **N16R8** | 16 MB de flash e 8 MB de PSRAM. A porta **USB** (nativa) fala com o app. |
| Adaptador Feetech **FE‑URT‑2** | Ponte entre a UART da ESP32 e o barramento do servo. |
| Servo Feetech **STS3250** | Servo serial TTL com encoder de 12 bits (4096 passos por volta), ID 1, 1 Mbps. |
| Fonte regulada **6–12 V** | Dimensionada para a corrente do motor. |
| Cabo USB‑C (ou adaptador OTG) | Liga o celular ou computador à ESP32. |

### Ligações

O STS3250 é TTL e deve ser ligado à porta **TTL/SCS/STS de 3 pinos** da
FE‑URT‑2, nunca à porta RS‑485 de 4 pinos `A/B/V/GND`. No cabeçalho UART da
FE‑URT‑2, selecione nível lógico **3,3 V**:

| ESP32 | FE‑URT‑2 UART |
|---|---|
| GPIO 17 (TX) | `TXD` |
| GPIO 16 (RX) | `RXD` |
| GND | `GND` |

- Alimente o servo **pela fonte externa**, nunca pelo USB da ESP32. O celular
  alimenta só a ESP32.
- O app e o Monitor Serial usam a porta **USB nativa** da ESP32‑S3
  (`ARDUINO_USB_CDC_ON_BOOT=1`), a 115200 bps. A porta *UART* da placa não é
  usada.
- Em placas sem resistores CC na porta USB‑C, o celular pode não reconhecer o
  cabo C‑C. Nesse caso, use um adaptador OTG (USB‑C macho → USB‑A fêmea) e um
  cabo USB‑A → C.
- Para testar ESP32 e FE‑URT‑2 sem o servo, use
  [`examples/fe_urt2_uart_test.cpp`](examples/fe_urt2_uart_test.cpp).

## Firmware

### Compilar e gravar

Com o [PlatformIO](https://platformio.org) (linha de comando ou extensão do VS
Code):

```sh
pio run --target upload          # compila e grava pela USB
pio device monitor --baud 115200 # abre o Monitor Serial
```

> O `platformio.ini` define `build_dir` com um caminho do Windows. Em Linux ou
> macOS, sobrescreva: `PLATFORMIO_BUILD_DIR=/tmp/pio-build pio run -t upload`.

Ao ligar, o firmware imprime a versão, carrega a trajetória e os ajustes da
flash, verifica o servo e envia o resumo `@I`.

### Como a gravação funciona

- A cada **100 ms**, o firmware lê a posição do encoder (0–4095) e a converte em
  **posição contínua**: ao passar de 4095 para 0, soma uma volta em vez de
  saltar. Assim o movimento não "dá a volta" na reprodução.
- Cada amostra guarda o tempo desde o início, a posição bruta e a contínua. O
  limite é de **600 amostras** (60 s); ao atingi-lo, a gravação termina
  sozinha.
- Ao concluir, a trajetória é salva na **NVS** (flash). Se tiver menos de 2
  pontos, é descartada.

### Como a reprodução funciona

1. **Ida ao início**: o servo vai ao primeiro ponto em velocidade moderada. Se
   não chegar em **15 s**, a execução é cancelada (`PLAY_ERROR`).
2. **Reprodução**: no instante de cada ponto (escalado pela velocidade
   escolhida), o firmware comanda o ponto seguinte com a velocidade necessária
   para chegar a tempo. Se o servo estiver atrasado, a velocidade aumenta para
   recuperar.
3. **Fim da repetição**: espera o servo chegar ao último ponto (tolerância de
   12 passos, cerca de 1°) e começa a próxima repetição ou encerra
   (`PLAY_DONE`).

O servo é configurado em **modo multivolta** (limites de ângulo 0/0) e, quando
o modelo permite, na **unidade fina de velocidade** (0,0146 RPM por unidade),
que deixa os movimentos lentos mais suaves.

### O que fica salvo na flash

Namespace NVS `ortese`:

| Chave | Conteúdo |
|---|---|
| `n` | Número de amostras |
| `traj` | Amostras (tempo, posição bruta e contínua) |
| `zero` | Posição neutra (0°), em passos |
| `inv` | Inverter o sentido exibido |
| `vel` | Velocidade da execução (10–100%) |
| `reps` | Repetições padrão (0 = contínuo) |

### Parâmetros principais

Todos ficam em [`include/Config.h`](include/Config.h):

| Parâmetro | Valor | Uso |
|---|---|---|
| `SERVO_RX_PIN` / `SERVO_TX_PIN` | 16 / 17 | UART1 ligada à FE‑URT‑2 |
| `SERVO_BAUD` | 1 000 000 | Velocidade do barramento do servo |
| `RECORD_INTERVAL_MS` | 100 ms | Período de amostragem ao ensinar |
| `MAX_SAMPLES` | 600 | Duração máxima de 60 s |
| `TELEMETRY_INTERVAL_MS` | 250 ms | Período das linhas `@T` |
| `PLAYBACK_TOLERANCE_TICKS` | 12 | Distância que conta como "chegou ao ponto" (cerca de 1°) |
| `MOVE_TO_START_TIMEOUT_MS` | 15 s | Limite para chegar ao ponto inicial |
| `MIN_SPEED_PERCENT` | 10% | Execução mais lenta permitida |
| `MAX_REPETITIONS` | 999 | Limite do comando `rep` |

## Arquitetura do firmware

O código é orientado a objetos: cada classe tem uma responsabilidade, e as
dependências são passadas pelo construtor. Não há variáveis globais de estado;
o `main.cpp` só cria o `OrthosisController`.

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
| `TrajectoryRecorder` | Modo ensinar: amostragem periódica e conversão para posição contínua. |
| `TrajectoryPlayer` | Modo executar: ida ao ponto inicial, reprodução, repetições e velocidade. |
| `DeviceStorage` | Flash (NVS): trajetória e `DeviceSettings` (neutro, sentido, velocidade, repetições). |
| `SerialProtocol` | Toda a saída serial: textos e linhas `@T`/`@I`/`@E`/`@D`. |
| `CommandReader` | Monta linhas de comando e converte argumentos. |
| `OrthosisController` | Liga os componentes, interpreta comandos e publica a telemetria. |
| `Config.h` | Pinos, temporizações e limites. |
| `PositionMath.h` | Conversões de passos, graus e posição com sinal. |

Ciclo principal (`OrthosisController::update()`, chamado em `loop()`):

1. lê os comandos completos da USB e os executa;
2. grava uma amostra, se estiver ensinando;
3. avança a reprodução, se estiver executando;
4. envia a posição ao vivo (`v`) e a telemetria `@T` a cada 250 ms.

Nada bloqueia, exceto as transações com o servo (até 25 ms cada).

## App web

App de página única em HTML, CSS e JavaScript puro (módulos ES), **sem etapa de
build**. Detalhes em [`app/README.md`](app/README.md).

| Módulo | Papel |
|---|---|
| `js/protocol.js` | `OrthosisDevice`: envia comandos, interpreta `@T`/`@I`/`@E`/`@D` e converte passos em graus. |
| `js/transport.js` | Como os bytes chegam: `WebSerialTransport`, `WebUsbCdcTransport`, `NativeSerialTransport` (APK) e `SimulatedTransport` (demonstração). |
| `js/readings.js` | `ReadingsLog`: guarda a telemetria de cada sessão no `localStorage` e monta os CSV; `saveTextFile()` salva arquivos no APK ou no navegador. |
| `js/app.js` | Telas, retorno visual (pé, faixa, gráfico) e botões. |
| `sw.js` | Service worker: deixa o app abrir sem internet depois da primeira visita. |

Para testar no computador (Chrome ou Edge):

```sh
cd app
python3 -m http.server 8000
# abra http://localhost:8000
```

O navegador só libera o USB em **HTTPS** ou `localhost`. No celular, use o app
publicado no GitHub Pages ou o APK.

## App Android (APK)

O APK empacota a mesma pasta `app/` com o [Capacitor](https://capacitorjs.com)
e troca a conexão do navegador por um plugin USB nativo (`UsbSerialPlugin`,
baseado na biblioteca usb-serial-for-android). O plugin `FileSaverPlugin` salva
os CSV em `Download/Ortese`, já que o WebView não faz downloads. Vantagens: não depende da versão
do Chrome, abre sozinho ao plugar a órtese e não pede permissão toda vez.

```sh
cd android-app
npm install                                            # só na primeira vez
JAVA_HOME=/snap/android-studio/current/jbr npm run apk # precisa de JDK 21+ com javac
```

O APK sai em `android-app/android/app/build/outputs/apk/debug/app-debug.apk`.
Para instalar, copie o arquivo para o celular ou use `adb install -r <apk>`.
Detalhes e limitações em [`android-app/README.md`](android-app/README.md).

## Interface desktop (Python)

[`desktop/servo_interface.py`](desktop/servo_interface.py) é uma interface
Tkinter de engenharia: envia comandos, mostra o gráfico da telemetria e coleta
ou envia CSV. Precisa de Python 3 com `pyserial`. Veja
[`desktop/README.md`](desktop/README.md).

## Comandos seriais

O app usa estes comandos por baixo. Eles também podem ser digitados no Monitor
Serial ou no console da aba Técnico. As linhas terminam em `\n` ou `\r`, e
maiúsculas e minúsculas são equivalentes.

| Comando | Ação |
|---|---|
| `p` | Verifica se o servo responde (PING). |
| `a` / `v` | Mostra a posição atual / liga ou desliga a posição ao vivo. |
| `m 180` | Move para 180° (ângulo absoluto do servo, 0–360). `m` sozinho pede o ângulo na próxima linha. |
| `l` | Inicia a gravação (ensinar) com o torque desligado. |
| `x` | Encerra a gravação (e salva) ou para a execução (o motor segura a posição). |
| `r` / `r 10` / `r loop` | Executa com as repetições configuradas / 10 vezes / continuamente. |
| `e` | **Emergência**: para tudo e desliga o torque. |
| `vel 60` | Velocidade da execução, 10–100% da ensinada (salva na flash). |
| `rep 5` | Repetições padrão, 0 = contínuo (salva na flash). |
| `zero` | Define a posição atual como neutra (0° do tornozelo). |
| `inv 0` / `inv 1` | Inverte o sentido exibido (dorsiflexão ↔ plantiflexão). |
| `s` | Salva a trajetória na flash (normalmente é automático). |
| `c` | Apaga a trajetória da RAM e da flash. |
| `d` | Imprime a trajetória em CSV. |
| `u` | Importa uma trajetória: envie linhas `tempo_ms,ticks_continuos` e termine com `fim`. |
| `info` | Envia o resumo `@I`. |
| `o` | Desliga o torque. |
| `h` | Mostra a ajuda. |

## Protocolo com o aplicativo

Além das mensagens de texto, o firmware envia linhas estruturadas que o app
(`app/js/protocol.js`) e a interface Python interpretam.

**`@T` (telemetria, a cada 250 ms)**, 22 campos nesta ordem:

`positionRaw, positionTicks, goalRaw, goalTicks, speedRaw, speedTicks, loadRaw,
loadPercent, voltage, temp, status, moving, torque, logging, playing,
sampleCount, nextSample, elapsedMs, repetition, repetitions, speedPercent,
movingToStart`

Quando o servo não responde, os campos do servo vêm zerados e `status = 255`.
Os 4 últimos campos entraram na versão 2; leitores antigos usam só os 18
primeiros.

**`@I` (resumo)**: `versão, amostras, duração_ms, min_ticks, max_ticks, salvo,
neutro_ticks, inverter, velocidade_%, repetições`. É enviado ao ligar, com o
comando `info` e depois de qualquer mudança de trajetória ou ajuste.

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
velocidade), `PLAY_DONE`, `PLAY_ERROR` e `CONFIG`.

## Documentação do código (Doxygen)

Todo o código tem comentários no padrão Doxygen: firmware (C++), app
(JavaScript), plugin Android (Java) e interface desktop (Python). A documentação gerada inclui diagramas de
classes, de colaboração e de includes, o código-fonte navegável e este README
como página inicial.

- **Online**: <https://paka002.github.io/Interface-P-Equino/docs/>, atualizada a
  cada push na `master`.
- **Local**:

  ```sh
  sudo apt install doxygen graphviz   # uma vez (python3 também é necessário)
  git submodule update --init         # baixa o tema (uma vez por clone)
  doxygen                             # na raiz do repositório
  xdg-open docs/html/index.html
  ```

O Doxygen não lê JavaScript moderno. Por isso,
[`tools/doxygen/js_filter.py`](tools/doxygen/js_filter.py) converte cada `.js`
em declarações no estilo C++ antes da leitura, mantendo os comentários e os
números de linha. Já [`tools/doxygen/md_filter.py`](tools/doxygen/md_filter.py)
cria os identificadores dos títulos para os links dos README, e
[`tools/doxygen/py_filter.py`](tools/doxygen/py_filter.py) esconde os atributos
`self.x` da interface Tkinter. A saída (`docs/html/`) não é versionada.

A aparência usa o tema [doxygen-awesome-css](https://jothepro.github.io/doxygen-awesome-css/)
(submódulo em `tools/doxygen/doxygen-awesome-css`), com modo escuro, botão de
copiar código e índice interativo. As cores ficam em
[`tools/doxygen/theme.css`](tools/doxygen/theme.css), e
[`tools/doxygen/header.html`](tools/doxygen/header.html) carrega o tema e o
[mermaid](https://mermaid.js.org), que desenha os diagramas dos README.

Ao documentar código novo, use `/** @brief ... @param ... @return ... */` antes
de cada classe, método e função. O Doxygen avisa o que ficou sem documentação,
e o workflow mostra esses avisos em cada pull request.

## Publicação no GitHub Pages

O workflow [`.github/workflows/pages.yml`](.github/workflows/pages.yml) roda a
cada push na `master` e:

1. gera a documentação com o Doxygen;
2. monta o site, com o `app/` na raiz e a documentação em `/docs/`;
3. publica no GitHub Pages.

Em pull requests, ele só gera a documentação (para mostrar os avisos), sem
publicar. O Pages do repositório precisa estar configurado com
*Settings → Pages → Source: GitHub Actions*.

## Desenvolvimento

### Fluxo de trabalho

- A `master` tem sempre a versão estável. Cada mudança é feita numa branch
  (`feature/...`, `fix/...`, `refactor/...`, `docs/...`) e entra por pull
  request **direto na `master`**.
- Commits **pequenos e focados**, em inglês, começando com um
  [gitmoji](https://gitmoji.dev) em código (`:sparkles:`, `:bug:`, `:memo:`,
  `:recycle:`...). Exemplo:
  `:bug: Call native UsbSerial plugin through the Capacitor bridge`.
- Cada commit do firmware deve compilar sozinho.
- Depois do merge, apague a branch.

### Onde mexer

| Para... | Arquivo |
|---|---|
| Mudar pinos, tempos ou limites | `include/Config.h` |
| Criar um comando serial | `OrthosisController::handleLine()` e `SerialProtocol::help()` |
| Mudar o algoritmo de reprodução | `src/TrajectoryPlayer.cpp` |
| Mudar textos ou telas do app | `app/index.html`, `app/css/style.css`, `app/js/app.js` |
| Interpretar uma linha nova do firmware | `app/js/protocol.js` (e o simulador em `transport.js`) |
| Mudar a conexão USB no APK | `android-app/android/app/src/main/java/br/ortese/ativa/UsbSerialPlugin.java` |

Uma mudança no protocolo precisa ser feita nos dois lados (firmware e
`protocol.js`), no simulador e nas tabelas deste README.

## Solução de problemas

| Sintoma | Causa provável | Solução |
|---|---|---|
| O celular não reconhece a órtese | Cabo só de carga, ou porta USB‑C sem resistores CC | Use um cabo de dados, ou adaptador OTG + cabo USB‑A → C. Conecte na porta **USB**, não na *UART*. |
| "Este navegador não acessa USB" | Navegador sem Web Serial nem WebUSB | Use o Google Chrome ou o APK. |
| O botão Conectar não aparece no celular | Página aberta por HTTP | Use o endereço HTTPS do GitHub Pages ou o APK. |
| "Motor sem resposta" | Fonte do servo desligada ou cabo do motor com problema | Ligue a fonte de 6–12 V; confira a porta TTL da FE‑URT‑2 e o nível de 3,3 V. |
| A placa reinicia ao conectar | DTR/RTS acionados pelo programa serial | O app já mantém DTR/RTS desligados; em outros programas, desative-os. |
| O movimento aparece invertido no app | Sentido de montagem do servo | Aba Técnico → **Inverter sentido**. |
| 0° não corresponde ao pé a 90° | Posição neutra não calibrada | Aba Técnico → **Definir posição atual como 0°**. |
| A execução é cancelada na ida ao início | O servo não chegou ao ponto em 15 s | Verifique a carga, a fixação e a fonte. |
| "Nenhum movimento ensinado" depois de ensinar, ou o pé "salta" na tela | Linhas da serial cortadas (versões antigas do APK) | Atualize o APK. Linhas corrompidas agora são descartadas e a trajetória é pedida de novo; se ainda falhar, troque o cabo. |
| Não acho o CSV exportado no celular | Pasta do Android | Android 10+: `Download/Ortese`. Android 8–9: `Android/data/br.ortese.ativa/files/Documents`. |
| `pio run` falha com caminho `C:/Users/...` | `build_dir` do Windows no `platformio.ini` | `PLATFORMIO_BUILD_DIR=/tmp/pio-build pio run`. |

## Segurança

- A execução não pode exceder a velocidade, o torque, a aceleração e os limites
  mecânicos do STS3250, **nem a amplitude confortável do paciente**. O firmware
  reproduz exatamente o que foi ensinado: ensine apenas movimentos seguros.
- Teste primeiro **sem carga**, depois com a órtese vazia e só então com o
  paciente, sempre começando com velocidade baixa.
- O botão **Emergência** (comando `e`) solta o motor imediatamente.
- A ida ao ponto inicial tem tempo limite, e falhas de leitura do servo
  interrompem a execução (`PLAY_ERROR`).
- Este é um protótipo de pesquisa, **não um dispositivo médico certificado**.

## Estado atual e próximos passos

**Pronto:**
- Firmware v2.0.0 com gravação, reprodução, repetições, velocidade, calibração
  e emergência, tudo salvo na flash.
- App web (PWA) com fluxo clínico em três passos, retorno visual e modo
  demonstração.
- APK Android com USB nativo e conexão automática.
- Leituras de cada sessão salvas no aparelho, com exportação em CSV.
- Documentação Doxygen de todo o código, publicada pelo GitHub Actions.

**Falta validar:**
- Gravação e reprodução com o STS3250 conectado. Antes, teste a ponte serial
  com `examples/fe_urt2_uart_test.cpp`.
- O APK em celulares reais, com a órtese.

**Ideias:**
- Vários movimentos salvos por paciente.
- APK *release* assinado para distribuição.
