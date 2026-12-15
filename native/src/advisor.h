#pragma once

#include "common.h"
#include "db.h"
#include "vision.h"

namespace dh {

class CollectionStore;

enum class OverlayTone : uint8_t {
    Gold = 0,     // ★ MUST_BUY / #1 БРАТЬ / ★ СЮДА
    Green = 1,    // ✓ BUY / ▲ SKILL UP
    Purple = 2,   // 📌 PIN / 🔄 REROLL
    Pink = 3,     // ♥ LIFE! / 🏆 НОВОЕ!
    Cyan = 4,     // ★ SCROLL / ★ AUGMENT
    Red = 5,      // ✂ UNPIN / ✕ TRAP
};

struct OverlayHintBadge {
    float canon_x = 0.0f;      // Badge center X in canonical 1280x788 space
    float canon_y = 0.0f;      // Badge center Y in canonical 1280x788 space
    float box_cx = 0.0f;       // Optional highlight frame center X (canonical)
    float box_cy = 0.0f;       // Optional highlight frame center Y (canonical)
    float box_w = 0.0f;        // Optional highlight frame width (0 = no frame)
    float box_h = 0.0f;        // Optional highlight frame height
    std::string label;         // Short localized UTF-8 pill text
    OverlayTone tone = OverlayTone::Gold;
    bool glow = false;
};

struct AdvisorOverlayState {
    bool active = false;
    std::string screen_type;
    std::string banner;
    std::vector<OverlayHintBadge> badges;
};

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
                      const std::vector<std::string>& metaUnlocked = {}, const std::string& metaBuildType = "",
                      const CollectionStore* collection = nullptr);

AdvisorOverlayState BuildAdvisorOverlay(const LocalDetection& det, const json& advice,
                                        const GameDatabase& db, const CollectionStore* collection = nullptr,
                                        Lang lang = Lang::En);

}  // namespace dh
