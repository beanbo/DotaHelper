"""Windows system helpers: Firewall port check & 1-click UAC open, auto-start registry, resource telemetry."""

from __future__ import annotations

import ctypes
import os
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

import psutil

from .config import APP_NAME, IS_FROZEN, ROOT_DIR

_START_TIME = time.monotonic()
_PROC = psutil.Process(os.getpid())
# Prime cpu_percent once at import
try:
    _PROC.cpu_percent(interval=None)
except Exception:
    pass

FIREWALL_RULE_PREFIX = "DotaHelper (TCP "
RUN_REG_KEY = r"Software\Microsoft\Windows\CurrentVersion\Run"


def _hidden_startupinfo() -> Any:
    if os.name != "nt":
        return None
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    return si


def _run_ps(cmd: str, timeout: float = 5.0) -> tuple[int, str]:
    try:
        res = subprocess.run(
            ["powershell", "-NoProfile", "-Command", cmd],
            capture_output=True,
            text=True,
            timeout=timeout,
            startupinfo=_hidden_startupinfo(),
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0) if os.name == "nt" else 0,
        )
        return res.returncode, (res.stdout or "").strip()
    except Exception as exc:
        return 1, str(exc)


def firewall_rule_name(port: int = 8210) -> str:
    return f"{FIREWALL_RULE_PREFIX}{int(port)})"


def get_port_status(port: int = 8210) -> dict[str, Any]:
    """Check whether Windows Firewall currently allows inbound LAN connections to TCP `port`."""
    rule_name = firewall_rule_name(port)
    if os.name != "nt":
        return {
            "port": int(port),
            "open": True,
            "rule_name": rule_name,
            "status_ru": f"Порт {port} открыт",
            "detail_ru": "Не Windows — проверка Брандмауэра не требуется.",
        }

    # Fast check: check both our named rule AND whether Windows Private Firewall is even enabled
    ps_cmd = (
        f"$p = (Get-NetFirewallProfile -Name Private -ErrorAction SilentlyContinue).Enabled; "
        f"$r = Get-NetFirewallRule -DisplayName '{rule_name}' -ErrorAction SilentlyContinue | "
        f"Where-Object {{ $_.Enabled -eq 'True' -and $_.Direction -eq 'Inbound' -and $_.Action -eq 'Allow' }}; "
        f"if (-not $p) {{ 'FW_OFF' }} elseif ($r) {{ 'RULE_OK' }} else {{ 'BLOCKED' }}"
    )
    code, out = _run_ps(ps_cmd, timeout=6.0)
    if out == "FW_OFF":
        return {
            "port": int(port),
            "open": True,
            "rule_name": rule_name,
            "status_ru": f"Порт {port} доступен",
            "detail_ru": "Брандмауэр Windows для частной сети отключён — телефон может подключаться.",
        }
    if out == "RULE_OK":
        return {
            "port": int(port),
            "open": True,
            "rule_name": rule_name,
            "status_ru": f"Порт {port} открыт для телефона",
            "detail_ru": f"Правило «{rule_name}» активно в Брандмауэре Windows.",
        }
    return {
        "port": int(port),
        "open": False,
        "rule_name": rule_name,
        "status_ru": f"Порт {port} закрыт Брандмауэром",
        "detail_ru": "Нажми «Открыть порт для телефона» — откроем доступ только в домашней сети.",
    }


def open_firewall_port_uac(port: int = 8210) -> dict[str, Any]:
    """Request standard Windows UAC elevation to add an inbound Allow rule for TCP `port` (Private/Domain only)."""
    if os.name != "nt":
        return get_port_status(port)

    port_i = int(port)
    rule_name = firewall_rule_name(port_i)
    ps_script = (
        f"Remove-NetFirewallRule -DisplayName '{rule_name}' -ErrorAction SilentlyContinue; "
        f"New-NetFirewallRule -DisplayName '{rule_name}' "
        f"-Direction Inbound -Action Allow -Protocol TCP -LocalPort {port_i} -Profile Private,Domain | Out-Null"
    )
    args = f'-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command "{ps_script}"'

    # Use ShellExecuteExW so we can wait cleanly for the elevated PowerShell process to finish
    class SHELLEXECUTEINFOW(ctypes.Structure):
        _fields_ = [
            ("cbSize", ctypes.c_uint32),
            ("fMask", ctypes.c_uint32),
            ("hwnd", ctypes.c_void_p),
            ("lpVerb", ctypes.c_wchar_p),
            ("lpFile", ctypes.c_wchar_p),
            ("lpParameters", ctypes.c_wchar_p),
            ("lpDirectory", ctypes.c_wchar_p),
            ("nShow", ctypes.c_int),
            ("hInstApp", ctypes.c_void_p),
            ("lpIDList", ctypes.c_void_p),
            ("lpClass", ctypes.c_wchar_p),
            ("hkeyClass", ctypes.c_void_p),
            ("dwHotKey", ctypes.c_uint32),
            ("hIconOrMonitor", ctypes.c_void_p),
            ("hProcess", ctypes.c_void_p),
        ]

    SEE_MASK_NOCLOSEPROCESS = 0x00000040
    SW_HIDE = 0
    sei = SHELLEXECUTEINFOW()
    sei.cbSize = ctypes.sizeof(sei)
    sei.fMask = SEE_MASK_NOCLOSEPROCESS
    sei.lpVerb = "runas"
    sei.lpFile = "powershell.exe"
    sei.lpParameters = args
    sei.nShow = SW_HIDE

    ok = ctypes.windll.shell32.ShellExecuteExW(ctypes.byref(sei))
    if not ok:
        status = get_port_status(port_i)
        status["error"] = "Запрос прав администратора отменён."
        return status

    if sei.hProcess:
        ctypes.windll.kernel32.WaitForSingleObject(sei.hProcess, 15000)
        ctypes.windll.kernel32.CloseHandle(sei.hProcess)

    return get_port_status(port_i)


def get_autostart() -> bool:
    """Return True if DotaHelper is configured in HKCU Run registry key."""
    if os.name != "nt":
        return False
    try:
        import winreg

        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_REG_KEY, 0, winreg.KEY_READ) as k:
            val, _ = winreg.QueryValueEx(k, APP_NAME)
            return bool(str(val).strip())
    except OSError:
        return False


def set_autostart(enabled: bool) -> bool:
    """Enable or disable Windows startup for current user (starts minimized to tray)."""
    if os.name != "nt":
        return False
    import winreg

    if IS_FROZEN:
        cmd = f'"{Path(sys.executable).resolve()}" --minimized'
    else:
        pyw = Path(sys.executable).resolve().with_name("pythonw.exe")
        exe = pyw if pyw.exists() else Path(sys.executable).resolve()
        cmd = f'"{exe}" -m dota_helper.desktop --minimized'

    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_REG_KEY, 0, winreg.KEY_SET_VALUE) as k:
        if enabled:
            winreg.SetValueEx(k, APP_NAME, 0, winreg.REG_SZ, cmd)
        else:
            try:
                winreg.DeleteValue(k, APP_NAME)
            except FileNotFoundError:
                pass
    return get_autostart()


def get_resource_stats() -> dict[str, Any]:
    """Return lightweight live CPU/RAM stats for the running DotaHelper process."""
    try:
        rss_mb = round(_PROC.memory_info().rss / (1024 * 1024), 1)
        # Normalize process CPU % by logical core count (matches Windows Task Manager!)
        logical_cpus = psutil.cpu_count(logical=True) or 1
        cpu_pct = round(_PROC.cpu_percent(interval=None) / logical_cpus, 2)
        threads = _PROC.num_threads()
    except Exception:
        rss_mb, cpu_pct, threads = 0.0, 0.0, 0
    return {
        "cpu_pct": cpu_pct,
        "ram_mb": rss_mb,
        "threads": threads,
        "uptime_sec": int(time.monotonic() - _START_TIME),
    }
