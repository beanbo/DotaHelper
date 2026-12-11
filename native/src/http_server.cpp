#include "http_server.h"
#include "advisor.h"
#include "capture.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <sstream>

namespace dh {

namespace {

std::string ContentTypeForExt(const std::string& ext) {
    std::string e = ToLowerAscii(ext);
    if (e == ".html") return "text/html; charset=utf-8";
    if (e == ".js") return "application/javascript; charset=utf-8";
    if (e == ".css") return "text/css; charset=utf-8";
    if (e == ".json" || e == ".webmanifest") return "application/json; charset=utf-8";
    if (e == ".png") return "image/png";
    if (e == ".jpg" || e == ".jpeg") return "image/jpeg";
    if (e == ".svg") return "image/svg+xml";
    if (e == ".ico") return "image/x-icon";
    return "application/octet-stream";
}

bool SendAll(SOCKET s, const void* buf, size_t len) {
    const char* p = (const char*)buf;
    size_t left = len;
    while (left > 0) {
        int n = send(s, p, (int)std::min<size_t>(left, 65536), 0);
        if (n <= 0) return false;
        p += n;
        left -= (size_t)n;
    }
    return true;
}

void SendHttpResponse(SOCKET s, int code, const char* statusText, const std::string& contentType,
                      const void* body, size_t len, const std::string& extraHdrs = "") {
    std::ostringstream hdr;
    hdr << "HTTP/1.1 " << code << " " << statusText << "\r\n"
        << "Content-Type: " << contentType << "\r\n"
        << "Content-Length: " << len << "\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Connection: close\r\n"
        << extraHdrs
        << "\r\n";
    std::string h = hdr.str();
    SendAll(s, h.data(), h.size());
    if (len > 0 && body) SendAll(s, body, len);
}

void SendJson(SOCKET s, int code, const json& j) {
    std::string body = j.dump(-1, ' ', false, json::error_handler_t::replace);
    SendHttpResponse(s, code, code == 200 ? "OK" : (code == 404 ? "Not Found" : (code == 409 ? "Conflict" : "Bad Request")),
                     "application/json; charset=utf-8", body.data(), body.size());
}

void SendErrorJson(SOCKET s, int code, const std::string& detail) {
    SendJson(s, code, {{"detail", detail}});
}

std::map<std::string, std::string> ParseQueryString(const std::string& qs) {
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos < qs.size()) {
        size_t amp = qs.find('&', pos);
        std::string pair = qs.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        pos = (amp == std::string::npos) ? qs.size() : amp + 1;
        size_t eq = pair.find('=');
        if (eq == std::string::npos) out[UrlDecode(pair)] = "";
        else out[UrlDecode(pair.substr(0, eq))] = UrlDecode(pair.substr(eq + 1));
    }
    return out;
}

bool ExtractMultipart(const std::string& contentType, const std::string& body,
                      std::vector<uint8_t>& fileBytes, std::string& userNote, std::string& engine) {
    auto bp = contentType.find("boundary=");
    if (bp == std::string::npos) return false;
    std::string boundary = Trim(contentType.substr(bp + 9));
    if (boundary.size() >= 2 && boundary.front() == '"' && boundary.back() == '"')
        boundary = boundary.substr(1, boundary.size() - 2);
    std::string delim = "--" + boundary;

    size_t pos = body.find(delim);
    while (pos != std::string::npos) {
        pos += delim.size();
        if (pos + 1 < body.size() && body[pos] == '-' && body[pos + 1] == '-') break;
        if (pos + 1 < body.size() && body[pos] == '\r' && body[pos + 1] == '\n') pos += 2;
        size_t next = body.find("\r\n" + delim, pos);
        if (next == std::string::npos) break;
        size_t hdrEnd = body.find("\r\n\r\n", pos);
        if (hdrEnd != std::string::npos && hdrEnd < next) {
            std::string hdr = body.substr(pos, hdrEnd - pos);
            std::string val = body.substr(hdrEnd + 4, next - (hdrEnd + 4));
            if (hdr.find("name=\"file\"") != std::string::npos) {
                fileBytes.assign(val.begin(), val.end());
            } else if (hdr.find("name=\"user_note\"") != std::string::npos) {
                userNote = val;
            } else if (hdr.find("name=\"engine\"") != std::string::npos) {
                engine = val;
            }
        }
        pos = next + 2;
    }
    return !fileBytes.empty();
}

bool SendWsFrame(SOCKET s, const std::string& payload, uint8_t opcode = 0x1) {
    std::vector<uint8_t> frame;
    frame.reserve(payload.size() + 10);
    frame.push_back((uint8_t)(0x80 | (opcode & 0x0f)));
    size_t n = payload.size();
    if (n <= 125) {
        frame.push_back((uint8_t)n);
    } else if (n <= 65535) {
        frame.push_back(126);
        frame.push_back((uint8_t)((n >> 8) & 0xff));
        frame.push_back((uint8_t)(n & 0xff));
    } else {
        frame.push_back(127);
        for (int i = 7; i >= 0; i--) frame.push_back((uint8_t)((n >> (i * 8)) & 0xff));
    }
    frame.insert(frame.end(), payload.begin(), payload.end());
    return SendAll(s, frame.data(), frame.size());
}

}  // namespace

AppCore::AppCore() {
    settings_ = Settings::Load();
    run_store_.Load();
    meta_store_.Load();
}

AppCore::~AppCore() { Stop(); }

void AppCore::NotifyUi() {
    if (on_ui_changed) on_ui_changed();
}

Settings AppCore::GetSettings() const {
    std::lock_guard<std::mutex> lk(settingsMu_);
    return settings_;
}

void AppCore::UpdateSettings(const json& patch) {
    Settings s;
    bool langChanged = false;
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        std::string prevLang = settings_.language;
        if (patch.contains("openai_api_key") && patch["openai_api_key"].is_string()) {
            std::string k = patch["openai_api_key"].get<std::string>();
            if (k == "__CLEAR__") settings_.openai_api_key.clear();
            else if (!Trim(k).empty()) settings_.openai_api_key = Trim(k);
        }
        auto ss = [&](const char* key, std::string& dst) {
            if (patch.contains(key) && patch[key].is_string()) dst = patch[key].get<std::string>();
        };
        auto sb = [&](const char* key, bool& dst) {
            if (patch.contains(key) && patch[key].is_boolean()) dst = patch[key].get<bool>();
        };
        ss("openai_model", settings_.openai_model);
        ss("reasoning_effort", settings_.reasoning_effort);
        ss("scan_engine", settings_.scan_engine);
        ss("openai_proxy", settings_.openai_proxy);
        ss("hotkey", settings_.hotkey);
        ss("dota_path", settings_.dota_path);
        ss("capture_mode", settings_.capture_mode);
        if (patch.contains("language") && patch["language"].is_string()) {
            settings_.language = LangCode(ParseLang(patch["language"].get<std::string>()));
        }
        sb("smart_crop", settings_.smart_crop);
        sb("auto_sync_inventory", settings_.auto_sync_inventory);
        sb("live_watch", settings_.live_watch);
        sb("start_minimized", settings_.start_minimized);
        sb("auto_check_updates", settings_.auto_check_updates);
        if (patch.contains("live_interval_sec") && patch["live_interval_sec"].is_number())
            settings_.live_interval_sec = std::clamp(patch["live_interval_sec"].get<double>(), 0.5, 5.0);
        settings_.language = LangCode(ParseLang(settings_.language));
        langChanged = (settings_.language != prevLang);
        if (has_port_override_) {
            Settings toSave = settings_;
            toSave.port = persisted_port_;
            toSave.Save();
        } else {
            settings_.Save();
        }
        s = settings_;
    }
    if (langChanged) {
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_sig_.clear();
            ai_pinned_sig_.clear();
            vision_.ResetFrameCache();
        }
        GetLanAddressesCached(true);
        GetPortStatusCached(true);
    }
    BroadcastWs("settings_updated", {{"settings", s.PublicJson()}, {"hotkey", {{"hotkey", s.hotkey}, {"active", true}}}});
    if (langChanged && db_ready_.load()) {
        BroadcastWs("meta_updated", GetMetaTreeJson());
        BroadcastWs("state_updated", StateEnvelope());
    }
    NotifyUi();
}

std::string AppCore::GetDotaStatus() const {
    std::lock_guard<std::mutex> lk(liveMu_);
    return dota_status_;
}

std::string AppCore::GetHeroName() const {
    if (!db_ready_.load()) return "";
    auto st = run_store_.Snapshot();
    std::string hid = st.value("hero_id", "");
    return !hid.empty() ? db_.HeroName(hid, GetLang()) : "";
}

void AppCore::ToggleLivePause() {
    live_paused_.store(!live_paused_.load());
    auto env = StateEnvelope();
    env["modal_opened"] = false;
    BroadcastWs("live_update", env);
    NotifyUi();
}

int AppCore::WsClientCount() const {
    std::lock_guard<std::mutex> lk(wsMu_);
    return (int)ws_clients_.size();
}

PortStatus AppCore::GetPortStatusCached(bool forceRefresh) {
    double now = MonotonicSec();
    auto set = GetSettings();
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        if (!forceRefresh && (now - port_cache_ts_) < 60.0) return port_cache_;
    }
    auto ps = GetPortStatus(set.port, set.LangEnum());
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        port_cache_ = ps;
        port_cache_ts_ = now;
    }
    return ps;
}

PortStatus AppCore::OpenPortUac() {
    auto set = GetSettings();
    auto ps = OpenFirewallPortUac(set.port, set.LangEnum());
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        port_cache_ = ps;
        port_cache_ts_ = MonotonicSec();
    }
    NotifyUi();
    return ps;
}

std::vector<LanAddress> AppCore::GetLanAddressesCached(bool forceRefresh) {
    double now = MonotonicSec();
    auto set = GetSettings();
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        if (!forceRefresh && !addr_cache_.empty() && (now - addr_cache_ts_) < 30.0) return addr_cache_;
    }
    auto addrs = DetectLanAddresses(set.port, set.LangEnum());
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        addr_cache_ = addrs;
        addr_cache_ts_ = now;
    }
    return addrs;
}

UpdateInfo AppCore::GetUpdateInfo() const {
    std::lock_guard<std::mutex> lk(cacheMu_);
    return update_info_;
}

UpdateInfo AppCore::CheckUpdatesNow() {
    auto info = CheckForUpdates(kGithubRepo, kAppVersion, GetLang());
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        update_info_ = info;
    }
    NotifyUi();
    return info;
}

bool AppCore::InstallUpdateNow(const std::string& downloadUrl, const std::string& assetName, std::string& err) {
    if (!DownloadAndLaunchInstaller(downloadUrl, assetName, err, GetLang())) return false;
    if (on_quit_app) {
        std::thread([cb = on_quit_app]() {
            Sleep(250);
            cb();
        }).detach();
    }
    return true;
}

json AppCore::GetMetaTreeJson() const {
    if (!db_ready_.load()) return {{"branches", json::array()}, {"nodes", json::object()}, {"unlocked_nodes", json::array()},
                                   {"unlocked_count", 0}, {"total_nodes", 64}, {"points_spent", 0}, {"points_total", 146},
                                   {"next_recommendations", json::array()}, {"hero_unlock_guide", json::array()}, {"farming_tips", json::array()}};
    std::string liveHero = run_store_.Snapshot().value("hero_id", "");
    return meta_store_.BuildMetaTreePayload(db_, GetLang(), liveHero);
}

json AppCore::SetMetaUnlocked(const std::vector<std::string>& ids) {
    if (!db_ready_.load()) return GetMetaTreeJson();
    meta_store_.SetUnlocked(ids, db_);
    std::string liveHero = run_store_.Snapshot().value("hero_id", "");
    auto payload = meta_store_.BuildMetaTreePayload(db_, GetLang(), liveHero);
    BroadcastWs("meta_updated", payload);
    if (!liveHero.empty()) BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

json AppCore::SetMetaProfile(const std::string& heroId, const std::string& buildType) {
    if (!db_ready_.load()) return GetMetaTreeJson();
    meta_store_.SetProfile(heroId, buildType, db_);
    std::string liveHero = run_store_.Snapshot().value("hero_id", "");
    auto payload = meta_store_.BuildMetaTreePayload(db_, GetLang(), liveHero);
    BroadcastWs("meta_updated", payload);
    if (!liveHero.empty()) BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

void AppCore::Start(int portOverride) {
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        persisted_port_ = settings_.port;
        if (portOverride >= 1024 && portOverride <= 65535) {
            has_port_override_ = true;
            settings_.port = portOverride;
        }
    }
    running_.store(true);

    // Initialize Winsock2 and bind listener immediately on a background thread so UI first-frame is NEVER blocked!
    init_thread_ = std::thread(&AppCore::InitWorker, this);
}

void AppCore::InitWorker() {
    // 1. Start Winsock2 HTTP server first so /api/health & LAN QR respond within milliseconds!
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
        SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (ls != INVALID_SOCKET) {
            int yes = 1;
            setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = INADDR_ANY;
            addr.sin_port = htons((u_short)GetSettings().port);
            if (bind(ls, (sockaddr*)&addr, sizeof(addr)) == 0 && listen(ls, SOMAXCONN) == 0) {
                listen_sock_ = (uintptr_t)ls;
                accept_thread_ = std::thread(&AppCore::AcceptLoop, this);
                LogInfo("Winsock2 HTTP/WS server listening on port " + std::to_string(GetSettings().port));
            } else {
                closesocket(ls);
                LogError("Failed to bind port " + std::to_string(GetSettings().port));
            }
        }
    }

    // 2. Load LAN addresses & Firewall status (pure Win32 COM/iphlpapi -> ~2ms!)
    GetLanAddressesCached(true);
    GetPortStatusCached(true);
    NotifyUi();

    // 3. Load JSON game DB (~15ms) -> notify UI immediately so Strange Exchange 64-cog tree is clickable right away!
    if (db_.Load()) {
        db_ready_.store(true, std::memory_order_release);
        NotifyUi();
    }

    // 4. Load CV icon template banks (~180ms via WIC, filtered strictly to active DB items) -> then start live Dota 2 watcher!
    vision_.Reload(&db_);
    live_thread_ = std::thread(&AppCore::LiveWatchLoop, this);

    // 5. Optional background GitHub update check after a calm 3s delay
    if (GetSettings().auto_check_updates) {
        for (int i = 0; i < 30 && running_.load(); i++) Sleep(100);
        if (running_.load()) CheckUpdatesNow();
    }
}

void AppCore::Stop() {
    if (!running_.exchange(false)) return;
    if (listen_sock_ != (uintptr_t)INVALID_SOCKET) {
        closesocket((SOCKET)listen_sock_);
        listen_sock_ = (uintptr_t)INVALID_SOCKET;
    }
    {
        std::lock_guard<std::mutex> lk(wsMu_);
        for (uintptr_t s : ws_clients_) closesocket((SOCKET)s);
        ws_clients_.clear();
    }
    if (init_thread_.joinable()) init_thread_.join();
    if (accept_thread_.joinable()) accept_thread_.join();
    if (live_thread_.joinable()) live_thread_.join();
    WSACleanup();
}

void AppCore::AcceptLoop() {
    while (running_.load()) {
        SOCKET ls = (SOCKET)listen_sock_;
        if (ls == INVALID_SOCKET) break;
        sockaddr_in cli{};
        int clen = sizeof(cli);
        SOCKET cs = accept(ls, (sockaddr*)&cli, &clen);
        if (cs == INVALID_SOCKET) {
            if (!running_.load()) break;
            Sleep(10);
            continue;
        }
        DWORD tv = 15000;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
        setsockopt(cs, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
        std::thread(&AppCore::HandleClientSocket, this, (uintptr_t)cs).detach();
    }
}

void AppCore::BroadcastWs(const std::string& event, const json& data) {
    std::string msg = json({{"event", event}, {"data", data}}).dump(-1, ' ', false, json::error_handler_t::replace);
    std::lock_guard<std::mutex> lk(wsMu_);
    std::vector<uintptr_t> alive;
    for (uintptr_t raw : ws_clients_) {
        if (SendWsFrame((SOCKET)raw, msg, 0x1)) alive.push_back(raw);
        else closesocket((SOCKET)raw);
    }
    ws_clients_ = std::move(alive);
}

json AppCore::StateEnvelope() const {
    auto st = run_store_.Snapshot();
    if (!db_ready_.load()) {
        return {
            {"state", st}, {"wishlist_plan", {{"targets", json::array()}, {"watch_map", json::object()}}},
            {"target_build_plan", json::array()}, {"inventory_detailed", json::array()},
            {"owned_souvenirs_detailed", json::array()}, {"draft_analysis", json::object()},
            {"skill_advice", nullptr},
            {"live", {{"status", GetDotaStatus()}, {"enabled", GetSettings().live_watch}, {"paused", live_paused_.load()},
                      {"interval_sec", GetSettings().live_interval_sec}, {"has_frame", false}}},
            {"scanning", scanning_.load()},
        };
    }

    auto set = GetSettings();
    Lang lang = set.LangEnum();

    std::vector<std::string> inv, wl, allies;
    std::vector<int> skills;
    for (const auto& x : st.value("inventory", json::array())) if (x.is_string()) inv.push_back(x.get<std::string>());
    for (const auto& x : st.value("wishlist_items", json::array())) if (x.is_string()) wl.push_back(x.get<std::string>());
    for (const auto& x : st.value("allies", json::array())) if (x.is_string()) allies.push_back(x.get<std::string>());
    for (const auto& x : st.value("skill_levels", json::array())) if (x.is_number_integer()) skills.push_back(x.get<int>());
    std::string heroId = st.value("hero_id", "");

    json plan = db_.ComputeWishlistPlan(wl, inv, heroId, lang);

    std::vector<std::string> tbIds;
    const json rawTb = st.value("target_build", json::array());
    for (const auto& s : rawTb) if (s.is_object() && s.contains("id") && s["id"].is_string()) tbIds.push_back(s["id"].get<std::string>());
    std::map<std::string, json> tbProg;
    if (!tbIds.empty()) {
        auto tp = db_.ComputeWishlistPlan(tbIds, inv, heroId, lang);
        for (const auto& t : tp["targets"]) tbProg[t.value("id", "")] = t;
    }
    json enrichedTb = json::array();
    for (size_t i = 0; i < rawTb.size() && i < 6; i++) {
        json slot = rawTb[i];
        std::string sid = slot.value("id", "");
        const auto* it = db_.FindItem(sid);
        auto pit = tbProg.find(sid);
        std::string locNm = it ? PickLoc(*it, "name", lang, sid) : slot.value("name", sid);
        slot["name"] = locNm;
        slot["name_ru"] = locNm;
        slot["role"] = db_.InferItemRole(sid, lang);
        if (it && it->contains("cdn_image")) slot["cdn_image"] = (*it)["cdn_image"];
        slot["owned"] = (pit != tbProg.end()) ? pit->second.value("owned", false) : false;
        slot["progress_pct"] = (pit != tbProg.end()) ? pit->second.value("progress_pct", 0) : 0;
        slot["remaining_cost"] = (pit != tbProg.end()) ? pit->second.value("remaining_cost", slot.value("total_cost", 0)) : slot.value("total_cost", 0);
        slot["direct_steps"] = (pit != tbProg.end()) ? pit->second.value("direct_steps", json::array()) : json::array();
        enrichedTb.push_back(std::move(slot));
    }

    json invDet = json::array();
    for (const auto& iid : inv) {
        const auto* it = db_.FindItem(iid);
        std::string nm = it ? PickLoc(*it, "name", lang, iid) : iid;
        invDet.push_back({{"id", iid}, {"name", nm}, {"name_ru", nm},
                          {"cdn_image", (it && it->contains("cdn_image")) ? (*it)["cdn_image"] : json(nullptr)}});
    }
    json souvDet = json::array();
    for (const auto& sv : st.value("owned_souvenirs", json::array())) {
        if (!sv.is_string()) continue;
        std::string sid = sv.get<std::string>();
        const auto* s = db_.FindSouvenir(sid);
        std::string nm = s ? PickLoc(*s, "name", lang, sid) : sid;
        souvDet.push_back({{"id", sid}, {"name", nm}, {"name_ru", nm},
                           {"cdn_image", (s && s->contains("cdn_image")) ? (*s)["cdn_image"] : json(nullptr)}});
    }

    std::vector<std::string> ownedSouvs, augBoosts;
    for (const auto& sv : st.value("owned_souvenirs", json::array())) {
        if (sv.is_string()) ownedSouvs.push_back(sv.get<std::string>());
    }
    for (const auto& ab : st.value("skill_augment_boosts", json::array())) {
        if (ab.is_string()) augBoosts.push_back(ab.get<std::string>());
    }
    json draftInfo = AnalyzeDraft(db_, heroId, allies, lang);
    SkillContext skCtx;
    skCtx.owned_souvenirs = ownedSouvs;
    skCtx.inventory = inv;
    skCtx.target_build_ids = tbIds;
    skCtx.wishlist_items = wl;
    skCtx.has_scepter = st.value("has_scepter", false);
    skCtx.has_shard = st.value("has_shard", false);
    skCtx.meta_unlocked = meta_store_.GetUnlocked();
    skCtx.meta_build_type = meta_store_.GetSelectedBuildType();
    skCtx.skill_augment_boosts = augBoosts;
    json skillInfo = AdviseNextSkill(db_, heroId, skills, draftInfo.value("build_focus", "balanced"),
                                     st.value("skill_point_ready", false), lang, skCtx);

    bool hasFrame = false;
    bool exUnspent = false;
    std::string dstat;
    {
        std::lock_guard<std::mutex> lk(liveMu_);
        dstat = dota_status_;
        hasFrame = !last_live_img_.empty();
        exUnspent = exchange_has_unspent_;
    }
    return {
        {"state", st},
        {"wishlist_plan", plan},
        {"target_build_plan", enrichedTb},
        {"inventory_detailed", invDet},
        {"owned_souvenirs_detailed", souvDet},
        {"draft_analysis", draftInfo},
        {"skill_advice", skillInfo},
        {"live", {{"status", dstat}, {"enabled", set.live_watch}, {"paused", live_paused_.load()},
                  {"interval_sec", set.live_interval_sec}, {"has_frame", hasFrame},
                  {"has_unspent_points", exUnspent}}},
        {"scanning", scanning_.load()},
    };
}

std::string AppCore::ModalSignature(const LocalDetection& det) const {
    std::ostringstream ss;
    ss << det.screen_type << "|" << det.shop_lto_id << "|";
    for (const auto& c : det.shop_columns) {
        ss << c.target_id << (c.is_pinned ? "P(" : "(");
        for (const auto& cp : c.components)
            ss << cp.item_id << cp.owned_dimmed << cp.has_discount << cp.has_curse << cp.augment_tier << ",";
        ss << ")";
    }
    for (const auto& s : det.souvenir_cards) ss << s.kind << ":" << s.souvenir_id << ":" << s.has_curse << ";";
    for (const auto& e : det.event_cards) ss << e.icon_id << ":" << e.stat_gain << "-" << e.stat_loss << ":" << e.item_id << ";";
    return ss.str();
}

std::string AppCore::FullSignature(const std::string& status, const LocalDetection& det) const {
    std::ostringstream ss;
    ss << status << "|" << det.hero_id << "|" << det.gold << "|" << det.lives << "|" << det.skill_point_ready
       << "|" << det.has_scepter << ":" << det.has_shard << "|";
    for (const auto& a : det.ally_ids) ss << a << ",";
    ss << "|";
    for (const auto& i : det.inventory_ids) ss << i << ",";
    ss << "|";
    for (const auto& s : det.owned_souvenir_ids) ss << s << ",";
    ss << "|";
    for (int lv : det.skill_levels) ss << lv << ",";
    ss << "|" << det.strange_exchange_detected << ":" << det.strange_exchange_has_unspent << ":";
    for (const auto& nid : det.detected_unlocked_nodes) ss << nid << ",";
    ss << "|" << ModalSignature(det);
    return ss.str();
}

void AppCore::LiveWatchLoop() {
    while (running_.load()) {
        double interval = std::clamp(GetSettings().live_interval_sec, 0.5, 5.0);
        try {
            RunLiveTick();
        } catch (...) {}
        int sleepMs = (int)(interval * 1000.0);
        for (int waited = 0; waited < sleepMs && running_.load(); waited += 50) Sleep(50);
    }
}

void AppCore::RunLiveTick() {
    auto set = GetSettings();
    if (!set.live_watch || live_paused_.load() || !db_ready_.load() || !vision_.Ready()) return;
    std::unique_lock<std::mutex> scanLk(scanMu_, std::try_to_lock);
    if (!scanLk.owns_lock()) return;

    RgbaImage frame;
    if (!CaptureDotaFrame(frame, set.smart_crop)) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            if (dota_status_ != "waiting_dota") {
                dota_status_ = "waiting_dota";
                exchange_has_unspent_ = false;
                pending_exchange_shrink_.clear();
                last_live_sig_.clear();
                last_modal_sig_.clear();
                ai_pinned_sig_.clear();
                last_live_img_ = RgbaImage{};
                vision_.ResetFrameCache();
                changed = true;
            }
        }
        if (changed) {
            auto env = StateEnvelope();
            env["modal_opened"] = false;
            BroadcastWs("live_update", env);
            NotifyUi();
        }
        return;
    }

    auto det = vision_.Analyze(frame, db_, true);
    if (det.skipped_unchanged) return;  // Zero-CPU frame skip!

    // Debounce owned souvenirs during active combat
    std::set<std::string> rawSouvs(det.owned_souvenir_ids.begin(), det.owned_souvenir_ids.end());
    std::string prevModalType;
    std::string prevStatus;
    bool preserveAi = false;
    int tickNo = 0;
    std::string newStatus = !det.hero_id.empty()
                                ? "in_game"
                                : (det.strange_exchange_detected ? "in_exchange" : "in_menu");

    // Auto-sync 64-node Strange Exchange tree from live screen!
    // Instant sync when buying new upgrades; NEVER shrink on a single transition frame (requires 3-4 stable ticks!).
    bool syncExchangeNow = false;
    std::vector<std::string> exchangeTarget;
    if (det.strange_exchange_detected) {
        std::set<std::string> detSet(det.detected_unlocked_nodes.begin(), det.detected_unlocked_nodes.end());
        auto curVec = meta_store_.GetUnlocked();
        std::set<std::string> curSet(curVec.begin(), curVec.end());
        if (detSet != curSet) {
            bool isSuperset = std::includes(detSet.begin(), detSet.end(), curSet.begin(), curSet.end());
            std::lock_guard<std::mutex> lk(liveMu_);
            if (isSuperset || curSet.empty()) {
                pending_exchange_shrink_.clear();
                pending_exchange_shrink_ticks_ = 0;
                syncExchangeNow = true;
                exchangeTarget.assign(detSet.begin(), detSet.end());
            } else {
                std::vector<std::string> cand(detSet.begin(), detSet.end());
                int needTicks = (cand.empty() && curSet.size() >= 3) ? 4 : 3;
                if (cand == pending_exchange_shrink_) {
                    pending_exchange_shrink_ticks_++;
                    if (pending_exchange_shrink_ticks_ >= needTicks) {
                        pending_exchange_shrink_.clear();
                        pending_exchange_shrink_ticks_ = 0;
                        syncExchangeNow = true;
                        exchangeTarget = std::move(cand);
                    }
                } else {
                    pending_exchange_shrink_ = std::move(cand);
                    pending_exchange_shrink_ticks_ = 1;
                }
            }
        } else {
            std::lock_guard<std::mutex> lk(liveMu_);
            pending_exchange_shrink_.clear();
            pending_exchange_shrink_ticks_ = 0;
        }
    }

    if (syncExchangeNow) {
        SetMetaUnlocked(exchangeTarget);
        LogInfo("Auto-synced Strange Exchange tree from Dota 2 screen: " + std::to_string(exchangeTarget.size()) + "/64 nodes");
    }

    {
        std::lock_guard<std::mutex> lk(liveMu_);
        prevStatus = dota_status_;
        last_live_img_ = std::move(frame);
        exchange_has_unspent_ = det.strange_exchange_detected ? det.strange_exchange_has_unspent : false;
        if (!det.strange_exchange_detected) {
            pending_exchange_shrink_.clear();
            pending_exchange_shrink_ticks_ = 0;
        }

        if (det.screen_type == "gameplay") {
            std::vector<std::string> debounced;
            for (const auto& s : det.owned_souvenir_ids) if (prev_live_souvs_.count(s)) debounced.push_back(s);
            det.owned_souvenir_ids = std::move(debounced);
        }
        prev_live_souvs_ = std::move(rawSouvs);

        std::string msig = ModalSignature(det);
        std::string fsig = FullSignature(newStatus, det);
        if (fsig == last_live_sig_ && newStatus == dota_status_ && !syncExchangeNow) return;

        auto bar = last_modal_sig_.find('|');
        prevModalType = (bar != std::string::npos) ? last_modal_sig_.substr(0, bar) : "";
        preserveAi = (!ai_pinned_sig_.empty() && msig == ai_pinned_sig_);
        if (!preserveAi) ai_pinned_sig_.clear();

        dota_status_ = newStatus;
        last_live_sig_ = std::move(fsig);
        last_modal_sig_ = std::move(msig);
        tickNo = ++live_tick_count_;
    }

    // Preserve active match run_state while user peeks at Strange Exchange ("ВЕРНУТЬСЯ В ИГРУ")!
    // Auto-reset stale previous-match souvenirs/build when entering a fresh match from menu/exchange!
    if (!det.strange_exchange_detected) {
        int skSum = 0;
        for (int lv : det.skill_levels) skSum += lv;
        auto st = run_store_.Snapshot();
        bool enteringFreshMatch = (prevStatus == "in_menu" || prevStatus == "in_exchange" || prevStatus == "waiting_dota") &&
                                  newStatus == "in_game" &&
                                  (det.inventory_ids.size() <= 1 || skSum <= 3) &&
                                  (st["inventory"].size() >= 3 || st["owned_souvenirs"].size() >= 2);
        if (enteringFreshMatch) {
            st = run_store_.ResetRun(false);
        }
        auto res = BuildLocalAdvice(det, db_, st, "live" + std::to_string(tickNo), "dota2_live", 1280, 788, false, set.LangEnum(),
                                    meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType());
        run_store_.RecordScan(res, set.auto_sync_inventory, true, preserveAi, enteringFreshMatch);
    }

    bool modalOpened = (det.screen_type == "shop" || det.screen_type == "souvenir_choice" ||
                        det.screen_type == "augment_choice" || det.screen_type == "event_choice") &&
                       det.screen_type != prevModalType;
    auto env = StateEnvelope();
    env["scan"] = env["state"]["last_scan"];
    env["modal_opened"] = modalOpened;
    if (det.strange_exchange_detected) env["meta_tree"] = GetMetaTreeJson();
    BroadcastWs("live_update", env);
    NotifyUi();
}

json AppCore::RunManualScan(const std::string& trigger, const std::string& userNote,
                            const std::vector<uint8_t>* uploadedBytes, const std::string& engineOverride, std::string& outErr) {
    auto set = GetSettings();
    Lang lang = set.LangEnum();
    if (!db_ready_.load()) { outErr = Tr(lang, "База ещё загружается...", "Database is still loading...", "数据库仍在加载中...", "資料庫仍在載入中..."); return nullptr; }
    std::unique_lock<std::mutex> lk(scanMu_, std::try_to_lock);
    if (!lk.owns_lock()) { outErr = Tr(lang, "Скан уже выполняется, подожди пару секунд.", "A scan is already running, please wait.", "正在扫描中，请稍候。", "正在掃描中，請稍候。"); return nullptr; }

    scanning_.store(true);
    std::string scanId = RandomHex(6);
    std::string eff = ToLowerAscii(Trim(engineOverride.empty() ? set.scan_engine : engineOverride));
    if (eff != "local" && eff != "ai" && eff != "hybrid") eff = "hybrid";
    BroadcastWs("scan_started", {{"scan_id", scanId}, {"trigger", trigger}, {"engine", eff}});

    json outEnv = nullptr;
    try {
        CaptureFrame cap;
        if (uploadedBytes && !uploadedBytes->empty()) {
            if (!DecodeImageMemory(uploadedBytes->data(), uploadedBytes->size(), cap.img, false)) {
                outErr = Tr(lang, "Не удалось декодировать загруженное изображение.", "Failed to decode uploaded image.", "无法解码上传的图片。", "無法解碼上傳的圖片。");
                scanning_.store(false);
                BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
                return nullptr;
            }
            if (set.smart_crop) cap.img = CompactUltrawideDota(cap.img);
            cap.source = "uploaded_image";
        } else {
            if (!CaptureScreen(set.capture_mode, set.smart_crop, cap)) {
                outErr = Tr(lang, "Не удалось снять скриншот экрана Windows.", "Failed to capture Windows screen.", "无法截取 Windows 屏幕画面。", "無法擷取 Windows 螢幕畫面。");
                scanning_.store(false);
                BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
                return nullptr;
            }
        }

        std::vector<uint8_t> jpegBytes;
        bool saved = SaveScanJpeg(cap.img, scanId, jpegBytes);
        auto det = vision_.Analyze(cap.img, db_, false);
        json metaPayload = nullptr;
        if (det.strange_exchange_detected) {
            metaPayload = SetMetaUnlocked(det.detected_unlocked_nodes);
            std::lock_guard<std::mutex> lk(liveMu_);
            exchange_has_unspent_ = det.strange_exchange_has_unspent;
        }
        auto st = run_store_.Snapshot();
        json res;
        bool escalate = (eff == "ai") || (eff == "hybrid" && !Trim(set.openai_api_key).empty() && (det.needs_ai_fallback || !Trim(userNote).empty()));
        if (escalate) {
            if (!AnalyzeScreenshotWithAi(jpegBytes, cap.img.w, cap.img.h, db_, st, set, scanId, userNote, res, outErr)) {
                if (eff == "ai") {
                    scanning_.store(false);
                    BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
                    return nullptr;
                }
                res = BuildLocalAdvice(det, db_, st, scanId, cap.source, cap.img.w, cap.img.h, saved, lang,
                                       meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType());
            }
        } else {
            res = BuildLocalAdvice(det, db_, st, scanId, cap.source, cap.img.w, cap.img.h, saved, lang,
                                   meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType());
        }

        if (!det.strange_exchange_detected) {
            run_store_.RecordScan(res, set.auto_sync_inventory, false, false);
        }
        outEnv = StateEnvelope();
        outEnv["scan"] = res;
        if (!metaPayload.is_null()) outEnv["meta_tree"] = metaPayload;
        BroadcastWs("scan_result", outEnv);
        NotifyUi();
    } catch (const std::exception& e) {
        outErr = e.what();
        BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
    }
    scanning_.store(false);
    return outEnv;
}

json AppCore::AskAiWithFullContext(const std::string& userNote, std::string& outErr) {
    auto set = GetSettings();
    Lang lang = set.LangEnum();
    if (Trim(set.openai_api_key).empty()) { outErr = Tr(lang, "Не задан OpenAI API ключ в настройках.", "OpenAI API key is not configured in settings.", "未在设置中填写 OpenAI API Key。", "未在設定中填寫 OpenAI API Key。"); return nullptr; }
    std::unique_lock<std::mutex> lk(scanMu_, std::try_to_lock);
    if (!lk.owns_lock()) { outErr = Tr(lang, "ИИ уже думает, подожди пару секунд.", "AI is already analyzing, please wait.", "AI 正在分析中，请稍候。", "AI 正在分析中，請稍候。"); return nullptr; }

    scanning_.store(true);
    std::string scanId = RandomHex(6);
    BroadcastWs("scan_started", {{"scan_id", scanId}, {"trigger", "ask_ai"}, {"engine", "ai"}});

    RgbaImage img;
    if (!CaptureDotaFrame(img, set.smart_crop)) {
        std::lock_guard<std::mutex> ll(liveMu_);
        img = last_live_img_;
    }
    if (img.empty()) {
        CaptureFrame cf;
        if (CaptureScreen(set.capture_mode, set.smart_crop, cf)) img = std::move(cf.img);
    }
    if (img.empty()) {
        outErr = Tr(lang, "Не удалось получить кадр Dota 2 для ИИ.", "Could not capture a Dota 2 frame for AI.", "无法获取供 AI 分析的 Dota 2 画面。", "無法取得供 AI 分析的 Dota 2 畫面。");
        scanning_.store(false);
        BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
        return nullptr;
    }

    std::vector<uint8_t> jpegBytes;
    SaveScanJpeg(img, "", jpegBytes);
    auto det = vision_.Analyze(img, db_, false);
    if (det.strange_exchange_detected) {
        SetMetaUnlocked(det.detected_unlocked_nodes);
    }
    auto st = run_store_.Snapshot();
    auto preview = BuildLocalAdvice(det, db_, st, scanId, "dota2_live", img.w, img.h, false, lang,
                                    meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType());
    std::string ctxNote = userNote;
    if (!ctxNote.empty()) ctxNote += "\n";
    ctxNote += std::string(Tr(lang, "Текущий локальный алгоритм советует: ", "Current local heuristic recommends: ", "当前本地引擎建议：", "目前本地引擎建議：")) + preview.value("headline", "");

    {
        std::lock_guard<std::mutex> ll(liveMu_);
        ai_pinned_sig_ = ModalSignature(det);
    }

    json res;
    if (!AnalyzeScreenshotWithAi(jpegBytes, img.w, img.h, db_, st, set, scanId, ctxNote, res, outErr)) {
        scanning_.store(false);
        BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
        return nullptr;
    }

    // Attach draft + skill + target build from local preview so phone HUD stays complete!
    res["draft_analysis"] = preview["draft_analysis"];
    res["skill_advice"] = preview["skill_advice"];
    res["target_build"] = preview["target_build"];
    res["detected_hero_id"] = preview["detected_hero_id"];
    res["detected_inventory_ids"] = preview["detected_inventory_ids"];
    res["detected_gold"] = preview["detected_gold"];
    res["detected_lives"] = preview["detected_lives"];

    run_store_.RecordScan(res, set.auto_sync_inventory, false, false);
    auto env = StateEnvelope();
    env["scan"] = res;
    scanning_.store(false);
    BroadcastWs("scan_result", env);
    NotifyUi();
    return env;
}

void AppCore::TriggerHotkeyScan() {
    std::thread([this]() {
        std::string err;
        RunManualScan("hotkey", "", nullptr, "", err);
    }).detach();
}

// --- Winsock2 HTTP/1.1 & WebSocket Client Handler ---

void AppCore::HandleClientSocket(uintptr_t rawSock) {
    SOCKET s = (SOCKET)rawSock;
    std::string req;
    char buf[8192];
    size_t hdrEnd = std::string::npos;
    while (req.size() < 262144) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) { closesocket(s); return; }
        req.append(buf, (size_t)n);
        hdrEnd = req.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) break;
    }
    if (hdrEnd == std::string::npos) { closesocket(s); return; }

    size_t firstLineEnd = req.find("\r\n");
    std::string reqLine = req.substr(0, firstLineEnd);
    std::istringstream rl(reqLine);
    std::string method, target, ver;
    rl >> method >> target >> ver;

    std::map<std::string, std::string> headers;
    size_t pos = firstLineEnd + 2;
    while (pos < hdrEnd) {
        size_t le = req.find("\r\n", pos);
        if (le == std::string::npos || le > hdrEnd) le = hdrEnd;
        size_t col = req.find(':', pos);
        if (col != std::string::npos && col < le) {
            std::string k = ToLowerAscii(Trim(req.substr(pos, col - pos)));
            std::string v = Trim(req.substr(col + 1, le - col - 1));
            headers[k] = v;
        }
        pos = le + 2;
    }

    // Check WebSocket upgrade
    if (headers.count("upgrade") && ToLowerAscii(headers["upgrade"]) == "websocket" && headers.count("sec-websocket-key")) {
        HandleWebSocket(rawSock, headers["sec-websocket-key"]);
        return;
    }

    size_t contentLen = 0;
    if (headers.count("content-length")) {
        try { contentLen = (size_t)std::stoull(headers["content-length"]); } catch (...) {}
    }
    std::string body = req.substr(hdrEnd + 4);
    if (contentLen > 20u << 20) {
        SendErrorJson(s, 413, "Payload too large");
        closesocket(s);
        return;
    }
    while (body.size() < contentLen) {
        int n = recv(s, buf, (int)std::min<size_t>(sizeof(buf), contentLen - body.size()), 0);
        if (n <= 0) break;
        body.append(buf, (size_t)n);
    }

    try {
        HandleHttp(rawSock, method, target, headers, body);
    } catch (const std::exception& e) {
        LogError(std::string("HTTP handler exception: ") + e.what());
        SendErrorJson(s, 500, e.what());
    } catch (...) {
        SendErrorJson(s, 500, "Internal error");
    }
    closesocket(s);
}

void AppCore::HandleWebSocket(uintptr_t rawSock, const std::string& wsKey) {
    SOCKET s = (SOCKET)rawSock;
    std::string acceptSrc = wsKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::string sha = Sha1Raw((const uint8_t*)acceptSrc.data(), acceptSrc.size());
    std::string acceptKey = Base64Encode((const uint8_t*)sha.data(), sha.size());

    std::string resp =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";
    if (!SendAll(s, resp.data(), resp.size())) { closesocket(s); return; }

    DWORD tv = 60000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));

    {
        std::lock_guard<std::mutex> lk(wsMu_);
        ws_clients_.push_back(rawSock);
    }
    NotifyUi();

    // Send initial connected envelope immediately
    std::string hello = json({{"event", "connected"}, {"data", StateEnvelope()}}).dump();
    SendWsFrame(s, hello, 0x1);

    // Read incoming client frames (mostly ping JSON or WS ping/close)
    uint8_t hdr[2];
    while (running_.load()) {
        int r = recv(s, (char*)hdr, 2, MSG_WAITALL);
        if (r != 2) break;
        uint8_t op = hdr[0] & 0x0f;
        bool masked = (hdr[1] & 0x80) != 0;
        uint64_t plen = hdr[1] & 0x7f;
        if (plen == 126) {
            uint8_t ext[2];
            if (recv(s, (char*)ext, 2, MSG_WAITALL) != 2) break;
            plen = ((uint64_t)ext[0] << 8) | ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (recv(s, (char*)ext, 8, MSG_WAITALL) != 8) break;
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | ext[i];
        }
        if (plen > 65536) break;
        uint8_t maskKey[4]{};
        if (masked && recv(s, (char*)maskKey, 4, MSG_WAITALL) != 4) break;
        std::string payload((size_t)plen, '\0');
        if (plen > 0 && recv(s, payload.data(), (int)plen, MSG_WAITALL) != (int)plen) break;
        if (masked) for (size_t i = 0; i < payload.size(); i++) payload[i] ^= (char)maskKey[i & 3];

        if (op == 0x8) break;  // Close
        if (op == 0x9) { SendWsFrame(s, payload, 0xA); continue; }  // Pong
        if (op == 0x1 && payload.find("\"ping\"") != std::string::npos) {
            SendWsFrame(s, "{\"event\":\"pong\",\"data\":{}}", 0x1);
        }
    }

    {
        std::lock_guard<std::mutex> lk(wsMu_);
        ws_clients_.erase(std::remove(ws_clients_.begin(), ws_clients_.end(), rawSock), ws_clients_.end());
    }
    closesocket(s);
    NotifyUi();
}

void AppCore::HandleHttp(uintptr_t rawSock, const std::string& method, const std::string& rawTarget,
                         const std::map<std::string, std::string>& headers, const std::string& body) {
    SOCKET s = (SOCKET)rawSock;
    std::string path = rawTarget;
    std::string qs;
    auto qpos = rawTarget.find('?');
    if (qpos != std::string::npos) {
        path = rawTarget.substr(0, qpos);
        qs = rawTarget.substr(qpos + 1);
    }
    auto query = ParseQueryString(qs);

    if (method == "OPTIONS") {
        SendHttpResponse(s, 204, "No Content", "text/plain", "", 0,
                         "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\nAccess-Control-Allow-Headers: Content-Type\r\n");
        return;
    }

    auto parseBodyJson = [&]() -> json {
        if (Trim(body).empty()) return json::object();
        try { return json::parse(body); } catch (...) { return json::object(); }
    };

    // --- API Routes ---
    if (method == "GET" && path == "/api/health") {
        auto set = GetSettings();
        SendJson(s, 200, {
            {"ok", true},
            {"version", kAppVersion},
            {"engine", "native-cpp"},
            {"db_ready", db_ready_.load()},
            {"vision_ready", vision_.Ready()},
            {"db_counts", db_ready_.load() ? db_.Meta().value("counts", json::object()) : json::object()},
            {"hotkey", {{"hotkey", set.hotkey}, {"active", true}}},
            {"ws_clients", WsClientCount()},
            {"openai_ready", !Trim(set.openai_api_key).empty()},
        });
        return;
    }

    if (method == "GET" && path == "/api/bootstrap") {
        auto set = GetSettings();
        Lang lang = set.LangEnum();
        json heroesList = json::array();
        if (db_ready_.load()) {
            struct HR { std::string sortKey; json obj; };
            std::vector<HR> rows;
            for (auto it = db_.Heroes().begin(); it != db_.Heroes().end(); ++it) {
                const auto& h = it.value();
                std::string locNm = PickLoc(h, "name", lang, it.key());
                rows.push_back({locNm, {
                    {"id", it.key()},
                    {"name", locNm},
                    {"name_ru", h.value("name_ru", it.key())},
                    {"name_en", h.value("name_en", it.key())},
                    {"name_zh_cn", h.value("name_zh_cn", it.key())},
                    {"name_zh_tw", h.value("name_zh_tw", it.key())},
                    {"attribute", h.value("attribute", "all")},
                    {"cdn_image", h.contains("cdn_image") ? h["cdn_image"] : json(nullptr)},
                    {"antiques_count", (int)h.value("pool_antiques", json::array()).size()},
                    {"items_count", (int)h.value("pool_items", json::array()).size()},
                    {"souvenirs_count", (int)(h.value("pool_souvenirs", json::array()).size() + h.value("pool_flex_souvenirs", json::array()).size())},
                }});
            }
            std::sort(rows.begin(), rows.end(), [](const HR& a, const HR& b) { return a.sortKey < b.sortKey; });
            for (auto& r : rows) heroesList.push_back(std::move(r.obj));
        }
        json addrs = json::array();
        for (const auto& a : GetLanAddressesCached(false))
            addrs.push_back({{"label", a.label}, {"ip", a.ip}, {"url", a.url}, {"kind", a.kind}});
        json resp = StateEnvelope();
        resp["meta"] = db_ready_.load() ? db_.Meta() : json::object();
        resp["heroes"] = heroesList;
        resp["settings"] = set.PublicJson();
        resp["hotkey"] = {{"hotkey", set.hotkey}, {"active", true}};
        resp["addresses"] = addrs;
        SendJson(s, 200, resp);
        return;
    }

    if (method == "GET" && path.rfind("/api/hero/", 0) == 0) {
        std::string hid = UrlDecode(path.substr(10));
        auto det = db_.BuildHeroDetailJson(hid, GetLang());
        if (det.is_null()) SendErrorJson(s, 404, "Hero not found");
        else SendJson(s, 200, det);
        return;
    }

    if (method == "GET" && path.rfind("/api/item/", 0) == 0) {
        std::string iid = UrlDecode(path.substr(10));
        auto st = run_store_.Snapshot();
        std::vector<std::string> inv;
        for (const auto& x : st.value("inventory", json::array())) if (x.is_string()) inv.push_back(x.get<std::string>());
        auto tree = db_.GetItemTree(iid, inv, st.value("hero_id", ""), GetLang());
        if (tree.is_null()) SendErrorJson(s, 404, "Item not found");
        else SendJson(s, 200, tree);
        return;
    }

    if (method == "GET" && path == "/api/catalog/items") {
        bool antOnly = query.count("antiques_only") && (query["antiques_only"] == "true" || query["antiques_only"] == "1");
        SendJson(s, 200, db_.BuildCatalogItems(query.count("q") ? query["q"] : "", antOnly, GetLang()));
        return;
    }

    if (method == "GET" && path == "/api/catalog/tarots") {
        json arr = json::array();
        for (auto it = db_.Tarots().begin(); it != db_.Tarots().end(); ++it) arr.push_back(it.value());
        SendJson(s, 200, arr);
        return;
    }

    if (method == "POST" && path == "/api/state") {
        auto patch = parseBodyJson();
        run_store_.Update(patch);
        if (db_ready_.load() && !patch.contains("target_build") &&
            (patch.contains("hero_id") || patch.contains("owned_souvenirs") ||
             patch.contains("allies") || patch.contains("banned_items"))) {
            auto st = run_store_.Snapshot();
            if (!st.value("hero_id", "").empty()) {
                st["target_build"] = json::array();
                LocalDetection emptyDet;
                emptyDet.screen_type = "unknown";
                auto adv = BuildLocalAdvice(emptyDet, db_, st, "", "manual", 0, 0, false, GetLang(),
                                            meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType());
                if (adv.contains("target_build") && adv["target_build"].is_array() && !adv["target_build"].empty()) {
                    run_store_.Update({{"target_build", adv["target_build"]}});
                }
            }
        }
        auto env = StateEnvelope();
        BroadcastWs("state_updated", env);
        if (patch.contains("hero_id") && db_ready_.load() && meta_store_.GetSelectedHero().empty()) {
            BroadcastWs("meta_updated", GetMetaTreeJson());
            NotifyUi();
        }
        SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/state/apply-strategy") {
        run_store_.Update(parseBodyJson());
        auto env = StateEnvelope();
        BroadcastWs("state_updated", env);
        SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/state/reset") {
        auto j = parseBodyJson();
        run_store_.ResetRun(j.value("keep_hero", false));
        auto env = StateEnvelope();
        BroadcastWs("state_updated", env);
        SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/live/toggle") {
        auto j = parseBodyJson();
        if (j.contains("paused") && j["paused"].is_boolean()) live_paused_.store(j["paused"].get<bool>());
        else live_paused_.store(!live_paused_.load());
        auto env = StateEnvelope();
        env["modal_opened"] = false;
        BroadcastWs("live_update", env);
        NotifyUi();
        SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/scan") {
        auto j = parseBodyJson();
        std::string err;
        auto env = RunManualScan("button", j.value("user_note", ""), nullptr, j.value("engine", ""), err);
        if (env.is_null()) SendErrorJson(s, 400, err);
        else SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/scan/ask-ai") {
        auto j = parseBodyJson();
        std::string err;
        auto env = AskAiWithFullContext(j.value("user_note", ""), err);
        if (env.is_null()) SendErrorJson(s, 400, err);
        else SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/scan/upload") {
        std::vector<uint8_t> fbytes;
        std::string note, eng;
        std::string ct = headers.count("content-type") ? headers.at("content-type") : "";
        if (!ExtractMultipart(ct, body, fbytes, note, eng)) {
            Lang lang = GetLang();
            SendErrorJson(s, 400, Tr(lang, "Пустой файл изображения", "Empty image file", "图片文件为空", "圖片檔案為空"));
            return;
        }
        std::string err;
        auto env = RunManualScan("upload", note, &fbytes, eng, err);
        if (env.is_null()) SendErrorJson(s, 400, err);
        else SendJson(s, 200, env);
        return;
    }

    if (method == "GET" && path == "/api/settings") {
        auto set = GetSettings();
        json addrs = json::array();
        for (const auto& a : GetLanAddressesCached(false))
            addrs.push_back({{"label", a.label}, {"ip", a.ip}, {"url", a.url}, {"kind", a.kind}});
        SendJson(s, 200, {{"settings", set.PublicJson()}, {"hotkey", {{"hotkey", set.hotkey}, {"active", true}}}, {"addresses", addrs}});
        return;
    }

    if (method == "POST" && path == "/api/settings") {
        UpdateSettings(parseBodyJson());
        auto set = GetSettings();
        SendJson(s, 200, {{"settings", set.PublicJson()}, {"hotkey", {{"hotkey", set.hotkey}, {"active", true}}}});
        return;
    }

    if (method == "GET" && path == "/api/meta/tree") {
        SendJson(s, 200, GetMetaTreeJson());
        return;
    }

    if (method == "POST" && path == "/api/meta/progress") {
        auto j = parseBodyJson();
        std::vector<std::string> ids;
        if (j.contains("unlocked_nodes") && j["unlocked_nodes"].is_array())
            for (const auto& x : j["unlocked_nodes"]) if (x.is_string()) ids.push_back(x.get<std::string>());
        SendJson(s, 200, SetMetaUnlocked(ids));
        return;
    }

    if (method == "POST" && path == "/api/meta/profile") {
        auto j = parseBodyJson();
        std::string hid = j.contains("hero_id") && j["hero_id"].is_string()
                              ? j["hero_id"].get<std::string>()
                              : meta_store_.GetSelectedHero();
        std::string btype = j.contains("build_type") && j["build_type"].is_string()
                                ? j["build_type"].get<std::string>()
                                : meta_store_.GetSelectedBuildType();
        SendJson(s, 200, SetMetaProfile(hid, btype));
        return;
    }

    if (method == "GET" && path == "/api/desktop/status") {
        bool refresh = query.count("refresh") && (query["refresh"] == "1" || query["refresh"] == "true");
        auto set = GetSettings();
        auto ps = GetPortStatusCached(refresh);
        auto res = GetResourceStats();
        json addrs = json::array();
        for (const auto& a : GetLanAddressesCached(refresh))
            addrs.push_back({{"label", a.label}, {"ip", a.ip}, {"url", a.url}, {"kind", a.kind}});
        auto ui = GetUpdateInfo();
        SendJson(s, 200, {
            {"version", kAppVersion},
            {"repo", kGithubRepo},
            {"live", {{"status", GetDotaStatus()}, {"enabled", set.live_watch}, {"paused", live_paused_.load()}, {"interval_sec", set.live_interval_sec}}},
            {"hero_name", GetHeroName()},
            {"ws_clients", WsClientCount()},
            {"port_status", {{"port", ps.port}, {"open", ps.open}, {"rule_name", ps.rule_name}, {"status", ps.status_text}, {"detail", ps.detail_text}, {"status_ru", ps.status_text}, {"detail_ru", ps.detail_text}}},
            {"addresses", addrs},
            {"autostart", GetAutostart()},
            {"resources", {{"cpu_pct", res.cpu_pct}, {"ram_mb", res.ram_mb}, {"uptime_sec", res.uptime_sec}}},
            {"settings", set.PublicJson()},
            {"db_meta", db_ready_.load() ? db_.Meta() : json::object()},
            {"update_info", ui.checked ? ui.ToJson() : json(nullptr)},
        });
        return;
    }

    if (method == "POST" && path == "/api/desktop/port/open") {
        auto ps = OpenPortUac();
        SendJson(s, 200, {{"port", ps.port}, {"open", ps.open}, {"rule_name", ps.rule_name},
                          {"status", ps.status_text}, {"detail", ps.detail_text},
                          {"status_ru", ps.status_text}, {"detail_ru", ps.detail_text},
                          {"error", ps.error.empty() ? json(nullptr) : json(ps.error)}});
        return;
    }

    if (method == "POST" && path == "/api/desktop/autostart") {
        auto j = parseBodyJson();
        bool en = SetAutostart(j.value("enabled", false));
        NotifyUi();
        SendJson(s, 200, {{"enabled", en}});
        return;
    }

    if (method == "POST" && path == "/api/desktop/show") {
        if (on_show_window) on_show_window();
        SendJson(s, 200, {{"ok", true}});
        return;
    }

    if (method == "POST" && path == "/api/desktop/quit") {
        if (on_quit_app) on_quit_app();
        SendJson(s, 200, {{"ok", true}});
        return;
    }

    if (method == "GET" && path == "/api/update/check") {
        SendJson(s, 200, CheckUpdatesNow().ToJson());
        return;
    }

    if (method == "POST" && path == "/api/update/install") {
        auto j = parseBodyJson();
        std::string err;
        if (!InstallUpdateNow(j.value("download_url", ""), j.value("asset_name", "DotaHelperSetup.exe"), err))
            SendErrorJson(s, 400, err);
        else
            SendJson(s, 200, {{"ok", true}});
        return;
    }

    if (method == "GET" && path == "/api/qr.svg") {
        std::string u = query.count("url") ? query["url"] : ("http://127.0.0.1:" + std::to_string(GetSettings().port));
        std::string svg = GenerateQrSvg(u);
        SendHttpResponse(s, 200, "OK", "image/svg+xml", svg.data(), svg.size());
        return;
    }

    // --- Static Files: /icons/*, /scans/*, and Phone PWA web/* ---
    if (method == "GET" && path.rfind("/icons/", 0) == 0) {
        std::string rel = UrlDecode(path.substr(7));
        if (rel.find("..") != std::string::npos) { SendErrorJson(s, 400, "Bad path"); return; }
        std::vector<uint8_t> bytes;
        auto p = IconsDir() / Utf8ToWide(rel);
        if (!ReadFileBytes(p, bytes)) p = BundleDir() / "data" / "icons" / Utf8ToWide(rel);
        if (!bytes.empty() || ReadFileBytes(p, bytes)) {
            SendHttpResponse(s, 200, "OK", "image/png", bytes.data(), bytes.size(), "Cache-Control: public, max-age=86400\r\n");
            return;
        }
        SendErrorJson(s, 404, "Icon not found");
        return;
    }

    if (method == "GET" && path.rfind("/scans/", 0) == 0) {
        std::string fn = UrlDecode(path.substr(7));
        if (fn.find("..") != std::string::npos || fn.find('/') != std::string::npos || fn.find('\\') != std::string::npos) {
            SendErrorJson(s, 400, "Bad path");
            return;
        }
        std::vector<uint8_t> bytes;
        if (ReadFileBytes(ScansDir() / Utf8ToWide(fn), bytes)) {
            SendHttpResponse(s, 200, "OK", "image/jpeg", bytes.data(), bytes.size());
            return;
        }
        SendErrorJson(s, 404, "Not found");
        return;
    }

    if (method == "GET") {
        std::string rel = (path == "/" || path.empty()) ? "index.html" : UrlDecode(path.substr(1));
        if (rel.find("..") != std::string::npos) { SendErrorJson(s, 400, "Bad path"); return; }
        auto fp = WebDir() / Utf8ToWide(rel);
        std::vector<uint8_t> bytes;
        if (ReadFileBytes(fp, bytes)) {
            SendHttpResponse(s, 200, "OK", ContentTypeForExt(WideToUtf8(fp.extension().wstring())), bytes.data(), bytes.size());
            return;
        }
    }

    SendErrorJson(s, 404, "Not found");
}

}  // namespace dh
