#pragma once

#include "common.h"
#include "system_tools.h"

#include <dwrite.h>
#include <unordered_map>

namespace dh {

// FastMD-inspired DirectWrite -> GDI 32-bpp DIB Canvas (ZERO Direct2D, ZERO Direct3D, ZERO GPU device!)
class UiCanvas {
public:
    UiCanvas();
    ~UiCanvas();

    bool Init();
    void SetLang(Lang lang);
    void Resize(int widthPx, int heightPx, float dpiScale);
    void Begin();
    void End();
    void Present(HDC targetDc, int widthPx, int heightPx);

    float Scale() const { return scale_; }
    int WidthPx() const { return w_; }
    int HeightPx() const { return h_; }
    float WidthDip() const { return w_ / scale_; }
    float HeightDip() const { return h_ / scale_; }

    // Clipping stack (in DIPs)
    void PushClip(float l, float t, float r, float b);
    void PopClip();
    bool CurrentClipDip(float& l, float& t, float& r, float& b) const;

    // SDF anti-aliased primitives (colors are 0xRRGGBB)
    void Clear(uint32_t rgb);
    void FillRect(float l, float t, float r, float b, uint32_t rgb);
    void FillRoundRect(float l, float t, float r, float b, float radius, uint32_t rgb, float alpha = 1.0f);
    void StrokeRoundRect(float l, float t, float r, float b, float radius, float strokeW, uint32_t rgb, float alpha = 1.0f);
    void FillCircle(float cx, float cy, float radius, uint32_t rgb, float alpha = 1.0f);
    void Line(float x0, float y0, float x1, float y1, float w, uint32_t rgb);

    // DirectWrite crisp ClearType text (cached formats)
    enum class Align { Left = 0, Center = 1, Right = 2 };
    void DrawTextW(const std::wstring& text, float x, float y, float maxW, float maxH,
                   float sizeDip, uint32_t rgb, bool bold = false, Align align = Align::Left,
                   bool wrap = false, bool mono = false);
    void DrawTextUtf8(const std::string& text, float x, float y, float maxW, float maxH,
                      float sizeDip, uint32_t rgb, bool bold = false, Align align = Align::Left,
                      bool wrap = false, bool mono = false);
    float MeasureTextHeightUtf8(const std::string& text, float maxW, float sizeDip, bool bold = false);

    // Premultiplied BGRA image drawing (app icon, hero portraits)
    void DrawImage(const RgbaImage& img, float l, float t, float r, float b);

    // Pixel-crisp native QR code rendering directly into DIB
    void DrawQr(const QrMatrix& qr, float l, float t, float sizeDip);

private:
    struct ClipRect { int l, t, r, b; };

    IDWriteFactory* fac_ = nullptr;
    IDWriteGdiInterop* interop_ = nullptr;
    IDWriteBitmapRenderTarget* brt_ = nullptr;
    IDWriteRenderingParams* params_ = nullptr;
    HDC memDc_ = nullptr;
    uint32_t* bits_ = nullptr;
    uint32_t* row0_ = nullptr;
    ptrdiff_t stride_ = 0;
    int w_ = 0, h_ = 0;
    float scale_ = 1.0f;
    Lang lang_ = Lang::En;
    std::vector<ClipRect> clips_;
    std::vector<uint32_t> clipBackup_;
    std::unordered_map<uint64_t, IDWriteTextFormat*> formats_;

    inline uint32_t* Row(int y) { return row0_ + (ptrdiff_t)y * stride_; }
    void ClipPx(int& x0, int& y0, int& x1, int& y1) const;
    IDWriteTextFormat* GetFormat(float sizeDip, bool bold, Align align, bool wrap, bool mono);
    void RoundRectPx(float l, float t, float r, float b, float rad, uint32_t rgb, float alpha, float strokeW);
};

}  // namespace dh
