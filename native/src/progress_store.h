#pragma once

#include "common.h"
#include "db.h"

#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace dh {

struct AchievementDef {
    const char* id;
    const char* en_name;
    const char* ru_name;
    const char* zh_cn_name;
    const char* zh_tw_name;
    const char* en_desc;
    const char* ru_desc;
    const char* zh_cn_desc;
    const char* zh_tw_desc;
    const char* category;  // "progression", "mastery", "collection", "sideshow", "grind"
};

const std::vector<AchievementDef>& OfficialAchievements();

// Persistent Collection & Achievement Hunter store (31 heroes, 25 Antiques/relics, 186 souvenirs, 28 achievements).
class CollectionStore {
public:
    void SetStoragePath(std::filesystem::path path);
    void Load();

    bool HuntMode() const;
    void SetHuntMode(bool enabled);

    // Toggle an item in category: "hero", "relic", "souvenir", "achievement".
    // Returns false if category or id is unknown.
    bool Toggle(const std::string& category, const std::string& id, const GameDatabase& db, bool* outDone = nullptr);

    // Automatically records discovered Antiques, collected Souvenirs, play_the_mode, ability_level_8, etc.
    // metaPointsSpent is total upgrade points spent in the Strange Exchange tree (0..146).
    // Returns true if any new entry was added and saved.
    bool RecordLiveObservations(const std::string& heroId,
                                const std::vector<std::string>& inventory,
                                const std::vector<std::string>& souvenirs,
                                const std::vector<int>& skillLevels,
                                int metaPointsSpent,
                                const GameDatabase& db);

    // Records Strange Exchange upgrade-point achievements (1 / 40 / 80 pts spent).
    bool RecordMetaPoints(int metaPointsSpent, const GameDatabase& db);

    // Marks a hero victory (and updates related achievements).
    bool MarkHeroWon(const std::string& heroId, const GameDatabase& db);

    // Atomically replaces heroes_won_ with the ground-truth set read from Dota 2's Hero Challenge tooltip.
    bool SyncHeroesWon(const std::vector<std::string>& heroIds, const GameDatabase& db);

    bool IsNewRelic(const std::string& itemId, const GameDatabase& db) const;
    bool IsNewSouvenir(const std::string& souvId, const GameDatabase& db) const;
    bool IsHeroWon(const std::string& heroId) const;
    int HeroesWonCount() const;
    std::set<std::string> GetHeroesWon() const;

    json SummaryJson(const GameDatabase& db) const;
    json ToJson(const GameDatabase& db, Lang lang = Lang::En) const;

private:
    std::filesystem::path StoragePathLocked() const;
    void SaveLocked() const;
    bool RecomputeDerivedAchievementsLocked(const GameDatabase& db);

    mutable std::mutex mu_;
    std::filesystem::path custom_path_;
    bool hunt_mode_ = false;
    std::set<std::string> heroes_won_;
    std::set<std::string> relics_discovered_;
    std::set<std::string> souvenirs_collected_;
    std::set<std::string> achievements_done_;
};

struct RunRecord {
    std::string id;
    std::string started_at;
    std::string ended_at;
    int duration_sec = 0;
    std::string hero_id;
    std::vector<std::string> allies;
    std::string difficulty;
    std::string strategy;
    std::string outcome = "finished";  // "win", "loss", "finished"
    int peak_gold = 0;
    int lives_left = -1;
    std::vector<std::string> inventory;
    std::vector<std::string> relics;
    std::vector<std::string> souvenirs;
    std::vector<std::string> sideshows;
};

// Persistent Run History & Winrate Analytics store (tracks live runs + up to 200 archived runs).
class RunHistoryStore {
public:
    void SetStoragePath(std::filesystem::path path);
    void Load();

    // Feed live RunState snapshot; updates active run metadata and auto-archives previous run on hero switch.
    bool TrackLiveRun(const json& runState, const GameDatabase& db, const std::string& activeSideshow = "");

    // Finalizes active run into history. Returns record id if saved, empty string if skipped.
    std::string FinalizeCurrentRun(const std::string& outcome,
                                   const GameDatabase& db,
                                   bool forceSave = false,
                                   CollectionStore* collection = nullptr);

    // Marks outcome ("win" | "loss" | "finished") for either current run (id empty / "current") or an archived run id.
    bool MarkRunOutcome(const std::string& id,
                        const std::string& outcome,
                        const GameDatabase& db,
                        CollectionStore* collection = nullptr,
                        std::string* outAffectedId = nullptr);

    bool DeleteRun(const std::string& id);

    json SummaryJson() const;
    json ToJson(const GameDatabase& db, Lang lang = Lang::En) const;

private:
    struct ActiveRunTracker {
        bool active = false;
        std::string started_at;
        double start_mono = 0.0;
        double last_seen_mono = 0.0;
        std::string hero_id;
        std::vector<std::string> allies;
        std::string difficulty;
        std::string strategy;
        int peak_gold = 0;
        int lives_left = -1;
        std::vector<std::string> inventory;
        std::set<std::string> relics;
        std::set<std::string> souvenirs;
        std::set<std::string> sideshows;
        int scan_count = 0;
    };

    std::filesystem::path StoragePathLocked() const;
    void SaveLocked() const;
    std::string FinalizeLocked(const std::string& outcome,
                               const GameDatabase& db,
                               bool forceSave,
                               CollectionStore* collection);

    mutable std::mutex mu_;
    std::filesystem::path custom_path_;
    ActiveRunTracker active_;
    std::vector<RunRecord> records_;
};

}  // namespace dh
