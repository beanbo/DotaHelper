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
    float canon_x = 0.0f;      // Badge center X (canonical 1280x788, or normalized [0..1] when norm_coords=true)
    float canon_y = 0.0f;      // Badge center Y (canonical 1280x788, or normalized [0..1] when norm_coords=true)
    float box_cx = 0.0f;       // Optional highlight frame/ring center X
    float box_cy = 0.0f;       // Optional highlight frame/ring center Y
    float box_w = 0.0f;        // Optional highlight frame width (0 = no frame)
    float box_h = 0.0f;        // Optional highlight frame height
    std::string label;         // Short localized UTF-8 pill text
    OverlayTone tone = OverlayTone::Gold;
    bool glow = false;
    bool norm_coords = false;  // When true, x/y/box_* are normalized [0..1] client coordinates
    bool circle_frame = false; // When true, render a crisp circular ring instead of rounded rect
};

struct HeroChallengeCardOverlay {
    float norm_x = 0.0f;        // Card center X in [0..1]
    float norm_y = 0.0f;        // Card center Y in [0..1]
    float norm_w = 0.0f;        // Card width in [0..1]
    float norm_h = 0.0f;        // Card height in [0..1]
    bool available = false;     // Pickable right now (unlocked & not picked by ally)
    bool won = false;           // Already cleared in Difficulty 5+ Hero Challenge
    bool dim_completed = false; // Gently dim completed available cards when hunting unwon heroes
    bool is_top_pick = false;   // Already framed by a top #1/#2/#3 badge
};

struct AdvisorOverlayState {
    bool active = false;
    std::string screen_type;
    std::string banner;
    std::vector<OverlayHintBadge> badges;
    std::vector<HeroChallengeCardOverlay> hero_challenge_cards;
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
    bool has_upgradeable_mask = false;             // True when HUD per-slot '+' buttons were read
    std::array<bool, 4> skill_upgradeable{};       // Which of [Q, W, E, R] currently show a golden '+' button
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

AdvisorOverlayState BuildStrangeExchangeOverlay(const LocalDetection& det, const json& metaTree,
                                                const GameDatabase& db, Lang lang = Lang::En);

AdvisorOverlayState BuildHeroPickOverlay(const LocalDetection& det, const GameDatabase& db,
                                         const CollectionStore* collection = nullptr, Lang lang = Lang::En);

}  // namespace dh
