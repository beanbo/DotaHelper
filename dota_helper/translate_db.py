"""Translate untranslated Dark Carnival item, souvenir, and tarot descriptions to Russian."""

from __future__ import annotations

import concurrent.futures
import json
import re
from pathlib import Path
from typing import Any

from .analyzer import _chat_completion_json, _make_client
from .config import DATA_DIR, DB_PATH, Settings

TRANSLATIONS_PATH = DATA_DIR / "ru_translations.json"

BATCH_SCHEMA: dict[str, Any] = {
    "type": "json_schema",
    "json_schema": {
        "name": "ru_translations",
        "strict": True,
        "schema": {
            "type": "object",
            "additionalProperties": False,
            "required": ["entries"],
            "properties": {
                "entries": {
                    "type": "array",
                    "items": {
                        "type": "object",
                        "additionalProperties": False,
                        "required": ["id", "ru"],
                        "properties": {
                            "id": {"type": "string"},
                            "ru": {"type": "string"},
                        },
                    },
                }
            },
        },
    },
}


def needs_ru_translation(text: str) -> bool:
    if not text or not text.strip():
        return False
    has_cyr = bool(re.search(r"[а-яА-ЯёЁ]", text))
    has_lat = bool(re.search(r"[a-zA-Z]{4,}", text))
    return has_lat and not has_cyr


def _clean_tarot_placeholders(text: str) -> str:
    """Replace raw Valve {d:...} tokens in Tarot descriptions with clean readable markers."""
    repl = {
        "{d:gold}": "X",
        "{d:ShopItemSlot}": "+X",
        "{d:ShopDiscount}%": "X%",
        "{d:TeamRewardGold}%": "X%",
        "{d:EnemyCount}%": "X%",
        "{d:EndRoundKillsRewardGold}%": "X%",
        "{d:RewardGold}%": "X%",
    }
    out = text
    for k, v in repl.items():
        out = out.replace(k, v)
    out = re.sub(r"\{d:[^}]+\}", "X", out)
    return out


def _translate_batch(
    batch: list[tuple[str, str, str]],
    category: str,
    settings: Settings,
) -> dict[str, str]:
    # Use gpt-6.1-terra (fast, crisp natural Russian, supports reasoning_effort="none")
    tr_settings = Settings(
        openai_api_key=settings.openai_api_key,
        openai_model="gpt-6.1-terra",
        reasoning_effort="none",
        openai_proxy=settings.openai_proxy,
    )
    client = _make_client(tr_settings)

    payload_lines = []
    for entry_id, name, desc in batch:
        payload_lines.append(f"ID: {entry_id}\nNAME: {name}\nTEXT: {desc}\n---")

    system_prompt = (
        "Ты профессиональный локализатор Dota 2 на русский язык (официальный стиль Valve для режима «Балаган безумия»).\n"
        "Переведи описания предметов, сувениров и карт Таро с английского на естественный, лаконичный и точный русский язык.\n"
        "Правила:\n"
        "1. Сохраняй все числа, проценты, секунды, радиусы и переносы строк точно.\n"
        "2. В квадратных скобках переводи тип эффекта: [Passive: ...] -> [Пассивно: ...], [Active: ...] -> [Активно: ...].\n"
        "3. Названия способностей и механик Dota 2 переводи естественно и понятно для игрока в Доту (напр. cleave -> прорубающий урон, lifesteal -> вампиризм, spell amp -> усиление заклинаний, cooldown reduction -> снижение перезарядки, root -> оцепенение, bash -> оглушение, armor -> броня, magic resistance -> сопротивление магии, splash -> урон по области, illusion -> иллюзия, charge -> заряд, refresh -> перезарядка/сброс КД).\n"
        "4. Названия самих героев или фирменных скиллов можно оставлять узнаваемыми (напр. Acorn Shot, Astral Step, Tempest Double, Shodo Sai), если так понятнее игроку Dota 2.\n"
        "5. Верни строго JSON-массив entries с точно такими же id."
    )

    user_prompt = f"Категория: {category}\nПереведи следующие {len(batch)} записей на русский язык:\n\n" + "\n".join(payload_lines)

    data = _chat_completion_json(
        client=client,
        settings=tr_settings,
        response_format=BATCH_SCHEMA,
        max_output_tokens=3600,
        temperature=0.2,
        messages=[
            {"role": "system", "content": system_prompt},
            {"role": "user", "content": user_prompt},
        ],
    )
    return {e["id"]: e["ru"].strip() for e in data.get("entries", []) if e.get("id") and e.get("ru")}


def load_translation_cache() -> dict[str, dict[str, str]]:
    if TRANSLATIONS_PATH.exists():
        try:
            raw = json.loads(TRANSLATIONS_PATH.read_text(encoding="utf-8"))
            return {
                "items": dict(raw.get("items") or {}),
                "souvenirs": dict(raw.get("souvenirs") or {}),
                "tarots": dict(raw.get("tarots") or {}),
            }
        except Exception:
            pass
    return {"items": {}, "souvenirs": {}, "tarots": {}}


def save_translation_cache(cache: dict[str, dict[str, str]]) -> None:
    DATA_DIR.mkdir(parents=True, exist_ok=True)
    TRANSLATIONS_PATH.write_text(json.dumps(cache, ensure_ascii=False, indent=2), encoding="utf-8")


def translate_missing_descriptions(db_path: Path = DB_PATH) -> dict[str, int]:
    settings = Settings.load()
    db = json.loads(db_path.read_text(encoding="utf-8"))
    cache = load_translation_cache()

    todo: list[tuple[str, str, str, str]] = []  # (cat, id, name, text)
    for cat in ("items", "souvenirs", "tarots"):
        for eid, obj in db.get(cat, {}).items():
            desc = obj.get("description_ru") or ""
            if not needs_ru_translation(desc):
                continue
            if eid in cache[cat] and cache[cat][eid]:
                obj["description_ru"] = cache[cat][eid]
                continue
            clean_src = _clean_tarot_placeholders(desc) if cat == "tarots" else desc
            todo.append((cat, eid, obj.get("name_ru") or eid, clean_src))

    # Group into batches of ~22 items per API call and run in parallel
    batches: list[tuple[str, list[tuple[str, str, str]]]] = []
    for cat in ("items", "souvenirs", "tarots"):
        cat_rows = [(eid, name, txt) for c, eid, name, txt in todo if c == cat]
        batch_size = 20
        for i in range(0, len(cat_rows), batch_size):
            batches.append((cat, cat_rows[i : i + batch_size]))

    translated_counts = {"items": 0, "souvenirs": 0, "tarots": 0}
    if batches:
        with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
            futures = {
                pool.submit(_translate_batch, b_rows, cat, settings): (cat, b_rows)
                for cat, b_rows in batches
            }
            for fut in concurrent.futures.as_completed(futures):
                cat, _ = futures[fut]
                res_map = fut.result()
                for eid, ru_txt in res_map.items():
                    cache[cat][eid] = ru_txt
                    if eid in db.get(cat, {}):
                        db[cat][eid]["description_ru"] = ru_txt
                        translated_counts[cat] += 1

    save_translation_cache(cache)
    db_path.write_text(json.dumps(db, ensure_ascii=False, indent=2), encoding="utf-8")
    return translated_counts


if __name__ == "__main__":
    counts = translate_missing_descriptions()
    print("Translated counts:", json.dumps(counts, ensure_ascii=False))
