/* Dota 2 Midway of Madness — Realtime Live HUD Companion PWA (EN / RU / zh-CN / zh-TW) */

const I18N = {
  en: {
    doc_title: "DotaHelper · Midway of Madness",
    tip_live_pill: "Pause / resume Live analysis",
    waiting_dota: "Waiting for Dota 2...",
    tip_wakelock: "Keep screen awake",
    tip_settings: "Settings & QR",
    scan_asking: "Asking AI...",
    build_hero_allies: "Hero & Allies",
    hero_search_ph: "Search hero...",
    manual_allies: "Allies manually",
    plan_strategies: "Build Plan & Strategies",
    strat_auto: "Auto",
    inv_souvenirs: "Inventory & Souvenirs",
    btn_reset: "Reset",
    banned_items_hint: "Hidden items (tap to restore):",
    hero_pool: "Hero Pool (Wishlist)",
    pool_antiques: "Antiques",
    pool_items: "Items",
    pool_souvenirs: "Souvenirs",
    dock_live: "Live",
    dock_build: "Build",
    dock_cogs: "Cogs",
    tip_ask_ai: "Send current screen & full run context to AI for advice",
    settings_title: "Settings",
    set_language: "Language / 语言",
    set_live_watch: "Real-time Dota 2 analysis",
    set_scan_interval: "Screen scan interval",
    opt_int_05: "0.5s (max responsiveness)",
    opt_int_10: "1.0s (recommended)",
    opt_int_15: "1.5s (balanced)",
    opt_int_20: "2.0s (eco)",
    opt_int_30: "3.0s (lowest CPU)",
    set_ai_model: "AI Model (🧠 button)",
    opt_model_sol: "gpt-6.2-sol (smart)",
    opt_model_luna: "gpt-6-luna (fast)",
    set_hotkey: "PC Hotkey",
    set_api_key: "OpenAI API Key",
    api_key_ph: "sk-... (empty = keep current)",
    set_proxy: "OpenAI Proxy (optional)",
    proxy_ph: "Empty = direct",
    btn_save: "Save",
    qr_summary: "Phone QR code",
    db_upload_summary: "Database & manual screenshot test",
    btn_rebuild_db: "Rebuild Dota 2 DB",
    btn_rebuilding: "Rebuilding...",
    btn_upload_screen: "📁 Upload screenshot",
    wake_off: "Screen timeout restored",
    wake_unsupported: "Wake Lock is not supported by this browser",
    wake_on: "Screen will stay awake ☀️",
    scan_ai_ctx: "AI is analyzing the screen and full context...",
    scan_hotkey: "PC hotkey — scanning...",
    scan_working: "Analyzing...",
    scan_ai_done: "🧠 AI advice ready",
    scan_done: "Done!",
    scan_error: "Analysis error",
    scan_timer_fmt: "{sec}s · screen + draft + build + skills",
    err_load: "Load error: {msg}",
    err_hero_load: "Failed to load hero: {msg}",
    hdr_paused: "⏸ Paused · tap for Live",
    hdr_lvl: " · Lv.{lvl}",
    hdr_exchange: "⚙️ Exchange · {cnt}/64",
    hdr_menu: "Dota 2 · hero select",
    toast_live_paused: "Live monitoring paused ⏸",
    toast_live_resumed: "Live monitoring resumed ⚡",
    scan_sending_ai: "Sending screen & full context to AI...",
    btn_show_last_match: "Show last match",
    wait_title: "Waiting for Dota 2...",
    wait_desc: "Launch Dota 2 and start Midway of Madness — your screen will be analyzed automatically.",
    exch_syncing: "Syncing Strange Exchange tree from Dota 2...",
    exch_unspent: "✨ Unspent points!",
    exch_next_pt: "Next pt: {cogs} ⚙️",
    exch_all_maxed: "🏆 All 64 Strange Exchange nodes are maxed out!",
    exch_live_title: "⚙️ Strange Exchange · Live",
    exch_live_read: "⚡ Read from Dota 2: <strong>{cnt}/64</strong> nodes · <strong>{spent}</strong>/{total} pts",
    exch_open_tree: "Open full 8×8 tree & hero unlock guide →",
    pts_unit: "pts",
    menu_pick_title: "Who should you pick?",
    menu_dota_open: "Dota 2 open",
    menu_pick_hint: "Mark heroes your allies already picked — I'll suggest the best fit (or press <strong>🧠</strong> on the draft screen).",
    menu_allies_picked: "Allies already picked ({cnt}/3)",
    menu_auto_hint: "Once Room 1 starts, your hero, allies, skills, and shop sync automatically.",
    draft_detecting: "Detecting allies...",
    draft_balanced: "⚖️ Balanced",
    skill_maxed: "✓ Skills maxed",
    skill_talents: "+Stats / +Lvl Augments",
    skill_level_now: "⬆️ Level up: ",
    skill_next: "Next: ",
    skill_lvl_short: "Lv.{lvl}",
    skill_aug_tip: "Tap if you got a strong Augment for this ability",
    badge_wishlist: "★ WISHLIST",
    combat_title: "⚔️ In Combat",
    combat_slots: "Live · {cnt}/6 slots",
    combat_hint: "Open the shop, Crumpy, or an Augment choice — advice appears instantly. Tap <strong>🧠</strong> anytime for AI advice.",
    ms_unit: "ms",
    pin_unpin: "🔓 UNPIN",
    pin_keep: "📌 KEEP PIN",
    pin_pin: "📌 PIN",
    reroll_yes: "Re-roll:",
    reroll_no: "Hold gold:",
    skip_toggle: "Skip ({cnt}) ▾",
    npc_ai_hint: "👉 Tap 🧠 in the bottom-right to analyze rare event text with AI.",
    verdict_default: "Pick the best option",
    limited_offer: "Limited offer",
    shop_augment: "Shop augment",
    price_unknown: "Check price",
    slot_done: "Owned",
    target_build_title: "🧭 Target Build (tap any slot for recipe)",
    sheet_loading: "Loading crafting tree...",
    sheet_in_inv: "✓ In inventory",
    sheet_remaining: "{pct}% · {cost}g left",
    sheet_crafted_from: "Crafted from",
    sheet_base_comp: "Base component",
    sheet_base_buy: "Bought directly in the shop for <strong>{cost}g</strong>.",
    sheet_builds_into: "Upgrades into",
    sheet_antique: "Antique",
    sheet_properties: "Properties",
    sheet_unwish: "★ Remove from plan",
    sheet_wish: "☆ Add to plan",
    sheet_unban: "↩ Restore",
    sheet_ban: "✕ Hide this run",
    sheet_err: "Error: {msg}",
    sheet_recipe: "Recipe ({name})",
    sheet_owned: "✓ Owned",
    toast_unwished: "Removed from target plan",
    toast_wished: "Added to target plan ★",
    toast_unbanned: "Item restored",
    toast_banned: "Hidden for this run",
    toast_hero_selected: "Hero selected",
    strat_active: "Active",
    toast_strat_applied: "Strategy: {name}",
    inv_empty: "Inventory is empty",
    quick_meta_title: "⚙️ Between runs: next upgrade",
    quick_meta_all: "Full tree (64)",
    quick_meta_got: "✓ Got it",
    cogs_loading: "Loading Strange Exchange tree...",
    cogs_price: "Cost: <strong>{cost} pts</strong>",
    cogs_mark: "✓ Mark",
    cogs_title: "⚙️ Strange Exchange (Cogs)",
    cogs_tree_title: "8×8 Tree (tap unlocked)",
    cogs_reset: "Reset",
    cogs_heroes_title: "🦸 Hero Unlock Priority (100 ⚙️)",
    cogs_tips_title: "💡 Cog Farming & Tips",
    cogs_profile_title: "🎯 Hero & Build Type",
    cogs_hero_auto: "✨ Auto (live hero / general)",
    cogs_profile_hint: "Pick a hero & build (Magic / Phys / Tank / Support / Hybrid) — tree order & respec tips adapt live.",
    confirm_reset_cogs: "Reset all Strange Exchange marks?",
    toast_cogs_reset: "Progress reset",
    key_set: "set ({masked})",
    key_not_set: "not set!",
    hk_active: "Active: {hk}",
    db_counts: "{heroes} heroes · {antiques} antiques · {items} items · {souvenirs} souvenirs",
    qr_no_addrs: "No LAN addresses detected",
    scan_uploading: "Analyzing uploaded screenshot...",
    confirm_reset_run: "Reset inventory and current run?",
    toast_run_reset: "Run reset",
    toast_settings_saved: "Settings saved",
    toast_db_rebuilt: "Database & icons updated!",
    toast_lang_changed: "Language switched to English",
    screens: {
      shop: "Shop",
      souvenir_choice: "Crumpy",
      augment_choice: "Augment Slot",
      event_choice: "NPC Event",
      strange_exchange: "Strange Exchange",
      hero_select: "Hero Select",
      gameplay: "In Combat",
      sideshow: "Sideshow",
      other: "Screen",
    },
    action_modes: {
      BUY_ITEMS: "🛒 BUY",
      REROLL_FIRST: "🎲 RE-ROLL",
      SKIP_AND_SAVE: "💰 SAVE GOLD",
      PICK_CARD: "🎴 PICK",
      SOCKET_AUGMENT: "💎 AUGMENT",
      PREGAME_PLAN: "🎯 STRATEGY",
    },
    verdicts: {
      MUST_BUY: "MUST BUY",
      BUY: "GOOD",
      CONSIDER: "SITUATIONAL",
      SKIP: "SKIP",
    },
    diffs: { 1: "Clown", 2: "Joker", 3: "Jester", 4: "Harlequin", 5: "Puppet King", 6: "Madness (∞)" },
  },

  ru: {
    doc_title: "DotaHelper · Балаган безумия",
    tip_live_pill: "Пауза / возобновить Live-анализ",
    waiting_dota: "Ждём Dota 2...",
    tip_wakelock: "Не выключать экран",
    tip_settings: "Настройки и QR",
    scan_asking: "Спрашиваю ИИ...",
    build_hero_allies: "Герой и союзники",
    hero_search_ph: "Поиск героя...",
    manual_allies: "Союзники вручную",
    plan_strategies: "План и стратегии",
    strat_auto: "Авто",
    inv_souvenirs: "Инвентарь и сувениры",
    btn_reset: "Сброс",
    banned_items_hint: "Скрытые предметы (нажми, чтобы вернуть):",
    hero_pool: "Пул героя (Wishlist)",
    pool_antiques: "Реликвии",
    pool_items: "Предметы",
    pool_souvenirs: "Сувениры",
    dock_live: "Live",
    dock_build: "Сборка",
    dock_cogs: "Прокачка",
    tip_ask_ai: "Отправить весь контекст и текущий экран ИИ для помощи с выбором",
    settings_title: "Настройки",
    set_language: "Язык / Language",
    set_live_watch: "Реалтайм-анализ Dota 2",
    set_scan_interval: "Частота скана экрана",
    opt_int_05: "0.5 сек (максимум отзывчивости)",
    opt_int_10: "1.0 сек (рекомендуется)",
    opt_int_15: "1.5 сек (баланс)",
    opt_int_20: "2.0 сек (эконом)",
    opt_int_30: "3.0 сек (минимум нагрузки)",
    set_ai_model: "Модель ИИ (кнопка 🧠)",
    opt_model_sol: "gpt-6.2-sol (умная)",
    opt_model_luna: "gpt-6-luna (быстрая)",
    set_hotkey: "Хоткей ПК",
    set_api_key: "OpenAI API Key",
    api_key_ph: "sk-... (пусто = не менять)",
    set_proxy: "Прокси для OpenAI (опционально)",
    proxy_ph: "Пусто = напрямую",
    btn_save: "Сохранить",
    qr_summary: "QR-код для телефона",
    db_upload_summary: "База и ручной тест скриншота",
    btn_rebuild_db: "Обновить базу Dota 2",
    btn_rebuilding: "Обновляю...",
    btn_upload_screen: "📁 Загрузить скрин",
    wake_off: "Экран гаснет как обычно",
    wake_unsupported: "Wake Lock не поддерживается браузером",
    wake_on: "Экран не будет гаснуть ☀️",
    scan_ai_ctx: "ИИ анализирует экран и весь контекст...",
    scan_hotkey: "Хоткей ПК — сканирую...",
    scan_working: "Анализирую...",
    scan_ai_done: "🧠 Ответ ИИ готов",
    scan_done: "Готово!",
    scan_error: "Ошибка анализа",
    scan_timer_fmt: "{sec} сек · скрин + драфт + сборка + скиллы",
    err_load: "Ошибка загрузки: {msg}",
    err_hero_load: "Герой не загружен: {msg}",
    hdr_paused: "⏸ Пауза · нажми для Live",
    hdr_lvl: " · {lvl} ур.",
    hdr_exchange: "⚙️ Обмен · {cnt}/64",
    hdr_menu: "Dota 2 · выбор героя",
    toast_live_paused: "Live-мониторинг на паузе ⏸",
    toast_live_resumed: "Live-мониторинг запущен ⚡",
    scan_sending_ai: "Отправляю скрин и весь контекст ИИ...",
    btn_show_last_match: "Показать последний матч",
    wait_title: "Ждём открытия Dota 2...",
    wait_desc: "Запусти игру и начни «Балаган безумия» — экран начнёт анализироваться автоматически.",
    exch_syncing: "Синхронизирую дерево Странного обмена с экрана Dota 2...",
    exch_unspent: "✨ Есть свободные очки!",
    exch_next_pt: "След. очко: {cogs} ⚙️",
    exch_all_maxed: "🏆 Все 64 узла Странного обмена полностью прокачаны!",
    exch_live_title: "⚙️ Странный обмен · Live",
    exch_live_read: "⚡ Считано с экрана Dota 2: <strong>{cnt}/64</strong> узлов · <strong>{spent}</strong>/{total} очк.",
    exch_open_tree: "Открыть всё дерево 8×8 и гайд по героям →",
    pts_unit: "очк.",
    menu_pick_title: "Кого пикнуть в команду?",
    menu_dota_open: "Dota 2 открыта",
    menu_pick_hint: "Отметь, кого уже взяли союзники — подберу героя под баланс пачки (или нажми <strong>🧠</strong> на экране пика).",
    menu_allies_picked: "Кто уже пикнут союзниками ({cnt}/3)",
    menu_auto_hint: "Как начнётся первый зал — герой, союзники, скиллы и лавка подхватятся сами.",
    draft_detecting: "Союзники определяются...",
    draft_balanced: "⚖️ Баланс",
    skill_maxed: "✓ Скиллы прокачаны",
    skill_talents: "Атрибуты / +ур. примочки",
    skill_level_now: "⬆️ Прокачай: ",
    skill_next: "Дальше: ",
    skill_lvl_short: "ур. {lvl}",
    skill_aug_tip: "Нажми, если выпала сильная примочка на этот скилл",
    badge_wishlist: "★ WISHLIST",
    combat_title: "⚔️ Идёт бой",
    combat_slots: "Live · {cnt}/6 слотов",
    combat_hint: "Открой лавку, Помятыша или выбор примочки — совет появится мгновенно. Если нужен совет ИИ прямо сейчас, нажми <strong>🧠</strong>.",
    ms_unit: "мс",
    pin_unpin: "🔓 ОТКРЕПИТЬ",
    pin_keep: "📌 ДЕРЖИ",
    pin_pin: "📌 ЗАКРЕПИТЬ",
    reroll_yes: "Реролл:",
    reroll_no: "Без реролла:",
    skip_toggle: "Пропустить ({cnt}) ▾",
    npc_ai_hint: "👉 Нажми 🧠 справа внизу, если хочешь разобрать редкий текст.",
    verdict_default: "Выбери лучший вариант",
    limited_offer: "Спецпредложение",
    shop_augment: "Примочка",
    price_unknown: "Проверь цену",
    slot_done: "Собрано",
    target_build_title: "🧭 Итоговая сборка (нажми на слот для рецепта)",
    sheet_loading: "Загружаю дерево крафта...",
    sheet_in_inv: "✓ В инвентаре",
    sheet_remaining: "{pct}% · осталось {cost}g",
    sheet_crafted_from: "Из чего собирается",
    sheet_base_comp: "Базовый компонент",
    sheet_base_buy: "Покупается в лавке напрямую за <strong>{cost}g</strong>.",
    sheet_builds_into: "Улучшается в",
    sheet_antique: "Реликвия",
    sheet_properties: "Свойства",
    sheet_unwish: "★ Убрать из плана",
    sheet_wish: "☆ Хочу собрать",
    sheet_unban: "↩ Вернуть",
    sheet_ban: "✕ Не предлагать",
    sheet_err: "Ошибка: {msg}",
    sheet_recipe: "Рецепт ({name})",
    sheet_owned: "✓ Есть",
    toast_unwished: "Убрано из плана",
    toast_wished: "Добавлено в целевой план ★",
    toast_unbanned: "Предмет снова разрешён",
    toast_banned: "Скрыто на этот забег",
    toast_hero_selected: "Герой выбран",
    strat_active: "Активна",
    toast_strat_applied: "Стратегия: {name}",
    inv_empty: "Инвентарь пока пуст",
    quick_meta_title: "⚙️ Между играми: что качать дальше",
    quick_meta_all: "Всё дерево (64)",
    quick_meta_got: "✓ Взял",
    cogs_loading: "Загружаем дерево Странного обмена...",
    cogs_price: "Цена: <strong>{cost} очк.</strong>",
    cogs_mark: "✓ Отметить",
    cogs_title: "⚙️ Странный обмен (Шестерёнки)",
    cogs_tree_title: "Дерево 8×8 (отметь взятые)",
    cogs_reset: "Сбросить",
    cogs_heroes_title: "🦸 Кого открывать за 100 ⚙️",
    cogs_tips_title: "💡 Фарм шестерёнок и лайфхаки",
    cogs_profile_title: "🎯 Герой и тип сборки",
    cogs_hero_auto: "✨ Авто (по матчу / общий)",
    cogs_profile_hint: "Выбери героя и сборку (Маг / Физ / Танк / Саппорт / Гибрид) — дерево и советы перестроятся под него.",
    confirm_reset_cogs: "Сбросить отметки прокачки шестерёнок?",
    toast_cogs_reset: "Отметки сброшены",
    key_set: "задан ({masked})",
    key_not_set: "не задан!",
    hk_active: "Активен: {hk}",
    db_counts: "{heroes} героев · {antiques} реликвий · {items} предметов · {souvenirs} сувениров",
    qr_no_addrs: "Адреса не определены",
    scan_uploading: "Анализирую загруженный скриншот...",
    confirm_reset_run: "Сбросить инвентарь и текущий забег?",
    toast_run_reset: "Забег сброшен",
    toast_settings_saved: "Настройки сохранены",
    toast_db_rebuilt: "База и иконки обновлены!",
    toast_lang_changed: "Язык переключён на Русский",
    screens: {
      shop: "Лавка",
      souvenir_choice: "Помятыш",
      augment_choice: "Ячейка примочки",
      event_choice: "Событие NPC",
      strange_exchange: "Странный обмен",
      hero_select: "Выбор героя",
      gameplay: "В бою",
      sideshow: "Сайдшоу",
      other: "Экран",
    },
    action_modes: {
      BUY_ITEMS: "🛒 ПОКУПКА",
      REROLL_FIRST: "🎲 РЕРОЛЛ",
      SKIP_AND_SAVE: "💰 КОПИТЬ",
      PICK_CARD: "🎴 ВЫБОР",
      SOCKET_AUGMENT: "💎 ПРИМОЧКА",
      PREGAME_PLAN: "🎯 СТРАТЕГИЯ",
    },
    verdicts: {
      MUST_BUY: "БРАТЬ",
      BUY: "ХОРОШО",
      CONSIDER: "ПО СИТУАЦИИ",
      SKIP: "ПРОПУСТИТЬ",
    },
    diffs: { 1: "Клоун", 2: "Остряк", 3: "Шут", 4: "Арлекин", 5: "Король кукол", 6: "Безумие (∞)" },
  },

  "zh-CN": {
    doc_title: "DotaHelper · 迷乱奇境",
    tip_live_pill: "暂停 / 恢复实时分析",
    waiting_dota: "等待 Dota 2...",
    tip_wakelock: "保持屏幕常亮",
    tip_settings: "设置与二维码",
    scan_asking: "正在询问 AI...",
    build_hero_allies: "英雄与队友",
    hero_search_ph: "搜索英雄...",
    manual_allies: "手动选择队友",
    plan_strategies: "出装方案与策略",
    strat_auto: "自动",
    inv_souvenirs: "物品栏与纪念品",
    btn_reset: "重置",
    banned_items_hint: "已隐藏物品（点击恢复）：",
    hero_pool: "英雄物品池（心愿单）",
    pool_antiques: "古董",
    pool_items: "物品",
    pool_souvenirs: "纪念品",
    dock_live: "实时",
    dock_build: "出装",
    dock_cogs: "奇特交换",
    tip_ask_ai: "将当前画面与完整对局上下文发送给 AI 获取建议",
    settings_title: "设置",
    set_language: "语言 / Language",
    set_live_watch: "Dota 2 实时分析",
    set_scan_interval: "屏幕扫描间隔",
    opt_int_05: "0.5 秒（极速响应）",
    opt_int_10: "1.0 秒（推荐）",
    opt_int_15: "1.5 秒（均衡）",
    opt_int_20: "2.0 秒（节能）",
    opt_int_30: "3.0 秒（最低占用）",
    set_ai_model: "AI 模型（🧠 按钮）",
    opt_model_sol: "gpt-6.2-sol（高智商）",
    opt_model_luna: "gpt-6-luna（快速）",
    set_hotkey: "电脑快捷键",
    set_api_key: "OpenAI API Key",
    api_key_ph: "sk-...（留空则保持不变）",
    set_proxy: "OpenAI 代理（可选）",
    proxy_ph: "留空 = 直连",
    btn_save: "保存",
    qr_summary: "手机连接二维码",
    db_upload_summary: "数据库与手动截图测试",
    btn_rebuild_db: "重建 Dota 2 数据库",
    btn_rebuilding: "更新中...",
    btn_upload_screen: "📁 上传截图",
    wake_off: "已恢复正常息屏",
    wake_unsupported: "当前浏览器不支持屏幕常亮 (Wake Lock)",
    wake_on: "屏幕将保持常亮 ☀️",
    scan_ai_ctx: "AI 正在分析画面与全局上下文...",
    scan_hotkey: "电脑快捷键 — 正在扫描...",
    scan_working: "分析中...",
    scan_ai_done: "🧠 AI 建议已生成",
    scan_done: "完成！",
    scan_error: "分析失败",
    scan_timer_fmt: "{sec} 秒 · 截图 + 阵容 + 出装 + 技能",
    err_load: "加载失败：{msg}",
    err_hero_load: "英雄加载失败：{msg}",
    hdr_paused: "⏸ 已暂停 · 点击恢复实时",
    hdr_lvl: " · {lvl}级",
    hdr_exchange: "⚙️ 奇特交换 · {cnt}/64",
    hdr_menu: "Dota 2 · 选择英雄",
    toast_live_paused: "实时监控已暂停 ⏸",
    toast_live_resumed: "实时监控已恢复 ⚡",
    scan_sending_ai: "正在发送截图与对局上下文给 AI...",
    btn_show_last_match: "查看上一局记录",
    wait_title: "等待启动 Dota 2...",
    wait_desc: "启动 Dota 2 并开始「迷乱奇境」——系统将自动识别并实时给出建议。",
    exch_syncing: "正在从 Dota 2 同步奇特交换天赋树...",
    exch_unspent: "✨ 有未分配点数！",
    exch_next_pt: "下一点：{cogs} ⚙️",
    exch_all_maxed: "🏆 全部 64 个奇特交换节点已点满！",
    exch_live_title: "⚙️ 奇特交换 · 实时同步",
    exch_live_read: "⚡ 已从 Dota 2 读取：<strong>{cnt}/64</strong> 节点 · <strong>{spent}</strong>/{total} 点",
    exch_open_tree: "查看完整 8×8 天赋树与英雄解锁指南 →",
    pts_unit: "点",
    menu_pick_title: "选什么英雄补强阵容？",
    menu_dota_open: "Dota 2 已运行",
    menu_pick_hint: "标记队友已选英雄——为你推荐最佳搭配（或在选人界面点击 <strong>🧠</strong>）。",
    menu_allies_picked: "队友已选英雄（{cnt}/3）",
    menu_auto_hint: "进入第一关后，英雄、队友、技能和商店将自动同步。",
    draft_detecting: "正在识别队友...",
    draft_balanced: "⚖️ 均衡",
    skill_maxed: "✓ 技能已满级",
    skill_talents: "属性 / +等级强化",
    skill_level_now: "⬆️ 立即加点：",
    skill_next: "下一级：",
    skill_lvl_short: "{lvl}级",
    skill_aug_tip: "若拿到该技能的强力强化，点击标记优先主升",
    badge_wishlist: "★ 心愿单",
    combat_title: "⚔️ 战斗中",
    combat_slots: "实时 · {cnt}/6 格",
    combat_hint: "打开商店、炸毛怪或强化选择窗口后，建议会即时弹出。需要 AI 深度分析时可随时点击 <strong>🧠</strong>。",
    ms_unit: "毫秒",
    pin_unpin: "🔓 取消固定",
    pin_keep: "📌 保持固定",
    pin_pin: "📌 固定",
    reroll_yes: "建议刷新：",
    reroll_no: "保留金币：",
    skip_toggle: "跳过 ({cnt}) ▾",
    npc_ai_hint: "👉 点击右下角 🧠 让 AI 解读稀有事件文本。",
    verdict_default: "选择最佳选项",
    limited_offer: "限时优惠",
    shop_augment: "商店强化",
    price_unknown: "确认价格",
    slot_done: "已合成",
    target_build_title: "🧭 目标六神装（点击查看合成路线）",
    sheet_loading: "正在加载合成树...",
    sheet_in_inv: "✓ 已拥有",
    sheet_remaining: "{pct}% · 还差 {cost}g",
    sheet_crafted_from: "合成配方",
    sheet_base_comp: "基础配件",
    sheet_base_buy: "在商店中直接购买，价格 <strong>{cost}g</strong>。",
    sheet_builds_into: "可升级为",
    sheet_antique: "古董",
    sheet_properties: "属性与效果",
    sheet_unwish: "★ 移出心愿单",
    sheet_wish: "☆ 加入心愿单",
    sheet_unban: "↩ 恢复推荐",
    sheet_ban: "✕ 本局不推荐",
    sheet_err: "错误：{msg}",
    sheet_recipe: "卷轴（{name}）",
    sheet_owned: "✓ 已有",
    toast_unwished: "已移出目标方案",
    toast_wished: "已加入目标方案 ★",
    toast_unbanned: "已恢复推荐该物品",
    toast_banned: "本局已隐藏该物品",
    toast_hero_selected: "已选择英雄",
    strat_active: "当前方案",
    toast_strat_applied: "已应用策略：{name}",
    inv_empty: "物品栏暂无装备",
    quick_meta_title: "⚙️ 局外养成：下一步加点",
    quick_meta_all: "完整天赋树 (64)",
    quick_meta_got: "✓ 已点",
    cogs_loading: "正在加载奇特交换天赋树...",
    cogs_price: "消耗：<strong>{cost} 点</strong>",
    cogs_mark: "✓ 标记已点",
    cogs_title: "⚙️ 奇特交换（齿轮）",
    cogs_tree_title: "8×8 天赋树（点击标记已解锁）",
    cogs_reset: "重置",
    cogs_heroes_title: "🦸 100 ⚙️ 英雄解锁优先级",
    cogs_tips_title: "💡 刷齿轮技巧与攻略",
    cogs_profile_title: "🎯 英雄与流派选择",
    cogs_hero_auto: "✨ 自动（跟随对局 / 通用）",
    cogs_profile_hint: "选择英雄与流派（法师/物理/坦克/辅助/混合）——天赋树加点顺序与洗点建议将实时重排。",
    confirm_reset_cogs: "确定要重置所有奇特交换标记吗？",
    toast_cogs_reset: "已重置标记",
    key_set: "已设置 ({masked})",
    key_not_set: "未设置！",
    hk_active: "已生效：{hk}",
    db_counts: "{heroes} 英雄 · {antiques} 古董 · {items} 物品 · {souvenirs} 纪念品",
    qr_no_addrs: "未检测到局域网地址",
    scan_uploading: "正在分析上传的截图...",
    confirm_reset_run: "确定重置物品栏与本局进度？",
    toast_run_reset: "本局已重置",
    toast_settings_saved: "设置已保存",
    toast_db_rebuilt: "数据库与图标已更新！",
    toast_lang_changed: "已切换为简体中文",
    screens: {
      shop: "商店",
      souvenir_choice: "炸毛怪",
      augment_choice: "强化槽位",
      event_choice: "NPC 事件",
      strange_exchange: "奇特交换",
      hero_select: "选择英雄",
      gameplay: "战斗中",
      sideshow: "杂耍小游戏",
      other: "界面",
    },
    action_modes: {
      BUY_ITEMS: "🛒 购买",
      REROLL_FIRST: "🎲 刷新商店",
      SKIP_AND_SAVE: "💰 存钱",
      PICK_CARD: "🎴 选择",
      SOCKET_AUGMENT: "💎 镶嵌强化",
      PREGAME_PLAN: "🎯 战前策略",
    },
    verdicts: {
      MUST_BUY: "必买",
      BUY: "推荐",
      CONSIDER: "视情况",
      SKIP: "跳过",
    },
    diffs: { 1: "小丑", 2: "王牌小丑", 3: "宫廷小丑", 4: "花衣小丑", 5: "木偶王", 6: "疯狂 (∞)" },
  },

  "zh-TW": {
    doc_title: "DotaHelper · 瘋狂遊樂園",
    tip_live_pill: "暫停 / 恢復即時分析",
    waiting_dota: "等待 Dota 2...",
    tip_wakelock: "保持螢幕常亮",
    tip_settings: "設定與 QR 碼",
    scan_asking: "正在詢問 AI...",
    build_hero_allies: "英雄與隊友",
    hero_search_ph: "搜尋英雄...",
    manual_allies: "手動選擇隊友",
    plan_strategies: "出裝方案與策略",
    strat_auto: "自動",
    inv_souvenirs: "物品欄與紀念品",
    btn_reset: "重設",
    banned_items_hint: "已隱藏物品（點擊恢復）：",
    hero_pool: "英雄物品池（願望清單）",
    pool_antiques: "古董",
    pool_items: "物品",
    pool_souvenirs: "紀念品",
    dock_live: "即時",
    dock_build: "出裝",
    dock_cogs: "奇異交換",
    tip_ask_ai: "將目前畫面與完整對戰脈絡傳送給 AI 取得建議",
    settings_title: "設定",
    set_language: "語言 / Language",
    set_live_watch: "Dota 2 即時分析",
    set_scan_interval: "螢幕掃描間隔",
    opt_int_05: "0.5 秒（極速回應）",
    opt_int_10: "1.0 秒（推薦）",
    opt_int_15: "1.5 秒（均衡）",
    opt_int_20: "2.0 秒（節能）",
    opt_int_30: "3.0 秒（最低負載）",
    set_ai_model: "AI 模型（🧠 按鈕）",
    opt_model_sol: "gpt-6.2-sol（智慧）",
    opt_model_luna: "gpt-6-luna（快速）",
    set_hotkey: "電腦快捷鍵",
    set_api_key: "OpenAI API Key",
    api_key_ph: "sk-...（留空則維持不變）",
    set_proxy: "OpenAI 代理（選填）",
    proxy_ph: "留空 = 直連",
    btn_save: "儲存",
    qr_summary: "手機連線 QR 碼",
    db_upload_summary: "資料庫與手動截圖測試",
    btn_rebuild_db: "重建 Dota 2 資料庫",
    btn_rebuilding: "更新中...",
    btn_upload_screen: "📁 上傳截圖",
    wake_off: "已恢復正常休眠",
    wake_unsupported: "此瀏覽器不支援螢幕常亮 (Wake Lock)",
    wake_on: "螢幕將保持常亮 ☀️",
    scan_ai_ctx: "AI 正在分析畫面與完整脈絡...",
    scan_hotkey: "電腦快捷鍵 — 掃描中...",
    scan_working: "分析中...",
    scan_ai_done: "🧠 AI 建議已完成",
    scan_done: "完成！",
    scan_error: "分析錯誤",
    scan_timer_fmt: "{sec} 秒 · 截圖 + 陣容 + 出裝 + 技能",
    err_load: "載入錯誤：{msg}",
    err_hero_load: "無法載入英雄：{msg}",
    hdr_paused: "⏸ 已暫停 · 點擊恢復即時",
    hdr_lvl: " · Lv.{lvl}",
    hdr_exchange: "⚙️ 奇異交換 · {cnt}/64",
    hdr_menu: "Dota 2 · 選擇英雄",
    toast_live_paused: "即時監控已暫停 ⏸",
    toast_live_resumed: "即時監控已恢復 ⚡",
    scan_sending_ai: "正在傳送截圖與完整脈絡給 AI...",
    btn_show_last_match: "檢視上一場對戰",
    wait_title: "等待啟動 Dota 2...",
    wait_desc: "啟動 Dota 2 並進入「瘋狂遊樂園」——系統將自動偵測並即時顯示建議。",
    exch_syncing: "正在從 Dota 2 同步奇異交換天賦樹...",
    exch_unspent: "✨ 有未分配點數！",
    exch_next_pt: "下一點：{cogs} ⚙️",
    exch_all_maxed: "🏆 全部 64 個奇異交換節點已完全點滿！",
    exch_live_title: "⚙️ 奇異交換 · 即時同步",
    exch_live_read: "⚡ 已從 Dota 2 讀取：<strong>{cnt}/64</strong> 節點 · <strong>{spent}</strong>/{total} 點",
    exch_open_tree: "開啟完整 8×8 天賦樹與英雄解鎖指南 →",
    pts_unit: "點",
    menu_pick_title: "這場該選哪位英雄？",
    menu_dota_open: "Dota 2 執行中",
    menu_pick_hint: "勾選隊友已選的英雄——為你推薦最佳陣容搭配（或在選角畫面點擊 <strong>🧠</strong>）。",
    menu_allies_picked: "隊友已選英雄（{cnt}/3）",
    menu_auto_hint: "進入第一關後，英雄、隊友、技能與商店將自動同步。",
    draft_detecting: "正在偵測隊友...",
    draft_balanced: "⚖️ 均衡",
    skill_maxed: "✓ 技能已滿級",
    skill_talents: "屬性 / +等級強化",
    skill_level_now: "⬆️ 立即點技：",
    skill_next: "下一級：",
    skill_lvl_short: "Lv.{lvl}",
    skill_aug_tip: "若拿到該技能的強力強化，點擊標記優先主升",
    badge_wishlist: "★ 願望清單",
    combat_title: "⚔️ 戰鬥中",
    combat_slots: "即時 · {cnt}/6 格",
    combat_hint: "打開商店、小皮或強化視窗後，建議會即時出現。隨時點擊 <strong>🧠</strong> 即可向 AI 提問。",
    ms_unit: "毫秒",
    pin_unpin: "🔓 取消釘選",
    pin_keep: "📌 保持釘選",
    pin_pin: "📌 釘選",
    reroll_yes: "建議重骰：",
    reroll_no: "保留金幣：",
    skip_toggle: "跳過 ({cnt}) ▾",
    npc_ai_hint: "👉 點擊右下角 🧠 讓 AI 解讀稀有事件文字。",
    verdict_default: "選擇最佳選項",
    limited_offer: "限時優惠",
    shop_augment: "商店強化",
    price_unknown: "確認價格",
    slot_done: "已合成",
    target_build_title: "🧭 目標六神裝（點擊裝備檢視合成樹）",
    sheet_loading: "正在載入合成樹...",
    sheet_in_inv: "✓ 已持有",
    sheet_remaining: "{pct}% · 還差 {cost}g",
    sheet_crafted_from: "合成配方",
    sheet_base_comp: "基礎配件",
    sheet_base_buy: "可於商店直接購買，價格 <strong>{cost}g</strong>。",
    sheet_builds_into: "可升級為",
    sheet_antique: "古董",
    sheet_properties: "屬性與效果",
    sheet_unwish: "★ 移出願望清單",
    sheet_wish: "☆ 加入願望清單",
    sheet_unban: "↩ 恢復推薦",
    sheet_ban: "✕ 本場不推薦",
    sheet_err: "錯誤：{msg}",
    sheet_recipe: "捲軸（{name}）",
    sheet_owned: "✓ 已有",
    toast_unwished: "已移出目標方案",
    toast_wished: "已加入目標方案 ★",
    toast_unbanned: "已恢復推薦該物品",
    toast_banned: "本場已隱藏該物品",
    toast_hero_selected: "已選擇英雄",
    strat_active: "使用中",
    toast_strat_applied: "已套用策略：{name}",
    inv_empty: "物品欄目前為空",
    quick_meta_title: "⚙️ 場外升級：下一步加點",
    quick_meta_all: "完整天賦樹 (64)",
    quick_meta_got: "✓ 已點",
    cogs_loading: "正在載入奇異交換天賦樹...",
    cogs_price: "花費：<strong>{cost} 點</strong>",
    cogs_mark: "✓ 標記已點",
    cogs_title: "⚙️ 奇異交換（齒輪）",
    cogs_tree_title: "8×8 天賦樹（點擊標記已解鎖）",
    cogs_reset: "重設",
    cogs_heroes_title: "🦸 100 ⚙️ 英雄解鎖優先順序",
    cogs_tips_title: "💡 刷齒輪技巧與攻略",
    cogs_profile_title: "🎯 英雄與流派選擇",
    cogs_hero_auto: "✨ 自動（跟隨對戰 / 通用）",
    cogs_profile_hint: "選擇英雄與流派（法師/物理/坦克/輔助/混合）——天賦樹加點順序與洗點建議將即時重排。",
    confirm_reset_cogs: "確定要重設所有奇異交換標記嗎？",
    toast_cogs_reset: "已重設標記",
    key_set: "已設定 ({masked})",
    key_not_set: "未設定！",
    hk_active: "已啟用：{hk}",
    db_counts: "{heroes} 英雄 · {antiques} 古董 · {items} 物品 · {souvenirs} 紀念品",
    qr_no_addrs: "未偵測到區域網路位址",
    scan_uploading: "正在分析上傳的截圖...",
    confirm_reset_run: "確定要重設物品欄與目前對戰嗎？",
    toast_run_reset: "對戰已重設",
    toast_settings_saved: "設定已儲存",
    toast_db_rebuilt: "資料庫與圖示已更新！",
    toast_lang_changed: "已切換為繁體中文",
    screens: {
      shop: "商店",
      souvenir_choice: "小皮",
      augment_choice: "強化插槽",
      event_choice: "NPC 事件",
      strange_exchange: "奇異交換",
      hero_select: "選擇英雄",
      gameplay: "戰鬥中",
      sideshow: "雜耍小遊戲",
      other: "畫面",
    },
    action_modes: {
      BUY_ITEMS: "🛒 購買",
      REROLL_FIRST: "🎲 重骰商店",
      SKIP_AND_SAVE: "💰 存錢",
      PICK_CARD: "🎴 選擇",
      SOCKET_AUGMENT: "💎 鑲嵌強化",
      PREGAME_PLAN: "🎯 戰前策略",
    },
    verdicts: {
      MUST_BUY: "必買",
      BUY: "推薦",
      CONSIDER: "視情況",
      SKIP: "跳過",
    },
    diffs: { 1: "小丑", 2: "鬼牌小丑", 3: "宮廷小丑", 4: "花衣小丑", 5: "傀儡王", 6: "瘋狂 (∞)" },
  },
};

const VERDICT_CLASSES = {
  MUST_BUY: "badge-emerald",
  BUY: "badge-sky",
  CONSIDER: "badge-amber",
  SKIP: "badge-muted",
};

const state = {
  meta: null,
  heroes: [],
  settings: null,
  lastLang: null,
  hotkey: null,
  addresses: [],
  selectedAddrIdx: 0,
  run: null,
  wishlistPlan: null,
  targetBuildPlan: [],
  inventoryDetailed: [],
  ownedSouvenirsDetailed: [],
  draftAnalysis: null,
  skillAdvice: null,
  live: { status: "waiting_dota", enabled: true, paused: false, interval_sec: 1.0, has_frame: false },
  heroDetail: null,
  activeTab: "live",
  activePoolTab: "antiques",
  scanning: false,
  forceShowLastMatch: false,
  currentSheetItemId: null,
  ws: null,
  wakeLock: null,
  wakeLockWanted: false,
  metaTree: null,
  mysteryBox: null,
  sideshowAssist: null,
  huntMode: false,
  collection: null,
  history: null,
  progressSubTab: "collection",
  collectionCat: "achievements",
};

Object.assign(I18N.en, {
  wake_lan: "Keeping the screen awake requires a secure connection in this browser.",
  mb_title: "🎪 Mystery Shuffle",
  mb_revealing: "Memorizing...",
  mb_boxes: "24/24 saved",
  mb_shuffling: "Shuffling {step}/{total}",
  mb_ready: "✅ Map Ready!",
  mb_life: "LIFE",
  mb_tome: "TOME",
  mb_hint_track: "Tracking all 24 boxes at 60 FPS — don't Alt-Tab during the shuffle.",
  mb_hint_ready: "Pick ♥ Life, ★ Tomes, and 500g bags! Opened boxes fade out automatically.",
  hc_title: "🎯 Hero Cannonball",
  hc_life_alert: "♥ LIFE ON FIELD!",
  hc_tome_alert: "★ TOME +3 SPOTTED",
  hc_active: "60 FPS Lead Aim",
  hc_best_combo: "Best shot: {combo}× combo (+{val}g)",
  hc_best_life: "Best shot: ♥ EXTRA LIFE!",
  hc_best_tome: "Best shot: ★ TOME (+3 stats)",
  hc_best_gold: "Best shot: ★ Golden Duck (+250g)",
  hc_hint: "Aim at the overlay lead reticle (⊕) — it predicts ballistic flight time and shifts away from Red Ducks (-100g).",
  rg_title: "🎪 Globetrotting",
  rg_hurricane_now: "🌪️ FINAL HURRICANE!",
  rg_hurricane_soon: "⚠️ Hurricane in {sec}s",
  rg_wind_now: "🌪️ Wind ({sec}s)",
  rg_life_spotted: "♥ LIFE DROPPING!",
  rg_life_window: "🔥 Life Window (10–30s)",
  rg_life_eta: "♥ Life in {sec}s",
  rg_dash_ready: "⚡ Dash Ready",
  rg_dash_cd: "⏳ Dash {sec}s",
  rg_bombs: "💣 {n} bombs",
  rg_hint: "Stay near the center before the final 700-speed hurricane! Watch the overlay for Life/Tome beacons and safe deck spots.",
  uni_title: "🚲 Unicycle Derby",
  uni_boost_ready: "⚡ Boost (Q) Ready!",
  uni_boost_cd: "⏳ Boost {sec}s",
  uni_bananas: "🍌 {n} peels",
  uni_hint: "Spam Speed Boost (Q, 5s CD) on straights, dodge yellow banana peels (1.5s stun), and avoid wall crashes (1s stun).",
  bal_title: "🪢 Balance Act",
  bal_back_eta: "⚠️ Rear daggers in {sec}s!",
  bal_back_on: "🗡️ Rear daggers active",
  bal_life_spotted: "♥ LIFE ON ROPE!",
  bal_life_window: "🔥 Life Window (15–35s)",
  bal_life_eta: "♥ Life in {sec}s",
  bal_shield_ready: "🛡️ Shield (W) Ready",
  bal_shield_cd: "⏳ Shield {sec}s",
  bal_hint: "Rear daggers start at 5s. Save Shield (W, 12s CD / 2s) for double volleys and keep all 3 tries (+600g)!",
  brawl_title: "⚔️ Big Top Brawl",
  brawl_final: "🔥 FINAL {sec}s — DUMP MAX DMG!",
  brawl_clump: "⚔️ CLUMP CENTER — DMG = TEAM GOLD!",
  brawl_hint: "ALL gold goes to the whole team (+20g per 100 dmg)! NEVER kite or pop BKB/invulnerability — clump all 4 in center, heal/lifesteal/Blade Mail and deal non-stop AoE!",
  dock_progress: "Progress",
  badge_col_new: "🏆 NEW!",
  prog_hunt_title: "🏆 Collection Hunter Mode",
  prog_hunt_desc: "Boosts & highlights uncollected souvenirs and Antiques in Shop, choices & in-game overlay.",
  prog_loading: "Loading...",
  prog_on: "ON",
  prog_off: "OFF",
  prog_sub_col: "🏆 Collection",
  prog_sub_hist: "📊 Run History",
  prog_heroes: "Heroes",
  prog_heroes_sync_hint: "Hover the Difficulty 5 Puppet King Hero Challenge achievement in Dota 2's Strange Exchange to auto-sync — uncleared heroes (★) also show on the Hero Pick overlay!",
  prog_hero_unwon: "★ Uncleared (5+)",
  prog_hero_won: "✓ Cleared (5+)",
  prog_relics: "Antiques",
  prog_souvs: "Souvenirs",
  prog_achs: "Achievements",
  prog_active_run: "Active Run",
  prog_btn_win: "✅ Victory",
  prog_btn_loss: "💀 Defeat",
  prog_runs: "Runs",
  prog_winrate: "Winrate",
  prog_avg_time: "Avg Time",
  prog_top_heroes: "Top Heroes",
  prog_top_souvs: "Top Winning Souvenirs",
  prog_recent_runs: "Recent Runs",
  prog_no_runs: "No completed runs yet — finish a run or tap Victory / Defeat above!",
  prog_outcome_win: "WIN",
  prog_outcome_loss: "LOSS",
  prog_outcome_finished: "DONE",
  prog_delete: "🗑",
});
Object.assign(I18N.ru, {
  wake_lan: "Для удержания экрана этому браузеру нужно защищённое соединение.",
  mb_title: "🎪 Игра в ящики",
  mb_revealing: "Запоминаем...",
  mb_boxes: "24/24 записано",
  mb_shuffling: "Перемешивание {step}/{total}",
  mb_ready: "✅ Карта готова!",
  mb_life: "ЖИЗНЬ",
  mb_tome: "ТОМ",
  mb_hint_track: "Отслеживаем все 24 ящика в 60 FPS — не сворачивай игру во время перемешивания.",
  mb_hint_ready: "Забирай ♥ Жизнь, ★ Томы и мешки по 500! Открытые ящики отмечаются автоматически.",
  hc_title: "🎯 Геройский залп",
  hc_life_alert: "♥ ЖИЗНЬ НА ПОЛЕ!",
  hc_tome_alert: "★ ТОМ +3 НА ПОЛЕ",
  hc_active: "Прицел 60 FPS",
  hc_best_combo: "Лучший выстрел: комбо ×{combo} (+{val}g)",
  hc_best_life: "Лучший выстрел: ♥ ДОП. ЖИЗНЬ!",
  hc_best_tome: "Лучший выстрел: ★ ТОМ (+3 ко всем статам)",
  hc_best_gold: "Лучший выстрел: ★ Золотая утка (+250g)",
  hc_hint: "Стреляй по маркеру упреждения (⊕) на оверлее — он учитывает время полёта и уводит выстрел от красных уток (-100g).",
  rg_title: "🎪 Катание на мяче",
  rg_hurricane_now: "🌪️ ФИНАЛЬНЫЙ УРАГАН!",
  rg_hurricane_soon: "⚠️ Ураган через {sec}с",
  rg_wind_now: "🌪️ Ветер ({sec}с)",
  rg_life_spotted: "♥ ЖИЗНЬ ПАДАЕТ!",
  rg_life_window: "🔥 Окно жизни (10–30с)",
  rg_life_eta: "♥ Жизнь через {sec}с",
  rg_dash_ready: "⚡ Рывок готов",
  rg_dash_cd: "⏳ Рывок {sec}с",
  rg_bombs: "💣 Бомб: {n}",
  rg_hint: "Перед финальным ураганом (700) держись центра! Оверлей подсвечивает Жизнь, Тома, таймеры бомб и безопасную зону.",
  uni_title: "🚲 Одноколёсное дерби",
  uni_boost_ready: "⚡ Ускорение (Q) готово!",
  uni_boost_cd: "⏳ Ускорение {sec}с",
  uni_bananas: "🍌 Бананов: {n}",
  uni_hint: "Жми Ускорение (Q, 5с) по КД на прямых, объезжай бананы (стан 1.5с) и не врезайся в стены (стан 1с).",
  bal_title: "🪢 Поиск баланса",
  bal_back_eta: "⚠️ Кинжалы сзади через {sec}с!",
  bal_back_on: "🗡️ Кинжалы с обеих сторон",
  bal_life_spotted: "♥ ЖИЗНЬ НА КАНАТЕ!",
  bal_life_window: "🔥 Окно жизни (15–35с)",
  bal_life_eta: "♥ Жизнь через {sec}с",
  bal_shield_ready: "🛡️ Щит (W) готов",
  bal_shield_cd: "⏳ Щит {sec}с",
  bal_hint: "Через 5с полетят кинжалы сзади. Держи Щит (W, 12с КД / 2с) под двойной залп и береги все 3 попытки (+600g)!",
  brawl_title: "⚔️ Цирковое побоище",
  brawl_final: "🔥 ФИНАЛ {sec}с — ДОЖИМАЙ УРОН!",
  brawl_clump: "⚔️ В ЦЕНТР! УРОН = ЗОЛОТО ВСЕМ",
  brawl_hint: "ВСЁ золото идёт всей команде (+20g за 100 урона)! НЕ кайти и НЕ жми БКБ/неуяз — сбейтесь вчетвером в центр, жмите хил/лайфстил/Blade Mail и вливайте AoE нон-стоп!",
  dock_progress: "Прогресс",
  badge_col_new: "🏆 НОВОЕ!",
  prog_hunt_title: "🏆 Охота за коллекцией",
  prog_hunt_desc: "Поднимает и подсвечивает несобранные сувениры и реликвии в лавке, выборах и оверлее.",
  prog_loading: "Загрузка...",
  prog_on: "ВКЛ",
  prog_off: "ВЫКЛ",
  prog_sub_col: "🏆 Коллекция",
  prog_sub_hist: "📊 История забегов",
  prog_heroes: "Герои",
  prog_heroes_sync_hint: "Наведи на достижение «Король кукол 5+ за каждого героя» в Странном обмене Dota 2 для автосинхронизации — непройденные герои (★) видны прямо на экране пика!",
  prog_hero_unwon: "★ Ещё не пройден (5+)",
  prog_hero_won: "✓ Пройден (5+)",
  prog_relics: "Реликвии",
  prog_souvs: "Сувениры",
  prog_achs: "Достижения",
  prog_active_run: "Текущий забег",
  prog_btn_win: "✅ Победа",
  prog_btn_loss: "💀 Поражение",
  prog_runs: "Забеги",
  prog_winrate: "Винрейт",
  prog_avg_time: "Среднее",
  prog_top_heroes: "Топ героев",
  prog_top_souvs: "Лучшие сувениры",
  prog_recent_runs: "Последние забеги",
  prog_no_runs: "Забегов пока нет — сыграй матч или отметь Победу / Поражение выше!",
  prog_outcome_win: "ПОБЕДА",
  prog_outcome_loss: "ПОРАЖ.",
  prog_outcome_finished: "ЗАВЕРШ.",
  prog_delete: "🗑",
});
Object.assign(I18N["zh-CN"], {
  wake_lan: "此浏览器需要安全连接才能保持屏幕常亮。",
  mb_title: "🎪 神秘宝箱",
  mb_revealing: "记忆奖励中...",
  mb_boxes: "已记录 24/24",
  mb_shuffling: "洗牌中 {step}/{total}",
  mb_ready: "✅ 地图就绪！",
  mb_life: "生命",
  mb_tome: "宝典",
  mb_hint_track: "正在以 60 FPS 追踪全部 24 个宝箱，请勿在洗牌时切屏。",
  mb_hint_ready: "优先开启 ♥ 生命、★ 宝典和 500 金币袋！已开启的箱子会自动变暗。",
  hc_title: "🎯 英雄炮弹",
  hc_life_alert: "♥ 发现额外生命！",
  hc_tome_alert: "★ 发现属性书 +3",
  hc_active: "60 FPS 提前量",
  hc_best_combo: "最佳落点：{combo}连击 (+{val}g)",
  hc_best_life: "最佳落点：♥ 额外生命！",
  hc_best_tome: "最佳落点：★ 属性书 (+3 全属性)",
  hc_best_gold: "最佳落点：★ 金鸭 (+250g)",
  hc_hint: "瞄准悬浮层上的提前量准星 (⊕)，自动计算飞行时间并避开红鸭 (-100g)。",
  rg_title: "🎪 滚球杂技",
  rg_hurricane_now: "🌪️ 终极飓风！",
  rg_hurricane_soon: "⚠️ {sec}秒后飓风",
  rg_wind_now: "🌪️ 强风 ({sec}s)",
  rg_life_spotted: "♥ 生命掉落中！",
  rg_life_window: "🔥 生命窗口 (10–30s)",
  rg_life_eta: "♥ {sec}s 后刷生命",
  rg_dash_ready: "⚡ 冲刺就绪",
  rg_dash_cd: "⏳ 冲刺 {sec}s",
  rg_bombs: "💣 炸弹: {n}",
  rg_hint: "终极飓风前保持居中！悬浮层会标记生命、属性书、炸弹倒计时和安全区域。",
  uni_title: "🚲 独轮车大赛",
  uni_boost_ready: "⚡ 加速 (Q) 就绪！",
  uni_boost_cd: "⏳ 加速 {sec}s",
  uni_bananas: "🍌 香蕉皮: {n}",
  uni_hint: "直道卡 CD 用加速 (Q, 5s)，避开香蕉皮（眩晕 1.5s）和墙壁碰撞（眩晕 1s）。",
  bal_title: "🪢 走钢丝",
  bal_back_eta: "⚠️ {sec}s 后背后飞刀！",
  bal_back_on: "🗡️ 双面飞刀已开启",
  bal_life_spotted: "♥ 钢丝刷出生命！",
  bal_life_window: "🔥 生命窗口 (15–35s)",
  bal_life_eta: "♥ {sec}s 后刷生命",
  bal_shield_ready: "🛡️ 护盾 (W) 就绪",
  bal_shield_cd: "⏳ 护盾 {sec}s",
  bal_hint: "5 秒后背后开始飞刀！留好护盾 (W, 12s CD) 挡双飞刀，保住 3 次机会 (+600g)！",
  brawl_title: "⚔️ 马戏团大乱斗",
  brawl_final: "🔥 冲刺 {sec}s — 全力输出！",
  brawl_clump: "⚔️ 中路抱团！伤害 = 全队金币",
  brawl_hint: "所有金币全队共享（每 100 伤害 +20g）！别风筝、别开 BKB/无敌——四人中路抱团，开治疗/吸血/刃甲猛打 AoE！",
  dock_progress: "进度",
  badge_col_new: "🏆 新收藏!",
  prog_hunt_title: "🏆 收藏猎手模式",
  prog_hunt_desc: "在商店、纪念品选择与屏幕悬浮层中高亮并优先推荐未解锁的纪念品和古物。",
  prog_loading: "加载中...",
  prog_on: "开启",
  prog_off: "关闭",
  prog_sub_col: "🏆 收藏与成就",
  prog_sub_hist: "📊 历史战绩",
  prog_heroes: "英雄通关",
  prog_heroes_sync_hint: "在 Dota 2 奇特交换中将鼠标悬停于「难度 5 傀儡之王全英雄挑战」成就即可自动同步——未通关英雄 (★) 会直接显示在选人界面悬浮层！",
  prog_hero_unwon: "★ 未通关 (5+)",
  prog_hero_won: "✓ 已通关 (5+)",
  prog_relics: "古物图鉴",
  prog_souvs: "纪念品",
  prog_achs: "官方成就",
  prog_active_run: "当前对局",
  prog_btn_win: "✅ 标记胜利",
  prog_btn_loss: "💀 标记失败",
  prog_runs: "总局数",
  prog_winrate: "胜率",
  prog_avg_time: "均时",
  prog_top_heroes: "常用英雄",
  prog_top_souvs: "高胜率纪念品",
  prog_recent_runs: "近期对局",
  prog_no_runs: "暂无战绩——完成对局或点击上方标记胜负！",
  prog_outcome_win: "胜利",
  prog_outcome_loss: "失败",
  prog_outcome_finished: "结束",
  prog_delete: "🗑",
});
Object.assign(I18N["zh-TW"], {
  wake_lan: "此瀏覽器需要安全連線才能保持螢幕常亮。",
  mb_title: "🎪 神秘寶箱",
  mb_revealing: "記憶獎勵中...",
  mb_boxes: "已記錄 24/24",
  mb_shuffling: "洗牌中 {step}/{total}",
  mb_ready: "✅ 地圖就緒！",
  mb_life: "生命",
  mb_tome: "寶典",
  mb_hint_track: "正在以 60 FPS 追蹤全部 24 個寶箱，洗牌時請勿切換視窗。",
  mb_hint_ready: "優先開啟 ♥ 生命、★ 寶典與 500 金幣袋！已開啟的箱子會自動變暗。",
  hc_title: "🎯 英雄砲彈",
  hc_life_alert: "♥ 發現額外生命！",
  hc_tome_alert: "★ 發現屬性書 +3",
  hc_active: "60 FPS 提前量",
  hc_best_combo: "最佳落點：{combo}連擊 (+{val}g)",
  hc_best_life: "最佳落點：♥ 額外生命！",
  hc_best_tome: "最佳落點：★ 屬性書 (+3 全屬性)",
  hc_best_gold: "最佳落點：★ 金鴨 (+250g)",
  hc_hint: "瞄準懸浮層上的提前量準星 (⊕)，自動計算飛行時間並避開紅鴨 (-100g)。",
  rg_title: "🎪 滾球雜技",
  rg_hurricane_now: "🌪️ 終極颶風！",
  rg_hurricane_soon: "⚠️ {sec}秒後颶風",
  rg_wind_now: "🌪️ 強風 ({sec}s)",
  rg_life_spotted: "♥ 生命掉落中！",
  rg_life_window: "🔥 生命窗口 (10–30s)",
  rg_life_eta: "♥ {sec}s 後刷生命",
  rg_dash_ready: "⚡ 衝刺就緒",
  rg_dash_cd: "⏳ 衝刺 {sec}s",
  rg_bombs: "💣 炸彈: {n}",
  rg_hint: "終極颶風前保持居中！懸浮層會標記生命、屬性書、炸彈倒數計時與安全區域。",
  uni_title: "🚲 獨輪車大賽",
  uni_boost_ready: "⚡ 加速 (Q) 就緒！",
  uni_boost_cd: "⏳ 加速 {sec}s",
  uni_bananas: "🍌 香蕉皮: {n}",
  uni_hint: "直道卡 CD 用加速 (Q, 5s)，避開香蕉皮（暈眩 1.5s）與撞牆（暈眩 1s）。",
  bal_title: "🪢 走鋼絲",
  bal_back_eta: "⚠️ {sec}s 後背後飛刀！",
  bal_back_on: "🗡️ 雙面飛刀已開啟",
  bal_life_spotted: "♥ 鋼絲刷出生命！",
  bal_life_window: "🔥 生命窗口 (15–35s)",
  bal_life_eta: "♥ {sec}s 後刷生命",
  bal_shield_ready: "🛡️ 護盾 (W) 就緒",
  bal_shield_cd: "⏳ 護盾 {sec}s",
  bal_hint: "5 秒後背後開始飛刀！留好護盾 (W, 12s CD) 擋雙飛刀，保住 3 次機會 (+600g)！",
  brawl_title: "⚔️ 馬戲團大亂鬥",
  brawl_final: "🔥 衝刺 {sec}s — 全力輸出！",
  brawl_clump: "⚔️ 中路抱團！傷害 = 全隊金幣",
  brawl_hint: "所有金幣全隊共享（每 100 傷害 +20g）！別風箏、別開 BKB/無敵——四人中路抱團，開治療/吸血/刃甲猛打 AoE！",
  dock_progress: "進度",
  badge_col_new: "🏆 新收藏!",
  prog_hunt_title: "🏆 收藏獵手模式",
  prog_hunt_desc: "在商店、紀念品選擇與螢幕懸浮層中高亮並優先推薦未解鎖的紀念品和古物。",
  prog_loading: "載入中...",
  prog_on: "開啟",
  prog_off: "關閉",
  prog_sub_col: "🏆 收藏與成就",
  prog_sub_hist: "📊 歷史戰績",
  prog_heroes: "英雄通關",
  prog_heroes_sync_hint: "在 Dota 2 奇異交換中將滑鼠懸停於「難度 5 傀儡之王全英雄挑戰」成就即可自動同步——未通關英雄 (★) 會直接顯示在選角介面懸浮層！",
  prog_hero_unwon: "★ 未通關 (5+)",
  prog_hero_won: "✓ 已通關 (5+)",
  prog_relics: "古物圖鑑",
  prog_souvs: "紀念品",
  prog_achs: "官方成就",
  prog_active_run: "目前對局",
  prog_btn_win: "✅ 標記勝利",
  prog_btn_loss: "💀 標記失敗",
  prog_runs: "總局數",
  prog_winrate: "勝率",
  prog_avg_time: "均時",
  prog_top_heroes: "常用英雄",
  prog_top_souvs: "高勝率紀念品",
  prog_recent_runs: "近期對局",
  prog_no_runs: "暫無戰績——完成對局或點擊上方標記勝負！",
  prog_outcome_win: "勝利",
  prog_outcome_loss: "失敗",
  prog_outcome_finished: "結束",
  prog_delete: "🗑",
});

Object.assign(I18N.en,{vision_missing:"Missing vision resource:"});
Object.assign(I18N.ru,{vision_missing:"Не найден ресурс распознавания:"});
Object.assign(I18N["zh-CN"],{vision_missing:"缺少识别资源："});
Object.assign(I18N["zh-TW"],{vision_missing:"缺少辨識資源："});
function normLang(code) {
  const s = String(code || "").trim().toLowerCase().replace(/_/g, "-");
  if (s === "ru" || s.startsWith("ru-")) return "ru";
  if (s === "zh-tw" || s === "zh-hk" || s === "zh-mo" || s.includes("hant") || s === "tchinese") return "zh-TW";
  if (s === "zh" || s.startsWith("zh-") || s === "schinese") return "zh-CN";
  if (s === "en" || s.startsWith("en-")) return "en";
  return "en";
}

function curLang() {
  if (state.settings?.language) return normLang(state.settings.language);
  return normLang(navigator.language || "en");
}

function dict() {
  return I18N[curLang()] || I18N.en;
}

function t(key, vars = null) {
  const d = dict();
  let str = d[key] ?? I18N.en[key] ?? key;
  if (vars) {
    for (const [k, v] of Object.entries(vars)) {
      str = str.replaceAll(`{${k}}`, String(v ?? ""));
    }
  }
  return str;
}

function locName(obj) {
  if (!obj) return "";
  return obj.name || obj.name_ru || obj.name_en || "";
}

function locDesc(obj) {
  if (!obj) return "";
  return obj.description || obj.description_ru || obj.description_en || "";
}

function locReason(obj) {
  if (!obj) return "";
  return obj.reason || obj.reason_ru || "";
}

function locBranch(obj) {
  if (!obj) return "";
  return obj.branch_name || obj.branch_ru || obj.branch || "";
}

function locSummary(obj) {
  if (!obj) return "";
  return obj.summary || obj.summary_ru || "";
}

function applyStaticI18n() {
  const lang = curLang();
  document.documentElement.lang = lang;
  const wake = document.getElementById("btnWakeLock");
  const wakeAvailable = window.isSecureContext && "wakeLock" in navigator;
  wake.disabled = !wakeAvailable;
  document.getElementById("wakeAvailability").textContent = wakeAvailable ? "" : t("wake_lan");
  document.title = t("doc_title");
  document.querySelectorAll("[data-i18n]").forEach((el) => {
    const key = el.getAttribute("data-i18n");
    if (key) el.textContent = t(key);
  });
  document.querySelectorAll("[data-i18n-placeholder]").forEach((el) => {
    const key = el.getAttribute("data-i18n-placeholder");
    if (key) el.setAttribute("placeholder", t(key));
  });
  document.querySelectorAll("[data-i18n-title]").forEach((el) => {
    const key = el.getAttribute("data-i18n-title");
    if (!key) return;
    const label = el === wake && !wakeAvailable ? t("wake_lan") : t(key);
    el.setAttribute("title", label);
    if (el.querySelector(".hud-icon")) el.setAttribute("aria-label", label);
  });
}

function esc(str) {
  return String(str ?? "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&#39;");
}

async function api(url, opts = {}) {
  const res = await fetch(url, opts);
  let data = null;
  try { data = await res.json(); } catch {}
  if (!res.ok) {
    throw new Error((data && (data.detail || data.error)) || `HTTP ${res.status}`);
  }
  return data;
}

let toastTimer = null;
function showToast(msg, isError = false) {
  const el = document.getElementById("toast");
  if (!el) return;
  el.textContent = msg;
  el.classList.remove("hidden", "error");
  if (isError) el.classList.add("error");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.add("hidden"), isError ? 4200 : 2200);
}

/* ---------- Screen Wake Lock ---------- */
async function toggleWakeLock() {
  if (state.wakeLock) {
    state.wakeLockWanted = false;
    try { await state.wakeLock.release(); } catch {}
    state.wakeLock = null;
    document.getElementById("btnWakeLock")?.classList.remove("active");
    showToast(t("wake_off"));
    return;
  }
  state.wakeLockWanted = true;
  await requestWakeLock();
}

async function requestWakeLock() {
  if (!("wakeLock" in navigator)) {
    showToast(t("wake_unsupported"), true);
    return;
  }
  try {
    state.wakeLock = await navigator.wakeLock.request("screen");
    document.getElementById("btnWakeLock")?.classList.add("active");
    state.wakeLock.addEventListener("release", () => {
      state.wakeLock = null;
      document.getElementById("btnWakeLock")?.classList.remove("active");
    });
    showToast(t("wake_on"));
  } catch {
    state.wakeLock = null;
  }
}

/* ---------- Tabs & Sheets ---------- */
function switchTab(tab) {
  state.activeTab = tab;
  document.querySelectorAll(".tab-panel").forEach((el) => el.classList.toggle("active", el.id === `tab-${tab}`));
  document.querySelectorAll(".dock-tab").forEach((el) => el.classList.toggle("active", el.dataset.tab === tab));
  if (tab === "cogs" && !state.metaTree) loadMetaTreeMobile();
  if (tab === "progress") loadProgressData();
}

const dialogFocus=new Map();
function openDialog(id) {
  const panel=document.getElementById(id);
  if (!panel.classList.contains("hidden")) return;
  dialogFocus.set(id,document.activeElement);
  panel.classList.remove("hidden");
  panel.tabIndex=-1;
  (panel.querySelector("button") || panel).focus();
}
function closeDialog(id) {
  const panel=document.getElementById(id);
  if(panel.classList.contains("hidden")) return;
  panel.classList.add("hidden");
  const previous=dialogFocus.get(id);
  if(previous?.isConnected) previous.focus();
  dialogFocus.delete(id);
}
function openSettingsSheet() {
  renderSettings();
  renderQrBoxes();
  openDialog("settingsSheet");
}

function closeSettingsSheet() {
  closeDialog("settingsSheet");
}

/* ---------- Language Reload Helper ---------- */
async function onLanguageChanged() { await bootstrap(); }

/* ---------- WebSocket Realtime Hub ---------- */
let wsReconnectTimer = null;
let wsPingTimer = null;
let scanTimerInt = null;
let scanStartedAt = 0;

function connectWS() {
  if (state.ws && (state.ws.readyState === WebSocket.OPEN || state.ws.readyState === WebSocket.CONNECTING)) {
    return;
  }
  const proto = location.protocol === "https:" ? "wss:" : "ws:";
  const ws = new WebSocket(`${proto}//${location.host}/ws`);
  state.ws = ws;

  ws.onopen = () => {
    if (state.ws !== ws) return;
    clearInterval(wsPingTimer);
    wsPingTimer = setInterval(() => {
      if (state.ws === ws && ws.readyState === WebSocket.OPEN) {
        try { ws.send(JSON.stringify({ action: "ping" })); } catch {}
      }
    }, 20000);
  };

  ws.onclose = () => {
    if (state.ws !== ws) return;
    clearInterval(wsPingTimer);
    clearTimeout(wsReconnectTimer);
    wsReconnectTimer = setTimeout(connectWS, 1500);
  };

  ws.onmessage = (evt) => {
    if (state.ws !== ws) return;
    let msg;
    try { msg = JSON.parse(evt.data); } catch { return; }
    const { event, data } = msg;
    if (event === "connected") {
      bootstrap();
    } else if (event === "state_updated") {
      applyEnvelope(data);
    } else if (event === "live_update") {
      applyEnvelope(data);
      if (data.modal_opened && navigator.vibrate) {
        try { navigator.vibrate(25); } catch {}
      }
    } else if (event === "scan_started") {
      const label = data.trigger === "ask_ai"
        ? t("scan_ai_ctx")
        : data.trigger === "hotkey"
        ? t("scan_hotkey")
        : t("scan_working");
      setScanning(true, label);
    } else if (event === "scan_result") {
      state.forceShowLastMatch = true;
      applyEnvelope(data, true);
      setScanning(false);
      switchTab("live");
      if (navigator.vibrate) {
        try { navigator.vibrate([30, 25, 45]); } catch {}
      }
      showToast(data.scan?.engine === "ai" ? t("scan_ai_done") : t("scan_done"));
    } else if (event === "scan_error") {
      setScanning(false);
      showToast(data.error || t("scan_error"), true);
    } else if (event === "settings_updated") {
      const prevLang = state.lastLang;
      state.settings = data.settings;
      state.hotkey = data.hotkey;
      if (state.live && typeof state.settings?.live_watch === "boolean") {
        state.live.enabled = state.settings.live_watch;
      }
      const nextLang = curLang();
      if (prevLang && nextLang !== prevLang) {
        onLanguageChanged();
      } else {
        renderSettings();
        renderHeader();
      }
    } else if (event === "meta_updated") {
      state.metaTree = data;
      renderHeader();
      renderCogsTab();
      if (state.live?.status !== "in_game") renderLiveTab();
    } else if (event === "mystery_box_update") {
      const wasDone = !!state.mysteryBox?.shuffle_done;
      state.mysteryBox = data;
      renderLiveTab();
      if (!wasDone && data?.shuffle_done && navigator.vibrate) {
        try { navigator.vibrate([40, 30, 60]); } catch {}
      }
    } else if (event === "sideshow_assist_update") {
      const prevLife = (state.sideshowAssist?.cannon?.life_count || 0) > 0 || state.sideshowAssist?.globe?.life_window_state === 2 || state.sideshowAssist?.balance?.life_window_state === 2;
      const prevHurr = !!state.sideshowAssist?.globe?.hurricane_now;
      state.sideshowAssist = data;
      renderLiveTab();
      const nowLife = (data?.cannon?.life_count || 0) > 0 || data?.globe?.life_window_state === 2 || data?.balance?.life_window_state === 2;
      const nowHurr = !!data?.globe?.hurricane_now;
      if (((!prevLife && nowLife) || (!prevHurr && nowHurr)) && navigator.vibrate) {
        try { navigator.vibrate([50, 35, 70]); } catch {}
      }
    } else if (event === "collection_updated") {
      state.collection = data;
      state.huntMode = !!data?.hunt_mode;
      renderProgressTab();
      renderLiveTab();
    } else if (event === "history_updated") {
      state.history = data;
      renderProgressTab();
    }
  };
}

function setScanning(flag, title = null) {
  state.scanning = flag;
  const banner = document.getElementById("scanBanner");
  const btn = document.getElementById("btnAskAi");
  if (banner) {
    document.getElementById("scanBannerTitle").textContent = title || t("scan_asking");
    banner.classList.toggle("hidden", !flag);
  }
  if (btn) {
    btn.disabled = flag;
    btn.querySelector(".hud-icon").textContent = flag ? "⏳" : "🧠";
  }

  clearInterval(scanTimerInt);
  if (flag) {
    scanStartedAt = performance.now();
    document.getElementById("scanTimerText").textContent = t("scan_timer_fmt", { sec: "0.0" });
    scanTimerInt = setInterval(() => {
      const sec = ((performance.now() - scanStartedAt) / 1000).toFixed(1);
      document.getElementById("scanTimerText").textContent = t("scan_timer_fmt", { sec });
    }, 200);
  }
}

function applyEnvelope(env, preservePreview = false) {
  if (!env) return;
  ++envelopeSeq;
  const prevHero = state.run?.hero_id;
  state.run = env.state;
  state.wishlistPlan = env.wishlist_plan;
  state.targetBuildPlan = env.target_build_plan || [];
  state.inventoryDetailed = env.inventory_detailed || [];
  state.ownedSouvenirsDetailed = env.owned_souvenirs_detailed || [];
  state.draftAnalysis = env.draft_analysis || state.run?.draft_analysis || null;
  state.skillAdvice = env.skill_advice || state.run?.skill_advice || null;
  if (env.meta_tree) {
    state.metaTree = env.meta_tree;
    renderCogsTab();
  }
  if (env.live) {
    state.live = env.live;
    if (!preservePreview && (env.live.status === "in_game" || env.live.status === "in_exchange" || env.live.status === "in_dota5v5")) {
      state.forceShowLastMatch = false;
    }
  }
  if (env.dota5v5 !== undefined) {
    state.dota5v5 = env.dota5v5;
  }
  if (env.mystery_box !== undefined) {
    state.mysteryBox = env.mystery_box;
  }
  if (env.sideshow_assist !== undefined) {
    state.sideshowAssist = env.sideshow_assist;
  }
  if (typeof env.hunt_mode === "boolean") {
    state.huntMode = env.hunt_mode;
  }
  if (typeof env.scanning === "boolean") {
    setScanning(env.scanning);
  }

  renderHeader();
  renderLiveTab();
  renderBuildTab();

  if ((state.run?.hero_id || "") !== (prevHero || "")) {
    loadHeroDetail(state.run.hero_id);
  } else {
    renderHeroSelectionState();
    renderPoolItems();
  }
  if (state.currentSheetItemId) {
    openItemSheet(state.currentSheetItemId, true);
  }
}

/* ---------- Bootstrap & Hero Data ---------- */
let bootstrapSeq = 0, heroSeq = 0, itemSeq = 0, envelopeSeq = 0;
async function bootstrap() {
  const version=++bootstrapSeq, seen=envelopeSeq;
  try {
    const data = await api("/api/bootstrap");
    if (version !== bootstrapSeq) return;
    state.meta = data.meta;
    state.heroes = data.heroes || [];
    state.settings = data.settings;
    state.lastLang = curLang();
    state.hotkey = data.hotkey;
    state.addresses = data.addresses || [];
    applyStaticI18n();
    if (seen===envelopeSeq) applyEnvelope(data);
    else {
      renderHeader();
      renderLiveTab();
      renderBuildTab();
    }
    renderDifficulty();
    renderHeroGrid();
    renderAlliesGrid();
    renderSettings();
    renderQrBoxes();
    if (state.run?.hero_id && state.heroDetail) await loadHeroDetail(state.run.hero_id);
    loadMetaTreeMobile();
    if (state.activeTab === "progress" || state.collection || state.history) loadProgressData();
  } catch (err) {
    if (version !== bootstrapSeq) return;
    showToast(t("err_load", { msg: err.message }), true);
  }
}

async function loadHeroDetail(heroId) {
  const request = ++heroSeq;
  state.heroDetail = null;
  for (const id of ["strategiesCard","poolCard"]) document.getElementById(id)?.classList.add("hidden");
  renderHeroSelectionState();
  if (!heroId) {
    state.heroDetail = null;
    document.getElementById("strategiesCard")?.classList.add("hidden");
    document.getElementById("poolCard")?.classList.add("hidden");
    return;
  }
  try {
    const detail = await api(`/api/hero/${encodeURIComponent(heroId)}`);
    if (request!==heroSeq || state.run?.hero_id!==heroId) return;
    state.heroDetail=detail;
    document.getElementById("strategiesCard")?.classList.remove("hidden");
    document.getElementById("poolCard")?.classList.remove("hidden");
    renderHeroSelectionState();
    renderStrategies();
    renderPoolItems();
  } catch (err) {
    if (request===heroSeq) showToast(t("err_hero_load", { msg: err.message }), true);
  }
}

async function patchState(patch) {
  const env = await api("/api/state", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(patch),
  });
  applyEnvelope(env);
  return env;
}

/* ---------- Minimal Top Header ---------- */
function renderHeader() {
  const pill = document.getElementById("liveStatusPill");
  const goldEl = document.getElementById("headerGold");
  const livesEl = document.getElementById("headerLives");
  const live = state.live || {};
  const hero = state.heroes.find((h) => h.id === state.run?.hero_id);
  const lvl = state.skillAdvice?.hero_level_est;

  if (live.paused || live.enabled === false || state.settings?.live_watch === false) {
    pill.innerHTML = `<span class="live-dot paused"></span><span class="live-status-text">${esc(t("hdr_paused"))}</span>`;
  } else if (live.status === "in_dota5v5") {
    pill.innerHTML = `<span class="live-dot in_game"></span><span class="live-status-text">Dota 2 · 5v5</span>`;
  } else if (live.status === "in_game" && hero) {
    const lvlStr = lvl ? t("hdr_lvl", { lvl }) : "";
    pill.innerHTML = `
      <span class="live-dot in_game"></span>
      <img src="${esc(hero.cdn_image)}" alt="" data-image-fallback="hide" />
      <span class="live-status-text">${esc(locName(hero))}${esc(lvlStr)}</span>`;
  } else if (live.status === "in_exchange") {
    const cnt = state.metaTree?.unlocked_count ?? 0;
    pill.innerHTML = `<span class="live-dot in_exchange"></span><span class="live-status-text">${esc(t("hdr_exchange", { cnt }))}</span>`;
  } else if (live.status === "in_menu") {
    pill.innerHTML = `<span class="live-dot in_menu"></span><span class="live-status-text">${esc(t("hdr_menu"))}</span>`;
  } else {
    pill.innerHTML = `<span class="live-dot waiting"></span><span class="live-status-text">${esc(t("waiting_dota"))}</span>`;
  }

  const showStats = live.status === "in_game" || state.forceShowLastMatch;
  if (showStats && state.run?.lives !== null && state.run?.lives !== undefined) {
    livesEl.textContent = `♥ ${state.run.lives}`;
    livesEl.classList.remove("hidden");
  } else {
    livesEl.classList.add("hidden");
  }

  if (live.status === "in_dota5v5" && state.dota5v5?.active && state.dota5v5.gold !== null && state.dota5v5.gold !== undefined) {
    goldEl.textContent = `💰 ${Number(state.dota5v5.net_worth || 0).toLocaleString("ru-RU")}`;
    goldEl.classList.remove("hidden");
  } else if (showStats && state.run?.gold !== null && state.run?.gold !== undefined) {
    goldEl.textContent = `${state.run.gold_current === false ? "≈ " : ""}${state.run.gold}g`;
    goldEl.classList.remove("hidden");
  } else {
    goldEl.classList.add("hidden");
  }
}

async function toggleLivePause() {
  try {
    const env = await api("/api/live/toggle", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" });
    applyEnvelope(env);
    const inactive = env.live?.paused || env.live?.enabled === false || state.settings?.live_watch === false;
    showToast(inactive ? t("toast_live_paused") : t("toast_live_resumed"));
  } catch (err) {
    showToast(err.message, true);
  }
}

/* ---------- 1-Tap Iconic 🧠 AI Request ---------- */
async function askAiContext() {
  if (state.scanning) return;
  try {
    setScanning(true, t("scan_sending_ai"));
    const data = await api("/api/scan/ask-ai", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ user_note: "" }),
    });
    state.forceShowLastMatch = true;
    applyEnvelope(data, true);
    switchTab("live");
  } catch (err) {
    showToast(err.message, true);
  } finally {
    setScanning(false);
  }
}

/* ---------- TAB 1: REALTIME LIVE HUD ---------- */
function renderLiveTab() {
  const root = document.getElementById("liveRoot");
  if (!root) return;

  if (state.live?.resource_error) {
    root.textContent=t("vision_missing")+" "+state.live.resource_error;
    return;
  }
  const status = state.live?.status || "waiting_dota";
  const scan = state.run?.last_scan;

  // 1. Dota 2 is closed -> calm waiting state + quick next Cog upgrade card
  if (status === "waiting_dota" && !state.forceShowLastMatch) {
    const prevLink = scan
      ? `<button type="button" class="btn btn-ghost btn-sm" style="margin-top:14px" data-action="showLastMatchPreview">${esc(t("btn_show_last_match"))}</button>`
      : "";
    root.innerHTML = `
      <div class="waiting-card">
        <div class="waiting-orb">🎮</div>
        <h2>${esc(t("wait_title"))}</h2>
        <p>${esc(t("wait_desc"))}</p>
        ${prevLink}
      </div>
      ${renderQuickMetaHintHtml()}`;
    return;
  }

  // 2a. Normal Dota 2 (5v5 Ranked / Unranked / Turbo) -> Live Net Worth tracker
  if (status === "in_dota5v5" && !state.forceShowLastMatch) {
    const nw = state.dota5v5 || {};
    const fmt = (n) => Number(n || 0).toLocaleString("ru-RU");
    const itemsSum = (nw.inv_value || 0) + (nw.backpack_value || 0) + (nw.buff_value || 0) + (nw.recipe_value || 0);
    const listHtml = (arr, tag) => (arr || []).map((it) => {
      const ch = it.charges > 1 ? ` ×${it.charges}` : "";
      const pr = it.total_cost > 0 ? `${fmt(it.total_cost)}g` : (it.id === "item_recipe" ? "рецепт" : "0g");
      return `<div style="display:flex;justify-content:space-between;padding:4px 0;border-bottom:1px solid rgba(255,255,255,0.06)"><span>${esc(tag)} ${esc(it.name || it.id)}${esc(ch)}</span><span style="color:#fbbf24;font-weight:600">${esc(pr)}</span></div>`;
    }).join("");
    root.innerHTML = `
      <div class="waiting-card" style="text-align:left">
        <div style="display:flex;justify-content:space-between;align-items:baseline;margin-bottom:10px">
          <h2 style="margin:0">Dota 2 (5v5) · Нетворс</h2>
          <div style="font-size:1.5em;font-weight:800;color:#fbbf24">💰 ${esc(fmt(nw.net_worth))}</div>
        </div>
        <div style="display:flex;flex-wrap:wrap;gap:10px;font-size:0.9em;opacity:0.9;margin-bottom:12px">
          <span>🪙 Золото: <b>${esc(nw.gold !== null && nw.gold !== undefined ? fmt(nw.gold) : "—")}</b></span>
          <span>🎒 Предметы: <b>${esc(fmt(itemsSum))}</b></span>
          ${nw.stash_value ? `<span>📦 Тайник: <b>${esc(fmt(nw.stash_value))}</b></span>` : ""}
          ${nw.courier_value ? `<span>🚚 Курьер: <b>${esc(fmt(nw.courier_value))}</b></span>` : ""}
          ${nw.buff_value ? `<span>🔮 Шард/Аганим: <b>${esc(fmt(nw.buff_value))}</b></span>` : ""}
        </div>
        <div style="font-size:0.88em">
          ${listHtml(nw.inventory, "🎒")}
          ${listHtml(nw.backpack, "🧳")}
          ${listHtml(nw.stash, "📦")}
        </div>
      </div>`;
    return;
  }

  // 2b. Dota 2 open on Strange Exchange (8x8 Cogs) -> live auto-synced recommendations
  if (status === "in_exchange" && !state.forceShowLastMatch) {
    root.innerHTML = renderLiveExchangeHtml();
    return;
  }

  // 2b. Dota 2 open, in menu / hero pick screen -> Draft & Pick Advisor + Strange Exchange Hint
  if (status === "in_menu" && !state.forceShowLastMatch) {
    root.innerHTML = (state.mysteryBox?.active ? renderMysteryBoxHtml() : "") + (state.sideshowAssist?.active ? renderSideshowAssistHtml() : "") + renderMenuDraftHtml() + renderQuickMetaHintHtml();
    return;
  }

  // 3. Active Match (in_game or previewing last match)
  const parts = [];
  if (state.mysteryBox?.active) {
    parts.push(renderMysteryBoxHtml());
  } else if (state.sideshowAssist?.active) {
    parts.push(renderSideshowAssistHtml());
  }
  const heroInfo = renderDraftBarHtml() + renderSkillCardHtml();
  if (scan?.screen_type === "shop") parts.push(renderActiveChoiceHtml(scan, heroInfo));
  else parts.push(heroInfo, renderActiveChoiceHtml(scan));
  parts.push(renderTargetBuildGridHtml());
  root.innerHTML = parts.filter(Boolean).join("");
}

function renderMysteryBoxHtml() {
  const mb = state.mysteryBox;
  if (!mb || !mb.active) return "";
  const phase = mb.phase || "waiting_reveal";
  let badgeCls = "badge-gold";
  let phaseLabel = t("mb_revealing");
  if (phase === "waiting_boxes") {
    badgeCls = "badge-sky";
    phaseLabel = t("mb_boxes");
  } else if (phase === "shuffling") {
    badgeCls = "badge-sky";
    phaseLabel = t("mb_shuffling", { step: mb.shuffle_step || 0, total: mb.total_shuffles || 7 });
  } else if (phase === "ready" || mb.shuffle_done) {
    badgeCls = "badge-emerald";
    phaseLabel = t("mb_ready");
  }

  const cells = Array.isArray(mb.cells) ? mb.cells : [];
  const gridHtml = mb.map_ready && cells.length === 24
    ? `<div class="mb-grid">${cells.map((c) => {
        const r = c.reward || "unknown";
        const opened = !!c.opened;
        let cls = "mb-cell";
        let ico = "·";
        let txt = "";
        if (opened) {
          cls += " opened";
          ico = "✓";
          txt = "";
        } else if (r === "life") {
          cls += " r-life";
          ico = "♥";
          txt = t("mb_life");
        } else if (r === "tome") {
          cls += " r-tome";
          ico = "★";
          txt = t("mb_tome");
        } else if (r === "big_500") {
          cls += " r-big";
          ico = "500";
          txt = "";
        } else if (r === "small_150") {
          cls += " r-small";
          ico = "150";
          txt = "";
        }
        return `<div class="${cls}"><span class="mb-ico">${esc(ico)}</span>${txt ? `<span class="mb-lbl">${esc(txt)}</span>` : ""}</div>`;
      }).join("")}</div>`
    : `<div class="mb-grid mb-grid-loading">${Array.from({ length: 24 }, () => `<div class="mb-cell r-wait">?</div>`).join("")}</div>`;

  const counts = mb.map_ready
    ? `<div class="mb-counts">
         <span class="badge badge-crimson">♥ ${mb.remaining_life ?? 0}</span>
         <span class="badge badge-sky">★ ${mb.remaining_tomes ?? 0}</span>
         <span class="badge badge-gold">500 × ${mb.remaining_big ?? 0}</span>
         <span class="badge badge-muted">150 × ${mb.remaining_small ?? 0}</span>
       </div>`
    : "";

  return `
    <div class="card mb-card ${mb.shuffle_done ? "ready" : ""}">
      <div class="row-between" style="margin-bottom:8px">
        <h2 class="card-title">${esc(t("mb_title"))}</h2>
        <span class="badge ${badgeCls}">${esc(phaseLabel)}</span>
      </div>
      ${counts}
      ${gridHtml}
      <p class="helper-tiny" style="margin:8px 0 0">${esc(mb.shuffle_done ? t("mb_hint_ready") : t("mb_hint_track"))}</p>
    </div>`;
}

function renderSideshowAssistHtml() {
  const sa = state.sideshowAssist;
  if (!sa || !sa.active) return "";

  if (sa.kind === "hero_cannonball" && sa.cannon) {
    const c = sa.cannon;
    const hasLife = (c.life_count || 0) > 0;
    const hasTome = (c.tome_count || 0) > 0;
    const badgeCls = hasLife ? "badge-crimson" : (hasTome ? "badge-sky" : "badge-gold");
    const badgeLbl = hasLife ? t("hc_life_alert") : (hasTome ? t("hc_tome_alert") : t("hc_active"));
    let bestLine = "";
    if (c.has_best) {
      if (c.best_kind === "life") bestLine = t("hc_best_life");
      else if (c.best_kind === "tome") bestLine = t("hc_best_tome");
      else if ((c.best_combo || 1) >= 2) bestLine = t("hc_best_combo", { combo: c.best_combo, val: c.best_value || 0 });
      else bestLine = t("hc_best_gold");
    }
    return `
      <div class="card ss-card ${hasLife ? "urgent" : ""}">
        <div class="row-between" style="margin-bottom:8px">
          <h2 class="card-title">${esc(t("hc_title"))}</h2>
          <span class="badge ${badgeCls}">${esc(badgeLbl)}</span>
        </div>
        <div class="mb-counts">
          <span class="badge badge-crimson">♥ ${c.life_count || 0}</span>
          <span class="badge badge-sky">★ ${c.tome_count || 0}</span>
          <span class="badge badge-gold">250g × ${c.golden_count || 0}</span>
          <span class="badge badge-muted">🚫 ${c.red_count || 0}</span>
        </div>
        ${bestLine ? `<div class="ss-best">${esc(bestLine)}</div>` : ""}
        <p class="helper-tiny" style="margin:8px 0 0">${esc(t("hc_hint"))}</p>
      </div>`;
  }

  if (sa.kind === "rolling_globe" && sa.globe) {
    const g = sa.globe;
    const urgent = !!g.hurricane_now || g.life_window_state === 2;
    let badgeCls = "badge-sky";
    let badgeLbl = t("rg_life_window");
    if (g.hurricane_now) {
      badgeCls = "badge-crimson";
      badgeLbl = t("rg_hurricane_now");
    } else if (g.life_window_state === 2) {
      badgeCls = "badge-crimson";
      badgeLbl = t("rg_life_spotted");
    } else if (g.hurricane_soon) {
      badgeCls = "badge-gold";
      badgeLbl = t("rg_hurricane_soon", { sec: Math.max(1, Math.ceil(55 - (sa.elapsed_sec || 0))) });
    } else if (g.wind_active) {
      badgeCls = "badge-emerald";
      badgeLbl = t("rg_wind_now", { sec: Number(g.wind_left_sec || 0).toFixed(1) });
    } else if (g.life_window_state === 0) {
      badgeCls = "badge-sky";
      badgeLbl = t("rg_life_eta", { sec: Math.max(1, Math.ceil(g.life_eta_sec || 0)) });
    } else if (g.life_window_state === 1) {
      badgeCls = "badge-crimson";
      badgeLbl = t("rg_life_window");
    } else {
      badgeCls = "badge-muted";
      badgeLbl = `${Math.round(sa.elapsed_sec || 0)}s / 60s`;
    }
    const dashLbl = g.dash_ready
      ? t("rg_dash_ready")
      : t("rg_dash_cd", { sec: Math.max(1, Math.ceil(g.dash_cd_sec || 0)) });
    return `
      <div class="card ss-card ${urgent ? "urgent" : ""}">
        <div class="row-between" style="margin-bottom:8px">
          <h2 class="card-title">${esc(t("rg_title"))}</h2>
          <span class="badge ${badgeCls}">${esc(badgeLbl)}</span>
        </div>
        <div class="mb-counts">
          <span class="badge ${g.dash_ready ? "badge-emerald" : "badge-muted"}">${esc(dashLbl)}</span>
          <span class="badge badge-gold">${esc(t("rg_bombs", { n: g.bomb_count || 0 }))}</span>
          ${(g.pickups || []).length ? `<span class="badge badge-sky">★ ${(g.pickups || []).length}</span>` : ""}
        </div>
        <p class="helper-tiny" style="margin:8px 0 0">${esc(t("rg_hint"))}</p>
      </div>`;
  }

  if (sa.kind === "unicycle_derby" && sa.unicycle) {
    const u = sa.unicycle;
    const bLbl = u.boost_ready ? t("uni_boost_ready") : t("uni_boost_cd", { sec: Number(u.boost_cd_sec || 0).toFixed(1) });
    return `
      <div class="card ss-card">
        <div class="row-between" style="margin-bottom:8px">
          <h2 class="card-title">${esc(t("uni_title"))}</h2>
          <span class="badge ${u.boost_ready ? "badge-emerald" : "badge-sky"}">${esc(bLbl)}</span>
        </div>
        <div class="mb-counts">
          <span class="badge badge-gold">${esc(t("uni_bananas", { n: u.banana_count || 0 }))}</span>
          <span class="badge badge-muted">${Math.ceil(u.remaining_sec || 0)}s</span>
          ${(u.pickups || []).length ? `<span class="badge badge-crimson">♥/★ ${(u.pickups || []).length}</span>` : ""}
        </div>
        <p class="helper-tiny" style="margin:8px 0 0">${esc(t("uni_hint"))}</p>
      </div>`;
  }

  if (sa.kind === "balance_act" && sa.balance) {
    const b = sa.balance;
    const urgent = !b.back_daggers_active || b.life_window_state === 2;
    let badgeCls = "badge-sky";
    let badgeLbl = t("bal_back_on");
    if (b.life_window_state === 2) { badgeCls = "badge-crimson"; badgeLbl = t("bal_life_spotted"); }
    else if (!b.back_daggers_active) { badgeCls = "badge-gold"; badgeLbl = t("bal_back_eta", { sec: Number(b.back_daggers_eta_sec || 0).toFixed(1) }); }
    else if (b.life_window_state === 1) { badgeCls = "badge-crimson"; badgeLbl = t("bal_life_window"); }
    else if (b.life_window_state === 0) { badgeCls = "badge-sky"; badgeLbl = t("bal_life_eta", { sec: Math.max(1, Math.ceil(b.life_eta_sec || 0)) }); }
    const shLbl = b.shield_ready ? t("bal_shield_ready") : t("bal_shield_cd", { sec: Math.max(1, Math.ceil(b.shield_cd_sec || 0)) });
    return `
      <div class="card ss-card ${urgent ? "urgent" : ""}">
        <div class="row-between" style="margin-bottom:8px">
          <h2 class="card-title">${esc(t("bal_title"))}</h2>
          <span class="badge ${badgeCls}">${esc(badgeLbl)}</span>
        </div>
        <div class="mb-counts">
          <span class="badge ${b.shield_ready ? "badge-emerald" : "badge-muted"}">${esc(shLbl)}</span>
          <span class="badge badge-muted">${Math.ceil(b.remaining_sec || 0)}s</span>
          ${(b.pickups || []).length ? `<span class="badge badge-crimson">♥/★ ${(b.pickups || []).length}</span>` : ""}
        </div>
        <p class="helper-tiny" style="margin:8px 0 0">${esc(t("bal_hint"))}</p>
      </div>`;
  }

  if (sa.kind === "big_top_brawl" && sa.brawl) {
    const br = sa.brawl;
    const badgeLbl = br.final_phase
      ? t("brawl_final", { sec: Math.max(1, Math.ceil(br.remaining_sec || 0)) })
      : t("brawl_clump");
    return `
      <div class="card ss-card ${br.final_phase ? "urgent" : ""}">
        <div class="row-between" style="margin-bottom:8px">
          <h2 class="card-title">${esc(t("brawl_title"))}</h2>
          <span class="badge ${br.final_phase ? "badge-crimson" : "badge-gold"}">${esc(badgeLbl)}</span>
        </div>
        <div class="ss-best">${esc(t("brawl_hint"))}</div>
      </div>`;
  }
  return "";
}

function showLastMatchPreview() {
  state.forceShowLastMatch = true;
  renderHeader();
  renderLiveTab();
}

function renderLiveExchangeHtml() {
  const mt = state.metaTree;
  if (!mt) {
    loadMetaTreeMobile();
    return `<div class="card"><p class="helper-text">${esc(t("exch_syncing"))}</p></div>`;
  }
  const unlocked = new Set(mt.unlocked_nodes || []);
  const recs = mt.next_recommendations || [];
  const hasUnspent = !!state.live?.has_unspent_points;
  const ptsUnit = t("pts_unit");

  const statusPill = hasUnspent
    ? `<span class="badge badge-emerald">${esc(t("exch_unspent"))}</span>`
    : `<span class="badge badge-gold">${esc(t("exch_next_pt", { cogs: mt.next_point_cogs || 20 }))}</span>`;

  const respecHtml = mt.respec_tip
    ? `<div class="meta-respec-box">${esc(mt.respec_tip)}</div>`
    : "";

  const recsHtml = recs.length
    ? `<div class="meta-rec-list">${recs
        .map(
          (r, i) => `
          <div class="meta-rec-card">
            <div class="meta-rec-top">
              <span class="badge ${i === 0 ? "badge-emerald" : "badge-sky"}">#${i + 1} · ${esc(locBranch(r))} T${esc(r.tier)}</span>
              <span class="badge badge-gold">${esc(r.cost)} ${esc(ptsUnit)} · ${esc(r.priority_tier)}</span>
            </div>
            <div class="meta-rec-title">${esc(locName(r))}</div>
            <div class="meta-rec-desc" style="color:#fff">${esc(locReason(r) || locDesc(r))}</div>
          </div>`
        )
        .join("")}</div>`
    : `<p class="helper-text">${esc(t("exch_all_maxed"))}</p>`;

  const branchSummary = (mt.branches || [])
    .map((br) => {
      const done = br.node_ids.filter((id) => unlocked.has(id)).length;
      return `
        <div class="exchange-branch-mini">
          <span class="exchange-branch-dot" style="background:${esc(br.color)}"></span>
          <span class="exchange-branch-name">${esc(locName(br))}</span>
          <span class="exchange-branch-cnt ${done > 0 ? "active" : ""}">${done}/8</span>
        </div>`;
    })
    .join("");

  return `
    <div class="card" style="border-color:rgba(192,132,252,0.55)">
      <div class="row-between" style="margin-bottom:6px">
        <h2 class="card-title">${esc(t("exch_live_title"))}</h2>
        ${statusPill}
      </div>
      <div class="helper-tiny" style="margin-bottom:8px;color:#d8b4fe">${t("exch_live_read", { cnt: mt.unlocked_count || 0, spent: mt.points_spent || 0, total: mt.points_total || 146 })}</div>
      ${respecHtml}
      <div class="meta-phase-box">${esc(mt.phase_summary || "")}</div>
      ${recsHtml}
      <div class="exchange-branch-grid">${branchSummary}</div>
      <button type="button" class="btn btn-ghost btn-sm" style="width:100%;margin-top:10px" data-action="switchTab" data-value="cogs">${esc(t("exch_open_tree"))}</button>
    </div>`;
}

function renderMenuDraftHtml() {
  const da = state.draftAnalysis || {};
  const recs = da.recommended_picks || [];
  const selectedAllies = new Set(state.run?.allies || []);

  const recHtml = recs.length
    ? `<div class="pick-recs">${recs
        .map(
          (r) => `
          <div role="button" tabindex="0" class="pick-rec-card" data-action="selectHero" data-value="${esc(r.id)}">
            <img src="${esc(r.cdn_image)}" alt="${esc(locName(r))}" data-image-fallback="fade" />
            <div class="pick-rec-name">${esc(locName(r))}</div>
            <div class="pick-rec-why">${esc(locReason(r))}</div>
          </div>`
        )
        .join("")}</div>`
    : "";

  const allyPicker = state.heroes
    .map(
      (h) => `
      <span role="button" tabindex="0" class="ally-chip ${selectedAllies.has(h.id) ? "selected" : ""}" data-action="toggleAlly" data-value="${esc(h.id)}">
        <img src="${esc(h.cdn_image)}" alt="" data-image-fallback="hide" />
        ${esc(locName(h))}
      </span>`
    )
    .join("");

  return `
    <div class="card">
      <div class="row-between">
        <h2 class="card-title">${esc(t("menu_pick_title"))}</h2>
        <span class="badge badge-sky">${esc(t("menu_dota_open"))}</span>
      </div>
      <p class="helper-text">${t("menu_pick_hint")}</p>
      ${recHtml}
      <details class="sub-details" open>
        <summary>${esc(t("menu_allies_picked", { cnt: selectedAllies.size }))}</summary>
        <div class="ally-chips">${allyPicker}</div>
      </details>
    </div>
    <p class="helper-tiny" style="text-align:center;margin-top:8px">${esc(t("menu_auto_hint"))}</p>
  `;
}

function renderDraftBarHtml() {
  const da = state.draftAnalysis;
  if (!da) return "";
  const allies = da.allies || [];
  const focus = da.build_focus || "balanced";
  const allyPics = allies.length
    ? allies
        .map(
          (a) => `<img class="draft-ally-pic" src="${esc(a.cdn_image)}" title="${esc(locName(a))} (${esc(a.role)})" alt="${esc(locName(a))}" data-image-fallback="hide" />`
        )
        .join("")
    : `<span class="helper-tiny">${esc(t("draft_detecting"))}</span>`;

  return `
    <div class="draft-bar">
      <div class="draft-bar-top">
        <div class="draft-allies-row">${allyPics}</div>
        <span class="draft-focus-pill ${esc(focus)}">${esc(da.focus_badge || t("draft_balanced"))}</span>
      </div>
      <p class="draft-reason">${esc(da.focus_reason || "")}</p>
    </div>
  `;
}

async function toggleSkillAugmentBoost(key) {
  const k = String(key || "").toUpperCase();
  if (!["Q", "W", "E", "R"].includes(k)) return;
  await setMember("skill_augment_boosts",k);
}
window.toggleSkillAugmentBoost = toggleSkillAugmentBoost;

function renderSkillCardHtml() {
  const sa = state.skillAdvice;
  if (!sa) return "";

  const drivers = Array.isArray(sa.drivers) ? sa.drivers : [];
  const driversHtml = drivers.length
    ? `<div class="skill-drivers-row">${drivers.map((d) => `<span class="skill-driver-pill">${esc(d)}</span>`).join("")}</div>`
    : "";
  const orderBadge = sa.order_summary
    ? `<span class="skill-order-pill">${esc(sa.order_summary)}</span>`
    : "";
  const manualBoosts = new Set(Array.isArray(state.run?.skill_augment_boosts) ? state.run.skill_augment_boosts : []);
  const pips = (sa.abilities || [])
    .map((a) => {
      const isBoosted = !!a.boosted || manualBoosts.has(a.key);
      const cls = [
        "skill-pip-chip",
        a.key === sa.next_key ? "next" : "",
        isBoosted ? "boosted" : "",
      ].filter(Boolean).join(" ");
      return `<button type="button" class="${cls}" title="${esc(t("skill_aug_tip"))}" data-action="toggleSkillAugmentBoost" data-value="${esc(a.key)}">${isBoosted ? "✨" : ""}${esc(a.key)}:${a.rank}/${a.max}</button>`;
    })
    .join("");

  if (sa.all_maxed) {
    return `
      <div class="skill-card maxed-full">
        <div class="skill-main">
          <div class="skill-title-row">
            <span class="skill-title">${esc(t("skill_maxed"))}</span>
            ${orderBadge || `<span class="badge badge-gold">${esc(t("skill_talents"))}</span>`}
          </div>
          ${sa.reason ? `<p class="skill-reason">${esc(sa.reason)}</p>` : ""}
          <div class="skill-pips-row">${pips}</div>
          ${driversHtml}
        </div>
      </div>`;
  }

  const ab = sa.next_ability;
  if (!ab) return "";

  return `
    <div class="skill-card ${sa.skill_point_ready ? "ready" : ""}">
      <div class="skill-icon-wrap">
        ${ab.cdn_image ? `<img src="${esc(ab.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
        <span class="skill-key-badge">${esc(sa.next_key)}</span>
      </div>
      <div class="skill-main">
        <div class="skill-title-row">
          <span class="skill-title">${esc(sa.skill_point_ready ? t("skill_level_now") : t("skill_next"))}${esc(locName(ab))}</span>
          <span class="badge ${sa.skill_point_ready ? "badge-gold" : "badge-muted"}">${esc(t("skill_lvl_short", { lvl: sa.next_rank }))}</span>
        </div>
        <p class="skill-reason">${esc(sa.reason || "")}</p>
        <div class="skill-pips-row">${pips}${orderBadge}</div>
        ${driversHtml}
      </div>
    </div>
  `;
}

function renderUpgradeChainHtml(chain) {
  if (!chain || chain.length < 2) return "";
  const parts = chain.map((step, idx) => {
    const isFinal = idx === chain.length - 1;
    return `
      <span class="uc-step ${isFinal ? "final" : ""}">
        ${step.cdn_image ? `<img src="${esc(step.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
        <span>${step.is_antique ? "✦ " : ""}${esc(locName(step))}</span>
      </span>`;
  });
  return `<div class="upgrade-chain">${parts.join(`<span class="uc-arrow">→</span>`)}</div>`;
}

function renderOfferCardHtml(o) {
  const vKey = o.verdict && VERDICT_CLASSES[o.verdict] ? o.verdict : "CONSIDER";
  const vText = dict().verdicts[vKey] || I18N.en.verdicts[vKey];
  const vCls = VERDICT_CLASSES[vKey];
  const isItem = o.matched_id && ["antique", "item", "component"].includes(o.kind);
  const isSouv = (o.matched_id && o.kind === "souvenir") || o.kind === "augment" || (o.cdn_image && o.cdn_image.includes("/icons/events/"));
  const badges = [`<span class="badge ${vCls}">${esc(vText)}</span>`];
  if (o.source === "limited_offer" || o.source === "shop_augment")
    badges.push(`<span class="badge badge-gold">${esc(t(o.source))}</span>`);
  if (!o.price && (o.source === "limited_offer" || o.source === "shop_augment" || o.augment_tier))
    badges.push(`<span class="badge">${esc(t("price_unknown"))}</span>`);
  if (o.is_wishlist_direct) badges.push(`<span class="badge badge-gold">${esc(t("badge_wishlist"))}</span>`);
  if (o.collection_new && state.huntMode) badges.push(`<span class="badge badge-crimson">${esc(t("badge_col_new"))}</span>`);

  const chainHtml = renderUpgradeChainHtml(o.upgrade_chain);
  const benefitLine = o.reason || o.benefit_short || "";
  const tapAttr = isItem ? `data-action="openItemSheet" data-value="${esc(o.matched_id)}"` : "";

  return `
    <div class="offer-card v-${vKey}" ${tapAttr}>
      <div class="offer-top">
        <div class="offer-rank">#${esc(o.priority_rank)}</div>
        ${o.cdn_image ? `<img class="${isSouv ? "souv-thumb" : "item-thumb"}" src="${esc(o.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
        <div class="offer-main">
          <div class="offer-name-row">
            <span class="offer-name">${esc(o.display_name || locName(o))}</span>
            ${o.price ? `<span class="offer-price">${esc(o.price)}g</span>` : ""}
          </div>
          <div class="offer-badges">${badges.join("")}</div>
        </div>
      </div>
      ${chainHtml}
      ${benefitLine ? `<p class="offer-benefit">${esc(benefitLine)}</p>` : ""}
    </div>
  `;
}

function renderActiveChoiceHtml(scan, afterVerdict = "") {
  if (!scan) return "";
  const isModal = ["shop", "souvenir_choice", "augment_choice", "event_choice"].includes(scan.screen_type);
  const isAi = scan.engine === "ai";

  // During regular combat (no open modal & not a pinned AI reply), keep UI calm & minimal
  if (!isModal && !isAi) {
    return `
      <div class="verdict-card">
        <div class="verdict-strip am-SKIP_AND_SAVE">
          <span>${esc(t("combat_title"))}</span>
          <span>${esc(t("combat_slots", { cnt: state.inventoryDetailed.length }))}</span>
        </div>
        <div class="verdict-body">
          <p class="verdict-summary">${t("combat_hint")}</p>
        </div>
      </div>
    `;
  }

  const d = dict();
  const actionMode = scan.action_mode || "BUY_ITEMS";
  const actionLabel = d.action_modes[actionMode] || d.screens[scan.screen_type] || "ADVICE";
  const engineTag = isAi
    ? `🧠 ${scan.model || "GPT-6.2"}`
    : scan.elapsed_ms
    ? `⚡ ${Math.round(scan.elapsed_ms)}${t("ms_unit")}`
    : "⚡ Live";

  const allOffers = scan.offers || [];
  // The right-hand shop slots stay next to the verdict, even when passing.
  const side = (o) => o.source === "limited_offer" || o.source === "shop_augment";
  const sideOffers = allOffers.filter(side);
  const mainOffers = allOffers.filter((o) => !side(o) && o.verdict !== "SKIP");
  const skipOffers = allOffers.filter((o) => !side(o) && o.verdict === "SKIP");

  const pinList = scan.screen_type === "shop" ? (scan.pin_advice || []) : [];
  const pinHtml = pinList.length
    ? `<div class="pin-advice-list">${pinList
        .map((p) => {
          const isUnpin = p.action === "UNPIN";
          const isKeep = p.action === "KEEP_PIN";
          const cls = isUnpin ? "unpin" : isKeep ? "keep" : "pin";
          const tag = isUnpin ? t("pin_unpin") : isKeep ? t("pin_keep") : t("pin_pin");
          const tap = p.item_id ? `data-action="openItemSheet" data-value="${esc(p.item_id)}"` : "";
          return `
            <div class="pin-advice-card ${cls}" ${tap}>
              ${p.cdn_image ? `<img src="${esc(p.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
              <div class="pin-advice-body">
                <div class="pin-advice-top">
                  <span class="pin-advice-tag">${esc(tag)}</span>
                  <span class="pin-advice-name">${p.is_antique ? "✦ " : ""}${esc(locName(p))}</span>
                </div>
                <div class="pin-advice-reason">${esc(p.reason || "")}</div>
              </div>
            </div>`;
        })
        .join("")}</div>`
    : "";

  const rerollHtml =
    scan.screen_type === "shop" && scan.reroll_reason
      ? `<div class="reroll-box ${scan.should_reroll ? "yes" : "no"}">
           <span>${scan.should_reroll ? "🎲" : "✅"}</span>
           <div><strong>${esc(scan.should_reroll ? t("reroll_yes") : t("reroll_no"))}</strong> ${esc(scan.reroll_reason)}</div>
         </div>`
      : "";

  const mainHtml = mainOffers.length
    ? `<div class="offer-list">${mainOffers.map(renderOfferCardHtml).join("")}</div>`
    : "";

  const skipHtml = skipOffers.length
    ? `<details class="skipped-details">
         <summary>${esc(t("skip_toggle", { cnt: skipOffers.length }))}</summary>
         <div class="offer-list" style="margin-bottom:0">${skipOffers.map(renderOfferCardHtml).join("")}</div>
       </details>`
    : "";

  const npcHint =
    scan.screen_type === "event_choice" && !isAi && !allOffers.length
      ? `<p class="offer-benefit" style="color:var(--gold);font-weight:700;margin-top:8px">${esc(t("npc_ai_hint"))}</p>`
      : "";

  return `
    <div class="verdict-card ${isAi ? "ai-active" : ""}">
      <div class="verdict-strip am-${esc(actionMode)}">
        <span>${esc(actionLabel)}</span>
        <span>${esc(engineTag)}</span>
      </div>
      <div class="verdict-body">
        <div class="verdict-headline">${esc(scan.headline || t("verdict_default"))}</div>
        ${scan.summary ? `<p class="verdict-summary">${esc(scan.summary)}</p>` : ""}
        ${sideOffers.length ? `<div class="shop-side">${sideOffers.map(renderOfferCardHtml).join("")}</div>` : ""}
        ${pinHtml}
        ${rerollHtml}
        ${npcHint}
      </div>
    </div>
    ${afterVerdict}
    ${mainHtml}
    ${skipHtml}
  `;
}

function renderTargetBuildGridHtml() {
  const slots = state.targetBuildPlan || [];
  const souvs = state.run?.target_souvenirs || [];
  if (!slots.length) return "";

  const slotsHtml = slots
    .map((s) => {
      const cls = ["tb-slot", s.is_antique ? "antique" : "", s.owned ? "owned" : ""].filter(Boolean).join(" ");
      const clickAttr = s.id ? `data-action="openItemSheet" data-value="${esc(s.id)}"` : "";
      const corner = s.owned
        ? `<span class="tb-tag-corner done">✓</span>`
        : s.is_antique
        ? `<span class="tb-tag-corner">✦</span>`
        : "";
      const meta = s.owned
        ? t("slot_done")
        : s.progress_pct > 0
        ? `${s.progress_pct}% · ${esc(s.remaining_cost)}g`
        : s.total_cost
        ? `${esc(s.total_cost)}g`
        : "";
      return `
        <div class="${cls}" ${clickAttr}>
          <div class="tb-icon-wrap">
            ${s.cdn_image ? `<img src="${esc(s.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
            ${corner}
          </div>
          <div class="tb-slot-name">${esc(locName(s))}</div>
          <div class="tb-slot-bar"><div class="tb-slot-fill" style="width:${s.owned ? 100 : s.progress_pct || 0}%"></div></div>
          <div class="tb-slot-meta">${esc(meta)}</div>
        </div>`;
    })
    .join("");

  const souvsHtml = souvs.length
    ? `<div class="tb-souvenirs"><span>🎯</span>${souvs.map((n) => `<span class="badge badge-purple">${esc(n)}</span>`).join("")}</div>`
    : "";

  return `
    <div class="plan-card">
      <div class="plan-header">
        <span class="plan-title">${esc(t("target_build_title"))}</span>
      </div>
      <div class="target-build-grid">${slotsHtml}</div>
      ${souvsHtml}
    </div>
  `;
}

/* ---------- VISUAL RECIPE TREE BOTTOM SHEET ---------- */
async function openItemSheet(itemId, silent = false) {
  if (!itemId) return;
  const backdrop = document.getElementById("itemSheet");
  const body = document.getElementById("itemSheetBody");
  const request = ++itemSeq;
  state.currentSheetItemId = itemId;

  if (!silent) {
    body.innerHTML = `<div style="display:flex;align-items:center;gap:10px;padding:16px 0"><div class="spinner"></div><span>${esc(t("sheet_loading"))}</span></div>`;
    openDialog("itemSheet");
  }

  try {
    const item = await api(`/api/item/${encodeURIComponent(itemId)}`);
    if (request !== itemSeq || state.currentSheetItemId !== itemId) return;
    const wished = (state.run?.wishlist_items || []).includes(item.id);
    const banned = (state.run?.banned_items || []).includes(item.id);

    const statusBadge = item.owned
      ? `<span class="badge badge-emerald">${esc(t("sheet_in_inv"))}</span>`
      : item.progress_pct > 0
      ? `<span class="badge badge-gold">${esc(t("sheet_remaining", { pct: item.progress_pct, cost: item.remaining_cost }))}</span>`
      : `<span class="badge badge-gold">${esc(item.total_cost)}g</span>`;

    const treeHtml = item.is_composite || item.tree?.children?.length
      ? `<div class="sheet-section-title">${esc(t("sheet_crafted_from"))}</div>
         <div class="rtree">${renderRecipeNode(item.tree, true)}</div>`
      : `<div class="sheet-section-title">${esc(t("sheet_base_comp"))}</div>
         <p class="helper-text">${t("sheet_base_buy", { cost: esc(item.total_cost) })}</p>`;

    const buildsIntoHtml = item.builds_into && item.builds_into.length
      ? `<div class="sheet-section-title">${esc(t("sheet_builds_into"))}</div>
         <div class="builds-into-row">${item.builds_into
           .map(
             (p) => `
             <div role="button" tabindex="0" class="bi-chip" data-action="openItemSheet" data-value="${esc(p.id)}">
               ${p.cdn_image ? `<img src="${esc(p.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
               <span>${p.is_antique ? "✦ " : ""}${esc(locName(p))}</span>
             </div>`
           )
           .join("")}</div>`
      : "";

    const statsHtml = item.stats && item.stats.length
      ? `<div class="sheet-stats">${item.stats.map((st) => `<span class="badge badge-muted">${esc(st)}</span>`).join("")}</div>`
      : "";

    const descText = locDesc(item);

    body.innerHTML = `
      <div class="sheet-head">
        ${item.cdn_image ? `<img class="sheet-icon" src="${esc(item.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
        <div style="flex:1;min-width:0">
          <div class="row-between" style="margin-bottom:4px">
            <h3 class="sheet-title">${item.is_antique ? "✦ " : ""}${esc(locName(item))}</h3>
            <button type="button" class="icon-btn" data-action="closeItemSheet">✕</button>
          </div>
          <div class="sheet-sub">
            ${item.is_antique ? `<span class="badge badge-purple">${esc(t("sheet_antique"))}</span>` : ""}
            ${statusBadge}
          </div>
        </div>
      </div>
      ${treeHtml}
      ${buildsIntoHtml}
      ${statsHtml || descText ? `<div class="sheet-section-title">${esc(t("sheet_properties"))}</div>` : ""}
      ${statsHtml}
      ${descText ? `<p class="sheet-desc">${esc(descText)}</p>` : ""}
      <div class="sheet-actions">
        <button type="button" class="btn ${wished ? "btn-gold" : "btn-ghost"}" data-action="toggleWishlistItem" data-value="${esc(item.id)}">
          ${esc(wished ? t("sheet_unwish") : t("sheet_wish"))}
        </button>
        <button type="button" class="btn btn-danger-ghost" data-action="toggleBanItem" data-value="${esc(item.id)}">
          ${esc(banned ? t("sheet_unban") : t("sheet_ban"))}
        </button>
      </div>
    `;
    if (!silent && !backdrop.classList.contains("hidden") && !backdrop.contains(document.activeElement)) {
      (backdrop.querySelector("button") || backdrop).focus();
    }
  } catch (err) {
    if (request !== itemSeq || state.currentSheetItemId !== itemId) return;
    body.innerHTML = `<p class="helper-text">${esc(t("sheet_err", { msg: err.message }))}</p>`;
  }
}

function renderRecipeNode(node, isRoot = false) {
  const children = node.children || [];
  const recipeRow =
    !node.owned && node.recipe_cost > 0
      ? `<div class="rtree-row recipe-scroll">
           <span style="font-size:17px;width:36px;text-align:center">📜</span>
           <span class="rtree-row-name">${esc(t("sheet_recipe", { name: locName(node) }))}</span>
           <span class="rtree-row-cost">${esc(node.recipe_cost)}g</span>
         </div>`
      : "";

  const childrenBlock =
    children.length || recipeRow
      ? `<div class="${isRoot ? "rtree" : "rtree-children"}">
           ${children.map((ch) => renderRecipeNode(ch, false)).join("")}
           ${recipeRow}
         </div>`
      : "";

  if (isRoot) return childrenBlock;

  return `
    <div class="rtree-node">
      <div role="button" tabindex="0" class="rtree-row ${node.owned ? "owned" : ""}" data-action="openItemSheet" data-value="${esc(node.id)}">
        ${node.cdn_image ? `<img src="${esc(node.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
        <span class="rtree-row-name">${node.is_antique ? "✦ " : ""}${esc(locName(node))}</span>
        ${node.owned ? `<span class="rtree-row-ok">${esc(t("sheet_owned"))}</span>` : `<span class="rtree-row-cost">${esc(node.total_cost || node.cost)}g</span>`}
      </div>
      ${childrenBlock}
    </div>
  `;
}

function closeItemSheet() {
  ++itemSeq;
  state.currentSheetItemId = null;
  closeDialog("itemSheet");
}

async function setMember(field,id) {
  const enabled=!(state.run?.[field] || []).includes(id);
  const env=await api("/api/state/member",{method:"POST",headers:{"Content-Type":"application/json"},body:JSON.stringify({field,id,enabled})});
  applyEnvelope(env);
  return enabled;
}
async function toggleWishlistItem(id) { showToast(t(await setMember("wishlist_items",id) ? "toast_wished" : "toast_unwished")); }
async function toggleWishlistSouvenir(id) { await setMember("wishlist_souvenirs",id); }
async function toggleBanItem(id) { showToast(t(await setMember("banned_items",id) ? "toast_banned" : "toast_unbanned")); }

/* ---------- TAB 2: BUILD / HERO / POOL ---------- */
function renderDifficulty() {
  const cur = state.run?.difficulty || 1;
  const el = document.getElementById("difficultySelector");
  if (!el) return;
  const names = dict().diffs || I18N.en.diffs;
  el.innerHTML = [1, 2, 3, 4, 5, 6]
    .map((d) => `<button type="button" class="diff-btn ${d === cur ? "active" : ""}" title="${esc(names[d])}" data-action="setDifficulty" data-value="${d}">${d === 6 ? "∞" : d}</button>`)
    .join("");
}
async function setDifficulty(d) {
  await patchState({ difficulty: d });
  renderDifficulty();
}

function renderHeroGrid() {
  const q = (document.getElementById("heroSearch")?.value || "").trim().toLowerCase();
  const cur = state.run?.hero_id || "";
  const filtered = state.heroes.filter((h) => {
    if (!q) return true;
    return [h.name, h.name_ru, h.name_en, h.name_zh_cn, h.name_zh_tw, h.id]
      .some((f) => String(f || "").toLowerCase().includes(q));
  });
  const el = document.getElementById("heroGrid");
  if (!el) return;
  el.innerHTML = filtered
    .map(
      (h) => `
      <button type="button" class="hero-tile ${h.id === cur ? "selected" : ""}" data-action="selectHero" data-value="${esc(h.id)}">
        <img src="${esc(h.cdn_image)}" alt="${esc(locName(h))}" loading="lazy" data-image-fallback="fade" />
        <span class="hero-tile-name">${esc(locName(h))}</span>
      </button>`
    )
    .join("");
}

function renderAlliesGrid() {
  const allies = new Set(state.run?.allies || []);
  const cur = state.run?.hero_id || "";
  const cntEl = document.getElementById("alliesCount");
  if (cntEl) cntEl.textContent = String(allies.size);
  const el = document.getElementById("alliesGrid");
  if (!el) return;
  el.innerHTML = state.heroes
    .filter((h) => h.id !== cur)
    .map(
      (h) => `
      <span role="button" tabindex="0" class="ally-chip ${allies.has(h.id) ? "selected" : ""}" data-action="toggleAlly" data-value="${esc(h.id)}">
        <img src="${esc(h.cdn_image)}" alt="" data-image-fallback="hide" />
        ${esc(locName(h))}
      </span>`
    )
    .join("");
}

async function selectHero(heroId) {
  await patchState({ hero_id: heroId });
  showToast(t("toast_hero_selected"));
}

async function toggleAlly(heroId) { await setMember("allies",heroId); }

function renderHeroSelectionState() {
  renderHeroGrid();
  renderAlliesGrid();
  renderDifficulty();
  const el = document.getElementById("activeStratBadge");
  if (el) el.textContent = state.run?.strategy_name || t("strat_auto");
}

function renderStrategies() {
  if (!state.heroDetail) return;
  const activeId = state.run?.strategy_id || "";
  const list = state.heroDetail.strategies || [];
  document.getElementById("strategiesList").innerHTML = list
    .map(
      (s) => `
      <button type="button" class="strat-card ${s.id === activeId ? "active" : ""}" data-action="chooseStrategy" data-value="${esc(s.id)}">
        <span class="row-between" style="margin-bottom:2px">
          <span class="strat-name">${esc(locName(s))}</span>
          ${s.id === activeId ? `<span class="badge badge-emerald">${esc(t("strat_active"))}</span>` : ""}
        </span>
        <span class="strat-summary">${esc(locSummary(s))}</span>
      </button>`
    )
    .join("");
}

async function chooseStrategy(stratId) {
  const s = (state.heroDetail?.strategies || []).find((x) => x.id === stratId);
  if (!s) return;
  const sName = locName(s);
  const env = await api("/api/state/apply-strategy", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({
      hero_id: state.run.hero_id,
      strategy_id: s.id,
      strategy_name: sName,
      strategy_summary: locSummary(s),
      strategy_priorities: s.priorities || [],
      wishlist_items: s.recommended_wishlist || [],
      wishlist_souvenirs: s.recommended_souvenirs || [],
    }),
  });
  applyEnvelope(env);
  renderStrategies();
  showToast(t("toast_strat_applied", { name: sName }));
}

function renderPoolItems() {
  if (!state.heroDetail) return;
  const listEl = document.getElementById("poolItemsList");
  const wishedItems = new Set(state.run?.wishlist_items || []);
  const wishedSouvs = new Set(state.run?.wishlist_souvenirs || []);

  if (state.activePoolTab === "souvenirs") {
    const allSouvs = [...(state.heroDetail.souvenirs_primary || []), ...(state.heroDetail.souvenirs_flex || [])];
    listEl.innerHTML = allSouvs
      .map((s) => {
        const w = wishedSouvs.has(s.id);
        return `
          <div class="pool-item ${w ? "wished" : ""}">
            <img class="souv-thumb" src="${esc(s.cdn_image)}" alt="" loading="lazy" data-image-fallback="hide" />
            <div class="pool-item-body">
              <div class="pool-item-name">${esc(locName(s))}</div>
              <div class="pool-item-meta">${esc(locDesc(s))}</div>
            </div>
            <button type="button" class="wish-star ${w ? "active" : ""}" data-action="toggleWishlistSouvenir" data-value="${esc(s.id)}">${w ? "★" : "☆"}</button>
          </div>`;
      })
      .join("");
    return;
  }

  const arr = state.activePoolTab === "antiques" ? state.heroDetail.antiques || [] : state.heroDetail.items || [];
  listEl.innerHTML = arr
    .map((it) => {
      const w = wishedItems.has(it.id);
      return `
        <div class="pool-item ${w ? "wished" : ""}">
          <img class="item-thumb" style="width:42px;height:32px" src="${esc(it.cdn_image)}" alt="" loading="lazy" data-image-fallback="hide" data-action="openItemSheet" data-value="${esc(it.id)}" />
          <div role="button" tabindex="0" class="pool-item-body" data-action="openItemSheet" data-value="${esc(it.id)}">
            <div class="pool-item-name">${it.is_antique ? "✦ " : ""}${esc(locName(it))}</div>
            <div class="pool-item-meta">${esc(it.total_cost)}g · ${esc((it.stats || []).slice(0, 2).join(", "))}</div>
          </div>
          <button type="button" class="wish-star ${w ? "active" : ""}" data-action="toggleWishlistItem" data-value="${esc(it.id)}">${w ? "★" : "☆"}</button>
        </div>`;
    })
    .join("");
}

function renderBuildTab() {
  const invEl = document.getElementById("inventoryList");
  if (invEl) {
    invEl.innerHTML = state.inventoryDetailed.length
      ? state.inventoryDetailed
          .map(
            (it) => `
            <span role="button" tabindex="0" class="inv-chip" data-action="openItemSheet" data-value="${esc(it.id)}">
              ${it.cdn_image ? `<img src="${esc(it.cdn_image)}" alt="" data-image-fallback="hide" />` : ""}
              ${esc(locName(it))}
            </span>`
          )
          .join("")
      : `<span class="helper-tiny">${esc(t("inv_empty"))}</span>`;
  }

  const souvEl = document.getElementById("ownedSouvenirsList");
  if (souvEl) {
    souvEl.innerHTML = state.ownedSouvenirsDetailed.length
      ? state.ownedSouvenirsDetailed
          .map(
            (s) => `
            <span class="inv-chip" style="border-color:var(--purple)">
              ${s.cdn_image ? `<img src="${esc(s.cdn_image)}" style="border-radius:50%;width:20px;height:20px" alt="" data-image-fallback="hide" />` : ""}
              ${esc(locName(s))}
            </span>`
          )
          .join("")
      : "";
  }

  const banned = state.run?.banned_items || [];
  const banWrap = document.getElementById("bannedItemsWrap");
  if (banWrap) {
    banWrap.classList.toggle("hidden", !banned.length);
    document.getElementById("bannedItemsList").innerHTML = banned
      .map(
        (iid) => `<span role="button" tabindex="0" class="inv-chip" style="border-color:var(--crimson)" data-action="toggleBanItem" data-value="${esc(iid)}">↩ ${esc(iid.replace(/^item_(dc_)?/, ""))}</span>`
      )
      .join("");
  }
}

/* ---------- TAB 3: STRANGE EXCHANGE (64 COGS & HERO UNLOCKS) ---------- */
async function loadMetaTreeMobile() {
  try {
    state.metaTree = await api("/api/meta/tree");
    renderCogsTab();
    if (state.live?.status !== "in_game") renderLiveTab();
  } catch (e) {
    console.error("Meta load error:", e);
  }
}

function renderQuickMetaHintHtml() {
  const mt = state.metaTree;
  if (!mt || !(mt.next_recommendations || []).length) return "";
  const top = mt.next_recommendations[0];
  const ptsUnit = t("pts_unit");
  return `
    <div class="card" style="margin-top:10px;border-color:rgba(251,191,36,0.4)">
      <div class="row-between" style="margin-bottom:6px">
        <h2 class="card-title">${esc(t("quick_meta_title"))}</h2>
        <span class="badge badge-gold">${mt.unlocked_count || 0}/64</span>
      </div>
      <div class="meta-rec-card">
        <div class="meta-rec-top">
          <span class="badge badge-emerald">#1 · ${esc(locBranch(top))} T${esc(top.tier)}</span>
          <span class="badge badge-gold">${esc(top.cost)} ${esc(ptsUnit)} · ${esc(mt.next_point_cogs || 20)} ⚙️/${esc(ptsUnit)}</span>
        </div>
        <div class="meta-rec-title">${esc(locName(top))}</div>
        <div class="meta-rec-desc">${esc(locReason(top) || locDesc(top))}</div>
        <div class="meta-rec-foot">
          <button type="button" class="btn btn-ghost btn-sm" data-action="switchTab" data-value="cogs">${esc(t("quick_meta_all"))}</button>
          <button type="button" class="btn btn-gold btn-sm" data-action="toggleMetaNodeMobile" data-value="${esc(top.node_id)}">${esc(t("quick_meta_got"))}</button>
        </div>
      </div>
    </div>`;
}

function renderCogsTab() {
  const root = document.getElementById("cogsMobileRoot");
  if (!root) return;
  const mt = state.metaTree;
  if (!mt) {
    root.innerHTML = `<div class="card"><p class="helper-text">${esc(t("cogs_loading"))}</p></div>`;
    return;
  }
  const unlocked = new Set(mt.unlocked_nodes || []);
  const recIds = new Set((mt.next_recommendations || []).map((r) => r.node_id));
  const recs = mt.next_recommendations || [];
  const ptsUnit = t("pts_unit");
  const selHero = mt.selected_hero_id || "";
  const effHero = mt.effective_hero_id || "";
  const selBuild = mt.selected_build_type || "auto";
  const effBuild = mt.effective_build_type || "magic";
  const availBuilds = mt.available_builds || [];

  const heroOptsHtml = [
    `<option value="" ${!selHero ? "selected" : ""}>${esc(t("cogs_hero_auto"))}${!selHero && mt.effective_hero_name ? " · ⚡ " + esc(mt.effective_hero_name) : ""}</option>`,
    ...(state.heroes || []).map(
      (h) => `<option value="${esc(h.id)}" ${selHero === h.id ? "selected" : ""}>${esc(locName(h))}</option>`
    ),
  ].join("");

  const buildPillsHtml = availBuilds
    .map((b) => {
      const isSel = selBuild === b.id;
      const isAutoRes = selBuild === "auto" && b.id === effBuild;
      const cls = ["meta-build-pill", isSel ? "active" : "", isAutoRes ? "resolved" : ""].filter(Boolean).join(" ");
      return `<button type="button" class="${cls}" data-action="setMetaProfileMobile" data-value="${esc(selHero)}" data-extra="${esc(b.id)}">${esc(b.short_label || b.label)}</button>`;
    })
    .join("");

  const heroNoteHtml = mt.hero_tree_note
    ? `<div class="meta-hero-note">💡 ${esc(mt.hero_tree_note)}</div>`
    : `<div class="meta-hero-note muted">💡 ${esc(t("cogs_profile_hint"))}</div>`;

  const recsHtml = recs.length
    ? `<div class="meta-rec-list">${recs
        .map(
          (r, i) => `
          <div class="meta-rec-card">
            <div class="meta-rec-top">
              <span class="badge badge-emerald">#${i + 1} · ${esc(locBranch(r))} (T${esc(r.tier)})</span>
              <span class="badge ${r.priority_tier === "S+" || r.priority_tier === "S" ? "badge-gold" : "badge-sky"}">${esc(r.priority_tier)}</span>
            </div>
            <div class="meta-rec-title">${esc(locName(r))}</div>
            <div class="meta-rec-desc">${esc(locDesc(r))}</div>
            <div class="meta-rec-desc" style="color:#fff">${esc(locReason(r))}</div>
            <div class="meta-rec-foot">
              <span class="helper-tiny">${t("cogs_price", { cost: esc(r.cost) })}</span>
              <button type="button" class="btn btn-gold btn-sm" data-action="toggleMetaNodeMobile" data-value="${esc(r.node_id)}">${esc(t("cogs_mark"))}</button>
            </div>
          </div>`
        )
        .join("")}</div>`
    : `<p class="helper-text">${esc(t("exch_all_maxed"))}</p>`;

  const nodesMap = mt.nodes || {};
  const branchesHtml = (mt.branches || [])
    .map((br) => {
      const done = br.node_ids.filter((id) => unlocked.has(id)).length;
      const btns = br.node_ids
        .map((nid) => {
          const n = nodesMap[nid];
          if (!n) return "";
          const cls = [
            "meta-node-btn",
            unlocked.has(nid) ? "unlocked" : "",
            recIds.has(nid) ? "recommended" : "",
            n.priority_tier === "TRAP" ? "trap" : "",
            n.priority_tier === "C" ? "low-prio" : "",
          ]
            .filter(Boolean)
            .join(" ");
          return `
            <button type="button" class="${cls}" data-action="toggleMetaNodeMobile" data-value="${esc(nid)}">
              <div class="meta-node-name">${unlocked.has(nid) ? "✓ " : ""}${esc(locName(n))}</div>
              <div class="meta-node-sub"><span>T${esc(n.tier)} · ${esc(n.priority_tier)}</span><span>${esc(n.cost)} ${esc(ptsUnit)}</span></div>
            </button>`;
        })
        .join("");
      return `
        <details class="meta-branch-block" ${done > 0 && done < 8 ? "open" : ""}>
          <summary>
            <span style="border-left:3px solid ${esc(br.color)};padding-left:7px">${esc(locName(br))}</span>
            <span class="helper-tiny">${done}/8 · ${esc(br.rank_tag || "")}</span>
          </summary>
          <div class="meta-node-grid">${btns}</div>
        </details>`;
    })
    .join("");

  const heroesHtml = (mt.hero_unlock_guide || [])
    .map(
      (h) => `
      <div role="button" tabindex="0" class="meta-hero-row ${effHero === h.hero_id ? "active" : ""}" style="cursor:pointer" data-action="setMetaProfileMobile" data-value="${esc(h.hero_id)}" data-extra="auto">
        <img src="${esc(h.cdn_image)}" alt="" data-image-fallback="hide" />
        <div style="flex:1;min-width:0">
          <div class="meta-node-name">${esc(locName(h))} <span class="helper-tiny">(${esc(h.cost)} ⚙️)</span></div>
          <div class="meta-rec-desc" style="margin:2px 0 0">${esc(locReason(h))}</div>
        </div>
        <span class="badge ${h.tier === "S+" || h.tier === "S" ? "badge-gold" : h.tier === "TRAP" ? "badge-muted" : "badge-sky"}">${esc(h.tier)}</span>
      </div>`
    )
    .join("");

  const tipsHtml = (mt.farming_tips || []).map((tip) => `<li>${esc(tip)}</li>`).join("");

  const respecHtml = mt.respec_tip ? `<div class="meta-respec-box">${esc(mt.respec_tip)}</div>` : "";

  root.innerHTML = `
    <div class="card">
      <div class="row-between" style="margin-bottom:8px">
        <h2 class="card-title">${esc(t("cogs_profile_title"))}</h2>
        ${mt.build_label ? `<span class="badge badge-gold">${esc(mt.build_label)}</span>` : ""}
      </div>
      <select class="text-input" style="margin-bottom:8px" data-profile-select>${heroOptsHtml}</select>
      <div class="meta-build-pills">${buildPillsHtml}</div>
      ${heroNoteHtml}
    </div>

    <div class="card">
      <div class="row-between" style="margin-bottom:8px">
        <h2 class="card-title">${esc(t("cogs_title"))}</h2>
        <span class="badge badge-gold">${mt.points_spent || 0}/${mt.points_total || 146} ${esc(ptsUnit)}</span>
      </div>
      ${respecHtml}
      <div class="meta-phase-box">${esc(mt.phase_summary || "")}</div>
      ${recsHtml}
    </div>

    <div class="card">
      <div class="row-between" style="margin-bottom:8px">
        <h2 class="card-title">${esc(t("cogs_tree_title"))}</h2>
        <button type="button" class="btn btn-danger-ghost btn-sm" data-action="resetMetaNodesMobile">${esc(t("cogs_reset"))}</button>
      </div>
      ${branchesHtml}
    </div>

    <div class="card">
      <h2 class="card-title" style="margin-bottom:8px">${esc(t("cogs_heroes_title"))}</h2>
      ${heroesHtml}
    </div>

    <div class="card">
      <h2 class="card-title">${esc(t("cogs_tips_title"))}</h2>
      <ul class="meta-tips">${tipsHtml}</ul>
    </div>`;
}

async function setMetaProfileMobile(heroId, buildType) {
  try {
    state.metaTree = await api("/api/meta/profile", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ hero_id: heroId || "", build_type: buildType || "auto" }),
    });
    renderCogsTab();
    if (state.live?.status !== "in_game") renderLiveTab();
  } catch (err) {
    showToast(err.message, true);
  }
}

async function toggleMetaNodeMobile(nodeId) {
  const mt = state.metaTree;
  if (!mt) return;
  const enabled = !(mt.unlocked_nodes || []).includes(nodeId);
  try {
    state.metaTree = await api("/api/meta/progress", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({node_id:nodeId,enabled}),
    });
    renderCogsTab();
    if (state.live?.status !== "in_game") renderLiveTab();
  } catch (err) {
    showToast(err.message, true);
  }
}

async function resetMetaNodesMobile() {
  if (!confirm(t("confirm_reset_cogs"))) return;
  try {
    state.metaTree = await api("/api/meta/progress", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ reset: true }),
    });
    renderCogsTab();
    showToast(t("toast_cogs_reset"));
  } catch (err) {
    showToast(err.message, true);
  }
}

/* ---------- Settings & QR ---------- */
function renderSettings() {
  const s = state.settings;
  if (!s) return;
  const langEl = document.getElementById("setLanguage");
  if (langEl) langEl.value = normLang(s.language || curLang());
  document.getElementById("setLiveWatch").checked = s.live_watch !== false;
  const freqEl = document.getElementById("setScanInterval");
  if (freqEl) {
    const freqVal = String(Number(s.live_interval_sec || 1.0));
    if (![...freqEl.options].some((o) => o.value === freqVal)) {
      const opt = document.createElement("option");
      opt.value = freqVal;
      opt.textContent = `${freqVal}s`;
      freqEl.append(opt);
    }
    freqEl.value = freqVal;
  }
  document.getElementById("keyStatusLabel").textContent = s.openai_api_key_set
    ? t("key_set", { masked: "••••" })
    : t("key_not_set");
  const modelSel = document.getElementById("setModel");
  const curModel = s.openai_model || "gpt-6.2-sol";
  if (![...modelSel.options].some((o) => o.value === curModel)) {
    const opt = document.createElement("option");
    opt.value = curModel;
    opt.textContent = curModel;
    modelSel.prepend(opt);
  }
  modelSel.value = curModel;
  document.getElementById("setHotkey").value = s.hotkey || "F8";


  const hk = state.hotkey;
  const hkEl = document.getElementById("hotkeyStatusHint");
  if (hk && hkEl) {
    hkEl.textContent = hk.active ? t("hk_active", { hk: hk.hotkey }) : (hk.pending ? "" : hk.error || "");
    hkEl.style.color = hk.active ? "var(--emerald)" : "var(--crimson)";
  }
  if (state.meta?.counts) {
    const c = state.meta.counts;
    document.getElementById("dbMetaInfo").textContent = t("db_counts", {
      heroes: c.heroes,
      antiques: c.antiques,
      items: c.items,
      souvenirs: c.souvenirs,
    });
  }
}

function renderQrBoxes() {
  const box = document.getElementById("inlineQrBox");
  if (!box) return;
  if (!state.addresses.length) {
    box.innerHTML = `<span class="helper-tiny">${esc(t("qr_no_addrs"))}</span>`;
    return;
  }
  const cur = state.addresses[state.selectedAddrIdx] || state.addresses[0];
  const tabs = state.addresses
    .map(
      (a, i) =>
        `<button type="button" class="btn btn-sm ${i === state.selectedAddrIdx ? "btn-gold" : "btn-ghost"}" data-action="selectAddr" data-value="${i}">${esc(a.label)}</button>`
    )
    .join("");
  box.innerHTML = `
    <div class="addr-tabs">${tabs}</div>
    <div class="qr-svg-wrap"><img src="/api/qr.svg?url=${encodeURIComponent(cur.url)}" alt="QR" /></div>
    <div class="qr-url">${esc(cur.url)}</div>
  `;
}
function selectAddr(idx) {
  state.selectedAddrIdx = idx;
  renderQrBoxes();
}

async function uploadScanFile(file) {
  const fd = new FormData();
  fd.append("file", file);
  fd.append("engine", "local");
  try {
    setScanning(true, t("scan_uploading"));
    const data = await api("/api/scan/upload", { method: "POST", body: fd });
    state.forceShowLastMatch = true;
    applyEnvelope(data, true);
    closeSettingsSheet();
    switchTab("live");
  } catch (err) {
    showToast(err.message, true);
  } finally {
    setScanning(false);
  }
}

/* ---------- Collection Hunter & Run History Tab ---------- */
async function loadProgressData() {
  try {
    const [col, hist] = await Promise.all([api("/api/collection"), api("/api/history")]);
    state.collection = col;
    state.huntMode = !!col?.hunt_mode;
    state.history = hist;
    renderProgressTab();
  } catch (err) {
    showToast(err.message, true);
  }
}

async function toggleHuntModeMobile() {
  const next = !state.huntMode;
  const col = await api("/api/collection/hunt", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ enabled: next }),
  });
  state.collection = col;
  state.huntMode = !!col?.hunt_mode;
  renderProgressTab();
  renderLiveTab();
}

async function toggleCollectionItemMobile(id, category) {
  if (!id || !category) return;
  const col = await api("/api/collection/toggle", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ category, id }),
  });
  state.collection = col;
  state.huntMode = !!col?.hunt_mode;
  renderProgressTab();
}

function setProgressSubTab(sub) {
  state.progressSubTab = sub === "history" ? "history" : "collection";
  renderProgressTab();
}

function setCollectionCat(cat) {
  state.collectionCat = cat || "achievements";
  renderProgressTab();
}

async function markRunOutcomeMobile(id, outcome) {
  const hist = await api("/api/history/mark", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ id: id || "current", outcome }),
  });
  state.history = hist;
  const col = await api("/api/collection").catch(() => null);
  if (col) { state.collection = col; state.huntMode = !!col.hunt_mode; }
  renderProgressTab();
}

async function deleteRunMobile(id) {
  if (!id) return;
  const hist = await api("/api/history/delete", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ id }),
  });
  state.history = hist;
  renderProgressTab();
}

function fmtDur(sec) {
  const s = Math.max(0, Math.round(Number(sec || 0)));
  const m = Math.floor(s / 60);
  const r = s % 60;
  return `${m}:${String(r).padStart(2, "0")}`;
}

function renderProgressTab() {
  const root = document.getElementById("progressRoot");
  if (!root) return;
  const col = state.collection;
  const hist = state.history;
  const sub = state.progressSubTab;

  const subTabsHtml = `
    <div class="sub-tabs" style="margin-bottom:12px">
      <button type="button" class="sub-tab ${sub === "collection" ? "active" : ""}" data-action="setProgressSubTab" data-value="collection">${esc(t("prog_sub_col"))}</button>
      <button type="button" class="sub-tab ${sub === "history" ? "active" : ""}" data-action="setProgressSubTab" data-value="history">${esc(t("prog_sub_hist"))}</button>
    </div>`;

  if (sub === "collection") {
    if (!col) {
      root.innerHTML = subTabsHtml + `<div class="card"><p class="helper-text">${esc(t("prog_loading"))}</p></div>`;
      return;
    }
    const sm = col.summary || {};
    const bar = (lbl, done, tot) => {
      const pct = tot > 0 ? Math.min(100, Math.round((done * 100) / tot)) : 0;
      return `
        <div class="prog-stat-box">
          <div class="prog-stat-top"><span>${esc(lbl)}</span><span>${done}/${tot}</span></div>
          <div class="prog-track"><div class="prog-fill" style="width:${pct}%"></div></div>
        </div>`;
    };
    const cat = state.collectionCat || "achievements";
    const cats = [
      ["achievements", t("prog_achs"), "achievement"],
      ["heroes", t("prog_heroes"), "hero"],
      ["relics", t("prog_relics"), "relic"],
      ["souvenirs", t("prog_souvs"), "souvenir"],
    ];
    const activeCatMeta = cats.find((c) => c[0] === cat) || cats[0];
    let items = [...(col[activeCatMeta[0]] || [])];
    if (cat === "heroes") {
      // Show uncleared heroes first so it's effortless to see who is left for the 5+ challenge
      items.sort((a, b) => Number(!!a.done) - Number(!!b.done) || String(a.name || a.id).localeCompare(String(b.name || b.id)));
    }
    const heroHintHtml = cat === "heroes"
      ? `<p class="helper-tiny" style="margin:0 0 10px;color:var(--text-2)">💡 ${esc(t("prog_heroes_sync_hint"))}</p>`
      : "";
    const listHtml = items.map((it) => {
      const thumb = it.icon
        ? `<img class="col-thumb ${cat === "heroes" ? "hero" : ""}" src="${esc(it.icon)}" alt="" loading="lazy" />`
        : "";
      const subDesc = it.desc
        ? `<div class="col-row-desc">${esc(it.desc)}</div>`
        : (cat === "heroes" ? `<div class="col-row-desc" style="color:${it.done ? "#34d399" : "#ff6b93"}">${esc(t(it.done ? "prog_hero_won" : "prog_hero_unwon"))}</div>` : "");
      return `
      <button type="button" class="col-row ${it.done ? "done" : ""}" data-action="toggleCollectionItemMobile" data-value="${esc(it.id)}" data-extra="${esc(activeCatMeta[2])}">
        ${thumb}
        <div style="min-width:0;flex:1">
          <div class="col-row-title">${esc(it.name || it.id)}</div>
          ${subDesc}
        </div>
        <span class="col-check">${it.done ? "✓" : ""}</span>
      </button>`;
    }).join("");

    root.innerHTML = `
      ${subTabsHtml}
      <div class="hunt-banner ${state.huntMode ? "active" : ""}">
        <div style="min-width:0">
          <div class="col-row-title">${esc(t("prog_hunt_title"))}</div>
          <div class="col-row-desc">${esc(t("prog_hunt_desc"))}</div>
        </div>
        <button type="button" class="btn ${state.huntMode ? "btn-gold" : "btn-ghost"} btn-sm" data-action="toggleHuntModeMobile">${esc(t(state.huntMode ? "prog_on" : "prog_off"))}</button>
      </div>
      <div class="prog-bars">
        ${bar(t("prog_achs"), sm.achievements_done || 0, sm.achievements_total || 28)}
        ${bar(t("prog_heroes"), sm.heroes_done || 0, sm.heroes_total || 31)}
        ${bar(t("prog_relics"), sm.relics_done || 0, sm.relics_total || 25)}
        ${bar(t("prog_souvs"), sm.souvenirs_done || 0, sm.souvenirs_total || 186)}
      </div>
      <div class="card">
        <div class="sub-tabs" style="margin-bottom:10px;flex-wrap:wrap">
          ${cats.map(([k, lbl]) => `<button type="button" class="sub-tab ${cat === k ? "active" : ""}" data-action="setCollectionCat" data-value="${esc(k)}">${esc(lbl)}</button>`).join("")}
        </div>
        ${heroHintHtml}
        <div class="col-list">${listHtml}</div>
      </div>`;
    return;
  }

  // History & Winrate Analytics sub-tab
  const an = hist?.analytics || {};
  const activeRun = hist?.active_run || null;
  const records = hist?.records || [];

  const activeHtml = activeRun ? `
    <div class="card" style="border-color:rgba(251,191,36,0.5)">
      <div class="row-between" style="margin-bottom:6px">
        <h2 class="card-title">${esc(t("prog_active_run"))}: ${esc(activeRun.hero_name || activeRun.hero_id)}</h2>
        <span class="badge badge-gold">${esc(fmtDur(activeRun.duration_sec))}</span>
      </div>
      <div class="hist-actions">
        <button type="button" class="btn btn-gold btn-sm" data-action="markRunOutcomeMobile" data-value="current" data-extra="win">${esc(t("prog_btn_win"))}</button>
        <button type="button" class="btn btn-danger-ghost btn-sm" data-action="markRunOutcomeMobile" data-value="current" data-extra="loss">${esc(t("prog_btn_loss"))}</button>
      </div>
    </div>` : "";

  const topHeroes = (an.top_heroes || []).slice(0, 5);
  const topSouvs = (an.top_souvenirs || []).slice(0, 5);
  const statsRow = (arr, title) => arr.length ? `
    <div class="card">
      <h2 class="card-title" style="margin-bottom:8px">${esc(title)}</h2>
      <div class="col-list">
        ${arr.map((x) => `
          <div class="col-row" style="cursor:default">
            <span class="col-row-title">${esc(x.name || x.id)}</span>
            <span class="badge ${x.winrate_pct >= 50 ? "badge-emerald" : "badge-muted"}">${x.wins}W / ${x.runs} · ${x.winrate_pct}%</span>
          </div>`).join("")}
      </div>
    </div>` : "";

  const recHtml = records.length ? records.slice(0, 30).map((r) => {
    const oCls = r.outcome === "win" ? "badge-emerald" : (r.outcome === "loss" ? "badge-crimson" : "badge-muted");
    const oLbl = r.outcome === "win" ? t("prog_outcome_win") : (r.outcome === "loss" ? t("prog_outcome_loss") : t("prog_outcome_finished"));
    return `
      <div class="hist-run-card ${esc(r.outcome)}">
        <div class="row-between">
          <strong>${esc(r.hero_name || r.hero_id)} ${r.difficulty ? `· ${esc(r.difficulty)}` : ""}</strong>
          <span class="badge ${oCls}">${esc(oLbl)}</span>
        </div>
        <div class="helper-tiny" style="margin-top:4px">
          ⏱ ${esc(fmtDur(r.duration_sec))} · 💰 ${esc(r.peak_gold || 0)}g · 🏺 ${(r.relics || []).length} · 🎟 ${(r.souvenirs || []).length}
        </div>
        ${(r.souvenir_names || []).length ? `<div class="helper-tiny" style="margin-top:3px;color:var(--text-2)">${esc(r.souvenir_names.slice(0, 4).join(", "))}</div>` : ""}
        <div class="hist-actions">
          <button type="button" class="btn btn-ghost btn-sm" data-action="markRunOutcomeMobile" data-value="${esc(r.id)}" data-extra="win">${esc(t("prog_btn_win"))}</button>
          <button type="button" class="btn btn-ghost btn-sm" data-action="markRunOutcomeMobile" data-value="${esc(r.id)}" data-extra="loss">${esc(t("prog_btn_loss"))}</button>
          <button type="button" class="btn btn-danger-ghost btn-sm" data-action="deleteRunMobile" data-value="${esc(r.id)}">${esc(t("prog_delete"))}</button>
        </div>
      </div>`;
  }).join("") : `<p class="helper-text">${esc(t("prog_no_runs"))}</p>`;

  root.innerHTML = `
    ${subTabsHtml}
    ${activeHtml}
    <div class="hist-kpi-grid">
      <div class="hist-kpi"><div class="hist-kpi-val">${an.total_runs || 0}</div><div class="hist-kpi-lbl">${esc(t("prog_runs"))}</div></div>
      <div class="hist-kpi"><div class="hist-kpi-val">${an.winrate_pct || 0}%</div><div class="hist-kpi-lbl">${esc(t("prog_winrate"))}</div></div>
      <div class="hist-kpi"><div class="hist-kpi-val">${esc(fmtDur(an.avg_duration_sec || 0))}</div><div class="hist-kpi-lbl">${esc(t("prog_avg_time"))}</div></div>
    </div>
    ${statsRow(topHeroes, t("prog_top_heroes"))}
    ${statsRow(topSouvs, t("prog_top_souvs"))}
    <div class="card">
      <h2 class="card-title" style="margin-bottom:8px">${esc(t("prog_recent_runs"))}</h2>
      ${recHtml}
    </div>`;
}

/* ---------- Event Listeners ---------- */
const hudActions = {chooseStrategy,closeItemSheet,closeSettingsSheet,deleteRunMobile,markRunOutcomeMobile,openItemSheet,
  resetMetaNodesMobile,selectAddr,selectHero,setCollectionCat,setDifficulty,setMetaProfileMobile,setProgressSubTab,
  showLastMatchPreview,switchTab,toggleAlly,toggleBanItem,toggleCollectionItemMobile,toggleHuntModeMobile,
  toggleMetaNodeMobile,toggleSkillAugmentBoost,toggleWishlistItem,toggleWishlistSouvenir};
document.addEventListener("DOMContentLoaded", async () => {
  document.addEventListener("click",event=>{
    const control=event.target.closest("[data-action]");
    if (control && Object.hasOwn(hudActions,control.dataset.action)) {
      let value=control.dataset.value;
      if (["selectAddr","setDifficulty"].includes(control.dataset.action)) value=Number(value);
      Promise.resolve(hudActions[control.dataset.action](value,control.dataset.extra)).catch(e=>showToast(e.message,true));
    } else if (event.target.id==="itemSheet") closeItemSheet();
    else if (event.target.id==="settingsSheet") closeSettingsSheet();
  });
  document.addEventListener("keydown",event=>{
    const modal=document.querySelector('[role="dialog"]:not(.hidden)');
    if (event.key==="Escape" && modal) {
      if (modal.id==="itemSheet") closeItemSheet(); else closeSettingsSheet();
      event.preventDefault(); return;
    }
    if (event.key==="Tab" && modal) {
      const tabs=[...modal.querySelectorAll('button:not(:disabled),input:not(:disabled),select:not(:disabled),[tabindex="0"]')].filter(el=>el.getClientRects().length);
      const first=tabs[0],last=tabs.at(-1);
      if (first && event.shiftKey && (document.activeElement===first || document.activeElement===modal)) { event.preventDefault(); last.focus(); }
      else if(first && !event.shiftKey && document.activeElement===last) { event.preventDefault(); first.focus(); }
    }
    if ((event.key==="Enter" || event.key===" ") && event.target.matches('[role="button"][data-action]')) {
      event.preventDefault(); event.target.click();
    }
  });
  document.addEventListener("change",e=>{ if (e.target.matches("[data-profile-select]")) setMetaProfileMobile(e.target.value,"auto"); });
  document.addEventListener("error",e=>{const el=e.target;if(el.dataset?.imageFallback==="hide")el.hidden=true;else if(el.dataset?.imageFallback==="fade")el.style.opacity="0.2";},true);
  applyStaticI18n();

  if (window.isSecureContext && "serviceWorker" in navigator) {
    navigator.serviceWorker.register("/sw.js").catch(() => {});
  }

  document.querySelectorAll(".dock-tab").forEach((btn) => {
    btn.addEventListener("click", () => switchTab(btn.dataset.tab));
  });

  document.querySelectorAll("#poolSubTabs .sub-tab").forEach((btn) => {
    btn.addEventListener("click", () => {
      state.activePoolTab = btn.dataset.pool;
      document.querySelectorAll("#poolSubTabs .sub-tab").forEach((b) => b.classList.toggle("active", b === btn));
      renderPoolItems();
    });
  });

  document.getElementById("liveStatusPill").addEventListener("click", toggleLivePause);
  document.getElementById("btnWakeLock").addEventListener("click", toggleWakeLock);
  document.getElementById("btnOpenSettings").addEventListener("click", openSettingsSheet);
  document.getElementById("btnAskAi").addEventListener("click", askAiContext);
  document.getElementById("heroSearch").addEventListener("input", renderHeroGrid);

  document.getElementById("setLanguage")?.addEventListener("change", async (e) => {
    const language = normLang(e.target.value);
    try {
      const res = await api("/api/settings", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ language }),
      });
      state.settings = res.settings;
      state.hotkey = res.hotkey;
      await onLanguageChanged();
      showToast(t("toast_lang_changed"));
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("uploadScanInput").addEventListener("change", (e) => {
    const f = e.target.files?.[0];
    if (f) uploadScanFile(f);
    e.target.value = "";
  });

  document.getElementById("btnResetRun").addEventListener("click", async () => {
    if (!confirm(t("confirm_reset_run"))) return;
    try {
      const env = await api("/api/state/reset", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ keep_hero: false }),
      });
      state.forceShowLastMatch = false;
      applyEnvelope(env);
      showToast(t("toast_run_reset"));
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("settingsForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      const prevLang = curLang();
      const nextLang = normLang(document.getElementById("setLanguage")?.value || prevLang);
      const payload = {
        language: nextLang,
        live_watch: document.getElementById("setLiveWatch").checked,
        live_interval_sec: Number(document.getElementById("setScanInterval")?.value || 1.0),
        openai_model: document.getElementById("setModel").value,
        hotkey: document.getElementById("setHotkey").value.trim(),

      };

      const res = await api("/api/settings", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
      });

      state.settings = res.settings;
      state.hotkey = res.hotkey;
      if (state.live && typeof state.settings?.live_watch === "boolean") {
        state.live.enabled = state.settings.live_watch;
      }
      if (nextLang !== prevLang) {
        await onLanguageChanged();
      } else {
        renderSettings();
        renderHeader();
      }
      closeSettingsSheet();
      showToast(t("toast_settings_saved"));
    } catch (err) {
      showToast(err.message, true);
    }
  });

  await bootstrap();
  connectWS();

  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "visible") {
      connectWS();
      if (state.wakeLockWanted && !state.wakeLock) requestWakeLock();
    }
  });
});
