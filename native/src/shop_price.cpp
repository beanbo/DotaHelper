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

template<int W, int H>
float glyphMatch(const RgbaImage& img, int x, int y, int channel, const char* pattern) {
    int a = 0, b = 0, aa = 0, bb = 0, ab = 0;
    for (int j = 0; j < H; ++j) {
        const auto* row = pixel(img, x, y + j);
        for (int i = 0; i < W; ++i) {
            int v = row[4 * i + channel], t = *pattern++ - '0';
            a += v; b += t; aa += v * v; bb += t * t; ab += v * t;
        }
    }
    constexpr float n = W * H;
    float variance = aa - a * (a / n);
    if (variance < 22 * 22 * n) return 0;
    return (ab - a * (b / n)) / std::sqrt(variance * (bb - b * (b / n)));
}

int readJoinedPrice(const RgbaImage& img, int x0, int y0, int w, int h) {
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

    // Adaptive top-ink threshold calibrated to the 3 trailing digits so dim 4:2:0 red digits
    // (peak ~170-185) aren't dropped at 149 while dark purple background (<85) is still rejected.
    int bodyPeak = 0;
    for (int y = cy; y < std::min(img.h, cy + 9); ++y)
        for (int x = std::max(x0, cx - 26); x < std::min(img.w, cx - 2); ++x)
            bodyPeak = std::max(bodyPeak, (int)pixel(img, x, y)[2]);
    const int inkThr = std::clamp((int)std::lround(bodyPeak * 0.62), 108, 150);

    auto topInk = [&](int offset) {
        int peak = 0;
        for (int y = cy; y < std::min(img.h, cy + 4); ++y)
            for (int x = std::max(x0, cx - offset - 1); x < std::min(img.w, cx - offset + 7); ++x)
                peak = std::max(peak, (int)pixel(img, x, y)[2]);
        return peak;
    };
    if (topInk(39) > inkThr) return -1;
    const bool thousands = topInk(32) > inkThr || topInk(30) > inkThr;
    if (thousands && cx < x0 + 31) return -1;
    constexpr int offsets[] = {9, 16, 23, 32};
    int amount = 0;
    int onesSeen = 0;
    for (int pos = 0; pos <= (thousands ? 3 : 2); ++pos) {
        // Match right-to-left so narrow '1' digits tighten the x-offset for digits to their left!
        int baseOff = offsets[pos] - onesSeen * 2;
        if (pos == 3 && onesSeen > 0) baseOff = std::max(28, baseOff);
        std::array<float, 10> scores{};
        int dxLo = (pos == 3) ? -2 : -1;
        int dxHi = (pos == 3) ? 2 : 1;
        for (int dy = 0; dy <= 2; ++dy)
            for (int dx = dxLo; dx <= dxHi; ++dx)
                for (int d = 0; d < 10; ++d) {
                    int gx = cx - baseOff + dx;
                    if (gx < x0 || gx + 7 > img.w || cy + dy + 9 > img.h) continue;
                    scores[d] = std::max(scores[d], glyphMatch<7, 9>(img, gx, cy + dy, 2, priceDigits[d]));
                }
        auto winner = std::max_element(scores.begin(), scores.end());
        int digit = (int)(winner - scores.begin());
        float score = *winner;
        *winner = 0;
        if (score < .73f || score - *std::max_element(scores.begin(), scores.end()) < .04f)
            return -1;
        if (pos == (thousands ? 3 : 2) && digit == 0) return -1;
        static constexpr int pow10[] = {1, 10, 100, 1000};
        amount += digit * pow10[pos];
        if (digit == 1) onesSeen++;
    }
    return amount;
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
int ReadShopPrice(const RgbaImage& img, int x0, int y0, int width, int height) {
    if (img.empty() || x0 < 0 || y0 < 0 || x0 + width > img.w || y0 + height > img.h) return -1;
    if (int joined = readJoinedPrice(img, x0, y0, width, height); joined > 0) return joined;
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
