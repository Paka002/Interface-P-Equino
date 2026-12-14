/**
 * @file readings.js
 * @brief Registro das leituras do motor em cada sessão, guardado no aparelho.
 *
 * Cada vez que a órtese ensina ou executa um movimento, a telemetria (`@T`, a
 * cada 250 ms) vira uma sessão salva no `localStorage`: ângulo, alvo, carga,
 * tensão e temperatura, mais os eventos (fim, parada, emergência, erros).
 * Cada ensino guarda também o movimento ensinado, que pode ser exportado ou
 * enviado de novo à órtese. As sessões podem ser exportadas em CSV.
 *
 * Nenhum dado do paciente é guardado: só data, tipo de sessão e leituras do
 * motor (ver LGPD na documentação do projeto).
 *
 * | Exporta | Uso |
 * |---|---|
 * | ReadingsLog | guarda, lista, exporta e apaga sessões |
 * | saveTextFile() | salva um texto como arquivo (Android ou navegador) |
 */

/** Chave do `localStorage` com as sessões. */
const STORAGE_KEY = "ortese.readings.v1";
/** Quantas sessões guardar; as mais antigas saem primeiro. */
const MAX_SESSIONS = 40;
/** Leituras por sessão (≈ 25 min a 4 leituras/s); depois disso a sessão para de crescer. */
const MAX_SAMPLES = 6000;
/** Colunas do CSV de uma sessão. */
const CSV_COLUMNS = "tempo_s,angulo_graus,alvo_graus,carga_pct,tensao_v,temperatura_c,repeticao";

/**
 * @brief Salva um texto como arquivo.
 *
 * No app Android usa o plugin nativo `FileSaver` (pasta Download/Ortese);
 * no navegador, baixa o arquivo.
 * @param name Nome do arquivo.
 * @param text Conteúdo.
 * @param mimeType Tipo do conteúdo.
 * @return Promise com o local onde o arquivo ficou (ou o nome, no navegador).
 */
export async function saveTextFile(name, text, mimeType = "text/csv") {
  const capacitor = window.Capacitor;
  if (capacitor && typeof capacitor.isNativePlatform === "function" && capacitor.isNativePlatform()) {
    const result = await capacitor.nativePromise("FileSaver", "save", { name, text, mimeType });
    return result.location;
  }
  const link = document.createElement("a");
  link.href = URL.createObjectURL(new Blob([text], { type: mimeType }));
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
  return name;
}

/**
 * @brief Data no formato usado nos nomes de arquivo (`2026-12-07_14-30-05`).
 * @param time Milissegundos desde 1970.
 * @return Texto da data, no fuso local.
 */
function fileStamp(time) {
  const d = new Date(time);
  const pad = (n) => String(n).padStart(2, "0");
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}_${pad(d.getHours())}-${pad(d.getMinutes())}-${pad(d.getSeconds())}`;
}

/**
 * @brief Sessões de leituras guardadas no aparelho.
 *
 * Uma sessão é `{id, kind, startedAt, endedAt, settings, samples, events}`:
 * - `kind`: `"teach"` (ensino) ou `"run"` (execução);
 * - `samples`: `[tempo_ms, ângulo, alvo|null, carga, tensão, temperatura, repetição]`;
 * - `events`: `[tempo_ms, nome, valor]`;
 * - `trajectory` (só ensino): movimento salvo `[tempo_ms, ticks_continuos, ângulo]`,
 *   com `trajectoryApproximate` = `true` se veio do desenho ao vivo.
 */
export class ReadingsLog {
  /** @param storage Onde guardar (padrão: `localStorage`). */
  constructor(storage = window.localStorage) {
    this.storage = storage;
    this.sessions = this._load();
    this.active = null;
  }

  /**
   * @brief Começa a registrar uma sessão (encerra a anterior, se houver).
   * @param kind `"teach"` ou `"run"`.
   * @param settings Parâmetros da sessão, ex.: `{repetitions, speed}`.
   */
  start(kind, settings = {}) {
    if (this.active) this.finish();
    const now = Date.now();
    this.active = { id: now, kind, startedAt: now, endedAt: now, settings, samples: [], events: [] };
  }

  /**
   * @brief Acrescenta uma leitura à sessão ativa.
   * @param reading `{angle, goal, load, voltage, temp, repetition}`; `goal` pode ser `null`.
   */
  add(reading) {
    const session = this.active;
    if (!session || session.samples.length >= MAX_SAMPLES) return;
    const round = (value, digits) => (Number.isFinite(value) ? Number(value.toFixed(digits)) : null);
    session.samples.push([
      Date.now() - session.startedAt,
      round(reading.angle, 1),
      round(reading.goal, 1),
      round(reading.load, 1),
      round(reading.voltage, 1),
      round(reading.temp, 0),
      reading.repetition ?? 0,
    ]);
  }

  /**
   * @brief Anota um evento (ex.: `PLAY_DONE`) na sessão ativa.
   * @param name Nome do evento.
   * @param value Valor do evento.
   */
  event(name, value = 0) {
    if (this.active) this.active.events.push([Date.now() - this.active.startedAt, name, value]);
  }

  /**
   * @brief Encerra e salva a sessão ativa. Sessões sem leituras são descartadas.
   * @return A sessão salva, ou `null`.
   */
  finish() {
    const session = this.active;
    this.active = null;
    if (!session || session.samples.length === 0) return null;
    session.endedAt = Date.now();
    this.sessions.unshift(session);
    this.sessions.length = Math.min(this.sessions.length, MAX_SESSIONS);
    this._save();
    return session;
  }

  /**
   * @brief Guarda o movimento ensinado numa sessão de ensino (ativa ou já salva).
   *
   * O movimento chega depois do fim do ensino (comando `d`), por isso a sessão
   * é procurada pelo id.
   * @param id Identificador da sessão de ensino.
   * @param points Pontos `[{t, ticks, angle}]` (tempo em ms, posição contínua, graus).
   * @param approximate `true` se veio do desenho ao vivo, e não da órtese.
   * @return `true` se a sessão foi encontrada.
   */
  attachTrajectory(id, points, approximate = false) {
    const session = this.active && this.active.id === id ? this.active : this.sessions.find((s) => s.id === id);
    if (!session) return false;
    session.trajectory = points.map((p) => [p.t, p.ticks, Number(p.angle.toFixed(2))]);
    session.trajectoryApproximate = approximate;
    if (session !== this.active) this._save();
    return true;
  }

  /**
   * @brief CSV do movimento ensinado numa sessão, no formato que o app importa.
   * @param session Sessão com `trajectory`.
   * @return Texto do CSV (`tempo_ms,ticks_continuos,angulo_graus`).
   */
  trajectoryToCsv(session) {
    const rows = ["tempo_ms,ticks_continuos,angulo_graus"];
    for (const [t, ticks, angle] of session.trajectory || []) rows.push(`${t},${ticks},${angle}`);
    return rows.join("\n") + "\n";
  }

  /**
   * @brief Nome de arquivo sugerido para o movimento de uma sessão.
   * @param session Sessão de ensino.
   * @return Ex.: `movimento_2026-12-07_14-30-05.csv`.
   */
  trajectoryFileName(session) {
    return `movimento_${fileStamp(session.startedAt)}.csv`;
  }

  /**
   * @brief Apaga uma sessão.
   * @param id Identificador da sessão.
   */
  remove(id) {
    this.sessions = this.sessions.filter((s) => s.id !== id);
    this._save();
  }

  /** Apaga todas as sessões salvas. */
  clear() {
    this.sessions = [];
    this._save();
  }

  /**
   * @brief Monta o CSV de uma sessão, com cabeçalho comentado (`#`).
   * @param session Sessão salva.
   * @return Texto do CSV.
   */
  toCsv(session) {
    const lines = [
      `# Órtese Ativa — ${session.kind === "teach" ? "ensino" : "execução"}`,
      `# inicio,${new Date(session.startedAt).toISOString()}`,
      `# duracao_s,${((session.endedAt - session.startedAt) / 1000).toFixed(1)}`,
      ...Object.entries(session.settings).map(([key, value]) => `# ${key},${value}`),
      ...session.events.map(([t, name, value]) => `# evento,${(t / 1000).toFixed(2)},${name},${value}`),
      CSV_COLUMNS,
    ];
    for (const [t, ...values] of session.samples) {
      lines.push([(t / 1000).toFixed(2), ...values.map((v) => (v === null ? "" : v))].join(","));
    }
    return lines.join("\n") + "\n";
  }

  /**
   * @brief Nome de arquivo sugerido para a sessão.
   * @param session Sessão salva.
   * @return Ex.: `leituras_execucao_2026-12-07_14-30-05.csv`.
   */
  fileName(session) {
    return `leituras_${session.kind === "teach" ? "ensino" : "execucao"}_${fileStamp(session.startedAt)}.csv`;
  }

  /**
   * @brief Junta todas as sessões num CSV só, com colunas de sessão e tipo.
   * @return Texto do CSV.
   */
  allToCsv() {
    const lines = [`sessao,tipo,inicio,${CSV_COLUMNS}`];
    for (const session of [...this.sessions].reverse()) {
      const kind = session.kind === "teach" ? "ensino" : "execucao";
      const start = new Date(session.startedAt).toISOString();
      for (const [t, ...values] of session.samples) {
        lines.push([session.id, kind, start, (t / 1000).toFixed(2), ...values.map((v) => (v === null ? "" : v))].join(","));
      }
    }
    return lines.join("\n") + "\n";
  }

  /** @return Nome sugerido para o CSV com todas as sessões. */
  allFileName() {
    return `leituras_todas_${fileStamp(Date.now())}.csv`;
  }

  /**
   * @brief Lê as sessões salvas.
   * @return Lista de sessões (vazia se não houver ou se os dados estiverem corrompidos).
   */
  _load() {
    try {
      const data = JSON.parse(this.storage.getItem(STORAGE_KEY) || "[]");
      return Array.isArray(data) ? data : [];
    } catch {
      return [];
    }
  }

  /** Grava as sessões; se faltar espaço, descarta as mais antigas e tenta de novo. */
  _save() {
    while (true) {
      try {
        this.storage.setItem(STORAGE_KEY, JSON.stringify(this.sessions));
        return;
      } catch (error) {
        if (this.sessions.length <= 1) throw error;
        this.sessions.pop();
      }
    }
  }
}
