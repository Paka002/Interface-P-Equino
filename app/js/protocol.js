/**
 * @file protocol.js
 * @brief Protocolo de texto entre o app e o firmware da órtese.
 *
 * O firmware fala por linhas de texto. As linhas estruturadas começam com `@`:
 *
 * | Prefixo | Conteúdo |
 * |---|---|
 * | `@T,...` | telemetria periódica (4 vezes por segundo) |
 * | `@I,...` | resumo da trajetória salva e dos ajustes |
 * | `@E,NOME,valor[,mensagem]` | eventos pontuais |
 * | `@D,...` | diagnóstico ponto a ponto da gravação e da reprodução |
 *
 * As demais linhas são mensagens para pessoas e vão para o console técnico.
 * O formato completo de cada linha está no README do repositório.
 */

/** Passos do encoder do servo em uma volta completa (360°). */
export const TICKS_PER_TURN = 4096;
/** Duração máxima de uma gravação, em ms (600 amostras a cada 100 ms). */
export const MAX_RECORDING_MS = 60000;

/** Nomes dos campos da linha `@T`, na ordem enviada pelo firmware. */
const TELEMETRY_FIELDS = [
  "positionRaw", "positionTicks", "goalRaw", "goalTicks", "speedRaw", "speedTicks",
  "loadRaw", "loadPercent", "voltage", "temp", "status", "moving", "torque", "logging",
  "playing", "sampleCount", "nextSample", "elapsedMs", "repetition", "repetitions",
  "speedPercent", "movingToStart",
];
/** Nomes dos campos da linha `@I`, na ordem enviada pelo firmware. */
const INFO_FIELDS = [
  "version", "sampleCount", "durationMs", "minTicks", "maxTicks", "stored", "neutralTicks",
  "invert", "speedPercent", "repetitions",
];
/** Cabeçalho do CSV que o firmware imprime no comando `d` (dump da trajetória). */
const CSV_HEADER = "tempo_ms,ticks_brutos,ticks_continuos,angulo_continuo_graus";

/**
 * @brief Converte pares `chave=valor` em um objeto com valores numéricos.
 * @param parts Lista de textos no formato `chave=valor`.
 * @return Objeto `{chave: número}`; itens sem `=` são ignorados.
 */
function parseKeyValues(parts) {
  const result = {};
  for (const part of parts) {
    const [key, value] = part.split("=");
    if (value !== undefined) result[key] = Number(value);
  }
  return result;
}

/**
 * @brief Órtese conectada: envia comandos e interpreta as linhas do firmware.
 *
 * Independe do meio físico: recebe um transporte (USB do navegador, USB do
 * app Android ou simulador) com a interface `open()`, `write()`, `close()`,
 * `onLine` e `onClose`.
 *
 * Eventos emitidos (`CustomEvent`, dados em `detail`):
 * - `connection`: `{connected, label}` ou `{connected: false, reason}`;
 * - `telemetry`: objeto com os campos de @ref TELEMETRY_FIELDS e `servoOk`;
 * - `info`: objeto com os campos de @ref INFO_FIELDS;
 * - `trajectory`: lista `[{t, ticks}]` recebida pelo comando `d`;
 * - `event`: `{name, value, message}` de cada linha `@E`;
 * - `rec-sample`, `play-sample`, `play-aligned`: pontos de diagnóstico `@D`;
 * - `log`: `{text, kind}` para o console técnico;
 * - `sent`: texto de cada comando enviado.
 */
export class OrthosisDevice extends EventTarget {
  /** Cria o dispositivo desconectado e sem trajetória. */
  constructor() {
    super();
    this.transport = null;
    this.telemetry = null;
    this.info = null;
    this.trajectory = []; // [{t, ticks}] na escala de tempo ensinada
    this.dumpBuffer = null;
    this.lastTelemetryAt = 0;
    this.queue = Promise.resolve();
  }

  /** @return `true` enquanto há um transporte aberto. */
  get connected() {
    return this.transport !== null;
  }

  /**
   * @brief Dispara um `CustomEvent`.
   * @param type Nome do evento.
   * @param detail Dados do evento.
   */
  _emit(type, detail) {
    this.dispatchEvent(new CustomEvent(type, { detail }));
  }

  /**
   * @brief Abre o transporte e passa a usá-lo, desconectando o anterior.
   *
   * Logo após conectar, pede o resumo (`info`) e a trajetória (`d`); repete o
   * pedido 1,5 s depois, caso a placa tenha reiniciado ao abrir a porta.
   * @param transport Transporte ainda fechado.
   * @throws Error se o transporte não abrir.
   */
  async connect(transport) {
    if (this.transport) await this.disconnect();
    transport.onLine = (line) => this._handleLine(line);
    transport.onClose = (reason) => {
      if (this.transport !== transport) return;
      this.transport = null;
      this.telemetry = null;
      this._emit("connection", { connected: false, reason });
    };
    await transport.open();
    this.transport = transport;
    this.lastTelemetryAt = performance.now();
    this._emit("connection", { connected: true, label: transport.label });
    // A placa pode ter reiniciado ao abrir a porta; repete o pedido depois.
    this.send("info");
    this.send("d");
    setTimeout(() => this.connected && !this.info && (this.send("info"), this.send("d")), 1500);
  }

  /** Fecha o transporte atual, se houver. */
  async disconnect() {
    const transport = this.transport;
    if (!transport) return;
    await transport.close();
  }

  /**
   * @brief Envia um comando ao firmware.
   *
   * Os envios entram numa fila, para que as linhas nunca se intercalem.
   * @param command Linha de comando, sem quebra de linha.
   * @return Promise que resolve `true` se enviou e `false` se falhou ou não há conexão.
   */
  send(command) {
    if (!this.transport) return Promise.resolve(false);
    const transport = this.transport;
    this._emit("sent", command);
    this.queue = this.queue
      .then(() => transport.write(command))
      .then(() => true)
      .catch((error) => {
        this._emit("log", { text: "Falha ao enviar: " + error.message, kind: "error" });
        return false;
      });
    return this.queue;
  }

  /**
   * @brief Substitui a trajetória da órtese (comandos `u`, pontos e `fim`).
   * @param samples Lista `[{t, ticks}]`, com tempo em ms e posição contínua em passos.
   */
  async uploadTrajectory(samples) {
    await this.send("u");
    for (const sample of samples) await this.send(`${Math.round(sample.t)},${Math.round(sample.ticks)}`);
    await this.send("fim");
  }

  /**
   * @brief Converte uma posição do encoder em ângulo do tornozelo.
   * @param ticks Posição em passos do encoder.
   * @return Graus em relação à posição neutra, de -180 a 180, com o sentido já
   *         invertido se a órtese estiver configurada assim.
   */
  angleOf(ticks) {
    const info = this.info || { neutralTicks: 0, invert: 0 };
    let delta = (ticks - info.neutralTicks) % TICKS_PER_TURN;
    if (delta > TICKS_PER_TURN / 2) delta -= TICKS_PER_TURN;
    if (delta < -TICKS_PER_TURN / 2) delta += TICKS_PER_TURN;
    const degrees = (delta * 360) / TICKS_PER_TURN;
    return info.invert ? -degrees : degrees;
  }

  /**
   * @brief Converte uma sequência contínua de posições em ângulos, sem saltos de volta.
   * @param ticksList Posições contínuas (multivolta), em passos.
   * @return Ângulos em graus, com o primeiro igual a angleOf() do primeiro ponto.
   */
  anglesOf(ticksList) {
    if (!ticksList.length) return [];
    const first = this.angleOf(ticksList[0]);
    const sign = this.info && this.info.invert ? -1 : 1;
    return ticksList.map((ticks) => first + (sign * (ticks - ticksList[0]) * 360) / TICKS_PER_TURN);
  }

  /** @return Duração da trajetória carregada, em ms (0 se vazia). */
  get trajectoryDurationMs() {
    return this.trajectory.length ? this.trajectory[this.trajectory.length - 1].t : 0;
  }

  /**
   * @brief Interpreta uma linha recebida do firmware e emite os eventos correspondentes.
   *
   * Também monta a trajetória a partir do CSV do comando `d`, que vai do
   * cabeçalho @ref CSV_HEADER até a linha `# N amostras`.
   * @param line Linha sem a quebra de linha.
   */
  _handleLine(line) {
    if (this.dumpBuffer !== null) {
      if (line.startsWith("#")) {
        this.trajectory = this.dumpBuffer;
        this.dumpBuffer = null;
        this._emit("trajectory", this.trajectory);
        return;
      }
      const cells = line.split(",");
      if (cells.length === 4 && /^\d+$/.test(cells[0])) {
        this.dumpBuffer.push({ t: Number(cells[0]), ticks: Number(cells[2]) });
        return;
      }
      if (!line.startsWith("@")) this.dumpBuffer = null; // dump interrompido
    }
    if (line === CSV_HEADER) {
      this.dumpBuffer = [];
      return;
    }

    if (line.startsWith("@T,")) return this._parseTelemetry(line);
    if (line.startsWith("@I,")) return this._parseInfo(line);
    if (line.startsWith("@E,")) {
      const [, name, value, ...message] = line.split(",");
      this._emit("event", { name, value: Number(value), message: message.join(",") });
      this._emit("log", { text: line, kind: "event" });
      return;
    }
    if (line.startsWith("@D,")) {
      const parts = line.split(",");
      if (parts[1] === "REC") {
        this._emit("rec-sample", { t: Number(parts[2]), ticks: Number(parts[4]) });
      } else if (parts[1] === "PLAY") {
        const kv = parseKeyValues(parts.slice(3));
        this._emit("play-sample", { t: Number(parts[2]), target: kv.target, actual: kv.actual });
      } else if (parts[1] === "PLAY_ALIGNED") {
        this._emit("play-aligned", {});
      }
      this._emit("log", { text: line, kind: "debug" });
      return;
    }
    this._emit("log", { text: line, kind: "rx" });
  }

  /**
   * @brief Lê uma linha `@T` e emite `telemetry`.
   * @param line Linha completa, começando por `@T,`.
   */
  _parseTelemetry(line) {
    const values = line.split(",").slice(1);
    if (values.length < 18) return;
    const telemetry = {};
    TELEMETRY_FIELDS.forEach((field, index) => {
      telemetry[field] = index < values.length ? Number(values[index]) : 0;
    });
    telemetry.servoOk = telemetry.status !== 255;
    this.telemetry = telemetry;
    this.lastTelemetryAt = performance.now();
    this._emit("telemetry", telemetry);
    this._emit("log", { text: line, kind: "telemetry" });
  }

  /**
   * @brief Lê uma linha `@I` e emite `info`.
   * @param line Linha completa, começando por `@I,`.
   */
  _parseInfo(line) {
    const values = line.split(",").slice(1);
    const info = {};
    INFO_FIELDS.forEach((field, index) => {
      info[field] = field === "version" ? values[index] : Number(values[index] || 0);
    });
    this.info = info;
    this._emit("info", info);
    this._emit("log", { text: line, kind: "info" });
  }
}
