"""Build the StickS3 VoiceStick ESP-IDF firmware on Windows.

Run this from the firmware directory after opening an ESP-IDF command prompt or
after running Espressif's export.bat. The script keeps normal builds
conservative: it only runs ``idf.py build`` unless an explicit option is passed.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path


PROJECT_DIR = Path(__file__).resolve().parent
IDF_PATH = Path(os.environ.get("IDF_PATH", r"C:\Espressif\frameworks\esp-idf-v5.5.4"))
IDF_TOOLS_PATH = Path(os.environ.get("IDF_TOOLS_PATH", r"C:\Espressif\tools"))
if not (IDF_TOOLS_PATH / "cmake").exists() and (IDF_TOOLS_PATH / "tools" / "cmake").exists():
    IDF_TOOLS_PATH = IDF_TOOLS_PATH / "tools"


def find_bin_dir(parent: Path, name: str) -> Path:
    base = parent / name
    if not base.is_dir():
        return base
    versions = sorted([p for p in base.iterdir() if p.is_dir()])
    if not versions:
        return base
    vdir = versions[-1]

    if (vdir / "bin").is_dir():
        return vdir / "bin"
    nested = vdir / name
    if (nested / "bin").is_dir():
        return nested / "bin"
    return vdir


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


def build_env() -> dict[str, str]:
    env = os.environ.copy()
    idf_python = Path(find_idf_python())
    env["IDF_PATH"] = str(IDF_PATH)
    env["IDF_PYTHON_ENV_PATH"] = str(idf_python.parent.parent)
    env["ESP_IDF_VERSION"] = "5.5.4"

    tool_dirs = [
        idf_python.parent,
        IDF_PATH / "components" / "espcoredump",
        IDF_PATH / "components" / "partition_table",
        IDF_PATH / "components" / "app_update",
        find_bin_dir(IDF_TOOLS_PATH, "xtensa-esp-elf"),
        find_bin_dir(IDF_TOOLS_PATH, "riscv32-esp-elf"),
        find_bin_dir(IDF_TOOLS_PATH, "esp32ulp-elf"),
        find_bin_dir(IDF_TOOLS_PATH, "openocd-esp32"),
        find_bin_dir(IDF_TOOLS_PATH, "idf-exe"),
        find_bin_dir(IDF_TOOLS_PATH, "idf-git"),
        find_bin_dir(IDF_TOOLS_PATH, "ccache"),
        find_bin_dir(IDF_TOOLS_PATH, "dfu-util"),
        find_bin_dir(IDF_TOOLS_PATH, "cmake"),
        find_bin_dir(IDF_TOOLS_PATH, "ninja"),
    ]
    env["PATH"] = ";".join(str(p) for p in tool_dirs) + ";" + env.get("PATH", "")
    return env


def idf_command() -> list[str]:
    idf_py = IDF_PATH / "tools" / "idf.py"
    if not idf_py.exists():
        print("ESP-IDF was not found.")
        print("Set IDF_PATH or run this from an ESP-IDF command prompt.")
        print(f"Looked for: {idf_py}")
        sys.exit(2)
    return [find_idf_python(), str(idf_py)]


def run(args: list[str]) -> None:
    cmd = [*idf_command(), *args]
    print(f"\n>>> {' '.join(cmd)}")
    result = subprocess.run(cmd, cwd=PROJECT_DIR, env=build_env())
    if result.returncode != 0:
        sys.exit(result.returncode)


def main() -> None:
    parser = argparse.ArgumentParser(description="Build the StickS3 VoiceStick firmware.")
    parser.add_argument(
        "--set-target",
        action="store_true",
        help="run idf.py set-target esp32s3 before building; may rewrite sdkconfig",
    )
    parser.add_argument(
        "--reconfigure",
        action="store_true",
        help="run idf.py reconfigure before building; keeps the existing sdkconfig",
    )
    args = parser.parse_args()

    print(f"Project dir: {PROJECT_DIR}")
    print(f"IDF_PATH: {IDF_PATH}")

    if args.set_target or not (PROJECT_DIR / "sdkconfig").exists():
        if not args.set_target:
            print("sdkconfig not found; initializing target esp32s3.")
        run(["set-target", "esp32s3"])
    if args.reconfigure:
        run(["reconfigure"])
    run(["build"])

    print("\nBuild completed successfully.")


if __name__ == "__main__":
    main()
