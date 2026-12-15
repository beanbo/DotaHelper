#include "ui_canvas.h"

#include <algorithm>
#include <cmath>

namespace dh {

namespace {

inline uint32_t BlendRgb(uint32_t dst, uint32_t src, float a) {
    if (a >= 0.999f) return src;
    if (a <= 0.001f) return dst;
    int ia = (int)(a * 256.0f + 0.5f);
    uint32_t rb = ((((src & 0xff00ff) * ia) + ((dst & 0xff00ff) * (256 - ia))) >> 8) & 0xff00ff;
    uint32_t g = ((((src & 0x00ff00) * ia) + ((dst & 0x00ff00) * (256 - ia))) >> 8) & 0x00ff00;
    return rb | g;
}

inline float RRDist(float px, float py, float cx, float cy, float hx, float hy, float r) {
    float qx = std::fabs(px - cx) - (hx - r);
    float qy = std::fabs(py - cy) - (hy - r);
    float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

// Minimal IDWriteTextRenderer targeting IDWriteBitmapRenderTarget (FastMD pattern, zero Direct2D!)
class SimpleDWriteRenderer final : public IDWriteTextRenderer {
public:
    IDWriteBitmapRenderTarget* brt;
    IDWriteRenderingParams* params;
    COLORREF color;

    SimpleDWriteRenderer(IDWriteBitmapRenderTarget* b, IDWriteRenderingParams* p, uint32_t rgb)
        : brt(b), params(p), color(RGB((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** obj) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDWritePixelSnapping) || iid == __uuidof(IDWriteTextRenderer)) {
            *obj = this;
            return S_OK;
        }
        *obj = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* isDisabled) override {
        *isDisabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) override {
        return brt->GetCurrentTransform(m);
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* ppd) override {
        *ppd = brt->GetPixelsPerDip();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baselineX, FLOAT baselineY, DWRITE_MEASURING_MODE mode,
                                           DWRITE_GLYPH_RUN const* run, DWRITE_GLYPH_RUN_DESCRIPTION const*,
                                           IUnknown*) override {
        return brt->DrawGlyphRun(baselineX, baselineY, mode, run, params, color, nullptr);
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, DWRITE_UNDERLINE const*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, DWRITE_STRIKETHROUGH const*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void* ctx, FLOAT ox, FLOAT oy, IDWriteInlineObject* obj,
                                               BOOL isSideways, BOOL isRightToLeft, IUnknown* eff) override {
        return obj ? obj->Draw(ctx, this, ox, oy, isSideways, isRightToLeft, eff) : S_OK;
    }
};

}  // namespace

UiCanvas::UiCanvas() = default;

UiCanvas::~UiCanvas() {
    for (auto& [_, fmt] : formats_) if (fmt) fmt->Release();
    formats_.clear();
    if (brt_) brt_->Release();
    if (params_) params_->Release();
    if (interop_) interop_->Release();
    if (fac_) fac_->Release();
}

bool UiCanvas::Init() {
    if (interop_) return true;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&fac_))) return false;
    if (FAILED(fac_->GetGdiInterop(&interop_))) {
        fac_->Release();
        fac_ = nullptr;
        return false;
    }
    fac_->CreateRenderingParams(&params_);
    return true;
}

void UiCanvas::SetLang(Lang lang) {
    if (lang_ == lang) return;
    lang_ = lang;
    for (auto& [_, fmt] : formats_) if (fmt) fmt->Release();
    formats_.clear();
}

void UiCanvas::Resize(int widthPx, int heightPx, float dpiScale) {
    if (widthPx <= 0 || heightPx <= 0 || widthPx > 16384 || heightPx > 16384 || (uint64_t)widthPx * heightPx > 32u * 1024 * 1024) return;
    if (!interop_ && !Init()) return;
    const int width = std::max(1, widthPx), height = std::max(1, heightPx);
    if (brt_) {
        if (FAILED(brt_->Resize((UINT32)width, (UINT32)height))) {
            // Re-validate existing backing surface so stale pointers are never left behind on partial Resize failure.
            HDC prevDc = brt_->GetMemoryDC();
            DIBSECTION prevDs{};
            if (!prevDc || GetObjectW(GetCurrentObject(prevDc, OBJ_BITMAP), sizeof(prevDs), &prevDs) != sizeof(prevDs) ||
                !prevDs.dsBm.bmBits || prevDs.dsBm.bmWidth < w_ || std::abs(prevDs.dsBm.bmHeight) < h_) {
                bits_ = row0_ = nullptr;
                memDc_ = nullptr;
                w_ = h_ = 0;
            }
            return;
        }
    } else if (FAILED(interop_->CreateBitmapRenderTarget(nullptr, (UINT32)width, (UINT32)height, &brt_)))
        return;
    HDC dc = brt_->GetMemoryDC();
    DIBSECTION ds{};
    if (!dc || GetObjectW(GetCurrentObject(dc, OBJ_BITMAP), sizeof(ds), &ds) != sizeof(ds) ||
        !ds.dsBm.bmBits || ds.dsBm.bmWidth < width || std::abs(ds.dsBm.bmHeight) < height || ds.dsBm.bmBitsPixel != 32) {
        bits_ = row0_ = nullptr;
        memDc_ = nullptr;
        w_ = h_ = 0;
        return;
    }
    w_ = width;
    h_ = height;
    scale_ = std::max(0.5f, dpiScale);
    brt_->SetPixelsPerDip(scale_);
    memDc_ = dc;
    bits_ = (uint32_t*)ds.dsBm.bmBits;
    ptrdiff_t pitch = ds.dsBm.bmWidthBytes / 4;
    // Probe orientation directly via GDI (FastMD proven trick — never trust biHeight sign on BRT!)
    uint32_t save = bits_[0];
    bits_[0] = 0;
    SetPixelV(memDc_, 0, 0, RGB(1, 2, 3));
    GdiFlush();
    bool topDown = (bits_[0] & 0xffffff) == 0x010203;
    bits_[0] = save;
    const int dibH = std::abs(ds.dsBm.bmHeight);
    if (!topDown) { row0_ = bits_ + (size_t)(dibH - 1) * pitch; stride_ = -pitch; }
    else { row0_ = bits_; stride_ = pitch; }
}

void UiCanvas::Begin() {
    clips_.clear();
    if (memDc_) {
        SelectClipRgn(memDc_, nullptr);
        GdiFlush();
    }
}

void UiCanvas::End() {
    clips_.clear();
    if (memDc_) {
        SelectClipRgn(memDc_, nullptr);
        GdiFlush();
    }
}

void UiCanvas::Present(HDC targetDc, int widthPx, int heightPx) {
    if (memDc_ && targetDc) {
        BitBlt(targetDc, 0, 0, std::min(w_, widthPx), std::min(h_, heightPx), memDc_, 0, 0, SRCCOPY);
    }
}

void UiCanvas::PushClip(float l, float t, float r, float b) {
    int x0 = (int)std::floor(l * scale_), y0 = (int)std::floor(t * scale_);
    int x1 = (int)std::ceil(r * scale_), y1 = (int)std::ceil(b * scale_);
    ClipPx(x0, y0, x1, y1);
    clips_.push_back({x0, y0, x1, y1});
    if (memDc_) {
        HRGN rgn = (x1 > x0 && y1 > y0) ? CreateRectRgn(x0, y0, x1, y1) : CreateRectRgn(0, 0, 0, 0);
        SelectClipRgn(memDc_, rgn);
        DeleteObject(rgn);
    }
}

void UiCanvas::PopClip() {
    if (!clips_.empty()) clips_.pop_back();
    if (memDc_) {
        if (clips_.empty()) {
            SelectClipRgn(memDc_, nullptr);
        } else {
            const auto& c = clips_.back();
            HRGN rgn = (c.r > c.l && c.b > c.t) ? CreateRectRgn(c.l, c.t, c.r, c.b) : CreateRectRgn(0, 0, 0, 0);
            SelectClipRgn(memDc_, rgn);
            DeleteObject(rgn);
        }
    }
}

bool UiCanvas::CurrentClipDip(float& l, float& t, float& r, float& b) const {
    if (clips_.empty()) return false;
    const auto& c = clips_.back();
    l = c.l / scale_;
    t = c.t / scale_;
    r = c.r / scale_;
    b = c.b / scale_;
    return true;
}

void UiCanvas::ClipPx(int& x0, int& y0, int& x1, int& y1) const {
    x0 = std::max(x0, 0); y0 = std::max(y0, 0);
    x1 = std::min(x1, w_); y1 = std::min(y1, h_);
    if (!clips_.empty()) {
        const auto& c = clips_.back();
        x0 = std::max(x0, c.l); y0 = std::max(y0, c.t);
        x1 = std::min(x1, c.r); y1 = std::min(y1, c.b);
    }
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
}

void UiCanvas::Clear(uint32_t rgb) {
    if (!bits_) return;
    const int w = w_, h = h_;
    for (int y = 0; y < h; y++) {
        uint32_t* p = Row(y);
        for (int x = 0; x < w; x++) p[x] = rgb;
    }
}

void UiCanvas::FillRect(float l, float t, float r, float b, uint32_t rgb) {
    if (!bits_) return;
    int x0 = (int)std::lround(l * scale_), y0 = (int)std::lround(t * scale_);
    int x1 = (int)std::lround(r * scale_), y1 = (int)std::lround(b * scale_);
    ClipPx(x0, y0, x1, y1);
    for (int y = y0; y < y1; y++) {
        uint32_t* p = Row(y);
        for (int x = x0; x < x1; x++) p[x] = rgb;
    }
}

void UiCanvas::RoundRectPx(float l, float t, float r, float b, float rad, uint32_t rgb, float alpha, float strokeW) {
    if (!bits_ || r <= l || b <= t) return;
    float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
    float hx = (r - l) * 0.5f, hy = (b - t) * 0.5f;
    rad = std::min(rad, std::min(hx, hy));

    auto drawBand = [&](float bl, float bt, float br, float bb, auto sdf) {
        int x0 = (int)std::floor(bl) - 1, y0 = (int)std::floor(bt) - 1;
        int x1 = (int)std::ceil(br) + 1, y1 = (int)std::ceil(bb) + 1;
        ClipPx(x0, y0, x1, y1);
        for (int y = y0; y < y1; y++) {
            uint32_t* p = Row(y);
            float py = y + 0.5f;
            for (int x = x0; x < x1; x++) {
                float a = sdf(x + 0.5f, py) * alpha;
                if (a <= 0.0f) continue;
                p[x] = BlendRgb(p[x], rgb, a > 1.0f ? 1.0f : a);
            }
        }
    };

    if (strokeW <= 0.0f) {
        auto sdf = [&](float px, float py) { return std::clamp(0.5f - RRDist(px, py, cx, cy, hx, hy, rad), 0.0f, 1.0f); };
        if (alpha >= 0.999f) {
            int iy0 = (int)std::ceil(t + rad), iy1 = (int)std::floor(b - rad);
            int ix0 = (int)std::ceil(l), ix1 = (int)std::floor(r);
            int cx0 = ix0, cy0 = iy0, cx1 = ix1, cy1 = iy1;
            ClipPx(cx0, cy0, cx1, cy1);
            for (int y = cy0; y < cy1; y++) { uint32_t* p = Row(y); for (int x = cx0; x < cx1; x++) p[x] = rgb; }
            drawBand(l, t, r, (float)iy0, sdf);
            drawBand(l, (float)iy1, r, b, sdf);
            if (ix0 > l) drawBand(l, (float)iy0, (float)ix0, (float)iy1, sdf);
            if (ix1 < r) drawBand((float)ix1, (float)iy0, r, (float)iy1, sdf);
        } else {
            // Single non-overlapping pass avoids 1px double-blended seams on semi-transparent panels/tooltips.
            drawBand(l, t, r, b, sdf);
        }
    } else {
        drawBand(l, t, r, b, [&](float px, float py) {
            float d = RRDist(px, py, cx, cy, hx, hy, rad);
            float outer = std::clamp(0.5f - d, 0.0f, 1.0f);
            float inner = std::clamp(0.5f - (d + strokeW), 0.0f, 1.0f);
            return outer - inner;
        });
    }
}

void UiCanvas::FillRoundRect(float l, float t, float r, float b, float radius, uint32_t rgb, float alpha) {
    RoundRectPx(l * scale_, t * scale_, r * scale_, b * scale_, radius * scale_, rgb, alpha, 0.0f);
}

void UiCanvas::StrokeRoundRect(float l, float t, float r, float b, float radius, float strokeW, uint32_t rgb, float alpha) {
    RoundRectPx(l * scale_, t * scale_, r * scale_, b * scale_, radius * scale_, rgb, alpha, strokeW * scale_);
}

void UiCanvas::FillCircle(float cx, float cy, float radius, uint32_t rgb, float alpha) {
    if (!bits_) return;
    cx *= scale_; cy *= scale_; radius *= scale_;
    int x0 = (int)std::floor(cx - radius) - 1, y0 = (int)std::floor(cy - radius) - 1;
    int x1 = (int)std::ceil(cx + radius) + 1, y1 = (int)std::ceil(cy + radius) + 1;
    ClipPx(x0, y0, x1, y1);
    for (int y = y0; y < y1; y++) {
        uint32_t* p = Row(y);
        float py = y + 0.5f;
        for (int x = x0; x < x1; x++) {
            float a = std::clamp(0.5f - (std::hypot(x + 0.5f - cx, py - cy) - radius), 0.0f, 1.0f) * alpha;
            if (a > 0.0f) p[x] = BlendRgb(p[x], rgb, a);
        }
    }
}

void UiCanvas::Line(float x0, float y0, float x1, float y1, float w, uint32_t rgb) {
    if (!bits_) return;
    x0 *= scale_; y0 *= scale_; x1 *= scale_; y1 *= scale_;
    float hw = w * scale_ * 0.5f;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    int lx0 = (int)std::floor(std::min(x0, x1) - hw) - 1, ly0 = (int)std::floor(std::min(y0, y1) - hw) - 1;
    int lx1 = (int)std::ceil(std::max(x0, x1) + hw) + 1, ly1 = (int)std::ceil(std::max(y0, y1) + hw) + 1;
    ClipPx(lx0, ly0, lx1, ly1);
    for (int y = ly0; y < ly1; y++) {
        uint32_t* p = Row(y);
        float py = y + 0.5f;
        for (int x = lx0; x < lx1; x++) {
            float tt = len2 > 0 ? std::clamp(((x + 0.5f - x0) * dx + (py - y0) * dy) / len2, 0.0f, 1.0f) : 0.0f;
            float ex = (x + 0.5f) - (x0 + tt * dx), ey = py - (y0 + tt * dy);
            float a = std::clamp(0.5f - (std::sqrt(ex * ex + ey * ey) - hw), 0.0f, 1.0f);
            if (a > 0.0f) p[x] = BlendRgb(p[x], rgb, a);
        }
    }
}

IDWriteTextFormat* UiCanvas::GetFormat(float sizeDip, bool bold, Align align, bool wrap, bool mono) {
    uint64_t key = ((uint64_t)(int)std::lround(sizeDip * 10.0f) << 16) |
                   ((uint64_t)bold << 8) | ((uint64_t)(int)align << 4) | ((uint64_t)wrap << 2) | (uint64_t)mono;
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;
    if (!fac_) return nullptr;

    IDWriteTextFormat* fmt = nullptr;
    const wchar_t* family = mono ? L"Cascadia Mono" : LangUiFont(lang_);
    const wchar_t* loc = LangDWriteLocale(lang_);
    DWRITE_FONT_WEIGHT wt = bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    if (FAILED(fac_->CreateTextFormat(family, nullptr, wt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      sizeDip, loc, &fmt))) {
        fac_->CreateTextFormat(L"Segoe UI", nullptr, wt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                               sizeDip, loc, &fmt);
    }
    if (fmt) {
        fmt->SetTextAlignment(align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                     : (align == Align::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING));
        fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (!wrap) {
            DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            IDWriteInlineObject* ell = nullptr;
            fac_->CreateEllipsisTrimmingSign(fmt, &ell);
            fmt->SetTrimming(&tr, ell);
            if (ell) ell->Release();
        }
        formats_[key] = fmt;
    }
    return fmt;
}

void UiCanvas::DrawTextW(const std::wstring& text, float x, float y, float maxW, float maxH,
                         float sizeDip, uint32_t rgb, bool bold, Align align, bool wrap, bool mono) {
    if (!fac_ || !brt_ || !bits_ || text.empty() || maxW <= 1.0f || maxH <= 1.0f) return;
    auto* fmt = GetFormat(sizeDip, bold, align, wrap, mono);
    if (!fmt) return;
    IDWriteTextLayout* layout = nullptr;
    if (SUCCEEDED(fac_->CreateTextLayout(text.c_str(), (UINT32)text.size(), fmt, maxW, maxH, &layout)) && layout) {
        PushClip(x - 1.0f, y - 1.0f, x + maxW + 1.0f, y + maxH + 2.0f);
        const auto& clip = clips_.back();
        if (clip.r > clip.l && clip.b > clip.t) {
            DWRITE_TEXT_METRICS m{};
            DWRITE_OVERHANG_METRICS oh{};
            layout->GetMetrics(&m);
            layout->GetOverhangMetrics(&oh);

            // Compute full ink bounding box in pixels (covers wrapped overflow + emoji/ClearType overhangs)
            float inkL = x + std::min({0.0f, m.left, -oh.left});
            float inkT = y + std::min({0.0f, m.top, -oh.top});
            float inkR = x + std::max({maxW, m.left + m.widthIncludingTrailingWhitespace, maxW + oh.right});
            float inkB = y + std::max({maxH, m.top + m.height, maxH + oh.bottom});
            int pad = (int)std::ceil(10.0f * scale_) + 4;
            int bx0 = std::max(0, (int)std::floor(inkL * scale_) - pad);
            int by0 = std::max(0, (int)std::floor(inkT * scale_) - pad);
            int bx1 = std::min(w_, (int)std::ceil(inkR * scale_) + pad);
            int by1 = std::min(h_, (int)std::ceil(inkB * scale_) + pad);

            if (bx1 > clip.l && bx0 < clip.r && by1 > clip.t && by0 < clip.b) {
                SimpleDWriteRenderer r(brt_, params_, rgb);
                if (bx0 >= clip.l && by0 >= clip.t && bx1 <= clip.r && by1 <= clip.b) {
                    // Fast path: ink lies completely inside the active clip rect
                    layout->Draw(nullptr, &r, x, y);
                } else {
                    // Pixel-exact clipping: IDWriteBitmapRenderTarget::DrawGlyphRun bypasses GDI SelectClipRgn,
                    // so back up the exterior strips (B \ C) in DIB memory, render glyphs, then restore them!
                    int ix0 = std::max(bx0, clip.l), iy0 = std::max(by0, clip.t);
                    int ix1 = std::min(bx1, clip.r), iy1 = std::min(by1, clip.b);
                    struct Strip { int x0, y0, x1, y1; };
                    Strip strips[4] = {
                        {bx0, by0, bx1, iy0},  // top
                        {bx0, iy1, bx1, by1},  // bottom
                        {bx0, iy0, ix0, iy1},  // left
                        {ix1, iy0, bx1, iy1},  // right
                    };
                    size_t totalPx = 0;
                    for (const auto& s : strips) {
                        if (s.x1 > s.x0 && s.y1 > s.y0) totalPx += (size_t)(s.x1 - s.x0) * (size_t)(s.y1 - s.y0);
                    }
                    clipBackup_.resize(totalPx);
                    GdiFlush();
                    uint32_t* dst = clipBackup_.data();
                    for (const auto& s : strips) {
                        int sw = s.x1 - s.x0;
                        if (sw <= 0 || s.y1 <= s.y0) continue;
                        for (int yy = s.y0; yy < s.y1; yy++) {
                            memcpy(dst, Row(yy) + s.x0, (size_t)sw * sizeof(uint32_t));
                            dst += sw;
                        }
                    }

                    layout->Draw(nullptr, &r, x, y);
                    GdiFlush();

                    const uint32_t* src = clipBackup_.data();
                    for (const auto& s : strips) {
                        int sw = s.x1 - s.x0;
                        if (sw <= 0 || s.y1 <= s.y0) continue;
                        for (int yy = s.y0; yy < s.y1; yy++) {
                            memcpy(Row(yy) + s.x0, src, (size_t)sw * sizeof(uint32_t));
                            src += sw;
                        }
                    }
                }
            }
        }
        PopClip();
        layout->Release();
    }
}

void UiCanvas::DrawTextUtf8(const std::string& text, float x, float y, float maxW, float maxH,
                            float sizeDip, uint32_t rgb, bool bold, Align align, bool wrap, bool mono) {
    DrawTextW(Utf8ToWide(text), x, y, maxW, maxH, sizeDip, rgb, bold, align, wrap, mono);
}

float UiCanvas::MeasureTextHeightUtf8(const std::string& text, float maxW, float sizeDip, bool bold) {
    if (!fac_ || text.empty() || maxW <= 1.0f) return sizeDip * 1.3f;
    auto* fmt = GetFormat(sizeDip, bold, Align::Left, true, false);
    if (!fmt) return sizeDip * 1.3f;
    auto w = Utf8ToWide(text);
    IDWriteTextLayout* layout = nullptr;
    float h = sizeDip * 1.3f;
    if (SUCCEEDED(fac_->CreateTextLayout(w.c_str(), (UINT32)w.size(), fmt, maxW, 2000.0f, &layout)) && layout) {
        DWRITE_TEXT_METRICS m{};
        if (SUCCEEDED(layout->GetMetrics(&m))) h = m.height;
        layout->Release();
    }
    return h;
}

void UiCanvas::DrawImage(const RgbaImage& img, float l, float t, float r, float b) {
    if (!bits_ || img.empty()) return;
    int x0 = (int)std::lround(l * scale_), y0 = (int)std::lround(t * scale_);
    int x1 = (int)std::lround(r * scale_), y1 = (int)std::lround(b * scale_);
    int dw = x1 - x0, dh = y1 - y0;
    if (dw <= 0 || dh <= 0) return;
    int cx0 = x0, cy0 = y0, cx1 = x1, cy1 = y1;
    ClipPx(cx0, cy0, cx1, cy1);
    if (cx0 >= cx1 || cy0 >= cy1) return;

    for (int y = cy0; y < cy1; y++) {
        int sy = std::min(img.h - 1, (int)(((y - y0) + 0.5f) * img.h / (float)dh));
        const uint8_t* srow = img.bgra.data() + (size_t)sy * img.w * 4;
        uint32_t* drow = Row(y);
        for (int x = cx0; x < cx1; x++) {
            int sx = std::min(img.w - 1, (int)(((x - x0) + 0.5f) * img.w / (float)dw));
            const uint8_t* sp = srow + (size_t)sx * 4;
            uint32_t a = sp[3];
            uint32_t srcRgb = ((uint32_t)sp[2] << 16) | ((uint32_t)sp[1] << 8) | (uint32_t)sp[0];
            if (a == 255) {
                drow[x] = srcRgb;
            } else if (a > 0) {
                // Assumes premultiplied BGRA from DecodeImageFile(..., true)
                uint32_t d = drow[x];
                uint32_t ia = 255 - a;
                uint32_t rb = (srcRgb & 0xff00ff) + ((((d & 0xff00ff) * ia) >> 8) & 0xff00ff);
                uint32_t g = (srcRgb & 0x00ff00) + ((((d & 0x00ff00) * ia) >> 8) & 0x00ff00);
                drow[x] = (rb & 0xff00ff) | (g & 0x00ff00);
            }
        }
    }
}

void UiCanvas::DrawQr(const QrMatrix& qr, float l, float t, float sizeDip) {
    FillRoundRect(l, t, l + sizeDip, t + sizeDip, 10.0f, 0xffffff);
    if (qr.size <= 0) return;
    const float pad = 10.0f;
    float inner = sizeDip - pad * 2.0f;
    float cell = inner / (float)qr.size;
    // Snap cell size to integer pixels for razor-sharp QR edges!
    float cellPx = std::max(1.0f, std::floor(cell * scale_));
    float totalDip = (cellPx * qr.size) / scale_;
    float ox = l + (sizeDip - totalDip) * 0.5f;
    float oy = t + (sizeDip - totalDip) * 0.5f;
    float cDip = cellPx / scale_;
    for (int y = 0; y < qr.size; y++) {
        for (int x = 0; x < qr.size; x++) {
            if (qr.at(x, y)) {
                FillRect(ox + x * cDip, oy + y * cDip, ox + (x + 1) * cDip, oy + (y + 1) * cDip, 0x0b0e14);
            }
        }
    }
}

}  // namespace dh
