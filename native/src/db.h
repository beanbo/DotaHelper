#pragma once

#include "common.h"

#include <map>
#include <functional>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace dh {

struct DotaItemDef {
    std::string id;
    std::string name;
    std::string name_ru;
    int cost = 0;
    int unit_cost = 0;
    bool stackable = false;
    int initial_charges = 1;
    std::string cdn_image;
};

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

    const std::unordered_map<std::string, DotaItemDef>& DotaItems() const { return dota_items_; }
    const DotaItemDef* FindDotaItem(const std::string& id) const;
    std::string DotaItemName(const std::string& id, Lang lang = Lang::En) const;
    int DotaShardCost() const { return dota_shard_cost_; }
    int DotaScepterBlessingCost() const { return dota_scepter_blessing_cost_; }
    int SnapDotaRecipeCost(int observedDrop) const;

    std::string ItemName(const std::string& id, Lang lang = Lang::En) const;
    std::string SouvenirName(const std::string& id, Lang lang = Lang::En) const;
    std::string HeroName(const std::string& id, Lang lang = Lang::En) const;
    std::string InferItemRole(const std::string& id, Lang lang = Lang::En) const;

    std::string MatchItemId(const std::string& query) const;
    std::string MatchSouvenirId(const std::string& query) const;
    std::string MatchHeroId(const std::string& query) const;

    json ComputeWishlistPlan(const std::vector<std::string>& targets,
                             const std::vector<std::string>& inventory,
                             const std::string& heroId,
                             Lang lang = Lang::En) const;
    json GetItemTree(const std::string& itemId,
                     const std::vector<std::string>& inventory,
                     const std::string& heroId,
                     Lang lang = Lang::En) const;
    json GetStrategiesForHero(const std::string& heroId, Lang lang = Lang::En) const;
    json BuildHeroDetailJson(const std::string& heroId, Lang lang = Lang::En) const;
    json BuildCatalogItems(const std::string& query, bool antiquesOnly, Lang lang = Lang::En) const;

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
    std::unordered_map<std::string, DotaItemDef> dota_items_;
    std::vector<int> dota_recipe_costs_;
    int dota_shard_cost_ = 1400;
    int dota_scepter_blessing_cost_ = 5800;

    struct ExpandResult {
        bool owned = false;
        int remaining_cost = 0;
        int total_cost = 0;
        int recipe_cost = 0;
        std::vector<std::string> missing_components;
        std::set<std::string> watch_ids;
        json direct_steps = json::array();
    };

    ExpandResult ExpandNeeded(const std::string& itemId, std::map<std::string, int>& invCounter, int depth, Lang lang) const;
    json BuildTreeNode(const std::string& itemId, std::map<std::string, int>& invCounter, int depth, Lang lang) const;
    void BuildIndexes();
};

struct StateConflict : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class MetaProgressStore {
public:
    void Load();
    std::vector<std::string> GetUnlocked() const;
    std::vector<std::string> SetUnlocked(const std::vector<std::string>& nodeIds, const GameDatabase& db, const std::set<std::string>* expected = nullptr);
    void ChangeNode(const std::string& id, bool enabled, const GameDatabase& db);
    void SetProfile(const std::string& heroId, const std::string& buildType, const GameDatabase& db);
    std::string GetSelectedHero() const;
    std::string GetSelectedBuildType() const;
    json BuildMetaTreePayload(const GameDatabase& db, Lang lang = Lang::En, const std::string& liveHeroId = "") const;

private:
    mutable std::mutex mu_;
    std::set<std::string> unlocked_;
    std::string selected_hero_id_;            // empty = Auto (follows live/run hero, or general meta)
    std::string selected_build_type_ = "auto"; // auto | magic | physical | tank | support | hybrid
    void SaveLocked() const;
};

class RunStateStore {
public:
  static json DefaultState();
  static bool NewMatch(const json& previous, const std::string& hero, const std::vector<int>& skills, size_t itemCount, int gold = -1);
  void Load();
  json Snapshot() const;
  json Update(const json& patch, const std::function<void(json&)>& derive = {});
  json ResetRun(bool keepHero);
  json RecordScan(const json& scanResult, bool autoSyncInventory, bool isLiveTick, bool preserveAiAdvice, bool forceNewMatch = false);

private:
    mutable std::mutex mu_;
    json state_ = DefaultState();
    void CommitLocked(json next);
};

}  // namespace dh
