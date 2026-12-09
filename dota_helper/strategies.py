"""Build strategy generator grounded strictly in each hero's official Dark Carnival item/souvenir pools."""

from __future__ import annotations

from typing import Any

from .recipes import GameDatabase

# Keyword buckets used to classify Antiques, items, and souvenirs into archetypes
ARCHETYPES: list[dict[str, Any]] = [
    {
        "id": "spell_cdr",
        "name_ru": "Маг-прокаст и КДР (Spell & Cooldown)",
        "name_en": "Spell Caster & Cooldown Reduction",
        "summary_ru": "Максимизируем урон со способностей, перезарядку (Spell Prism + Octarine Core), дальность и мана-сустейн для быстрой зачистки комнат.",
        "priorities": [
            "Снижение перезарядки (Spell Prism + Octarine Core стакаются!)",
            "Усиление заклинаний (Timeless Relic, Trident, Kaya-сборки, Wand of the Brine)",
            "Дальность и АоЕ (Telescope, Aether Lens, классовые аугменты на урон/радиус/КД)",
        ],
        "antiques": [
            "item_dc_spell_prism",
            "item_dc_timeless_relic",
            "item_dc_trident",
            "item_wand_of_the_brine",
            "item_dc_telescope",
            "item_dc_devils_will",
            "item_dc_khanda",
            "item_dc_force_boots",
        ],
        "items": [
            "item_octarine_core",
            "item_ultimate_scepter",
            "item_aghanims_shard",
            "item_wind_waker",
            "item_yasha_and_kaya",
            "item_kaya_and_sange",
            "item_bloodstone",
            "item_shivas_guard",
            "item_ethereal_blade",
            "item_crellas_crozier",
            "item_gungir",
            "item_refresher",
        ],
        "souvenir_keywords": [
            "arcane", "spell", "frost", "lightning", "overload", "nova", "supernova",
            "prism", "wisp", "mine", "turret", "death_ward", "conifer", "crystal",
            "flame", "meteor", "flux", "storm", "chaotic", "eye", "bolt", "coil", "mana",
        ],
    },
    {
        "id": "phys_dps",
        "name_ru": "Физ. ДПС / Скорость атаки и Криты",
        "name_en": "Physical Carry & Attack Speed",
        "summary_ru": "Разгоняем урон с руки, скорость атаки, криты, сплеш/молнии и вампиризм — идеально для быстрого сноса боссов и элиток.",
        "priorities": [
            "Урон, скорость атаки и проки при атаке (Ballista, Treads of Ermacor, Mjollnir, Daedalus)",
            "Срез брони и вампиризм (Watcher's Gaze, Stygian Desolator, Paladin Sword, Satanic)",
            "Сувениры на доп. атаки, сплеш и криты (Slyrak's Heart, Moon Glaive, Gatling Core, Blade Dance)",
        ],
        "antiques": [
            "item_dc_ballista",
            "item_dc_paladin_sword",
            "item_treads_of_ermacor",
            "item_watchers_gaze",
            "item_dc_elven_tunic",
            "item_dc_penta_edged_sword",
            "item_dc_princes_knife",
            "item_slippers_of_the_abyss",
            "item_dc_khanda",
            "item_dc_trident",
        ],
        "items": [
            "item_hydras_breath",
            "item_mjollnir",
            "item_greater_crit",
            "item_butterfly",
            "item_satanic",
            "item_bloodthorn",
            "item_hurricane_pike",
            "item_skadi",
            "item_manta",
            "item_monkey_king_bar",
            "item_assault",
        ],
        "souvenir_keywords": [
            "eldwurm", "slyrak", "moon_glaive", "blade_dance", "gatling", "side_gunner",
            "kazurai", "seed_repeater", "squirrel_scope", "lightning_hands", "mark",
            "fletchette", "gunner", "strygwyr", "raptor", "sinew", "crit", "attack", "arrow",
        ],
    },
    {
        "id": "tank_brawler",
        "name_ru": "Жирный Фронтлайн (Много HP + Броня + Вампиризм)",
        "name_en": "High-HP Tank & Sustain Brawler",
        "summary_ru": "Набираем 4000+ HP, 30+ брони, уклонение и мощный вампиризм (Giant's Ring, Ristul's Devotion, Assault, Satanic, Slippers of the Abyss), чтобы спокойно жить на всех боссах и наносить урон в упор.",
        "priorities": [
            "Сначала HP, броня и вампиризм (Ristul's Devotion / Vladmir's, Giant's Ring, Satanic, Assault Cuirass)",
            "Добираем ещё жир и уклонение (Slippers of the Abyss, Treads of Ermacor, Minotaur Horn, Heart, Havoc Hammer)",
            "Никакой бумаги вроде раннего Desolator / Watcher's Gaze / Spell Prism до набора 3000+ HP!",
        ],
        "antiques": [
            "item_dc_giants_ring",
            "item_slippers_of_the_abyss",
            "item_dc_minotaur_horn",
            "item_dc_paladin_sword",
            "item_treads_of_ermacor",
            "item_dc_havoc_hammer",
            "item_dc_force_boots",
            "item_dc_trickster_cloak",
        ],
        "items": [
            "item_ristuls_devotion",
            "item_assault",
            "item_satanic",
            "item_berserkers_sabatons",
            "item_crimson_guard",
            "item_shivas_guard",
            "item_sange_and_yasha",
            "item_skadi",
            "item_consecrated_wraps",
            "item_guardian_greaves",
            "item_bloodstone",
            "item_pipe",
        ],
        "souvenir_keywords": [
            "stormcrafter", "strygwyr", "phoenix", "ash", "armor", "shield", "bubble",
            "oyo", "gummy", "vitamin", "trample", "heart", "tank", "counter", "revenge", "tether",
        ],
    },
    {
        "id": "utility_greed",
        "name_ru": "Утилити / Саммоны и Экономика",
        "name_en": "Summons, Utility & Economy",
        "summary_ru": "Ставка на сильных саммонов (Book of the Dead), мобильность, командные ауры и экономические сувениры ради раннего перефарма.",
        "priorities": [
            "Саммоны и командная поддержка (Book of the Dead / Necronomicon 4, Guardian Greaves, Caduceus)",
            "Мобильность и сейв команды (Force Boots, Trickster Cloak, Mistwoods Striders, Wind Waker)",
            "Экономические сувениры на старте (Shopkeeper's Favor, Goblin's Greed, Aggron's Lucky Tibia)",
        ],
        "antiques": [
            "item_necronomicon_4",
            "item_dc_force_boots",
            "item_dc_trickster_cloak",
            "item_dc_spell_prism",
            "item_dc_telescope",
        ],
        "items": [
            "item_guardian_greaves",
            "item_caduceus",
            "item_wind_waker",
            "item_ultimate_scepter",
            "item_aghanims_shard",
            "item_octarine_core",
            "item_vladmir",
            "item_solar_crest",
            "item_glimmer_cape",
            "item_pipe",
        ],
        "souvenir_keywords": [
            "shopkeeper", "goblin", "greed", "aggron", "tibia", "unicycle", "tether",
            "clasureme", "net", "ward", "turret", "raptor", "wisp", "double_bubble", "favor",
        ],
    },
]


# Proven high-HP PvE 6-slot cores for ALL 29 heroes (100% verified against each hero's official pool!
# Grounded in Harlequin/Puppet King web meta: high HP + armor/evasion + lifesteal/spell-lifesteal + 1 endgame boot, zero BKB/Blink!)
CURATED_PVE_CORES: dict[str, list[str]] = {
    # --- Frontline STR Tanks & Bruisers ---
    "legion_commander": [
        "item_ristuls_devotion",      # 3800g Vladmir's -> +10 armor + 20% phys & 18% spell lifesteal team aura
        "item_dc_giants_ring",        # +40 STR (+880 HP) + free pathing over waves/Cogliacci + STR burn
        "item_assault",               # +15 armor aura + 60 AS + -5 enemy armor
        "item_slippers_of_the_abyss", # Endgame boots: +65 MS + 25% lifesteal + 20% evasion + phased +110 AS
        "item_satanic",               # +550 HP + 25% lifesteal + 175% Unholy Rage full-HP button
        "item_dc_spell_prism",        # 6th slot (ONLY after 4500+ HP core!): 20% CDR for Q barrier, W heal & R Domain Expansion (68.4% Immortal WR!)
    ],
    "axe": [
        "item_dc_giants_ring",        # +880 HP + walk inside dense waves while spinning
        "item_ristuls_devotion",      # +10 armor + phys & spell lifesteal aura
        "item_treads_of_ermacor",     # Endgame boots from Vambrace: +935 HP on STR + 70 MS!
        "item_shivas_guard",          # +17 armor + +60 AoE radius + AoE slow
        "item_crimson_guard",         # Max-HP scaling team damage block
        "item_dc_havoc_hammer",       # +770 HP + +60 AoE radius + pulls waves into Call/Helix
    ],
    "kunkka": [
        "item_ristuls_devotion",      # Early team armor + lifesteal + spell lifesteal
        "item_dc_giants_ring",        # +880 HP + free pathing
        "item_treads_of_ermacor",     # +935 HP boots from early Vambrace (NGA 63.3% Immortal Tank/CDR Kunkka!)
        "item_shivas_guard",          # +17 armor + +60 AoE for Torrent & Ghostship
        "item_dc_spell_prism",        # +330 HP + 20% CDR for perma 40% DR Boat + Torrent storm
        "item_octarine_core",         # +450 HP + stacking 20% CDR
    ],
    "mars": [
        "item_ristuls_devotion",
        "item_dc_giants_ring",
        "item_treads_of_ermacor",     # +935 HP boots from early Vambrace
        "item_assault",
        "item_satanic",
        "item_shivas_guard",          # +17 armor + +60 AoE for Spear/Rebuke/Arena
    ],
    "shredder": [
        "item_dc_giants_ring",        # +880 HP + free pathing through swarms
        "item_shivas_guard",          # +17 armor + +60 AoE
        "item_bloodstone",            # +625 HP + 20%->70% Spell Lifesteal
        "item_dc_force_boots",        # +115 MS + dispel + cast range (dodges Cogliacci!)
        "item_octarine_core",         # +450 HP + 20% CDR
        "item_dc_spell_prism",        # +330 HP + stacking 20% CDR
    ],
    "spirit_breaker": [
        "item_ristuls_devotion",
        "item_dc_giants_ring",
        "item_slippers_of_the_abyss", # Huge MS directly scales Greater Bash damage!
        "item_assault",
        "item_dc_minotaur_horn",      # +790 HP + +25 MS + Stampede
        "item_dc_paladin_sword",      # +440 HP + 20% lifesteal + 10% spell lifesteal + heal amp
    ],
    "largo": [
        "item_ristuls_devotion",      # Team sustain aura
        "item_dc_giants_ring",        # +40 STR (+880 HP + scales Frogling Flippers!)
        "item_guardian_greaves",      # Boots + team heal + dispel + armor
        "item_shivas_guard",          # +17 armor + +60 AoE
        "item_octarine_core",         # +450 HP + 20% CDR
        "item_dc_spell_prism",        # +330 HP + stacking 20% CDR
    ],
    "dark_seer": [
        "item_dc_giants_ring",        # +880 HP + free pathing while Ion Shell burns waves
        "item_ristuls_devotion",      # Team armor + 18% spell lifesteal aura
        "item_shivas_guard",          # +17 armor + +60 AoE for Vacuum/Shell
        "item_bloodstone",            # +625 HP + huge Ion Shell spell lifesteal
        "item_dc_force_boots",        # +115 MS + dispel
        "item_dc_spell_prism",        # Stacking CDR for perma Surge + Vacuum
    ],
    # --- Melee Carry / Bruisers ---
    "ursa": [
        "item_ristuls_devotion",
        "item_satanic",
        "item_dc_giants_ring",        # +880 HP + free pathing onto bosses
        "item_slippers_of_the_abyss",
        "item_dc_paladin_sword",
        "item_skadi",                 # +704 HP + boss slow
    ],
    "troll_warlord": [
        "item_ristuls_devotion",
        "item_satanic",
        "item_dc_giants_ring",
        "item_slippers_of_the_abyss",
        "item_skadi",
        "item_dc_paladin_sword",
    ],
    "marci": [
        "item_ristuls_devotion",
        "item_satanic",
        "item_dc_giants_ring",        # Universal hero -> huge HP + attack damage from +40 STR
        "item_slippers_of_the_abyss",
        "item_dc_paladin_sword",
        "item_dc_minotaur_horn",
    ],
    "kez": [
        "item_ristuls_devotion",
        "item_satanic",
        "item_slippers_of_the_abyss",
        "item_skadi",
        "item_dc_paladin_sword",
        "item_greater_crit",          # Huge Echo Slash crits
    ],
    "void_spirit": [
        "item_treads_of_ermacor",     # NGA N5/N6 Survival-CDR ceiling: +935 HP / huge Universal stats boots!
        "item_dc_trident",            # +30 all stats + 30% status resist & heal amp (no Aghs trap!)
        "item_bloodstone",            # +625 HP + spell lifesteal
        "item_dc_spell_prism",        # +330 HP + 20% CDR (<5s Dissimilate invulnerability loop!)
        "item_octarine_core",         # +450 HP + stacking 20% CDR
        "item_wind_waker",            # 2.5s invulnerability save vs Cogliacci
    ],
    # --- S-Tier & A-Tier Ranged Carries / Hybrids ---
    "hoodwink": [
        "item_dc_force_boots",        # +115 MS + dispel + cast range (insane kiting with Scurry + Conifer Caltrops!)
        "item_hydras_breath",         # +330 HP + 2.5% Max HP/sec boss poison + 3x split shot!
        "item_dc_ballista",           # +400 attack range + True Strike + stats
        "item_dc_spell_prism",        # +330 HP + 20% CDR
        "item_octarine_core",         # +450 HP + stacking 20% CDR
        "item_wind_waker",            # 2.5s invulnerable cyclone save vs Cogliacci + MS!
    ],
    "gyrocopter": [
        "item_satanic",               # Instant full HP on Flak Cannon!
        "item_slippers_of_the_abyss", # Boots + 25% lifesteal + 20% evasion + 110 AS
        "item_hydras_breath",         # +330 HP + 2.5% Max HP/sec boss melt + split shot
        "item_skadi",                 # +704 HP + slow
        "item_greater_crit",          # Flak Cannon crits
        "item_dc_ballista",           # +400 range + True Strike + stats
    ],
    "muerta": [
        "item_bloodstone",            # +625 HP + 20%->70% spell lifesteal during Pierce the Veil!
        "item_slippers_of_the_abyss", # Boots + evasion + AS
        "item_hydras_breath",         # +330 HP + 2.5% Max HP/sec poison + split shot
        "item_dc_ballista",           # +400 range + True Strike
        "item_greater_crit",          # Huge Pierce the Veil magic crits
        "item_mjollnir",              # Gunslinger lightning procs
    ],
    "lina": [
        "item_satanic",               # +550 HP + instant full heal with Fiery Soul AS
        "item_slippers_of_the_abyss",
        "item_hydras_breath",         # +330 HP + 2.5% Max HP/sec + split shot
        "item_dc_ballista",
        "item_greater_crit",
        "item_bloodstone",            # +625 HP + spell lifesteal on spells & Slow Burn
    ],
    "sniper": [
        "item_satanic",
        "item_treads_of_ermacor",     # +935 HP boots on STR (or +30 AGI)
        "item_hydras_breath",         # +330 HP + 2.5% Max HP/sec + split shot
        "item_dc_ballista",           # +400 range + knockback + True Strike
        "item_skadi",                 # +704 HP + boss slow
        "item_greater_crit",
    ],
    "arc_warden": [
        "item_satanic",
        "item_treads_of_ermacor",     # Huge Universal stats + HP boots
        "item_hydras_breath",         # Clone also applies 2.5% Max HP/sec + split shot!
        "item_skadi",
        "item_dc_ballista",
        "item_mjollnir",
    ],
    "windrunner": [
        "item_satanic",
        "item_slippers_of_the_abyss",
        "item_hydras_breath",         # Focus Fire + 2.5% Max HP/sec shreds Puppet King bosses!
        "item_skadi",
        "item_dc_ballista",
        "item_mjollnir",
    ],
    "mirana": [
        "item_satanic",
        "item_slippers_of_the_abyss",
        "item_hydras_breath",
        "item_dc_trident",            # +30 all stats + 30% status resist + heal amp
        "item_dc_ballista",
        "item_greater_crit",
    ],
    "snapfire": [
        "item_dc_giants_ring",        # +880 HP + huge Universal damage
        "item_satanic",               # Instant full heal with Lil' Shredder
        "item_slippers_of_the_abyss",
        "item_hydras_breath",
        "item_greater_crit",
        "item_dc_spell_prism",
    ],
    # --- AoE Spell Casters & Supports ---
    "crystal_maiden": [
        "item_bloodstone",            # +625 HP + 70% spell lifesteal during Freezing Field!
        "item_shivas_guard",          # +17 armor + +60 AoE
        "item_dc_force_boots",        # +115 MS + dispel + cast range
        "item_octarine_core",         # +450 HP + 20% CDR
        "item_dc_spell_prism",        # +330 HP + stacking 20% CDR
        "item_dc_timeless_relic",     # +225 HP + 15% spell amp + debuff amp
    ],
    "venomancer": [
        "item_dc_giants_ring",        # +880 HP + free pathing
        "item_bloodstone",            # +625 HP + permanent DoT spell lifesteal
        "item_shivas_guard",          # +17 armor + +60 AoE
        "item_dc_force_boots",        # +115 MS + dispel
        "item_octarine_core",
        "item_dc_spell_prism",
    ],
    "invoker": [
        "item_bloodstone",
        "item_shivas_guard",
        "item_dc_force_boots",
        "item_octarine_core",
        "item_dc_spell_prism",
        "item_dc_timeless_relic",
    ],
    "techies": [
        "item_dc_force_boots",          # +115 MS + dispel + cast range (safe kiting while dropping mines!)
        "item_dc_giants_ring",          # +880 HP + walk over waves dropping mines
        "item_bloodstone",              # +625 HP + mine spell lifesteal
        "item_shivas_guard",            # +17 armor + +60 AoE
        "item_octarine_core",           # +450 HP + 20% CDR
        "item_dc_spell_prism",          # +330 HP + stacking 20% CDR
    ],
    "dazzle": [
        "item_guardian_greaves",
        "item_dc_trickster_cloak",    # +10 armor + 25% MR + 550 barrier
        "item_necronomicon_4",        # +770 HP + 4 tanking summons
        "item_octarine_core",
        "item_dc_spell_prism",
        "item_wind_waker",
    ],
    "keeper_of_the_light": [
        "item_ristuls_devotion",      # Team armor + lifesteal + spell lifesteal
        "item_dc_force_boots",
        "item_bloodstone",
        "item_shivas_guard",
        "item_octarine_core",
        "item_dc_spell_prism",
    ],
    "oracle": [
        "item_guardian_greaves",
        "item_dc_trickster_cloak",
        "item_bloodstone",
        "item_shivas_guard",
        "item_octarine_core",
        "item_dc_spell_prism",
    ],
}

# Universal S-Tier & A-Tier Souvenirs proven in EN + CN (NGA/Bilibili 1.8M-match N5/N6) meta (exact DB IDs!)
# Tuple: (bonus_score, concise_ru_tag)
UNIVERSAL_META_SOUVENIRS: dict[str, tuple[int, str]] = {
    "item_dark_carnival_relic_shopkeepers_favor": (42, "S+ экономика: 2 бесплатных реролла в каждой лавке без роста цены!"),
    "item_dark_carnival_relic_aggrons_lucky_tibia": (40, "S+ N5-мета: 25% шанс мгновенно откатить любой скилл!"),
    "item_dark_carnival_relic_riftshadow_crystal": (40, "S+ имба: клон со всеми твоими предметами и сувенирами!"),
    "item_dark_carnival_relic_nishai_totem": (38, "S+ N5-мета (NGA): стан в 350 AoE с каждого каста + трупы отлетают и станят волну!"),
    "item_dark_carnival_relic_goblins_greed": (36, "S+ экономика: каждый убитый крип сыплет золото — огромный перефарм!"),
    "item_dark_carnival_relic_veil_of_avernus": (36, "S+ N5-выживание: 20% макс. HP в щит от всего урона + сильный диспел каждые 22с!"),
    "item_dark_carnival_relic_caustic_finale": (36, "S+ N5-клир (NGA): враги под дебаффом взрываются при смерти — стирает комнаты!"),
    "item_dark_carnival_relic_supernova": (34, "S-тир сейв: воскрешение после смерти (как второй Аегис)!"),
    "item_dark_carnival_relic_jaw_of_the_vile": (34, "S-тир выживание: 18% вампиризм + бесконечный стак макс. HP за убийства!"),
    "item_dark_carnival_relic_curiosity": (34, "S-тир скейл: бесконечный стак AoE, урона и длительности с каждого Капитана!"),
    "item_dark_carnival_relic_strygwyrs_tooth": (30, "S-тир сустейн: хилит 1% макс. HP за каждое убийство + авто Blood Rite!"),
    "item_dark_carnival_relic_unicycle": (28, "S-тир кайт: постоянная мобильность на боссе Кольяччи (можно бить и кастить)!"),
    "item_dark_carnival_relic_clasureme_cloak": (28, "S-тир сейв: 20% шанс на 1.5с неуязвимости и 1000 MS при ударе!"),
    "item_dark_carnival_relic_whirling_death": (28, "А+ N5-клир (NGA): чистый AoE-урон и срез атрибутов с каждого каста!"),
    "item_dark_carnival_relic_frostbite_skull": (28, "А+ N5-контроль: стакающийся слоу и маг-урон со всех скиллов!"),
    "item_dark_carnival_relic_kraken_shell": (26, "А-тир танк: блок урона + сильный диспел каждые 600 урона + стаки с капитанов!"),
    "item_dark_carnival_relic_bristleback": (26, "А-тир танк: –25% урона со спины и автоматические иглы!"),
    "item_dark_carnival_relic_trample_hooves": (26, "А-тир клир: постоянный AoE-урон вокруг тебя просто при беге!"),
    "item_dark_carnival_relic_old_pebble": (24, "А-тир скейл: навсегда +1 броня, +20 урона и +4 MS после каждого зала!"),
    "item_dark_carnival_relic_stormcrafters_armor": (24, "А-тир анти-бёрст: отталкивает врагов и даёт неуязвимость при сильном ударе!"),
    "item_dark_carnival_relic_fatal_bonds": (26, "А+ АоЕ: связывает врагов и переносит урон по всей волне!"),
    "item_dark_carnival_relic_eldwurms_heart": (24, "А-тир сплеш: форма дракона с дальностью и АоЕ-сплешем!"),
    "item_dark_carnival_relic_moon_glaive": (24, "А-тир зачистка: 3 отскока атак по всей волне!"),
    "item_dark_carnival_relic_side_gunner": (22, "А-тир ДПС: авто-турель стреляет твоими атаками каждые 1.5с!"),
    "item_dark_carnival_relic_dark_rift_scythe": (22, "А-тир клив: растущий клив за каждое убийство!"),
    "item_dark_carnival_relic_counter_helix": (22, "А-тир АоЕ: чистый урон крутилкой каждые 5 ударов!"),
    "item_dark_carnival_relic_gorgons_gem": (24, "А-тир мана-щит: весь урон уходит в ману + отхил маны со скиллов!"),
}

# Hero-defining S+ Signature Souvenirs (pick #1 and stack ALL augments on it!)
HERO_S_TIER_SOUVENIRS: dict[str, list[str]] = {
    "legion_commander": [
        "item_dark_carnival_relic_commanders_warhorn",
        "item_dark_carnival_relic_stonehall_gauntlet",
        "item_dark_carnival_relic_bronze_legion_emblem",
        "item_dark_carnival_relic_pyrebrand",
    ],
    "hoodwink": [
        "item_dark_carnival_relic_conifer_caltrops",
        "item_dark_carnival_relic_bandits_net",
        "item_dark_carnival_relic_seed_repeater",
        "item_dark_carnival_relic_squirrel_scope",
    ],
    "kunkka": [
        "item_dark_carnival_relic_captains_wheel",
        "item_dark_carnival_relic_claddish_cutlass",
        "item_dark_carnival_relic_tiny_boat",
        "item_dark_carnival_relic_sea_legs",
    ],
    "gyrocopter": [
        "item_dark_carnival_relic_rocket_rig",      # NGA T0 Magic Gyro: Rocket Barrage on allies/ground!
        "item_dark_carnival_relic_wingmans_badge",  # Lv1 Call Down + wingmen airstrikes!
        "item_dark_carnival_relic_aviators_radio",  # Homing Missile triggers Call Down!
        "item_dark_carnival_relic_napalm_array",
    ],
    "axe": [
        "item_dark_carnival_relic_raging_rotor",
        "item_dark_carnival_relic_red_mist_war_drum",
        "item_dark_carnival_relic_executioners_whetstone",
    ],
    "largo": [
        "item_dark_carnival_relic_bottomless_gullet",
        "item_dark_carnival_relic_stomping_metronome",
        "item_dark_carnival_relic_frogling_flippers",
    ],
    "crystal_maiden": [
        "item_dark_carnival_relic_arctic_coat",
        "item_dark_carnival_relic_curiosity",       # Reddit/NGA S+ Curiosity stacking on CM!
        "item_dark_carnival_relic_frosty_locket",
        "item_dark_carnival_relic_gorgons_gem",
    ],
    "dark_seer": [
        "item_dark_carnival_relic_damathryx_belt",
        "item_dark_carnival_relic_pocket_mirror",
        "item_dark_carnival_relic_ishkafels_kaleidoscope",
    ],
    "muerta": [
        "item_dark_carnival_relic_deadeye_flintlocks",
        "item_dark_carnival_relic_veilwalkers_shroud",
        "item_dark_carnival_relic_revenant_charm",
    ],
    "lina": [
        "item_dark_carnival_relic_smoldering_soul",
        "item_dark_carnival_relic_eldwurms_heart",  # Bilibili/NGA Dragon+Glaive boss one-shot!
        "item_dark_carnival_relic_splintered_bolt",
        "item_dark_carnival_relic_brightest_core",
    ],
    "sniper": [
        "item_dark_carnival_relic_drum_magazine",
        "item_dark_carnival_relic_sawed_off_barrel",
        "item_dark_carnival_relic_training_scope",
    ],
    "shredder": [
        "item_dark_carnival_relic_barbed_plate",
        "item_dark_carnival_relic_warped_saw",
        "item_dark_carnival_relic_whirlwind_rig",
    ],
    "ursa": [
        "item_dark_carnival_relic_rampage_paws",
        "item_dark_carnival_relic_sharp_shredders",
        "item_dark_carnival_relic_dirty_claws",
    ],
    "troll_warlord": [
        "item_dark_carnival_relic_hypnotic_salts",
        "item_dark_carnival_relic_rage_band",
        "item_dark_carnival_relic_berserkers_kit",
    ],
    "mars": [
        "item_dark_carnival_relic_legion_standard",
        "item_dark_carnival_relic_colosseum",
        "item_dark_carnival_relic_total_rebuke",
    ],
    "spirit_breaker": [
        "item_dark_carnival_relic_heavy_dice",
        "item_dark_carnival_relic_frenzied_whistle",
        "item_dark_carnival_relic_planeshifting_gauntlets",
    ],
    "marci": [
        "item_dark_carnival_relic_royal_escort_sash",
        "item_dark_carnival_relic_tempest_wraps",
        "item_dark_carnival_relic_springstep_boots",
    ],
    "kez": [
        "item_dark_carnival_relic_adepts_talon",
        "item_dark_carnival_relic_kraws_old_faithful",
        "item_dark_carnival_relic_shadowhawks_charm",
    ],
    "arc_warden": [
        "item_dark_carnival_relic_attunement_core",
        "item_dark_carnival_relic_double_bubble",
        "item_dark_carnival_relic_blastfire_wraith",
    ],
    "invoker": [
        "item_dark_carnival_relic_aggrons_lucky_tibia",
        "item_dark_carnival_relic_meteoric_lodestone",
        "item_dark_carnival_relic_emberfall_gauntlets",
    ],
    "venomancer": [
        "item_dark_carnival_relic_fatal_bonds",     # NGA/Bilibili T0 Venomancer Fatal Bonds chain-clear!
        "item_dark_carnival_relic_spiteblood_gland",
        "item_dark_carnival_relic_miasma_fang",
        "item_dark_carnival_relic_nesting_urn",
    ],
    "techies": [
        "item_dark_carnival_relic_bombastic_ordnance",
        "item_dark_carnival_relic_cluster_charge",
        "item_dark_carnival_relic_spare_coil",
    ],
    "void_spirit": [
        "item_dark_carnival_relic_nishai_totem",    # NGA N5 Void Spirit: universal stun-clear > physical exclusives!
        "item_dark_carnival_relic_veil_of_avernus",
        "item_dark_carnival_relic_caustic_finale",
        "item_dark_carnival_relic_rift_aid_kit",
    ],
    "snapfire": [
        "item_dark_carnival_relic_spread_shooter",
        "item_dark_carnival_relic_autocannon",
        "item_dark_carnival_relic_dragon_shells",
    ],
    "windrunner": [
        "item_dark_carnival_relic_scattering_prism",
        "item_dark_carnival_relic_bladed_fletchettes",
        "item_dark_carnival_relic_behemoths_sinew",
    ],
    "mirana": [
        "item_dark_carnival_relic_sunburst_quiver",
        "item_dark_carnival_relic_moonstrider_saddle",
        "item_dark_carnival_relic_starcallers_sight",
    ],
    "dazzle": [
        "item_dark_carnival_relic_dezun_charm",
        "item_dark_carnival_relic_nothl_sigil",
        "item_dark_carnival_relic_gravediggers_cloak",
    ],
    "keeper_of_the_light": [
        "item_dark_carnival_relic_wizards_staff",
        "item_dark_carnival_relic_prayer_beads",
        "item_dark_carnival_relic_sanctified_shroud",
    ],
    "oracle": [
        "item_dark_carnival_relic_pyromancers_flint",
        "item_dark_carnival_relic_fatespinners_threads",
        "item_dark_carnival_relic_false_prophets_manuscripts",
    ],
}

# Dynamic Souvenir -> Core Item Synergies (100% live-craftable items only!)
SOUVENIR_BUILD_SYNERGIES: dict[str, list[str]] = {
    # Legion Commander: keep 5 fat survival slots, pivot 6th slot cleanly!
    "item_dark_carnival_relic_commanders_warhorn": ["item_dc_spell_prism"],
    "item_dark_carnival_relic_pyrebrand": ["item_dc_paladin_sword"],   # +15% heal/regen amp boosts Pyrebrand HP-regen burn!
    "item_dark_carnival_relic_bronze_legion_emblem": ["item_dc_havoc_hammer"],  # +60 AoE radius + +770 HP for Overwhelming Odds!
    "item_dark_carnival_relic_stonehall_gauntlet": ["item_dc_paladin_sword"],
    # Kunkka: Captain's Wheel/Tiny Boat stays CDR Tank; Claddish Cutlass pivots into Satanic + Assault!
    "item_dark_carnival_relic_captains_wheel": ["item_dc_spell_prism", "item_octarine_core"],
    "item_dark_carnival_relic_tiny_boat": ["item_dc_spell_prism", "item_octarine_core"],
    "item_dark_carnival_relic_claddish_cutlass": ["item_satanic", "item_assault"],
    # Gyrocopter NGA T0 Magic/Detached-Spell Pivot!
    "item_dark_carnival_relic_rocket_rig": ["item_dc_spell_prism", "item_octarine_core", "item_shivas_guard", "item_kaya_and_sange"],
    "item_dark_carnival_relic_wingmans_badge": ["item_dc_spell_prism", "item_octarine_core", "item_shivas_guard"],
    "item_dark_carnival_relic_aviators_radio": ["item_dc_spell_prism", "item_octarine_core"],
    # Hoodwink signature souvenirs -> live Antiques!
    "item_dark_carnival_relic_conifer_caltrops": ["item_dc_force_boots", "item_dc_spell_prism", "item_octarine_core"],
    "item_dark_carnival_relic_bandits_net": ["item_dc_spell_prism", "item_octarine_core"],
    "item_dark_carnival_relic_squirrel_scope": ["item_dc_timeless_relic", "item_dc_spell_prism"],
    # Aggron's Lucky Tibia -> CDR multiplies 25% refresh loops!
    "item_dark_carnival_relic_aggrons_lucky_tibia": ["item_dc_spell_prism", "item_octarine_core"],
}


def get_strategies_for_hero(db: GameDatabase, hero_id: str) -> list[dict[str, Any]]:
    """Build 3-4 tailored, pool-valid strategies for a specific Dark Carnival hero."""
    hero = db.heroes.get(hero_id)
    if not hero:
        return []

    pool_antiques = set(hero.get("pool_antiques", []))
    pool_items = set(hero.get("pool_items", []))
    pool_souvenirs = list(hero.get("pool_souvenirs", []))
    pool_flex = list(hero.get("pool_flex_souvenirs", []))
    all_souvenirs = pool_souvenirs + [s for s in pool_flex if s not in pool_souvenirs]
    attr = hero.get("attribute", "all")

    strategies: list[dict[str, Any]] = []

    for arch in ARCHETYPES:
        matched_antiques = [a for a in arch["antiques"] if a in pool_antiques]
        matched_items = [i for i in arch["items"] if i in pool_items]

        # Score souvenir relevance by keyword match + prefer hero's primary pool
        scored_souvs: list[tuple[int, str]] = []
        for sid in all_souvenirs:
            score = 2 if sid in pool_souvenirs else 1
            low = sid.lower()
            s_obj = db.souvenirs.get(sid, {})
            desc = (s_obj.get("description_en", "") + " " + s_obj.get("name_en", "")).lower()
            hits = sum(1 for kw in arch["souvenir_keywords"] if kw in low or kw in desc)
            if hits > 0:
                scored_souvs.append((score + hits * 3, sid))
        scored_souvs.sort(key=lambda x: (-x[0], x[1]))
        matched_souvenirs = [sid for _, sid in scored_souvs[:6]]

        # Compute fit score so the best archetypes for this hero appear first (STR heroes strongly favor High-HP tank)
        fit = len(matched_antiques) * 3 + len(matched_items)
        if arch["id"] == "spell_cdr" and attr == "int":
            fit += 8
        elif arch["id"] == "phys_dps" and attr == "agi":
            fit += 8
        elif arch["id"] == "tank_brawler" and attr == "str":
            fit += 18
        elif arch["id"] == "tank_brawler" and hero_id in CURATED_PVE_CORES:
            fit += 14
        elif arch["id"] in ("phys_dps", "spell_cdr") and attr == "all":
            fit += 4

        if len(matched_antiques) == 0 and len(matched_items) < 3:
            continue

        # Build concise recommended wishlist (top 3-4 antiques + top 2 core items)
        rec_wishlist = matched_antiques[:4] + [i for i in matched_items[:2] if i not in matched_antiques]

        strategies.append(
            {
                "id": f"{hero_id}:{arch['id']}",
                "archetype": arch["id"],
                "fit_score": fit,
                "name_ru": arch["name_ru"],
                "name_en": arch["name_en"],
                "summary_ru": arch["summary_ru"],
                "priorities": arch["priorities"],
                "recommended_wishlist": rec_wishlist,
                "recommended_antiques": matched_antiques[:6],
                "recommended_items": matched_items[:6],
                "recommended_souvenirs": matched_souvenirs,
            }
        )

    strategies.sort(key=lambda s: -s["fit_score"])

    # Also synthesize a "Свой антикварный челлендж / Макс-Антиквариат" or Hero-Signature option if hero has unique antiques
    unique_antiques = [
        aid for aid in hero.get("pool_antiques", [])
        if len(db.items.get(aid, {}).get("heroes_pool", [])) <= 6
    ]
    if unique_antiques:
        sig_names = ", ".join(db.item_name(a) for a in unique_antiques[:3])
        extra_antiques = [a for a in hero.get("pool_antiques", []) if a not in unique_antiques][:2]
        strategies.insert(
            0,
            {
                "id": f"{hero_id}:signature",
                "archetype": "signature",
                "fit_score": 999,
                "name_ru": f"Сигнатурный билд ({sig_names})",
                "name_en": f"Hero Signature ({sig_names})",
                "summary_ru": f"Играем через уникальные для {hero['name_ru']} антикварные предметы ({sig_names}) и их синергию с родными сувенирами героя.",
                "priorities": [
                    f"Ключевой антиквариат героя: {sig_names}",
                    "Родные сувениры героя из основного пула + аугменты на главные скиллы",
                    "Добираем компоненты для сигнатурных рецептов на каждом магазине",
                ],
                "recommended_wishlist": (unique_antiques[:3] + extra_antiques)[:5],
                "recommended_antiques": (unique_antiques + extra_antiques)[:6],
                "recommended_items": hero.get("pool_items", [])[:5],
                "recommended_souvenirs": pool_souvenirs[:6],
            },
        )

    return strategies
