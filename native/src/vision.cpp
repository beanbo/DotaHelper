#include "vision.h"
#include "shop_price.h"
#include "capture.h"

#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <cmath>
#include <queue>
#include <set>
#include <tuple>
#include <unordered_set>

namespace dh {

void BlitResampleSubrect(const RgbaImage& src, float sx0, float sy0, float sx1, float sy1,
                         RgbaImage& dst, int dx0, int dy0, int dx1, int dy1);

namespace {

void PatchStats(const RgbaImage& img, int x0, int y0, int x1, int y1, float& meanOut, float& stdOut, uint8_t& maxOut);

bool DetectAvx2Fma() {
    int info[4]{};
    __cpuid(info, 0);
    if (info[0] < 7) return false;
    int f1[4]{}, f7[4]{};
    __cpuid(f1, 1);
    __cpuidex(f7, 7, 0);
    bool osXsave = (f1[2] & (1 << 27)) != 0;
    bool avx = (f1[2] & (1 << 28)) != 0;
    bool fma = (f1[2] & (1 << 12)) != 0;
    bool avx2 = (f7[1] & (1 << 5)) != 0;
    if (!(osXsave && avx && fma && avx2)) return false;
    unsigned long long xcr0 = _xgetbv(0);
    return (xcr0 & 0x6) == 0x6;
}

const bool g_hasAvx2Fma = DetectAvx2Fma();

inline float DotProdAvx2(const float* __restrict a, const float* __restrict b, int n) {
    __m256 s0 = _mm256_setzero_ps();
    __m256 s1 = _mm256_setzero_ps();
    int i = 0;
    for (; i + 15 < n; i += 16) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
        s1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), s1);
    }
    s0 = _mm256_add_ps(s0, s1);
    for (; i + 7 < n; i += 8) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
    }
    __m128 lo = _mm256_castps256_ps128(s0);
    __m128 hi = _mm256_extractf128_ps(s0, 1);
    __m128 sum4 = _mm_add_ps(lo, hi);
    __m128 shuf = _mm_movehdup_ps(sum4);
    __m128 sums = _mm_add_ps(sum4, shuf);
    shuf = _mm_movehl_ps(shuf, sums);
    sums = _mm_add_ss(sums, shuf);
    float total = _mm_cvtss_f32(sums);
    for (; i < n; i++) total += a[i] * b[i];
    return total;
}

inline float DotProdSse(const float* __restrict a, const float* __restrict b, int n) {
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
    int i = 0;
    for (; i + 3 < n; i += 4) {
        s0 += a[i + 0] * b[i + 0];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }
    float sum = (s0 + s1) + (s2 + s3);
    for (; i < n; i++) sum += a[i] * b[i];
    return sum;
}

inline float DotProd(const float* __restrict a, const float* __restrict b, int n) {
    return g_hasAvx2Fma ? DotProdAvx2(a, b, n) : DotProdSse(a, b, n);
}

// OpenCV-exact BGR -> HSV conversion: H in [0..179], S in [0..255], V in [0..255]
inline void BgrToHsv(uint8_t b, uint8_t g, uint8_t r, int& H, int& S, int& V) {
    int mx = std::max({(int)b, (int)g, (int)r});
    int mn = std::min({(int)b, (int)g, (int)r});
    int diff = mx - mn;
    V = mx;
    S = (mx > 0) ? (diff * 255 / mx) : 0;
    if (diff == 0) {
        H = 0;
        return;
    }
    int h = 0;
    if (mx == r) h = (30 * ((int)g - (int)b)) / diff;
    else if (mx == g) h = 60 + (30 * ((int)b - (int)r)) / diff;
    else h = 120 + (30 * ((int)r - (int)g)) / diff;
    if (h < 0) h += 180;
    H = h;
}

bool NormalizeZeroMean(float* v, int n) {
    double sum = 0.0;
    for (int i = 0; i < n; i++) sum += v[i];
    float mean = (float)(sum / std::max(1, n));
    double norm2 = 0.0;
    for (int i = 0; i < n; i++) {
        v[i] -= mean;
        norm2 += (double)v[i] * v[i];
    }
    float norm = (float)std::sqrt(norm2);
    if (norm < 1e-4f) return false;
    float inv = 1.0f / norm;
    for (int i = 0; i < n; i++) v[i] *= inv;
    return true;
}

void BuildMaskIndices(int w, int h, const std::string& mode, std::vector<int>& outIdx) {
    outIdx.clear();
    if (mode == "circle" || mode == "cog") {
        float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f, r2 = mode == "cog" ? 10.0f : std::min(w, h) * 0.43f;
        r2 *= r2;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r2) outIdx.push_back(y * w + x);
    } else if (mode == "circle_no_curse") {
        // Circular 24x24 augment icon mask excluding the fixed top-left red Eldritch curse eye badge!
        float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f, r2 = (std::min(w, h) * 0.43f) * (std::min(w, h) * 0.43f);
        float eyeCx = (float)w * (3.5f / 24.0f), eyeCy = (float)h * (3.5f / 24.0f), eyeR2 = ((float)std::min(w, h) * (9.5f / 24.0f));
        eyeR2 *= eyeR2;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                float ed2 = (x - eyeCx) * (x - eyeCx) + (y - eyeCy) * (y - eyeCy);
                if (d2 <= r2 && ed2 > eyeR2) outIdx.push_back(y * w + x);
            }
    } else if (mode == "circle_cd") {
        // Outer ring of 30x30 souvenir icon — masks center cooldown timer text!
        float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f;
        float rIn2 = 7.2f * 7.2f, rOut2 = (std::min(w, h) * 0.45f) * (std::min(w, h) * 0.45f);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (d2 >= rIn2 && d2 <= rOut2) outIdx.push_back(y * w + x);
            }
    } else if (mode == "inv") {
        // Ignore top 9px keybind badges, full left augment-hexagon column (up to 6 stacked hexagons!), and bottom-right stack/charge corner
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (y < 9) continue;
                if (y >= 9 && x < 15) continue;
                if (y >= 22 && x >= 33) continue;
                outIdx.push_back(y * w + x);
            }
    } else if (mode == "inv_cd") {
        // Cooldown-resilient inventory mask: excludes top keybind, full left augment-hexagon column, and center countdown digits
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (y < 9) continue;
                if (y >= 9 && x < 15) continue;
                if (y >= 22 && x >= 34) continue;
                if (x >= 15 && x <= 30 && y >= 10 && y <= 22) continue;
                outIdx.push_back(y * w + x);
            }
    } else if (mode == "bp") {
        // Normal Dota 2 desaturated 3-slot backpack (38x23): exclude 1px dark vignette border and bottom-right white charge digit!
        for (int y = 1; y < h - 1; y++)
            for (int x = 1; x < w - 1; x++) {
                if (x >= 23 && y >= 11) continue;
                outIdx.push_back(y * w + x);
            }
    } else if (mode == "hud_hero") {
        // Valve LocalPlayer top-left HUD portrait (76x43 @ (116,5) in canonical 1280x788):
        // Excludes top #HeroHealth bar (y < 6), bottom 3-4 life hearts + player color bar (y >= 32),
        // and the slanted parallelogram mask edges (portrait_mask_png.vtex: ~0.15 px/row slant).
        for (int y = 6; y < 32 && y < h; y++) {
            int lx = std::max(0, (int)std::lround(7.5f - 0.15f * (float)y));
            int rx = std::min(w, (int)std::lround(74.5f - 0.15f * (float)y));
            for (int x = lx; x < rx; x++) outIdx.push_back(y * w + x);
        }
    } else if (mode == "hud_ally") {
        // Valve ally top-left HUD portrait (56x32 @ ({190,244,298},5) in canonical 1280x788):
        // Excludes top #HeroHealth bar (y < 5), bottom hearts + player color bar (y >= 24), and slanted edges.
        for (int y = 5; y < 24 && y < h; y++) {
            int lx = std::max(0, (int)std::lround(5.5f - 0.15f * (float)y));
            int rx = std::min(w, (int)std::lround(55.0f - 0.15f * (float)y));
            for (int x = lx; x < rx; x++) outIdx.push_back(y * w + x);
        }
    } else if (mode == "dead_hero") {
        // Dead LocalPlayer top-left HUD portrait (76x43 grayscale):
        // Same parallelogram + HP/hearts cutout as hud_hero, plus center white respawn countdown timer!
        for (int y = 6; y < 32 && y < h; y++) {
            int lx = std::max(0, (int)std::lround(7.5f - 0.15f * (float)y));
            int rx = std::min(w, (int)std::lround(74.5f - 0.15f * (float)y));
            for (int x = lx; x < rx; x++) {
                if (x >= 22 && x <= 54 && y >= 8 && y < 32) continue;
                outIdx.push_back(y * w + x);
            }
        }
    } else if (mode == "locked_hero") {
        // Portrait mask for locked hero cards in Strange Exchange left panel (excludes bottom-left white padlock!)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (y >= 20 && x < 22) continue;
                outIdx.push_back(y * w + x);
            }
    }
}

void AppendGrayBankEntry(const RgbaImage& decoded, const std::string& stem, TemplateBank& bank, std::vector<float>& tmp) {
    RgbaImage rz = ResizeBgra(decoded, bank.w, bank.h);
    const int nPix = bank.mask_indices.empty() ? (bank.w * bank.h) : (int)bank.mask_indices.size();
    for (int k = 0; k < nPix; k++) {
        int i = bank.mask_indices.empty() ? k : bank.mask_indices[k];
        const uint8_t* p = rz.bgra.data() + (size_t)i * 4;
        tmp[k] = 0.11f * (float)p[0] + 0.59f * (float)p[1] + 0.30f * (float)p[2];
    }
    if (!NormalizeZeroMean(tmp.data(), bank.dim)) return;
    bank.ids.push_back(stem);
    bank.mat.insert(bank.mat.end(), tmp.begin(), tmp.begin() + bank.dim);
}

void MatchGrayPatch(const RgbaImage& img, int x, int y, const TemplateBank& bank,
                    int pad, int step, std::string& bestId, float& bestScore,
                    int* outX = nullptr, int* outY = nullptr) {
    bestId.clear();
    bestScore = -1.0f;
    if (outX) *outX = x;
    if (outY) *outY = y;
    if (bank.ids.empty() || bank.dim <= 0) return;
    const int nPix = bank.dim;
    std::vector<float> q(nPix);
    int y0 = std::max(0, y - pad), y1 = std::min(img.h - bank.h, y + pad);
    int x0 = std::max(0, x - pad), x1 = std::min(img.w - bank.w, x + pad);
    for (int yy = y0; yy <= y1; yy += step) {
        for (int xx = x0; xx <= x1; xx += step) {
            double sum = 0.0;
            for (int k = 0; k < nPix; k++) {
                int idx = bank.mask_indices.empty() ? k : bank.mask_indices[k];
                int py = yy + idx / bank.w, px = xx + idx % bank.w;
                const uint8_t* p = img.bgra.data() + ((size_t)py * img.w + px) * 4;
                float lum = 0.11f * (float)p[0] + 0.59f * (float)p[1] + 0.30f * (float)p[2];
                q[k] = lum;
                sum += lum;
            }
            float mean = (float)(sum / nPix);
            double norm2 = 0.0;
            for (int k = 0; k < nPix; k++) {
                q[k] -= mean;
                norm2 += (double)q[k] * q[k];
            }
            if (norm2 / (double)nPix < 64.0) continue;
            float inv = 1.0f / (float)std::sqrt(norm2);
            for (int k = 0; k < nPix; k++) q[k] *= inv;
            for (size_t i = 0; i < bank.ids.size(); i++) {
                float sc = DotProd(bank.mat.data() + i * bank.dim, q.data(), bank.dim);
                if (sc > bestScore) {
                    bestScore = sc;
                    bestId = bank.ids[i];
                    if (outX) *outX = xx;
                    if (outY) *outY = yy;
                }
            }
        }
    }
}

RgbaImage CenterCropSquare(const RgbaImage& src) {
    if (src.empty() || src.w == src.h) return src;
    int side = std::min(src.w, src.h);
    int x0 = (src.w - side) / 2;
    int y0 = (src.h - side) / 2;
    RgbaImage out;
    out.w = side;
    out.h = side;
    out.bgra.resize((size_t)side * side * 4);
    for (int y = 0; y < side; y++) {
        memcpy(out.bgra.data() + (size_t)y * side * 4,
               src.bgra.data() + ((size_t)(y0 + y) * src.w + x0) * 4,
               (size_t)side * 4);
    }
    return out;
}

void DisambiguateSouvenirForHero(std::string& sid, const std::string& heroId) {
    if (sid.empty() || heroId.empty()) return;
    // Exact duplicate-icon souvenir pairs in Dota 2 VPK (100% separated by hero pool!)
    if (sid == "item_dark_carnival_relic_dezun_charm" && heroId != "dazzle") {
        sid = "item_dark_carnival_relic_shadow_wave";
    } else if (sid == "item_dark_carnival_relic_shadow_wave" && heroId == "dazzle") {
        sid = "item_dark_carnival_relic_dezun_charm";
    } else if (sid == "item_dark_carnival_relic_bombastic_ordnance" && heroId != "techies") {
        sid = "item_dark_carnival_relic_proximity_mine";
    } else if (sid == "item_dark_carnival_relic_proximity_mine" && heroId == "techies") {
        sid = "item_dark_carnival_relic_bombastic_ordnance";
    }
}

void AppendBankEntry(const RgbaImage& decoded, const std::string& stem, TemplateBank& bank, std::vector<float>& tmp) {
    RgbaImage rz = ResizeBgra(decoded, bank.w, bank.h);
    const int nPix = bank.mask_indices.empty() ? (bank.w * bank.h) : (int)bank.mask_indices.size();
    if (bank.mask_indices.empty()) {
        for (int i = 0; i < bank.w * bank.h; i++) {
            tmp[i * 3 + 0] = (float)rz.bgra[i * 4 + 0];
            tmp[i * 3 + 1] = (float)rz.bgra[i * 4 + 1];
            tmp[i * 3 + 2] = (float)rz.bgra[i * 4 + 2];
        }
    } else {
        for (int k = 0; k < nPix; k++) {
            int i = bank.mask_indices[k];
            tmp[k * 3 + 0] = (float)rz.bgra[i * 4 + 0];
            tmp[k * 3 + 1] = (float)rz.bgra[i * 4 + 1];
            tmp[k * 3 + 2] = (float)rz.bgra[i * 4 + 2];
        }
    }
    if (!NormalizeZeroMean(tmp.data(), bank.dim)) return;
    bank.ids.push_back(stem);
    bank.mat.insert(bank.mat.end(), tmp.begin(), tmp.begin() + bank.dim);
}

void InitBankMeta(TemplateBank& bank, int w, int h, const std::string& mode) {
    bank = TemplateBank{};
    bank.w = w;
    bank.h = h;
    BuildMaskIndices(w, h, mode, bank.mask_indices);
    const int nPix = bank.mask_indices.empty() ? (w * h) : (int)bank.mask_indices.size();
    bank.dim = nPix * 3;
}

std::vector<std::filesystem::path> SortedPngs(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> pngs;
    std::error_code ec;
    if (!std::filesystem::exists(folder, ec)) return pngs;
    for (const auto& de : std::filesystem::directory_iterator(folder, ec)) {
        if (de.is_regular_file(ec) && !ec && de.path().extension() == L".png") pngs.push_back(de.path());
    }
    std::sort(pngs.begin(), pngs.end());
    return pngs;
}

bool IsDuplicateSouvenirPair(const std::string& a, const std::string& b) {
    return (a == "item_dark_carnival_relic_dezun_charm" && b == "item_dark_carnival_relic_shadow_wave") ||
           (a == "item_dark_carnival_relic_shadow_wave" && b == "item_dark_carnival_relic_dezun_charm") ||
           (a == "item_dark_carnival_relic_bombastic_ordnance" && b == "item_dark_carnival_relic_proximity_mine") ||
           (a == "item_dark_carnival_relic_proximity_mine" && b == "item_dark_carnival_relic_bombastic_ordnance");
}

void MatchPatchXY(const RgbaImage& img, int x, int y, const TemplateBank& bank,
                  int padX, int padY, int step, std::string& bestId, float& bestScore, int& bestX, int& bestY,
                  float* outSecondScore = nullptr, std::string* outSecondId = nullptr) {
    bestId.clear();
    bestScore = -1.0f;
    bestX = x;
    bestY = y;
    if (outSecondScore) *outSecondScore = -1.0f;
    if (outSecondId) outSecondId->clear();
    if (bank.ids.empty() || bank.dim <= 0) return;

    const int nTpl = (int)bank.ids.size();
    const int nPix = bank.mask_indices.empty() ? (bank.w * bank.h) : (int)bank.mask_indices.size();
    static thread_local std::vector<float> q;
    if ((int)q.size() < bank.dim) q.resize(bank.dim);
    const bool trackSecond = (outSecondScore != nullptr || outSecondId != nullptr);
    static thread_local std::vector<float> maxPerTpl;
    if (trackSecond) maxPerTpl.assign((size_t)nTpl, -1.0f);

    for (int dy = -padY; dy <= padY; dy += step) {
        for (int dx = -padX; dx <= padX; dx += step) {
            int xx = x + dx, yy = y + dy;
            if (xx < 0 || yy < 0 || xx + bank.w > img.w || yy + bank.h > img.h) continue;
            if (bank.mask_indices.empty()) {
                int k = 0;
                for (int r = 0; r < bank.h; r++) {
                    const uint8_t* row = img.bgra.data() + ((size_t)(yy + r) * img.w + xx) * 4;
                    for (int c = 0; c < bank.w; c++) {
                        q[k++] = (float)row[c * 4 + 0];
                        q[k++] = (float)row[c * 4 + 1];
                        q[k++] = (float)row[c * 4 + 2];
                    }
                }
            } else {
                for (int k = 0; k < nPix; k++) {
                    int idx = bank.mask_indices[k];
                    int r = idx / bank.w, c = idx % bank.w;
                    const uint8_t* px = img.bgra.data() + ((size_t)(yy + r) * img.w + (xx + c)) * 4;
                    q[k * 3 + 0] = (float)px[0];
                    q[k * 3 + 1] = (float)px[1];
                    q[k * 3 + 2] = (float)px[2];
                }
            }
            // Reject flat/blank solid-color screens (e.g. crimson Dota loading splash) using spatial luminance variance!
            double sumLum = 0.0, sumLum2 = 0.0;
            for (int k = 0; k < nPix; k++) {
                float lum = 0.11f * q[k * 3 + 0] + 0.59f * q[k * 3 + 1] + 0.30f * q[k * 3 + 2];
                sumLum += lum;
                sumLum2 += (double)lum * lum;
            }
            double meanLum = sumLum / (double)nPix;
            double lumVar = sumLum2 / (double)nPix - meanLum * meanLum;
            if (lumVar < 49.0) continue;  // spatial luminance stddev < 7.0 -> uniform background, never a real icon!
            if (!NormalizeZeroMean(q.data(), bank.dim)) continue;
            for (int t = 0; t < nTpl; t++) {
                float sc = DotProd(bank.mat.data() + (size_t)t * bank.dim, q.data(), bank.dim);
                if (trackSecond && sc > maxPerTpl[(size_t)t]) maxPerTpl[(size_t)t] = sc;
                if (sc > bestScore) {
                    bestScore = sc;
                    bestId = bank.ids[t];
                    bestX = xx;
                    bestY = yy;
                }
            }
        }
    }
    if (trackSecond && !bestId.empty()) {
        float secSc = -1.0f;
        std::string secId;
        for (int t = 0; t < nTpl; t++) {
            const std::string& tid = bank.ids[(size_t)t];
            if (tid == bestId || IsDuplicateSouvenirPair(tid, bestId)) continue;
            if (maxPerTpl[(size_t)t] > secSc) {
                secSc = maxPerTpl[(size_t)t];
                secId = tid;
            }
        }
        if (outSecondScore) *outSecondScore = secSc;
        if (outSecondId) *outSecondId = std::move(secId);
    }
}

void MatchPatch(const RgbaImage& img, int x, int y, const TemplateBank& bank,
                int searchPad, int step, std::string& bestId, float& bestScore, int& bestX, int& bestY,
                float* outSecondScore = nullptr, std::string* outSecondId = nullptr) {
    MatchPatchXY(img, x, y, bank, searchPad, searchPad, step, bestId, bestScore, bestX, bestY, outSecondScore, outSecondId);
}

// A card can have BOTH a bonus and a red penalty. Look for broad strips,
// ignoring the gear, small price arrows, the gold frame and the next card.
ShopAugment ReadAugmentBands(const RgbaImage& img, int x0, int y0, int end,
                             int* outBottomY = nullptr, bool stopAfterScroll = false) {
    int rows[5]{};
    int solidRows[5]{};
    int yStart = std::max(0, y0);
    int yEnd = std::min(img.h, end);
    int xStart = std::max(0, x0 + 5);
    int xEnd = std::min(img.w, x0 + 139);
    int firstTierY = -1;
    int lastBandY = -1;
    bool seenTier = false;
    bool seenSolidBanner = false;
    for (int y = yStart; y < yEnd; ++y) {
        int pixels[5]{};
        int goldBorderPx = 0;
        for (int x = xStart; x < xEnd; ++x) {
            const auto* p = img.bgra.data() + 4 * ((size_t)y * img.w + x);
            int h, s, v;
            BgrToHsv(p[0], p[1], p[2], h, s, v);
            if (h >= 12 && h <= 34 && s >= 70 && v >= 70) ++goldBorderPx;
            if (s < 85 || v < 40) continue;
            if (h <= 7 || h >= 170) ++pixels[0];
            else if (h >= 48 && h <= 82) ++pixels[1];
            else if (h >= 95 && h <= 122) ++pixels[2];
            else if (h >= 136 && h <= 166 && s >= 118 && v >= 52) ++pixels[3];
            else if (h >= 10 && h <= 34 && s >= 125 && v >= 90) ++pixels[4];
        }
        // Stop cleanly upon hitting the scroll's solid 2-3px horizontal gold bottom border (~24px below the solid
        // tier/curse banner, strictly above LTO #1). Requiring seenSolidBanner ensures faint RARE/Legendary header
        // gradients (55..76px wide) never trigger an early break inside the dark text body!
        if (stopAfterScroll && seenSolidBanner && lastBandY >= 0 && (y - lastBandY) >= 12 && goldBorderPx >= 105) break;
        // Real Legendary gold banners span ~110..134px wide x 16 rows; requiring >=85px width rejects yellow chat/border bleed (~59..70px)!
        bool bandRowHit = false;
        for (int i = 0; i < 5; ++i) {
            const int minWidth = (i == 4) ? 85 : 55;
            if (pixels[i] >= minWidth) {
                ++rows[i];
                if (i >= 1 && firstTierY < 0) firstTierY = y;
                if (i >= 1 && rows[i] >= 5) seenTier = true;
                if (i >= 1 && pixels[i] >= 95) {
                    ++solidRows[i];
                    if (solidRows[i] >= 5) seenSolidBanner = true;
                }
                // Only advance lastBandY on genuine multi-row bands (>=4 rows), never on a 1px horizontal gold scroll border!
                if (rows[i] >= 4) bandRowHit = true;
            }
        }
        if (bandRowHit && (seenTier || firstTierY >= 0)) lastBandY = y;
        if (stopAfterScroll && seenSolidBanner && lastBandY >= 0 && (y - lastBandY) >= 28) break;
    }
    ShopAugment result;
    // Reject spurious scroll match if zero tier pixels appeared in the actual scroll region above y=275
    if (stopAfterScroll && (firstTierY < 0 || firstTierY > 275)) {
        if (outBottomY) *outBottomY = 0;
        return result;
    }
    result.has_curse = rows[0] >= 5;
    constexpr const char* names[] = {"", "common", "uncommon", "rare", "legendary"};
    int bestIdx = 0, bestRows = 4;
    for (int i = 1; i < 5; ++i) {
        const int minRows = (i == 4) ? 8 : 5;
        if (rows[i] >= minRows && rows[i] > bestRows) {
            bestRows = rows[i];
            bestIdx = i;
        }
    }
    if (bestIdx > 0) result.tier = names[bestIdx];
    if (outBottomY) *outBottomY = (bestIdx > 0 && lastBandY > 0) ? lastBandY : 0;
    return result;
}

using ShopTextBank = std::unordered_map<std::string, std::vector<ShopTextPattern>>;

ShopTextBank LoadShopText(const std::filesystem::path& path) {
    ShopTextBank bank;
    std::string raw;
    if (!ReadFileString(path, raw)) return bank;
    auto atlas = json::parse(raw, nullptr, false);
    if (!atlas.is_object()) return bank;
    for (auto& [ability, stats] : atlas.items()) {
        for (auto& stat : stats) {
            if (!stat.is_object() || !stat["id"].is_string() || !stat["stat"].is_string() ||
                !stat["masks"].is_array()) return {};
            auto masks = std::move(stat["masks"]);
            stat.erase("masks");
            for (const auto& text : masks) {
                if (!text.is_string()) return {};
                const auto& hex = text.get_ref<const std::string&>();
                if (hex.size() < 22 * 8 || hex.size() > 84 * 8 || hex.size() % 8) return {};
                std::vector<float> mask;
                mask.reserve(hex.size());
                for (char c : hex) mask.push_back((float)(c <= '9' ? c - '0' : c - 'a' + 10));
                if (NormalizeZeroMean(mask.data(), (int)mask.size()))
                    bank[ability].push_back({stat, std::move(mask)});
            }
        }
    }
    return bank;
}

// Only compare stats belonging to the recognized ability. Multiple labels
// of one affix (e.g. cooldown and mana) count as one possible effect.
json ReadShopEffect(const RgbaImage& img, const ShopTextBank& bank,
                    const std::string& ability, int x, int y) {
    auto group = bank.find(ability);
    if (group == bank.end() || x < 4 || y < 3 || x + 89 > img.w || y + 13 > img.h) return json::object();
    float best = 0, second = 0;
    const json* effect = nullptr;
    float pixels[8 * 84];
    for (const auto& pattern : group->second) {
        int n = (int)pattern.mask.size();
        float score = 0;
        for (int dy = -3; dy <= 5; ++dy) {
            for (int dx = -4; dx <= 5; ++dx) {
                int k = 0;
                for (int row = 0; row < 8; ++row) {
                    const auto* p = img.bgra.data() + 4 * ((size_t)(y + dy + row) * img.w + x + dx);
                    for (int col = 0; col < n / 8; ++col, p += 4)
                        pixels[k++] = (float)std::min({p[0], p[1], p[2]});
                }
                if (NormalizeZeroMean(pixels, n))
                    score = std::max(score, DotProd(pixels, pattern.mask.data(), n));
            }
        }
        bool same = effect && effect->at("id") == pattern.effect.at("id");
        if (score > best) {
            if (!same) second = best;
            best = score;
            effect = &pattern.effect;
        } else if (!same) second = std::max(second, score);
    }
    if (!effect || best < .58f || best - second < .09f) return json::object();
    return *effect;
}

uint64_t ComputeFrameHash(const RgbaImage& image) {
    // All pixels are inputs to at least one of the layout, OCR and colour detectors.
    // Hash the original buffer before allocating or resampling the canonical frame.
    constexpr uint64_t prime = 1099511628211ULL;
    uint64_t hash = (uint64_t(image.w) << 32) ^ uint32_t(image.h) ^ uint64_t(image.compacted_ultrawide);
    size_t i = 0;
    for (; i + 8 <= image.bgra.size(); i += 8) {
        uint64_t word;
        memcpy(&word, image.bgra.data() + i, sizeof(word));
        hash = (hash ^ word) * prime;
    }
    for (; i < image.bgra.size(); ++i)
        hash = (hash ^ image.bgra[i]) * prime;
    return hash;
}

// Detects exact horizontal origin of Valve's centered 3x2 #inventory_items box (692 for 4-ability HUD,
// 702 for 5-ability HUD e.g. Shard/Warped Saw, 712 for 6-ability HUD, 722 for 7-ability) using the 4 dark
// vertical slot dividers vs the 3 item column interiors across discrete Valve HUD anchors (+-1px rounding tolerance).
int DetectInventoryX0(const RgbaImage& img) {
    if (img.w < 880 || img.h < 765) return 692;
    auto boxMeanV = [&](int x0, int x1, int y0, int y1) -> float {
        x0 = std::clamp(x0, 0, img.w);
        x1 = std::clamp(x1, x0, img.w);
        y0 = std::clamp(y0, 0, img.h);
        y1 = std::clamp(y1, y0, img.h);
        int sum = 0, cnt = 0;
        for (int y = y0; y < y1; y += 2) {
            const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = x0; x < x1; x++) {
                sum += std::max({(int)row[x * 4 + 0], (int)row[x * 4 + 1], (int)row[x * 4 + 2]});
                cnt++;
            }
        }
        return cnt > 0 ? (float)sum / (float)cnt : 0.0f;
    };
    static constexpr int kBaseAnchors[5] = {692, 702, 712, 722, 724};
    float bestSc = -1e9f;
    int bestX = 692;
    for (int base : kBaseAnchors) {
        for (int dx = -1; dx <= 1; dx++) {
            int x0 = base + dx;
            float lRim = boxMeanV(x0 - 5, x0 - 2, 691, 755);
            float g0   = boxMeanV(x0 - 2, x0,     691, 755);
            float g1   = boxMeanV(x0 + 44, x0 + 47, 691, 755);
            float g2   = boxMeanV(x0 + 92, x0 + 95, 691, 755);
            float g3   = boxMeanV(x0 + 139, x0 + 142, 691, 755);
            float rRim = boxMeanV(x0 + 142, x0 + 145, 691, 755);
            float c0   = boxMeanV(x0 + 4,   x0 + 40, 693, 753);
            float c1   = boxMeanV(x0 + 52,  x0 + 88, 693, 753);
            float c2   = boxMeanV(x0 + 100, x0 + 136, 693, 753);
            float rimBonus = 0.35f * (std::max(0.0f, lRim - g0) + std::max(0.0f, rRim - g3));
            float sc = (c0 + c1 + c2) / 3.0f - (g0 + g1 + g2 + g3) / 4.0f + rimBonus - 0.25f * (float)std::abs(dx);
            if (sc > bestSc) {
                bestSc = sc;
                bestX = x0;
            }
        }
    }
    if (bestSc < 6.0f) return 692;
    return std::clamp(bestX, 691, 726);
}

// Dynamic cooldown matcher: masks ONLY actual bright-white countdown digits (dilated 1px) + augment/keybind edges,
// preserving far more of the real item art than a static rectangle cutout.
void MatchDynamicCooldownSlot(const RgbaImage& img, int x, int y,
                              const std::vector<std::string>& ids,
                              const std::vector<uint8_t>& rawBgr,
                              std::string& bestId, float& bestSc, float& secondSc,
                              bool fullSlotFlash = false) {
    bestId.clear();
    bestSc = -1.0f;
    secondSc = -1.0f;
    constexpr int kW = 44, kH = 32, kPix = kW * kH;
    if (ids.empty() || rawBgr.size() < ids.size() * kPix * 3) return;
    float pVec[kPix * 3];
    float tVec[kPix * 3];
    int activeIdx[kPix];
    uint8_t whiteMap[kPix];
    uint8_t dilMap[kPix];
    std::vector<float> maxPerItem(ids.size(), -1.0f);

    const int wr0 = fullSlotFlash ? 5 : 9;
    const int wr1 = fullSlotFlash ? 30 : 25;
    const int wc0 = fullSlotFlash ? 6 : 13;
    const int wc1 = fullSlotFlash ? 42 : 33;

    for (int dy = -2; dy <= 2; dy++) {
        int yy = y + dy;
        if (yy < 0 || yy + kH > img.h) continue;
        for (int dx = -2; dx <= 2; dx++) {
            int xx = x + dx;
            if (xx < 0 || xx + kW > img.w) continue;
            memset(whiteMap, 0, sizeof(whiteMap));
            // Mask white countdown digits (center box) OR full-slot diagonal cooldown-ready white glare when fullSlotFlash=true!
            for (int r = wr0; r < wr1; r++) {
                const uint8_t* rp = img.bgra.data() + ((size_t)(yy + r) * img.w + xx) * 4;
                for (int c = wc0; c <= wc1; c++) {
                    int b = rp[c * 4 + 0], g = rp[c * 4 + 1], rd = rp[c * 4 + 2];
                    int mx = std::max({b, g, rd}), mn = std::min({b, g, rd});
                    int sat = mx > 0 ? (mx - mn) * 255 / mx : 0;
                    if (mx >= 150 && sat <= 60) whiteMap[r * kW + c] = 1;
                }
            }
            memset(dilMap, 0, sizeof(dilMap));
            for (int r = std::max(0, wr0 - 1); r < std::min(kH, wr1 + 1); r++) {
                for (int c = std::max(0, wc0 - 1); c <= std::min(kW - 1, wc1 + 1); c++) {
                    if (whiteMap[r * kW + c] ||
                        (r > 0 && whiteMap[(r - 1) * kW + c]) || (r + 1 < kH && whiteMap[(r + 1) * kW + c]) ||
                        (c > 0 && whiteMap[r * kW + (c - 1)]) || (c + 1 < kW && whiteMap[r * kW + (c + 1)])) {
                        dilMap[r * kW + c] = 1;
                    }
                }
            }
            int nAct = 0;
            for (int r = 9; r < kH; r++) {
                const uint8_t* rp = img.bgra.data() + ((size_t)(yy + r) * img.w + xx) * 4;
                for (int c = 14; c < kW; c++) {
                    if (r >= 21 && c >= 33) continue;
                    if (dilMap[r * kW + c]) continue;
                    if (r <= 10) {
                        int b = rp[c * 4 + 0], g = rp[c * 4 + 1], rd = rp[c * 4 + 2];
                        int mx = std::max({b, g, rd}), mn = std::min({b, g, rd});
                        int sat = mx > 0 ? (mx - mn) * 255 / mx : 0;
                        if (mx >= 140 && sat <= 50) continue;  // Skip tall Cyrillic keybind bleed (e.g. МЫШЬ 5)
                    }
                    int idx = r * kW + c;
                    activeIdx[nAct] = idx;
                    pVec[nAct * 3 + 0] = (float)rp[c * 4 + 0];
                    pVec[nAct * 3 + 1] = (float)rp[c * 4 + 1];
                    pVec[nAct * 3 + 2] = (float)rp[c * 4 + 2];
                    nAct++;
                }
            }
            if (nAct < 120) continue;
            const int dim = nAct * 3;
            if (!NormalizeZeroMean(pVec, dim)) continue;
            for (size_t i = 0; i < ids.size(); i++) {
                const uint8_t* tb = rawBgr.data() + i * (size_t)kPix * 3;
                for (int k = 0; k < nAct; k++) {
                    const uint8_t* s = tb + (size_t)activeIdx[k] * 3;
                    tVec[k * 3 + 0] = (float)s[0];
                    tVec[k * 3 + 1] = (float)s[1];
                    tVec[k * 3 + 2] = (float)s[2];
                }
                if (!NormalizeZeroMean(tVec, dim)) continue;
                float sc = DotProd(tVec, pVec, dim);
                if (sc > maxPerItem[i]) maxPerItem[i] = sc;
            }
        }
    }
    int bestIdx = -1;
    for (size_t i = 0; i < ids.size(); i++) {
        if (maxPerItem[i] > bestSc) {
            bestSc = maxPerItem[i];
            bestIdx = (int)i;
        }
    }
    if (bestIdx >= 0) {
        bestId = ids[(size_t)bestIdx];
        for (size_t i = 0; i < ids.size(); i++) {
            if (ids[i] != bestId && maxPerItem[i] > secondSc) secondSc = maxPerItem[i];
        }
    }
}

// Verifies Valve's opaque dark circular medallion bezel around a 30x30 owned-souvenir hit (rejects arena crates/mushrooms/particles!).
// mode: 0 = loose prefilter (±1px shift tolerant), 1 = normal medallion, 2 = strict CD medallion.
bool HasSouvenirDarkBezel(const RgbaImage& img, int bx, int by, int mode = 1) {
    const float cx = bx + 14.5f, cy = by + 14.5f;
    static const float kRadii[3] = {14.5f, 15.5f, 16.5f};
    std::array<int, 16> rayMins{};
    int darkRays = 0, deepDarkRays = 0;
    for (int k = 0; k < 16; k++) {
        float th = (float)k * (2.0f * 3.14159265f / 16.0f);
        float cs = std::cos(th), sn = std::sin(th);
        int mnV = 255;
        for (float r : kRadii) {
            int px = (int)std::lround(cx + r * cs);
            int py = (int)std::lround(cy + r * sn);
            if (px >= 0 && px < img.w && py >= 0 && py < img.h) {
                const uint8_t* p = img.bgra.data() + ((size_t)py * img.w + px) * 4;
                int v = std::max({(int)p[0], (int)p[1], (int)p[2]});
                if (v < mnV) mnV = v;
            }
        }
        rayMins[k] = mnV;
        if (mnV <= 62) darkRays++;
        if (mnV <= 40) deepDarkRays++;
    }
    std::sort(rayMins.begin(), rayMins.end());
    int medMinV = (rayMins[7] + rayMins[8]) / 2;
    if (mode == 0) return darkRays >= 8 && medMinV <= 52;
    if (mode >= 2) return darkRays >= 12 && deepDarkRays >= 11 && medMinV <= 32;
    return darkRays >= 11 && deepDarkRays >= 10 && medMinV <= 34;
}

void ReadSkillPips(const RgbaImage& img, int invDx, std::vector<int>& levels, bool& ready,
                   std::array<bool, 4>& upgradeable, bool& hasUpgradeable) {
    // Allow up to 6 pips on Q/W/E (+1/+2 ability level item augments) and up to 5 pips on R (ult_max_4 souvenirs + level augments).
    // When a 5th ability (e.g. Timbersaw Warped Saw 'D') is present (invDx >= 5), the centered ability bar compresses left
    // and inserts the 1-pip sub-ability at x=577..605, shifting Q/W/E left and R right.
    static const int kSlots4[4][3] = {{458, 504, 6}, {505, 553, 6}, {554, 603, 6}, {604, 650, 5}};
    static const int kSlots5[4][3] = {{444, 487, 6}, {488, 529, 6}, {530, 576, 6}, {606, 656, 5}};
    const auto& kSlots = (invDx >= 5) ? kSlots5 : kSlots4;
    levels.clear();
    upgradeable = {false, false, false, false};
    hasUpgradeable = false;
    static const int kUpX4[4][2] = {{458, 503}, {505, 551}, {553, 599}, {601, 648}};
    static const int kUpX5[4][2] = {{444, 487}, {488, 529}, {530, 573}, {608, 655}};
    const auto& kUpX = (invDx >= 5) ? kUpX5 : kUpX4;
    int goldUpPx = 0;
    for (int s = 0; s < 4; s++) {
        int slotGold = 0;
        for (int y = 658; y < 682; y++) {
            const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = kUpX[s][0]; x < kUpX[s][1]; x++) {
                int H, S, V;
                BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                if (H >= 16 && H <= 34 && S > 85 && V > 155) slotGold++;
            }
        }
        goldUpPx += slotGold;
        if (slotGold >= 35) {
            upgradeable[s] = true;
            hasUpgradeable = true;
        }
    }
    int sumLvl = 0;
    for (int s = 0; s < 4; s++) {
        int x0 = kSlots[s][0], x1 = kSlots[s][1], maxP = kSlots[s][2];
        const int minR = upgradeable[s] ? 142 : 105;
        const int minG = upgradeable[s] ? 130 : 95;
        int runs = 0, runLen = 0;
        for (int x = x0; x < x1; x++) {
            int cnt = 0;
            for (int y = 730; y < 740; y++) {
                const uint8_t* px = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                if ((int)px[2] > minR && (int)px[1] > minG && (int)px[2] >= (int)px[0] - 5) cnt++;
            }
            if (cnt >= 2) {
                runLen++;
            } else {
                if (runLen >= 2 && runLen <= 10) runs++;
                else if (runLen > 10) runs += std::max(1, (int)std::lround(runLen / 7.0));
                runLen = 0;
            }
        }
        if (runLen >= 2 && runLen <= 10) runs++;
        else if (runLen > 10) runs += std::max(1, (int)std::lround(runLen / 7.0));
        int lv = std::min(maxP, runs);
        levels.push_back(lv);
        sumLvl += lv;
    }
    ready = (goldUpPx >= 95 && sumLvl < 18);
}

void DetectHudAghs(const RgbaImage& img, int invDx, bool& hasScepter, bool& hasShard) {
    hasScepter = false;
    hasShard = false;
    int ax0 = 654 + invDx, ax1 = 682 + invDx;
    if (ax0 < 0 || ax1 > img.w || img.h < 746) return;
    int scepBlue = 0, shardBlue = 0;
    for (int y = 688; y < 720; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = ax0; x < ax1; x++) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if (H >= 90 && H <= 122 && S >= 115 && V >= 115) scepBlue++;
        }
    }
    for (int y = 720; y < 744; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = ax0; x < ax1; x++) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if (H >= 90 && H <= 122 && S >= 115 && V >= 115) shardBlue++;
        }
    }
    hasScepter = (scepBlue >= 120);
    hasShard = (shardBlue >= 75);
}

bool DecodeGoldMask(const std::vector<uint8_t>& mask, int mw, int mh, int minDigitX, const std::vector<float>& atlas,
                    int& outVal, int& outDigits, float& outConf) {
    outVal = -1; outDigits = 0; outConf = 0.0f;
    if (atlas.size() < 10 * 192) return false;

    std::vector<int> vis((size_t)mw * mh, 0);
    struct Comp { int x, y, w, h, area; };
    std::vector<Comp> allComps;
    int coinRight = minDigitX;

    for (int sy = 0; sy < mh; sy++) {
        for (int sx = 0; sx < mw; sx++) {
            if (!mask[(size_t)sy * mw + sx] || vis[(size_t)sy * mw + sx]) continue;
            std::queue<std::pair<int, int>> q;
            q.push({sx, sy});
            vis[(size_t)sy * mw + sx] = 1;
            int minx = sx, maxx = sx, miny = sy, maxy = sy, area = 0;
            while (!q.empty()) {
                auto [cx, cy] = q.front(); q.pop();
                area++;
                minx = std::min(minx, cx); maxx = std::max(maxx, cx);
                miny = std::min(miny, cy); maxy = std::max(maxy, cy);
                static const int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, -1, 1};
                for (int d = 0; d < 4; d++) {
                    int nx = cx + dx[d], ny = cy + dy[d];
                    if (nx >= 0 && ny >= 0 && nx < mw && ny < mh && mask[(size_t)ny * mw + nx] && !vis[(size_t)ny * mw + nx]) {
                        vis[(size_t)ny * mw + nx] = 1;
                        q.push({nx, ny});
                    }
                }
            }
            int cw = maxx - minx + 1, ch = maxy - miny + 1;
            if (cw >= 2 && cw <= 28 && ch >= 2 && ch <= 20 && area >= 4) {
                allComps.push_back({minx, miny, cw, ch, area});
            }
        }
    }

    // 1. Merge vertically split thin-stroke fragments (e.g. '2', '7', '8' broken across thin strokes on upscaled video)
    std::sort(allComps.begin(), allComps.end(), [](const Comp& a, const Comp& b) { return a.x < b.x; });
    std::vector<Comp> merged;
    for (const auto& c : allComps) {
        bool combined = false;
        for (auto& m : merged) {
            int ox0 = std::max(m.x, c.x), ox1 = std::min(m.x + m.w, c.x + c.w);
            int nx0 = std::min(m.x, c.x), nx1 = std::max(m.x + m.w, c.x + c.w);
            int ny0 = std::min(m.y, c.y), ny1 = std::max(m.y + m.h, c.y + c.h);
            if (ox1 >= ox0 - 1 && (nx1 - nx0) <= 12 && (ny1 - ny0) <= 19 &&
                (m.h < 10 || c.h < 10)) {
                m.x = nx0; m.y = ny0; m.w = nx1 - nx0; m.h = ny1 - ny0; m.area += c.area;
                combined = true;
                break;
            }
        }
        if (!combined) merged.push_back(c);
    }

    // 2. Identify the stacked-coins icon ONLY as the leftmost wide/short blob on the left half (never discard touching digits!)
    std::sort(merged.begin(), merged.end(), [](const Comp& a, const Comp& b) { return a.x < b.x; });
    int coinIdx = -1;
    for (int i = 0; i < (int)merged.size(); i++) {
        const auto& c = merged[i];
        if (c.x >= mw / 2) break;
        if (c.w >= 13 && c.w <= 28 && c.h >= 7 && c.h <= 18) {
            // Stacked coins icon is either wider than tall (w >= h + 2) OR separated from the next blob by a gap >= 4px
            // OR literally the leftmost blob when there are still blobs to its right.
            bool hasRightNeighbor = (i + 1 < (int)merged.size());
            int gapRight = hasRightNeighbor ? (merged[i + 1].x - (c.x + c.w)) : 0;
            bool looksLikeCoin = (c.w >= c.h + 2) || (gapRight >= 4 && c.w >= 14) || (c.w >= 19);
            if (looksLikeCoin) {
                coinIdx = i;
                coinRight = std::max(coinRight, c.x + c.w + 1);
                break;  // Only ONE coin icon exists — never discard subsequent touching leading digits!
            }
        }
    }

    // 3. Collect digit components right of coinRight, splitting any wide touching 2-digit blob (cw=13..24) at its valley!
    std::vector<Comp> comps;
    for (int i = 0; i < (int)merged.size(); i++) {
        if (i == coinIdx) continue;
        const auto& c = merged[i];
        if (c.x < coinRight) continue;
        if (c.h >= 9 && c.h <= 19 && c.w >= 13 && c.w <= 24 && c.area >= 32) {
            // Split 2 touching digits at the vertical projection valley while keeping both halves <= 12px wide.
            int lo = c.x + std::max({3, c.w / 3, c.w - 12});
            int hi = c.x + std::min({c.w - 4, (c.w * 2) / 3, 12});
            if (lo > hi) {
                lo = c.x + std::max(2, c.w - 12);
                hi = c.x + std::min(c.w - 2, 12);
            }
            if (lo > hi) return false;
            int splitX = (lo + hi) / 2;
            int bestColInk = 999;
            for (int x = lo; x <= hi; x++) {
                int ink = 0;
                for (int y = c.y; y < c.y + c.h; y++)
                    if (mask[(size_t)y * mw + x]) ink++;
                if (ink < bestColInk) { bestColInk = ink; splitX = x; }
            }
            int lw = splitX - c.x;
            int rw = (c.x + c.w) - splitX;
            if (lw < 2 || lw > 12 || rw < 2 || rw > 12) return false;
            comps.push_back({c.x, c.y, lw, c.h, c.area / 2});
            comps.push_back({splitX, c.y, rw, c.h, c.area / 2});
            continue;
        }
        bool okSize = (c.h >= 9 && c.h <= 19 &&
                       ((c.w >= 3 && c.w <= 12 && c.area >= 16) ||
                        (c.w == 2 && c.h >= 10 && c.area >= 12)));
        if (okSize) comps.push_back(c);
    }
    if (comps.empty() || comps.size() > 5) return false;

    // Filter out vertical outliers (sparkle/border dots far above/below the gold text baseline)
    if (comps.size() >= 2) {
        std::vector<int> ys;
        ys.reserve(comps.size());
        for (const auto& c : comps) ys.push_back(c.y);
        std::sort(ys.begin(), ys.end());
        int medY = ys[ys.size() / 2];
        std::vector<Comp> aligned;
        for (const auto& c : comps) {
            if (std::abs(c.y - medY) <= 4) aligned.push_back(c);
        }
        comps = std::move(aligned);
        if (comps.empty() || comps.size() > 5) return false;
    }

    std::sort(comps.begin(), comps.end(), [](const Comp& a, const Comp& b) { return a.x < b.x; });
    // Truncate at wide horizontal gaps (>=15px) so trailing UI icons (e.g. reroll arrow) never append phantom digits!
    for (size_t i = 1; i < comps.size(); i++) {
        int gap = comps[i].x - (comps[i - 1].x + comps[i - 1].w);
        if (gap >= 15) {
            comps.resize(i);
            break;
        }
    }

    std::string digits;
    float confSum = 0.0f;
    float canvas[192];
    for (const auto& c : comps) {
        std::fill(std::begin(canvas), std::end(canvas), 0.0f);
        int rw = std::clamp((int)std::lround(c.w * (14.0 / c.h)), 1, 12);
        int ox = (12 - rw) / 2;
        for (int dy = 0; dy < 14; dy++) {
            int sy = c.y + std::min(c.h - 1, (int)((dy + 0.5f) * c.h / 14.0f));
            for (int dx = 0; dx < rw; dx++) {
                int sx = c.x + std::min(c.w - 1, (int)((dx + 0.5f) * c.w / (float)rw));
                canvas[(1 + dy) * 12 + (ox + dx)] = mask[(size_t)sy * mw + sx] ? 1.0f : 0.0f;
            }
        }
        if (!NormalizeZeroMean(canvas, 192)) return false;
        std::array<float, 10> dScores{};
        const bool isSkinnyOne = (c.w <= 5 && c.w * 100 <= c.h * 45);
        for (int d = 0; d < 10; d++) {
            float sc = DotProd(atlas.data() + d * 192, canvas, 192);
            // A wide glyph (aspect >= 0.58, e.g. '4' with faded crossbar) is never a skinny '1'!
            if (d == 1 && c.w >= 7 && c.w * 100 >= c.h * 58) sc -= 0.18f;
            // Symmetrically, a very skinny glyph (w <= 5, aspect <= 0.45) is uniquely '1' (never '3'/'4'/'8'!).
            if (isSkinnyOne) {
                if (d == 1) sc += 0.12f;
                else if (d != 7) sc -= 0.08f;
            }
            dScores[d] = sc;
        }
        int bestD = 0;
        float bestSc = dScores[0];
        for (int d = 1; d < 10; d++) {
            if (dScores[d] > bestSc) { bestSc = dScores[d]; bestD = d; }
        }
        // Disambiguate '2' vs '7' using bottom-3-row horizontal ink fraction (every '2' has 0.54..0.76, every '7' has 0.17..0.25!).
        if ((bestD == 2 || bestD == 7) && std::fabs(dScores[2] - dScores[7]) <= 0.18f) {
            int botOn = 0, botTot = 0;
            int by0 = std::max(c.y, c.y + c.h - 3);
            for (int y = by0; y < c.y + c.h; y++) {
                for (int x = c.x; x < c.x + c.w; x++) {
                    if (mask[(size_t)y * mw + x]) botOn++;
                    botTot++;
                }
            }
            float botFrac = botTot > 0 ? (float)botOn / (float)botTot : 0.0f;
            if (botFrac >= 0.42f && dScores[2] >= 0.42f) { bestD = 2; bestSc = std::max(dScores[2], bestSc); }
            else if (botFrac <= 0.30f && dScores[7] >= 0.42f) { bestD = 7; bestSc = std::max(dScores[7], bestSc); }
        }
        // Topological tie-breaker for {3, 5, 6, 8, 9} on 720p H.264 / slight shimmer where '3'<->'8'/'5' or '6'<->'8' tie closely:
        // Probe ink density in upper-left, upper-right, and lower-left inner quadrants of the glyph bounding box.
        if (c.w >= 5 && c.h >= 10 && (bestD == 3 || bestD == 5 || bestD == 6 || bestD == 8 || bestD == 9)) {
            auto quadFrac = [&](int rx0, int rx1, int ry0, int ry1) -> float {
                int on = 0, tot = 0;
                for (int y = c.y + ry0; y < c.y + ry1; y++) {
                    for (int x = c.x + rx0; x < c.x + rx1; x++) {
                        if (mask[(size_t)y * mw + x]) on++;
                        tot++;
                    }
                }
                return tot > 0 ? (float)on / (float)tot : 0.0f;
            };
            const int lw = std::max(2, c.w / 3);
            const int uy0 = std::max(1, c.h / 6);
            const int uy1 = std::max(uy0 + 1, (c.h * 45) / 100);
            const int ly0 = std::max(uy1, (c.h * 55) / 100);
            const int ly1 = std::max(ly0 + 1, (c.h * 88) / 100);
            float lu = quadFrac(0, lw, uy0, uy1);
            float ru = quadFrac(c.w - lw, c.w, uy0, uy1);
            float ll = quadFrac(0, lw, ly0, ly1);
            int topoD = -1;
            if (lu <= 0.15f && ll <= 0.15f && ru >= 0.40f) topoD = 3;
            else if (lu >= 0.50f && ru <= 0.20f && ll <= 0.20f) topoD = 5;
            else if (lu >= 0.45f && ru <= 0.20f && ll >= 0.40f) topoD = 6;
            else if (lu >= 0.45f && ru >= 0.45f && ll >= 0.40f) topoD = 8;
            else if (lu >= 0.45f && ru >= 0.45f && ll <= 0.20f) topoD = 9;
            if (topoD >= 0 && topoD != bestD && dScores[topoD] >= 0.48f && dScores[topoD] >= bestSc - 0.18f) {
                bestD = topoD;
                bestSc = std::max(dScores[topoD], bestSc);
            }
        }
        if (bestSc < 0.42f) return false;
        digits.push_back((char)('0' + bestD));
        confSum += bestSc;
    }
    if (digits.size() > 1 && digits[0] == '0') return false;
    try {
        int val = std::stoi(digits);
        if (val < 0 || val > 25000) return false;
        outVal = val;
        outDigits = (int)digits.size();
        outConf = confSum / (float)digits.size();
        return true;
    } catch (...) {
        return false;
    }
}

int ReadGoldBox(const RgbaImage& img, int x0, int y0, int mw, int mh, int minDigitX,
                const std::vector<float>& atlas, float& outConf, int* outDigits = nullptr) {
    outConf = 0.0f;
    if (outDigits) *outDigits = 0;
    if (atlas.size() < 10 * 192 || x0 < 0 || y0 < 0 || x0 + mw > img.w || y0 + mh > img.h) return -1;
    std::vector<uint8_t> m1((size_t)mw * mh, 0), m2((size_t)mw * mh, 0), m3((size_t)mw * mh, 0);
    for (int y = 0; y < mh; y++) {
        const uint8_t* row = img.bgra.data() + ((size_t)(y0 + y) * img.w + x0) * 4;
        for (int x = 0; x < mw; x++) {
            uint8_t b = row[x * 4 + 0], g = row[x * 4 + 1], r = row[x * 4 + 2];
            int H, S, V;
            BgrToHsv(b, g, r, H, S, V);
            bool norm  = (H >= 14 && H <= 38 && S > 65 && V > 150);
            bool loose = (H >= 12 && H <= 44 && S > 48 && V > 135);  // Includes greenish gold-gain tick shimmer!
            bool shim  = (r > 175 && g > 165 && ((int)std::max(r, g) - (int)b) > 10);
            bool dim   = (H >= 12 && H <= 50 && S > 40 && V > 95);   // Dead/dimmed & greenish-tick HUD gold fallback
            m1[(size_t)y * mw + x] = norm ? 1 : 0;
            m2[(size_t)y * mw + x] = (loose || shim) ? 1 : 0;
            m3[(size_t)y * mw + x] = (dim || shim) ? 1 : 0;
        }
    }
    int v1 = -1, n1 = 0, v2 = -1, n2 = 0, v3 = -1, n3 = 0;
    float c1 = 0.0f, c2 = 0.0f, c3 = 0.0f;
    bool ok1 = DecodeGoldMask(m1, mw, mh, minDigitX, atlas, v1, n1, c1);
    bool ok2 = DecodeGoldMask(m2, mw, mh, minDigitX, atlas, v2, n2, c2);
    int bestV = -1, bestN = 0;
    float bestC = 0.0f;
    if (ok1 && ok2) {
        if ((n2 == n1 + 1 && c2 >= 0.64f && c2 >= c1 - 0.05f) ||
            (n2 == n1 && (c2 > c1 || (c2 >= 0.70f && c2 >= c1 - 0.03f)))) {
            bestV = v2; bestN = n2; bestC = c2;
        } else {
            bestV = v1; bestN = n1; bestC = c1;
        }
    } else if (ok1) {
        bestV = v1; bestN = n1; bestC = c1;
    } else if (ok2) {
        bestV = v2; bestN = n2; bestC = c2;
    }
    // Dim/shimmer fallback when m3 recovers missing digits or a much cleaner glyph (e.g. dead/ticking greenish "584" / "1507")
    if (DecodeGoldMask(m3, mw, mh, minDigitX, atlas, v3, n3, c3)) {
        if (bestV < 0 || (n3 > bestN && c3 >= 0.66f) || (n3 == bestN && c3 >= bestC + 0.04f)) {
            bestV = v3; bestN = n3; bestC = c3;
        }
    }
    if (bestV < 0) return -1;
    outConf = bestC;
    if (outDigits) *outDigits = bestN;
    return bestV;
}

int ReadGold(const RgbaImage& img, const std::vector<float>& atlas, float& outConf, int* outDigits = nullptr) {
    return ReadGoldBox(img, 1198, 748, 76, 34, 9, atlas, outConf, outDigits);
}

int ReadShopFooterGold(const RgbaImage& img, const std::vector<float>& atlas, float& outConf, int dx = 0, int* outDigits = nullptr) {
    // Widened left (412+dx, w=128, minDigitX=0) so "Заменить товары: БЕСПЛАТНО (2)" shifting gold left never chops leading digits!
    return ReadGoldBox(img, 412 + dx, 628, 128, 36, 0, atlas, outConf, outDigits);
}

int DetectHudLives(const RgbaImage& img, bool heroDead = false) {
    // Translation-invariant per-column crimson height count under hero portrait: handles 0..4-heart layouts!
    // Each real filled heart spans ~11.2 columns of height >= 5 crimson pixels (H<=8|H>=172, S>105, V>80),
    // whereas orange/red fire explosions behind empty hearts leak <=4px vertically and dark smoke stays >=5px!
    int fullCols = 0, emptyHeartPx = 0;
    int x1 = std::min(img.w, 179);
    int y1 = std::min(img.h, 58);
    for (int x = 122; x < x1; x++) {
        int colRed = 0;
        for (int y = 47; y < y1; y++) {
            const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + x) * 4;
            uint8_t b = p[0], g = p[1], r = p[2];
            int H, S, V;
            BgrToHsv(b, g, r, H, S, V);
            bool isCrimson = ((H <= 8 || H >= 172) && S > 105 && V > 80) ||
                             (heroDead && (H <= 9 || H >= 171) && S > 36 && V > 102);
            if (isCrimson) colRed++;
            else if (r >= 24 && r <= 120 && (int)r >= (int)b + 6 && V >= 24 && V <= 125) emptyHeartPx++;
        }
        if (colRed >= 5) fullCols++;
    }
    if (fullCols >= 52) {
        // Solid uniform crimson screen (e.g. Dota loading splash) continues crimson below the heart bar too.
        int belowRed = 0, belowTot = 0;
        int by1 = std::min(img.h, 64);
        for (int y = 59; y < by1; y++) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = 122; x < x1; x += 2) {
                int H, S, V;
                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if ((H <= 8 || H >= 172) && S > 105 && V > 80) belowRed++;
                belowTot++;
            }
        }
        if (belowTot > 0 && belowRed * 10 >= belowTot * 8) return -1;
    }
    if (fullCols < 6) {
        // Distinguish 0 extra lives (dark brown empty heart outlines present!) from blank/unknown (-1).
        // Require real local luminance contrast + dark gaps so smooth autumn terrain never fakes 0 lives!
        if (emptyHeartPx < 60) return -1;
        double sumV = 0.0, sumV2 = 0.0;
        int darkGap = 0, tot = 0;
        for (int y = 47; y < y1; y++) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = 122; x < x1; x++) {
                int v = std::max({(int)rp[x * 4 + 0], (int)rp[x * 4 + 1], (int)rp[x * 4 + 2]});
                sumV += v;
                sumV2 += (double)v * v;
                if (v <= 28) darkGap++;
                tot++;
            }
        }
        if (tot <= 0) return -1;
        double mean = sumV / tot;
        double var = std::max(0.0, sumV2 / tot - mean * mean);
        return (var >= 64.0 && (float)darkGap / (float)tot >= 0.08f) ? 0 : -1;
    }
    return std::clamp((int)std::lround((double)fullCols / 11.2), 1, 4);
}

// --- Normal Dota 2 (5v5 Ranked / Unranked / Turbo) Detector & HUD Readers ---

bool IsNormalDota5v5Hud(const RgbaImage& rawImg) {
    if (rawImg.w < 640 || rawImg.h < 360) return false;
    const float pp = (float)rawImg.h / 788.0f;
    constexpr float kCxCanon = 1280.0f * ((0.50f - 0.19f) / 0.68f);
    const float cx = (float)rawImg.w * (rawImg.compacted_ultrawide ? (kCxCanon / 1280.0f) : 0.5f);

    // Valve's 10 hardcoded player-slot color bars along the very top center (y=0..4 in 788p canonical units):
    // Radiant (0..4): Blue, Teal, Purple, Yellow, Orange | Dire (5..9): Pink, Olive, LightBlue, DarkGreen, Brown
    static constexpr float kSlotDx[10] = {-283.0f, -237.0f, -192.0f, -146.0f, -101.0f,
                                           99.0f,   146.0f,  190.0f,  236.0f,  281.0f};
    static constexpr int kExpHue[10] = {111, 73, 146, 33, 12, 160, 37, 92, 65, 18};

    const int y0 = std::clamp((int)std::lround(0.5f * pp), 0, rawImg.h - 1);
    const int y1 = std::clamp(std::max(y0 + 1, (int)std::lround(3.8f * pp)), y0 + 1, rawImg.h);
    int stdHits = 0, radGreen = 0, direRed = 0;

    for (int i = 0; i < 10; i++) {
        int x0 = (int)std::lround(cx + (kSlotDx[i] - 15.0f) * pp);
        int x1 = (int)std::lround(cx + (kSlotDx[i] + 15.0f) * pp);
        if (x0 < 0 || x1 > rawImg.w || x1 <= x0) continue;
        int tot = 0, satCnt = 0, stdOk = 0, grnOk = 0, redOk = 0;
        for (int y = y0; y < y1; y++) {
            const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
            for (int x = x0; x < x1; x++) {
                int H, S, V;
                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                tot++;
                if (S >= 65 && V >= 65) {
                    satCnt++;
                    int dh = std::abs(H - kExpHue[i]);
                    dh = std::min(dh, 180 - dh);
                    if (dh <= 22) stdOk++;
                    if (i < 5 && H >= 35 && H <= 85) grnOk++;
                    if (i >= 5 && (H <= 14 || H >= 166)) redOk++;
                }
            }
        }
        if (tot > 0 && satCnt * 100 >= tot * 40) {
            if (stdOk * 100 >= satCnt * 50) stdHits++;
            if (i < 5 && grnOk * 100 >= satCnt * 55) radGreen++;
            if (i >= 5 && redOk * 100 >= satCnt * 55) direRed++;
        }
    }
    const bool full5v5Top = (stdHits >= 7 || (radGreen >= 4 && direRed >= 4));
    const bool anyTopPlayer = (stdHits >= 1 || radGreen >= 1 || direRed >= 1);
    if (!anyTopPlayer) return false;

    // Confirm the dark top-center scoreboard / day-night clock chassis sits right between the two teams
    int cx0 = std::clamp((int)std::lround(cx - 58.0f * pp), 0, rawImg.w);
    int cx1 = std::clamp((int)std::lround(cx + 58.0f * pp), cx0, rawImg.w);
    int cy0 = std::clamp((int)std::lround(5.0f * pp), 0, rawImg.h);
    int cy1 = std::clamp((int)std::lround(32.0f * pp), cy0, rawImg.h);
    int dark = 0, tot = 0;
    for (int y = cy0; y < cy1; y += 2) {
        const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
        for (int x = cx0; x < cx1; x += 3) {
            int mx = std::max({(int)rp[x * 4 + 0], (int)rp[x * 4 + 1], (int)rp[x * 4 + 2]});
            if (mx <= 72) dark++;
            tot++;
        }
    }
    if (tot <= 0 || dark * 100 < tot * 35) return false;
    if (full5v5Top) return true;

    // Solo / Custom Lobby / 1v1 / Bot match (1..6 players on top bar):
    // Double-confirm using normal Dota 2's unique bottom-right Gold box + F2/F3 Courier HUD
    // (0% present in Dark Carnival, Main Menu, or Hero Pick!).
    if (rawImg.compacted_ultrawide) return false;
    auto checkBox = [&](float rx0, float ry0, float rx1, float ry1, int stepX, int stepY, auto&& pred) -> float {
        int x0 = std::clamp((int)std::lround(rx0), 0, rawImg.w);
        int x1 = std::clamp((int)std::lround(rx1), x0, rawImg.w);
        int y0 = std::clamp((int)std::lround(ry0), 0, rawImg.h);
        int y1 = std::clamp((int)std::lround(ry1), y0, rawImg.h);
        int hit = 0, n = 0;
        for (int y = y0; y < y1; y += stepY) {
            const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
            for (int x = x0; x < x1; x += stepX) {
                if (pred(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2])) hit++;
                n++;
            }
        }
        return n > 0 ? (float)hit / (float)n : 0.0f;
    };
    const float W = (float)rawImg.w, H = (float)rawImg.h;
    const float goldFrac = checkBox(W - 220.0f * pp, H - 32.0f * pp, W - 128.0f * pp, H - 10.0f * pp, 2, 2,
                                    [](uint8_t b, uint8_t g, uint8_t r) {
                                        int Hh, S, V;
                                        BgrToHsv(b, g, r, Hh, S, V);
                                        return Hh >= 15 && Hh <= 32 && S >= 130 && V >= 150;
                                    });
    const float brDark = checkBox(W - 225.0f * pp, H - 38.0f * pp, W - 8.0f * pp, H - 4.0f * pp, 3, 2,
                                  [](uint8_t b, uint8_t g, uint8_t r) {
                                      return std::max({(int)b, (int)g, (int)r}) <= 75;
                                  });
    const float courSlate = checkBox(W - 114.0f * pp, H - 34.0f * pp, W - 14.0f * pp, H - 6.0f * pp, 2, 2,
                                     [](uint8_t b, uint8_t g, uint8_t r) {
                                         int Hh, S, V;
                                         BgrToHsv(b, g, r, Hh, S, V);
                                         return Hh >= 90 && Hh <= 125 && S >= 25 && V >= 65;
                                     });
    const float courDark = checkBox(W - 114.0f * pp, H - 34.0f * pp, W - 14.0f * pp, H - 6.0f * pp, 2, 2,
                                    [](uint8_t b, uint8_t g, uint8_t r) {
                                        return std::max({(int)b, (int)g, (int)r}) <= 55;
                                    });
    return goldFrac >= 0.04f && brDark >= 0.50f && courSlate >= 0.10f && courSlate <= 0.50f && courDark >= 0.40f;
}

bool DetectDota5v5CourierBadge(const RgbaImage& rawImg) {
    if (rawImg.w < 320 || rawImg.h < 240 || rawImg.compacted_ultrawide) return false;
    const float pp = (float)rawImg.h / 788.0f;
    float x0 = (float)rawImg.w - 114.0f * pp;
    float x1 = (float)rawImg.w - 92.0f * pp;
    float y0 = (float)rawImg.h - 46.0f * pp;
    float y1 = (float)rawImg.h - 26.0f * pp;
    if (x0 < 0 || y0 < 0 || x1 > rawImg.w || y1 > rawImg.h) return false;
    RgbaImage patch;
    patch.w = 22;
    patch.h = 20;
    patch.bgra.resize((size_t)22 * 20 * 4, 0);
    BlitResampleSubrect(rawImg, x0, y0, x1, y1, patch, 0, 0, 22, 20);
    int redPx = 0;
    for (int i = 0; i < 22 * 20; i++) {
        int H, S, V;
        BgrToHsv(patch.bgra[(size_t)i * 4 + 0], patch.bgra[(size_t)i * 4 + 1], patch.bgra[(size_t)i * 4 + 2], H, S, V);
        if ((H <= 10 || H >= 170) && S >= 120 && V >= 110) redPx++;
    }
    return redPx >= 32;
}

bool DetectDota5v5StashVisible(const RgbaImage& rawImg) {
    if (rawImg.w < 320 || rawImg.h < 240 || rawImg.compacted_ultrawide) return false;
    const float pp = (float)rawImg.h / 788.0f;
    float x0 = (float)rawImg.w - 206.0f * pp;
    float x1 = (float)rawImg.w - 10.0f * pp;
    float y0 = (float)rawImg.h - 152.0f * pp;
    float y1 = (float)rawImg.h - 135.0f * pp;
    float sy0 = (float)rawImg.h - 130.0f * pp;
    float sy1 = (float)rawImg.h - 105.0f * pp;
    if (x0 < 0 || y0 < 0 || x1 > rawImg.w || sy1 > rawImg.h) return false;
    RgbaImage hdr;
    hdr.w = 196;
    hdr.h = 17;
    hdr.bgra.resize((size_t)196 * 17 * 4, 0);
    BlitResampleSubrect(rawImg, x0, y0, x1, y1, hdr, 0, 0, 196, 17);
    int slate = 0, textWhite = 0, tot = 196 * 17;
    for (int y = 0; y < 17; y++) {
        const uint8_t* rp = hdr.bgra.data() + (size_t)y * 196 * 4;
        for (int x = 0; x < 196; x++) {
            int H, S, V;
            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
            if (S <= 85 && V >= 14 && V <= 98) slate++;
            if (x >= 52 && x <= 144 && S <= 60 && V >= 115) textWhite++;
        }
    }
    if ((float)slate / (float)tot < 0.56f || textWhite < 10 || textWhite > 460) return false;
    // Confirm the dark opaque 6-slot stash tray sits directly below the header
    RgbaImage row;
    row.w = 196;
    row.h = 24;
    row.bgra.resize((size_t)196 * 24 * 4, 0);
    BlitResampleSubrect(rawImg, x0, sy0, x1, sy1, row, 0, 0, 196, 24);
    int dark = 0;
    for (int i = 0; i < 196 * 24; i++) {
        int mx = std::max({(int)row.bgra[(size_t)i * 4 + 0], (int)row.bgra[(size_t)i * 4 + 1], (int)row.bgra[(size_t)i * 4 + 2]});
        if (mx <= 62) dark++;
    }
    return dark * 100 >= (196 * 24) * 45;
}

int DetectDota5v5InventoryX0(const RgbaImage& img) {
    if (img.w < 920 || img.h < 785) return 692;
    static constexpr int kAnchors[4] = {692, 702, 712, 724};
    int bestX = 692;
    float bestSc = -1e9f;
    for (int x0 : kAnchors) {
        // 1. Penalty if blue Mana bar overlaps left side of the 3-slot Backpack tray
        int bluePx = 0, blueTot = 0;
        for (int y = 762; y < 778; y += 2) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = x0; x < x0 + 36; x += 2) {
                int H, S, V;
                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if (H >= 96 && H <= 128 && S >= 70 && V >= 65) bluePx++;
                blueTot++;
            }
        }
        float blueFrac = blueTot > 0 ? (float)bluePx / (float)blueTot : 0.0f;

        // 2. TP Scroll circular slot contrast + warm parchment hue right of inventory (x0+150..x0+182, y=746..778)
        float tpMn = 0, tpSd = 0;
        uint8_t tpMx = 0;
        PatchStats(img, x0 + 150, 746, x0 + 182, 778, tpMn, tpSd, tpMx);
        int warmPx = 0, warmTot = 0;
        for (int y = 746; y < 778; y += 2) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = x0 + 150; x < x0 + 182; x += 2) {
                int H, S, V;
                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if (H >= 10 && H <= 34 && S >= 45 && V >= 65) warmPx++;
                warmTot++;
            }
        }
        float warmFrac = warmTot > 0 ? (float)warmPx / (float)warmTot : 0.0f;

        // 3. Dark 3-slot Backpack tray below inventory (x0+4..x0+140, y=760..782)
        int darkBp = 0, totBp = 0;
        for (int y = 760; y < 782; y += 2) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = x0 + 4; x < x0 + 140; x += 3) {
                int mx = std::max({(int)rp[x * 4 + 0], (int)rp[x * 4 + 1], (int)rp[x * 4 + 2]});
                if (mx < 42) darkBp++;
                totBp++;
            }
        }
        float darkFrac = totBp > 0 ? (float)darkBp / (float)totBp : 0.0f;
        float sc = tpSd * 0.8f + warmFrac * 120.0f + darkFrac * 25.0f - blueFrac * 200.0f;
        if (sc > bestSc) {
            bestSc = sc;
            bestX = x0;
        }
    }
    return bestX;
}

bool DetectDota5v5Dead(const RgbaImage& img, int invDx) {
    // Centered HUD expands symmetrically: as inventory shifts right by +invDx, HP bar left edge shifts LEFT by -invDx!
    // Scanning x=400..680 covers the full green HP bar across all 4/5/6-ability heroes (45+ green px even at 15% HP, 0 when dead).
    int hpGrn = 0, hpTot = 0;
    int hx0 = std::clamp(std::min(400, 458 - invDx), 0, img.w);
    int hx1 = std::clamp(648 + invDx, hx0, img.w);
    for (int y = 742; y < 760 && y < img.h; y += 2) {
        const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = hx0; x < hx1; x += 3) {
            int H, S, V;
            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
            if (H >= 38 && H <= 82 && S >= 70 && V >= 70) hpGrn++;
            hpTot++;
        }
    }
    if (hpTot > 0 && hpGrn * 100 >= hpTot * 2) return false;

    // Centered HUD portrait & BUYBACK button sit at x=280..418 across 4/5/6-ability heroes.
    // Require bright red respawn timer pixels (21..98 when dead vs 0..2 when alive) to avoid warm hero portraits triggering goldBuyback alone!
    int redTimer = 0, goldBuyback = 0;
    int px0 = std::clamp(280, 0, img.w);
    int px1 = std::clamp(418, px0, img.w);
    for (int y = 696; y < 758 && y < img.h; y += 2) {
        const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = px0; x < px1; x += 2) {
            int H, S, V;
            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
            if ((H <= 10 || H >= 170) && S >= 120 && V >= 130) redTimer++;
        }
    }
    for (int y = 758; y < 786 && y < img.h; y += 2) {
        const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = px0; x < px1; x += 2) {
            int H, S, V;
            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
            if (H >= 15 && H <= 38 && S >= 75 && V >= 95) goldBuyback++;
        }
    }
    return redTimer >= 12 || (redTimer >= 6 && goldBuyback >= 35);
}

int ReadItemStackCount(const RgbaImage& rawImg, float sx0, float sy0, float sw, float sh,
                       const std::vector<float>& atlas) {
    if (atlas.size() < 10 * 192 || sw <= 4.0f || sh <= 4.0f) return 1;
    float cx0 = sx0 + sw * 0.56f;
    float cy0 = sy0 + sh * 0.56f;
    float cx1 = sx0 + sw * 0.99f;
    float cy1 = sy0 + sh * 0.99f;
    if (cx0 < 0 || cy0 < 0 || cx1 > rawImg.w || cy1 > rawImg.h) return 1;
    constexpr int W = 32, H = 24;
    RgbaImage sub;
    sub.w = W;
    sub.h = H;
    sub.bgra.resize((size_t)W * H * 4, 0);
    BlitResampleSubrect(rawImg, cx0, cy0, cx1, cy1, sub, 0, 0, W, H);

    uint8_t mask[W * H]{};
    float lum[W * H]{};
    int colSum[W]{};
    for (int y = 0; y < H; y++) {
        const uint8_t* rp = sub.bgra.data() + (size_t)y * W * 4;
        for (int x = 0; x < W; x++) {
            int Hh, S, V;
            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], Hh, S, V);
            if (V >= 175 && S <= 60) {
                mask[y * W + x] = 1;
                lum[y * W + x] = (float)V / 255.0f;
                colSum[x]++;
            }
        }
    }
    std::vector<std::pair<int, int>> runs;
    bool inR = false;
    int r0 = 0;
    for (int c = 0; c < W; c++) {
        if (colSum[c] > 0 && !inR) { r0 = c; inR = true; }
        else if (colSum[c] == 0 && inR) { runs.push_back({r0, c}); inR = false; }
    }
    if (inR) runs.push_back({r0, W});

    std::vector<std::pair<int, float>> digits;
    for (int idx = (int)runs.size() - 1; idx >= 0 && digits.size() < 2; idx--) {
        int c0 = runs[idx].first, c1 = runs[idx].second;
        int cw = c1 - c0;
        if (cw < 2 || cw > 16) continue;
        if (digits.empty() && c1 < W - 12) break;
        if (!digits.empty() && runs[idx + 1].first - c1 > 5) break;
        int yMin = H, yMax = -1;
        for (int y = 0; y < H; y++) {
            for (int c = c0; c < c1; c++) {
                if (mask[y * W + c]) { yMin = std::min(yMin, y); yMax = std::max(yMax, y); }
            }
        }
        int ch = yMax - yMin + 1;
        if (ch < 8 || ch > 22) continue;

        float scale = 14.0f / (float)ch;
        int nw = std::clamp((int)std::lround((float)cw * scale), 2, 12);
        int nh = std::clamp((int)std::lround((float)ch * scale), 4, 16);
        int ox = (12 - nw) / 2;
        int oy = (16 - nh) / 2;
        float vec[192]{};
        for (int dy = 0; dy < nh; dy++) {
            float sy = (float)yMin + ((float)dy + 0.5f) * (float)ch / (float)nh;
            int iy = std::clamp((int)sy, yMin, yMax);
            for (int dx = 0; dx < nw; dx++) {
                float sx = (float)c0 + ((float)dx + 0.5f) * (float)cw / (float)nw;
                int ix = std::clamp((int)sx, c0, c1 - 1);
                vec[(oy + dy) * 12 + (ox + dx)] = lum[iy * W + ix];
            }
        }
        if (!NormalizeZeroMean(vec, 192)) continue;
        int bestD = -1;
        float bestSc = -1.0f;
        for (int d = 0; d < 10; d++) {
            float sc = DotProd(atlas.data() + (size_t)d * 192, vec, 192);
            if (sc > bestSc) { bestSc = sc; bestD = d; }
        }
        if (bestD >= 0 && bestSc >= 0.45f) {
            digits.push_back({bestD, bestSc});
        }
    }
    if (digits.empty()) return 1;
    std::reverse(digits.begin(), digits.end());
    int val = 0;
    for (const auto& [d, _] : digits) val = val * 10 + d;
    return (val >= 1 && val <= 99) ? val : 1;
}

void DetectShopLives(const RgbaImage& img, int specialsDx, int shopLifePrice, int& outLives, bool& canBuy) {
    outLives = -1;
    canBuy = false;
    int redPx = 0;
    int x0 = std::max(0, 835 + specialsDx);
    int x1 = std::min(img.w, 985 + specialsDx);
    int y1 = std::min(img.h, 612);
    for (int y = 565; y < y1; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = x0; x < x1; x++) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if ((H <= 12 || H >= 168) && S > 90 && V > 90) redPx++;
        }
    }
    if (redPx < 80) {
        if (shopLifePrice > 0) {
            outLives = 0;
            canBuy = true;
        }
        return;
    }
    outLives = std::clamp((int)std::lround(redPx / 210.0), 1, 4);
    canBuy = (outLives < 3 || (outLives == 3 && shopLifePrice > 0));
}

void PatchStats(const RgbaImage& img, int x0, int y0, int x1, int y1, float& meanOut, float& stdOut, uint8_t& maxOut) {
    x0 = std::clamp(x0, 0, img.w);
    x1 = std::clamp(x1, 0, img.w);
    y0 = std::clamp(y0, 0, img.h);
    y1 = std::clamp(y1, 0, img.h);
    double sum = 0.0, sum2 = 0.0;
    uint8_t mx = 0;
    int cnt = 0;
    for (int y = y0; y < y1; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = x0; x < x1; x++) {
            for (int c = 0; c < 3; c++) {
                uint8_t v = row[x * 4 + c];
                sum += v;
                sum2 += (double)v * v;
                if (v > mx) mx = v;
                cnt++;
            }
        }
    }
    if (cnt == 0) { meanOut = 0; stdOut = 0; maxOut = 0; return; }
    double m = sum / cnt;
    meanOut = (float)m;
    stdOut = (float)std::sqrt(std::max(0.0, sum2 / cnt - m * m));
    maxOut = mx;
}

// Live Strange Exchange (8x8 Cogs meta-progression tree) detector.
// Uses Valve's exact 1080p Panorama CSS geometry for 21:9 (raw & compacted), 16:9, and 16:10.
struct ExchangeEval {
    bool detected = false;
    bool has_hero_panel = true;
    int score = 0;
    bool any_purple = false;
    int counts[8]{};
    bool purple[8][8]{};
    float nx[8]{};
    float ny[8]{};
    float rad_n = 0.0f;
    float rad_b = 0.0f;
    float aspect = 1.7778f;
};

ExchangeEval EvalStrangeExchangeLayout(const RgbaImage& img, int mode) {
    // mode: 0 = compacted_21x9, 1 = raw_21x9, 2 = 16x9, 3 = 16x10
    static constexpr float kY1080[8] = {263.0f, 335.0f, 407.0f, 479.0f, 551.0f, 623.0f, 695.0f, 767.0f};
    static constexpr float kDx21x9[8] = {-268.0f, -188.5f, -109.0f, -23.5f, 63.5f, 143.0f, 223.5f, 308.0f};
    static constexpr float kDx16x9[8] = {-232.0f, -164.0f, -96.0f, -21.0f, 54.0f, 122.0f, 190.0f, 265.0f};
    static constexpr float kDx16x10[8] = {-218.0f, -154.0f, -90.0f, -19.0f, 52.0f, 116.0f, 180.0f, 251.0f};

    ExchangeEval ev;
    const int w = img.w, h = img.h;
    if (w < 640 || h < 360) return ev;

    const float sy = (float)h / 1080.0f;
    const float cx0 = (mode == 0) ? ((float)w * ((0.50f - 0.19f) / 0.68f)) : ((float)w * 0.50f);
    const float* dxs = (mode <= 1) ? kDx21x9 : (mode == 2 ? kDx16x9 : kDx16x10);

    int xs[8], ys[8];
    const int radN = std::max(6, (int)std::lround(22.0f * sy));
    const int radB = std::max(8, (int)std::lround(27.0f * sy));
    for (int i = 0; i < 8; i++) {
        xs[i] = (int)std::lround(cx0 + dxs[i] * sy);
        ys[i] = (int)std::lround(kY1080[i] * sy);
        ev.nx[i] = (cx0 + dxs[i] * sy) / (float)w;
        ev.ny[i] = (kY1080[i] * sy) / (float)h;
    }
    ev.rad_n = 20.5f / 1080.0f;
    ev.rad_b = 25.5f / 1080.0f;
    ev.aspect = (float)w / (float)h;
    if (xs[0] - radN < 0 || xs[7] + radB >= w || ys[0] - radN < 0 || ys[7] + radB >= h) return ev;

    // 1. Sub-navigation dark purple/navy strip above the header (Main Menu Strange Exchange)
    int sx0 = std::clamp((int)std::lround(cx0 - 260.0f * sy), 0, w - 1);
    int sx1 = std::clamp((int)std::lround(cx0 + 460.0f * sy), sx0 + 1, w);
    int sy0 = std::clamp((int)std::lround(68.0f * sy), 0, h - 1);
    int sy1 = std::clamp((int)std::lround(102.0f * sy), sy0 + 1, h);
    int snHit = 0, snTot = 0;
    for (int y = sy0; y < sy1; y += 2) {
        const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
        for (int x = sx0; x < sx1; x += 2) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if (H >= 100 && H <= 145 && S >= 22 && V >= 22 && V <= 120) snHit++;
            snTot++;
        }
    }
    float subnav = snTot > 0 ? (float)snHit / (float)snTot : 0.0f;

    // 2. Backdrop behind the 8x8 grid: either Main Menu crimson curtain OR In-Lobby dark-navy popup modal!
    int bx0 = std::clamp((int)std::lround(cx0 - 300.0f * sy), 0, w - 1);
    int bx1 = std::clamp((int)std::lround(cx0 + 340.0f * sy), bx0 + 1, w);
    int by0 = std::clamp((int)std::lround(185.0f * sy), 0, h - 1);
    int by1 = std::clamp((int)std::lround(785.0f * sy), by0 + 1, h);
    int crHit = 0, nvHit = 0, crTot = 0;
    for (int y = by0; y < by1; y += 4) {
        const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
        for (int x = bx0; x < bx1; x += 4) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if ((H <= 12 || H >= 165) && S >= 55 && V >= 22 && V <= 145) crHit++;
            if (H >= 96 && H <= 138 && S >= 25 && S <= 170 && V >= 15 && V <= 95) nvHit++;
            crTot++;
        }
    }
    float curtain = crTot > 0 ? (float)crHit / (float)crTot : 0.0f;
    float modalNavy = crTot > 0 ? (float)nvHit / (float)crTot : 0.0f;
    const bool isMainMenu = (subnav >= 0.50f && curtain >= 0.18f);
    const bool isLobbyModal = (!isMainMenu && modalNavy >= 0.36f);
    if (!isMainMenu && !isLobbyModal) return ev;  // Ultra-fast early exit on non-exchange screens (<0.05 ms!)

    // 3. Classify all 64 circular nodes + 49 inter-row backdrop midpoints
    int nodeHits = 0;
    int bgHits = 0;
    int iconContrastHits = 0;
    int totalUnlocked = 0;
    int visibleRoots = 0;
    const int bgRy = std::max(2, (int)std::lround(4.0f * sy));
    const int bgRx = std::max(4, (int)std::lround(10.0f * sy));

    for (int r = 0; r < 8; r++) {
        int cy = ys[r];
        bool goldFlags[8]{};
        for (int c = 0; c < 8; c++) {
            int cx = xs[c];
            int rad = (c == 3 || c == 7) ? radB : radN;
            int ri = std::max(5, (int)std::lround(rad * 0.78f));

            int gPx = 0, pPx = 0, dPx = 0, tot = 0;
            int sumV = 0;
            int peakV1 = 0, peakV2 = 0;
            for (int y = cy - ri; y <= cy + ri; y += 2) {
                const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
                for (int x = cx - ri; x <= cx + ri; x += 2) {
                    int H, S, V;
                    BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                    sumV += V;
                    if (V >= peakV1) { peakV2 = peakV1; peakV1 = V; }
                    else if (V > peakV2) peakV2 = V;
                    if (H >= 10 && H <= 34 && S >= 50 && V >= 135) gPx++;
                    if (H >= 122 && H <= 165 && S >= 48 && V >= 105) pPx++;
                    if (H >= 88 && H <= 142 && V >= 12 && V <= 105) dPx++;
                    tot++;
                }
            }
            if (tot <= 0) continue;
            float gf = (float)gPx / (float)tot;
            float pf = (float)pPx / (float)tot;
            float df = (float)dPx / (float)tot;
            float mv = (float)sumV / (float)tot;

            bool isGold = (gf >= 0.085f && mv >= 85.0f);
            bool isPurp = (!isGold) && (pf >= 0.10f);
            bool isDark = (!isGold) && (!isPurp) && (df >= 0.42f && mv >= 14.0f && mv <= 78.0f);

            if (isGold || isPurp || isDark) {
                nodeHits++;
                if (c == 0) visibleRoots++;
            }
            if (isLobbyModal && peakV2 >= 120) {
                int my = (r < 7) ? ((ys[r] + ys[r + 1]) / 2) : ((ys[r] + ys[r - 1]) / 2);
                int mx = (c < 7) ? ((xs[c] + xs[c + 1]) / 2) : ((xs[c] + xs[c - 1]) / 2);
                int bgSum = 0, bgN = 0;
                for (int y = my - bgRy; y <= my + bgRy; y += 2) {
                    const uint8_t* brow = img.bgra.data() + (size_t)y * w * 4;
                    for (int x = mx - bgRx; x <= mx + bgRx; x += 2) {
                        bgSum += std::max({(int)brow[x * 4 + 0], (int)brow[x * 4 + 1], (int)brow[x * 4 + 2]});
                        bgN++;
                    }
                }
                float bgMean = bgN > 0 ? (float)bgSum / (float)bgN : 0.0f;
                if ((float)peakV2 - bgMean >= 65.0f) iconContrastHits++;
            }
            if (isPurp) {
                ev.any_purple = true;
                ev.purple[r][c] = true;
            }
            goldFlags[c] = isGold;
        }

        // Linear branch chain count (resilient to up to 4 tooltip-occluded interior nodes on 21:9!)
        int lastG = -1;
        for (int c = 0; c < 8; c++) if (goldFlags[c]) lastG = c;
        if (lastG >= 0) {
            int gCnt = 0;
            for (int c = 0; c <= lastG; c++) if (goldFlags[c]) gCnt++;
            if (gCnt >= std::max(1, lastG + 1 - 4)) {
                ev.counts[r] = lastG + 1;
            } else {
                int k = 0;
                for (int c = 0; c < 8 && goldFlags[c]; c++) k = c + 1;
                ev.counts[r] = k;
            }
        } else {
            ev.counts[r] = 0;
        }
        totalUnlocked += ev.counts[r];

        if (r < 7) {
            int my = (ys[r] + ys[r + 1]) / 2;
            for (int c = 0; c < 7; c++) {
                int mx = (xs[c] + xs[c + 1]) / 2;
                int rh = 0, rt = 0;
                for (int y = my - bgRy; y <= my + bgRy; y += 2) {
                    const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
                    for (int x = mx - bgRx; x <= mx + bgRx; x += 2) {
                        int H, S, V;
                        BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                        if (isMainMenu) {
                            if ((H <= 12 || H >= 165) && S >= 50 && V >= 20 && V <= 145) rh++;
                        } else {
                            if (H >= 96 && H <= 138 && S >= 25 && S <= 170 && V >= 15 && V <= 95) rh++;
                        }
                        rt++;
                    }
                }
                if (rt > 0 && (float)rh / (float)rt >= 0.48f) bgHits++;
            }
        }
    }

    bool rootCheck = (totalUnlocked > 0 || visibleRoots >= 5);
    ev.has_hero_panel = isMainMenu;
    if (isMainMenu) {
        ev.detected = (subnav >= 0.55f && curtain >= 0.20f && nodeHits >= 52 && bgHits >= 14 && rootCheck);
        ev.score = nodeHits * 2 + bgHits + (subnav >= 0.55f ? 20 : 0) + (curtain >= 0.20f ? 20 : 0);
    } else {
        // Verify crisp top gold/tan horizontal frame border of the In-Lobby popup (1080p y=146..168)
        // plus >=32 bright circular icons contrasted against the flat dark-navy backdrop (rejects cutscenes/scoreboards!).
        float topBorder = 0.0f;
        int tbY0 = std::clamp((int)std::lround(146.0f * sy), 0, h - 1);
        int tbY1 = std::clamp((int)std::lround(168.0f * sy), tbY0 + 1, h);
        int tbX0 = std::clamp((int)std::lround(cx0 - 350.0f * sy), 0, w - 1);
        int tbX1 = std::clamp((int)std::lround(cx0 + 350.0f * sy), tbX0 + 1, w);
        for (int y = tbY0; y < tbY1; y++) {
            const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
            int bh = 0, bt = 0;
            for (int x = tbX0; x < tbX1; x += 2) {
                int H, S, V;
                BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                if (H >= 10 && H <= 38 && S >= 30 && V >= 65) bh++;
                bt++;
            }
            if (bt > 0) topBorder = std::max(topBorder, (float)bh / (float)bt);
        }
        ev.detected = (modalNavy >= 0.40f && nodeHits >= 54 && bgHits >= 28 &&
                       iconContrastHits >= 32 && topBorder >= 0.45f && rootCheck);
        ev.score = nodeHits * 2 + bgHits + (modalNavy >= 0.45f ? 30 : 0);
    }
    return ev;
}

void RefineExchangeGrid(const RgbaImage& img, ExchangeEval& ev) {
    const int w = img.w, h = img.h;
    if (w < 640 || h < 360 || img.compacted_ultrawide) return;
    const float sy = (float)h / 1080.0f;

    // 12 angles around left, top, and right rim (excluding bottom 60..120 deg where white cost numbers sit!)
    static constexpr float kCos[12] = {
        1.0000f,  0.9063f,  0.6428f,  0.2588f, -0.2588f, -0.6428f,
       -0.9063f, -1.0000f, -0.9063f, -0.6428f,  0.6428f,  0.9063f
    };
    static constexpr float kSin[12] = {
        0.0000f, -0.4226f, -0.7660f, -0.9659f, -0.9659f, -0.7660f,
       -0.4226f,  0.0000f,  0.4226f,  0.7660f,  0.7660f,  0.4226f
    };

    auto lumaAt = [&](int x, int y) -> float {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        const uint8_t* p = img.bgra.data() + ((size_t)y * w + x) * 4;
        return 0.11f * p[0] + 0.59f * p[1] + 0.30f * p[2];
    };

    auto nodeScore = [&](float cx, float cy, bool isBig) -> float {
        const float rIn = (isBig ? 25.5f : 20.5f) * sy;
        const float rOut = rIn + 5.0f * sy;
        float sIn = 0.0f, sOut = 0.0f;
        for (int k = 0; k < 12; k++) {
            sIn += lumaAt((int)std::lround(cx + kCos[k] * rIn), (int)std::lround(cy + kSin[k] * rIn));
            sOut += lumaAt((int)std::lround(cx + kCos[k] * rOut), (int)std::lround(cy + kSin[k] * rOut));
        }
        return (sIn - sOut) / 12.0f;
    };

    float xs[8], ys[8];
    for (int i = 0; i < 8; i++) {
        xs[i] = ev.nx[i] * (float)w;
        ys[i] = ev.ny[i] * (float)h;
    }

    auto evalGlobal = [&](float dx1080, float dy1080) -> float {
        float tot = 0.0f;
        const float dx = dx1080 * sy, dy = dy1080 * sy;
        for (int r = 0; r < 8; r++) {
            for (int c = 0; c < 8; c++) tot += nodeScore(xs[c] + dx, ys[r] + dy, c == 3 || c == 7);
        }
        return tot;
    };

    float baseSc = evalGlobal(0.0f, 0.0f);
    float bestSc = baseSc, bestDx = 0.0f, bestDy = 0.0f;
    for (int dy = -28; dy <= 28; dy += 4) {
        for (int dx = -28; dx <= 28; dx += 4) {
            float sc = evalGlobal((float)dx, (float)dy);
            if (sc > bestSc) { bestSc = sc; bestDx = (float)dx; bestDy = (float)dy; }
        }
    }
    float cDx = bestDx, cDy = bestDy;
    for (int dy = -3; dy <= 3; dy++) {
        for (int dx = -3; dx <= 3; dx++) {
            float sc = evalGlobal(cDx + (float)dx, cDy + (float)dy);
            if (sc > bestSc) { bestSc = sc; bestDx = cDx + (float)dx; bestDy = cDy + (float)dy; }
        }
    }
    if (bestSc > baseSc + 32.0f) {
        for (int i = 0; i < 8; i++) {
            xs[i] += bestDx * sy;
            ys[i] += bestDy * sy;
        }
    }

    // Per-column fine X snap (+-10 px at 1080p) handles aspect/CSS spacing differences cleanly
    for (int c = 0; c < 8; c++) {
        bool isBig = (c == 3 || c == 7);
        float cBase = 0.0f;
        for (int r = 0; r < 8; r++) cBase += nodeScore(xs[c], ys[r], isBig);
        float cBest = cBase, cShift = 0.0f;
        for (int dx = -10; dx <= 10; dx++) {
            if (dx == 0) continue;
            float sc = 0.0f;
            for (int r = 0; r < 8; r++) sc += nodeScore(xs[c] + (float)dx * sy, ys[r], isBig);
            if (sc > cBest) { cBest = sc; cShift = (float)dx; }
        }
        if (cBest > cBase + 6.0f) xs[c] += cShift * sy;
    }

    // Uniform vertical step refinement (+-2 px per row step) preserves exact row alignment across all 8 rows
    float yBaseSc = evalGlobal(0.0f, 0.0f);
    float bestYSc = yBaseSc, bestY0 = 0.0f, bestYStep = 0.0f;
    for (int d0 = -3; d0 <= 3; d0++) {
        for (int ds = -3; ds <= 3; ds++) {
            if (d0 == 0 && ds == 0) continue;
            float tot = 0.0f;
            for (int r = 0; r < 8; r++) {
                float ry = ys[r] + ((float)d0 + (float)(r - 3) * ((float)ds * 0.5f)) * sy;
                for (int c = 0; c < 8; c++) tot += nodeScore(xs[c], ry, c == 3 || c == 7);
            }
            if (tot > bestYSc) { bestYSc = tot; bestY0 = (float)d0; bestYStep = (float)ds * 0.5f; }
        }
    }
    if (bestYSc > yBaseSc + 16.0f) {
        for (int r = 0; r < 8; r++) {
            ys[r] += (bestY0 + (float)(r - 3) * bestYStep) * sy;
        }
    }

    for (int i = 0; i < 8; i++) {
        ev.nx[i] = xs[i] / (float)w;
        ev.ny[i] = ys[i] / (float)h;
    }
}

bool DetectStrangeExchange(const RgbaImage& rawImg, const GameDatabase& db, LocalDetection& det, bool* outHasHeroPanel = nullptr) {
    if (rawImg.empty()) return false;
    const auto& b = db.Blessings();
    if (!b.contains("branches") || !b["branches"].is_array() || b["branches"].size() < 8) return false;

    float aspect = (float)rawImg.w / (float)std::max(1, rawImg.h);
    std::vector<int> modes;
    if (rawImg.compacted_ultrawide) modes = {0};
    else if (aspect >= 1.95f) modes = {1};
    else if (aspect >= 1.70f) modes = {2};
    else modes = {0, 3};  // Disambiguate already-compacted 21:9 uploads vs native 16:10

    ExchangeEval best;
    for (int m : modes) {
        ExchangeEval ev = EvalStrangeExchangeLayout(rawImg, m);
        if ((ev.detected && !best.detected) || (ev.detected == best.detected && ev.score > best.score)) best = ev;
    }
    if (!best.detected) return false;
    RefineExchangeGrid(rawImg, best);
    if (outHasHeroPanel) *outHasHeroPanel = best.has_hero_panel;

    det.strange_exchange_detected = true;
    det.strange_exchange_has_unspent = best.any_purple;
    det.strange_exchange_has_grid = !rawImg.compacted_ultrawide;
    det.strange_exchange_rad_n = best.rad_n;
    det.strange_exchange_rad_b = best.rad_b;
    det.strange_exchange_aspect = best.aspect;
    for (int i = 0; i < 8; i++) {
        det.strange_exchange_nx[i] = best.nx[i];
        det.strange_exchange_ny[i] = best.ny[i];
        for (int j = 0; j < 8; j++) det.strange_exchange_purple[i][j] = best.purple[i][j];
    }
    det.detected_unlocked_nodes.clear();
    const auto& branches = b["branches"];
    for (int r = 0; r < 8; r++) {
        const auto& nids = branches[r].value("node_ids", json::array());
        int lim = std::min(best.counts[r], (int)nids.size());
        for (int c = 0; c < lim; c++) {
            if (nids[c].is_string()) det.detected_unlocked_nodes.push_back(nids[c].get<std::string>());
        }
    }
    return true;
}

// Detects Valve's 31-hero Achievement tooltip ("Defeat Cogliacci on Difficulty 5+ with every hero")
// in Strange Exchange (tooltip_dark_carnival_achievement.vcss_c: #181d20 body, 700x148 at 1080p,
// 15 icons/row x 3 rows = 31 icons, earned colored first then unearned grayscale).
// Language-independent, resolution/aspect-independent (16:9, 16:10, 21:9, 720p..4K, and cropped uploads).
bool DetectHeroChallengeTooltip(const RgbaImage& rawImg,
                                const TemplateBank& colorBank,
                                const TemplateBank& grayBank,
                                std::vector<std::string>& outWon) {
    outWon.clear();
    if (rawImg.empty() || rawImg.w < 320 || rawImg.h < 200) return false;
    const size_t nHeroes = colorBank.ids.size();
    if (nHeroes < 31 || grayBank.ids.size() != nHeroes || colorBank.w != 24 || colorBank.h != 24 ||
        grayBank.w != 24 || grayBank.h != 24) {
        return false;
    }

    const int w = rawImg.w;
    const int h = rawImg.h;
    auto isBgAt = [&](int x, int y) -> bool {
        const uint8_t* p = rawImg.bgra.data() + ((size_t)y * w + x) * 4;
        return std::abs((int)p[2] - 24) <= 13 &&
               std::abs((int)p[1] - 29) <= 13 &&
               std::abs((int)p[0] - 32) <= 13;
    };

    struct BgRun { int len, y, x0, x1; };
    std::vector<BgRun> cands;
    const int minSpan = std::max(160, w / 6);
    const int stepY = std::max(2, h / 180);
    const int scanY0 = (int)(h * 0.14f);
    const int scanY1 = (int)(h * 0.96f);
    for (int y = scanY0; y < scanY1; y += stepY) {
        int runStart = -1;
        for (int x = 0; x < w; x++) {
            if (isBgAt(x, y)) {
                if (runStart < 0) runStart = x;
            } else {
                if (runStart >= 0) {
                    int len = x - runStart;
                    if (len >= minSpan) cands.push_back({len, y, runStart, x - 1});
                    runStart = -1;
                }
            }
        }
        if (runStart >= 0) {
            int len = w - runStart;
            if (len >= minSpan) cands.push_back({len, y, runStart, w - 1});
        }
    }
    if (cands.empty()) return false;

    std::sort(cands.begin(), cands.end(), [](const BgRun& a, const BgRun& b) {
        if (a.len != b.len) return a.len > b.len;
        return a.y < b.y;
    });

    std::set<std::tuple<int, int, int>> tried;
    const size_t maxTry = std::min<size_t>(28, cands.size());
    constexpr int kSz = 24;
    constexpr int kPad24 = 2;
    constexpr int kWin = kSz + 2 * kPad24;  // 28x28
    std::vector<float> qRgb(kSz * kSz * 3);
    std::vector<float> qGray(kSz * kSz);

    for (size_t ci = 0; ci < maxTry; ci++) {
        const auto& c = cands[ci];
        int probeX = std::clamp(c.x1 - std::max(4, c.len / 60), 0, w - 1);
        int topY = c.y;
        while (topY > 0 && isBgAt(probeX, topY - 1)) topY--;
        int botY = c.y;
        while (botY + 1 < h && isBgAt(probeX, botY + 1)) botY++;
        int bodyH = botY - topY + 1;
        if (bodyH < 40) continue;

        auto key = std::make_tuple(probeX / 8, topY / 8, botY / 8);
        if (!tried.insert(key).second) continue;

        // Measure full inner width along top/bottom padding strips (above row 0 and below row 2)
        int boxX0 = c.x0, boxX1 = c.x1;
        int probeRows[6] = {topY + 1, topY + 2, topY + 3, botY - 1, botY - 2, botY - 3};
        for (int py : probeRows) {
            if (py < 0 || py >= h || !isBgAt(probeX, py)) continue;
            int lx = probeX;
            while (lx > 0 && isBgAt(lx - 1, py)) lx--;
            int rx = probeX;
            while (rx + 1 < w && isBgAt(rx + 1, py)) rx++;
            if ((rx - lx) > (boxX1 - boxX0)) {
                boxX0 = lx;
                boxX1 = rx;
            }
        }
        int boxW = boxX1 - boxX0 + 1;
        float sy = (float)boxW / 694.0f;
        float syH = (float)h / 1080.0f;
        if (h >= 360 && std::fabs((float)boxW / std::max(0.01f, syH) - 694.0f) <= 22.0f) {
            sy = syH;
        }
        if (sy < 0.35f || sy > 3.5f) continue;

        float normH = (float)bodyH / sy;
        if (normH < 132.0f || normH > 165.0f) continue;

        // Verify row-2 empty tail (cols 1..14 must be >=88% #181d20 — rejects 22-hero, 22-antique, 186-souvenir!)
        int r2Y0 = (int)std::lround((float)topY + (8.0f + 2.0f * 44.0f + 8.0f) * sy);
        int r2Y1 = (int)std::lround((float)topY + (8.0f + 2.0f * 44.0f + 34.0f) * sy);
        int r2X0 = (int)std::lround((float)boxX0 + (12.0f + 1.0f * 44.0f + 8.0f) * sy);
        int r2X1 = (int)std::lround((float)boxX0 + (12.0f + 14.0f * 44.0f) * sy);
        if (r2Y0 < 0 || r2Y1 >= h || r2X0 < 0 || r2X1 >= w || r2X0 >= r2X1 || r2Y0 >= r2Y1) continue;
        int bgOk = 0, bgTot = 0;
        int r2StepY = std::max(1, (int)std::lround(3.0f * sy));
        int r2StepX = std::max(1, (int)std::lround(4.0f * sy));
        for (int yy = r2Y0; yy < r2Y1; yy += r2StepY) {
            for (int xx = r2X0; xx < r2X1; xx += r2StepX) {
                if (isBgAt(xx, yy)) bgOk++;
                bgTot++;
            }
        }
        if (bgTot == 0 || (float)bgOk / (float)bgTot < 0.88f) continue;

        // Match all 31 hero mini-icon slots (row 0: 0..14, row 1: 15..29, row 2: 30)
        std::array<bool, 31> isColor{};
        std::vector<float> scoreMat(31 * nHeroes, -1.0f);
        int nonBgSlots = 0;
        bool boundsOk = true;
        const float pitchX = 44.18f * sy;
        const float pitchY = 44.0f * sy;
        const float iconSz = 40.0f * sy;
        const float srcPad = (float)kPad24 * iconSz / (float)kSz;

        for (int idx = 0; idx < 31; idx++) {
            int row = idx / 15;
            int col = idx % 15;
            float ix = (float)boxX0 + 14.0f * sy + (float)col * pitchX;
            float iy = (float)topY + 10.0f * sy + (float)row * pitchY;
            int sx0 = (int)std::lround(ix);
            int sy0 = (int)std::lround(iy);
            int sx1 = (int)std::lround(ix + iconSz);
            int sy1 = (int)std::lround(iy + iconSz);
            if (sx0 < 0 || sy0 < 0 || sx1 > w || sy1 > h || sx1 <= sx0 + 4 || sy1 <= sy0 + 4) {
                boundsOk = false;
                break;
            }

            // Occupancy & color-vs-grayscale check
            int nbg = 0, satPx = 0, totPx = 0;
            for (int y = sy0; y < sy1; y++) {
                const uint8_t* rp = rawImg.bgra.data() + (size_t)y * w * 4;
                for (int x = sx0; x < sx1; x++) {
                    int b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                    if (std::abs(r - 24) > 13 || std::abs(g - 29) > 13 || std::abs(b - 32) > 13) nbg++;
                    int mx = std::max({r, g, b});
                    int mn = std::min({r, g, b});
                    if ((mx - mn) >= 24 && mx >= 48) satPx++;
                    totPx++;
                }
            }
            if (totPx > 0 && (float)nbg / (float)totPx >= 0.25f) nonBgSlots++;
            bool colFlag = (totPx > 0 && (float)satPx / (float)totPx >= 0.08f);
            isColor[idx] = colFlag;

            // Single padded crop -> resize once to 28x28, then slide 24x24 window!
            int px0 = (int)std::lround(ix - srcPad);
            int py0 = (int)std::lround(iy - srcPad);
            int cw = std::max(8, (int)std::lround(iconSz + 2.0f * srcPad));
            int ch = std::max(8, (int)std::lround(iconSz + 2.0f * srcPad));
            RgbaImage crop;
            crop.w = cw;
            crop.h = ch;
            crop.bgra.resize((size_t)cw * ch * 4);
            for (int y = 0; y < ch; y++) {
                int srcY = py0 + y;
                uint8_t* dst = crop.bgra.data() + (size_t)y * cw * 4;
                for (int x = 0; x < cw; x++) {
                    int srcX = px0 + x;
                    if (srcY >= 0 && srcY < h && srcX >= 0 && srcX < w) {
                        const uint8_t* sp = rawImg.bgra.data() + ((size_t)srcY * w + srcX) * 4;
                        dst[x * 4 + 0] = sp[0];
                        dst[x * 4 + 1] = sp[1];
                        dst[x * 4 + 2] = sp[2];
                        dst[x * 4 + 3] = 255;
                    } else {
                        dst[x * 4 + 0] = 32;
                        dst[x * 4 + 1] = 29;
                        dst[x * 4 + 2] = 24;
                        dst[x * 4 + 3] = 255;
                    }
                }
            }
            RgbaImage sm = ResizeBgra(crop, kWin, kWin);
            float* rowOut = scoreMat.data() + (size_t)idx * nHeroes;
            const TemplateBank& bank = colFlag ? colorBank : grayBank;

            for (int oy = 0; oy <= 2 * kPad24; oy++) {
                for (int ox = 0; ox <= 2 * kPad24; ox++) {
                    if (colFlag) {
                        int k = 0;
                        for (int y = 0; y < kSz; y++) {
                            const uint8_t* rp = sm.bgra.data() + ((size_t)(oy + y) * kWin + ox) * 4;
                            for (int x = 0; x < kSz; x++) {
                                qRgb[k++] = (float)rp[x * 4 + 0];
                                qRgb[k++] = (float)rp[x * 4 + 1];
                                qRgb[k++] = (float)rp[x * 4 + 2];
                            }
                        }
                        if (!NormalizeZeroMean(qRgb.data(), bank.dim)) continue;
                        for (size_t hi = 0; hi < nHeroes; hi++) {
                            float sc = DotProd(bank.mat.data() + hi * bank.dim, qRgb.data(), bank.dim);
                            if (sc > rowOut[hi]) rowOut[hi] = sc;
                        }
                    } else {
                        int k = 0;
                        for (int y = 0; y < kSz; y++) {
                            const uint8_t* rp = sm.bgra.data() + ((size_t)(oy + y) * kWin + ox) * 4;
                            for (int x = 0; x < kSz; x++) {
                                qGray[k++] = 0.11f * (float)rp[x * 4 + 0] +
                                             0.59f * (float)rp[x * 4 + 1] +
                                             0.30f * (float)rp[x * 4 + 2];
                            }
                        }
                        if (!NormalizeZeroMean(qGray.data(), bank.dim)) continue;
                        for (size_t hi = 0; hi < nHeroes; hi++) {
                            float sc = DotProd(bank.mat.data() + hi * bank.dim, qGray.data(), bank.dim);
                            if (sc > rowOut[hi]) rowOut[hi] = sc;
                        }
                    }
                }
            }
        }
        if (!boundsOk || nonBgSlots < 30) continue;

        // Valve always sorts earned (colored) heroes first, then unearned (grayscale) heroes.
        bool seenGray = false;
        bool contiguous = true;
        int colorCount = 0;
        for (int idx = 0; idx < 31; idx++) {
            if (isColor[idx]) {
                if (seenGray) { contiguous = false; break; }
                colorCount++;
            } else {
                seenGray = true;
            }
        }
        if (!contiguous) continue;

        // Greedy 1-to-1 optimal assignment across the 31 distinct heroes
        struct Pair { float sc; int slot; int hero; };
        std::vector<Pair> pairs;
        pairs.reserve(31 * nHeroes);
        for (int si = 0; si < 31; si++) {
            for (size_t hi = 0; hi < nHeroes; hi++) {
                pairs.push_back({scoreMat[(size_t)si * nHeroes + hi], si, (int)hi});
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.sc > b.sc; });
        std::array<int, 31> slotHero;
        slotHero.fill(-1);
        std::array<float, 31> slotScore{};
        std::vector<bool> usedHero(nHeroes, false);
        int assigned = 0;
        for (const auto& pr : pairs) {
            if (slotHero[pr.slot] >= 0 || usedHero[pr.hero]) continue;
            slotHero[pr.slot] = pr.hero;
            slotScore[pr.slot] = pr.sc;
            usedHero[pr.hero] = true;
            if (++assigned == 31) break;
        }
        if (assigned < 31) continue;

        int goodAll = 0;
        float sumAll = 0.0f;
        float minColorSc = 1.0f;
        for (int si = 0; si < 31; si++) {
            if (slotScore[si] >= 0.62f) goodAll++;
            sumAll += slotScore[si];
            if (isColor[si]) minColorSc = std::min(minColorSc, slotScore[si]);
        }
        float avgAll = sumAll / 31.0f;
        bool pass = (colorCount > 0) ? (goodAll >= 29 && minColorSc >= 0.72f)
                                     : (goodAll >= 30 && avgAll >= 0.72f);
        if (!pass) continue;

        outWon.reserve((size_t)colorCount);
        for (int si = 0; si < colorCount; si++) {
            outWon.push_back(colorBank.ids[(size_t)slotHero[si]]);
        }
        std::sort(outWon.begin(), outWon.end());
        return true;
    }
    return false;
}

// Offline pure-C++ Splashy (+/-30 & +/-10 stat swap) RU+EN text reader using Dota 2's reaver-regular.otf atlas (<0.4 ms!)
bool ReadSplashyStats(const RgbaImage& img, int cx, bool isPlunge, const std::vector<float>& atlas,
                      std::string& outGain, std::string& outLoss) {
    constexpr int kW = 156, kH = 16, kDim = kW * kH;
    constexpr size_t kBankFloats = (size_t)12 * kDim;
    if (atlas.empty() || (atlas.size() % kBankFloats) != 0) return false;
    const size_t numBanks = atlas.size() / kBankFloats;
    static const char* kStats[3] = {"str", "agi", "int"};
    std::vector<float> patch(kDim);

    auto matchRow = [&](int yCenter, size_t tplBase, float outSc[3]) {
        for (int s = 0; s < 3; s++) {
            const float* tpl = atlas.data() + (tplBase + (size_t)s) * kDim;
            float best = -1.0f;
            int bdx = 0, bdy = 0;
            auto eval = [&](int dx, int dy) -> float {
                int x0 = cx - kW / 2 + dx;
                int y0 = yCenter + dy;
                if (x0 < 0 || y0 < 0 || x0 + kW > img.w || y0 + kH > img.h) return -1.0f;
                int k = 0;
                for (int r = 0; r < kH; r++) {
                    const uint8_t* row = img.bgra.data() + ((size_t)(y0 + r) * img.w + x0) * 4;
                    for (int c = 0; c < kW; c++) patch[k++] = (float)row[c * 4 + 2];  // Red channel pops cream text vs dark-green wood
                }
                if (!NormalizeZeroMean(patch.data(), kDim)) return -1.0f;
                return DotProd(tpl, patch.data(), kDim);
            };
            for (int dy = -4; dy <= 4; dy += 2) {
                for (int dx = -4; dx <= 4; dx += 2) {
                    float v = eval(dx, dy);
                    if (v > best) { best = v; bdx = dx; bdy = dy; }
                }
            }
            for (int dy = bdy - 1; dy <= bdy + 1; dy++) {
                for (int dx = bdx - 1; dx <= bdx + 1; dx++) {
                    float v = eval(dx, dy);
                    if (v > best) best = v;
                }
            }
            outSc[s] = best;
        }
    };

    float bestPair = -2.0f;
    int bestG = -1, bestL = -1;
    for (size_t bank = 0; bank < numBanks; bank++) {
        size_t base = bank * 12 + (isPlunge ? 0 : 6);
        float s1[3] = {-1, -1, -1}, s2[3] = {-1, -1, -1};
        matchRow(349, base + 0, s1);
        matchRow(365, base + 3, s2);
        for (int g = 0; g < 3; g++) {
            for (int l = 0; l < 3; l++) {
                if (g == l) continue;
                float sc = s1[g] + s2[l];
                if (sc > bestPair) { bestPair = sc; bestG = g; bestL = l; }
            }
        }
    }
    if (bestG >= 0 && bestL >= 0 && bestPair >= 0.85f) {
        outGain = kStats[bestG];
        outLoss = kStats[bestL];
        return true;
    }
    return false;
}

}  // namespace

void LocalBitmapVision::Reload(const GameDatabase* db) {
    double t0 = MonotonicSec();
    auto dir = IconsDir();
    std::string missing;
    static const std::unordered_set<std::string> kIgnoreInv = {"item_stonework_pendant", "item_dc_unknown_antique"};
    static const std::unordered_set<std::string> kEmpty;

    TemplateBank itemInv, itemInvCd, item35, item44, item44Gray, item56, hero76, hero68, hero56, heroDead76, heroLocked68, heroMiniColor, heroMiniGray, souv40, souv30, souv30Cd, evFull, evInner;
    TemplateBank dotaItemInv, dotaItemBp, dotaItemStash;
    std::vector<uint8_t> dotaItem44Bgr;
    TemplateBank evLeave40, evItem56, shopTools35, shopTools44;
    TemplateBank randAug52, randAug62, randAug38, randAug28;
    TemplateBank itemAugs, souvenirAugs, souvenirAugsCursed;
    std::unordered_map<std::string, TemplateBank> abilityAugs, abilityAugsCursed;
    ShopTextBank shopText = LoadShopText(dir.parent_path() / "shop_affixes.json");
    InitBankMeta(itemAugs, 38, 38, "cog");
    InitBankMeta(souvenirAugs, 24, 24, "circle");
    InitBankMeta(souvenirAugsCursed, 24, 24, "circle_no_curse");
    InitBankMeta(itemInv, 44, 32, "inv");
    InitBankMeta(itemInvCd, 44, 32, "inv_cd");
    InitBankMeta(dotaItemInv, 44, 32, "inv");
    InitBankMeta(dotaItemBp, 38, 23, "bp");
    dotaItemBp.dim = (int)dotaItemBp.mask_indices.size();  // 1-channel luminance for desaturated 3-slot normal Dota backpack
    InitBankMeta(dotaItemStash, 26, 19, "full");
    InitBankMeta(item35, 35, 25, "full");
    InitBankMeta(item44, 44, 32, "full");
    InitBankMeta(item44Gray, 44, 32, "full");
    item44Gray.dim = 44 * 32;  // 1-channel luminance for dimmed backpack items in Augment modal
    InitBankMeta(item56, 56, 41, "full");
    InitBankMeta(hero76, 76, 43, "hud_hero");
    InitBankMeta(hero68, 68, 38, "full");
    InitBankMeta(hero56, 56, 32, "hud_ally");
    InitBankMeta(heroDead76, 76, 43, "dead_hero");
    heroDead76.dim = (int)heroDead76.mask_indices.size();  // 1-channel luminance
    InitBankMeta(heroLocked68, 68, 38, "locked_hero");
    heroLocked68.dim = (int)heroLocked68.mask_indices.size();  // 1-channel luminance
    InitBankMeta(heroMiniColor, 24, 24, "full");
    InitBankMeta(heroMiniGray, 24, 24, "full");
    heroMiniGray.dim = 24 * 24;  // 1-channel luminance
    InitBankMeta(souv40, 40, 40, "circle");
    InitBankMeta(souv30, 30, 30, "circle");
    InitBankMeta(souv30Cd, 30, 30, "circle_cd");
    InitBankMeta(shopTools35, 35, 25, "full");
    InitBankMeta(shopTools44, 44, 32, "full");
    InitBankMeta(evLeave40, 40, 40, "full");
    InitBankMeta(evItem56, 56, 41, "full");
    InitBankMeta(randAug52, 52, 52, "full");
    InitBankMeta(randAug62, 62, 62, "full");
    InitBankMeta(randAug38, 38, 38, "full");
    InitBankMeta(randAug28, 28, 28, "full");

    std::vector<float> tmp(14000);
    if (db) {
        for (const auto& [hid, hero] : db->Heroes().items()) {
            auto& bank = abilityAugs[hid];
            auto& bankCursed = abilityAugsCursed[hid];
            InitBankMeta(bank, 24, 24, "circle");
            InitBankMeta(bankCursed, 24, 24, "circle_no_curse");
            std::unordered_map<std::string, RgbaImage> heroAbilIcons;
            for (const char* group : {"abilities", "augment_abilities"}) {
                if (!hero.contains(group)) continue;
                for (const auto& ability : hero.at(group)) {
                    std::string id = ability.at("id");
                    RgbaImage icon;
                    if (DecodeImageFile(dir / "abilities" / (id + ".png"), icon, false)) {
                        AppendBankEntry(icon, id, bank, tmp);
                        AppendBankEntry(icon, id, bankCursed, tmp);
                        heroAbilIcons[id] = std::move(icon);
                    } else if (missing.empty()) {
                        missing = "abilities/" + id + ".png";
                    }
                }
            }
            // Synthesize Valve Panorama .DualAbility 50/50 split icons for multi-ability affixes
            // (e.g. Troll Warlord Whirling Axes Ranged|Melee, Kez Katana|Sai stance pairs, Bex Howling Mass|Engorge):
            // .DualAbility places two 69x69 images centered inside left [0..50] and right [50..100] clipped slots
            // of a 100x100 container, then masks the central [15..84]x[15..84] circle!
            if (hero.contains("affixes") && hero["affixes"].is_array()) {
                std::set<std::pair<std::string, std::string>> dualPairs;
                for (const auto& af : hero["affixes"]) {
                    if (!af.is_object() || !af.contains("changes") || !af["changes"].is_array()) continue;
                    std::vector<std::string> abs;
                    for (const auto& ch : af["changes"]) {
                        if (!ch.is_object() || !ch.contains("ability") || !ch["ability"].is_string()) continue;
                        std::string aid = ch["ability"].get<std::string>();
                        if (std::find(abs.begin(), abs.end(), aid) == abs.end()) abs.push_back(std::move(aid));
                    }
                    if (abs.size() >= 2) dualPairs.insert({abs[0], abs[1]});
                }
                for (const auto& [ab1, ab2] : dualPairs) {
                    auto it1 = heroAbilIcons.find(ab1);
                    auto it2 = heroAbilIcons.find(ab2);
                    if (it1 == heroAbilIcons.end() || it2 == heroAbilIcons.end()) continue;
                    RgbaImage a1 = ResizeBgra(it1->second, 69, 69);
                    RgbaImage a2 = ResizeBgra(it2->second, 69, 69);
                    RgbaImage dual;
                    dual.w = 69;
                    dual.h = 69;
                    dual.bgra.resize((size_t)69 * 69 * 4, 0);
                    // Left 35px [0..34] of [15..84] comes from a1 columns [24..58] (centered in left 50px slot);
                    // Right 34px [35..68] of [15..84] comes from a2 columns [9..42] (centered in right 50px slot).
                    for (int r = 0; r < 69; r++) {
                        uint8_t* dst = dual.bgra.data() + (size_t)r * 69 * 4;
                        const uint8_t* s1 = a1.bgra.data() + ((size_t)r * 69 + 24) * 4;
                        const uint8_t* s2 = a2.bgra.data() + ((size_t)r * 69 + 9) * 4;
                        memcpy(dst, s1, (size_t)35 * 4);
                        memcpy(dst + (size_t)35 * 4, s2, (size_t)34 * 4);
                    }
                    AppendBankEntry(dual, ab1, bank, tmp);
                    AppendBankEntry(dual, ab1, bankCursed, tmp);
                }
            }
        }
    }
    // Decode each PNG ONCE (cuts startup WIC decode by 3x!) and filter out orphan Act-I PNGs not in db.Items()!
    std::vector<uint8_t> item44Bgr;
    auto addItemImage = [&](const RgbaImage& im, const std::string& itemId) {
        const size_t prevInvCnt = itemInv.ids.size();
        AppendBankEntry(im, itemId, itemInv, tmp);
        if (itemInv.ids.size() > prevInvCnt) {
            RgbaImage rz44 = ResizeBgra(im, 44, 32);
            const size_t base = item44Bgr.size();
            item44Bgr.resize(base + (size_t)44 * 32 * 3);
            for (int k = 0; k < 44 * 32; k++) {
                item44Bgr[base + (size_t)k * 3 + 0] = rz44.bgra[(size_t)k * 4 + 0];
                item44Bgr[base + (size_t)k * 3 + 1] = rz44.bgra[(size_t)k * 4 + 1];
                item44Bgr[base + (size_t)k * 3 + 2] = rz44.bgra[(size_t)k * 4 + 2];
            }
        }
        AppendBankEntry(im, itemId, itemInvCd, tmp);
        AppendBankEntry(im, itemId, item35, tmp);
        AppendBankEntry(im, itemId, item44, tmp);
        AppendGrayBankEntry(im, itemId, item44Gray, tmp);
        AppendBankEntry(im, itemId, item56, tmp);
    };
    auto addDotaItemImage = [&](const RgbaImage& im, const std::string& itemId) {
        const size_t prevCnt = dotaItemInv.ids.size();
        AppendBankEntry(im, itemId, dotaItemInv, tmp);
        if (dotaItemInv.ids.size() > prevCnt) {
            RgbaImage rz44 = ResizeBgra(im, 44, 32);
            const size_t base = dotaItem44Bgr.size();
            dotaItem44Bgr.resize(base + (size_t)44 * 32 * 3);
            for (int k = 0; k < 44 * 32; k++) {
                dotaItem44Bgr[base + (size_t)k * 3 + 0] = rz44.bgra[(size_t)k * 4 + 0];
                dotaItem44Bgr[base + (size_t)k * 3 + 1] = rz44.bgra[(size_t)k * 4 + 1];
                dotaItem44Bgr[base + (size_t)k * 3 + 2] = rz44.bgra[(size_t)k * 4 + 2];
            }
        }
        AppendGrayBankEntry(im, itemId, dotaItemBp, tmp);
        AppendBankEntry(im, itemId, dotaItemStash, tmp);
    };
    for (const auto& p : SortedPngs(dir / "items")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        const bool inDc = !kIgnoreInv.count(stem) && (!db || db->FindItem(stem) || stem == "item_precious_egg");
        const DotaItemDef* dotaDef = db ? db->FindDotaItem(stem) : nullptr;
        const bool reuseDota = dotaDef && dotaDef->cdn_image.rfind("/icons/items/", 0) == 0;
        if (!inDc && !reuseDota) continue;
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        if (inDc) addItemImage(im, stem);
        if (reuseDota) addDotaItemImage(im, stem);
    }
    const size_t baseItem44Count = item44.ids.size();
    for (const auto& p : SortedPngs(dir / "item_states")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        auto sep = stem.find("__");
        std::string itemId = (sep == std::string::npos) ? stem : stem.substr(0, sep);
        const bool inDc = !kIgnoreInv.count(itemId) && (!db || db->FindItem(itemId));
        const bool inDota = db && db->FindDotaItem(itemId) != nullptr;
        if (!inDc && !inDota) continue;
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        if (inDc) addItemImage(im, itemId);
        if (inDota) addDotaItemImage(im, itemId);
    }
    if (db && !db->DotaItems().empty()) {
        for (const auto& p : SortedPngs(dir / "dota_items")) {
            std::string stem = WideToUtf8(p.stem().wstring());
            auto sep = stem.find("__");
            std::string itemId = (sep == std::string::npos) ? stem : stem.substr(0, sep);
            if (!db->FindDotaItem(itemId)) continue;
            RgbaImage im;
            if (!DecodeImageFile(p, im, false)) continue;
            addDotaItemImage(im, itemId);
        }
    }
    std::set<std::string> baseHeroFiles;
    for (const auto& p : SortedPngs(dir / "heroes")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        auto sep = stem.find("__");
        std::string heroId = (sep == std::string::npos) ? stem : stem.substr(0, sep);
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        if (sep == std::string::npos) baseHeroFiles.insert(heroId);
        AppendBankEntry(im, heroId, hero76, tmp);
        AppendBankEntry(im, heroId, hero68, tmp);
        AppendBankEntry(im, heroId, hero56, tmp);
        AppendGrayBankEntry(im, heroId, heroDead76, tmp);
        AppendGrayBankEntry(im, heroId, heroLocked68, tmp);
    }
    for (const auto& p : SortedPngs(dir / "hero_mini")) {
        std::string heroId = WideToUtf8(p.stem().wstring());
        if (db && !db->FindHero(heroId)) continue;
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        // Alpha-composite straight RGBA mini-icon onto exact Valve tooltip background #181d20 -> BGR(32, 29, 24)
        for (size_t i = 0; i < (size_t)im.w * im.h; i++) {
            uint8_t* px = im.bgra.data() + i * 4;
            float a = px[3] / 255.0f;
            px[0] = (uint8_t)std::lround(px[0] * a + 32.0f * (1.0f - a));
            px[1] = (uint8_t)std::lround(px[1] * a + 29.0f * (1.0f - a));
            px[2] = (uint8_t)std::lround(px[2] * a + 24.0f * (1.0f - a));
            px[3] = 255;
        }
        AppendBankEntry(im, heroId, heroMiniColor, tmp);
        AppendGrayBankEntry(im, heroId, heroMiniGray, tmp);
    }
    for (const auto& p : SortedPngs(dir / "souvenirs")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        // Valve renders rectangular 88x64 item textures (e.g. Frostburn Skull, Riftshadow Crystal, Shopkeeper's Favor)
        // inside circular souvenir medallions using stretch-to-cover-preserve-aspect (center-cropped square!).
        RgbaImage sq = CenterCropSquare(im);
        AppendBankEntry(sq, stem, souv40, tmp);
        AppendBankEntry(sq, stem, souv30, tmp);
        AppendBankEntry(sq, stem, souv30Cd, tmp);
        AppendBankEntry(sq, stem, souvenirAugs, tmp);
        AppendBankEntry(sq, stem, souvenirAugsCursed, tmp);
    }

    // Event icons composited onto dark card-top gradient RGB(12, 34, 30) -> BGR(30, 34, 12)
    evFull.w = 52; evFull.h = 52; evFull.dim = 52 * 52 * 3;
    evInner.w = 28; evInner.h = 28; evInner.dim = 28 * 28 * 3;
    auto evDir = dir / "events";
    std::error_code ec;
    if (std::filesystem::exists(evDir, ec)) {
        std::vector<std::filesystem::path> pngs;
        for (const auto& de : std::filesystem::directory_iterator(evDir, ec))
            if (de.is_regular_file(ec) && !ec && de.path().extension() == L".png") pngs.push_back(de.path());
        std::sort(pngs.begin(), pngs.end());
        std::vector<float> vf(evFull.dim), vi(evInner.dim);
        for (const auto& p : pngs) {
            RgbaImage im;
            if (!DecodeImageFile(p, im, false)) continue;
            // Composite straight alpha over BGR(30, 34, 12) (exact top of #0B1D1D -> #194035 wood card!)
            for (size_t i = 0; i < (size_t)im.w * im.h; i++) {
                uint8_t* px = im.bgra.data() + i * 4;
                float a = px[3] / 255.0f;
                px[0] = (uint8_t)std::lround(px[0] * a + 30.0f * (1.0f - a));
                px[1] = (uint8_t)std::lround(px[1] * a + 34.0f * (1.0f - a));
                px[2] = (uint8_t)std::lround(px[2] * a + 12.0f * (1.0f - a));
                px[3] = 255;
            }
            std::string stem = WideToUtf8(p.stem().wstring());
            if (stem == "evt_stat_bonus" || stem == "evt_extra_charge" ||
                stem == "evt_support_all" || stem == "evt_support_adjacent")
                AppendBankEntry(im, stem, itemAugs, tmp);
            if (stem == "evt_leave") {
                AppendBankEntry(im, stem, evLeave40, tmp);
                continue;
            }
            if (im.w > (int)(im.h * 1.15f)) {
                // Rectangular 88x64 item icon (precious_egg, unwavering_condition, socket tools, tome)
                AppendBankEntry(im, stem, evItem56, tmp);
                if (stem.rfind("evt_tool_", 0) == 0) {
                    AppendBankEntry(im, stem, shopTools35, tmp);
                    AppendBankEntry(im, stem, shopTools44, tmp);
                }
            }
            RgbaImage rz = ResizeBgra(im, 52, 52);
            for (int i = 0; i < 52 * 52; i++) {
                vf[i * 3 + 0] = (float)rz.bgra[i * 4 + 0];
                vf[i * 3 + 1] = (float)rz.bgra[i * 4 + 1];
                vf[i * 3 + 2] = (float)rz.bgra[i * 4 + 2];
            }
            int k = 0;
            for (int y = 12; y < 40; y++) {
                for (int x = 12; x < 40; x++) {
                    const uint8_t* px = rz.bgra.data() + ((size_t)y * 52 + x) * 4;
                    vi[k++] = (float)px[0];
                    vi[k++] = (float)px[1];
                    vi[k++] = (float)px[2];
                }
            }
            if (!NormalizeZeroMean(vf.data(), evFull.dim) || !NormalizeZeroMean(vi.data(), evInner.dim)) continue;
            evFull.ids.push_back(stem);
            evFull.mat.insert(evFull.mat.end(), vf.begin(), vf.end());
            evInner.ids.push_back(stem);
            evInner.mat.insert(evInner.mat.end(), vi.begin(), vi.end());
            if (stem.rfind("evt_random_augment", 0) == 0) {
                AppendBankEntry(im, stem, randAug52, tmp);
                AppendBankEntry(im, stem, randAug62, tmp);
                AppendBankEntry(im, stem, randAug38, tmp);
                AppendBankEntry(im, stem, randAug28, tmp);
            }
        }
    }

    std::unordered_map<std::string, std::vector<float>> norm44;
    for (size_t i = 0; i < baseItem44Count; i++) {
        norm44[item44.ids[i]].assign(item44.mat.begin() + (ptrdiff_t)i * item44.dim,
                                     item44.mat.begin() + (ptrdiff_t)(i + 1) * item44.dim);
    }

    std::vector<float> goldAtlas;
    std::vector<uint8_t> gbytes;
    if (ReadFileBytes(GoldDigitsPath(), gbytes) && gbytes.size() == 10 * 192 * sizeof(float)) {
        goldAtlas.resize(10 * 192);
        memcpy(goldAtlas.data(), gbytes.data(), gbytes.size());
    }

    std::vector<float> splashyAtlas;
    std::vector<uint8_t> sbytes;
    constexpr size_t kSplashyBankBytes = (size_t)12 * 156 * 16 * sizeof(float);
    if (ReadFileBytes(SplashyStatsPath(), sbytes) && !sbytes.empty() && (sbytes.size() % kSplashyBankBytes) == 0) {
        splashyAtlas.resize(sbytes.size() / sizeof(float));
        memcpy(splashyAtlas.data(), sbytes.data(), sbytes.size());
    }

    // Optional 6 official Dark Carnival sideshow minimap overviews (48x48 PNG -> 24x24 raw BGR floats)
    std::vector<SideshowMinimapTemplate> sideshowMinimaps;
    auto ssDir = dir / "sideshows";
    if (std::filesystem::exists(ssDir, ec)) {
        for (const auto& p : SortedPngs(ssDir)) {
            RgbaImage im;
            if (!DecodeImageFile(p, im, false)) continue;
            RgbaImage rz = ResizeBgra(im, 24, 24);
            SideshowMinimapTemplate tmpl;
            tmpl.id = WideToUtf8(p.stem().wstring());
            tmpl.bgr.resize(24 * 24 * 3);
            for (int i = 0; i < 24 * 24; i++) {
                tmpl.bgr[(size_t)i * 3 + 0] = (float)rz.bgra[(size_t)i * 4 + 0];
                tmpl.bgr[(size_t)i * 3 + 1] = (float)rz.bgra[(size_t)i * 4 + 1];
                tmpl.bgr[(size_t)i * 3 + 2] = (float)rz.bgra[(size_t)i * 4 + 2];
            }
            sideshowMinimaps.push_back(std::move(tmpl));
        }
    }

    {
        std::lock_guard<std::mutex> lk(bankMu_);
        item_inv_ = std::move(itemInv);
        item_inv_cd_ = std::move(itemInvCd);
        item_44_bgr_ = std::move(item44Bgr);
        dota_item_inv_ = std::move(dotaItemInv);
        dota_item_44_bgr_ = std::move(dotaItem44Bgr);
        dota_item_bp_ = std::move(dotaItemBp);
        dota_item_stash_ = std::move(dotaItemStash);
        item_35_ = std::move(item35);
        item_44_ = std::move(item44);
        item_44_gray_ = std::move(item44Gray);
        item_56_ = std::move(item56);
        hero_76_ = std::move(hero76);
        hero_68_ = std::move(hero68);
        hero_56_ = std::move(hero56);
        hero_dead_76_ = std::move(heroDead76);
        hero_locked_68_ = std::move(heroLocked68);
        hero_mini_color_ = std::move(heroMiniColor);
        hero_mini_gray_ = std::move(heroMiniGray);
        souv_40_ = std::move(souv40);
        souv_30_ = std::move(souv30);
        souv_30_cd_ = std::move(souv30Cd);
        shop_tools_35_ = std::move(shopTools35);
        shop_tools_44_ = std::move(shopTools44);
        ability_augments_ = std::move(abilityAugs);
        ability_augments_cursed_ = std::move(abilityAugsCursed);
        shop_text_ = std::move(shopText);
        item_augments_ = std::move(itemAugs);
        souvenir_augments_ = std::move(souvenirAugs);
        souvenir_augments_cursed_ = std::move(souvenirAugsCursed);
        event_full_ = std::move(evFull);
        event_inner_ = std::move(evInner);
        event_leave_40_ = std::move(evLeave40);
        event_item_56_ = std::move(evItem56);
        rand_aug_52_ = std::move(randAug52);
        rand_aug_62_ = std::move(randAug62);
        rand_aug_38_ = std::move(randAug38);
        rand_aug_28_ = std::move(randAug28);
        item_44_norm_ = std::move(norm44);
        gold_atlas_ = std::move(goldAtlas);
        splashy_atlas_ = std::move(splashyAtlas);
        sideshow_minimaps_ = std::move(sideshowMinimaps);
        has_last_hash_ = false;
        auto checkBank = [&](const json& objects, const TemplateBank& bank, const std::string& group) {
            std::set<std::string> loaded(bank.ids.begin(), bank.ids.end());
            for (const auto& entry : objects.items()) {
                if (group == "items" && kIgnoreInv.count(entry.key())) continue;
                if (!loaded.contains(entry.key()) && missing.empty()) missing = group + "/" + entry.key() + ".png";
            }
        };
        if (db && db->loaded) {
            checkBank(db->Items(), item_44_, "items");
            for (const auto& entry : db->Heroes().items()) {
                if (!baseHeroFiles.contains(entry.key()) && missing.empty())
                    missing = "heroes/" + entry.key() + ".png";
            }
            checkBank(db->Souvenirs(), souv_40_, "souvenirs");
        } else
            missing = "dark_carnival_db.json";
        if (missing.empty() && (event_full_.ids.empty() || event_leave_40_.ids.empty())) missing = "icons/events";
        if (missing.empty() && gold_atlas_.size() != 10 * 192) missing = "gold_digits.bin";
        if (missing.empty() && splashy_atlas_.size() != 48 * 156 * 16) missing = "splashy_stats.bin";
        std::string manifestText;
        if (missing.empty() && ReadFileString(dir.parent_path() / "manifest.json", manifestText)) {
            auto manifest = json::parse(manifestText, nullptr, false);
            if (!manifest.is_object() || !manifest.contains("files") || !manifest["files"].is_object())
                missing = "manifest.json";
            else {
                std::set<std::string> events(event_full_.ids.begin(), event_full_.ids.end());
                events.insert(event_leave_40_.ids.begin(), event_leave_40_.ids.end());
                events.insert(event_item_56_.ids.begin(), event_item_56_.ids.end());
                for (const auto& file : manifest["files"].items()) {
                    if (file.key().starts_with("icons/events/") && !events.contains(std::filesystem::path(file.key()).stem().string())) {
                        missing = file.key();
                        break;
                    }
                }
            }
        }
        resourceError_ = missing;
        bool complete = missing.empty();
        ready_.store(complete, std::memory_order_release);
        if (!complete) LogError("Missing or unreadable vision resource: " + missing);
    }

    double ms = (MonotonicSec() - t0) * 1000.0;
    LogInfo("LocalBitmapVision (C++ SIMD) loaded " + std::to_string(item_44_.ids.size()) + " items, " +
            std::to_string(hero_68_.ids.size()) + " heroes, " + std::to_string(souv_40_.ids.size()) +
            " souvenirs in " + std::to_string((int)ms) + "ms");
}

void LocalBitmapVision::ResetFrameCache() {
    std::lock_guard lock(bankMu_);
    has_last_hash_ = false;
    last_frame_hash_ = 0;
}

LocalDetection LocalBitmapVision::Analyze(const RgbaImage& rawImg, const GameDatabase& db, bool allowFrameSkip) {
    double t0 = MonotonicSec();
    LocalDetection det;
    if (!Ready() || rawImg.empty()) return det;


    // Frame-diff short-circuit: skip identical frames in <0.1 ms!
    std::lock_guard lock(bankMu_);
    uint64_t fhash = allowFrameSkip ? ComputeFrameHash(rawImg) : 0;
    if (allowFrameSkip && has_last_hash_ && fhash == last_frame_hash_) {
        det = lastDetection_;
        det.skipped_unchanged = true;
        det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
        return det;
    }
    auto remember = [&] { if (allowFrameSkip) { last_frame_hash_ = fhash; has_last_hash_ = true; lastDetection_ = det; } };

    RgbaImage img = CanonicalizeTo1280x788(rawImg);

    // 0. Normal Dota 2 (5v5 Ranked / Unranked / Turbo) fast path:
    //    Immediately isolate standard 5v5 matches from all Dark Carnival detectors, and read live Net Worth!
    if (IsNormalDota5v5Hud(rawImg)) {
        det.screen_type = "dota5v5";
        det.dota5v5.active = true;
        det.needs_ai_fallback = false;

        // Gold sits left of the Courier/Shop launcher buttons (canonical x=1062..1122, cleanly left of coin at x=1122)
        float gConf = 0.0f;
        int gDigs = 0;
        // Tight Y crop [755..776] stays strictly inside Dota 2's golden Quickbuy-ready border at y=752/779!
        det.dota5v5.gold = ReadGoldBox(img, 1062, 755, 60, 21, 0, gold_atlas_, gConf, &gDigs);
        det.gold = det.dota5v5.gold;

        const int invX0 = DetectDota5v5InventoryX0(img);
        const int invDx = invX0 - 692;
        det.dota5v5.hero_dead = DetectDota5v5Dead(img, invDx);
        det.dota5v5.courier_has_items = DetectDota5v5CourierBadge(rawImg);
        det.dota5v5.stash_visible = DetectDota5v5StashVisible(rawImg);

        // Verify the player's own 6-slot hero inventory is visible (guard against selecting creeps/towers)
        bool hasHeroInvBar = false;
        {
            float tpMn = 0, tpSd = 0;
            uint8_t tpMx = 0;
            PatchStats(img, invX0 + 150, 742, std::min(img.w, invX0 + 186), std::min(img.h, 782), tpMn, tpSd, tpMx);
            hasHeroInvBar = (tpSd >= 14.0f && tpMx >= 55);
        }
        det.dota5v5.inspecting_other = !hasHeroInvBar;

        const float pp = (float)rawImg.h / 788.0f;
        constexpr float kCxCanon = 1280.0f * ((0.50f - 0.19f) / 0.68f);
        const float centerX = (float)rawImg.w * (rawImg.compacted_ultrawide ? (kCxCanon / 1280.0f) : 0.5f);
        const float canonLeftRaw = centerX - kCxCanon * pp;

        auto makeDetectedItem = [&](const std::string& id, int slot, float score,
                                    float rawX0, float rawY0, float rawW, float rawH) {
            DetectedDotaItem di;
            di.id = id;
            di.slot = slot;
            di.score = score;
            if (const auto* def = db.FindDotaItem(id)) {
                di.unit_cost = def->unit_cost;
                if (def->stackable && id != "item_ward_observer" && id != "item_tpscroll") {
                    di.charges = ReadItemStackCount(rawImg, rawX0, rawY0, rawW, rawH, gold_atlas_);
                    di.total_cost = di.unit_cost * di.charges;
                } else {
                    di.charges = 1;
                    di.total_cost = def->cost;
                }
            }
            return di;
        };

        int bx = 0, by = 0;
        bool hasInvScepter = false, hasInvShard = false;
        if (hasHeroInvBar && !dota_item_inv_.ids.empty()) {
            // 1. 6 Inventory slots (with dynamic CD-digit-resilient matching)
            for (int row = 0; row < 2; row++) {
                for (int col = 0; col < 3; col++) {
                    int x = invX0 + col * 48;
                    int y = 689 + row * 35;
                    const int slotIdx = row * 3 + col;
                    float mn = 0, sd = 0;
                    uint8_t mx = 0;
                    PatchStats(img, x + 4, y + 8, x + 40, y + 30, mn, sd, mx);
                    if (sd < 16.0f && mx < 80) continue;

                    // Measure slot saturation & center white CD digits so stateful tracker can preserve items on CD!
                    int cdBright1px = 0, cdFlash1px = 0, satSum = 0, satTot = 0;
                    for (int py = y + 7; py <= y + 26 && py < img.h; py++) {
                        const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                        for (int px = x + 10; px <= x + 34 && px < img.w; px++) {
                            int Hh, S, V;
                            BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], Hh, S, V);
                            satSum += S;
                            satTot++;
                            if (py >= y + 10 && py <= y + 23 && px >= x + 13 && px <= x + 31) {
                                if (V >= 150 && S <= 60) cdBright1px++;
                                if (V >= 175 && S <= 55) cdFlash1px++;
                            }
                        }
                    }
                    const float meanSat = satTot > 0 ? (float)satSum / (float)satTot : 0.0f;
                    const bool pureGrayscaleCd = (sd >= 16.0f && mx >= 55 && meanSat < 20.0f);
                    const bool looksDimCd = pureGrayscaleCd ||
                                            ((sd >= 16.0f && mx >= 55) &&
                                             (cdBright1px >= 4 || (meanSat < 48.0f && mn < 95.0f)));
                    det.dota5v5.inv_slot_occupied_cd[slotIdx] = looksDimCd;
                    // Every active Dota 2 item icon has meanSat >= 35; a pure grayscale slot (meanSat < 20) is ALWAYS
                    // a radial CD / backpack-CD / disabled icon — never run RGB matching on it (prevents Abyssal/Pipe FPs)!
                    if (pureGrayscaleCd) continue;
                    if (sd < 22.0f && mx < 120) continue;

                    std::string iid, iid2;
                    float sc = 0.0f, sc2 = 0.0f;
                    MatchPatch(img, x, y, dota_item_inv_, 4, 2, iid, sc, bx, by, &sc2, &iid2);

                    const int cdBright = (cdFlash1px + 2) / 4;
                    bool accepted = (!iid.empty() && sc >= 0.66f);
                    const bool isBrightFlash = (cdBright >= 24 && mn >= 110.0f);
                    if (sc < 0.78f && (cdBright1px >= 6 || mn < 84.0f || isBrightFlash) && !dota_item_44_bgr_.empty()) {
                        std::string bestCdId;
                        float bestCdSc = -1.0f, secondCdSc = -1.0f;
                        MatchDynamicCooldownSlot(img, x, y, dota_item_inv_.ids, dota_item_44_bgr_,
                                                 bestCdId, bestCdSc, secondCdSc, isBrightFlash);
                        const float cdMargin = bestCdSc - secondCdSc;
                        if (!bestCdId.empty()) {
                            const bool hasCdDigits = (cdBright1px >= 6 && !isBrightFlash);
                            const bool allowOverride = !accepted ||
                                                       (isBrightFlash && bestCdSc >= std::max(0.78f, sc + 0.03f) && cdMargin >= 0.06f) ||
                                                       (hasCdDigits && bestCdSc >= sc + 0.05f && cdMargin >= 0.055f) ||
                                                       (!isBrightFlash && bestCdSc >= sc + 0.08f && cdMargin >= 0.06f);
                            const float minCdSc = isBrightFlash ? 0.78f : (hasCdDigits ? 0.80f : 0.82f);
                            const float minCdMargin = 0.060f;
                            if (bestCdSc >= minCdSc && cdMargin >= minCdMargin && allowOverride) {
                                iid = bestCdId;
                                sc = bestCdSc;
                                accepted = true;
                            } else if (!accepted && !isBrightFlash && bestCdId == iid && bestCdSc >= 0.66f && sc >= 0.62f && cdMargin >= 0.045f) {
                                sc = bestCdSc;
                                accepted = true;
                            }
                        }
                    }
                    if (accepted) {
                        auto di = makeDetectedItem(iid, slotIdx, sc,
                                                   canonLeftRaw + (float)x * pp, (float)y * pp, 44.0f * pp, 32.0f * pp);
                        if (iid == "item_ultimate_scepter" || iid == "item_ultimate_scepter_2") hasInvScepter = true;
                        if (iid == "item_aghanims_shard") hasInvShard = true;
                        det.dota5v5.visible_inv_value += di.total_cost;
                        det.dota5v5.inventory.push_back(std::move(di));
                    }
                }
            }

            // 2. 3 Backpack slots (desaturated grayscale slots directly underneath inventory row 1)
            if (!dota_item_bp_.ids.empty()) {
                for (int col = 0; col < 3; col++) {
                    int x = invX0 + col * 48 + 3;
                    int y = 759;
                    float mn = 0, sd = 0;
                    uint8_t mx = 0;
                    PatchStats(img, x + 3, y + 3, x + 35, std::min(img.h, y + 20), mn, sd, mx);
                    if (sd < 16.0f || mx < 58) continue;
                    std::string bid;
                    float bsc = -1.0f;
                    MatchGrayPatch(img, x, y, dota_item_bp_, 4, 1, bid, bsc);
                    if (!bid.empty() && bsc >= 0.68f) {
                        auto di = makeDetectedItem(bid, col, bsc,
                                                   canonLeftRaw + (float)x * pp, (float)y * pp, 38.0f * pp, 23.0f * pp);
                        if (bid == "item_ultimate_scepter" || bid == "item_ultimate_scepter_2") hasInvScepter = true;
                        if (bid == "item_aghanims_shard") hasInvShard = true;
                        det.dota5v5.visible_backpack_value += di.total_cost;
                        det.dota5v5.backpack.push_back(std::move(di));
                    }
                }
            }

            // 3. Consumed Aghanim's Shard / Scepter Blessing indicator
            DetectHudAghs(img, invDx, det.dota5v5.has_scepter, det.dota5v5.has_shard);
            if (det.dota5v5.has_shard && !hasInvShard) det.dota5v5.visible_buff_value += db.DotaShardCost();
            if (det.dota5v5.has_scepter && !hasInvScepter) det.dota5v5.visible_buff_value += db.DotaScepterBlessingCost();
        }

        // 4. 6 Stash slots (ТАЙНИК panel above bottom-right Quickbuy when visible)
        if (det.dota5v5.stash_visible && !dota_item_stash_.ids.empty() && !rawImg.compacted_ultrawide) {
            float sx0 = (float)rawImg.w - 206.0f * pp;
            float sy0 = (float)rawImg.h - 134.0f * pp;
            float sx1 = (float)rawImg.w - 6.0f * pp;
            float sy1 = (float)rawImg.h - 104.0f * pp;
            if (sx0 >= 0 && sy0 >= 0 && sx1 <= rawImg.w && sy1 <= rawImg.h) {
                RgbaImage strip;
                strip.w = 200;
                strip.h = 30;
                strip.bgra.resize((size_t)200 * 30 * 4, 0);
                BlitResampleSubrect(rawImg, sx0, sy0, sx1, sy1, strip, 0, 0, 200, 30);
                for (int col = 0; col < 6; col++) {
                    int x = 13 + col * 31;
                    int y = 6;
                    float mn = 0, sd = 0;
                    uint8_t mx = 0;
                    PatchStats(strip, x + 2, y + 2, x + 24, y + 17, mn, sd, mx);
                    if (sd < 20.0f || mx < 72) continue;
                    std::string sid;
                    float ssc = -1.0f;
                    int sbx = 0, sby = 0;
                    MatchPatch(strip, x, y, dota_item_stash_, 3, 1, sid, ssc, sbx, sby);
                    if (!sid.empty() && ssc >= 0.72f) {
                        auto di = makeDetectedItem(sid, col, ssc,
                                                   sx0 + (float)sbx * pp, sy0 + (float)sby * pp, 26.0f * pp, 19.0f * pp);
                        if (sid == "item_ultimate_scepter" || sid == "item_ultimate_scepter_2") hasInvScepter = true;
                        if (sid == "item_aghanims_shard") hasInvShard = true;
                        det.dota5v5.visible_stash_value += di.total_cost;
                        det.dota5v5.stash.push_back(std::move(di));
                    }
                }
            }
        }

        if (det.dota5v5.gold >= 0) {
            det.dota5v5.visible_net_worth = det.dota5v5.gold + det.dota5v5.visible_inv_value +
                                            det.dota5v5.visible_backpack_value + det.dota5v5.visible_stash_value +
                                            det.dota5v5.visible_buff_value;
        }
        det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
        remember();
        return det;
    }

    // 1. Hero (top-left slot 0: Valve LocalPlayer ui-scale 108% -> 76x43 @ (116,5)) + Allies (slots 1..3: 56x32)
    int bx = 0, by = 0;
    MatchPatch(img, 116, 5, hero_76_, 2, 2, det.hero_id, det.hero_score, bx, by);
    {
        std::string rId; float rSc = -1.0f; int rx = bx, ry = by;
        MatchPatch(img, bx, by, hero_76_, 1, 1, rId, rSc, rx, ry);
        if (rSc > det.hero_score) { det.hero_id = std::move(rId); det.hero_score = rSc; bx = rx; by = ry; }
    }
    if (det.hero_score >= 0.70f && det.hero_score < 0.80f) {
        // Marginal portrait match (e.g. 0.70-0.77 on autumn trees or HUD-less outro): require an actual Dark Carnival HUD!
        float dummyGoldConf = 0.0f;
        if (DetectHudLives(img) < 0 && ReadGold(img, gold_atlas_, dummyGoldConf) < 0) {
            det.hero_id.clear();
            det.hero_score = 0.0f;
        }
    }
    bool heroDead = false;
    if (det.hero_score < 0.70f) {
        det.hero_id.clear();
        // Death recovery: dead hero portrait turns grayscale with a white respawn timer in the center!
        float pMn = 0, pSd = 0; uint8_t pMx = 0;
        PatchStats(img, 116, 5, 192, 48, pMn, pSd, pMx);
        if (pSd >= 16.0f && pMx >= 60) {
            float satSum = 0.0f; int satCnt = 0;
            for (int py = 11; py < 37; py += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                for (int px = 120; px < 188; px += 2) {
                    int H, S, V;
                    BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], H, S, V);
                    satSum += (float)S; satCnt++;
                }
            }
            if (satCnt > 0 && (satSum / (float)satCnt) < 38.0f) {
                // Require an actual in-game HUD (hearts or bottom gold) so HUD-less sideshow cinematics
                // (e.g. Big Top Brawl outro trees) can never falsely match a grayscale dead hero portrait!
                float dummyGoldConf = 0.0f;
                if (DetectHudLives(img, true) >= 0 || ReadGold(img, gold_atlas_, dummyGoldConf) >= 0) {
                    std::string deadId; float deadSc = -1.0f;
                    MatchGrayPatch(img, 116, 5, hero_dead_76_, 3, 1, deadId, deadSc);
                    if (!deadId.empty() && deadSc >= 0.68f) {
                        det.hero_id = deadId;
                        det.hero_score = deadSc;
                        heroDead = true;
                    }
                }
            }
        }
    }

    // 1b. When NOT in an active match (menu / pre-game), check Strange Exchange 8x8 screen & Strategy Hero Select (<1 ms!)
    bool exchangeHasHeroPanel = false;
    if (det.hero_id.empty() && DetectStrangeExchange(rawImg, db, det, &exchangeHasHeroPanel)) {
        // Also scan the left-panel 6x3 "HEROES" unlock grid on Main Menu Strange Exchange (absent in pre-game lobby popup!)
        if (exchangeHasHeroPanel && !rawImg.compacted_ultrawide && rawImg.h >= 360 && rawImg.w >= 640 && !hero_locked_68_.ids.empty()) {
            const float sy = (float)rawImg.h / 1080.0f;
            const float aspect = (float)rawImg.w / (float)rawImg.h;
            // Exact Valve CSS (page_dark_carnival_blessings.vcss_c): leftMargin=260(21:9)|90(16:9)|30(16:10), +34px inner pad
            const float leftMargin = (aspect >= 1.95f) ? 260.0f : (aspect >= 1.70f ? 90.0f : 30.0f);
            const float xStart = leftMargin + 34.0f;
            static constexpr float kHeroRowY[3] = {282.0f, 323.0f, 365.0f};
            constexpr float kPitchX = 57.6f;
            constexpr float kSlotW = 50.0f;
            constexpr float kSlotH = 33.3f;
            std::set<std::string> seenLocked;
            for (int r = 0; r < 3; r++) {
                int y0 = (int)std::lround(kHeroRowY[r] * sy);
                int sh = std::max(10, (int)std::lround(kSlotH * sy));
                if (y0 < 0 || y0 + sh > rawImg.h) continue;
                for (int c = 0; c < 6; c++) {
                    int x0 = (int)std::lround((xStart + (float)c * kPitchX) * sy);
                    int sw = std::max(14, (int)std::lround(kSlotW * sy));
                    if (x0 < 0 || x0 + sw > rawImg.w) continue;
                    // Locked heroes have saturation=0, brightness=0.3, wash-color=(223,215,255) -> non-lavender vivid == 0.000
                    int vividPx = 0, totPx = 0;
                    for (int y = y0 + 2; y < y0 + sh - 2; y++) {
                        const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                        for (int x = x0 + 2; x < x0 + sw - 2; x++) {
                            int b = rp[x * 4 + 0], g = rp[x * 4 + 1], rd = rp[x * 4 + 2];
                            int mx = std::max({rd, g, b});
                            int mn = std::min({rd, g, b});
                            bool lav = (b >= rd && rd >= g - 6 && (float)(b - g) < ((float)mx * 0.38f + 10.0f));
                            if ((mx - mn) >= 24 && mx >= 55 && !lav) vividPx++;
                            totPx++;
                        }
                    }
                    if (totPx <= 0 || (float)vividPx / (float)totPx >= 0.08f) continue;  // Unlocked (colored)
                    // Match grayscale portrait against hero_locked_68_ (scale-preserving crop with +-2px search pad!)
                    const int pxPad = std::max(1, (int)std::lround((float)sw * 2.0f / 68.0f));
                    const int pyPad = std::max(1, (int)std::lround((float)sh * 2.0f / 38.0f));
                    int cx0 = std::max(0, x0 - pxPad), cy0 = std::max(0, y0 - pyPad);
                    int cx1 = std::min(rawImg.w, x0 + sw + pxPad), cy1 = std::min(rawImg.h, y0 + sh + pyPad);
                    int cw = cx1 - cx0, ch = cy1 - cy0;
                    RgbaImage crop;
                    crop.w = cw; crop.h = ch;
                    crop.bgra.resize((size_t)cw * ch * 4);
                    for (int y = 0; y < ch; y++) {
                        memcpy(crop.bgra.data() + (size_t)y * cw * 4,
                               rawImg.bgra.data() + ((size_t)(cy0 + y) * rawImg.w + cx0) * 4, (size_t)cw * 4);
                    }
                    int tw = std::max(68, (int)std::lround((float)cw * 68.0f / (float)sw));
                    int th = std::max(38, (int)std::lround((float)ch * 38.0f / (float)sh));
                    RgbaImage sm = ResizeBgra(crop, tw, th);
                    std::string hid; float hsc = -1.0f;
                    MatchGrayPatch(sm, (tw - 68) / 2, (th - 38) / 2, hero_locked_68_, 2, 1, hid, hsc);
                    if (!hid.empty() && hsc >= 0.52f && !seenLocked.count(hid)) {
                        seenLocked.insert(hid);
                        DetectedHeroSlot hs;
                        hs.hero_id = hid;
                        hs.norm_x = ((float)x0 + sw * 0.5f) / (float)rawImg.w;
                        hs.norm_y = ((float)y0 + sh * 0.5f) / (float)rawImg.h;
                        hs.norm_w = (float)sw / (float)rawImg.w;
                        hs.norm_h = (float)sh / (float)rawImg.h;
                        hs.available = false;
                        det.strange_exchange_locked_heroes.push_back(std::move(hs));
                    }
                }
            }
        }
        if (exchangeHasHeroPanel && !rawImg.compacted_ultrawide) {
            if (DetectHeroChallengeTooltip(rawImg, hero_mini_color_, hero_mini_gray_, det.hero_challenge_won)) {
                det.hero_challenge_detected = true;
            }
        }
        det.screen_type = "strange_exchange";
        det.needs_ai_fallback = false;
        det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
        remember();
        return det;
    }

    // Also detect the 31-hero Achievement tooltip even if it occludes >12 nodes of the 8x8 grid on 16:9/16:10
    // or when the user uploads a cropped screenshot of the tooltip!
    if (det.hero_id.empty() && !rawImg.compacted_ultrawide &&
        DetectHeroChallengeTooltip(rawImg, hero_mini_color_, hero_mini_gray_, det.hero_challenge_won)) {
        det.hero_challenge_detected = true;
        det.strange_exchange_detected = true;
        det.strange_exchange_has_grid = false;
        det.screen_type = "strange_exchange";
        det.needs_ai_fallback = false;
        det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
        remember();
        return det;
    }

    if (det.hero_id.empty() && !rawImg.compacted_ultrawide && rawImg.h >= 360 && rawImg.w >= 640) {
        const float s = (float)rawImg.h / 788.0f;

        // 1. Check Pre-lock Hero Pick / Draft screen FIRST (so clicking a hero to preview before locking stays in hero_pick!)
        // Exact Valve CSS from dota_hud_dark_carnival_hero_select.vcss_c across 21:9, 16:9, and 16:10.
        {
            const float sy = (float)rawImg.h / 1080.0f;
            const float aspect = (float)rawImg.w / (float)rawImg.h;
            const float cx0 = (float)rawImg.w * 0.5f;

            // Confirm no bottom-center in-game HUD (check BOTH green HP bar AND blue Mana bar across full bar span
            // so low-HP or dead combat frames never leak into hero_pick!).
            int botHp = 0, botHpTot = 0, botMp = 0, botMpTot = 0;
            int hpy0 = std::clamp((int)(0.90f * rawImg.h), 0, rawImg.h);
            int hpy1 = std::clamp((int)(0.955f * rawImg.h), hpy0, rawImg.h);
            int mpy0 = std::clamp((int)(0.945f * rawImg.h), 0, rawImg.h);
            int mpy1 = std::clamp((int)(0.990f * rawImg.h), mpy0, rawImg.h);
            int hpx0 = std::clamp((int)(0.36f * rawImg.w), 0, rawImg.w);
            int hpx1 = std::clamp((int)(0.60f * rawImg.w), hpx0, rawImg.w);
            for (int y = hpy0; y < hpy1; y += 2) {
                const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                for (int x = hpx0; x < hpx1; x += 4) {
                    if ((int)rp[x * 4 + 1] > 110 && (int)rp[x * 4 + 1] - (int)rp[x * 4 + 2] > 35) botHp++;
                    botHpTot++;
                }
            }
            for (int y = mpy0; y < mpy1; y += 2) {
                const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                for (int x = hpx0; x < hpx1; x += 4) {
                    int Hh, S, V;
                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], Hh, S, V);
                    if (Hh >= 96 && Hh <= 128 && S >= 75 && V >= 75) botMp++;
                    botMpTot++;
                }
            }
            const bool noBotHp = (botHpTot > 0 && (float)botHp / (float)botHpTot < 0.04f) &&
                                 (botMpTot > 0 && (float)botMp / (float)botMpTot < 0.04f);

            std::vector<std::string> groups[4];
            if (noBotHp && db.Heroes().is_object() && !db.Heroes().empty()) {
                for (auto it = db.Heroes().begin(); it != db.Heroes().end(); ++it) {
                    std::string attr = it.value().value("attribute", "");
                    int gi = (attr == "str") ? 0 : (attr == "agi" ? 1 : (attr == "int" ? 2 : 3));
                    groups[gi].push_back(it.key());
                }
                for (int g = 0; g < 4; g++) std::sort(groups[g].begin(), groups[g].end());
            }

            if (noBotHp && !groups[0].empty() && !groups[1].empty() && !groups[2].empty() && !groups[3].empty()) {
                const float cardW = (aspect >= 1.95f) ? 60.0f : (aspect >= 1.70f ? 52.0f : 48.0f);
                const float cardM = (aspect < 1.70f) ? 1.0f : 2.0f;
                const float colM = (aspect >= 1.95f) ? 16.0f : 8.0f;
                const float pitch = cardW + 2.0f * cardM;
                const float randTot = 106.0f;
                float totalW = randTot;
                for (int g = 0; g < 4; g++) totalW += (float)groups[g].size() * pitch + 2.0f * colM;

                float xCur = cx0 - totalW * 0.5f * sy;
                const int orbY = (int)std::lround(843.0f * sy);
                const int orbRad = std::max(4, (int)std::lround(12.0f * sy));
                const int cardY0 = std::clamp((int)std::lround(859.0f * sy), 0, rawImg.h - 2);
                const int cardY1 = std::clamp((int)std::lround(943.0f * sy), cardY0 + 2, rawImg.h);

                int orbsHit = 0;
                bool boundsOk = true;
                std::vector<DetectedHeroSlot> cards;
                cards.reserve(32);

                for (int g = 0; g < 4; g++) {
                    xCur += colM * sy;
                    int ox = (int)std::lround(xCur + 16.0f * sy);
                    if (ox - orbRad < 0 || ox + orbRad >= rawImg.w || orbY - orbRad < 0 || orbY + orbRad >= rawImg.h) {
                        boundsOk = false;
                        break;
                    }
                    int oRed = 0, oGrn = 0, oCyn = 0, oTot = 0;
                    for (int y = orbY - orbRad; y <= orbY + orbRad; y++) {
                        const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                        for (int x = ox - orbRad; x <= ox + orbRad; x++) {
                            int H, S, V;
                            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                            if ((H <= 14 || H >= 166) && S >= 110 && V >= 90) oRed++;
                            if (H >= 38 && H <= 78 && S >= 100 && V >= 90) oGrn++;
                            if (H >= 86 && H <= 122 && S >= 100 && V >= 90) oCyn++;
                            oTot++;
                        }
                    }
                    float rf = (oTot > 0) ? (float)oRed / (float)oTot : 0.0f;
                    float gf = (oTot > 0) ? (float)oGrn / (float)oTot : 0.0f;
                    float cf = (oTot > 0) ? (float)oCyn / (float)oTot : 0.0f;
                    bool hit = (g == 0) ? (rf >= 0.14f && gf < 0.06f && cf < 0.06f)
                             : (g == 1) ? (gf >= 0.14f && rf < 0.06f)
                             : (g == 2) ? (cf >= 0.14f && rf < 0.06f)
                                        : (rf >= 0.025f && cf >= 0.025f && (rf + gf + cf) >= 0.10f);
                    if (hit) orbsHit++;

                    for (size_t ci = 0; ci < groups[g].size(); ci++) {
                        float cxCard = xCur + ((float)ci + 0.5f) * pitch * sy;
                        int x0 = std::clamp((int)std::lround(cxCard - cardW * 0.5f * sy), 0, rawImg.w - 2);
                        int x1 = std::clamp((int)std::lround(cxCard + cardW * 0.5f * sy), x0 + 2, rawImg.w);
                        int cxMid = (x0 + x1) / 2;
                        int cyMid = (cardY0 + cardY1) / 2;
                        int lockPad = std::max(4, (int)std::lround(11.0f * sy));
                        int vividPx = 0, totPx = 0;
                        for (int y = cardY0 + 3; y < cardY1 - 3; y++) {
                            const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                            for (int x = x0 + 3; x < x1 - 3; x++) {
                                if (std::abs(x - cxMid) <= lockPad && std::abs(y - cyMid) <= lockPad) continue;
                                int b = rp[x * 4 + 0], gv = rp[x * 4 + 1], rd = rp[x * 4 + 2];
                                int mx = std::max({rd, gv, b});
                                int mn = std::min({rd, gv, b});
                                bool lav = (b >= rd && rd >= gv - 6 && (float)(b - gv) < ((float)mx * 0.38f + 10.0f));
                                if ((mx - mn) >= 28 && mx >= 55 && !lav) vividPx++;
                                totPx++;
                            }
                        }
                        bool avail = (totPx > 0 && (float)vividPx / (float)totPx >= 0.055f);
                        DetectedHeroSlot hs;
                        hs.hero_id = groups[g][ci];
                        hs.norm_x = cxCard / (float)rawImg.w;
                        hs.norm_y = (0.5f * (float)(cardY0 + cardY1)) / (float)rawImg.h;
                        hs.norm_w = (cardW * sy) / (float)rawImg.w;
                        hs.norm_h = (float)(cardY1 - cardY0) / (float)rawImg.h;
                        hs.available = avail;
                        cards.push_back(std::move(hs));
                    }
                    xCur += ((float)groups[g].size() * pitch + colM) * sy;
                }

                // Require >= 3 of 4 exact-position colored attribute orbs (resilient if hovering col 0 obscures 1 orb!)
                if (boundsOk && orbsHit >= 3 && !cards.empty()) {
                    det.hero_pick_detected = true;
                    det.screen_type = "hero_pick";
                    det.hero_pick_cards = std::move(cards);
                    // Read already-picked teammates from the 4 top-left slots (.DarkCarnivalTeamPlayers)
                    const float shift16x10 = (aspect < 1.70f) ? -24.8f : 0.0f;
                    static const float kStratPortX[4] = {86.0f, 176.0f, 268.0f, 358.0f};
                    for (int p = 0; p < 4; p++) {
                        int px0 = std::clamp((int)std::lround((kStratPortX[p] + shift16x10 - 3.0f) * s), 0, rawImg.w - 8);
                        int py0 = std::clamp((int)std::lround(2.0f * s), 0, rawImg.h - 8);
                        int pw = std::max(16, (int)std::lround(88.0f * s));
                        int ph = std::max(10, (int)std::lround(50.0f * s));
                        if (px0 + pw > rawImg.w || py0 + ph > rawImg.h) continue;
                        RgbaImage crop; crop.w = pw; crop.h = ph; crop.bgra.resize((size_t)pw * ph * 4);
                        for (int r = 0; r < ph; r++)
                            memcpy(crop.bgra.data() + (size_t)r * pw * 4, rawImg.bgra.data() + ((size_t)(py0 + r) * rawImg.w + px0) * 4, (size_t)pw * 4);
                        RgbaImage sm = ResizeBgra(crop, 74, 44);
                        std::string aid; float asc = -1.0f; int ox = 0, oy = 0;
                        MatchPatch(sm, 3, 3, hero_68_, 3, 1, aid, asc, ox, oy);
                        if (!aid.empty() && asc >= 0.50f &&
                            std::find(det.ally_ids.begin(), det.ally_ids.end(), aid) == det.ally_ids.end()) {
                            det.ally_ids.push_back(aid);
                            for (auto& hc : det.hero_pick_cards) {
                                if (hc.hero_id == aid) hc.available = false;
                            }
                        }
                    }
                    det.needs_ai_fallback = false;
                    det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
                    remember();
                    return det;
                }
            }
        }

        // 2. Post-lock Strategy / Hero Select screen (Hor+ left-anchored HP/Mana bars + 4 ability icons + 4 top-left hero portraits!)
        int hpHit = 0, hpTot = 0, mpHit = 0, mpTot = 0;
        int bx0 = std::clamp((int)std::lround(72.0f * s), 0, rawImg.w);
        int bx1 = std::clamp((int)std::lround(260.0f * s), bx0, rawImg.w);
        for (int y = std::clamp((int)std::lround(378.0f * s), 0, rawImg.h); y < std::clamp((int)std::lround(394.0f * s), 0, rawImg.h); y += 2) {
            const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
            for (int x = bx0; x < bx1; x += 4) {
                int H, S, V; BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if (H >= 40 && H <= 76 && S >= 75 && V >= 75) hpHit++;
                hpTot++;
            }
        }
        for (int y = std::clamp((int)std::lround(402.0f * s), 0, rawImg.h); y < std::clamp((int)std::lround(418.0f * s), 0, rawImg.h); y += 2) {
            const uint8_t* rp = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
            for (int x = bx0; x < bx1; x += 4) {
                int H, S, V; BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if (H >= 96 && H <= 122 && S >= 85 && V >= 80) mpHit++;
                mpTot++;
            }
        }
        if (hpTot > 0 && mpTot > 0 && (float)hpHit / hpTot >= 0.48f && (float)mpHit / mpTot >= 0.48f) {
            // Identify local hero from the 4 Q/W/E/R ability icons right above the HP bar!
            // Probe both the compact 6-slot layout (29c icons @ 123, 156.5, 189.5, 223) and the wider 4/5-slot layout (34c icons @ 132, 170, 208, 246).
            struct StratLayout { float xs[4]; float ay; float cropSz; float pad; };
            static constexpr StratLayout kStratLayouts[2] = {
                {{123.0f, 156.5f, 189.5f, 223.0f}, 341.5f, 36.0f, 3.5f},
                {{132.0f, 170.0f, 208.0f, 246.0f}, 341.0f, 42.0f, 4.0f},
            };
            std::string pickedHero; int bestV = 0; float bestS = 0.0f;
            for (const auto& lay : kStratLayouts) {
                std::unordered_map<std::string, int> votes;
                std::unordered_map<std::string, float> scoreSum;
                for (int k = 0; k < 4; k++) {
                    int ax0 = std::clamp((int)std::lround((lay.xs[k] - lay.pad) * s), 0, rawImg.w - 8);
                    int ay0 = std::clamp((int)std::lround(lay.ay * s), 0, rawImg.h - 8);
                    int aw = std::max(10, (int)std::lround(lay.cropSz * s));
                    if (ax0 + aw > rawImg.w || ay0 + aw > rawImg.h) continue;
                    RgbaImage crop; crop.w = aw; crop.h = aw; crop.bgra.resize((size_t)aw * aw * 4);
                    for (int r = 0; r < aw; r++)
                        memcpy(crop.bgra.data() + (size_t)r * aw * 4, rawImg.bgra.data() + ((size_t)(ay0 + r) * rawImg.w + ax0) * 4, (size_t)aw * 4);
                    RgbaImage sm = ResizeBgra(crop, 30, 30);
                    std::string bestHid; float bestAsc = -1.0f;
                    for (const auto& [hid, bank] : ability_augments_) {
                        std::string aid; float asc = -1.0f; int ox = 0, oy = 0;
                        MatchPatch(sm, 3, 3, bank, 3, 1, aid, asc, ox, oy);
                        if (asc > bestAsc) { bestAsc = asc; bestHid = hid; }
                    }
                    if (!bestHid.empty() && bestAsc >= 0.70f) {
                        votes[bestHid]++;
                        scoreSum[bestHid] += bestAsc;
                    }
                }
                for (const auto& [hid, v] : votes) {
                    if (v > bestV || (v == bestV && scoreSum[hid] > bestS)) {
                        bestV = v; bestS = scoreSum[hid]; pickedHero = hid;
                    }
                }
                if (bestV >= 4) break;
            }
            if (bestV >= 2 && !pickedHero.empty()) {
                det.hero_id = pickedHero;
                det.hero_score = bestS / (float)bestV;
                det.screen_type = "hero_select";
                // Detect up to 3 allies from top-left 4 strategy portraits!
                static const float kStratPortX[4] = {86.0f, 176.0f, 268.0f, 358.0f};
                for (int p = 0; p < 4; p++) {
                    int px0 = std::clamp((int)std::lround((kStratPortX[p] - 3.0f) * s), 0, rawImg.w - 8);
                    int py0 = std::clamp((int)std::lround(2.0f * s), 0, rawImg.h - 8);
                    int pw = std::max(16, (int)std::lround(88.0f * s));
                    int ph = std::max(10, (int)std::lround(50.0f * s));
                    if (px0 + pw > rawImg.w || py0 + ph > rawImg.h) continue;
                    RgbaImage crop; crop.w = pw; crop.h = ph; crop.bgra.resize((size_t)pw * ph * 4);
                    for (int r = 0; r < ph; r++)
                        memcpy(crop.bgra.data() + (size_t)r * pw * 4, rawImg.bgra.data() + ((size_t)(py0 + r) * rawImg.w + px0) * 4, (size_t)pw * 4);
                    RgbaImage sm = ResizeBgra(crop, 74, 44);
                    std::string aid; float asc = -1.0f; int ox = 0, oy = 0;
                    MatchPatch(sm, 3, 3, hero_68_, 3, 1, aid, asc, ox, oy);
                    if (!aid.empty() && asc >= 0.50f && aid != det.hero_id &&
                        std::find(det.ally_ids.begin(), det.ally_ids.end(), aid) == det.ally_ids.end()) {
                        det.ally_ids.push_back(aid);
                    }
                }
                det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
                remember();
                return det;
            }
        }
    }

    // 1b-fallback. Occlusion/alt-skin resilience: if top-left slot 0 portrait is obscured (e.g. wide Discord voice
    // overlay or unextracted cosmetic portrait) while an active in-game bottom HUD (green HP / blue MP bar) is visible,
    // recover hero_id from the bottom Q/W/E/R ability icons (supporting both 4-slot 42x42 and 5-slot 38x38 layouts).
    if (det.hero_id.empty() && !ability_augments_.empty()) {
        float pMn = 0, pSd = 0; uint8_t pMx = 0;
        PatchStats(img, 116, 5, 192, 48, pMn, pSd, pMx);
        if (pSd >= 16.0f && pMx >= 60) {
            int hpGrn = 0, hpTot = 0, mpBlu = 0, mpTot = 0;
            for (int y = 742; y < 760; y += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = 462; x < 648; x += 4) {
                    int H, S, V;
                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                    if (H >= 38 && H <= 80 && S >= 75 && V >= 70) hpGrn++;
                    hpTot++;
                }
            }
            for (int y = 762; y < 778; y += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = 462; x < 648; x += 4) {
                    int H, S, V;
                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                    if (H >= 96 && H <= 126 && S >= 80 && V >= 75) mpBlu++;
                    mpTot++;
                }
            }
            bool hasBottomHud = (hpTot > 0 && (float)hpGrn / (float)hpTot >= 0.20f) ||
                                (mpTot > 0 && (float)mpBlu / (float)mpTot >= 0.20f);
            if (hasBottomHud) {
                struct AbilityBarLayout { int xs[4]; int y; int sz; };
                static constexpr AbilityBarLayout kBars[2] = {
                    {{460, 510, 560, 610}, 684, 42},  // 4-ability HUD
                    {{460, 508, 556, 604}, 691, 38},  // 5-ability HUD (Timbersaw, Troll, etc.)
                };
                std::string bestHero;
                float bestScore = 0.0f;
                int bestVotes = 0;
                for (const auto& bar : kBars) {
                    std::unordered_map<std::string, int> votes;
                    std::unordered_map<std::string, float> peak;
                    std::unordered_map<std::string, float> peakMargin;
                    for (int s = 0; s < 4; s++) {
                        int ax = bar.xs[s], ay = bar.y, sz = bar.sz;
                        if (ax < 0 || ay < 0 || ax + sz > img.w || ay + sz > img.h) continue;
                        float mn = 0, sd = 0; uint8_t mx = 0;
                        PatchStats(img, ax + 3, ay + 3, ax + sz - 3, ay + sz - 3, mn, sd, mx);
                        if (sd < 20.0f || mx < 70) continue;
                        RgbaImage crop;
                        crop.w = sz; crop.h = sz;
                        crop.bgra.resize((size_t)sz * sz * 4);
                        for (int r = 0; r < sz; r++) {
                            memcpy(crop.bgra.data() + (size_t)r * sz * 4,
                                   img.bgra.data() + ((size_t)(ay + r) * img.w + ax) * 4, (size_t)sz * 4);
                        }
                        RgbaImage sm = ResizeBgra(crop, 24, 24);
                        std::string slotHero; float slotBest = -1.0f, slotSecond = -1.0f;
                        for (const auto& [hid, bank] : ability_augments_) {
                            std::string aid; float asc = -1.0f; int ox = 0, oy = 0;
                            MatchPatch(sm, 0, 0, bank, 0, 1, aid, asc, ox, oy);
                            if (asc > slotBest) {
                                slotSecond = slotBest;
                                slotBest = asc;
                                slotHero = hid;
                            } else if (asc > slotSecond) {
                                slotSecond = asc;
                            }
                        }
                        if (!slotHero.empty() && slotBest >= 0.74f) {
                            votes[slotHero]++;
                            if (slotBest > peak[slotHero]) {
                                peak[slotHero] = slotBest;
                                peakMargin[slotHero] = slotBest - std::max(0.0f, slotSecond);
                            }
                        }
                    }
                    std::string candHero; int candVotes = 0; float candPeak = 0.0f, candMargin = 0.0f;
                    for (const auto& [hid, v] : votes) {
                        if (v > candVotes || (v == candVotes && peak[hid] > candPeak)) {
                            candVotes = v; candPeak = peak[hid]; candMargin = peakMargin[hid]; candHero = hid;
                        }
                    }
                    bool accepted = !candHero.empty() &&
                                    (candVotes >= 2 || (candPeak >= 0.85f && candMargin >= 0.12f));
                    if (accepted && (candVotes > bestVotes || (candVotes == bestVotes && candPeak > bestScore))) {
                        bestHero = candHero;
                        bestVotes = candVotes;
                        bestScore = candPeak;
                    }
                }
                if (!bestHero.empty()) {
                    det.hero_id = bestHero;
                    det.hero_score = bestScore;
                }
            }
        }
    }

    if (!det.hero_id.empty()) {
        static const int kAllyX[3] = {190, 244, 298};
        for (int ax : kAllyX) {
            std::string aid;
            float asc = 0.0f;
            MatchPatch(img, ax, 5, hero_56_, 2, 2, aid, asc, bx, by);
            {
                std::string rId; float rSc = -1.0f; int rx = bx, ry = by;
                MatchPatch(img, bx, by, hero_56_, 1, 1, rId, rSc, rx, ry);
                if (rSc > asc) { aid = std::move(rId); asc = rSc; bx = rx; by = ry; }
            }
            if (!aid.empty() && asc >= 0.68f && aid != det.hero_id &&
                std::find(det.ally_ids.begin(), det.ally_ids.end(), aid) == det.ally_ids.end()) {
                det.ally_ids.push_back(aid);
            }
        }
    }

    // 1c. Sideshow & Mystery Box detection (works on BOTH raw uncompacted 16:9/21:9 AND compacted frames!)
    //     When Sideshow is active, muted inventory behind iron bars must NOT corrupt run_state,
    //     and Mystery Shuffle triggers our dedicated 60 FPS tracker!
    bool bossInvBarsMuted = false;
    if (!det.hero_id.empty()) {
        // Signal A: Left Sideshow scoreboard panel (raw uncompacted frames: Hor+ x=[0.02..0.24]*H, y=[0.11..0.54]*H)
        // Must verify BOTH the dark opaque scoreboard card AND resolution-scaled gold coin pixels,
        // otherwise a 12px gold particle on 1440p/4K falsely triggers sideshow_big_top_brawl during normal rooms/Backstage!
        float goldScoreFrac = 0.0f;
        bool hasLeftPanel = false;
        if (!rawImg.compacted_ultrawide && rawImg.h >= 240 && rawImg.w >= 320) {
            int px0 = std::clamp((int)(0.025f * rawImg.h), 0, rawImg.w);
            int px1 = std::clamp((int)(0.235f * rawImg.h), px0, rawImg.w);
            int py0 = std::clamp((int)(0.180f * rawImg.h), 0, rawImg.h);
            int py1 = std::clamp((int)(0.460f * rawImg.h), py0, rawImg.h);
            int pStep = std::max(2, rawImg.h / 180);
            int pDark = 0, pVeryDark = 0, pTot = 0;
            for (int y = py0; y < py1; y += pStep) {
                const uint8_t* row = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                for (int x = px0; x < px1; x += pStep) {
                    int mx = std::max({(int)row[x * 4 + 0], (int)row[x * 4 + 1], (int)row[x * 4 + 2]});
                    if (mx <= 62) pDark++;
                    if (mx <= 42) pVeryDark++;
                    pTot++;
                }
            }
            if (pTot > 0) {
                float darkFrac = (float)pDark / (float)pTot;
                float vdarkFrac = (float)pVeryDark / (float)pTot;
                // Measured across all 6 Dark Carnival sideshows: darkFrac = 0.83..0.91, vdarkFrac = 0.76..0.86
                hasLeftPanel = (darkFrac >= 0.68f && vdarkFrac >= 0.52f);
            }

            if (hasLeftPanel) {
                int gx0 = std::clamp((int)(0.180f * rawImg.h), 0, rawImg.w);
                int gx1 = std::clamp((int)(0.238f * rawImg.h), gx0, rawImg.w);
                int gy0 = std::clamp((int)(0.225f * rawImg.h), 0, rawImg.h);
                int gy1 = std::clamp((int)(0.355f * rawImg.h), gy0, rawImg.h);
                int gStep = std::max(1, rawImg.h / 540);
                int goldScorePx = 0, goldTot = 0;
                for (int y = gy0; y < gy1; y += gStep) {
                    const uint8_t* row = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                    for (int x = gx0; x < gx1; x += gStep) {
                        int H, S, V;
                        BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                        if (H >= 15 && H <= 36 && S >= 95 && V >= 140) goldScorePx++;
                        goldTot++;
                    }
                }
                if (goldTot > 0) goldScoreFrac = (float)goldScorePx / (float)goldTot;
            }
        }
        // Signal B: Canonical muted inventory (desaturated gray behind iron bars) + top-center dark maroon Sideshow banner
        const int ssInvX0 = DetectInventoryX0(img);
        float maxInvSat = 0.0f;
        int invContrastSlots = 0;
        for (int row = 0; row < 2; row++) {
            for (int col = 0; col < 3; col++) {
                int sx = ssInvX0 + col * 48, sy = 689 + row * 35;
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, sx + 6, sy + 6, sx + 40, sy + 32, mn, sd, mx);
                if (sd >= 16.0f && mx >= 50) {
                    invContrastSlots++;
                    float sSum = 0.0f; int sCnt = 0;
                    for (int y = sy + 6; y < sy + 32; y += 2) {
                        const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                        for (int x = sx + 6; x < sx + 40; x += 2) {
                            int H, S, V;
                            BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                            sSum += (float)S; sCnt++;
                        }
                    }
                    if (sCnt > 0) maxInvSat = std::max(maxInvSat, sSum / (float)sCnt);
                }
            }
        }
        // Top-center Sideshow/Backstage maroon ribbon (x=518..648, y=6..40 around canonical center 583.5)
        int bannerDark = 0, bannerGoldRim = 0, bannerTot = 0;
        for (int y = 6; y < 38; y += 2) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = 524; x < 644; x += 2) {
                int H, S, V;
                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if (V <= 52) bannerDark++;
                if (H >= 12 && H <= 36 && S >= 50 && V >= 100) bannerGoldRim++;
                bannerTot++;
            }
        }
        bool hasTopBanner = (bannerTot > 0 && (float)bannerDark / bannerTot >= 0.48f && bannerGoldRim >= 10);
        bool invMuted = (invContrastSlots >= 2 && maxInvSat < 82.0f);
        // Boss fear/item-mute bars (e.g. Ringmaster fear): all 4-6 occupied slots desaturated under vertical iron bars
        bossInvBarsMuted = (invContrastSlots >= 4 && maxInvSat < 95.0f);
        // Measured across all 6 sideshows: goldScoreFrac = 0.013..0.045 (resolution-independent!)
        bool hasScoreboard = hasLeftPanel && (goldScoreFrac >= 0.0085f);

        // Final Boss arena HP bar guard: thick crimson bar at top-center (canonical x=384..784, y=110..150 -> ~0.25 red vs <=0.03 in sideshows!)
        bool hasBossHpBar = false;
        if (hasTopBanner && !hasScoreboard) {
            int brPx = 0, brTot = 0;
            for (int y = 110; y < 150 && y < img.h; y += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = 384; x < 784 && x < img.w; x += 2) {
                    int H, S, V;
                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                    if ((H <= 10 || H >= 168) && S >= 110 && V >= 85) brPx++;
                    brTot++;
                }
            }
            hasBossHpBar = (brTot > 0 && (float)brPx / (float)brTot >= 0.12f);
        }

        // Mystery Box 6x4 arena check (works on 16:9/16:10/21:9, raw or compacted!):
        // Probe the 24 canonical Hor+ grid slots for either warm sand reveal tiles OR warm golden box lids on dark swamp floor!
        int mbSlotHits = 0;
        if (hasTopBanner && (hasScoreboard || invMuted)) {
            static constexpr float kRowY[4] = {0.1213f, 0.2313f, 0.3694f, 0.5485f};
            static constexpr float kRowDx[4] = {0.1552f, 0.1746f, 0.1970f, 0.2265f};
            static constexpr float kTileDy[4] = {0.060f, 0.071f, 0.084f, 0.097f};
            constexpr float kCx = 583.53f;
            for (int r = 0; r < 4; r++) {
                int ly = (int)std::lround(kRowY[r] * 788.0f);
                int ty = (int)std::lround((kRowY[r] + kTileDy[r]) * 788.0f);
                float dx = kRowDx[r] * 788.0f;
                for (int c = 0; c < 6; c++) {
                    int px = (int)std::lround(kCx + (c - 2.5f) * dx);
                    int warmLid = 0, warmTile = 0;
                    for (int y = std::max(0, ly - 10); y < std::min(img.h, ly + 10); y += 2) {
                        const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                        for (int x = std::max(0, px - 14); x < std::min(img.w, px + 14); x += 2) {
                            uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], rd = rp[x * 4 + 2];
                            if (rd > 95 && g > 80 && (int)rd - (int)b > 18 && (int)g - (int)b > 10 && (int)rd - (int)g < 45) warmLid++;
                        }
                    }
                    for (int y = std::max(0, ty - 14); y < std::min(img.h, ty + 14); y += 2) {
                        const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                        for (int x = std::max(0, px - 16); x < std::min(img.w, px + 16); x += 2) {
                            uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], rd = rp[x * 4 + 2];
                            if (rd > 100 && g > 88 && (int)rd - (int)b > 22 && (int)g - (int)b > 14) warmTile++;
                        }
                    }
                    if (warmLid >= 18 || warmTile >= 16) mbSlotHits++;
                }
            }
        }
        // Primary 6/6 sideshow classifier: match the official Valve arena minimap overview!
        // Works identically across all 4 languages, all heroes, and EVERY phase (intro, reveal, shuffle, opening, outro),
        // AND eliminates false positives in normal combat rooms where gold popups flash over a dark left background.
        bool minimapEvaluated = false;
        bool minimapMatched = false;
        if (!sideshow_minimaps_.empty() && !rawImg.compacted_ultrawide && rawImg.h >= 240 && rawImg.w >= 320 &&
            hasTopBanner && (hasScoreboard || invMuted)) {
            struct MinimapCandidate {
                int x0, y0, sz;
            };
            const int stdSz = (int)std::lround(0.1847f * rawImg.h);
            const int xlSz = (int)std::lround(0.2110f * rawImg.h);
            const int padX = (int)std::lround(0.0112f * rawImg.h);
            const int stdY = (int)std::lround(0.8041f * rawImg.h);
            const int xlY = (int)std::lround(0.7775f * rawImg.h);
            const MinimapCandidate cands[4] = {
                {padX, stdY, stdSz},                         // Bottom-left standard
                {padX, xlY, xlSz},                           // Bottom-left extra-large
                {rawImg.w - padX - stdSz, stdY, stdSz},      // Bottom-right standard (dota_hud_flip 1)
                {rawImg.w - padX - xlSz, xlY, xlSz},         // Bottom-right extra-large
            };

            float cropBgr[24 * 24 * 3];
            uint8_t keepViewport[24 * 24];
            uint8_t keepNoHero[24 * 24];
            float bestSc = -2.0f;
            float bestSecondSc = -2.0f;
            float bestStd = 0.0f;
            std::string bestId;

            for (const auto& c : cands) {
                if (c.sz < 24 || c.x0 < 0 || c.y0 < 0 || c.x0 + c.sz > rawImg.w || c.y0 + c.sz > rawImg.h) continue;
                double sumAll = 0.0, sumSqAll = 0.0;
                int keepVpCnt = 0, keepNoHeroCnt = 0;
                for (int dy = 0; dy < 24; dy++) {
                    float fy = (float)c.y0 + ((float)dy + 0.5f) * ((float)c.sz / 24.0f) - 0.5f;
                    int y0 = std::clamp((int)std::floor(fy), 0, rawImg.h - 1);
                    int y1 = std::clamp(y0 + 1, 0, rawImg.h - 1);
                    float wy = std::clamp(fy - (float)y0, 0.0f, 1.0f);
                    const uint8_t* r0 = rawImg.bgra.data() + (size_t)y0 * rawImg.w * 4;
                    const uint8_t* r1 = rawImg.bgra.data() + (size_t)y1 * rawImg.w * 4;
                    for (int dx = 0; dx < 24; dx++) {
                        float fx = (float)c.x0 + ((float)dx + 0.5f) * ((float)c.sz / 24.0f) - 0.5f;
                        int x0 = std::clamp((int)std::floor(fx), 0, rawImg.w - 1);
                        int x1 = std::clamp(x0 + 1, 0, rawImg.w - 1);
                        float wx = std::clamp(fx - (float)x0, 0.0f, 1.0f);
                        const uint8_t* p00 = r0 + (size_t)x0 * 4;
                        const uint8_t* p10 = r0 + (size_t)x1 * 4;
                        const uint8_t* p01 = r1 + (size_t)x0 * 4;
                        const uint8_t* p11 = r1 + (size_t)x1 * 4;
                        int idx = dy * 24 + dx;
                        for (int ch = 0; ch < 3; ch++) {
                            float top = p00[ch] * (1.0f - wx) + p10[ch] * wx;
                            float bot = p01[ch] * (1.0f - wx) + p11[ch] * wx;
                            float v = top * (1.0f - wy) + bot * wy;
                            cropBgr[idx * 3 + ch] = v;
                            sumAll += v;
                            sumSqAll += (double)v * v;
                        }
                        float b = cropBgr[idx * 3 + 0], g = cropBgr[idx * 3 + 1], r = cropBgr[idx * 3 + 2];
                        int H, S, V;
                        BgrToHsv((uint8_t)std::clamp(b, 0.0f, 255.0f),
                                 (uint8_t)std::clamp(g, 0.0f, 255.0f),
                                 (uint8_t)std::clamp(r, 0.0f, 255.0f), H, S, V);
                        // Mask out Dota's bright neon-green minimap camera viewport trapezoid
                        bool vp = !(g > 130.0f && (g - r) > 35.0f && (g - b) > 25.0f);
                        // Additionally mask bright saturated hero/ping dots over dark arenas (e.g. Balance Act)
                        bool nh = vp && !(S > 115 && V > 105);
                        keepViewport[idx] = vp ? 1 : 0;
                        keepNoHero[idx] = nh ? 1 : 0;
                        if (vp) keepVpCnt++;
                        if (nh) keepNoHeroCnt++;
                    }
                }
                const double nCh = 24.0 * 24.0 * 3.0;
                double meanAll = sumAll / nCh;
                float patchStd = (float)std::sqrt(std::max(0.0, sumSqAll / nCh - meanAll * meanAll));
                if (patchStd < 10.0f) continue;

                const uint8_t* keepMask = (keepNoHeroCnt >= 120) ? keepNoHero : keepViewport;
                const bool useMask = (keepNoHeroCnt >= 120) || (keepVpCnt >= 150);
                float cBest = -2.0f, cSecond = -2.0f;
                std::string cBestId;
                for (const auto& tmpl : sideshow_minimaps_) {
                    if (tmpl.bgr.size() != 24 * 24 * 3) continue;
                    double sA = 0.0, sB = 0.0;
                    int cnt = 0;
                    for (int i = 0; i < 24 * 24; i++) {
                        if (useMask && !keepMask[i]) continue;
                        sA += cropBgr[i * 3 + 0] + cropBgr[i * 3 + 1] + cropBgr[i * 3 + 2];
                        sB += tmpl.bgr[i * 3 + 0] + tmpl.bgr[i * 3 + 1] + tmpl.bgr[i * 3 + 2];
                        cnt += 3;
                    }
                    if (cnt < 30) continue;
                    double mA = sA / cnt, mB = sB / cnt;
                    double dot = 0.0, nA = 0.0, nB = 0.0;
                    for (int i = 0; i < 24 * 24; i++) {
                        if (useMask && !keepMask[i]) continue;
                        for (int ch = 0; ch < 3; ch++) {
                            double da = (double)cropBgr[i * 3 + ch] - mA;
                            double dbv = (double)tmpl.bgr[i * 3 + ch] - mB;
                            dot += da * dbv;
                            nA += da * da;
                            nB += dbv * dbv;
                        }
                    }
                    double den = std::sqrt(nA * nB);
                    float sc = (den > 1e-6) ? (float)(dot / den) : -1.0f;
                    if (sc > cBest) {
                        cSecond = cBest;
                        cBest = sc;
                        cBestId = tmpl.id;
                    } else if (sc > cSecond) {
                        cSecond = sc;
                    }
                }
                if (cBest > bestSc) {
                    bestSc = cBest;
                    bestSecondSc = cSecond;
                    bestStd = patchStd;
                    bestId = std::move(cBestId);
                }
            }

            if (bestStd >= 10.0f) {
                minimapEvaluated = true;
                const float minMinimapSc = (hasScoreboard && hasTopBanner) ? 0.30f : 0.38f;
                if (bestSc >= minMinimapSc && (bestSc - bestSecondSc) >= 0.14f) {
                    minimapMatched = true;
                    det.sideshow_detected = true;
                    if (bestId == "mystery_box") det.sideshow_mystery_box = true;
                    else if (bestId == "hero_cannonball") det.sideshow_hero_cannonball = true;
                    else if (bestId == "rolling_globe") det.sideshow_rolling_globe = true;
                    else if (bestId == "unicycle_derby") det.sideshow_unicycle = true;
                    else if (bestId == "balance_act") det.sideshow_balance_act = true;
                    else if (bestId == "big_top_brawl") det.sideshow_big_top_brawl = true;
                }
            }
        }

        if (!minimapMatched) {
            if (minimapEvaluated && !(hasScoreboard && hasTopBanner && invMuted)) {
                // Real Dota minimap is visible and did NOT match any of the 6 official sideshow arenas:
                // suppress normal combat and Final Boss ("ВЫХОД НА БИС") false positives!
                // Never activate Mystery Box without BOTH hasScoreboard and !hasBossHpBar when a live non-sideshow minimap is visible.
                det.sideshow_detected = (hasScoreboard && invMuted && hasTopBanner && mbSlotHits >= 16 && !hasBossHpBar);
                det.sideshow_mystery_box = det.sideshow_detected;
            } else {
                det.sideshow_detected = (hasScoreboard && hasTopBanner) || (!hasBossHpBar && invMuted && hasTopBanner && mbSlotHits >= 12);

                // Fallback classifier when minimap templates are unavailable (e.g. compacted ultrawide or synthetic fixtures):
                //   - Hero Cannonball: UNIQUELY 4 coin rows (+40, +250, -100, +400).
                //   - Rolling Globe:   2 coin rows (+30, +200) + muted inventory + empty W/E/R sockets (separates from Big Top Brawl!).
                //   - Mystery Shuffle: 3 coin rows (+500, +150, +400) + 6x4 box/tile grid.
                int coinRows = 0;
                if (det.sideshow_detected && hasScoreboard && !rawImg.compacted_ultrawide && rawImg.h >= 240 && rawImg.w >= 320) {
                    int cx0 = std::clamp((int)(0.212f * rawImg.h), 0, rawImg.w);
                    int cx1 = std::clamp((int)(0.244f * rawImg.h), cx0, rawImg.w);
                    int cy0 = std::clamp((int)(0.248f * rawImg.h), 0, rawImg.h);
                    int cy1 = std::clamp((int)(0.372f * rawImg.h), cy0, rawImg.h);
                    int minRowGold = std::max(2, rawImg.h / 200);
                    int minRowH = std::max(2, rawImg.h / 260);
                    int maxGapPx = std::max(14, (int)(0.036f * rawImg.h));
                    int lastGoldY = -1;
                    int curRowH = 0;
                    int missStreak = 0;
                    auto finishCoinRow = [&]() {
                        if (curRowH >= minRowH) coinRows++;
                        curRowH = 0;
                        missStreak = 0;
                    };
                    for (int y = cy0; y < cy1; y++) {
                        // Stop once we pass the blank "SCORE" divider banner below "HOW TO SCORE"
                        if (coinRows > 0 && lastGoldY >= 0 && (y - lastGoldY) >= maxGapPx) break;
                        const uint8_t* row = rawImg.bgra.data() + (size_t)y * rawImg.w * 4;
                        int rowGold = 0;
                        for (int x = cx0; x < cx1; x++) {
                            int H, S, V;
                            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                            if (H >= 15 && H <= 35 && S >= 115 && V >= 145) rowGold++;
                        }
                        if (rowGold >= minRowGold) {
                            lastGoldY = y;
                            curRowH++;
                            missStreak = 0;
                        } else if (curRowH > 0) {
                            missStreak++;
                            // Allow a 1px anti-alias dip on high-res screens without splitting a single coin into two rows
                            if (missStreak > (rawImg.h >= 900 ? 1 : 0)) finishCoinRow();
                        }
                    }
                    if (curRowH > 0) finishCoinRow();

                    if (coinRows == 4) {
                        det.sideshow_hero_cannonball = true;
                    } else if (coinRows == 2) {
                        // Separate Rolling Globe (muted inv + empty W/E/R sockets) from Big Top Brawl (active hero skills & inv!)
                        static const int kWerX[3] = {510, 560, 610};
                        float maxWerV = 0.0f;
                        for (int s = 0; s < 3; s++) {
                            int ax = kWerX[s], ay = 684;
                            float vSum = 0.0f;
                            int vCnt = 0;
                            for (int y = ay + 4; y < ay + 36; y += 2) {
                                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                                for (int x = ax + 4; x < ax + 36; x += 2) {
                                    int H, S, V;
                                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                                    vSum += (float)V;
                                    vCnt++;
                                }
                            }
                            if (vCnt > 0) maxWerV = std::max(maxWerV, vSum / (float)vCnt);
                        }
                        if (invMuted && maxWerV < 72.0f) {
                            det.sideshow_rolling_globe = true;
                        } else {
                            det.sideshow_big_top_brawl = true;
                        }
                    } else if (coinRows == 3 && mbSlotHits < 9 && invMuted) {
                        // Separate Unicycle Derby (bright red X/Stop icon on W-slot once mounted) from Balance Act (Shield on W-slot,
                        // empty dark E/R slots). During Unicycle Derby's intro before mounting, hero E/R icons remain visible (>55 V),
                        // so require empty E/R slots before falling back to Balance Act!
                        int wRedPx = 0, wTot = 0;
                        for (int y = 688; y < 720; y += 2) {
                            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                            for (int x = 514; x < 546; x += 2) {
                                int H, S, V;
                                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                                if ((H <= 10 || H >= 170) && S >= 130 && V >= 90) wRedPx++;
                                wTot++;
                            }
                        }
                        float maxErV = 0.0f;
                        for (int ax : {560, 610}) {
                            float vSum = 0.0f; int vCnt = 0;
                            for (int y = 688; y < 720; y += 2) {
                                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                                for (int x = ax + 4; x < ax + 36; x += 2) {
                                    int H, S, V;
                                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                                    vSum += (float)V;
                                    vCnt++;
                                }
                            }
                            if (vCnt > 0) maxErV = std::max(maxErV, vSum / (float)vCnt);
                        }
                        float wRedFrac = (wTot > 0) ? (float)wRedPx / (float)wTot : 0.0f;
                        if (wRedFrac >= 0.10f) {
                            det.sideshow_unicycle = true;
                        } else if (maxErV < 55.0f) {
                            det.sideshow_balance_act = true;
                        }
                    }
                }
                det.sideshow_mystery_box = det.sideshow_detected && !hasBossHpBar &&
                                           !det.sideshow_hero_cannonball && !det.sideshow_rolling_globe &&
                                           !det.sideshow_unicycle && !det.sideshow_balance_act && !det.sideshow_big_top_brawl &&
                                           (mbSlotHits >= 9) && (coinRows == 0 || coinRows == 3);
            }
        }
    }

    // Detect horizontal shift of centered bottom HUD (0px for 4-ability, +10px for 5-ability e.g. Warped Saw, +20px for 6-ability)
    const int invX0 = !det.hero_id.empty() ? DetectInventoryX0(img) : 692;
    const int invDx = invX0 - 692;

    // 1d. Ally-click protection: verify bottom Q/W/E/R ability icons belong to det.hero_id (not a clicked teammate!).
    // Probe 4-ability, 5-ability (many Dark Carnival heroes have 5 slots even when invDx==0!), and shifted 6-slot bars
    // so both skinned allies (e.g. Hoodwink) and cooldown-heavy allies (e.g. Kunkka Ghostship) are cleanly detected.
    if (!det.hero_id.empty() && !det.sideshow_detected && ability_augments_.count(det.hero_id)) {
        struct BarProbe {
            int active = 0;
            float ownBest = -1.0f;
            float otherBest = -1.0f;
        };
        auto probeBar = [&](const int* xs, int count, int ay, int abSz) -> BarProbe {
            BarProbe res;
            for (int s = 0; s < count; s++) {
                int ax = xs[s];
                if (ax < 0 || ax + abSz > img.w || ay < 0 || ay + abSz > img.h) continue;
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, ax + 4, ay + 4, ax + abSz - 4, ay + abSz - 4, mn, sd, mx);
                if (sd < 20.0f || mx < 70) continue;
                res.active++;
                RgbaImage crop;
                crop.w = abSz; crop.h = abSz;
                crop.bgra.resize((size_t)abSz * abSz * 4);
                for (int r = 0; r < abSz; r++) {
                    memcpy(crop.bgra.data() + (size_t)r * abSz * 4,
                           img.bgra.data() + ((size_t)(ay + r) * img.w + ax) * 4, (size_t)abSz * 4);
                }
                RgbaImage small = ResizeBgra(crop, 24, 24);
                // When top-left teammates are detected, only match against det.hero_id + actual det.ally_ids
                // so blue out-of-mana skills (e.g. Windranger Q -> invoker_quas) never falsely flag an unplayed hero!
                const bool filterAllies = !det.ally_ids.empty();
                for (const auto& [hid, bank] : ability_augments_) {
                    const bool isOwn = (hid == det.hero_id);
                    if (!isOwn && filterAllies &&
                        std::find(det.ally_ids.begin(), det.ally_ids.end(), hid) == det.ally_ids.end()) {
                        continue;
                    }
                    std::string aid; float asc = -1.0f; int ox = 0, oy = 0;
                    MatchPatch(small, 0, 0, bank, 0, 1, aid, asc, ox, oy);
                    if (isOwn) res.ownBest = std::max(res.ownBest, asc);
                    else res.otherBest = std::max(res.otherBest, asc);
                }
            }
            return res;
        };
        static const int kAbilityX4[4] = {460, 510, 560, 610};
        static const int kAbilityX5[4] = {460, 508, 556, 604};
        static const int kAbilityX6[4] = {446, 488, 530, 616};
        BarProbe p4 = probeBar(kAbilityX4, 4, 684, 42);
        BarProbe p5 = probeBar(kAbilityX5, 4, 691, 38);
        BarProbe p6;
        float globalOwn = std::max(p4.ownBest, p5.ownBest);
        if (invDx >= 5 || globalOwn < 0.78f) {
            p6 = probeBar(kAbilityX6, 4, 690, 36);
            globalOwn = std::max(globalOwn, p6.ownBest);
        }
        const BarProbe probes[3] = {p4, p5, p6};
        for (const auto& pr : probes) {
            const bool aliveAllyMatch = (pr.active >= 2 && pr.otherBest >= 0.72f && pr.otherBest > globalOwn + 0.14f);
            // When inspecting a dead or Immortal-skinned teammate (e.g. Oracle/Axe), otherBest drops ~0.54..0.68 while globalOwn collapses < 0.42!
            const bool deadOrSkinnedAllyMatch = (pr.active >= 2 && globalOwn < 0.42f && pr.otherBest >= 0.52f && pr.otherBest > globalOwn + 0.15f);
            if (aliveAllyMatch || deadOrSkinnedAllyMatch) {
                det.inspecting_ally = true;
                break;
            }
        }
        // NPC unit HUD protection (e.g. clicking shopkeeper): 0 active hero abilities with a visible green HP bar!
        if (!det.inspecting_ally && p4.active == 0 && p5.active == 0 && p6.active == 0) {
            int hpHits = 0, hpTot = 0;
            int hy1 = std::min(img.h, 758), hx1 = std::min(img.w, 650);
            for (int y = 740; y < hy1; y += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = 455; x < hx1; x += 2) {
                    int H, S, V;
                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                    if (H >= 35 && H <= 85 && S >= 80 && V >= 70) hpHits++;
                    hpTot++;
                }
            }
            if (hpTot > 0 && (float)hpHits / (float)hpTot >= 0.10f) {
                det.inspecting_ally = true;
            }
        }
    }

    // 2. HUD Gold, 6-slot Inventory, Owned Souvenirs, Skill Pips (only read player bottom HUD when not inspecting an ally/sideshow!)
    float hudGoldConf = 0.0f;
    int hudGoldDigits = 0;
    if (!det.hero_id.empty()) {
        det.gold = ReadGold(img, gold_atlas_, hudGoldConf, &hudGoldDigits);
    }

    std::string invSlotIds[6];
    if (!det.inspecting_ally && !det.sideshow_detected) {
        if (!det.hero_id.empty()) {
            for (int row = 0; row < 2; row++) {
                for (int col = 0; col < 3; col++) {
                    int x = invX0 + col * 48, y = 689 + row * 35;
                    float mn = 0, sd = 0;
                    uint8_t mx = 0;
                    PatchStats(img, x + 4, y + 8, x + 40, y + 30, mn, sd, mx);
                    if (sd < 24.0f && mx < 130) continue;
                    std::string iid, iid2;
                    float sc = 0.0f, sc2 = 0.0f;
                    MatchPatch(img, x, y, item_inv_, 4, 2, iid, sc, bx, by, &sc2, &iid2);
                    auto isValidEgg = [&](const std::string& cand) {
                        if (cand != "item_precious_egg") return true;
                        int warmGold = 0;
                        for (int py = y + 4; py < y + 28; py += 2) {
                            const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                            for (int px = x + 6; px < x + 38; px += 2) {
                                int H, S, V;
                                BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], H, S, V);
                                if (H >= 14 && H <= 36 && S >= 95 && V >= 120) warmGold++;
                            }
                        }
                        return warmGold >= 18;
                    };
                    // If a non-gold item falsely collided with Precious Egg (e.g. bright-flashing Slippers of the Abyss),
                    // preserve the runner-up item_inv_ match instead of dropping accepted=false and inviting CD misoverrides!
                    if (iid == "item_precious_egg" && !isValidEgg(iid) && !iid2.empty()) {
                        iid = iid2;
                        sc = sc2;
                    }
                    // Detect white countdown digits in slot center at 1px step (aligned with MatchDynamicCooldownSlot's V>=150, S<=60
                    // so thin anti-aliased digits like '7' on Slippers/Phase Boots never miss hasCdDigits!).
                    int cdBright1px = 0, cdFlash1px = 0;
                    if (sc < 0.76f) {
                        for (int py = y + 10; py <= y + 23 && py < img.h; py++) {
                            const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                            for (int px = x + 13; px <= x + 31 && px < img.w; px++) {
                                int H, S, V; BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], H, S, V);
                                if (V >= 150 && S <= 60) cdBright1px++;
                                if (V >= 175 && S <= 55) cdFlash1px++;
                            }
                        }
                    }
                    const int cdBright = (cdFlash1px + 2) / 4;  // Bright flash / dense white count (equivalent 2x2 grid)
                    const float invAcceptMin = bossInvBarsMuted ? 0.78f : 0.64f;
                    bool accepted = (!iid.empty() && sc >= invAcceptMin && isValidEgg(iid));
                    const bool isBrightFlash = (cdBright >= 24 && mn >= 110.0f);
                    if (!bossInvBarsMuted && sc < 0.76f && (cdBright1px >= 6 || mn < 84.0f || isBrightFlash)) {
                        std::string bestCdId;
                        float bestCdSc = -1.0f, secondCdSc = -1.0f;
                        if (!item_44_bgr_.empty()) {
                            MatchDynamicCooldownSlot(img, x, y, item_inv_.ids, item_44_bgr_, bestCdId, bestCdSc, secondCdSc, isBrightFlash);
                        } else if (!item_inv_cd_.ids.empty()) {
                            MatchPatch(img, x, y, item_inv_cd_, 3, 2, bestCdId, bestCdSc, bx, by);
                            secondCdSc = bestCdSc - 0.05f;
                        }
                        const float cdMargin = bestCdSc - secondCdSc;
                        if (!bestCdId.empty() && isValidEgg(bestCdId)) {
                            const bool hasCdDigits = (cdBright1px >= 6 && !isBrightFlash);
                            const bool allowOverride = !accepted ||
                                                       (isBrightFlash && bestCdSc >= std::max(0.76f, sc + 0.03f) && cdMargin >= 0.055f) ||
                                                       (hasCdDigits && bestCdSc >= sc + 0.04f && cdMargin >= 0.040f) ||
                                                       (!isBrightFlash && bestCdSc >= sc + 0.08f && cdMargin >= 0.045f);
                            const float minCdSc = isBrightFlash ? 0.76f : (hasCdDigits ? ((cdBright >= 18) ? 0.78f : 0.72f) : 0.80f);
                            const float minCdMargin = isBrightFlash ? 0.055f : (hasCdDigits ? ((cdBright >= 18) ? 0.045f : 0.025f) : 0.060f);
                            if (bestCdSc >= minCdSc && cdMargin >= minCdMargin && allowOverride) {
                                iid = bestCdId;
                                accepted = true;
                            } else if (!accepted && !isBrightFlash && bestCdId == iid && bestCdSc >= 0.60f && sc >= 0.60f && cdMargin >= 0.035f) {
                                // Both standard and dynamic CD matchers agree with clear margin (e.g. Shiva's Guard on CD "6")
                                accepted = true;
                            } else if (accepted && !isBrightFlash && (hasCdDigits || mn < 72.0f) && sc < 0.73f &&
                                       !(bestCdId == iid && bestCdSc >= ((mn >= 90.0f || cdFlash1px < 20) ? 0.69f : 0.72f) && cdMargin >= 0.050f) &&
                                       (bestCdSc < 0.72f || cdMargin < 0.025f)) {
                                // Heavily CD-occluded / pie-sweep slot with ambiguous or disagreeing dynamic CD match: suppress hallucination!
                                // Bright ready passive relics (mn>=90) & thin-digit slots (cdFlash1px<20) where std & cd agree with >=0.05 margin stay shielded.
                                accepted = false;
                            }
                        }
                    }
                    if (accepted) {
                        det.inventory_ids.push_back(iid);
                        invSlotIds[row * 3 + col] = iid;
                    }
                }
            }
        }

        {
            const float souvThr = det.hero_id.empty() ? 0.84f : 0.80f;
            struct Hit { float sc; int px; std::string sid; };
            std::vector<Hit> hits;
            auto countCenterWhite = [&](int hx, int hy) {
                int wCnt = 0;
                const float cx = hx + 14.5f, cy = hy + 14.5f;
                for (int py = std::max(0, hy + 7); py <= std::min(img.h - 1, hy + 22); py++) {
                    const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                    for (int px = std::max(0, hx + 7); px <= std::min(img.w - 1, hx + 22); px++) {
                        float d2 = (px - cx) * (px - cx) + (py - cy) * (py - cy);
                        if (d2 > 7.5f * 7.5f) continue;
                        int H, S, V;
                        BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], H, S, V);
                        if (V >= 165 && S <= 65) wCnt++;
                    }
                }
                return wCnt;
            };
            // Fast 2-stage HUD souvenir scan: O(1) contrast + dark-bezel prefilter, single-point coarse probe at (x, 740)
            // stepping x by 2px (zero even/odd parity gaps!), then 1px refine (x±1, y∈[739..741]) ONLY on promising peaks!
            for (int x = 946; x <= 1124; x += 2) {
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, x, 738, x + 30, 768, mn, sd, mx);
                if (sd < 28.0f || mn < 20.0f) continue;
                if (!HasSouvenirDarkBezel(img, x, 740, 0)) continue;
                std::string sid; float sc = 0.0f, sc2 = -1.0f;
                if (sd >= 32.0f && mn >= 28.0f) {
                    MatchPatchXY(img, x, 740, souv_30_, 0, 0, 1, sid, sc, bx, by);
                    if (!sid.empty() && sc >= 0.56f) {
                        MatchPatchXY(img, x, 740, souv_30_, 1, 1, 1, sid, sc, bx, by, &sc2);
                    }
                }
                const float gap = sc - sc2;
                if (!sid.empty() && sc >= souvThr && by >= 739 && by <= 741 &&
                    (gap >= 0.04f || sc >= 0.90f) && HasSouvenirDarkBezel(img, bx, by, 1)) {
                    DisambiguateSouvenirForHero(sid, det.hero_id);
                    hits.push_back({sc, bx, sid});
                } else if (!det.hero_id.empty() && !souv_30_cd_.ids.empty()) {
                    // Cooldown-resilient outer-ring souvenir match (recovers Admiral's Cutlass / Bronze Legion Emblem while on CD!)
                    std::string csid; float csc = 0.0f, csc2 = -1.0f;
                    MatchPatchXY(img, x, 740, souv_30_cd_, 0, 0, 1, csid, csc, bx, by);
                    if (!csid.empty() && csc >= 0.52f) {
                        MatchPatchXY(img, x, 740, souv_30_cd_, 1, 1, 1, csid, csc, bx, by, &csc2);
                    }
                    const float cGap = csc - csc2;
                    const bool highCd = (csc >= 0.84f && cGap >= 0.04f && HasSouvenirDarkBezel(img, bx, by, 1));
                    const bool digitCd = (csc >= 0.68f && cGap >= 0.06f &&
                                          HasSouvenirDarkBezel(img, bx, by, 2) && countCenterWhite(bx, by) >= 4);
                    if (!csid.empty() && by >= 739 && by <= 741 && (highCd || digitCd)) {
                        DisambiguateSouvenirForHero(csid, det.hero_id);
                        hits.push_back({csc - 0.03f, bx, csid});
                    }
                }
            }
            std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.sc > b.sc; });
            std::vector<std::pair<int, std::string>> peaks;
            for (const auto& h : hits) {
                bool isFar = true;
                for (const auto& pk : peaks) if (std::abs(h.px - pk.first) < 28) { isFar = false; break; }
                if (isFar) { peaks.push_back({h.px, h.sid}); if (peaks.size() >= 6) break; }
            }
            std::sort(peaks.begin(), peaks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [_, sid] : peaks) {
                if (std::find(det.owned_souvenir_ids.begin(), det.owned_souvenir_ids.end(), sid) == det.owned_souvenir_ids.end())
                    det.owned_souvenir_ids.push_back(sid);
            }
        }

        if (!det.hero_id.empty()) {
            if (!heroDead) {
                float satSum = 0.0f;
                int satCnt = 0;
                for (int py = 11; py < 37; py += 2) {
                    const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                    for (int px = 120; px < 188; px += 2) {
                        int H, S, V;
                        BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], H, S, V);
                        satSum += (float)S;
                        satCnt++;
                    }
                }
                if (satCnt > 0 && (satSum / (float)satCnt) < 38.0f) heroDead = true;
            }
            // While dead, Valve replaces Q with a 1-pip "Change Respawn Location" skill — skip skill pip read!
            if (!heroDead) {
                ReadSkillPips(img, invDx, det.skill_levels, det.skill_point_ready, det.skill_upgradeable, det.has_skill_upgradeable);
            }
            DetectHudAghs(img, invDx, det.has_scepter, det.has_shard);
            for (const auto& iid : det.inventory_ids) {
                if (iid == "item_ultimate_scepter" || iid == "item_ultimate_scepter_2") det.has_scepter = true;
                if (iid == "item_aghanims_shard") det.has_shard = true;
            }
        }
    }
    if (!det.hero_id.empty()) {
        if (!heroDead) {
            float satSum = 0.0f;
            int satCnt = 0;
            for (int py = 11; py < 37; py += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)py * img.w * 4;
                for (int px = 120; px < 188; px += 2) {
                    int H, S, V;
                    BgrToHsv(rp[px * 4 + 0], rp[px * 4 + 1], rp[px * 4 + 2], H, S, V);
                    satSum += (float)S;
                    satCnt++;
                }
            }
            if (satCnt > 0 && (satSum / (float)satCnt) < 38.0f) heroDead = true;
        }
        det.lives = DetectHudLives(img, heroDead);
    }

    // 3. Screen Type Landmarks
    auto regionFrac = [&](int x0, int y0, int x1, int y1, auto pred) -> float {
        int hit = 0, tot = (x1 - x0) * (y1 - y0);
        if (tot <= 0) return 0.0f;
        for (int y = y0; y < y1; y++) {
            const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = x0; x < x1; x++) {
                int H, S, V;
                BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                if (pred(H, S, V)) hit++;
            }
        }
        return (float)hit / (float)tot;
    };

    auto regionFracStep = [&](int x0, int y0, int x1, int y1, int step, auto pred) -> float {
        int hit = 0, tot = 0;
        x0 = std::clamp(x0, 0, img.w);
        x1 = std::clamp(x1, 0, img.w);
        y0 = std::clamp(y0, 0, img.h);
        y1 = std::clamp(y1, 0, img.h);
        for (int y = y0; y < y1; y += step) {
            const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = x0; x < x1; x += step) {
                int H, S, V;
                BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                if (pred(H, S, V)) hit++;
                tot++;
            }
        }
        return tot > 0 ? (float)hit / (float)tot : 0.0f;
    };

    float goldLavka = regionFrac(62, 140, 112, 400, [](int H, int S, int V) { return H >= 12 && H <= 32 && S >= 80 && V >= 120; });
    float shopWood = regionFracStep(140, 75, 1020, 620, 4,
        [](int H, int S, int V) { return H >= 120 && H <= 155 && S >= 20 && S <= 130 && V >= 22 && V <= 85; });
    float shopFooterGold = regionFrac(445, 628, 610, 666,
        [](int H, int S, int V) { return H >= 14 && H <= 38 && S >= 65 && V >= 140; });
    auto isGreenCard = [](int H, int S, int V) { return H >= 65 && H <= 105 && S >= 40 && V >= 35 && V <= 140; };
    float greenCard = std::max(regionFrac(620, 360, 760, 480, isGreenCard),
                               regionFrac(620, 445, 760, 510, isGreenCard));
    float leftGreen = regionFrac(380, 360, 480, 480, isGreenCard);

    // Structural Augment Socketing Modal detector (works BOTH standalone AND on top of an open Shop, 0% combat FP!):
    // Anchored above #inventory_items, so it shifts horizontally by +invDx on 5-/6-ability HUDs.
    bool augmentModalOpen = false;
    if (!det.hero_id.empty() && !det.sideshow_detected) {
        auto isAugNavy = [](int H, int S, int V) { return H >= 104 && H <= 134 && S >= 24 && S <= 140 && V >= 30 && V <= 86; };
        float hdrL = regionFracStep(560 + invDx, 494, 690 + invDx, 522, 2, isAugNavy);
        float hdrR = regionFracStep(890 + invDx, 494, 1010 + invDx, 522, 2, isAugNavy);
        float hdrFarR = regionFracStep(1020 + invDx, 494, 1180 + invDx, 522, 2, isAugNavy);
        float gridDark = regionFracStep(560 + invDx, 528, 1010 + invDx, 658, 4, [](int, int, int V) { return V <= 44; });
        float botRowDark = regionFracStep(560 + invDx, 624, 1010 + invDx, 658, 3, [](int, int, int V) { return V <= 38; });
        if (hdrL >= 0.62f && hdrR >= 0.62f && hdrFarR >= 0.45f && gridDark >= 0.52f && botRowDark >= 0.72f) {
            augmentModalOpen = true;
        }
    }

    det.screen_type = det.sideshow_detected ? "sideshow" : (!det.hero_id.empty() ? "gameplay" : "other");

    if (augmentModalOpen) {
        det.screen_type = "augment_choice";
        // Read the 3x3 socket-picker grid (6 active inventory slots + 3 backpack slots, shifted +invDx on 5-/6-ability HUDs)
        const int kAugColX[3] = {550 + invDx, 773 + invDx, 996 + invDx};
        static const int kAugRowY[3] = {533, 580, 627};
        auto scoreSingleItem = [&](const TemplateBank& bank, const std::string& targetId, int cx0, int cy0, int rx, int ry, int& outX, int& outY) -> float {
            std::vector<size_t> idxs;
            for (size_t i = 0; i < bank.ids.size(); i++) {
                if (bank.ids[i] == targetId) idxs.push_back(i);
            }
            if (idxs.empty()) return -1.0f;
            std::vector<float> patch((size_t)bank.dim);
            float best = -1.0f;
            outX = cx0; outY = cy0;
            for (int dy = -ry; dy <= ry; dy++) {
                int yy = cy0 + dy;
                if (yy < 0 || yy + bank.h > img.h) continue;
                for (int dx = -rx; dx <= rx; dx++) {
                    int xx = cx0 + dx;
                    if (xx < 0 || xx + bank.w > img.w) continue;
                    int k = 0;
                    for (int r = 0; r < bank.h; r++) {
                        const uint8_t* rp = img.bgra.data() + ((size_t)(yy + r) * img.w + xx) * 4;
                        for (int c = 0; c < bank.w; c++) {
                            patch[k++] = (float)rp[c * 4 + 0];
                            patch[k++] = (float)rp[c * 4 + 1];
                            patch[k++] = (float)rp[c * 4 + 2];
                        }
                    }
                    if (!NormalizeZeroMean(patch.data(), bank.dim)) continue;
                    for (size_t idx : idxs) {
                        const float* tpl = bank.mat.data() + idx * bank.dim;
                        float sc = DotProd(tpl, patch.data(), bank.dim);
                        if (sc > best) { best = sc; outX = xx; outY = yy; }
                    }
                }
            }
            return best;
        };
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) {
                int ix = kAugColX[c], iy = kAugRowY[r];
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, ix, iy, ix + 35, iy + 25, mn, sd, mx);
                if (sd < 18.0f || mx < 65) continue;
                // Real Valve 3x3 Augment Modal icons render at ~42x31; match 44x32 first and fall back to 35x25
                // so both real in-game icons (Power Treads / Arcanist's Armor) and compact 35x25 fixtures match cleanly.
                std::string iid44, iid35;
                float sc44 = -1.0f, sc35 = -1.0f;
                int ox44 = ix - 3, oy44 = iy - 3, ox35 = ix, oy35 = iy;
                MatchPatchXY(img, ix - 3, iy - 3, item_44_, 8, 6, 1, iid44, sc44, ox44, oy44);
                MatchPatchXY(img, ix, iy, item_35_, 8, 6, 1, iid35, sc35, ox35, oy35);
                const bool use35 = (iid44.empty() || sc35 > sc44 + 0.03f);
                const TemplateBank& chosenBank = use35 ? item_35_ : item_44_;
                int matchedW = use35 ? 35 : 44;
                int matchedH = use35 ? 25 : 32;
                std::string iid = use35 ? iid35 : iid44;
                float isc = use35 ? sc35 : sc44;
                int ox = use35 ? ox35 : ox44;
                int oy = use35 ? oy35 : oy44;
                // Row 2 backpack items are rendered grayscale-dimmed: match against luminance bank so desaturated
                // colorful icons (e.g. Shawl) aren't stolen by naturally gray-purple items (e.g. Null Talisman)!
                if (r == 2 && !item_44_gray_.ids.empty()) {
                    std::string gid; float gsc = -1.0f; int gx = ix - 3, gy = iy - 3;
                    MatchGrayPatch(img, ix - 3, iy - 3, item_44_gray_, 6, 1, gid, gsc, &gx, &gy);
                    if (!gid.empty() && gsc >= 0.78f && gsc > isc + 0.02f) {
                        iid = std::move(gid);
                        isc = gsc;
                        ox = gx;
                        oy = gy;
                        matchedW = 44;
                        matchedH = 32;
                    }
                }
                // Rows 0..1 mirror the 6 active bottom-HUD inventory slots 1-to-1: cross-verify dimmed/glowing icons
                // against the known inventory item in the exact same slot so Force Boots / Octarine never misread!
                if (r < 2 && !invSlotIds[r * 3 + c].empty() && iid != invSlotIds[r * 3 + c] && isc < 0.78f) {
                    int sox = use35 ? ix : (ix - 3), soy = use35 ? iy : (iy - 3);
                    float invSc = scoreSingleItem(chosenBank, invSlotIds[r * 3 + c], sox, soy, 8, 6, sox, soy);
                    if (invSc >= 0.48f && invSc >= isc - 0.14f) {
                        iid = invSlotIds[r * 3 + c];
                        isc = invSc;
                        ox = sox;
                        oy = soy;
                    }
                }
                const bool inInv = !iid.empty() && r < 2 &&
                                   std::find(det.inventory_ids.begin(), det.inventory_ids.end(), iid) != det.inventory_ids.end();
                const float slotMinSc = (r == 2) ? 0.76f : (inInv ? 0.48f : 0.62f);
                if (iid.empty() || isc < slotMinSc) continue;
                DetectedAugmentSlot slot;
                slot.item_id = iid;
                slot.canon_x = ox + matchedW / 2;
                slot.canon_y = oy + matchedH / 2;
                // Keep socket probe geometry anchored to the canonical 35x25 frame coordinates regardless of matched bank.
                const int sockOx = ox + (matchedW == 44 ? 5 : 0);
                const int sockOy = oy + (matchedH == 32 ? 4 : 0);
                // Backpack items (row 2) are rendered grayscale-dimmed in Valve's modal (mean chroma < 14).
                int iconChromaSum = 0, iconChromaCnt = 0;
                for (int dy = 2; dy < matchedH - 2; dy += 2) {
                    const uint8_t* rp = img.bgra.data() + (size_t)(oy + dy) * img.w * 4;
                    for (int dx = 2; dx < matchedW - 2; dx += 2) {
                        int b = rp[(ox + dx) * 4 + 0], g = rp[(ox + dx) * 4 + 1], rd = rp[(ox + dx) * 4 + 2];
                        iconChromaSum += std::max({rd, g, b}) - std::min({rd, g, b});
                        iconChromaCnt++;
                    }
                }
                const bool isDimmedSlot = (r == 2) || (iconChromaCnt > 0 && (float)iconChromaSum / (float)iconChromaCnt < 14.0f);

                // First detect empty sockets as connected dark-interior runs flanked by a grey gear rim (handles both
                // standard 24px pitch for 1..6 sockets AND compressed ~17.5px pitch for 7-socket Antiques like Arcanist's Armor!).
                struct Run { int x0, x1; float cx; };
                std::vector<Run> rawRuns;
                const int scanX0 = sockOx + 42, scanX1 = std::min(img.w - 4, sockOx + 195);
                int runStart = -1;
                auto maxCoreWallV = [&](int xStart, int xEnd) -> int {
                    int mx = 0;
                    for (int xx = std::max(0, xStart); xx < std::min(img.w, xEnd); xx++) {
                        for (int y = sockOy + 10; y <= sockOy + 16 && y < img.h; y++) {
                            const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + xx) * 4;
                            mx = std::max(mx, std::max({(int)p[0], (int)p[1], (int)p[2]}));
                        }
                    }
                    return mx;
                };
                for (int x = scanX0; x <= scanX1; x++) {
                    bool isDarkCore = false;
                    if (x < scanX1) {
                        int coreV = 0, coreN = 0, rimMaxV = 0;
                        for (int y = sockOy + 10; y <= sockOy + 16 && y < img.h; y++) {
                            const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                            coreV += std::max({(int)p[0], (int)p[1], (int)p[2]});
                            coreN++;
                        }
                        for (int dy : {2, 3, 4, 21, 22, 23}) {
                            int y = sockOy + dy;
                            if (y >= 0 && y < img.h) {
                                const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                                rimMaxV = std::max(rimMaxV, std::max({(int)p[0], (int)p[1], (int)p[2]}));
                            }
                        }
                        float meanV = coreN > 0 ? (float)coreV / (float)coreN : 99.0f;
                        isDarkCore = (meanV <= 25.0f && rimMaxV >= 35);
                    }
                    if (isDarkCore) {
                        if (runStart < 0) runStart = x;
                    } else if (runStart >= 0) {
                        int rw = x - runStart;
                        if (rw >= 5) {
                            // Ignore unclosed dark cell background extending to scanX1 under green/grey hover outline!
                            bool unclosedHoverTail = (x >= scanX1 - 2 && maxCoreWallV(x, x + 4) < 35);
                            if (!unclosedHoverTail) {
                                rawRuns.push_back({runStart, x - 1, 0.5f * (runStart + x - 1)});
                            }
                        }
                        runStart = -1;
                    }
                }
                // Merge fragments of a single empty gear socket split by a 2..6px top/bottom gear-tooth notch
                // (when there is NO bright vertical gear wall between them and combined width fits one socket <= 26px).
                std::vector<Run> mergedRuns;
                for (const auto& r : rawRuns) {
                    if (!mergedRuns.empty()) {
                        auto& prev = mergedRuns.back();
                        int gap = r.x0 - prev.x1 - 1;
                        int combW = r.x1 - prev.x0 + 1;
                        if (gap <= 6 && combW <= 26 && maxCoreWallV(prev.x1 + 1, r.x0) < 38) {
                            prev.x1 = r.x1;
                            prev.cx = 0.5f * (prev.x0 + prev.x1);
                            continue;
                        }
                    }
                    mergedRuns.push_back(r);
                }
                std::vector<Run> emptyRuns;
                for (const auto& r : mergedRuns) {
                    int rw = r.x1 - r.x0 + 1;
                    if (rw >= 28) {
                        int parts = std::max(2, (int)std::lround((float)rw / 21.0f));
                        float step = (float)rw / (float)parts;
                        for (int p = 0; p < parts; p++) {
                            int px0 = r.x0 + (int)std::lround(p * step);
                            int px1 = r.x0 + (int)std::lround((p + 1) * step) - 1;
                            emptyRuns.push_back({px0, px1, 0.5f * (px0 + px1)});
                        }
                    } else {
                        emptyRuns.push_back(r);
                    }
                }
                // Determine horizontal socket pitch: 24.0px standard, or ~17.5px when 7-socket Antiques compress gears.
                float sockPitch = 24.0f;
                if (emptyRuns.size() >= 3) {
                    float avgStep = (emptyRuns.back().cx - emptyRuns.front().cx) / (float)(emptyRuns.size() - 1);
                    if (avgStep >= 14.5f && avgStep <= 21.0f) sockPitch = avgStep;
                }
                const int filledLimitX = emptyRuns.empty() ? (sockOx + 190) : (emptyRuns.front().x0 - 2);
                const int maxProbes = (sockPitch < 20.5f) ? 7 : 6;
                for (int k = 0; k < maxProbes; k++) {
                    int sx = (int)std::lround((float)sockOx + 57.0f + (float)k * sockPitch);
                    int sy = sockOy + 13;
                    if (sx > filledLimitX || sx + 10 >= img.w || sy + 10 >= img.h) break;
                    int satColorPx = 0, rimPx = 0, coreSum = 0, coreCnt = 0;
                    for (int dy = -9; dy <= 9; dy++) {
                        const uint8_t* rp = img.bgra.data() + (size_t)(sy + dy) * img.w * 4;
                        for (int dx = -9; dx <= 9; dx++) {
                            int d2 = dx * dx + dy * dy;
                            if (d2 > 95) continue;
                            int H, S, V;
                            BgrToHsv(rp[(sx + dx) * 4 + 0], rp[(sx + dx) * 4 + 1], rp[(sx + dx) * 4 + 2], H, S, V);
                            if (S >= 72 && V >= 72) satColorPx++;
                            if (std::abs(dx) <= 3 && std::abs(dy) <= 3) { coreSum += V; coreCnt++; }
                            else if (d2 >= 49 && d2 <= 95 && V >= 32 && S <= 65) rimPx++;
                        }
                    }
                    float coreMean = coreCnt > 0 ? (float)coreSum / (float)coreCnt : 99.0f;
                    if ((satColorPx >= 34 && coreMean >= 40.0f) ||
                        (isDimmedSlot && coreMean >= 55.0f && rimPx >= 28)) {
                        slot.filled_sockets++;
                    }
                }
                slot.empty_sockets = (int)emptyRuns.size();
                det.augment_slots.push_back(std::move(slot));
            }
        }
        // Also detect whether the pending augment above the header is an Augment Booster (+25% support_all / support_adjacent)!
        if (!item_augments_.ids.empty()) {
            std::string pid; float psc = 0.0f; int ox = 0, oy = 0;
            MatchPatchXY(img, 916 + invDx, 426, item_augments_, 12, 10, 2, pid, psc, ox, oy);
            if (!pid.empty() && psc >= 0.64f) det.augment_pending_id = pid;
        }
        // Detect Modify/Upgrade/Cleanse/Duplicate modal (e.g. Pogo Augment Upgrader):
        // Signal 1: colored tool icon inside the navy header bar left of the prompt text (x=620+invDx..790+invDx, y=496..522 ->
        //           166..347 saturated pixels in Modify mode vs 0..1 in standard Socket mode, works EVEN with open sockets & tooltips!).
        // Signal 2: legacy fallback when no pending-augment rarity card floats above header AND 0 clickable empty sockets.
        {
            int satBar = 0, totBar = 0;
            for (int y = 456; y < 484; y += 2) {
                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = 710 + invDx; x < 870 + invDx && x < img.w; x += 2) {
                    int b = rp[x * 4 + 0], g = rp[x * 4 + 1], rd = rp[x * 4 + 2];
                    int mx = std::max({rd, g, b}), mn = std::min({rd, g, b});
                    if (mx - mn >= 35) satBar++;
                    totBar++;
                }
            }
            int hdrToolSatPx = 0;
            for (int y = 496; y < 522 && y < img.h; y++) {
                const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = std::max(0, 620 + invDx); x < std::min(img.w, 790 + invDx); x++) {
                    int H, S, V;
                    BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                    if (S >= 90 && V >= 100) hdrToolSatPx++;
                }
            }
            bool anyEmpty = false, anyFilled = false;
            for (const auto& sl : det.augment_slots) {
                if (sl.empty_sockets > 0) anyEmpty = true;
                if (sl.filled_sockets > 0) anyFilled = true;
            }
            bool hasHeaderToolIcon = (hdrToolSatPx >= 35 && det.augment_pending_id.empty() && anyFilled);
            bool noPendingCardAllFilled = (totBar > 0 && (float)satBar / (float)totBar < 0.06f && !anyEmpty && anyFilled);
            if (hasHeaderToolIcon || noPendingCardAllFilled) {
                det.augment_modify_mode = true;
            }
        }
        // Reject dark-floor combat false positives (e.g. blue cobblestone arena matching navy header + 0-socket stray icon):
        // real augment modals always have white header prompt text (~400px) and/or visible sockets (>=1).
        int hdrWhiteTextPx = 0;
        for (int y = 502; y < 518 && y < img.h; y++) {
            const uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = std::max(0, 695 + invDx); x < std::min(img.w, 900 + invDx); x++) {
                int H, S, V;
                BgrToHsv(rp[x * 4 + 0], rp[x * 4 + 1], rp[x * 4 + 2], H, S, V);
                if (V >= 135 && S <= 70) hdrWhiteTextPx++;
            }
        }
        int totalModalSockets = 0;
        for (const auto& sl : det.augment_slots) totalModalSockets += sl.filled_sockets + sl.empty_sockets;
        if (det.augment_slots.empty() || (hdrWhiteTextPx < 30 && totalModalSockets == 0 && !det.augment_modify_mode)) {
            augmentModalOpen = false;
            det.augment_slots.clear();
            det.augment_pending_id.clear();
            det.augment_modify_mode = false;
            det.screen_type = "gameplay";
        }
    }

    // Detect both 3-column shops (#ShopTab at x=62..112) and 4-column shops (shop_slot_1 shifts #ShopTab off-left,
    // leaving the #2C2233 wood frame + center footer coin/gold invariant) as well as tooltip-occluded #ShopTab.
    // Do NOT let item hover tooltips (greenCard) hijack an open Shop!
    bool shopCandidate = !augmentModalOpen && !det.sideshow_detected &&
                         (goldLavka >= 0.032f || (shopWood >= 0.28f && shopFooterGold >= 0.018f));
    if (shopCandidate && leftGreen < 0.65f) {
        auto identifyAugment = [&](int cx, int cy, int textX, int textY, json* outEffect = nullptr, bool hasCurse = false) -> std::string {
            // Compare ALL 3 banks (ability, item, equipped souvenirs). When a card is cursed, Valve overlays a
            // red Eldritch eye on the top-left quadrant of the 24x24 icon, so use the curse-masked banks!
            // When a hero skill and owned hero souvenir share the same icon and score within 0.08, break the tie
            // using the card's actual Russian/English stat line via ReadShopEffect!
            std::string abilId, itemId, souvId;
            float abilSc = 0.0f, itemSc = 0.0f, souvSc = 0.0f;
            std::string id;
            float score = -1.0f;
            int x = 0, y = 0;
            const auto& abilMap = hasCurse ? ability_augments_cursed_ : ability_augments_;
            if (auto h = abilMap.find(det.hero_id); h != abilMap.end()) {
                MatchPatch(img, cx - 12, cy - 12, h->second, 4, 1, id, score, x, y);
                if (score >= (hasCurse ? .65f : .68f)) { abilSc = score; abilId = id; }
            }
            MatchPatch(img, cx - 19, cy - 19, item_augments_, 4, 1, id, score, x, y);
            if (score >= .74f) { itemSc = score; itemId = id; }
            if (!det.owned_souvenir_ids.empty()) {
                const auto& souvBank = hasCurse ? souvenir_augments_cursed_ : souvenir_augments_;
                MatchPatch(img, cx - 12, cy - 12, souvBank, 3, 1, id, score, x, y);
                DisambiguateSouvenirForHero(id, det.hero_id);
                if (score >= .74f &&
                    std::find(det.owned_souvenir_ids.begin(), det.owned_souvenir_ids.end(), id) != det.owned_souvenir_ids.end()) {
                    souvSc = score; souvId = id;
                }
            }
            std::string bestId = abilId;
            float bestSc = abilSc;
            if (itemSc > bestSc) { bestSc = itemSc; bestId = itemId; }
            if (souvSc > bestSc) { bestSc = souvSc; bestId = souvId; }
            if (!abilId.empty() && !souvId.empty() && (bestId == abilId || bestId == souvId) &&
                std::fabs(abilSc - souvSc) <= 0.08f) {
                json abEff = ReadShopEffect(img, shop_text_, abilId, textX, textY);
                json svEff = ReadShopEffect(img, shop_text_, souvId, textX, textY);
                if (!abEff.empty() && svEff.empty()) {
                    if (outEffect) *outEffect = std::move(abEff);
                    return abilId;
                }
                if (!svEff.empty() && abEff.empty()) {
                    if (outEffect) *outEffect = std::move(svEff);
                    return souvId;
                }
            }
            if (outEffect && !bestId.empty()) *outEffect = ReadShopEffect(img, shop_text_, bestId, textX, textY);
            return bestId;
        };

        // Exact Valve Panorama CSS geometry for DOTADarkCarnivalShop (stride = 302px @ 1080p = 220.35px @ 788p).
        // Each extra item column expands the centered shop by +302px, shifting columns left by 110px and Specials right by 110px.
        // AspectRatio16x10 sets x: -20px instead of -54px (+25px canonical shift).
        struct ShopLayout {
            int nCols = 0;
            int headerX[5]{};
            int baseX[5]{};
            int specialsDx = 0;
            int footerDx = 0;
        };
        static const ShopLayout kStdLayouts[2] = {
            {3, {223, 444, 664, 0, 0}, {160, 381, 602, 0, 0}, 0, 0},
            {4, {113, 334, 554, 774, 0}, {51, 271, 492, 712, 0}, 110, 0},
        };
        static const ShopLayout k1610Layouts[2] = {
            {4, {138, 359, 579, 799, 0}, {76, 296, 516, 737, 0}, 135, 25},
            {3, {248, 469, 689, 0, 0}, {185, 406, 627, 0, 0}, 25, 25},
        };

        auto layoutHeaderContrast = [&](const ShopLayout& lay) -> float {
            float sum = 0.0f;
            for (int ci = 0; ci < lay.nCols; ci++) {
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, lay.headerX[ci], 134, lay.headerX[ci] + 56, 175, mn, sd, mx);
                sum += sd;
            }
            return lay.nCols > 0 ? sum / (float)lay.nCols : 0.0f;
        };

        struct HeaderHit { int ci; int headerX; int baseX; std::string tid; float tsc; };
        auto probeLayout = [&](const ShopLayout& lay, std::vector<HeaderHit>& outHits, float minScore = 0.68f) {
            outHits.clear();
            for (int ci = 0; ci < lay.nCols; ci++) {
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, lay.headerX[ci] - 8, 126, lay.headerX[ci] + 64, 183, mn, sd, mx);
                if (sd < 14.0f && mx < 90) continue;
                std::string tid;
                float tsc = 0.0f;
                MatchPatch(img, lay.headerX[ci], 134, item_56_, 8, 2, tid, tsc, bx, by);
                if (!tid.empty() && tsc >= minScore) {
                    outHits.push_back({ci, lay.headerX[ci], lay.baseX[ci], std::move(tid), tsc});
                }
            }
        };

        ShopLayout activeLayout = kStdLayouts[0];
        std::vector<HeaderHit> headerHits;

        // Order standard 3-col vs 4-col by fast header-box contrast so the active layout matches on the first pass!
        int order[2] = {0, 1};
        if (layoutHeaderContrast(kStdLayouts[1]) > layoutHeaderContrast(kStdLayouts[0])) {
            order[0] = 1;
            order[1] = 0;
        }
        for (int idx : order) {
            std::vector<HeaderHit> cand;
            probeLayout(kStdLayouts[idx], cand, 0.68f);
            if (cand.size() >= 2) {
                activeLayout = kStdLayouts[idx];
                // Once layout is confirmed by >=2 crisp headers, re-probe with 0.62f to recover affordable-glow columns!
                if ((int)cand.size() < activeLayout.nCols) probeLayout(activeLayout, cand, 0.62f);
                headerHits = std::move(cand);
                break;
            }
        }
        // Fallback for native 16:10 screens (.AspectRatio16x10 shifts the entire shop +25px right)
        if (headerHits.size() < 2) {
            int o1610[2] = {0, 1};
            if (layoutHeaderContrast(k1610Layouts[1]) > layoutHeaderContrast(k1610Layouts[0])) {
                o1610[0] = 1;
                o1610[1] = 0;
            }
            for (int idx : o1610) {
                if (layoutHeaderContrast(k1610Layouts[idx]) < 18.0f) continue;
                std::vector<HeaderHit> cand;
                probeLayout(k1610Layouts[idx], cand);
                if (cand.size() >= 2) {
                    activeLayout = k1610Layouts[idx];
                    headerHits = std::move(cand);
                    break;
                }
            }
        }
        // Check for 5-column shop (shop_slot_1 + Temperance tarot): middle 3 columns align with 3-col layout,
        // while column 4 sits at headerX[2] + 221 and Specials shifts +220px right.
        if (activeLayout.nCols == 3 && headerHits.size() >= 2) {
            int col4Hx = activeLayout.headerX[2] + 221;
            int col4Bx = activeLayout.baseX[2] + 220;
            if (col4Hx + 56 + 8 <= img.w) {
                float mn = 0, sd = 0; uint8_t mx = 0;
                PatchStats(img, col4Hx, 134, col4Hx + 56, 175, mn, sd, mx);
                if (sd >= 24.0f) {
                    std::string tid;
                    float tsc = 0.0f;
                    MatchPatch(img, col4Hx, 134, item_56_, 8, 2, tid, tsc, bx, by);
                    if (!tid.empty() && tsc >= 0.72f) {
                        for (auto& h : headerHits) h.ci += 1;
                        headerHits.push_back({4, col4Hx, col4Bx, std::move(tid), tsc});
                        activeLayout.nCols = 5;
                        activeLayout.specialsDx += 220;
                    }
                }
            }
        }

        for (const auto& hh : headerHits) {
            int ci = hh.ci;
            int colHeaderX = hh.headerX;
            int colBaseX = hh.baseX;
            const std::string& tid = hh.tid;
            float tsc = hh.tsc;

            DetectedShopColumn col;
            col.col_index = ci;
            col.target_id = tid;
            col.score = tsc;
            col.header_x = colHeaderX;
            col.base_x = colBaseX;

            // Detect .ItemLockButton.Locked (purple circle + white border/pin right above header icon)
            int pinPurp = 0, pinBright = 0;
            for (int y = 106; y < 126; y++) {
                const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = std::max(0, colHeaderX + 14); x < std::min(img.w, colHeaderX + 42); x++) {
                    int H, S, V;
                    BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                    if (H >= 115 && H <= 150 && S >= 55 && V >= 105) pinPurp++;
                    if (V >= 185) pinBright++;
                }
            }
            col.is_pinned = (pinPurp >= 90 && pinBright >= 30);

            // Search target's official recipe components in this column ROI [y=198..605, x=colX-14..colX+58]
            std::vector<std::string> candIds;
            if (const auto* to = db.FindItem(tid); to && to->contains("recipe") && (*to)["recipe"].is_object() &&
                (*to)["recipe"].contains("variants") && !(*to)["recipe"]["variants"].empty()) {
                for (const auto& variant : (*to)["recipe"]["variants"])
                    for (const auto& cv : variant) {
                        std::string cid = cv.get<std::string>();
                        if (std::find(candIds.begin(), candIds.end(), cid) == candIds.end()) candIds.push_back(cid);
                    }
            }

            struct CompHit { int y; std::string cid; float sc; int x; };
            std::vector<CompHit> rawHits;
            int rx0 = std::max(0, colBaseX - 14), rx1 = std::min(img.w, colBaseX + 58);
            const int dim44 = 44 * 32 * 3;
            std::vector<float> patchVec(dim44);
            for (const auto& cid : candIds) {
                auto tit = item_44_norm_.find(cid);
                if (tit == item_44_norm_.end()) continue;
                const float* tpl = tit->second.data();
                // Coarse 2px scan -> 1px refine!
                auto evalPos = [&](int xx, int yy) -> float {
                    if (xx < 0 || yy < 0 || xx + 44 > img.w || yy + 32 > img.h) return -1.0f;
                    int k = 0;
                    for (int r = 0; r < 32; r++) {
                        const uint8_t* row = img.bgra.data() + ((size_t)(yy + r) * img.w + xx) * 4;
                        for (int c = 0; c < 44; c++) {
                            patchVec[k++] = (float)row[c * 4 + 0];
                            patchVec[k++] = (float)row[c * 4 + 1];
                            patchVec[k++] = (float)row[c * 4 + 2];
                        }
                    }
                    if (!NormalizeZeroMean(patchVec.data(), dim44)) return -1.0f;
                    return DotProd(tpl, patchVec.data(), dim44);
                };
                for (int yy = 198; yy <= 605 - 32; yy += 3) {
                    float bestSc = -1.f;
                    int bestX = rx0;
                    for (int xx = rx0; xx <= rx1 - 44; xx += 2) {
                        float sc = evalPos(xx, yy);
                        if (sc > bestSc) {
                            bestSc = sc;
                            bestX = xx;
                        }
                    }
                    if (bestSc < 0.62f) continue;
                    int hitX = bestX, hitY = yy;
                    for (int dy = -2; dy <= 2; ++dy)
                        for (int dx = -2; dx <= 2; ++dx) {
                            float sc = evalPos(bestX + dx, yy + dy);
                            if (sc > bestSc) {
                                bestSc = sc;
                                hitX = bestX + dx;
                                hitY = yy + dy;
                            }
                        }
                    if (bestSc >= 0.70f) rawHits.push_back({hitY, cid, bestSc, hitX});
                }
            }
            std::sort(rawHits.begin(), rawHits.end(), [](const auto& a, const auto& b) { return a.sc > b.sc; });
            std::vector<CompHit> peaks;
            for (const auto& hit : rawHits) {
                if (std::none_of(peaks.begin(), peaks.end(), [&](const auto& p) { return std::abs(p.y - hit.y) < 27; })) peaks.push_back(hit);
            }
            rawHits.swap(peaks);
            std::sort(rawHits.begin(), rawHits.end(), [](const auto& a, const auto& b) { return a.y < b.y; });

            for (size_t idx = 0; idx < rawHits.size(); idx++) {
                int absY = rawHits[idx].y, absX = rawHits[idx].x;
                int nextY = (idx + 1 < rawHits.size()) ? rawHits[idx + 1].y : std::min(612, absY + 210);
                int cardH = nextY - absY;

                float bright = 0, dummySd = 0; uint8_t dummyMx = 0;
                PatchStats(img, absX, absY, absX + 44, absY + 32, bright, dummySd, dummyMx);

                int goldPx = 0, markupPx = 0, greenOwnedPx = 0;
                for (int y = absY + 14; y < std::min(img.h, absY + 33); y++) {
                    const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                    for (int x = absX + 46; x < std::min(img.w, absX + 155); x++) {
                        int H, S, V;
                        BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                        if (H >= 14 && H <= 38 && S > 80 && V > 140) goldPx++;
                        if ((H <= 10 || H >= 170) && S > 110 && V > 115) markupPx++;
                        if (H >= 42 && H <= 85 && S > 60 && V > 75) greenOwnedPx++;
                    }
                }
                int discPx = 0;
                for (int y = std::max(0, absY - 20); y < std::min(img.h, absY + 6); y++) {
                    const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                    for (int x = absX + 80; x < std::min(img.w, absX + 195); x++) {
                        int H, S, V;
                        BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                        if (H >= 42 && H <= 84 && S > 95 && V > 115) discPx++;
                    }
                }

                DetectedShopComponent compDet;
                compDet.item_id = rawHits[idx].cid;
                compDet.score = rawHits[idx].sc;
                ShopPriceMeta priceMeta;
                compDet.observed_price = ReadShopPrice(img, absX + 45, absY + 12, 111, 25, &priceMeta);
                compDet.x = absX;
                compDet.y = absY;
                // Detect both darkened owned icons AND naturally bright green icons (e.g. Talisman of Evasion) showing green "OWNED" / "ЕСТЬ У ВАС"
                compDet.owned_dimmed = (goldPx < 10 && bright < 38.0f) ||
                                       (compDet.observed_price < 0 && goldPx < 10 && markupPx < 10 && greenOwnedPx >= 60);
                compDet.has_discount = (discPx > 30) || priceMeta.has_discount_arrow;

                if (cardH >= 75) {
                    int belowEnd = std::min(612, absY + std::min(cardH - 6, 205));
                    auto aug = ReadAugmentBands(img, absX, absY + 34, belowEnd);
                    compDet.has_curse = aug.has_curse;
                    compDet.augment_tier = aug.tier;
                    compDet.has_augment = !aug.tier.empty();
                    if (compDet.has_augment) {
                        compDet.augment_target_id = identifyAugment(absX + 156, absY + 57, absX + 6, absY + 59, &compDet.augment_effect, compDet.has_curse);
                    }
                }
                // Plain unaffordable red prices lack a ▲ arrow; only mark price_markup when ReadShopPrice saw an actual
                // red ▲ arrow (or as fallback when price failed to parse on an augmented non-discounted card).
                compDet.price_markup = priceMeta.has_markup_arrow ||
                                       (compDet.observed_price < 0 && markupPx > 5 && !compDet.has_discount && compDet.has_augment);
                if (compDet.observed_price > 0) {
                    const auto* itemDef = db.FindItem(compDet.item_id);
                    int baseCost = itemDef ? itemDef->value("total_cost", 0) : 0;
                    // Rare/Legendary augments add +500..+1800g surcharge on cheap components (e.g. Belt of Strength 450 -> 1250g!),
                    // while non-augmented markup is at most ~2x base (guarding cheap items like Wizard Hat 250g against '▲500' -> '4500').
                    int maxAllowed = compDet.has_augment
                                         ? std::max(baseCost * 3, baseCost + 2000)
                                         : (compDet.price_markup ? std::max(baseCost * 2 + 120, (baseCost * 5) / 2)
                                                                 : (baseCost * 2));
                    if (baseCost >= 100 && (compDet.observed_price < baseCost / 3 || compDet.observed_price > maxAllowed)) {
                        compDet.observed_price = -1;
                    }
                }
                col.components.push_back(std::move(compDet));
            }
            det.shop_columns.push_back(std::move(col));
        }

        int totalShopComps = 0;
        for (const auto& c : det.shop_columns) totalShopComps += (int)c.components.size();
        // Prevent combat/boss false positives (even purple boss smoke + glowing orange orb in footer):
        // require >=1 matched recipe component + shop wood/footer, OR (for hypothetical 0-component shops)
        // full wood+footer backdrop PLUS valid OCR-decoded footer gold digits!
        float shopGoldConf = 0.0f;
        int shopGoldDigits = 0;
        int shopGold = (det.shop_columns.size() >= 2)
                           ? ReadShopFooterGold(img, gold_atlas_, shopGoldConf, activeLayout.footerDx, &shopGoldDigits)
                           : -1;
        const bool hasFooterDigits = (shopGold >= 0 && shopGoldConf >= 0.62f);
        const bool hasRealShopBackdrop = (shopWood >= 0.34f && shopFooterGold >= 0.025f);
        bool confirmedShop = det.shop_columns.size() >= 2 &&
                             ((!det.hero_id.empty() && ((totalShopComps >= 1 && (hasRealShopBackdrop || shopWood >= 0.20f || shopFooterGold >= 0.018f)) ||
                                                        (shopWood >= 0.42f && shopFooterGold >= 0.040f && hasFooterDigits))) ||
                              (det.hero_id.empty() && totalShopComps >= 2));
        if (confirmedShop) {
            det.screen_type = "shop";
            const int sdx = activeLayout.specialsDx;
            det.shop_specials_dx = sdx;
            // Cross-check / recover gold from the clean dark-background Shop footer bar.
            // Never let a tooltip-truncated fewer-digit footer value overwrite a valid more-digit HUD gold reading!
            if (shopGold >= 0 && shopGoldConf >= 0.60f) {
                bool safeReplace = (det.gold < 0) ||
                                   (shopGoldDigits >= hudGoldDigits && shopGoldConf >= hudGoldConf - 0.04f) ||
                                   (hudGoldConf < 0.62f && shopGoldConf >= 0.72f);
                if (safeReplace && shopGold != det.gold) {
                    det.gold = shopGold;
                }
            }
            // Dynamically locate the bottom of the top-right shop_augment scroll (2-line scrolls end ~y=180..198;
            // tall 8-line cursed dual-ability scrolls like Whirling Axes extend to y=292 with price at y=304!),
            // stopping cleanly 24px below the tier/curse band so short scrolls never bleed into LTO #1.
            int scrollBottomY = 0;
            auto scroll = ReadAugmentBands(img, 823 + sdx, 116, 305, &scrollBottomY, true);
            if (!scroll.tier.empty()) {
                scroll.target_id = identifyAugment(984 + sdx, 135, 831 + sdx, 137, &scroll.effect, scroll.has_curse);
                const int pY = (scrollBottomY > 0) ? (scrollBottomY - 2) : 174;
                const int pH = (scrollBottomY > 0) ? 38 : 115;
                scroll.price = ReadShopPrice(img, 866 + sdx, pY, 103, pH);
                scroll.x = 918 + sdx;
                scroll.y = 148;
                if (scroll.price > 0 || !scroll.target_id.empty()) det.shop_augment = std::move(scroll);
            }
            // Limited Time Offers (supports both 1-LTO 44x32 items and lto_slot_1 .MultipleLimitedTimeOffers compact 35x25 items/28x28 augments + souvenirs!)
            struct LtoCand {
                int x = 0, y = 0, iconH = 32;
                std::string id, kind;
                float score = 0.0f;
            };
            std::vector<LtoCand> ltoRaw;
            const int ltoX = 830 + sdx;
            // Anchor LTO vertical window below the detected shop_augment scroll so tall 8-line scrolls pushing LTO #2
            // down to y=424..445 are still captured, while normal scrolls stay strictly within [235..412]!
            // Step y by 2px with padY=0 (every icon is within <=1px vertically, zero mod-3 parity blind spots + 25% faster!).
            const int ltoY0 = (scrollBottomY > 0) ? std::max(235, scrollBottomY + 42) : 235;
            const int ltoY1 = (scrollBottomY > 0) ? std::clamp(scrollBottomY + 185, 412, 468) : 412;
            for (int y = ltoY0; y <= ltoY1; y += 2) {
                // Reject icons inside a hovered inventory/ability tooltip bleeding into the Specials column:
                // (a) bright blue/green/red tooltip bands left of ltoX (V >= 68), OR
                // (b) Dota 2's dark-teal tooltip body (#10171C: B>R+2, G>R+2) completely covering the purple wood gutter left of Specials!
                int leftBright = 0, leftTot = 0;
                for (int ty = y + 2; ty < std::min(img.h, y + 24); ty += 2) {
                    const uint8_t* rp = img.bgra.data() + (size_t)ty * img.w * 4;
                    for (int tx = std::max(0, ltoX - 42); tx < std::max(0, ltoX - 8); tx += 2) {
                        int mx = std::max({(int)rp[tx * 4 + 0], (int)rp[tx * 4 + 1], (int)rp[tx * 4 + 2]});
                        if (mx >= 68) leftBright++;
                        leftTot++;
                    }
                }
                if (leftTot > 0 && (float)leftBright / (float)leftTot >= 0.35f) continue;
                int gapTeal = 0, gapPurp = 0, gapTot = 0;
                for (int ty = std::max(0, y - 10); ty < std::min(img.h, y + 38); ty += 2) {
                    const uint8_t* rp = img.bgra.data() + (size_t)ty * img.w * 4;
                    for (int tx = std::max(0, 802 + sdx); tx < std::min(img.w, 821 + sdx); tx += 2) {
                        int b = rp[tx * 4 + 0], g = rp[tx * 4 + 1], r = rp[tx * 4 + 2];
                        if (r >= g + 2 && b >= g + 2) gapPurp++;
                        if (g > r + 2 && b > r + 2 && std::max({b, g, r}) >= 18) gapTeal++;
                        gapTot++;
                    }
                }
                if (gapTot > 0 && gapPurp == 0 && (float)gapTeal / (float)gapTot >= 0.65f) continue;

                float ltoMn = 0, ltoSd = 0;
                uint8_t ltoMx = 0;
                PatchStats(img, ltoX - 8, y, ltoX + 52, y + 36, ltoMn, ltoSd, ltoMx);
                if (ltoSd < 18.0f || ltoMx < 80) continue;

                LtoCand best;
                std::string id;
                float sc = 0.0f;
                int px = 0, py = 0;

                MatchPatchXY(img, ltoX, y, item_44_, 4, 0, 2, id, sc, px, py);
                if (!id.empty() && sc >= 0.72f && sc > best.score) best = {px, py, 32, id, "item", sc};

                if (best.score < 0.80f && !item_35_.ids.empty()) {
                    MatchPatchXY(img, ltoX, y, item_35_, 4, 0, 2, id, sc, px, py);
                    if (!id.empty() && sc >= 0.74f && sc > best.score) best = {px, py, 25, id, "item", sc};
                }
                MatchPatchXY(img, ltoX + 2, y, souv_30_, 6, 0, 2, id, sc, px, py);
                if (!id.empty() && sc >= 0.72f && sc > best.score) best = {px, py, 30, id, "souvenir", sc};

                if (best.score < 0.78f && !souvenir_augments_.ids.empty()) {
                    MatchPatchXY(img, ltoX + 4, y + 2, souvenir_augments_, 6, 0, 2, id, sc, px, py);
                    if (!id.empty() && sc >= 0.64f) {
                        std::string rid; float rsc = -1.0f; int rpx = px, rpy = py;
                        MatchPatchXY(img, px, py, souvenir_augments_, 1, 1, 1, rid, rsc, rpx, rpy);
                        if (rsc > sc) { id = std::move(rid); sc = rsc; px = rpx; py = rpy; }
                    }
                    if (!id.empty() && sc >= 0.74f && sc > best.score) best = {px, py, 24, id, "souvenir", sc};
                }

                if (!rand_aug_38_.ids.empty()) {
                    MatchPatchXY(img, ltoX, y, rand_aug_38_, 6, 0, 2, id, sc, px, py);
                    if (!id.empty() && sc >= 0.72f && sc > best.score) best = {px, py, 38, id, "augment", sc};
                }
                if (best.score < 0.80f && !rand_aug_28_.ids.empty()) {
                    MatchPatchXY(img, ltoX, y, rand_aug_28_, 6, 0, 2, id, sc, px, py);
                    if (!id.empty() && sc >= 0.74f && sc > best.score) best = {px, py, 28, id, "augment", sc};
                }
                if (best.score < 0.80f && !shop_tools_35_.ids.empty()) {
                    MatchPatchXY(img, ltoX, y, shop_tools_35_, 4, 0, 2, id, sc, px, py);
                    if (!id.empty() && sc >= 0.72f && sc > best.score) best = {px, py, 25, id, "tool", sc};
                }
                if (best.score < 0.80f && !shop_tools_44_.ids.empty()) {
                    MatchPatchXY(img, ltoX, y, shop_tools_44_, 4, 0, 2, id, sc, px, py);
                    if (!id.empty() && sc >= 0.72f && sc > best.score) best = {px, py, 32, id, "tool", sc};
                }
                if (!best.id.empty()) ltoRaw.push_back(std::move(best));
            }
            std::sort(ltoRaw.begin(), ltoRaw.end(), [](const LtoCand& a, const LtoCand& b) { return a.score > b.score; });
            std::vector<LtoCand> ltoPeaks;
            for (const auto& c : ltoRaw) {
                if (std::none_of(ltoPeaks.begin(), ltoPeaks.end(), [&](const LtoCand& p) { return std::abs(p.y - c.y) < 42; })) {
                    ltoPeaks.push_back(c);
                    if (ltoPeaks.size() >= 2) break;
                }
            }
            std::sort(ltoPeaks.begin(), ltoPeaks.end(), [](const LtoCand& a, const LtoCand& b) { return a.y < b.y; });
            for (const auto& pk : ltoPeaks) {
                LimitedOffer offer;
                offer.kind = pk.kind;
                offer.id = pk.id;
                offer.score = pk.score;
                offer.x = 910 + sdx;
                offer.y = pk.y;
                if (pk.kind == "item") {
                    const TemplateBank& bank = (pk.iconH == 25) ? item_35_ : item_44_;
                    MatchPatch(img, pk.x, pk.y, bank, 2, 1, offer.id, offer.score, bx, by);
                    offer.y = by;
                } else if (pk.kind == "souvenir") {
                    const TemplateBank& bank = (pk.iconH == 24) ? souvenir_augments_ : souv_30_;
                    MatchPatch(img, pk.x, pk.y, bank, 2, 1, offer.id, offer.score, bx, by);
                    DisambiguateSouvenirForHero(offer.id, det.hero_id);
                    offer.y = by;
                } else if (pk.kind == "augment") {
                    const TemplateBank& bank = (pk.iconH == 28) ? rand_aug_28_ : rand_aug_38_;
                    MatchPatch(img, pk.x, pk.y, bank, 2, 1, offer.id, offer.score, bx, by);
                    offer.y = by;
                } else if (pk.kind == "tool") {
                    const TemplateBank& bank = (pk.iconH == 25) ? shop_tools_35_ : shop_tools_44_;
                    MatchPatch(img, pk.x, pk.y, bank, 2, 1, offer.id, offer.score, bx, by);
                    offer.y = by;
                }
                // Skip already-purchased (dimmed/sold-out) Limited Time Offers!
                {
                    float dMn = 0, dSd = 0; uint8_t dMx = 0;
                    PatchStats(img, bx + 4, offer.y + 4, bx + std::max(16, pk.iconH - 2), offer.y + std::max(16, pk.iconH - 2), dMn, dSd, dMx);
                    if (dMn < 36.0f && dMx < 120) continue;
                }
                int priceY = offer.y + 20;
                int priceH = 40;
                offer.price = ReadShopPrice(img, 865 + sdx, priceY, 102, priceH);
                // Sanity-check LTO prices against base_cost so dropped thousands (e.g. 5440->440) never look cheap!
                if (offer.kind == "souvenir" && offer.price > 0) {
                    const auto* s = db.FindSouvenir(offer.id);
                    int base = s ? s->value("base_cost", 0) : 0;
                    if (base > 0 && (offer.price < base / 3 || offer.price > 2 * base)) offer.price = -1;
                } else if (offer.kind == "item" && offer.price > 0) {
                    const auto* itDef = db.FindItem(offer.id);
                    int base = itDef ? itDef->value("total_cost", 0) : 0;
                    if (base >= 400 && (offer.price < base / 3 || offer.price > 2 * base)) offer.price = -1;
                }
                det.limited_offers.push_back(std::move(offer));
            }
            det.shop_life_price = ReadShopPrice(img, 870 + sdx, 596, 90, 22);
            int slv = -1;
            DetectShopLives(img, sdx, det.shop_life_price, slv, det.shop_can_buy_life);
            if (det.lives < 0 && slv >= 0) {
                det.lives = slv;
            } else if (det.lives >= 0) {
                // Trust unobstructed top-left HUD lives (never let an occluded shop panel downgrade 4/4 -> 1!)
                det.shop_can_buy_life = (det.lives < 3 || (det.lives == 3 && det.shop_life_price > 0));
            }
        } else {
            det.shop_columns.clear();
        }
    }
    if (det.screen_type != "shop" && det.screen_type != "augment_choice" && !det.sideshow_detected && !det.hero_id.empty()) {
      if (greenCard >= 0.50f) {
        // Verify dark modal container backdrop below cards (y=516..534), dark header scrim ABOVE cards (y=210..236),
        // & sharp card bottom border (y=506..516). Kills combat grass / swamp / boss / duck pond / loading screen FPs!
        float cardBelowDark = regionFracStep(520, 516, 880, 534, 3, [](int, int, int V) { return V < 52; });
        float aboveCardsDark = regionFracStep(430, 210, 960, 236, 3, [](int, int, int V) { return V < 58; });
        float cardEdgeJump = 0.0f;
        {
            auto bandJump = [&](int y0, int y1) -> float {
                float sumJump = 0.0f; int cntJump = 0;
                for (int x = 520; x < 880; x += 4) {
                    float lo = 255.0f, hi = 0.0f;
                    for (int y = y0; y < y1; y++) {
                        const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                        float lum = ((float)p[0] + p[1] + p[2]) / 3.0f;
                        lo = std::min(lo, lum);
                        hi = std::max(hi, lum);
                    }
                    sumJump += (hi - lo);
                    cntJump++;
                }
                return cntJump > 0 ? sumJump / (float)cntJump : 0.0f;
            };
            // Check both uncursed card bottom border (506..516) and cursed souvenir card bottom border (528..542)!
            cardEdgeJump = std::max(bandJump(506, 516), bandJump(528, 542));
        }
        const float minEdge = (leftGreen >= 0.65f) ? 12.0f : 18.0f;
        if (cardBelowDark >= 0.52f && aboveCardsDark >= 0.40f && cardEdgeJump >= minEdge) {
        // Test souvenir cards first, including all three random augment cog icons.
        static const int kSouvX[3] = {453, 682, 912};
        std::vector<DetectedSouvenirCard> cards;
        int knownCnt = 0, highConf = 0;
        for (int idx = 0; idx < 3; idx++) {
            int cx = kSouvX[idx];
            int redCurse = 0;
            for (int y = 465; y < 525; y++) {
                const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = cx - 55; x < cx + 95; x++) {
                    int H, S, V;
                    BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                    if ((H <= 10 || H >= 170) && S > 90 && V > 55) redCurse++;
                }
            }
            DetectedSouvenirCard c;
            c.slot_index = idx;
            c.canon_x = cx + 20;
            c.has_curse = (redCurse > 110);

            // 1. Official Valve template match for cog_random / cog_random_rare / cog_random_legendary (52x52 + 62x62)
            std::string bestAugId;
            float bestAugSc = -1.0f;
            if (!rand_aug_52_.ids.empty()) {
                std::string aid52; float sc52 = -1.0f;
                MatchPatch(img, cx + 20 - 26, 260 - 26, rand_aug_52_, 12, 2, aid52, sc52, bx, by);
                if (sc52 > bestAugSc) { bestAugSc = sc52; bestAugId = aid52; }
            }
            if (!rand_aug_62_.ids.empty()) {
                std::string aid62; float sc62 = -1.0f;
                MatchPatch(img, cx + 20 - 31, 260 - 31, rand_aug_62_, 10, 2, aid62, sc62, bx, by);
                if (sc62 > bestAugSc) { bestAugSc = sc62; bestAugId = aid62; }
            }

            if (!bestAugId.empty() && bestAugSc >= 0.72f) {
                if (bestAugId == "evt_random_augment_legendary") c.kind = "random_souvenir_augment_legendary";
                else if (bestAugId == "evt_random_augment_rare") c.kind = "random_souvenir_augment_rare";
                else c.kind = "random_souvenir_augment";
                c.score = bestAugSc;
                knownCnt++; highConf++;
            } else {
                // 2. HSV fallback for random augment cogs (covers rainbow / pink / gold + cyan '?' even without PNGs)
                int pinkPx = 0, goldPx = 0, greenPx = 0, redPx = 0, cyanPx = 0;
                for (int y = 226; y < 288; y++) {
                    const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                    for (int x = cx - 8; x < cx + 48; x++) {
                        int H, S, V;
                        BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                        if (H >= 135 && H <= 175 && S > 90 && V > 120) pinkPx++;
                        if (H >= 16 && H <= 34 && S > 130 && V > 160) goldPx++;
                        if (H >= 42 && H <= 78 && S > 120 && V > 130) greenPx++;
                        if ((H <= 12 || H >= 170) && S > 130 && V > 140) redPx++;
                        if (y >= 238 && y < 276 && x >= cx + 4 && x < cx + 38 && H >= 90 && H <= 125 && S > 95 && V > 140) cyanPx++;
                    }
                }
                if (pinkPx >= 450 && cyanPx >= 10) {
                    c.kind = "random_souvenir_augment_rare"; c.score = 0.96f;
                    knownCnt++; highConf++;
                } else if (goldPx >= 650 && cyanPx >= 12) {
                    c.kind = "random_souvenir_augment_legendary"; c.score = 0.96f;
                    knownCnt++; highConf++;
                } else if (greenPx >= 180 && redPx >= 180 && cyanPx >= 12) {
                    c.kind = "random_souvenir_augment"; c.score = 0.94f;
                    knownCnt++; highConf++;
                } else {
                    std::string sid; float sc = 0.0f;
                    MatchPatch(img, cx, 238, souv_40_, 12, 2, sid, sc, bx, by);
                    if (!sid.empty() && sc >= 0.65f) {
                        DisambiguateSouvenirForHero(sid, det.hero_id);
                        c.kind = "souvenir"; c.souvenir_id = sid; c.score = sc;
                        knownCnt++;
                        if (sc >= 0.78f) highConf++;
                    } else {
                        c.kind = "unknown"; c.score = sc;
                    }
                }
            }
            cards.push_back(std::move(c));
        }

        float souvGap1Dark = regionFracStep(574, 320, 592, 480, 3, [](int, int, int V) { return V < 52; });
        float souvGap2Dark = regionFracStep(804, 320, 822, 480, 3, [](int, int, int V) { return V < 52; });
        if (leftGreen >= 0.65f && knownCnt >= 2 && highConf >= 2 &&
            (souvGap1Dark >= 0.45f || souvGap2Dark >= 0.45f)) {
            det.screen_type = "souvenir_choice";
            det.souvenir_cards = std::move(cards);
        } else if (cardBelowDark >= 0.72f && cardEdgeJump >= 32.0f) {
            det.screen_type = "event_choice";
            // Dynamically detect ALL green card spans right of the NPC portrait (x=360..1120 so round-summary / arena
            // floor at x=240..350 never adds a phantom 4th card shifting card #1 -> #2!).
            // Scan BOTH the bottom band (y=445..511, clean below 5-line text) AND the mid band (y=328..412, clean above
            // hovered inventory tooltips like Fairy's Trinket), preferring whichever yields more well-formed 100..220px cards!
            std::vector<int> centers;
            {
                auto scanBand = [&](int y0, int y1, int minHits) {
                    struct CardSpan { int x0, x1; };
                    std::vector<CardSpan> spans;
                    bool inSpan = false;
                    int spanStart = 0;
                    for (int x = 410; x <= 990; x++) {
                        int gh = 0;
                        for (int y = y0; y < y1; y += 2) {
                            const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                            int H, S, V;
                            BgrToHsv(p[0], p[1], p[2], H, S, V);
                            if (isGreenCard(H, S, V)) gh++;
                        }
                        bool colGreen = (gh >= minHits);
                        if (colGreen && !inSpan) {
                            spanStart = x;
                            inSpan = true;
                        } else if ((!colGreen || x == 990) && inSpan) {
                            int spanEnd = colGreen ? x : (x - 1);
                            if (spanEnd - spanStart >= 100) {
                                spans.push_back({spanStart, spanEnd});
                            }
                            inSpan = false;
                        }
                    }
                    return spans;
                };
                auto botSpans = scanBand(445, 511, 15);
                auto midSpans = scanBand(328, 412, 12);
                auto countClean = [](const auto& v) {
                    int n = 0;
                    for (const auto& s : v) {
                        int w = s.x1 - s.x0 + 1;
                        if (w >= 100 && w <= 225) n++;
                    }
                    return n;
                };
                const auto& chosen = (countClean(midSpans) > countClean(botSpans) ||
                                      (botSpans.empty() && !midSpans.empty()))
                                         ? midSpans
                                         : botSpans;
                for (const auto& s : chosen) centers.push_back((s.x0 + s.x1) / 2);
            }
            if (centers.empty()) {
                float g3 = regionFrac(890, 350, 960, 460, isGreenCard);
                centers = (g3 >= 0.45f) ? std::vector<int>{513, 701, 888} : std::vector<int>{605, 792};
            }

            std::vector<float> vf(52 * 52 * 3), vi(28 * 28 * 3);
            int recEv = 0;
            for (size_t idx = 0; idx < centers.size(); idx++) {
                int cx = centers[idx];
                float bestSc = -1.0f;
                std::string bestId = "unknown";
                std::string matchedItemId;

                // 1. Standard 52x52 + 28x28 cog/generic event icons (covers cy=278..302 -> yy=252..276)
                if (!event_full_.ids.empty()) {
                    for (int dy = -6; dy <= 18; dy += 2) {
                        for (int dx = -8; dx <= 8; dx += 2) {
                            int xx = cx - 26 + dx, yy = 258 + dy;
                            if (xx < 0 || yy < 0 || xx + 52 > img.w || yy + 52 > img.h) continue;
                            int kf = 0, ki = 0;
                            for (int r = 0; r < 52; r++) {
                                const uint8_t* row = img.bgra.data() + ((size_t)(yy + r) * img.w + xx) * 4;
                                for (int c = 0; c < 52; c++) {
                                    float b = (float)row[c * 4 + 0], g = (float)row[c * 4 + 1], rd = (float)row[c * 4 + 2];
                                    vf[kf++] = b; vf[kf++] = g; vf[kf++] = rd;
                                    if (r >= 12 && r < 40 && c >= 12 && c < 40) { vi[ki++] = b; vi[ki++] = g; vi[ki++] = rd; }
                                }
                            }
                            if (!NormalizeZeroMean(vf.data(), event_full_.dim) || !NormalizeZeroMean(vi.data(), event_inner_.dim)) continue;
                            for (size_t t = 0; t < event_full_.ids.size(); t++) {
                                float s1 = DotProd(event_full_.mat.data() + t * event_full_.dim, vf.data(), event_full_.dim);
                                float s2 = DotProd(event_inner_.mat.data() + t * event_inner_.dim, vi.data(), event_inner_.dim);
                                // Weight inner distinguishing glyph 70% over shared outer copper cog frame 30% (fixes Tubby evt_shrink vs evt_spell_amp!)
                                float sc = 0.30f * s1 + 0.70f * s2;
                                if (sc > bestSc) { bestSc = sc; bestId = event_full_.ids[t]; }
                            }
                        }
                    }
                }
                // 2. 62x62 random augment cogs (#EventOptionAugmentImage renders at 85x85 @ 1080p!)
                if (!rand_aug_62_.ids.empty()) {
                    std::string aid62; float sc62 = -1.0f;
                    MatchPatch(img, cx - 31, 258, rand_aug_62_, 10, 2, aid62, sc62, bx, by);
                    if (sc62 > bestSc && sc62 >= 0.72f) { bestSc = sc62; bestId = aid62; }
                }
                // 3. 40x40 official Valve exit.vsvg door icon (.ExitIcon renders at 48x48 @ 1080p -> ~35-40px @ 788p!)
                if (!event_leave_40_.ids.empty()) {
                    std::string lid; float lsc = -1.0f;
                    MatchPatch(img, cx - 20, 265, event_leave_40_, 10, 2, lid, lsc, bx, by);
                    if (lsc > bestSc && lsc >= 0.68f) { bestSc = lsc; bestId = lid; }
                }
                // 4. 56x41 rectangular event items (precious_egg, unwavering_condition, socket tools, tome)
                if (!event_item_56_.ids.empty()) {
                    std::string eid56; float esc56 = -1.0f;
                    MatchPatch(img, cx - 28, 264, event_item_56_, 10, 2, eid56, esc56, bx, by);
                    if (esc56 > bestSc && esc56 >= 0.64f) { bestSc = esc56; bestId = eid56; }
                }
                // 5. Fallback: any real Dota item icon offered/returned by an NPC (e.g. Проносчик collecting your item!)
                if (bestSc < 0.56f && !item_56_.ids.empty()) {
                    std::string iid; float isc = -1.0f;
                    MatchPatch(img, cx - 28, 264, item_56_, 10, 2, iid, isc, bx, by);
                    if (!iid.empty() && isc >= 0.72f) {
                        bestSc = isc;
                        bestId = "evt_item";
                        matchedItemId = iid;
                    }
                }

                DetectedEventCard ec;
                ec.slot_index = (int)idx;
                ec.canon_x = cx;
                ec.icon_id = bestSc >= 0.54f ? bestId : "unknown";
                ec.score = std::max(0.0f, bestSc);
                ec.item_id = matchedItemId;
                if (ec.icon_id == "evt_plunge" || ec.icon_id == "evt_splash") {
                    bool isPlunge = (ec.icon_id == "evt_plunge");
                    const auto amounts = db.Meta().value("splashy", json::object()).value(isPlunge ? "plunge" : "splash", json::object());
                    ec.stat_amount = amounts.value("gain", isPlunge ? 30 : 10);
                    ec.stat_loss_amount = amounts.value("loss", isPlunge ? 20 : 5);
                    ReadSplashyStats(img, cx, isPlunge, splashy_atlas_, ec.stat_gain, ec.stat_loss);
                }
                if (ec.icon_id != "unknown") recEv++;
                det.event_cards.push_back(std::move(ec));
            }
            // Tubby ("КРЕПЫШ") uniquely offers {evt_grow, evt_shrink, evt_gold}: disambiguate copper-cog confusion on evt_grow!
            {
                bool hasShrink = false, hasGold = false, hasGrow = false;
                for (const auto& ec : det.event_cards) {
                    if (ec.icon_id == "evt_shrink") hasShrink = true;
                    else if (ec.icon_id == "evt_gold") hasGold = true;
                    else if (ec.icon_id == "evt_grow") hasGrow = true;
                }
                if (hasShrink && hasGold && !hasGrow && det.event_cards.size() == 3) {
                    for (auto& ec : det.event_cards) {
                        if (ec.icon_id != "evt_shrink" && ec.icon_id != "evt_gold") {
                            if (ec.icon_id == "unknown") recEv++;
                            ec.icon_id = "evt_grow";
                            break;
                        }
                    }
                }
            }
            bool onlyLeaveCard = (det.event_cards.size() < 2) &&
                                 std::all_of(det.event_cards.begin(), det.event_cards.end(),
                                             [](const DetectedEventCard& c) { return c.icon_id == "evt_leave" || c.icon_id == "unknown"; });
            float maxEvScore = 0.0f;
            for (const auto& c : det.event_cards) {
                if (c.icon_id != "unknown") maxEvScore = std::max(maxEvScore, c.score);
            }
            const bool weakSingleEvNoise = (recEv == 1 && maxEvScore < 0.68f);
            if (onlyLeaveCard || weakSingleEvNoise || (recEv == 0 && (cardEdgeJump < 52.0f || centers.size() < 2 || aboveCardsDark < 0.65f))) {
                det.screen_type = "gameplay";
                det.event_cards.clear();
                det.needs_ai_fallback = false;
            } else {
                det.needs_ai_fallback = (recEv == 0);
            }
        }
        }
      }
    } else if (det.hero_id.empty() && det.screen_type != "shop") {
        // Post-game Victory ribbon ("ПОБЕДА" / "VICTORY" / "胜利"): uniform green top-center banner with white text
        auto isVicGreen = [](int H, int S, int V) { return H >= 55 && H <= 95 && S >= 55 && V >= 45 && V <= 200; };
        auto isVicWhite = [](int, int S, int V) { return S <= 45 && V >= 195; };
        float grnL = regionFracStep(460, 100, 585, 145, 2, isVicGreen);
        float grnR = regionFracStep(585, 100, 710, 145, 2, isVicGreen);
        float wht  = regionFracStep(460, 100, 710, 145, 2, isVicWhite);
        if (grnL >= 0.50f && grnR >= 0.50f && wht >= 0.025f && wht <= 0.35f) {
            det.victory_detected = true;
            det.screen_type = "victory";
            det.needs_ai_fallback = false;
        } else {
            det.screen_type = "other";
            det.needs_ai_fallback = true;
        }
    }

    det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
    remember();
    return det;
}

void BlitResampleSubrect(const RgbaImage& src, float sx0, float sy0, float sx1, float sy1,
                         RgbaImage& dst, int dx0, int dy0, int dx1, int dy1) {
    const int dw = dx1 - dx0, dh = dy1 - dy0;
    if (dw <= 0 || dh <= 0 || src.empty() || dst.empty()) return;
    const float scaleX = (sx1 - sx0) / (float)dw;
    const float scaleY = (sy1 - sy0) / (float)dh;
    const bool downscale = (scaleX >= 1.0f && scaleY >= 1.0f);

    if (downscale) {
        for (int dy = 0; dy < dh; dy++) {
            float fy0 = std::clamp(sy0 + dy * scaleY, 0.0f, (float)src.h);
            float fy1 = std::clamp(sy0 + (dy + 1) * scaleY, 0.0f, (float)src.h);
            int iy0 = std::clamp((int)std::floor(fy0), 0, src.h - 1);
            int iy1 = std::clamp((int)std::ceil(fy1) - 1, iy0, src.h - 1);
            uint8_t* outRow = dst.bgra.data() + ((size_t)(dy0 + dy) * dst.w + dx0) * 4;
            for (int dx = 0; dx < dw; dx++) {
                float fx0 = std::clamp(sx0 + dx * scaleX, 0.0f, (float)src.w);
                float fx1 = std::clamp(sx0 + (dx + 1) * scaleX, 0.0f, (float)src.w);
                int ix0 = std::clamp((int)std::floor(fx0), 0, src.w - 1);
                int ix1 = std::clamp((int)std::ceil(fx1) - 1, ix0, src.w - 1);
                float sum[4] = {}, wsum = 0.0f;
                for (int yy = iy0; yy <= iy1; yy++) {
                    float wy = std::min(fy1, (float)(yy + 1)) - std::max(fy0, (float)yy);
                    if (wy <= 0.0f) continue;
                    const uint8_t* srow = src.bgra.data() + (size_t)yy * src.w * 4;
                    for (int xx = ix0; xx <= ix1; xx++) {
                        float wx = std::min(fx1, (float)(xx + 1)) - std::max(fx0, (float)xx);
                        float w = wx * wy;
                        if (w <= 0.0f) continue;
                        const uint8_t* sp = srow + (size_t)xx * 4;
                        sum[0] += sp[0] * w;
                        sum[1] += sp[1] * w;
                        sum[2] += sp[2] * w;
                        sum[3] += sp[3] * w;
                        wsum += w;
                    }
                }
                uint8_t* dp = outRow + (size_t)dx * 4;
                if (wsum > 0.0f) {
                    float inv = 1.0f / wsum;
                    dp[0] = (uint8_t)std::clamp((int)std::lround(sum[0] * inv), 0, 255);
                    dp[1] = (uint8_t)std::clamp((int)std::lround(sum[1] * inv), 0, 255);
                    dp[2] = (uint8_t)std::clamp((int)std::lround(sum[2] * inv), 0, 255);
                    dp[3] = (uint8_t)std::clamp((int)std::lround(sum[3] * inv), 0, 255);
                } else {
                    const uint8_t* sp = src.bgra.data() + ((size_t)iy0 * src.w + ix0) * 4;
                    dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
                }
            }
        }
    } else {
        for (int dy = 0; dy < dh; dy++) {
            float fy = sy0 + (dy + 0.5f) * scaleY - 0.5f;
            int y0 = std::clamp((int)std::floor(fy), 0, src.h - 1);
            int y1 = std::min(src.h - 1, y0 + 1);
            float ty = std::clamp(fy - y0, 0.0f, 1.0f);
            uint8_t* outRow = dst.bgra.data() + ((size_t)(dy0 + dy) * dst.w + dx0) * 4;
            for (int dx = 0; dx < dw; dx++) {
                float fx = sx0 + (dx + 0.5f) * scaleX - 0.5f;
                int x0 = std::clamp((int)std::floor(fx), 0, src.w - 1);
                int x1 = std::min(src.w - 1, x0 + 1);
                float tx = std::clamp(fx - x0, 0.0f, 1.0f);
                const uint8_t* p00 = src.bgra.data() + ((size_t)y0 * src.w + x0) * 4;
                const uint8_t* p10 = src.bgra.data() + ((size_t)y0 * src.w + x1) * 4;
                const uint8_t* p01 = src.bgra.data() + ((size_t)y1 * src.w + x0) * 4;
                const uint8_t* p11 = src.bgra.data() + ((size_t)y1 * src.w + x1) * 4;
                uint8_t* dp = outRow + (size_t)dx * 4;
                for (int c = 0; c < 4; c++) {
                    float a = p00[c] + (p10[c] - p00[c]) * tx;
                    float b = p01[c] + (p11[c] - p01[c]) * tx;
                    dp[c] = (uint8_t)std::clamp((int)std::lround(a + (b - a) * ty), 0, 255);
                }
            }
        }
    }
}

// Maps ANY native Dota 2 resolution (16:9 FullHD/2K/4K, 16:10, 21:9) into our exact 1:1 square-pixel
// canonical 1280x788 space where Valve Panorama's 1080p-logical left/center/right anchors align sub-pixel identically!
RgbaImage CanonicalizeTo1280x788(const RgbaImage& rawImg) {
    if (rawImg.empty()) return rawImg;
    float aspect = (float)rawImg.w / (float)std::max(1, rawImg.h);
    constexpr float kCanonAspect = 1280.0f / 788.0f;  // 1.624365
    if ((rawImg.w == 1280 && rawImg.h == 788) ||
        (!rawImg.compacted_ultrawide && std::fabs(aspect - kCanonAspect) < 0.015f)) {
        return (rawImg.w == 1280 && rawImg.h == 788) ? rawImg : ResizeBgra(rawImg, 1280, 788);
    }

    RgbaImage out;
    out.w = 1280;
    out.h = 788;
    out.compacted_ultrawide = true;
    out.bgra.resize((size_t)1280 * 788 * 4, 0);

    const float pp = (float)rawImg.h / 788.0f;  // Raw pixels per 1 canonical pixel (uniform X & Y!)
    constexpr float kCxCanon = 1280.0f * ((0.50f - 0.19f) / 0.68f);  // 583.5294 px

    // 1. Center-anchored canvas (Shop, Souvenir/Event choices, Augment socketing, Inventory, Skills)
    // CompactUltrawideDota keeps the original 19%..87% strip. Its width
    // varies with aspect ratio. Preserve the same scale as an uncropped scan.
    const float center = rawImg.w * (rawImg.compacted_ultrawide ? kCxCanon / 1280.0f : 0.5f);
    const float sx0 = center - kCxCanon * pp;
    const float sx1 = center + (1280.0f - kCxCanon) * pp;
    BlitResampleSubrect(rawImg, sx0, 0.0f, sx1, (float)rawImg.h, out, 0, 0, 1280, 788);

    // 2. Top-left HUD strip (Hero portrait, Allies, Lives — horizontal-align: left)
    BlitResampleSubrect(rawImg, 0.0f, 0.0f, 376.0f * pp, 75.0f * pp, out, 0, 0, 376, 75);

    // 3. Bottom-right HUD strip (Gold #Currency & Owned Souvenirs — horizontal-align: right)
    BlitResampleSubrect(rawImg, (float)rawImg.w - 348.0f * pp, (float)rawImg.h - 99.0f * pp,
                        (float)rawImg.w, (float)rawImg.h, out, 932, 689, 1280, 788);

    return out;
}

}  // namespace dh
