"""Extract official Dota 2 Dark Carnival (Midway of Madness) game data from local files."""

from __future__ import annotations

import json
import os
import re
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from ._paths import DB_PATH, DEFAULT_DOTA_PATH
from .vpk_kv import decode_vdata_file, parse_kv1, read_vpk_files

CDN_HERO_BASE = "https://cdn.cloudflare.steamstatic.com/apps/dota2/images/dota_react/heroes"
CDN_ITEM_BASE = "https://cdn.cloudflare.steamstatic.com/apps/dota2/images/dota_react/items"

ATTR_MAP = {
    "DOTA_ATTRIBUTE_STRENGTH": "str",
    "DOTA_ATTRIBUTE_AGILITY": "agi",
    "DOTA_ATTRIBUTE_INTELLECT": "int",
    "DOTA_ATTRIBUTE_ALL": "all",
}

# NOTE: Only items officially listed in dark_carnival_game_mode_item_pool.vdata_c (m_Antiques / m_Items)
# are craftable in live Midway of Madness shops! Unused prototype items in npc_items_custom.txt
# (e.g. Crusader's Sabatons, Bronze Legion Gauntlets, Mistwoods Striders, Ofrenda, etc.) cannot be crafted
# because their recipes never roll in the shop — we intentionally exclude them!


def _clean_dota_html(text: str) -> str:
    if not text:
        return ""
    text = text.replace("\\n", "\n")
    text = re.sub(r"<br\s*/?>", "\n", text, flags=re.I)
    text = re.sub(r"<h1[^>]*>(.*?)</h1>", r"\n[\1] ", text, flags=re.I | re.S)
    text = re.sub(r"<[^>]+>", "", text)
    text = text.replace("%%", "%")
    text = re.sub(r"[ \t]+", " ", text)
    text = re.sub(r"\n{3,}", "\n\n", text)
    return text.strip()


def _extract_ability_values(entry: dict[str, Any]) -> dict[str, str]:
    vals: dict[str, str] = {}
    av = entry.get("AbilityValues")
    if isinstance(av, dict):
        for k, v in av.items():
            if isinstance(v, dict):
                raw_v = v.get("value", "")
            else:
                raw_v = str(v)
            if raw_v:
                vals[k.lower()] = str(raw_v).strip()
    sp = entry.get("AbilitySpecial")
    if isinstance(sp, dict):
        for _, block in sp.items():
            if isinstance(block, dict):
                for k, v in block.items():
                    if k != "var_type" and isinstance(v, str):
                        vals[k.lower()] = v.strip()
    for direct_key in ("AbilityCooldown", "AbilityManaCost", "AbilityCastRange", "AbilityDuration"):
        if direct_key in entry and isinstance(entry[direct_key], str):
            vals[direct_key.lower()] = entry[direct_key].strip()
    return vals


def _interpolate(text: str, values: dict[str, str]) -> str:
    if not text:
        return ""

    def repl(m: re.Match[str]) -> str:
        key = m.group(1).lower()
        if key in values:
            return values[key]
        return m.group(0)

    out = re.sub(r"%([a-zA-Z0-9_]+)%", repl, text)
    return _clean_dota_html(out)


def _load_loc_tokens(raw_bytes_list: list[bytes]) -> dict[str, str]:
    tokens: dict[str, str] = {}
    for raw in raw_bytes_list:
        if not raw:
            continue
        if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
            text = raw.decode("utf-16", errors="replace")
        else:
            text = raw.decode("utf-8-sig", errors="replace")
        parsed = parse_kv1(text)
        lang_block = parsed.get("lang") or next(iter(parsed.values()), {})
        tok_block = lang_block.get("Tokens", {}) if isinstance(lang_block, dict) else {}
        if isinstance(tok_block, dict):
            for k, v in tok_block.items():
                if isinstance(v, str):
                    clean_v = re.sub(r"^#\|[^|]+\|#", "", v)
                    lk = k.lower()
                    tokens[lk] = clean_v
                    if len(lk) > 2 and lk[-2] == ":" and lk[-1] in "nfmp":
                        base_k = lk[:-2]
                        if base_k not in tokens:
                            tokens[base_k] = clean_v
    return tokens


def _loc(ru: dict[str, str], en: dict[str, str], key: str, default: str = "") -> tuple[str, str]:
    lk = key.lower()
    v_en = en.get(lk, "")
    v_ru = ru.get(lk, "") or v_en
    if not v_en and v_ru:
        v_en = v_ru
    return (v_ru or default, v_en or default)


def _pretty_id(raw_id: str, prefixes: tuple[str, ...]) -> str:
    s = raw_id
    for p in prefixes:
        if s.startswith(p):
            s = s[len(p) :]
    return s.replace("_", " ").strip().title()


def _parse_int(val: Any, default: int = 0) -> int:
    try:
        return int(float(str(val).split()[0]))
    except Exception:
        return default


def _format_num_str(raw: str) -> str:
    # Strip ugly trailing zeroes like 5.000000 -> 5
    parts = []
    for tok in raw.split():
        if re.fullmatch(r"-?\d+\.\d+", tok):
            tok = tok.rstrip("0").rstrip(".")
        parts.append(tok)
    return " ".join(parts)


STAT_RU_EXACT = {
    "attack speed pct": "к скорости атаки (%)",
    "movement speed pct": "к скорости передвижения (%)",
    "magical armor": "к сопротивлению магии (%)",
    "spell resist": "Сопротивление магии",
    "debuff amp": "Усиление дебаффов",
    "aoe bonus": "к радиусу заклинаний",
    "aoe armor": "к броне ауры",
    "aoe mres": "% к сопр. магии ауры",
    "aoe radius": "радиус ауры",
    "spell damage": "к урону заклинаний",
    "physical damage": "к физ. урону",
    "damage per kill": "урона за убийство",
    "damage per assist": "урона за помощь",
    "damage (ranged)": "к урону (дальний бой)",
    "damage (melee)": "к урону (ближний бой)",
    "damage": "к урону",
    "heal": "лечения",
    "health regen": "к регену HP",
    "mana regen": "к регену маны",
    "health": "к здоровью",
    "armor": "к броне",
    "intellect": "к интеллекту",
    "strength": "к силе",
    "agility": "к ловкости",
    "agi active": "к ловкости (активно)",
    "attack speed": "к скорости атаки",
    "movement": "к скорости передвижения",
    "selected attrib": "к выбранному атрибуту",
    "selected health": "к здоровью (выбор)",
    "selected health regen": "к регену HP (выбор)",
    "selected mana regen": "к регену маны (выбор)",
    "selected max mana percentage": "% к макс. мане (выбор)",
    "max mana percentage": "% к макс. мане",
    "max mana": "к макс. мане",
    "projectile speed": "к скорости снаряда",
    "passenger radius": "радиус захвата",
    "ms duration": "сек. ускорения",
    "chance": "% шанс срабатывания",
    "chance damage": "урона от прока",
    "chance damage illu": "урона иллюзий от прока",
    "mistwoods wayfarer redirect chance": "Шанс перенаправления атаки",
}


def _translate_stat_label(label: str) -> str:
    low = label.strip().lower()
    if low in STAT_RU_EXACT:
        return STAT_RU_EXACT[low]
    return label


def _summarize_stats(entry: dict[str, Any], values: dict[str, str], ru: dict[str, str], en: dict[str, str], item_id: str) -> list[str]:
    stats: list[str] = []
    # Map common Valve $stat tokens (longest first so $mana doesn't clobber $mana_regen)
    dollar_map = {
        "$cooldown_reduction": "Снижение перезарядки",
        "$status_resistance": "Сопротивление эффектам",
        "$spell_lifesteal": "Вампиризм заклинаниями",
        "$restoration_amp": "Усиление восстановления",
        "$slow_resistance": "Сопротивление замедлениям",
        "$attack_range": "Дальность атаки",
        "$move_speed": "Скорость передвижения",
        "$cast_range": "Дальность способностей",
        "$mana_regen": "Реген маны",
        "$spell_amp": "Усиление заклинаний",
        "$lifesteal": "Вампиризм",
        "$hp_regen": "Реген HP",
        "$evasion": "Уклонение",
        "$damage": "Урон",
        "$health": "Здоровье",
        "$attack": "Скорость атаки",
        "$armor": "Броня",
        "$mana": "Мана",
        "$str": "Сила",
        "$agi": "Ловкость",
        "$int": "Интеллект",
        "$all": "Ко всем атрибутам",
        "$cdr": "Снижение перезарядки",
    }
    sorted_dollars = sorted(dollar_map.items(), key=lambda x: len(x[0]), reverse=True)
    prefix = f"dota_tooltip_ability_{item_id.lower()}_"
    seen: set[str] = set()
    for k, raw_v in values.items():
        if not raw_v or raw_v == "0":
            continue
        v = _format_num_str(raw_v)
        tok_ru, tok_en = _loc(ru, en, prefix + k)
        label = tok_ru or tok_en
        if label:
            clean = label.strip()
            for d_tok, nice in sorted_dollars:
                if d_tok in clean:
                    clean = clean.replace(d_tok, nice)
            clean = re.sub(r"\$([a-z_]+)", lambda m: m.group(1).replace("_", " "), clean)
            if clean.startswith("+%") or clean.startswith("%+"):
                rest = _translate_stat_label(clean[2:].strip())
                line = f"+{v}% {rest}"
            elif clean.startswith("+"):
                rest = _translate_stat_label(clean[1:].strip())
                line = f"+{v} {rest}"
            elif clean.startswith("%"):
                rest = _translate_stat_label(clean[1:].strip())
                line = f"{rest} {v}%"
            elif clean.endswith(":"):
                rest = _translate_stat_label(clean[:-1].strip())
                line = f"{rest}: {v}"
            else:
                rest = _translate_stat_label(clean)
                line = f"{rest}: {v}"
            if line not in seen:
                seen.add(line)
                stats.append(line)
        elif k.startswith("bonus_"):
            nice_k = _translate_stat_label(k[6:].replace("_", " "))
            line = f"+{v} {nice_k}"
            if line not in seen:
                seen.add(line)
                stats.append(line)
        if len(stats) >= 8:
            break
    return stats


def extract_database(dota_path: str = DEFAULT_DOTA_PATH, output_path: Path = DB_PATH) -> dict[str, Any]:
    """Read local Dota 2 Dark Carnival files and write structured data/dark_carnival_db.json."""
    dota_root = Path(dota_path)
    vpk_path = dota_root / "game" / "dota" / "pak01_dir.vpk"
    addon_npc = dota_root / "game" / "dota_addons" / "dark_carnival" / "scripts" / "npc"

    if not vpk_path.exists():
        raise FileNotFoundError(f"Dota 2 VPK not found at: {vpk_path}")
    if not addon_npc.exists():
        raise FileNotFoundError(f"Dark Carnival addon folder not found at: {addon_npc}")

    vpk_targets = [
        "scripts/dark_carnival_game_mode_item_pool.vdata_c",
        "scripts/events/dark_carnival/blessings.vdata_c",
        "scripts/npc/items.txt",
        "scripts/npc/npc_heroes.txt",
        "resource/localization/dota_english.txt",
        "resource/localization/dota_russian.txt",
        "resource/localization/abilities_english.txt",
        "resource/localization/abilities_russian.txt",
        "resource/localization/dark_carnival_game_mode_english.txt",
        "resource/localization/dark_carnival_game_mode_russian.txt",
    ]
    vpk_data = read_vpk_files(str(vpk_path), vpk_targets)

    addon_res = dota_root / "game" / "dota_addons" / "dark_carnival" / "resource"
    addon_en_path = addon_res / "addon_english.txt"
    addon_ru_path = addon_res / "addon_russian.txt"

    en_tokens = _load_loc_tokens(
        [
            vpk_data.get("resource/localization/dota_english.txt", b""),
            vpk_data.get("resource/localization/abilities_english.txt", b""),
            vpk_data.get("resource/localization/dark_carnival_game_mode_english.txt", b""),
            addon_en_path.read_bytes() if addon_en_path.exists() else b"",
        ]
    )
    ru_tokens = _load_loc_tokens(
        [
            vpk_data.get("resource/localization/dota_russian.txt", b""),
            vpk_data.get("resource/localization/abilities_russian.txt", b""),
            vpk_data.get("resource/localization/dark_carnival_game_mode_russian.txt", b""),
            addon_ru_path.read_bytes() if addon_ru_path.exists() else b"",
        ]
    )

    # 1. Decode Hero Item Pools from VDATA
    raw_pools = decode_vdata_file(vpk_data["scripts/dark_carnival_game_mode_item_pool.vdata_c"])

    # 2. Parse Per-Hero Base Files (modern Dota 2 uses #base heroes/npc_dota_hero_*.txt) & Custom Overrides
    hero_vpk_paths = [
        f"scripts/npc/heroes/{(pool_obj.get('m_sHeroName') or f'npc_dota_hero_{hid}')}.txt"
        for hid, pool_obj in raw_pools.items()
        if hid != "generic_data_type" and isinstance(pool_obj, dict)
    ]
    hero_files_raw = read_vpk_files(str(vpk_path), hero_vpk_paths)
    base_heroes_kv: dict[str, dict[str, Any]] = {}
    for raw_b in hero_files_raw.values():
        parsed = parse_kv1(raw_b.decode("utf-8-sig", errors="replace")).get("DOTAHeroes", {})
        for hk, hv in parsed.items():
            if isinstance(hv, dict):
                base_heroes_kv[hk] = hv

    raw_custom_heroes = parse_kv1((addon_npc / "npc_heroes_custom.txt").read_text(encoding="utf-8-sig")).get(
        "DOTAHeroes", {}
    )
    custom_heroes_kv: dict[str, dict[str, Any]] = {}
    for k, v in raw_custom_heroes.items():
        if isinstance(v, dict):
            custom_heroes_kv[k] = v
            ov = str(v.get("override_hero") or "").strip()
            if ov:
                custom_heroes_kv[ov] = v

    custom_abilities_kv: dict[str, dict[str, Any]] = {}
    cust_ab_path = addon_npc / "npc_abilities_custom.txt"
    if cust_ab_path.exists():
        raw_ca = parse_kv1(cust_ab_path.read_text(encoding="utf-8-sig")).get("DOTAAbilities", {})
        for k, v in raw_ca.items():
            if isinstance(v, dict):
                custom_abilities_kv[k] = v

    # 3. Parse Base Items + Custom Dark Carnival Items
    base_items_kv = parse_kv1(vpk_data["scripts/npc/items.txt"].decode("utf-8-sig", errors="replace")).get(
        "DOTAAbilities", {}
    )
    custom_items_kv = parse_kv1((addon_npc / "npc_items_custom.txt").read_text(encoding="utf-8-sig")).get(
        "DOTAAbilities", {}
    )
    relics_kv = parse_kv1((addon_npc / "npc_items_relics.txt").read_text(encoding="utf-8-sig")).get(
        "DOTAAbilities", {}
    )
    affixes_kv = parse_kv1((addon_npc / "npc_items_affixes.txt").read_text(encoding="utf-8-sig")).get(
        "DOTAAbilities", {}
    )
    souvenir_affixes_kv = parse_kv1(
        (addon_npc / "npc_items_souvenir_affixes.txt").read_text(encoding="utf-8-sig")
    ).get("DOTAAbilities", {})

    # Merge items (custom overrides base)
    merged_items_kv: dict[str, dict[str, Any]] = {}
    for k, v in base_items_kv.items():
        if isinstance(v, dict) and k != "Version":
            merged_items_kv[k] = dict(v)
    custom_item_ids: set[str] = set()
    for k, v in custom_items_kv.items():
        if isinstance(v, dict) and k != "Version":
            custom_item_ids.add(k)
            if k in merged_items_kv:
                merged_items_kv[k].update(v)
            else:
                merged_items_kv[k] = dict(v)

    # Track hero pools per item & per souvenir
    antique_ids: set[str] = set()
    item_heroes_pool: dict[str, list[str]] = {}
    souvenir_heroes_primary: dict[str, list[str]] = {}
    souvenir_heroes_flex: dict[str, list[str]] = {}

    heroes_out: dict[str, dict[str, Any]] = {}
    for hero_id, pool_obj in raw_pools.items():
        if hero_id == "generic_data_type" or not isinstance(pool_obj, dict):
            continue
        npc_name = pool_obj.get("m_sHeroName") or f"npc_dota_hero_{hero_id}"
        base_h = base_heroes_kv.get(npc_name, {}) if isinstance(base_heroes_kv.get(npc_name), dict) else {}
        cust_h = custom_heroes_kv.get(npc_name, {}) if isinstance(custom_heroes_kv.get(npc_name), dict) else {}

        attr_raw = cust_h.get("AttributePrimary") or base_h.get("AttributePrimary") or ""
        attr = ATTR_MAP.get(attr_raw, "all")
        name_ru, name_en = _loc(ru_tokens, en_tokens, npc_name, _pretty_id(hero_id, ()))

        p_items = list((pool_obj.get("m_Items") or {}).get("m_vecItemNames") or [])
        p_antiques = list((pool_obj.get("m_Antiques") or {}).get("m_vecItemNames") or [])
        p_souvenirs = list((pool_obj.get("m_Souvenirs") or {}).get("m_vecItemNames") or [])
        p_flex = list((pool_obj.get("m_FlexSouvenirPool") or {}).get("m_vecItemNames") or [])

        for iid in p_items:
            item_heroes_pool.setdefault(iid, []).append(hero_id)
        for aid in p_antiques:
            antique_ids.add(aid)
            item_heroes_pool.setdefault(aid, []).append(hero_id)
        for sid in p_souvenirs:
            souvenir_heroes_primary.setdefault(sid, []).append(hero_id)
        for sid in p_flex:
            souvenir_heroes_flex.setdefault(sid, []).append(hero_id)

        # Collect hero core Q / W / E / R abilities (slots 1, 2, 3, 6; plus slot 4/5 if non-innate)
        slot_keys = {1: "Q", 2: "W", 3: "E", 4: "D", 5: "F", 6: "R"}
        abilities: list[dict[str, Any]] = []
        for slot in (1, 2, 3, 6):
            ab_id = cust_h.get(f"Ability{slot}") or base_h.get(f"Ability{slot}") or ""
            if not ab_id or ab_id == "generic_hidden" or ab_id.startswith("special_bonus"):
                continue
            ab_base_id = ab_id[:-3] if ab_id.endswith("_dc") else ab_id
            ab_ru, ab_en = _loc(ru_tokens, en_tokens, f"DOTA_Tooltip_ability_{ab_id}", "")
            if not ab_ru and ab_base_id != ab_id:
                ab_ru, ab_en = _loc(ru_tokens, en_tokens, f"DOTA_Tooltip_ability_{ab_base_id}", "")
            if not ab_ru:
                ab_ru = ab_en or _pretty_id(ab_base_id, (hero_id + "_", "darkcarnival_"))
            if not ab_en:
                ab_en = _pretty_id(ab_base_id, (hero_id + "_", "darkcarnival_"))
            tex = str((custom_abilities_kv.get(ab_id) or {}).get("AbilityTextureName") or ab_base_id).strip()
            abilities.append(
                {
                    "id": ab_id,
                    "key": slot_keys[slot],
                    "slot": slot,
                    "max_level": 3 if slot == 6 else 4,
                    "name_ru": ab_ru,
                    "name_en": ab_en,
                    "texture": tex,
                }
            )

        heroes_out[hero_id] = {
            "id": hero_id,
            "npc_name": npc_name,
            "name_ru": name_ru,
            "name_en": name_en,
            "attribute": attr,
            "abilities": abilities,
            "pool_items": p_items,
            "pool_antiques": p_antiques,
            "pool_souvenirs": p_souvenirs,
            "pool_flex_souvenirs": p_flex,
            "affixes": [],
            "cdn_image": f"{CDN_HERO_BASE}/{hero_id}.png",
        }

    # 4. Attach Hero Ability Affixes (npc_items_affixes.txt)
    hero_ids_sorted = sorted(heroes_out.keys(), key=len, reverse=True)
    for affix_id, entry in affixes_kv.items():
        if not isinstance(entry, dict) or not affix_id.startswith("item_dark_carnival_affix_"):
            continue
        av = entry.get("AbilityValues")
        if not isinstance(av, dict):
            continue
        # Find matching hero via ability key or affix_id prefix
        matched_hero = None
        ability_changes: list[dict[str, str]] = []
        for ab_key, ab_vals in av.items():
            if isinstance(ab_vals, dict):
                for h_id in hero_ids_sorted:
                    if ab_key.startswith(h_id + "_") or (h_id == "shredder" and ab_key.startswith("shredder_")) or (h_id == "windrunner" and ab_key.startswith("windrunner_")):
                        matched_hero = h_id
                        break
                for stat_k, stat_v in ab_vals.items():
                    v_str = stat_v.get("value", "") if isinstance(stat_v, dict) else str(stat_v)
                    ability_changes.append({"ability": ab_key, "stat": stat_k, "values": v_str})
        if not matched_hero:
            short = affix_id[len("item_dark_carnival_affix_") :]
            for h_id in hero_ids_sorted:
                if short.startswith(h_id + "_"):
                    matched_hero = h_id
                    break
        if matched_hero and ability_changes:
            heroes_out[matched_hero]["affixes"].append(
                {
                    "id": affix_id,
                    "changes": ability_changes,
                }
            )

    # 5. Parse Recipes -> map target item -> list of recipe dicts
    recipes_by_result: dict[str, list[dict[str, Any]]] = {}
    for item_id, entry in merged_items_kv.items():
        if str(entry.get("ItemRecipe", "0")) != "1":
            continue
        result_id = str(entry.get("ItemResult", "")).strip()
        if not result_id:
            continue
        recipe_cost = _parse_int(entry.get("ItemCost", 0))
        reqs_block = entry.get("ItemRequirements")
        if not isinstance(reqs_block, dict):
            continue
        variants: list[list[str]] = []
        for _, req_str in sorted(reqs_block.items()):
            if not isinstance(req_str, str):
                continue
            parts = [p.strip().rstrip("*") for p in req_str.split(";") if p.strip()]
            if parts:
                variants.append(parts)
        if variants:
            recipes_by_result.setdefault(result_id, []).append(
                {
                    "recipe_id": item_id,
                    "recipe_cost": recipe_cost,
                    "variants": variants,
                    "is_custom": item_id in custom_item_ids,
                }
            )

    # Prefer custom recipe if both base and custom exist for the same ItemResult
    canonical_recipes: dict[str, dict[str, Any]] = {}
    for res_id, rlist in recipes_by_result.items():
        customs = [r for r in rlist if r["is_custom"]]
        chosen = customs[-1] if customs else rlist[-1]
        canonical_recipes[res_id] = {
            "recipe_id": chosen["recipe_id"],
            "recipe_cost": chosen["recipe_cost"],
            "variants": chosen["variants"],
        }

    # Build item records (excluding raw item_recipe_* and internal tools)
    items_out: dict[str, dict[str, Any]] = {}
    for item_id, entry in merged_items_kv.items():
        if str(entry.get("ItemRecipe", "0")) == "1":
            continue
        if item_id.startswith("item_dark_carnival_"):
            continue
        if item_id.startswith("item_recipe_"):
            continue

        values = _extract_ability_values(entry)
        name_ru, name_en = _loc(
            ru_tokens,
            en_tokens,
            f"DOTA_Tooltip_Ability_{item_id}",
            _pretty_id(item_id, ("item_dc_", "item_")),
        )
        desc_ru_raw, desc_en_raw = _loc(ru_tokens, en_tokens, f"DOTA_Tooltip_Ability_{item_id}_Description", "")
        desc_ru = _interpolate(desc_ru_raw, values)
        desc_en = _interpolate(desc_en_raw, values)
        stats = _summarize_stats(entry, values, ru_tokens, en_tokens, item_id)

        base_cost = _parse_int(entry.get("ItemCost", 0))
        rec = canonical_recipes.get(item_id)
        # Strictly mark ONLY live VDATA m_Antiques as Antiques (excludes cut prototype item_dc_* files!)
        is_antique = item_id in antique_ids

        # Derive CDN icon name (strip item_ / item_dc_)
        icon_slug = item_id[len("item_") :] if item_id.startswith("item_") else item_id
        if icon_slug.startswith("dc_"):
            icon_slug = icon_slug[3:]

        items_out[item_id] = {
            "id": item_id,
            "name_ru": name_ru,
            "name_en": name_en,
            "cost": base_cost,
            "total_cost": base_cost,
            "is_antique": is_antique,
            "is_custom": item_id in custom_item_ids,
            "recipe": rec,
            "builds_into": [],
            "heroes_pool": sorted(set(item_heroes_pool.get(item_id, []))),
            "description_ru": desc_ru,
            "description_en": desc_en,
            "stats": stats,
            "cdn_image": f"{CDN_ITEM_BASE}/{icon_slug}.png",
        }

    # Compute recursive total_cost and builds_into reverse links
    cost_cache: dict[str, int] = {}

    def compute_cost(iid: str, depth: int = 0) -> int:
        if iid in cost_cache:
            return cost_cache[iid]
        if depth > 8 or iid not in items_out:
            return 0
        it = items_out[iid]
        rec = it.get("recipe")
        if rec and rec.get("variants"):
            primary_variant = rec["variants"][0]
            total = rec["recipe_cost"] + sum(compute_cost(c, depth + 1) for c in primary_variant)
            if total > 0:
                cost_cache[iid] = total
                return total
        cost_cache[iid] = it["cost"]
        return it["cost"]

    for iid, it in items_out.items():
        it["total_cost"] = compute_cost(iid)
        rec = it.get("recipe")
        if rec:
            seen_comp: set[str] = set()
            for var in rec["variants"]:
                for comp in var:
                    if comp in items_out and comp not in seen_comp:
                        seen_comp.add(comp)
                        items_out[comp]["builds_into"].append(iid)

    for it in items_out.values():
        it["builds_into"] = sorted(set(it["builds_into"]))

    # Filter out totally irrelevant vanilla Dota items that aren't in any pool, not an antique, and not used in any pool recipe
    relevant_items: set[str] = set()
    queue = [iid for iid, it in items_out.items() if it["heroes_pool"] or it["is_antique"]]
    while queue:
        cur = queue.pop()
        if cur in relevant_items or cur not in items_out:
            continue
        relevant_items.add(cur)
        rec = items_out[cur].get("recipe")
        if rec:
            for var in rec["variants"]:
                for comp in var:
                    if comp not in relevant_items:
                        queue.append(comp)
    # Also include all standard purchasable Dota 2 shop items (for Limited-Time Offers & base components),
    # but NEVER re-add cut/unreleased item_dc_* prototypes that aren't in any hero's live m_Antiques/m_Items tree!
    for iid, entry in merged_items_kv.items():
        if iid not in items_out or iid.startswith("item_dc_"):
            continue
        if str(entry.get("ItemPurchasable", "1")) == "0":
            continue
        if str(entry.get("ItemIsNeutralActiveDrop", "0")) == "1" or str(entry.get("ItemIsNeutralPassiveDrop", "0")) == "1":
            continue
        if items_out[iid]["total_cost"] >= 100 and not iid.startswith(("item_river_", "item_tango", "item_flask", "item_clarity", "item_ward_", "item_dust", "item_smoke_", "item_tpscroll", "item_courier", "item_flying_courier", "item_famango", "item_lotus_", "item_cheese", "item_aegis", "item_roshans_", "item_royalties")):
            relevant_items.add(iid)

    filtered_items = {iid: items_out[iid] for iid in sorted(relevant_items) if iid in items_out}
    for it in filtered_items.values():
        it["builds_into"] = [x for x in it["builds_into"] if x in filtered_items]

    # 6. Parse Souvenir Augments (npc_items_souvenir_affixes.txt)
    augments_by_souvenir: dict[str, list[dict[str, Any]]] = {}
    for aug_id, entry in souvenir_affixes_kv.items():
        if not isinstance(entry, dict) or not aug_id.startswith("item_dark_carnival_affix_"):
            continue
        av = entry.get("AbilityValues")
        if not isinstance(av, dict):
            continue
        for target_souv, stat_dict in av.items():
            if not target_souv.startswith("item_dark_carnival_relic_") or not isinstance(stat_dict, dict):
                continue
            changes = []
            for sk, sv in stat_dict.items():
                v_str = sv.get("value", "") if isinstance(sv, dict) else str(sv)
                changes.append({"stat": sk, "values": v_str})
            nice_name = aug_id.replace("item_dark_carnival_affix_relic_", "").replace("_", " ").title()
            augments_by_souvenir.setdefault(target_souv, []).append(
                {
                    "id": aug_id,
                    "label": nice_name,
                    "changes": changes,
                }
            )

    # 7. Parse Souvenirs (npc_items_relics.txt)
    souvenirs_out: dict[str, dict[str, Any]] = {}
    for souv_id, entry in relics_kv.items():
        if not isinstance(entry, dict) or not souv_id.startswith("item_dark_carnival_relic_"):
            continue
        values = _extract_ability_values(entry)
        name_ru, name_en = _loc(
            ru_tokens,
            en_tokens,
            f"DOTA_Tooltip_Ability_{souv_id}",
            _pretty_id(souv_id, ("item_dark_carnival_relic_",)),
        )
        desc_ru_raw, desc_en_raw = _loc(ru_tokens, en_tokens, f"DOTA_Tooltip_Ability_{souv_id}_Description", "")
        souvenirs_out[souv_id] = {
            "id": souv_id,
            "name_ru": name_ru,
            "name_en": name_en,
            "description_ru": _interpolate(desc_ru_raw, values),
            "description_en": _interpolate(desc_en_raw, values),
            "heroes_primary": sorted(set(souvenir_heroes_primary.get(souv_id, []))),
            "heroes_flex": sorted(set(souvenir_heroes_flex.get(souv_id, []))),
            "augments": augments_by_souvenir.get(souv_id, []),
        }

    # 8. Parse Tarot Cards from localization
    tarots_out: dict[str, dict[str, str]] = {}
    tarot_keys = sorted(
        {
            k
            for k in en_tokens
            if k.startswith("darkcarnival_tarot_") and not k.endswith("_description") and not k.endswith("_lore")
        }
    )
    for tk in tarot_keys:
        tid = tk[len("darkcarnival_tarot_") :]
        name_ru, name_en = _loc(ru_tokens, en_tokens, tk, _pretty_id(tid, ()))
        desc_ru, desc_en = _loc(ru_tokens, en_tokens, tk + "_description", "")
        tarots_out[tid] = {
            "id": tid,
            "name_ru": _clean_dota_html(name_ru),
            "name_en": _clean_dota_html(name_en),
            "description_ru": _clean_dota_html(desc_ru),
            "description_en": _clean_dota_html(desc_en),
        }

    # 8. Parse Official Strange Exchange / Cog Tree (blessings.vdata_c — 8 branches × 8 tiers = 64 nodes + 21 hero unlocks)
    blessings_out: dict[str, Any] = {"branches": [], "nodes": {}, "hero_unlocks": []}
    raw_bless_bytes = vpk_data.get("scripts/events/dark_carnival/blessings.vdata_c")
    if raw_bless_bytes:
        try:
            bless = decode_vdata_file(raw_bless_bytes)
            bmap = bless.get("m_mapBlessings") or {}
            btypes = bless.get("m_mapBlessingTypes") or {}

            def _fmt_blessing_desc(raw_s: str, val: float, cost: int) -> str:
                if not raw_s:
                    return ""
                val_str = str(int(val)) if abs(val - round(val)) < 1e-6 else f"{val:g}"
                s = raw_s.replace("{s:instance_amount}", val_str)
                # Resolve ICU plural blocks like {instance_amount_count, plural, one{жизнь} few {жизни} other{жизней}}
                def _plural_repl(m: re.Match[str]) -> str:
                    var_name = m.group(1).strip()
                    body = m.group(2)
                    n = cost if "cost" in var_name else int(round(val))
                    eq_m = re.search(rf"={n}\s*\{{([^}}]*)\}}", body)
                    if eq_m:
                        return eq_m.group(1)
                    mod10, mod100 = n % 10, n % 100
                    form = "one" if (mod10 == 1 and mod100 != 11) else ("few" if (2 <= mod10 <= 4 and not (12 <= mod100 <= 14)) else "other")
                    for cand in (form, "other", "one"):
                        fm = re.search(rf"\b{cand}\s*\{{([^}}]*)\}}", body)
                        if fm:
                            return fm.group(1)
                    return ""
                s = re.sub(r"\{([a-zA-Z0-9_]+)\s*,\s*plural\s*,\s*(.*?)\}\s*", _plural_repl, s)
                return _clean_dota_html(s)

            # Group 64 nodes by branch row (y coordinate)
            rows_by_y: dict[float, list[tuple[float, str, dict[str, Any]]]] = {}
            for nid, nd in bmap.items():
                if not isinstance(nd, dict):
                    continue
                pos = nd.get("vecPos") or [0.0, 0.0]
                rows_by_y.setdefault(round(float(pos[1]), 1), []).append((float(pos[0]), nid, nd))

            branch_slug_map = {
                -35.0: "power",
                -25.0: "resources",
                -15.0: "attack",
                -5.0: "spells",
                5.0: "survival",
                15.0: "shop",
                25.0: "discounts",
                35.0: "fortune",
            }
            for y_val in sorted(rows_by_y):
                row = sorted(rows_by_y[y_val], key=lambda t: t[0])
                cat_tok = (row[0][2].get("strLocPathTitle") or "").lstrip("#").lower()
                b_slug = branch_slug_map.get(y_val, f"branch_{int(y_val)}")
                b_ru = ru_tokens.get(cat_tok) or en_tokens.get(cat_tok) or b_slug
                b_en = en_tokens.get(cat_tok) or b_ru
                col_rgb = row[0][2].get("color") or [218, 165, 32]
                color_hex = "#{:02x}{:02x}{:02x}".format(*(int(c) for c in col_rgb[:3]))
                branch_node_ids: list[str] = []
                prev_id: str | None = None
                cum_cost = 0
                for tier_idx, (_x, nid, nd) in enumerate(row, start=1):
                    bt = str(nd.get("BlessingType") or "")
                    cost = int(nd.get("nCost") or 1)
                    val = float(nd.get("flValue") or 0.0)
                    cum_cost += cost
                    nm_ru = ru_tokens.get(f"dota_labyrinthblessing_{bt}_name:f") or ru_tokens.get(f"dota_labyrinthblessing_{bt}_name") or _pretty_id(bt, ("bonus_",))
                    nm_en = en_tokens.get(f"dota_labyrinthblessing_{bt}_name:f") or en_tokens.get(f"dota_labyrinthblessing_{bt}_name") or nm_ru
                    ds_ru_raw = ru_tokens.get(f"dota_labyrinthblessing_{bt}_desc:f") or ru_tokens.get(f"dota_labyrinthblessing_{bt}_desc") or ""
                    ds_en_raw = en_tokens.get(f"dota_labyrinthblessing_{bt}_desc:f") or en_tokens.get(f"dota_labyrinthblessing_{bt}_desc") or ""
                    icon_svg = str((btypes.get(bt) or {}).get("szIconImage") or "")
                    blessings_out["nodes"][nid] = {
                        "id": nid,
                        "branch": b_slug,
                        "branch_ru": b_ru,
                        "tier": tier_idx,
                        "type": bt,
                        "cost": cost,
                        "cum_cost": cum_cost,
                        "value": val,
                        "prereq": prev_id,
                        "is_keystone": tier_idx in (4, 8),
                        "name_ru": nm_ru,
                        "name_en": nm_en,
                        "description_ru": _fmt_blessing_desc(ds_ru_raw, val, cost),
                        "description_en": _fmt_blessing_desc(ds_en_raw, val, cost),
                        "color": color_hex,
                        "icon_hint": Path(icon_svg).stem if icon_svg else "",
                    }
                    branch_node_ids.append(nid)
                    prev_id = nid
                blessings_out["branches"].append(
                    {
                        "id": b_slug,
                        "name_ru": b_ru,
                        "name_en": b_en,
                        "color": color_hex,
                        "total_cost": cum_cost,
                        "node_ids": branch_node_ids,
                    }
                )

            for hu in bless.get("m_vecHeroUnlocks") or []:
                if not isinstance(hu, dict):
                    continue
                hid = str(hu.get("strHero") or "").strip()
                if hid:
                    blessings_out["hero_unlocks"].append(
                        {
                            "hero_id": hid,
                            "cost": int(hu.get("nCost") or 100),
                            "requires_act2_ch2": bool(hu.get("bRequiresAct2Chapter2", False)),
                        }
                    )
        except Exception as exc:
            print(f"[warn] Failed to extract blessings.vdata_c: {exc}")

    # Apply cached Russian translations for entries Valve hasn't localized to Russian yet
    tr_cache_path = output_path.parent / "ru_translations.json"
    if tr_cache_path.exists():
        try:
            tr_cache = json.loads(tr_cache_path.read_text(encoding="utf-8"))
            for cat, target_map in (("items", filtered_items), ("souvenirs", souvenirs_out), ("tarots", tarots_out)):
                cat_tr = tr_cache.get(cat) or {}
                for eid, obj in target_map.items():
                    cur = obj.get("description_ru") or ""
                    has_cyr = bool(re.search(r"[а-яА-ЯёЁ]", cur))
                    if (not has_cyr) and eid in cat_tr and cat_tr[eid]:
                        obj["description_ru"] = cat_tr[eid]
        except Exception:
            pass

    db = {
        "meta": {
            "schema_version": 1,
            "extracted_at": datetime.now(timezone.utc).isoformat(),
            "dota_path": str(dota_root),
            "counts": {
                "heroes": len(heroes_out),
                "items": len(filtered_items),
                "antiques": sum(1 for x in filtered_items.values() if x["is_antique"]),
                "souvenirs": len(souvenirs_out),
                "tarots": len(tarots_out),
                "blessings": len(blessings_out["nodes"]),
            },
        },
        "heroes": dict(sorted(heroes_out.items())),
        "items": filtered_items,
        "souvenirs": dict(sorted(souvenirs_out.items())),
        "tarots": tarots_out,
        "blessings": blessings_out,
    }

    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(json.dumps(db, ensure_ascii=False, indent=2), encoding="utf-8")

    # Extract local Valve PNG icons and rewrite cdn_image -> /icons/...
    try:
        from .extract_icons import extract_all_icons

        extract_all_icons(dota_path=str(dota_root), db_path=output_path)
        db = json.loads(output_path.read_text(encoding="utf-8"))
    except Exception:
        pass
    return db


if __name__ == "__main__":
    db = extract_database()
    print("Extracted Dark Carnival DB:", json.dumps(db["meta"]["counts"], indent=2))
