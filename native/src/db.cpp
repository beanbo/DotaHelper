#include "db.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace dh {

namespace {
std::string NormKey(const std::string& s) {
    // UTF-8 aware ASCII + Cyrillic + CJK alphanumeric filter
    std::wstring w = Utf8ToWide(s);
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t c : w) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
        else if (c >= 0x0410 && c <= 0x042F) c = (wchar_t)(c + 0x20);  // А..Я -> а..я
        else if (c == 0x0401) c = 0x0451;                              // Ё -> ё
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') ||
                  (c >= 0x0430 && c <= 0x044F) || c == 0x0451 ||
                  (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF);
        if (ok) out.push_back(c);
    }
    return WideToUtf8(out);
}

std::string StripPrefix(const std::string& s, const char* pref) {
    size_t n = strlen(pref);
    return s.size() >= n && s.compare(0, n, pref) == 0 ? s.substr(n) : s;
}

void LoadSet(const json& j, const char* key, std::unordered_set<std::string>& out) {
    out.clear();
    if (j.contains(key) && j[key].is_array()) {
        for (const auto& v : j[key]) {
            if (v.is_string()) out.insert(v.get<std::string>());
        }
    }
}

int CogsForNextPoint(int ptsSpent) { return 20 + 2 * std::max(0, ptsSpent); }
int CumulativeCogs(int ptsSpent) { int n = std::max(0, ptsSpent); return n * (n + 19); }
}  // namespace

bool GameDatabase::Load() {
    std::string rawDb, rawRules;
    if (!ReadFileString(DbPath(), rawDb)) {
        LogError("Failed to read dark_carnival_db.json from " + WideToUtf8(DbPath().wstring()));
        return false;
    }
    try {
        db = json::parse(rawDb);
    } catch (const std::exception& e) {
        LogError(std::string("JSON parse error in dark_carnival_db.json: ") + e.what());
        return false;
    }
    if (ReadFileString(MetaRulesPath(), rawRules)) {
        try { rules = json::parse(rawRules); } catch (...) { rules = json::object(); }
    } else {
        rules = json::object();
    }

    for (const char* key : {"heroes", "items", "souvenirs", "blessings", "tarots", "meta"}) {
        if (!db.contains(key) || !db[key].is_object() || db[key].empty()) {
            LogError(std::string("Invalid game database section: ") + key);
            return false;
        }
    }
    if (!db["blessings"].contains("nodes") || !db["blessings"]["nodes"].is_object() || db["blessings"]["nodes"].size() != 64 ||
        !rules.is_object() || !rules.contains("hero_skill_plans")) {
        LogError("Invalid blessings or meta rules");
        return false;
    }
    heroes_ = db.value("heroes", json::object());
    items_ = db.value("items", json::object());
    souvenirs_ = db.value("souvenirs", json::object());
    tarots_ = db.value("tarots", json::object());
    blessings_ = db.value("blessings", json::object());
    meta_ = db.value("meta", json::object());

    LoadSet(rules, "default_trash_items", trash_items);
    if (trash_items.empty()) {
        trash_items = {"item_black_king_bar", "item_blink", "item_swift_blink", "item_overwhelming_blink", "item_arcane_blink"};
    }
    LoadSet(rules, "survival_core_items", survival_core_items);
    LoadSet(rules, "early_survival_components", early_survival_components);
    LoadSet(rules, "glass_cannon_early_traps", glass_cannon_early_traps);
    LoadSet(rules, "boot_items", boot_items);
    LoadSet(rules, "temp_filler_items", temp_filler_items);
    LoadSet(rules, "tank_priority_items", tank_priority_items);
    LoadSet(rules, "dps_priority_items", dps_priority_items);

    meta_node_rank.clear();
    if (rules.contains("meta_recommended_order") && rules["meta_recommended_order"].is_array()) {
        int rank = 1;
        for (const auto& nid : rules["meta_recommended_order"]) {
            if (nid.is_string()) meta_node_rank[nid.get<std::string>()] = rank++;
        }
    }

    BuildIndexes();

    // Load optional standard Dota 2 5v5 item catalog (exact patch costs + recipe costs for Net Worth)
    dota_items_.clear();
    dota_recipe_costs_.clear();
    dota_shard_cost_ = 1400;
    dota_scepter_blessing_cost_ = 5800;
    std::string rawDotaItems;
    if (ReadFileString(DotaItemsPath(), rawDotaItems)) {
        try {
            auto dj = json::parse(rawDotaItems);
            if (dj.contains("meta") && dj["meta"].is_object()) {
                dota_shard_cost_ = dj["meta"].value("shard_cost", 1400);
                dota_scepter_blessing_cost_ = dj["meta"].value("scepter_blessing_cost", 5800);
            }
            if (dj.contains("recipe_costs") && dj["recipe_costs"].is_array()) {
                for (const auto& rc : dj["recipe_costs"]) {
                    if (rc.is_number_integer() && rc.get<int>() > 0) dota_recipe_costs_.push_back(rc.get<int>());
                }
                std::sort(dota_recipe_costs_.begin(), dota_recipe_costs_.end());
            }
            if (dj.contains("items") && dj["items"].is_object()) {
                for (auto it = dj["items"].begin(); it != dj["items"].end(); ++it) {
                    if (!it.value().is_object()) continue;
                    DotaItemDef def;
                    def.id = it.key();
                    def.name = it.value().value("name", it.key());
                    def.name_ru = it.value().value("name_ru", def.name);
                    def.cost = it.value().value("cost", 0);
                    def.unit_cost = it.value().value("unit_cost", def.cost);
                    def.stackable = it.value().value("stackable", false);
                    def.initial_charges = std::max(1, it.value().value("initial_charges", 1));
                    def.cdn_image = it.value().value("cdn_image", "");
                    dota_items_[def.id] = std::move(def);
                }
            }
        } catch (const std::exception& e) {
            LogError(std::string("JSON parse error in dota_items.json: ") + e.what());
        }
    }

    loaded = true;
    return true;
}

void GameDatabase::BuildIndexes() {
    item_lookup_.clear();
    souv_lookup_.clear();
    hero_lookup_.clear();

    for (auto it = items_.begin(); it != items_.end(); ++it) {
        const std::string& iid = it.key();
        const json& obj = it.value();
        for (const std::string& c : {iid, StripPrefix(iid, "item_"), StripPrefix(iid, "item_dc_"),
                                     obj.value("name_en", ""), obj.value("name_ru", ""),
                                     obj.value("name_zh_cn", ""), obj.value("name_zh_tw", "")}) {
            std::string k = NormKey(c);
            if (!k.empty()) item_lookup_.emplace(k, iid);
        }
    }
    static const std::pair<const char*, const char*> kAliases[] = {
        {"bkb", "item_black_king_bar"}, {"aghs", "item_ultimate_scepter"}, {"aghanim", "item_ultimate_scepter"},
        {"scepter", "item_ultimate_scepter"}, {"shard", "item_aghanims_shard"}, {"daedalus", "item_greater_crit"},
        {"gleipnir", "item_gungir"}, {"bookofthedead", "item_necronomicon_4"}, {"necro4", "item_necronomicon_4"},
        {"octarine", "item_octarine_core"}, {"ac", "item_assault"}, {"shivas", "item_shivas_guard"},
        {"mkb", "item_monkey_king_bar"}, {"sny", "item_sange_and_yasha"}, {"kns", "item_kaya_and_sange"},
        {"ynk", "item_yasha_and_kaya"},
    };
    for (auto [k, v] : kAliases) {
        if (items_.contains(v)) item_lookup_[k] = v;
    }

    for (auto it = souvenirs_.begin(); it != souvenirs_.end(); ++it) {
        const std::string& sid = it.key();
        const json& obj = it.value();
        for (const std::string& c : {sid, StripPrefix(sid, "item_dark_carnival_relic_"),
                                     obj.value("name_en", ""), obj.value("name_ru", ""),
                                     obj.value("name_zh_cn", ""), obj.value("name_zh_tw", "")}) {
            std::string k = NormKey(c);
            if (!k.empty()) souv_lookup_.emplace(k, sid);
        }
    }

    for (auto it = heroes_.begin(); it != heroes_.end(); ++it) {
        const std::string& hid = it.key();
        const json& obj = it.value();
        for (const std::string& c : {hid, obj.value("npc_name", ""), obj.value("name_en", ""), obj.value("name_ru", ""),
                                     obj.value("name_zh_cn", ""), obj.value("name_zh_tw", "")}) {
            std::string k = NormKey(c);
            if (!k.empty()) hero_lookup_.emplace(k, hid);
        }
    }
}

const json* GameDatabase::FindHero(const std::string& id) const {
    auto it = heroes_.find(id);
    return it != heroes_.end() ? &(*it) : nullptr;
}
const json* GameDatabase::FindItem(const std::string& id) const {
    auto it = items_.find(id);
    return it != items_.end() ? &(*it) : nullptr;
}
const json* GameDatabase::FindSouvenir(const std::string& id) const {
    auto it = souvenirs_.find(id);
    return it != souvenirs_.end() ? &(*it) : nullptr;
}

const DotaItemDef* GameDatabase::FindDotaItem(const std::string& id) const {
    auto it = dota_items_.find(id);
    return it != dota_items_.end() ? &it->second : nullptr;
}

std::string GameDatabase::DotaItemName(const std::string& id, Lang lang) const {
    if (const auto* d = FindDotaItem(id)) {
        return (lang == Lang::Ru && !d->name_ru.empty()) ? d->name_ru : d->name;
    }
    return ItemName(id, lang);
}

int GameDatabase::SnapDotaRecipeCost(int observedDrop) const {
    if (observedDrop <= 0) return 0;
    int best = observedDrop;
    int bestDiff = 1000000;
    for (int rc : dota_recipe_costs_) {
        int diff = std::abs(rc - observedDrop);
        if (diff < bestDiff) {
            bestDiff = diff;
            best = rc;
        }
    }
    // Snap to exact official recipe cost when within passive-gold / small tick tolerance (+-25g)
    return (bestDiff <= 25) ? best : observedDrop;
}

std::string GameDatabase::ItemName(const std::string& id, Lang lang) const {
    if (auto* it = FindItem(id)) return PickLoc(*it, "name", lang, id);
    return id;
}
std::string GameDatabase::SouvenirName(const std::string& id, Lang lang) const {
    if (auto* s = FindSouvenir(id)) return PickLoc(*s, "name", lang, id);
    return id;
}
std::string GameDatabase::HeroName(const std::string& id, Lang lang) const {
    if (auto* h = FindHero(id)) return PickLoc(*h, "name", lang, id);
    return id;
}

std::string GameDatabase::InferItemRole(const std::string& id, Lang lang) const {
    json rolesObj = PickRuleObj(rules, "item_roles", lang);
    if (rolesObj.contains(id) && rolesObj[id].is_string()) {
        return rolesObj[id].get<std::string>();
    }
    if (rules.contains("item_roles") && rules["item_roles"].contains(id) && rules["item_roles"][id].is_string()) {
        return rules["item_roles"][id].get<std::string>();
    }
    if (auto* it = FindItem(id); it && it->value("is_antique", false))
        return Tr(lang, "Реликвия", "Antique", "古董", "古董");
    return Tr(lang, "Кор-слот", "Core Slot", "核心装", "核心裝");
}

std::string GameDatabase::MatchItemId(const std::string& query) const {
    if (query.empty()) return {};
    if (items_.contains(query)) return query;
    auto it = item_lookup_.find(NormKey(query));
    return it != item_lookup_.end() ? it->second : "";
}
std::string GameDatabase::MatchSouvenirId(const std::string& query) const {
    if (query.empty()) return {};
    if (souvenirs_.contains(query)) return query;
    auto it = souv_lookup_.find(NormKey(query));
    return it != souv_lookup_.end() ? it->second : "";
}
std::string GameDatabase::MatchHeroId(const std::string& query) const {
    if (query.empty()) return {};
    if (heroes_.contains(query)) return query;
    auto it = hero_lookup_.find(NormKey(query));
    return it != hero_lookup_.end() ? it->second : "";
}

GameDatabase::ExpandResult GameDatabase::ExpandNeeded(const std::string& itemId,
                                                      std::map<std::string, int>& invCounter,
                                                      int depth,
                                                      Lang lang) const {
    ExpandResult res;
    const json* it = FindItem(itemId);
    if (!it) return res;

    int totalCost = std::max(it->value("total_cost", it->value("cost", 0)), 1);
    res.total_cost = totalCost;

    if (invCounter[itemId] > 0) {
        invCounter[itemId]--;
        res.owned = true;
        res.remaining_cost = 0;
        return res;
    }

    bool hasVariants = it->contains("recipe") && (*it)["recipe"].is_object() &&
                       (*it)["recipe"].contains("variants") && (*it)["recipe"]["variants"].is_array() &&
                       !(*it)["recipe"]["variants"].empty();
    if (!hasVariants || depth > 6) {
        res.remaining_cost = it->value("total_cost", it->value("cost", 0));
        res.missing_components = {itemId};
        res.watch_ids = {itemId};
        return res;
    }

    const json& rec = (*it)["recipe"];
    int recCost = rec.value("recipe_cost", 0);
    bool haveBest = false;
    ExpandResult bestRes;
    std::map<std::string, int> bestInv;

    for (const auto& variant : rec["variants"]) {
        if (!variant.is_array()) continue;
        auto trialInv = invCounter;
        ExpandResult cand;
        cand.total_cost = totalCost;
        cand.recipe_cost = recCost;
        cand.remaining_cost = recCost;
        cand.watch_ids.insert(itemId);
        cand.direct_steps = json::array();

        for (const auto& cidVal : variant) {
            std::string cid = cidVal.get<std::string>();
            auto sub = ExpandNeeded(cid, trialInv, depth + 1, lang);
            cand.remaining_cost += sub.remaining_cost;
            cand.missing_components.insert(cand.missing_components.end(), sub.missing_components.begin(), sub.missing_components.end());
            if (!sub.owned) {
                cand.watch_ids.insert(cid);
                cand.watch_ids.insert(sub.watch_ids.begin(), sub.watch_ids.end());
            }
            const json* co = FindItem(cid);
            std::string locNm = co ? PickLoc(*co, "name", lang, cid) : cid;
            cand.direct_steps.push_back({
                {"id", cid},
                {"name", locNm},
                {"name_ru", co ? co->value("name_ru", cid) : cid},
                {"name_en", co ? co->value("name_en", cid) : cid},
                {"cost", co ? co->value("total_cost", co->value("cost", 0)) : 0},
                {"owned", sub.owned},
                {"is_antique", co ? co->value("is_antique", false) : false},
            });
        }
        if (!haveBest || cand.remaining_cost < bestRes.remaining_cost) {
            haveBest = true;
            bestRes = std::move(cand);
            bestInv = std::move(trialInv);
        } else if (cand.remaining_cost == bestRes.remaining_cost) {
            // Keep equal-cost alternative components (e.g. Apex, Trident, Vambrace, Treads) in watch_ids.
            bestRes.watch_ids.insert(cand.watch_ids.begin(), cand.watch_ids.end());
        }
    }

    if (haveBest) {
        invCounter = std::move(bestInv);
        return bestRes;
    }
    res.remaining_cost = it->value("total_cost", 0);
    res.watch_ids.insert(itemId);
    return res;
}

json GameDatabase::ComputeWishlistPlan(const std::vector<std::string>& targets,
                                       const std::vector<std::string>& inventory,
                                       const std::string& heroId,
                                       Lang lang) const {
    std::map<std::string, int> invBase;
    for (const auto& iid : inventory) invBase[iid]++;

    std::unordered_set<std::string> heroPool;
    if (auto* h = FindHero(heroId)) {
        for (const char* k : {"pool_items", "pool_antiques"}) {
            if (h->contains(k) && (*h)[k].is_array()) {
                for (const auto& x : (*h)[k]) heroPool.insert(x.get<std::string>());
            }
        }
    }

    json targetsOut = json::array();
    std::map<std::string, std::vector<std::string>> watchMap;

    for (const auto& tid : targets) {
        const json* it = FindItem(tid);
        if (!it) continue;
        auto invCopy = invBase;
        auto ex = ExpandNeeded(tid, invCopy, 0, lang);
        int pct = ex.owned ? 100 : std::clamp((int)std::lround(100.0 * (1.0 - (double)ex.remaining_cost / std::max(1, ex.total_cost))), 0, 99);
        targetsOut.push_back({
            {"id", tid},
            {"name", PickLoc(*it, "name", lang, tid)},
            {"name_ru", it->value("name_ru", tid)},
            {"name_en", it->value("name_en", tid)},
            {"is_antique", it->value("is_antique", false)},
            {"in_hero_pool", heroPool.empty() || heroPool.count(tid) > 0},
            {"total_cost", ex.total_cost},
            {"remaining_cost", ex.remaining_cost},
            {"progress_pct", pct},
            {"owned", ex.owned},
            {"direct_steps", ex.direct_steps},
            {"cdn_image", it->value("cdn_image", "")},
        });
        for (const auto& wid : ex.watch_ids) {
            auto& vec = watchMap[wid];
            if (std::find(vec.begin(), vec.end(), tid) == vec.end()) vec.push_back(tid);
        }
    }

    json wmJson = json::object();
    for (const auto& [k, v] : watchMap) wmJson[k] = v;
    return {{"targets", targetsOut}, {"watch_map", wmJson}};
}

json GameDatabase::BuildTreeNode(const std::string& itemId, std::map<std::string, int>& invCounter, int depth, Lang lang) const {
    const json* it = FindItem(itemId);
    if (!it) {
        return {{"id", itemId}, {"name", itemId}, {"name_ru", itemId}, {"name_en", itemId}, {"cost", 0}, {"total_cost", 0},
                {"recipe_cost", 0}, {"is_antique", false}, {"owned", false}, {"cdn_image", nullptr}, {"children", json::array()}};
    }
    bool owned = false;
    if (invCounter[itemId] > 0) {
        invCounter[itemId]--;
        owned = true;
    }
    json children = json::array();
    int recCost = 0;
    if (depth < 7 && it->contains("recipe") && (*it)["recipe"].is_object()) {
        auto remainingInventory = owned ? std::map<std::string, int>{} : invCounter;
        const auto& rec = (*it)["recipe"];
        recCost = rec.value("recipe_cost", 0);
        if (rec.contains("variants") && rec["variants"].is_array() && !rec["variants"].empty()) {
            // Pick variant with lowest remaining cost
            const json* bestVar = &rec["variants"][0];
            int bestRem = 1 << 30;
            for (const auto& v : rec["variants"]) {
                auto trial = remainingInventory;
                int rem = recCost;
                for (const auto& cid : v) rem += ExpandNeeded(cid.get<std::string>(), trial, depth + 1, lang).remaining_cost;
                if (rem < bestRem) { bestRem = rem; bestVar = &v; }
            }
            for (const auto& cid : *bestVar) {
                children.push_back(BuildTreeNode(cid.get<std::string>(), remainingInventory, depth + 1, lang));
            }
            if (!owned) invCounter.swap(remainingInventory);
        }
    }
    return {
        {"id", itemId},
        {"name", PickLoc(*it, "name", lang, itemId)},
        {"name_ru", it->value("name_ru", itemId)},
        {"name_en", it->value("name_en", itemId)},
        {"cost", it->value("cost", 0)},
        {"total_cost", it->value("total_cost", 0)},
        {"recipe_cost", recCost},
        {"is_antique", it->value("is_antique", false)},
        {"owned", owned},
        {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        {"children", children},
    };
}

json GameDatabase::GetItemTree(const std::string& itemId,
                               const std::vector<std::string>& inventory,
                               const std::string& heroId,
                               Lang lang) const {
    const json* it = FindItem(itemId);
    if (!it) return nullptr;

    std::map<std::string, int> invCopy;
    for (const auto& x : inventory) invCopy[x]++;
    auto plan = ComputeWishlistPlan({itemId}, inventory, heroId, lang);
    json tinfo = (!plan["targets"].empty()) ? plan["targets"][0] : json::object();

    json buildsInto = json::array();
    if (it->contains("builds_into") && (*it)["builds_into"].is_array()) {
        for (const auto& pidVal : (*it)["builds_into"]) {
            std::string pid = pidVal.get<std::string>();
            if (trash_items.count(pid)) continue;
            if (auto* p = FindItem(pid)) {
                buildsInto.push_back({
                    {"id", pid},
                    {"name", PickLoc(*p, "name", lang, pid)},
                    {"name_ru", p->value("name_ru", pid)},
                    {"is_antique", p->value("is_antique", false)},
                    {"total_cost", p->value("total_cost", 0)},
                    {"cdn_image", p->contains("cdn_image") ? (*p)["cdn_image"] : json(nullptr)},
                });
            }
        }
    }

    return {
        {"id", itemId},
        {"name", PickLoc(*it, "name", lang, itemId)},
        {"name_ru", it->value("name_ru", itemId)},
        {"name_en", it->value("name_en", itemId)},
        {"total_cost", it->value("total_cost", 0)},
        {"is_antique", it->value("is_antique", false)},
        {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        {"stats", PickLocArray(*it, "stats", lang)},
        {"description", PickLoc(*it, "description", lang, "")},
        {"description_ru", it->value("description_ru", "")},
        {"description_en", it->value("description_en", "")},
        {"is_composite", it->contains("recipe") && (*it)["recipe"].is_object()},
        {"owned", tinfo.value("owned", false)},
        {"progress_pct", tinfo.value("progress_pct", 0)},
        {"remaining_cost", tinfo.value("remaining_cost", it->value("total_cost", 0))},
        {"builds_into", buildsInto},
        {"tree", BuildTreeNode(itemId, invCopy, 0, lang)},
    };
}

json GameDatabase::GetStrategiesForHero(const std::string& heroId, Lang lang) const {
    const json* hero = FindHero(heroId);
    if (!hero) return json::array();
    std::unordered_set<std::string> poolAnt, poolIt, poolSouv;
    for (const auto& x : hero->value("pool_antiques", json::array())) poolAnt.insert(x.get<std::string>());
    for (const auto& x : hero->value("pool_items", json::array())) poolIt.insert(x.get<std::string>());
    for (const auto& x : hero->value("pool_souvenirs", json::array())) poolSouv.insert(x.get<std::string>());
    for (const auto& x : hero->value("pool_flex_souvenirs", json::array())) poolSouv.insert(x.get<std::string>());

    json out = json::array();
    // 1. Hero-specific shop targets, in priority order.
    if (rules.contains("curated_pve_cores") && rules["curated_pve_cores"].contains(heroId)) {
        json wish = json::array();
        json recAnt = json::array(), recIt = json::array();
        for (const auto& x : rules["curated_pve_cores"][heroId]) {
            std::string iid = x.get<std::string>();
            if (trash_items.count(iid)) continue;
            if (!poolAnt.count(iid) && !poolIt.count(iid)) continue;
            wish.push_back(iid);
            if (auto* it = FindItem(iid); it && it->value("is_antique", false)) recAnt.push_back(iid);
            else recIt.push_back(iid);
        }
        json recSouvs = json::array();
        if (rules.contains("hero_s_tier_souvenirs") && rules["hero_s_tier_souvenirs"].contains(heroId)) {
            for (const auto& s : rules["hero_s_tier_souvenirs"][heroId]) recSouvs.push_back(s);
        }
        std::string coreName = Tr(lang, "★ Сборка героя · 12 декабря", "★ Hero build · Dec 12",
                                  "★ 英雄出装 · 12月12日", "★ 英雄出裝 · 12月12日");
        std::string coreSum = Tr(lang,
            "Шесть целей из лавки героя по статистике победных забегов. Порядок покупок зависит от примочек, сувениров и золота.",
            "Six hero shop targets based on winning runs. Augments, souvenirs and gold determine what to buy next.",
            "根据通关记录选择英雄商店的六件目标装备。根据强化、纪念品和金币调整购买顺序。",
            "根據通關紀錄選擇英雄商店的六件目標裝備。根據強化、紀念品和金幣調整購買順序。");
        json corePrio = json::array({
            Tr(lang, "Оставь запас на выживание", "Keep enough gold for survival", "留足生存装备预算", "留足生存裝備預算"),
            Tr(lang, "Сравни примочки на компонентах", "Compare component augments", "比较配件强化", "比較配件強化"),
            Tr(lang, "Проверь связки сувениров", "Check souvenir combos", "查看纪念品搭配", "查看紀念品搭配"),
        });
        out.push_back({
            {"id", "pve_meta_core"},
            {"name", coreName},
            {"name_ru", coreName},
            {"summary", coreSum},
            {"summary_ru", coreSum},
            {"priorities", corePrio},
            {"recommended_wishlist", wish},
            {"recommended_antiques", recAnt},
            {"recommended_items", recIt},
            {"recommended_souvenirs", recSouvs},
        });
    }

    // 2. Archetypes filtered to hero pool
    if (rules.contains("archetypes") && rules["archetypes"].is_array()) {
        for (const auto& arch : rules["archetypes"]) {
            json ants = json::array(), its = json::array(), wish = json::array();
            for (const auto& x : arch.value("antiques", json::array())) {
                std::string iid = x.get<std::string>();
                if (poolAnt.count(iid) && !trash_items.count(iid)) {
                    ants.push_back(iid);
                    if (wish.size() < 6) wish.push_back(iid);
                }
            }
            for (const auto& x : arch.value("items", json::array())) {
                std::string iid = x.get<std::string>();
                if (poolIt.count(iid) && !trash_items.count(iid)) {
                    its.push_back(iid);
                    if (wish.size() < 6) wish.push_back(iid);
                }
            }
            if (wish.size() < 2) continue;
            std::string aname = PickLoc(arch, "name", lang, arch.value("id", ""));
            std::string asum = PickLoc(arch, "summary", lang, "");
            json aprio = PickRuleArray(arch, "priorities", lang);
            out.push_back({
                {"id", arch.value("id", "")},
                {"name", aname},
                {"name_ru", aname},
                {"summary", asum},
                {"summary_ru", asum},
                {"priorities", aprio},
                {"recommended_wishlist", wish},
                {"recommended_antiques", ants},
                {"recommended_items", its},
                {"recommended_souvenirs", json::array()},
            });
        }
    }
    return out;
}

json GameDatabase::BuildHeroDetailJson(const std::string& heroId, Lang lang) const {
    const json* hero = FindHero(heroId);
    if (!hero) return nullptr;

    auto packItem = [&](const std::string& iid) -> json {
        const json* it = FindItem(iid);
        if (!it) return nullptr;
        json recComps = json::array();
        int recCost = 0;
        if (it->contains("recipe") && (*it)["recipe"].is_object()) {
            recCost = (*it)["recipe"].value("recipe_cost", 0);
            if ((*it)["recipe"].contains("variants") && !(*it)["recipe"]["variants"].empty()) {
                for (const auto& cidVal : (*it)["recipe"]["variants"][0]) {
                    std::string cid = cidVal.get<std::string>();
                    const json* co = FindItem(cid);
                    recComps.push_back({
                        {"id", cid},
                        {"name", co ? PickLoc(*co, "name", lang, cid) : cid},
                        {"name_ru", co ? co->value("name_ru", cid) : cid},
                        {"name_en", co ? co->value("name_en", cid) : cid},
                        {"cost", co ? co->value("total_cost", co->value("cost", 0)) : 0},
                    });
                }
            }
        }
        return {
            {"id", iid},
            {"name", PickLoc(*it, "name", lang, iid)},
            {"name_ru", it->value("name_ru", iid)},
            {"name_en", it->value("name_en", iid)},
            {"total_cost", it->value("total_cost", 0)},
            {"recipe_cost", recCost},
            {"recipe_components", recComps},
            {"is_antique", it->value("is_antique", false)},
            {"description", PickLoc(*it, "description", lang, "")},
            {"description_ru", it->value("description_ru", "")},
            {"description_en", it->value("description_en", "")},
            {"stats", PickLocArray(*it, "stats", lang)},
            {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        };
    };

    auto packSouv = [&](const std::string& sid) -> json {
        const json* s = FindSouvenir(sid);
        if (!s) return nullptr;
        json out = *s;
        out["name"] = PickLoc(*s, "name", lang, sid);
        out["description"] = PickLoc(*s, "description", lang, "");
        return out;
    };

    json ants = json::array(), its = json::array(), sp = json::array(), sf = json::array();
    for (const auto& x : hero->value("pool_antiques", json::array())) {
        auto p = packItem(x.get<std::string>());
        if (!p.is_null()) ants.push_back(std::move(p));
    }
    for (const auto& x : hero->value("pool_items", json::array())) {
        auto p = packItem(x.get<std::string>());
        if (!p.is_null()) its.push_back(std::move(p));
    }
    for (const auto& x : hero->value("pool_souvenirs", json::array())) {
        auto s = packSouv(x.get<std::string>());
        if (!s.is_null()) sp.push_back(std::move(s));
    }
    for (const auto& x : hero->value("pool_flex_souvenirs", json::array())) {
        auto s = packSouv(x.get<std::string>());
        if (!s.is_null()) sf.push_back(std::move(s));
    }
    json hCopy = *hero;
    hCopy["name"] = PickLoc(*hero, "name", lang, heroId);
    return {
        {"hero", std::move(hCopy)},
        {"antiques", ants},
        {"items", its},
        {"souvenirs_primary", sp},
        {"souvenirs_flex", sf},
        {"strategies", GetStrategiesForHero(heroId, lang)},
    };
}

json GameDatabase::BuildCatalogItems(const std::string& query, bool antiquesOnly, Lang lang) const {
    std::string ql = NormKey(query);
    struct Row { bool ant; int cost; std::string name; json obj; };
    std::vector<Row> rows;
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        const auto& v = it.value();
        bool isAnt = v.value("is_antique", false);
        if (antiquesOnly && !isAnt) continue;
        if (!ql.empty()) {
            std::string hay = NormKey(it.key() + " " + v.value("name_ru", "") + " " + v.value("name_en", "") + " " +
                                      v.value("name_zh_cn", "") + " " + v.value("name_zh_tw", ""));
            if (hay.find(ql) == std::string::npos) continue;
        }
        json bi = json::array();
        if (v.contains("builds_into") && v["builds_into"].is_array()) {
            for (size_t i = 0; i < v["builds_into"].size() && i < 5; i++)
                bi.push_back(ItemName(v["builds_into"][i].get<std::string>(), lang));
        }
        json allSt = PickLocArray(v, "stats", lang);
        json st = json::array();
        for (size_t i = 0; i < allSt.size() && i < 4; i++) st.push_back(allSt[i]);
        std::string locNm = PickLoc(v, "name", lang, it.key());
        std::string desc = TruncateUtf8(PickLoc(v, "description", lang, ""), 220);
        rows.push_back({isAnt, v.value("total_cost", 0), locNm, {
            {"id", it.key()},
            {"name", locNm},
            {"name_ru", v.value("name_ru", it.key())},
            {"name_en", v.value("name_en", it.key())},
            {"total_cost", v.value("total_cost", 0)},
            {"is_antique", isAnt},
            {"stats", st},
            {"description", desc},
            {"description_ru", desc},
            {"cdn_image", v.contains("cdn_image") ? v["cdn_image"] : json(nullptr)},
            {"builds_into", bi},
        }});
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.ant != b.ant) return a.ant > b.ant;
        if (a.cost != b.cost) return a.cost > b.cost;
        return a.name < b.name;
    });
    json out = json::array();
    for (size_t i = 0; i < rows.size() && i < 150; i++) out.push_back(std::move(rows[i].obj));
    return out;
}

// --- MetaProgressStore (Strange Exchange 64 Cogs — Hero & Build-Aware Engine) ---

namespace {

std::string NormalizeBuildType(const std::string& raw) {
    std::string s = ToLowerAscii(Trim(raw));
    if (s == "magic" || s == "physical" || s == "tank" || s == "support" || s == "hybrid" || s == "auto") return s;
    return "auto";
}

std::string BuildTypeLabel(const std::string& btype, Lang lang, bool withIcon = true) {
    if (btype == "magic")
        return withIcon ? Tr(lang, "🔮 Маг / Кастер", "🔮 Magic / Caster", "🔮 法师 / 技能", "🔮 法師 / 技能")
                        : Tr(lang, "Маг", "Magic", "法师", "法師");
    if (btype == "physical")
        return withIcon ? Tr(lang, "⚔️ Физ. ДПС", "⚔️ Physical DPS", "⚔️ 物理输出", "⚔️ 物理輸出")
                        : Tr(lang, "Физ", "Physical", "物理", "物理");
    if (btype == "tank")
        return withIcon ? Tr(lang, "🛡️ Танк / Фронт", "🛡️ Tank / Front", "🛡️ 坦克 / 前排", "🛡️ 坦克 / 前排")
                        : Tr(lang, "Танк", "Tank", "坦克", "坦克");
    if (btype == "support")
        return withIcon ? Tr(lang, "💚 Саппорт / Хил", "💚 Support / Heal", "💚 辅助 / 治疗", "💚 輔助 / 治療")
                        : Tr(lang, "Саппорт", "Support", "辅助", "輔助");
    if (btype == "hybrid")
        return withIcon ? Tr(lang, "⚡ Гибрид", "⚡ Hybrid", "⚡ 混合双修", "⚡ 混合雙修")
                        : Tr(lang, "Гибрид", "Hybrid", "混合", "混合");
    return withIcon ? Tr(lang, "★ Авто", "★ Auto", "★ 自动", "★ 自動")
                    : Tr(lang, "Авто", "Auto", "自动", "自動");
}

std::string BuildTypeShortLabel(const std::string& btype, Lang lang) {
    if (btype == "magic")    return Tr(lang, "🔮 Маг",     "🔮 Magic",   "🔮 法师", "🔮 法師");
    if (btype == "physical") return Tr(lang, "⚔️ Физ",     "⚔️ Phys",    "⚔️ 物理", "⚔️ 物理");
    if (btype == "tank")     return Tr(lang, "🛡️ Танк",    "🛡️ Tank",    "🛡️ 坦克", "🛡️ 坦克");
    if (btype == "support")  return Tr(lang, "💚 Саппорт", "💚 Support", "💚 辅助", "💚 輔助");
    if (btype == "hybrid")   return Tr(lang, "⚡ Гибрид",  "⚡ Hybrid",  "⚡ 混合", "⚡ 混合");
    return Tr(lang, "★ Авто", "★ Auto", "★ 自动", "★ 自動");
}

std::vector<std::string> BuildDynamicNodeOrder(const std::string& btype, bool tankUsesAttack, bool msScaling) {
    static const std::vector<std::string> kPower14     = {"primary_stat_1", "primary_stat_2", "all_stat_1", "starting_augment_1"};
    static const std::vector<std::string> kPower58     = {"primary_stat_3", "starting_augment_2", "all_stat_2", "starting_augment_3"};
    static const std::vector<std::string> kRes14       = {"health_per_level_1", "mana_per_level_1", "potion_recovery_1", "starting_life_1"};
    static const std::vector<std::string> kRes58       = {"potion_recovery_2", "mana_per_level_2", "health_per_level_2", "max_life_1"};
    static const std::vector<std::string> kSpells14    = {"cast_range_1", "spell_amp_1", "cast_range_2", "cooldown_1"};
    static const std::vector<std::string> kSpells56    = {"spell_amp_2", "aoe_bonus_1"};
    static const std::vector<std::string> kSpells78    = {"spell_amp_3", "spell_lifesteal_1"};
    static const std::vector<std::string> kAttack14    = {"attack_damage_1", "attack_speed_1", "attack_damage_2", "attack_range_1"};
    static const std::vector<std::string> kAttack58    = {"attack_speed_2", "attack_damage_3", "attack_speed_pct_1", "lifesteal_1"};
    static const std::vector<std::string> kSurv18      = {"magic_resistance_1", "movement_speed_1", "armor_1", "evasion_1",
                                                          "movement_speed_2", "magic_resistance_2", "movement_speed_3", "movement_speed_pct_1"};
    static const std::vector<std::string> kShop18      = {"starting_gold_1", "shop_reroll_cost_1", "starting_gold_2", "lto_slot_1",
                                                          "free_reroll_2", "starting_gold_3", "free_reroll_3", "shop_slot_1"};
    static const std::vector<std::string> kFortune18   = {"luck_1", "luck_2", "luck_3", "legendary_augment_chance_1",
                                                          "luck_4", "luck_5", "luck_6", "augment_frequency_1"};
    static const std::vector<std::string> kDiscounts18 = {"discount_amount_1", "augment_cost_1", "discount_amount_2", "life_cost_1",
                                                          "augment_cost_2", "discount_amount_3", "augment_cost_3", "discount_item_1"};

    std::vector<std::string> out;
    out.reserve(64);
    auto add = [&](const std::vector<std::string>& v) { out.insert(out.end(), v.begin(), v.end()); };

    if (btype == "physical") {
        add(kPower14);
        add(kRes14);
        add(kAttack14);
        add(kAttack58);
        add(kRes58);
        add(kShop18);
        add(kFortune18);
        add(kDiscounts18);
        add(kSurv18);
        add(kPower58);
        add(kSpells14);
        add(kSpells56);
        add(kSpells78);
    } else if (btype == "tank") {
        if (msScaling) {
            // Spirit Breaker: Survival MS (+12 flat & +5% MS) directly scales Greater Bash damage!
            add(kPower14);
            add(kRes14);
            add(kRes58);
            add(kSurv18);
            add(kAttack14);
            add(kAttack58);
            add(kShop18);
            add(kFortune18);
            add(kDiscounts18);
            add(kPower58);
            add(kSpells14);
            add(kSpells56);
            add(kSpells78);
        } else if (tankUsesAttack) {
            // Physical-sustain frontline (LC, Dawnbreaker, Mars, Ursa, Troll, Marci)
            add(kPower14);
            add(kRes14);
            add(kRes58);
            add(kAttack14);
            add(kAttack58);
            add(kSurv18);
            add(kShop18);
            add(kFortune18);
            add(kDiscounts18);
            add(kPower58);
            add(kSpells14);
            add(kSpells56);
            add(kSpells78);
        } else {
            // Spell-sustain frontline (Axe, Timbersaw, Dark Seer, Kunkka, Largo, Bex)
            add(kPower14);
            add(kRes14);
            add(kSpells14);
            add(kSpells56);
            add(kRes58);
            add(kSpells78);
            add(kSurv18);
            add(kShop18);
            add(kFortune18);
            add(kDiscounts18);
            add(kPower58);
            add(kAttack14);
            add(kAttack58);
        }
    } else if (btype == "support") {
        add(kPower14);
        add(kRes14);
        add(kSpells14);
        add(kRes58);
        add(kSpells56);
        add(kSpells78);
        add(kShop18);
        add(kSurv18);
        add(kFortune18);
        add(kDiscounts18);
        add(kPower58);
        add(kAttack14);
        add(kAttack58);
    } else if (btype == "hybrid") {
        add(kPower14);
        add(kRes14);
        add(kSpells14);
        add(kAttack14);
        add(kRes58);
        add(kSpells56);
        add(kSpells78);
        add(kShop18);
        add(kAttack58);
        add(kFortune18);
        add(kDiscounts18);
        add(kSurv18);
        add(kPower58);
    } else {
        // Default: magic / caster meta
        add(kPower14);
        add(kRes14);
        add(kSpells14);
        add(kSpells56);
        add(kRes58);
        add(kSpells78);
        add(kShop18);
        add(kFortune18);
        add(kDiscounts18);
        add(kSurv18);
        add(kPower58);
        add(kAttack14);
        add(kAttack58);
    }
    return out;
}

std::string DynamicBranchTag(const std::string& bid, const std::string& btype, bool tankUsesAttack, bool msScaling, Lang lang) {
    if (bid == "power") {
        return Tr(lang, "S+ до T4 (6 очк.)", "S+ to T4 (6 pts)", "S+ 先点至 T4（6点）", "S+ 先點至 T4（6點）");
    }
    if (bid == "resources") {
        if (btype == "tank")
            return Tr(lang, "S++ Кор (HP+жизни)", "S++ Core (HP+Lives)", "S++ 核心（血+命）", "S++ 核心（血+命）");
        if (btype == "support")
            return Tr(lang, "S+ Мана и жизни", "S+ Mana & Lives", "S+ 回蓝与生命", "S+ 回魔與生命");
        return Tr(lang, "S+ T4 & T8 жизни", "S+ T4 & T8 Lives", "S+ T4/T8 额外生命", "S+ T4/T8 額外生命");
    }
    if (bid == "spells") {
        if (btype == "physical" || (btype == "tank" && tankUsesAttack))
            return Tr(lang, "C · Не качай (респек)", "C · Skip (respec)", "C · 物理核跳过", "C · 物理核跳過");
        if (btype == "support")
            return Tr(lang, "S+ КДР и дальность", "S+ CDR & Cast Range", "S+ 冷却与施法距离", "S+ 冷卻與施法距離");
        if (btype == "hybrid")
            return Tr(lang, "S+ КДР/AoE/Вампир", "S+ CDR/AoE/Sustain", "S+ 冷却/范围/吸血", "S+ 冷卻/範圍/吸血");
        return Tr(lang, "S+ Кор (AoE/КДР/T8)", "S+ Core (AoE/CDR/T8)", "S+ 核心（范围/吸血）", "S+ 核心（範圍/吸血）");
    }
    if (bid == "attack") {
        if (btype == "physical" || (btype == "tank" && tankUsesAttack))
            return Tr(lang, "S+ Кор (AS/Вампир)", "S+ Core (AS/Lifesteal)", "S+ 核心（攻速/吸血）", "S+ 核心（攻速/吸血）");
        if (btype == "hybrid")
            return Tr(lang, "S Дальность/AS/T8", "S Range/AS/T8", "S 射程/攻速/吸血", "S 射程/攻速/吸血");
        return Tr(lang, "C · Не качай (респек)", "C · Skip (respec)", "C · 法系跳过", "C · 法系跳過");
    }
    if (bid == "survival") {
        if (btype == "tank" && msScaling)
            return Tr(lang, "S+ Урон Bash (MS!)", "S+ Bash Dmg (MS!)", "S+ 移速增伤（重击）", "S+ 移速增傷（重擊）");
        if (btype == "tank")
            return Tr(lang, "S Фронт (EHP + MS)", "S Tank (EHP + MS)", "S 坦克（双抗+移速）", "S 坦克（雙抗+移速）");
        if (btype == "support")
            return Tr(lang, "A Сейв и MS", "A Safety & MS", "A 保命与移速", "A 保命與移速");
        return Tr(lang, "Поздно · ради MS", "Late · for MS", "后期点移速", "後期點移速");
    }
    if (bid == "shop") {
        return Tr(lang, "S+ Лейт (4-й слот)", "S+ Late (4th slot)", "S+ 后期（第4栏位）", "S+ 後期（第4欄位）");
    }
    if (bid == "fortune") {
        return Tr(lang, "Ловушка рано → S+", "Early Trap → S+", "前期陷阱 → 后期 S+", "前期陷阱 → 後期 S+");
    }
    if (bid == "discounts") {
        return Tr(lang, "Только фулл в лейте", "Full branch late", "后期整条点满", "後期整條點滿");
    }
    return "";
}

std::string DynamicNodeTier(const std::string& nid, const std::string& brId, const std::string& baseTier,
                            const std::string& btype, bool tankUsesAttack, bool isRanged, bool msScaling) {
    bool useSpells = (btype == "magic" || btype == "support" || btype == "hybrid" || (btype == "tank" && !tankUsesAttack));
    bool useAttack = (btype == "physical" || btype == "hybrid" || (btype == "tank" && tankUsesAttack));

    if (brId == "attack") {
        if (!useAttack) return "C";
        if (nid == "lifesteal_1") return "S+";
        if (nid == "attack_range_1") return isRanged ? "S+" : "A";
        if (nid == "attack_speed_pct_1" || nid == "attack_speed_2") return "S";
        return "A";
    }
    if (brId == "spells") {
        if (!useSpells) return "C";
        if (nid == "cooldown_1" || nid == "spell_lifesteal_1") return "S+";
        if (nid == "aoe_bonus_1") return (btype == "support") ? "S" : "S+";
        return "A";
    }
    if (brId == "resources") {
        if (nid == "starting_life_1" || nid == "max_life_1" || nid == "health_per_level_1") return "S+";
        if (btype == "tank" && (nid == "health_per_level_2" || nid == "potion_recovery_1" || nid == "potion_recovery_2")) return "S+";
        if (btype == "support" && (nid == "mana_per_level_1" || nid == "mana_per_level_2")) return "S+";
        return baseTier;
    }
    if (brId == "survival") {
        if (btype == "tank") {
            if (msScaling && (nid == "movement_speed_pct_1" || nid == "movement_speed_3" || nid == "movement_speed_2" || nid == "movement_speed_1"))
                return "S+";
            if (nid == "movement_speed_pct_1" || nid == "armor_1" || nid == "evasion_1" || nid == "magic_resistance_2")
                return "S";
            return "A";
        }
        if (btype == "support") {
            if (nid == "movement_speed_pct_1" || nid == "movement_speed_3") return "S";
            if (nid == "movement_speed_1" || nid == "movement_speed_2") return "A";
            return "B";
        }
        return baseTier;
    }
    return baseTier;
}

}  // namespace

void MetaProgressStore::Load() {
    std::lock_guard<std::mutex> lk(mu_);
    unlocked_.clear();
    selected_hero_id_.clear();
    selected_build_type_ = "auto";
    std::string raw;
    if (ReadFileString(MetaProgressPath(), raw)) {
        try {
            auto j = json::parse(raw);
            if (j.contains("unlocked_nodes") && j["unlocked_nodes"].is_array()) {
                for (const auto& x : j["unlocked_nodes"]) {
                    if (x.is_string()) unlocked_.insert(x.get<std::string>());
                }
            }
            if (j.contains("selected_hero_id") && j["selected_hero_id"].is_string()) {
                selected_hero_id_ = j["selected_hero_id"].get<std::string>();
            }
            if (j.contains("selected_build_type") && j["selected_build_type"].is_string()) {
                selected_build_type_ = NormalizeBuildType(j["selected_build_type"].get<std::string>());
            }
        } catch (...) {}
    }
}

void MetaProgressStore::SaveLocked() const {
    json j = {
        {"unlocked_nodes", std::vector<std::string>(unlocked_.begin(), unlocked_.end())},
        {"selected_hero_id", selected_hero_id_},
        {"selected_build_type", selected_build_type_},
    };
    if (!WriteFileString(MetaProgressPath(), j.dump(2))) throw std::runtime_error("Could not save unlock progress");
}

std::vector<std::string> MetaProgressStore::GetUnlocked() const {
    std::lock_guard<std::mutex> lk(mu_);
    return {unlocked_.begin(), unlocked_.end()};
}

std::string MetaProgressStore::GetSelectedHero() const {
    std::lock_guard<std::mutex> lk(mu_);
    return selected_hero_id_;
}

std::string MetaProgressStore::GetSelectedBuildType() const {
    std::lock_guard<std::mutex> lk(mu_);
    return selected_build_type_;
}

void MetaProgressStore::SetProfile(const std::string& heroId, const std::string& buildType, const GameDatabase& db) {
    std::string cleanHero = Trim(heroId);
    if (!cleanHero.empty() && !db.FindHero(cleanHero)) cleanHero.clear();
    std::string cleanBuild = NormalizeBuildType(buildType);
    std::lock_guard<std::mutex> lk(mu_);
    selected_hero_id_.swap(cleanHero);
    selected_build_type_.swap(cleanBuild);
    try {
        SaveLocked();
    } catch (...) {
        selected_hero_id_.swap(cleanHero);
        selected_build_type_.swap(cleanBuild);
        throw;
    }
}

std::vector<std::string> MetaProgressStore::SetUnlocked(const std::vector<std::string>& nodeIds, const GameDatabase& db, const std::set<std::string>* expected) {
    const auto& b = db.Blessings();
    const json nodes = b.contains("nodes") && b["nodes"].is_object() ? b["nodes"] : json::object();

    std::set<std::string> norm;
    for (const auto& nid : nodeIds) {
        if (!nodes.contains(nid)) continue;
        std::string cur = nid;
        for (int guard = 0; !cur.empty() && nodes.contains(cur) && guard < 12; guard++) {
            norm.insert(cur);
            const auto& pr = nodes[cur]["prereq"];
            cur = pr.is_string() ? pr.get<std::string>() : "";
        }
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (expected && *expected != unlocked_) throw StateConflict("Unlock progress was changed on another device");
    unlocked_.swap(norm);
    try {
        SaveLocked();
    } catch (...) {
        unlocked_.swap(norm);
        throw;
    }
    return {unlocked_.begin(), unlocked_.end()};
}

void MetaProgressStore::ChangeNode(const std::string& id, bool enabled, const GameDatabase& db) {
    if (!db.Blessings().is_object() || !db.Blessings().contains("nodes") || !db.Blessings()["nodes"].is_object())
        throw std::invalid_argument("Blessings database not loaded");
    const auto& nodes = db.Blessings().at("nodes");
    if (!nodes.contains(id)) throw std::invalid_argument("Unknown node");
    const auto& node = nodes.at(id);
    std::lock_guard lock(mu_);
    auto old = unlocked_;
    for (const auto& entry : nodes.items()) {
        const auto& value = entry.value();
        if (value.at("branch") != node.at("branch")) continue;
        if (enabled && value.at("tier") <= node.at("tier")) unlocked_.insert(entry.key());
        if (!enabled && value.at("tier") >= node.at("tier")) unlocked_.erase(entry.key());
    }
    try {
        SaveLocked();
    } catch (...) {
        unlocked_.swap(old);
        throw;
    }
}

json MetaProgressStore::BuildMetaTreePayload(const GameDatabase& db, Lang lang, const std::string& liveHeroId) const {
    const auto& b = db.Blessings();
    const json rawBranches = b.contains("branches") && b["branches"].is_array() ? b["branches"] : json::array();
    const json rawNodes = b.contains("nodes") && b["nodes"].is_object() ? b["nodes"] : json::object();
    const json nodeAdvice = db.rules.value("meta_node_advice", json::object());
    const json heroTreeBuilds = db.rules.value("meta_hero_tree_builds", json::object());

    std::set<std::string> unlocked;
    std::string selHero;
    std::string selBuild;
    {
        std::lock_guard<std::mutex> lk(mu_);
        unlocked = unlocked_;
        selHero = selected_hero_id_;
        selBuild = selected_build_type_;
    }

    // Resolve effective Hero & Build Type
    std::string effHero;
    std::string heroSource = "none";
    if (!selHero.empty() && db.FindHero(selHero)) {
        effHero = selHero;
        heroSource = "manual";
    } else if (!liveHeroId.empty() && db.FindHero(liveHeroId)) {
        effHero = liveHeroId;
        heroSource = "live";
    }
    std::string effHeroName = !effHero.empty() ? db.HeroName(effHero, lang) : "";

    std::string recBuild = "magic";
    std::string heroCombatBranch = "spells";
    bool isRanged = true;
    bool msScaling = false;
    json altBuilds = json::array({"magic", "physical", "tank", "support", "hybrid"});
    std::string heroTreeNote;
    if (!effHero.empty() && heroTreeBuilds.contains(effHero) && heroTreeBuilds[effHero].is_object()) {
        const auto& hc = heroTreeBuilds[effHero];
        recBuild = NormalizeBuildType(hc.value("default_build", "magic"));
        if (recBuild == "auto") recBuild = "magic";
        heroCombatBranch = hc.value("combat_branch", "spells");
        isRanged = hc.value("ranged", true);
        msScaling = hc.value("ms_scaling", false);
        if (hc.contains("alt_builds") && hc["alt_builds"].is_array()) altBuilds = hc["alt_builds"];
        heroTreeNote = PickLoc(hc, "note", lang, "");
    }

    std::string effBuild = (selBuild == "auto") ? recBuild : selBuild;
    bool tankUsesAttack = (heroCombatBranch == "attack");
    bool useSpells = (effBuild == "magic" || effBuild == "support" || effBuild == "hybrid" || (effBuild == "tank" && !tankUsesAttack));
    bool useAttack = (effBuild == "physical" || effBuild == "hybrid" || (effBuild == "tank" && tankUsesAttack));

    // Build dynamic 64-node rank map for this Hero + Build Type
    auto dynOrder = BuildDynamicNodeOrder(effBuild, tankUsesAttack, msScaling);
    std::unordered_map<std::string, int> dynRank;
    for (size_t i = 0; i < dynOrder.size(); i++) dynRank[dynOrder[i]] = (int)(i + 1);

    int pointsTotal = 0, pointsSpent = 0;
    int trapPoints = 0, attackPoints = 0, spellsPoints = 0;
    for (auto it = rawNodes.begin(); it != rawNodes.end(); ++it) {
        int c = it.value().value("cost", 1);
        pointsTotal += c;
        if (unlocked.count(it.key())) {
            pointsSpent += c;
            std::string brId = it.value().value("branch", "");
            if (brId == "attack") attackPoints += c;
            if (brId == "spells") spellsPoints += c;
            if (brId == "discounts" || brId == "fortune" || (brId == "survival" && effBuild != "tank"))
                trapPoints += c;
        }
    }
    if (pointsTotal == 0) pointsTotal = 146;
    int nextCog = CogsForNextPoint(pointsSpent);
    std::string sTrap = std::to_string(trapPoints);
    std::string sSpent = std::to_string(pointsSpent);
    std::string sTot = std::to_string(pointsTotal);
    std::string sNext = std::to_string(nextCog);
    std::string buildTag = BuildTypeLabel(effBuild, lang, false);
    std::string ctxSubject = effHeroName.empty() ? buildTag : (effHeroName + " · " + buildTag);

    // Smart context-aware Respec Tip (checks wrong combat branch FIRST, then early traps!)
    std::string respecTip;
    if (pointsSpent < 90 && useSpells && !useAttack && attackPoints >= 3 &&
        (!unlocked.count("spell_lifesteal_1") || !unlocked.count("max_life_1"))) {
        std::string sAtk = std::to_string(attackPoints);
        if (lang == Lang::Ru) {
            respecTip = "♻️ Респек под " + ctxSubject + ": у тебя " + sAtk +
                        " очк. в «Атаке» — нажми бесплатный «СБРОС» в Dota 2 и перекинь их в «Заклинания» (КДР/AoE/маг-вампиризм) и «Ресурсы» (+8–9% WR)!";
        } else if (lang == Lang::ZhCn) {
            respecTip = "♻️ 洗点建议（" + ctxSubject + "）：你在「进攻」分支投入了 " + sAtk +
                        " 点——请在 Dota 2 中免费重置并全部转投「技能」（冷却/范围/技能吸血）与「相关资源」（+8–9% 胜率）！";
        } else if (lang == Lang::ZhTw) {
            respecTip = "♻️ 洗點建議（" + ctxSubject + "）：你在「攻擊」分支投入了 " + sAtk +
                        " 點——請在 Dota 2 中免費重設並全數轉投「技能」（冷卻/範圍/技能吸血）與「相關資源」（+8–9% 勝率）！";
        } else {
            respecTip = "♻️ Respec Tip for " + ctxSubject + ": you have " + sAtk +
                        " pts in Attack — hit free RESET in Dota 2 and move them into Spells (CDR/AoE/Spell Lifesteal) & Resources (+8–9% WR)!";
        }
    } else if (pointsSpent < 90 && useAttack && !useSpells && spellsPoints >= 3 &&
               (!unlocked.count("lifesteal_1") || !unlocked.count("max_life_1"))) {
        std::string sSpl = std::to_string(spellsPoints);
        if (lang == Lang::Ru) {
            respecTip = "♻️ Респек под " + ctxSubject + ": у тебя " + sSpl +
                        " очк. в «Заклинаниях» — нажми бесплатный «СБРОС» в Dota 2 и перекинь их в «Атаку» (дальность/AS/8% вампиризма) и «Ресурсы»!";
        } else if (lang == Lang::ZhCn) {
            respecTip = "♻️ 洗点建议（" + ctxSubject + "）：你在「技能」分支投入了 " + sSpl +
                        " 点——请在 Dota 2 中免费重置并改投「进攻」（射程/攻速/8% 吸血）与「相关资源」！";
        } else if (lang == Lang::ZhTw) {
            respecTip = "♻️ 洗點建議（" + ctxSubject + "）：你在「技能」分支投入了 " + sSpl +
                        " 點——請在 Dota 2 中免費重設並改投「攻擊」（射程/攻速/8% 吸血）與「相關資源」！";
        } else {
            respecTip = "♻️ Respec Tip for " + ctxSubject + ": you have " + sSpl +
                        " pts in Spells — hit free RESET in Dota 2 and move them into Attack (Range/AS/8% Lifesteal) & Resources!";
        }
    } else if (pointsSpent >= 8 && pointsSpent < 45 && trapPoints >= 6 &&
               (!unlocked.count("starting_augment_1") || !unlocked.count("starting_life_1"))) {
        std::string combatLbl = useAttack && !useSpells
                                    ? Tr(lang, "Атаку", "Attack", "进攻", "攻擊")
                                    : Tr(lang, "Заклинания", "Spells", "技能", "技能");
        if (lang == Lang::Ru) {
            respecTip = "♻️ Совет по респеку (" + ctxSubject + "): вложено " + sTrap +
                        " очк. в ранние ловушки (Скидки/Везение" + std::string(effBuild == "tank" ? "" : "/Выживание") +
                        ") при " + sSpent + " очк. Сделай бесплатный «СБРОС» и перекинь в Мощь T4 + Ресурсы T4 + " + combatLbl + "!";
        } else if (lang == Lang::ZhCn) {
            respecTip = "♻️ 洗点建议（" + ctxSubject + "）：总计 " + sSpent + " 点中有 " + sTrap +
                        " 点在前期陷阱分支（折扣/运气" + std::string(effBuild == "tank" ? "" : "/生存") +
                        "）。免费重置并改点强化 T4 + 相关资源 T4 + " + combatLbl + "！";
        } else if (lang == Lang::ZhTw) {
            respecTip = "♻️ 洗點建議（" + ctxSubject + "）：總計 " + sSpent + " 點中有 " + sTrap +
                        " 點在前期陷阱分支（折扣/運氣" + std::string(effBuild == "tank" ? "" : "/生存") +
                        "）。免費重設並改點強化 T4 + 相關資源 T4 + " + combatLbl + "！";
        } else {
            respecTip = "♻️ Respec Tip (" + ctxSubject + "): " + sTrap +
                        " pts are in early trap branches (Discounts/Fortune" + std::string(effBuild == "tank" ? "" : "/Survival") +
                        ") out of " + sSpent + " pts. Hit free RESET and move them into Power T4 + Resources T4 + " + combatLbl + "!";
        }
    } else if (pointsSpent >= 16 && pointsSpent < 45 && trapPoints >= 10) {
        if (lang == Lang::Ru) {
            respecTip = "♻️ Совет по респеку (" + ctxSubject + "): до 45 очк. Скидки/Везение проигрывают по винрейту — перекинь эти " +
                        sTrap + " очк. в Ресурсы T8 (+2 жизни) и T8 вампиризм своей ветки!";
        } else if (lang == Lang::ZhCn) {
            respecTip = "♻️ 洗点建议（" + ctxSubject + "）：45 点前折扣/运气胜率偏低——把这 " +
                        sTrap + " 点转投相关资源 T8（+2 生命）与核心输出线 T8 吸血！";
        } else if (lang == Lang::ZhTw) {
            respecTip = "♻️ 洗點建議（" + ctxSubject + "）：45 點前折扣/運氣勝率偏低——把這 " +
                        sTrap + " 點轉投相關資源 T8（+2 生命）與核心輸出線 T8 吸血！";
        } else {
            respecTip = "♻️ Respec Tip (" + ctxSubject + "): below 45 pts, Discounts/Fortune underperform — move those " +
                        sTrap + " pts into Resources T8 (+2 lives) and your T8 lifesteal keystone!";
        }
    }

    json branchesOut = json::array();
    for (const auto& br : rawBranches) {
        json bo = br;
        std::string bid = br.value("id", "");
        bo["name"] = PickLoc(br, "name", lang, bid);
        bo["rank_tag"] = DynamicBranchTag(bid, effBuild, tankUsesAttack, msScaling, lang);
        branchesOut.push_back(std::move(bo));
    }

    json nodesOut = json::object();
    struct BuyCand { int rank; int cost; int tier; json obj; };
    std::vector<BuyCand> buyable;

    for (auto it = rawNodes.begin(); it != rawNodes.end(); ++it) {
        const std::string& nid = it.key();
        json n = it.value();
        std::string brId = n.value("branch", "");
        std::string locName = PickLoc(n, "name", lang, nid);
        std::string locDesc = PickLoc(n, "description", lang, "");
        std::string locBranch = PickLoc(n, "branch", lang, brId);
        std::string baseTier = "B";
        std::string reason = locDesc;
        if (nodeAdvice.contains(nid)) {
            baseTier = nodeAdvice[nid].value("tier", "B");
            reason = PickLoc(nodeAdvice[nid], "reason", lang, locDesc);
        }
        std::string pTier = DynamicNodeTier(nid, brId, baseTier, effBuild, tankUsesAttack, isRanged, msScaling);

        // Contextual reason overrides when a hero/build makes a node dramatically better or irrelevant
        if (brId == "survival" && effBuild == "tank" && msScaling &&
            (nid == "movement_speed_1" || nid == "movement_speed_2" || nid == "movement_speed_3" || nid == "movement_speed_pct_1")) {
            reason = Tr(lang,
                        "⚡ Уникально для Spirit Breaker: скорость бега НАПРЯМУЮ увеличивает урон Greater Bash!",
                        "⚡ Spirit Breaker synergy: Movement Speed DIRECTLY increases Greater Bash damage!",
                        "⚡ 裂魂人专属联动：移速直接提升巨力重击伤害！",
                        "⚡ 裂魂人專屬聯動：移速直接提升巨力重擊傷害！");
        } else if (brId == "survival" && effBuild == "tank" && (nid == "armor_1" || nid == "evasion_1" || nid == "magic_resistance_1" || nid == "magic_resistance_2")) {
            reason = Tr(lang,
                        "Для Танка EHP-статы (броня/магрез/уклонение) умножают большой запас HP и ведут к MS T8.",
                        "For Tanks, EHP stats (armor/MR/evasion) multiply your high HP pool and lead to T8 MS.",
                        "对坦克而言双抗与闪避直接放大高血量有效坦度，同时通往 T8 移速。",
                        "對坦克而言雙抗與閃避直接放大高血量有效坦度，同時通往 T8 移速。");
        } else if (nid == "attack_range_1" && useAttack && !isRanged) {
            reason = Tr(lang,
                        "Для мили-героев даёт лишь +40 дальности, но открывает быстрый проход к 8% вампиризму T8.",
                        "Grants only +40 range on melee heroes, but unlocks the path to 8% Lifesteal at T8.",
                        "近战英雄仅加 40 攻击距离，但作为通往 T8 8% 吸血的必经节点。",
                        "近戰英雄僅加 40 攻擊距離，但作為通往 T8 8% 吸血的必經節點。");
        } else if (brId == "attack" && !useAttack) {
            if (lang == Lang::Ru) reason = "Для выбранной сборки («" + buildTag + "») ветка Атаки не нужна — закрывай в самом конце.";
            else if (lang == Lang::ZhCn) reason = "当前「" + buildTag + "」流派不需要进攻分支——留到最后再补。";
            else if (lang == Lang::ZhTw) reason = "目前「" + buildTag + "」流派不需要攻擊分支——留到最後再補。";
            else reason = "Attack branch isn't needed for " + buildTag + " — save for the very end.";
        } else if (brId == "spells" && !useSpells) {
            if (lang == Lang::Ru) reason = "Для выбранной сборки («" + buildTag + "») ветка Заклинаний не приоритетна — закрывай последней.";
            else if (lang == Lang::ZhCn) reason = "当前「" + buildTag + "」流派不需要技能分支——留到最后再补。";
            else if (lang == Lang::ZhTw) reason = "目前「" + buildTag + "」流派不需要技能分支——留到最後再補。";
            else reason = "Spells branch isn't a priority for " + buildTag + " — finish it last.";
        }

        int rank = 999;
        if (auto rit = dynRank.find(nid); rit != dynRank.end()) rank = rit->second;
        else if (auto rit2 = db.meta_node_rank.find(nid); rit2 != db.meta_node_rank.end()) rank = rit2->second;

        bool isUnl = unlocked.count(nid) > 0;
        std::string prereq = (n.contains("prereq") && n["prereq"].is_string()) ? n["prereq"].get<std::string>() : "";
        bool isBuy = (!isUnl) && (prereq.empty() || unlocked.count(prereq) > 0);

        n["node_id"] = nid;
        n["name"] = locName;
        n["description"] = locDesc;
        n["branch_name"] = locBranch;
        n["priority_tier"] = pTier;
        n["priority_rank"] = rank;
        n["reason"] = reason;
        n["reason_ru"] = reason;
        n["unlocked"] = isUnl;
        n["buyable"] = isBuy;
        nodesOut[nid] = n;

        if (isBuy) buyable.push_back({rank, n.value("cost", 1), n.value("tier", 1), n});
    }

    std::sort(buyable.begin(), buyable.end(), [](const BuyCand& a, const BuyCand& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        if (a.cost != b.cost) return a.cost < b.cost;
        return a.tier < b.tier;
    });
    json nextRecs = json::array();
    for (size_t i = 0; i < buyable.size() && i < 3; i++) nextRecs.push_back(buyable[i].obj);

    // Dynamic Phase Summary tailored to active Hero + Build Type!
    std::string phase;
    if (pointsSpent >= pointsTotal) {
        phase = Tr(lang,
                   "🏆 Все 64 узла (146/146 очков) полностью открыты! Дерево Странного обмена закрыто на максимум.",
                   "🏆 All 64 nodes (146/146 pts) unlocked! The Strange Exchange tree is completely maxed.",
                   "🏆 全部 64 个节点（146/146 点）已满级！奇特交换天赋树已全部点满。",
                   "🏆 全部 64 個節點（146/146 點）已滿級！奇異交換天賦樹已全部點滿。");
    } else if (pointsSpent < 12) {
        if (lang == Lang::Ru)
            phase = "Этап 1 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: универсальный старт — раш «Мощь» T4 (+4.5% WR, стартовая примочка) и «Ресурсы» T4 (+1 жизнь = 600g). Избегай Везения и Скидок!";
        else if (lang == Lang::ZhCn)
            phase = "阶段 1 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：通用最强开局——速点「强化」T4（免费强化 +4.5% 胜率）和「相关资源」T4（+1 生命 = 600 金）。切勿点运气和折扣！";
        else if (lang == Lang::ZhTw)
            phase = "階段 1 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：通用最強開局——速點「強化」T4（免費強化 +4.5% 勝率）與「相關資源」T4（+1 生命 = 600 金）。切勿點運氣與折扣！";
        else
            phase = "Phase 1 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: universal opening — rush Power T4 (free augment, +4.5% WR) and Resources T4 (+1 life = 600g). Avoid Fortune & Discounts!";
    } else if (pointsSpent < 25) {
        if (effBuild == "physical") {
            if (lang == Lang::Ru)
                phase = "Этап 2 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: качай «Атаку» до T4 (" + std::string(isRanged ? "+80 дальности, +4% WR" : "путь к вампиризму T8") + ") и далее к 8% вампиризма T8! Очки из Заклинаний перекидывай бесплатным респеком.";
            else if (lang == Lang::ZhCn)
                phase = "阶段 2 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：主冲「进攻」至 T4（" + std::string(isRanged ? "+80 射程，+4% 胜率" : "直通 T8 吸血") + "）并奔向 T8 8% 物理吸血！技能线点数可免费洗掉。";
            else if (lang == Lang::ZhTw)
                phase = "階段 2 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：主衝「攻擊」至 T4（" + std::string(isRanged ? "+80 射程，+4% 勝率" : "直通 T8 吸血") + "）並直奔 T8 8% 物理吸血！技能線點數可免費洗掉。";
            else
                phase = "Phase 2 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: push Attack to T4 (" + std::string(isRanged ? "+80 range, +4% WR" : "bridge to T8 lifesteal") + ") and straight toward 8% Lifesteal at T8! Free-respec any Spells points.";
        } else if (effBuild == "tank") {
            std::string tankPathRu = msScaling ? "«Ресурсы» T8 (+2 жизни, HP) и «Выживание» (MS бустит урон Bash!)"
                                               : (tankUsesAttack ? "«Ресурсы» T8 (+9 HP/ур., +2 жизни) и «Атаку» до 8% вампиризма T8"
                                                                 : "«Заклинания» до T6 (+50 AoE, −5% КДР) и «Ресурсы» T8 (+2 жизни)");
            std::string tankPathEn = msScaling ? "Resources T8 (+2 lives, HP) and Survival (MS boosts Bash damage!)"
                                               : (tankUsesAttack ? "Resources T8 (+9 HP/lvl, +2 lives) and Attack toward 8% Lifesteal T8"
                                                                 : "Spells to T6 (+50 AoE, -5% CDR) and Resources T8 (+2 lives)");
            std::string tankPathCn = msScaling ? "「相关资源」T8（+2 生命/血量）与「生存」（移速直接加巨力重击伤害！）"
                                               : (tankUsesAttack ? "「相关资源」T8（+9 血/级与 +2 命）和「进攻」T8 8% 物理吸血"
                                                                 : "「技能」T6（+50 范围/-5% 冷却）和「相关资源」T8（+2 生命）");
            std::string tankPathTw = msScaling ? "「相關資源」T8（+2 生命/血量）與「生存」（移速直接加巨力重擊傷害！）"
                                               : (tankUsesAttack ? "「相關資源」T8（+9 血/級與 +2 命）和「攻擊」T8 8% 物理吸血"
                                                                 : "「技能」T6（+50 範圍/-5% 冷卻）和「相關資源」T8（+2 生命）");
            if (lang == Lang::Ru) phase = "Этап 2 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: укрепляем фронтлайн — бери " + tankPathRu + ".";
            else if (lang == Lang::ZhCn) phase = "阶段 2 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：夯实前排坦度——优先 " + tankPathCn + "。";
            else if (lang == Lang::ZhTw) phase = "階段 2 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：夯實前排坦度——優先 " + tankPathTw + "。";
            else phase = "Phase 2 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: build your frontline core — push " + tankPathEn + ".";
        } else if (effBuild == "support") {
            if (lang == Lang::Ru)
                phase = "Этап 2 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: берём «Заклинания» T4 (+80 дальность каста и −5% КДР для сейвов) и закрываем «Ресурсы» до T8 (+6 маны/ур. и +2 жизни)!";
            else if (lang == Lang::ZhCn)
                phase = "阶段 2 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：点出「技能」T4（+80 施法距离与 -5% 冷却方便救人），接着补满「相关资源」T8（+6 蓝/级与 +2 生命）！";
            else if (lang == Lang::ZhTw)
                phase = "階段 2 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：點出「技能」T4（+80 施法距離與 -5% 冷卻方便救人），接著補滿「相關資源」T8（+6 魔/級與 +2 生命）！";
            else
                phase = "Phase 2 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: rush Spells T4 (+80 cast range & -5% CDR for saves), then push Resources to T8 (+6 mana/lvl & +2 lives)!";
        } else if (effBuild == "hybrid") {
            if (lang == Lang::Ru)
                phase = "Этап 2 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: гибридный пик — бери оба дешёвых ключевых T4: «Заклинания» T4 (−5% КДР) + «Атаку» T4 (+80 дальности, AS)!";
            else if (lang == Lang::ZhCn)
                phase = "阶段 2 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：双修强势期——双拿低价质变 T4：「技能」T4（-5% 冷却）+「进攻」T4（+80 射程/攻速）！";
            else if (lang == Lang::ZhTw)
                phase = "階段 2 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：雙修強勢期——雙拿低價質變 T4：「技能」T4（-5% 冷卻）+「攻擊」T4（+80 射程/攻速）！";
            else
                phase = "Phase 2 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: hybrid spike — grab both cheap T4 keystones: Spells T4 (-5% CDR) + Attack T4 (+80 range & AS)!";
        } else {
            if (lang == Lang::Ru)
                phase = "Этап 2 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: закрывай «Заклинания» до T6 (−5% КДР и +50 AoE -> +8–9% WR на АоЕ-магах)! Очки из Атаки перекидывай бесплатным респеком.";
            else if (lang == Lang::ZhCn)
                phase = "阶段 2 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：直冲「技能」T6（-5% 冷却与 +50 范围，范围法师 +8–9% 胜率）！进攻线点数请免费洗掉。";
            else if (lang == Lang::ZhTw)
                phase = "階段 2 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：直衝「技能」T6（-5% 冷卻與 +50 範圍，範圍法師 +8–9% 勝率）！攻擊線點數請免費洗掉。";
            else
                phase = "Phase 2 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: push Spells to T6 (-5% CDR & +50 AoE -> +8–9% WR on AoE casters)! Free-respec any Attack points.";
        }
    } else if (pointsSpent < 45) {
        std::string sustainRu = (effBuild == "physical" || (effBuild == "tank" && tankUsesAttack))
                                    ? "8% физ-вампиризм (Атака T8)"
                                    : "8% маг-вампиризм (Заклинания T8)";
        std::string sustainEn = (effBuild == "physical" || (effBuild == "tank" && tankUsesAttack))
                                    ? "8% Physical Lifesteal (Attack T8)"
                                    : "8% Spell Lifesteal (Spells T8)";
        std::string sustainCn = (effBuild == "physical" || (effBuild == "tank" && tankUsesAttack))
                                    ? "进攻 T8（8% 物理吸血）"
                                    : "技能 T8（8% 技能吸血）";
        std::string sustainTw = (effBuild == "physical" || (effBuild == "tank" && tankUsesAttack))
                                    ? "攻擊 T8（8% 物理吸血）"
                                    : "技能 T8（8% 技能吸血）";
        if (lang == Lang::Ru)
            phase = "Этап 3 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: вход в N4–N5 — закрывай «Ресурсы» T8 (+2 жизни) и " + sustainRu +
                    std::string(effBuild == "tank" ? " + «Выживание» (EHP/MS)" : "") +
                    std::string(pointsSpent >= 38 ? " (после 40 очк. герой за 100 ⚙️ дешевле 1 очка дерева!)." : ".");
        else if (lang == Lang::ZhCn)
            phase = "阶段 3 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：进军 N4–N5——点满「相关资源」T8（+2 生命）与" + sustainCn +
                    std::string(effBuild == "tank" ? " + 「生存」（双抗/移速）" : "") +
                    std::string(pointsSpent >= 38 ? "（40 点后 100 ⚙️ 解锁英雄比 1 点天赋更划算！）。" : "。");
        else if (lang == Lang::ZhTw)
            phase = "階段 3 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：進軍 N4–N5——點滿「相關資源」T8（+2 生命）與" + sustainTw +
                    std::string(effBuild == "tank" ? " + 「生存」（雙抗/移速）" : "") +
                    std::string(pointsSpent >= 38 ? "（40 點後 100 ⚙️ 解鎖英雄比 1 點天賦更划算！）。" : "。");
        else
            phase = "Phase 3 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: N4–N5 entry — finish Resources T8 (+2 lives) and " + sustainEn +
                    std::string(effBuild == "tank" ? " + Survival (EHP/MS)" : "") +
                    std::string(pointsSpent >= 38 ? " (past 40 pts, unlocking a hero for 100 ⚙️ is cheaper than 1 tree point!)." : ".");
    } else if (pointsSpent < 80) {
        if (effBuild == "tank") {
            if (lang == Lang::Ru)
                phase = "Этап 4 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: закрывай «Выживание» T8 (броня/уклон/+MS) и «Лавку» T8 (4-я колонка для Giant's Ring / Vermillion Robe), затем «Везение» T8!";
            else if (lang == Lang::ZhCn)
                phase = "阶段 4 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：点满「生存」T8（护甲/闪避/移速）与「商店」T8（第 4 栏位速出巨人之戒/朱红长袍），再点「运气」T8！";
            else if (lang == Lang::ZhTw)
                phase = "階段 4 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：點滿「生存」T8（護甲/閃避/移速）與「商店」T8（第 4 欄位速出巨人之戒/朱紅長袍），再點「運氣」T8！";
            else
                phase = "Phase 4 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: max Survival T8 (Armor/Evasion/MS) and Shop T8 (4th column for Giant's Ring / Vermillion Robe), then Fortune T8!";
        } else {
            if (lang == Lang::Ru)
                phase = "Этап 4 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: эндгейм-движок N5/Безумия — «Лавка» T8 (4-я колонка!) -> «Везение» целиком до T8 (×2 легендарки + доп. примочка)!";
            else if (lang == Lang::ZhCn)
                phase = "阶段 4 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：N5/疯狂后期引擎——先点满「商店」T8（第 4 栏位！），再一口气点满「运气」T8（双倍传奇强化 + 额外强化配件）！";
            else if (lang == Lang::ZhTw)
                phase = "階段 4 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：N5/瘋狂後期引擎——先點滿「商店」T8（第 4 欄位！），再一口氣點滿「運氣」T8（雙倍傳奇強化 + 額外強化配件）！";
            else
                phase = "Phase 4 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: N5/Madness endgame engine — max Shop to T8 (4th column!), then Fortune all the way to T8 (2× Legendaries + extra augment)!";
        }
    } else if (pointsSpent < 116) {
        if (lang == Lang::Ru)
            phase = "Этап 5 [" + ctxSubject + " · " + sSpent + " очк., след. = " + sNext + " ⚙️]: добивай «Скидки» T8 (+50% шанс скидки к 4-й колонке Лавки) и «Выживание» T8 (+MS для доджа механик Кольяччи).";
        else if (lang == Lang::ZhCn)
            phase = "阶段 5 [" + ctxSubject + " · " + sSpent + " 点，下点 = " + sNext + " ⚙️]：补满「折扣」T8（配合商店第 4 栏位 50% 额外打折）与「生存」T8（移速躲避首领技能）。";
        else if (lang == Lang::ZhTw)
            phase = "階段 5 [" + ctxSubject + " · " + sSpent + " 點，下點 = " + sNext + " ⚙️]：補滿「折扣」T8（配合商店第 4 欄位 50% 額外打折）與「生存」T8（移速躲避首領技能）。";
        else
            phase = "Phase 5 [" + ctxSubject + " · " + sSpent + " pts, next = " + sNext + " ⚙️]: finish Discounts to T8 (+50% discount proc with 4th shop slot) and Survival to T8 (+MS for dodging Cogliacci).";
    } else {
        if (lang == Lang::Ru)
            phase = "Этап 6 [" + ctxSubject + " · " + sSpent + "/" + sTot + " очк., след. = " + sNext + " ⚙️]: финишная прямая — закрывай «Мощь» T5–T8 и оставшуюся боевую ветку.";
        else if (lang == Lang::ZhCn)
            phase = "阶段 6 [" + ctxSubject + " · " + sSpent + "/" + sTot + " 点，下点 = " + sNext + " ⚙️]：100% 收尾——补完「强化」T5–T8 与剩余输出分支。";
        else if (lang == Lang::ZhTw)
            phase = "階段 6 [" + ctxSubject + " · " + sSpent + "/" + sTot + " 點，下點 = " + sNext + " ⚙️]：100% 收尾——補完「強化」T5–T8 與剩餘輸出分支。";
        else
            phase = "Phase 6 [" + ctxSubject + " · " + sSpent + "/" + sTot + " pts, next = " + sNext + " ⚙️]: 100% completion — wrap up Power T5–T8 and the remaining combat branch.";
    }

    json heroGuide = json::array();
    if (db.rules.contains("meta_hero_unlock_priority") && db.rules["meta_hero_unlock_priority"].is_array()) {
        for (const auto& h : db.rules["meta_hero_unlock_priority"]) {
            std::string hid = h.value("hero_id", "");
            const json* ho = db.FindHero(hid);
            std::string hName = ho ? PickLoc(*ho, "name", lang, hid) : hid;
            std::string hReason = PickLoc(h, "reason", lang, "");
            heroGuide.push_back({
                {"hero_id", hid},
                {"name", hName},
                {"name_ru", hName},
                {"cdn_image", ho ? ho->value("cdn_image", "/icons/heroes/" + hid + ".png") : ("/icons/heroes/" + hid + ".png")},
                {"cost", h.value("cost", 100)},
                {"tier", h.value("tier", "A")},
                {"reason", hReason},
                {"reason_ru", hReason},
            });
        }
    }

    static const char* kBuildIds[6] = {"auto", "magic", "physical", "tank", "support", "hybrid"};
    json availBuilds = json::array();
    for (const char* bid : kBuildIds) {
        availBuilds.push_back({
            {"id", bid},
            {"label", BuildTypeLabel(bid, lang, true)},
            {"short_label", BuildTypeShortLabel(bid, lang)},
        });
    }

    return {
        {"branches", branchesOut},
        {"nodes", nodesOut},
        {"unlocked_nodes", std::vector<std::string>(unlocked.begin(), unlocked.end())},
        {"unlocked_count", (int)unlocked.size()},
        {"total_nodes", (int)rawNodes.size() > 0 ? (int)rawNodes.size() : 64},
        {"points_spent", pointsSpent},
        {"points_total", pointsTotal},
        {"cogs_spent_est", CumulativeCogs(pointsSpent)},
        {"next_point_cogs", nextCog},
        {"hero_breakeven_reached", pointsSpent >= 40},
        {"selected_hero_id", selHero},
        {"effective_hero_id", effHero},
        {"effective_hero_name", effHeroName},
        {"hero_source", heroSource},
        {"selected_build_type", selBuild},
        {"effective_build_type", effBuild},
        {"recommended_build_type", recBuild},
        {"build_label", BuildTypeLabel(effBuild, lang, true)},
        {"alt_builds", altBuilds},
        {"hero_tree_note", heroTreeNote},
        {"available_builds", availBuilds},
        {"phase_summary", phase},
        {"respec_tip", respecTip},
        {"next_recommendations", nextRecs},
        {"hero_unlock_guide", heroGuide},
        {"farming_tips", PickLocArray(db.rules, "meta_farming_tips", lang)},
    };
}

// --- RunStateStore ---

namespace {
bool ValidStateField(const std::string& key, const json& value, const json& defaults) {
    if (!defaults.contains(key)) return false;
    if (key == "gold" || key == "lives") return value.is_null() || (value.is_number_integer() && value >= 0 && value <= 1000000);
    if (key == "difficulty") return value.is_number_integer() && value >= 1 && value <= 6;
    if (key == "skill_advice" || key == "last_scan") return value.is_null() || value.is_object();
    if (defaults[key].is_boolean()) return value.is_boolean();
    if (defaults[key].is_string()) return value.is_string() && value.get_ref<const std::string&>().size() <= 8192;
    if (defaults[key].is_object()) return value.is_object();
    if (!value.is_array() || value.size() > 256) return false;
    if ((key == "allies" && value.size() > 3) || ((key == "inventory" || key == "target_build") && value.size() > 6) ||
        (key == "skill_augment_boosts" && value.size() > 4) || (key == "skill_levels" && !value.empty() && value.size() != 4)) return false;
    for (const auto& x : value) {
        if (key == "skill_levels") {
            if (!x.is_number_integer() || x < 0 || x > 32) return false;
        } else if (key == "target_build") {
            if (!x.is_object() || !x.contains("id") || !x["id"].is_string()) return false;
        } else if (key == "scan_history") {
            if (!x.is_object()) return false;
        } else if (!x.is_string())
            return false;
    }
    return true;
}
}

bool RunStateStore::NewMatch(const json& previous, const std::string& hero, const std::vector<int>& skills, size_t itemCount, int gold) {
    if (hero.empty()) return false;
    const auto oldHero = previous.value("hero_id", "");
    if (!oldHero.empty() && oldHero != hero) return true;
    if (oldHero.empty() || skills.size() != 4 || itemCount > 1) return false;
    int before = 0, now = 0;
    for (const auto& x : previous.value("skill_levels", json::array()))
        if (x.is_number_integer()) before += x.get<int>();
    for (auto x : skills)
        now += x;
    if (gold >= 800) return false;
    if (now == 0 && itemCount == 0 &&
        (gold >= 500 || (gold < 0 && previous.contains("gold") && previous["gold"].is_number_integer() &&
                         previous["gold"].get<int>() >= 800))) {
        return false;
    }
    return before >= 6 && now <= 3;
}

json RunStateStore::DefaultState() {
    return {
        {"hero_id", ""},
        {"allies", json::array()},
        {"difficulty", 1},
        {"strategy_id", ""},
        {"strategy_name", ""},
        {"strategy_summary", ""},
        {"strategy_notes", ""},
        {"strategy_priorities", json::array()},
        {"wishlist_items", json::array()},
        {"wishlist_souvenirs", json::array()},
        {"banned_items", json::array()},
        {"inventory", json::array()},
        {"owned_souvenirs", json::array()},
        {"gold", nullptr},
        {"gold_observed_at", ""},
        {"gold_current", false},
        {"lives", nullptr},
        {"skill_levels", json::array()},
        {"skill_point_ready", false},
        {"has_scepter", false},
        {"has_shard", false},
        {"skill_augment_boosts", json::array()},
        {"draft_analysis", json::object()},
        {"skill_advice", nullptr},
        {"stage", ""},
        {"active_tarot", ""},
        {"long_term_plan", ""},
        {"suggested_antiques", json::array()},
        {"target_build", json::array()},
        {"target_souvenirs", json::array()},
        {"last_scan", nullptr},
        {"scan_history", json::array()},
        {"updated_at", ""},
    };
}

void RunStateStore::Load() {
    std::lock_guard<std::mutex> lk(mu_);
    state_ = DefaultState();
    std::string raw;
    if (!ReadFileString(RunStatePath(), raw)) return;
    try {
        auto j = json::parse(raw);
        if (!j.is_object()) return;
        for (auto it = state_.begin(); it != state_.end(); ++it) {
            if (j.contains(it.key()) && ValidStateField(it.key(), j[it.key()], state_)) it.value() = j[it.key()];
        }
        static const std::unordered_set<std::string> kBanned = {
            "item_black_king_bar", "item_blink", "item_swift_blink", "item_overwhelming_blink", "item_arcane_blink"};
        json wl = json::array();
        for (const auto& x : state_["wishlist_items"])
            if (x.is_string() && !kBanned.count(x.get<std::string>())) wl.push_back(x);
        state_["wishlist_items"] = wl;
        json tb = json::array();
        for (const auto& x : state_["target_build"])
            if (x.is_object() && !kBanned.count(x.value("id", ""))) tb.push_back(x);
        state_["target_build"] = tb;
    } catch (...) {}
}

void RunStateStore::CommitLocked(json next) {
    next["updated_at"] = IsoUtcNow();
    if (!WriteFileString(RunStatePath(), next.dump(2))) throw std::runtime_error("Could not save run state");
    state_.swap(next);
}

json RunStateStore::Snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return state_;
}

json RunStateStore::Update(const json& patch, const std::function<void(json&)>& derive) {
    std::lock_guard lock(mu_);
    auto next = state_;
    const auto defaults = DefaultState();
    for (const auto& field : patch.items()) {
        const auto& key = field.key();
        if (key == "last_scan" || key == "scan_history" || key == "updated_at" || !ValidStateField(key, field.value(), defaults))
            throw std::invalid_argument("Invalid run field: " + key);
        next[key] = field.value();
    }
    if (derive) derive(next);
    CommitLocked(std::move(next));
    return state_;
}

json RunStateStore::ResetRun(bool keepHero) {
    std::lock_guard lock(mu_);
    auto next = DefaultState();
    if (keepHero) next["hero_id"] = state_["hero_id"];
    CommitLocked(std::move(next));
    return state_;
}

json RunStateStore::RecordScan(const json& sr, bool autoSync, bool isLiveTick, bool preserveAi, bool forceNewMatch) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string detHero = (sr.contains("detected_hero_id") && sr["detected_hero_id"].is_string())
                              ? sr["detected_hero_id"].get<std::string>() : "";
    auto safeArray = [&](const char* key) -> json {
        return (sr.contains(key) && sr[key].is_array()) ? sr[key] : json::array();
    };
    json detAllies = safeArray("detected_ally_ids");
    json detInv = safeArray("detected_inventory_ids");
    json detSkills = safeArray("detected_skill_levels");
    std::vector<int> detSkillsVec;
    for (const auto& x : detSkills)
        if (x.is_number_integer()) detSkillsVec.push_back(x.get<int>());
    int detGold = (sr.contains("detected_gold") && sr["detected_gold"].is_number_integer())
                      ? sr["detected_gold"].get<int>() : -1;
    auto next = state_;
    if (autoSync && (forceNewMatch || NewMatch(next, detHero, detSkillsVec, detInv.size(), detGold))) {
        auto fresh = DefaultState();
        fresh["difficulty"] = next["difficulty"];
        fresh["scan_history"] = next["scan_history"];
        next = std::move(fresh);
    }

    if (!preserveAi) next["last_scan"] = sr;

    if (!isLiveTick) {
        json hist = json::array();
        hist.push_back({
            {"scan_id", sr.value("scan_id", "")},
            {"created_at", sr.value("created_at", "")},
            {"screen_type", sr.value("screen_type", "")},
            {"headline", sr.value("headline", "")},
            {"image_url", sr.contains("image_url") ? sr["image_url"] : json(nullptr)},
            {"top_pick", sr.contains("top_pick") ? sr["top_pick"] : json(nullptr)},
        });
        for (size_t i = 0; i < next["scan_history"].size() && i < 9; i++)
            hist.push_back(next["scan_history"][i]);
        next["scan_history"] = hist;
    }

    if (autoSync) {
        if (!detInv.empty()) next["inventory"] = detInv;
        json detSouvs = safeArray("detected_souvenir_ids");
        if (!detSouvs.empty()) {
            std::vector<std::string> merged;
            for (const auto& s : next["owned_souvenirs"])
                if (s.is_string()) merged.push_back(s.get<std::string>());
            for (const auto& s : detSouvs) {
                if (!s.is_string()) continue;
                auto sid = s.get<std::string>();
                if (std::find(merged.begin(), merged.end(), sid) == merged.end()) merged.push_back(sid);
            }
            next["owned_souvenirs"] = merged;
        }
        if (sr.contains("detected_gold")) {
            next["gold_current"] = sr["detected_gold"].is_number_integer();
            if (next["gold_current"] == true) next["gold_observed_at"] = IsoUtcNow();
        }
        if (sr.contains("detected_gold") && sr["detected_gold"].is_number_integer() && sr["detected_gold"].get<int>() >= 0)
            next["gold"] = sr["detected_gold"];
        if (sr.contains("detected_lives") && sr["detected_lives"].is_number_integer() && sr["detected_lives"].get<int>() >= 0)
            next["lives"] = sr["detected_lives"];
        if (!isLiveTick && sr.contains("stage_info") && sr["stage_info"].is_string() && !sr["stage_info"].get<std::string>().empty())
            next["stage"] = sr["stage_info"];
        if (!detAllies.empty() && (detAllies.size() >= next["allies"].size() || next["allies"].empty())) {
            json al = json::array();
            for (size_t i = 0; i < detAllies.size() && i < 3; i++) al.push_back(detAllies[i]);
            next["allies"] = al;
        }
        if (!detHero.empty() && next.value("hero_id", "").empty()) next["hero_id"] = detHero;
        if (detSkills.size() >= 4) {
            json sk = json::array();
            for (size_t i = 0; i < 4; i++) sk.push_back(detSkills[i]);
            next["skill_levels"] = sk;
        }
        if (sr.contains("skill_point_ready") && sr["skill_point_ready"].is_boolean())
            next["skill_point_ready"] = sr["skill_point_ready"];
        if (!detHero.empty()) {
            if (sr.contains("detected_has_scepter") && sr["detected_has_scepter"].is_boolean())
                next["has_scepter"] = sr["detected_has_scepter"];
            if (sr.contains("detected_has_shard") && sr["detected_has_shard"].is_boolean())
                next["has_shard"] = sr["detected_has_shard"];
        }
    }

    if (sr.contains("draft_analysis") && sr["draft_analysis"].is_object() && !sr["draft_analysis"].empty())
        next["draft_analysis"] = sr["draft_analysis"];
    if (sr.contains("skill_advice") && !sr["skill_advice"].is_null())
        next["skill_advice"] = sr["skill_advice"];

    if (!preserveAi) {
        if (sr.contains("long_term_plan") && sr["long_term_plan"].is_string() && !sr["long_term_plan"].get<std::string>().empty())
            next["long_term_plan"] = sr["long_term_plan"];
        if (sr.contains("recommended_antique_ids") && sr["recommended_antique_ids"].is_array() && !sr["recommended_antique_ids"].empty()) {
            json a = json::array();
            for (size_t i = 0; i < sr["recommended_antique_ids"].size() && i < 4; i++) a.push_back(sr["recommended_antique_ids"][i]);
            next["suggested_antiques"] = a;
        }
        if (sr.contains("target_build") && sr["target_build"].is_array() && !sr["target_build"].empty()) {
            json tb = json::array();
            for (size_t i = 0; i < sr["target_build"].size() && i < 6; i++) tb.push_back(sr["target_build"][i]);
            next["target_build"] = tb;
        }
        if (sr.contains("target_souvenirs") && sr["target_souvenirs"].is_array() && !sr["target_souvenirs"].empty()) {
            json ts = json::array();
            for (size_t i = 0; i < sr["target_souvenirs"].size() && i < 4; i++) ts.push_back(sr["target_souvenirs"][i]);
            next["target_souvenirs"] = ts;
        }
    }

    CommitLocked(std::move(next));
    return state_;
}

}  // namespace dh
