#pragma once

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include "i18n.h"

using json = nlohmann::json;

namespace dh {

inline constexpr const char* kAppName = "DotaHelper";
inline constexpr const char* kAppVersion = DH_VERSION_STR;
inline constexpr const char* kGithubRepo = DH_GITHUB_REPO;
inline constexpr const wchar_t* kAppTitleW = L"DotaHelper — Балаган безумия";

struct RgbaImage {
    int w = 0;
    int h = 0;
    bool compacted_ultrawide = false;
    // BGRA8888 (b, g, r, a) — matches Windows DIB directly!
    std::vector<uint8_t> bgra;
    bool empty() const { return w <= 0 || h <= 0 || bgra.size() < (size_t)w * h * 4; }
};

struct Settings {
    std::string openai_api_key;
    std::string unreadable_key_blob; // Preserve a credential from another Windows profile until explicitly replaced.
    std::string openai_model = "gpt-6.2-sol";
    std::string reasoning_effort = "low";
    std::string scan_engine = "hybrid";
    std::string openai_proxy;
    std::string host = "0.0.0.0";
    int port = 8210;
    std::string hotkey = "F8";
    std::string dota_path;
    std::string language = "en";
    std::string capture_mode = "auto";
    bool smart_crop = true;
    bool auto_sync_inventory = true;
    bool live_watch = true;
    double live_interval_sec = 1.0;
    bool start_minimized = false;
    bool auto_check_updates = true;
    bool dev_record_dota_video = false;
    bool mystery_box_tracker = true;
    bool mystery_box_overlay = true;
    bool advisor_overlay = true;

    Lang LangEnum() const { return ParseLang(language); }
    static Settings Load();
    void Save() const;
    json PublicJson() const;
};

// Paths
std::filesystem::path ExeDir();
std::filesystem::path BundleDir();     // Where web/, assets/, data/ live
std::filesystem::path UserDataDir();   // %LOCALAPPDATA%\DotaHelper (or dev data/)
std::filesystem::path WebDir();
std::filesystem::path AssetsDir();
std::filesystem::path DbPath();
std::filesystem::path DotaItemsPath();
std::filesystem::path MetaRulesPath();
std::filesystem::path GoldDigitsPath();
std::filesystem::path SplashyStatsPath();
std::filesystem::path IconsDir();
std::filesystem::path ScansDir();
std::filesystem::path RecordingsDir();
std::filesystem::path SettingsPath();
std::filesystem::path RunStatePath();
std::filesystem::path MetaProgressPath();
std::filesystem::path CollectionPath();
std::filesystem::path RunHistoryPath();
std::string DetectDotaPath();

// String / encoding helpers
std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& w);
std::string ToLowerAscii(std::string s);
std::string Trim(const std::string& s);
std::string TruncateUtf8(const std::string& s, size_t maxBytes);
std::string IsoUtcNow();
std::string RandomHex(size_t bytes);
std::string Base64Encode(const uint8_t* data, size_t len);
std::string Sha256Hex(const uint8_t* data, size_t len);
std::string Sha1Raw(const uint8_t* data, size_t len);
std::string UrlDecode(const std::string& s, bool plusAsSpace = true);
double MonotonicSec();

// File I/O
bool ReadFileBytes(const std::filesystem::path& p, std::vector<uint8_t>& out);
bool ReadFileString(const std::filesystem::path& p, std::string& out);
bool WriteFileBytes(const std::filesystem::path& p, const void* data, size_t size);
bool WriteFileString(const std::filesystem::path& p, const std::string& s);

inline bool ValidImageSize(uint32_t w, uint32_t h) {
    return w > 0 && h > 0 && w <= 8192 && h <= 8192 && (uint64_t)w * h <= 12u * 1024 * 1024;
}

// WIC PNG/JPEG decode & JPEG encode (zero external image library!)
bool DecodeImageFile(const std::filesystem::path& path, RgbaImage& out, bool premultiplyAlpha = false);
bool DecodeImageMemory(const uint8_t* bytes, size_t len, RgbaImage& out, bool premultiplyAlpha = false);
bool EncodeJpegMemory(const RgbaImage& img, int quality, std::vector<uint8_t>& out);

// Area-box / bilinear image resize for BGRA buffers
RgbaImage ResizeBgra(const RgbaImage& src, int dstW, int dstH);

// Simple file logger
void InitLogging();
void LogInfo(const std::string& msg);
void LogError(const std::string& msg);

}  // namespace dh
