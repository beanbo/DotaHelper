#include "advisor.h"
#include "progress_store.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_set>

namespace dh {

namespace {

struct HeroProf {
    int tank = 1, dps = 1, aoe = 1, sup = 0;
    std::string role;
};

HeroProf GetHeroProfile(const GameDatabase& db, const std::string& hid, Lang lang) {
    HeroProf p;
    if (db.rules.contains("hero_profiles") && db.rules["hero_profiles"].contains(hid)) {
        const auto& j = db.rules["hero_profiles"][hid];
        p.tank = j.value("tank", 1);
        p.dps = j.value("dps", 1);
        p.aoe = j.value("aoe", 1);
        p.sup = j.value("support", 0);
        p.role = PickRuleStr(j, "role", lang, "");
    }
    return p;
}

std::vector<std::string> JsonStrVec(const json& j, const char* key) {
    std::vector<std::string> out;
    if (j.is_object() && j.contains(key) && j[key].is_array()) {
        for (const auto& v : j[key]) if (v.is_string()) out.push_back(v.get<std::string>());
    }
    return out;
}

std::string JoinComma(const std::vector<std::string>& v, size_t maxN = 99) {
    std::string out;
    for (size_t i = 0; i < v.size() && i < maxN; i++) {
        if (i) out += ", ";
        out += v[i];
    }
    return out;
}

std::string HumanizeAugmentStat(const std::string& raw, Lang lang) {
    struct StatLbl { const char* ru; const char* en; const char* cn; const char* tw; };
    static const std::unordered_map<std::string, StatLbl> kMap = {
        {"trooper_count", {"доп. солдаты", "extra troopers", "额外士兵", "額外士兵"}},
        {"cooldown", {"перезарядка", "cooldown", "冷却时间", "冷卻時間"}},
        {"damage", {"урон", "damage", "伤害", "傷害"}},
        {"bonus_damage", {"доп. урон", "bonus damage", "额外伤害", "額外傷害"}},
        {"attack_damage", {"урон с руки", "attack damage", "攻击力", "攻擊力"}},
        {"radius", {"радиус", "radius", "范围", "範圍"}},
        {"duration", {"длительность", "duration", "持续时间", "持續時間"}},
        {"heal", {"лечение", "heal", "治疗", "治療"}},
        {"health", {"HP", "HP", "生命值", "生命值"}},
        {"armor", {"броня", "armor", "护甲", "護甲"}},
        {"max_charges", {"заряды", "charges", "充能点数", "充能點數"}},
        {"chance", {"шанс", "chance", "几率", "機率"}},
        {"proc_chance", {"шанс прока", "proc chance", "触发几率", "觸發機率"}},
        {"lifesteal", {"вампиризм", "lifesteal", "吸血", "吸血"}},
        {"spell_amp", {"урон скиллов", "spell amp", "技能增强", "技能增強"}},
        {"move_speed", {"скорость бега", "move speed", "移动速度", "移動速度"}},
        {"attack_speed", {"скорость атаки", "attack speed", "攻击速度", "攻擊速度"}},
        {"barrier", {"барьер", "barrier", "护盾", "護盾"}},
        {"shield", {"щит", "shield", "护盾", "護盾"}},
    };
    if (auto it = kMap.find(raw); it != kMap.end()) {
        return Tr(lang, it->second.ru, it->second.en, it->second.cn, it->second.tw);
    }
    std::string out = raw;
    for (char& c : out) if (c == '_') c = ' ';
    return out;
}

void FormatOwnedSouvenirAugments(const GameDatabase& db, const std::vector<std::string>& ownedSouvs,
                                 Lang lang, int& totalOut, std::vector<std::string>& linesOut) {
    totalOut = 0;
    linesOut.clear();
    for (const auto& sid : ownedSouvs) {
        const json* s = db.FindSouvenir(sid);
        if (!s || !s->contains("augments") || !(*s)["augments"].is_array()) continue;
        for (const auto& a : (*s)["augments"]) {
            totalOut++;
            std::vector<std::string> chStrs;
            if (a.contains("changes") && a["changes"].is_array()) {
                for (const auto& ch : a["changes"]) {
                    std::string vals = ch.value("values", "");
                    std::vector<std::string> toks;
                    size_t p = 0;
                    while (p < vals.size()) {
                        while (p < vals.size() && vals[p] == ' ') p++;
                        size_t e = vals.find(' ', p);
                        if (p < vals.size()) toks.push_back(vals.substr(p, e == std::string::npos ? std::string::npos : e - p));
                        if (e == std::string::npos) break;
                        p = e + 1;
                    }
                    if (toks.size() >= 4) {
                        chStrs.push_back(HumanizeAugmentStat(ch.value("stat", ""), lang) + " +" + toks[2] + "/+" + toks[3]);
                    }
                }
            }
            linesOut.push_back(db.SouvenirName(sid, lang) + ": " + (chStrs.empty() ? a.value("label", "") : JoinComma(chStrs)));
        }
    }
}

bool IsAghsSTierHero(const GameDatabase& db, const std::string& heroId) {
    if (heroId.empty() || !db.rules.contains("aghs_scepter_tiers")) return false;
    const auto& tiers = db.rules["aghs_scepter_tiers"];
    if (tiers.contains("S") && tiers["S"].is_array()) {
        for (const auto& x : tiers["S"]) {
            if (x.is_string() && x.get<std::string>() == heroId) return true;
        }
    }
    return false;
}

struct OwnedSouvContext {
    std::vector<std::string> syn_items;                       // ordered, pool-filtered, no shard
    std::unordered_map<std::string, std::string> item_to_souv; // item_id -> souvenir_id
    bool wants_shard = false;
    std::string shard_souv;
    bool wants_aghs = false;
    std::string aghs_souv;
    bool has_gorgons_gem = false;
};

OwnedSouvContext AnalyzeOwnedSouvenirs(const GameDatabase& db, const std::vector<std::string>& ownedSouvs,
                                       const std::unordered_set<std::string>& heroPool,
                                       const std::unordered_set<std::string>& banned) {
    OwnedSouvContext ctx;
    const json synMap = db.rules.value("souvenir_build_synergies", json::object());
    for (const auto& sid : ownedSouvs) {
        if (sid == "item_dark_carnival_relic_gorgons_gem") ctx.has_gorgons_gem = true;
        if (!synMap.contains(sid) || !synMap[sid].is_array()) continue;
        for (const auto& x : synMap[sid]) {
            if (!x.is_string()) continue;
            std::string iid = x.get<std::string>();
            if (iid == "item_aghanims_shard") {
                ctx.wants_shard = true;
                if (ctx.shard_souv.empty()) ctx.shard_souv = sid;
                continue;
            }
            if (banned.count(iid)) continue;
            if (!heroPool.empty() && !heroPool.count(iid)) continue;
            if (iid == "item_ultimate_scepter") {
                ctx.wants_aghs = true;
                if (ctx.aghs_souv.empty()) ctx.aghs_souv = sid;
            }
            if (!ctx.item_to_souv.count(iid)) {
                ctx.item_to_souv[iid] = sid;
                ctx.syn_items.push_back(iid);
            }
        }
    }
    return ctx;
}

std::string FindComboPartnerSouv(const GameDatabase& db, const std::vector<std::string>& ownedSouvs,
                                 const std::string& candSouvId) {
    if (ownedSouvs.empty() || candSouvId.empty() || !db.rules.contains("souvenir_combos")) return "";
    const auto& combos = db.rules["souvenir_combos"];
    if (!combos.is_object()) return "";
    for (auto it = combos.begin(); it != combos.end(); ++it) {
        if (!it.value().is_array()) continue;
        bool candIn = false;
        std::string ownedHit;
        for (const auto& v : it.value()) {
            if (!v.is_string()) continue;
            std::string s = v.get<std::string>();
            if (s == candSouvId) candIn = true;
            if (ownedHit.empty() && s != candSouvId &&
                std::find(ownedSouvs.begin(), ownedSouvs.end(), s) != ownedSouvs.end()) {
                ownedHit = s;
            }
        }
        if (candIn && !ownedHit.empty()) return ownedHit;
    }
    return "";
}

// Value the visible target separately from the item carrying the augment.
// Offers do not become owned augments or change the player's skill pins.
struct AugmentValue {
    int points = 0;
    std::string name, reason, image;
    bool focused = false;
    bool is_legendary = false;
    bool is_rare_or_lvl = false;
    bool is_high_value = false;
    bool reforge_candidate = false;
};

AugmentValue RateAugment(const GameDatabase& db, const json* hero, const ShopAugment& aug,
                         const SkillContext& ctx, const std::string& mainSkill, Lang lang) {
    AugmentValue v;
    const auto& id = aug.target_id;
    const auto& tier = aug.tier;
    const bool isLeg = (tier == "legendary");
    const bool isRare = (tier == "rare");
    v.is_legendary = isLeg;
    auto rarity = isLeg ? Tr(lang, "Легендарная", "Legendary", "传说", "傳說")
                : isRare ? Tr(lang, "Редкая", "Rare", "稀有", "稀有")
                : tier == "uncommon" ? Tr(lang, "Необычная", "Uncommon", "罕见", "罕見")
                : Tr(lang, "Обычная", "Common", "普通", "普通");
    v.name = rarity;
    std::string key, target;
    bool isCoreSkill = false;
    bool isOwnedSouv = false;
    bool isBooster = false;
    if (hero && !id.empty()) {
        for (const char* group : {"abilities", "augment_abilities"}) {
            if (!hero->contains(group)) continue;
            for (const auto& a : hero->at(group)) {
                if (a.at("id") != id) continue;
                key = a.value("key", "");
                target = PickLoc(a, "name", lang, id);
                v.image = a.value("cdn_image", "");
            }
        }
    }
    if (!key.empty()) {
        target = key + " · " + target;
        auto& pins = ctx.skill_augment_boosts;
        if (std::find(pins.begin(), pins.end(), key) != pins.end()) {
            v.focused = true;
            v.reason = Tr(lang, "Навык закреплён", "Pinned ability", "已锁定技能", "已鎖定技能");
        }
        for (const auto& sid : ctx.owned_souvenirs) {
            const auto* souvenir = db.FindSouvenir(sid);
            if (!souvenir || !db.rules.contains("souvenir_skill_synergies")) continue;
            const auto& synergies = db.rules.at("souvenir_skill_synergies");
            auto primary = JsonStrVec(*souvenir, "heroes_primary");
            if (!primary.empty() && std::find(primary.begin(), primary.end(), hero->value("id", "")) == primary.end())
                continue;
            if (synergies.contains(sid) && synergies[sid].value("focus_skill", "") == key) {
                v.focused = true;
                v.reason = std::string(Tr(lang, "Связка с ", "Pairs with ", "搭配", "搭配")) + db.SouvenirName(sid, lang);
                break;
            }
        }
        if (!v.focused && (key == mainSkill || key == "R")) {
            isCoreSkill = true;
            v.reason = Tr(lang, "Основной навык сборки", "Core ability", "核心技能", "核心技能");
            v.points += 14;
        }
    } else if (db.FindSouvenir(id) &&
               std::find(ctx.owned_souvenirs.begin(), ctx.owned_souvenirs.end(), id) != ctx.owned_souvenirs.end()) {
        target = db.SouvenirName(id, lang);
        v.image = db.FindSouvenir(id)->value("cdn_image", "");
        v.focused = true;
        isOwnedSouv = true;
        v.reason = Tr(lang, "Усиливает надетый сувенир", "Improves equipped souvenir", "强化已有纪念品", "強化已有紀念品");
    } else if (id.starts_with("evt_")) {
        // Active item effects and extra charges share one texture in Valve's files.
        if (id == "evt_stat_bonus") target = Tr(lang, "Характеристики предмета", "Item stats", "物品属性", "物品屬性");
        if (id == "evt_extra_charge") target = Tr(lang, "Активный эффект предмета", "Active item effect", "物品主动效果", "物品主動效果");
        if (id == "evt_support_adjacent") {
            target = Tr(lang, "Соседние примочки", "Adjacent augments", "相邻强化", "相鄰強化");
            isBooster = true;
            v.points += 24;
            v.reason = Tr(lang, "Усиливает соседние примочки слота", "Boosts adjacent augments in slot", "增幅相邻强化", "增幅相鄰強化");
        }
        if (id == "evt_support_all") {
            target = Tr(lang, "Все примочки (+25%)", "All augments (+25%)", "全部强化 (+25%)", "全部強化 (+25%)");
            isBooster = true;
            v.points += 36;
            v.reason = Tr(lang, "🔥 Усиливает ВСЕ примочки слота — стакай в кор!", "🔥 Amplifies ALL augments in one slot — stack into core!", "🔥 增幅该槽位全部强化——插核心装！", "🔥 增幅該槽位全部強化——插核心裝！");
        }
        v.image = "/icons/events/" + id + ".png";
        if (id == "evt_stat_bonus" && !ctx.inventory.empty()) v.points += 14;
        if (id == "evt_extra_charge" && !ctx.inventory.empty()) v.points += 14;
    }

    bool isPlusLevel = false;
    if (target.empty()) {
        if (isLeg && !aug.has_curse) {
            // Even an unrecognized Legendary augment is top-value: socket into a permanent item & reforge at Smitty!
            v.points = 54;
            v.is_high_value = true;
            v.is_rare_or_lvl = true;
            v.reforge_candidate = true;
            v.reason = Tr(lang,
                          "🔥 Легендарка — вставь в постоянный слот и перекуй у Ковщика в главный скилл (редкость сохранится!)",
                          "🔥 Legendary — socket into a permanent item and reforge to your main skill at Smitty (keeps Legendary tier!)",
                          "🔥 传说强化——插进毕业装后找老铁转化为核心技能（保留传说稀有度！）",
                          "🔥 傳說強化——插進畢業裝後找小鐵轉化為核心技能（保留傳說稀有度！）");
        } else {
            v.reason = Tr(lang, "Проверь эффект на карточке", "Check the effect on the card", "请查看卡牌效果", "請查看卡牌效果");
            v.points = 0;
        }
    } else {
        v.name += " · " + target;
        v.points += (v.focused ? 36 : 0) +
            (isLeg ? 42 : isRare ? 24 : tier == "uncommon" ? 13 : 6);
        if (!aug.effect.empty()) {
            std::string stat = aug.effect.value("stat", "");
            auto label = PickLoc(aug.effect, "name", lang, "");
            if (!label.empty()) v.name += " · " + label;
            if (stat == "additional_levels") {
                v.points += 26;
                isPlusLevel = true;
            } else if (stat == "AbilityCooldown" || stat == "bonus_damage_per_captain" ||
                       stat == "bonus_damage_per_unit" || stat == "permanent_bonus_damage_max") {
                v.points += 13;
            } else if (stat.find("damage") != std::string::npos || stat.find("attack_speed") != std::string::npos ||
                       stat.find("barrier") != std::string::npos || stat.find("heal") != std::string::npos ||
                       stat == "hp_regen" || stat == "armor" || stat == "hp_leech_percent") {
                v.points += 7;
            }
        }
        v.is_rare_or_lvl = isLeg || isBooster || isPlusLevel || (isRare && (v.focused || isCoreSkill || isOwnedSouv));
        v.is_high_value = v.is_rare_or_lvl ||
                          ((tier == "uncommon" || isRare) && (v.focused || isCoreSkill || isOwnedSouv));
        if (isLeg && !v.focused && !isCoreSkill && !isOwnedSouv && !isBooster) {
            // Off-skill Legendary: huge reforge value at Smitty (Ковщик)!
            v.reforge_candidate = true;
            v.points = std::max(v.points, 54);
            v.reason = Tr(lang,
                          "🔥 Легендарка — вставь в постоянный слот и перекуй у Ковщика в главный скилл (редкость сохранится!)",
                          "🔥 Legendary — socket into a permanent item and reforge to your main skill at Smitty (keeps Legendary tier!)",
                          "🔥 传说强化——插进毕业装后找老铁转化为核心技能（保留传说稀有度！）",
                          "🔥 傳說強化——插進畢業裝後找小鐵轉化為核心技能（保留傳說稀有度！）");
        }
    }
    if (aug.has_curse) {
        if (isLeg) {
            if (v.focused || isCoreSkill) {
                v.reason = Tr(lang,
                              "⚠️ Легендарка в твой навык с проклятием — проверь штраф (можно очистить у Очистителя!)",
                              "⚠️ Cursed Legendary on your core skill — check penalty (can be Cleansed!)",
                              "⚠️ 带诅咒的核心技能传说强化——请检查惩罚（可用净化器清除！）",
                              "⚠️ 帶詛咒的核心技能傳說強化——請檢查懲罰（可用淨化器清除！）");
                v.points -= 22;
            } else {
                v.reason = Tr(lang,
                              "⚠️ Легендарка с проклятием — можно взять под Ковщика + Очиститель, проверь штраф",
                              "⚠️ Cursed Legendary — can still be reforged at Smitty + Cleansed, check penalty",
                              "⚠️ 带诅咒的传说强化——可配合老铁转化+净化器，请检查惩罚",
                              "⚠️ 帶詛咒的傳說強化——可配合小鐵轉化+淨化器，請檢查懲罰");
                v.points -= 34;
            }
        } else {
            v.reason = Tr(lang, "Проклятие, проверь штраф", "Cursed, check penalty", "有诅咒，请检查惩罚", "有詛咒，請檢查懲罰");
            v.points -= 42;
        }
    }
    return v;
}

json BuildTarget6Slots(const GameDatabase& db, const std::string& heroId,
                       const std::vector<std::string>& inventory, const json& runState,
                       const std::vector<DetectedShopColumn>& shopColumns,
                       const std::string& buildFocus, const std::vector<std::string>& ownedSouvs,
                       Lang lang, bool consumedScepter) {
    std::unordered_set<std::string> banned = db.trash_items;
    for (const auto& b : JsonStrVec(runState, "banned_items")) banned.insert(b);
    if (consumedScepter) banned.insert("item_ultimate_scepter");

    std::vector<std::string> wishlist;
    std::unordered_set<std::string> wishlistSet;
    for (const auto& w : JsonStrVec(runState, "wishlist_items")) {
        if (!banned.count(w)) { wishlist.push_back(w); wishlistSet.insert(w); }
    }
    std::unordered_set<std::string> invSet(inventory.begin(), inventory.end());

    std::vector<std::string> chosen;
    std::unordered_set<std::string> chosenSet;
    bool hasBoot = false;

    auto tryAdd = [&](const std::string& iid) {
        if (chosen.size() >= 6 || iid.empty() || iid == "item_aghanims_shard" ||
            chosenSet.count(iid) || banned.count(iid) || !db.FindItem(iid)) return;
        if (db.boot_items.count(iid)) {
            if (hasBoot && !wishlistSet.count(iid) && !invSet.count(iid)) return;
            hasBoot = true;
        }
        chosen.push_back(iid);
        chosenSet.insert(iid);
    };

    // 1. Player explicit wishlist
    for (const auto& iid : wishlist) tryAdd(iid);

    // 2. Owned endgame Antiques or >=3000g permanent items (skip cheap <=2500g early relics like Vambrace so they don't crowd out 5000g+ endgame relics!)
    for (const auto& iid : inventory) {
        if (auto* it = db.FindItem(iid)) {
            int cost = it->value("total_cost", 0);
            if (((it->value("is_antique", false) && cost >= 3000) || cost >= 3000) && !db.temp_filler_items.count(iid))
                tryAdd(iid);
        }
    }

    const json* hero = db.FindHero(heroId);
    std::unordered_set<std::string> heroPool;
    if (hero) {
        for (const auto& x : hero->value("pool_antiques", json::array())) heroPool.insert(x.get<std::string>());
        for (const auto& x : hero->value("pool_items", json::array())) heroPool.insert(x.get<std::string>());
    }
    int myTank = GetHeroProfile(db, heroId, lang).tank;

    // 3a. Open shop columns with owned components
    if (!shopColumns.empty()) {
        std::vector<std::pair<int, std::string>> sc;
        for (const auto& col : shopColumns) {
            const json* it = db.FindItem(col.target_id);
            if (!it || banned.count(col.target_id) || chosenSet.count(col.target_id)) continue;
            if (!heroPool.empty() && !heroPool.count(col.target_id) && !it->value("is_antique", false)) continue;
            if (!it->value("is_antique", false) && it->value("total_cost", 0) < 3800) continue;
            int ownedCnt = 0;
            for (const auto& c : col.components) if (c.owned_dimmed) ownedCnt++;
            if (ownedCnt >= 1) {
                int s = ownedCnt * 45 + (it->value("is_antique", false) ? 30 : 15) +
                        (db.survival_core_items.count(col.target_id) ? 35 : 0);
                sc.push_back({s, col.target_id});
            }
        }
        std::sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < sc.size() && i < 2; i++) tryAdd(sc[i].second);
    }

    // 3b. Hero pool items with meaningful crafting progress
    if (hero && !inventory.empty()) {
        std::vector<std::pair<int, std::string>> sc;
        std::vector<std::string> cands;
        for (const auto& x : hero->value("pool_antiques", json::array())) cands.push_back(x.get<std::string>());
        for (const auto& x : hero->value("pool_items", json::array())) {
            std::string id = x.get<std::string>();
            if (auto* it = db.FindItem(id); it && it->value("total_cost", 0) >= 3800) cands.push_back(id);
        }
        for (const auto& aid : cands) {
            if (banned.count(aid) || chosenSet.count(aid)) continue;
            auto plan = db.ComputeWishlistPlan({aid}, inventory, heroId, lang);
            if (!plan["targets"].empty()) {
                int pct = plan["targets"][0].value("progress_pct", 0);
                bool isAnt = db.FindItem(aid)->value("is_antique", false);
                if ((isAnt && pct >= 20) || (!isAnt && pct >= 28)) {
                    sc.push_back({pct + (isAnt ? 15 : 0) + (db.survival_core_items.count(aid) ? 22 : 0), aid});
                }
            }
        }
        std::sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < sc.size() && i < 3; i++) tryAdd(sc[i].second);
    }

    // 4. Souvenir-Driven Build Pivot + Curated High-HP PvE Core!
    auto souvCtx = AnalyzeOwnedSouvenirs(db, ownedSouvs, heroPool, banned);
    const auto& synItems = souvCtx.syn_items;

    if (!heroId.empty() && db.rules.contains("curated_pve_cores") && db.rules["curated_pve_cores"].contains(heroId)) {
        std::vector<std::string> coreList;
        for (const auto& x : db.rules["curated_pve_cores"][heroId]) {
            std::string iid = x.get<std::string>();
            if (heroPool.empty() || heroPool.count(iid)) coreList.push_back(iid);
        }
        if (!synItems.empty()) {
            // Let equipped souvenirs actively steer up to 4 slots (keeping 2 core survival anchors first,
            // or 1 anchor on Gorgon's Gem since Mana replaces HP as the survival bar!).
            // If the souvenir explicitly recommends a boot (e.g. Force Boots / Slippers / Greaves),
            // don't let a core anchor boot block it from taking the boot slot.
            size_t keepAnch = souvCtx.has_gorgons_gem ? 1 : 2;
            size_t maxPiv = std::min<size_t>(synItems.size(), 6 - keepAnch);
            bool synWantsBoot = false;
            for (size_t i = 0; i < synItems.size() && i < maxPiv; i++) {
                if (db.boot_items.count(synItems[i])) { synWantsBoot = true; break; }
            }
            size_t addedAnch = 0;
            for (size_t i = 0; i < coreList.size() && addedAnch < keepAnch; i++) {
                if (synWantsBoot && db.boot_items.count(coreList[i])) continue;
                tryAdd(coreList[i]);
                addedAnch++;
            }
            for (size_t i = 0; i < synItems.size() && i < maxPiv; i++) tryAdd(synItems[i]);
            for (size_t i = 0; i < coreList.size(); i++) tryAdd(coreList[i]);
        } else {
            for (const auto& iid : coreList) tryAdd(iid);
        }
    } else {
        for (const auto& iid : synItems) tryAdd(iid);
    }

    // 5. Previous coherent slots
    if (runState.contains("target_build") && runState["target_build"].is_array()) {
        for (const auto& ps : runState["target_build"]) {
            std::string pid = ps.value("id", "");
            if (!pid.empty() && (heroPool.empty() || heroPool.count(pid))) tryAdd(pid);
        }
    }

        // 6. Survival floor + focus + strategy fallback (skip HP floor on Gorgon's Gem since Mana replaces HP!)
    if (hero) {
        int minSurv = souvCtx.has_gorgons_gem ? 0 : ((myTank >= 2 || buildFocus == "tank") ? 3 : 2);
        auto curSurv = [&]() {
            int c = 0;
            for (const auto& x : chosen) if (db.survival_core_items.count(x)) c++;
            return c;
        };
        if (curSurv() < minSurv) {
            static const char* kSurvPool[] = {
                "item_ristuls_devotion", "item_dc_vermillion_robe", "item_dc_arcanists_armor",
                "item_dc_giants_ring", "item_satanic", "item_assault",
                "item_slippers_of_the_abyss", "item_treads_of_ermacor", "item_berserkers_sabatons",
                "item_dc_minotaur_horn", "item_dc_paladin_sword", "item_shivas_guard",
                "item_skadi", "item_bloodstone", "item_necronomicon_4",
                "item_dc_trickster_cloak", "item_crimson_guard", "item_dc_havoc_hammer"
            };
            for (const char* iid : kSurvPool) {
                if (curSurv() >= minSurv) break;
                if (heroPool.count(iid)) tryAdd(iid);
            }
        }
        const auto& focusSet = (buildFocus == "tank") ? db.tank_priority_items
                                                      : (buildFocus == "dps" ? db.dps_priority_items : std::unordered_set<std::string>{});
        if (!focusSet.empty()) {
            int added = 0;
            for (const char* pk : {"pool_antiques", "pool_items"}) {
                for (const auto& x : hero->value(pk, json::array())) {
                    if (added >= 3) break;
                    std::string iid = x.get<std::string>();
                    if (focusSet.count(iid)) { tryAdd(iid); added++; }
                }
            }
        }
        for (const char* pk : {"pool_antiques", "pool_items"}) {
            for (const auto& x : hero->value(pk, json::array())) {
                if (chosen.size() >= 6) break;
                tryAdd(x.get<std::string>());
            }
        }
    }

    json res = json::array();
    for (size_t i = 0; i < chosen.size() && i < 6; i++) {
        const auto* it = db.FindItem(chosen[i]);
        if (!it) continue;
        std::string locNm = PickLoc(*it, "name", lang, chosen[i]);
        res.push_back({
            {"id", chosen[i]},
            {"name", locNm},
            {"name_ru", locNm},
            {"role", db.InferItemRole(chosen[i], lang)},
            {"is_antique", it->value("is_antique", false)},
            {"total_cost", it->value("total_cost", 0)},
            {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        });
    }
    return res;
}

}  // namespace

json BuildUpgradeChain(const GameDatabase& db, const std::string& startId,
                       const std::vector<std::string>& preferredTargets, int maxDepth, Lang lang) {
    if (startId.empty() || !db.FindItem(startId)) return json::array();
    std::unordered_set<std::string> prefSet(preferredTargets.begin(), preferredTargets.end());
    auto packStep = [&](const std::string& iid) -> json {
        const auto* it = db.FindItem(iid);
        std::string locNm = it ? PickLoc(*it, "name", lang, iid) : iid;
        return {
            {"id", iid},
            {"name", locNm},
            {"name_ru", locNm},
            {"cdn_image", (it && it->contains("cdn_image")) ? (*it)["cdn_image"] : json(nullptr)},
            {"is_antique", it ? it->value("is_antique", false) : false},
        };
    };
    if (prefSet.count(startId)) return json::array({packStep(startId)});

    std::deque<std::vector<std::string>> q;
    std::unordered_set<std::string> vis{startId};
    q.push_back({startId});
    std::vector<std::string> bestPath;

    while (!q.empty()) {
        auto path = std::move(q.front());
        q.pop_front();
        if ((int)path.size() > maxDepth) continue;
        const auto* curIt = db.FindItem(path.back());
        if (!curIt || !curIt->contains("builds_into") || !(*curIt)["builds_into"].is_array()) continue;

        std::vector<std::string> directHits;
        std::vector<std::string> parents;
        for (const auto& pv : (*curIt)["builds_into"]) {
            std::string p = pv.get<std::string>();
            parents.push_back(p);
            if (prefSet.count(p)) directHits.push_back(p);
        }
        if (!directHits.empty()) {
            std::sort(directHits.begin(), directHits.end(), [&](const std::string& a, const std::string& b) {
                auto ia = std::find(preferredTargets.begin(), preferredTargets.end(), a) - preferredTargets.begin();
                auto ib = std::find(preferredTargets.begin(), preferredTargets.end(), b) - preferredTargets.begin();
                return ia < ib;
            });
            path.push_back(directHits[0]);
            bestPath = std::move(path);
            break;
        }
        for (const auto& p : parents) {
            if (!vis.count(p) && db.FindItem(p)) {
                vis.insert(p);
                auto np = path;
                np.push_back(p);
                q.push_back(std::move(np));
            }
        }
    }

    if (bestPath.size() < 2) return json::array();
    json out = json::array();
    for (const auto& iid : bestPath) out.push_back(packStep(iid));
    return out;
}

json AnalyzeDraft(const GameDatabase& db, const std::string& heroId, const std::vector<std::string>& allies, Lang lang) {
    std::vector<std::string> cleanAllies;
    for (const auto& a : allies) {
        if (!a.empty() && a != heroId && db.FindHero(a) &&
            std::find(cleanAllies.begin(), cleanAllies.end(), a) == cleanAllies.end()) {
            cleanAllies.push_back(a);
            if (cleanAllies.size() >= 3) break;
        }
    }

    int allyTank = 0, allyDps = 0, allyAoe = 0, allySup = 0;
    for (const auto& a : cleanAllies) {
        auto p = GetHeroProfile(db, a, lang);
        allyTank += p.tank; allyDps += p.dps; allyAoe += p.aoe; allySup += p.sup;
    }
    auto myP = GetHeroProfile(db, heroId, lang);

    std::string buildFocus = "balanced";
    std::string focusBadge = Tr(lang, "⚖️ Баланс (Урон + Жир)", "⚖️ Balanced (DPS + Bulk)", "⚖️ 均衡（输出 + 生存）", "⚖️ 均衡（輸出 + 生存）");
    std::string focusReason = Tr(lang,
                                 "Команда сбалансирована — держи базу выживаемости + урон по боссам.",
                                 "Balanced squad — keep core survivability plus boss damage.",
                                 "阵容均衡——保证基础生存的同时堆叠首领输出。",
                                 "陣容均衡——保證基礎生存的同時堆疊首領輸出。");

    if (cleanAllies.empty()) {
        if (myP.tank >= 2) {
            buildFocus = "tank";
            focusBadge = Tr(lang, "🛡️ Уклон в Танка / Выживание", "🛡️ Tank / Survival Focus", "🛡️ 偏坦克 / 生存路线", "🛡️ 偏坦克 / 生存路線");
            focusReason = Tr(lang,
                             "Фронтлайн-герой: набирай HP, броню и вампиризм (Ristul's / Giant's Ring / Assault / Satanic).",
                             "Frontline hero: stack HP, armor and lifesteal (Ristul's / Giant's Ring / Assault / Satanic).",
                             "前排英雄：优先堆生命、护甲和吸血（瑞斯图尔的奉献 / 巨人之戒 / 强袭 / 撒旦）。",
                             "前排英雄：優先堆生命、護甲與吸血（瑞斯圖爾的奉獻 / 巨人之戒 / 強襲 / 撒旦）。");
        } else {
            focusReason = Tr(lang,
                             "Держи 2+ слота на выживание и разгоняй профильный урон.",
                             "Keep 2+ survival slots and scale your main damage.",
                             "保留至少 2 个生存位，其余拉满核心输出。",
                             "保留至少 2 個生存位，其餘拉滿核心輸出。");
        }
    } else if (allyTank <= 2 && myP.tank >= 2) {
        buildFocus = "tank";
        focusBadge = Tr(lang, "🛡️ Уклон в Танка", "🛡️ Tank Focus", "🛡️ 坦克主抗", "🛡️ 坦克主抗");
        focusReason = std::string(Tr(lang, "В команде мало фронтлайна (", "Team lacks frontline (", "队伍前排不足（", "隊伍前排不足（")) +
                      std::to_string(allyTank) +
                      Tr(lang,
                         ") — именно ты держишь волны и Кольяччи! Приоритет: HP, броня, вампиризм.",
                         ") — you anchor waves and Cogliacci! Priority: HP, armor, lifesteal.",
                         "）——需要你顶住怪群与科里奥克奇！优先生命、护甲、吸血。",
                         "）——需要你頂住怪群與齒輪里亞奇！優先生命、護甲、吸血。");
    } else if (allyDps <= 4 && myP.dps >= 2 && allyTank >= 4) {
        buildFocus = "dps";
        focusBadge = Tr(lang, "⚔️ Уклон в ДПС", "⚔️ DPS Focus", "⚔️ 输出主核", "⚔️ 輸出主核");
        focusReason = Tr(lang,
                         "У команды уже сильный фронтлайн — разгоняй урон по боссам (после 2 базовых слотов на выживание).",
                         "Squad already has a strong frontline — push boss DPS after 2 core survival slots.",
                         "队伍前排足够扎实——出完 2 件基础保命装后全力拉高首领输出。",
                         "隊伍前排足夠紮實——出完 2 件基礎保命裝後全力拉高首領輸出。");
    } else if (allyTank <= 2) {
        buildFocus = "tank";
        focusBadge = Tr(lang, "🛡️ Больше выживания", "🛡️ Extra Survivability", "🛡️ 加强生存", "🛡️ 加強生存");
        focusReason = Tr(lang,
                         "Команда хрупкая — добирай HP, уклонение и сейв-реликвии, чтобы не вайпаться на боссах.",
                         "Squishy squad — add HP, evasion and defensive Antiques to avoid boss wipes.",
                         "队伍整体偏脆——多补生命、闪避与保命古董，防止首领团灭。",
                         "隊伍整體偏脆——多補生命、閃避與保命古董，防止首領團滅。");
    }

    bool needTank = allyTank <= 2;
    bool needDps = !needTank && allyDps <= 5;
    bool needSup = !needTank && !needDps && allySup <= 2;

    std::unordered_set<std::string> taken(cleanAllies.begin(), cleanAllies.end());
    if (!heroId.empty()) taken.insert(heroId);

    struct Rec { int sc; std::string hid; std::string why; };
    std::vector<Rec> recs;
    const json metaTiers = db.rules.value("hero_meta_tier", json::object());
    for (auto it = db.Heroes().begin(); it != db.Heroes().end(); ++it) {
        const std::string& hid = it.key();
        if (taken.count(hid)) continue;
        auto p = GetHeroProfile(db, hid, lang);
        std::string tLbl;
        int tBonus = 0;
        if (metaTiers.contains(hid)) {
            tLbl = PickRuleStr(metaTiers[hid], "label", lang, "");
            tBonus = metaTiers[hid].value("score", 0);
        }
        std::string pref = tLbl.empty() ? "" : ("[" + tLbl + "] ");
        int sc = tBonus;
        std::string why = pref + p.role;
        if (needTank && p.tank >= 3) {
            sc += 65 + p.aoe * 4 + p.dps * 3;
            why = pref + Tr(lang, "Закроет фронт (", "Anchors frontline (", "补足前排坦克（", "補足前排坦克（") + p.role + Tr(lang, ")", ")", "）", "）");
        } else if (needDps && (p.dps >= 3 || (p.dps >= 2 && p.aoe >= 3 && p.tank == 0))) {
            sc += 60 + p.dps * 5 + p.aoe * 4 + p.tank * 2;
            why = pref + Tr(lang, "Урон по боссам (", "Boss damage (", "强力首领输出（", "強力首領輸出（") + p.role + Tr(lang, ")", ")", "）", "）");
        } else if (needSup && p.sup >= 3) {
            sc += 55 + p.aoe * 3;
            why = pref + Tr(lang, "Хил и сейв команды (", "Team heal & saves (", "团队治疗保人（", "團隊治療保人（") + p.role + Tr(lang, ")", ")", "）", "）");
        } else {
            sc += p.tank * 5 + p.dps * 6 + p.aoe * 4 + p.sup * 3;
        }
        recs.push_back({sc, hid, why});
    }
    std::sort(recs.begin(), recs.end(), [](const Rec& a, const Rec& b) { return a.sc > b.sc; });
    json recJson = json::array();
    for (size_t i = 0; i < recs.size() && i < 3; i++) {
        const auto* h = db.FindHero(recs[i].hid);
        std::string hNm = h ? PickLoc(*h, "name", lang, recs[i].hid) : recs[i].hid;
        recJson.push_back({
            {"id", recs[i].hid},
            {"name", hNm},
            {"name_ru", hNm},
            {"cdn_image", (h && h->contains("cdn_image")) ? (*h)["cdn_image"] : json(nullptr)},
            {"reason", recs[i].why},
        });
    }

    json alliesDet = json::array();
    for (const auto& a : cleanAllies) {
        const auto* h = db.FindHero(a);
        std::string hNm = h ? PickLoc(*h, "name", lang, a) : a;
        alliesDet.push_back({
            {"id", a},
            {"name", hNm},
            {"name_ru", hNm},
            {"cdn_image", (h && h->contains("cdn_image")) ? (*h)["cdn_image"] : json(nullptr)},
            {"role", GetHeroProfile(db, a, lang).role},
        });
    }

    return {
        {"build_focus", buildFocus},
        {"focus_badge", focusBadge},
        {"focus_reason", focusReason},
        {"allies", alliesDet},
        {"team_stats", {
            {"tank", allyTank + (heroId.empty() ? 0 : myP.tank)},
            {"dps", allyDps + (heroId.empty() ? 0 : myP.dps)},
            {"aoe", allyAoe + (heroId.empty() ? 0 : myP.aoe)},
            {"support", allySup + (heroId.empty() ? 0 : myP.sup)},
        }},
        {"recommended_picks", recJson},
    };
}

json AdviseNextSkill(const GameDatabase& db, const std::string& heroId, const std::vector<int>& skillLevels,
                     const std::string& buildFocus, bool skillPointReady, Lang lang,
                     const SkillContext& ctx) {
    const json* hero = db.FindHero(heroId);
    if (!hero || !hero->contains("abilities") || !(*hero)["abilities"].is_array() || (*hero)["abilities"].size() < 4)
        return nullptr;

    int levels[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4 && i < (int)skillLevels.size(); i++) levels[i] = std::max(0, skillLevels[i]);
    int totalPts = levels[0] + levels[1] + levels[2] + levels[3];

    static const char* kKeys[4] = {"Q", "W", "E", "R"};
    auto keyIdx = [](const std::string& k) -> int {
        if (k == "Q") return 0;
        if (k == "W") return 1;
        if (k == "E") return 2;
        if (k == "R") return 3;
        return -1;
    };

    std::vector<std::string> baseOrder = {"Q", "W", "E"};
    std::vector<std::string> onePtEarly = {"Q", "W", "E"};
    json baseReasons = {
        {"Q", Tr(lang, "Основная способность для зачистки волн", "Primary waveclear ability", "主力清波技能", "主力清波技能")},
        {"W", Tr(lang, "Усиливает темп и урон в PvE", "Boosts PvE tempo and damage", "提升 PvE 节奏与伤害", "提升 PvE 節奏與傷害")},
        {"E", Tr(lang, "Ключевая пассивка/поддержка на скейл", "Key scaling passive / utility", "核心成长被动/辅助技", "核心成長被動/輔助技")},
        {"R", Tr(lang, "Ультимейт — качай сразу, как открывается", "Ultimate — level as soon as available", "终极技能——解锁立即升级", "終極技能——解鎖立即升級")},
    };
    if (db.rules.contains("hero_skill_plans") && db.rules["hero_skill_plans"].contains(heroId)) {
        const auto& pl = db.rules["hero_skill_plans"][heroId];
        auto mo = JsonStrVec(pl, buildFocus.c_str());
        if (mo.empty()) mo = JsonStrVec(pl, "balanced");
        if (mo.size() >= 3) baseOrder = mo;
        auto ope = JsonStrVec(pl, "one_point_early");
        if (!ope.empty()) onePtEarly = ope;
        json locR = PickRuleObj(pl, "reasons", lang);
        if (!locR.empty()) baseReasons = locR;
    }

    // Load per-hero skill functional tags & Valve Scepter/Shard mappings
    std::unordered_set<std::string> skillTags[4];
    std::vector<std::string> scepterSkills, shardSkills;
    if (db.rules.contains("hero_skill_profiles") && db.rules["hero_skill_profiles"].contains(heroId)) {
        const auto& hp = db.rules["hero_skill_profiles"][heroId];
        if (hp.contains("tags") && hp["tags"].is_object()) {
            for (int i = 0; i < 4; i++) {
                if (hp["tags"].contains(kKeys[i]) && hp["tags"][kKeys[i]].is_array()) {
                    for (const auto& t : hp["tags"][kKeys[i]])
                        if (t.is_string()) skillTags[i].insert(t.get<std::string>());
                }
            }
        }
        scepterSkills = JsonStrVec(hp, "scepter_skills");
        shardSkills = JsonStrVec(hp, "shard_skills");
    }

    // Multi-factor scoring for Q / W / E (+ dedicated reasons & drivers for Q/W/E/R)
    int score[4] = {0, 0, 0, 0};
    int baseRank[3] = {2, 2, 2};
    for (size_t i = 0; i < baseOrder.size() && i < 3; i++) {
        int idx = keyIdx(baseOrder[i]);
        if (idx >= 0 && idx < 3) {
            baseRank[idx] = (int)i;
            score[idx] += (i == 0 ? 24 : (i == 1 ? 12 : 0));
        }
    }

    struct DriverItem { int prio; std::string label; };
    std::vector<DriverItem> rawDrivers;
    std::vector<std::string> skillFactors[4];  // Ordered strongest-first factors per skill
    auto addFactor = [&](int idx, const std::string& note) {
        if (idx < 0 || idx > 3 || note.empty()) return;
        if (std::find(skillFactors[idx].begin(), skillFactors[idx].end(), note) == skillFactors[idx].end())
            skillFactors[idx].push_back(note);
    };

    // 1. Equipped Souvenirs (all 172 mapped: direct hero-specific, universal slot triggers, and mechanic tags!)
    bool ultAtLevel1 = false;
    bool ultMax4 = false;
    std::string ultSouvName;
    std::unordered_set<int> directSouvIdx;
    if (!ctx.owned_souvenirs.empty() && db.rules.contains("souvenir_skill_synergies") &&
        db.rules["souvenir_skill_synergies"].is_object()) {
        const auto& ssk = db.rules["souvenir_skill_synergies"];
        for (size_t si = 0; si < ctx.owned_souvenirs.size(); si++) {
            const std::string& sid = ctx.owned_souvenirs[si];
            if (!ssk.contains(sid) || !ssk[sid].is_object()) continue;
            const auto& entry = ssk[sid];
            const json* sObj = db.FindSouvenir(sid);
            std::string sNm = db.SouvenirName(sid, lang);
            bool isUniversal = entry.value("universal", false);

            // Guard hero-specific focus_skill so a flex souvenir never applies another hero's slot letter
            bool heroMatchesDirect = isUniversal;
            if (!heroMatchesDirect && sObj && sObj->contains("heroes_primary") && (*sObj)["heroes_primary"].is_array()) {
                const auto& hp = (*sObj)["heroes_primary"];
                if (hp.empty()) heroMatchesDirect = true;
                else {
                    for (const auto& h : hp)
                        if (h.is_string() && h.get<std::string>() == heroId) { heroMatchesDirect = true; break; }
                }
            } else if (!heroMatchesDirect) {
                heroMatchesDirect = true;
            }

            if (heroMatchesDirect && entry.value("ult_level_1", false)) {
                ultAtLevel1 = true;
                if (ultSouvName.empty()) ultSouvName = sNm;
            }
            if (heroMatchesDirect && entry.value("ult_max_4", false)) ultMax4 = true;

            int directHit = -1;
            std::string fsk = entry.value("focus_skill", "");
            if (heroMatchesDirect && !fsk.empty()) {
                int idx = keyIdx(fsk);
                if (idx >= 0 && idx < 3) {
                    int w = entry.value("weight", 52) + (si == 0 ? 8 : 0);
                    score[idx] += w;
                    directHit = idx;
                    directSouvIdx.insert(idx);
                    addFactor(idx, std::string(Tr(lang, "🏺 сувенир ", "🏺 souvenir ", "🏺 纪念品「", "🏺 紀念品「")) + sNm +
                                       Tr(lang, "", "", "」", "」"));
                    rawDrivers.push_back({100 + w, std::string("🏺 ") + sNm + " → " + fsk});
                } else if (idx == 3) {
                    directHit = 3;
                    directSouvIdx.insert(3);
                    bool isU1 = entry.value("ult_level_1", false);
                    addFactor(3, std::string(Tr(lang, "🏺 сувенир ", "🏺 souvenir ", "🏺 纪念品「", "🏺 紀念品「")) + sNm +
                                     (isU1 ? Tr(lang, " (ульта с 1-го ур.!)", " (ult at Lv.1!)", "」（1 级可学大招！）", "」（1 級可學大招！）")
                                           : Tr(lang, " усиливает ульту", " supercharges ult", "」强化大招", "」強化大招")));
                    rawDrivers.push_back({108, std::string("🏺 ") + sNm + " → R"});
                }
            }
            std::string sec = entry.value("secondary_skill", "");
            if (heroMatchesDirect && !sec.empty()) {
                int sidx = keyIdx(sec);
                if (sidx >= 0 && sidx < 3 && sidx != directHit) {
                    score[sidx] += 22;
                    addFactor(sidx, std::string(Tr(lang, "🏺 синергия с ", "🏺 synergy with ", "🏺 联动 ", "🏺 聯動 ")) + sNm);
                }
            }

            // Mechanic tag synergies (covers shared/universal souvenirs like Circlet, Keen Beacon, Katana, Hellchains, etc.)
            auto stags = JsonStrVec(entry, "skill_tags");
            if (!stags.empty()) {
                int baseW = entry.value("weight", 26);
                std::vector<std::string> hitKeys;
                for (int k = 0; k < 3; k++) {
                    if (k == directHit) continue;
                    int matchCnt = 0;
                    for (const auto& tg : stags) {
                        if (skillTags[k].count(tg)) matchCnt++;
                    }
                    if (matchCnt > 0) {
                        int bonus = (matchCnt >= (int)stags.size()) ? baseW : (baseW * 2) / 3;
                        if (si == 0) bonus += 4;
                        score[k] += bonus;
                        hitKeys.push_back(kKeys[k]);
                        addFactor(k, std::string(Tr(lang, "🏺 сувенир ", "🏺 souvenir ", "🏺 纪念品「", "🏺 紀念品「")) + sNm +
                                         Tr(lang, "", "", "」", "」"));
                    }
                }
                if (!hitKeys.empty() && directHit < 0) {
                    std::string ks;
                    for (size_t i = 0; i < hitKeys.size(); i++) { if (i) ks += "/"; ks += hitKeys[i]; }
                    rawDrivers.push_back({72 + baseW, std::string("🏺 ") + sNm + " → " + ks});
                }
            }
        }
        if (ultAtLevel1 && !ultSouvName.empty() && skillFactors[3].empty()) {
            addFactor(3, std::string("🏺 ") + ultSouvName +
                             Tr(lang, " открывает ульту с 1-го уровня", " unlocks ult at Lv.1", " 解锁 1 级大招", " 解鎖 1 級大招"));
            rawDrivers.push_back({105, std::string("🏺 ") + ultSouvName + " → R (Lv.1)"});
        }
    }

    // 2. Aghanim's Scepter & Aghanim's Shard (detected from HUD + inventory!)
    bool hasScepter = ctx.has_scepter;
    bool hasShard = ctx.has_shard;
    for (const auto& iid : ctx.inventory) {
        if (iid == "item_ultimate_scepter" || iid == "item_ultimate_scepter_2") hasScepter = true;
        if (iid == "item_aghanims_shard") hasShard = true;
    }
    if (hasScepter && !scepterSkills.empty()) {
        std::string ks;
        for (size_t i = 0; i < scepterSkills.size(); i++) {
            int idx = keyIdx(scepterSkills[i]);
            if (idx < 0) continue;
            if (!ks.empty()) ks += "/";
            ks += kKeys[idx];
            if (idx < 3) score[idx] += (i == 0 ? 34 : 22);
            addFactor(idx, Tr(lang, "🔮 Aghanim's Scepter апает этот скилл", "🔮 upgraded by Aghanim's Scepter", "🔮 阿哈利姆神杖强化", "🔮 阿哈利姆神杖強化"));
        }
        if (!ks.empty()) rawDrivers.push_back({96, std::string("🔮 Scepter → ") + ks});
    }
    if (hasShard && !shardSkills.empty()) {
        std::string ks;
        for (size_t i = 0; i < shardSkills.size(); i++) {
            int idx = keyIdx(shardSkills[i]);
            if (idx < 0) continue;
            if (!ks.empty()) ks += "/";
            ks += kKeys[idx];
            if (idx < 3) score[idx] += (i == 0 ? 26 : 16);
            addFactor(idx, Tr(lang, "💎 Aghanim's Shard апает этот скилл", "💎 upgraded by Aghanim's Shard", "💎 阿哈利姆魔晶强化", "💎 阿哈利姆碎晶強化"));
        }
        if (!ks.empty()) rawDrivers.push_back({88, std::string("💎 Shard → ") + ks});
    }

    if (ctx.difficulty >= 4) {
        const int weight = 4 * (std::min(6, ctx.difficulty) - 3);
        auto reason = Tr(lang, "Выживаемость на высокой сложности", "Survival on high difficulty", "高难度生存能力", "高難度生存能力");
        bool relevant = false;
        for (int k = 0; k < 3; ++k)
            if (skillTags[k].count("heal") || skillTags[k].count("tank")) {
                score[k] += weight;
                addFactor(k, reason);
                relevant = true;
            }
        if (relevant) rawDrivers.push_back({67, reason});
    }
    // 3. Equipped Items & Wishlist Build Direction
    double invMagic = 0.0, invAttack = 0.0, invTankHeal = 0.0, invCdrAoe = 0.0;
    std::vector<std::pair<int, std::string>> magicNames, attackNames, tankNames, cdrNames;
    auto pushAxisItem = [&](std::vector<std::pair<int, std::string>>& vec, int w, const std::string& iid) {
        std::string nm = db.ItemName(iid, lang);
        for (const auto& p : vec) if (p.second == nm) return;
        vec.push_back({w, nm});
    };
    if (db.rules.contains("item_build_axes") && db.rules["item_build_axes"].is_object()) {
        const auto& axes = db.rules["item_build_axes"];
        auto applyItems = [&](const std::vector<std::string>& items, double mult, bool recordNames) {
            for (const auto& iid : items) {
                if (!axes.contains(iid) || !axes[iid].is_object()) continue;
                const auto& ax = axes[iid];
                int wm = ax.value("magic", 0);
                int wa = ax.value("attack", 0);
                int wt = ax.value("tank_heal", 0);
                int wc = ax.value("cdr_aoe", 0);
                invMagic += wm * mult;
                invAttack += wa * mult;
                invTankHeal += wt * mult;
                invCdrAoe += wc * mult;
                if (recordNames) {
                    if (wm >= 2) pushAxisItem(magicNames, wm, iid);
                    if (wa >= 2) pushAxisItem(attackNames, wa, iid);
                    if (wt >= 2) pushAxisItem(tankNames, wt, iid);
                    if (wc >= 2) pushAxisItem(cdrNames, wc, iid);
                }
            }
        };
        applyItems(ctx.inventory, 1.0, true);
        // Unowned explicit wishlist items give gentle forward alignment
        std::unordered_set<std::string> invSet(ctx.inventory.begin(), ctx.inventory.end());
        std::vector<std::string> unownedWish;
        for (const auto& w : ctx.wishlist_items) if (!invSet.count(w)) unownedWish.push_back(w);
        applyItems(unownedWish, 0.4, false);
        std::unordered_set<std::string> counted(invSet);
        counted.insert(unownedWish.begin(), unownedWish.end());
        std::vector<std::string> planned;
        for (const auto& id : ctx.target_build_ids)
            if (counted.insert(id).second) planned.push_back(id);
        applyItems(planned, 0.25, false);
    }

    auto top2Names = [](std::vector<std::pair<int, std::string>>& v) -> std::string {
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::string out;
        for (size_t i = 0; i < v.size() && i < 2; i++) {
            if (i) out += ", ";
            out += v[i].second;
        }
        return out;
    };

    if (invMagic >= 2.0) {
        int b = std::min(28, (int)std::lround(invMagic * 4.0));
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("magic")) {
                score[k] += b + (skillTags[k].count("aoe") ? 3 : 0);
            }
        }
    }
    if (invCdrAoe >= 2.0) {
        int b = std::min(22, (int)std::lround(invCdrAoe * 4.0));
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("cast_spam") || skillTags[k].count("aoe")) {
                score[k] += b;
            }
        }
    }
    if (invAttack >= 2.0) {
        int b = std::min(28, (int)std::lround(invAttack * 4.0));
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("attack")) score[k] += b;
        }
    }
    if (invTankHeal >= 3.0) {
        int bh = std::min(22, (int)std::lround(invTankHeal * 3.0));
        int bt = std::min(15, (int)std::lround(invTankHeal * 2.0));
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("heal")) score[k] += bh;
            else if (skillTags[k].count("tank")) score[k] += bt;
        }
    }

    std::string buildStyle = "balanced";
    if (invMagic >= invAttack + 1.5 && (invMagic >= 2.5 || invCdrAoe >= 3.0)) {
        buildStyle = "magic";
        std::string ex = !magicNames.empty() ? top2Names(magicNames) : top2Names(cdrNames);
        std::string lbl = std::string(Tr(lang, "📦 Маг/КДР-айтемы", "📦 Spell/CDR items", "📦 法系/冷却装", "📦 法系/冷卻裝")) +
                          (ex.empty() ? "" : (" (" + ex + ")"));
        rawDrivers.push_back({76, lbl});
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("magic") || skillTags[k].count("cast_spam")) addFactor(k, lbl);
        }
    } else if (invAttack >= invMagic + 1.5 && invAttack >= 2.5) {
        buildStyle = "physical";
        std::string ex = top2Names(attackNames);
        std::string lbl = std::string(Tr(lang, "📦 Физ-айтемы", "📦 Right-click items", "📦 物理输出装", "📦 物理輸出裝")) +
                          (ex.empty() ? "" : (" (" + ex + ")"));
        rawDrivers.push_back({76, lbl});
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("attack")) addFactor(k, lbl);
        }
    } else if (invCdrAoe >= 3.0) {
        buildStyle = "magic";
        std::string ex = top2Names(cdrNames);
        std::string lbl = std::string(Tr(lang, "📦 КДР/АоЕ-айтемы", "📦 CDR/AoE items", "📦 冷却/范围装", "📦 冷卻/範圍裝")) +
                          (ex.empty() ? "" : (" (" + ex + ")"));
        rawDrivers.push_back({74, lbl});
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("cast_spam") || skillTags[k].count("aoe")) addFactor(k, lbl);
        }
    } else if (invTankHeal >= 4.0) {
        buildStyle = "tank";
        std::string ex = top2Names(tankNames);
        std::string lbl = std::string(Tr(lang, "📦 Танк/Хил-айтемы", "📦 Tank/Heal items", "📦 坦克/治疗装", "📦 坦克/治療裝")) +
                          (ex.empty() ? "" : (" (" + ex + ")"));
        rawDrivers.push_back({70, lbl});
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("heal") || skillTags[k].count("tank")) addFactor(k, lbl);
        }
    }

    // 4. Upgrades («Улучшения»): Strange Exchange 8x8 branches + Selected Build Type + Skill Augments!
    int spNodes = 0, atkNodes = 0, survNodes = 0;
    int spPower = 0, atkPower = 0;
    const json* blessNodes = (db.Blessings().is_object() && db.Blessings().contains("nodes") && db.Blessings()["nodes"].is_object())
                                 ? &db.Blessings()["nodes"] : nullptr;
    for (const auto& nid : ctx.meta_unlocked) {
        if (!blessNodes) break;
        auto it = blessNodes->find(nid);
        if (it == blessNodes->end()) continue;
        auto branch = it->value("branch", "");
        int tier = it->value("tier", 1);
        if (branch == "spells") {
            ++spNodes;
            spPower += tier == 8 ? 3 : (tier == 4 || tier == 6 ? 2 : 1);
        } else if (branch == "attack") {
            ++atkNodes;
            atkPower += tier == 8 ? 3 : (tier == 4 ? 2 : 1);
        } else if (branch == "survival")
            ++survNodes;
    }
    if (spNodes >= 2 && spPower >= atkPower + 2) {
        int b = std::min(18, (spPower - atkPower) * 2 + 4);
        std::string lbl = std::string(Tr(lang, "⚙️ Улучшения: Заклинания ", "⚙️ Upgrades: Spells ", "⚙️ 强化树：法术 ", "⚙️ 強化樹：法術 ")) +
                          std::to_string(spNodes) + "/8";
        rawDrivers.push_back({64, lbl});
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("magic") || skillTags[k].count("cast_spam")) {
                score[k] += b;
                addFactor(k, lbl);
            }
        }
        if (buildStyle == "balanced") buildStyle = "magic";
    } else if (atkNodes >= 2 && atkPower >= spPower + 2) {
        int b = std::min(18, (atkPower - spPower) * 2 + 4);
        std::string lbl = std::string(Tr(lang, "⚙️ Улучшения: Атака ", "⚙️ Upgrades: Attack ", "⚙️ 强化树：攻击 ", "⚙️ 強化樹：攻擊 ")) +
                          std::to_string(atkNodes) + "/8";
        rawDrivers.push_back({64, lbl});
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("attack")) {
                score[k] += b;
                addFactor(k, lbl);
            }
        }
        if (buildStyle == "balanced") buildStyle = "physical";
    }
    if (survNodes >= 4) {
        for (int k = 0; k < 3; k++) {
            if (skillTags[k].count("tank") || skillTags[k].count("heal")) score[k] += 8;
        }
    }

    // Explicit build type override from Cogs/Upgrades tab
    if (!ctx.meta_build_type.empty() && ctx.meta_build_type != "auto" && ctx.meta_build_type != "hybrid") {
        if (ctx.meta_build_type == "magic") {
            for (int k = 0; k < 3; k++) if (skillTags[k].count("magic") || skillTags[k].count("cast_spam")) score[k] += 14;
            buildStyle = "magic";
        } else if (ctx.meta_build_type == "physical") {
            for (int k = 0; k < 3; k++) if (skillTags[k].count("attack")) score[k] += 14;
            buildStyle = "physical";
        } else if (ctx.meta_build_type == "tank") {
            for (int k = 0; k < 3; k++) if (skillTags[k].count("tank") || skillTags[k].count("heal")) score[k] += 14;
            buildStyle = "tank";
        } else if (ctx.meta_build_type == "support") {
            for (int k = 0; k < 3; k++) if (skillTags[k].count("heal") || skillTags[k].count("ally_buff")) score[k] += 16;
            buildStyle = "support";
        }
    }

    // Skill-specific Augment boosts (user 1-tap pins + auto-detected +level pips on HUD!)
    std::vector<std::string> boostedClean;
    std::unordered_set<int> boostedIdx;
    auto registerBoost = [&](int idx, bool fromHudLvl) {
        if (idx < 0 || idx > 3 || boostedIdx.count(idx)) return;
        boostedIdx.insert(idx);
        boostedClean.push_back(kKeys[idx]);
        if (idx < 3) score[idx] += 40;
        std::string fNote = fromHudLvl
                                ? Tr(lang, "✨ Примочка +уровень скилла", "✨ +Level Skill Augment", "✨ 技能等级强化", "✨ 技能等級強化")
                                : Tr(lang, "✨ Отмечена примочка на этот скилл", "✨ Pinned Skill Augment", "✨ 已标记技能强化", "✨ 已標記技能強化");
        addFactor(idx, fNote);
        rawDrivers.push_back({115, std::string(Tr(lang, "✨ Примочка → ", "✨ Augment → ", "✨ 强化 → ", "✨ 強化 → ")) + kKeys[idx]});
    };
    for (const auto& rawK : ctx.skill_augment_boosts) {
        std::string u = rawK;
        for (char& c : u) c = (char)std::toupper((unsigned char)c);
        registerBoost(keyIdx(u), false);
    }
    for (int i = 0; i < 3; i++) {
        if (levels[i] > 4) registerBoost(i, true);
    }
    if (levels[3] > 3 && !ultMax4) registerBoost(3, true);

    // Sort Q / W / E by final composite score (stable tie-break by hero base plan)
    std::vector<int> orderIdx = {0, 1, 2};
    std::sort(orderIdx.begin(), orderIdx.end(), [&](int a, int b) {
        if (score[a] != score[b]) return score[a] > score[b];
        return baseRank[a] < baseRank[b];
    });
    std::vector<std::string> maxOrder = {kKeys[orderIdx[0]], kKeys[orderIdx[1]], kKeys[orderIdx[2]]};

    // Adapt early value points: strongly boosted #1 skill ALWAYS opens at Level 1!
    bool strongTopFocus = (score[orderIdx[0]] >= score[orderIdx[1]] + 22) ||
                          directSouvIdx.count(orderIdx[0]) > 0 || boostedIdx.count(orderIdx[0]) > 0;
    if (strongTopFocus) {
        onePtEarly.erase(std::remove(onePtEarly.begin(), onePtEarly.end(), maxOrder[0]), onePtEarly.end());
        onePtEarly.insert(onePtEarly.begin(), maxOrder[0]);
    }

    // Deduplicate & sort driver badges (top 5 most impactful)
    std::sort(rawDrivers.begin(), rawDrivers.end(), [](const DriverItem& a, const DriverItem& b) { return a.prio > b.prio; });
    json driversJson = json::array();
    std::unordered_set<std::string> seenDrv;
    for (const auto& d : rawDrivers) {
        if (driversJson.size() >= 5) break;
        if (seenDrv.insert(d.label).second) driversJson.push_back(d.label);
    }

    json abStatus = json::array();
    bool allMaxed = true;
    for (int i = 0; i < 4; i++) {
        const auto& ab = (*hero)["abilities"][i];
        int baseMx = ab.value("max_level", i == 3 ? 3 : 4);
        if (i == 3 && ultMax4) baseMx = std::max(baseMx, 4);
        int mx = std::max(baseMx, levels[i]);
        int rk = std::min(mx, levels[i]);
        if (rk < baseMx) allMaxed = false;
        std::string abNm = PickLoc(ab, "name", lang, ab.value("id", ""));
        abStatus.push_back({
            {"id", ab.value("id", "")},
            {"key", ab.value("key", kKeys[i])},
            {"name", abNm},
            {"name_ru", abNm},
            {"cdn_image", ab.contains("cdn_image") ? ab["cdn_image"] : json(nullptr)},
            {"rank", rk},
            {"max", mx},
            {"boosted", boostedIdx.count(i) > 0},
        });
    }

    std::string orderSum = "R > " + maxOrder[0] + " > " + maxOrder[1] + " > " + maxOrder[2];
    std::string topSkillName = abStatus[orderIdx[0]].value("name", maxOrder[0]);

    if (allMaxed) {
        std::string maxReason = std::string(Tr(lang,
                                               "Все 4 способности на максимуме! Дальше качаются атрибуты; лови примочки «+уровень / КД» на ",
                                               "All 4 abilities maxed! Further levels grant stats; hunt +Level / CDR augments for ",
                                               "4 个核心技能已满级！后续升级自动加属性，优先给 ",
                                               "4 個核心技能已滿級！後續升級自動加屬性，優先給 ")) +
                                topSkillName + " (" + orderSum + ")" +
                                Tr(lang, ".", ".", " 叠「+等级 / 冷却」强化。", " 疊「+等級 / 冷卻」強化。");
        return {
            {"all_maxed", true}, {"skill_point_ready", skillPointReady}, {"next_key", nullptr},
            {"primary_key", maxOrder[0]},
            {"next_ability", nullptr},
            {"reason", maxReason},
            {"order_summary", orderSum},
            {"drivers", driversJson},
            {"boosted_skills", boostedClean},
            {"has_scepter", hasScepter},
            {"has_shard", hasShard},
            {"build_style", buildStyle},
            {"abilities", abStatus},
            {"hero_level_est", std::max(15, totalPts)},
        };
    }

    int nextLvl = totalPts + 1;
    int rRank = abStatus[3]["rank"].get<int>();
    int rBaseMax = ultMax4 ? 4 : 3;
    bool rAllowed = ultAtLevel1
                        ? ((rRank == 0) || (rRank == 1 && nextLvl >= 6) || (rRank == 2 && nextLvl >= 12) || (rRank == 3 && nextLvl >= 15))
                        : ((rRank == 0 && nextLvl >= 6) || (rRank == 1 && nextLvl >= 12) || (rRank == 2 && nextLvl >= 15));
    int basicCap = std::min(4, (nextLvl + 1) / 2);

    auto canUpgrade = [&](int idx) -> bool {
        if (idx < 0 || idx > 3) return false;
        return !ctx.has_upgradeable_mask || ctx.skill_upgradeable[idx];
    };

    std::string chosenKey;
    if (rAllowed && rRank < rBaseMax && canUpgrade(3)) {
        chosenKey = "R";
    } else {
        // When #1 skill is heavily supercharged by a souvenir/augment/Scepter, rush rank 2 at Lv.3 right after taking #2 at Lv.2!
        bool rushTopAt3 = (nextLvl == 3) && strongTopFocus &&
                          abStatus[orderIdx[0]]["rank"].get<int>() == 1 &&
                          abStatus[orderIdx[1]]["rank"].get<int>() >= 1;
        if (!rushTopAt3 && nextLvl <= 4) {
            for (const auto& k : onePtEarly) {
                int idx = keyIdx(k);
                if (idx >= 0 && canUpgrade(idx) && abStatus[idx]["rank"].get<int>() == 0) { chosenKey = k; break; }
            }
        }
        if (chosenKey.empty()) {
            for (const auto& k : maxOrder) {
                int idx = keyIdx(k);
                if (idx >= 0 && canUpgrade(idx) && abStatus[idx]["rank"].get<int>() < std::min(4, basicCap)) {
                    chosenKey = k; break;
                }
            }
        }
        if (chosenKey.empty()) {
            for (const auto& k : maxOrder) {
                int idx = keyIdx(k);
                if (idx >= 0 && canUpgrade(idx) && abStatus[idx]["rank"].get<int>() < 4) { chosenKey = k; break; }
            }
            if (chosenKey.empty() && rRank < rBaseMax && canUpgrade(3)) chosenKey = "R";
        }
        if (chosenKey.empty() && ctx.has_upgradeable_mask) {
            // Respect actual visible HUD '+' buttons above all else so we never point at a locked skill!
            for (const auto& k : maxOrder) {
                int idx = keyIdx(k);
                if (idx >= 0 && canUpgrade(idx)) { chosenKey = k; break; }
            }
            if (chosenKey.empty() && canUpgrade(3)) chosenKey = "R";
        }
    }

    int ci = chosenKey.empty() ? 0 : keyIdx(chosenKey);
    if (ci < 0 || ci > 3) ci = 0;
    const json& chosenAb = abStatus[ci];
    std::string ck = chosenAb["key"].get<std::string>();
    int nextRank = std::min(chosenAb["max"].get<int>(), chosenAb["rank"].get<int>() + 1);

    // Compose rich, transparent explanation combining active build drivers + hero skill role
    std::string baseWhy = baseReasons.value(ck, std::string(Tr(lang, "Лучший прирост силы на текущем уровне.",
                                                               "Strongest power spike at your current level.",
                                                               "当前等级收益最高的技能。",
                                                               "目前等級收益最高的技能。")));
    std::string finalWhy = baseWhy;
    if (!skillFactors[ci].empty()) {
        std::string sep = (lang == Lang::ZhCn || lang == Lang::ZhTw) ? " + " : " + ";
        std::string fStr;
        for (size_t i = 0; i < skillFactors[ci].size() && i < 2; i++) {
            if (i) fStr += sep;
            fStr += skillFactors[ci][i];
        }
        if (ci == orderIdx[0] && score[ci] >= 55) {
            finalWhy = std::string(Tr(lang, "Приоритет #1 (", "Top priority (", "首选主升（", "首選主升（")) +
                       fStr + Tr(lang, ") — ", ") — ", "）——", "）——") + baseWhy;
        } else {
            finalWhy = fStr + Tr(lang, " — ", " — ", "——", "——") + baseWhy;
        }
    }

    return {
        {"all_maxed", false},
        {"primary_key", maxOrder[0]},
        {"skill_point_ready", skillPointReady},
        {"next_key", ck},
        {"next_rank", nextRank},
        {"next_ability", chosenAb},
        {"reason", finalWhy},
        {"order_summary", orderSum},
        {"drivers", driversJson},
        {"boosted_skills", boostedClean},
        {"has_scepter", hasScepter},
        {"has_shard", hasShard},
        {"build_style", buildStyle},
        {"abilities", abStatus},
        {"hero_level_est", std::max(1, totalPts + (skillPointReady ? 1 : 0))},
    };
}

// --- Full Local Advice Dispatcher ---

json BuildLocalAdvice(const LocalDetection& det, const GameDatabase& db, const json& previous,
                      const std::string& scanId, const std::string& captureSource,
                      int capW, int capH, bool hasSavedImage, Lang lang,
                      const std::vector<std::string>& metaUnlocked, const std::string& metaBuildType,
                      const CollectionStore* collection) {
    const bool huntMode = (collection != nullptr && collection->HuntMode());
    const bool newMatch = RunStateStore::NewMatch(previous, det.hero_id, det.skill_levels, det.inventory_ids.size(), det.gold);
    json clean = newMatch ? RunStateStore::DefaultState() : json(nullptr);
    if (newMatch) clean["difficulty"] = previous.value("difficulty", 1);
    const json& runState = newMatch ? clean : previous;
    std::string heroId = !det.hero_id.empty() ? det.hero_id : runState.value("hero_id", "");
    std::vector<std::string> inventory = !det.inventory_ids.empty() ? det.inventory_ids : JsonStrVec(runState, "inventory");
    std::vector<std::string> ownedSouvs = JsonStrVec(runState, "owned_souvenirs");
    for (const auto& sid : det.owned_souvenir_ids) {
        if (std::find(ownedSouvs.begin(), ownedSouvs.end(), sid) == ownedSouvs.end()) ownedSouvs.push_back(sid);
    }

    std::vector<std::string> mergedAllies;
    for (const auto& a : det.ally_ids) {
        if (!a.empty() && a != heroId && db.FindHero(a) && std::find(mergedAllies.begin(), mergedAllies.end(), a) == mergedAllies.end())
            mergedAllies.push_back(a);
    }
    for (const auto& a : JsonStrVec(runState, "allies")) {
        if (!a.empty() && a != heroId && db.FindHero(a) && std::find(mergedAllies.begin(), mergedAllies.end(), a) == mergedAllies.end())
            mergedAllies.push_back(a);
    }
    if (mergedAllies.size() > 3) mergedAllies.resize(3);

    json draftAnalysis = AnalyzeDraft(db, heroId, mergedAllies, lang);
    std::string buildFocus = draftAnalysis.value("build_focus", "balanced");

    int gold = det.gold;
    int lives = det.lives >= 0 ? det.lives : (runState.contains("lives") && runState["lives"].is_number_integer() ? runState["lives"].get<int>() : -1);

    std::unordered_set<std::string> banned = db.trash_items;
    for (const auto& b : JsonStrVec(runState, "banned_items")) banned.insert(b);

    std::vector<std::string> wishlistItems;
    std::unordered_set<std::string> wishlistSet;
    for (const auto& w : JsonStrVec(runState, "wishlist_items")) {
        if (!banned.count(w)) { wishlistItems.push_back(w); wishlistSet.insert(w); }
    }
    std::unordered_set<std::string> wishlistSouvs;
    for (const auto& ws : JsonStrVec(runState, "wishlist_souvenirs")) wishlistSouvs.insert(ws);

    bool consumedScepter = (!det.hero_id.empty() ? det.has_scepter : runState.value("has_scepter", false)) &&
        std::find(inventory.begin(), inventory.end(), "item_ultimate_scepter") == inventory.end();
    if (consumedScepter) std::erase(wishlistItems, "item_ultimate_scepter");
    json targetBuild = BuildTarget6Slots(db, heroId, inventory, runState, det.shop_columns, buildFocus, ownedSouvs, lang, consumedScepter);
    std::vector<std::string> targetIds;
    for (const auto& s : targetBuild) if (s.contains("id") && s["id"].is_string()) targetIds.push_back(s["id"].get<std::string>());
    std::unordered_set<std::string> targetSet(targetIds.begin(), targetIds.end());

    json tbPlan = db.ComputeWishlistPlan(targetIds, inventory, heroId, lang);
    json tbWatch = tbPlan.value("watch_map", json::object());
    json wishPlan = db.ComputeWishlistPlan(wishlistItems, inventory, heroId, lang);
    json wishWatch = wishPlan.value("watch_map", json::object());

    // Merge skill levels & HUD Aghs/Shard with runState fallback so modals/cutscenes never wipe skill progress!
    std::vector<int> mergedSkillLevels = det.skill_levels;
    if (mergedSkillLevels.size() < 4 && runState.contains("skill_levels") && runState["skill_levels"].is_array()) {
        mergedSkillLevels.clear();
        for (const auto& x : runState["skill_levels"])
            if (x.is_number_integer()) mergedSkillLevels.push_back(x.get<int>());
    }
    bool mergedSkillReady = det.skill_levels.size() >= 4 ? det.skill_point_ready : runState.value("skill_point_ready", false);
    bool hasScepter = !det.hero_id.empty() ? det.has_scepter : runState.value("has_scepter", false);
    bool hasShard = !det.hero_id.empty() ? det.has_shard : runState.value("has_shard", false);
    for (const auto& iid : inventory) {
        if (iid == "item_ultimate_scepter" || iid == "item_ultimate_scepter_2") hasScepter = true;
        if (iid == "item_aghanims_shard") hasShard = true;
    }

    SkillContext skCtx;
    skCtx.owned_souvenirs = ownedSouvs;
    skCtx.difficulty = runState.value("difficulty", 1);
    skCtx.inventory = inventory;
    skCtx.target_build_ids = targetIds;
    skCtx.wishlist_items = wishlistItems;
    skCtx.has_scepter = hasScepter;
    skCtx.has_shard = hasShard;
    skCtx.meta_unlocked = metaUnlocked;
    skCtx.meta_build_type = metaBuildType;
    skCtx.skill_augment_boosts = JsonStrVec(runState, "skill_augment_boosts");
    skCtx.has_upgradeable_mask = det.has_skill_upgradeable;
    skCtx.skill_upgradeable = det.skill_upgradeable;

    json skillAdvice = AdviseNextSkill(db, heroId, mergedSkillLevels, buildFocus, mergedSkillReady, lang, skCtx);
    const json* hero = db.FindHero(heroId);
    std::string heroName = hero ? PickLoc(*hero, "name", lang, heroId) : Tr(lang, "Герой", "Hero", "英雄", "英雄");

    std::unordered_set<std::string> heroPoolSet;
    if (hero) {
        for (const auto& x : hero->value("pool_antiques", json::array())) heroPoolSet.insert(x.get<std::string>());
        for (const auto& x : hero->value("pool_items", json::array())) heroPoolSet.insert(x.get<std::string>());
    }
    const auto globalSouvCtx = AnalyzeOwnedSouvenirs(db, ownedSouvs, heroPoolSet, banned);

    std::vector<std::string> antNames;
    for (const auto& s : targetBuild) if (s.value("is_antique", false) && antNames.size() < 3) antNames.push_back(s.value("name", ""));
    if (antNames.empty()) {
        for (size_t i = 0; i < targetBuild.size() && i < 3; i++) antNames.push_back(targetBuild[i].value("name", ""));
    }
    std::string aghsHint;
    if (globalSouvCtx.wants_shard && !hasShard) {
        aghsHint = Tr(lang, " + 💎 Шард (0 слотов!)", " + 💎 Shard (0 slots!)", " + 💎 魔晶（不占格子！）", " + 💎 碎晶（不佔格子！）");
    } else if ((globalSouvCtx.wants_aghs || IsAghsSTierHero(db, heroId)) && !hasScepter) {
        aghsHint = Tr(lang, " + 🔮 Аганим", " + 🔮 Aghs", " + 🔮 A杖", " + 🔮 A杖");
    }
    std::string longTermPlan = draftAnalysis.value("focus_badge", "") + ": " + JoinComma(antNames) + aghsHint + ". " +
        (ownedSouvs.size() == 1
             ? (std::string(Tr(lang, "Надет ", "Equipped ", "已装备 ", "已裝備 ")) + db.SouvenirName(ownedSouvs[0], lang) +
                Tr(lang, " — сравни его усиления с примочками ключевых навыков.", " — compare its upgrades with core ability augments.", "——比较纪念品与核心技能的强化。", "——比較紀念品與核心技能的強化。"))
             : (!ownedSouvs.empty()
                    ? (std::string(Tr(lang, "Сборка адаптирована под сувениры (", "Build adapted to souvenirs (", "出装已围绕纪念品（", "出裝已圍繞紀念品（")) +
                       db.SouvenirName(ownedSouvs[0], lang) + Tr(lang, ")!", ")!", "）调整！", "）調整！"))
                    : draftAnalysis.value("focus_reason", "")));

    std::vector<std::string> targetSouvs;
    for (size_t i = 0; i < ownedSouvs.size() && i < 2; i++) targetSouvs.push_back(db.SouvenirName(ownedSouvs[i], lang));
    if (ownedSouvs.size() == 1) {
        int totA = 0;
        std::vector<std::string> augLines;
        FormatOwnedSouvenirAugments(db, ownedSouvs, lang, totA, augLines);
        if (totA > 0 && !augLines.empty())
            targetSouvs.push_back(std::string(Tr(lang, "Примочка: ", "Augment: ", "强化：", "強化：")) + augLines[0]);
    }
    if (hero) {
        std::vector<std::string> prioSouvs;
        if (db.rules.contains("hero_s_tier_souvenirs") && db.rules["hero_s_tier_souvenirs"].contains(heroId))
            for (const auto& x : db.rules["hero_s_tier_souvenirs"][heroId]) prioSouvs.push_back(x.get<std::string>());
        for (const auto& x : hero->value("pool_souvenirs", json::array())) prioSouvs.push_back(x.get<std::string>());
        for (const auto& sid : prioSouvs) {
            if (!db.FindSouvenir(sid)) continue;
            std::string nm = db.SouvenirName(sid, lang);
            if (std::find(targetSouvs.begin(), targetSouvs.end(), nm) == targetSouvs.end() && targetSouvs.size() < 3)
                targetSouvs.push_back(nm);
        }
    }
    std::unordered_set<std::string> heroSTierSouvs;
    std::string heroFirstSTierSouv;
    if (db.rules.contains("hero_s_tier_souvenirs") && db.rules["hero_s_tier_souvenirs"].contains(heroId)) {
        for (const auto& x : db.rules["hero_s_tier_souvenirs"][heroId]) {
            std::string sid = x.get<std::string>();
            if (heroFirstSTierSouv.empty()) heroFirstSTierSouv = sid;
            heroSTierSouvs.insert(sid);
        }
    }
    const json univSouvs = db.rules.value("universal_meta_souvenirs", json::object());

    std::string actionMode = "SKIP_AND_SAVE";
    std::string headline, summary, rerollReason;
    json topPick = nullptr;
    bool shouldReroll = false;
    json offers = json::array();
    json nextSteps = json::array();
    json pinAdvice = json::array();

    if (det.screen_type == "shop") {
        int discount = 22, lifePrice = 700;
        if (db.Blessings().is_object() && db.Blessings().contains("nodes") && db.Blessings()["nodes"].is_object()) {
            const auto& nodes = db.Blessings().at("nodes");
            for (const auto& id : std::set<std::string>(metaUnlocked.begin(), metaUnlocked.end())) {
                if (!nodes.contains(id)) continue;
                const auto& n = nodes.at(id);
                if (id.starts_with("discount_amount_")) discount += (int)n.value("value", 0.0);
                if (id == "life_cost_1") lifePrice = lifePrice * (100 - (int)n.value("value", 0.0)) / 100;
            }
        }
        if (det.shop_life_price > 0) lifePrice = det.shop_life_price;
        auto discountText = [&](const char* ru, const char* en, const char* cn, const char* tw) {
            std::string text = Tr(lang, ru, en, cn, tw);
            auto at = text.find("{discount}");
            if (at != std::string::npos) text.replace(at, 10, std::to_string(discount));
            return text;
        };
        auto discounted = [discount](int base) {
            return (int)std::nearbyint(base * (100 - std::clamp(discount, 0, 100)) / 100.0);
        };
        auto permanent = [&](const std::string& id) {
            const bool consumedScepter = hasScepter && !std::count(inventory.begin(), inventory.end(), "item_ultimate_scepter");
            return (id == "item_aghanims_shard" && hasShard) ||
                   ((id == "item_ultimate_scepter" || id == "item_ultimate_scepter_2") && consumedScepter);
        };
        bool invFull = inventory.size() >= 6;
        std::unordered_set<std::string> invSet(inventory.begin(), inventory.end());
        int ownedSurvCnt = 0;
        bool hasAnyBoot = false;
        bool hasCompletedBoot = false;
        for (const auto& x : inventory) {
            if (db.survival_core_items.count(x)) ownedSurvCnt++;
            if (db.boot_items.count(x)) {
                hasAnyBoot = true;
                const auto* bi = db.FindItem(x);
                if (bi && bi->value("total_cost", 0) >= 2000) hasCompletedBoot = true;
            }
        }
        auto upgradesOwnedBoot = [&](const std::string& targetId) -> bool {
            if (targetId.empty() || !db.boot_items.count(targetId)) return false;
            const json* bt = db.FindItem(targetId);
            if (!bt || !bt->contains("recipe") || !(*bt)["recipe"].is_object()) return false;
            const auto& rec = (*bt)["recipe"];
            auto hasOwnedBootIn = [&](const json& arr) -> bool {
                if (!arr.is_array()) return false;
                for (const auto& cv : arr) {
                    if (!cv.is_string()) continue;
                    std::string cid = cv.get<std::string>();
                    if (invSet.count(cid) && db.boot_items.count(cid)) return true;
                }
                return false;
            };
            if (rec.contains("variants") && rec["variants"].is_array()) {
                for (const auto& v : rec["variants"])
                    if (hasOwnedBootIn(v)) return true;
            }
            return hasOwnedBootIn(rec.value("components", json::array()));
        };
        std::unordered_set<std::string> unownedWishSet, unownedTargetSet;
        std::vector<std::string> prefChainTargets;
        for (const auto& w : wishlistItems) {
            if (!invSet.count(w)) { unownedWishSet.insert(w); prefChainTargets.push_back(w); }
        }
        for (const auto& t : targetIds) {
            if (!invSet.count(t)) { unownedTargetSet.insert(t); prefChainTargets.push_back(t); }
        }

        bool isMeleeFront = GetHeroProfile(db, heroId, lang).tank >= 2;
        auto souvCtx = AnalyzeOwnedSouvenirs(db, ownedSouvs, heroPoolSet, banned);
        bool heroAghsSTier = !hasScepter && IsAghsSTierHero(db, heroId);
        int ownedLateCoreCnt = 0;
        std::string bestSellName;
        int bestSellRank = 1 << 30;  // lower = better candidate to sell when 6/6 slots are full
        for (const auto& iid : inventory) {
            const json* itObj = db.FindItem(iid);
            int c = itObj ? itObj->value("total_cost", 0) : 0;
            if (c >= 3500) ownedLateCoreCnt++;
            if (iid == "item_precious_egg") continue;  // Never suggest selling the team-gold egg!
            bool isCoreGoal = targetSet.count(iid) > 0 || wishlistSet.count(iid) > 0;
            bool isNeededComp = tbWatch.contains(iid) || wishWatch.contains(iid);
            if (db.temp_filler_items.count(iid) && !isCoreGoal && !isNeededComp) {
                if (c < bestSellRank) { bestSellRank = c; bestSellName = db.ItemName(iid, lang); }
            } else if (!isCoreGoal && !isNeededComp && c > 0 && c <= 2600) {
                int rank = 3000 + c;
                if (rank < bestSellRank) { bestSellRank = rank; bestSellName = db.ItemName(iid, lang); }
            }
        }
        std::vector<std::pair<int, json>> scored;
        std::unordered_set<std::string> seenIds;

        auto rate = [&](const ShopAugment& a) {
            return RateAugment(db, hero, a, skCtx, skillAdvice.is_object() ? skillAdvice.value("primary_key", "") : "", lang);
        };
        auto scoreItem = [&](const std::string& iid, const std::string& kind, bool isLto,
                             const DetectedShopComponent* cm, const std::string& parentTarget,
                             int parentOwned, int parentMissing,
                             bool parentTargetOwned, bool compNeededForParent, int colIndex, int observed = -1) {
            if (iid.empty() || !db.FindItem(iid) || permanent(iid)) return;
            if (cm && cm->owned_dimmed) return;

            const auto& it = *db.FindItem(iid);
            std::string itName = PickLoc(it, "name", lang, iid);
            int baseCost = it.value("total_cost", 0);
            if (iid == "item_ultimate_scepter_2" && invSet.count("item_ultimate_scepter") > 0) {
                baseCost = 1600;  // Only the Blessing recipe is needed once Scepter is owned!
            }
            bool hasAnyDisc = isLto || (cm && cm->has_discount);
            int estPrice = hasAnyDisc ? discounted(baseCost) : baseCost;
            // A red price also means insufficient funds. It is not a surcharge.
            if (cm && cm->observed_price > 0) estPrice = cm->observed_price;
            if (observed > 0) estPrice = observed;

            if (banned.count(iid)) {
                scored.push_back({-100, {
                                            {"name", itName},
                                            {"col_index", colIndex},
                                            {"kind", kind},
                                            {"source", isLto ? "limited_offer" : ""},
                                            {"verdict", "SKIP"},
                                            {"priority_rank", 99},
                                            {"price", estPrice},
                                            {"reason", Tr(lang, "В бан-листе PvE-меты (BKB / блинк / скрыт тобой).", "In PvE ban list (BKB / Blink / hidden by you).", "位于 PvE 禁用列表（BKB / 跳刀 / 已被你隐藏）。", "位於 PvE 禁用清單（BKB / 跳刀 / 已被你隱藏）。")},
                                            {"builds_into", json::array()},
                                            {"matched_id", iid},
                                            {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                                            {"is_wishlist_direct", false},
                                            {"builds_into_wishlist", json::array()},
                                        }});
                return;
            }

            // Strictly use recipe-aware watch maps (which already subtract owned items & owned sub-components!)
            std::vector<std::string> buildsWish, buildsTb;
            if (wishWatch.contains(iid)) {
                for (const auto& t : wishWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (tid != iid && !invSet.count(tid)) buildsWish.push_back(db.ItemName(tid, lang));
                }
            }
            if (tbWatch.contains(iid)) {
                for (const auto& t : tbWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (tid != iid && !invSet.count(tid)) buildsTb.push_back(db.ItemName(tid, lang));
                }
            }
            std::vector<std::string> buildsDisp = buildsWish;
            for (const auto& x : buildsTb)
                if (std::find(buildsDisp.begin(), buildsDisp.end(), x) == buildsDisp.end()) buildsDisp.push_back(x);

            bool alreadyOwnItem = invSet.count(iid) > 0;
            bool inWish = unownedWishSet.count(iid) > 0;
            bool inTb = unownedTargetSet.count(iid) > 0;
            bool neededForAnyGoal = inWish || inTb || !buildsWish.empty() || !buildsTb.empty();

            // Augment-hunting meta: a moderately priced duplicate/off-build component with a clean Legendary or
            // strong core/Rare/+Level augment is STILL worth buying (upgrade or break 1 cheap item at Переработус!).
            bool hasAugScrapValue = false;
            if (cm && cm->has_augment) {
                auto preAug = rate({cm->augment_target_id, cm->augment_tier, cm->has_curse, cm->observed_price, cm->augment_effect});
                if (preAug.is_legendary && (estPrice <= 0 || estPrice <= 2400)) hasAugScrapValue = true;
                else if (!cm->has_curse && preAug.is_high_value && estPrice > 0 && estPrice <= (preAug.is_rare_or_lvl ? 2050 : 1650)) hasAugScrapValue = true;
            }

            if (!neededForAnyGoal && !hasAugScrapValue) {
                std::string dupReason;
                if (alreadyOwnItem) {
                    dupReason = Tr(lang, "Этот предмет уже есть в инвентаре.", "Already owned in your inventory.", "物品栏中已拥有此物品。", "物品欄中已擁有此道具。");
                } else if (parentTargetOwned) {
                    dupReason = db.ItemName(parentTarget, lang) +
                                Tr(lang, " уже собран в инвентаре — повторно не нужен.", " is already completed in your inventory.", " 已合成完毕，无需重复购买。", " 已合成完畢，無需重複購買。");
                } else if (!parentTarget.empty() && !compNeededForParent) {
                    dupReason = std::string(Tr(lang, "Этот компонент для ", "This component for ", "合成 ", "合成 ")) +
                                db.ItemName(parentTarget, lang) +
                                Tr(lang, " уже есть в инвентаре.", " is already in your inventory.", " 所需的该配件你已经拥有。", " 所需的該配件你已經擁有。");
                } else if ((hasAnyBoot && db.boot_items.count(iid) && !upgradesOwnedBoot(iid)) ||
                           (hasCompletedBoot && !parentTarget.empty() && db.boot_items.count(parentTarget) && !upgradesOwnedBoot(parentTarget))) {
                    dupReason = Tr(lang, "Ботинок уже есть в инвентаре — второй не нужен.", "You already have boots — no need for a second pair.", "你已有鞋子，无需再买第二双。", "你已有鞋子，無需再買第二雙。");
                }
                if (!dupReason.empty()) {
                    scored.push_back({-45, {
                                               {"name", itName},
                                               {"col_index", colIndex},
                                               {"kind", kind},
                                               {"source", isLto ? "limited_offer" : ""},
                                               {"verdict", "SKIP"},
                                               {"priority_rank", 99},
                                               {"price", estPrice},
                                               {"reason", dupReason},
                                               {"builds_into", json::array()},
                                               {"upgrade_chain", json::array()},
                                               {"benefit_short", Tr(lang, "Уже есть", "Owned", "已拥有", "已擁有")},
                                               {"matched_id", iid},
                                               {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                                               {"is_wishlist_direct", false},
                                               {"builds_into_wishlist", json::array()},
                                           }});
                    return;
                }
            }

            int pts = 0;
            std::vector<std::string> reasons;
            if (inWish) {
                pts += 110;
                reasons.push_back(Tr(lang, "Прямо из твоего Wishlist", "Directly from your Wishlist", "来自你的心愿单目标", "來自你的願望清單目標"));
            } else if (inTb) {
                pts += 90;
                reasons.push_back(Tr(lang, "Ключевой слот итоговой 6-слотовой сборки", "Core slot of your 6-item endgame build", "最终 6 格神装核心位", "最終 6 格神裝核心位"));
            }

            bool parentUseful = !parentTarget.empty() && !parentTargetOwned && compNeededForParent;
            if (!buildsWish.empty()) {
                pts += 85;
                if (parentOwned == 0 && estPrice <= 2400) {
                    pts += 10;
                    reasons.push_back(std::string(Tr(lang, "Нужный компонент для ", "Key component for ", "合成 ", "合成 ")) + JoinComma(buildsWish, 2) +
                                      Tr(lang, ". Повышает шанс увидеть этот рецепт в лавке", " + seeds future shops for this recipe!", " 的关键配件，还能垫高后续商店刷新权重！", " 的關鍵配件，還能墊高後續商店出現機率！"));
                } else {
                    reasons.push_back(std::string(Tr(lang, "Нужный компонент для ", "Key component for ", "合成 ", "合成 ")) + JoinComma(buildsWish, 2) +
                                      Tr(lang, "", "", " 所需配件", " 所需配件"));
                }
            } else if (!buildsTb.empty()) {
                pts += 68;
                if (parentUseful && unownedTargetSet.count(parentTarget) && parentOwned >= 1 && parentMissing <= 2) {
                    pts += 22;
                    reasons.push_back(std::string(Tr(lang, "Приближает сборку ", "Helps complete ", "有助于合成 ", "有助於合成 ")) + db.ItemName(parentTarget, lang) +
                                      Tr(lang, " (часть компонентов уже есть!)", " (you already own other components!)", "（已有部分配件！）", "（已有部分配件！）"));
                } else if (parentOwned == 0 && estPrice <= 2400) {
                    pts += 10;
                    reasons.push_back(std::string(Tr(lang, "Идёт в ", "Builds into ", "通往 ", "通往 ")) + JoinComma(buildsTb, 2) +
                                      Tr(lang, ". Повышает шанс увидеть этот рецепт в лавке", " + seeds future shop rolls!", " 并提高后续商店出货率！", " 並提高後續商店出現率！"));
                } else {
                    reasons.push_back(std::string(Tr(lang, "Идёт в целевую сборку (", "Builds into target (", "通往目标装备（", "通往目標裝備（")) + JoinComma(buildsTb, 2) +
                                      Tr(lang, ")", ")", "）", "）"));
                }
            }

            bool buildsSurvivalParent = parentUseful && db.survival_core_items.count(parentTarget) > 0;
            bool buildsSurvivalGoal = buildsSurvivalParent;
            if (!buildsSurvivalGoal && tbWatch.contains(iid)) {
                for (const auto& t : tbWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (!invSet.count(tid) && db.survival_core_items.count(tid)) {
                        buildsSurvivalGoal = true;
                        break;
                    }
                }
            }
            if (!buildsSurvivalGoal && wishWatch.contains(iid)) {
                for (const auto& t : wishWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (!invSet.count(tid) && db.survival_core_items.count(tid)) {
                        buildsSurvivalGoal = true;
                        break;
                    }
                }
            }
            if (ownedSurvCnt < 2) {
                if ((db.early_survival_components.count(iid) || db.survival_core_items.count(iid)) &&
                    (pts >= 40 || (isMeleeFront && buildsSurvivalGoal))) {
                    pts += 20;
                    if (reasons.empty())
                        reasons.push_back(Tr(lang, "Даёт ранние HP/броню/вампиризм для выживания", "Provides early HP / armor / lifesteal for survival", "提供前期关键生命/护甲/吸血保障生存", "提供前期關鍵生命/護甲/吸血保障生存"));
                } else if (isMeleeFront && !buildsSurvivalGoal &&
                           (db.glass_cannon_early_traps.count(iid) || (parentUseful && db.glass_cannon_early_traps.count(parentTarget)))) {
                    pts -= 28;
                    reasons.insert(reasons.begin(), Tr(lang,
                                                       "Без HP/брони — сначала добери выживаемость (Ristul's / Giant's Ring / Assault)",
                                                       "No HP/armor — build survivability first (Ristul's / Giant's Ring / Assault)",
                                                       "无血量/护甲——先补足生存装（瑞斯图尔的奉献 / 巨人之戒 / 强袭）",
                                                       "無血量/護甲——先補足生存裝（瑞斯圖爾的奉獻 / 巨人之戒 / 強襲）"));
                }
            }

            int parentCost = 0;
            if (parentUseful) {
                if (const json* po = db.FindItem(parentTarget)) parentCost = po->value("total_cost", 0);
            }
            bool isLateMidFiller = (ownedLateCoreCnt >= 3 && !neededForAnyGoal &&
                                    ((parentUseful && parentCost > 0 && parentCost < 2600) || (isLto && baseCost > 0 && baseCost < 2600)));
            if (isLateMidFiller) {
                pts -= 40;
            }

            bool isCursed = cm && cm->has_curse;
            bool buildsIntoPool = false;
            if (it.contains("builds_into") && it["builds_into"].is_array()) {
                for (const auto& p : it["builds_into"]) {
                    std::string pid = p.get<std::string>();
                    if (!invSet.count(pid) && heroPoolSet.count(pid)) {
                        buildsIntoPool = true;
                        break;
                    }
                }
            }
            bool heroUseful = heroPoolSet.count(iid) || db.survival_core_items.count(iid) ||
                              db.early_survival_components.count(iid) ||
                              (parentUseful && (heroPoolSet.count(parentTarget) || db.survival_core_items.count(parentTarget))) ||
                              buildsIntoPool;

            // Direct Souvenir Synergy & Aghanim's Scepter / Shard Intelligence!
            bool isConsumableNoSlot = (iid == "item_aghanims_shard" || iid == "item_ultimate_scepter_2");
            if (iid == "item_aghanims_shard" && !alreadyOwnItem && !isLto) {
                if (souvCtx.wants_shard) {
                    pts += 98;
                    reasons.insert(reasons.begin(),
                                   std::string(Tr(lang, "✨ Шард (0 слотов!) напрямую усиливает сувенир ", "✨ Shard (0 slots!) directly boosts souvenir ", "✨ 魔晶（不占格子！）直接强化纪念品 ", "✨ 碎晶（不佔格子！）直接強化紀念品 ")) +
                                   db.SouvenirName(souvCtx.shard_souv, lang) + "!");
                } else {
                    pts += 76;
                    reasons.insert(reasons.begin(),
                                   Tr(lang, "💎 Aghanim's Shard — съедаемый бафф (не занимает слот!), стоит забрать!",
                                      "💎 Aghanim's Shard — consumed buff (uses 0 slots!), great pickup!",
                                      "💎 阿哈利姆魔晶——永久吞噬不占格子，性价比极高！",
                                      "💎 阿哈利姆碎晶——永久吞噬不佔格子，性價比極高！"));
                }
            } else if (iid == "item_ultimate_scepter_2" && invSet.count("item_ultimate_scepter")) {
                pts += invFull ? 96 : 68;
                reasons.insert(reasons.begin(),
                               Tr(lang, "💎 Съедает Aghanim's Scepter и освобождает слот под 6-ю реликвию!",
                                  "💎 Consumes Aghanim's Scepter and frees an inventory slot for a 6th Antique!",
                                  "💎 吞噬阿哈利姆神杖并永久腾出一个神装格子！",
                                  "💎 吞噬阿哈利姆神杖並永久騰出一個神裝格子！"));
            }

            // Boost items & components that directly synergize with equipped souvenirs!
            if (auto sit = souvCtx.item_to_souv.find(iid); sit != souvCtx.item_to_souv.end() && !alreadyOwnItem) {
                pts += (inTb || inWish) ? 20 : 58;
                std::string sNm = db.SouvenirName(sit->second, lang);
                reasons.insert(reasons.begin(),
                               std::string(Tr(lang, "🔥 Топ-синергия с сувениром ", "🔥 Top synergy with souvenir ", "🔥 与纪念品「", "🔥 與紀念品「")) +
                               sNm + Tr(lang, "!", "!", "」完美联动！", "」完美聯動！"));
            } else if (parentUseful && !parentTargetOwned && souvCtx.item_to_souv.count(parentTarget)) {
                pts += (!buildsTb.empty() || !buildsWish.empty()) ? 16 : 48;
                std::string sNm = db.SouvenirName(souvCtx.item_to_souv[parentTarget], lang);
                reasons.insert(reasons.begin(),
                               std::string(Tr(lang, "🔥 Компонент в ", "🔥 Component for ", "🔥 合成 ", "🔥 合成 ")) +
                               db.ItemName(parentTarget, lang) +
                               Tr(lang, " (синергия с ", " (synergy with ", "（联动纪念品 ", "（聯動紀念品 ") +
                               sNm + Tr(lang, ")!", ")!", "）！", "）！"));
            }

            // Active Aghanim's Scepter farming support on S-tier Aghs heroes (even before a souvenir forces it!)
            bool isAghsDirect = (iid == "item_ultimate_scepter" && !alreadyOwnItem);
            bool isAghsComp = (parentUseful && !parentTargetOwned && parentTarget == "item_ultimate_scepter");
            if ((isAghsDirect || isAghsComp) && !invSet.count("item_ultimate_scepter") && !souvCtx.item_to_souv.count("item_ultimate_scepter")) {
                if (heroAghsSTier) {
                    if (isAghsDirect && !inTb && !inWish) {
                        pts += 56;
                        reasons.push_back(Tr(lang, "✨ Сильный Аганим на этом герое — можно фармить в кор (позже съедается в Blessing)!",
                                             "✨ Strong Aghanim's Scepter on this hero — great to farm (consumable later via Blessing)!",
                                             "✨ 该英雄 A 杖收益极高——值得主动刷配件合成（后期可吞噬省格）！",
                                             "✨ 該英雄 A 杖收益極高——值得主動刷配件合成（後期可吞噬省格）！"));
                    } else if (isAghsComp && buildsTb.empty() && buildsWish.empty()) {
                        pts += (parentOwned >= 1 || hasAnyDisc) ? 56 : 44;
                        reasons.push_back(Tr(lang, "✨ Фарм Aghanim's Scepter (сильный апгрейд героя, сидит лавку под Аганим!)",
                                             "✨ Farms Aghanim's Scepter (strong hero upgrade, seeds shop toward Aghs!)",
                                             "✨ 筹备阿哈利姆神杖配件（强力英雄质变并垫高商店权重！）",
                                             "✨ 籌備阿哈利姆神杖配件（強力英雄質變並墊高商店權重！）"));
                    }
                }
            }

            if (isLto) {
                if (iid == "item_aghanims_shard") {
                    pts += souvCtx.wants_shard ? 115 : 100;
                    reasons.insert(reasons.begin(),
                                   souvCtx.wants_shard
                                       ? (std::string(discountText("🏷️ Скидка {discount}% — Aghanim's Shard (0 слотов + комбо с ", "🏷️ {discount}% Off — Aghanim's Shard (0 slots + combo with ", "🏷️ {discount}% 折扣——魔晶（不占格 + 联动 ", "🏷️ {discount}% 折扣——碎晶（不佔格 + 聯動 ")) +
                                          db.SouvenirName(souvCtx.shard_souv, lang) + Tr(lang, ")!", ")!", "）！", "）！"))
                                       : std::string(discountText("🏷️ Скидка {discount}% — Aghanim's Shard (не занимает слот, бери сейчас!)",
                                                        "🏷️ {discount}% Off — Aghanim's Shard (uses 0 slots, grab now!)",
                                                        "🏷️ {discount}% 折扣——阿哈利姆魔晶（不占格子，立刻拿下！）",
                                                        "🏷️ {discount}% 折扣——阿哈利姆碎晶（不佔格子，立刻拿下！）")));
                } else if (pts >= 40) {
                    pts += 40;
                    reasons.insert(reasons.begin(), discountText("🏷️ СКИДКА {discount}% (ограниченное предложение) — бери прямо сейчас, пока дёшево!",
                                                       "🏷️ {discount}% OFF (Limited Offer) — buy now while it's cheap!",
                                                       "🏷️ {discount}% 限时特惠——正好契合出装，趁便宜直接买！",
                                                       "🏷️ {discount}% 限時優惠——正好契合出裝，趁便宜直接買！"));
                } else if (heroUseful && !isCursed && (!isMeleeFront || db.survival_core_items.count(iid) || ownedSurvCnt >= 2)) {
                    pts += 62;
                    reasons.insert(reasons.begin(), discountText("🏷️ Скидка {discount}% (ограниченное предложение) — сильный слот под героя, сэкономит золото!",
                                                       "🏷️ {discount}% Off (Limited Offer) — strong fit for your hero, saves gold!",
                                                       "🏷️ {discount}% 限时特惠——非常适合当前英雄，大幅省钱！",
                                                       "🏷️ {discount}% 限時優惠——非常適合目前英雄，大幅省錢！"));
                } else {
                    pts += 12;
                    reasons.push_back(discountText("Ограниченное предложение со скидкой {discount}%, но не подходит герою",
                                         "{discount}% Off Limited Offer, but doesn't fit your hero",
                                         "虽有 {discount}% 限时折扣，但不契合当前英雄",
                                         "雖有 {discount}% 限時折扣，但不契合目前英雄"));
                }
            }

            bool boughtForAugment = false;
            if (cm) {
                if (cm->has_discount && !isCursed) {
                    if (pts >= 40) {
                        pts += 35;
                        reasons.insert(reasons.begin(), discountText("🏷️ СКИДКА {discount}% — забирай сейчас, пока дёшево!",
                                                           "🏷️ {discount}% OFF — grab it now while discounted!",
                                                           "🏷️ {discount}% 折扣——立刻趁打折拿下！",
                                                           "🏷️ {discount}% 折扣——立刻趁打折拿下！"));
                    } else if (heroUseful && (!isMeleeFront || db.early_survival_components.count(iid) ||
                                              db.survival_core_items.count(iid) || (parentUseful && db.survival_core_items.count(parentTarget)) || ownedSurvCnt >= 2)) {
                        if (parentUseful && parentOwned >= 1) {
                            pts += 66;
                            reasons.insert(reasons.begin(), std::string(discountText("🏷️ Скидка {discount}% — сразу дособирает ", "🏷️ {discount}% Off — finishes ", "🏷️ {discount}% 折扣——直接折价合成 ", "🏷️ {discount}% 折扣——直接折價合成 ")) +
                                           db.ItemName(parentTarget, lang) +
                                           Tr(lang, " со скидкой!", " at a discount!", "！", "！"));
                        } else {
                            pts += 54;
                            std::string hint = parentUseful ? db.ItemName(parentTarget, lang)
                                                            : std::string(Tr(lang, "сборку", "your build", "当前出装", "目前出裝"));
                            reasons.insert(reasons.begin(), std::string(discountText("🏷️ Скидка {discount}% — выгодно забрать сейчас под ", "🏷️ {discount}% Off — great value toward ", "🏷️ {discount}% 折扣——现在买下通往 ", "🏷️ {discount}% 折扣——現在買下通往 ")) +
                                           hint + Tr(lang, "!", "!", " 很划算！", " 很划算！"));
                        }
                    } else {
                        pts += 22;
                        reasons.push_back(discountText("Со скидкой {discount}% (но не входит в приоритетную сборку)",
                                             "{discount}% Off (outside your priority build)",
                                             "打 {discount}% 折（但不在核心出装内）",
                                             "打 {discount}% 折（但不在核心出裝內）"));
                    }
                } else if (cm->has_discount && isCursed) {
                    pts += 12;
                    reasons.push_back(discountText("Со скидкой {discount}%", "{discount}% Off", "{discount}% 折扣", "{discount}% 折扣"));
                }
                if (cm->has_augment) {
                    auto aug = rate({cm->augment_target_id, cm->augment_tier, cm->has_curse, cm->observed_price, cm->augment_effect});
                    int premium = std::max(0, estPrice - (hasAnyDisc ? discounted(baseCost) : baseCost));
                    const bool onBuild = neededForAnyGoal || heroUseful;
                    pts += aug.points - std::min(16, premium / 80);

                    std::string label = aug.name;
                    if (!aug.reason.empty()) label += " · " + aug.reason;

                    if (!cm->has_curse) {
                        if (aug.is_legendary) {
                            if (onBuild) {
                                pts = std::max(pts, estPrice <= 3400 ? 88 : 74);
                                boughtForAugment = !neededForAnyGoal;
                            } else if (estPrice > 0 && estPrice <= 2400) {
                                // Moderately priced off-build Legendary carrier: buy -> scrap at Переработус -> socket -> reforge at Ковщик!
                                pts = std::max(pts, estPrice <= 1750 ? 80 : 68);
                                boughtForAugment = true;
                                if (aug.reforge_candidate) {
                                    label = aug.name + Tr(lang,
                                                          " · 🔥 Легендарка под Ковщика! Купи недорогой слот (разбей у Переработуса) → вставь в кор → перекуй в главный скилл",
                                                          " · 🔥 Legendary for Smitty reforge! Buy cheap carrier (scrap at Recycleseus) → socket in core → convert to main skill",
                                                          " · 🔥 老铁转化神料！买便宜载体（破烂王拆出）→ 进毕业装 → 转化为主技能",
                                                          " · 🔥 小鐵轉化神料！買便宜載體（垃斯拆出）→ 進畢業裝 → 轉化為主技能");
                                } else {
                                    label = aug.name + Tr(lang,
                                                          " · 🔥 Легендарка в твой билд! Бери ради примочки (разбей у Переработуса или перенеси апгрейдом)",
                                                          " · 🔥 Legendary for your build! Grab for the augment (scrap at Recycleseus or transfer on upgrade)",
                                                          " · 🔥 毕业级传说强化！冲强化买下（找破烂王拆出或合成继承）",
                                                          " · 🔥 畢業級傳說強化！衝強化買下（找垃斯拆出或合成繼承）");
                                }
                            } else {
                                // Expensive off-build item: don't force bankruptcy on junk!
                                pts = std::min(pts, 46);
                                label = aug.name + Tr(lang,
                                                      " · Легендарка, но предмет дорогой вне билда — бери только при лишнем золоте под Переработуса/Ковщика",
                                                      " · Legendary augment, but carrier item is pricey off-build — only grab with spare gold for Recycleseus/Smitty",
                                                      " · 虽是传说强化但装备本体太贵且不契合出装——仅金钱充裕时买来拆解/转化",
                                                      " · 雖是傳說強化但道具本體太貴且不契合出裝——僅金錢充裕時買來拆解/轉化");
                            }
                        } else if (aug.is_high_value) {
                            if (onBuild) {
                                if (estPrice > 0 && estPrice <= 2200)
                                    pts = std::max(pts, (aug.focused || aug.is_rare_or_lvl) ? 68 : 58);
                                if (!neededForAnyGoal) {
                                    boughtForAugment = true;
                                    label += Tr(lang,
                                                " · 💎 Бери ради примочки (в апгрейд или разбить у Переработуса)",
                                                " · 💎 Buy for the augment (upgrade or scrap at Recycleseus)",
                                                " · 💎 冲强力强化买下（可合成继承或破烂王拆解）",
                                                " · 💎 衝強力強化買下（可合成繼承或垃斯拆解）");
                                }
                            } else {
                                const int scrapPriceCap = aug.is_rare_or_lvl ? 2050 : 1650;
                                if (estPrice > 0 && estPrice <= scrapPriceCap) {
                                    // Cheap/moderate off-build carrier with a strong augment: worth hunting + scrapping 1 item at Переработус!
                                    int scrapFloor = aug.is_rare_or_lvl ? 64 : 54;
                                    if (invFull) scrapFloor -= 10;
                                    pts = std::min(74, std::max(pts, scrapFloor));
                                    boughtForAugment = true;
                                    label = aug.name + Tr(lang,
                                                          " · 💎 Бери ради примочки — недорогую шмотку можно разбить у Переработуса и перенести в кор!",
                                                          " · 💎 Buy for the augment — break this affordable item at Recycleseus to move it into your core!",
                                                          " · 💎 冲强力强化买下——便宜载体可找破烂王拆解转移到毕业装！",
                                                          " · 💎 衝強力強化買下——便宜載體可找垃斯拆解轉移到畢業裝！");
                                } else {
                                    // Expensive off-build item -> avoid gold-sink trash
                                    pts = std::min(pts, 44);
                                    label = aug.name + Tr(lang,
                                                          " · Хорошая примочка, но предмет дорогой вне билда — не сливай золото на мусор",
                                                          " · Strong augment, but the item is too expensive off-build — don't waste gold on junk",
                                                          " · 强化不错但装备本体太贵且不在出装内——别乱花钱买垃圾",
                                                          " · 強化不錯但道具本體太貴且不在出裝內——別亂花錢買垃圾");
                                }
                            }
                        } else if (!onBuild) {
                            // Weak common / off-skill augment on off-build item -> keep SKIP (never buy garbage!)
                            pts = std::min(pts, 32);
                        } else if (aug.focused && !invFull && !parentTargetOwned && compNeededForParent) {
                            pts = std::max(pts, estPrice <= 1800 ? 55 : 40);
                        }
                    } else if (aug.is_legendary && estPrice > 0 && estPrice <= 2400) {
                        // Cursed Legendary on an affordable slot: surface near top of CONSIDER (always inspect curse first!)
                        pts = std::max(pts, (onBuild || !aug.reforge_candidate) ? 62 : 48);
                    }
                    reasons.insert(reasons.begin(), label);
                } else if (cm->has_curse) {
                    pts -= 42;
                    reasons.insert(reasons.begin(), Tr(lang, "Проклятие, проверь штраф", "Cursed, check penalty", "有诅咒，请检查惩罚", "有詛咒，請檢查懲罰"));
                }
            }

            bool mergesSlot = parentUseful && !banned.count(parentTarget) && parentOwned >= 1;
            if (!mergesSlot && !alreadyOwnItem && it.contains("recipe") && it["recipe"].is_object() &&
                it["recipe"].contains("variants") && it["recipe"]["variants"].is_array()) {
                for (const auto& variant : it["recipe"]["variants"]) {
                    if (!variant.is_array()) continue;
                    for (const auto& c : variant) {
                        if (c.is_string() && invSet.count(c.get<std::string>())) {
                            mergesSlot = true;
                            break;
                        }
                    }
                    if (mergesSlot) break;
                }
            }
            if (mergesSlot && pts >= 40 && !(parentUseful && parentOwned >= 1 && parentMissing <= 2)) {
                pts += 12;
                reasons.push_back(Tr(lang, "Объединяет компоненты из инвентаря", "Combines components already in inventory", "可直接合并物品栏中的已有配件", "可直接合併物品欄中的已有配件"));
            }
            if (invFull && !mergesSlot && !isConsumableNoSlot && pts > 0) {
                pts -= hasAnyDisc ? 14 : 25;
                if (!bestSellName.empty()) {
                    reasons.push_back(std::string(Tr(lang, "Слоты 6/6 — можно продать ", "Slots 6/6 full — safe to sell ", "格子 6/6 已满——可先卖掉 ", "格子 6/6 已滿——可先賣掉 ")) + bestSellName);
                } else {
                    reasons.push_back(Tr(lang, "Слоты 6/6 забиты — нужно место", "Slots 6/6 full — need space", "物品栏 6/6 已满——需腾出空位", "物品欄 6/6 已滿——需騰出空位"));
                }
            }
            bool affordable = estPrice > 0 && gold >= estPrice;
            const bool unreadAugPrice = cm && cm->has_augment && cm->observed_price <= 0;
            if (unreadAugPrice) affordable = false;
            if (!affordable && !unreadAugPrice && gold >= 0 && pts > 30) {
                pts -= 20;
                reasons.push_back(std::string(Tr(lang, "Пока не хватает ", "Short by ", "还差 ", "還差 ")) + std::to_string(estPrice - gold) +
                                  Tr(lang, "g (можно закрепить 📌)", "g (you can Pin 📌)", "g（可先锁定 📌）", "g（可先鎖定 📌）"));
            }

            bool isColNewRelic = (collection != nullptr) &&
                                 ((!parentTarget.empty() && collection->IsNewRelic(parentTarget, db)) ||
                                  collection->IsNewRelic(iid, db));
            if (huntMode && isColNewRelic && !alreadyOwnItem && !parentTargetOwned && compNeededForParent) {
                pts += 22;
                reasons.insert(reasons.begin(),
                               Tr(lang, "🏆 НОВАЯ реликвия в коллекцию!", "🏆 NEW Antique for collection!",
                                  "🏆 收藏新古物！", "🏆 收藏新古物！"));
            }

            std::string verdict = (pts >= 75 && affordable) ? "MUST_BUY"
                                : (pts >= 50 && affordable) ? "BUY"
                                : (pts >= 35) ? "CONSIDER" : "SKIP";
            if (cm && cm->has_curse && pts >= 35) verdict = "CONSIDER";
            if (verdict == "SKIP" && reasons.empty())
                reasons.push_back(Tr(lang, "Не входит в итоговую сборку — не трать золото.", "Outside target build — save your gold.", "不在最终神装路线内——省下金钱。", "不在最終神裝路線內——省下金錢。"));

            json chain = BuildUpgradeChain(db, iid, prefChainTargets, 4, lang);
            if (chain.empty() && parentUseful && db.FindItem(parentTarget) && parentTarget != iid)
                chain = BuildUpgradeChain(db, iid, {parentTarget}, 4, lang);
            std::string benefitId = !chain.empty() ? chain.back().value("id", iid) : iid;
            std::string reasonStr;
            for (size_t i = 0; i < reasons.size() && i < 2; i++) {
                if (i && !reasonStr.empty()) {
                    if (lang == Lang::ZhCn || lang == Lang::ZhTw) reasonStr += "。";
                    else reasonStr += (reasonStr.ends_with('!') || reasonStr.ends_with('.')) ? " " : ". ";
                }
                reasonStr += reasons[i];
            }
            if (!reasonStr.empty() && lang != Lang::ZhCn && lang != Lang::ZhTw && reasonStr.back() != '.' && reasonStr.back() != '!')
                reasonStr += ".";

            scored.push_back({pts, {
                                       {"name", itName},
                                       {"col_index", colIndex},
                                       {"kind", kind},
                                       {"source", isLto ? "limited_offer" : ""},
                                       {"verdict", verdict},
                                       {"priority_rank", 1},
                                       {"price", unreadAugPrice ? json(nullptr) : json(estPrice)},
                                       {"augment_target_id", cm ? cm->augment_target_id : ""},
                                       {"augment_id", (cm && cm->augment_effect.is_object()) ? cm->augment_effect.value("id", "") : ""},
                                       {"augment_tier", cm ? cm->augment_tier : ""},
                                       {"bought_for_augment", boughtForAugment},
                                       {"has_curse", cm && cm->has_curse},
                                       {"collection_new", isColNewRelic},
                                       {"reason", reasonStr},
                                       {"builds_into", buildsDisp},
                                       {"upgrade_chain", chain},
                                       {"benefit_short", db.InferItemRole(benefitId, lang)},
                                       {"matched_id", iid},
                                       {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                                       {"is_wishlist_direct", inWish},
                                       {"builds_into_wishlist", buildsWish},
                                   }});
        };

        // 1. +1 Life urgency (triggers on BOTH 0 extra lives [final life!] and 1 extra life!)
        if ((lives == 0 || lives == 1) && det.shop_can_buy_life) {
            bool canAff = gold >= lifePrice;
            const char* lifeReason = (lives == 0)
                ? Tr(lang, "Последняя жизнь (0 запасных) — страховка забега приоритетнее всего!", "Final life (0 revives left) — securing your run is top priority!", "最后一条命（0 条备用）——保住这局通关比买装备更重要！", "最後一條命（0 條備用）——保住這局通關比買裝備更重要！")
                : Tr(lang, "Осталась 1 жизнь — страховка забега приоритетнее всего.", "Only 1 life left — securing your run is top priority.", "仅剩 1 条命——保住这局通关比买装备更重要。", "僅剩 1 條命——保住這局通關比買裝備更重要！");
            scored.push_back({canAff ? 1000 : 55, {
                                                     {"name", Tr(lang, "+1 жизнь", "+1 Extra Life", "+1 条生命", "+1 條生命")},
                                                     {"kind", "other"},
                                                     {"verdict", canAff ? "MUST_BUY" : "CONSIDER"},
                                                     {"priority_rank", 1},
                                                     {"price", lifePrice},
                                                     {"reason", lifeReason},
                                                     {"builds_into", json::array()},
                                                     {"matched_id", nullptr},
                                                     {"cdn_image", nullptr},
                                                     {"is_wishlist_direct", false},
                                                     {"builds_into_wishlist", json::array()},
                                                 }});
        }

        // Standalone scroll, above the limited offers. It competes for the
        // same balance but does not occupy a seventh equipment slot.
        const auto& scroll = det.shop_augment;
        if (!scroll.tier.empty()) {
            auto a = rate(scroll);
            int pts = 32 + a.points - (scroll.price > 0 ? scroll.price / 350 : 0);
            std::string reason = a.reason;
            if (reason.empty()) reason = Tr(lang, "Дополнительное усиление", "Optional upgrade", "可选强化", "可選強化");
            if (!scroll.has_curse)
                reason += Tr(lang, ". Проверь свободное гнездо", ". Check for an open socket", "，请检查空插槽", "，請檢查空插槽");
            scored.push_back({pts, {
                {"name", std::string(Tr(lang, "Примочка · ", "Augment · ", "强化 · ", "強化 · ")) + a.name},
                {"display_name", a.name},
                {"kind", "augment"}, {"source", "shop_augment"},
                {"augment_target_id", scroll.target_id}, {"augment_tier", scroll.tier},
                {"augment_id", scroll.effect.is_object() ? scroll.effect.value("id", "") : ""},
                {"has_curse", scroll.has_curse},
                {"verdict", scroll.has_curse ? "SKIP" : pts >= 76 ? "MUST_BUY" : pts >= 49 ? "BUY" : "CONSIDER"},
                {"price", scroll.price > 0 ? json(scroll.price) : json(nullptr)},
                {"reason", reason}, {"matched_id", nullptr},
                {"cdn_image", a.image.empty() ? json(nullptr) : json(a.image)},
            }});
        }

        // Paid souvenirs use the same hero, combo and build data as free picks.
        // Price and budget are checked separately, only from this frame.
        for (const auto& limited : det.limited_offers) {
            if (limited.kind == "souvenir" && db.FindSouvenir(limited.id)) {
                const auto& s = *db.FindSouvenir(limited.id);
                const auto& id = limited.id;
                bool already = std::find(ownedSouvs.begin(), ownedSouvs.end(), id) != ownedSouvs.end();
                bool inWish = wishlistSouvs.contains(id);
                bool signature = heroSTierSouvs.contains(id);
                auto inPool = [&](const char* key) {
                    return hero && hero->contains(key) && std::find(hero->at(key).begin(), hero->at(key).end(), id) != hero->at(key).end();
                };
                int pts = inPool("pool_souvenirs") ? 46 : inPool("pool_flex_souvenirs") ? 38 : 25;
                std::string reason;
                if (already) {
                    pts = -40;
                    reason = Tr(lang, "Этот сувенир уже надет.", "Already equipped.", "已装备。", "已裝備。");
                } else {
                    if (inWish) {
                        pts = 125;
                        reason = Tr(lang, "Из списка желаний", "On your wishlist", "心愿单物品", "心願單物品");
                    } else if (signature) {
                        pts = (id == heroFirstSTierSouv ? 103 : 85);
                        reason = Tr(lang, "Приоритет героя", "Hero priority", "英雄优先", "英雄優先");
                    } else if (univSouvs.contains(id)) {
                        pts = 41 + univSouvs[id].value("pts", 20);
                    }
                    std::string partner = FindComboPartnerSouv(db, ownedSouvs, id);
                    if (!partner.empty()) {
                        pts += 22;
                        reason = std::string(Tr(lang, "Связка с ", "Pairs with ", "搭配", "搭配")) + db.SouvenirName(partner, lang);
                    }
                    if (db.rules.contains("souvenir_build_synergies")) {
                        auto linked = JsonStrVec(db.rules.at("souvenir_build_synergies"), id.c_str());
                        // Count each item once even if it is both equipped and planned.
                        int bonus = 0;
                        std::string fit;
                        for (const auto& item : linked) {
                            if (banned.contains(item)) continue;
                            if (invSet.contains(item)) { bonus += 9; fit = item; }
                            else if (targetSet.contains(item) || wishlistSet.contains(item)) {
                                bonus += 5;
                                if (fit.empty()) fit = item;
                            }
                        }
                        pts += std::min(bonus, 18);
                        if (!fit.empty() && reason.empty())
                            reason = std::string(Tr(lang, "Усиливает сборку с ", "Fits a build with ", "搭配装备", "搭配裝備")) + db.ItemName(fit, lang);
                    }
                    if (!inWish && !signature && partner.empty() && !ownedSouvs.empty()) pts -= 6;
                    if (limited.price > 0 && !inWish) pts -= limited.price / 650;
                    if (pts < 40 && limited.price > 0) {
                        reason = Tr(lang, "За эту цену важнее закончить сборку", "Finish core items first at this price",
                                    "这个价格优先完成核心装备", "這個價格優先完成核心裝備");
                    }
                    if (!reason.empty()) reason += ". ";
                    auto desc = PickLoc(s, "description", lang, "");
                    auto end = desc.find(". ");
                    if (end != std::string::npos) desc.resize(end + 1);
                    if (desc.size() > 200) {
                        desc = TruncateUtf8(desc, 200);
                        if (auto sp = desc.rfind(' '); sp != std::string::npos && sp > 110) desc.resize(sp);
                        desc += "…";
                    }
                    reason += desc;
                }
                bool isColNew = (collection != nullptr && collection->IsNewSouvenir(id, db));
                if (huntMode && isColNew && !already) {
                    pts += 24;
                    reason = std::string(Tr(lang, "🏆 НОВОЕ В КОЛЛЕКЦИЮ! ", "🏆 NEW FOR COLLECTION! ",
                                            "🏆 收藏新解锁！", "🏆 收藏新解鎖！")) + reason;
                }
                std::replace(reason.begin(), reason.end(), '\n', ' ');
                scored.push_back({pts, {
                    {"name", db.SouvenirName(id, lang)}, {"kind", "souvenir"}, {"source", "limited_offer"},
                    {"verdict", pts >= 85 ? "MUST_BUY" : pts >= 62 ? "BUY" : pts >= 40 ? "CONSIDER" : "SKIP"},
                    {"price", limited.price > 0 ? json(limited.price) : json(nullptr)},
                    {"base_price", s.value("base_cost", 0)}, {"reason", reason},
                    {"collection_new", isColNew},
                    {"matched_id", id}, {"cdn_image", s.value("cdn_image", "")},
                    {"is_wishlist_direct", inWish}, {"builds_into", json::array()}, {"builds_into_wishlist", json::array()},
                }});
            } else if (limited.kind == "augment") {
                bool isLeg = (limited.id == "evt_random_augment_legendary");
                bool isRare = (limited.id == "evt_random_augment_rare");
                std::string nm = isLeg
                                     ? Tr(lang, "Легендарная случайная примочка", "Legendary Random Augment", "传奇随机强化", "傳奇隨機強化")
                                     : (isRare
                                            ? Tr(lang, "Редкая случайная примочка", "Rare Random Augment", "稀有随机强化", "稀有隨機強化")
                                            : Tr(lang, "Случайная примочка", "Random Augment", "随机强化", "隨機強化"));
                int pts = isLeg ? 98 : (isRare ? 78 : 58);
                std::string rsn = std::string(discountText("🏷️ Скидка {discount}% (ограниченное предложение) — ", "🏷️ {discount}% Off (Limited Offer) — ", "🏷️ {discount}% 限时特惠——", "🏷️ {discount}% 限時優惠——")) +
                                  std::string(isLeg
                                                  ? Tr(lang, "легендарная примочка! Даже если выпадет чужой скилл — вставь в постоянный слот и перекуй у Ковщика в главный скилл с сохранением редкости!", "Legendary augment! Even if it rolls off-skill, socket into a permanent item & reforge to your main skill at Smitty keeping Legendary rarity!", "传奇强化！即使随机到副技能，也可先插毕业装再找老铁转化为核心技能（保留传奇品质）！", "傳奇強化！即使隨機到副技能，也可先插畢業裝再找小鐵轉化為核心技能（保留傳奇品質）！")
                                                  : (isRare
                                                         ? discountText("редкая случайная примочка со скидкой {discount}%.", "Rare random augment at {discount}% Off.", "{discount}% 折扣稀有随机强化。", "{discount}% 折扣稀有隨機強化。")
                                                         : discountText("случайная примочка со скидкой {discount}%.", "Random augment at {discount}% Off.", "{discount}% 折扣随机强化。", "{discount}% 折扣隨機強化。")));
                scored.push_back({pts, {
                                           {"name", nm},
                                           {"kind", "augment"}, {"source", "limited_offer"},
                                           {"verdict", pts >= 75 ? "MUST_BUY" : (pts >= 55 ? "BUY" : "CONSIDER")},
                                           {"priority_rank", 1},
                                           {"price", limited.price > 0 ? json(limited.price) : json(nullptr)},
                                           {"reason", rsn},
                                           {"builds_into", json::array()},
                                           {"upgrade_chain", json::array()},
                                           {"benefit_short", Tr(lang, "Случайная примочка со скидкой", "Discounted Random Augment", "折扣随机强化", "折扣隨機強化")},
                                           {"matched_id", limited.id},
                                           {"cdn_image", "/icons/events/" + limited.id + ".png"},
                                           {"is_wishlist_direct", false},
                                           {"builds_into_wishlist", json::array()},
                                       }});
            } else if (limited.kind == "tool") {
                std::string nm, rsn, ben;
                int pts = 50;
                if (limited.id == "evt_tool_cleanse") {
                    nm = Tr(lang, "Очиститель примочек", "Augment Cleanser", "强化净化工具", "強化淨化器");
                    pts = ownedLateCoreCnt >= 1 ? 64 : 38;
                    rsn = Tr(lang,
                             "Убирает красный дебафф (порчу) с выбранной примочки в предмете — бери, только если в кор-слоте уже мешает сильное проклятие.",
                             "Removes the red Eldritch curse from a socketed Augment — only buy if a harsh curse is hurting your core item.",
                             "清除已镶嵌强化的红色诅咒——仅当核心装上的负面诅咒影响严重时购买。",
                             "清除已鑲嵌強化的紅色詛咒——僅當核心裝上的負面詛咒影響嚴重時購買。");
                    ben = Tr(lang, "Снять порчу с примочки", "Cleanse Augment curse", "清除强化诅咒", "清除強化詛咒");
                } else if (limited.id == "evt_tool_duplicate") {
                    nm = Tr(lang, "Дубликатор примочки", "Augment Duplicator", "强化复制工具", "強化複製工具");
                    pts = ownedLateCoreCnt >= 1 ? 88 : 58;
                    rsn = Tr(lang,
                             "Копирует лучшую Редкую/Легендарную примочку из твоего предмета — огромный скейлинг в мид/лейте!",
                             "Duplicates your best Rare/Legendary socketed Augment — huge mid/late-game scaling!",
                             "复制装备上最强的稀有/传奇强化——中后期巨额成长！",
                             "複製裝備上最強的稀有/傳奇強化——中後期巨額成長！");
                    ben = Tr(lang, "Копия лучшей примочки", "Copy best Augment", "复制最强强化", "複製最強強化");
                } else if (limited.id == "evt_tool_upgrade") {
                    nm = Tr(lang, "Повышение редкости примочки", "Augment Rarity Upgrader", "强化品质升级工具", "強化品質升級工具");
                    pts = ownedLateCoreCnt >= 1 ? 80 : 52;
                    rsn = Tr(lang,
                             "Апает редкость выбранной примочки (до Редкой/Легендарной) — выгодно под ключевой скилл.",
                             "Upgrades a socketed Augment's rarity (up to Rare/Legendary) — great on a core ability.",
                             "提升已镶嵌强化的稀有度（最高传奇）——配合核心技能很赚。",
                             "提升已鑲嵌強化的稀有度（最高傳奇）——配合核心技能很賺。");
                    ben = Tr(lang, "Ап редкости примочки", "Upgrade Augment rarity", "提升强化品质", "提升強化品質");
                } else if (limited.id == "evt_tool_extract") {
                    nm = Tr(lang, "Экстрактор примочек", "Augment Extractor", "强化拆卸工具", "強化拆卸工具");
                    pts = 46;
                    rsn = Tr(lang,
                             "Вытаскивает ценную примочку из временного слота, чтобы переставить в финальный кор.",
                             "Extracts a valuable Augment from a temporary slot to move onto an endgame item.",
                             "从过渡装中拆出强力强化，转移到毕业装上。",
                             "從過渡裝中拆出強力強化，轉移到畢業裝上。");
                    ben = Tr(lang, "Перенос примочки", "Move Augment", "拆卸转移", "拆卸轉移");
                } else {
                    nm = Tr(lang, "Инструмент примочек", "Augment Tool", "强化工具", "強化工具");
                    rsn = Tr(lang, "Ограниченное предложение лавки — бери только если прямо сейчас нужен для твоих примочек.", "Limited shop tool — buy only if you need it for your current Augments.", "商店限时强化工具——仅在当前需要调整强化时购买。", "商店限時強化工具——僅在目前需要調整強化時購買。");
                    ben = nm;
                }
                scored.push_back({pts, {
                    {"name", nm}, {"kind", "tool"}, {"source", "limited_offer"},
                    {"verdict", pts >= 82 ? "MUST_BUY" : (pts >= 62 ? "BUY" : (pts >= 40 ? "CONSIDER" : "SKIP"))},
                    {"priority_rank", 1},
                    {"price", limited.price > 0 ? json(limited.price) : json(nullptr)},
                    {"reason", rsn},
                    {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                    {"benefit_short", ben},
                    {"matched_id", limited.id},
                    {"cdn_image", "/icons/events/" + limited.id + ".png"},
                    {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
                }});
            } else {
                scoreItem(limited.id, "item", true, nullptr, "", 0, 99, false, true, -1, limited.price);
            }
        }

        // 3. Shop columns
        struct ColMeta {
            int col_index = 0;
            std::string target_id;
            bool is_pinned = false;
            bool col_owned = false;
            bool is_banned = false;
            bool is_antique = false;
            bool is_boot_dup = false;
            bool in_wish = false;
            bool in_tb = false;
            bool in_pool = false;
            int owned_c = 0;
            int miss_c = 0;
            int min_miss_price = 1 << 30;
            bool has_great_deal = false;
            bool has_legendary_aug = false;
            bool ready_to_combine = false;
            std::vector<std::string> missing_comp_ids;
        };
        std::vector<ColMeta> colMetas;

        for (const auto& col : det.shop_columns) {
            const json* ti = db.FindItem(col.target_id);
            bool colOwned = invSet.count(col.target_id) > 0 || permanent(col.target_id);
            json colPlan = ti ? db.ComputeWishlistPlan({col.target_id}, inventory, heroId, lang) : json::object();
            json colWatch = colPlan.value("watch_map", json::object());
            if (colPlan.contains("targets") && colPlan["targets"].is_array() && !colPlan["targets"].empty()) {
                colOwned = colOwned || colPlan["targets"][0].value("owned", false);
            }

            ColMeta cm;
            cm.col_index = col.col_index;
            cm.target_id = col.target_id;
            cm.is_pinned = col.is_pinned;
            cm.col_owned = colOwned;
            cm.is_banned = banned.count(col.target_id) > 0;
            cm.is_antique = ti ? ti->value("is_antique", false) : false;
            cm.is_boot_dup = hasCompletedBoot && db.boot_items.count(col.target_id) > 0 &&
                             !upgradesOwnedBoot(col.target_id) && !colOwned && !unownedWishSet.count(col.target_id);
            cm.in_wish = unownedWishSet.count(col.target_id) > 0 || wishWatch.contains(col.target_id);
            cm.in_tb = unownedTargetSet.count(col.target_id) > 0 || tbWatch.contains(col.target_id);
            bool buildsIntoPool = false;
            if (ti && ti->contains("builds_into") && (*ti)["builds_into"].is_array()) {
                for (const auto& up : (*ti)["builds_into"]) {
                    if (!up.is_string()) continue;
                    std::string pid = up.get<std::string>();
                    if (!invSet.count(pid) && !banned.count(pid) &&
                        (heroPoolSet.count(pid) || db.survival_core_items.count(pid))) {
                        buildsIntoPool = true;
                        break;
                    }
                }
            }
            cm.in_pool = heroPoolSet.count(col.target_id) > 0 || db.survival_core_items.count(col.target_id) > 0 || buildsIntoPool;

            int ownedC = 0, missC = 0;
            for (const auto& c : col.components) {
                bool sat = c.owned_dimmed || colOwned || (!colWatch.empty() && !colWatch.contains(c.item_id));
                if (sat) {
                    ownedC++;
                } else {
                    missC++;
                    cm.missing_comp_ids.push_back(c.item_id);
                    const json* ci = db.FindItem(c.item_id);
                    int p = ci ? ci->value("total_cost", 0) : 0;
                    if (c.has_discount) p = discounted(p);
                    if (c.observed_price > 0) p = c.observed_price;
                    if (p > 0 && p < cm.min_miss_price) cm.min_miss_price = p;
                    if (!c.has_curse && (c.has_discount || (c.has_augment &&
                            (c.augment_tier == "rare" || c.augment_tier == "legendary" ||
                             rate({c.augment_target_id, c.augment_tier}).focused)))) cm.has_great_deal = true;
                    if (!c.has_curse && c.has_augment && c.augment_tier == "legendary" && (p <= 0 || p <= 2400))
                        cm.has_legendary_aug = true;
                }
            }
            if (col.components.empty() && !colOwned && ti && ti->contains("recipe") && (*ti)["recipe"].is_object() &&
                (*ti)["recipe"].contains("variants") && (*ti)["recipe"]["variants"].is_array()) {
                // If a hover tooltip temporarily occluded all component cards in a pinned column, preserve owned component count from inventory.
                for (const auto& variant : (*ti)["recipe"]["variants"]) {
                    if (!variant.is_array()) continue;
                    int vOwned = 0;
                    for (const auto& cv : variant) {
                        if (cv.is_string() && invSet.count(cv.get<std::string>())) vOwned++;
                    }
                    ownedC = std::max(ownedC, vOwned);
                }
            }
            cm.owned_c = ownedC;
            cm.miss_c = missC;
            cm.ready_to_combine = (ownedC >= 1 && missC == 0 && !colOwned);
            colMetas.push_back(std::move(cm));

            bool souvWantsCol = souvCtx.item_to_souv.count(col.target_id) > 0 ||
                                col.target_id == "item_aghanims_shard" ||
                                (col.target_id == "item_ultimate_scepter" && heroAghsSTier) ||
                                (col.target_id == "item_ultimate_scepter_2" && !permanent(col.target_id) &&
                                 (invSet.count("item_ultimate_scepter") > 0 || heroAghsSTier || souvCtx.wants_aghs));
            if (ti && !colOwned && (banned.count(col.target_id) ||
                                    (col.components.empty() && (unownedWishSet.count(col.target_id) || unownedTargetSet.count(col.target_id) || souvWantsCol)))) {
                scoreItem(col.target_id, ti->value("is_antique", false) ? "antique" : "item", false, nullptr, "", ownedC, missC, false, true, col.col_index);
            }
            for (const auto& comp : col.components) {
                bool neededForCol = !colOwned && (colWatch.empty() || colWatch.contains(comp.item_id));
                scoreItem(comp.item_id, "component", false, &comp, col.target_id, ownedC, missC, colOwned, neededForCol, col.col_index);
            }
        }

        auto eligible = [&](const json& offer) {
            auto verdict = offer.value("verdict", "");
            if ((verdict != "MUST_BUY" && verdict != "BUY") || !offer["price"].is_number_integer()) return false;
            return gold >= 0 && offer["price"].get<int>() <= gold;
        };
        std::stable_sort(scored.begin(), scored.end(), [&](const auto& a, const auto& b) {
            if (eligible(a.second) != eligible(b.second)) return eligible(a.second);
            if (a.first != b.first) return a.first > b.first;
            if (a.second["price"] != b.second["price"]) return a.second["price"] < b.second["price"];
            return a.second.value("col_index", -1) < b.second.value("col_index", -1);
        });
        std::map<std::pair<int, std::string>, int> colNeedCount;
        std::unordered_map<std::string, int> invCopyCount;
        for (const auto& iid : inventory) ++invCopyCount[iid];
        for (const auto& cm : colMetas) {
            std::unordered_map<std::string, int> missById;
            for (const auto& cid : cm.missing_comp_ids) ++missById[cid];
            for (const auto& [cid, cnt] : missById) {
                int cap = cnt;
                if (cnt >= 2 && invCopyCount[cid] > 0) {
                    // Guard against synthetic/un-dimmed rows when 1 copy is already in inventory
                    bool anyDimmed = false;
                    for (const auto& col : det.shop_columns) {
                        if (col.col_index != cm.col_index) continue;
                        for (const auto& c : col.components)
                            if (c.item_id == cid && c.owned_dimmed) anyDimmed = true;
                    }
                    if (!anyDimmed) cap = std::max(1, cnt - invCopyCount[cid]);
                }
                colNeedCount[{cm.col_index, cid}] = cap;
            }
        }
        std::unordered_map<std::string, int> primaryColForId;
        std::map<std::pair<int, std::string>, int> seenColIdCount;
        std::unordered_map<std::string, int> seenLtoIdCount;
        std::vector<json> buyable, considerable;
        std::map<std::pair<int, std::string>, int> boughtInColumn;
        std::unordered_map<std::string, int> boughtLto;
        int spendNow = 0;
        std::string checkPrice;
        for (auto& candidate : scored) {
            // Six *inventory* slots are not a limit on the number of offers.
            auto obj = std::move(candidate.second);
            std::string id = obj["matched_id"].is_string() ? obj["matched_id"].get<std::string>() : "";
            std::string oKind = obj.value("kind", "");
            int colIdx = obj.value("col_index", -1);
            if (!id.empty() && oKind != "augment") {
                auto pit = primaryColForId.find(id);
                if (pit == primaryColForId.end()) {
                    primaryColForId[id] = colIdx;
                    if (colIdx < 0) ++seenLtoIdCount[id];
                    else seenColIdCount[{colIdx, id}] = 1;
                    seenIds.insert(id);
                } else {
                    if (colIdx >= 0 && colIdx == pit->second) {
                        int needInCol = colNeedCount[{colIdx, id}];
                        if (seenColIdCount[{colIdx, id}] < needInCol) ++seenColIdCount[{colIdx, id}];
                        else continue;
                    } else if (colIdx >= 0 && pit->second < 0) {
                        // LTO supplied the 1st copy; allow the primary shop column to supply remaining needed copies (e.g. 2x Bracer).
                        int needInCol = colNeedCount[{colIdx, id}];
                        int alreadySupplied = seenLtoIdCount[id] + seenColIdCount[{colIdx, id}];
                        if (alreadySupplied < needInCol) {
                            primaryColForId[id] = colIdx;
                            ++seenColIdCount[{colIdx, id}];
                        } else {
                            continue;
                        }
                    } else {
                        continue;
                    }
                }
            }
            auto verdict = obj.value("verdict", "");
            if (verdict == "MUST_BUY" || verdict == "BUY") {
                if (eligible(obj) && gold >= 0 && spendNow + obj["price"].get<int>() <= gold) {
                    spendNow += obj["price"].get<int>();
                    if (!id.empty()) {
                        if (colIdx < 0) ++boughtLto[id];
                        else ++boughtInColumn[{colIdx, id}];
                    }
                    buyable.push_back(obj);
                } else {
                    obj["verdict"] = "CONSIDER";
                    if (gold >= 0 && obj["price"].is_number_integer()) obj["over_budget"] = true;
                }
            }
            if (obj["verdict"] == "CONSIDER") {
                if (checkPrice.empty() && obj["price"].is_null()) {
                    // Never nag "Check price" when the player's gold cannot even afford the maximum-discount floor
                    // (e.g. 3600g Stormcrafter's Armor at 668g, Ghost Scepter at 344g, or augmented Blade of Alacrity at 710g)!
                    int minFloor = 300;
                    std::string kind = obj.value("kind", "");
                    std::string src = obj.value("source", "");
                    std::string augTier = obj.value("augment_tier", "");
                    int basePrice = obj.value("base_price", 0);
                    if (basePrice <= 0 && (kind == "item" || kind == "component" || kind == "antique") && !id.empty()) {
                        if (const auto* itDef = db.FindItem(id)) basePrice = itDef->value("total_cost", 0);
                    } else if (basePrice <= 0 && kind == "souvenir" && !id.empty()) {
                        if (const auto* svDef = db.FindSouvenir(id)) basePrice = svDef->value("base_cost", 0);
                    }
                    if (basePrice > 0) {
                        int augAdd = 0;
                        if (!augTier.empty()) {
                            if (augTier == "legendary") augAdd = 1200;
                            else if (augTier == "rare") augAdd = 700;
                            else if (augTier == "uncommon") augAdd = 450;
                            else augAdd = 200;
                        }
                        int baseFloor = (augAdd > 0) ? ((basePrice * 60) / 100 + augAdd) : ((basePrice * 55) / 100);
                        minFloor = std::max(250, baseFloor);
                    } else if (src == "shop_augment") {
                        if (augTier == "legendary") minFloor = 2000;
                        else if (augTier == "rare") minFloor = 1250;
                        else if (augTier == "uncommon") minFloor = 850;
                        else minFloor = 450;
                    } else if (kind == "augment") {
                        if (id == "evt_random_augment_legendary") minFloor = 1200;
                        else if (id == "evt_random_augment_rare") minFloor = 650;
                        else minFloor = 350;
                    }
                    if (gold < 0 || gold >= minFloor) checkPrice = obj.value("name", "");
                }
                considerable.push_back(obj);
            }
            obj["priority_rank"] = offers.size() + 1;
            offers.push_back(std::move(obj));
        }

        // 4. Smart Pin / Lock Advisor per shop column
        int goldAfterBuys = (gold >= 0) ? std::max(0, gold - spendNow) : -1;
        // A cheaper, lower-ranked component can still fit after an expensive
        // option was deferred. Explain every gap against the final balance.
        for (auto& obj : offers) {
            if (!obj.value("over_budget", false)) continue;
            int gap = obj.at("price").get<int>() - goldAfterBuys;
            obj["reason"] = std::string(spendNow
                ? Tr(lang, "После покупок не хватит ", "After purchases, short by ", "购买后还差", "購買後還差")
                : Tr(lang, "Не хватает ", "Short by ", "还差", "還差")) +
                std::to_string(gap) + "g. " + obj.value("reason", "");
        }
        bool willReroll = buyable.empty() && checkPrice.empty() && gold >= 850;
        std::vector<std::pair<int, json>> pinScored;
        for (const auto& cm : colMetas) {
            const json* ti = db.FindItem(cm.target_id);
            if (!ti) continue;
            std::string tName = PickLoc(*ti, "name", lang, cm.target_id);
            json tImg = ti->contains("cdn_image") ? (*ti)["cdn_image"] : json(nullptr);

            int leftoverMiss = 0;
            bool hasUnboughtNeededComp = false;
            for (const auto& cid : cm.missing_comp_ids) {
                auto& bought = boughtInColumn[{cm.col_index, cid}];
                auto& boughtFromLto = boughtLto[cid];
                if (bought > 0)
                    --bought;
                else if (boughtFromLto > 0)
                    --boughtFromLto;
                else {
                    ++leftoverMiss;
                    if (wishWatch.contains(cid) || tbWatch.contains(cid)) hasUnboughtNeededComp = true;
                }
            }

            bool souvWantsPin = souvCtx.item_to_souv.count(cm.target_id) > 0 ||
                                cm.target_id == "item_aghanims_shard" ||
                                (cm.target_id == "item_ultimate_scepter" && heroAghsSTier) ||
                                (cm.target_id == "item_ultimate_scepter_2" && !permanent(cm.target_id) && invSet.count("item_ultimate_scepter") > 0);
            bool isNewRelicCol = huntMode && collection && cm.is_antique && collection->IsNewRelic(cm.target_id, db);
            if (cm.is_pinned && (cm.col_owned || cm.is_banned || cm.is_boot_dup ||
                                 (!cm.in_wish && !cm.in_tb && !souvWantsPin && !(cm.owned_c >= 1 && cm.in_pool) &&
                                  !cm.ready_to_combine && !hasUnboughtNeededComp && !cm.has_great_deal && !isNewRelicCol))) {
                std::string rsn = cm.col_owned
                                      ? Tr(lang, "Уже собран в инвентаре — сними закреп 🔓, освободи колонку!", "Already completed in inventory — unpin 🔓 to free the column!", "物品栏已合成——取消锁定 🔓 腾出栏位！", "物品欄已合成——取消鎖定 🔓 騰出欄位！")
                                      : (cm.is_banned
                                             ? Tr(lang, "В бан-листе PvE (BKB/блинк) — сними закреп 🔓!", "In PvE ban list (BKB/Blink) — unpin 🔓!", "PvE 禁用装备（BKB/跳刀）——取消锁定 🔓！", "PvE 禁用裝備（BKB/跳刀）——取消鎖定 🔓！")
                                             : (cm.is_boot_dup
                                                    ? Tr(lang, "Финальный ботинок уже надет — сними закреп 🔓!", "Endgame boots already equipped — unpin 🔓!", "已有毕业鞋——取消锁定 🔓！", "已有畢業鞋——取消鎖定 🔓！")
                                                    : Tr(lang, "Не входит в целевую сборку — сними закреп 🔓 ради новых товаров!", "Outside your target build — unpin 🔓 for fresh offers!", "不在目标出装内——取消锁定 🔓 刷新新货！", "不在目標出裝內——取消鎖定 🔓 重骰新貨！")));
                pinScored.push_back({100, {
                    {"action", "UNPIN"}, {"col_index", cm.col_index}, {"item_id", cm.target_id},
                    {"name", tName}, {"cdn_image", tImg}, {"is_antique", cm.is_antique}, {"reason", rsn},
                }});
                continue;
            }

            if (cm.col_owned || cm.is_banned || cm.is_boot_dup) continue;
            if (leftoverMiss <= 0 && !cm.missing_comp_ids.empty()) continue;
            if (cm.missing_comp_ids.empty() && (boughtInColumn[{cm.col_index, cm.target_id}] > 0 || boughtLto[cm.target_id] > 0)) continue;

            bool souvWantsCol = souvWantsPin;
            bool wantCol = cm.in_wish || cm.in_tb || souvWantsCol || (cm.owned_c >= 1 && cm.in_pool) || isNewRelicCol || cm.has_legendary_aug;
            if (!wantCol) continue;

            bool cantAffordLeft = (goldAfterBuys >= 0 && cm.min_miss_price < (1 << 29) && cm.min_miss_price > goldAfterBuys);
            bool needPin = cm.in_wish || cm.in_tb || souvWantsCol || cm.is_antique || cm.has_great_deal || cm.has_legendary_aug || cantAffordLeft || invFull || willReroll || cm.owned_c >= 1 || isNewRelicCol;
            if (!needPin) continue;

            int pScore = (cm.in_wish ? 95 : (cm.in_tb ? 80 : (souvWantsCol ? 74 : (isNewRelicCol ? 78 : (cm.has_legendary_aug ? 76 : 55))))) + (cm.is_antique ? 18 : 0) + (cm.owned_c >= 1 ? 14 : 0) + (cm.has_great_deal ? 12 : 0) + (isNewRelicCol ? 16 : 0);
            std::string act = cm.is_pinned ? "KEEP_PIN" : "PIN";
            std::string rsn;
            if (cm.is_pinned) {
                rsn = cm.is_antique
                          ? Tr(lang, "Реликвия уже закреплена 📌 — держи до полной сборки.", "Antique is already pinned 📌 — keep it until completed.", "该古董已锁定 📌——保持锁定直到合成完毕。", "該古董已鎖定 📌——保持鎖定直到合成完畢。")
                          : Tr(lang, "Уже закреплена 📌 — отлично, доберёшь в следующей лавке.", "Already pinned 📌 — great, finish it in the next shop.", "已锁定 📌——下回合商店继续补齐。", "已鎖定 📌——下回合商店繼續補齊。");
                pScore -= 25;
            } else if (cm.has_legendary_aug && !cm.in_wish && !cm.in_tb) {
                rsn = Tr(lang, "🔥 В колонке Легендарная примочка — закрепи 📌, докупишь на следующем раунде под Ковщика/Переработуса!",
                         "🔥 Legendary augment in this column — pin 📌 to grab it next round for Smitty/Recycleseus!",
                         "🔥 本栏有传说强化——先锁定 📌，下回合买下配合老铁/破烂王！",
                         "🔥 本欄有傳說強化——先鎖定 📌，下回合買下配合小鐵/垃斯！");
            } else if (cm.is_antique) {
                rsn = cantAffordLeft
                          ? Tr(lang, "Редкая целевая реликвия — закрепи 📌, пока копишь золото!", "Rare target Antique — pin 📌 while saving gold!", "稀有目标古董——先锁定 📌 攒钱！", "稀有目標古董——先鎖定 📌 存錢！")
                          : (willReroll
                                 ? Tr(lang, "Редкая целевая реликвия — закрепи 📌 перед рероллом!", "Rare target Antique — pin 📌 before rerolling!", "稀有目标古董——刷新前务必先锁定 📌！", "稀有目標古董——重骰前務必先鎖定 📌！")
                                 : Tr(lang, "Редкая целевая реликвия — закрепи 📌, чтобы не потерять на следующем раунде.", "Rare target Antique — pin 📌 so you don't lose it next round.", "稀有目标古董——先锁定 📌 防止下回合刷掉。", "稀有目標古董——先鎖定 📌 防止下回合刷掉。"));
            } else if (cm.has_great_deal) {
                rsn = Tr(lang, "Выгодный компонент для сборки — закрепи колонку.", "A useful component for your build. Pin this column.",
                         "有适合出装的配件，建议锁定。", "有適合出裝的配件，建議鎖定。");
            } else if (cm.owned_c >= 1) {
                rsn = Tr(lang, "Часть компонентов уже куплена — закрепи 📌, чтобы спокойно дособрать слот.", "Some components already owned — pin 📌 to finish the item cleanly.", "已有部分配件——锁定 📌 稳步合成。", "已有部分配件——鎖定 📌 穩步合成。");
            } else if (invFull) {
                rsn = Tr(lang, "Слоты 6/6 забиты — закрепи 📌 колонку, пока не объединишь слот.", "Slots 6/6 full — pin 📌 this column until you combine a slot.", "物品栏 6/6 已满——先锁定 📌 等腾出格子。", "物品欄 6/6 已滿——先鎖定 📌 等騰出格子。");
            } else if (willReroll) {
                rsn = Tr(lang, "Нужный слот сборки — закрепи 📌 перед нажатием «Заменить товары»!", "Needed build slot — pin 📌 before hitting Re-roll Shop!", "目标核心装——点「刷新商店」前先锁定 📌！", "目標核心裝——點「重骰商店」前先鎖定 📌！");
            } else {
                rsn = cantAffordLeft
                          ? Tr(lang, "Ключевой слот итоговой сборки — закрепи 📌, пока копишь золото.", "Key endgame slot — pin 📌 while saving gold.", "核心目标装——先锁定 📌 等攒够钱。", "核心目標裝——先鎖定 📌 等存夠錢。")
                          : Tr(lang, "Целевой слот сборки — закрепи 📌, чтобы добрать на следующем раунде.", "Target build slot — pin 📌 to finish next round.", "目标装备栏——锁定 📌 下回合继续买。", "目標裝備欄——鎖定 📌 下回合繼續買。");
            }
            pinScored.push_back({pScore, {
                {"action", act}, {"col_index", cm.col_index}, {"item_id", cm.target_id},
                {"name", tName}, {"cdn_image", tImg}, {"is_antique", cm.is_antique}, {"reason", rsn},
            }});
        }
        std::sort(pinScored.begin(), pinScored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::string topPinName, topUnpinName;
        for (size_t i = 0; i < pinScored.size() && i < 3; i++) {
            const auto& p = pinScored[i].second;
            if (topPinName.empty() && p.value("action", "") == "PIN") topPinName = p.value("name", "");
            if (topUnpinName.empty() && p.value("action", "") == "UNPIN") topUnpinName = p.value("name", "");
            pinAdvice.push_back(p);
        }

        if (!buyable.empty()) {
            const auto& top = buyable[0];
            actionMode = "BUY_ITEMS";
            topPick = top["name"];
            headline = Tr(lang, "Бери ", "Buy ", "购买 ", "購買 ");
            for (size_t i = 0; i < buyable.size(); ++i) {
                const auto& buy = buyable[i];
                if (i) headline += " + ";
                headline += buy.value("display_name", buy.value("name", ""));
                nextSteps.push_back(std::string(Tr(lang, "Купи ", "Buy ", "购买 ", "購買 ")) + buy.value("name", "") +
                                    " (" + std::to_string(buy["price"].get<int>()) + "g)");
            }
            if (buyable.size() == 1) headline += " (" + std::to_string(spendNow) + "g)";
            summary = top.value("reason", "");
            rerollReason = std::string(Tr(lang, "Все покупки по плану — ", "All recommended purchases — ",
                                         "本轮建议购买共 ", "本輪建議購買共 ")) + std::to_string(spendNow) +
                           Tr(lang, "g, останется ", "g, leaving ", " 金币，剩余 ", " 金幣，剩餘 ") +
                           std::to_string(goldAfterBuys) + "g.";
            if (!topPinName.empty())
                nextSteps.push_back(std::string(Tr(lang, "📌 Закрепи колонку «", "📌 Pin column \"", "📌 锁定「", "📌 鎖定「")) + topPinName +
                                    Tr(lang, "» на следующий раунд.", "\" for the next round.", "」栏位留到下回合。", "」欄位留到下回合。"));
            if (!topUnpinName.empty())
                nextSteps.push_back(std::string(Tr(lang, "🔓 Сними закреп с «", "🔓 Unpin \"", "🔓 取消锁定「", "🔓 取消鎖定「")) + topUnpinName +
                                    Tr(lang, "».", "\".", "」。", "」。"));
        } else if (!checkPrice.empty()) {
            headline = std::string(Tr(lang, "Проверь цену — ", "Check price — ", "确认价格 — ", "確認價格 — ")) + checkPrice;
            summary = Tr(lang, "Цена не читается. Проверь её перед покупкой или заменой товаров.",
                         "Price unreadable. Check it before buying or rerolling.",
                         "无法读取价格，请在购买或刷新前确认。", "無法讀取價格，請在購買或重骰前確認。");
            nextSteps.push_back(headline);
        } else if (gold >= 850) {
            actionMode = "REROLL_FIRST";
            headline = !topPinName.empty()
                           ? (std::string(Tr(lang, "Закрепи 📌 ", "Pin 📌 ", "先锁定 📌 ", "先鎖定 📌 ")) + topPinName +
                              Tr(lang, " и жми реролл", " then Re-roll", " 再刷新商店", " 再重骰商店"))
                           : Tr(lang,
                                "Ничего не бери — жми реролл (Заменить товары)",
                                "Skip buying — hit Re-roll Shop",
                                "暂不购买——直接点击「刷新商店」",
                                "暫不購買——直接點擊「重骰商店」");
            summary = !topPinName.empty()
                          ? (std::string(Tr(lang, "Сначала закрепи «", "Pin \"", "先锁定「", "先鎖定「")) + topPinName +
                             Tr(lang, "», затем обнови остальные колонки (банк ", "\", then reroll the remaining columns (bank ", "」，再刷新其余栏位（当前 ", "」，再重骰其餘欄位（目前 ") +
                             std::to_string(gold) + Tr(lang, "g).", "g).", "g）。", "g）。"))
                          : (std::string(Tr(lang, "Текущая лавка не усиливает твои 6 целевых слотов. При банке ", "Current shop doesn't upgrade your 6 target slots. With ", "当前商店商品无法推进 6 格目标神装。手握 ", "目前商店商品無法推進 6 格目標神裝。手握 ")) +
                             std::to_string(gold) +
                             Tr(lang, "g выгоднее заменить товары.", "g it's better to reroll.", "g 直接刷新更划算。", "g 直接重骰更划算。"));
            shouldReroll = true;
            rerollReason = !topPinName.empty()
                               ? (std::string(Tr(lang, "Закрепи «", "Pin \"", "锁定「", "鎖定「")) + topPinName +
                                  Tr(lang, "» и реролль остальные слоты.", "\" and reroll the rest.", "」并刷新其余栏位。", "」並重骰其餘欄位。"))
                               : (std::string(Tr(lang, "Нет сильных покупок под сборку, а с ", "No strong buys for your build, and ", "没有适合当前出装的商品，", "沒有適合目前出裝的商品，")) +
                                  std::to_string(gold) +
                                  Tr(lang, "g хватит и на реролл, и на покупку.", "g is plenty to reroll and still buy.", "g 足够刷新后再买。", "g 足夠重骰後再買。"));
            if (!topUnpinName.empty())
                nextSteps.push_back(std::string(Tr(lang, "🔓 Сначала сними закреп с «", "🔓 First unpin \"", "🔓 先取消锁定「", "🔓 先取消鎖定「")) + topUnpinName + Tr(lang, "».", "\".", "」。", "」。"));
            if (!topPinName.empty())
                nextSteps.push_back(std::string(Tr(lang, "📌 Закрепи колонку «", "📌 Pin \"", "📌 刷新前先锁定「", "📌 重骰前先鎖定「")) + topPinName + Tr(lang, "» перед рероллом.", "\" before rerolling.", "」。", "」。"));
            else if (!considerable.empty() && considerable[0].value("col_index", -1) >= 0)
                nextSteps.push_back(std::string(Tr(lang, "При желании закрепи 📌 ", "Optionally pin 📌 ", "需要的话可先锁定 📌 ", "需要的話可先鎖定 📌 ")) + considerable[0].value("name", "") + Tr(lang, " перед рероллом.", " before rerolling.", " 再刷新。", " 再重骰。"));
            nextSteps.push_back(Tr(lang, "Нажми «Заменить товары».", "Click Re-roll Shop.", "点击「刷新商店」。", "點擊「重骰商店」。"));
        } else {
            actionMode = "SKIP_AND_SAVE";
            headline = !topPinName.empty()
                           ? (std::string(Tr(lang, "Закрепи 📌 ", "Pin 📌 ", "锁定 📌 ", "鎖定 📌 ")) + topPinName +
                              (gold >= 0 ? (std::string(Tr(lang, " и копи (", " & save (", " 并攒钱 (", " 並存錢 (")) + std::to_string(gold) + "g)")
                                         : std::string(Tr(lang, " и копи золото", " & save gold", " 并攒钱", " 並存錢"))))
                           : (gold >= 0
                                  ? (std::string(Tr(lang, "Ничего не покупай — копи золото (", "Skip & save gold (", "暂不购买——攒钱 (", "暫不購買——存錢 (")) + std::to_string(gold) + "g)")
                                  : std::string(Tr(lang, "Ничего не покупай — копи золото", "Skip & save gold", "暂不购买——攒钱", "暫不購買——存錢")));
            summary = !topPinName.empty()
                          ? (std::string(Tr(lang, "Пока не хватает золота на «", "Not enough gold for \"", "暂时买不起「", "暫時買不起「")) + topPinName +
                             Tr(lang, "» — закрепи колонку и доберёшь после следующего зала!", "\" yet — pin it and buy after the next room!", "」——先锁定栏位，打完下一关再来买！", "」——先鎖定欄位，打完下一關再來買！"))
                          : Tr(lang,
                               "В лавке нет приоритетных компонентов под твою сборку. Золото переносится на следующий раунд.",
                               "No priority components in shop. Unused gold carries over to the next round.",
                               "商店中没有优先配件。未花完的金钱会保留到下回合。",
                               "商店中沒有優先配件。未花完的金錢會保留到下回合。");
            rerollReason = Tr(lang,
                              "Небольшой запас золота — лучше сохранить его до следующей лавки.",
                              "Low gold reserve — better to save for the next shop.",
                              "金钱不多——留到下一轮商店更稳妥。",
                              "金錢不多——留到下一輪商店更穩妥。");
            if (!topPinName.empty())
                nextSteps.push_back(std::string(Tr(lang, "📌 Закрепи колонку «", "📌 Pin \"", "📌 锁定「", "📌 鎖定「")) + topPinName + Tr(lang, "» и переходи к следующему залу.", "\" and move to the next room.", "」并前往下一关。", "」並前往下一關。"));
            else
                nextSteps.push_back(Tr(lang, "Закрой лавку без покупок и переходи к следующему залу.", "Close shop without buying and enter the next room.", "直接关闭商店前往下一关。", "直接關閉商店前往下一關。"));
            if (!topUnpinName.empty())
                nextSteps.push_back(std::string(Tr(lang, "🔓 Сними закреп с «", "🔓 Unpin \"", "🔓 取消锁定「", "🔓 取消鎖定「")) + topUnpinName + Tr(lang, "».", "\".", "」。", "」。"));
        }
    } else if (det.screen_type == "souvenir_choice") {
        std::unordered_set<std::string> primSet;
        if (hero) for (const auto& x : hero->value("pool_souvenirs", json::array())) primSet.insert(x.get<std::string>());
        bool ownedHasDef = false;
        for (const auto& s : ownedSouvs) if (heroSTierSouvs.count(s) || univSouvs.contains(s)) ownedHasDef = true;
        int totAugs = 0;
        std::vector<std::string> augLines;
        FormatOwnedSouvenirAugments(db, ownedSouvs, lang, totAugs, augLines);

        std::vector<std::pair<int, json>> scored;
        for (const auto& card : det.souvenir_cards) {
            if (card.kind == "random_souvenir_augment" || card.kind == "random_souvenir_augment_rare" || card.kind == "random_souvenir_augment_legendary") {
                bool isLeg = (card.kind == "random_souvenir_augment_legendary");
                bool isRare = (card.kind == "random_souvenir_augment_rare");
                std::string tierLbl = isLeg
                                          ? Tr(lang, "Легендарная", "Legendary", "传奇", "傳奇")
                                          : (isRare ? Tr(lang, "Редкая", "Rare", "稀有", "稀有") : Tr(lang, "Случайная", "Random", "随机", "隨機"));
                std::string icoUrl = isLeg ? "/icons/events/evt_random_augment_legendary.png"
                                           : (isRare ? "/icons/events/evt_random_augment_rare.png" : "/icons/events/evt_random_augment.png");
                int tBonus = isLeg ? 28 : (isRare ? 10 : -4);
                int pts = 56 + tBonus;
                std::string rsn;
                if (ownedSouvs.size() == 1 && totAugs >= 1) {
                    pts = (ownedHasDef ? 92 : 74) + tBonus;
                    rsn = std::string(Tr(lang, "Возможное усиление сувенира — ", "Possible souvenir upgrade — ",
                                             "可能的纪念品强化 — ", "可能的紀念品強化 — ")) + augLines[0];
                } else if (ownedSouvs.size() >= 2 && ownedSouvs.size() <= 3 && totAugs >= 1) {
                    pts = 92 + tBonus;
                    rsn = std::string(Tr(lang, "Роллит строго на твои ", "Rolls strictly for your ", "定向强化你的 ", "定向強化你的 ")) +
                          std::to_string(ownedSouvs.size()) + Tr(lang, " сувенира (", " souvenirs (", " 个纪念品（", " 個紀念品（") +
                          JoinComma(augLines, 2) + Tr(lang, ").", ").", "）。", "）。");
                } else if (ownedSouvs.empty()) {
                    pts = isLeg ? 65 : -50;
                    rsn = isLeg ? Tr(lang, "🔥 Легендарная примочка — даже если выпадет неидеально, вставь в постоянный слот и перекуй у Ковщика в главный скилл с сохранением редкости!",
                                     "🔥 Legendary augment — even if off-plan, socket into a permanent item & reforge to your main skill at Smitty keeping Legendary tier!",
                                     "🔥 传说强化——即便词条一般，也可先插毕业装再找老铁转化为核心技能（保留传说品质）！",
                                     "🔥 傳說強化——即便詞條一般，也可先插畢業裝再找小鐵轉化為核心技能（保留傳說品質）！")
                                : Tr(lang, "У тебя ещё нет сувениров — сначала возьми сувенир.", "You don't own any souvenirs yet — pick a souvenir first.", "你还没有纪念品——先拿一个纪念品。", "你還沒有紀念品——先拿一個紀念品。");
                } else {
                    rsn = std::string(Tr(lang, "Усилит один из твоих ", "Upgrades one of your ", "强化你已拥有的 ", "強化你已擁有的 ")) +
                          std::to_string(ownedSouvs.size()) + Tr(lang, " сувениров.", " souvenirs.", " 个纪念品之一。", " 個紀念品之一。");
                }
                if (isLeg && !ownedSouvs.empty()) {
                    rsn += Tr(lang,
                              " 🔥 Легендарка: если прокнет слабо — вставь в кор-слот и перекуй у Ковщика в главный скилл с сохранением редкости!",
                              " 🔥 Legendary: if the roll is off, socket in a core item & reforge to your main skill at Smitty keeping Legendary rarity!",
                              " 🔥 传说强化：若词条不理想，插进毕业装找老铁转化为核心技能（保留传说品质）！",
                              " 🔥 傳說強化：若詞條不理想，插進畢業裝找小鐵轉化為核心技能（保留傳說品質）！");
                }
                if (card.has_curse) {
                    pts -= 8;
                    rsn += Tr(lang, " (Есть небольшой красный дебафф.)", " (Includes a minor Eldritch debuff.)", "（附带轻微红字诅咒。）", "（附帶輕微紅字詛咒。）");
                }
                scored.push_back({pts, {
                    {"name", tierLbl + Tr(lang, " примочка для сувенира", " Souvenir Augment", "纪念品强化", "紀念品強化")},
                    {"kind", "augment"}, {"slot_index", card.slot_index},
                    {"verdict", pts >= 90 ? "MUST_BUY" : (pts >= 60 ? "BUY" : "SKIP")},
                    {"priority_rank", 1}, {"price", nullptr}, {"reason", rsn},
                    {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                    {"benefit_short", (ownedSouvs.size() == 1 && !augLines.empty()) ? augLines[0] : std::string(Tr(lang, "Усилит надетый сувенир", "Boosts equipped souvenir", "强化已装备纪念品", "強化已裝備紀念品"))},
                    {"matched_id", nullptr}, {"cdn_image", icoUrl},
                    {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
                }});
            } else if (card.kind == "souvenir" && db.FindSouvenir(card.souvenir_id)) {
                const auto& s = *db.FindSouvenir(card.souvenir_id);
                std::string sName = PickLoc(s, "name", lang, card.souvenir_id);
                int pts = 42;
                std::vector<std::string> rsns;
                std::string btag;
                if (wishlistSouvs.count(card.souvenir_id)) {
                    pts += 90;
                    rsns.push_back(Tr(lang, "Из твоего Wishlist сувениров", "From your Souvenir Wishlist", "来自你的纪念品心愿单", "來自你的紀念品願望清單"));
                }
                if (heroSTierSouvs.count(card.souvenir_id)) {
                    pts += (card.souvenir_id == heroFirstSTierSouv ? 52 : 42);
                    rsns.push_back(Tr(lang, "S+ сигнатурный сувенир героя — строй билд и стакай примочки в него!", "S+ signature hero souvenir — build around it and stack augments!", "S+ 英雄质变专属纪念品——围绕它构筑并集中叠强化！", "S+ 英雄質變專屬紀念品——圍繞它構築並集中疊強化！"));
                    btag = Tr(lang, "S+ билд-определяющий сувенир героя", "S+ Build-Defining Hero Souvenir", "S+ 核心质变纪念品", "S+ 核心質變紀念品");
                } else if (univSouvs.contains(card.souvenir_id)) {
                    int up = univSouvs[card.souvenir_id].value("pts", 20);
                    std::string ut = PickRuleStr(univSouvs[card.souvenir_id], "tag", lang, "");
                    pts += up; rsns.push_back(ut); btag = ut;
                } else if (primSet.count(card.souvenir_id)) {
                    pts += 22;
                    rsns.push_back(Tr(lang, "Родной сувенир героя", "Hero's signature souvenir", "英雄专属纪念品", "英雄專屬紀念品"));
                }
                if (s.contains("augments") && s["augments"].is_array() && !s["augments"].empty()) pts += 8;
                std::string comboPartner = FindComboPartnerSouv(db, ownedSouvs, card.souvenir_id);
                if (!comboPartner.empty()) {
                    pts += 32;
                    std::string pNm = db.SouvenirName(comboPartner, lang);
                    std::string cTag = std::string(Tr(lang, "🔥 Комбо с ", "🔥 Combo with ", "🔥 与「", "🔥 與「")) +
                                       pNm + Tr(lang, "!", "!", "」强力联动！", "」強力聯動！");
                    rsns.insert(rsns.begin(), cTag);
                    btag = cTag;
                }
                bool isElite = wishlistSouvs.count(card.souvenir_id) || heroSTierSouvs.count(card.souvenir_id) ||
                               !comboPartner.empty() ||
                               (univSouvs.contains(card.souvenir_id) && univSouvs[card.souvenir_id].value("pts", 0) >= 34);
                if (!ownedSouvs.empty() && ownedHasDef && !isElite) {
                    pts -= 22;
                    rsns.insert(rsns.begin(), std::string(Tr(lang, "Разбавит пул примочек для ", "Dilutes augment pool for ", "会稀释 ", "會稀釋 ")) +
                                db.SouvenirName(ownedSouvs[0], lang) + Tr(lang, "", "", " 的强化池", " 的強化池"));
                }
                bool isColNew = (collection != nullptr && collection->IsNewSouvenir(card.souvenir_id, db));
                if (huntMode && isColNew) {
                    pts += 28;
                    std::string hTag = Tr(lang, "🏆 НОВОЕ В КОЛЛЕКЦИЮ!", "🏆 NEW FOR COLLECTION!",
                                          "🏆 收藏新解锁！", "🏆 收藏新解鎖！");
                    rsns.insert(rsns.begin(), hTag);
                    if (btag.empty()) btag = hTag;
                }
                if (card.has_curse) pts -= 12;
                std::string dshort = PickLoc(s, "description", lang, "");
                for (char& c : dshort) if (c == '\n') c = ' ';
                dshort = TruncateUtf8(dshort, 160);
                if (!dshort.empty() && rsns.size() < 2) rsns.push_back(dshort);
                scored.push_back({pts, {
                    {"name", sName}, {"kind", "souvenir"}, {"verdict", "BUY"},
                    {"priority_rank", 1}, {"price", nullptr}, {"has_curse", card.has_curse},
                    {"collection_new", isColNew}, {"slot_index", card.slot_index},
                    {"reason", JoinComma(rsns, 2)},
                    {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                    {"benefit_short", !btag.empty() ? btag : dshort},
                    {"matched_id", card.souvenir_id},
                    {"cdn_image", s.contains("cdn_image") ? s["cdn_image"] : json(nullptr)},
                    {"is_wishlist_direct", wishlistSouvs.count(card.souvenir_id) > 0},
                    {"builds_into_wishlist", json::array()},
                }});
            }
        }
        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < scored.size(); i++) {
            auto obj = scored[i].second;
            obj["priority_rank"] = (int)(i + 1);
            obj["verdict"] = (i == 0 && scored[i].first >= 60) ? "MUST_BUY" : ((i <= 1 && scored[i].first >= 40) ? "CONSIDER" : "SKIP");
            offers.push_back(std::move(obj));
        }
        actionMode = "PICK_CARD";
        if (!offers.empty()) {
            topPick = offers[0]["name"];
            headline = std::string(Tr(lang, "Бери: ", "Pick: ", "推荐选择：", "推薦選擇：")) + offers[0].value("name", "");
            summary = offers[0].value("reason", "");
            nextSteps.push_back(std::string(Tr(lang, "Выбери ", "Pick ", "选择 ", "選擇 ")) + offers[0].value("name", ""));
        } else {
            headline = Tr(lang, "Выбери награду", "Pick a reward", "选择奖励", "選擇獎勵");
        }
    } else if (det.screen_type == "augment_choice") {
        std::vector<std::pair<int, json>> scored;
        const bool isModifyMode = det.augment_modify_mode;
        const bool isBooster = !isModifyMode && (det.augment_pending_id == "evt_support_all" || det.augment_pending_id == "evt_support_adjacent");
        auto scoreAugmentCandidate = [&](const std::string& iid, int filledSocks, int emptySocks, bool hasSocketInfo, int slotIndex, int canonY) {
            if (!db.FindItem(iid)) return;
            const auto& it = *db.FindItem(iid);
            std::string itName = PickLoc(it, "name", lang, iid);
            std::vector<std::string> upgs;
            if (tbWatch.contains(iid))
                for (const auto& t : tbWatch[iid]) if (t.get<std::string>() != iid) upgs.push_back(db.ItemName(t.get<std::string>(), lang));
            int totalSocks = filledSocks + emptySocks;
            std::string sockTag = (hasSocketInfo && totalSocks > 0)
                                      ? (" (" + std::to_string(filledSocks) + "/" + std::to_string(totalSocks) + ")")
                                      : "";
            int pts = 55;
            std::string verdict = "BUY";
            std::string rsn;
            std::string ben;
            json ch = BuildUpgradeChain(db, iid, targetIds, 4, lang);
            if (!isModifyMode && hasSocketInfo && (totalSocks <= 0 || emptySocks <= 0)) {
                pts = -100;
                verdict = "SKIP";
                rsn = (totalSocks <= 0)
                          ? Tr(lang, "Нет свободных ячеек для вставки в этом слоте.", "No available sockets on this slot.", "该槽位没有可用镶孔。", "該槽位沒有可用鑲孔。")
                          : (std::string(Tr(lang, "Все ячейки уже заняты", "All sockets are already filled", "所有镶孔已满", "所有鑲孔已滿")) +
                             sockTag + Tr(lang, " — вставить примочку сюда нельзя.", " — cannot socket here.", "——无法再镶嵌。", "——無法再鑲嵌。"));
                ben = (totalSocks <= 0)
                          ? std::string(Tr(lang, "Нет ячеек", "No sockets", "无镶孔", "無鑲孔"))
                          : (std::string(Tr(lang, "Ячейки заняты", "Sockets full", "镶孔已满", "鑲孔已滿")) + sockTag);
            } else if (isModifyMode && hasSocketInfo && filledSocks <= 0) {
                pts = -100;
                verdict = "SKIP";
                rsn = Tr(lang, "В этом предмете нет примочек для улучшения.", "No augments in this item to modify.", "此装备没有可强化的词条。", "此裝備沒有可強化的詞條。");
                ben = Tr(lang, "Нет примочек", "No augments", "无强化", "無強化");
            } else {
                if (it.value("is_antique", false) || targetSet.count(iid)) {
                    pts = 110; verdict = "MUST_BUY";
                    rsn = isModifyMode
                              ? Tr(lang,
                                   "Постоянный финальный слот — улучши ключевую примочку здесь (она останется до конца забега).",
                                   "Permanent endgame slot — upgrade a key augment here (stays all run).",
                                   "常驻毕业格——优先升级此装备上的核心强化。",
                                   "常駐畢業格——優先升級此裝備上的核心強化。")
                              : Tr(lang,
                                   "Постоянный финальный слот — примочка останется с тобой до конца забега.",
                                   "Permanent endgame slot — the Augment stays with you all run.",
                                   "常驻毕业格——强化将伴随你直到通关。",
                                   "常駐畢業格——強化將伴隨你直到通關。");
                } else if (!upgs.empty()) {
                    pts = 95; verdict = "MUST_BUY";
                    rsn = std::string(Tr(lang, "При улучшении в ", "Augment transfers when upgrading into ", "合成升级为 ", "合成升級為 ")) +
                          JoinComma(upgs, 2) + Tr(lang, " примочка сохранится!", "!", " 时强化会完整保留！", " 時強化會完整保留！");
                } else if (db.temp_filler_items.count(iid)) {
                    pts = -20; verdict = "SKIP";
                    rsn = Tr(lang,
                             "Временный предмет — при продаже примочка пропадёт.",
                             "Temporary filler item — selling it destroys the Augment.",
                             "过渡装——出售后强化会一起消失。",
                             "過渡裝——出售後強化會一起消失。");
                } else {
                    rsn = Tr(lang,
                             "Хороший слот, но проверь, не планируешь ли продавать позже.",
                             "Decent slot, just make sure you won't sell it later.",
                             "不错的装备位，注意确认后期不会卖掉它。",
                             "不錯的裝備位，注意確認後期不會賣掉它。");
                }
                if (hasSocketInfo && canonY >= 610 && pts > 0) {
                    // Strongly prefer active 6-slot inventory items over dimmed backpack items (row 2, y=624),
                    // while keeping backpack positive (>0) as fallback when all active sockets are full!
                    pts -= 60;
                }
                if (isModifyMode && hasSocketInfo && filledSocks > 0 && pts > 0) {
                    pts += std::min(filledSocks, 5) * 6;
                } else if (hasSocketInfo && isBooster && filledSocks > 0 && pts > 0) {
                    pts += 28 * filledSocks;
                    rsn = std::string(Tr(lang, "🔥 Усилитель примочек (+25%): в этом слоте уже ", "🔥 Augment Booster (+25%): already holds ", "🔥 强化增幅器（+25%）：该装备已镶嵌 ", "🔥 強化增幅器（+25%）：該裝備已鑲嵌 ")) +
                          std::to_string(filledSocks) + Tr(lang, " прим. — усилит их разом! ", " augment(s) — amplifies them all! ", " 颗强化——一次性全部增幅！", " 顆強化——一次性全部增幅！") + rsn;
                } else if (hasSocketInfo && isBooster && filledSocks <= 0 && pts > 0) {
                    pts -= 55;
                } else if (hasSocketInfo && emptySocks > 0 && pts > 0) {
                    pts += std::min(emptySocks, 4) * 3;
                }
                ben = (ch.size() > 1
                           ? std::string(Tr(lang, "Сохранится при апе", "Transfers on upgrade", "升级保留强化", "升級保留強化"))
                           : (pts >= 100
                                  ? std::string(Tr(lang, "Постоянный слот", "Permanent slot", "毕业格", "畢業格"))
                                  : std::string(Tr(lang, "Временный предмет", "Temporary item", "过渡装", "過渡裝")))) + sockTag;
            }
            scored.push_back({pts, {
                {"name", itName + sockTag}, {"kind", "item"}, {"verdict", verdict},
                {"priority_rank", 1}, {"price", it.value("total_cost", 0)}, {"reason", rsn},
                {"builds_into", upgs}, {"upgrade_chain", ch},
                {"benefit_short", ben},
                {"matched_id", iid}, {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                {"is_wishlist_direct", false}, {"builds_into_wishlist", upgs},
                {"filled_sockets", hasSocketInfo ? json(filledSocks) : json(nullptr)},
                {"empty_sockets", hasSocketInfo ? json(emptySocks) : json(nullptr)},
                {"slot_index", slotIndex},
            }});
        };
        if (!det.augment_slots.empty()) {
            for (int si = 0; si < (int)det.augment_slots.size(); si++) {
                const auto& sl = det.augment_slots[si];
                scoreAugmentCandidate(sl.item_id, sl.filled_sockets, sl.empty_sockets, true, si, sl.canon_y);
            }
        } else {
            std::unordered_set<std::string> seen;
            for (const auto& iid : inventory) {
                if (seen.count(iid)) continue;
                seen.insert(iid);
                scoreAugmentCandidate(iid, 0, 0, false, -1, 0);
            }
        }
        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        // Round-1 / early-game fallback: if ALL items with open sockets are temporary fillers (e.g. sole Boots of Speed
        // on Round 1), promote the best open-socket temp item to BUY (tagged temp_fallback) so the player still gets a
        // clear socket recommendation instead of an empty overlay!
        if (!isModifyMode && !scored.empty() && scored[0].second.value("verdict", "") == "SKIP" &&
            scored[0].first > -50 &&
            (!scored[0].second["empty_sockets"].is_number_integer() || scored[0].second["empty_sockets"].get<int>() > 0)) {
            scored[0].second["verdict"] = "BUY";
            scored[0].second["temp_fallback"] = true;
            scored[0].second["reason"] = Tr(lang,
                "Единственный доступный слот со свободной ячейкой — вставь временно сюда, пока не соберёшь постоянный предмет.",
                "Only item with an open socket right now — socket here temporarily until you build a permanent slot.",
                "目前唯一有空镶孔的装备——先临时镶在这里，等合成毕业装后再更换。",
                "目前唯一有空鑲孔的裝備——先臨時鑲在這裡，等合成畢業裝後再更換。");
        }
        for (size_t i = 0; i < scored.size() && i < 6; i++) {
            auto obj = scored[i].second;
            obj["priority_rank"] = (int)(i + 1);
            offers.push_back(std::move(obj));
        }
        actionMode = "SOCKET_AUGMENT";
        if (!offers.empty() && offers[0].value("verdict", "") != "SKIP") {
            topPick = offers[0]["name"];
            const bool isTempFallback = offers[0].value("temp_fallback", false);
            headline = (isModifyMode
                            ? std::string(Tr(lang, "Улучши примочку в ", "Upgrade Augment in ", "升级此装备上的强化：", "升級此裝備上的強化："))
                            : (isTempFallback
                                   ? std::string(Tr(lang, "Вставь временно в ", "Socket temporarily into ", "临时镶嵌到 ", "臨時鑲嵌到 "))
                                   : (isBooster
                                          ? std::string(Tr(lang, "Вставь Усилитель в ", "Socket Booster into ", "将增幅器镶嵌到 ", "將增幅器鑲嵌到 "))
                                          : std::string(Tr(lang, "Вставь примочку в ", "Socket Augment into ", "将强化镶嵌到 ", "將強化鑲嵌到 "))))) +
                       offers[0].value("name", "");
            summary = offers[0].value("reason", "");
            nextSteps.push_back(std::string(isModifyMode
                                                ? Tr(lang, "Нажми на примочку внутри ", "Click an augment inside ", "点击 ", "點擊 ")
                                                : Tr(lang, "Нажми на пустую ячейку в ", "Click an empty socket on ", "点击 ", "點擊 ")) +
                                offers[0].value("name", "") + Tr(lang, ".", ".", "。", "。"));
        } else if (!offers.empty()) {
            headline = Tr(lang, "Нет свободных постоянных слотов под примочку", "No open permanent sockets available", "暂无可用的毕业装空镶孔", "暫無可用的畢業裝空鑲孔");
            summary = offers[0].value("reason", "");
        } else {
            headline = Tr(lang, "Вставь примочку в постоянный предмет", "Socket Augment into a permanent item", "将强化镶嵌到毕业装备上", "將強化鑲嵌到畢業裝備上");
            summary = Tr(lang, "Избегай вставки во временные предметы вроде Bracer.", "Avoid socketing temporary items like Bracer.", "避免镶嵌到护腕等前期过渡装上。", "避免鑲嵌到護腕等前期過渡裝上。");
        }
    } else if (det.screen_type == "event_choice") {
        std::unordered_set<std::string> iconSet;
        for (const auto& c : det.event_cards) iconSet.insert(c.icon_id);
        std::string attr = hero ? hero->value("attribute", "all") : "all";
        bool isMeleeTank = GetHeroProfile(db, heroId, lang).tank >= 2 || attr == "str";
        static const std::unordered_set<std::string> kCasters = {
            "lina", "invoker", "crystal_maiden", "keeper_of_the_light", "techies", "void_spirit",
            "venomancer", "dark_seer", "dazzle", "oracle"};
        bool isCaster = attr == "int" || kCasters.count(heroId) > 0;
        bool hasEgg = std::find(inventory.begin(), inventory.end(), "item_precious_egg") != inventory.end();
        bool isAsmodel = det.event_cards.size() == 2 && iconSet.count("evt_leave") &&
                         (iconSet.count("evt_gold") || iconSet.count("evt_hexed_bargain") || iconSet.count("evt_unwavering_condition"));
        bool isFortunechest = iconSet.count("evt_reach_for_chest") > 0;

        std::vector<std::pair<int, json>> scored;
        bool isSplashy = iconSet.count("evt_plunge") > 0 || iconSet.count("evt_splash") > 0;
        for (const auto& c : det.event_cards) {
            const std::string& eid = c.icon_id;
            std::string posLbl;
            if (det.event_cards.size() == 1) posLbl = Tr(lang, "карта", "card", "选项", "選項");
            else if (det.event_cards.size() == 2) posLbl = (c.slot_index == 0 ? Tr(lang, "левая карта", "left card", "左卡", "左卡") : Tr(lang, "правая карта", "right card", "右卡", "右卡"));
            else if (det.event_cards.size() == 3) posLbl = (c.slot_index == 0 ? Tr(lang, "левая карта", "left card", "左卡", "左卡") : (c.slot_index == 1 ? Tr(lang, "средняя карта", "middle card", "中卡", "中卡") : Tr(lang, "правая карта", "right card", "右卡", "右卡")));
            else posLbl = std::string(Tr(lang, "карта #", "card #", "选项 #", "選項 #")) + std::to_string(c.slot_index + 1);
            json imgUrl = (eid != "unknown" && eid != "evt_item") ? json("/icons/events/" + eid + ".png") : json(nullptr);
            int pts = 0;
            std::string nm, rsn, ben;

            if (eid == "evt_precious_egg") {
                if (hasEgg) {
                    pts = 120;
                    nm = Tr(lang, "Сдать яйцо (Яйкин)", "Turn in Egg (Eggmund)", "交还金蛋（蛋叔）", "交還金蛋（蛋蒙德）");
                    rsn = Tr(lang, "Гарантированные +500g каждому в команде (+2000g на пачку!), не рискуй двойной ставкой.", "Guaranteed +500g for every teammate (+2000g team total!) — don't risk double-or-nothing.", "稳拿全队每人 +500g（全队共 +2000g！），别冒双倍风险。", "穩拿全隊每人 +500g（全隊共 +2000g！），別冒雙倍風險。");
                    ben = Tr(lang, "+500g всей команде", "+500g to whole team", "全队 +500g", "全隊 +500g");
                } else if (lives == 0 || lives == 1) {
                    pts = 15;
                    nm = Tr(lang, "Взять яйцо (Яйкин)", "Take Egg (Eggmund)", "拿取金蛋（蛋叔）", "拿取金蛋（蛋蒙德）");
                    rsn = (lives == 0)
                        ? Tr(lang, "Последняя жизнь (0 запасных) — яйцо режет хил и разобьётся при смерти!", "Final life (0 revives left) — the egg cuts healing and breaks on death!", "最后一条命（0 条备用）——金蛋削弱治疗且阵亡即碎！", "最後一條命（0 條備用）——金蛋削弱治療且陣亡即碎！")
                        : Tr(lang, "Осталась 1 жизнь — яйцо режет хил и разобьётся при смерти!", "Only 1 life left — the egg cuts healing and breaks on death!", "仅剩 1 条命——金蛋削弱治疗且阵亡即碎！", "僅剩 1 條命——金蛋削弱治療且陣亡即碎！");
                    ben = Tr(lang, "Опасно на последних жизнях", "Risky on low lives", "低命数高风险", "低命數高風險");
                } else {
                    pts = 110;
                    nm = Tr(lang, "Взять яйцо (Яйкин)", "Take Egg (Eggmund)", "拿取金蛋（蛋叔）", "拿取金蛋（蛋蒙德）");
                    rsn = Tr(lang, "При 2+ жизнях бери смело: после босса каждый в команде получит по 500g!", "Safe pick at 2+ lives: after the boss, every ally receives 500g!", "2+ 条命放心拿：击败首领后全队每人获得 500g！", "2+ 條命放心拿：擊敗首領後全隊每人獲得 500g！");
                    ben = Tr(lang, "+500g каждому союзнику", "+500g per teammate", "全队每人 +500g", "全隊每人 +500g");
                }
            } else if (eid == "evt_gold") {
                if (isAsmodel) {
                    pts = (lives < 0 || lives <= 2) ? -30 : 20;
                    nm = Tr(lang, "800 золота за –1 жизнь (Асмодель)", "800 Gold for -1 Max Life (Asmodeal)", "800 金换 -1 生命上限（阿斯摩蒂尔）", "800 金換 -1 生命上限（阿斯莫迪爾）");
                    rsn = Tr(lang, "Отдавать максимум жизней ради 800g невыгодно — жизни дороже!", "Trading max life for 800g is a bad deal — lives are far more valuable!", "用生命上限换 800g 血亏——命比钱珍贵得多！", "用生命上限換 800g 血虧——命比錢珍貴得多！");
                    ben = Tr(lang, "–1 максимум жизней", "-1 Max Life", "-1 生命上限", "-1 生命上限");
                } else if (isFortunechest) {
                    pts = 55;
                    nm = Tr(lang, "Не рисковать (300g)", "Play Safe (300g)", "稳拿 300g", "穩拿 300g");
                    rsn = Tr(lang, "Шкатулка даёт в среднем 550g — математически лучше рискнуть.", "The chest averages 550g — mathematically better to open it.", "宝箱平均期望 550g——数学期望上开箱更赚。", "寶箱平均期望 550g——數學期望上開箱更賺。");
                    ben = Tr(lang, "300g без риска", "Safe 300g", "无风险 300g", "無風險 300g");
                } else if (isSplashy) {
                    pts = 86;
                    nm = Tr(lang, "Золото (+250g)", "Take Gold (+250g)", "拿走金钱 (+250g)", "拿走金錢 (+250g)");
                    rsn = Tr(lang, "Чистые 250 золота без потери HP и маны — надёжный выбор, если обмен статов невыгоден.", "Clean 250g with no HP or mana loss — safe choice when stat swaps are bad.", "白拿 250g 不掉血蓝——属性互换不划算时的稳健选择。", "白拿 250g 不掉血魔——屬性互換不划算時的穩健選擇。");
                    ben = Tr(lang, "+250g без штрафов", "+250g, no downside", "+250g 无副作用", "+250g 無副作用");
                } else {
                    if (iconSet.count("evt_grow")) {
                        pts = 60;
                        rsn = Tr(lang, "500g надёжно, но «Рост» (+25% макс. HP) намного сильнее.", "500g is safe, but Grow (+25% Max HP) is far stronger.", "500g 很稳，但「变大」(+25% 最大生命) 强得多。", "500g 很穩，但「變大」(+25% 最大生命) 強得多。");
                    } else if (iconSet.count("evt_magic_resist") || iconSet.count("evt_spell_amp")) {
                        pts = 55;
                        rsn = Tr(lang, "Примочка Электрика без минусов даёт постоянный стат.", "Zappy's downside-free Augment gives a permanent stat boost.", "闪闪的无副作用强化能提供永久属性。", "小閃的無副作用強化能提供永久屬性。");
                    } else if (iconSet.count("evt_cdr")) {
                        pts = isCaster ? 75 : 95;
                        rsn = Tr(lang, "Чистые 500g без штрафов к радиусу и КД.", "Clean 500g with no AoE or cooldown penalty.", "白拿 500g，无范围或冷却惩罚。", "白拿 500g，無範圍或冷卻懲罰。");
                    } else {
                        pts = 95;
                        rsn = Tr(lang, "Чистые 500 золота без вредных дебаффов — самый надёжный выбор.", "Clean 500g with zero downsides — the safest pick.", "白拿 500g 无任何负面效果——最稳选择。", "白拿 500g 無任何負面效果——最穩選擇。");
                    }
                    nm = Tr(lang, "Золото (+500g)", "Take Gold (+500g)", "拿走金钱 (+500g)", "拿走金錢 (+500g)");
                    ben = Tr(lang, "+500g без штрафов", "+500g, no downside", "+500g 无副作用", "+500g 無副作用");
                }
            } else if (eid == "evt_leave") {
                if (isAsmodel) {
                    pts = 115;
                    nm = Tr(lang, "Уйти (сохранить жизни)", "Leave (Keep Lives)", "离开（保住生命）", "離開（保住生命）");
                    rsn = Tr(lang, "Не отдавай максимум жизней Асмоделю — сохрани запас на боссов!", "Never sacrifice max life to Asmodeal — save your lives for bosses!", "绝不把生命上限交给阿斯摩蒂尔——留着打首领！", "絕不把生命上限交給阿斯莫迪爾——留著打首領！");
                    ben = Tr(lang, "Сохраняет жизни", "Keeps your lives", "保留生命", "保留生命");
                } else if (iconSet.count("evt_precious_egg") && (lives == 0 || lives == 1) && !hasEgg) {
                    pts = 105;
                    nm = Tr(lang, "Уйти (не брать яйцо)", "Leave (Skip Egg)", "离开（不拿金蛋）", "離開（不拿金蛋）");
                    rsn = Tr(lang, "При 0–1 жизни лучше уйти без дебаффа на хил.", "On your last life it's safer to leave without the healing debuff.", "命数紧张时离开避免减治疗负面。", "命數緊張時離開避免減治療負面。");
                    ben = Tr(lang, "Без дебаффа", "No debuff", "无负面效果", "無負面效果");
                } else if (iconSet.count("evt_support_all") || iconSet.count("evt_extra_charge")) {
                    bool lowG = (gold >= 0 && gold < 1500);
                    bool tightForLife = (lives >= 0 && lives <= 1 && gold >= 0 && gold < 2000);
                    pts = (lowG || tightForLife) ? 90 : 45;
                    nm = Tr(lang, "Уйти (сохранить золото)", "Leave (Save Gold)", "离开（留钱）", "離開（留錢）");
                    rsn = lowG ? Tr(lang, "Золота немного — лучше потратить его в лавке.", "Gold is tight — save it for the shop.", "金钱不多——留着进商店更划算。", "金錢不多——留著進商店更划算。")
                               : Tr(lang, "Уходи, если не хочешь тратить 1000–2000g.", "Leave if you don't want to spend 1000–2000g.", "若不想花 1000–2000g 可直接离开。", "若不想花 1000–2000g 可直接離開。");
                    ben = Tr(lang, "Экономит золото", "Saves gold", "省下金钱", "省下金錢");
                } else {
                    pts = 35;
                    nm = Tr(lang, "Уйти", "Leave", "离开", "離開");
                    rsn = Tr(lang, "Выйти без обмена.", "Exit without trading.", "直接离开不做交换。", "直接離開不做交換。");
                    ben = Tr(lang, "Пропустить", "Skip", "跳过", "跳過");
                }
            } else if (eid == "evt_grow") {
                pts = 130;
                nm = Tr(lang, "Рост (+25% макс. HP)", "Grow (+25% Max HP)", "变大 (+25% 最大生命)", "變大 (+25% 最大生命)");
                rsn = Tr(lang, "IMBA для PvE: +25% макс. HP всего за –15 MS — бери не думая!", "OP in PvE: +25% Max HP for just -15 MS — instant snap-pick!", "PvE 神级奖励：仅扣 15 移速换 +25% 最大生命——无脑必拿！", "PvE 神級獎勵：僅扣 15 移速換 +25% 最大生命——無腦必拿！");
                ben = Tr(lang, "+25% макс. HP, –15 MS", "+25% Max HP, -15 MS", "+25% 最大生命, -15 移速", "+25% 最大生命, -15 移速");
            } else if (eid == "evt_shrink") {
                pts = -15;
                nm = Tr(lang, "Сушка (+65 MS / –10% HP)", "Shrink (+65 MS / -10% Max HP)", "缩小 (+65 移速 / -10% 最大生命)", "縮小 (+65 移速 / -10% 最大生命)");
                rsn = Tr(lang, "Терять 10% макс. HP в PvE опасно — пропускай ради HP или золота.", "Losing 10% Max HP in PvE is risky — skip for HP or gold.", "PvE 中失去 10% 最大生命风险很高——跳过拿生命或金钱。", "PvE 中失去 10% 最大生命風險很高——跳過拿生命或金錢。");
                ben = Tr(lang, "+65 MS, –10% макс. HP", "+65 MS, -10% Max HP", "+65 移速, -10% 最大生命", "+65 移速, -10% 最大生命");
            } else if (eid == "evt_cdr") {
                pts = isCaster ? 98 : 68;
                nm = Tr(lang, "Быстрые перезарядки (–9% КД)", "Fast Cooldowns (-9% CDR)", "快速冷却 (-9% 冷却)", "快速冷卻 (-9% 冷卻)");
                rsn = isCaster ? Tr(lang, "–9% КД за –30 AoE отлично сидит на кастере.", "-9% cooldown reduction for -30 AoE is great on casters.", "-9% 冷却仅扣 30 范围，非常适合法师。", "-9% 冷卻僅扣 30 範圍，非常適合法師。")
                               : Tr(lang, "–30 радиуса режет АоЕ — на милишнике 500g надёжнее.", "-30 AoE still hurts melee — 500g is safer here.", "-30 范围影响近战清怪——拿 500g 更稳。", "-30 範圍影響近戰清怪——拿 500g 更穩。");
                ben = Tr(lang, "–9% КД, –30 AoE", "-9% CDR, -30 AoE", "-9% 冷却, -30 范围", "-9% 冷卻, -30 範圍");
            } else if (eid == "evt_aoe") {
                pts = 52;
                nm = Tr(lang, "Большие радиусы (+65 AoE)", "Bigger AoE (+65 AoE)", "扩大范围 (+65 范围)", "擴大範圍 (+65 範圍)");
                rsn = Tr(lang, "Штраф +8% к КД всё ещё болезненный — чаще лучше 500g или –9% КД.", "+8% cooldown penalty still hurts — usually prefer 500g or -9% CDR.", "+8% 冷却惩罚依然较伤——通常优先 500g 或 -9% 冷却。", "+8% 冷卻懲罰依然較傷——通常優先 500g 或 -9% 冷卻。");
                ben = Tr(lang, "+65 AoE, +8% КД", "+65 AoE, +8% CD", "+65 范围, +8% 冷却", "+65 範圍, +8% 冷卻");
            } else if (eid == "evt_extra_charge") {
                bool cb = (gold < 0 || gold >= 2400);
                pts = cb ? 68 : 20;
                nm = Tr(lang, "Примочка +1 заряд (2000g)", "+1 Charge Augment (2000g)", "+1 充能强化 (2000g)", "+1 充能強化 (2000g)");
                rsn = cb ? Tr(lang, "Сильна для активного слота при запасе золота.", "Strong on active slots when you have spare gold.", "金钱充裕时配合核心主动装很强。", "金錢充裕時配合核心主動裝很強。")
                         : Tr(lang, "Дорого (2000g) — лучше кор-артефакт в лавке.", "Too pricey (2000g) — buy a core item in shop instead.", "太贵 (2000g)——留着去商店买核心装更好。", "太貴 (2000g)——留著去商店買核心裝更好。");
                ben = Tr(lang, "+1 заряд (2000g)", "+1 Charge (2000g)", "+1 充能 (2000g)", "+1 充能 (2000g)");
            } else if (eid == "evt_support_all") {
                bool cb = (gold < 0 || gold >= 1500);
                bool safeLives = (lives != 0 && lives != 1) || (gold >= 2000);
                pts = (cb && safeLives) ? 98 : 35;
                nm = Tr(lang, "Усилитель примочек (1000g)", "Augment Booster (1000g)", "全强化增幅器 (1000g)", "全強化增幅器 (1000g)");
                rsn = cb ? Tr(lang, "Стакай лучшие примочки в ОДИН слот и вставляй Усилитель — бафнет их все разом!", "Stack your best Augments in ONE item and socket Booster — amplifies all of them at once!", "把最强强化集中镶到同一件装备再插增幅器——一次性全部翻倍增强！", "把最強強化集中鑲到同一件裝備再插增幅器——一次性全部加倍增強！")
                         : Tr(lang, "Сначала обеспечь базу и жизни.", "Secure core items and lives first.", "先确保基础装备和生命数。", "先確保基礎裝備與生命數。");
                ben = Tr(lang, "Баф ВСЕХ примочек слота", "Buffs ALL Augments in slot", "增幅该装备所有强化", "增幅該裝備所有強化");
            } else if (eid == "evt_reach_for_chest") {
                pts = 115;
                nm = Tr(lang, "Открыть шкатулку (100–1000g)", "Open Chest (100–1000g)", "打开宝箱 (100–1000g)", "開啟寶箱 (100–1000g)");
                rsn = Tr(lang, "Средний дроп 550g против 300g — почти в 2 раза выгоднее!", "Averages 550g vs 300g — nearly 2× expected value!", "平均产出 550g 对比稳拿 300g——期望接近翻倍！", "平均產出 550g 對比穩拿 300g——期望接近翻倍！");
                ben = Tr(lang, "Среднее 550g", "Avg 550g", "平均 550g", "平均 550g");
            } else if (eid == "evt_glass_cannon") {
                pts = (isMeleeTank || lives == 0 || lives == 1) ? 10 : 72;
                nm = Tr(lang, "Стеклянная пушка (+10%/+10%)", "Glass Cannon (+10% / +10%)", "玻璃大炮 (+10% / +10%)", "玻璃大砲 (+10% / +10%)");
                rsn = isMeleeTank ? Tr(lang, "+10% входящего урона на милишнике смертельно — бери 500g!", "+10% damage taken is fatal on melee — take 500g instead!", "近战多受 10% 伤害极易暴毙——选 500g！", "近戰多受 10% 傷害極易暴斃——選 500g！")
                                  : Tr(lang, "Опасно на боссах.", "Risky against boss bursts.", "首领战高风险。", "首領戰高風險。");
                ben = Tr(lang, "+10% урона / +10% вх.", "+10% dmg / +10% taken", "+10% 伤害 / +10% 易伤", "+10% 傷害 / +10% 易傷");
            } else if (eid == "evt_magic_resist") {
                pts = isMeleeTank ? 120 : 85;
                nm = Tr(lang, "Сопротивление магии (+15%)", "Magic Resistance (+15%)", "魔法抗性 (+15%)", "魔法抗性 (+15%)");
                rsn = Tr(lang, "Чистые +15% маг. резиста БЕЗ минусов — топ выживаемость!", "Pure +15% Magic Resistance with ZERO downsides — top survival!", "纯白赚 +15% 魔抗无任何副作用——顶级生存！", "純白賺 +15% 魔抗無任何副作用——頂級生存！");
                ben = Tr(lang, "+15% магреза", "+15% Magic Resist", "+15% 魔抗", "+15% 魔抗");
            } else if (eid == "evt_spell_amp") {
                pts = isCaster ? 115 : 60;
                nm = Tr(lang, "Урон от заклинаний (+8%)", "Spell Amplification (+8%)", "技能增强 (+8%)", "技能增強 (+8%)");
                rsn = isCaster ? Tr(lang, "Чистые +8% к урону всех скиллов без штрафов!", "Free +8% Spell Amp with zero penalties!", "无副作用白赚 +8% 全技能增伤！", "無副作用白賺 +8% 全技能增傷！")
                               : Tr(lang, "Милишнику +15% магреза важнее.", "+15% Magic Resist is better on melee.", "近战更需要 +15% 魔抗。", "近戰更需要 +15% 魔抗。");
                ben = Tr(lang, "+8% маг. урона", "+8% Spell Amp", "+8% 技能增强", "+8% 技能增強");
            } else if (eid == "evt_plunge" || eid == "evt_splash") {
                bool isPl = (eid == "evt_plunge");
                int loss = c.stat_loss_amount > 0 ? c.stat_loss_amount : (isPl ? 20 : 5);
                int amt = c.stat_amount > 0 ? c.stat_amount : (isPl ? 30 : 10);
                std::string baseNm = isPl ? Tr(lang, "Погружение", "Plunge", "跳水强化", "跳水強化")
                                          : Tr(lang, "Всплеск", "Splash", "水花强化", "水花強化");
                auto statNm = [&](const std::string& st) -> std::string {
                    if (st == "str") return Tr(lang, "силы", "STR", "力量", "力量");
                    if (st == "agi") return Tr(lang, "ловкости", "AGI", "敏捷", "敏捷");
                    if (st == "int") return Tr(lang, "интеллекта", "INT", "智力", "智力");
                    return "";
                };
                auto statShort = [&](const std::string& st) -> std::string {
                    if (st == "str") return Tr(lang, "Сил", "STR", "力", "力");
                    if (st == "agi") return Tr(lang, "Ловк", "AGI", "敏", "敏");
                    if (st == "int") return Tr(lang, "Инт", "INT", "智", "智");
                    return "?";
                };
                if (!c.stat_gain.empty() && !c.stat_loss.empty()) {
                    std::string g = c.stat_gain, l = c.stat_loss;
                    nm = baseNm + " (+" + std::to_string(amt) + " " + statNm(g) + " / –" + std::to_string(loss) + " " + statNm(l) + ")";
                    ben = "+" + std::to_string(amt) + " " + statShort(g) + " / –" + std::to_string(loss) + " " + statShort(l);
                    int hpDelta = (l == "str" ? loss : amt) * 22;
                    int manaDelta = (l == "int" ? loss : amt) * 12;
                    if (globalSouvCtx.has_gorgons_gem && g == "int") {
                        pts = isPl ? 132 : 112;
                        rsn = std::string(Tr(lang, "🔥 IMBA под Gorgon's Gem: +", "🔥 OP with Gorgon's Gem: +", "🔥 戈尔贡宝石神级收益：+", "🔥 戈爾貢寶石神級收益：+")) +
                              std::to_string(amt) + Tr(lang, " Интеллекта (+", " INT (+", " 智力（+", " 智力（+") +
                              std::to_string(manaDelta) + Tr(lang, " маны = Щит Маны вместо HP)!", " mana = Mana Shield HP)!", " 蓝量 = 魔法护盾血量）！", " 魔量 = 魔法護盾血量）！");
                        ben = "+" + std::to_string(manaDelta) + Tr(lang, " маны (Gorgon's Gem)", " MP (Gorgon's Gem)", " 蓝（戈尔贡宝石）", " 魔（戈爾貢寶石）");
                    } else if (globalSouvCtx.has_gorgons_gem && l == "int") {
                        pts = isPl ? -40 : -18;
                        rsn = std::string(Tr(lang, "⚠️ ОПАСНО под Gorgon's Gem: срезает –", "⚠️ DANGER with Gorgon's Gem: cuts -", "⚠️ 戈尔贡宝石致命惩罚：扣 -", "⚠️ 戈爾貢寶石致命懲罰：扣 -")) +
                              std::to_string(manaDelta) + Tr(lang, " маны (твой главный щит выживания)!", " mana (your main survival shield)!", " 蓝量（你的核心生存护盾）！", " 魔量（你的核心生存護盾）！");
                        ben = "–" + std::to_string(manaDelta) + Tr(lang, " маны (пропускай!)", " MP (skip!)", " 蓝（跳过！）", " 魔（跳過！）");
                    } else if (l == "str") {
                        pts = isPl ? (isMeleeTank ? -35 : -15) : (isMeleeTank ? 5 : 22);
                        rsn = std::string(Tr(lang, "⚠️ ОПАСНО: срезает –", "⚠️ DANGER: cuts -", "⚠️ 危险：直接扣除 -", "⚠️ 危險：直接扣除 -")) +
                              std::to_string(loss) + Tr(lang, " Силы (–", " STR (-", " 力量（-", " 力量（-") + std::to_string(hpDelta) +
                              Tr(lang, " макс. HP)! В PvE терять HP критично — лучше бери золото!", " Max HP)! Losing HP in PvE is brutal — take gold instead!", " 最大生命）！PvE 掉血上限很致命——拿钱更稳！", " 最大生命）！PvE 掉血上限很致命——拿錢更穩！");
                        ben = "–" + std::to_string(hpDelta) + Tr(lang, " HP (пропускай!)", " HP (skip!)", " 生命（跳过！）", " 生命（跳過！）");
                    } else if (g == "str") {
                        if (l == "int") {
                            pts = isCaster ? (isPl ? 72 : 84) : (isPl ? 124 : 104);
                            rsn = isCaster
                                      ? (std::string(Tr(lang, "Даёт +", "Grants +", "获得 +", "獲得 +")) + std::to_string(hpDelta) +
                                         Tr(lang, " HP, но срезает –", " HP, but cuts -", " 生命，但扣除 -", " 生命，但扣除 -") + std::to_string(manaDelta) +
                                         Tr(lang, " маны — бери, только если хватает маны.", " mana — only take if your mana pool is comfortable.", " 魔法——蓝量充足时再拿。", " 魔力——魔量充足時再拿。"))
                                      : (std::string(Tr(lang, "IMBA для PvE: +", "OP in PvE: +", "PvE 超赚：+", "PvE 超賺：+")) + std::to_string(amt) +
                                         Tr(lang, " Силы (+", " STR (+", " 力量（+", " 力量（+") + std::to_string(hpDelta) +
                                         Tr(lang, " макс. HP) без потери урона/брони!", " Max HP) with zero DPS/armor loss!", " 最大生命），完全不掉输出和护甲！", " 最大生命），完全不掉輸出與護甲！"));
                            ben = "+" + std::to_string(hpDelta) + " HP / –" + std::to_string(manaDelta) + Tr(lang, " маны", " MP", " 蓝", " 魔");
                        } else {
                            bool isAgiHero = (attr == "agi");
                            pts = isAgiHero ? (isPl ? 48 : 65) : (isPl ? 118 : 102);
                            rsn = isAgiHero
                                      ? (std::string(Tr(lang, "Даёт +", "Grants +", "获得 +", "獲得 +")) + std::to_string(hpDelta) +
                                         Tr(lang, " HP, но режет твой основной стат (Ловкость) — 250g спокойнее.", " HP, but cuts your primary stat (Agility) — 250g is safer.", " 生命，但会削减你的主属性（敏捷）——拿 250g 更稳。", " 生命，但會削減你的主屬性（敏捷）——拿 250g 更穩。"))
                                      : (std::string(Tr(lang, "Отличный буст выживаемости: +", "Huge survival boost: +", "极佳生存收益：+", "極佳生存收益：+")) + std::to_string(amt) +
                                         Tr(lang, " Силы (+", " STR (+", " 力量（+", " 力量（+") + std::to_string(hpDelta) +
                                         Tr(lang, " макс. HP) за некритичную потерю ловкости!", " Max HP) for a minor Agility trade!", " 最大生命），损失敏捷几乎无伤！", " 最大生命），損失敏捷幾乎無傷！"));
                            ben = "+" + std::to_string(hpDelta) + " HP";
                        }
                    } else if (g == "agi" && l == "int") {
                        bool isAgiHero = (attr == "agi");
                        if (isAgiHero) {
                            pts = isPl ? 116 : 98;
                            rsn = std::string(Tr(lang, "Топ для ловкача: +", "Top pick for Agi hero: +", "敏核必拿：+", "敏核必拿：+")) +
                                  std::to_string(amt) + Tr(lang, " урона, брони и скорости атаки без потери HP!", " damage, armor & attack speed with zero HP loss!", " 攻击力、护甲与攻速且不掉血！", " 攻擊力、護甲與攻速且不掉血！");
                            ben = "+" + std::to_string(amt) + Tr(lang, " урона/АС (без потери HP)", " dmg/AS (no HP loss)", " 攻速/护甲（不掉血）", " 攻速/護甲（不掉血）");
                        } else if (isCaster) {
                            pts = isPl ? 10 : 25;
                            rsn = std::string(Tr(lang, "Срезает –", "Cuts -", "扣除 -", "扣除 -")) + std::to_string(manaDelta) +
                                  Tr(lang, " маны и основной стат кастера — пропускай, бери золото!", " mana and your main caster stat — skip and take gold!", " 魔法并削弱法师主属性——跳过拿钱！", " 魔力並削弱法師主屬性——跳過拿錢！");
                        } else {
                            pts = isPl ? 56 : 64;
                            rsn = std::string(Tr(lang, "Даёт броню и скорость атаки, но режет –", "Gives armor & AS, but cuts -", "提供护甲与攻速，但扣 -", "提供護甲與攻速，但扣 -")) +
                                  std::to_string(manaDelta) + Tr(lang, " маны (на ранней стадии можешь остаться без маны — 250g надёжнее).", " mana (can starve early mana — 250g is safer).", " 魔法（前期容易缺蓝，250g 更稳）。", " 魔力（前期容易缺魔，250g 更穩）。");
                            ben = "+" + std::to_string(amt) + Tr(lang, " АС / –", " AS / -", " 攻速 / -", " 攻速 / -") + std::to_string(manaDelta) + Tr(lang, " маны", " MP", " 蓝", " 魔");
                        }
                    } else if (g == "int" && l == "agi") {
                        if (isCaster) {
                            pts = isPl ? 104 : 94;
                            rsn = std::string(Tr(lang, "Много маны (+", "Tons of mana (+", "大量蓝量（+", "大量魔量（+")) + std::to_string(manaDelta) +
                                  Tr(lang, ") и урона для кастера без потери HP!", ") and spell power for casters without losing HP!", "）与法系输出，且不掉生命值！", "）與法系輸出，且不掉生命值！");
                            ben = "+" + std::to_string(manaDelta) + Tr(lang, " маны (без потери HP)", " MP (no HP loss)", " 蓝量（不掉血）", " 魔量（不掉血）");
                        } else {
                            pts = isPl ? 22 : 35;
                            rsn = Tr(lang, "Терять броню и скорость атаки ради интеллекта на этом герое невыгодно — лучше 250g.", "Trading armor & attack speed for Int isn't worth it on this hero — take 250g.", "这个英雄用护甲攻速换智力不划算——拿 250g 更好。", "這個英雄用護甲攻速換智力不划算——拿 250g 更好。");
                        }
                    } else {
                        pts = 45;
                        rsn = std::string(Tr(lang, "Обмен статов +", "Stat swap +", "属性互换 +", "屬性互換 +")) + std::to_string(amt) + "/−" + std::to_string(loss) +
                              Tr(lang, " — оцени, не просядут ли HP или мана.", " — check if HP or mana suffers.", "——注意别掉太多血量或蓝量。", "——注意別掉太多血量或魔量。");
                    }
                } else {
                    pts = 35;
                    nm = baseNm + " (+" + std::to_string(amt) + "/−" + std::to_string(loss) + Tr(lang, " стата)", " attr)", " 属性)", " 屬性)");
                    rsn = Tr(lang,
                             "Обмен статов у Брызгуна: бери только если даёт Силу (+HP) или твой главный стат без потери Силы.",
                             "Splashy stat swap: only take if it gives Strength (+HP) or your primary stat without losing Strength.",
                             "斯小拉属性交换：仅在增加力量（血量）或不扣力量换主属性时拿取。",
                             "小潑屬性交換：僅在增加力量（血量）或不扣力量換主屬性時拿取。");
                    ben = std::string(Tr(lang, "Обмен +", "Swap +", "互换 +", "互換 +")) + std::to_string(amt) + "/−" + std::to_string(loss);
                }
            } else if (eid == "evt_hexed_bargain") {
                pts = 5;
                nm = Tr(lang, "Заклятая сделка (–1 жизнь)", "Hexed Bargain (-1 Max Life)", "诅咒交易 (-1 生命上限)", "詛咒交易 (-1 生命上限)");
                rsn = Tr(lang, "Отдавать максимум жизней ради скидки не стоит — жми «Уйти».", "Sacrificing max life for a discount is not worth it — choose Leave.", "用生命上限换折扣不划算——选择离开。", "用生命上限換折扣不划算——選擇離開。");
                ben = Tr(lang, "–1 макс. жизнь", "-1 Max Life", "-1 生命上限", "-1 生命上限");
            } else if (eid == "evt_unwavering_condition") {
                pts = -40;
                nm = Tr(lang, "Unwavering Condition (–1 жизнь)", "Unwavering Condition (-1 Max Life)", "坚定条件 (-1 生命上限)", "堅定條件 (-1 生命上限)");
                rsn = Tr(lang, "Ограничивает HP и забирает жизнь — жми «Уйти»!", "Caps your HP and takes a life — hit Leave!", "限制血量还扣命——立刻离开！", "限制血量還扣命——立刻離開！");
                ben = Tr(lang, "Мусор", "Skip", "陷阱", "陷阱");
            } else if (eid == "evt_fill_slots") {
                pts = 85;
                nm = Tr(lang, "Заполнить ячейки (Проносчик)", "Fill Sockets (Shifty)", "填满镶孔（老滑头）", "填滿鑲孔（小滑）");
                rsn = Tr(lang, "Отдай второстепенный слот — через 2 зала вернёт со всеми примочками (поздно в забеге может не окупиться).", "Hand over a secondary slot — returns in 2 rooms with every socket filled (risky late in the run).", "交出一件副装备——2 关后全部镶满强化返还（后期慎用）。", "交出一件副裝備——2 關後全部鑲滿強化返還（後期慎用）。");
                ben = Tr(lang, "Все ячейки за 2 зала", "Full sockets in 2 rooms", "2 关后满孔返还", "2 關後滿孔返還");
            } else if (eid == "evt_convert_augments") {
                pts = 102;
                nm = Tr(lang, "Наладить примочки (Ковщик)", "Tune Augments (Smitty)", "调整强化（老铁）", "轉化強化（小鐵）");
                rsn = Tr(lang, "🔥 Перекуёт ВСЕ примочки выбранного слота в твой главный скилл с сохранением редкости — идеально для чужих Легендарок и Редких!", "🔥 Reforges ALL augments on a chosen item onto your main skill while keeping their rarities — ideal for off-skill Legendaries & Rares!", "🔥 将指定装备上所有强化集中转化为你的核心技能且保留稀有度——完美消化副技能传说/稀有强化！", "🔥 將指定裝備上所有強化集中轉化為你的核心技能且保留稀有度——完美消化副技能傳說/稀有強化！");
                ben = Tr(lang, "Перековка в главный скилл", "Reforge to Main Skill", "定向转化为主技能", "定向轉化為主技能");
            } else if (eid == "evt_scrap") {
                pts = 96;
                nm = Tr(lang, "Разбить предмет (Переработус)", "Scrap Item (Recycleseus)", "拆解物品（破烂王）", "拆解道具（垃斯）");
                rsn = Tr(lang, "🔥 Разбирает побочную/недорогую шмотку и извлекает ВСЕ её примочки, чтобы вставить в твой главный слот (а затем перековать у Ковщика)!", "🔥 Breaks a spare/off-build item and extracts ALL its Augments to socket into your core slot (then reforge at Smitty)!", "🔥 拆解过渡/副装并抽出全部强化插进毕业装（再配合老铁定向转化）！", "🔥 拆解過渡/副裝並抽出全部強化插進畢業裝（再配合小鐵定向轉化）！");
                ben = Tr(lang, "Перенос примочек", "Transfer Augments", "转移强化", "轉移強化");
            } else if (eid == "evt_upgrade_duplicate") {
                pts = 115;
                nm = Tr(lang, "Дублировать примочку (Копирка)", "Duplicate Augment (Ditto)", "复制强化（复印哥）", "複製強化（小同）");
                rsn = Tr(lang, "Создаст копию лучшей Редкой/Легендарной примочки в главном слоте!", "Creates a copy of your best Rare/Legendary Augment in your core item!", "复制你最强的一颗稀有/传奇强化！", "複製你最強的一顆稀有/傳奇強化！");
                ben = Tr(lang, "Копия примочки", "Copy Augment", "复制最强强化", "複製最強強化");
            } else if (eid == "evt_random_augment_legendary") {
                pts = 128;
                nm = Tr(lang, "Легендарная случайная примочка", "Legendary Random Augment", "传奇随机强化", "傳奇隨機強化");
                rsn = Tr(lang, "🔥 Легендарка — почти всегда топ-1! Вставь в постоянный слот: даже если выпадет не тот скилл, Ковщик перекуёт её в главный с сохранением Легендарной редкости!", "🔥 Legendary Augment — almost always #1! Socket into a permanent item: even if it rolls off-skill, Smitty converts it to your main skill keeping Legendary rarity!", "🔥 传奇强化几乎永远第一！插进毕业装：即使随机到副技能，老铁也能保留传奇品质转化为核心技能！", "🔥 傳奇強化幾乎永遠第一！插進畢業裝：即使隨機到副技能，小鐵也能保留傳奇品質轉化為核心技能！");
                ben = Tr(lang, "Легендарка (+Ковщик)", "Legendary (+Smitty)", "传奇强化（+老铁）", "傳奇強化（+小鐵）");
            } else if (eid == "evt_random_augment_rare") {
                pts = 104;
                nm = Tr(lang, "Редкая случайная примочка", "Rare Random Augment", "稀有随机强化", "稀有隨機強化");
                rsn = Tr(lang, "Сильная редкая примочка — отличный бесплатный буст, вставляй в постоянный слот!", "Strong Rare Augment — awesome free boost, socket into a permanent item!", "强力稀有强化——优质免费提升，请镶到毕业装上！", "強力稀有強化——優質免費提升，請鑲到畢業裝上！");
                ben = Tr(lang, "Редкая примочка", "Rare Augment", "稀有强化", "稀有強化");
            } else if (eid == "evt_random_augment") {
                pts = 82;
                nm = Tr(lang, "Случайная примочка", "Random Augment", "随机强化", "隨機強化");
                rsn = Tr(lang, "Полезная случайная примочка — хорошо, если нет более сильной награды вроде +25% HP или легендарки.", "Useful random Augment — solid when no stronger reward like +25% HP or Legendary is offered.", "实用的免费强化——没有 +25% 生命或传奇强化时很不错。", "實用的免費強化——沒有 +25% 生命或傳奇強化時很不錯。");
                ben = Tr(lang, "Случайная примочка", "Random Augment", "随机强化", "隨機強化");
            } else if (eid == "evt_souvenir_upgrader") {
                pts = ownedSouvs.empty() ? 20 : 112;
                nm = Tr(lang, "Улучшение сувенира", "Souvenir Upgrader", "纪念品升级", "紀念品升級");
                rsn = ownedSouvs.empty()
                          ? Tr(lang, "Сначала нужен хотя бы 1 сувенир.", "You need at least 1 souvenir first.", "需先拥有至少 1 件纪念品。", "需先擁有至少 1 件紀念品。")
                          : Tr(lang, "Апает твой ключевой сувенир без разбавления пула — топ выбор!", "Upgrades your key souvenir without diluting the pool — top pick!", "不稀释强化池直接强化核心纪念品——顶级选择！", "不稀釋強化池直接強化核心紀念品——頂級選擇！");
                ben = Tr(lang, "Апгрейд сувенира", "Souvenir Upgrade", "升级纪念品", "升級紀念品");
            } else if (eid == "evt_tool_duplicate") {
                pts = 114;
                nm = Tr(lang, "Дубликатор примочки", "Augment Duplicator", "强化复制工具", "強化複製工具");
                rsn = Tr(lang, "Позволяет скопировать твою лучшую Редкую/Легендарную примочку!", "Lets you copy your best Rare or Legendary Augment!", "可复制你最强的稀有或传奇强化！", "可複製你最強的稀有或傳奇強化！");
                ben = Tr(lang, "Копия примочки", "Copy Augment", "复制强化", "複製強化");
            } else if (eid == "evt_tool_upgrade") {
                pts = 106;
                nm = Tr(lang, "Повышение редкости примочки", "Augment Rarity Upgrader", "强化品质升级工具", "強化品質升級工具");
                rsn = Tr(lang, "Повышает редкость выбранной примочки (до Редкой / Легендарной)!", "Upgrades a chosen Augment's rarity (up to Rare / Legendary)!", "提升指定强化的稀有度（最高可升至传奇）！", "提升指定強化的稀有度（最高可升至傳奇）！");
                ben = Tr(lang, "Ап редкости", "Rarity Upgrade", "品质升级", "品質升級");
            } else if (eid == "evt_tool_extract") {
                pts = 78;
                nm = Tr(lang, "Экстрактор примочек", "Augment Extractor", "强化拆卸工具", "強化拆卸工具");
                rsn = Tr(lang, "Достанет ценную примочку из временного слота, чтобы переставить в кор.", "Extracts a valuable Augment from a temporary slot to move onto a core item.", "从过渡装中拆出强力强化，移到毕业装上。", "從過渡裝中拆出強力強化，移到畢業裝上。");
                ben = Tr(lang, "Перенос примочки", "Move Augment", "拆卸转移", "拆卸轉移");
            } else if (eid == "evt_tool_cleanse") {
                pts = 74;
                nm = Tr(lang, "Очиститель примочек", "Augment Cleanser", "强化净化工具", "強化淨化器");
                rsn = Tr(lang, "Снимает красный дебафф (порчу) с выбранной примочки в предмете — полезно, если прокнуло жёсткое проклятие в кор-слоте.", "Removes the red Eldritch curse from a socketed Augment — great if a harsh curse hit a core slot.", "清除已镶嵌强化的红色诅咒——若核心装中了强力负面词条非常实用。", "清除已鑲嵌強化的紅色詛咒——若核心裝中了強力負面詞條非常實用。");
                ben = Tr(lang, "Снять порчу с примочки", "Cleanse Augment curse", "清除强化诅咒", "清除強化詛咒");
            } else if (eid == "evt_support_adjacent") {
                pts = 84;
                nm = Tr(lang, "Усилитель соседних примочек", "Adjacent Augment Booster", "相邻强化增幅器", "相鄰強化增幅器");
                rsn = Tr(lang, "Усиливает соседние примочки в том же предмете.", "Boosts adjacent Augments socketed in the same item.", "增强同一装备中相邻镶孔的强化效果。", "增強同一裝備中相鄰鑲孔的強化效果。");
                ben = Tr(lang, "Баф соседних примочек", "Buffs adjacent Augments", "增幅相邻强化", "增幅相鄰強化");
            } else if (eid == "evt_stat_bonus") {
                pts = 76;
                nm = Tr(lang, "Примочка на статы предмета", "Item Stat Augment", "物品属性强化", "道具屬性強化");
                rsn = Tr(lang, "Усиливает базовые характеристики слота.", "Boosts the item's base stats.", "提升该装备的基础属性。", "提升該裝備的基礎屬性。");
                ben = Tr(lang, "+статы слота", "+Item stats", "+装备属性", "+裝備屬性");
            } else if (eid == "evt_tome_aghanim") {
                bool canAff = (gold < 0 || gold >= 500);
                pts = canAff ? 116 : 45;
                nm = Tr(lang,
                        "Том Аганима (Скипетр на 3 зала / ключ к Аганиму)",
                        "Tome of Aghanim (3-Stage Scepter / Boss Key)",
                        "阿哈利姆之书（3 关 A 杖 / 隐藏 Boss 钥匙）",
                        "阿哈利姆之書（3 關 A 杖 / 隱藏 Boss 鑰匙）");
                rsn = canAff
                          ? Tr(lang,
                               "🔮 РУБИК (25% сид на босса Аганима на Безумии 6+!): если съесть — даст Aghanim's Scepter на 3 зала. НО чтобы открыть секретного босса Аганима в ласте (перед Кольяччи), купи Том и НЕ съедай — держи в рюкзаке до финала (сэкономишь Scepter за 4200g, который иначе сломается в Shattered Scepter)!",
                               "🔮 RUBICK (25% Secret Aghanim Boss seed on Insanity 6+!): consuming grants Aghanim's Scepter for 3 stages. To unlock secret boss Aghanim before the finale, buy Tome & KEEP IT UNUSED in your backpack until the final gateway (saves sacrificing a 4200g Scepter into a Shattered Scepter)!",
                               "🔮 拉比克（疯狂难度 6+ 25% 隐藏 Boss 种子！）：使用后 3 关内获得 A 杖效果；但若想在最终关前开启隐藏 Boss 阿哈利姆传送门，请买下并【不要使用】，放背包留到最后一关交给拉比克（省下 4200g 献祭 A 杖变成破碎神杖）！",
                               "🔮 拉比克（瘋狂難度 6+ 25% 隱藏 Boss 種子！）：使用後 3 關內獲得 A 杖效果；若想在最終關前開啟隱藏 Boss 阿哈利姆傳送門，請買下且【不要使用】，放背包留到最後一關交給拉比克（省下 4200g 獻祭 A 杖變成破碎神杖）！")
                          : Tr(lang,
                               "Том Аганима (500g) даёт Скипетр на 3 зала и открывает портал к секретному боссу Аганиму в ласте, но пока не хватает золота (нужно 500g).",
                               "Tome of Aghanim (500g) grants Scepter for 3 stages & unlocks the secret Aghanim boss portal, but you need 500g.",
                               "阿哈利姆之书（500g）提供 3 关 A 杖且可开启隐藏 Boss 传送门，但目前金钱不足 500g。",
                               "阿哈利姆之書（500g）提供 3 關 A 杖且可開啟隱藏 Boss 傳送門，但目前金錢不足 500g。");
                ben = Tr(lang, "Скипетр 3 зала / Портал Аганима", "3-stage Scepter / Aghanim Portal", "3 关 A 杖 / 隐藏 Boss 钥匙", "3 關 A 杖 / 隱藏 Boss 鑰匙");
            } else if (eid == "evt_scroll_aghanim") {
                bool canAff = (gold < 0 || gold >= 250);
                pts = canAff ? (globalSouvCtx.wants_shard ? 84 : 74) : 30;
                nm = Tr(lang,
                        "Свиток Аганима (Шард на 3 зала)",
                        "Scroll of Aghanim (3-Stage Shard)",
                        "阿哈利姆卷轴（3 关魔晶）",
                        "阿哈利姆卷軸（3 關碎晶）");
                rsn = canAff
                          ? Tr(lang,
                               "Даёт усиление Aghanim's Shard на 3 зала всего за 250g — сильный темпо-бафф. ⚠️ ВАЖНО: Свиток НЕ открывает портал к секретному боссу Аганиму в ласте (для Аганима нужен именно Том за 500g в рюкзаке или Scepter за 4200g)!",
                               "Grants Aghanim's Shard for 3 stages for just 250g — great tempo boost. ⚠️ NOTE: Scroll does NOT unlock the secret Aghanim boss portal (you need an unused 500g Tome or a 4200g Scepter)!",
                               "仅需 250g 即可在 3 关内获得魔晶效果，前期节奏很强。⚠️ 注意：卷轴不能开启隐藏 Boss 阿哈利姆传送门（开门必须用未使用的 500g 之书或 4200g 神杖）！",
                               "僅需 250g 即可在 3 關內獲得碎晶效果，前期節奏很強。⚠️ 注意：卷軸無法開啟隱藏 Boss 阿哈利姆傳送門（開門必須用未使用的 500g 之書或 4200g 神杖）！")
                          : Tr(lang,
                               "Свиток Аганима (250g) даёт Шард на 3 зала, но не хватает золота (нужно 250g).",
                               "Scroll of Aghanim (250g) grants Shard for 3 stages, but you need 250g.",
                               "阿哈利姆卷轴（250g）提供 3 关魔晶，但金钱不足 250g。",
                               "阿哈利姆卷軸（250g）提供 3 關碎晶，但金錢不足 250g。");
                ben = Tr(lang, "Шард 3 зала (не для портала)", "3-stage Shard (not for portal)", "3 关魔晶（非 Boss 钥匙）", "3 關碎晶（非 Boss 鑰匙）");
            } else if (eid == "evt_shattered_scepter") {
                pts = 114;
                nm = Tr(lang,
                        "Открыть портал к Аганиму (Shattered Scepter)",
                        "Open Aghanim Portal (Shattered Scepter)",
                        "开启阿哈利姆隐藏传送门（破碎神杖）",
                        "開啟阿哈利姆隱藏傳送門（破碎神杖）");
                rsn = Tr(lang,
                         "Отдаёт силу Аганима Рубику (Scepter превратится в пустой Shattered Scepter без апгрейда скиллов) и откроет 4 кнопки (2×2). Сначала закупитесь в лавке, затем встаньте ВСЕ ВЧЕТВЕРОМ на кнопки — портал перенесёт к секретному боссу Аганиму вместо Кольяччи!",
                         "Hands Aghanim's power to Rubick (turns Scepter into a Shattered Scepter without ability upgrades) and spawns 4 floor buttons (2×2). Finish shopping first, then have ALL 4 players stand on the buttons to enter the secret Aghanim boss arena!",
                         "将阿哈利姆之力交给拉比克（神杖变为无技能升级的破碎神杖）并激活 4 块地面按钮（2×2）。先买完商店物品，再全队 4 人同时站上按钮即可进入隐藏 Boss 阿哈利姆竞技场！",
                         "將阿哈利姆之力交給拉比克（神杖變為無技能升級的破碎神杖）並啟動 4 塊地面按鈕（2×2）。先買完商店道具，再全隊 4 人同時站上按鈕即可進入隱藏 Boss 阿哈利姆競技場！");
                ben = Tr(lang, "Портал к боссу Аганиму", "Secret Aghanim Boss Portal", "隐藏 Boss 阿哈利姆", "隱藏 Boss 阿哈利姆");
            } else if (eid == "evt_attack_range") {
                pts = isMeleeTank ? 58 : 96;
                nm = Tr(lang, "Дальность атаки", "Attack Range", "攻击距离", "攻擊距離");
                rsn = isMeleeTank ? Tr(lang, "Милишнику полезнее HP/магрез или 500g.", "Melee heroes prefer HP / Magic Resist or 500g.", "近战优先生命/魔抗或 500g。", "近戰優先生命/魔抗或 500g。")
                                  : Tr(lang, "Отличный буст кайта и безопасности для дальника!", "Great kiting and safety boost for ranged heroes!", "远程英雄绝佳风筝与安全输出加成！", "遠程英雄絕佳風箏與安全輸出加成！");
                ben = Tr(lang, "+дальность атаки", "+Attack Range", "+攻击距离", "+攻擊距離");
            } else if (eid == "evt_cast_range") {
                pts = isCaster ? 96 : 55;
                nm = Tr(lang, "Дальность заклинаний", "Cast Range", "施法距离", "施法距離");
                rsn = isCaster ? Tr(lang, "Сильный буст безопасности и радиуса кастов!", "Huge safety and casting reach boost!", "极大提升法师施法安全距离！", "極大提升法師施法安全距離！")
                               : Tr(lang, "Не кастеру лучше золото или выживаемость.", "Non-casters prefer gold or survivability.", "非法师优先金钱或生存。", "非法師優先金錢或生存。");
                ben = Tr(lang, "+дальность скиллов", "+Cast Range", "+施法距离", "+施法距離");
            } else if (eid == "evt_item" && !c.item_id.empty()) {
                const json* it = db.FindItem(c.item_id);
                std::string itNm = it ? PickLoc(*it, "name", lang, c.item_id) : c.item_id;
                nm = std::string(Tr(lang, "Забрать: ", "Collect: ", "取回：", "取回：")) + itNm;
                if (it && it->contains("cdn_image")) imgUrl = (*it)["cdn_image"];
                pts = 118;
                rsn = Tr(lang, "Готовый предмет со всеми заполненными ячейками примочек — забирай обратно в инвентарь!", "Finished item with all Augment sockets filled — claim it back!", "已镶满全部强化的成品装备——立刻取回物品栏！", "已鑲滿全部強化的成品裝備——立刻取回物品欄！");
                ben = Tr(lang, "Вернуть предмет", "Claim item", "取回装备", "取回裝備");
            }
            else continue;

            json pr = (eid == "evt_extra_charge") ? json(2000)
                    : (eid == "evt_support_all") ? json(1000)
                    : (eid == "evt_tome_aghanim") ? json(500)
                    : (eid == "evt_scroll_aghanim") ? json(250)
                    : json(nullptr);
            scored.push_back({pts, {
                {"name", nm + " (" + posLbl + ")"}, {"kind", "other"}, {"verdict", "CONSIDER"},
                {"slot_index", c.slot_index}, {"score", pts},
                {"priority_rank", 1}, {"price", pr}, {"reason", rsn},
                {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                {"benefit_short", ben}, {"matched_id", nullptr}, {"cdn_image", imgUrl},
                {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
            }});
        }
        actionMode = "PICK_CARD";
        if (scored.empty()) {
            headline = Tr(lang,
                          "Событие NPC — выбери выгодный бонус без потери HP/жизней",
                          "NPC Event — pick a safe bonus without losing HP or lives",
                          "NPC 事件——优先无副作用增益，避免扣血扣命",
                          "NPC 事件——優先無副作用增益，避免扣血扣命");
            summary = Tr(lang,
                         "Если карточки незнакомые, нажми 🧠 справа внизу для точного разбора текста.",
                         "If the cards are unfamiliar, tap 🧠 at bottom-right for full AI analysis.",
                         "若遇到陌生选项，可点击右下角 🧠 让 AI 识别文本。",
                         "若遇到陌生選項，可點擊右下角 🧠 讓 AI 識別文字。");
        } else {
            std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < scored.size(); i++) {
                auto obj = scored[i].second;
                obj["priority_rank"] = (int)(i + 1);
                obj["verdict"] = (i == 0 && scored[i].first >= 60) ? "MUST_BUY" : ((i <= 1 && scored[i].first >= 50) ? "CONSIDER" : "SKIP");
                offers.push_back(std::move(obj));
            }
            topPick = offers[0]["name"];
            headline = std::string(Tr(lang, "Выбирай: ", "Pick: ", "推荐选择：", "推薦選擇：")) + offers[0].value("name", "");
            summary = offers[0].value("reason", "");
            nextSteps.push_back(headline);
            bool hasRubickAghs = false;
            for (const auto& c : det.event_cards) {
                if (c.icon_id == "evt_tome_aghanim" || c.icon_id == "evt_scroll_aghanim" || c.icon_id == "evt_shattered_scepter") {
                    hasRubickAghs = true;
                    break;
                }
            }
            if (hasRubickAghs) {
                nextSteps.push_back(Tr(lang,
                                       "🔮 Условия босса Аганима в ласте: сложность Безумие (6+) + спавн Рубика после 1-го зала (шанс 25% — уже сработал, он вернётся перед Кольяччи!).",
                                       "🔮 Secret Aghanim Boss conditions: Insanity (6+) + Rubick spawning after Room 1 (25% seed — active! He returns right before Cogliacci).",
                                       "🔮 隐藏 Boss 阿哈利姆触发条件：疯狂难度（6+）+ 第 1 关后刷出拉比克（25% 概率——已触发，最终 Boss 前他会再次出现！）。",
                                       "🔮 隱藏 Boss 阿哈利姆觸發條件：瘋狂難度（6+）+ 第 1 關後刷出拉比克（25% 機率——已觸發，最終 Boss 前他會再次出現！）。"));
                nextSteps.push_back(Tr(lang,
                                       "🎒 Для портала купи «Том» (500g) и НЕ съедай (держи в рюкзаке до финала) — либо придётся отдать целый Aghanim's Scepter (4200g, сломается в Shattered Scepter).",
                                       "🎒 Buy the 500g Tome and KEEP IT UNUSED in your backpack until the finale — otherwise someone must sacrifice a 4200g Aghanim's Scepter (turns into Shattered Scepter).",
                                       "🎒 买下 500g「阿哈利姆之书」且【不要吃】，留到最终关交给拉比克——否则只能献祭 4200g 神杖（会碎裂失去技能升级）。",
                                       "🎒 買下 500g「阿哈利姆之書」且【不要吃】，留到最終關交給拉比克——否則只能獻祭 4200g 神杖（會碎裂失去技能升級）。"));
                nextSteps.push_back(Tr(lang,
                                       "🔘 В финале: сначала закупитесь в лавке, отдайте Том/Scepter Рубику и встаньте ВСЕ ВЧЕТВЕРОМ на 4 плиты — откроется портал к Аганиму (2 секретные ачивки)!",
                                       "🔘 At the finale: finish shopping first, give Tome/Scepter to Rubick, then have ALL 4 teammates stand on the 4 floor buttons to open Aghanim's portal (2 secret achievements)!",
                                       "🔘 最终关流程：先买完商店物品，再把书/神杖交给拉比克，全队 4 人同时站上 4 个按钮即可开启阿哈利姆传送门（解锁 2 个隐藏成就）！",
                                       "🔘 最終關流程：先買完商店道具，再把書/神杖交給拉比克，全隊 4 人同時站上 4 個按鈕即可開啟阿哈利姆傳送門（解鎖 2 個隱藏成就）！"));
            }
        }
    } else if (det.screen_type == "hero_select") {
        actionMode = "PREGAME_PLAN";
        std::vector<std::string> allyNames;
        for (const auto& a : det.ally_ids) allyNames.push_back(db.HeroName(a, lang));
        headline = std::string(Tr(lang, "🎯 Стратегия: ", "🎯 Strategy: ", "🎯 战前策略：", "🎯 戰前策略：")) + heroName;
        summary = allyNames.empty()
                      ? Tr(lang, "Герой определён на экране выбора — целевой билд уже готов к 1-му залу.",
                           "Hero detected on Strategy screen — your target build is ready before Room 1.",
                           "已在选人界面识别英雄——第 1 关目标出装已就绪。",
                           "已在選角畫面識別英雄——第 1 關目標出裝已就緒。")
                      : (std::string(Tr(lang, "Состав команды: ", "Team draft: ", "队伍阵容：", "隊伍陣容：")) +
                         JoinComma(allyNames) + ". " +
                         draftAnalysis.value("focus_reason", ""));
        nextSteps.push_back(Tr(lang, "Сверь целевые 6 слотов и приоритет сувениров до старта 1-го зала.",
                               "Review your 6 target slots and souvenir priority before Room 1 starts.",
                               "开局前查看你的 6 件目标神装和纪念品优先级。",
                               "開局前查看你的 6 件目標神裝與紀念品優先順序。"));
    } else if (det.screen_type == "sideshow") {
        actionMode = "SIDESHOW";
        if (det.sideshow_mystery_box) {
            headline = Tr(lang, "🎪 Игра в ящики — трекинг активен", "🎪 Mystery Shuffle — Tracker Active", "🎪 神秘箱子——追踪运行中", "🎪 神秘箱子——追蹤執行中");
            summary = Tr(lang, "Следим за перемешиванием 24 ящиков в 60 FPS — карта 6×4 обновится автоматически.", "Tracking all 24 shuffling boxes at 60 FPS — the 6×4 map updates automatically.", "正在以 60 FPS 追踪 24 个箱子——6×4 地图将自动更新。", "正在以 60 FPS 追蹤 24 個箱子——6×4 地圖將自動更新。");
        } else if (det.sideshow_hero_cannonball) {
            headline = Tr(lang, "🎯 Геройский залп — прицел упреждения активен", "🎯 Hero Cannonball — Lead Aim Active", "🎯 英雄炮弹——提前量瞄准运行中", "🎯 英雄砲彈——提前量瞄準執行中");
            summary = Tr(lang, "Отслеживаем Жизнь, Тома (+3) и Золотых уток (+250g) в 60 FPS с расчётом упреждения и защитой от красных уток (-100g).", "Tracking Life, Tomes (+3), and Golden Ducks (+250g) at 60 FPS with ballistic lead prediction and Red Duck (-100g) avoidance.", "正以 60 FPS 追踪生命、属性书 (+3) 与金鸭 (+250g)，自动计算弹道提前量并规避红鸭 (-100g)。", "正以 60 FPS 追蹤生命、屬性書 (+3) 與金鴨 (+250g)，自動計算彈道提前量並規避紅鴨 (-100g)。");
        } else if (det.sideshow_rolling_globe) {
            headline = Tr(lang, "🎪 Катание на мяче — ассистент активен", "🎪 Globetrotting — Live Assist Active", "🎪 滚球杂技——实时辅助运行中", "🎪 滾球雜技——即時輔助執行中");
            summary = Tr(lang, "Показываем таймеры бомб, безопасную зону, окно спавна Жизни (10–30с), Тома и предупреждение о финальном урагане.", "Showing bomb timers, safe deck zone, Life spawn window (10–30s), Tomes, and final hurricane warnings.", "实时显示炸弹倒计时、安全落脚点、生命刷新窗口 (10–30s)、属性书与终极飓风预警。", "即時顯示炸彈倒數計時、安全落腳點、生命刷新窗口 (10–30s)、屬性書與終極颶風預警。");
        } else if (det.sideshow_unicycle) {
            headline = Tr(lang, "🚲 Одноколёсное дерби — радар бананов и ускорения", "🚲 Unicycle Derby — Banana & Boost Radar", "🚲 独轮车大赛——香蕉与加速雷达", "🚲 獨輪車大賽——香蕉與加速雷達");
            summary = Tr(lang, "Подсвечиваем бананы (стан 1.5с), Жизнь и Тома (+1), а также КД Ускорения (Q, 5с). Жми Q по КД на прямых и не врезайся в стены (стан 1с)!", "Highlighting banana peels (1.5s stun), Life & Tomes (+1), and Boost CD (Q, 5s). Spam Q on straights and avoid wall crashes (1s stun)!", "高亮香蕉皮（眩晕 1.5s）、生命与属性书 (+1)，追踪加速冷却 (Q, 5s)。直道卡 CD 用 Q，别撞墙！", "高亮香蕉皮（暈眩 1.5s）、生命與屬性書 (+1)，追蹤加速冷卻 (Q, 5s)。直道卡 CD 用 Q，別撞牆！");
        } else if (det.sideshow_balance_act) {
            headline = Tr(lang, "🪢 Поиск баланса — таймер кинжалов и Жизни", "🪢 Balance Act — Dagger & Life Timer", "🪢 走钢丝——背后飞刀与生命计时", "🪢 走鋼絲——背後飛刀與生命計時");
            summary = Tr(lang, "Через 5с полетят кинжалы сзади! Окно Жизни: 15–35с. Держи Щит (W, 12с КД / 2с) под двойной залп, сохраняй все 3 попытки (+600g)!", "Back daggers start at 5s! Life spawns 15–35s. Save Shield (W, 12s CD / 2s) for double volleys and protect all 3 tries (+600g)!", "5 秒后背后飞刀启动！生命刷新窗口 15–35s。留好护盾 (W, 12s CD) 挡双飞刀，保住 3 次机会 (+600g)！", "5 秒後背後飛刀啟動！生命刷新窗口 15–35s。留好護盾 (W, 12s CD) 擋雙飛刀，保住 3 次機會 (+600g)！");
        } else if (det.sideshow_big_top_brawl) {
            headline = Tr(lang, "⚔️ Цирковое побоище — СБИТЬСЯ В ЦЕНТР! Урон = Золото ВСЕМ", "⚔️ Big Top Brawl — CLUMP CENTER! Damage = Team Gold", "⚔️ 马戏团大乱斗——中路抱团互殴！伤害 = 全队金币", "⚔️ 馬戲團大亂鬥——中路抱團互毆！傷害 = 全隊金幣");
            summary = Tr(lang, "Всё золото даётся всей команде (+20g за 100 урона). НЕ кайти и НЕ жми БКБ/неуяз — вставайте вчетвером в центр, жмите хилы/лайфстил/Blade Mail и вливайте AoE нон-стоп!", "All gold goes to the whole team (+20g per 100 dmg). NEVER kite or press BKB/invulnerability — clump all 4 in center, pop heals/lifesteal/Blade Mail, and dump AoE non-stop!", "所有金币全队共享（每 100 伤害 +20g）。千万别风筝或开 BKB/无敌——四人中路抱团，开治疗/吸血/刃甲疯狂互轰 AoE！", "所有金幣全隊共享（每 100 傷害 +20g）。千萬別風箏或開 BKB/無敵——四人中路抱團，開治療/吸血/刃甲瘋狂互轟 AoE！");
        } else {
            headline = Tr(lang, "🎪 Сайдшоу — мини-игра", "🎪 Sideshow Minigame", "🎪 嘉年华小游戏", "🎪 嘉年華小遊戲");
            summary = Tr(lang, "Синхронизация инвентаря приостановлена на время мини-игры.", "Inventory sync is paused during the Sideshow minigame.", "小游戏期间已暂停物品栏同步。", "小遊戲期間已暫停物品欄同步。");
        }
    } else if (det.screen_type == "strange_exchange") {
        actionMode = "META_UPGRADE";
        if (det.hero_challenge_detected) {
            const int totalH = db.Heroes().is_object() && !db.Heroes().empty() ? (int)db.Heroes().size() : 31;
            const int wonH = (int)det.hero_challenge_won.size();
            const int remH = std::max(0, totalH - wonH);
            headline = std::string(Tr(lang, "🏆 Испытание героев синхронизировано (", "🏆 Hero Challenge synced (", "🏆 英雄挑战已同步 (", "🏆 英雄挑戰已同步 (")) +
                       std::to_string(wonH) + "/" + std::to_string(totalH) + ")";
            summary = remH > 0
                          ? (std::string(Tr(lang, "Осталось пройти героев на сложности 5+: ", "Heroes remaining on Difficulty 5+: ", "难度 5+ 剩余未通关英雄：", "難度 5+ 剩餘未通關英雄：")) + std::to_string(remH) +
                             Tr(lang, ". Они автоматически подсветятся на экране пика героев!", ". They will be highlighted automatically on the Hero Pick screen!", "。它们将在选人界面自动高亮显示！", "。它們將在選角介面自動高亮顯示！"))
                          : std::string(Tr(lang, "Все 31 герой пройдены на сложности 5+!", "All 31 heroes cleared on Difficulty 5+!", "全部 31 名英雄均已通关难度 5+！", "全部 31 名英雄均已通關難度 5+！"));
            nextSteps.push_back(Tr(lang, "На экране пика доступные непройденные герои отмечены ★, а пройденные — ✓.", "On Hero Pick, available uncleared heroes show ★ and cleared heroes show ✓.", "在选人界面，可选未通关英雄标记 ★，已通关英雄标记 ✓。", "在選角介面，可選未通關英雄標記 ★，已通關英雄標記 ✓。"));
        } else {
            int cnt = (int)det.detected_unlocked_nodes.size();
            headline = std::string(Tr(lang, "⚙️ Странный обмен синхронизирован (", "⚙️ Strange Exchange synced (", "⚙️ 奇特交换已同步 (", "⚙️ 奇異交換已同步 (")) +
                       std::to_string(cnt) + Tr(lang, "/64 узлов)", "/64 nodes)", "/64 节点)", "/64 節點)");
            summary = det.strange_exchange_has_unspent
                          ? Tr(lang, "На экране есть свободные очки — смотри топ-рекомендации ниже и на вкладке «Шестерёнки».", "Unspent points detected — see top recommendations below or in the Cogs tab.", "检测到未使用的点数——查看下方或「齿轮」页的最优推荐。", "偵測到未使用的點數——查看下方或「齒輪」頁的最優推薦。")
                          : Tr(lang, "Дерево прокачки автоматически прочитано с экрана Dota 2.", "Upgrade tree automatically read from Dota 2.", "已自动从 Dota 2 画面读取天赋树进度。", "已自動從 Dota 2 畫面讀取天賦樹進度。");
            nextSteps.push_back(Tr(lang, "Открой вкладку «Шестерёнки» или следуй советам на экране Live.", "Open the Cogs tab or follow recommendations on the Live screen.", "打开「齿轮」标签页或按实时界面建议点亮。", "開啟「齒輪」分頁或按即時介面建議點亮。"));
        }
    } else {
        std::vector<std::string> invNames;
        for (const auto& i : inventory) invNames.push_back(db.ItemName(i, lang));
        headline = gold >= 0
                       ? (std::string(Tr(lang, "Инвентарь и золото обновлены (", "Inventory & gold updated (", "物品栏与金钱已更新 (", "物品欄與金錢已更新 (")) + std::to_string(gold) + "g)")
                       : std::string(Tr(lang, "Игровой экран обновлён", "Game screen updated", "游戏画面已更新", "遊戲畫面已更新"));
        summary = std::string(Tr(lang, "Текущий инвентарь (", "Current inventory (", "当前物品栏 (", "目前物品欄 (")) +
                  std::to_string(inventory.size()) + "/6): " +
                  (invNames.empty() ? std::string(Tr(lang, "пока пуст", "empty", "暂无物品", "暫無道具")) : JoinComma(invNames)) + ".";
        nextSteps.push_back(Tr(lang,
                               "Открой лавку или Помятыша — совет появится автоматически.",
                               "Open the Shop or Crumpy — advice appears automatically.",
                               "打开商店或炸毛怪——建议将自动弹出。",
                               "開啟商店或小皮——建議將自動彈出。"));
    }

    json detAlliesLoc = json::array(), detInvLoc = json::array(), detSouvsLoc = json::array();
    for (const auto& a : det.ally_ids)
        detAlliesLoc.push_back(db.HeroName(a, lang));
    for (const auto& i : det.inventory_ids)
        detInvLoc.push_back(db.ItemName(i, lang));
    for (const auto& s : det.owned_souvenir_ids)
        detSouvsLoc.push_back(db.SouvenirName(s, lang));

    json recAntNames = json::array(), recAntIds = json::array();
    for (const auto& s : targetBuild) {
        if (s.value("is_antique", false)) {
            recAntNames.push_back(s.value("name", ""));
            if (s.contains("id") && s["id"].is_string()) recAntIds.push_back(s["id"]);
        }
    }

    char modelBuf[64];
    snprintf(modelBuf, sizeof(modelBuf), "local-cpp (%.0fms)", det.elapsed_ms);

    return {
        {"scan_id", scanId},
        {"created_at", IsoUtcNow()},
        {"model", modelBuf},
        {"engine", "local"},
        {"elapsed_ms", std::round(det.elapsed_ms * 10.0) / 10.0},
        {"needs_ai_fallback", det.needs_ai_fallback},
        {"capture_source", captureSource},
        {"capture_size", json::array({capW, capH})},
        {"image_url", hasSavedImage ? json("/scans/" + scanId + ".jpg") : json(nullptr)},
        {"screen_type", det.screen_type},
        {"action_mode", actionMode},
        {"confidence", det.needs_ai_fallback ? 0.65 : 0.95},
        {"stage_info", hasSavedImage ? Tr(lang, "Локальный скан", "Local Scan", "本地扫描", "本地掃描") : "Live"},
        {"detected_hero", det.hero_id.empty() ? json(nullptr) : json(heroName)},
        {"detected_hero_id", det.hero_id.empty() ? json(nullptr) : json(det.hero_id)},
        {"detected_allies", detAlliesLoc},
        {"detected_ally_ids", det.ally_ids},
        {"detected_gold", gold >= 0 ? json(gold) : json(nullptr)},
        {"detected_lives", det.lives >= 0 ? json(det.lives) : json(nullptr)},
        {"detected_inventory", detInvLoc},
        {"detected_inventory_ids", det.inventory_ids},
        {"detected_souvenirs", detSouvsLoc},
        {"detected_souvenir_ids", det.owned_souvenir_ids},
        {"detected_skill_levels", det.skill_levels},
        {"skill_point_ready", det.skill_point_ready},
        {"detected_has_scepter", hasScepter},
        {"detected_has_shard", hasShard},
        {"draft_analysis", draftAnalysis},
        {"skill_advice", skillAdvice},
        {"headline", headline},
        {"top_pick", topPick},
        {"summary", summary},
        {"should_reroll", shouldReroll},
        {"reroll_reason", rerollReason},
        {"long_term_plan", longTermPlan},
        {"target_build", targetBuild},
        {"target_souvenirs", targetSouvs},
        {"recommended_antiques", recAntNames},
        {"recommended_antique_ids", recAntIds},
        {"offers", offers},
        {"pin_advice", pinAdvice},
        {"next_steps", nextSteps},
    };
}

// --- In-Game Click-Through Advisor Overlay State Builder ---

AdvisorOverlayState BuildAdvisorOverlay(const LocalDetection& det, const json& advice,
                                        const GameDatabase& db, const CollectionStore* collection,
                                        Lang lang) {
    AdvisorOverlayState ov;
    ov.screen_type = det.screen_type;
    const bool huntMode = (collection != nullptr && collection->HuntMode());

    if (det.screen_type == "shop") {
        const float sdx = (float)det.shop_specials_dx;
        // Track used components (col_index, comp_idx) so duplicate items in one column get separate badges
        std::set<std::pair<int, int>> usedComps;
        std::set<int> usedLtos;

        if (advice.contains("offers") && advice["offers"].is_array()) {
            for (const auto& off : advice["offers"]) {
                const std::string verdict = off.value("verdict", "");
                const std::string kind = off.value("kind", "");
                const std::string source = off.value("source", "");
                const std::string mid = (off.contains("matched_id") && off["matched_id"].is_string())
                                            ? off["matched_id"].get<std::string>()
                                            : "";
                const bool colNew = huntMode && off.value("collection_new", false);
                const bool isMust = (verdict == "MUST_BUY");
                const bool isBuy = (verdict == "BUY");

                // 1. Extra Life card (bottom-right)
                if (kind == "other" && mid.empty() && (isMust || isBuy)) {
                    OverlayHintBadge b;
                    b.canon_x = 915.0f + sdx;
                    b.canon_y = 542.0f;
                    b.box_cx = 915.0f + sdx;
                    b.box_cy = 582.0f;
                    b.box_w = 194.0f;
                    b.box_h = 64.0f;
                    b.label = Tr(lang, "♥ ЖИЗНЬ!", "♥ LIFE!", "♥ 买生命!", "♥ 買生命!");
                    b.tone = OverlayTone::Pink;
                    b.glow = true;
                    ov.badges.push_back(std::move(b));
                    continue;
                }

                // 2. Shop Augment scroll (top-right): place pill cleanly above "ПРИМОЧКИ" header aligned with column pin row
                if (source == "shop_augment" && (isMust || isBuy) && !det.shop_augment.tier.empty()) {
                    const bool isLegScroll = (det.shop_augment.tier == "legendary");
                    OverlayHintBadge b;
                    b.canon_x = (float)det.shop_augment.x;
                    b.canon_y = 78.0f;
                    b.box_cx = (float)det.shop_augment.x;
                    b.box_cy = (float)det.shop_augment.y + 12.0f;
                    b.box_w = 192.0f;
                    b.box_h = 102.0f;
                    b.label = isLegScroll
                                  ? Tr(lang, "★ ЛЕГ. СКРОЛЛ!", "★ LEG. SCROLL!", "★ 传说卷轴!", "★ 傳說卷軸!")
                                  : (isMust ? Tr(lang, "★ СКРОЛЛ!", "★ SCROLL!", "★ 必买卷轴", "★ 必買卷軸")
                                            : Tr(lang, "✓ СКРОЛЛ", "✓ SCROLL", "✓ 买卷轴", "✓ 買卷軸"));
                    b.tone = isLegScroll ? OverlayTone::Gold : OverlayTone::Cyan;
                    b.glow = isMust || isLegScroll;
                    ov.badges.push_back(std::move(b));
                    continue;
                }

                // 3. Limited Time Offers (right column): compact pill seated neatly inside top-right card bezel
                if (source == "limited_offer" && (isMust || isBuy || colNew)) {
                    for (int li = 0; li < (int)det.limited_offers.size(); li++) {
                        if (usedLtos.count(li)) continue;
                        const auto& lto = det.limited_offers[li];
                        bool match = (!mid.empty() && lto.id == mid) ||
                                     (mid.empty() && kind == lto.kind);
                        if (!match) continue;
                        usedLtos.insert(li);
                        OverlayHintBadge b;
                        b.canon_x = (float)lto.x + 28.0f;
                        b.canon_y = (float)lto.y - 4.0f;
                        b.box_cx = (float)lto.x + 8.0f;
                        b.box_cy = (float)lto.y + 20.0f;
                        b.box_w = 192.0f;
                        b.box_h = 64.0f;
                        if (colNew) {
                            b.label = Tr(lang, "🏆 НОВОЕ!", "🏆 NEW!", "🏆 新收藏!", "🏆 新收藏!");
                            b.tone = OverlayTone::Pink;
                            b.glow = true;
                        } else {
                            b.label = isMust ? Tr(lang, "★ КУПИТЬ", "★ BUY!", "★ 必买", "★ 必買")
                                             : Tr(lang, "✓ БРАТЬ", "✓ BUY", "✓ 可买", "✓ 可買");
                            b.tone = isMust ? OverlayTone::Gold : OverlayTone::Green;
                            b.glow = isMust;
                        }
                        ov.badges.push_back(std::move(b));
                        break;
                    }
                    continue;
                }

                // 4. Shop Column Components: keep pill cleanly inside the component card's right-bottom corner
                // (never sticking into the adjacent column, never covering "ВСЕГО:", never overlapping stacked components!)
                int colIdx = off.value("col_index", -1);
                if (colIdx >= 0 && !mid.empty() && (isMust || isBuy || (colNew && verdict != "SKIP"))) {
                    for (const auto& col : det.shop_columns) {
                        if (col.col_index != colIdx) continue;
                        bool placed = false;
                        for (int ci = 0; ci < (int)col.components.size(); ci++) {
                            if (usedComps.count({colIdx, ci})) continue;
                            const auto& comp = col.components[ci];
                            if (comp.owned_dimmed || comp.item_id != mid) continue;
                            usedComps.insert({colIdx, ci});
                            OverlayHintBadge b;
                            b.canon_x = (float)comp.x + 148.0f;
                            b.canon_y = (float)comp.y + 24.0f;
                            const bool isLegComp = (off.value("augment_tier", "") == "legendary");
                            const bool isAugBuy = off.value("bought_for_augment", false);
                            if (isMust || colNew || isLegComp || isAugBuy) {
                                b.box_cx = (float)comp.x + 90.0f;
                                b.box_cy = comp.has_augment ? ((float)comp.y + 44.0f) : ((float)comp.y + 20.0f);
                                b.box_w = 190.0f;
                                b.box_h = comp.has_augment ? 102.0f : 52.0f;
                            }
                            if (colNew && !isMust) {
                                b.label = Tr(lang, "🏆 НОВОЕ!", "🏆 NEW!", "🏆 新古物", "🏆 新古物");
                                b.tone = OverlayTone::Pink;
                                b.glow = true;
                            } else if (isLegComp) {
                                b.label = Tr(lang, "★ ЛЕГЕНДАРКА!", "★ LEGENDARY!", "★ 传说强化!", "★ 傳說強化!");
                                b.tone = OverlayTone::Gold;
                                b.glow = true;
                            } else if (isAugBuy) {
                                b.label = Tr(lang, "💎 ПРИМОЧКА!", "💎 AUGMENT!", "💎 冲强化买!", "💎 衝強化買!");
                                b.tone = OverlayTone::Cyan;
                                b.glow = isMust;
                            } else if (isMust) {
                                b.label = colNew ? Tr(lang, "★ 🏆 КУПИТЬ", "★ 🏆 BUY!", "★ 🏆 必买", "★ 🏆 必買")
                                                 : Tr(lang, "★ КУПИТЬ", "★ BUY!", "★ 必买", "★ 必買");
                                b.tone = OverlayTone::Gold;
                                b.glow = true;
                            } else {
                                b.label = Tr(lang, "✓ БРАТЬ", "✓ BUY", "✓ 购买", "✓ 購買");
                                b.tone = OverlayTone::Green;
                                b.glow = false;
                            }
                            ov.badges.push_back(std::move(b));
                            placed = true;
                            break;
                        }
                        if (!placed && col.components.empty() && col.target_id == mid) {
                            OverlayHintBadge b;
                            b.canon_x = (float)col.header_x + 28.0f;
                            b.canon_y = 122.0f;
                            b.box_cx = (float)col.header_x + 28.0f;
                            b.box_cy = 154.0f;
                            b.box_w = 68.0f;
                            b.box_h = 52.0f;
                            if (colNew && !isMust) {
                                b.label = Tr(lang, "🏆 НОВОЕ!", "🏆 NEW!", "🏆 新古物", "🏆 新古物");
                                b.tone = OverlayTone::Pink;
                                b.glow = true;
                            } else if (isMust) {
                                b.label = Tr(lang, "★ КУПИТЬ", "★ BUY!", "★ 必买", "★ 必買");
                                b.tone = OverlayTone::Gold;
                                b.glow = true;
                            } else {
                                b.label = Tr(lang, "✓ БРАТЬ", "✓ BUY", "✓ 购买", "✓ 購買");
                                b.tone = OverlayTone::Green;
                                b.glow = false;
                            }
                            ov.badges.push_back(std::move(b));
                            placed = true;
                        }
                        if (placed) break;
                    }
                }
            }
        }

        // 5. Column Pin / Unpin badges (cleanly above item title plaque at y=78 so item name & pushpin stay 100% visible!)
        if (advice.contains("pin_advice") && advice["pin_advice"].is_array()) {
            for (const auto& p : advice["pin_advice"]) {
                const std::string act = p.value("action", "");
                if (act != "PIN" && act != "UNPIN") continue;
                const int colIdx = p.value("col_index", -1);
                for (const auto& col : det.shop_columns) {
                    if (col.col_index != colIdx) continue;
                    OverlayHintBadge b;
                    b.canon_x = (float)col.header_x + 28.0f;
                    b.canon_y = 78.0f;
                    if (act == "PIN") {
                        b.label = Tr(lang, "📌 ЗАКРЕПИТЬ", "📌 PIN", "📌 锁定", "📌 鎖定");
                        b.tone = OverlayTone::Purple;
                        b.glow = true;
                    } else {
                        b.label = Tr(lang, "✂ ОТКРЕПИТЬ", "✂ UNPIN", "✂ 解锁", "✂ 解鎖");
                        b.tone = OverlayTone::Red;
                        b.glow = false;
                    }
                    ov.badges.push_back(std::move(b));
                    break;
                }
            }
        }
        if (huntMode && collection) {
            for (const auto& col : det.shop_columns) {
                if (collection->IsNewRelic(col.target_id, db)) {
                    OverlayHintBadge b;
                    b.canon_x = (float)col.header_x + 28.0f;
                    b.canon_y = 186.0f;
                    b.label = Tr(lang, "🏆 НОВАЯ РЕЛИКВИЯ", "🏆 NEW ANTIQUE", "🏆 新古物!", "🏆 新古物!");
                    b.tone = OverlayTone::Pink;
                    b.glow = true;
                    ov.badges.push_back(std::move(b));
                }
            }
        }

        // 6. Reroll button badge
        if (advice.value("should_reroll", false)) {
            OverlayHintBadge b;
            b.canon_x = 640.0f;
            b.canon_y = 650.0f;
            b.box_cx = 640.0f;
            b.box_cy = 650.0f;
            b.box_w = 234.0f;
            b.box_h = 34.0f;
            b.label = Tr(lang, "🔄 РЕРОЛЛ!", "🔄 REROLL!", "🔄 刷新商店!", "🔄 重骰商店!");
            b.tone = OverlayTone::Purple;
            b.glow = true;
            ov.badges.push_back(std::move(b));
        }

        // 7. Explicit status banner when saving gold / skipping shop so overlay never looks dead/unrecognized
        const std::string actionMode = advice.value("action_mode", "");
        if (actionMode == "SKIP_AND_SAVE" || ov.badges.empty()) {
            std::string hl = advice.value("headline", "");
            if (hl.empty()) {
                hl = Tr(lang, "💰 КОПИМ ЗОЛОТО · лавка слабая, пропускаем",
                        "💰 SAVE GOLD · weak shop, skip",
                        "💰 存钱跳过 · 商店无高性价比装备",
                        "💰 存錢跳過 · 商店無高性價比裝備");
            } else {
                hl = std::string("💰 ") + hl;
            }
            ov.banner = hl;
        }

        ov.active = !ov.badges.empty() || !ov.banner.empty();
    } else if (det.screen_type == "souvenir_choice") {
        auto truncUtf8 = [](const std::string& s, size_t maxCp) -> std::string {
            size_t cp = 0, i = 0;
            while (i < s.size() && cp < maxCp) {
                uint8_t c = (uint8_t)s[i];
                size_t step = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
                if (i + step > s.size()) break;
                i += step;
                cp++;
            }
            if (i < s.size()) return s.substr(0, i) + "…";
            return s;
        };

        int topSlot = -1, altSlot = -1;
        int topScore = 0;
        std::string topName, topReason;
        if (advice.contains("offers") && advice["offers"].is_array() && !advice["offers"].empty()) {
            const auto& o0 = advice["offers"][0];
            topSlot = o0.value("slot_index", -1);
            topScore = o0.value("score", 50);
            topName = o0.value("name", "");
            topReason = o0.value("reason", "");
            if (advice["offers"].size() >= 2) {
                const auto& o1 = advice["offers"][1];
                int sc1 = o1.value("score", 0);
                std::string v1 = o1.value("verdict", "");
                if (v1 != "SKIP" && (sc1 >= topScore - 16 || sc1 >= 62)) {
                    altSlot = o1.value("slot_index", -1);
                }
            }
        }
        for (const auto& card : det.souvenir_cards) {
            bool isTop = (card.slot_index == topSlot);
            bool isAlt = (card.slot_index == altSlot && !isTop);
            bool isNew = huntMode && collection && card.kind == "souvenir" && collection->IsNewSouvenir(card.souvenir_id, db);
            if (isTop) {
                OverlayHintBadge b;
                b.canon_x = (float)card.canon_x;
                b.canon_y = 208.0f;
                b.box_cx = (float)card.canon_x;
                b.box_cy = 374.0f;
                b.box_w = 212.0f;
                b.box_h = 318.0f;
                b.label = isNew ? Tr(lang, "★ #1 🏆 НОВОЕ!", "★ #1 🏆 NEW!", "★ #1 🏆 新收藏!", "★ #1 🏆 新收藏!")
                                : Tr(lang, "★ #1 БРАТЬ!", "★ #1 PICK!", "★ #1 必选!", "★ #1 必選!");
                b.tone = OverlayTone::Gold;
                b.glow = true;
                ov.badges.push_back(std::move(b));
            } else if (isNew) {
                OverlayHintBadge b;
                b.canon_x = (float)card.canon_x;
                b.canon_y = 208.0f;
                b.box_cx = (float)card.canon_x;
                b.box_cy = 374.0f;
                b.box_w = 212.0f;
                b.box_h = 318.0f;
                b.label = isAlt ? Tr(lang, "#2 🏆 НОВОЕ!", "#2 🏆 NEW!", "#2 🏆 新收藏!", "#2 🏆 新收藏!")
                                : Tr(lang, "🏆 НОВОЕ В КОЛЛЕКЦИЮ", "🏆 NEW FOR COLLECTION", "🏆 收藏新解锁", "🏆 收藏新解鎖");
                b.tone = OverlayTone::Pink;
                b.glow = true;
                ov.badges.push_back(std::move(b));
            } else if (isAlt) {
                OverlayHintBadge b;
                b.canon_x = (float)card.canon_x;
                b.canon_y = 208.0f;
                b.box_cx = (float)card.canon_x;
                b.box_cy = 374.0f;
                b.box_w = 212.0f;
                b.box_h = 318.0f;
                b.label = Tr(lang, "#2 ЗАПАС", "#2 ALT", "#2 备选", "#2 備選");
                b.tone = OverlayTone::Green;
                b.glow = false;
                ov.badges.push_back(std::move(b));
            }
        }
        if (!topName.empty()) {
            std::string ban = "★ #1 " + topName;
            if (!topReason.empty()) ban += " · " + topReason;
            ov.banner = truncUtf8(ban, 88);
        }
        ov.active = !ov.badges.empty() || !ov.banner.empty();
    } else if (det.screen_type == "event_choice") {
        auto truncUtf8 = [](const std::string& s, size_t maxCp) -> std::string {
            size_t cp = 0, i = 0;
            while (i < s.size() && cp < maxCp) {
                uint8_t c = (uint8_t)s[i];
                size_t step = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
                if (i + step > s.size()) break;
                i += step;
                cp++;
            }
            if (i < s.size()) return s.substr(0, i) + "…";
            return s;
        };
        int topScore = 0;
        std::string topName, topReason;
        if (advice.contains("offers") && advice["offers"].is_array()) {
            for (const auto& off : advice["offers"]) {
                if (off.value("priority_rank", 99) == 1) {
                    topScore = off.value("score", 50);
                    topName = off.value("name", "");
                    topReason = off.value("reason", "");
                    break;
                }
            }
            for (const auto& off : advice["offers"]) {
                int slotIdx = off.value("slot_index", -1);
                int rank = off.value("priority_rank", 99);
                std::string verdict = off.value("verdict", "");
                int sc = off.value("score", 50);
                for (const auto& ec : det.event_cards) {
                    if (ec.slot_index != slotIdx) continue;
                    if (rank == 1 && verdict != "SKIP") {
                        OverlayHintBadge b;
                        b.canon_x = (float)ec.canon_x;
                        b.canon_y = 228.0f;
                        b.box_cx = (float)ec.canon_x;
                        b.box_cy = 374.0f;
                        b.box_w = 186.0f;
                        b.box_h = 276.0f;
                        b.label = Tr(lang, "★ #1 БРАТЬ!", "★ #1 PICK!", "★ #1 推荐!", "★ #1 推薦!");
                        b.tone = OverlayTone::Gold;
                        b.glow = true;
                        ov.badges.push_back(std::move(b));
                    } else if (rank == 2 && verdict != "SKIP" && sc >= 52 && sc >= topScore - 15) {
                        OverlayHintBadge b;
                        b.canon_x = (float)ec.canon_x;
                        b.canon_y = 228.0f;
                        b.box_cx = (float)ec.canon_x;
                        b.box_cy = 374.0f;
                        b.box_w = 186.0f;
                        b.box_h = 276.0f;
                        b.label = Tr(lang, "#2 ЗАПАС", "#2 ALT", "#2 备选", "#2 備選");
                        b.tone = OverlayTone::Green;
                        b.glow = false;
                        ov.badges.push_back(std::move(b));
                    } else if (verdict == "SKIP" && sc < 30) {
                        OverlayHintBadge b;
                        b.canon_x = (float)ec.canon_x;
                        b.canon_y = 228.0f;
                        b.label = Tr(lang, "✕ ОПАСНО / ПРОПУСК", "✕ SKIP / TRAP", "✕ 避坑", "✕ 避坑");
                        b.tone = OverlayTone::Red;
                        b.glow = false;
                        ov.badges.push_back(std::move(b));
                    }
                    break;
                }
            }
        }
        if (!topName.empty()) {
            std::string ban = "★ #1 " + topName;
            if (!topReason.empty()) ban += " · " + topReason;
            ov.banner = truncUtf8(ban, 88);
        }
        ov.active = !ov.badges.empty() || !ov.banner.empty();
    } else if (det.screen_type == "hero_select") {
        // Pre-game Strategy screen (after hero lock): show role/focus + 6-slot core plan + top 3 souvenirs!
        std::string focus = (advice.contains("draft_analysis") && advice["draft_analysis"].is_object())
                                ? advice["draft_analysis"].value("focus_badge", "")
                                : "";
        std::string itemsStr;
        int iCnt = 0;
        if (advice.contains("target_build") && advice["target_build"].is_array()) {
            for (const auto& tb : advice["target_build"]) {
                std::string nm = tb.is_string() ? tb.get<std::string>()
                               : (tb.is_object() ? tb.value("name", "") : std::string{});
                if (nm.empty()) continue;
                if (!itemsStr.empty()) itemsStr += " → ";
                itemsStr += nm;
                if (++iCnt >= 6) break;
            }
        }
        if (!itemsStr.empty()) {
            std::string head = Tr(lang, "🎯 ПЛАН", "🎯 BUILD", "🎯 出装", "🎯 出裝");
            if (!focus.empty()) head += " [" + focus + "]";
            ov.banner = head + ": " + itemsStr;
        }
        std::string souvStr;
        int sCnt = 0;
        if (advice.contains("target_souvenirs") && advice["target_souvenirs"].is_array()) {
            for (const auto& ts : advice["target_souvenirs"]) {
                std::string nm = ts.is_string() ? ts.get<std::string>()
                               : (ts.is_object() ? ts.value("name", "") : std::string{});
                if (nm.empty()) continue;
                if (!souvStr.empty()) souvStr += " · ";
                souvStr += nm;
                if (++sCnt >= 3) break;
            }
        }
        if (!souvStr.empty()) {
            OverlayHintBadge sb;
            sb.norm_coords = true;
            sb.canon_x = 0.50f;
            sb.canon_y = 0.946f;
            sb.label = std::string(Tr(lang, "💎 Топ сувениры: ", "💎 Top souvenirs: ", "💎 核心纪念品: ", "💎 核心紀念品: ")) + souvStr;
            sb.tone = OverlayTone::Cyan;
            sb.glow = false;
            ov.badges.push_back(std::move(sb));
        }
        ov.active = !ov.badges.empty() || !ov.banner.empty();
    } else if (det.screen_type == "augment_choice") {
        if (advice.contains("offers") && advice["offers"].is_array() && !advice["offers"].empty()) {
            const auto& top = advice["offers"][0];
            if (top.value("verdict", "") != "SKIP") {
                int slotIdx = top.value("slot_index", -1);
                if (slotIdx >= 0 && slotIdx < (int)det.augment_slots.size()) {
                    const auto& sl = det.augment_slots[slotIdx];
                    const bool isTemp = top.value("temp_fallback", false);
                    const int totSocks = sl.filled_sockets + sl.empty_sockets;
                    OverlayHintBadge b;
                    b.canon_x = (float)sl.canon_x + 150.0f;
                    b.canon_y = (totSocks >= 5) ? ((float)sl.canon_y - 18.0f) : (float)sl.canon_y;
                    b.box_cx = (float)sl.canon_x + 84.0f;
                    b.box_cy = (float)sl.canon_y;
                    b.box_w = 212.0f;
                    b.box_h = 42.0f;
                    b.label = det.augment_modify_mode
                                  ? Tr(lang, "★ УЛУЧШИТЬ!", "★ UPGRADE!", "★ 升级这里!", "★ 升級這裡!")
                                  : (isTemp
                                         ? Tr(lang, "✓ СЮДА (ВРЕМ.)", "✓ HERE (TEMP)", "✓ 临时镶这", "✓ 臨時鑲這")
                                         : Tr(lang, "★ СЮДА!", "★ SOCKET HERE!", "★ 镶这里!", "★ 鑲這裡!"));
                    b.tone = isTemp ? OverlayTone::Cyan : OverlayTone::Gold;
                    b.glow = true;
                    ov.badges.push_back(std::move(b));
                }
            }
        }
        ov.active = !ov.badges.empty();
    }
    // Note: in-combat skill-up overlay badges (▲ Q/W/E/R) are intentionally disabled to avoid distracting
    // HUD popups during gameplay; skill recommendations remain available in the main companion UI.

    return ov;
}

AdvisorOverlayState BuildStrangeExchangeOverlay(const LocalDetection& det, const json& metaTree,
                                                const GameDatabase& db, Lang lang) {
    AdvisorOverlayState ov;
    ov.screen_type = "strange_exchange";
    if (det.hero_challenge_detected) {
        const int totalH = db.Heroes().is_object() && !db.Heroes().empty() ? (int)db.Heroes().size() : 31;
        const int wonH = (int)det.hero_challenge_won.size();
        const int remH = std::max(0, totalH - wonH);
        ov.banner = std::string(Tr(lang, "🏆 ИСПЫТАНИЕ ГЕРОЕВ СИНХРОНИЗИРОВАНО: ",
                                   "🏆 HERO CHALLENGE SYNCED: ",
                                   "🏆 英雄挑战已同步：",
                                   "🏆 英雄挑戰已同步：")) +
                    std::to_string(wonH) + "/" + std::to_string(totalH);
        if (remH > 0) {
            ov.banner += std::string(Tr(lang, " · осталось ", " · ", " · 剩余 ", " · 剩餘 ")) +
                         std::to_string(remH) +
                         Tr(lang, " (видны на экране пика)", " left (shown on Hero Pick)", " 名（选人界面可见）", " 名（選角介面可見）");
        } else {
            ov.banner += Tr(lang, " · ВСЕ ГЕРОИ ПРОЙДЕНЫ!", " · ALL HEROES CLEARED!", " · 全部英雄已通关！", " · 全部英雄已通關！");
        }
        ov.active = true;
        return ov;
    }
    if (!det.strange_exchange_detected || !det.strange_exchange_has_grid) return ov;

    const auto& blessings = db.Blessings();
    if (!blessings.is_object() || !blessings.contains("branches") || !blessings["branches"].is_array()) return ov;

    std::unordered_map<std::string, std::pair<int, int>> nodePos;
    const auto& branches = blessings["branches"];
    for (int r = 0; r < 8 && r < (int)branches.size(); r++) {
        const auto& nids = branches[r].value("node_ids", json::array());
        for (int c = 0; c < 8 && c < (int)nids.size(); c++) {
            if (nids[c].is_string()) nodePos[nids[c].get<std::string>()] = {r, c};
        }
    }

    const float aspect = std::max(1.0f, det.strange_exchange_aspect);
    const float radN = det.strange_exchange_rad_n > 0.0f ? det.strange_exchange_rad_n : (20.5f / 1080.0f);
    const float radB = det.strange_exchange_rad_b > 0.0f ? det.strange_exchange_rad_b : (25.5f / 1080.0f);
    const float gridCenterX = 0.5f * (det.strange_exchange_nx[0] + det.strange_exchange_nx[7]);

    const json nextRecs = (metaTree.is_object() && metaTree.contains("next_recommendations") && metaTree["next_recommendations"].is_array())
                              ? metaTree["next_recommendations"]
                              : json::array();

    std::string topSummary;
    int placed = 0;
    for (size_t i = 0; i < nextRecs.size() && placed < 3; i++) {
        const auto& rec = nextRecs[i];
        if (!rec.is_object()) continue;
        const std::string nid = rec.value("node_id", "");
        auto it = nodePos.find(nid);
        if (it == nodePos.end()) continue;
        const int r = it->second.first;
        const int c = it->second.second;
        const float nx = det.strange_exchange_nx[c];
        const float ny = det.strange_exchange_ny[r];
        const float rad = (c == 3 || c == 7) ? radB : radN;
        const float ringRadY = rad * 1.13f;
        const bool isPurp = det.strange_exchange_purple[r][c];

        OverlayHintBadge b;
        b.norm_coords = true;
        b.circle_frame = true;
        b.box_cx = nx;
        b.box_cy = ny;
        b.box_h = ringRadY * 2.0f;
        b.box_w = b.box_h / aspect;
        b.canon_x = nx;
        b.canon_y = std::max(0.115f, ny - ringRadY - 0.009f);

        if (placed == 0) {
            if (det.strange_exchange_has_unspent && isPurp) {
                b.label = Tr(lang, "★ #1 КАЧАТЬ!", "★ #1 PICK!", "★ #1 必点!", "★ #1 必點!");
            } else if (det.strange_exchange_has_unspent) {
                b.label = Tr(lang, "★ #1 КОПИТЬ!", "★ #1 SAVE!", "★ #1 存点!", "★ #1 存點!");
            } else {
                b.label = Tr(lang, "★ #1 ДАЛЕЕ", "★ #1 NEXT", "★ #1 下个点", "★ #1 下個點");
            }
            b.tone = OverlayTone::Gold;
            b.glow = true;

            std::string nName = rec.value("name", nid);
            std::string bName = rec.value("branch_name", "");
            int tier = rec.value("tier", c + 1);
            int cost = rec.value("cost", 1);
            topSummary = nName;
            if (!bName.empty()) {
                topSummary += " (" + bName + " T" + std::to_string(tier) + " · " + std::to_string(cost) +
                              Tr(lang, " очк.)", " pt)", " 点)", " 點)");
            }
        } else if (placed == 1) {
            b.label = "#2";
            b.tone = OverlayTone::Green;
            b.glow = false;
        } else {
            b.label = "#3";
            b.tone = OverlayTone::Cyan;
            b.glow = false;
        }
        ov.badges.push_back(std::move(b));
        placed++;
    }

    const int unlCnt = metaTree.is_object() ? metaTree.value("unlocked_count", (int)det.detected_unlocked_nodes.size())
                                            : (int)det.detected_unlocked_nodes.size();
    const std::string heroName = metaTree.is_object() ? metaTree.value("effective_hero_name", "") : "";
    const std::string buildLbl = metaTree.is_object() ? metaTree.value("build_label", "") : "";
    std::string ctxTag = heroName;
    if (!buildLbl.empty()) {
        if (!ctxTag.empty()) ctxTag += " · ";
        ctxTag += buildLbl;
    }

    // Highlight best visible locked hero in left "HEROES" panel once hero unlock breakeven (40 pts) is reached!
    std::string heroUnlockNote;
    const bool breakeven = metaTree.is_object() && metaTree.value("hero_breakeven_reached", false);
    if (breakeven && !det.strange_exchange_locked_heroes.empty() &&
        metaTree.contains("hero_unlock_guide") && metaTree["hero_unlock_guide"].is_array()) {
        std::unordered_map<std::string, const DetectedHeroSlot*> lockedById;
        for (const auto& hs : det.strange_exchange_locked_heroes) {
            if (!hs.hero_id.empty()) lockedById[hs.hero_id] = &hs;
        }
        for (const auto& guide : metaTree["hero_unlock_guide"]) {
            std::string hid = guide.value("hero_id", "");
            auto it = lockedById.find(hid);
            if (it == lockedById.end()) continue;
            const auto* slot = it->second;
            OverlayHintBadge hb;
            hb.norm_coords = true;
            hb.circle_frame = false;
            hb.box_cx = slot->norm_x;
            hb.box_cy = slot->norm_y;
            hb.box_w = slot->norm_w * 1.12f;
            hb.box_h = slot->norm_h * 1.16f;
            hb.canon_x = slot->norm_x;
            hb.canon_y = std::max(0.18f, slot->norm_y - slot->norm_h * 0.50f - 0.008f);
            hb.label = Tr(lang, "🔓 100⚙️", "🔓 100⚙️", "🔓 100⚙️", "🔓 100⚙️");
            hb.tone = OverlayTone::Cyan;
            hb.glow = true;
            ov.badges.push_back(std::move(hb));
            heroUnlockNote = guide.value("name", db.HeroName(hid, lang));
            break;
        }
    }

    if (placed == 0 && unlCnt >= 64) {
        ov.banner = Tr(lang, "🏆 СТРАННЫЙ ОБМЕН · Все 64 узла открыты!",
                       "🏆 STRANGE EXCHANGE · All 64 nodes unlocked!",
                       "🏆 奇特交换 · 全部 64 个节点已点满！",
                       "🏆 奇異交換 · 全部 64 個節點已點滿！");
    } else if (!topSummary.empty()) {
        std::string prefix = Tr(lang, "⚙️ СТРАННЫЙ ОБМЕН", "⚙️ STRANGE EXCHANGE", "⚙️ 奇特交换", "⚙️ 奇異交換");
        if (!ctxTag.empty()) prefix += " [" + ctxTag + "]";
        ov.banner = prefix + " · ★ #1: " + topSummary;
        if (!heroUnlockNote.empty()) {
            ov.banner += std::string(Tr(lang, " · 🔓 100⚙️: ", " · 🔓 100⚙️: ", " · 🔓 100⚙️: ", " · 🔓 100⚙️: ")) + heroUnlockNote;
        }
    }

    const std::string respecTip = metaTree.is_object() ? metaTree.value("respec_tip", "") : "";
    if (!respecTip.empty()) {
        OverlayHintBadge rb;
        rb.norm_coords = true;
        rb.canon_x = gridCenterX;
        rb.canon_y = 0.940f;
        rb.label = Tr(lang, "♻️ Совет по бесплатному СБРОСУ (см. «Шестерёнки»)",
                      "♻️ Free RESET tip available (see Cogs tab)",
                      "♻️ 建议免费洗点（查看「齿轮」页）",
                      "♻️ 建議免費洗點（查看「齒輪」頁）");
        rb.tone = OverlayTone::Purple;
        rb.glow = true;
        ov.badges.push_back(std::move(rb));
    }

    ov.active = !ov.badges.empty() || !ov.banner.empty();
    return ov;
}

AdvisorOverlayState BuildHeroPickOverlay(const LocalDetection& det, const GameDatabase& db,
                                         const CollectionStore* collection, Lang lang) {
    AdvisorOverlayState ov;
    ov.screen_type = "hero_pick";
    if (!det.hero_pick_detected || det.hero_pick_cards.empty()) return ov;

    const bool huntMode = (collection != nullptr && collection->HuntMode());
    const json metaTiers = db.rules.value("hero_meta_tier", json::object());
    const json treeBuilds = db.rules.value("meta_hero_tree_builds", json::object());

    auto heroRoleFlags = [&](const std::string& hid, bool& isTank, bool& isMagic, bool& isPhys, bool& isSupport) {
        isTank = isMagic = isPhys = isSupport = false;
        static const std::set<std::string> kFrontline = {
            "axe", "dawnbreaker", "kunkka", "largo", "legion_commander", "mars", "shredder", "spirit_breaker", "marci", "ursa"
        };
        static const std::set<std::string> kSupport = {
            "oracle", "dazzle", "crystal_maiden", "keeper_of_the_light", "largo", "dark_seer", "bex"
        };
        if (kFrontline.count(hid)) isTank = true;
        if (kSupport.count(hid)) isSupport = true;
        std::string defBuild = "magic";
        if (treeBuilds.contains(hid) && treeBuilds[hid].is_object()) {
            defBuild = treeBuilds[hid].value("default_build", "magic");
        }
        if (defBuild == "tank") isTank = true;
        else if (defBuild == "physical") isPhys = true;
        else if (defBuild == "support") { isSupport = true; isMagic = true; }
        else if (defBuild == "hybrid") { isMagic = true; isPhys = true; }
        else isMagic = true;
    };

    int allyTank = 0, allyMagic = 0, allyPhys = 0, allySupp = 0;
    std::set<std::string> allySet(det.ally_ids.begin(), det.ally_ids.end());
    for (const auto& aid : det.ally_ids) {
        bool t, m, p, s;
        heroRoleFlags(aid, t, m, p, s);
        if (t) allyTank++;
        if (m) allyMagic++;
        if (p) allyPhys++;
        if (s) allySupp++;
    }
    const bool hasAllies = !det.ally_ids.empty();
    const bool needTank = hasAllies && allyTank == 0;
    const bool needMagic = hasAllies && allyMagic == 0;
    const bool needPhys = hasAllies && allyPhys == 0;
    const bool needSupp = det.ally_ids.size() >= 2 && allySupp == 0;

    struct PickCand {
        const DetectedHeroSlot* card = nullptr;
        double score = 0.0;
        int metaScore = 10;
        bool unwon = false;
        std::string roleNote;
    };
    std::vector<PickCand> cands;
    int availCount = 0;
    for (const auto& c : det.hero_pick_cards) if (c.available && !allySet.count(c.hero_id)) availCount++;

    for (const auto& c : det.hero_pick_cards) {
        if (c.hero_id.empty() || allySet.count(c.hero_id)) continue;
        if (availCount > 0 && !c.available) continue;
        int ms = 10;
        if (metaTiers.contains(c.hero_id) && metaTiers[c.hero_id].is_object()) {
            ms = metaTiers[c.hero_id].value("score", 10);
        }
        bool isTank, isMagic, isPhys, isSupp;
        heroRoleFlags(c.hero_id, isTank, isMagic, isPhys, isSupp);
        double sc = (double)ms;
        std::string rNote;
        if (needTank && isTank) {
            sc += 5.0;
            rNote = Tr(lang, "нужен фронтлайн", "needs frontline", "缺前排", "缺前排");
        } else if (needMagic && isMagic) {
            sc += 4.0;
            rNote = Tr(lang, "нужен AoE-урон", "needs AoE magic", "缺法系清怪", "缺法系清怪");
        } else if (needPhys && isPhys) {
            sc += 4.0;
            rNote = Tr(lang, "нужен физ-ДПС", "needs phys DPS", "缺物理输出", "缺物理輸出");
        } else if (needSupp && isSupp) {
            sc += 3.0;
            rNote = Tr(lang, "подхил/сейв команде", "team sustain", "团队续航", "團隊續航");
        }
        if (hasAllies && isTank && allyTank >= 2) sc -= 3.0;
        if (hasAllies && isSupp && allySupp >= 2) sc -= 3.0;

        bool unwon = (collection != nullptr && !collection->IsHeroWon(c.hero_id));
        if (huntMode && unwon) sc += 20.0;

        cands.push_back({&c, sc, ms, unwon, std::move(rNote)});
    }
    if (cands.empty()) return ov;

    std::sort(cands.begin(), cands.end(), [](const PickCand& a, const PickCand& b) {
        if (std::fabs(a.score - b.score) > 1e-6) return a.score > b.score;
        return a.metaScore > b.metaScore;
    });

    const int maxBadges = std::min<int>(3, (int)cands.size());
    std::string bannerList;
    std::set<std::string> topPickIds;
    for (int i = 0; i < maxBadges; i++) {
        const auto& pc = cands[i];
        topPickIds.insert(pc.card->hero_id);
        OverlayHintBadge b;
        b.norm_coords = true;
        b.circle_frame = false;
        b.box_cx = pc.card->norm_x;
        b.box_cy = pc.card->norm_y;
        b.box_w = pc.card->norm_w * (i == 0 ? 1.06f : 1.02f);
        b.box_h = pc.card->norm_h * (i == 0 ? 1.05f : 1.02f);
        b.canon_x = pc.card->norm_x;
        b.canon_y = std::min(0.905f, pc.card->norm_y + pc.card->norm_h * 0.50f + 0.015f);

        if (huntMode && pc.unwon) {
            if (i == 0) {
                b.label = "🏆 #1";
                b.tone = OverlayTone::Pink;
                b.glow = true;
            } else if (i == 1) {
                b.label = "🏆 #2";
                b.tone = OverlayTone::Pink;
                b.glow = false;
            } else {
                b.label = "🏆 #3";
                b.tone = OverlayTone::Cyan;
                b.glow = false;
            }
        } else {
            if (i == 0) {
                b.label = "★ #1";
                b.tone = OverlayTone::Gold;
                b.glow = true;
            } else if (i == 1) {
                b.label = "#2";
                b.tone = OverlayTone::Green;
                b.glow = false;
            } else {
                b.label = "#3";
                b.tone = OverlayTone::Cyan;
                b.glow = false;
            }
        }
        ov.badges.push_back(std::move(b));

        std::string hName = db.HeroName(pc.card->hero_id, lang);
        if (i == 0) {
            std::string tierStr = (pc.metaScore >= 20) ? "S" : (pc.metaScore >= 17 ? "A" : (pc.metaScore >= 11 ? "B" : "C"));
            bannerList = "#1 " + hName + " (" + Tr(lang, "Тир ", "Tier ", "", "") + tierStr;
            if (!pc.roleNote.empty()) bannerList += " · " + pc.roleNote;
            if (huntMode && pc.unwon) bannerList += Tr(lang, " · без победы", " · unwon", " · 未通关", " · 未通關");
            bannerList += ")";
        } else {
            bannerList += " · #" + std::to_string(i + 1) + " " + hName;
        }
    }

    // Per-card Hero Challenge indicators across all hero cards (emerald ✓ = cleared, ruby ★ + border = available & uncleared)
    int wonTotal = 0;
    int availUnwon = 0;
    const int heroRosterTotal = db.Heroes().is_object() && !db.Heroes().empty() ? (int)db.Heroes().size() : 31;
    if (collection != nullptr) {
        wonTotal = collection->HeroesWonCount();
        for (const auto& c : det.hero_pick_cards) {
            if (c.hero_id.empty()) continue;
            bool pickable = c.available && !allySet.count(c.hero_id);
            if (pickable && !collection->IsHeroWon(c.hero_id)) availUnwon++;
        }
        for (const auto& c : det.hero_pick_cards) {
            if (c.hero_id.empty()) continue;
            bool pickable = c.available && !allySet.count(c.hero_id);
            bool isWon = collection->IsHeroWon(c.hero_id);
            if (!isWon && !pickable) continue;  // Leave locked / ally-picked uncompleted cards clutter-free
            HeroChallengeCardOverlay hc;
            hc.norm_x = c.norm_x;
            hc.norm_y = c.norm_y;
            hc.norm_w = c.norm_w;
            hc.norm_h = c.norm_h;
            hc.available = pickable;
            hc.won = isWon;
            hc.dim_completed = isWon && pickable && huntMode && availUnwon > 0;
            hc.is_top_pick = (topPickIds.count(c.hero_id) > 0);
            ov.hero_challenge_cards.push_back(hc);
        }
    }

    std::string chalSuffix;
    if (collection != nullptr) {
        if (wonTotal >= heroRosterTotal) {
            chalSuffix = std::string(" · 🏆 ") + std::to_string(wonTotal) + "/" + std::to_string(heroRosterTotal) + " ✓";
        } else if (availUnwon > 0) {
            chalSuffix = std::string(Tr(lang, " · 🏆 Испытание 5+: ", " · 🏆 Challenge 5+: ", " · 🏆 挑战 5+: ", " · 🏆 挑戰 5+: ")) +
                         std::to_string(wonTotal) + "/" + std::to_string(heroRosterTotal) +
                         Tr(lang, " (не пройдено: ", " (", "（可选未通关 ", "（可選未通關 ") +
                         std::to_string(availUnwon) +
                         Tr(lang, ")", " left)", "）", "）");
        } else {
            chalSuffix = std::string(Tr(lang, " · 🏆 Испытание 5+: ", " · 🏆 Challenge 5+: ", " · 🏆 挑战 5+: ", " · 🏆 挑戰 5+: ")) +
                         std::to_string(wonTotal) + "/" + std::to_string(heroRosterTotal) +
                         Tr(lang, " (все доступные пройдены ✓)", " (all available cleared ✓)", "（当前可选已全通关 ✓）", "（目前可選已全通關 ✓）");
        }
    }

    if (huntMode) {
        if (collection != nullptr) {
            std::string prog = " (" + std::to_string(wonTotal) + "/" + std::to_string(heroRosterTotal);
            if (availUnwon > 0) {
                prog += std::string(Tr(lang, " · не пройдено: ", " · unwon: ", " · 未通关: ", " · 未通關: ")) + std::to_string(availUnwon);
            } else if (wonTotal < heroRosterTotal) {
                prog += Tr(lang, " · все доступные ✓", " · all available ✓", " · 可选全通 ✓", " · 可選全通 ✓");
            }
            prog += "): ";
            ov.banner = std::string(Tr(lang, "🏆 ОХОТА НА ГЕРОЕВ", "🏆 HERO HUNT", "🏆 英雄狩猎", "🏆 英雄狩獵")) + prog + bannerList;
        } else {
            ov.banner = std::string(Tr(lang, "🏆 ОХОТА НА ГЕРОЕВ: ", "🏆 HERO HUNT: ", "🏆 英雄狩猎：", "🏆 英雄狩獵：")) + bannerList;
        }
    } else {
        ov.banner = std::string(Tr(lang, "🎯 ЛУЧШИЙ ПИК: ", "🎯 BEST PICK: ", "🎯 推荐选人：", "🎯 推薦選角：")) + bannerList + chalSuffix;
    }
    ov.active = !ov.badges.empty() || !ov.banner.empty() || !ov.hero_challenge_cards.empty();
    return ov;
}

namespace {
std::string FormatGoldSpaced(int v) {
    if (v < 0) return "?";
    std::string s = std::to_string(v);
    if (s.size() <= 3) return s;
    std::string out;
    out.reserve(s.size() + s.size() / 3);
    size_t rem = s.size() % 3;
    if (rem > 0) {
        out.append(s, 0, rem);
        if (rem < s.size()) out.push_back(' ');
    }
    for (size_t i = rem; i < s.size(); i += 3) {
        if (i > rem) out.push_back(' ');
        out.append(s, i, 3);
    }
    return out;
}

int CountRecipes(const std::vector<DetectedDotaItem>& items) {
    int n = 0;
    for (const auto& it : items) {
        if (it.id == "item_recipe") n++;
    }
    return n;
}

int SumVec(const std::vector<int>& v) {
    int s = 0;
    for (int x : v) s += x;
    return s;
}
}  // namespace

json Dota5v5NetWorthState::ToJson(const GameDatabase& db, Lang lang) const {
    auto serItems = [&](const std::vector<DetectedDotaItem>& items) {
        json arr = json::array();
        for (const auto& it : items) {
            arr.push_back({
                {"id", it.id},
                {"name", db.DotaItemName(it.id, lang)},
                {"slot", it.slot},
                {"charges", it.charges},
                {"unit_cost", it.unit_cost},
                {"total_cost", it.total_cost},
            });
        }
        return arr;
    };
    return {
        {"active", active},
        {"net_worth", net_worth},
        {"gold", gold >= 0 ? json(gold) : json(nullptr)},
        {"inv_value", inv_value},
        {"backpack_value", backpack_value},
        {"stash_value", stash_value},
        {"courier_value", courier_value},
        {"recipe_value", recipe_value},
        {"buff_value", buff_value},
        {"hero_dead", hero_dead},
        {"courier_has_items", courier_has_items},
        {"stash_visible", stash_visible},
        {"inspecting_other", inspecting_other},
        {"inventory", serItems(inventory)},
        {"backpack", serItems(backpack)},
        {"stash", serItems(stash)},
    };
}

void Dota5v5NetWorthTracker::Reset() {
    cur_ = Dota5v5NetWorthState{};
    has_prev_ = false;
    last_active_sec_ = -1000.0;
    prev_sec_ = 0.0;
    prev_gold_ = -1;
    prev_inv_total_ = 0;
    prev_stash_total_ = 0;
    prev_stash_visible_ = false;
    prev_courier_ = false;
    prev_dead_ = false;
    prev_inv_recipes_ = 0;
    prev_stash_recipes_ = 0;
    courier_off_streak_ = 0;
    courier_value_ = 0;
    stash_empty_streak_ = 0;
    pending_gold_drop_ticks_ = 0;
    pending_inv_swap_ticks_ = 0;
    last_inv_slots_ = {};
    last_inv_has_ = {};
    prev_backpack_.clear();
    cached_stash_.clear();
    cached_stash_total_ = 0;
    cached_stash_recipes_ = 0;
    inv_recipe_costs_.clear();
    stash_recipe_costs_.clear();
}

Dota5v5NetWorthState Dota5v5NetWorthTracker::Update(const Dota5v5Detection& det, const GameDatabase& db, double nowSec) {
    if (!det.active) {
        if (cur_.active && (nowSec - last_active_sec_) > 15.0) {
            Reset();
        }
        cur_.active = false;
        return cur_;
    }

    // Auto-reset if returning after a long gap (new match)
    if (has_prev_ && (nowSec - last_active_sec_) > 60.0) {
        Reset();
    }
    last_active_sec_ = nowSec;
    cur_.active = true;
    cur_.hero_dead = det.hero_dead;
    cur_.courier_has_items = det.courier_has_items;
    cur_.stash_visible = det.stash_visible;
    cur_.inspecting_other = det.inspecting_other;

    // 1. Raw gold (preserve previous reading on single occluded tick; 1-tick drop outlier filter applied after inv/stash diff)
    int curGold = (det.gold >= 0) ? det.gold : cur_.gold;

    // 2. Inventory + Backpack + Consumed Buffs
    //    - Preserve per-slot items while dimmed/on cooldown (prevents Urn/BKB/Blink CD drops or hallucinations!)
    //    - Carry items moved from Backpack -> Inventory into their 6-second grayscale backpack-CD slot!
    //    - Debounce 1-tick sudden non-purchase full-inventory replacements (brief click on ally/enemy hero!)
    if (!det.inspecting_other) {
        std::array<DetectedDotaItem, 6> nextSlots{};
        std::array<bool, 6> nextHas{};
        for (const auto& it : det.inventory) {
            if (it.slot >= 0 && it.slot < 6) {
                nextSlots[it.slot] = it;
                nextHas[it.slot] = true;
            }
        }
        // 2a. Per-slot cooldown preservation: if a slot is occupied by a dimmed/CD icon and did not cleanly match
        //     a different item (score < 0.78), keep the previously known item in that exact slot!
        for (int s = 0; s < 6; s++) {
            if (last_inv_has_[s] && det.inv_slot_occupied_cd[s]) {
                if (!nextHas[s] || (nextSlots[s].id != last_inv_slots_[s].id && nextSlots[s].score < 0.78f)) {
                    nextSlots[s] = last_inv_slots_[s];
                    nextHas[s] = true;
                }
            }
        }
        // 2b. Backpack -> Inventory 6-second grayscale cooldown transfer (e.g. stat-toggling Urn into Backpack for Salve and back!)
        //     If a previously empty inventory slot just became occupied by a grayscale CD icon, and an item just disappeared
        //     from Backpack (or moved from another inventory slot), assign that item to this CD slot!
        std::vector<DetectedDotaItem> departedBp;
        if (!prev_backpack_.empty()) {
            std::vector<bool> matchedBp(det.backpack.size(), false);
            for (const auto& oldIt : prev_backpack_) {
                bool stillInBp = false;
                for (size_t j = 0; j < det.backpack.size(); j++) {
                    if (!matchedBp[j] && det.backpack[j].id == oldIt.id) {
                        matchedBp[j] = true;
                        stillInBp = true;
                        break;
                    }
                }
                if (!stillInBp) {
                    bool alreadyInInv = false;
                    for (int s = 0; s < 6; s++) {
                        if (nextHas[s] && !last_inv_has_[s] && nextSlots[s].id == oldIt.id) {
                            alreadyInInv = true;
                            break;
                        }
                    }
                    if (!alreadyInInv) departedBp.push_back(oldIt);
                }
            }
        }
        for (int s = 0; s < 6; s++) {
            if (!nextHas[s] && det.inv_slot_occupied_cd[s] && !departedBp.empty()) {
                nextSlots[s] = departedBp.front();
                nextSlots[s].slot = s;
                nextHas[s] = true;
                departedBp.erase(departedBp.begin());
            }
        }
        std::vector<DetectedDotaItem> candInv;
        int candInvVal = 0;
        for (int s = 0; s < 6; s++) {
            if (nextHas[s]) {
                candInv.push_back(nextSlots[s]);
                candInvVal += nextSlots[s].total_cost;
            }
        }
        if (candInv.empty() && det.inventory.empty() && det.visible_inv_value > 0) {
            candInvVal = det.visible_inv_value;
        }
        const int candTotal = candInvVal + det.visible_backpack_value + det.visible_buff_value;
        // Detect 1-second click on another hero: zero item-ID overlap with previous non-empty inventory,
        // no gold spend/sale and no active courier delivery!
        bool suspiciousForeignSwap = false;
        if (has_prev_ && !cur_.inventory.empty() && !candInv.empty() && !prev_courier_ && !det.courier_has_items) {
            bool anyOverlap = false;
            for (const auto& a : cur_.inventory) {
                for (const auto& b : candInv) {
                    if (a.id == b.id) { anyOverlap = true; break; }
                }
                if (anyOverlap) break;
            }
            int goldDiff = (prev_gold_ >= 0 && curGold >= 0) ? std::abs(curGold - prev_gold_) : 0;
            if (!anyOverlap && std::abs(candTotal - prev_inv_total_) >= 120 && goldDiff <= 30) {
                suspiciousForeignSwap = true;
            }
        }
        if (suspiciousForeignSwap && pending_inv_swap_ticks_ < 1) {
            pending_inv_swap_ticks_++;
        } else {
            pending_inv_swap_ticks_ = 0;
            cur_.inventory = std::move(candInv);
            cur_.inv_value = candInvVal;
            cur_.backpack = det.backpack;
            cur_.backpack_value = det.visible_backpack_value;
            cur_.buff_value = det.visible_buff_value;
            last_inv_slots_ = nextSlots;
            last_inv_has_ = nextHas;
            prev_backpack_ = det.backpack;
        }
    }
    const int curInvTotal = cur_.inv_value + cur_.backpack_value + cur_.buff_value;
    const int curInvRecipes = CountRecipes(cur_.inventory) + CountRecipes(cur_.backpack);
    const int invGain = has_prev_ ? std::max(0, curInvTotal - prev_inv_total_) : 0;

    // 3. Stash (persist across brief semi-transparent header flickers or 1-tick shop-tooltip occlusions
    //    until courier picks up, items arrive in inventory, or stash reads visibly empty for 2 consecutive ticks!)
    int curStashTotal = cached_stash_total_;
    int curStashRecipes = cached_stash_recipes_;
    if (det.stash_visible) {
        const bool emptyFlicker = det.stash.empty() && !cached_stash_.empty() &&
                                  !det.courier_has_items && invGain == 0 && stash_empty_streak_ < 1;
        if (emptyFlicker) {
            stash_empty_streak_++;
        } else {
            stash_empty_streak_ = 0;
            cached_stash_ = det.stash;
            cached_stash_total_ = det.visible_stash_value;
            cached_stash_recipes_ = CountRecipes(det.stash);
            curStashTotal = cached_stash_total_;
            curStashRecipes = cached_stash_recipes_;
        }
    } else if (det.courier_has_items) {
        // Items left stash onto courier!
        stash_empty_streak_ = 0;
        cached_stash_.clear();
        cached_stash_total_ = 0;
        cached_stash_recipes_ = 0;
        curStashTotal = 0;
        curStashRecipes = 0;
    } else {
        stash_empty_streak_ = 0;
    }
    cur_.stash = cached_stash_;

    // 1-tick gold drop OCR outlier filter (e.g. '8' -> '0' single-frame misread dropping gold by 80g while
    // alive with zero inventory/stash/recipe/courier changes!)
    if (has_prev_ && prev_gold_ >= 0 && curGold >= 0) {
        const int stashGainPre = std::max(0, curStashTotal - prev_stash_total_);
        const bool unexplainedDrop = (prev_gold_ - curGold) >= 25 && !det.hero_dead &&
                                     invGain == 0 && stashGainPre == 0 && !det.courier_has_items &&
                                     curStashRecipes == prev_stash_recipes_ && curInvRecipes == prev_inv_recipes_;
        if (unexplainedDrop && pending_gold_drop_ticks_ < 1) {
            pending_gold_drop_ticks_++;
            curGold = prev_gold_;
        } else {
            pending_gold_drop_ticks_ = 0;
        }
    } else {
        pending_gold_drop_ticks_ = 0;
    }
    cur_.gold = curGold;

    if (has_prev_) {
        const double dt = std::clamp(nowSec - prev_sec_, 0.0, 10.0);
        const int passiveEst = (dt <= 4.0) ? (int)std::lround(dt * 1.5) : 0;

        // If hero walked into fountain and picked up cached stash directly into inventory while stash bar closed
        if (!det.stash_visible && !det.courier_has_items && invGain > 0 && cached_stash_total_ > 0) {
            cached_stash_total_ = std::max(0, cached_stash_total_ - invGain);
            curStashTotal = cached_stash_total_;
            if (cached_stash_total_ == 0) cached_stash_.clear();
        }

        // 3a. Stash -> Courier transfer (works even if stash header briefly flickered off right before courier pickup!)
        const int stashDrop = std::max(0, prev_stash_total_ - curStashTotal);
        if (det.courier_has_items && stashDrop > 0 && invGain < stashDrop) {
            courier_value_ += (stashDrop - invGain);
        }
        // Recipe moved from Stash -> Courier (or Stash -> Inventory)
        if (curStashRecipes < prev_stash_recipes_) {
            int moved = prev_stash_recipes_ - curStashRecipes;
            while (moved-- > 0 && !stash_recipe_costs_.empty()) {
                int rc = stash_recipe_costs_.front();
                stash_recipe_costs_.erase(stash_recipe_costs_.begin());
                if (curInvRecipes > prev_inv_recipes_) {
                    inv_recipe_costs_.push_back(rc);
                } else if (det.courier_has_items && invGain < rc) {
                    courier_value_ += rc;
                }
            }
        }

        // 3b. Keep recipe cost queues synced with visible recipe counts
        while ((int)inv_recipe_costs_.size() > curInvRecipes) {
            inv_recipe_costs_.erase(inv_recipe_costs_.begin());
        }
        while ((int)stash_recipe_costs_.size() > curStashRecipes) {
            stash_recipe_costs_.erase(stash_recipe_costs_.begin());
        }

        // 3c. Detect gold spend (shop purchase while alive -> recipe or direct-to-courier item)
        //     Every official Dota 2 item & recipe cost is an exact multiple of 5g!
        if (prev_gold_ >= 0 && curGold >= 0 && !det.hero_dead && !prev_dead_) {
            int rawDrop = prev_gold_ - curGold;
            if (rawDrop >= 25) {
                int stashGain = std::max(0, curStashTotal - prev_stash_total_);
                int unexplained = rawDrop - invGain - stashGain;
                if (unexplained >= 25) {
                    int estSpend = unexplained + passiveEst;
                    if (det.stash_visible && curStashRecipes > prev_stash_recipes_) {
                        int rc = db.SnapDotaRecipeCost(estSpend);
                        stash_recipe_costs_.push_back(rc);
                    } else if (curInvRecipes > prev_inv_recipes_) {
                        int rc = db.SnapDotaRecipeCost(estSpend);
                        inv_recipe_costs_.push_back(rc);
                    } else if (det.courier_has_items) {
                        int snapped5 = ((estSpend + 2) / 5) * 5;
                        courier_value_ += std::max(30, snapped5);
                    }
                }
            }
        }

        // 3d. Courier delivery reconciliation (zero cumulative drift!)
        if (det.courier_has_items) {
            courier_off_streak_ = 0;
            if (invGain > 0 && courier_value_ > 0) {
                courier_value_ = std::max(0, courier_value_ - invGain);
                if (courier_value_ < 30) courier_value_ = 0;
            }
        } else {
            courier_off_streak_++;
            if (invGain > 0 || courier_off_streak_ >= 2 || det.stash_visible || courier_value_ < 30) {
                courier_value_ = 0;
            }
        }
    }

    cur_.stash_value = curStashTotal;
    cur_.courier_value = courier_value_;
    cur_.recipe_value = SumVec(inv_recipe_costs_) + SumVec(stash_recipe_costs_);
    if (curGold >= 0) {
        cur_.net_worth = curGold + curInvTotal + cur_.stash_value + cur_.courier_value + cur_.recipe_value;
    }

    has_prev_ = true;
    prev_sec_ = nowSec;
    prev_gold_ = curGold;
    prev_inv_total_ = curInvTotal;
    prev_stash_total_ = curStashTotal;
    prev_stash_visible_ = det.stash_visible;
    prev_courier_ = det.courier_has_items;
    prev_dead_ = det.hero_dead;
    prev_inv_recipes_ = curInvRecipes;
    prev_stash_recipes_ = curStashRecipes;
    return cur_;
}

AdvisorOverlayState BuildDota5v5Overlay(const Dota5v5NetWorthState& nw, const GameDatabase& /*db*/, Lang /*lang*/) {
    AdvisorOverlayState ov;
    ov.screen_type = "dota5v5";
    if (!nw.active || nw.gold < 0) return ov;

    OverlayHintBadge b;
    b.norm_coords = false;  // Special left-anchored Hor+ borderless HUD placement in BoxOverlayWindow for "dota5v5"
    b.canon_x = 114.0f;     // Directly right of top-left 3-bar menu icon (≡ ends at x=99 in canonical 788p)
    b.canon_y = 20.0f;      // Vertically centered with top-left icons (↑ ⚙ ≡ span y=13..27, mid=20)
    b.label = FormatGoldSpaced(nw.net_worth);
    b.tone = OverlayTone::Gold;
    b.glow = false;
    ov.badges.push_back(std::move(b));
    ov.active = true;
    return ov;
}

}  // namespace dh
