"""FastAPI server, WebSocket hub, QR pairing, and hotkey-triggered screenshot pipeline."""

from __future__ import annotations

import asyncio
import base64
import io
import logging
import os
import secrets
import shutil
import subprocess
import time
from collections.abc import Callable
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Any

import qrcode
import qrcode.image.svg
from fastapi import FastAPI, File, Form, HTTPException, Query, UploadFile, WebSocket, WebSocketDisconnect
from fastapi.responses import FileResponse, Response
from fastapi.staticfiles import StaticFiles
from PIL import Image
from pydantic import BaseModel

from . import system_tools, updater
from .analyzer import analyze_screenshot, list_available_vision_models, suggest_ai_strategy
from .capture import (
    CaptureResult,
    capture_dota_frame_pil,
    capture_screen,
    encode_pil_capture,
    process_uploaded_image,
)
from .config import (
    APP_VERSION,
    BUNDLED_DATA_DIR,
    DATA_DIR,
    DB_PATH,
    GITHUB_REPO,
    ICONS_DIR,
    SCANS_DIR,
    USER_DATA_DIR,
    WEB_DIR,
    Settings,
    detect_lan_addresses,
)
from .draft_skills import advise_next_skill, analyze_draft
from .extract_db import extract_database
from .extract_icons import extract_all_icons
from .hotkey import HotkeyManager
from .local_advisor import build_local_advice, build_upgrade_chain
from .local_vision import LocalBitmapVision, LocalDetection
from .meta_advisor import MetaProgressStore, build_meta_tree_payload
from .recipes import GameDatabase
from .state import RunStateStore
from .strategies import get_strategies_for_hero

log = logging.getLogger("dota_helper.server")


class ConnectionHub:
    """Manages active WebSocket connections (phones + PC browser)."""

    def __init__(self) -> None:
        self._clients: set[WebSocket] = set()
        self._lock = asyncio.Lock()

    async def connect(self, ws: WebSocket) -> None:
        await ws.accept()
        async with self._lock:
            self._clients.add(ws)

    async def disconnect(self, ws: WebSocket) -> None:
        async with self._lock:
            self._clients.discard(ws)

    async def broadcast(self, event: str, payload: Any) -> None:
        message = {"event": event, "data": payload}
        async with self._lock:
            clients = list(self._clients)
        dead: list[WebSocket] = []
        for ws in clients:
            try:
                await ws.send_json(message)
            except Exception:
                dead.append(ws)
        if dead:
            async with self._lock:
                for ws in dead:
                    self._clients.discard(ws)

    @property
    def count(self) -> int:
        return len(self._clients)


class AppRuntime:
    def __init__(self) -> None:
        self.settings = Settings.load()
        if not DB_PATH.exists():
            log.info("Game database not found — extracting from Dota 2 installation...")
            extract_database(self.settings.dota_path, DB_PATH)
        self.db = GameDatabase(DB_PATH)
        self.local_vision = LocalBitmapVision(self.db)
        self.store = RunStateStore()
        self.meta_store = MetaProgressStore()
        self.hub = ConnectionHub()
        self.loop: asyncio.AbstractEventLoop | None = None
        self.scan_lock = asyncio.Lock()
        self.scanning = False
        self.dota_status: str = "waiting_dota"  # waiting_dota | in_menu | in_game
        self.live_paused: bool = False
        self.live_tick_count: int = 0
        self.last_live_pil: Image.Image | None = None
        self.last_live_sig: tuple[Any, ...] | None = None
        self.last_modal_sig: tuple[Any, ...] | None = None
        self.ai_pinned_sig: tuple[Any, ...] | None = None
        self.prev_live_souvs: set[str] = set()
        self.hotkey = HotkeyManager(on_trigger=self._on_hotkey_thread)
        # Desktop window lifecycle hooks & cached telemetry (prevents repeated PowerShell spawns)
        self.on_show_desktop: Callable[[], None] | None = None
        self.on_quit_desktop: Callable[[], None] | None = None
        self.update_info: dict[str, Any] | None = None
        self._port_cache: dict[str, Any] | None = None
        self._port_cache_ts: float = 0.0
        self._addr_cache: list[dict[str, str]] | None = None
        self._addr_cache_ts: float = 0.0

    @staticmethod
    def _modal_signature(det: LocalDetection) -> tuple[Any, ...]:
        shop_sig = tuple(
            (
                c.target_id,
                tuple((cp.item_id, cp.owned_dimmed, cp.has_discount, cp.has_curse, cp.augment_tier) for cp in c.components),
            )
            for c in det.shop_columns
        )
        souv_sig = tuple((s.kind, s.souvenir_id, s.has_curse) for s in det.souvenir_cards)
        ev_sig = tuple(e.icon_id for e in det.event_cards)
        return (det.screen_type, shop_sig, det.shop_lto_id, souv_sig, ev_sig)

    @classmethod
    def _det_signature(cls, det: LocalDetection) -> tuple[Any, ...]:
        return (
            det.hero_id,
            tuple(det.ally_ids),
            tuple(det.inventory_ids),
            tuple(det.owned_souvenir_ids),
            det.gold,
            det.lives,
            tuple(det.skill_levels),
            det.skill_point_ready,
            cls._modal_signature(det),
        )

    def _on_hotkey_thread(self) -> None:
        if self.loop and not self.loop.is_closed():
            asyncio.run_coroutine_threadsafe(self.run_live_scan(trigger="hotkey"), self.loop)

    def state_envelope(self) -> dict[str, Any]:
        st = self.store.snapshot()
        inv = st.get("inventory") or []
        hero_id = st.get("hero_id") or None
        plan = self.db.compute_wishlist_plan(
            st.get("wishlist_items") or [],
            inv,
            hero_id,
        )
        # Compute live crafting progress for the AI's 6-slot target build
        raw_tb = st.get("target_build") or []
        tb_ids = [slot["id"] for slot in raw_tb if slot.get("id")]
        tb_progress_map: dict[str, dict[str, Any]] = {}
        if tb_ids:
            tb_plan = self.db.compute_wishlist_plan(tb_ids, inv, hero_id)
            for t in tb_plan.get("targets") or []:
                tb_progress_map[t["id"]] = t
        enriched_tb = []
        for slot in raw_tb[:6]:
            sid = slot.get("id")
            prog = tb_progress_map.get(sid) if sid else None
            db_it = self.db.items.get(sid) if sid else None
            enriched_tb.append(
                {
                    **slot,
                    "cdn_image": (db_it.get("cdn_image") if db_it else None) or slot.get("cdn_image"),
                    "owned": prog["owned"] if prog else False,
                    "progress_pct": prog["progress_pct"] if prog else 0,
                    "remaining_cost": prog["remaining_cost"] if prog else slot.get("total_cost", 0),
                    "direct_steps": prog["direct_steps"] if prog else [],
                }
            )
        inv_detailed = []
        for iid in inv:
            it = self.db.items.get(iid)
            inv_detailed.append(
                {
                    "id": iid,
                    "name_ru": it["name_ru"] if it else iid,
                    "cdn_image": it.get("cdn_image") if it else None,
                }
            )
        souvs_detailed = []
        for sid in st.get("owned_souvenirs") or []:
            s = self.db.souvenirs.get(sid)
            souvs_detailed.append(
                {
                    "id": sid,
                    "name_ru": s["name_ru"] if s else sid,
                    "cdn_image": s.get("cdn_image") if s else None,
                }
            )
        draft_info = st.get("draft_analysis") or analyze_draft(self.db, hero_id, st.get("allies") or [])
        skill_info = st.get("skill_advice") or advise_next_skill(
            self.db,
            hero_id,
            st.get("skill_levels") or [],
            build_focus=draft_info.get("build_focus", "balanced"),
            skill_point_ready=bool(st.get("skill_point_ready")),
        )
        return {
            "state": st,
            "wishlist_plan": plan,
            "target_build_plan": enriched_tb,
            "inventory_detailed": inv_detailed,
            "owned_souvenirs_detailed": souvs_detailed,
            "draft_analysis": draft_info,
            "skill_advice": skill_info,
            "live": {
                "status": self.dota_status,
                "enabled": self.settings.live_watch,
                "paused": self.live_paused,
                "interval_sec": self.settings.live_interval_sec,
                "has_frame": self.last_live_pil is not None or bool((st.get("last_scan") or {}).get("scan_id")),
            },
            "scanning": self.scanning,
        }

    def _enrich_ai_result_with_local(
        self,
        result: dict[str, Any],
        det: LocalDetection | None,
        st: dict[str, Any],
    ) -> dict[str, Any]:
        """Attach upgrade_chain, draft_analysis, and skill_advice to AI Vision results too."""
        hero_id = result.get("detected_hero_id") or (det.hero_id if det else None) or st.get("hero_id") or None
        allies = list(result.get("detected_ally_ids") or (det.ally_ids if det else None) or st.get("allies") or [])
        draft_info = analyze_draft(self.db, hero_id, allies)
        skills = det.skill_levels if (det and det.skill_levels) else list(st.get("skill_levels") or [])
        pt_ready = det.skill_point_ready if det else bool(st.get("skill_point_ready"))
        skill_info = advise_next_skill(
            self.db,
            hero_id,
            skills,
            build_focus=draft_info["build_focus"],
            skill_point_ready=pt_ready,
        )
        result["draft_analysis"] = draft_info
        result["skill_advice"] = skill_info
        if skills:
            result["detected_skill_levels"] = skills
            result["skill_point_ready"] = pt_ready
        tb_ids = [s.get("id") for s in (result.get("target_build") or st.get("target_build") or []) if s.get("id")]
        pref_targets = list(st.get("wishlist_items") or []) + tb_ids
        for o in result.get("offers") or []:
            mid = o.get("matched_id")
            if mid and mid in self.db.items and not o.get("upgrade_chain"):
                o["upgrade_chain"] = build_upgrade_chain(self.db, mid, pref_targets)
        return result

    async def run_live_tick(self) -> None:
        """One 1-FPS background realtime tick: check Dota 2 window -> in-memory OpenCV -> WS push on change."""
        if not self.settings.live_watch or self.live_paused or self.scan_lock.locked():
            return

        captured = await asyncio.to_thread(capture_dota_frame_pil, self.settings.smart_crop)
        if captured is None:
            if self.dota_status != "waiting_dota":
                self.dota_status = "waiting_dota"
                self.last_live_sig = None
                self.last_modal_sig = None
                self.ai_pinned_sig = None
                self.last_live_pil = None
                await self.hub.broadcast("live_update", {"modal_opened": False, **self.state_envelope()})
            return

        pil_img, _src = captured
        self.last_live_pil = pil_img
        det = await asyncio.to_thread(self.local_vision.analyze_pil, pil_img)

        # Debounce owned souvenirs during live 1-FPS combat: require 2 consecutive ticks on gameplay frames
        raw_souvs = set(det.owned_souvenir_ids)
        if det.screen_type == "gameplay":
            det.owned_souvenir_ids = [s for s in det.owned_souvenir_ids if s in self.prev_live_souvs]
        self.prev_live_souvs = raw_souvs

        new_status = "in_game" if det.hero_id else "in_menu"
        modal_sig = self._modal_signature(det)
        full_sig = (new_status, self._det_signature(det))

        if full_sig == self.last_live_sig and new_status == self.dota_status:
            return

        prev_modal_type = self.last_modal_sig[0] if self.last_modal_sig else None
        self.dota_status = new_status
        self.last_live_sig = full_sig
        self.last_modal_sig = modal_sig
        self.live_tick_count += 1

        # If user recently tapped 🧠 AI on THIS exact modal, keep AI's advice visible until modal changes
        preserve_ai = bool(self.ai_pinned_sig is not None and modal_sig == self.ai_pinned_sig)
        if not preserve_ai:
            self.ai_pinned_sig = None

        st = self.store.snapshot()
        local_res = build_local_advice(det, None, self.db, st, f"live{self.live_tick_count}")
        self.store.record_scan(
            local_res,
            auto_sync_inventory=self.settings.auto_sync_inventory,
            is_live_tick=True,
            preserve_ai_advice=preserve_ai,
        )
        modal_opened = (
            det.screen_type in ("shop", "souvenir_choice", "augment_choice", "event_choice")
            and det.screen_type != prev_modal_type
        )
        env = self.state_envelope()
        await self.hub.broadcast("live_update", {"scan": env["state"].get("last_scan"), "modal_opened": modal_opened, **env})

    async def ask_ai_with_full_context(self, user_note: str = "") -> dict[str, Any]:
        """1-tap 🧠 AI helper: sends live Dota 2 frame + ALL realtime context + current local advice to GPT-6.2."""
        if self.scan_lock.locked():
            raise HTTPException(status_code=409, detail="ИИ уже думает, подожди пару секунд.")
        if not self.settings.openai_api_key.strip():
            raise HTTPException(status_code=400, detail="Не задан OpenAI API ключ в настройках.")

        async with self.scan_lock:
            self.scanning = True
            scan_id = secrets.token_hex(6)
            await self.hub.broadcast("scan_started", {"scan_id": scan_id, "trigger": "ask_ai", "engine": "ai"})
            try:
                st = self.store.snapshot()
                capture: CaptureResult | None = None
                det: LocalDetection | None = None

                # 1. Prefer fresh live Dota 2 capture -> cached live PIL frame -> last saved scan JPEG
                live_grab = await asyncio.to_thread(capture_dota_frame_pil, self.settings.smart_crop)
                pil_src: Image.Image | None = live_grab[0] if live_grab else self.last_live_pil

                if pil_src is not None:
                    self.last_live_pil = pil_src
                    det = await asyncio.to_thread(self.local_vision.analyze_pil, pil_src)
                    capture = await asyncio.to_thread(
                        encode_pil_capture, pil_src, "dota2_live", 1280, 82, scan_id, False
                    )
                else:
                    # Fallback to live screen capture or last saved scan image
                    last_sid = str((st.get("last_scan") or {}).get("scan_id") or "")
                    jpg_path = SCANS_DIR / f"{last_sid}.jpg" if (last_sid and last_sid.isalnum()) else None
                    if jpg_path and jpg_path.exists():
                        jpeg_bytes = jpg_path.read_bytes()
                        with Image.open(io.BytesIO(jpeg_bytes)) as im:
                            w, h = im.size
                        capture = CaptureResult(
                            jpeg_bytes=jpeg_bytes,
                            base64_jpeg=base64.b64encode(jpeg_bytes).decode("ascii"),
                            width=w,
                            height=h,
                            source="saved_scan",
                            saved_path=jpg_path,
                        )
                        det = await asyncio.to_thread(self.local_vision.analyze, capture)
                    else:
                        capture = await asyncio.to_thread(
                            capture_screen, self.settings.capture_mode, 1280, 82, scan_id, self.settings.smart_crop
                        )
                        det = await asyncio.to_thread(self.local_vision.analyze, capture)

                # Merge local ground-truth state & compose full context note for GPT-6.2
                st_for_ai = dict(st)
                local_ctx_lines: list[str] = []
                if det is not None:
                    if det.hero_id:
                        st_for_ai["hero_id"] = det.hero_id
                    if det.ally_ids:
                        st_for_ai["allies"] = list(det.ally_ids)
                    if det.inventory_ids:
                        st_for_ai["inventory"] = list(det.inventory_ids)
                    if det.owned_souvenir_ids:
                        merged_souvs = list(st_for_ai.get("owned_souvenirs") or [])
                        for sid in det.owned_souvenir_ids:
                            if sid not in merged_souvs:
                                merged_souvs.append(sid)
                        st_for_ai["owned_souvenirs"] = merged_souvs
                    if det.gold is not None:
                        st_for_ai["gold"] = det.gold
                    if det.lives is not None:
                        st_for_ai["lives"] = det.lives
                    local_preview = build_local_advice(det, capture, self.db, st_for_ai, scan_id)
                    da = local_preview.get("draft_analysis") or {}
                    sa = local_preview.get("skill_advice") or {}
                    if da.get("focus_badge"):
                        local_ctx_lines.append(f"Анализ драфта: {da['focus_badge']} ({da.get('focus_reason', '')})")
                    if det.skill_levels:
                        local_ctx_lines.append(f"Текущие уровни скиллов Q/W/E/R: {det.skill_levels}")
                    if sa.get("next_key"):
                        local_ctx_lines.append(f"Локальный совет по скиллу: качать {sa['next_key']}")
                    if local_preview.get("headline"):
                        local_ctx_lines.append(
                            f"Текущий реалтайм-алгоритм советует: «{local_preview['headline']}». "
                            "Проверь детали на скриншоте (точные тексты примочек, проклятий, NPC-событий) и дай лучший совет!"
                        )
                    self.ai_pinned_sig = self._modal_signature(det)

                combined_note = "\n".join([x for x in [user_note.strip(), *local_ctx_lines] if x])

                result = await asyncio.to_thread(
                    analyze_screenshot,
                    capture,
                    self.db,
                    st_for_ai,
                    self.settings,
                    scan_id,
                    combined_note,
                )
                result["engine"] = "ai"
                result = self._enrich_ai_result_with_local(result, det, st_for_ai)

                self.store.record_scan(result, auto_sync_inventory=self.settings.auto_sync_inventory)
                env = self.state_envelope()
                await self.hub.broadcast("scan_result", {"scan": result, **env})
                return {"scan": result, **env}
            except Exception as exc:
                log.exception("Ask AI failed")
                err_msg = str(exc)
                await self.hub.broadcast("scan_error", {"scan_id": scan_id, "error": err_msg})
                raise HTTPException(status_code=400, detail=err_msg) from exc
            finally:
                self.scanning = False

    async def run_live_scan(
        self,
        trigger: str = "button",
        user_note: str = "",
        uploaded_bytes: bytes | None = None,
        engine_override: str | None = None,
    ) -> dict[str, Any]:
        if self.scan_lock.locked():
            raise HTTPException(status_code=409, detail="Скан уже выполняется, подожди пару секунд.")

        async with self.scan_lock:
            self.scanning = True
            scan_id = secrets.token_hex(6)
            eff_engine = (engine_override or self.settings.scan_engine or "hybrid").strip().lower()
            if eff_engine not in ("hybrid", "local", "ai"):
                eff_engine = "hybrid"
            await self.hub.broadcast("scan_started", {"scan_id": scan_id, "trigger": trigger, "engine": eff_engine})
            try:
                if uploaded_bytes is not None:
                    capture = await asyncio.to_thread(
                        process_uploaded_image,
                        uploaded_bytes,
                        1280,
                        82,
                        scan_id,
                        self.settings.smart_crop,
                    )
                else:
                    capture = await asyncio.to_thread(
                        capture_screen,
                        self.settings.capture_mode,
                        1280,
                        82,
                        scan_id,
                        self.settings.smart_crop,
                    )

                st = self.store.snapshot()
                result: dict[str, Any] | None = None

                if eff_engine in ("local", "hybrid"):
                    det = await asyncio.to_thread(self.local_vision.analyze, capture)
                    local_res = build_local_advice(det, capture, self.db, st, scan_id)

                    should_escalate = (
                        eff_engine == "hybrid"
                        and bool(self.settings.openai_api_key.strip())
                        and (det.needs_ai_fallback or bool(user_note.strip()))
                    )
                    if should_escalate:
                        # Pass OpenCV ground-truth hero/inventory/gold into Vision AI for higher accuracy
                        st_for_ai = dict(st)
                        if det.hero_id:
                            st_for_ai["hero_id"] = det.hero_id
                        if det.inventory_ids:
                            st_for_ai["inventory"] = list(det.inventory_ids)
                        if det.owned_souvenir_ids:
                            merged_souvs = list(st_for_ai.get("owned_souvenirs") or [])
                            for sid in det.owned_souvenir_ids:
                                if sid not in merged_souvs:
                                    merged_souvs.append(sid)
                            st_for_ai["owned_souvenirs"] = merged_souvs
                        if det.gold is not None:
                            st_for_ai["gold"] = det.gold
                        await self.hub.broadcast(
                            "scan_started",
                            {"scan_id": scan_id, "trigger": trigger, "engine": "ai_fallback"},
                        )
                        result = await asyncio.to_thread(
                            analyze_screenshot,
                            capture,
                            self.db,
                            st_for_ai,
                            self.settings,
                            scan_id,
                            user_note,
                        )
                        result["engine"] = "ai"
                        result = self._enrich_ai_result_with_local(result, det, st_for_ai)
                    else:
                        result = local_res
                else:
                    result = await asyncio.to_thread(
                        analyze_screenshot,
                        capture,
                        self.db,
                        st,
                        self.settings,
                        scan_id,
                        user_note,
                    )
                    result["engine"] = "ai"
                    result = self._enrich_ai_result_with_local(result, None, st)

                self.store.record_scan(result, auto_sync_inventory=self.settings.auto_sync_inventory)
                env = self.state_envelope()
                await self.hub.broadcast("scan_result", {"scan": result, **env})
                return {"scan": result, **env}
            except Exception as exc:
                log.exception("Scan failed")
                err_msg = str(exc)
                await self.hub.broadcast("scan_error", {"scan_id": scan_id, "error": err_msg})
                raise HTTPException(status_code=400, detail=err_msg) from exc
            finally:
                self.scanning = False

    async def reanalyze_saved_scan_with_ai(
        self,
        scan_id: str = "",
        user_note: str = "",
    ) -> dict[str, Any]:
        if self.scan_lock.locked():
            raise HTTPException(status_code=409, detail="Скан уже выполняется, подожди пару секунд.")

        st = self.store.snapshot()
        target_id = (scan_id or "").strip() or str((st.get("last_scan") or {}).get("scan_id") or "")
        if not target_id or not target_id.isalnum():
            raise HTTPException(status_code=400, detail="Нет сохранённого скриншота для повторного анализа ИИ.")
        jpg_path = SCANS_DIR / f"{target_id}.jpg"
        if not jpg_path.exists():
            raise HTTPException(status_code=404, detail="Скриншот последнего скана не найден на диске.")

        async with self.scan_lock:
            self.scanning = True
            await self.hub.broadcast("scan_started", {"scan_id": target_id, "trigger": "reanalyze_ai", "engine": "ai"})
            try:
                jpeg_bytes = jpg_path.read_bytes()
                with Image.open(io.BytesIO(jpeg_bytes)) as im:
                    w, h = im.size
                capture = CaptureResult(
                    jpeg_bytes=jpeg_bytes,
                    base64_jpeg=base64.b64encode(jpeg_bytes).decode("ascii"),
                    width=w,
                    height=h,
                    source="saved_scan",
                    saved_path=jpg_path,
                )
                result = await asyncio.to_thread(
                    analyze_screenshot,
                    capture,
                    self.db,
                    st,
                    self.settings,
                    target_id,
                    user_note,
                )
                result["engine"] = "ai"
                result = self._enrich_ai_result_with_local(result, None, st)
                self.store.record_scan(result, auto_sync_inventory=self.settings.auto_sync_inventory)
                env = self.state_envelope()
                await self.hub.broadcast("scan_result", {"scan": result, **env})
                return {"scan": result, **env}
            except Exception as exc:
                log.exception("AI reanalyze failed")
                err_msg = str(exc)
                await self.hub.broadcast("scan_error", {"scan_id": target_id, "error": err_msg})
                raise HTTPException(status_code=400, detail=err_msg) from exc
            finally:
                self.scanning = False


runtime = AppRuntime()


def _find_adb_exe() -> str | None:
    found = shutil.which("adb")
    if found:
        return found
    local_app = os.environ.get("LOCALAPPDATA", "")
    if local_app:
        cand = Path(local_app) / "Android" / "Sdk" / "platform-tools" / "adb.exe"
        if cand.exists():
            return str(cand)
    return None


def _ensure_adb_reverse(adb_exe: str, port: int) -> None:
    try:
        out = subprocess.check_output(
            [adb_exe, "reverse", "--list"],
            text=True,
            timeout=3,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        if f"tcp:{port}" in out:
            return
        subprocess.run(
            [adb_exe, "reverse", f"tcp:{port}", f"tcp:{port}"],
            timeout=3,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
    except Exception:
        pass


async def _adb_reverse_watchdog(port: int) -> None:
    adb_exe = _find_adb_exe()
    if not adb_exe:
        return
    while True:
        await asyncio.to_thread(_ensure_adb_reverse, adb_exe, port)
        await asyncio.sleep(5.0)


async def _live_watch_loop() -> None:
    """Background realtime loop: waits for Dota 2, then scans at user-selected frequency and pushes updates."""
    while True:
        interval = max(0.5, min(5.0, float(runtime.settings.live_interval_sec or 1.0)))
        try:
            await runtime.run_live_tick()
        except Exception:
            log.exception("Live watch tick failed")
        await asyncio.sleep(interval)


async def _startup_update_check() -> None:
    await asyncio.sleep(3.5)
    if not runtime.settings.auto_check_updates:
        return
    try:
        info = await asyncio.to_thread(updater.check_for_updates, GITHUB_REPO, APP_VERSION)
        runtime.update_info = info
    except Exception as exc:
        log.debug("Background update check skipped: %s", exc)


@asynccontextmanager
async def lifespan(_app: FastAPI):
    runtime.loop = asyncio.get_running_loop()
    runtime.hotkey.start(runtime.settings.hotkey)
    adb_task = asyncio.create_task(_adb_reverse_watchdog(runtime.settings.port))
    live_task = asyncio.create_task(_live_watch_loop())
    upd_task = asyncio.create_task(_startup_update_check())
    yield
    upd_task.cancel()
    live_task.cancel()
    adb_task.cancel()
    runtime.hotkey.stop()


app = FastAPI(title="Dota 2 Dark Carnival Helper", lifespan=lifespan)


# --- Pydantic request schemas ---

class StatePatch(BaseModel):
    hero_id: str | None = None
    allies: list[str] | None = None
    difficulty: int | None = None
    strategy_id: str | None = None
    strategy_name: str | None = None
    strategy_summary: str | None = None
    strategy_notes: str | None = None
    strategy_priorities: list[str] | None = None
    wishlist_items: list[str] | None = None
    wishlist_souvenirs: list[str] | None = None
    banned_items: list[str] | None = None
    inventory: list[str] | None = None
    owned_souvenirs: list[str] | None = None
    gold: int | None = None


class ApplyStrategyRequest(BaseModel):
    hero_id: str
    strategy_id: str
    strategy_name: str
    strategy_summary: str = ""
    strategy_priorities: list[str] = []
    wishlist_items: list[str] = []
    wishlist_souvenirs: list[str] = []


class ScanRequest(BaseModel):
    user_note: str = ""
    engine: str | None = None


class ReanalyzeRequest(BaseModel):
    scan_id: str = ""
    user_note: str = ""


class AiStrategyRequest(BaseModel):
    hero_id: str
    allies: list[str] = []
    difficulty: int = 1
    goal_note: str = ""


class SettingsUpdate(BaseModel):
    openai_api_key: str | None = None
    openai_model: str | None = None
    reasoning_effort: str | None = None
    scan_engine: str | None = None
    openai_proxy: str | None = None
    hotkey: str | None = None
    dota_path: str | None = None
    language: str | None = None
    capture_mode: str | None = None
    smart_crop: bool | None = None
    auto_sync_inventory: bool | None = None
    live_watch: bool | None = None
    live_interval_sec: float | None = None
    start_minimized: bool | None = None
    auto_check_updates: bool | None = None


class AutoStartRequest(BaseModel):
    enabled: bool


class UpdateInstallRequest(BaseModel):
    download_url: str
    asset_name: str = "DotaHelperSetup.exe"


class MetaProgressRequest(BaseModel):
    unlocked_nodes: list[str] = []


class LiveToggleRequest(BaseModel):
    paused: bool | None = None


class ResetRequest(BaseModel):
    keep_hero: bool = False


# --- API Endpoints ---

@app.get("/api/health")
async def health() -> dict[str, Any]:
    return {
        "ok": True,
        "db_counts": runtime.db.meta.get("counts", {}),
        "hotkey": runtime.hotkey.status,
        "ws_clients": runtime.hub.count,
        "openai_ready": bool(runtime.settings.openai_api_key.strip()),
    }


@app.get("/api/bootstrap")
async def bootstrap() -> dict[str, Any]:
    heroes_list = [
        {
            "id": h["id"],
            "name_ru": h["name_ru"],
            "name_en": h["name_en"],
            "attribute": h["attribute"],
            "cdn_image": h["cdn_image"],
            "antiques_count": len(h.get("pool_antiques", [])),
            "items_count": len(h.get("pool_items", [])),
            "souvenirs_count": len(h.get("pool_souvenirs", [])) + len(h.get("pool_flex_souvenirs", [])),
        }
        for h in runtime.db.heroes.values()
    ]
    heroes_list.sort(key=lambda x: x["name_ru"])
    return {
        "meta": runtime.db.meta,
        "heroes": heroes_list,
        "settings": runtime.settings.public_dict(),
        "hotkey": runtime.hotkey.status,
        "addresses": detect_lan_addresses(runtime.settings.port),
        **runtime.state_envelope(),
    }


@app.get("/api/hero/{hero_id}")
async def hero_detail(hero_id: str) -> dict[str, Any]:
    hero = runtime.db.heroes.get(hero_id)
    if not hero:
        raise HTTPException(status_code=404, detail=f"Hero {hero_id} not found")

    def pack_item(iid: str) -> dict[str, Any] | None:
        it = runtime.db.items.get(iid)
        if not it:
            return None
        rec = it.get("recipe")
        recipe_components = []
        if rec and rec.get("variants"):
            for cid in rec["variants"][0]:
                c_obj = runtime.db.items.get(cid, {})
                recipe_components.append(
                    {
                        "id": cid,
                        "name_ru": c_obj.get("name_ru", cid),
                        "name_en": c_obj.get("name_en", cid),
                        "cost": c_obj.get("total_cost", c_obj.get("cost", 0)),
                    }
                )
        return {
            "id": it["id"],
            "name_ru": it["name_ru"],
            "name_en": it["name_en"],
            "total_cost": it["total_cost"],
            "recipe_cost": rec.get("recipe_cost", 0) if rec else 0,
            "recipe_components": recipe_components,
            "is_antique": it["is_antique"],
            "description_ru": it["description_ru"],
            "description_en": it["description_en"],
            "stats": it["stats"],
            "cdn_image": it["cdn_image"],
        }

    antiques = [x for iid in hero.get("pool_antiques", []) if (x := pack_item(iid))]
    items = [x for iid in hero.get("pool_items", []) if (x := pack_item(iid))]
    souvenirs_primary = [runtime.db.souvenirs[sid] for sid in hero.get("pool_souvenirs", []) if sid in runtime.db.souvenirs]
    souvenirs_flex = [runtime.db.souvenirs[sid] for sid in hero.get("pool_flex_souvenirs", []) if sid in runtime.db.souvenirs]
    strategies = get_strategies_for_hero(runtime.db, hero_id)

    return {
        "hero": hero,
        "antiques": antiques,
        "items": items,
        "souvenirs_primary": souvenirs_primary,
        "souvenirs_flex": souvenirs_flex,
        "strategies": strategies,
    }


@app.get("/api/item/{item_id}")
async def item_tree_detail(item_id: str) -> dict[str, Any]:
    st = runtime.store.snapshot()
    tree = runtime.db.get_item_tree(item_id, st.get("inventory") or [], st.get("hero_id") or None)
    if not tree:
        raise HTTPException(status_code=404, detail=f"Item {item_id} not found")
    return tree


@app.get("/api/catalog/items")
async def catalog_items(q: str = "", antiques_only: bool = False) -> list[dict[str, Any]]:
    ql = q.strip().lower()
    out = []
    for it in runtime.db.items.values():
        if antiques_only and not it["is_antique"]:
            continue
        if ql and ql not in it["name_ru"].lower() and ql not in it["name_en"].lower() and ql not in it["id"].lower():
            continue
        out.append(
            {
                "id": it["id"],
                "name_ru": it["name_ru"],
                "name_en": it["name_en"],
                "total_cost": it["total_cost"],
                "is_antique": it["is_antique"],
                "stats": it["stats"][:4],
                "description_ru": it["description_ru"][:220],
                "cdn_image": it["cdn_image"],
                "builds_into": [runtime.db.item_name(x) for x in it.get("builds_into", [])[:5]],
            }
        )
    out.sort(key=lambda x: (0 if x["is_antique"] else 1, -x["total_cost"], x["name_ru"]))
    return out[:150]


@app.get("/api/catalog/tarots")
async def catalog_tarots() -> list[dict[str, str]]:
    return list(runtime.db.tarots.values())


@app.post("/api/state")
async def update_state(patch: StatePatch) -> dict[str, Any]:
    data = patch.model_dump(exclude_none=True)
    runtime.store.update(data)
    env = runtime.state_envelope()
    await runtime.hub.broadcast("state_updated", env)
    return env


@app.post("/api/state/apply-strategy")
async def apply_strategy(req: ApplyStrategyRequest) -> dict[str, Any]:
    runtime.store.update(
        {
            "hero_id": req.hero_id,
            "strategy_id": req.strategy_id,
            "strategy_name": req.strategy_name,
            "strategy_summary": req.strategy_summary,
            "strategy_priorities": req.strategy_priorities,
            "wishlist_items": req.wishlist_items,
            "wishlist_souvenirs": req.wishlist_souvenirs,
        }
    )
    env = runtime.state_envelope()
    await runtime.hub.broadcast("state_updated", env)
    return env


@app.post("/api/state/reset")
async def reset_state(req: ResetRequest) -> dict[str, Any]:
    runtime.store.reset_run(keep_hero=req.keep_hero)
    env = runtime.state_envelope()
    await runtime.hub.broadcast("state_updated", env)
    return env


@app.post("/api/scan")
async def trigger_scan(req: ScanRequest | None = None) -> dict[str, Any]:
    note = req.user_note if req else ""
    engine = req.engine if req else None
    return await runtime.run_live_scan(trigger="button", user_note=note, engine_override=engine)


@app.post("/api/scan/reanalyze-ai")
async def reanalyze_scan_ai(req: ReanalyzeRequest | None = None) -> dict[str, Any]:
    sid = req.scan_id if req else ""
    note = req.user_note if req else ""
    return await runtime.reanalyze_saved_scan_with_ai(scan_id=sid, user_note=note)


@app.post("/api/scan/ask-ai")
async def ask_ai_context(req: ScanRequest | None = None) -> dict[str, Any]:
    note = req.user_note if req else ""
    return await runtime.ask_ai_with_full_context(user_note=note)


@app.post("/api/live/toggle")
async def toggle_live_watch(req: LiveToggleRequest | None = None) -> dict[str, Any]:
    if req and req.paused is not None:
        runtime.live_paused = req.paused
    else:
        runtime.live_paused = not runtime.live_paused
    env = runtime.state_envelope()
    await runtime.hub.broadcast("live_update", {"modal_opened": False, **env})
    return env


@app.post("/api/scan/upload")
async def upload_scan(
    file: UploadFile = File(...),
    user_note: str = Form(""),
    engine: str = Form(""),
) -> dict[str, Any]:
    raw = await file.read()
    if not raw:
        raise HTTPException(status_code=400, detail="Пустой файл изображения")
    return await runtime.run_live_scan(
        trigger="upload",
        user_note=user_note,
        uploaded_bytes=raw,
        engine_override=engine or None,
    )


@app.post("/api/strategy/ai")
async def generate_ai_strategy(req: AiStrategyRequest) -> dict[str, Any]:
    try:
        strat = await asyncio.to_thread(
            suggest_ai_strategy,
            runtime.db,
            req.hero_id,
            req.allies,
            req.difficulty,
            req.goal_note,
            runtime.settings,
        )
        return {"strategy": strat}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@app.get("/api/models")
async def get_models() -> dict[str, Any]:
    try:
        models = await asyncio.to_thread(list_available_vision_models, runtime.settings)
        return {"models": models}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@app.get("/api/settings")
async def get_settings() -> dict[str, Any]:
    return {
        "settings": runtime.settings.public_dict(),
        "hotkey": runtime.hotkey.status,
        "addresses": detect_lan_addresses(runtime.settings.port),
    }


@app.post("/api/settings")
async def update_settings(req: SettingsUpdate) -> dict[str, Any]:
    data = req.model_dump(exclude_none=True)
    old_hotkey = runtime.settings.hotkey
    for k, v in data.items():
        if k == "openai_api_key":
            # Only overwrite if non-empty (or explicit clear via '__CLEAR__')
            if v == "__CLEAR__":
                runtime.settings.openai_api_key = ""
            elif str(v).strip():
                runtime.settings.openai_api_key = str(v).strip()
        elif k == "live_interval_sec":
            try:
                runtime.settings.live_interval_sec = max(0.5, min(5.0, float(v)))
            except Exception:
                pass
        elif k == "language":
            runtime.settings.language = "ru"
        elif hasattr(runtime.settings, k):
            setattr(runtime.settings, k, v)
    runtime.settings.save()

    if runtime.settings.hotkey != old_hotkey:
        runtime.hotkey.start(runtime.settings.hotkey)

    payload = {
        "settings": runtime.settings.public_dict(),
        "hotkey": runtime.hotkey.status,
    }
    await runtime.hub.broadcast("settings_updated", payload)
    return payload


@app.post("/api/db/rebuild")
async def rebuild_db() -> dict[str, Any]:
    try:
        USER_DATA_DIR.mkdir(parents=True, exist_ok=True)
        out_db = USER_DATA_DIR / "dark_carnival_db.json"
        out_icons = USER_DATA_DIR / "icons"
        db_data = await asyncio.to_thread(extract_database, runtime.settings.dota_path, out_db)
        await asyncio.to_thread(extract_all_icons, runtime.settings.dota_path, out_db, out_icons)
        runtime.db.db_path = out_db
        runtime.db.reload()
        await asyncio.to_thread(runtime.local_vision.reload)
        return {"ok": True, "meta": db_data["meta"]}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


# --- Desktop Control Panel, Port/Autostart, GitHub Auto-Update & Strange Exchange Meta API ---

@app.get("/api/desktop/status")
async def desktop_status(refresh: bool = False) -> dict[str, Any]:
    now = time.monotonic()
    port = runtime.settings.port

    if refresh or runtime._port_cache is None or (now - runtime._port_cache_ts) > 60.0:
        runtime._port_cache = await asyncio.to_thread(system_tools.get_port_status, port)
        runtime._port_cache_ts = now

    if refresh or runtime._addr_cache is None or (now - runtime._addr_cache_ts) > 30.0:
        runtime._addr_cache = await asyncio.to_thread(detect_lan_addresses, port)
        runtime._addr_cache_ts = now

    st = runtime.store.snapshot()
    hid = st.get("hero_id") or ""
    hero_name = runtime.db.heroes[hid]["name_ru"] if hid in runtime.db.heroes else ""

    return {
        "version": APP_VERSION,
        "repo": GITHUB_REPO,
        "live": {
            "status": runtime.dota_status,
            "enabled": runtime.settings.live_watch,
            "paused": runtime.live_paused,
            "interval_sec": runtime.settings.live_interval_sec,
        },
        "hero_name": hero_name,
        "ws_clients": runtime.hub.count,
        "port_status": runtime._port_cache,
        "addresses": runtime._addr_cache,
        "autostart": system_tools.get_autostart(),
        "resources": system_tools.get_resource_stats(),
        "settings": runtime.settings.public_dict(),
        "db_meta": runtime.db.meta,
        "update_info": runtime.update_info,
    }


@app.post("/api/desktop/port/open")
async def desktop_open_port() -> dict[str, Any]:
    ps = await asyncio.to_thread(system_tools.open_firewall_port_uac, runtime.settings.port)
    runtime._port_cache = ps
    runtime._port_cache_ts = time.monotonic()
    return ps


@app.post("/api/desktop/autostart")
async def desktop_set_autostart(req: AutoStartRequest) -> dict[str, Any]:
    try:
        enabled = await asyncio.to_thread(system_tools.set_autostart, req.enabled)
        return {"enabled": enabled}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@app.post("/api/desktop/show")
async def desktop_show_window() -> dict[str, Any]:
    if runtime.on_show_desktop is not None:
        try:
            runtime.on_show_desktop()
        except Exception:
            pass
    return {"ok": True}


@app.post("/api/desktop/quit")
async def desktop_quit() -> dict[str, Any]:
    if runtime.on_quit_desktop is not None:
        asyncio.get_running_loop().call_later(0.15, runtime.on_quit_desktop)
    return {"ok": True}


@app.get("/api/update/check")
async def update_check() -> dict[str, Any]:
    info = await asyncio.to_thread(updater.check_for_updates, GITHUB_REPO, APP_VERSION)
    runtime.update_info = info
    return info


@app.post("/api/update/install")
async def update_install(req: UpdateInstallRequest) -> dict[str, Any]:
    try:
        path = await asyncio.to_thread(updater.download_and_launch_installer, req.download_url, req.asset_name)
        if runtime.on_quit_desktop is not None:
            asyncio.get_running_loop().call_later(0.8, runtime.on_quit_desktop)
        return {"ok": True, "installer": str(path)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@app.get("/api/meta/tree")
async def meta_tree() -> dict[str, Any]:
    return build_meta_tree_payload(runtime.db, runtime.meta_store)


@app.post("/api/meta/progress")
async def meta_progress_update(req: MetaProgressRequest) -> dict[str, Any]:
    runtime.meta_store.set_unlocked(req.unlocked_nodes, runtime.db)
    payload = build_meta_tree_payload(runtime.db, runtime.meta_store)
    await runtime.hub.broadcast("meta_updated", payload)
    return payload


@app.get("/api/qr.svg")
async def qr_svg(url: str = Query(..., min_length=5, max_length=256)) -> Response:
    img = qrcode.make(url, image_factory=qrcode.image.svg.SvgPathImage, box_size=10, border=2)
    buf = io.BytesIO()
    img.save(buf)
    return Response(content=buf.getvalue(), media_type="image/svg+xml")


@app.get("/scans/{scan_id}.jpg")
async def get_scan_image(scan_id: str) -> FileResponse:
    if not scan_id.isalnum():
        raise HTTPException(status_code=400, detail="Invalid scan id")
    path = SCANS_DIR / f"{scan_id}.jpg"
    if not path.exists():
        raise HTTPException(status_code=404, detail="Scan image not found")
    return FileResponse(path, media_type="image/jpeg")


@app.websocket("/ws")
async def ws_endpoint(ws: WebSocket) -> None:
    await runtime.hub.connect(ws)
    try:
        await ws.send_json({"event": "connected", "data": runtime.state_envelope()})
        while True:
            # Keep alive; accept simple ping or scan requests over WS
            msg = await ws.receive_json()
            if isinstance(msg, dict) and msg.get("action") == "ping":
                await ws.send_json({"event": "pong", "data": {}})
    except WebSocketDisconnect:
        pass
    except Exception:
        pass
    finally:
        await runtime.hub.disconnect(ws)


# Serve locally extracted Dota 2 PNG icons at /icons/... (user-refreshed overrides bundled)
@app.get("/icons/{file_path:path}")
async def serve_icon(file_path: str) -> FileResponse:
    rel = Path(file_path)
    if rel.is_absolute() or ".." in rel.parts:
        raise HTTPException(status_code=400, detail="Invalid icon path")
    for base in (USER_DATA_DIR / "icons", BUNDLED_DATA_DIR / "icons", ICONS_DIR):
        cand = base / rel
        if cand.is_file():
            return FileResponse(cand, media_type="image/png", headers={"Cache-Control": "public, max-age=86400"})
    raise HTTPException(status_code=404, detail="Icon not found")

# Serve Mobile-First PWA from web/
if WEB_DIR.exists():
    app.mount("/", StaticFiles(directory=str(WEB_DIR), html=True), name="web")
