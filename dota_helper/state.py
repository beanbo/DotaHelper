"""Active Dark Carnival run state management with JSON persistence."""

from __future__ import annotations

import json
import threading
from dataclasses import asdict, dataclass, field
from datetime import datetime, timezone
from typing import Any

from .config import DATA_DIR, RUN_STATE_PATH

PVE_HARD_BANNED = {
    "item_black_king_bar",
    "item_blink",
    "item_swift_blink",
    "item_overwhelming_blink",
    "item_arcane_blink",
}


@dataclass
class RunState:
    hero_id: str = ""
    allies: list[str] = field(default_factory=list)
    difficulty: int = 1
    strategy_id: str = ""
    strategy_name: str = ""
    strategy_summary: str = ""
    strategy_notes: str = ""
    strategy_priorities: list[str] = field(default_factory=list)
    wishlist_items: list[str] = field(default_factory=list)
    wishlist_souvenirs: list[str] = field(default_factory=list)
    banned_items: list[str] = field(default_factory=list)
    inventory: list[str] = field(default_factory=list)
    owned_souvenirs: list[str] = field(default_factory=list)
    gold: int | None = None
    lives: int | None = None
    skill_levels: list[int] = field(default_factory=list)
    skill_point_ready: bool = False
    draft_analysis: dict[str, Any] = field(default_factory=dict)
    skill_advice: dict[str, Any] | None = None
    stage: str = ""
    active_tarot: str = ""
    long_term_plan: str = ""
    suggested_antiques: list[str] = field(default_factory=list)
    target_build: list[dict[str, Any]] = field(default_factory=list)
    target_souvenirs: list[str] = field(default_factory=list)
    last_scan: dict[str, Any] | None = None
    scan_history: list[dict[str, Any]] = field(default_factory=list)
    updated_at: str = ""

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


class RunStateStore:
    def __init__(self) -> None:
        self._lock = threading.RLock()
        self.state = self._load()

    def _load(self) -> RunState:
        if RUN_STATE_PATH.exists():
            try:
                raw = json.loads(RUN_STATE_PATH.read_text(encoding="utf-8"))
                valid = {k: v for k, v in raw.items() if k in RunState.__dataclass_fields__}
                st = RunState(**valid)
                # Sanitize stale trash items (BKB/Blinks) and old souvenir corruption (>6)
                st.wishlist_items = [x for x in st.wishlist_items if x not in PVE_HARD_BANNED]
                st.target_build = [s for s in st.target_build if s.get("id") not in PVE_HARD_BANNED]
                if len(st.owned_souvenirs) > 6:
                    st.owned_souvenirs = []
                return st
            except Exception:
                pass
        return RunState()

    def _save(self) -> None:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        self.state.updated_at = datetime.now(timezone.utc).isoformat()
        RUN_STATE_PATH.write_text(
            json.dumps(self.state.to_dict(), ensure_ascii=False, indent=2),
            encoding="utf-8",
        )

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            return self.state.to_dict()

    def update(self, patch: dict[str, Any]) -> dict[str, Any]:
        with self._lock:
            for key, val in patch.items():
                if hasattr(self.state, key) and key not in ("last_scan", "scan_history", "updated_at"):
                    setattr(self.state, key, val)
            self._save()
            return self.state.to_dict()

    def reset_run(self, keep_hero: bool = False) -> dict[str, Any]:
        with self._lock:
            hero_id = self.state.hero_id if keep_hero else ""
            self.state = RunState(hero_id=hero_id)
            self._save()
            return self.state.to_dict()

    def record_scan(
        self,
        scan_result: dict[str, Any],
        auto_sync_inventory: bool = True,
        is_live_tick: bool = False,
        preserve_ai_advice: bool = False,
    ) -> dict[str, Any]:
        with self._lock:
            detected_hero = scan_result.get("detected_hero_id")
            detected_allies = scan_result.get("detected_ally_ids") or []
            detected_inv = scan_result.get("detected_inventory_ids") or []
            detected_skills = scan_result.get("detected_skill_levels") or []

            # Auto-reset transient match state when a new match starts (different hero OR same hero restarted!)
            prev_skill_sum = sum(self.state.skill_levels) if self.state.skill_levels else 0
            new_skill_sum = sum(detected_skills) if len(detected_skills) >= 4 else None
            hero_changed = bool(detected_hero and self.state.hero_id and detected_hero != self.state.hero_id)
            skills_reset = bool(new_skill_sum is not None and prev_skill_sum >= 6 and 1 <= new_skill_sum <= 3)
            party_changed = bool(
                len(detected_allies) >= 2
                and len(self.state.allies) >= 2
                and set(detected_allies).isdisjoint(set(self.state.allies))
            )
            inv_reset = bool(
                len(self.state.inventory) >= 3
                and len(detected_inv) <= 1
                and new_skill_sum is not None
                and new_skill_sum <= 4
            )
            if auto_sync_inventory and (hero_changed or skills_reset or party_changed or inv_reset):
                self.state.hero_id = detected_hero or self.state.hero_id
                self.state.allies = list(detected_allies)[:3]
                self.state.inventory = []
                self.state.owned_souvenirs = []
                self.state.skill_levels = []
                self.state.target_build = []
                self.state.banned_items = []
                self.state.wishlist_items = []
                self.state.wishlist_souvenirs = []
                self.state.strategy_id = ""
                self.state.strategy_name = ""
                self.state.stage = ""

            if not preserve_ai_advice:
                self.state.last_scan = scan_result

            if not is_live_tick:
                hist_entry = {
                    "scan_id": scan_result.get("scan_id"),
                    "created_at": scan_result.get("created_at"),
                    "screen_type": scan_result.get("screen_type"),
                    "headline": scan_result.get("headline"),
                    "image_url": scan_result.get("image_url"),
                    "top_pick": scan_result.get("top_pick"),
                }
                self.state.scan_history = [hist_entry, *self.state.scan_history[:9]]

            if auto_sync_inventory:
                if detected_inv:
                    self.state.inventory = list(detected_inv)
                detected_souvs = scan_result.get("detected_souvenir_ids") or []
                if detected_souvs:
                    merged = list(self.state.owned_souvenirs)
                    for sid in detected_souvs:
                        if sid not in merged and len(merged) < 6:
                            merged.append(sid)
                    self.state.owned_souvenirs = merged[:6]
                detected_gold = scan_result.get("detected_gold")
                if isinstance(detected_gold, int) and detected_gold >= 0:
                    self.state.gold = detected_gold
                detected_lives = scan_result.get("detected_lives")
                if isinstance(detected_lives, int) and detected_lives >= 0:
                    self.state.lives = detected_lives
                stage_info = (scan_result.get("stage_info") or "").strip()
                if stage_info and not is_live_tick:
                    self.state.stage = stage_info
                if detected_allies and (len(detected_allies) >= len(self.state.allies) or not self.state.allies):
                    self.state.allies = list(detected_allies)[:3]
                if detected_hero and not self.state.hero_id:
                    self.state.hero_id = detected_hero
                if len(detected_skills) >= 4:
                    self.state.skill_levels = list(detected_skills[:4])
                if "skill_point_ready" in scan_result:
                    self.state.skill_point_ready = bool(scan_result["skill_point_ready"])

            if scan_result.get("draft_analysis"):
                self.state.draft_analysis = scan_result["draft_analysis"]
            if scan_result.get("skill_advice") is not None:
                self.state.skill_advice = scan_result["skill_advice"]

            if not preserve_ai_advice:
                new_plan = (scan_result.get("long_term_plan") or "").strip()
                if new_plan:
                    self.state.long_term_plan = new_plan
                rec_antiques = scan_result.get("recommended_antique_ids") or []
                if rec_antiques:
                    self.state.suggested_antiques = list(rec_antiques)[:4]
                t_build = scan_result.get("target_build") or []
                if t_build:
                    self.state.target_build = list(t_build)[:6]
                t_souvs = scan_result.get("target_souvenirs") or []
                if t_souvs:
                    self.state.target_souvenirs = list(t_souvs)[:4]

            # Save to disk on manual/AI scans, and on meaningful live changes (not every idle tick)
            self._save()
            return self.state.to_dict()
