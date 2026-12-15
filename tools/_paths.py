"""Shared paths and Steam Dota 2 auto-detection for offline VPK extraction tools."""

from __future__ import annotations

import os
import re
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
DATA_DIR = ROOT_DIR / "data"
USER_DATA_DIR = DATA_DIR
DB_PATH = DATA_DIR / "dark_carnival_db.json"
ICONS_DIR = DATA_DIR / "icons"


def detect_dota_path() -> str:
    default = r"C:\Program Files (x86)\Steam\steamapps\common\dota 2 beta"
    cands = [Path(default)]
    if os.name == "nt":
        try:
            import winreg

            for hive, sub in (
                (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam"),
            ):
                try:
                    with winreg.OpenKey(hive, sub) as k:
                        sp = None
                        for val_name in ("SteamPath", "InstallPath"):
                            try:
                                sp, _ = winreg.QueryValueEx(k, val_name)
                                if sp:
                                    break
                            except OSError:
                                continue
                        if sp:
                            root = Path(str(sp))
                            cands.append(root / "steamapps" / "common" / "dota 2 beta")
                            vdf = root / "steamapps" / "libraryfolders.vdf"
                            if vdf.exists():
                                for m in re.finditer(r'"path"\s+"([^"]+)"', vdf.read_text(encoding="utf-8", errors="ignore")):
                                    cands.append(Path(m.group(1).replace("\\\\", "\\")) / "steamapps" / "common" / "dota 2 beta")
                except OSError:
                    continue
        except Exception:
            pass
    for c in cands:
        if (c / "game" / "dota" / "pak01_dir.vpk").exists():
            return str(c)
    return default


def configured_dota_path() -> str:
    configured = os.getenv("DOTA_PATH", "").strip()
    if configured:
        return configured
    env_file = ROOT_DIR / ".env"
    if env_file.is_file():
        for line in env_file.read_text(encoding="utf-8-sig").splitlines():
            key, sep, value = line.partition("=")
            if sep and key.strip() == "DOTA_PATH":
                cleaned = value.strip().strip('"').strip("'")
                if cleaned:
                    return cleaned
    return detect_dota_path()


DEFAULT_DOTA_PATH = configured_dota_path()
