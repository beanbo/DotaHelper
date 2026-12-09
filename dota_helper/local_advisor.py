"""Deterministic Grandmaster PvE advisor for Dark Carnival (runs in <2ms on LocalDetection)."""

from __future__ import annotations

from collections import deque
from datetime import datetime, timezone
from typing import Any

from .capture import CaptureResult
from .draft_skills import (
    DPS_PRIORITY_ITEMS,
    HERO_PROFILES,
    TANK_PRIORITY_ITEMS,
    advise_next_skill,
    analyze_draft,
)
from .local_vision import DetectedShopComponent, LocalDetection
from .recipes import GameDatabase
from .strategies import (
    CURATED_PVE_CORES,
    HERO_S_TIER_SOUVENIRS,
    SOUVENIR_BUILD_SYNERGIES,
    UNIVERSAL_META_SOUVENIRS,
    get_strategies_for_hero,
)

DEFAULT_TRASH_ITEMS = {
    "item_black_king_bar",
    "item_blink",
    "item_swift_blink",
    "item_overwhelming_blink",
    "item_arcane_blink",
}

# Proven high-HP / armor / evasion / lifesteal PvE survival anchors (100% live-craftable in Dark Carnival pools!)
SURVIVAL_CORE_ITEMS = {
    "item_dc_giants_ring",
    "item_ristuls_devotion",
    "item_satanic",
    "item_assault",
    "item_dc_minotaur_horn",
    "item_dc_paladin_sword",
    "item_dc_havoc_hammer",
    "item_slippers_of_the_abyss",
    "item_treads_of_ermacor",
    "item_berserkers_sabatons",
    "item_dc_force_boots",
    "item_dc_boots_of_bearing",
    "item_dc_trickster_cloak",
    "item_dc_trident",
    "item_necronomicon_4",
    "item_shivas_guard",
    "item_crimson_guard",
    "item_skadi",
    "item_bloodstone",
    "item_consecrated_wraps",
    "item_crellas_crozier",
    "item_sange_and_yasha",
    "item_kaya_and_sange",
    "item_guardian_greaves",
    "item_pipe",
    "item_wind_waker",
    "item_dc_vambrace",
    "item_vanguard",
    "item_vladmir",
    "item_sange",
}

EARLY_SURVIVAL_COMPONENTS = {
    "item_vladmir",
    "item_vanguard",
    "item_dc_vambrace",
    "item_sange",
    "item_reaver",
    "item_ogre_axe",
    "item_vitality_booster",
    "item_ring_of_health",
    "item_platemail",
    "item_splintmail",
    "item_buckler",
    "item_chainmail",
    "item_lifesteal",
    "item_voodoo_mask",
    "item_belt_of_strength",
    "item_phase_boots",
    "item_talisman_of_evasion",
    "item_point_booster",
    "item_ultimate_orb",
    "item_soul_booster",
    "item_bracer",
}

# Zero-HP pure-damage / caster traps that melt melee heroes if rushed before building HP + armor + lifesteal
GLASS_CANNON_EARLY_TRAPS = {
    "item_desolator",
    "item_watchers_gaze",
    "item_dc_stygian_desolator",
    "item_mithril_hammer",
    "item_blight_stone",
    "item_greater_crit",
    "item_lesser_crit",
    "item_demon_edge",
    "item_relic",
    "item_dc_spell_prism",
    "item_dc_quickening_charm",
    "item_monkey_king_bar",
    "item_javelin",
}

BOOT_ITEMS = {
    "item_slippers_of_the_abyss",
    "item_treads_of_ermacor",
    "item_berserkers_sabatons",
    "item_dc_force_boots",
    "item_dc_boots_of_bearing",
    "item_guardian_greaves",
    "item_phase_boots",
    "item_power_treads",
    "item_arcane_boots",
    "item_dc_tranquil_boots",
    "item_travel_boots",
    "item_boots",
}

TEMP_FILLER_ITEMS = {
    "item_bracer",
    "item_wraith_band",
    "item_null_talisman",
    "item_magic_wand",
    "item_bottle",
    "item_precious_egg",
    "item_boots",
    "item_wind_lace",
    "item_soul_ring",
    "item_falcon_blade",
}

# Short role labels for popular Antiques & PvE core items
ITEM_ROLES: dict[str, str] = {
    "item_dc_spell_prism": "КДР на скиллы",
    "item_dc_timeless_relic": "Урон скиллов",
    "item_dc_trident": "Все статы и скейл",
    "item_dc_paladin_sword": "Вампиризм и сила",
    "item_slippers_of_the_abyss": "Вампиризм, уклон и 550 MS",
    "item_treads_of_ermacor": "+935 HP ботинок (Сила)",
    "item_berserkers_sabatons": "Сила, броня и фаз-бег",
    "item_dc_boots_of_bearing": "Аура скорости и хил",
    "item_dc_giants_ring": "+880 HP и свободный ход",
    "item_dc_minotaur_horn": "+790 HP и рывок-сейв",
    "item_dc_havoc_hammer": "+770 HP и +60 АоЕ",
    "item_dc_ballista": "+400 дальности и True Strike",
    "item_hydras_breath": "Яд 2.5% HP/с и сплит-шот",
    "item_crimson_guard": "Блок урона от макс. HP",
    "item_consecrated_wraps": "Маг-резист и отхил",
    "item_crellas_crozier": "+450 HP и физ-иммун",
    "item_dc_penta_edged_sword": "Физ-урон и радиус",
    "item_watchers_gaze": "Срез брони и ДПС",
    "item_dc_force_boots": "+115 MS, додж и диспел",
    "item_dc_trickster_cloak": "Броня, маг-резист и щит",
    "item_dc_telescope": "Дальность и аура",
    "item_necronomicon_4": "+770 HP и 4 саммона",
    "item_wand_of_the_brine": "Сейв-пузырь и мана",
    "item_dc_elven_tunic": "Скорость атаки и уклон",
    "item_dc_princes_knife": "Контроль и ДПС",
    "item_dc_khanda": "Бёрст по целям",
    "item_ristuls_devotion": "Броня + физ/маг вампиризм",
    "item_assault": "+15 брони и скорость",
    "item_satanic": "+550 HP и фулл отхил",
    "item_heart": "Запас HP и реген",
    "item_shivas_guard": "+17 брони и +60 АоЕ",
    "item_octarine_core": "КДР (стак с Prism)",
    "item_mjollnir": "Молнии по волнам",
    "item_greater_crit": "Криты по боссам",
    "item_butterfly": "Уклонение и ДПС",
    "item_ultimate_scepter": "Усиление скиллов",
    "item_wind_waker": "Сейв и додж босса",
    "item_bloodstone": "Вампиризм скиллами",
    "item_hurricane_pike": "Дальность и кайт",
    "item_skadi": "Статы и слоу босса",
    "item_guardian_greaves": "Отхил команды",
}


def _infer_role(db: GameDatabase, item_id: str) -> str:
    if item_id in ITEM_ROLES:
        return ITEM_ROLES[item_id]
    it = db.items.get(item_id, {})
    if it.get("is_antique"):
        return "Реликвия"
    return "Кор-слот"


def build_upgrade_chain(
    db: GameDatabase,
    start_id: str,
    preferred_targets: list[str],
    max_depth: int = 4,
) -> list[dict[str, Any]]:
    """Find shortest visual crafting chain from start_id -> intermediate -> target slot (e.g. Blades -> Phase Boots -> Crusader's Sabatons)."""
    if not start_id or start_id not in db.items:
        return []
    pref_set = set(preferred_targets)
    if start_id in pref_set:
        it = db.items[start_id]
        return [
            {
                "id": start_id,
                "name_ru": it["name_ru"],
                "cdn_image": it.get("cdn_image"),
                "is_antique": it["is_antique"],
            }
        ]

    # BFS upward via builds_into toward any preferred_target
    q: deque[list[str]] = deque([[start_id]])
    visited = {start_id}
    best_path: list[str] | None = None
    while q:
        path = q.popleft()
        cur = path[-1]
        if len(path) > max_depth:
            continue
        parents = db.items.get(cur, {}).get("builds_into") or []
        # Check preferred targets first, sorted by priority order in preferred_targets
        direct_hits = [p for p in parents if p in pref_set]
        if direct_hits:
            direct_hits.sort(key=lambda p: preferred_targets.index(p))
            best_path = path + [direct_hits[0]]
            break
        for p in parents:
            if p not in visited and p in db.items:
                visited.add(p)
                q.append(path + [p])

    if not best_path or len(best_path) < 2:
        return []
    return [
        {
            "id": iid,
            "name_ru": db.items[iid]["name_ru"],
            "cdn_image": db.items[iid].get("cdn_image"),
            "is_antique": db.items[iid]["is_antique"],
        }
        for iid in best_path
    ]


def build_local_target_6slots(
    db: GameDatabase,
    hero_id: str | None,
    inventory: list[str],
    run_state: dict[str, Any],
    shop_columns: list[Any] | None = None,
    build_focus: str = "balanced",
    owned_souvs: list[str] | None = None,
) -> list[dict[str, Any]]:
    """Build or maintain a high-HP, survivable 6-slot PvE endgame build (zero BKB/Blink, souvenir-aware, respects bans & wishlist)."""
    # Hard-ban BKB and ALL Blinks unconditionally — stale wishlists can NEVER re-enable them!
    banned = DEFAULT_TRASH_ITEMS | set(run_state.get("banned_items") or [])
    wishlist = [iid for iid in (run_state.get("wishlist_items") or []) if iid not in banned]
    wishlist_set = set(wishlist)

    chosen_ids: list[str] = []
    has_boot = False

    def try_add(iid: str) -> None:
        nonlocal has_boot
        if len(chosen_ids) >= 6 or not iid or iid in chosen_ids or iid in banned or iid not in db.items:
            return
        if iid in BOOT_ITEMS:
            if has_boot and iid not in wishlist_set and iid not in inventory:
                return
            has_boot = True
        chosen_ids.append(iid)

    # 1. Player's explicit Wishlist ALWAYS comes first (already filtered of BKB/Blinks)
    for iid in wishlist:
        try_add(iid)

    # 2. Already-owned final Antiques or high-tier permanent items (>= 3000g, or Vambrace early bridge)
    for iid in inventory:
        it = db.items.get(iid)
        if it and (it["is_antique"] or it["total_cost"] >= 3000) and iid not in TEMP_FILLER_ITEMS:
            try_add(iid)

    # 3. Hero's official Antiques & major endgame items (>= 3800g) that the player already has progress toward!
    hero = db.heroes.get(hero_id) if hero_id else None
    hero_pool = set(hero.get("pool_antiques", []) + hero.get("pool_items", [])) if hero else set()
    my_tank_rating = HERO_PROFILES.get(hero_id or "", (1, 1, 1, 0, ""))[0]

    # First: if a currently open shop column offers a high-HP Antique or major pool item with owned components, surface it!
    if shop_columns:
        shop_conv: list[tuple[int, str]] = []
        for col in shop_columns:
            tid = getattr(col, "target_id", "")
            it = db.items.get(tid)
            if not it or tid in banned or tid in chosen_ids:
                continue
            if hero_pool and tid not in hero_pool and not it["is_antique"]:
                continue
            if not it["is_antique"] and it["total_cost"] < 3800:
                continue
            owned_cnt = sum(1 for c in col.components if c.owned_dimmed)
            if owned_cnt >= 1:
                surv_bonus = 35 if tid in SURVIVAL_CORE_ITEMS else 0
                score = owned_cnt * 45 + (30 if it["is_antique"] else 15) + surv_bonus
                shop_conv.append((score, tid))
        shop_conv.sort(key=lambda x: -x[0])
        for _, tid in shop_conv[:2]:
            try_add(tid)

    if hero and inventory:
        scored_conv: list[tuple[int, str]] = []
        cands = list(hero.get("pool_antiques", [])) + [
            iid for iid in hero.get("pool_items", []) if db.items.get(iid, {}).get("total_cost", 0) >= 3800
        ]
        for aid in cands:
            if aid in banned or aid in chosen_ids:
                continue
            plan = db.compute_wishlist_plan([aid], inventory, hero_id)
            if plan["targets"]:
                pct = plan["targets"][0]["progress_pct"]
                is_ant = db.items.get(aid, {}).get("is_antique", False)
                surv_b = 22 if aid in SURVIVAL_CORE_ITEMS else 0
                if (is_ant and pct >= 20) or (not is_ant and pct >= 28):
                    scored_conv.append((pct + (15 if is_ant else 0) + surv_b, aid))
        scored_conv.sort(key=lambda x: -x[0])
        for _, aid in scored_conv[:3]:
            try_add(aid)

    # 4. Proven High-HP Curated PvE Core (all 29 heroes) + Dynamic Souvenir-to-Item Synergy Pivot!
    #    For frontline/melee heroes, ALWAYS lock the first 4-5 survival slots BEFORE slotting a souvenir synergy relic!
    syn_items: list[str] = []
    for sid in (owned_souvs or []):
        for syn_iid in SOUVENIR_BUILD_SYNERGIES.get(sid, []):
            if syn_iid not in syn_items and syn_iid not in banned and (not hero_pool or syn_iid in hero_pool):
                syn_items.append(syn_iid)

    if hero_id and hero_id in CURATED_PVE_CORES:
        core_list = [iid for iid in CURATED_PVE_CORES[hero_id] if not hero_pool or iid in hero_pool]
        if syn_items:
            # For melee frontline keep >= 4 core survival anchors; for ranged/caster allow up to 3-4 synergy pivots (e.g. Magic Gyro!)
            max_pivots = 2 if (my_tank_rating >= 2 or build_focus == "tank") else min(len(syn_items), 4)
            keep_anchors = max(2, 6 - max_pivots)
            if my_tank_rating >= 2 or build_focus == "tank":
                keep_anchors = max(4, 6 - min(len(syn_items), 2))
            for iid in core_list[:keep_anchors]:
                try_add(iid)
            for iid in syn_items[:max_pivots]:
                try_add(iid)
            for iid in core_list[keep_anchors:]:
                try_add(iid)
        else:
            for iid in core_list:
                try_add(iid)
    elif syn_items:
        for iid in syn_items:
            try_add(iid)

    # 5. Keep coherent slots from previous target_build (strictly valid for hero, not banned, and survivable)
    for prev_slot in run_state.get("target_build") or []:
        pid = prev_slot.get("id")
        if pid and (not hero_pool or pid in hero_pool):
            try_add(pid)

    # 6. Guarantee survival floor: melee/frontline >= 4 survival slots, ranged >= 2 survival slots
    if hero:
        min_surv = 4 if (my_tank_rating >= 2 or build_focus == "tank") else 2
        cur_surv = sum(1 for x in chosen_ids if x in SURVIVAL_CORE_ITEMS)
        if cur_surv < min_surv:
            surv_pool = [
                iid
                for iid in (
                    ["item_ristuls_devotion", "item_dc_giants_ring", "item_satanic", "item_assault",
                     "item_slippers_of_the_abyss", "item_treads_of_ermacor", "item_berserkers_sabatons",
                     "item_dc_minotaur_horn", "item_dc_paladin_sword", "item_shivas_guard",
                     "item_skadi", "item_bloodstone", "item_necronomicon_4",
                     "item_dc_trickster_cloak", "item_crimson_guard", "item_dc_havoc_hammer"]
                )
                if iid in hero_pool
            ]
            for iid in surv_pool:
                if sum(1 for x in chosen_ids if x in SURVIVAL_CORE_ITEMS) >= min_surv:
                    break
                try_add(iid)

        strats = get_strategies_for_hero(db, hero["id"])
        active_strat = next((s for s in strats if s["id"] == run_state.get("strategy_id")), None) or (
            strats[0] if strats else None
        )
        focus_set = TANK_PRIORITY_ITEMS if build_focus == "tank" else (DPS_PRIORITY_ITEMS if build_focus == "dps" else set())
        if focus_set:
            pool_focus = [
                iid
                for iid in (hero.get("pool_antiques", []) + hero.get("pool_items", []))
                if iid in focus_set
            ]
            for iid in pool_focus[:3]:
                try_add(iid)
        if active_strat:
            for iid in active_strat.get("recommended_antiques", []) + active_strat.get("recommended_items", []):
                try_add(iid)
        for iid in hero.get("pool_antiques", []) + hero.get("pool_items", []):
            if len(chosen_ids) >= 6:
                break
            try_add(iid)

    result = []
    for iid in chosen_ids[:6]:
        it = db.items[iid]
        result.append(
            {
                "id": iid,
                "name": it["name_en"],
                "name_ru": it["name_ru"],
                "role": _infer_role(db, iid),
                "is_antique": it["is_antique"],
                "total_cost": it["total_cost"],
                "cdn_image": it.get("cdn_image"),
            }
        )
    return result


def _format_owned_souvenir_augments(db: GameDatabase, owned_souvs: list[str]) -> tuple[int, list[str]]:
    lines: list[str] = []
    total = 0
    for sid in owned_souvs:
        s = db.souvenirs.get(sid)
        if not s:
            continue
        for a in s.get("augments") or []:
            total += 1
            ch_strs = []
            for ch in a.get("changes") or []:
                vals = str(ch.get("values", "")).split()
                if len(vals) >= 4:
                    ch_strs.append(f"{ch.get('stat')} +{vals[2]}/+{vals[3]}")
            lines.append(f"{s['name_en']}: {', '.join(ch_strs) or a.get('label', '')}")
    return total, lines


def build_local_advice(
    det: LocalDetection,
    capture: CaptureResult | None,
    db: GameDatabase,
    run_state: dict[str, Any],
    scan_id: str,
) -> dict[str, Any]:
    """Produce a complete, deterministic advice payload from LocalDetection in <2ms."""
    hero_id = det.hero_id or run_state.get("hero_id") or ""
    inventory = det.inventory_ids if det.inventory_ids else list(run_state.get("inventory") or [])
    owned_souvs = list(run_state.get("owned_souvenirs") or [])
    for sid in det.owned_souvenir_ids:
        if sid not in owned_souvs:
            owned_souvs.append(sid)

    # Merge detected allies with any manually selected allies
    merged_allies: list[str] = []
    for a in (det.ally_ids or []) + list(run_state.get("allies") or []):
        if a and a != hero_id and a in db.heroes and a not in merged_allies:
            merged_allies.append(a)
    merged_allies = merged_allies[:3]

    draft_analysis = analyze_draft(db, hero_id or None, merged_allies)
    build_focus = draft_analysis["build_focus"]

    gold = det.gold if det.gold is not None else run_state.get("gold")
    lives = det.lives if det.lives is not None else run_state.get("lives")

    banned = DEFAULT_TRASH_ITEMS | set(run_state.get("banned_items") or [])
    wishlist_items = [iid for iid in (run_state.get("wishlist_items") or []) if iid not in banned]
    wishlist_set = set(wishlist_items)
    wishlist_souvs = set(run_state.get("wishlist_souvenirs") or [])

    # Compute coherent 6-slot target build (biased by draft Tank/DPS focus + owned souvenirs!) + exact recipe watchlist
    target_build = build_local_target_6slots(
        db,
        hero_id,
        inventory,
        run_state,
        shop_columns=det.shop_columns,
        build_focus=build_focus,
        owned_souvs=owned_souvs,
    )
    target_ids = [s["id"] for s in target_build if s.get("id")]
    tb_plan = db.compute_wishlist_plan(target_ids, inventory, hero_id or None)
    tb_watch: dict[str, list[str]] = tb_plan.get("watch_map", {})

    wish_plan = db.compute_wishlist_plan(wishlist_items, inventory, hero_id or None)
    wish_watch: dict[str, list[str]] = wish_plan.get("watch_map", {})

    skill_advice = advise_next_skill(
        db,
        hero_id or None,
        det.skill_levels,
        build_focus=build_focus,
        skill_point_ready=det.skill_point_ready,
    )

    hero = db.heroes.get(hero_id) if hero_id else None
    hero_name = hero["name_ru"] if hero else "Герой"
    ant_names = [s["name_ru"] for s in target_build if s["is_antique"]][:3]
    long_term_plan = (
        f"{draft_analysis['focus_badge']}: {', '.join(ant_names or [s['name_ru'] for s in target_build[:3]])}. "
        + (
            f"Надет {db.souvenir_name(owned_souvs[0])} — не разбавляй пул, лови примочки именно на него!"
            if len(owned_souvs) == 1
            else draft_analysis["focus_reason"]
        )
    )

    target_souvenirs: list[str] = [db.souvenir_name(s) for s in owned_souvs[:2]]
    if len(owned_souvs) == 1:
        tot_a, aug_lines = _format_owned_souvenir_augments(db, owned_souvs)
        if tot_a > 0:
            target_souvenirs.append(f"Примочка: {aug_lines[0]}")
    if hero:
        priority_souvs = list(HERO_S_TIER_SOUVENIRS.get(hero_id, [])) + list(hero.get("pool_souvenirs", []))
        for sid in priority_souvs:
            if sid not in db.souvenirs:
                continue
            nm = db.souvenir_name(sid)
            if nm not in target_souvenirs and len(target_souvenirs) < 3:
                target_souvenirs.append(nm)

    # Dispatch by detected screen type
    if det.screen_type == "shop":
        res_core = _advise_shop(
            det, db, hero, inventory, owned_souvs, gold, lives,
            wishlist_set, wishlist_souvs, wish_watch, target_ids, tb_watch, banned,
        )
    elif det.screen_type == "souvenir_choice":
        res_core = _advise_souvenirs(det, db, hero, owned_souvs, wishlist_souvs)
    elif det.screen_type == "augment_choice":
        res_core = _advise_socket(db, inventory, target_ids, tb_watch)
    elif det.screen_type == "event_choice":
        res_core = _advise_event_npc(det, db, hero, inventory, gold, lives)
    else:
        inv_str = ", ".join(db.item_name(i) for i in inventory) if inventory else "пока пуст"
        res_core = {
            "action_mode": "SKIP_AND_SAVE",
            "headline": f"Инвентарь и золото обновлены ({gold}g)" if gold is not None else "Игровой экран обновлён",
            "top_pick": None,
            "summary": f"Текущий инвентарь ({len(inventory)}/6): {inv_str}. Открой лавку или выбор сувениров для рекомендаций по покупкам.",
            "should_reroll": False,
            "reroll_reason": "",
            "offers": [],
            "next_steps": ["Открой лавку между комнатами и нажми F8 для мгновенного совета."],
        }

    return {
        "scan_id": scan_id,
        "created_at": datetime.now(timezone.utc).isoformat(),
        "model": f"local-cv ({det.elapsed_ms:.0f}ms)",
        "engine": "local",
        "elapsed_ms": round(det.elapsed_ms, 1),
        "needs_ai_fallback": det.needs_ai_fallback,
        "capture_source": capture.source if capture else "dota2_live",
        "capture_size": [capture.width, capture.height] if capture else [1280, 788],
        "image_url": f"/scans/{scan_id}.jpg" if (capture and capture.saved_path) else None,
        "screen_type": det.screen_type,
        "action_mode": res_core["action_mode"],
        "confidence": 0.95 if not det.needs_ai_fallback else 0.65,
        "stage_info": "Live" if capture is None else "Локальный скан",
        "detected_hero": hero_name if hero else None,
        "detected_hero_id": hero_id or None,
        "detected_allies": [db.heroes[a]["name_ru"] for a in merged_allies if a in db.heroes],
        "detected_ally_ids": merged_allies,
        "detected_gold": gold,
        "detected_lives": lives,
        "detected_inventory": [db.item_name(i) for i in inventory],
        "detected_inventory_ids": inventory,
        "detected_souvenirs": [db.souvenir_name(s) for s in owned_souvs],
        "detected_souvenir_ids": owned_souvs,
        "detected_skill_levels": det.skill_levels,
        "skill_point_ready": det.skill_point_ready,
        "draft_analysis": draft_analysis,
        "skill_advice": skill_advice,
        "headline": res_core["headline"],
        "top_pick": res_core["top_pick"],
        "summary": res_core["summary"],
        "should_reroll": res_core["should_reroll"],
        "reroll_reason": res_core["reroll_reason"],
        "long_term_plan": long_term_plan,
        "target_build": target_build,
        "target_souvenirs": target_souvenirs,
        "recommended_antiques": [x["name_ru"] for x in target_build if x["is_antique"]],
        "recommended_antique_ids": [x["id"] for x in target_build if x["is_antique"] and x.get("id")],
        "offers": res_core["offers"],
        "next_steps": res_core["next_steps"],
    }


def _advise_shop(
    det: LocalDetection,
    db: GameDatabase,
    hero: dict[str, Any] | None,
    inventory: list[str],
    owned_souvs: list[str],
    gold: int | None,
    lives: int | None,
    wishlist_set: set[str],
    wishlist_souvs: set[str],
    wish_watch: dict[str, list[str]],
    target_ids: list[str],
    tb_watch: dict[str, list[str]],
    banned: set[str],
) -> dict[str, Any]:
    target_set = set(target_ids)
    inv_full = len(inventory) >= 6
    owned_surv_cnt = sum(1 for x in inventory if x in SURVIVAL_CORE_ITEMS)
    hero_id_cur = hero["id"] if hero else ""
    hero_pool_set = set((hero.get("pool_antiques") or []) + (hero.get("pool_items") or [])) if hero else set()
    is_melee_front = HERO_PROFILES.get(hero_id_cur, (1, 1, 1, 0, ""))[0] >= 2
    scored: list[tuple[int, dict[str, Any]]] = []
    seen_ids: set[str] = set()

    def score_item(
        iid: str,
        kind: str,
        is_lto: bool = False,
        comp_meta: DetectedShopComponent | None = None,
        parent_col_target: str | None = None,
        parent_owned_cnt: int = 0,
        parent_missing_cnt: int = 99,
    ) -> None:
        if not iid or iid not in db.items or iid in seen_ids:
            return
        if comp_meta and comp_meta.owned_dimmed:
            return
        seen_ids.add(iid)
        it = db.items[iid]
        est_price = int(it["total_cost"] * 0.78) if (is_lto or (comp_meta and comp_meta.has_discount)) else it["total_cost"]
        if comp_meta and comp_meta.price_markup:
            est_price = int(est_price * 1.35)

        if iid in banned:
            scored.append((
                -100,
                {
                    "name": it["name_ru"],
                    "kind": kind,
                    "verdict": "SKIP",
                    "priority_rank": 99,
                    "price": est_price,
                    "reason": "В бан-листе PvE-меты (BKB / блинк / скрыт тобой).",
                    "builds_into": [],
                    "matched_id": iid,
                    "cdn_image": it.get("cdn_image"),
                    "is_wishlist_direct": False,
                    "builds_into_wishlist": [],
                },
            ))
            return

        pts = 0
        reasons: list[str] = []
        builds_wish = [db.item_name(t) for t in wish_watch.get(iid, []) if t != iid]
        builds_tb = [db.item_name(t) for t in tb_watch.get(iid, []) if t != iid]
        if parent_col_target and parent_col_target in target_set and parent_col_target != iid:
            p_name = db.item_name(parent_col_target)
            if p_name not in builds_tb:
                builds_tb.insert(0, p_name)
        builds_display = list(dict.fromkeys(builds_wish + builds_tb))

        in_wish = iid in wishlist_set
        in_tb = iid in target_set

        if in_wish:
            pts += 110
            reasons.append("Прямо из твоего Wishlist")
        elif in_tb:
            pts += 90
            reasons.append("Ключевой слот итоговой 6-слотовой сборки")

        if builds_wish:
            pts += 85
            if parent_owned_cnt == 0 and est_price <= 2400:
                pts += 10
                reasons.append(f"Нужный компонент для {', '.join(builds_wish[:2])} + сидит лавку под этот рецепт!")
            else:
                reasons.append(f"Нужный компонент для {', '.join(builds_wish[:2])}")
        elif builds_tb:
            pts += 68
            if parent_col_target and parent_col_target in target_set and parent_owned_cnt >= 1 and parent_missing_cnt <= 2:
                pts += 22
                reasons.append(f"Сразу дособирает {db.item_name(parent_col_target)} (часть компонентов уже есть!)")
            elif parent_owned_cnt == 0 and est_price <= 2400:
                pts += 10
                reasons.append(f"Идёт в {', '.join(builds_tb[:2])} + подкручивает (сидит) будущие лавки на этот рецепт!")
            else:
                reasons.append(f"Идёт в целевую сборку ({', '.join(builds_tb[:2])})")

        # Survival-first PvE rule: before securing >=2 HP/armor/lifesteal items, boost HP/sustain pieces & penalize paper traps!
        if owned_surv_cnt < 2:
            if (iid in EARLY_SURVIVAL_COMPONENTS or iid in SURVIVAL_CORE_ITEMS) and (pts >= 40 or (is_melee_front and parent_col_target in SURVIVAL_CORE_ITEMS)):
                pts += 20
                if not reasons:
                    reasons.append("Даёт ранние HP/броню/вампиризм для выживания")
            elif is_melee_front and (iid in GLASS_CANNON_EARLY_TRAPS or parent_col_target in GLASS_CANNON_EARLY_TRAPS):
                pts -= 28
                reasons.insert(0, "Без HP/брони — сначала добери выживаемость (Ristul's / Giant's Ring / Assault)")

        # Discount-first PvE economy rule: 22% discounts save huge gold and disappear after this shop!
        has_any_discount = is_lto or bool(comp_meta and comp_meta.has_discount)
        is_cursed = bool(comp_meta and comp_meta.has_curse)
        # Check if this item or its column target is useful in the hero's live pool (e.g., Sange -> Paladin/Minotaur, Pipe, Crimson, etc.)
        hero_useful = (
            (iid in hero_pool_set)
            or (iid in SURVIVAL_CORE_ITEMS)
            or (iid in EARLY_SURVIVAL_COMPONENTS)
            or (parent_col_target in hero_pool_set)
            or (parent_col_target in SURVIVAL_CORE_ITEMS)
            or any(p in hero_pool_set for p in (it.get("builds_into") or []))
        )

        # Limited-time offer (always 22% OFF, CANNOT be pinned — disappears on reroll/exit!)
        if is_lto:
            if iid == "item_aghanims_shard":
                pts += 100
                reasons.insert(0, "🏷️ Скидка 22% — Aghanim's Shard (нельзя закрепить, бери сейчас!)")
            elif pts >= 40:
                pts += 40
                reasons.insert(0, "🏷️ СКИДКА 22% (ограниченное предложение) — бери прямо сейчас, пока дёшево!")
            elif hero_useful and not is_cursed and (not is_melee_front or iid in SURVIVAL_CORE_ITEMS or owned_surv_cnt >= 2):
                pts += 62
                reasons.insert(0, "🏷️ Скидка 22% (ограниченное предложение) — сильный слот под героя, сэкономит кучу золота!")
            else:
                pts += 12
                reasons.append("Ограниченное предложение со скидкой 22%, но не подходит герою")

        if comp_meta:
            if comp_meta.has_discount and not is_cursed:
                if pts >= 40:
                    pts += 35
                    reasons.insert(0, "🏷️ СКИДКА 22% — забирай сейчас, пока дёшево!")
                elif hero_useful and (not is_melee_front or iid in EARLY_SURVIVAL_COMPONENTS or iid in SURVIVAL_CORE_ITEMS or parent_col_target in SURVIVAL_CORE_ITEMS or owned_surv_cnt >= 2):
                    if parent_owned_cnt >= 1 and parent_col_target:
                        pts += 66
                        reasons.insert(0, f"🏷️ Скидка 22% — сразу дособирает {db.item_name(parent_col_target)} со скидкой!")
                    else:
                        pts += 54
                        upg_hint = db.item_name(parent_col_target) if parent_col_target else (db.item_name(it["builds_into"][0]) if it.get("builds_into") else "сборку")
                        reasons.insert(0, f"🏷️ Скидка 22% — выгодно забрать сейчас под {upg_hint}!")
                else:
                    pts += 22
                    reasons.append("Со скидкой 22% (но не входит в приоритетную сборку)")
            elif comp_meta.has_discount and is_cursed:
                pts += 12
                reasons.append("Со скидкой 22%")

            if comp_meta.has_augment:
                if pts >= 50:
                    tier_ru = {"rare": "редкая", "uncommon": "необычная", "common": "обычная"}.get(comp_meta.augment_tier, "")
                    if comp_meta.augment_tier == "rare":
                        pts += 18
                    elif comp_meta.price_markup and not comp_meta.has_discount:
                        pts += 2  # Mildly favor discounted/clean components over +35% marked-up common/uncommon augments
                    else:
                        pts += 10
                    reasons.append(f"Встроенная примочка ({tier_ru})" if tier_ru else "Встроенная примочка")
                elif comp_meta.price_markup:
                    pts -= 18
                    reasons.append("Переплата за встроенную примочку")
            if comp_meta.has_curse:
                pts -= 42
                reasons.append("⚠️ Красное проклятие («Жуткая») — проверь дебафф!")

        # Check if this merges items already in inventory (frees a slot! Works for ANY started shop column, not only final slots!)
        merges_slot = bool(parent_col_target and parent_col_target not in banned and parent_owned_cnt >= 1)
        rec = it.get("recipe")
        if not merges_slot and rec and rec.get("variants"):
            inv_set = set(inventory)
            if any(c in inv_set for c in rec["variants"][0]):
                merges_slot = True
        if merges_slot and pts >= 40 and not (parent_owned_cnt >= 1 and parent_missing_cnt <= 2):
            pts += 12
            reasons.append("Объединяет компоненты из инвентаря")

        if inv_full and not merges_slot and pts > 0:
            # Don't bury a huge 22% discount on a core/target item just because a cheap filler occupies a slot
            pts -= 14 if has_any_discount else 25
            reasons.append("Слоты 6/6 забиты — нужно место")

        affordable = (gold is None) or (gold >= est_price)
        if not affordable and pts > 30:
            pts -= 20
            reasons.append(f"Пока не хватает {est_price - gold}g (можно закрепить 📌)")

        if pts >= 75 and affordable:
            verdict = "MUST_BUY"
        elif pts >= 50 and affordable:
            verdict = "BUY"
        elif pts >= 35:
            verdict = "CONSIDER"
        else:
            verdict = "SKIP"
            if not reasons:
                reasons.append("Не входит в итоговую сборку — не трать золото.")

        chain = build_upgrade_chain(db, iid, list(wishlist_set) + target_ids)
        if not chain and parent_col_target and parent_col_target in db.items and parent_col_target != iid:
            chain = build_upgrade_chain(db, iid, [parent_col_target])

        scored.append((
            pts,
            {
                "name": it["name_ru"],
                "kind": kind,
                "verdict": verdict,
                "priority_rank": 1,
                "price": est_price,
                "reason": ". ".join(reasons[:2]) + ".",
                "builds_into": builds_display,
                "upgrade_chain": chain,
                "benefit_short": _infer_role(db, chain[-1]["id"]) if chain else _infer_role(db, iid),
                "matched_id": iid,
                "cdn_image": it.get("cdn_image"),
                "is_wishlist_direct": in_wish,
                "builds_into_wishlist": builds_wish,
            },
        ))

    # 1. Check +1 Life urgency
    if lives == 1 and det.shop_can_buy_life:
        can_afford_life = (gold is None) or (gold >= 595)
        scored.append((
            105 if can_afford_life else 55,
            {
                "name": "+1 жизнь",
                "kind": "other",
                "verdict": "MUST_BUY" if can_afford_life else "CONSIDER",
                "priority_rank": 1,
                "price": 595,
                "reason": "Осталась 1 жизнь — страховка забега приоритетнее всего.",
                "builds_into": [],
                "matched_id": None,
                "cdn_image": None,
                "is_wishlist_direct": False,
                "builds_into_wishlist": [],
            },
        ))

    # 2. Score Limited-Time Offer (item OR souvenir!)
    if det.shop_lto_id:
        if det.shop_lto_kind == "souvenir" and det.shop_lto_id in db.souvenirs:
            s = db.souvenirs[det.shop_lto_id]
            in_hero_pool = bool(hero and det.shop_lto_id in hero.get("pool_souvenirs", []))
            hero_s_tier = set(HERO_S_TIER_SOUVENIRS.get(hero_id_cur, []))
            in_hero_s = det.shop_lto_id in hero_s_tier
            univ_meta = UNIVERSAL_META_SOUVENIRS.get(det.shop_lto_id)
            in_wish = det.shop_lto_id in wishlist_souvs
            already = det.shop_lto_id in owned_souvs
            if already:
                pts = -40
                rsn = "Этот сувенир уже надет."
            elif in_wish:
                pts = 95
                rsn = "Сувенир из твоего Wishlist со скидкой 22% (ограниченное предложение)!"
            elif in_hero_s:
                pts = 92 if len(owned_souvs) == 0 else 72
                rsn = f"S-тир сигнатурный сувенир героя со скидкой 22%! {(s.get('description_ru') or s.get('description_en') or '')[:90]}"
            elif univ_meta:
                pts = 56 + univ_meta[0] - (12 if len(owned_souvs) >= 1 and univ_meta[0] < 36 else 0)
                rsn = f"Скидка 22% — {univ_meta[1]}"
            elif in_hero_pool:
                pts = 48 - (14 if len(owned_souvs) >= 1 else 0)
                rsn = f"Профильный сувенир со скидкой 22%" + (f", но 2-й сувенир разбавит примочки на {db.souvenir_name(owned_souvs[0])}." if len(owned_souvs) == 1 else ".")
            else:
                pts = 24
                rsn = "Ограниченный сувенир со скидкой 22% — не разбавляй пул, лучше вложись в кор-артефакты."
            scored.append((
                pts,
                {
                    "name": s["name_ru"],
                    "kind": "souvenir",
                    "verdict": "MUST_BUY" if pts >= 78 else ("BUY" if pts >= 62 else ("CONSIDER" if pts >= 44 else "SKIP")),
                    "priority_rank": 1,
                    "price": None,
                    "reason": rsn,
                    "builds_into": [],
                    "matched_id": det.shop_lto_id,
                    "cdn_image": s.get("cdn_image"),
                    "is_wishlist_direct": in_wish,
                    "builds_into_wishlist": [],
                },
            ))
        else:
            score_item(det.shop_lto_id, "item", is_lto=True)

    # 3. Score every shop column's components & target header
    for col in det.shop_columns:
        t_it = db.items.get(col.target_id)
        owned_cnt = sum(1 for c in col.components if c.owned_dimmed)
        missing_cnt = sum(1 for c in col.components if not c.owned_dimmed)
        if t_it:
            # Show banned target explicitly in SKIP list; don't duplicate non-banned target if components are scored
            if col.target_id in banned or (not col.components and (col.target_id in wishlist_set or col.target_id in target_set)):
                score_item(col.target_id, "antique" if t_it["is_antique"] else "item")
        for comp in col.components:
            score_item(
                comp.item_id,
                "component",
                comp_meta=comp,
                parent_col_target=col.target_id,
                parent_owned_cnt=owned_cnt,
                parent_missing_cnt=missing_cnt,
            )

    scored.sort(key=lambda x: -x[0])
    # Keep top 6 offers (prioritizing actionable items)
    offers = []
    for rank, (_, obj) in enumerate(scored[:6], start=1):
        obj["priority_rank"] = rank
        offers.append(obj)

    buyable = [o for o in offers if o["verdict"] in ("MUST_BUY", "BUY")]
    considerable = [o for o in offers if o["verdict"] == "CONSIDER"]

    if buyable:
        top = buyable[0]
        action_mode = "BUY_ITEMS"
        if len(buyable) >= 2 and (gold is None or gold >= (top["price"] or 0) + (buyable[1]["price"] or 0)):
            headline = f"Бери {top['name']} и {buyable[1]['name']}"
        else:
            headline = f"Бери {top['name']} ({top['price']}g)" if top.get("price") else f"Бери {top['name']}"
        summary = top["reason"]
        should_reroll = False
        reroll_reason = "В лавке уже есть нужные предметы под твою сборку."
        next_steps = [f"Купи {o['name']}" + (f" (~{o['price']}g)" if o.get("price") else "") for o in buyable[:2]]
    elif gold is not None and gold >= 850:
        action_mode = "REROLL_FIRST"
        headline = "Ничего не бери — жми реролл (Заменить товары)"
        summary = f"Текущая лавка не усиливает твои 6 целевых слотов. При банке {gold}g выгоднее заменить товары и поискать нужные компоненты."
        should_reroll = True
        reroll_reason = f"Нет сильных покупок под сборку, а с {gold}g хватит и на реролл, и на покупку."
        next_steps = ["Нажми «Заменить товары» и снова F8."]
        if considerable:
            next_steps.insert(0, f"При желании закрепи 📌 {considerable[0]['name']} перед рероллом.")
    else:
        action_mode = "SKIP_AND_SAVE"
        headline = f"Ничего не покупай — копи золото ({gold}g)" if gold is not None else "Ничего не покупай — копи золото"
        summary = "В лавке нет приоритетных компонентов под твою сборку. Золото переносится на следующий раунд — лучше подкопить на ключевой артефакт."
        should_reroll = False
        reroll_reason = "Небольшой запас золота — лучше сохранить его до следующей лавки."
        next_steps = ["Закрой лавку без покупок и переходи к следующему залу."]

    return {
        "action_mode": action_mode,
        "headline": headline,
        "top_pick": buyable[0]["name"] if buyable else None,
        "summary": summary,
        "should_reroll": should_reroll,
        "reroll_reason": reroll_reason,
        "offers": offers,
        "next_steps": next_steps,
    }


def _advise_souvenirs(
    det: LocalDetection,
    db: GameDatabase,
    hero: dict[str, Any] | None,
    owned_souvs: list[str],
    wishlist_souvs: set[str],
) -> dict[str, Any]:
    hero_id_cur = hero["id"] if hero else ""
    prim_set = set(hero.get("pool_souvenirs", [])) if hero else set()
    hero_s_list = HERO_S_TIER_SOUVENIRS.get(hero_id_cur, [])
    hero_s_set = set(hero_s_list)
    owned_has_defining = any(
        (sid in hero_s_set) or (sid in UNIVERSAL_META_SOUVENIRS)
        for sid in owned_souvs
    )
    scored: list[tuple[int, dict[str, Any]]] = []
    tot_augs, aug_lines = _format_owned_souvenir_augments(db, owned_souvs)

    for card in det.souvenir_cards:
        if card.kind in ("random_souvenir_augment_rare", "random_souvenir_augment_legendary"):
            is_leg = card.kind == "random_souvenir_augment_legendary"
            tier_label = "Легендарная" if is_leg else "Редкая"
            tier_bonus = 18 if is_leg else 0
            if len(owned_souvs) == 1 and tot_augs >= 1:
                pts = (145 if owned_has_defining else 135) + tier_bonus
                chance = round(100 / tot_augs)
                reason = f"100% на твой единственный сувенир ({aug_lines[0]} — шанс {chance}%!). По мете качай 1 топ-сувенир, не разбавляй пул!"
            elif 2 <= len(owned_souvs) <= 3 and tot_augs >= 1:
                pts = 92 + tier_bonus
                reason = f"Роллит строго на твои {len(owned_souvs)} сувенира ({'; '.join(aug_lines[:2])})."
            elif len(owned_souvs) == 0:
                pts = -50
                reason = "У тебя ещё нет сувениров — брать примочку бессмысленно."
            else:
                pts = 58 + tier_bonus
                reason = f"Усилит один из твоих {len(owned_souvs)} сувениров случайной {tier_label.lower()[:-2]}ой примочкой."
            if card.has_curse:
                pts -= 8
                reason += " (Есть небольшой красный дебафф.)"
            scored.append((
                pts,
                {
                    "name": f"{tier_label} примочка для сувенира",
                    "kind": "augment",
                    "verdict": "MUST_BUY" if pts >= 90 else ("BUY" if pts >= 60 else "SKIP"),
                    "priority_rank": 1,
                    "price": None,
                    "reason": reason,
                    "builds_into": [],
                    "upgrade_chain": [],
                    "benefit_short": aug_lines[0] if (len(owned_souvs) == 1 and aug_lines) else f"Усилит случайный надетый сувенир ({tier_label.lower()})",
                    "matched_id": None,
                    "cdn_image": None,
                    "is_wishlist_direct": False,
                    "builds_into_wishlist": [],
                },
            ))
        elif card.kind == "souvenir" and card.souvenir_id and card.souvenir_id in db.souvenirs:
            sid = card.souvenir_id
            s = db.souvenirs[sid]
            pts = 42
            reasons: list[str] = []
            benefit_tag = ""

            if sid in wishlist_souvs:
                pts += 90
                reasons.append("Из твоего Wishlist сувениров")

            if sid in hero_s_set:
                rank_bonus = 52 if sid == hero_s_list[0] else 42
                pts += rank_bonus
                reasons.append("S+ сигнатурный сувенир героя — строй билд и стакай примочки в него!")
                benefit_tag = "S+ билд-определяющий сувенир героя"
            elif sid in UNIVERSAL_META_SOUVENIRS:
                u_pts, u_tag = UNIVERSAL_META_SOUVENIRS[sid]
                pts += u_pts
                reasons.append(u_tag)
                benefit_tag = u_tag
            elif sid in prim_set:
                pts += 22
                reasons.append("Родной сувенир героя")

            if s.get("augments"):
                pts += 8

            # Meta anti-dilution rule: once you already hold a defining S-tier souvenir, mediocre 2nd/3rd souvenirs hurt your augment rolls!
            is_elite_pickup = (sid in wishlist_souvs) or (sid in hero_s_set) or (sid in UNIVERSAL_META_SOUVENIRS and UNIVERSAL_META_SOUVENIRS[sid][0] >= 34)
            if len(owned_souvs) >= 1 and owned_has_defining and not is_elite_pickup:
                pts -= 22
                reasons.insert(0, f"Разбавит пул примочек для {db.souvenir_name(owned_souvs[0])}")

            if card.has_curse:
                pts -= 12
            desc_short = (s.get("description_ru") or s.get("description_en") or "")[:115].replace("\n", " ")
            if desc_short and len(reasons) < 2:
                reasons.append(desc_short)
            scored.append((
                pts,
                {
                    "name": s["name_ru"],
                    "kind": "souvenir",
                    "verdict": "BUY",
                    "priority_rank": 1,
                    "price": None,
                    "reason": ". ".join(reasons[:2]),
                    "builds_into": [],
                    "upgrade_chain": [],
                    "benefit_short": (benefit_tag or desc_short or "Пассивный бонус сувенира")[:95],
                    "matched_id": sid,
                    "cdn_image": s.get("cdn_image"),
                    "is_wishlist_direct": sid in wishlist_souvs,
                    "builds_into_wishlist": [],
                },
            ))

    scored.sort(key=lambda x: -x[0])
    offers = []
    for idx, (pts, obj) in enumerate(scored, start=1):
        obj["priority_rank"] = idx
        if idx == 1 and pts >= 60:
            obj["verdict"] = "MUST_BUY"
        elif idx == 2 and pts >= 40:
            obj["verdict"] = "CONSIDER"
        else:
            obj["verdict"] = "SKIP"
        offers.append(obj)

    top = offers[0] if offers else None
    return {
        "action_mode": "PICK_CARD",
        "headline": f"Бери: {top['name']}" if top else "Выбери награду",
        "top_pick": top["name"] if top else None,
        "summary": top["reason"] if top else "",
        "should_reroll": False,
        "reroll_reason": "",
        "offers": offers,
        "next_steps": [f"Выбери {top['name']} (карточка #{top['priority_rank']})."] if top else [],
    }


def _advise_socket(
    db: GameDatabase,
    inventory: list[str],
    target_ids: list[str],
    tb_watch: dict[str, list[str]],
) -> dict[str, Any]:
    target_set = set(target_ids)
    scored: list[tuple[int, dict[str, Any]]] = []
    seen: set[str] = set()

    for iid in inventory:
        if iid in seen or iid not in db.items:
            continue
        seen.add(iid)
        it = db.items[iid]
        upgrades = [db.item_name(t) for t in tb_watch.get(iid, []) if t != iid]
        if it["is_antique"] or iid in target_set:
            pts = 110
            verdict = "MUST_BUY"
            reason = "Постоянный финальный слот — примочка останется с тобой до конца забега."
        elif upgrades:
            pts = 95
            verdict = "MUST_BUY"
            reason = f"При улучшении в {', '.join(upgrades[:2])} примочка сохранится!"
        elif iid in TEMP_FILLER_ITEMS:
            pts = -20
            verdict = "SKIP"
            reason = "Временный предмет — при продаже примочка пропадёт."
        else:
            pts = 55
            verdict = "BUY"
            reason = "Хороший слот, но проверь, не планируешь ли его продавать позже."

        sock_chain = build_upgrade_chain(db, iid, target_ids)
        scored.append((
            pts,
            {
                "name": it["name_ru"],
                "kind": "item",
                "verdict": verdict,
                "priority_rank": 1,
                "price": it["total_cost"],
                "reason": reason,
                "builds_into": upgrades,
                "upgrade_chain": sock_chain,
                "benefit_short": "Примочка сохранится при апе" if len(sock_chain) > 1 else ("Постоянный слот" if pts >= 100 else "Временный предмет"),
                "matched_id": iid,
                "cdn_image": it.get("cdn_image"),
                "is_wishlist_direct": False,
                "builds_into_wishlist": upgrades,
            },
        ))

    scored.sort(key=lambda x: -x[0])
    offers = []
    for idx, (_, obj) in enumerate(scored[:5], start=1):
        obj["priority_rank"] = idx
        offers.append(obj)

    top = offers[0] if offers else None
    return {
        "action_mode": "SOCKET_AUGMENT",
        "headline": f"Вставь примочку в {top['name']}" if top else "Вставь примочку в постоянный предмет",
        "top_pick": top["name"] if top else None,
        "summary": top["reason"] if top else "Избегай вставки во временные предметы вроде Bracer.",
        "should_reroll": False,
        "reroll_reason": "",
        "offers": offers,
        "next_steps": [f"Нажми на пустую ячейку в {top['name']}."] if top else [],
    }


def _advise_event_npc(
    det: LocalDetection,
    db: GameDatabase,
    hero: dict[str, Any] | None,
    inventory: list[str],
    gold: int | None,
    lives: int | None,
) -> dict[str, Any]:
    """Deterministic instant advisor for ALL 13 Dark Carnival Event NPCs purely from card icons!"""
    cards = det.event_cards or []
    icon_ids = [c.icon_id for c in cards]
    icon_set = set(icon_ids)

    hero_id = hero["id"] if hero else ""
    attr = hero.get("attribute", "all") if hero else "all"
    my_tank = HERO_PROFILES.get(hero_id, (1, 1, 1, 0, ""))[0]
    is_melee_tank = my_tank >= 2 or attr == "str"
    is_spell_caster = attr == "int" or hero_id in ("lina", "invoker", "crystal_maiden", "keeper_of_the_light", "techies", "void_spirit", "venomancer", "dark_seer", "dazzle", "oracle")
    has_egg = "item_precious_egg" in inventory

    # Identify if this is Асмодель (Life Broker — 2 cards trading max life: gold/hexed_bargain/unwavering + leave)
    is_asmodel = (len(cards) == 2 and "evt_leave" in icon_set and bool(icon_set & {"evt_gold", "evt_hexed_bargain", "evt_unwavering_condition"}))
    # Identify Фортунчик (chest + safe gold)
    is_fortunechest = "evt_reach_for_chest" in icon_set

    pos_labels_2 = {0: "левая карта", 1: "правая карта"}
    pos_labels_3 = {0: "левая карта", 1: "средняя карта", 2: "правая карта"}
    pos_map = pos_labels_3 if len(cards) >= 3 else pos_labels_2

    scored: list[tuple[int, dict[str, Any]]] = []
    for c in cards:
        eid = c.icon_id
        pos_ru = pos_map.get(c.slot_index, f"карта #{c.slot_index + 1}")
        img_url = f"/icons/events/{eid}.png" if eid != "unknown" else None

        if eid == "evt_precious_egg":
            if has_egg:
                pts = 120
                name = "Сдать яйцо (Яйкин)"
                reason = "Сдавай яйцо — гарантированные +500g каждому в команде (+2000g на пачку!), не рискуй двойной ставкой."
                benefit = "+500g всей команде и убирает дебафф на хил"
            elif lives == 1:
                pts = 15
                name = "Взять яйцо (Яйкин)"
                reason = "Осталась 1 жизнь — яйцо режет получаемый хил и разобьётся при смерти. Слишком рискованно!"
                benefit = "Режет хил, опасно при 1 жизни"
            else:
                pts = 110
                name = "Взять яйцо (Яйкин)"
                reason = f"При {lives or 2}+ жизнях бери смело: после босса каждый в команде получит по 500 золота (2000g на пачку!)."
                benefit = "+500g каждому союзнику после босса"

        elif eid == "evt_gold":
            if is_asmodel:
                # Asmodel trades 1 MAX LIFE for 800 gold!
                pts = -30 if (lives is None or lives <= 2) else 20
                name = "800 золота за –1 жизнь (Асмодель)"
                reason = "Отдавать ячейку максимума жизней ради 800g невыгодно — жизни в «Балагане» намного дороже!"
                benefit = "–1 максимум жизней за 800g (плохая сделка)"
            elif is_fortunechest:
                pts = 55
                name = "Не рисковать (300 золота)"
                reason = "Гарантированные 300g, но шкатулка даёт в среднем 550g — математически лучше рискнуть."
                benefit = "300 золота без риска"
            else:
                # Free 500 gold (Смышлик / Крепыш / Ударник / Брызгун / Электрик)
                if "evt_grow" in icon_set:
                    pts = 60
                    reason = "Надёжные 500 золота, но «Рост» (+25% макс. HP) на этом NPC намного сильнее."
                elif "evt_magic_resist" in icon_set or "evt_spell_amp" in icon_set:
                    pts = 55
                    reason = "500 золота, но примочка Электрика не имеет минусов и даёт постоянный стат до конца катки."
                elif "evt_cdr" in icon_set:
                    pts = 95 if not is_spell_caster else 75
                    reason = "Чистые 500 золота без штрафов к радиусу и КД — ускоряет покупку ключевой реликвии!"
                else:
                    pts = 95
                    reason = "Чистые 500 золота без вредных дебаффов — самый надёжный выбор."
                name = "Золото (+500g)"
                benefit = "+500 золота без каких-либо штрафов"

        elif eid == "evt_leave":
            if is_asmodel:
                pts = 115
                name = "Уйти (сохранить жизни)"
                reason = "Не отдавай максимум жизней Асмоделю — сохрани запас жизней на боссов!"
                benefit = "Сохраняет все ячейки жизней"
            elif "evt_precious_egg" in icon_set and lives == 1 and not has_egg:
                pts = 105
                name = "Уйти (не брать яйцо)"
                reason = "У тебя осталась 1 жизнь — лучше уйти без дебаффа на лечение."
                benefit = "Без дебаффа на хил при 1 жизни"
            elif "evt_support_all" in icon_set or "evt_extra_charge" in icon_set:
                low_gold = gold is not None and gold < 1500
                pts = 90 if (low_gold or lives == 1) else 45
                name = "Уйти (сохранить золото)"
                reason = "Золота немного — лучше потратить его в лавке на кор-артефакт или +1 жизнь." if low_gold else "Уходи, если не хочешь тратить 1000–2000g у Дузи."
                benefit = "Экономит золото под лавку"
            else:
                pts = 35
                name = "Уйти"
                reason = "Выйти без обмена."
                benefit = "Пропустить сделку"

        elif eid == "evt_grow":
            pts = 130
            name = "Рост (+25% макс. HP)"
            reason = "IMBA для PvE: +25% к максимуму здоровья всего за –25 скорости передвижения — бери не думая!"
            benefit = "+25% макс. HP, –25 скорости"

        elif eid == "evt_shrink":
            pts = -20
            name = "Сушка (+65 MS / –15% HP)"
            reason = "Терять 15% макс. HP ради скорости в PvE очень опасно — пропускай."
            benefit = "–15% макс. HP (плохо для выживания)"

        elif eid == "evt_cdr":
            pts = 95 if is_spell_caster else 62
            name = "Быстрые перезарядки (–9% КД)"
            reason = "–9% КД отлично сидит на кастере (штраф –45 радиуса терпим)." if is_spell_caster else "–9% КД неплохо, но –45 радиуса режет АоЕ — на милишнике 500g обычно надёжнее."
            benefit = "–9% перезарядки, –45 радиуса"

        elif eid == "evt_aoe":
            pts = 42
            name = "Большие радиусы (+60 АоЕ)"
            reason = "Штраф +11% к перезарядкам слишком болезненный — лучше 500 золота или –9% КД."
            benefit = "+60 радиуса, но +11% к КД скиллов"

        elif eid == "evt_extra_charge":
            can_buy = gold is None or gold >= 2400
            pts = 68 if can_buy else 20
            name = "Примочка +1 заряд (2000g)"
            reason = "Сильна только если у тебя есть важный активный/зарядный слот и большой запас золота." if can_buy else "Дорого (2000g) — лучше вложиться в кор-артефакты в лавке."
            benefit = "+1 заряд предмета за 2000g"

        elif eid == "evt_support_all":
            can_buy = gold is None or gold >= 1500
            pts = 98 if (can_buy and lives != 1) else 35
            name = "Усилитель примочек (1000g)"
            reason = "По мете N5 стакай лучшие примочки в ОДИН постоянный слот и вставляй Усилитель туда — бафнет их все разом!" if can_buy else "Хорошая штука за 1000g, но сначала обеспечь базу и жизни."
            benefit = "Усиливает ВСЕ примочки в одном слоте (1000g)"

        elif eid == "evt_reach_for_chest":
            pts = 115
            name = "Открыть шкатулку (100–1000g)"
            reason = "Средний дроп 550g против гарантированных 300g — математически почти в 2 раза выгоднее!"
            benefit = "100–1000 золота (среднее 550g)"

        elif eid == "evt_glass_cannon":
            pts = 10 if (is_melee_tank or lives == 1) else 72
            name = "Стеклянная пушка (+10% / +10%)"
            reason = "Получать на +10% больше урона на милишнике смертельно — бери 500 золота!" if is_melee_tank else "+10% урона, но +10% входящего урона — опасно на боссах."
            benefit = "+10% урона, но +10% получаемого урона"

        elif eid == "evt_magic_resist":
            pts = 120 if is_melee_tank else 85
            name = "Сопротивление магии (+15%)"
            reason = "Чистые +15% маг. резиста БЕЗ минусов — сильнейший буст выживаемости на боссах!"
            benefit = "+15% маг. резиста без штрафов"

        elif eid == "evt_spell_amp":
            pts = 115 if is_spell_caster else 60
            name = "Урон от заклинаний (+8%)"
            reason = "Чистые +8% к урону всех скиллов без штрафов — маст-хэв для мага!" if is_spell_caster else "Приятный бонус без минусов, но милишнику +15% маг. резиста важнее."
            benefit = "+8% урона заклинаний без штрафов"

        elif eid in ("evt_plunge", "evt_splash"):
            pts = 35
            name = "Погружение (±30 стата)" if eid == "evt_plunge" else "Всплеск (±10 стата)"
            reason = "Случайный обмен атрибутов может срезать Силу (HP) или броню — 500 золота стабильнее."
            benefit = "Рандомный обмен атрибутов"

        elif eid == "evt_hexed_bargain":
            pts = 5
            name = "Заклятая сделка (–1 жизнь)"
            reason = "Отдавать максимум жизней и –15% маны ради 10% скидки в лавке не стоит — жми «Уйти»."
            benefit = "–1 макс. жизнь и –15% маны за –10% цен"

        elif eid == "evt_unwavering_condition":
            pts = -40
            name = "Unwavering Condition (–1 жизнь)"
            reason = "Ограничивает максимум HP и забирает жизнь — ломает наш билд на много HP. Жми «Уйти»!"
            benefit = "Жёсткий лимит HP + –1 жизнь (мусор!)"

        elif eid == "evt_fill_slots":
            pts = 95
            name = "Заполнить ячейки (Проносчик)"
            reason = "Отдай второстепенный слот (напр. ботинок) — через 3 зала вернёт со всеми заполненными примочками!"
            benefit = "Заполнит все ячейки предмета за 3 зала"

        elif eid == "evt_convert_augments":
            pts = 80
            name = "Наладить примочки (Ковщик)"
            reason = "Переролливает все примочки предмета в одну способность/сувенир с сохранением редкости."
            benefit = "Сфокусирует примочки в 1 скилл"

        elif eid == "evt_scrap":
            pts = 85
            name = "Разбить предмет (Переработус)"
            reason = "Топ-фишка меты: если купил побочный предмет ради Редкой/Легендарной примочки — разбей его и перенеси примочку в главный слот!"
            benefit = "Извлечёт все примочки в твой главный слот"

        elif eid == "evt_upgrade_duplicate":
            pts = 115
            name = "Дублировать примочку (Копирка)"
            reason = "Критически сильно на N5: выбери свой главный слот, куда ты стакал лучшие Редкие/Легендарные примочки — получишь их копию!"
            benefit = "Создаст копию примочки в главном слоте"

        else:
            continue

        scored.append((
            pts,
            {
                "name": f"{name} ({pos_ru})",
                "kind": "other",
                "verdict": "MUST_BUY" if pts >= 90 else ("BUY" if pts >= 65 else ("CONSIDER" if pts >= 40 else "SKIP")),
                "priority_rank": 1,
                "price": 2000 if eid == "evt_extra_charge" else (1000 if eid == "evt_support_all" else None),
                "reason": reason,
                "builds_into": [],
                "upgrade_chain": [],
                "benefit_short": benefit,
                "matched_id": None,
                "cdn_image": img_url,
                "is_wishlist_direct": False,
                "builds_into_wishlist": [],
            },
        ))

    if not scored:
        return {
            "action_mode": "PICK_CARD",
            "headline": "Событие NPC — выбери выгодный бонус без потери HP/жизней",
            "top_pick": None,
            "summary": "Если карточки незнакомые, нажми 🧠 справа внизу для точного разбора текста.",
            "should_reroll": False,
            "reroll_reason": "",
            "offers": [],
            "next_steps": [],
        }

    scored.sort(key=lambda x: -x[0])
    offers: list[dict[str, Any]] = []
    for idx, (pts, obj) in enumerate(scored, start=1):
        obj["priority_rank"] = idx
        if idx == 1 and pts >= 60:
            obj["verdict"] = "MUST_BUY"
        elif idx == 2 and pts >= 50:
            obj["verdict"] = "CONSIDER"
        else:
            obj["verdict"] = "SKIP"
        offers.append(obj)

    top = offers[0]
    verb = "Жми:" if top["name"].startswith(("Уйти", "Сдать", "Открыть", "Заполнить", "Наладить", "Разбить", "Дублировать")) else "Бери:"
    return {
        "action_mode": "PICK_CARD",
        "headline": f"{verb} {top['name']}",
        "top_pick": top["name"],
        "summary": top["reason"],
        "should_reroll": False,
        "reroll_reason": "",
        "offers": offers,
        "next_steps": [f"{verb} {top['name']}"],
    }
