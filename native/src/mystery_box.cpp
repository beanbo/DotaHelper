#include "mystery_box.h"
#include "capture.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numeric>

namespace dh {

using Microsoft::WRL::ComPtr;

const char* MysteryRewardCode(MysteryReward r) {
    switch (r) {
        case MysteryReward::Life: return "life";
        case MysteryReward::Tome: return "tome";
        case MysteryReward::Big500: return "big_500";
        case MysteryReward::Small150: return "small_150";
        default: return "unknown";
    }
}

const char* MysteryPhaseCode(MysteryPhase p) {
    switch (p) {
        case MysteryPhase::WaitingReveal: return "waiting_reveal";
        case MysteryPhase::Revealing: return "revealing";
        case MysteryPhase::WaitingBoxes: return "waiting_boxes";
        case MysteryPhase::Shuffling: return "shuffling";
        case MysteryPhase::Ready: return "ready";
        default: return "idle";
    }
}

json MysteryBoxState::ToJson() const {
    json arr = json::array();
    for (int i = 0; i < 24; i++) {
        arr.push_back({
            {"index", i},
            {"row", i / 6},
            {"col", i % 6},
            {"reward", MysteryRewardCode(cells[i].reward)},
            {"confidence", std::round(cells[i].confidence * 100.0) / 100.0},
            {"opened", cells[i].opened},
            {"norm_x", cells[i].norm_x},
            {"norm_y", cells[i].norm_y},
        });
    }
    return {
        {"active", active},
        {"phase", MysteryPhaseCode(phase)},
        {"shuffle_step", shuffle_step},
        {"total_shuffles", total_shuffles},
        {"map_ready", map_ready},
        {"shuffle_done", shuffle_done},
        {"remaining_life", remaining_life},
        {"remaining_tomes", remaining_tomes},
        {"remaining_big", remaining_big},
        {"remaining_small", remaining_small},
        {"cells", std::move(arr)},
    };
}

namespace {

// Verified Hor+ normalized 6x4 coordinates (identical across 16:9, 16:10, and 21:9!)
constexpr float kRowLidYn[4]  = {0.1213f, 0.2313f, 0.3694f, 0.5485f};
constexpr float kRowDxN[4]    = {0.1552f, 0.1746f, 0.1970f, 0.2265f};
constexpr float kRowScale[4]  = {0.78f,   0.88f,   1.00f,   1.15f};
constexpr float kTileDyN[4]   = {0.0597f, 0.0709f, 0.0840f, 0.0970f};

// Exact O(N^3) Hungarian algorithm for square NxN minimum-cost assignment (N <= 24 -> <0.05 ms!)
std::vector<int> SolveHungarian(const std::vector<double>& cost, int n) {
    std::vector<double> u(n + 1, 0.0), v(n + 1, 0.0);
    std::vector<int> p(n + 1, 0), way(n + 1, 0);
    for (int i = 1; i <= n; i++) {
        p[0] = i;
        int j0 = 0;
        std::vector<double> minv(n + 1, 1e18);
        std::vector<uint8_t> used(n + 1, 0);
        do {
            used[j0] = 1;
            int i0 = p[j0];
            double delta = 1e18;
            int j1 = 0;
            for (int j = 1; j <= n; j++) {
                if (!used[j]) {
                    double cur = cost[(size_t)(i0 - 1) * n + (j - 1)] - u[i0] - v[j];
                    if (cur < minv[j]) {
                        minv[j] = cur;
                        way[j] = j0;
                    }
                    if (minv[j] < delta) {
                        delta = minv[j];
                        j1 = j;
                    }
                }
            }
            for (int j = 0; j <= n; j++) {
                if (used[j]) {
                    u[p[j]] += delta;
                    v[j] -= delta;
                } else {
                    minv[j] -= delta;
                }
            }
            j0 = j1;
        } while (p[j0] != 0);
        do {
            int j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0 != 0);
    }
    std::vector<int> assign(n, 0);
    for (int j = 1; j <= n; j++) {
        if (p[j] >= 1 && p[j] <= n) assign[p[j] - 1] = j - 1;
    }
    return assign;
}

// Solve 8x8 linear system (Gaussian elimination with partial pivoting) for 2D projective homography from 4 corners
bool ComputeHomographyFrom4Pts(const double src[4][2], const double dst[4][2], double H[9]) {
    double A[8][9]{};
    for (int i = 0; i < 4; i++) {
        double u = src[i][0], v = src[i][1];
        double x = dst[i][0], y = dst[i][1];
        int r0 = 2 * i, r1 = 2 * i + 1;
        A[r0][0] = u; A[r0][1] = v; A[r0][2] = 1; A[r0][6] = -u * x; A[r0][7] = -v * x; A[r0][8] = x;
        A[r1][3] = u; A[r1][4] = v; A[r1][5] = 1; A[r1][6] = -u * y; A[r1][7] = -v * y; A[r1][8] = y;
    }
    for (int col = 0; col < 8; col++) {
        int piv = col;
        for (int r = col + 1; r < 8; r++) {
            if (std::fabs(A[r][col]) > std::fabs(A[piv][col])) piv = r;
        }
        if (std::fabs(A[piv][col]) < 1e-12) return false;
        if (piv != col) {
            for (int c = col; c <= 8; c++) std::swap(A[col][c], A[piv][c]);
        }
        double inv = 1.0 / A[col][col];
        for (int c = col; c <= 8; c++) A[col][c] *= inv;
        for (int r = 0; r < 8; r++) {
            if (r == col) continue;
            double f = A[r][col];
            for (int c = col; c <= 8; c++) A[r][c] -= f * A[col][c];
        }
    }
    for (int i = 0; i < 8; i++) H[i] = A[i][8];
    H[8] = 1.0;
    return true;
}

inline uint8_t BgraLuma(const uint8_t* p) {
    return (uint8_t)((30 * (int)p[2] + 59 * (int)p[1] + 11 * (int)p[0]) / 100);
}

// Compact BGRA capturer for the 20s Mystery Box burst (DXGI GPU crop+scale primary, GDI StretchBlt fallback)
class BurstBgraCapturer {
public:
    ~BurstBgraCapturer() { Reset(); }

    bool Init(const RECT& clientRect, int dstW, int dstH) {
        Reset();
        dstW_ = dstW;
        dstH_ = dstH;
        if (InitDxgi(clientRect, dstW, dstH)) {
            useDxgi_ = true;
            return true;
        }
        useDxgi_ = false;
        return InitGdi(dstW, dstH);
    }

    bool Grab(const RECT& clientRect, RgbaImage& out) {
        if (useDxgi_) {
            if (GrabDxgi(clientRect, out)) return true;
            // Fallback cleanly to GDI on access lost / timeout
            ResetDxgi();
            useDxgi_ = false;
            if (!InitGdi(dstW_, dstH_)) return false;
        }
        return GrabGdi(clientRect, out);
    }

    void Reset() {
        ResetDxgi();
        ResetGdi();
        useDxgi_ = false;
    }

private:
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

    bool GrabDxgi(const RECT& clientRect, RgbaImage& out) {
        if (!dupl_) return false;
        RECT srcRect{
            std::clamp<LONG>(clientRect.left - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.top - monRect_.top, 0, monH_),
            std::clamp<LONG>(clientRect.right - monRect_.left, 0, monW_),
            std::clamp<LONG>(clientRect.bottom - monRect_.top, 0, monH_),
        };
        if (srcRect.right - srcRect.left < 64 || srcRect.bottom - srcRect.top < 64) return false;

        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl_->AcquireNextFrame(hasDxgiFrame_ ? 0 : 120, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            return hasDxgiFrame_ && !out.empty();
        }
        if (FAILED(hr)) return false;

        ComPtr<ID3D11Texture2D> tex;
        bool ok = SUCCEEDED(res.As(&tex));
        if (ok) ctx_->CopyResource(deskCopy_.Get(), tex.Get());
        res.Reset();
        dupl_->ReleaseFrame();
        if (!ok) return false;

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
        return true;
    }

    void ResetDxgi() {
        outView_.Reset(); inView_.Reset(); staging_.Reset(); bgraGpu_.Reset(); deskCopy_.Reset();
        vp_.Reset(); vpenum_.Reset(); vctx_.Reset(); vdev_.Reset(); dupl_.Reset(); ctx_.Reset(); dev_.Reset();
        hasDxgiFrame_ = false;
    }

    bool InitGdi(int dstW, int dstH) {
        ResetGdi();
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

    bool useDxgi_ = false;
    bool hasDxgiFrame_ = false;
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

}  // namespace

// --- MysteryBoxEngine ---

MysteryBoxEngine::MysteryBoxEngine() {
    Reset();
}

void MysteryBoxEngine::Reset() {
    state_ = {};
    geom_ = {};
    geomInit_ = false;
    geomSnappedReveal_ = false;
    geomSnappedBoxes_ = false;
    startSec_ = 0.0;
    phaseEnterSec_ = 0.0;
    lastMotionSec_ = 0.0;
    lastOpenCheckSec_ = 0.0;
    frameCount_ = 0;
    prevSmallLuma_.clear();
    std::fill(std::begin(motRing_), std::end(motRing_), 0.0f);
    motRingPos_ = motRingFill_ = 0;
    for (auto& tp : revealPatches_) { tp.w = tp.h = 0; tp.rgbSamples.clear(); }
    revealSampleCount_ = 0;
    revealFramesSinceSample_ = 0;
    bgLumaHalf_.clear();
    bgInit_ = false;
    inStepMotion_ = false;
    activeMotionFrames_ = 0;
    quietMotionFrames_ = 0;
    settledSinceSec_ = -1.0;
    stepSlotDiffFromStart_.clear();
    stepSlotPatches_.clear();
    stepLidMaps_.clear();
    stepFrameCounter_ = 0;
    openMissStreak_.fill(0);
}

void MysteryBoxEngine::InitGeometry(int workW, int workH, float shiftX, float shiftY) {
    geom_.workW = workW;
    geom_.workH = workH;
    const float H = (float)workH;
    const float cx = workW * 0.5f + shiftX;
    for (int r = 0; r < 4; r++) {
        float yl = kRowLidYn[r] * H + shiftY;
        float dx = kRowDxN[r] * H;
        float ty = (kRowLidYn[r] + kTileDyN[r]) * H + shiftY;
        for (int c = 0; c < 6; c++) {
            int idx = r * 6 + c;
            geom_.lidX[idx] = cx + (c - 2.5f) * dx;
            geom_.lidY[idx] = yl;
            geom_.scale[idx] = kRowScale[r] * (H / 536.0f);
            geom_.tileX[idx] = geom_.lidX[idx];
            geom_.tileY[idx] = ty;
        }
    }
    const double src[4][2] = {{0.0, 0.0}, {5.0, 0.0}, {5.0, 3.0}, {0.0, 3.0}};
    const double dst[4][2] = {
        {geom_.lidX[0], geom_.lidY[0]},
        {geom_.lidX[5], geom_.lidY[5]},
        {geom_.lidX[23], geom_.lidY[23]},
        {geom_.lidX[18], geom_.lidY[18]},
    };
    ComputeHomographyFrom4Pts(src, dst, geom_.H);

    // Arena ROI covering all 24 boxes with generous padding
    int padX = (int)std::lround(0.11f * H);
    int padY = (int)std::lround(0.08f * H);
    geom_.roiX0 = std::clamp((int)std::floor(geom_.lidX[18]) - padX, 0, workW - 4) & ~1;
    geom_.roiX1 = std::clamp((int)std::ceil(geom_.lidX[23]) + padX, geom_.roiX0 + 4, workW) & ~1;
    geom_.roiY0 = std::clamp((int)std::floor(geom_.lidY[0]) - padY, 0, workH - 4) & ~1;
    geom_.roiY1 = std::clamp((int)std::ceil(geom_.lidY[23]) + padY, geom_.roiY0 + 4, workH) & ~1;
    geom_.mapW = (geom_.roiX1 - geom_.roiX0) / 2;
    geom_.mapH = (geom_.roiY1 - geom_.roiY0) / 2;
    geomInit_ = true;
    UpdateNormalizedCoords();
}

void MysteryBoxEngine::GridToWork(double col, double row, double& outX, double& outY) const {
    const double* H = geom_.H;
    double w = H[6] * col + H[7] * row + H[8];
    if (std::fabs(w) < 1e-9) w = 1.0;
    outX = (H[0] * col + H[1] * row + H[2]) / w;
    outY = (H[3] * col + H[4] * row + H[5]) / w;
}

void MysteryBoxEngine::UpdateNormalizedCoords() {
    if (geom_.workW <= 0 || geom_.workH <= 0) return;
    for (int i = 0; i < 24; i++) {
        state_.cells[i].norm_x = geom_.lidX[i] / (float)geom_.workW;
        state_.cells[i].norm_y = geom_.lidY[i] / (float)geom_.workH;
    }
}

void MysteryBoxEngine::RefreshCounts() {
    state_.remaining_life = state_.remaining_tomes = state_.remaining_big = state_.remaining_small = 0;
    for (int i = 0; i < 24; i++) {
        if (state_.cells[i].opened) continue;
        switch (state_.cells[i].reward) {
            case MysteryReward::Life: state_.remaining_life++; break;
            case MysteryReward::Tome: state_.remaining_tomes++; break;
            case MysteryReward::Big500: state_.remaining_big++; break;
            case MysteryReward::Small150: state_.remaining_small++; break;
            default: break;
        }
    }
}

void MysteryBoxEngine::SnapGeometryShift(const RgbaImage& work, bool forTiles) {
    // Fast 2D shift alignment (±24px, stride 4 then refine ±3px) so slight camera offsets or 16:9/16:10 align sub-pixel!
    float bestDx = 0.0f, bestDy = 0.0f;
    int bestHits = -1;
    auto evalShift = [&](float dx, float dy) -> int {
        int score = 0;
        for (int i = 0; i < 24; i++) {
            int cx = (int)std::lround((forTiles ? geom_.tileX[i] : geom_.lidX[i]) + dx);
            int cy = (int)std::lround((forTiles ? geom_.tileY[i] : geom_.lidY[i]) + dy);
            int rx = std::max(4, (int)std::lround(10.0f * geom_.scale[i]));
            int ry = std::max(4, (int)std::lround(8.0f * geom_.scale[i]));
            for (int y = std::max(0, cy - ry); y <= std::min(work.h - 1, cy + ry); y += 3) {
                const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
                for (int x = std::max(0, cx - rx); x <= std::min(work.w - 1, cx + rx); x += 3) {
                    uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                    if (r > 100 && g > 85 && (int)r - (int)b > 18 && (int)g - (int)b > 10 && (int)r - (int)g < 48) score++;
                }
            }
        }
        return score;
    };
    int baseScore = evalShift(0.0f, 0.0f);
    bestHits = baseScore;
    int maxR = std::max(12, (int)std::lround(0.045f * work.h));
    for (int dy = -maxR; dy <= maxR; dy += 4) {
        for (int dx = -maxR; dx <= maxR; dx += 4) {
            int s = evalShift((float)dx, (float)dy);
            if (s > bestHits) { bestHits = s; bestDx = (float)dx; bestDy = (float)dy; }
        }
    }
    if (bestHits > baseScore + 25) {
        float rx0 = bestDx, ry0 = bestDy;
        for (int dy = -3; dy <= 3; dy++) {
            for (int dx = -3; dx <= 3; dx++) {
                int s = evalShift(rx0 + dx, ry0 + dy);
                if (s > bestHits) { bestHits = s; bestDx = rx0 + dx; bestDy = ry0 + dy; }
            }
        }
        InitGeometry(work.w, work.h, bestDx, bestDy);
    }
}

void MysteryBoxEngine::ClassifyInitialRewards() {
    if (revealSampleCount_ == 0) return;

    float heartS[24]{}, tomeS[24]{}, goldS[24]{}, warmS[24]{};
    std::vector<uint8_t> vals;
    vals.reserve(64);

    for (int i = 0; i < 24; i++) {
        const auto& tp = revealPatches_[i];
        int n = (int)tp.rgbSamples.size();
        if (n == 0 || tp.w <= 0 || tp.h <= 0) continue;

        // Per-pixel temporal median over the full clean reveal window (~3.5-4.0s) removes
        // BOTH the early "MEMORIZE" banner AND walking/standing heroes!
        // Skip the very newest 2 samples if we have plenty, in case box-drop began on the last sample.
        int endIdx = (n > 10) ? (n - 2) : n;
        int startIdx = (endIdx > 48) ? (endIdx - 48) : 0;
        int useN = endIdx - startIdx;
        int npix = tp.w * tp.h;
        float sc2 = std::max(0.25f, geom_.scale[i] * geom_.scale[i]);
        int hCnt = 0, gCnt = 0, wCnt = 0, b1Cnt = 0, b2Cnt = 0;
        for (int p = 0; p < npix; p++) {
            uint8_t med[3]{};
            for (int ch = 0; ch < 3; ch++) {
                vals.clear();
                for (int k = startIdx; k < endIdx; k++) vals.push_back(tp.rgbSamples[k][(size_t)p * 3 + ch]);
                std::nth_element(vals.begin(), vals.begin() + useN / 2, vals.end());
                med[ch] = vals[useN / 2];
            }
            int R = med[0], G = med[1], B = med[2];
            if (R > 150 && R - G > 70 && G < 110) hCnt++;
            if (R > 170 && G > 145 && R - B > 75 && G - B > 55) gCnt++;
            if (R > 130 && G > 100 && R - B > 45) wCnt++;
            if (B > 85 && B > R - 8 && B > G - 18 && R + G + B > 240) b1Cnt++;
            if (B > 110 && B - R > 15) b2Cnt++;
        }
        heartS[i] = (float)hCnt / sc2;
        goldS[i] = (float)gCnt / sc2;
        warmS[i] = (float)wCnt / sc2;
        tomeS[i] = ((float)b1Cnt + 2.5f * (float)b2Cnt) / sc2;
    }

    // Exact fixed-quota assignment: 1 Life + 4 Tomes + 12 Big Coins (500) + 7 Small Coins (150) = 24!
    std::array<bool, 24> used{};
    auto assignCell = [&](int idx, MysteryReward r) {
        used[idx] = true;
        state_.cells[idx].reward = r;
        state_.cells[idx].confidence = 1.0f;
        state_.cells[idx].opened = false;
    };

    // 1. Top 1 Heart (Life): penalize bright gold so a red hero standing on a coin bag never beats the true Heart!
    int bestH = 0;
    float bestHScore = -1e9f;
    for (int i = 0; i < 24; i++) {
        float sc = heartS[i] - 1.5f * goldS[i];
        if (sc > bestHScore) { bestHScore = sc; bestH = i; }
    }
    assignCell(bestH, MysteryReward::Life);

    // 2. Top 4 Attribute Tomes: dark blue/slate books have ZERO bright gold/warm coin pixels!
    std::vector<int> rem;
    for (int i = 0; i < 24; i++) if (!used[i]) rem.push_back(i);
    std::sort(rem.begin(), rem.end(), [&](int a, int b) {
        float sa = tomeS[a] - 2.0f * goldS[a] - 0.5f * warmS[a];
        float sb = tomeS[b] - 2.0f * goldS[b] - 0.5f * warmS[b];
        return sa > sb;
    });
    for (int k = 0; k < 4 && k < (int)rem.size(); k++) assignCell(rem[k], MysteryReward::Tome);

    // 3. Top 12 Big Coin Bags (500g)
    rem.clear();
    for (int i = 0; i < 24; i++) if (!used[i]) rem.push_back(i);
    std::sort(rem.begin(), rem.end(), [&](int a, int b) { return goldS[a] > goldS[b]; });
    for (int k = 0; k < 12 && k < (int)rem.size(); k++) assignCell(rem[k], MysteryReward::Big500);

    // 4. Remaining 7 Small Coins (150g)
    for (int i = 0; i < 24; i++) if (!used[i]) assignCell(i, MysteryReward::Small150);

    state_.map_ready = true;
    RefreshCounts();
}

void MysteryBoxEngine::UpdateShuffleBackground(const RgbaImage& work) {
    const int mw = geom_.mapW, mh = geom_.mapH;
    if (mw <= 0 || mh <= 0) return;
    if (!bgInit_ || bgLumaHalf_.size() != (size_t)mw * mh) {
        bgLumaHalf_.resize((size_t)mw * mh);
        for (int y = 0; y < mh; y++) {
            const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 2) * work.w * 4;
            for (int x = 0; x < mw; x++) {
                bgLumaHalf_[(size_t)y * mw + x] = (float)BgraLuma(rp + (size_t)(geom_.roiX0 + x * 2) * 4);
            }
        }
        bgInit_ = true;
        return;
    }
    // Asymmetric exponential filter converges rapidly to the dark static arena floor (~15th percentile)
    // while resisting bright moving boxes or walking heroes.
    for (int y = 0; y < mh; y++) {
        const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 2) * work.w * 4;
        float* brow = bgLumaHalf_.data() + (size_t)y * mw;
        for (int x = 0; x < mw; x++) {
            float lum = (float)BgraLuma(rp + (size_t)(geom_.roiX0 + x * 2) * 4);
            float cur = brow[x];
            if (lum < cur) brow[x] = cur * 0.72f + lum * 0.28f;
            else brow[x] = cur * 0.995f + lum * 0.005f;
        }
    }
}

void MysteryBoxEngine::ComputeLidMapHalf(const RgbaImage& work, std::vector<uint8_t>& outMap) const {
    const int mw = geom_.mapW, mh = geom_.mapH;
    outMap.assign((size_t)mw * mh, 0);
    if (mw <= 0 || mh <= 0 || !bgInit_) return;

    // 1. Rotation-invariant warm golden lid AND brighter than static arena floor
    std::vector<int> integral((size_t)(mh + 1) * (mw + 1), 0);
    for (int y = 0; y < mh; y++) {
        const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 2) * work.w * 4;
        const float* brow = bgLumaHalf_.data() + (size_t)y * mw;
        int* irow = integral.data() + (size_t)(y + 1) * (mw + 1);
        const int* iprev = integral.data() + (size_t)y * (mw + 1);
        int run = 0;
        for (int x = 0; x < mw; x++) {
            const uint8_t* p = rp + (size_t)(geom_.roiX0 + x * 2) * 4;
            int b = p[0], g = p[1], r = p[2];
            float lum = 0.30f * r + 0.59f * g + 0.11f * b;
            bool warm = (r > 90 && g > 75 && r - b > 16 && g - b > 8 && r - g > -8 && r - g < 48);
            bool fg = (lum - brow[x]) > 24.0f;
            run += (warm && fg) ? 1 : 0;
            irow[x + 1] = iprev[x + 1] + run;
        }
    }
    // 2. 9x9 box mean scaled to uint8 [0..255] via integral image
    const int rad = std::max(3, (int)std::lround(4.0f * (geom_.workH / 536.0f)));
    for (int y = 0; y < mh; y++) {
        int y0 = std::max(0, y - rad);
        int y1 = std::min(mh, y + rad + 1);
        const int* r0 = integral.data() + (size_t)y0 * (mw + 1);
        const int* r1 = integral.data() + (size_t)y1 * (mw + 1);
        uint8_t* drow = outMap.data() + (size_t)y * mw;
        for (int x = 0; x < mw; x++) {
            int x0 = std::max(0, x - rad);
            int x1 = std::min(mw, x + rad + 1);
            int sum = r1[x1] - r0[x1] - r1[x0] + r0[x0];
            int area = (y1 - y0) * (x1 - x0);
            drow[x] = (uint8_t)std::clamp((sum * 255) / std::max(1, area), 0, 255);
        }
    }
}

void MysteryBoxEngine::SolveCompletedShuffleStep() {
    const int T = (int)stepLidMaps_.size();
    if (T < 6 || stepSlotDiffFromStart_.size() < 6) return;

    // 1. Identify which slots moved during this step + their exact leave & arrive timestamps!
    std::vector<int> movingIds;
    int slotLeaveT[24]{}, slotArriveT[24]{};
    for (int i = 0; i < 24; i++) {
        float maxD = 0.0f;
        int lt = 0;
        bool foundLeave = false;
        for (int t = 0; t < T; t++) {
            float d = stepSlotDiffFromStart_[t][i];
            if (d > maxD) maxD = d;
            if (!foundLeave && d > 12.0f) { lt = t; foundLeave = true; }
        }
        if (maxD > 14.0f) {
            movingIds.push_back(i);
            slotLeaveT[i] = lt;
            // Arrival: last frame where patch differed from end patch > 12.0
            int at = T - 1;
            if (stepEndPatches_[i].valid && stepSlotPatches_.size() == (size_t)T) {
                for (int t = T - 1; t >= 0; t--) {
                    if (!stepSlotPatches_[t][i].valid) continue;
                    int sumD = 0;
                    for (size_t k = 0; k < stepEndPatches_[i].data.size(); k++) {
                        sumD += std::abs((int)stepSlotPatches_[t][i].data[k] - (int)stepEndPatches_[i].data[k]);
                    }
                    if ((float)sumD / (float)stepEndPatches_[i].data.size() > 12.0f) {
                        at = std::min(T - 1, t + 1);
                        break;
                    }
                }
            }
            slotArriveT[i] = at;
        }
    }

    const int m = (int)movingIds.size();
    if (m < 2) return;

    // 2. Spacetime trajectory scoring over all directed pairs (A -> B) among moving slots!
    std::vector<double> scoreMat((size_t)m * m, -1e6);
    std::vector<float> vals;
    vals.reserve(T);
    const int mw = geom_.mapW, mh = geom_.mapH;

    for (int ia = 0; ia < m; ia++) {
        int a = movingIds[ia];
        int rA = a / 6, cA = a % 6;
        for (int ib = 0; ib < m; ib++) {
            if (ia == ib) continue;
            int b = movingIds[ib];
            int rB = b / 6, cB = b % 6;
            double dc = (double)(cB - cA), dr = (double)(rB - rA);
            double gdist = std::hypot(dc, dr);
            double pc = -dr / gdist, pr = dc / gdist;

            int t0 = std::max(0, slotLeaveT[a] - 1);
            int t1 = std::min(T - 1, std::max(t0 + 4, slotArriveT[b]));
            int minDur = std::max(4, (int)std::lround(gdist * (T < 25 ? 4.0 : 10.0)));
            int maxDur = std::min(T - 1 - t0, std::max(minDur + 2, (int)std::lround(gdist * (T < 25 ? 12.0 : 28.0))));
            int durStep = std::max(1, (maxDur - minDur) / 6 + 1);

            std::vector<int> durs;
            for (int d = minDur; d <= maxDur; d += durStep) durs.push_back(d);
            if (t1 - t0 >= 4 && t1 - t0 <= T - 1 - t0) durs.push_back(t1 - t0);
            if (durs.empty()) durs.push_back(std::max(3, T - 1 - t0));

            double bestSc = -1e6;
            static constexpr double kArcs[3] = {-0.22, 0.0, 0.22};
            for (double arc : kArcs) {
                for (int dur : durs) {
                    if (dur < 3) continue;
                    vals.clear();
                    for (int t = t0 + 1; t < t0 + dur && t < T; t++) {
                        double u = (double)(t - t0) / (double)dur;
                        double bump = arc * 4.0 * u * (1.0 - u);
                        double cf = cA + dc * u + pc * bump;
                        double rf = rA + dr * u + pr * bump;
                        double sx = 0.0, sy = 0.0;
                        GridToWork(cf, rf, sx, sy);
                        int hx = std::clamp((int)std::lround((sx - geom_.roiX0) * 0.5), 0, mw - 1);
                        int hy = std::clamp((int)std::lround((sy - geom_.roiY0) * 0.5), 0, mh - 1);
                        vals.push_back((float)stepLidMaps_[t][(size_t)hy * mw + hx] / 255.0f);
                    }
                    if (vals.size() < 3) continue;
                    double meanV = 0.0;
                    for (float v : vals) meanV += v;
                    meanV /= (double)vals.size();
                    size_t q25 = vals.size() / 4;
                    std::nth_element(vals.begin(), vals.begin() + q25, vals.end());
                    double sc = 0.45 * meanV + 0.55 * (double)vals[q25];
                    if (sc > bestSc) bestSc = sc;
                }
            }
            scoreMat[(size_t)ia * m + ib] = bestSc;
        }
    }

    // 3. Solve minimum-cost Hungarian assignment on -scoreMat
    std::vector<double> costMat((size_t)m * m);
    for (size_t k = 0; k < costMat.size(); k++) costMat[k] = -scoreMat[k];
    auto assign = SolveHungarian(costMat, m);

    // Check cycle structure: Valve shuffles in disjoint pairs (2-cycles); if any non-2-cycle occurs,
    // also test symmetrized score S + S^T and flag lower confidence on any ambiguous slots!
    bool allPairs = true;
    for (int i = 0; i < m; i++) {
        if (assign[assign[i]] != i || assign[i] == i) { allPairs = false; break; }
    }
    if (!allPairs) {
        std::vector<double> symCost((size_t)m * m, 1e6);
        for (int i = 0; i < m; i++) {
            for (int j = 0; j < m; j++) {
                if (i != j) symCost[(size_t)i * m + j] = -(scoreMat[(size_t)i * m + j] + scoreMat[(size_t)j * m + i]);
            }
        }
        auto symAssign = SolveHungarian(symCost, m);
        bool symAllPairs = true;
        for (int i = 0; i < m; i++) {
            if (symAssign[symAssign[i]] != i || symAssign[i] == i) { symAllPairs = false; break; }
        }
        if (symAllPairs) {
            assign = std::move(symAssign);
            allPairs = true;
        }
    }

    int perm[24];
    for (int i = 0; i < 24; i++) perm[i] = i;
    for (int i = 0; i < m; i++) perm[movingIds[i]] = movingIds[assign[i]];

    auto nextCells = state_.cells;
    for (int s = 0; s < 24; s++) {
        int dst = perm[s];
        nextCells[dst].reward = state_.cells[s].reward;
        nextCells[dst].opened = state_.cells[s].opened;
        float c = state_.cells[s].confidence;
        if (!allPairs && perm[dst] != s) c *= 0.72f;
        nextCells[dst].confidence = c;
    }
    state_.cells = nextCells;
    state_.shuffle_step++;
    RefreshCounts();
}

void MysteryBoxEngine::UpdateOpenedBoxes(const RgbaImage& work) {
    // Check if each box lid is still standing at its grid center (opened boxes shatter & vanish!)
    for (int i = 0; i < 24; i++) {
        if (state_.cells[i].opened) continue;
        int cx = (int)std::lround(geom_.lidX[i]);
        int cy = (int)std::lround(geom_.lidY[i]);
        int rx = std::max(5, (int)std::lround(12.0f * geom_.scale[i]));
        int ry = std::max(4, (int)std::lround(9.0f * geom_.scale[i]));
        int warm = 0, tot = 0;
        for (int y = std::max(0, cy - ry); y <= std::min(work.h - 1, cy + ry); y += 2) {
            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
            for (int x = std::max(0, cx - rx); x <= std::min(work.w - 1, cx + rx); x += 2) {
                uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                if (r > 95 && g > 80 && (int)r - (int)b > 16 && (int)g - (int)b > 8 && (int)r - (int)g < 48) warm++;
                tot++;
            }
        }
        float frac = tot > 0 ? (float)warm / (float)tot : 1.0f;
        if (frac < 0.14f) {
            openMissStreak_[i]++;
            if (openMissStreak_[i] >= 4) {
                state_.cells[i].opened = true;
            }
        } else {
            openMissStreak_[i] = 0;
        }
    }
    RefreshCounts();
}

bool MysteryBoxEngine::IsFinished() const {
    if (!state_.active) return true;
    // Safety cap: Mystery Shuffle round from reveal to end_reveal is ~35s; stop after 65s max
    if (startSec_ > 0.0 && state_.updated_sec - startSec_ > 65.0) return true;
    return false;
}

bool MysteryBoxEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;

    // Normalize working height to ~536px if huge (e.g. 1440p) for blazing <0.25ms/frame processing!
    RgbaImage workOwned;
    const RgbaImage* workPtr = &bgra;
    if (bgra.h > 640) {
        int nh = 536;
        int nw = std::max(320, ((int)std::lround((double)bgra.w * nh / bgra.h)) & ~1);
        workOwned = ResizeBgra(bgra, nw, nh);
        workPtr = &workOwned;
    }
    const RgbaImage& work = *workPtr;
    if (!geomInit_ || geom_.workW != work.w || geom_.workH != work.h) {
        InitGeometry(work.w, work.h);
    }

    if (!state_.active) {
        state_.active = true;
        state_.phase = MysteryPhase::WaitingReveal;
        startSec_ = timestampSec;
        phaseEnterSec_ = timestampSec;
    }
    state_.updated_sec = timestampSec;
    frameCount_++;

    // Compute fast arena motion energy at 0.25x stride inside ROI (<0.05 ms!)
    const int sw = std::max(1, (geom_.roiX1 - geom_.roiX0) / 4);
    const int sh = std::max(1, (geom_.roiY1 - geom_.roiY0) / 4);
    float rawMot = 0.0f;
    if (prevSmallLuma_.size() != (size_t)sw * sh) {
        prevSmallLuma_.resize((size_t)sw * sh);
        for (int y = 0; y < sh; y++) {
            const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 4) * work.w * 4;
            for (int x = 0; x < sw; x++) {
                prevSmallLuma_[(size_t)y * sw + x] = BgraLuma(rp + (size_t)(geom_.roiX0 + x * 4) * 4);
            }
        }
    } else {
        int sumDiff = 0;
        for (int y = 0; y < sh; y++) {
            const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 4) * work.w * 4;
            uint8_t* prow = prevSmallLuma_.data() + (size_t)y * sw;
            for (int x = 0; x < sw; x++) {
                uint8_t cur = BgraLuma(rp + (size_t)(geom_.roiX0 + x * 4) * 4);
                sumDiff += std::abs((int)cur - (int)prow[x]);
                prow[x] = cur;
            }
        }
        rawMot = (float)sumDiff / (float)(sw * sh);
    }
    motRing_[motRingPos_] = rawMot;
    motRingPos_ = (motRingPos_ + 1) % 5;
    if (motRingFill_ < 5) motRingFill_++;
    float smoothMot = 0.0f;
    for (int i = 0; i < motRingFill_; i++) smoothMot += motRing_[i];
    smoothMot /= (float)std::max(1, motRingFill_);

    bool changed = false;

    auto extractSlotPatch = [&](int idx, SlotLumaPatch& dst) {
        int cx = (int)std::lround(geom_.lidX[idx]);
        int cy = (int)std::lround(geom_.lidY[idx]);
        dst.valid = true;
        int k = 0;
        for (int dy = -10; dy < 10; dy++) {
            int y = std::clamp(cy + dy, 0, work.h - 1);
            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
            for (int dx = -12; dx < 12; dx++) {
                int x = std::clamp(cx + dx, 0, work.w - 1);
                dst.data[k++] = BgraLuma(rp + (size_t)x * 4);
            }
        }
    };

    // --- Phase 1: WaitingReveal -> detect when the 24 rewards appear on the 6x4 tiles ---
    if (state_.phase == MysteryPhase::WaitingReveal) {
        int brightGoldCells = 0, heartCells = 0;
        for (int i = 0; i < 24; i++) {
            int cx = (int)std::lround(geom_.tileX[i]);
            int cy = (int)std::lround(geom_.tileY[i]);
            int rx = std::max(8, (int)std::lround(22.0f * geom_.scale[i]));
            int ryu = std::max(10, (int)std::lround(32.0f * geom_.scale[i]));
            int ryd = std::max(6, (int)std::lround(12.0f * geom_.scale[i]));
            int gp = 0, hp = 0;
            for (int y = std::max(0, cy - ryu); y < std::min(work.h, cy + ryd); y += 2) {
                const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
                for (int x = std::max(0, cx - rx); x < std::min(work.w, cx + rx); x += 2) {
                    int b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                    if (r > 170 && g > 145 && r - b > 75 && g - b > 55) gp++;
                    if (r > 150 && r - g > 70 && g < 110) hp++;
                }
            }
            if (gp >= 14) brightGoldCells++;
            if (hp >= 10) heartCells++;
        }
        if (brightGoldCells >= 8 && heartCells >= 1) {
            // Do NOT shift geometry on colored reveal tiles — Hor+ grid is already aligned and will snap
            // cleanly onto the 24 uniform golden box lids once boxes drop!
            geomSnappedReveal_ = true;
            state_.phase = MysteryPhase::Revealing;
            phaseEnterSec_ = timestampSec;
            revealSampleCount_ = 0;
            revealFramesSinceSample_ = 99;
            changed = true;
        }
    }

    // --- Phase 2: Revealing (6s) -> sample 24 tile patches for median classification, watch for box-drop spike ---
    if (state_.phase == MysteryPhase::Revealing) {
        double revElapsed = timestampSec - phaseEnterSec_;
        // Box drop triggers a sharp motion spike (smoothMot > 4.2 after >= 2.5s of reveal, or timeout > 7.5s)
        bool dropStarted = (revElapsed >= 2.2 && smoothMot > 4.2f) || (revElapsed >= 7.5);
        if (!dropStarted) {
            // Build clean dark arena-floor background BEFORE boxes even drop!
            if ((frameCount_ % 4) == 0) UpdateShuffleBackground(work);
            revealFramesSinceSample_++;
            // Keep a sliding window across the clean ~4s reveal phase (up to 56 samples @ 12 Hz),
            // starting at revElapsed >= 1.5s after the "MEMORIZE" banner fades out.
            if ((revElapsed >= 1.5 || revealSampleCount_ < 3) && revealFramesSinceSample_ >= 5) {
                revealFramesSinceSample_ = 0;
                for (int i = 0; i < 24; i++) {
                    int cx = (int)std::lround(geom_.tileX[i]);
                    int cy = (int)std::lround(geom_.tileY[i]);
                    int rx = std::max(8, (int)std::lround(26.0f * geom_.scale[i]));
                    int ryu = std::max(10, (int)std::lround(36.0f * geom_.scale[i]));
                    int ryd = std::max(6, (int)std::lround(14.0f * geom_.scale[i]));
                    int x0 = std::max(0, cx - rx), x1 = std::min(work.w, cx + rx);
                    int y0 = std::max(0, cy - ryu), y1 = std::min(work.h, cy + ryd);
                    int pw = std::max(1, (x1 - x0 + 1) / 2);
                    int ph = std::max(1, (y1 - y0 + 1) / 2);
                    auto& tp = revealPatches_[i];
                    if (tp.w == 0) { tp.w = pw; tp.h = ph; }
                    if (tp.w == pw && tp.h == ph) {
                        std::vector<uint8_t> buf((size_t)pw * ph * 3);
                        int k = 0;
                        for (int y = 0; y < ph; y++) {
                            const uint8_t* rp = work.bgra.data() + (size_t)(y0 + y * 2) * work.w * 4;
                            for (int x = 0; x < pw; x++) {
                                const uint8_t* p = rp + (size_t)(x0 + x * 2) * 4;
                                buf[k++] = p[2]; buf[k++] = p[1]; buf[k++] = p[0];
                            }
                        }
                        if (tp.rgbSamples.size() >= 56) tp.rgbSamples.erase(tp.rgbSamples.begin());
                        tp.rgbSamples.push_back(std::move(buf));
                    }
                }
                revealSampleCount_++;
                if (revealSampleCount_ == 12 || revealSampleCount_ == 24) {
                    ClassifyInitialRewards();
                    changed = true;
                }
            }
        } else {
            ClassifyInitialRewards();
            state_.phase = MysteryPhase::WaitingBoxes;
            phaseEnterSec_ = timestampSec;
            quietMotionFrames_ = 0;
            changed = true;
        }
    }

    // --- Phase 3: WaitingBoxes (~1.0s box drop animation) -> wait until boxes settle still ---
    else if (state_.phase == MysteryPhase::WaitingBoxes) {
        if (smoothMot < 1.6f) quietMotionFrames_++;
        else quietMotionFrames_ = 0;
        if ((quietMotionFrames_ >= 6 && timestampSec - phaseEnterSec_ >= 0.6) || (timestampSec - phaseEnterSec_ >= 2.2)) {
            if (!geomSnappedBoxes_) {
                SnapGeometryShift(work, false);
                geomSnappedBoxes_ = true;
            }
            UpdateShuffleBackground(work);
            state_.phase = MysteryPhase::Shuffling;
            phaseEnterSec_ = timestampSec;
            inStepMotion_ = false;
            activeMotionFrames_ = 0;
            quietMotionFrames_ = 0;
            settledSinceSec_ = timestampSec;
            for (int i = 0; i < 24; i++) extractSlotPatch(i, stepStartPatches_[i]);
            changed = true;
        }
    }

    // --- Phase 4: Shuffling (7 steps: 3 slow + 4 fast) ---
    else if (state_.phase == MysteryPhase::Shuffling) {
        UpdateShuffleBackground(work);
        const bool isMoving = (smoothMot > 1.35f);

        if (!inStepMotion_) {
            if (isMoving) {
                activeMotionFrames_++;
                if (activeMotionFrames_ >= 1) {
                    inStepMotion_ = true;
                    quietMotionFrames_ = 0;
                    stepSlotDiffFromStart_.clear();
                    stepSlotPatches_.clear();
                    stepLidMaps_.clear();
                    stepFrameCounter_ = 0;
                }
            } else {
                activeMotionFrames_ = 0;
                // Refresh clean settled baseline patches right before next shuffle step starts!
                for (int i = 0; i < 24; i++) extractSlotPatch(i, stepStartPatches_[i]);
                if (state_.shuffle_step >= state_.total_shuffles &&
                    settledSinceSec_ > 0.0 && (timestampSec - settledSinceSec_) >= 0.45) {
                    state_.phase = MysteryPhase::Ready;
                    state_.shuffle_done = true;
                    phaseEnterSec_ = timestampSec;
                    changed = true;
                } else if (state_.shuffle_step >= 1 &&
                           settledSinceSec_ > 0.0 && (timestampSec - settledSinceSec_) >= 2.4) {
                    // Fallback completion if total_shuffles ever changes in a future Valve patch!
                    state_.phase = MysteryPhase::Ready;
                    state_.shuffle_done = true;
                    phaseEnterSec_ = timestampSec;
                    changed = true;
                }
            }
        }

        if (inStepMotion_) {
            if ((stepFrameCounter_ % 2) == 0 && stepLidMaps_.size() < 90) {
                std::vector<uint8_t> lm;
                ComputeLidMapHalf(work, lm);
                stepLidMaps_.push_back(std::move(lm));

                std::array<float, 24> diffs{};
                std::array<SlotLumaPatch, 24> curPatches{};
                for (int i = 0; i < 24; i++) {
                    extractSlotPatch(i, curPatches[i]);
                    int sumD = 0;
                    for (size_t k = 0; k < curPatches[i].data.size(); k++) {
                        sumD += std::abs((int)curPatches[i].data[k] - (int)stepStartPatches_[i].data[k]);
                    }
                    diffs[i] = (float)sumD / (float)curPatches[i].data.size();
                }
                stepSlotDiffFromStart_.push_back(diffs);
                stepSlotPatches_.push_back(curPatches);
            }
            stepFrameCounter_++;

            if (!isMoving) quietMotionFrames_++;
            else quietMotionFrames_ = 0;

            // Step finishes once motion stays quiet for 4 consecutive frames (~67 ms) or safety cap 2.5s
            if (quietMotionFrames_ >= 4 || stepFrameCounter_ >= 150) {
                if (stepFrameCounter_ >= 15) {
                    for (int i = 0; i < 24; i++) extractSlotPatch(i, stepEndPatches_[i]);
                    SolveCompletedShuffleStep();
                    settledSinceSec_ = timestampSec;
                    for (int i = 0; i < 24; i++) stepStartPatches_[i] = stepEndPatches_[i];
                    if (state_.shuffle_step >= state_.total_shuffles) {
                        state_.phase = MysteryPhase::Ready;
                        state_.shuffle_done = true;
                        phaseEnterSec_ = timestampSec;
                    }
                    changed = true;
                }
                inStepMotion_ = false;
                activeMotionFrames_ = 0;
                quietMotionFrames_ = 0;
            }
        }
    }

    // --- Phase 5: Ready (Opening phase -> mark opened boxes in real time!) ---
    else if (state_.phase == MysteryPhase::Ready) {
        if (timestampSec - lastOpenCheckSec_ >= 0.18) {
            lastOpenCheckSec_ = timestampSec;
            auto prevCells = state_.cells;
            UpdateOpenedBoxes(work);
            for (int i = 0; i < 24; i++) {
                if (prevCells[i].opened != state_.cells[i].opened) {
                    changed = true;
                    break;
                }
            }
        }
    }

    return changed;
}

// --- MysteryBoxRunner ---

MysteryBoxRunner::~MysteryBoxRunner() {
    Stop();
}

void MysteryBoxRunner::Start() {
    running_.store(true, std::memory_order_release);
}

void MysteryBoxRunner::Stop() {
    running_.store(false, std::memory_order_release);
    active_burst_.store(false, std::memory_order_release);
    wakeCv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void MysteryBoxRunner::SetEnabled(bool enabled) {
    enabled_.store(enabled, std::memory_order_release);
    if (!enabled) {
        ForceClear();
    }
}

void MysteryBoxRunner::ForceClear() {
    active_burst_.store(false, std::memory_order_release);
    wakeCv_.notify_all();
    MysteryBoxState empty;
    PublishState(empty);
}

MysteryBoxState MysteryBoxRunner::GetState() const {
    std::lock_guard<std::mutex> lk(stateMu_);
    return state_;
}

void MysteryBoxRunner::PublishState(const MysteryBoxState& st) {
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        state_ = st;
    }
    if (on_state_changed) on_state_changed(st);
}

void MysteryBoxRunner::TriggerIfDetected() {
    if (!running_.load(std::memory_order_acquire) || !enabled_.load(std::memory_order_acquire)) return;
    last_trigger_sec_.store(MonotonicSec(), std::memory_order_release);
    if (active_burst_.exchange(true, std::memory_order_acq_rel)) return;

    std::lock_guard<std::mutex> lk(wakeMu_);
    if (!worker_.joinable()) {
        worker_ = std::thread(&MysteryBoxRunner::WorkerLoop, this);
    }
    wakeCv_.notify_all();
}

void MysteryBoxRunner::WorkerLoop() {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    auto sleepSec = [&](double sec) {
        if (sec <= 0.0005) return;
        if (timer) {
            LARGE_INTEGER due{};
            due.QuadPart = -(LONGLONG)(sec * 10000000.0);
            if (due.QuadPart < 0 && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer, INFINITE);
                return;
            }
        }
        Sleep((DWORD)std::max(1.0, std::floor(sec * 1000.0)));
    };

    while (running_.load(std::memory_order_acquire)) {
        if (!active_burst_.load(std::memory_order_acquire) || !enabled_.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lk(wakeMu_);
            wakeCv_.wait_for(lk, std::chrono::milliseconds(500), [&] {
                return !running_.load(std::memory_order_acquire) ||
                       (active_burst_.load(std::memory_order_acquire) && enabled_.load(std::memory_order_acquire));
            });
            continue;
        }

        LogInfo("MysteryBoxRunner: entering 60 FPS tracking burst");
        MysteryBoxEngine engine;
        BurstBgraCapturer cap;
        RgbaImage frame;
        int capSrcW = 0, capSrcH = 0;
        bool capReady = false;
        double nextTick = MonotonicSec();

        while (running_.load(std::memory_order_acquire) &&
               enabled_.load(std::memory_order_acquire) &&
               active_burst_.load(std::memory_order_acquire)) {
            double now = MonotonicSec();
            // Exit burst once LiveWatchLoop stops seeing Mystery Box for > 6 seconds (after Ready) or > 12s while waiting
            double sinceTrigger = now - last_trigger_sec_.load(std::memory_order_acquire);
            auto stCur = engine.GetState();
            double staleLimit = (stCur.phase == MysteryPhase::Ready) ? 6.0 : 12.0;
            if (engine.IsFinished() || sinceTrigger > staleLimit) {
                break;
            }

            DotaWindowInfo win{};
            if (!InspectDotaWindow(win) || win.iconic || !win.foreground || !win.unobscured) {
                sleepSec(0.05);
                continue;
            }
            int sw = (int)(win.client_rect.right - win.client_rect.left);
            int sh = (int)(win.client_rect.bottom - win.client_rect.top);
            if (sw < 320 || sh < 200) {
                sleepSec(0.05);
                continue;
            }
            if (!capReady || sw != capSrcW || sh != capSrcH) {
                int dh = std::min(sh, 536);
                int dw = std::max(320, ((int)std::lround((double)sw * dh / sh)) & ~1);
                capReady = cap.Init(win.client_rect, dw, dh);
                capSrcW = sw;
                capSrcH = sh;
                if (!capReady) {
                    sleepSec(0.10);
                    continue;
                }
            }

            double waitS = nextTick - MonotonicSec();
            if (waitS > 0.0005) sleepSec(std::min(waitS, 0.025));

            double fnow = MonotonicSec();
            if (cap.Grab(win.client_rect, frame)) {
                if (engine.ProcessFrame(frame, fnow)) {
                    PublishState(engine.GetState());
                }
            }
            // Pace at 60 FPS during active reveal/shuffle, drop to 15 FPS once Ready (just watching opened boxes!)
            double interval = (engine.GetState().phase == MysteryPhase::Ready) ? (1.0 / 15.0) : (1.0 / 60.0);
            nextTick += interval;
            if (fnow - nextTick > 0.10) nextTick = fnow + interval;
        }

        cap.Reset();
        active_burst_.store(false, std::memory_order_release);
        MysteryBoxState cleared;
        PublishState(cleared);
        LogInfo("MysteryBoxRunner: burst finished, returning to idle (0% CPU)");
    }

    if (timer) CloseHandle(timer);
}

}  // namespace dh
