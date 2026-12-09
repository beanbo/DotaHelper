#include "app_ui.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

namespace dh {

namespace {

// Dark-Carnival Palette (0xRRGGBB)
constexpr uint32_t kBg         = 0x0b0e14;
constexpr uint32_t kSurface    = 0x121722;
constexpr uint32_t kSurface2   = 0x192030;
constexpr uint32_t kSurfaceHov = 0x222c42;
constexpr uint32_t kBorder     = 0x263147;
constexpr uint32_t kText       = 0xe8eef8;
constexpr uint32_t kText2      = 0x94a3b8;
constexpr uint32_t kMuted      = 0x64748b;
constexpr uint32_t kGold       = 0xd4a54a;
constexpr uint32_t kGoldBright = 0xf0c76e;
constexpr uint32_t kGoldDark   = 0x2a2112;
constexpr uint32_t kGreen      = 0x10b981;
constexpr uint32_t kGreenDark  = 0x0f2c22;
constexpr uint32_t kRed        = 0xef4444;
constexpr uint32_t kRedDark    = 0x2b1318;
constexpr uint32_t kSky        = 0x38bdf8;
constexpr uint32_t kSkyDark    = 0x102536;
constexpr uint32_t kPurple     = 0xa855f7;

constexpr float kHeaderH = 56.0f;
constexpr float kSidebarW = 196.0f;
constexpr int kHotkeyId = 1;
constexpr UINT_PTR kTelemetryTimerId = 1001;

constexpr UINT kCmdShow     = 2001;
constexpr UINT kCmdOpenHud  = 2002;
constexpr UINT kCmdPause    = 2003;
constexpr UINT kCmdQuit     = 2004;

uint32_t ParseHexColor(const std::string& hex, uint32_t fallback) {
    if (hex.size() == 7 && hex[0] == '#') {
        try { return (uint32_t)std::stoul(hex.substr(1), nullptr, 16); } catch (...) {}
    }
    return fallback;
}

void CopyUtf8ToClipboard(HWND hwnd, const std::string& s) {
    auto w = Utf8ToWide(s);
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    if (hg) {
        void* p = GlobalLock(hg);
        if (p) { memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t)); GlobalUnlock(hg); }
        SetClipboardData(CF_UNICODETEXT, hg);
    }
    CloseClipboard();
}

void OpenUrlBrowser(const std::string& url) {
    ShellExecuteW(nullptr, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::string GetEditUtf8(HWND ed) {
    if (!ed) return {};
    int len = GetWindowTextLengthW(ed);
    if (len <= 0) return {};
    std::wstring w(len, L'\0');
    GetWindowTextW(ed, w.data(), len + 1);
    return WideToUtf8(w);
}

void SetEditUtf8(HWND ed, const std::string& s) {
    if (!ed) return;
    SetWindowTextW(ed, Utf8ToWide(s).c_str());
}

// Convert GitHub Release Markdown into clean, readable plain text for the native Updates card
std::string CleanReleaseNotes(const std::string& raw) {
    std::string out;
    size_t pos = 0;
    int lines = 0;
    while (pos < raw.size() && lines < 12) {
        size_t nl = raw.find('\n', pos);
        std::string line = raw.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? raw.size() : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) s++;
        line = line.substr(s);
        if (line.empty()) continue;

        // Skip boilerplate install/update footer section in release notes
        if (line.find("Обновление") != std::string::npos && line[0] == '#') break;
        if (line.find("Установка") != std::string::npos && line[0] == '#') break;

        // Strip leading markdown heading markers (#, ##, ###)
        bool isHeading = false;
        while (!line.empty() && line[0] == '#') { isHeading = true; line.erase(0, 1); }
        while (!line.empty() && line[0] == ' ') line.erase(0, 1);
        if (line.empty()) continue;

        // Replace leading "- " with crisp bullet "• "
        if (line.size() >= 2 && line[0] == '-' && line[1] == ' ') line.replace(0, 2, "• ");

        // Strip bold/code markers (** and `) and markdown links [text](url) -> text
        std::string clean;
        clean.reserve(line.size());
        for (size_t i = 0; i < line.size(); i++) {
            if (line[i] == '*' && i + 1 < line.size() && line[i + 1] == '*') { i++; continue; }
            if (line[i] == '`') continue;
            if (line[i] == '[') {
                size_t rb = line.find("](", i + 1);
                size_t rp = (rb != std::string::npos) ? line.find(')', rb + 2) : std::string::npos;
                if (rb != std::string::npos && rp != std::string::npos) {
                    clean.append(line, i + 1, rb - (i + 1));
                    i = rp;
                    continue;
                }
            }
            clean.push_back(line[i]);
        }
        if (clean.empty()) continue;
        if (!out.empty()) out += isHeading ? "\n\n" : "\n";
        out += clean;
        lines++;
    }
    return TruncateUtf8(out, 900);
}

}  // namespace

DesktopAppWindow::DesktopAppWindow(AppCore& core) : core_(core) {
    bootStartSec_ = MonotonicSec();
}

DesktopAppWindow::~DesktopAppWindow() {
    RemoveTray();
    if (hwnd_) UnregisterHotKey(hwnd_, kHotkeyId);
    if (edFont_) DeleteObject(edFont_);
    if (edBgBrush_) DeleteObject(edBgBrush_);
    if (hIconBig_) DestroyIcon(hIconBig_);
    if (hIconSmall_) DestroyIcon(hIconSmall_);
}

bool DesktopAppWindow::Create(HINSTANCE hInst, bool startMinimized, bool benchMode) {
    hInst_ = hInst;
    benchMode_ = benchMode;

    // Load embedded resource icon (instant, zero disk I/O!)
    hIconBig_ = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, 0);
    hIconSmall_ = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hInst;
    wc.hIcon = hIconBig_;
    wc.hIconSm = hIconSmall_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(0x0b, 0x0e, 0x14));
    wc.lpszClassName = L"DotaHelper.Main";
    RegisterClassExW(&wc);

    // Center window on primary monitor at 1000x720 DIP (clamped safely to work area for 1080p @ 125-150% DPI!)
    UINT sysDpi = GetDpiForSystem();
    RECT workRc{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workRc, 0);
    int workW = std::max(800, (int)(workRc.right - workRc.left));
    int workH = std::max(600, (int)(workRc.bottom - workRc.top));
    int winW = std::min(MulDiv(1000, (int)sysDpi, 96), workW - 24);
    int winH = std::min(MulDiv(720, (int)sysDpi, 96), workH - 24);
    int posX = workRc.left + std::max(0, (workW - winW) / 2);
    int posY = workRc.top + std::max(0, (workH - winH) / 2);

    std::wstring title = std::wstring(kAppTitleW) + L" v" + Utf8ToWide(kAppVersion);
    hwnd_ = CreateWindowExW(
        0, wc.lpszClassName, title.c_str(),
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;

    // FastMD Windows 11 chrome: dark titlebar + Mica + instant open without DWM slow fade!
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    BOOL noAnim = TRUE;
    DwmSetWindowAttribute(hwnd_, 3 /*DWMWA_TRANSITIONS_FORCEDISABLED*/, &noAnim, sizeof(noAnim));
    int backdrop = 2; /*DWMSBT_MAINWINDOW*/
    DwmSetWindowAttribute(hwnd_, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &backdrop, sizeof(backdrop));

    canvas_.Init();
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float sc = (float)GetDpiForWindow(hwnd_) / 96.0f;
    canvas_.Resize(rc.right, rc.bottom, sc);

    // Paint the very first frame immediately BEFORE heavy disk/network/tray init!
    if (!startMinimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }

    if (benchMode_ && !benchReported_) {
        benchReported_ = true;
        DwmFlush();
        double ms = (MonotonicSec() - bootStartSec_) * 1000.0;
        char buf[128];
        snprintf(buf, sizeof(buf), "{\"t_content_ms\": %.2f, \"version\": \"%s\"}\n", ms, kAppVersion);
        WriteFileString(UserDataDir() / "bench_startup.json", buf);
        PostMessageW(hwnd_, WM_APP_QUIT, 0, 0);
        return true;
    }

    // Wire callbacks from AppCore background threads -> UI thread
    core_.on_ui_changed = [this]() { if (hwnd_) PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0); };
    core_.on_show_window = [this]() { if (hwnd_) PostMessageW(hwnd_, WM_APP_SHOW, 0, 0); };
    core_.on_quit_app = [this]() { if (hwnd_) PostMessageW(hwnd_, WM_APP_QUIT, 0, 0); };

    // Load brand PNG asynchronously (or right after first frame) so first frame never blocks on WIC!
    std::thread([this]() {
        RgbaImage ic;
        if (DecodeImageFile(AssetsDir() / "dota_helper.png", ic, true) ||
            DecodeImageFile(WebDir() / "icon-192.png", ic, true)) {
            brandIcon_ = ResizeBgra(ic, 64, 64);
            if (hwnd_) PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0);
        }
    }).detach();

    SetupTray();
    CreateSettingsEdits();
    RegisterGlobalHotkey();
    SetTimer(hwnd_, kTelemetryTimerId, 2000, nullptr);
    return true;
}

void DesktopAppWindow::ShowAndRaise() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_SHOW);
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void DesktopAppWindow::QuitCleanly() {
    quitting_ = true;
    if (hwnd_) DestroyWindow(hwnd_);
}

void DesktopAppWindow::RegisterGlobalHotkey() {
    if (!hwnd_) return;
    UnregisterHotKey(hwnd_, kHotkeyId);
    UINT mods = 0, vk = 0;
    if (ParseHotkey(core_.GetSettings().hotkey, mods, vk)) {
        RegisterHotKey(hwnd_, kHotkeyId, mods | MOD_NOREPEAT, vk);
    }
}

void DesktopAppWindow::ShowToast(const std::string& msg, double durSec) {
    toastMsg_ = msg;
    toastUntilSec_ = MonotonicSec() + durSec;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void DesktopAppWindow::SetupTray() {
    if (trayAdded_ || !hwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = hIconSmall_ ? hIconSmall_ : hIconBig_;
    std::wstring tip = std::wstring(kAppTitleW) + L" v" + Utf8ToWide(kAppVersion);
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void DesktopAppWindow::RemoveTray() {
    if (!trayAdded_ || !hwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void DesktopAppWindow::ShowTrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kCmdShow, L"Открыть DotaHelper");
    AppendMenuW(m, MF_STRING, kCmdOpenHud, L"Открыть Live HUD в браузере");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdPause, core_.IsLivePaused() ? L"Возобновить автоскан" : L"Пауза автоскана");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdQuit, L"Выход");
    SetMenuDefaultItem(m, kCmdShow, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(m);

    if (cmd == kCmdShow) ShowAndRaise();
    else if (cmd == kCmdOpenHud) OpenUrlBrowser("http://127.0.0.1:" + std::to_string(core_.GetSettings().port) + "/");
    else if (cmd == kCmdPause) core_.ToggleLivePause();
    else if (cmd == kCmdQuit) QuitCleanly();
}

void DesktopAppWindow::CreateSettingsEdits() {
    float sc = canvas_.Scale();
    edFont_ = CreateFontW(-(int)(13.5f * sc), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    edBgBrush_ = CreateSolidBrush(RGB(0x0b, 0x0e, 0x14));

    auto mk = [&](DWORD extraStyle) -> HWND {
        HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | ES_AUTOHSCROLL | extraStyle,
                                 0, 0, 100, 26, hwnd_, nullptr, hInst_, nullptr);
        SendMessageW(h, WM_SETFONT, (WPARAM)edFont_, TRUE);
        SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
        return h;
    };
    edApiKey_ = mk(ES_PASSWORD);
    edProxy_ = mk(0);
    edHotkey_ = mk(0);
    SyncEditsFromSettings();
}

void DesktopAppWindow::SyncEditsFromSettings() {
    auto s = core_.GetSettings();
    SetEditUtf8(edApiKey_, "");
    SetEditUtf8(edProxy_, s.openai_proxy);
    SetEditUtf8(edHotkey_, s.hotkey);
    editPopulated_ = true;
}

void DesktopAppWindow::HideSettingsEdits() {
    if (edApiKey_) ShowWindow(edApiKey_, SW_HIDE);
    if (edProxy_) ShowWindow(edProxy_, SW_HIDE);
    if (edHotkey_) ShowWindow(edHotkey_, SW_HIDE);
}

void DesktopAppWindow::PositionSettingsEdits(float mainL, float mainW, float yBase) {
    float sc = canvas_.Scale();
    auto place = [&](HWND h, float x, float y, float w, float ht) {
        if (!h) return;
        bool vis = (y >= kHeaderH + 4.0f && y + ht <= canvas_.HeightDip() - 4.0f);
        if (!vis) { ShowWindow(h, SW_HIDE); return; }
        MoveWindow(h, (int)(x * sc), (int)(y * sc), (int)(w * sc), (int)(ht * sc), TRUE);
        if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);
    };
    float innerW = mainW - 32.0f;
    float halfW = (innerW - 14.0f) * 0.5f;
    place(edApiKey_, mainL + 16.0f, yBase + 66.0f, innerW, 30.0f);
    place(edProxy_,  mainL + 16.0f, yBase + 126.0f, halfW, 30.0f);
    place(edHotkey_, mainL + 16.0f + halfW + 14.0f, yBase + 126.0f, halfW, 30.0f);
}

void DesktopAppWindow::AddHit(float l, float t, float r, float b, const std::string& id,
                              std::function<void()> fn, const std::string& tip) {
    hits_.push_back({l, t, r, b, id, tip, std::move(fn)});
}

const RgbaImage* DesktopAppWindow::GetHeroThumb(const std::string& heroId) {
    auto it = heroThumbCache_.find(heroId);
    if (it != heroThumbCache_.end()) return it->second.empty() ? nullptr : &it->second;
    RgbaImage im;
    if (DecodeImageFile(IconsDir() / "heroes" / Utf8ToWide(heroId + ".png"), im, true)) {
        auto [ins, _] = heroThumbCache_.emplace(heroId, ResizeBgra(im, 88, 52));
        return &ins->second;
    }
    heroThumbCache_.emplace(heroId, RgbaImage{});
    return nullptr;
}

void DesktopAppWindow::ToggleCogNode(const std::string& nodeId) {
    if (!cachedMetaTree_.contains("nodes") || !cachedMetaTree_["nodes"].contains(nodeId)) return;
    std::set<std::string> unl;
    for (const auto& x : cachedMetaTree_.value("unlocked_nodes", json::array())) unl.insert(x.get<std::string>());

    std::string branchId = cachedMetaTree_["nodes"][nodeId].value("branch", "");
    std::vector<std::string> bNodes;
    for (const auto& br : cachedMetaTree_.value("branches", json::array())) {
        if (br.value("id", "") == branchId) {
            for (const auto& nid : br.value("node_ids", json::array())) bNodes.push_back(nid.get<std::string>());
            break;
        }
    }
    auto it = std::find(bNodes.begin(), bNodes.end(), nodeId);
    if (it == bNodes.end()) return;
    size_t idx = (size_t)(it - bNodes.begin());
    if (unl.count(nodeId)) {
        for (size_t i = idx; i < bNodes.size(); i++) unl.erase(bNodes[i]);
    } else {
        for (size_t i = 0; i <= idx; i++) unl.insert(bNodes[i]);
    }
    cachedMetaTree_ = core_.SetMetaUnlocked({unl.begin(), unl.end()});
    lastMetaRefresh_ = MonotonicSec();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// --- Rendering ---

void DesktopAppWindow::Paint() {
    hits_.clear();
    float W = canvas_.WidthDip();
    float H = canvas_.HeightDip();
    if (W < 100.0f || H < 100.0f) return;

    // Refresh meta tree cache lightly
    if (core_.IsDbReady() && (cachedMetaTree_.empty() || MonotonicSec() - lastMetaRefresh_ > 2.5)) {
        cachedMetaTree_ = core_.GetMetaTreeJson();
        lastMetaRefresh_ = MonotonicSec();
    }

    canvas_.Begin();
    canvas_.Clear(kBg);

    PaintHeader(W);
    PaintSidebar(H);

    // Main content viewport (clipped + scrollable)
    float mainX = kSidebarW;
    float mainY = kHeaderH;
    float mainW = W - kSidebarW;
    float mainH = H - kHeaderH;

    float pad = 18.0f;
    float prevMaxScroll = std::max(0.0f, pad + contentHeight_[activeTab_] - mainH);
    scrollY_[activeTab_] = std::clamp(scrollY_[activeTab_], 0.0f, prevMaxScroll);

    canvas_.PushClip(mainX, mainY, W, H);
    float cx = mainX + pad;
    float cy = mainY + pad - scrollY_[activeTab_];
    float cw = mainW - pad * 2.0f;

    if (activeTab_ != TAB_UPDATES) HideSettingsEdits();

    if (activeTab_ == TAB_PHONE) PaintTabPhone(cx, cy, cw);
    else if (activeTab_ == TAB_COGS) PaintTabCogs(cx, cy, cw);
    else PaintTabUpdates(cx, cy, cw);

    // Subtle scrollbar computed from the freshly measured contentHeight_ (accurate on frame 1!)
    float maxScroll = std::max(0.0f, pad + contentHeight_[activeTab_] - mainH);
    if (scrollY_[activeTab_] > maxScroll) scrollY_[activeTab_] = maxScroll;
    if (maxScroll > 1.0f) {
        float barH = std::max(32.0f, (mainH / (pad + contentHeight_[activeTab_])) * mainH);
        float barY = mainY + (scrollY_[activeTab_] / maxScroll) * (mainH - barH);
        canvas_.FillRoundRect(W - 7.0f, barY, W - 3.0f, barY + barH, 2.0f, kBorder);
    }
    canvas_.PopClip();

    // Hover tooltip bar at bottom-right when hovering a Cog node
    if (!hoveredTooltip_.empty()) {
        float tw = std::min(560.0f, W - kSidebarW - 36.0f);
        float th = canvas_.MeasureTextHeightUtf8(hoveredTooltip_, tw - 24.0f, 12.0f) + 18.0f;
        float tx = W - tw - 16.0f, ty = H - th - 14.0f;
        canvas_.FillRoundRect(tx, ty, tx + tw, ty + th, 10.0f, 0x0f1522, 0.96f);
        canvas_.StrokeRoundRect(tx, ty, tx + tw, ty + th, 10.0f, 1.2f, kGold);
        canvas_.DrawTextUtf8(hoveredTooltip_, tx + 12.0f, ty + 9.0f, tw - 24.0f, th - 14.0f, 12.0f, kText, false, UiCanvas::Align::Left, true);
    }

    // Toast notification pill
    if (!toastMsg_.empty() && MonotonicSec() < toastUntilSec_) {
        float tw = std::min(440.0f, W - 40.0f);
        float tx = (W - tw) * 0.5f, ty = H - 52.0f;
        canvas_.FillRoundRect(tx, ty, tx + tw, ty + 36.0f, 18.0f, 0x162236);
        canvas_.StrokeRoundRect(tx, ty, tx + tw, ty + 36.0f, 18.0f, 1.2f, kGold);
        canvas_.DrawTextUtf8(toastMsg_, tx + 12.0f, ty + 9.0f, tw - 24.0f, 20.0f, 13.0f, kText, true, UiCanvas::Align::Center);
    }

    canvas_.End();
}

void DesktopAppWindow::PaintHeader(float W) {
    canvas_.FillRect(0, 0, W, kHeaderH, 0x0e131d);
    canvas_.Line(0, kHeaderH, W, kHeaderH, 1.0f, kBorder);

    // Brand icon + title + version pill
    if (!brandIcon_.empty()) {
        canvas_.DrawImage(brandIcon_, 14.0f, 10.0f, 50.0f, 46.0f);
    } else {
        canvas_.FillRoundRect(14.0f, 10.0f, 50.0f, 46.0f, 8.0f, kGoldDark);
        canvas_.StrokeRoundRect(14.0f, 10.0f, 50.0f, 46.0f, 8.0f, 1.5f, kGold);
        canvas_.DrawTextUtf8("DH", 14.0f, 18.0f, 36.0f, 22.0f, 14.0f, kGoldBright, true, UiCanvas::Align::Center);
    }
    canvas_.DrawTextUtf8("DotaHelper", 60.0f, 10.0f, 110.0f, 22.0f, 16.0f, kText, true);
    canvas_.FillRoundRect(156.0f, 12.0f, 212.0f, 30.0f, 9.0f, kGoldDark);
    canvas_.StrokeRoundRect(156.0f, 12.0f, 212.0f, 30.0f, 9.0f, 1.0f, kGold, 0.7f);
    canvas_.DrawTextUtf8(std::string("v") + kAppVersion, 156.0f, 13.5f, 56.0f, 16.0f, 11.0f, kGoldBright, true, UiCanvas::Align::Center);
    canvas_.DrawTextUtf8("Балаган безумия · Нативный C++20", 60.0f, 32.0f, 240.0f, 18.0f, 11.5f, kText2);

    // Right controls (laid out right-to-left)
    float rx = W - 14.0f;

    // 1. Live HUD button
    float hudW = 104.0f;
    float hudX = rx - hudW;
    bool hudHov = (hoveredId_ == "hdr_hud");
    canvas_.FillRoundRect(hudX, 13.0f, rx, 43.0f, 8.0f, hudHov ? kGoldBright : kGold);
    canvas_.DrawTextUtf8("⚡ Live HUD", hudX, 19.5f, hudW, 20.0f, 12.5f, 0x0b0e14, true, UiCanvas::Align::Center);
    AddHit(hudX, 13.0f, rx, 43.0f, "hdr_hud", [this]() {
        OpenUrlBrowser("http://127.0.0.1:" + std::to_string(core_.GetSettings().port) + "/");
    });
    rx = hudX - 10.0f;

    // 2. Update chip if available
    auto upd = core_.GetUpdateInfo();
    if (upd.available) {
        float uw = 104.0f, ux = rx - uw;
        canvas_.FillRoundRect(ux, 13.0f, rx, 43.0f, 8.0f, kGreenDark);
        canvas_.StrokeRoundRect(ux, 13.0f, rx, 43.0f, 8.0f, 1.2f, kGreen);
        canvas_.DrawTextUtf8("⬆ v" + upd.latest_version, ux, 19.5f, uw, 20.0f, 12.0f, kGreen, true, UiCanvas::Align::Center);
        AddHit(ux, 13.0f, rx, 43.0f, "hdr_upd", [this]() { activeTab_ = TAB_UPDATES; InvalidateRect(hwnd_, nullptr, FALSE); });
        rx = ux - 8.0f;
    }

    // 3. Live CPU / RAM pill (hide cleanly only if window is narrow AND update badge is shown)
    float stW = 158.0f;
    float resW = 140.0f;
    if (rx - resW - 8.0f - stW >= 292.0f) {
        auto res = GetResourceStats();
        char resBuf[64];
        snprintf(resBuf, sizeof(resBuf), "CPU %.1f%% · %.0f МБ", res.cpu_pct, res.ram_mb);
        float resX = rx - resW;
        canvas_.FillRoundRect(resX, 13.0f, rx, 43.0f, 15.0f, kSurface2);
        canvas_.StrokeRoundRect(resX, 13.0f, rx, 43.0f, 15.0f, 1.0f, kBorder);
        canvas_.DrawTextUtf8(resBuf, resX, 20.0f, resW, 18.0f, 11.5f, kText2, true, UiCanvas::Align::Center, false, true);
        rx = resX - 8.0f;
    }

    // 4. Dota 2 Live Status pill (clickable pause/resume)
    auto set = core_.GetSettings();
    std::string st = core_.GetDotaStatus();
    std::string heroNm = core_.GetHeroName();
    int unlHdr = cachedMetaTree_.is_object() ? cachedMetaTree_.value("unlocked_count", 0) : 0;
    uint32_t dotCol = kMuted;
    std::string stText = "Ждём Dota 2...";
    if (core_.IsLivePaused() || !set.live_watch) { dotCol = kGold; stText = "Пауза скана"; }
    else if (st == "in_game") { dotCol = kGreen; stText = heroNm.empty() ? "В игре · Dota 2" : ("В игре · " + heroNm); }
    else if (st == "in_exchange") { dotCol = kPurple; stText = "Обмен · " + std::to_string(unlHdr) + "/64"; }
    else if (st == "in_menu") { dotCol = kSky; stText = "Dota 2 · В меню"; }

    float stX = std::max(296.0f, rx - stW);
    stW = rx - stX;
    bool stHov = (hoveredId_ == "hdr_status");
    canvas_.FillRoundRect(stX, 13.0f, rx, 43.0f, 15.0f, stHov ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(stX, 13.0f, rx, 43.0f, 15.0f, 1.0f, kBorder);
    canvas_.FillCircle(stX + 15.0f, 28.0f, 4.5f, dotCol);
    canvas_.DrawTextUtf8(stText, stX + 26.0f, 20.0f, stW - 34.0f, 18.0f, 12.0f, kText, true);
    AddHit(stX, 13.0f, rx, 43.0f, "hdr_status", [this]() {
        core_.ToggleLivePause();
        ShowToast(core_.IsLivePaused() ? "Автоскан на паузе" : "Автоскан возобновлён");
    });
}

void DesktopAppWindow::PaintSidebar(float H) {
    canvas_.FillRect(0, kHeaderH, kSidebarW, H, 0x0e131d);
    canvas_.Line(kSidebarW, kHeaderH, kSidebarW, H, 1.0f, kBorder);

    struct NavItem { TabId id; const char* label; std::string badge; };
    int unl = cachedMetaTree_.is_object() ? cachedMetaTree_.value("unlocked_count", 0) : 0;
    int tot = cachedMetaTree_.is_object() ? cachedMetaTree_.value("total_nodes", 64) : 64;
    NavItem items[3] = {
        {TAB_PHONE,   "📱 Телефон и Сеть", ""},
        {TAB_COGS,    "⚙️ Шестерёнки",     std::to_string(unl) + "/" + std::to_string(tot)},
        {TAB_UPDATES, "🔄 Обновления и ИИ", ""},
    };

    float y = kHeaderH + 14.0f;
    for (const auto& it : items) {
        bool active = (activeTab_ == it.id);
        std::string hid = "nav_" + std::to_string((int)it.id);
        bool hov = (hoveredId_ == hid);
        if (active) {
            canvas_.FillRoundRect(10.0f, y, kSidebarW - 10.0f, y + 38.0f, 9.0f, kGoldDark);
            canvas_.StrokeRoundRect(10.0f, y, kSidebarW - 10.0f, y + 38.0f, 9.0f, 1.0f, kGold, 0.75f);
        } else if (hov) {
            canvas_.FillRoundRect(10.0f, y, kSidebarW - 10.0f, y + 38.0f, 9.0f, kSurface2);
        }
        canvas_.DrawTextUtf8(it.label, 20.0f, y + 10.0f, kSidebarW - (it.badge.empty() ? 36.0f : 72.0f), 20.0f, 13.0f,
                             active ? kGoldBright : kText, active);
        if (!it.badge.empty()) {
            canvas_.FillRoundRect(kSidebarW - 56.0f, y + 9.0f, kSidebarW - 18.0f, y + 29.0f, 8.0f, kSurface2);
            canvas_.DrawTextUtf8(it.badge, kSidebarW - 56.0f, y + 11.5f, 38.0f, 16.0f, 10.5f, kGoldBright, true, UiCanvas::Align::Center);
        }
        TabId tid = it.id;
        AddHit(10.0f, y, kSidebarW - 10.0f, y + 38.0f, hid, [this, tid]() {
            activeTab_ = tid;
            hoveredTooltip_.clear();
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
        y += 46.0f;
    }

    // Bottom info card
    float footY = H - 76.0f;
    canvas_.FillRoundRect(12.0f, footY, kSidebarW - 12.0f, H - 14.0f, 10.0f, kSurface);
    canvas_.StrokeRoundRect(12.0f, footY, kSidebarW - 12.0f, H - 14.0f, 10.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("100% локально · C++20\nVAC-Safe · 0% GPU\nКлиентов HUD: " + std::to_string(core_.WsClientCount()),
                         22.0f, footY + 9.0f, kSidebarW - 44.0f, 48.0f, 11.0f, kText2, false, UiCanvas::Align::Left, true);
}

void DesktopAppWindow::PaintTabPhone(float x, float y, float w) {
    float startY = y;
    auto set = core_.GetSettings();
    // Non-blocking peek: never stall the UI thread on COM Firewall / network queries!
    auto addrs = core_.PeekLanAddressesCached();
    auto ps = core_.PeekPortStatusCached();

    std::string lanUrl = "http://127.0.0.1:" + std::to_string(set.port);
    std::string lanHint = "Проверь подключение ПК к Wi-Fi / роутеру";
    for (const auto& a : addrs) {
        if (a.kind == "lan") {
            lanUrl = a.url;
            lanHint = a.label + " · Телефон и ПК должны быть в одном Wi-Fi";
            break;
        }
    }
    if (lanUrl != cachedQrUrl_) {
        cachedQrUrl_ = lanUrl;
        cachedQr_ = GenerateQrMatrix(lanUrl);
    }

    // Row 1: 2 side-by-side cards (QR Card + Port & Firewall Card)
    float gap = 14.0f;
    float colW = (w - gap) * 0.5f;
    float row1H = 262.0f;

    // --- Left Card: QR Code for Phone ---
    canvas_.FillRoundRect(x, y, x + colW, y + row1H, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + colW, y + row1H, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("📱 Подключение телефона (Wi-Fi)", x + 16.0f, y + 14.0f, colW - 32.0f, 22.0f, 14.5f, kText, true);

    float qrSz = 142.0f;
    float qrX = x + (colW - qrSz) * 0.5f;
    canvas_.DrawQr(cachedQr_, qrX, y + 42.0f, qrSz);
    canvas_.DrawTextUtf8(lanUrl, x + 12.0f, y + 190.0f, colW - 24.0f, 18.0f, 12.5f, kGoldBright, true, UiCanvas::Align::Center, false, true);
    canvas_.DrawTextUtf8(lanHint, x + 12.0f, y + 209.0f, colW - 24.0f, 16.0f, 11.0f, kText2, false, UiCanvas::Align::Center);

    float bW = (colW - 40.0f) * 0.5f;
    float bY = y + 228.0f;
    canvas_.FillRoundRect(x + 14.0f, bY, x + 14.0f + bW, bY + 26.0f, 7.0f, hoveredId_ == "btn_copy" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(x + 14.0f, bY, x + 14.0f + bW, bY + 26.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("📋 Копировать", x + 14.0f, bY + 5.0f, bW, 18.0f, 11.5f, kText, true, UiCanvas::Align::Center);
    AddHit(x + 14.0f, bY, x + 14.0f + bW, bY + 26.0f, "btn_copy", [this, lanUrl]() {
        CopyUtf8ToClipboard(hwnd_, lanUrl);
        ShowToast("Ссылка скопирована: " + lanUrl);
    });

    float b2X = x + 26.0f + bW;
    canvas_.FillRoundRect(b2X, bY, b2X + bW, bY + 26.0f, 7.0f, hoveredId_ == "btn_net" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(b2X, bY, b2X + bW, bY + 26.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🔄 Обновить сеть", b2X, bY + 5.0f, bW, 18.0f, 11.5f, kText, true, UiCanvas::Align::Center);
    AddHit(b2X, bY, b2X + bW, bY + 26.0f, "btn_net", [this]() {
        std::thread([this]() {
            core_.GetLanAddressesCached(true);
            core_.GetPortStatusCached(true);
            core_.NotifyUi();
        }).detach();
        cachedQrUrl_.clear();
        ShowToast("Обновляем сеть и QR...");
    });

    // --- Right Card: Firewall Port Status + 1-Click Open ---
    float rx = x + colW + gap;
    canvas_.FillRoundRect(rx, y, rx + colW, y + row1H, 12.0f, kSurface);
    canvas_.StrokeRoundRect(rx, y, rx + colW, y + row1H, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🛡️ Доступ с телефона (Порт " + std::to_string(set.port) + ")", rx + 16.0f, y + 14.0f, colW - 32.0f, 22.0f, 14.5f, kText, true);

    uint32_t pBg = ps.open ? kGreenDark : kRedDark;
    uint32_t pCol = ps.open ? kGreen : kRed;
    canvas_.FillRoundRect(rx + 16.0f, y + 46.0f, rx + colW - 16.0f, y + 132.0f, 10.0f, pBg);
    canvas_.StrokeRoundRect(rx + 16.0f, y + 46.0f, rx + colW - 16.0f, y + 132.0f, 10.0f, 1.2f, pCol);
    canvas_.FillCircle(rx + 32.0f, y + 66.0f, 5.0f, pCol);
    canvas_.DrawTextUtf8(ps.status_ru.empty() ? "Проверка порта..." : ps.status_ru,
                         rx + 44.0f, y + 57.0f, colW - 68.0f, 22.0f, 13.5f, kText, true);
    canvas_.DrawTextUtf8(ps.detail_ru, rx + 28.0f, y + 83.0f, colW - 56.0f, 44.0f, 11.5f, kText2, false, UiCanvas::Align::Left, true);

    // 1-Click Open Port Button
    float opY = y + 146.0f;
    bool opHov = (hoveredId_ == "btn_port");
    uint32_t opBg = portBusy_ ? kSurface2 : (ps.open ? (opHov ? kSurfaceHov : kSurface2) : (opHov ? kGoldBright : kGold));
    uint32_t opTxt = (!portBusy_ && !ps.open) ? 0x0b0e14 : kText;
    canvas_.FillRoundRect(rx + 16.0f, opY, rx + colW - 16.0f, opY + 38.0f, 9.0f, opBg);
    if (ps.open || portBusy_) canvas_.StrokeRoundRect(rx + 16.0f, opY, rx + colW - 16.0f, opY + 38.0f, 9.0f, 1.0f, kBorder);
    std::string opLbl = portBusy_ ? "⏳ Подтверди окно Windows (UAC)..."
                                  : (ps.open ? ("✅ Порт " + std::to_string(set.port) + " открыт (пересоздать)")
                                             : ("🛡️ Открыть порт " + std::to_string(set.port) + " для телефона"));
    canvas_.DrawTextUtf8(opLbl, rx + 16.0f, opY + 10.0f, colW - 32.0f, 20.0f, 12.5f, opTxt, true, UiCanvas::Align::Center);
    if (!portBusy_) {
        AddHit(rx + 16.0f, opY, rx + colW - 16.0f, opY + 38.0f, "btn_port", [this]() {
            portBusy_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            std::thread([this]() {
                auto res = core_.OpenPortUac();
                portBusy_ = false;
                toastMsg_ = res.open ? "✅ Порт открыт! Можно сканировать QR." : (res.error.empty() ? "Порт не открыт." : res.error);
                toastUntilSec_ = MonotonicSec() + 3.2;
                PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0);
            }).detach();
        });
    }

    float chkY = y + 194.0f;
    canvas_.FillRoundRect(rx + 16.0f, chkY, rx + colW - 16.0f, chkY + 30.0f, 8.0f, hoveredId_ == "btn_chkport" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(rx + 16.0f, chkY, rx + colW - 16.0f, chkY + 30.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🔍 Проверить состояние порта", rx + 16.0f, chkY + 7.0f, colW - 32.0f, 18.0f, 12.0f, kText2, true, UiCanvas::Align::Center);
    AddHit(rx + 16.0f, chkY, rx + colW - 16.0f, chkY + 30.0f, "btn_chkport", [this]() {
        std::thread([this]() {
            core_.GetPortStatusCached(true);
            core_.NotifyUi();
        }).detach();
        ShowToast("Состояние порта проверено");
    });

    canvas_.DrawTextUtf8("Только домашняя сеть (Private/Domain) · Никаких VPN/Tailscale",
                         rx + 16.0f, y + 234.0f, colW - 32.0f, 18.0f, 10.5f, kMuted, false, UiCanvas::Align::Center);

    y += row1H + 14.0f;

    // Row 2: Scan Frequency Selector Card
    float freqH = 114.0f;
    canvas_.FillRoundRect(x, y, x + w, y + freqH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + freqH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("⚡ Частота скана экрана Dota 2", x + 16.0f, y + 13.0f, w - 32.0f, 20.0f, 14.0f, kText, true);

    static const double kFreqs[5] = {0.5, 1.0, 1.5, 2.0, 3.0};
    static const char* kFreqLbl[5] = {"0.5 сек", "1.0 сек ★", "1.5 сек", "2.0 сек", "3.0 сек"};
    float fg = 8.0f;
    float fw = (w - 32.0f - fg * 4.0f) / 5.0f;
    float fy = y + 42.0f;
    for (int i = 0; i < 5; i++) {
        float fx = x + 16.0f + i * (fw + fg);
        bool act = std::fabs(set.live_interval_sec - kFreqs[i]) < 0.05;
        std::string hid = "freq_" + std::to_string(i);
        bool hov = (hoveredId_ == hid);
        canvas_.FillRoundRect(fx, fy, fx + fw, fy + 34.0f, 8.0f, act ? kGoldDark : (hov ? kSurfaceHov : kSurface2));
        canvas_.StrokeRoundRect(fx, fy, fx + fw, fy + 34.0f, 8.0f, act ? 1.5f : 1.0f, act ? kGold : kBorder);
        canvas_.DrawTextUtf8(kFreqLbl[i], fx, fy + 8.5f, fw, 18.0f, 12.5f, act ? kGoldBright : kText, act, UiCanvas::Align::Center);
        double sec = kFreqs[i];
        AddHit(fx, fy, fx + fw, fy + 34.0f, hid, [this, sec]() {
            core_.UpdateSettings({{"live_interval_sec", sec}});
            char msg[64];
            snprintf(msg, sizeof(msg), "Частота скана: каждые %.1f сек", sec);
            ShowToast(msg);
        });
    }

    std::string note = "Нативный C++ SIMD + пропуск статичных кадров: ~0.1–0.4% CPU, 0% GPU, 0 потерь FPS.";
    if (set.live_interval_sec <= 0.6) note = "Максимальная отзывчивость (2 кадра/сек): мгновенная реакция на лавку (<0.6% CPU, 0% GPU).";
    else if (set.live_interval_sec >= 2.0) note = "Ультра-экономный режим (<0.15% CPU, ~20 МБ RAM): идеально для ноутбуков и слабых ПК.";
    canvas_.DrawTextUtf8(note, x + 16.0f, y + 84.0f, w - 32.0f, 20.0f, 11.5f, kText2);

    y += freqH + 14.0f;

    // Row 3: System Toggles (Autostart, Start Minimized, Live Watch, Auto Update)
    float togH = 166.0f;
    canvas_.FillRoundRect(x, y, x + w, y + togH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + togH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("⚙️ Поведение приложения", x + 16.0f, y + 13.0f, w - 32.0f, 20.0f, 14.0f, kText, true);

    bool autoStart = GetAutostart();
    struct TogRow { const char* id; const char* title; bool val; std::function<void()> click; };
    TogRow rows[4] = {
        {"tog_live", "Автоскан Dota 2 в реальном времени (ждёт запуска игры в фоне)", set.live_watch, [this, set]() {
            core_.UpdateSettings({{"live_watch", !set.live_watch}});
            ShowToast(!set.live_watch ? "Автоскан включён" : "Автоскан выключен");
        }},
        {"tog_as", "Запускать вместе с Windows (автозагрузка в системный трей)", autoStart, [this, autoStart]() {
            bool en = SetAutostart(!autoStart);
            ShowToast(en ? "🚀 Автозагрузка с Windows включена" : "Автозагрузка отключена");
        }},
        {"tog_min", "Сворачивать в трей сразу при запуске", set.start_minimized, [this, set]() {
            core_.UpdateSettings({{"start_minimized", !set.start_minimized}});
        }},
        {"tog_upd", "Автоматически проверять обновления на GitHub Releases", set.auto_check_updates, [this, set]() {
            core_.UpdateSettings({{"auto_check_updates", !set.auto_check_updates}});
        }},
    };

    float ty = y + 42.0f;
    for (int i = 0; i < 4; i++) {
        bool hov = (hoveredId_ == rows[i].id);
        if (hov) canvas_.FillRoundRect(x + 10.0f, ty - 2.0f, x + w - 10.0f, ty + 26.0f, 7.0f, kSurface2);
        canvas_.DrawTextUtf8(rows[i].title, x + 18.0f, ty + 4.0f, w - 84.0f, 20.0f, 12.5f, kText);
        // Native pill switch
        float sx = x + w - 58.0f, sy = ty + 3.0f;
        canvas_.FillRoundRect(sx, sy, sx + 40.0f, sy + 20.0f, 10.0f, rows[i].val ? kGreen : 0x2a3548);
        canvas_.FillCircle(rows[i].val ? (sx + 30.0f) : (sx + 10.0f), sy + 10.0f, 7.5f, 0xffffff);
        AddHit(x + 10.0f, ty - 2.0f, x + w - 10.0f, ty + 26.0f, rows[i].id, rows[i].click);
        ty += 29.0f;
    }

    contentHeight_[TAB_PHONE] = (y + togH) - startY + 20.0f;
}

void DesktopAppWindow::PaintTabCogs(float x, float y, float w) {
    float startY = y;
    const auto& mt = cachedMetaTree_;
    if (mt.empty() || !mt.contains("branches") || mt["branches"].empty()) {
        canvas_.DrawTextUtf8("Загружаем дерево Странного обмена (64 узла)...", x, y, w, 30.0f, 14.0f, kText2);
        contentHeight_[TAB_COGS] = 100.0f;
        return;
    }

    int ptsSpent = mt.value("points_spent", 0);
    int ptsTot = mt.value("points_total", 146);
    int nextCog = mt.value("next_point_cogs", 20);
    std::string phase = mt.value("phase_summary", "");
    std::string respecTip = mt.value("respec_tip", "");
    bool liveExchange = (core_.GetDotaStatus() == "in_exchange");

    // Header + Phase banner card
    float phH = canvas_.MeasureTextHeightUtf8(phase, w - 32.0f, 12.5f) + 56.0f;
    canvas_.FillRoundRect(x, y, x + w, y + phH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + phH, 12.0f, 1.0f, liveExchange ? kPurple : kGold, liveExchange ? 0.85f : 0.55f);
    canvas_.DrawTextUtf8(liveExchange ? "⚙️ Странный обмен · ⚡ Читается с экрана Dota 2" : "⚙️ Странный обмен — авточтение с экрана Dota 2",
                         x + 16.0f, y + 12.0f, w - 330.0f, 22.0f, 14.0f, liveExchange ? 0xd8b4fe : kText, true);

    std::string statLbl = "Потрачено: " + std::to_string(ptsSpent) + "/" + std::to_string(ptsTot) +
                          " очк. · след. = " + std::to_string(nextCog) + " ⚙️";
    canvas_.DrawTextUtf8(statLbl, x + w - 310.0f, y + 14.0f, 210.0f, 18.0f, 11.5f, kGoldBright, true, UiCanvas::Align::Right);

    canvas_.FillRoundRect(x + w - 92.0f, y + 10.0f, x + w - 14.0f, y + 34.0f, 7.0f, hoveredId_ == "cog_rst" ? kRedDark : kSurface2);
    canvas_.StrokeRoundRect(x + w - 92.0f, y + 10.0f, x + w - 14.0f, y + 34.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("Сбросить", x + w - 92.0f, y + 14.0f, 78.0f, 18.0f, 11.5f, kText2, true, UiCanvas::Align::Center);
    AddHit(x + w - 92.0f, y + 10.0f, x + w - 14.0f, y + 34.0f, "cog_rst", [this]() {
        cachedMetaTree_ = core_.SetMetaUnlocked({});
        ShowToast("Отметки шестерёнок сброшены");
    });

    canvas_.DrawTextUtf8(phase, x + 16.0f, y + 40.0f, w - 32.0f, phH - 46.0f, 12.5f, kText, false, UiCanvas::Align::Left, true);
    y += phH + 10.0f;

    if (!respecTip.empty()) {
        float rtH = canvas_.MeasureTextHeightUtf8(respecTip, w - 32.0f, 12.0f) + 22.0f;
        canvas_.FillRoundRect(x, y, x + w, y + rtH, 10.0f, kGoldDark);
        canvas_.StrokeRoundRect(x, y, x + w, y + rtH, 10.0f, 1.2f, kGold);
        canvas_.DrawTextUtf8(respecTip, x + 16.0f, y + 11.0f, w - 32.0f, rtH - 16.0f, 12.0f, kGoldBright, true, UiCanvas::Align::Left, true);
        y += rtH + 10.0f;
    }

    // Top 3 Next Recommendations Cards
    const auto& recs = mt.value("next_recommendations", json::array());
    if (!recs.empty()) {
        float gap = 10.0f;
        int n = (int)std::min<size_t>(3, recs.size());
        float cw = (w - gap * (n - 1)) / (float)n;
        float ch = 128.0f;
        for (int i = 0; i < n; i++) {
            const auto& r = recs[i];
            float rx = x + i * (cw + gap);
            std::string nid = r.value("node_id", "");
            std::string ptier = r.value("priority_tier", "A");
            canvas_.FillRoundRect(rx, y, rx + cw, y + ch, 11.0f, kSurface);
            canvas_.StrokeRoundRect(rx, y, rx + cw, y + ch, 11.0f, 1.2f, i == 0 ? kGreen : kBorder);

            canvas_.DrawTextUtf8("#" + std::to_string(i + 1) + " · " + r.value("branch_ru", "") + " T" + std::to_string(r.value("tier", 1)),
                                 rx + 12.0f, y + 10.0f, cw - 60.0f, 16.0f, 11.0f, kGoldBright, true);
            uint32_t tc = (ptier == "S+") ? kGold : kSky;
            canvas_.FillRoundRect(rx + cw - 42.0f, y + 8.0f, rx + cw - 10.0f, y + 25.0f, 6.0f, kSurface2);
            canvas_.DrawTextUtf8(ptier, rx + cw - 42.0f, y + 9.5f, 32.0f, 15.0f, 10.5f, tc, true, UiCanvas::Align::Center);

            canvas_.DrawTextUtf8(r.value("name_ru", ""), rx + 12.0f, y + 28.0f, cw - 24.0f, 18.0f, 13.0f, kText, true);
            canvas_.DrawTextUtf8(r.value("reason_ru", r.value("description_ru", "")),
                                 rx + 12.0f, y + 48.0f, cw - 24.0f, 44.0f, 11.0f, kText2, false, UiCanvas::Align::Left, true);

            canvas_.DrawTextUtf8("Цена: " + std::to_string(r.value("cost", 1)) + " очк.", rx + 12.0f, y + ch - 26.0f, 90.0f, 16.0f, 11.0f, kMuted);
            std::string bid = "rec_" + nid;
            canvas_.FillRoundRect(rx + cw - 92.0f, y + ch - 30.0f, rx + cw - 10.0f, y + ch - 8.0f, 6.0f,
                                  hoveredId_ == bid ? kGoldBright : kGold);
            canvas_.DrawTextUtf8("✓ Отметить", rx + cw - 92.0f, y + ch - 26.5f, 82.0f, 16.0f, 11.0f, 0x0b0e14, true, UiCanvas::Align::Center);
            AddHit(rx + cw - 92.0f, y + ch - 30.0f, rx + cw - 10.0f, y + ch - 8.0f, bid, [this, nid]() { ToggleCogNode(nid); });
        }
        y += ch + 14.0f;
    }

    // Interactive 8x8 Tree
    std::set<std::string> unl, recSet;
    for (const auto& u : mt.value("unlocked_nodes", json::array())) unl.insert(u.get<std::string>());
    for (const auto& r : recs) recSet.insert(r.value("node_id", ""));
    const auto& nodes = mt.value("nodes", json::object());
    const auto& branches = mt.value("branches", json::array());

    float rowH = 44.0f, rowGap = 5.0f;
    float treeH = 38.0f + (float)branches.size() * (rowH + rowGap) + 8.0f;
    canvas_.FillRoundRect(x, y, x + w, y + treeH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + treeH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("Дерево 8×8 (клик отмечает узел и все требования · наведи для совета)", x + 14.0f, y + 11.0f, w - 28.0f, 18.0f, 12.5f, kText, true);

    float lblW = 108.0f;
    float cg = 4.0f;
    float cellW = (w - 28.0f - lblW - cg * 8.0f) / 8.0f;
    float by = y + 36.0f;
    for (const auto& br : branches) {
        uint32_t bCol = ParseHexColor(br.value("color", "#d4a54a"), kGold);
        const auto& nids = br.value("node_ids", json::array());
        int done = 0;
        for (const auto& id : nids) if (unl.count(id.get<std::string>())) done++;

        canvas_.FillRect(x + 14.0f, by + 3.0f, x + 17.5f, by + rowH - 3.0f, bCol);
        canvas_.DrawTextUtf8(br.value("name_ru", ""), x + 23.0f, by + 5.0f, lblW - 12.0f, 16.0f, 12.0f, kText, true);
        canvas_.DrawTextUtf8(std::to_string(done) + "/8 · " + br.value("rank_tag", ""),
                             x + 23.0f, by + 23.0f, lblW - 12.0f, 15.0f, 9.5f, kText2);

        for (size_t i = 0; i < nids.size() && i < 8; i++) {
            std::string nid = nids[i].get<std::string>();
            if (!nodes.contains(nid)) continue;
            const auto& n = nodes[nid];
            float nx = x + 14.0f + lblW + cg + i * (cellW + cg);
            bool isU = unl.count(nid) > 0;
            bool isR = recSet.count(nid) > 0;
            std::string ptier = n.value("priority_tier", "B");
            std::string hid = "cog_" + nid;
            bool hov = (hoveredId_ == hid);

            uint32_t bg = isU ? kGreenDark : (hov ? kSurfaceHov : kSurface2);
            uint32_t bd = isU ? kGreen : (isR ? kGold : (ptier == "TRAP" ? 0x5c2b33 : kBorder));
            canvas_.FillRoundRect(nx, by, nx + cellW, by + rowH, 7.0f, bg);
            canvas_.StrokeRoundRect(nx, by, nx + cellW, by + rowH, 7.0f, (isR || isU) ? 1.4f : 1.0f, bd);

            std::string title = (isU ? "✓ " : "") + n.value("name_ru", "");
            canvas_.DrawTextUtf8(title, nx + 5.0f, by + 4.0f, cellW - 10.0f, 16.0f, 10.0f, isU ? 0xa7f3d0 : kText, isU || isR);
            canvas_.DrawTextUtf8("T" + std::to_string(n.value("tier", 1)) + " · " + std::to_string(n.value("cost", 1)) + "оч",
                                 nx + 5.0f, by + 25.0f, cellW - 10.0f, 14.0f, 9.5f, isR ? kGoldBright : kMuted);

            std::string tip = n.value("branch_ru", "") + " T" + std::to_string(n.value("tier", 1)) + " · " +
                              n.value("name_ru", "") + " (" + std::to_string(n.value("cost", 1)) + " очк., " + ptier + ")\n" +
                              n.value("description_ru", "") + "\n" + n.value("reason_ru", "");
            AddHit(nx, by, nx + cellW, by + rowH, hid, [this, nid]() { ToggleCogNode(nid); }, tip);
        }
        by += rowH + rowGap;
    }
    y += treeH + 14.0f;

    // Hero Unlocks Priority + Farming Tips side-by-side
    const auto& heroes = mt.value("hero_unlock_guide", json::array());
    const auto& tips = mt.value("farming_tips", json::array());
    float halfW = (w - 14.0f) * 0.5f;

    float hCardH = 42.0f + (float)std::min<size_t>(8, heroes.size()) * 48.0f + 8.0f;
    canvas_.FillRoundRect(x, y, x + halfW, y + hCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + halfW, y + hCardH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🦸 Кого открывать за 100 ⚙️", x + 14.0f, y + 12.0f, halfW - 28.0f, 20.0f, 13.5f, kText, true);

    float hy = y + 38.0f;
    for (size_t i = 0; i < heroes.size() && i < 8; i++) {
        const auto& h = heroes[i];
        std::string hid = h.value("hero_id", "");
        if (auto* im = GetHeroThumb(hid)) canvas_.DrawImage(*im, x + 14.0f, hy + 4.0f, x + 64.0f, hy + 34.0f);
        canvas_.DrawTextUtf8(h.value("name_ru", hid), x + 72.0f, hy + 2.0f, halfW - 130.0f, 16.0f, 12.0f, kText, true);
        canvas_.DrawTextUtf8(h.value("reason_ru", ""), x + 72.0f, hy + 18.0f, halfW - 125.0f, 26.0f, 10.2f, kText2, false, UiCanvas::Align::Left, true);
        std::string tier = h.value("tier", "A");
        uint32_t tc = (tier == "S+" || tier == "S") ? kGoldBright : (tier == "TRAP" ? kRed : kSky);
        canvas_.FillRoundRect(x + halfW - 50.0f, hy + 8.0f, x + halfW - 12.0f, hy + 28.0f, 6.0f, kSurface2);
        canvas_.DrawTextUtf8(tier, x + halfW - 50.0f, hy + 10.5f, 38.0f, 15.0f, 10.5f, tc, true, UiCanvas::Align::Center);
        hy += 48.0f;
    }

    float tx = x + halfW + 14.0f;
    float tCurY = y + 40.0f;
    std::vector<float> tipHeights;
    for (const auto& t : tips) {
        float th = canvas_.MeasureTextHeightUtf8(t.get<std::string>(), halfW - 28.0f, 11.5f) + 10.0f;
        tipHeights.push_back(th);
        tCurY += th;
    }
    float tCardH = std::max(hCardH, (tCurY - y) + 10.0f);
    canvas_.FillRoundRect(tx, y, tx + halfW, y + tCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(tx, y, tx + halfW, y + tCardH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("💡 Фарм шестерёнок и лайфхаки", tx + 14.0f, y + 12.0f, halfW - 28.0f, 20.0f, 13.5f, kText, true);

    float ty2 = y + 40.0f;
    for (size_t i = 0; i < tips.size(); i++) {
        canvas_.DrawTextUtf8(tips[i].get<std::string>(), tx + 14.0f, ty2, halfW - 28.0f, tipHeights[i], 11.5f, kText2, false, UiCanvas::Align::Left, true);
        ty2 += tipHeights[i];
    }

    contentHeight_[TAB_COGS] = (y + std::max(hCardH, tCardH)) - startY + 24.0f;
}

void DesktopAppWindow::PaintTabUpdates(float x, float y, float w) {
    float startY = y;
    auto upd = core_.GetUpdateInfo();
    auto set = core_.GetSettings();

    // Card 1: GitHub Releases Auto-Updater (dynamic height so notes NEVER overflow card border!)
    std::string cleanNotes = (upd.available && !upd.notes.empty()) ? CleanReleaseNotes(upd.notes) : "";
    float notesBoxH = 0.0f;
    if (!cleanNotes.empty()) {
        float measured = canvas_.MeasureTextHeightUtf8(cleanNotes, w - 52.0f, 11.5f);
        notesBoxH = std::clamp(measured + 18.0f, 44.0f, 160.0f);
    }
    float uCardH = !cleanNotes.empty() ? (122.0f + notesBoxH + 14.0f) : 124.0f;
    canvas_.FillRoundRect(x, y, x + w, y + uCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + uCardH, 12.0f, 1.0f, upd.available ? kGold : kBorder, upd.available ? 0.55f : 1.0f);
    canvas_.DrawTextUtf8("🔄 Автообновления через GitHub Releases", x + 16.0f, y + 14.0f, w - 190.0f, 22.0f, 14.5f, kText, true);
    canvas_.DrawTextUtf8(std::string("Текущая версия: v") + kAppVersion, x + w - 180.0f, y + 16.0f, 164.0f, 18.0f, 12.0f, kGoldBright, true, UiCanvas::Align::Right);

    std::string msg = "Нажми «Проверить обновления», чтобы свериться с GitHub.";
    uint32_t msgCol = kText2;
    if (updateBusy_) { msg = "⏳ Скачиваем / проверяем обновление на GitHub Releases..."; msgCol = kSky; }
    else if (!upd.error.empty()) { msg = upd.error; msgCol = kRed; }
    else if (upd.available) {
        char buf[160];
        snprintf(buf, sizeof(buf), "🎉 Доступна новая версия v%s (%.1f МБ)!", upd.latest_version.c_str(), upd.asset_size_mb);
        msg = buf;
        msgCol = kGreen;
    } else if (upd.checked) {
        msg = "✅ У тебя установлена актуальная версия v" + upd.current_version + ".";
        msgCol = kGreen;
    }
    canvas_.DrawTextUtf8(msg, x + 16.0f, y + 46.0f, w - 32.0f, 22.0f, 13.0f, msgCol, true);

    float bx = x + 16.0f, by = y + 78.0f;
    float btnCheckW = std::min(176.0f, (w - 52.0f) * 0.33f);
    canvas_.FillRoundRect(bx, by, bx + btnCheckW, by + 32.0f, 8.0f, hoveredId_ == "upd_chk" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(bx, by, bx + btnCheckW, by + 32.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🔍 Проверить обновления", bx, by + 7.5f, btnCheckW, 18.0f, 12.0f, kText, true, UiCanvas::Align::Center);
    AddHit(bx, by, bx + btnCheckW, by + 32.0f, "upd_chk", [this]() {
        if (updateBusy_) return;
        updateBusy_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        std::thread([this]() {
            core_.CheckUpdatesNow();
            updateBusy_ = false;
            PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0);
        }).detach();
    });
    bx += btnCheckW + 10.0f;

    if (upd.available && !upd.download_url.empty()) {
        float btnInstW = std::min(188.0f, (w - 52.0f) * 0.36f);
        canvas_.FillRoundRect(bx, by, bx + btnInstW, by + 32.0f, 8.0f, hoveredId_ == "upd_inst" ? kGoldBright : kGold);
        canvas_.DrawTextUtf8("⬇️ Установить v" + upd.latest_version, bx, by + 7.5f, btnInstW, 18.0f, 12.0f, 0x0b0e14, true, UiCanvas::Align::Center);
        AddHit(bx, by, bx + btnInstW, by + 32.0f, "upd_inst", [this, upd]() {
            if (updateBusy_) return;
            updateBusy_ = true;
            ShowToast("⬇️ Скачиваю v" + upd.latest_version + " — приложение обновится и перезапустится...", 8.0);
            InvalidateRect(hwnd_, nullptr, FALSE);
            std::thread([this, upd]() {
                std::string err;
                bool ok = core_.InstallUpdateNow(upd.download_url, upd.asset_name, err);
                updateBusy_ = false;
                if (!ok) {
                    toastMsg_ = "Ошибка обновления: " + err;
                    toastUntilSec_ = MonotonicSec() + 5.0;
                }
                PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0);
            }).detach();
        });
        bx += btnInstW + 10.0f;
    }

    float btnGhW = std::min(148.0f, std::max(116.0f, x + w - 16.0f - bx));
    canvas_.FillRoundRect(bx, by, bx + btnGhW, by + 32.0f, 8.0f, hoveredId_ == "upd_gh" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(bx, by, bx + btnGhW, by + 32.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🌐 Открыть GitHub", bx, by + 7.5f, btnGhW, 18.0f, 12.0f, kText2, true, UiCanvas::Align::Center);
    AddHit(bx, by, bx + btnGhW, by + 32.0f, "upd_gh", []() {
        OpenUrlBrowser(std::string("https://github.com/") + kGithubRepo);
    });

    if (!cleanNotes.empty()) {
        float ny = y + 120.0f;
        canvas_.FillRoundRect(x + 16.0f, ny, x + w - 16.0f, ny + notesBoxH, 8.0f, kBg);
        canvas_.StrokeRoundRect(x + 16.0f, ny, x + w - 16.0f, ny + notesBoxH, 8.0f, 1.0f, kBorder, 0.7f);
        canvas_.DrawTextUtf8(cleanNotes, x + 26.0f, ny + 9.0f, w - 52.0f, notesBoxH - 16.0f, 11.5f, kText2, false, UiCanvas::Align::Left, true);
    }

    y += uCardH + 14.0f;

    // Card 2: Optional AI & Hotkey Settings (uses real native Win32 EDIT boxes!)
    float aiH = 262.0f;
    canvas_.FillRoundRect(x, y, x + w, y + aiH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + aiH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8("🧠 Опциональный ИИ (кнопка 🧠 на телефоне) и Хоткей", x + 16.0f, y + 14.0f, w - 32.0f, 22.0f, 14.0f, kText, true);

    auto pub = set.PublicJson();
    std::string keyLbl = pub.value("openai_api_key_set", false)
                             ? ("OpenAI API Key (задан: " + pub.value("openai_api_key_masked", "") + " — оставь пустым, чтобы не менять):")
                             : "OpenAI API Key (не задан — весь локальный режим 100% бесплатен!):";
    canvas_.DrawTextUtf8(keyLbl, x + 16.0f, y + 46.0f, w - 32.0f, 18.0f, 11.5f, kText2);

    float halfW = (w - 46.0f) * 0.5f;
    canvas_.DrawTextUtf8("HTTP прокси для OpenAI (опционально):", x + 16.0f, y + 106.0f, halfW, 18.0f, 11.5f, kText2);
    canvas_.DrawTextUtf8("Горячая клавиша ручного скана (например F8):", x + 16.0f + halfW + 14.0f, y + 106.0f, halfW, 18.0f, 11.5f, kText2);

    PositionSettingsEdits(x, w, y);

    // Model selector pills (responsive width so they never clip at 780 DIP!)
    canvas_.DrawTextUtf8("Модель ИИ:", x + 16.0f, y + 168.0f, 86.0f, 20.0f, 12.0f, kText2);
    static const char* kModels[4] = {"gpt-6.2-sol", "gpt-6-luna", "gpt-6.1-terra", "gpt-6.2-astra"};
    float modGap = 8.0f;
    float modW = std::min(108.0f, std::max(84.0f, (w - 118.0f - modGap * 3.0f) / 4.0f));
    float mx = x + 102.0f;
    for (int i = 0; i < 4; i++) {
        bool act = (set.openai_model == kModels[i]);
        std::string hid = "mod_" + std::to_string(i);
        canvas_.FillRoundRect(mx, y + 164.0f, mx + modW, y + 190.0f, 7.0f, act ? kGoldDark : kSurface2);
        canvas_.StrokeRoundRect(mx, y + 164.0f, mx + modW, y + 190.0f, 7.0f, 1.0f, act ? kGold : kBorder);
        canvas_.DrawTextUtf8(kModels[i], mx, y + 169.0f, modW, 16.0f, 11.0f, act ? kGoldBright : kText2, act, UiCanvas::Align::Center);
        std::string mname = kModels[i];
        AddHit(mx, y + 164.0f, mx + modW, y + 190.0f, hid, [this, mname]() {
            core_.UpdateSettings({{"openai_model", mname}});
            ShowToast("Модель ИИ: " + mname);
        });
        mx += modW + modGap;
    }

    // Save button
    float svY = y + 208.0f;
    canvas_.FillRoundRect(x + 16.0f, svY, x + 210.0f, svY + 36.0f, 8.0f, hoveredId_ == "btn_save" ? kGoldBright : kGold);
    canvas_.DrawTextUtf8("💾 Сохранить настройки", x + 16.0f, svY + 9.0f, 194.0f, 18.0f, 12.5f, 0x0b0e14, true, UiCanvas::Align::Center);
    AddHit(x + 16.0f, svY, x + 210.0f, svY + 36.0f, "btn_save", [this]() {
        json patch = {
            {"openai_proxy", Trim(GetEditUtf8(edProxy_))},
            {"hotkey", Trim(GetEditUtf8(edHotkey_)).empty() ? "F8" : Trim(GetEditUtf8(edHotkey_))},
        };
        std::string k = Trim(GetEditUtf8(edApiKey_));
        if (!k.empty()) patch["openai_api_key"] = k;
        core_.UpdateSettings(patch);
        SetEditUtf8(edApiKey_, "");
        RegisterGlobalHotkey();
        ShowToast("✅ Настройки сохранены");
    });

    // Database stats footer
    if (core_.IsDbReady()) {
        auto c = core_.Db().Meta().value("counts", json::object());
        std::string dbTxt = "База: " + std::to_string(c.value("heroes", 29)) + " героев · " +
                            std::to_string(c.value("antiques", 22)) + " реликвий · " +
                            std::to_string(c.value("souvenirs", 178)) + " сувениров · " +
                            std::to_string(c.value("blessings", 64)) + " шестерёнок";
        canvas_.DrawTextUtf8(dbTxt, x + 228.0f, svY + 10.0f, w - 246.0f, 18.0f, 11.5f, kMuted, false, UiCanvas::Align::Right);
    }

    contentHeight_[TAB_UPDATES] = (y + aiH) - startY + 24.0f;
}

// --- Win32 Message Loop ---

int DesktopAppWindow::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}

LRESULT CALLBACK DesktopAppWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DesktopAppWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = (CREATESTRUCTW*)lp;
        self = (DesktopAppWindow*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        self->hwnd_ = hwnd;
    } else {
        self = (DesktopAppWindow*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    try {
        return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
    } catch (const std::exception& e) {
        LogError(std::string("WndProc exception: ") + e.what());
        return DefWindowProcW(hwnd, msg, wp, lp);
    } catch (...) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

LRESULT DesktopAppWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_GETMINMAXINFO: {
            auto* mmi = (MINMAXINFO*)lp;
            UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : GetDpiForSystem();
            mmi->ptMinTrackSize.x = MulDiv(780, (int)dpi, 96);
            mmi->ptMinTrackSize.y = MulDiv(560, (int)dpi, 96);
            return 0;
        }

        case WM_SIZE: {
            int nw = LOWORD(lp), nh = HIWORD(lp);
            if (nw > 0 && nh > 0) {
                float sc = (float)GetDpiForWindow(hwnd_) / 96.0f;
                canvas_.Resize(nw, nh, sc);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_DPICHANGED: {
            auto* rc = (RECT*)lp;
            SetWindowPos(hwnd_, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
            RECT cr{};
            GetClientRect(hwnd_, &cr);
            canvas_.Resize(cr.right, cr.bottom, (float)HIWORD(wp) / 96.0f);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd_, &ps);
            Paint();
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            canvas_.Present(dc, rc.right, rc.bottom);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            float mx = (float)(short)LOWORD(lp) / canvas_.Scale();
            float my = (float)(short)HIWORD(lp) / canvas_.Scale();
            std::string foundId, foundTip;
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                if (mx >= it->l && mx <= it->r && my >= it->t && my <= it->b) {
                    foundId = it->id;
                    foundTip = it->tooltip;
                    break;
                }
            }
            SetCursor(LoadCursorW(nullptr, foundId.empty() ? IDC_ARROW : IDC_HAND));
            if (foundId != hoveredId_ || foundTip != hoveredTooltip_) {
                hoveredId_ = foundId;
                hoveredTooltip_ = foundTip;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            float mx = (float)(short)LOWORD(lp) / canvas_.Scale();
            float my = (float)(short)HIWORD(lp) / canvas_.Scale();
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                if (mx >= it->l && mx <= it->r && my >= it->t && my <= it->b) {
                    auto fn = it->onClick;
                    if (fn) fn();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                }
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            scrollY_[activeTab_] = std::max(0.0f, scrollY_[activeTab_] - (delta / 120.0f) * 48.0f);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(0xe8, 0xee, 0xf8));
            SetBkColor(hdc, RGB(0x0b, 0x0e, 0x14));
            return (LRESULT)edBgBrush_;
        }

        case WM_TIMER:
            if (wp == kTelemetryTimerId && IsWindowVisible(hwnd_)) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_HOTKEY:
            if (wp == kHotkeyId) core_.TriggerHotkeyScan();
            return 0;

        case WM_APP_REFRESH:
            lastMetaRefresh_ = 0.0;
            if (IsWindowVisible(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_APP_SHOW:
            ShowAndRaise();
            return 0;

        case WM_APP_QUIT:
            QuitCleanly();
            return 0;

        case WM_APP_TRAY:
            if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) ShowAndRaise();
            else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) ShowTrayMenu();
            return 0;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wp) QuitCleanly();
            return 0;

        case WM_CLOSE:
            if (!quitting_) {
                ShowWindow(hwnd_, SW_HIDE);  // Minimize cleanly to System Tray!
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd_, kTelemetryTimerId);
            RemoveTray();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace dh
