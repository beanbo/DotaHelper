#pragma once

#include "common.h"
#include "db.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace dh {

struct LimitedOffer {
    std::string id, kind;
    float score = 0;
    int price = -1;
    int y = 0;
    int x = 0;
};

struct ShopAugment {
    std::string target_id;  // Ability, item augment or equipped souvenir. Empty when obscured.
    std::string tier;
    bool has_curse = false;
    int price = -1;
    json effect = json::object();  // Matched stat and localized labels, never an inferred roll.
    int x = 0;
    int y = 0;
};

struct DetectedShopComponent {
    int observed_price = -1;
    std::string item_id;
    float score = 0.0f;
    int y = 0;
    bool owned_dimmed = false;
    bool has_discount = false;
    bool has_augment = false;
    std::string augment_tier;  // common, uncommon, rare, legendary
    bool has_curse = false;
    bool price_markup = false;
    std::string augment_target_id;
    json augment_effect = json::object();
    int x = 0;
};

struct DetectedShopColumn {
    int col_index = 0;
    std::string target_id;
    float score = 0.0f;
    bool is_pinned = false;
    std::vector<DetectedShopComponent> components;
    int header_x = 0;
    int base_x = 0;
};

struct DetectedSouvenirCard {
    int slot_index = 0;
    std::string kind;  // souvenir | random_souvenir_augment | random_souvenir_augment_rare | random_souvenir_augment_legendary | unknown
    std::string souvenir_id;
    float score = 0.0f;
    bool has_curse = false;
    int canon_x = 0;
};

struct DetectedEventCard {
    int slot_index = 0;
    std::string icon_id;
    float score = 0.0f;
    std::string stat_gain;   // Splashy: "str" | "agi" | "int"
    std::string stat_loss;   // Splashy: "str" | "agi" | "int"
    int stat_loss_amount = 0;
    int stat_amount = 0;     // Splashy: 30 (plunge) or 10 (splash)
    std::string item_id;     // When NPC card displays an actual Dota item icon (e.g. Augment Smith collect)
    int canon_x = 0;
};

struct DetectedAugmentSlot {
    std::string item_id;
    int filled_sockets = 0;
    int empty_sockets = 0;
    int canon_x = 0;
    int canon_y = 0;
};

struct DetectedHeroSlot {
    std::string hero_id;
    float norm_x = 0.0f;  // Center X in [0..1]
    float norm_y = 0.0f;  // Center Y in [0..1]
    float norm_w = 0.0f;  // Width in [0..1]
    float norm_h = 0.0f;  // Height in [0..1]
    bool available = false;
};

struct DetectedDotaItem {
    std::string id;
    int slot = 0;         // 0..5 for inventory/stash, 0..2 for backpack
    int charges = 1;      // >1 for stackable items (Tango, Salve, Blood Grenade, Sentry, etc.)
    int unit_cost = 0;
    int total_cost = 0;
    float score = 0.0f;
};

struct Dota5v5Detection {
    bool active = false;
    bool hero_dead = false;
    bool stash_visible = false;
    bool courier_has_items = false;
    bool inspecting_other = false;
    int gold = -1;
    bool has_scepter = false;
    bool has_shard = false;
    std::vector<DetectedDotaItem> inventory;
    std::vector<DetectedDotaItem> backpack;
    std::vector<DetectedDotaItem> stash;
    std::array<bool, 6> inv_slot_occupied_cd{};  // True when inventory slot shows dimmed/grayscale cooldown sweep
    int visible_inv_value = 0;
    int visible_backpack_value = 0;
    int visible_stash_value = 0;
    int visible_buff_value = 0;  // Consumed Aghanim's Shard (+1400) / Scepter Blessing (+5800)
    int visible_net_worth = -1;  // gold + visible items (before stateful courier/recipe tracking)
};

struct LocalDetection {
    double elapsed_ms = 0.0;
    bool skipped_unchanged = false;
    std::string screen_type = "other";  // shop, souvenir_choice, augment_choice, event_choice, gameplay, other
    std::string hero_id;
    float hero_score = 0.0f;
    std::vector<std::string> ally_ids;
    int gold = -1;   // -1 = unknown
    int lives = -1;  // -1 = unknown
    std::vector<std::string> inventory_ids;
    std::vector<std::string> owned_souvenir_ids;
    std::vector<int> skill_levels;  // [Q, W, E, R]
    bool skill_point_ready = false;
    bool has_skill_upgradeable = false;
    std::array<bool, 4> skill_upgradeable{};  // Per-slot golden '+' button visibility [Q, W, E, R]
    bool has_scepter = false;
    bool has_shard = false;
    std::vector<DetectedShopColumn> shop_columns;
    int shop_specials_dx = 0;
    std::vector<LimitedOffer> limited_offers;
    ShopAugment shop_augment;  // Separate, pinnable slot above the limited offers.
    bool shop_can_buy_life = false;
    int shop_life_price = -1;
    std::vector<DetectedSouvenirCard> souvenir_cards;
    std::vector<DetectedEventCard> event_cards;
    std::vector<DetectedAugmentSlot> augment_slots;
    std::string augment_pending_id;  // evt_support_all | evt_support_adjacent | evt_extra_charge | evt_stat_bonus | ""
    bool augment_modify_mode = false;  // True for Upgrader / Cleanser modals (select existing augment, no pending card)
    bool strange_exchange_detected = false;
    bool strange_exchange_has_unspent = false;
    bool strange_exchange_has_grid = false;
    std::array<float, 8> strange_exchange_nx{};   // Normalized [0..1] X center of columns 0..7
    std::array<float, 8> strange_exchange_ny{};   // Normalized [0..1] Y center of rows 0..7
    float strange_exchange_rad_n = 0.0f;          // Normalized radius (fraction of height) for regular nodes
    float strange_exchange_rad_b = 0.0f;          // Normalized radius (fraction of height) for T4/T8 keystones
    float strange_exchange_aspect = 1.7778f;      // Frame aspect ratio (w / h) for circular ring scaling
    std::array<std::array<bool, 8>, 8> strange_exchange_purple{};  // Nodes currently glowing purple (affordable now)
    std::vector<std::string> detected_unlocked_nodes;
    std::vector<DetectedHeroSlot> strange_exchange_locked_heroes;  // Visible locked heroes in Strange Exchange left panel
    bool hero_challenge_detected = false;
    std::vector<std::string> hero_challenge_won;                   // Earned heroes synced from 31-hero Achievement tooltip
    bool hero_pick_detected = false;
    std::vector<DetectedHeroSlot> hero_pick_cards;                 // Pre-lock Hero Pick 31 cards (available/locked)
    bool sideshow_detected = false;
    bool sideshow_mystery_box = false;
    bool sideshow_hero_cannonball = false;
    bool sideshow_rolling_globe = false;
    bool sideshow_unicycle = false;
    bool sideshow_balance_act = false;
    bool sideshow_big_top_brawl = false;
    bool inspecting_ally = false;
    bool victory_detected = false;
    bool needs_ai_fallback = false;
    Dota5v5Detection dota5v5;
};

struct TemplateBank {
    int w = 0, h = 0, dim = 0;
    std::vector<std::string> ids;
    std::vector<int> mask_indices;  // pixel indices (y*w+x) included, empty = all
    std::vector<float> mat;         // ids.size() * dim (row-major, zero-mean unit-norm BGR floats)
};

struct ShopTextPattern {
    json effect;
    std::vector<float> mask;
};

struct SideshowMinimapTemplate {
    std::string id;
    std::vector<float> bgr;  // 24 * 24 * 3 raw BGR floats [0..255]
};

RgbaImage CanonicalizeTo1280x788(const RgbaImage& rawImg);

class LocalBitmapVision {
public:
    void Reload(const GameDatabase* db = nullptr);
    std::string ResourceError() const {
        std::lock_guard lock(bankMu_);
        return resourceError_;
    }
    bool Ready() const { return ready_.load(std::memory_order_acquire); }

    // Analyze normalized 1280x788 BGRA image (or auto-compact & resize any captured BGRA frame).
    // When allowFrameSkip is true and the frame matches the previous frame's fast ROI hash, returns immediately in <0.5ms!
    LocalDetection Analyze(const RgbaImage& rawImg, const GameDatabase& db, bool allowFrameSkip = false);
    void ResetFrameCache();

private:
    std::atomic<bool> ready_{false};
    mutable std::mutex bankMu_;

    TemplateBank item_inv_;
    TemplateBank item_inv_cd_;
    std::vector<uint8_t> item_44_bgr_;  // raw 44x32 BGR bytes per item_inv_.ids entry (dynamic CD digit masking)
    TemplateBank dota_item_inv_;
    std::vector<uint8_t> dota_item_44_bgr_;  // raw 44x32 BGR bytes per dota_item_inv_.ids entry (dynamic CD masking)
    TemplateBank dota_item_bp_;              // 38x23 grayscale normalized backpack item templates
    TemplateBank dota_item_stash_;           // 26x19 color normalized stash item templates
    TemplateBank item_35_;
    TemplateBank item_44_;
    TemplateBank item_44_gray_;
    TemplateBank item_56_;
    TemplateBank hero_76_;
    TemplateBank hero_68_;
    TemplateBank hero_56_;
    TemplateBank hero_dead_76_;
    TemplateBank hero_locked_68_;
    TemplateBank hero_mini_color_;
    TemplateBank hero_mini_gray_;
    TemplateBank souv_40_;
    TemplateBank souv_30_;
    TemplateBank souv_30_cd_;
    TemplateBank shop_tools_35_;
    TemplateBank shop_tools_44_;
    std::unordered_map<std::string, TemplateBank> ability_augments_;
    std::unordered_map<std::string, TemplateBank> ability_augments_cursed_;
    TemplateBank item_augments_;
    TemplateBank souvenir_augments_;
    TemplateBank souvenir_augments_cursed_;
    std::unordered_map<std::string, std::vector<ShopTextPattern>> shop_text_;
    TemplateBank event_full_;
    TemplateBank event_inner_;
    TemplateBank event_leave_40_;
    TemplateBank event_item_56_;
    TemplateBank rand_aug_52_;
    TemplateBank rand_aug_62_;
    TemplateBank rand_aug_38_;
    TemplateBank rand_aug_28_;
    std::unordered_map<std::string, std::vector<float>> item_44_norm_;  // normalized 44x32 BGR float vectors for shop columns
    std::vector<float> gold_atlas_;     // 10 * 192 normalized floats
    std::vector<float> splashy_atlas_;  // 12 * 156 * 16 normalized floats (reaver-regular.otf RU)
    std::vector<SideshowMinimapTemplate> sideshow_minimaps_;

    std::string resourceError_;
    LocalDetection lastDetection_;
    uint64_t last_frame_hash_ = 0;
    bool has_last_hash_ = false;
};

}  // namespace dh
