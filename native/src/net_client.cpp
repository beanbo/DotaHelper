#include "net_client.h"
#include "http_body.h"

#include <shellapi.h>
#include <winhttp.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>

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
            if (num > (INT_MAX - 9) / 10) return;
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
        if (pos != std::string::npos) {
            if (ToLowerAscii(p.substr(0, pos)) != "http") {
                outErr = "Unsupported proxy scheme. Use an HTTP proxy.";
                return false;
            }
            p = p.substr(pos + 3);
        }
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
    if (!hConn) {
        outErr = "WinHttpConnect failed (" + std::to_string(GetLastError()) + ")";
    } else {
        DWORD flags = https ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConn, method.c_str(), path, nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hReq) {
            outErr = "WinHttpOpenRequest failed (" + std::to_string(GetLastError()) + ")";
        } else {
            DWORD redir = postBody ? WINHTTP_OPTION_REDIRECT_POLICY_NEVER : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
            bool redirectPolicySet = WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir)) != FALSE;
            const void* bodyPtr = (postBody && !postBody->empty()) ? postBody->data() : WINHTTP_NO_REQUEST_DATA;
            DWORD bodyLen = (postBody && !postBody->empty()) ? (DWORD)postBody->size() : 0;
            LPCWSTR hdrPtr = extraHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extraHeaders.c_str();
            DWORD hdrLen = extraHeaders.empty() ? 0 : (DWORD)extraHeaders.size();

            if (redirectPolicySet && WinHttpSendRequest(hReq, hdrPtr, hdrLen, (LPVOID)bodyPtr, bodyLen, bodyLen, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD sz = sizeof(outStatus);
                WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &sz, WINHTTP_NO_HEADER_INDEX);
                DWORD length = 0, lenSize = sizeof(length);
                bool hasLength = WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                                     WINHTTP_HEADER_NAME_BY_INDEX, &length, &lenSize, WINHTTP_NO_HEADER_INDEX) != FALSE;
                ok = ReadResponseBody(maxBytes, hasLength ? std::optional<size_t>(length) : std::nullopt, [&](DWORD& n) { return WinHttpQueryDataAvailable(hReq, &n) != FALSE; }, [&](uint8_t* p, DWORD n, DWORD& got) { return WinHttpReadData(hReq, p, n, &got) != FALSE; }, outBody, outErr);
            } else {
                outErr = "WinHTTP network error (" + std::to_string(GetLastError()) + ")";
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConn);
    }
    WinHttpCloseHandle(hSess);
    if (!ok) outBody.clear();
    return ok;
}

std::string ReadTrustedSignerKey(const std::filesystem::path& file) {
    WINTRUST_FILE_INFO info{};
    info.cbStruct = sizeof(info);
    info.pcwszFilePath = file.c_str();
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &info;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    std::string key;
    if (WinVerifyTrust(nullptr, &policy, &trust) == ERROR_SUCCESS) {
        auto* provider = WTHelperProvDataFromStateData(trust.hWVTStateData);
        auto* signer = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
        if (signer && signer->csCertChain && signer->pasCertChain[0].pCert) {
            const auto& bits = signer->pasCertChain[0].pCert->pCertInfo->SubjectPublicKeyInfo.PublicKey;
            key = Sha256Hex(bits.pbData, bits.cbData);
        }
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &trust);
    return key;
}

std::string CurrentPublisherKey() {
    wchar_t exe[32768]{};
    DWORD length = GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
    if (!length || length >= std::size(exe)) return {};
    return ReadTrustedSignerKey(exe);
}

}  // namespace

std::string VerifiedPublisherKey(const std::filesystem::path& file) { return ReadTrustedSignerKey(file); }

UpdateAction UpdateInfo::Action() const {
    if (!available || !error.empty() || asset_name != "DotaHelperSetup.exe" || asset_bytes <= 0 ||
        digest.size() != 71 || !digest.starts_with("sha256:") ||
        digest.find_first_not_of("0123456789abcdef", 7) != std::string::npos) return UpdateAction::None;

    // Both the browser button and the installer must target the exact official release.
    const std::string prefix = std::string("https://github.com/") + kGithubRepo + "/releases/download/";
    const std::string suffix = latest_version + "/" + asset_name;
    if (latest_version.empty() || latest_version.find_first_not_of("0123456789.") != std::string::npos ||
        (download_url != prefix + "v" + suffix && download_url != prefix + "V" + suffix && download_url != prefix + suffix))
        return UpdateAction::None;
    return trusted_publisher ? UpdateAction::Install : UpdateAction::Download;
}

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
    auto safeStr = [](const json& obj, const char* key, const std::string& def = "") -> std::string {
        if (!obj.is_object()) return def;
        auto it = obj.find(key);
        return (it != obj.end() && it->is_string()) ? it->get<std::string>() : def;
    };
    auto safeI64 = [](const json& obj, const char* key, int64_t def = 0) -> int64_t {
        if (!obj.is_object()) return def;
        auto it = obj.find(key);
        return (it != obj.end() && it->is_number_integer()) ? it->get<int64_t>() : def;
    };
    try {
        auto j = json::parse(body.begin(), body.end());
        if (!j.is_object()) throw std::runtime_error("Expected JSON object");
        std::string rawTag = safeStr(j, "tag_name");
        std::string tag = Trim(rawTag);
        if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
        if (!tag.empty()) info.latest_version = tag;
        info.available = IsNewerSemver(info.latest_version, curVer);
        info.release_url = safeStr(j, "html_url", info.release_url);
        info.notes = TruncateUtf8(Trim(safeStr(j, "body")), 1200);
        if (j.contains("assets") && j["assets"].is_array()) {
            for (const auto& a : j["assets"]) {
                if (!a.is_object()) continue;
                std::string nm = safeStr(a, "name");
                std::string expected = "https://github.com/" + repo + "/releases/download/" + rawTag + "/DotaHelperSetup.exe";
                if (nm == "DotaHelperSetup.exe" && safeStr(a, "browser_download_url") == expected) {
                    info.asset_name = nm;
                    info.download_url = expected;
                    info.digest = safeStr(a, "digest");
                    int64_t sz = safeI64(a, "size", 0);
                    info.asset_bytes = sz;
                    info.asset_size_mb = sz > 0 ? std::round((double)sz / (1024.0 * 1024.0) * 10.0) / 10.0 : 0.0;
                    break;
                }
            }
        }
        // WinVerifyTrust can block. Resolve the button on the update worker, never during painting.
        if (info.Action() != UpdateAction::None) info.trusted_publisher = !CurrentPublisherKey().empty();
    } catch (const std::exception& e) {
        info.available = false;
        info.error = std::string(Tr(lang, "Ошибка разбора ответа GitHub: ", "Failed to parse GitHub response: ", "解析 GitHub 响应失败：", "解析 GitHub 回應失敗：")) + e.what();
    }
    return info;
}

bool ReleaseContentMatches(const UpdateInfo& update, const std::vector<uint8_t>& bytes) {
    return update.asset_bytes > 0 && (uint64_t)update.asset_bytes == bytes.size() &&
           update.digest == "sha256:" + Sha256Hex(bytes.data(), bytes.size());
}
bool DownloadAndLaunchInstaller(const UpdateInfo& update, std::string& outErr, Lang lang) {
    if (update.Action() != UpdateAction::Install) {
        outErr = Tr(lang, "Проверьте выпуск на GitHub.", "Check the release on GitHub.", "请在 GitHub 上查看版本。", "請在 GitHub 上查看版本。");
        return false;
    }
    std::string trustedKey = CurrentPublisherKey();
    if (trustedKey.empty()) {
        outErr = Tr(lang, "Скачайте установщик с GitHub.", "Download the installer from GitHub.", "请从 GitHub 下载安装程序。", "請從 GitHub 下載安裝程式。");
        return false;
    }
    DWORD status = 0;
    std::vector<uint8_t> data;
    if (!WinHttpRequest(L"GET", Utf8ToWide(update.download_url), L"", nullptr, "", 180000, 160u << 20, status, data, outErr) ||
        status != 200 || !ReleaseContentMatches(update, data)) {
        if (outErr.empty())
            outErr = std::string(Tr(lang, "Не удалось скачать установочник (HTTP ", "Failed to download installer (HTTP ", "下载安装程序失败 (HTTP ", "下載安裝程式失敗 (HTTP ")) + std::to_string(status) + ")";
        return false;
    }
    DWORD needed = GetTempPathW(0, nullptr);
    if (needed == 0) {
        outErr = Tr(lang, "Не удалось определить временную папку Windows", "Failed to locate Windows temp directory", "无法定位 Windows 临时目录", "無法定位 Windows 暫存目錄");
        return false;
    }
    std::wstring tmpDir(needed + 1, L'\0');
    DWORD got = GetTempPathW((DWORD)tmpDir.size(), tmpDir.data());
    if (got == 0 || got >= tmpDir.size()) {
        outErr = Tr(lang, "Не удалось определить временную папку Windows", "Failed to locate Windows temp directory", "无法定位 Windows 临时目录", "無法定位 Windows 暫存目錄");
        return false;
    }
    tmpDir.resize(got);
    std::filesystem::path dir = std::filesystem::path(tmpDir) / L"DotaHelperUpdate";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    auto target = dir / (L"DotaHelperSetup-" + Utf8ToWide(RandomHex(16)) + L".exe");
    if (!WriteFileBytes(target, data.data(), data.size())) {
        outErr = Tr(lang, "Не удалось записать установочник на диск", "Failed to save installer to disk", "无法将安装程序写入磁盘", "無法將安裝程式寫入磁碟");
        return false;
    }

    // Hold the verified file against writes and replacement until process creation.
    struct ReadLock {
        HANDLE handle;
        ~ReadLock() {
            if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        }
    };
    ReadLock lock{CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    LARGE_INTEGER written{};
    if (lock.handle == INVALID_HANDLE_VALUE || !GetFileSizeEx(lock.handle, &written) || written.QuadPart != update.asset_bytes ||
        !ReadFileBytes(target, data) || !ReleaseContentMatches(update, data) || VerifiedPublisherKey(target) != trustedKey) {
        if (lock.handle != INVALID_HANDLE_VALUE) {
            CloseHandle(lock.handle);
            lock.handle = INVALID_HANDLE_VALUE;
        }
        std::filesystem::remove(target, ec);
        outErr = Tr(lang, "Проверка установщика не пройдена.", "Installer verification failed.", "安装程序验证失败。", "安裝程式驗證失敗。");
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
        if (lock.handle != INVALID_HANDLE_VALUE) {
            CloseHandle(lock.handle);
            lock.handle = INVALID_HANDLE_VALUE;
        }
        std::filesystem::remove(target, ec);
        if (errCode == ERROR_CANCELLED) {
            outErr = Tr(lang, "Установка обновления отменена пользователем.", "Update installation was cancelled.", "已取消安装更新。", "已取消安裝更新。");
        } else {
            outErr = std::string(Tr(lang, "Не удалось запустить установочник (код ", "Failed to launch installer (code ", "无法启动安装程序（错误码 ", "無法啟動安裝程式（錯誤碼 ")) + std::to_string(errCode) + ")";
        }
        return false;
    }
    return true;
}

json BuildAiContext(const json& state, const std::string& note) {
    json context = json::object();
    for (const char* key : {"hero_id", "allies", "difficulty", "strategy_name", "strategy_summary", "strategy_priorities",
                            "inventory", "owned_souvenirs", "wishlist_items", "wishlist_souvenirs", "target_build", "banned_items", "skill_levels",
                            "skill_augment_boosts", "meta_unlocked", "meta_build_type", "observed", "stage"})
        if (state.contains(key)) context[key] = state.at(key);
    for (const char* key : {"gold", "lives", "gold_observed_at"})
        if (state.contains(key)) context["last_known"][key] = state[key];
    context["note"] = note;
    return context;
}

json BuildVisionRequest(const Settings& settings, const std::string& sysPrompt, const std::string& userTxt, const std::string& b64) {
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
    const bool reasoningModel = model.starts_with("gpt-5") || model.starts_with("gpt-6") ||
                                model.starts_with("o1") || model.starts_with("o3") || model.starts_with("o4");
    if (reasoningModel && !settings.reasoning_effort.empty()) reqJson["reasoning_effort"] = settings.reasoning_effort;
    return reqJson;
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

    std::string sysPrompt = Tr(
        lang,
        "Ты грандмастер-помощник по PvE-режиму Dota 2 «Балаган безумия» (Dark Carnival). Отвечай СТРОГО на русском языке в валидном JSON.\n"
        "ЖЁСТКИЕ ПРАВИЛА МЕТЫ:\n"
        "- НИКОГДА не советуй Black King Bar (BKB) и ЛЮБЫЕ Blink Dagger — в PvE они бесполезны!\n"
        "- Сравни примочки на компонентах с учётом навыка, эффекта, проклятия и доплаты. Учитывай выживаемость и связки.\n"
        "- В лавке включи в offers отдельную примочку и каждый платный сувенир даже при SKIP. Сверь цену на экране. Все покупки вместе должны укладываться в видимое золото. Если цена или баланс неизвестны, не советуй покупку.\n"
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
        "- Compare component augments by skill, stat, curse and premium. Account for survival and synergies.\n"
        "- In shops include the standalone augment and every paid souvenir in offers, even for SKIP. Verify displayed prices. Combined purchases must fit visible gold. Avoid buys with unknown price or balance.\n"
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
        "- 比较配件强化的技能、属性、诅咒及额外花费，考虑生存与搭配。\n"
        "- 商店的独立强化和每个付费纪念品都要列入 offers，即使建议跳过。核对画面价格，总花费不得超过当前金币。价格或余额不明时不要建议购买。\n"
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
        "- 比較配件強化的技能、屬性、詛咒及額外花費，考慮生存與搭配。\n"
        "- 商店的獨立強化和每個付費紀念品都要列入 offers，即使建議跳過。核對畫面價格，總花費不得超過目前金幣。價格或餘額不明時不要建議購買。\n"
        "嚴格按以下 JSON 結構回傳：\n"
        "{\"screen_type\":\"shop|souvenir_choice|augment_choice|event_choice|gameplay|other\","
        "\"action_mode\":\"BUY_ITEMS|REROLL_FIRST|SKIP_AND_SAVE|PICK_CARD|SOCKET_AUGMENT\","
        "\"headline\":\"簡短核心建議（不超過 40 字）\","
        "\"summary\":\"清晰解釋 1-2 句話\","
        "\"should_reroll\":false,\"reroll_reason\":\"\","
        "\"offers\":[{\"name\":\"道具或選項名稱\",\"kind\":\"item|antique|component|souvenir|augment|other\","
        "\"verdict\":\"MUST_BUY|BUY|CONSIDER|SKIP\",\"priority_rank\":1,\"price\":null,\"reason\":\"原因\"}]}"
    );

    std::string userTxt = BuildAiContext(runState, extraNote).dump();

    std::string model = settings.openai_model.empty() ? "gpt-6.2-sol" : settings.openai_model;
    auto reqJson = BuildVisionRequest(settings, sysPrompt, userTxt, b64);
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

    auto safeStr = [](const json& obj, const char* key, const std::string& def = "") -> std::string {
        if (!obj.is_object()) return def;
        auto it = obj.find(key);
        return (it != obj.end() && it->is_string()) ? it->get<std::string>() : def;
    };
    auto safeInt = [](const json& obj, const char* key, int def = 0) -> int {
        if (!obj.is_object()) return def;
        auto it = obj.find(key);
        if (it == obj.end()) return def;
        if (it->is_number_integer()) return it->get<int>();
        if (it->is_number_float()) return (int)std::lround(it->get<double>());
        return def;
    };
    auto safeBool = [](const json& obj, const char* key, bool def = false) -> bool {
        if (!obj.is_object()) return def;
        auto it = obj.find(key);
        return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
    };

    try {
        auto resp = json::parse(respBytes.begin(), respBytes.end());
        if (!resp.is_object() || !resp.contains("choices") || !resp["choices"].is_array() || resp["choices"].empty())
            throw std::runtime_error("Missing choices in OpenAI response");
        const auto& choice0 = resp["choices"][0];
        if (!choice0.is_object() || !choice0.contains("message") || !choice0["message"].is_object() ||
            !choice0["message"].contains("content") || !choice0["message"]["content"].is_string())
            throw std::runtime_error("Missing text content in OpenAI response");
        std::string content = choice0["message"]["content"].get<std::string>();
        auto parsed = json::parse(content);
        if (!parsed.is_object()) throw std::runtime_error("AI response content is not a JSON object");

        const std::string parsedScreen = safeStr(parsed, "screen_type", "other");
        // Normalize offers & resolve icons/IDs from local DB
        json offersOut = json::array();
        if (parsed.contains("offers") && parsed["offers"].is_array()) {
            int rank = 1;
            for (const auto& o : parsed["offers"]) {
                if (!o.is_object()) continue;
                std::string nm = safeStr(o, "name");
                std::string kind = safeStr(o, "kind", "other");
                std::string mid;
                json img = nullptr;
                if (kind == "souvenir") {
                    mid = db.MatchSouvenirId(nm);
                    if (auto* s = db.FindSouvenir(mid); s && s->contains("cdn_image")) img = (*s)["cdn_image"];
                } else if (kind == "item" || kind == "antique" || kind == "component") {
                    mid = db.MatchItemId(nm);
                    if (auto* it = db.FindItem(mid); it && it->contains("cdn_image")) img = (*it)["cdn_image"];
                }
                json priceVal = nullptr;
                if (o.contains("price") && o["price"].is_number_integer()) priceVal = o["price"];
                else if (o.contains("price") && o["price"].is_number_float()) priceVal = (int)std::lround(o["price"].get<double>());
                offersOut.push_back({
                    {"name", nm},
                    {"kind", kind},
                    {"source", parsedScreen != "shop" ? "" :
                        kind == "souvenir" ? "limited_offer" : kind == "augment" ? "shop_augment" : ""},
                    {"verdict", safeStr(o, "verdict", "CONSIDER")},
                    {"priority_rank", safeInt(o, "priority_rank", rank)},
                    {"price", priceVal},
                    {"reason", safeStr(o, "reason")},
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
            {"screen_type", parsedScreen},
            {"action_mode", safeStr(parsed, "action_mode", "PICK_CARD")},
            {"confidence", 0.92},
            {"stage_info", Tr(lang, "ИИ-анализ", "AI Analysis", "AI 分析", "AI 分析")},
            {"headline", safeStr(parsed, "headline", std::string(Tr(lang, "Совет ИИ готов", "AI advice ready", "AI 建议已就绪", "AI 建議已就緒")))},
            {"top_pick", !offersOut.empty() ? offersOut[0]["name"] : json(nullptr)},
            {"summary", safeStr(parsed, "summary")},
            {"should_reroll", safeBool(parsed, "should_reroll", false)},
            {"reroll_reason", safeStr(parsed, "reroll_reason")},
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
