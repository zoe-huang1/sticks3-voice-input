from __future__ import annotations

import time

from .config import TextInjectionConfig


def paste_text(text: str, config: TextInjectionConfig) -> None:
    try:
        import pyautogui
        import pyperclip
    except ModuleNotFoundError as exc:
        raise RuntimeError(
            "Text injection requires pyautogui and pyperclip. "
            "Run `pip install -r requirements.txt` inside receiver\\venv first."
        ) from exc

    previous_clipboard = pyperclip.paste() if config.restore_clipboard else None

    pyperclip.copy(text)
    time.sleep(config.paste_delay_ms / 1000)

    keys = [key.strip() for key in config.paste_hotkey.split("+") if key.strip()]
    if not keys:
        keys = ["ctrl", "v"]
    pyautogui.hotkey(*keys)

    if config.restore_clipboard:
        time.sleep(config.restore_delay_ms / 1000)
        pyperclip.copy(previous_clipboard or "")
