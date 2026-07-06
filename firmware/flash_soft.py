"""Flash the StickS3 VoiceStick firmware with ESP-IDF generated flash settings.

Build first with ``python build.py``. The script reads build/flasher_args.json
so flash mode, size, and frequency stay aligned with the ESP-IDF build output.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path


PROJECT_DIR = Path(__file__).resolve().parent
BUILD_DIR = PROJECT_DIR / "build"
IDF_PATH = Path(os.environ.get("IDF_PATH", r"C:\Espressif\frameworks\esp-idf-v5.5.4"))


def find_idf_python() -> str:
    env_path = os.environ.get("IDF_PYTHON_ENV_PATH")
    if env_path:
        candidate = Path(env_path) / "Scripts" / "python.exe"
        if candidate.exists():
            return str(candidate)

    python_env_root = Path(r"C:\Espressif\python_env")
    if python_env_root.exists():
        candidates = sorted(python_env_root.glob("idf5.5_py*_env/Scripts/python.exe"))
        if candidates:
            return str(candidates[-1])

    return sys.executable


def main() -> None:
    if len(sys.argv) < 2:
        print("Usage: python flash_soft.py COMx")
        print("Example: python flash_soft.py COM6")
        sys.exit(2)

    port = sys.argv[1]
    esptool_py = IDF_PATH / "components" / "esptool_py" / "esptool" / "esptool.py"
    flasher_args = BUILD_DIR / "flasher_args.json"

    if not esptool_py.exists():
        print("esptool.py was not found.")
        print("Set IDF_PATH or run this from an ESP-IDF command prompt.")
        print(f"Looked for: {esptool_py}")
        sys.exit(2)
    if not flasher_args.exists():
        print("Missing build/flasher_args.json. Run `python build.py` first.")
        sys.exit(2)

    with flasher_args.open("r", encoding="utf-8") as f:
        flash_cfg = json.load(f)

    write_flash_args = flash_cfg.get("write_flash_args", [])
    flash_files = flash_cfg.get("flash_files", {})

    def artifact_path(offset: str) -> str:
        rel = flash_files[offset].replace("/", os.sep)
        return str(BUILD_DIR / rel)

    cmd = [
        find_idf_python(),
        str(esptool_py),
        "--chip",
        "esp32s3",
        "--port",
        port,
        "--baud",
        "460800",
        "--before",
        "default_reset",
        "--after",
        "no_reset",
        "write_flash",
        *write_flash_args,
        "0x0",
        artifact_path("0x0"),
        "0x8000",
        artifact_path("0x8000"),
        "0x10000",
        artifact_path("0x10000"),
    ]

    print("=== Flashing via esptool ===")
    print(" ".join(cmd))
    result = subprocess.run(cmd, cwd=PROJECT_DIR)
    if result.returncode != 0:
        sys.exit(result.returncode)

    print("\nFlash completed. If the board stays in download mode, power-cycle it manually.")


if __name__ == "__main__":
    main()
