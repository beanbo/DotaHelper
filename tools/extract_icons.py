"""Extract official hero, item, antique, and souvenir PNG icons from local Dota 2 VPK."""

from __future__ import annotations

import io
import json
import math
import os
import re
import struct
from pathlib import Path
from typing import Any

from PIL import Image, ImageChops, ImageDraw

from ._paths import DATA_DIR, DB_PATH, DEFAULT_DOTA_PATH, ICONS_DIR as CONFIG_ICONS_DIR, USER_DATA_DIR
from .vpk_kv import decode_kv3_v5, extract_vrf_block, parse_kv1, read_vpk_files

ICONS_DIR = CONFIG_ICONS_DIR


def _ycocg_to_rgb(im: Image.Image) -> Image.Image:
    im = im.convert("RGBA")
    src = im.tobytes()
    out = bytearray(len(src))
    for i in range(0, len(src), 4):
        r, g, b, a = src[i], src[i + 1], src[i + 2], src[i + 3]
        s = (b >> 3) + 1
        co = (r - 128) // s
        cg = (g - 128) // s
        y = a
        nr = y + co - cg
        ng = y + cg
        nb = y - co - cg
        out[i] = 0 if nr < 0 else (255 if nr > 255 else nr)
        out[i + 1] = 0 if ng < 0 else (255 if ng > 255 else ng)
        out[i + 2] = 0 if nb < 0 else (255 if nb > 255 else nb)
        out[i + 3] = 255
    return Image.frombytes("RGBA", im.size, bytes(out))


def _has_ycocg(raw: bytes) -> bool:
    for bname in (b"RED2", b"REDI"):
        try:
            blk = extract_vrf_block(raw, bname)
            if b"YCoCg" in blk:
                return True
            if blk[:4] == b"\x053VK" and "YCoCg" in str(decode_kv3_v5(blk)):
                return True
        except Exception:
            pass
    return False


def decode_vtex_c(raw: bytes) -> Image.Image:
    """Decode a Source 2 .vtex_c texture (PNG, RGBA8888, BGRA8888, DXT1, DXT5/YCoCg, BC7)."""
    _fsz, _hv, _v, boff, bcnt = struct.unpack_from("<IHHII", raw, 0)
    pos = 8 + boff
    data_off = data_sz = 0
    for _ in range(bcnt):
        bt = raw[pos : pos + 4]
        bo, bs = struct.unpack_from("<II", raw, pos + 4)
        if bt == b"DATA":
            data_off = pos + 4 + bo
            data_sz = bs
            break
        pos += 12
    if data_sz == 0:
        raise ValueError("No DATA block in vtex_c")

    hdr = raw[data_off : data_off + data_sz]
    w, h, _d, fmt, _mips = struct.unpack_from("<HHHBB", hdr, 20)
    px = raw[data_off + data_sz :]

    png_at = px.rfind(b"\x89PNG\r\n\x1a\n")
    if png_at != -1:
        return Image.open(io.BytesIO(px[png_at:])).convert("RGBA")

    if fmt == 4:  # RGBA8888
        need = w * h * 4
        return Image.frombytes("RGBA", (w, h), px[-need:])
    if fmt == 28:  # BGRA8888
        need = w * h * 4
        return Image.frombytes("RGBA", (w, h), px[-need:], "raw", "BGRA")
    if fmt in (1, 2):  # DXT1 / DXT5
        fourcc = b"DXT1" if fmt == 1 else b"DXT5"
        block_sz = 8 if fmt == 1 else 16
        need = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * block_sz
        dds = bytearray(128)
        dds[0:4] = b"DDS "
        struct.pack_into("<IIIIIII", dds, 4, 124, 0x00081007, h, w, need, 1, 1)
        struct.pack_into("<II4s", dds, 76, 32, 0x4, fourcc)
        struct.pack_into("<I", dds, 108, 0x1000)
        im = Image.open(io.BytesIO(bytes(dds) + px[-need:])).convert("RGBA")
        if fmt == 2 and _has_ycocg(raw):
            im = _ycocg_to_rgb(im)
        return im
    if fmt == 20:  # BC7
        need = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
        dds = bytearray(148)
        dds[0:4] = b"DDS "
        struct.pack_into("<IIIIIII", dds, 4, 124, 0x00081007, h, w, need, 1, 1)
        struct.pack_into("<II4s", dds, 76, 32, 0x4, b"DX10")
        struct.pack_into("<I", dds, 108, 0x1000)
        struct.pack_into("<IIIII", dds, 128, 98, 3, 0, 1, 0)
        return Image.open(io.BytesIO(bytes(dds) + px[-need:])).convert("RGBA")
    raise ValueError(f"Unsupported VTEX fmt={fmt} ({w}x{h})")


def _index_vpk_images(vpk_dir_path: str) -> dict[str, str]:
    """Return map of lowercase path -> canonical VPK path for all panorama/images/*.vtex_c."""
    index: dict[str, str] = {}
    with open(vpk_dir_path, "rb") as f:
        sig, ver, _ = struct.unpack("<III", f.read(12))
        if sig != 0x55AA1234:
            return index
        if ver == 2:
            f.read(16)

        def rcs() -> str:
            b = bytearray()
            while True:
                c = f.read(1)
                if not c or c == b"\x00":
                    return b.decode("utf-8", errors="replace")
                b.extend(c)

        while True:
            ext = rcs()
            if not ext:
                break
            while True:
                folder = rcs()
                if not folder:
                    break
                while True:
                    name = rcs()
                    if not name:
                        break
                    _crc, pl, _idx, _off, _ln, _term = struct.unpack("<IHHIIH", f.read(18))
                    if pl:
                        f.seek(pl, 1)
                    if ext == "vtex_c" and folder.startswith("panorama/images/"):
                        full = f"{folder}/{name}.{ext}"
                        index[full.lower()] = full
    return index


def _load_texture_hints(dota_root: Path, vpk_path: Path) -> dict[str, str]:
    """Read AbilityTextureName from items.txt, npc_items_custom.txt, npc_items_relics.txt."""
    hints: dict[str, str] = {}
    base_raw = read_vpk_files(str(vpk_path), ["scripts/npc/items.txt"]).get("scripts/npc/items.txt", b"")
    if base_raw:
        kv = parse_kv1(base_raw.decode("utf-8-sig", errors="replace")).get("DOTAAbilities", {})
        for k, v in kv.items():
            if isinstance(v, dict) and v.get("AbilityTextureName"):
                hints[k] = str(v["AbilityTextureName"]).strip()

    addon_npc = dota_root / "game" / "dota_addons" / "dark_carnival" / "scripts" / "npc"
    for fn in ("npc_items_custom.txt", "npc_items_relics.txt", "npc_abilities_custom.txt"):
        p = addon_npc / fn
        if p.exists():
            kv = parse_kv1(p.read_text(encoding="utf-8-sig")).get("DOTAAbilities", {})
            for k, v in kv.items():
                if isinstance(v, dict) and v.get("AbilityTextureName"):
                    hints[k] = str(v["AbilityTextureName"]).strip()
    return hints


FALLBACK_TEX_HINTS: dict[str, str] = {
    "item_dc_cluster_bomb": "techies_sticky_bomb",
    "item_dc_demolitionists_boots": "arcane_boots",
    "item_dc_explosive_spring": "techies_suicide",
    "item_dc_tesla_coil": "techies_reactive_tazer",
    "item_dc_acorn_shot_tome": "hoodwink_acorn_shot",
    "item_dc_bushwhack_tome": "hoodwink_bushwhack",
    "item_dc_scurry_tome": "hoodwink_scurry",
    "item_dc_sharpshooter_tome": "hoodwink_sharpshooter",
    "item_dc_moment_of_courage_tome": "legion_commander_moment_of_courage",
    "item_dc_overwhelming_odds_tome": "legion_commander_overwhelming_odds",
    "item_dc_press_the_attack_tome": "legion_commander_press_the_attack",
    "item_dc_proximity_mine_tome": "techies_land_mines",
    "item_dc_reactive_tazer_tome": "techies_reactive_tazer",
    "item_dc_sticky_bomb_tome": "techies_sticky_bomb",
    "item_dc_revenants_tome": "tome_of_knowledge",
}


def _resolve_icon_vpk_path(
    entity_id: str,
    kind: str,
    tex_hint: str,
    vpk_idx: dict[str, str],
    by_basename: dict[str, list[str]],
) -> str | None:
    cands: list[str] = []

    if kind == "hero":
        cands.extend([
            f"panorama/images/heroes/npc_dota_hero_{entity_id}_png.vtex_c",
            f"panorama/images/heroes/{entity_id}_png.vtex_c",
        ])
    elif kind == "ability":
        for s in dict.fromkeys([
            tex_hint.lower(),
            entity_id.lower(),
            entity_id.lower().removesuffix("_dc"),
            entity_id.lower().replace("_dc_", "_"),
            entity_id.lower().removeprefix("darkcarnival_"),
        ]):
            if not s:
                continue
            cands.extend([
                f"panorama/images/spellicons/{s}_png.vtex_c",
                f"panorama/images/spellicons/dark_carnival/{s}_png.vtex_c",
            ])
    else:
        # 1. Exact AbilityTextureName hint from Valve KV files
        if tex_hint:
            raw_th = tex_hint.strip().replace("\\", "/")
            if raw_th.lower().startswith("file://{images}/"):
                rel_pan = raw_th[len("file://{images}/"):].lower()
                if rel_pan.endswith(".png"):
                    rel_pan = rel_pan[:-4] + "_png.vtex_c"
                elif not rel_pan.endswith(".vtex_c"):
                    rel_pan = rel_pan + "_png.vtex_c"
                cands.append(f"panorama/images/{rel_pan}")
                # Also strip directories as fallback basename
                raw_th = Path(raw_th).stem
            th = raw_th.lower().removeprefix("item_")
            cands.extend([
                f"panorama/images/items/{th}_png.vtex_c",
                f"panorama/images/items/{raw_th.lower()}_png.vtex_c",
                f"panorama/images/spellicons/{raw_th.lower()}_png.vtex_c",
                f"panorama/images/spellicons/{th}_png.vtex_c",
                f"panorama/images/items/dark_carnival_game_mode/{th}_png.vtex_c",
                f"panorama/images/econ/artifacts/{th}_png.vtex_c",
            ])

        slug = entity_id.lower().removeprefix("item_")
        no_dc = slug.removeprefix("dc_")
        no_relic = slug.removeprefix("dark_carnival_relic_")
        for s in dict.fromkeys([slug, no_dc, no_relic]):
            if not s:
                continue
            cands.extend([
                f"panorama/images/items/dark_carnival_game_mode/{s}_png.vtex_c",
                f"panorama/images/items/dark_carnival_game_mode/dc_{s}_png.vtex_c",
                f"panorama/images/items/dark_carnival_game_mode/dark_carnival_relic_{s}_png.vtex_c",
                f"panorama/images/items/{s}_png.vtex_c",
                f"panorama/images/econ/artifacts/{s}_png.vtex_c",
                f"panorama/images/items/modifiers/{s}_png.vtex_c",
                f"panorama/images/spellicons/{s}_png.vtex_c",
                f"panorama/images/spellicons/dark_carnival/{s}_png.vtex_c",
            ])

    for c in cands:
        if c in vpk_idx:
            return vpk_idx[c]

    # Basename fallback for items/souvenirs
    if kind != "hero":
        slug = entity_id.lower().removeprefix("item_")
        for bname in dict.fromkeys([
            f"{slug}_png.vtex_c",
            f"{slug.removeprefix('dc_')}_png.vtex_c",
            f"{slug.removeprefix('dark_carnival_relic_')}_png.vtex_c",
        ]):
            if bname in by_basename:
                # Prefer items/dark_carnival_game_mode or items/ over random folders
                paths = sorted(
                    by_basename[bname],
                    key=lambda p: (
                        0 if "dark_carnival_game_mode" in p else (1 if "/items/" in p else (2 if "/spellicons/" in p else 3)),
                        len(p),
                    ),
                )
                return paths[0]
    return None


EVENT_VTEX_ICONS: dict[str, str] = {
    "evt_grow": "panorama/images/events/dark_carnival/pve/icons/augments/grow_png.vtex_c",
    "evt_shrink": "panorama/images/events/dark_carnival/pve/icons/augments/shrink_png.vtex_c",
    "evt_hexed_bargain": "panorama/images/events/dark_carnival/pve/icons/augments/hexed_bargin_png.vtex_c",
    "evt_convert_augments": "panorama/images/events/dark_carnival/pve/icons/augments/convert_augments_png.vtex_c",
    "evt_fill_slots": "panorama/images/events/dark_carnival/pve/icons/augments/fill_slots_png.vtex_c",
    "evt_upgrade_duplicate": "panorama/images/events/dark_carnival/pve/icons/augments/upgrade_duplicate_png.vtex_c",
    "evt_scrap": "panorama/images/events/dark_carnival/pve/icons/augments/scrap_png.vtex_c",
    "evt_plunge": "panorama/images/events/dark_carnival/pve/icons/augments/plunge_png.vtex_c",
    "evt_splash": "panorama/images/events/dark_carnival/pve/icons/augments/splash_png.vtex_c",
    "evt_reach_for_chest": "panorama/images/events/dark_carnival/pve/icons/augments/reach_for_chest_png.vtex_c",
    "evt_gold": "panorama/images/events/dark_carnival/pve/icons/augments/safe_option_png.vtex_c",
    "evt_extra_charge": "panorama/images/items/dark_carnival_game_mode/dark_carnival_affix_item_active_bonus_png.vtex_c",
    "evt_support_all": "panorama/images/items/dark_carnival_game_mode/dark_carnival_affix_support_all_png.vtex_c",
    "evt_support_adjacent": "panorama/images/items/dark_carnival_game_mode/dark_carnival_affix_support_adjacent_png.vtex_c",
    "evt_stat_bonus": "panorama/images/items/dark_carnival_game_mode/dark_carnival_affix_item_stat_bonus_png.vtex_c",
    "evt_tool_upgrade": "panorama/images/items/dark_carnival_game_mode/dark_carnival_socket_tool_upgrade_png.vtex_c",
    "evt_tool_extract": "panorama/images/items/dark_carnival_game_mode/dark_carnival_socket_tool_extract_png.vtex_c",
    "evt_tool_duplicate": "panorama/images/items/dark_carnival_game_mode/dark_carnival_socket_tool_duplicate_png.vtex_c",
    "evt_tool_cleanse": "panorama/images/items/dark_carnival_game_mode/dark_carnival_socket_tool_cleanse_png.vtex_c",
    "evt_souvenir_upgrader": "panorama/images/items/dark_carnival_game_mode/dark_carnival_souvenir_upgrader_png.vtex_c",
    "evt_tome_aghanim": "panorama/images/items/dark_carnival_game_mode/dark_carnival_tome_of_aghanim_png.vtex_c",
    "evt_scroll_aghanim": "panorama/images/items/dark_carnival_game_mode/dark_carnival_scroll_of_aghanim_png.vtex_c",
    "evt_shattered_scepter": "panorama/images/items/ultimate_scepter_tease2_png.vtex_c",
    "evt_unwavering_condition": "panorama/images/items/unwavering_condition_png.vtex_c",
    "evt_random_augment": "panorama/images/events/dark_carnival/icons/cog_random_png.vtex_c",
    "evt_random_augment_rare": "panorama/images/events/dark_carnival/icons/cog_random_rare_png.vtex_c",
    "evt_random_augment_legendary": "panorama/images/events/dark_carnival/icons/cog_random_legendary_png.vtex_c",
}

EVENT_COG_FRAMES: dict[str, str] = {
    "unique": "panorama/images/events/dark_carnival/icons/cog_unique_big_png.vtex_c",
    "legendary": "panorama/images/events/dark_carnival/icons/cog_legendary_png.vtex_c",
    "rare": "panorama/images/events/dark_carnival/icons/cog_rare_png.vtex_c",
    "mask": "panorama/images/events/dark_carnival/icons/cog_mask_png.vtex_c",
}

EVENT_VSVG_ICONS: dict[str, str] = {
    "evt_aoe": "panorama/images/events/dark_carnival/pve/icons/augments/aoe.vsvg_c",
    "evt_attack_range": "panorama/images/events/dark_carnival/pve/icons/augments/attack_range.vsvg_c",
    "evt_cast_range": "panorama/images/events/dark_carnival/pve/icons/augments/cast_range.vsvg_c",
    "evt_cdr": "panorama/images/events/dark_carnival/pve/icons/augments/cooldown_reduction.vsvg_c",
    "evt_glass_cannon": "panorama/images/events/dark_carnival/pve/icons/augments/glasscannon.vsvg_c",
    "evt_magic_resist": "panorama/images/events/dark_carnival/pve/icons/augments/magic_resist.vsvg_c",
    "evt_spell_amp": "panorama/images/events/dark_carnival/pve/icons/augments/spell_amp.vsvg_c",
}


def _compose_in_cog(
    glyph_rgba: Image.Image,
    cog_frame: Image.Image | None,
    cog_mask: Image.Image | None,
    inner_bg: tuple[int, int, int, int] = (48, 22, 14, 255),
    glyph_ratio: float = 0.56,
    size: int = 64,
) -> Image.Image:
    """Composite a glyph ON TOP OF Valve's official Dark Carnival hexagonal cog frame."""
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    if cog_frame is not None:
        fr = cog_frame.convert("RGBA").resize((size, size), Image.Resampling.LANCZOS)
        canvas.alpha_composite(fr)

    # Inner hexagon mask keeps square glyphs cleanly inside the dark interior of the cog
    hex_mask = Image.new("L", (size, size), 0)
    hd = ImageDraw.Draw(hex_mask)
    cx = cy = size / 2.0
    hex_pts = [
        (cx + size * 0.31 * math.cos(math.radians(i * 60.0 + 30.0)), cy + size * 0.31 * math.sin(math.radians(i * 60.0 + 30.0)))
        for i in range(6)
    ]
    hd.polygon(hex_pts, fill=255)

    # Slightly darken center for non-SVG square icons (extra_charge, support_all) just like in-game
    if inner_bg[3] > 0:
        bg_layer = Image.new("RGBA", (size, size), inner_bg)
        canvas.paste(bg_layer, (0, 0), hex_mask)

    gw = max(8, int(round(size * glyph_ratio)))
    g_rz = glyph_rgba.convert("RGBA").resize((gw, gw), Image.Resampling.LANCZOS)
    ox = (size - gw) // 2
    oy = (size - gw) // 2
    g_layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    g_layer.alpha_composite(g_rz, (ox, oy))
    ga = g_layer.getchannel("A")
    g_layer.putalpha(ImageChops.darker(ga, hex_mask))
    canvas.alpha_composite(g_layer)
    return canvas


def _rasterize_event_vsvg(
    raw_vsvg: bytes,
    cog_frame: Image.Image | None = None,
    cog_mask: Image.Image | None = None,
    size: int = 64,
) -> Image.Image:
    """Render a Valve 24x24 .vsvg_c augment glyph centered inside Valve's official copper-orange cog frame."""
    idx = raw_vsvg.find(b"<svg")
    end = raw_vsvg.find(b"</svg>", idx)
    xml = raw_vsvg[idx : end + 6].decode("utf-8", errors="ignore") if idx >= 0 and end > idx else ""

    glyph_mask = Image.new("L", (size, size), 0)
    scale = (size * 0.86) / 24.0
    ox = (size - 24.0 * scale) / 2.0
    oy = (size - 24.0 * scale) / 2.0

    clean_xml = re.sub(r"<defs>.*?</defs>", "", xml, flags=re.S)
    tok_re = re.compile(r"[MLHVCZmlhvcz]|-?\d*\.?\d+(?:[eE][+-]?\d+)?")

    for d_attr in re.findall(r'\bd="([^"]+)"', clean_xml):
        path_mask = Image.new("L", (size, size), 0)
        tokens = tok_re.findall(d_attr)
        i = 0
        cmd = ""
        cur_x = cur_y = 0.0
        start_x = start_y = 0.0
        poly: list[tuple[float, float]] = []

        def flush_poly() -> None:
            if len(poly) >= 3:
                pts = [(ox + px * scale, oy + py * scale) for px, py in poly]
                sub = Image.new("L", (size, size), 0)
                ImageDraw.Draw(sub).polygon(pts, fill=255)
                # Even-odd XOR properly cuts out holes (e.g. hollow ring in aoe.vsvg_c & hourglass in cdr!)
                nonlocal path_mask
                path_mask = ImageChops.difference(path_mask, sub)

        while i < len(tokens):
            t = tokens[i]
            if t.isalpha():
                cmd = t
                i += 1
                if cmd in ("Z", "z"):
                    flush_poly()
                    poly = []
                    cur_x, cur_y = start_x, start_y
                continue
            try:
                if cmd in ("M", "m"):
                    flush_poly()
                    x, y = float(tokens[i]), float(tokens[i + 1])
                    i += 2
                    cur_x, cur_y = (x, y) if cmd == "M" else (cur_x + x, cur_y + y)
                    start_x, start_y = cur_x, cur_y
                    poly = [(cur_x, cur_y)]
                    cmd = "L" if cmd == "M" else "l"
                elif cmd in ("L", "l"):
                    x, y = float(tokens[i]), float(tokens[i + 1])
                    i += 2
                    cur_x, cur_y = (x, y) if cmd == "L" else (cur_x + x, cur_y + y)
                    poly.append((cur_x, cur_y))
                elif cmd in ("H", "h"):
                    x = float(tokens[i])
                    i += 1
                    cur_x = x if cmd == "H" else cur_x + x
                    poly.append((cur_x, cur_y))
                elif cmd in ("V", "v"):
                    y = float(tokens[i])
                    i += 1
                    cur_y = y if cmd == "V" else cur_y + y
                    poly.append((cur_x, cur_y))
                elif cmd in ("C", "c"):
                    x1, y1, x2, y2, x3, y3 = [float(tokens[i + k]) for k in range(6)]
                    i += 6
                    if cmd == "c":
                        x1, y1 = cur_x + x1, cur_y + y1
                        x2, y2 = cur_x + x2, cur_y + y2
                        x3, y3 = cur_x + x3, cur_y + y3
                    for step in range(1, 7):
                        u = step / 6.0
                        mu = 1.0 - u
                        bx = mu**3 * cur_x + 3 * mu**2 * u * x1 + 3 * mu * u**2 * x2 + u**3 * x3
                        by = mu**3 * cur_y + 3 * mu**2 * u * y1 + 3 * mu * u**2 * y2 + u**3 * y3
                        poly.append((bx, by))
                    cur_x, cur_y = x3, y3
                else:
                    i += 1
            except (IndexError, ValueError):
                break
        flush_poly()
        glyph_mask = ImageChops.lighter(glyph_mask, path_mask)

    glyph = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    fill_img = Image.new("RGBA", (size, size), (246, 158, 108, 255))
    glyph.paste(fill_img, (0, 0), glyph_mask)

    return _compose_in_cog(glyph, cog_frame, cog_mask, inner_bg=(0, 0, 0, 0), glyph_ratio=0.52, size=size)


def extract_event_icons(dota_path: str = DEFAULT_DOTA_PATH, icons_dir: Path | None = None) -> int:
    """Extract all official Dark Carnival Event NPC card icons (VTEX + VSVG + Cog frames) into icons_dir/events/."""
    vpk_path = Path(dota_path) / "game" / "dota" / "pak01_dir.vpk"
    if not vpk_path.exists():
        return 0
    base_icons = icons_dir or (USER_DATA_DIR / "icons")
    ev_dir = base_icons / "events"
    ev_dir.mkdir(parents=True, exist_ok=True)
    # Remove obsolete placeholder icons if present
    for old_f in ("evt_life_pickup.png", "evt_safe_option.png", "evt_active_bonus.png"):
        (ev_dir / old_f).unlink(missing_ok=True)

    all_paths = (
        list(EVENT_VTEX_ICONS.values())
        + list(EVENT_VSVG_ICONS.values())
        + list(EVENT_COG_FRAMES.values())
        + ["panorama/images/control_icons/24px/exit.vsvg_c"]
    )
    raw_map = read_vpk_files(str(vpk_path), all_paths)

    cogs: dict[str, Image.Image | None] = {}
    for ck, vp in EVENT_COG_FRAMES.items():
        raw = raw_map.get(vp)
        try:
            cogs[ck] = decode_vtex_c(raw) if raw else None
        except Exception:
            cogs[ck] = None

    count = 0
    for eid, vp in EVENT_VTEX_ICONS.items():
        raw = raw_map.get(vp)
        if not raw:
            continue
        try:
            im = decode_vtex_c(raw)
            if eid == "evt_extra_charge":
                im = _compose_in_cog(im, cogs.get("legendary"), cogs.get("mask"), inner_bg=(12, 14, 24, 255), glyph_ratio=0.62)
            elif eid in ("evt_support_all", "evt_support_adjacent", "evt_stat_bonus"):
                im = _compose_in_cog(im, cogs.get("rare"), cogs.get("mask"), inner_bg=(14, 10, 22, 255), glyph_ratio=0.60)
            elif eid in ("evt_grow", "evt_shrink", "evt_hexed_bargain", "evt_plunge", "evt_splash"):
                im = _compose_in_cog(im, cogs.get("unique"), cogs.get("mask"), inner_bg=(0, 0, 0, 0), glyph_ratio=0.52)
            im.save(ev_dir / f"{eid}.png", format="PNG", optimize=True)
            count += 1
        except Exception:
            pass

    for eid, vp in EVENT_VSVG_ICONS.items():
        raw = raw_map.get(vp)
        if not raw:
            continue
        try:
            im = _rasterize_event_vsvg(raw, cogs.get("unique"), cogs.get("mask"), size=64)
            im.save(ev_dir / f"{eid}.png", format="PNG", optimize=True)
            count += 1
        except Exception:
            pass

    egg_src = base_icons / "items" / "item_precious_egg.png"
    if egg_src.exists():
        with Image.open(egg_src) as egg_im:
            egg_im.save(ev_dir / "evt_precious_egg.png", format="PNG", optimize=True)
        count += 1

    # Rasterize Valve's official exit.vsvg_c in warm gold gradient (#FFDFB7 -> #977656) for "Уйти" cards
    leave_path = ev_dir / "evt_leave.png"
    raw_exit = raw_map.get("panorama/images/control_icons/24px/exit.vsvg_c")
    if raw_exit:
        try:
            size = 64
            idx = raw_exit.find(b"<svg")
            end = raw_exit.find(b"</svg>", idx)
            xml = raw_exit[idx : end + 6].decode("utf-8", errors="ignore") if idx >= 0 and end > idx else ""
            clean_xml = re.sub(r"<defs>.*?</defs>", "", xml, flags=re.S)
            tok_re = re.compile(r"[MLHVCZmlhvcz]|-?\d*\.?\d+(?:[eE][+-]?\d+)?")
            glyph_mask = Image.new("L", (size, size), 0)
            scale = (size * 0.88) / 24.0
            ox = (size - 24.0 * scale) / 2.0
            oy = (size - 24.0 * scale) / 2.0
            for d_attr in re.findall(r'\bd="([^"]+)"', clean_xml):
                path_mask = Image.new("L", (size, size), 0)
                tokens = tok_re.findall(d_attr)
                i = 0
                cmd = ""
                cur_x = cur_y = start_x = start_y = 0.0
                poly: list[tuple[float, float]] = []

                def flush_poly() -> None:
                    nonlocal path_mask
                    if len(poly) >= 3:
                        pts = [(ox + px * scale, oy + py * scale) for px, py in poly]
                        sub = Image.new("L", (size, size), 0)
                        ImageDraw.Draw(sub).polygon(pts, fill=255)
                        path_mask = ImageChops.difference(path_mask, sub)

                while i < len(tokens):
                    t = tokens[i]
                    if t.isalpha():
                        cmd = t
                        i += 1
                        if cmd in ("Z", "z"):
                            flush_poly()
                            poly = []
                            cur_x, cur_y = start_x, start_y
                        continue
                    try:
                        if cmd in ("M", "m"):
                            flush_poly()
                            x, y = float(tokens[i]), float(tokens[i + 1])
                            i += 2
                            cur_x, cur_y = (x, y) if cmd == "M" else (cur_x + x, cur_y + y)
                            start_x, start_y = cur_x, cur_y
                            poly = [(cur_x, cur_y)]
                            cmd = "L" if cmd == "M" else "l"
                        elif cmd in ("L", "l"):
                            x, y = float(tokens[i]), float(tokens[i + 1])
                            i += 2
                            cur_x, cur_y = (x, y) if cmd == "L" else (cur_x + x, cur_y + y)
                            poly.append((cur_x, cur_y))
                        elif cmd in ("H", "h"):
                            x = float(tokens[i])
                            i += 1
                            cur_x = x if cmd == "H" else cur_x + x
                            poly.append((cur_x, cur_y))
                        elif cmd in ("V", "v"):
                            y = float(tokens[i])
                            i += 1
                            cur_y = y if cmd == "V" else cur_y + y
                            poly.append((cur_x, cur_y))
                        elif cmd in ("C", "c"):
                            x1, y1, x2, y2, x3, y3 = [float(tokens[i + k]) for k in range(6)]
                            i += 6
                            if cmd == "c":
                                x1, y1 = cur_x + x1, cur_y + y1
                                x2, y2 = cur_x + x2, cur_y + y2
                                x3, y3 = cur_x + x3, cur_y + y3
                            for step in range(1, 7):
                                u = step / 6.0
                                mu = 1.0 - u
                                poly.append((
                                    mu**3 * cur_x + 3 * mu**2 * u * x1 + 3 * mu * u**2 * x2 + u**3 * x3,
                                    mu**3 * cur_y + 3 * mu**2 * u * y1 + 3 * mu * u**2 * y2 + u**3 * y3,
                                ))
                            cur_x, cur_y = x3, y3
                        else:
                            i += 1
                    except (IndexError, ValueError):
                        break
                flush_poly()
                glyph_mask = ImageChops.lighter(glyph_mask, path_mask)
            im_l = Image.new("RGBA", (size, size), (0, 0, 0, 0))
            lpx = im_l.load()
            mpx = glyph_mask.load()
            for y in range(size):
                t = y / max(1, size - 1)
                r = int(round(255 * (1 - t) + 151 * t))
                g = int(round(223 * (1 - t) + 118 * t))
                b = int(round(183 * (1 - t) + 86 * t))
                for x in range(size):
                    a = mpx[x, y]
                    if a:
                        lpx[x, y] = (r, g, b, a)
            im_l.save(leave_path, format="PNG", optimize=True)
            count += 1
        except Exception:
            pass

    return count


SIDESHOW_MINIMAP_MAP: dict[str, str] = {
    "mystery_box": "mystery_box_arena_tga_",
    "hero_cannonball": "hero_cannonball_arena_tga_",
    "rolling_globe": "rolling_globe_arena_tga_",
    "unicycle_derby": "unicycle_track_tga_",
    "balance_act": "tight_rope_arena_tga_",
    "big_top_brawl": "player_battle_arena_tga_",
}


def extract_sideshow_minimaps(dota_path: str = DEFAULT_DOTA_PATH, icons_dir: Path | None = None) -> int:
    """Extract the 6 official Dark Carnival sideshow minimap overviews (48x48 RGB PNG) for exact arena identification."""
    overviews = Path(dota_path) / "game" / "dota_addons" / "dark_carnival" / "materials" / "overviews"
    if not overviews.is_dir():
        return 0
    out_dir = (icons_dir or (USER_DATA_DIR / "icons")) / "sideshows"
    out_dir.mkdir(parents=True, exist_ok=True)
    count = 0
    for sid, prefix in SIDESHOW_MINIMAP_MAP.items():
        matches = sorted(overviews.glob(f"{prefix}*.vtex_c"))
        if not matches:
            continue
        try:
            im = decode_vtex_c(matches[0].read_bytes()).convert("RGB")
            im = im.resize((48, 48), Image.Resampling.BILINEAR)
            im.save(out_dir / f"{sid}.png", format="PNG", optimize=True)
            count += 1
        except Exception:
            pass
    return count


def build_splashy_stats_atlas(dota_path: str = DEFAULT_DOTA_PATH, out_path: Path | None = None) -> bool:
    """Build 24-template float32 atlas (156x16 each: 12 RU + 12 EN) using Dota 2's reaver-regular.otf for Splashy."""
    from PIL import ImageFont

    font_path = Path(dota_path) / "game" / "dota" / "panorama" / "fonts" / "reaver-regular.otf"
    if not font_path.exists():
        return False
    target = out_path or (DATA_DIR / "splashy_stats.bin")
    from .extract_db import _load_loc_tokens
    fonts = Path(os.environ.get("WINDIR","C:/Windows")) / "Fonts"
    languages = [("russian",font_path),("english",font_path),("schinese",fonts/"msyh.ttc"),("tchinese",fonts/"msjh.ttc")]
    names = [f"resource/localization/dark_carnival_game_mode_{lang}.txt" for lang, _ in languages]
    game = Path(dota_path) / "game"
    packed = read_vpk_files(str(game/"dota/pak01_dir.vpk"), names)
    lines = []
    for (lang, face), name in zip(languages, names):
        addon = game/"dota_addons/dark_carnival/resource"/f"addon_{lang}.txt"
        tokens = _load_loc_tokens([packed.get(name,b""), addon.read_bytes() if addon.exists() else b""])
        for event in ("plunge", "splash"):
            gains, losses = [], []
            stats = ("str","agi","int")
            for idx, stat in enumerate(stats):
                other = stats[(idx+1)%3]
                def parts(first, second):
                    key = f"npc_dota_dark_carnival_funhouse_event_npc_splashy_{event}_{first}_{second}_description"
                    text = tokens[key]
                    if lang=="english":
                        gain, loss = text.split(" and ",1); return gain, "and "+loss
                    if lang=="russian":
                        gain, loss = text.split(", ",1); return gain+",",loss
                    if lang=="schinese":
                        return text.split("，",1)
                    gain, loss=text.split("並失去",1); return gain.strip(),"並失去"+loss
                gains.append(parts(stat,other)[0]); losses.append(parts(other,stat)[1])
            lines.extend((text,face) for text in gains + losses)
    W, H = 156, 16
    buf = bytearray()
    for text, face in lines:
        font = ImageFont.truetype(str(face), 23)
        im = Image.new("L", (W * 2, H * 2), 0)
        dr = ImageDraw.Draw(im)
        bb = dr.textbbox((0, 0), text, font=font)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        dr.text(((W * 2 - tw) / 2 - bb[0], (H * 2 - th) / 2 - bb[1]), text, fill=255, font=font)
        im = im.resize((W, H), Image.Resampling.BILINEAR)
        vals = [float(v) for v in im.getdata()]
        mean = sum(vals) / len(vals)
        vals = [v - mean for v in vals]
        norm = math.sqrt(sum(v * v for v in vals)) or 1.0
        vals = [v / norm for v in vals]
        buf.extend(struct.pack(f"<{len(vals)}f", *vals))
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(bytes(buf))
    return True


def extract_all_icons(
    dota_path: str = DEFAULT_DOTA_PATH,
    db_path: Path = DB_PATH,
    icons_dir: Path | None = None,
) -> dict[str, Any]:
    """Extract hero, item, antique, and souvenir icons locally to icons_dir and update db JSON."""
    if icons_dir is None and db_path == DB_PATH:
        from .prepare_bundle import prepare
        bundle = prepare(dota_path, export=True)
        counts = {category: len(list((bundle / "icons" / category).glob("*.png")))
                  for category in ("heroes", "hero_mini", "items", "item_states", "souvenirs", "abilities", "events", "sideshows")}
        return {"counts": counts, "missing_count": 0, "missing_sample": [], "decode_errors": []}
    dota_root = Path(dota_path)
    vpk_path = dota_root / "game" / "dota" / "pak01_dir.vpk"
    if not vpk_path.exists() or not db_path.exists():
        raise FileNotFoundError(f"Required source missing: {vpk_path} or {db_path}")

    out_icons = icons_dir or (USER_DATA_DIR / "icons")
    db = json.loads(db_path.read_text(encoding="utf-8"))
    vpk_idx = _index_vpk_images(str(vpk_path))
    by_basename: dict[str, list[str]] = {}
    for low, canon in vpk_idx.items():
        bn = low.rsplit("/", 1)[-1]
        by_basename.setdefault(bn, []).append(canon)

    tex_hints = _load_texture_hints(dota_root, vpk_path)

    # Plan extraction: vpk_path -> list of (output_file, web_url, db_cat, entity_id)
    jobs_by_vpk: dict[str, list[tuple[Path, str, str, str]]] = {}
    missing: list[str] = []

    for sub in ("heroes", "hero_mini", "items", "item_states", "souvenirs", "abilities"):
        (out_icons / sub).mkdir(parents=True, exist_ok=True)

    for hid, hobj in db.get("heroes", {}).items():
        vp = _resolve_icon_vpk_path(hid, "hero", "", vpk_idx, by_basename)
        if vp:
            jobs_by_vpk.setdefault(vp, []).append((out_icons / "heroes" / f"{hid}.png", f"/icons/heroes/{hid}.png", "heroes", hid))
        else:
            missing.append(f"hero:{hid}")
        # Extract official 32x32 hero mini-icon used in Strange Exchange achievement tooltips (Hero Challenge auto-sync)
        mini_key = f"panorama/images/heroes/icons/npc_dota_hero_{hid}_png.vtex_c"
        if mini_key in vpk_idx:
            jobs_by_vpk.setdefault(vpk_idx[mini_key], []).append(
                (out_icons / "hero_mini" / f"{hid}.png", f"/icons/hero_mini/{hid}.png", "hero_mini", hid)
            )
        else:
            missing.append(f"hero_mini:{hid}")
        # Also extract official Arcana, Persona, and Carnival alternate portraits (e.g. Axe Unleashed, CM Wolf, Lina Arcana)
        for suffix in ("alt", "alt1", "alt2", "persona1", "persona2", "carnival"):
            alt_key = f"panorama/images/heroes/npc_dota_hero_{hid}_{suffix}_png.vtex_c"
            if alt_key in vpk_idx:
                alt_vp = vpk_idx[alt_key]
                jobs_by_vpk.setdefault(alt_vp, []).append(
                    (out_icons / "heroes" / f"{hid}__{suffix}.png", f"/icons/heroes/{hid}__{suffix}.png", "heroes_alt", hid)
                )

        for group in ("abilities", "augment_abilities"):
            for idx_ab, ab in enumerate(hobj.get(group, [])):
                ab_id = ab["id"]
                hint = ab.get("texture", "") or tex_hints.get(ab_id, "")
                avp = _resolve_icon_vpk_path(ab_id, "ability", hint, vpk_idx, by_basename)
                if avp:
                    jobs_by_vpk.setdefault(avp, []).append(
                        (out_icons / "abilities" / f"{ab_id}.png", f"/icons/abilities/{ab_id}.png",
                         "abilities", f"{hid}:{group}:{idx_ab}")
                    )
                else:
                    missing.append(f"ability:{ab_id}")

    for iid in db.get("items", {}):
        hint = tex_hints.get(iid, "") or FALLBACK_TEX_HINTS.get(iid, "")
        vp = _resolve_icon_vpk_path(iid, "item", hint, vpk_idx, by_basename)
        if not vp and iid.startswith("item_recipe_"):
            vp = vpk_idx.get("panorama/images/items/recipe_png.vtex_c")
        if not vp and iid in FALLBACK_TEX_HINTS:
            vp = _resolve_icon_vpk_path(iid, "item", FALLBACK_TEX_HINTS[iid], vpk_idx, by_basename)
        if vp:
            jobs_by_vpk.setdefault(vp, []).append((out_icons / "items" / f"{iid}.png", f"/icons/items/{iid}.png", "items", iid))
        else:
            missing.append(f"item:{iid}")
        # Extract official alternate-state icons for toggleable items (Power Treads / Treads of Ermacor / Vambrace STR/AGI/INT, Armlet/Radiance/Basilius/Buckler/Tranquils active/inactive, etc.)
        base_name = iid[5:] if iid.startswith("item_") else iid
        cand_bases = [base_name]
        if base_name.startswith("dc_"):
            cand_bases.append(base_name[3:])
        for state_sfx in ("str", "agi", "int", "agi_colorblind", "active", "inactive", "empty"):
            state_vp = ""
            for cb in cand_bases:
                for pref in ("panorama/images/items/dark_carnival_game_mode/", "panorama/images/items/"):
                    sk = f"{pref}{cb}_{state_sfx}_png.vtex_c"
                    if sk in vpk_idx and vpk_idx[sk] != vp:
                        state_vp = vpk_idx[sk]
                        break
                if state_vp:
                    break
            if state_vp:
                jobs_by_vpk.setdefault(state_vp, []).append(
                    (out_icons / "item_states" / f"{iid}__{state_sfx}.png", f"/icons/item_states/{iid}__{state_sfx}.png", "item_states", iid)
                )

    for sid in db.get("souvenirs", {}):
        vp = _resolve_icon_vpk_path(sid, "souvenir", tex_hints.get(sid, ""), vpk_idx, by_basename)
        if vp:
            jobs_by_vpk.setdefault(vp, []).append((out_icons / "souvenirs" / f"{sid}.png", f"/icons/souvenirs/{sid}.png", "souvenirs", sid))
        else:
            missing.append(f"souvenir:{sid}")

    # Read all required VTEX files from VPK in a single pass!
    raw_map = read_vpk_files(str(vpk_path), jobs_by_vpk.keys())
    counts = {"heroes": 0, "heroes_alt": 0, "hero_mini": 0, "items": 0, "item_states": 0, "souvenirs": 0, "abilities": 0}
    decode_errors: list[str] = []

    for vp, targets in jobs_by_vpk.items():
        raw = raw_map.get(vp)
        if not raw:
            missing.append(vp)
            continue
        try:
            im = decode_vtex_c(raw)
        except Exception as exc:
            decode_errors.append(f"{vp}: {exc}")
            continue
        for out_file, web_url, cat, eid in targets:
            im.save(out_file, format="PNG", optimize=True)
            if cat == "abilities":
                hid, group, idx_s = eid.split(":")
                db["heroes"][hid][group][int(idx_s)]["cdn_image"] = web_url
            elif cat not in ("heroes_alt", "hero_mini", "item_states"):
                db[cat][eid]["cdn_image"] = web_url
            counts[cat] += 1

    db_path.write_text(json.dumps(db, ensure_ascii=False, indent=2), encoding="utf-8", newline="\n")
    ev_count = extract_event_icons(dota_path, icons_dir=out_icons)
    counts["events"] = ev_count
    counts["sideshows"] = extract_sideshow_minimaps(dota_path, icons_dir=out_icons)
    return {
        "counts": counts,
        "missing_count": len(missing),
        "missing_sample": missing[:20],
        "decode_errors": decode_errors[:10],
    }


def extract_dota_item_icons(
    dota_path: str,
    dota_items_path: Path,
    icons_dir: Path,
) -> dict[str, Any]:
    """Extract standard Dota 2 5v5 item icons + state variants to icons/dota_items/, reusing identical icons/items/ PNGs."""
    dota_root = Path(dota_path)
    vpk_path = dota_root / "game" / "dota" / "pak01_dir.vpk"
    if not vpk_path.is_file() or not dota_items_path.is_file():
        raise FileNotFoundError(f"Required source missing: {vpk_path} or {dota_items_path}")

    catalog = json.loads(dota_items_path.read_text(encoding="utf-8"))
    items = catalog.get("items", {})
    vpk_idx = _index_vpk_images(str(vpk_path))

    out_dir = icons_dir / "dota_items"
    out_dir.mkdir(parents=True, exist_ok=True)
    dc_items_dir = icons_dir / "items"
    dc_states_dir = icons_dir / "item_states"

    # Extra state textures for normal Dota 2 items (Bottle runes/charges, Treads, Armlet, Radiance, Wards, Recipe scroll, etc.)
    state_suffixes = (
        "str", "agi", "int", "agi_colorblind",
        "active", "inactive", "empty", "medium", "small",
        "doubledamage", "haste", "illusion", "invisibility", "regeneration", "arcane", "bounty", "water", "shield",
        "sentry", "scroll",
    )

    jobs_by_vpk: dict[str, list[tuple[Path, str, str, bool]]] = {}
    missing: list[str] = []
    reused = 0

    for iid, obj in items.items():
        tex = str(obj.get("texture") or (iid[5:] if iid.startswith("item_") else iid)).strip().lower()
        short = (iid[5:] if iid.startswith("item_") else iid).lower()
        vp = ""
        for cand_name in (tex, short):
            key = f"panorama/images/items/{cand_name}_png.vtex_c"
            if key in vpk_idx:
                vp = vpk_idx[key]
                break
        if not vp:
            missing.append(iid)
            continue

        # Reuse existing Dark Carnival icon if it exists and is NOT a Dark Carnival custom override
        dc_override_key = f"panorama/images/items/dark_carnival_game_mode/{short}_png.vtex_c"
        dc_existing = dc_items_dir / f"{iid}.png"
        if dc_existing.is_file() and dc_override_key not in vpk_idx:
            obj["cdn_image"] = f"/icons/items/{iid}.png"
            reused += 1
        else:
            obj["cdn_image"] = f"/icons/dota_items/{iid}.png"
            jobs_by_vpk.setdefault(vp, []).append((out_dir / f"{iid}.png", iid, "", True))

        # Extract normal Dota state variants (only if not already covered in icons/item_states/)
        for sfx in state_suffixes:
            for cand_name in dict.fromkeys((tex, short)):
                sk = f"panorama/images/items/{cand_name}_{sfx}_png.vtex_c"
                if sk in vpk_idx and vpk_idx[sk] != vp:
                    if not (dc_states_dir / f"{iid}__{sfx}.png").is_file():
                        jobs_by_vpk.setdefault(vpk_idx[sk], []).append((out_dir / f"{iid}__{sfx}.png", iid, sfx, False))
                    break

    raw_map = read_vpk_files(str(vpk_path), jobs_by_vpk.keys())
    extracted = 0
    states = 0
    decode_errors: list[str] = []

    for vp, targets in jobs_by_vpk.items():
        raw = raw_map.get(vp)
        if not raw:
            missing.append(vp)
            continue
        try:
            im = decode_vtex_c(raw)
        except Exception as exc:
            decode_errors.append(f"{vp}: {exc}")
            continue
        for out_file, _iid, _sfx, is_primary in targets:
            im.save(out_file, format="PNG", optimize=True)
            if is_primary:
                extracted += 1
            else:
                states += 1

    dota_items_path.write_text(json.dumps(catalog, ensure_ascii=False, indent=2), encoding="utf-8", newline="\n")
    return {
        "reused": reused,
        "extracted": extracted,
        "states": states,
        "missing_count": len(missing),
        "missing_sample": missing[:20],
        "decode_errors": decode_errors[:10],
    }


if __name__ == "__main__":
    from .prepare_bundle import main
    main()
