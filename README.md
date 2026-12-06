# Controlador embarcado: ensinar e reproduzir com STS3250

Firmware para ESP32 + FE-URT-2 + servo Feetech **STS3250**. Ele registra a trajetória medida pelo encoder e a reproduz depois, preservando os tempos entre os pontos.

## Funcionamento

1. Selecione o armazenamento: `ram` (temporário) ou `flash` (persiste após desligar).
2. Inicie a gravação com `r`. O firmware desliga o torque; mova o eixo manualmente pela amplitude e no tempo desejados.
3. Encerre com `x`. No modo `flash`, a trajetória é salva automaticamente na memória NVS da ESP32.
4. Execute `y` para reproduzir. A ESP32 comanda cada posição gravada no instante correspondente e calcula a velocidade de cada segmento.

Cada ponto contém:

- tempo desde o início da gravação (`ms`);
- posição do encoder (`0–4095` ticks, aproximadamente `0–360°`).

O projeto suporta até 500 pontos: 50 segundos usando o intervalo padrão de 100 ms. Use `i 50` para maior resolução temporal (25 s máximos), ou `i 200` para 100 s.

> A reprodução não pode exceder a velocidade, torque, aceleração e limites mecânicos do STS3250. Se a trajetória gravada for rápida demais, o servo pode atrasar o alvo. Comece com movimentos lentos e sem carga.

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
| `a` | mostra a posição atual do encoder |
| `ram` | seleciona armazenamento temporário em RAM |
| `flash` | seleciona armazenamento persistente na flash |
| `r` | inicia gravação e desliga o torque |
| `x` | encerra gravação ou cancela reprodução |
| `y` | reproduz a trajetória atual |
| `s` / `l` | salva / carrega manualmente a trajetória da flash |
| `c` | apaga trajetória da RAM e da flash |
| `i 100` | define o intervalo de amostragem entre 20 e 1000 ms |
| `o` | desliga o torque |
| `h` | exibe ajuda |

## Estado atual de hardware

Como o servo ainda não está disponível, valide primeiro a ponte serial com `examples/fe_urt2_uart_test.cpp`. A implementação de gravação/reprodução não pode ser validada sem o STS3250 conectado.
