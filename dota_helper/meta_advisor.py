"""Strange Exchange (Странный обмен / 64 шестерёнки + 21 герой) meta-progression advisor.

Grounded in:
- Official Valve blessings.vdata_c (64 nodes, 146 total points, exact cost formula 20 + 2p Cogs)
- EN telemetry (esport.vision 87,600 N3 Jester runs) & r/DotA2 datamine (Luck = +9% on Casino/Reroll/Eldritch)
- RU community guides (escorenews, igromania, dota2.ru — Resources T4 + Oracle Sight Stone boost)
- CN hardcore NGA meta (bbs.nga.cn — N4–N6 Puppet King/Insanity '3 Cornerstones': Shop T8 + Fortune T8 + Discounts T8)
"""

from __future__ import annotations

import json
import threading
from pathlib import Path
from typing import Any

from .config import META_PROGRESS_PATH, USER_DATA_DIR
from .recipes import GameDatabase

# Global 2-phase priority order across all 64 nodes (respecting branch prerequisites).
# Early (1-46 pts): Power T4 -> Resources T4 -> Spells T4/T6 -> Resources T8 -> Spells T8 -> Power T6
# Endgame (47-146 pts): Shop T8 (4th column!) -> Fortune T8 (2x Legendary + extra augment) ->
#                       Discounts T8 (+50% discount chance) -> Survival T8 (+MS for Puppet King/Insanity) ->
#                       Power T8 -> Attack T8 (free respec swaps Spells <-> Attack for right-click carries!)
RECOMMENDED_ORDER: list[str] = [
    # Stage 1: Must-rush S+ Core (12 pts — +4.5% WR & free 600g extra life)
    "primary_stat_1",
    "primary_stat_2",
    "all_stat_1",
    "starting_augment_1",       # 6 pts: Power T4 (+4.5% WR across 87k runs!)
    "health_per_level_1",
    "mana_per_level_1",
    "potion_recovery_1",
    "starting_life_1",          # 12 pts: Resources T4 (+1 life = 600g saved)
    # Stage 2: Combat Power Spike (Spells CDR + AoE — swap with Attack via free respec for right-clickers!)
    "cast_range_1",
    "spell_amp_1",
    "cast_range_2",
    "cooldown_1",               # 18 pts: Spells T4 (-5% CDR)
    "spell_amp_2",
    "aoe_bonus_1",              # 24 pts: Spells T6 (+50 AoE, +8-9% WR on AoE casters!)
    # Stage 3: N4-N5 Sustain & Lives (25-44 pts)
    "potion_recovery_2",
    "mana_per_level_2",
    "health_per_level_2",
    "max_life_1",               # 36 pts: Resources T8 (+1 max & +1 starting life = +2 lives!)
    "spell_amp_3",
    "spell_lifesteal_1",        # 44 pts: Spells T8 (+8% spell lifesteal — no Bottle in mode!)
    # Stage 4: Endgame Engine #1 — Shop 4th Column (45-62 pts)
    "starting_gold_1",
    "shop_reroll_cost_1",
    "starting_gold_2",
    "lto_slot_1",               # 50 pts: Shop T4 (+1 LTO slot)
    "free_reroll_2",
    "starting_gold_3",
    "free_reroll_3",
    "shop_slot_1",              # 62 pts: Shop T8 (4th shop column — #1 endgame utility!)
    # Stage 5: Endgame Engine #2 — Fortune Full Push (63-80 pts, NGA '3 Cornerstones')
    "luck_1",
    "luck_2",
    "luck_3",
    "legendary_augment_chance_1",  # 68 pts: Fortune T4 (2x Legendary augment chance)
    "luck_4",
    "luck_5",
    "luck_6",
    "augment_frequency_1",      # 80 pts: Fortune T8 (+1 augment item per reroll + Eldritch cleanse)
    # Stage 6: Endgame Engine #3 — Discounts Full Push (81-98 pts, combos with Shop T8)
    "discount_amount_1",
    "augment_cost_1",
    "discount_amount_2",
    "life_cost_1",
    "augment_cost_2",
    "discount_amount_3",
    "augment_cost_3",
    "discount_item_1",          # 98 pts: Discounts T8 (+50% chance for extra discount item)
    # Stage 7: Puppet King / Insanity Mobility — Survival Full Push (99-116 pts)
    "magic_resistance_1",
    "movement_speed_1",
    "armor_1",
    "evasion_1",
    "movement_speed_2",
    "magic_resistance_2",
    "movement_speed_3",
    "movement_speed_pct_1",     # 116 pts: Survival T8 (+12 flat & +5% MS for boss dodging)
    # Stage 8: Finish Power Keystones (117-128 pts)
    "primary_stat_3",
    "starting_augment_2",       # Power T6 (good cheap stop if you have 4 spare pts earlier)
    "all_stat_2",
    "starting_augment_3",       # Power T8 (expensive 6 pts, finish late)
    # Stage 9: Off-spec Combat Branch (129-146 pts — free respec takes Attack early for right-clickers!)
    "attack_damage_1",
    "attack_speed_1",
    "attack_damage_2",
    "attack_range_1",           # Attack T4 (+80 range / +40 melee — great early on Sniper/Gyro/Muerta!)
    "attack_speed_2",
    "attack_damage_3",
    "attack_speed_pct_1",
    "lifesteal_1",              # Attack T8 (+8% lifesteal — rush early on LC/Sniper/Troll via free respec!)
]

NODE_PRIORITY_RANK: dict[str, int] = {nid: idx + 1 for idx, nid in enumerate(RECOMMENDED_ORDER)}

# Branch-level metadata tags shown in the 8x8 UI
BRANCH_TAGS: dict[str, str] = {
    "power": "S+ до T4 (6 очк.)",
    "resources": "S+ T4 & T8 жизни",
    "spells": "S+ N4–N6 мета",
    "attack": "S физ-керри (респек)",
    "shop": "S+ лейт (4-й слот)",
    "fortune": "Ловушка рано → S+ лейт",
    "discounts": "Только фулл в лейте",
    "survival": "Ради MS на N5–N6",
}

# Explicit tier & concise Russian advice per node (EN telemetry + RU guides + CN NGA)
NODE_ADVICE: dict[str, tuple[str, str]] = {
    # Power
    "primary_stat_1": ("S+", "Дешёвый шаг к стартовой примочке T4; сразу усиливает ранние комнаты."),
    "primary_stat_2": ("S+", "Суммарно +6 к основному атрибуту уже на 1-й комнате — сильнейший темп."),
    "all_stat_1": ("S+", "Последний шаг за 1 очко перед имбовым узлом T4."),
    "starting_augment_1": ("S+", "Топ-1 ранний буст (+4.5% WR по 87k игр, на Леге до +7.3%): бесплатная примочка с 1-й комнаты!"),
    "primary_stat_3": ("B", "Проходной к T6; после T4 выгоднее уйти в Ресурсы и боевую ветку."),
    "starting_augment_2": ("A", "Отличная точка остановки на 10 очках, если остались лишние 4 очка в мидгейме."),
    "all_stat_2": ("B", "Дорогой проход к T8 — бери уже в глубоком лейте."),
    "starting_augment_3": ("B", "6 очков за апгрейд 1 случайной примочки — закрывай после Ресурсов, Лавки и Везения."),
    # Resources
    "health_per_level_1": ("S+", "База выживания: ХП с каждым уровнем спасает от ваншотов на N3+."),
    "mana_per_level_1": ("S+", "Быстрый проход к +1 жизни на T4; убирает нехватку маны в ранних залах."),
    "potion_recovery_1": ("S+", "Усиливает все зелья на волнах и открывает ключевой узел T4."),
    "starting_life_1": ("S+", "Мастхэв №1 (RU/EN): бесплатная жизнь экономит 600g и спасает от вайпа в рандом-пати!"),
    "potion_recovery_2": ("A", "Сильный отхил на N4–N5 и шаг к T8."),
    "mana_per_level_2": ("A", "Комфортный манапул для спама скиллами без траты слотов на реген."),
    "health_per_level_2": ("A", "Отличная прибавка к ХП на высоких уровнях (суммарно +9 ХП/ур.)."),
    "max_life_1": ("S+", "Мастхэв для N5 Кольяччи/Безумия: даёт СРАЗУ +1 к капе И +1 стартовую жизнь (+2 всего)!"),
    # Spells
    "cast_range_1": ("A", "Безопасная дистанция каста и шаг к КДР T4."),
    "spell_amp_1": ("A", "Ускоряет зачистку волн на магах (Гиро-маг, Вено, ДС, Тимбер, Лина)."),
    "cast_range_2": ("A", "Суммарно +80 к дальности заклинаний — проще кайтить элиток."),
    "cooldown_1": ("S+", "−5% КДР за 3 очка: ключевой стат режима, решает на кастерах и саппортах."),
    "spell_amp_2": ("A", "Проход к огромному +50 AoE на T6."),
    "aoe_bonus_1": ("S+", "Стоит 4 очка, но даёт +8–9% WR на AoE-героях (ДС, Тимбер, Гиро-маг, Вено, Кункка)!"),
    "spell_amp_3": ("A", "Последний шаг к вампиризму заклинаниями T8."),
    "spell_lifesteal_1": ("S+", "Король N4–N6 (CN NGA): в режиме нет Bottle — 8% маг-вампиризма дают бесконечный сустейн!"),
    # Attack
    "attack_damage_1": ("A", "Для физ-керри (Лега, Снайпер, Муэрта, Тролль, Белка) — бери через бесплатный респек!"),
    "attack_speed_1": ("A", "Хороший ДПС-темп на N1–N4 для автоатакеров."),
    "attack_damage_2": ("A", "Проходной к дальности атаки T4."),
    "attack_range_1": ("A", "+80 дальности рендж-керри (+4% WR на Снайпере/Муэрте/Белке); милишникам даёт лишь +40."),
    "attack_speed_2": ("A", "Неплохой буст ДПС на пути к вампиризму T8."),
    "attack_damage_3": ("B", "Плоский урон слабеет на N5–N6 против высокой брони, но нужен ради T8."),
    "attack_speed_pct_1": ("A", "+5% к общей скорости атаки хорошо скейлится в лейте."),
    "lifesteal_1": ("S+", "8% физ-вампиризма — обязателен для Леги, Снайпера, Тролля и Муэрты (меняй с Spells респеком!)."),
    # Shop
    "starting_gold_1": ("B", "Приятные +25g на старте; качай ветку целиком в мид/лейте ради 4-го слота T8."),
    "shop_reroll_cost_1": ("B", "Экономит золото на роллах в лейте."),
    "starting_gold_2": ("B", "Суммарно +50g на старте; открывает доп. LTO на T4."),
    "lto_slot_1": ("A", "+1 ограниченное предложение в лавке — чаще ловишь реликвии и скидки."),
    "free_reroll_2": ("B", "Внимание: 1 бесплатный реролл НА ВСЮ ИГРУ (не на каждую лавку) — чисто проход к T8."),
    "starting_gold_3": ("B", "+50g на старте (итого +100g) — быстрее покупаешь первый слот."),
    "free_reroll_3": ("B", "Тоже 1 реролл на всю игру — берётся ради открытия 4-й колонки T8."),
    "shop_slot_1": ("S+", "Топ-1 утилити в эндгейме (EN/CN): 4-я колонка лавки радикально ускоряет сборку реликвий!"),
    # Fortune
    "luck_1": ("TRAP", "Ловушка на старте (−2% WR в 87k игр): +4 удачи = лишь +1% на узкие роллы. Качай после 50+ очк.!"),
    "luck_2": ("TRAP", "До 50 очков не окупается; возвращайся к ветке только для эндгейм-связки с Лавкой T8."),
    "luck_3": ("B", "Проход к ×2 легендарным примочкам T4."),
    "legendary_augment_chance_1": ("S+", "×2 шанс легендарных примочек! На 50+ очках — один из «трёх столпов» NGA для N5–N6."),
    "luck_4": ("TRAP", "НИКОГДА не останавливайся на T5–T7 (−5.8% WR)! Качай T5–T7 только если сразу берёшь T8."),
    "luck_5": ("TRAP", "Проходной к T8 — сам по себе даёт лишь +2% на казино/реролл примочек/снятие проклятий."),
    "luck_6": ("TRAP", "Последний шаг к T8; суммарно +36 удачи дают 9% шанс снять проклятие Eldritch на N3+."),
    "augment_frequency_1": ("S+", "Ключ NGA к N5–N6: +1 предмет с примочкой на каждом ролле ломает скейлинг в лейте!"),
    # Discounts
    "discount_amount_1": ("TRAP", "Ловушка при частичной прокачке (−2.7% WR): +1% скидки почти не ощущается без фулл-ветки."),
    "augment_cost_1": ("TRAP", "Микро-экономия — ветку Скидок открывай целиком только на 80+ очках к Лавке T8."),
    "discount_amount_2": ("B", "Проходной в эндгейме."),
    "life_cost_1": ("TRAP", "Ловушка на старте: −15% экономит всего 90g с жизни, а Ресурсы T4 за те же 6 очк. дарят 600g!"),
    "augment_cost_2": ("B", "Проходной к T8 в эндгейме."),
    "discount_amount_3": ("A", "Ощутимые +3% к скидкам (итого +5% поверх базовой 22%)."),
    "augment_cost_3": ("B", "Последний шаг к главному узлу T8."),
    "discount_item_1": ("A", "+50% шанс доп. скидки при каждом обновлении — отлично раскрывается вместе с 4-й колонкой Лавки!"),
    # Survival
    "magic_resistance_1": ("TRAP", "Худшая ветка на старте N1–N3 (−3.4% WR): +2% магреза почти не влияют на исход боя."),
    "movement_speed_1": ("B", "+4 MS — единственный реально ценный стат ветки для доджа механик на N5+."),
    "armor_1": ("TRAP", "+2 брони на N1–N3 слабее урона и лишней жизни; бери только на пути к MS T8."),
    "evasion_1": ("TRAP", "4% уклонения за 3 очка не спасают от спеллов боссов — бери только на 95+ очках ради T8."),
    "movement_speed_2": ("B", "Копим скорость передвижения под Кольяччи и Безумие."),
    "magic_resistance_2": ("B", "Суммарно +6% магреза на пути к T8."),
    "movement_speed_3": ("A", "Итого +12 плоской скорости передвижения — ощутимо проще бежать в луч света."),
    "movement_speed_pct_1": ("A", "+5% к скорости (в сумме с +12 плоской) — берут на N5 Кольяччи/Insanity ради идеального доджа!"),
}

# Hero unlock priority guide (12 Act 2 Ch 1 heroes @ 100 Cogs + note on upcoming Ch 2)
HERO_UNLOCK_PRIORITY: list[dict[str, Any]] = [
    {
        "hero_id": "largo",
        "tier": "S+",
        "cost": 100,
        "reason_ru": "Топ-1 винрейт режима (~63–72% WR по EN+CN): нереальный сустейн, контроль и баффы команде. Must-unlock №1!",
    },
    {
        "hero_id": "venomancer",
        "tier": "S+",
        "cost": 100,
        "reason_ru": "Самый стабильный герой для N4–N6 (CN NGA, ~57–61% WR): тащит волны и боссов даже без идеальных сувениров.",
    },
    {
        "hero_id": "void_spirit",
        "tier": "S",
        "cost": 100,
        "reason_ru": "Любимец NGA на N5–N6: почти неубиваемый билд через КДР астрала и щиты — прощает ошибки на Кольяччи.",
    },
    {
        "hero_id": "muerta",
        "tier": "A+",
        "cost": 100,
        "reason_ru": "Топ-1 выбор Reddit среди физ/маг-керри: чудовищный урон по волнам и боссам с реликвиями на проки.",
    },
    {
        "hero_id": "sniper",
        "tier": "A",
        "cost": 100,
        "reason_ru": "Комфортнейший фарм N1–N4 с огромной дистанцией атаки (синергия с Attack T4). На N5–N6 слабее кастеров.",
    },
    {
        "hero_id": "troll_warlord",
        "tier": "A",
        "cost": 100,
        "reason_ru": "Мощный соло-таргет ДПС по боссам и бессмертие от ульты; силён на N1–N4 с веткой Атаки.",
    },
    {
        "hero_id": "axe",
        "tier": "A",
        "cost": 100,
        "reason_ru": "Надёжный фронтлайн-танк для рандом-пати: отлично держит пачки мобов и снимает фокус с керри.",
    },
    {
        "hero_id": "mirana",
        "tier": "B",
        "cost": 100,
        "reason_ru": "Хорошая мобильность и маг/гибрид-урон, но требует точных сувениров — открывай после S/A-тиров.",
    },
    {
        "hero_id": "witch_doctor",
        "tier": "B",
        "cost": 100,
        "reason_ru": "Сильный хил и Maledict по боссам, однако Largo и Venomancer стабильнее на высоких сложностях.",
    },
    {
        "hero_id": "shadow_fiend",
        "tier": "B",
        "cost": 100,
        "reason_ru": "Взрывной маг-урон, но хрупкий — требует прокачанного дерева и аккуратного позиционирования.",
    },
    {
        "hero_id": "techies",
        "tier": "C",
        "cost": 100,
        "reason_ru": "Фановый билд через Explosive Boots (-магрез), но низкий средний WR и сильная зависимость от рандома.",
    },
    {
        "hero_id": "kez",
        "tier": "TRAP",
        "cost": 100,
        "reason_ru": "Не открывай рано! Худший винрейт по статистике (EN+CN): низкая выживаемость и просадка по броне мобов.",
    },
]

FARMING_TIPS_RU: list[str] = [
    "🔮 Предсказания Оракула: трать даже старые камни ясновидения из 1-го Акта — с них падают по 75 или 150 шестерёнок без единого забега!",
    "♻️ Бесплатный респек перед каждой игрой: всегда перекидывай очки «Заклинания ↔ Атака» под текущего героя — это даёт до +8–9% к шансу победы.",
    "🏆 Первые победы на сложностях N1–N5 дают по +100 ⚙️ разово (+500 ⚙️ всего) — закрой сначала 6–12 очков дерева (Мощь T4 + Ресурсы T4), потом бери героев.",
    "⚖️ Математика героев vs дерева: цена очка растёт как 20 + 2×N. На 41-м очке 1 очко стоит 100 ⚙️ — после 40 очков разблокировка любого героя дешевле одного таланта!",
    "⚡ Где фармить (патч +10% за сложность): в соло с рандомами — быстрый N1 (Шут) без риска вайпа; в сыгранной пати — N2–N3 (+10–20% ⚙️ и +5% за каждого друга в пати, до +15%).",
    "🚫 Главные ловушки старта: НЕ качай «Везение», «Скидки» и «Выживание» первыми 30 очками (−2%..−5.8% WR по 87 000 игр). Они раскрываются в эндгейме (50–100+ очк.)!",
]


def cogs_cost_for_next_point(points_spent: int) -> int:
    """Exact Valve Strange Exchange Cog cost for the (points_spent + 1)-th talent point."""
    return 20 + 2 * max(0, int(points_spent))


def cumulative_cogs_for_points(n: int) -> int:
    """Exact cumulative Cogs spent to reach `n` talent points: n * (n + 19)."""
    n = max(0, int(n))
    return n * (n + 19)


class MetaProgressStore:
    """Thread-safe persistence for the user's unlocked Strange Exchange nodes."""

    def __init__(self, path: Path = META_PROGRESS_PATH) -> None:
        self.path = path
        self._lock = threading.Lock()
        self._unlocked: set[str] = set()
        self._load()

    def _load(self) -> None:
        if not self.path.exists():
            return
        try:
            data = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(data, dict) and isinstance(data.get("unlocked_nodes"), list):
                self._unlocked = {str(x) for x in data["unlocked_nodes"] if x}
        except Exception:
            self._unlocked = set()

    def _save(self) -> None:
        USER_DATA_DIR.mkdir(parents=True, exist_ok=True)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        payload = {"unlocked_nodes": sorted(self._unlocked)}
        self.path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")

    def get_unlocked(self) -> set[str]:
        with self._lock:
            return set(self._unlocked)

    def set_unlocked(self, node_ids: list[str], db: GameDatabase) -> set[str]:
        """Sanitize unlocked set against valid DB nodes and enforce prerequisites."""
        nodes_map = (db.blessings or {}).get("nodes") or {}
        valid = {nid for nid in node_ids if nid in nodes_map}
        # Auto-include prerequisites for any selected node
        normalized: set[str] = set()
        for nid in valid:
            cur: str | None = nid
            guard = 0
            while cur and cur in nodes_map and guard < 12:
                normalized.add(cur)
                cur = nodes_map[cur].get("prereq")
                guard += 1
        with self._lock:
            self._unlocked = normalized
            self._save()
            return set(self._unlocked)


def _phase_summary(points_spent: int, points_total: int, next_cog_cost: int) -> str:
    if points_spent >= points_total:
        return "🏆 Все 64 узла (146/146 очков) полностью открыты! Дерево Странного обмена закрыто на максимум."
    if points_spent < 12:
        return (
            f"Этап 1 (Старт · {points_spent} очк., след. очко = {next_cog_cost} ⚙️): "
            "раш «Мощь» до T4 (+4.5% WR) и «Ресурсы» до T4 (+1 жизнь = 600g). НЕ трать очки на Везение/Скидки/Выживание!"
        )
    if points_spent < 25:
        return (
            f"Этап 2 (Боевой пик · {points_spent} очк., след. очко = {next_cog_cost} ⚙️): "
            "закрывай «Заклинания» до T6 (+50 AoE, −5% КДР) — или сделай бесплатный респек в «Атаку» для физ-керри! Можно открыть 1–2 топ-героев (Ларго / Вено)."
        )
    if points_spent < 45:
        hint = " (после 40 очк. открытие героя за 100 ⚙️ дешевле 1 очка дерева!)" if points_spent >= 38 else ""
        return (
            f"Этап 3 (Вход в N4–N5 · {points_spent} очк., след. очко = {next_cog_cost} ⚙️): "
            f"добирай «Ресурсы» до T8 (+2 жизни) и вампиризм T8 в боевой ветке — без сустейна на Кольяччи не выжить{hint}."
        )
    if points_spent < 80:
        return (
            f"Этап 4 (Эндгейм N5/Безумие · {points_spent} очк., след. очко = {next_cog_cost} ⚙️): "
            "подключаем эндгейм-движок NGA — сначала «Лавка» до T8 (4-я колонка!), затем «Везение» целиком до T8 (×2 легендарки + доп. примочка)!"
        )
    if points_spent < 116:
        return (
            f"Этап 5 (Высокое Безумие · {points_spent} очк., след. очко = {next_cog_cost} ⚙️): "
            "добивай «Скидки» до T8 (+50% шанс скидки к 4-й колонке Лавки) и «Выживание» до T8 (+MS для уворота от атак боссов)."
        )
    return (
        f"Этап 6 (Финал 100% · {points_spent}/{points_total} очк., след. очко = {next_cog_cost} ⚙️): "
        "закрывай оставшиеся узлы «Мощи» T6–T8 и вторую боевую ветку, чтобы респекать ещё реже."
    )


def build_meta_tree_payload(db: GameDatabase, store: MetaProgressStore) -> dict[str, Any]:
    """Build complete interactive Strange Exchange payload for Desktop Panel and Phone HUD."""
    blessings = db.blessings or {}
    raw_branches = blessings.get("branches") or []
    raw_nodes = blessings.get("nodes") or {}
    unlocked = store.get_unlocked()

    points_total = sum(int(n.get("cost", 1)) for n in raw_nodes.values()) or 146
    points_spent = sum(int(raw_nodes[nid].get("cost", 1)) for nid in unlocked if nid in raw_nodes)
    next_cog_cost = cogs_cost_for_next_point(points_spent)

    branches: list[dict[str, Any]] = []
    for br in raw_branches:
        bid = br["id"]
        branches.append(
            {
                **br,
                "rank_tag": BRANCH_TAGS.get(bid, ""),
            }
        )

    nodes_out: dict[str, dict[str, Any]] = {}
    buyable_candidates: list[dict[str, Any]] = []

    for nid, n in raw_nodes.items():
        tier_label, reason_ru = NODE_ADVICE.get(nid, ("B", n.get("description_ru") or ""))
        rank = NODE_PRIORITY_RANK.get(nid, 999)
        prereq = n.get("prereq")
        is_unlocked = nid in unlocked
        is_buyable = (not is_unlocked) and (prereq is None or prereq in unlocked)

        enriched = {
            **n,
            "node_id": nid,
            "priority_tier": tier_label,
            "priority_rank": rank,
            "reason_ru": reason_ru,
            "unlocked": is_unlocked,
            "buyable": is_buyable,
        }
        nodes_out[nid] = enriched
        if is_buyable:
            buyable_candidates.append(enriched)

    # Sort immediately buyable next nodes by our 2-phase priority order
    buyable_candidates.sort(key=lambda x: (x["priority_rank"], x["cost"], x["tier"]))
    next_recs = buyable_candidates[:3]

    # Build enriched Hero Unlock guide with local hero portraits
    hero_guide: list[dict[str, Any]] = []
    for item in HERO_UNLOCK_PRIORITY:
        hid = item["hero_id"]
        h = db.heroes.get(hid) or {}
        hero_guide.append(
            {
                "hero_id": hid,
                "name_ru": h.get("name_ru") or hid.replace("_", " ").title(),
                "cdn_image": h.get("cdn_image") or f"/icons/heroes/{hid}.png",
                "cost": item["cost"],
                "tier": item["tier"],
                "reason_ru": item["reason_ru"],
            }
        )

    return {
        "branches": branches,
        "nodes": nodes_out,
        "unlocked_nodes": sorted(unlocked),
        "unlocked_count": len(unlocked),
        "total_nodes": len(raw_nodes) or 64,
        "points_spent": points_spent,
        "points_total": points_total,
        "cogs_spent_est": cumulative_cogs_for_points(points_spent),
        "next_point_cogs": next_cog_cost,
        "hero_breakeven_reached": points_spent >= 40,
        "phase_summary": _phase_summary(points_spent, points_total, next_cog_cost),
        "next_recommendations": next_recs,
        "hero_unlock_guide": hero_guide,
        "farming_tips": FARMING_TIPS_RU,
    }
