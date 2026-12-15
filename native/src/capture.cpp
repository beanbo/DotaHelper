#include "capture.h"
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace dh {

static std::atomic<HWND> g_ignoredOverlayHwnd{nullptr};

void SetIgnoredOverlayWindow(HWND hwnd) {
    g_ignoredOverlayHwnd.store(hwnd, std::memory_order_release);
}

static HWND GameWindowRaw(bool allowIconic) {
    HWND hwnd = FindWindowW(L"SDL_app", L"Dota 2");
    if (!hwnd) hwnd = FindWindowW(nullptr, L"Dota 2");
    if (!hwnd || !IsWindowVisible(hwnd)) return nullptr;
    if (!allowIconic && IsIconic(hwnd)) return nullptr;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return nullptr;
    wchar_t file[32768]{};
    DWORD size = (DWORD)std::size(file);
    bool found = QueryFullProcessImageNameW(process, 0, file, &size) && _wcsicmp(std::filesystem::path(file).filename().c_str(), L"dota2.exe") == 0;
    CloseHandle(process);
    return found ? hwnd : nullptr;
}

static HWND GameWindow() {
    return GameWindowRaw(false);
}

static bool IsAreaUnobscuredAbove(HWND game, const RECT& area) {
    HWND ignored = g_ignoredOverlayHwnd.load(std::memory_order_acquire);
    for (HWND w = GetWindow(game, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV)) {
        if (ignored && w == ignored) continue;
        RECT bounds{}, overlap{};
        if (!IsWindowVisible(w) || IsIconic(w)) continue;
        DWORD cloaked = 0;
        DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) continue;
        if (!GetWindowRect(w, &bounds)) continue;
        if (bounds.right - bounds.left <= 1 || bounds.bottom - bounds.top <= 1) continue;
        LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if (ex & WS_EX_LAYERED) {
            BYTE alpha = 255;
            DWORD flags = 0;
            if (GetLayeredWindowAttributes(w, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0) continue;
        }
        if (IntersectRect(&overlap, &area, &bounds)) return false;
    }
    return true;
}

bool InspectDotaWindow(DotaWindowInfo& out) {
    out = {};
    HWND hwnd = GameWindowRaw(true);
    if (!hwnd) return false;
    out.hwnd = hwnd;
    out.iconic = IsIconic(hwnd) != FALSE;
    out.foreground = (GetForegroundWindow() == hwnd);
    if (out.iconic) return true;

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return true;
    MapWindowPoints(hwnd, nullptr, (POINT*)&rc, 2);

    int vLeft = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vRight = vLeft + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vBottom = vTop + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    RECT area{
        std::max<int>(vLeft, rc.left),
        std::max<int>(vTop, rc.top),
        std::min<int>(vRight, rc.right),
        std::min<int>(vBottom, rc.bottom),
    };
    if (area.right - area.left < 320 || area.bottom - area.top < 240) return true;

    out.client_rect = area;
    out.unobscured = IsAreaUnobscuredAbove(hwnd, area);
    return true;
}

bool FindDotaRect(RECT& outRect) {
    HWND hwnd = GameWindow();
    if (!hwnd) return false;
    RECT rc{};
    if (GetForegroundWindow() != hwnd || !GetClientRect(hwnd, &rc)) return false;
    MapWindowPoints(hwnd, nullptr, (POINT*)&rc, 2);
    if (rc.right - rc.left < 320 || rc.bottom - rc.top < 240) return false;
    outRect = rc;
    return true;
}

bool IsDotaRunning() {
    RECT rc{};
    return FindDotaRect(rc);
}

static bool GrabDesktopRect(int left, int top, int width, int height, RgbaImage& out, HWND window = nullptr) {
    if (width < 32 || height < 32 || !ValidImageSize(width, height)) return false;
    HDC hScreen = GetDC(nullptr);
    if (!hScreen) return false;
    HDC hMem = CreateCompatibleDC(hScreen);
    if (!hMem) { ReleaseDC(nullptr, hScreen); return false; }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;  // top-down BGRA DIB!
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (hBmp && bits) {
        HGDIOBJ old = SelectObject(hMem, hBmp);
        if (window ? PrintWindow(window, hMem, PW_CLIENTONLY | 2) : BitBlt(hMem, 0, 0, width, height, hScreen, left, top, SRCCOPY)) {
            GdiFlush();
            out.w = width;
            out.h = height;
            size_t bytes = (size_t)width * height * 4;
            out.bgra.resize(bytes);
            memcpy(out.bgra.data(), bits, bytes);
            ok = true;
        }
        SelectObject(hMem, old);
        DeleteObject(hBmp);
    }
    DeleteDC(hMem);
    ReleaseDC(nullptr, hScreen);
    return ok;
}

RgbaImage CompactUltrawideDota(const RgbaImage& src) {
    if (src.empty() || src.compacted_ultrawide) return src;
    float aspect = (float)src.w / (float)std::max(1, src.h);
    if (aspect < 1.95f) return src;

    int cLeft = (int)(src.w * 0.19f);
    int cRight = (int)(src.w * 0.87f);
    int cw = std::max(1, cRight - cLeft);
    int ch = src.h;

    RgbaImage out;
    out.w = cw;
    out.h = ch;
    out.compacted_ultrawide = true;
    out.bgra.resize((size_t)cw * ch * 4);

    auto blit = [&](int sx, int sy, int dx, int dy, int bw, int bh) {
        bw = std::min({bw, src.w - sx, out.w - dx});
        bh = std::min({bh, src.h - sy, out.h - dy});
        if (bw <= 0 || bh <= 0) return;
        for (int y = 0; y < bh; y++) {
            memcpy(out.bgra.data() + ((size_t)(dy + y) * out.w + dx) * 4,
                   src.bgra.data() + ((size_t)(sy + y) * src.w + sx) * 4,
                   (size_t)bw * 4);
        }
    };

    // Center safe frame
    blit(cLeft, 0, 0, 0, cw, ch);

    // Top-left HUD strip (hero portraits + lives + active tarot)
    int tlW = std::min((int)(src.w * 0.20f), (int)(cw * 0.32f));
    int tlH = (int)(src.h * 0.095f);
    blit(0, 0, 0, 0, tlW, tlH);

    // Bottom-right HUD strip (owned souvenirs + gold)
    int brX0 = (int)(src.w * 0.815f);
    int brY0 = (int)(src.h * 0.875f);
    int brW = src.w - brX0;
    int brH = src.h - brY0;
    if (brW < cw) blit(brX0, brY0, cw - brW, ch - brH, brW, brH);

    return out;
}

bool CaptureDotaFrame(RgbaImage& outImg, bool smartCrop) {
    RECT rc{};
    if (!FindDotaRect(rc)) return false;
    int vLeft = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vRight = vLeft + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vBottom = vTop + GetSystemMetrics(SM_CYVIRTUALSCREEN);

    int l = std::max<int>(vLeft, rc.left);
    int t = std::max<int>(vTop, rc.top);
    int r = std::min<int>(vRight, rc.right);
    int b = std::min<int>(vBottom, rc.bottom);
    if (r - l < 320 || b - t < 240) return false;

    RgbaImage raw;
    HWND game = GameWindow();
    RECT area{l, t, r, b};
    auto unobscured = [&] {
        return game && GetForegroundWindow() == game && IsAreaUnobscuredAbove(game, area);
    };
    if (!unobscured() || !GrabDesktopRect(l, t, r - l, b - t, raw) || !unobscured()) return false;
    outImg = smartCrop ? CompactUltrawideDota(raw) : std::move(raw);
    return !outImg.empty();
}

bool CaptureScreen(const std::string& mode, bool smartCrop, CaptureFrame& out) {
    if (mode == "auto" || mode == "dota") {
        HWND game = GameWindow();
        RECT rc{};
        if (!game || !GetClientRect(game, &rc)) return false;
        RgbaImage image;
        if (!GrabDesktopRect(0, 0, rc.right, rc.bottom, image, game)) return false;
        bool visible = false;
        for (size_t p = 0; p + 3 < image.bgra.size(); p += 4 * 127)
            if (std::max({image.bgra[p], image.bgra[p + 1], image.bgra[p + 2]}) > 24) {
                visible = true;
                break;
            }
        if (!visible) return false;
        out.source = "dota2_window";
        out.img = smartCrop ? CompactUltrawideDota(image) : std::move(image);
        return true;
    }
    if (mode != "monitor" && mode != "primary_monitor") return false;
    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);
    RgbaImage raw;
    if (!GrabDesktopRect(0, 0, w, h, raw)) return false;
    out.img = smartCrop ? CompactUltrawideDota(raw) : std::move(raw);
    out.source = "primary_monitor";
    return !out.img.empty();
}

bool SaveScanJpeg(const RgbaImage& img, const std::string& scanId, std::vector<uint8_t>& outJpeg, int maxW, int quality) {
    if (img.empty()) return false;
    RgbaImage scaled;
    if (img.w > maxW) {
        int nh = std::max(1, (int)std::lround((double)img.h * maxW / img.w));
        scaled = ResizeBgra(img, maxW, nh);
    }
    if (!EncodeJpegMemory(scaled.empty() ? img : scaled, quality, outJpeg)) return false;
    if (!scanId.empty()) {
        auto dir = ScansDir();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (!WriteFileBytes(dir / (scanId + ".jpg"), outJpeg.data(), outJpeg.size())) return false;
        // Prune old scans > 25
        struct Entry { std::filesystem::file_time_type t; std::filesystem::path p; };
        std::vector<Entry> files;
        for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
            if (de.is_regular_file() && de.path().extension() == L".jpg")
                files.push_back({de.last_write_time(ec), de.path()});
        }
        if (files.size() > 25) {
            std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.t > b.t; });
            for (size_t i = 25; i < files.size(); i++) std::filesystem::remove(files[i].p, ec);
        }
    }
    return true;
}

}  // namespace dh
