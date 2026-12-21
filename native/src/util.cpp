#include "common.h"

#include <bcrypt.h>
#include <wincrypt.h>
#include <charconv>
#include <stdexcept>
#include <objbase.h>
#include <shlobj.h>
#include <wincodec.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <regex>

namespace dh {

namespace {
std::mutex g_logMu;
std::filesystem::path g_logPath;

struct ComInitGuard {
    bool ok = false;
    ComInitGuard() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ok = SUCCEEDED(hr);
    }
    ~ComInitGuard() {
        if (ok) CoUninitialize();
    }
};

bool HashBcrypt(LPCWSTR algId, const uint8_t* data, size_t len, std::vector<uint8_t>& digest) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<uint8_t> obj;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, algId, nullptr, 0) == 0) {
        DWORD objLen = 0, cb = 0, hashLen = 0;
        if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen), &cb, 0) == 0 &&
            BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof(hashLen), &cb, 0) == 0) {
            obj.resize(objLen);
            digest.resize(hashLen);
            if (BCryptCreateHash(alg, &hash, obj.data(), objLen, nullptr, 0, 0) == 0 &&
                BCryptHashData(hash, (PUCHAR)data, (ULONG)len, 0) == 0 &&
                BCryptFinishHash(hash, digest.data(), hashLen, 0) == 0) {
                ok = true;
            }
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}
}  // namespace

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return s;
}

std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (unsigned char)s[a] <= ' ') a++;
    size_t b = s.size();
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}

std::string TruncateUtf8(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t cut = maxBytes;
    // Step back past any continuation bytes (10xxxxxx)
    while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) cut--;
    return s.substr(0, cut);
}

double MonotonicSec() {
    using Clock = std::chrono::steady_clock;
    static const auto start = Clock::now();
    return std::chrono::duration<double>(Clock::now() - start).count();
}

std::string IsoUtcNow() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[40];
    snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02uZ",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

std::string RandomHex(size_t bytes) {
    std::vector<uint8_t> random(bytes);
    if (BCryptGenRandom(nullptr, random.data(), (ULONG)bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("Windows random generator unavailable");
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    for (uint8_t v : random) {
        out += hex[v >> 4];
        out += hex[v & 15];
    }
    return out;
}

std::string Base64Encode(const uint8_t* data, size_t len) {
    static const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(i + 1 < len ? kB64[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < len ? kB64[v & 63] : '=');
    }
    return out;
}

std::string Sha256Hex(const uint8_t* data, size_t len) {
    std::vector<uint8_t> d;
    if (!HashBcrypt(BCRYPT_SHA256_ALGORITHM, data, len, d)) return {};
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(d.size() * 2);
    for (uint8_t b : d) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 0xf]);
    }
    return out;
}

std::string Sha1Raw(const uint8_t* data, size_t len) {
    std::vector<uint8_t> d;
    if (!HashBcrypt(BCRYPT_SHA1_ALGORITHM, data, len, d)) return {};
    return std::string((const char*)d.data(), d.size());
}

std::string UrlDecode(const std::string& s, bool plusAsSpace) {
    std::string out;
    out.reserve(s.size());
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexVal(s[i + 1]), lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back((char)((hi << 4) | lo));
                i += 2;
                continue;
            }
        } else if (plusAsSpace && s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

std::filesystem::path ExeDir() {
    static std::filesystem::path cached = []() {
        wchar_t buf[MAX_PATH * 4]{};
        DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
        std::filesystem::path p(std::wstring(buf, n));
        return p.parent_path();
    }();
    return cached;
}

std::filesystem::path BundleDir() {
    static std::filesystem::path cached = []() {
        auto dir = ExeDir();
        // Installed layout: web/ and data/ right beside DotaHelper.exe
        if (std::filesystem::exists(dir / "web") && std::filesystem::exists(dir / "data")) return dir;
        // Dev layout: native/build/Release/DotaHelper.exe -> walk up to repo root
        auto cur = dir;
        for (int i = 0; i < 5; i++) {
            if (std::filesystem::exists(cur / "web") && std::filesystem::exists(cur / "data")) return cur;
            if (!cur.has_parent_path() || cur.parent_path() == cur) break;
            cur = cur.parent_path();
        }
        return dir;
    }();
    return cached;
}

std::filesystem::path UserDataDir() {
    static std::filesystem::path cached = []() {
        wchar_t buf[MAX_PATH * 2]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, (DWORD)std::size(buf)) > 0) {
            auto p = std::filesystem::path(buf) / L"DotaHelper";
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            return p;
        }
        return BundleDir() / "data";
    }();
    return cached;
}

std::filesystem::path WebDir() { return BundleDir() / "web"; }
std::filesystem::path AssetsDir() { return BundleDir() / "assets"; }

namespace {
std::filesystem::path GameDataDir() {
    static const std::filesystem::path selected = [] {
        auto packaged = BundleDir() / "data";
        auto bundles = BundleDir() / "build/game-bundles";
        std::string id;
        if (ReadFileString(bundles / "current.txt", id)) {
            id = Trim(id);
            if (id.size() == 64 && id.find_first_not_of("0123456789abcdef") == std::string::npos &&
                std::filesystem::is_regular_file(bundles / id / "manifest.json")) return bundles / id;
        }
        return packaged;
    }();
    return selected;
}
}
// Rules, database and vision banks ship as one versioned bundle.
std::filesystem::path DbPath() { return GameDataDir() / "dark_carnival_db.json"; }
std::filesystem::path DotaItemsPath() { return GameDataDir() / "dota_items.json"; }
std::filesystem::path MetaRulesPath() { return GameDataDir() / "meta_rules.json"; }
std::filesystem::path GoldDigitsPath() { return GameDataDir() / "gold_digits.bin"; }
std::filesystem::path SplashyStatsPath() { return GameDataDir() / "splashy_stats.bin"; }
std::filesystem::path IconsDir() { return GameDataDir() / "icons"; }

std::filesystem::path ScansDir() { return UserDataDir() / "scans"; }
std::filesystem::path RecordingsDir() { return UserDataDir() / "recordings"; }
std::filesystem::path SettingsPath() { return UserDataDir() / "settings.json"; }
std::filesystem::path RunStatePath() { return UserDataDir() / "run_state.json"; }
std::filesystem::path MetaProgressPath() { return UserDataDir() / "meta_progress.json"; }
std::filesystem::path CollectionPath() { return UserDataDir() / "collection_progress.json"; }
std::filesystem::path RunHistoryPath() { return UserDataDir() / "run_history.json"; }

bool ReadFileBytes(const std::filesystem::path& p, std::vector<uint8_t>& out) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto sz = f.tellg();
    if (sz < 0) return false;
    out.resize((size_t)sz);
    f.seekg(0, std::ios::beg);
    if (sz > 0 && !f.read((char*)out.data(), sz)) return false;
    return true;
}

bool ReadFileString(const std::filesystem::path& p, std::string& out) {
    std::vector<uint8_t> b;
    if (!ReadFileBytes(p, b)) return false;
    out.assign((const char*)b.data(), b.size());
    return true;
}

bool WriteFileBytes(const std::filesystem::path& p, const void* data, size_t size) {
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    auto tmp = p;
    tmp += L"." + Utf8ToWide(RandomHex(16)) + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    size_t remaining = size;
    while (remaining > 0) {
        DWORD chunk = (DWORD)std::min<size_t>(remaining, 1u << 26);
        DWORD written = 0;
        if (!WriteFile(h, ptr, chunk, &written, nullptr) || written != chunk) {
            ok = false;
            break;
        }
        ptr += written;
        remaining -= written;
    }
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    if (ok && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(tmp, ec);
    return false;
}

bool WriteFileString(const std::filesystem::path& p, const std::string& s) {
    return WriteFileBytes(p, s.data(), s.size());
}

std::string DetectDotaPath() {
    std::vector<std::filesystem::path> cands;
    cands.push_back(L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\dota 2 beta");
    struct RegLoc { HKEY hive; const wchar_t* sub; };
    const RegLoc locs[] = {
        {HKEY_CURRENT_USER, L"Software\\Valve\\Steam"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam"},
    };
    for (const auto& loc : locs) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(loc.hive, loc.sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        wchar_t buf[1024]{};
        DWORD cb = sizeof(buf);
        if (RegQueryValueExW(k, L"SteamPath", nullptr, nullptr, (LPBYTE)buf, &cb) != ERROR_SUCCESS) {
            cb = sizeof(buf);
            RegQueryValueExW(k, L"InstallPath", nullptr, nullptr, (LPBYTE)buf, &cb);
        }
        RegCloseKey(k);
        if (buf[0]) {
            std::filesystem::path root(buf);
            cands.push_back(root / "steamapps" / "common" / "dota 2 beta");
            std::string vdf;
            if (ReadFileString(root / "steamapps" / "libraryfolders.vdf", vdf)) {
                static const std::regex re(R"re("path"\s+"([^"]+)")re");
                for (std::sregex_iterator it(vdf.begin(), vdf.end(), re), end; it != end; ++it) {
                    std::string p = (*it)[1].str();
                    std::string clean;
                    for (size_t i = 0; i < p.size(); i++) {
                        if (p[i] == '\\' && i + 1 < p.size() && p[i + 1] == '\\') { clean.push_back('\\'); i++; }
                        else clean.push_back(p[i]);
                    }
                    cands.push_back(std::filesystem::path(Utf8ToWide(clean)) / "steamapps" / "common" / "dota 2 beta");
                }
            }
        }
    }
    for (const auto& c : cands) {
        std::error_code ec;
        if (std::filesystem::exists(c / "game" / "dota" / "pak01_dir.vpk", ec)) {
            return WideToUtf8(c.wstring());
        }
    }
    return "C:\\Program Files (x86)\\Steam\\steamapps\\common\\dota 2 beta";
}

Lang DetectSystemLang() {
    wchar_t loc[LOCALE_NAME_MAX_LENGTH]{};
    if (GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH) > 0) {
        std::string s = ToLowerAscii(WideToUtf8(loc));
        if (s.rfind("ru", 0) == 0) return Lang::Ru;
        if (s.rfind("zh-tw", 0) == 0 || s.rfind("zh-hk", 0) == 0 ||
            s.rfind("zh-mo", 0) == 0 || s.rfind("zh-hant", 0) == 0) return Lang::ZhTw;
        if (s.rfind("zh", 0) == 0) return Lang::ZhCn;
    }
    LANGID lid = GetUserDefaultUILanguage();
    WORD prim = PRIMARYLANGID(lid);
    WORD sub = SUBLANGID(lid);
    if (prim == LANG_RUSSIAN) return Lang::Ru;
    if (prim == LANG_CHINESE) {
        if (sub == SUBLANG_CHINESE_TRADITIONAL || sub == SUBLANG_CHINESE_HONGKONG || sub == SUBLANG_CHINESE_MACAU)
            return Lang::ZhTw;
        return Lang::ZhCn;
    }
    return Lang::En;
}

namespace {
std::string ProtectKey(const std::string& value) {
    if (value.empty()) return {};
    DATA_BLOB input{(DWORD)value.size(), (BYTE*)value.data()}, output{};
    if (!CryptProtectData(&input, L"DotaHelper", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        throw std::runtime_error("Windows could not protect the API key");
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (DWORD i = 0; i < output.cbData; ++i) {
        result += hex[output.pbData[i] >> 4];
        result += hex[output.pbData[i] & 15];
    }
    LocalFree(output.pbData);
    return result;
}
std::string UnprotectKey(const std::string& encoded) {
    if (encoded.empty()) return {};
    if (encoded.size() % 2 || encoded.size() > 32768) throw std::runtime_error("Invalid protected credential");
    std::vector<BYTE> bytes;
    for (size_t i = 0; i < encoded.size(); i += 2) {
        unsigned n = 0;
        auto r = std::from_chars(encoded.data() + i, encoded.data() + i + 2, n, 16);
        if (r.ec != std::errc{} || r.ptr != encoded.data() + i + 2) throw std::runtime_error("Invalid protected credential");
        bytes.push_back((BYTE)n);
    }
    DATA_BLOB input{(DWORD)bytes.size(), bytes.data()}, output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        throw std::runtime_error("Windows could not open the saved credential");
    std::string result((char*)output.pbData, output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return result;
}
}
Settings Settings::Load() {
    Settings s;
    s.dota_path = DetectDotaPath();
    s.language = LangCode(DetectSystemLang());
    // Optional .env key in dev folder or UserDataDir
    auto tryEnv = [&](const std::filesystem::path& ep) {
        std::string txt;
        if (!ReadFileString(ep, txt)) return;
        size_t pos = 0;
        while (pos < txt.size()) {
            size_t nl = txt.find('\n', pos);
            std::string line = Trim(txt.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
            pos = nl == std::string::npos ? txt.size() : nl + 1;
            if (line.empty() || line[0] == '#') continue;
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = Trim(line.substr(0, eq));
            std::string v = Trim(line.substr(eq + 1));
            if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\'')))
                v = v.substr(1, v.size() - 2);
            if (k == "OPENAI_API_KEY" && !v.empty()) s.openai_api_key = v;
            else if (k == "OPENAI_MODEL" && !v.empty()) s.openai_model = v;
            else if (k == "OPENAI_PROXY" && !v.empty()) s.openai_proxy = v;
            else if (k == "OPENAI_REASONING_EFFORT" && !v.empty())
                s.reasoning_effort = v;
            else if (k == "HOST" && !v.empty())
                s.host = v;
            else if (k == "DOTA_PATH" && !v.empty())
                s.dota_path = v;
            else if (k == "HOTKEY" && !v.empty()) s.hotkey = v;
            else if (k == "LANGUAGE" && !v.empty()) s.language = LangCode(ParseLang(v));
            else if (k == "PORT" && !v.empty()) {
                int port = 0;
                auto r = std::from_chars(v.data(), v.data() + v.size(), port);
                if (r.ec == std::errc{} && r.ptr == v.data() + v.size() && port >= 1024 && port <= 65535) s.port = port;
            }
        }
    };
    tryEnv(BundleDir() / ".env");
    tryEnv(UserDataDir() / ".env");

    bool migrate = false;
    std::string raw;
    if (ReadFileString(SettingsPath(), raw)) {
        try {
            auto j = json::parse(raw);
            auto gs = [&](const char* k, std::string& dst, bool allowEmpty = true) {
                if (j.contains(k) && j[k].is_string()) {
                    std::string v = j[k].get<std::string>();
                    if (allowEmpty || !Trim(v).empty()) dst = v;
                }
            };
            auto gb = [&](const char* k, bool& dst) {
                if (j.contains(k) && j[k].is_boolean()) dst = j[k].get<bool>();
            };
            if (j.contains("openai_key_protected") && j["openai_key_protected"].is_string()) {
                auto blob = j.at("openai_key_protected").get<std::string>();
                if (!blob.empty()) {
                    try {
                        s.openai_api_key = UnprotectKey(blob);
                    } catch (const std::exception& e) {
                        s.openai_api_key.clear();
                        s.unreadable_key_blob = blob;
                        LogError(e.what());
                    }
                }
            } else {
                gs("openai_api_key", s.openai_api_key, false);
                migrate = j.contains("openai_api_key");
            }
            gs("host", s.host, false);
            gs("openai_model", s.openai_model, false);
            gs("reasoning_effort", s.reasoning_effort, false);
            gs("scan_engine", s.scan_engine, false);
            gs("openai_proxy", s.openai_proxy, true);
            gs("hotkey", s.hotkey, false);
            gs("dota_path", s.dota_path, false);
            gs("language", s.language, false);
            gs("capture_mode", s.capture_mode, false);
            gb("smart_crop", s.smart_crop);
            gb("auto_sync_inventory", s.auto_sync_inventory);
            gb("live_watch", s.live_watch);
            gb("start_minimized", s.start_minimized);
            gb("auto_check_updates", s.auto_check_updates);
            gb("dev_record_dota_video", s.dev_record_dota_video);
            gb("mystery_box_tracker", s.mystery_box_tracker);
            gb("mystery_box_overlay", s.mystery_box_overlay);
            gb("advisor_overlay", s.advisor_overlay);
            if (j.contains("port") && j["port"].is_number_integer()) s.port = j["port"].get<int>();
            if (j.contains("live_interval_sec") && j["live_interval_sec"].is_number())
                s.live_interval_sec = j["live_interval_sec"].get<double>();
        } catch (...) {}
    }
    s.live_interval_sec = std::clamp(s.live_interval_sec, 0.5, 5.0);
    s.language = LangCode(ParseLang(s.language));
    if (s.port < 1024 || s.port > 65535) s.port = 8210;
    if (migrate) {
        try {
            s.Save();
        } catch (const std::exception& e) {
            LogError(e.what());
        }
    }
    return s;
}

void Settings::Save() const {
    json j = {
        {"openai_key_protected", unreadable_key_blob.empty() ? ProtectKey(openai_api_key) : unreadable_key_blob},
        {"openai_model", openai_model},
        {"reasoning_effort", reasoning_effort},
        {"scan_engine", scan_engine},
        {"openai_proxy", openai_proxy},
        {"host", host},
        {"port", port},
        {"hotkey", hotkey},
        {"dota_path", dota_path},
        {"language", LangCode(ParseLang(language))},
        {"capture_mode", capture_mode},
        {"smart_crop", smart_crop},
        {"auto_sync_inventory", auto_sync_inventory},
        {"live_watch", live_watch},
        {"live_interval_sec", live_interval_sec},
        {"start_minimized", start_minimized},
        {"auto_check_updates", auto_check_updates},
        {"dev_record_dota_video", dev_record_dota_video},
        {"mystery_box_tracker", mystery_box_tracker},
        {"mystery_box_overlay", mystery_box_overlay},
        {"advisor_overlay", advisor_overlay},
    };
    if (!WriteFileString(SettingsPath(), j.dump(2))) throw std::runtime_error("Could not save Windows settings");
}

json Settings::PublicJson() const {
    return {
        {"openai_api_key_set", !openai_api_key.empty()},
        {"openai_model", openai_model},
        {"reasoning_effort", reasoning_effort},
        {"scan_engine", scan_engine},
        {"host", host},
        {"port", port},
        {"hotkey", hotkey},
        {"language", LangCode(ParseLang(language))},
        {"capture_mode", capture_mode},
        {"smart_crop", smart_crop},
        {"auto_sync_inventory", auto_sync_inventory},
        {"live_watch", live_watch},
        {"live_interval_sec", live_interval_sec},
        {"start_minimized", start_minimized},
        {"auto_check_updates", auto_check_updates},
        {"dev_record_dota_video", dev_record_dota_video},
        {"mystery_box_tracker", mystery_box_tracker},
        {"mystery_box_overlay", mystery_box_overlay},
        {"advisor_overlay", advisor_overlay},
    };
}

// --- WIC Image Decoding & Encoding ---
static bool DecodeWicFrame(IWICImagingFactory* fac, IWICBitmapDecoder* dec, RgbaImage& out, bool premul) {
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    if (SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(fac->CreateFormatConverter(&conv))) {
        const GUID fmt = premul ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat32bppBGRA;
        if (SUCCEEDED(conv->Initialize(frame, fmt, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
            UINT w = 0, h = 0;
            if (SUCCEEDED(conv->GetSize(&w, &h)) && ValidImageSize(w, h)) {
                out.w = (int)w;
                out.h = (int)h;
                out.bgra.resize((size_t)w * h * 4);
                if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)out.bgra.size(), out.bgra.data()))) {
                    ok = true;
                }
            }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    return ok;
}

bool DecodeImageFile(const std::filesystem::path& path, RgbaImage& out, bool premultiplyAlpha) {
    ComInitGuard com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return false;
    IWICBitmapDecoder* dec = nullptr;
    bool ok = false;
    if (SUCCEEDED(fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) {
        ok = DecodeWicFrame(fac, dec, out, premultiplyAlpha);
        dec->Release();
    }
    fac->Release();
    return ok;
}

bool DecodeImageMemory(const uint8_t* bytes, size_t len, RgbaImage& out, bool premultiplyAlpha) {
    if (!bytes || len == 0) return false;
    ComInitGuard com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return false;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    bool ok = false;
    if (SUCCEEDED(fac->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory((WICInProcPointer)bytes, (DWORD)len)) &&
        SUCCEEDED(fac->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &dec))) {
        ok = DecodeWicFrame(fac, dec, out, premultiplyAlpha);
    }
    if (dec) dec->Release();
    if (stream) stream->Release();
    fac->Release();
    return ok;
}

bool EncodeJpegMemory(const RgbaImage& img, int quality, std::vector<uint8_t>& out) {
    if (img.empty()) return false;
    ComInitGuard com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return false;
    IStream* mem = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    bool ok = false;
    if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &mem)) &&
        SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) &&
        SUCCEEDED(enc->Initialize(mem, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(enc->CreateNewFrame(&frame, &props))) {
        if (props) {
            PROPBAG2 opt{};
            opt.pstrName = (LPOLESTR)L"ImageQuality";
            VARIANT v{};
            v.vt = VT_R4;
            v.fltVal = std::clamp(quality / 100.0f, 0.1f, 1.0f);
            props->Write(1, &opt, &v);
        }
        if (SUCCEEDED(frame->Initialize(props)) && SUCCEEDED(frame->SetSize((UINT)img.w, (UINT)img.h))) {
            WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
            if (SUCCEEDED(frame->SetPixelFormat(&pf))) {
                std::vector<uint8_t> bgr((size_t)img.w * img.h * 3);
                const uint8_t* src = img.bgra.data();
                uint8_t* dst = bgr.data();
                size_t n = (size_t)img.w * img.h;
                for (size_t i = 0; i < n; i++) {
                    dst[i * 3 + 0] = src[i * 4 + 0];
                    dst[i * 3 + 1] = src[i * 4 + 1];
                    dst[i * 3 + 2] = src[i * 4 + 2];
                }
                if (SUCCEEDED(frame->WritePixels((UINT)img.h, (UINT)(img.w * 3), (UINT)bgr.size(), bgr.data())) &&
                    SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit())) {
                    HGLOBAL hg = nullptr;
                    if (SUCCEEDED(GetHGlobalFromStream(mem, &hg)) && hg) {
                        STATSTG st{};
                        if (SUCCEEDED(mem->Stat(&st, STATFLAG_NONAME))) {
                            size_t sz = (size_t)st.cbSize.QuadPart;
                            void* ptr = GlobalLock(hg);
                            if (ptr && sz > 0) {
                                out.assign((const uint8_t*)ptr, (const uint8_t*)ptr + sz);
                                ok = true;
                            }
                            if (ptr) GlobalUnlock(hg);
                        }
                    }
                }
            }
        }
    }
    if (props) props->Release();
    if (frame) frame->Release();
    if (enc) enc->Release();
    if (mem) mem->Release();
    fac->Release();
    return ok;
}

RgbaImage ResizeBgra(const RgbaImage& src, int dstW, int dstH) {
    RgbaImage dst;
    if (src.empty() || dstW <= 0 || dstH <= 0) return dst;
    if (src.w == dstW && src.h == dstH) return src;
    dst.w = dstW;
    dst.h = dstH;
    dst.bgra.resize((size_t)dstW * dstH * 4);

    const float sx = (float)src.w / (float)dstW;
    const float sy = (float)src.h / (float)dstH;
    const bool downscale = sx >= 1.0f && sy >= 1.0f;

    if (downscale) {
        // Exact area-box average (matches cv2.INTER_AREA closely for sharp template downscaling!)
        for (int y = 0; y < dstH; y++) {
            float fy0 = y * sy, fy1 = std::min((float)src.h, (y + 1) * sy);
            int iy0 = (int)std::floor(fy0), iy1 = std::min(src.h - 1, (int)std::ceil(fy1) - 1);
            uint8_t* outRow = dst.bgra.data() + (size_t)y * dstW * 4;
            for (int x = 0; x < dstW; x++) {
                float fx0 = x * sx, fx1 = std::min((float)src.w, (x + 1) * sx);
                int ix0 = (int)std::floor(fx0), ix1 = std::min(src.w - 1, (int)std::ceil(fx1) - 1);
                float sum[4] = {}, wsum = 0.0f;
                for (int yy = iy0; yy <= iy1; yy++) {
                    float wy = std::min(fy1, (float)(yy + 1)) - std::max(fy0, (float)yy);
                    if (wy <= 0.0f) continue;
                    const uint8_t* srow = src.bgra.data() + (size_t)yy * src.w * 4;
                    for (int xx = ix0; xx <= ix1; xx++) {
                        float wx = std::min(fx1, (float)(xx + 1)) - std::max(fx0, (float)xx);
                        float w = wx * wy;
                        if (w <= 0.0f) continue;
                        const uint8_t* sp = srow + (size_t)xx * 4;
                        sum[0] += sp[0] * w;
                        sum[1] += sp[1] * w;
                        sum[2] += sp[2] * w;
                        sum[3] += sp[3] * w;
                        wsum += w;
                    }
                }
                float inv = wsum > 0.0f ? (1.0f / wsum) : 0.0f;
                uint8_t* dp = outRow + (size_t)x * 4;
                dp[0] = (uint8_t)std::clamp((int)std::lround(sum[0] * inv), 0, 255);
                dp[1] = (uint8_t)std::clamp((int)std::lround(sum[1] * inv), 0, 255);
                dp[2] = (uint8_t)std::clamp((int)std::lround(sum[2] * inv), 0, 255);
                dp[3] = (uint8_t)std::clamp((int)std::lround(sum[3] * inv), 0, 255);
            }
        }
    } else {
        // Bilinear upscale
        for (int y = 0; y < dstH; y++) {
            float fy = (y + 0.5f) * sy - 0.5f;
            int y0 = std::clamp((int)std::floor(fy), 0, src.h - 1);
            int y1 = std::min(src.h - 1, y0 + 1);
            float ty = std::clamp(fy - y0, 0.0f, 1.0f);
            uint8_t* outRow = dst.bgra.data() + (size_t)y * dstW * 4;
            for (int x = 0; x < dstW; x++) {
                float fx = (x + 0.5f) * sx - 0.5f;
                int x0 = std::clamp((int)std::floor(fx), 0, src.w - 1);
                int x1 = std::min(src.w - 1, x0 + 1);
                float tx = std::clamp(fx - x0, 0.0f, 1.0f);
                const uint8_t* p00 = src.bgra.data() + ((size_t)y0 * src.w + x0) * 4;
                const uint8_t* p10 = src.bgra.data() + ((size_t)y0 * src.w + x1) * 4;
                const uint8_t* p01 = src.bgra.data() + ((size_t)y1 * src.w + x0) * 4;
                const uint8_t* p11 = src.bgra.data() + ((size_t)y1 * src.w + x1) * 4;
                uint8_t* dp = outRow + (size_t)x * 4;
                for (int c = 0; c < 4; c++) {
                    float a = p00[c] + (p10[c] - p00[c]) * tx;
                    float b = p01[c] + (p11[c] - p01[c]) * tx;
                    dp[c] = (uint8_t)std::clamp((int)std::lround(a + (b - a) * ty), 0, 255);
                }
            }
        }
    }
    return dst;
}

void InitLogging() {
    std::lock_guard<std::mutex> lk(g_logMu);
    g_logPath = UserDataDir() / "dota_helper.log";
}

static void WriteLogLine(const char* lvl, const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_logMu);
    if (g_logPath.empty()) return;
    std::error_code ec;
    if (std::filesystem::exists(g_logPath, ec) && !ec) {
        auto sz = std::filesystem::file_size(g_logPath, ec);
        if (!ec && sz > 5u * 1024 * 1024) {
            auto oldPath = g_logPath;
            oldPath += L".old";
            std::filesystem::remove(oldPath, ec);
            std::filesystem::rename(g_logPath, oldPath, ec);
        }
    }
    std::ofstream f(g_logPath, std::ios::app);
    if (!f) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char ts[32];
    snprintf(ts, sizeof(ts), "%04u-%02u-%02u %02u:%02u:%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    f << ts << " [" << lvl << "] " << msg << "\n";
}

void LogInfo(const std::string& msg) { WriteLogLine("INFO", msg); }
void LogError(const std::string& msg) { WriteLogLine("ERROR", msg); }

}  // namespace dh
