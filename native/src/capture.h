#pragma once

#include "common.h"

namespace dh {

struct CaptureFrame {
    RgbaImage img;
    std::string source;  // "dota2_window" | "primary_monitor" | "uploaded_image"
};

bool FindDotaRect(RECT& outRect);
bool IsDotaRunning();
RgbaImage CompactUltrawideDota(const RgbaImage& src);

// Windows capture of the foreground game region; manual game capture targets the game window.
bool CaptureDotaFrame(RgbaImage& outImg, bool smartCrop = true);
bool CaptureScreen(const std::string& mode, bool smartCrop, CaptureFrame& out);
bool SaveScanJpeg(const RgbaImage& img, const std::string& scanId, std::vector<uint8_t>& outJpeg, int maxW = 1280, int quality = 82);

}  // namespace dh
