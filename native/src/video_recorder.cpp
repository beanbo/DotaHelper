#include "video_recorder.h"
#include "capture.h"

#include <strmif.h>
#include <codecapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dh {

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kTargetFps = 60;
constexpr double kFrameIntervalSec = 1.0 / (double)kTargetFps;
constexpr int64_t kFrameDur100ns = 10000000 / kTargetFps;  // 166666 (16.667 ms)
constexpr double kMaxSegmentSec = 1200.0;                   // 20-minute safe segments
constexpr double kObscuredFinalizeSec = 45.0;               // finalize if Alt-Tabbed/minimized > 45s
constexpr double kDotaGoneFinalizeSec = 1.5;                // finalize promptly when Dota closes
constexpr uint64_t kMinFreeDiskBytes = 2ull * 1024 * 1024 * 1024;   // stop safely if < 2 GiB free
constexpr uint64_t kMaxRecordingsBytes = 10ull * 1024 * 1024 * 1024; // auto-prune oldest clips above 10 GiB

void PruneOldRecordings(const std::filesystem::path& dir, uint64_t maxBytes) {
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return;
    struct Clip {
        std::filesystem::file_time_type mtime;
        std::filesystem::path path;
        uint64_t size = 0;
    };
    std::vector<Clip> clips;
    uint64_t total = 0;
    for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
        if (!de.is_regular_file(ec) || de.path().extension() != L".mp4") continue;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        uint64_t sz = 0;
        if (GetFileAttributesExW(de.path().c_str(), GetFileExInfoStandard, &fad)) {
            ULARGE_INTEGER u{};
            u.LowPart = fad.nFileSizeLow;
            u.HighPart = fad.nFileSizeHigh;
            sz = u.QuadPart;
        }
        clips.push_back({de.last_write_time(ec), de.path(), sz});
        total += sz;
    }
    if (total <= maxBytes || clips.size() <= 2) return;
    std::sort(clips.begin(), clips.end(), [](const Clip& a, const Clip& b) { return a.mtime < b.mtime; });
    for (size_t i = 0; i + 2 < clips.size() && total > maxBytes; i++) {
        if (std::filesystem::remove(clips[i].path, ec)) {
            total = (total > clips[i].size) ? (total - clips[i].size) : 0;
            LogInfo("Pruned old dev recording to stay within 10 GB quota: " + WideToUtf8(clips[i].path.filename().wstring()));
        }
    }
}

std::string FormatHr(const char* step, HRESULT hr) {
    char buf[96];
    snprintf(buf, sizeof(buf), "%s (0x%08lX)", step, (unsigned long)hr);
    return buf;
}

bool HasEnoughDiskSpace(const std::filesystem::path& dir, uint64_t& outFreeBytes) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    ULARGE_INTEGER avail{};
    if (!GetDiskFreeSpaceExW(dir.c_str(), &avail, nullptr, nullptr)) {
        outFreeBytes = 0;
        return true;  // don't falsely block if volume query is denied
    }
    outFreeBytes = avail.QuadPart;
    return outFreeBytes >= kMinFreeDiskBytes;
}

std::filesystem::path NextRecordingPath(const std::filesystem::path& dir) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char base[64];
    snprintf(base, sizeof(base), "dota_%04u%02u%02u_%02u%02u%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::filesystem::path p = dir / (std::string(base) + ".mp4");
    std::error_code ec;
    for (int idx = 2; std::filesystem::exists(p, ec) && !ec && idx < 100; idx++) {
        p = dir / (std::string(base) + "_" + std::to_string(idx) + ".mp4");
    }
    return p;
}

uint64_t QueryFileSizeSafe(const std::filesystem::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    ULARGE_INTEGER sz{};
    sz.LowPart = fad.nFileSizeLow;
    sz.HighPart = fad.nFileSizeHigh;
    return sz.QuadPart;
}

class HighResSleeper {
public:
    HighResSleeper() {
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    ~HighResSleeper() {
        if (timer_) CloseHandle(timer_);
    }
    void SleepSec(double sec) const {
        if (sec <= 0.0004) return;
        if (timer_) {
            LARGE_INTEGER due{};
            due.QuadPart = -(LONGLONG)(sec * 10000000.0);
            if (due.QuadPart < 0 && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer_, INFINITE);
                return;
            }
        }
        DWORD ms = (DWORD)std::max(1.0, std::floor(sec * 1000.0));
        Sleep(ms);
    }

private:
    HANDLE timer_ = nullptr;
};

enum class GrabResult { Ok, Timeout, AccessLost, ReinitNeeded, Failed };

// Primary capture backend: GPU DXGI Desktop Duplication + D3D11 VideoProcessor (crop + scale + BT.709 BGRA->NV12 on GPU!)
class DxgiCapturer {
public:
    bool Init(const RECT& clientRect, int dstW, int dstH) {
        Reset();
        struct FailReset {
            DxgiCapturer* self;
            bool ok = false;
            ~FailReset() { if (!ok) self->Reset(); }
        } guard{this};
        if (dstW < 64 || dstH < 64) return false;
        HMONITOR targetMon = MonitorFromRect(&clientRect, MONITOR_DEFAULTTONEAREST);
        if (!targetMon) return false;

        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;

        ComPtr<IDXGIAdapter1> chosenAdapter;
        ComPtr<IDXGIOutput> chosenOutput;
        DXGI_OUTPUT_DESC chosenDesc{};
        for (UINT ai = 0; factory->EnumAdapters1(ai, &chosenAdapter) != DXGI_ERROR_NOT_FOUND; ai++) {
            ComPtr<IDXGIOutput> out;
            for (UINT oi = 0; chosenAdapter->EnumOutputs(oi, &out) != DXGI_ERROR_NOT_FOUND; oi++) {
                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(out->GetDesc(&desc)) && desc.Monitor == targetMon) {
                    chosenOutput = out;
                    chosenDesc = desc;
                    break;
                }
                out.Reset();
            }
            if (chosenOutput) break;
            chosenAdapter.Reset();
        }
        if (!chosenAdapter || !chosenOutput) return false;
        // DXGI returns unrotated textures; fall back cleanly to GDI on rotated monitors.
        if (chosenDesc.Rotation != DXGI_MODE_ROTATION_IDENTITY) return false;

        monRect_ = chosenDesc.DesktopCoordinates;
        monW_ = (int)(monRect_.right - monRect_.left);
        monH_ = (int)(monRect_.bottom - monRect_.top);
        if (monW_ < 64 || monH_ < 64) return false;

        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        HRESULT hr = D3D11CreateDevice(chosenAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags,
                                       nullptr, 0, D3D11_SDK_VERSION, &device_, &fl, &ctx_);
        if (FAILED(hr)) {
            flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
            hr = D3D11CreateDevice(chosenAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags,
                                   nullptr, 0, D3D11_SDK_VERSION, &device_, &fl, &ctx_);
            if (FAILED(hr)) return false;
        }

        ComPtr<IDXGIOutput1> out1;
        if (FAILED(chosenOutput.As(&out1))) return false;
        if (FAILED(out1->DuplicateOutput(device_.Get(), &dupl_))) return false;

        // GPU crop + scale + BGRA -> NV12 via D3D11 VideoProcessor
        if (FAILED(device_.As(&videoDev_)) || FAILED(ctx_.As(&videoCtx_))) return false;

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cdesc{};
        cdesc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cdesc.InputWidth = (UINT)monW_;
        cdesc.InputHeight = (UINT)monH_;
        cdesc.OutputWidth = (UINT)dstW;
        cdesc.OutputHeight = (UINT)dstH;
        cdesc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(videoDev_->CreateVideoProcessorEnumerator(&cdesc, &vpEnum_))) return false;

        UINT nv12Support = 0;
        if (FAILED(vpEnum_->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &nv12Support)) ||
            !(nv12Support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) {
            return false;
        }
        if (FAILED(videoDev_->CreateVideoProcessor(vpEnum_.Get(), 0, &vp_))) return false;

        // Input texture (copy of desktop frame so we can release DXGI lock immediately!)
        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)monW_;
        td.Height = (UINT)monH_;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &desktopCopy_))) return false;

        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
        ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        ivd.Texture2D.MipSlice = 0;
        if (FAILED(videoDev_->CreateVideoProcessorInputView(desktopCopy_.Get(), vpEnum_.Get(), &ivd, &inView_)))
            return false;

        // Output NV12 GPU texture + staging texture for fast 1.38MB readback
        D3D11_TEXTURE2D_DESC od{};
        od.Width = (UINT)dstW;
        od.Height = (UINT)dstH;
        od.MipLevels = 1;
        od.ArraySize = 1;
        od.Format = DXGI_FORMAT_NV12;
        od.SampleDesc.Count = 1;
        od.Usage = D3D11_USAGE_DEFAULT;
        od.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device_->CreateTexture2D(&od, nullptr, &nv12Gpu_))) return false;

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
        ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ovd.Texture2D.MipSlice = 0;
        if (FAILED(videoDev_->CreateVideoProcessorOutputView(nv12Gpu_.Get(), vpEnum_.Get(), &ovd, &outView_)))
            return false;

        D3D11_TEXTURE2D_DESC sd = od;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device_->CreateTexture2D(&sd, nullptr, &nv12Staging_))) return false;

        // Configure BT.709 color space (full-range RGB input -> studio BT.709 NV12 output)
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE inCs{};
        inCs.Usage = 0;
        inCs.RGB_Range = 0;       // full 0..255
        inCs.YCbCr_Matrix = 1;    // BT.709
        inCs.Nominal_Range = 2;   // 0..255
        videoCtx_->VideoProcessorSetStreamColorSpace(vp_.Get(), 0, &inCs);

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE outCs{};
        outCs.Usage = 0;
        outCs.RGB_Range = 1;      // studio 16..235
        outCs.YCbCr_Matrix = 1;   // BT.709
        outCs.Nominal_Range = 1;  // 16..235
        videoCtx_->VideoProcessorSetOutputColorSpace(vp_.Get(), &outCs);
        videoCtx_->VideoProcessorSetStreamAutoProcessingMode(vp_.Get(), 0, FALSE);

        monitor_ = targetMon;
        dstW_ = dstW;
        dstH_ = dstH;
        hasFrame_ = false;
        guard.ok = true;
        SetSharedDxgiProviderActive(true);
        return true;
    }

    ~DxgiCapturer() { Reset(); }

    void InvalidateFrame() {
        hasFrame_ = false;
        lastSrc_ = {};
        if (dupl_) {
            // Drain any stale OS mailbox frame (e.g. from Alt-Tab / Start Menu) without copying it.
            for (int i = 0; i < 4; ++i) {
                DXGI_OUTDUPL_FRAME_INFO fi{};
                ComPtr<IDXGIResource> res;
                HRESULT hr = dupl_->AcquireNextFrame(0, &fi, &res);
                if (FAILED(hr)) break;
                res.Reset();
                dupl_->ReleaseFrame();
            }
        }
    }

    GrabResult GrabNv12(const RECT& clientRect, std::vector<uint8_t>& nv12Buf) {
        if (!dupl_) return GrabResult::Failed;
        HMONITOR curMon = MonitorFromRect(&clientRect, MONITOR_DEFAULTTONEAREST);
        if (curMon != monitor_) return GrabResult::ReinitNeeded;

        RECT srcRect{
            std::clamp<LONG>(clientRect.left - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.top - monRect_.top, 0, monH_),
            std::clamp<LONG>(clientRect.right - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.bottom - monRect_.top, 0, monH_),
        };
        if (srcRect.right - srcRect.left < 64 || srcRect.bottom - srcRect.top < 64) {
            return GrabResult::ReinitNeeded;
        }

        auto reuseStatic = [&]() -> GrabResult {
            if (hasFrame_ && nv12Buf.size() == (size_t)dstW_ * dstH_ * 3 / 2) {
                if (srcRect.left == lastSrc_.left && srcRect.top == lastSrc_.top &&
                    srcRect.right == lastSrc_.right && srcRect.bottom == lastSrc_.bottom) {
                    return GrabResult::Ok;
                }
                // Window moved while screen was static: re-blit from cached desktopCopy_ and update lastSrc_.
                if (!BlitDesktopToNv12(srcRect, nv12Buf)) return GrabResult::Failed;
                lastSrc_ = srcRect;
                return GrabResult::Ok;
            }
            return GrabResult::Timeout;
        };

        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        UINT timeoutMs = hasFrame_ ? 0 : 120;
        HRESULT hr = dupl_->AcquireNextFrame(timeoutMs, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            return reuseStatic();
        }
        if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            return GrabResult::AccessLost;
        }
        if (FAILED(hr)) return GrabResult::Failed;

        // Ignore mouse-cursor-only packets that carry no presented desktop image.
        if (fi.LastPresentTime.QuadPart == 0 && fi.AccumulatedFrames == 0) {
            res.Reset();
            dupl_->ReleaseFrame();
            return reuseStatic();
        }

        ComPtr<ID3D11Texture2D> frameTex;
        bool copied = false;
        if (SUCCEEDED(res.As(&frameTex))) {
            ctx_->CopyResource(desktopCopy_.Get(), frameTex.Get());
            copied = true;
        }
        res.Reset();
        dupl_->ReleaseFrame();
        if (!copied) return GrabResult::Failed;

        if (!BlitDesktopToNv12(srcRect, nv12Buf)) return GrabResult::Failed;
        lastSrc_ = srcRect;
        hasFrame_ = true;
        PublishTapIfRequested(srcRect);
        return GrabResult::Ok;
    }

    // Event-driven high-FPS tap pump during MysteryBox 120 FPS bursts (between 60 FPS MP4 writes).
    // Acquires any newly presented frame immediately and pushes GPU-scaled BGRA to the shared tap!
    void PumpSharedTap(const RECT& clientRect, UINT timeoutMs) {
        if (!dupl_) return;
        auto req = GetSharedDxgiTapRequest();
        if (!req.active) {
            ResetTap();
            return;
        }
        if (MonitorFromRect(&clientRect, MONITOR_DEFAULTTONEAREST) != monitor_) return;
        RECT srcRect{
            std::clamp<LONG>(clientRect.left - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.top - monRect_.top, 0, monH_),
            std::clamp<LONG>(clientRect.right - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.bottom - monRect_.top, 0, monH_),
        };
        if (srcRect.right - srcRect.left < 64 || srcRect.bottom - srcRect.top < 64) return;

        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl_->AcquireNextFrame(timeoutMs, &fi, &res);
        if (FAILED(hr)) return;
        if (fi.LastPresentTime.QuadPart == 0 && fi.AccumulatedFrames == 0) {
            res.Reset();
            dupl_->ReleaseFrame();
            return;
        }
        ComPtr<ID3D11Texture2D> frameTex;
        bool copied = SUCCEEDED(res.As(&frameTex));
        if (copied) ctx_->CopyResource(desktopCopy_.Get(), frameTex.Get());
        res.Reset();
        dupl_->ReleaseFrame();
        if (!copied) return;

        lastSrc_ = srcRect;
        hasFrame_ = true;
        PublishTapIfRequested(srcRect);
    }

    void Reset() {
        SetSharedDxgiProviderActive(false);
        ResetTap();
        outView_.Reset();
        inView_.Reset();
        nv12Staging_.Reset();
        nv12Gpu_.Reset();
        desktopCopy_.Reset();
        vp_.Reset();
        vpEnum_.Reset();
        videoCtx_.Reset();
        videoDev_.Reset();
        dupl_.Reset();
        ctx_.Reset();
        device_.Reset();
        monitor_ = nullptr;
        hasFrame_ = false;
    }

private:
    void ResetTap() {
        tapOutView_.Reset();
        tapInView_.Reset();
        tapStaging_.Reset();
        tapBgraGpu_.Reset();
        tapVp_.Reset();
        tapVpEnum_.Reset();
        tapW_ = 0;
        tapH_ = 0;
    }

    bool EnsureTap(int w, int h) {
        if (tapW_ == w && tapH_ == h && tapVp_ && tapOutView_ && tapStaging_) return true;
        ResetTap();
        if (!device_ || !videoDev_ || !desktopCopy_ || w < 64 || h < 64) return false;
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = (UINT)monW_;
        cd.InputHeight = (UINT)monH_;
        cd.OutputWidth = (UINT)w;
        cd.OutputHeight = (UINT)h;
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(videoDev_->CreateVideoProcessorEnumerator(&cd, &tapVpEnum_))) { ResetTap(); return false; }
        if (FAILED(videoDev_->CreateVideoProcessor(tapVpEnum_.Get(), 0, &tapVp_))) { ResetTap(); return false; }

        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
        ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        if (FAILED(videoDev_->CreateVideoProcessorInputView(desktopCopy_.Get(), tapVpEnum_.Get(), &ivd, &tapInView_))) {
            ResetTap();
            return false;
        }
        D3D11_TEXTURE2D_DESC od{};
        od.Width = (UINT)w;
        od.Height = (UINT)h;
        od.MipLevels = 1;
        od.ArraySize = 1;
        od.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        od.SampleDesc.Count = 1;
        od.Usage = D3D11_USAGE_DEFAULT;
        od.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device_->CreateTexture2D(&od, nullptr, &tapBgraGpu_))) { ResetTap(); return false; }

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
        ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(videoDev_->CreateVideoProcessorOutputView(tapBgraGpu_.Get(), tapVpEnum_.Get(), &ovd, &tapOutView_))) {
            ResetTap();
            return false;
        }
        D3D11_TEXTURE2D_DESC sd = od;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device_->CreateTexture2D(&sd, nullptr, &tapStaging_))) { ResetTap(); return false; }

        videoCtx_->VideoProcessorSetStreamAutoProcessingMode(tapVp_.Get(), 0, FALSE);
        tapW_ = w;
        tapH_ = h;
        return true;
    }

    void PublishTapIfRequested(const RECT& srcRect) {
        auto req = GetSharedDxgiTapRequest();
        if (!req.active) {
            if (tapVp_) ResetTap();
            return;
        }
        if (!EnsureTap(req.dst_w, req.dst_h)) return;
        RECT dstRect{0, 0, tapW_, tapH_};
        videoCtx_->VideoProcessorSetStreamSourceRect(tapVp_.Get(), 0, TRUE, &srcRect);
        videoCtx_->VideoProcessorSetStreamDestRect(tapVp_.Get(), 0, TRUE, &dstRect);
        videoCtx_->VideoProcessorSetOutputTargetRect(tapVp_.Get(), TRUE, &dstRect);
        D3D11_VIDEO_PROCESSOR_STREAM st{};
        st.Enable = TRUE;
        st.pInputSurface = tapInView_.Get();
        if (FAILED(videoCtx_->VideoProcessorBlt(tapVp_.Get(), tapOutView_.Get(), 0, 1, &st))) return;

        ctx_->CopyResource(tapStaging_.Get(), tapBgraGpu_.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx_->Map(tapStaging_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return;
        tapImg_.w = tapW_;
        tapImg_.h = tapH_;
        tapImg_.compacted_ultrawide = false;
        tapImg_.bgra.resize((size_t)tapW_ * tapH_ * 4);
        const uint8_t* sp = (const uint8_t*)mapped.pData;
        for (int y = 0; y < tapH_; y++) {
            memcpy(tapImg_.bgra.data() + (size_t)y * tapW_ * 4, sp + (size_t)y * mapped.RowPitch, (size_t)tapW_ * 4);
        }
        ctx_->Unmap(tapStaging_.Get(), 0);
        PublishSharedDxgiBgra(tapImg_, MonotonicSec());
    }
    bool BlitDesktopToNv12(const RECT& srcRect, std::vector<uint8_t>& nv12Buf) {
        RECT dstRect{0, 0, dstW_, dstH_};
        videoCtx_->VideoProcessorSetStreamSourceRect(vp_.Get(), 0, TRUE, &srcRect);
        videoCtx_->VideoProcessorSetStreamDestRect(vp_.Get(), 0, TRUE, &dstRect);
        videoCtx_->VideoProcessorSetOutputTargetRect(vp_.Get(), TRUE, &dstRect);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = inView_.Get();
        if (FAILED(videoCtx_->VideoProcessorBlt(vp_.Get(), outView_.Get(), 0, 1, &stream))) return false;

        ctx_->CopyResource(nv12Staging_.Get(), nv12Gpu_.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx_->Map(nv12Staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;

        nv12Buf.resize((size_t)dstW_ * dstH_ * 3 / 2);
        const uint8_t* srcY = (const uint8_t*)mapped.pData;
        uint8_t* dstY = nv12Buf.data();
        for (int y = 0; y < dstH_; y++) {
            memcpy(dstY + (size_t)y * dstW_, srcY + (size_t)y * mapped.RowPitch, (size_t)dstW_);
        }
        const uint8_t* srcUV = srcY + (size_t)dstH_ * mapped.RowPitch;
        uint8_t* dstUV = dstY + (size_t)dstW_ * dstH_;
        for (int y = 0; y < dstH_ / 2; y++) {
            memcpy(dstUV + (size_t)y * dstW_, srcUV + (size_t)y * mapped.RowPitch, (size_t)dstW_);
        }
        ctx_->Unmap(nv12Staging_.Get(), 0);
        return true;
    }

    HMONITOR monitor_ = nullptr;
    RECT monRect_{};
    RECT lastSrc_{};
    int monW_ = 0, monH_ = 0;
    int dstW_ = 0, dstH_ = 0;
    bool hasFrame_ = false;

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGIOutputDuplication> dupl_;
    ComPtr<ID3D11VideoDevice> videoDev_;
    ComPtr<ID3D11VideoContext> videoCtx_;
    ComPtr<ID3D11VideoProcessorEnumerator> vpEnum_;
    ComPtr<ID3D11VideoProcessor> vp_;
    ComPtr<ID3D11Texture2D> desktopCopy_;
    ComPtr<ID3D11VideoProcessorInputView> inView_;
    ComPtr<ID3D11Texture2D> nv12Gpu_;
    ComPtr<ID3D11VideoProcessorOutputView> outView_;
    ComPtr<ID3D11Texture2D> nv12Staging_;

    // Lazy BGRA shared-tap pipeline (allocated only while MysteryBox / Sideshow burst is active)
    int tapW_ = 0, tapH_ = 0;
    ComPtr<ID3D11VideoProcessorEnumerator> tapVpEnum_;
    ComPtr<ID3D11VideoProcessor> tapVp_;
    ComPtr<ID3D11VideoProcessorInputView> tapInView_;
    ComPtr<ID3D11Texture2D> tapBgraGpu_;
    ComPtr<ID3D11VideoProcessorOutputView> tapOutView_;
    ComPtr<ID3D11Texture2D> tapStaging_;
    RgbaImage tapImg_;
};

// Guaranteed universal fallback: reusable GDI StretchBlt DIB + fast integer BT.709 BGRA->NV12
class GdiCapturer {
public:
    ~GdiCapturer() { Reset(); }

    bool Init(int dstW, int dstH) {
        Reset();
        if (dstW < 64 || dstH < 64) return false;
        HDC hScreen = GetDC(nullptr);
        if (!hScreen) return false;
        hMem_ = CreateCompatibleDC(hScreen);
        if (!hMem_) {
            ReleaseDC(nullptr, hScreen);
            return false;
        }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = dstW;
        bmi.bmiHeader.biHeight = -dstH;  // top-down BGRA
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        hBmp_ = CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
        ReleaseDC(nullptr, hScreen);
        if (!hBmp_ || !bits_) {
            Reset();
            return false;
        }
        oldObj_ = SelectObject(hMem_, hBmp_);
        SetStretchBltMode(hMem_, HALFTONE);
        SetBrushOrgEx(hMem_, 0, 0, nullptr);
        dstW_ = dstW;
        dstH_ = dstH;
        return true;
    }

    bool GrabNv12(const RECT& clientRect, std::vector<uint8_t>& nv12Buf) {
        if (!hMem_ || !bits_) return false;
        int srcW = (int)(clientRect.right - clientRect.left);
        int srcH = (int)(clientRect.bottom - clientRect.top);
        if (srcW < 64 || srcH < 64) return false;

        HDC hScreen = GetDC(nullptr);
        if (!hScreen) return false;
        BOOL ok = FALSE;
        if (srcW == dstW_ && srcH == dstH_) {
            ok = BitBlt(hMem_, 0, 0, dstW_, dstH_, hScreen, clientRect.left, clientRect.top, SRCCOPY);
        } else {
            ok = StretchBlt(hMem_, 0, 0, dstW_, dstH_, hScreen, clientRect.left, clientRect.top, srcW, srcH, SRCCOPY);
        }
        if (ok) GdiFlush();
        ReleaseDC(nullptr, hScreen);
        if (!ok) return false;

        nv12Buf.resize((size_t)dstW_ * dstH_ * 3 / 2);
        ConvertBgraToNv12((const uint8_t*)bits_, dstW_ * 4, dstW_, dstH_, nv12Buf.data());
        return true;
    }

    void Reset() {
        if (hMem_ && oldObj_) {
            SelectObject(hMem_, oldObj_);
            oldObj_ = nullptr;
        }
        if (hBmp_) {
            DeleteObject(hBmp_);
            hBmp_ = nullptr;
        }
        if (hMem_) {
            DeleteDC(hMem_);
            hMem_ = nullptr;
        }
        bits_ = nullptr;
        dstW_ = dstH_ = 0;
    }

private:
    HDC hMem_ = nullptr;
    HBITMAP hBmp_ = nullptr;
    HGDIOBJ oldObj_ = nullptr;
    void* bits_ = nullptr;
    int dstW_ = 0, dstH_ = 0;
};

}  // namespace

void ComputeRecordSize(int srcW, int srcH, int& dstW, int& dstH) {
    srcW = std::max(64, srcW);
    srcH = std::max(64, srcH);
    // Keep up to 720p vertical resolution (1280x720 on 16:9, 1720x720 on 21:9) for crisp OCR & CV replay!
    constexpr int kMaxW = 1920;
    constexpr int kMaxH = 720;
    double scale = 1.0;
    if (srcW > kMaxW) scale = std::min(scale, (double)kMaxW / (double)srcW);
    if (srcH > kMaxH) scale = std::min(scale, (double)kMaxH / (double)srcH);
    dstW = std::max(64, ((int)std::lround(srcW * scale)) & ~1);
    dstH = std::max(64, ((int)std::lround(srcH * scale)) & ~1);
}

int ComputeRecordBitrate(int dstW, int dstH, int fps) {
    // 8 Mbps at 1280x720@60fps (~10.5 Mbps at 1720x720@60fps) — crisp CV-grade H.264, 1-second GOP
    double scale = ((double)dstW * (double)dstH * (double)std::max(1, fps)) / (1280.0 * 720.0 * 60.0);
    int bps = (int)std::lround(8000000.0 * scale);
    return std::clamp(bps, 3500000, 12000000);
}

void ConvertBgraToNv12(const uint8_t* bgra, int bgraStride, int w, int h, uint8_t* nv12Out) {
    if (!bgra || !nv12Out || w < 2 || h < 2 || (w & 1) || (h & 1) || bgraStride < w * 4) return;
    uint8_t* yPlane = nv12Out;
    uint8_t* uvPlane = nv12Out + (size_t)w * h;

    for (int y = 0; y < h; y += 2) {
        const uint8_t* row0 = bgra + (size_t)y * bgraStride;
        const uint8_t* row1 = bgra + (size_t)(y + 1) * bgraStride;
        uint8_t* yRow0 = yPlane + (size_t)y * w;
        uint8_t* yRow1 = yPlane + (size_t)(y + 1) * w;
        uint8_t* uvRow = uvPlane + (size_t)(y / 2) * w;

        for (int x = 0; x < w; x += 2) {
            const uint8_t* p00 = row0 + (size_t)x * 4;
            const uint8_t* p01 = p00 + 4;
            const uint8_t* p10 = row1 + (size_t)x * 4;
            const uint8_t* p11 = p10 + 4;

            auto luma = [](const uint8_t* p) -> uint8_t {
                int yv = 16 + ((47 * (int)p[2] + 157 * (int)p[1] + 16 * (int)p[0] + 128) >> 8);
                return (uint8_t)std::clamp(yv, 16, 235);
            };

            yRow0[x]     = luma(p00);
            yRow0[x + 1] = luma(p01);
            yRow1[x]     = luma(p10);
            yRow1[x + 1] = luma(p11);

            int bAvg = ((int)p00[0] + p01[0] + p10[0] + p11[0] + 2) >> 2;
            int gAvg = ((int)p00[1] + p01[1] + p10[1] + p11[1] + 2) >> 2;
            int rAvg = ((int)p00[2] + p01[2] + p10[2] + p11[2] + 2) >> 2;

            // Exact BT.709 neutral-zero chroma weights: (-26 - 86 + 112 = 0, 112 - 102 - 10 = 0)
            int u = 128 + ((-26 * rAvg - 86 * gAvg + 112 * bAvg + 128) >> 8);
            int v = 128 + ((112 * rAvg - 102 * gAvg - 10 * bAvg + 128) >> 8);
            uvRow[x]     = (uint8_t)std::clamp(u, 16, 240);
            uvRow[x + 1] = (uint8_t)std::clamp(v, 16, 240);
        }
    }
}

// --- Mp4Writer (Media Foundation IMFSinkWriter) ---

struct Mp4Writer::Impl {
    bool comInit = false;
    bool mfStarted = false;
    bool writing = false;
    DWORD streamIndex = 0;
    int width = 0;
    int height = 0;
    ComPtr<IMFSinkWriter> writer;

    void Shutdown() {
        writer.Reset();
        writing = false;
        if (mfStarted) {
            MFShutdown();
            mfStarted = false;
        }
        if (comInit) {
            CoUninitialize();
            comInit = false;
        }
    }
    ~Impl() { Shutdown(); }
};

Mp4Writer::~Mp4Writer() {
    if (impl_) {
        if (impl_->writing) Finalize();
        delete impl_;
        impl_ = nullptr;
    }
}

bool Mp4Writer::IsOpen() const {
    return impl_ && impl_->writing && impl_->writer != nullptr;
}

bool Mp4Writer::Open(const std::filesystem::path& path, int width, int height, int fps, int bitrateBps,
                     bool& outHwEncoder, std::string& outErr) {
    if (impl_) {
        if (impl_->writing) Finalize();
        delete impl_;
        impl_ = nullptr;
    }
    outHwEncoder = false;
    outErr.clear();

    if (width < 64 || height < 64 || (width & 1) || (height & 1) || fps < 1 || fps > 120) {
        outErr = "Invalid video dimensions or FPS";
        return false;
    }

    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);

    auto* st = new Impl();
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    st->comInit = SUCCEEDED(hr);
    hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) {
        outErr = FormatHr("MFStartup failed", hr);
        delete st;
        return false;
    }
    st->mfStarted = true;

    auto tryOpen = [&](bool allowHw, std::string& attemptErr) -> bool {
        st->writer.Reset();
        ComPtr<IMFAttributes> attrs;
        HRESULT r = MFCreateAttributes(&attrs, 4);
        if (FAILED(r)) {
            attemptErr = FormatHr("MFCreateAttributes failed", r);
            return false;
        }
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, allowHw ? TRUE : FALSE);
        attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        attrs->SetUINT32(MF_LOW_LATENCY, FALSE);
        attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);

        r = MFCreateSinkWriterFromURL(path.c_str(), nullptr, attrs.Get(), &st->writer);
        if (FAILED(r)) {
            attemptErr = FormatHr("MFCreateSinkWriterFromURL failed", r);
            return false;
        }

        // Output H.264 stream
        ComPtr<IMFMediaType> outType;
        r = MFCreateMediaType(&outType);
        if (FAILED(r)) {
            attemptErr = FormatHr("MFCreateMediaType(out) failed", r);
            return false;
        }
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, (UINT32)bitrateBps);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        outType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        outType->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        outType->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        outType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, (UINT32)width, (UINT32)height);
        MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, (UINT32)fps, 1);
        MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

        r = st->writer->AddStream(outType.Get(), &st->streamIndex);
        if (FAILED(r)) {
            attemptErr = FormatHr("AddStream(H264) failed", r);
            return false;
        }

        // Input NV12 stream (top-down, positive stride)
        ComPtr<IMFMediaType> inType;
        r = MFCreateMediaType(&inType);
        if (FAILED(r)) {
            attemptErr = FormatHr("MFCreateMediaType(in) failed", r);
            return false;
        }
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        inType->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)width);
        inType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        inType->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        inType->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        inType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, (UINT32)width, (UINT32)height);
        MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, (UINT32)fps, 1);
        MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

        r = st->writer->SetInputMediaType(st->streamIndex, inType.Get(), nullptr);
        if (FAILED(r)) {
            attemptErr = FormatHr("SetInputMediaType(NV12) failed", r);
            return false;
        }

        // Best-effort 1-second keyframe interval (GOP = fps) for instant CV seeking
        ComPtr<ICodecAPI> codecApi;
        if (SUCCEEDED(st->writer->GetServiceForStream(st->streamIndex, GUID_NULL, IID_PPV_ARGS(&codecApi))) && codecApi) {
            VARIANT gop{};
            gop.vt = VT_UI4;
            gop.ulVal = (ULONG)fps;
            codecApi->SetValue(&CODECAPI_AVEncMPVGOPSize, &gop);
        }

        r = st->writer->BeginWriting();
        if (FAILED(r)) {
            attemptErr = FormatHr("BeginWriting failed", r);
            return false;
        }
        return true;
    };

    std::string hwErr, swErr;
    if (tryOpen(true, hwErr)) {
        outHwEncoder = true;
    } else if (tryOpen(false, swErr)) {
        outHwEncoder = false;
        LogInfo("Mp4Writer HW H.264 unavailable (" + hwErr + "), using SW H.264");
    } else {
        outErr = "H.264 encoder init failed: " + swErr + " (HW: " + hwErr + ")";
        delete st;
        std::filesystem::remove(path, ec);
        return false;
    }

    st->width = width;
    st->height = height;
    st->writing = true;
    impl_ = st;
    return true;
}

bool Mp4Writer::WriteNv12Frame(const uint8_t* nv12, int width, int height, int64_t pts100ns, int64_t dur100ns) {
    if (!IsOpen() || !nv12 || width != impl_->width || height != impl_->height) return false;
    const DWORD byteLen = (DWORD)((size_t)width * height * 3 / 2);

    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(MFCreateMemoryBuffer(byteLen, &buf))) return false;
    BYTE* dst = nullptr;
    if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
    memcpy(dst, nv12, byteLen);
    buf->Unlock();
    buf->SetCurrentLength(byteLen);

    ComPtr<IMFSample> sample;
    if (FAILED(MFCreateSample(&sample))) return false;
    sample->AddBuffer(buf.Get());
    sample->SetSampleTime(pts100ns);
    sample->SetSampleDuration(dur100ns);

    return SUCCEEDED(impl_->writer->WriteSample(impl_->streamIndex, sample.Get()));
}

bool Mp4Writer::Finalize() {
    if (!impl_) return false;
    bool ok = false;
    if (impl_->writing && impl_->writer) {
        ok = SUCCEEDED(impl_->writer->Finalize());
    }
    impl_->Shutdown();
    delete impl_;
    impl_ = nullptr;
    return ok;
}

// --- DotaVideoRecorder ---

DotaVideoRecorder::~DotaVideoRecorder() {
    Stop();
}

void DotaVideoRecorder::Start(bool initiallyEnabled) {
    running_.store(true, std::memory_order_release);
    enabled_.store(initiallyEnabled, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(statusMu_);
        status_.enabled = initiallyEnabled;
    }
    if (initiallyEnabled) {
        EnsureWorkerStarted();
    }
}

void DotaVideoRecorder::EnsureWorkerStarted() {
    std::lock_guard<std::mutex> lk(wakeMu_);
    if (!running_.load(std::memory_order_acquire) || worker_.joinable()) return;
    worker_ = std::thread(&DotaVideoRecorder::WorkerLoop, this);
}

void DotaVideoRecorder::Stop() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(wakeMu_);
        running_.store(false, std::memory_order_release);
        enabled_.store(false, std::memory_order_release);
        toJoin = std::move(worker_);
    }
    wakeCv_.notify_all();
    if (toJoin.joinable()) toJoin.join();
}

void DotaVideoRecorder::SetEnabled(bool enabled) {
    {
        std::lock_guard<std::mutex> lk(wakeMu_);
        enabled_.store(enabled, std::memory_order_release);
        if (enabled && running_.load(std::memory_order_acquire) && !worker_.joinable()) {
            worker_ = std::thread(&DotaVideoRecorder::WorkerLoop, this);
        }
    }
    {
        std::lock_guard<std::mutex> lk(statusMu_);
        status_.enabled = enabled;
        if (enabled) status_.error.clear();
    }
    wakeCv_.notify_all();
    NotifyStatus();
}

void DotaVideoRecorder::RequestSplitNow() {
    {
        std::lock_guard<std::mutex> lk(wakeMu_);
        split_requested_.store(true, std::memory_order_release);
    }
    wakeCv_.notify_all();
}

RecorderStatus DotaVideoRecorder::GetStatus() const {
    std::lock_guard<std::mutex> lk(statusMu_);
    return status_;
}

void DotaVideoRecorder::NotifyStatus() {
    if (on_status_changed) on_status_changed();
}

std::vector<RecordingEntry> DotaVideoRecorder::ListRecordings(size_t maxCount) {
    std::vector<RecordingEntry> out;
    auto dir = RecordingsDir();
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return out;

    struct Row {
        std::filesystem::file_time_type mtime;
        RecordingEntry entry;
    };
    std::vector<Row> rows;
    for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
        if (!de.is_regular_file(ec)) continue;
        if (de.path().extension() != L".mp4") continue;
        RecordingEntry e;
        e.full_path = de.path();
        e.filename = WideToUtf8(de.path().filename().wstring());
        e.size_bytes = QueryFileSizeSafe(de.path());
        rows.push_back({de.last_write_time(ec), std::move(e)});
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.mtime > b.mtime; });
    for (size_t i = 0; i < rows.size() && i < maxCount; i++) {
        out.push_back(std::move(rows[i].entry));
    }
    return out;
}

void DotaVideoRecorder::WorkerLoop() {
try {
    HighResSleeper sleeper;
    Mp4Writer writer;
    DxgiCapturer dxgi;
    GdiCapturer gdi;
    bool usingDxgi = false;
    bool dxgiFailedHard = false;
    int dxgiAccessLostStreak = 0;
    int dxgiInitTimeoutStreak = 0;
    std::vector<uint8_t> nv12Buf;

    std::filesystem::path activePath;
    int activeSrcW = 0, activeSrcH = 0;
    int activeDstW = 0, activeDstH = 0;
    bool activeHw = false;
    uint64_t framesWritten = 0;
    double activeDurSec = 0.0;
    double nextFrameSec = 0.0;
    double lastWriteSec = 0.0;
    double lastTelemetrySec = 0.0;
    double lastDiskCheckSec = 0.0;
    double obscuredSinceSec = -1.0;
    double dotaGoneSinceSec = -1.0;
    double fpsWindowStartSec = 0.0;
    uint64_t fpsWindowFrames = 0;
    double smoothedFps = 0.0;

    auto closeSegment = [&](const std::string& reason, bool clearError = false) {
        if (!writer.IsOpen()) return;
        std::string fname = WideToUtf8(activePath.filename().wstring());
        bool ok = writer.Finalize();
        dxgi.Reset();
        gdi.Reset();
        usingDxgi = false;

        uint64_t finalBytes = QueryFileSizeSafe(activePath);
        if (framesWritten == 0) {
            std::error_code ec;
            std::filesystem::remove(activePath, ec);
        } else {
            LogInfo("Dev video recorder finalized " + fname + " (" + std::to_string(framesWritten) +
                    " frames, " + std::to_string(finalBytes / (1024 * 1024)) + " MB, reason=" + reason +
                    (ok ? ")" : ", finalize warning)"));
        }

        {
            std::lock_guard<std::mutex> lk(statusMu_);
            status_.recording = false;
            status_.paused_obscured = false;
            status_.current_file.clear();
            status_.capture_backend.clear();
            status_.hw_encoder = false;
            status_.actual_fps = 0.0;
            status_.duration_sec = 0.0;
            status_.frames_written = 0;
            status_.bytes_written = 0;
            if (framesWritten > 0) status_.last_saved_file = fname;
            if (clearError) status_.error.clear();
        }
        activePath.clear();
        activeSrcW = activeSrcH = activeDstW = activeDstH = 0;
        framesWritten = 0;
        activeDurSec = 0.0;
        obscuredSinceSec = -1.0;
        dotaGoneSinceSec = -1.0;
        NotifyStatus();
    };

    auto openSegment = [&](const DotaWindowInfo& win) -> bool {
        auto dir = RecordingsDir();
        PruneOldRecordings(dir, kMaxRecordingsBytes);
        uint64_t freeBytes = 0;
        if (!HasEnoughDiskSpace(dir, freeBytes)) {
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                status_.error = "Low disk space (<2 GB free)";
            }
            LogError("Dev video recorder paused: low disk space in " + WideToUtf8(dir.wstring()));
            NotifyStatus();
            return false;
        }

        int srcW = (int)(win.client_rect.right - win.client_rect.left);
        int srcH = (int)(win.client_rect.bottom - win.client_rect.top);
        int dstW = 0, dstH = 0;
        ComputeRecordSize(srcW, srcH, dstW, dstH);
        int bitrate = ComputeRecordBitrate(dstW, dstH, kTargetFps);

        auto path = NextRecordingPath(dir);
        bool hw = false;
        std::string err;
        if (!writer.Open(path, dstW, dstH, kTargetFps, bitrate, hw, err)) {
            LogError("Dev video recorder open failed: " + err);
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                status_.error = err;
            }
            NotifyStatus();
            return false;
        }

        usingDxgi = false;
        if (!dxgiFailedHard && dxgi.Init(win.client_rect, dstW, dstH)) {
            usingDxgi = true;
            dxgiAccessLostStreak = 0;
            dxgiInitTimeoutStreak = 0;
        } else if (!gdi.Init(dstW, dstH)) {
            writer.Finalize();
            std::error_code ec;
            std::filesystem::remove(path, ec);
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                status_.error = "Screen capture init failed";
            }
            NotifyStatus();
            return false;
        }

        double now = MonotonicSec();
        activePath = path;
        activeSrcW = srcW;
        activeSrcH = srcH;
        activeDstW = dstW;
        activeDstH = dstH;
        activeHw = hw;
        framesWritten = 0;
        activeDurSec = 0.0;
        nextFrameSec = now;
        lastWriteSec = now;
        lastTelemetrySec = now;
        lastDiskCheckSec = now;
        obscuredSinceSec = -1.0;
        dotaGoneSinceSec = -1.0;
        fpsWindowStartSec = now;
        fpsWindowFrames = 0;
        smoothedFps = 0.0;

        std::string fname = WideToUtf8(path.filename().wstring());
        LogInfo("Dev video recorder started " + fname + " (" + std::to_string(dstW) + "x" + std::to_string(dstH) +
                " @ " + std::to_string(kTargetFps) + "fps, " + (usingDxgi ? "DXGI" : "GDI") + ", " +
                (hw ? "HW H.264" : "SW H.264") + ")");
        {
            std::lock_guard<std::mutex> lk(statusMu_);
            status_.recording = true;
            status_.paused_obscured = false;
            status_.dota_detected = true;
            status_.hw_encoder = hw;
            status_.capture_backend = usingDxgi ? "DXGI" : "GDI";
            status_.current_file = fname;
            status_.error.clear();
            status_.width = dstW;
            status_.height = dstH;
            status_.target_fps = kTargetFps;
            status_.actual_fps = 0.0;
            status_.duration_sec = 0.0;
            status_.frames_written = 0;
            status_.bytes_written = 0;
        }
        NotifyStatus();
        return true;
    };

    while (running_.load(std::memory_order_acquire)) {
        if (!enabled_.load(std::memory_order_acquire)) {
            closeSegment("disabled", true);
            dxgiFailedHard = false;
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                status_.dota_detected = false;
                status_.paused_obscured = false;
            }
            std::unique_lock<std::mutex> lk(wakeMu_);
            wakeCv_.wait_for(lk, std::chrono::milliseconds(500), [&] {
                return !running_.load(std::memory_order_acquire) || enabled_.load(std::memory_order_acquire);
            });
            continue;
        }

        double now = MonotonicSec();
        DotaWindowInfo win{};
        bool dotaFound = InspectDotaWindow(win);

        // Update dota_detected status smoothly when idle
        if (!writer.IsOpen()) {
            if (!dotaFound) dxgiFailedHard = false;
            bool canCapture = dotaFound && win.foreground && win.unobscured && !win.iconic;
            bool prevDet = false;
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                prevDet = status_.dota_detected;
                status_.dota_detected = dotaFound;
                status_.paused_obscured = dotaFound && !canCapture;
            }
            if (prevDet != dotaFound) NotifyStatus();

            if (canCapture) {
                if (!openSegment(win)) {
                    // Back off 3 seconds on init/disk failure instead of hot-looping
                    std::unique_lock<std::mutex> lk(wakeMu_);
                    wakeCv_.wait_for(lk, std::chrono::seconds(3), [&] {
                        return !running_.load(std::memory_order_acquire) || !enabled_.load(std::memory_order_acquire);
                    });
                }
            } else {
                std::unique_lock<std::mutex> lk(wakeMu_);
                wakeCv_.wait_for(lk, std::chrono::milliseconds(250), [&] {
                    return !running_.load(std::memory_order_acquire) || !enabled_.load(std::memory_order_acquire);
                });
            }
            continue;
        }

        // --- Active Recording Session ---

        // Manual segment split or 20-min auto-segment
        if (split_requested_.exchange(false, std::memory_order_acq_rel) || activeDurSec >= kMaxSegmentSec) {
            closeSegment(activeDurSec >= kMaxSegmentSec ? "auto_segment" : "manual_split");
            continue;
        }

        // Periodic disk space guard (every 10 seconds)
        if (now - lastDiskCheckSec >= 10.0) {
            lastDiskCheckSec = now;
            uint64_t freeBytes = 0;
            if (!HasEnoughDiskSpace(RecordingsDir(), freeBytes)) {
                closeSegment("low_disk");
                {
                    std::lock_guard<std::mutex> lk(statusMu_);
                    status_.error = "Stopped: low disk space (<2 GB free)";
                }
                NotifyStatus();
                continue;
            }
        }

        // Check if Dota 2 closed
        if (!dotaFound) {
            if (dotaGoneSinceSec < 0.0) dotaGoneSinceSec = now;
            if (now - dotaGoneSinceSec >= kDotaGoneFinalizeSec) {
                closeSegment("dota_closed");
                continue;
            }
            sleeper.SleepSec(0.10);
            continue;
        }
        dotaGoneSinceSec = -1.0;

        // Check if Dota 2 is minimized, unfocused (prevents Win11 Start Menu / Taskbar privacy leaks!), or obscured
        if (win.iconic || !win.foreground || !win.unobscured) {
            if (obscuredSinceSec < 0.0) {
                obscuredSinceSec = now;
                // Purge cached desktop/NV12 frames immediately so no obscured/private window can be emitted on resume.
                dxgi.InvalidateFrame();
                nv12Buf.clear();
                {
                    std::lock_guard<std::mutex> lk(statusMu_);
                    status_.paused_obscured = true;
                }
                NotifyStatus();
            }
            if (now - obscuredSinceSec >= kObscuredFinalizeSec) {
                closeSegment("obscured_timeout");
                continue;
            }
            sleeper.SleepSec(0.10);
            continue;
        }

        if (obscuredSinceSec >= 0.0) {
            obscuredSinceSec = -1.0;
            // Drain any foreign foreground frame left in DXGI's OS mailbox while Dota was unfocused.
            dxgi.InvalidateFrame();
            nv12Buf.clear();
            lastWriteSec = now;
            nextFrameSec = now;
            fpsWindowStartSec = now;
            fpsWindowFrames = 0;
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                status_.paused_obscured = false;
            }
            NotifyStatus();
        }

        // Check if Dota 2 window resolution changed (e.g. startup splash -> fullscreen!)
        int curSrcW = (int)(win.client_rect.right - win.client_rect.left);
        int curSrcH = (int)(win.client_rect.bottom - win.client_rect.top);
        if (curSrcW != activeSrcW || curSrcH != activeSrcH) {
            closeSegment("resize");
            continue;
        }

        // Pace to 60 FPS for MP4 encoding; if a 120 FPS sideshow burst tap is active, pump intermediate DXGI frames!
        while (true) {
            double waitSec = nextFrameSec - MonotonicSec();
            if (waitSec <= 0.0005) break;
            if (usingDxgi && waitSec >= 0.004) {
                auto tapReq = GetSharedDxgiTapRequest();
                if (tapReq.active && tapReq.high_rate_120) {
                    UINT sliceMs = (UINT)std::clamp<int>((int)std::floor((waitSec - 0.001) * 1000.0), 1, 8);
                    dxgi.PumpSharedTap(win.client_rect, sliceMs);
                    continue;
                }
            }
            sleeper.SleepSec(std::min(waitSec, 0.025));
            break;
        }

        double frameNow = MonotonicSec();
        if (!running_.load(std::memory_order_acquire) || !enabled_.load(std::memory_order_acquire)) continue;

        // Grab NV12 frame (DXGI primary, automatic recovery & GDI fallback)
        bool grabbed = false;
        if (usingDxgi) {
            auto res = dxgi.GrabNv12(win.client_rect, nv12Buf);
            if (res == GrabResult::Ok) {
                grabbed = true;
                dxgiAccessLostStreak = 0;
                dxgiInitTimeoutStreak = 0;
            } else if (res == GrabResult::Timeout) {
                dxgiInitTimeoutStreak++;
                if (dxgiInitTimeoutStreak >= 5 && gdi.Init(activeDstW, activeDstH)) {
                    // Truly static initial screen: grab frame 0 cleanly via GDI, keep DXGI for live updates if desired or switch
                    grabbed = gdi.GrabNv12(win.client_rect, nv12Buf);
                    gdi.Reset();
                    dxgiInitTimeoutStreak = 0;
                }
            } else if (res == GrabResult::AccessLost || res == GrabResult::ReinitNeeded) {
                dxgiAccessLostStreak++;
                if (dxgiAccessLostStreak <= 5 && dxgi.Init(win.client_rect, activeDstW, activeDstH)) {
                    res = dxgi.GrabNv12(win.client_rect, nv12Buf);
                    grabbed = (res == GrabResult::Ok);
                }
                if (!grabbed && dxgiAccessLostStreak > 3) {
                    LogInfo("Dev video recorder switching capture backend DXGI -> GDI fallback");
                    dxgi.Reset();
                    usingDxgi = false;
                    dxgiFailedHard = true;
                    if (gdi.Init(activeDstW, activeDstH)) {
                        grabbed = gdi.GrabNv12(win.client_rect, nv12Buf);
                        std::lock_guard<std::mutex> lk(statusMu_);
                        status_.capture_backend = "GDI";
                    } else {
                        LogError("Dev video recorder GDI fallback init failed; finalizing segment");
                        {
                            std::lock_guard<std::mutex> lk(statusMu_);
                            status_.error = "Screen capture fallback failed";
                        }
                        closeSegment("capture_failed");
                        continue;
                    }
                }
            } else {
                // Transient DXGI failure: switch cleanly to GDI fallback
                LogInfo("Dev video recorder DXGI grab failed; falling back to GDI");
                dxgi.Reset();
                usingDxgi = false;
                if (gdi.Init(activeDstW, activeDstH)) {
                    grabbed = gdi.GrabNv12(win.client_rect, nv12Buf);
                    std::lock_guard<std::mutex> lk(statusMu_);
                    status_.capture_backend = "GDI";
                } else {
                    LogError("Dev video recorder GDI fallback init failed; finalizing segment");
                    {
                        std::lock_guard<std::mutex> lk(statusMu_);
                        status_.error = "Screen capture fallback failed";
                    }
                    closeSegment("capture_failed");
                    continue;
                }
            }
        } else {
            grabbed = gdi.GrabNv12(win.client_rect, nv12Buf);
        }

        if (grabbed) {
            // Re-verify foreground + unobscured right after grab so Start Menu / Alt-Tab never leaks into MP4!
            DotaWindowInfo postCheck{};
            if (!InspectDotaWindow(postCheck) || postCheck.iconic || !postCheck.foreground || !postCheck.unobscured) {
                dxgi.InvalidateFrame();
                nv12Buf.clear();
                nextFrameSec = frameNow + kFrameIntervalSec;
                continue;
            }

            double dt = (framesWritten == 0) ? kFrameIntervalSec : std::clamp(frameNow - lastWriteSec, 0.012, 0.100);
            int64_t pts100ns = (int64_t)std::llround(activeDurSec * 10000000.0);
            int64_t dur100ns = std::max<int64_t>(kFrameDur100ns * 3 / 4, (int64_t)std::llround(dt * 10000000.0));
            if (!writer.WriteNv12Frame(nv12Buf.data(), activeDstW, activeDstH, pts100ns, dur100ns)) {
                LogError("Dev video recorder WriteNv12Frame failed; finalizing segment");
                closeSegment("write_error");
                continue;
            }

            lastWriteSec = frameNow;
            activeDurSec += dt;
            framesWritten++;
            fpsWindowFrames++;

            double winElapsed = frameNow - fpsWindowStartSec;
            if (winElapsed >= 1.0) {
                smoothedFps = (double)fpsWindowFrames / winElapsed;
                fpsWindowStartSec = frameNow;
                fpsWindowFrames = 0;
            }
        }

        // Advance frame clock without burst catch-up after hiccups
        nextFrameSec += kFrameIntervalSec;
        if (frameNow - nextFrameSec > 0.10) nextFrameSec = frameNow + kFrameIntervalSec;

        // Publish live telemetry ~1/sec
        if (frameNow - lastTelemetrySec >= 1.0) {
            lastTelemetrySec = frameNow;
            uint64_t sz = QueryFileSizeSafe(activePath);
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                status_.frames_written = framesWritten;
                status_.duration_sec = activeDurSec;
                status_.actual_fps = smoothedFps > 0.0 ? smoothedFps : (activeDurSec > 0.05 ? framesWritten / activeDurSec : 0.0);
                status_.bytes_written = sz;
            }
            NotifyStatus();
        }
    }

    closeSegment("shutdown");
} catch (const std::exception& e) {
    LogError(std::string("Dev video recorder worker exception: ") + e.what());
} catch (...) {
    LogError("Dev video recorder worker unknown exception");
}
}

}  // namespace dh
