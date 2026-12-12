#pragma once

#include "common.h"
#include "db.h"

namespace dh {

enum class UpdateAction { None, Download, Install };

struct UpdateInfo {
    bool checked = false;
    bool available = false;
    std::string current_version = kAppVersion;
    std::string latest_version = kAppVersion;
    std::string release_url;
    std::string download_url;
    std::string asset_name;
    std::string digest;
    int64_t asset_bytes = 0;
    double asset_size_mb = 0.0;
    std::string notes;
    std::string error;
    bool trusted_publisher = false;

    UpdateAction Action() const;
    json ToJson() const;
};

UpdateInfo CheckForUpdates(const std::string& repo = kGithubRepo, const std::string& curVer = kAppVersion, Lang lang = Lang::En);
std::string VerifiedPublisherKey(const std::filesystem::path& file);
bool ReleaseContentMatches(const UpdateInfo& update, const std::vector<uint8_t>& bytes);
bool DownloadAndLaunchInstaller(const UpdateInfo& update, std::string& outErr, Lang lang = Lang::En);

json BuildVisionRequest(const Settings& settings, const std::string& systemPrompt, const std::string& userText, const std::string& imageBase64);
json BuildAiContext(const json& runState, const std::string& note);

// Optional 🧠 AI Vision request via native WinHTTP (supports optional HTTP proxy, zero OpenSSL!)
bool AnalyzeScreenshotWithAi(const std::vector<uint8_t>& jpegBytes, int imgW, int imgH,
                             const GameDatabase& db, const json& runState, const Settings& settings,
                             const std::string& scanId, const std::string& extraNote,
                             json& outResult, std::string& outErr);

}  // namespace dh
