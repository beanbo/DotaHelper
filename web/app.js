/* Dota 2 Dark Carnival — Realtime Live HUD Companion PWA */

const state = {
  meta: null,
  heroes: [],
  settings: null,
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
};

const SCREEN_LABELS = {
  shop: "Лавка",
  souvenir_choice: "Помятыш",
  augment_choice: "Ячейка примочки",
  event_choice: "Событие NPC",
  strange_exchange: "Странный обмен",
  hero_select: "Выбор героя",
  gameplay: "В бою",
  other: "Экран",
};

const ACTION_MODE_LABELS = {
  BUY_ITEMS: "🛒 ПОКУПКА",
  REROLL_FIRST: "🎲 РЕРОЛЛ",
  SKIP_AND_SAVE: "💰 КОПИТЬ",
  PICK_CARD: "🎴 ВЫБОР",
  SOCKET_AUGMENT: "💎 ПРИМОЧКА",
};

const VERDICT_LABELS = {
  MUST_BUY: { text: "БРАТЬ", cls: "badge-emerald" },
  BUY: { text: "ХОРОШО", cls: "badge-sky" },
  CONSIDER: { text: "ПО СИТУАЦИИ", cls: "badge-amber" },
  SKIP: { text: "ПРОПУСТИТЬ", cls: "badge-muted" },
};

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
    showToast("Экран гаснет как обычно");
    return;
  }
  state.wakeLockWanted = true;
  await requestWakeLock();
}

async function requestWakeLock() {
  if (!("wakeLock" in navigator)) {
    showToast("Wake Lock не поддерживается браузером", true);
    return;
  }
  try {
    state.wakeLock = await navigator.wakeLock.request("screen");
    document.getElementById("btnWakeLock")?.classList.add("active");
    state.wakeLock.addEventListener("release", () => {
      state.wakeLock = null;
      document.getElementById("btnWakeLock")?.classList.remove("active");
    });
    showToast("Экран не будет гаснуть ☀️");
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
}

function openSettingsSheet() {
  renderSettings();
  renderQrBoxes();
  document.getElementById("settingsSheet").classList.remove("hidden");
}

function closeSettingsSheet() {
  document.getElementById("settingsSheet").classList.add("hidden");
}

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
    clearInterval(wsPingTimer);
    wsPingTimer = setInterval(() => {
      if (ws.readyState === WebSocket.OPEN) {
        try { ws.send(JSON.stringify({ action: "ping" })); } catch {}
      }
    }, 20000);
  };

  ws.onclose = () => {
    clearInterval(wsPingTimer);
    clearTimeout(wsReconnectTimer);
    wsReconnectTimer = setTimeout(connectWS, 1500);
  };

  ws.onmessage = (evt) => {
    let msg;
    try { msg = JSON.parse(evt.data); } catch { return; }
    const { event, data } = msg;
    if (event === "connected" || event === "state_updated") {
      applyEnvelope(data);
    } else if (event === "live_update") {
      applyEnvelope(data);
      if (data.modal_opened && navigator.vibrate) {
        try { navigator.vibrate(25); } catch {}
      }
    } else if (event === "scan_started") {
      const label = data.trigger === "ask_ai"
        ? "ИИ анализирует экран и весь контекст..."
        : data.trigger === "hotkey"
        ? "Хоткей ПК — сканирую..."
        : "Анализирую...";
      setScanning(true, label);
    } else if (event === "scan_result") {
      setScanning(false);
      state.forceShowLastMatch = true;
      applyEnvelope(data);
      switchTab("live");
      if (navigator.vibrate) {
        try { navigator.vibrate([30, 25, 45]); } catch {}
      }
      showToast(data.scan?.engine === "ai" ? "🧠 Ответ ИИ готов" : "Готово!");
    } else if (event === "scan_error") {
      setScanning(false);
      showToast(data.error || "Ошибка анализа", true);
    } else if (event === "settings_updated") {
      state.settings = data.settings;
      state.hotkey = data.hotkey;
      renderSettings();
      renderHeader();
    } else if (event === "meta_updated") {
      state.metaTree = data;
      renderHeader();
      renderCogsTab();
      if (state.live?.status !== "in_game") renderLiveTab();
    }
  };
}

function setScanning(flag, title = "Спрашиваю ИИ...") {
  state.scanning = flag;
  const banner = document.getElementById("scanBanner");
  const btn = document.getElementById("btnAskAi");
  if (banner) {
    document.getElementById("scanBannerTitle").textContent = title;
    banner.classList.toggle("hidden", !flag);
  }
  if (btn) {
    btn.disabled = flag;
    btn.textContent = flag ? "⏳" : "🧠";
  }

  clearInterval(scanTimerInt);
  if (flag) {
    scanStartedAt = performance.now();
    document.getElementById("scanTimerText").textContent = "0.0 сек · скрин + драфт + сборка + скиллы";
    scanTimerInt = setInterval(() => {
      const sec = ((performance.now() - scanStartedAt) / 1000).toFixed(1);
      document.getElementById("scanTimerText").textContent = `${sec} сек · скрин + драфт + сборка + скиллы`;
    }, 200);
  }
}

function applyEnvelope(env) {
  if (!env) return;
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
    if (env.live.status === "in_game" || env.live.status === "in_exchange") {
      state.forceShowLastMatch = false;
    }
  }
  if (typeof env.scanning === "boolean") {
    setScanning(env.scanning);
  }

  renderHeader();
  renderLiveTab();
  renderBuildTab();

  if (state.run?.hero_id && state.run.hero_id !== prevHero) {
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
async function bootstrap() {
  try {
    const data = await api("/api/bootstrap");
    state.meta = data.meta;
    state.heroes = data.heroes || [];
    state.settings = data.settings;
    state.hotkey = data.hotkey;
    state.addresses = data.addresses || [];
    applyEnvelope(data);
    renderDifficulty();
    renderHeroGrid();
    renderAlliesGrid();
    renderSettings();
    renderQrBoxes();
    if (state.run?.hero_id) {
      await loadHeroDetail(state.run.hero_id);
    }
    loadMetaTreeMobile();
  } catch (err) {
    showToast(`Ошибка загрузки: ${err.message}`, true);
  }
}

async function loadHeroDetail(heroId) {
  if (!heroId) {
    state.heroDetail = null;
    document.getElementById("strategiesCard")?.classList.add("hidden");
    document.getElementById("poolCard")?.classList.add("hidden");
    return;
  }
  try {
    state.heroDetail = await api(`/api/hero/${encodeURIComponent(heroId)}`);
    document.getElementById("strategiesCard")?.classList.remove("hidden");
    document.getElementById("poolCard")?.classList.remove("hidden");
    renderHeroSelectionState();
    renderStrategies();
    renderPoolItems();
  } catch (err) {
    showToast(`Герой не загружен: ${err.message}`, true);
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

  if (live.paused || live.enabled === false) {
    pill.innerHTML = `<span class="live-dot paused"></span><span class="live-status-text">⏸ Пауза · нажми для Live</span>`;
  } else if (live.status === "in_game" && hero) {
    const lvlStr = lvl ? ` · ${lvl} ур.` : "";
    pill.innerHTML = `
      <span class="live-dot in_game"></span>
      <img src="${esc(hero.cdn_image)}" alt="" onerror="this.style.display='none'" />
      <span class="live-status-text">${esc(hero.name_ru)}${lvlStr}</span>`;
  } else if (live.status === "in_exchange") {
    const cnt = state.metaTree?.unlocked_count ?? 0;
    pill.innerHTML = `<span class="live-dot in_exchange"></span><span class="live-status-text">⚙️ Обмен · ${cnt}/64</span>`;
  } else if (live.status === "in_menu") {
    pill.innerHTML = `<span class="live-dot in_menu"></span><span class="live-status-text">Dota 2 · выбор героя</span>`;
  } else {
    pill.innerHTML = `<span class="live-dot waiting"></span><span class="live-status-text">Ждём Dota 2...</span>`;
  }

  const showStats = live.status === "in_game" || state.forceShowLastMatch;
  if (showStats && state.run?.lives !== null && state.run?.lives !== undefined) {
    livesEl.textContent = `♥ ${state.run.lives}`;
    livesEl.classList.remove("hidden");
  } else {
    livesEl.classList.add("hidden");
  }

  if (showStats && state.run?.gold !== null && state.run?.gold !== undefined) {
    goldEl.textContent = `${state.run.gold}g`;
    goldEl.classList.remove("hidden");
  } else {
    goldEl.classList.add("hidden");
  }
}

async function toggleLivePause() {
  try {
    const env = await api("/api/live/toggle", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" });
    applyEnvelope(env);
    showToast(env.live?.paused ? "Live-мониторинг на паузе ⏸" : "Live-мониторинг запущен ⚡");
  } catch (err) {
    showToast(err.message, true);
  }
}

/* ---------- 1-Tap Iconic 🧠 AI Request ---------- */
async function askAiContext() {
  if (state.scanning) return;
  try {
    setScanning(true, "Отправляю скрин и весь контекст ИИ...");
    const data = await api("/api/scan/ask-ai", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ user_note: "" }),
    });
    state.forceShowLastMatch = true;
    applyEnvelope(data);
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

  const status = state.live?.status || "waiting_dota";
  const scan = state.run?.last_scan;

  // 1. Dota 2 is closed -> calm waiting state + quick next Cog upgrade card!
  if (status === "waiting_dota" && !state.forceShowLastMatch) {
    const prevLink = scan
      ? `<button type="button" class="btn btn-ghost btn-sm" style="margin-top:14px" onclick="showLastMatchPreview()">Показать последний матч</button>`
      : "";
    root.innerHTML = `
      <div class="waiting-card">
        <div class="waiting-orb">🎮</div>
        <h2>Ждём открытия Dota 2...</h2>
        <p>Запусти игру и начни «Балаган безумия» — экран начнёт анализироваться автоматически.</p>
        ${prevLink}
      </div>
      ${renderQuickMetaHintHtml()}`;
    return;
  }

  // 2a. Dota 2 open on Strange Exchange (8x8 Cogs) -> live auto-synced recommendations!
  if (status === "in_exchange" && !state.forceShowLastMatch) {
    root.innerHTML = renderLiveExchangeHtml();
    return;
  }

  // 2b. Dota 2 open, in menu / hero pick screen -> Draft & Pick Advisor + Strange Exchange Hint!
  if (status === "in_menu" && !state.forceShowLastMatch) {
    root.innerHTML = renderMenuDraftHtml() + renderQuickMetaHintHtml();
    return;
  }

  // 3. Active Match (in_game or previewing last match)
  const parts = [];
  parts.push(renderDraftBarHtml());
  parts.push(renderSkillCardHtml());
  parts.push(renderActiveChoiceHtml(scan));
  parts.push(renderTargetBuildGridHtml());
  root.innerHTML = parts.filter(Boolean).join("");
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
    return `<div class="card"><p class="helper-text">Синхронизирую дерево Странного обмена с экрана Dota 2...</p></div>`;
  }
  const unlocked = new Set(mt.unlocked_nodes || []);
  const recs = mt.next_recommendations || [];
  const hasUnspent = !!state.live?.has_unspent_points;

  const statusPill = hasUnspent
    ? `<span class="badge badge-emerald">✨ Есть свободные очки!</span>`
    : `<span class="badge badge-gold">След. очко: ${esc(mt.next_point_cogs || 20)} ⚙️</span>`;

  const respecHtml = mt.respec_tip
    ? `<div class="meta-respec-box">${esc(mt.respec_tip)}</div>`
    : "";

  const recsHtml = recs.length
    ? `<div class="meta-rec-list">${recs
        .map(
          (r, i) => `
          <div class="meta-rec-card">
            <div class="meta-rec-top">
              <span class="badge ${i === 0 ? "badge-emerald" : "badge-sky"}">#${i + 1} · ${esc(r.branch_ru)} T${esc(r.tier)}</span>
              <span class="badge badge-gold">${esc(r.cost)} очк. · ${esc(r.priority_tier)}</span>
            </div>
            <div class="meta-rec-title">${esc(r.name_ru)}</div>
            <div class="meta-rec-desc" style="color:#fff">${esc(r.reason_ru || r.description_ru)}</div>
          </div>`
        )
        .join("")}</div>`
    : `<p class="helper-text">🏆 Все 64 узла Странного обмена полностью прокачаны!</p>`;

  const branchSummary = (mt.branches || [])
    .map((br) => {
      const done = br.node_ids.filter((id) => unlocked.has(id)).length;
      return `
        <div class="exchange-branch-mini">
          <span class="exchange-branch-dot" style="background:${esc(br.color)}"></span>
          <span class="exchange-branch-name">${esc(br.name_ru)}</span>
          <span class="exchange-branch-cnt ${done > 0 ? "active" : ""}">${done}/8</span>
        </div>`;
    })
    .join("");

  return `
    <div class="card" style="border-color:rgba(192,132,252,0.55)">
      <div class="row-between" style="margin-bottom:6px">
        <h2 class="card-title">⚙️ Странный обмен · Live</h2>
        ${statusPill}
      </div>
      <div class="helper-tiny" style="margin-bottom:8px;color:#d8b4fe">⚡ Считано с экрана Dota 2: <strong>${mt.unlocked_count || 0}/64</strong> узлов · <strong>${mt.points_spent || 0}</strong>/${mt.points_total || 146} очк.</div>
      ${respecHtml}
      <div class="meta-phase-box">${esc(mt.phase_summary || "")}</div>
      ${recsHtml}
      <div class="exchange-branch-grid">${branchSummary}</div>
      <button type="button" class="btn btn-ghost btn-sm" style="width:100%;margin-top:10px" onclick="switchTab('cogs')">Открыть всё дерево 8×8 и гайд по героям →</button>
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
          <div class="pick-rec-card" onclick="selectHero('${esc(r.id)}')">
            <img src="${esc(r.cdn_image)}" alt="${esc(r.name_ru)}" onerror="this.style.opacity='0.2'" />
            <div class="pick-rec-name">${esc(r.name_ru)}</div>
            <div class="pick-rec-why">${esc(r.reason)}</div>
          </div>`
        )
        .join("")}</div>`
    : "";

  const allyPicker = state.heroes
    .map(
      (h) => `
      <span class="ally-chip ${selectedAllies.has(h.id) ? "selected" : ""}" onclick="toggleAlly('${esc(h.id)}')">
        <img src="${esc(h.cdn_image)}" alt="" onerror="this.style.display='none'" />
        ${esc(h.name_ru)}
      </span>`
    )
    .join("");

  return `
    <div class="card">
      <div class="row-between">
        <h2 class="card-title">Кого пикнуть в команду?</h2>
        <span class="badge badge-sky">Dota 2 открыта</span>
      </div>
      <p class="helper-text">Отметь, кого уже взяли союзники — подберу героя под баланс пачки (или нажми <strong>🧠</strong> на экране пика).</p>
      ${recHtml}
      <details class="sub-details" open>
        <summary>Кто уже пикнут союзниками (${selectedAllies.size}/3)</summary>
        <div class="ally-chips">${allyPicker}</div>
      </details>
    </div>
    <p class="helper-tiny" style="text-align:center;margin-top:8px">Как начнётся первый зал — герой, союзники, скиллы и лавка подхватятся сами.</p>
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
          (a) => `<img class="draft-ally-pic" src="${esc(a.cdn_image)}" title="${esc(a.name_ru)} (${esc(a.role)})" alt="${esc(a.name_ru)}" onerror="this.style.display='none'" />`
        )
        .join("")
    : `<span class="helper-tiny">Союзники определяются...</span>`;

  return `
    <div class="draft-bar">
      <div class="draft-bar-top">
        <div class="draft-allies-row">${allyPics}</div>
        <span class="draft-focus-pill ${esc(focus)}">${esc(da.focus_badge || "⚖️ Баланс")}</span>
      </div>
      <p class="draft-reason">${esc(da.focus_reason || "")}</p>
    </div>
  `;
}

function renderSkillCardHtml() {
  const sa = state.skillAdvice;
  if (!sa) return "";

  if (sa.all_maxed) {
    return `
      <div class="skill-card maxed">
        <span>✓ Скиллы 4/4/4/3 на максимуме</span>
        <span class="badge badge-gold">Бери таланты / статы</span>
      </div>`;
  }

  const ab = sa.next_ability;
  if (!ab) return "";
  const pips = (sa.abilities || [])
    .map((a) => `<span class="skill-pip-chip ${a.key === sa.next_key ? "next" : ""}">${esc(a.key)}:${a.rank}/${a.max}</span>`)
    .join("");

  return `
    <div class="skill-card ${sa.skill_point_ready ? "ready" : ""}">
      <div class="skill-icon-wrap">
        ${ab.cdn_image ? `<img src="${esc(ab.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
        <span class="skill-key-badge">${esc(sa.next_key)}</span>
      </div>
      <div class="skill-main">
        <div class="skill-title-row">
          <span class="skill-title">${sa.skill_point_ready ? "⬆️ Прокачай: " : "Дальше: "}${esc(ab.name_ru)}</span>
          <span class="badge ${sa.skill_point_ready ? "badge-gold" : "badge-muted"}">ур. ${sa.next_rank}</span>
        </div>
        <p class="skill-reason">${esc(sa.reason || "")}</p>
        <div class="skill-pips-row">${pips}</div>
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
        ${step.cdn_image ? `<img src="${esc(step.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
        <span>${step.is_antique ? "✦ " : ""}${esc(step.name_ru)}</span>
      </span>`;
  });
  return `<div class="upgrade-chain">${parts.join(`<span class="uc-arrow">→</span>`)}</div>`;
}

function renderOfferCardHtml(o) {
  const vInfo = VERDICT_LABELS[o.verdict] || VERDICT_LABELS.CONSIDER;
  const isItem = o.matched_id && ["antique", "item", "component"].includes(o.kind);
  const isSouv = (o.matched_id && o.kind === "souvenir") || o.kind === "augment" || (o.cdn_image && o.cdn_image.includes("/icons/events/"));
  const badges = [`<span class="badge ${vInfo.cls}">${vInfo.text}</span>`];
  if (o.is_wishlist_direct) badges.push(`<span class="badge badge-gold">★ WISHLIST</span>`);

  const chainHtml = renderUpgradeChainHtml(o.upgrade_chain);
  const benefitLine = o.reason || o.benefit_short || "";
  const tapAttr = isItem ? `onclick="openItemSheet('${esc(o.matched_id)}')"` : "";

  return `
    <div class="offer-card v-${esc(o.verdict)}" ${tapAttr}>
      <div class="offer-top">
        <div class="offer-rank">#${esc(o.priority_rank)}</div>
        ${o.cdn_image ? `<img class="${isSouv ? "souv-thumb" : "item-thumb"}" src="${esc(o.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
        <div class="offer-main">
          <div class="offer-name-row">
            <span class="offer-name">${esc(o.name)}</span>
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

function renderActiveChoiceHtml(scan) {
  if (!scan) return "";
  const isModal = ["shop", "souvenir_choice", "augment_choice", "event_choice"].includes(scan.screen_type);
  const isAi = scan.engine === "ai";

  // During regular combat (no open modal & not a pinned AI reply), keep UI super calm & minimal
  if (!isModal && !isAi) {
    return `
      <div class="verdict-card">
        <div class="verdict-strip am-SKIP_AND_SAVE">
          <span>⚔️ Идёт бой</span>
          <span>Live · ${state.inventoryDetailed.length}/6 слотов</span>
        </div>
        <div class="verdict-body">
          <p class="verdict-summary">Открой лавку, Помятыша или выбор примочки — совет появится мгновенно. Если нужен совет ИИ прямо сейчас, нажми <strong>🧠</strong>.</p>
        </div>
      </div>
    `;
  }

  const actionMode = scan.action_mode || "BUY_ITEMS";
  const actionLabel = ACTION_MODE_LABELS[actionMode] || SCREEN_LABELS[scan.screen_type] || "СОВЕТ";
  const engineTag = isAi
    ? `🧠 ${scan.model || "GPT-6.2"}`
    : scan.elapsed_ms
    ? `⚡ ${Math.round(scan.elapsed_ms)}мс`
    : "⚡ Live";

  const allOffers = scan.offers || [];
  const mainOffers = allOffers.filter((o) => o.verdict !== "SKIP");
  const skipOffers = allOffers.filter((o) => o.verdict === "SKIP");

  const pinList = scan.screen_type === "shop" ? (scan.pin_advice || []) : [];
  const pinHtml = pinList.length
    ? `<div class="pin-advice-list">${pinList
        .map((p) => {
          const isUnpin = p.action === "UNPIN";
          const isKeep = p.action === "KEEP_PIN";
          const cls = isUnpin ? "unpin" : isKeep ? "keep" : "pin";
          const tag = isUnpin ? "🔓 ОТКРЕПИТЬ" : isKeep ? "📌 ДЕРЖИ" : "📌 ЗАКРЕПИТЬ";
          const tap = p.item_id ? `onclick="openItemSheet('${esc(p.item_id)}')"` : "";
          return `
            <div class="pin-advice-card ${cls}" ${tap}>
              ${p.cdn_image ? `<img src="${esc(p.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
              <div class="pin-advice-body">
                <div class="pin-advice-top">
                  <span class="pin-advice-tag">${tag}</span>
                  <span class="pin-advice-name">${p.is_antique ? "✦ " : ""}${esc(p.name)}</span>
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
           <div><strong>${scan.should_reroll ? "Реролл:" : "Без реролла:"}</strong> ${esc(scan.reroll_reason)}</div>
         </div>`
      : "";

  const mainHtml = mainOffers.length
    ? `<div class="offer-list">${mainOffers.map(renderOfferCardHtml).join("")}</div>`
    : "";

  const skipHtml = skipOffers.length
    ? `<details class="skipped-details">
         <summary>Пропустить (${skipOffers.length}) ▾</summary>
         <div class="offer-list" style="margin-bottom:0">${skipOffers.map(renderOfferCardHtml).join("")}</div>
       </details>`
    : "";

  const npcHint =
    scan.screen_type === "event_choice" && !isAi && !allOffers.length
      ? `<p class="offer-benefit" style="color:var(--gold);font-weight:700;margin-top:8px">👉 Нажми 🧠 справа внизу, если хочешь разобрать редкий текст.</p>`
      : "";

  return `
    <div class="verdict-card ${isAi ? "ai-active" : ""}">
      <div class="verdict-strip am-${esc(actionMode)}">
        <span>${actionLabel}</span>
        <span>${esc(engineTag)}</span>
      </div>
      <div class="verdict-body">
        <div class="verdict-headline">${esc(scan.headline || "Выбери лучший вариант")}</div>
        ${scan.summary ? `<p class="verdict-summary">${esc(scan.summary)}</p>` : ""}
        ${pinHtml}
        ${rerollHtml}
        ${npcHint}
      </div>
    </div>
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
      const clickAttr = s.id ? `onclick="openItemSheet('${esc(s.id)}')"` : "";
      const corner = s.owned
        ? `<span class="tb-tag-corner done">✓</span>`
        : s.is_antique
        ? `<span class="tb-tag-corner">✦</span>`
        : "";
      const meta = s.owned
        ? "Собрано"
        : s.progress_pct > 0
        ? `${s.progress_pct}% · ${esc(s.remaining_cost)}g`
        : s.total_cost
        ? `${esc(s.total_cost)}g`
        : "";
      return `
        <div class="${cls}" ${clickAttr}>
          <div class="tb-icon-wrap">
            ${s.cdn_image ? `<img src="${esc(s.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
            ${corner}
          </div>
          <div class="tb-slot-name">${esc(s.name_ru || s.name)}</div>
          <div class="tb-slot-bar"><div class="tb-slot-fill" style="width:${s.owned ? 100 : s.progress_pct || 0}%"></div></div>
          <div class="tb-slot-meta">${meta}</div>
        </div>`;
    })
    .join("");

  const souvsHtml = souvs.length
    ? `<div class="tb-souvenirs"><span>🎯</span>${souvs.map((n) => `<span class="badge badge-purple">${esc(n)}</span>`).join("")}</div>`
    : "";

  return `
    <div class="plan-card">
      <div class="plan-header">
        <span class="plan-title">🧭 Итоговая сборка (нажми на слот для рецепта)</span>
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
  state.currentSheetItemId = itemId;

  if (!silent) {
    backdrop.classList.remove("hidden");
    body.innerHTML = `<div style="display:flex;align-items:center;gap:10px;padding:16px 0"><div class="spinner"></div><span>Загружаю дерево крафта...</span></div>`;
  }

  try {
    const item = await api(`/api/item/${encodeURIComponent(itemId)}`);
    const wished = (state.run?.wishlist_items || []).includes(item.id);
    const banned = (state.run?.banned_items || []).includes(item.id);

    const statusBadge = item.owned
      ? `<span class="badge badge-emerald">✓ В инвентаре</span>`
      : item.progress_pct > 0
      ? `<span class="badge badge-gold">${item.progress_pct}% · осталось ${esc(item.remaining_cost)}g</span>`
      : `<span class="badge badge-gold">${esc(item.total_cost)}g</span>`;

    const treeHtml = item.tree && item.tree.children && item.tree.children.length
      ? `<div class="sheet-section-title">Из чего собирается</div>
         <div class="rtree">${renderRecipeNode(item.tree, true)}</div>`
      : `<div class="sheet-section-title">Базовый компонент</div>
         <p class="helper-text">Покупается в лавке напрямую за <strong>${esc(item.total_cost)}g</strong>.</p>`;

    const buildsIntoHtml = item.builds_into && item.builds_into.length
      ? `<div class="sheet-section-title">Улучшается в</div>
         <div class="builds-into-row">${item.builds_into
           .map(
             (p) => `
             <div class="bi-chip" onclick="openItemSheet('${esc(p.id)}')">
               ${p.cdn_image ? `<img src="${esc(p.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
               <span>${p.is_antique ? "✦ " : ""}${esc(p.name_ru)}</span>
             </div>`
           )
           .join("")}</div>`
      : "";

    const statsHtml = item.stats && item.stats.length
      ? `<div class="sheet-stats">${item.stats.map((st) => `<span class="badge badge-muted">${esc(st)}</span>`).join("")}</div>`
      : "";

    body.innerHTML = `
      <div class="sheet-head">
        ${item.cdn_image ? `<img class="sheet-icon" src="${esc(item.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
        <div style="flex:1;min-width:0">
          <div class="row-between" style="margin-bottom:4px">
            <h3 class="sheet-title">${item.is_antique ? "✦ " : ""}${esc(item.name_ru)}</h3>
            <button type="button" class="icon-btn" onclick="closeItemSheet()">✕</button>
          </div>
          <div class="sheet-sub">
            ${item.is_antique ? `<span class="badge badge-purple">Реликвия</span>` : ""}
            ${statusBadge}
          </div>
        </div>
      </div>
      ${treeHtml}
      ${buildsIntoHtml}
      ${statsHtml || item.description_ru ? `<div class="sheet-section-title">Свойства</div>` : ""}
      ${statsHtml}
      ${item.description_ru ? `<p class="sheet-desc">${esc(item.description_ru)}</p>` : ""}
      <div class="sheet-actions">
        <button type="button" class="btn ${wished ? "btn-gold" : "btn-ghost"}" onclick="toggleWishlistItem('${esc(item.id)}')">
          ${wished ? "★ Убрать из плана" : "☆ Хочу собрать"}
        </button>
        <button type="button" class="btn btn-danger-ghost" onclick="toggleBanItem('${esc(item.id)}')">
          ${banned ? "↩ Вернуть" : "✕ Не предлагать"}
        </button>
      </div>
    `;
  } catch (err) {
    body.innerHTML = `<p class="helper-text">Ошибка: ${esc(err.message)}</p>`;
  }
}

function renderRecipeNode(node, isRoot = false) {
  const children = node.children || [];
  const recipeRow =
    !node.owned && node.recipe_cost > 0
      ? `<div class="rtree-row recipe-scroll">
           <span style="font-size:17px;width:36px;text-align:center">📜</span>
           <span class="rtree-row-name">Рецепт (${esc(node.name_ru)})</span>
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
      <div class="rtree-row ${node.owned ? "owned" : ""}" onclick="openItemSheet('${esc(node.id)}')">
        ${node.cdn_image ? `<img src="${esc(node.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
        <span class="rtree-row-name">${node.is_antique ? "✦ " : ""}${esc(node.name_ru)}</span>
        ${node.owned ? `<span class="rtree-row-ok">✓ Есть</span>` : `<span class="rtree-row-cost">${esc(node.total_cost || node.cost)}g</span>`}
      </div>
      ${childrenBlock}
    </div>
  `;
}

function closeItemSheet() {
  state.currentSheetItemId = null;
  document.getElementById("itemSheet").classList.add("hidden");
}

async function toggleWishlistItem(itemId) {
  const cur = [...(state.run?.wishlist_items || [])];
  const idx = cur.indexOf(itemId);
  if (idx >= 0) cur.splice(idx, 1);
  else cur.push(itemId);
  await patchState({ wishlist_items: cur });
  showToast(idx >= 0 ? "Убрано из плана" : "Добавлено в целевой план ★");
}

async function toggleWishlistSouvenir(souvId) {
  const cur = [...(state.run?.wishlist_souvenirs || [])];
  const idx = cur.indexOf(souvId);
  if (idx >= 0) cur.splice(idx, 1);
  else cur.push(souvId);
  await patchState({ wishlist_souvenirs: cur });
}

async function toggleBanItem(itemId) {
  const cur = [...(state.run?.banned_items || [])];
  const idx = cur.indexOf(itemId);
  if (idx >= 0) {
    cur.splice(idx, 1);
    await patchState({ banned_items: cur });
    showToast("Предмет снова разрешён");
  } else {
    cur.push(itemId);
    const nextWish = (state.run?.wishlist_items || []).filter((x) => x !== itemId);
    await patchState({ banned_items: cur, wishlist_items: nextWish });
    showToast("Скрыто на этот забег");
  }
}

/* ---------- TAB 2: BUILD / HERO / POOL ---------- */
function renderDifficulty() {
  const cur = state.run?.difficulty || 1;
  const el = document.getElementById("difficultySelector");
  if (!el) return;
  const names = { 1: "Клоун", 2: "Остряк", 3: "Шут", 4: "Арлекин", 5: "Король кукол", 6: "Безумие (∞)" };
  el.innerHTML = [1, 2, 3, 4, 5, 6]
    .map((d) => `<button type="button" class="diff-btn ${d === cur ? "active" : ""}" title="${names[d]}" onclick="setDifficulty(${d})">${d === 6 ? "∞" : d}</button>`)
    .join("");
}
async function setDifficulty(d) {
  await patchState({ difficulty: d });
  renderDifficulty();
}

function renderHeroGrid() {
  const q = (document.getElementById("heroSearch")?.value || "").trim().toLowerCase();
  const cur = state.run?.hero_id || "";
  const filtered = state.heroes.filter(
    (h) => !q || h.name_ru.toLowerCase().includes(q) || h.name_en.toLowerCase().includes(q) || h.id.includes(q)
  );
  const el = document.getElementById("heroGrid");
  if (!el) return;
  el.innerHTML = filtered
    .map(
      (h) => `
      <div class="hero-tile ${h.id === cur ? "selected" : ""}" onclick="selectHero('${esc(h.id)}')">
        <img src="${esc(h.cdn_image)}" alt="${esc(h.name_ru)}" loading="lazy" onerror="this.style.opacity='0.2'" />
        <div class="hero-tile-name">${esc(h.name_ru)}</div>
      </div>`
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
      <span class="ally-chip ${allies.has(h.id) ? "selected" : ""}" onclick="toggleAlly('${esc(h.id)}')">
        <img src="${esc(h.cdn_image)}" alt="" onerror="this.style.display='none'" />
        ${esc(h.name_ru)}
      </span>`
    )
    .join("");
}

async function selectHero(heroId) {
  await patchState({ hero_id: heroId });
  await loadHeroDetail(heroId);
  showToast("Герой выбран");
}

async function toggleAlly(heroId) {
  const allies = [...(state.run?.allies || [])];
  const idx = allies.indexOf(heroId);
  if (idx >= 0) allies.splice(idx, 1);
  else {
    if (allies.length >= 3) allies.shift();
    allies.push(heroId);
  }
  await patchState({ allies });
}

function renderHeroSelectionState() {
  renderHeroGrid();
  renderAlliesGrid();
  renderDifficulty();
  const el = document.getElementById("activeStratBadge");
  if (el) el.textContent = state.run?.strategy_name || "Авто";
}

function renderStrategies() {
  if (!state.heroDetail) return;
  const activeId = state.run?.strategy_id || "";
  const list = state.heroDetail.strategies || [];
  document.getElementById("strategiesList").innerHTML = list
    .map(
      (s) => `
      <div class="strat-card ${s.id === activeId ? "active" : ""}" onclick="chooseStrategy('${esc(s.id)}')">
        <div class="row-between" style="margin-bottom:2px">
          <div class="strat-name">${esc(s.name_ru)}</div>
          ${s.id === activeId ? `<span class="badge badge-emerald">Активна</span>` : ""}
        </div>
        <div class="strat-summary">${esc(s.summary_ru)}</div>
      </div>`
    )
    .join("");
}

async function chooseStrategy(stratId) {
  const s = (state.heroDetail?.strategies || []).find((x) => x.id === stratId);
  if (!s) return;
  const env = await api("/api/state/apply-strategy", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({
      hero_id: state.run.hero_id,
      strategy_id: s.id,
      strategy_name: s.name_ru,
      strategy_summary: s.summary_ru,
      strategy_priorities: s.priorities || [],
      wishlist_items: s.recommended_wishlist || [],
      wishlist_souvenirs: s.recommended_souvenirs || [],
    }),
  });
  applyEnvelope(env);
  renderStrategies();
  showToast(`Стратегия: ${s.name_ru}`);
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
            <img class="souv-thumb" src="${esc(s.cdn_image)}" alt="" loading="lazy" onerror="this.style.display='none'" />
            <div class="pool-item-body">
              <div class="pool-item-name">${esc(s.name_ru)}</div>
              <div class="pool-item-meta">${esc(s.description_ru || s.description_en || "")}</div>
            </div>
            <button type="button" class="wish-star ${w ? "active" : ""}" onclick="toggleWishlistSouvenir('${esc(s.id)}')">${w ? "★" : "☆"}</button>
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
          <img class="item-thumb" style="width:42px;height:32px" src="${esc(it.cdn_image)}" alt="" loading="lazy" onerror="this.style.display='none'" onclick="openItemSheet('${esc(it.id)}')" />
          <div class="pool-item-body" onclick="openItemSheet('${esc(it.id)}')">
            <div class="pool-item-name">${it.is_antique ? "✦ " : ""}${esc(it.name_ru)}</div>
            <div class="pool-item-meta">${esc(it.total_cost)}g · ${esc((it.stats || []).slice(0, 2).join(", "))}</div>
          </div>
          <button type="button" class="wish-star ${w ? "active" : ""}" onclick="toggleWishlistItem('${esc(it.id)}')">${w ? "★" : "☆"}</button>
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
            <span class="inv-chip" onclick="openItemSheet('${esc(it.id)}')">
              ${it.cdn_image ? `<img src="${esc(it.cdn_image)}" alt="" onerror="this.style.display='none'" />` : ""}
              ${esc(it.name_ru)}
            </span>`
          )
          .join("")
      : `<span class="helper-tiny">Инвентарь пока пуст</span>`;
  }

  const souvEl = document.getElementById("ownedSouvenirsList");
  if (souvEl) {
    souvEl.innerHTML = state.ownedSouvenirsDetailed.length
      ? state.ownedSouvenirsDetailed
          .map(
            (s) => `
            <span class="inv-chip" style="border-color:var(--purple)">
              ${s.cdn_image ? `<img src="${esc(s.cdn_image)}" style="border-radius:50%;width:20px;height:20px" alt="" onerror="this.style.display='none'" />` : ""}
              ${esc(s.name_ru)}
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
        (iid) => `<span class="inv-chip" style="border-color:var(--crimson)" onclick="toggleBanItem('${esc(iid)}')">↩ ${esc(iid.replace(/^item_(dc_)?/, ""))}</span>`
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
  return `
    <div class="card" style="margin-top:10px;border-color:rgba(251,191,36,0.4)">
      <div class="row-between" style="margin-bottom:6px">
        <h2 class="card-title">⚙️ Между играми: что качать дальше</h2>
        <span class="badge badge-gold">${mt.unlocked_count || 0}/64</span>
      </div>
      <div class="meta-rec-card">
        <div class="meta-rec-top">
          <span class="badge badge-emerald">№1 · ${esc(top.branch_ru)} T${esc(top.tier)}</span>
          <span class="badge badge-gold">${esc(top.cost)} очк. · ${esc(mt.next_point_cogs || 20)} ⚙️/очк.</span>
        </div>
        <div class="meta-rec-title">${esc(top.name_ru)}</div>
        <div class="meta-rec-desc">${esc(top.reason_ru || top.description_ru)}</div>
        <div class="meta-rec-foot">
          <button type="button" class="btn btn-ghost btn-sm" onclick="switchTab('cogs')">Всё дерево (64)</button>
          <button type="button" class="btn btn-gold btn-sm" onclick="toggleMetaNodeMobile('${esc(top.node_id)}')">✓ Взял</button>
        </div>
      </div>
    </div>`;
}

function renderCogsTab() {
  const root = document.getElementById("cogsMobileRoot");
  if (!root) return;
  const mt = state.metaTree;
  if (!mt) {
    root.innerHTML = `<div class="card"><p class="helper-text">Загружаем дерево Странного обмена...</p></div>`;
    return;
  }
  const unlocked = new Set(mt.unlocked_nodes || []);
  const recIds = new Set((mt.next_recommendations || []).map((r) => r.node_id));
  const recs = mt.next_recommendations || [];

  const recsHtml = recs.length
    ? `<div class="meta-rec-list">${recs
        .map(
          (r, i) => `
          <div class="meta-rec-card">
            <div class="meta-rec-top">
              <span class="badge badge-emerald">#${i + 1} · ${esc(r.branch_ru)} (T${esc(r.tier)})</span>
              <span class="badge ${r.priority_tier === "S+" ? "badge-gold" : "badge-sky"}">${esc(r.priority_tier)}</span>
            </div>
            <div class="meta-rec-title">${esc(r.name_ru)}</div>
            <div class="meta-rec-desc">${esc(r.description_ru)}</div>
            <div class="meta-rec-desc" style="color:#fff">${esc(r.reason_ru)}</div>
            <div class="meta-rec-foot">
              <span class="helper-tiny">Цена: <strong>${esc(r.cost)} очк.</strong></span>
              <button type="button" class="btn btn-gold btn-sm" onclick="toggleMetaNodeMobile('${esc(r.node_id)}')">✓ Отметить</button>
            </div>
          </div>`
        )
        .join("")}</div>`
    : `<p class="helper-text">🏆 Все 64 узла Странного обмена полностью прокачаны!</p>`;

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
          ]
            .filter(Boolean)
            .join(" ");
          return `
            <button type="button" class="${cls}" onclick="toggleMetaNodeMobile('${esc(nid)}')">
              <div class="meta-node-name">${unlocked.has(nid) ? "✓ " : ""}${esc(n.name_ru)}</div>
              <div class="meta-node-sub"><span>T${esc(n.tier)} · ${esc(n.priority_tier)}</span><span>${esc(n.cost)} очк.</span></div>
            </button>`;
        })
        .join("");
      return `
        <details class="meta-branch-block" ${done > 0 && done < 8 ? "open" : ""}>
          <summary>
            <span style="border-left:3px solid ${esc(br.color)};padding-left:7px">${esc(br.name_ru)}</span>
            <span class="helper-tiny">${done}/8 · ${esc(br.rank_tag || "")}</span>
          </summary>
          <div class="meta-node-grid">${btns}</div>
        </details>`;
    })
    .join("");

  const heroesHtml = (mt.hero_unlock_guide || [])
    .map(
      (h) => `
      <div class="meta-hero-row">
        <img src="${esc(h.cdn_image)}" alt="" onerror="this.style.display='none'" />
        <div style="flex:1;min-width:0">
          <div class="meta-node-name">${esc(h.name_ru)} <span class="helper-tiny">(${esc(h.cost)} ⚙️)</span></div>
          <div class="meta-rec-desc" style="margin:2px 0 0">${esc(h.reason_ru)}</div>
        </div>
        <span class="badge ${h.tier === "S+" || h.tier === "S" ? "badge-gold" : h.tier === "TRAP" ? "badge-muted" : "badge-sky"}">${esc(h.tier)}</span>
      </div>`
    )
    .join("");

  const tipsHtml = (mt.farming_tips || []).map((t) => `<li>${esc(t)}</li>`).join("");

  const respecHtml = mt.respec_tip ? `<div class="meta-respec-box">${esc(mt.respec_tip)}</div>` : "";

  root.innerHTML = `
    <div class="card">
      <div class="row-between" style="margin-bottom:8px">
        <h2 class="card-title">⚙️ Странный обмен (Шестерёнки)</h2>
        <span class="badge badge-gold">${mt.points_spent || 0}/${mt.points_total || 146} очк.</span>
      </div>
      ${respecHtml}
      <div class="meta-phase-box">${esc(mt.phase_summary || "")}</div>
      ${recsHtml}
    </div>

    <div class="card">
      <div class="row-between" style="margin-bottom:8px">
        <h2 class="card-title">Дерево 8×8 (отметь взятые)</h2>
        <button type="button" class="btn btn-danger-ghost btn-sm" onclick="resetMetaNodesMobile()">Сбросить</button>
      </div>
      ${branchesHtml}
    </div>

    <div class="card">
      <h2 class="card-title" style="margin-bottom:8px">🦸 Кого открывать за 100 ⚙️</h2>
      ${heroesHtml}
    </div>

    <div class="card">
      <h2 class="card-title">💡 Фарм шестерёнок и лайфхаки</h2>
      <ul class="meta-tips">${tipsHtml}</ul>
    </div>`;
}

async function toggleMetaNodeMobile(nodeId) {
  const mt = state.metaTree;
  if (!mt) return;
  const unlocked = new Set(mt.unlocked_nodes || []);
  const node = (mt.nodes || {})[nodeId];
  if (!node) return;
  const br = (mt.branches || []).find((b) => b.id === node.branch);
  if (!br) return;
  const idx = br.node_ids.indexOf(nodeId);
  if (unlocked.has(nodeId)) {
    for (let i = idx; i < br.node_ids.length; i++) unlocked.delete(br.node_ids[i]);
  } else {
    for (let i = 0; i <= idx; i++) unlocked.add(br.node_ids[i]);
  }
  try {
    state.metaTree = await api("/api/meta/progress", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ unlocked_nodes: Array.from(unlocked) }),
    });
    renderCogsTab();
    if (state.live?.status !== "in_game") renderLiveTab();
  } catch (err) {
    showToast(err.message, true);
  }
}

async function resetMetaNodesMobile() {
  if (!confirm("Сбросить отметки прокачки шестерёнок?")) return;
  try {
    state.metaTree = await api("/api/meta/progress", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ unlocked_nodes: [] }),
    });
    renderCogsTab();
    showToast("Отметки сброшены");
  } catch (err) {
    showToast(err.message, true);
  }
}

/* ---------- Settings & QR ---------- */
function renderSettings() {
  const s = state.settings;
  if (!s) return;
  document.getElementById("setLiveWatch").checked = s.live_watch !== false;
  const freqEl = document.getElementById("setScanInterval");
  if (freqEl) freqEl.value = String(Number(s.live_interval_sec || 1.0));
  document.getElementById("keyStatusLabel").textContent = s.openai_api_key_set
    ? `задан (${s.openai_api_key_masked})`
    : "не задан!";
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
  document.getElementById("setProxy").value = s.openai_proxy || "";

  const hk = state.hotkey;
  const hkEl = document.getElementById("hotkeyStatusHint");
  if (hk && hkEl) {
    hkEl.textContent = hk.active ? `Активен: ${hk.hotkey}` : hk.error || "";
    hkEl.style.color = hk.active ? "var(--emerald)" : "var(--crimson)";
  }
  if (state.meta?.counts) {
    const c = state.meta.counts;
    document.getElementById("dbMetaInfo").textContent =
      `${c.heroes} героев · ${c.antiques} реликвий · ${c.items} предметов · ${c.souvenirs} сувениров`;
  }
}

function renderQrBoxes() {
  const box = document.getElementById("inlineQrBox");
  if (!box) return;
  if (!state.addresses.length) {
    box.innerHTML = `<span class="helper-tiny">Адреса не определены</span>`;
    return;
  }
  const cur = state.addresses[state.selectedAddrIdx] || state.addresses[0];
  const tabs = state.addresses
    .map(
      (a, i) =>
        `<button type="button" class="btn btn-sm ${i === state.selectedAddrIdx ? "btn-gold" : "btn-ghost"}" onclick="selectAddr(${i})">${esc(a.label)}</button>`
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
    setScanning(true, "Анализирую загруженный скриншот...");
    const data = await api("/api/scan/upload", { method: "POST", body: fd });
    state.forceShowLastMatch = true;
    applyEnvelope(data);
    closeSettingsSheet();
    switchTab("live");
  } catch (err) {
    showToast(err.message, true);
  } finally {
    setScanning(false);
  }
}

/* ---------- Event Listeners ---------- */
document.addEventListener("DOMContentLoaded", () => {
  if ("serviceWorker" in navigator) {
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

  document.getElementById("uploadScanInput").addEventListener("change", (e) => {
    const f = e.target.files?.[0];
    if (f) uploadScanFile(f);
    e.target.value = "";
  });

  document.getElementById("btnResetRun").addEventListener("click", async () => {
    if (!confirm("Сбросить инвентарь и текущий забег?")) return;
    const env = await api("/api/state/reset", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ keep_hero: false }),
    });
    state.forceShowLastMatch = false;
    applyEnvelope(env);
    showToast("Забег сброшен");
  });

  document.getElementById("settingsForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      const payload = {
        live_watch: document.getElementById("setLiveWatch").checked,
        live_interval_sec: Number(document.getElementById("setScanInterval")?.value || 1.0),
        openai_model: document.getElementById("setModel").value,
        hotkey: document.getElementById("setHotkey").value.trim(),
        openai_proxy: document.getElementById("setProxy").value.trim(),
      };
      const newKey = document.getElementById("setApiKey").value.trim();
      if (newKey) payload.openai_api_key = newKey;
      const res = await api("/api/settings", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
      });
      document.getElementById("setApiKey").value = "";
      state.settings = res.settings;
      state.hotkey = res.hotkey;
      renderSettings();
      renderHeader();
      closeSettingsSheet();
      showToast("Настройки сохранены");
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("btnRebuildDb").addEventListener("click", async () => {
    const btn = document.getElementById("btnRebuildDb");
    btn.disabled = true;
    btn.textContent = "Обновляю...";
    try {
      const res = await api("/api/db/rebuild", { method: "POST" });
      state.meta = res.meta;
      renderSettings();
      showToast("База и иконки обновлены!");
    } catch (err) {
      showToast(err.message, true);
    } finally {
      btn.disabled = false;
      btn.textContent = "Обновить базу Dota 2";
    }
  });

  bootstrap();
  connectWS();

  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "visible") {
      connectWS();
      if (state.wakeLockWanted && !state.wakeLock) requestWakeLock();
    }
  });
});
