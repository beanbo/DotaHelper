#pragma once

#include "common.h"
#include "db.h"
#include "vision.h"

namespace dh {

struct SkillContext {
    int difficulty = 1;
    std::vector<std::string> owned_souvenirs;
    std::vector<std::string> inventory;
    std::vector<std::string> target_build_ids;
    std::vector<std::string> wishlist_items;
    bool has_scepter = false;
    bool has_shard = false;
    std::vector<std::string> meta_unlocked;        // Strange Exchange unlocked node IDs
    std::string meta_build_type;                   // auto | magic | physical | tank | support | hybrid
    std::vector<std::string> skill_augment_boosts; // User-pinned or detected boosted skills (Q/W/E/R)
};

json AnalyzeDraft(const GameDatabase& db, const std::string& heroId, const std::vector<std::string>& allies,
                  Lang lang = Lang::En);
json AdviseNextSkill(const GameDatabase& db, const std::string& heroId, const std::vector<int>& skillLevels,
                     const std::string& buildFocus, bool skillPointReady, Lang lang = Lang::En,
                     const SkillContext& ctx = {});
json BuildUpgradeChain(const GameDatabase& db, const std::string& startId,
                       const std::vector<std::string>& preferredTargets, int maxDepth = 4, Lang lang = Lang::En);
json BuildLocalAdvice(const LocalDetection& det, const GameDatabase& db, const json& runState,
                      const std::string& scanId, const std::string& captureSource = "dota2_live",
                      int capW = 1280, int capH = 788, bool hasSavedImage = false, Lang lang = Lang::En,
                      const std::vector<std::string>& metaUnlocked = {}, const std::string& metaBuildType = "");

}  // namespace dh
