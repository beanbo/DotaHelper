#include "box_overlay.h"

#include "capture.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dh {

namespace {

constexpr UINT_PTR kOverlayCheckTimer = 4101;
constexpr DWORD kWdaExcludeFromCapture = 0x00000011;  // Windows 10 2004+ / Windows 11

inline float SdfRoundRect(float px, float py, float cx, float cy, float hx, float hy, float r) {
    float qx = std::fabs(px - cx) - (hx - r);
    float qy = std::fabs(py - cy) - (hy - r);
    float ox = std::max(qx, 0.0f);
    float oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

inline uint32_t PackPremul(uint8_t r, uint8_t g, uint8_t b, float a) {
    a = std::clamp(a, 0.0f, 1.0f);
    uint32_t ia = (uint32_t)std::lround(a * 255.0f);
    uint32_t pr = (r * ia + 127) / 255;
    uint32_t pg = (g * ia + 127) / 255;
    uint32_t pb = (b * ia + 127) / 255;
    return (ia << 24) | (pr << 16) | (pg << 8) | pb;
}

inline uint32_t CompositeOverPremul(uint32_t dst, uint32_t src) {
    uint32_t sa = src >> 24;
    if (sa == 0) return dst;
    if (sa == 255) return src;
    uint32_t inv = 255 - sa;
    uint32_t da = dst >> 24;
    uint32_t dr = (dst >> 16) & 0xff, dg = (dst >> 8) & 0xff, db = dst & 0xff;
    uint32_t sr = (src >> 16) & 0xff, sg = (src >> 8) & 0xff, sb = src & 0xff;
    uint32_t oa = sa + (da * inv + 127) / 255;
    uint32_t or_ = std::min<uint32_t>(255, sr + (dr * inv + 127) / 255);
    uint32_t og = std::min<uint32_t>(255, sg + (dg * inv + 127) / 255);
    uint32_t ob = std::min<uint32_t>(255, sb + (db * inv + 127) / 255);
    return (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

// Draws an anti-aliased rounded pill badge with crisp GDI-antialiased text into a 32bpp premultiplied BGRA canvas.
void DrawPillBadge(uint32_t* canvas, int cw, int ch,
                   float cx, float cy, int bw, int bh, float radius,
                   uint32_t fillRgb, float fillAlpha,
                   uint32_t borderRgb, float borderW,
                   const std::wstring& label, uint32_t textRgb, float fontPx,
                   bool strongGlow = false) {
    if (!canvas || bw <= 4 || bh <= 4) return;
    int x0 = (int)std::lround(cx - bw * 0.5f);
    int y0 = (int)std::lround(cy - bh * 0.5f);

    // 1. Optional soft outer glow for high-priority boxes (Life / Tome)
    if (strongGlow) {
        int pad = 6;
        int gx0 = std::max(0, x0 - pad), gy0 = std::max(0, y0 - pad);
        int gx1 = std::min(cw, x0 + bw + pad), gy1 = std::min(ch, y0 + bh + pad);
        float br = (float)((borderRgb >> 16) & 0xff);
        float bg = (float)((borderRgb >> 8) & 0xff);
        float bb = (float)(borderRgb & 0xff);
        float pcx = x0 + bw * 0.5f, pcy = y0 + bh * 0.5f;
        float hx = bw * 0.5f, hy = bh * 0.5f;
        for (int y = gy0; y < gy1; y++) {
            uint32_t* row = canvas + (size_t)y * cw;
            for (int x = gx0; x < gx1; x++) {
                float d = SdfRoundRect(x + 0.5f, y + 0.5f, pcx, pcy, hx, hy, radius);
                if (d > 0.0f && d < (float)pad) {
                    float t = 1.0f - d / (float)pad;
                    float ga = t * t * 0.42f;
                    row[x] = CompositeOverPremul(row[x], PackPremul((uint8_t)br, (uint8_t)bg, (uint8_t)bb, ga));
                }
            }
        }
    }

    // 2. Render opaque fill + anti-aliased text into a tiny local scratch 32bpp DIB so GDI text alpha never zeroes out!
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = bw;
    bmi.bmiHeader.biHeight = -bh;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* scratch = nullptr;
    HDC sdc = CreateCompatibleDC(nullptr);
    HBITMAP sbmp = sdc ? CreateDIBSection(sdc, &bmi, DIB_RGB_COLORS, (void**)&scratch, nullptr, 0) : nullptr;
    if (!sdc || !sbmp || !scratch) {
        if (sbmp) DeleteObject(sbmp);
        if (sdc) DeleteDC(sdc);
        return;
    }
    HGDIOBJ oldB = SelectObject(sdc, sbmp);

    const uint32_t fillPix = fillRgb & 0x00ffffffu;
    for (int i = 0; i < bw * bh; i++) scratch[i] = fillPix;

    if (!label.empty()) {
        LOGFONTW lf{};
        lf.lfHeight = -std::max(10, (int)std::lround(fontPx));
        lf.lfWeight = FW_BOLD;
        lf.lfQuality = ANTIALIASED_QUALITY;
        wcsncpy_s(lf.lfFaceName, L"Segoe UI", _TRUNCATE);
        HFONT hf = CreateFontIndirectW(&lf);
        HGDIOBJ oldF = hf ? SelectObject(sdc, hf) : nullptr;
        SetBkMode(sdc, TRANSPARENT);

        // Subtle 1px drop shadow for readability
        RECT trShadow{1, 1, bw + 1, bh + 1};
        SetTextColor(sdc, RGB(0, 0, 0));
        DrawTextW(sdc, label.c_str(), (int)label.size(), &trShadow,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        RECT tr{0, 0, bw, bh};
        SetTextColor(sdc, RGB((textRgb >> 16) & 0xff, (textRgb >> 8) & 0xff, textRgb & 0xff));
        DrawTextW(sdc, label.c_str(), (int)label.size(), &tr,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        GdiFlush();
        if (oldF) SelectObject(sdc, oldF);
        if (hf) DeleteObject(hf);
    }

    // 3. Composite scratch pill onto main overlay DIB with SDF rounded-rect mask + crisp stroke border
    const uint8_t bdR = (uint8_t)((borderRgb >> 16) & 0xff);
    const uint8_t bdG = (uint8_t)((borderRgb >> 8) & 0xff);
    const uint8_t bdB = (uint8_t)(borderRgb & 0xff);
    const float hx = bw * 0.5f, hy = bh * 0.5f;
    const float rad = std::min(radius, std::min(hx, hy));

    int sy0 = std::max(0, -y0);
    int sy1 = std::min(bh, ch - y0);
    int sx0 = std::max(0, -x0);
    int sx1 = std::min(bw, cw - x0);

    for (int sy = sy0; sy < sy1; sy++) {
        uint32_t* dstRow = canvas + (size_t)(y0 + sy) * cw;
        const uint32_t* srcRow = scratch + (size_t)sy * bw;
        for (int sx = sx0; sx < sx1; sx++) {
            float d = SdfRoundRect(sx + 0.5f, sy + 0.5f, hx, hy, hx - 0.5f, hy - 0.5f, rad);
            float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (cov <= 0.001f) continue;

            // Inner border blend
            float borderCov = 0.0f;
            if (borderW > 0.0f) {
                float dIn = d + borderW;
                borderCov = std::clamp(dIn + 0.5f, 0.0f, 1.0f);
            }

            uint32_t sp = srcRow[sx];
            uint8_t sr = (uint8_t)((sp >> 16) & 0xff);
            uint8_t sg = (uint8_t)((sp >> 8) & 0xff);
            uint8_t sb = (uint8_t)(sp & 0xff);

            // Blend border over pill content
            uint8_t r = (uint8_t)std::lround(sr * (1.0f - borderCov) + bdR * borderCov);
            uint8_t g = (uint8_t)std::lround(sg * (1.0f - borderCov) + bdG * borderCov);
            uint8_t b = (uint8_t)std::lround(sb * (1.0f - borderCov) + bdB * borderCov);
            float a = cov * (fillAlpha * (1.0f - borderCov) + std::min(1.0f, fillAlpha + 0.12f) * borderCov);
            dstRow[x0 + sx] = CompositeOverPremul(dstRow[x0 + sx], PackPremul(r, g, b, a));
        }
    }

    SelectObject(sdc, oldB);
    DeleteObject(sbmp);
    DeleteDC(sdc);
}

}  // namespace

BoxOverlayWindow::~BoxOverlayWindow() {
    Destroy();
}

void BoxOverlayWindow::Init(HINSTANCE hInst) {
    hInst_ = hInst;
}

void BoxOverlayWindow::Destroy() {
    HideAndReleaseBuffers();
    if (hwnd_) {
        SetIgnoredOverlayWindow(nullptr);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool BoxOverlayWindow::EnsureWindow() {
    if (hwnd_) return true;
    if (!hInst_) hInst_ = GetModuleHandleW(nullptr);
    if (!classRegistered_) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = hInst_;
        wc.lpszClassName = L"DotaHelper.BoxOverlay";
        if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            classRegistered_ = true;
        }
    }
    DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, L"DotaHelper.BoxOverlay", L"DotaHelper Overlay",
                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hInst_, this);
    if (!hwnd_) return false;

    // Exclude overlay from DXGI / GDI capture so our own 60 FPS tracker and video recorder NEVER see our badges!
    captureExcluded_ = SetWindowDisplayAffinity(hwnd_, kWdaExcludeFromCapture) != FALSE;
    if (!captureExcluded_) {
        LogInfo("BoxOverlay: WDA_EXCLUDEFROMCAPTURE unavailable on this OS build; overlay deferred until shuffle completes");
    }
    SetIgnoredOverlayWindow(hwnd_);
    return true;
}

void BoxOverlayWindow::HideAndReleaseBuffers() {
    if (hwnd_) {
        KillTimer(hwnd_, kOverlayCheckTimer);
        if (visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
    }
    if (memDc_) {
        if (oldBmp_) SelectObject(memDc_, oldBmp_);
        if (dib_) DeleteObject(dib_);
        DeleteDC(memDc_);
        memDc_ = nullptr;
        dib_ = nullptr;
        oldBmp_ = nullptr;
        bits_ = nullptr;
        dibW_ = 0;
        dibH_ = 0;
    }
    lastRect_ = RECT{};
}

void BoxOverlayWindow::EnsureDib(int w, int h) {
    if (memDc_ && dib_ && bits_ && dibW_ == w && dibH_ == h) return;
    if (memDc_) {
        if (oldBmp_) SelectObject(memDc_, oldBmp_);
        if (dib_) DeleteObject(dib_);
        DeleteDC(memDc_);
        memDc_ = nullptr;
        dib_ = nullptr;
        oldBmp_ = nullptr;
        bits_ = nullptr;
        dibW_ = 0;
        dibH_ = 0;
    }
    if (w <= 0 || h <= 0 || w > 8192 || h > 4320) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    memDc_ = CreateCompatibleDC(nullptr);
    if (!memDc_) return;
    dib_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, (void**)&bits_, nullptr, 0);
    if (!dib_ || !bits_) {
        DeleteDC(memDc_);
        memDc_ = nullptr;
        dib_ = nullptr;
        bits_ = nullptr;
        return;
    }
    oldBmp_ = SelectObject(memDc_, dib_);
    dibW_ = w;
    dibH_ = h;
}

void BoxOverlayWindow::Update(const MysteryBoxState& state, bool enabled, Lang lang) {
    state_ = state;
    enabled_ = enabled;
    lang_ = lang;

    const bool wantActive = enabled_ && state_.active && state_.phase != MysteryPhase::Idle;
    if (!wantActive) {
        HideAndReleaseBuffers();
        return;
    }
    if (!EnsureWindow()) return;
    SetTimer(hwnd_, kOverlayCheckTimer, 250, nullptr);
    SyncVisibilityAndRender(true);
}

void BoxOverlayWindow::SyncVisibilityAndRender(bool forceRedraw) {
    if (!hwnd_) return;
    const bool wantActive = enabled_ && state_.active && state_.phase != MysteryPhase::Idle;
    if (!wantActive) {
        HideAndReleaseBuffers();
        return;
    }

    // Safety on legacy Windows 10 (<2004): never render over the arena while boxes are still shuffling
    if (!captureExcluded_ && !state_.shuffle_done) {
        if (visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        return;
    }

    DotaWindowInfo win{};
    if (!InspectDotaWindow(win) || !win.hwnd || win.iconic || !win.foreground) {
        if (visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        return;
    }

    int w = win.client_rect.right - win.client_rect.left;
    int h = win.client_rect.bottom - win.client_rect.top;
    if (w < 320 || h < 200) {
        if (visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        return;
    }

    bool rectChanged = (win.client_rect.left != lastRect_.left || win.client_rect.top != lastRect_.top ||
                        win.client_rect.right != lastRect_.right || win.client_rect.bottom != lastRect_.bottom);

    if (!forceRedraw && !rectChanged && visible_) return;

    EnsureDib(w, h);
    if (!memDc_ || !bits_) return;
    lastRect_ = win.client_rect;

    RenderIntoDib(w, h);

    if (!visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd_, HWND_TOPMOST, win.client_rect.left, win.client_rect.top, w, h,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        visible_ = true;
    }

    POINT ptDst{win.client_rect.left, win.client_rect.top};
    POINT ptSrc{0, 0};
    SIZE sz{w, h};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    HDC screenDc = GetDC(nullptr);
    UpdateLayeredWindow(hwnd_, screenDc, &ptDst, &sz, memDc_, &ptSrc, 0, &bf, ULW_ALPHA);
    if (screenDc) ReleaseDC(nullptr, screenDc);
}

void BoxOverlayWindow::RenderIntoDib(int w, int h) {
    // 100% transparent background
    std::memset(bits_, 0, (size_t)w * h * 4);

    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.5f);

    // 1. Top status pill just below the "SIDESHOW" banner
    std::string bannerTxt;
    uint32_t bannerFill = 0x121826;
    uint32_t bannerBorder = 0xfbbf24;
    uint32_t bannerTextCol = 0xf8fafc;

    if (state_.phase == MysteryPhase::WaitingReveal || state_.phase == MysteryPhase::Revealing) {
        bannerTxt = Tr(lang_, "ИГРА В ЯЩИКИ · ЗАПОМИНАЕМ НАГРАДЫ...",
                       "MYSTERY SHUFFLE · MEMORIZING REWARDS...",
                       "神秘宝箱 · 正在记忆奖励...",
                       "神秘寶箱 · 正在記憶獎勵...");
        bannerFill = 0x261d0c;
        bannerBorder = 0xfbbf24;
    } else if (state_.phase == MysteryPhase::WaitingBoxes) {
        bannerTxt = Tr(lang_, "ИГРА В ЯЩИКИ · НАГРАДЫ ЗАПОМНЕНЫ (24/24)",
                       "MYSTERY SHUFFLE · 24/24 MEMORIZED",
                       "神秘宝箱 · 已记忆全部 24 个奖励",
                       "神秘寶箱 · 已記憶全部 24 個獎勵");
        bannerFill = 0x102536;
        bannerBorder = 0x38bdf8;
    } else if (state_.phase == MysteryPhase::Shuffling) {
        char buf[128];
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "ПЕРЕМЕШИВАНИЕ · ШАГ %d / %d",
                    "SHUFFLING · STEP %d / %d",
                    "洗牌追踪 · 第 %d / %d 步",
                    "洗牌追蹤 · 第 %d / %d 步"),
                 state_.shuffle_step, state_.total_shuffles);
        bannerTxt = buf;
        bannerFill = 0x102536;
        bannerBorder = 0x38bdf8;
    } else if (state_.phase == MysteryPhase::Ready) {
        char buf[160];
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "КАРТА ГОТОВА · ♥%d  ★%d  500×%d",
                    "MAP READY · ♥%d  ★%d  500×%d",
                    "地图就绪 · ♥%d  ★%d  500×%d",
                    "地圖就緒 · ♥%d  ★%d  500×%d"),
                 state_.remaining_life, state_.remaining_tomes, state_.remaining_big);
        bannerTxt = buf;
        bannerFill = 0x0b291e;
        bannerBorder = 0x34d399;
        bannerTextCol = 0xd1fae5;
    }

    if (!bannerTxt.empty()) {
        int bw = (int)std::lround(std::clamp((float)bannerTxt.size() * 8.2f + 34.0f, 220.0f, 440.0f) * s);
        int bh = (int)std::lround(30.0f * s);
        DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 11.0f * s,
                      bannerFill, 0.90f, bannerBorder, 2.0f * s,
                      Utf8ToWide(bannerTxt), bannerTextCol, 13.5f * s, false);
    }

    // 2. Render 24 box badges directly on box lids once map is ready
    if (!state_.map_ready) return;

    for (int i = 0; i < 24; i++) {
        const auto& cell = state_.cells[i];
        if (cell.reward == MysteryReward::Unknown) continue;
        float bx = cell.norm_x * (float)w;
        float by = cell.norm_y * (float)h;
        if (bx < 10.0f || bx > w - 10.0f || by < 10.0f || by > h - 10.0f) continue;

        if (cell.opened) {
            int pw = (int)std::lround(30.0f * s);
            int ph = (int)std::lround(20.0f * s);
            DrawPillBadge(bits_, w, h, bx, by, pw, ph, 7.0f * s,
                          0x121722, 0.42f, 0x475569, 1.2f * s,
                          L"✓", 0x94a3b8, 12.0f * s, false);
            continue;
        }

        // During shuffling, show slightly softer pills so player can still watch movement if desired;
        // once Ready, show vivid crisp pills!
        const float phaseAlpha = state_.shuffle_done ? 1.0f : 0.78f;

        switch (cell.reward) {
            case MysteryReward::Life: {
                std::wstring lbl = Utf8ToWide(Tr(lang_, "♥ ЖИЗНЬ", "♥ LIFE", "♥ 生命", "♥ 生命"));
                int pw = (int)std::lround(74.0f * s);
                int ph = (int)std::lround(28.0f * s);
                DrawPillBadge(bits_, w, h, bx, by, pw, ph, 9.0f * s,
                              0x6b0f26, 0.94f * phaseAlpha, 0xff4d7d, 2.4f * s,
                              lbl, 0xffffff, 13.5f * s, state_.shuffle_done);
                break;
            }
            case MysteryReward::Tome: {
                std::wstring lbl = Utf8ToWide(Tr(lang_, "★ ТОМ", "★ TOME", "★ 宝典", "★ 寶典"));
                int pw = (int)std::lround(64.0f * s);
                int ph = (int)std::lround(26.0f * s);
                DrawPillBadge(bits_, w, h, bx, by, pw, ph, 8.5f * s,
                              0x0c3152, 0.92f * phaseAlpha, 0x38bdf8, 2.1f * s,
                              lbl, 0xe0f2fe, 13.0f * s, state_.shuffle_done);
                break;
            }
            case MysteryReward::Big500: {
                int pw = (int)std::lround(50.0f * s);
                int ph = (int)std::lround(23.0f * s);
                DrawPillBadge(bits_, w, h, bx, by, pw, ph, 8.0f * s,
                              0x38270a, 0.88f * phaseAlpha, 0xfbbf24, 1.8f * s,
                              L"500", 0xfef3c7, 13.0f * s, false);
                break;
            }
            case MysteryReward::Small150: {
                int pw = (int)std::lround(40.0f * s);
                int ph = (int)std::lround(19.0f * s);
                DrawPillBadge(bits_, w, h, bx, by, pw, ph, 6.5f * s,
                              0x151c29, 0.66f * phaseAlpha, 0x475569, 1.2f * s,
                              L"150", 0x94a3b8, 11.0f * s, false);
                break;
            }
            default:
                break;
        }
    }
}

LRESULT CALLBACK BoxOverlayWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    BoxOverlayWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = (CREATESTRUCTW*)lp;
        self = (BoxOverlayWindow*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        self->hwnd_ = hwnd;
    } else {
        self = (BoxOverlayWindow*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT BoxOverlayWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kOverlayCheckTimer) {
                SyncVisibilityAndRender(false);
            }
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, kOverlayCheckTimer);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace dh
