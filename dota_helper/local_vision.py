"""Fast local bitmap & color-signature recognizer for Dota 2 Dark Carnival (Midway of Madness).

Runs purely on CPU via OpenCV + NumPy normalized cross-correlation against official Valve
PNG icons extracted into data/icons/. Typical end-to-end runtime: ~100-180 ms, zero API calls.
"""

from __future__ import annotations

import io
import logging
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import cv2
import numpy as np
from PIL import Image

from .capture import CaptureResult, _compact_ultrawide_dota
from .config import ICONS_DIR
from .recipes import GameDatabase

log = logging.getLogger("dota_helper.local_vision")

GOLD_ATLAS_PATH = ICONS_DIR / "gold_digits.npz"

# Exclude non-buyable flat-grey neutral items that look like empty slots
IGNORE_INV_ITEMS = {"item_stonework_pendant", "item_dc_unknown_antique"}


@dataclass
class DetectedShopComponent:
    item_id: str
    score: float
    y: int
    owned_dimmed: bool = False
    has_discount: bool = False
    has_augment: bool = False
    augment_tier: str = ""  # common, uncommon, rare, legendary
    has_curse: bool = False
    price_markup: bool = False


@dataclass
class DetectedShopColumn:
    col_index: int
    target_id: str
    score: float
    components: list[DetectedShopComponent] = field(default_factory=list)


@dataclass
class DetectedSouvenirCard:
    slot_index: int
    kind: str  # "souvenir" | "random_souvenir_augment_rare" | "random_souvenir_augment_legendary" | "unknown"
    souvenir_id: str | None = None
    score: float = 0.0
    has_curse: bool = False


@dataclass
class DetectedEventCard:
    slot_index: int
    icon_id: str  # e.g. "evt_precious_egg", "evt_gold", "evt_leave", "evt_cdr", "evt_aoe", ...
    score: float = 0.0


@dataclass
class LocalDetection:
    elapsed_ms: float
    screen_type: str  # shop, souvenir_choice, augment_choice, event_choice, gameplay, other
    hero_id: str | None = None
    hero_score: float = 0.0
    ally_ids: list[str] = field(default_factory=list)
    gold: int | None = None
    lives: int | None = None
    inventory_ids: list[str] = field(default_factory=list)
    owned_souvenir_ids: list[str] = field(default_factory=list)
    skill_levels: list[int] = field(default_factory=list)  # [Q, W, E, R] ranks
    skill_point_ready: bool = False
    shop_columns: list[DetectedShopColumn] = field(default_factory=list)
    shop_lto_id: str | None = None
    shop_lto_kind: str = ""  # "item" | "souvenir"
    shop_lto_score: float = 0.0
    shop_can_buy_life: bool = False
    souvenir_cards: list[DetectedSouvenirCard] = field(default_factory=list)
    event_cards: list[DetectedEventCard] = field(default_factory=list)
    needs_ai_fallback: bool = False


def _load_template_bank(
    folder: Path,
    size_wh: tuple[int, int],
    mode: str = "full",
    exclude: set[str] | None = None,
) -> tuple[list[str], np.ndarray, np.ndarray | None]:
    w, h = size_wh
    ids: list[str] = []
    vecs: list[np.ndarray] = []
    mask: np.ndarray | None = None
    if mode == "circle":
        yy, xx = np.ogrid[:h, :w]
        mask = ((xx - (w - 1) / 2.0) ** 2 + (yy - (h - 1) / 2.0) ** 2) <= (min(w, h) * 0.43) ** 2
    elif mode == "inv":
        # Ignore top 9px ("SPACE", "МЫШЬ 5" keybind badges) and bottom-left mana/charge corner (e.g. "20")
        mask = np.ones((h, w), dtype=bool)
        mask[:9, :] = False
        mask[21:, :16] = False

    if not folder.exists():
        return [], np.zeros((0, 1), dtype=np.float32), mask

    for p in sorted(folder.glob("*.png")):
        if exclude and p.stem in exclude:
            continue
        im = cv2.imread(str(p), cv2.IMREAD_COLOR)
        if im is None:
            continue
        rz = cv2.resize(im, (w, h), interpolation=cv2.INTER_AREA).astype(np.float32)
        v = rz[mask].reshape(-1) if mask is not None else rz.reshape(-1)
        v = v - v.mean()
        norm = float(np.linalg.norm(v)) + 1e-6
        ids.append(p.stem)
        vecs.append(v / norm)

    if not vecs:
        return [], np.zeros((0, 1), dtype=np.float32), mask
    return ids, np.stack(vecs, axis=0), mask


class LocalBitmapVision:
    """In-memory icon template bank + fast HUD/Shop/Souvenir local recognizer."""

    def __init__(self, db: GameDatabase) -> None:
        self.db = db
        self.item_ids_inv: list[str] = []
        self.item_mat_inv: np.ndarray = np.zeros((0, 1), dtype=np.float32)
        self.inv_mask: np.ndarray | None = None

        self.item_ids_44: list[str] = []
        self.item_mat_44: np.ndarray = np.zeros((0, 1), dtype=np.float32)
        self.item_bgr_44: dict[str, np.ndarray] = {}

        self.item_ids_56: list[str] = []
        self.item_mat_56: np.ndarray = np.zeros((0, 1), dtype=np.float32)

        self.hero_ids_68: list[str] = []
        self.hero_mat_68: np.ndarray = np.zeros((0, 1), dtype=np.float32)

        self.hero_ids_52: list[str] = []
        self.hero_mat_52: np.ndarray = np.zeros((0, 1), dtype=np.float32)

        self.souv_ids_40: list[str] = []
        self.souv_mat_40: np.ndarray = np.zeros((0, 1), dtype=np.float32)
        self.souv_mask_40: np.ndarray | None = None

        self.souv_ids_30: list[str] = []
        self.souv_mat_30: np.ndarray = np.zeros((0, 1), dtype=np.float32)
        self.souv_mask_30: np.ndarray | None = None

        self.event_ids: list[str] = []
        self.event_mat_full: np.ndarray = np.zeros((0, 1), dtype=np.float32)
        self.event_mat_inner: np.ndarray = np.zeros((0, 1), dtype=np.float32)

        self.gold_atlas: np.ndarray | None = None
        self.reload()

    def reload(self) -> None:
        t0 = time.perf_counter()
        items_dir = ICONS_DIR / "items"
        heroes_dir = ICONS_DIR / "heroes"
        souvs_dir = ICONS_DIR / "souvenirs"

        self.item_ids_inv, self.item_mat_inv, self.inv_mask = _load_template_bank(
            items_dir, (44, 32), mode="inv", exclude=IGNORE_INV_ITEMS
        )
        self.item_ids_44, self.item_mat_44, _ = _load_template_bank(
            items_dir, (44, 32), mode="full", exclude=IGNORE_INV_ITEMS
        )
        self.item_ids_56, self.item_mat_56, _ = _load_template_bank(
            items_dir, (56, 41), mode="full", exclude=IGNORE_INV_ITEMS
        )
        self.hero_ids_68, self.hero_mat_68, _ = _load_template_bank(heroes_dir, (68, 38), mode="full")
        self.hero_ids_52, self.hero_mat_52, _ = _load_template_bank(heroes_dir, (52, 29), mode="full")
        self.souv_ids_40, self.souv_mat_40, self.souv_mask_40 = _load_template_bank(
            souvs_dir, (40, 40), mode="circle"
        )
        self.souv_ids_30, self.souv_mat_30, self.souv_mask_30 = _load_template_bank(
            souvs_dir, (30, 30), mode="circle"
        )

        # Load Event NPC card icons (52x52 full + 28x28 inner glyph composited onto dark-green card bg)
        ev_dir = ICONS_DIR / "events"
        if not ev_dir.exists() or not any(ev_dir.glob("*.png")):
            try:
                from .extract_icons import extract_event_icons

                extract_event_icons()
            except Exception:
                pass
        ev_ids: list[str] = []
        ev_full: list[np.ndarray] = []
        ev_inner: list[np.ndarray] = []
        if ev_dir.exists():
            bg_rgb = (19, 55, 45)
            for p in sorted(ev_dir.glob("*.png")):
                try:
                    im = Image.open(p).convert("RGBA")
                    bg = Image.new("RGBA", im.size, (*bg_rgb, 255))
                    comp = Image.alpha_composite(bg, im).convert("RGB")
                    arr = cv2.cvtColor(np.array(comp), cv2.COLOR_RGB2BGR)
                    rz = cv2.resize(arr, (52, 52), interpolation=cv2.INTER_AREA).astype(np.float32)
                    vf = rz.reshape(-1)
                    vf = vf - vf.mean()
                    vi = rz[12:40, 12:40].reshape(-1)
                    vi = vi - vi.mean()
                    ev_ids.append(p.stem)
                    ev_full.append(vf / (float(np.linalg.norm(vf)) + 1e-6))
                    ev_inner.append(vi / (float(np.linalg.norm(vi)) + 1e-6))
                except Exception:
                    continue
        self.event_ids = ev_ids
        self.event_mat_full = np.stack(ev_full, axis=0) if ev_full else np.zeros((0, 1), dtype=np.float32)
        self.event_mat_inner = np.stack(ev_inner, axis=0) if ev_inner else np.zeros((0, 1), dtype=np.float32)

        # Cache BGR 44x32 templates for instant cv2.matchTemplate inside shop columns
        self.item_bgr_44.clear()
        if items_dir.exists():
            for p in items_dir.glob("*.png"):
                if p.stem in IGNORE_INV_ITEMS:
                    continue
                im = cv2.imread(str(p), cv2.IMREAD_COLOR)
                if im is not None:
                    self.item_bgr_44[p.stem] = cv2.resize(im, (44, 32), interpolation=cv2.INTER_AREA)

        if GOLD_ATLAS_PATH.exists():
            try:
                raw_atlas = np.load(str(GOLD_ATLAS_PATH))["atlas"].astype(np.float32)
                flat = raw_atlas.reshape(10, -1)
                flat = flat - flat.mean(axis=1, keepdims=True)
                flat /= np.linalg.norm(flat, axis=1, keepdims=True) + 1e-6
                self.gold_atlas = flat
            except Exception:
                self.gold_atlas = None

        log.info(
            "LocalBitmapVision loaded %d items, %d heroes, %d souvenirs in %.0fms",
            len(self.item_ids_44),
            len(self.hero_ids_68),
            len(self.souv_ids_40),
            (time.perf_counter() - t0) * 1000,
        )

    def _normalize_pil_bgr(self, im: Image.Image) -> np.ndarray:
        if im.mode != "RGB":
            im = im.convert("RGB")
        im = _compact_ultrawide_dota(im)
        if im.size != (1280, 788):
            im = im.resize((1280, 788), Image.Resampling.LANCZOS)
        return cv2.cvtColor(np.array(im), cv2.COLOR_RGB2BGR)

    def _normalize_bgr(self, capture: CaptureResult) -> np.ndarray:
        im = Image.open(io.BytesIO(capture.jpeg_bytes)).convert("RGB")
        return self._normalize_pil_bgr(im)

    @staticmethod
    def _read_skill_pips(img_bgr: np.ndarray) -> tuple[list[int], bool]:
        """Count filled bright cream-gold skill pips under Q/W/E/R (y=730..740) and detect golden '+' level-up bar."""
        slots = [
            (459, 502, 4),  # Q
            (509, 552, 4),  # W
            (559, 602, 4),  # E
            (609, 650, 3),  # R
        ]
        levels: list[int] = []
        for x0, x1, max_p in slots:
            strip = img_bgr[730:740, x0:x1]
            b, g, r = strip[:, :, 0].astype(np.int16), strip[:, :, 1].astype(np.int16), strip[:, :, 2].astype(np.int16)
            bright = ((r > 105) & (g > 95) & (r >= b - 5)).astype(np.uint8)
            col_on = bright.sum(axis=0) >= 2
            runs = 0
            run_len = 0
            for on in col_on:
                if on:
                    run_len += 1
                else:
                    if 2 <= run_len <= 10:
                        runs += 1
                    elif run_len > 10:
                        runs += max(1, round(run_len / 7.0))
                    run_len = 0
            if 2 <= run_len <= 10:
                runs += 1
            elif run_len > 10:
                runs += max(1, round(run_len / 7.0))
            levels.append(min(max_p, runs))

        # Check bright gold level-up '+' glow strip just above Q/W/E/R ability boxes (y=666..682)
        up_strip = img_bgr[666:682, 458:652]
        uhsv = cv2.cvtColor(up_strip, cv2.COLOR_BGR2HSV)
        gold_up_px = int(((uhsv[:, :, 0] >= 16) & (uhsv[:, :, 0] <= 34) & (uhsv[:, :, 1] > 140) & (uhsv[:, :, 2] > 175)).sum())
        skill_point_ready = gold_up_px >= 95 and sum(levels) < 15
        return levels, skill_point_ready

    @staticmethod
    def _match_patch(
        img_bgr: np.ndarray,
        x: int,
        y: int,
        w: int,
        h: int,
        ids: list[str],
        mat: np.ndarray,
        mask: np.ndarray | None = None,
        search_pad: int = 5,
        step: int = 2,
    ) -> tuple[str | None, float, tuple[int, int]]:
        if not ids:
            return None, 0.0, (x, y)
        H, W = img_bgr.shape[:2]
        best_score = -1.0
        best_id: str | None = None
        best_pos = (x, y)
        for dy in range(-search_pad, search_pad + 1, step):
            for dx in range(-search_pad, search_pad + 1, step):
                xx, yy = x + dx, y + dy
                if xx < 0 or yy < 0 or xx + w > W or yy + h > H:
                    continue
                crop = img_bgr[yy : yy + h, xx : xx + w].astype(np.float32)
                v = crop[mask].reshape(-1) if mask is not None else crop.reshape(-1)
                v = v - v.mean()
                n = float(np.linalg.norm(v))
                if n < 1e-4:
                    continue
                scores = mat @ (v / n)
                idx = int(np.argmax(scores))
                sc = float(scores[idx])
                if sc > best_score:
                    best_score = sc
                    best_id = ids[idx]
                    best_pos = (xx, yy)
        return best_id, best_score, best_pos

    def _decode_gold_mask(self, mask: np.ndarray) -> tuple[int | None, int, float]:
        assert self.gold_atlas is not None
        num, _labels, stats, _ = cv2.connectedComponentsWithStats(mask)
        digits: list[tuple[int, np.ndarray]] = []
        for i in range(1, num):
            x, y, w, h, area = stats[i]
            if x < 9:  # skip gold coin icon on far left
                continue
            if 9 <= h <= 18 and 3 <= w <= 12 and area >= 16:
                sub = mask[y : y + h, x : x + w]
                canvas = np.zeros((16, 12), dtype=np.float32)
                rw = min(12, max(1, int(round(w * (14.0 / h)))))
                rz = cv2.resize(sub, (rw, 14), interpolation=cv2.INTER_AREA).astype(np.float32) / 255.0
                ox = (12 - rw) // 2
                canvas[1:15, ox : ox + rw] = rz
                digits.append((int(x), canvas))
        if not digits or len(digits) > 6:
            return None, 0, 0.0
        digits.sort(key=lambda t: t[0])
        out = ""
        confs: list[float] = []
        for _, mat in digits:
            v = mat.reshape(-1)
            v = v - v.mean()
            v /= float(np.linalg.norm(v)) + 1e-6
            scores = self.gold_atlas @ v
            best = int(np.argmax(scores))
            sc = float(scores[best])
            if sc < 0.40:
                return None, 0, 0.0
            confs.append(sc)
            out += str(best)
        if len(out) > 1 and out[0] == "0":
            return None, 0, 0.0
        try:
            return int(out), len(digits), sum(confs) / len(confs)
        except ValueError:
            return None, 0, 0.0

    def _read_gold(self, img_bgr: np.ndarray) -> int | None:
        if self.gold_atlas is None:
            return None
        box = img_bgr[748:782, 1198:1274]
        hsv = cv2.cvtColor(box, cv2.COLOR_BGR2HSV)
        normal = (hsv[:, :, 0] >= 14) & (hsv[:, :, 0] <= 38) & (hsv[:, :, 1] > 65) & (hsv[:, :, 2] > 150)
        val1, n1, conf1 = self._decode_gold_mask(normal.astype(np.uint8) * 255)

        # During gold-gain shimmer, digits flash bright pale cream-gold (lower S, high R/G)
        b, g, r = box[:, :, 0], box[:, :, 1], box[:, :, 2]
        shimmer = (r > 180) & (g > 165) & (r.astype(np.int16) - b.astype(np.int16) > 10)
        normal_loose = (hsv[:, :, 0] >= 12) & (hsv[:, :, 0] <= 38) & (hsv[:, :, 1] > 50) & (hsv[:, :, 2] > 140)
        val2, n2, conf2 = self._decode_gold_mask((normal_loose | shimmer).astype(np.uint8) * 255)

        if val1 is None:
            return val2
        if val2 is None:
            return val1
        # Trust standard gold mask unless shimmer pass recovered missing digits or much cleaner match
        if n2 > n1 or (n2 == n1 and conf2 > conf1 + 0.08):
            return val2
        return val1

    def _detect_inventory(self, img_bgr: np.ndarray) -> list[str]:
        found: list[str] = []
        for row in range(2):
            for col in range(3):
                x, y = 692 + col * 48, 689 + row * 38
                inner = img_bgr[y + 8 : y + 30, x + 4 : x + 40]
                # Empty Dota 2 inventory slots: std ~8..16, max ~92..96; occupied: std >= 32, max >= 150
                if inner.size == 0 or (inner.std() < 24.0 and inner.max() < 130):
                    continue
                iid, sc, _ = self._match_patch(
                    img_bgr, x, y, 44, 32, self.item_ids_inv, self.item_mat_inv, self.inv_mask, search_pad=4, step=2
                )
                if iid and sc >= 0.64:
                    found.append(iid)
        return found

    def _detect_owned_souvenirs(self, img_bgr: np.ndarray) -> list[str]:
        """Scan the bottom-right 'СУВЕНИРЫ' bar at y=740 (30x30 circles) with strict 0.84 threshold.

        Strict correlation (>= 0.84) guarantees 100% rejection of cooldown-digit overlays ('15', '2')
        and arena combat animations while catching every clear souvenir icon at 0.94-0.98.
        """
        raw_hits: list[tuple[float, int, str]] = []
        for x in range(946, 1076, 4):
            patch = img_bgr[738:768, x : x + 30]
            if patch.shape[:2] != (30, 30) or patch.std() < 32.0 or patch.mean() < 28.0:
                continue
            sid, sc, pos = self._match_patch(
                img_bgr, x, 740, 30, 30, self.souv_ids_30, self.souv_mat_30, self.souv_mask_30, search_pad=3, step=2
            )
            if sid and sc >= 0.84:
                raw_hits.append((sc, pos[0], sid))
        raw_hits.sort(reverse=True)
        peaks: list[tuple[int, str]] = []
        for sc, px, sid in raw_hits:
            if all(abs(px - ox) >= 28 for ox, _ in peaks):
                peaks.append((px, sid))
            if len(peaks) >= 6:
                break
        peaks.sort(key=lambda t: t[0])
        found: list[str] = []
        for _, sid in peaks:
            if sid not in found:
                found.append(sid)
        return found

    @staticmethod
    def _detect_hud_lives(img_bgr: np.ndarray) -> int | None:
        """Count filled red hearts right under top-left Hero Slot 0 (works on every in-game screen)."""
        box = img_bgr[46:59, 120:185]
        hsv = cv2.cvtColor(box, cv2.COLOR_BGR2HSV)
        red = ((hsv[:, :, 0] <= 12) | (hsv[:, :, 0] >= 168)) & (hsv[:, :, 1] > 90) & (hsv[:, :, 2] > 80)
        filled = sum(1 for a in (10, 26, 42) if int(red[:, a : a + 18].sum()) >= 65)
        return filled if 1 <= filled <= 3 else None

    def _detect_shop_lives(self, img_bgr: np.ndarray) -> tuple[int | None, bool]:
        """Count red hearts in the shop 'ЖИЗНИ' box (lower-right of shop modal)."""
        box = img_bgr[565:612, 845:950]
        hsv = cv2.cvtColor(box, cv2.COLOR_BGR2HSV)
        red = (((hsv[:, :, 0] <= 12) | (hsv[:, :, 0] >= 168)) & (hsv[:, :, 1] > 90) & (hsv[:, :, 2] > 90))
        red_px = int(red.sum())
        if red_px < 80:
            return None, False
        # Each filled red heart in shop "ЖИЗНИ" is ~205-225 red pixels
        lives = max(1, min(3, int(round(red_px / 210.0))))
        can_buy = lives < 3
        return lives, can_buy

    def _inspect_shop_column(
        self,
        img_bgr: np.ndarray,
        col_index: int,
        target_id: str,
        target_score: float,
    ) -> DetectedShopColumn:
        col_x = (160, 381, 603)[col_index]
        col = DetectedShopColumn(col_index=col_index, target_id=target_id, score=target_score)

        # Gather candidate components from target item's official recipe (plus fallback common base items)
        target_obj = self.db.items.get(target_id, {})
        rec = target_obj.get("recipe")
        cand_ids: list[str] = []
        if rec and rec.get("variants"):
            for cid in rec["variants"][0]:
                if cid not in cand_ids:
                    cand_ids.append(cid)

        col_roi = img_bgr[198:605, col_x - 14 : col_x + 58]
        raw_hits: list[tuple[int, str, float, int]] = []  # (abs_y, cid, score, abs_x)
        for cid in cand_ids:
            tpl = self.item_bgr_44.get(cid)
            if tpl is None:
                continue
            res = cv2.matchTemplate(col_roi, tpl, cv2.TM_CCOEFF_NORMED)
            _, mv, _, ml = cv2.minMaxLoc(res)
            if mv >= 0.70:
                abs_x = col_x - 14 + ml[0]
                abs_y = 198 + ml[1]
                raw_hits.append((abs_y, cid, float(mv), abs_x))

        raw_hits.sort(key=lambda t: t[0])

        for idx, (abs_y, cid, sc, abs_x) in enumerate(raw_hits):
            # Distance to next component tells us the exact card height (~52px plain vs >=110px with augment/curse!)
            next_y = raw_hits[idx + 1][0] if idx + 1 < len(raw_hits) else min(605, abs_y + 130)
            card_h = next_y - abs_y

            icon_patch = img_bgr[abs_y : abs_y + 32, abs_x : abs_x + 44]
            bright = float(icon_patch.mean())
            # Owned ("ЕСТЬ У ВАС") rows are noticeably dimmed AND have a dim green checkmark on the right
            right_check = img_bgr[abs_y + 4 : abs_y + 28, abs_x + 150 : min(1280, abs_x + 188)]
            rhsv = cv2.cvtColor(right_check, cv2.COLOR_BGR2HSV)
            # Check text area for dimmed "ЕСТЬ У ВАС" (very low max brightness on the gold price row)
            price_strip = img_bgr[abs_y + 14 : abs_y + 33, abs_x + 46 : min(1280, abs_x + 155)]
            phsv = cv2.cvtColor(price_strip, cv2.COLOR_BGR2HSV)
            gold_px = int(((phsv[:, :, 0] >= 14) & (phsv[:, :, 0] <= 38) & (phsv[:, :, 1] > 80) & (phsv[:, :, 2] > 140)).sum())
            owned_dimmed = (gold_px < 10 and bright < 38)

            # Discount pill ("СКИДКА 22%") above right side of card
            disc_roi = img_bgr[max(0, abs_y - 20) : abs_y + 6, abs_x + 80 : min(1280, abs_x + 195)]
            dhsv = cv2.cvtColor(disc_roi, cv2.COLOR_BGR2HSV)
            has_discount = int(((dhsv[:, :, 0] >= 42) & (dhsv[:, :, 0] <= 84) & (dhsv[:, :, 1] > 95) & (dhsv[:, :, 2] > 115)).sum()) > 30

            # Price markup arrow (red up-triangle/price next to icon)
            price_markup = int((((phsv[:, :, 0] <= 10) | (phsv[:, :, 0] >= 170)) & (phsv[:, :, 1] > 110) & (phsv[:, :, 2] > 115)).sum()) > 5

            # Inspect inside card below icon for built-in augment & red curse ("ЖУТКАЯ")
            has_curse = False
            has_augment = False
            augment_tier = ""
            if card_h >= 75:
                below_end = min(610, abs_y + min(card_h - 6, 155))
                card_below = img_bgr[abs_y + 34 : below_end, abs_x : min(1280, abs_x + 182)]
                if card_below.size > 0:
                    chsv = cv2.cvtColor(card_below, cv2.COLOR_BGR2HSV)
                    red_curse = int((((chsv[:, :, 0] <= 10) | (chsv[:, :, 0] >= 170)) & (chsv[:, :, 1] > 95) & (chsv[:, :, 2] > 65)).sum())
                    blue_aug = int(((chsv[:, :, 0] >= 95) & (chsv[:, :, 0] <= 122) & (chsv[:, :, 1] > 95) & (chsv[:, :, 2] > 75)).sum())
                    green_aug = int(((chsv[:, :, 0] >= 48) & (chsv[:, :, 0] <= 80) & (chsv[:, :, 1] > 85) & (chsv[:, :, 2] > 65)).sum())
                    purple_aug = int(((chsv[:, :, 0] >= 128) & (chsv[:, :, 0] <= 158) & (chsv[:, :, 1] > 85) & (chsv[:, :, 2] > 75)).sum())
                    has_curse = red_curse >= 950
                    if purple_aug >= 350:
                        has_augment, augment_tier = True, "rare"
                    elif blue_aug >= 350:
                        has_augment, augment_tier = True, "uncommon"
                    elif green_aug >= 280:
                        has_augment, augment_tier = True, "common"

            col.components.append(
                DetectedShopComponent(
                    item_id=cid,
                    score=sc,
                    y=abs_y,
                    owned_dimmed=owned_dimmed,
                    has_discount=has_discount,
                    has_augment=has_augment,
                    augment_tier=augment_tier,
                    has_curse=has_curse,
                    price_markup=price_markup,
                )
            )
        return col

    def _detect_shop_lto(self, img_bgr: np.ndarray) -> tuple[str | None, str, float]:
        """Match the Limited-Time Offer icon (item OR circular souvenir) in the right shop panel."""
        best_id: str | None = None
        best_sc = 0.0
        best_xy = (830, 275)
        for y in range(245, 314, 4):
            iid, sc, pos = self._match_patch(
                img_bgr, 830, y, 44, 32, self.item_ids_44, self.item_mat_44, None, search_pad=4, step=2
            )
            if sc > best_sc:
                best_sc = sc
                best_id = iid
                best_xy = pos
        if best_id and best_sc >= 0.72:
            best_id, best_sc, _ = self._match_patch(
                img_bgr, best_xy[0], best_xy[1], 44, 32, self.item_ids_44, self.item_mat_44, None, search_pad=2, step=1
            )
            return best_id, "item", best_sc

        # Also check circular Souvenir Limited-Time Offers (e.g. Jaw of the Vile, Fundamental Threads)
        best_sid: str | None = None
        best_ssc = 0.0
        best_sxy = (832, 260)
        for y in range(245, 314, 4):
            sid, sc, pos = self._match_patch(
                img_bgr, 832, y, 30, 30, self.souv_ids_30, self.souv_mat_30, self.souv_mask_30, search_pad=6, step=2
            )
            if sc > best_ssc:
                best_ssc = sc
                best_sid = sid
                best_sxy = pos
        if best_sid and best_ssc >= 0.72:
            best_sid, best_ssc, _ = self._match_patch(
                img_bgr, best_sxy[0], best_sxy[1], 30, 30, self.souv_ids_30, self.souv_mat_30, self.souv_mask_30, search_pad=2, step=1
            )
            return best_sid, "souvenir", best_ssc
        return None, "", 0.0

    def _detect_souvenir_cards(self, img_bgr: np.ndarray) -> list[DetectedSouvenirCard]:
        cards: list[DetectedSouvenirCard] = []
        for idx, cx in enumerate((453, 682, 912)):
            # Check pink '?' (Rare Random Souvenir Augment) or golden gear + cyan '?' (Legendary)
            icon_box = img_bgr[226:284, cx - 8 : cx + 48]
            ihsv = cv2.cvtColor(icon_box, cv2.COLOR_BGR2HSV)
            pink_px = int(((ihsv[:, :, 0] >= 135) & (ihsv[:, :, 0] <= 175) & (ihsv[:, :, 1] > 90) & (ihsv[:, :, 2] > 120)).sum())
            gold_px = int(((ihsv[:, :, 0] >= 16) & (ihsv[:, :, 0] <= 34) & (ihsv[:, :, 1] > 130) & (ihsv[:, :, 2] > 160)).sum())
            cbox = img_bgr[240:270, cx + 6 : cx + 34]
            chsv_c = cv2.cvtColor(cbox, cv2.COLOR_BGR2HSV)
            cyan_center = int(((chsv_c[:, :, 0] >= 90) & (chsv_c[:, :, 0] <= 122) & (chsv_c[:, :, 1] > 100) & (chsv_c[:, :, 2] > 150)).sum())

            # Check inside lower card area for a bright red curse banner ("ЖУТКАЯ" / red debuff bar)
            curse_box = img_bgr[465:525, cx - 55 : cx + 95]
            chsv = cv2.cvtColor(curse_box, cv2.COLOR_BGR2HSV)
            has_curse = int((((chsv[:, :, 0] <= 10) | (chsv[:, :, 0] >= 170)) & (chsv[:, :, 1] > 95) & (chsv[:, :, 2] > 65)).sum()) > 900

            if pink_px >= 450:
                cards.append(
                    DetectedSouvenirCard(
                        slot_index=idx,
                        kind="random_souvenir_augment_rare",
                        souvenir_id=None,
                        score=0.98,
                        has_curse=has_curse,
                    )
                )
                continue

            if gold_px >= 650 and cyan_center >= 12:
                cards.append(
                    DetectedSouvenirCard(
                        slot_index=idx,
                        kind="random_souvenir_augment_legendary",
                        souvenir_id=None,
                        score=0.98,
                        has_curse=has_curse,
                    )
                )
                continue

            sid, sc, _ = self._match_patch(
                img_bgr, cx, 238, 40, 40, self.souv_ids_40, self.souv_mat_40, self.souv_mask_40, search_pad=12, step=2
            )
            if sid and sc >= 0.65:
                cards.append(
                    DetectedSouvenirCard(
                        slot_index=idx,
                        kind="souvenir",
                        souvenir_id=sid,
                        score=sc,
                        has_curse=has_curse,
                    )
                )
            else:
                cards.append(DetectedSouvenirCard(slot_index=idx, kind="unknown", score=sc, has_curse=has_curse))
        return cards

    def _detect_event_cards(self, img_bgr: np.ndarray) -> list[DetectedEventCard]:
        """Match the 2 or 3 Event NPC option card icons locally using Valve's official event icon bank."""
        if not self.event_ids:
            return []
        hsv = cv2.cvtColor(img_bgr, cv2.COLOR_BGR2HSV)
        r3 = hsv[350:460, 890:960]
        g3 = float(((r3[:, :, 0] >= 65) & (r3[:, :, 0] <= 105) & (r3[:, :, 1] >= 40) & (r3[:, :, 2] >= 35) & (r3[:, :, 2] <= 140)).mean())
        centers = (511, 698, 885) if g3 >= 0.45 else (605, 792)

        H, W = img_bgr.shape[:2]
        cards: list[DetectedEventCard] = []
        for idx, cx in enumerate(centers):
            best_sc = -1.0
            best_id = "unknown"
            for dy in range(-8, 13, 2):
                for dx in range(-8, 9, 2):
                    xx, yy = cx - 26 + dx, 258 + dy
                    if xx < 0 or yy < 0 or xx + 52 > W or yy + 52 > H:
                        continue
                    crop = img_bgr[yy : yy + 52, xx : xx + 52].astype(np.float32)
                    vf = crop.reshape(-1)
                    vf = vf - vf.mean()
                    nf = float(np.linalg.norm(vf))
                    vi = crop[12:40, 12:40].reshape(-1)
                    vi = vi - vi.mean()
                    ni = float(np.linalg.norm(vi))
                    if nf < 1e-3 or ni < 1e-3:
                        continue
                    scores = 0.50 * (self.event_mat_full @ (vf / nf)) + 0.50 * (self.event_mat_inner @ (vi / ni))
                    bi = int(np.argmax(scores))
                    sc = float(scores[bi])
                    if sc > best_sc:
                        best_sc = sc
                        best_id = self.event_ids[bi]
            cards.append(
                DetectedEventCard(
                    slot_index=idx,
                    icon_id=best_id if best_sc >= 0.52 else "unknown",
                    score=max(0.0, best_sc),
                )
            )
        return cards

    def analyze(self, capture: CaptureResult) -> LocalDetection:
        t0 = time.perf_counter()
        img_bgr = self._normalize_bgr(capture)
        return self._analyze_bgr(img_bgr, t0)

    def analyze_pil(self, img: Image.Image) -> LocalDetection:
        """Fast in-memory analysis directly from a PIL image (zero JPEG round-trip for 1-FPS realtime mode)."""
        t0 = time.perf_counter()
        img_bgr = self._normalize_pil_bgr(img)
        return self._analyze_bgr(img_bgr, t0)

    def _analyze_bgr(self, img_bgr: np.ndarray, t0: float) -> LocalDetection:
        # 1. Hero (top-left slot 0) + allies (slots 1..3 at 52x29)
        hero_id, hero_sc, _ = self._match_patch(
            img_bgr, 119, 6, 68, 38, self.hero_ids_68, self.hero_mat_68, search_pad=6, step=2
        )
        if hero_sc < 0.62:
            hero_id = None

        ally_ids: list[str] = []
        if hero_id and self.hero_ids_52:
            for ax in (192, 246, 300):
                aid, asc, _ = self._match_patch(
                    img_bgr, ax, 6, 52, 29, self.hero_ids_52, self.hero_mat_52, search_pad=4, step=2
                )
                if aid and asc >= 0.63 and aid != hero_id and aid not in ally_ids:
                    ally_ids.append(aid)

        # 2. HUD Gold, 6-slot Inventory, Owned Souvenirs, Skill Pips (Q/W/E/R)
        gold = self._read_gold(img_bgr)
        inv_ids = self._detect_inventory(img_bgr)
        souv_ids = self._detect_owned_souvenirs(img_bgr)
        skill_levels, skill_point_ready = self._read_skill_pips(img_bgr) if hero_id else ([], False)

        # 3. Screen Type Classification via clean visual landmarks
        lavka = img_bgr[140:400, 62:112]
        hsv_l = cv2.cvtColor(lavka, cv2.COLOR_BGR2HSV)
        gold_lavka = float(((hsv_l[:, :, 0] >= 12) & (hsv_l[:, :, 0] <= 32) & (hsv_l[:, :, 1] >= 80) & (hsv_l[:, :, 2] >= 120)).mean())

        card2 = img_bgr[360:480, 620:760]
        hsv2 = cv2.cvtColor(card2, cv2.COLOR_BGR2HSV)
        green_card = float(((hsv2[:, :, 0] >= 65) & (hsv2[:, :, 0] <= 105) & (hsv2[:, :, 1] >= 40) & (hsv2[:, :, 2] >= 35) & (hsv2[:, :, 2] <= 140)).mean())

        card1_left = img_bgr[360:480, 380:480]
        hsv1 = cv2.cvtColor(card1_left, cv2.COLOR_BGR2HSV)
        left_green_card = float(((hsv1[:, :, 0] >= 65) & (hsv1[:, :, 0] <= 105) & (hsv1[:, :, 1] >= 40) & (hsv1[:, :, 2] >= 35) & (hsv1[:, :, 2] <= 140)).mean())

        sock_bar = img_bgr[515:545, 550:900]
        sock_hsv = cv2.cvtColor(sock_bar, cv2.COLOR_BGR2HSV)
        sock_slate = float(((sock_hsv[:, :, 0] >= 105) & (sock_hsv[:, :, 0] <= 130) & (sock_hsv[:, :, 2] >= 30) & (sock_hsv[:, :, 2] <= 95)).mean())

        screen_type = "gameplay" if hero_id else "other"
        shop_columns: list[DetectedShopColumn] = []
        shop_lto_id: str | None = None
        shop_lto_kind = ""
        shop_lto_score = 0.0
        lives: int | None = self._detect_hud_lives(img_bgr) if hero_id else None
        can_buy_life = False
        souvenir_cards: list[DetectedSouvenirCard] = []
        event_cards: list[DetectedEventCard] = []
        needs_ai_fallback = False

        if gold_lavka >= 0.032 and green_card < 0.25:
            # Verify shop columns
            for idx, cx in enumerate((223, 444, 664)):
                tid, tsc, _ = self._match_patch(
                    img_bgr, cx, 134, 56, 41, self.item_ids_56, self.item_mat_56, search_pad=8, step=2
                )
                if tid and tsc >= 0.68:
                    shop_columns.append(self._inspect_shop_column(img_bgr, idx, tid, tsc))
            if len(shop_columns) >= 2:
                screen_type = "shop"
                shop_lto_id, shop_lto_kind, shop_lto_score = self._detect_shop_lto(img_bgr)
                shop_lv, can_buy_life = self._detect_shop_lives(img_bgr)
                if shop_lv is not None:
                    lives = shop_lv
        elif green_card >= 0.50:
            # In Помятыш (Souvenir choice), 3 cards span x=360..1000 so left_green_card >= 0.70.
            # In NPC Events (Яйкин/Дузя/Смышлик/Асмодель/Крепыш/Электрик/...), NPC stands on the left so left_green_card <= 0.55.
            cards = self._detect_souvenir_cards(img_bgr)
            known_cards = [c for c in cards if c.kind != "unknown"]
            high_conf = sum(1 for c in known_cards if c.score >= 0.78)
            if left_green_card >= 0.65 and len(known_cards) == 3 and high_conf >= 2:
                screen_type = "souvenir_choice"
                souvenir_cards = cards
            else:
                screen_type = "event_choice"
                event_cards = self._detect_event_cards(img_bgr)
                recognized_ev = [c for c in event_cards if c.icon_id != "unknown"]
                needs_ai_fallback = len(recognized_ev) == 0
        elif sock_slate >= 0.18 and hero_id:
            screen_type = "augment_choice"
        elif not hero_id:
            screen_type = "other"
            needs_ai_fallback = True

        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        return LocalDetection(
            elapsed_ms=elapsed_ms,
            screen_type=screen_type,
            hero_id=hero_id,
            hero_score=hero_sc,
            ally_ids=ally_ids,
            gold=gold,
            lives=lives,
            inventory_ids=inv_ids,
            owned_souvenir_ids=souv_ids,
            skill_levels=skill_levels,
            skill_point_ready=skill_point_ready,
            shop_columns=shop_columns,
            shop_lto_id=shop_lto_id,
            shop_lto_kind=shop_lto_kind,
            shop_lto_score=shop_lto_score,
            shop_can_buy_life=can_buy_life,
            souvenir_cards=souvenir_cards,
            event_cards=event_cards,
            needs_ai_fallback=needs_ai_fallback,
        )
