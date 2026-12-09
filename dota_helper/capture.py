"""Fast, 100% VAC-safe Windows screen capture (OS-level only, zero game hooking)."""

from __future__ import annotations

import base64
import ctypes
import io
import os
import time
from ctypes import wintypes
from dataclasses import dataclass
from pathlib import Path

import mss
from PIL import Image, ImageGrab

from .config import SCANS_DIR

# Enable Per-Monitor DPI awareness so GetWindowRect matches real physical pixels
if os.name == "nt":
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)
    except Exception:
        try:
            ctypes.windll.user32.SetProcessDPIAware()
        except Exception:
            pass


@dataclass
class CaptureResult:
    jpeg_bytes: bytes
    base64_jpeg: str
    width: int
    height: int
    source: str
    saved_path: Path | None = None


def _find_dota_rect() -> dict[str, int] | None:
    """Locate the Dota 2 window rectangle via standard Win32 FindWindowW."""
    if os.name != "nt":
        return None
    try:
        user32 = ctypes.windll.user32
        hwnd = user32.FindWindowW("SDL_app", "Dota 2")
        if not hwnd:
            hwnd = user32.FindWindowW(None, "Dota 2")
        if not hwnd:
            return None
        if user32.IsIconic(hwnd) or not user32.IsWindowVisible(hwnd):
            return None
        rect = wintypes.RECT()
        if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
            return None
        w = rect.right - rect.left
        h = rect.bottom - rect.top
        if w < 320 or h < 240:
            return None
        return {"left": rect.left, "top": rect.top, "width": w, "height": h}
    except Exception:
        return None


def is_dota_running() -> bool:
    """Return True if the Dota 2 window is currently open, visible, and not minimized."""
    return _find_dota_rect() is not None


def capture_dota_frame_pil(smart_crop: bool = True) -> tuple[Image.Image, str] | None:
    """Fast in-memory capture of ONLY the Dota 2 window (no JPEG/disk I/O). Returns None if Dota 2 is closed."""
    dota_rect = _find_dota_rect()
    if not dota_rect:
        return None

    img: Image.Image | None = None
    region: dict[str, int] | None = None
    try:
        with mss.mss() as sct:
            virt = sct.monitors[0]
            left = max(virt["left"], dota_rect["left"])
            top = max(virt["top"], dota_rect["top"])
            right = min(virt["left"] + virt["width"], dota_rect["left"] + dota_rect["width"])
            bottom = min(virt["top"] + virt["height"], dota_rect["top"] + dota_rect["height"])
            if right - left < 320 or bottom - top < 240:
                return None
            region = {"left": left, "top": top, "width": right - left, "height": bottom - top}
            raw = sct.grab(region)
            img = Image.frombytes("RGB", raw.size, raw.rgb)
    except Exception:
        pass

    if img is None and region is not None:
        try:
            bbox = (
                region["left"],
                region["top"],
                region["left"] + region["width"],
                region["top"] + region["height"],
            )
            img = ImageGrab.grab(bbox=bbox, all_screens=True).convert("RGB")
        except Exception:
            return None

    if img is None:
        return None

    if smart_crop:
        img = _compact_ultrawide_dota(img)
    return img, "dota2_window"


def encode_pil_capture(
    img: Image.Image,
    source: str = "dota2_window",
    max_width: int = 1280,
    jpeg_quality: int = 82,
    save_id: str | None = None,
    smart_crop: bool = False,
) -> CaptureResult:
    """Encode an already-captured PIL RGB image to CaptureResult (optionally saving JPEG to disk)."""
    return _encode_image(
        img,
        source=source,
        max_width=max_width,
        jpeg_quality=jpeg_quality,
        save_id=save_id,
        smart_crop=smart_crop,
    )


def capture_screen(
    capture_mode: str = "auto",
    max_width: int = 1280,
    jpeg_quality: int = 82,
    save_id: str | None = None,
    smart_crop: bool = True,
) -> CaptureResult:
    """Capture Dota 2 window (if open) or primary monitor and return optimized JPEG."""
    img: Image.Image | None = None
    last_err: Exception | None = None
    region: dict[str, int] | None = None
    source = "primary_monitor"

    try:
        with mss.mss() as sct:
            if capture_mode in ("auto", "dota"):
                dota_rect = _find_dota_rect()
                if dota_rect:
                    virt = sct.monitors[0]
                    left = max(virt["left"], dota_rect["left"])
                    top = max(virt["top"], dota_rect["top"])
                    right = min(virt["left"] + virt["width"], dota_rect["left"] + dota_rect["width"])
                    bottom = min(virt["top"] + virt["height"], dota_rect["top"] + dota_rect["height"])
                    if right - left >= 320 and bottom - top >= 240:
                        region = {"left": left, "top": top, "width": right - left, "height": bottom - top}
                        source = "dota2_window"
            if region is None:
                region = sct.monitors[1] if len(sct.monitors) > 1 else sct.monitors[0]
                source = "primary_monitor"

            raw = sct.grab(region)
            img = Image.frombytes("RGB", raw.size, raw.rgb)
    except Exception as exc:
        last_err = exc

    # Fallback to Pillow ImageGrab if mss GDI BitBlt failed
    if img is None:
        try:
            bbox = None
            if region is not None:
                bbox = (
                    region["left"],
                    region["top"],
                    region["left"] + region["width"],
                    region["top"] + region["height"],
                )
            img = ImageGrab.grab(bbox=bbox, all_screens=True).convert("RGB")
        except Exception as exc:
            last_err = exc

    if img is None:
        raise RuntimeError(
            "Не удалось снять скриншот экрана Windows (возможно, экран заблокирован, открыт UAC или Dota 2 в эксклюзивном полноэкранном режиме — переключи Dota 2 в «Окно без рамки» / Borderless Window). "
            f"Детали: {last_err}"
        )

    return _encode_image(
        img,
        source=source,
        max_width=max_width,
        jpeg_quality=jpeg_quality,
        save_id=save_id,
        smart_crop=smart_crop,
    )


def process_uploaded_image(
    raw_bytes: bytes,
    max_width: int = 1280,
    jpeg_quality: int = 82,
    save_id: str | None = None,
    smart_crop: bool = True,
) -> CaptureResult:
    """Normalize an uploaded PNG/JPEG/WebP screenshot for Vision analysis."""
    img = Image.open(io.BytesIO(raw_bytes)).convert("RGB")
    return _encode_image(
        img,
        source="uploaded_image",
        max_width=max_width,
        jpeg_quality=jpeg_quality,
        save_id=save_id,
        smart_crop=smart_crop,
    )


def _compact_ultrawide_dota(img: Image.Image) -> Image.Image:
    """
    On 21:9 / 32:9 ultrawide monitors, Dota 2 renders all modals (Shop, Events, Souvenirs,
    Augment Sockets, Hero HUD, Inventory) inside the central ~70% safe region, while putting
    only 2 tiny HUD strips in the outer corners:
      - Top-left: team portraits, lives, active Tarot (x: 0..20%, y: 0..10%)
      - Bottom-right: owned Souvenirs + Gold (x: 82..100%, y: 86..100%)
    Cropping out the empty dark arena sides and neatly placing those 2 HUD strips into the
    unused corners of the cropped frame cuts ~35-45% wasted pixels AND makes shop text sharper!
    """
    w, h = img.size
    aspect = w / float(max(h, 1))
    if aspect < 1.95:
        return img

    # Center 16:9-ish safe frame covering Shop (22..75%), Sockets (47..86%), Events (24..75%), Bottom HUD (33..67%)
    c_left = int(w * 0.19)
    c_right = int(w * 0.87)
    center = img.crop((c_left, 0, c_right, h)).copy()
    cw, ch = center.size

    # Top-left HUD strip: team portraits + lives + active Tarot
    tl_w = min(int(w * 0.20), int(cw * 0.32))
    tl_h = int(h * 0.095)
    top_left = img.crop((0, 0, tl_w, tl_h))
    center.paste(top_left, (0, 0))

    # Bottom-right HUD strip: owned Souvenirs + Gold
    br_x0 = int(w * 0.815)
    br_y0 = int(h * 0.875)
    bot_right = img.crop((br_x0, br_y0, w, h))
    br_w, br_h = bot_right.size
    if br_w < cw:
        center.paste(bot_right, (cw - br_w, ch - br_h))

    return center


def _encode_image(
    img: Image.Image,
    source: str,
    max_width: int,
    jpeg_quality: int,
    save_id: str | None,
    smart_crop: bool = True,
) -> CaptureResult:
    if smart_crop:
        img = _compact_ultrawide_dota(img)

    if img.width > max_width:
        ratio = max_width / float(img.width)
        new_h = max(1, int(img.height * ratio))
        img = img.resize((max_width, new_h), Image.Resampling.LANCZOS)

    buf = io.BytesIO()
    img.save(buf, format="JPEG", quality=jpeg_quality, optimize=True)
    jpeg_bytes = buf.getvalue()
    b64 = base64.b64encode(jpeg_bytes).decode("ascii")

    saved_path: Path | None = None
    if save_id:
        SCANS_DIR.mkdir(parents=True, exist_ok=True)
        saved_path = SCANS_DIR / f"{save_id}.jpg"
        saved_path.write_bytes(jpeg_bytes)
        _prune_old_scans(max_keep=25)

    return CaptureResult(
        jpeg_bytes=jpeg_bytes,
        base64_jpeg=b64,
        width=img.width,
        height=img.height,
        source=source,
        saved_path=saved_path,
    )


def _prune_old_scans(max_keep: int = 25) -> None:
    try:
        files = sorted(SCANS_DIR.glob("*.jpg"), key=lambda p: p.stat().st_mtime, reverse=True)
        for old in files[max_keep:]:
            old.unlink(missing_ok=True)
    except Exception:
        pass
