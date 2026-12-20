#include "shop_price.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace dh {
namespace {
struct Pattern {
    int digit, width, height;
    uint64_t bits;
};
// Canonical 8 x 8 masks of the small red and gold numerals in shop labels.
constexpr Pattern patterns[] = {
    {9, 5, 7, 0x3838fcffffc3e33cULL},
    {7, 5, 8, 0x1c183838e0e0ff3cULL},
    {5, 5, 8, 0xf8e0f83c07043c38ULL},
    {1, 3, 5, 0xf8f8f8fffffff8f8ULL},
    {5, 4, 7, 0xf0f0ff0f0f033f3fULL},
    {5, 4, 8, 0xffc0c0fc0f0fff3cULL},
    {1, 3, 7, 0xf8f8f8f8f8f8fff8ULL},
    {3, 4, 7, 0xfff03c3f3f30f03cULL},
    {5, 4, 7, 0xf3c0f0ffff030fffULL},
    {0, 6, 7, 0x7e67e7e7e766761eULL},
    {4, 4, 6, 0xf0fcfcc3fcf0f0f0ULL},
    {5, 3, 8, 0xffe000ff1f07ff1fULL},
    {0, 5, 7, 0x03c3c3c3c3e7ff04ULL},
    {1, 3, 8, 0xf8f8f8f8f8f8fff8ULL},
    {0, 5, 8, 0x3cffe7c3c3e3ff3cULL},
    {0, 6, 8, 0x7e7ee7e7e7e67e78ULL},
    {0, 6, 8, 0x1e7f67e7e7677f1eULL},
    {1, 3, 7, 0xe0e0e0e0e0e0ffffULL},
    {4, 4, 6, 0xf0fcfcf033fcfcf0ULL},
    {0, 6, 7, 0x160161e1e167771eULL},
    {9, 6, 8, 0x1870f0fee6e7fe10ULL},
    {5, 4, 9, 0x0ffff0f03f0f3f0cULL},
    {0, 6, 7, 0x7e6767e7e7e7671eULL},
    {6, 5, 7, 0x1c0707ffff3c1c38ULL},
    {2, 4, 8, 0x03033c30f0f0ff0cULL},
    {8, 5, 7, 0x3fe3e33c3c27e33cULL},
    {5, 4, 8, 0xfcc0c0ff0f0fffffULL},
    {9, 6, 8, 0x0810707867e77f1eULL},
    {5, 4, 6, 0xc0fcfc3c0fffffffULL},
};
struct Span {
    int first, last;
};
bool colored(const uint8_t* p, bool red) {
    int b = p[0], g = p[1], r = p[2];
    return red
        ? (r > 108 && r - b > 40 && r - g > 36 && g < 155)
        : (r > 125 && r - b > 53 && g > 113 && g - b > 40 && r - g < 85);
}
const uint8_t* pixel(const RgbaImage& img, int x, int y) { return img.bgra.data() + 4 * ((size_t)y * img.w + x); }
// Antialiasing can join adjacent digits after normalizing a wide capture. Anchor
// three/four-digit prices to the coin, then compare the luminance of each glyph
// before falling back to separated spans. 0..9 are quantized intensities.
constexpr char priceCoin[] =
    "1111111001111111111"
    "0111111112344320111"
    "0245665336888873101"
    "1588888667899885101"
    "1588888777777663101"
    "0246888877644441111"
    "0014788888521210111"
    "1003677766310001111"
    "1012334333200001111"
    "0001333232110111111"
    "0000111111000111111";
constexpr char priceDigits[][64] = {
    "000100002686202697961497379359405955840585474057327647620466630",
    "000111001256300158940013794000038400003740000363000037300002530",
    "011221114787411467972022389300027820114861113772103786421477663",
    "001221002687410256983011279400258620137851001157301226730246751",
    "000011100014410013761002696101468611465763146677401236620001440",
    "122321015887411696531178321116975211357841100385123358412566520",
    "000132000157301158400149842026987522674473265017414644730245531",
    "122222215787742567994111387120048511126721103751111663111254111",
    "012320014887313884972388387226989412576841374157237636620366520",
    "001221003677412786784397248628735851477884012575100156300135300",
};

inline int sampleChannel(const uint8_t* p, int channel) {
    if (channel == 3) return (29 * (int)p[0] + 150 * (int)p[1] + 77 * (int)p[2]) >> 8;
    return (int)p[channel];
}

template<int W, int H>
float glyphMatch(const RgbaImage& img, int x, int y, int channel, const char* pattern) {
    int a = 0, b = 0, aa = 0, bb = 0, ab = 0;
    for (int j = 0; j < H; ++j) {
        const auto* row = pixel(img, x, y + j);
        for (int i = 0; i < W; ++i) {
            int v = sampleChannel(row + 4 * i, channel), t = *pattern++ - '0';
            a += v; b += t; aa += v * v; bb += t * t; ab += v * t;
        }
    }
    constexpr float n = W * H;
    float variance = aa - a * (a / n);
    const float minSd = (channel == 3) ? 9.5f : 22.0f;
    if (variance < minSd * minSd * n) return 0;
    return (ab - a * (b / n)) / std::sqrt(variance * (bb - b * (b / n)));
}

// Half-pixel (hx, hy in {0, 1}) template matcher: eliminates +/-0.5px subpixel phase loss
// on thin 5x8 shop numerals across ultrawide/1440p/4K rescaling and 4:2:0 red text!
// channel==3 computes full-resolution Luma Y (immune to 4:2:0 Cr chroma blur on unaffordable red digits!).
template<int W, int H>
float glyphMatchSub(const RgbaImage& img, int x, int y, int hx, int hy, int channel, const char* pattern) {
    if (hx == 0 && hy == 0) return glyphMatch<W, H>(img, x, y, channel, pattern);
    if (x < 0 || y < 0 || x + W + hx > img.w || y + H + hy > img.h) return 0;
    const int scale = (1 + hx) * (1 + hy);
    double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
    for (int j = 0; j < H; ++j) {
        const auto* r0 = pixel(img, x, y + j);
        const auto* r1 = hy ? pixel(img, x, y + j + 1) : r0;
        for (int i = 0; i < W; ++i) {
            int v;
            if (hx && hy) {
                v = sampleChannel(r0 + 4 * i, channel) + sampleChannel(r0 + 4 * (i + 1), channel) +
                    sampleChannel(r1 + 4 * i, channel) + sampleChannel(r1 + 4 * (i + 1), channel);
            } else if (hx) {
                v = sampleChannel(r0 + 4 * i, channel) + sampleChannel(r0 + 4 * (i + 1), channel);
            } else {
                v = sampleChannel(r0 + 4 * i, channel) + sampleChannel(r1 + 4 * i, channel);
            }
            int t = *pattern++ - '0';
            a += v; b += t; aa += (double)v * v; bb += t * t; ab += (double)v * t;
        }
    }
    constexpr double n = W * H;
    double variance = aa - a * (a / n);
    const double minSd = ((channel == 3) ? 9.0 : 20.0) * scale;
    if (variance < minSd * minSd * n) return 0;
    return (float)((ab - a * (b / n)) / std::sqrt(variance * (bb - b * (b / n))));
}

int readJoinedPricePass(const RgbaImage& img, int x0, int y0, int w, int h, int cx, int cy,
                        bool bodyIsRed, int digitCh, ShopPriceMeta* outMeta) {
    // Adaptive top-ink threshold calibrated to the 3 trailing digits so dim 4:2:0 red digits
    // (peak ~170-185) aren't dropped at 149 while dark purple background (<85) is still rejected.
    int bodyPeakR = 0, bodyPeakSig = 0;
    for (int y = cy; y < std::min(img.h, cy + 9); ++y) {
        for (int x = std::max(x0, cx - 26); x < std::min(img.w, cx - 2); ++x) {
            const uint8_t* p = pixel(img, x, y);
            bodyPeakR = std::max(bodyPeakR, (int)p[2]);
            bodyPeakSig = std::max(bodyPeakSig, sampleChannel(p, digitCh));
        }
    }
    const int inkThr = std::clamp((int)std::lround(bodyPeakR * 0.62), 108, 150);

    // Prevent narrow '1' template (whose top-left (1,1..2) and lower-left rows 4..8, cols 1..2 are blank!)
    // from sliding onto '3' or '4' and stealing ~0.82 score (killing margin or winning).
    const int emptyInkThr = (digitCh == 3)
                                ? std::max(58, (int)std::lround(bodyPeakSig * 0.68))
                                : std::max(95, (int)std::lround(bodyPeakR * 0.48));
    auto scoreDigit = [&](int d, int gx, int gy, int hx, int hy) -> float {
        float s = glyphMatchSub<7, 9>(img, gx, gy, hx, hy, digitCh, priceDigits[d]);
        if (d == 1 && s > 0.60f) {
            int llInk = 0;
            const int xOff = gx + hx;
            const int yOff = gy + hy;
            if (yOff + 1 < img.h) {
                for (int c = 1; c <= 2 && xOff + c < img.w; ++c) {
                    if (sampleChannel(pixel(img, xOff + c, yOff + 1), digitCh) >= emptyInkThr) llInk++;
                }
            }
            for (int r = 4; r <= 8 && yOff + r < img.h; ++r) {
                for (int c = 1; c <= 2 && xOff + c < img.w; ++c) {
                    if (sampleChannel(pixel(img, xOff + c, yOff + r), digitCh) >= emptyInkThr) llInk++;
                }
            }
            if (llInk >= 2) s -= 0.16f;
        }
        return s;
    };

    // Match the 3 trailing digits right-to-left FIRST in half-pixel coordinates (gx2 = 2*gx + hx),
    // anchoring each digit to prevGx2 (6.0px pitch after narrow '1', 7.0px after wider digits).
    int amount = 0;
    int bodyDigits[3]{};
    int bodyDys2[3]{};
    int prevGx2 = (cx - 9) * 2;
    for (int pos = 0; pos < 3; ++pos) {
        const int baseGx2 = (pos == 0) ? ((cx - 9) * 2) : (prevGx2 - (bodyDigits[pos - 1] == 1 ? 12 : 14));
        const int dx2Max = (pos == 0) ? 4 : 2;
        std::array<float, 10> scores{};
        std::array<int, 10> bestDy2{};
        std::array<int, 10> bestGx2{};
        for (int dy2 = 0; dy2 <= 4; ++dy2) {
            const int gy = cy + (dy2 >> 1);
            const int hy = dy2 & 1;
            if (gy + 9 + hy > img.h) continue;
            for (int dx2 = -2; dx2 <= dx2Max; ++dx2) {
                const int gx2 = baseGx2 + dx2;
                const int gx = gx2 >> 1;
                const int hx = gx2 & 1;
                if (gx < x0 || gx + 7 + hx > img.w) continue;
                for (int d = 0; d < 10; ++d) {
                    float s = scoreDigit(d, gx, gy, hx, hy);
                    if (s > scores[d]) {
                        scores[d] = s;
                        bestDy2[d] = dy2;
                        bestGx2[d] = gx2;
                    }
                }
            }
        }
        auto winner = std::max_element(scores.begin(), scores.end());
        int digit = (int)(winner - scores.begin());
        float score = *winner;
        *winner = 0;
        float secondGlobal = *std::max_element(scores.begin(), scores.end());
        // Evaluate runner-up margin within ±0.5px of the winning glyph's aligned box so a 1.5px-shifted
        // '4' in empty left margin cannot veto a clean '6' or '8', while still requiring digit to win globally!
        float secondAligned = 0.0f;
        for (int dy2 = std::max(0, bestDy2[digit] - 1); dy2 <= std::min(4, bestDy2[digit] + 1); ++dy2) {
            const int gy = cy + (dy2 >> 1), hy = dy2 & 1;
            if (gy + 9 + hy > img.h) continue;
            for (int gx2 = bestGx2[digit] - 1; gx2 <= bestGx2[digit] + 1; ++gx2) {
                const int gx = gx2 >> 1, hx = gx2 & 1;
                if (gx < x0 || gx + 7 + hx > img.w) continue;
                for (int d = 0; d < 10; ++d) {
                    if (d == digit) continue;
                    secondAligned = std::max(secondAligned, scoreDigit(d, gx, gy, hx, hy));
                }
            }
        }
        float minMargin = (score >= 0.80f) ? 0.022f : ((score >= 0.76f) ? 0.030f : 0.04f);
        float alignedMargin = score - secondAligned;
        bool globalOk = (score >= secondGlobal + 0.004f) || (score >= secondGlobal && alignedMargin >= 0.045f);
        bool strongMatch = globalOk &&
                           ((score >= .73f && alignedMargin >= minMargin) ||
                            (score >= .70f && alignedMargin >= 0.10f));
        if (!strongMatch) return -1;
        bodyDigits[pos] = digit;
        bodyDys2[pos] = bestDy2[digit];
        prevGx2 = bestGx2[digit];
        static constexpr int pow10[] = {1, 10, 100, 1000};
        amount += digit * pow10[pos];
    }

    // Exact top-row anchor of the matched 3 body digits (eliminates ±1px coin alignment drift).
    std::sort(bodyDys2, bodyDys2 + 3);
    const int bodyY = cy + ((bodyDys2[1] + 1) >> 1);
    const int prevGx = prevGx2 >> 1;

    auto topInkAt = [&](int gx) {
        int peak = 0;
        for (int y = bodyY; y < std::min(img.h, bodyY + 4); ++y)
            for (int x = std::max(x0, gx - 1); x < std::min(img.w, gx + 7); ++x)
                peak = std::max(peak, (int)pixel(img, x, y)[2]);
        return peak;
    };

    // Detect Valve's discount ▼ (green) and markup ▲ (shorter red triangle sitting below cap-height with flat wide base)
    // so neither gets misread as a thousands '4' (e.g. "▲ 675" -> 4675) nor triggers
    // the 5-digit guard on "▲ 1 063" / "▲ 1 275" / "▲ 4 120"!
    auto probeArrowAt = [&](int gx, int leftPad, bool& outGreen, bool& outRed) {
        outGreen = false;
        outRed = false;
        int grnPx = 0, redBotPx = 0, topRedPeak = 0, maxBaseRowRed = 0;
        for (int y = bodyY; y < std::min(img.h, bodyY + 9); ++y) {
            int rowRed = 0;
            for (int x = std::max(x0, gx - leftPad); x < std::min(img.w, gx + 6); ++x) {
                const uint8_t* p = pixel(img, x, y);
                int b = p[0], g = p[1], r = p[2];
                if (g > 85 && g - r > 14 && g - b > 16) grnPx++;
                if (y <= bodyY + 1) topRedPeak = std::max(topRedPeak, r);
                const bool isRedPx = (r > 105 && r - g > 34 && r - b > 38);
                if (y >= bodyY + 3 && y <= bodyY + 6 && isRedPx) {
                    redBotPx++;
                    if (y >= bodyY + 4) rowRed++;
                }
            }
            maxBaseRowRed = std::max(maxBaseRowRed, rowRed);
        }
        if (grnPx >= 6) { outGreen = true; return; }
        if (!bodyIsRed && redBotPx >= 8 && maxBaseRowRed >= 5) { outRed = true; return; }
        // Red ▲ markup triangle: flat >=5px wide red base at bodyY+4..6, NO bright cap-height ink at bodyY..bodyY+1!
        if (redBotPx >= 10 && maxBaseRowRed >= 5 && topRedPeak < std::min(inkThr, 108)) outRed = true;
    };
    auto isArrowAt = [&](int gx, int leftPad = 1) {
        bool g = false, r = false;
        probeArrowAt(gx, leftPad, g, r);
        return g || r;
    };

    const int thouX = prevGx - (bodyDigits[2] == 1 ? 8 : 9);
    // If an ▲/▼ arrow sits immediately left of thouX (e.g. "▲ 4120 RED" or "▲ 1063 RED"), thouX MUST be a thousands digit!
    bool arrLeftG = false, arrLeftR = false;
    if (thouX - 8 >= x0) probeArrowAt(thouX - 8, 3, arrLeftG, arrLeftR);
    const bool arrowLeftOfThou = arrLeftG || arrLeftR;
    bool arrAtG = false, arrAtR = false;
    if (thouX >= x0) probeArrowAt(thouX, 1, arrAtG, arrAtR);
    const bool thousands = (thouX >= x0) && (arrowLeftOfThou || !(arrAtG || arrAtR)) &&
                           (topInkAt(thouX) > inkThr || topInkAt(thouX + 2) > inkThr);
    if (thousands) {
        if (cx < x0 + 30) return -1;
        // Only apply 5-digit truncation guard when a REAL non-arrow digit sits clearly left of the thousands digit
        // (use thouX - 9 so a dx=-1..-2 shifted thousands '1' never triggers its own 5-digit guard!).
        if (thouX - 9 >= x0 && !arrowLeftOfThou && topInkAt(thouX - 9) > inkThr) return -1;
        std::array<float, 10> scores{};
        for (int dy2 = -2; dy2 <= 2; ++dy2) {
            int gy2 = bodyY * 2 + dy2;
            if (gy2 < y0 * 2) continue;
            int gy = gy2 >> 1, hy = gy2 & 1;
            if (gy + 9 + hy > img.h) continue;
            for (int dx2 = -4; dx2 <= 4; ++dx2) {
                int gx2 = thouX * 2 + dx2;
                if (gx2 < x0 * 2) continue;
                int gx = gx2 >> 1, hx = gx2 & 1;
                if (gx + 7 + hx > img.w) continue;
                for (int d = 0; d < 10; ++d)
                    scores[d] = std::max(scores[d], scoreDigit(d, gx, gy, hx, hy));
            }
        }
        auto winner = std::max_element(scores.begin(), scores.end());
        int digit = (int)(winner - scores.begin());
        float score = *winner;
        *winner = 0;
        float second = *std::max_element(scores.begin(), scores.end());
        float minMargin = (score >= 0.80f) ? 0.022f : ((score >= 0.76f) ? 0.032f : 0.04f);
        bool strongMatch = (score >= .73f && score - second >= minMargin) ||
                           (score >= .70f && score - second >= 0.10f);
        if (digit == 0 || !strongMatch) return -1;
        amount += digit * 1000;
        if (outMeta) {
            outMeta->has_discount_arrow = arrLeftG;
            outMeta->has_markup_arrow = arrLeftR;
        }
    } else {
        if (bodyDigits[2] == 0) return -1;
        if (outMeta) {
            outMeta->has_discount_arrow = arrAtG;
            outMeta->has_markup_arrow = arrAtR;
        }
    }
    return amount;
}

int readJoinedPrice(const RgbaImage& img, int x0, int y0, int w, int h, ShopPriceMeta* outMeta) {
    int cx = 0, cy = 0;
    float best = .83f;
    for (int y = y0; y + 11 <= y0 + h; ++y) {
        for (int x = x0 + 24; x + 19 <= x0 + w; ++x) {
            if (!colored(pixel(img, x + 6, y + 5), false)) continue;
            float match = glyphMatch<19, 11>(img, x, y, 1, priceCoin);
            if (match > best) { best = match; cx = x; cy = y; }
        }
    }
    if (!cx) return -1;

    // Check whether the 3 body digits are red (unaffordable) vs gold (affordable) BEFORE digit matching:
    // on red text, full-resolution Luma Y (ch=3) eliminates 4:2:0 Cr chroma blur that fills the holes of '8'!
    int bodyRedPx = 0, bodyGoldPx = 0;
    for (int y = cy; y < std::min(img.h, cy + 10); ++y) {
        for (int x = std::max(x0, cx - 26); x < std::min(img.w, cx - 2); ++x) {
            const uint8_t* p = pixel(img, x, y);
            if (colored(p, true)) bodyRedPx++;
            else if (colored(p, false)) bodyGoldPx++;
        }
    }
    const bool bodyIsRed = (bodyRedPx > bodyGoldPx * 2 && bodyRedPx >= 8);
    if (bodyIsRed) {
        if (int p = readJoinedPricePass(img, x0, y0, w, h, cx, cy, true, 3, outMeta); p > 0) return p;
    }
    return readJoinedPricePass(img, x0, y0, w, h, cx, cy, bodyIsRed, 2, outMeta);
}
std::vector<Span> spans(const RgbaImage& img, int x0, int y0, int x1, int y1, bool red) {
    std::vector<Span> result;
    for (int x = x0; x < x1; ++x) {
        bool set = false;
        for (int y = y0; y < y1 && !set; ++y)
            set = colored(pixel(img, x, y), red);
        if (!set) continue;
        if (!result.empty() && result.back().last + 1 == x)
            result.back().last = x;
        else
            result.push_back({x, x});
    }
    return result;
}
int digitAt(const RgbaImage& img, Span column, int top, int bottom, bool red) {
    int first = bottom, last = top - 1;
    for (int y = top; y < bottom; ++y)
        for (int x = column.first; x <= column.last; ++x)
            if (colored(pixel(img, x, y), red)) {
                first = std::min(first, y);
                last = std::max(last, y);
            }
    int w = column.last - column.first + 1, h = last - first + 1;
    if (h < 5 || h > 13 || w > 9) return -1;
    uint64_t bits = 0;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            if (colored(pixel(img, column.first + (2 * x + 1) * w / 16, first + (2 * y + 1) * h / 16), red)) bits |= uint64_t{1} << (8 * y + x);
    std::array<double, 10> scores{};
    for (const auto& pat : patterns) {
        double dice = 2.0 * std::popcount(bits & pat.bits) / (std::popcount(bits) + std::popcount(pat.bits));
        double score = dice - 0.1 * std::abs((double)w / h - (double)pat.width / pat.height);
        scores[pat.digit] = std::max(scores[pat.digit], score);
    }
    auto best = std::max_element(scores.begin(), scores.end());
    int digit = (int)(best - scores.begin());
    double score = *best;
    *best = 0;
    const double minScore = red ? 0.84 : 0.89;
    return score >= minScore && score - *std::max_element(scores.begin(), scores.end()) >= 0.045 ? digit : -1;
}
}
int ReadShopPrice(const RgbaImage& img, int x0, int y0, int width, int height, ShopPriceMeta* outMeta) {
    if (outMeta) *outMeta = {};
    if (img.empty() || x0 < 0 || y0 < 0 || x0 + width > img.w || y0 + height > img.h) return -1;
    if (int joined = readJoinedPrice(img, x0, y0, width, height, outMeta); joined > 0) return joined;
    const auto golden = spans(img, x0, y0, x0 + width, y0 + height, false);
    for (auto coin = golden.rbegin(); coin != golden.rend(); ++coin) {
        int cw = coin->last - coin->first + 1;
        if (cw < 10 || cw > 20) continue;
        int top = y0 + height, bottom = y0 - 1;
        for (int x = coin->first; x <= coin->last; ++x)
            for (int y = y0; y < y0 + height; ++y)
                if (colored(pixel(img, x, y), false)) {
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
        if (bottom - top < 3 || bottom - top > 13) continue;
        top = std::max(y0, top - 2);
        bottom = std::min(y0 + height, bottom + 3);
        for (bool red : {false, true}) {
            auto cols = spans(img, std::max(x0, coin->first - 50), top, coin->first, bottom, red);
            int right = coin->first, amount = 0, factor = 1, mostSignificant = -1;
            for (auto col = cols.rbegin(); col != cols.rend(); ++col) {
                int maxGap = (factor == 1000) ? 11 : 8;  // Russian thousands space is wider than inter-digit gap
                if (right - col->last > maxGap) break;
                // Guard against the low-sitting red markup triangle (▲) being misread as a leading '4' (e.g. 560 -> 4560)
                if (factor >= 1000) {
                    int topHits = 0;
                    for (int y = top; y < std::min(bottom, top + 4); ++y)
                        for (int x = col->first; x <= col->last; ++x)
                            if (colored(pixel(img, x, y), red)) topHits++;
                    if (topHits == 0) break;
                }
                int digit = digitAt(img, *col, top, bottom, red);
                if (digit < 0 || factor > 10000) {
                    if (factor == 1000) break;  // Ignore non-digit markup arrow to the left of a clean 3-digit price
                    mostSignificant = -1;
                    break;
                }
                amount += digit * factor;
                factor *= 10;
                right = col->first;
                mostSignificant = digit;
            }
            // If we read a 3-digit suffix (e.g. 300 / 440), check whether an unread thousands digit exists just left of it!
            if (factor == 1000 && mostSignificant > 0) {
                int leftTopInk = 0;
                for (int y = top; y < std::min(bottom, top + 4); ++y)
                    for (int x = std::max(x0, right - 12); x < std::max(x0, right - 3); ++x)
                        if (colored(pixel(img, x, y), red)) leftTopInk++;
                if (leftTopInk >= 3) mostSignificant = -1;  // Refuse to truncate a 4-digit price into 3 digits!
            }
            if (factor >= 100 && mostSignificant > 0) return amount;
        }
    }
    return -1;
}
}
