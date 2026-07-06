from __future__ import annotations

from dataclasses import dataclass, replace
from pathlib import Path
import queue
import tempfile
import threading
import tkinter as tk
from tkinter import ttk
from typing import Literal

from .asr import create_asr_client
from .audio import read_audio_file
from .ble_audio import record_opus_ogg_sync
from .config import load_config
from .text_injection import paste_text
from .transcript import postprocess_transcript


UiMessageKind = Literal["status", "transcript", "error", "stopped"]

PROVIDER_LABELS = {
    "mock": "Mock",
    "openai": "OpenAI",
    "aliyun_paraformer": "Alibaba Paraformer",
    "volcengine": "Volcengine",
}
PROVIDER_BY_LABEL = {label: value for value, label in PROVIDER_LABELS.items()}
PROVIDER_ORDER = ["mock", "openai", "aliyun_paraformer", "volcengine"]


@dataclass(frozen=True)
class UiMessage:
    kind: UiMessageKind
    text: str


@dataclass(frozen=True)
class ReceiverUiOptions:
    config_path: str
    provider: str
    device_name: str
    address: str
    timeout_seconds: float
    duration_seconds: float


class VoiceStickApp:
    def __init__(self, options: ReceiverUiOptions) -> None:
        self.options = options
        self.config = load_config(options.config_path)

        self.root = tk.Tk()
        self.root.title("VoiceStick")
        self.root.geometry("760x620")
        self.root.minsize(720, 580)
        self.root.configure(bg="#f3f3f3")

        self.messages: queue.Queue[UiMessage] = queue.Queue()
        self.stop_event = threading.Event()
        self.worker: threading.Thread | None = None
        self.running = False
        self.history: list[str] = []
        self.selected_provider = options.provider or self.config.asr.provider
        self.strip_final_period = tk.BooleanVar(value=self.config.transcript.strip_final_period)

        self.images: dict[str, tk.PhotoImage] = {}
        self._load_images()
        self._build()
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self.root.after(80, self._poll_messages)

    def run(self) -> None:
        self.root.mainloop()

    def _load_images(self) -> None:
        asset_dir = Path(__file__).with_name("assets")
        for name in ("mic_white", "copy", "settings"):
            path = asset_dir / f"{name}.png"
            if path.exists():
                self.images[name] = tk.PhotoImage(file=str(path))

    def _build(self) -> None:
        self.style = ttk.Style(self.root)
        self.style.configure("App.TFrame", background="#f3f3f3")
        self.style.configure("Card.TFrame", background="#ffffff", relief="solid", borderwidth=1)
        self.style.configure("Title.TLabel", background="#f3f3f3", foreground="#1f1f1f", font=("Microsoft YaHei UI", 24, "bold"))
        self.style.configure("Body.TLabel", background="#f3f3f3", foreground="#616161", font=("Microsoft YaHei UI", 10))
        self.style.configure("CardTitle.TLabel", background="#ffffff", foreground="#1f1f1f", font=("Microsoft YaHei UI", 11, "bold"))
        self.style.configure("CardBody.TLabel", background="#ffffff", foreground="#616161", font=("Microsoft YaHei UI", 9))
        self.style.configure("HistoryMeta.TLabel", background="#ffffff", foreground="#777777", font=("Microsoft YaHei UI", 9))
        self.style.configure("HistoryText.TLabel", background="#fbfbfb", foreground="#1f1f1f", font=("Microsoft YaHei UI", 10))
        self.style.configure("HistoryTextMuted.TLabel", background="#ffffff", foreground="#6f6f6f", font=("Microsoft YaHei UI", 10))
        self.style.configure("Tool.TButton", padding=(7, 6))
        self.style.configure("Settings.TButton", padding=(8, 8))
        self.style.configure("TCheckbutton", background="#ffffff", font=("Microsoft YaHei UI", 10))
        self.style.configure("TCombobox", padding=(8, 6))

        self.root.columnconfigure(0, weight=1)
        self.root.rowconfigure(0, weight=1)

        self.main = ttk.Frame(self.root, style="App.TFrame", padding=(42, 28, 42, 24))
        self.main.grid(row=0, column=0, sticky="nsew")
        self.main.columnconfigure(0, weight=1)

        self._build_header()
        self._build_control_card()
        self._build_history_card()
        self._build_settings_card()

    def _build_header(self) -> None:
        header = ttk.Frame(self.main, style="App.TFrame")
        header.grid(row=0, column=0, sticky="ew")
        header.columnconfigure(0, weight=1)

        ttk.Label(header, text="Voice Input", style="Title.TLabel").grid(row=0, column=0, sticky="w")
        ttk.Label(
            header,
            text="Hold the StickS3 front button to speak. Release to paste at the cursor.",
            style="Body.TLabel",
        ).grid(row=1, column=0, sticky="w", pady=(4, 0))

        self.status_badge = tk.Canvas(header, width=96, height=32, bg="#f3f3f3", highlightthickness=0, bd=0)
        self.status_badge.grid(row=0, column=1, rowspan=2, sticky="ne", padx=(16, 0), pady=(2, 0))
        self._draw_status_badge("Ready", "#0067c0")

    def _build_control_card(self) -> None:
        card = ttk.Frame(self.main, style="Card.TFrame", padding=(24, 24, 28, 24))
        card.grid(row=1, column=0, sticky="ew", pady=(18, 0))
        card.columnconfigure(0, weight=1)

        ttk.Label(card, text="Receiver Control", style="CardTitle.TLabel").grid(row=0, column=0, sticky="w")
        ttk.Label(
            card,
            text="Run in the background, record while held, then transcribe and paste.",
            style="CardBody.TLabel",
        ).grid(row=1, column=0, sticky="w", pady=(16, 0))

        self.start_button = tk.Button(
            card,
            text="Start",
            image=self.images.get("mic_white"),
            compound="left",
            bg="#0067c0",
            fg="#ffffff",
            activebackground="#005a9e",
            activeforeground="#ffffff",
            bd=0,
            cursor="hand2",
            font=("Segoe UI", 12, "bold"),
            padx=18,
            pady=9,
            command=self._toggle,
        )
        self.start_button.grid(row=0, column=1, rowspan=2, sticky="e", padx=(24, 0))

    def _build_history_card(self) -> None:
        self.history_card = ttk.Frame(self.main, style="Card.TFrame", padding=(24, 22, 24, 22))
        self.history_card.grid(row=2, column=0, sticky="ew", pady=(24, 0))
        self.history_card.columnconfigure(0, weight=1)

        heading = ttk.Frame(self.history_card, style="Card.TFrame")
        heading.grid(row=0, column=0, sticky="ew")
        # Same row, same sticky, same pady: this fixes the baseline mismatch.
        ttk.Label(heading, text="Recent Transcripts", style="CardTitle.TLabel").grid(row=0, column=0, sticky="w")
        ttk.Label(heading, text="Latest 2", style="HistoryMeta.TLabel").grid(row=0, column=1, sticky="w", padx=(18, 0))

        self.history_rows_frame = ttk.Frame(self.history_card, style="Card.TFrame")
        self.history_rows_frame.grid(row=1, column=0, sticky="ew", pady=(14, 0))
        self.history_rows_frame.columnconfigure(0, weight=1)
        self._render_history()

    def _build_settings_card(self) -> None:
        card = ttk.Frame(self.main, style="Card.TFrame", padding=(24, 20, 24, 20))
        card.grid(row=3, column=0, sticky="ew", pady=(24, 0))
        card.columnconfigure(1, weight=0)
        card.columnconfigure(5, weight=1)

        ttk.Label(card, text="ASR Settings", style="CardTitle.TLabel").grid(row=0, column=0, columnspan=6, sticky="w")
        ttk.Label(card, text="ASR", style="CardTitle.TLabel", font=("Segoe UI", 10)).grid(row=1, column=0, sticky="w", pady=(16, 0))

        self.provider_var = tk.StringVar(value=PROVIDER_LABELS.get(self.selected_provider, self.selected_provider))
        self.provider_combo = ttk.Combobox(
            card,
            textvariable=self.provider_var,
            values=[PROVIDER_LABELS[item] for item in PROVIDER_ORDER],
            state="readonly",
            width=24,
            font=("Segoe UI", 10),
        )
        self.provider_combo.grid(row=1, column=1, sticky="w", padx=(14, 34), pady=(16, 0), ipady=4)
        self.provider_combo.bind("<<ComboboxSelected>>", self._on_provider_selected)

        ttk.Checkbutton(
            card,
            text="Strip final period",
            variable=self.strip_final_period,
        ).grid(row=1, column=2, sticky="w", pady=(16, 0))

        self.settings_button = ttk.Button(
            card,
            image=self.images.get("settings"),
            style="Settings.TButton",
            command=lambda: self._set_status("Ready"),
        )
        self.settings_button.grid(row=1, column=6, sticky="e", pady=(16, 0))

    def _render_history(self) -> None:
        for child in self.history_rows_frame.winfo_children():
            child.destroy()

        rows = self.history[:2]
        for index in range(2):
            text = _trim_for_display(rows[index], limit=42) if index < len(rows) else ""
            row = ttk.Frame(
                self.history_rows_frame,
                style="Card.TFrame",
                padding=(18, 10, 14, 10),
            )
            row.grid(row=index, column=0, sticky="ew", pady=(0 if index == 0 else 10, 0))
            row.columnconfigure(0, weight=1)

            label_style = "HistoryText.TLabel" if index == 0 else "HistoryTextMuted.TLabel"
            ttk.Label(
                row,
                text=text,
                style=label_style,
                anchor="w",
            ).grid(row=0, column=0, sticky="ew")

            button = ttk.Button(
                row,
                image=self.images.get("copy"),
                style="Tool.TButton",
                command=lambda row_index=index: self._copy_history(row_index),
            )
            button.grid(row=0, column=1, sticky="e", padx=(12, 0))
            if not text:
                button.state(["disabled"])

    def _draw_status_badge(self, text: str, color: str) -> None:
        self.status_badge.delete("all")
        self.status_badge.create_rectangle(0, 0, 96, 32, fill="#eaf4ff", outline="#c7def7", width=1)
        self.status_badge.create_oval(15, 12, 25, 22, fill=color, outline="")
        self.status_badge.create_text(58, 17, text=text, fill=color, font=("Segoe UI", 10), anchor="center")

    def _toggle(self) -> None:
        if self.running:
            self._stop()
        else:
            self._start()

    def _start(self) -> None:
        if self.worker is not None and self.worker.is_alive():
            return

        self.running = True
        self.stop_event.clear()
        self.start_button.configure(text="Stop")
        self._set_status("Starting...")
        self.worker = threading.Thread(target=self._worker_loop, daemon=True)
        self.worker.start()

    def _stop(self) -> None:
        self.stop_event.set()
        self.running = False
        self.start_button.configure(text="Start")
        self._set_status("Stopping...")

    def _worker_loop(self) -> None:
        try:
            config = load_config(self.options.config_path)
            device_name = self.options.device_name or config.receiver.device_name

            while not self.stop_event.is_set():
                provider = self.selected_provider or config.asr.provider
                output_path = _new_temp_ogg_path()
                try:
                    self.messages.put(UiMessage("status", "Connecting..."))
                    record_result = record_opus_ogg_sync(
                        output_path,
                        device_name=device_name,
                        timeout_seconds=self.options.timeout_seconds,
                        address=self.options.address,
                        duration_seconds=self.options.duration_seconds,
                        stop_on_release=True,
                        on_ready=lambda: self.messages.put(UiMessage("status", "Ready")),
                        cancel_event=self.stop_event,
                    )
                    if self.stop_event.is_set():
                        break

                    self.messages.put(UiMessage("status", "Transcribing..."))
                    audio = read_audio_file(record_result.path)
                    client = create_asr_client(provider, config)
                    transcript_config = replace(
                        config.transcript,
                        strip_final_period=self.strip_final_period.get(),
                    )
                    text = postprocess_transcript(
                        client.transcribe(audio),
                        transcript_config,
                    )
                    if not text:
                        raise RuntimeError("ASR returned empty text.")
                    if self.stop_event.is_set():
                        break

                    paste_text(text, config.text_injection)
                    self.messages.put(UiMessage("transcript", text))
                except RuntimeError as exc:
                    if self.stop_event.is_set() or str(exc) == "Recording cancelled.":
                        break
                    self.messages.put(UiMessage("error", str(exc)))
                    self.stop_event.wait(1.5)
                except Exception as exc:
                    if self.stop_event.is_set():
                        break
                    self.messages.put(UiMessage("error", str(exc)))
                    self.stop_event.wait(1.5)
                finally:
                    output_path.unlink(missing_ok=True)

            self.messages.put(UiMessage("stopped", "Idle"))
        except Exception as exc:
            self.messages.put(UiMessage("error", str(exc)))
            self.messages.put(UiMessage("stopped", "Idle"))

    def _poll_messages(self) -> None:
        while True:
            try:
                message = self.messages.get_nowait()
            except queue.Empty:
                break
            self._apply_message(message)
        self.root.after(80, self._poll_messages)

    def _apply_message(self, message: UiMessage) -> None:
        if message.kind == "status":
            self._set_status(message.text)
        elif message.kind == "transcript":
            self._set_status("Ready")
            self.history.insert(0, message.text)
            del self.history[2:]
            self._render_history()
        elif message.kind == "error":
            self._set_status("Error")
            self.history.insert(0, _trim_for_display(message.text, limit=96))
            del self.history[2:]
            self._render_history()
        elif message.kind == "stopped":
            self.running = False
            self.start_button.configure(text="Start")
            self._set_status("Ready")

    def _set_status(self, text: str) -> None:
        display = {
            "Idle": "Ready",
            "Starting...": "Starting",
            "Connecting...": "Connecting",
            "Transcribing...": "Working",
            "Stopping...": "Stopping",
            "Error": "Error",
        }.get(text, text)
        color = "#d13438" if display == "Error" else "#0067c0"
        self._draw_status_badge(display, color)

    def _on_provider_selected(self, _event: tk.Event) -> None:
        self.selected_provider = PROVIDER_BY_LABEL.get(
            self.provider_var.get(),
            self.config.asr.provider,
        )

    def _copy_history(self, index: int) -> None:
        if index >= len(self.history):
            return
        text = self.history[index]
        try:
            import pyperclip

            pyperclip.copy(text)
        except ModuleNotFoundError:
            self.root.clipboard_clear()
            self.root.clipboard_append(text)
        self._set_status("Copied")

    def _on_close(self) -> None:
        self.stop_event.set()
        self.root.destroy()


def run_app(
    *,
    config_path: str = "config.toml",
    provider: str = "",
    device_name: str = "",
    address: str = "",
    timeout_seconds: float = 8.0,
    duration_seconds: float = 3600.0,
) -> None:
    app = VoiceStickApp(
        ReceiverUiOptions(
            config_path=config_path,
            provider=provider,
            device_name=device_name,
            address=address,
            timeout_seconds=timeout_seconds,
            duration_seconds=duration_seconds,
        )
    )
    app.run()


def _new_temp_ogg_path() -> Path:
    temp_file = tempfile.NamedTemporaryFile(suffix=".ogg", delete=False)
    path = Path(temp_file.name)
    temp_file.close()
    return path


def _trim_for_display(text: str, limit: int = 96) -> str:
    clean = " ".join(text.split())
    if len(clean) <= limit:
        return clean
    return clean[: limit - 1] + "..."
