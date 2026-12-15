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

// Compact 60 FPS BGRA capturer for sideshow tracking bursts (DXGI GPU crop+scale primary, GDI StretchBlt fallback).
class BurstBgraCapturer {
public:
    BurstBgraCapturer();
    ~BurstBgraCapturer();
    BurstBgraCapturer(const BurstBgraCapturer&) = delete;
    BurstBgraCapturer& operator=(const BurstBgraCapturer&) = delete;

    bool Init(const RECT& clientRect, int dstW, int dstH);
    bool Grab(const RECT& clientRect, RgbaImage& out);
    void Reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace dh
