#pragma once

#include "common.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace dh {

enum class MysteryReward : uint8_t {
    Unknown = 0,
    Small150 = 1,
    Big500 = 2,
    Tome = 3,
    Life = 4,
};

enum class MysteryPhase : uint8_t {
    Idle = 0,
    WaitingReveal = 1,
    Revealing = 2,
    WaitingBoxes = 3,
    Shuffling = 4,
    Ready = 5,
};

struct MysteryCell {
    MysteryReward reward = MysteryReward::Unknown;
    float confidence = 1.0f;
    bool opened = false;
    float norm_x = 0.0f;  // Normalized [0..1] in Dota client window for exact overlay placement!
    float norm_y = 0.0f;
};

struct MysteryBoxState {
    bool active = false;
    MysteryPhase phase = MysteryPhase::Idle;
    int shuffle_step = 0;         // 0..7
    int total_shuffles = 7;
    bool map_ready = false;       // true once initial rewards classified (updates live each shuffle step!)
    bool shuffle_done = false;    // true once all shuffles settled and ready to open
    int remaining_life = 0;
    int remaining_tomes = 0;
    int remaining_big = 0;
    int remaining_small = 0;
    std::array<MysteryCell, 24> cells{};  // Row-major 4 rows x 6 cols
    double updated_sec = 0.0;

    json ToJson() const;
};

const char* MysteryRewardCode(MysteryReward r);
const char* MysteryPhaseCode(MysteryPhase p);

// Pure 60 FPS CV engine for Dark Carnival "Mystery Shuffle" («Игра в ящики»).
// Decoupled from capture so it can run both live (DXGI/GDI) and offline on real MP4 frames in tests!
class MysteryBoxEngine {
public:
    MysteryBoxEngine();
    void Reset();

    // Feed a raw BGRA frame of the Dota 2 client window (any 16:9, 16:10, or 21:9 resolution).
    // Returns true whenever MysteryBoxState meaningfully changed (phase transition, shuffle step solved, box opened).
    bool ProcessFrame(const RgbaImage& bgra, double timestampSec);

    MysteryBoxState GetState() const { return state_; }
    bool IsFinished() const;

private:
    struct GridGeom {
        int workW = 0, workH = 0;
        float lidX[24]{}, lidY[24]{}, scale[24]{};
        float tileX[24]{}, tileY[24]{};
        double H[9]{};  // 3x3 homography: grid (col, row, 1) -> work (x, y, w)
        int roiX0 = 0, roiY0 = 0, roiX1 = 0, roiY1 = 0;
        int mapW = 0, mapH = 0;  // 0.5x arena ROI dimensions for fast lid maps
    };

    void InitGeometry(int workW, int workH, float shiftX = 0.0f, float shiftY = 0.0f);
    void GridToWork(double col, double row, double& outX, double& outY) const;
    void SnapGeometryShift(const RgbaImage& work, bool forTiles);
    void UpdateNormalizedCoords();
    void RefreshCounts();

    void ClassifyInitialRewards();
    void UpdateShuffleBackground(const RgbaImage& work);
    void ComputeLidMapHalf(const RgbaImage& work, std::vector<uint8_t>& outMap) const;
    void SolveCompletedShuffleStep();
    void UpdateOpenedBoxes(const RgbaImage& work);

    MysteryBoxState state_;
    GridGeom geom_;
    bool geomInit_ = false;
    bool geomSnappedReveal_ = false;
    bool geomSnappedBoxes_ = false;

    double startSec_ = 0.0;
    double phaseEnterSec_ = 0.0;
    double lastMotionSec_ = 0.0;
    double lastOpenCheckSec_ = 0.0;
    int frameCount_ = 0;

    // Motion segmentation buffer (arena ROI at 0.25x for <0.05ms motion energy!)
    std::vector<uint8_t> prevSmallLuma_;
    float motRing_[5]{};
    int motRingPos_ = 0;
    int motRingFill_ = 0;

    // Reveal temporal-median ring (stores tiny crops around all 24 tiles for up to 36 sampled frames!)
    struct TilePatchBuf {
        int w = 0, h = 0;
        std::vector<std::vector<uint8_t>> rgbSamples;  // each sample = w*h*3 bytes (R,G,B)
    };
    std::array<TilePatchBuf, 24> revealPatches_;
    int revealSampleCount_ = 0;
    int revealFramesSinceSample_ = 0;

    // Shuffle background (running low-percentile floor luma inside 0.5x ROI) + step recording
    std::vector<float> bgLumaHalf_;
    bool bgInit_ = false;

    bool inStepMotion_ = false;
    int activeMotionFrames_ = 0;
    int quietMotionFrames_ = 0;
    double settledSinceSec_ = -1.0;

    struct SlotLumaPatch {
        std::array<uint8_t, 20 * 24> data{};  // 24x20 luma around lid center
        bool valid = false;
    };
    std::array<SlotLumaPatch, 24> stepStartPatches_;
    std::array<SlotLumaPatch, 24> stepEndPatches_;
    std::vector<std::array<float, 24>> stepSlotDiffFromStart_;
    std::vector<std::array<SlotLumaPatch, 24>> stepSlotPatches_;
    std::vector<std::vector<uint8_t>> stepLidMaps_;  // every 2nd frame -> ~20-45 maps (~54 KB each!)
    int stepFrameCounter_ = 0;
    std::array<int, 24> openMissStreak_{};
};

// Live background burst runner: stays 0% CPU / 0 threads until Trigger() is called on Mystery Shuffle!
class MysteryBoxRunner {
public:
    MysteryBoxRunner() = default;
    ~MysteryBoxRunner();

    std::function<void(const MysteryBoxState&)> on_state_changed;

    void Start();
    void Stop();
    void SetEnabled(bool enabled);
    void TriggerIfDetected();  // Safe to call repeatedly from LiveWatchLoop when det.sideshow_mystery_box == true!
    void ForceClear();
    MysteryBoxState GetState() const;

private:
    void WorkerLoop();
    void PublishState(const MysteryBoxState& st);

    std::atomic<bool> running_{false};
    std::atomic<bool> enabled_{true};
    std::atomic<bool> active_burst_{false};
    std::atomic<double> last_trigger_sec_{-100.0};

    std::mutex wakeMu_;
    std::condition_variable wakeCv_;
    std::thread worker_;

    mutable std::mutex stateMu_;
    MysteryBoxState state_;
};

}  // namespace dh
