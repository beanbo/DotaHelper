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
constexpr UINT kCmdClearKey = 2006;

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

bool OpenUrlBrowser(const std::string& url) {
    auto result = ShellExecuteW(nullptr, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

bool OpenShellPath(const std::filesystem::path& path) {
    auto result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

std::string FormatDurationMmSs(double sec) {
    int total = std::max(0, (int)std::floor(sec));
    int h = total / 3600;
    int m = (total % 3600) / 60;
    int s = total % 60;
    char buf[32];
    if (h > 0) snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, s);
    else snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    return buf;
}

std::string FormatBytesHuman(uint64_t bytes, Lang lang) {
    char buf[48];
    const double gb = (double)bytes / (1024.0 * 1024.0 * 1024.0);
    const double mb = (double)bytes / (1024.0 * 1024.0);
    if (gb >= 1.0) {
        snprintf(buf, sizeof(buf), "%.2f %s", gb, Tr(lang, "ГБ", "GB", "GB", "GB"));
    } else {
        snprintf(buf, sizeof(buf), "%.1f %s", mb, Tr(lang, "МБ", "MB", "MB", "MB"));
    }
    return buf;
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
        if (line[0] == '#' &&
            (line.find("Обновление") != std::string::npos || line.find("Установка") != std::string::npos ||
             line.find("Update") != std::string::npos || line.find("Install") != std::string::npos ||
             line.find("更新") != std::string::npos || line.find("安装") != std::string::npos ||
             line.find("安裝") != std::string::npos))
            break;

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
    box_overlay_.Destroy();
    FinishWorkers();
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

    Lang initLang = core_.GetLang();
    std::wstring title = Utf8ToWide(std::string(ModeTitleUtf8(initLang)) + " v" + kAppVersion);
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
    canvas_.SetLang(initLang);
    lastAppliedLang_ = initLang;
    langInitialized_ = true;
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
    RunWorker([this]() {
        RgbaImage ic;
        if (DecodeImageFile(AssetsDir() / "dota_helper.png", ic, true) ||
            DecodeImageFile(WebDir() / "icon-192.png", ic, true)) {
            QueueUi([this, image = ResizeBgra(ic, 64, 64)]() mutable { brandIcon_ = std::move(image); });
        }
    });

    SetupTray();
    CreateSettingsEdits();
    RegisterGlobalHotkey();
    box_overlay_.Init(hInst_);
    SetTimer(hwnd_, kTelemetryTimerId, 2000, nullptr);
    return true;
}

void DesktopAppWindow::FinishWorkers() {
    for (auto& f : workers_)
        f.wait();
    workers_.clear();
}
void DesktopAppWindow::RunWorker(std::function<void()> job) {
    std::erase_if(workers_, [](auto& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    workers_.push_back(std::async(std::launch::async, [this, job = std::move(job)] {
        try {
            job();
        } catch (const std::exception& e) {
            QueueUi([this, error = std::string(e.what())] { portBusy_=updateBusy_=false; ShowToast(error); });
        }
    }));
}
void DesktopAppWindow::QueueUi(std::function<void()> action) {
    {
        std::lock_guard lock(actionsMu_);
        actions_.push_back(std::move(action));
    }
    PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0);
}
void DesktopAppWindow::DrainUi() {
    std::vector<std::function<void()>> work;
    {
        std::lock_guard lock(actionsMu_);
        work.swap(actions_);
    }
    for (const auto& action : work)
        action();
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
    box_overlay_.Destroy();
    FinishWorkers();
    core_.Stop();
    if (hwnd_) DestroyWindow(hwnd_);
}

void DesktopAppWindow::RegisterGlobalHotkey() {
    if (!hwnd_) return;
    auto spec = core_.GetSettings().hotkey;
    if (registeredHotkey_ == spec) return;
    UnregisterHotKey(hwnd_, kHotkeyId);
    registeredHotkey_ = spec;
    UINT mods = 0, vk = 0;
    bool ok = ParseHotkey(spec, mods, vk) && RegisterHotKey(hwnd_, kHotkeyId, mods | MOD_NOREPEAT, vk);
    core_.SetHotkeyStatus(spec, ok);
}

void DesktopAppWindow::ShowToast(const std::string& msg, double durSec) {
    toastMsg_ = msg;
    toastUntilSec_ = MonotonicSec() + durSec;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void DesktopAppWindow::SyncLanguageUi() {
    Lang lang = core_.GetLang();
    if (langInitialized_ && lang == lastAppliedLang_) return;
    lastAppliedLang_ = lang;
    langInitialized_ = true;
    canvas_.SetLang(lang);
    if (hwnd_) {
        std::wstring title = Utf8ToWide(std::string(ModeTitleUtf8(lang)) + " v" + kAppVersion);
        SetWindowTextW(hwnd_, title.c_str());
    }
    UpdateTrayTip();
    lastMetaRefresh_ = -10.0;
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
    std::wstring tip = Utf8ToWide(std::string(ModeTitleUtf8(core_.GetLang())) + " v" + kAppVersion);
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void DesktopAppWindow::UpdateTrayTip() {
    if (!trayAdded_ || !hwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_TIP;
    std::wstring tip = Utf8ToWide(std::string(ModeTitleUtf8(core_.GetLang())) + " v" + kAppVersion);
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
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
    Lang lang = core_.GetLang();
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kCmdShow, Utf8ToWide(Tr(lang, "Открыть DotaHelper", "Open DotaHelper", "打开 DotaHelper", "開啟 DotaHelper")).c_str());
    AppendMenuW(m, MF_STRING, kCmdOpenHud, Utf8ToWide(Tr(lang, "Открыть Live HUD в браузере", "Open Live HUD in Browser", "在浏览器中打开 Live HUD", "在瀏覽器中開啟 Live HUD")).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdPause,
                Utf8ToWide(core_.IsLivePaused()
                               ? Tr(lang, "Возобновить автоскан", "Resume Auto-Scan", "恢复实时扫描", "恢復即時掃描")
                               : Tr(lang, "Пауза автоскана", "Pause Auto-Scan", "暂停实时扫描", "暫停即時掃描"))
                    .c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdClearKey, Utf8ToWide(Tr(lang, "Удалить ключ OpenAI", "Remove OpenAI key", "删除 OpenAI 密钥", "刪除 OpenAI 金鑰")).c_str());
    AppendMenuW(m, MF_STRING, kCmdQuit, Utf8ToWide(Tr(lang, "Выход", "Exit", "退出", "結束")).c_str());
    SetMenuDefaultItem(m, kCmdShow, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(m);

    if (cmd == kCmdShow) ShowAndRaise();
    else if (cmd == kCmdOpenHud) OpenUrlBrowser("http://127.0.0.1:" + std::to_string(core_.GetSettings().port) + "/");
    else if (cmd == kCmdPause) core_.ToggleLivePause();
    else if (cmd == kCmdClearKey)
        core_.UpdateSettings({{"openai_api_key", "__CLEAR__"}});
    else if (cmd == kCmdQuit) QuitCleanly();
}

void DesktopAppWindow::RebuildEditFont() {
    float sc = canvas_.Scale();
    HFONT nextFont = CreateFontW(-(int)std::lround(13.5f * sc), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    if (!nextFont) return;
    HFONT oldFont = edFont_;
    edFont_ = nextFont;
    if (edApiKey_) SendMessageW(edApiKey_, WM_SETFONT, (WPARAM)edFont_, TRUE);
    if (edProxy_) SendMessageW(edProxy_, WM_SETFONT, (WPARAM)edFont_, TRUE);
    if (edHotkey_) SendMessageW(edHotkey_, WM_SETFONT, (WPARAM)edFont_, TRUE);
    if (oldFont) DeleteObject(oldFont);
}

void DesktopAppWindow::CreateSettingsEdits() {
    edBgBrush_ = CreateSolidBrush(RGB(0x0b, 0x0e, 0x14));

    auto mk = [&](DWORD extraStyle) -> HWND {
        HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | ES_AUTOHSCROLL | extraStyle,
                                 0, 0, 100, 26, hwnd_, nullptr, hInst_, nullptr);
        SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
        return h;
    };
    edApiKey_ = mk(ES_PASSWORD);
    edProxy_ = mk(0);
    edHotkey_ = mk(0);
    RebuildEditFont();
    SyncEditsFromSettings();
}

void DesktopAppWindow::SyncEditsFromSettings() {
    auto s = core_.GetSettings();
    SetEditUtf8(edApiKey_, "");
    SetEditUtf8(edProxy_, s.openai_proxy);
    SetEditUtf8(edHotkey_, s.hotkey);
    syncedHotkey_ = s.hotkey;
}

void DesktopAppWindow::HideSettingsEdits() {
    HWND eds[3] = {edApiKey_, edProxy_, edHotkey_};
    for (int i = 0; i < 3; ++i) {
        if (eds[i] && edVis_[i]) {
            ShowWindow(eds[i], SW_HIDE);
            edVis_[i] = false;
        }
    }
}

void DesktopAppWindow::PositionSettingsEdits(float mainL, float mainW, float yBase) {
    float sc = canvas_.Scale();
    auto place = [&](int idx, HWND h, float x, float y, float w, float ht) {
        if (!h) return;
        bool vis = (y >= kHeaderH + 4.0f && y + ht <= canvas_.HeightDip() - 4.0f);
        if (!vis) {
            if (edVis_[idx]) {
                ShowWindow(h, SW_HIDE);
                edVis_[idx] = false;
            }
            return;
        }
        RECT nr{(LONG)(x * sc), (LONG)(y * sc), (LONG)(x * sc) + (LONG)(w * sc), (LONG)(y * sc) + (LONG)(ht * sc)};
        if (!EqualRect(&nr, &edRects_[idx])) {
            MoveWindow(h, nr.left, nr.top, nr.right - nr.left, nr.bottom - nr.top, TRUE);
            edRects_[idx] = nr;
        }
        if (!edVis_[idx]) {
            ShowWindow(h, SW_SHOW);
            edVis_[idx] = true;
        }
    };
    float innerW = mainW - 32.0f;
    float halfW = (innerW - 14.0f) * 0.5f;
    place(0, edApiKey_, mainL + 16.0f, yBase + 66.0f, innerW, 30.0f);
    place(1, edProxy_,  mainL + 16.0f, yBase + 126.0f, halfW, 30.0f);
    place(2, edHotkey_, mainL + 16.0f + halfW + 14.0f, yBase + 126.0f, halfW, 30.0f);
}

void DesktopAppWindow::AddHit(float l, float t, float r, float b, const std::string& id,
                              std::function<void()> fn, const std::string& tip) {
    float cl, ct, cr, cb;
    if (canvas_.CurrentClipDip(cl, ct, cr, cb)) {
        l = std::max(l, cl);
        t = std::max(t, ct);
        r = std::min(r, cr);
        b = std::min(b, cb);
        if (r <= l || b <= t) return;
    }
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

    cachedMetaTree_ = core_.ChangeMetaNode(nodeId, !unl.contains(nodeId));
    lastMetaRefresh_ = MonotonicSec();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// --- Rendering ---

void DesktopAppWindow::Paint() {
    SyncLanguageUi();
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

    // Main content viewport (clipped + scrollable, painted BEFORE fixed Header/Sidebar chrome so chrome always stays on top)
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
    else if (activeTab_ == TAB_UPDATES) PaintTabUpdates(cx, cy, cw);
    else PaintTabDev(cx, cy, cw);

    // Subtle scrollbar computed from the freshly measured contentHeight_ (accurate on frame 1!)
    float maxScroll = std::max(0.0f, pad + contentHeight_[activeTab_] - mainH);
    if (scrollY_[activeTab_] > maxScroll) scrollY_[activeTab_] = maxScroll;
    if (maxScroll > 1.0f) {
        float barH = std::max(32.0f, (mainH / (pad + contentHeight_[activeTab_])) * mainH);
        float barY = mainY + (scrollY_[activeTab_] / maxScroll) * (mainH - barH);
        canvas_.FillRoundRect(W - 7.0f, barY, W - 3.0f, barY + barH, 2.0f, kBorder);
    }
    canvas_.PopClip();

    // Fixed chrome painted last (both visually and in hit-test priority above scrolled content)
    PaintHeader(W);
    PaintSidebar(H);

    // Hover tooltip bar at bottom-right when hovering a Cog node
    if (!hoveredTooltip_.empty()) {
        float tw = std::min(560.0f, W - kSidebarW - 36.0f);
        float measuredH = canvas_.MeasureTextHeightUtf8(hoveredTooltip_, tw - 24.0f, 12.0f);
        float th = measuredH + 20.0f;
        float tx = W - tw - 16.0f, ty = H - th - 14.0f;
        canvas_.FillRoundRect(tx, ty, tx + tw, ty + th, 10.0f, 0x0f1522, 0.96f);
        canvas_.StrokeRoundRect(tx, ty, tx + tw, ty + th, 10.0f, 1.2f, kGold);
        canvas_.DrawTextUtf8(hoveredTooltip_, tx + 12.0f, ty + 9.0f, tw - 24.0f, measuredH + 6.0f, 12.0f, kText, false, UiCanvas::Align::Left, true);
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
    Lang lang = core_.GetLang();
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
    canvas_.DrawTextUtf8(Tr(lang, "Балаган безумия · Нативный C++20", "Midway of Madness · Native C++20", "迷乱奇境 · 原生 C++20", "瘋狂遊樂園 · 原生 C++20"),
                         60.0f, 32.0f, 236.0f, 18.0f, 11.5f, kText2);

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
    if (upd.available && upd.error.empty()) {
        float uw = 104.0f, ux = rx - uw;
        canvas_.FillRoundRect(ux, 13.0f, rx, 43.0f, 8.0f, kGreenDark);
        canvas_.StrokeRoundRect(ux, 13.0f, rx, 43.0f, 8.0f, 1.2f, kGreen);
        canvas_.DrawTextUtf8("⬆ v" + upd.latest_version, ux, 19.5f, uw, 20.0f, 12.0f, kGreen, true, UiCanvas::Align::Center);
        AddHit(ux, 13.0f, rx, 43.0f, "hdr_upd", [this]() { activeTab_ = TAB_UPDATES; InvalidateRect(hwnd_, nullptr, FALSE); });
        rx = ux - 8.0f;
    }

    // 3. Live CPU / RAM pill (hide cleanly only if window is narrow AND update badge is shown)
    float stW = 162.0f;
    float resW = 140.0f;
    if (rx - resW - 8.0f - stW >= 304.0f) {
        auto res = GetResourceStats();
        char resBuf[64];
        snprintf(resBuf, sizeof(resBuf), "CPU %.1f%% · %.0f %s", res.cpu_pct, res.ram_mb, Tr(lang, "МБ", "MB", "MB", "MB"));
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
    std::string stText = Tr(lang, "Ждём Dota 2...", "Waiting for Dota 2...", "等待 Dota 2...", "等待 Dota 2...");
    if (core_.IsLivePaused() || !set.live_watch) {
        dotCol = kGold;
        stText = Tr(lang, "Пауза скана", "Scan Paused", "已暂停扫描", "已暫停掃描");
    } else if (st == "in_dota5v5") {
        auto nw = core_.GetDota5v5State();
        dotCol = kGreen;
        stText = (nw.active && nw.gold >= 0)
                     ? (std::string(Tr(lang, "Dota 2 · ЦЕН ", "Dota 2 · NW ", "Dota 2 · 财产 ", "Dota 2 · 財產 ")) +
                        std::to_string(nw.net_worth))
                     : std::string("Dota 2 · 5v5");
    } else if (st == "in_game") {
        dotCol = kGreen;
        stText = heroNm.empty()
                     ? std::string(Tr(lang, "В игре · Dota 2", "In Game · Dota 2", "游戏中 · Dota 2", "遊戲中 · Dota 2"))
                     : (std::string(Tr(lang, "В игре · ", "In Game · ", "游戏中 · ", "遊戲中 · ")) + heroNm);
    } else if (st == "in_exchange") {
        dotCol = kPurple;
        stText = std::string(Tr(lang, "Обмен · ", "Exchange · ", "交换 · ", "交換 · ")) + std::to_string(unlHdr) + "/64";
    } else if (st == "in_menu") {
        dotCol = kSky;
        stText = Tr(lang, "Dota 2 · В меню", "Dota 2 · Menu", "Dota 2 · 菜单", "Dota 2 · 選單");
    }

    float stX = std::max(304.0f, rx - stW);
    stW = rx - stX;
    bool stHov = (hoveredId_ == "hdr_status");
    canvas_.FillRoundRect(stX, 13.0f, rx, 43.0f, 15.0f, stHov ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(stX, 13.0f, rx, 43.0f, 15.0f, 1.0f, kBorder);
    canvas_.FillCircle(stX + 15.0f, 28.0f, 4.5f, dotCol);
    canvas_.DrawTextUtf8(stText, stX + 26.0f, 20.0f, stW - 34.0f, 18.0f, 12.0f, kText, true);
    AddHit(stX, 13.0f, rx, 43.0f, "hdr_status", [this]() {
        core_.ToggleLivePause();
        Lang l = core_.GetLang();
        ShowToast(core_.IsLivePaused()
                      ? Tr(l, "Автоскан на паузе", "Auto-scan paused", "实时扫描已暂停", "即時掃描已暫停")
                      : Tr(l, "Автоскан возобновлён", "Auto-scan resumed", "实时扫描已恢复", "即時掃描已恢復"));
    });
}

void DesktopAppWindow::PaintSidebar(float H) {
    Lang lang = core_.GetLang();
    canvas_.FillRect(0, kHeaderH, kSidebarW, H, 0x0e131d);
    canvas_.Line(kSidebarW, kHeaderH, kSidebarW, H, 1.0f, kBorder);

    struct NavItem { TabId id; const char* label; std::string badge; uint32_t badgeBg; uint32_t badgeFg; };
    int unl = cachedMetaTree_.is_object() ? cachedMetaTree_.value("unlocked_count", 0) : 0;
    int tot = cachedMetaTree_.is_object() ? cachedMetaTree_.value("total_nodes", 64) : 64;
    auto rec = core_.GetRecorderStatus();
    std::string devBadge = rec.recording ? "REC" : (rec.enabled ? "ON" : "");
    uint32_t devBadgeBg = rec.recording ? kRedDark : kGreenDark;
    uint32_t devBadgeFg = rec.recording ? kRed : kGreen;
    NavItem items[4] = {
        {TAB_PHONE,   Tr(lang, "📱 Телефон и Сеть", "📱 Phone & Network", "📱 手机与网络", "📱 手機與網路"), "", kSurface2, kGoldBright},
        {TAB_COGS,    Tr(lang, "⚙️ Шестерёнки",     "⚙️ Cogs Tree",       "⚙️ 奇特交换",   "⚙️ 奇異交換"),   std::to_string(unl) + "/" + std::to_string(tot), kSurface2, kGoldBright},
        {TAB_UPDATES, Tr(lang, "🔄 Обновления и ИИ","🔄 Updates & AI",    "🔄 更新与 AI",  "🔄 更新與 AI"),  "", kSurface2, kGoldBright},
        {TAB_DEV,     Tr(lang, "🛠️ Разработчику",   "🛠️ Developer",       "🛠️ 开发者",     "🛠️ 開發者"),     devBadge, devBadgeBg, devBadgeFg},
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
        canvas_.DrawTextUtf8(it.label, 18.0f, y + 10.0f, kSidebarW - (it.badge.empty() ? 32.0f : 72.0f), 20.0f, 12.5f,
                             active ? kGoldBright : kText, active);
        if (!it.badge.empty()) {
            canvas_.FillRoundRect(kSidebarW - 56.0f, y + 9.0f, kSidebarW - 18.0f, y + 29.0f, 8.0f, it.badgeBg);
            canvas_.DrawTextUtf8(it.badge, kSidebarW - 56.0f, y + 11.5f, 38.0f, 16.0f, 10.5f, it.badgeFg, true, UiCanvas::Align::Center);
        }
        TabId tid = it.id;
        AddHit(10.0f, y, kSidebarW - 10.0f, y + 38.0f, hid, [this, tid]() {
            activeTab_ = tid;
            hoveredTooltip_.clear();
            if (tid == TAB_DEV) lastRecordingsRefresh_ = -10.0;
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
        y += 46.0f;
    }

    // Compact 4-language switcher card right above footer
    float langY = H - 156.0f;
    if (langY > y + 8.0f) {
        canvas_.FillRoundRect(12.0f, langY, kSidebarW - 12.0f, langY + 70.0f, 10.0f, kSurface);
        canvas_.StrokeRoundRect(12.0f, langY, kSidebarW - 12.0f, langY + 70.0f, 10.0f, 1.0f, kBorder);
        canvas_.DrawTextUtf8(Tr(lang, "🌐 Язык интерфейса", "🌐 Language", "🌐 界面语言", "🌐 介面語言"),
                             20.0f, langY + 7.0f, kSidebarW - 40.0f, 16.0f, 10.5f, kText2, true);
        struct LangBtn { Lang l; const char* code; const char* label; const char* toast; };
        static const LangBtn kLangs[4] = {
            {Lang::En,   "en",    "EN",  "Language: English"},
            {Lang::Ru,   "ru",    "RU",  "Язык: Русский"},
            {Lang::ZhCn, "zh-CN", "简体", "语言：简体中文"},
            {Lang::ZhTw, "zh-TW", "繁體", "語言：繁體中文"},
        };
        float bgap = 5.0f;
        float bw = (kSidebarW - 40.0f - bgap * 3.0f) / 4.0f;
        float bx = 20.0f;
        float by = langY + 29.0f;
        for (int i = 0; i < 4; i++) {
            bool act = (lang == kLangs[i].l);
            std::string hid = "lang_" + std::to_string(i);
            bool hov = (hoveredId_ == hid);
            canvas_.FillRoundRect(bx, by, bx + bw, by + 30.0f, 6.0f, act ? kGoldDark : (hov ? kSurfaceHov : kSurface2));
            canvas_.StrokeRoundRect(bx, by, bx + bw, by + 30.0f, 6.0f, act ? 1.3f : 1.0f, act ? kGold : kBorder);
            canvas_.DrawTextUtf8(kLangs[i].label, bx, by + 7.5f, bw, 16.0f, 11.0f, act ? kGoldBright : kText, act, UiCanvas::Align::Center);
            const char* code = kLangs[i].code;
            const char* toast = kLangs[i].toast;
            AddHit(bx, by, bx + bw, by + 30.0f, hid, [this, code, toast]() {
                core_.UpdateSettings({{"language", code}});
                SyncLanguageUi();
                cachedMetaTree_ = core_.GetMetaTreeJson();
                lastMetaRefresh_ = MonotonicSec();
                ShowToast(toast);
            });
            bx += bw + bgap;
        }
    }

    // Bottom info card
    float footY = H - 76.0f;
    canvas_.FillRoundRect(12.0f, footY, kSidebarW - 12.0f, H - 14.0f, 10.0f, kSurface);
    canvas_.StrokeRoundRect(12.0f, footY, kSidebarW - 12.0f, H - 14.0f, 10.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(std::string(Tr(lang,
                                        "100% локально · C++20\nVAC-Safe · 0% GPU\nКлиентов HUD: ",
                                        "100% Local · C++20\nVAC-Safe · 0% GPU\nHUD Clients: ",
                                        "100% 本地运行 · C++20\nVAC 安全 · 0% GPU\n已连手机 HUD：",
                                        "100% 本地運行 · C++20\nVAC 安全 · 0% GPU\n已連手機 HUD：")) +
                             std::to_string(core_.WsClientCount()),
                         22.0f, footY + 9.0f, kSidebarW - 44.0f, 48.0f, 11.0f, kText2, false, UiCanvas::Align::Left, true);
}

void DesktopAppWindow::PaintTabPhone(float x, float y, float w) {
    Lang lang = core_.GetLang();
    float startY = y;
    auto set = core_.GetSettings();
    auto addrs = core_.PeekLanAddressesCached();
    auto ps = core_.PeekPortStatusCached();

    std::string lanUrl = "http://127.0.0.1:" + std::to_string(set.port);
    std::string lanHint = Tr(lang,
                             "Проверь подключение ПК к Wi-Fi / роутеру",
                             "Check your PC's Wi-Fi / router connection",
                             "请检查电脑的 Wi-Fi / 路由器连接",
                             "請檢查電腦的 Wi-Fi / 路由器連線");
    for (const auto& a : addrs) {
        if (a.kind == "lan") {
            lanUrl = a.url;
            lanHint = a.label + Tr(lang,
                                   " · Телефон и ПК должны быть в одном Wi-Fi",
                                   " · Keep phone & PC on the same Wi-Fi",
                                   " · 手机和电脑需在同一 Wi-Fi 下",
                                   " · 手機與電腦須在同一 Wi-Fi 下");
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
    canvas_.DrawTextUtf8(Tr(lang, "📱 Подключение телефона (Wi-Fi)", "📱 Phone Connection (Wi-Fi)", "📱 连接手机 (Wi-Fi)", "📱 連接手機 (Wi-Fi)"),
                         x + 16.0f, y + 14.0f, colW - 32.0f, 22.0f, 14.5f, kText, true);

    float qrSz = 142.0f;
    float qrX = x + (colW - qrSz) * 0.5f;
    canvas_.DrawQr(cachedQr_, qrX, y + 42.0f, qrSz);
    canvas_.DrawTextUtf8(lanUrl, x + 12.0f, y + 190.0f, colW - 24.0f, 18.0f, 12.5f, kGoldBright, true, UiCanvas::Align::Center, false, true);
    canvas_.DrawTextUtf8(lanHint, x + 12.0f, y + 209.0f, colW - 24.0f, 16.0f, 11.0f, kText2, false, UiCanvas::Align::Center);

    float bW = (colW - 40.0f) * 0.5f;
    float bY = y + 228.0f;
    canvas_.FillRoundRect(x + 14.0f, bY, x + 14.0f + bW, bY + 26.0f, 7.0f, hoveredId_ == "btn_copy" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(x + 14.0f, bY, x + 14.0f + bW, bY + 26.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "📋 Копировать", "📋 Copy URL", "📋 复制链接", "📋 複製連結"),
                         x + 14.0f, bY + 5.0f, bW, 18.0f, 11.5f, kText, true, UiCanvas::Align::Center);
    AddHit(x + 14.0f, bY, x + 14.0f + bW, bY + 26.0f, "btn_copy", [this, lanUrl]() {
        CopyUtf8ToClipboard(hwnd_, lanUrl);
        Lang l = core_.GetLang();
        ShowToast(std::string(Tr(l, "Ссылка скопирована: ", "Copied URL: ", "已复制链接：", "已複製連結：")) + lanUrl);
    });

    float b2X = x + 26.0f + bW;
    canvas_.FillRoundRect(b2X, bY, b2X + bW, bY + 26.0f, 7.0f, hoveredId_ == "btn_net" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(b2X, bY, b2X + bW, bY + 26.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🔄 Обновить сеть", "🔄 Refresh LAN", "🔄 刷新网络", "🔄 重新整理網路"),
                         b2X, bY + 5.0f, bW, 18.0f, 11.5f, kText, true, UiCanvas::Align::Center);
    AddHit(b2X, bY, b2X + bW, bY + 26.0f, "btn_net", [this]() {
        RunWorker([this]() {
            core_.GetLanAddressesCached(true);
            core_.GetPortStatusCached(true);
            core_.NotifyUi();
        });
        cachedQrUrl_.clear();
        Lang l = core_.GetLang();
        ShowToast(Tr(l, "Обновляем сеть и QR...", "Refreshing network & QR...", "正在刷新网络与二维码...", "正在重新整理網路與 QR Code..."));
    });

    // --- Right Card: Firewall Port Status + 1-Click Open ---
    float rx = x + colW + gap;
    canvas_.FillRoundRect(rx, y, rx + colW, y + row1H, 12.0f, kSurface);
    canvas_.StrokeRoundRect(rx, y, rx + colW, y + row1H, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(std::string(Tr(lang, "🛡️ Доступ с телефона (Порт ", "🛡️ Phone Access (Port ", "🛡️ 手机访问权限（端口 ", "🛡️ 手機存取權限（連接埠 ")) +
                             std::to_string(set.port) + Tr(lang, ")", ")", "）", "）"),
                         rx + 16.0f, y + 14.0f, colW - 32.0f, 22.0f, 14.5f, kText, true);

    uint32_t pBg = ps.open ? kGreenDark : (ps.needs_check ? kGoldDark : kRedDark);
    uint32_t pCol = ps.open ? kGreen : (ps.needs_check ? kGold : kRed);
    canvas_.FillRoundRect(rx + 16.0f, y + 46.0f, rx + colW - 16.0f, y + 132.0f, 10.0f, pBg);
    canvas_.StrokeRoundRect(rx + 16.0f, y + 46.0f, rx + colW - 16.0f, y + 132.0f, 10.0f, 1.2f, pCol);
    canvas_.FillCircle(rx + 32.0f, y + 66.0f, 5.0f, pCol);
    canvas_.DrawTextUtf8(ps.status_text.empty() ? Tr(lang, "Проверка порта...", "Checking port...", "正在检测端口...", "正在偵測連接埠...") : ps.status_text,
                         rx + 44.0f, y + 57.0f, colW - 68.0f, 22.0f, 13.5f, kText, true);
    canvas_.DrawTextUtf8(ps.detail_text, rx + 28.0f, y + 83.0f, colW - 56.0f, 44.0f, 11.5f, kText2, false, UiCanvas::Align::Left, true);

    // 1-Click Open Port Button
    float opY = y + 146.0f;
    bool opHov = (hoveredId_ == "btn_port");
    uint32_t opBg = portBusy_ ? kSurface2 : (ps.open ? (opHov ? kSurfaceHov : kSurface2) : (opHov ? kGoldBright : kGold));
    uint32_t opTxt = (!portBusy_ && !ps.open) ? 0x0b0e14 : kText;
    canvas_.FillRoundRect(rx + 16.0f, opY, rx + colW - 16.0f, opY + 38.0f, 9.0f, opBg);
    if (ps.open || portBusy_) canvas_.StrokeRoundRect(rx + 16.0f, opY, rx + colW - 16.0f, opY + 38.0f, 9.0f, 1.0f, kBorder);
    std::string pStr = std::to_string(set.port);
    std::string opLbl;
    if (portBusy_)
        opLbl = Tr(lang, "⏳ Подтверди окно Windows (UAC)...", "⏳ Confirm Windows prompt (UAC)...", "⏳ 请确认 Windows 权限弹窗 (UAC)...", "⏳ 請確認 Windows 權限視窗 (UAC)...");
    else if (ps.open && ps.rule_match == PhoneRuleMatch::Legacy)
        opLbl = Tr(lang, "Настроить правило для DotaHelper", "Configure DotaHelper rule", "配置 DotaHelper 规则", "設定 DotaHelper 規則");
    else if (ps.open)
        opLbl = std::string(Tr(lang, "✅ Порт ", "✅ Port ", "✅ 端口 ", "✅ 連接埠 ")) + pStr +
                Tr(lang, " открыт (пересоздать)", " open (recreate rule)", " 已开放（重新创建）", " 已開放（重新建立）");
    else
        opLbl = std::string(Tr(lang, "🛡️ Открыть порт ", "🛡️ Open Port ", "🛡️ 为手机开放端口 ", "🛡️ 為手機開放連接埠 ")) + pStr +
                Tr(lang, " для телефона", " for Phone", "", "");
    canvas_.DrawTextUtf8(opLbl, rx + 16.0f, opY + 10.0f, colW - 32.0f, 20.0f, 12.5f, opTxt, true, UiCanvas::Align::Center);
    if (!portBusy_) {
        AddHit(rx + 16.0f, opY, rx + colW - 16.0f, opY + 38.0f, "btn_port", [this]() {
            portBusy_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            RunWorker([this]() {
                auto res = core_.OpenPortUac();
                QueueUi([this, res = std::move(res)] {
                    portBusy_ = false;
                    Lang l = core_.GetLang();
                    toastMsg_ = !res.error.empty() ? res.error : res.open
                                    ? Tr(l, "✅ Порт открыт! Можно сканировать QR.", "✅ Port opened! Scan the QR code now.", "✅ 端口已开放！现在可以扫码连接。", "✅ 連接埠已開放！現在可掃描 QR Code。")
                                    : Tr(l, "Проверь доступ с телефона.", "Check access from your phone.", "请从手机测试连接。", "請從手機測試連線。");
                    toastUntilSec_ = MonotonicSec() + 3.2;
                });
            });
        });
    }

    float chkY = y + 194.0f;
    canvas_.FillRoundRect(rx + 16.0f, chkY, rx + colW - 16.0f, chkY + 30.0f, 8.0f, hoveredId_ == "btn_chkport" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(rx + 16.0f, chkY, rx + colW - 16.0f, chkY + 30.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🔍 Проверить состояние порта", "🔍 Check Port Status", "🔍 检测端口状态", "🔍 檢查連接埠狀態"),
                         rx + 16.0f, chkY + 7.0f, colW - 32.0f, 18.0f, 12.0f, kText2, true, UiCanvas::Align::Center);
    AddHit(rx + 16.0f, chkY, rx + colW - 16.0f, chkY + 30.0f, "btn_chkport", [this]() {
        RunWorker([this]() {
            core_.GetPortStatusCached(true);
            core_.NotifyUi();
        });
        Lang l = core_.GetLang();
        ShowToast(Tr(l, "Состояние порта проверено", "Port status checked", "端口状态已刷新", "連接埠狀態已重新整理"));
    });

    canvas_.DrawTextUtf8(Tr(lang,
                            "Только домашняя сеть (Private) · Никаких VPN/Tailscale",
                            "Home network only (Private) · No VPN / Tailscale",
                            "仅限家庭局域网 (Private) · 无需 VPN / Tailscale",
                            "僅限家用區域網路 (Private) · 無需 VPN / Tailscale"),
                         rx + 16.0f, y + 234.0f, colW - 32.0f, 18.0f, 10.5f, kMuted, false, UiCanvas::Align::Center);

    y += row1H + 14.0f;

    // Row 2: Scan Frequency Selector Card
    float freqH = 114.0f;
    canvas_.FillRoundRect(x, y, x + w, y + freqH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + freqH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "⚡ Частота скана экрана Dota 2", "⚡ Dota 2 Screen Scan Interval", "⚡ Dota 2 画面扫描频率", "⚡ Dota 2 畫面掃描頻率"),
                         x + 16.0f, y + 13.0f, w - 32.0f, 20.0f, 14.0f, kText, true);

    static const double kFreqs[5] = {0.5, 1.0, 1.5, 2.0, 3.0};
    const char* unit = Tr(lang, " сек", "s", " 秒", " 秒");
    float fg = 8.0f;
    float fw = (w - 32.0f - fg * 4.0f) / 5.0f;
    float fy = y + 42.0f;
    for (int i = 0; i < 5; i++) {
        float fx = x + 16.0f + i * (fw + fg);
        bool act = std::fabs(set.live_interval_sec - kFreqs[i]) < 0.05;
        std::string hid = "freq_" + std::to_string(i);
        bool hov = (hoveredId_ == hid);
        char lbl[32];
        snprintf(lbl, sizeof(lbl), "%.1f%s%s", kFreqs[i], unit, i == 1 ? " ★" : "");
        canvas_.FillRoundRect(fx, fy, fx + fw, fy + 34.0f, 8.0f, act ? kGoldDark : (hov ? kSurfaceHov : kSurface2));
        canvas_.StrokeRoundRect(fx, fy, fx + fw, fy + 34.0f, 8.0f, act ? 1.5f : 1.0f, act ? kGold : kBorder);
        canvas_.DrawTextUtf8(lbl, fx, fy + 8.5f, fw, 18.0f, 12.5f, act ? kGoldBright : kText, act, UiCanvas::Align::Center);
        double sec = kFreqs[i];
        AddHit(fx, fy, fx + fw, fy + 34.0f, hid, [this, sec]() {
            core_.UpdateSettings({{"live_interval_sec", sec}});
            Lang l = core_.GetLang();
            char msg[96];
            snprintf(msg, sizeof(msg), Tr(l, "Частота скана: каждые %.1f сек", "Scan interval: every %.1fs", "扫描间隔：每 %.1f 秒", "掃描間隔：每 %.1f 秒"), sec);
            ShowToast(msg);
        });
    }

    std::string note = Tr(lang,
                          "Нативный C++ SIMD + пропуск статичных кадров: ~0.1–0.4% CPU, 0% GPU, 0 потерь FPS.",
                          "Native C++ SIMD + static frame-skip: ~0.1–0.4% CPU, 0% GPU, 0 FPS impact.",
                          "原生 C++ SIMD + 静止帧跳过：约 0.1–0.4% CPU、0% GPU、零帧率损耗。",
                          "原生 C++ SIMD + 靜止幀跳過：約 0.1–0.4% CPU、0% GPU、零幀率損耗。");
    if (set.live_interval_sec <= 0.6)
        note = Tr(lang,
                  "Максимальная отзывчивость (2 кадра/сек): мгновенная реакция на лавку (<0.6% CPU, 0% GPU).",
                  "Maximum responsiveness (2 FPS): instant reaction to shop changes (<0.6% CPU, 0% GPU).",
                  "最高响应速度（2 帧/秒）：商店刷新瞬间响应（<0.6% CPU，0% GPU）。",
                  "最高回應速度（2 幀/秒）：商店重骰瞬間回應（<0.6% CPU，0% GPU）。");
    else if (set.live_interval_sec >= 2.0)
        note = Tr(lang,
                  "Ультра-экономный режим (<0.15% CPU, ~48 МБ RAM): идеально для ноутбуков и слабых ПК.",
                  "Ultra-light mode (<0.15% CPU, ~48 MB RAM): ideal for laptops and low-power PCs.",
                  "超省电模式（<0.15% CPU，约 48 MB 内存）：非常适合笔记本与低配电脑。",
                  "超省電模式（<0.15% CPU，約 48 MB 記憶體）：非常適合筆電與低配電腦。");
    canvas_.DrawTextUtf8(note, x + 16.0f, y + 84.0f, w - 32.0f, 20.0f, 11.5f, kText2);

    y += freqH + 14.0f;

    // Row 3: System Toggles
    double nowDisp = MonotonicSec();
    if (nowDisp - lastDisplayModeCheck_ > 5.0) {
        cachedDotaDisplayMode_ = DetectDotaDisplayMode(set.dota_path);
        lastDisplayModeCheck_ = nowDisp;
    }
    const bool showExclusiveFsWarn = (set.advisor_overlay || set.mystery_box_overlay) &&
                                     cachedDotaDisplayMode_ == DotaDisplayMode::ExclusiveFullscreen;
    std::string fsWarnTxt = Tr(lang,
                               "⚠️ В Dota 2 включён «На весь экран» (Exclusive Fullscreen) — Windows скрывает внешний оверлей под игрой. Переключи в Dota 2: Настройки → Видео → «На весь экран в окне без рамки».",
                               "⚠️ Dota 2 is set to Exclusive Fullscreen — Windows hides external overlays behind it. Switch in Dota 2: Settings → Video → Borderless Window.",
                               "⚠️ Dota 2 当前为独占全屏，Windows 会将外部悬浮层隐藏在游戏下方。请在 Dota 2 设置 → 视频中切换为「无边框窗口」。",
                               "⚠️ Dota 2 目前為獨占全螢幕，Windows 會將外部懸浮層隱藏在遊戲下方。請在 Dota 2 設定 → 視訊中切換為「無邊框視窗」。");
    float fsWarnBoxH = 0.0f;
    float fsWarnTextH = 0.0f;
    if (showExclusiveFsWarn) {
        fsWarnTextH = canvas_.MeasureTextHeightUtf8(fsWarnTxt, w - 56.0f, 11.5f);
        fsWarnBoxH = fsWarnTextH + 18.0f;
    }

    float togH = 282.0f + (showExclusiveFsWarn ? (fsWarnBoxH + 12.0f) : 0.0f);
    canvas_.FillRoundRect(x, y, x + w, y + togH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + togH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "⚙️ Поведение приложения", "⚙️ App Behavior", "⚙️ 应用行为设置", "⚙️ 應用程式行為設定"),
                         x + 16.0f, y + 13.0f, w - 180.0f, 20.0f, 14.0f, kText, true);

    float testBtnW = 142.0f;
    float testBtnX = x + w - 16.0f - testBtnW;
    bool testHov = (hoveredId_ == "btn_test_ovl");
    canvas_.FillRoundRect(testBtnX, y + 10.0f, testBtnX + testBtnW, y + 34.0f, 7.0f, testHov ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(testBtnX, y + 10.0f, testBtnX + testBtnW, y + 34.0f, 7.0f, 1.0f, kGold, 0.75f);
    canvas_.DrawTextUtf8(Tr(lang, "🧪 Тест оверлея", "🧪 Test Overlay", "🧪 测试悬浮层", "🧪 測試懸浮層"),
                         testBtnX, y + 14.5f, testBtnW, 16.0f, 11.5f, kGoldBright, true, UiCanvas::Align::Center);
    AddHit(testBtnX, y + 10.0f, testBtnX + testBtnW, y + 34.0f, "btn_test_ovl", [this]() {
        Lang l = core_.GetLang();
        lastDisplayModeCheck_ = -10.0;
        box_overlay_.TriggerTestOverlay(l, 3.5);
        ShowToast(Tr(l,
                     "🧪 Показан тест оверлея на 3.5 сек (клик-сквозь)",
                     "🧪 Showing 3.5s click-through overlay test",
                     "🧪 已显示 3.5 秒悬浮层测试（鼠标穿透）",
                     "🧪 已顯示 3.5 秒懸浮層測試（滑鼠穿透）"),
                  3.5);
    });

    bool autoStart = GetAutostart();
    bool huntMode = core_.GetHuntMode();
    struct TogRow { const char* id; const char* title; bool val; std::function<void()> click; };
    TogRow rows[8] = {
        {"tog_live", Tr(lang, "Автоскан Dota 2 в реальном времени (ждёт запуска игры в фоне)", "Real-time Dota 2 auto-scan (waits for game in background)", "实时自动扫描 Dota 2（后台等待游戏启动）", "即時自動掃描 Dota 2（背景等待遊戲啟動）"), set.live_watch, [this]() {
            bool next = !core_.GetSettings().live_watch;
            core_.UpdateSettings({{"live_watch", next}});
            Lang l = core_.GetLang();
            ShowToast(next
                          ? Tr(l, "Автоскан включён", "Auto-scan enabled", "已开启自动扫描", "已開啟自動掃描")
                          : Tr(l, "Автоскан выключен", "Auto-scan disabled", "已关闭自动扫描", "已關閉自動掃描"));
        }},
        {"tog_adv_ovl", Tr(lang, "✨ Оверлей советника поверх Dota 2 (Лавка · Сувениры · NPC · Скиллы)", "✨ Advisor overlay over Dota 2 (Shop · Souvenirs · NPC · Skill-up)", "✨ Dota 2 画面悬浮建议（商店 · 纪念品 · NPC · 加点）", "✨ Dota 2 畫面懸浮建議（商店 · 紀念品 · NPC · 加點）"), set.advisor_overlay, [this]() {
            bool next = !core_.GetSettings().advisor_overlay;
            core_.UpdateSettings({{"advisor_overlay", next}});
            Lang l = core_.GetLang();
            ShowToast(next
                          ? Tr(l, "✨ Оверлей советника поверх Dota 2 включён", "✨ Advisor overlay enabled", "✨ 已开启悬浮建议", "✨ 已開啟懸浮建議")
                          : Tr(l, "Оверлей советника выключен", "Advisor overlay disabled", "已关闭悬浮建议", "已關閉懸浮建議"));
        }},
        {"tog_hunt", Tr(lang, "🏆 Охота за коллекцией (непройденные герои, новые сувениры и реликвии)", "🏆 Collection Hunter mode (unwon heroes, uncollected souvenirs & Antiques)", "🏆 收藏猎手模式（未通关英雄、未收集纪念品与古物）", "🏆 收藏獵手模式（未通關英雄、未收集紀念品與古物）"), huntMode, [this]() {
            bool next = !core_.GetHuntMode();
            core_.SetHuntMode(next);
            Lang l = core_.GetLang();
            ShowToast(next
                          ? Tr(l, "🏆 Охота за коллекцией включена!", "🏆 Collection Hunt enabled!", "🏆 已开启收藏猎手！", "🏆 已開啟收藏獵手！")
                          : Tr(l, "Охота за коллекцией выключена", "Collection Hunt disabled", "已关闭收藏猎手", "已關閉收藏獵手"));
        }},
        {"tog_mb", Tr(lang, "🎪 60 FPS ассистент сайдшоу (все 6 мини-игр Балагана)", "🎪 60 FPS Sideshow Assistant (all 6 Dark Carnival minigames)", "🎪 60 FPS 小游戏助手（全部 6 个马戏团小游戏）", "🎪 60 FPS 小遊戲助手（全部 6 個馬戲團小遊戲）"), set.mystery_box_tracker, [this]() {
            bool next = !core_.GetSettings().mystery_box_tracker;
            core_.UpdateSettings({{"mystery_box_tracker", next}});
            Lang l = core_.GetLang();
            ShowToast(next
                          ? Tr(l, "🎪 Ассистент сайдшоу включён", "🎪 Sideshow assistant enabled", "🎪 已开启小游戏助手", "🎪 已開啟小遊戲助手")
                          : Tr(l, "Ассистент сайдшоу выключен", "Sideshow assistant disabled", "已关闭小游戏助手", "已關閉小遊戲助手"));
        }},
        {"tog_mb_ovl", Tr(lang, "🎯 Оверлей сайдшоу поверх Dota 2 (клик сквозь метки и прицелы)", "🎯 Sideshow on-screen overlay over Dota 2 (click-through markers & reticles)", "🎯 在 Dota 2 画面上方显示小游戏悬浮标记与准星（鼠标穿透）", "🎯 在 Dota 2 畫面上方顯示小遊戲懸浮標記與準星（滑鼠穿透）"), set.mystery_box_overlay, [this]() {
            bool next = !core_.GetSettings().mystery_box_overlay;
            core_.UpdateSettings({{"mystery_box_overlay", next}});
            Lang l = core_.GetLang();
            ShowToast(next
                          ? Tr(l, "🎯 Оверлей сайдшоу включён", "🎯 Sideshow overlay enabled", "🎯 已开启小游戏悬浮标记", "🎯 已開啟小遊戲懸浮標記")
                          : Tr(l, "Оверлей сайдшоу выключен (подсказки останутся на телефоне)", "Sideshow overlay disabled (hints still show on phone)", "已关闭小游戏悬浮标记（手机端仍显示）", "已關閉小遊戲懸浮標記（手機端仍顯示）"));
        }},
        {"tog_as", Tr(lang, "Запускать вместе с Windows (автозагрузка в системный трей)", "Start with Windows (launch minimized to system tray)", "随 Windows 开机自启（最小化至系统托盘）", "隨 Windows 開機自動啟動（最小化至系統匣）"), autoStart, [this]() {
            bool en = SetAutostart(!GetAutostart());
            Lang l = core_.GetLang();
            ShowToast(en
                          ? Tr(l, "🚀 Автозагрузка с Windows включена", "🚀 Start with Windows enabled", "🚀 已开启开机自启", "🚀 已開啟開機自動啟動")
                          : Tr(l, "Автозагрузка отключена", "Start with Windows disabled", "已关闭开机自启", "已關閉開機自動啟動"));
        }},
        {"tog_min", Tr(lang, "Сворачивать в трей сразу при запуске", "Start minimized to system tray", "启动时直接最小化到托盘", "啟動時直接最小化至系統匣"), set.start_minimized, [this]() {
            core_.UpdateSettings({{"start_minimized", !core_.GetSettings().start_minimized}});
        }},
        {"tog_upd", Tr(lang, "Автоматически проверять обновления на GitHub Releases", "Automatically check for updates on GitHub Releases", "自动检查 GitHub Releases 更新", "自動檢查 GitHub Releases 更新"), set.auto_check_updates, [this]() {
            core_.UpdateSettings({{"auto_check_updates", !core_.GetSettings().auto_check_updates}});
        }},
    };

    float ty = y + 42.0f;
    for (int i = 0; i < 8; i++) {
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

    if (showExclusiveFsWarn) {
        float wy = ty + 4.0f;
        canvas_.FillRoundRect(x + 16.0f, wy, x + w - 16.0f, wy + fsWarnBoxH, 9.0f, kGoldDark);
        canvas_.StrokeRoundRect(x + 16.0f, wy, x + w - 16.0f, wy + fsWarnBoxH, 9.0f, 1.1f, kGold);
        canvas_.DrawTextUtf8(fsWarnTxt, x + 28.0f, wy + 8.0f, w - 56.0f, fsWarnTextH + 4.0f, 11.5f, kGoldBright, false, UiCanvas::Align::Left, true);
    }

    contentHeight_[TAB_PHONE] = (y + togH) - startY + 20.0f;
}

void DesktopAppWindow::PaintTabCogs(float x, float y, float w) {
    Lang lang = core_.GetLang();
    float startY = y;
    const auto& mt = cachedMetaTree_;
    if (mt.empty() || !mt.contains("branches") || mt["branches"].empty()) {
        canvas_.DrawTextUtf8(Tr(lang, "Загружаем дерево Странного обмена (64 узла)...", "Loading Strange Exchange tree (64 nodes)...", "正在加载奇特交换天赋树（64 节点）...", "正在載入奇異交換天賦樹（64 節點）..."),
                             x, y, w, 30.0f, 14.0f, kText2);
        contentHeight_[TAB_COGS] = 100.0f;
        return;
    }

    int ptsSpent = mt.value("points_spent", 0);
    int ptsTot = mt.value("points_total", 146);
    int nextCog = mt.value("next_point_cogs", 20);
    std::string phase = mt.value("phase_summary", "");
    std::string respecTip = mt.value("respec_tip", "");
    bool liveExchange = (core_.GetDotaStatus() == "in_exchange");

    // --- Hero & Build Type Selector Card (drives all tree recommendations!) ---
    std::string selHeroId = mt.value("selected_hero_id", "");
    std::string effHeroId = mt.value("effective_hero_id", "");
    std::string effHeroName = mt.value("effective_hero_name", "");
    std::string heroSource = mt.value("hero_source", "none");
    std::string selBuild = mt.value("selected_build_type", "auto");
    std::string effBuild = mt.value("effective_build_type", "magic");
    std::string recBuild = mt.value("recommended_build_type", "magic");
    std::string heroNote = mt.value("hero_tree_note", "");
    const auto& availBuilds = mt.value("available_builds", json::array());

    std::string noteLine = !heroNote.empty()
                               ? (std::string("💡 ") + heroNote)
                               : Tr(lang,
                                    "💡 Выбери героя и тип сборки (Маг / Физ / Танк / Саппорт / Гибрид) — дерево и советы перестроятся под него.",
                                    "💡 Pick a hero and build type (Magic / Phys / Tank / Support / Hybrid) — tree order & respec tips adapt live.",
                                    "💡 选择英雄与流派（法师/物理/坦克/辅助/混合）——天赋树加点顺序与洗点建议将实时重排。",
                                    "💡 選擇英雄與流派（法師/物理/坦克/輔助/混合）——天賦樹加點順序與洗點建議將即時重排。");

    float heroBtnW = std::min(212.0f, std::max(172.0f, w * 0.28f));
    float remForBuilds = (w - 28.0f) - heroBtnW - 10.0f;
    bool twoRowControls = (remForBuilds < 450.0f);
    float controlsH = twoRowControls ? 74.0f : 34.0f;
    float noteH = canvas_.MeasureTextHeightUtf8(noteLine, w - 36.0f, 11.5f);

    // Optional inline 31-hero picker grid height
    struct HeroOpt { std::string id; std::string name; };
    std::vector<HeroOpt> heroOpts;
    int pickerCols = std::max(4, (int)std::floor((w - 32.0f) / 118.0f));
    float pickerH = 0.0f;
    if (heroPickerOpen_ && core_.IsDbReady()) {
        heroOpts.push_back({"", Tr(lang, "✨ Авто / Общий", "✨ Auto / General", "✨ 自动 / 通用", "✨ 自動 / 通用")});
        std::vector<HeroOpt> sortedH;
        for (auto it = core_.Db().Heroes().begin(); it != core_.Db().Heroes().end(); ++it) {
            sortedH.push_back({it.key(), PickLoc(it.value(), "name", lang, it.key())});
        }
        std::sort(sortedH.begin(), sortedH.end(), [](const HeroOpt& a, const HeroOpt& b) { return a.name < b.name; });
        heroOpts.insert(heroOpts.end(), sortedH.begin(), sortedH.end());
        int rows = ((int)heroOpts.size() + pickerCols - 1) / pickerCols;
        pickerH = (float)rows * 30.0f + (float)std::max(0, rows - 1) * 4.0f + 16.0f;
    }

    float selCardH = 12.0f + controlsH + 10.0f + noteH + 12.0f + (heroPickerOpen_ ? (pickerH + 8.0f) : 0.0f);
    canvas_.FillRoundRect(x, y, x + w, y + selCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + selCardH, 12.0f, 1.0f, !effHeroId.empty() ? kGold : kBorder, !effHeroId.empty() ? 0.65f : 1.0f);

    // Hero selector button
    float hbX = x + 14.0f, hbY = y + 12.0f, hbH = 34.0f;
    float drawHeroBtnW = twoRowControls ? std::min(260.0f, w - 28.0f) : heroBtnW;
    bool hbHov = (hoveredId_ == "cog_hero_btn");
    canvas_.FillRoundRect(hbX, hbY, hbX + drawHeroBtnW, hbY + hbH, 8.0f, heroPickerOpen_ ? kGoldDark : (hbHov ? kSurfaceHov : kSurface2));
    canvas_.StrokeRoundRect(hbX, hbY, hbX + drawHeroBtnW, hbY + hbH, 8.0f, 1.0f, (heroPickerOpen_ || !effHeroId.empty()) ? kGold : kBorder);

    float hTextX = hbX + 10.0f;
    if (!effHeroId.empty()) {
        if (auto* im = GetHeroThumb(effHeroId)) {
            canvas_.DrawImage(*im, hbX + 6.0f, hbY + 6.0f, hbX + 42.0f, hbY + 28.0f);
            hTextX = hbX + 48.0f;
        }
    }
    std::string heroBtnLabel = effHeroName.empty()
                                   ? std::string(Tr(lang, "🦸 Выбрать героя", "🦸 Select Hero", "🦸 选择英雄", "🦸 選擇英雄"))
                                   : (heroSource == "live" ? ("⚡ " + effHeroName) : effHeroName);
    canvas_.DrawTextUtf8(heroBtnLabel, hTextX, hbY + 8.5f, drawHeroBtnW - (hTextX - hbX) - 22.0f, 18.0f, 12.0f,
                         !effHeroId.empty() ? kGoldBright : kText, true);
    canvas_.DrawTextUtf8(heroPickerOpen_ ? "▴" : "▾", hbX + drawHeroBtnW - 20.0f, hbY + 8.5f, 14.0f, 18.0f, 12.0f, kText2, true, UiCanvas::Align::Center);
    AddHit(hbX, hbY, hbX + drawHeroBtnW, hbY + hbH, "cog_hero_btn", [this]() {
        heroPickerOpen_ = !heroPickerOpen_;
        InvalidateRect(hwnd_, nullptr, FALSE);
    });

    if (twoRowControls) {
        std::string bBadge = mt.value("build_label", "");
        float bBadgeX = hbX + drawHeroBtnW + 10.0f;
        float bBadgeW = (x + w - 14.0f) - bBadgeX;
        if (bBadgeW > 80.0f && !bBadge.empty()) {
            canvas_.DrawTextUtf8(bBadge, bBadgeX, hbY + 9.0f, bBadgeW, 18.0f, 11.5f, kGoldBright, true, UiCanvas::Align::Right);
        }
    }

    // 6 Build Type pills (★ Auto, 🔮 Magic, ⚔️ Phys, 🛡️ Tank, 💚 Support, ⚡ Hybrid)
    float bpX = twoRowControls ? (x + 14.0f) : (hbX + drawHeroBtnW + 10.0f);
    float bpY = twoRowControls ? (hbY + hbH + 6.0f) : hbY;
    float bpTotalW = (x + w - 14.0f) - bpX;
    int nb = (int)availBuilds.size();
    if (nb > 0) {
        float bgap = 5.0f;
        float pw = (bpTotalW - bgap * (nb - 1)) / (float)nb;
        for (int i = 0; i < nb; i++) {
            const auto& bo = availBuilds[i];
            std::string bid = bo.value("id", "auto");
            std::string lbl = bo.value("short_label", bid);
            float px = bpX + i * (pw + bgap);
            bool isSel = (selBuild == bid);
            bool isAutoResolved = (selBuild == "auto" && bid == effBuild);
            std::string hid = "cog_bld_" + bid;
            bool hov = (hoveredId_ == hid);

            uint32_t bg = isSel ? kGoldDark : (isAutoResolved ? kGreenDark : (hov ? kSurfaceHov : kSurface2));
            uint32_t bd = isSel ? kGold : (isAutoResolved ? kGreen : kBorder);
            uint32_t tc = isSel ? kGoldBright : (isAutoResolved ? 0xa7f3d0 : kText2);
            canvas_.FillRoundRect(px, bpY, px + pw, bpY + hbH, 8.0f, bg);
            canvas_.StrokeRoundRect(px, bpY, px + pw, bpY + hbH, 8.0f, (isSel || isAutoResolved) ? 1.3f : 1.0f, bd);
            canvas_.DrawTextUtf8(lbl, px + 2.0f, bpY + 9.0f, pw - 4.0f, 17.0f, 11.2f, tc, isSel || isAutoResolved, UiCanvas::Align::Center);

            std::string bTip = bo.value("label", lbl);
            if (bid == "auto" && !effHeroName.empty()) {
                bTip += std::string(" → ") + mt.value("build_label", "");
            } else if (bid == recBuild && !effHeroName.empty()) {
                bTip += Tr(lang, " (рекомендуется для героя)", " (recommended for hero)", "（英雄推荐）", "（英雄推薦）");
            }
            AddHit(px, bpY, px + pw, bpY + hbH, hid, [this, selHeroId, bid]() {
                cachedMetaTree_ = core_.SetMetaProfile(selHeroId, bid);
                lastMetaRefresh_ = MonotonicSec();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }, bTip);
        }
    }

    // Inline expandable 31-hero grid
    float nextInnerY = hbY + controlsH + 10.0f;
    if (heroPickerOpen_ && !heroOpts.empty()) {
        float gx = x + 12.0f, gw = w - 24.0f;
        canvas_.FillRoundRect(gx, nextInnerY, gx + gw, nextInnerY + pickerH, 9.0f, kBg);
        canvas_.StrokeRoundRect(gx, nextInnerY, gx + gw, nextInnerY + pickerH, 9.0f, 1.0f, kBorder);
        float cellGap = 4.0f;
        float cwCell = (gw - 16.0f - cellGap * (pickerCols - 1)) / (float)pickerCols;
        for (size_t i = 0; i < heroOpts.size(); i++) {
            int col = (int)(i % pickerCols);
            int row = (int)(i / pickerCols);
            float cx0 = gx + 8.0f + col * (cwCell + cellGap);
            float cy0 = nextInnerY + 8.0f + row * 34.0f;
            const auto& ho = heroOpts[i];
            bool act = (selHeroId == ho.id) || (ho.id.empty() && selHeroId.empty());
            std::string hid = "hp_" + (ho.id.empty() ? std::string("auto") : ho.id);
            bool hov = (hoveredId_ == hid);
            canvas_.FillRoundRect(cx0, cy0, cx0 + cwCell, cy0 + 30.0f, 6.0f, act ? kGoldDark : (hov ? kSurfaceHov : kSurface2));
            canvas_.StrokeRoundRect(cx0, cy0, cx0 + cwCell, cy0 + 30.0f, 6.0f, 1.0f, act ? kGold : kBorder);
            float txOff = cx0 + 6.0f;
            if (!ho.id.empty()) {
                if (auto* im = GetHeroThumb(ho.id)) {
                    canvas_.DrawImage(*im, cx0 + 4.0f, cy0 + 5.0f, cx0 + 36.0f, cy0 + 25.0f);
                    txOff = cx0 + 40.0f;
                }
            }
            canvas_.DrawTextUtf8(ho.name, txOff, cy0 + 7.5f, cwCell - (txOff - cx0) - 4.0f, 16.0f, 10.5f, act ? kGoldBright : kText, act);
            std::string pickId = ho.id;
            std::string pickNm = ho.name;
            AddHit(cx0, cy0, cx0 + cwCell, cy0 + 30.0f, hid, [this, pickId, pickNm]() {
                heroPickerOpen_ = false;
                cachedMetaTree_ = core_.SetMetaProfile(pickId, "auto");
                lastMetaRefresh_ = MonotonicSec();
                Lang l = core_.GetLang();
                ShowToast(pickId.empty()
                              ? std::string(Tr(l, "Дерево: Авто (по матчу / общий)", "Tree: Auto (live hero / general)", "天赋树：自动（跟随对局/通用）", "天賦樹：自動（跟隨對戰/通用）"))
                              : (std::string(Tr(l, "Дерево под: ", "Tree tailored for: ", "天赋树已适配：", "天賦樹已適配：")) + pickNm));
                InvalidateRect(hwnd_, nullptr, FALSE);
            });
        }
        nextInnerY += pickerH + 8.0f;
    }

    // Hero-specific tree note
    canvas_.FillRect(x + 14.0f, nextInnerY + 1.0f, x + 17.0f, nextInnerY + noteH - 1.0f, !heroNote.empty() ? kGold : kSky);
    canvas_.DrawTextUtf8(noteLine, x + 23.0f, nextInnerY, w - 38.0f, noteH + 4.0f, 11.5f, !heroNote.empty() ? kText : kText2, false, UiCanvas::Align::Left, true);
    y += selCardH + 10.0f;

    // Header + Phase banner card
    float phH = canvas_.MeasureTextHeightUtf8(phase, w - 32.0f, 12.5f) + 58.0f;
    canvas_.FillRoundRect(x, y, x + w, y + phH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + phH, 12.0f, 1.0f, liveExchange ? kPurple : kGold, liveExchange ? 0.85f : 0.55f);

    float rstW = 78.0f;
    float rstX = x + w - 14.0f - rstW;
    float statW = 228.0f;
    float statX = rstX - 8.0f - statW;
    float titleW = std::max(120.0f, statX - (x + 16.0f) - 10.0f);
    canvas_.DrawTextUtf8(liveExchange
                             ? Tr(lang, "⚙️ Странный обмен · ⚡ Читается с экрана Dota 2", "⚙️ Strange Exchange · ⚡ Reading from Dota 2", "⚙️ 奇特交换 · ⚡ 正在自动读取 Dota 2 画面", "⚙️ 奇異交換 · ⚡ 正在自動讀取 Dota 2 畫面")
                             : Tr(lang, "⚙️ Странный обмен — авточтение с экрана Dota 2", "⚙️ Strange Exchange — auto-reads from Dota 2", "⚙️ 奇特交换——打开 Dota 2 界面自动读取", "⚙️ 奇異交換——開啟 Dota 2 介面自動讀取"),
                         x + 16.0f, y + 12.0f, titleW, 22.0f, 14.0f, liveExchange ? 0xd8b4fe : kText, true);

    std::string statLbl = std::string(Tr(lang, "Потрачено: ", "Spent: ", "已用：", "已用：")) +
                          std::to_string(ptsSpent) + "/" + std::to_string(ptsTot) +
                          Tr(lang, " очк. · след. = ", " pts · next = ", " 点 · 下点 = ", " 點 · 下點 = ") +
                          std::to_string(nextCog) + " ⚙️";
    canvas_.DrawTextUtf8(statLbl, statX, y + 14.0f, statW, 18.0f, 11.5f, kGoldBright, true, UiCanvas::Align::Right);

    canvas_.FillRoundRect(rstX, y + 10.0f, rstX + rstW, y + 34.0f, 7.0f, hoveredId_ == "cog_rst" ? kRedDark : kSurface2);
    canvas_.StrokeRoundRect(rstX, y + 10.0f, rstX + rstW, y + 34.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "Сбросить", "Reset", "重置", "重設"), rstX, y + 14.0f, rstW, 18.0f, 11.5f, kText2, true, UiCanvas::Align::Center);
    AddHit(rstX, y + 10.0f, rstX + rstW, y + 34.0f, "cog_rst", [this]() {
        cachedMetaTree_ = core_.SetMetaUnlocked({});
        Lang l = core_.GetLang();
        ShowToast(Tr(l, "Отметки шестерёнок сброшены", "Cogs progress reset", "已重置天赋点亮记录", "已重設天賦點亮紀錄"));
    });

    canvas_.DrawTextUtf8(phase, x + 16.0f, y + 40.0f, w - 32.0f, phH - 46.0f, 12.5f, kText, false, UiCanvas::Align::Left, true);
    y += phH + 10.0f;

    if (!respecTip.empty()) {
        float rtMeasured = canvas_.MeasureTextHeightUtf8(respecTip, w - 32.0f, 12.0f, true);
        float rtH = rtMeasured + 22.0f;
        canvas_.FillRoundRect(x, y, x + w, y + rtH, 10.0f, kGoldDark);
        canvas_.StrokeRoundRect(x, y, x + w, y + rtH, 10.0f, 1.2f, kGold);
        canvas_.DrawTextUtf8(respecTip, x + 16.0f, y + 10.0f, w - 32.0f, rtMeasured + 6.0f, 12.0f, kGoldBright, true, UiCanvas::Align::Left, true);
        y += rtH + 10.0f;
    }

    // Top 3 Next Recommendations Cards (dynamically sized so reason text never overlaps Cost/Mark row!)
    const auto& recs = mt.value("next_recommendations", json::array());
    if (!recs.empty()) {
        float gap = 10.0f;
        int n = (int)std::min<size_t>(3, recs.size());
        float cw = (w - gap * (n - 1)) / (float)n;
        float maxRsnH = 44.0f;
        for (int i = 0; i < n; i++) {
            std::string ndRsn = recs[i].value("reason", recs[i].value("description", ""));
            float rh = canvas_.MeasureTextHeightUtf8(ndRsn, cw - 24.0f, 11.0f);
            maxRsnH = std::max(maxRsnH, rh + 4.0f);
        }
        float ch = 48.0f + maxRsnH + 38.0f;
        for (int i = 0; i < n; i++) {
            const auto& r = recs[i];
            float rx = x + i * (cw + gap);
            std::string nid = r.value("node_id", "");
            std::string ptier = r.value("priority_tier", "A");
            std::string brNm = r.value("branch_name", r.value("branch_ru", ""));
            std::string ndNm = r.value("name", r.value("name_ru", ""));
            std::string ndRsn = r.value("reason", r.value("description", ""));
            canvas_.FillRoundRect(rx, y, rx + cw, y + ch, 11.0f, kSurface);
            canvas_.StrokeRoundRect(rx, y, rx + cw, y + ch, 11.0f, 1.2f, i == 0 ? kGreen : kBorder);

            canvas_.DrawTextUtf8("#" + std::to_string(i + 1) + " · " + brNm + " T" + std::to_string(r.value("tier", 1)),
                                 rx + 12.0f, y + 10.0f, cw - 60.0f, 16.0f, 11.0f, kGoldBright, true);
            uint32_t tc = (ptier == "S+" || ptier == "S") ? kGold : kSky;
            canvas_.FillRoundRect(rx + cw - 42.0f, y + 8.0f, rx + cw - 10.0f, y + 25.0f, 6.0f, kSurface2);
            canvas_.DrawTextUtf8(ptier, rx + cw - 42.0f, y + 9.5f, 32.0f, 15.0f, 10.5f, tc, true, UiCanvas::Align::Center);

            canvas_.DrawTextUtf8(ndNm, rx + 12.0f, y + 28.0f, cw - 24.0f, 18.0f, 13.0f, kText, true);
            canvas_.DrawTextUtf8(ndRsn, rx + 12.0f, y + 48.0f, cw - 24.0f, maxRsnH + 2.0f, 11.0f, kText2, false, UiCanvas::Align::Left, true);

            canvas_.DrawTextUtf8(std::string(Tr(lang, "Цена: ", "Cost: ", "花费：", "花費：")) + std::to_string(r.value("cost", 1)) +
                                     Tr(lang, " очк.", " pts", " 点", " 點"),
                                 rx + 12.0f, y + ch - 26.0f, std::max(60.0f, cw - 110.0f), 16.0f, 11.0f, kMuted);
            std::string bid = "rec_" + nid;
            canvas_.FillRoundRect(rx + cw - 92.0f, y + ch - 30.0f, rx + cw - 10.0f, y + ch - 8.0f, 6.0f,
                                  hoveredId_ == bid ? kGoldBright : kGold);
            canvas_.DrawTextUtf8(Tr(lang, "✓ Отметить", "✓ Mark", "✓ 标记已点", "✓ 標記已點"),
                                 rx + cw - 92.0f, y + ch - 26.5f, 82.0f, 16.0f, 11.0f, 0x0b0e14, true, UiCanvas::Align::Center);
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
    canvas_.DrawTextUtf8(Tr(lang,
                            "Дерево 8×8 (клик отмечает узел и все требования · наведи для совета)",
                            "8×8 Tree (click to toggle node & prerequisites · hover for tip)",
                            "8×8 天赋树（点击标记节点及前置 · 悬停查看建议）",
                            "8×8 天賦樹（點擊標記節點及前置 · 懸停查看建議）"),
                         x + 14.0f, y + 11.0f, w - 28.0f, 18.0f, 12.5f, kText, true);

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
        canvas_.DrawTextUtf8(br.value("name", br.value("name_ru", "")), x + 23.0f, by + 5.0f, lblW - 12.0f, 16.0f, 12.0f, kText, true);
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

            uint32_t bg = isU ? kGreenDark : (hov ? kSurfaceHov : (ptier == "C" ? 0x131823 : kSurface2));
            uint32_t bd = isU ? kGreen : (isR ? kGold : (ptier == "TRAP" ? 0x5c2b33 : (ptier == "C" ? 0x1d2536 : kBorder)));
            canvas_.FillRoundRect(nx, by, nx + cellW, by + rowH, 7.0f, bg);
            canvas_.StrokeRoundRect(nx, by, nx + cellW, by + rowH, 7.0f, (isR || isU) ? 1.4f : 1.0f, bd);

            std::string ndNm = n.value("name", n.value("name_ru", ""));
            std::string title = (isU ? "✓ " : "") + ndNm;
            uint32_t titleCol = isU ? 0xa7f3d0 : (ptier == "C" ? kMuted : kText);
            canvas_.DrawTextUtf8(title, nx + 5.0f, by + 4.0f, cellW - 10.0f, 16.0f, 10.0f, titleCol, isU || isR);
            canvas_.DrawTextUtf8("T" + std::to_string(n.value("tier", 1)) + " · " + std::to_string(n.value("cost", 1)) +
                                     Tr(lang, "оч", "pt", "点", "點"),
                                 nx + 5.0f, by + 25.0f, cellW - 10.0f, 14.0f, 9.5f, isR ? kGoldBright : kMuted);

            std::string tip = n.value("branch_name", n.value("branch_ru", "")) + " T" + std::to_string(n.value("tier", 1)) + " · " +
                              ndNm + " (" + std::to_string(n.value("cost", 1)) + Tr(lang, " очк., ", " pts, ", " 点, ", " 點, ") + ptier + ")\n" +
                              n.value("description", n.value("description_ru", "")) + "\n" + n.value("reason", n.value("reason_ru", ""));
            AddHit(nx, by, nx + cellW, by + rowH, hid, [this, nid]() { ToggleCogNode(nid); }, tip);
        }
        by += rowH + rowGap;
    }
    y += treeH + 14.0f;

    // Hero Unlocks Priority + Farming Tips side-by-side (dynamically measured rows so descriptions never overlap!)
    const auto& heroes = mt.value("hero_unlock_guide", json::array());
    const auto& tips = mt.value("farming_tips", json::array());
    float halfW = (w - 14.0f) * 0.5f;

    size_t heroShow = std::min<size_t>(8, heroes.size());
    float heroTextW = std::max(80.0f, halfW - 132.0f);
    std::vector<float> heroRsnHeights(heroShow, 26.0f);
    std::vector<float> heroRowHeights(heroShow, 48.0f);
    float hContentH = 42.0f;
    for (size_t i = 0; i < heroShow; i++) {
        std::string rsn = heroes[i].value("reason", heroes[i].value("reason_ru", ""));
        float rh = canvas_.MeasureTextHeightUtf8(rsn, heroTextW, 10.5f);
        heroRsnHeights[i] = rh + 4.0f;
        heroRowHeights[i] = std::max(46.0f, 20.0f + rh + 12.0f);
        hContentH += heroRowHeights[i];
    }
    float hCardH = hContentH + 8.0f;

    float tx = x + halfW + 14.0f;
    float tCurY = y + 40.0f;
    std::vector<float> tipHeights;
    for (const auto& t : tips) {
        float th = canvas_.MeasureTextHeightUtf8(t.get<std::string>(), halfW - 28.0f, 11.5f) + 12.0f;
        tipHeights.push_back(th);
        tCurY += th;
    }
    float bottomCardH = std::max(hCardH, (tCurY - y) + 12.0f);

    canvas_.FillRoundRect(x, y, x + halfW, y + bottomCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + halfW, y + bottomCardH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🦸 Кого открывать за 100 ⚙️", "🦸 Best Hero Unlocks (100 ⚙️)", "🦸 100 ⚙️ 英雄解锁推荐", "🦸 100 ⚙️ 英雄解鎖推薦"),
                         x + 14.0f, y + 12.0f, halfW - 28.0f, 20.0f, 13.5f, kText, true);

    float hy = y + 40.0f;
    for (size_t i = 0; i < heroShow; i++) {
        const auto& h = heroes[i];
        std::string hid = h.value("hero_id", "");
        std::string hNm = h.value("name", h.value("name_ru", hid));
        float rh = heroRowHeights[i];
        std::string rowHitId = "uh_" + hid;
        bool rowHov = (hoveredId_ == rowHitId);
        if (i > 0) canvas_.Line(x + 14.0f, hy - 4.0f, x + halfW - 14.0f, hy - 4.0f, 1.0f, 0x1c2537);
        if (rowHov || effHeroId == hid) {
            canvas_.FillRoundRect(x + 8.0f, hy - 2.0f, x + halfW - 8.0f, hy + rh - 6.0f, 7.0f, effHeroId == hid ? kGoldDark : kSurface2);
        }
        if (auto* im = GetHeroThumb(hid)) canvas_.DrawImage(*im, x + 14.0f, hy + 4.0f, x + 64.0f, hy + 34.0f);
        canvas_.DrawTextUtf8(hNm, x + 72.0f, hy + 1.0f, heroTextW, 17.0f, 12.0f, effHeroId == hid ? kGoldBright : kText, true);
        canvas_.DrawTextUtf8(h.value("reason", h.value("reason_ru", "")), x + 72.0f, hy + 19.0f, heroTextW, heroRsnHeights[i], 10.5f, kText2, false, UiCanvas::Align::Left, true);
        std::string tier = h.value("tier", "A");
        uint32_t tc = (tier == "S+" || tier == "S") ? kGoldBright : (tier == "TRAP" ? kRed : kSky);
        canvas_.FillRoundRect(x + halfW - 50.0f, hy + 6.0f, x + halfW - 12.0f, hy + 26.0f, 6.0f, kSurface2);
        canvas_.DrawTextUtf8(tier, x + halfW - 50.0f, hy + 8.5f, 38.0f, 15.0f, 10.5f, tc, true, UiCanvas::Align::Center);
        std::string tipTxt = std::string(Tr(lang, "Нажми, чтобы перестроить дерево шестерёнок под ", "Click to tailor the Cogs tree for ", "点击按此英雄重排天赋树：", "點擊依此英雄重排天賦樹：")) + hNm;
        AddHit(x + 8.0f, hy - 2.0f, x + halfW - 8.0f, hy + rh - 6.0f, rowHitId, [this, hid, hNm]() {
            heroPickerOpen_ = false;
            cachedMetaTree_ = core_.SetMetaProfile(hid, "auto");
            lastMetaRefresh_ = MonotonicSec();
            scrollY_[TAB_COGS] = 0.0f;
            Lang l = core_.GetLang();
            ShowToast(std::string(Tr(l, "Дерево под: ", "Tree tailored for: ", "天赋树已适配：", "天賦樹已適配：")) + hNm);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }, tipTxt);
        hy += rh;
    }

    canvas_.FillRoundRect(tx, y, tx + halfW, y + bottomCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(tx, y, tx + halfW, y + bottomCardH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "💡 Фарм шестерёнок и лайфхаки", "💡 Cog Farming & Pro Tips", "💡 齿轮速刷与技巧", "💡 齒輪速刷與技巧"),
                         tx + 14.0f, y + 12.0f, halfW - 28.0f, 20.0f, 13.5f, kText, true);

    float ty2 = y + 40.0f;
    for (size_t i = 0; i < tips.size(); i++) {
        canvas_.DrawTextUtf8(tips[i].get<std::string>(), tx + 14.0f, ty2, halfW - 28.0f, tipHeights[i], 11.5f, kText2, false, UiCanvas::Align::Left, true);
        ty2 += tipHeights[i];
    }

    y += bottomCardH + 14.0f;

    // Hero Challenge Tracker Card (31 heroes on Difficulty 5+ "Puppet King" — auto-syncs from Strange Exchange tooltip!)
    const auto& dbHeroes = core_.Db().Heroes();
    std::vector<std::pair<std::string, std::string>> chalHeroes;
    if (dbHeroes.is_object()) {
        chalHeroes.reserve(dbHeroes.size());
        for (auto it = dbHeroes.begin(); it != dbHeroes.end(); ++it) {
            chalHeroes.emplace_back(it.key(), core_.Db().HeroName(it.key(), lang));
        }
        std::sort(chalHeroes.begin(), chalHeroes.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    }
    const auto wonSet = core_.GetHeroesWon();
    const int wonCnt = (int)wonSet.size();
    const int totCnt = (int)chalHeroes.size();
    const int remCnt = std::max(0, totCnt - wonCnt);

    constexpr int kHcCols = 8;
    const float hcPadX = 14.0f;
    const float hcGap = 6.0f;
    const float hcCellW = std::max(56.0f, (w - hcPadX * 2.0f - hcGap * (kHcCols - 1)) / (float)kHcCols);
    const float hcCellH = 44.0f;
    const int hcRows = std::max(1, ((int)chalHeroes.size() + kHcCols - 1) / kHcCols);
    std::string syncTip = Tr(lang,
                             "Открой в Dota 2 «Странный обмен» и наведи на достижение «Король кукол» — список синхронизируется сам! Также можно кликать вручную. Непройденные герои (★) и пройденные (✓) видны прямо на экране пика.",
                             "Hover the Puppet King Hero Challenge achievement in Dota 2's Strange Exchange to auto-sync, or click any hero below. Uncleared (★) and cleared (✓) heroes show directly on the Hero Pick screen.",
                             "在 Dota 2 奇特交换中将鼠标悬停于「傀儡之王全英雄挑战」成就即可自动同步，也可手动点击下方英雄。未通关 (★) 与已通关 (✓) 英雄会直接显示在选人界面。",
                             "在 Dota 2 奇異交換中將滑鼠懸停於「傀儡之王全英雄挑戰」成就即可自動同步，也可手動點擊下方英雄。未通關 (★) 與已通關 (✓) 英雄會直接顯示在選角介面。");
    float tipH = canvas_.MeasureTextHeightUtf8(syncTip, w - 28.0f, 11.0f) + 6.0f;
    float chalCardH = 44.0f + tipH + 8.0f + (float)hcRows * (hcCellH + hcGap) + 12.0f;

    canvas_.FillRoundRect(x, y, x + w, y + chalCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + chalCardH, 12.0f, 1.0f, kBorder);

    std::string chalTitle = Tr(lang,
                               "🏆 Испытание героев · Сложность 5 «Король кукол»+",
                               "🏆 Hero Challenge · Difficulty 5 Puppet King+",
                               "🏆 英雄挑战 · 难度 5「傀儡之王」+",
                               "🏆 英雄挑戰 · 難度 5「傀儡之王」+");
    canvas_.DrawTextUtf8(chalTitle, x + 14.0f, y + 12.0f, w - 180.0f, 20.0f, 13.5f, kText, true);

    std::string progTxt = std::to_string(wonCnt) + " / " + std::to_string(totCnt) +
                          (remCnt > 0
                               ? (std::string(Tr(lang, " · ост. ", " · left ", " · 剩 ", " · 剩 ")) + std::to_string(remCnt))
                               : std::string(" ✓"));
    float progW = 148.0f;
    float progX = x + w - 14.0f - progW;
    canvas_.FillRoundRect(progX, y + 10.0f, progX + progW, y + 32.0f, 7.0f, remCnt == 0 ? kGreenDark : kRedDark);
    canvas_.StrokeRoundRect(progX, y + 10.0f, progX + progW, y + 32.0f, 7.0f, 1.0f, remCnt == 0 ? kGreen : 0xff4d7d, 0.8f);
    canvas_.DrawTextUtf8(progTxt, progX, y + 13.5f, progW, 16.0f, 11.5f, remCnt == 0 ? kGreen : 0xffb4c6, true, UiCanvas::Align::Center);

    canvas_.DrawTextUtf8(syncTip, x + 14.0f, y + 38.0f, w - 28.0f, tipH, 11.0f, kText2, false, UiCanvas::Align::Left, true);

    float gy0 = y + 44.0f + tipH + 4.0f;
    for (size_t i = 0; i < chalHeroes.size(); i++) {
        const auto& [hid, hName] = chalHeroes[i];
        int r = (int)i / kHcCols;
        int c = (int)i % kHcCols;
        float cx0 = x + hcPadX + (float)c * (hcCellW + hcGap);
        float cy0 = gy0 + (float)r * (hcCellH + hcGap);
        bool done = wonSet.count(hid) > 0;
        std::string hitId = "chal_hero_" + hid;
        bool hov = (hoveredId_ == hitId);

        canvas_.FillRoundRect(cx0, cy0, cx0 + hcCellW, cy0 + hcCellH, 6.0f, done ? kGreenDark : (hov ? kSurfaceHov : kSurface2));
        if (auto* im = GetHeroThumb(hid)) {
            canvas_.DrawImage(*im, cx0 + 2.0f, cy0 + 2.0f, cx0 + hcCellW - 2.0f, cy0 + hcCellH - 2.0f);
            if (done) {
                canvas_.FillRoundRect(cx0 + 2.0f, cy0 + 2.0f, cx0 + hcCellW - 2.0f, cy0 + hcCellH - 2.0f, 4.0f, 0x061610, 0.36f);
            }
        }
        // Dark bottom scrim for legible hero name
        canvas_.FillRoundRect(cx0 + 1.0f, cy0 + hcCellH - 15.0f, cx0 + hcCellW - 1.0f, cy0 + hcCellH - 1.0f, 4.0f, 0x090d14, 0.80f);
        canvas_.DrawTextUtf8(hName, cx0 + 3.0f, cy0 + hcCellH - 14.0f, hcCellW - 6.0f, 13.0f, 9.5f, done ? 0xd1fae5 : kText, false, UiCanvas::Align::Center);

        // Status border & corner tag
        uint32_t bdCol = done ? kGreen : (hov ? kGoldBright : 0xff4d7d);
        canvas_.StrokeRoundRect(cx0, cy0, cx0 + hcCellW, cy0 + hcCellH, 6.0f, done ? 1.5f : (hov ? 1.8f : 1.2f), bdCol, done ? 0.90f : 0.72f);
        float bx0 = cx0 + hcCellW - 16.0f;
        float by0 = cy0 + 2.0f;
        canvas_.FillRoundRect(bx0, by0, bx0 + 14.0f, by0 + 14.0f, 4.0f, done ? 0x063526 : 0x6b0f26, 0.92f);
        canvas_.StrokeRoundRect(bx0, by0, bx0 + 14.0f, by0 + 14.0f, 4.0f, 1.0f, done ? kGreen : 0xff4d7d);
        canvas_.DrawTextUtf8(done ? "✓" : "★", bx0, by0 + 0.5f, 14.0f, 13.0f, 9.5f, done ? 0xa7f3d0 : 0xfef3c7, true, UiCanvas::Align::Center);

        std::string tip = hName + (done
            ? Tr(lang, " · ✓ Пройден в испытании 5+ (нажми чтобы снять)", " · ✓ Cleared in 5+ challenge (click to undo)", " · ✓ 已通关 5+ 挑战（点击取消）", " · ✓ 已通關 5+ 挑戰（點擊取消）")
            : Tr(lang, " · ★ Ещё не пройден в испытании 5+ (нажми чтобы отметить)", " · ★ Not yet cleared in 5+ challenge (click to mark)", " · ★ 尚未通关 5+ 挑战（点击标记）", " · ★ 尚未通關 5+ 挑戰（點擊標記）"));
        AddHit(cx0, cy0, cx0 + hcCellW, cy0 + hcCellH, hitId, [this, hid, hName]() {
            bool ok = false;
            core_.ToggleCollectionItem("hero", hid, ok);
            if (ok) {
                bool nowDone = core_.GetHeroesWon().count(hid) > 0;
                Lang l = core_.GetLang();
                ShowToast(hName + (nowDone
                    ? Tr(l, ": ✓ отмечен пройденным", ": ✓ marked cleared", "：✓ 已标记通关", "：✓ 已標記通關")
                    : Tr(l, ": снята отметка", ": cleared mark removed", "：已取消通关标记", "：已取消通關標記")));
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }, tip);
    }

    contentHeight_[TAB_COGS] = (y + chalCardH) - startY + 24.0f;
}

void DesktopAppWindow::PaintTabUpdates(float x, float y, float w) {
    Lang lang = core_.GetLang();
    float startY = y;
    auto upd = core_.GetUpdateInfo();
    const auto action = upd.Action();
    auto set = core_.GetSettings();

    // Card 1: GitHub Releases Auto-Updater
    std::string cleanNotes = (upd.available && !upd.notes.empty()) ? CleanReleaseNotes(upd.notes) : "";
    float notesBoxH = 0.0f;
    if (!cleanNotes.empty()) {
        float measured = canvas_.MeasureTextHeightUtf8(cleanNotes, w - 52.0f, 11.5f);
        notesBoxH = std::clamp(measured + 18.0f, 44.0f, 160.0f);
    }
    float uCardH = !cleanNotes.empty() ? (122.0f + notesBoxH + 14.0f) : 124.0f;
    canvas_.FillRoundRect(x, y, x + w, y + uCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + uCardH, 12.0f, 1.0f, upd.available ? kGold : kBorder, upd.available ? 0.55f : 1.0f);
    canvas_.DrawTextUtf8(Tr(lang, "🔄 Обновления через GitHub Releases", "🔄 Updates via GitHub Releases", "🔄 GitHub Releases 更新", "🔄 GitHub Releases 更新"),
                         x + 16.0f, y + 14.0f, w - 190.0f, 22.0f, 14.5f, kText, true);
    canvas_.DrawTextUtf8(std::string(Tr(lang, "Текущая версия: v", "Current version: v", "当前版本：v", "目前版本：v")) + kAppVersion,
                         x + w - 180.0f, y + 16.0f, 164.0f, 18.0f, 12.0f, kGoldBright, true, UiCanvas::Align::Right);

    std::string msg = Tr(lang,
                         "Нажми «Проверить обновления», чтобы свериться с GitHub.",
                         "Click \"Check Updates\" to check GitHub for a new release.",
                         "点击「检查更新」查看 GitHub 最新版本。",
                         "點擊「檢查更新」查看 GitHub 最新版本。");
    uint32_t msgCol = kText2;
    if (updateBusy_) {
        msg = Tr(lang, "⏳ Скачиваем / проверяем обновление на GitHub Releases...", "⏳ Checking / downloading update from GitHub Releases...", "⏳ 正在检查 / 下载 GitHub 更新...", "⏳ 正在檢查 / 下載 GitHub 更新...");
        msgCol = kSky;
    } else if (!upd.error.empty()) {
        msg = upd.error;
        msgCol = kRed;
    } else if (upd.available && action == UpdateAction::None) {
        msg = Tr(lang, "Новая версия доступна на GitHub.", "A new version is available on GitHub.",
                 "新版本已在 GitHub 上发布。", "新版本已在 GitHub 上發布。");
        msgCol = kGoldBright;
    } else if (upd.available) {
        char buf[160];
        snprintf(buf, sizeof(buf),
                 Tr(lang, "🎉 Доступна новая версия v%s (%.1f МБ)!", "🎉 New version v%s available (%.1f MB)!", "🎉 发现新版本 v%s (%.1f MB)！", "🎉 發現新版本 v%s (%.1f MB)！"),
                 upd.latest_version.c_str(), upd.asset_size_mb);
        msg = buf;
        if (action == UpdateAction::Download)
            msg += Tr(lang, " После скачивания запустите DotaHelperSetup.exe.", " Run DotaHelperSetup.exe after downloading.",
                      " 下载后请运行 DotaHelperSetup.exe。", " 下載後請執行 DotaHelperSetup.exe。");
        msgCol = kGreen;
    } else if (upd.checked) {
        msg = std::string(Tr(lang, "✅ У тебя установлена актуальная версия v", "✅ You are on the latest version v", "✅ 已是最新版本 v", "✅ 已是最新版本 v")) +
              upd.current_version + ".";
        msgCol = kGreen;
    }
    canvas_.DrawTextUtf8(msg, x + 16.0f, y + 46.0f, w - 32.0f, 22.0f, 13.0f, msgCol, true);

    float bx = x + 16.0f, by = y + 78.0f;
    float btnCheckW = std::min(176.0f, (w - 52.0f) * 0.33f);
    canvas_.FillRoundRect(bx, by, bx + btnCheckW, by + 32.0f, 8.0f, hoveredId_ == "upd_chk" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(bx, by, bx + btnCheckW, by + 32.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🔍 Проверить обновления", "🔍 Check Updates", "🔍 检查更新", "🔍 檢查更新"),
                         bx, by + 7.5f, btnCheckW, 18.0f, 12.0f, kText, true, UiCanvas::Align::Center);
    AddHit(bx, by, bx + btnCheckW, by + 32.0f, "upd_chk", [this]() {
        if (updateBusy_) return;
        updateBusy_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        RunWorker([this]() {
            core_.CheckUpdatesNow();
            QueueUi([this] { updateBusy_ = false; });
        });
    });
    bx += btnCheckW + 10.0f;

    if (action != UpdateAction::None) {
        float btnInstW = std::min(188.0f, (w - 52.0f) * 0.36f);
        canvas_.FillRoundRect(bx, by, bx + btnInstW, by + 32.0f, 8.0f, hoveredId_ == "upd_inst" ? kGoldBright : kGold);
        const char* label = action == UpdateAction::Download
            ? Tr(lang, "⬇️ Скачать v", "⬇️ Download v", "⬇️ 下载 v", "⬇️ 下載 v")
            : Tr(lang, "⬇️ Установить v", "⬇️ Install v", "⬇️ 安装 v", "⬇️ 安裝 v");
        canvas_.DrawTextUtf8(std::string(label) + upd.latest_version,
                             bx, by + 7.5f, btnInstW, 18.0f, 12.0f, 0x0b0e14, true, UiCanvas::Align::Center);
        AddHit(bx, by, bx + btnInstW, by + 32.0f, "upd_inst", [this, upd, action]() {
            if (updateBusy_) return;
            Lang l = core_.GetLang();
            if (action == UpdateAction::Download) {
                if (!OpenUrlBrowser(upd.download_url))
                    ShowToast(Tr(l, "Не удалось открыть браузер.", "Could not open the browser.", "无法打开浏览器。", "無法開啟瀏覽器。"));
                return;
            }
            updateBusy_ = true;
            ShowToast(std::string(Tr(l, "⬇️ Скачиваю v", "⬇️ Downloading v", "⬇️ 正在下载 v", "⬇️ 正在下載 v")) + upd.latest_version +
                          Tr(l, " — приложение обновится и перезапустится...", " — app will update and relaunch...", " ——更新后将自动重启...", " ——更新後將自動重新啟動..."),
                      8.0);
            InvalidateRect(hwnd_, nullptr, FALSE);
            RunWorker([this, upd]() {
                std::string err;
                bool ok = core_.InstallUpdateNow(upd, err);
                QueueUi([this, ok, err] {
                    updateBusy_ = false;
                    if (!ok) {
                        Lang l2 = core_.GetLang();
                        toastMsg_ = std::string(Tr(l2, "Ошибка обновления: ", "Update error: ", "更新失败：", "更新失敗：")) + err;
                        toastUntilSec_ = MonotonicSec() + 5.0;
                    }
                });
            });
        });
        bx += btnInstW + 10.0f;
    }

    float btnGhW = std::min(148.0f, std::max(116.0f, x + w - 16.0f - bx));
    canvas_.FillRoundRect(bx, by, bx + btnGhW, by + 32.0f, 8.0f, hoveredId_ == "upd_gh" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(bx, by, bx + btnGhW, by + 32.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🌐 Открыть GitHub", "🌐 Open GitHub", "🌐 打开 GitHub", "🌐 開啟 GitHub"),
                         bx, by + 7.5f, btnGhW, 18.0f, 12.0f, kText2, true, UiCanvas::Align::Center);
    AddHit(bx, by, bx + btnGhW, by + 32.0f, "upd_gh", []() {
        OpenUrlBrowser(std::string("https://github.com/") + kGithubRepo + "/releases/latest");
    });

    if (!cleanNotes.empty()) {
        float ny = y + 120.0f;
        canvas_.FillRoundRect(x + 16.0f, ny, x + w - 16.0f, ny + notesBoxH, 8.0f, kBg);
        canvas_.StrokeRoundRect(x + 16.0f, ny, x + w - 16.0f, ny + notesBoxH, 8.0f, 1.0f, kBorder, 0.7f);
        canvas_.DrawTextUtf8(cleanNotes, x + 26.0f, ny + 9.0f, w - 52.0f, notesBoxH - 16.0f, 11.5f, kText2, false, UiCanvas::Align::Left, true);
    }

    y += uCardH + 14.0f;

    // Card 2: Optional AI & Hotkey Settings
    float aiH = 262.0f;
    canvas_.FillRoundRect(x, y, x + w, y + aiH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + aiH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang,
                            "🧠 Опциональный ИИ (кнопка 🧠 на телефоне) и Хоткей",
                            "🧠 Optional AI (🧠 button on phone) & Hotkey",
                            "🧠 可选 AI 分析（手机端 🧠 按钮）与快捷键",
                            "🧠 選用 AI 分析（手機端 🧠 按鈕）與快捷鍵"),
                         x + 16.0f, y + 14.0f, w - 32.0f, 22.0f, 14.0f, kText, true);

    auto pub = set.PublicJson();
    std::string keyLbl = pub.value("openai_api_key_set", false)
                             ? Tr(lang,
                                  "OpenAI API Key (задан: •••• — оставь пустым, чтобы не менять):",
                                  "OpenAI API Key (set: •••• — leave empty to keep):",
                                  "OpenAI API Key（已配置：•••• ——留空则保持不变）：",
                                  "OpenAI API Key（已設定：•••• ——留空則保持不變）：")
                             : Tr(lang,
                                  "OpenAI API Key (не задан — весь локальный режим 100% бесплатен!):",
                                  "OpenAI API Key (not set — local engine is 100% free & offline!):",
                                  "OpenAI API Key（未配置——所有本地分析均 100% 免费离线运行！）：",
                                  "OpenAI API Key（未設定——所有本地分析均 100% 免費離線運行！）：");
    canvas_.DrawTextUtf8(keyLbl, x + 16.0f, y + 46.0f, w - 32.0f, 18.0f, 11.5f, kText2);

    float halfW = (w - 46.0f) * 0.5f;
    canvas_.DrawTextUtf8(Tr(lang, "HTTP прокси для OpenAI (опционально):", "HTTP proxy for OpenAI (optional):", "OpenAI HTTP 代理（可选）：", "OpenAI HTTP 代理（選填）："),
                         x + 16.0f, y + 106.0f, halfW, 18.0f, 11.5f, kText2);
    canvas_.DrawTextUtf8(Tr(lang, "Горячая клавиша ручного скана (например F8):", "Manual scan hotkey (e.g. F8):", "手动扫描全局快捷键（如 F8）：", "手動掃描全域快捷鍵（如 F8）："),
                         x + 16.0f + halfW + 14.0f, y + 106.0f, halfW, 18.0f, 11.5f, kText2);

    PositionSettingsEdits(x, w, y);

    // Model selector pills
    canvas_.DrawTextUtf8(Tr(lang, "Модель ИИ:", "AI Model:", "AI 模型：", "AI 模型："), x + 16.0f, y + 168.0f, 84.0f, 20.0f, 12.0f, kText2);
    static const char* kModels[4] = {"gpt-6.2-sol", "gpt-6-luna", "gpt-6.1-terra", "gpt-6.2-astra"};
    float modGap = 8.0f;
    float modW = std::min(108.0f, std::max(84.0f, (w - 122.0f - modGap * 3.0f) / 4.0f));
    float mx = x + 106.0f;
    for (int i = 0; i < 4; i++) {
        bool act = (set.openai_model == kModels[i]);
        std::string hid = "mod_" + std::to_string(i);
        canvas_.FillRoundRect(mx, y + 164.0f, mx + modW, y + 190.0f, 7.0f, act ? kGoldDark : kSurface2);
        canvas_.StrokeRoundRect(mx, y + 164.0f, mx + modW, y + 190.0f, 7.0f, 1.0f, act ? kGold : kBorder);
        canvas_.DrawTextUtf8(kModels[i], mx, y + 169.0f, modW, 16.0f, 11.0f, act ? kGoldBright : kText2, act, UiCanvas::Align::Center);
        std::string mname = kModels[i];
        AddHit(mx, y + 164.0f, mx + modW, y + 190.0f, hid, [this, mname]() {
            core_.UpdateSettings({{"openai_model", mname}});
            Lang l = core_.GetLang();
            ShowToast(std::string(Tr(l, "Модель ИИ: ", "AI Model: ", "AI 模型：", "AI 模型：")) + mname);
        });
        mx += modW + modGap;
    }

    // Save button
    float svY = y + 208.0f;
    canvas_.FillRoundRect(x + 16.0f, svY, x + 210.0f, svY + 36.0f, 8.0f, hoveredId_ == "btn_save" ? kGoldBright : kGold);
    canvas_.DrawTextUtf8(Tr(lang, "💾 Сохранить настройки", "💾 Save Settings", "💾 保存设置", "💾 儲存設定"),
                         x + 16.0f, svY + 9.0f, 194.0f, 18.0f, 12.5f, 0x0b0e14, true, UiCanvas::Align::Center);
    AddHit(x + 16.0f, svY, x + 210.0f, svY + 36.0f, "btn_save", [this]() {
        Lang l = core_.GetLang();
        std::string hk = Trim(GetEditUtf8(edHotkey_));
        if (hk.empty()) hk = "F8";
        UINT mod = 0, vk = 0;
        if (!ParseHotkey(hk, mod, vk)) {
            ShowToast(Tr(l,
                         "⚠️ Некорректная горячая клавиша (пример: F8, Ctrl+Shift+F8)",
                         "⚠️ Invalid hotkey (example: F8, Ctrl+Shift+F8)",
                         "⚠️ 快捷键格式无效（示例：F8、Ctrl+Shift+F8）",
                         "⚠️ 快捷鍵格式無效（範例：F8、Ctrl+Shift+F8）"),
                      4.0);
            return;
        }
        json patch = {
            {"openai_proxy", Trim(GetEditUtf8(edProxy_))},
            {"hotkey", hk},
        };
        std::string k = Trim(GetEditUtf8(edApiKey_));
        if (!k.empty()) patch["openai_api_key"] = k;
        core_.UpdateSettings(patch);
        syncedHotkey_ = hk;
        SetEditUtf8(edApiKey_, "");
        RegisterGlobalHotkey();
        ShowToast(Tr(l, "✅ Настройки сохранены", "✅ Settings saved", "✅ 设置已保存", "✅ 設定已儲存"));
    });

    // Database stats footer
    if (core_.IsDbReady()) {
        auto c = core_.Db().Meta().value("counts", json::object());
        std::string dbTxt = std::string(Tr(lang, "База: ", "DB: ", "数据库：", "資料庫：")) +
                            std::to_string(c.value("heroes", 31)) + Tr(lang, " героев · ", " heroes · ", " 英雄 · ", " 英雄 · ") +
                            std::to_string(c.value("antiques", 25)) + Tr(lang, " реликвий · ", " antiques · ", " 古董 · ", " 古董 · ") +
                            std::to_string(c.value("souvenirs", 186)) + Tr(lang, " сувениров · ", " souvenirs · ", " 纪念品 · ", " 紀念品 · ") +
                            std::to_string(c.value("blessings", 64)) + Tr(lang, " шестерёнок", " cogs", " 节点", " 節點");
        canvas_.DrawTextUtf8(dbTxt, x + 228.0f, svY + 10.0f, w - 246.0f, 18.0f, 11.5f, kMuted, false, UiCanvas::Align::Right);
    }

    contentHeight_[TAB_UPDATES] = (y + aiH) - startY + 24.0f;
}

void DesktopAppWindow::PaintTabDev(float x, float y, float w) {
    Lang lang = core_.GetLang();
    float startY = y;
    auto set = core_.GetSettings();
    auto rec = core_.GetRecorderStatus();

    double nowSec = MonotonicSec();
    if (nowSec - lastRecordingsRefresh_ > 2.5) {
        cachedRecordings_ = DotaVideoRecorder::ListRecordings(6);
        lastRecordingsRefresh_ = nowSec;
    }

    // --- Card 1: Developer Toggles (expandable list of pill switches) ---
    struct DevToggle {
        const char* id;
        const char* title;
        const char* desc;
        bool val;
        std::function<void()> click;
    };
    std::vector<DevToggle> toggles = {
        {
            "dev_tog_rec",
            Tr(lang,
               "🎥 Запись видео сразу при открытии Dota 2",
               "🎥 Auto-record video when Dota 2 opens",
               "🎥 打开 Dota 2 时自动录制视频",
               "🎥 開啟 Dota 2 時自動錄製影片"),
            Tr(lang,
               "H.264 MP4 · 60 FPS · 720p (1720×720 на 21:9) · ~8 Мбит/с · BT.709 · авто-лимит 10 ГБ · без захвата Пуска/панели задач.",
               "H.264 MP4 · 60 FPS · 720p (1720×720 on 21:9) · ~8 Mbps · BT.709 · 10 GB auto-cap · skips Start Menu/Alt-Tab.",
               "H.264 MP4 · 60 FPS · 720p（21:9 为 1720×720）· 约 8 Mbps · BT.709 · 10 GB 自动清理 · 切屏防隐私泄露。",
               "H.264 MP4 · 60 FPS · 720p（21:9 為 1720×720）· 約 8 Mbps · BT.709 · 10 GB 自動清理 · 切屏防隱私洩漏。"),
            set.dev_record_dota_video,
            [this]() {
                bool next = !core_.GetSettings().dev_record_dota_video;
                core_.UpdateSettings({{"dev_record_dota_video", next}});
                lastRecordingsRefresh_ = -10.0;
                Lang l = core_.GetLang();
                ShowToast(next
                              ? Tr(l, "🎥 Автозапись Dota 2 включена (60 FPS MP4)", "🎥 Auto Dota 2 recording enabled (60 FPS MP4)", "🎥 已开启 Dota 2 自动录像（60 FPS MP4）", "🎥 已開啟 Dota 2 自動錄影（60 FPS MP4）")
                              : Tr(l, "⏹️ Запись видео остановлена", "⏹️ Video recording stopped", "⏹️ 已停止视频录制", "⏹️ 已停止影片錄製"));
            },
        },
    };

    float descW = std::max(140.0f, w - 88.0f);
    std::vector<float> descHeights(toggles.size(), 18.0f);
    std::vector<float> rowHeights(toggles.size(), 56.0f);
    float totalRowsH = 0.0f;
    for (size_t i = 0; i < toggles.size(); i++) {
        descHeights[i] = canvas_.MeasureTextHeightUtf8(toggles[i].desc, descW, 11.0f);
        rowHeights[i] = std::max(54.0f, 26.0f + descHeights[i] + 12.0f);
        totalRowsH += rowHeights[i];
    }

    float togCardH = 48.0f + totalRowsH + 6.0f;
    canvas_.FillRoundRect(x, y, x + w, y + togCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + togCardH, 12.0f, 1.0f, rec.recording ? kRed : (rec.enabled ? kGold : kBorder), rec.recording ? 0.8f : 1.0f);
    canvas_.DrawTextUtf8(Tr(lang,
                            "🛠️ Инструменты разработчика",
                            "🛠️ Developer Options",
                            "🛠️ 开发者选项",
                            "🛠️ 開發者選項"),
                         x + 16.0f, y + 13.0f, w - 32.0f, 22.0f, 14.5f, kText, true);

    float ty = y + 44.0f;
    for (size_t i = 0; i < toggles.size(); i++) {
        const auto& t = toggles[i];
        float rh = rowHeights[i];
        bool hov = (hoveredId_ == t.id);
        if (hov) canvas_.FillRoundRect(x + 10.0f, ty - 2.0f, x + w - 10.0f, ty + rh - 6.0f, 8.0f, kSurface2);
        canvas_.DrawTextUtf8(t.title, x + 18.0f, ty + 3.0f, descW, 20.0f, 13.0f, kText, true);
        canvas_.DrawTextUtf8(t.desc, x + 18.0f, ty + 24.0f, descW, descHeights[i] + 4.0f, 11.0f, kText2, false, UiCanvas::Align::Left, true);

        // Native pill switch
        float sx = x + w - 58.0f, sy = ty + (rh - 26.0f) * 0.5f;
        canvas_.FillRoundRect(sx, sy, sx + 40.0f, sy + 20.0f, 10.0f, t.val ? kGreen : 0x2a3548);
        canvas_.FillCircle(t.val ? (sx + 30.0f) : (sx + 10.0f), sy + 10.0f, 7.5f, 0xffffff);
        AddHit(x + 10.0f, ty - 2.0f, x + w - 10.0f, ty + rh - 6.0f, t.id, t.click);
        ty += rh;
    }

    y += togCardH + 14.0f;

    // --- Card 2: Live Video Recorder Status & Controls ---
    std::string statusHead;
    std::string statusSub;
    uint32_t stBg = kSurface2;
    uint32_t stBorder = kBorder;
    uint32_t stDot = kMuted;

    if (!rec.error.empty()) {
        stBg = kRedDark;
        stBorder = kRed;
        stDot = kRed;
        statusHead = Tr(lang, "⚠️ Ошибка записи видео", "⚠️ Video recording error", "⚠️ 视频录制出错", "⚠️ 影片錄製發生錯誤");
        statusSub = rec.error;
    } else if (rec.recording && rec.paused_obscured) {
        stBg = kGoldDark;
        stBorder = kGold;
        stDot = kGold;
        statusHead = std::string(Tr(lang, "⏸️ Пауза записи (Dota 2 перекрыта или свёрнута) · ", "⏸️ Recording paused (Dota 2 obscured or minimized) · ", "⏸️ 录制已暂停（Dota 2 被遮挡或最小化）· ", "⏸️ 錄製已暫停（Dota 2 被遮擋或最小化）· ")) +
                     FormatDurationMmSs(rec.duration_sec);
        statusSub = std::string(Tr(lang, "Файл: ", "File: ", "文件：", "檔案：")) + rec.current_file +
                    Tr(lang, " · Возобновится автоматически при возврате в игру (финализация через 45 сек).",
                       " · Resumes automatically when returning to Dota 2 (finalizes after 45s).",
                       " · 返回游戏后自动继续（45 秒后自动保存分段）。",
                       " · 返回遊戲後自動繼續（45 秒後自動儲存分段）。");
    } else if (rec.recording) {
        stBg = kRedDark;
        stBorder = kRed;
        stDot = kRed;
        char headBuf[192];
        snprintf(headBuf, sizeof(headBuf),
                 Tr(lang, "ИДЁТ ЗАПИСЬ · %s · %.1f FPS · %dx%d · %s",
                    "RECORDING · %s · %.1f FPS · %dx%d · %s",
                    "正在录制 · %s · %.1f FPS · %dx%d · %s",
                    "正在錄製 · %s · %.1f FPS · %dx%d · %s"),
                 FormatDurationMmSs(rec.duration_sec).c_str(), rec.actual_fps, rec.width, rec.height,
                 FormatBytesHuman(rec.bytes_written, lang).c_str());
        statusHead = headBuf;
        statusSub = std::string(Tr(lang, "Файл: ", "File: ", "文件：", "檔案：")) + rec.current_file +
                    " · " + rec.capture_backend + " · " + (rec.hw_encoder ? "HW H.264" : "SW H.264") +
                    " · " + std::to_string(rec.frames_written) + Tr(lang, " кадров", " frames", " 帧", " 幀");
    } else if (rec.enabled) {
        stBg = kSkyDark;
        stBorder = kSky;
        stDot = kSky;
        if (rec.dota_detected && rec.paused_obscured) {
            statusHead = Tr(lang, "⏳ Dota 2 открыта, ждём выхода окна на передний план...", "⏳ Dota 2 detected — waiting for unobscured window...", "⏳ 已检测到 Dota 2，等待窗口可见...", "⏳ 已偵測到 Dota 2，等待視窗可見...");
        } else {
            statusHead = Tr(lang, "⏳ Ожидание запуска Dota 2 — запись начнётся автоматически", "⏳ Waiting for Dota 2 — recording starts automatically", "⏳ 等待启动 Dota 2——打开后将自动开始录制", "⏳ 等待啟動 Dota 2——開啟後將自動開始錄製");
        }
        statusSub = !rec.last_saved_file.empty()
                        ? (std::string(Tr(lang, "Последняя запись сохранена: ", "Last saved clip: ", "上次已保存录像：", "上次已儲存錄影：")) + rec.last_saved_file)
                        : Tr(lang,
                             "0% нагрузки в ожидании · запись не захватывает чужие окна при Alt-Tab · авто-сегменты по 20 мин.",
                             "0% idle CPU · skips frames if Alt-Tabbed for privacy · auto-splits every 20 min.",
                             "等待时零负载 · 切屏自动暂停保护隐私 · 每 20 分钟自动分段。",
                             "等待時零負載 · 切換視窗自動暫停保護隱私 · 每 20 分鐘自動分段。");
    } else {
        statusHead = Tr(lang, "Запись видео выключена", "Video recording is off", "视频录制已关闭", "影片錄製已關閉");
        statusSub = !rec.last_saved_file.empty()
                        ? (std::string(Tr(lang, "Последняя сохранённая запись: ", "Last saved recording: ", "上次保存的录像：", "上次儲存的錄影：")) + rec.last_saved_file)
                        : Tr(lang,
                             "Включи ползунок выше, чтобы автоматически писать геймплей Dota 2 в 60 FPS MP4 для анализа.",
                             "Enable the switch above to automatically record Dota 2 gameplay in 60 FPS MP4 for analysis.",
                             "开启上方开关，即可在打开 Dota 2 时自动录制 60 FPS MP4 供分析使用。",
                             "開啟上方開關，即可在開啟 Dota 2 時自動錄製 60 FPS MP4 供分析使用。");
    }

    float subH = canvas_.MeasureTextHeightUtf8(statusSub, w - 68.0f, 11.5f);
    float boxH = std::max(64.0f, 36.0f + subH + 12.0f);
    float recCardH = 44.0f + boxH + 56.0f + 24.0f;
    canvas_.FillRoundRect(x, y, x + w, y + recCardH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + recCardH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🎥 Состояние видеозаписи", "🎥 Recording Status", "🎥 录制状态", "🎥 錄製狀態"),
                         x + 16.0f, y + 13.0f, w - 32.0f, 22.0f, 14.0f, kText, true);

    float sbY = y + 42.0f;
    canvas_.FillRoundRect(x + 16.0f, sbY, x + w - 16.0f, sbY + boxH, 10.0f, stBg);
    canvas_.StrokeRoundRect(x + 16.0f, sbY, x + w - 16.0f, sbY + boxH, 10.0f, 1.2f, stBorder);
    canvas_.FillCircle(x + 32.0f, sbY + 21.0f, 5.0f, stDot);
    canvas_.DrawTextUtf8(statusHead, x + 44.0f, sbY + 12.0f, w - 72.0f, 20.0f, 13.0f, kText, true);
    canvas_.DrawTextUtf8(statusSub, x + 28.0f, sbY + 36.0f, w - 60.0f, subH + 4.0f, 11.5f, kText2, false, UiCanvas::Align::Left, true);

    // Action buttons row
    float btnY = sbY + boxH + 12.0f;
    float bx = x + 16.0f;
    auto recDir = RecordingsDir();

    float openBtnW = 204.0f;
    canvas_.FillRoundRect(bx, btnY, bx + openBtnW, btnY + 32.0f, 8.0f, hoveredId_ == "dev_open_dir" ? kGoldBright : kGold);
    canvas_.DrawTextUtf8(Tr(lang, "📂 Открыть папку записей", "📂 Open Recordings Folder", "📂 打开录像文件夹", "📂 開啟錄影資料夾"),
                         bx, btnY + 7.5f, openBtnW, 18.0f, 12.0f, 0x0b0e14, true, UiCanvas::Align::Center);
    AddHit(bx, btnY, bx + openBtnW, btnY + 32.0f, "dev_open_dir", [this, recDir]() {
        std::error_code ec;
        std::filesystem::create_directories(recDir, ec);
        if (!OpenShellPath(recDir)) {
            Lang l = core_.GetLang();
            ShowToast(Tr(l, "Не удалось открыть папку записей", "Could not open recordings folder", "无法打开录像文件夹", "無法開啟錄影資料夾"));
        }
    });
    bx += openBtnW + 10.0f;

    float copyBtnW = 152.0f;
    canvas_.FillRoundRect(bx, btnY, bx + copyBtnW, btnY + 32.0f, 8.0f, hoveredId_ == "dev_copy_dir" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(bx, btnY, bx + copyBtnW, btnY + 32.0f, 8.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "📋 Копировать путь", "📋 Copy Path", "📋 复制路径", "📋 複製路徑"),
                         bx, btnY + 7.5f, copyBtnW, 18.0f, 12.0f, kText, true, UiCanvas::Align::Center);
    AddHit(bx, btnY, bx + copyBtnW, btnY + 32.0f, "dev_copy_dir", [this, recDir]() {
        std::string p = WideToUtf8(recDir.wstring());
        CopyUtf8ToClipboard(hwnd_, p);
        Lang l = core_.GetLang();
        ShowToast(std::string(Tr(l, "Путь скопирован: ", "Path copied: ", "已复制路径：", "已複製路徑：")) + p);
    });
    bx += copyBtnW + 10.0f;

    if (rec.recording) {
        float splitBtnW = std::min(190.0f, std::max(120.0f, x + w - 16.0f - bx));
        canvas_.FillRoundRect(bx, btnY, bx + splitBtnW, btnY + 32.0f, 8.0f, hoveredId_ == "dev_split" ? kSurfaceHov : kSurface2);
        canvas_.StrokeRoundRect(bx, btnY, bx + splitBtnW, btnY + 32.0f, 8.0f, 1.0f, kGold);
        canvas_.DrawTextUtf8(Tr(lang, "✂️ Сохранить сегмент", "✂️ Save Segment Now", "✂️ 立即保存当前分段", "✂️ 立即儲存目前分段"),
                             bx, btnY + 7.5f, splitBtnW, 18.0f, 12.0f, kGoldBright, true, UiCanvas::Align::Center);
        AddHit(bx, btnY, bx + splitBtnW, btnY + 32.0f, "dev_split", [this]() {
            core_.SplitRecordingNow();
            lastRecordingsRefresh_ = -10.0;
            Lang l = core_.GetLang();
            ShowToast(Tr(l, "✂️ Текущий фрагмент сохранён, продолжаем запись", "✂️ Current clip saved, continuing new segment", "✂️ 当前分段已保存，继续录制新分段", "✂️ 目前分段已儲存，繼續錄製新分段"));
        });
    }

    std::string dirLine = std::string(Tr(lang, "Папка: ", "Folder: ", "目录：", "資料夾：")) + WideToUtf8(recDir.wstring());
    canvas_.DrawTextUtf8(dirLine, x + 16.0f, btnY + 40.0f, w - 32.0f, 16.0f, 10.5f, kMuted);

    y += recCardH + 14.0f;

    // --- Card 3: Recent Recordings ---
    float recListH = cachedRecordings_.empty() ? 78.0f : (48.0f + (float)cachedRecordings_.size() * 34.0f + 10.0f);
    canvas_.FillRoundRect(x, y, x + w, y + recListH, 12.0f, kSurface);
    canvas_.StrokeRoundRect(x, y, x + w, y + recListH, 12.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🎬 Последние записи (.mp4)", "🎬 Recent Recordings (.mp4)", "🎬 最近录像 (.mp4)", "🎬 最近錄影 (.mp4)"),
                         x + 16.0f, y + 13.0f, w - 120.0f, 20.0f, 14.0f, kText, true);

    float rfW = 92.0f;
    float rfX = x + w - 16.0f - rfW;
    canvas_.FillRoundRect(rfX, y + 10.0f, rfX + rfW, y + 32.0f, 7.0f, hoveredId_ == "dev_ref_rec" ? kSurfaceHov : kSurface2);
    canvas_.StrokeRoundRect(rfX, y + 10.0f, rfX + rfW, y + 32.0f, 7.0f, 1.0f, kBorder);
    canvas_.DrawTextUtf8(Tr(lang, "🔄 Обновить", "🔄 Refresh", "🔄 刷新", "🔄 重新整理"),
                         rfX, y + 13.5f, rfW, 16.0f, 11.0f, kText2, true, UiCanvas::Align::Center);
    AddHit(rfX, y + 10.0f, rfX + rfW, y + 32.0f, "dev_ref_rec", [this]() {
        cachedRecordings_ = DotaVideoRecorder::ListRecordings(6);
        lastRecordingsRefresh_ = MonotonicSec();
    });

    if (cachedRecordings_.empty()) {
        canvas_.DrawTextUtf8(Tr(lang,
                                "Записей пока нет. Как только Dota 2 откроется с включённым ползунком, здесь появятся .mp4 файлы.",
                                "No recordings yet. Once Dota 2 opens with the toggle enabled, .mp4 clips will appear here.",
                                "暂无录像。开启开关并打开 Dota 2 后，.mp4 录像将显示在这里。",
                                "尚無錄影。開啟開關並開啟 Dota 2 後，.mp4 錄影將顯示在這裡。"),
                             x + 16.0f, y + 44.0f, w - 32.0f, 22.0f, 11.5f, kText2);
    } else {
        float ry = y + 44.0f;
        for (size_t i = 0; i < cachedRecordings_.size(); i++) {
            const auto& entry = cachedRecordings_[i];
            std::string hid = "dev_clip_" + std::to_string(i);
            bool hov = (hoveredId_ == hid);
            bool isLiveClip = (rec.recording && rec.current_file == entry.filename);
            if (hov) canvas_.FillRoundRect(x + 10.0f, ry, x + w - 10.0f, ry + 30.0f, 7.0f, kSurface2);
            canvas_.DrawTextUtf8((isLiveClip ? "🔴 " : "▶ ") + entry.filename,
                                 x + 18.0f, ry + 6.0f, w - 140.0f, 18.0f, 12.0f, isLiveClip ? kRed : kText, isLiveClip, UiCanvas::Align::Left, false, true);
            canvas_.DrawTextUtf8(FormatBytesHuman(entry.size_bytes, lang),
                                 x + w - 118.0f, ry + 6.5f, 100.0f, 18.0f, 11.5f, kText2, false, UiCanvas::Align::Right, false, true);
            auto clipPath = entry.full_path;
            AddHit(x + 10.0f, ry, x + w - 10.0f, ry + 30.0f, hid, [this, clipPath, isLiveClip]() {
                if (isLiveClip) {
                    Lang l = core_.GetLang();
                    ShowToast(Tr(l, "Файл ещё записывается — нажми «Сохранить сегмент» или останови запись",
                                 "Clip is still recording — click Save Segment or stop recording first",
                                 "该文件正在录制中，请先点击「立即保存当前分段」或停止录制",
                                 "該檔案正在錄製中，請先點擊「立即儲存目前分段」或停止錄製"));
                    return;
                }
                OpenShellPath(clipPath);
            });
            ry += 34.0f;
        }
    }

    contentHeight_[TAB_DEV] = (y + recListH) - startY + 24.0f;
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
        if (msg == WM_LBUTTONUP || msg == WM_COMMAND || msg == WM_APP_TRAY) self->ShowToast(e.what(), 6);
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
            RebuildEditFont();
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

        case WM_SETCURSOR: {
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, hoveredId_.empty() ? IDC_ARROW : IDC_HAND));
                return TRUE;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            if (!mouseTracked_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                if (TrackMouseEvent(&tme)) mouseTracked_ = true;
            }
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
            if (foundId != hoveredId_ || foundTip != hoveredTooltip_) {
                hoveredId_ = foundId;
                hoveredTooltip_ = foundTip;
                SetCursor(LoadCursorW(nullptr, hoveredId_.empty() ? IDC_ARROW : IDC_HAND));
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            mouseTracked_ = false;
            if (!hoveredId_.empty() || !hoveredTooltip_.empty()) {
                hoveredId_.clear();
                hoveredTooltip_.clear();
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

        case WM_APP_REFRESH: {
            DrainUi();
            RegisterGlobalHotkey();
            auto visionError = core_.VisionError();
            if (!visionError.empty() && visionError != lastVisionError_) ShowToast("Vision: " + visionError, 10);
            lastVisionError_ = visionError;
            lastMetaRefresh_ = 0.0;
            {
                auto setNow = core_.GetSettings();
                if (edHotkey_ && setNow.hotkey != syncedHotkey_ && GetFocus() != edHotkey_) {
                    SetEditUtf8(edHotkey_, setNow.hotkey);
                    syncedHotkey_ = setNow.hotkey;
                }
                box_overlay_.Update(core_.GetMysteryBoxState(), core_.GetSideshowAssistState(),
                                    core_.GetAdvisorOverlayState(),
                                    setNow.mystery_box_overlay, setNow.advisor_overlay, setNow.LangEnum());
            }
            if (IsWindowVisible(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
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
