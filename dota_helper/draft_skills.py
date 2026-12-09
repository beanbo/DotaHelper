"""PvE Draft Role Analyzer & Real-Time Skill Build Advisor for Dark Carnival (all 29 heroes)."""

from __future__ import annotations

from typing import Any

from .recipes import GameDatabase

# (tank, dps, aoe, support, role_label_ru) — 0..3 scale tailored to Dark Carnival PvE
HERO_PROFILES: dict[str, tuple[int, int, int, int, str]] = {
    "legion_commander": (3, 2, 2, 1, "Фронт / Дуэлянт"),
    "axe": (3, 1, 3, 0, "Танк / АоЕ-фронт"),
    "mars": (3, 1, 2, 1, "Танк / Контроль"),
    "kunkka": (3, 2, 3, 1, "Танк / АоЕ-клив"),
    "shredder": (3, 2, 3, 0, "Танк / Чистый АоЕ"),
    "spirit_breaker": (3, 2, 2, 1, "Фронт / Стан"),
    "largo": (2, 1, 2, 3, "Фронт / Саппорт-баф"),
    "dark_seer": (2, 1, 3, 2, "Фронт / АоЕ-ауры"),
    "ursa": (2, 3, 1, 0, "Брузер / Урон по боссу"),
    "troll_warlord": (2, 3, 1, 0, "Брузер / ДПС по боссу"),
    "marci": (2, 3, 1, 2, "Брузер / Баф и урон"),
    "kez": (1, 3, 2, 0, "Ближний ДПС"),
    "void_spirit": (1, 2, 3, 0, "Мобильный АоЕ-маг"),
    "snapfire": (1, 2, 3, 2, "АоЕ-урон / Поддержка"),
    "windrunner": (1, 3, 1, 0, "Физ-ДПС по боссу"),
    "sniper": (0, 3, 2, 0, "Дальний ДПС"),
    "lina": (0, 3, 3, 0, "Маг/Физ ДПС + АоЕ"),
    "gyrocopter": (0, 3, 3, 0, "АоЕ-кэрри"),
    "muerta": (0, 3, 2, 0, "Маг-крит ДПС"),
    "arc_warden": (0, 3, 2, 1, "ДПС / Бабл-сейв"),
    "hoodwink": (0, 2, 3, 1, "АоЕ-прокаст / Стан"),
    "mirana": (0, 2, 2, 1, "ДПС / Мобильность"),
    "invoker": (0, 2, 3, 2, "АоЕ-маг / Бафы"),
    "venomancer": (0, 2, 3, 1, "ДоТ / АоЕ-зачистка"),
    "techies": (0, 2, 3, 1, "Взрывной АоЕ"),
    "crystal_maiden": (0, 1, 3, 3, "Саппорт / Мана и АоЕ"),
    "keeper_of_the_light": (0, 1, 3, 3, "Саппорт / КДР и хил"),
    "dazzle": (0, 1, 1, 3, "Саппорт / Хил и сейв"),
    "oracle": (0, 1, 1, 3, "Саппорт / Сейв и хил"),
}

# Real 1.8M-match Immortal-bracket & N5/N6 PvE Meta Tiers (NGA stats + Reddit + Bilibili)
HERO_META_TIER: dict[str, tuple[str, int]] = {
    "largo": ("T0 · 71.6% WR", 22),
    "legion_commander": ("T0 · 68.4% WR", 20),
    "gyrocopter": ("S-тир · 64.3% WR", 18),
    "lina": ("S-тир · 64.0% WR", 18),
    "kunkka": ("S-тир · 63.3% WR", 17),
    "venomancer": ("S-тир · 61.5% WR", 17),
    "hoodwink": ("S-тир", 17),
    "muerta": ("S-тир", 16),
    "dark_seer": ("S-тир", 15),
    "crystal_maiden": ("A-тир", 12),
    "shredder": ("A-тир", 11),
    "techies": ("A-тир", 11),
    "axe": ("A-тир", 10),
    "ursa": ("A-тир", 10),
    "dazzle": ("A-тир", 10),
    "mars": ("A-тир", 9),
    "troll_warlord": ("A-тир", 9),
    "sniper": ("A-тир", 8),
}

TANK_PRIORITY_ITEMS = {
    "item_dc_giants_ring",
    "item_dc_minotaur_horn",
    "item_dc_paladin_sword",
    "item_dc_havoc_hammer",
    "item_dc_trickster_cloak",
    "item_treads_of_ermacor",
    "item_slippers_of_the_abyss",
    "item_berserkers_sabatons",
    "item_ristuls_devotion",
    "item_assault",
    "item_shivas_guard",
    "item_satanic",
    "item_bloodstone",
    "item_crimson_guard",
    "item_pipe",
    "item_guardian_greaves",
    "item_skadi",
    "item_necronomicon_4",
}

DPS_PRIORITY_ITEMS = {
    "item_hydras_breath",
    "item_dc_penta_edged_sword",
    "item_dc_ballista",
    "item_dc_timeless_relic",
    "item_dc_trident",
    "item_dc_khanda",
    "item_dc_elven_tunic",
    "item_watchers_gaze",
    "item_greater_crit",
    "item_mjollnir",
    "item_butterfly",
    "item_desolator",
    "item_monkey_king_bar",
    "item_bloodthorn",
    "item_harpoon",
    "item_moon_shard",
}

# Hero-specific PvE skill maxing orders:
# Each entry maps hero_id -> {focus: (order_of_keys, {key: short_ru_reason})}
# Keys are indices 0=Q, 1=W, 2=E, 3=R. R is always taken whenever unlocked unless noted.
HERO_SKILL_PLANS: dict[str, dict[str, Any]] = {
    "legion_commander": {
        "tank": ["Q", "W", "E"],
        "dps": ["Q", "W", "E"],
        "balanced": ["Q", "W", "E"],
        "one_point_early": ["Q", "E", "W"],
        "reasons": {
            "Q": "АоЕ-урон по волнам + большой барьер и скорость атаки",
            "W": "Мощный хил, диспел и скорость атаки — главный ключ к выживанию!",
            "E": "Постоянные контратаки с вампиризмом в толпе крипов",
            "R": "Усиление команды и урон по боссу — бери сразу по уровню",
        },
    },
    "axe": {
        "tank": ["E", "Q", "W"],
        "dps": ["E", "Q", "W"],
        "balanced": ["E", "Q", "W"],
        "one_point_early": ["E", "Q"],
        "reasons": {
            "Q": "Агр волн и +броня — защищает команду",
            "W": "Дополнительный урон и замедление на боссе",
            "E": "Главный чистый АоЕ-урон по толпам крипов",
            "R": "Добивание капитанов и стак брони",
        },
    },
    "lina": {
        "tank": ["Q", "E", "W"],
        "dps": ["Q", "E", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Быстрая зачистка волн и разгон Fiery Soul",
            "W": "АоЕ-стан и урон по группам врагов",
            "E": "Бешеная скорость атаки и передвижения для ДПС",
            "R": "Мощный бёрст по боссам и капитанам",
        },
    },
    "sniper": {
        "tank": ["Q", "W", "E"],
        "dps": ["W", "Q", "E"],
        "balanced": ["Q", "W", "E"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "АоЕ-урон и замедление целых волн крипов",
            "W": "Постоянный прок урона по боссам и отталкивание",
            "E": "Дальность атаки и гарантированные хедшоты",
            "R": "Снайперский крит по элитникам и боссу",
        },
    },
    "kunkka": {
        "tank": ["W", "E", "Q"],
        "dps": ["W", "Q", "E"],
        "balanced": ["W", "Q", "E"],
        "one_point_early": ["W", "Q", "E"],
        "reasons": {
            "Q": "АоЕ-подброс и сбитие кастов босса",
            "W": "Огромный клив по всей волне за один удар",
            "E": "Контроль и возврат позиции",
            "R": "Корабль даёт 40% снижения урона всей команде!",
        },
    },
    "mars": {
        "tank": ["W", "Q", "E"],
        "dps": ["W", "Q", "E"],
        "balanced": ["W", "Q", "E"],
        "one_point_early": ["W", "Q", "E"],
        "reasons": {
            "Q": "Стан капитанов и контроль волн",
            "W": "Главный АоЕ-крит и вампиризм по толпе",
            "E": "Снижение входящего физ-урона спереди",
            "R": "Арена изолирует волну и даёт время команде",
        },
    },
    "shredder": {
        "tank": ["E", "Q", "W"],
        "dps": ["Q", "W", "E"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["E", "Q", "W"],
        "reasons": {
            "Q": "Чистый АоЕ-урон и срез атрибутов",
            "W": "Чистый урон и мобильность сквозь волны",
            "E": "Огромная броня и реген HP — неубиваемый фронт",
            "R": "Постоянный чистый АоЕ-урон и замедление",
        },
    },
    "ursa": {
        "tank": ["E", "W", "Q"],
        "dps": ["E", "W", "Q"],
        "balanced": ["E", "W", "Q"],
        "one_point_early": ["E", "W", "Q"],
        "reasons": {
            "Q": "АоЕ-замедление и прыжок в позицию",
            "W": "Мгновенная серия атак для стака Fury Swipes",
            "E": "Главный скейл урона по боссам — качай первым",
            "R": "80% снижения урона — танкует удары босса",
        },
    },
    "troll_warlord": {
        "tank": ["W", "E", "Q"],
        "dps": ["E", "W", "Q"],
        "balanced": ["W", "E", "Q"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Переключение стойки, броня и сетка",
            "W": "АоЕ-урон и промахи врагов — отлично для выживания",
            "E": "Бесконечный разгон скорости атаки по боссу",
            "R": "Бессмертие и огромный вампиризм в критический момент",
        },
    },
    "gyrocopter": {
        "tank": ["E", "Q", "W"],
        "dps": ["E", "Q", "W"],
        "balanced": ["E", "Q", "W"],
        "one_point_early": ["Q", "E"],
        "reasons": {
            "Q": "Огромный урон в упор по боссу и волне",
            "W": "Стан по ключевой цели",
            "E": "Flak Cannon стирает всю комнату одновременно",
            "R": "АоЕ-урон и замедление по площади",
        },
    },
    "hoodwink": {
        "tank": ["Q", "W", "E"],
        "dps": ["Q", "W", "E"],
        "balanced": ["Q", "W", "E"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Отскоки по всей волне + прок эффектов атак",
            "W": "АоЕ-стан и урон по сгруппированным врагам",
            "E": "Уклонение и мобильность для кайта",
            "R": "Мощный выстрел по боссу с отключением пассивок",
        },
    },
    "snapfire": {
        "tank": ["Q", "E", "W"],
        "dps": ["E", "Q", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Конусный АоЕ-выстрел с бонусом вблизи",
            "W": "Прыжок-сейв + АоЕ-стан при приземлении",
            "E": "Быстрые выстрелы с проками и срезом брони",
            "R": "Огромный АоЕ-обстрел всей арены",
        },
    },
    "dazzle": {
        "tank": ["E", "W", "Q"],
        "dps": ["Q", "E", "W"],
        "balanced": ["E", "W", "Q"],
        "one_point_early": ["E", "W", "Q"],
        "reasons": {
            "Q": "Замедление и урон с обновлением от тычек",
            "W": "Крест спасает союзников от смертельного урона босса",
            "E": "АоЕ-хил команды и физ-урон вокруг союзников",
            "R": "Сильное усиление умений и снижение КД",
        },
    },
    "oracle": {
        "tank": ["E", "W", "Q"],
        "dps": ["E", "Q", "W"],
        "balanced": ["E", "W", "Q"],
        "one_point_early": ["E", "Q", "W"],
        "reasons": {
            "Q": "Снятие бафов и АоЕ-рут",
            "W": "100% маг-иммунитет для безопасного хила",
            "E": "Главный хил команды и нюк",
            "R": "Спасает умирающего тиммейта и удваивает хил",
        },
    },
    "crystal_maiden": {
        "tank": ["E", "Q", "W"],
        "dps": ["Q", "E", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "АоЕ-замедление и зачистка волн",
            "W": "Долгий рут и урон по элитным мобам",
            "E": "Реген маны всей команде без остановки",
            "R": "Огромный АоЕ-урон и +броня в центре замеса",
        },
    },
    "keeper_of_the_light": {
        "tank": ["Q", "E", "W"],
        "dps": ["Q", "E", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "E"],
        "reasons": {
            "Q": "Мощная волна АоЕ-урона и отхила",
            "W": "Замедление и промахи врагов",
            "E": "Откатывает скиллы и заливает ману союзникам",
            "R": "Усиление всех скиллов и хил от Illuminate",
        },
    },
    "muerta": {
        "tank": ["E", "Q", "W"],
        "dps": ["E", "Q", "W"],
        "balanced": ["E", "Q", "W"],
        "one_point_early": ["Q", "E", "W"],
        "reasons": {
            "Q": "Рикошет с уроном и страхом",
            "W": "АоЕ-зона с безмолвием и замедлением",
            "E": "Двойные выстрелы — главный источник ДПС",
            "R": "Физ-иммунитет и огромный маг-урон с руки",
        },
    },
    "windrunner": {
        "tank": ["E", "W", "Q"],
        "dps": ["W", "E", "Q"],
        "balanced": ["W", "E", "Q"],
        "one_point_early": ["W", "E", "Q"],
        "reasons": {
            "Q": "Стан двух целей сразу",
            "W": "Сильный линейный АоЕ-выстрел по волне",
            "E": "100% уклонение от физ-атак и скорость бега",
            "R": "Макс. скорость атаки для распила босса",
        },
    },
    "marci": {
        "tank": ["E", "W", "Q"],
        "dps": ["E", "W", "Q"],
        "balanced": ["E", "W", "Q"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Бросок и АоЕ-стан",
            "W": "Прыжок, мобильность и скорость атаки",
            "E": "Урон + вампиризм себе и союзнику — имба в PvE",
            "R": "Бешеные серии ударов по боссу",
        },
    },
    "spirit_breaker": {
        "tank": ["E", "Q", "W"],
        "dps": ["E", "Q", "W"],
        "balanced": ["E", "Q", "W"],
        "one_point_early": ["Q", "E", "W"],
        "reasons": {
            "Q": "Разгон сквозь всю волну с башами",
            "W": "Сопротивление эффектам и скорость — танкует всё",
            "E": "Главный урон и контроль (усиливает и Q, и R)",
            "R": "Мощный удар с башем по боссу",
        },
    },
    "largo": {
        "tank": ["Q", "W", "E"],
        "dps": ["W", "Q", "E"],
        "balanced": ["Q", "W", "E"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Подтяжка, диспел и реген HP на фронте",
            "W": "АоЕ-урон и замедление по волнам",
            "E": "Усиление заклинаний и снижение манакоста команде",
            "R": "Командная аура урона/хила/скорости",
        },
    },
    "kez": {
        "tank": ["Q", "E", "W"],
        "dps": ["Q", "E", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Главный АоЕ-урон по волнам и криты",
            "W": "Мобильность, вампиризм и замедление",
            "E": "Стак периодического урона по боссам",
            "R": "АоЕ-танец с неуязвимостью и огромным уроном",
        },
    },
    "invoker": {
        "tank": ["E", "W", "Q"],
        "dps": ["E", "W", "Q"],
        "balanced": ["E", "W", "Q"],
        "one_point_early": ["E", "W", "Q"],
        "reasons": {
            "Q": "Реген и длительность контроля",
            "W": "Скорость атаки, бега и сила Tornado/EMP",
            "E": "Главный урон всех заклинаний (Meteor, Sun Strike, Forge)",
            "R": "Снижает перезарядку смены заклинаний",
        },
    },
    "dark_seer": {
        "tank": ["W", "E", "Q"],
        "dps": ["W", "Q", "E"],
        "balanced": ["W", "E", "Q"],
        "one_point_early": ["W", "E", "Q"],
        "reasons": {
            "Q": "Стягивает всю волну в центр под Ion Shell и союзников",
            "W": "Ion Shell — главный постоянный АоЕ-урон и вампиризм с Bloodstone",
            "E": "Surge даёт 550 MS для кайта волн и босса Кольяччи",
            "R": "Стена иллюзий усиливает ДПС и контроль в замесе",
        },
    },
    "arc_warden": {
        "tank": ["W", "E", "Q"],
        "dps": ["W", "Q", "E"],
        "balanced": ["W", "E", "Q"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Замедление и урон по элитникам/боссам",
            "W": "Magnetic Field — уклонение и бешеная скорость атаки себе и команде",
            "E": "Спам призраков по волнам и боссу",
            "R": "Копия удваивает все твои предметы, скиллы и ДПС!",
        },
    },
    "mirana": {
        "tank": ["Q", "E", "W"],
        "dps": ["Q", "E", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "E", "W"],
        "reasons": {
            "Q": "Starstorm — главный АоЕ-урон по комнатам",
            "W": "Стан и бёрст по капитанам",
            "E": "Прыжок для кайта механик босса и скорость атаки",
            "R": "Командный ульт на скорость/усиление — качай по уровню",
        },
    },
    "techies": {
        "tank": ["Q", "E", "W"],
        "dps": ["Q", "E", "W"],
        "balanced": ["Q", "E", "W"],
        "one_point_early": ["Q", "E", "W"],
        "reasons": {
            "Q": "Sticky Bomb — главный спам АоЕ-урона и замедление",
            "W": "Reactive Tazer — щит, скорость бега и обезоруживание волн",
            "E": "Blast Off! — мощный АоЕ-взрыв и стан по толпе",
            "R": "Proximity Mines стирают целые волны и капитанов!",
        },
    },
    "venomancer": {
        "tank": ["W", "E", "Q"],
        "dps": ["E", "W", "Q"],
        "balanced": ["W", "E", "Q"],
        "one_point_early": ["Q", "W", "E"],
        "reasons": {
            "Q": "Venomous Gale — мощный АоЕ-яд и замедление волны",
            "W": "Poison Sting постоянно вешает ДоТ и лечит через Bloodstone",
            "E": "Plague Wards танкуют мобов и заливают стабильный ДПС",
            "R": "Noxious Plague заражает всю комнату и плавит босса!",
        },
    },
    "void_spirit": {
        "tank": ["E", "W", "Q"],
        "dps": ["W", "E", "Q"],
        "balanced": ["E", "W", "Q"],
        "one_point_early": ["W", "E", "Q"],
        "reasons": {
            "Q": "Контроль и подтягивание элитных мобов",
            "W": "Dissimilate — неуязвимость от атак босса и огромный АоЕ-урон",
            "E": "Resonant Pulse — огромный физический щит от толпы!",
            "R": "Astral Step — мобильность, криты и моментальный пролёт сквозь волны",
        },
    },
}


def analyze_draft(
    db: GameDatabase,
    hero_id: str | None,
    ally_ids: list[str],
) -> dict[str, Any]:
    """Evaluate party composition and decide whether our build should lean Tank, DPS, or Balanced."""
    clean_allies = [a for a in ally_ids if a in db.heroes and a != hero_id]
    party_ids = ([hero_id] if hero_id and hero_id in db.heroes else []) + clean_allies

    ally_tank = sum(HERO_PROFILES.get(a, (1, 1, 1, 0, ""))[0] for a in clean_allies)
    ally_dps = sum(HERO_PROFILES.get(a, (1, 1, 1, 0, ""))[1] for a in clean_allies)
    ally_aoe = sum(HERO_PROFILES.get(a, (1, 1, 1, 0, ""))[2] for a in clean_allies)
    ally_sup = sum(HERO_PROFILES.get(a, (1, 1, 1, 0, ""))[3] for a in clean_allies)

    my_prof = HERO_PROFILES.get(hero_id or "", (1, 2, 1, 0, "Универсал"))

    # Decide optimal build focus (in PvE melee heroes ALWAYS keep a fat HP + armor base!)
    if clean_allies:
        if ally_tank <= 1 and my_prof[0] >= 1:
            build_focus = "tank"
            focus_badge = "🛡️ Упор в HP и броню"
            focus_reason = "В команде мало фронта — набираем 4000+ HP, броню и вампиризм (Giant's Ring, Ristul's, Assault, Satanic)."
        elif my_prof[0] >= 2:
            build_focus = "tank" if ally_tank <= 3 else "balanced"
            focus_badge = "🛡️ Жирный фронт (HP+Броня)" if build_focus == "tank" else "🛡️ Жирный брузер (HP+Урон)"
            focus_reason = "Милишнику в PvE критично много HP, брони и вампиризма — сначала жир и отхил, потом урон."
        elif ally_tank >= 4 and ally_dps <= 4:
            build_focus = "dps"
            focus_badge = "⚔️ Упор в урон (+HP сейв)"
            focus_reason = "Танков в команде хватает — собираем ДПС по боссам, но держим 2 слота на HP/вампиризм."
        else:
            build_focus = "balanced"
            focus_badge = "⚖️ Баланс (Урон + HP)"
            focus_reason = "Сбалансированный драфт — урон + обязательные слоты на HP и выживаемость."
    else:
        if my_prof[0] >= 2:
            build_focus = "tank"
            focus_badge = "🛡️ Жирный фронт (HP+Броня)"
            focus_reason = "В PvE ближнему герою сначала нужны 4000+ HP, броня и вампиризм — мёртвый герой не дамажит."
        else:
            build_focus = "dps" if my_prof[1] >= 3 else "balanced"
            focus_badge = "⚔️ ДПС + выживаемость" if build_focus == "dps" else "⚖️ Баланс + HP"
            focus_reason = "ДПС-план с обязательными слотами на HP и сейв от боссов."

    # Compute top 3 recommended hero picks if the player hasn't locked in a hero yet (or for draft advice)
    need_tank = ally_tank <= 2
    need_dps = ally_dps <= 4
    need_sup = ally_sup <= 1 and len(clean_allies) >= 2
    rec_scored: list[tuple[int, str, str]] = []
    taken = set(party_ids)
    for hid, (tk, dp, ao, sp, role_ru) in HERO_PROFILES.items():
        if hid in taken or hid not in db.heroes:
            continue
        tier_label, tier_bonus = HERO_META_TIER.get(hid, ("", 0))
        tier_prefix = f"[{tier_label}] " if tier_label else ""
        sc = tier_bonus
        why = f"{tier_prefix}{role_ru}"
        if need_tank and tk >= 3:
            sc += 65 + ao * 4 + dp * 3
            why = f"{tier_prefix}Закроет фронт ({role_ru})"
        elif need_dps and (dp >= 3 or (dp >= 2 and ao >= 3 and tk == 0)):
            sc += 60 + dp * 5 + ao * 4 + tk * 2
            why = f"{tier_prefix}Урон по боссам ({role_ru})"
        elif need_sup and sp >= 3:
            sc += 55 + ao * 3
            why = f"{tier_prefix}Хил и сейв команды ({role_ru})"
        else:
            sc += tk * 5 + dp * 6 + ao * 4 + sp * 3
        rec_scored.append((sc, hid, why))
    rec_scored.sort(key=lambda x: -x[0])
    recommended_picks = [
        {
            "id": hid,
            "name_ru": db.heroes[hid]["name_ru"],
            "cdn_image": db.heroes[hid].get("cdn_image"),
            "reason": why,
        }
        for _, hid, why in rec_scored[:3]
    ]

    allies_detailed = [
        {
            "id": a,
            "name_ru": db.heroes[a]["name_ru"],
            "cdn_image": db.heroes[a].get("cdn_image"),
            "role": HERO_PROFILES.get(a, (1, 1, 1, 0, ""))[4],
        }
        for a in clean_allies
    ]

    return {
        "build_focus": build_focus,  # "tank" | "dps" | "balanced"
        "focus_badge": focus_badge,
        "focus_reason": focus_reason,
        "allies": allies_detailed,
        "team_stats": {
            "tank": ally_tank + (my_prof[0] if hero_id else 0),
            "dps": ally_dps + (my_prof[1] if hero_id else 0),
            "aoe": ally_aoe + (my_prof[2] if hero_id else 0),
            "support": ally_sup + (my_prof[3] if hero_id else 0),
        },
        "recommended_picks": recommended_picks,
    }


def advise_next_skill(
    db: GameDatabase,
    hero_id: str | None,
    skill_levels: list[int],
    build_focus: str = "balanced",
    skill_point_ready: bool = False,
) -> dict[str, Any] | None:
    """Recommend the exact next Q/W/E/R ability to level up based on live HUD pips & draft focus."""
    if not hero_id or hero_id not in db.heroes:
        return None
    hero = db.heroes[hero_id]
    abilities = hero.get("abilities") or []
    if len(abilities) < 4:
        return None

    levels = list(skill_levels[:4]) if len(skill_levels) >= 4 else [0, 0, 0, 0]
    total_pts = sum(levels)
    key_to_idx = {"Q": 0, "W": 1, "E": 2, "R": 3}

    plan = HERO_SKILL_PLANS.get(hero_id)
    if plan:
        max_order = list(plan.get(build_focus) or plan.get("balanced") or ["Q", "W", "E"])
        one_pt_early = list(plan.get("one_point_early") or ["Q", "W", "E"])
        reasons = plan.get("reasons") or {}
    else:
        max_order = ["Q", "W", "E"]
        one_pt_early = ["Q", "W", "E"]
        reasons = {
            "Q": "Основная способность для зачистки волн",
            "W": "Усиливает темп и урон в PvE",
            "E": "Ключевая пассивка/поддержка на скейл",
            "R": "Ультимейт — качай сразу, как открывается",
        }

    # Check if all 4 core spells are already maxed (4/4/4/3 = 15)
    ab_status = []
    for i, ab in enumerate(abilities[:4]):
        mx = int(ab.get("max_level") or (3 if i == 3 else 4))
        ab_status.append(
            {
                "id": ab["id"],
                "key": ab.get("key") or ("Q", "W", "E", "R")[i],
                "name_ru": ab.get("name_ru") or ab["id"],
                "cdn_image": ab.get("cdn_image"),
                "rank": min(mx, levels[i]),
                "max": mx,
            }
        )

    all_maxed = all(s["rank"] >= s["max"] for s in ab_status)
    if all_maxed:
        return {
            "all_maxed": True,
            "skill_point_ready": skill_point_ready,
            "next_key": None,
            "next_ability": None,
            "reason": "Все 4 основные способности уже на максимуме — бери таланты или плюсы к статам.",
            "order_summary": f"R > {' > '.join(max_order)}",
            "abilities": ab_status,
            "hero_level_est": max(15, total_pts),
        }

    # Pick next skill obeying Dota 2 unlock rules:
    # - Ultimate R: rank 0->1 at total_pts >= 5 (Lv 6), rank 1->2 at >= 11 (Lv 12), rank 2->3 at >= 14
    # - Basic Q/W/E: max rank at level L is ceil(L/2) -> approximate max allowed rank = min(4, (total_pts + 2) // 2)
    next_level = total_pts + 1
    r_rank = ab_status[3]["rank"]
    r_allowed = (r_rank == 0 and next_level >= 6) or (r_rank == 1 and next_level >= 12) or (r_rank == 2 and next_level >= 15)
    basic_cap = min(4, (next_level + 1) // 2)

    chosen_key: str | None = None
    if r_allowed and r_rank < ab_status[3]["max"]:
        chosen_key = "R"
    else:
        # Early value points: take 1 point in each listed early skill before maxing
        if next_level <= 4:
            for k in one_pt_early:
                idx = key_to_idx[k]
                if ab_status[idx]["rank"] == 0:
                    chosen_key = k
                    break
        # Otherwise follow max_order obeying basic_cap
        if not chosen_key:
            for k in max_order:
                idx = key_to_idx[k]
                if ab_status[idx]["rank"] < min(ab_status[idx]["max"], basic_cap):
                    chosen_key = k
                    break
        # Fallback: any non-maxed basic skill, then R
        if not chosen_key:
            for k in max_order + ["R"]:
                idx = key_to_idx[k]
                if ab_status[idx]["rank"] < ab_status[idx]["max"]:
                    chosen_key = k
                    break

    chosen_ab = ab_status[key_to_idx[chosen_key]] if chosen_key else ab_status[0]
    chosen_key = chosen_ab["key"]
    next_rank = min(chosen_ab["max"], chosen_ab["rank"] + 1)

    return {
        "all_maxed": False,
        "skill_point_ready": skill_point_ready,
        "next_key": chosen_key,
        "next_rank": next_rank,
        "next_ability": chosen_ab,
        "reason": reasons.get(chosen_key, "Лучший прирост силы на текущем уровне."),
        "order_summary": f"R > {' > '.join(max_order)}",
        "abilities": ab_status,
        "hero_level_est": max(1, total_pts + (1 if skill_point_ready else 0)),
    }
