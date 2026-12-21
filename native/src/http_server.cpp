#include "http_server.h"
#include "advisor.h"
#include "capture.h"
#include "hud_access.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <sstream>
#include <charconv>
#include <string_view>

namespace dh {

namespace {
struct ScanFlag {
    std::atomic<bool>& flag;
    ~ScanFlag() { flag.store(false); }
};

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
                      const void* body, size_t len, const std::string& extraHdrs = "",
                      std::string_view hudAuthority = {}) {
    std::ostringstream hdr;
    hdr << "HTTP/1.1 " << code << " " << statusText << "\r\n";
    if (code != 204) {
        hdr << "Content-Type: " << contentType << "\r\n"
            << "Content-Length: " << len << "\r\n";
    }
    hdr << "Content-Security-Policy: default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' https: data:; connect-src 'self'";
    // Older WebKit does not match an HTTP document's 'self' to its ws:// endpoint.
    // Only the HUD document supplies the socket-validated Host, including its port.
    if (!hudAuthority.empty()) hdr << " ws://" << hudAuthority << "/ws";
    hdr << "; frame-ancestors 'none'; object-src 'none'\r\n"
        << "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nCache-Control: no-store\r\n"
        << "Connection: close\r\n"
        << extraHdrs
        << "\r\n";
    std::string h = hdr.str();
    SendAll(s, h.data(), h.size());
    if (code != 204 && len > 0 && body) SendAll(s, body, len);
}

const char* HttpReasonPhrase(int code) {
    switch (code) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default: return "Error";
    }
}

void SendJson(SOCKET s, int code, const json& j) {
    std::string body = j.dump(-1, ' ', false, json::error_handler_t::replace);
    SendHttpResponse(s, code, HttpReasonPhrase(code),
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
    std::string lowerCt = ToLowerAscii(contentType);
    auto bp = lowerCt.find("boundary=");
    if (bp == std::string::npos) return false;
    std::string boundary = Trim(contentType.substr(bp + 9));
    if (!boundary.empty() && boundary.front() == '"') {
        auto endQ = boundary.find('"', 1);
        boundary = (endQ != std::string::npos) ? boundary.substr(1, endQ - 1) : boundary.substr(1);
    } else {
        auto semi = boundary.find(';');
        if (semi != std::string::npos) boundary = Trim(boundary.substr(0, semi));
    }
    if (boundary.empty()) return false;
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
    collection_store_.Load();
    history_store_.Load();
}

AppCore::~AppCore() { Stop(); }

void AppCore::NotifyUi() {
    if (on_ui_changed) on_ui_changed();
}

Settings AppCore::GetSettings() const {
    std::lock_guard<std::mutex> lk(settingsMu_);
    return settings_;
}

json AppCore::HotkeyStatus() const {
    std::lock_guard lock(settingsMu_);
    bool active = hotkeyActive_ && registeredHotkey_ == settings_.hotkey;
    bool pending = hotkeyPending_ && registeredHotkey_ != settings_.hotkey;
    return {
        {"hotkey", settings_.hotkey},
        {"active", active},
        {"pending", pending},
        {"error", (active || pending) ? "" : "Hotkey unavailable or not registered"},
    };
}
void AppCore::SetHotkeyStatus(const std::string& spec, bool active) {
    {
        std::lock_guard lock(settingsMu_);
        registeredHotkey_ = spec;
        hotkeyActive_ = active;
        hotkeyPending_ = false;
    }
    BroadcastWs("settings_updated", {{"settings", GetSettings().PublicJson()}, {"hotkey", HotkeyStatus()}});
}
void AppCore::UpdateSettings(const json& patch) {
    Settings s;
    bool langChanged = false;
    bool liveWatchChanged = false;
    bool recChanged = false;
    bool mbTrackerChanged = false;
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        Settings next = settings_;
        std::string prevLang = next.language;
        std::string prevHotkey = next.hotkey;
        bool prevLiveWatch = next.live_watch;
        bool prevRec = next.dev_record_dota_video;
        bool prevMbTracker = next.mystery_box_tracker;
        if (patch.contains("openai_api_key") && patch["openai_api_key"].is_string()) {
            std::string k = patch["openai_api_key"].get<std::string>();
            if (k == "__CLEAR__" || !Trim(k).empty()) {
                next.unreadable_key_blob.clear();
                next.openai_api_key = k == "__CLEAR__" ? "" : Trim(k);
            }
        }
        auto ss = [&](const char* key, std::string& dst) {
            if (patch.contains(key) && patch[key].is_string()) dst = patch[key].get<std::string>();
        };
        auto sb = [&](const char* key, bool& dst) {
            if (patch.contains(key) && patch[key].is_boolean()) dst = patch[key].get<bool>();
        };
        ss("openai_model", next.openai_model);
        ss("reasoning_effort", next.reasoning_effort);
        ss("scan_engine", next.scan_engine);
        ss("openai_proxy", next.openai_proxy);
        ss("hotkey", next.hotkey);
        ss("dota_path", next.dota_path);
        ss("capture_mode", next.capture_mode);
        if (patch.contains("language") && patch["language"].is_string()) {
            next.language = LangCode(ParseLang(patch["language"].get<std::string>()));
        }
        sb("smart_crop", next.smart_crop);
        sb("auto_sync_inventory", next.auto_sync_inventory);
        sb("live_watch", next.live_watch);
        sb("start_minimized", next.start_minimized);
        sb("auto_check_updates", next.auto_check_updates);
        sb("dev_record_dota_video", next.dev_record_dota_video);
        sb("mystery_box_tracker", next.mystery_box_tracker);
        sb("mystery_box_overlay", next.mystery_box_overlay);
        sb("advisor_overlay", next.advisor_overlay);
        if (patch.contains("live_interval_sec") && patch["live_interval_sec"].is_number())
            next.live_interval_sec = std::clamp(patch["live_interval_sec"].get<double>(), 0.5, 5.0);
        next.language = LangCode(ParseLang(next.language));
        langChanged = (next.language != prevLang);
        liveWatchChanged = (next.live_watch != prevLiveWatch);
        recChanged = (next.dev_record_dota_video != prevRec);
        mbTrackerChanged = (next.mystery_box_tracker != prevMbTracker);
        if (next.hotkey != prevHotkey && on_ui_changed) {
            hotkeyPending_ = true;
        }
        if (has_port_override_) {
            Settings toSave = next;
            toSave.port = persisted_port_;
            toSave.Save();
        } else {
            next.Save();
        }
        settings_ = std::move(next);
        s = settings_;
    }
    if (recChanged) {
        recorder_.SetEnabled(s.dev_record_dota_video);
    }
    if (liveWatchChanged && !s.live_watch) {
        ClearAdvisorOverlay();
        mystery_box_.ForceClear();
        sideshow_assist_.ForceClear();
    }
    if (mbTrackerChanged) {
        mystery_box_.SetEnabled(s.mystery_box_tracker);
        sideshow_assist_.SetEnabled(s.mystery_box_tracker);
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
    BroadcastWs("settings_updated", {{"settings", s.PublicJson()}, {"hotkey", HotkeyStatus()}});
    if (liveWatchChanged) {
        auto env = StateEnvelope();
        env["modal_opened"] = false;
        BroadcastWs("live_update", env);
    }
    if (langChanged && db_ready_.load()) {
        BroadcastWs("meta_updated", GetMetaTreeJson());
        BroadcastWs("state_updated", StateEnvelope());
        BroadcastWs("collection_updated", GetCollectionJson());
        BroadcastWs("history_updated", GetHistoryJson());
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
    bool paused = !live_paused_.load();
    live_paused_.store(paused);
    if (paused) {
        ClearAdvisorOverlay();
        mystery_box_.ForceClear();
        sideshow_assist_.ForceClear();
    }
    auto env = StateEnvelope();
    env["modal_opened"] = false;
    BroadcastWs("live_update", env);
    NotifyUi();
}

int AppCore::WsClientCount() const {
    std::lock_guard<std::mutex> lk(wsMu_);
    return (int)ws_clients_.size();
}

namespace {
json PortStatusJson(const PortStatus& ps) {
    return {{"port", ps.port}, {"open", ps.open}, {"listening", ps.listening}, {"firewall_allows", ps.firewall_allows},
            {"private_profile", ps.private_profile}, {"bind_error", ps.bind_error}, {"rule_name", ps.rule_name},
            {"rule_kind", ps.rule_match == PhoneRuleMatch::Scoped ? "scoped" : (ps.rule_match == PhoneRuleMatch::Legacy ? "legacy" : "unconfirmed")},
            {"needs_check", ps.needs_check}, {"status", ps.status_text}, {"detail", ps.detail_text},
            {"status_ru", ps.status_text}, {"detail_ru", ps.detail_text}, {"error", ps.error.empty() ? json(nullptr) : json(ps.error)}};
}

void ApplyListenerStatus(PortStatus& status, const Settings& settings, bool listening, int error) {
    status.listening = listening;
    status.bind_error = error;
    if (!listening || settings.host.starts_with("127.")) {
        status.open = false;
        status.needs_check = false;
        status.status_text = Tr(settings.LangEnum(), "Телефон не может подключиться", "Phone listener unavailable", "手机无法连接", "手機無法連線");
        status.detail_text = listening ? "Loopback binding" : "Windows listener error " + std::to_string(error);
    }
}
}
PortStatus AppCore::GetPortStatusCached(bool forceRefresh) {
    double now = MonotonicSec();
    auto set = GetSettings();
    {
        std::lock_guard<std::mutex> lk(cacheMu_);
        if (!forceRefresh && (now - port_cache_ts_) < 60.0) return port_cache_;
    }
    auto ps = GetPortStatus(set.port, set.LangEnum());
    ApplyListenerStatus(ps, set, listening_, listenError_);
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
    ApplyListenerStatus(ps, set, listening_, listenError_);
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

bool AppCore::InstallUpdateNow(const UpdateInfo& update, std::string& err) {
    if (!DownloadAndLaunchInstaller(update, err, GetLang())) return false;
    RequestQuit();
    return true;
}

json AppCore::GetMetaTreeJson() const {
    if (!db_ready_.load()) return {{"branches", json::array()}, {"nodes", json::object()}, {"unlocked_nodes", json::array()},
                                   {"unlocked_count", 0}, {"total_nodes", 64}, {"points_spent", 0}, {"points_total", 146},
                                   {"next_recommendations", json::array()}, {"hero_unlock_guide", json::array()}, {"farming_tips", json::array()}};
    std::string liveHero = run_store_.Snapshot().value("hero_id", "");
    return meta_store_.BuildMetaTreePayload(db_, GetLang(), liveHero);
}

namespace {
int CalcMetaPointsSpent(const std::vector<std::string>& unlocked, const GameDatabase& db) {
    if (!db.Blessings().is_object() || !db.Blessings().contains("nodes") || !db.Blessings()["nodes"].is_object())
        return 0;
    const auto& nodes = db.Blessings()["nodes"];
    int pts = 0;
    std::set<std::string> uniq(unlocked.begin(), unlocked.end());
    for (const auto& id : uniq) {
        auto it = nodes.find(id);
        if (it != nodes.end() && it->is_object()) pts += it->value("cost", 1);
    }
    return pts;
}
}  // namespace

json AppCore::SetMetaUnlocked(const std::vector<std::string>& ids, const std::set<std::string>* expected) {
    if (!db_ready_.load()) return GetMetaTreeJson();
    auto cur = meta_store_.SetUnlocked(ids, db_, expected);
    if (collection_store_.RecordMetaPoints(CalcMetaPointsSpent(cur, db_), db_)) {
        BroadcastWs("collection_updated", GetCollectionJson());
    }
    std::string liveHero = run_store_.Snapshot().value("hero_id", "");
    auto payload = meta_store_.BuildMetaTreePayload(db_, GetLang(), liveHero);
    BroadcastWs("meta_updated", payload);
    if (!liveHero.empty()) BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

json AppCore::ChangeMetaNode(const std::string& id, bool enabled) {
    if (!db_ready_.load()) return GetMetaTreeJson();
    meta_store_.ChangeNode(id, enabled, db_);
    if (collection_store_.RecordMetaPoints(CalcMetaPointsSpent(meta_store_.GetUnlocked(), db_), db_)) {
        BroadcastWs("collection_updated", GetCollectionJson());
    }
    auto payload = GetMetaTreeJson();
    {
        LocalDetection exDet;
        bool inEx = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            inEx = (dota_status_ == "in_exchange" && last_exchange_det_.strange_exchange_detected);
            if (inEx) exDet = last_exchange_det_;
        }
        if (inEx) {
            auto nextOvl = BuildStrangeExchangeOverlay(exDet, payload, db_, GetLang());
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            advisor_overlay_ = std::move(nextOvl);
        }
    }
    BroadcastWs("meta_updated", payload);
    BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

json AppCore::SetMetaProfile(const std::string& heroId, const std::string& buildType) {
    if (!db_ready_.load()) return GetMetaTreeJson();
    meta_store_.SetProfile(heroId, buildType, db_);
    std::string liveHero = run_store_.Snapshot().value("hero_id", "");
    auto payload = meta_store_.BuildMetaTreePayload(db_, GetLang(), liveHero);
    {
        LocalDetection exDet;
        bool inEx = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            inEx = (dota_status_ == "in_exchange" && last_exchange_det_.strange_exchange_detected);
            if (inEx) exDet = last_exchange_det_;
        }
        if (inEx) {
            auto nextOvl = BuildStrangeExchangeOverlay(exDet, payload, db_, GetLang());
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            advisor_overlay_ = std::move(nextOvl);
        }
    }
    BroadcastWs("meta_updated", payload);
    if (!liveHero.empty()) BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

AdvisorOverlayState AppCore::GetAdvisorOverlayState() const {
    std::lock_guard<std::mutex> lk(advisorOvlMu_);
    return advisor_overlay_;
}

Dota5v5NetWorthState AppCore::GetDota5v5State() const {
    std::lock_guard<std::mutex> lk(liveMu_);
    return dota5v5_tracker_.Snapshot();
}

void AppCore::ClearAdvisorOverlay() {
    bool wasActive = false;
    {
        std::lock_guard<std::mutex> lk(advisorOvlMu_);
        wasActive = advisor_overlay_.active;
        advisor_overlay_ = AdvisorOverlayState{};
        last_stable_shop_ovl_ = AdvisorOverlayState{};
        last_stable_shop_gold_ = -1;
        last_stable_shop_cols_ = 0;
        last_stable_shop_comps_ = 0;
        last_stable_shop_priced_ = 0;
        last_stable_shop_targets_.clear();
        shop_hold_ticks_ = 0;
        ovl_hold_ticks_ = 0;
    }
    if (wasActive) NotifyUi();
}

json AppCore::GetCollectionJson() const {
    if (!db_ready_.load()) return {{"hunt_mode", collection_store_.HuntMode()}, {"summary", json::object()}};
    return collection_store_.ToJson(db_, GetLang());
}

json AppCore::GetCollectionSummaryJson() const {
    if (!db_ready_.load()) return {{"hunt_mode", collection_store_.HuntMode()}};
    return collection_store_.SummaryJson(db_);
}

json AppCore::SetHuntMode(bool enabled) {
    collection_store_.SetHuntMode(enabled);
    {
        LocalDetection pickDet;
        bool inPick = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_sig_.clear();
            inPick = (dota_status_ == "in_pick" && last_pick_det_.hero_pick_detected);
            if (inPick) pickDet = last_pick_det_;
        }
        if (inPick && db_ready_.load()) {
            auto nextOvl = BuildHeroPickOverlay(pickDet, db_, &collection_store_, GetLang());
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            advisor_overlay_ = std::move(nextOvl);
        }
    }
    auto payload = GetCollectionJson();
    BroadcastWs("collection_updated", payload);
    BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

json AppCore::ToggleCollectionItem(const std::string& category, const std::string& id, bool& outOk) {
    outOk = false;
    if (!db_ready_.load()) return GetCollectionJson();
    outOk = collection_store_.Toggle(category, id, db_);
    if (!outOk) return {{"error", "Invalid collection category or id"}};
    {
        LocalDetection pickDet;
        bool inPick = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_sig_.clear();
            inPick = (dota_status_ == "in_pick" && last_pick_det_.hero_pick_detected);
            if (inPick) pickDet = last_pick_det_;
        }
        if (inPick) {
            auto nextOvl = BuildHeroPickOverlay(pickDet, db_, &collection_store_, GetLang());
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            advisor_overlay_ = std::move(nextOvl);
        }
    }
    auto payload = GetCollectionJson();
    BroadcastWs("collection_updated", payload);
    BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    return payload;
}

json AppCore::GetHistoryJson() const {
    if (!db_ready_.load()) return {{"active_run", nullptr}, {"analytics", json::object()}, {"records", json::array()}};
    return history_store_.ToJson(db_, GetLang());
}

json AppCore::GetHistorySummaryJson() const {
    return history_store_.SummaryJson();
}

json AppCore::MarkRunOutcome(const std::string& id, const std::string& outcome, bool& outOk) {
    outOk = false;
    if (!db_ready_.load()) return GetHistoryJson();
    std::string affectedId;
    outOk = history_store_.MarkRunOutcome(id, outcome, db_, &collection_store_, &affectedId);
    auto payload = GetHistoryJson();
    if (outOk) {
        BroadcastWs("history_updated", payload);
        BroadcastWs("collection_updated", GetCollectionJson());
        BroadcastWs("state_updated", StateEnvelope());
        NotifyUi();
    }
    return payload;
}

json AppCore::DeleteRunRecord(const std::string& id, bool& outOk) {
    outOk = history_store_.DeleteRun(id);
    auto payload = GetHistoryJson();
    if (outOk) {
        BroadcastWs("history_updated", payload);
        BroadcastWs("state_updated", StateEnvelope());
        NotifyUi();
    }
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
    recorder_.on_status_changed = [this]() { NotifyUi(); };
    recorder_.Start(GetSettings().dev_record_dota_video);
    mystery_box_.on_state_changed = [this](const MysteryBoxState& st) {
        BroadcastWs("mystery_box_update", st.ToJson());
        NotifyUi();
    };
    mystery_box_.SetEnabled(GetSettings().mystery_box_tracker);
    mystery_box_.Start();

    sideshow_assist_.on_state_changed = [this](const SideshowAssistState& st) {
        double now = MonotonicSec();
        double prev = last_assist_ws_sec_.load(std::memory_order_acquire);
        if (!st.active || (now - prev) >= 0.22) {
            last_assist_ws_sec_.store(now, std::memory_order_release);
            BroadcastWs("sideshow_assist_update", st.ToJson());
        }
        NotifyUi();
    };
    sideshow_assist_.SetEnabled(GetSettings().mystery_box_tracker);
    sideshow_assist_.Start();

    // Initialize Winsock2 and bind listener immediately on a background thread so UI first-frame is NEVER blocked!
    init_thread_ = std::thread(&AppCore::InitWorker, this);
}

void AppCore::InitWorker() {
    try {
        if (db_.Load()) db_ready_.store(true, std::memory_order_release);
    } catch (const std::exception& e) {
        LogError(e.what());
    }
    WSADATA wsa{};
    winsockReady_ = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    if (winsockReady_) {
        SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (ls == INVALID_SOCKET) {
            listenError_.store(WSAGetLastError());
            LogError("Failed to create listener socket: " + std::to_string(listenError_.load()));
        } else {
            BOOL exclusive = TRUE;
            setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&exclusive, sizeof(exclusive));
            auto settings = GetSettings();
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons((u_short)settings.port);
            if (inet_pton(AF_INET, settings.host.c_str(), &addr.sin_addr) != 1) {
                listenError_.store(WSAEINVAL);
                closesocket(ls);
                LogError("Failed to bind listener: invalid host " + settings.host);
            } else if (bind(ls, (sockaddr*)&addr, sizeof(addr)) == 0 && listen(ls, SOMAXCONN) == 0) {
                listen_sock_ = (uintptr_t)ls;
                listening_.store(true);
                accept_thread_ = std::thread(&AppCore::AcceptLoop, this, listen_sock_);
            } else {
                int wsaErr = WSAGetLastError();
                listenError_.store(wsaErr);
                closesocket(ls);
                LogError("Failed to bind listener: " + std::to_string(wsaErr));
            }
        }
    }

    if (!listening_ && !on_quit_app) {
        RequestQuit();
        return;
    }
    // 2. Load LAN addresses & Firewall status (pure Win32 COM/iphlpapi -> ~2ms!)
    GetLanAddressesCached(true);
    GetPortStatusCached(true);
    NotifyUi();

    // 4. Load CV icon template banks (~180ms via WIC, filtered strictly to active DB items) -> then start live Dota 2 watcher!
    vision_.Reload(&db_);
    BroadcastWs("state_updated", StateEnvelope());
    NotifyUi();
    live_thread_ = std::thread(&AppCore::LiveWatchLoop, this);

    // 5. Optional background GitHub update check after a calm 3s delay
    if (GetSettings().auto_check_updates) {
        for (int i = 0; i < 30 && running_.load(); i++) Sleep(100);
        if (running_.load()) CheckUpdatesNow();
    }
}

void AppCore::RequestQuit() {
    {
        std::lock_guard lock(quitMu_);
        quitRequested_ = true;
    }
    quitChanged_.notify_all();
    if (on_quit_app) on_quit_app();
}

void AppCore::WaitForQuit() {
    std::unique_lock lock(quitMu_);
    quitChanged_.wait(lock, [this] { return quitRequested_; });
}

void AppCore::Stop() {
    if (!running_.exchange(false)) return;
    // 1. Stop producers and network threads first so no callback or thread can spawn new workers after teardown.
    if (init_thread_.joinable()) init_thread_.join();
    if (accept_thread_.joinable()) accept_thread_.join();
    if (listening_.exchange(false)) closesocket((SOCKET)listen_sock_);
    {
        std::lock_guard lock(wsMu_);
        for (auto& peer : ws_clients_) {
            {
                std::lock_guard plk(peer->mutex);
                peer->stopped = true;
            }
            peer->changed.notify_all();
        }
    }
    {
        std::lock_guard lock(clientsMu_);
        for (auto& job : clients_)
            if (!job.done) shutdown((SOCKET)job.socket, SD_BOTH);
    }
    for (auto& job : clients_)
        if (job.thread.joinable()) job.thread.join();
    clients_.clear();
    if (live_thread_.joinable()) live_thread_.join();
    {
        std::thread hk;
        {
            std::lock_guard lock(hotkeyWorkerMu_);
            hk = std::move(hotkeyWorker_);
        }
        if (hk.joinable()) hk.join();
    }
    // 2. Now that all callers have exited, stop background burst/recorder workers cleanly.
    mystery_box_.Stop();
    sideshow_assist_.Stop();
    recorder_.Stop();
    if (winsockReady_) WSACleanup();
}

void AppCore::AcceptLoop(uintptr_t listener) {
    while (running_) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET((SOCKET)listener, &readable);
        timeval timeout{0, 100000};
        if (select(0, &readable, nullptr, nullptr, &timeout) <= 0) continue;
        SOCKET client = accept((SOCKET)listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            if (!running_) break;
            Sleep(10);
            continue;
        }
        std::lock_guard lock(clientsMu_);
        clients_.remove_if([](ClientJob& job) {
            if (!job.done) return false;
            job.thread.join();
            return true;
        });
        if (!running_ || clients_.size() >= 16) {
            closesocket(client);
            continue;
        }
        DWORD ioTimeout = 10000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char*)&ioTimeout, sizeof(ioTimeout));
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, (const char*)&ioTimeout, sizeof(ioTimeout));
        auto& job = clients_.emplace_back();
        job.socket = client;
        try {
            job.thread = std::thread([this, &job] {
                try {
                    HandleClientSocket(job.socket);
                } catch (const std::exception& e) {
                    LogError(e.what());
                }
                std::lock_guard lock(clientsMu_);
                closesocket((SOCKET)job.socket);
                job.done = true;
            });
        } catch (...) {
            closesocket(client);
            clients_.pop_back();
        }
    }
}

void AppCore::WsPeer::Enqueue(std::string event, const std::string& payload, uint8_t opcode) {
    std::lock_guard lock(mutex);
    if (stopped) return;
    if (event == "live_update" && !queue.empty() && queue.back().event == event) queue.pop_back();
    if (queue.size() >= 12) {
        stopped = true;
        shutdown((SOCKET)socket, SD_BOTH);
    } else
        queue.push_back({std::move(event), payload, opcode});
    changed.notify_one();
}

void AppCore::BroadcastWs(const std::string& event, const json& data) {
    std::string msg = json({{"event", event}, {"data", data}}).dump(-1, ' ', false, json::error_handler_t::replace);
    std::lock_guard lock(wsMu_);
    for (auto& peer : ws_clients_)
        peer->Enqueue(event, msg);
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
            {"mystery_box", mystery_box_.GetState().ToJson()},
            {"sideshow_assist", sideshow_assist_.GetState().ToJson()},
            {"hunt_mode", collection_store_.HuntMode()},
            {"history_summary", history_store_.SummaryJson()},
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
    skCtx.difficulty = st.value("difficulty", 1);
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
    Dota5v5NetWorthState d5Snap;
    {
        std::lock_guard<std::mutex> lk(liveMu_);
        dstat = dota_status_;
        hasFrame = !last_live_img_.empty();
        exUnspent = exchange_has_unspent_;
        d5Snap = dota5v5_tracker_.Snapshot();
    }
    return {
        {"state", st},
        {"wishlist_plan", plan},
        {"target_build_plan", enrichedTb},
        {"inventory_detailed", invDet},
        {"owned_souvenirs_detailed", souvDet},
        {"draft_analysis", draftInfo},
        {"skill_advice", skillInfo},
        {"live", {{"status", dstat}, {"enabled", set.live_watch}, {"paused", live_paused_.load()}, {"resource_error", vision_.ResourceError()}, {"interval_sec", set.live_interval_sec}, {"has_frame", hasFrame}, {"has_unspent_points", exUnspent}}},
        {"dota5v5", d5Snap.ToJson(db_, lang)},
        {"mystery_box", mystery_box_.GetState().ToJson()},
        {"sideshow_assist", sideshow_assist_.GetState().ToJson()},
        {"hunt_mode", collection_store_.HuntMode()},
        {"collection_summary", collection_store_.SummaryJson(db_)},
        {"history_summary", history_store_.SummaryJson()},
        {"scanning", scanning_.load()},
    };
}

std::string AppCore::ModalSignature(const LocalDetection& det) const {
    std::ostringstream ss;
    ss << det.screen_type << "|" << det.shop_can_buy_life << ":" << det.shop_life_price << "|";
    const auto& scroll = det.shop_augment;
    ss << scroll.target_id << ":" << scroll.effect.value("id", "") << ":" << scroll.tier
       << ":" << scroll.has_curse << ":" << scroll.price << "|";
    for (const auto& offer : det.limited_offers)
        ss << offer.kind << ":" << offer.id << ":" << offer.price << "|";
    for (const auto& c : det.shop_columns) {
        ss << c.target_id << (c.is_pinned ? "P(" : "(");
        for (const auto& cp : c.components)
            ss << cp.item_id << cp.owned_dimmed << cp.has_discount << cp.price_markup << cp.has_augment
               << cp.observed_price << cp.has_curse << cp.augment_tier << ":" << cp.augment_target_id
               << ":" << cp.augment_effect.value("id", "") << ",";
        ss << ")";
    }
    for (const auto& s : det.souvenir_cards) ss << s.kind << ":" << s.souvenir_id << ":" << s.has_curse << ";";
    for (const auto& e : det.event_cards) ss << e.icon_id << ":" << e.stat_gain << "-" << e.stat_loss << ":" << e.item_id << ";";
    if (!det.augment_pending_id.empty() || !det.augment_slots.empty()) {
        ss << "AUG|" << det.augment_pending_id << "|";
        for (const auto& sl : det.augment_slots) ss << sl.item_id << ":" << sl.filled_sockets << "/" << sl.empty_sockets << ",";
    }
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
    uint64_t purpMask = 0;
    if (det.strange_exchange_detected) {
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                if (det.strange_exchange_purple[r][c]) purpMask |= (1ull << (r * 8 + c));
    }
    uint64_t pickAvailMask = 0;
    if (det.hero_pick_detected) {
        for (size_t i = 0; i < det.hero_pick_cards.size() && i < 64; i++) {
            if (det.hero_pick_cards[i].available) pickAvailMask |= (1ull << i);
        }
    }
    ss << "|" << det.strange_exchange_detected << ":" << det.strange_exchange_has_unspent << ":" << purpMask
       << "|" << det.hero_challenge_detected << ":";
    for (const auto& hid : det.hero_challenge_won) ss << hid << ",";
    ss << "|" << det.hero_pick_detected << ":" << pickAvailMask << ":";
    for (const auto& nid : det.detected_unlocked_nodes) ss << nid << ",";
    for (const auto& lh : det.strange_exchange_locked_heroes) ss << lh.hero_id << ",";
    ss << "|" << ModalSignature(det);
    return ss.str();
}

void AppCore::LiveWatchLoop() {
    while (running_.load()) {
        double interval = std::clamp(GetSettings().live_interval_sec, 0.5, 5.0);
        try {
            RunLiveTick();
        } catch (...) {}
        // Between matches (main menu idle), slow down desktop BitBlt polling to >= 2.5s to minimize DWM readbacks.
        if (GetDotaStatus() == "in_menu") {
            interval = std::max(interval, 2.5);
        }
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
    if (!CaptureDotaFrame(frame, false)) {
        ClearAdvisorOverlay();
        const bool dotaAlive = IsDotaRunning();
        if (dotaAlive) {
            // Dota 2 is still running (Alt-Tabbed / minimized): keep the active run, sideshows, and phone state intact,
            // only invalidating last_live_sig_ so Advisor Overlay re-renders immediately upon Alt-Tabbing back in.
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_sig_.clear();
            return;
        }
        mystery_box_.ForceClear();
        sideshow_assist_.ForceClear();
        if (!history_store_.FinalizeCurrentRun("finished", db_, false, nullptr).empty()) {
            BroadcastWs("history_updated", GetHistoryJson());
        }
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            if (dota_status_ != "waiting_dota") {
                dota_status_ = "waiting_dota";
                dota5v5_tracker_.Reset();
                exchange_has_unspent_ = false;
                last_exchange_det_ = LocalDetection{};
                last_pick_det_ = LocalDetection{};
                pending_exchange_shrink_.clear();
                pending_exchange_shrink_ticks_ = 0;
                prev_live_souvs_.clear();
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

    ProcessLiveFrame(std::move(frame), set);
}

void AppCore::ProcessLiveFrame(RgbaImage frame, const Settings& set) {
    auto det = vision_.Analyze(frame, db_, true);
    // Repeated observations still advance temporal confirmation.

    // Normal Dota 2 (5v5 Ranked / Unranked / Turbo) isolated path:
    // Track live Net Worth & show compact overlay without ever mutating Dark Carnival run_state / history / collection!
    if (det.dota5v5.active) {
        mystery_box_.ForceClear();
        sideshow_assist_.ForceClear();
        Dota5v5NetWorthState nw;
        bool sigChanged = false;
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_img_ = std::move(frame);
            exchange_has_unspent_ = false;
            last_exchange_det_ = LocalDetection{};
            last_pick_det_ = LocalDetection{};
            nw = dota5v5_tracker_.Update(det.dota5v5, db_, MonotonicSec());
            std::ostringstream ss;
            ss << "dota5v5|" << nw.net_worth << "|" << nw.gold << "|" << nw.inv_value << "|" << nw.backpack_value
               << "|" << nw.stash_value << "|" << nw.courier_value << "|" << nw.recipe_value << "|" << nw.buff_value
               << "|" << nw.hero_dead << "|" << nw.inventory.size() << "|" << nw.stash.size();
            std::string fsig = ss.str();
            if (fsig != last_live_sig_ || dota_status_ != "in_dota5v5") {
                dota_status_ = "in_dota5v5";
                last_live_sig_ = std::move(fsig);
                last_modal_sig_.clear();
                live_tick_count_++;
                sigChanged = true;
            }
        }
        auto nextOvl = BuildDota5v5Overlay(nw, db_, set.LangEnum());
        {
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            last_stable_shop_targets_.clear();
            shop_hold_ticks_ = 0;
            last_stable_modal_type_.clear();
            last_stable_modal_count_ = 0;
            modal_hold_ticks_ = 0;
            ovl_hold_ticks_ = 0;
            advisor_overlay_ = std::move(nextOvl);
        }
        if (sigChanged) {
            auto env = StateEnvelope();
            env["modal_opened"] = false;
            BroadcastWs("live_update", env);
            NotifyUi();
        }
        return;
    } else {
        std::lock_guard<std::mutex> lk(liveMu_);
        dota5v5_tracker_.Update(Dota5v5Detection{}, db_, MonotonicSec());
    }

    // Trigger or dismiss 60 FPS Sideshow trackers (all 6/6 Dark Carnival minigames) immediately,
    // with anti-flicker hysteresis so a single noisy frame can never wipe an active tracker mid-round.
    std::string detectedSideshowName;
    if (det.sideshow_mystery_box) detectedSideshowName = "mystery_shuffle";
    else if (det.sideshow_hero_cannonball) detectedSideshowName = "hero_cannonball";
    else if (det.sideshow_rolling_globe) detectedSideshowName = "rolling_globe";
    else if (det.sideshow_unicycle) detectedSideshowName = "unicycle_derby";
    else if (det.sideshow_balance_act) detectedSideshowName = "balance_act";
    else if (det.sideshow_big_top_brawl) detectedSideshowName = "big_top_brawl";

    auto mbCur = mystery_box_.GetState();
    auto saCur = sideshow_assist_.GetState();
    std::string activeSideshowName;
    if (mbCur.active) activeSideshowName = "mystery_shuffle";
    else if (saCur.active && saCur.kind != SideshowKind::None) activeSideshowName = SideshowKindCode(saCur.kind);

    if (!detectedSideshowName.empty()) {
        non_sideshow_ticks_ = 0;
        bool allowActivate = true;
        if (!activeSideshowName.empty() && activeSideshowName != detectedSideshowName) {
            if (pending_sideshow_switch_ == detectedSideshowName) {
                pending_sideshow_switch_ticks_++;
            } else {
                pending_sideshow_switch_ = detectedSideshowName;
                pending_sideshow_switch_ticks_ = 1;
            }
            if (pending_sideshow_switch_ticks_ < 3) {
                allowActivate = false;
                if (activeSideshowName == "mystery_shuffle" && set.mystery_box_tracker) {
                    mystery_box_.TriggerIfDetected();
                } else if (saCur.active && set.mystery_box_tracker) {
                    sideshow_assist_.TriggerIfDetected(saCur.kind);
                }
            }
        } else {
            pending_sideshow_switch_.clear();
            pending_sideshow_switch_ticks_ = 0;
        }

        if (allowActivate) {
            pending_sideshow_switch_.clear();
            pending_sideshow_switch_ticks_ = 0;
            if (detectedSideshowName == "mystery_shuffle") {
                sideshow_assist_.ForceClear();
                if (set.mystery_box_tracker) mystery_box_.TriggerIfDetected();
            } else {
                mystery_box_.ForceClear();
                SideshowKind targetKind = SideshowKind::None;
                if (det.sideshow_hero_cannonball) targetKind = SideshowKind::HeroCannonball;
                else if (det.sideshow_rolling_globe) targetKind = SideshowKind::RollingGlobe;
                else if (det.sideshow_unicycle) targetKind = SideshowKind::UnicycleDerby;
                else if (det.sideshow_balance_act) targetKind = SideshowKind::BalanceAct;
                else if (det.sideshow_big_top_brawl) targetKind = SideshowKind::BigTopBrawl;
                if (set.mystery_box_tracker && targetKind != SideshowKind::None) {
                    sideshow_assist_.TriggerIfDetected(targetKind);
                }
            }
        }
    } else if (det.sideshow_detected) {
        non_sideshow_ticks_ = 0;
        pending_sideshow_switch_.clear();
        pending_sideshow_switch_ticks_ = 0;
        if (mbCur.active && set.mystery_box_tracker) mystery_box_.TriggerIfDetected();
        else if (saCur.active && saCur.kind != SideshowKind::None && set.mystery_box_tracker) sideshow_assist_.TriggerIfDetected(saCur.kind);
    } else {
        pending_sideshow_switch_.clear();
        pending_sideshow_switch_ticks_ = 0;
        bool leftArenaNow = (det.screen_type == "shop" || det.screen_type == "souvenir_choice" ||
                             det.screen_type == "augment_choice" || det.screen_type == "event_choice" ||
                             det.strange_exchange_detected || det.hero_pick_detected);
        if (mbCur.active || saCur.active) {
            int ticks = ++non_sideshow_ticks_;
            if (mbCur.active && (leftArenaNow || (ticks >= 4 && (mbCur.shuffle_done || mbCur.phase == MysteryPhase::WaitingReveal)))) {
                mystery_box_.ForceClear();
            }
            if (saCur.active && (leftArenaNow || ticks >= 3)) {
                sideshow_assist_.ForceClear();
            }
            if (leftArenaNow || ticks >= 4) non_sideshow_ticks_ = 0;
        } else {
            non_sideshow_ticks_ = 0;
        }
    }

    // Debounce owned souvenirs during active combat
    std::set<std::string> rawSouvs(det.owned_souvenir_ids.begin(), det.owned_souvenir_ids.end());
    std::string prevModalType;
    bool preserveAi = false;
    int tickNo = 0;
    std::string newStatus = !det.hero_id.empty()
                                ? "in_game"
                                : (det.strange_exchange_detected
                                       ? "in_exchange"
                                       : (det.hero_pick_detected ? "in_pick" : "in_menu"));

    // Auto-sync 64-node Strange Exchange tree from live screen!
    // Instant sync when buying new upgrades; NEVER shrink on a single transition frame (requires 3-4 stable ticks!).
    // Skip tree sync while the wide 31-hero Achievement tooltip is open over the grid.
    bool syncExchangeNow = false;
    std::vector<std::string> exchangeTarget;
    if (det.strange_exchange_detected && !det.hero_challenge_detected) {
        std::set<std::string> detSet(det.detected_unlocked_nodes.begin(), det.detected_unlocked_nodes.end());
        auto curVec = meta_store_.GetUnlocked();
        std::set<std::string> curSet(curVec.begin(), curVec.end());
        if (detSet != curSet) {
            bool isSuperset = std::includes(detSet.begin(), detSet.end(), curSet.begin(), curSet.end());
            // In Dark Carnival there is NO single-node refund — only "Reset All" (0 nodes) or Reset + buying a new branch.
            // A non-empty strict subset (detSet ⊂ curSet) OR a small tooltip overlap (losing 1-4 nodes while a bright
            // tooltip edge accidentally lights 0-2 neighbor nodes) is ALWAYS a hover tooltip over unlocked nodes!
            size_t overlap = 0;
            for (const auto& id : detSet) if (curSet.count(id)) overlap++;
            size_t added = detSet.size() - overlap;
            size_t missing = curSet.size() - overlap;
            bool isTooltipSubset = !detSet.empty() && detSet.size() <= curSet.size() &&
                                   ((added == 0 && missing > 0) ||
                                    (curSet.size() >= 6 && missing <= 4 && added <= 2));
            std::lock_guard<std::mutex> lk(liveMu_);
            if (isSuperset || curSet.empty()) {
                pending_exchange_shrink_.clear();
                pending_exchange_shrink_ticks_ = 0;
                syncExchangeNow = true;
                exchangeTarget.assign(detSet.begin(), detSet.end());
            } else if (isTooltipSubset) {
                pending_exchange_shrink_.clear();
                pending_exchange_shrink_ticks_ = 0;
                det.detected_unlocked_nodes.assign(curSet.begin(), curSet.end());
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

    // Auto-sync Hero Challenge progress (31-hero Difficulty 5+ tooltip) from Strange Exchange!
    bool syncedHeroChallengeNow = false;
    if (det.hero_challenge_detected) {
        if (collection_store_.SyncHeroesWon(det.hero_challenge_won, db_)) {
            syncedHeroChallengeNow = true;
            LogInfo("Auto-synced Hero Challenge from Dota 2 tooltip: " +
                    std::to_string(det.hero_challenge_won.size()) + "/31 heroes");
        }
    }

    {
        std::lock_guard<std::mutex> lk(liveMu_);
        last_live_img_ = std::move(frame);
        exchange_has_unspent_ = det.strange_exchange_detected ? det.strange_exchange_has_unspent : false;
        if (!det.strange_exchange_detected) {
            last_exchange_det_ = LocalDetection{};
            pending_exchange_shrink_.clear();
            pending_exchange_shrink_ticks_ = 0;
        } else {
            last_exchange_det_ = det;
        }
        if (det.hero_pick_detected) last_pick_det_ = det;
        else last_pick_det_ = LocalDetection{};

        if (det.screen_type == "gameplay") {
            std::vector<std::string> debounced;
            for (const auto& s : det.owned_souvenir_ids) if (prev_live_souvs_.count(s)) debounced.push_back(s);
            det.owned_souvenir_ids = std::move(debounced);
        }
        prev_live_souvs_ = std::move(rawSouvs);

        std::string msig = ModalSignature(det);
        std::string fsig = FullSignature(newStatus, det);
        bool hasHeldOvl = false;
        {
            std::lock_guard<std::mutex> olk(advisorOvlMu_);
            hasHeldOvl = (ovl_hold_ticks_ > 0 || modal_hold_ticks_ > 0);
        }
        if (fsig == last_live_sig_ && newStatus == dota_status_ && !syncExchangeNow && !syncedHeroChallengeNow && !hasHeldOvl) return;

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
    bool collectionChanged = syncedHeroChallengeNow;
    bool historyChanged = false;
    if (det.victory_detected) {
        if (!history_store_.FinalizeCurrentRun("win", db_, true, &collection_store_).empty()) {
            historyChanged = true;
            collectionChanged = true;
            LogInfo("Victory banner detected — finalized active run as WIN and updated Collection Hunter.");
        }
    }
    if (!det.strange_exchange_detected && !det.hero_pick_detected) {
        auto st = run_store_.Snapshot();
        if (det.inspecting_ally || det.screen_type == "sideshow") {
            // Preserve the player's own scepter/shard/skill-ready flags when bottom HUD belongs to an ally or is hidden
            det.has_scepter = st.value("has_scepter", false);
            det.has_shard = st.value("has_shard", false);
            det.skill_point_ready = st.value("skill_point_ready", false);
        }
        bool pregameReset = (det.screen_type == "hero_select" &&
                             (!st.value("inventory", json::array()).empty() ||
                              !st.value("owned_souvenirs", json::array()).empty() ||
                              !st.value("skill_levels", json::array()).empty()));
        bool enteringFreshMatch = !det.inspecting_ally &&
                                  (pregameReset || RunStateStore::NewMatch(st, det.hero_id, det.skill_levels, det.inventory_ids.size(), det.gold));
        if (enteringFreshMatch) {
            if (!history_store_.FinalizeCurrentRun("finished", db_, false, nullptr).empty()) historyChanged = true;
        }
        auto metaUnlocked = meta_store_.GetUnlocked();
        // When starting a fresh match (including same-hero rematch on hero_select), compute advice against clean state
        // so previous-match allies, maxed skills, or souvenir pivots never contaminate the newly reset run_state.
        json adviceState = st;
        if (enteringFreshMatch) {
            adviceState = RunStateStore::DefaultState();
            if (st.contains("difficulty")) adviceState["difficulty"] = st["difficulty"];
        }
        auto res = BuildLocalAdvice(det, db_, adviceState, "live" + std::to_string(tickNo), "dota2_live", 1280, 788, false, set.LangEnum(),
                                    metaUnlocked, meta_store_.GetSelectedBuildType(), &collection_store_);
        auto updatedSt = run_store_.RecordScan(res, set.auto_sync_inventory, true, preserveAi, enteringFreshMatch);

        // Build click-through in-game Advisor Overlay badges (Shop / Souvenir / NPC Event / Augment 3x3)
        // with hover-tooltip anti-flicker hysteresis so hovering a shop item or rerolling a card never strobes badges!
        AdvisorOverlayState nextOvl;
        if (newStatus == "in_game" && !det.sideshow_detected && !det.inspecting_ally) {
            nextOvl = BuildAdvisorOverlay(det, res, db_, &collection_store_, set.LangEnum());
        }
        {
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            if (det.screen_type == "shop" && nextOvl.active) {
                int curCols = (int)det.shop_columns.size();
                int curComps = 0, curPriced = 0;
                std::set<std::string> curTargets;
                for (const auto& col : det.shop_columns) {
                    curTargets.insert(col.target_id);
                    curComps += (int)col.components.size();
                    for (const auto& cp : col.components) {
                        if (!cp.owned_dimmed && cp.observed_price > 0) curPriced++;
                    }
                }
                for (const auto& lto : det.limited_offers) {
                    if (lto.price > 0) curPriced++;
                }
                if (!det.shop_augment.tier.empty() && det.shop_augment.price > 0) curPriced++;

                bool sameShop = (!last_stable_shop_targets_.empty() &&
                                 det.gold >= 0 && det.gold == last_stable_shop_gold_ &&
                                 !curTargets.empty() &&
                                 std::includes(last_stable_shop_targets_.begin(), last_stable_shop_targets_.end(),
                                               curTargets.begin(), curTargets.end()));
                bool tooltipOccluded = sameShop &&
                                       (curCols < last_stable_shop_cols_ ||
                                        curComps < last_stable_shop_comps_ ||
                                        curPriced < last_stable_shop_priced_);
                if (tooltipOccluded && shop_hold_ticks_ < 5 && last_stable_shop_ovl_.active) {
                    shop_hold_ticks_++;
                    advisor_overlay_ = last_stable_shop_ovl_;
                } else {
                    last_stable_shop_ovl_ = nextOvl;
                    last_stable_shop_gold_ = det.gold;
                    last_stable_shop_cols_ = curCols;
                    last_stable_shop_comps_ = curComps;
                    last_stable_shop_priced_ = curPriced;
                    last_stable_shop_targets_ = std::move(curTargets);
                    shop_hold_ticks_ = 0;
                    advisor_overlay_ = std::move(nextOvl);
                }
                ovl_hold_ticks_ = 0;
                last_stable_modal_type_.clear();
                last_stable_modal_count_ = 0;
                modal_hold_ticks_ = 0;
            } else if ((det.screen_type == "event_choice" || det.screen_type == "augment_choice") && nextOvl.active) {
                last_stable_shop_targets_.clear();
                shop_hold_ticks_ = 0;
                ovl_hold_ticks_ = 0;
                int curCount = 0;
                if (det.screen_type == "event_choice") {
                    int rec = 0;
                    for (const auto& ec : det.event_cards) if (ec.icon_id != "unknown") rec++;
                    curCount = (int)det.event_cards.size() * 10 + rec;
                } else {
                    int openSlots = 0;
                    for (const auto& sl : det.augment_slots) if (sl.empty_sockets > 0) openSlots++;
                    curCount = (int)det.augment_slots.size() * 10 + openSlots;
                }
                bool tooltipDip = (last_stable_modal_type_ == det.screen_type &&
                                   curCount < last_stable_modal_count_ &&
                                   last_stable_modal_ovl_.active);
                if (tooltipDip && modal_hold_ticks_ < 3) {
                    modal_hold_ticks_++;
                    advisor_overlay_ = last_stable_modal_ovl_;
                } else {
                    last_stable_modal_ovl_ = nextOvl;
                    last_stable_modal_type_ = det.screen_type;
                    last_stable_modal_count_ = curCount;
                    modal_hold_ticks_ = 0;
                    advisor_overlay_ = std::move(nextOvl);
                }
            } else {
                last_stable_shop_targets_.clear();
                shop_hold_ticks_ = 0;
                last_stable_modal_type_.clear();
                last_stable_modal_count_ = 0;
                modal_hold_ticks_ = 0;
                bool briefHoverDip = !nextOvl.active && advisor_overlay_.active &&
                                     (((advisor_overlay_.screen_type == "strange_exchange" || advisor_overlay_.screen_type == "hero_pick") &&
                                       det.screen_type == "other") ||
                                      (advisor_overlay_.screen_type == "souvenir_choice" && det.screen_type == "event_choice") ||
                                      ((advisor_overlay_.screen_type == "event_choice" || advisor_overlay_.screen_type == "souvenir_choice") &&
                                       det.screen_type == "gameplay"));
                if (briefHoverDip && ovl_hold_ticks_ < 1) {
                    ovl_hold_ticks_++;
                } else {
                    ovl_hold_ticks_ = 0;
                    advisor_overlay_ = std::move(nextOvl);
                }
            }
        }

        // Auto-track discovered Relics/Souvenirs/Achievements & live Run History (never let analytics block live_update!)
        if (newStatus == "in_game" && !det.inspecting_ally) {
            try {
                std::vector<std::string> obsInv, obsSouvs;
                std::vector<int> obsSkills;
                for (const auto& x : updatedSt.value("inventory", json::array())) if (x.is_string()) obsInv.push_back(x.get<std::string>());
                for (const auto& x : updatedSt.value("owned_souvenirs", json::array())) if (x.is_string()) obsSouvs.push_back(x.get<std::string>());
                for (const auto& x : updatedSt.value("skill_levels", json::array())) if (x.is_number_integer()) obsSkills.push_back(x.get<int>());
                std::string curHero = (updatedSt.contains("hero_id") && updatedSt["hero_id"].is_string())
                                          ? updatedSt["hero_id"].get<std::string>() : std::string();
                int metaPts = CalcMetaPointsSpent(metaUnlocked, db_);
                if (collection_store_.RecordLiveObservations(curHero, obsInv, obsSouvs, obsSkills, metaPts, db_)) {
                    collectionChanged = true;
                }
                if (history_store_.TrackLiveRun(updatedSt, db_, detectedSideshowName)) {
                    historyChanged = true;
                }
            } catch (const std::exception& e) {
                LogError(std::string("Live progress tracking error: ") + e.what());
            }
        }
    } else if (det.hero_pick_detected) {
        auto nextOvl = BuildHeroPickOverlay(det, db_, &collection_store_, set.LangEnum());
        {
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            last_stable_shop_targets_.clear();
            shop_hold_ticks_ = 0;
            ovl_hold_ticks_ = 0;
            advisor_overlay_ = std::move(nextOvl);
        }
    } else {
        auto metaPayload = GetMetaTreeJson();
        auto nextOvl = BuildStrangeExchangeOverlay(det, metaPayload, db_, set.LangEnum());
        {
            std::lock_guard<std::mutex> lk(advisorOvlMu_);
            last_stable_shop_targets_.clear();
            shop_hold_ticks_ = 0;
            ovl_hold_ticks_ = 0;
            advisor_overlay_ = std::move(nextOvl);
        }
    }

    bool modalOpened = (det.screen_type == "shop" || det.screen_type == "souvenir_choice" ||
                        det.screen_type == "augment_choice" || det.screen_type == "event_choice") &&
                       det.screen_type != prevModalType;
    auto env = StateEnvelope();
    env["scan"] = env["state"]["last_scan"];
    env["modal_opened"] = modalOpened;
    if (det.strange_exchange_detected) env["meta_tree"] = GetMetaTreeJson();
    BroadcastWs("live_update", env);
    if (collectionChanged) BroadcastWs("collection_updated", GetCollectionJson());
    if (historyChanged) BroadcastWs("history_updated", GetHistoryJson());
    NotifyUi();
}

namespace {
json AiState(const LocalDetection& det, json state, const MetaProgressStore& meta) {
    if (RunStateStore::NewMatch(state, det.hero_id, det.skill_levels, det.inventory_ids.size(), det.gold)) {
        auto fresh = RunStateStore::DefaultState();
        fresh["difficulty"] = state.value("difficulty", 1);
        state = std::move(fresh);
    }
    state["observed"] = {{"screen", det.screen_type}, {"hero", det.hero_id}, {"allies", det.ally_ids}, {"inventory", det.inventory_ids}, {"souvenirs", det.owned_souvenir_ids}, {"skills", det.skill_levels}, {"gold", det.gold >= 0 ? json(det.gold) : json(nullptr)}, {"lives", det.lives >= 0 ? json(det.lives) : json(nullptr)}, {"scepter", det.has_scepter}, {"shard", det.has_shard}};
    if (det.screen_type == "shop") {
        auto& shop = state["observed"]["shop"];
        auto price = [](int cost) { return cost > 0 ? json(cost) : json(nullptr); };
        const auto& a = det.shop_augment;
        if (!a.tier.empty())
            shop["shop_augment"] = {{"target", a.target_id}, {"tier", a.tier}, {"curse", a.has_curse},
                                    {"stat", a.effect.value("stat", "")}, {"price", price(a.price)}};
        for (const auto& o : det.limited_offers)
            shop["limited_offers"].push_back({{"id", o.id}, {"kind", o.kind}, {"price", price(o.price)}});
        for (const auto& col : det.shop_columns)
            for (const auto& p : col.components)
                if (!p.owned_dimmed && (p.has_augment || p.has_curse))
                    shop["components"].push_back({{"id", p.item_id}, {"column", col.col_index}, {"target", p.augment_target_id},
                        {"stat", p.augment_effect.value("stat", "")}, {"tier", p.augment_tier}, {"curse", p.has_curse},
                        {"price", price(p.observed_price)}});
    }
    state["meta_unlocked"] = meta.GetUnlocked();
    state["meta_build_type"] = meta.GetSelectedBuildType();
    return state;
}

// Keep recognized side slots visible if the optional model only discusses
// the columns. Do not mix two purchase budgets or replace the AI's priorities.
void KeepShopOffers(json& reply, const json& local, Lang lang) {
    if (local.value("screen_type", "") != "shop" || reply.value("screen_type", "") != "shop") return;
    auto& offers = reply["offers"];
    if (!offers.is_array()) offers = json::array();
    int remaining = local["detected_gold"].is_number_integer() ? local["detected_gold"].get<int>() : -1;
    for (const auto& candidate : local.at("offers")) {
        std::string source = candidate.value("source", "");
        if (source.empty()) continue;
        auto match = std::find_if(offers.begin(), offers.end(), [&](const json& o) {
            if (source == "shop_augment") return o.value("source", "") == source;
            return candidate.at("matched_id").is_string() && o.contains("matched_id") &&
                   o.at("matched_id") == candidate.at("matched_id");
        });
        if (match != offers.end()) {
            if (candidate.at("price").is_number_integer()) (*match)["price"] = candidate.at("price");
            continue;
        }
        json extra = candidate;
        extra["priority_rank"] = offers.size() + 1;
        if (extra["verdict"] != "SKIP") {
            extra["verdict"] = "CONSIDER";
            extra["reason"] = Tr(lang, "Дополнительный вариант из локального скана", "Additional option from the local scan",
                                 "本地扫描发现的其他选项", "本機掃描找到的其他選項");
        }
        offers.push_back(std::move(extra));
    }
    for (auto& offer : offers) {
        if (offer["verdict"] != "MUST_BUY" && offer["verdict"] != "BUY") continue;
        const auto& price = offer["price"];
        if (!price.is_number_integer() || price <= 0 || price > remaining) {
            // The headline can also contain the invalid recommendation.
            for (const char* key : {"offers", "headline", "top_pick", "action_mode", "summary",
                                    "should_reroll", "reroll_reason", "pin_advice", "next_steps"})
                reply[key] = local.at(key);
            reply["engine"] = "local";
            reply["model"] = local.at("model");
            return;
        }
        remaining -= price.get<int>();
    }
}
}

json AppCore::RunManualScan(const std::string& trigger, const std::string& userNote,
                            const std::vector<uint8_t>* uploadedBytes, const std::string& engineOverride, std::string& outErr) {
    auto set = GetSettings();
    Lang lang = set.LangEnum();
    if (!db_ready_.load()) { outErr = Tr(lang, "База ещё загружается...", "Database is still loading...", "数据库仍在加载中...", "資料庫仍在載入中..."); return nullptr; }
    std::unique_lock<std::mutex> lk(scanMu_, std::try_to_lock);
    if (!lk.owns_lock()) { outErr = Tr(lang, "Скан уже выполняется, подожди пару секунд.", "A scan is already running, please wait.", "正在扫描中，请稍候。", "正在掃描中，請稍候。"); return nullptr; }

    if (!vision_.Ready()) {
        outErr = "Vision resources unavailable: " + vision_.ResourceError();
        return nullptr;
    }
    scanning_.store(true);
    ScanFlag resetScanning{scanning_};
    std::string scanId = RandomHex(6);
    std::string eff = ToLowerAscii(Trim(engineOverride.empty() ? set.scan_engine : engineOverride));
    if (eff != "local" && eff != "ai" && eff != "hybrid") eff = "hybrid";
    BroadcastWs("scan_started", {{"scan_id", scanId}, {"trigger", trigger}, {"engine", eff}});

    json outEnv = nullptr;
    try {
        CaptureFrame cap;
        RgbaImage visionImg;
        if (uploadedBytes && !uploadedBytes->empty()) {
            if (!DecodeImageMemory(uploadedBytes->data(), uploadedBytes->size(), visionImg, false)) {
                outErr = Tr(lang, "Не удалось декодировать загруженное изображение.", "Failed to decode uploaded image.", "无法解码上传的图片。", "無法解碼上傳的圖片。");
                scanning_.store(false);
                BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
                return nullptr;
            }
            cap.img = set.smart_crop ? CompactUltrawideDota(visionImg) : visionImg;
            cap.source = "uploaded_image";
        } else {
            if (!capture_(set.capture_mode, false, cap)) {
                outErr = Tr(lang, "Не удалось снять скриншот экрана Windows.", "Failed to capture Windows screen.", "无法截取 Windows 屏幕画面。", "無法擷取 Windows 螢幕畫面。");
                scanning_.store(false);
                BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
                return nullptr;
            }
            visionImg = cap.img;
            if (set.smart_crop) cap.img = CompactUltrawideDota(cap.img);
        }

        std::vector<uint8_t> jpegBytes;
        bool saved = SaveScanJpeg(cap.img, scanId, jpegBytes);
        if (!saved) throw std::runtime_error("Could not save screenshot");
        auto det = vision_.Analyze(visionImg, db_, false);
        json metaPayload = nullptr;
        bool manualColSynced = false;
        if (det.hero_challenge_detected) {
            manualColSynced = collection_store_.SyncHeroesWon(det.hero_challenge_won, db_);
            if (manualColSynced) {
                LogInfo("Manual scan synced Hero Challenge from tooltip: " +
                        std::to_string(det.hero_challenge_won.size()) + "/31 heroes");
            }
        }
        if (det.strange_exchange_detected && !det.hero_challenge_detected) {
            metaPayload = SetMetaUnlocked(det.detected_unlocked_nodes);
            std::lock_guard<std::mutex> lk(liveMu_);
            exchange_has_unspent_ = det.strange_exchange_has_unspent;
        }
        auto st = run_store_.Snapshot();
        json res;
        bool escalate = (eff == "ai") || (eff == "hybrid" && !Trim(set.openai_api_key).empty() && (det.needs_ai_fallback || !Trim(userNote).empty()));
        if (escalate) {
            if (!analyzeAi_(jpegBytes, cap.img.w, cap.img.h, db_, AiState(det, st, meta_store_), set, scanId, userNote, res, outErr)) {
                if (eff == "ai") {
                    scanning_.store(false);
                    BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
                    return nullptr;
                }
                res = BuildLocalAdvice(det, db_, st, scanId, cap.source, cap.img.w, cap.img.h, saved, lang,
                                       meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType(), &collection_store_);
            } else if (det.screen_type == "shop") {
                auto local = BuildLocalAdvice(det, db_, st, scanId, cap.source, cap.img.w, cap.img.h, saved, lang,
                                              meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType(), &collection_store_);
                KeepShopOffers(res, local, lang);
                for (const auto& field : local.items())
                    if (field.key().starts_with("detected_") || field.key() == "target_build" ||
                        field.key() == "skill_advice" || field.key() == "skill_point_ready") res[field.key()] = field.value();
            }
        } else {
            res = BuildLocalAdvice(det, db_, st, scanId, cap.source, cap.img.w, cap.img.h, saved, lang,
                                   meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType(), &collection_store_);
        }

        res["capture_source"] = cap.source;
        if (!det.strange_exchange_detected) {
            run_store_.RecordScan(res, set.auto_sync_inventory, false, false);
        }
        scanning_.store(false);
        outEnv = StateEnvelope();
        outEnv["scan"] = res;
        if (!metaPayload.is_null()) outEnv["meta_tree"] = metaPayload;
        if (manualColSynced) BroadcastWs("collection_updated", GetCollectionJson());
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
    ScanFlag resetScanning{scanning_};
    std::string scanId = RandomHex(6);
    BroadcastWs("scan_started", {{"scan_id", scanId}, {"trigger", "ask_ai"}, {"engine", "ai"}});

    if (!db_ready_.load()) {
        outErr = Tr(lang, "База данных ещё загружается.", "Database is still loading.", "数据库仍在加载中。", "資料庫仍在載入中。");
        return nullptr;
    }
    try {
        CaptureFrame capture;
        if (!capture_(set.capture_mode, false, capture)) {
            outErr = Tr(lang, "Не удалось получить кадр Dota 2 для ИИ.", "Could not capture a Dota 2 frame for AI.", "无法获取供 AI 分析的 Dota 2 画面。", "無法取得供 AI 分析的 Dota 2 畫面。");
            scanning_.store(false);
            BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
            return nullptr;
        }

        // Run local CV on the full uncompacted capture (preserves ultrawide hero_select / sideshow detection),
        // then optionally compact only the JPEG copy sent to Vision AI.
        RgbaImage visionImg = capture.img;
        RgbaImage aiImg = set.smart_crop ? CompactUltrawideDota(visionImg) : visionImg;
        std::vector<uint8_t> jpegBytes;
        SaveScanJpeg(aiImg, "", jpegBytes);
        auto det = vision_.Analyze(visionImg, db_, false);
        json metaPayload = nullptr;
        bool aiColSynced = false;
        if (det.hero_challenge_detected) {
            aiColSynced = collection_store_.SyncHeroesWon(det.hero_challenge_won, db_);
        }
        if (det.strange_exchange_detected && !det.hero_challenge_detected) {
            metaPayload = SetMetaUnlocked(det.detected_unlocked_nodes);
            std::lock_guard<std::mutex> lk(liveMu_);
            exchange_has_unspent_ = det.strange_exchange_has_unspent;
        }
        auto st = run_store_.Snapshot();
        auto preview = BuildLocalAdvice(det, db_, st, scanId, capture.source, aiImg.w, aiImg.h, false, lang,
                                        meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType(), &collection_store_);
        std::string ctxNote = userNote;
        if (!ctxNote.empty()) ctxNote += "\n";
        ctxNote += std::string(Tr(lang, "Текущий локальный алгоритм советует: ", "Current local heuristic recommends: ", "当前本地引擎建议：", "目前本地引擎建議：")) + preview.value("headline", "");

        json res;
        if (!analyzeAi_(jpegBytes, aiImg.w, aiImg.h, db_, AiState(det, st, meta_store_), set, scanId, ctxNote, res, outErr)) {
            scanning_.store(false);
            BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
            return nullptr;
        }

        KeepShopOffers(res, preview, lang);
        for (const auto& field : preview.items()) {
            if (field.key().starts_with("detected_") || field.key() == "skill_point_ready" ||
                field.key() == "target_build" || field.key() == "draft_analysis" || field.key() == "skill_advice") res[field.key()] = field.value();
        }
        res["capture_source"] = capture.source;
        if (!det.strange_exchange_detected) {
            run_store_.RecordScan(res, set.auto_sync_inventory, false, false);
        }
        {
            std::lock_guard lock(liveMu_);
            ai_pinned_sig_ = res.value("engine", "") == "ai" ? ModalSignature(det) : std::string{};
        }
        scanning_.store(false);
        auto env = StateEnvelope();
        env["scan"] = res;
        if (!metaPayload.is_null()) env["meta_tree"] = metaPayload;
        if (aiColSynced) BroadcastWs("collection_updated", GetCollectionJson());
        BroadcastWs("scan_result", env);
        NotifyUi();
        return env;
    } catch (const std::exception& e) {
        scanning_.store(false);
        outErr = e.what();
        BroadcastWs("scan_error", {{"scan_id", scanId}, {"error", outErr}});
        return nullptr;
    }
}

void AppCore::TriggerHotkeyScan() {
    std::lock_guard lock(hotkeyWorkerMu_);
    if (!running_ || hotkeyBusy_.exchange(true)) return;
    if (hotkeyWorker_.joinable()) hotkeyWorker_.join();
    hotkeyWorker_ = std::thread([this] {
        try {
            std::string error;
            RunManualScan("hotkey", "", nullptr, "", error);
        } catch (const std::exception& e) {
            LogError(e.what());
        }
        hotkeyBusy_ = false;
    });
}

// --- Winsock2 HTTP/1.1 & WebSocket Client Handler ---

void AppCore::HandleClientSocket(uintptr_t rawSock) {
    SOCKET s = (SOCKET)rawSock;
    std::string req;
    char buf[8192];
    size_t hdrEnd = std::string::npos;
    while (req.size() < 16384) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) {
            return;
        }
        req.append(buf, (size_t)n);
        hdrEnd = req.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) break;
    }
    if (hdrEnd == std::string::npos) {
        return;
    }

    size_t firstLineEnd = req.find("\r\n");
    std::string reqLine = req.substr(0, firstLineEnd);
    std::istringstream rl(reqLine);
    std::string method, target, ver;
    rl >> method >> target >> ver;
    if (target.empty() || target.front() != '/' || ver != "HTTP/1.1") {
        SendErrorJson(s, 400, "Invalid request line");
        return;
    }

    static const std::set<std::string> kSingletonHeaders = {
        "host", "content-length", "transfer-encoding", "origin", "content-type",
        "upgrade", "sec-websocket-key", "sec-websocket-version", "authorization"
    };
    std::map<std::string, std::string> headers;
    size_t pos = firstLineEnd + 2;
    while (pos < hdrEnd) {
        size_t le = req.find("\r\n", pos);
        if (le == std::string::npos || le > hdrEnd) le = hdrEnd;
        size_t col = req.find(':', pos);
        if (col != std::string::npos && col < le) {
            std::string k = ToLowerAscii(Trim(req.substr(pos, col - pos)));
            std::string v = Trim(req.substr(col + 1, le - col - 1));
            if (headers.contains(k)) {
                if (kSingletonHeaders.contains(k)) {
                    SendErrorJson(s, 400, "Duplicate HTTP header");
                    return;
                }
                headers[k] += (k == "cookie" ? "; " : ", ") + v;
            } else {
                headers[k] = v;
            }
        }
        pos = le + 2;
    }

    sockaddr_in peer{}, bound{};
    int len = sizeof(peer);
    if (getpeername(s, (sockaddr*)&peer, &len) || getsockname(s, (sockaddr*)&bound, &len)) return;
    bool local = (ntohl(peer.sin_addr.s_addr) >> 24) == 127;
    char ip[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &bound.sin_addr, ip, sizeof(ip));
    std::string port = ":" + std::to_string(ntohs(bound.sin_port));
    std::string host = ToLowerAscii(headers["host"]);
    bool validHost = host == std::string(ip) + port || (local && host == "localhost" + port);
    if (!validHost || (headers.contains("origin") && ToLowerAscii(headers["origin"]) != "http://" + host)) {
        SendErrorJson(s, 403, "Untrusted origin");
        return;
    }
    std::string route = target.substr(0, target.find('?'));
    if (!local && (route.starts_with("/api/desktop/") || route.starts_with("/api/update/"))) {
        SendErrorJson(s, 403, "Desktop control is local");
        return;
    }
    if (headers.contains("upgrade")) {
        if (method != "GET" || route != "/ws" || ToLowerAscii(headers["upgrade"]) != "websocket" ||
            headers["sec-websocket-version"] != "13" || headers["sec-websocket-key"].size() != 24) {
            SendErrorJson(s, 400, "Invalid WebSocket handshake");
            return;
        }
        HandleWebSocket(rawSock, headers["sec-websocket-key"]);
        return;
    }
    size_t contentLen = 0;
    if (headers.contains("transfer-encoding")) {
        SendErrorJson(s, 400, "Unsupported transfer encoding");
        return;
    }
    if (headers.contains("content-length")) {
        const auto& value = headers["content-length"];
        auto result = std::from_chars(value.data(), value.data() + value.size(), contentLen);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
            SendErrorJson(s, 400, "Invalid length");
            return;
        }
    }
    std::string body = req.substr(hdrEnd + 4);
    if (contentLen > (route == "/api/scan/upload" ? 12u << 20 : 64u << 10)) {
        SendErrorJson(s, 413, "Payload too large");

        return;
    }
    while (body.size() < contentLen) {
        int n = recv(s, buf, (int)std::min<size_t>(sizeof(buf), contentLen - body.size()), 0);
        if (n <= 0) break;
        body.append(buf, (size_t)n);
    }

    if (body.size() != contentLen) {
        SendErrorJson(s, 400, "Incomplete body");
        return;
    }
    if (method == "POST" && route != "/api/scan/upload") {
        auto parsed = json::parse(body, nullptr, false);
        if (!parsed.is_object() || !ToLowerAscii(headers["content-type"]).starts_with("application/json")) {
            SendErrorJson(s, 400, "Expected JSON object");
            return;
        }
    }
    if (route.starts_with("/api/") && route != "/api/health" && route != "/api/desktop/quit" && route != "/api/desktop/status" && !db_ready_) {
        SendErrorJson(s, 503, "Game database unavailable");
        return;
    }
    try {
        HandleHttp(rawSock, method, target, headers, body, host);
    } catch (const StateConflict& e) {
        SendErrorJson(s, 409, e.what());
    } catch (const std::invalid_argument& e) {
        SendErrorJson(s, 400, e.what());
    } catch (const json::exception&) {
        SendErrorJson(s, 400, "Invalid field type or missing field");
    } catch (const std::exception& e) {
        LogError(std::string("HTTP handler exception: ") + e.what());
        SendErrorJson(s, 500, e.what());
    } catch (...) {
        SendErrorJson(s, 500, "Internal error");
    }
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
    if (!SendAll(s, resp.data(), resp.size())) {
        return;
    }

    DWORD tv = 60000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));

    auto peer = std::make_shared<WsPeer>();
    peer->socket = rawSock;
    {
        std::lock_guard lock(wsMu_);
        ws_clients_.push_back(peer);
    }
    struct Unregister {
        AppCore& core;
        std::shared_ptr<WsPeer> peer;
        ~Unregister() {
            {
                std::lock_guard lock(core.wsMu_);
                std::erase(core.ws_clients_, peer);
            }
            core.NotifyUi();
        }
    } unregister{*this, peer};
    peer->Enqueue("connected", json({{"event", "connected"}, {"data", StateEnvelope()}}).dump(-1, ' ', false, json::error_handler_t::replace));
    std::jthread writer([peer](std::stop_token stop) {
        std::unique_lock lock(peer->mutex);
        while (!stop.stop_requested() && !peer->stopped) {
            peer->changed.wait(lock, stop, [&] { return peer->stopped || !peer->queue.empty(); });
            if (peer->stopped || stop.stop_requested()) break;
            if (peer->queue.empty()) continue;
            auto msg = std::move(peer->queue.front());
            peer->queue.pop_front();
            lock.unlock();
            if (!SendWsFrame((SOCKET)peer->socket, msg.payload, msg.opcode)) {
                lock.lock();
                peer->stopped = true;
                lock.unlock();
                shutdown((SOCKET)peer->socket, SD_BOTH);
                return;
            }
            lock.lock();
        }
    });
    NotifyUi();

    // Poll-backed exact reader so AppCore::Stop() and failed writers wake half-open sockets within <=200ms (never 60s hang!).
    auto recvExact = [&](void* dst, size_t need, double idleTimeoutSec = 60.0) -> bool {
        uint8_t* p = static_cast<uint8_t*>(dst);
        size_t got = 0;
        const double deadline = MonotonicSec() + idleTimeoutSec;
        while (got < need) {
            if (!running_.load()) return false;
            {
                std::lock_guard plk(peer->mutex);
                if (peer->stopped) return false;
            }
            double rem = deadline - MonotonicSec();
            if (rem <= 0.0) return false;
            fd_set rd;
            FD_ZERO(&rd);
            FD_SET(s, &rd);
            timeval to{};
            to.tv_sec = 0;
            to.tv_usec = (long)std::min<double>(200000.0, rem * 1000000.0);
            int sel = select(0, &rd, nullptr, nullptr, &to);
            if (sel < 0) return false;
            if (sel == 0) continue;
            int n = recv(s, reinterpret_cast<char*>(p + got), (int)(need - got), 0);
            if (n <= 0) return false;
            got += (size_t)n;
        }
        return true;
    };

    // Read incoming client frames (ping JSON, WS ping/pong, close, fragmented text)
    uint8_t hdr[2];
    bool inFragment = false;
    bool peerClosed = false;
    uint8_t fragOpcode = 0;
    std::string fragBuf;
    while (running_.load()) {
        if (!recvExact(hdr, 2)) break;
        bool fin = (hdr[0] & 0x80) != 0;
        uint8_t op = hdr[0] & 0x0f;
        bool masked = (hdr[1] & 0x80) != 0;
        uint64_t plen = hdr[1] & 0x7f;
        if (plen == 126) {
            uint8_t ext[2];
            if (!recvExact(ext, 2, 10.0)) break;
            plen = ((uint64_t)ext[0] << 8) | ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (!recvExact(ext, 8, 10.0)) break;
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | ext[i];
        }
        const bool isCtrl = (op & 8) != 0;
        const bool validOp = (op == 0x0 || op == 0x1 || op == 0x2 || op == 0x8 || op == 0x9 || op == 0xA);
        if (!masked || (hdr[0] & 0x70) || !validOp || plen > 65536 || (isCtrl && (!fin || plen > 125))) break;
        uint8_t maskKey[4]{};
        if (!recvExact(maskKey, 4, 10.0)) break;
        std::string payload((size_t)plen, '\0');
        if (plen > 0 && !recvExact(payload.data(), (size_t)plen, 10.0)) break;
        for (size_t i = 0; i < payload.size(); i++) payload[i] ^= (char)maskKey[i & 3];

        if (op == 0x8) {
            peerClosed = true;
            break;
        }
        if (op == 0x9) {
            peer->Enqueue("pong", payload, 0xA);
            continue;
        }
        if (op == 0xA) continue;
        if (op == 0x0) {
            if (!inFragment || fragBuf.size() + payload.size() > 65536) break;
            fragBuf += payload;
            if (!fin) continue;
            op = fragOpcode;
            payload = std::move(fragBuf);
            fragBuf.clear();
            inFragment = false;
        } else if (!fin) {
            if (inFragment) break;
            inFragment = true;
            fragOpcode = op;
            fragBuf = std::move(payload);
            continue;
        } else if (inFragment) {
            break;
        }
        if (op == 0x1 && payload.find("\"ping\"") != std::string::npos) {
            peer->Enqueue("pong", "{\"event\":\"pong\",\"data\":{}}");
        }
    }

    writer.request_stop();
    peer->changed.notify_one();
    if (writer.joinable()) writer.join();
    if (peerClosed) SendWsFrame(s, "", 0x8);
}

void AppCore::HandleHttp(uintptr_t rawSock, const std::string& method, const std::string& rawTarget,
                         const std::map<std::string, std::string>& headers, const std::string& body,
                         const std::string& validatedAuthority) {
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

    auto parseBodyJson = [&]() { return json::parse(body); };

    // --- API Routes ---
    if (method == "GET" && path == "/api/health") {
        auto set = GetSettings();
        SendJson(s, 200, {
                             {"ok", true},
                             {"version", kAppVersion},
                             {"engine", "native-cpp"},
                             {"db_ready", db_ready_.load()},
                             {"vision_ready", vision_.Ready()},
                             {"vision_error", vision_.ResourceError()},
                             {"db_counts", db_ready_.load() ? db_.Meta().value("counts", json::object()) : json::object()},
                             {"hotkey", HotkeyStatus()},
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
        resp["hotkey"] = HotkeyStatus();
        resp["addresses"] = addrs;
        SendJson(s, 200, resp);
        return;
    }

    if (method == "GET" && path.rfind("/api/hero/", 0) == 0) {
        std::string hid = UrlDecode(path.substr(10), false);
        auto det = db_.BuildHeroDetailJson(hid, GetLang());
        if (det.is_null()) SendErrorJson(s, 404, "Hero not found");
        else SendJson(s, 200, det);
        return;
    }

    if (method == "GET" && path.rfind("/api/item/", 0) == 0) {
        std::string iid = UrlDecode(path.substr(10), false);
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

    if (method == "POST" && (path == "/api/state" || path == "/api/state/apply-strategy" || path == "/api/state/member")) {
        auto bodyJson = parseBodyJson();
        bool member = path == "/api/state/member";
        auto patch = member ? json::object() : bodyJson;
        static const std::set<std::string> editable = {"hero_id", "allies", "difficulty", "strategy_id", "strategy_name", "strategy_summary", "strategy_notes", "strategy_priorities", "wishlist_items", "wishlist_souvenirs", "banned_items", "inventory", "owned_souvenirs", "skill_augment_boosts"};
        auto validId = [&](const std::string& key, const std::string& id) {
            if (key == "allies" || key == "hero_id") return db_.FindHero(id) != nullptr;
            if (key == "skill_augment_boosts") return id == "Q" || id == "W" || id == "E" || id == "R";
            if (key == "owned_souvenirs" || key == "wishlist_souvenirs") return db_.FindSouvenir(id) != nullptr;
            return db_.FindItem(id) != nullptr;
        };
        for (const auto& x : patch.items()) {
            if (!editable.contains(x.key())) throw std::invalid_argument("Unknown or read-only field");
            if (x.key() == "hero_id" && (!x.value().is_string() || (!x.value().get<std::string>().empty() && !validId(x.key(), x.value()))))
                throw std::invalid_argument("Invalid hero");
            if (x.value().is_array() && x.key() != "strategy_priorities")
                for (const auto& id : x.value())
                    if (!id.is_string() || !validId(x.key(), id)) throw std::invalid_argument("Invalid catalogue ID");
        }
        run_store_.Update(patch, [&](json& next) {
            if (member) {
                std::string field = bodyJson.at("field").get<std::string>(), id = bodyJson.at("id").get<std::string>();
                bool enabled = bodyJson.at("enabled").get<bool>();
                static const std::set<std::string> sets = {"allies", "wishlist_items", "wishlist_souvenirs", "banned_items", "skill_augment_boosts"};
                if (!sets.contains(field) || !validId(field, id)) throw std::invalid_argument("Invalid membership");
                auto& list = next.at(field);
                auto it = std::find(list.begin(), list.end(), id);
                if (enabled && it == list.end()) {
                    if (field == "allies" && list.size() >= 3) list.erase(list.begin());
                    list.push_back(id);
                    if (field == "banned_items") {
                        auto& wish = next["wishlist_items"];
                        wish.erase(std::remove(wish.begin(), wish.end(), json(id)), wish.end());
                    } else if (field == "wishlist_items") {
                        auto& ban = next["banned_items"];
                        ban.erase(std::remove(ban.begin(), ban.end(), json(id)), ban.end());
                    }
                } else if (!enabled && it != list.end())
                    list.erase(it);
            }
            // Ensure the selected main hero is never left stranded inside allies.
            const std::string curHero = next.value("hero_id", "");
            if (!curHero.empty() && next.contains("allies") && next["allies"].is_array()) {
                auto& allies = next["allies"];
                allies.erase(std::remove(allies.begin(), allies.end(), json(curHero)), allies.end());
            }
            next["target_build"] = json::array();
            if (!next.value("hero_id", "").empty()) {
                auto advice = BuildLocalAdvice(LocalDetection{}, db_, next, "", "manual", 0, 0, false, GetLang(), meta_store_.GetUnlocked(), meta_store_.GetSelectedBuildType());
                next["target_build"] = advice.at("target_build");
            }
        });
        // A pin or wishlist change can reorder offers on an otherwise static frame.
        // Keep the modal signature so the phone does not vibrate a second time.
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_sig_.clear();
        }
        auto env = StateEnvelope();
        BroadcastWs("state_updated", env);
        if (patch.contains("hero_id")) {
            BroadcastWs("meta_updated", GetMetaTreeJson());
            NotifyUi();
        }
        SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/state/reset") {
        auto j = parseBodyJson();
        const bool keepHero = j.at("keep_hero").get<bool>();
        if (!history_store_.FinalizeCurrentRun("finished", db_, false, nullptr).empty()) {
            BroadcastWs("history_updated", GetHistoryJson());
        }
        ClearAdvisorOverlay();
        run_store_.ResetRun(keepHero);
        {
            std::lock_guard<std::mutex> lk(liveMu_);
            last_live_sig_.clear();
        }
        auto env = StateEnvelope();
        BroadcastWs("state_updated", env);
        if (!keepHero) BroadcastWs("meta_updated", GetMetaTreeJson());
        NotifyUi();
        SendJson(s, 200, env);
        return;
    }

    if (method == "POST" && path == "/api/live/toggle") {
        auto j = parseBodyJson();
        if (j.contains("paused") && !j["paused"].is_boolean()) throw std::invalid_argument("Invalid pause flag");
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
        SendJson(s, 200, {{"settings", set.PublicJson()}, {"hotkey", HotkeyStatus()}, {"addresses", addrs}});
        return;
    }

    if (method == "POST" && path == "/api/settings") {
        auto patch = parseBodyJson();
        static const std::set<std::string> mobile = {"language", "live_watch", "live_interval_sec", "hotkey", "openai_model"};
        for (auto it = patch.begin(); it != patch.end(); ++it)
            if (!mobile.contains(it.key())) {
                SendErrorJson(s, 403, "Setting is desktop-only");
                return;
            }
        for (const auto& field : patch.items()) {
            const auto& key = field.key();
            if (key == "live_interval_sec") {
                if (!field.value().is_number() || field.value() < 0.5 || field.value() > 5.0) throw std::invalid_argument("Invalid scan interval");
            } else if (key == "live_watch") {
                if (!field.value().is_boolean()) throw std::invalid_argument("Invalid live setting");
            } else if (!field.value().is_string() || field.value().get_ref<const std::string&>().size() > 128)
                throw std::invalid_argument("Invalid setting");
        }
        if (patch.contains("hotkey")) {
            UINT mod = 0, vk = 0;
            if (!ParseHotkey(patch["hotkey"], mod, vk)) throw std::invalid_argument("Invalid hotkey");
        }
        UpdateSettings(patch);
        auto set = GetSettings();
        SendJson(s, 200, {{"settings", set.PublicJson()}, {"hotkey", HotkeyStatus()}});
        return;
    }

    if (method == "GET" && path == "/api/meta/tree") {
        SendJson(s, 200, GetMetaTreeJson());
        return;
    }

    if (method == "POST" && path == "/api/meta/progress") {
        auto j = parseBodyJson();
        if (j.contains("node_id")) {
            SendJson(s, 200, ChangeMetaNode(j.at("node_id").get<std::string>(), j.at("enabled").get<bool>()));
            return;
        }
        if (j.value("reset", false)) {
            SendJson(s, 200, SetMetaUnlocked({}));
            return;
        }
        if (!j.contains("expected_unlocked") || !j["expected_unlocked"].is_array()) throw StateConflict("Refresh the tree or update individual nodes");
        const auto expected = j["expected_unlocked"].get<std::set<std::string>>();
        if (!j.contains("unlocked_nodes") || !j["unlocked_nodes"].is_array()) throw std::invalid_argument("Missing unlocked_nodes");
        std::vector<std::string> ids;
        if (j.contains("unlocked_nodes") && j["unlocked_nodes"].is_array())
            for (const auto& x : j["unlocked_nodes"]) {
                if (!x.is_string() || !db_.Blessings()["nodes"].contains(x.get<std::string>())) throw std::invalid_argument("Invalid node");
                ids.push_back(x.get<std::string>());
            }
        SendJson(s, 200, SetMetaUnlocked(ids, &expected));
        return;
    }

    if (method == "POST" && path == "/api/meta/profile") {
        auto j = parseBodyJson();
        std::string hid = j.value("hero_id", meta_store_.GetSelectedHero());
        std::string btype = j.value("build_type", meta_store_.GetSelectedBuildType());
        static const std::set<std::string> validBuilds = {"auto", "hybrid", "magic", "physical", "tank", "support"};
        if ((!hid.empty() && !db_.FindHero(hid)) || !validBuilds.contains(btype)) throw std::invalid_argument("Invalid hero or build profile");
        SendJson(s, 200, SetMetaProfile(hid, btype));
        return;
    }

    if (method == "GET" && path == "/api/collection") {
        SendJson(s, 200, GetCollectionJson());
        return;
    }

    if (method == "POST" && path == "/api/collection/hunt") {
        auto j = parseBodyJson();
        if (!j.contains("enabled") || !j["enabled"].is_boolean()) throw std::invalid_argument("Missing enabled boolean");
        SendJson(s, 200, SetHuntMode(j["enabled"].get<bool>()));
        return;
    }

    if (method == "POST" && path == "/api/collection/toggle") {
        auto j = parseBodyJson();
        std::string cat = j.value("category", "");
        std::string id = j.value("id", "");
        if (cat.empty() || id.empty() || id.size() > 128) throw std::invalid_argument("Invalid collection item");
        bool ok = false;
        auto payload = ToggleCollectionItem(cat, id, ok);
        if (!ok) {
            SendErrorJson(s, 400, "Unknown collection item or category");
            return;
        }
        SendJson(s, 200, payload);
        return;
    }

    if (method == "GET" && path == "/api/history") {
        SendJson(s, 200, GetHistoryJson());
        return;
    }

    if (method == "POST" && path == "/api/history/mark") {
        auto j = parseBodyJson();
        std::string id = j.value("id", "current");
        std::string outcome = j.value("outcome", "");
        if (outcome != "win" && outcome != "loss" && outcome != "finished") throw std::invalid_argument("Invalid outcome");
        bool ok = false;
        auto payload = MarkRunOutcome(id, outcome, ok);
        if (!ok) {
            SendErrorJson(s, 404, "No matching run found");
            return;
        }
        SendJson(s, 200, payload);
        return;
    }

    if (method == "POST" && path == "/api/history/delete") {
        auto j = parseBodyJson();
        std::string id = j.value("id", "");
        if (id.empty() || id.size() > 64) throw std::invalid_argument("Missing run id");
        bool ok = false;
        auto payload = DeleteRunRecord(id, ok);
        if (!ok) {
            SendErrorJson(s, 404, "Run not found");
            return;
        }
        SendJson(s, 200, payload);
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
                             {"port_status", PortStatusJson(ps)},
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
        SendJson(s, 200, PortStatusJson(ps));
        return;
    }

    if (method == "POST" && path == "/api/desktop/autostart") {
        auto j = parseBodyJson();
        bool en = SetAutostart(j.at("enabled").get<bool>());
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
        RequestQuit();
        SendJson(s, 200, {{"ok", true}});
        return;
    }

    if (method == "GET" && path == "/api/update/check") {
        SendJson(s, 200, CheckUpdatesNow().ToJson());
        return;
    }

    if (method == "GET" && path == "/api/qr.svg") {
        std::string u = query.count("url") ? query["url"] : ("http://127.0.0.1:" + std::to_string(GetSettings().port));
        std::string svg = GenerateQrSvg(u);
        SendHttpResponse(s, 200, "OK", "image/svg+xml", svg.data(), svg.size());
        return;
    }

    if (method == "GET") {
        std::string rel = path == "/" ? "index.html" : UrlDecode(path.substr(1), false);
        std::filesystem::path root;
        if (PublicWebFile(rel))
            root = WebDir();
        else if (rel.starts_with("icons/") && rel.ends_with(".png")) {
            rel.erase(0, 6);
            root = IconsDir();
        } else if (rel.starts_with("scans/") && rel.ends_with(".jpg")) {
            rel.erase(0, 6);
            root = ScansDir();
        }
        std::vector<uint8_t> bytes;
        if (!root.empty() && ReadPublishedFile(root, rel, bytes)) {
            const auto authority = rel == "index.html" ? std::string_view(validatedAuthority) : std::string_view{};
            SendHttpResponse(s, 200, "OK", ContentTypeForExt(std::filesystem::path(rel).extension().string()),
                             bytes.data(), bytes.size(), "", authority);
            return;
        }
    }
    SendErrorJson(s, 404, "Not found");
}

}  // namespace dh
