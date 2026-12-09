#include "capture.h"

#include <algorithm>
#include <cstring>

namespace dh {

bool FindDotaRect(RECT& outRect) {
    HWND hwnd = FindWindowW(L"SDL_app", L"Dota 2");
    if (!hwnd) hwnd = FindWindowW(nullptr, L"Dota 2");
    if (!hwnd || IsIconic(hwnd) || !IsWindowVisible(hwnd)) return false;
    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return false;
    if (rc.right - rc.left < 320 || rc.bottom - rc.top < 240) return false;
    outRect = rc;
    return true;
}

bool IsDotaRunning() {
    RECT rc{};
    return FindDotaRect(rc);
}

static bool GrabDesktopRect(int left, int top, int width, int height, RgbaImage& out) {
    if (width < 32 || height < 32) return false;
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
        if (BitBlt(hMem, 0, 0, width, height, hScreen, left, top, SRCCOPY)) {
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
    if (!GrabDesktopRect(l, t, r - l, b - t, raw)) return false;
    outImg = smartCrop ? CompactUltrawideDota(raw) : std::move(raw);
    return !outImg.empty();
}

bool CaptureScreen(const std::string& mode, bool smartCrop, CaptureFrame& out) {
    if (mode == "auto" || mode == "dota") {
        if (CaptureDotaFrame(out.img, smartCrop)) {
            out.source = "dota2_window";
            return true;
        }
    }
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
    RgbaImage scaled = img;
    if (img.w > maxW) {
        int nh = std::max(1, (int)std::lround((double)img.h * maxW / img.w));
        scaled = ResizeBgra(img, maxW, nh);
    }
    if (!EncodeJpegMemory(scaled, quality, outJpeg)) return false;
    if (!scanId.empty()) {
        auto dir = ScansDir();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        WriteFileBytes(dir / (scanId + ".jpg"), outJpeg.data(), outJpeg.size());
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
