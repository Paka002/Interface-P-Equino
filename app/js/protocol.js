// Protocolo de texto do firmware da órtese (ver src/main.cpp).
//
// Linhas estruturadas:
//   @T,...  telemetria periódica (4x por segundo)
//   @I,...  resumo da trajetória salva e ajustes
//   @E,NOME,valor[,mensagem]  eventos pontuais
//   @D,...  diagnóstico (gravação/reprodução ponto a ponto)
// Demais linhas são mensagens para humanos (vão para o console técnico).

export const TICKS_PER_TURN = 4096;
export const MAX_RECORDING_MS = 60000;

const TELEMETRY_FIELDS = [
  "positionRaw", "positionTicks", "goalRaw", "goalTicks", "speedRaw", "speedTicks",
  "loadRaw", "loadPercent", "voltage", "temp", "status", "moving", "torque", "logging",
  "playing", "sampleCount", "nextSample", "elapsedMs", "repetition", "repetitions",
  "speedPercent", "movingToStart",
];
const INFO_FIELDS = [
  "version", "sampleCount", "durationMs", "minTicks", "maxTicks", "stored", "neutralTicks",
  "invert", "speedPercent", "repetitions",
];
const CSV_HEADER = "tempo_ms,ticks_brutos,ticks_continuos,angulo_continuo_graus";

function parseKeyValues(parts) {
  const result = {};
  for (const part of parts) {
    const [key, value] = part.split("=");
    if (value !== undefined) result[key] = Number(value);
  }
  return result;
}

export class OrthosisDevice extends EventTarget {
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

  get connected() {
    return this.transport !== null;
  }

  _emit(type, detail) {
    this.dispatchEvent(new CustomEvent(type, { detail }));
  }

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

  async disconnect() {
    const transport = this.transport;
    if (!transport) return;
    await transport.close();
  }

  // Envia comandos em série, para não intercalar linhas.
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

  async uploadTrajectory(samples) {
    await this.send("u");
    for (const sample of samples) await this.send(`${Math.round(sample.t)},${Math.round(sample.ticks)}`);
    await this.send("fim");
  }

  // ---- Conversões de ângulo (graus relativos à posição neutra) ----
  angleOf(ticks) {
    const info = this.info || { neutralTicks: 0, invert: 0 };
    let delta = (ticks - info.neutralTicks) % TICKS_PER_TURN;
    if (delta > TICKS_PER_TURN / 2) delta -= TICKS_PER_TURN;
    if (delta < -TICKS_PER_TURN / 2) delta += TICKS_PER_TURN;
    const degrees = (delta * 360) / TICKS_PER_TURN;
    return info.invert ? -degrees : degrees;
  }

  // Ângulos de uma sequência contínua, sem saltos de volta.
  anglesOf(ticksList) {
    if (!ticksList.length) return [];
    const first = this.angleOf(ticksList[0]);
    const sign = this.info && this.info.invert ? -1 : 1;
    return ticksList.map((ticks) => first + (sign * (ticks - ticksList[0]) * 360) / TICKS_PER_TURN);
  }

  get trajectoryDurationMs() {
    return this.trajectory.length ? this.trajectory[this.trajectory.length - 1].t : 0;
  }

  // ---- Recepção ----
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
