"""Standalone Windows Desktop App for DotaHelper (System Tray + Native WebView2 Control Panel + Single Instance)."""

from __future__ import annotations

import argparse
import ctypes
import logging
import os
import sys
import threading
import time
import urllib.request
import webbrowser
from pathlib import Path
from typing import Any

from .config import APP_NAME, APP_TITLE_RU, APP_VERSION, ASSETS_DIR, USER_DATA_DIR, Settings

log = logging.getLogger("dota_helper.desktop")


def _setup_logging() -> None:
    """Configure file-based logging safe for PyInstaller --noconsole (where sys.stdout/stderr can be None)."""
    USER_DATA_DIR.mkdir(parents=True, exist_ok=True)
    log_file = USER_DATA_DIR / "dota_helper.log"
    handlers: list[logging.Handler] = [
        logging.FileHandler(log_file, encoding="utf-8", mode="a"),
    ]
    if sys.stderr is not None and hasattr(sys.stderr, "write"):
        handlers.append(logging.StreamHandler(sys.stderr))
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
        datefmt="%H:%M:%S",
        handlers=handlers,
        force=True,
    )
    # Suppress noisy uvicorn/httpx logs
    logging.getLogger("uvicorn.access").setLevel(logging.WARNING)
    logging.getLogger("httpx").setLevel(logging.WARNING)


def _acquire_single_instance_mutex(port: int) -> Any | None:
    """Ensure only one DotaHelper instance runs; if already running, raise its window and return None."""
    if os.name != "nt":
        return object()
    ERROR_ALREADY_EXISTS = 183
    mutex = ctypes.windll.kernel32.CreateMutexW(None, False, "Local\\DotaHelper_SingleInstance_v1")
    if ctypes.windll.kernel32.GetLastError() == ERROR_ALREADY_EXISTS:
        # Ask the running instance to pop up its desktop window
        try:
            req = urllib.request.Request(f"http://127.0.0.1:{port}/api/desktop/show", method="POST", data=b"{}")
            urllib.request.urlopen(req, timeout=2.0).read()
        except Exception:
            try:
                webbrowser.open(f"http://127.0.0.1:{port}/desktop.html")
            except Exception:
                pass
        if mutex:
            ctypes.windll.kernel32.CloseHandle(mutex)
        return None
    return mutex


def _load_tray_image():
    from PIL import Image

    for p in (ASSETS_DIR / "dota_helper.png", ASSETS_DIR / "dota_helper_512.png"):
        if p.exists():
            return Image.open(p).convert("RGBA").resize((64, 64), Image.Resampling.LANCZOS)
    return Image.new("RGBA", (64, 64), (212, 165, 74, 255))


def _set_window_icon_win32(title_substr: str) -> None:
    """Apply our crisp .ico to the WebView2 HWND taskbar & titlebar icon."""
    if os.name != "nt":
        return
    ico_path = ASSETS_DIR / "dota_helper.ico"
    if not ico_path.exists():
        return
    try:
        user32 = ctypes.windll.user32
        IMAGE_ICON = 1
        LR_LOADFROMFILE = 0x0010
        WM_SETICON = 0x0080
        hicon_big = user32.LoadImageW(None, str(ico_path), IMAGE_ICON, 48, 48, LR_LOADFROMFILE)
        hicon_small = user32.LoadImageW(None, str(ico_path), IMAGE_ICON, 16, 16, LR_LOADFROMFILE)
        if not hicon_big and not hicon_small:
            return
        # Find our HWND
        found: list[int] = []
        WNDENUMPROC = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
        my_pid = os.getpid()

        def cb(hwnd, _lp):
            pid = ctypes.c_ulong()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == my_pid:
                buf = ctypes.create_unicode_buffer(256)
                user32.GetWindowTextW(hwnd, buf, 256)
                if title_substr in buf.value:
                    found.append(hwnd)
            return True

        for _ in range(15):
            found.clear()
            user32.EnumWindows(WNDENUMPROC(cb), 0)
            if found:
                for hwnd in found:
                    if hicon_big:
                        user32.SendMessageW(hwnd, WM_SETICON, 1, hicon_big)
                    if hicon_small:
                        user32.SendMessageW(hwnd, WM_SETICON, 0, hicon_small)
                break
            time.sleep(0.2)
    except Exception as exc:
        log.debug("Set window icon skipped: %s", exc)


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=APP_TITLE_RU)
    parser.add_argument("--minimized", action="store_true", help="Запустить свёрнутым в системный трей")
    parser.add_argument("--headless", action="store_true", help="Только сервер без окна (для отладки)")
    parser.add_argument("--port", type=int, default=0, help="Переопределить порт HTTP-сервера")
    args = parser.parse_args(argv)

    _setup_logging()
    USER_DATA_DIR.mkdir(parents=True, exist_ok=True)
    # Keep Edge WebView2 profile in %LOCALAPPDATA%\DotaHelper so install dir stays clean for silent updates
    os.environ.setdefault("WEBVIEW2_USER_DATA_FOLDER", str(USER_DATA_DIR / "webview2_cache"))

    settings = Settings.load()
    if args.port and 1024 <= args.port <= 65535:
        settings.port = args.port
    start_minimized = bool(args.minimized or settings.start_minimized)

    mutex = None
    if not (args.headless and args.port):
        mutex = _acquire_single_instance_mutex(settings.port)
        if mutex is None:
            return

    log.info("Starting %s v%s (minimized=%s, port=%d)", APP_NAME, APP_VERSION, start_minimized, settings.port)

    import uvicorn
    from .server import app as fastapi_app, runtime

    if args.port and 1024 <= args.port <= 65535:
        runtime.settings.port = args.port

    # Configure uvicorn cleanly with log_config=None so --noconsole never crashes on isatty()
    uvi_config = uvicorn.Config(
        fastapi_app,
        host=settings.host,
        port=settings.port,
        log_config=None,
        log_level="warning",
        access_log=False,
        ws="websockets",
    )
    uvi_server = uvicorn.Server(uvi_config)
    uvi_server.install_signal_handlers = lambda: None  # handled by desktop lifecycle

    server_thread = threading.Thread(target=uvi_server.run, name="dotahelper-server", daemon=True)
    server_thread.start()

    # Wait briefly until local HTTP server is ready (usually ~150-350ms)
    base_url = f"http://127.0.0.1:{settings.port}"
    for _ in range(60):
        try:
            urllib.request.urlopen(f"{base_url}/api/health", timeout=0.4).read()
            break
        except Exception:
            time.sleep(0.1)

    if args.headless:
        try:
            while server_thread.is_alive():
                time.sleep(0.5)
        except KeyboardInterrupt:
            pass
        finally:
            uvi_server.should_exit = True
        return

    import pystray
    import webview

    quitting = threading.Event()
    window_holder: dict[str, Any] = {"win": None}
    tray_holder: dict[str, Any] = {"icon": None}

    def show_window(_icon=None, _item=None) -> None:
        win = window_holder.get("win")
        if win is not None:
            try:
                win.show()
                win.restore()
            except Exception as exc:
                log.debug("show_window error: %s", exc)

    def open_hud_browser(_icon=None, _item=None) -> None:
        webbrowser.open(f"{base_url}/")

    def toggle_live(_icon=None, _item=None) -> None:
        try:
            req = urllib.request.Request(f"{base_url}/api/live/toggle", method="POST", data=b"{}", headers={"Content-Type": "application/json"})
            urllib.request.urlopen(req, timeout=2.0).read()
        except Exception:
            pass

    def quit_app(_icon=None, _item=None) -> None:
        if quitting.is_set():
            return
        quitting.set()
        log.info("Shutting down DotaHelper...")
        uvi_server.should_exit = True
        try:
            if tray_holder.get("icon") is not None:
                tray_holder["icon"].stop()
        except Exception:
            pass
        try:
            if window_holder.get("win") is not None:
                window_holder["win"].destroy()
        except Exception:
            pass

    # Hook desktop callbacks into FastAPI runtime so second-instance & auto-updater can raise/quit cleanly
    runtime.on_show_desktop = show_window
    runtime.on_quit_desktop = quit_app

    # Build System Tray icon
    tray_menu = pystray.Menu(
        pystray.MenuItem("Открыть DotaHelper", show_window, default=True),
        pystray.MenuItem("Открыть Live HUD в браузере", open_hud_browser),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem("Пауза / Возобновить скан", toggle_live),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem("Выход", quit_app),
    )
    tray_icon = pystray.Icon(
        APP_NAME,
        _load_tray_image(),
        f"{APP_TITLE_RU} v{APP_VERSION}",
        tray_menu,
    )
    tray_holder["icon"] = tray_icon
    tray_icon.run_detached()

    # Create native Edge WebView2 window
    win = webview.create_window(
        title=f"{APP_TITLE_RU} v{APP_VERSION}",
        url=f"{base_url}/desktop.html",
        width=980,
        height=720,
        min_size=(760, 560),
        background_color="#0b0e14",
        hidden=start_minimized,
    )
    window_holder["win"] = win

    def on_closing() -> bool:
        if quitting.is_set():
            return True
        # Hide to System Tray on [X] instead of killing the background watcher!
        try:
            win.hide()
        except Exception:
            pass
        return False

    win.events.closing += on_closing

    def on_shown() -> None:
        threading.Thread(target=_set_window_icon_win32, args=("DotaHelper",), daemon=True).start()

    win.events.shown += on_shown

    try:
        webview.start(gui="edgechromium", debug=False)
    finally:
        quit_app()
        if os.name == "nt" and mutex:
            try:
                ctypes.windll.kernel32.CloseHandle(mutex)
            except Exception:
                pass


if __name__ == "__main__":
    main()
