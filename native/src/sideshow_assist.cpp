#include "sideshow_assist.h"
#include "capture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace dh {

const char* SideshowKindCode(SideshowKind k) {
    switch (k) {
        case SideshowKind::HeroCannonball: return "hero_cannonball";
        case SideshowKind::RollingGlobe: return "rolling_globe";
        case SideshowKind::UnicycleDerby: return "unicycle_derby";
        case SideshowKind::BalanceAct: return "balance_act";
        case SideshowKind::BigTopBrawl: return "big_top_brawl";
        default: return "none";
    }
}

const char* CannonTargetKindCode(CannonTargetKind k) {
    switch (k) {
        case CannonTargetKind::Life: return "life";
        case CannonTargetKind::Tome: return "tome";
        case CannonTargetKind::Golden: return "golden";
        case CannonTargetKind::Red: return "red";
        default: return "golden";
    }
}

json SideshowAssistState::ToJson() const {
    auto r3 = [](float v) { return std::round(v * 1000.0) / 1000.0; };
    auto r1 = [](double v) { return std::round(v * 10.0) / 10.0; };

    json j = {
        {"active", active},
        {"kind", SideshowKindCode(kind)},
        {"elapsed_sec", r1(elapsed_sec)},
    };

    if (kind == SideshowKind::HeroCannonball) {
        json tArr = json::array();
        for (const auto& t : cannon_targets) {
            tArr.push_back({
                {"id", t.id},
                {"kind", CannonTargetKindCode(t.kind)},
                {"norm_x", r3(t.norm_x)},
                {"norm_y", r3(t.norm_y)},
                {"lead_x", r3(t.lead_x)},
                {"lead_y", r3(t.lead_y)},
                {"flight_sec", r1(t.flight_sec)},
                {"red_hazard", t.red_hazard},
                {"safe_offset", t.safe_offset},
                {"value", t.value},
            });
        }
        j["cannon"] = {
            {"blast_rx", r3(cannon_blast_rx)},
            {"blast_ry", r3(cannon_blast_ry)},
            {"has_best", cannon_has_best},
            {"best_kind", CannonTargetKindCode(cannon_best_kind)},
            {"best_x", r3(cannon_best_x)},
            {"best_y", r3(cannon_best_y)},
            {"best_value", cannon_best_value},
            {"best_combo", cannon_best_combo},
            {"best_red_risk", cannon_best_red_risk},
            {"life_count", cannon_life_count},
            {"tome_count", cannon_tome_count},
            {"golden_count", cannon_golden_count},
            {"red_count", cannon_red_count},
            {"targets", std::move(tArr)},
        };
    } else if (kind == SideshowKind::RollingGlobe) {
        json bArr = json::array();
        for (const auto& b : globe_bombs) {
            bArr.push_back({
                {"norm_x", r3(b.norm_x)},
                {"norm_y", r3(b.norm_y)},
                {"rx", r3(b.rx)},
                {"ry", r3(b.ry)},
                {"fill", r3(b.fill)},
                {"eta_sec", r1(b.eta_sec)},
            });
        }
        json pArr = json::array();
        for (const auto& p : globe_pickups) {
            pArr.push_back({
                {"kind", p.is_life ? "life" : "tome"},
                {"norm_x", r3(p.norm_x)},
                {"norm_y", r3(p.norm_y)},
            });
        }
        j["globe"] = {
            {"life_window_state", globe_life_window_state},
            {"life_eta_sec", r1(globe_life_eta_sec)},
            {"hurricane_soon", globe_hurricane_soon},
            {"hurricane_now", globe_hurricane_now},
            {"wind_active", globe_wind_active},
            {"wind_left_sec", r1(globe_wind_left_sec)},
            {"wind_since_sec", r1(globe_wind_since_sec)},
            {"wind_dx", r3(globe_wind_dx)},
            {"wind_dy", r3(globe_wind_dy)},
            {"dash_ready", globe_dash_ready},
            {"dash_cd_sec", r1(globe_dash_cd_sec)},
            {"has_safe", globe_has_safe},
            {"safe_x", r3(globe_safe_x)},
            {"safe_y", r3(globe_safe_y)},
            {"bomb_count", (int)globe_bombs.size()},
            {"bombs", std::move(bArr)},
            {"pickups", std::move(pArr)},
        };
    } else if (kind == SideshowKind::UnicycleDerby) {
        json pArr = json::array();
        for (const auto& p : uni_pickups) {
            pArr.push_back({
                {"kind", p.is_life ? "life" : "tome"},
                {"norm_x", r3(p.norm_x)},
                {"norm_y", r3(p.norm_y)},
            });
        }
        json bArr = json::array();
        for (const auto& bn : uni_bananas) {
            bArr.push_back({{"norm_x", r3(bn.first)}, {"norm_y", r3(bn.second)}});
        }
        j["unicycle"] = {
            {"boost_ready", uni_boost_ready},
            {"boost_cd_sec", r1(uni_boost_cd_sec)},
            {"banana_ready", uni_banana_ready},
            {"banana_cd_sec", r1(uni_banana_cd_sec)},
            {"remaining_sec", r1(uni_remaining_sec)},
            {"banana_count", (int)uni_bananas.size()},
            {"bananas", std::move(bArr)},
            {"pickups", std::move(pArr)},
        };
    } else if (kind == SideshowKind::BalanceAct) {
        json pArr = json::array();
        for (const auto& p : bal_pickups) {
            pArr.push_back({
                {"kind", p.is_life ? "life" : "tome"},
                {"norm_x", r3(p.norm_x)},
                {"norm_y", r3(p.norm_y)},
            });
        }
        j["balance"] = {
            {"back_daggers_active", bal_back_daggers_active},
            {"back_daggers_eta_sec", r1(bal_back_daggers_eta_sec)},
            {"life_window_state", bal_life_window_state},
            {"life_eta_sec", r1(bal_life_eta_sec)},
            {"shield_ready", bal_shield_ready},
            {"shield_cd_sec", r1(bal_shield_cd_sec)},
            {"remaining_sec", r1(bal_remaining_sec)},
            {"pickups", std::move(pArr)},
        };
    } else if (kind == SideshowKind::BigTopBrawl) {
        j["brawl"] = {
            {"remaining_sec", r1(brawl_remaining_sec)},
            {"final_phase", brawl_final_phase},
            {"has_clump", brawl_has_clump},
            {"clump_x", r3(brawl_clump_x)},
            {"clump_y", r3(brawl_clump_y)},
            {"heroes_visible", brawl_heroes_visible},
        };
    }
    return j;
}

namespace {

inline void FastBgrToHsv(uint8_t b, uint8_t g, uint8_t r, int& H, int& S, int& V) {
    int mx = std::max({(int)r, (int)g, (int)b});
    int mn = std::min({(int)r, (int)g, (int)b});
    int d = mx - mn;
    V = mx;
    S = (mx > 0) ? (d * 255) / mx : 0;
    if (d == 0) {
        H = 0;
        return;
    }
    int h = 0;
    if (mx == r)      h = (30 * ((int)g - (int)b)) / d;
    else if (mx == g) h = 60 + (30 * ((int)b - (int)r)) / d;
    else              h = 120 + (30 * ((int)r - (int)g)) / d;
    if (h < 0) h += 180;
    H = h;
}

// Excludes Dota 2 Dark Carnival HUD areas across 16:9, 16:10, and 21:9 (Hor+ scaling by height h).
inline bool IsInHudMask(int x, int y, int w, int h) {
    const float fh = (float)h;
    const float fw = (float)w;
    if (y < (int)(0.068f * fh)) return true;                                          // Top bar & timer
    if (x < (int)(0.262f * fh) && y < (int)(0.610f * fh)) return true;                // Left Sideshow scoreboard
    if (x < (int)(0.242f * fh) && y > (int)(0.715f * fh)) return true;                // Bottom-left minimap
    if (std::fabs((float)x - fw * 0.5f) < 0.455f * fh && y > (int)(0.765f * fh)) return true;  // Bottom hero/skills/items
    if (x > (int)(fw - 0.43f * fh) && y > (int)(0.790f * fh)) return true;            // Bottom-right souvenirs & gold
    if (x > (int)(fw - 0.28f * fh) && y < (int)(0.095f * fh)) return true;            // Top-right netgraph
    if (x < (int)(0.015f * fw) || x > (int)(0.985f * fw) || y > (int)(0.965f * fh)) return true;
    return false;
}

struct Blob {
    int minX = 0, maxX = 0, minY = 0, maxY = 0;
    int area = 0;
    float cx = 0.0f, cy = 0.0f;
};

// Fast 8-connected component extractor on a binary mask (gw x gh).
std::vector<Blob> ExtractBlobs(const std::vector<uint8_t>& mask, int gw, int gh, int minArea, int maxArea) {
    std::vector<uint8_t> vis((size_t)gw * gh, 0);
    std::vector<int> q;
    q.reserve(256);
    std::vector<Blob> out;

    for (int y = 1; y < gh - 1; y++) {
        const size_t rowOff = (size_t)y * gw;
        for (int x = 1; x < gw - 1; x++) {
            size_t idx = rowOff + x;
            if (!mask[idx] || vis[idx]) continue;
            vis[idx] = 1;
            q.clear();
            q.push_back((int)idx);
            int minX = x, maxX = x, minY = y, maxY = y;
            double sx = 0.0, sy = 0.0;
            size_t head = 0;
            while (head < q.size()) {
                int cur = q[head++];
                int cy = cur / gw;
                int cx = cur - cy * gw;
                sx += cx;
                sy += cy;
                if (cx < minX) minX = cx;
                if (cx > maxX) maxX = cx;
                if (cy < minY) minY = cy;
                if (cy > maxY) maxY = cy;
                if (q.size() > (size_t)maxArea + 64) continue;
                for (int dy = -1; dy <= 1; dy++) {
                    int ny = cy + dy;
                    if (ny <= 0 || ny >= gh - 1) continue;
                    int nRow = ny * gw;
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = cx + dx;
                        if (nx <= 0 || nx >= gw - 1) continue;
                        int nIdx = nRow + nx;
                        if (mask[nIdx] && !vis[nIdx]) {
                            vis[nIdx] = 1;
                            q.push_back(nIdx);
                        }
                    }
                }
            }
            int area = (int)q.size();
            if (area >= minArea && area <= maxArea) {
                Blob b;
                b.minX = minX;
                b.maxX = maxX;
                b.minY = minY;
                b.maxY = maxY;
                b.area = area;
                b.cx = (float)(sx / (double)area);
                b.cy = (float)(sy / (double)area);
                out.push_back(b);
            }
        }
    }
    return out;
}

struct RectBox {
    int x0, y0, x1, y1;
};

// Detects bright green Dota hero HP bars in half-res (gw x gh) so hero sprites/cannons right beneath them aren't misread as pickups.
std::vector<RectBox> DetectHeroHpBarsHalf(const RgbaImage& bgra, int gw, int gh) {
    std::vector<uint8_t> gmask((size_t)gw * gh, 0);
    for (int y = 2; y < gh - 2; y++) {
        int sy = y * 2;
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        for (int x = 2; x < gw - 2; x++) {
            int sx = x * 2;
            if (IsInHudMask(sx, sy, bgra.w, bgra.h)) continue;
            int H, S, V;
            FastBgrToHsv(row[sx * 4 + 0], row[sx * 4 + 1], row[sx * 4 + 2], H, S, V);
            // Dota self (yellow-green H=34..48) and ally (lime-green H=46..74) health bars
            if (H >= 34 && H <= 75 && S >= 140 && V >= 140) {
                gmask[(size_t)y * gw + x] = 1;
            }
        }
    }
    const float sc = (float)gh / 268.0f;
    auto blobs = ExtractBlobs(gmask, gw, gh, std::max(8, (int)(12 * sc * sc)), (int)(450 * sc * sc));
    std::vector<RectBox> bars;
    for (const auto& b : blobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        // Health bar is wide and thin (aspect ratio >= 3.0)
        if (bw >= (int)(14 * sc) && bh <= (int)(8 * sc) && (float)bw >= (float)bh * 2.8f) {
            bars.push_back({b.minX, b.minY, b.maxX, b.maxY});
        }
    }
    return bars;
}

// Reads whether canonical ability slot (0=Q, 1=W, 2=E, 3=R) is bright/ready vs dimmed on cooldown.
bool ReadAbilitySlotReady(const RgbaImage& bgra, int slotIndex, float minS = 80.0f, float minV = 70.0f) {
    static constexpr float kSlotCx[4] = {480.0f, 530.0f, 580.0f, 630.0f};
    const int idx = std::clamp(slotIndex, 0, 3);
    const float pp = (float)bgra.h / 788.0f;
    const float cx = (float)bgra.w * 0.5f + (kSlotCx[idx] - 583.5294f) * pp;
    const float cy = 704.0f * pp;
    const int rad = std::max(6, (int)std::lround(15.0f * pp));
    int x0 = std::clamp((int)std::lround(cx) - rad, 0, bgra.w - 1);
    int x1 = std::clamp((int)std::lround(cx) + rad, x0 + 1, bgra.w);
    int y0 = std::clamp((int)std::lround(cy) - rad, 0, bgra.h - 1);
    int y1 = std::clamp((int)std::lround(cy) + rad, y0 + 1, bgra.h);

    double sSum = 0.0, vSum = 0.0;
    int cnt = 0;
    for (int y = y0; y < y1; y += 2) {
        const uint8_t* row = bgra.bgra.data() + (size_t)y * bgra.w * 4;
        for (int x = x0; x < x1; x += 2) {
            int H, S, V;
            FastBgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            sSum += S;
            vSum += V;
            cnt++;
        }
    }
    if (cnt <= 0) return true;
    return (float)(sSum / cnt) >= minS && (float)(vSum / cnt) >= minV;
}

// Reusable Life Heart (ruby-red) & Tome of Knowledge (royal-blue + gold trim) pickup detector.
void DetectLifeAndTomePickups(const RgbaImage& bgra, const std::vector<RectBox>& hpBars, bool detectLife,
                              std::vector<GlobePickup>& outPickups, bool& outLifeNow) {
    outPickups.clear();
    outLifeNow = false;
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;
    const float sc = (float)gh / 268.0f;
    const float areaSc = sc * sc;

    auto inHeroBody = [&](float cx, float cy) -> bool {
        for (const auto& hb : hpBars) {
            float hx = 0.5f * (hb.x0 + hb.x1);
            float hy = 0.5f * (hb.y0 + hb.y1);
            if (std::fabs(cx - hx) < 42.0f * sc && cy >= hy - 6.0f * sc && cy <= hy + 68.0f * sc) {
                return true;
            }
        }
        return false;
    };

    std::vector<uint8_t> lifeMask((size_t)gw * gh, 0);
    std::vector<uint8_t> blueMask((size_t)gw * gh, 0);
    for (int y = 1; y < gh - 1; y++) {
        int sy = y * 2;
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        const size_t rOff = (size_t)y * gw;
        for (int x = 1; x < gw - 1; x++) {
            int sx = x * 2;
            if (IsInHudMask(sx, sy, bgra.w, bgra.h)) continue;
            const uint8_t* p = row + sx * 4;
            int H, S, V;
            FastBgrToHsv(p[0], p[1], p[2], H, S, V);
            size_t idx = rOff + x;
            if (detectLife && (H >= 170 || H <= 6) && S >= 155 && V >= 145) {
                lifeMask[idx] = 1;
            }
            if (H >= 103 && H <= 125 && S >= 125 && V >= 85) {
                blueMask[idx] = 1;
            }
        }
    }

    if (detectLife) {
        auto lifeBlobs = ExtractBlobs(lifeMask, gw, gh, std::max(7, (int)(9 * areaSc)), (int)(160 * areaSc));
        float bestLifeScore = -1.0f;
        GlobePickup bestLife{};
        for (const auto& b : lifeBlobs) {
            int bw = b.maxX - b.minX + 1;
            int bh = b.maxY - b.minY + 1;
            if (bw < (int)(4 * sc) || bh < (int)(5 * sc) || bw > (int)(26 * sc) || bh > (int)(26 * sc)) continue;
            float asp = (float)bw / (float)std::max(1, bh);
            if (asp < 0.35f || asp > 1.85f) continue;
            if (inHeroBody(b.cx, b.cy)) continue;
            int pad = std::max(2, (int)(3 * sc));
            int orangePx = 0;
            for (int y = std::max(0, b.minY - pad); y <= std::min(gh - 1, b.maxY + pad); y++) {
                const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
                for (int x = std::max(0, b.minX - pad); x <= std::min(gw - 1, b.maxX + pad); x++) {
                    int H, S, V;
                    FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                    if (H >= 10 && H <= 28 && S >= 140 && V >= 150) orangePx++;
                }
            }
            if (orangePx > b.area / 2) continue;
            float scLife = (float)b.area - (float)orangePx * 1.5f;
            if (scLife > bestLifeScore) {
                bestLifeScore = scLife;
                bestLife = {true, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h, 1.0f};
            }
        }
        if (bestLifeScore > 0.0f) {
            outPickups.push_back(bestLife);
            outLifeNow = true;
        }
    }

    auto blueBlobs = ExtractBlobs(blueMask, gw, gh, std::max(6, (int)(10 * areaSc)), (int)(140 * areaSc));
    for (const auto& b : blueBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw < (int)(5 * sc) || bh < (int)(4 * sc) || bw > (int)(28 * sc) || bh > (int)(24 * sc)) continue;
        if (inHeroBody(b.cx, b.cy)) continue;
        int pad = std::max(3, (int)(4 * sc));
        int goldNear = 0;
        for (int y = std::max(0, b.minY - pad); y <= std::min(gh - 1, b.maxY + pad); y++) {
            const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
            for (int x = std::max(0, b.minX - pad); x <= std::min(gw - 1, b.maxX + pad); x++) {
                int H, S, V;
                FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                if (H >= 22 && H <= 38 && S >= 115 && V >= 120) goldNear++;
            }
        }
        if (goldNear >= std::max(4, (int)(6 * areaSc))) {
            outPickups.push_back({false, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h, 1.0f});
        }
    }
    if (outPickups.size() > 6) outPickups.resize(6);
}

}  // namespace

// =================================================================================================
// HeroCannonballEngine («Геройский залп»)
// =================================================================================================

void HeroCannonballEngine::Reset() {
    state_ = SideshowAssistState{};
    startSec_ = -1.0;
    lastTs_ = -1.0;
    lastPublishSec_ = -1.0;
    nextTrackId_ = 1;
    tracks_.clear();
    prevSmallLuma_.clear();
    smallW_ = 0;
    smallH_ = 0;
}

void HeroCannonballEngine::EstimateCameraShift(const RgbaImage& bgra, float& outDxNorm, float& outDyNorm) {
    outDxNorm = 0.0f;
    outDyNorm = 0.0f;
    // Sample central arena band at 1/8 resolution (~110x44 bytes) for ultra-fast SAD translation estimation
    const int x0 = (int)(bgra.w * 0.22f);
    const int x1 = (int)(bgra.w * 0.90f);
    const int y0 = (int)(bgra.h * 0.10f);
    const int y1 = (int)(bgra.h * 0.74f);
    const int step = std::max(4, bgra.h / 68);
    const int sw = std::max(1, (x1 - x0) / step);
    const int sh = std::max(1, (y1 - y0) / step);
    if (sw < 24 || sh < 16) return;

    std::vector<uint8_t> cur((size_t)sw * sh);
    for (int gy = 0; gy < sh; gy++) {
        int sy = std::min(bgra.h - 1, y0 + gy * step);
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        for (int gx = 0; gx < sw; gx++) {
            int sx = std::min(bgra.w - 1, x0 + gx * step);
            const uint8_t* p = row + sx * 4;
            cur[(size_t)gy * sw + gx] = (uint8_t)((p[2] * 77 + p[1] * 150 + p[0] * 29) >> 8);
        }
    }

    if (prevSmallLuma_.size() == cur.size() && smallW_ == sw && smallH_ == sh) {
        const int maxR = 8;
        auto evalSad = [&](int dx, int dy) -> int64_t {
            int64_t sum = 0;
            int cnt = 0;
            for (int y = maxR; y < sh - maxR; y += 2) {
                const uint8_t* rCur = cur.data() + (size_t)y * sw;
                const uint8_t* rPrv = prevSmallLuma_.data() + (size_t)(y - dy) * sw;
                for (int x = maxR; x < sw - maxR; x += 2) {
                    sum += std::abs((int)rCur[x] - (int)rPrv[x - dx]);
                    cnt++;
                }
            }
            return (cnt > 0) ? (sum * 1000 / cnt) : (1ll << 50);
        };

        int64_t zeroSad = evalSad(0, 0);
        int bestDx = 0, bestDy = 0;
        int64_t bestSad = zeroSad;
        // Coarse search step=2
        for (int dy = -maxR; dy <= maxR; dy += 2) {
            for (int dx = -maxR; dx <= maxR; dx += 2) {
                if (dx == 0 && dy == 0) continue;
                int64_t s = evalSad(dx, dy);
                if (s < bestSad) {
                    bestSad = s;
                    bestDx = dx;
                    bestDy = dy;
                }
            }
        }
        // Fine refine +/-1
        int cdx = bestDx, cdy = bestDy;
        for (int dy = std::max(-maxR, cdy - 1); dy <= std::min(maxR, cdy + 1); dy++) {
            for (int dx = std::max(-maxR, cdx - 1); dx <= std::min(maxR, cdx + 1); dx++) {
                int64_t s = evalSad(dx, dy);
                if (s < bestSad) {
                    bestSad = s;
                    bestDx = dx;
                    bestDy = dy;
                }
            }
        }
        // Only accept non-zero pan if it improves SAD meaningfully (>14%)
        if ((bestDx != 0 || bestDy != 0) && bestSad * 100 < zeroSad * 86) {
            outDxNorm = (float)(bestDx * step) / (float)bgra.w;
            outDyNorm = (float)(bestDy * step) / (float)bgra.h;
        }
    }

    prevSmallLuma_ = std::move(cur);
    smallW_ = sw;
    smallH_ = sh;
}

void HeroCannonballEngine::ReadMinimapCamera(const RgbaImage& bgra, float& outCamX, float& outCamY, bool& outValid) const {
    outCamX = 0.5f;
    outCamY = 0.5f;
    outValid = false;
    // Bottom-left Dota minimap square in Hor+ coordinates: x=[0.014..0.195]*H, y=[0.810..0.985]*H
    int x0 = std::clamp((int)(0.014f * bgra.h), 0, bgra.w - 1);
    int x1 = std::clamp((int)(0.195f * bgra.h), x0 + 1, bgra.w);
    int y0 = std::clamp((int)(0.810f * bgra.h), 0, bgra.h - 1);
    int y1 = std::clamp((int)(0.985f * bgra.h), y0 + 1, bgra.h);
    int mw = x1 - x0, mh = y1 - y0;
    if (mw < 20 || mh < 20) return;

    int minGx = mw, maxGx = -1, minGy = mh, maxGy = -1;
    int gCnt = 0;
    for (int y = 0; y < mh; y++) {
        const uint8_t* row = bgra.bgra.data() + (size_t)(y0 + y) * bgra.w * 4;
        for (int x = 0; x < mw; x++) {
            const uint8_t* p = row + (x0 + x) * 4;
            int H, S, V;
            FastBgrToHsv(p[0], p[1], p[2], H, S, V);
            // Bright neon green camera viewport trapezoid on minimap
            if (H >= 50 && H <= 72 && S >= 180 && V >= 150) {
                if (x < minGx) minGx = x;
                if (x > maxGx) maxGx = x;
                if (y < minGy) minGy = y;
                if (y > maxGy) maxGy = y;
                gCnt++;
            }
        }
    }
    if (gCnt >= 25 && maxGx > minGx + 8 && maxGy > minGy + 6) {
        outCamX = 0.5f * (minGx + maxGx) / (float)mw;
        outCamY = 0.5f * (minGy + maxGy) / (float)mh;
        outValid = true;
    }
}

float HeroCannonballEngine::ComputeFlightTime(float targetNormX, float targetNormY, float aspect,
                                              bool hasCam, float camMmX, float camMmY) const {
    // Verified Hero Cannonball physics constants from npc_abilities_event_rounds.txt:
    //   launch_speed = 1125, gravity = 1012.5, launch_height = 100, aim_pitch = 40 deg (15..65).
    // Map size from hero_cannonball_arena.txt: pos_x=-2048, pos_y=2048, scale=4.000 (4096x4096).
    // Verified on 5 real shots in 60fps gameplay: cannons fire on the HIGH-ARC mortar trajectory
    // (1.87..2.27s airborne) + ~0.40s cannon aim/fire windup = ~2.30..2.68s total click-to-impact!
    constexpr double v0 = 1125.0;
    constexpr double g = 1012.5;
    constexpr double h0 = 100.0;

    // Estimate target world distance from central cannon platform (0.50, 0.50 on minimap)
    double distWorld = 960.0;  // Typical mid-moat fallback (~2.13s high-arc + 0.40s windup = 2.53s)
    if (hasCam) {
        double mmTx = (double)camMmX + ((double)targetNormX - 0.50) * (0.22 * (double)aspect);
        double mmTy = (double)camMmY + ((double)targetNormY - 0.46) * 0.27;
        double dxU = (mmTx - 0.50) * 4096.0;
        double dyU = (mmTy - 0.50) * 4096.0;
        // Cannons sit ~160 units out from exact center of the platform
        distWorld = std::max(400.0, std::hypot(dxU, dyU) - 160.0);
    }
    distWorld = std::clamp(distWorld, 420.0, 1280.0);

    // Exact closed-form HIGH-ARC mortar projectile time:
    //   0.25*g^2 * u^2 - (v0^2 + g*h0) * u + (d^2 + h0^2) = 0, where u = t^2
    // Closer targets arc steeper & stay airborne slightly longer (2.25s) than outer moat (1.95s).
    const double A = 0.25 * g * g;
    const double B = -(v0 * v0 + g * h0);
    const double C = distWorld * distWorld + h0 * h0;
    const double disc = B * B - 4.0 * A * C;
    double tFlight = 2.12;
    if (disc >= 0.0) {
        double uHigh = (-B + std::sqrt(disc)) / (2.0 * A);
        if (uHigh > 0.25) {
            tFlight = std::sqrt(uHigh);
        }
    }
    // Add calibrated ~0.40s cannon turn/launch windup (verified across 5 live shots: 2.33..2.67s)
    return (float)std::clamp(tFlight + 0.40, 2.15, 2.75);
}

bool HeroCannonballEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;
    if (startSec_ < 0.0) {
        startSec_ = timestampSec;
        lastTs_ = timestampSec;
    }
    const double dt = std::clamp(timestampSec - lastTs_, 1.0 / 120.0, 0.25);
    lastTs_ = timestampSec;

    // 1. Estimate global camera pan shift so moving the camera does not corrupt target velocities!
    float camDx = 0.0f, camDy = 0.0f;
    EstimateCameraShift(bgra, camDx, camDy);
    const bool bigCameraPan = (std::hypot(camDx, camDy) > 0.025f);
    for (auto& tr : tracks_) {
        tr.x += camDx;
        tr.y += camDy;
        if (bigCameraPan) {
            tr.vx *= 0.45f;
            tr.vy *= 0.45f;
        }
    }

    // 2. Half-res classification masks (e.g. 640x268 for 1280x536 -> < 0.7 ms!)
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;
    const float sc = (float)gh / 268.0f;
    const float areaSc = sc * sc;

    auto hpBars = DetectHeroHpBarsHalf(bgra, gw, gh);
    auto nearHpBarCannonZone = [&](float cx, float cy) -> bool {
        for (const auto& hb : hpBars) {
            float hx = 0.5f * (hb.x0 + hb.x1);
            float hy = 0.5f * (hb.y0 + hb.y1);
            if (std::fabs(cx - hx) < 34.0f * sc && cy >= hy - 12.0f * sc && cy <= hy + 56.0f * sc) {
                return true;
            }
        }
        return false;
    };

    std::vector<uint8_t> goldMask((size_t)gw * gh, 0);
    std::vector<uint8_t> redMask((size_t)gw * gh, 0);
    std::vector<uint8_t> lifeMask((size_t)gw * gh, 0);
    std::vector<uint8_t> blueMask((size_t)gw * gh, 0);
    std::vector<uint8_t> flashMask((size_t)gw * gh, 0);

    for (int y = 1; y < gh - 1; y++) {
        int sy = y * 2;
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        const size_t rOff = (size_t)y * gw;
        for (int x = 1; x < gw - 1; x++) {
            int sx = x * 2;
            if (IsInHudMask(sx, sy, bgra.w, bgra.h)) continue;
            const uint8_t* p = row + sx * 4;
            int H, S, V;
            FastBgrToHsv(p[0], p[1], p[2], H, S, V);
            size_t idx = rOff + x;

            // Huge bright explosion fireworks (white-hot yellow core)
            if (V >= 235 && (S <= 95 || (H >= 14 && H <= 36 && V >= 245))) {
                flashMask[idx] = 1;
            }
            // Golden duck yellow (verified shaded & lit: H=20..35, S>=115, V=92..240)
            if (H >= 20 && H <= 35 && S >= 115 && V >= 92 && V <= 240) {
                goldMask[idx] = 1;
            }
            // Red duck crimson-rose (verified H=147..175, S~124, V~126)
            if (H >= 148 && H <= 177 && S >= 80 && V >= 95) {
                redMask[idx] = 1;
            }
            // Solid ruby-red 3D Life Heart (floating over dark swamp: H>=172 or H<=6, S>=155, V>=115)
            if ((H >= 172 || H <= 6) && S >= 155 && V >= 115) {
                lifeMask[idx] = 1;
            }
            // Tome royal blue cover (verified H=104..125, S>=125, V>=85)
            if (H >= 103 && H <= 126 && S >= 120 && V >= 82) {
                blueMask[idx] = 1;
            }
        }
    }

    // Identify large explosion fireballs so sparks don't spawn phantom Golden Ducks
    auto flashBlobs = ExtractBlobs(flashMask, gw, gh, std::max(24, (int)(75 * areaSc)), (int)(18000 * areaSc));
    auto inExplosionFlash = [&](float cx, float cy) -> bool {
        for (const auto& fb : flashBlobs) {
            float r = std::max(28.0f * sc, 0.72f * std::max(fb.maxX - fb.minX, fb.maxY - fb.minY));
            float dx = cx - fb.cx, dy = cy - fb.cy;
            if (dx * dx + dy * dy <= r * r) return true;
        }
        return false;
    };

    struct RawDet {
        CannonTargetKind kind;
        float nx, ny;
    };
    std::vector<RawDet> dets;

    // 2a. Solid ruby-red 3D Life Heart detection (rejects hollow cursor click rings & cannon barrels!)
    auto lifeBlobs = ExtractBlobs(lifeMask, gw, gh, std::max(8, (int)(10 * areaSc)), (int)(150 * areaSc));
    for (const auto& b : lifeBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw < (int)(4 * sc) || bh < (int)(5 * sc) || bw > (int)(24 * sc) || bh > (int)(24 * sc)) continue;
        float asp = (float)bw / (float)std::max(1, bh);
        if (asp < 0.38f || asp > 1.85f) continue;
        if (nearHpBarCannonZone(b.cx, b.cy)) continue;
        // Solid fill check: a real 3D Heart is filled red in its center (hollow click rings have dark empty centers!)
        int redCenter = 0, centerTot = 0, whiteSign = 0, blueCannonNear = 0;
        int cX0 = (int)(b.cx - bw * 0.25f), cX1 = (int)(b.cx + bw * 0.25f);
        int cY0 = (int)(b.cy - bh * 0.25f), cY1 = (int)(b.cy + bh * 0.25f);
        for (int y = std::max(0, cY0); y <= std::min(gh - 1, cY1); y++) {
            for (int x = std::max(0, cX0); x <= std::min(gw - 1, cX1); x++) {
                if (lifeMask[(size_t)y * gw + x]) redCenter++;
                centerTot++;
            }
        }
        int pad = std::max(8, (int)(12 * sc));
        for (int y = std::max(0, b.minY - pad); y <= std::min(gh - 1, b.maxY + pad); y++) {
            const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
            for (int x = std::max(0, b.minX - pad); x <= std::min(gw - 1, b.maxX + pad); x++) {
                int H, S, V;
                FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                if (x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY && S <= 90 && V >= 145) whiteSign++;
                if (H >= 103 && H <= 126 && S >= 120 && V >= 82) blueCannonNear++;
            }
        }
        float centerFill = (centerTot > 0) ? (float)redCenter / (float)centerTot : 0.0f;
        if (centerFill >= 0.42f && whiteSign <= 3 && blueCannonNear <= std::max(6, (int)(8 * areaSc))) {
            dets.push_back({CannonTargetKind::Life, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h});
        }
    }

    // 2b. Attribute Tome detection (royal blue + adjacent yellow-gold trim, excluding red cannon barrels!)
    auto blueBlobs = ExtractBlobs(blueMask, gw, gh, std::max(6, (int)(10 * areaSc)), (int)(130 * areaSc));
    for (const auto& b : blueBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw < (int)(4 * sc) || bh < (int)(5 * sc) || bw > (int)(24 * sc) || bh > (int)(26 * sc)) continue;
        if (nearHpBarCannonZone(b.cx, b.cy)) continue;
        // Count nearby yellow-gold spine pixels (tight) & reject red cannon barrels directly touching blue collar (tight 7*sc so nearby Red Ducks in the moat don't hide Tomes!)
        int goldPad = std::max(3, (int)(4 * sc));
        int redPad = std::max(5, (int)(7 * sc));
        int goldNear = 0, redBarrelNear = 0;
        for (int y = std::max(0, b.minY - redPad); y <= std::min(gh - 1, b.maxY + redPad); y++) {
            const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
            for (int x = std::max(0, b.minX - redPad); x <= std::min(gw - 1, b.maxX + redPad); x++) {
                int H, S, V;
                FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                if (x >= b.minX - goldPad && x <= b.maxX + goldPad &&
                    y >= b.minY - goldPad && y <= b.maxY + goldPad &&
                    H >= 20 && H <= 38 && S >= 110 && V >= 100) {
                    goldNear++;
                }
                if ((H <= 14 || H >= 162) && S >= 115 && V >= 100) redBarrelNear++;
            }
        }
        if (goldNear >= std::max(5, (int)(7 * areaSc)) && redBarrelNear <= std::max(4, (int)(5 * areaSc))) {
            dets.push_back({CannonTargetKind::Tome, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h});
        }
    }

    // 2c. Golden Duck detection (+250g, yellow duck with dark target rings inside!)
    auto goldBlobs = ExtractBlobs(goldMask, gw, gh, std::max(18, (int)(34 * areaSc)), (int)(360 * areaSc));
    for (const auto& b : goldBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw < (int)(9 * sc) || bh < (int)(9 * sc) || bw > (int)(34 * sc) || bh > (int)(34 * sc)) continue;
        float asp = (float)bw / (float)std::max(1, bh);
        if (asp < 0.52f || asp > 1.85f) continue;
        if (inExplosionFlash(b.cx, b.cy) || nearHpBarCannonZone(b.cx, b.cy)) continue;

        // Verify dark concentric target ring pixels inside yellow bbox & reject cannon hubs (padded blue/red barrel check!)
        int darkCenter = 0, blueNear = 0, redNear = 0, whiteHot = 0;
        int cPad = std::max(5, (int)(8 * sc));
        for (int y = std::max(0, b.minY - cPad); y <= std::min(gh - 1, b.maxY + cPad); y++) {
            const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
            for (int x = std::max(0, b.minX - cPad); x <= std::min(gw - 1, b.maxX + cPad); x++) {
                int H, S, V;
                FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                if (x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY) {
                    if (V < 88) darkCenter++;
                    if (S < 70 && V > 235) whiteHot++;
                }
                if (H >= 103 && H <= 126 && S >= 125 && V >= 85) blueNear++;
                if ((H <= 8 || H >= 174) && S >= 150 && V >= 135) redNear++;
            }
        }
        int bboxArea = bw * bh;
        if (darkCenter >= std::max(6, bboxArea / 14) &&
            whiteHot < bboxArea / 6 &&
            blueNear < std::max(6, (int)(9 * areaSc)) &&
            redNear < std::max(8, (int)(12 * areaSc))) {
            dets.push_back({CannonTargetKind::Golden, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h});
        }
    }

    // 2d. Red Duck detection (-100g hazard: crimson duck with bright white prohibition emblem inside!)
    auto redBlobs = ExtractBlobs(redMask, gw, gh, std::max(10, (int)(16 * areaSc)), (int)(260 * areaSc));
    for (const auto& b : redBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw < (int)(8 * sc) || bh < (int)(8 * sc) || bw > (int)(32 * sc) || bh > (int)(32 * sc)) continue;
        float asp = (float)bw / (float)std::max(1, bh);
        if (asp < 0.52f || asp > 1.85f) continue;
        if (nearHpBarCannonZone(b.cx, b.cy)) continue;

        float nx = (b.cx * 2.0f) / (float)bgra.w;
        float ny = (b.cy * 2.0f) / (float)bgra.h;
        // Skip if already classified as a Life ring at same center
        bool isLifeHere = false;
        for (const auto& d : dets) {
            if (d.kind == CannonTargetKind::Life &&
                std::hypot((d.nx - nx) * bgra.w, (d.ny - ny) * bgra.h) < 22.0f * sc) {
                isLifeHere = true;
                break;
            }
        }
        if (isLifeHere) continue;

        // Verify bright white/lavender prohibition sign interior & reject red cannon barrels (adjacent royal-blue collar!)
        int whiteSign = 0, blueCannonNear = 0;
        int bPad = std::max(8, (int)(12 * sc));
        for (int y = std::max(0, b.minY - bPad); y <= std::min(gh - 1, b.maxY + bPad); y++) {
            const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
            for (int x = std::max(0, b.minX - bPad); x <= std::min(gw - 1, b.maxX + bPad); x++) {
                int H, S, V;
                FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                if (x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY && S <= 95 && V >= 145) whiteSign++;
                if (H >= 103 && H <= 126 && S >= 120 && V >= 85) blueCannonNear++;
            }
        }
        if (whiteSign >= std::max(6, (int)(10 * areaSc)) && blueCannonNear < std::max(8, (int)(12 * areaSc))) {
            dets.push_back({CannonTargetKind::Red, nx, ny});
        }
    }

    // 3. Multi-object tracking with EMA velocity estimation (world-relative after cam pan compensation!)
    std::vector<uint8_t> detUsed(dets.size(), 0);
    const float aspect = (float)bgra.w / (float)bgra.h;

    for (auto& tr : tracks_) {
        // Predict current position using previous velocity
        float px = tr.x + tr.vx * (float)dt;
        float py = tr.y + tr.vy * (float)dt;
        // Max match distance scales with target speed & dt
        float maxDist = (tr.kind == CannonTargetKind::Life ? 0.14f : 0.095f) * std::max(1.0f, (float)(dt * 12.0));
        int bestIdx = -1;
        float bestD = maxDist;
        for (size_t i = 0; i < dets.size(); i++) {
            if (detUsed[i] || dets[i].kind != tr.kind) continue;
            float d = std::hypot((dets[i].nx - px) * aspect, dets[i].ny - py);
            if (d < bestD) {
                bestD = d;
                bestIdx = (int)i;
            }
        }
        if (bestIdx >= 0) {
            detUsed[bestIdx] = 1;
            float obsVx = (dets[bestIdx].nx - tr.x) / (float)dt;
            float obsVy = (dets[bestIdx].ny - tr.y) / (float)dt;
            // Clamp implausible velocity spikes (e.g., sudden jump or camera cut)
            float speedH = std::hypot(obsVx * aspect, obsVy);
            float maxSpeedH = (tr.kind == CannonTargetKind::Life) ? 0.42f : 0.30f;
            if (speedH <= maxSpeedH) {
                // Initialize velocity immediately on the first inter-frame observation (age==1)
                // instead of blending with 0.0 (which previously caused an 8-frame velocity lag!)
                float alpha = (tr.age == 1) ? 1.0f : (tr.age == 2 ? 0.60f : 0.30f);
                tr.vx = tr.vx * (1.0f - alpha) + obsVx * alpha;
                tr.vy = tr.vy * (1.0f - alpha) + obsVy * alpha;
            }
            tr.x = dets[bestIdx].nx;
            tr.y = dets[bestIdx].ny;
            tr.age++;
            tr.missed = 0;
            tr.lastSeenSec = timestampSec;
        } else {
            tr.x = px;
            tr.y = py;
            tr.missed++;
        }
    }

    // Remove stale tracks (gone for > 5 frames or off-screen)
    tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(), [&](const Track& tr) {
        return tr.missed > 5 || tr.x < 0.02f || tr.x > 0.98f || tr.y < 0.05f || tr.y > 0.92f;
    }), tracks_.end());

    // Spawn new tracks for unmatched detections
    for (size_t i = 0; i < dets.size(); i++) {
        if (detUsed[i]) continue;
        Track tr;
        tr.id = nextTrackId_++;
        tr.kind = dets[i].kind;
        tr.x = dets[i].nx;
        tr.y = dets[i].ny;
        tr.age = 1;
        tr.missed = 0;
        tr.lastSeenSec = timestampSec;
        tracks_.push_back(tr);
    }

    // 4. Compute exact ballistic lead points, Red-Duck splash avoidance, and Best Shot combo!
    float camMmX = 0.5f, camMmY = 0.5f;
    bool hasCam = false;
    ReadMinimapCamera(bgra, camMmX, camMmY, hasCam);

    // Verified explosion_radius = 250 projected onto client window (rx = 0.1055*H/W, ry = 0.0775)
    const float blastRx = (0.1055f * (float)bgra.h) / (float)bgra.w;
    const float blastRy = 0.0775f;

    auto inBlast = [&](float ax, float ay, float bx, float by, float scaleFactor = 1.0f) -> bool {
        float ex = (ax - bx) / (blastRx * scaleFactor);
        float ey = (ay - by) / (blastRy * scaleFactor);
        return (ex * ex + ey * ey) <= 1.0f;
    };

    std::vector<CannonTarget> outTargets;
    outTargets.reserve(tracks_.size());

    int lifeCnt = 0, tomeCnt = 0, goldCnt = 0, redCnt = 0;
    for (const auto& tr : tracks_) {
        // Only render targets actually observed on THIS frame (zero ghost tracks on empty ground after camera cuts!)
        if (tr.missed > 0) continue;
        if ((tr.kind == CannonTargetKind::Golden || tr.kind == CannonTargetKind::Red) && tr.age < 2) continue;
        if (tr.kind == CannonTargetKind::Life) {
            // Real 3D Life Hearts travel at 495 u/s (~0.08..0.22 screen-heights/sec, fastest target in the arena!).
            // Reject static red carnival tent stripes / scenery props that have near-zero velocity!
            float spd = std::hypot(tr.vx * aspect, tr.vy);
            if (tr.age < 3 || spd < 0.032f) continue;
        }

        CannonTarget ct;
        ct.id = tr.id;
        ct.kind = tr.kind;
        ct.norm_x = tr.x;
        ct.norm_y = tr.y;
        ct.vx = tr.vx;
        ct.vy = tr.vy;
        ct.track_age = tr.age;
        ct.flight_sec = ComputeFlightTime(tr.x, tr.y, aspect, hasCam, camMmX, camMmY);

        // Apply full lead once velocity has settled (>= 3 frames); strong lead on frame 2 now that age==1 initializes vx directly
        float leadScale = (tr.age >= 3) ? 1.0f : (tr.age >= 2 ? 0.75f : 0.0f);
        ct.lead_x = std::clamp(tr.x + tr.vx * ct.flight_sec * leadScale, 0.04f, 0.96f);
        ct.lead_y = std::clamp(tr.y + tr.vy * ct.flight_sec * leadScale, 0.08f, 0.86f);

        if (tr.kind == CannonTargetKind::Life) { ct.value = 10000; lifeCnt++; }
        else if (tr.kind == CannonTargetKind::Tome) { ct.value = 1200; tomeCnt++; }
        else if (tr.kind == CannonTargetKind::Golden) { ct.value = 250; goldCnt++; }
        else { ct.value = -100; redCnt++; }

        outTargets.push_back(ct);
    }

    // Check Red-Duck hazards at landing time & compute safe offset aim points WITHOUT corrupting true target positions!
    std::vector<std::pair<float, float>> aimPts(outTargets.size());
    for (size_t i = 0; i < outTargets.size(); i++) {
        aimPts[i] = {outTargets[i].lead_x, outTargets[i].lead_y};
    }
    for (size_t i = 0; i < outTargets.size(); i++) {
        auto& ct = outTargets[i];
        if (ct.kind == CannonTargetKind::Red) continue;
        const CannonTarget* nearestRed = nullptr;
        float minRedD = 1e9f;
        for (const auto& rd : outTargets) {
            if (rd.kind != CannonTargetKind::Red) continue;
            float ex = (ct.lead_x - rd.lead_x) / blastRx;
            float ey = (ct.lead_y - rd.lead_y) / blastRy;
            float d = std::hypot(ex, ey);
            if (d <= 1.12f && d < minRedD) {
                minRedD = d;
                nearestRed = &rd;
            }
        }
        if (nearestRed) {
            ct.red_hazard = true;
            // Try pushing aim point away from the nearest Red Duck by 0.62 * blast radius
            // so our positive target stays well inside blast circle while Red Duck exits it!
            float dx = (ct.lead_x - nearestRed->lead_x) / blastRx;
            float dy = (ct.lead_y - nearestRed->lead_y) / blastRy;
            float len = std::hypot(dx, dy);
            if (len < 0.05f) { dx = 1.0f; dy = 0.0f; len = 1.0f; }
            dx /= len;
            dy /= len;
            float candX = std::clamp(ct.lead_x + dx * 0.62f * blastRx, 0.04f, 0.96f);
            float candY = std::clamp(ct.lead_y + dy * 0.62f * blastRy, 0.08f, 0.86f);
            bool clearsAllReds = true;
            for (const auto& rd : outTargets) {
                if (rd.kind == CannonTargetKind::Red && inBlast(candX, candY, rd.lead_x, rd.lead_y, 1.05f)) {
                    clearsAllReds = false;
                    break;
                }
            }
            if (clearsAllReds) {
                aimPts[i] = {candX, candY};
                ct.safe_offset = true;
                ct.red_hazard = false;
            }
        }
    }

    // Evaluate Best Shot against TRUE target landing positions (single safe aim points + true multi-target midpoints!)
    bool hasBest = false;
    CannonTargetKind bestKind = CannonTargetKind::Golden;
    float bestX = 0.5f, bestY = 0.45f;
    int bestScore = -99999;
    int bestCombo = 1;
    bool bestRedRisk = false;

    auto evalCandidate = [&](float cx, float cy, CannonTargetKind primaryKind) {
        int score = 0;
        int posCnt = 0;
        bool redHit = false;
        CannonTargetKind topK = primaryKind;
        for (const auto& t : outTargets) {
            if (!inBlast(cx, cy, t.lead_x, t.lead_y, 0.94f)) continue;
            if (t.kind == CannonTargetKind::Red) {
                score -= 180;
                redHit = true;
            } else {
                score += t.value;
                posCnt++;
                if (t.kind == CannonTargetKind::Life) topK = CannonTargetKind::Life;
                else if (t.kind == CannonTargetKind::Tome && topK != CannonTargetKind::Life) topK = CannonTargetKind::Tome;
            }
        }
        if (posCnt > 0 && score > bestScore) {
            hasBest = true;
            bestScore = score;
            bestKind = topK;
            bestX = cx;
            bestY = cy;
            bestCombo = posCnt;
            bestRedRisk = redHit;
        }
    };

    for (size_t i = 0; i < outTargets.size(); i++) {
        if (outTargets[i].kind == CannonTargetKind::Red) continue;
        evalCandidate(aimPts[i].first, aimPts[i].second, outTargets[i].kind);
        if (outTargets[i].safe_offset) {
            evalCandidate(outTargets[i].lead_x, outTargets[i].lead_y, outTargets[i].kind);
        }
        for (size_t j = i + 1; j < outTargets.size(); j++) {
            if (outTargets[j].kind == CannonTargetKind::Red) continue;
            if (inBlast(outTargets[i].lead_x, outTargets[i].lead_y, outTargets[j].lead_x, outTargets[j].lead_y, 1.55f)) {
                float mx = 0.5f * (outTargets[i].lead_x + outTargets[j].lead_x);
                float my = 0.5f * (outTargets[i].lead_y + outTargets[j].lead_y);
                evalCandidate(mx, my, outTargets[i].kind);
            }
        }
    }

    // Now apply safe_offset aim coordinates for individual target overlay reticles
    for (size_t i = 0; i < outTargets.size(); i++) {
        if (outTargets[i].safe_offset) {
            outTargets[i].lead_x = aimPts[i].first;
            outTargets[i].lead_y = aimPts[i].second;
        }
    }

    // Sort targets by priority (Life -> Tome -> Golden -> Red) and cap output cleanly
    std::sort(outTargets.begin(), outTargets.end(), [](const CannonTarget& a, const CannonTarget& b) {
        auto prio = [](CannonTargetKind k) {
            if (k == CannonTargetKind::Life) return 0;
            if (k == CannonTargetKind::Tome) return 1;
            if (k == CannonTargetKind::Golden) return 2;
            return 3;
        };
        if (prio(a.kind) != prio(b.kind)) return prio(a.kind) < prio(b.kind);
        return a.track_age > b.track_age;
    });
    if (outTargets.size() > 14) outTargets.resize(14);

    state_.active = true;
    state_.kind = SideshowKind::HeroCannonball;
    state_.elapsed_sec = std::max(0.0, timestampSec - startSec_);
    state_.updated_sec = timestampSec;
    state_.cannon_blast_rx = blastRx;
    state_.cannon_blast_ry = blastRy;
    state_.cannon_has_best = hasBest;
    state_.cannon_best_kind = bestKind;
    state_.cannon_best_x = bestX;
    state_.cannon_best_y = bestY;
    state_.cannon_best_value = std::max(0, bestScore);
    state_.cannon_best_combo = bestCombo;
    state_.cannon_best_red_risk = bestRedRisk;
    state_.cannon_life_count = lifeCnt;
    state_.cannon_tome_count = tomeCnt;
    state_.cannon_golden_count = goldCnt;
    state_.cannon_red_count = redCnt;
    state_.cannon_targets = std::move(outTargets);

    // Publish at ~25 Hz for silky-smooth real-time lead overlay without flooding UI/WS
    if (lastPublishSec_ < 0.0 || (timestampSec - lastPublishSec_) >= 0.040) {
        lastPublishSec_ = timestampSec;
        return true;
    }
    return false;
}

// =================================================================================================
// RollingGlobeEngine («Катание на мяче»)
// =================================================================================================

void RollingGlobeEngine::Reset() {
    state_ = SideshowAssistState{};
    startSec_ = -1.0;
    lastTs_ = -1.0;
    lastPublishSec_ = -1.0;
    windOnStreak_ = 0;
    windOffStreak_ = 0;
    windStartSec_ = -100.0;
    windEndSec_ = -100.0;
    prevWindCx_ = -1.0f;
    prevWindCy_ = -1.0f;
    smoothWindDx_ = 0.0f;
    smoothWindDy_ = 0.0f;
    prevDashReady_ = true;
    dashUsedSec_ = -100.0;
    lifeEverSpotted_ = false;
    lifeLastSeenSec_ = -100.0;
    safeInit_ = false;
    smoothSafeX_ = 0.5f;
    smoothSafeY_ = 0.46f;
}

void RollingGlobeEngine::ReadDashCooldown(const RgbaImage& bgra, double ts) {
    // Exact canonical Hor+ mapping for Q-ability slot (xc=480, yc=704 in canonical 1280x788; kCxCanon=583.5294)
    const float pp = (float)bgra.h / 788.0f;
    const float cx = (float)bgra.w * 0.5f + (480.0f - 583.5294f) * pp;
    const float cy = 704.0f * pp;
    const int rad = std::max(6, (int)std::lround(15.0f * pp));
    int x0 = std::clamp((int)std::lround(cx) - rad, 0, bgra.w - 1);
    int x1 = std::clamp((int)std::lround(cx) + rad, x0 + 1, bgra.w);
    int y0 = std::clamp((int)std::lround(cy) - rad, 0, bgra.h - 1);
    int y1 = std::clamp((int)std::lround(cy) + rad, y0 + 1, bgra.h);

    double sSum = 0.0, vSum = 0.0;
    int cnt = 0;
    for (int y = y0; y < y1; y += 2) {
        const uint8_t* row = bgra.bgra.data() + (size_t)y * bgra.w * 4;
        for (int x = x0; x < x1; x += 2) {
            int H, S, V;
            FastBgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            sSum += S;
            vSum += V;
            cnt++;
        }
    }
    if (cnt <= 0) return;
    float meanS = (float)(sSum / cnt);
    float meanV = (float)(vSum / cnt);
    // Verified on real Rolling Globe frames: Ready -> meanS=120, meanV=92; CD -> meanS=48..65, meanV=45..61!
    bool readyNow = (meanS >= 88.0f && meanV >= 74.0f);
    if (prevDashReady_ && !readyNow) {
        dashUsedSec_ = ts;
    }
    prevDashReady_ = readyNow;
    state_.globe_dash_ready = readyNow;
    if (readyNow) {
        state_.globe_dash_cd_sec = 0.0f;
    } else {
        double rem = 7.0 - (ts - dashUsedSec_);
        state_.globe_dash_cd_sec = (float)std::clamp(rem, 0.0, 7.0);
    }
}

void RollingGlobeEngine::UpdateWindDetector(const RgbaImage& bgra, double ts, float& outDx, float& outDy) {
    // Count green wind vortex ring & streaks across arena (excluding HUD and excluding thin hero HP bars!)
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;
    const float sc = (float)gh / 268.0f;
    const float areaSc = sc * sc;

    int greenWindPx = 0;
    double gxSum = 0.0, gySum = 0.0;
    // Sample every 2nd pixel in half-res (= stride 4 in full-res -> <0.1 ms!)
    for (int y = (int)(0.07f * bgra.h); y < (int)(0.77f * bgra.h); y += 4) {
        const uint8_t* row = bgra.bgra.data() + (size_t)y * bgra.w * 4;
        for (int x = (int)(0.16f * bgra.w); x < (int)(0.96f * bgra.w); x += 4) {
            if (IsInHudMask(x, y, bgra.w, bgra.h)) continue;
            int H, S, V;
            FastBgrToHsv(row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2], H, S, V);
            // Bright wind vortex/streak teal-green (verified H=50..92, S=65..220, V>=100 -> calm=28px, wind=760px!)
            if (H >= 50 && H <= 92 && S >= 65 && S <= 220 && V >= 100) {
                greenWindPx++;
                gxSum += (double)x / (double)bgra.w;
                gySum += (double)y / (double)bgra.h;
            }
        }
    }

    // At stride 4 (1/16 of pixels): calm ~28px, wind streaks ~150px, wind ring ~760px!
    const int windThresh = std::max(45, (int)(85 * areaSc));
    const bool windSignal = (greenWindPx >= windThresh);

    if (windSignal) {
        windOnStreak_++;
        windOffStreak_ = 0;
        if (windOnStreak_ >= 2 && !state_.globe_wind_active) {
            state_.globe_wind_active = true;
            windStartSec_ = ts;
            prevWindCx_ = -1.0f;
            prevWindCy_ = -1.0f;
            smoothWindDx_ = 0.0f;
            smoothWindDy_ = 0.0f;
        }
        if (greenWindPx > 0) {
            float cx = (float)(gxSum / greenWindPx);
            float cy = (float)(gySum / greenWindPx);
            if (prevWindCx_ >= 0.0f) {
                float dx = cx - prevWindCx_;
                float dy = cy - prevWindCy_;
                if (std::hypot(dx, dy) > 0.002f && std::hypot(dx, dy) < 0.08f) {
                    smoothWindDx_ = smoothWindDx_ * 0.80f + dx * 20.0f * 0.20f;
                    smoothWindDy_ = smoothWindDy_ * 0.80f + dy * 20.0f * 0.20f;
                }
            }
            prevWindCx_ = cx;
            prevWindCy_ = cy;
        }
    } else {
        windOffStreak_++;
        windOnStreak_ = 0;
        if (state_.globe_wind_active && windOffStreak_ >= 10) {
            state_.globe_wind_active = false;
            windEndSec_ = ts;
            prevWindCx_ = -1.0f;
            prevWindCy_ = -1.0f;
            smoothWindDx_ = 0.0f;
            smoothWindDy_ = 0.0f;
        }
    }

    if (state_.globe_wind_active) {
        state_.globe_wind_left_sec = (float)std::clamp(5.0 - (ts - windStartSec_), 0.2, 5.0);
        state_.globe_wind_since_sec = 0.0f;
        float mag = std::hypot(smoothWindDx_, smoothWindDy_);
        if (mag > 0.06f) {
            outDx = smoothWindDx_ / mag;
            outDy = smoothWindDy_ / mag;
        } else {
            outDx = 0.0f;
            outDy = 0.0f;
        }
    } else {
        state_.globe_wind_left_sec = 0.0f;
        state_.globe_wind_since_sec = (windEndSec_ > 0.0) ? (float)std::max(0.0, ts - windEndSec_)
                                                          : (float)std::max(0.0, ts - startSec_);
        outDx = 0.0f;
        outDy = 0.0f;
    }
}

bool RollingGlobeEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;
    if (startSec_ < 0.0) {
        startSec_ = timestampSec;
        lastTs_ = timestampSec;
    }
    lastTs_ = timestampSec;

    const double elapsed = std::max(0.0, timestampSec - startSec_);
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;
    const float sc = (float)gh / 268.0f;
    const float areaSc = sc * sc;

    // 1. Q-slot Mad Dash cooldown & Wind detector
    ReadDashCooldown(bgra, timestampSec);
    float windDx = 0.0f, windDy = 0.0f;
    UpdateWindDetector(bgra, timestampSec, windDx, windDy);

    // 2. Hero HP bars (to exclude hero capes/spells when spotting Life heart & Tome)
    auto hpBars = DetectHeroHpBarsHalf(bgra, gw, gh);
    auto inHeroBody = [&](float cx, float cy) -> bool {
        for (const auto& hb : hpBars) {
            float hx = 0.5f * (hb.x0 + hb.x1);
            float hy = 0.5f * (hb.y0 + hb.y1);
            if (std::fabs(cx - hx) < 42.0f * sc && cy >= hy - 6.0f * sc && cy <= hy + 68.0f * sc) {
                return true;
            }
        }
        return false;
    };

    // 3. Build half-res classification masks: Magenta Bombs, Ruby Life Heart, Royal Blue Tome
    std::vector<uint8_t> magMask((size_t)gw * gh, 0);
    std::vector<uint8_t> lifeMask((size_t)gw * gh, 0);
    std::vector<uint8_t> blueMask((size_t)gw * gh, 0);

    for (int y = 1; y < gh - 1; y++) {
        int sy = y * 2;
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        const size_t rOff = (size_t)y * gw;
        for (int x = 1; x < gw - 1; x++) {
            int sx = x * 2;
            if (IsInHudMask(sx, sy, bgra.w, bgra.h)) continue;
            const uint8_t* p = row + sx * 4;
            int H, S, V;
            FastBgrToHsv(p[0], p[1], p[2], H, S, V);
            size_t idx = rOff + x;

            // Verified tight neon-magenta bomb circles (H=155..158, S>=140, V>=125)
            if (H >= 146 && H <= 165 && S >= 140 && V >= 120) {
                magMask[idx] = 1;
            }
            // Verified ruby-red Life heart (H=170..179 or 0..6, S>=155, V>=145)
            if ((H >= 170 || H <= 6) && S >= 155 && V >= 145) {
                lifeMask[idx] = 1;
            }
            // Verified royal-blue Tome cover (H=103..125, S>=125, V>=85)
            if (H >= 103 && H <= 125 && S >= 125 && V >= 85) {
                blueMask[idx] = 1;
            }
        }
    }

    // 4. Separate individual Magenta Bombs via dense inner-core erosion (handles overlapping outer rings!)
    std::vector<uint8_t> magCore((size_t)gw * gh, 0);
    for (int y = 2; y < gh - 2; y++) {
        for (int x = 2; x < gw - 2; x++) {
            if (!magMask[(size_t)y * gw + x]) continue;
            int sum = 0;
            for (int dy = -2; dy <= 2; dy++) {
                const uint8_t* r = magMask.data() + (size_t)(y + dy) * gw;
                for (int dx = -2; dx <= 2; dx++) sum += r[x + dx];
            }
            // Thin outer rings have <= 9/25 neighbors; dense expanding inner disc has >= 14/25!
            if (sum >= 14) magCore[(size_t)y * gw + x] = 1;
        }
    }

    auto bombBlobs = ExtractBlobs(magCore, gw, gh, std::max(14, (int)(25 * areaSc)), (int)(22000 * areaSc));
    // Known verified outer blast ellipse on screen (bomb_radius = 275): rx = 0.165*H/W, ry = 0.125
    const float outerRxNorm = (0.165f * (float)bgra.h) / (float)bgra.w;
    const float outerRyNorm = 0.125f;
    const float outerRxHalf = 0.165f * (float)gh;
    const float outerRyHalf = 0.125f * (float)gh;

    std::vector<GlobeBomb> bombs;
    for (const auto& b : bombBlobs) {
        float bw = (float)(b.maxX - b.minX + 1);
        float bh = (float)(b.maxY - b.minY + 1);
        if (bw < 6.0f * sc || bh < 5.0f * sc) continue;
        float bx = (b.cx * 2.0f) / (float)bgra.w;
        float by = (b.cy * 2.0f) / (float)bgra.h;
        // Deduplicate close core fragments belonging to the same bomb
        bool merged = false;
        for (auto& ex : bombs) {
            float dx = (bx - ex.norm_x) / outerRxNorm;
            float dy = (by - ex.norm_y) / outerRyNorm;
            if (dx * dx + dy * dy < 0.35f) {
                merged = true;
                break;
            }
        }
        if (merged) continue;

        float rInX = 0.5f * bw;
        float rInY = 0.5f * bh;
        float fill = std::clamp(0.5f * (rInX / outerRxHalf + rInY / outerRyHalf), 0.14f, 0.98f);
        GlobeBomb gb;
        gb.norm_x = bx;
        gb.norm_y = by;
        gb.rx = outerRxNorm;
        gb.ry = outerRyNorm;
        gb.fill = fill;
        gb.eta_sec = std::clamp((1.0f - fill) * 2.3f, 0.1f, 2.3f);
        bombs.push_back(gb);
    }
    std::sort(bombs.begin(), bombs.end(), [](const GlobeBomb& a, const GlobeBomb& b) {
        return a.fill > b.fill;
    });
    if (bombs.size() > 8) bombs.resize(8);

    // 5. Life Heart & Tome pickup beacons (Life only spawns in 10..30s -> check up to 36s!)
    std::vector<GlobePickup> pickups;
    bool lifeNow = false;

    if (elapsed <= 36.0) {
        auto lifeBlobs = ExtractBlobs(lifeMask, gw, gh, std::max(7, (int)(9 * areaSc)), (int)(160 * areaSc));
        float bestLifeScore = -1.0f;
        GlobePickup bestLife{};
        for (const auto& b : lifeBlobs) {
            int bw = b.maxX - b.minX + 1;
            int bh = b.maxY - b.minY + 1;
            if (bw < (int)(4 * sc) || bh < (int)(5 * sc) || bw > (int)(26 * sc) || bh > (int)(26 * sc)) continue;
            float asp = (float)bw / (float)std::max(1, bh);
            if (asp < 0.35f || asp > 1.85f) continue;
            if (inHeroBody(b.cx, b.cy)) continue;
            // Reject fiery orange hero effects (check nearby orange-yellow ratio)
            int pad = std::max(2, (int)(3 * sc));
            int orangePx = 0;
            for (int y = std::max(0, b.minY - pad); y <= std::min(gh - 1, b.maxY + pad); y++) {
                const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
                for (int x = std::max(0, b.minX - pad); x <= std::min(gw - 1, b.maxX + pad); x++) {
                    int H, S, V;
                    FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                    if (H >= 10 && H <= 28 && S >= 140 && V >= 150) orangePx++;
                }
            }
            if (orangePx > b.area / 2) continue;
            float scLife = (float)b.area - (float)orangePx * 1.5f;
            if (scLife > bestLifeScore) {
                bestLifeScore = scLife;
                bestLife = {true, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h, 1.0f};
            }
        }
        if (bestLifeScore > 0.0f) {
            pickups.push_back(bestLife);
            lifeNow = true;
            lifeEverSpotted_ = true;
            lifeLastSeenSec_ = timestampSec;
        }
    }

    auto blueBlobs = ExtractBlobs(blueMask, gw, gh, std::max(6, (int)(10 * areaSc)), (int)(140 * areaSc));
    for (const auto& b : blueBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw < (int)(5 * sc) || bh < (int)(4 * sc) || bw > (int)(28 * sc) || bh > (int)(24 * sc)) continue;
        if (inHeroBody(b.cx, b.cy)) continue;
        int pad = std::max(3, (int)(4 * sc));
        int goldNear = 0;
        for (int y = std::max(0, b.minY - pad); y <= std::min(gh - 1, b.maxY + pad); y++) {
            const uint8_t* row = bgra.bgra.data() + (size_t)(y * 2) * bgra.w * 4;
            for (int x = std::max(0, b.minX - pad); x <= std::min(gw - 1, b.maxX + pad); x++) {
                int H, S, V;
                FastBgrToHsv(row[x * 8 + 0], row[x * 8 + 1], row[x * 8 + 2], H, S, V);
                if (H >= 22 && H <= 38 && S >= 115 && V >= 120) goldNear++;
            }
        }
        if (goldNear >= std::max(4, (int)(6 * areaSc))) {
            pickups.push_back({false, (b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h, 1.0f});
        }
    }
    if (pickups.size() > 6) pickups.resize(6);

    // 6. Safe Wooden Platform Zone Finder (avoiding all bombs AND cliff abyss!)
    bool hasDangerousBomb = false;
    for (const auto& b : bombs) {
        if (b.fill >= 0.28f) { hasDangerousBomb = true; break; }
    }
    bool foundSafe = false;
    float bestSafeX = 0.52f, bestSafeY = 0.45f;
    if (hasDangerousBomb || bombs.size() >= 2) {
        constexpr int kCols = 14, kRows = 8;
        bool wood[kRows][kCols]{};
        for (int r = 0; r < kRows; r++) {
            float ny = 0.14f + (0.60f * (r + 0.5f)) / kRows;
            int cy = (int)(ny * bgra.h);
            for (int c = 0; c < kCols; c++) {
                float nx = 0.24f + (0.62f * (c + 0.5f)) / kCols;
                int cx = (int)(nx * bgra.w);
                if (IsInHudMask(cx, cy, bgra.w, bgra.h)) continue;
                int blackPx = 0, woodPx = 0, tot = 0;
                for (int dy = -8; dy <= 8; dy += 4) {
                    const uint8_t* row = bgra.bgra.data() + (size_t)std::clamp(cy + dy, 0, bgra.h - 1) * bgra.w * 4;
                    for (int dx = -8; dx <= 8; dx += 4) {
                        int sx = std::clamp(cx + dx, 0, bgra.w - 1);
                        uint8_t b = row[sx * 4 + 0], g = row[sx * 4 + 1], rd = row[sx * 4 + 2];
                        int mx = std::max({(int)rd, (int)g, (int)b});
                        if (mx < 18) blackPx++;
                        else if (mx <= 155 && (int)rd >= (int)b - 6) woodPx++;
                        tot++;
                    }
                }
                if (tot > 0 && blackPx * 5 <= tot && woodPx * 2 >= tot) {
                    wood[r][c] = true;
                }
            }
        }
        // Erode 1 cell from abyss edges so safe spot NEVER sits right on a cliff!
        float bestScore = -1e9f;
        for (int r = 1; r < kRows - 1; r++) {
            float ny = 0.14f + (0.60f * (r + 0.5f)) / kRows;
            for (int c = 1; c < kCols - 1; c++) {
                if (!wood[r][c] || !wood[r - 1][c] || !wood[r + 1][c] || !wood[r][c - 1] || !wood[r][c + 1]) continue;
                float nx = 0.24f + (0.62f * (c + 0.5f)) / kCols;
                float minBombD = 10.0f;
                for (const auto& b : bombs) {
                    float d = std::hypot((nx - b.norm_x) / b.rx, (ny - b.norm_y) / b.ry);
                    if (d < minBombD) minBombD = d;
                }
                // Strongly prefer cells completely outside all bombs (d >= 1.08), never letting an unsafe cell beat a safe one
                float centerDist = std::hypot(nx - 0.52f, ny - 0.44f);
                bool cellSafe = (minBombD >= 1.08f);
                float score = std::min(minBombD, 2.2f) * 2.0f - centerDist * 0.9f;
                if (!cellSafe) score -= 5.0f;
                if ((cellSafe && !foundSafe) || (cellSafe == foundSafe && score > bestScore)) {
                    bestScore = score;
                    bestSafeX = nx;
                    bestSafeY = ny;
                    foundSafe = cellSafe;
                }
            }
        }
        if (foundSafe) {
            if (!safeInit_) {
                smoothSafeX_ = bestSafeX;
                smoothSafeY_ = bestSafeY;
                safeInit_ = true;
            } else {
                smoothSafeX_ = smoothSafeX_ * 0.72f + bestSafeX * 0.28f;
                smoothSafeY_ = smoothSafeY_ * 0.72f + bestSafeY * 0.28f;
            }
        }
    }

    // 7. Life spawn window (10..30s) & Final Hurricane warning (46..60s)
    int lifeWin = 0;
    float lifeEta = 0.0f;
    if (lifeNow) {
        lifeWin = 2;  // Spotted live on field!
    } else if (lifeEverSpotted_ && (timestampSec - lifeLastSeenSec_) > 2.5) {
        lifeWin = 3;  // Already appeared/collected
    } else if (elapsed < 10.0) {
        lifeWin = 0;
        lifeEta = (float)(10.0 - elapsed);
    } else if (elapsed <= 32.0) {
        lifeWin = 1;  // Active spawn window 10..30s!
    } else {
        lifeWin = 3;
    }

    state_.active = true;
    state_.kind = SideshowKind::RollingGlobe;
    state_.elapsed_sec = elapsed;
    state_.updated_sec = timestampSec;
    state_.globe_life_window_state = lifeWin;
    state_.globe_life_eta_sec = lifeEta;
    state_.globe_hurricane_soon = (elapsed >= 46.0 && elapsed < 54.0);
    state_.globe_hurricane_now = (elapsed >= 54.0);
    state_.globe_wind_dx = windDx;
    state_.globe_wind_dy = windDy;
    state_.globe_has_safe = foundSafe;
    state_.globe_safe_x = smoothSafeX_;
    state_.globe_safe_y = smoothSafeY_;
    state_.globe_bombs = std::move(bombs);
    state_.globe_pickups = std::move(pickups);

    if (lastPublishSec_ < 0.0 || (timestampSec - lastPublishSec_) >= 0.045) {
        lastPublishSec_ = timestampSec;
        return true;
    }
    return false;
}

// =================================================================================================
// UnicycleDerbyEngine («Одноколёсное дерби»)
// =================================================================================================

void UnicycleDerbyEngine::Reset() {
    state_ = SideshowAssistState{};
    startSec_ = -1.0;
    lastPublishSec_ = -1.0;
    prevBoostReady_ = true;
    boostUsedSec_ = -100.0;
    prevBananaReady_ = true;
    bananaUsedSec_ = -100.0;
}

void UnicycleDerbyEngine::ReadAbilityCooldowns(const RgbaImage& bgra, double ts) {
    // Q = Speed Boost (5.0s CD), E = Throw Bananas (20.0s CD)
    bool boostReady = ReadAbilitySlotReady(bgra, 0, 76.0f, 68.0f);
    if (prevBoostReady_ && !boostReady) boostUsedSec_ = ts;
    prevBoostReady_ = boostReady;
    state_.uni_boost_ready = boostReady;
    state_.uni_boost_cd_sec = boostReady ? 0.0f : (float)std::clamp(5.0 - (ts - boostUsedSec_), 0.0, 5.0);

    bool bananaReady = ReadAbilitySlotReady(bgra, 2, 72.0f, 68.0f);
    if (prevBananaReady_ && !bananaReady) bananaUsedSec_ = ts;
    prevBananaReady_ = bananaReady;
    state_.uni_banana_ready = bananaReady;
    state_.uni_banana_cd_sec = bananaReady ? 0.0f : (float)std::clamp(20.0 - (ts - bananaUsedSec_), 0.0, 20.0);
}

bool UnicycleDerbyEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;
    if (startSec_ < 0.0) startSec_ = timestampSec;

    const double elapsed = std::max(0.0, timestampSec - startSec_);
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;
    const float sc = (float)gh / 268.0f;
    const float areaSc = sc * sc;

    ReadAbilityCooldowns(bgra, timestampSec);
    auto hpBars = DetectHeroHpBarsHalf(bgra, gw, gh);

    auto inHeroBody = [&](float cx, float cy) -> bool {
        for (const auto& hb : hpBars) {
            float hx = 0.5f * (hb.x0 + hb.x1);
            float hy = 0.5f * (hb.y0 + hb.y1);
            if (std::fabs(cx - hx) < 48.0f * sc && cy >= hy - 8.0f * sc && cy <= hy + 74.0f * sc) {
                return true;
            }
        }
        return false;
    };

    // Detect pale/lemon-yellow banana peel hazards (verified on real Unicycle clips: H=24..44, S>=50, V>=158)
    std::vector<uint8_t> bananaMask((size_t)gw * gh, 0);
    for (int y = 1; y < gh - 1; y++) {
        int sy = y * 2;
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        const size_t rOff = (size_t)y * gw;
        for (int x = 1; x < gw - 1; x++) {
            int sx = x * 2;
            if (IsInHudMask(sx, sy, bgra.w, bgra.h)) continue;
            int H, S, V;
            FastBgrToHsv(row[sx * 4 + 0], row[sx * 4 + 1], row[sx * 4 + 2], H, S, V);
            if (H >= 24 && H <= 44 && S >= 50 && V >= 158) {
                bananaMask[rOff + x] = 1;
            }
        }
    }

    auto banBlobs = ExtractBlobs(bananaMask, gw, gh, std::max(9, (int)(12 * areaSc)), (int)(450 * areaSc));
    std::vector<std::pair<float, float>> bananas;
    for (const auto& b : banBlobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        int maxDim = std::max(bw, bh);
        int minDim = std::min(bw, bh);
        if (maxDim < (int)(8 * sc) || minDim < (int)(4 * sc) || maxDim > (int)(38 * sc)) continue;
        float asp = (float)bw / (float)std::max(1, bh);
        if (asp < 0.40f || asp > 2.8f) continue;
        // Reject tiny dense round gold coins (high fill + small span)
        float fillRatio = (float)b.area / (float)std::max(1, bw * bh);
        if (fillRatio > 0.72f && maxDim < (int)(12 * sc)) continue;
        if (inHeroBody(b.cx, b.cy)) continue;
        bananas.emplace_back((b.cx * 2.0f) / (float)bgra.w, (b.cy * 2.0f) / (float)bgra.h);
    }
    if (bananas.size() > 8) bananas.resize(8);

    std::vector<GlobePickup> pickups;
    bool lifeNow = false;
    DetectLifeAndTomePickups(bgra, hpBars, true, pickups, lifeNow);

    state_.active = true;
    state_.kind = SideshowKind::UnicycleDerby;
    state_.elapsed_sec = elapsed;
    state_.updated_sec = timestampSec;
    state_.uni_remaining_sec = (float)std::clamp(45.0 - elapsed, 0.0, 45.0);
    state_.uni_bananas = std::move(bananas);
    state_.uni_pickups = std::move(pickups);

    if (lastPublishSec_ < 0.0 || (timestampSec - lastPublishSec_) >= 0.050) {
        lastPublishSec_ = timestampSec;
        return true;
    }
    return false;
}

// =================================================================================================
// BalanceActEngine («Поиск баланса»)
// =================================================================================================

void BalanceActEngine::Reset() {
    state_ = SideshowAssistState{};
    startSec_ = -1.0;
    lastPublishSec_ = -1.0;
    prevShieldReady_ = true;
    shieldUsedSec_ = -100.0;
    lifeEverSpotted_ = false;
    lifeLastSeenSec_ = -100.0;
}

void BalanceActEngine::ReadShieldCooldown(const RgbaImage& bgra, double ts) {
    // W = Shield (12.0s CD, 2.0s invulnerability)
    bool ready = ReadAbilitySlotReady(bgra, 1, 76.0f, 70.0f);
    if (prevShieldReady_ && !ready) shieldUsedSec_ = ts;
    prevShieldReady_ = ready;
    state_.bal_shield_ready = ready;
    state_.bal_shield_cd_sec = ready ? 0.0f : (float)std::clamp(12.0 - (ts - shieldUsedSec_), 0.0, 12.0);
}

bool BalanceActEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;
    if (startSec_ < 0.0) startSec_ = timestampSec;

    const double elapsed = std::max(0.0, timestampSec - startSec_);
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;

    ReadShieldCooldown(bgra, timestampSec);
    auto hpBars = DetectHeroHpBarsHalf(bgra, gw, gh);

    std::vector<GlobePickup> pickups;
    bool lifeNow = false;
    DetectLifeAndTomePickups(bgra, hpBars, (elapsed >= 12.0 && elapsed <= 40.0), pickups, lifeNow);
    if (lifeNow) {
        lifeEverSpotted_ = true;
        lifeLastSeenSec_ = timestampSec;
    }

    int lifeWin = 0;
    float lifeEta = 0.0f;
    if (lifeNow) {
        lifeWin = 2;
    } else if (lifeEverSpotted_ && (timestampSec - lifeLastSeenSec_) > 2.5) {
        lifeWin = 3;
    } else if (elapsed < 15.0) {
        lifeWin = 0;
        lifeEta = (float)(15.0 - elapsed);
    } else if (elapsed <= 36.0) {
        lifeWin = 1;
    } else {
        lifeWin = 3;
    }

    state_.active = true;
    state_.kind = SideshowKind::BalanceAct;
    state_.elapsed_sec = elapsed;
    state_.updated_sec = timestampSec;
    state_.bal_back_daggers_active = (elapsed >= 5.0);
    state_.bal_back_daggers_eta_sec = (float)std::max(0.0, 5.0 - elapsed);
    state_.bal_life_window_state = lifeWin;
    state_.bal_life_eta_sec = lifeEta;
    state_.bal_remaining_sec = (float)std::clamp(60.0 - elapsed, 0.0, 60.0);
    state_.bal_pickups = std::move(pickups);

    if (lastPublishSec_ < 0.0 || (timestampSec - lastPublishSec_) >= 0.060) {
        lastPublishSec_ = timestampSec;
        return true;
    }
    return false;
}

// =================================================================================================
// BigTopBrawlEngine («Цирковое побоище»)
// =================================================================================================

void BigTopBrawlEngine::Reset() {
    state_ = SideshowAssistState{};
    startSec_ = -1.0;
    lastPublishSec_ = -1.0;
    clumpInit_ = false;
    smoothClumpX_ = 0.5f;
    smoothClumpY_ = 0.45f;
}

bool BigTopBrawlEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;
    if (startSec_ < 0.0) startSec_ = timestampSec;

    const double elapsed = std::max(0.0, timestampSec - startSec_);
    const int gw = bgra.w / 2;
    const int gh = bgra.h / 2;
    const float sc = (float)gh / 268.0f;

    // Detect both self/ally (green) and brawl opponent (bright red/orange) HP bars to compute team brawl clump center!
    std::vector<uint8_t> barMask((size_t)gw * gh, 0);
    for (int y = 2; y < gh - 2; y++) {
        int sy = y * 2;
        const uint8_t* row = bgra.bgra.data() + (size_t)sy * bgra.w * 4;
        const size_t rOff = (size_t)y * gw;
        for (int x = 2; x < gw - 2; x++) {
            int sx = x * 2;
            if (IsInHudMask(sx, sy, bgra.w, bgra.h)) continue;
            int H, S, V;
            FastBgrToHsv(row[sx * 4 + 0], row[sx * 4 + 1], row[sx * 4 + 2], H, S, V);
            bool greenBar = (H >= 34 && H <= 75 && S >= 140 && V >= 140);
            bool redBar = ((H <= 8 || H >= 172) && S >= 165 && V >= 145);
            if (greenBar || redBar) barMask[rOff + x] = 1;
        }
    }
    auto blobs = ExtractBlobs(barMask, gw, gh, std::max(8, (int)(12 * sc * sc)), (int)(450 * sc * sc));
    double sxSum = 0.0, sySum = 0.0;
    int heroesVis = 0;
    for (const auto& b : blobs) {
        int bw = b.maxX - b.minX + 1;
        int bh = b.maxY - b.minY + 1;
        if (bw >= (int)(14 * sc) && bh <= (int)(8 * sc) && (float)bw >= (float)bh * 2.8f) {
            sxSum += (b.cx * 2.0) / (double)bgra.w;
            sySum += std::clamp((b.cy * 2.0 + 36.0 * sc) / (double)bgra.h, 0.12, 0.78);
            heroesVis++;
        }
    }

    bool hasClump = (heroesVis >= 2);
    if (hasClump) {
        float cx = (float)(sxSum / heroesVis);
        float cy = (float)(sySum / heroesVis);
        if (!clumpInit_) {
            smoothClumpX_ = cx;
            smoothClumpY_ = cy;
            clumpInit_ = true;
        } else {
            smoothClumpX_ = smoothClumpX_ * 0.78f + cx * 0.22f;
            smoothClumpY_ = smoothClumpY_ * 0.78f + cy * 0.22f;
        }
    }

    state_.active = true;
    state_.kind = SideshowKind::BigTopBrawl;
    state_.elapsed_sec = elapsed;
    state_.updated_sec = timestampSec;
    state_.brawl_remaining_sec = (float)std::clamp(45.0 - elapsed, 0.0, 45.0);
    state_.brawl_final_phase = (elapsed >= 34.0);
    state_.brawl_has_clump = hasClump;
    state_.brawl_clump_x = smoothClumpX_;
    state_.brawl_clump_y = smoothClumpY_;
    state_.brawl_heroes_visible = std::min(4, heroesVis);

    if (lastPublishSec_ < 0.0 || (timestampSec - lastPublishSec_) >= 0.080) {
        lastPublishSec_ = timestampSec;
        return true;
    }
    return false;
}

// =================================================================================================
// SideshowAssistRunner (0% CPU / 0 threads in idle, wakes at 60 FPS on Hero Cannonball / Rolling Globe)
// =================================================================================================

SideshowAssistRunner::~SideshowAssistRunner() {
    Stop();
}

void SideshowAssistRunner::Start() {
    running_.store(true, std::memory_order_release);
}

void SideshowAssistRunner::Stop() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(wakeMu_);
        running_.store(false, std::memory_order_release);
        active_burst_.store(false, std::memory_order_release);
        target_kind_.store((uint8_t)SideshowKind::None, std::memory_order_release);
        toJoin = std::move(worker_);
    }
    wakeCv_.notify_all();
    if (toJoin.joinable()) toJoin.join();
}

void SideshowAssistRunner::SetEnabled(bool enabled) {
    enabled_.store(enabled, std::memory_order_release);
    if (!enabled) {
        ForceClear();
    }
}

void SideshowAssistRunner::ForceClear() {
    bool wasBurst = active_burst_.exchange(false, std::memory_order_acq_rel);
    target_kind_.store((uint8_t)SideshowKind::None, std::memory_order_release);
    if (wasBurst) wakeCv_.notify_all();
    bool wasActive = false;
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        wasActive = state_.active || state_.kind != SideshowKind::None;
    }
    if (wasBurst || wasActive) {
        SideshowAssistState empty;
        PublishState(empty);
    }
}

SideshowAssistState SideshowAssistRunner::GetState() const {
    std::lock_guard<std::mutex> lk(stateMu_);
    return state_;
}

void SideshowAssistRunner::PublishState(const SideshowAssistState& st) {
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        state_ = st;
    }
    if (on_state_changed) on_state_changed(st);
}

void SideshowAssistRunner::TriggerIfDetected(SideshowKind kind) {
    if (kind == SideshowKind::None) return;
    if (!enabled_.load(std::memory_order_acquire)) return;
    last_trigger_sec_.store(MonotonicSec(), std::memory_order_release);
    target_kind_.store((uint8_t)kind, std::memory_order_release);

    std::lock_guard<std::mutex> lk(wakeMu_);
    if (!running_.load(std::memory_order_acquire)) return;
    if (active_burst_.exchange(true, std::memory_order_acq_rel)) return;
    if (!worker_.joinable()) {
        worker_ = std::thread(&SideshowAssistRunner::WorkerLoop, this);
    }
    wakeCv_.notify_all();
}

void SideshowAssistRunner::WorkerLoop() {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    auto sleepSec = [&](double sec) {
        if (sec <= 0.0005) return;
        if (timer) {
            LARGE_INTEGER due{};
            due.QuadPart = -(LONGLONG)(sec * 10000000.0);
            if (due.QuadPart < 0 && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer, INFINITE);
                return;
            }
        }
        Sleep((DWORD)std::max(1.0, std::floor(sec * 1000.0)));
    };

    while (running_.load(std::memory_order_acquire)) {
        if (!active_burst_.load(std::memory_order_acquire) || !enabled_.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lk(wakeMu_);
            wakeCv_.wait_for(lk, std::chrono::milliseconds(500), [&] {
                return !running_.load(std::memory_order_acquire) ||
                       (active_burst_.load(std::memory_order_acquire) && enabled_.load(std::memory_order_acquire));
            });
            continue;
        }

        const SideshowKind kind = (SideshowKind)target_kind_.load(std::memory_order_acquire);
        if (kind == SideshowKind::None) {
            active_burst_.store(false, std::memory_order_release);
            continue;
        }

        const double burstInterval = (kind == SideshowKind::HeroCannonball || kind == SideshowKind::RollingGlobe)
                                         ? (1.0 / 60.0)
                                         : (kind == SideshowKind::UnicycleDerby
                                                ? (1.0 / 25.0)
                                                : (kind == SideshowKind::BalanceAct ? (1.0 / 20.0) : (1.0 / 15.0)));
        const int burstFps = (int)std::lround(1.0 / burstInterval);
        LogInfo(std::string("SideshowAssistRunner: entering ") + std::to_string(burstFps) + " FPS burst for " + SideshowKindCode(kind));
        HeroCannonballEngine cannonEngine;
        RollingGlobeEngine globeEngine;
        UnicycleDerbyEngine unicycleEngine;
        BalanceActEngine balanceEngine;
        BigTopBrawlEngine brawlEngine;
        BurstBgraCapturer cap;
        RgbaImage frame;
        int capSrcW = 0, capSrcH = 0;
        bool capReady = false;
        double nextTick = MonotonicSec();
        const double burstStart = nextTick;

        while (running_.load(std::memory_order_acquire) &&
               enabled_.load(std::memory_order_acquire) &&
               active_burst_.load(std::memory_order_acquire) &&
               (SideshowKind)target_kind_.load(std::memory_order_acquire) == kind) {
            double now = MonotonicSec();
            double sinceTrigger = now - last_trigger_sec_.load(std::memory_order_acquire);
            // Auto-exit once LiveWatchLoop stops seeing this sideshow for > 5s (or hard cap 95s)
            if (sinceTrigger > 5.0 || (now - burstStart) > 95.0) {
                break;
            }

            DotaWindowInfo win{};
            if (!InspectDotaWindow(win) || win.iconic || !win.foreground || !win.unobscured) {
                sleepSec(0.05);
                continue;
            }
            int sw = (int)(win.client_rect.right - win.client_rect.left);
            int sh = (int)(win.client_rect.bottom - win.client_rect.top);
            if (sw < 320 || sh < 200) {
                sleepSec(0.05);
                continue;
            }
            if (!capReady || sw != capSrcW || sh != capSrcH) {
                int dh = std::min(sh, 536);
                int dw = std::max(320, ((int)std::lround((double)sw * dh / sh)) & ~1);
                capReady = cap.Init(win.client_rect, dw, dh);
                capSrcW = sw;
                capSrcH = sh;
                if (!capReady) {
                    sleepSec(0.10);
                    continue;
                }
                LogInfo(std::string("SideshowAssistRunner: capture ready (") + std::to_string(dw) + "x" +
                        std::to_string(dh) + ", backend=" + cap.BackendName() + ")");
            }

            const bool useNewOnly = (kind == SideshowKind::HeroCannonball || kind == SideshowKind::RollingGlobe);
            if (!useNewOnly) {
                double waitS = nextTick - MonotonicSec();
                if (waitS > 0.0005) sleepSec(std::min(waitS, 0.050));
            }

            double fnow = MonotonicSec();
            bool gotFrame = false;
            if (useNewOnly) {
                double frameTs = fnow;
                gotFrame = cap.GrabNew(win.client_rect, frame, frameTs, 16);
                if (gotFrame && frameTs > 0.0) fnow = frameTs;
            } else {
                gotFrame = cap.Grab(win.client_rect, frame);
            }
            if (gotFrame) {
                if (kind == SideshowKind::HeroCannonball) {
                    if (cannonEngine.ProcessFrame(frame, fnow)) {
                        PublishState(cannonEngine.GetState());
                    }
                } else if (kind == SideshowKind::RollingGlobe) {
                    if (globeEngine.ProcessFrame(frame, fnow)) {
                        PublishState(globeEngine.GetState());
                    }
                } else if (kind == SideshowKind::UnicycleDerby) {
                    if (unicycleEngine.ProcessFrame(frame, fnow)) {
                        PublishState(unicycleEngine.GetState());
                    }
                } else if (kind == SideshowKind::BalanceAct) {
                    if (balanceEngine.ProcessFrame(frame, fnow)) {
                        PublishState(balanceEngine.GetState());
                    }
                } else if (kind == SideshowKind::BigTopBrawl) {
                    if (brawlEngine.ProcessFrame(frame, fnow)) {
                        PublishState(brawlEngine.GetState());
                    }
                }
            }

            if (!useNewOnly) {
                nextTick += burstInterval;
                if (fnow - nextTick > 0.15) nextTick = fnow + burstInterval;
            }
        }

        cap.Reset();
        // If a rapid switch to another sideshow kind triggered exit from the inner loop, transition immediately!
        const SideshowKind nextKind = (SideshowKind)target_kind_.load(std::memory_order_acquire);
        if (running_.load(std::memory_order_acquire) &&
            enabled_.load(std::memory_order_acquire) &&
            active_burst_.load(std::memory_order_acquire) &&
            nextKind != SideshowKind::None && nextKind != kind) {
            LogInfo(std::string("SideshowAssistRunner: switching burst -> ") + SideshowKindCode(nextKind));
            continue;
        }
        active_burst_.store(false, std::memory_order_release);
        SideshowAssistState cleared;
        PublishState(cleared);
        LogInfo("SideshowAssistRunner: burst finished, returning to idle (0% CPU)");
    }

    if (timer) CloseHandle(timer);
}

}  // namespace dh
