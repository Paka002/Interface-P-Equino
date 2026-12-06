# App da órtese (PWA)

Interface para o profissional de saúde operar a órtese ativa pelo **celular
Android ligado à ESP32 por cabo USB‑C**, ou por um computador. É uma página web
instalável (PWA): não usa Wi‑Fi nem Bluetooth para falar com a órtese, e o
movimento ensinado fica **gravado na flash da ESP32**. Ao religar a órtese, ele
continua lá.

## Telas

**Sessão** (uso clínico), em três passos:

1. **Ensinar**: solta o motor e grava o movimento feito à mão (até 60 s).
2. **Conferir**: gráfico do movimento, dorsiflexão/plantiflexão máximas,
   amplitude, duração e confirmação de que está salvo na órtese.
3. **Executar**: número de repetições (1, 5, 10, 20 ou contínuo), velocidade
   (25–100% da ensinada), tempo estimado e progresso ao vivo.

O desenho do tornozelo acompanha o pé em tempo real. Ele mostra a faixa ensinada
e, durante a execução, o alvo. O botão vermelho **Emergência** fica sempre
visível: ele para tudo e desliga o torque, deixando o pé livre.

**Técnico**: telemetria do servo, calibração da posição neutra (0°) e do sentido,
movimento manual por ângulo, ping, desligar torque, exportar/importar CSV, apagar
o movimento e console serial com envio de comandos.

**Modo demonstração**: simula a órtese inteira no navegador para treinamento
e apresentações, sem hardware.

## Como usar no celular

1. A página precisa ser servida por **HTTPS** (ou `localhost`), por exigência do
   navegador para acessar USB. O jeito mais simples é o GitHub Pages: o workflow
   `.github/workflows/pages.yml` publica a pasta `app/` a cada push na `master`
   (ative em *Settings → Pages → Source: GitHub Actions*).
2. Abra o endereço no **Google Chrome do Android** e use *Adicionar à tela
   inicial*. Depois disso, o app abre sem internet.
3. Ligue o celular à porta **USB** (nativa) da ESP32‑S3, não à porta *UART*, e
   toque em **Conectar órtese**. Nas próximas vezes, ele conecta sozinho ao
   plugar o cabo.

Cabo: em placas DevKitC sem resistores CC na porta USB‑C, o cabo C‑C pode não ser
reconhecido. Nesse caso, use um adaptador OTG (USB‑C macho → USB‑A fêmea) e um
cabo USB‑A → C. O celular alimenta apenas a ESP32. **O servo continua precisando
da fonte externa de 6–12 V.**

Conexão: usa Web Serial quando o Chrome oferece (computador e Android recente).
Caso contrário, usa WebUSB (CDC‑ACM). As duas usam 115200 bps com DTR/RTS
desligados, para não reiniciar a placa.

## Testar no computador

```sh
cd app
python3 -m http.server 8000
# abra http://localhost:8000 no Chrome/Edge
```

## Estrutura e migração para app nativo

| Arquivo | Papel |
|---|---|
| `js/transport.js` | Como os bytes chegam: Web Serial, WebUSB e simulador |
| `js/protocol.js` | Protocolo do firmware (`@T`, `@I`, `@E`, `@D`) e conversão para graus |
| `js/app.js` | Telas e interação |

Para virar um app Android de loja, empacote esta pasta com **Capacitor** (ou uma
TWA) e escreva só um novo transporte. Por exemplo, `CapacitorSerialTransport`,
usando um plugin USB‑serial nativo com os mesmos métodos `open`, `write`,
`close`, `onLine` e `onClose`. Protocolo e telas não mudam.

## Protocolo usado pelo app

| Linha | Conteúdo |
|---|---|
| `@T,…` | telemetria a cada 250 ms (18 campos originais + `repetition,repetitions,speedPercent,movingToStart`) |
| `@I,versão,amostras,duração_ms,min,max,salvo,neutro,inverter,vel%,reps` | resumo da trajetória e ajustes |
| `@E,NOME,valor[,mensagem]` | eventos: `REC_START`, `REC_STOP`, `SAVED`, `PLAY_DONE`, `REP_DONE`, `PLAY_STOP`, `PLAY_ERROR`, `ESTOP`, `UPLOAD_DONE`, `CLEARED` |
