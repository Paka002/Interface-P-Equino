/**
 * @file app.js
 * @brief Tela do app: liga os botões, a órtese e o retorno visual.
 *
 * Organiza o uso em três passos para o profissional de saúde:
 * 1. **Ensinar**: o motor fica solto e o profissional move o pé do paciente;
 *    o app mostra o pé ao vivo e desenha o movimento.
 * 2. **Revisar**: amplitude, duração e gráfico do movimento salvo na órtese.
 * 3. **Executar**: repetições e velocidade, com progresso e botão de parada.
 *
 * A aba **Técnico** reúne calibração, telemetria do servo, console serial,
 * importação/exportação em CSV e as leituras salvas de cada sessão (readings.js).
 *
 * O estado da tela vem sempre da telemetria da órtese (deriveMode()); a
 * comunicação fica em OrthosisDevice e nos transportes de transport.js.
 */
import { OrthosisDevice, MAX_RECORDING_MS, TICKS_PER_TURN } from "./protocol.js";
import {
  NativeSerialTransport,
  WebSerialTransport,
  WebUsbCdcTransport,
  SimulatedTransport,
} from "./transport.js";
import { ReadingsLog, saveTextFile } from "./readings.js";

/** Órtese conectada (ou o simulador do modo demonstração). */
const device = new OrthosisDevice();
/** Leituras do motor de cada sessão de ensino e execução, salvas no aparelho. */
const readings = new ReadingsLog();
/**
 * @brief Atalho para `document.querySelector`.
 * @param selector Seletor CSS.
 * @return Primeiro elemento encontrado, ou `null`.
 */
const $ = (selector) => document.querySelector(selector);
/**
 * @brief Atalho para `document.querySelectorAll`, devolvendo uma lista.
 * @param selector Seletor CSS.
 * @return Lista (Array) com os elementos encontrados.
 */
const $$ = (selector) => Array.from(document.querySelectorAll(selector));

/**
 * @brief Estado da tela que não vem da órtese.
 *
 * - `mode`: modo atual (veja deriveMode());
 * - `liveRecording`, `livePlayback`: pontos `{t, angle}` desenhados ao vivo;
 * - `repetitions`, `speed`: ajustes escolhidos na tela;
 * - `settingsDirty`: ajustes ainda não enviados à órtese;
 * - `consoleShowTelemetry`: mostrar as linhas `@T` no console técnico.
 */
const ui = {
  mode: "offline", // offline | idle | teaching | positioning | running | nomotor | silent
  liveRecording: [], // {t, ticks, angle}
  awaitingTrajectory: false, // ensino concluído, movimento salvo ainda não recebido
  pendingTeachId: null, // sessão de ensino que espera o movimento para o histórico
  livePlayback: [], // {t, angle}
  playbackClock: 0,
  repetitions: 5,
  speed: 100,
  settingsDirty: false,
  consoleShowTelemetry: false,
};

// ---------------------------------------------------------------------------
// Utilidades de formatação
// ---------------------------------------------------------------------------
/**
 * @brief Formata um ângulo com sinal e vírgula decimal (ex.: `+12°`).
 * @param value Ângulo em graus.
 * @param digits Casas decimais.
 * @return Texto formatado.
 */
const fmtAngle = (value, digits = 0) => {
  const rounded = Number(value.toFixed(digits));
  const sign = rounded > 0 ? "+" : rounded < 0 ? "−" : "";
  return `${sign}${Math.abs(rounded).toFixed(digits).replace(".", ",")}°`;
};
/**
 * @brief Formata uma duração em segundos com uma casa (ex.: `3,4 s`).
 * @param ms Duração em ms.
 * @return Texto formatado.
 */
const fmtSeconds = (ms) => `${(ms / 1000).toFixed(1).replace(".", ",")} s`;
/**
 * @brief Formata uma duração como relógio (ex.: `1:05`).
 * @param ms Duração em ms.
 * @return Texto formatado.
 */
const fmtClock = (ms) => {
  const total = Math.max(0, Math.round(ms / 1000));
  return `${Math.floor(total / 60)}:${String(total % 60).padStart(2, "0")}`;
};
/**
 * @brief Formata uma duração por extenso (ex.: `2 min 10 s`).
 * @param ms Duração em ms.
 * @return Texto formatado.
 */
const fmtDuration = (ms) => {
  const total = Math.round(ms / 1000);
  if (total < 60) return `${total} s`;
  const minutes = Math.floor(total / 60);
  const seconds = total % 60;
  return seconds ? `${minutes} min ${seconds} s` : `${minutes} min`;
};
/**
 * @brief Nome clínico da posição do tornozelo.
 * @param angle Ângulo em graus (positivo = dorsiflexão).
 * @return `posição neutra`, `dorsiflexão` ou `plantiflexão`.
 */
const angleName = (angle) =>
  Math.abs(angle) < 1 ? "posição neutra" : angle > 0 ? "dorsiflexão" : "plantiflexão";

/**
 * @brief Mostra um aviso temporário no rodapé da tela.
 * @param message Texto do aviso.
 * @param tone Estilo: `info`, `success`, `warning` ou `error`.
 * @param timeout Tempo na tela, em ms.
 */
function toast(message, tone = "info", timeout = 3500) {
  const element = document.createElement("div");
  element.className = `toast toast-${tone}`;
  element.textContent = message;
  $("#toasts").appendChild(element);
  setTimeout(() => element.classList.add("leaving"), timeout);
  setTimeout(() => element.remove(), timeout + 400);
}

/**
 * @brief Pede confirmação ao usuário numa janela modal.
 * @param title Título da janela.
 * @param text Pergunta.
 * @param okLabel Texto do botão de confirmar.
 * @param tone Estilo do botão de confirmar (`primary`, `danger`...).
 * @return Promise com `true` se o usuário confirmou.
 */
function confirmDialog(title, text, okLabel = "Confirmar", tone = "primary") {
  const dialog = $("#confirmDialog");
  $("#confirmTitle").textContent = title;
  $("#confirmText").textContent = text;
  const ok = $("#confirmOk");
  ok.textContent = okLabel;
  ok.className = `btn btn-${tone}`;
  dialog.showModal();
  return new Promise((resolve) => {
    dialog.addEventListener("close", () => resolve(dialog.returnValue === "ok"), { once: true });
  });
}

// ---------------------------------------------------------------------------
// Conexão
// ---------------------------------------------------------------------------
/**
 * @brief Escolhe o melhor meio de conexão disponível.
 *
 * Ordem: app Android, Web Serial, WebUSB.
 * @return Transporte novo, ou `null` se o navegador não acessa USB.
 */
function pickTransport() {
  if (NativeSerialTransport.isSupported()) return new NativeSerialTransport();
  if (WebSerialTransport.isSupported()) return new WebSerialTransport();
  if (WebUsbCdcTransport.isSupported()) return new WebUsbCdcTransport();
  return null;
}

/**
 * @brief Conecta à órtese pelo transporte dado, avisando o usuário em caso de erro.
 * @param transport Transporte ainda fechado.
 */
async function connectWith(transport) {
  try {
    setConnecting(true);
    await device.connect(transport);
  } catch (error) {
    setConnecting(false);
    if (error && error.name === "NotFoundError") return; // usuário cancelou
    toast("Não foi possível conectar: " + (error.message || error), "error", 6000);
  }
}

/** Ação do botão Conectar: escolhe o transporte e conecta. */
async function connect() {
  const transport = pickTransport();
  if (!transport) {
    toast("Este navegador não acessa USB. Use o Google Chrome no Android ou no computador.", "error", 7000);
    return;
  }
  await connectWith(transport);
}

/**
 * @brief Mostra ou esconde o estado "Conectando…" no botão Conectar.
 * @param connecting `true` enquanto a conexão está em andamento.
 */
function setConnecting(connecting) {
  $("#connectBtn").disabled = connecting;
  $("#connectBtn .label").textContent = connecting ? "Conectando…" : "Conectar órtese";
}

/**
 * @brief Reconecta sozinho a uma placa já autorizada.
 *
 * Chamada ao abrir o app e quando o cabo é plugado. Sem autorização prévia,
 * não faz nada: o usuário toca em Conectar.
 */
async function autoConnect() {
  if (device.connected) return;
  try {
    if (NativeSerialTransport.isSupported()) {
      if (await NativeSerialTransport.hasAuthorizedDevice()) return connectWith(new NativeSerialTransport());
    } else if (WebSerialTransport.isSupported()) {
      const ports = await navigator.serial.getPorts();
      if (ports.length === 1) return connectWith(new WebSerialTransport(ports[0]));
    } else if (WebUsbCdcTransport.isSupported()) {
      const devices = await navigator.usb.getDevices();
      if (devices.length === 1) return connectWith(new WebUsbCdcTransport(devices[0]));
    }
  } catch (_) {
    /* sem permissão prévia: o usuário toca em Conectar */
  }
}

if (NativeSerialTransport.isSupported()) {
  NativeSerialTransport.onAttached(() => setTimeout(autoConnect, 600));
} else if (WebSerialTransport.isSupported()) {
  navigator.serial.addEventListener("connect", () => setTimeout(autoConnect, 600));
} else if (WebUsbCdcTransport.isSupported()) {
  navigator.usb.addEventListener("connect", () => setTimeout(autoConnect, 600));
}

device.addEventListener("connection", ({ detail }) => {
  setConnecting(false);
  if (detail.connected) {
    $("#techTransport").textContent = detail.label;
    toast("Órtese conectada", "success");
    ui.liveRecording = [];
    ui.livePlayback = [];
  } else {
    if (ui.mode !== "offline") toast(detail.reason || "Órtese desconectada", "warning");
    device.info = null;
    $("#techTransport").textContent = "—";
    $("#techFirmware").textContent = "—";
  }
  updateMode();
});

// ---------------------------------------------------------------------------
// Estado principal derivado da telemetria
// ---------------------------------------------------------------------------
/**
 * @brief Calcula o modo da tela a partir da conexão e da telemetria.
 * @return Um destes modos:
 *  - `offline`: sem conexão;
 *  - `idle`: pronto para ensinar ou executar;
 *  - `teaching`: gravando (motor solto);
 *  - `positioning`: indo ao início do movimento;
 *  - `running`: reproduzindo o movimento;
 *  - `nomotor`: placa conectada, servo sem resposta;
 *  - `silent`: placa sem enviar telemetria há mais de 3 s.
 */
function deriveMode() {
  if (!device.connected) return "offline";
  const t = device.telemetry;
  if (!t) return "idle";
  if (performance.now() - device.lastTelemetryAt > 3000) return "silent";
  if (t.logging) return "teaching";
  if (t.playing) return t.movingToStart ? "positioning" : "running";
  if (!t.servoOk) return "nomotor";
  return "idle";
}

/** Título, texto e cor da faixa de status para cada modo de deriveMode(). */
const STATUS = {
  offline: ["Órtese desconectada", "Conecte o cabo USB‑C para começar.", "neutral"],
  idle: ["Pronto", "Ensine um movimento ou execute o movimento salvo.", "ok"],
  teaching: ["Ensinando", "Motor solto: mova o pé do paciente devagar pela amplitude desejada.", "teach"],
  positioning: ["Posicionando", "Levando o pé até o início do movimento…", "run"],
  running: ["Executando", "A órtese está repetindo o movimento ensinado.", "run"],
  nomotor: ["Motor sem resposta", "Verifique a fonte de alimentação e o cabo do motor.", "error"],
  silent: ["Placa sem resposta", "A órtese parou de enviar dados. Verifique o cabo.", "error"],
};

/** Atualiza o modo e tudo que depende dele: faixa de status, passos, botões e gráfico. */
function updateMode() {
  const previous = ui.mode;
  ui.mode = deriveMode();
  document.body.dataset.mode = ui.mode;

  const [title, text, tone] = STATUS[ui.mode];
  const banner = $("#statusBanner");
  banner.dataset.tone = tone;
  $("#statusTitle").textContent = title;
  $("#statusText").textContent = text;

  const connected = ui.mode !== "offline";
  $("#connectCard").hidden = connected;
  $("#sessionView").hidden = !connected;
  $("#connPill").dataset.state = connected ? (tone === "error" ? "warn" : "on") : "off";
  $("#connPillText").textContent = connected ? "Conectada" : "Desconectada";
  $("#stopBtn").hidden = !connected;

  const busy = ["teaching", "positioning", "running"].includes(ui.mode);
  const hasTrajectory = device.trajectory.length >= 2;
  const ready = ui.mode === "idle";

  // Passo 1 — ensinar
  $("#teachIdle").hidden = ui.mode === "teaching";
  $("#teachActive").hidden = ui.mode !== "teaching";
  $("#teachStartBtn").disabled = !ready;
  $("#teachStartBtn .label").textContent = hasTrajectory ? "Ensinar novo movimento" : "Começar a ensinar";

  // Passo 3 — executar
  $("#runIdle").hidden = ui.mode === "running" || ui.mode === "positioning";
  $("#runActive").hidden = !(ui.mode === "running" || ui.mode === "positioning");
  $("#runStartBtn").disabled = !ready || !hasTrajectory;
  $("#runHint").textContent = hasTrajectory
    ? "Confira se o pé está bem apoiado e confortável antes de iniciar."
    : "Ensine um movimento primeiro (passo 1).";
  $$("#runCard .setting input, #runCard .setting button").forEach((el) => (el.disabled = busy));

  // Indicador dos passos
  const stepState = {
    teach: ui.mode === "teaching" ? "current" : hasTrajectory ? "done" : "current",
    review: hasTrajectory && ui.mode !== "teaching" ? "done" : "todo",
    run: ui.mode === "running" || ui.mode === "positioning" ? "current" : hasTrajectory ? "next" : "todo",
  };
  for (const [key, state] of Object.entries(stepState)) $(`#step-${key}`).dataset.state = state;

  if (previous !== ui.mode) {
    trackReadings(previous, ui.mode);
    if (ui.mode === "teaching") ui.liveRecording = [];
    if (ui.mode === "positioning" && previous !== "running") ui.livePlayback = [];
    renderReview();
  }
}

// ---------------------------------------------------------------------------
// Telemetria → visual
// ---------------------------------------------------------------------------
device.addEventListener("telemetry", ({ detail: t }) => {
  updateMode();
  const angle = device.angleOf(t.positionTicks);
  if (t.servoOk) {
    $("#angleValue").textContent = fmtAngle(angle);
    $("#angleLabel").textContent = angleName(angle);
    setFoot("#footActual", angle);
  } else {
    $("#angleValue").textContent = "—";
    $("#angleLabel").textContent = "sem leitura do motor";
  }
  const showTarget = t.playing && t.servoOk;
  $("#footTarget").style.opacity = showTarget ? 1 : 0;
  if (showTarget) setFoot("#footTarget", device.angleOf(t.goalTicks));

  if (ui.mode === "teaching") {
    const elapsed = ui.liveRecording.length ? ui.liveRecording[ui.liveRecording.length - 1].t : 0;
    $("#teachTimer").textContent = fmtClock(elapsed);
    $("#teachProgress").style.width = `${Math.min(100, (elapsed / MAX_RECORDING_MS) * 100)}%`;
    $("#teachRemaining").textContent = `máx. ${fmtClock(MAX_RECORDING_MS - elapsed)} restantes`;
  }
  if (ui.mode === "running" || ui.mode === "positioning") renderRunProgress(t);
  if (readings.active && t.servoOk) {
    readings.add({
      angle,
      goal: t.playing ? device.angleOf(t.goalTicks) : null,
      load: t.loadPercent,
      voltage: t.voltage,
      temp: t.temp,
      repetition: t.repetition,
    });
  }

  // Avisos de segurança do motor
  const warnings = [];
  if (t.servoOk && t.temp >= 60) warnings.push(`Motor quente (${t.temp} °C)`);
  if (t.servoOk && t.voltage > 0 && t.voltage < 6) warnings.push(`Alimentação baixa (${t.voltage} V)`);
  if (t.servoOk && t.loadPercent >= 80) warnings.push("Esforço do motor alto");
  $("#safetyWarnings").textContent = warnings.join(" · ");
  $("#safetyWarnings").hidden = warnings.length === 0;

  renderTechTelemetry(t);
});

setInterval(() => device.connected && updateMode(), 1000);

device.addEventListener("info", ({ detail: info }) => {
  $("#techFirmware").textContent = info.version;
  $("#techNeutral").textContent = `${info.neutralTicks} ticks`;
  $("#invertToggle").checked = Boolean(info.invert);
  if (!ui.settingsDirty) {
    ui.speed = info.speedPercent || 100;
    ui.repetitions = info.repetitions;
    renderSettings();
  }
  renderReview();
});

/**
 * @brief Guarda o movimento no histórico da sessão de ensino que acabou de terminar.
 * @param points Pontos `[{t, ticks, angle}]`.
 * @param approximate `true` se veio do desenho ao vivo, e não da órtese.
 */
function saveTeachHistory(points, approximate) {
  const id = ui.pendingTeachId;
  ui.pendingTeachId = null;
  if (id === null || points.length < 2) return;
  if (readings.attachTrajectory(id, points, approximate)) renderReadings();
}

device.addEventListener("trajectory", () => {
  ui.awaitingTrajectory = false;
  if (ui.pendingTeachId !== null) {
    saveTeachHistory(trajectoryAngles().map((p, i) => ({ ...p, ticks: device.trajectory[i].ticks })), false);
  }
  renderReview();
  updateMode();
});

device.addEventListener("dump-failed", () => {
  // O gráfico continua com o desenho ao vivo, e é ele que vai para o histórico.
  if (ui.pendingTeachId !== null) saveTeachHistory(ui.liveRecording, true);
  renderReview();
  toast("Não foi possível ler o movimento salvo na órtese. Verifique o cabo e reconecte.", "error", 7000);
});

device.addEventListener("rec-sample", ({ detail }) => {
  const points = ui.liveRecording;
  const first = points[0];
  // Fora de ordem = linha corrompida (ou resto de uma gravação anterior).
  if (points.length && detail.t <= points[points.length - 1].t) return;
  // Ângulo contínuo a partir do primeiro ponto, como no movimento salvo:
  // angleOf() sozinho daria um salto de 360° ao cruzar ±180° do neutro.
  const angle = first ? device.anglesOf([first.ticks, detail.ticks])[1] : device.angleOf(detail.ticks);
  points.push({ t: detail.t, ticks: detail.ticks, angle });
  scheduleChart();
});

device.addEventListener("play-aligned", () => {
  ui.livePlayback = [];
  scheduleChart();
});

device.addEventListener("play-sample", ({ detail }) => {
  ui.playbackClock = detail.t;
  if (Number.isFinite(detail.actual)) ui.livePlayback.push({ t: detail.t, angle: device.angleOf(detail.actual) });
  scheduleChart();
});

device.addEventListener("event", ({ detail }) => {
  readings.event(detail.name, detail.value);
  switch (detail.name) {
    case "REC_START":
      ui.liveRecording = [];
      toast("Motor solto. Mova o pé do paciente.", "info");
      break;
    case "REC_STOP":
      if (detail.value < 2) toast("Movimento curto demais; nada foi salvo.", "warning");
      // Mantém o desenho ao vivo na tela até o movimento salvo chegar pelo `d`.
      ui.awaitingTrajectory = detail.value >= 2;
      // O REC_STOP chega antes da telemetria encerrar a sessão de ensino.
      ui.pendingTeachId =
        detail.value >= 2 && readings.active && readings.active.kind === "teach" ? readings.active.id : null;
      device.requestTrajectory();
      break;
    case "SAVED":
      toast("Movimento salvo na órtese ✓", "success");
      break;
    case "SAVE_ERROR":
      toast("Falha ao salvar na memória da órtese.", "error", 6000);
      break;
    case "UPLOAD_DONE":
      toast(`${detail.value} pontos importados`, "success");
      device.requestTrajectory();
      break;
    case "CLEARED":
      ui.awaitingTrajectory = false;
      device.trajectory = [];
      renderReview();
      updateMode();
      break;
    case "PLAY_DONE":
      toast(`Sessão concluída: ${detail.value} repetiç${detail.value === 1 ? "ão" : "ões"} ✓`, "success", 6000);
      if (navigator.vibrate) navigator.vibrate([120, 80, 120]);
      break;
    case "PLAY_STOP":
      toast("Execução interrompida. O motor mantém a posição.", "info");
      break;
    case "PLAY_ERROR":
    case "REC_ERROR":
      toast(detail.message || "Erro de comunicação com o motor.", "error", 7000);
      break;
    case "ESTOP":
      toast("PARADA DE EMERGÊNCIA — motor solto", "error", 6000);
      if (navigator.vibrate) navigator.vibrate(300);
      break;
  }
});

// ---------------------------------------------------------------------------
// Pé / tornozelo (SVG)
// ---------------------------------------------------------------------------
/** Centro do tornozelo no desenho SVG do pé (coordenadas do SVG). */
const PIVOT = { x: 110, y: 132 };
/** Ângulo máximo, em graus, desenhado no SVG (o valor real aparece no texto). */
const VISUAL_LIMIT = 60;

/**
 * @brief Gira o desenho do pé até o ângulo dado.
 * @param selector Seletor do grupo SVG do pé (atual ou alvo).
 * @param angle Ângulo em graus (positivo = dorsiflexão, ponta do pé para cima).
 */
function setFoot(selector, angle) {
  const clamped = Math.max(-VISUAL_LIMIT, Math.min(VISUAL_LIMIT, angle));
  // Dorsiflexão (+) levanta a ponta do pé: rotação anti-horária na tela.
  $(selector).setAttribute("transform", `rotate(${-clamped} ${PIVOT.x} ${PIVOT.y})`);
}

/**
 * @brief Caminho SVG de um arco em torno do tornozelo.
 * @param fromAngle Ângulo inicial, em graus.
 * @param toAngle Ângulo final, em graus.
 * @param radius Raio do arco, em unidades do SVG.
 * @return Atributo `d` do caminho.
 */
function arcPath(fromAngle, toAngle, radius) {
  const point = (a) => {
    const rad = (-a * Math.PI) / 180;
    return [PIVOT.x + radius * Math.cos(rad), PIVOT.y + radius * Math.sin(rad)];
  };
  const [x1, y1] = point(fromAngle);
  const [x2, y2] = point(toAngle);
  const large = Math.abs(toAngle - fromAngle) > 180 ? 1 : 0;
  return `M ${x1.toFixed(1)} ${y1.toFixed(1)} A ${radius} ${radius} 0 ${large} 0 ${x2.toFixed(1)} ${y2.toFixed(1)}`;
}

/**
 * @brief Desenha a faixa de amplitude do movimento ensinado em volta do pé.
 * @param minAngle Menor ângulo, em graus; `null` apaga a faixa.
 * @param maxAngle Maior ângulo, em graus.
 */
function renderRangeArc(minAngle, maxAngle) {
  const arc = $("#rangeArc");
  if (minAngle === null) {
    arc.setAttribute("d", "");
    $("#rangeLabelMin").textContent = "";
    $("#rangeLabelMax").textContent = "";
    return;
  }
  const lo = Math.max(-VISUAL_LIMIT, minAngle);
  const hi = Math.min(VISUAL_LIMIT, Math.max(maxAngle, lo + 0.5));
  arc.setAttribute("d", arcPath(lo, hi, 178));
  const place = (selector, angle, text) => {
    const rad = (-angle * Math.PI) / 180;
    const label = $(selector);
    label.setAttribute("x", PIVOT.x + 196 * Math.cos(rad));
    label.setAttribute("y", PIVOT.y + 196 * Math.sin(rad) + 4);
    label.textContent = text;
  };
  place("#rangeLabelMax", hi, fmtAngle(maxAngle));
  place("#rangeLabelMin", lo, fmtAngle(minAngle));
}

// ---------------------------------------------------------------------------
// Passo 2 — revisão do movimento + gráfico
// ---------------------------------------------------------------------------
/**
 * @brief Trajetória salva convertida em ângulos.
 * @return Lista `[{t, angle}]`, com tempo em ms e ângulo em graus.
 */
function trajectoryAngles() {
  const angles = device.anglesOf(device.trajectory.map((s) => s.ticks));
  return device.trajectory.map((s, i) => ({ t: s.t, angle: angles[i] }));
}

/**
 * @return `true` entre o fim do ensino e a chegada do movimento salvo, quando o
 *         gráfico mostra o que foi desenhado ao vivo.
 */
function showingPendingRecording() {
  return ui.mode !== "teaching" && ui.awaitingTrajectory && ui.liveRecording.length >= 2;
}

/** Atualiza o passo Revisar: números do movimento, faixa de amplitude e gráfico. */
function renderReview() {
  const points = trajectoryAngles();
  const has = points.length >= 2;
  $("#reviewEmpty").hidden = has || ui.mode === "teaching";
  $("#reviewStats").hidden = !has || ui.mode === "teaching";
  $("#chartWrap").hidden = !has && ui.mode !== "teaching" && !showingPendingRecording();
  if (has) {
    const angles = points.map((p) => p.angle);
    const min = Math.min(...angles);
    const max = Math.max(...angles);
    $("#statMax").textContent = fmtAngle(max);
    $("#statMin").textContent = fmtAngle(min);
    $("#statRange").textContent = fmtAngle(max - min).replace("+", "");
    $("#statDuration").textContent = fmtSeconds(device.trajectoryDurationMs);
    const stored = device.info ? device.info.stored : 0;
    $("#statStored").textContent = stored ? "Salvo na órtese" : "Não salvo";
    $("#statStored").dataset.ok = stored ? "1" : "0";
    renderRangeArc(min, max);
  } else {
    renderRangeArc(null, null);
  }
  renderEstimate();
  scheduleChart();
}

/** Há um redesenho do gráfico agendado para o próximo quadro. */
let chartPending = false;
/** Agenda um redesenho do gráfico (no máximo um por quadro de animação). */
function scheduleChart() {
  if (chartPending) return;
  chartPending = true;
  requestAnimationFrame(() => {
    chartPending = false;
    drawChart();
  });
}

/**
 * @brief Desenha o gráfico ângulo × tempo no canvas.
 *
 * Mostra o movimento salvo e, por cima, os pontos ao vivo da gravação ou da
 * reprodução em andamento.
 */
function drawChart() {
  const canvas = $("#chart");
  if (canvas.offsetParent === null) return;
  const ratio = window.devicePixelRatio || 1;
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  canvas.width = width * ratio;
  canvas.height = height * ratio;
  const ctx = canvas.getContext("2d");
  ctx.scale(ratio, ratio);
  ctx.clearRect(0, 0, width, height);

  const styles = getComputedStyle(document.body);
  const color = (name) => styles.getPropertyValue(name).trim();
  const teaching = ui.mode === "teaching";
  const learned = teaching ? [] : showingPendingRecording() ? ui.liveRecording : trajectoryAngles();
  const live = teaching ? ui.liveRecording : ui.livePlayback;
  const all = learned.concat(live);
  if (!all.length) {
    ctx.fillStyle = color("--muted");
    ctx.font = "14px system-ui, sans-serif";
    ctx.textAlign = "center";
    ctx.fillText(teaching ? "Mova o pé para começar a desenhar…" : "", width / 2, height / 2);
    return;
  }

  const pad = { left: 44, right: 12, top: 12, bottom: 26 };
  const maxT = Math.max(teaching ? 10000 : 1000, ...all.map((p) => p.t));
  let lo = Math.min(0, ...all.map((p) => p.angle));
  let hi = Math.max(0, ...all.map((p) => p.angle));
  const margin = Math.max(3, (hi - lo) * 0.12);
  lo -= margin;
  hi += margin;
  const x = (t) => pad.left + (t / maxT) * (width - pad.left - pad.right);
  const y = (a) => pad.top + ((hi - a) / (hi - lo)) * (height - pad.top - pad.bottom);

  // Grade em graus
  ctx.font = "12px system-ui, sans-serif";
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  const step = niceStep(hi - lo);
  for (let a = Math.ceil(lo / step) * step; a <= hi; a += step) {
    ctx.strokeStyle = a === 0 ? color("--line-strong") : color("--line");
    ctx.setLineDash(a === 0 ? [5, 4] : []);
    ctx.beginPath();
    ctx.moveTo(pad.left, y(a));
    ctx.lineTo(width - pad.right, y(a));
    ctx.stroke();
    ctx.fillStyle = color("--muted");
    ctx.fillText(fmtAngle(a), pad.left - 6, y(a));
  }
  ctx.setLineDash([]);
  ctx.textAlign = "center";
  ctx.textBaseline = "alphabetic";
  const tStep = niceStep(maxT / 1000) * 1000;
  for (let t = 0; t <= maxT; t += tStep) {
    ctx.fillText(`${Math.round(t / 1000)} s`, x(t), height - 6);
  }

  const line = (points, stroke, widthPx) => {
    if (points.length < 2) return;
    ctx.strokeStyle = stroke;
    ctx.lineWidth = widthPx;
    ctx.lineJoin = "round";
    ctx.lineCap = "round";
    ctx.beginPath();
    points.forEach((p, i) => (i ? ctx.lineTo(x(p.t), y(p.angle)) : ctx.moveTo(x(p.t), y(p.angle))));
    ctx.stroke();
  };

  if (learned.length) line(learned, color("--learned"), live.length ? 7 : 4);
  if (live.length) {
    line(live, teaching ? color("--teach") : color("--primary"), 3);
    const last = live[live.length - 1];
    ctx.fillStyle = teaching ? color("--teach") : color("--primary");
    ctx.beginPath();
    ctx.arc(x(last.t), y(last.angle), 5, 0, Math.PI * 2);
    ctx.fill();
  }
}

/**
 * @brief Passo "redondo" (1, 2 ou 5 × 10ⁿ) para as marcas de um eixo.
 * @param span Extensão do eixo.
 * @return Distância entre marcas, para cerca de 5 divisões.
 */
function niceStep(span) {
  const raw = span / 5;
  const magnitude = Math.pow(10, Math.floor(Math.log10(Math.max(raw, 1e-6))));
  for (const factor of [1, 2, 5, 10]) if (raw <= factor * magnitude) return factor * magnitude;
  return 10 * magnitude;
}

window.addEventListener("resize", scheduleChart);

// ---------------------------------------------------------------------------
// Passo 3 — execução
// ---------------------------------------------------------------------------
/** Atalhos de repetições na tela; 0 significa contínuo até parar. */
const REPETITION_PRESETS = [1, 5, 10, 20, 0];

/** Mostra os ajustes de repetições e velocidade escolhidos. */
function renderSettings() {
  $("#repValue").textContent = ui.repetitions === 0 ? "∞" : String(ui.repetitions);
  $("#repCaption").textContent = ui.repetitions === 0 ? "contínuo até parar" : ui.repetitions === 1 ? "repetição" : "repetições";
  $$("#repPresets button").forEach((button) =>
    button.classList.toggle("active", Number(button.dataset.value) === ui.repetitions),
  );
  $("#speedSlider").value = ui.speed;
  $("#speedValue").textContent = `${ui.speed}%`;
  $("#speedCaption").textContent =
    ui.speed >= 100 ? "igual ao ensinado" : ui.speed >= 70 ? "um pouco mais lenta" : ui.speed >= 40 ? "mais lenta" : "muito lenta";
  $$("#speedPresets button").forEach((button) =>
    button.classList.toggle("active", Number(button.dataset.value) === ui.speed),
  );
  renderEstimate();
}

/** Mostra o tempo estimado da sessão (ou de cada ciclo, no modo contínuo). */
function renderEstimate() {
  const duration = device.trajectoryDurationMs;
  if (!duration) {
    $("#runEstimate").textContent = "";
    return;
  }
  const cycle = (duration * 100) / ui.speed;
  $("#runEstimate").textContent =
    ui.repetitions === 0
      ? `Cada ciclo leva ~${fmtSeconds(cycle)}`
      : `Tempo estimado: ${fmtDuration(cycle * ui.repetitions)}`;
}

/** Temporizador que agrupa mudanças rápidas de ajustes antes de enviar. */
let settingsTimer = null;
/**
 * @brief Altera repetições e/ou velocidade e envia à órtese.
 *
 * O envio (`vel` e `rep`) espera 400 ms sem novas mudanças, para não mandar
 * um comando a cada passo do controle deslizante.
 * @param patch Objeto com `repetitions` e/ou `speed`.
 */
function changeSettings(patch) {
  Object.assign(ui, patch);
  ui.settingsDirty = true;
  renderSettings();
  clearTimeout(settingsTimer);
  settingsTimer = setTimeout(async () => {
    await device.send(`vel ${ui.speed}`);
    await device.send(`rep ${ui.repetitions}`);
    ui.settingsDirty = false;
  }, 400);
}

/**
 * @brief Atualiza o progresso da execução: repetição atual, barras e tempo restante.
 * @param t Telemetria mais recente.
 */
function renderRunProgress(t) {
  const total = t.repetitions;
  const current = Math.max(1, t.repetition);
  $("#runRep").textContent = String(current);
  $("#runRepTotal").textContent = total === 0 ? "∞" : `de ${total}`;
  const duration = device.trajectoryDurationMs || 1;
  const cycleFraction = ui.mode === "positioning" ? 0 : Math.min(1, t.elapsedMs / duration);
  $("#runCycleBar").style.width = `${cycleFraction * 100}%`;
  const ring = $("#runRing");
  const overall = total === 0 ? cycleFraction : (current - 1 + cycleFraction) / total;
  ring.style.setProperty("--progress", overall);
  $("#runPhase").textContent = ui.mode === "positioning" ? "Indo ao ponto inicial" : "Em movimento";
  if (total === 0) {
    $("#runRemaining").textContent = "Modo contínuo — toque em Parar para encerrar";
  } else {
    const remaining = ((total - current + 1 - cycleFraction) * duration * 100) / (t.speedPercent || 100);
    $("#runRemaining").textContent = `Restam ~${fmtDuration(remaining)}`;
  }
}

// ---------------------------------------------------------------------------
// Aba técnica
// ---------------------------------------------------------------------------
/**
 * @brief Preenche a tabela de telemetria da aba Técnico.
 * @param t Telemetria mais recente.
 */
function renderTechTelemetry(t) {
  const degrees = (ticks) => ((ticks * 360) / TICKS_PER_TURN).toFixed(1);
  const values = {
    position: `${t.positionTicks} ticks (${degrees(t.positionTicks)}°)`,
    goal: `${t.goalTicks} ticks (${degrees(t.goalTicks)}°)`,
    error: `${t.goalTicks - t.positionTicks} ticks`,
    speed: `${t.speedTicks} (bruto ${t.speedRaw})`,
    load: `${t.loadPercent}%`,
    voltage: `${t.voltage} V`,
    temp: `${t.temp} °C`,
    status: t.servoOk ? (t.status === 0 ? "OK (0)" : `Código ${t.status}`) : "Sem resposta",
    torque: t.torque ? "Ligado" : "Desligado",
    samples: `${t.sampleCount} pts`,
  };
  for (const [key, value] of Object.entries(values)) {
    const element = document.querySelector(`[data-tel="${key}"]`);
    if (element) element.textContent = value;
  }
}

/** Últimas 400 linhas do console técnico (`{text, kind}`). */
const consoleLines = [];
/**
 * @brief Acrescenta uma linha ao console técnico.
 * @param text Texto da linha.
 * @param kind Tipo da linha (`rx`, `tx`, `event`, `debug`, `telemetry`, `error`...).
 */
function appendConsole(text, kind) {
  if (kind === "telemetry" && !ui.consoleShowTelemetry) return;
  const stamp = new Date().toLocaleTimeString("pt-BR");
  consoleLines.push({ text: `[${stamp}] ${text}`, kind });
  if (consoleLines.length > 400) consoleLines.shift();
  scheduleConsole();
}
/** Há um redesenho do console agendado para o próximo quadro. */
let consolePending = false;
/** Agenda o redesenho do console, só quando a aba Técnico está aberta. */
function scheduleConsole() {
  if (consolePending || $("#tab-tech").hidden) return;
  consolePending = true;
  requestAnimationFrame(() => {
    consolePending = false;
    const element = $("#console");
    const atBottom = element.scrollTop + element.clientHeight >= element.scrollHeight - 20;
    element.replaceChildren(
      ...consoleLines.map((line) => {
        const row = document.createElement("div");
        row.className = `log-${line.kind}`;
        row.textContent = line.text;
        return row;
      }),
    );
    if (atBottom) element.scrollTop = element.scrollHeight;
  });
}
device.addEventListener("log", ({ detail }) => appendConsole(detail.text, detail.kind));
device.addEventListener("sent", ({ detail }) => appendConsole("> " + detail, "tx"));

/** @brief Salva o movimento da órtese como CSV (`tempo_ms,ticks_continuos,angulo_graus`). */
async function exportCsv() {
  if (device.trajectory.length < 2) return toast("Não há movimento para exportar.", "warning");
  const rows = ["tempo_ms,ticks_continuos,angulo_graus"];
  const angles = device.anglesOf(device.trajectory.map((s) => s.ticks));
  device.trajectory.forEach((s, i) => rows.push(`${s.t},${s.ticks},${angles[i].toFixed(2)}`));
  await saveFile(`movimento_${new Date().toISOString().slice(0, 19).replace(/[:T]/g, "-")}.csv`, rows.join("\n") + "\n");
}

/**
 * @brief Salva um arquivo e avisa onde ele ficou.
 * @param name Nome do arquivo.
 * @param text Conteúdo.
 */
async function saveFile(name, text) {
  try {
    const location = await saveTextFile(name, text);
    toast(`Arquivo salvo: ${location}`, "success", 6000);
  } catch (error) {
    toast(error.message || "Não foi possível salvar o arquivo.", "error", 6000);
  }
}

// ---------------------------------------------------------------------------
// Leituras salvas
// ---------------------------------------------------------------------------
/** Nomes dos eventos mostrados no resumo de cada sessão. */
const SESSION_RESULTS = {
  REC_STOP: "concluído",
  PLAY_DONE: "concluída",
  PLAY_STOP: "interrompida",
  ESTOP: "parada de emergência",
  PLAY_ERROR: "erro",
  REC_ERROR: "erro",
};

/**
 * @brief Abre ou fecha a sessão de leituras quando o modo muda.
 *
 * Ensinar abre uma sessão de ensino; posicionar/executar, uma de execução.
 * Voltar a ficar parado (ou desconectar) salva a sessão.
 * @param previous Modo anterior.
 * @param mode Modo novo.
 */
function trackReadings(previous, mode) {
  const isRun = (m) => m === "positioning" || m === "running";
  if (mode === "teaching") {
    readings.start("teach");
  } else if (isRun(mode) && !isRun(previous)) {
    readings.start("run", { repeticoes: ui.repetitions, velocidade_pct: ui.speed });
  } else if (!isRun(mode) && readings.active) {
    if (readings.finish()) renderReadings();
  }
}

/** Mostra a lista de sessões salvas na aba Técnico. */
function renderReadings() {
  const list = $("#readingsList");
  list.replaceChildren();
  $("#readingsEmpty").hidden = readings.sessions.length > 0;
  $("#readingsExportAll").disabled = readings.sessions.length === 0;
  $("#readingsClear").disabled = readings.sessions.length === 0;
  for (const session of readings.sessions) {
    const angles = session.samples.map((sample) => sample[1]).filter(Number.isFinite);
    const result = session.events.map(([, name]) => SESSION_RESULTS[name]).filter(Boolean).pop();
    const date = new Date(session.startedAt).toLocaleString("pt-BR", { dateStyle: "short", timeStyle: "short" });
    const parts = [
      fmtClock(session.endedAt - session.startedAt),
      angles.length ? `${fmtAngle(Math.min(...angles))} a ${fmtAngle(Math.max(...angles))}` : null,
      session.kind === "run" && session.settings.repeticoes ? `${session.settings.repeticoes} rep.` : null,
      result,
      session.trajectory
        ? `movimento salvo (${session.trajectory.length} pontos${session.trajectoryApproximate ? ", do desenho ao vivo" : ""})`
        : null,
    ].filter(Boolean);

    const item = document.createElement("li");
    const text = document.createElement("div");
    const title = document.createElement("strong");
    title.textContent = `${session.kind === "teach" ? "Ensino" : "Execução"} · ${date}`;
    const detail = document.createElement("span");
    detail.className = "hint";
    detail.textContent = parts.join(" · ");
    text.append(title, detail);
    const save = document.createElement("button");
    save.type = "button";
    save.className = "btn btn-secondary small";
    save.textContent = "Salvar CSV";
    save.addEventListener("click", () => saveFile(readings.fileName(session), readings.toCsv(session)));
    const remove = document.createElement("button");
    remove.type = "button";
    remove.className = "btn btn-ghost small";
    remove.textContent = "Apagar";
    remove.setAttribute("aria-label", `Apagar ${title.textContent}`);
    remove.addEventListener("click", () => {
      readings.remove(session.id);
      renderReadings();
    });
    item.append(text, save);
    if (session.trajectory && session.trajectory.length >= 2) {
      const movement = document.createElement("button");
      movement.type = "button";
      movement.className = "btn btn-secondary small";
      movement.textContent = "Movimento (CSV)";
      movement.addEventListener("click", () =>
        saveFile(readings.trajectoryFileName(session), readings.trajectoryToCsv(session)),
      );
      const reuse = document.createElement("button");
      reuse.type = "button";
      reuse.className = "btn btn-secondary small";
      reuse.textContent = "Usar na órtese";
      reuse.addEventListener("click", () => reuseMovement(session, title.textContent));
      item.append(movement, reuse);
    }
    item.append(remove);
    list.append(item);
  }
}

/**
 * @brief Envia à órtese, após confirmação, o movimento guardado numa sessão de ensino.
 * @param session Sessão com `trajectory`.
 * @param label Nome da sessão mostrado na confirmação.
 */
async function reuseMovement(session, label) {
  if (ui.mode !== "idle") return toast("Conecte a órtese e espere ela ficar pronta.", "warning");
  const ok = await confirmDialog(
    "Usar movimento do histórico",
    `Substituir o movimento da órtese pelo de "${label}" (${session.trajectory.length} pontos)?`,
    "Usar",
  );
  if (ok) await device.uploadTrajectory(session.trajectory.map(([t, ticks]) => ({ t, ticks })));
}

/**
 * @brief Lê um CSV e, após confirmação, grava o movimento na órtese.
 *
 * Precisa das colunas `tempo_ms` e `ticks_continuos` e de 2 a 600 pontos.
 * @param file Arquivo escolhido pelo usuário.
 */
async function importCsv(file) {
  const text = await file.text();
  const [header, ...lines] = text.trim().split(/\r?\n/);
  const columns = header.split(",").map((c) => c.trim().replace(/^﻿/, ""));
  const timeIndex = columns.indexOf("tempo_ms");
  const ticksIndex = columns.indexOf("ticks_continuos");
  if (timeIndex < 0 || ticksIndex < 0) return toast("O CSV precisa das colunas tempo_ms e ticks_continuos.", "error", 6000);
  const samples = [];
  for (const [index, line] of lines.entries()) {
    const cells = line.split(",");
    const t = Number(cells[timeIndex]);
    const ticks = Number(cells[ticksIndex]);
    if (!Number.isFinite(t) || !Number.isFinite(ticks)) return toast(`Valor inválido na linha ${index + 2}.`, "error");
    samples.push({ t, ticks });
  }
  if (samples.length < 2 || samples.length > 600) return toast("O arquivo deve ter entre 2 e 600 pontos.", "error");
  if (await confirmDialog("Importar movimento", `Substituir o movimento da órtese por ${samples.length} pontos do arquivo?`, "Importar")) {
    await device.uploadTrajectory(samples);
  }
}

// ---------------------------------------------------------------------------
// Ligações dos botões
// ---------------------------------------------------------------------------
/** Liga os botões e controles da tela às ações. */
function bind() {
  $("#connectBtn").addEventListener("click", connect);
  $("#demoBtn").addEventListener("click", () => connectWith(new SimulatedTransport()));
  $("#connPill").addEventListener("click", async () => {
    if (!device.connected) return connect();
    if (await confirmDialog("Desconectar", "Desconectar a órtese deste aparelho?", "Desconectar")) device.disconnect();
  });

  $("#teachStartBtn").addEventListener("click", async () => {
    if (device.trajectory.length >= 2) {
      const ok = await confirmDialog(
        "Ensinar novo movimento",
        "O movimento salvo será substituído. O motor ficará solto enquanto você ensina.",
        "Começar",
      );
      if (!ok) return;
    }
    ui.liveRecording = [];
    device.send("l");
  });
  $("#teachStopBtn").addEventListener("click", () => device.send("x"));

  $("#runStartBtn").addEventListener("click", async () => {
    clearTimeout(settingsTimer);
    await device.send(`vel ${ui.speed}`);
    await device.send(`rep ${ui.repetitions}`);
    ui.settingsDirty = false;
    ui.livePlayback = [];
    device.send("r");
  });
  $("#runStopBtn").addEventListener("click", () => device.send("x"));
  $("#stopBtn").addEventListener("click", () => device.send("e"));

  $("#repMinus").addEventListener("click", () =>
    changeSettings({ repetitions: ui.repetitions === 0 ? 20 : Math.max(1, ui.repetitions - 1) }),
  );
  $("#repPlus").addEventListener("click", () =>
    changeSettings({ repetitions: ui.repetitions === 0 ? 0 : Math.min(999, ui.repetitions + 1) }),
  );
  $("#repPresets").replaceChildren(
    ...REPETITION_PRESETS.map((value) => {
      const button = document.createElement("button");
      button.type = "button";
      button.className = "chip";
      button.dataset.value = value;
      button.textContent = value === 0 ? "∞" : value;
      button.addEventListener("click", () => changeSettings({ repetitions: value }));
      return button;
    }),
  );
  $("#speedSlider").addEventListener("input", (event) => changeSettings({ speed: Number(event.target.value) }));
  $$("#speedPresets button").forEach((button) =>
    button.addEventListener("click", () => changeSettings({ speed: Number(button.dataset.value) })),
  );

  // Abas
  $$(".tab").forEach((tab) =>
    tab.addEventListener("click", () => {
      $$(".tab").forEach((t) => t.setAttribute("aria-selected", String(t === tab)));
      $$(".panel").forEach((panel) => (panel.hidden = panel.id !== tab.dataset.target));
      scheduleChart();
      scheduleConsole();
    }),
  );

  // Técnico
  $("#zeroBtn").addEventListener("click", async () => {
    if (await confirmDialog("Definir posição neutra", "Use a posição atual do pé (90° entre pé e perna) como 0°?", "Definir")) {
      device.send("zero");
    }
  });
  $("#invertToggle").addEventListener("change", (event) => device.send(`inv ${event.target.checked ? 1 : 0}`));
  $("#pingBtn").addEventListener("click", () => device.send("p"));
  $("#torqueOffBtn").addEventListener("click", () => device.send("o"));
  $("#moveForm").addEventListener("submit", (event) => {
    event.preventDefault();
    const degrees = Number(String($("#moveInput").value).replace(",", "."));
    if (!Number.isFinite(degrees) || degrees < 0 || degrees > 360) return toast("Informe um ângulo entre 0 e 360.", "warning");
    device.send(`m ${degrees}`);
  });
  $("#refreshBtn").addEventListener("click", () => {
    device.send("info");
    device.requestTrajectory();
  });
  $("#exportBtn").addEventListener("click", exportCsv);
  $("#readingsExportAll").addEventListener("click", () => saveFile(readings.allFileName(), readings.allToCsv()));
  $("#readingsClear").addEventListener("click", async () => {
    if (await confirmDialog("Apagar leituras", "Apagar todas as leituras salvas neste aparelho?", "Apagar", "danger")) {
      readings.clear();
      renderReadings();
    }
  });
  $("#importInput").addEventListener("change", (event) => {
    const [file] = event.target.files;
    if (file) importCsv(file);
    event.target.value = "";
  });
  $("#clearBtn").addEventListener("click", async () => {
    if (await confirmDialog("Apagar movimento", "Apagar o movimento salvo na órtese? Esta ação não pode ser desfeita.", "Apagar", "danger")) {
      device.send("c");
    }
  });
  $("#consoleForm").addEventListener("submit", (event) => {
    event.preventDefault();
    const input = $("#consoleInput");
    if (input.value.trim()) device.send(input.value.trim());
    input.value = "";
  });
  $("#telemetryToggle").addEventListener("change", (event) => (ui.consoleShowTelemetry = event.target.checked));
  $("#consoleClear").addEventListener("click", () => {
    consoleLines.length = 0;
    scheduleConsole();
  });
}

/** Esconde o botão Conectar e mostra um aviso se o navegador não acessa USB. */
function checkSupport() {
  const supported =
    NativeSerialTransport.isSupported() || WebSerialTransport.isSupported() || WebUsbCdcTransport.isSupported();
  $("#unsupported").hidden = supported;
  $("#connectBtn").hidden = !supported;
}

bind();
checkSupport();
renderSettings();
renderReadings();
updateMode();
autoConnect();

// No app nativo os arquivos já estão no APK; o service worker só serve à versão web.
if ("serviceWorker" in navigator && location.protocol !== "file:" && !NativeSerialTransport.isSupported()) {
  navigator.serviceWorker.register("sw.js").catch(() => {});
}
