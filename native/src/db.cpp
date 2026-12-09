#include "db.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace dh {

namespace {
std::string NormKey(const std::string& s) {
    // Simple UTF-8 aware ASCII + Cyrillic lowercase alphanumeric filter
    std::wstring w = Utf8ToWide(s);
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t c : w) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
        else if (c >= 0x0410 && c <= 0x042F) c = (wchar_t)(c + 0x20);  // А..Я -> а..я
        else if (c == 0x0401) c = 0x0451;                              // Ё -> ё
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || (c >= 0x0430 && c <= 0x044F) || c == 0x0451;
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
                                     obj.value("name_en", ""), obj.value("name_ru", "")}) {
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
                                     obj.value("name_en", ""), obj.value("name_ru", "")}) {
            std::string k = NormKey(c);
            if (!k.empty()) souv_lookup_.emplace(k, sid);
        }
    }

    for (auto it = heroes_.begin(); it != heroes_.end(); ++it) {
        const std::string& hid = it.key();
        const json& obj = it.value();
        for (const std::string& c : {hid, obj.value("npc_name", ""), obj.value("name_en", ""), obj.value("name_ru", "")}) {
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

std::string GameDatabase::ItemName(const std::string& id, bool ru) const {
    if (auto* it = FindItem(id)) return it->value(ru ? "name_ru" : "name_en", id);
    return id;
}
std::string GameDatabase::SouvenirName(const std::string& id, bool ru) const {
    if (auto* s = FindSouvenir(id)) return s->value(ru ? "name_ru" : "name_en", id);
    return id;
}
std::string GameDatabase::HeroName(const std::string& id, bool ru) const {
    if (auto* h = FindHero(id)) return h->value(ru ? "name_ru" : "name_en", id);
    return id;
}

std::string GameDatabase::InferItemRole(const std::string& id) const {
    if (rules.contains("item_roles") && rules["item_roles"].contains(id)) {
        return rules["item_roles"][id].get<std::string>();
    }
    if (auto* it = FindItem(id); it && it->value("is_antique", false)) return "Реликвия";
    return "Кор-слот";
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
                                                      int depth) const {
    ExpandResult res;
    const json* it = FindItem(itemId);
    if (!it) return res;

    int totalCost = std::max({it->value("total_cost", 0), it->value("cost", 0), 1});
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
            auto sub = ExpandNeeded(cid, trialInv, depth + 1);
            cand.remaining_cost += sub.remaining_cost;
            cand.missing_components.insert(cand.missing_components.end(), sub.missing_components.begin(), sub.missing_components.end());
            if (!sub.owned) {
                cand.watch_ids.insert(cid);
                cand.watch_ids.insert(sub.watch_ids.begin(), sub.watch_ids.end());
            }
            const json* co = FindItem(cid);
            cand.direct_steps.push_back({
                {"id", cid},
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
                                       const std::string& heroId) const {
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
        auto ex = ExpandNeeded(tid, invCopy, 0);
        int pct = ex.owned ? 100 : std::clamp((int)std::lround(100.0 * (1.0 - (double)ex.remaining_cost / std::max(1, ex.total_cost))), 0, 99);
        targetsOut.push_back({
            {"id", tid},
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

json GameDatabase::BuildTreeNode(const std::string& itemId, std::map<std::string, int>& invCounter, int depth) const {
    const json* it = FindItem(itemId);
    if (!it) {
        return {{"id", itemId}, {"name_ru", itemId}, {"name_en", itemId}, {"cost", 0}, {"total_cost", 0},
                {"recipe_cost", 0}, {"is_antique", false}, {"owned", false}, {"cdn_image", nullptr}, {"children", json::array()}};
    }
    bool owned = false;
    if (invCounter[itemId] > 0) {
        invCounter[itemId]--;
        owned = true;
    }
    json children = json::array();
    int recCost = 0;
    if (!owned && depth < 5 && it->contains("recipe") && (*it)["recipe"].is_object()) {
        const auto& rec = (*it)["recipe"];
        recCost = rec.value("recipe_cost", 0);
        if (rec.contains("variants") && rec["variants"].is_array() && !rec["variants"].empty()) {
            // Pick variant with lowest remaining cost
            const json* bestVar = &rec["variants"][0];
            int bestRem = 1 << 30;
            for (const auto& v : rec["variants"]) {
                auto trial = invCounter;
                int rem = recCost;
                for (const auto& cid : v) rem += ExpandNeeded(cid.get<std::string>(), trial, depth + 1).remaining_cost;
                if (rem < bestRem) { bestRem = rem; bestVar = &v; }
            }
            for (const auto& cid : *bestVar) {
                children.push_back(BuildTreeNode(cid.get<std::string>(), invCounter, depth + 1));
            }
        }
    }
    return {
        {"id", itemId},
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
                               const std::string& heroId) const {
    const json* it = FindItem(itemId);
    if (!it) return nullptr;

    std::map<std::string, int> invCopy;
    for (const auto& x : inventory) invCopy[x]++;
    auto plan = ComputeWishlistPlan({itemId}, inventory, heroId);
    json tinfo = (!plan["targets"].empty()) ? plan["targets"][0] : json::object();

    json buildsInto = json::array();
    if (it->contains("builds_into") && (*it)["builds_into"].is_array()) {
        for (const auto& pidVal : (*it)["builds_into"]) {
            std::string pid = pidVal.get<std::string>();
            if (trash_items.count(pid)) continue;
            if (auto* p = FindItem(pid)) {
                buildsInto.push_back({
                    {"id", pid},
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
        {"name_ru", it->value("name_ru", itemId)},
        {"name_en", it->value("name_en", itemId)},
        {"total_cost", it->value("total_cost", 0)},
        {"is_antique", it->value("is_antique", false)},
        {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        {"stats", it->value("stats", json::array())},
        {"description_ru", it->value("description_ru", "")},
        {"description_en", it->value("description_en", "")},
        {"owned", tinfo.value("owned", false)},
        {"progress_pct", tinfo.value("progress_pct", 0)},
        {"remaining_cost", tinfo.value("remaining_cost", it->value("total_cost", 0))},
        {"builds_into", buildsInto},
        {"tree", BuildTreeNode(itemId, invCopy, 0)},
    };
}

json GameDatabase::GetStrategiesForHero(const std::string& heroId) const {
    const json* hero = FindHero(heroId);
    if (!hero) return json::array();
    std::unordered_set<std::string> poolAnt, poolIt, poolSouv;
    for (const auto& x : hero->value("pool_antiques", json::array())) poolAnt.insert(x.get<std::string>());
    for (const auto& x : hero->value("pool_items", json::array())) poolIt.insert(x.get<std::string>());
    for (const auto& x : hero->value("pool_souvenirs", json::array())) poolSouv.insert(x.get<std::string>());
    for (const auto& x : hero->value("pool_flex_souvenirs", json::array())) poolSouv.insert(x.get<std::string>());

    json out = json::array();
    // 1. Proven High-HP PvE Meta Strategy from curated_pve_cores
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
        out.push_back({
            {"id", "pve_meta_core"},
            {"name_ru", "★ Проверенная PvE-мета (Высокий HP + Выживание)"},
            {"summary_ru", "Оптимальная 6-слотовая сборка по мировой мете (NGA / Reddit / 1.8M матчей): HP, броня, вампиризм и ключевые реликвии без BKB и блинков."},
            {"priorities", json::array({"Выживаемость и HP в первые 2 слота", "Реликвии строго из пула героя", "Фокус примочек в 1 S-тир сувенир"})},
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
            out.push_back({
                {"id", arch.value("id", "")},
                {"name_ru", arch.value("name_ru", "")},
                {"summary_ru", arch.value("summary_ru", "")},
                {"priorities", arch.value("priorities", json::array())},
                {"recommended_wishlist", wish},
                {"recommended_antiques", ants},
                {"recommended_items", its},
                {"recommended_souvenirs", json::array()},
            });
        }
    }
    return out;
}

json GameDatabase::BuildHeroDetailJson(const std::string& heroId) const {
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
                        {"name_ru", co ? co->value("name_ru", cid) : cid},
                        {"name_en", co ? co->value("name_en", cid) : cid},
                        {"cost", co ? co->value("total_cost", co->value("cost", 0)) : 0},
                    });
                }
            }
        }
        return {
            {"id", iid},
            {"name_ru", it->value("name_ru", iid)},
            {"name_en", it->value("name_en", iid)},
            {"total_cost", it->value("total_cost", 0)},
            {"recipe_cost", recCost},
            {"recipe_components", recComps},
            {"is_antique", it->value("is_antique", false)},
            {"description_ru", it->value("description_ru", "")},
            {"description_en", it->value("description_en", "")},
            {"stats", it->value("stats", json::array())},
            {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        };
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
        if (auto* s = FindSouvenir(x.get<std::string>())) sp.push_back(*s);
    }
    for (const auto& x : hero->value("pool_flex_souvenirs", json::array())) {
        if (auto* s = FindSouvenir(x.get<std::string>())) sf.push_back(*s);
    }
    return {
        {"hero", *hero},
        {"antiques", ants},
        {"items", its},
        {"souvenirs_primary", sp},
        {"souvenirs_flex", sf},
        {"strategies", GetStrategiesForHero(heroId)},
    };
}

json GameDatabase::BuildCatalogItems(const std::string& query, bool antiquesOnly) const {
    std::string ql = NormKey(query);
    struct Row { bool ant; int cost; std::string name; json obj; };
    std::vector<Row> rows;
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        const auto& v = it.value();
        bool isAnt = v.value("is_antique", false);
        if (antiquesOnly && !isAnt) continue;
        if (!ql.empty()) {
            std::string hay = NormKey(it.key() + " " + v.value("name_ru", "") + " " + v.value("name_en", ""));
            if (hay.find(ql) == std::string::npos) continue;
        }
        json bi = json::array();
        if (v.contains("builds_into") && v["builds_into"].is_array()) {
            for (size_t i = 0; i < v["builds_into"].size() && i < 5; i++)
                bi.push_back(ItemName(v["builds_into"][i].get<std::string>()));
        }
        json st = json::array();
        if (v.contains("stats") && v["stats"].is_array()) {
            for (size_t i = 0; i < v["stats"].size() && i < 4; i++) st.push_back(v["stats"][i]);
        }
        std::string desc = TruncateUtf8(v.value("description_ru", ""), 220);
        rows.push_back({isAnt, v.value("total_cost", 0), v.value("name_ru", ""), {
            {"id", it.key()},
            {"name_ru", v.value("name_ru", it.key())},
            {"name_en", v.value("name_en", it.key())},
            {"total_cost", v.value("total_cost", 0)},
            {"is_antique", isAnt},
            {"stats", st},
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

// --- MetaProgressStore (Strange Exchange 64 Cogs) ---

void MetaProgressStore::Load() {
    std::lock_guard<std::mutex> lk(mu_);
    unlocked_.clear();
    std::string raw;
    if (ReadFileString(MetaProgressPath(), raw)) {
        try {
            auto j = json::parse(raw);
            if (j.contains("unlocked_nodes") && j["unlocked_nodes"].is_array()) {
                for (const auto& x : j["unlocked_nodes"]) {
                    if (x.is_string()) unlocked_.insert(x.get<std::string>());
                }
            }
        } catch (...) {}
    }
}

void MetaProgressStore::SaveLocked() const {
    json j = {{"unlocked_nodes", std::vector<std::string>(unlocked_.begin(), unlocked_.end())}};
    WriteFileString(MetaProgressPath(), j.dump(2));
}

std::vector<std::string> MetaProgressStore::GetUnlocked() const {
    std::lock_guard<std::mutex> lk(mu_);
    return {unlocked_.begin(), unlocked_.end()};
}

std::vector<std::string> MetaProgressStore::SetUnlocked(const std::vector<std::string>& nodeIds, const GameDatabase& db) {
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
    unlocked_ = std::move(norm);
    SaveLocked();
    return {unlocked_.begin(), unlocked_.end()};
}

json MetaProgressStore::BuildMetaTreePayload(const GameDatabase& db) const {
    const auto& b = db.Blessings();
    const json rawBranches = b.contains("branches") && b["branches"].is_array() ? b["branches"] : json::array();
    const json rawNodes = b.contains("nodes") && b["nodes"].is_object() ? b["nodes"] : json::object();
    const json branchTags = db.rules.value("meta_branch_tags", json::object());
    const json nodeAdvice = db.rules.value("meta_node_advice", json::object());

    std::set<std::string> unlocked;
    {
        std::lock_guard<std::mutex> lk(mu_);
        unlocked = unlocked_;
    }

    int pointsTotal = 0, pointsSpent = 0;
    int trapPoints = 0;
    for (auto it = rawNodes.begin(); it != rawNodes.end(); ++it) {
        int c = it.value().value("cost", 1);
        pointsTotal += c;
        if (unlocked.count(it.key())) {
            pointsSpent += c;
            std::string brId = it.value().value("branch", "");
            if (brId == "discounts" || brId == "fortune" || brId == "survival") trapPoints += c;
        }
    }
    if (pointsTotal == 0) pointsTotal = 146;
    int nextCog = CogsForNextPoint(pointsSpent);

    std::string respecTip;
    if (pointsSpent >= 8 && pointsSpent < 45 && trapPoints >= 6 &&
        (!unlocked.count("starting_augment_1") || !unlocked.count("starting_life_1"))) {
        respecTip = "♻️ Совет по респеку: у тебя вложено " + std::to_string(trapPoints) +
                    " очк. в ранние ловушки (Скидки / Везение / Выживание) при " + std::to_string(pointsSpent) +
                    " очк. всего. Нажми бесплатный «СБРОС» в Dota 2 и перекинь их в Мощь T4 (бесплатная примочка, +4.5–7.3% WR) + Ресурсы T4 (+1 жизнь) + Заклинания/Атаку!";
    } else if (pointsSpent >= 16 && pointsSpent < 45 && trapPoints >= 10) {
        respecTip = "♻️ Совет по респеку: до 45–50 очков ветки Скидки/Везение/Выживание проигрывают по винрейту — нажми бесплатный «СБРОС» и перекинь эти " +
                    std::to_string(trapPoints) + " очк. в Ресурсы T8 (+2 жизни) и Заклинания/Атаку T8 (вампиризм)!";
    }

    json branchesOut = json::array();
    for (const auto& br : rawBranches) {
        json bo = br;
        std::string bid = br.value("id", "");
        bo["rank_tag"] = branchTags.value(bid, "");
        branchesOut.push_back(std::move(bo));
    }

    json nodesOut = json::object();
    struct BuyCand { int rank; int cost; int tier; json obj; };
    std::vector<BuyCand> buyable;

    for (auto it = rawNodes.begin(); it != rawNodes.end(); ++it) {
        const std::string& nid = it.key();
        json n = it.value();
        std::string pTier = "B";
        std::string reason = n.value("description_ru", "");
        if (nodeAdvice.contains(nid)) {
            pTier = nodeAdvice[nid].value("tier", "B");
            reason = nodeAdvice[nid].value("reason_ru", reason);
        }
        int rank = 999;
        if (auto rit = db.meta_node_rank.find(nid); rit != db.meta_node_rank.end()) rank = rit->second;
        bool isUnl = unlocked.count(nid) > 0;
        std::string prereq = (n.contains("prereq") && n["prereq"].is_string()) ? n["prereq"].get<std::string>() : "";
        bool isBuy = (!isUnl) && (prereq.empty() || unlocked.count(prereq) > 0);

        n["node_id"] = nid;
        n["priority_tier"] = pTier;
        n["priority_rank"] = rank;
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

    std::string phase;
    if (pointsSpent >= pointsTotal) {
        phase = "🏆 Все 64 узла (146/146 очков) полностью открыты! Дерево Странного обмена закрыто на максимум.";
    } else if (pointsSpent < 12) {
        phase = "Этап 1 (Старт · " + std::to_string(pointsSpent) + " очк., след. очко = " + std::to_string(nextCog) +
                " ⚙️): раш «Мощь» до T4 (+4.5% WR) и «Ресурсы» до T4 (+1 жизнь = 600g). НЕ трать очки на Везение/Скидки/Выживание!";
    } else if (pointsSpent < 25) {
        phase = "Этап 2 (Боевой пик · " + std::to_string(pointsSpent) + " очк., след. очко = " + std::to_string(nextCog) +
                " ⚙️): закрывай «Заклинания» до T6 (+50 AoE, −5% КДР) — или сделай бесплатный респек в «Атаку» для физ-керри! Можно открыть 1–2 топ-героев (Ларго / Вено).";
    } else if (pointsSpent < 45) {
        phase = "Этап 3 (Вход в N4–N5 · " + std::to_string(pointsSpent) + " очк., след. очко = " + std::to_string(nextCog) +
                " ⚙️): добирай «Ресурсы» до T8 (+2 жизни) и вампиризм T8 в боевой ветке — без сустейна на Кольяччи не выжить" +
                std::string(pointsSpent >= 38 ? " (после 40 очк. открытие героя за 100 ⚙️ дешевле 1 очка дерева!)." : ".");
    } else if (pointsSpent < 80) {
        phase = "Этап 4 (Эндгейм N5/Безумие · " + std::to_string(pointsSpent) + " очк., след. очко = " + std::to_string(nextCog) +
                " ⚙️): подключаем эндгейм-движок NGA — сначала «Лавка» до T8 (4-я колонка!), затем «Везение» целиком до T8 (×2 легендарки + доп. примочка)!";
    } else if (pointsSpent < 116) {
        phase = "Этап 5 (Высокое Безумие · " + std::to_string(pointsSpent) + " очк., след. очко = " + std::to_string(nextCog) +
                " ⚙️): добивай «Скидки» до T8 (+50% шанс скидки к 4-й колонке Лавки) и «Выживание» до T8 (+MS для уворота от атак боссов).";
    } else {
        phase = "Этап 6 (Финал 100% · " + std::to_string(pointsSpent) + "/" + std::to_string(pointsTotal) +
                " очк., след. очко = " + std::to_string(nextCog) + " ⚙️): закрывай оставшиеся узлы «Мощи» T6–T8 и вторую боевую ветку.";
    }

    json heroGuide = json::array();
    if (db.rules.contains("meta_hero_unlock_priority") && db.rules["meta_hero_unlock_priority"].is_array()) {
        for (const auto& h : db.rules["meta_hero_unlock_priority"]) {
            std::string hid = h.value("hero_id", "");
            const json* ho = db.FindHero(hid);
            heroGuide.push_back({
                {"hero_id", hid},
                {"name_ru", ho ? ho->value("name_ru", hid) : hid},
                {"cdn_image", ho ? ho->value("cdn_image", "/icons/heroes/" + hid + ".png") : ("/icons/heroes/" + hid + ".png")},
                {"cost", h.value("cost", 100)},
                {"tier", h.value("tier", "A")},
                {"reason_ru", h.value("reason_ru", "")},
            });
        }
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
        {"phase_summary", phase},
        {"respec_tip", respecTip},
        {"next_recommendations", nextRecs},
        {"hero_unlock_guide", heroGuide},
        {"farming_tips", db.rules.value("meta_farming_tips_ru", json::array())},
    };
}

// --- RunStateStore ---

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
        {"lives", nullptr},
        {"skill_levels", json::array()},
        {"skill_point_ready", false},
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
            if (j.contains(it.key())) it.value() = j[it.key()];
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
        if (state_["owned_souvenirs"].size() > 6) state_["owned_souvenirs"] = json::array();
    } catch (...) {}
}

void RunStateStore::SaveLocked() {
    state_["updated_at"] = IsoUtcNow();
    WriteFileString(RunStatePath(), state_.dump(2));
}

json RunStateStore::Snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return state_;
}

json RunStateStore::Update(const json& patch) {
    std::lock_guard<std::mutex> lk(mu_);
    if (patch.is_object()) {
        for (auto it = patch.begin(); it != patch.end(); ++it) {
            const auto& k = it.key();
            if (k == "last_scan" || k == "scan_history" || k == "updated_at") continue;
            if (state_.contains(k) && !it.value().is_null()) state_[k] = it.value();
        }
    }
    SaveLocked();
    return state_;
}

json RunStateStore::ResetRun(bool keepHero) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string hid = keepHero ? state_.value("hero_id", "") : "";
    state_ = DefaultState();
    state_["hero_id"] = hid;
    SaveLocked();
    return state_;
}

json RunStateStore::RecordScan(const json& sr, bool autoSync, bool isLiveTick, bool preserveAi, bool forceNewMatch) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string detHero = (sr.contains("detected_hero_id") && sr["detected_hero_id"].is_string())
                              ? sr["detected_hero_id"].get<std::string>() : "";
    json detAllies = sr.value("detected_ally_ids", json::array());
    json detInv = sr.value("detected_inventory_ids", json::array());
    json detSkills = sr.value("detected_skill_levels", json::array());
    int detGold = (sr.contains("detected_gold") && sr["detected_gold"].is_number_integer())
                      ? sr["detected_gold"].get<int>() : -1;

    int prevSkillSum = 0;
    for (const auto& v : state_["skill_levels"]) if (v.is_number_integer()) prevSkillSum += v.get<int>();
    int newSkillSum = -1;
    if (detSkills.is_array() && detSkills.size() >= 4) {
        newSkillSum = 0;
        for (size_t i = 0; i < 4; i++) if (detSkills[i].is_number_integer()) newSkillSum += detSkills[i].get<int>();
    }

    std::string curHero = state_.value("hero_id", "");
    bool heroChanged = !detHero.empty() && !curHero.empty() && detHero != curHero;
    bool skillsReset = (newSkillSum >= 0 && newSkillSum <= 3 && prevSkillSum >= 6);
    bool partyChanged = false;
    if (detAllies.size() >= 2 && state_["allies"].size() >= 2) {
        std::unordered_set<std::string> prevSet;
        for (const auto& a : state_["allies"]) if (a.is_string()) prevSet.insert(a.get<std::string>());
        bool overlap = false;
        for (const auto& a : detAllies) if (a.is_string() && prevSet.count(a.get<std::string>())) overlap = true;
        partyChanged = !overlap;
    }
    bool invReset = (state_["inventory"].size() >= 3 && detInv.size() <= 1 && newSkillSum <= 4);
    bool souvReset = (state_["owned_souvenirs"].size() >= 2 && detInv.size() <= 1 && detGold >= 0 && detGold <= 550 &&
                      (newSkillSum <= 4 || prevSkillSum >= 6));

    if (autoSync && (forceNewMatch || heroChanged || skillsReset || partyChanged || invReset || souvReset)) {
        state_["hero_id"] = !detHero.empty() ? detHero : curHero;
        json al = json::array();
        for (size_t i = 0; i < detAllies.size() && i < 3; i++) al.push_back(detAllies[i]);
        state_["allies"] = al;
        state_["inventory"] = json::array();
        state_["owned_souvenirs"] = json::array();
        state_["skill_levels"] = json::array();
        state_["target_build"] = json::array();
        state_["banned_items"] = json::array();
        state_["wishlist_items"] = json::array();
        state_["wishlist_souvenirs"] = json::array();
        state_["strategy_id"] = "";
        state_["strategy_name"] = "";
        state_["stage"] = "";
    }

    if (!preserveAi) state_["last_scan"] = sr;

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
        for (size_t i = 0; i < state_["scan_history"].size() && i < 9; i++) hist.push_back(state_["scan_history"][i]);
        state_["scan_history"] = hist;
    }

    if (autoSync) {
        if (!detInv.empty()) state_["inventory"] = detInv;
        json detSouvs = sr.value("detected_souvenir_ids", json::array());
        if (!detSouvs.empty()) {
            std::vector<std::string> merged;
            for (const auto& s : state_["owned_souvenirs"]) if (s.is_string()) merged.push_back(s.get<std::string>());
            for (const auto& s : detSouvs) {
                if (!s.is_string()) continue;
                auto sid = s.get<std::string>();
                if (std::find(merged.begin(), merged.end(), sid) == merged.end() && merged.size() < 6) merged.push_back(sid);
            }
            state_["owned_souvenirs"] = merged;
        }
        if (sr.contains("detected_gold") && sr["detected_gold"].is_number_integer() && sr["detected_gold"].get<int>() >= 0)
            state_["gold"] = sr["detected_gold"];
        if (sr.contains("detected_lives") && sr["detected_lives"].is_number_integer() && sr["detected_lives"].get<int>() >= 0)
            state_["lives"] = sr["detected_lives"];
        if (!isLiveTick && sr.contains("stage_info") && sr["stage_info"].is_string() && !sr["stage_info"].get<std::string>().empty())
            state_["stage"] = sr["stage_info"];
        if (!detAllies.empty() && (detAllies.size() >= state_["allies"].size() || state_["allies"].empty())) {
            json al = json::array();
            for (size_t i = 0; i < detAllies.size() && i < 3; i++) al.push_back(detAllies[i]);
            state_["allies"] = al;
        }
        if (!detHero.empty() && state_.value("hero_id", "").empty()) state_["hero_id"] = detHero;
        if (detSkills.size() >= 4) {
            json sk = json::array();
            for (size_t i = 0; i < 4; i++) sk.push_back(detSkills[i]);
            state_["skill_levels"] = sk;
        }
        if (sr.contains("skill_point_ready") && sr["skill_point_ready"].is_boolean())
            state_["skill_point_ready"] = sr["skill_point_ready"];
    }

    if (sr.contains("draft_analysis") && sr["draft_analysis"].is_object() && !sr["draft_analysis"].empty())
        state_["draft_analysis"] = sr["draft_analysis"];
    if (sr.contains("skill_advice") && !sr["skill_advice"].is_null())
        state_["skill_advice"] = sr["skill_advice"];

    if (!preserveAi) {
        if (sr.contains("long_term_plan") && sr["long_term_plan"].is_string() && !sr["long_term_plan"].get<std::string>().empty())
            state_["long_term_plan"] = sr["long_term_plan"];
        if (sr.contains("recommended_antique_ids") && sr["recommended_antique_ids"].is_array() && !sr["recommended_antique_ids"].empty()) {
            json a = json::array();
            for (size_t i = 0; i < sr["recommended_antique_ids"].size() && i < 4; i++) a.push_back(sr["recommended_antique_ids"][i]);
            state_["suggested_antiques"] = a;
        }
        if (sr.contains("target_build") && sr["target_build"].is_array() && !sr["target_build"].empty()) {
            json tb = json::array();
            for (size_t i = 0; i < sr["target_build"].size() && i < 6; i++) tb.push_back(sr["target_build"][i]);
            state_["target_build"] = tb;
        }
        if (sr.contains("target_souvenirs") && sr["target_souvenirs"].is_array() && !sr["target_souvenirs"].empty()) {
            json ts = json::array();
            for (size_t i = 0; i < sr["target_souvenirs"].size() && i < 4; i++) ts.push_back(sr["target_souvenirs"][i]);
            state_["target_souvenirs"] = ts;
        }
    }

    SaveLocked();
    return state_;
}

}  // namespace dh
