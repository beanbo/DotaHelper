#include "mystery_box.h"
#include "capture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numeric>

namespace dh {

const char* MysteryRewardCode(MysteryReward r) {
    switch (r) {
        case MysteryReward::Life: return "life";
        case MysteryReward::Tome: return "tome";
        case MysteryReward::Big500: return "big_500";
        case MysteryReward::Small150: return "small_150";
        default: return "unknown";
    }
}

const char* MysteryPhaseCode(MysteryPhase p) {
    switch (p) {
        case MysteryPhase::WaitingReveal: return "waiting_reveal";
        case MysteryPhase::Revealing: return "revealing";
        case MysteryPhase::WaitingBoxes: return "waiting_boxes";
        case MysteryPhase::Shuffling: return "shuffling";
        case MysteryPhase::Ready: return "ready";
        default: return "idle";
    }
}

json MysteryBoxState::ToJson() const {
    json arr = json::array();
    for (int i = 0; i < 24; i++) {
        arr.push_back({
            {"index", i},
            {"row", i / 6},
            {"col", i % 6},
            {"reward", MysteryRewardCode(cells[i].reward)},
            {"confidence", std::round(cells[i].confidence * 100.0) / 100.0},
            {"opened", cells[i].opened},
            {"norm_x", cells[i].norm_x},
            {"norm_y", cells[i].norm_y},
        });
    }
    return {
        {"active", active},
        {"phase", MysteryPhaseCode(phase)},
        {"shuffle_step", shuffle_step},
        {"total_shuffles", total_shuffles},
        {"map_ready", map_ready},
        {"shuffle_done", shuffle_done},
        {"remaining_life", remaining_life},
        {"remaining_tomes", remaining_tomes},
        {"remaining_big", remaining_big},
        {"remaining_small", remaining_small},
        {"cells", std::move(arr)},
    };
}

namespace {

// Verified Hor+ normalized 6x4 coordinates (identical across 16:9, 16:10, and 21:9!)
constexpr float kRowLidYn[4]  = {0.1213f, 0.2313f, 0.3694f, 0.5485f};
constexpr float kRowDxN[4]    = {0.1552f, 0.1746f, 0.1970f, 0.2265f};
constexpr float kRowScale[4]  = {0.78f,   0.88f,   1.00f,   1.15f};
constexpr float kTileDyN[4]   = {0.0597f, 0.0709f, 0.0840f, 0.0970f};
// Floating 3D reward centers during the 6s reveal (float above wooden floor tiles — avoids clipping row 3!)
constexpr float kRewYn[4]     = {0.1570f, 0.2640f, 0.3980f, 0.5630f};
constexpr float kRewDxN[4]    = {0.1490f, 0.1650f, 0.1850f, 0.2100f};

// Exact O(N^3) Hungarian algorithm for square NxN minimum-cost assignment (N <= 24 -> <0.05 ms!)
std::vector<int> SolveHungarian(const std::vector<double>& cost, int n) {
    std::vector<double> u(n + 1, 0.0), v(n + 1, 0.0);
    std::vector<int> p(n + 1, 0), way(n + 1, 0);
    for (int i = 1; i <= n; i++) {
        p[0] = i;
        int j0 = 0;
        std::vector<double> minv(n + 1, 1e18);
        std::vector<uint8_t> used(n + 1, 0);
        do {
            used[j0] = 1;
            int i0 = p[j0];
            double delta = 1e18;
            int j1 = 0;
            for (int j = 1; j <= n; j++) {
                if (!used[j]) {
                    double cur = cost[(size_t)(i0 - 1) * n + (j - 1)] - u[i0] - v[j];
                    if (cur < minv[j]) {
                        minv[j] = cur;
                        way[j] = j0;
                    }
                    if (minv[j] < delta) {
                        delta = minv[j];
                        j1 = j;
                    }
                }
            }
            for (int j = 0; j <= n; j++) {
                if (used[j]) {
                    u[p[j]] += delta;
                    v[j] -= delta;
                } else {
                    minv[j] -= delta;
                }
            }
            j0 = j1;
        } while (p[j0] != 0);
        do {
            int j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0 != 0);
    }
    std::vector<int> assign(n, 0);
    for (int j = 1; j <= n; j++) {
        if (p[j] >= 1 && p[j] <= n) assign[p[j] - 1] = j - 1;
    }
    return assign;
}

// Solve 8x8 linear system (Gaussian elimination with partial pivoting) for 2D projective homography from 4 corners
bool ComputeHomographyFrom4Pts(const double src[4][2], const double dst[4][2], double H[9]) {
    double A[8][9]{};
    for (int i = 0; i < 4; i++) {
        double u = src[i][0], v = src[i][1];
        double x = dst[i][0], y = dst[i][1];
        int r0 = 2 * i, r1 = 2 * i + 1;
        A[r0][0] = u; A[r0][1] = v; A[r0][2] = 1; A[r0][6] = -u * x; A[r0][7] = -v * x; A[r0][8] = x;
        A[r1][3] = u; A[r1][4] = v; A[r1][5] = 1; A[r1][6] = -u * y; A[r1][7] = -v * y; A[r1][8] = y;
    }
    for (int col = 0; col < 8; col++) {
        int piv = col;
        for (int r = col + 1; r < 8; r++) {
            if (std::fabs(A[r][col]) > std::fabs(A[piv][col])) piv = r;
        }
        if (std::fabs(A[piv][col]) < 1e-12) return false;
        if (piv != col) {
            for (int c = col; c <= 8; c++) std::swap(A[col][c], A[piv][c]);
        }
        double inv = 1.0 / A[col][col];
        for (int c = col; c <= 8; c++) A[col][c] *= inv;
        for (int r = 0; r < 8; r++) {
            if (r == col) continue;
            double f = A[r][col];
            for (int c = col; c <= 8; c++) A[r][c] -= f * A[col][c];
        }
    }
    for (int i = 0; i < 8; i++) H[i] = A[i][8];
    H[8] = 1.0;
    return true;
}

inline uint8_t BgraLuma(const uint8_t* p) {
    return (uint8_t)((30 * (int)p[2] + 59 * (int)p[1] + 11 * (int)p[0]) / 100);
}

}  // namespace

// --- MysteryBoxEngine ---

MysteryBoxEngine::MysteryBoxEngine() {
    Reset();
}

void MysteryBoxEngine::Reset() {
    state_ = {};
    geom_ = {};
    geomInit_ = false;
    geomSnappedReveal_ = false;
    geomSnappedBoxes_ = false;
    startSec_ = 0.0;
    phaseEnterSec_ = 0.0;
    lastFrameSec_ = -1.0;
    lastMotionSec_ = 0.0;
    lastOpenCheckSec_ = 0.0;
    lastRevealSampleSec_ = -100.0;
    lastBgUpdateSec_ = -100.0;
    lastLidSampleSec_ = -100.0;
    quietSinceSec_ = -1.0;
    frameCount_ = 0;
    smallLumaHist_.clear();
    motWindow_.clear();
    revealSamples_.clear();
    bgLumaHalf_.clear();
    bgInit_ = false;
    inStepMotion_ = false;
    baselineLids_ = 24;
    stepStartSec_ = 0.0;
    stepQuietSinceSec_ = -1.0;
    stepQuietCount_ = 0;
    settledSinceSec_ = -1.0;
    preRoll_.clear();
    stepTimes_.clear();
    stepSlotPres_.clear();
    stepSlotDiffFromStart_.clear();
    stepLidMaps_.clear();
    openMissStreak_.fill(0);
    openSeenStreak_.fill(0);
}

void MysteryBoxEngine::InitGeometry(int workW, int workH, float shiftX, float shiftY) {
    geom_.workW = workW;
    geom_.workH = workH;
    const float H = (float)workH;
    const float cx = workW * 0.5f + shiftX;
    for (int r = 0; r < 4; r++) {
        float yl = kRowLidYn[r] * H + shiftY;
        float dx = kRowDxN[r] * H;
        float ty = (kRowLidYn[r] + kTileDyN[r]) * H + shiftY;
        float ry = kRewYn[r] * H + shiftY;
        float rdx = kRewDxN[r] * H;
        for (int c = 0; c < 6; c++) {
            int idx = r * 6 + c;
            geom_.lidX[idx] = cx + (c - 2.5f) * dx;
            geom_.lidY[idx] = yl;
            geom_.scale[idx] = kRowScale[r] * (H / 536.0f);
            geom_.tileX[idx] = geom_.lidX[idx];
            geom_.tileY[idx] = ty;
            geom_.rewX[idx] = cx + (c - 2.5f) * rdx;
            geom_.rewY[idx] = ry;
        }
    }
    const double src[4][2] = {{0.0, 0.0}, {5.0, 0.0}, {5.0, 3.0}, {0.0, 3.0}};
    const double dst[4][2] = {
        {geom_.lidX[0], geom_.lidY[0]},
        {geom_.lidX[5], geom_.lidY[5]},
        {geom_.lidX[23], geom_.lidY[23]},
        {geom_.lidX[18], geom_.lidY[18]},
    };
    ComputeHomographyFrom4Pts(src, dst, geom_.H);

    // Arena ROI covering all 24 boxes with generous padding
    int padX = (int)std::lround(0.11f * H);
    int padY = (int)std::lround(0.08f * H);
    geom_.roiX0 = std::clamp((int)std::floor(geom_.lidX[18]) - padX, 0, workW - 4) & ~1;
    geom_.roiX1 = std::clamp((int)std::ceil(geom_.lidX[23]) + padX, geom_.roiX0 + 4, workW) & ~1;
    geom_.roiY0 = std::clamp((int)std::floor(geom_.lidY[0]) - padY, 0, workH - 4) & ~1;
    geom_.roiY1 = std::clamp((int)std::ceil(geom_.lidY[23]) + padY, geom_.roiY0 + 4, workH) & ~1;
    geom_.mapW = (geom_.roiX1 - geom_.roiX0) / 2;
    geom_.mapH = (geom_.roiY1 - geom_.roiY0) / 2;
    geomInit_ = true;
    UpdateNormalizedCoords();
}

void MysteryBoxEngine::GridToWork(double col, double row, double& outX, double& outY) const {
    const double* H = geom_.H;
    double w = H[6] * col + H[7] * row + H[8];
    if (std::fabs(w) < 1e-9) w = 1.0;
    outX = (H[0] * col + H[1] * row + H[2]) / w;
    outY = (H[3] * col + H[4] * row + H[5]) / w;
}

void MysteryBoxEngine::UpdateNormalizedCoords() {
    if (geom_.workW <= 0 || geom_.workH <= 0) return;
    for (int i = 0; i < 24; i++) {
        state_.cells[i].norm_x = geom_.lidX[i] / (float)geom_.workW;
        state_.cells[i].norm_y = geom_.lidY[i] / (float)geom_.workH;
    }
}

void MysteryBoxEngine::RefreshCounts() {
    state_.remaining_life = state_.remaining_tomes = state_.remaining_big = state_.remaining_small = 0;
    for (int i = 0; i < 24; i++) {
        if (state_.cells[i].opened) continue;
        switch (state_.cells[i].reward) {
            case MysteryReward::Life: state_.remaining_life++; break;
            case MysteryReward::Tome: state_.remaining_tomes++; break;
            case MysteryReward::Big500: state_.remaining_big++; break;
            case MysteryReward::Small150: state_.remaining_small++; break;
            default: break;
        }
    }
}

void MysteryBoxEngine::SnapGeometryShift(const RgbaImage& work, bool forTiles) {
    // Fast 2D shift alignment (±24px, stride 4 then refine ±3px) so slight camera offsets or 16:9/16:10 align sub-pixel!
    float bestDx = 0.0f, bestDy = 0.0f;
    int bestHits = -1;
    auto evalShift = [&](float dx, float dy) -> int {
        int score = 0;
        for (int i = 0; i < 24; i++) {
            int cx = (int)std::lround((forTiles ? geom_.tileX[i] : geom_.lidX[i]) + dx);
            int cy = (int)std::lround((forTiles ? geom_.tileY[i] : geom_.lidY[i]) + dy);
            int rx = std::max(4, (int)std::lround(10.0f * geom_.scale[i]));
            int ry = std::max(4, (int)std::lround(8.0f * geom_.scale[i]));
            for (int y = std::max(0, cy - ry); y <= std::min(work.h - 1, cy + ry); y += 3) {
                const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
                for (int x = std::max(0, cx - rx); x <= std::min(work.w - 1, cx + rx); x += 3) {
                    uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                    if (r > 100 && g > 85 && (int)r - (int)b > 18 && (int)g - (int)b > 10 && (int)r - (int)g < 48) score++;
                }
            }
        }
        return score;
    };
    int baseScore = evalShift(0.0f, 0.0f);
    bestHits = baseScore;
    int maxR = std::max(12, (int)std::lround(0.045f * work.h));
    for (int dy = -maxR; dy <= maxR; dy += 4) {
        for (int dx = -maxR; dx <= maxR; dx += 4) {
            int s = evalShift((float)dx, (float)dy);
            if (s > bestHits) { bestHits = s; bestDx = (float)dx; bestDy = (float)dy; }
        }
    }
    if (bestHits > baseScore + 25) {
        float rx0 = bestDx, ry0 = bestDy;
        for (int dy = -3; dy <= 3; dy++) {
            for (int dx = -3; dx <= 3; dx++) {
                int s = evalShift(rx0 + dx, ry0 + dy);
                if (s > bestHits) { bestHits = s; bestDx = rx0 + dx; bestDy = ry0 + dy; }
            }
        }
        int oldRoiX0 = geom_.roiX0, oldRoiY0 = geom_.roiY0;
        int oldMapW = geom_.mapW, oldMapH = geom_.mapH;
        InitGeometry(work.w, work.h, bestDx, bestDy);
        // Translate the dark-floor background learned during reveal into the shifted ROI
        // (clearing it after boxes have landed would replace the dark floor with bright golden box lids!).
        if (bgInit_ && bgLumaHalf_.size() == (size_t)oldMapW * oldMapH && geom_.mapW > 0 && geom_.mapH > 0) {
            std::vector<float> shifted((size_t)geom_.mapW * geom_.mapH, 55.0f);
            int offX = (geom_.roiX0 - oldRoiX0) / 2;
            int offY = (geom_.roiY0 - oldRoiY0) / 2;
            for (int y = 0; y < geom_.mapH; y++) {
                int sy = std::clamp(y + offY, 0, oldMapH - 1);
                for (int x = 0; x < geom_.mapW; x++) {
                    int sx = std::clamp(x + offX, 0, oldMapW - 1);
                    shifted[(size_t)y * geom_.mapW + x] = bgLumaHalf_[(size_t)sy * oldMapW + sx];
                }
            }
            bgLumaHalf_ = std::move(shifted);
        } else {
            bgInit_ = false;
            bgLumaHalf_.clear();
        }
        smallLumaHist_.clear();
        motWindow_.clear();
        preRoll_.clear();
    }
}

int MysteryBoxEngine::CountPresentLids(const RgbaImage& work) const {
    int lids = 0;
    for (int i = 0; i < 24; i++) {
        int cx = (int)std::lround(geom_.lidX[i]);
        int cy = (int)std::lround(geom_.lidY[i]);
        int rx = std::max(5, (int)std::lround(12.0f * geom_.scale[i]));
        int ry = std::max(4, (int)std::lround(9.0f * geom_.scale[i]));
        int warm = 0, tot = 0;
        for (int y = std::max(0, cy - ry); y <= std::min(work.h - 1, cy + ry); y += 2) {
            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
            for (int x = std::max(0, cx - rx); x <= std::min(work.w - 1, cx + rx); x += 2) {
                uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                if (r > 95 && g > 80 && (int)r - (int)b > 16 && (int)g - (int)b > 8 && (int)r - (int)g < 48) warm++;
                tot++;
            }
        }
        if (tot > 0 && (float)warm / (float)tot >= 0.22f) lids++;
    }
    return lids;
}

void MysteryBoxEngine::CountRevealRewards(const RgbaImage& work, int& outGold, int& outHeart) const {
    outGold = 0;
    outHeart = 0;
    for (int i = 0; i < 24; i++) {
        int cx = (int)std::lround(geom_.rewX[i]);
        int cy = (int)std::lround(geom_.rewY[i]);
        int rx = std::max(10, (int)std::lround(24.0f * geom_.scale[i]));
        int ry = std::max(10, (int)std::lround(26.0f * geom_.scale[i]));
        int gp = 0, hp = 0;
        for (int y = std::max(0, cy - ry); y < std::min(work.h, cy + ry); y += 2) {
            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
            for (int x = std::max(0, cx - rx); x < std::min(work.w, cx + rx); x += 2) {
                int b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                if (r > 170 && g > 145 && r - b > 75 && g - b > 55) gp++;
                if (r > 150 && r - g > 70 && g < 110) hp++;
            }
        }
        if (gp >= 14) outGold++;
        if (hp >= 10) outHeart++;
    }
}

void MysteryBoxEngine::ClassifyInitialRewards() {
    const int n = (int)revealSamples_.size();
    if (n == 0) return;

    // Skip the very newest 2 samples if we have plenty (box-drop can start on the last sample).
    int endIdx = (n > 10) ? (n - 2) : n;
    if (endIdx <= 0) return;

    // Use the last 55% of clean reveal samples for 500g vs 150g gold sizing so neither an early camera-pan
    // trigger nor the 1.5-2.0s "MEMORIZE" banner across row 0 ever depresses row-0 500g coin bags.
    int lateStart = (endIdx > 10) ? (endIdx * 45 / 100) : 0;

    std::vector<float> vals;
    vals.reserve((size_t)endIdx);
    auto pctOf = [&](int lo, int hi, float q, auto getter) -> float {
        vals.clear();
        for (int k = lo; k < hi; k++) vals.push_back(getter(revealSamples_[k]));
        if (vals.empty()) return 0.0f;
        size_t idx = std::min(vals.size() - 1, (size_t)std::floor(q * (float)(vals.size() - 1) + 0.5f));
        std::nth_element(vals.begin(), vals.begin() + idx, vals.end());
        return vals[idx];
    };

    float heartP75[24]{}, heartNetP75[24]{}, tomeNetP75[24]{}, goldLateMed[24]{};
    for (int i = 0; i < 24; i++) {
        // Per-frame contrast + 75th percentile across the full 6s reveal:
        // survives BOTH late hero occlusion (e.g. golden Dawnbreaker walking onto the Heart!)
        // AND early "MEMORIZE" banner occlusion on row 0 AND 3D Tome edge-on rotation!
        heartP75[i]    = pctOf(0, endIdx, 0.75f, [i](const RevealSample& s) { return s.heart[i]; });
        heartNetP75[i] = pctOf(0, endIdx, 0.75f, [i](const RevealSample& s) { return s.heart[i] - 0.50f * s.gold[i]; });
        tomeNetP75[i]  = pctOf(0, endIdx, 0.75f, [i](const RevealSample& s) { return s.tome[i] - 0.50f * s.gold[i]; });
        goldLateMed[i] = pctOf(lateStart, endIdx, 0.50f, [i](const RevealSample& s) { return s.gold[i]; });
    }

    // Exact fixed-quota assignment: 1 Life + 4 Tomes + 12 Big Coins (500) + 7 Small Coins (150) = 24!
    std::array<bool, 24> used{};
    auto assignCell = [&](int idx, MysteryReward r) {
        used[idx] = true;
        state_.cells[idx].reward = r;
        state_.cells[idx].confidence = 1.0f;
        state_.cells[idx].opened = false;
    };

    // 1. Top 1 Heart (Life): require genuine red heart pixels (heartP75 >= 12) so an empty/tome cell
    // with 0 red pixels can NEVER beat a real Heart that a golden hero later walked onto!
    int bestH = 0;
    float bestHScore = -1e9f;
    for (int i = 0; i < 24; i++) {
        float sc = (heartP75[i] >= 12.0f) ? heartNetP75[i] : (heartP75[i] - 1000.0f);
        if (sc > bestHScore) { bestHScore = sc; bestH = i; }
    }
    assignCell(bestH, MysteryReward::Life);

    // 2. Top 4 Attribute Tomes: per-frame (blue - 0.5*gold) at 75th percentile cleanly picks all 4 spinning Tomes
    // even behind the early row-0 banner or with heroes walking across the grid.
    std::vector<int> rem;
    for (int i = 0; i < 24; i++) if (!used[i]) rem.push_back(i);
    std::sort(rem.begin(), rem.end(), [&](int a, int b) { return tomeNetP75[a] > tomeNetP75[b]; });
    for (int k = 0; k < 4 && k < (int)rem.size(); k++) assignCell(rem[k], MysteryReward::Tome);

    // 3. Top 12 Big Coin Bags (500g) using post-banner median gold
    rem.clear();
    for (int i = 0; i < 24; i++) if (!used[i]) rem.push_back(i);
    std::sort(rem.begin(), rem.end(), [&](int a, int b) { return goldLateMed[a] > goldLateMed[b]; });
    for (int k = 0; k < 12 && k < (int)rem.size(); k++) assignCell(rem[k], MysteryReward::Big500);

    // 4. Remaining 7 Small Coins (150g)
    for (int i = 0; i < 24; i++) if (!used[i]) assignCell(i, MysteryReward::Small150);

    state_.map_ready = true;
    RefreshCounts();
}

void MysteryBoxEngine::UpdateShuffleBackground(const RgbaImage& work) {
    const int mw = geom_.mapW, mh = geom_.mapH;
    if (mw <= 0 || mh <= 0) return;
    if (!bgInit_ || bgLumaHalf_.size() != (size_t)mw * mh) {
        bgLumaHalf_.resize((size_t)mw * mh);
        for (int y = 0; y < mh; y++) {
            const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 2) * work.w * 4;
            for (int x = 0; x < mw; x++) {
                bgLumaHalf_[(size_t)y * mw + x] = (float)BgraLuma(rp + (size_t)(geom_.roiX0 + x * 2) * 4);
            }
        }
        bgInit_ = true;
        return;
    }
    // Asymmetric exponential filter converges rapidly to the dark static arena floor (~15th percentile)
    // while resisting bright moving boxes or walking heroes.
    for (int y = 0; y < mh; y++) {
        const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 2) * work.w * 4;
        float* brow = bgLumaHalf_.data() + (size_t)y * mw;
        for (int x = 0; x < mw; x++) {
            float lum = (float)BgraLuma(rp + (size_t)(geom_.roiX0 + x * 2) * 4);
            float cur = brow[x];
            if (lum < cur) brow[x] = cur * 0.72f + lum * 0.28f;
            else brow[x] = cur * 0.995f + lum * 0.005f;
        }
    }
}

void MysteryBoxEngine::ComputeLidMapHalf(const RgbaImage& work, std::vector<uint8_t>& outMap) const {
    const int mw = geom_.mapW, mh = geom_.mapH;
    outMap.assign((size_t)mw * mh, 0);
    if (mw <= 0 || mh <= 0 || !bgInit_) return;

    // 1. Rotation-invariant warm golden lid AND brighter than static arena floor
    std::vector<int> integral((size_t)(mh + 1) * (mw + 1), 0);
    for (int y = 0; y < mh; y++) {
        const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 2) * work.w * 4;
        const float* brow = bgLumaHalf_.data() + (size_t)y * mw;
        int* irow = integral.data() + (size_t)(y + 1) * (mw + 1);
        const int* iprev = integral.data() + (size_t)y * (mw + 1);
        int run = 0;
        for (int x = 0; x < mw; x++) {
            const uint8_t* p = rp + (size_t)(geom_.roiX0 + x * 2) * 4;
            int b = p[0], g = p[1], r = p[2];
            float lum = 0.30f * r + 0.59f * g + 0.11f * b;
            bool warm = (r > 90 && g > 75 && r - b > 16 && g - b > 8 && r - g > -8 && r - g < 48);
            bool fg = (lum - brow[x]) > 24.0f;
            run += (warm && fg) ? 1 : 0;
            irow[x + 1] = iprev[x + 1] + run;
        }
    }
    // 2. 9x9 box mean scaled to uint8 [0..255] via integral image
    const int rad = std::max(3, (int)std::lround(4.0f * (geom_.workH / 536.0f)));
    for (int y = 0; y < mh; y++) {
        int y0 = std::max(0, y - rad);
        int y1 = std::min(mh, y + rad + 1);
        const int* r0 = integral.data() + (size_t)y0 * (mw + 1);
        const int* r1 = integral.data() + (size_t)y1 * (mw + 1);
        uint8_t* drow = outMap.data() + (size_t)y * mw;
        for (int x = 0; x < mw; x++) {
            int x0 = std::max(0, x - rad);
            int x1 = std::min(mw, x + rad + 1);
            int sum = r1[x1] - r0[x1] - r1[x0] + r0[x0];
            int area = (y1 - y0) * (x1 - x0);
            drow[x] = (uint8_t)std::clamp((sum * 255) / std::max(1, area), 0, 255);
        }
    }
}

bool MysteryBoxEngine::SolveCompletedShuffleStep() {
    const int T = (int)stepLidMaps_.size();
    if (T < 6 || stepTimes_.size() != (size_t)T || stepSlotPres_.size() != (size_t)T) return false;

    // 1. Identify which slots ACTUALLY vacated their position (lid presence dropped < 0.20),
    // and track patch diff for every slot so we can recover hero-occluded moving boxes (e.g. golden Dawnbreaker standing on a slot!).
    std::vector<int> vacatedIds;
    int slotLeaveT[24]{}, slotArriveT[24]{};
    float slotMaxDiff[24]{};
    int presentSlotsAny = 0;
    for (int i = 0; i < 24; i++) {
        float minP = 1.0f;
        float maxP = 0.0f;
        float maxD = 0.0f;
        for (int t = 0; t < T; t++) {
            float p = stepSlotPres_[t][i];
            if (p < minP) minP = p;
            if (p > maxP) maxP = p;
            if (stepSlotDiffFromStart_.size() == (size_t)T) {
                float d = stepSlotDiffFromStart_[t][i];
                if (d > maxD) maxD = d;
            }
        }
        slotMaxDiff[i] = maxD;
        if (maxP >= 0.26f) presentSlotsAny++;
        // A truly vacated box lid starts/ends present (maxP >= 0.26) and empties to near-zero (minP < 0.20)
        if (maxP >= 0.26f && minP < 0.20f) {
            vacatedIds.push_back(i);
            float thr = std::max(0.18f, 0.55f * std::max(stepSlotPres_[0][i], stepSlotPres_[T - 1][i]));
            int lt = 0;
            for (int t = 0; t < T; t++) {
                if (stepSlotPres_[t][i] < thr) { lt = t; break; }
            }
            int at = T - 1;
            for (int t = T - 1; t >= 0; t--) {
                if (stepSlotPres_[t][i] < thr) { at = t; break; }
            }
            slotLeaveT[i] = std::max(0, lt - 1);
            slotArriveT[i] = std::min(T - 1, at + 1);
        }
    }

    // Fallback to luma-diff detection ONLY if golden lids weren't present at all (e.g. flat synthetic test):
    // on a real arena where >= 12 golden lids ARE visible, < 2 vacated lids means a hero ran across static boxes -> ignore!
    bool usedFallbackDiff = false;
    if (vacatedIds.size() < 2 && presentSlotsAny < 12 && stepSlotDiffFromStart_.size() == (size_t)T) {
        vacatedIds.clear();
        usedFallbackDiff = true;
        for (int i = 0; i < 24; i++) {
            int lt = 0;
            bool foundLeave = false;
            for (int t = 0; t < T; t++) {
                if (!foundLeave && stepSlotDiffFromStart_[t][i] > 12.0f) { lt = t; foundLeave = true; }
            }
            if (slotMaxDiff[i] > 14.0f) {
                vacatedIds.push_back(i);
                slotLeaveT[i] = std::max(0, lt - 1);
                slotArriveT[i] = T - 1;
            }
        }
    }

    if (vacatedIds.size() < 2) return false;
    // On a real arena with golden lids visible, every real Valve shuffle moves many boxes (typically 16..20, never 2..4).
    // Reject tiny 2-4 box glitches (e.g. a hero walking over 2 boxes or stray landing frames) so shuffle_step stays exact!
    if (!usedFallbackDiff && vacatedIds.size() < 6) return false;

    // Collect candidate hero-occluded moving slots (non-vacated slots with significant patch change).
    // First, reject any "vacated" slot that stayed present well past step launch (> 0.25s after median launch):
    // all real moving boxes launch synchronously, so a slot disappearing 0.5s late is a hero walking onto a stationary box!
    if (!usedFallbackDiff && vacatedIds.size() >= 6) {
        std::vector<int> ltsAll;
        ltsAll.reserve(vacatedIds.size());
        for (int id : vacatedIds) ltsAll.push_back(slotLeaveT[id]);
        std::nth_element(ltsAll.begin(), ltsAll.begin() + ltsAll.size() / 2, ltsAll.end());
        double medLeaveSec = stepTimes_[ltsAll[ltsAll.size() / 2]];
        vacatedIds.erase(
            std::remove_if(vacatedIds.begin(), vacatedIds.end(), [&](int id) {
                return (stepTimes_[slotLeaveT[id]] - medLeaveSec) > 0.25;
            }),
            vacatedIds.end());
    }
    if (!usedFallbackDiff && vacatedIds.size() < 6) return false;

    // All moving boxes launch & land simultaneously, so the median leaveT/arriveT of cleanly vacated slots
    // gives exact sub-frame timing even when a hero is standing directly on top of an occluded slot!
    std::vector<int> occludedCands;
    std::array<bool, 24> isVac{};
    if (!usedFallbackDiff) {
        std::vector<int> lts, ats;
        lts.reserve(vacatedIds.size());
        ats.reserve(vacatedIds.size());
        for (int id : vacatedIds) {
            isVac[id] = true;
            lts.push_back(slotLeaveT[id]);
            ats.push_back(slotArriveT[id]);
        }
        std::nth_element(lts.begin(), lts.begin() + lts.size() / 2, lts.end());
        std::nth_element(ats.begin(), ats.begin() + ats.size() / 2, ats.end());
        int medLeaveT = lts[lts.size() / 2];
        int medArriveT = ats[ats.size() / 2];

        std::vector<int> nonVac;
        for (int i = 0; i < 24; i++) if (!isVac[i]) nonVac.push_back(i);
        std::sort(nonVac.begin(), nonVac.end(), [&](int a, int b) { return slotMaxDiff[a] > slotMaxDiff[b]; });
        for (int id : nonVac) {
            if (slotMaxDiff[id] >= 10.0f && occludedCands.size() < 4) {
                occludedCands.push_back(id);
                slotLeaveT[id] = medLeaveT;
                slotArriveT[id] = medArriveT;
            }
        }
        // If vacated count is ODD and no slot crossed maxDiff >= 10, still test top 3 non-vacated slots by trajectory!
        if ((vacatedIds.size() & 1) == 1 && occludedCands.empty()) {
            for (int k = 0; k < 3 && k < (int)nonVac.size(); k++) {
                int id = nonVac[k];
                occludedCands.push_back(id);
                slotLeaveT[id] = medLeaveT;
                slotArriveT[id] = medArriveT;
            }
        }
    }

    // 2. Spacetime trajectory scoring over all directed pairs (A -> B) in unionSet = vacated U occludedCands
    std::vector<int> unionIds = vacatedIds;
    for (int id : occludedCands) unionIds.push_back(id);
    std::array<std::array<double, 24>, 24> S24{};
    for (int i = 0; i < 24; i++) S24[i].fill(-1e6);

    std::vector<float> vals;
    vals.reserve((size_t)T);
    const int mw = geom_.mapW, mh = geom_.mapH;
    // Scale start/end timing jitter to ~20ms regardless of 30/60/120/158/240 FPS capture rate!
    const double totalStepDt = std::max(0.20, stepTimes_.back() - stepTimes_.front());
    const int timeJitter = std::clamp((int)std::lround(0.020 * (double)T / totalStepDt), 1, 4);

    for (int a : unionIds) {
        int rA = a / 6, cA = a % 6;
        for (int b : unionIds) {
            if (a == b) continue;
            int rB = b / 6, cB = b % 6;
            double dc = (double)(cB - cA), dr = (double)(rB - rA);
            double gdist = std::hypot(dc, dr);
            double pc = -dr / gdist, pr = dc / gdist;

            // In a true pair swap A <-> B, both boxes launch and land simultaneously!
            // If either endpoint's own leaveT/arriveT was corrupted by a hero standing on the slot
            // (e.g. Dawnbreaker clipping slot 17 -> 35..38 instead of 9..36, or Techies stretching arriveT),
            // also test the other endpoint's clean flight window (leaveB..arriveB and leaveA..arriveA)!
            std::vector<std::pair<int, int>> winCands;
            winCands.reserve(27);
            auto addWindow = [&](int lIdx, int aIdx) {
                int sArr[3] = {
                    std::max(0, lIdx - timeJitter),
                    lIdx,
                    std::min(T - 3, lIdx + timeJitter),
                };
                int eArr[3] = {
                    std::max(3, aIdx - timeJitter),
                    aIdx,
                    std::min(T - 1, aIdx + timeJitter),
                };
                for (int si = 0; si < 3; si++) {
                    if (si > 0 && sArr[si] == sArr[si - 1]) continue;
                    for (int ei = 0; ei < 3; ei++) {
                        if (ei > 0 && eArr[ei] == eArr[ei - 1]) continue;
                        if (eArr[ei] - sArr[si] < 3) continue;
                        std::pair<int, int> prWin{sArr[si], eArr[ei]};
                        if (std::find(winCands.begin(), winCands.end(), prWin) == winCands.end()) {
                            winCands.push_back(prWin);
                        }
                    }
                }
            };
            int leaveIdx = (!usedFallbackDiff && !isVac[a] && isVac[b]) ? slotLeaveT[b] : slotLeaveT[a];
            int arriveIdx = (!usedFallbackDiff && !isVac[b] && isVac[a]) ? slotArriveT[a] : slotArriveT[b];
            addWindow(leaveIdx, arriveIdx);
            if (!usedFallbackDiff &&
                (std::abs(slotLeaveT[a] - slotLeaveT[b]) > 2 * timeJitter ||
                 std::abs(slotArriveT[a] - slotArriveT[b]) > 2 * timeJitter)) {
                if (isVac[b]) addWindow(slotLeaveT[b], slotArriveT[b]);
                if (isVac[a]) addWindow(slotLeaveT[a], slotArriveT[a]);
            }

            double bestSc = -1e6;
            static constexpr double kArcs[5] = {-0.24, -0.12, 0.0, 0.12, 0.24};
            for (double arc : kArcs) {
                for (const auto& [sT, eT] : winCands) {
                    double dtTot = stepTimes_[eT] - stepTimes_[sT];
                    if (dtTot <= 0.05) continue;

                    vals.clear();
                    // Sample up to ~48 evenly spaced frames along [sT+1..eT-1] for blazing <2ms even at 120-240 FPS!
                    int span = eT - sT - 1;
                    int stride = std::max(1, span / 48);
                    for (int t = sT + 1; t < eT; t += stride) {
                        double u = (stepTimes_[t] - stepTimes_[sT]) / dtTot;
                        double bump = arc * 4.0 * u * (1.0 - u);
                        double cf = cA + dc * u + pc * bump;
                        double rf = rA + dr * u + pr * bump;
                        double sx = 0.0, sy = 0.0;
                        GridToWork(cf, rf, sx, sy);
                        int hx = std::clamp((int)std::lround((sx - geom_.roiX0) * 0.5), 0, mw - 1);
                        int hy = std::clamp((int)std::lround((sy - geom_.roiY0) * 0.5), 0, mh - 1);
                        vals.push_back((float)stepLidMaps_[t][(size_t)hy * mw + hx] / 255.0f);
                    }
                    if (vals.size() < 3) continue;
                    double meanV = 0.0;
                    for (float v : vals) meanV += v;
                    meanV /= (double)vals.size();
                    size_t q20 = vals.size() / 5;
                    std::nth_element(vals.begin(), vals.begin() + q20, vals.end());
                    double sc = 0.40 * meanV + 0.60 * (double)vals[q20];
                    if (sc > bestSc) bestSc = sc;
                }
            }
            S24[a][b] = bestSc;
        }
    }

    // 3. Solve minimum-cost Hungarian assignment (preferring disjoint 2-cycles, recovering hero-occluded moving slots!)
    struct MatchResult {
        std::vector<int> ids;
        std::vector<int> assign;
        bool allPairs = false;
        double minSym = -1e6;
        double sumSc = -1e6;
    };
    auto solveForSet = [&](const std::vector<int>& ids) -> MatchResult {
        MatchResult res;
        res.ids = ids;
        const int n = (int)ids.size();
        std::vector<double> costMat((size_t)n * n, 1e6);
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < n; j++) {
                if (i != j) costMat[(size_t)i * n + j] = -S24[ids[i]][ids[j]];
            }
        }
        res.assign = SolveHungarian(costMat, n);
        auto checkPairs = [&](const std::vector<int>& asg) {
            for (int i = 0; i < n; i++) {
                if (asg[asg[i]] != i || asg[i] == i) return false;
            }
            return true;
        };
        res.allPairs = checkPairs(res.assign);
        if (!res.allPairs && (n & 1) == 0) {
            std::vector<double> symCost((size_t)n * n, 1e6);
            for (int i = 0; i < n; i++) {
                for (int j = 0; j < n; j++) {
                    if (i != j) symCost[(size_t)i * n + j] = -(S24[ids[i]][ids[j]] + S24[ids[j]][ids[i]]);
                }
            }
            auto symAssign = SolveHungarian(symCost, n);
            if (checkPairs(symAssign)) {
                res.assign = std::move(symAssign);
                res.allPairs = true;
            } else {
                // Hungarian on a symmetric matrix can return a 4-cycle or two 3-cycles instead of disjoint 2-cycles.
                // Extract all vertices not already in clean 2-cycles and run exact Maximum-Weight Perfect Matching (bitmask DP)!
                std::vector<int> bad;
                for (int i = 0; i < n; i++) {
                    if (symAssign[symAssign[i]] != i || symAssign[i] == i) bad.push_back(i);
                }
                const int k = (int)bad.size();
                if (k >= 2 && (k & 1) == 0 && k <= 16) {
                    const int full = (1 << k) - 1;
                    std::vector<double> dp((size_t)1 << k, -1e18);
                    std::vector<int> choice((size_t)1 << k, -1);
                    dp[0] = 0.0;
                    for (int mask = 1; mask <= full; mask++) {
                        // Popcount parity: only even masks have perfect matchings
                        int pc = 0;
                        for (int b = mask; b; b &= b - 1) pc++;
                        if (pc & 1) continue;
                        int first = 0;
                        while (((mask >> first) & 1) == 0) first++;
                        int remMask = mask ^ (1 << first);
                        for (int j = first + 1; j < k; j++) {
                            if (((remMask >> j) & 1) == 0) continue;
                            int prev = remMask ^ (1 << j);
                            double w = S24[ids[bad[first]]][ids[bad[j]]] + S24[ids[bad[j]]][ids[bad[first]]];
                            double cand = dp[prev] + w;
                            if (cand > dp[mask]) {
                                dp[mask] = cand;
                                choice[mask] = j;
                            }
                        }
                    }
                    if (dp[full] > -1e17) {
                        int mask = full;
                        while (mask > 0) {
                            int first = 0;
                            while (((mask >> first) & 1) == 0) first++;
                            int j = choice[mask];
                            if (j < 0) break;
                            symAssign[bad[first]] = bad[j];
                            symAssign[bad[j]] = bad[first];
                            mask ^= (1 << first) | (1 << j);
                        }
                        if (checkPairs(symAssign)) {
                            res.assign = std::move(symAssign);
                            res.allPairs = true;
                        }
                    }
                }
            }
        }
        res.sumSc = 0.0;
        res.minSym = 1e6;
        for (int i = 0; i < n; i++) {
            int j = res.assign[i];
            double s1 = S24[ids[i]][ids[j]];
            double s2 = S24[ids[j]][ids[i]];
            res.sumSc += s1;
            res.minSym = std::min(res.minSym, s1 + s2);
        }
        return res;
    };

    MatchResult bestRes;
    if ((vacatedIds.size() & 1) == 1 && !occludedCands.empty()) {
        // Odd number of vacated slots -> a hero is standing on a moving box!
        // Evaluate adding each occluded candidate and pick the one giving the cleanest 2-cycle trajectory match.
        double bestObj = -1e18;
        for (int cand : occludedCands) {
            std::vector<int> trial = vacatedIds;
            trial.push_back(cand);
            std::sort(trial.begin(), trial.end());
            auto r = solveForSet(trial);
            double obj = (r.allPairs ? 100.0 : 0.0) + r.sumSc + 2.0 * r.minSym;
            if (obj > bestObj) { bestObj = obj; bestRes = std::move(r); }
        }
    } else {
        bestRes = solveForSet(vacatedIds);
        // If 1 hero occluded a stationary box (false vacate) while another hero occluded a moving box (occludedCand),
        // test 1-for-1 replacement of any weak-pair endpoint with an occluded candidate!
        if ((!bestRes.allPairs || bestRes.minSym < 0.35) && !occludedCands.empty()) {
            std::vector<int> weakSlots;
            const int bn = (int)bestRes.ids.size();
            for (int i = 0; i < bn; i++) {
                int j = bestRes.assign[i];
                double sym = S24[bestRes.ids[i]][bestRes.ids[j]] + S24[bestRes.ids[j]][bestRes.ids[i]];
                if (!bestRes.allPairs || sym < 0.35) weakSlots.push_back(bestRes.ids[i]);
            }
            if (weakSlots.size() <= 8) {
                double bestRepMin = bestRes.minSym;
                double bestRepSum = bestRes.sumSc;
                for (int wSlot : weakSlots) {
                    for (int cand : occludedCands) {
                        std::vector<int> trial;
                        trial.reserve(vacatedIds.size());
                        for (int id : vacatedIds) if (id != wSlot) trial.push_back(id);
                        trial.push_back(cand);
                        std::sort(trial.begin(), trial.end());
                        auto r = solveForSet(trial);
                        if (r.allPairs && (r.minSym > bestRepMin + 0.15 ||
                                           (r.minSym > bestRepMin + 0.05 && r.sumSc > bestRepSum + 0.20))) {
                            bestRepMin = r.minSym;
                            bestRepSum = r.sumSc;
                            bestRes = std::move(r);
                        }
                    }
                }
            }
        }
        // If 2 heroes simultaneously occluded 2 moving boxes (leaving an even vacated count with orphaned partners),
        // test adding pairs of occluded candidates whenever the base matching still has a weak/broken pair.
        if ((!bestRes.allPairs || bestRes.minSym < 0.30) && occludedCands.size() >= 2) {
            double bestPairMin = bestRes.minSym;
            for (size_t a = 0; a < occludedCands.size(); a++) {
                for (size_t b = a + 1; b < occludedCands.size(); b++) {
                    std::vector<int> trial = vacatedIds;
                    trial.push_back(occludedCands[a]);
                    trial.push_back(occludedCands[b]);
                    std::sort(trial.begin(), trial.end());
                    auto r = solveForSet(trial);
                    if (r.allPairs && r.minSym > bestPairMin + 0.15) {
                        bestPairMin = r.minSym;
                        bestRes = std::move(r);
                    }
                }
            }
        }
    }

    const auto& movingIds = bestRes.ids;
    const auto& assign = bestRes.assign;
    const bool allPairs = bestRes.allPairs;
    const int m = (int)movingIds.size();

    int perm[24];
    for (int i = 0; i < 24; i++) perm[i] = i;
    for (int i = 0; i < m; i++) perm[movingIds[i]] = movingIds[assign[i]];

    auto nextCells = state_.cells;
    for (int s = 0; s < 24; s++) {
        int dst = perm[s];
        nextCells[dst].reward = state_.cells[s].reward;
        nextCells[dst].opened = state_.cells[s].opened;
        float c = state_.cells[s].confidence;
        if (!allPairs && perm[dst] != s) c *= 0.72f;
        nextCells[dst].confidence = c;
    }
    state_.cells = nextCells;
    state_.shuffle_step++;
    state_.last_step_dur = stepTimes_.back() - stepTimes_.front();
    state_.last_step_maps = T;
    state_.last_step_moving = m;
    state_.last_step_all_pairs = allPairs;
    RefreshCounts();
    return true;
}

void MysteryBoxEngine::UpdateOpenedBoxes(const RgbaImage& work) {
    // Check if each box lid is still standing at its grid center (opened boxes shatter & vanish!).
    // Self-heals if a box was temporarily covered by the "GO!"/"НАЧАЛИ!" banner or a walking hero!
    for (int i = 0; i < 24; i++) {
        int cx = (int)std::lround(geom_.lidX[i]);
        int cy = (int)std::lround(geom_.lidY[i]);
        int rx = std::max(5, (int)std::lround(12.0f * geom_.scale[i]));
        int ry = std::max(4, (int)std::lround(9.0f * geom_.scale[i]));
        int warm = 0, tot = 0;
        for (int y = std::max(0, cy - ry); y <= std::min(work.h - 1, cy + ry); y += 2) {
            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
            for (int x = std::max(0, cx - rx); x <= std::min(work.w - 1, cx + rx); x += 2) {
                uint8_t b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                if (r > 95 && g > 80 && (int)r - (int)b > 16 && (int)g - (int)b > 8 && (int)r - (int)g < 48) warm++;
                tot++;
            }
        }
        float frac = tot > 0 ? (float)warm / (float)tot : 1.0f;
        if (!state_.cells[i].opened) {
            if (frac < 0.14f) {
                openMissStreak_[i]++;
                openSeenStreak_[i] = 0;
                if (openMissStreak_[i] >= 6) {
                    state_.cells[i].opened = true;
                }
            } else {
                openMissStreak_[i] = 0;
            }
        } else {
            if (frac >= 0.25f) {
                openSeenStreak_[i]++;
                if (openSeenStreak_[i] >= 3) {
                    state_.cells[i].opened = false;
                    openMissStreak_[i] = 0;
                    openSeenStreak_[i] = 0;
                }
            } else {
                openSeenStreak_[i] = 0;
            }
        }
    }
    RefreshCounts();
}

bool MysteryBoxEngine::IsFinished() const {
    // Before the first frame is processed, the engine has not started yet and must not abort MysteryBoxRunner!
    if (frameCount_ == 0) return false;
    if (!state_.active) return true;
    // Safety cap: full Mystery Shuffle round (intro wait + 6s reveal + 7 shuffles + opening) -> stop after 90s max
    if (startSec_ > 0.0 && state_.updated_sec - startSec_ > 90.0) return true;
    return false;
}

bool MysteryBoxEngine::ProcessFrame(const RgbaImage& bgra, double timestampSec) {
    if (bgra.empty() || bgra.w < 320 || bgra.h < 200) return false;

    // Normalize working height to ~536px if huge (e.g. 1440p) for blazing <0.25ms/frame processing!
    RgbaImage workOwned;
    const RgbaImage* workPtr = &bgra;
    if (bgra.h > 640) {
        int nh = 536;
        int nw = std::max(320, ((int)std::lround((double)bgra.w * nh / bgra.h)) & ~1);
        workOwned = ResizeBgra(bgra, nw, nh);
        workPtr = &workOwned;
    }
    const RgbaImage& work = *workPtr;
    if (!geomInit_ || geom_.workW != work.w || geom_.workH != work.h) {
        if (geomInit_) {
            // Window dimensions changed mid-session: drop mismatched-size tracking buffers to prevent OOB indexing.
            stepLidMaps_.clear();
            stepTimes_.clear();
            stepSlotPres_.clear();
            stepSlotDiffFromStart_.clear();
            preRoll_.clear();
            inStepMotion_ = false;
            smallLumaHist_.clear();
            motWindow_.clear();
            bgLumaHalf_.clear();
            bgInit_ = false;
            geomSnappedReveal_ = false;
            geomSnappedBoxes_ = false;
            revealSamples_.clear();
        }
        InitGeometry(work.w, work.h);
    }

    bool changed = false;
    if (!state_.active) {
        state_.active = true;
        state_.phase = MysteryPhase::WaitingReveal;
        startSec_ = timestampSec;
        phaseEnterSec_ = timestampSec;
        changed = true;
    }
    double dtPrev = (lastFrameSec_ > 0.0) ? (timestampSec - lastFrameSec_) : (1.0 / 60.0);
    state_.updated_sec = timestampSec;
    frameCount_++;

    // Compute FPS-independent arena motion energy at 0.25x stride using a fixed ~50ms lookback!
    // Comparing frames ~50ms apart produces the EXACT same energy at 30, 60, 120, 158, and 240 FPS
    // (never dividing 6ms TAA/particle noise by 0.378 and falsely triggering reveal-end or fake shuffle steps!).
    const int sw = std::max(1, (geom_.roiX1 - geom_.roiX0) / 4);
    const int sh = std::max(1, (geom_.roiY1 - geom_.roiY0) / 4);
    const size_t smallSz = (size_t)sw * sh;
    std::vector<uint8_t> curSmall(smallSz);
    for (int y = 0; y < sh; y++) {
        const uint8_t* rp = work.bgra.data() + (size_t)(geom_.roiY0 + y * 4) * work.w * 4;
        uint8_t* drow = curSmall.data() + (size_t)y * sw;
        for (int x = 0; x < sw; x++) {
            drow[x] = BgraLuma(rp + (size_t)(geom_.roiX0 + x * 4) * 4);
        }
    }

    bool isDuplicateFrame = false;
    if (!smallLumaHist_.empty() && smallLumaHist_.back().data.size() == smallSz) {
        int sumImmediate = 0;
        const auto& prev = smallLumaHist_.back().data;
        for (size_t k = 0; k < smallSz; k++) sumImmediate += std::abs((int)curSmall[k] - (int)prev[k]);
        float immDiff = (float)sumImmediate / (float)smallSz;
        isDuplicateFrame = (immDiff < 0.08f) && (dtPrev < 0.040);
    }

    if (!isDuplicateFrame) {
        float mot50 = 0.0f;
        bool haveRef50 = false;
        for (int i = (int)smallLumaHist_.size() - 1; i >= 0; i--) {
            if (smallLumaHist_[i].data.size() != smallSz) continue;
            double dt50 = timestampSec - smallLumaHist_[i].ts;
            if (dt50 >= 0.042) {
                int sumD = 0;
                const auto& ref = smallLumaHist_[i].data;
                // Noise-gate small per-pixel jitter (<= 8 luma) so ±2..4 TAA/codec/dither noise
                // contributes ZERO floor at 158-240 FPS while moving boxes (delta 30..140) register full strength!
                for (size_t k = 0; k < smallSz; k++) {
                    int d = std::abs((int)curSmall[k] - (int)ref[k]);
                    if (d > 8) sumD += d;
                }
                double normDt = std::clamp(dt50, 0.035, 0.120);
                mot50 = ((float)sumD / (float)smallSz) * (float)(0.050 / normDt);
                haveRef50 = true;
                break;
            }
        }
        if (haveRef50) {
            motWindow_.push_back({timestampSec, mot50});
            while (motWindow_.size() > 1 && (timestampSec - motWindow_.front().ts) > 0.045) {
                motWindow_.erase(motWindow_.begin());
            }
        }
        smallLumaHist_.push_back({timestampSec, std::move(curSmall)});
        while (smallLumaHist_.size() > 2 && (timestampSec - smallLumaHist_.front().ts) > 0.140) {
            smallLumaHist_.erase(smallLumaHist_.begin());
        }
        lastFrameSec_ = timestampSec;
    }
    float smoothMot50 = 0.0f;
    for (const auto& ms : motWindow_) smoothMot50 += ms.mot50;
    if (!motWindow_.empty()) smoothMot50 /= (float)motWindow_.size();

    auto extractSlotPatch = [&](int idx, SlotLumaPatch& dst) {
        int cx = (int)std::lround(geom_.lidX[idx]);
        int cy = (int)std::lround(geom_.lidY[idx]);
        dst.valid = true;
        int k = 0;
        for (int dy = -10; dy < 10; dy++) {
            int y = std::clamp(cy + dy, 0, work.h - 1);
            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
            for (int dx = -12; dx < 12; dx++) {
                int x = std::clamp(cx + dx, 0, work.w - 1);
                dst.data[k++] = BgraLuma(rp + (size_t)x * 4);
            }
        }
    };

    const int presentLids = CountPresentLids(work);

    // --- Phase 1: WaitingReveal -> detect when the 24 rewards appear on the 6x4 tiles ---
    if (state_.phase == MysteryPhase::WaitingReveal) {
        int brightGoldCells = 0, heartCells = 0;
        CountRevealRewards(work, brightGoldCells, heartCells);
        // Require settled camera (smoothMot50 < 5.5) so we don't enter Revealing mid-camera-pan!
        if (brightGoldCells >= 8 && heartCells >= 1 && presentLids <= 10 && smoothMot50 < 5.5f) {
            geomSnappedReveal_ = true;
            state_.phase = MysteryPhase::Revealing;
            phaseEnterSec_ = timestampSec;
            revealSamples_.clear();
            lastRevealSampleSec_ = -100.0;
            lastBgUpdateSec_ = -100.0;
            changed = true;
        }
    }

    // --- Phase 2: Revealing (6s) -> sample per-frame 24 reward scores, watch for physical box drop ---
    if (state_.phase == MysteryPhase::Revealing) {
        double revElapsed = timestampSec - phaseEnterSec_;
        int rewGold = 0, rewHeart = 0;
        CountRevealRewards(work, rewGold, rewHeart);
        // Never exit Revealing prematurely from 158-FPS particle/hero noise while rewards are still floating:
        // require physical lid appearance (presentLids >= 14) OR rewards vanishing under falling boxes (rewGold <= 3 && mot50 > 5.0)!
        bool dropStarted = (revElapsed >= 3.0 && (presentLids >= 14 || (rewGold <= 3 && smoothMot50 > 5.0f))) ||
                           (revElapsed >= 8.5);
        if (!dropStarted) {
            // Build clean dark arena-floor background BEFORE boxes even drop (~15 Hz)!
            if (timestampSec - lastBgUpdateSec_ >= 0.065 && smoothMot50 < 6.0f) {
                lastBgUpdateSec_ = timestampSec;
                UpdateShuffleBackground(work);
            }
            // Sample per-frame reward color features at ~12 Hz only while rewards are cleanly visible & camera still
            if ((rewGold >= 7 && smoothMot50 < 5.5f) || revealSamples_.size() < 3) {
                if (timestampSec - lastRevealSampleSec_ >= 0.080 || revealSamples_.size() < 3) {
                    lastRevealSampleSec_ = timestampSec;
                    RevealSample smp;
                    smp.ts = timestampSec;
                    for (int i = 0; i < 24; i++) {
                        int cx = (int)std::lround(geom_.rewX[i]);
                        int cy = (int)std::lround(geom_.rewY[i]);
                        int rx = std::max(10, (int)std::lround(22.0f * geom_.scale[i]));
                        int ry = std::max(10, (int)std::lround(24.0f * geom_.scale[i]));
                        int x0 = std::clamp(cx - rx, 0, work.w), x1 = std::clamp(cx + rx, 0, work.w);
                        int y0 = std::clamp(cy - ry, 0, work.h), y1 = std::clamp(cy + ry, 0, work.h);
                        float sc2 = std::max(0.25f, geom_.scale[i] * geom_.scale[i]);
                        int hCnt = 0, gCnt = 0, tCnt = 0;
                        for (int y = y0; y < y1; y++) {
                            const uint8_t* rp = work.bgra.data() + (size_t)y * work.w * 4;
                            for (int x = x0; x < x1; x++) {
                                int b = rp[x * 4 + 0], g = rp[x * 4 + 1], r = rp[x * 4 + 2];
                                if (r > 150 && r - g > 70 && g < 110) hCnt++;
                                if (r > 180 && g > 150 && r - b > 80 && g - b > 60) gCnt++;
                                if (b > 85 && b - r > 22 && g >= r + 4 && b >= g) tCnt++;
                            }
                        }
                        smp.heart[i] = (float)hCnt / sc2;
                        smp.gold[i] = (float)gCnt / sc2;
                        smp.tome[i] = (float)tCnt / sc2;
                    }
                    if (revealSamples_.size() >= 64) revealSamples_.erase(revealSamples_.begin());
                    revealSamples_.push_back(smp);
                    if (revealSamples_.size() == 16 || revealSamples_.size() == 32) {
                        ClassifyInitialRewards();
                        changed = true;
                    }
                }
            }
        } else {
            ClassifyInitialRewards();
            state_.phase = MysteryPhase::WaitingBoxes;
            phaseEnterSec_ = timestampSec;
            quietSinceSec_ = -1.0;
            changed = true;
        }
    }

    // --- Phase 3: WaitingBoxes (~0.95s box drop animation) -> wait until all 24 boxes land and settle still ---
    else if (state_.phase == MysteryPhase::WaitingBoxes) {
        if (presentLids >= 18 && smoothMot50 < 2.4f) {
            if (quietSinceSec_ < 0.0) quietSinceSec_ = timestampSec;
        } else {
            quietSinceSec_ = -1.0;
        }
        double quietDur = (quietSinceSec_ >= 0.0) ? (timestampSec - quietSinceSec_) : 0.0;
        double waitElapsed = timestampSec - phaseEnterSec_;
        if ((presentLids >= 18 && ((quietDur >= 0.10 && waitElapsed >= 0.35) || waitElapsed >= 1.80)) ||
            waitElapsed >= 3.50) {
            if (!geomSnappedBoxes_) {
                SnapGeometryShift(work, false);
                geomSnappedBoxes_ = true;
            }
            UpdateShuffleBackground(work);
            state_.phase = MysteryPhase::Shuffling;
            phaseEnterSec_ = timestampSec;
            inStepMotion_ = false;
            baselineLids_ = std::clamp(presentLids, 20, 24);
            stepQuietSinceSec_ = -1.0;
            stepQuietCount_ = 0;
            settledSinceSec_ = timestampSec;
            preRoll_.clear();
            lastLidSampleSec_ = -100.0;
            for (int i = 0; i < 24; i++) extractSlotPatch(i, stepStartPatches_[i]);
            changed = true;
        }
    }

    // --- Phase 4: Shuffling (7 steps: 3 slow ~1.1-1.3s + 4 fast ~0.35s) ---
    else if (state_.phase == MysteryPhase::Shuffling) {
        if (!isDuplicateFrame && timestampSec - lastBgUpdateSec_ >= 0.016) {
            lastBgUpdateSec_ = timestampSec;
            UpdateShuffleBackground(work);
        }

        auto sampleLidSnapshot = [&](std::vector<uint8_t>& lm, std::array<float, 24>& pres, std::array<float, 24>& diffs) {
            ComputeLidMapHalf(work, lm);
            const int mw = geom_.mapW, mh = geom_.mapH;
            for (int i = 0; i < 24; i++) {
                int hx = std::clamp((int)std::lround((geom_.lidX[i] - geom_.roiX0) * 0.5), 0, mw - 1);
                int hy = std::clamp((int)std::lround((geom_.lidY[i] - geom_.roiY0) * 0.5), 0, mh - 1);
                pres[i] = (float)lm[(size_t)hy * mw + hx] / 255.0f;

                SlotLumaPatch curP;
                extractSlotPatch(i, curP);
                int sumD = 0;
                for (size_t k = 0; k < curP.data.size(); k++) {
                    sumD += std::abs((int)curP.data[k] - (int)stepStartPatches_[i].data[k]);
                }
                diffs[i] = (float)sumD / (float)curP.data.size();
            }
        };

        // Trigger step start on EITHER physical lid departure (<= baseline - 4) OR strong noise-gated 50ms motion (> 3.0)!
        // Step can ONLY end once boxes physically land back on their slots (>= baseline - 2, e.g. >= 22/24!)
        // AND noise-gated 50ms motion settles (< 2.4), preventing early split while long-distance pairs are still flying!
        const int startLidThr = std::max(16, baselineLids_ - 4);
        const int settledLidThr = std::max(19, baselineLids_ - 2);
        const bool stepStartSignal = (presentLids <= startLidThr) || (smoothMot50 > 3.0f);
        const bool stepSettledNow = (presentLids >= settledLidThr) && (smoothMot50 < 2.4f);

        if (!inStepMotion_) {
            if (stepStartSignal) {
                inStepMotion_ = true;
                stepStartSec_ = timestampSec;
                stepQuietSinceSec_ = -1.0;
                stepQuietCount_ = 0;
                stepTimes_.clear();
                stepSlotPres_.clear();
                stepSlotDiffFromStart_.clear();
                stepLidMaps_.clear();
                // Prepend recent ~80ms pre-roll frames so the very first launch frames (t=0ms) are never missed!
                for (auto& pr : preRoll_) {
                    if (timestampSec - pr.ts <= 0.090) {
                        if (stepTimes_.empty()) stepStartSec_ = pr.ts;
                        stepTimes_.push_back(pr.ts);
                        stepLidMaps_.push_back(std::move(pr.lidMap));
                        stepSlotPres_.push_back(pr.pres);
                        stepSlotDiffFromStart_.push_back(pr.diff);
                    }
                }
                preRoll_.clear();
            } else {
                if (presentLids > baselineLids_ && presentLids <= 24) baselineLids_ = presentLids;
                // Keep fresh settled baseline patches and a ~100ms pre-roll ring (at <= 60 Hz) ready for launch!
                for (int i = 0; i < 24; i++) extractSlotPatch(i, stepStartPatches_[i]);
                if (!isDuplicateFrame && (timestampSec - lastLidSampleSec_) >= 0.015) {
                    lastLidSampleSec_ = timestampSec;
                    PreRollEntry pe;
                    pe.ts = timestampSec;
                    sampleLidSnapshot(pe.lidMap, pe.pres, pe.diff);
                    preRoll_.push_back(std::move(pe));
                    while (preRoll_.size() > 8 || (!preRoll_.empty() && (timestampSec - preRoll_.front().ts) > 0.110)) {
                        preRoll_.erase(preRoll_.begin());
                    }
                }
                if (state_.shuffle_step >= state_.total_shuffles &&
                    settledSinceSec_ > 0.0 && (timestampSec - settledSinceSec_) >= 0.40) {
                    state_.phase = MysteryPhase::Ready;
                    state_.shuffle_done = true;
                    phaseEnterSec_ = timestampSec;
                    changed = true;
                } else if (state_.shuffle_step >= 1 &&
                           settledSinceSec_ > 0.0 && (timestampSec - settledSinceSec_) >= 2.8) {
                    // Fallback completion if total_shuffles ever changes in a future Valve patch!
                    state_.phase = MysteryPhase::Ready;
                    state_.shuffle_done = true;
                    phaseEnterSec_ = timestampSec;
                    changed = true;
                }
            }
        }

        if (inStepMotion_) {
            // Capture unique frames capped at <= 120 Hz, up to 360 maps (= 3.0s @ 120 FPS, never overflows on 165-240Hz!)
            if (!isDuplicateFrame && stepLidMaps_.size() < 360 &&
                (stepTimes_.empty() || (timestampSec - stepTimes_.back()) >= 0.0075)) {
                std::vector<uint8_t> lm;
                std::array<float, 24> pres{};
                std::array<float, 24> diffs{};
                sampleLidSnapshot(lm, pres, diffs);
                stepLidMaps_.push_back(std::move(lm));
                stepTimes_.push_back(timestampSec);
                stepSlotPres_.push_back(pres);
                stepSlotDiffFromStart_.push_back(diffs);
            }

            if (stepSettledNow) {
                if (stepQuietSinceSec_ < 0.0) stepQuietSinceSec_ = timestampSec;
                if (!isDuplicateFrame) stepQuietCount_++;
            } else {
                stepQuietSinceSec_ = -1.0;
                stepQuietCount_ = 0;
            }

            double stepDur = timestampSec - stepStartSec_;
            double stepQuietDur = (stepQuietSinceSec_ >= 0.0) ? (timestampSec - stepQuietSinceSec_) : 0.0;

            // Step finishes once boxes land (>= 21/24 lids) AND stay settled for >= 70 ms (or safety cap 2.6s)
            if ((stepQuietDur >= 0.070 && stepQuietCount_ >= 3) || stepDur >= 2.60) {
                if (stepDur >= 0.22 && stepLidMaps_.size() >= 6) {
                    for (int i = 0; i < 24; i++) extractSlotPatch(i, stepEndPatches_[i]);
                    if (SolveCompletedShuffleStep()) {
                        settledSinceSec_ = timestampSec;
                        for (int i = 0; i < 24; i++) stepStartPatches_[i] = stepEndPatches_[i];
                        if (state_.shuffle_step >= state_.total_shuffles) {
                            state_.phase = MysteryPhase::Ready;
                            state_.shuffle_done = true;
                            phaseEnterSec_ = timestampSec;
                        }
                        changed = true;
                    }
                }
                inStepMotion_ = false;
                stepQuietSinceSec_ = -1.0;
                stepQuietCount_ = 0;
                preRoll_.clear();
            }
        }
    }

    // --- Phase 5: Ready (Opening phase -> mark opened boxes in real time!) ---
    else if (state_.phase == MysteryPhase::Ready) {
        if (timestampSec - lastOpenCheckSec_ >= 0.18) {
            lastOpenCheckSec_ = timestampSec;
            auto prevCells = state_.cells;
            UpdateOpenedBoxes(work);
            for (int i = 0; i < 24; i++) {
                if (prevCells[i].opened != state_.cells[i].opened) {
                    changed = true;
                    break;
                }
            }
        }
    }

    return changed;
}

// --- MysteryBoxRunner ---

MysteryBoxRunner::~MysteryBoxRunner() {
    Stop();
}

void MysteryBoxRunner::Start() {
    running_.store(true, std::memory_order_release);
}

void MysteryBoxRunner::Stop() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(wakeMu_);
        running_.store(false, std::memory_order_release);
        active_burst_.store(false, std::memory_order_release);
        toJoin = std::move(worker_);
    }
    wakeCv_.notify_all();
    if (toJoin.joinable()) toJoin.join();
}

void MysteryBoxRunner::SetEnabled(bool enabled) {
    enabled_.store(enabled, std::memory_order_release);
    if (!enabled) {
        ForceClear();
    }
}

void MysteryBoxRunner::ForceClear() {
    bool wasBurst = active_burst_.exchange(false, std::memory_order_acq_rel);
    if (wasBurst) wakeCv_.notify_all();
    bool wasActive = false;
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        wasActive = state_.active || state_.phase != MysteryPhase::Idle;
    }
    if (wasBurst || wasActive) {
        MysteryBoxState empty;
        PublishState(empty);
    }
}

MysteryBoxState MysteryBoxRunner::GetState() const {
    std::lock_guard<std::mutex> lk(stateMu_);
    return state_;
}

void MysteryBoxRunner::PublishState(const MysteryBoxState& st) {
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        state_ = st;
    }
    if (on_state_changed) on_state_changed(st);
}

void MysteryBoxRunner::TriggerIfDetected() {
    if (!enabled_.load(std::memory_order_acquire)) return;
    last_trigger_sec_.store(MonotonicSec(), std::memory_order_release);

    std::lock_guard<std::mutex> lk(wakeMu_);
    if (!running_.load(std::memory_order_acquire)) return;
    if (active_burst_.exchange(true, std::memory_order_acq_rel)) return;
    if (!worker_.joinable()) {
        worker_ = std::thread(&MysteryBoxRunner::WorkerLoop, this);
    }
    wakeCv_.notify_all();
}

void MysteryBoxRunner::WorkerLoop() {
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

        LogInfo("MysteryBoxRunner: entering 120 FPS tracking burst");
        MysteryBoxEngine engine;
        BurstBgraCapturer cap;
        RgbaImage frame;
        int capSrcW = 0, capSrcH = 0;
        bool capReady = false;
        bool backendLogged = false;
        double nextTick = MonotonicSec();
        double shuffleStartSec = 0.0;
        int shuffleFrames = 0;
        int loggedStep = 0;
        MysteryPhase loggedPhase = MysteryPhase::Idle;

        while (running_.load(std::memory_order_acquire) &&
               enabled_.load(std::memory_order_acquire) &&
               active_burst_.load(std::memory_order_acquire)) {
            double now = MonotonicSec();
            // Exit burst once LiveWatchLoop stops seeing Mystery Box for > 6s (after Ready) or > 14s while active
            double sinceTrigger = now - last_trigger_sec_.load(std::memory_order_acquire);
            auto stCur = engine.GetState();
            double staleLimit = (stCur.phase == MysteryPhase::Ready) ? 6.0 : 14.0;
            if ((stCur.active && engine.IsFinished()) || sinceTrigger > staleLimit) {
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
            const bool needHighRate = (stCur.phase != MysteryPhase::Ready);
            if (!capReady || sw != capSrcW || sh != capSrcH) {
                int dh = std::min(sh, 536);
                int dw = std::max(320, ((int)std::lround((double)sw * dh / sh)) & ~1);
                capReady = cap.Init(win.client_rect, dw, dh, needHighRate);
                capSrcW = sw;
                capSrcH = sh;
                backendLogged = false;
                if (!capReady) {
                    sleepSec(0.10);
                    continue;
                }
            } else {
                cap.SetHighRate(needHighRate);
            }
            if (!backendLogged) {
                backendLogged = true;
                LogInfo(std::string("MysteryBoxRunner: capture backend=") + cap.BackendName() +
                        " (" + std::to_string(sw) + "x" + std::to_string(sh) + ")");
            }

            double fts = 0.0;
            bool gotFrame = false;
            if (needHighRate) {
                // Event-driven capture up to 120 FPS (wakes instantly on every newly presented Dota 2 frame!)
                gotFrame = cap.GrabNew(win.client_rect, frame, fts, 10);
            } else {
                double waitS = nextTick - MonotonicSec();
                if (waitS > 0.0005) sleepSec(std::min(waitS, 0.05));
                fts = MonotonicSec();
                gotFrame = cap.Grab(win.client_rect, frame);
                nextTick = fts + (1.0 / 15.0);
            }

            if (gotFrame) {
                if (stCur.phase == MysteryPhase::Shuffling) shuffleFrames++;
                if (engine.ProcessFrame(frame, fts)) {
                    auto nextSt = engine.GetState();
                    if (nextSt.shuffle_step > loggedStep) {
                        loggedStep = nextSt.shuffle_step;
                        char buf[160];
                        snprintf(buf, sizeof(buf),
                                 "MysteryBoxRunner: step %d/%d solved (dur=%.2fs, maps=%d, moving=%d, all_pairs=%d)",
                                 nextSt.shuffle_step, nextSt.total_shuffles,
                                 nextSt.last_step_dur, nextSt.last_step_maps,
                                 nextSt.last_step_moving, nextSt.last_step_all_pairs ? 1 : 0);
                        LogInfo(buf);
                    }
                    if (nextSt.phase != loggedPhase) {
                        if (nextSt.phase == MysteryPhase::Shuffling) {
                            shuffleStartSec = fts;
                            shuffleFrames = 0;
                        }
                        std::string extra;
                        if (nextSt.phase == MysteryPhase::Ready && shuffleStartSec > 0.0 && fts > shuffleStartSec) {
                            int avgFps = (int)std::lround((double)shuffleFrames / (fts - shuffleStartSec));
                            extra = ", avg_shuffle_fps=" + std::to_string(avgFps);
                        }
                        loggedPhase = nextSt.phase;
                        LogInfo(std::string("MysteryBoxRunner: phase -> ") + MysteryPhaseCode(nextSt.phase) +
                                " (step=" + std::to_string(nextSt.shuffle_step) +
                                ", map=" + (nextSt.map_ready ? "1" : "0") + extra + ")");
                    }
                    PublishState(nextSt);
                }
            } else if (!needHighRate) {
                sleepSec(0.02);
            }
        }

        cap.Reset();
        active_burst_.store(false, std::memory_order_release);
        MysteryBoxState cleared;
        PublishState(cleared);
        LogInfo("MysteryBoxRunner: burst finished, returning to idle (0% CPU)");
    }

    if (timer) CloseHandle(timer);
}

}  // namespace dh
