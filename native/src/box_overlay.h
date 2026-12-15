#pragma once

#include "common.h"
#include "mystery_box.h"

namespace dh {

// Click-through, capture-excluded (WDA_EXCLUDEFROMCAPTURE) topmost layered overlay
// that projects the live 6x4 Mystery Shuffle map directly onto Dota 2 box lids.
// Lazily allocates its HWND & DIB only while a Mystery Shuffle round is active (0 MB idle).
class BoxOverlayWindow {
public:
    BoxOverlayWindow() = default;
    ~BoxOverlayWindow();

    void Init(HINSTANCE hInst);
    void Destroy();

    // Safe to call from main UI thread whenever MysteryBoxState or settings change.
    void Update(const MysteryBoxState& state, bool enabled, Lang lang);

private:
    bool EnsureWindow();
    void HideAndReleaseBuffers();
    void EnsureDib(int w, int h);
    void SyncVisibilityAndRender(bool forceRedraw);
    void RenderIntoDib(int w, int h);

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    bool classRegistered_ = false;
    bool captureExcluded_ = false;
    bool visible_ = false;

    MysteryBoxState state_{};
    bool enabled_ = true;
    Lang lang_ = Lang::En;

    RECT lastRect_{};
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint32_t* bits_ = nullptr;
    int dibW_ = 0;
    int dibH_ = 0;
};

}  // namespace dh
