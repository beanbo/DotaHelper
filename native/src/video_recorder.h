#pragma once

#include "common.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace dh {

struct RecorderStatus {
    bool enabled = false;
    bool recording = false;
    bool paused_obscured = false;
    bool dota_detected = false;
    bool hw_encoder = false;
    std::string capture_backend;  // "DXGI" | "GDI" | ""
    std::string current_file;     // e.g. "dota_20261214_124000.mp4"
    std::string last_saved_file;  // last finalized filename
    std::string error;
    int width = 0;
    int height = 0;
    int target_fps = 60;
    double actual_fps = 0.0;
    double duration_sec = 0.0;
    uint64_t frames_written = 0;
    uint64_t bytes_written = 0;
};

struct RecordingEntry {
    std::string filename;
    std::filesystem::path full_path;
    uint64_t size_bytes = 0;
};

// Compute CV-friendly even H.264 output dimensions (max 1280px wide, preserving aspect ratio).
void ComputeRecordSize(int srcW, int srcH, int& dstW, int& dstH);
int ComputeRecordBitrate(int dstW, int dstH, int fps);

// Fast BT.709 limited-range BGRA8888 (top-down) -> NV12 (top-down, Y plane + interleaved UV plane).
void ConvertBgraToNv12(const uint8_t* bgra, int bgraStride, int w, int h, uint8_t* nv12Out);

// Native Windows Media Foundation H.264 MP4 writer (HW MFT with automatic SW fallback).
// Exposed directly so native regression checks can test encoding end-to-end without Dota running.
class Mp4Writer {
public:
    Mp4Writer() = default;
    ~Mp4Writer();
    Mp4Writer(const Mp4Writer&) = delete;
    Mp4Writer& operator=(const Mp4Writer&) = delete;

    bool Open(const std::filesystem::path& path, int width, int height, int fps, int bitrateBps,
              bool& outHwEncoder, std::string& outErr);
    bool WriteNv12Frame(const uint8_t* nv12, int width, int height, int64_t pts100ns, int64_t dur100ns);
    bool Finalize();
    bool IsOpen() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

class DotaVideoRecorder {
public:
    DotaVideoRecorder() = default;
    ~DotaVideoRecorder();

    std::function<void()> on_status_changed;

    void Start(bool initiallyEnabled);
    void Stop();
    void SetEnabled(bool enabled);
    bool IsEnabled() const { return enabled_.load(std::memory_order_acquire); }
    void RequestSplitNow();
    RecorderStatus GetStatus() const;

    static std::vector<RecordingEntry> ListRecordings(size_t maxCount = 8);

private:
    void EnsureWorkerStarted();
    void WorkerLoop();
    void NotifyStatus();

    std::atomic<bool> running_{false};
    std::atomic<bool> enabled_{false};
    std::atomic<bool> split_requested_{false};
    std::mutex wakeMu_;
    std::condition_variable wakeCv_;
    std::thread worker_;

    mutable std::mutex statusMu_;
    RecorderStatus status_;
};

}  // namespace dh
