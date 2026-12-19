#pragma once

#include "box_overlay.h"
#include "common.h"
#include "http_server.h"
#include "ui_canvas.h"

#include <functional>
#include <future>
#include <mutex>
#include <unordered_map>

namespace dh {

inline constexpr UINT WM_APP_REFRESH = WM_APP + 10;
inline constexpr UINT WM_APP_SHOW    = WM_APP + 11;
inline constexpr UINT WM_APP_QUIT    = WM_APP + 12;
inline constexpr UINT WM_APP_TRAY    = WM_APP + 13;

class DesktopAppWindow {
public:
    explicit DesktopAppWindow(AppCore& core);
    ~DesktopAppWindow();

    bool Create(HINSTANCE hInst, bool startMinimized, bool benchMode);
    int RunMessageLoop();
    void FinishWorkers();

    HWND Handle() const { return hwnd_; }

    void ShowAndRaise();
    void QuitCleanly();
    void RegisterGlobalHotkey();

private:
    enum TabId { TAB_PHONE = 0, TAB_COGS = 1, TAB_UPDATES = 2, TAB_DEV = 3, TAB_COUNT = 4 };

    struct HitRegion {
        float l, t, r, b;
        std::string id;
        std::string tooltip;
        std::function<void()> onClick;
    };

    void RunWorker(std::function<void()> job);
    void QueueUi(std::function<void()> action);
    void DrainUi();
    std::vector<std::future<void>> workers_;
    std::mutex actionsMu_;
    std::vector<std::function<void()>> actions_;
    std::string registeredHotkey_, lastVisionError_;
    AppCore& core_;
    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON hIconBig_ = nullptr;
    HICON hIconSmall_ = nullptr;
    bool trayAdded_ = false;
    bool quitting_ = false;
    bool benchMode_ = false;
    bool benchReported_ = false;
    double bootStartSec_ = 0.0;

    UiCanvas canvas_;
    BoxOverlayWindow box_overlay_;
    TabId activeTab_ = TAB_PHONE;
    float scrollY_[TAB_COUNT] = {0.0f, 0.0f, 0.0f, 0.0f};
    float contentHeight_[TAB_COUNT] = {600.0f, 600.0f, 600.0f, 600.0f};
    std::vector<HitRegion> hits_;
    std::string hoveredId_;
    std::string hoveredTooltip_;

    // Cached visual assets (decoded lazily on background/first need)
    RgbaImage brandIcon_;
    std::unordered_map<std::string, RgbaImage> heroThumbCache_;
    std::string cachedQrUrl_;
    QrMatrix cachedQr_;
    json cachedMetaTree_ = json::object();
    double lastMetaRefresh_ = -10.0;
    bool heroPickerOpen_ = false;
    std::vector<RecordingEntry> cachedRecordings_;
    double lastRecordingsRefresh_ = -10.0;
    DotaDisplayMode cachedDotaDisplayMode_ = DotaDisplayMode::Unknown;
    double lastDisplayModeCheck_ = -10.0;

    // Live toast notification
    std::string toastMsg_;
    double toastUntilSec_ = 0.0;
    bool portBusy_ = false;
    bool updateBusy_ = false;
    Lang lastAppliedLang_ = Lang::En;
    bool langInitialized_ = false;

    // Native Win32 Edit boxes for Tab 3 (hidden on Tabs 1 & 2)
    HWND edApiKey_ = nullptr;
    HWND edProxy_ = nullptr;
    HWND edHotkey_ = nullptr;
    HFONT edFont_ = nullptr;
    HBRUSH edBgBrush_ = nullptr;
    RECT edRects_[3]{};
    bool edVis_[3] = {false, false, false};
    std::string syncedHotkey_;
    bool mouseTracked_ = false;

    void ShowToast(const std::string& msg, double durSec = 2.8);
    void SyncLanguageUi();
    void SetupTray();
    void UpdateTrayTip();
    void RemoveTray();
    void ShowTrayMenu();
    void CreateSettingsEdits();
    void RebuildEditFont();
    void PositionSettingsEdits(float mainL, float mainW, float yOff);
    void HideSettingsEdits();
    void SyncEditsFromSettings();

    void Paint();
    void PaintHeader(float w);
    void PaintSidebar(float h);
    void PaintTabPhone(float x, float y, float w);
    void PaintTabCogs(float x, float y, float w);
    void PaintTabUpdates(float x, float y, float w);
    void PaintTabDev(float x, float y, float w);

    void AddHit(float l, float t, float r, float b, const std::string& id, std::function<void()> fn, const std::string& tip = "");
    void ToggleCogNode(const std::string& nodeId);
    const RgbaImage* GetHeroThumb(const std::string& heroId);

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);
};

}  // namespace dh
