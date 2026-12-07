// Transportes de linha de texto entre o app e a ESP32.
//
// Todos expõem a mesma interface, para que a interface não dependa de como a
// órtese está ligada (e para que um app nativo possa trocar só esta camada):
//   await t.open()           -> conecta (pode pedir permissão ao usuário)
//   await t.write(text)      -> envia uma linha (o "\n" é acrescentado aqui)
//   await t.close()
//   t.onLine = (line) => {}  -> cada linha recebida, sem "\r\n"
//   t.onClose = (reason) => {}
//   t.label                  -> nome curto para exibir

// VID da Espressif (USB nativo do ESP32-S3) e de conversores USB-UART comuns.
const USB_FILTERS = [
  { usbVendorId: 0x303a },
  { usbVendorId: 0x10c4 }, // CP210x
  { usbVendorId: 0x1a86 }, // CH340/CH343
];
const BAUD_RATE = 115200;

class LineSplitter {
  constructor(onLine) {
    this.buffer = "";
    this.onLine = onLine;
  }
  push(text) {
    this.buffer += text;
    let index;
    while ((index = this.buffer.indexOf("\n")) >= 0) {
      const line = this.buffer.slice(0, index).replace(/\r/g, "").replace(/\x1b\[2K/g, "");
      this.buffer = this.buffer.slice(index + 1);
      if (line.length) this.onLine(line);
    }
    // Proteção contra lixo sem quebra de linha.
    if (this.buffer.length > 4096) this.buffer = "";
  }
}

// ---------------------------------------------------------------------------
// Web Serial: Chrome/Edge no computador e Chrome no Android (versões recentes).
// ---------------------------------------------------------------------------
export class WebSerialTransport {
  static isSupported() {
    return "serial" in navigator;
  }

  constructor(port = null) {
    this.port = port;
    this.label = "USB (Web Serial)";
    this.onLine = () => {};
    this.onClose = () => {};
    this.reader = null;
    this.closing = false;
  }

  async open() {
    if (!this.port) {
      this.port = await navigator.serial.requestPort({ filters: USB_FILTERS });
    }
    await this.port.open({ baudRate: BAUD_RATE, bufferSize: 8192 });
    // Mantém DTR/RTS desativados (como a interface Python) para evitar reset.
    try {
      await this.port.setSignals({ dataTerminalReady: false, requestToSend: false });
    } catch (_) {
      /* alguns adaptadores não suportam */
    }
    this.closing = false;
    this._readLoop();
  }

  async _readLoop() {
    const splitter = new LineSplitter((line) => this.onLine(line));
    const decoder = new TextDecoder();
    let reason = "Cabo desconectado.";
    try {
      while (this.port.readable && !this.closing) {
        this.reader = this.port.readable.getReader();
        try {
          for (;;) {
            const { value, done } = await this.reader.read();
            if (done) break;
            splitter.push(decoder.decode(value, { stream: true }));
          }
        } finally {
          this.reader.releaseLock();
          this.reader = null;
        }
      }
    } catch (error) {
      reason = "Conexão perdida: " + error.message;
    }
    if (!this.closing) {
      try {
        await this.port.close();
      } catch (_) {}
      this.onClose(reason);
    }
  }

  async write(text) {
    const writer = this.port.writable.getWriter();
    try {
      await writer.write(new TextEncoder().encode(text.replace(/[\r\n]+$/, "") + "\n"));
    } finally {
      writer.releaseLock();
    }
  }

  async close() {
    this.closing = true;
    try {
      if (this.reader) await this.reader.cancel();
      await this.port.close();
    } catch (_) {}
    this.onClose("Desconectado.");
  }
}

// ---------------------------------------------------------------------------
// WebUSB (CDC-ACM): alternativa para Chrome Android sem Web Serial.
// ---------------------------------------------------------------------------
export class WebUsbCdcTransport {
  static isSupported() {
    return "usb" in navigator;
  }

  constructor(device = null) {
    this.device = device;
    this.label = "USB (WebUSB)";
    this.onLine = () => {};
    this.onClose = () => {};
    this.closing = false;
  }

  async open() {
    if (!this.device) {
      this.device = await navigator.usb.requestDevice({
        filters: USB_FILTERS.map((f) => ({ vendorId: f.usbVendorId })),
      });
    }
    const device = this.device;
    await device.open();
    if (device.configuration === null) await device.selectConfiguration(1);

    // Interface de dados CDC (classe 0x0A) com endpoints bulk IN/OUT.
    let dataInterface = null;
    let controlInterface = null;
    for (const iface of device.configuration.interfaces) {
      const alt = iface.alternates[0];
      if (alt.interfaceClass === 0x0a && !dataInterface) dataInterface = iface;
      if (alt.interfaceClass === 0x02 && !controlInterface) controlInterface = iface;
    }
    if (!dataInterface) throw new Error("Dispositivo USB sem interface serial (CDC).");

    if (controlInterface) await device.claimInterface(controlInterface.interfaceNumber);
    await device.claimInterface(dataInterface.interfaceNumber);
    const endpoints = dataInterface.alternates[0].endpoints;
    this.inEndpoint = endpoints.find((e) => e.direction === "in" && e.type === "bulk");
    this.outEndpoint = endpoints.find((e) => e.direction === "out" && e.type === "bulk");
    if (!this.inEndpoint || !this.outEndpoint) throw new Error("Endpoints seriais não encontrados.");

    if (controlInterface) {
      const index = controlInterface.interfaceNumber;
      // SET_LINE_CODING: 115200 8N1.
      const coding = new DataView(new ArrayBuffer(7));
      coding.setUint32(0, BAUD_RATE, true);
      coding.setUint8(4, 0);
      coding.setUint8(5, 0);
      coding.setUint8(6, 8);
      await device.controlTransferOut(
        { requestType: "class", recipient: "interface", request: 0x20, value: 0, index },
        coding.buffer,
      ).catch(() => {});
      // SET_CONTROL_LINE_STATE: DTR=0, RTS=0 (sem reset).
      await device.controlTransferOut(
        { requestType: "class", recipient: "interface", request: 0x22, value: 0, index },
      ).catch(() => {});
    }
    this.closing = false;
    this._disconnectHandler = (event) => {
      if (event.device === this.device && !this.closing) {
        this.closing = true;
        this.onClose("Cabo desconectado.");
      }
    };
    navigator.usb.addEventListener("disconnect", this._disconnectHandler);
    this._readLoop();
  }

  async _readLoop() {
    const splitter = new LineSplitter((line) => this.onLine(line));
    const decoder = new TextDecoder();
    const size = this.inEndpoint.packetSize || 64;
    try {
      while (!this.closing) {
        const result = await this.device.transferIn(this.inEndpoint.endpointNumber, size);
        if (result.data && result.data.byteLength) {
          splitter.push(decoder.decode(result.data, { stream: true }));
        }
      }
    } catch (error) {
      if (!this.closing) {
        this.closing = true;
        this.onClose("Conexão perdida: " + error.message);
      }
    }
  }

  async write(text) {
    const data = new TextEncoder().encode(text.replace(/[\r\n]+$/, "") + "\n");
    await this.device.transferOut(this.outEndpoint.endpointNumber, data);
  }

  async close() {
    const wasOpen = !this.closing;
    this.closing = true;
    navigator.usb.removeEventListener("disconnect", this._disconnectHandler);
    try {
      await this.device.close();
    } catch (_) {}
    if (wasOpen) this.onClose("Desconectado.");
  }
}

// ---------------------------------------------------------------------------
// App Android (Capacitor): USB OTG nativo via plugin UsbSerial (Java).
// ---------------------------------------------------------------------------
// O app não carrega @capacitor/core (não há bundler), então `registerPlugin`
// não existe: fala direto com a ponte nativa que o Android injeta.
let usbSerialPlugin = null;

function nativeUsbSerial() {
  const capacitor = window.Capacitor;
  if (!capacitor || typeof capacitor.isNativePlatform !== "function" || !capacitor.isNativePlatform()) return null;
  if (typeof capacitor.nativePromise !== "function" || typeof capacitor.addListener !== "function") return null;
  if (!usbSerialPlugin) {
    const call = (method) => (options = {}) => capacitor.nativePromise("UsbSerial", method, options);
    usbSerialPlugin = {
      list: call("list"),
      open: call("open"),
      write: call("write"),
      close: call("close"),
      addListener: async (eventName, callback) => capacitor.addListener("UsbSerial", eventName, callback),
    };
  }
  return usbSerialPlugin;
}

export class NativeSerialTransport {
  static isSupported() {
    return nativeUsbSerial() !== null;
  }

  // Avisa quando a órtese é plugada com o app aberto.
  static onAttached(callback) {
    const plugin = nativeUsbSerial();
    if (plugin) plugin.addListener("attached", callback);
  }

  static async hasAuthorizedDevice() {
    const plugin = nativeUsbSerial();
    if (!plugin) return false;
    const { devices } = await plugin.list();
    return devices.some((device) => device.hasPermission);
  }

  constructor() {
    this.plugin = nativeUsbSerial();
    this.label = "USB (app Android)";
    this.onLine = () => {};
    this.onClose = () => {};
    this.listeners = [];
    this.closed = false;
  }

  async open() {
    const splitter = new LineSplitter((line) => this.onLine(line));
    this.listeners.push(await this.plugin.addListener("data", (event) => splitter.push(event.data)));
    this.listeners.push(
      await this.plugin.addListener("detached", () => this._finish("Cabo desconectado.")),
    );
    try {
      await this.plugin.open({});
    } catch (error) {
      await this._removeListeners();
      // Mantém o mesmo nome de erro do Web Serial quando não há placa.
      const wrapped = new Error(error.message || String(error));
      if (error.code === "PERMISSION_DENIED") wrapped.name = "NotFoundError";
      throw wrapped;
    }
    this.closed = false;
  }

  async write(text) {
    await this.plugin.write({ data: text.replace(/[\r\n]+$/, "") + "\n" });
  }

  async close() {
    try {
      await this.plugin.close();
    } catch (_) {}
    await this._finish("Desconectado.");
  }

  async _removeListeners() {
    for (const listener of this.listeners) await listener.remove();
    this.listeners = [];
  }

  async _finish(reason) {
    if (this.closed) return;
    this.closed = true;
    await this._removeListeners();
    this.onClose(reason);
  }
}

// ---------------------------------------------------------------------------
// Simulador: imita o protocolo do firmware para demonstração e testes.
// Na "gravação", simula o profissional movendo o pé com um ciclo suave.
// ---------------------------------------------------------------------------
export class SimulatedTransport {
  static isSupported() {
    return true;
  }

  constructor() {
    this.label = "Demonstração";
    this.onLine = () => {};
    this.onClose = () => {};
    const stored = JSON.parse(localStorage.getItem("sim-state") || "null");
    this.state = stored || {
      samples: [],
      neutral: 2048,
      invert: 0,
      speed: 100,
      reps: 5,
    };
    this.position = this.state.neutral - 120;
    this.goal = this.position;
    this.torque = false;
    this.logging = false;
    this.playing = false;
    this.toStart = false;
    this.rep = 0;
    this.repsActive = this.state.reps;
  }

  _persist() {
    localStorage.setItem("sim-state", JSON.stringify(this.state));
  }

  _emit(line) {
    setTimeout(() => this.onLine(line), 0);
  }

  _info() {
    const s = this.state.samples;
    const ticks = s.map((p) => p[1]);
    this._emit(
      `@I,sim,${s.length},${s.length ? s[s.length - 1][0] : 0},${s.length ? Math.min(...ticks) : 0},` +
        `${s.length ? Math.max(...ticks) : 0},${s.length ? 1 : 0},${this.state.neutral},` +
        `${this.state.invert},${this.state.speed},${this.state.reps}`,
    );
  }

  async open() {
    this.timer = setInterval(() => this._tick(), 50);
    this.telemetryTimer = setInterval(() => this._telemetry(), 250);
    this._emit("Ortese STS3250 + FE-URT-2 + ESP32 (simulador)");
    this._info();
  }

  async close() {
    clearInterval(this.timer);
    clearInterval(this.telemetryTimer);
    this.onClose("Demonstração encerrada.");
  }

  _telemetry() {
    const elapsed = this.playing && !this.toStart ? Math.round(this.playClock) : 0;
    const p = Math.round(this.position);
    const g = Math.round(this.goal);
    this._emit(
      `@T,${p},${p},${g},${g},0,0,0,${this.playing ? 18.5 : 0.0},7.4,31,0,` +
        `${this.playing ? 1 : 0},${this.torque ? 1 : 0},${this.logging ? 1 : 0},` +
        `${this.playing ? 1 : 0},${this.state.samples.length},0,${elapsed},${this.rep},` +
        `${this.repsActive},${this.state.speed},${this.toStart ? 1 : 0}`,
    );
  }

  _tick() {
    const now = performance.now();
    const dt = now - (this.lastTick || now);
    this.lastTick = now;
    if (this.logging) {
      // Movimento "manual" simulado: dorsiflexão e plantiflexão alternadas.
      const t = (now - this.logStart) / 1000;
      this.position = this.state.neutral - 60 + 170 * Math.sin(t * 0.9);
      if (now - this.lastSample >= 100) {
        this.lastSample = now;
        const ms = Math.round(now - this.logStart);
        const ticks = Math.round(this.position);
        this.state.samples.push([ms, ticks]);
        this._emit(`@D,REC,${ms},${ticks},${ticks}`);
        if (this.state.samples.length >= 600) this._finishRecording();
      }
    } else if (this.playing) {
      const s = this.state.samples;
      if (this.toStart) {
        this.goal = s[0][1];
        this.position += Math.sign(this.goal - this.position) * Math.min(Math.abs(this.goal - this.position), dt * 0.8);
        if (Math.abs(this.goal - this.position) < 3) {
          this.toStart = false;
          this.playClock = 0;
          this._emit(`@D,PLAY_ALIGNED,actual=${Math.round(this.position)}`);
        }
        return;
      }
      this.playClock += (dt * this.state.speed) / 100;
      let i = s.findIndex((p) => p[0] >= this.playClock);
      if (i < 0) i = s.length - 1;
      this.goal = s[i][1];
      this.position += (this.goal - this.position) * Math.min(1, dt / 120);
      if (i !== this.lastIndex) {
        this.lastIndex = i;
        this._emit(
          `@D,PLAY,${Math.round(this.playClock)},index=${i},target=${this.goal},actual=${Math.round(this.position)},speed=100`,
        );
      }
      if (this.playClock > s[s.length - 1][0] + 150) {
        this._emit(`@E,REP_DONE,${this.rep}`);
        if (this.repsActive === 0 || this.rep < this.repsActive) {
          this.rep += 1;
          this.toStart = true;
          this.lastIndex = -1;
        } else {
          this.playing = false;
          this._emit(`@E,PLAY_DONE,${this.rep}`);
          this.rep = 0;
        }
      }
    }
  }

  _finishRecording() {
    this.logging = false;
    this._emit(`@E,REC_STOP,${this.state.samples.length}`);
    if (this.state.samples.length >= 2) {
      this._persist();
      this._emit(`@E,SAVED,${this.state.samples.length}`);
    }
    this._info();
  }

  async write(text) {
    const cmd = text.trim();
    if (this.uploading) {
      if (cmd.toLowerCase() === "fim") {
        this.uploading = false;
        this._emit(`@E,UPLOAD_DONE,${this.state.samples.length}`);
        this._persist();
        this._info();
      } else {
        const [ms, ticks] = cmd.split(",").map(Number);
        if (Number.isFinite(ms) && Number.isFinite(ticks)) this.state.samples.push([ms, ticks]);
      }
      return;
    }
    const [word, arg] = cmd.split(/\s+/);
    const lower = word.toLowerCase();
    this._emit("> " + cmd);
    if (lower === "u") {
      this.state.samples = [];
      this.uploading = true;
      return;
    }
    switch (lower) {
      case "l":
        this.state.samples = [];
        this.torque = false;
        this.logging = true;
        this.logStart = performance.now();
        this.lastSample = 0;
        this._emit("@E,REC_START,0");
        break;
      case "x":
        if (this.logging) this._finishRecording();
        if (this.playing) {
          this.playing = false;
          this.rep = 0;
          this._emit("@E,PLAY_STOP,0");
        }
        break;
      case "e":
        if (this.logging) this._finishRecording();
        this.playing = false;
        this.rep = 0;
        this.torque = false;
        this._emit("@E,ESTOP,1");
        break;
      case "o":
        this.torque = false;
        break;
      case "r":
        if (this.state.samples.length < 2 || this.playing) break;
        this.repsActive = arg === "loop" ? 0 : arg ? parseInt(arg, 10) : this.state.reps;
        this.rep = 1;
        this.playing = true;
        this.toStart = true;
        this.torque = true;
        this.lastIndex = -1;
        break;
      case "vel":
        this.state.speed = Math.max(10, Math.min(100, parseInt(arg, 10) || 100));
        this._persist();
        this._info();
        break;
      case "rep":
        this.state.reps = Math.max(0, Math.min(999, parseInt(arg, 10) || 0));
        this.repsActive = this.state.reps;
        this._persist();
        this._info();
        break;
      case "zero":
        this.state.neutral = Math.round(this.position);
        this._persist();
        this._info();
        break;
      case "inv":
        this.state.invert = arg === "1" ? 1 : 0;
        this._persist();
        this._info();
        break;
      case "info":
        this._info();
        break;
      case "c":
        this.state.samples = [];
        this._persist();
        this._emit("@E,CLEARED,0");
        this._info();
        break;
      case "d":
        this._emit("tempo_ms,ticks_brutos,ticks_continuos,angulo_continuo_graus");
        for (const [ms, ticks] of this.state.samples) {
          this._emit(`${ms},${ticks},${ticks},${((ticks * 360) / 4095).toFixed(3)}`);
        }
        this._emit(`# ${this.state.samples.length} amostras`);
        break;
      case "p":
        this._emit("STS3250 ID 1 respondeu (status 0x00). [simulado]");
        break;
      default:
        this._emit("(simulador) comando aceito: " + cmd);
    }
  }
}
