#pragma once

#include "common.h"
#include <condition_variable>
#include <deque>
#include <memory>
#include <list>
#include "db.h"
#include "capture.h"
#include "net_client.h"
#include "system_tools.h"
#include "advisor.h"
#include "mystery_box.h"
#include "progress_store.h"
#include "sideshow_assist.h"
#include "video_recorder.h"
#include "vision.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <set>
#include <thread>

namespace dh {

class AppCore {
public:
  void RequestQuit();
  void WaitForQuit();
  void SetHotkeyStatus(const std::string& spec, bool active);
  json HotkeyStatus() const;
  AppCore();
  ~AppCore();

  // Non-blocking startup: loads DB & CV templates on worker thread, starts Winsock2 server & live loop!
  void Start(int portOverride = 0);
  void Stop();

  // Callbacks wired to the native Win32 UI window (notifies UI on state/live/update changes!)
  std::function<void()> on_ui_changed;
  std::function<void()> on_show_window;
  std::function<void()> on_quit_app;

  // Thread-safe accessors for native UI & HTTP endpoints
  Settings GetSettings() const;
  Lang GetLang() const { return GetSettings().LangEnum(); }
  void UpdateSettings(const json& patch);
  std::string GetDotaStatus() const;
  std::string GetHeroName() const;
  bool IsLivePaused() const { return live_paused_.load(); }
  void ToggleLivePause();
  int WsClientCount() const;
  std::string VisionError() const { return vision_.ResourceError(); }
    bool IsListening() const { return listening_.load(); }
    bool IsDbReady() const { return db_ready_.load(); }
    RecorderStatus GetRecorderStatus() const { return recorder_.GetStatus(); }
    void SplitRecordingNow() { recorder_.RequestSplitNow(); }
    MysteryBoxState GetMysteryBoxState() const { return mystery_box_.GetState(); }
    void ClearMysteryBox() { mystery_box_.ForceClear(); }
    SideshowAssistState GetSideshowAssistState() const { return sideshow_assist_.GetState(); }
    void ClearSideshowAssist() { sideshow_assist_.ForceClear(); }
    AdvisorOverlayState GetAdvisorOverlayState() const;
    void ClearAdvisorOverlay();
    Dota5v5NetWorthState GetDota5v5State() const;

    json GetCollectionJson() const;
    json GetCollectionSummaryJson() const;
    std::set<std::string> GetHeroesWon() const { return collection_store_.GetHeroesWon(); }
    bool GetHuntMode() const { return collection_store_.HuntMode(); }
    json SetHuntMode(bool enabled);
    json ToggleCollectionItem(const std::string& category, const std::string& id, bool& outOk);

    json GetHistoryJson() const;
    json GetHistorySummaryJson() const;
    json MarkRunOutcome(const std::string& id, const std::string& outcome, bool& outOk);
    json DeleteRunRecord(const std::string& id, bool& outOk);

  PortStatus GetPortStatusCached(bool forceRefresh = false);
  PortStatus PeekPortStatusCached() const {
      std::lock_guard<std::mutex> lk(cacheMu_);
      return port_cache_;
  }
    PortStatus OpenPortUac();
    std::vector<LanAddress> GetLanAddressesCached(bool forceRefresh = false);
    std::vector<LanAddress> PeekLanAddressesCached() const { std::lock_guard<std::mutex> lk(cacheMu_); return addr_cache_; }
    UpdateInfo GetUpdateInfo() const;
    UpdateInfo CheckUpdatesNow();
    bool InstallUpdateNow(const UpdateInfo& update, std::string& err);

    json GetMetaTreeJson() const;
    json ChangeMetaNode(const std::string& id, bool enabled);
    json SetMetaUnlocked(const std::vector<std::string>& ids, const std::set<std::string>* expected = nullptr);
    json SetMetaProfile(const std::string& heroId, const std::string& buildType);

    json StateEnvelope() const;
    json RunManualScan(const std::string& trigger, const std::string& userNote,
                       const std::vector<uint8_t>* uploadedBytes, const std::string& engineOverride, std::string& outErr);
    json AskAiWithFullContext(const std::string& userNote, std::string& outErr);
    void TriggerHotkeyScan();

    // Used internally by HTTP handler
    const GameDatabase& Db() const { return db_; }
    RunStateStore& RunStore() { return run_store_; }
    void BroadcastWs(const std::string& event, const json& data);
    void NotifyUi();

private:
    mutable std::mutex settingsMu_;
    Settings settings_;
    std::string registeredHotkey_;
    bool hotkeyActive_ = false;
    bool hotkeyPending_ = false;
    int persisted_port_ = 8210;
    bool has_port_override_ = false;

    std::function<decltype(AnalyzeScreenshotWithAi)> analyzeAi_ = AnalyzeScreenshotWithAi;
    std::function<decltype(CaptureScreen)> capture_ = CaptureScreen;
    GameDatabase db_;
    LocalBitmapVision vision_;
    DotaVideoRecorder recorder_;
    MysteryBoxRunner mystery_box_;
    SideshowAssistRunner sideshow_assist_;
    std::atomic<double> last_assist_ws_sec_{-10.0};
    RunStateStore run_store_;
    MetaProgressStore meta_store_;
    CollectionStore collection_store_;
    RunHistoryStore history_store_;
    mutable std::mutex advisorOvlMu_;
    AdvisorOverlayState advisor_overlay_;
    AdvisorOverlayState last_stable_shop_ovl_;
    int last_stable_shop_gold_ = -1;
    int last_stable_shop_cols_ = 0;
    int last_stable_shop_comps_ = 0;
    int last_stable_shop_priced_ = 0;
    std::set<std::string> last_stable_shop_targets_;
    int shop_hold_ticks_ = 0;
    AdvisorOverlayState last_stable_modal_ovl_;
    std::string last_stable_modal_type_;
    int last_stable_modal_count_ = 0;
    int modal_hold_ticks_ = 0;
    int ovl_hold_ticks_ = 0;
    std::atomic<bool> db_ready_{false};

    mutable std::mutex liveMu_;
    std::string dota_status_ = "waiting_dota";  // waiting_dota | in_menu | in_exchange | in_pick | in_game | in_dota5v5
    Dota5v5NetWorthTracker dota5v5_tracker_;
    bool exchange_has_unspent_ = false;
    LocalDetection last_exchange_det_;
    LocalDetection last_pick_det_;
    std::vector<std::string> pending_exchange_shrink_;
    int pending_exchange_shrink_ticks_ = 0;
    RgbaImage last_live_img_;
    std::string last_live_sig_;
    std::string last_modal_sig_;
    std::string ai_pinned_sig_;
    std::set<std::string> prev_live_souvs_;
    int live_tick_count_ = 0;
    int non_sideshow_ticks_ = 0;
    std::string pending_sideshow_switch_;
    int pending_sideshow_switch_ticks_ = 0;

    std::atomic<bool> live_paused_{false};
    std::atomic<bool> scanning_{false};
    std::mutex scanMu_;

    mutable std::mutex cacheMu_;
    PortStatus port_cache_;
    double port_cache_ts_ = -1000.0;
    std::vector<LanAddress> addr_cache_;
    double addr_cache_ts_ = -1000.0;
    UpdateInfo update_info_;

    // Winsock2 HTTP + WebSocket server
    std::atomic<bool> running_{false};
    uintptr_t listen_sock_ = (uintptr_t)(~0ull);
    std::thread init_thread_;
    std::thread accept_thread_;
    std::thread live_thread_;

    mutable std::mutex wsMu_;
    struct WsPeer {
        uintptr_t socket;
        std::mutex mutex;
        std::condition_variable_any changed;
        struct Frame {
            std::string event, payload;
            uint8_t opcode;
        };
        std::deque<Frame> queue;
        bool stopped = false;
        void Enqueue(std::string event, const std::string& payload, uint8_t opcode = 1);
    };
    std::vector<std::shared_ptr<WsPeer>> ws_clients_;
    struct ClientJob {
        uintptr_t socket;
        std::atomic<bool> done{false};
        std::thread thread;
    };
    std::list<ClientJob> clients_;
    std::mutex clientsMu_, quitMu_, hotkeyWorkerMu_;
    std::condition_variable quitChanged_;
    bool quitRequested_ = false;
    std::thread hotkeyWorker_;
    std::atomic<bool> hotkeyBusy_{false}, listening_{false};
    std::atomic<int> listenError_{0};
    bool winsockReady_ = false;

    void InitWorker();
    void AcceptLoop(uintptr_t listener);
    void LiveWatchLoop();
    friend struct AppCoreTest;
    void RunLiveTick();
    void ProcessLiveFrame(RgbaImage frame, const Settings& settings);
    void HandleClientSocket(uintptr_t sock);
    void HandleHttp(uintptr_t sock, const std::string& method, const std::string& rawTarget,
                    const std::map<std::string, std::string>& headers, const std::string& body,
                    const std::string& validatedAuthority);
    void HandleWebSocket(uintptr_t sock, const std::string& wsKey);

    std::string ModalSignature(const LocalDetection& det) const;
    std::string FullSignature(const std::string& status, const LocalDetection& det) const;
};

}  // namespace dh
