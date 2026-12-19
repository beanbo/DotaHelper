#pragma once

#include "common.h"
#include <memory>

namespace dh {

struct CaptureFrame {
    RgbaImage img;
    std::string source;  // "dota2_window" | "primary_monitor" | "uploaded_image"
};

struct DotaWindowInfo {
    HWND hwnd = nullptr;
    RECT client_rect{};      // screen coords clamped to virtual screen
    bool iconic = false;
    bool foreground = false;
    bool unobscured = false; // visible, non-iconic, no other visible non-cloaked window overlaps client_rect
};

bool FindDotaRect(RECT& outRect);
bool InspectDotaWindow(DotaWindowInfo& out);
bool IsDotaRunning();
void SetIgnoredOverlayWindow(HWND hwnd);
RgbaImage CompactUltrawideDota(const RgbaImage& src);

// Windows capture of the foreground game region; manual game capture targets the game window.
bool CaptureDotaFrame(RgbaImage& outImg, bool smartCrop = true);
bool CaptureScreen(const std::string& mode, bool smartCrop, CaptureFrame& out);
bool SaveScanJpeg(const RgbaImage& img, const std::string& scanId, std::vector<uint8_t>& outJpeg, int maxW = 1280, int quality = 82);

// Shared DXGI BGRA frame tap: lets VideoRecorder share its single process-wide IDXGIOutputDuplication
// with MysteryBoxRunner / SideshowAssistRunner at up to 120 FPS (avoids Windows E_INVALIDARG 0x80070057 GDI fallback).
struct SharedDxgiTapRequest {
    bool active = false;
    int dst_w = 0;
    int dst_h = 0;
    bool high_rate_120 = false;
};
void SetSharedDxgiProviderActive(bool active);
bool IsSharedDxgiProviderActive();
SharedDxgiTapRequest GetSharedDxgiTapRequest();
void PublishSharedDxgiBgra(const RgbaImage& img, double timestampSec);
uint64_t AcquireSharedDxgiTapConsumer(int dstW, int dstH, bool highRate120);
void UpdateSharedDxgiTapConsumer(uint64_t token, int dstW, int dstH, bool highRate120);
void ReleaseSharedDxgiTapConsumer(uint64_t token);
void SetSharedDxgiTapConsumer(bool active, int dstW, int dstH, bool highRate120);
bool WaitSharedDxgiBgra(RgbaImage& out, uint64_t& inOutSeq, double& outTsSec, int timeoutMs);

// Compact 60-120 FPS BGRA capturer for sideshow tracking bursts (Shared DXGI / Direct DXGI primary, GDI StretchBlt fallback).
class BurstBgraCapturer {
public:
    BurstBgraCapturer();
    ~BurstBgraCapturer();
    BurstBgraCapturer(const BurstBgraCapturer&) = delete;
    BurstBgraCapturer& operator=(const BurstBgraCapturer&) = delete;

    bool Init(const RECT& clientRect, int dstW, int dstH, bool highRate120 = false);
    void SetHighRate(bool highRate120);
    bool Grab(const RECT& clientRect, RgbaImage& out);
    // Waits up to waitMs for a genuinely NEW presented frame (never returns stale duplicates on DXGI).
    bool GrabNew(const RECT& clientRect, RgbaImage& out, double& outTsSec, int waitMs = 10);
    const char* BackendName() const;
    void Reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace dh
