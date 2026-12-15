#pragma once

#include "common.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace dh {

enum class SideshowKind : uint8_t {
    None = 0,
    HeroCannonball = 1,
    RollingGlobe = 2,
    UnicycleDerby = 3,
    BalanceAct = 4,
    BigTopBrawl = 5,
};

enum class CannonTargetKind : uint8_t {
    Golden = 1,
    Tome = 2,
    Life = 3,
    Red = 4,
};

struct CannonTarget {
    int id = 0;
    CannonTargetKind kind = CannonTargetKind::Golden;
    float norm_x = 0.0f;       // Current position [0..1] in Dota client window
    float norm_y = 0.0f;
    float vx = 0.0f;           // World-relative screen velocity (norm units / sec)
    float vy = 0.0f;
    float lead_x = 0.0f;       // Predicted landing point after ballistic flight_sec
    float lead_y = 0.0f;
    float flight_sec = 1.05f;
    bool red_hazard = false;   // True if a predicted Red Duck enters blast radius
    bool safe_offset = false;  // True if lead point was shifted away from a Red Duck
    int value = 250;           // Priority/gold score
    int track_age = 0;         // Consecutive frames tracked
};

struct GlobeBomb {
    float norm_x = 0.0f;
    float norm_y = 0.0f;
    float rx = 0.0f;           // Normalized ellipse semi-axis X (fraction of window W)
    float ry = 0.0f;           // Normalized ellipse semi-axis Y (fraction of window H)
    float fill = 0.0f;         // Inner ring fill progress [0..1]
    float eta_sec = 2.0f;      // Estimated seconds remaining until blast
};

struct GlobePickup {
    bool is_life = false;      // true = ♥ Life, false = ★ Tome
    float norm_x = 0.0f;
    float norm_y = 0.0f;
    float confidence = 1.0f;
};

struct SideshowAssistState {
    bool active = false;
    SideshowKind kind = SideshowKind::None;
    double elapsed_sec = 0.0;
    double updated_sec = 0.0;

    // --- Hero Cannonball («Геройский залп») ---
    float cannon_blast_rx = 0.0f;  // Exact explosion_radius=250 projected onto client W
    float cannon_blast_ry = 0.0f;  // Exact explosion_radius=250 projected onto client H
    bool cannon_has_best = false;
    CannonTargetKind cannon_best_kind = CannonTargetKind::Golden;
    float cannon_best_x = 0.0f;
    float cannon_best_y = 0.0f;
    int cannon_best_value = 0;
    int cannon_best_combo = 1;
    bool cannon_best_red_risk = false;
    int cannon_life_count = 0;
    int cannon_tome_count = 0;
    int cannon_golden_count = 0;
    int cannon_red_count = 0;
    std::vector<CannonTarget> cannon_targets;

    // --- Rolling Globe («Катание на мяче») ---
    int globe_life_window_state = 0;  // 0 = before 10s, 1 = window 10..30s, 2 = spotted on field!, 3 = done/past
    float globe_life_eta_sec = 10.0f;
    bool globe_hurricane_soon = false;  // 46..54s warning before final 700-speed gust
    bool globe_hurricane_now = false;   // >= 54s final hurricane phase
    bool globe_wind_active = false;
    float globe_wind_left_sec = 0.0f;   // Remaining seconds of current 4s wind gust
    float globe_wind_since_sec = 0.0f;  // Seconds since previous gust ended (next in 4..9s)
    float globe_wind_dx = 0.0f;         // Estimated wind push direction (unit vector, 0 if unknown)
    float globe_wind_dy = 0.0f;
    bool globe_dash_ready = true;
    float globe_dash_cd_sec = 0.0f;
    bool globe_has_safe = false;
    float globe_safe_x = 0.5f;
    float globe_safe_y = 0.46f;
    std::vector<GlobeBomb> globe_bombs;
    std::vector<GlobePickup> globe_pickups;

    // --- Unicycle Derby («Одноколёсное дерби») ---
    bool uni_boost_ready = true;
    float uni_boost_cd_sec = 0.0f;      // Speed Boost (Q, 5.0s CD)
    bool uni_banana_ready = true;
    float uni_banana_cd_sec = 0.0f;     // Throw Banana (E, 20.0s CD)
    float uni_remaining_sec = 45.0f;
    std::vector<GlobePickup> uni_pickups;       // Life (♥) & Tome (★)
    std::vector<std::pair<float, float>> uni_bananas;  // Yellow banana hazards (norm_x, norm_y)

    // --- Balance Act («Поиск баланса») ---
    bool bal_back_daggers_active = false;  // Starts at t = 5.0s (back_throw_delay)
    float bal_back_daggers_eta_sec = 5.0f;
    int bal_life_window_state = 0;         // 0: <15s, 1: 15..35s window, 2: spotted!, 3: done
    float bal_life_eta_sec = 15.0f;
    bool bal_shield_ready = true;
    float bal_shield_cd_sec = 0.0f;        // Shield (W, 12.0s CD, 2s dur)
    float bal_remaining_sec = 60.0f;
    std::vector<GlobePickup> bal_pickups;  // Life (♥) & Tome (★)

    // --- Big Top Brawl («Цирковое побоище») ---
    float brawl_remaining_sec = 45.0f;
    bool brawl_final_phase = false;        // Last 10s sprint / drain phase
    bool brawl_has_clump = false;
    float brawl_clump_x = 0.5f;
    float brawl_clump_y = 0.45f;
    int brawl_heroes_visible = 0;

    json ToJson() const;
};

const char* SideshowKindCode(SideshowKind k);
const char* CannonTargetKindCode(CannonTargetKind k);

// Pure 60 FPS CV engine for "Hero Cannonball" («Геройский залп»).
// Decoupled from capture so it runs both live (DXGI/WGC) and offline on real MP4 frames in tests!
class HeroCannonballEngine {
public:
    HeroCannonballEngine() = default;
    void Reset();

    // Feed a raw BGRA frame of the Dota 2 client window (any 16:9, 16:10, or 21:9 resolution).
    // Returns true whenever SideshowAssistState should be republished to overlay/HUD.
    bool ProcessFrame(const RgbaImage& bgra, double timestampSec);

    SideshowAssistState GetState() const { return state_; }

private:
    struct Track {
        int id = 0;
        CannonTargetKind kind = CannonTargetKind::Golden;
        float x = 0.0f;      // Normalized [0..1]
        float y = 0.0f;
        float vx = 0.0f;     // Norm/sec (world-relative after camera pan subtraction)
        float vy = 0.0f;
        int age = 0;
        int missed = 0;
        double lastSeenSec = 0.0;
    };

    void EstimateCameraShift(const RgbaImage& bgra, float& outDxNorm, float& outDyNorm);
    void ReadMinimapCamera(const RgbaImage& bgra, float& outCamX, float& outCamY, bool& outValid) const;
    float ComputeFlightTime(float targetNormX, float targetNormY, float aspect,
                            bool hasCam, float camMmX, float camMmY) const;

    SideshowAssistState state_;
    double startSec_ = -1.0;
    double lastTs_ = -1.0;
    double lastPublishSec_ = -1.0;
    int nextTrackId_ = 1;
    std::vector<Track> tracks_;

    // 1/4x luma buffer for ultra-fast (<0.25 ms) global camera pan estimation
    std::vector<uint8_t> prevSmallLuma_;
    int smallW_ = 0;
    int smallH_ = 0;
};

// Pure 60 FPS CV engine for "Rolling Globe" («Катание на мяче»).
class RollingGlobeEngine {
public:
    RollingGlobeEngine() = default;
    void Reset();

    bool ProcessFrame(const RgbaImage& bgra, double timestampSec);

    SideshowAssistState GetState() const { return state_; }

private:
    void ReadDashCooldown(const RgbaImage& bgra, double ts);
    void UpdateWindDetector(const RgbaImage& bgra, double ts, float& outDx, float& outDy);

    SideshowAssistState state_;
    double startSec_ = -1.0;
    double lastTs_ = -1.0;
    double lastPublishSec_ = -1.0;

    // Wind state machine
    int windOnStreak_ = 0;
    int windOffStreak_ = 0;
    double windStartSec_ = -100.0;
    double windEndSec_ = -100.0;
    float prevWindCx_ = -1.0f;
    float prevWindCy_ = -1.0f;
    float smoothWindDx_ = 0.0f;
    float smoothWindDy_ = 0.0f;

    // Mad Dash (Q) cooldown tracker (7.0s CD)
    bool prevDashReady_ = true;
    double dashUsedSec_ = -100.0;

    // Life pickup memory (remember if spotted on screen)
    bool lifeEverSpotted_ = false;
    double lifeLastSeenSec_ = -100.0;

    // Smoothed safe zone position
    bool safeInit_ = false;
    float smoothSafeX_ = 0.5f;
    float smoothSafeY_ = 0.46f;
};

// Pure 60 FPS CV engine for "Unicycle Derby" («Одноколёсное дерби»).
class UnicycleDerbyEngine {
public:
    UnicycleDerbyEngine() = default;
    void Reset();
    bool ProcessFrame(const RgbaImage& bgra, double timestampSec);
    SideshowAssistState GetState() const { return state_; }

private:
    void ReadAbilityCooldowns(const RgbaImage& bgra, double ts);

    SideshowAssistState state_;
    double startSec_ = -1.0;
    double lastPublishSec_ = -1.0;
    bool prevBoostReady_ = true;
    double boostUsedSec_ = -100.0;
    bool prevBananaReady_ = true;
    double bananaUsedSec_ = -100.0;
};

// Pure 60 FPS CV engine for "Balance Act" («Поиск баланса»).
class BalanceActEngine {
public:
    BalanceActEngine() = default;
    void Reset();
    bool ProcessFrame(const RgbaImage& bgra, double timestampSec);
    SideshowAssistState GetState() const { return state_; }

private:
    void ReadShieldCooldown(const RgbaImage& bgra, double ts);

    SideshowAssistState state_;
    double startSec_ = -1.0;
    double lastPublishSec_ = -1.0;
    bool prevShieldReady_ = true;
    double shieldUsedSec_ = -100.0;
    bool lifeEverSpotted_ = false;
    double lifeLastSeenSec_ = -100.0;
};

// Pure 60 FPS CV engine for "Big Top Brawl" («Цирковое побоище»).
class BigTopBrawlEngine {
public:
    BigTopBrawlEngine() = default;
    void Reset();
    bool ProcessFrame(const RgbaImage& bgra, double timestampSec);
    SideshowAssistState GetState() const { return state_; }

private:
    SideshowAssistState state_;
    double startSec_ = -1.0;
    double lastPublishSec_ = -1.0;
    bool clumpInit_ = false;
    float smoothClumpX_ = 0.5f;
    float smoothClumpY_ = 0.45f;
};

// Live background 60 FPS burst runner for Hero Cannonball & Rolling Globe.
// Stays 0% CPU / 0 threads until TriggerIfDetected() is called!
class SideshowAssistRunner {
public:
    SideshowAssistRunner() = default;
    ~SideshowAssistRunner();

    std::function<void(const SideshowAssistState&)> on_state_changed;

    void Start();
    void Stop();
    void SetEnabled(bool enabled);
    void TriggerIfDetected(SideshowKind kind);
    void ForceClear();
    SideshowAssistState GetState() const;

private:
    void WorkerLoop();
    void PublishState(const SideshowAssistState& st);

    std::atomic<bool> running_{false};
    std::atomic<bool> enabled_{true};
    std::atomic<bool> active_burst_{false};
    std::atomic<uint8_t> target_kind_{0};
    std::atomic<double> last_trigger_sec_{-100.0};

    std::mutex wakeMu_;
    std::condition_variable wakeCv_;
    std::thread worker_;

    mutable std::mutex stateMu_;
    SideshowAssistState state_;
};

}  // namespace dh
