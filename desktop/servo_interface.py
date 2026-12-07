"""@file servo_interface.py
@brief Interface desktop (Tkinter) de engenharia para a órtese, pela USB serial.

Envia comandos ao firmware, mostra a telemetria `@T` em cartões e num gráfico,
coleta a trajetória em CSV (comando `d`), envia um CSV para a órtese
(comando `u`) e salva o diagnóstico `@D` da gravação e da reprodução.

Requer apenas tkinter (biblioteca padrão) e pyserial. Toda a comunicação serial
fica numa thread separada (SerialWorker); a interface só consome eventos.
"""

import csv
import datetime as dt
import queue
import threading
import time
import tkinter as tk
from pathlib import Path
from collections import deque
from tkinter import filedialog, messagebox, ttk

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    ## Módulo pyserial, ou `None` se não estiver instalado (a interface avisa ao conectar).
    serial = None
    ## Listagem de portas do pyserial, ou `None` se ele não estiver instalado.
    list_ports = None

## Cabeçalho do CSV que o firmware imprime no comando `d`.
CSV_HEADER = [
    "tempo_ms",
    "ticks_brutos",
    "ticks_continuos",
    "angulo_continuo_graus",
]
## Os 18 primeiros campos da linha `@T` (os extras da versão 2 são ignorados).
TELEMETRY_FIELDS = [
    "positionRaw", "positionTicks", "goalRaw", "goalTicks", "speedRaw",
    "speedTicks", "loadRaw", "loadPercent", "voltage", "temp", "status",
    "moving", "torque", "logging", "playing", "sampleCount", "nextSample",
    "elapsedMs",
]


class SerialWorker(threading.Thread):
    """@brief Thread dona exclusiva da porta serial.

    Recebe pedidos da interface pela fila `commands` e devolve eventos pela fila
    `events`, como tuplas:
    - `("state", conectado, mensagem)`: conexão aberta ou fechada;
    - `("line", texto)`: linha recebida do firmware;
    - `("sent", texto)`: comando enviado;
    - `("error", texto)` / `("info", texto)`: mensagens para o histórico.
    """

    def __init__(self, events):
        """@brief Cria a thread (ainda parada).
        @param events Fila onde os eventos são entregues à interface.
        """
        super().__init__(daemon=True)
        self.events = events
        self.commands = queue.Queue()
        self.serial_port = None
        self.running = True

    def request_connect(self, port, baudrate):
        """@brief Pede para abrir a porta.
        @param port Nome da porta (ex.: `COM7` ou `/dev/ttyACM0`).
        @param baudrate Velocidade em baud.
        """
        self.commands.put(("connect", port, baudrate))

    def request_disconnect(self):
        """@brief Pede para fechar a porta."""
        self.commands.put(("disconnect",))

    def send_line(self, text):
        """@brief Pede o envio de uma linha de comando.
        @param text Comando, sem quebra de linha.
        """
        self.commands.put(("send", text))

    def upload(self, samples):
        """@brief Pede o envio de uma trajetória (`u`, pontos e `fim`).
        @param samples Lista de pares `(tempo_ms, ticks_continuos)` como texto.
        """
        self.commands.put(("upload", samples))

    def stop(self):
        """@brief Pede o fim da thread, fechando a porta."""
        self.commands.put(("quit",))

    def _close(self):
        """@brief Fecha a porta, se aberta, e avisa a interface."""
        if self.serial_port is not None:
            try:
                self.serial_port.close()
            except Exception:
                pass
            self.serial_port = None
            self.events.put(("state", False, "Desconectado."))

    def _connect(self, port, baudrate):
        """@brief Abre a porta com DTR e RTS desligados, para não reiniciar a ESP32.
        @param port Nome da porta.
        @param baudrate Velocidade em baud.
        """
        self._close()
        if serial is None:
            self.events.put(("state", False, "pyserial não está instalado."))
            return
        try:
            # Criar sem porta evita abrir (e possivelmente resetar o ESP32)
            # antes de DTR/RTS estarem desativados.
            connection = serial.Serial(port=None, baudrate=baudrate,
                                       timeout=0.05, write_timeout=1)
            connection.dtr = False
            connection.rts = False
            connection.port = port
            connection.open()
            connection.dtr = False
            connection.rts = False
            self.serial_port = connection
            self.events.put(("state", True, "Conectado a %s em %d baud." %
                             (port, baudrate)))
        except (Exception, ValueError) as exc:
            self.events.put(("state", False, "Falha ao conectar: %s" % exc))

    def _write(self, text):
        """@brief Envia uma linha terminada em `\\n`; fecha a porta se a escrita falhar.
        @param text Comando.
        """
        if self.serial_port is None or not self.serial_port.is_open:
            self.events.put(("error", "Envio ignorado: porta não conectada."))
            return
        try:
            self.serial_port.write((text.rstrip("\r\n") + "\n").encode("utf-8"))
            self.serial_port.flush()
            self.events.put(("sent", text))
        except Exception as exc:
            self.events.put(("error", "Erro de escrita: %s" % exc))
            self._close()

    def _upload(self, samples):
        """@brief Envia a trajetória ao firmware.
        @param samples Lista de pares `(tempo_ms, ticks_continuos)`.
        """
        if self.serial_port is None or not self.serial_port.is_open:
            self.events.put(("error", "Upload ignorado: porta não conectada."))
            return
        self.events.put(("info", "Enviando %d amostras ao firmware..." % len(samples)))
        self._write("u")
        for time_ms, ticks in samples:
            self._write("%s,%s" % (time_ms, ticks))
        self._write("fim")
        self.events.put(("info", "Upload enviado: %d amostras e marcador fim." % len(samples)))

    def _handle_command(self, command):
        """@brief Executa um pedido da fila `commands`.
        @param command Tupla com a ação (`connect`, `disconnect`, `send`, `upload` ou `quit`) e os argumentos.
        """
        action = command[0]
        if action == "connect":
            self._connect(command[1], command[2])
        elif action == "disconnect":
            self._close()
        elif action == "send":
            self._write(command[1])
        elif action == "upload":
            self._upload(command[1])
        elif action == "quit":
            self.running = False
            self._close()

    def run(self):
        """@brief Laço da thread: atende os pedidos e lê as linhas recebidas."""
        while self.running:
            try:
                command = self.commands.get(timeout=0.02)
                self._handle_command(command)
            except queue.Empty:
                pass

            if self.serial_port is not None and self.serial_port.is_open:
                try:
                    raw_line = self.serial_port.readline()
                    if raw_line:
                        self.events.put(("line", raw_line.decode("utf-8", errors="replace")
                                         .strip("\r\n")))
                except Exception as exc:
                    self.events.put(("error", "Erro de leitura: %s" % exc))
                    self._close()


class ServoInterface(tk.Tk):
    """@brief Janela principal da interface desktop."""
    def __init__(self):
        """@brief Cria a janela, inicia o SerialWorker e começa a processar eventos."""
        super().__init__()
        self.title("Meu Servo")
        self.geometry("1180x780")
        self.minsize(940, 650)
        self.colors = {
            "background": "#0B1020", "surface": "#151D31", "surface_2": "#1C2842",
            "text": "#F4F7FF", "muted": "#AAB7D1", "primary": "#6C8CFF",
            "success": "#36D399", "warning": "#FFBF69", "danger": "#FF6B7A",
            "line": "#344362",
        }
        self.configure(bg=self.colors["background"])
        self.events = queue.Queue()
        self.worker = SerialWorker(self.events)
        self.worker.start()
        self.connected = False
        self.csv_destination = None
        self.collecting_csv = False
        self.csv_rows = []
        self.history = deque(maxlen=240)
        self.telemetry = {}
        self.debug_trace = []
        self.graph_mode = "idle"
        self.was_logging = False
        self.was_playing = False
        self._build_ui()
        self.protocol("WM_DELETE_WINDOW", self.on_close)
        self.after(50, self.process_events)

    def _build_ui(self):
        """@brief Monta os painéis: conexão, ações, cartões de telemetria, gráfico e histórico."""
        c = self.colors

        def label(parent, text=None, variable=None, **kwargs):
            return tk.Label(parent, text=text, textvariable=variable, bg=kwargs.pop("bg", c["surface"]),
                            fg=kwargs.pop("fg", c["text"]), font=kwargs.pop("font", ("Segoe UI", 10)), **kwargs)

        def button(parent, text, command, tone="secondary"):
            palette = {"primary": (c["primary"], c["text"]), "success": (c["success"], "#062419"),
                       "danger": (c["danger"], c["text"]), "secondary": (c["surface_2"], c["text"])}
            bg, fg = palette[tone]
            return tk.Button(parent, text=text, command=command, bg=bg, fg=fg, activebackground=bg,
                             activeforeground=fg, relief="flat", bd=0, padx=14, pady=9,
                             font=("Segoe UI", 10, "bold"), cursor="hand2")

        header = tk.Frame(self, bg=c["background"], padx=28, pady=20)
        header.pack(fill="x")
        label(header, "Meu Servo", bg=c["background"], font=("Segoe UI", 24, "bold")).pack(side="left")
        label(header, "Controle simples pelo cabo USB", bg=c["background"], fg=c["muted"],
              font=("Segoe UI", 11)).pack(side="left", padx=14, pady=(8, 0))
        self.status_value = tk.StringVar(value="Desconectado")
        label(header, variable=self.status_value, bg=c["background"], fg=c["warning"],
              font=("Segoe UI", 10, "bold")).pack(side="right", pady=(8, 0))

        connection = tk.Frame(self, bg=c["surface"], padx=18, pady=14)
        connection.pack(fill="x", padx=24, pady=(0, 12))
        label(connection, "Conectar à placa", font=("Segoe UI", 12, "bold")).grid(row=0, column=0, sticky="w")
        label(connection, "Porta USB", fg=c["muted"]).grid(row=1, column=0, sticky="w", pady=(9, 0))
        self.port_value = tk.StringVar(value="COM7")
        self.port_box = ttk.Combobox(connection, textvariable=self.port_value, width=12)
        self.port_box.grid(row=1, column=1, padx=7, pady=(9, 0))
        button(connection, "Procurar", self.refresh_ports).grid(row=1, column=2, pady=(9, 0))
        self.baud_value = tk.StringVar(value="115200")
        self.connection_button = button(connection, "Conectar", self.toggle_connection, "primary")
        self.connection_button.grid(row=1, column=3, padx=(12, 0), pady=(9, 0))
        label(connection, "Use somente uma aplicação por vez para acessar o cabo.", fg=c["muted"],
              font=("Segoe UI", 9)).grid(row=0, column=3, sticky="e")
        connection.columnconfigure(4, weight=1)

        action = tk.Frame(self, bg=c["surface"], padx=18, pady=16)
        action.pack(fill="x", padx=24, pady=(0, 12))
        label(action, "O que você quer fazer?", font=("Segoe UI", 12, "bold")).pack(anchor="w")
        row = tk.Frame(action, bg=c["surface"])
        row.pack(fill="x", pady=(12, 0))
        button(row, "●  Gravar movimento", lambda: self.send_command("l"), "secondary").pack(side="left", padx=(0, 8))
        self.repeat_value = tk.BooleanVar(value=False)
        button(row, "▶  Reproduzir", self.start_playback, "success").pack(side="left", padx=8)
        repeat = tk.Checkbutton(row, text="Repetir até eu parar", variable=self.repeat_value,
                                bg=c["surface"], fg=c["muted"], selectcolor=c["surface_2"],
                                activebackground=c["surface"], activeforeground=c["text"],
                                font=("Segoe UI", 10), cursor="hand2")
        repeat.pack(side="left", padx=(2, 8))
        button(row, "■  Parar", lambda: self.send_command("x"), "danger").pack(side="left", padx=8)
        button(row, "Salvar diagnóstico", self.save_debug_trace).pack(side="left", padx=8)
        label(row, "Mover para", fg=c["muted"]).pack(side="left", padx=(24, 5))
        self.degrees_value = tk.StringVar(value="180")
        degrees = tk.Entry(row, textvariable=self.degrees_value, width=7, bg=c["background"], fg=c["text"],
                           insertbackground=c["text"], relief="flat", font=("Segoe UI", 11), justify="center")
        degrees.pack(side="left", ipady=7)
        degrees.bind("<Return>", lambda _event: self.move_servo())
        label(row, "graus", fg=c["muted"]).pack(side="left", padx=5)
        button(row, "Mover", self.move_servo, "primary").pack(side="left", padx=7)

        telemetry_panel = tk.Frame(self, bg=c["background"])
        telemetry_panel.pack(fill="x", padx=24, pady=(0, 12))
        label(telemetry_panel, "Como o servo está agora", bg=c["background"], font=("Segoe UI", 12, "bold")).pack(anchor="w", pady=(0, 8))
        cards = tk.Frame(telemetry_panel, bg=c["background"])
        cards.pack(fill="x")
        self.metric_values = {}
        metrics = (("Agora", "position"), ("Objetivo", "goal"), ("Diferença", "error"),
                   ("Movimento", "moving"), ("Força", "load"), ("Saúde", "fault"),
                   ("Alimentação", "voltage"), ("Temperatura", "temperature"),
                   ("Velocidade", "speed"), ("Torque", "torque"),
                   ("Atividade", "activity"), ("Trajetória", "samples"))
        for index, (title, key) in enumerate(metrics):
            card = tk.Frame(cards, bg=c["surface"], padx=12, pady=10, highlightthickness=1,
                            highlightbackground=c["line"])
            card.grid(row=index // 4, column=index % 4, padx=4, pady=4, sticky="nsew")
            value = tk.StringVar(value="Aguardando")
            self.metric_values[key] = value
            label(card, title, fg=c["muted"], font=("Segoe UI", 9, "bold")).pack(anchor="w")
            label(card, variable=value, font=("Segoe UI", 10, "bold"), wraplength=210,
                  justify="left").pack(anchor="w", pady=(5, 0))
        for column in range(4): cards.columnconfigure(column, weight=1)

        lower = tk.Frame(self, bg=c["background"])
        lower.pack(fill="both", expand=True, padx=24, pady=(0, 18))
        graph_frame = tk.Frame(lower, bg=c["surface"], padx=12, pady=12)
        graph_frame.pack(side="left", fill="both", expand=True, padx=(0, 6))
        label(graph_frame, "Trajetória", font=("Segoe UI", 12, "bold")).pack(anchor="w")
        label(graph_frame, "Na reprodução: azul é o movimento real e rosa é o objetivo. Cada sessão começa limpa.",
              fg=c["muted"], font=("Segoe UI", 9), wraplength=600, justify="left").pack(anchor="w", pady=(2, 8))
        self.canvas = tk.Canvas(graph_frame, background=c["surface_2"], highlightthickness=0)
        self.canvas.pack(fill="both", expand=True)
        self.canvas.bind("<Configure>", lambda _event: self.draw_graph())

        side = tk.Frame(lower, bg=c["surface"], padx=12, pady=12, width=340)
        side.pack(side="right", fill="both", padx=(6, 0))
        side.pack_propagate(False)
        label(side, "Histórico", font=("Segoe UI", 12, "bold")).pack(anchor="w")
        label(side, "Mensagens e diagnóstico", fg=c["muted"], font=("Segoe UI", 9)).pack(anchor="w", pady=(2, 8))
        self.log = tk.Text(side, wrap="word", state="disabled", bg=c["background"], fg=c["text"],
                           insertbackground=c["text"], relief="flat", bd=0, font=("Cascadia Mono", 9))
        scrollbar = ttk.Scrollbar(side, orient="vertical", command=self.log.yview)
        self.log.configure(yscrollcommand=scrollbar.set)
        scrollbar.pack(side="right", fill="y")
        self.log.pack(fill="both", expand=True)
        advanced = tk.Frame(side, bg=c["surface"])
        advanced.pack(fill="x", pady=(10, 0))
        button(advanced, "Salvar movimento", self.start_collection).pack(side="left")
        button(advanced, "Abrir arquivo", self.load_and_upload).pack(side="left", padx=6)
        button(advanced, "Salvar diagnóstico", self.save_debug_trace).pack(side="left", padx=6)
        button(advanced, "Desligar torque", lambda: self.send_command("o"), "danger").pack(side="right")
        self.collection_value = tk.StringVar(value="")
        label(side, variable=self.collection_value, fg=c["muted"], font=("Segoe UI", 8), wraplength=300,
              justify="left").pack(anchor="w", pady=(8, 0))
        self.refresh_ports()
        self.draw_graph()

    def refresh_ports(self):
        """@brief Atualiza a lista de portas seriais disponíveis."""
        if list_ports is None:
            self.add_log("pyserial não está instalado.", "ERRO")
            return
        ports = [port.device for port in list_ports.comports()]
        self.port_box["values"] = ports
        if self.port_value.get() not in ports and ports:
            # Mantém COM7 como padrão até o usuário escolher outra porta.
            pass

    def toggle_connection(self):
        """@brief Conecta ou desconecta, conforme o estado atual."""
        if self.connected:
            self.status_value.set("Desconectando...")
            self.worker.request_disconnect()
            return
        if serial is None:
            messagebox.showerror("pyserial ausente", "Instale pyserial no Python do PlatformIO.")
            return
        try:
            baudrate = int(self.baud_value.get())
        except ValueError:
            messagebox.showerror("Baud inválido", "Informe um baud rate inteiro.")
            return
        port = self.port_value.get().strip()
        if not port:
            messagebox.showerror("Porta ausente", "Escolha ou informe uma porta serial.")
            return
        self.status_value.set("Conectando...")
        self.worker.request_connect(port, baudrate)

    def send_command(self, command):
        # Uma sessão nova não deve ficar desenhada junto com a anterior.
        """@brief Envia um comando; ao gravar (`l`) ou reproduzir (`r`), limpa o gráfico.
        @param command Comando do firmware.
        """
        if command in ("l", "r"):
            self.history.clear()
            self.graph_mode = "recording" if command == "l" else "playback"
            self.draw_graph()
        self.worker.send_line(command)

    def start_playback(self):
        """@brief Reproduz uma vez (`r`) ou continuamente (`r loop`), conforme a opção marcada."""
        self.send_command("r loop" if self.repeat_value.get() else "r")

    def move_servo(self):
        """@brief Move o servo para o ângulo digitado (comando `m`)."""
        try:
            degrees = float(self.degrees_value.get().replace(",", "."))
        except ValueError:
            messagebox.showerror("Ângulo inválido", "Informe um valor numérico em graus.")
            return
        self.send_command("m %g" % degrees)

    def start_collection(self):
        """@brief Pergunta onde salvar e pede a trajetória ao firmware (comando `d`)."""
        if self.collecting_csv:
            messagebox.showinfo("Coleta em andamento", "A coleta atual já está aguardando o CSV.")
            return
        destination = filedialog.asksaveasfilename(
            title="Salvar CSV coletado", defaultextension=".csv",
            initialfile="registro_%s.csv" % dt.datetime.now().strftime("%Y%m%d_%H%M%S"),
            filetypes=[("CSV", "*.csv"), ("Todos os arquivos", "*.*")])
        if not destination:
            return
        self.csv_destination = destination
        self.csv_rows = []
        self.collecting_csv = True
        self.collection_value.set("Aguardando cabeçalho e linhas CSV do firmware...")
        self.send_command("d")

    def finish_collection(self):
        """@brief Salva uma coleta de CSV que foi interrompida."""
        if not self.collecting_csv:
            messagebox.showinfo("Sem coleta", "Não há coleta CSV em andamento.")
            return
        self._save_collection()

    def _save_collection(self):
        """@brief Grava no arquivo escolhido as linhas de CSV recebidas."""
        if not self.collecting_csv:
            return
        destination = self.csv_destination
        rows = self.csv_rows
        self.collecting_csv = False
        self.csv_destination = None
        if not rows:
            self.collection_value.set("Nenhuma linha CSV recebida; arquivo não salvo.")
            self.add_log("Coleta CSV finalizada sem dados.", "ERRO")
            return
        if not destination:
            self.collection_value.set("Destino da coleta não definido; arquivo não salvo.")
            self.add_log("Coleta CSV sem destino de arquivo.", "ERRO")
            return
        try:
            with open(destination, "w", newline="", encoding="utf-8") as output:
                writer = csv.writer(output)
                writer.writerow(CSV_HEADER)
                writer.writerows(rows)
            self.collection_value.set("%d amostras salvas em %s" % (len(rows), destination))
            self.add_log("CSV salvo: %s" % destination, "INFO")
        except OSError as exc:
            self.collection_value.set("Falha ao salvar CSV.")
            self.add_log("Falha ao salvar CSV: %s" % exc, "ERRO")

    def load_and_upload(self):
        """@brief Lê um CSV (`tempo_ms`, `ticks_continuos`) e, após confirmação, envia à órtese.

        Aceita até 600 amostras, o limite do firmware.
        """
        filename = filedialog.askopenfilename(
            title="Carregar CSV para o firmware", filetypes=[("CSV", "*.csv"), ("Todos os arquivos", "*.*")])
        if not filename:
            return
        try:
            with open(filename, newline="", encoding="utf-8-sig") as source:
                reader = csv.DictReader(source)
                required = {"tempo_ms", "ticks_continuos"}
                if not reader.fieldnames or not required.issubset(reader.fieldnames):
                    raise ValueError("O CSV deve conter as colunas tempo_ms e ticks_continuos.")
                samples = []
                for line_number, row in enumerate(reader, start=2):
                    try:
                        time_ms = str(int(float(row["tempo_ms"])))
                        ticks = str(int(float(row["ticks_continuos"])))
                    except (TypeError, ValueError):
                        raise ValueError("Valores inválidos na linha %d." % line_number)
                    samples.append((time_ms, ticks))
            if not samples:
                raise ValueError("O CSV não contém amostras.")
            if len(samples) > 600:
                raise ValueError("O firmware aceita no máximo 600 amostras por trajetória.")
        except (OSError, csv.Error, ValueError) as exc:
            messagebox.showerror("CSV inválido", str(exc))
            return
        if not messagebox.askyesno("Enviar CSV", "Enviar %d amostras para o firmware?" % len(samples)):
            return
        self.worker.upload(samples)

    def process_events(self):
        """@brief Consome os eventos do SerialWorker (a cada 50 ms, na thread da interface)."""
        try:
            while True:
                event = self.events.get_nowait()
                kind = event[0]
                if kind == "state":
                    self.connected = event[1]
                    self.status_value.set(event[2])
                    self.connection_button.configure(text="Desconectar" if self.connected else "Conectar")
                    self.add_log(event[2], "INFO")
                elif kind == "line":
                    self.handle_serial_line(event[1])
                elif kind == "sent":
                    self.add_log("> %s" % event[1], "TX")
                elif kind in ("error", "info"):
                    self.add_log(event[1], "ERRO" if kind == "error" else "INFO")
        except queue.Empty:
            pass
        if self.winfo_exists():
            self.after(50, self.process_events)

    def handle_serial_line(self, line):
        """@brief Trata uma linha recebida: diagnóstico, telemetria, CSV ou histórico.
        @param line Linha recebida, sem quebra de linha.
        """
        clean_line = line.replace("\x1b[2K", "").replace("\r", "")
        if clean_line.startswith("@D,"):
            self.debug_trace.append("%s %s" % (time.strftime("%Y-%m-%d %H:%M:%S"), clean_line))
            if clean_line.startswith("@D,PLAY_DONE") or clean_line.startswith("@D,PLAY_ERROR"):
                saved_path = self.auto_save_debug_trace()
                if saved_path:
                    self.add_log("Diagnóstico salvo automaticamente: %s" % saved_path, "INFO")
        if clean_line.startswith("@T,"):
            self.parse_telemetry(clean_line)
        if self.collecting_csv:
            if clean_line.strip() == ",".join(CSV_HEADER):
                self.csv_rows = []
                self.collection_value.set("Recebendo CSV do firmware...")
                self.add_log("Cabeçalho CSV detectado.", "INFO")
                return
            if clean_line.startswith("#"):
                self.add_log(clean_line, "INFO")
                self._save_collection()
                return
            try:
                row = next(csv.reader([clean_line]))
                if len(row) == 4:
                    int(row[0])
                    int(row[1])
                    int(row[2])
                    float(row[3])
                    self.csv_rows.append(row)
                    self.collection_value.set("Recebidas %d amostras..." % len(self.csv_rows))
                    return
            except (csv.Error, ValueError):
                pass
        self.add_log(clean_line, "RX")

    def parse_telemetry(self, line):
        # Firmware 2.x acrescenta campos ao final (repetição, velocidade...).
        """@brief Lê uma linha `@T`, atualiza os cartões e acrescenta um ponto ao gráfico.
        @param line Linha completa, começando por `@T,`.
        """
        values = line.split(",")[1:][:len(TELEMETRY_FIELDS)]
        if len(values) != len(TELEMETRY_FIELDS):
            self.add_log("Telemetria inválida: esperado %d campos." % len(TELEMETRY_FIELDS), "ERRO")
            return
        try:
            telemetry = dict(zip(TELEMETRY_FIELDS, values))
            current = float(telemetry["positionTicks"])
            target = float(telemetry["goalTicks"])
        except ValueError:
            self.add_log("Telemetria com posição inválida: %s" % line, "ERRO")
            return
        self.telemetry = telemetry
        logging_now = telemetry["logging"] == "1"
        playing_now = telemetry["playing"] == "1"
        # Também detecta sessões iniciadas pelo Monitor Serial, não apenas pelos botões.
        if logging_now and not self.was_logging:
            self.history.clear()
            self.graph_mode = "recording"
        if playing_now and not self.was_playing:
            self.history.clear()
            self.graph_mode = "playback"
        self.was_logging = logging_now
        self.was_playing = playing_now
        error = target - current
        status_code = int(float(telemetry["status"]))
        status_text = "Sem falhas" if status_code == 0 else "Código %d" % status_code
        self.metric_values["position"].set("%s ticks / %.2f°" % (telemetry["positionTicks"], current * 360 / 4095))
        self.metric_values["goal"].set("%s ticks / %.2f°" % (telemetry["goalTicks"], target * 360 / 4095))
        self.metric_values["error"].set("%+.0f ticks / %+.2f°" % (error, error * 360 / 4095))
        self.metric_values["speed"].set("%s ticks (bruto %s)" % (telemetry["speedTicks"], telemetry["speedRaw"]))
        self.metric_values["load"].set("%s%% (bruto %s)" % (telemetry["loadPercent"], telemetry["loadRaw"]))
        self.metric_values["voltage"].set("%s V" % telemetry["voltage"])
        self.metric_values["temperature"].set("%s °C" % telemetry["temp"])
        self.metric_values["fault"].set(status_text)
        self.metric_values["moving"].set("Movendo" if telemetry["moving"] == "1" else "Parado")
        self.metric_values["torque"].set("Ligado" if telemetry["torque"] == "1" else "Desligado")
        if telemetry["playing"] == "1":
            activity = "Reproduzindo"
        elif telemetry["logging"] == "1":
            activity = "Gravando"
        else:
            activity = "Ocioso"
        self.metric_values["activity"].set(activity)
        self.metric_values["samples"].set("%s amostras · %s ms" % (telemetry["sampleCount"], telemetry["elapsedMs"]))
        if logging_now or playing_now:
            self.history.append((current, target))
        self.draw_graph()
        self.add_log("T posição=%s alvo=%s carga=%s%% V=%s T=%s" %
                     (telemetry["positionTicks"], telemetry["goalTicks"],
                      telemetry["loadPercent"], telemetry["voltage"], telemetry["temp"]), "TEL")

    def draw_graph(self):
        """@brief Desenha a posição real e o objetivo da sessão atual no canvas."""
        canvas = self.canvas
        canvas.delete("all")
        width, height = max(canvas.winfo_width(), 1), max(canvas.winfo_height(), 1)
        left, top, right, bottom = 48, 25, width - 15, height - 35
        if right <= left or bottom <= top:
            return
        canvas.create_rectangle(left, top, right, bottom, outline=self.colors["line"])
        graph_title = "movimento capturado" if self.graph_mode == "recording" else "posição real"
        canvas.create_text(left, 10, anchor="w", text=graph_title, fill="#73A5FF")
        if self.graph_mode != "recording":
            canvas.create_text(left + 145, 10, anchor="w", text="objetivo", fill="#FF8CAD")
        if not self.history:
            canvas.create_text((left + right) / 2, (top + bottom) / 2,
                               text="Grave ou reproduza um movimento para ver a trajetória", fill=self.colors["muted"])
            return
        all_values = [value for pair in self.history for value in pair]
        low, high = min(all_values), max(all_values)
        padding = max((high - low) * 0.1, 1.0)
        low, high = low - padding, high + padding
        canvas.create_text(4, top, anchor="w", text="%.1f" % high, fill=self.colors["muted"])
        canvas.create_text(4, bottom, anchor="w", text="%.1f" % low, fill=self.colors["muted"])
        count = len(self.history)

        def points(index):
            result = []
            for i, value in enumerate(self.history):
                result.extend((
                    left + (right - left) * i / max(count - 1, 1),
                    bottom - (value[index] - low) * (bottom - top) / (high - low),
                ))
            return result

        current_points, target_points = points(0), points(1)
        if count == 1:
            canvas.create_oval(current_points[0] - 3, current_points[1] - 3,
                               current_points[0] + 3, current_points[1] + 3,
                               fill="#73A5FF", outline="")
            if self.graph_mode != "recording":
                canvas.create_oval(target_points[0] - 3, target_points[1] - 3,
                                   target_points[0] + 3, target_points[1] + 3,
                                   fill="#FF8CAD", outline="")
        else:
            canvas.create_line(*current_points, fill="#73A5FF", width=3, smooth=True)
            if self.graph_mode != "recording":
                canvas.create_line(*target_points, fill="#FF8CAD", width=3, smooth=True)
        current, target = self.history[-1]
        summary = "Capturado: %.1f ticks" % current if self.graph_mode == "recording" else \
                  "Agora: %.1f | Objetivo: %.1f ticks" % (current, target)
        canvas.create_text(right, bottom + 20, anchor="e", fill=self.colors["muted"], text=summary)

    def auto_save_debug_trace(self):
        """@brief Salva o diagnóstico em `desktop/diagnosticos/` ao fim de uma reprodução.
        @return Caminho do arquivo salvo, ou `None` se não havia dados ou houve erro.
        """
        if not self.debug_trace:
            return None
        try:
            directory = Path(__file__).resolve().parent / "diagnosticos"
            directory.mkdir(exist_ok=True)
            filename = "diagnostico_%s.log" % dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            destination = directory / filename
            with destination.open("w", encoding="utf-8") as output:
                output.write("# Diagnóstico Meu Servo\n")
                output.write("# Linhas @D são emitidas pelo firmware durante gravacao/reproducao.\n\n")
                output.write("\n".join(self.debug_trace))
                output.write("\n")
            return destination
        except OSError:
            return None

    def save_debug_trace(self):
        """@brief Salva o diagnóstico `@D` num arquivo escolhido pelo usuário."""
        if not self.debug_trace:
            messagebox.showinfo("Sem diagnóstico", "Ainda não há registros de diagnóstico para salvar.")
            return
        destination = filedialog.asksaveasfilename(
            title="Salvar diagnóstico", defaultextension=".log",
            initialfile="diagnostico_servo_%s.log" % dt.datetime.now().strftime("%Y%m%d_%H%M%S"),
            filetypes=[("Log", "*.log"), ("Texto", "*.txt"), ("Todos os arquivos", "*.*")])
        if not destination:
            return
        try:
            with open(destination, "w", encoding="utf-8") as output:
                output.write("# Diagnóstico Meu Servo\n")
                output.write("# Linhas @D são emitidas pelo firmware durante gravacao/reproducao.\n\n")
                output.write("\n".join(self.debug_trace))
                output.write("\n")
            self.add_log("Diagnóstico salvo: %s" % destination, "INFO")
        except OSError as exc:
            messagebox.showerror("Falha ao salvar", str(exc))

    def add_log(self, text, category):
        """@brief Acrescenta uma linha ao histórico, com hora e categoria.
        @param text Mensagem.
        @param category Categoria curta (`INFO`, `ERRO`, `TX`, `RX`, `TEL`).
        """
        timestamp = time.strftime("%H:%M:%S")
        self.log.configure(state="normal")
        self.log.insert("end", "[%s] %-4s %s\n" % (timestamp, category, text))
        self.log.see("end")
        self.log.configure(state="disabled")

    def on_close(self):
        """@brief Encerra o SerialWorker e fecha a janela."""
        self.worker.stop()
        self.destroy()


if __name__ == "__main__":
    ServoInterface().mainloop()
