/* DotaHelper Desktop Control Panel (100% Russian) */
const $ = (id) => document.getElementById(id);

let desktopState = null;
let metaData = null;
let latestUpdateInfo = null;

function toast(msg, ms = 2800) {
  const el = $("toast");
  el.textContent = msg;
  el.classList.remove("hidden");
  clearTimeout(toast._t);
  toast._t = setTimeout(() => el.classList.add("hidden"), ms);
}

async function api(path, opts = {}) {
  const res = await fetch(path, {
    headers: { "Content-Type": "application/json", ...(opts.headers || {}) },
    ...opts,
  });
  if (!res.ok) {
    const txt = await res.text();
    throw new Error(txt || `HTTP ${res.status}`);
  }
  return res.json();
}

// Navigation tabs
document.querySelectorAll(".nav-item").forEach((btn) => {
  btn.addEventListener("click", () => {
    const target = btn.dataset.panel;
    document.querySelectorAll(".nav-item").forEach((b) => b.classList.toggle("active", b === btn));
    document.querySelectorAll(".panel").forEach((p) => p.classList.toggle("active", p.id === `panel-${target}`));
    if (target === "cogs" && !metaData) loadMetaTree();
  });
});

function renderPortStatus(ps) {
  const box = $("portBox");
  const btn = $("btnOpenPort");
  if (!ps) return;
  box.classList.toggle("open", !!ps.open);
  box.classList.toggle("closed", !ps.open);
  $("portTitle").textContent = ps.status_ru || (ps.open ? `Порт ${ps.port} открыт` : `Порт ${ps.port} закрыт`);
  $("portDetail").textContent = ps.detail_ru || "";
  btn.textContent = ps.open
    ? `✅ Порт ${ps.port} открыт (пересоздать правило)`
    : `🛡️ Открыть порт ${ps.port} для телефона`;
  btn.classList.toggle("btn-primary", !ps.open);
  btn.classList.toggle("btn-ghost", !!ps.open);
}

function renderDotaStatus(live, heroName) {
  const dot = $("dotaDot");
  const txt = $("dotaStatusText");
  dot.className = "dot";
  if (live.paused || !live.enabled) {
    dot.classList.add("paused");
    txt.textContent = "Пауза скана";
  } else if (live.status === "in_game") {
    dot.classList.add("in_game");
    txt.textContent = heroName ? `В игре · ${heroName}` : "В игре · Dota 2";
  } else if (live.status === "in_menu") {
    dot.classList.add("in_menu");
    txt.textContent = "Dota 2 · В меню";
  } else {
    dot.classList.add("waiting");
    txt.textContent = "Ждём Dota 2...";
  }
}

function renderFreq(sec) {
  const val = Number(sec || 1.0);
  document.querySelectorAll(".freq-btn").forEach((b) => {
    const bval = Number(b.dataset.sec);
    b.classList.toggle("active", Math.abs(bval - val) < 0.05);
  });
  const notes = {
    0.5: "Максимальная отзывчивость (2 кадра/сек): ~2–3% CPU, 0% GPU.",
    1.0: "Рекомендуемый режим (1 кадр/сек): мгновенная реакция на лавку и NPC (~1% CPU, 0% GPU).",
    1.5: "Сбалансированный режим: ~0.7% CPU, 0% GPU.",
    2.0: "Экономный режим: ~0.5% CPU, идеально для слабых ПК и ноутбуков.",
    3.0: "Минимальная нагрузка (<0.3% CPU): обновляет советы раз в 3 секунды.",
  };
  $("freqNote").textContent = notes[val] || `Текущий интервал скана: ${val} сек.`;
}

async function renderQr(addresses) {
  const lan = (addresses || []).find((a) => a.kind === "lan") || (addresses || [])[0];
  const url = lan ? lan.url : "http://127.0.0.1:8210";
  $("lanUrlText").textContent = url;
  $("lanHint").textContent = lan && lan.kind === "lan"
    ? `${lan.label} · Телефон и ПК должны быть в одном Wi-Fi`
    : "Не найден локальный Wi-Fi/LAN адрес — проверь подключение к роутеру";
  try {
    const svgRes = await fetch(`/api/qr.svg?url=${encodeURIComponent(url)}`);
    if (svgRes.ok) {
      $("qrBox").innerHTML = await svgRes.text();
    }
  } catch (e) {
    $("qrBox").textContent = "QR недоступен";
  }
}

async function loadDesktopStatus(refreshQr = true, forceSystemCheck = false) {
  try {
    const q = (refreshQr || forceSystemCheck) ? "?refresh=1" : "";
    const data = await api(`/api/desktop/status${q}`);
    desktopState = data;
    $("verPill").textContent = `v${data.version}`;
    $("updCurVer").textContent = `v${data.version}`;
    if (data.repo) $("repoLink").href = `https://github.com/${data.repo}`;

    const res = data.resources || {};
    $("cpuVal").textContent = `${(res.cpu_pct ?? 0).toFixed(1)}%`;
    $("ramVal").textContent = `${Math.round(res.ram_mb ?? 0)} МБ`;

    renderDotaStatus(data.live || {}, data.hero_name);
    renderPortStatus(data.port_status);

    const s = data.settings || {};
    $("chkLiveWatch").checked = !!s.live_watch;
    $("chkAutoStart").checked = !!data.autostart;
    $("chkStartMin").checked = !!s.start_minimized;
    $("chkAutoUpdate").checked = s.auto_check_updates !== false;
    renderFreq(s.live_interval_sec || 1.0);

    if (!$("inpDotaPath").matches(":focus")) $("inpDotaPath").value = s.dota_path || "";
    if (!$("inpProxy").matches(":focus")) $("inpProxy").value = s.openai_proxy || "";
    if (!$("inpHotkey").matches(":focus")) $("inpHotkey").value = s.hotkey || "F8";
    $("inpModel").value = s.openai_model || "gpt-6.2-sol";
    $("aiKeyBadge").textContent = s.openai_api_key_set
      ? `Ключ задан (${s.openai_api_key_masked})`
      : "Ключ не задан — локальный режим 100% бесплатен";

    const cnts = (data.db_meta && data.db_meta.counts) || {};
    $("dbCountsLabel").textContent = cnts.heroes
      ? `${cnts.heroes} героев · ${cnts.antiques} реликвий · ${cnts.souvenirs} сувениров · ${cnts.blessings || 64} шестерёнок`
      : "";

    if (refreshQr) await renderQr(data.addresses);
    if (data.update_info) renderUpdateInfo(data.update_info);
  } catch (e) {
    console.error("Status load error:", e);
  }
}

function renderUpdateInfo(info) {
  if (!info) return;
  latestUpdateInfo = info;
  const hdrBtn = $("headerUpdateBtn");
  const instBtn = $("btnInstallUpdate");
  const notesEl = $("updNotes");

  if (info.available) {
    hdrBtn.textContent = `⬆️ Обновить до v${info.latest_version}`;
    hdrBtn.classList.remove("hidden");
    $("updMessage").innerHTML = `🎉 Доступна новая версия <strong>v${info.latest_version}</strong>` +
      (info.asset_size_mb ? ` (${info.asset_size_mb} МБ)` : "") + "!";
    if (info.notes) {
      notesEl.textContent = info.notes;
      notesEl.classList.remove("hidden");
    }
    if (info.download_url) {
      instBtn.classList.remove("hidden");
    }
  } else if (info.error) {
    hdrBtn.classList.add("hidden");
    instBtn.classList.add("hidden");
    $("updMessage").textContent = info.error;
    notesEl.classList.add("hidden");
  } else {
    hdrBtn.classList.add("hidden");
    instBtn.classList.add("hidden");
    $("updMessage").innerHTML = `✅ У тебя установлена актуальная версия <strong>v${info.current_version}</strong>.`;
    notesEl.classList.add("hidden");
  }
}

// --- Strange Exchange / 64 Cogs Tree ---
async function loadMetaTree() {
  try {
    metaData = await api("/api/meta/tree");
    renderMetaTree();
  } catch (e) {
    console.error("Meta tree error:", e);
  }
}

function renderMetaTree() {
  if (!metaData) return;
  const unlocked = new Set(metaData.unlocked_nodes || []);
  const recIds = new Set((metaData.next_recommendations || []).map((r) => r.node_id));

  $("cogsProgressBadge").textContent = `${unlocked.size}/64`;
  $("cogsPointsPill").textContent = `Потрачено: ${metaData.points_spent || 0} / ${metaData.points_total || 146} очк.`;
  if (metaData.phase_summary) {
    $("cogsPhaseDesc").textContent = metaData.phase_summary;
  }

  // Next recommendations cards
  const nextEl = $("cogsNextList");
  const recs = metaData.next_recommendations || [];
  if (!recs.length) {
    nextEl.innerHTML = `<div class="next-upg-card"><div class="next-upg-name">🏆 Все 64 узла прокачаны!</div><div class="next-upg-reason">Ты полностью закрыл дерево Странного обмена.</div></div>`;
  } else {
    nextEl.innerHTML = recs.map((r, i) => `
      <div class="next-upg-card">
        <div class="next-upg-top">
          <span class="next-upg-branch">#${i + 1} · ${r.branch_ru} (T${r.tier})</span>
          <span class="lg-chip lg-${(r.priority_tier || "a").toLowerCase() === "s+" ? "s" : (r.priority_tier || "a").toLowerCase()}">${r.priority_tier}</span>
        </div>
        <div class="next-upg-name">${r.name_ru}</div>
        <div class="next-upg-reason">${r.description_ru}</div>
        <div class="next-upg-reason" style="color:#dbe6fa">${r.reason_ru}</div>
        <div class="next-upg-foot">
          <span class="tiny-hint">Цена: <strong>${r.cost} очк.</strong></span>
          <button type="button" class="btn btn-gold btn-xs" onclick="toggleCogNode('${r.node_id}')">✓ Отметить</button>
        </div>
      </div>
    `).join("");
  }

  // 8x8 Tree
  const treeEl = $("cogsTreeGrid");
  const nodesMap = metaData.nodes || {};
  treeEl.innerHTML = (metaData.branches || []).map((br) => {
    const doneCnt = br.node_ids.filter((id) => unlocked.has(id)).length;
    const cells = br.node_ids.map((nid) => {
      const n = nodesMap[nid];
      if (!n) return "";
      const isUnl = unlocked.has(nid);
      const isRec = recIds.has(nid);
      const cls = [
        "cog-node",
        n.is_keystone ? "keystone" : "",
        `tier-${n.priority_tier === "S+" ? "S" : n.priority_tier}`,
        isUnl ? "unlocked" : "",
        isRec ? "recommended" : "",
      ].filter(Boolean).join(" ");
      return `
        <button type="button" class="${cls}" onclick="toggleCogNode('${nid}')" title="${n.name_ru} — ${n.description_ru}\n${n.reason_ru || ''}">
          <div class="cog-node-title">${isUnl ? "✓ " : ""}${n.name_ru}</div>
          <div class="cog-node-meta">
            <span>T${n.tier}</span>
            <span>${n.cost} очк.</span>
          </div>
        </button>
      `;
    }).join("");
    return `
      <div class="cog-branch-row">
        <div class="cog-branch-label" style="border-left-color:${br.color}">
          ${br.name_ru}
          <small>${doneCnt}/8 · ${br.rank_tag || ""}</small>
        </div>
        ${cells}
      </div>
    `;
  }).join("");

  // Hero Unlocks priority
  $("heroUnlocksList").innerHTML = (metaData.hero_unlock_guide || []).map((h) => `
    <div class="hu-row">
      ${h.cdn_image ? `<img src="${h.cdn_image}" class="hu-img" alt="" />` : ""}
      <div>
        <div class="hu-name">${h.name_ru} <span class="tiny-hint">(${h.cost} ⚙️)</span></div>
        <div class="hu-why">${h.reason_ru}</div>
      </div>
      <span class="hu-tier">${h.tier}</span>
    </div>
  `).join("");

  // Farming & respec tips
  $("cogsTipsList").innerHTML = (metaData.farming_tips || []).map((t) => `<li>${t}</li>`).join("");
}

window.toggleCogNode = async function (nodeId) {
  if (!metaData) return;
  const unlocked = new Set(metaData.unlocked_nodes || []);
  const nodesMap = metaData.nodes || {};
  const node = nodesMap[nodeId];
  if (!node) return;

  const branch = (metaData.branches || []).find((b) => b.id === node.branch);
  if (!branch) return;
  const idx = branch.node_ids.indexOf(nodeId);

  if (unlocked.has(nodeId)) {
    // Uncheck this node and all higher tiers in same branch
    for (let i = idx; i < branch.node_ids.length; i++) unlocked.delete(branch.node_ids[i]);
  } else {
    // Unlock prerequisites up to this node automatically!
    for (let i = 0; i <= idx; i++) unlocked.add(branch.node_ids[i]);
  }

  try {
    metaData = await api("/api/meta/progress", {
      method: "POST",
      body: JSON.stringify({ unlocked_nodes: Array.from(unlocked) }),
    });
    renderMetaTree();
  } catch (e) {
    toast("Ошибка сохранения: " + e.message);
  }
};

// --- Event Listeners ---
$("btnCopyUrl").addEventListener("click", async () => {
  const url = $("lanUrlText").textContent.trim();
  try {
    await navigator.clipboard.writeText(url);
    toast("Ссылка скопирована: " + url);
  } catch {
    toast(url);
  }
});

$("btnRefreshNet").addEventListener("click", () => {
  loadDesktopStatus(true);
  toast("Сеть и QR обновлены");
});

$("btnCheckPort").addEventListener("click", async () => {
  await loadDesktopStatus(false, true);
  toast("Состояние порта проверено");
});

$("btnOpenPort").addEventListener("click", async () => {
  const btn = $("btnOpenPort");
  btn.disabled = true;
  btn.textContent = "⏳ Подтверди окно Windows (UAC)...";
  try {
    const ps = await api("/api/desktop/port/open", { method: "POST", body: "{}" });
    renderPortStatus(ps);
    if (ps.open) {
      toast("✅ Порт 8210 открыт! Можно открывать QR на телефоне.");
    } else {
      toast(ps.error || "Порт всё ещё закрыт — подтверди права администратора.");
    }
  } catch (e) {
    toast("Ошибка: " + e.message);
  } finally {
    btn.disabled = false;
  }
});

$("dotaStatusBtn").addEventListener("click", async () => {
  try {
    await api("/api/live/toggle", { method: "POST", body: "{}" });
    await loadDesktopStatus(false);
  } catch (e) {
    toast("Ошибка: " + e.message);
  }
});

$("chkLiveWatch").addEventListener("change", async (e) => {
  await api("/api/settings", { method: "POST", body: JSON.stringify({ live_watch: e.target.checked }) });
  await loadDesktopStatus(false);
  toast(e.target.checked ? "Автоскан Dota 2 включён" : "Автоскан Dota 2 выключен");
});

document.querySelectorAll(".freq-btn").forEach((btn) => {
  btn.addEventListener("click", async () => {
    const sec = Number(btn.dataset.sec);
    renderFreq(sec);
    await api("/api/settings", { method: "POST", body: JSON.stringify({ live_interval_sec: sec }) });
    toast(`Частота скана: каждые ${sec} сек`);
  });
});

$("chkAutoStart").addEventListener("change", async (e) => {
  try {
    const res = await api("/api/desktop/autostart", {
      method: "POST",
      body: JSON.stringify({ enabled: e.target.checked }),
    });
    e.target.checked = !!res.enabled;
    toast(res.enabled ? "🚀 Автозагрузка с Windows включена" : "Автозагрузка отключена");
  } catch (err) {
    toast("Ошибка автозагрузки: " + err.message);
  }
});

$("chkStartMin").addEventListener("change", async (e) => {
  await api("/api/settings", { method: "POST", body: JSON.stringify({ start_minimized: e.target.checked }) });
  toast(e.target.checked ? "Будет запускаться в трей" : "Будет открывать окно при запуске");
});

$("chkAutoUpdate").addEventListener("change", async (e) => {
  await api("/api/settings", { method: "POST", body: JSON.stringify({ auto_check_updates: e.target.checked }) });
});

$("btnResetCogs").addEventListener("click", async () => {
  metaData = await api("/api/meta/progress", { method: "POST", body: JSON.stringify({ unlocked_nodes: [] }) });
  renderMetaTree();
  toast("Отметки шестерёнок сброшены");
});

async function checkUpdatesManual() {
  $("updMessage").textContent = "⏳ Проверяем GitHub Releases...";
  try {
    const info = await api("/api/update/check");
    renderUpdateInfo(info);
  } catch (e) {
    $("updMessage").textContent = "Ошибка проверки: " + e.message;
  }
}

$("btnCheckUpdate").addEventListener("click", checkUpdatesManual);
$("headerUpdateBtn").addEventListener("click", () => {
  document.querySelector('.nav-item[data-panel="updates"]').click();
});

$("btnInstallUpdate").addEventListener("click", async () => {
  if (!latestUpdateInfo || !latestUpdateInfo.download_url) return;
  const btn = $("btnInstallUpdate");
  btn.disabled = true;
  btn.textContent = "⏳ Скачиваем установочник...";
  try {
    await api("/api/update/install", {
      method: "POST",
      body: JSON.stringify({
        download_url: latestUpdateInfo.download_url,
        asset_name: latestUpdateInfo.asset_name || "DotaHelperSetup.exe",
      }),
    });
    toast("Обновление запущено — приложение перезапустится автоматически!");
  } catch (e) {
    btn.disabled = false;
    btn.textContent = "⬇️ Установить обновление";
    toast("Ошибка обновления: " + e.message);
  }
});

$("btnRebuildDb").addEventListener("click", async () => {
  const btn = $("btnRebuildDb");
  btn.disabled = true;
  btn.textContent = "⏳ Извлекаем из Dota 2...";
  try {
    await api("/api/settings", { method: "POST", body: JSON.stringify({ dota_path: $("inpDotaPath").value.trim() }) });
    await api("/api/db/rebuild", { method: "POST", body: "{}" });
    await loadDesktopStatus(false);
    metaData = null;
    toast("✅ База Dota 2 успешно обновлена!");
  } catch (e) {
    toast("Ошибка обновления базы: " + e.message);
  } finally {
    btn.disabled = false;
    btn.textContent = "🔄 Обновить базу из Dota 2";
  }
});

$("aiSettingsForm").addEventListener("submit", async (e) => {
  e.preventDefault();
  const body = {
    openai_model: $("inpModel").value,
    openai_proxy: $("inpProxy").value.trim(),
    hotkey: $("inpHotkey").value.trim() || "F8",
  };
  const key = $("inpApiKey").value.trim();
  if (key) body.openai_api_key = key;
  try {
    await api("/api/settings", { method: "POST", body: JSON.stringify(body) });
    $("inpApiKey").value = "";
    await loadDesktopStatus(false);
    toast("✅ Настройки сохранены");
  } catch (err) {
    toast("Ошибка: " + err.message);
  }
});

// Initial load & live 3-second telemetry poll
loadDesktopStatus(true);
loadMetaTree();
setInterval(() => loadDesktopStatus(false), 3000);
