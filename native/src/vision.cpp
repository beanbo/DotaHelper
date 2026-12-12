#include "vision.h"
#include "shop_price.h"
#include "capture.h"

#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_set>

namespace dh {

namespace {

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
    } else if (mode == "inv") {
        // Ignore top 9px keybind badges, bottom-left mana/gem corner, and bottom-right stack/charge corner
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (y < 9) continue;
                if (y >= 21 && x < 16) continue;
                if (y >= 22 && x >= 33) continue;
                outIdx.push_back(y * w + x);
            }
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
        if (de.is_regular_file() && de.path().extension() == L".png") pngs.push_back(de.path());
    }
    std::sort(pngs.begin(), pngs.end());
    return pngs;
}

void MatchPatchXY(const RgbaImage& img, int x, int y, const TemplateBank& bank,
                  int padX, int padY, int step, std::string& bestId, float& bestScore, int& bestX, int& bestY) {
    bestId.clear();
    bestScore = -1.0f;
    bestX = x;
    bestY = y;
    if (bank.ids.empty() || bank.dim <= 0) return;

    const int nTpl = (int)bank.ids.size();
    const int nPix = bank.mask_indices.empty() ? (bank.w * bank.h) : (int)bank.mask_indices.size();
    static thread_local std::vector<float> q;
    if ((int)q.size() < bank.dim) q.resize(bank.dim);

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
            if (!NormalizeZeroMean(q.data(), bank.dim)) continue;
            for (int t = 0; t < nTpl; t++) {
                float sc = DotProd(bank.mat.data() + (size_t)t * bank.dim, q.data(), bank.dim);
                if (sc > bestScore) {
                    bestScore = sc;
                    bestId = bank.ids[t];
                    bestX = xx;
                    bestY = yy;
                }
            }
        }
    }
}

void MatchPatch(const RgbaImage& img, int x, int y, const TemplateBank& bank,
                int searchPad, int step, std::string& bestId, float& bestScore, int& bestX, int& bestY) {
    MatchPatchXY(img, x, y, bank, searchPad, searchPad, step, bestId, bestScore, bestX, bestY);
}

// A card can have BOTH a bonus and a red penalty. Look for broad strips,
// ignoring the gear, small price arrows, the gold frame and the next card.
ShopAugment ReadAugmentBands(const RgbaImage& img, int x0, int y0, int end) {
    int rows[5]{};
    for (int y = y0; y < end; ++y) {
        int pixels[5]{};
        for (int x = x0 + 5; x < x0 + 139; ++x) {
            const auto* p = img.bgra.data() + 4 * ((size_t)y * img.w + x);
            int h, s, v;
            BgrToHsv(p[0], p[1], p[2], h, s, v);
            if (s < 85 || v < 40) continue;
            if (h <= 7 || h >= 170) ++pixels[0];
            else if (h >= 48 && h <= 82) ++pixels[1];
            else if (h >= 95 && h <= 122) ++pixels[2];
            else if (h >= 128 && h <= 164) ++pixels[3];
            else if (h >= 10 && h <= 34 && s >= 125 && v >= 90) ++pixels[4];
        }
        for (int i = 0; i < 5; ++i) if (pixels[i] >= 55) ++rows[i];
    }
    ShopAugment result;
    result.has_curse = rows[0] >= 5;
    constexpr const char* names[] = {"", "common", "uncommon", "rare", "legendary"};
    for (int i = 1; i < 5; ++i)
        if (rows[i] >= 5) result.tier = names[i];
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

void ReadSkillPips(const RgbaImage& img, std::vector<int>& levels, bool& ready) {
    // Allow up to 6 pips on Q/W/E (+1/+2 ability level item augments) and up to 5 pips on R (ult_max_4 souvenirs + level augments).
    static const int kSlots[4][3] = {{459, 502, 6}, {509, 552, 6}, {559, 602, 6}, {609, 650, 5}};
    levels.clear();
    int sumLvl = 0;
    for (int s = 0; s < 4; s++) {
        int x0 = kSlots[s][0], x1 = kSlots[s][1], maxP = kSlots[s][2];
        int runs = 0, runLen = 0;
        for (int x = x0; x < x1; x++) {
            int cnt = 0;
            for (int y = 730; y < 740; y++) {
                const uint8_t* px = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                if ((int)px[2] > 105 && (int)px[1] > 95 && (int)px[2] >= (int)px[0] - 5) cnt++;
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
    int goldUpPx = 0;
    for (int y = 666; y < 682; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = 458; x < 652; x++) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if (H >= 16 && H <= 34 && S > 140 && V > 175) goldUpPx++;
        }
    }
    ready = (goldUpPx >= 95 && sumLvl < 18);
}

void DetectHudAghs(const RgbaImage& img, bool& hasScepter, bool& hasShard) {
    hasScepter = false;
    hasShard = false;
    if (img.w < 685 || img.h < 746) return;
    int scepBlue = 0, shardBlue = 0;
    for (int y = 688; y < 720; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = 654; x < 682; x++) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if (H >= 90 && H <= 122 && S >= 115 && V >= 115) scepBlue++;
        }
    }
    for (int y = 720; y < 744; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = 654; x < 682; x++) {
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
    std::vector<Comp> rawComps;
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
            // Wide gold blob on the left half is the stacked-coins icon — exclude anything at/left of it!
            if (cw >= 13 && cw <= 28 && ch >= 8 && ch <= 18 && minx < mw / 2) {
                coinRight = std::max(coinRight, maxx + 2);
                continue;
            }
            bool okSize = (ch >= 9 && ch <= 19 &&
                           ((cw >= 3 && cw <= 12 && area >= 16) ||
                            (cw == 2 && ch >= 10 && area >= 12)));  // allow thin '1' digit!
            if (okSize) rawComps.push_back({minx, miny, cw, ch, area});
        }
    }

    std::vector<Comp> comps;
    for (const auto& c : rawComps) {
        if (c.x >= coinRight) comps.push_back(c);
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
        int bestD = 0;
        float bestSc = -1.0f;
        for (int d = 0; d < 10; d++) {
            float sc = DotProd(atlas.data() + d * 192, canvas, 192);
            // A wide glyph (aspect >= 0.58, e.g. '4' with faded crossbar) is never a skinny '1'!
            if (d == 1 && c.w >= 7 && c.w * 100 >= c.h * 58) sc -= 0.18f;
            if (sc > bestSc) { bestSc = sc; bestD = d; }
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
                const std::vector<float>& atlas, float& outConf) {
    outConf = 0.0f;
    if (atlas.size() < 10 * 192 || x0 < 0 || y0 < 0 || x0 + mw > img.w || y0 + mh > img.h) return -1;
    std::vector<uint8_t> m1((size_t)mw * mh, 0), m2((size_t)mw * mh, 0);
    for (int y = 0; y < mh; y++) {
        const uint8_t* row = img.bgra.data() + ((size_t)(y0 + y) * img.w + x0) * 4;
        for (int x = 0; x < mw; x++) {
            uint8_t b = row[x * 4 + 0], g = row[x * 4 + 1], r = row[x * 4 + 2];
            int H, S, V;
            BgrToHsv(b, g, r, H, S, V);
            bool norm = (H >= 14 && H <= 38 && S > 65 && V > 150);
            bool loose = (H >= 12 && H <= 38 && S > 50 && V > 140);
            bool shim = (r > 180 && g > 165 && ((int)r - (int)b) > 10);
            m1[(size_t)y * mw + x] = norm ? 1 : 0;
            m2[(size_t)y * mw + x] = (loose || shim) ? 1 : 0;
        }
    }
    int v1 = -1, n1 = 0, v2 = -1, n2 = 0;
    float c1 = 0.0f, c2 = 0.0f;
    bool ok1 = DecodeGoldMask(m1, mw, mh, minDigitX, atlas, v1, n1, c1);
    bool ok2 = DecodeGoldMask(m2, mw, mh, minDigitX, atlas, v2, n2, c2);
    if (!ok1) {
        if (ok2) { outConf = c2; return v2; }
        return -1;
    }
    if (!ok2) { outConf = c1; return v1; }
    // Only let loose/shimmer mask m2 add a digit if its confidence is genuinely high (guards against hover/coin blobs!)
    // When digit counts match, prefer m2 whenever its confidence is strong (preserves thin strokes on '4'/'2'/'8').
    if ((n2 == n1 + 1 && c2 >= 0.72f && c2 >= c1 - 0.02f) || (n2 == n1 && c2 >= 0.72f && c2 >= c1 - 0.03f)) {
        outConf = c2;
        return v2;
    }
    outConf = c1;
    return v1;
}

int ReadGold(const RgbaImage& img, const std::vector<float>& atlas, float& outConf) {
    return ReadGoldBox(img, 1198, 748, 76, 34, 9, atlas, outConf);
}

int ReadShopFooterGold(const RgbaImage& img, const std::vector<float>& atlas, float& outConf) {
    // Bottom-center Shop footer gold counter ([coins] 905) on clean dark slate background, never obscured by clicking bottom-right Shop button!
    return ReadGoldBox(img, 445, 628, 95, 36, 26, atlas, outConf);
}

int DetectHudLives(const RgbaImage& img) {
    int filled = 0;
    static const int kA[3] = {10, 26, 42};
    for (int i = 0; i < 3; i++) {
        int cnt = 0;
        for (int y = 46; y < 59; y++) {
            const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
            for (int x = 120 + kA[i]; x < 120 + kA[i] + 18; x++) {
                int H, S, V;
                BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                if ((H <= 12 || H >= 168) && S > 90 && V > 80) cnt++;
            }
        }
        if (cnt >= 65) filled++;
    }
    return (filled >= 1 && filled <= 3) ? filled : -1;
}

void DetectShopLives(const RgbaImage& img, int& outLives, bool& canBuy) {
    outLives = -1;
    canBuy = false;
    int redPx = 0;
    for (int y = 565; y < 612; y++) {
        const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
        for (int x = 845; x < 950; x++) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if ((H <= 12 || H >= 168) && S > 90 && V > 90) redPx++;
        }
    }
    if (redPx < 80) return;
    outLives = std::clamp((int)std::lround(redPx / 210.0), 1, 3);
    canBuy = (outLives < 3);
}

void PatchStats(const RgbaImage& img, int x0, int y0, int x1, int y1, float& meanOut, float& stdOut, uint8_t& maxOut) {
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
    int score = 0;
    bool any_purple = false;
    int counts[8]{};
};

ExchangeEval EvalStrangeExchangeLayout(const RgbaImage& img, int mode) {
    // mode: 0 = compacted_21x9, 1 = raw_21x9, 2 = 16x9, 3 = 16x10
    static constexpr float kY1080[8] = {257.5f, 329.5f, 401.5f, 473.5f, 545.5f, 617.5f, 689.5f, 761.5f};
    static constexpr float kDx21x9[8] = {-270.0f, -190.0f, -110.0f, -23.0f, 64.0f, 144.0f, 224.0f, 311.0f};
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
    }
    if (xs[0] - radN < 0 || xs[7] + radB >= w || ys[0] - radN < 0 || ys[7] + radB >= h) return ev;

    // 1. Sub-navigation dark purple/navy strip above the header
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
    if (subnav < 0.50f) return ev;  // Ultra-fast early exit on non-event screens (<0.05 ms!)

    // 2. Crimson curtain behind the 8x8 grid
    int bx0 = std::clamp((int)std::lround(cx0 - 300.0f * sy), 0, w - 1);
    int bx1 = std::clamp((int)std::lround(cx0 + 340.0f * sy), bx0 + 1, w);
    int by0 = std::clamp((int)std::lround(185.0f * sy), 0, h - 1);
    int by1 = std::clamp((int)std::lround(785.0f * sy), by0 + 1, h);
    int crHit = 0, crTot = 0;
    for (int y = by0; y < by1; y += 4) {
        const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
        for (int x = bx0; x < bx1; x += 4) {
            int H, S, V;
            BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            if ((H <= 12 || H >= 165) && S >= 55 && V >= 22 && V <= 145) crHit++;
            crTot++;
        }
    }
    float curtain = crTot > 0 ? (float)crHit / (float)crTot : 0.0f;
    if (curtain < 0.18f) return ev;

    // 3. Classify all 64 circular nodes + 49 inter-row crimson curtain midpoints
    int nodeHits = 0;
    int bgRedHits = 0;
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
            for (int y = cy - ri; y <= cy + ri; y += 2) {
                const uint8_t* row = img.bgra.data() + (size_t)y * w * 4;
                for (int x = cx - ri; x <= cx + ri; x += 2) {
                    int H, S, V;
                    BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                    sumV += V;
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
            if (isPurp) ev.any_purple = true;
            goldFlags[c] = isGold;
        }

        // Linear branch chain count (resilient to 1-2 tooltip-occluded interior nodes)
        int lastG = -1;
        for (int c = 0; c < 8; c++) if (goldFlags[c]) lastG = c;
        if (lastG >= 0) {
            int gCnt = 0;
            for (int c = 0; c <= lastG; c++) if (goldFlags[c]) gCnt++;
            if (gCnt >= std::max(1, lastG + 1 - 2)) {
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
                        if ((H <= 12 || H >= 165) && S >= 50 && V >= 20 && V <= 145) rh++;
                        rt++;
                    }
                }
                if (rt > 0 && (float)rh / (float)rt >= 0.48f) bgRedHits++;
            }
        }
    }

    bool rootCheck = (totalUnlocked > 0 || visibleRoots >= 5);
    ev.detected = (subnav >= 0.55f && curtain >= 0.20f && nodeHits >= 52 && bgRedHits >= 14 && rootCheck);
    ev.score = nodeHits * 2 + bgRedHits + (subnav >= 0.55f ? 20 : 0) + (curtain >= 0.20f ? 20 : 0);
    return ev;
}

bool DetectStrangeExchange(const RgbaImage& rawImg, const GameDatabase& db, LocalDetection& det) {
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
        if (ev.score > best.score) best = ev;
    }
    if (!best.detected) return false;

    det.strange_exchange_detected = true;
    det.strange_exchange_has_unspent = best.any_purple;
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

    TemplateBank itemInv, item44, item56, hero68, hero52, souv40, souv30, evFull, evInner;
    TemplateBank evLeave40, evItem56;
    TemplateBank randAug52, randAug62, randAug38;
    TemplateBank itemAugs, souvenirAugs;
    std::unordered_map<std::string, TemplateBank> abilityAugs;
    ShopTextBank shopText = LoadShopText(dir.parent_path() / "shop_affixes.json");
    InitBankMeta(itemAugs, 38, 38, "cog");
    InitBankMeta(souvenirAugs, 24, 24, "circle");
    InitBankMeta(itemInv, 44, 32, "inv");
    InitBankMeta(item44, 44, 32, "full");
    InitBankMeta(item56, 56, 41, "full");
    InitBankMeta(hero68, 68, 38, "full");
    InitBankMeta(hero52, 52, 29, "full");
    InitBankMeta(souv40, 40, 40, "circle");
    InitBankMeta(souv30, 30, 30, "circle");
    InitBankMeta(evLeave40, 40, 40, "full");
    InitBankMeta(evItem56, 56, 41, "full");
    InitBankMeta(randAug52, 52, 52, "full");
    InitBankMeta(randAug62, 62, 62, "full");
    InitBankMeta(randAug38, 38, 38, "full");

    std::vector<float> tmp(14000);
    if (db) {
        for (const auto& [hid, hero] : db->Heroes().items()) {
            auto& bank = abilityAugs[hid];
            InitBankMeta(bank, 24, 24, "circle");
            for (const char* group : {"abilities", "augment_abilities"}) {
                if (!hero.contains(group)) continue;
                for (const auto& ability : hero.at(group)) {
                    std::string id = ability.at("id");
                    RgbaImage icon;
                    if (DecodeImageFile(dir / "abilities" / (id + ".png"), icon, false))
                        AppendBankEntry(icon, id, bank, tmp);
                    else if (missing.empty()) missing = "abilities/" + id + ".png";
                }
            }
        }
    }
    // Decode each PNG ONCE (cuts startup WIC decode by 3x!) and filter out orphan Act-I PNGs not in db.Items()!
    for (const auto& p : SortedPngs(dir / "items")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        if (kIgnoreInv.count(stem)) continue;
        if (db && !db->FindItem(stem) && stem != "item_precious_egg") continue;
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        AppendBankEntry(im, stem, itemInv, tmp);
        AppendBankEntry(im, stem, item44, tmp);
        AppendBankEntry(im, stem, item56, tmp);
    }
    for (const auto& p : SortedPngs(dir / "heroes")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        AppendBankEntry(im, stem, hero68, tmp);
        AppendBankEntry(im, stem, hero52, tmp);
    }
    for (const auto& p : SortedPngs(dir / "souvenirs")) {
        std::string stem = WideToUtf8(p.stem().wstring());
        RgbaImage im;
        if (!DecodeImageFile(p, im, false)) continue;
        AppendBankEntry(im, stem, souv40, tmp);
        AppendBankEntry(im, stem, souv30, tmp);
        AppendBankEntry(im, stem, souvenirAugs, tmp);
    }

    // Event icons composited onto dark card-top gradient RGB(12, 34, 30) -> BGR(30, 34, 12)
    evFull.w = 52; evFull.h = 52; evFull.dim = 52 * 52 * 3;
    evInner.w = 28; evInner.h = 28; evInner.dim = 28 * 28 * 3;
    auto evDir = dir / "events";
    std::error_code ec;
    if (std::filesystem::exists(evDir, ec)) {
        std::vector<std::filesystem::path> pngs;
        for (const auto& de : std::filesystem::directory_iterator(evDir, ec))
            if (de.is_regular_file() && de.path().extension() == L".png") pngs.push_back(de.path());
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
            }
        }
    }

    std::unordered_map<std::string, std::vector<float>> norm44;
    for (size_t i = 0; i < item44.ids.size(); i++) {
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

    {
        std::lock_guard<std::mutex> lk(bankMu_);
        item_inv_ = std::move(itemInv);
        item_44_ = std::move(item44);
        item_56_ = std::move(item56);
        hero_68_ = std::move(hero68);
        hero_52_ = std::move(hero52);
        souv_40_ = std::move(souv40);
        souv_30_ = std::move(souv30);
        ability_augments_ = std::move(abilityAugs);
        shop_text_ = std::move(shopText);
        item_augments_ = std::move(itemAugs);
        souvenir_augments_ = std::move(souvenirAugs);
        event_full_ = std::move(evFull);
        event_inner_ = std::move(evInner);
        event_leave_40_ = std::move(evLeave40);
        event_item_56_ = std::move(evItem56);
        rand_aug_52_ = std::move(randAug52);
        rand_aug_62_ = std::move(randAug62);
        rand_aug_38_ = std::move(randAug38);
        item_44_norm_ = std::move(norm44);
        gold_atlas_ = std::move(goldAtlas);
        splashy_atlas_ = std::move(splashyAtlas);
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
            checkBank(db->Heroes(), hero_68_, "heroes");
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

RgbaImage CanonicalizeTo1280x788(const RgbaImage& rawImg);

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
    // 1. Hero (top-left slot 0) + Allies (slots 1..3)
    int bx = 0, by = 0;
    MatchPatch(img, 119, 6, hero_68_, 6, 2, det.hero_id, det.hero_score, bx, by);
    if (det.hero_score < 0.62f) det.hero_id.clear();

    // 1b. When NOT in an active match (menu / pre-game), check Strange Exchange 8x8 screen (<1 ms!)
    if (det.hero_id.empty() && DetectStrangeExchange(rawImg, db, det)) {
        det.screen_type = "strange_exchange";
        det.needs_ai_fallback = false;
        det.elapsed_ms = (MonotonicSec() - t0) * 1000.0;
        remember();
        return det;
    }

    if (!det.hero_id.empty()) {
        static const int kAllyX[3] = {192, 246, 300};
        for (int ax : kAllyX) {
            std::string aid;
            float asc = 0.0f;
            MatchPatch(img, ax, 6, hero_52_, 4, 2, aid, asc, bx, by);
            if (!aid.empty() && asc >= 0.63f && aid != det.hero_id &&
                std::find(det.ally_ids.begin(), det.ally_ids.end(), aid) == det.ally_ids.end()) {
                det.ally_ids.push_back(aid);
            }
        }
    }

    // 2. HUD Gold, 6-slot Inventory, Owned Souvenirs, Skill Pips
    float hudGoldConf = 0.0f;
    det.gold = ReadGold(img, gold_atlas_, hudGoldConf);

    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 3; col++) {
            int x = 692 + col * 48, y = 689 + row * 38;
            float mn = 0, sd = 0;
            uint8_t mx = 0;
            PatchStats(img, x + 4, y + 8, x + 40, y + 30, mn, sd, mx);
            if (sd < 24.0f && mx < 130) continue;
            std::string iid;
            float sc = 0.0f;
            MatchPatch(img, x, y, item_inv_, 4, 2, iid, sc, bx, by);
            if (!iid.empty() && sc >= 0.64f) det.inventory_ids.push_back(iid);
        }
    }

    {
        struct Hit { float sc; int px; std::string sid; };
        std::vector<Hit> hits;
        for (int x = 946; x <= 1124; x += 4) {
            float mn = 0, sd = 0; uint8_t mx = 0;
            PatchStats(img, x, 738, x + 30, 768, mn, sd, mx);
            if (sd < 32.0f || mn < 28.0f) continue;
            std::string sid; float sc = 0.0f;
            MatchPatch(img, x, 740, souv_30_, 3, 2, sid, sc, bx, by);
            if (!sid.empty() && sc >= 0.84f) hits.push_back({sc, bx, sid});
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
        ReadSkillPips(img, det.skill_levels, det.skill_point_ready);
        DetectHudAghs(img, det.has_scepter, det.has_shard);
        for (const auto& iid : det.inventory_ids) {
            if (iid == "item_ultimate_scepter" || iid == "item_ultimate_scepter_2") det.has_scepter = true;
            if (iid == "item_aghanims_shard") det.has_shard = true;
        }
        det.lives = DetectHudLives(img);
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

    float goldLavka = regionFrac(62, 140, 112, 400, [](int H, int S, int V) { return H >= 12 && H <= 32 && S >= 80 && V >= 120; });
    auto isGreenCard = [](int H, int S, int V) { return H >= 65 && H <= 105 && S >= 40 && V >= 35 && V <= 140; };
    float greenCard = std::max(regionFrac(620, 360, 760, 480, isGreenCard),
                               regionFrac(620, 445, 760, 510, isGreenCard));
    float leftGreen = regionFrac(380, 360, 480, 480, isGreenCard);
    float sockSlate = regionFrac(550, 515, 900, 545, [](int H, int S, int V) { return H >= 105 && H <= 130 && V >= 30 && V <= 95; });

    det.screen_type = !det.hero_id.empty() ? "gameplay" : "other";

    // Allow greenCard up to 0.55 on shop screens because Column 3 can contain 2 large green ("ОБЫЧНАЯ") augment cards!
    if (goldLavka >= 0.032f && greenCard < 0.55f) {
        auto identifyAugment = [&](int cx, int cy) -> std::string {
            // Only the inner artwork is invariant across gear colors and curse overlays.
            std::string id;
            float score;
            int x, y;
            if (auto h = ability_augments_.find(det.hero_id); h != ability_augments_.end()) {
                MatchPatch(img, cx - 12, cy - 12, h->second, 4, 1, id, score, x, y);
                if (score >= .72f) return id;
            }
            MatchPatch(img, cx - 19, cy - 19, item_augments_, 4, 1, id, score, x, y);
            if (score >= .74f) return id;
            if (!det.owned_souvenir_ids.empty()) {
                MatchPatch(img, cx - 12, cy - 12, souvenir_augments_, 3, 1, id, score, x, y);
                if (score >= .74f && std::find(det.owned_souvenir_ids.begin(), det.owned_souvenir_ids.end(), id)
                        != det.owned_souvenir_ids.end()) return id;
            }
            return {};
        };
        static const int kColHeaderX[3] = {223, 444, 664};
        static const int kColBaseX[3] = {160, 381, 603};
        for (int ci = 0; ci < 3; ci++) {
            std::string tid;
            float tsc = 0.0f;
            MatchPatch(img, kColHeaderX[ci], 134, item_56_, 8, 2, tid, tsc, bx, by);
            if (tid.empty() || tsc < 0.68f) continue;

            DetectedShopColumn col;
            col.col_index = ci;
            col.target_id = tid;
            col.score = tsc;

            // Detect .ItemLockButton.Locked (purple circle + white border/pin right above header icon)
            int pinPurp = 0, pinBright = 0;
            for (int y = 106; y < 126; y++) {
                const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                for (int x = kColHeaderX[ci] + 14; x < std::min(img.w, kColHeaderX[ci] + 42); x++) {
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
            int rx0 = kColBaseX[ci] - 14, rx1 = kColBaseX[ci] + 58;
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
                int nextY = (idx + 1 < rawHits.size()) ? rawHits[idx + 1].y : std::min(605, absY + 130);
                int cardH = nextY - absY;

                float bright = 0, dummySd = 0; uint8_t dummyMx = 0;
                PatchStats(img, absX, absY, absX + 44, absY + 32, bright, dummySd, dummyMx);

                int goldPx = 0, markupPx = 0;
                for (int y = absY + 14; y < std::min(img.h, absY + 33); y++) {
                    const uint8_t* row = img.bgra.data() + (size_t)y * img.w * 4;
                    for (int x = absX + 46; x < std::min(img.w, absX + 155); x++) {
                        int H, S, V;
                        BgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
                        if (H >= 14 && H <= 38 && S > 80 && V > 140) goldPx++;
                        if ((H <= 10 || H >= 170) && S > 110 && V > 115) markupPx++;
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
                compDet.observed_price = ReadShopPrice(img, absX + 45, absY + 12, 111, 25);
                compDet.y = absY;
                compDet.owned_dimmed = (goldPx < 10 && bright < 38.0f);
                compDet.has_discount = (discPx > 30);
                compDet.price_markup = (markupPx > 5);

                if (cardH >= 75) {
                    int belowEnd = std::min(610, absY + std::min(cardH - 6, 155));
                    auto aug = ReadAugmentBands(img, absX, absY + 34, belowEnd);
                    compDet.has_curse = aug.has_curse;
                    compDet.augment_tier = aug.tier;
                    compDet.has_augment = !aug.tier.empty();
                    if (compDet.has_augment) {
                        compDet.augment_target_id = identifyAugment(absX + 156, absY + 57);
                        compDet.augment_effect = ReadShopEffect(img, shop_text_, compDet.augment_target_id, absX + 6, absY + 59);
                    }
                }
                col.components.push_back(std::move(compDet));
            }
            det.shop_columns.push_back(std::move(col));
        }

        if (det.shop_columns.size() >= 2) {
            det.screen_type = "shop";
            // Cross-check / recover gold from the clean dark-background Shop footer bar (never obscured when clicking the bottom-right Shop button!)
            float shopGoldConf = 0.0f;
            int shopGold = ReadShopFooterGold(img, gold_atlas_, shopGoldConf);
            if (shopGold >= 0 && shopGoldConf >= 0.60f) {
                if (det.gold < 0 || (shopGold != det.gold && shopGoldConf >= hudGoldConf - 0.06f)) {
                    det.gold = shopGold;
                }
            }
            // The standalone scroll has its own currency line ABOVE the LTO header.
            auto scroll = ReadAugmentBands(img, 823, 116, 225);
            if (!scroll.tier.empty()) {
                scroll.target_id = identifyAugment(984, 135);
                scroll.effect = ReadShopEffect(img, shop_text_, scroll.target_id, 831, 137);
                scroll.price = ReadShopPrice(img, 866, 174, 103, 87);
                if (scroll.price > 0 || !scroll.target_id.empty()) det.shop_augment = std::move(scroll);
            }
            // LTO item or souvenir (single-pass sweep without redundant overlapping dy!)
            for (int top = 237; top <= 460; top += 50) {
                LimitedOffer offer;
                float ltoMn = 0, ltoSd = 0;
                uint8_t ltoMx = 0;
                PatchStats(img, 822, top, 882, top + 100, ltoMn, ltoSd, ltoMx);
                if (ltoSd >= 18.0f && ltoMx >= 80) {
                    std::string bestLto;
                    float bestSc = 0.0f;
                    int lx = 830, ly = top + 31;
                    for (int y = top - 2; y <= top + 72; y += 3) {
                        std::string iid;
                        float sc = 0.0f;
                        int px = 0, py = 0;
                        MatchPatchXY(img, 830, y, item_44_, 4, 0, 2, iid, sc, px, py);
                        if (sc > bestSc) {
                            bestSc = sc;
                            bestLto = iid;
                            lx = px;
                            ly = py;
                        }
                    }
                    if (!bestLto.empty() && bestSc >= 0.72f) {
                        MatchPatch(img, lx, ly, item_44_, 2, 1, offer.id, offer.score, bx, by);
                        offer.kind = "item";
                        offer.y = by;
                    } else {
                        std::string bestS;
                        float bestSsc = 0.0f;
                        int sx = 832, sy = top + 16;
                        for (int y = top - 2; y <= top + 72; y += 3) {
                            std::string sid;
                            float sc = 0.0f;
                            int px = 0, py = 0;
                            MatchPatchXY(img, 832, y, souv_30_, 6, 0, 2, sid, sc, px, py);
                            if (sc > bestSsc) {
                                bestSsc = sc;
                                bestS = sid;
                                sx = px;
                                sy = py;
                            }
                        }
                        if (!bestS.empty() && bestSsc >= 0.72f) {
                            MatchPatch(img, sx, sy, souv_30_, 2, 1, offer.id, offer.score, bx, by);
                            offer.kind = "souvenir";
                            offer.y = by;
                        } else if (!rand_aug_38_.ids.empty()) {
                            std::string bestA;
                            float bestAsc = 0.0f;
                            for (int y = top - 2; y <= top + 72; y += 4) {
                                std::string aid;
                                float sc = 0.0f;
                                int px = 0, py = 0;
                                MatchPatchXY(img, 830, y, rand_aug_38_, 6, 0, 2, aid, sc, px, py);
                                if (sc > bestAsc) {
                                    bestAsc = sc;
                                    bestA = aid;
                                    offer.y = py;
                                }
                            }
                            if (!bestA.empty() && bestAsc >= 0.72f) {
                                offer.id = bestA;
                                offer.score = bestAsc;
                                offer.kind = "augment";
                            }
                        }
                    }
                }
                if (!offer.id.empty()) {
                    offer.price = ReadShopPrice(img, 865, offer.y + 33, 102, 27);
                    // Dropping the leading digit can make an unaffordable
                    // souvenir look cheap. Never substitute its list price.
                    if (offer.kind == "souvenir" && offer.price > 0) {
                        const auto* s = db.FindSouvenir(offer.id);
                        int base = s ? s->value("base_cost", 0) : 0;
                        if (base > 0 && (offer.price < base / 3 || offer.price > 2 * base)) offer.price = -1;
                    }
                    auto same = std::find_if(det.limited_offers.begin(), det.limited_offers.end(), [&](const auto& other) { return std::abs(other.y - offer.y) < 34; });
                    if (same == det.limited_offers.end())
                        det.limited_offers.push_back(std::move(offer));
                    else if (offer.score > same->score)
                        *same = std::move(offer);
                }
            }
            int slv = -1;
            DetectShopLives(img, slv, det.shop_can_buy_life);
            det.shop_life_price = ReadShopPrice(img, 870, 596, 90, 22);
            if (slv >= 0) det.lives = slv;
        }
    } else if (greenCard >= 0.50f) {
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
                    if ((H <= 10 || H >= 170) && S > 95 && V > 65) redCurse++;
                }
            }
            DetectedSouvenirCard c;
            c.slot_index = idx;
            c.has_curse = (redCurse > 900);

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

        if (leftGreen >= 0.65f && knownCnt >= 2 && highConf >= 2) {
            det.screen_type = "souvenir_choice";
            det.souvenir_cards = std::move(cards);
        } else {
            det.screen_type = "event_choice";
            // Dynamically detect ALL green card spans BELOW the description text (y=445..510 is always clean green wood!)
            // Handles 1, 2, 3, or 4 NPC cards accurately on 16:9 & 21:9 even with 5-line descriptions (Яйкин, Смышлик)!
            std::vector<int> centers;
            {
                bool inSpan = false;
                int spanStart = 0;
                for (int x = 240; x <= 1140; x++) {
                    int gh = 0;
                    for (int y = 445; y < 511; y += 2) {
                        const uint8_t* p = img.bgra.data() + ((size_t)y * img.w + x) * 4;
                        int H, S, V;
                        BgrToHsv(p[0], p[1], p[2], H, S, V);
                        if (isGreenCard(H, S, V)) gh++;
                    }
                    bool colGreen = (gh >= 15);  // >= 45% of 33 sampled wood pixels below card text
                    if (colGreen && !inSpan) {
                        spanStart = x;
                        inSpan = true;
                    } else if ((!colGreen || x == 1140) && inSpan) {
                        int spanEnd = colGreen ? x : (x - 1);
                        if (spanEnd - spanStart >= 100) {
                            centers.push_back((spanStart + spanEnd) / 2);
                        }
                        inSpan = false;
                    }
                }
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
                                float sc = 0.5f * (s1 + s2);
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
            det.needs_ai_fallback = (recEv == 0);
        }
    } else if (sockSlate >= 0.18f && !det.hero_id.empty()) {
        det.screen_type = "augment_choice";
    } else if (det.hero_id.empty()) {
        det.screen_type = "other";
        det.needs_ai_fallback = true;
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
