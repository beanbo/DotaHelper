#pragma once

#include "common.h"

#include <map>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace dh {

class GameDatabase {
public:
    bool Load();

    bool loaded = false;
    json db;     // dark_carnival_db.json
    json rules;  // meta_rules.json

    // Fast lookup sets built from meta_rules.json
    std::unordered_set<std::string> trash_items;
    std::unordered_set<std::string> survival_core_items;
    std::unordered_set<std::string> early_survival_components;
    std::unordered_set<std::string> glass_cannon_early_traps;
    std::unordered_set<std::string> boot_items;
    std::unordered_set<std::string> temp_filler_items;
    std::unordered_set<std::string> tank_priority_items;
    std::unordered_set<std::string> dps_priority_items;
    std::unordered_map<std::string, int> meta_node_rank;

    const json& Heroes() const { return heroes_; }
    const json& Items() const { return items_; }
    const json& Souvenirs() const { return souvenirs_; }
    const json& Tarots() const { return tarots_; }
    const json& Blessings() const { return blessings_; }
    const json& Meta() const { return meta_; }

    const json* FindHero(const std::string& id) const;
    const json* FindItem(const std::string& id) const;
    const json* FindSouvenir(const std::string& id) const;

    std::string ItemName(const std::string& id, bool ru = true) const;
    std::string SouvenirName(const std::string& id, bool ru = true) const;
    std::string HeroName(const std::string& id, bool ru = true) const;
    std::string InferItemRole(const std::string& id) const;

    std::string MatchItemId(const std::string& query) const;
    std::string MatchSouvenirId(const std::string& query) const;
    std::string MatchHeroId(const std::string& query) const;

    json ComputeWishlistPlan(const std::vector<std::string>& targets,
                             const std::vector<std::string>& inventory,
                             const std::string& heroId) const;
    json GetItemTree(const std::string& itemId,
                     const std::vector<std::string>& inventory,
                     const std::string& heroId) const;
    json GetStrategiesForHero(const std::string& heroId) const;
    json BuildHeroDetailJson(const std::string& heroId) const;
    json BuildCatalogItems(const std::string& query, bool antiquesOnly) const;

private:
    json heroes_ = json::object();
    json items_ = json::object();
    json souvenirs_ = json::object();
    json tarots_ = json::object();
    json blessings_ = json::object();
    json meta_ = json::object();

    std::unordered_map<std::string, std::string> item_lookup_;
    std::unordered_map<std::string, std::string> souv_lookup_;
    std::unordered_map<std::string, std::string> hero_lookup_;

    struct ExpandResult {
        bool owned = false;
        int remaining_cost = 0;
        int total_cost = 0;
        int recipe_cost = 0;
        std::vector<std::string> missing_components;
        std::set<std::string> watch_ids;
        json direct_steps = json::array();
    };

    ExpandResult ExpandNeeded(const std::string& itemId, std::map<std::string, int>& invCounter, int depth) const;
    json BuildTreeNode(const std::string& itemId, std::map<std::string, int>& invCounter, int depth) const;
    void BuildIndexes();
};

class MetaProgressStore {
public:
    void Load();
    std::vector<std::string> GetUnlocked() const;
    std::vector<std::string> SetUnlocked(const std::vector<std::string>& nodeIds, const GameDatabase& db);
    json BuildMetaTreePayload(const GameDatabase& db) const;

private:
    mutable std::mutex mu_;
    std::set<std::string> unlocked_;
    void SaveLocked() const;
};

class RunStateStore {
public:
    void Load();
    json Snapshot() const;
    json Update(const json& patch);
    json ResetRun(bool keepHero);
    json RecordScan(const json& scanResult, bool autoSyncInventory, bool isLiveTick, bool preserveAiAdvice, bool forceNewMatch = false);

private:
    mutable std::mutex mu_;
    json state_ = DefaultState();
    static json DefaultState();
    void SaveLocked();
};

}  // namespace dh
