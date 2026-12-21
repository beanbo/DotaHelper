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

// Measures exact pixel width of a single-line Segoe UI Bold label so pills never clip or bloat.
int MeasurePillTextWidth(const std::wstring& label, float fontPx) {
    if (label.empty()) return 0;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return (int)std::lround((float)label.size() * fontPx * 0.62f);
    LOGFONTW lf{};
    lf.lfHeight = -std::max(10, (int)std::lround(fontPx));
    lf.lfWeight = FW_BOLD;
    lf.lfQuality = ANTIALIASED_QUALITY;
    wcsncpy_s(lf.lfFaceName, L"Segoe UI", _TRUNCATE);
    HFONT hf = CreateFontIndirectW(&lf);
    HGDIOBJ oldF = hf ? SelectObject(dc, hf) : nullptr;
    RECT rc{0, 0, 0, 0};
    DrawTextW(dc, label.c_str(), (int)label.size(), &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    if (oldF) SelectObject(dc, oldF);
    if (hf) DeleteObject(hf);
    DeleteDC(dc);
    return std::max(0, (int)(rc.right - rc.left));
}

// Draws an anti-aliased rounded pill badge with crisp GDI-antialiased text into a 32bpp premultiplied BGRA canvas.
void DrawPillBadge(uint32_t* canvas, int cw, int ch,
                   float cx, float cy, int bw, int bh, float radius,
                   uint32_t fillRgb, float fillAlpha,
                   uint32_t borderRgb, float borderW,
                   const std::wstring& label, uint32_t textRgb, float fontPx,
                   bool strongGlow = false) {
    if (!canvas || bw <= 4 || bh <= 4 || cw <= 16 || ch <= 16) return;
    bw = std::min(bw, cw - 8);
    bh = std::min(bh, ch - 8);
    cx = std::clamp(cx, bw * 0.5f + 4.0f, (float)cw - bw * 0.5f - 4.0f);
    cy = std::clamp(cy, bh * 0.5f + 4.0f, (float)ch - bh * 0.5f - 4.0f);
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

// Draws a minimal, borderless, background-free Dota 2 HUD-style Net Worth readout:
// a crisp 3D vector gold coin on the left + thin anti-aliased digits with a subtle drop shadow.
void DrawDota5v5HudNetWorth(uint32_t* canvas, int cw, int ch,
                            float leftX, float centerY, const std::wstring& digits, float pp) {
    if (!canvas || digits.empty() || cw <= 16 || ch <= 16) return;

    // 1. Crisp SDF 3D golden coin icon (aligned vertically with top-left Dota 2 menu icons)
    const float r = std::max(5.0f, 6.1f * pp);
    const float coinCx = leftX + r;
    const float coinCy = centerY;
    const float shOffX = std::max(0.8f, 0.9f * pp);
    const float shOffY = std::max(1.0f, 1.2f * pp);
    {
        int x0 = std::max(0, (int)std::floor(coinCx - r - 3.0f * pp));
        int x1 = std::min(cw, (int)std::ceil(coinCx + r + 3.0f * pp));
        int y0 = std::max(0, (int)std::floor(coinCy - r - 3.0f * pp));
        int y1 = std::min(ch, (int)std::ceil(coinCy + r + 3.0f * pp));
        for (int y = y0; y < y1; y++) {
            uint32_t* row = canvas + (size_t)y * cw;
            float py = y + 0.5f;
            for (int x = x0; x < x1; x++) {
                float px = x + 0.5f;
                // Soft dark drop shadow behind coin
                float ds = std::hypot(px - (coinCx + shOffX), py - (coinCy + shOffY)) - (r + 0.4f * pp);
                if (ds < 1.8f * pp) {
                    float t = std::clamp(1.0f - (ds + 0.5f * pp) / (2.3f * pp), 0.0f, 1.0f);
                    float sa = t * t * 0.55f;
                    if (sa > 0.003f) row[x] = CompositeOverPremul(row[x], PackPremul(0, 0, 0, sa));
                }
                // Coin body with subtle top-left lighting, rim, and inner embossed ring
                float dx = px - coinCx, dy = py - coinCy;
                float dist = std::hypot(dx, dy);
                float cov = std::clamp(r + 0.5f - dist, 0.0f, 1.0f);
                if (cov <= 0.003f) continue;

                float nx = dx / r, ny = dy / r;
                float light = std::clamp(0.55f - 0.38f * nx - 0.42f * ny, 0.0f, 1.0f);
                float cr = 196.0f + 56.0f * light;
                float cg = 138.0f + 78.0f * light;
                float cb = 24.0f + 72.0f * light;

                // Outer rim darkening
                if (dist > r - 1.15f * pp) {
                    float rt = std::clamp((dist - (r - 1.15f * pp)) / (1.15f * pp), 0.0f, 1.0f);
                    cr = cr * (1.0f - 0.34f * rt);
                    cg = cg * (1.0f - 0.36f * rt);
                    cb = cb * (1.0f - 0.40f * rt);
                }
                // Subtle inner embossed ring (at 64% radius)
                float ringD = std::fabs(dist - r * 0.64f);
                if (ringD < 0.75f * pp) {
                    float rt = (1.0f - ringD / (0.75f * pp)) * 0.22f;
                    float sign = (nx + ny < 0.0f) ? 1.0f : -1.0f;
                    cr = std::clamp(cr + sign * 42.0f * rt, 0.0f, 255.0f);
                    cg = std::clamp(cg + sign * 38.0f * rt, 0.0f, 255.0f);
                    cb = std::clamp(cb + sign * 28.0f * rt, 0.0f, 255.0f);
                }
                // Soft specular glint top-left
                float specD = std::hypot(nx + 0.28f, ny + 0.30f);
                if (specD < 0.42f) {
                    float sp = (1.0f - specD / 0.42f);
                    sp = sp * sp * 0.42f;
                    cr = cr + (255.0f - cr) * sp;
                    cg = cg + (248.0f - cg) * sp;
                    cb = cb + (214.0f - cb) * sp;
                }
                row[x] = CompositeOverPremul(row[x], PackPremul((uint8_t)std::lround(cr),
                                                                (uint8_t)std::lround(cg),
                                                                (uint8_t)std::lround(cb), cov * 0.96f));
            }
        }
    }

    // 2. Thin, refined Dota-style anti-aliased digits (Segoe UI Normal 400, zero box, zero border, soft drop shadow)
    const int fontH = std::max(12, (int)std::lround(15.2f * pp));
    HDC sdc = CreateCompatibleDC(nullptr);
    if (!sdc) return;
    LOGFONTW lf{};
    lf.lfHeight = -fontH;
    lf.lfWeight = FW_NORMAL;
    lf.lfQuality = ANTIALIASED_QUALITY;
    wcsncpy_s(lf.lfFaceName, L"Segoe UI", _TRUNCATE);
    HFONT hf = CreateFontIndirectW(&lf);
    HGDIOBJ oldF = hf ? SelectObject(sdc, hf) : nullptr;

    RECT calcRc{0, 0, 0, 0};
    DrawTextW(sdc, digits.c_str(), (int)digits.size(), &calcRc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    const int bw = std::max(8, (int)(calcRc.right - calcRc.left) + 6);
    const int bh = std::max(12, (int)(calcRc.bottom - calcRc.top) + 4);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = bw;
    bmi.bmiHeader.biHeight = -bh;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* scratch = nullptr;
    HBITMAP sbmp = CreateDIBSection(sdc, &bmi, DIB_RGB_COLORS, (void**)&scratch, nullptr, 0);
    if (sbmp && scratch) {
        HGDIOBJ oldB = SelectObject(sdc, sbmp);
        std::memset(scratch, 0, (size_t)bw * bh * 4);
        SetBkMode(sdc, TRANSPARENT);
        SetTextColor(sdc, RGB(255, 255, 255));
        RECT tr{2, 2, bw, bh};
        DrawTextW(sdc, digits.c_str(), (int)digits.size(), &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();

        const int tx0 = (int)std::lround(coinCx + r + 5.0f * pp) - 2;
        const int ty0 = (int)std::lround(centerY - bh * 0.5f) - 1;
        const int sdx = std::max(1, (int)std::lround(1.0f * pp));
        const int sdy = std::max(1, (int)std::lround(1.1f * pp));

        // Pass A: subtle dark drop shadow behind every glyph (keeps thin numbers crisp over bright marble/spells)
        for (int sy = 0; sy < bh; sy++) {
            int dy = ty0 + sy + sdy;
            if (dy < 0 || dy >= ch) continue;
            uint32_t* dstRow = canvas + (size_t)dy * cw;
            const uint32_t* srcRow = scratch + (size_t)sy * bw;
            for (int sx = 0; sx < bw; sx++) {
                uint8_t g = (uint8_t)(srcRow[sx] & 0xff);
                if (!g) continue;
                int dx = tx0 + sx + sdx;
                if (dx >= 0 && dx < cw) {
                    dstRow[dx] = CompositeOverPremul(dstRow[dx], PackPremul(0, 0, 0, (g / 255.0f) * 0.78f));
                }
            }
        }
        // Pass B: clean warm Dota-gold digits (#F3D88B)
        for (int sy = 0; sy < bh; sy++) {
            int dy = ty0 + sy;
            if (dy < 0 || dy >= ch) continue;
            uint32_t* dstRow = canvas + (size_t)dy * cw;
            const uint32_t* srcRow = scratch + (size_t)sy * bw;
            for (int sx = 0; sx < bw; sx++) {
                uint8_t g = (uint8_t)(srcRow[sx] & 0xff);
                if (!g) continue;
                int dx = tx0 + sx;
                if (dx >= 0 && dx < cw) {
                    dstRow[dx] = CompositeOverPremul(dstRow[dx], PackPremul(243, 216, 139, (g / 255.0f) * 0.96f));
                }
            }
        }
        SelectObject(sdc, oldB);
        DeleteObject(sbmp);
    }
    if (oldF) SelectObject(sdc, oldF);
    if (hf) DeleteObject(hf);
    DeleteDC(sdc);
}

// Anti-aliased ellipse ring (for explosion blast radius, safe zone, target rings)
void DrawEllipseRing(uint32_t* canvas, int cw, int ch,
                     float cx, float cy, float rx, float ry,
                     float thickness, uint32_t rgb, float alpha,
                     bool softFill = false, float fillAlpha = 0.0f) {
    if (!canvas || rx < 2.0f || ry < 2.0f || alpha <= 0.001f) return;
    const uint8_t r = (uint8_t)((rgb >> 16) & 0xff);
    const uint8_t g = (uint8_t)((rgb >> 8) & 0xff);
    const uint8_t b = (uint8_t)(rgb & 0xff);
    const float avgR = 0.5f * (rx + ry);
    const float halfT = thickness * 0.5f;
    int x0 = std::max(0, (int)std::floor(cx - rx - thickness - 2.0f));
    int x1 = std::min(cw, (int)std::ceil(cx + rx + thickness + 2.0f));
    int y0 = std::max(0, (int)std::floor(cy - ry - thickness - 2.0f));
    int y1 = std::min(ch, (int)std::ceil(cy + ry + thickness + 2.0f));

    for (int y = y0; y < y1; y++) {
        uint32_t* row = canvas + (size_t)y * cw;
        float dy = (y + 0.5f - cy) / ry;
        float dy2 = dy * dy;
        for (int x = x0; x < x1; x++) {
            float dx = (x + 0.5f - cx) / rx;
            float e = std::sqrt(dx * dx + dy2);
            float distPx = (e - 1.0f) * avgR;
            float ringCov = std::clamp(halfT + 0.7f - std::fabs(distPx), 0.0f, 1.0f);
            float outA = ringCov * alpha;
            if (softFill && e < 1.0f) {
                float insideA = fillAlpha * (0.45f + 0.55f * e * e);
                outA = std::max(outA, insideA);
            }
            if (outA > 0.003f) {
                row[x] = CompositeOverPremul(row[x], PackPremul(r, g, b, outA));
            }
        }
    }
}

// Anti-aliased line segment (for ballistic lead arrows, crosshairs, wind vectors)
void DrawLineAA(uint32_t* canvas, int cw, int ch,
                float x0, float y0, float x1, float y1,
                float thickness, uint32_t rgb, float alpha) {
    if (!canvas || alpha <= 0.001f) return;
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    if (len2 < 0.25f) return;
    const uint8_t r = (uint8_t)((rgb >> 16) & 0xff);
    const uint8_t g = (uint8_t)((rgb >> 8) & 0xff);
    const uint8_t b = (uint8_t)(rgb & 0xff);
    const float halfT = thickness * 0.5f;
    int bx0 = std::max(0, (int)std::floor(std::min(x0, x1) - halfT - 2.0f));
    int bx1 = std::min(cw, (int)std::ceil(std::max(x0, x1) + halfT + 2.0f));
    int by0 = std::max(0, (int)std::floor(std::min(y0, y1) - halfT - 2.0f));
    int by1 = std::min(ch, (int)std::ceil(std::max(y0, y1) + halfT + 2.0f));

    for (int y = by0; y < by1; y++) {
        uint32_t* row = canvas + (size_t)y * cw;
        float py = y + 0.5f;
        for (int x = bx0; x < bx1; x++) {
            float px = x + 0.5f;
            float t = std::clamp(((px - x0) * vx + (py - y0) * vy) / len2, 0.0f, 1.0f);
            float cx = x0 + vx * t, cy = y0 + vy * t;
            float d = std::hypot(px - cx, py - cy);
            float cov = std::clamp(halfT + 0.65f - d, 0.0f, 1.0f);
            if (cov > 0.003f) {
                row[x] = CompositeOverPremul(row[x], PackPremul(r, g, b, cov * alpha));
            }
        }
    }
}

void DrawArrowAA(uint32_t* canvas, int cw, int ch,
                 float x0, float y0, float x1, float y1,
                 float thickness, float headLen, uint32_t rgb, float alpha) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::hypot(dx, dy);
    if (len < 3.0f) return;
    DrawLineAA(canvas, cw, ch, x0, y0, x1, y1, thickness, rgb, alpha);
    float ux = dx / len, uy = dy / len;
    float px = -uy, py = ux;
    float hl = std::min(headLen, len * 0.45f);
    float hw = hl * 0.58f;
    DrawLineAA(canvas, cw, ch, x1, y1, x1 - ux * hl + px * hw, y1 - uy * hl + py * hw, thickness, rgb, alpha);
    DrawLineAA(canvas, cw, ch, x1, y1, x1 - ux * hl - px * hw, y1 - uy * hl - py * hw, thickness, rgb, alpha);
}

void DrawCrosshair(uint32_t* canvas, int cw, int ch,
                   float cx, float cy, float rad, float thickness,
                   uint32_t rgb, float alpha) {
    DrawEllipseRing(canvas, cw, ch, cx, cy, rad, rad, thickness, rgb, alpha, true, alpha * 0.14f);
    float arm = rad * 1.45f;
    float gap = rad * 0.35f;
    DrawLineAA(canvas, cw, ch, cx - arm, cy, cx - gap, cy, thickness, rgb, alpha);
    DrawLineAA(canvas, cw, ch, cx + gap, cy, cx + arm, cy, thickness, rgb, alpha);
    DrawLineAA(canvas, cw, ch, cx, cy - arm, cx, cy - gap, thickness, rgb, alpha);
    DrawLineAA(canvas, cw, ch, cx, cy + gap, cx, cy + arm, thickness, rgb, alpha);
}

// Anti-aliased rounded rectangle highlight border + subtle inner tint + outer glow (for Shop/Card/Slot frames)
void DrawRoundRectFrame(uint32_t* canvas, int cw, int ch,
                        float cx, float cy, float rw, float rh, float radius,
                        float thickness, uint32_t rgb, float alpha, bool glow = true) {
    if (!canvas || rw < 8.0f || rh < 8.0f || alpha <= 0.001f) return;
    const uint8_t r = (uint8_t)((rgb >> 16) & 0xff);
    const uint8_t g = (uint8_t)((rgb >> 8) & 0xff);
    const uint8_t b = (uint8_t)(rgb & 0xff);
    const float hx = rw * 0.5f, hy = rh * 0.5f;
    const float rad = std::min(radius, std::min(hx, hy));
    const float halfT = thickness * 0.5f;
    const float glowPad = glow ? 8.0f : 2.0f;

    int x0 = std::max(0, (int)std::floor(cx - hx - halfT - glowPad));
    int x1 = std::min(cw, (int)std::ceil(cx + hx + halfT + glowPad));
    int y0 = std::max(0, (int)std::floor(cy - hy - halfT - glowPad));
    int y1 = std::min(ch, (int)std::ceil(cy + hy + halfT + glowPad));

    for (int y = y0; y < y1; y++) {
        uint32_t* row = canvas + (size_t)y * cw;
        float py = y + 0.5f;
        for (int x = x0; x < x1; x++) {
            float d = SdfRoundRect(x + 0.5f, py, cx, cy, hx, hy, rad);
            float strokeCov = std::clamp(halfT + 0.65f - std::fabs(d), 0.0f, 1.0f);
            float outA = strokeCov * alpha;
            if (glow && d > 0.0f && d < glowPad) {
                float t = 1.0f - d / glowPad;
                outA = std::max(outA, t * t * 0.36f * alpha);
            } else if (d < 0.0f) {
                outA = std::max(outA, 0.055f * alpha);
            }
            if (outA > 0.003f) {
                row[x] = CompositeOverPremul(row[x], PackPremul(r, g, b, outA));
            }
        }
    }
}

// Anti-aliased filled rounded rectangle with crisp optional border (for Hero Challenge card veils & corner badges)
void DrawFilledRoundRect(uint32_t* canvas, int cw, int ch,
                         float cx, float cy, float rw, float rh, float radius,
                         uint32_t fillRgb, float fillAlpha,
                         uint32_t borderRgb, float borderW, float borderAlpha) {
    if (!canvas || rw < 4.0f || rh < 4.0f) return;
    const uint8_t fr = (uint8_t)((fillRgb >> 16) & 0xff);
    const uint8_t fg = (uint8_t)((fillRgb >> 8) & 0xff);
    const uint8_t fb = (uint8_t)(fillRgb & 0xff);
    const uint8_t br = (uint8_t)((borderRgb >> 16) & 0xff);
    const uint8_t bg = (uint8_t)((borderRgb >> 8) & 0xff);
    const uint8_t bb = (uint8_t)(borderRgb & 0xff);
    const float hx = rw * 0.5f, hy = rh * 0.5f;
    const float rad = std::min(radius, std::min(hx, hy));

    int x0 = std::max(0, (int)std::floor(cx - hx - 2.0f));
    int x1 = std::min(cw, (int)std::ceil(cx + hx + 2.0f));
    int y0 = std::max(0, (int)std::floor(cy - hy - 2.0f));
    int y1 = std::min(ch, (int)std::ceil(cy + hy + 2.0f));

    for (int y = y0; y < y1; y++) {
        uint32_t* row = canvas + (size_t)y * cw;
        float py = y + 0.5f;
        for (int x = x0; x < x1; x++) {
            float d = SdfRoundRect(x + 0.5f, py, cx, cy, hx - 0.5f, hy - 0.5f, rad);
            float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (cov <= 0.002f) continue;
            float bCov = (borderW > 0.0f && borderAlpha > 0.001f) ? std::clamp(d + borderW + 0.5f, 0.0f, 1.0f) : 0.0f;
            float a = cov * (fillAlpha * (1.0f - bCov) + borderAlpha * bCov);
            if (a <= 0.002f) continue;
            uint8_t r = (uint8_t)std::lround(fr * (1.0f - bCov) + br * bCov);
            uint8_t g = (uint8_t)std::lround(fg * (1.0f - bCov) + bg * bCov);
            uint8_t b = (uint8_t)std::lround(fb * (1.0f - bCov) + bb * bCov);
            row[x] = CompositeOverPremul(row[x], PackPremul(r, g, b, a));
        }
    }
}

// Crisp anti-aliased vector checkmark (independent of system font fallback!)
void DrawVectorCheckmark(uint32_t* canvas, int cw, int ch,
                         float cx, float cy, float size, float thickness, uint32_t rgb, float alpha) {
    float x1 = cx - size * 0.30f, y1 = cy + size * 0.02f;
    float x2 = cx - size * 0.06f, y2 = cy + size * 0.26f;
    float x3 = cx + size * 0.32f, y3 = cy - size * 0.24f;
    DrawLineAA(canvas, cw, ch, x1, y1, x2, y2, thickness, rgb, alpha);
    DrawLineAA(canvas, cw, ch, x2, y2, x3, y3, thickness, rgb, alpha);
}

// Crisp 4x4 supersampled anti-aliased vector 5-pointed star (zero font glyph dependencies!)
void DrawVectorStar(uint32_t* canvas, int cw, int ch,
                    float cx, float cy, float outerR, float innerR, uint32_t rgb, float alpha) {
    if (!canvas || outerR < 1.5f || alpha <= 0.001f) return;
    float vx[10], vy[10];
    constexpr float kPi = 3.14159265358979323846f;
    for (int i = 0; i < 10; i++) {
        float ang = (-90.0f + (float)i * 36.0f) * (kPi / 180.0f);
        float r = (i % 2 == 0) ? outerR : innerR;
        vx[i] = cx + std::cos(ang) * r;
        vy[i] = cy + std::sin(ang) * r;
    }
    auto insideStar = [&](float px, float py) -> bool {
        bool in = false;
        for (int i = 0, j = 9; i < 10; j = i++) {
            if (((vy[i] > py) != (vy[j] > py)) &&
                (px < (vx[j] - vx[i]) * (py - vy[i]) / (vy[j] - vy[i]) + vx[i])) {
                in = !in;
            }
        }
        return in;
    };
    const uint8_t r = (uint8_t)((rgb >> 16) & 0xff);
    const uint8_t g = (uint8_t)((rgb >> 8) & 0xff);
    const uint8_t b = (uint8_t)(rgb & 0xff);
    int x0 = std::max(0, (int)std::floor(cx - outerR - 1.5f));
    int x1 = std::min(cw, (int)std::ceil(cx + outerR + 1.5f));
    int y0 = std::max(0, (int)std::floor(cy - outerR - 1.5f));
    int y1 = std::min(ch, (int)std::ceil(cy + outerR + 1.5f));
    static constexpr float kSub[4] = {0.125f, 0.375f, 0.625f, 0.875f};
    for (int y = y0; y < y1; y++) {
        uint32_t* row = canvas + (size_t)y * cw;
        for (int x = x0; x < x1; x++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++) {
                float py = (float)y + kSub[sy];
                for (int sx = 0; sx < 4; sx++) {
                    if (insideStar((float)x + kSub[sx], py)) hits++;
                }
            }
            if (hits > 0) {
                row[x] = CompositeOverPremul(row[x], PackPremul(r, g, b, alpha * ((float)hits / 16.0f)));
            }
        }
    }
}

}  // namespace

BoxOverlayWindow::~BoxOverlayWindow() {
    Destroy();
}

void BoxOverlayWindow::Init(HINSTANCE hInst) {
    hInst_ = hInst;
}

void BoxOverlayWindow::Destroy() {
    testUntilSec_ = -1.0;
    HideAndReleaseBuffers();
}

void BoxOverlayWindow::DestroyOverlayWindow() {
    if (hwnd_) {
        KillTimer(hwnd_, kOverlayCheckTimer);
        SetIgnoredOverlayWindow(nullptr);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    visible_ = false;
    captureExcluded_ = false;
    affinityRetryDone_ = false;
    ulwErrorLogged_ = false;
    lastRect_ = RECT{};
}

void BoxOverlayWindow::HideTemporarily() {
    if (hwnd_ && visible_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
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
    if (!hwnd_) {
        LogError("BoxOverlay: CreateWindowExW failed (err=" + std::to_string(GetLastError()) + ")");
        return false;
    }

    // Exclude overlay from DXGI / GDI capture so our own 60 FPS tracker and video recorder NEVER see our badges!
    captureExcluded_ = SetWindowDisplayAffinity(hwnd_, kWdaExcludeFromCapture) != FALSE;
    affinityRetryDone_ = captureExcluded_;
    SetIgnoredOverlayWindow(hwnd_);
    return true;
}

void BoxOverlayWindow::HideAndReleaseBuffers() {
    // Fully destroy the overlay HWND when inactive so zero WDA_EXCLUDEFROMCAPTURE layered surfaces linger in DWM!
    DestroyOverlayWindow();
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
}

bool BoxOverlayWindow::IsAboveWindow(HWND target) const {
    if (!hwnd_ || !target) return true;
    for (HWND w = GetWindow(target, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV)) {
        if (w == hwnd_) return true;
    }
    return false;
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

void BoxOverlayWindow::TriggerTestOverlay(Lang lang, double durationSec) {
    lang_ = lang;
    testUntilSec_ = MonotonicSec() + std::clamp(durationSec, 1.0, 10.0);
    if (!EnsureWindow()) return;
    SetTimer(hwnd_, kOverlayCheckTimer, 250, nullptr);
    SyncVisibilityAndRender(true);
}

void BoxOverlayWindow::Update(const MysteryBoxState& state, const SideshowAssistState& assist,
                              const AdvisorOverlayState& advisor,
                              bool sideshowEnabled, bool advisorEnabled, Lang lang) {
    state_ = state;
    assist_ = assist;
    advisor_ = advisor;
    enabled_ = sideshowEnabled;
    advisorEnabled_ = advisorEnabled;
    lang_ = lang;

    const bool wantTest = (testUntilSec_ > 0.0 && MonotonicSec() < testUntilSec_);
    if (!wantTest && testUntilSec_ > 0.0) testUntilSec_ = -1.0;
    const bool wantMystery = enabled_ && state_.active && state_.phase != MysteryPhase::Idle;
    const bool wantAssist = enabled_ && assist_.active && assist_.kind != SideshowKind::None;
    const bool wantAdvisor = advisorEnabled_ && advisor_.active &&
                             (!advisor_.badges.empty() || !advisor_.banner.empty() || !advisor_.hero_challenge_cards.empty());
    const bool wantActive = wantTest || wantMystery || wantAssist || wantAdvisor;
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
    const bool wantTest = (testUntilSec_ > 0.0 && MonotonicSec() < testUntilSec_);
    if (!wantTest && testUntilSec_ > 0.0) testUntilSec_ = -1.0;
    const bool wantMystery = enabled_ && state_.active && state_.phase != MysteryPhase::Idle;
    const bool wantAssist = enabled_ && assist_.active && assist_.kind != SideshowKind::None;
    const bool wantAdvisor = advisorEnabled_ && advisor_.active &&
                             (!advisor_.badges.empty() || !advisor_.banner.empty() || !advisor_.hero_challenge_cards.empty());
    const bool wantActive = wantTest || wantMystery || wantAssist || wantAdvisor;
    if (!wantActive) {
        HideAndReleaseBuffers();
        return;
    }

    // Safety on legacy Windows 10 (<2004): never render over the game while CV tracking needs unobstructed frames.
    // Match RenderIntoDib priority (Test > Mystery > Assist > Advisor) so stale advisor_ cannot hide finished Mystery Shuffle.
    const bool blocksCapture = wantTest ? false : (wantMystery ? !state_.shuffle_done : (wantAssist || wantAdvisor));
    if (affinityRetryDone_ && !captureExcluded_ && blocksCapture) {
        HideTemporarily();
        return;
    }

    DotaWindowInfo win{};
    RECT targetRect{};
    HWND targetHwnd = nullptr;
    bool onDotaWindow = false;
    if (InspectDotaWindow(win) && win.hwnd && !win.iconic && win.foreground) {
        targetRect = win.client_rect;
        targetHwnd = win.hwnd;
        onDotaWindow = true;
    } else if (wantTest) {
        targetRect = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    } else {
        HideTemporarily();
        return;
    }

    int w = targetRect.right - targetRect.left;
    int h = targetRect.bottom - targetRect.top;
    if (w < 320 || h < 200) {
        HideTemporarily();
        return;
    }

    bool rectChanged = (targetRect.left != lastRect_.left || targetRect.top != lastRect_.top ||
                        targetRect.right != lastRect_.right || targetRect.bottom != lastRect_.bottom);

    if (!forceRedraw && !rectChanged && visible_) {
        // Re-assert topmost if borderless fullscreen Dota 2 rose above our overlay after a click/focus event.
        if (targetHwnd && !IsAboveWindow(targetHwnd)) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        }
        return;
    }

    EnsureDib(w, h);
    if (!memDc_ || !bits_) return;
    lastRect_ = targetRect;

    RenderIntoDib(w, h, wantTest, onDotaWindow);

    POINT ptDst{targetRect.left, targetRect.top};
    POINT ptSrc{0, 0};
    SIZE sz{w, h};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    // Populate the layered surface atomically BEFORE showing the window so DWM never flashes a blank 1x1 frame.
    HDC screenDc = GetDC(nullptr);
    BOOL ulwOk = UpdateLayeredWindow(hwnd_, screenDc, &ptDst, &sz, memDc_, &ptSrc, 0, &bf, ULW_ALPHA);
    if (screenDc) ReleaseDC(nullptr, screenDc);
    if (!ulwOk) {
        if (!ulwErrorLogged_) {
            ulwErrorLogged_ = true;
            LogError("BoxOverlay: UpdateLayeredWindow failed (err=" + std::to_string(GetLastError()) + ")");
        }
        return;
    }
    ulwErrorLogged_ = false;

    // If SetWindowDisplayAffinity failed on the initial unpopulated 1x1 window, retry once now that the surface exists.
    if (!affinityRetryDone_) {
        affinityRetryDone_ = true;
        captureExcluded_ = SetWindowDisplayAffinity(hwnd_, kWdaExcludeFromCapture) != FALSE;
        if (!captureExcluded_) {
            LogInfo("BoxOverlay: WDA_EXCLUDEFROMCAPTURE unavailable on this OS build; overlay deferred until shuffle completes");
            if (blocksCapture) {
                HideTemporarily();
                return;
            }
        }
    }

    if (!visible_ || (targetHwnd && !IsAboveWindow(targetHwnd))) {
        if (!visible_) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd_, HWND_TOPMOST, targetRect.left, targetRect.top, w, h,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        visible_ = true;
    }
}

void BoxOverlayWindow::RenderIntoDib(int w, int h, bool testMode, bool onDotaWindow) {
    // 100% transparent background
    std::memset(bits_, 0, (size_t)w * h * 4);

    if (testMode) {
        RenderTestOverlay(w, h, onDotaWindow);
    } else if (enabled_ && state_.active && state_.phase != MysteryPhase::Idle) {
        RenderMysteryBox(w, h);
    } else if (enabled_ && assist_.active && assist_.kind == SideshowKind::HeroCannonball) {
        RenderHeroCannonball(w, h);
    } else if (enabled_ && assist_.active && assist_.kind == SideshowKind::RollingGlobe) {
        RenderRollingGlobe(w, h);
    } else if (enabled_ && assist_.active && assist_.kind == SideshowKind::UnicycleDerby) {
        RenderUnicycleDerby(w, h);
    } else if (enabled_ && assist_.active && assist_.kind == SideshowKind::BalanceAct) {
        RenderBalanceAct(w, h);
    } else if (enabled_ && assist_.active && assist_.kind == SideshowKind::BigTopBrawl) {
        RenderBigTopBrawl(w, h);
    } else if (advisorEnabled_ && advisor_.active &&
               (!advisor_.badges.empty() || !advisor_.banner.empty() || !advisor_.hero_challenge_cards.empty())) {
        RenderAdvisorOverlay(w, h);
    }
}

void BoxOverlayWindow::RenderTestOverlay(int w, int h, bool onDotaWindow) {
    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.2f);
    std::string mainTxt = onDotaWindow
        ? Tr(lang_, "✨ ОВЕРЛЕЙ DOTAHELPER РАБОТАЕТ ПОВЕРХ DOTA 2!",
             "✨ DOTAHELPER OVERLAY ACTIVE OVER DOTA 2!",
             "✨ DOTAHELPER 悬浮层已在 DOTA 2 上方生效！",
             "✨ DOTAHELPER 懸浮層已在 DOTA 2 上方生效！")
        : Tr(lang_, "✨ ОВЕРЛЕЙ DOTAHELPER РАБОТАЕТ (ТЕСТ 3.5с)",
             "✨ DOTAHELPER OVERLAY WORKS (3.5s TEST)",
             "✨ DOTAHELPER 悬浮层工作正常（3.5秒测试）",
             "✨ DOTAHELPER 懸浮層運作正常（3.5秒測試）");
    std::string subTxt = captureExcluded_
        ? Tr(lang_, "Клик-сквозь активен · скрыт от захвата · для Dota 2 нужен режим «Окно без рамки»",
             "Click-through active · capture-excluded · use Borderless Window in Dota 2",
             "鼠标穿透已启用 · 已排除截图捕获 · Dota 2 请使用无边框窗口",
             "滑鼠穿透已啟用 · 已排除截圖擷取 · Dota 2 請使用無邊框視窗")
        : Tr(lang_, "Клик-сквозь активен · WDA_EXCLUDEFROMCAPTURE недоступен",
             "Click-through active · WDA_EXCLUDEFROMCAPTURE unavailable",
             "鼠标穿透已启用 · WDA_EXCLUDEFROMCAPTURE 不可用",
             "滑鼠穿透已啟用 · WDA_EXCLUDEFROMCAPTURE 不可用");

    auto drawCentered = [&](const std::string& txt, float yFrac, uint32_t fill, uint32_t border, uint32_t col, float fontPx, int bhBase, bool glow) {
        std::wstring wt = Utf8ToWide(txt);
        float estCh = 0.0f;
        for (wchar_t ch : wt) estCh += (ch >= 0x2E80) ? 1.55f : 1.0f;
        int bw = (int)std::lround(std::clamp(estCh * (fontPx * 0.62f) + 38.0f, 260.0f, (float)w * 0.85f / s) * s);
        int bh = (int)std::lround((float)bhBase * s);
        DrawPillBadge(bits_, w, h, w * 0.5f, h * yFrac, bw, bh, 11.0f * s,
                      fill, 0.94f, border, 2.2f * s, wt, col, fontPx * s, glow);
    };

    drawCentered(mainTxt, 0.095f, 0x0b291e, 0x34d399, 0xd1fae5, 14.0f, 34, true);
    drawCentered(subTxt, 0.145f, 0x102536, 0x38bdf8, 0xe0f2fe, 11.5f, 26, false);
}

void BoxOverlayWindow::RenderMysteryBox(int w, int h) {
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
        std::wstring wban = Utf8ToWide(bannerTxt);
        int txtW = MeasurePillTextWidth(wban, 13.5f * s);
        int bw = std::clamp(txtW + (int)std::lround(32.0f * s), (int)std::lround(200.0f * s), std::max(200, w - 24));
        int bh = (int)std::lround(30.0f * s);
        DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 11.0f * s,
                      bannerFill, 0.90f, bannerBorder, 2.0f * s,
                      wban, bannerTextCol, 13.5f * s, false);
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

void BoxOverlayWindow::RenderHeroCannonball(int w, int h) {
    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.5f);

    // 1. Top status pill below the "SIDESHOW 2" banner
    std::string bannerTxt;
    uint32_t bannerFill = 0x121826;
    uint32_t bannerBorder = 0xfbbf24;
    uint32_t bannerTextCol = 0xf8fafc;

    char buf[180];
    if (assist_.cannon_life_count > 0) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🎯 ♥ ЖИЗНЬ НА ПОЛЕ! СТРЕЛЯЙ ПО КРАСНОМУ ПРИЦЕЛУ!",
                    "🎯 ♥ LIFE SPOTTED! SHOOT THE CRIMSON LEAD RETICLE!",
                    "🎯 ♥ 发现额外生命！瞄准红色提前量准星！",
                    "🎯 ♥ 發現額外生命！瞄準紅色提前量準星！"));
        bannerTxt = buf;
        bannerFill = 0x5c0d20;
        bannerBorder = 0xff4d7d;
        bannerTextCol = 0xffffff;
    } else if (assist_.cannon_tome_count > 0) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🎯 ★ ТОМ +3 НА ПОЛЕ · 250g ×%d · КРАСН. ×%d",
                    "🎯 ★ TOME +3 SPOTTED · 250g ×%d · RED ×%d",
                    "🎯 ★ 发现属性书 +3 · 金鸭 ×%d · 红鸭 ×%d",
                    "🎯 ★ 發現屬性書 +3 · 金鴨 ×%d · 紅鴨 ×%d"),
                 assist_.cannon_golden_count, assist_.cannon_red_count);
        bannerTxt = buf;
        bannerFill = 0x0d2b45;
        bannerBorder = 0x38bdf8;
        bannerTextCol = 0xe0f2fe;
    } else {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🎯 ГЕРОЙСКИЙ ЗАЛП · 250g ×%d · 🚫 -100 ×%d",
                    "🎯 HERO CANNONBALL · 250g ×%d · 🚫 -100 ×%d",
                    "🎯 英雄炮弹 · 金鸭 ×%d · 🚫 红鸭 ×%d",
                    "🎯 英雄砲彈 · 金鴨 ×%d · 🚫 紅鴨 ×%d"),
                 assist_.cannon_golden_count, assist_.cannon_red_count);
        bannerTxt = buf;
        bannerFill = 0x261d0c;
        bannerBorder = 0xfbbf24;
    }

    std::wstring wban = Utf8ToWide(bannerTxt);
    float estCh = 0.0f;
    for (wchar_t ch : wban) estCh += (ch >= 0x2E80) ? 1.55f : 1.0f;
    int bw = (int)std::lround(std::clamp(estCh * 8.2f + 38.0f, 250.0f, 540.0f) * s);
    int bh = (int)std::lround(30.0f * s);
    DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 11.0f * s,
                  bannerFill, 0.90f, bannerBorder, 2.0f * s,
                  wban, bannerTextCol, 13.0f * s, assist_.cannon_life_count > 0);

    // 2. Render Best Shot exact explosion blast ellipse (radius = 250 units projected onto screen)
    const float blastRxPx = assist_.cannon_blast_rx * (float)w;
    const float blastRyPx = assist_.cannon_blast_ry * (float)h;
    if (assist_.cannon_has_best && blastRxPx >= 16.0f && blastRyPx >= 12.0f) {
        float bx = assist_.cannon_best_x * (float)w;
        float by = assist_.cannon_best_y * (float)h;
        uint32_t ringCol = 0xfbbf24;
        if (assist_.cannon_best_kind == CannonTargetKind::Life) ringCol = 0xff4d7d;
        else if (assist_.cannon_best_kind == CannonTargetKind::Tome) ringCol = 0x38bdf8;
        else if (assist_.cannon_best_red_risk) ringCol = 0xf97316;

        DrawEllipseRing(bits_, w, h, bx, by, blastRxPx, blastRyPx, 2.5f * s, ringCol, 0.72f, true, 0.11f);
        DrawCrosshair(bits_, w, h, bx, by, 14.0f * s, 2.4f * s, ringCol, 0.96f);

        std::string bestLbl;
        if (assist_.cannon_best_kind == CannonTargetKind::Life) {
            bestLbl = Tr(lang_, "⊕ ♥ ЖИЗНЬ!", "⊕ ♥ LIFE!", "⊕ ♥ 生命!", "⊕ ♥ 生命!");
        } else if (assist_.cannon_best_kind == CannonTargetKind::Tome) {
            bestLbl = Tr(lang_, "⊕ ★ ТОМ +3", "⊕ ★ TOME +3", "⊕ ★ 宝典 +3", "⊕ ★ 寶典 +3");
        } else if (assist_.cannon_best_combo >= 2) {
            snprintf(buf, sizeof(buf),
                     Tr(lang_, "⊕ КОМБО ×%d (+%dg)", "⊕ COMBO ×%d (+%dg)", "⊕ 连击 ×%d (+%dg)", "⊕ 連擊 ×%d (+%dg)"),
                     assist_.cannon_best_combo, assist_.cannon_best_value);
            bestLbl = buf;
        } else {
            bestLbl = assist_.cannon_best_red_risk
                          ? Tr(lang_, "⊕ 250g ⚠ КРАСН.", "⊕ 250g ⚠ RED", "⊕ 250g ⚠ 红鸭", "⊕ 250g ⚠ 紅鴨")
                          : Tr(lang_, "⊕ СЮДА 250g", "⊕ AIM 250g", "⊕ 瞄准 250g", "⊕ 瞄準 250g");
        }
        std::wstring wbest = Utf8ToWide(bestLbl);
        float estBest = 0.0f;
        for (wchar_t ch : wbest) estBest += (ch >= 0x2E80) ? 1.55f : 1.0f;
        int pw = (int)std::lround(std::clamp(estBest * 8.0f + 24.0f, 84.0f, 195.0f) * s);
        int ph = (int)std::lround(24.0f * s);
        uint32_t pFill = (assist_.cannon_best_kind == CannonTargetKind::Life) ? 0x6b0f26
                       : (assist_.cannon_best_kind == CannonTargetKind::Tome ? 0x0c3152 : 0x38270a);
        DrawPillBadge(bits_, w, h, bx, by - 26.0f * s, pw, ph, 8.0f * s,
                      pFill, 0.92f, ringCol, 2.0f * s,
                      wbest, 0xffffff, 12.0f * s,
                      assist_.cannon_best_kind != CannonTargetKind::Golden || assist_.cannon_best_combo >= 2);
    }

    // 3. Render lead arrows & markers for individual tracked targets
    for (const auto& t : assist_.cannon_targets) {
        float tx = t.norm_x * (float)w;
        float ty = t.norm_y * (float)h;
        float lx = t.lead_x * (float)w;
        float ly = t.lead_y * (float)h;

        if (t.kind == CannonTargetKind::Red) {
            // Subtle red avoidance ring so player doesn't splash -100g
            DrawEllipseRing(bits_, w, h, tx, ty, 17.0f * s, 15.0f * s, 1.8f * s, 0xf43f5e, 0.55f, false, 0.0f);
            if (std::hypot(lx - tx, ly - ty) > 10.0f * s) {
                DrawArrowAA(bits_, w, h, tx, ty, lx, ly, 1.5f * s, 7.0f * s, 0xf43f5e, 0.45f);
            }
            continue;
        }

        uint32_t col = 0xfbbf24;
        uint32_t fill = 0x38270a;
        std::wstring lbl = L"250";
        bool strong = false;
        if (t.kind == CannonTargetKind::Life) {
            col = 0xff4d7d;
            fill = 0x6b0f26;
            lbl = Utf8ToWide(Tr(lang_, "♥ ЖИЗНЬ", "♥ LIFE", "♥ 生命", "♥ 生命"));
            strong = true;
        } else if (t.kind == CannonTargetKind::Tome) {
            col = 0x38bdf8;
            fill = 0x0c3152;
            lbl = Utf8ToWide(Tr(lang_, "★ ТОМ", "★ TOME", "★ 宝典", "★ 寶典"));
            strong = true;
        } else if (t.red_hazard) {
            col = 0xf97316;
            lbl = L"250 ⚠";
        } else if (t.safe_offset) {
            col = 0x34d399;
            lbl = L"250 ✓";
        }

        // Ring around current target + ballistic lead arrow to predicted landing spot
        DrawEllipseRing(bits_, w, h, tx, ty, 15.0f * s, 15.0f * s, 1.8f * s, col, 0.70f, false, 0.0f);
        float leadDist = std::hypot(lx - tx, ly - ty);
        if (leadDist > 12.0f * s) {
            DrawArrowAA(bits_, w, h, tx, ty, lx, ly, 2.2f * s, 9.5f * s, col, 0.88f);
            DrawCrosshair(bits_, w, h, lx, ly, 9.0f * s, 1.8f * s, col, 0.88f);
        }

        // Skip duplicate pill if it sits right on top of the Best Shot pill
        bool nearBest = assist_.cannon_has_best &&
                        std::hypot(lx - assist_.cannon_best_x * (float)w, ly - assist_.cannon_best_y * (float)h) < 38.0f * s;
        if (!nearBest) {
            int pw = (int)std::lround((strong ? 70.0f : 50.0f) * s);
            int ph = (int)std::lround((strong ? 24.0f : 20.0f) * s);
            DrawPillBadge(bits_, w, h, lx, ly - 18.0f * s, pw, ph, 7.0f * s,
                          fill, 0.86f, col, 1.8f * s, lbl, 0xffffff, (strong ? 12.0f : 10.8f) * s, strong);
        }
    }
}

void BoxOverlayWindow::RenderRollingGlobe(int w, int h) {
    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.5f);

    // 1. Top tactical status pill: Hurricane > Wind > Life Spotted > Life Window > Dash CD
    std::string bannerTxt;
    uint32_t bannerFill = 0x121826;
    uint32_t bannerBorder = 0x38bdf8;
    uint32_t bannerTextCol = 0xf8fafc;
    bool urgentGlow = false;

    char buf[200];
    std::string dashTag = assist_.globe_dash_ready
                              ? Tr(lang_, "⚡ РЫВОК ГОТОВ", "⚡ DASH READY", "⚡ 冲刺就绪", "⚡ 衝刺就緒")
                              : [&]() {
                                    char db[48];
                                    snprintf(db, sizeof(db), Tr(lang_, "⏳ Рывок %.0fс", "⏳ Dash %.0fs", "⏳ 冲刺 %.0fs", "⏳ 衝刺 %.0fs"),
                                             std::ceil(assist_.globe_dash_cd_sec));
                                    return std::string(db);
                                }();

    if (assist_.globe_hurricane_now) {
        bannerTxt = Tr(lang_, "🌪️ ФИНАЛЬНЫЙ УРАГАН (700)! УПИРАЙСЯ К ЦЕНТРУ!",
                       "🌪️ FINAL HURRICANE (700)! PUSH TO CENTER!",
                       "🌪️ 终极飓风 (700)！顶风靠向中心！",
                       "🌪️ 終極颶風 (700)！頂風靠向中心！");
        bannerFill = 0x5c0d20;
        bannerBorder = 0xff4d7d;
        bannerTextCol = 0xffffff;
        urgentGlow = true;
    } else if (assist_.globe_life_window_state == 2) {
        bannerTxt = Tr(lang_, "♥ ЖИЗНЬ ПАДАЕТ! ХВАТАЙ СЕРДЦЕ!",
                       "♥ LIFE DROPPING! GRAB THE HEART!",
                       "♥ 额外生命掉落中！快去接住！",
                       "♥ 額外生命掉落中！快去接住！");
        bannerFill = 0x6b0f26;
        bannerBorder = 0xff4d7d;
        bannerTextCol = 0xffffff;
        urgentGlow = true;
    } else if (assist_.globe_hurricane_soon) {
        int secLeft = std::max(1, (int)std::ceil(55.0 - assist_.elapsed_sec));
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "⚠️ ФИНАЛЬНЫЙ УРАГАН ЧЕРЕЗ %dс — ДЕРЖИСЬ ЦЕНТРА! · %s",
                    "⚠️ FINAL HURRICANE IN %ds — STAY CENTER! · %s",
                    "⚠️ %d秒后终极飓风——保持居中！· %s",
                    "⚠️ %d秒後終極颶風——保持居中！· %s"),
                 secLeft, dashTag.c_str());
        bannerTxt = buf;
        bannerFill = 0x451a03;
        bannerBorder = 0xf97316;
        bannerTextCol = 0xffedd5;
        urgentGlow = true;
    } else if (assist_.globe_wind_active) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🌪️ ВЕТЕР (%.1fс) — УПИРАЙСЯ ПРОТИВ ВЕТРА! · %s",
                    "🌪️ WIND GUST (%.1fs) — PUSH AGAINST WIND! · %s",
                    "🌪️ 强风 (%.1fs) — 逆风稳住！· %s",
                    "🌪️ 強風 (%.1fs) — 逆風穩住！· %s"),
                 assist_.globe_wind_left_sec, dashTag.c_str());
        bannerTxt = buf;
        bannerFill = 0x06352a;
        bannerBorder = 0x34d399;
        bannerTextCol = 0xd1fae5;
        urgentGlow = true;
    } else if (assist_.globe_life_window_state == 1) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🔥 ОКНО ЖИЗНИ (10–30с) — СМОТРИ ПОЛЕ! · %s",
                    "🔥 LIFE WINDOW (10–30s) — WATCH FOR HEART! · %s",
                    "🔥 生命刷新窗口 (10–30s) — 留意红心！· %s",
                    "🔥 生命刷新窗口 (10–30s) — 留意紅心！· %s"),
                 dashTag.c_str());
        bannerTxt = buf;
        bannerFill = 0x3b1224;
        bannerBorder = 0xf472b6;
        bannerTextCol = 0xfce7f3;
    } else if (assist_.globe_life_window_state == 0) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🎪 КАТАНИЕ НА МЯЧЕ · ♥ Жизнь через %.0fс · %s",
                    "🎪 GLOBETROTTING · ♥ Life window in %.0fs · %s",
                    "🎪 滚球杂技 · ♥ 生命窗口 %.0fs 后 · %s",
                    "🎪 滾球雜技 · ♥ 生命窗口 %.0fs 後 · %s"),
                 std::ceil(assist_.globe_life_eta_sec), dashTag.c_str());
        bannerTxt = buf;
        bannerFill = 0x102536;
        bannerBorder = 0x38bdf8;
    } else {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🎪 КАТАНИЕ НА МЯЧЕ · Ветер через ~%dс · %s",
                    "🎪 GLOBETROTTING · Next wind ~%ds · %s",
                    "🎪 滚球杂技 · 下次强风约 %ds · %s",
                    "🎪 滾球雜技 · 下次強風約 %ds · %s"),
                 std::max(1, (int)std::lround(std::max(0.0f, 6.0f - assist_.globe_wind_since_sec))),
                 dashTag.c_str());
        bannerTxt = buf;
        bannerFill = 0x102536;
        bannerBorder = 0x38bdf8;
    }

    std::wstring wban = Utf8ToWide(bannerTxt);
    float estCh = 0.0f;
    for (wchar_t ch : wban) estCh += (ch >= 0x2E80) ? 1.55f : 1.0f;
    int bw = (int)std::lround(std::clamp(estCh * 8.0f + 38.0f, 260.0f, 580.0f) * s);
    int bh = (int)std::lround(30.0f * s);
    DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 11.0f * s,
                  bannerFill, 0.90f, bannerBorder, 2.0f * s,
                  wban, bannerTextCol, 13.0f * s, urgentGlow);

    // Optional counter-wind push arrow just below the banner when wind direction is known
    if (assist_.globe_wind_active && std::hypot(assist_.globe_wind_dx, assist_.globe_wind_dy) > 0.25f) {
        float acx = w * 0.5f;
        float acy = h * 0.132f;
        float alen = 34.0f * s;
        // Point OPPOSITE the wind push direction so player knows where to push!
        float pdx = -assist_.globe_wind_dx;
        float pdy = -assist_.globe_wind_dy;
        DrawArrowAA(bits_, w, h, acx - pdx * alen * 0.5f, acy - pdy * alen * 0.5f,
                    acx + pdx * alen * 0.8f, acy + pdy * alen * 0.8f, 3.6f * s, 12.0f * s, 0x34d399, 0.94f);
    }

    // 2. Safe Wooden Platform Zone (when >= 1 dangerous bomb is active)
    if (assist_.globe_has_safe) {
        float sx = assist_.globe_safe_x * (float)w;
        float sy = assist_.globe_safe_y * (float)h;
        DrawEllipseRing(bits_, w, h, sx, sy, 28.0f * s, 21.0f * s, 2.4f * s, 0x34d399, 0.82f, true, 0.14f);
        std::wstring sLbl = Utf8ToWide(Tr(lang_, "✓ БЕЗОПАСНО", "✓ SAFE", "✓ 安全区", "✓ 安全區"));
        int pw = (int)std::lround(86.0f * s);
        int ph = (int)std::lround(21.0f * s);
        DrawPillBadge(bits_, w, h, sx, sy - 27.0f * s, pw, ph, 7.0f * s,
                      0x06352a, 0.84f, 0x34d399, 1.6f * s, sLbl, 0xd1fae5, 11.0f * s, false);
    }

    // 3. Imminent Bomb Countdown Badges (cleanly at bomb centers without obscuring outer ring)
    for (const auto& b : assist_.globe_bombs) {
        if (b.fill < 0.28f) continue;
        float bx = b.norm_x * (float)w;
        float by = b.norm_y * (float)h;
        bool imminent = (b.eta_sec <= 0.75f);
        char bbuf[24];
        snprintf(bbuf, sizeof(bbuf), "💣 %.1fs", b.eta_sec);
        int pw = (int)std::lround(60.0f * s);
        int ph = (int)std::lround(22.0f * s);
        DrawPillBadge(bits_, w, h, bx, by, pw, ph, 7.5f * s,
                      imminent ? 0x6b0f26 : 0x360d2c, 0.88f,
                      imminent ? 0xff4d7d : 0xf472b6, imminent ? 2.2f * s : 1.6f * s,
                      Utf8ToWide(bbuf), 0xffffff, 11.5f * s, imminent);
    }

    // 4. High-Priority Pickups: ♥ Life Heart & ★ Attribute Tome Beacons!
    for (const auto& p : assist_.globe_pickups) {
        float px = p.norm_x * (float)w;
        float py = p.norm_y * (float)h;
        if (p.is_life) {
            DrawEllipseRing(bits_, w, h, px, py, 24.0f * s, 24.0f * s, 3.0f * s, 0xff4d7d, 0.96f, true, 0.16f);
            std::wstring lbl = Utf8ToWide(Tr(lang_, "♥ ЖИЗНЬ!", "♥ LIFE!", "♥ 生命!", "♥ 生命!"));
            int pw = (int)std::lround(84.0f * s);
            int ph = (int)std::lround(28.0f * s);
            DrawPillBadge(bits_, w, h, px, py - 34.0f * s, pw, ph, 9.0f * s,
                          0x6b0f26, 0.96f, 0xff4d7d, 2.4f * s, lbl, 0xffffff, 13.5f * s, true);
        } else {
            DrawEllipseRing(bits_, w, h, px, py, 20.0f * s, 20.0f * s, 2.4f * s, 0x38bdf8, 0.90f, true, 0.12f);
            std::wstring lbl = Utf8ToWide(Tr(lang_, "★ ТОМ +1", "★ TOME +1", "★ 宝典 +1", "★ 寶典 +1"));
            int pw = (int)std::lround(76.0f * s);
            int ph = (int)std::lround(24.0f * s);
            DrawPillBadge(bits_, w, h, px, py - 28.0f * s, pw, ph, 8.0f * s,
                          0x0c3152, 0.92f, 0x38bdf8, 2.0f * s, lbl, 0xe0f2fe, 12.0f * s, true);
        }
    }
}

void BoxOverlayWindow::RenderUnicycleDerby(int w, int h) {
    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.5f);
    char buf[200];

    std::string boostTag = assist_.uni_boost_ready
                               ? Tr(lang_, "⚡ УСКОРЕНИЕ (Q) ГОТОВО!", "⚡ BOOST (Q) READY!", "⚡ 加速 (Q) 就绪!", "⚡ 加速 (Q) 就緒!")
                               : [&]() {
                                     char b[48];
                                     snprintf(b, sizeof(b), Tr(lang_, "⏳ Q %.1fс", "⏳ Q %.1fs", "⏳ Q %.1fs", "⏳ Q %.1fs"),
                                              assist_.uni_boost_cd_sec);
                                     return std::string(b);
                                 }();
    std::string banTag = assist_.uni_banana_ready
                             ? Tr(lang_, "🍌 E готов", "🍌 E ready", "🍌 E 就绪", "🍌 E 就緒")
                             : [&]() {
                                   char b[48];
                                   snprintf(b, sizeof(b), "🍌 %.0fs", std::ceil(assist_.uni_banana_cd_sec));
                                   return std::string(b);
                               }();

    snprintf(buf, sizeof(buf),
             Tr(lang_, "🚲 ДЕРБИ · %s · %s · НЕ ВРЕЗАЙСЯ В СТЕНЫ!",
                "🚲 UNICYCLE DERBY · %s · %s · AVOID WALLS!",
                "🚲 独轮车 · %s · %s · 别撞墙!",
                "🚲 獨輪車 · %s · %s · 別撞牆!"),
             boostTag.c_str(), banTag.c_str());
    std::wstring wban = Utf8ToWide(buf);
    float estCh = 0.0f;
    for (wchar_t ch : wban) estCh += (ch >= 0x2E80) ? 1.55f : 1.0f;
    int bw = (int)std::lround(std::clamp(estCh * 7.8f + 38.0f, 280.0f, 580.0f) * s);
    int bh = (int)std::lround(28.0f * s);
    DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 10.0f * s,
                  assist_.uni_boost_ready ? 0x06352a : 0x102536, 0.90f,
                  assist_.uni_boost_ready ? 0x34d399 : 0x38bdf8, 2.0f * s,
                  wban, 0xf8fafc, 12.5f * s, assist_.uni_boost_ready);

    // Banana hazard rings (1.5s stun!)
    for (const auto& bn : assist_.uni_bananas) {
        float bx = bn.first * (float)w;
        float by = bn.second * (float)h;
        DrawEllipseRing(bits_, w, h, bx, by, 21.0f * s, 17.0f * s, 2.4f * s, 0xf59e0b, 0.88f, true, 0.14f);
        DrawPillBadge(bits_, w, h, bx, by - 22.0f * s, (int)std::lround(44.0f * s), (int)std::lround(18.0f * s),
                      6.0f * s, 0x451a03, 0.86f, 0xf59e0b, 1.5f * s, L"⚠ 🍌", 0xfef3c7, 10.5f * s, false);
    }

    // Life & Tome beacons
    for (const auto& p : assist_.uni_pickups) {
        float px = p.norm_x * (float)w;
        float py = p.norm_y * (float)h;
        if (p.is_life) {
            DrawEllipseRing(bits_, w, h, px, py, 24.0f * s, 24.0f * s, 3.0f * s, 0xff4d7d, 0.96f, true, 0.16f);
            DrawPillBadge(bits_, w, h, px, py - 34.0f * s, (int)std::lround(84.0f * s), (int)std::lround(26.0f * s),
                          9.0f * s, 0x6b0f26, 0.95f, 0xff4d7d, 2.4f * s,
                          Utf8ToWide(Tr(lang_, "♥ ЖИЗНЬ!", "♥ LIFE!", "♥ 生命!", "♥ 生命!")), 0xffffff, 13.0f * s, true);
        } else {
            DrawEllipseRing(bits_, w, h, px, py, 20.0f * s, 20.0f * s, 2.4f * s, 0x38bdf8, 0.90f, true, 0.12f);
            DrawPillBadge(bits_, w, h, px, py - 28.0f * s, (int)std::lround(76.0f * s), (int)std::lround(22.0f * s),
                          8.0f * s, 0x0c3152, 0.92f, 0x38bdf8, 2.0f * s,
                          Utf8ToWide(Tr(lang_, "★ ТОМ +1", "★ TOME +1", "★ 宝典 +1", "★ 寶典 +1")), 0xe0f2fe, 11.5f * s, true);
        }
    }
}

void BoxOverlayWindow::RenderBalanceAct(int w, int h) {
    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.5f);
    char buf[220];

    std::string shTag = assist_.bal_shield_ready
                            ? Tr(lang_, "🛡️ ЩИТ (W) ГОТОВ", "🛡️ SHIELD (W) READY", "🛡️ 护盾 (W) 就绪", "🛡️ 護盾 (W) 就緒")
                            : [&]() {
                                  char b[48];
                                  snprintf(b, sizeof(b), Tr(lang_, "⏳ Щит %.0fс", "⏳ Shield %.0fs", "⏳ 护盾 %.0fs", "⏳ 護盾 %.0fs"),
                                           std::ceil(assist_.bal_shield_cd_sec));
                                  return std::string(b);
                              }();

    std::string bannerTxt;
    uint32_t bFill = 0x102536, bBorder = 0x38bdf8;
    bool urgent = false;

    if (assist_.bal_life_window_state == 2) {
        bannerTxt = Tr(lang_, "♥ ЖИЗНЬ НА КАНАТЕ! ХВАТАЙ СЕРДЦЕ!",
                       "♥ LIFE ON ROPE! GRAB THE HEART!",
                       "♥ 钢丝刷新生命！快拿红心！",
                       "♥ 鋼絲刷新生命！快拿紅心！");
        bFill = 0x6b0f26; bBorder = 0xff4d7d; urgent = true;
    } else if (!assist_.bal_back_daggers_active) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🪢 БАЛАНС · ⚠️ Кинжалы сзади через %.1fс! · %s",
                    "🪢 BALANCE ACT · ⚠️ Rear daggers in %.1fs! · %s",
                    "🪢 走钢丝 · ⚠️ %.1fs 后背后飞刀！· %s",
                    "🪢 走鋼絲 · ⚠️ %.1fs 後背後飛刀！· %s"),
                 assist_.bal_back_daggers_eta_sec, shTag.c_str());
        bannerTxt = buf;
        bFill = 0x451a03; bBorder = 0xf97316; urgent = true;
    } else if (assist_.bal_life_window_state == 1) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🪢 ОКНО ЖИЗНИ (15–35с) · 🗡️ Кинжалы с обеих сторон · %s",
                    "🪢 LIFE WINDOW (15–35s) · 🗡️ Both-side daggers · %s",
                    "🪢 生命窗口 (15–35s) · 🗡️ 双面飞刀 · %s",
                    "🪢 生命窗口 (15–35s) · 🗡️ 雙面飛刀 · %s"),
                 shTag.c_str());
        bannerTxt = buf;
        bFill = 0x3b1224; bBorder = 0xf472b6;
    } else {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "🪢 БАЛАНС · 🗡️ Кинжалы с обеих сторон · %s · Береги 3 попытки!",
                    "🪢 BALANCE ACT · 🗡️ Daggers both sides · %s · Keep 3 tries!",
                    "🪢 走钢丝 · 🗡️ 双面飞刀 · %s · 保住 3 次机会!",
                    "🪢 走鋼絲 · 🗡️ 雙面飛刀 · %s · 保住 3 次機會!"),
                 shTag.c_str());
        bannerTxt = buf;
    }

    std::wstring wban = Utf8ToWide(bannerTxt);
    float estCh = 0.0f;
    for (wchar_t ch : wban) estCh += (ch >= 0x2E80) ? 1.55f : 1.0f;
    int bw = (int)std::lround(std::clamp(estCh * 7.8f + 38.0f, 300.0f, 600.0f) * s);
    int bh = (int)std::lround(30.0f * s);
    DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 11.0f * s,
                  bFill, 0.90f, bBorder, 2.0f * s,
                  wban, 0xffffff, 12.5f * s, urgent);

    for (const auto& p : assist_.bal_pickups) {
        float px = p.norm_x * (float)w;
        float py = p.norm_y * (float)h;
        if (p.is_life) {
            DrawEllipseRing(bits_, w, h, px, py, 24.0f * s, 24.0f * s, 3.0f * s, 0xff4d7d, 0.96f, true, 0.16f);
            DrawPillBadge(bits_, w, h, px, py - 34.0f * s, (int)std::lround(84.0f * s), (int)std::lround(26.0f * s),
                          9.0f * s, 0x6b0f26, 0.95f, 0xff4d7d, 2.4f * s,
                          Utf8ToWide(Tr(lang_, "♥ ЖИЗНЬ!", "♥ LIFE!", "♥ 生命!", "♥ 生命!")), 0xffffff, 13.0f * s, true);
        } else {
            DrawEllipseRing(bits_, w, h, px, py, 20.0f * s, 20.0f * s, 2.4f * s, 0x38bdf8, 0.90f, true, 0.12f);
            DrawPillBadge(bits_, w, h, px, py - 28.0f * s, (int)std::lround(76.0f * s), (int)std::lround(22.0f * s),
                          8.0f * s, 0x0c3152, 0.92f, 0x38bdf8, 2.0f * s,
                          Utf8ToWide(Tr(lang_, "★ ТОМ +1", "★ TOME +1", "★ 宝典 +1", "★ 寶典 +1")), 0xe0f2fe, 11.5f * s, true);
        }
    }
}

void BoxOverlayWindow::RenderBigTopBrawl(int w, int h) {
    const float s = std::clamp((float)h / 720.0f, 0.75f, 2.5f);
    char buf[220];

    std::string bannerTxt;
    uint32_t bFill = 0x38270a, bBorder = 0xfbbf24;
    if (assist_.brawl_final_phase) {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "⚔️ ФИНАЛ (%.0fс) · ДОЖИМАЙ УРОН! ВСЁ ЗОЛОТО ИДЁТ ВСЕМ!",
                    "⚔️ FINAL %.0fs · DUMP MAX DMG! ALL GOLD IS SHARED!",
                    "⚔️ 冲刺 %.0fs · 全力输出！全部金币全队共享！",
                    "⚔️ 衝刺 %.0fs · 全力輸出！全部金幣全隊共享！"),
                 std::ceil(assist_.brawl_remaining_sec));
        bannerTxt = buf;
        bFill = 0x5c0d20; bBorder = 0xff4d7d;
    } else {
        snprintf(buf, sizeof(buf),
                 Tr(lang_, "⚔️ ПОБОИЩЕ · СБЕЙТЕСЬ В ЦЕНТР! УРОН = ЗОЛОТО ВСЕМ · НЕ ЖМИ БКБ / НЕ КАЙТИ!",
                    "⚔️ BIG TOP BRAWL · CLUMP CENTER! DMG = TEAM GOLD · NO BKB / NO KITING!",
                    "⚔️ 大乱斗 · 中路抱团！伤害 = 全队金币 · 别开BKB / 别风筝！",
                    "⚔️ 大亂鬥 · 中路抱團！傷害 = 全隊金幣 · 別開BKB / 別風箏！"));
        bannerTxt = buf;
    }

    std::wstring wban = Utf8ToWide(bannerTxt);
    float estCh = 0.0f;
    for (wchar_t ch : wban) estCh += (ch >= 0x2E80) ? 1.55f : 1.0f;
    int bw = (int)std::lround(std::clamp(estCh * 7.6f + 38.0f, 320.0f, 640.0f) * s);
    int bh = (int)std::lround(30.0f * s);
    DrawPillBadge(bits_, w, h, w * 0.5f, h * 0.072f, bw, bh, 11.0f * s,
                  bFill, 0.90f, bBorder, 2.0f * s,
                  wban, 0xffffff, 12.2f * s, true);

    if (assist_.brawl_has_clump) {
        float cx = assist_.brawl_clump_x * (float)w;
        float cy = assist_.brawl_clump_y * (float)h;
        DrawEllipseRing(bits_, w, h, cx, cy, 46.0f * s, 32.0f * s, 2.2f * s, 0xfbbf24, 0.65f, true, 0.08f);
        DrawPillBadge(bits_, w, h, cx, cy - 38.0f * s, (int)std::lround(112.0f * s), (int)std::lround(21.0f * s),
                      7.0f * s, 0x38270a, 0.84f, 0xfbbf24, 1.6f * s,
                      Utf8ToWide(Tr(lang_, "⚔ ЦЕНТР БОЯ", "⚔ CLUMP HERE", "⚔ 抱团点", "⚔ 抱團點")),
                      0xfef3c7, 11.0f * s, false);
    }
}

void BoxOverlayWindow::RenderAdvisorOverlay(int w, int h) {
    // Exact inverse Hor+ canonical (1280x788) -> live Dota 2 client coordinates!
    const float pp = (float)h / 788.0f;
    constexpr float kCxCanon = 583.5294f;
    auto toScreenX = [&](float cx) { return (float)w * 0.5f + (cx - kCxCanon) * pp; };
    auto toScreenY = [&](float cy) { return cy * pp; };

    auto toneColors = [](OverlayTone t, uint32_t& fill, uint32_t& border, uint32_t& text) {
        switch (t) {
            case OverlayTone::Gold:   fill = 0x3b2606; border = 0xfbbf24; text = 0xfef3c7; break;
            case OverlayTone::Green:  fill = 0x063526; border = 0x34d399; text = 0xd1fae5; break;
            case OverlayTone::Purple: fill = 0x2e1065; border = 0xc084fc; text = 0xf3e8ff; break;
            case OverlayTone::Pink:   fill = 0x6b0f26; border = 0xff4d7d; text = 0xffffff; break;
            case OverlayTone::Cyan:   fill = 0x0c3152; border = 0x38bdf8; text = 0xe0f2fe; break;
            case OverlayTone::Red:    fill = 0x450a0a; border = 0xf43f5e; text = 0xffe4e6; break;
        }
    };

    // Pass 0: Hero Challenge per-card dimming veils & uncompleted highlight borders (underneath top #1/#2/#3 frames)
    for (const auto& hc : advisor_.hero_challenge_cards) {
        if (hc.norm_w <= 0.0f || hc.norm_h <= 0.0f) continue;
        float cx = hc.norm_x * (float)w;
        float cy = hc.norm_y * (float)h;
        float cw = hc.norm_w * (float)w;
        float ch = hc.norm_h * (float)h;
        if (cw < 8.0f || ch < 8.0f) continue;
        if (hc.won) {
            if (hc.dim_completed) {
                DrawFilledRoundRect(bits_, w, h, cx, cy, cw, ch, 4.0f * pp,
                                    0x06120e, 0.44f, 0x34d399, 1.1f * pp, 0.48f);
            } else if (hc.available && !hc.is_top_pick) {
                DrawRoundRectFrame(bits_, w, h, cx, cy, cw, ch, 4.0f * pp,
                                   1.2f * pp, 0x34d399, 0.45f, false);
            }
        } else if (hc.available && !hc.is_top_pick) {
            DrawRoundRectFrame(bits_, w, h, cx, cy, cw, ch, 5.0f * pp,
                               1.8f * pp, 0xff4d7d, 0.88f, false);
        }
    }

    // Pass 1: Draw highlight frames / circular rings underneath all pill badges
    for (const auto& b : advisor_.badges) {
        if (b.box_w <= 0.0f || b.box_h <= 0.0f) continue;
        float bx = b.norm_coords ? (b.box_cx * (float)w) : toScreenX(b.box_cx);
        float by = b.norm_coords ? (b.box_cy * (float)h) : toScreenY(b.box_cy);
        float bw = b.norm_coords ? (b.box_w * (float)w) : (b.box_w * pp);
        float bh = b.norm_coords ? (b.box_h * (float)h) : (b.box_h * pp);
        if (bw <= 2.0f || bh <= 2.0f) continue;
        uint32_t fill, border, text;
        toneColors(b.tone, fill, border, text);
        if (b.circle_frame) {
            DrawEllipseRing(bits_, w, h, bx, by, bw * 0.5f, bh * 0.5f,
                            (b.glow ? 3.2f : 2.3f) * pp, border, b.glow ? 0.96f : 0.84f,
                            true, b.glow ? 0.14f : 0.08f);
        } else {
            DrawRoundRectFrame(bits_, w, h, bx, by, bw, bh, 8.0f * pp,
                               (b.glow ? 2.6f : 1.8f) * pp, border, b.glow ? 0.90f : 0.72f, b.glow);
        }
    }

    // Pass 1.5: Crisp top-right Hero Challenge corner markers (emerald ✓ = cleared, ruby-pink ★ = uncleared & pickable)
    for (const auto& hc : advisor_.hero_challenge_cards) {
        if (hc.norm_w <= 0.0f || hc.norm_h <= 0.0f) continue;
        float cx = hc.norm_x * (float)w;
        float cy = hc.norm_y * (float)h;
        float cw = hc.norm_w * (float)w;
        float ch = hc.norm_h * (float)h;
        if (cw < 12.0f || ch < 12.0f) continue;
        float bsz = std::clamp(14.5f * pp, 11.0f, std::min(cw * 0.44f, 26.0f));
        float pad = std::max(1.5f, 2.0f * pp);
        float bcx = cx + cw * 0.5f - bsz * 0.5f - pad;
        float bcy = cy - ch * 0.5f + bsz * 0.5f + pad;
        if (hc.won) {
            DrawFilledRoundRect(bits_, w, h, bcx, bcy, bsz, bsz, bsz * 0.28f,
                                0x063526, 0.94f, 0x34d399, std::max(1.0f, 1.15f * pp), 0.98f);
            DrawVectorCheckmark(bits_, w, h, bcx, bcy, bsz * 0.90f, std::max(1.5f, 1.85f * pp), 0xa7f3d0, 0.98f);
        } else if (hc.available) {
            DrawFilledRoundRect(bits_, w, h, bcx, bcy, bsz, bsz, bsz * 0.28f,
                                0x6b0f26, 0.95f, 0xff4d7d, std::max(1.0f, 1.15f * pp), 1.0f);
            DrawVectorStar(bits_, w, h, bcx, bcy, bsz * 0.34f, bsz * 0.15f, 0xfef3c7, 0.98f);
        }
    }

    // Dedicated minimal, borderless HUD readout for normal Dota 2 (5v5 / solo lobby) Net Worth
    if (advisor_.screen_type == "dota5v5") {
        for (const auto& b : advisor_.badges) {
            if (b.label.empty()) continue;
            DrawDota5v5HudNetWorth(bits_, w, h, b.canon_x * pp, b.canon_y * pp, Utf8ToWide(b.label), pp);
        }
        return;
    }

    // Pass 2: Measure exact pill bounds, clamp inside highlight column/viewport, de-overlap stacked pills, then draw!
    const bool compactCardMode = (advisor_.screen_type == "hero_pick" ||
                                  advisor_.screen_type == "shop" ||
                                  advisor_.screen_type == "augment_choice");
    struct PlacedPill {
        float sx, sy;
        int pw, ph;
        float radius, borderW, fontPx;
        uint32_t fill, border, text;
        bool glow, norm;
        std::wstring wlbl;
    };
    std::vector<PlacedPill> pills;
    pills.reserve(advisor_.badges.size());

    for (const auto& b : advisor_.badges) {
        if (b.label.empty()) continue;
        uint32_t fill, border, text;
        toneColors(b.tone, fill, border, text);
        const bool isDota5v5 = (advisor_.screen_type == "dota5v5");
        float sx = isDota5v5 ? (b.canon_x * pp) : (b.norm_coords ? (b.canon_x * (float)w) : toScreenX(b.canon_x));
        float sy = isDota5v5 ? (b.canon_y * pp) : (b.norm_coords ? (b.canon_y * (float)h) : toScreenY(b.canon_y));
        std::wstring wlbl = Utf8ToWide(b.label);
        const bool slim = b.circle_frame || compactCardMode || (b.norm_coords && b.box_w > 0.0f && b.box_w < 0.06f);
        float fontPx = (isDota5v5 ? 11.4f : (slim ? 10.6f : 11.8f)) * pp;
        int txtW = MeasurePillTextWidth(wlbl, fontPx);
        int padX = (int)std::lround((slim ? 14.0f : 20.0f) * pp);
        int minW = (int)std::lround((slim ? 28.0f : 38.0f) * pp);
        int maxW = (int)std::lround((isDota5v5 ? 540.0f : ((b.norm_coords && b.box_w <= 0.0f) ? 740.0f : 230.0f)) * pp);
        maxW = std::min(maxW, std::max(minW, w - 16));
        int pw = std::clamp(txtW + padX, minW, maxW);
        int ph = (int)std::lround((slim ? 19.0f : 22.0f) * pp);
        if (isDota5v5) {
            // Left-anchored right beside Dota Plus stats panel so Net Worth aligns directly next to "ЦЕН"
            sx = b.canon_x * pp + pw * 0.5f;
        }

        // Keep Shop/Augment pills strictly inside their own card/column highlight frame horizontally!
        if (!b.norm_coords && !b.circle_frame && b.box_w > 0.0f &&
            (advisor_.screen_type == "shop" || advisor_.screen_type == "augment_choice")) {
            float boxCx = toScreenX(b.box_cx);
            float boxHalfW = b.box_w * pp * 0.5f;
            if (boxHalfW * 2.0f >= (float)pw + 4.0f) {
                sx = std::clamp(sx, boxCx - boxHalfW + pw * 0.5f + 2.0f, boxCx + boxHalfW - pw * 0.5f - 2.0f);
            }
        }
        sx = std::clamp(sx, pw * 0.5f + 4.0f, (float)w - pw * 0.5f - 4.0f);
        sy = std::clamp(sy, ph * 0.5f + 4.0f, (float)h - ph * 0.5f - 4.0f);

        pills.push_back({sx, sy, pw, ph, (slim ? 6.5f : 7.5f) * pp, (b.glow ? 2.0f : 1.5f) * pp,
                         fontPx, fill, border, text, b.glow, b.norm_coords, std::move(wlbl)});
    }

    // Lightweight vertical de-overlap pass so stacked pills (e.g. adjacent shop components/LTOs) never collide
    const float gapY = 3.0f * pp;
    for (int pass = 0; pass < 3; pass++) {
        for (size_t i = 0; i < pills.size(); i++) {
            if (pills[i].norm) continue;
            for (size_t j = i + 1; j < pills.size(); j++) {
                if (pills[j].norm) continue;
                float dx = std::fabs(pills[i].sx - pills[j].sx);
                float minDx = 0.5f * (float)(pills[i].pw + pills[j].pw) + 2.0f;
                if (dx >= minDx) continue;
                float dy = pills[j].sy - pills[i].sy;
                float minDy = 0.5f * (float)(pills[i].ph + pills[j].ph) + gapY;
                if (std::fabs(dy) < minDy) {
                    float push = (minDy - std::fabs(dy)) * 0.5f + 0.5f;
                    if (dy >= 0.0f) {
                        pills[i].sy -= push;
                        pills[j].sy += push;
                    } else {
                        pills[i].sy += push;
                        pills[j].sy -= push;
                    }
                    pills[i].sy = std::clamp(pills[i].sy, pills[i].ph * 0.5f + 4.0f, (float)h - pills[i].ph * 0.5f - 4.0f);
                    pills[j].sy = std::clamp(pills[j].sy, pills[j].ph * 0.5f + 4.0f, (float)h - pills[j].ph * 0.5f - 4.0f);
                }
            }
        }
    }

    for (const auto& p : pills) {
        DrawPillBadge(bits_, w, h, p.sx, p.sy, p.pw, p.ph, p.radius,
                      p.fill, 0.93f, p.border, p.borderW,
                      p.wlbl, p.text, p.fontPx, p.glow);
    }

    // Pass 3: Optional wide banner pill (Strange Exchange, Hero Pick, Strategy, Shop Save, Souvenir/Event reason)
    if (!advisor_.banner.empty()) {
        std::wstring wban = Utf8ToWide(advisor_.banner);
        const bool isShopBan = (advisor_.screen_type == "shop");
        float fontPx = (isShopBan ? 11.4f : 12.0f) * pp;
        int txtW = MeasurePillTextWidth(wban, fontPx);
        int maxW = std::min((int)std::lround(860.0f * pp), std::max(240, (int)std::lround((float)w * 0.88f)));
        int pw = std::clamp(txtW + (int)std::lround(30.0f * pp), (int)std::lround(210.0f * pp), maxW);
        int ph = (int)std::lround((isShopBan ? 23.0f : 27.0f) * pp);
        float by = (float)h * 0.072f;
        if (advisor_.screen_type == "shop") by = (float)h * 0.038f;
        else if (advisor_.screen_type == "strange_exchange") by = (float)h * 0.865f;
        else if (advisor_.screen_type == "hero_pick") by = (float)h * 0.165f;
        else if (advisor_.screen_type == "hero_select") by = (float)h * 0.895f;
        else if (advisor_.screen_type == "souvenir_choice" || advisor_.screen_type == "event_choice") by = (float)h * 0.735f;
        uint32_t banFill = 0x261a06, banBorder = 0xfbbf24, banTxt = 0xfef3c7;
        if (advisor_.screen_type == "hero_pick" && advisor_.banner.rfind("🏆", 0) == 0) {
            banFill = 0x450d20; banBorder = 0xff4d7d; banTxt = 0xffffff;
        } else if (advisor_.screen_type == "strange_exchange" && advisor_.banner.rfind("🏆", 0) == 0) {
            banFill = 0x063526; banBorder = 0x34d399; banTxt = 0xd1fae5;
        } else if (isShopBan) {
            banFill = 0x102536; banBorder = 0x38bdf8; banTxt = 0xe0f2fe;
        }
        DrawPillBadge(bits_, w, h, (float)w * 0.5f, by, pw, ph, (isShopBan ? 8.0f : 9.0f) * pp,
                      banFill, 0.93f, banBorder, 2.0f * pp,
                      wban, banTxt, fontPx, true);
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
