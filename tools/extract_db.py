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
    for direct_key in (
        "AbilityCooldown",
        "AbilityManaCost",
        "AbilityCastRange",
        "AbilityDuration",
        "AbilityHealthCost",
        "AbilityCharges",
        "AbilityChargeRestoreTime",
    ):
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


def _loc_one(primary: dict[str, str], fallbacks: tuple[dict[str, str], ...], key: str, default: str = "") -> str:
    lk = key.lower()
    v = primary.get(lk, "")
    if v:
        return v
    for fb in fallbacks:
        v = fb.get(lk, "")
        if v:
            return v
    return default


def _loc4(
    toks: dict[str, dict[str, str]], key: str, default: str = ""
) -> tuple[str, str, str, str]:
    en = toks["en"]
    ru = toks["ru"]
    zh_cn = toks["zh_cn"]
    zh_tw = toks["zh_tw"]
    v_en = _loc_one(en, (ru,), key, default)
    v_ru = _loc_one(ru, (en,), key, default)
    v_cn = _loc_one(zh_cn, (zh_tw, en), key, default)
    v_tw = _loc_one(zh_tw, (zh_cn, en), key, default)
    return (v_ru, v_en, v_cn, v_tw)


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


STAT_EXACT_BY_LANG = {
    "ru": STAT_RU_EXACT,
    "en": {
        "attack speed pct": "Attack Speed (%)",
        "movement speed pct": "Move Speed (%)",
        "magical armor": "Magic Resistance (%)",
        "spell resist": "Magic Resistance",
        "debuff amp": "Debuff Amp",
        "aoe bonus": "AoE Bonus",
        "aoe armor": "Aura Armor",
        "aoe mres": "% Aura Magic Resist",
        "aoe radius": "Aura Radius",
        "spell damage": "Spell Damage",
        "physical damage": "Physical Damage",
        "damage per kill": "Damage per Kill",
        "damage per assist": "Damage per Assist",
        "damage (ranged)": "Damage (Ranged)",
        "damage (melee)": "Damage (Melee)",
        "damage": "Damage",
        "heal": "Heal",
        "health regen": "HP Regen",
        "mana regen": "Mana Regen",
        "health": "Health",
        "armor": "Armor",
        "intellect": "Intelligence",
        "strength": "Strength",
        "agility": "Agility",
        "agi active": "Agility (Active)",
        "attack speed": "Attack Speed",
        "movement": "Move Speed",
        "selected attrib": "Selected Attribute",
        "selected health": "Health (Selected)",
        "selected health regen": "HP Regen (Selected)",
        "selected mana regen": "Mana Regen (Selected)",
        "selected max mana percentage": "% Max Mana (Selected)",
        "max mana percentage": "% Max Mana",
        "max mana": "Max Mana",
        "projectile speed": "Projectile Speed",
        "passenger radius": "Grab Radius",
        "ms duration": "Haste Duration (s)",
        "chance": "% Proc Chance",
        "chance damage": "Proc Damage",
        "chance damage illu": "Illusion Proc Damage",
        "mistwoods wayfarer redirect chance": "Attack Redirect Chance",
    },
    "zh_cn": {
        "attack speed pct": "攻击速度 (%)",
        "movement speed pct": "移动速度 (%)",
        "magical armor": "魔法抗性 (%)",
        "spell resist": "魔法抗性",
        "debuff amp": "负面状态增强",
        "aoe bonus": "作用范围加成",
        "aoe armor": "光环护甲",
        "aoe mres": "% 光环魔抗",
        "aoe radius": "光环范围",
        "spell damage": "技能伤害",
        "physical damage": "物理伤害",
        "damage per kill": "每次击杀攻击力",
        "damage per assist": "每次助攻攻击力",
        "damage (ranged)": "攻击力（远程）",
        "damage (melee)": "攻击力（近战）",
        "damage": "攻击力",
        "heal": "治疗量",
        "health regen": "生命恢复",
        "mana regen": "魔法恢复",
        "health": "生命值",
        "armor": "护甲",
        "intellect": "智力",
        "strength": "力量",
        "agility": "敏捷",
        "agi active": "敏捷（主动）",
        "attack speed": "攻击速度",
        "movement": "移动速度",
        "selected attrib": "所选属性",
        "selected health": "生命值（所选）",
        "selected health regen": "生命恢复（所选）",
        "selected mana regen": "魔法恢复（所选）",
        "selected max mana percentage": "% 最大魔法值（所选）",
        "max mana percentage": "% 最大魔法值",
        "max mana": "最大魔法值",
        "projectile speed": "弹道速度",
        "passenger radius": "抓取范围",
        "ms duration": "加速持续时间",
        "chance": "% 触发几率",
        "chance damage": "触发伤害",
        "chance damage illu": "幻象触发伤害",
        "mistwoods wayfarer redirect chance": "攻击偏转几率",
    },
    "zh_tw": {
        "attack speed pct": "攻擊速度 (%)",
        "movement speed pct": "移動速度 (%)",
        "magical armor": "魔法抗性 (%)",
        "spell resist": "魔法抗性",
        "debuff amp": "負面狀態增強",
        "aoe bonus": "作用範圍加成",
        "aoe armor": "光環護甲",
        "aoe mres": "% 光環魔抗",
        "aoe radius": "光環範圍",
        "spell damage": "技能傷害",
        "physical damage": "物理傷害",
        "damage per kill": "每次擊殺攻擊力",
        "damage per assist": "每次助攻攻擊力",
        "damage (ranged)": "攻擊力（遠程）",
        "damage (melee)": "攻擊力（近戰）",
        "damage": "攻擊力",
        "heal": "治療量",
        "health regen": "生命回復",
        "mana regen": "魔力回復",
        "health": "生命值",
        "armor": "護甲",
        "intellect": "智力",
        "strength": "力量",
        "agility": "敏捷",
        "agi active": "敏捷（主動）",
        "attack speed": "攻擊速度",
        "movement": "移動速度",
        "selected attrib": "所選屬性",
        "selected health": "生命值（所選）",
        "selected health regen": "生命回復（所選）",
        "selected mana regen": "魔力回復（所選）",
        "selected max mana percentage": "% 最大魔力值（所選）",
        "max mana percentage": "% 最大魔力值",
        "max mana": "最大魔力值",
        "projectile speed": "投射物速度",
        "passenger radius": "抓取範圍",
        "ms duration": "加速持續時間",
        "chance": "% 觸發機率",
        "chance damage": "觸發傷害",
        "chance damage illu": "幻象觸發傷害",
        "mistwoods wayfarer redirect chance": "攻擊偏轉機率",
    },
}

DOLLAR_MAP_BY_LANG = {
    "ru": {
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
    },
    "en": {
        "$cooldown_reduction": "Cooldown Reduction",
        "$status_resistance": "Status Resistance",
        "$spell_lifesteal": "Spell Lifesteal",
        "$restoration_amp": "Restoration Amp",
        "$slow_resistance": "Slow Resistance",
        "$attack_range": "Attack Range",
        "$move_speed": "Move Speed",
        "$cast_range": "Cast Range",
        "$mana_regen": "Mana Regen",
        "$spell_amp": "Spell Amp",
        "$lifesteal": "Lifesteal",
        "$hp_regen": "HP Regen",
        "$evasion": "Evasion",
        "$damage": "Damage",
        "$health": "Health",
        "$attack": "Attack Speed",
        "$armor": "Armor",
        "$mana": "Mana",
        "$str": "Strength",
        "$agi": "Agility",
        "$int": "Intelligence",
        "$all": "All Attributes",
        "$cdr": "Cooldown Reduction",
    },
    "zh_cn": {
        "$cooldown_reduction": "冷却时间减少",
        "$status_resistance": "状态抗性",
        "$spell_lifesteal": "技能吸血",
        "$restoration_amp": "回复增强",
        "$slow_resistance": "减速抗性",
        "$attack_range": "攻击距离",
        "$move_speed": "移动速度",
        "$cast_range": "施法距离",
        "$mana_regen": "魔法恢复",
        "$spell_amp": "技能增强",
        "$lifesteal": "吸血",
        "$hp_regen": "生命恢复",
        "$evasion": "闪避",
        "$damage": "攻击力",
        "$health": "生命值",
        "$attack": "攻击速度",
        "$armor": "护甲",
        "$mana": "魔法值",
        "$str": "力量",
        "$agi": "敏捷",
        "$int": "智力",
        "$all": "全属性",
        "$cdr": "冷却时间减少",
    },
    "zh_tw": {
        "$cooldown_reduction": "冷卻時間縮減",
        "$status_resistance": "狀態抗性",
        "$spell_lifesteal": "技能吸血",
        "$restoration_amp": "回復增強",
        "$slow_resistance": "緩速抗性",
        "$attack_range": "攻擊距離",
        "$move_speed": "移動速度",
        "$cast_range": "施法距離",
        "$mana_regen": "魔力回復",
        "$spell_amp": "技能增強",
        "$lifesteal": "吸血",
        "$hp_regen": "生命回復",
        "$evasion": "閃避",
        "$damage": "攻擊力",
        "$health": "生命值",
        "$attack": "攻擊速度",
        "$armor": "護甲",
        "$mana": "魔力值",
        "$str": "力量",
        "$agi": "敏捷",
        "$int": "智力",
        "$all": "全屬性",
        "$cdr": "冷卻時間縮減",
    },
}


def _translate_stat_label(label: str, lang: str = "ru") -> str:
    low = label.strip().lower()
    exact = STAT_EXACT_BY_LANG.get(lang, STAT_RU_EXACT)
    if low in exact:
        return exact[low]
    return label


def _summarize_stats(
    entry: dict[str, Any],
    values: dict[str, str],
    primary_toks: dict[str, str],
    fallback_toks: tuple[dict[str, str], ...],
    item_id: str,
    lang: str = "ru",
) -> list[str]:
    stats: list[str] = []
    dollar_map = DOLLAR_MAP_BY_LANG.get(lang, DOLLAR_MAP_BY_LANG["en"])
    sorted_dollars = sorted(dollar_map.items(), key=lambda x: len(x[0]), reverse=True)
    prefix = f"dota_tooltip_ability_{item_id.lower()}_"
    seen: set[str] = set()
    for k, raw_v in values.items():
        if not raw_v or raw_v == "0":
            continue
        v = _format_num_str(raw_v)
        label = _loc_one(primary_toks, fallback_toks, prefix + k)
        if label:
            clean = _clean_dota_html(label)
            for d_tok, nice in sorted_dollars:
                if d_tok in clean:
                    clean = clean.replace(d_tok, nice)
            clean = re.sub(r"\$([a-z_]+)", lambda m: m.group(1).replace("_", " "), clean)
            if clean.startswith("+%") or clean.startswith("%+"):
                rest = _translate_stat_label(clean[2:].strip(), lang)
                line = f"+{v}% {rest}"
            elif clean.startswith("-%") or clean.startswith("%-"):
                rest = _translate_stat_label(clean[2:].strip(), lang)
                line = f"-{v}% {rest}"
            elif clean.startswith("+"):
                rest = _translate_stat_label(clean[1:].strip(), lang)
                line = f"+{v} {rest}"
            elif clean.startswith("-"):
                rest = _translate_stat_label(clean[1:].strip(), lang)
                line = f"-{v} {rest}"
            elif clean.startswith("%"):
                rest = _translate_stat_label(clean[1:].strip(), lang)
                line = f"{rest} {v}%"
            elif clean.endswith(":"):
                rest = _translate_stat_label(clean[:-1].strip(), lang)
                line = f"{rest}: {v}"
            else:
                rest = _translate_stat_label(clean, lang)
                line = f"{rest}: {v}"
            if line not in seen:
                seen.add(line)
                stats.append(line)
        elif k.startswith("bonus_"):
            nice_k = _translate_stat_label(k[6:].replace("_", " "), lang)
            line = f"+{v} {nice_k}"
            if line not in seen:
                seen.add(line)
                stats.append(line)
        if len(stats) >= 8:
            break
    return stats


def steam_build_id(dota_root: Path) -> str:
    manifest = dota_root.parent.parent / "appmanifest_570.acf"
    match = re.search(r'"buildid"\s*"(\d+)"', manifest.read_text(encoding="utf-8-sig"))
    if not match:
        raise ValueError("Steam build ID missing from appmanifest_570.acf")
    return match.group(1)


def _shop_text_atlas(dota_root: Path, heroes: dict, tokens: dict, output: Path) -> None:
    """Render the first line of possible shop stats in the canonical 788px HUD."""
    from PIL import ImageFont

    game_font = dota_root / "game/dota/panorama/fonts/radiance-regular.otf"
    windows = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"
    regular = ImageFont.truetype(str(game_font), 10)
    fonts = [regular, regular, ImageFont.truetype(str(windows / "msyh.ttc"), 10),
             ImageFont.truetype(str(windows / "msjh.ttc"), 10)]
    special = {
        "additional_levels": ("Уровни", "Levels", "等级", "等級"),
        "AbilityCooldown": ("Перезарядка", "Cooldown", "冷却时间", "冷卻時間"),
        "AbilityManaCost": ("Расход маны", "Mana cost", "魔法消耗", "魔力消耗"),
    }

    def render(text, face):
        # The value may wrap to the next line. Match just the label, never
        # infer the numeric roll from the current patch when reading a replay.
        while face.getlength(text) * .958 > 126 and " " in text:
            text = text.rsplit(" ", 1)[0]
        glyphs = face.getmask(text, mode="L")
        w, h = glyphs.size
        width = round(w * .958)
        if width < 22 or not h:
            return ""
        # Bilinear sampling into an 8-row, 4-bit mask. Cap the comparison
        # before the numeric suffix and the right-hand cog.
        def samples(count, size, limit):
            for i in range(min(size, limit)):
                pos = max(0, min(count - 1, (i + .5) * count / size - .5))
                yield int(pos), min(count - 1, int(pos) + 1), pos - int(pos)
        columns = list(samples(w, width, 84))
        mask = []
        for y, yy, fy in samples(h, 8, 8):
            for x, xx, fx in columns:
                top = glyphs[y * w + x] * (1 - fx) + glyphs[y * w + xx] * fx
                bottom = glyphs[yy * w + x] * (1 - fx) + glyphs[yy * w + xx] * fx
                mask.append("0123456789abcdef"[round((top * (1 - fy) + bottom * fy) / 17)])
        return "".join(mask)

    atlas = {}
    for hero in heroes.values():
        for affix in hero["affixes"]:
            for change in affix["changes"]:
                ability, stat = change["ability"], change["stat"]
                labels = special.get(stat)
                if not labels:
                    for key in (ability, ability.removesuffix("_dc")):
                        raw = _loc4(tokens, f"dota_tooltip_ability_{key}_{stat}")
                        if raw[1]:
                            labels = [_clean_dota_html(x).lstrip("%").rstrip(" :：") for x in raw]
                            break
                if not labels:
                    continue
                masks = set()
                for n, (label, font) in enumerate(zip(labels, fonts)):
                    # The game's generic cooldown and level lines can remain
                    # in English with a localized HUD.
                    if n == 0 and stat in special:
                        continue
                    mask = render(label.upper() + (":" if n < 2 else "："), font)
                    if mask:
                        masks.add(mask)
                if masks:
                    atlas.setdefault(ability, []).append({
                        "id": affix["id"], "stat": stat, "masks": sorted(masks),
                        **dict(zip(("name_ru", "name_en", "name_zh_cn", "name_zh_tw"),
                                   (s.capitalize() if s.isupper() else s for s in labels))),
                    })
    output.write_text(json.dumps(atlas, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


def write_database(dota_path: str, output_path: Path, *, shop_atlas: Path | None = None) -> dict[str, Any]:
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
        "resource/localization/dota_schinese.txt",
        "resource/localization/dota_tchinese.txt",
        "resource/localization/abilities_english.txt",
        "resource/localization/abilities_russian.txt",
        "resource/localization/abilities_schinese.txt",
        "resource/localization/abilities_tchinese.txt",
        "resource/localization/dark_carnival_game_mode_english.txt",
        "resource/localization/dark_carnival_game_mode_russian.txt",
        "resource/localization/dark_carnival_game_mode_schinese.txt",
        "resource/localization/dark_carnival_game_mode_tchinese.txt",
    ]
    vpk_data = read_vpk_files(str(vpk_path), vpk_targets)

    addon_res = dota_root / "game" / "dota_addons" / "dark_carnival" / "resource"

    def _load_lang(valve_name: str) -> dict[str, str]:
        ap = addon_res / f"addon_{valve_name}.txt"
        return _load_loc_tokens(
            [
                vpk_data.get(f"resource/localization/dota_{valve_name}.txt", b""),
                vpk_data.get(f"resource/localization/abilities_{valve_name}.txt", b""),
                vpk_data.get(f"resource/localization/dark_carnival_game_mode_{valve_name}.txt", b""),
                ap.read_bytes() if ap.exists() else b"",
            ]
        )

    en_tokens = _load_lang("english")
    ru_tokens = _load_lang("russian")
    zh_cn_tokens = _load_lang("schinese")
    zh_tw_tokens = _load_lang("tchinese")
    all_toks = {"en": en_tokens, "ru": ru_tokens, "zh_cn": zh_cn_tokens, "zh_tw": zh_tw_tokens}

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

    # Merge items (custom and ability overrides refine base items)
    def _merge_item_entry(dst: dict[str, Any], src: dict[str, Any]) -> None:
        for fk, fv in src.items():
            if fk == "AbilityValues" and isinstance(fv, dict) and isinstance(dst.get("AbilityValues"), dict):
                av = dict(dst["AbilityValues"])
                av.update(fv)
                dst["AbilityValues"] = av
            else:
                dst[fk] = fv

    override_items_kv: dict[str, Any] = {}
    override_ab_path = addon_npc / "npc_abilities_override.txt"
    if override_ab_path.exists():
        override_items_kv = parse_kv1(override_ab_path.read_text(encoding="utf-8-sig")).get("DOTAAbilities", {})

    merged_items_kv: dict[str, dict[str, Any]] = {}
    for k, v in base_items_kv.items():
        if isinstance(v, dict) and k != "Version":
            merged_items_kv[k] = dict(v)
    custom_item_ids: set[str] = set()
    for k, v in custom_items_kv.items():
        if isinstance(v, dict) and k != "Version":
            custom_item_ids.add(k)
            if k in merged_items_kv:
                _merge_item_entry(merged_items_kv[k], v)
            else:
                merged_items_kv[k] = dict(v)
    _OVERRIDE_SAFE_KEYS = {
        "AbilityValues",
        "AbilityCooldown",
        "AbilityManaCost",
        "AbilityCastRange",
        "AbilityDuration",
        "AbilityChannelTime",
        "AbilityHealthCost",
        "AbilityCharges",
        "AbilityChargeRestoreTime",
    }
    for k, v in override_items_kv.items():
        if isinstance(v, dict) and k.startswith("item_") and k in merged_items_kv:
            filtered_ov = {fk: fv for fk, fv in v.items() if fk in _OVERRIDE_SAFE_KEYS}
            if "ItemCost" in v and _parse_int(merged_items_kv[k].get("ItemCost", 0)) == 0:
                if str(merged_items_kv[k].get("ItemPurchasable", "1")) != "0":
                    filtered_ov["ItemCost"] = v["ItemCost"]
            if filtered_ov:
                _merge_item_entry(merged_items_kv[k], filtered_ov)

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
        name_ru, name_en, name_zh_cn, name_zh_tw = _loc4(all_toks, npc_name, _pretty_id(hero_id, ()))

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
            k_ab = f"dota_tooltip_ability_{ab_id}".lower()
            k_base = f"dota_tooltip_ability_{ab_base_id}".lower()
            ab_en = en_tokens.get(k_ab) or (en_tokens.get(k_base) if ab_base_id != ab_id else "") or ""
            ab_ru = ru_tokens.get(k_ab) or (ru_tokens.get(k_base) if ab_base_id != ab_id else "") or ""
            ab_cn = zh_cn_tokens.get(k_ab) or (zh_cn_tokens.get(k_base) if ab_base_id != ab_id else "") or ""
            ab_tw = zh_tw_tokens.get(k_ab) or (zh_tw_tokens.get(k_base) if ab_base_id != ab_id else "") or ""
            pretty_ab = _pretty_id(ab_base_id, (hero_id + "_", "darkcarnival_"))
            ab_en = ab_en or pretty_ab
            ab_ru = ab_ru or ab_en
            ab_cn = ab_cn or ab_en
            ab_tw = ab_tw or ab_cn or ab_en
            tex = str((custom_abilities_kv.get(ab_id) or {}).get("AbilityTextureName") or ab_base_id).strip()
            abilities.append(
                {
                    "id": ab_id,
                    "key": slot_keys[slot],
                    "slot": slot,
                    "max_level": 3 if slot == 6 else 4,
                    "name_ru": ab_ru,
                    "name_en": ab_en,
                    "name_zh_cn": ab_cn,
                    "name_zh_tw": ab_tw,
                    "texture": tex,
                }
            )

        heroes_out[hero_id] = {
            "id": hero_id,
            "npc_name": npc_name,
            "name_ru": name_ru,
            "name_en": name_en,
            "name_zh_cn": name_zh_cn,
            "name_zh_tw": name_zh_tw,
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

    # Shop augments can also target innates, invoked spells and alternate forms.
    # Keep these separate from the four levelable HUD abilities.
    for hero in heroes_out.values():
        extra = {c["ability"] for a in hero["affixes"] for c in a["changes"]}
        extra.difference_update(a["id"] for a in hero["abilities"])
        hero["augment_abilities"] = []
        for aid in sorted(extra):
            base = aid.removesuffix("_dc")
            token = f"dota_tooltip_ability_{aid}"
            if not any(token in toks for toks in all_toks.values()):
                token = f"dota_tooltip_ability_{base}"
            names = _loc4(all_toks, token, _pretty_id(base, (hero["id"] + "_",)))
            hero["augment_abilities"].append({
                "id": aid,
                **dict(zip(("name_ru", "name_en", "name_zh_cn", "name_zh_tw"), names)),
                "texture": (custom_abilities_kv.get(aid) or {}).get("AbilityTextureName") or base,
            })

    if shop_atlas is not None:
        _shop_text_atlas(dota_root, heroes_out, all_toks, shop_atlas)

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
    scrolls = {part for recipe in canonical_recipes.values() for variant in recipe["variants"]
               for part in variant if part.startswith("item_recipe_")}
    for item_id, entry in merged_items_kv.items():
        if str(entry.get("ItemRecipe", "0")) == "1" and item_id not in scrolls:
            continue
        if item_id.startswith("item_dark_carnival_"):
            continue
        if item_id.startswith("item_recipe_") and item_id not in scrolls:
            continue

        values = _extract_ability_values(entry)
        name_ru, name_en, name_zh_cn, name_zh_tw = _loc4(
            all_toks,
            f"DOTA_Tooltip_Ability_{item_id}",
            _pretty_id(item_id, ("item_dc_", "item_")),
        )
        desc_ru_raw, desc_en_raw, desc_cn_raw, desc_tw_raw = _loc4(
            all_toks, f"DOTA_Tooltip_Ability_{item_id}_Description", ""
        )
        desc_ru = _interpolate(desc_ru_raw, values)
        desc_en = _interpolate(desc_en_raw, values)
        desc_zh_cn = _interpolate(desc_cn_raw, values)
        desc_zh_tw = _interpolate(desc_tw_raw, values)
        stats_ru = _summarize_stats(entry, values, ru_tokens, (en_tokens,), item_id, "ru")
        stats_en = _summarize_stats(entry, values, en_tokens, (), item_id, "en")
        stats_zh_cn = _summarize_stats(entry, values, zh_cn_tokens, (zh_tw_tokens, en_tokens), item_id, "zh_cn")
        stats_zh_tw = _summarize_stats(entry, values, zh_tw_tokens, (zh_cn_tokens, en_tokens), item_id, "zh_tw")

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
            "name_zh_cn": name_zh_cn,
            "name_zh_tw": name_zh_tw,
            "cost": base_cost,
            "total_cost": base_cost,
            "is_antique": is_antique,
            "is_custom": item_id in custom_item_ids,
            "recipe": rec,
            "builds_into": [],
            "heroes_pool": sorted(set(item_heroes_pool.get(item_id, []))),
            "description_ru": desc_ru,
            "description_en": desc_en,
            "description_zh_cn": desc_zh_cn,
            "description_zh_tw": desc_zh_tw,
            "stats": stats_ru,
            "stats_ru": stats_ru,
            "stats_en": stats_en,
            "stats_zh_cn": stats_zh_cn,
            "stats_zh_tw": stats_zh_tw,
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
            total = rec["recipe_cost"] + min(sum(compute_cost(c, depth + 1) for c in variant) for variant in rec["variants"])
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
    # Also include all standard purchasable Dota 2 shop items (for Limited-Time Offers & base components),
    # but NEVER re-add cut/unreleased item_dc_* prototypes that aren't in any hero's live m_Antiques/m_Items tree!
    for iid, entry in merged_items_kv.items():
        if iid not in items_out or iid.startswith(("item_dc_", "item_recipe_")):
            continue
        if str(entry.get("ItemPurchasable", "1")) == "0":
            continue
        if str(entry.get("ItemIsNeutralActiveDrop", "0")) == "1" or str(entry.get("ItemIsNeutralPassiveDrop", "0")) == "1":
            continue
        if items_out[iid]["total_cost"] >= 100 and not iid.startswith(("item_river_", "item_tango", "item_flask", "item_clarity", "item_ward_", "item_dust", "item_smoke_", "item_tpscroll", "item_courier", "item_flying_courier", "item_famango", "item_lotus_", "item_cheese", "item_aegis", "item_roshans_", "item_royalties")):
            queue.append(iid)

    while queue:
        cur = queue.pop()
        if cur in relevant_items:
            continue
        if cur not in items_out:
            raise ValueError(f"Missing recipe component {cur}")
        relevant_items.add(cur)
        rec = items_out[cur].get("recipe")
        if rec:
            for var in rec["variants"]:
                for comp in var:
                    if comp not in relevant_items:
                        queue.append(comp)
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
        name_ru, name_en, name_zh_cn, name_zh_tw = _loc4(
            all_toks,
            f"DOTA_Tooltip_Ability_{souv_id}",
            _pretty_id(souv_id, ("item_dark_carnival_relic_",)),
        )
        desc_ru_raw, desc_en_raw, desc_cn_raw, desc_tw_raw = _loc4(
            all_toks, f"DOTA_Tooltip_Ability_{souv_id}_Description", ""
        )
        souvenirs_out[souv_id] = {
            "id": souv_id,
            "base_cost": _parse_int(entry.get("ItemCost")),
            "name_ru": name_ru,
            "name_en": name_en,
            "name_zh_cn": name_zh_cn,
            "name_zh_tw": name_zh_tw,
            "description_ru": _interpolate(desc_ru_raw, values),
            "description_en": _interpolate(desc_en_raw, values),
            "description_zh_cn": _interpolate(desc_cn_raw, values),
            "description_zh_tw": _interpolate(desc_tw_raw, values),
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
        name_ru, name_en, name_zh_cn, name_zh_tw = _loc4(all_toks, tk, _pretty_id(tid, ()))
        desc_ru, desc_en, desc_zh_cn, desc_zh_tw = _loc4(all_toks, tk + "_description", "")
        tarots_out[tid] = {
            "id": tid,
            "name_ru": _clean_dota_html(name_ru),
            "name_en": _clean_dota_html(name_en),
            "name_zh_cn": _clean_dota_html(name_zh_cn),
            "name_zh_tw": _clean_dota_html(name_zh_tw),
            "description_ru": _clean_dota_html(desc_ru),
            "description_en": _clean_dota_html(desc_en),
            "description_zh_cn": _clean_dota_html(desc_zh_cn),
            "description_zh_tw": _clean_dota_html(desc_zh_tw),
        }

    # 8. Parse Official Strange Exchange / Cog Tree (blessings.vdata_c — 8 branches × 8 tiers = 64 nodes + 21 hero unlocks)
    blessings_out: dict[str, Any] = {"branches": [], "nodes": {}, "hero_unlocks": []}
    raw_bless_bytes = vpk_data.get("scripts/events/dark_carnival/blessings.vdata_c")
    if raw_bless_bytes:
        try:
            bless = decode_vdata_file(raw_bless_bytes)
            bmap = bless.get("m_mapBlessings") or {}
            btypes = bless.get("m_mapBlessingTypes") or {}

            def _fmt_blessing_desc(raw_s: str, val: float, cost: int, lang: str = "ru") -> str:
                if not raw_s:
                    return ""
                val_str = str(int(val)) if abs(val - round(val)) < 1e-6 else f"{val:g}"
                s = raw_s.replace("{s:instance_amount}", val_str).replace("{d:instance_value}", val_str)

                # Properly parse balanced ICU plural blocks: {var, plural, one{...} few{...} other{...}}
                while True:
                    m = re.search(r"\{([a-zA-Z0-9_]+)\s*,\s*plural\s*,", s)
                    if not m:
                        break
                    start = m.start()
                    var_name = m.group(1).strip()
                    i = m.end()
                    depth = 1
                    while i < len(s) and depth > 0:
                        if s[i] == "{":
                            depth += 1
                        elif s[i] == "}":
                            depth -= 1
                        i += 1
                    body = s[m.end() : i - 1]
                    n = cost if "cost" in var_name else int(round(val))
                    chosen = ""
                    eq_m = re.search(rf"={n}\s*\{{([^}}]*)\}}", body)
                    if eq_m:
                        chosen = eq_m.group(1)
                    else:
                        if lang == "ru":
                            mod10, mod100 = n % 10, n % 100
                            form = (
                                "one"
                                if (mod10 == 1 and mod100 != 11)
                                else ("few" if (2 <= mod10 <= 4 and not (12 <= mod100 <= 14)) else "other")
                            )
                        elif lang == "en":
                            form = "one" if n == 1 else "other"
                        else:
                            form = "other"
                        for cand in (form, "other", "one"):
                            fm = re.search(rf"\b{cand}\s*\{{([^}}]*)\}}", body)
                            if fm:
                                chosen = fm.group(1)
                                break
                    s = s[:start] + chosen + s[i:]
                return _clean_dota_html(s)

            # Simple high-accuracy Simplified -> Traditional converter for Valve tokens missing from tchinese
            _S2T_MAP = str.maketrans(
                {
                    "强": "強", "属": "屬", "全": "全", "获": "獲", "则": "則", "个": "個", "随": "隨", "机": "機",
                    "开": "開", "局": "局", "时": "時", "升": "升", "级": "級", "稀": "稀", "药": "藥", "剂": "劑",
                    "额": "額", "条": "條", "挑": "挑", "战": "戰", "数": "數", "击": "擊", "伤": "傷", "距": "距",
                    "离": "離", "战": "戰", "近": "近", "英": "英", "雄": "雄", "减": "減", "冷": "冷", "却": "卻",
                    "间": "間", "范": "範", "围": "圍", "护": "護", "闪": "閃", "移": "移", "动": "動", "钱": "錢",
                    "费": "費", "限": "限", "优": "優", "惠": "惠", "免": "免", "栏": "欄", "买": "買", "卖": "賣",
                    "价": "價", "还": "還", "运": "運", "气": "氣", "传": "傳", "奇": "奇", "变": "變", "为": "為",
                    "几": "幾", "翻": "翻", "双": "雙", "拥": "擁", "件": "件", "关": "關", "资": "資", "源": "源",
                    "进": "進", "攻": "攻", "单": "單", "点": "點", "节": "節", "齿": "齒", "轮": "輪", "纪": "紀",
                    "念": "念", "复": "復", "杂": "雜", "敌": "敵", "对": "對", "让": "讓", "当": "當", "后": "後",
                    "发": "發", "现": "現", "实": "實", "际": "際", "总": "總", "计": "計", "显": "顯", "示": "示",
                    "选": "選", "择": "擇", "设": "設", "置": "置", "语": "語", "言": "言", "网": "網", "络": "絡",
                    "连": "連", "接": "接", "端": "端", "口": "口", "检": "檢", "测": "測", "更": "更", "新": "新",
                    "版": "版", "本": "本", "无": "無", "法": "法", "读": "讀", "取": "取", "图": "圖", "标": "標",
                    "并": "並", "与": "與", "从": "從", "这": "這", "个": "個", "们": "們", "来": "來", "会": "會",
                    "经": "經", "过": "過", "满": "滿", "层": "層", "叠": "疊", "续": "續", "持": "持", "效": "效",
                    "果": "果", "额": "額", "外": "外", "最": "最", "大": "大", "生": "生", "命": "命", "魔": "魔",
                    "每": "每", "次": "次", "打": "打", "折": "折", "商": "商", "店": "店", "物": "物", "品": "品",
                    "配": "配", "备": "備", "刷": "刷", "护": "護", "身": "身", "符": "符", "要": "要", "多": "多",
                }
            )
            _TW_BRANCH_OVERRIDE = {
                "power": "強化",
                "resources": "相關資源",
                "attack": "攻擊",
                "spells": "技能",
                "survival": "生存",
                "shop": "商店",
                "discounts": "折扣",
                "fortune": "運氣",
            }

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
                b_ru, b_en, b_cn, b_tw = _loc4(all_toks, cat_tok, b_slug)
                if b_slug in _TW_BRANCH_OVERRIDE:
                    b_tw = _TW_BRANCH_OVERRIDE[b_slug]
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

                    def _b_tok(tmap: dict[str, str], fallbacks: tuple[dict[str, str], ...], suffix: str, dft: str) -> str:
                        for kcand in (f"dota_labyrinthblessing_{bt}_{suffix}:f", f"dota_labyrinthblessing_{bt}_{suffix}"):
                            v = _loc_one(tmap, fallbacks, kcand, "")
                            if v:
                                return v
                        return dft

                    dft_nm = _pretty_id(bt, ("bonus_",))
                    nm_en = _fmt_blessing_desc(_b_tok(en_tokens, (ru_tokens,), "name", dft_nm), val, cost, "en")
                    nm_ru = _fmt_blessing_desc(_b_tok(ru_tokens, (en_tokens,), "name", nm_en), val, cost, "ru")
                    nm_cn = _fmt_blessing_desc(_b_tok(zh_cn_tokens, (zh_tw_tokens, en_tokens), "name", nm_en), val, cost, "zh_cn")
                    nm_tw_raw = _b_tok(zh_tw_tokens, (), "name", "")
                    nm_tw = _fmt_blessing_desc(nm_tw_raw, val, cost, "zh_tw") if nm_tw_raw else nm_cn.translate(_S2T_MAP)
                    ds_en_raw = _b_tok(en_tokens, (), "desc", "")
                    ds_ru_raw = _b_tok(ru_tokens, (en_tokens,), "desc", "")
                    ds_cn_raw = _b_tok(zh_cn_tokens, (zh_tw_tokens, en_tokens), "desc", "")
                    ds_tw_raw = _b_tok(zh_tw_tokens, (), "desc", "")
                    ds_cn = _fmt_blessing_desc(ds_cn_raw, val, cost, "zh_cn")
                    ds_tw = _fmt_blessing_desc(ds_tw_raw, val, cost, "zh_tw") if ds_tw_raw else ds_cn.translate(_S2T_MAP)
                    icon_svg = str((btypes.get(bt) or {}).get("szIconImage") or "")
                    blessings_out["nodes"][nid] = {
                        "id": nid,
                        "branch": b_slug,
                        "branch_ru": b_ru,
                        "branch_en": b_en,
                        "branch_zh_cn": b_cn,
                        "branch_zh_tw": b_tw,
                        "tier": tier_idx,
                        "type": bt,
                        "cost": cost,
                        "cum_cost": cum_cost,
                        "value": val,
                        "prereq": prev_id,
                        "is_keystone": tier_idx in (4, 8),
                        "name_ru": nm_ru,
                        "name_en": nm_en,
                        "name_zh_cn": nm_cn,
                        "name_zh_tw": nm_tw,
                        "description_ru": _fmt_blessing_desc(ds_ru_raw, val, cost, "ru"),
                        "description_en": _fmt_blessing_desc(ds_en_raw, val, cost, "en"),
                        "description_zh_cn": ds_cn,
                        "description_zh_tw": ds_tw,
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
                        "name_zh_cn": b_cn,
                        "name_zh_tw": b_tw,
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
            raise ValueError("Invalid blessings.vdata_c") from exc

    # Apply cached Russian translations for entries Valve hasn't localized to Russian yet
    tr_cache_path = DB_PATH.parent / "ru_translations.json"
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

    splashy = {}
    for event in ("plunge", "splash"):
        key = f"npc_dota_dark_carnival_funhouse_event_npc_splashy_{event}_str_agi_description"
        match = re.search(r"Gain (\d+) Strength and lose (\d+) Agility", en_tokens[key], re.I)
        if not match:
            raise ValueError(f"Unknown Splashy rule: {key}")
        splashy[event] = {"gain": int(match[1]), "loss": int(match[2])}
    db = {
        "meta": {
            "schema_version": 1,
            "extracted_at": datetime.now(timezone.utc).isoformat(),
            "steam_build_id": steam_build_id(dota_root),
            "splashy": splashy,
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
    output_path.write_text(json.dumps(db, ensure_ascii=False, indent=2), encoding="utf-8", newline="\n")

    return db


def write_dota_items_database(dota_path: str, output_path: Path) -> dict[str, Any]:
    """Extract standard Dota 2 5v5 item catalog (exact patch prices, stack rules, recipes) from local VPK."""
    dota_root = Path(dota_path)
    vpk_path = dota_root / "game" / "dota" / "pak01_dir.vpk"
    if not vpk_path.is_file():
        raise FileNotFoundError(f"Dota 2 VPK not found: {vpk_path}")

    wanted = [
        "scripts/npc/items.txt",
        "resource/localization/items_english.txt",
        "resource/localization/items_russian.txt",
        "resource/localization/abilities_english.txt",
        "resource/localization/abilities_russian.txt",
    ]
    vpk_files = read_vpk_files(str(vpk_path), wanted)
    raw_items = vpk_files.get("scripts/npc/items.txt", b"").decode("utf-8-sig", errors="replace")
    abilities = parse_kv1(raw_items).get("DOTAAbilities", {})
    if not isinstance(abilities, dict) or not abilities:
        raise ValueError("Failed to parse scripts/npc/items.txt from VPK")

    en_tok = _load_loc_tokens([
        vpk_files.get("resource/localization/items_english.txt", b""),
        vpk_files.get("resource/localization/abilities_english.txt", b""),
    ])
    ru_tok = _load_loc_tokens([
        vpk_files.get("resource/localization/items_russian.txt", b""),
        vpk_files.get("resource/localization/abilities_russian.txt", b""),
    ])

    items_out: dict[str, Any] = {}
    recipe_costs: set[int] = set()
    always_include = {
        "item_ward_observer",
        "item_ward_dispenser",
        "item_tango_single",
        "item_ultimate_scepter_2",
        "item_aghanims_shard",
        "item_aegis",
        "item_cheese",
        "item_refresher_shard",
    }

    for iid, entry in abilities.items():
        if not isinstance(entry, dict) or not iid.startswith("item_"):
            continue
        if entry.get("ItemIsNeutralDrop") == "1" or entry.get("ItemIsNeutralActiveDrop") == "1":
            continue
        try:
            cost = int(entry.get("ItemCost") or 0)
        except (TypeError, ValueError):
            cost = 0
        purch = str(entry.get("ItemPurchasable", "1")) != "0"

        if iid.startswith("item_recipe_"):
            if purch and cost > 0:
                recipe_costs.add(cost)
            continue

        if iid not in always_include:
            if not purch or cost <= 0:
                continue

        stackable = str(entry.get("ItemStackable", "0")) == "1"
        try:
            init_chg = max(1, int(entry.get("ItemInitialCharges") or 1))
        except (TypeError, ValueError):
            init_chg = 1
        unit_cost = (cost // init_chg) if (stackable and init_chg > 1) else cost
        if iid == "item_ward_observer":
            cost = 0
            unit_cost = 0
        elif iid == "item_tango_single":
            cost = 30
            unit_cost = 30
            stackable = False
        elif iid == "item_ward_dispenser":
            cost = 50
            unit_cost = 50
            stackable = True

        tex = str(entry.get("AbilityTextureName") or iid).strip()
        if tex.startswith("item_"):
            tex = tex[5:]
        loc_key = f"dota_tooltip_ability_{iid}"
        fallback_name = iid[5:].replace("_", " ").title()
        name_en = _loc_one(en_tok, (), loc_key, fallback_name)
        name_ru = _loc_one(ru_tok, (en_tok,), loc_key, name_en)

        items_out[iid] = {
            "id": iid,
            "name": name_en,
            "name_ru": name_ru,
            "cost": cost,
            "unit_cost": unit_cost,
            "stackable": stackable,
            "initial_charges": init_chg,
            "texture": tex,
            "cdn_image": f"/icons/dota_items/{iid}.png",
        }

    # Sentinel for any recipe scroll held in inventory/backpack/stash (exact cost resolved dynamically from gold delta)
    items_out["item_recipe"] = {
        "id": "item_recipe",
        "name": "Recipe",
        "name_ru": "Рецепт",
        "cost": 0,
        "unit_cost": 0,
        "stackable": False,
        "initial_charges": 1,
        "texture": "recipe",
        "cdn_image": "/icons/dota_items/item_recipe.png",
    }

    payload = {
        "meta": {
            "schema_version": 1,
            "extracted_at": datetime.now(timezone.utc).isoformat(),
            "steam_build_id": steam_build_id(dota_root),
            "item_count": len(items_out),
            "shard_cost": items_out.get("item_aghanims_shard", {}).get("cost", 1400),
            "scepter_blessing_cost": items_out.get("item_ultimate_scepter_2", {}).get("cost", 5800),
        },
        "recipe_costs": sorted(recipe_costs),
        "items": dict(sorted(items_out.items())),
    }
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8", newline="\n")
    return payload


def extract_database(dota_path: str = DEFAULT_DOTA_PATH, output_path: Path = DB_PATH) -> dict[str, Any]:
    """Publish a validated bundle and return its database to library callers."""
    from .prepare_bundle import prepare, replace_bytes
    bundle = prepare(dota_path, export=output_path == DB_PATH)
    content = (bundle / "dark_carnival_db.json").read_bytes()
    if output_path != DB_PATH:
        output_path.parent.mkdir(parents=True, exist_ok=True)
        replace_bytes(output_path, content)
    return json.loads(content)


if __name__ == "__main__":
    from .prepare_bundle import main
    main()
