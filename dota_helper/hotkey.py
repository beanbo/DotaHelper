"""Safe global Windows hotkey using Win32 RegisterHotKey (zero keyboard hooks, VAC-safe)."""

from __future__ import annotations

import ctypes
import logging
import os
import threading
import time
from ctypes import wintypes
from typing import Callable

log = logging.getLogger("dota_helper.hotkey")

MOD_ALT = 0x0001
MOD_CONTROL = 0x0002
MOD_SHIFT = 0x0004
MOD_WIN = 0x0008
MOD_NOREPEAT = 0x4000
WM_HOTKEY = 0x0312
WM_QUIT = 0x0012

VK_MAP: dict[str, int] = {
    **{f"F{i}": 0x6F + i for i in range(1, 13)},
    **{chr(c): c for c in range(ord("A"), ord("Z") + 1)},
    **{chr(c): c for c in range(ord("0"), ord("9") + 1)},
    "SPACE": 0x20,
    "INSERT": 0x2D,
    "DELETE": 0x2E,
    "HOME": 0x24,
    "END": 0x23,
    "PAGEUP": 0x21,
    "PAGEDOWN": 0x22,
    "PAUSE": 0x13,
    "SCROLLLOCK": 0x91,
    "NUMPAD0": 0x60,
    "NUMPAD1": 0x61,
    "NUMPAD2": 0x62,
    "NUMPAD3": 0x63,
    "NUMPAD4": 0x64,
    "NUMPAD5": 0x65,
    "NUMPAD6": 0x66,
    "NUMPAD7": 0x67,
    "NUMPAD8": 0x68,
    "NUMPAD9": 0x69,
    "TILDE": 0xC0,
    "`": 0xC0,
}


def parse_hotkey(spec: str) -> tuple[int, int]:
    """Parse hotkey spec like 'F8', 'Alt+Q', 'Ctrl+Shift+D' into (modifiers, vk)."""
    parts = [p.strip().upper() for p in spec.replace("-", "+").split("+") if p.strip()]
    if not parts:
        raise ValueError("Empty hotkey")
    mods = MOD_NOREPEAT
    vk: int | None = None
    for part in parts:
        if part in ("CTRL", "CONTROL"):
            mods |= MOD_CONTROL
        elif part == "ALT":
            mods |= MOD_ALT
        elif part == "SHIFT":
            mods |= MOD_SHIFT
        elif part in ("WIN", "SUPER"):
            mods |= MOD_WIN
        elif part in VK_MAP:
            vk = VK_MAP[part]
        else:
            raise ValueError(f"Unknown hotkey token: {part}")
    if vk is None:
        raise ValueError(f"No main key found in hotkey: {spec}")
    return mods, vk


class HotkeyManager:
    """Runs a dedicated Win32 message loop for one global hotkey."""

    HOTKEY_ID = 1

    def __init__(self, on_trigger: Callable[[], None]) -> None:
        self._on_trigger = on_trigger
        self._thread: threading.Thread | None = None
        self._thread_id: int | None = None
        self._spec: str = ""
        self._active: bool = False
        self._error: str = ""
        self._last_fire: float = 0.0
        self._lock = threading.Lock()

    @property
    def status(self) -> dict[str, object]:
        return {
            "hotkey": self._spec,
            "active": self._active,
            "error": self._error,
        }

    def start(self, spec: str) -> bool:
        with self._lock:
            self._stop_locked()
            self._spec = spec.strip()
            self._error = ""
            if os.name != "nt" or not self._spec:
                self._active = False
                return False
            try:
                mods, vk = parse_hotkey(self._spec)
            except ValueError as exc:
                self._error = str(exc)
                self._active = False
                return False

            ready = threading.Event()
            ok_holder = [False]

            def worker() -> None:
                user32 = ctypes.windll.user32
                kernel32 = ctypes.windll.kernel32
                self._thread_id = kernel32.GetCurrentThreadId()
                if not user32.RegisterHotKey(None, self.HOTKEY_ID, mods, vk):
                    err_code = kernel32.GetLastError()
                    self._error = f"Не удалось зарегистрировать {self._spec} (код {err_code}, возможно занята)"
                    log.warning(self._error)
                    ready.set()
                    return
                ok_holder[0] = True
                self._active = True
                log.info("Global hotkey registered: %s", self._spec)
                ready.set()

                msg = wintypes.MSG()
                try:
                    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
                        if msg.message == WM_HOTKEY and msg.wParam == self.HOTKEY_ID:
                            now = time.monotonic()
                            if now - self._last_fire >= 1.2:
                                self._last_fire = now
                                try:
                                    self._on_trigger()
                                except Exception:
                                    log.exception("Hotkey callback failed")
                finally:
                    user32.UnregisterHotKey(None, self.HOTKEY_ID)
                    self._active = False
                    self._thread_id = None

            self._thread = threading.Thread(target=worker, name="hotkey-listener", daemon=True)
            self._thread.start()
            ready.wait(timeout=2.0)
            return ok_holder[0]

    def stop(self) -> None:
        with self._lock:
            self._stop_locked()

    def _stop_locked(self) -> None:
        if self._thread and self._thread.is_alive() and self._thread_id:
            try:
                ctypes.windll.user32.PostThreadMessageW(self._thread_id, WM_QUIT, 0, 0)
            except Exception:
                pass
            self._thread.join(timeout=1.5)
        self._thread = None
        self._thread_id = None
        self._active = False
