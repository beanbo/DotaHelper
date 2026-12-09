"""Application configuration, frozen-app paths, Steam auto-detection, and LAN-only discovery."""

from __future__ import annotations

import ipaddress
import json
import os
import re
import socket
import subprocess
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any

from dotenv import load_dotenv

APP_NAME = "DotaHelper"
APP_TITLE_RU = "DotaHelper — Балаган безумия"
APP_VERSION = "1.0.0"
GITHUB_REPO = "beanbo/DotaHelper"

IS_FROZEN = bool(getattr(sys, "frozen", False))
if IS_FROZEN:
    APP_DIR = Path(sys.executable).resolve().parent
    BUNDLE_DIR = Path(getattr(sys, "_MEIPASS", APP_DIR))
    USER_DATA_DIR = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / APP_NAME
else:
    APP_DIR = Path(__file__).resolve().parent.parent
    BUNDLE_DIR = APP_DIR
    USER_DATA_DIR = APP_DIR / "data"

ROOT_DIR = APP_DIR
WEB_DIR = BUNDLE_DIR / "web"
ASSETS_DIR = BUNDLE_DIR / "assets"
BUNDLED_DATA_DIR = BUNDLE_DIR / "data"
DATA_DIR = USER_DATA_DIR

# User-writable files live in %LOCALAPPDATA%\DotaHelper when installed (survives Program Files & updates!)
SETTINGS_PATH = USER_DATA_DIR / "settings.json"
RUN_STATE_PATH = USER_DATA_DIR / "run_state.json"
META_PROGRESS_PATH = USER_DATA_DIR / "meta_progress.json"
SCANS_DIR = USER_DATA_DIR / "scans"

# Read-only game DB & icons: prefer user-refreshed copy if present, else bundled pre-extracted copy
_USER_DB = USER_DATA_DIR / "dark_carnival_db.json"
_BUNDLED_DB = BUNDLED_DATA_DIR / "dark_carnival_db.json"
DB_PATH = _USER_DB if _USER_DB.exists() else _BUNDLED_DB

_USER_ICONS = USER_DATA_DIR / "icons"
_BUNDLED_ICONS = BUNDLED_DATA_DIR / "icons"
ICONS_DIR = _USER_ICONS if (_USER_ICONS.exists() and any(_USER_ICONS.iterdir())) else _BUNDLED_ICONS

# Load .env from user data dir or repo root (never bundled in public releases)
if (USER_DATA_DIR / ".env").exists():
    load_dotenv(USER_DATA_DIR / ".env")
elif (ROOT_DIR / ".env").exists():
    load_dotenv(ROOT_DIR / ".env")

DEFAULT_DOTA_PATH = r"C:\Program Files (x86)\Steam\steamapps\common\dota 2 beta"


def detect_dota_path() -> str:
    """Auto-detect Dota 2 installation across all Steam library folders via Windows Registry."""
    candidates: list[Path] = [Path(DEFAULT_DOTA_PATH)]
    if os.name == "nt":
        try:
            import winreg

            for root_hive, subkey in (
                (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam"),
            ):
                try:
                    with winreg.OpenKey(root_hive, subkey) as k:
                        sp, _ = winreg.QueryValueEx(k, "SteamPath")
                        if not sp:
                            sp, _ = winreg.QueryValueEx(k, "InstallPath")
                        if sp:
                            steam_root = Path(str(sp))
                            candidates.append(steam_root / "steamapps" / "common" / "dota 2 beta")
                            vdf = steam_root / "steamapps" / "libraryfolders.vdf"
                            if vdf.exists():
                                txt = vdf.read_text(encoding="utf-8", errors="ignore")
                                for m in re.finditer(r'"path"\s+"([^"]+)"', txt):
                                    lib = Path(m.group(1).replace("\\\\", "\\"))
                                    candidates.append(lib / "steamapps" / "common" / "dota 2 beta")
                except OSError:
                    continue
        except Exception:
            pass

    for c in candidates:
        if (c / "game" / "dota" / "pak01_dir.vpk").exists():
            return str(c)
    return DEFAULT_DOTA_PATH


@dataclass
class Settings:
    openai_api_key: str = ""
    openai_model: str = "gpt-6.2-sol"
    reasoning_effort: str = "low"  # none, low, medium, high
    scan_engine: str = "hybrid"  # hybrid (0.15s local + AI on button), local (100% offline), ai
    openai_proxy: str = ""
    host: str = "0.0.0.0"
    port: int = 8210
    hotkey: str = "F8"
    dota_path: str = DEFAULT_DOTA_PATH
    language: str = "ru"
    capture_mode: str = "auto"  # auto, dota, primary
    smart_crop: bool = True
    auto_sync_inventory: bool = True
    live_watch: bool = True
    live_interval_sec: float = 1.0
    start_minimized: bool = False
    auto_check_updates: bool = True

    @classmethod
    def load(cls) -> "Settings":
        detected_dota = detect_dota_path()
        env_defaults = cls(
            openai_api_key=os.getenv("OPENAI_API_KEY", "").strip(),
            openai_model=os.getenv("OPENAI_MODEL", "gpt-6.2-sol").strip() or "gpt-6.2-sol",
            reasoning_effort=os.getenv("OPENAI_REASONING_EFFORT", "low").strip() or "low",
            scan_engine=os.getenv("SCAN_ENGINE", "hybrid").strip() or "hybrid",
            openai_proxy=os.getenv("OPENAI_PROXY", os.getenv("HTTPS_PROXY", "")).strip(),
            host=os.getenv("HOST", "0.0.0.0").strip() or "0.0.0.0",
            port=int(os.getenv("PORT", "8210") or "8210"),
            hotkey=os.getenv("HOTKEY", "F8").strip() or "F8",
            dota_path=os.getenv("DOTA_PATH", detected_dota).strip() or detected_dota,
            language="ru",
        )
        if SETTINGS_PATH.exists():
            try:
                saved = json.loads(SETTINGS_PATH.read_text(encoding="utf-8"))
                for key, val in saved.items():
                    if hasattr(env_defaults, key) and val is not None:
                        if key == "openai_api_key" and not str(val).strip():
                            continue
                        if key == "language":
                            continue  # Russian-only focus
                        setattr(env_defaults, key, val)
            except Exception:
                pass
        # Clamp scan interval to safe range 0.5..5.0s
        try:
            env_defaults.live_interval_sec = max(0.5, min(5.0, float(env_defaults.live_interval_sec)))
        except Exception:
            env_defaults.live_interval_sec = 1.0
        return env_defaults

    def save(self) -> None:
        USER_DATA_DIR.mkdir(parents=True, exist_ok=True)
        SETTINGS_PATH.write_text(
            json.dumps(asdict(self), ensure_ascii=False, indent=2),
            encoding="utf-8",
        )

    def public_dict(self) -> dict[str, Any]:
        key = self.openai_api_key.strip()
        masked = ""
        if key:
            masked = f"{key[:5]}...{key[-4:]}" if len(key) > 12 else "***"
        return {
            "openai_api_key_set": bool(key),
            "openai_api_key_masked": masked,
            "openai_model": self.openai_model,
            "reasoning_effort": self.reasoning_effort,
            "scan_engine": self.scan_engine,
            "openai_proxy": self.openai_proxy,
            "host": self.host,
            "port": self.port,
            "hotkey": self.hotkey,
            "dota_path": self.dota_path,
            "language": "ru",
            "capture_mode": self.capture_mode,
            "smart_crop": self.smart_crop,
            "auto_sync_inventory": self.auto_sync_inventory,
            "live_watch": self.live_watch,
            "live_interval_sec": self.live_interval_sec,
            "start_minimized": self.start_minimized,
            "auto_check_updates": self.auto_check_updates,
        }


def detect_lan_addresses(port: int) -> list[dict[str, str]]:
    """Return ONLY local home Wi-Fi / LAN IPv4 URLs for phone QR pairing (no Tailscale/VPN noise)."""
    candidates: list[tuple[int, str, str]] = []
    seen: set[str] = set()

    if os.name == "nt":
        try:
            cmd = (
                "Get-NetIPAddress -AddressFamily IPv4 | "
                "Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } | "
                "Select-Object InterfaceAlias, IPAddress | ConvertTo-Json -Compress"
            )
            si = subprocess.STARTUPINFO()
            si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            out = subprocess.check_output(
                ["powershell", "-NoProfile", "-Command", cmd],
                text=True,
                timeout=4,
                stderr=subprocess.DEVNULL,
                startupinfo=si,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            ).strip()
            if out:
                rows = json.loads(out)
                if isinstance(rows, dict):
                    rows = [rows]
                for row in rows:
                    ip = str(row.get("IPAddress", "")).strip()
                    alias = str(row.get("InterfaceAlias", "")).strip()
                    if not ip or ip in seen:
                        continue
                    seen.add(ip)
                    prio = _score_interface(alias, ip)
                    if prio < 90:
                        candidates.append((prio, alias, ip))
        except Exception:
            pass

    if not candidates:
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.connect(("8.8.8.8", 80))
            ip = s.getsockname()[0]
            s.close()
            if ip and ip not in seen and _score_interface("LAN", ip) < 90:
                candidates.append((10, "Локальная сеть", ip))
        except Exception:
            pass

    candidates.sort(key=lambda x: x[0])
    result: list[dict[str, str]] = []
    for _, alias, ip in candidates[:2]:
        clean_label = "Домашняя сеть (Wi-Fi / LAN)" if ip.startswith("192.168.") else f"Локальная сеть ({alias})"
        result.append(
            {
                "label": clean_label,
                "ip": ip,
                "url": f"http://{ip}:{port}",
                "kind": "lan",
            }
        )
    result.append(
        {
            "label": "Только на этом ПК",
            "ip": "127.0.0.1",
            "url": f"http://127.0.0.1:{port}",
            "kind": "local",
        }
    )
    return result


def _score_interface(alias: str, ip: str) -> int:
    """Score strictly for real local LAN adapters; exclude Tailscale, VPNs, WSL, Hyper-V internal switches."""
    low = alias.lower()
    if any(
        skip in low
        for skip in (
            "tailscale",
            "wsl",
            "default switch",
            "ovpn",
            "openvpn",
            "xray",
            "v2ray",
            "nekoray",
            "amnezia",
            "wireguard",
            "zerotier",
            "hamachi",
            "radmin",
            "tun",
            "tap",
            "vmware",
            "virtualbox",
            "docker",
            "isolated",
            "loopback",
        )
    ):
        return 99
    try:
        addr = ipaddress.IPv4Address(ip)
    except ValueError:
        return 99
    # Exclude Tailscale/CGNAT (100.64.0.0/10) and benchmark/sing-tun (198.18.0.0/15)
    if addr in ipaddress.IPv4Network("100.64.0.0/10") or addr in ipaddress.IPv4Network("198.18.0.0/15"):
        return 99
    if ip.startswith("192.168."):
        return 1
    if addr.is_private and ("wi-fi" in low or "wifi" in low or "ethernet" in low or "беспровод" in low or "lan" in low):
        return 2
    if ip.startswith("10."):
        return 15
    if addr.is_private:
        return 30
    return 99
