# Interface desktop do servo

Interface `tkinter` para comunicar com o ESP32 exclusivamente pela porta USB
serial. Ela não utiliza Wi-Fi nem Bluetooth.

## Requisitos

Use o Python do Windows, pois ele inclui a biblioteca gráfica `tkinter`. Instale
`pyserial` nele uma única vez:

```powershell
py -3 -m pip install pyserial
```

## Execução

Na raiz do projeto (`Pequiteste`), execute:

```powershell
py -3 desktop\servo_interface.py
```

A interface inicia com `COM7` e `115200` como valores padrão. Selecione outra
porta ou baud rate antes de conectar, se necessário. A abertura da serial cria
`Serial(port=None)`, desativa DTR/RTS antes de abrir a porta e os mantém
desativados, para evitar reset desnecessário do ESP32.

## Operação

- Os botões enviam `p`, `a`, `m graus`, `l`, `r`, `x`, `c` e `o` pela serial.
- O gráfico Canvas usa linhas de telemetria no formato
  `@T,positionRaw,positionTicks,goalRaw,goalTicks,speedRaw,speedTicks,loadRaw,loadPercent,voltage,temp,status,moving,torque,logging,playing,sampleCount,nextSample,elapsedMs`.
  Linhas que não sejam telemetria continuam visíveis no log serial.
- **Coletar CSV do firmware** pede o arquivo de destino, manda `d`, reconhece o
  cabeçalho `tempo_ms,ticks_brutos,ticks_continuos,angulo_continuo_graus`, coleta
  as linhas e salva automaticamente ao receber a linha final `# ... amostras`.
  O botão de finalizar permite salvar uma coleta interrompida.
- **Carregar CSV e enviar** aceita CSV com, no mínimo, `tempo_ms` e
  `ticks_continuos`; transmite `u`, uma linha `tempo_ms,ticks_continuos` por
  amostra e finalmente `fim`.

O firmware deste projeto já foi ampliado para publicar a telemetria estruturada
`@T,...` quatro vezes por segundo e receber o protocolo `u`/`fim`. Portanto,
use a versão atual de `src/main.cpp` enviada à placa antes de abrir a interface.
