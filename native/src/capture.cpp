#include "capture.h"
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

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
    // True whenever the Dota 2 game window exists (even when Alt-Tabbed / minimized).
    return GameWindowRaw(true) != nullptr;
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
            if (de.is_regular_file(ec) && !ec && de.path().extension() == L".jpg")
                files.push_back({de.last_write_time(ec), de.path()});
        }
        if (files.size() > 25) {
            std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.t > b.t; });
            for (size_t i = 25; i < files.size(); i++) std::filesystem::remove(files[i].p, ec);
        }
    }
    return true;
}

// --- Shared DXGI BGRA frame tap (bridges VideoRecorder's sole IDXGIOutputDuplication to 60-120 FPS trackers!) ---

namespace {

struct SharedDxgiHub {
    std::mutex mu;
    std::condition_variable cv;
    bool providerActive = false;
    bool consumerActive = false;
    uint64_t nextConsumerToken = 1;
    uint64_t activeConsumerToken = 0;
    int reqW = 0;
    int reqH = 0;
    bool reqHighRate120 = false;
    RgbaImage latest;
    double latestTs = 0.0;
    uint64_t seq = 0;
};

SharedDxgiHub& DxgiHub() {
    static SharedDxgiHub hub;
    return hub;
}

}  // namespace

void SetSharedDxgiProviderActive(bool active) {
    auto& hub = DxgiHub();
    {
        std::lock_guard<std::mutex> lk(hub.mu);
        hub.providerActive = active;
        if (!active) {
            hub.latest = RgbaImage{};
            hub.latestTs = 0.0;
        }
    }
    hub.cv.notify_all();
}

bool IsSharedDxgiProviderActive() {
    auto& hub = DxgiHub();
    std::lock_guard<std::mutex> lk(hub.mu);
    return hub.providerActive;
}

SharedDxgiTapRequest GetSharedDxgiTapRequest() {
    auto& hub = DxgiHub();
    std::lock_guard<std::mutex> lk(hub.mu);
    SharedDxgiTapRequest r;
    r.active = hub.consumerActive && hub.reqW >= 64 && hub.reqH >= 64;
    r.dst_w = hub.reqW;
    r.dst_h = hub.reqH;
    r.high_rate_120 = hub.reqHighRate120;
    return r;
}

void PublishSharedDxgiBgra(const RgbaImage& img, double timestampSec) {
    if (img.empty()) return;
    auto& hub = DxgiHub();
    {
        std::lock_guard<std::mutex> lk(hub.mu);
        if (!hub.consumerActive) return;
        hub.latest = img;
        hub.latestTs = timestampSec;
        hub.seq++;
    }
    hub.cv.notify_all();
}

uint64_t AcquireSharedDxgiTapConsumer(int dstW, int dstH, bool highRate120) {
    auto& hub = DxgiHub();
    uint64_t token = 0;
    {
        std::lock_guard<std::mutex> lk(hub.mu);
        token = hub.nextConsumerToken++;
        hub.activeConsumerToken = token;
        hub.consumerActive = true;
        hub.reqW = dstW;
        hub.reqH = dstH;
        hub.reqHighRate120 = highRate120;
    }
    hub.cv.notify_all();
    return token;
}

void UpdateSharedDxgiTapConsumer(uint64_t token, int dstW, int dstH, bool highRate120) {
    if (token == 0) return;
    auto& hub = DxgiHub();
    {
        std::lock_guard<std::mutex> lk(hub.mu);
        if (!hub.consumerActive || hub.activeConsumerToken != token) return;
        hub.reqW = dstW;
        hub.reqH = dstH;
        hub.reqHighRate120 = highRate120;
    }
    hub.cv.notify_all();
}

void ReleaseSharedDxgiTapConsumer(uint64_t token) {
    if (token == 0) return;
    auto& hub = DxgiHub();
    {
        std::lock_guard<std::mutex> lk(hub.mu);
        // Never let a late Reset() from a previous BurstBgraCapturer disable a newer consumer's tap!
        if (hub.activeConsumerToken != token) return;
        hub.activeConsumerToken = 0;
        hub.consumerActive = false;
        hub.reqW = 0;
        hub.reqH = 0;
        hub.reqHighRate120 = false;
        hub.latest = RgbaImage{};
        hub.latestTs = 0.0;
    }
    hub.cv.notify_all();
}

void SetSharedDxgiTapConsumer(bool active, int dstW, int dstH, bool highRate120) {
    auto& hub = DxgiHub();
    {
        std::lock_guard<std::mutex> lk(hub.mu);
        if (active) {
            hub.activeConsumerToken = hub.nextConsumerToken++;
            hub.consumerActive = true;
            hub.reqW = dstW;
            hub.reqH = dstH;
            hub.reqHighRate120 = highRate120;
        } else {
            hub.activeConsumerToken = 0;
            hub.consumerActive = false;
            hub.reqW = 0;
            hub.reqH = 0;
            hub.reqHighRate120 = false;
            hub.latest = RgbaImage{};
            hub.latestTs = 0.0;
        }
    }
    hub.cv.notify_all();
}

bool WaitSharedDxgiBgra(RgbaImage& out, uint64_t& inOutSeq, double& outTsSec, int timeoutMs) {
    auto& hub = DxgiHub();
    std::unique_lock<std::mutex> lk(hub.mu);
    auto ready = [&] { return !hub.providerActive || !hub.consumerActive || hub.seq != inOutSeq; };
    if (!ready() && timeoutMs > 0) {
        hub.cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), ready);
    }
    if (!hub.providerActive || !hub.consumerActive || hub.seq == inOutSeq || hub.latest.empty()) {
        return false;
    }
    out = hub.latest;
    outTsSec = hub.latestTs;
    inOutSeq = hub.seq;
    return true;
}

// --- BurstBgraCapturer (shared 60-120 FPS DXGI/GDI capturer for Mystery Shuffle, Hero Cannonball, Rolling Globe) ---

using Microsoft::WRL::ComPtr;

struct BurstBgraCapturer::Impl {
    ~Impl() { Reset(); }

    bool Init(const RECT& clientRect, int dstW, int dstH, bool highRate120) {
        Reset();
        if (dstW <= 0 || dstH <= 0 || !ValidImageSize((uint32_t)dstW, (uint32_t)dstH)) return false;
        dstW_ = dstW;
        dstH_ = dstH;
        highRate120_ = highRate120;
        if (IsSharedDxgiProviderActive()) {
            useSharedTap_ = true;
            tapSeq_ = 0;
            tapToken_ = AcquireSharedDxgiTapConsumer(dstW, dstH, highRate120);
            return true;
        }
        if (InitDxgi(clientRect, dstW, dstH)) {
            useDxgi_ = true;
            return true;
        }
        ResetDxgi();
        useDxgi_ = false;
        // Re-check in case VideoRecorder initialized DXGI concurrently right as InitDxgi raced it
        if (IsSharedDxgiProviderActive()) {
            useSharedTap_ = true;
            tapSeq_ = 0;
            tapToken_ = AcquireSharedDxgiTapConsumer(dstW, dstH, highRate120);
            return true;
        }
        return InitGdi(dstW, dstH);
    }

    void SetHighRate(bool highRate120) {
        if (highRate120_ == highRate120) return;
        highRate120_ = highRate120;
        if (useSharedTap_) {
            UpdateSharedDxgiTapConsumer(tapToken_, dstW_, dstH_, highRate120_);
        }
    }

    const char* BackendName() const {
        if (useSharedTap_) return "shared_dxgi";
        if (useDxgi_) return "dxgi";
        return "gdi";
    }

    bool Grab(const RECT& clientRect, RgbaImage& out) {
        if (useSharedTap_) {
            if (!IsSharedDxgiProviderActive()) {
                // Provider stopped recording -> seamlessly switch to Direct DXGI or GDI!
                ReleaseSharedDxgiTapConsumer(tapToken_);
                tapToken_ = 0;
                useSharedTap_ = false;
                if (InitDxgi(clientRect, dstW_, dstH_)) {
                    useDxgi_ = true;
                } else {
                    ResetDxgi();
                    if (!InitGdi(dstW_, dstH_)) return false;
                }
            } else {
                double ts = 0.0;
                if (WaitSharedDxgiBgra(out, tapSeq_, ts, 20)) return true;
                return !out.empty();
            }
        }
        if (useDxgi_) {
            double ts = 0.0;
            bool isNew = false;
            if (GrabDxgi(clientRect, out, ts, 0, true, isNew)) return true;
            ResetDxgi();
            useDxgi_ = false;
            if (IsSharedDxgiProviderActive()) {
                useSharedTap_ = true;
                tapSeq_ = 0;
                tapToken_ = AcquireSharedDxgiTapConsumer(dstW_, dstH_, highRate120_);
                return WaitSharedDxgiBgra(out, tapSeq_, ts, 25);
            }
            if (!InitGdi(dstW_, dstH_)) return false;
        }
        return GrabGdi(clientRect, out);
    }

    bool GrabNew(const RECT& clientRect, RgbaImage& out, double& outTsSec, int waitMs) {
        if (useSharedTap_) {
            if (!IsSharedDxgiProviderActive()) {
                ReleaseSharedDxgiTapConsumer(tapToken_);
                tapToken_ = 0;
                useSharedTap_ = false;
                if (InitDxgi(clientRect, dstW_, dstH_)) {
                    useDxgi_ = true;
                } else {
                    ResetDxgi();
                    if (!InitGdi(dstW_, dstH_)) return false;
                }
            } else {
                return WaitSharedDxgiBgra(out, tapSeq_, outTsSec, waitMs);
            }
        }
        if (useDxgi_) {
            bool isNew = false;
            if (GrabDxgi(clientRect, out, outTsSec, (UINT)std::clamp(waitMs, 0, 50), false, isNew)) {
                return isNew;
            }
            // Genuine DXGI error (access lost / monitor change / VideoRecorder took over) -> recover cleanly
            ResetDxgi();
            useDxgi_ = false;
            if (IsSharedDxgiProviderActive()) {
                useSharedTap_ = true;
                tapSeq_ = 0;
                tapToken_ = AcquireSharedDxgiTapConsumer(dstW_, dstH_, highRate120_);
                return WaitSharedDxgiBgra(out, tapSeq_, outTsSec, waitMs);
            }
            if (!InitGdi(dstW_, dstH_)) return false;
        }
        // GDI fallback: if VideoRecorder just started DXGI, promote to shared DXGI tap immediately!
        if (IsSharedDxgiProviderActive()) {
            ResetGdi();
            useSharedTap_ = true;
            tapSeq_ = 0;
            tapToken_ = AcquireSharedDxgiTapConsumer(dstW_, dstH_, highRate120_);
            return WaitSharedDxgiBgra(out, tapSeq_, outTsSec, waitMs);
        }
        if (!GrabGdi(clientRect, out)) return false;
        outTsSec = MonotonicSec();
        return true;
    }

    void Reset() {
        if (useSharedTap_) {
            ReleaseSharedDxgiTapConsumer(tapToken_);
            tapToken_ = 0;
            useSharedTap_ = false;
            tapSeq_ = 0;
        }
        ResetDxgi();
        ResetGdi();
        useDxgi_ = false;
        highRate120_ = false;
    }

    bool InitDxgi(const RECT& clientRect, int dstW, int dstH) {
        HMONITOR targetMon = MonitorFromRect(&clientRect, MONITOR_DEFAULTTONEAREST);
        if (!targetMon) return false;
        ComPtr<IDXGIFactory1> fac;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) return false;

        ComPtr<IDXGIAdapter1> adapter;
        ComPtr<IDXGIOutput> output;
        DXGI_OUTPUT_DESC desc{};
        for (UINT ai = 0; fac->EnumAdapters1(ai, &adapter) != DXGI_ERROR_NOT_FOUND; ai++) {
            ComPtr<IDXGIOutput> o;
            for (UINT oi = 0; adapter->EnumOutputs(oi, &o) != DXGI_ERROR_NOT_FOUND; oi++) {
                DXGI_OUTPUT_DESC d{};
                if (SUCCEEDED(o->GetDesc(&d)) && d.Monitor == targetMon) {
                    output = o;
                    desc = d;
                    break;
                }
                o.Reset();
            }
            if (output) break;
            adapter.Reset();
        }
        if (!adapter || !output) return false;
        // DXGI returns unrotated desktop textures; fall back to GDI cleanly on rotated monitors.
        if (desc.Rotation != DXGI_MODE_ROTATION_IDENTITY) return false;
        monitor_ = targetMon;
        monRect_ = desc.DesktopCoordinates;
        monW_ = (int)(monRect_.right - monRect_.left);
        monH_ = (int)(monRect_.bottom - monRect_.top);
        if (monW_ < 64 || monH_ < 64) return false;

        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                     D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                                     nullptr, 0, D3D11_SDK_VERSION, &dev_, &fl, &ctx_))) return false;
        ComPtr<IDXGIOutput1> out1;
        if (FAILED(output.As(&out1)) || FAILED(out1->DuplicateOutput(dev_.Get(), &dupl_))) return false;
        if (FAILED(dev_.As(&vdev_)) || FAILED(ctx_.As(&vctx_))) return false;

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = (UINT)monW_;
        cd.InputHeight = (UINT)monH_;
        cd.OutputWidth = (UINT)dstW;
        cd.OutputHeight = (UINT)dstH;
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(vdev_->CreateVideoProcessorEnumerator(&cd, &vpenum_))) return false;
        if (FAILED(vdev_->CreateVideoProcessor(vpenum_.Get(), 0, &vp_))) return false;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)monW_;
        td.Height = (UINT)monH_;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev_->CreateTexture2D(&td, nullptr, &deskCopy_))) return false;

        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
        ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        if (FAILED(vdev_->CreateVideoProcessorInputView(deskCopy_.Get(), vpenum_.Get(), &ivd, &inView_))) return false;

        D3D11_TEXTURE2D_DESC od = td;
        od.Width = (UINT)dstW;
        od.Height = (UINT)dstH;
        od.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev_->CreateTexture2D(&od, nullptr, &bgraGpu_))) return false;

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
        ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(vdev_->CreateVideoProcessorOutputView(bgraGpu_.Get(), vpenum_.Get(), &ovd, &outView_))) return false;

        D3D11_TEXTURE2D_DESC sd = od;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev_->CreateTexture2D(&sd, nullptr, &staging_))) return false;

        vctx_->VideoProcessorSetStreamAutoProcessingMode(vp_.Get(), 0, FALSE);
        hasDxgiFrame_ = false;
        return true;
    }

    // Returns true if DXGI session is healthy; outIsNew is true iff a genuinely new desktop frame was acquired.
    bool GrabDxgi(const RECT& clientRect, RgbaImage& out, double& outTsSec, UINT timeoutMs, bool allowStale, bool& outIsNew) {
        outIsNew = false;
        if (!dupl_) return false;
        if (MonitorFromRect(&clientRect, MONITOR_DEFAULTTONEAREST) != monitor_) return false;
        RECT srcRect{
            std::clamp<LONG>(clientRect.left - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.top - monRect_.top, 0, monH_),
            std::clamp<LONG>(clientRect.right - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.bottom - monRect_.top, 0, monH_),
        };
        if (srcRect.right - srcRect.left < 64 || srcRect.bottom - srcRect.top < 64) return false;

        bool copied = false;
        for (int attempt = 0; attempt < 2; ++attempt) {
            DXGI_OUTDUPL_FRAME_INFO fi{};
            ComPtr<IDXGIResource> res;
            UINT wait = hasDxgiFrame_ ? timeoutMs : std::max<UINT>(timeoutMs, 120);
            HRESULT hr = dupl_->AcquireNextFrame(wait, &fi, &res);
            if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
                if (!allowStale) return true;  // Healthy session, just no new frame presented yet
                return hasDxgiFrame_ && !out.empty();
            }
            if (FAILED(hr)) return false;

            // Ignore mouse-cursor-only updates that carry no presented desktop image.
            if (fi.LastPresentTime.QuadPart == 0 && fi.AccumulatedFrames == 0) {
                res.Reset();
                dupl_->ReleaseFrame();
                if (!allowStale) return true;
                if (hasDxgiFrame_ && !out.empty()) return true;
                continue;
            }

            ComPtr<ID3D11Texture2D> tex;
            copied = SUCCEEDED(res.As(&tex));
            if (copied) ctx_->CopyResource(deskCopy_.Get(), tex.Get());
            res.Reset();
            dupl_->ReleaseFrame();
            break;
        }
        if (!copied) return false;

        RECT dstRect{0, 0, dstW_, dstH_};
        vctx_->VideoProcessorSetStreamSourceRect(vp_.Get(), 0, TRUE, &srcRect);
        vctx_->VideoProcessorSetStreamDestRect(vp_.Get(), 0, TRUE, &dstRect);
        vctx_->VideoProcessorSetOutputTargetRect(vp_.Get(), TRUE, &dstRect);
        D3D11_VIDEO_PROCESSOR_STREAM st{};
        st.Enable = TRUE;
        st.pInputSurface = inView_.Get();
        if (FAILED(vctx_->VideoProcessorBlt(vp_.Get(), outView_.Get(), 0, 1, &st))) return false;

        ctx_->CopyResource(staging_.Get(), bgraGpu_.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
        out.w = dstW_;
        out.h = dstH_;
        out.compacted_ultrawide = false;
        out.bgra.resize((size_t)dstW_ * dstH_ * 4);
        const uint8_t* sp = (const uint8_t*)map.pData;
        for (int y = 0; y < dstH_; y++) {
            memcpy(out.bgra.data() + (size_t)y * dstW_ * 4, sp + (size_t)y * map.RowPitch, (size_t)dstW_ * 4);
        }
        ctx_->Unmap(staging_.Get(), 0);
        hasDxgiFrame_ = true;
        outIsNew = true;
        outTsSec = MonotonicSec();
        return true;
    }

    void ResetDxgi() {
        outView_.Reset(); inView_.Reset(); staging_.Reset(); bgraGpu_.Reset(); deskCopy_.Reset();
        vp_.Reset(); vpenum_.Reset(); vctx_.Reset(); vdev_.Reset(); dupl_.Reset(); ctx_.Reset(); dev_.Reset();
        hasDxgiFrame_ = false;
    }

    bool InitGdi(int dstW, int dstH) {
        ResetGdi();
        if (dstW <= 0 || dstH <= 0 || !ValidImageSize((uint32_t)dstW, (uint32_t)dstH)) return false;
        HDC hScr = GetDC(nullptr);
        if (!hScr) return false;
        hMem_ = CreateCompatibleDC(hScr);
        if (!hMem_) { ReleaseDC(nullptr, hScr); return false; }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = dstW;
        bmi.bmiHeader.biHeight = -dstH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        hBmp_ = CreateDIBSection(hScr, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
        ReleaseDC(nullptr, hScr);
        if (!hBmp_ || !bits_) { ResetGdi(); return false; }
        oldObj_ = SelectObject(hMem_, hBmp_);
        SetStretchBltMode(hMem_, HALFTONE);
        SetBrushOrgEx(hMem_, 0, 0, nullptr);
        return true;
    }

    bool GrabGdi(const RECT& clientRect, RgbaImage& out) {
        if (!hMem_ || !bits_) return false;
        int sw = (int)(clientRect.right - clientRect.left);
        int sh = (int)(clientRect.bottom - clientRect.top);
        HDC hScr = GetDC(nullptr);
        if (!hScr) return false;
        BOOL ok = (sw == dstW_ && sh == dstH_)
                      ? BitBlt(hMem_, 0, 0, dstW_, dstH_, hScr, clientRect.left, clientRect.top, SRCCOPY)
                      : StretchBlt(hMem_, 0, 0, dstW_, dstH_, hScr, clientRect.left, clientRect.top, sw, sh, SRCCOPY);
        if (ok) GdiFlush();
        ReleaseDC(nullptr, hScr);
        if (!ok) return false;
        out.w = dstW_;
        out.h = dstH_;
        out.compacted_ultrawide = false;
        out.bgra.resize((size_t)dstW_ * dstH_ * 4);
        memcpy(out.bgra.data(), bits_, out.bgra.size());
        return true;
    }

    void ResetGdi() {
        if (hMem_ && oldObj_) { SelectObject(hMem_, oldObj_); oldObj_ = nullptr; }
        if (hBmp_) { DeleteObject(hBmp_); hBmp_ = nullptr; }
        if (hMem_) { DeleteDC(hMem_); hMem_ = nullptr; }
        bits_ = nullptr;
    }

    bool useSharedTap_ = false;
    bool highRate120_ = false;
    uint64_t tapSeq_ = 0;
    uint64_t tapToken_ = 0;
    bool useDxgi_ = false;
    bool hasDxgiFrame_ = false;
    HMONITOR monitor_ = nullptr;
    int dstW_ = 0, dstH_ = 0;
    int monW_ = 0, monH_ = 0;
    RECT monRect_{};

    ComPtr<ID3D11Device> dev_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGIOutputDuplication> dupl_;
    ComPtr<ID3D11VideoDevice> vdev_;
    ComPtr<ID3D11VideoContext> vctx_;
    ComPtr<ID3D11VideoProcessorEnumerator> vpenum_;
    ComPtr<ID3D11VideoProcessor> vp_;
    ComPtr<ID3D11Texture2D> deskCopy_, bgraGpu_, staging_;
    ComPtr<ID3D11VideoProcessorInputView> inView_;
    ComPtr<ID3D11VideoProcessorOutputView> outView_;

    HDC hMem_ = nullptr;
    HBITMAP hBmp_ = nullptr;
    HGDIOBJ oldObj_ = nullptr;
    void* bits_ = nullptr;
};

BurstBgraCapturer::BurstBgraCapturer() : impl_(std::make_unique<Impl>()) {}
BurstBgraCapturer::~BurstBgraCapturer() = default;
bool BurstBgraCapturer::Init(const RECT& clientRect, int dstW, int dstH, bool highRate120) { return impl_->Init(clientRect, dstW, dstH, highRate120); }
void BurstBgraCapturer::SetHighRate(bool highRate120) { impl_->SetHighRate(highRate120); }
bool BurstBgraCapturer::Grab(const RECT& clientRect, RgbaImage& out) { return impl_->Grab(clientRect, out); }
bool BurstBgraCapturer::GrabNew(const RECT& clientRect, RgbaImage& out, double& outTsSec, int waitMs) { return impl_->GrabNew(clientRect, out, outTsSec, waitMs); }
const char* BurstBgraCapturer::BackendName() const { return impl_->BackendName(); }
void BurstBgraCapturer::Reset() { impl_->Reset(); }

}  // namespace dh
