#pragma once

#include "advisor.h"
#include "common.h"
#include "mystery_box.h"
#include "sideshow_assist.h"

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

    // Safe to call from main UI thread whenever MysteryBoxState, SideshowAssistState, AdvisorOverlayState, or settings change.
    void Update(const MysteryBoxState& state, const SideshowAssistState& assist,
                const AdvisorOverlayState& advisor,
                bool sideshowEnabled, bool advisorEnabled, Lang lang);
    void Update(const MysteryBoxState& state, const SideshowAssistState& assist, bool enabled, Lang lang) {
        Update(state, assist, AdvisorOverlayState{}, enabled, false, lang);
    }
    void Update(const MysteryBoxState& state, bool enabled, Lang lang) {
        Update(state, SideshowAssistState{}, AdvisorOverlayState{}, enabled, false, lang);
    }

private:
    bool EnsureWindow();
    void HideAndReleaseBuffers();
    void EnsureDib(int w, int h);
    void SyncVisibilityAndRender(bool forceRedraw);
    void RenderIntoDib(int w, int h);
    void RenderMysteryBox(int w, int h);
    void RenderHeroCannonball(int w, int h);
    void RenderRollingGlobe(int w, int h);
    void RenderUnicycleDerby(int w, int h);
    void RenderBalanceAct(int w, int h);
    void RenderBigTopBrawl(int w, int h);
    void RenderAdvisorOverlay(int w, int h);

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    bool classRegistered_ = false;
    bool captureExcluded_ = false;
    bool visible_ = false;

    MysteryBoxState state_{};
    SideshowAssistState assist_{};
    AdvisorOverlayState advisor_{};
    bool enabled_ = true;
    bool advisorEnabled_ = true;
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
