#include "progress_store.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace dh {

const std::vector<AchievementDef>& OfficialAchievements() {
    static const std::vector<AchievementDef> kAch = {
        {"play_the_mode",
         "Step Right Up!", "Добро пожаловать в Балаган!", "欢迎来到暗黑马戏团！", "歡迎來到暗黑馬戲團！",
         "Play a match of Midway of Madness.", "Сыграть матч в «Балаган безумия».", "游玩一场暗黑马戏团对局。", "遊玩一場暗黑馬戲團對局。",
         "progression"},
        {"unlock_a_hero",
         "New Performer", "Новый артист", "新演员登场", "新演員登場",
         "Unlock an additional hero.", "Открыть нового героя.", "解锁一名新英雄。", "解鎖一名新英雄。",
         "progression"},
        {"unlock_all_heroes",
         "Full Troupe", "Вся труппа в сборе", "全员集结", "全員集結",
         "Unlock all 31 Dark Carnival heroes.", "Открыть всех 31 героев Балагана.", "解锁全部 31 名英雄。", "解鎖全部 31 名英雄。",
         "collection"},
        {"upgrade_points_1",
         "First Cog", "Первая шестерёнка", "第一枚齿轮", "第一枚齒輪",
         "Spend 1 upgrade point in the Strange Exchange.", "Потратить 1 очко улучшений в Странном обмене.", "在奇异交易所花费 1 点升级点数。", "在奇異交易所花費 1 點升級點數。",
         "progression"},
        {"upgrade_points_40",
         "Tinkerer", "Мастер-механик", "齿轮匠人", "齒輪匠人",
         "Spend 40 upgrade points in the Strange Exchange.", "Потратить 40 очков улучшений.", "在奇异交易所花费 40 点升级点数。", "在奇異交易所花費 40 點升級點數。",
         "progression"},
        {"upgrade_points_80",
         "Grand Artificer", "Великий изобретатель", "大工匠", "大工匠",
         "Spend 80 upgrade points in the Strange Exchange.", "Потратить 80 очков улучшений.", "在奇异交易所花费 80 点升级点数。", "在奇異交易所花費 80 點升級點數。",
         "progression"},
        {"discover_an_antique",
         "Curiosity Seeker", "Искатель древностей", "初探古物", "初探古物",
         "Craft or discover your first Antique.", "Собрать первую реликвию (Антиквариат).", "合成或发现第一件古物。", "合成或發現第一件古物。",
         "collection"},
        {"discover_all_antiques",
         "Master Curator", "Хранитель коллекции", "古物收藏大师", "古物收藏大師",
         "Discover all 25 Antiques.", "Открыть все 25 реликвий (Антиквариат).", "发现全部 25 件古物。", "發現全部 25 件古物。",
         "collection"},
        {"ability_level_8",
         "Peak Mastery", "Вершина мастерства", "登峰造极", "登峰造極",
         "Upgrade any ability to level 8 in a single run.", "Прокачать любую способность до 8-го уровня.", "单局中将任意技能升至 8 级。", "單局中將任意技能升至 8 級。",
         "mastery"},
        {"reach_aghanim",
         "Audience with the Apex Mage", "Аудиенция у Аганима", "觐见阿哈利姆", "覲見阿哈利姆",
         "Reach the final boss encounter.", "Добраться до финального босса.", "抵达最终 Boss 战。", "抵達最終 Boss 戰。",
         "progression"},
        {"beat_aghanim",
         "Showstopper", "Конец представления", "终场谢幕", "終場謝幕",
         "Defeat the final boss and win a run.", "Победить финального босса и выиграть забег.", "击败最终 Boss 并赢得一局。", "擊敗最終 Boss 並贏得一局。",
         "progression"},
        {"beat_ascension_0",
         "Ascension I Cleared", "Сложность I пройдена", "通关难度 I", "通關難度 I",
         "Win a run on Ascension 0 / I.", "Победить на базовой сложности.", "在难度 I 下赢得对局。", "在難度 I 下贏得對局。",
         "progression"},
        {"beat_ascension_1",
         "Ascension II Cleared", "Сложность II пройдена", "通关难度 II", "通關難度 II",
         "Win a run on Ascension 1 / II.", "Победить на 2-й сложности.", "在难度 II 下赢得对局。", "在難度 II 下贏得對局。",
         "progression"},
        {"beat_ascension_2",
         "Ascension III Cleared", "Сложность III пройдена", "通关难度 III", "通關難度 III",
         "Win a run on Ascension 2 / III.", "Победить на 3-й сложности.", "在难度 III 下赢得对局。", "在難度 III 下贏得對局。",
         "progression"},
        {"beat_ascension_3",
         "Ascension IV Cleared", "Сложность IV пройдена", "通关难度 IV", "通關難度 IV",
         "Win a run on Ascension 3 / IV.", "Победить на 4-й сложности.", "在难度 IV 下赢得对局。", "在難度 IV 下贏得對局。",
         "progression"},
        {"beat_ascension_4",
         "Ascension V Cleared", "Сложность V пройдена", "通关难度 V", "通關難度 V",
         "Win a run on Ascension 4 / V.", "Победить на 5-й сложности.", "在难度 V 下赢得对局。", "在難度 V 下贏得對局。",
         "progression"},
        {"beat_ascension_5",
         "Apex Madness Cleared", "Безумие покорено", "征服最高疯狂", "征服最高瘋狂",
         "Win a run on the highest Ascension difficulty.", "Победить на максимальной сложности (Безумие).", "在最高难度下赢得对局。", "在最高難度下贏得對局。",
         "mastery"},
        {"beat_ascension_3_all_heroes",
         "Master of the Midway", "Повелитель Балагана", "全英雄大师", "全英雄大師",
         "Defeat Cogliacci on Difficulty 5 (Puppet King) or higher with every hero.",
         "Одолейте Кольяччи на сложности 5 «Король кукол» или выше за каждого героя.",
         "使用全部英雄在难度 5「傀儡之王」或更高难度击败科利亚奇。",
         "使用全部英雄在難度 5「傀儡之王」或更高難度擊敗科利亞奇。",
         "collection"},
        {"beat_ascension_3_no_lives",
         "Flawless Performance", "Идеальное выступление", "无伤完美演出", "無傷完美演出",
         "Win on Ascension 3+ without losing a life.", "Победить на сложности 3+, не потеряв ни одной жизни.", "在难度 3+ 中不损失任何生命获胜。", "在難度 3+ 中不損失任何生命獲勝。",
         "mastery"},
        {"three_stars_all_rooms",
         "Standing Ovation", "Бурные овации", "全场喝彩", "全場喝采",
         "Earn 3 stars on every room in a single run.", "Получить 3 звезды во всех комнатах за один забег.", "单局内所有房间均获得 3 星评价。", "單局內所有房間均獲得 3 星評價。",
         "mastery"},
        {"big_top_brawl_last_standing",
         "King of the Ring", "Король арены", "大帐篷乱斗之王", "大帳篷亂鬥之王",
         "Be the last hero standing in Big Top Brawl.", "Остаться последним выжившим в «Цирковом побоище».", "在马戏团大乱斗中成为最后存活者。", "在馬戲團大亂鬥中成為最後存活者。",
         "sideshow"},
        {"egg_keeper_double_or_nothing",
         "High Roller", "Ва-банк", "孤注一掷", "孤注一擲",
         "Win the Egg Keeper's Double or Nothing gamble.", "Выиграть ставку «Всё или ничего» у Хранителя яиц.", "在守蛋人处赢得孤注一掷赌局。", "在守蛋人處贏得孤注一擲賭局。",
         "sideshow"},
        {"earn_1000000_gold",
         "Carnival Tycoon", "Магнат Балагана", "马戏团大亨", "馬戲團大亨",
         "Earn 1,000,000 cumulative gold across runs.", "Накопить 1 000 000 золота суммарно.", "累计获得 1,000,000 金币。", "累計獲得 1,000,000 金幣。",
         "grind"},
        {"kill_10000_enemies",
         "Crowd Control", "Зачистка арены", "万人斩", "萬人斬",
         "Defeat 10,000 enemies across runs.", "Убить 10 000 врагов суммарно.", "累计击败 10,000 名敌人。", "累計擊敗 10,000 名敵人。",
         "grind"},
        {"million_damage",
         "Heavy Hitter", "Миллион урона", "百万伤害", "百萬傷害",
         "Deal 1,000,000 damage in a single run.", "Нанести 1 000 000 урона за один забег.", "单局造成 1,000,000 点伤害。", "單局造成 1,000,000 點傷害。",
         "mastery"},
        {"heal_1000000",
         "Miracle Worker", "Чудотворец", "妙手回春", "妙手回春",
         "Restore 1,000,000 HP cumulatively.", "Исцелить 1 000 000 здоровья суммарно.", "累计治疗 1,000,000 点生命值。", "累計治療 1,000,000 點生命值。",
         "grind"},
        {"win_with_all_souvenirs",
         "Souvenir Hoarder", "Коллекционер сувениров", "纪念品大收藏家", "紀念品大收藏家",
         "Collect and win with every Souvenir.", "Собрать и победить со всеми сувенирами.", "收集并携带所有纪念品获胜。", "收集並攜帶所有紀念品獲勝。",
         "collection"},
        {"all_achievements",
         "Legend of the Dark Carnival", "Легенда Балагана", "暗黑马戏团传奇", "暗黑馬戲團傳奇",
         "Complete every other Dark Carnival achievement.", "Выполнить все остальные достижения Балагана.", "完成全部其他暗黑马戏团成就。", "完成全部其他暗黑馬戲團成就。",
         "mastery"},
    };
    return kAch;
}

namespace {

bool IsValidAchievementId(const std::string& id) {
    for (const auto& a : OfficialAchievements()) {
        if (id == a.id) return true;
    }
    return false;
}

const char* PickAchName(const AchievementDef& a, Lang lang) {
    switch (lang) {
        case Lang::Ru: return a.ru_name;
        case Lang::ZhCn: return a.zh_cn_name;
        case Lang::ZhTw: return a.zh_tw_name;
        default: return a.en_name;
    }
}

const char* PickAchDesc(const AchievementDef& a, Lang lang) {
    switch (lang) {
        case Lang::Ru: return a.ru_desc;
        case Lang::ZhCn: return a.zh_cn_desc;
        case Lang::ZhTw: return a.zh_tw_desc;
        default: return a.en_desc;
    }
}

std::vector<std::string> CollectAntiqueIds(const GameDatabase& db) {
    std::vector<std::string> out;
    if (!db.Items().is_object()) return out;
    for (auto it = db.Items().begin(); it != db.Items().end(); ++it) {
        if (it.value().value("is_antique", false)) {
            out.push_back(it.key());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> JsonStringArray(const json& obj, const char* key) {
    std::vector<std::string> out;
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_array()) return out;
    for (const auto& x : obj[key]) {
        if (x.is_string()) {
            std::string s = Trim(x.get<std::string>());
            if (!s.empty()) out.push_back(std::move(s));
        }
    }
    return out;
}

std::string NormalizeOutcome(const std::string& s) {
    std::string lo = ToLowerAscii(Trim(s));
    if (lo == "win" || lo == "victory") return "win";
    if (lo == "loss" || lo == "lose" || lo == "defeat") return "loss";
    return "finished";
}

}  // namespace

// =================================================================================================
// CollectionStore
// =================================================================================================

void CollectionStore::SetStoragePath(std::filesystem::path path) {
    std::lock_guard<std::mutex> lk(mu_);
    custom_path_ = std::move(path);
}

std::filesystem::path CollectionStore::StoragePathLocked() const {
    return custom_path_.empty() ? CollectionPath() : custom_path_;
}

void CollectionStore::Load() {
    std::lock_guard<std::mutex> lk(mu_);
    hunt_mode_ = false;
    heroes_won_.clear();
    relics_discovered_.clear();
    souvenirs_collected_.clear();
    achievements_done_.clear();

    std::string raw;
    if (!ReadFileString(StoragePathLocked(), raw)) return;
    try {
        auto j = json::parse(raw);
        if (!j.is_object()) return;
        hunt_mode_ = (j.contains("hunt_mode") && j["hunt_mode"].is_boolean()) ? j["hunt_mode"].get<bool>() : false;
        auto loadSet = [&](const char* k, std::set<std::string>& dst) {
            if (!j.contains(k) || !j[k].is_array()) return;
            for (const auto& x : j[k]) {
                if (x.is_string()) {
                    std::string s = Trim(x.get<std::string>());
                    if (!s.empty()) dst.insert(std::move(s));
                }
            }
        };
        loadSet("heroes_won", heroes_won_);
        loadSet("relics_discovered", relics_discovered_);
        loadSet("souvenirs_collected", souvenirs_collected_);
        loadSet("achievements_done", achievements_done_);
    } catch (...) {}
}

void CollectionStore::SaveLocked() const {
    auto toArr = [](const std::set<std::string>& s) {
        json a = json::array();
        for (const auto& x : s) a.push_back(x);
        return a;
    };
    json j = {
        {"hunt_mode", hunt_mode_},
        {"heroes_won", toArr(heroes_won_)},
        {"relics_discovered", toArr(relics_discovered_)},
        {"souvenirs_collected", toArr(souvenirs_collected_)},
        {"achievements_done", toArr(achievements_done_)},
        {"updated_at", IsoUtcNow()},
    };
    if (!WriteFileString(StoragePathLocked(), j.dump(2))) {
        LogError("CollectionStore: failed to write " + WideToUtf8(StoragePathLocked().wstring()));
    }
}

bool CollectionStore::RecomputeDerivedAchievementsLocked(const GameDatabase& db) {
    bool changed = false;
    auto mark = [&](const char* id) {
        if (achievements_done_.insert(id).second) changed = true;
    };
    const int totalHeroes = db.Heroes().is_object() ? (int)db.Heroes().size() : 0;
    const int totalAntiques = (int)CollectAntiqueIds(db).size();
    const int totalSouvs = db.Souvenirs().is_object() ? (int)db.Souvenirs().size() : 0;

    if (!relics_discovered_.empty()) mark("discover_an_antique");
    if (totalAntiques > 0 && (int)relics_discovered_.size() >= totalAntiques) mark("discover_all_antiques");
    if (!heroes_won_.empty()) mark("beat_aghanim");
    if (totalHeroes > 0 && (int)heroes_won_.size() >= totalHeroes) mark("beat_ascension_3_all_heroes");
    if (totalSouvs > 0 && (int)souvenirs_collected_.size() >= totalSouvs) mark("win_with_all_souvenirs");

    int nonMetaDone = 0;
    const auto& allAch = OfficialAchievements();
    for (const auto& a : allAch) {
        if (std::string(a.id) == "all_achievements") continue;
        if (achievements_done_.count(a.id)) nonMetaDone++;
    }
    if (nonMetaDone >= (int)allAch.size() - 1) mark("all_achievements");
    return changed;
}

bool CollectionStore::HuntMode() const {
    std::lock_guard<std::mutex> lk(mu_);
    return hunt_mode_;
}

void CollectionStore::SetHuntMode(bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    if (hunt_mode_ == enabled) return;
    hunt_mode_ = enabled;
    SaveLocked();
}

bool CollectionStore::Toggle(const std::string& category, const std::string& id, const GameDatabase& db, bool* outDone) {
    std::string cat = ToLowerAscii(Trim(category));
    std::string key = Trim(id);
    if (key.empty()) return false;

    std::set<std::string>* target = nullptr;
    if (cat == "hero" || cat == "heroes") {
        if (!db.FindHero(key)) return false;
        target = &heroes_won_;
    } else if (cat == "relic" || cat == "relics" || cat == "antique") {
        const auto* it = db.FindItem(key);
        if (!it || !it->value("is_antique", false)) return false;
        target = &relics_discovered_;
    } else if (cat == "souvenir" || cat == "souvenirs") {
        if (!db.FindSouvenir(key)) return false;
        target = &souvenirs_collected_;
    } else if (cat == "achievement" || cat == "achievements") {
        if (!IsValidAchievementId(key)) return false;
        target = &achievements_done_;
    } else {
        return false;
    }

    std::lock_guard<std::mutex> lk(mu_);
    const bool isAch = (target == &achievements_done_);
    bool nowDone = false;
    if (target->count(key)) {
        target->erase(key);
        nowDone = false;
        if (isAch && key != "all_achievements") {
            achievements_done_.erase("all_achievements");
        }
    } else {
        target->insert(key);
        nowDone = true;
    }
    if (!isAch || nowDone) {
        RecomputeDerivedAchievementsLocked(db);
    }
    SaveLocked();
    if (outDone) *outDone = (target->count(key) > 0);
    return true;
}

bool CollectionStore::RecordLiveObservations(const std::string& heroId,
                                             const std::vector<std::string>& inventory,
                                             const std::vector<std::string>& souvenirs,
                                             const std::vector<int>& skillLevels,
                                             int metaPointsSpent,
                                             const GameDatabase& db) {
    std::lock_guard<std::mutex> lk(mu_);
    bool changed = false;

    if (!heroId.empty() && db.FindHero(heroId)) {
        if (achievements_done_.insert("play_the_mode").second) changed = true;
    }
    for (const auto& itemId : inventory) {
        const auto* it = db.FindItem(itemId);
        if (it && it->value("is_antique", false)) {
            if (relics_discovered_.insert(itemId).second) changed = true;
        }
    }
    for (const auto& sId : souvenirs) {
        if (db.FindSouvenir(sId)) {
            if (souvenirs_collected_.insert(sId).second) changed = true;
        }
    }
    for (int lv : skillLevels) {
        if (lv >= 8) {
            if (achievements_done_.insert("ability_level_8").second) changed = true;
        }
    }
    if (metaPointsSpent >= 1 && achievements_done_.insert("upgrade_points_1").second) changed = true;
    if (metaPointsSpent >= 40 && achievements_done_.insert("upgrade_points_40").second) changed = true;
    if (metaPointsSpent >= 80 && achievements_done_.insert("upgrade_points_80").second) changed = true;

    if (RecomputeDerivedAchievementsLocked(db)) changed = true;
    if (changed) SaveLocked();
    return changed;
}

bool CollectionStore::RecordMetaPoints(int metaPointsSpent, const GameDatabase& db) {
    std::lock_guard<std::mutex> lk(mu_);
    bool changed = false;
    if (metaPointsSpent >= 1 && achievements_done_.insert("upgrade_points_1").second) changed = true;
    if (metaPointsSpent >= 40 && achievements_done_.insert("upgrade_points_40").second) changed = true;
    if (metaPointsSpent >= 80 && achievements_done_.insert("upgrade_points_80").second) changed = true;
    if (RecomputeDerivedAchievementsLocked(db)) changed = true;
    if (changed) SaveLocked();
    return changed;
}

bool CollectionStore::MarkHeroWon(const std::string& heroId, const GameDatabase& db) {
    if (heroId.empty() || !db.FindHero(heroId)) return false;
    std::lock_guard<std::mutex> lk(mu_);
    bool changed = false;
    if (heroes_won_.insert(heroId).second) changed = true;
    if (achievements_done_.insert("play_the_mode").second) changed = true;
    if (achievements_done_.insert("beat_aghanim").second) changed = true;
    if (RecomputeDerivedAchievementsLocked(db)) changed = true;
    if (changed) SaveLocked();
    return changed;
}

bool CollectionStore::SyncHeroesWon(const std::vector<std::string>& heroIds, const GameDatabase& db) {
    std::set<std::string> next;
    for (const auto& rawId : heroIds) {
        std::string id = Trim(rawId);
        if (!id.empty() && db.FindHero(id)) next.insert(std::move(id));
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (next == heroes_won_) return false;
    heroes_won_ = std::move(next);
    const int totalHeroes = db.Heroes().is_object() ? (int)db.Heroes().size() : 0;
    if (totalHeroes > 0 && (int)heroes_won_.size() < totalHeroes) {
        if (achievements_done_.erase("beat_ascension_3_all_heroes") > 0) {
            achievements_done_.erase("all_achievements");
        }
    }
    if (!heroes_won_.empty()) {
        achievements_done_.insert("play_the_mode");
        achievements_done_.insert("beat_aghanim");
    }
    RecomputeDerivedAchievementsLocked(db);
    SaveLocked();
    return true;
}

bool CollectionStore::IsNewRelic(const std::string& itemId, const GameDatabase& db) const {
    const auto* it = db.FindItem(itemId);
    if (!it || !it->value("is_antique", false)) return false;
    std::lock_guard<std::mutex> lk(mu_);
    return relics_discovered_.count(itemId) == 0;
}

bool CollectionStore::IsNewSouvenir(const std::string& souvId, const GameDatabase& db) const {
    if (!db.FindSouvenir(souvId)) return false;
    std::lock_guard<std::mutex> lk(mu_);
    return souvenirs_collected_.count(souvId) == 0;
}

bool CollectionStore::IsHeroWon(const std::string& heroId) const {
    std::lock_guard<std::mutex> lk(mu_);
    return heroes_won_.count(heroId) > 0;
}

int CollectionStore::HeroesWonCount() const {
    std::lock_guard<std::mutex> lk(mu_);
    return (int)heroes_won_.size();
}

std::set<std::string> CollectionStore::GetHeroesWon() const {
    std::lock_guard<std::mutex> lk(mu_);
    return heroes_won_;
}

json CollectionStore::SummaryJson(const GameDatabase& db) const {
    std::lock_guard<std::mutex> lk(mu_);
    const int heroesTotal = db.Heroes().is_object() ? (int)db.Heroes().size() : 0;
    const int relicsTotal = (int)CollectAntiqueIds(db).size();
    const int souvsTotal = db.Souvenirs().is_object() ? (int)db.Souvenirs().size() : 0;
    const int achTotal = (int)OfficialAchievements().size();
    return {
        {"hunt_mode", hunt_mode_},
        {"heroes_done", (int)heroes_won_.size()},
        {"heroes_total", heroesTotal},
        {"relics_done", (int)relics_discovered_.size()},
        {"relics_total", relicsTotal},
        {"souvenirs_done", (int)souvenirs_collected_.size()},
        {"souvenirs_total", souvsTotal},
        {"achievements_done", (int)achievements_done_.size()},
        {"achievements_total", achTotal},
    };
}

json CollectionStore::ToJson(const GameDatabase& db, Lang lang) const {
    std::lock_guard<std::mutex> lk(mu_);
    json achArr = json::array();
    for (const auto& a : OfficialAchievements()) {
        achArr.push_back({
            {"id", a.id},
            {"name", PickAchName(a, lang)},
            {"desc", PickAchDesc(a, lang)},
            {"category", a.category},
            {"done", achievements_done_.count(a.id) > 0},
        });
    }

    json heroesArr = json::array();
    if (db.Heroes().is_object()) {
        std::vector<std::string> ids;
        ids.reserve(db.Heroes().size());
        for (auto it = db.Heroes().begin(); it != db.Heroes().end(); ++it) ids.push_back(it.key());
        std::sort(ids.begin(), ids.end(), [&](const std::string& a, const std::string& b) {
            return db.HeroName(a, lang) < db.HeroName(b, lang);
        });
        for (const auto& id : ids) {
            const auto& h = db.Heroes().at(id);
            heroesArr.push_back({
                {"id", id},
                {"name", db.HeroName(id, lang)},
                {"icon", h.value("cdn_image", std::string())},
                {"done", heroes_won_.count(id) > 0},
            });
        }
    }

    json relicsArr = json::array();
    auto antiqueIds = CollectAntiqueIds(db);
    std::sort(antiqueIds.begin(), antiqueIds.end(), [&](const std::string& a, const std::string& b) {
        return db.ItemName(a, lang) < db.ItemName(b, lang);
    });
    for (const auto& id : antiqueIds) {
        const auto* it = db.FindItem(id);
        relicsArr.push_back({
            {"id", id},
            {"name", db.ItemName(id, lang)},
            {"icon", it ? it->value("cdn_image", std::string()) : std::string()},
            {"cost", it ? it->value("total_cost", it->value("cost", 0)) : 0},
            {"done", relics_discovered_.count(id) > 0},
        });
    }

    json souvsArr = json::array();
    if (db.Souvenirs().is_object()) {
        std::vector<std::string> ids;
        ids.reserve(db.Souvenirs().size());
        for (auto it = db.Souvenirs().begin(); it != db.Souvenirs().end(); ++it) ids.push_back(it.key());
        std::sort(ids.begin(), ids.end(), [&](const std::string& a, const std::string& b) {
            return db.SouvenirName(a, lang) < db.SouvenirName(b, lang);
        });
        for (const auto& id : ids) {
            const auto& sv = db.Souvenirs().at(id);
            souvsArr.push_back({
                {"id", id},
                {"name", db.SouvenirName(id, lang)},
                {"icon", sv.value("cdn_image", std::string())},
                {"tier", sv.value("tier", sv.value("rarity", std::string()))},
                {"done", souvenirs_collected_.count(id) > 0},
            });
        }
    }

    return {
        {"hunt_mode", hunt_mode_},
        {"summary", {
            {"heroes_done", (int)heroes_won_.size()},
            {"heroes_total", (int)heroesArr.size()},
            {"relics_done", (int)relics_discovered_.size()},
            {"relics_total", (int)relicsArr.size()},
            {"souvenirs_done", (int)souvenirs_collected_.size()},
            {"souvenirs_total", (int)souvsArr.size()},
            {"achievements_done", (int)achievements_done_.size()},
            {"achievements_total", (int)achArr.size()},
        }},
        {"achievements", std::move(achArr)},
        {"heroes", std::move(heroesArr)},
        {"relics", std::move(relicsArr)},
        {"souvenirs", std::move(souvsArr)},
    };
}

// =================================================================================================
// RunHistoryStore
// =================================================================================================

void RunHistoryStore::SetStoragePath(std::filesystem::path path) {
    std::lock_guard<std::mutex> lk(mu_);
    custom_path_ = std::move(path);
}

std::filesystem::path RunHistoryStore::StoragePathLocked() const {
    return custom_path_.empty() ? RunHistoryPath() : custom_path_;
}

void RunHistoryStore::Load() {
    std::lock_guard<std::mutex> lk(mu_);
    records_.clear();
    std::string raw;
    if (!ReadFileString(StoragePathLocked(), raw)) return;
    try {
        auto j = json::parse(raw);
        if (!j.is_object() || !j.contains("records") || !j["records"].is_array()) return;
        auto safeStr = [](const json& obj, const char* k, const std::string& def = "") -> std::string {
            auto it = obj.find(k);
            return (it != obj.end() && it->is_string()) ? it->get<std::string>() : def;
        };
        auto safeInt = [](const json& obj, const char* k, int def = 0) -> int {
            auto it = obj.find(k);
            return (it != obj.end() && it->is_number_integer()) ? it->get<int>() : def;
        };
        for (const auto& r : j["records"]) {
            if (!r.is_object()) continue;
            try {
                RunRecord rec;
                rec.id = safeStr(r, "id");
                rec.started_at = safeStr(r, "started_at");
                rec.ended_at = safeStr(r, "ended_at");
                rec.duration_sec = std::max(0, safeInt(r, "duration_sec", 0));
                rec.hero_id = safeStr(r, "hero_id");
                rec.allies = JsonStringArray(r, "allies");
                if (r.contains("difficulty") && r["difficulty"].is_number_integer())
                    rec.difficulty = "Ascension " + std::to_string(r["difficulty"].get<int>());
                else
                    rec.difficulty = safeStr(r, "difficulty");
                rec.strategy = safeStr(r, "strategy");
                rec.outcome = NormalizeOutcome(safeStr(r, "outcome", "finished"));
                rec.peak_gold = std::max(0, safeInt(r, "peak_gold", 0));
                rec.lives_left = safeInt(r, "lives_left", -1);
                rec.inventory = JsonStringArray(r, "inventory");
                rec.relics = JsonStringArray(r, "relics");
                rec.souvenirs = JsonStringArray(r, "souvenirs");
                rec.sideshows = JsonStringArray(r, "sideshows");
                if (!rec.id.empty() && !rec.hero_id.empty()) {
                    records_.push_back(std::move(rec));
                }
            } catch (...) {
                continue;
            }
        }
        if (records_.size() > 200) records_.resize(200);
    } catch (...) {}
}

void RunHistoryStore::SaveLocked() const {
    json arr = json::array();
    for (const auto& r : records_) {
        arr.push_back({
            {"id", r.id},
            {"started_at", r.started_at},
            {"ended_at", r.ended_at},
            {"duration_sec", r.duration_sec},
            {"hero_id", r.hero_id},
            {"allies", r.allies},
            {"difficulty", r.difficulty},
            {"strategy", r.strategy},
            {"outcome", r.outcome},
            {"peak_gold", r.peak_gold},
            {"lives_left", r.lives_left},
            {"inventory", r.inventory},
            {"relics", r.relics},
            {"souvenirs", r.souvenirs},
            {"sideshows", r.sideshows},
        });
    }
    json root = {{"version", 1}, {"records", std::move(arr)}};
    if (!WriteFileString(StoragePathLocked(), root.dump(2))) {
        LogError("RunHistoryStore: failed to write " + WideToUtf8(StoragePathLocked().wstring()));
    }
}

bool RunHistoryStore::TrackLiveRun(const json& runState, const GameDatabase& db, const std::string& activeSideshow) {
    if (!runState.is_object()) return false;
    const std::string heroId = (runState.contains("hero_id") && runState["hero_id"].is_string())
                                   ? Trim(runState["hero_id"].get<std::string>()) : std::string();
    if (heroId.empty() || !db.FindHero(heroId)) return false;

    std::lock_guard<std::mutex> lk(mu_);
    bool archivedPrev = false;
    const double nowMono = MonotonicSec();

    // Hero changed mid-session -> archive previous run automatically if substantial!
    if (active_.active && active_.hero_id != heroId) {
        if (!FinalizeLocked("finished", db, false, nullptr).empty()) {
            archivedPrev = true;
        }
    }

    if (!active_.active) {
        active_ = ActiveRunTracker{};
        active_.active = true;
        active_.started_at = IsoUtcNow();
        active_.start_mono = nowMono;
        active_.hero_id = heroId;
    }

    active_.last_seen_mono = nowMono;
    active_.scan_count++;
    auto allies = JsonStringArray(runState, "allies");
    if (!allies.empty()) active_.allies = std::move(allies);
    if (runState.contains("difficulty")) {
        if (runState["difficulty"].is_string()) {
            std::string diff = Trim(runState["difficulty"].get<std::string>());
            if (!diff.empty()) active_.difficulty = std::move(diff);
        } else if (runState["difficulty"].is_number_integer()) {
            active_.difficulty = "Ascension " + std::to_string(runState["difficulty"].get<int>());
        }
    }
    auto pickStr = [&](const char* k) -> std::string {
        auto it = runState.find(k);
        return (it != runState.end() && it->is_string()) ? Trim(it->get<std::string>()) : std::string();
    };
    std::string strat = pickStr("strategy_name");
    if (strat.empty()) strat = pickStr("strategy_id");
    if (strat.empty()) strat = pickStr("strategy");
    if (strat.empty()) strat = pickStr("selected_strategy");
    if (!strat.empty()) active_.strategy = std::move(strat);

    if (runState.contains("gold") && runState["gold"].is_number_integer()) {
        int gold = runState["gold"].get<int>();
        if (gold > active_.peak_gold) active_.peak_gold = gold;
    }
    if (runState.contains("lives") && runState["lives"].is_number_integer()) {
        int lv = runState["lives"].get<int>();
        if (lv >= 0) active_.lives_left = lv;
    }

    auto inv = JsonStringArray(runState, "inventory");
    if (!inv.empty()) {
        active_.inventory = inv;
        for (const auto& itemId : inv) {
            const auto* it = db.FindItem(itemId);
            if (it && it->value("is_antique", false)) {
                active_.relics.insert(itemId);
            }
        }
    }
    auto souvs = JsonStringArray(runState, "owned_souvenirs");
    if (souvs.empty()) souvs = JsonStringArray(runState, "souvenirs");
    for (const auto& sId : souvs) {
        if (db.FindSouvenir(sId)) active_.souvenirs.insert(sId);
    }
    if (!activeSideshow.empty() && activeSideshow != "none") {
        active_.sideshows.insert(activeSideshow);
    }
    return archivedPrev;
}

std::string RunHistoryStore::FinalizeLocked(const std::string& outcome,
                                            const GameDatabase& db,
                                            bool forceSave,
                                            CollectionStore* collection) {
    if (!active_.active || active_.hero_id.empty()) return {};

    const double endMono = (active_.last_seen_mono >= active_.start_mono) ? active_.last_seen_mono : MonotonicSec();
    const int durSec = std::max(0, (int)std::lround(endMono - active_.start_mono));
    const bool substantial = forceSave || durSec >= 90 || active_.inventory.size() >= 2 || !active_.souvenirs.empty() || !active_.relics.empty();

    std::string createdId;
    if (substantial) {
        RunRecord rec;
        rec.id = RandomHex(6);
        rec.started_at = active_.started_at;
        rec.ended_at = IsoUtcNow();
        rec.duration_sec = durSec;
        rec.hero_id = active_.hero_id;
        rec.allies = active_.allies;
        rec.difficulty = active_.difficulty;
        rec.strategy = active_.strategy;
        rec.outcome = NormalizeOutcome(outcome);
        rec.peak_gold = active_.peak_gold;
        rec.lives_left = active_.lives_left;
        rec.inventory = active_.inventory;
        rec.relics.assign(active_.relics.begin(), active_.relics.end());
        rec.souvenirs.assign(active_.souvenirs.begin(), active_.souvenirs.end());
        rec.sideshows.assign(active_.sideshows.begin(), active_.sideshows.end());

        createdId = rec.id;
        records_.insert(records_.begin(), std::move(rec));
        if (records_.size() > 200) records_.resize(200);
        SaveLocked();

        if (collection && NormalizeOutcome(outcome) == "win") {
            collection->MarkHeroWon(active_.hero_id, db);
            std::vector<std::string> souvVec(active_.souvenirs.begin(), active_.souvenirs.end());
            collection->RecordLiveObservations(active_.hero_id, active_.inventory, souvVec, {}, 0, db);
        }
    }

    active_ = ActiveRunTracker{};
    return createdId;
}

std::string RunHistoryStore::FinalizeCurrentRun(const std::string& outcome,
                                                const GameDatabase& db,
                                                bool forceSave,
                                                CollectionStore* collection) {
    std::lock_guard<std::mutex> lk(mu_);
    return FinalizeLocked(outcome, db, forceSave, collection);
}

bool RunHistoryStore::MarkRunOutcome(const std::string& id,
                                     const std::string& outcome,
                                     const GameDatabase& db,
                                     CollectionStore* collection,
                                     std::string* outAffectedId) {
    const std::string norm = NormalizeOutcome(outcome);
    std::lock_guard<std::mutex> lk(mu_);
    std::string key = Trim(id);
    if (key.empty() || key == "current") {
        std::string savedId = FinalizeLocked(norm, db, true, collection);
        if (savedId.empty()) return false;
        if (outAffectedId) *outAffectedId = savedId;
        return true;
    }
    for (auto& r : records_) {
        if (r.id == key) {
            r.outcome = norm;
            SaveLocked();
            if (collection && norm == "win") {
                collection->MarkHeroWon(r.hero_id, db);
                collection->RecordLiveObservations(r.hero_id, r.inventory, r.souvenirs, {}, 0, db);
            }
            if (outAffectedId) *outAffectedId = r.id;
            return true;
        }
    }
    return false;
}

bool RunHistoryStore::DeleteRun(const std::string& id) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = std::remove_if(records_.begin(), records_.end(), [&](const RunRecord& r) { return r.id == id; });
    if (it == records_.end()) return false;
    records_.erase(it, records_.end());
    SaveLocked();
    return true;
}

json RunHistoryStore::SummaryJson() const {
    std::lock_guard<std::mutex> lk(mu_);
    int wins = 0, losses = 0;
    for (const auto& r : records_) {
        if (r.outcome == "win") wins++;
        else if (r.outcome == "loss") losses++;
    }
    int decided = wins + losses;
    int wr = decided > 0 ? (int)std::lround((double)wins * 100.0 / (double)decided) : 0;
    return {
        {"total_runs", (int)records_.size()},
        {"wins", wins},
        {"losses", losses},
        {"winrate_pct", wr},
        {"active_run", active_.active},
        {"active_hero_id", active_.active ? active_.hero_id : std::string()},
        {"active_duration_sec", active_.active ? std::max(0, (int)std::lround(((active_.last_seen_mono >= active_.start_mono) ? active_.last_seen_mono : MonotonicSec()) - active_.start_mono)) : 0},
    };
}

json RunHistoryStore::ToJson(const GameDatabase& db, Lang lang) const {
    std::lock_guard<std::mutex> lk(mu_);
    int wins = 0, losses = 0, totalDur = 0;
    struct StatAgg { int runs = 0; int wins = 0; int losses = 0; };
    std::map<std::string, StatAgg> heroStats;
    std::map<std::string, StatAgg> souvStats;
    std::map<std::string, StatAgg> relicStats;

    json recArr = json::array();
    for (const auto& r : records_) {
        if (r.outcome == "win") wins++;
        else if (r.outcome == "loss") losses++;
        totalDur += r.duration_sec;

        auto& hs = heroStats[r.hero_id];
        hs.runs++;
        if (r.outcome == "win") hs.wins++;
        else if (r.outcome == "loss") hs.losses++;

        for (const auto& sId : r.souvenirs) {
            auto& ss = souvStats[sId];
            ss.runs++;
            if (r.outcome == "win") ss.wins++;
            else if (r.outcome == "loss") ss.losses++;
        }
        for (const auto& rId : r.relics) {
            auto& rs = relicStats[rId];
            rs.runs++;
            if (r.outcome == "win") rs.wins++;
            else if (r.outcome == "loss") rs.losses++;
        }

        const auto* h = db.FindHero(r.hero_id);
        json souvNames = json::array();
        for (const auto& s : r.souvenirs) souvNames.push_back(db.SouvenirName(s, lang));
        json relicNames = json::array();
        for (const auto& rl : r.relics) relicNames.push_back(db.ItemName(rl, lang));
        json invIcons = json::array();
        for (const auto& itId : r.inventory) {
            const auto* it = db.FindItem(itId);
            invIcons.push_back({
                {"id", itId},
                {"name", db.ItemName(itId, lang)},
                {"icon", it ? it->value("cdn_image", std::string()) : std::string()},
                {"is_antique", it ? it->value("is_antique", false) : false},
            });
        }

        recArr.push_back({
            {"id", r.id},
            {"started_at", r.started_at},
            {"ended_at", r.ended_at},
            {"duration_sec", r.duration_sec},
            {"hero_id", r.hero_id},
            {"hero_name", db.HeroName(r.hero_id, lang)},
            {"hero_icon", h ? h->value("cdn_image", std::string()) : std::string()},
            {"allies", r.allies},
            {"difficulty", r.difficulty},
            {"strategy", r.strategy},
            {"outcome", r.outcome},
            {"peak_gold", r.peak_gold},
            {"lives_left", r.lives_left},
            {"items", std::move(invIcons)},
            {"relics", r.relics},
            {"relic_names", std::move(relicNames)},
            {"souvenirs", r.souvenirs},
            {"souvenir_names", std::move(souvNames)},
            {"sideshows", r.sideshows},
        });
    }

    auto buildTopStats = [&](const std::map<std::string, StatAgg>& m, int kind) {
        std::vector<std::pair<std::string, StatAgg>> vec(m.begin(), m.end());
        std::sort(vec.begin(), vec.end(), [](const auto& a, const auto& b) {
            if (a.second.wins != b.second.wins) return a.second.wins > b.second.wins;
            return a.second.runs > b.second.runs;
        });
        if (vec.size() > 10) vec.resize(10);
        json out = json::array();
        for (const auto& [id, st] : vec) {
            int dec = st.wins + st.losses;
            int wr = dec > 0 ? (int)std::lround((double)st.wins * 100.0 / (double)dec) : 0;
            std::string name, icon;
            if (kind == 0) {
                name = db.HeroName(id, lang);
                if (const auto* h = db.FindHero(id)) icon = h->value("cdn_image", std::string());
            } else if (kind == 1) {
                name = db.SouvenirName(id, lang);
                if (const auto* sv = db.FindSouvenir(id)) icon = sv->value("cdn_image", std::string());
            } else {
                name = db.ItemName(id, lang);
                if (const auto* it = db.FindItem(id)) icon = it->value("cdn_image", std::string());
            }
            out.push_back({
                {"id", id},
                {"name", name},
                {"icon", icon},
                {"runs", st.runs},
                {"wins", st.wins},
                {"losses", st.losses},
                {"winrate_pct", wr},
            });
        }
        return out;
    };

    const int totalRuns = (int)records_.size();
    const int decided = wins + losses;
    const int wrPct = decided > 0 ? (int)std::lround((double)wins * 100.0 / (double)decided) : 0;
    const int avgDur = totalRuns > 0 ? totalDur / totalRuns : 0;

    json activeJson = nullptr;
    if (active_.active) {
        const auto* h = db.FindHero(active_.hero_id);
        activeJson = {
            {"hero_id", active_.hero_id},
            {"hero_name", db.HeroName(active_.hero_id, lang)},
            {"hero_icon", h ? h->value("cdn_image", std::string()) : std::string()},
            {"duration_sec", std::max(0, (int)std::lround(((active_.last_seen_mono >= active_.start_mono) ? active_.last_seen_mono : MonotonicSec()) - active_.start_mono))},
            {"peak_gold", active_.peak_gold},
            {"lives_left", active_.lives_left},
            {"relic_count", (int)active_.relics.size()},
            {"souvenir_count", (int)active_.souvenirs.size()},
        };
    }

    return {
        {"active_run", std::move(activeJson)},
        {"analytics", {
            {"total_runs", totalRuns},
            {"wins", wins},
            {"losses", losses},
            {"winrate_pct", wrPct},
            {"avg_duration_sec", avgDur},
            {"top_heroes", buildTopStats(heroStats, 0)},
            {"top_souvenirs", buildTopStats(souvStats, 1)},
            {"top_relics", buildTopStats(relicStats, 2)},
        }},
        {"records", std::move(recArr)},
    };
}

}  // namespace dh
