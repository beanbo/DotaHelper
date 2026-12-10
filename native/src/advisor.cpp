#include "advisor.h"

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

HeroProf GetHeroProfile(const GameDatabase& db, const std::string& hid) {
    HeroProf p;
    if (db.rules.contains("hero_profiles") && db.rules["hero_profiles"].contains(hid)) {
        const auto& j = db.rules["hero_profiles"][hid];
        p.tank = j.value("tank", 1);
        p.dps = j.value("dps", 1);
        p.aoe = j.value("aoe", 1);
        p.sup = j.value("support", 0);
        p.role = j.value("role", "");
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

std::string HumanizeAugmentStatRu(const std::string& raw) {
    static const std::unordered_map<std::string, std::string> kMap = {
        {"trooper_count", "доп. солдаты"},
        {"cooldown", "перезарядка"},
        {"damage", "урон"},
        {"bonus_damage", "доп. урон"},
        {"attack_damage", "урон с руки"},
        {"radius", "радиус"},
        {"duration", "длительность"},
        {"heal", "лечение"},
        {"health", "HP"},
        {"armor", "броня"},
        {"max_charges", "заряды"},
        {"chance", "шанс"},
        {"proc_chance", "шанс прока"},
        {"lifesteal", "вампиризм"},
        {"spell_amp", "урон скиллов"},
        {"move_speed", "скорость бега"},
        {"attack_speed", "скорость атаки"},
        {"barrier", "барьер"},
        {"shield", "щит"},
    };
    if (auto it = kMap.find(raw); it != kMap.end()) return it->second;
    std::string out = raw;
    for (char& c : out) if (c == '_') c = ' ';
    return out;
}

void FormatOwnedSouvenirAugments(const GameDatabase& db, const std::vector<std::string>& ownedSouvs,
                                 int& totalOut, std::vector<std::string>& linesOut) {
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
                        chStrs.push_back(HumanizeAugmentStatRu(ch.value("stat", "")) + " +" + toks[2] + "/+" + toks[3]);
                    }
                }
            }
            linesOut.push_back(s->value("name_en", sid) + ": " + (chStrs.empty() ? a.value("label", "") : JoinComma(chStrs)));
        }
    }
}

json BuildTarget6Slots(const GameDatabase& db, const std::string& heroId,
                       const std::vector<std::string>& inventory, const json& runState,
                       const std::vector<DetectedShopColumn>& shopColumns,
                       const std::string& buildFocus, const std::vector<std::string>& ownedSouvs) {
    std::unordered_set<std::string> banned = db.trash_items;
    for (const auto& b : JsonStrVec(runState, "banned_items")) banned.insert(b);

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
        if (chosen.size() >= 6 || iid.empty() || chosenSet.count(iid) || banned.count(iid) || !db.FindItem(iid)) return;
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
    int myTank = GetHeroProfile(db, heroId).tank;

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
            auto plan = db.ComputeWishlistPlan({aid}, inventory, heroId);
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

    // 4. Proven High-HP Curated PvE Core + Souvenir Synergy Pivot!
    std::vector<std::string> synItems;
    if (db.rules.contains("souvenir_build_synergies")) {
        const auto& synMap = db.rules["souvenir_build_synergies"];
        for (const auto& sid : ownedSouvs) {
            if (!synMap.contains(sid)) continue;
            for (const auto& x : synMap[sid]) {
                std::string iid = x.get<std::string>();
                if (std::find(synItems.begin(), synItems.end(), iid) == synItems.end() &&
                    !banned.count(iid) && (heroPool.empty() || heroPool.count(iid))) {
                    synItems.push_back(iid);
                }
            }
        }
    }

    if (!heroId.empty() && db.rules.contains("curated_pve_cores") && db.rules["curated_pve_cores"].contains(heroId)) {
        std::vector<std::string> coreList;
        for (const auto& x : db.rules["curated_pve_cores"][heroId]) {
            std::string iid = x.get<std::string>();
            if (heroPool.empty() || heroPool.count(iid)) coreList.push_back(iid);
        }
        if (!synItems.empty()) {
            size_t maxPiv = (myTank >= 2 || buildFocus == "tank") ? 2 : std::min<size_t>(synItems.size(), 4);
            size_t keepAnch = std::max<size_t>(2, 6 - maxPiv);
            if (myTank >= 2 || buildFocus == "tank") keepAnch = std::max<size_t>(4, 6 - std::min<size_t>(synItems.size(), 2));
            for (size_t i = 0; i < coreList.size() && i < keepAnch; i++) tryAdd(coreList[i]);
            for (size_t i = 0; i < synItems.size() && i < maxPiv; i++) tryAdd(synItems[i]);
            for (size_t i = keepAnch; i < coreList.size(); i++) tryAdd(coreList[i]);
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

    // 6. Survival floor + focus + strategy fallback
    if (hero) {
        int minSurv = (myTank >= 2 || buildFocus == "tank") ? 4 : 2;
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
        res.push_back({
            {"id", chosen[i]},
            {"name", it->value("name_en", chosen[i])},
            {"name_ru", it->value("name_ru", chosen[i])},
            {"role", db.InferItemRole(chosen[i])},
            {"is_antique", it->value("is_antique", false)},
            {"total_cost", it->value("total_cost", 0)},
            {"cdn_image", it->contains("cdn_image") ? (*it)["cdn_image"] : json(nullptr)},
        });
    }
    return res;
}

}  // namespace

json BuildUpgradeChain(const GameDatabase& db, const std::string& startId,
                       const std::vector<std::string>& preferredTargets, int maxDepth) {
    if (startId.empty() || !db.FindItem(startId)) return json::array();
    std::unordered_set<std::string> prefSet(preferredTargets.begin(), preferredTargets.end());
    auto packStep = [&](const std::string& iid) -> json {
        const auto* it = db.FindItem(iid);
        return {
            {"id", iid},
            {"name_ru", it ? it->value("name_ru", iid) : iid},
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

json AnalyzeDraft(const GameDatabase& db, const std::string& heroId, const std::vector<std::string>& allies) {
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
        auto p = GetHeroProfile(db, a);
        allyTank += p.tank; allyDps += p.dps; allyAoe += p.aoe; allySup += p.sup;
    }
    auto myP = GetHeroProfile(db, heroId);

    std::string buildFocus = "balanced";
    std::string focusBadge = "⚖️ Баланс (Урон + Жир)";
    std::string focusReason = "Команда сбалансирована — держи базу выживаемости + урон по боссам.";

    if (cleanAllies.empty()) {
        if (myP.tank >= 2) {
            buildFocus = "tank";
            focusBadge = "🛡️ Уклон в Танка / Выживание";
            focusReason = "Фронтлайн-герой: набирай HP, броню и вампиризм (Ristul's / Giant's Ring / Assault / Satanic).";
        } else {
            focusReason = "Держи 2+ слота на выживание и разгоняй профильный урон.";
        }
    } else if (allyTank <= 2 && myP.tank >= 2) {
        buildFocus = "tank";
        focusBadge = "🛡️ Уклон в Танка";
        focusReason = "В команде мало фронтлайна (" + std::to_string(allyTank) + ") — именно ты держишь волны и Кольяччи! Приоритет: HP, броня, вампиризм.";
    } else if (allyDps <= 4 && myP.dps >= 2 && allyTank >= 4) {
        buildFocus = "dps";
        focusBadge = "⚔️ Уклон в ДПС";
        focusReason = "У команды уже сильный фронтлайн — разгоняй урон по боссам (после 2 базовых слотов на выживание).";
    } else if (allyTank <= 2) {
        buildFocus = "tank";
        focusBadge = "🛡️ Больше выживания";
        focusReason = "Команда хрупкая — добирай HP, уклонение и сейв-реликвии, чтобы не вайпаться на боссах.";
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
        auto p = GetHeroProfile(db, hid);
        std::string tLbl;
        int tBonus = 0;
        if (metaTiers.contains(hid)) {
            tLbl = metaTiers[hid].value("label", "");
            tBonus = metaTiers[hid].value("score", 0);
        }
        std::string pref = tLbl.empty() ? "" : ("[" + tLbl + "] ");
        int sc = tBonus;
        std::string why = pref + p.role;
        if (needTank && p.tank >= 3) {
            sc += 65 + p.aoe * 4 + p.dps * 3;
            why = pref + "Закроет фронт (" + p.role + ")";
        } else if (needDps && (p.dps >= 3 || (p.dps >= 2 && p.aoe >= 3 && p.tank == 0))) {
            sc += 60 + p.dps * 5 + p.aoe * 4 + p.tank * 2;
            why = pref + "Урон по боссам (" + p.role + ")";
        } else if (needSup && p.sup >= 3) {
            sc += 55 + p.aoe * 3;
            why = pref + "Хил и сейв команды (" + p.role + ")";
        } else {
            sc += p.tank * 5 + p.dps * 6 + p.aoe * 4 + p.sup * 3;
        }
        recs.push_back({sc, hid, why});
    }
    std::sort(recs.begin(), recs.end(), [](const Rec& a, const Rec& b) { return a.sc > b.sc; });
    json recJson = json::array();
    for (size_t i = 0; i < recs.size() && i < 3; i++) {
        const auto* h = db.FindHero(recs[i].hid);
        recJson.push_back({
            {"id", recs[i].hid},
            {"name_ru", h ? h->value("name_ru", recs[i].hid) : recs[i].hid},
            {"cdn_image", (h && h->contains("cdn_image")) ? (*h)["cdn_image"] : json(nullptr)},
            {"reason", recs[i].why},
        });
    }

    json alliesDet = json::array();
    for (const auto& a : cleanAllies) {
        const auto* h = db.FindHero(a);
        alliesDet.push_back({
            {"id", a},
            {"name_ru", h ? h->value("name_ru", a) : a},
            {"cdn_image", (h && h->contains("cdn_image")) ? (*h)["cdn_image"] : json(nullptr)},
            {"role", GetHeroProfile(db, a).role},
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
                     const std::string& buildFocus, bool skillPointReady) {
    const json* hero = db.FindHero(heroId);
    if (!hero || !hero->contains("abilities") || !(*hero)["abilities"].is_array() || (*hero)["abilities"].size() < 4)
        return nullptr;

    int levels[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4 && i < (int)skillLevels.size(); i++) levels[i] = std::max(0, skillLevels[i]);
    int totalPts = levels[0] + levels[1] + levels[2] + levels[3];

    auto keyIdx = [](const std::string& k) -> int {
        if (k == "Q") return 0;
        if (k == "W") return 1;
        if (k == "E") return 2;
        return 3;
    };

    std::vector<std::string> maxOrder = {"Q", "W", "E"};
    std::vector<std::string> onePtEarly = {"Q", "W", "E"};
    json reasons = {
        {"Q", "Основная способность для зачистки волн"},
        {"W", "Усиливает темп и урон в PvE"},
        {"E", "Ключевая пассивка/поддержка на скейл"},
        {"R", "Ультимейт — качай сразу, как открывается"},
    };
    if (db.rules.contains("hero_skill_plans") && db.rules["hero_skill_plans"].contains(heroId)) {
        const auto& pl = db.rules["hero_skill_plans"][heroId];
        auto mo = JsonStrVec(pl, buildFocus.c_str());
        if (mo.empty()) mo = JsonStrVec(pl, "balanced");
        if (!mo.empty()) maxOrder = mo;
        auto ope = JsonStrVec(pl, "one_point_early");
        if (!ope.empty()) onePtEarly = ope;
        if (pl.contains("reasons") && pl["reasons"].is_object()) reasons = pl["reasons"];
    }

    static const char* kKeys[4] = {"Q", "W", "E", "R"};
    json abStatus = json::array();
    bool allMaxed = true;
    for (int i = 0; i < 4; i++) {
        const auto& ab = (*hero)["abilities"][i];
        int mx = ab.value("max_level", i == 3 ? 3 : 4);
        int rk = std::min(mx, levels[i]);
        if (rk < mx) allMaxed = false;
        abStatus.push_back({
            {"id", ab.value("id", "")},
            {"key", ab.value("key", kKeys[i])},
            {"name_ru", ab.value("name_ru", ab.value("id", ""))},
            {"cdn_image", ab.contains("cdn_image") ? ab["cdn_image"] : json(nullptr)},
            {"rank", rk},
            {"max", mx},
        });
    }

    std::string orderSum = "R > " + maxOrder[0] + " > " + maxOrder[std::min<size_t>(1, maxOrder.size() - 1)] +
                           " > " + maxOrder[std::min<size_t>(2, maxOrder.size() - 1)];
    if (allMaxed) {
        return {
            {"all_maxed", true}, {"skill_point_ready", skillPointReady}, {"next_key", nullptr},
            {"next_ability", nullptr},
            {"reason", "Все 4 основные способности уже на максимуме — бери таланты или плюсы к статам."},
            {"order_summary", orderSum}, {"abilities", abStatus}, {"hero_level_est", std::max(15, totalPts)},
        };
    }

    int nextLvl = totalPts + 1;
    int rRank = abStatus[3]["rank"].get<int>();
    int rMax = abStatus[3]["max"].get<int>();
    bool rAllowed = (rRank == 0 && nextLvl >= 6) || (rRank == 1 && nextLvl >= 12) || (rRank == 2 && nextLvl >= 15);
    int basicCap = std::min(4, (nextLvl + 1) / 2);

    std::string chosenKey;
    if (rAllowed && rRank < rMax) {
        chosenKey = "R";
    } else {
        if (nextLvl <= 4) {
            for (const auto& k : onePtEarly) {
                if (abStatus[keyIdx(k)]["rank"].get<int>() == 0) { chosenKey = k; break; }
            }
        }
        if (chosenKey.empty()) {
            for (const auto& k : maxOrder) {
                int idx = keyIdx(k);
                if (abStatus[idx]["rank"].get<int>() < std::min(abStatus[idx]["max"].get<int>(), basicCap)) {
                    chosenKey = k; break;
                }
            }
        }
        if (chosenKey.empty()) {
            for (const auto& k : maxOrder) {
                int idx = keyIdx(k);
                if (abStatus[idx]["rank"].get<int>() < abStatus[idx]["max"].get<int>()) { chosenKey = k; break; }
            }
            if (chosenKey.empty() && rRank < rMax) chosenKey = "R";
        }
    }

    int ci = chosenKey.empty() ? 0 : keyIdx(chosenKey);
    const json& chosenAb = abStatus[ci];
    std::string ck = chosenAb["key"].get<std::string>();
    int nextRank = std::min(chosenAb["max"].get<int>(), chosenAb["rank"].get<int>() + 1);

    return {
        {"all_maxed", false},
        {"skill_point_ready", skillPointReady},
        {"next_key", ck},
        {"next_rank", nextRank},
        {"next_ability", chosenAb},
        {"reason", reasons.value(ck, "Лучший прирост силы на текущем уровне.")},
        {"order_summary", orderSum},
        {"abilities", abStatus},
        {"hero_level_est", std::max(1, totalPts + (skillPointReady ? 1 : 0))},
    };
}

// --- Full Local Advice Dispatcher ---

json BuildLocalAdvice(const LocalDetection& det, const GameDatabase& db, const json& runState,
                      const std::string& scanId, const std::string& captureSource,
                      int capW, int capH, bool hasSavedImage) {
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

    json draftAnalysis = AnalyzeDraft(db, heroId, mergedAllies);
    std::string buildFocus = draftAnalysis.value("build_focus", "balanced");

    int gold = det.gold >= 0 ? det.gold : (runState.contains("gold") && runState["gold"].is_number_integer() ? runState["gold"].get<int>() : -1);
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

    json targetBuild = BuildTarget6Slots(db, heroId, inventory, runState, det.shop_columns, buildFocus, ownedSouvs);
    std::vector<std::string> targetIds;
    for (const auto& s : targetBuild) if (s.contains("id") && s["id"].is_string()) targetIds.push_back(s["id"].get<std::string>());
    std::unordered_set<std::string> targetSet(targetIds.begin(), targetIds.end());

    json tbPlan = db.ComputeWishlistPlan(targetIds, inventory, heroId);
    json tbWatch = tbPlan.value("watch_map", json::object());
    json wishPlan = db.ComputeWishlistPlan(wishlistItems, inventory, heroId);
    json wishWatch = wishPlan.value("watch_map", json::object());

    json skillAdvice = AdviseNextSkill(db, heroId, det.skill_levels, buildFocus, det.skill_point_ready);
    const json* hero = db.FindHero(heroId);
    std::string heroName = hero ? hero->value("name_ru", heroId) : "Герой";

    std::vector<std::string> antNames;
    for (const auto& s : targetBuild) if (s.value("is_antique", false) && antNames.size() < 3) antNames.push_back(s.value("name_ru", ""));
    if (antNames.empty()) {
        for (size_t i = 0; i < targetBuild.size() && i < 3; i++) antNames.push_back(targetBuild[i].value("name_ru", ""));
    }
    std::string longTermPlan = draftAnalysis.value("focus_badge", "") + ": " + JoinComma(antNames) + ". " +
        (ownedSouvs.size() == 1
             ? ("Надет " + db.SouvenirName(ownedSouvs[0]) + " — не разбавляй пул, лови примочки именно на него!")
             : draftAnalysis.value("focus_reason", ""));

    std::vector<std::string> targetSouvs;
    for (size_t i = 0; i < ownedSouvs.size() && i < 2; i++) targetSouvs.push_back(db.SouvenirName(ownedSouvs[i]));
    if (ownedSouvs.size() == 1) {
        int totA = 0;
        std::vector<std::string> augLines;
        FormatOwnedSouvenirAugments(db, ownedSouvs, totA, augLines);
        if (totA > 0 && !augLines.empty()) targetSouvs.push_back("Примочка: " + augLines[0]);
    }
    if (hero) {
        std::vector<std::string> prioSouvs;
        if (db.rules.contains("hero_s_tier_souvenirs") && db.rules["hero_s_tier_souvenirs"].contains(heroId))
            for (const auto& x : db.rules["hero_s_tier_souvenirs"][heroId]) prioSouvs.push_back(x.get<std::string>());
        for (const auto& x : hero->value("pool_souvenirs", json::array())) prioSouvs.push_back(x.get<std::string>());
        for (const auto& sid : prioSouvs) {
            if (!db.FindSouvenir(sid)) continue;
            std::string nm = db.SouvenirName(sid);
            if (std::find(targetSouvs.begin(), targetSouvs.end(), nm) == targetSouvs.end() && targetSouvs.size() < 3)
                targetSouvs.push_back(nm);
        }
    }

    std::unordered_set<std::string> heroPoolSet;
    if (hero) {
        for (const auto& x : hero->value("pool_antiques", json::array())) heroPoolSet.insert(x.get<std::string>());
        for (const auto& x : hero->value("pool_items", json::array())) heroPoolSet.insert(x.get<std::string>());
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
        std::unordered_set<std::string> unownedWishSet, unownedTargetSet;
        std::vector<std::string> prefChainTargets;
        for (const auto& w : wishlistItems) {
            if (!invSet.count(w)) { unownedWishSet.insert(w); prefChainTargets.push_back(w); }
        }
        for (const auto& t : targetIds) {
            if (!invSet.count(t)) { unownedTargetSet.insert(t); prefChainTargets.push_back(t); }
        }

        bool isMeleeFront = GetHeroProfile(db, heroId).tank >= 2;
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
                if (c < bestSellRank) { bestSellRank = c; bestSellName = db.ItemName(iid); }
            } else if (!isCoreGoal && !isNeededComp && c > 0 && c <= 2600) {
                int rank = 3000 + c;
                if (rank < bestSellRank) { bestSellRank = rank; bestSellName = db.ItemName(iid); }
            }
        }
        std::vector<std::pair<int, json>> scored;
        std::unordered_set<std::string> seenIds;

        auto scoreItem = [&](const std::string& iid, const std::string& kind, bool isLto,
                             const DetectedShopComponent* cm, const std::string& parentTarget,
                             int parentOwned, int parentMissing,
                             bool parentTargetOwned, bool compNeededForParent) {
            if (iid.empty() || !db.FindItem(iid) || seenIds.count(iid)) return;
            if (cm && cm->owned_dimmed) return;
            seenIds.insert(iid);
            const auto& it = *db.FindItem(iid);
            int baseCost = it.value("total_cost", 0);
            bool hasAnyDisc = isLto || (cm && cm->has_discount);
            int estPrice = hasAnyDisc ? (int)(baseCost * 0.78) : baseCost;
            if (cm && cm->price_markup) estPrice = (int)(estPrice * 1.35);

            if (banned.count(iid)) {
                scored.push_back({-100, {
                    {"name", it.value("name_ru", iid)}, {"kind", kind}, {"verdict", "SKIP"},
                    {"priority_rank", 99}, {"price", estPrice},
                    {"reason", "В бан-листе PvE-меты (BKB / блинк / скрыт тобой)."},
                    {"builds_into", json::array()}, {"matched_id", iid},
                    {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                    {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
                }});
                return;
            }

            // Strictly use recipe-aware watch maps (which already subtract owned items & owned sub-components!)
            std::vector<std::string> buildsWish, buildsTb;
            if (wishWatch.contains(iid)) {
                for (const auto& t : wishWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (tid != iid && !invSet.count(tid)) buildsWish.push_back(db.ItemName(tid));
                }
            }
            if (tbWatch.contains(iid)) {
                for (const auto& t : tbWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (tid != iid && !invSet.count(tid)) buildsTb.push_back(db.ItemName(tid));
                }
            }
            std::vector<std::string> buildsDisp = buildsWish;
            for (const auto& x : buildsTb) if (std::find(buildsDisp.begin(), buildsDisp.end(), x) == buildsDisp.end()) buildsDisp.push_back(x);

            bool alreadyOwnItem = invSet.count(iid) > 0;
            bool inWish = unownedWishSet.count(iid) > 0;
            bool inTb = unownedTargetSet.count(iid) > 0;
            bool neededForAnyGoal = inWish || inTb || !buildsWish.empty() || !buildsTb.empty();

            // Never recommend buying an item/component already owned or for an already-completed item (unless needed by another unowned goal)!
            if (!neededForAnyGoal) {
                std::string dupReason;
                if (alreadyOwnItem) {
                    dupReason = "Этот предмет уже есть в инвентаре.";
                } else if (parentTargetOwned) {
                    dupReason = db.ItemName(parentTarget) + " уже собран в инвентаре — повторно не нужен.";
                } else if (!parentTarget.empty() && !compNeededForParent) {
                    dupReason = "Этот компонент для " + db.ItemName(parentTarget) + " уже есть в инвентаре.";
                } else if ((hasAnyBoot && db.boot_items.count(iid)) ||
                           (hasCompletedBoot && !parentTarget.empty() && db.boot_items.count(parentTarget))) {
                    dupReason = "Ботинок уже есть в инвентаре — второй не нужен.";
                }
                if (!dupReason.empty()) {
                    scored.push_back({-45, {
                        {"name", it.value("name_ru", iid)}, {"kind", kind}, {"verdict", "SKIP"},
                        {"priority_rank", 99}, {"price", estPrice}, {"reason", dupReason},
                        {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                        {"benefit_short", "Уже есть"}, {"matched_id", iid},
                        {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                        {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
                    }});
                    return;
                }
            }

            int pts = 0;
            std::vector<std::string> reasons;
            if (inWish) { pts += 110; reasons.push_back("Прямо из твоего Wishlist"); }
            else if (inTb) { pts += 90; reasons.push_back("Ключевой слот итоговой 6-слотовой сборки"); }

            bool parentUseful = !parentTarget.empty() && !parentTargetOwned && compNeededForParent;
            if (!buildsWish.empty()) {
                pts += 85;
                if (parentOwned == 0 && estPrice <= 2400) {
                    pts += 10;
                    reasons.push_back("Нужный компонент для " + JoinComma(buildsWish, 2) + " + сидит лавку под этот рецепт!");
                } else {
                    reasons.push_back("Нужный компонент для " + JoinComma(buildsWish, 2));
                }
            } else if (!buildsTb.empty()) {
                pts += 68;
                if (parentUseful && unownedTargetSet.count(parentTarget) && parentOwned >= 1 && parentMissing <= 2) {
                    pts += 22;
                    reasons.push_back("Сразу дособирает " + db.ItemName(parentTarget) + " (часть компонентов уже есть!)");
                } else if (parentOwned == 0 && estPrice <= 2400) {
                    pts += 10;
                    reasons.push_back("Идёт в " + JoinComma(buildsTb, 2) + " + подкручивает (сидит) будущие лавки!");
                } else {
                    reasons.push_back("Идёт в целевую сборку (" + JoinComma(buildsTb, 2) + ")");
                }
            }

            // Survival-first PvE rule (never penalize a component that builds into ANY survival core item in target build/wishlist or current column!)
            bool buildsSurvivalParent = parentUseful && db.survival_core_items.count(parentTarget) > 0;
            bool buildsSurvivalGoal = buildsSurvivalParent;
            if (!buildsSurvivalGoal && tbWatch.contains(iid)) {
                for (const auto& t : tbWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (!invSet.count(tid) && db.survival_core_items.count(tid)) { buildsSurvivalGoal = true; break; }
                }
            }
            if (!buildsSurvivalGoal && wishWatch.contains(iid)) {
                for (const auto& t : wishWatch[iid]) {
                    std::string tid = t.get<std::string>();
                    if (!invSet.count(tid) && db.survival_core_items.count(tid)) { buildsSurvivalGoal = true; break; }
                }
            }
            if (ownedSurvCnt < 2) {
                if ((db.early_survival_components.count(iid) || db.survival_core_items.count(iid)) &&
                    (pts >= 40 || (isMeleeFront && buildsSurvivalGoal))) {
                    pts += 20;
                    if (reasons.empty()) reasons.push_back("Даёт ранние HP/броню/вампиризм для выживания");
                } else if (isMeleeFront && !buildsSurvivalGoal &&
                           (db.glass_cannon_early_traps.count(iid) || (parentUseful && db.glass_cannon_early_traps.count(parentTarget)))) {
                    pts -= 28;
                    reasons.insert(reasons.begin(), "Без HP/брони — сначала добери выживаемость (Ristul's / Giant's Ring / Assault)");
                }
            }

            // Late-game mid-tier filler suppression: once you already own 3+ core slots (>=3500g),
            // don't waste slots/gold on cheap <2600g midgame items (like Vampire Fangs) that aren't in target build!
            int parentCost = 0;
            if (parentUseful) {
                if (const json* po = db.FindItem(parentTarget)) parentCost = po->value("total_cost", 0);
            }
            bool isLateMidFiller = (ownedLateCoreCnt >= 3 && !neededForAnyGoal &&
                                    ((parentUseful && parentCost > 0 && parentCost < 2600) || (isLto && baseCost > 0 && baseCost < 2600)));
            if (isLateMidFiller) {
                pts -= 40;
            }

            // 22% Discount-first economy rule
            bool isCursed = cm && cm->has_curse;
            bool buildsIntoPool = false;
            if (it.contains("builds_into") && it["builds_into"].is_array()) {
                for (const auto& p : it["builds_into"]) {
                    std::string pid = p.get<std::string>();
                    if (!invSet.count(pid) && heroPoolSet.count(pid)) { buildsIntoPool = true; break; }
                }
            }
            bool heroUseful = heroPoolSet.count(iid) || db.survival_core_items.count(iid) ||
                              db.early_survival_components.count(iid) ||
                              (parentUseful && (heroPoolSet.count(parentTarget) || db.survival_core_items.count(parentTarget))) ||
                              buildsIntoPool;

            if (isLto) {
                if (iid == "item_aghanims_shard") {
                    pts += 100;
                    reasons.insert(reasons.begin(), "🏷️ Скидка 22% — Aghanim's Shard (нельзя закрепить, бери сейчас!)");
                } else if (pts >= 40) {
                    pts += 40;
                    reasons.insert(reasons.begin(), "🏷️ СКИДКА 22% (ограниченное предложение) — бери прямо сейчас, пока дёшево!");
                } else if (heroUseful && !isCursed && (!isMeleeFront || db.survival_core_items.count(iid) || ownedSurvCnt >= 2)) {
                    pts += 62;
                    reasons.insert(reasons.begin(), "🏷️ Скидка 22% (ограниченное предложение) — сильный слот под героя, сэкономит золото!");
                } else {
                    pts += 12;
                    reasons.push_back("Ограниченное предложение со скидкой 22%, но не подходит герою");
                }
            }

            if (cm) {
                if (cm->has_discount && !isCursed) {
                    if (pts >= 40) {
                        pts += 35;
                        reasons.insert(reasons.begin(), "🏷️ СКИДКА 22% — забирай сейчас, пока дёшево!");
                    } else if (heroUseful && (!isMeleeFront || db.early_survival_components.count(iid) ||
                                              db.survival_core_items.count(iid) || (parentUseful && db.survival_core_items.count(parentTarget)) || ownedSurvCnt >= 2)) {
                        if (parentUseful && parentOwned >= 1) {
                            pts += 66;
                            reasons.insert(reasons.begin(), "🏷️ Скидка 22% — сразу дособирает " + db.ItemName(parentTarget) + " со скидкой!");
                        } else {
                            pts += 54;
                            std::string hint = parentUseful ? db.ItemName(parentTarget) : "сборку";
                            reasons.insert(reasons.begin(), "🏷️ Скидка 22% — выгодно забрать сейчас под " + hint + "!");
                        }
                    } else {
                        pts += 22;
                        reasons.push_back("Со скидкой 22% (но не входит в приоритетную сборку)");
                    }
                } else if (cm->has_discount && isCursed) {
                    pts += 12;
                    reasons.push_back("Со скидкой 22%");
                }
                if (cm->has_augment) {
                    if (pts >= 50) {
                        std::string tr = cm->augment_tier == "rare" ? "редкая" : (cm->augment_tier == "uncommon" ? "необычная" : (cm->augment_tier == "common" ? "обычная" : ""));
                        if (cm->augment_tier == "rare") pts += 18;
                        else if (cm->price_markup && !cm->has_discount) pts += 2;
                        else pts += 10;
                        reasons.push_back(tr.empty() ? "Встроенная примочка" : ("Встроенная примочка (" + tr + ")"));
                    } else if (cm->price_markup) {
                        pts -= 18;
                        reasons.push_back("Переплата за встроенную примочку");
                    }
                }
                if (cm->has_curse) {
                    pts -= 42;
                    reasons.push_back("⚠️ Красное проклятие («Жуткая») — проверь дебафф!");
                }
            }

            bool mergesSlot = parentUseful && !banned.count(parentTarget) && parentOwned >= 1;
            if (!mergesSlot && !alreadyOwnItem && it.contains("recipe") && it["recipe"].is_object() &&
                it["recipe"].contains("variants") && !it["recipe"]["variants"].empty()) {
                for (const auto& c : it["recipe"]["variants"][0]) {
                    if (invSet.count(c.get<std::string>())) { mergesSlot = true; break; }
                }
            }
            if (mergesSlot && pts >= 40 && !(parentUseful && parentOwned >= 1 && parentMissing <= 2)) {
                pts += 12;
                reasons.push_back("Объединяет компоненты из инвентаря");
            }
            if (invFull && !mergesSlot && pts > 0) {
                pts -= hasAnyDisc ? 14 : 25;
                if (!bestSellName.empty()) {
                    reasons.push_back("Слоты 6/6 — можно продать " + bestSellName);
                } else {
                    reasons.push_back("Слоты 6/6 забиты — нужно место");
                }
            }
            bool affordable = (gold < 0) || (gold >= estPrice);
            if (!affordable && pts > 30) {
                pts -= 20;
                reasons.push_back("Пока не хватает " + std::to_string(estPrice - gold) + "g (можно закрепить 📌)");
            }

            std::string verdict = (pts >= 75 && affordable) ? "MUST_BUY"
                                : (pts >= 50 && affordable) ? "BUY"
                                : (pts >= 35) ? "CONSIDER" : "SKIP";
            if (verdict == "SKIP" && reasons.empty()) reasons.push_back("Не входит в итоговую сборку — не трать золото.");

            json chain = BuildUpgradeChain(db, iid, prefChainTargets);
            if (chain.empty() && parentUseful && db.FindItem(parentTarget) && parentTarget != iid)
                chain = BuildUpgradeChain(db, iid, {parentTarget});
            std::string benefitId = !chain.empty() ? chain.back().value("id", iid) : iid;
            std::string reasonStr;
            for (size_t i = 0; i < reasons.size() && i < 2; i++) {
                if (i) reasonStr += ". ";
                reasonStr += reasons[i];
            }
            if (!reasonStr.empty() && reasonStr.back() != '.' && reasonStr.back() != '!') reasonStr += ".";

            scored.push_back({pts, {
                {"name", it.value("name_ru", iid)}, {"kind", kind}, {"verdict", verdict},
                {"priority_rank", 1}, {"price", estPrice}, {"reason", reasonStr},
                {"builds_into", buildsDisp}, {"upgrade_chain", chain},
                {"benefit_short", db.InferItemRole(benefitId)}, {"matched_id", iid},
                {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                {"is_wishlist_direct", inWish}, {"builds_into_wishlist", buildsWish},
            }});
        };

        // 1. +1 Life urgency
        if (lives == 1 && det.shop_can_buy_life) {
            bool canAff = (gold < 0) || (gold >= 595);
            scored.push_back({canAff ? 105 : 55, {
                {"name", "+1 жизнь"}, {"kind", "other"}, {"verdict", canAff ? "MUST_BUY" : "CONSIDER"},
                {"priority_rank", 1}, {"price", 595},
                {"reason", "Осталась 1 жизнь — страховка забега приоритетнее всего."},
                {"builds_into", json::array()}, {"matched_id", nullptr}, {"cdn_image", nullptr},
                {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
            }});
        }

        // 2. LTO
        if (!det.shop_lto_id.empty()) {
            if (det.shop_lto_kind == "souvenir" && db.FindSouvenir(det.shop_lto_id)) {
                const auto& s = *db.FindSouvenir(det.shop_lto_id);
                bool already = std::find(ownedSouvs.begin(), ownedSouvs.end(), det.shop_lto_id) != ownedSouvs.end();
                bool inWish = wishlistSouvs.count(det.shop_lto_id) > 0;
                bool inHeroS = heroSTierSouvs.count(det.shop_lto_id) > 0;
                bool inHeroPool = false;
                if (hero) for (const auto& x : hero->value("pool_souvenirs", json::array())) if (x.get<std::string>() == det.shop_lto_id) inHeroPool = true;
                int pts = 24;
                std::string rsn = "Ограниченный сувенир со скидкой 22% — не разбавляй пул, лучше вложись в кор-артефакты.";
                if (already) { pts = -40; rsn = "Этот сувенир уже надет."; }
                else if (inWish) { pts = 95; rsn = "Сувенир из твоего Wishlist со скидкой 22% (ограниченное предложение)!"; }
                else if (inHeroS) { pts = ownedSouvs.empty() ? 92 : 72; rsn = "S-тир сигнатурный сувенир героя со скидкой 22%!"; }
                else if (univSouvs.contains(det.shop_lto_id)) {
                    int up = univSouvs[det.shop_lto_id].value("pts", 20);
                    pts = 56 + up - (!ownedSouvs.empty() && up < 36 ? 12 : 0);
                    rsn = "Скидка 22% — " + univSouvs[det.shop_lto_id].value("tag", "");
                } else if (inHeroPool) {
                    pts = 48 - (!ownedSouvs.empty() ? 14 : 0);
                    rsn = "Профильный сувенир со скидкой 22%.";
                }
                scored.push_back({pts, {
                    {"name", s.value("name_ru", det.shop_lto_id)}, {"kind", "souvenir"},
                    {"verdict", pts >= 78 ? "MUST_BUY" : (pts >= 62 ? "BUY" : (pts >= 44 ? "CONSIDER" : "SKIP"))},
                    {"priority_rank", 1}, {"price", nullptr}, {"reason", rsn},
                    {"builds_into", json::array()}, {"matched_id", det.shop_lto_id},
                    {"cdn_image", s.contains("cdn_image") ? s["cdn_image"] : json(nullptr)},
                    {"is_wishlist_direct", inWish}, {"builds_into_wishlist", json::array()},
                }});
            } else if (det.shop_lto_kind == "augment") {
                bool isLeg = (det.shop_lto_id == "evt_random_augment_legendary");
                bool isRare = (det.shop_lto_id == "evt_random_augment_rare");
                std::string nm = isLeg ? "Легендарная случайная примочка" : (isRare ? "Редкая случайная примочка" : "Случайная примочка");
                int pts = isLeg ? 92 : (isRare ? 76 : 58);
                std::string rsn = "🏷️ Скидка 22% (ограниченное предложение) — " +
                                  std::string(isLeg ? "легендарная случайная примочка, бери если хватает на кор!"
                                                    : (isRare ? "редкая случайная примочка со скидкой 22%."
                                                              : "случайная примочка со скидкой 22%."));
                scored.push_back({pts, {
                    {"name", nm}, {"kind", "augment"},
                    {"verdict", pts >= 75 ? "MUST_BUY" : (pts >= 55 ? "BUY" : "CONSIDER")},
                    {"priority_rank", 1}, {"price", nullptr}, {"reason", rsn},
                    {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                    {"benefit_short", "Случайная примочка со скидкой"}, {"matched_id", nullptr},
                    {"cdn_image", "/icons/events/" + det.shop_lto_id + ".png"},
                    {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
                }});
            } else {
                scoreItem(det.shop_lto_id, "item", true, nullptr, "", 0, 99, false, true);
            }
        }

        // 3. Shop columns (with full recipe-tree inventory check for each column target!)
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
            std::vector<std::string> missing_comp_ids;
        };
        std::vector<ColMeta> colMetas;

        for (const auto& col : det.shop_columns) {
            const json* ti = db.FindItem(col.target_id);
            bool colOwned = invSet.count(col.target_id) > 0;
            json colPlan = ti ? db.ComputeWishlistPlan({col.target_id}, inventory, heroId) : json::object();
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
            cm.is_boot_dup = hasCompletedBoot && db.boot_items.count(col.target_id) > 0 && !colOwned && !unownedWishSet.count(col.target_id);
            cm.in_wish = unownedWishSet.count(col.target_id) > 0 || wishWatch.contains(col.target_id);
            cm.in_tb = unownedTargetSet.count(col.target_id) > 0 || tbWatch.contains(col.target_id);
            cm.in_pool = heroPoolSet.count(col.target_id) > 0 || db.survival_core_items.count(col.target_id) > 0;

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
                    if (c.has_discount) p = (int)(p * 0.78);
                    if (c.price_markup) p = (int)(p * 1.35);
                    if (p > 0 && p < cm.min_miss_price) cm.min_miss_price = p;
                    if (!c.has_curse && (c.has_discount || (c.has_augment && c.augment_tier == "rare"))) cm.has_great_deal = true;
                }
            }
            cm.owned_c = ownedC;
            cm.miss_c = missC;
            colMetas.push_back(std::move(cm));

            if (ti && !colOwned && (banned.count(col.target_id) || (col.components.empty() && (unownedWishSet.count(col.target_id) || unownedTargetSet.count(col.target_id))))) {
                scoreItem(col.target_id, ti->value("is_antique", false) ? "antique" : "item", false, nullptr, "", ownedC, missC, false, true);
            }
            for (const auto& comp : col.components) {
                bool neededForCol = !colOwned && (colWatch.empty() || colWatch.contains(comp.item_id));
                scoreItem(comp.item_id, "component", false, &comp, col.target_id, ownedC, missC, colOwned, neededForCol);
            }
        }

        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<json> buyable, considerable;
        std::unordered_set<std::string> boughtIdsNow;
        int spendNow = 0;
        for (size_t i = 0; i < scored.size() && i < 6; i++) {
            auto obj = scored[i].second;
            obj["priority_rank"] = (int)(i + 1);
            std::string v = obj.value("verdict", "SKIP");
            if (v == "MUST_BUY" || v == "BUY") {
                buyable.push_back(obj);
                if (obj.contains("matched_id") && obj["matched_id"].is_string()) {
                    int pr = obj["price"].is_number_integer() ? obj["price"].get<int>() : 0;
                    if (gold < 0 || spendNow + pr <= gold) {
                        boughtIdsNow.insert(obj["matched_id"].get<std::string>());
                        spendNow += pr;
                    }
                }
            } else if (v == "CONSIDER") {
                considerable.push_back(obj);
            }
            offers.push_back(std::move(obj));
        }

        // 4. Smart Pin / Lock (📌 Закреп) Advisor per shop column!
        int goldAfterBuys = (gold >= 0) ? std::max(0, gold - spendNow) : -1;
        bool willReroll = buyable.empty() && gold >= 850;
        std::vector<std::pair<int, json>> pinScored;
        for (const auto& cm : colMetas) {
            const json* ti = db.FindItem(cm.target_id);
            if (!ti) continue;
            std::string tName = ti->value("name_ru", cm.target_id);
            json tImg = ti->contains("cdn_image") ? (*ti)["cdn_image"] : json(nullptr);

            // Count how many missing components remain in this column AFTER buying affordable picks this turn
            int leftoverMiss = 0;
            for (const auto& cid : cm.missing_comp_ids) {
                if (!boughtIdsNow.count(cid)) leftoverMiss++;
            }

            // Case A: Already pinned column that should be UNPINNED!
            if (cm.is_pinned && (cm.col_owned || cm.is_banned || cm.is_boot_dup ||
                                 (!cm.in_wish && !cm.in_tb && !(cm.owned_c >= 1 && cm.in_pool) && !cm.has_great_deal))) {
                std::string rsn = cm.col_owned
                                      ? "Уже собран в инвентаре — сними закреп 🔓, освободи колонку!"
                                      : (cm.is_banned
                                             ? "В бан-листе PvE (BKB/блинк) — сними закреп 🔓!"
                                             : (cm.is_boot_dup
                                                    ? "Финальный ботинок уже надет — сними закреп 🔓!"
                                                    : "Не входит в целевую сборку — сними закреп 🔓 ради новых товаров!"));
                pinScored.push_back({100, {
                    {"action", "UNPIN"}, {"col_index", cm.col_index}, {"item_id", cm.target_id},
                    {"name", tName}, {"cdn_image", tImg}, {"is_antique", cm.is_antique}, {"reason", rsn},
                }});
                continue;
            }

            if (cm.col_owned || cm.is_banned || cm.is_boot_dup) continue;
            if (leftoverMiss <= 0 && !cm.missing_comp_ids.empty()) continue;  // Already finishing all shown components this turn!

            bool wantCol = cm.in_wish || cm.in_tb || (cm.owned_c >= 1 && cm.in_pool);
            if (!wantCol) continue;

            bool cantAffordLeft = (goldAfterBuys >= 0 && cm.min_miss_price < (1 << 29) && cm.min_miss_price > goldAfterBuys);
            bool needPin = cm.in_wish || cm.in_tb || cm.is_antique || cm.has_great_deal || cantAffordLeft || invFull || willReroll || cm.owned_c >= 1;
            if (!needPin) continue;

            int pScore = (cm.in_wish ? 95 : (cm.in_tb ? 80 : 55)) + (cm.is_antique ? 18 : 0) + (cm.owned_c >= 1 ? 14 : 0) + (cm.has_great_deal ? 12 : 0);
            std::string act = cm.is_pinned ? "KEEP_PIN" : "PIN";
            std::string rsn;
            if (cm.is_pinned) {
                rsn = cm.is_antique ? "Реликвия уже закреплена 📌 — держи до полной сборки."
                                    : "Уже закреплена 📌 — отлично, доберёшь в следующей лавке.";
                pScore -= 25;  // Show actionable PIN / UNPIN first!
            } else if (cm.is_antique) {
                rsn = cantAffordLeft ? "Редкая целевая реликвия — закрепи 📌, пока копишь золото!"
                                     : (willReroll ? "Редкая целевая реликвия — закрепи 📌 перед рероллом!"
                                                   : "Редкая целевая реликвия — закрепи 📌, чтобы не потерять на следующем раунде.");
            } else if (cm.has_great_deal) {
                rsn = "В колонке скидка 22% / редкая примочка под твою сборку — закрепи 📌!";
            } else if (cm.owned_c >= 1) {
                rsn = "Часть компонентов уже куплена — закрепи 📌, чтобы спокойно дособрать слот.";
            } else if (invFull) {
                rsn = "Слоты 6/6 забиты — закрепи 📌 колонку, пока не объединишь слот.";
            } else if (willReroll) {
                rsn = "Нужный слот сборки — закрепи 📌 перед нажатием «Заменить товары»!";
            } else {
                rsn = cantAffordLeft ? "Ключевой слот итоговой сборки — закрепи 📌, пока копишь золото."
                                     : "Целевой слот сборки — закрепи 📌, чтобы добрать на следующем раунде.";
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
            int p0 = top["price"].is_number_integer() ? top["price"].get<int>() : 0;
            int p1 = (buyable.size() >= 2 && buyable[1]["price"].is_number_integer()) ? buyable[1]["price"].get<int>() : 0;
            if (buyable.size() >= 2 && (gold < 0 || gold >= p0 + p1)) {
                headline = "Бери " + top.value("name", "") + " и " + buyable[1].value("name", "");
            } else {
                headline = p0 > 0 ? ("Бери " + top.value("name", "") + " (" + std::to_string(p0) + "g)") : ("Бери " + top.value("name", ""));
            }
            summary = top.value("reason", "");
            rerollReason = "В лавке уже есть нужные предметы под твою сборку.";
            for (size_t i = 0; i < buyable.size() && i < 2; i++) nextSteps.push_back("Купи " + buyable[i].value("name", ""));
            if (!topPinName.empty()) nextSteps.push_back("📌 Закрепи колонку «" + topPinName + "» на следующий раунд.");
            if (!topUnpinName.empty()) nextSteps.push_back("🔓 Сними закреп с «" + topUnpinName + "».");
        } else if (gold >= 850) {
            actionMode = "REROLL_FIRST";
            headline = !topPinName.empty()
                           ? ("Закрепи 📌 " + topPinName + " и жми реролл")
                           : "Ничего не бери — жми реролл (Заменить товары)";
            summary = !topPinName.empty()
                          ? ("Сначала закрепи «" + topPinName + "», затем обнови остальные колонки (банк " + std::to_string(gold) + "g).")
                          : ("Текущая лавка не усиливает твои 6 целевых слотов. При банке " + std::to_string(gold) + "g выгоднее заменить товары.");
            shouldReroll = true;
            rerollReason = !topPinName.empty()
                               ? ("Закрепи «" + topPinName + "» и реролль остальные слоты.")
                               : "Нет сильных покупок под сборку, а с " + std::to_string(gold) + "g хватит и на реролл, и на покупку.";
            if (!topUnpinName.empty()) nextSteps.push_back("🔓 Сначала сними закреп с «" + topUnpinName + "».");
            if (!topPinName.empty()) nextSteps.push_back("📌 Закрепи колонку «" + topPinName + "» перед рероллом.");
            else if (!considerable.empty()) nextSteps.push_back("При желании закрепи 📌 " + considerable[0].value("name", "") + " перед рероллом.");
            nextSteps.push_back("Нажми «Заменить товары».");
        } else {
            actionMode = "SKIP_AND_SAVE";
            headline = !topPinName.empty()
                           ? ("Закрепи 📌 " + topPinName + (gold >= 0 ? (" и копи (" + std::to_string(gold) + "g)") : " и копи золото"))
                           : (gold >= 0 ? ("Ничего не покупай — копи золото (" + std::to_string(gold) + "g)") : "Ничего не покупай — копи золото");
            summary = !topPinName.empty()
                          ? ("Пока не хватает золота на «" + topPinName + "» — закрепи колонку и доберёшь после следующего зала!")
                          : "В лавке нет приоритетных компонентов под твою сборку. Золото переносится на следующий раунд.";
            rerollReason = "Небольшой запас золота — лучше сохранить его до следующей лавки.";
            if (!topPinName.empty()) nextSteps.push_back("📌 Закрепи колонку «" + topPinName + "» и переходи к следующему залу.");
            else nextSteps.push_back("Закрой лавку без покупок и переходи к следующему залу.");
            if (!topUnpinName.empty()) nextSteps.push_back("🔓 Сними закреп с «" + topUnpinName + "».");
        }
    } else if (det.screen_type == "souvenir_choice") {
        std::unordered_set<std::string> primSet;
        if (hero) for (const auto& x : hero->value("pool_souvenirs", json::array())) primSet.insert(x.get<std::string>());
        bool ownedHasDef = false;
        for (const auto& s : ownedSouvs) if (heroSTierSouvs.count(s) || univSouvs.contains(s)) ownedHasDef = true;
        int totAugs = 0;
        std::vector<std::string> augLines;
        FormatOwnedSouvenirAugments(db, ownedSouvs, totAugs, augLines);

        std::vector<std::pair<int, json>> scored;
        for (const auto& card : det.souvenir_cards) {
            if (card.kind == "random_souvenir_augment" || card.kind == "random_souvenir_augment_rare" || card.kind == "random_souvenir_augment_legendary") {
                bool isLeg = (card.kind == "random_souvenir_augment_legendary");
                bool isRare = (card.kind == "random_souvenir_augment_rare");
                std::string tierLbl = isLeg ? "Легендарная" : (isRare ? "Редкая" : "Случайная");
                std::string icoUrl = isLeg ? "/icons/events/evt_random_augment_legendary.png"
                                           : (isRare ? "/icons/events/evt_random_augment_rare.png" : "/icons/events/evt_random_augment.png");
                int tBonus = isLeg ? 20 : (isRare ? 8 : -4);
                int pts = 56 + tBonus;
                std::string rsn;
                if (ownedSouvs.size() == 1 && totAugs >= 1) {
                    pts = (ownedHasDef ? 142 : 132) + tBonus;
                    int ch = std::max(1, (int)std::lround(100.0 / totAugs));
                    rsn = "100% на твой единственный сувенир (" + augLines[0] + " — шанс " + std::to_string(ch) + "%!). По мете качай 1 топ-сувенир!";
                } else if (ownedSouvs.size() >= 2 && ownedSouvs.size() <= 3 && totAugs >= 1) {
                    pts = 90 + tBonus;
                    rsn = "Роллит строго на твои " + std::to_string(ownedSouvs.size()) + " сувенира (" + JoinComma(augLines, 2) + ").";
                } else if (ownedSouvs.empty()) {
                    pts = -50;
                    rsn = "У тебя ещё нет сувениров — сначала возьми сувенир.";
                } else {
                    rsn = "Усилит один из твоих " + std::to_string(ownedSouvs.size()) + " сувениров.";
                }
                if (card.has_curse) { pts -= 8; rsn += " (Есть небольшой красный дебафф.)"; }
                scored.push_back({pts, {
                    {"name", tierLbl + " примочка для сувенира"}, {"kind", "augment"},
                    {"verdict", pts >= 90 ? "MUST_BUY" : (pts >= 60 ? "BUY" : "SKIP")},
                    {"priority_rank", 1}, {"price", nullptr}, {"reason", rsn},
                    {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                    {"benefit_short", (ownedSouvs.size() == 1 && !augLines.empty()) ? augLines[0] : "Усилит надетый сувенир"},
                    {"matched_id", nullptr}, {"cdn_image", icoUrl},
                    {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
                }});
            } else if (card.kind == "souvenir" && db.FindSouvenir(card.souvenir_id)) {
                const auto& s = *db.FindSouvenir(card.souvenir_id);
                int pts = 42;
                std::vector<std::string> rsns;
                std::string btag;
                if (wishlistSouvs.count(card.souvenir_id)) { pts += 90; rsns.push_back("Из твоего Wishlist сувениров"); }
                if (heroSTierSouvs.count(card.souvenir_id)) {
                    pts += (card.souvenir_id == heroFirstSTierSouv ? 52 : 42);
                    rsns.push_back("S+ сигнатурный сувенир героя — строй билд и стакай примочки в него!");
                    btag = "S+ билд-определяющий сувенир героя";
                } else if (univSouvs.contains(card.souvenir_id)) {
                    int up = univSouvs[card.souvenir_id].value("pts", 20);
                    std::string ut = univSouvs[card.souvenir_id].value("tag", "");
                    pts += up; rsns.push_back(ut); btag = ut;
                } else if (primSet.count(card.souvenir_id)) {
                    pts += 22; rsns.push_back("Родной сувенир героя");
                }
                if (s.contains("augments") && s["augments"].is_array() && !s["augments"].empty()) pts += 8;
                bool isElite = wishlistSouvs.count(card.souvenir_id) || heroSTierSouvs.count(card.souvenir_id) ||
                               (univSouvs.contains(card.souvenir_id) && univSouvs[card.souvenir_id].value("pts", 0) >= 34);
                if (!ownedSouvs.empty() && ownedHasDef && !isElite) {
                    pts -= 22;
                    rsns.insert(rsns.begin(), "Разбавит пул примочек для " + db.SouvenirName(ownedSouvs[0]));
                }
                if (card.has_curse) pts -= 12;
                std::string dshort = s.value("description_ru", s.value("description_en", ""));
                for (char& c : dshort) if (c == '\n') c = ' ';
                dshort = TruncateUtf8(dshort, 160);
                if (!dshort.empty() && rsns.size() < 2) rsns.push_back(dshort);
                scored.push_back({pts, {
                    {"name", s.value("name_ru", card.souvenir_id)}, {"kind", "souvenir"}, {"verdict", "BUY"},
                    {"priority_rank", 1}, {"price", nullptr}, {"reason", JoinComma(rsns, 2)},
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
            obj["verdict"] = (i == 0 && scored[i].first >= 60) ? "MUST_BUY" : ((i == 1 && scored[i].first >= 40) ? "CONSIDER" : "SKIP");
            offers.push_back(std::move(obj));
        }
        actionMode = "PICK_CARD";
        if (!offers.empty()) {
            topPick = offers[0]["name"];
            headline = "Бери: " + offers[0].value("name", "");
            summary = offers[0].value("reason", "");
            nextSteps.push_back("Выбери " + offers[0].value("name", ""));
        } else {
            headline = "Выбери награду";
        }
    } else if (det.screen_type == "augment_choice") {
        std::vector<std::pair<int, json>> scored;
        std::unordered_set<std::string> seen;
        for (const auto& iid : inventory) {
            if (seen.count(iid) || !db.FindItem(iid)) continue;
            seen.insert(iid);
            const auto& it = *db.FindItem(iid);
            std::vector<std::string> upgs;
            if (tbWatch.contains(iid))
                for (const auto& t : tbWatch[iid]) if (t.get<std::string>() != iid) upgs.push_back(db.ItemName(t.get<std::string>()));
            int pts = 55;
            std::string verdict = "BUY";
            std::string rsn = "Хороший слот, но проверь, не планируешь ли продавать позже.";
            if (it.value("is_antique", false) || targetSet.count(iid)) {
                pts = 110; verdict = "MUST_BUY";
                rsn = "Постоянный финальный слот — примочка останется с тобой до конца забега.";
            } else if (!upgs.empty()) {
                pts = 95; verdict = "MUST_BUY";
                rsn = "При улучшении в " + JoinComma(upgs, 2) + " примочка сохранится!";
            } else if (db.temp_filler_items.count(iid)) {
                pts = -20; verdict = "SKIP";
                rsn = "Временный предмет — при продаже примочка пропадёт.";
            }
            json ch = BuildUpgradeChain(db, iid, targetIds);
            scored.push_back({pts, {
                {"name", it.value("name_ru", iid)}, {"kind", "item"}, {"verdict", verdict},
                {"priority_rank", 1}, {"price", it.value("total_cost", 0)}, {"reason", rsn},
                {"builds_into", upgs}, {"upgrade_chain", ch},
                {"benefit_short", ch.size() > 1 ? "Примочка сохранится при апе" : (pts >= 100 ? "Постоянный слот" : "Временный предмет")},
                {"matched_id", iid}, {"cdn_image", it.contains("cdn_image") ? it["cdn_image"] : json(nullptr)},
                {"is_wishlist_direct", false}, {"builds_into_wishlist", upgs},
            }});
        }
        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < scored.size() && i < 5; i++) {
            auto obj = scored[i].second;
            obj["priority_rank"] = (int)(i + 1);
            offers.push_back(std::move(obj));
        }
        actionMode = "SOCKET_AUGMENT";
        if (!offers.empty()) {
            topPick = offers[0]["name"];
            headline = "Вставь примочку в " + offers[0].value("name", "");
            summary = offers[0].value("reason", "");
            nextSteps.push_back("Нажми на пустую ячейку в " + offers[0].value("name", "") + ".");
        } else {
            headline = "Вставь примочку в постоянный предмет";
            summary = "Избегай вставки во временные предметы вроде Bracer.";
        }
    } else if (det.screen_type == "event_choice") {
        std::unordered_set<std::string> iconSet;
        for (const auto& c : det.event_cards) iconSet.insert(c.icon_id);
        std::string attr = hero ? hero->value("attribute", "all") : "all";
        bool isMeleeTank = GetHeroProfile(db, heroId).tank >= 2 || attr == "str";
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
            std::string posRu;
            if (det.event_cards.size() == 1) posRu = "карта";
            else if (det.event_cards.size() == 2) posRu = (c.slot_index == 0 ? "левая карта" : "правая карта");
            else if (det.event_cards.size() == 3) posRu = (c.slot_index == 0 ? "левая карта" : (c.slot_index == 1 ? "средняя карта" : "правая карта"));
            else posRu = "карта #" + std::to_string(c.slot_index + 1);
            json imgUrl = (eid != "unknown" && eid != "evt_item") ? json("/icons/events/" + eid + ".png") : json(nullptr);
            int pts = 0;
            std::string nm, rsn, ben;

            if (eid == "evt_precious_egg") {
                if (hasEgg) { pts = 120; nm = "Сдать яйцо (Яйкин)"; rsn = "Гарантированные +500g каждому в команде (+2000g на пачку!), не рискуй двойной ставкой."; ben = "+500g всей команде"; }
                else if (lives == 1) { pts = 15; nm = "Взять яйцо (Яйкин)"; rsn = "Осталась 1 жизнь — яйцо режет хил и разобьётся при смерти!"; ben = "Опасно при 1 жизни"; }
                else { pts = 110; nm = "Взять яйцо (Яйкин)"; rsn = "При 2+ жизнях бери смело: после босса каждый в команде получит по 500g!"; ben = "+500g каждому союзнику"; }
            } else if (eid == "evt_gold") {
                if (isAsmodel) { pts = (lives < 0 || lives <= 2) ? -30 : 20; nm = "800 золота за –1 жизнь (Асмодель)"; rsn = "Отдавать максимум жизней ради 800g невыгодно — жизни дороже!"; ben = "–1 максимум жизней"; }
                else if (isFortunechest) { pts = 55; nm = "Не рисковать (300g)"; rsn = "Шкатулка даёт в среднем 550g — математически лучше рискнуть."; ben = "300g без риска"; }
                else if (isSplashy) {
                    pts = 86;
                    nm = "Золото (+250g)";
                    rsn = "Чистые 250 золота без потери HP и маны — надёжный выбор, если обмен статов невыгоден.";
                    ben = "+250g без штрафов";
                } else {
                    if (iconSet.count("evt_grow")) { pts = 60; rsn = "500g надёжно, но «Рост» (+25% макс. HP) намного сильнее."; }
                    else if (iconSet.count("evt_magic_resist") || iconSet.count("evt_spell_amp")) { pts = 55; rsn = "Примочка Электрика без минусов даёт постоянный стат."; }
                    else if (iconSet.count("evt_cdr")) { pts = isCaster ? 75 : 95; rsn = "Чистые 500g без штрафов к радиусу и КД."; }
                    else { pts = 95; rsn = "Чистые 500 золота без вредных дебаффов — самый надёжный выбор."; }
                    nm = "Золото (+500g)"; ben = "+500g без штрафов";
                }
            } else if (eid == "evt_leave") {
                if (isAsmodel) { pts = 115; nm = "Уйти (сохранить жизни)"; rsn = "Не отдавай максимум жизней Асмоделю — сохрани запас на боссов!"; ben = "Сохраняет жизни"; }
                else if (iconSet.count("evt_precious_egg") && lives == 1 && !hasEgg) { pts = 105; nm = "Уйти (не брать яйцо)"; rsn = "При 1 жизни лучше уйти без дебаффа на хил."; ben = "Без дебаффа"; }
                else if (iconSet.count("evt_support_all") || iconSet.count("evt_extra_charge")) {
                    bool lowG = (gold >= 0 && gold < 1500);
                    pts = (lowG || lives == 1) ? 90 : 45;
                    nm = "Уйти (сохранить золото)"; rsn = lowG ? "Золота немного — лучше потратить его в лавке." : "Уходи, если не хочешь тратить 1000–2000g."; ben = "Экономит золото";
                } else { pts = 35; nm = "Уйти"; rsn = "Выйти без обмена."; ben = "Пропустить"; }
            } else if (eid == "evt_grow") { pts = 130; nm = "Рост (+25% макс. HP)"; rsn = "IMBA для PvE: +25% макс. HP всего за –25 MS — бери не думая!"; ben = "+25% макс. HP"; }
            else if (eid == "evt_shrink") { pts = -20; nm = "Сушка (–15% HP)"; rsn = "Терять 15% макс. HP в PvE очень опасно — пропускай."; ben = "–15% макс. HP"; }
            else if (eid == "evt_cdr") { pts = isCaster ? 95 : 62; nm = "Быстрые перезарядки (–9% КД)"; rsn = isCaster ? "–9% КД отлично сидит на кастере." : "–45 радиуса режет АоЕ — на милишнике 500g надёжнее."; ben = "–9% КД, –45 AoE"; }
            else if (eid == "evt_aoe") { pts = 42; nm = "Большие радиусы (+60 AoE)"; rsn = "Штраф +11% к КД слишком болезненный — лучше 500g или –9% КД."; ben = "+60 AoE, +11% КД"; }
            else if (eid == "evt_extra_charge") { bool cb = (gold < 0 || gold >= 2400); pts = cb ? 68 : 20; nm = "Примочка +1 заряд (2000g)"; rsn = cb ? "Сильна для активного слота при запасе золота." : "Дорого (2000g) — лучше кор-артефакт в лавке."; ben = "+1 заряд (2000g)"; }
            else if (eid == "evt_support_all") { bool cb = (gold < 0 || gold >= 1500); pts = (cb && lives != 1) ? 98 : 35; nm = "Усилитель примочек (1000g)"; rsn = cb ? "Стакай лучшие примочки в ОДИН слот и вставляй Усилитель — бафнет их все разом!" : "Сначала обеспечь базу и жизни."; ben = "Баф ВСЕХ примочек слота"; }
            else if (eid == "evt_reach_for_chest") { pts = 115; nm = "Открыть шкатулку (100–1000g)"; rsn = "Средний дроп 550g против 300g — почти в 2 раза выгоднее!"; ben = "Среднее 550g"; }
            else if (eid == "evt_glass_cannon") { pts = (isMeleeTank || lives == 1) ? 10 : 72; nm = "Стеклянная пушка (+10%/+10%)"; rsn = isMeleeTank ? "+10% входящего урона на милишнике смертельно — бери 500g!" : "Опасно на боссах."; ben = "+10% урона / +10% вх."; }
            else if (eid == "evt_magic_resist") { pts = isMeleeTank ? 120 : 85; nm = "Сопротивление магии (+15%)"; rsn = "Чистые +15% маг. резиста БЕЗ минусов — топ выживаемость!"; ben = "+15% магреза"; }
            else if (eid == "evt_spell_amp") { pts = isCaster ? 115 : 60; nm = "Урон от заклинаний (+8%)"; rsn = isCaster ? "Чистые +8% к урону всех скиллов без штрафов!" : "Милишнику +15% магреза важнее."; ben = "+8% маг. урона"; }
            else if (eid == "evt_plunge" || eid == "evt_splash") {
                bool isPl = (eid == "evt_plunge");
                int amt = c.stat_amount > 0 ? c.stat_amount : (isPl ? 30 : 10);
                std::string baseNm = isPl ? "Погружение" : "Всплеск";
                auto statGenRu = [](const std::string& st) -> std::string {
                    if (st == "str") return "силы";
                    if (st == "agi") return "ловкости";
                    if (st == "int") return "интеллекта";
                    return "";
                };
                auto statShortRu = [](const std::string& st) -> std::string {
                    if (st == "str") return "Сил";
                    if (st == "agi") return "Ловк";
                    if (st == "int") return "Инт";
                    return "?";
                };
                if (!c.stat_gain.empty() && !c.stat_loss.empty()) {
                    std::string g = c.stat_gain, l = c.stat_loss;
                    nm = baseNm + " (+" + std::to_string(amt) + " " + statGenRu(g) + " / –" + std::to_string(amt) + " " + statGenRu(l) + ")";
                    ben = "+" + std::to_string(amt) + " " + statShortRu(g) + " / –" + std::to_string(amt) + " " + statShortRu(l);
                    int hpDelta = amt * 22;
                    int manaDelta = amt * 12;
                    if (l == "str") {
                        // Losing Strength directly cuts Max HP (-660 HP for -30, -220 HP for -10) — lethal in PvE!
                        pts = isPl ? (isMeleeTank ? -35 : -15) : (isMeleeTank ? 5 : 22);
                        rsn = "⚠️ ОПАСНО: срезает –" + std::to_string(amt) + " Силы (–" + std::to_string(hpDelta) + " макс. HP)! В PvE терять HP критично — лучше бери золото!";
                        ben = "–" + std::to_string(hpDelta) + " HP (пропускай!)";
                    } else if (g == "str") {
                        if (l == "int") {
                            pts = isCaster ? (isPl ? 72 : 84) : (isPl ? 124 : 104);
                            rsn = isCaster
                                      ? ("Даёт +" + std::to_string(hpDelta) + " HP, но срезает –" + std::to_string(manaDelta) + " маны — бери, только если хватает маны.")
                                      : ("IMBA для PvE: +" + std::to_string(amt) + " Силы (+" + std::to_string(hpDelta) + " макс. HP) без потери урона/брони!");
                            ben = "+" + std::to_string(hpDelta) + " HP / –" + std::to_string(manaDelta) + " маны";
                        } else {  // gain str, lose agi
                            bool isAgiHero = (attr == "agi");
                            pts = isAgiHero ? (isPl ? 48 : 65) : (isPl ? 118 : 102);
                            rsn = isAgiHero
                                      ? ("Даёт +" + std::to_string(hpDelta) + " HP, но режет твой основной стат (Ловкость) — 250g спокойнее.")
                                      : ("Отличный буст выживаемости: +" + std::to_string(amt) + " Силы (+" + std::to_string(hpDelta) + " макс. HP) за некритичную потерю ловкости!");
                            ben = "+" + std::to_string(hpDelta) + " HP";
                        }
                    } else if (g == "agi" && l == "int") {
                        bool isAgiHero = (attr == "agi");
                        if (isAgiHero) {
                            pts = isPl ? 116 : 98;
                            rsn = "Топ для ловкача: +" + std::to_string(amt) + " урона, брони и скорости атаки без потери HP!";
                            ben = "+" + std::to_string(amt) + " урона/АС (без потери HP)";
                        } else if (isCaster) {
                            pts = isPl ? 10 : 25;
                            rsn = "Срезает –" + std::to_string(manaDelta) + " маны и основной стат кастера — пропускай, бери золото!";
                        } else {
                            pts = isPl ? 56 : 64;
                            rsn = "Даёт броню и скорость атаки, но режет –" + std::to_string(manaDelta) + " маны (на ранней стадии можешь остаться без маны — 250g надёжнее).";
                            ben = "+" + std::to_string(amt) + " АС / –" + std::to_string(manaDelta) + " маны";
                        }
                    } else if (g == "int" && l == "agi") {
                        if (isCaster) {
                            pts = isPl ? 104 : 94;
                            rsn = "Много маны (+" + std::to_string(manaDelta) + ") и урона для кастера без потери HP!";
                            ben = "+" + std::to_string(manaDelta) + " маны (без потери HP)";
                        } else {
                            pts = isPl ? 22 : 35;
                            rsn = "Терять броню и скорость атаки ради интеллекта на этом герое невыгодно — лучше 250g.";
                        }
                    } else {
                        pts = 45;
                        rsn = "Обмен статов ±" + std::to_string(amt) + " — оцени, не просядут ли HP или мана.";
                    }
                } else {
                    pts = 35;
                    nm = baseNm + " (±" + std::to_string(amt) + " стата)";
                    rsn = "Обмен статов у Брызгуна: бери только если даёт Силу (+HP) или твой главный стат без потери Силы.";
                    ben = "Обмен ±" + std::to_string(amt) + " стата";
                }
            }
            else if (eid == "evt_hexed_bargain") { pts = 5; nm = "Заклятая сделка (–1 жизнь)"; rsn = "Отдавать максимум жизней ради скидки не стоит — жми «Уйти»."; ben = "–1 макс. жизнь"; }
            else if (eid == "evt_unwavering_condition") { pts = -40; nm = "Unwavering Condition (–1 жизнь)"; rsn = "Ограничивает HP и забирает жизнь — жми «Уйти»!"; ben = "Мусор"; }
            else if (eid == "evt_fill_slots") { pts = 95; nm = "Заполнить ячейки (Проносчик)"; rsn = "Отдай второстепенный слот — через 3 зала вернёт со всеми примочками!"; ben = "Все ячейки за 3 зала"; }
            else if (eid == "evt_convert_augments") { pts = 80; nm = "Наладить примочки (Ковщик)"; rsn = "Сфокусирует примочки предмета в 1 способность с сохранением редкости."; ben = "Фокус примочек"; }
            else if (eid == "evt_scrap") { pts = 85; nm = "Разбить предмет (Переработус)"; rsn = "Извлечёт все примочки побочного предмета в твой главный слот!"; ben = "Перенос примочек"; }
            else if (eid == "evt_upgrade_duplicate") { pts = 115; nm = "Дублировать примочку (Копирка)"; rsn = "Создаст копию лучшей Редкой/Легендарной примочки в главном слоте!"; ben = "Копия примочки"; }
            else if (eid == "evt_random_augment_legendary") { pts = 128; nm = "Легендарная случайная примочка"; rsn = "Легендарная примочка даёт максимальный скейлинг на всю игру — почти всегда топ-1 выбор!"; ben = "Легендарная примочка"; }
            else if (eid == "evt_random_augment_rare") { pts = 104; nm = "Редкая случайная примочка"; rsn = "Сильная редкая примочка — отличный бесплатный буст, вставляй в постоянный слот!"; ben = "Редкая примочка"; }
            else if (eid == "evt_random_augment") { pts = 82; nm = "Случайная примочка"; rsn = "Полезная случайная примочка — хорошо, если нет более сильной награды вроде +25% HP или легендарки."; ben = "Случайная примочка"; }
            else if (eid == "evt_souvenir_upgrader") { pts = ownedSouvs.empty() ? 20 : 112; nm = "Улучшение сувенира"; rsn = ownedSouvs.empty() ? "Сначала нужен хотя бы 1 сувенир." : "Апает твой ключевой сувенир без разбавления пула — топ выбор!"; ben = "Апгрейд сувенира"; }
            else if (eid == "evt_tool_duplicate") { pts = 114; nm = "Дубликатор примочки"; rsn = "Позволяет скопировать твою лучшую Редкую/Легендарную примочку!"; ben = "Копия примочки"; }
            else if (eid == "evt_tool_upgrade") { pts = 106; nm = "Повышение редкости примочки"; rsn = "Повышает редкость выбранной примочки (до Редкой / Легендарной)!"; ben = "Ап редкости"; }
            else if (eid == "evt_tool_extract") { pts = 78; nm = "Экстрактор примочек"; rsn = "Достанет ценную примочку из временного слота, чтобы переставить в кор."; ben = "Перенос примочки"; }
            else if (eid == "evt_support_adjacent") { pts = 84; nm = "Усилитель соседних примочек"; rsn = "Усиливает соседние примочки в том же предмете."; ben = "Баф соседних примочек"; }
            else if (eid == "evt_stat_bonus") { pts = 76; nm = "Примочка на статы предмета"; rsn = "Усиливает базовые характеристики слота."; ben = "+статы слота"; }
            else if (eid == "evt_tome_aghanim") { pts = 92; nm = "Книга Аганима (опыт / усиление)"; rsn = "Даёт мощный ранний буст уровня и темпа."; ben = "Опыт / буст"; }
            else if (eid == "evt_attack_range") { pts = isMeleeTank ? 58 : 96; nm = "Дальность атаки"; rsn = isMeleeTank ? "Милишнику полезнее HP/магрез или 500g." : "Отличный буст кайта и безопасности для дальника!"; ben = "+дальность атаки"; }
            else if (eid == "evt_cast_range") { pts = isCaster ? 96 : 55; nm = "Дальность заклинаний"; rsn = isCaster ? "Сильный буст безопасности и радиуса кастов!" : "Не кастеру лучше золото или выживаемость."; ben = "+дальность скиллов"; }
            else if (eid == "evt_item" && !c.item_id.empty()) {
                const json* it = db.FindItem(c.item_id);
                nm = it ? ("Забрать: " + it->value("name_ru", c.item_id)) : ("Предмет: " + c.item_id);
                if (it && it->contains("cdn_image")) imgUrl = (*it)["cdn_image"];
                pts = 118;
                rsn = "Готовый предмет со всеми заполненными ячейками примочек — забирай обратно в инвентарь!";
                ben = "Вернуть предмет";
            }
            else continue;

            json pr = (eid == "evt_extra_charge") ? json(2000) : ((eid == "evt_support_all") ? json(1000) : json(nullptr));
            scored.push_back({pts, {
                {"name", nm + " (" + posRu + ")"}, {"kind", "other"}, {"verdict", "CONSIDER"},
                {"priority_rank", 1}, {"price", pr}, {"reason", rsn},
                {"builds_into", json::array()}, {"upgrade_chain", json::array()},
                {"benefit_short", ben}, {"matched_id", nullptr}, {"cdn_image", imgUrl},
                {"is_wishlist_direct", false}, {"builds_into_wishlist", json::array()},
            }});
        }
        actionMode = "PICK_CARD";
        if (scored.empty()) {
            headline = "Событие NPC — выбери выгодный бонус без потери HP/жизней";
            summary = "Если карточки незнакомые, нажми 🧠 справа внизу для точного разбора текста.";
        } else {
            std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < scored.size(); i++) {
                auto obj = scored[i].second;
                obj["priority_rank"] = (int)(i + 1);
                obj["verdict"] = (i == 0 && scored[i].first >= 60) ? "MUST_BUY" : ((i == 1 && scored[i].first >= 50) ? "CONSIDER" : "SKIP");
                offers.push_back(std::move(obj));
            }
            topPick = offers[0]["name"];
            headline = "Выбирай: " + offers[0].value("name", "");
            summary = offers[0].value("reason", "");
            nextSteps.push_back(headline);
        }
    } else if (det.screen_type == "strange_exchange") {
        actionMode = "META_UPGRADE";
        int cnt = (int)det.detected_unlocked_nodes.size();
        headline = "⚙️ Странный обмен синхронизирован (" + std::to_string(cnt) + "/64 узлов)";
        summary = det.strange_exchange_has_unspent
                      ? "На экране есть свободные очки — смотри топ-рекомендации ниже и на вкладке «Шестерёнки»."
                      : "Дерево прокачки автоматически прочитано с экрана Dota 2.";
        nextSteps.push_back("Открой вкладку «Шестерёнки» или следуй советам на экране Live.");
    } else {
        std::vector<std::string> invNames;
        for (const auto& i : inventory) invNames.push_back(db.ItemName(i));
        headline = gold >= 0 ? ("Инвентарь и золото обновлены (" + std::to_string(gold) + "g)") : "Игровой экран обновлён";
        summary = "Текущий инвентарь (" + std::to_string(inventory.size()) + "/6): " + (invNames.empty() ? "пока пуст" : JoinComma(invNames)) + ".";
        nextSteps.push_back("Открой лавку или Помятыша — совет появится автоматически.");
    }

    json detAlliesRu = json::array(), detInvRu = json::array(), detSouvsRu = json::array();
    for (const auto& a : mergedAllies) detAlliesRu.push_back(db.HeroName(a));
    for (const auto& i : inventory) detInvRu.push_back(db.ItemName(i));
    for (const auto& s : ownedSouvs) detSouvsRu.push_back(db.SouvenirName(s));

    json recAntNames = json::array(), recAntIds = json::array();
    for (const auto& s : targetBuild) {
        if (s.value("is_antique", false)) {
            recAntNames.push_back(s.value("name_ru", ""));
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
        {"stage_info", hasSavedImage ? "Локальный скан" : "Live"},
        {"detected_hero", hero ? json(heroName) : json(nullptr)},
        {"detected_hero_id", heroId.empty() ? json(nullptr) : json(heroId)},
        {"detected_allies", detAlliesRu},
        {"detected_ally_ids", mergedAllies},
        {"detected_gold", gold >= 0 ? json(gold) : json(nullptr)},
        {"detected_lives", lives >= 0 ? json(lives) : json(nullptr)},
        {"detected_inventory", detInvRu},
        {"detected_inventory_ids", inventory},
        {"detected_souvenirs", detSouvsRu},
        {"detected_souvenir_ids", ownedSouvs},
        {"detected_skill_levels", det.skill_levels},
        {"skill_point_ready", det.skill_point_ready},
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

}  // namespace dh
