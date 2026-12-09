"""OpenAI Vision screenshot analyzer & AI strategy generator grounded in official Dark Carnival DB."""

from __future__ import annotations

import json
import logging
from datetime import datetime, timezone
from typing import Any

import httpx2
from openai import OpenAI

from .capture import CaptureResult
from .config import Settings
from .recipes import GameDatabase

log = logging.getLogger("dota_helper.analyzer")

SCAN_RESPONSE_SCHEMA: dict[str, Any] = {
    "type": "json_schema",
    "json_schema": {
        "name": "dark_carnival_advice",
        "strict": True,
        "schema": {
            "type": "object",
            "additionalProperties": False,
            "required": [
                "screen_type",
                "action_mode",
                "confidence",
                "stage_info",
                "detected_hero",
                "detected_allies",
                "detected_gold",
                "detected_lives",
                "detected_inventory",
                "detected_souvenirs",
                "headline",
                "top_pick",
                "summary",
                "should_reroll",
                "reroll_reason",
                "long_term_plan",
                "target_build",
                "target_souvenirs",
                "offers",
                "next_steps",
            ],
            "properties": {
                "screen_type": {
                    "type": "string",
                    "enum": [
                        "shop",
                        "souvenir_choice",
                        "augment_choice",
                        "tarot_choice",
                        "event_choice",
                        "hero_select",
                        "gameplay",
                        "other",
                    ],
                },
                "action_mode": {
                    "type": "string",
                    "enum": [
                        "BUY_ITEMS",
                        "REROLL_FIRST",
                        "SKIP_AND_SAVE",
                        "PICK_CARD",
                        "SOCKET_AUGMENT",
                    ],
                },
                "confidence": {"type": "number"},
                "stage_info": {"type": ["string", "null"]},
                "detected_hero": {"type": ["string", "null"]},
                "detected_allies": {
                    "type": "array",
                    "items": {"type": "string"},
                },
                "detected_gold": {"type": ["integer", "null"]},
                "detected_lives": {"type": ["integer", "null"]},
                "detected_inventory": {
                    "type": "array",
                    "items": {"type": "string"},
                },
                "detected_souvenirs": {
                    "type": "array",
                    "items": {"type": "string"},
                },
                "headline": {"type": "string"},
                "top_pick": {"type": ["string", "null"]},
                "summary": {"type": "string"},
                "should_reroll": {"type": "boolean"},
                "reroll_reason": {"type": "string"},
                "long_term_plan": {"type": "string"},
                "target_build": {
                    "type": "array",
                    "items": {
                        "type": "object",
                        "additionalProperties": False,
                        "required": ["name", "role"],
                        "properties": {
                            "name": {"type": "string"},
                            "role": {"type": "string"},
                        },
                    },
                },
                "target_souvenirs": {
                    "type": "array",
                    "items": {"type": "string"},
                },
                "offers": {
                    "type": "array",
                    "items": {
                        "type": "object",
                        "additionalProperties": False,
                        "required": [
                            "name",
                            "kind",
                            "verdict",
                            "priority_rank",
                            "price",
                            "reason",
                            "builds_into",
                        ],
                        "properties": {
                            "name": {"type": "string"},
                            "kind": {
                                "type": "string",
                                "enum": [
                                    "antique",
                                    "item",
                                    "component",
                                    "souvenir",
                                    "augment",
                                    "tarot",
                                    "hero",
                                    "event",
                                    "other",
                                ],
                            },
                            "verdict": {
                                "type": "string",
                                "enum": ["MUST_BUY", "BUY", "CONSIDER", "SKIP"],
                            },
                            "priority_rank": {"type": "integer"},
                            "price": {"type": ["integer", "null"]},
                            "reason": {"type": "string"},
                            "builds_into": {
                                "type": "array",
                                "items": {"type": "string"},
                            },
                        },
                    },
                },
                "next_steps": {
                    "type": "array",
                    "items": {"type": "string"},
                },
            },
        },
    },
}

AI_STRATEGY_SCHEMA: dict[str, Any] = {
    "type": "json_schema",
    "json_schema": {
        "name": "dark_carnival_strategy",
        "strict": True,
        "schema": {
            "type": "object",
            "additionalProperties": False,
            "required": [
                "name",
                "summary",
                "priorities",
                "wishlist_item_ids",
                "wishlist_souvenir_ids",
            ],
            "properties": {
                "name": {"type": "string"},
                "summary": {"type": "string"},
                "priorities": {"type": "array", "items": {"type": "string"}},
                "wishlist_item_ids": {"type": "array", "items": {"type": "string"}},
                "wishlist_souvenir_ids": {"type": "array", "items": {"type": "string"}},
            },
        },
    },
}


def _make_client(settings: Settings) -> OpenAI:
    api_key = settings.openai_api_key.strip()
    if not api_key:
        raise ValueError("Не задан OPENAI_API_KEY. Укажи ключ в Настройках или в файле .env.")
    proxy = settings.openai_proxy.strip()
    if proxy:
        http_client = httpx2.Client(proxy=proxy, timeout=60.0)
        return OpenAI(api_key=api_key, http_client=http_client, timeout=60.0)
    return OpenAI(api_key=api_key, timeout=60.0)


def _is_reasoning_family(model: str) -> bool:
    m = (model or "").lower()
    # GPT-5+, GPT-6+, o-series use max_completion_tokens + reasoning_effort; only legacy gpt-4/3 use max_tokens
    return not m.startswith(("gpt-4", "gpt-3"))


def list_available_vision_models(settings: Settings) -> list[str]:
    """Fetch live chat/vision-capable model IDs from the user's OpenAI account."""
    client = _make_client(settings)
    skip_words = (
        "audio", "realtime", "transcribe", "tts", "whisper", "embedding",
        "moderation", "image", "live", "search", "healthcare", "codex", "diarize",
    )
    out = []
    for m in client.models.list().data:
        mid = m.id
        low = mid.lower()
        if any(w in low for w in skip_words):
            continue
        if any(char.isdigit() for char in mid) and ("-202" in mid):
            continue
        if low.startswith(("gpt-6", "gpt-5", "gpt-4.1", "gpt-4o", "o3", "o4", "chat-latest")):
            out.append(mid)
    out.sort(reverse=True)
    return out


def _chat_completion_json(
    client: OpenAI,
    settings: Settings,
    messages: list[dict[str, Any]],
    response_format: dict[str, Any],
    max_output_tokens: int,
    temperature: float = 0.2,
) -> dict[str, Any]:
    """Call Chat Completions with proper parameters for both GPT-5.x/6.x/o-series and GPT-4.x models."""
    model = settings.openai_model
    if _is_reasoning_family(model):
        effort = (settings.reasoning_effort or "low").strip().lower()
        if effort == "none":
            token_budget = max_output_tokens
        elif effort == "low":
            token_budget = max(max_output_tokens * 2, 2200)
        else:
            token_budget = max(max_output_tokens * 3, 3600)
        kwargs: dict[str, Any] = {
            "model": model,
            "max_completion_tokens": token_budget,
            "response_format": response_format,
            "messages": messages,
            "reasoning_effort": effort,
        }
        try:
            resp = client.chat.completions.create(**kwargs)
        except Exception as exc:
            if effort == "none" and "reasoning_effort" in str(exc).lower():
                kwargs["reasoning_effort"] = "low"
                kwargs["max_completion_tokens"] = max(max_output_tokens * 2, 2200)
                resp = client.chat.completions.create(**kwargs)
            else:
                raise
    else:
        resp = client.chat.completions.create(
            model=model,
            temperature=temperature,
            max_tokens=max_output_tokens,
            response_format=response_format,
            messages=messages,
        )
    raw_content = resp.choices[0].message.content or "{}"
    return json.loads(raw_content)


def _format_souvenir_augment(aug: dict[str, Any]) -> str:
    """Format souvenir augment values clearly showing Rare (index 2) & Legendary (index 3) tiers."""
    parts = []
    for ch in aug.get("changes") or []:
        stat = ch.get("stat", "")
        vals = str(ch.get("values", "")).split()
        if len(vals) >= 4:
            parts.append(f"{stat}: Rare {vals[2]} / Leg {vals[3]}")
        elif vals:
            parts.append(f"{stat}: {'/'.join(vals)}")
    return f"{aug.get('label', aug.get('id', ''))} ({', '.join(parts)})"


def _compute_inventory_antique_hints(
    db: GameDatabase,
    hero_id: str,
    inventory: list[str],
) -> list[str]:
    """Identify hero-pool Antiques where the player already owns at least one component."""
    if not hero_id or not inventory or hero_id not in db.heroes:
        return []
    hero = db.heroes[hero_id]
    pool_antiques = hero.get("pool_antiques") or []
    hints: list[tuple[int, str]] = []
    for aid in pool_antiques:
        plan = db.compute_wishlist_plan([aid], inventory, hero_id)
        if not plan["targets"]:
            continue
        t = plan["targets"][0]
        if t["owned"] or t["progress_pct"] <= 0:
            continue
        have = [s["name_en"] for s in t["direct_steps"] if s["owned"]]
        need = [s["name_en"] for s in t["direct_steps"] if not s["owned"]]
        if have or t["progress_pct"] >= 15:
            hints.append(
                (
                    t["progress_pct"],
                    f"{t['name_en']} ({t['progress_pct']}% готов, осталось {t['remaining_cost']}g | есть: {', '.join(have) or 'части'} | нужно: {', '.join(need)})",
                )
            )
    hints.sort(key=lambda x: -x[0])
    return [text for _, text in hints[:5]]


def _build_context_block(
    db: GameDatabase,
    run_state: dict[str, Any],
    wishlist_plan: dict[str, Any],
    lang: str,
) -> str:
    lines: list[str] = []
    hero_id = run_state.get("hero_id") or ""
    hero = db.heroes.get(hero_id) if hero_id else None

    if hero:
        lines.append(f"HERO: {hero['name_en']} (id={hero_id}, attr={hero['attribute']})")
    else:
        lines.append("HERO: Not selected yet (detect from screenshot)")

    allies = run_state.get("allies") or []
    if allies:
        lines.append("ALLIES: " + ", ".join(db.heroes[a]["name_en"] for a in allies if a in db.heroes))

    meta_bits = [f"Difficulty: {run_state.get('difficulty', 1)}/5"]
    if run_state.get("stage"):
        meta_bits.append(f"Last stage: {run_state['stage']}")
    if run_state.get("lives") is not None:
        meta_bits.append(f"Last lives: {run_state['lives']}")
    if run_state.get("gold") is not None:
        meta_bits.append(f"Last gold: {run_state['gold']}g")
    lines.append("RUN STATUS: " + " | ".join(meta_bits))

    # Strategy & persistent Long-Term Plan memory
    strat_name = run_state.get("strategy_name") or ""
    strat_notes = run_state.get("strategy_notes") or ""
    if strat_name or strat_notes:
        lines.append(f"PLAYER STRATEGY: {strat_name}" + (f" | Note: {strat_notes}" if strat_notes else ""))

    prev_plan = (run_state.get("long_term_plan") or "").strip()
    if prev_plan:
        lines.append(f"PREVIOUS LONG-TERM PLAN (keep coherent unless major new souvenir/item changes direction): {prev_plan}")

    prev_build = run_state.get("target_build") or []
    if prev_build:
        b_str = ", ".join(f"{x.get('name_ru') or x.get('name')} ({x.get('role', '')})" for x in prev_build[:6])
        lines.append(f"PREVIOUS TARGET 6-SLOT BUILD (stay consistent unless better synergy appears): {b_str}")

    hist = run_state.get("scan_history") or []
    if hist:
        recent = " -> ".join(f"[{h.get('screen_type')}] {h.get('headline', '')[:65]}" for h in hist[:3])
        lines.append(f"RECENT DECISIONS: {recent}")

    # Wishlist & exact component shopping list
    targets = wishlist_plan.get("targets") or []
    if targets:
        lines.append("\nPLAYER WISHLIST (HIGHEST PRIORITY):")
        for t in targets:
            status = "OWNED" if t["owned"] else f"{t['progress_pct']}% ({t['remaining_cost']}g left)"
            steps = ", ".join(f"{s['name_en']}({'OK' if s['owned'] else 'NEED'})" for s in t.get("direct_steps", []))
            lines.append(f"  - {t['name_en']} [{status}]" + (f" <- {steps}" if steps else ""))

    shopping = wishlist_plan.get("shopping_list") or []
    if shopping:
        lines.append("NEEDED WISHLIST COMPONENTS:")
        for comp in shopping[:18]:
            for_t = ", ".join(x["name"] for x in comp["for_targets"])
            lines.append(f"  - {comp['name_en']} ({comp['cost']}g) x{comp['count']} -> {for_t}")

    wsouvs = run_state.get("wishlist_souvenirs") or []
    if wsouvs:
        lines.append("WISHLIST SOUVENIRS: " + ", ".join(db.souvenir_name(s, "en") for s in wsouvs))

    banned = run_state.get("banned_items") or []
    if banned:
        lines.append("PLAYER BANNED ITEMS (NEVER RECOMMEND OR PUT IN TARGET BUILD!): " + ", ".join(db.item_name(b, "en") for b in banned))

    # Current inventory & automatic Antique convergence hints
    inv = run_state.get("inventory") or []
    if inv:
        lines.append(f"\nTRACKED INVENTORY ({len(inv)}/6 slots): " + ", ".join(db.item_name(i, "en") for i in inv))
        if hero_id:
            conv = _compute_inventory_antique_hints(db, hero_id, inv)
            if conv:
                lines.append("CLOSEST HERO ANTIQUES FROM CURRENT INVENTORY:")
                for c in conv:
                    lines.append(f"  - {c}")

    # CRITICAL: Owned Souvenirs + EXACT possible augment pool for Random Souvenir Augment!
    osouvs = run_state.get("owned_souvenirs") or []
    if osouvs:
        total_augs = sum(len(db.souvenirs.get(sid, {}).get("augments") or []) for sid in osouvs)
        lines.append(
            f"\nOWNED SOUVENIRS ({len(osouvs)} total; 'Случайная примочка для сувенира' rolls ONLY from these {total_augs} augments!):"
        )
        for sid in osouvs:
            s = db.souvenirs.get(sid)
            if not s:
                continue
            desc = (s.get("description_ru") or s.get("description_en") or "")[:180].replace("\n", " ")
            lines.append(f"  - {s['name_en']}: {desc}")
            augs = s.get("augments") or []
            if augs:
                for a in augs:
                    chance = round(100 / max(total_augs, 1))
                    lines.append(f"      * Possible Augment (~{chance}% chance): {_format_souvenir_augment(a)}")
            else:
                lines.append("      * (No custom augments listed in DB)")
    else:
        lines.append("\nOWNED SOUVENIRS: None tracked yet (check bottom-right 'СУВЕНИРЫ' icon on screenshot!)")

    # Hero-specific pool reference (compact!)
    if hero:
        lines.append("\nHERO OFFICIAL ANTIQUE POOL (exact recipes):")
        for aid in hero.get("pool_antiques", []):
            it = db.items.get(aid)
            if not it:
                continue
            rec = it.get("recipe")
            rec_str = ""
            if rec and rec.get("variants"):
                comps = " + ".join(db.item_name(c, "en") for c in rec["variants"][0])
                rec_str = f" = {comps}" + (f" + {rec['recipe_cost']}g" if rec.get("recipe_cost") else "")
            desc = (it.get("description_ru") or it.get("description_en") or ", ".join(it.get("stats", [])[:3]))[:110].replace("\n", " ")
            lines.append(f"  - {it['name_en']} ({it['total_cost']}g){rec_str} | {desc}")

        lines.append("HERO NORMAL SHOP ITEMS: " + ", ".join(db.item_name(i, "en") for i in hero.get("pool_items", [])))

        # Keep primary souvenirs super concise (16 max) so prompt stays fast
        prim = hero.get("pool_souvenirs", [])[:16]
        if prim:
            lines.append("HERO PRIMARY SOUVENIRS:")
            for sid in prim:
                s = db.souvenirs.get(sid)
                if s:
                    aug_short = "; ".join(_format_souvenir_augment(a) for a in (s.get("augments") or [])[:2])
                    sdesc = (s.get("description_ru") or s.get("description_en") or "")[:95].replace("\n", " ")
                    lines.append(f"  - {s['name_en']}: {sdesc}" + (f" [Примочки: {aug_short}]" if aug_short else ""))
    else:
        roster = ", ".join(f"{h['name_en']} ({h['attribute']})" for h in db.heroes.values())
        lines.append(f"\nPLAYABLE HEROES (29): {roster}")

    return "\n".join(lines)


def analyze_screenshot(
    capture: CaptureResult,
    db: GameDatabase,
    run_state: dict[str, Any],
    settings: Settings,
    scan_id: str,
    user_note: str = "",
) -> dict[str, Any]:
    """Send screenshot + exact Dark Carnival context to OpenAI Vision and cross-verify recipes."""
    client = _make_client(settings)
    lang = settings.language or "ru"
    wishlist_plan = db.compute_wishlist_plan(
        run_state.get("wishlist_items") or [],
        run_state.get("inventory") or [],
        run_state.get("hero_id") or None,
    )
    context_text = _build_context_block(db, run_state, wishlist_plan, lang)

    lang_instruction = (
        "Отвечай строго на РУССКОМ языке (названия предметов/сувениров Dota 2 оставляй привычными, как в клиенте: Spell Prism, Slippers of the Abyss, Commander's Warhorn)."
        if lang == "ru"
        else "Respond in English."
    )

    system_prompt = (
        "Ты топ-тренер по Dota 2 PvE-режиму «Балаган безумия» (Dark Carnival / Midway of Madness). Игрок принимает решение за 5–15 секунд — будь быстрым, конкретным и стратегически дальновидным.\n"
        f"{lang_instruction}\n\n"
        "КРИТИЧЕСКИЕ МЕХАНИКИ РЕЖИМА (ОБЯЗАТЕЛЬНО УЧИТЫВАЙ):\n"
        "1. МЕТА СУВЕНИРОВ И ПРИМОЧЕК (1 ТОП-СУВЕНИР > 4 ПОСРЕДСТВЕННЫХ!):\n"
        "   - Случайная примочка для сувенира у Помятыша роллит СТРОГО для одного из УЖЕ НАДЕТЫХ сувениров игрока! Смотри OWNED SOUVENIRS и Possible Augments.\n"
        "   - Главное правило высоких сложностей (Harlequin / Puppet King / N5-N6 по статистике 1.8 млн матчей): возьми 1 билд-определяющий S+ сувенир (напр. Commander's Warhorn / Stonehall Gauntlet на ЛК, Conifer Caltrops на Hoodwink, Captain's Wheel на Kunkka, Rocket Rig / Wingman's Badge на Маг-Гиро, Bottomless Gullet на Largo, Deadeye Flintlocks на Muerta, либо универсальные N5-монстры: Shopkeeper's Favor, Aggron's Lucky Tibia, Nishai Totem, Veil of Avernus, King's Pincer, Razzil's Midas Tonic, Jaw of the Vile, Grand Magus Staff, Phoenix Ash) и НЕ разбавляй пул мусорными сувенирами — стакай все Редкие/Легендарные примочки именно в него!\n"
        "   - ТРЮК ХАЙ-ПТС (ПРИМОЧКА > БАЗА ПРЕДМЕТА): если в лавке выпал ненужный предмет, но со встроенной ТОПОВОЙ Легендарной примочкой (+2 ключевого скилла) — его можно купить ради извлечения у Переработуса! Стакай все лучшие примочки в ОДИН постоянный кор-слот, чтобы Копирка и Дузя (Усилитель примочек) умножили их все сразу!\n"
        "   - Редкие/легендарные примочки часто имеют красный «жуткий» дебафф внизу карточки — всегда оценивай, критичен ли штраф (напр. -4 скорости — ерунда, а -HP / -лечение / -15% урона — опасно).\n"
        "2. ВСТАВКА ПРИМОЧКИ В ЯЧЕЙКУ (screen_type='augment_choice', action_mode='SOCKET_AUGMENT'):\n"
        "   - При улучшении предмета в апгрейд/реликвию (напр. Vladmir's -> Ristul's Devotion, Phase Boots -> Slippers of the Abyss, Vambrace -> Treads of Ermacor, Sange -> Paladin Sword) все примочки в его ячейках СОХРАНЯЮТСЯ!\n"
        "   - При продаже предмета примочка ПРОПАДАЕТ (без Извлекателя). Поэтому ВСЕГДА рекомендуй вставлять сильные примочки в постоянные/улучшаемые ключевые слоты, а НЕ во временные предметы вроде Bracer / Wraith Band / Null Talisman!\n"
        "3. ЭКОНОМИКА ЛАВКИ И «СИДИНГ» (SHOP SEEDING):\n"
        "   - Золото ПЕРЕНОСИТСЯ между раундами! Ты НЕ обязан советовать покупку в каждой лавке.\n"
        "   - СИДИНГ ЛАВКИ (ключевая механика!): наличие базового компонента в инвентаре (Vladmir's, Ogre Axe, Ring of Health, Phase Boots, Vambrace, Sange, Platemail, Voodoo Mask, Dragon Lance, Soul Booster) СИЛЬНО повышает шанс выпадения колонки с его апгрейдом/Реликвией в следующих лавках! Покупка дешёвого сид-компонента под кор-реликвию очень выгодна.\n"
        "   - СКИДКИ 22% В ПРИОРИТЕТЕ: если на нужный компонент, полезный слот выживаемости/кора или Ограниченное предложение (нельзя закрепить!) висит зелёная «СКИДКА 22%» (без вредного красного проклятия) — БЕРИ В ПЕРВУЮ ОЧЕРЕДЬ пока есть скидка, это чистая экономия 200–1300g! Компонент со скидкой 22% выгоднее брать раньше, чем такой же по важности компонент за полную цену или с наценкой +35%.\n"
        "   - У каждой колонки и у Примочек есть кнопка «Закрепить» (булавка 📌): если 1 товар нужен, а остальные колонки мусор — советуй закрепить нужное и сделать реролл. «Ограниченное предложение» со скидкой закрепить НЕЛЬЗЯ (исчезнет при реролле/выходе), но там часто выгодный Aghanim's Shard / кор со скидкой!\n"
        "   - Компонент со встроенной примочкой стоит ДОРОЖЕ базовой цены (переплата +250..600g), а отдельная примочка справа («ПРИМОЧКИ») ещё дороже. НЕ советуй переплачивать за слабую примочку или предмет с вредным красным дебаффом! Но чистая Редкая/Легендарная примочка на нужном компоненте — огромный плюс (перенесётся в реликвию).\n"
        "   - Если в лавке нет сильных компонентов под стратегию/wishlist/близкую реликвию:\n"
        "     * При дешёвой замене (бесплатно или <= 150g и остаётся >= 700g) → ставь action_mode='REROLL_FIRST', should_reroll=true, headline: «Ничего не бери — жми реролл (Xg)».\n"
        "     * При дорогом реролле или малом банке золота → ставь action_mode='SKIP_AND_SAVE', should_reroll=false, headline: «Ничего не покупай — копи золото».\n"
        "4. PvE-МЕТА «БАЛАГАНА БЕЗУМИЯ» (ЭТО НЕ PvP ДОТА!):\n"
        "   - ГЛАВНОЕ ПРАВИЛО ВЫЖИВАНИЯ (КОЛЬЯЧЧИ / HARLEQUIN / PUPPET KING): побеждает связка 3500–5500+ HP + БРОНЯ/УКЛОНЕНИЕ + ВАМПИРИЗМ + СКОРОСТЬ БЕГА (550 MS / Force Boots / Slippers / Unicycle для доджа колёс и луж босса!). Мёртвый герой наносит 0 урона.\n"
        "   - Милишникам/фронту (LC, Axe, Kunkka, Mars, Ursa, Troll, Largo, Marci, Spirit Breaker, Dark Seer) ОБЯЗАТЕЛЬНО строим жирный каркас (4+ слота на HP/броню/отхил) СТРОГО из официального пула героя: Ristul's Devotion (3800g — броня + 20% физ и 18% маг вампиризма всей команде!), Giant's Ring (+880 HP + свободный ход поверх толпы!), Treads of Ermacor (+935 HP ботинок из Vambrace!), Slippers of the Abyss / Sabatons of Mordiggian, Assault Cuirass, Satanic, Minotaur Horn (+790 HP), Paladin Sword, Havoc Hammer, Shiva's Guard, Crimson Guard. (Внимание: Heart of Tarrasque нет в пуле большинства героев — проверяй HERO OFFICIAL ANTIQUE/SHOP POOL!). НЕ советуй милишнику с < 2500 HP рашить бумагу без HP вроде Desolator / Watcher's Gaze / раннего Spell Prism / Daedalus!\n"
        "   - Дальним ДПС (Gyro, Sniper, Lina, Muerta, Hoodwink, Arc, WR, Mirana, Snapfire): ОБЯЗАТЕЛЬНО Hydra's Breath (2.5% макс. HP/с яд по боссам + 3x сплит-шот + HP!) + минимум 2 слота на выживание (Satanic, Skadi, Bloodstone, Slippers/Treads of Ermacor, Force Boots, Wind Waker).\n"
        "   - Магам/саппортам (CM, Invoker, Veno, Techies, KotL, Dazzle, Oracle, Shredder): Bloodstone (+625 HP + маг-вампиризм), Shiva's Guard, Force Boots (+115 MS + диспел!), Octarine Core + Spell Prism (КДР стакается!), Book of the Dead (+770 HP + 4 саммона-танка!), Trickster Cloak, Guardian Greaves.\n"
        "   - Black King Bar (BKB) и ЛЮБЫЕ БЛИНКИ (Blink Dagger, Swift Blink, Overwhelming Blink, Arcane Blink) — МУСОР в этом PvE-режиме! НИКОГДА не советуй покупать BKB или Blink и НЕ добавляй их в `target_build`. Также НИКОГДА не предлагай предметы из списка PLAYER BANNED ITEMS.\n"
        "5. ДОЛГОИГРАЮЩАЯ СТРАТЕГИЯ (Акт 1 → Акт 2 → Акт 3 финал Кольяччи):\n"
        "   - Держи последовательный план от скана к скану (учитывай PREVIOUS LONG-TERM PLAN), строй сборку вокруг 2–4 финальных Реликвий (Antiques) из официального пула героя и синергии с надетыми сувенирами.\n"
        "   - Следи за 6 слотами инвентаря: предупреждай, если мелкие филлеры (второй Bracer и т.п.) забивают слоты.\n"
        "   - Следи за жизнями (верхний левый угол / блок Жизни): при 1 жизни перед боссом/актом 2–3 покупка +1 жизни приоритетна; при 2–3 жизнях лучше вложить золото в силу героя.\n"
        "   - Всегда заполняй long_term_plan (2 коротких предложения: ядро сборки + план на ближайшие 2–3 комнаты), target_build (ровно 6 финальных слотов из официального пула героя + надетых постоянных предметов: 2–4 Реликвии + кор-предметы, БЕЗ BKB и БЕЗ блинков, с короткой ролью на 2–4 слова, напр. 'КДР на воинов', 'Сустейн и вампиризм') и target_souvenirs (2–3 целевых сувенира/примочки, включая уже надетые).\n"
        "6. СКОРОСТЬ И ЛАКОНИЧНОСТЬ (КРИТИЧНО!):\n"
        "   - В массиве `offers` возвращай МАКСИМУМ 5–6 реально актуальных вариантов! НИКОГДА не добавляй затемнённые неактивные рецепты и откровенный мусор.\n"
        "   - `headline`: до 85 символов, чёткий приказ. `summary`: 1–2 коротких предложения. `reason` у каждого offer: 1 короткое предложение."
    )

    user_text = context_text
    if user_note.strip():
        user_text += f"\n\nВОПРОС ИГРОКА К ЭТОМУ СКАНУ: {user_note.strip()}"
    user_text += "\n\nПроанализируй скриншот и верни компактный JSON."

    parsed = _chat_completion_json(
        client=client,
        settings=settings,
        response_format=SCAN_RESPONSE_SCHEMA,
        max_output_tokens=950,
        temperature=0.2,
        messages=[
            {"role": "system", "content": system_prompt},
            {
                "role": "user",
                "content": [
                    {"type": "text", "text": user_text},
                    {
                        "type": "image_url",
                        "image_url": {
                            "url": f"data:image/jpeg;base64,{capture.base64_jpeg}",
                            "detail": "high",
                        },
                    },
                ],
            },
        ],
    )

    return _enrich_scan_result(parsed, db, run_state, wishlist_plan, capture, scan_id, settings)


def _enrich_scan_result(
    parsed: dict[str, Any],
    db: GameDatabase,
    run_state: dict[str, Any],
    wishlist_plan: dict[str, Any],
    capture: CaptureResult,
    scan_id: str,
    settings: Settings,
) -> dict[str, Any]:
    watch_map: dict[str, list[str]] = wishlist_plan.get("watch_map", {})
    wishlist_set = set(run_state.get("wishlist_items") or [])
    wishlist_souv_set = set(run_state.get("wishlist_souvenirs") or [])

    detected_hero_id = db.match_hero_id(parsed.get("detected_hero") or "")
    active_hero_id = run_state.get("hero_id") or detected_hero_id or ""

    detected_ally_ids: list[str] = []
    for raw_ally in parsed.get("detected_allies") or []:
        aid = db.match_hero_id(raw_ally)
        if aid and aid != active_hero_id and aid not in detected_ally_ids:
            detected_ally_ids.append(aid)

    detected_inv_ids: list[str] = []
    for raw_name in parsed.get("detected_inventory") or []:
        iid = db.match_item_id(raw_name)
        if iid:
            detected_inv_ids.append(iid)

    detected_souv_ids: list[str] = []
    for raw_name in parsed.get("detected_souvenirs") or []:
        sid = db.match_souvenir_id(raw_name)
        if sid and sid not in detected_souv_ids:
            detected_souv_ids.append(sid)

    # Validate AI target 6-slot build strictly against hero's official pool (excluding banned/BKB/Blink unless wishlisted)
    hero_obj = db.heroes.get(active_hero_id, {})
    hero_antiques_pool = set(hero_obj.get("pool_antiques") or [])
    hero_all_pool = hero_antiques_pool | set(hero_obj.get("pool_items") or []) | set(detected_inv_ids) | set(run_state.get("inventory") or [])
    default_trash = {
        "item_black_king_bar",
        "item_blink",
        "item_swift_blink",
        "item_overwhelming_blink",
        "item_arcane_blink",
    }
    hard_banned = default_trash | set(run_state.get("banned_items") or [])

    target_build: list[dict[str, Any]] = []
    seen_tb: set[str] = set()
    recommended_antique_ids: list[str] = []
    for raw_slot in (parsed.get("target_build") or [])[:6]:
        raw_name = (raw_slot.get("name") or "").strip()
        role = (raw_slot.get("role") or "").strip()
        if not raw_name:
            continue
        iid = db.match_item_id(raw_name)
        if iid and iid in hard_banned:
            continue
        if iid and iid not in seen_tb and (not hero_all_pool or iid in hero_all_pool):
            seen_tb.add(iid)
            it = db.items[iid]
            target_build.append(
                {
                    "id": iid,
                    "name": it["name_en"],
                    "name_ru": it["name_ru"],
                    "role": role,
                    "is_antique": it["is_antique"],
                    "total_cost": it["total_cost"],
                    "cdn_image": it["cdn_image"],
                }
            )
            if it["is_antique"] and iid not in recommended_antique_ids:
                recommended_antique_ids.append(iid)
        elif not iid and raw_name.lower() not in seen_tb:
            seen_tb.add(raw_name.lower())
            target_build.append(
                {
                    "id": None,
                    "name": raw_name,
                    "name_ru": raw_name,
                    "role": role,
                    "is_antique": False,
                    "total_cost": 0,
                    "cdn_image": None,
                }
            )

    target_souvenirs = [s.strip() for s in (parsed.get("target_souvenirs") or []) if s and s.strip()][:4]

    enriched_offers: list[dict[str, Any]] = []
    for offer in (parsed.get("offers") or [])[:8]:
        kind = offer.get("kind", "other")
        raw_name = offer.get("name", "")
        matched_id: str | None = None
        cdn_image: str | None = None
        is_wishlist_direct = False
        builds_into_wishlist: list[str] = []
        db_cost: int | None = offer.get("price")

        if kind in ("antique", "item", "component", "other"):
            iid = db.match_item_id(raw_name)
            if iid:
                matched_id = iid
                it = db.items[iid]
                cdn_image = it.get("cdn_image")
                if db_cost is None:
                    db_cost = it.get("total_cost") or it.get("cost")
                is_wishlist_direct = iid in wishlist_set
                if iid in watch_map:
                    builds_into_wishlist = [db.item_name(t) for t in watch_map[iid] if t != iid]
        if matched_id is None and kind in ("souvenir", "augment", "other"):
            sid = db.match_souvenir_id(raw_name)
            if sid:
                matched_id = sid
                cdn_image = db.souvenirs[sid].get("cdn_image")
                is_wishlist_direct = sid in wishlist_souv_set
        if matched_id is None and kind == "hero":
            hid = db.match_hero_id(raw_name)
            if hid:
                matched_id = hid
                cdn_image = db.heroes[hid].get("cdn_image")

        merged_builds = list(builds_into_wishlist)
        for b in offer.get("builds_into") or []:
            if b and b not in merged_builds:
                merged_builds.append(b)

        verdict = offer.get("verdict", "CONSIDER")
        # Only boost wishlist match when the AI didn't explicitly flag SKIP_AND_SAVE / REROLL_FIRST due to curse/overprice
        if is_wishlist_direct and verdict == "SKIP" and parsed.get("action_mode") == "BUY_ITEMS":
            verdict = "BUY"

        enriched_offers.append(
            {
                **offer,
                "verdict": verdict,
                "matched_id": matched_id,
                "cdn_image": cdn_image,
                "price": db_cost,
                "is_wishlist_direct": is_wishlist_direct,
                "builds_into_wishlist": builds_into_wishlist,
                "builds_into": merged_builds,
            }
        )

    enriched_offers.sort(key=lambda o: (o.get("priority_rank", 99), 0 if o["is_wishlist_direct"] else 1))

    return {
        "scan_id": scan_id,
        "created_at": datetime.now(timezone.utc).isoformat(),
        "model": settings.openai_model,
        "capture_source": capture.source,
        "capture_size": [capture.width, capture.height],
        "image_url": f"/scans/{scan_id}.jpg" if capture.saved_path else None,
        "screen_type": parsed.get("screen_type", "other"),
        "action_mode": parsed.get("action_mode", "BUY_ITEMS"),
        "confidence": parsed.get("confidence", 0.0),
        "stage_info": parsed.get("stage_info"),
        "detected_hero": parsed.get("detected_hero"),
        "detected_hero_id": detected_hero_id,
        "detected_allies": parsed.get("detected_allies") or [],
        "detected_ally_ids": detected_ally_ids,
        "detected_gold": parsed.get("detected_gold"),
        "detected_lives": parsed.get("detected_lives"),
        "detected_inventory": parsed.get("detected_inventory") or [],
        "detected_inventory_ids": detected_inv_ids,
        "detected_souvenirs": parsed.get("detected_souvenirs") or [],
        "detected_souvenir_ids": detected_souv_ids,
        "headline": parsed.get("headline", ""),
        "top_pick": parsed.get("top_pick"),
        "summary": parsed.get("summary", ""),
        "should_reroll": bool(parsed.get("should_reroll", False)),
        "reroll_reason": parsed.get("reroll_reason", ""),
        "long_term_plan": parsed.get("long_term_plan", ""),
        "target_build": target_build,
        "target_souvenirs": target_souvenirs,
        "recommended_antiques": [x["name_ru"] for x in target_build if x["is_antique"]],
        "recommended_antique_ids": recommended_antique_ids,
        "offers": enriched_offers,
        "next_steps": (parsed.get("next_steps") or [])[:4],
    }


def suggest_ai_strategy(
    db: GameDatabase,
    hero_id: str,
    allies: list[str],
    difficulty: int,
    goal_note: str,
    settings: Settings,
) -> dict[str, Any]:
    """Generate a tailored PvE strategy strictly constrained to the hero's official pools."""
    hero = db.heroes.get(hero_id)
    if not hero:
        raise ValueError(f"Unknown hero: {hero_id}")

    client = _make_client(settings)
    lang = settings.language or "ru"

    antiques_desc = "\n".join(
        f"  - {aid}: {db.items[aid]['name_en']} ({db.items[aid]['total_cost']}g) — {(db.items[aid]['description_ru'] or db.items[aid]['description_en'] or ', '.join(db.items[aid]['stats'][:4]))[:140]}"
        for aid in hero.get("pool_antiques", [])
        if aid in db.items
    )
    items_desc = ", ".join(
        f"{iid} ({db.items[iid]['name_en']})" for iid in hero.get("pool_items", []) if iid in db.items
    )
    all_souvs = list(hero.get("pool_souvenirs", [])) + [
        s for s in hero.get("pool_flex_souvenirs", []) if s not in hero.get("pool_souvenirs", [])
    ]
    souvs_desc = "\n".join(
        f"  - {sid}: {db.souvenirs[sid]['name_en']} — {(db.souvenirs[sid]['description_ru'] or db.souvenirs[sid]['description_en'])[:130]}"
        for sid in all_souvs
        if sid in db.souvenirs
    )
    ally_str = ", ".join(db.heroes[a]["name_en"] for a in allies if a in db.heroes) or "Not specified"

    prompt = (
        f"Design the strongest long-term 3-Act Dota 2 Midway of Madness PvE build strategy for {hero['name_en']} ({hero_id}).\n"
        f"Allies: {ally_str}. Difficulty: {difficulty}/5.\n"
        f"Player preference/goal: {goal_note or 'Best all-round carry/boss-killer build for clearing all 3 acts + Cogliacci'}.\n\n"
        f"ALLOWED ANTIQUES (pick 3-4 best IDs that fit 6 slots without clashing):\n{antiques_desc}\n\n"
        f"ALLOWED NORMAL ITEMS (pick 2-3 core IDs):\n{items_desc}\n\n"
        f"ALLOWED SOUVENIRS (pick 3-5 synergistic IDs — remember fewer strong souvenirs make Random Souvenir Augment more targeted!):\n{souvs_desc}\n\n"
        "IMPORTANT: This is PvE, NOT PvP! Do NOT recommend Black King Bar or ANY Blink items (Blink Dagger, Swift Blink, Overwhelming Blink, Arcane Blink are bad slot value in Midway of Madness — prefer Antiques, sustain/lifesteal, Force Boots/Slippers/Wind Waker, CDR, and raw scaling). Return ONLY valid IDs from the lists above in wishlist_item_ids and wishlist_souvenir_ids. "
        + ("Write name, summary, priorities in Russian (include Act 1 -> Act 2 -> Act 3 progression and augment/socket advice)." if lang == "ru" else "Write in English.")
    )

    data = _chat_completion_json(
        client=client,
        settings=settings,
        response_format=AI_STRATEGY_SCHEMA,
        max_output_tokens=1000,
        temperature=0.4,
        messages=[
            {"role": "system", "content": "You are a Dota 2 Dark Carnival (Midway of Madness) PvE build strategist."},
            {"role": "user", "content": prompt},
        ],
    )

    valid_items = set(hero.get("pool_antiques", [])) | set(hero.get("pool_items", []))
    valid_souvs = set(all_souvs)
    clean_items = [iid for iid in data.get("wishlist_item_ids", []) if iid in valid_items][:6]
    clean_souvs = [sid for sid in data.get("wishlist_souvenir_ids", []) if sid in valid_souvs][:6]

    return {
        "id": f"{hero_id}:ai_custom",
        "archetype": "ai_custom",
        "name_ru": data.get("name", "ИИ-стратегия"),
        "name_en": data.get("name", "AI Strategy"),
        "summary_ru": data.get("summary", ""),
        "priorities": data.get("priorities", []),
        "recommended_wishlist": clean_items,
        "recommended_souvenirs": clean_souvs,
    }
