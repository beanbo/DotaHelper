#include "net_client.h"

#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <cmath>

namespace dh {

namespace {

void ParseSemver(const std::string& s, int v[3]) {
    v[0] = v[1] = v[2] = 0;
    int idx = 0;
    size_t i = 0;
    while (i < s.size() && idx < 3) {
        while (i < s.size() && (s[i] < '0' || s[i] > '9')) i++;
        if (i >= s.size()) break;
        int num = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            num = num * 10 + (s[i] - '0');
            i++;
        }
        v[idx++] = num;
    }
}

bool IsNewerSemver(const std::string& cand, const std::string& cur) {
    int a[3], b[3];
    ParseSemver(cand, a);
    ParseSemver(cur, b);
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return false;
}

bool WinHttpRequest(const std::wstring& method, const std::wstring& url,
                    const std::wstring& extraHeaders, const std::string* postBody,
                    const std::string& proxyUtf8, DWORD timeoutMs, size_t maxBytes,
                    DWORD& outStatus, std::vector<uint8_t>& outBody, std::string& outErr) {
    outStatus = 0;
    outBody.clear();
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{}, path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)std::size(host) - 1;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)std::size(path) - 1;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) {
        outErr = "Invalid URL";
        return false;
    }

    bool https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    DWORD accessType = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
    std::wstring proxyW;
    if (!Trim(proxyUtf8).empty()) {
        std::string p = Trim(proxyUtf8);
        auto pos = p.find("://");
        if (pos != std::string::npos) p = p.substr(pos + 3);
        proxyW = Utf8ToWide(p);
        accessType = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
    }

    std::wstring ua = L"DotaHelper/" + Utf8ToWide(kAppVersion);
    HINTERNET hSess = WinHttpOpen(ua.c_str(), accessType,
                                  proxyW.empty() ? WINHTTP_NO_PROXY_NAME : proxyW.c_str(),
                                  WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) { outErr = "WinHttpOpen failed"; return false; }
    WinHttpSetTimeouts(hSess, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    bool ok = false;
    HINTERNET hConn = WinHttpConnect(hSess, host, uc.nPort, 0);
    if (hConn) {
        DWORD flags = https ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConn, method.c_str(), path, nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (hReq) {
            DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
            WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
            const void* bodyPtr = (postBody && !postBody->empty()) ? postBody->data() : WINHTTP_NO_REQUEST_DATA;
            DWORD bodyLen = (postBody && !postBody->empty()) ? (DWORD)postBody->size() : 0;
            LPCWSTR hdrPtr = extraHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extraHeaders.c_str();
            DWORD hdrLen = extraHeaders.empty() ? 0 : (DWORD)extraHeaders.size();

            if (WinHttpSendRequest(hReq, hdrPtr, hdrLen, (LPVOID)bodyPtr, bodyLen, bodyLen, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD sz = sizeof(outStatus);
                WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &sz, WINHTTP_NO_HEADER_INDEX);
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(hReq, &avail) || avail == 0) { ok = true; break; }
                    if (outBody.size() + avail > maxBytes) { outErr = "Response exceeded size limit"; break; }
                    size_t at = outBody.size();
                    outBody.resize(at + avail);
                    DWORD got = 0;
                    if (!WinHttpReadData(hReq, outBody.data() + at, avail, &got)) { outErr = "Failed to read response"; break; }
                    outBody.resize(at + got);
                }
            } else {
                outErr = "WinHTTP network error (" + std::to_string(GetLastError()) + ")";
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConn);
    }
    WinHttpCloseHandle(hSess);
    return ok;
}

}  // namespace

json UpdateInfo::ToJson() const {
    return {
        {"available", available},
        {"current_version", current_version},
        {"latest_version", latest_version},
        {"release_url", release_url.empty() ? ("https://github.com/" + std::string(kGithubRepo) + "/releases") : release_url},
        {"download_url", download_url.empty() ? json(nullptr) : json(download_url)},
        {"asset_name", asset_name.empty() ? json(nullptr) : json(asset_name)},
        {"asset_size_mb", asset_size_mb > 0.0 ? json(asset_size_mb) : json(nullptr)},
        {"notes", notes},
        {"is_frozen", true},
        {"error", error.empty() ? json(nullptr) : json(error)},
    };
}

UpdateInfo CheckForUpdates(const std::string& repo, const std::string& curVer, Lang lang) {
    UpdateInfo info;
    info.checked = true;
    info.current_version = curVer;
    info.latest_version = curVer;
    info.release_url = "https://github.com/" + repo + "/releases";

    std::wstring url = L"https://api.github.com/repos/" + Utf8ToWide(repo) + L"/releases/latest";
    std::wstring hdrs = L"Accept: application/vnd.github+json\r\n";
    DWORD status = 0;
    std::vector<uint8_t> body;
    std::string err;
    if (!WinHttpRequest(L"GET", url, hdrs, nullptr, "", 9000, 2u << 20, status, body, err)) {
        info.error = std::string(Tr(lang, "Не удалось проверить обновления: ", "Failed to check for updates: ", "检查更新失败：", "檢查更新失敗：")) + err;
        return info;
    }
    if (status == 404) {
        info.error = Tr(lang, "Релизы на GitHub ещё не опубликованы.", "No GitHub releases published yet.", "GitHub 尚未发布正式版本。", "GitHub 尚未發佈正式版本。");
        return info;
    }
    if (status != 200) {
        info.error = std::string(Tr(lang, "GitHub вернул код ", "GitHub returned HTTP ", "GitHub 返回状态码 ", "GitHub 回傳狀態碼 ")) + std::to_string(status);
        return info;
    }
    try {
        auto j = json::parse(body.begin(), body.end());
        std::string tag = Trim(j.value("tag_name", ""));
        if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
        if (!tag.empty()) info.latest_version = tag;
        info.available = IsNewerSemver(info.latest_version, curVer);
        info.release_url = j.value("html_url", info.release_url);
        info.notes = TruncateUtf8(Trim(j.value("body", "")), 1200);
        if (j.contains("assets") && j["assets"].is_array()) {
            for (const auto& a : j["assets"]) {
                std::string nm = a.value("name", "");
                std::string low = ToLowerAscii(nm);
                if (low.size() > 4 && low.compare(low.size() - 4, 4, ".exe") == 0 &&
                    (low.find("setup") != std::string::npos || low.find("dotahelper") != std::string::npos)) {
                    info.asset_name = nm;
                    info.download_url = a.value("browser_download_url", "");
                    int64_t sz = a.value("size", (int64_t)0);
                    info.asset_size_mb = sz > 0 ? std::round((double)sz / (1024.0 * 1024.0) * 10.0) / 10.0 : 0.0;
                    break;
                }
            }
        }
    } catch (const std::exception& e) {
        info.error = std::string(Tr(lang, "Ошибка разбора ответа GitHub: ", "Failed to parse GitHub response: ", "解析 GitHub 响应失败：", "解析 GitHub 回應失敗：")) + e.what();
    }
    return info;
}

bool DownloadAndLaunchInstaller(const std::string& downloadUrl, const std::string& assetName, std::string& outErr, Lang lang) {
    if (downloadUrl.rfind("https://github.com/", 0) != 0) {
        outErr = Tr(lang,
                    "Некорректная ссылка на установочник (ожидается https://github.com/...)",
                    "Invalid installer URL (expected https://github.com/...)",
                    "安装程序链接无效（应为 https://github.com/...）",
                    "安裝程式連結無效（應為 https://github.com/...）");
        return false;
    }
    DWORD status = 0;
    std::vector<uint8_t> data;
    if (!WinHttpRequest(L"GET", Utf8ToWide(downloadUrl), L"", nullptr, "", 180000, 160u << 20, status, data, outErr) ||
        status != 200 || data.size() < 500000) {
        if (outErr.empty())
            outErr = std::string(Tr(lang, "Не удалось скачать установочник (HTTP ", "Failed to download installer (HTTP ", "下载安装程序失败 (HTTP ", "下載安裝程式失敗 (HTTP ")) + std::to_string(status) + ")";
        return false;
    }
    wchar_t tmpDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    std::filesystem::path dir = std::filesystem::path(tmpDir) / L"DotaHelperUpdate";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string safe = assetName.empty() ? "DotaHelperSetup.exe" : assetName;
    for (char& c : safe) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) c = '_';
    }
    auto target = dir / Utf8ToWide(safe);
    std::filesystem::remove(target, ec);
    if (!WriteFileBytes(target, data.data(), data.size())) {
        outErr = Tr(lang, "Не удалось записать установочник на диск", "Failed to save installer to disk", "无法将安装程序写入磁盘", "無法將安裝程式寫入磁碟");
        return false;
    }

    // Pass matching Inno Setup /LANG flag so the update progress bar matches the active UI language!
    std::wstring langFlag = L"/LANG=english";
    if (lang == Lang::Ru) langFlag = L"/LANG=russian";
    else if (lang == Lang::ZhCn) langFlag = L"/LANG=chinesesimplified";
    else if (lang == Lang::ZhTw) langFlag = L"/LANG=chinesetraditional";

    std::wstring filePath = target.wstring();
    std::wstring params = L"/SILENT /CURRENTUSER /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS " + langFlag;
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = filePath.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        DWORD errCode = GetLastError();
        if (errCode == ERROR_CANCELLED) {
            outErr = Tr(lang, "Установка обновления отменена пользователем.", "Update installation was cancelled.", "已取消安装更新。", "已取消安裝更新。");
        } else {
            outErr = std::string(Tr(lang, "Не удалось запустить установочник (код ", "Failed to launch installer (code ", "无法启动安装程序（错误码 ", "無法啟動安裝程式（錯誤碼 ")) + std::to_string(errCode) + ")";
        }
        return false;
    }
    return true;
}

bool AnalyzeScreenshotWithAi(const std::vector<uint8_t>& jpegBytes, int imgW, int imgH,
                             const GameDatabase& db, const json& runState, const Settings& settings,
                             const std::string& scanId, const std::string& extraNote,
                             json& outResult, std::string& outErr) {
    Lang lang = settings.LangEnum();
    std::string apiKey = Trim(settings.openai_api_key);
    if (apiKey.empty()) {
        outErr = Tr(lang, "Не задан OpenAI API ключ в настройках.", "OpenAI API key is not configured in settings.", "未在设置中填写 OpenAI API Key。", "未在設定中填寫 OpenAI API Key。");
        return false;
    }
    if (jpegBytes.empty()) {
        outErr = Tr(lang, "Нет изображения для анализа ИИ.", "No screenshot available for AI analysis.", "没有可供 AI 分析的截图。", "沒有可供 AI 分析的截圖。");
        return false;
    }

    double t0 = MonotonicSec();
    std::string b64 = Base64Encode(jpegBytes.data(), jpegBytes.size());

    std::string heroId = runState.value("hero_id", "");
    std::string heroName = !heroId.empty() ? db.HeroName(heroId, lang)
                                           : Tr(lang, "Не определён", "Unknown", "未识别", "未識別");
    std::string sysPrompt = Tr(
        lang,
        "Ты грандмастер-помощник по PvE-режиму Dota 2 «Балаган безумия» (Dark Carnival). Отвечай СТРОГО на русском языке в валидном JSON.\n"
        "ЖЁСТКИЕ ПРАВИЛА МЕТЫ:\n"
        "- НИКОГДА не советуй Black King Bar (BKB) и ЛЮБЫЕ Blink Dagger — в PvE они бесполезны!\n"
        "- Всегда приоритет выживаемости (HP, броня, вампиризм) и СКИДКИ 22% в лавке!\n"
        "- По сувенирам: не разбавляй пул, если уже есть 1 сильный сувенир — качай его примочки!\n"
        "Верни JSON строго со схемой:\n"
        "{\"screen_type\":\"shop|souvenir_choice|augment_choice|event_choice|gameplay|other\","
        "\"action_mode\":\"BUY_ITEMS|REROLL_FIRST|SKIP_AND_SAVE|PICK_CARD|SOCKET_AUGMENT\","
        "\"headline\":\"краткий главный совет (до 80 символов)\","
        "\"summary\":\"чёткое объяснение 1-2 предложения\","
        "\"should_reroll\":false,\"reroll_reason\":\"\","
        "\"offers\":[{\"name\":\"название\",\"kind\":\"item|antique|component|souvenir|augment|other\","
        "\"verdict\":\"MUST_BUY|BUY|CONSIDER|SKIP\",\"priority_rank\":1,\"price\":null,\"reason\":\"почему\"}]}",

        "You are a Grandmaster coach for Dota 2 PvE mode 'Midway of Madness' (Dark Carnival). Reply STRICTLY in English as valid JSON.\n"
        "HARD META RULES:\n"
        "- NEVER recommend Black King Bar (BKB) or ANY Blink Dagger — they are useless in PvE!\n"
        "- Always prioritize survivability (HP, armor, lifesteal) and 22% shop DISCOUNTS!\n"
        "- For Souvenirs: do not dilute your augment pool once you have 1 strong souvenir — stack augments on it!\n"
        "Return strict JSON matching this schema:\n"
        "{\"screen_type\":\"shop|souvenir_choice|augment_choice|event_choice|gameplay|other\","
        "\"action_mode\":\"BUY_ITEMS|REROLL_FIRST|SKIP_AND_SAVE|PICK_CARD|SOCKET_AUGMENT\","
        "\"headline\":\"concise main recommendation (<= 80 chars)\","
        "\"summary\":\"clear 1-2 sentence explanation\","
        "\"should_reroll\":false,\"reroll_reason\":\"\","
        "\"offers\":[{\"name\":\"item/card name\",\"kind\":\"item|antique|component|souvenir|augment|other\","
        "\"verdict\":\"MUST_BUY|BUY|CONSIDER|SKIP\",\"priority_rank\":1,\"price\":null,\"reason\":\"why\"}]}",

        "你是 Dota 2 PvE 模式「迷乱奇境」(Midway of Madness / Dark Carnival) 的大师级助手。请严格使用简体中文返回合法 JSON。\n"
        "核心版本铁律：\n"
        "- 绝不推荐黑皇杖 (BKB) 或任何闪烁匕首（跳刀）——在 PvE 中毫无用处！\n"
        "- 始终优先保证生存（生命、护甲、吸血）并优先拿下商店 22% 折扣商品！\n"
        "- 纪念品策略：拿到 1 个强力核心纪念品后不要稀释强化池，集中给它叠强化！\n"
        "严格按以下 JSON 结构返回：\n"
        "{\"screen_type\":\"shop|souvenir_choice|augment_choice|event_choice|gameplay|other\","
        "\"action_mode\":\"BUY_ITEMS|REROLL_FIRST|SKIP_AND_SAVE|PICK_CARD|SOCKET_AUGMENT\","
        "\"headline\":\"简短核心建议（不超过 40 字）\","
        "\"summary\":\"清晰解释 1-2 句话\","
        "\"should_reroll\":false,\"reroll_reason\":\"\","
        "\"offers\":[{\"name\":\"物品或选项名称\",\"kind\":\"item|antique|component|souvenir|augment|other\","
        "\"verdict\":\"MUST_BUY|BUY|CONSIDER|SKIP\",\"priority_rank\":1,\"price\":null,\"reason\":\"原因\"}]}",

        "你是 Dota 2 PvE 模式「瘋狂遊樂園」(Midway of Madness / Dark Carnival) 的大師級助手。請嚴格使用繁體中文回傳合法 JSON。\n"
        "核心版本鐵律：\n"
        "- 絕不推薦黑皇杖 (BKB) 或任何閃爍匕首（跳刀）——在 PvE 中毫無用處！\n"
        "- 始終優先保證生存（生命、護甲、吸血）並優先搶下商店 22% 折扣商品！\n"
        "- 紀念品策略：拿到 1 個強力核心紀念品後不要稀釋強化池，集中幫它疊強化！\n"
        "嚴格按以下 JSON 結構回傳：\n"
        "{\"screen_type\":\"shop|souvenir_choice|augment_choice|event_choice|gameplay|other\","
        "\"action_mode\":\"BUY_ITEMS|REROLL_FIRST|SKIP_AND_SAVE|PICK_CARD|SOCKET_AUGMENT\","
        "\"headline\":\"簡短核心建議（不超過 40 字）\","
        "\"summary\":\"清晰解釋 1-2 句話\","
        "\"should_reroll\":false,\"reroll_reason\":\"\","
        "\"offers\":[{\"name\":\"道具或選項名稱\",\"kind\":\"item|antique|component|souvenir|augment|other\","
        "\"verdict\":\"MUST_BUY|BUY|CONSIDER|SKIP\",\"priority_rank\":1,\"price\":null,\"reason\":\"原因\"}]}"
    );

    std::string userTxt = std::string(Tr(lang, "Герой: ", "Hero: ", "英雄：", "英雄：")) + heroName +
                          Tr(lang, "\nЗолото: ", "\nGold: ", "\n金钱：", "\n金錢：") +
                          (runState.contains("gold") && runState["gold"].is_number_integer() ? std::to_string(runState["gold"].get<int>()) : "?") +
                          Tr(lang, "\nЖизни: ", "\nLives: ", "\n生命数：", "\n生命數：") +
                          (runState.contains("lives") && runState["lives"].is_number_integer() ? std::to_string(runState["lives"].get<int>()) : "?") +
                          Tr(lang, "\nИнвентарь: ", "\nInventory: ", "\n物品栏：", "\n物品欄：") +
                          runState.value("inventory", json::array()).dump() +
                          Tr(lang, "\nСувениры: ", "\nSouvenirs: ", "\n纪念品：", "\n紀念品：") +
                          runState.value("owned_souvenirs", json::array()).dump();
    if (!extraNote.empty()) userTxt += std::string(Tr(lang, "\nКонтекст:\n", "\nContext:\n", "\n当前上下文：\n", "\n目前上下文：\n")) + extraNote;

    std::string model = Trim(settings.openai_model);
    if (model.empty()) model = "gpt-6.2-sol";

    json reqJson = {
        {"model", model},
        {"response_format", {{"type", "json_object"}}},
        {"messages", json::array({
            {{"role", "system"}, {"content", sysPrompt}},
            {{"role", "user"}, {"content", json::array({
                {{"type", "text"}, {"text", userTxt}},
                {{"type", "image_url"}, {"image_url", {{"url", "data:image/jpeg;base64," + b64}}}},
            })}},
        })},
    };
    std::string bodyStr = reqJson.dump();
    std::wstring hdrs = L"Content-Type: application/json\r\nAuthorization: Bearer " + Utf8ToWide(apiKey) + L"\r\n";

    DWORD status = 0;
    std::vector<uint8_t> respBytes;
    if (!WinHttpRequest(L"POST", L"https://api.openai.com/v1/chat/completions", hdrs, &bodyStr,
                        settings.openai_proxy, 60000, 4u << 20, status, respBytes, outErr)) {
        return false;
    }
    if (status != 200) {
        std::string errBody((const char*)respBytes.data(), std::min<size_t>(respBytes.size(), 300));
        outErr = "OpenAI HTTP " + std::to_string(status) + ": " + errBody;
        return false;
    }

    try {
        auto resp = json::parse(respBytes.begin(), respBytes.end());
        std::string content = resp["choices"][0]["message"]["content"].get<std::string>();
        auto parsed = json::parse(content);

        // Normalize offers & resolve icons/IDs from local DB
        json offersOut = json::array();
        if (parsed.contains("offers") && parsed["offers"].is_array()) {
            int rank = 1;
            for (const auto& o : parsed["offers"]) {
                std::string nm = o.value("name", "");
                std::string kind = o.value("kind", "other");
                std::string mid;
                json img = nullptr;
                if (kind == "souvenir") {
                    mid = db.MatchSouvenirId(nm);
                    if (auto* s = db.FindSouvenir(mid); s && s->contains("cdn_image")) img = (*s)["cdn_image"];
                } else if (kind == "item" || kind == "antique" || kind == "component") {
                    mid = db.MatchItemId(nm);
                    if (auto* it = db.FindItem(mid); it && it->contains("cdn_image")) img = (*it)["cdn_image"];
                }
                offersOut.push_back({
                    {"name", nm},
                    {"kind", kind},
                    {"verdict", o.value("verdict", "CONSIDER")},
                    {"priority_rank", o.value("priority_rank", rank)},
                    {"price", o.contains("price") ? o["price"] : json(nullptr)},
                    {"reason", o.value("reason", "")},
                    {"builds_into", json::array()},
                    {"upgrade_chain", json::array()},
                    {"benefit_short", ""},
                    {"matched_id", mid.empty() ? json(nullptr) : json(mid)},
                    {"cdn_image", img},
                    {"is_wishlist_direct", false},
                    {"builds_into_wishlist", json::array()},
                });
                rank++;
            }
        }

        double ms = (MonotonicSec() - t0) * 1000.0;
        outResult = {
            {"scan_id", scanId},
            {"created_at", IsoUtcNow()},
            {"model", model},
            {"engine", "ai"},
            {"elapsed_ms", std::round(ms * 10.0) / 10.0},
            {"needs_ai_fallback", false},
            {"capture_source", "dota2_live"},
            {"capture_size", json::array({imgW, imgH})},
            {"image_url", nullptr},
            {"screen_type", parsed.value("screen_type", "other")},
            {"action_mode", parsed.value("action_mode", "PICK_CARD")},
            {"confidence", 0.92},
            {"stage_info", Tr(lang, "ИИ-анализ", "AI Analysis", "AI 分析", "AI 分析")},
            {"headline", parsed.value("headline", std::string(Tr(lang, "Совет ИИ готов", "AI advice ready", "AI 建议已就绪", "AI 建議已就緒")))},
            {"top_pick", !offersOut.empty() ? offersOut[0]["name"] : json(nullptr)},
            {"summary", parsed.value("summary", "")},
            {"should_reroll", parsed.value("should_reroll", false)},
            {"reroll_reason", parsed.value("reroll_reason", "")},
            {"offers", offersOut},
            {"next_steps", json::array()},
        };
        return true;
    } catch (const std::exception& e) {
        outErr = std::string(Tr(lang, "Не удалось разобрать ответ ИИ: ", "Failed to parse AI response: ", "解析 AI 响应失败：", "解析 AI 回應失敗：")) + e.what();
        return false;
    }
}

}  // namespace dh
