#include "advisor.h"
#include "http_body.h"
#include "shop_price.h"
#include "capture.h"
#include "http_server.h"
#include "hud_access.h"
#include "progress_store.h"
#include "sideshow_assist.h"
#include "ui_canvas.h"
#include "video_recorder.h"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <netfw.h>
#include <wrl/client.h>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace dh;
namespace fs = std::filesystem;
static void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
    std::cout << "PASS " << message << '\n';
}
static json offer(const json& scan, const std::string& id) {
    for (const auto& o : scan.at("offers"))
        if (o.at("matched_id") == id) return o;
    return nullptr;
}
static void paste(RgbaImage& image, const fs::path& file, int x, int y, int w, int h) {
    RgbaImage icon;
    if (!DecodeImageFile(file, icon)) throw std::runtime_error("Missing fixture PNG " + file.string());
    icon = ResizeBgra(icon, w, h);
    for (int row = 0; row < h; ++row)
        memcpy(&image.bgra[4 * ((y + row) * image.w + x)], &icon.bgra[4 * row * w], 4 * w);
}
static RgbaImage blank() {
    RgbaImage image;
    image.w = 1280;
    image.h = 788;
    image.bgra.resize(4 * image.w * image.h);
    return image;
}
namespace dh {
struct AppCoreTest {
    static void run(const fs::path& replayDir) {
        AppCore core;
        check(core.db_.Load(), "database loads");
        core.db_ready_ = true;
        auto& db = core.db_;
        core.vision_.Reload(&db);
        if (!core.vision_.Ready()) throw std::runtime_error("Missing resource: " + core.vision_.ResourceError());
        check(true, "R35 complete published snapshot is ready");
        auto clean = RunStateStore::DefaultState();
        auto& store = core.run_store_;
        store.ResetRun(false);
        auto before = store.Update({{"hero_id", "axe"}, {"inventory", {"item_sange", "item_ogre_axe", "item_magic_wand"}}, {"skill_levels", {4, 3, 2, 1}}, {"wishlist_items", {"item_heart"}}, {"skill_augment_boosts", {"Q"}}});
        auto after = store.RecordScan({{"engine", "ai"}, {"headline", "Example"}, {"screen_type", "shop"}}, true, false, false);
        for (auto k : {"hero_id", "inventory", "skill_levels", "wishlist_items", "skill_augment_boosts"})
            if (before[k] != after[k]) throw std::runtime_error(std::string("R07 lost ") + k);
        check(true, "R07 advice-only result preserves all run inputs");
        LocalDetection d;
        d.hero_id = "dazzle";
        d.skill_levels = {1, 0, 0, 0};
        d.screen_type = "gameplay";
        auto old = store.Update({{"gold", 7000}, {"allies", {"techies"}}, {"owned_souvenirs", {db.Souvenirs().begin().key()}}});
        auto scan = BuildLocalAdvice(d, db, old, "new");
        after = store.RecordScan(scan, true, true, false);
        check(after["hero_id"] == "dazzle" && after["inventory"].empty() && after["allies"].empty() &&
                  after["owned_souvenirs"].empty() && after["gold"].is_null(),
              "R08 hero change drops previous observations");
        store.ResetRun(false);
        int trees = 0;
        for (Lang lang : {Lang::En, Lang::Ru, Lang::ZhCn, Lang::ZhTw}) {
            for (const auto& i : db.Items().items()) {
                auto tree = db.GetItemTree(i.key(), {}, "", lang);
                if (tree["progress_pct"] != 0) throw std::runtime_error("R09 phantom progress for " + i.key());
                ++trees;
            }
        }
        check(db.GetItemTree("item_dagon_5", {}, "")["remaining_cost"] == 7400 &&
                  db.GetItemTree("item_magic_wand", {}, "")["remaining_cost"] == 460 &&
                  db.GetItemTree("item_travel_boots_2", {}, "")["remaining_cost"] == 4500,
              "R09 exact upgrade scroll and leaf costs");
        std::cout << "trees=" << trees << '\n';
        auto owned = db.GetItemTree("item_magic_wand", {"item_magic_wand"}, "");
        check(owned["owned"] == true && owned["is_composite"] == true && owned["tree"]["children"].size() == 3, "R49 owned item retains recipe");
        SkillContext skills;
        for (const auto& branch : db.Blessings()["branches"])
            if (branch["id"] == "spells") skills.meta_unlocked = branch["node_ids"].get<std::vector<std::string>>();
        int different = 0, planDiff = 0, difficultyDiff = 0;
        for (const auto& h : db.Heroes().items()) {
            auto explain = [&](const SkillContext& ctx) { return AdviseNextSkill(db, h.key(), {1, 1, 1, 0}, "balanced", true, Lang::En, ctx); };
            auto base = explain({});
            if (base != explain(skills)) ++different;
            SkillContext planned;
            planned.target_build_ids = {"item_dagon_5", "item_octarine_core", "item_kaya", "item_ethereal_blade", "item_bloodstone", "item_shivas_guard"};
            if (base != explain(planned)) ++planDiff;
            SkillContext hard;
            hard.difficulty = 6;
            if (base != explain(hard)) ++difficultyDiff;
        }
        check(different > 0, "R10 real spell nodes influence skills");
        check(planDiff > 0 && difficultyDiff > 0, "R54 planned items and selected difficulty influence advice");
        std::cout << "heroes with differences: meta=" << different << " plan=" << planDiff << " difficulty=" << difficultyDiff << '\n';
        d = {};
        d.hero_id = "legion_commander";
        d.screen_type = "shop";
        d.gold = 900;
        DetectedShopColumn first, second;
        first.target_id = "item_sange";
        first.col_index = 1;
        second.target_id = "item_echo_sabre";
        second.col_index = 2;
        DetectedShopComponent part;
        part.item_id = "item_ogre_axe";
        first.components = {part};
        part.has_discount = true;
        second.components = {part};
        d.shop_columns = {first, second};
        clean["wishlist_items"] = {"item_ogre_axe"};
        auto advise = [&](const std::vector<std::string>& nodes = std::vector<std::string>{}) { return BuildLocalAdvice(d, db, clean, "test", "sample", 1280, 788, false, Lang::En, nodes); };
        auto sale = offer(advise(), "item_ogre_axe");
        std::reverse(d.shop_columns.begin(), d.shop_columns.end());
        check(sale["price"] == 780 && sale["col_index"] == 2 && sale == offer(advise(), "item_ogre_axe"), "R14 offers invariant under column permutation");
        check(offer(advise({"discount_amount_1", "discount_amount_2", "discount_amount_3"}), "item_ogre_axe")["price"] == 730, "R16 learned discounts affect price");
        d.shop_columns[0].components[0].observed_price = 712;
        check(offer(advise(), "item_ogre_axe")["price"] == 712, "R16 observed price takes precedence");
        clean["gold"] = 5000;
        d.gold = -1;
        auto unknown = advise();
        check(unknown["detected_gold"].is_null() && unknown["action_mode"] != "BUY_ITEMS", "R12 historical gold cannot fund a purchase");
        d.shop_columns.clear();
        d.gold = 0;
        d.limited_offers = {{"evt_random_augment_legendary", "augment", 1, -1, 240}};
        auto lto = advise();
        check(lto["offers"][0]["verdict"] == "CONSIDER" && lto["action_mode"] != "BUY_ITEMS", "R13 unknown price and zero balance");
        d.gold = 700;
        d.lives = 1;
        d.shop_can_buy_life = true;
        d.limited_offers[0].price = 600;
        auto budget = advise();
        int cost = 0;
        for (const auto& o : budget["offers"])
            if (o["verdict"] == "BUY" || o["verdict"] == "MUST_BUY") cost += o["price"].get<int>();
        check(cost == 700, "R13 extra life reserves its full cost without item ID");
        d.gold = 5000;
        d.lives = 3;
        d.has_shard = true;
        d.limited_offers = {{"item_aghanims_shard", "item", 1, 1000, 250}};
        check(offer(advise(), "item_aghanims_shard").is_null(), "R15 consumed shard excluded");
        // Price, cooldown and ability are independent inputs to the same budget.
        clean = RunStateStore::DefaultState();
        d = {};
        d.screen_type = "shop";
        d.hero_id = "legion_commander";
        d.gold = 3120;
        const std::string glove = "item_dark_carnival_relic_stonehall_gauntlet";
        const std::string horn = "item_dark_carnival_relic_commanders_warhorn";
        d.limited_offers = {{glove, "souvenir", 1, 3120, 257}};
        check(offer(advise(), glove)["verdict"] == "MUST_BUY", "shop: hero souvenir at exact price");
        d.gold--;
        check(offer(advise(), glove)["verdict"] == "CONSIDER", "shop: one gold short");
        d.gold = 6000;
        d.limited_offers[0].price = -1;
        auto unknownPrice = advise();
        check(offer(unknownPrice, glove)["price"].is_null() && offer(unknownPrice, glove)["verdict"] == "CONSIDER" &&
              !unknownPrice.at("should_reroll").get<bool>(), "shop: obscured price cannot trigger a purchase or reroll");
        d.limited_offers = {{glove, "souvenir", 1, 3120, 256}, {horn, "souvenir", 1, 3120, 346}};
        auto two = advise();
        check(offer(two, glove)["verdict"] == "MUST_BUY" && offer(two, horn)["verdict"] == "CONSIDER",
              "shop: both limited offers visible and budget spent only once");
        d.shop_augment = {"legion_commander_gladiators_unite", "rare", false, 1600};
        auto combined = advise();
        check(offer(combined, horn)["reason"].get<std::string>().find("1840g") != std::string::npos &&
              combined["reroll_reason"].get<std::string>().find("1280g") != std::string::npos,
              "shop: shortfall includes lower-ranked purchases");
        d.shop_augment = {};
        d.owned_souvenir_ids = {glove};
        check(offer(advise(), glove)["verdict"] == "SKIP", "shop: skip an equipped souvenir");
        d.limited_offers.clear();
        d.gold = 495;
        d.shop_augment = {"legion_commander_moment_of_courage_dc", "common", false, 495};
        auto focused = advise();
        check(focused["offers"][0]["source"] == "shop_augment" && focused["action_mode"] == "BUY_ITEMS" &&
              focused["summary"].get<std::string>().find("Stonehall") != std::string::npos,
              "shop: standalone skill augment pairs with owned souvenir");
        auto sig = core.ModalSignature(d);
        d.shop_augment.has_curse = true;
        check(core.ModalSignature(d) != sig && advise()["offers"][0]["verdict"] == "SKIP", "shop: independent curse on scroll");
        d.shop_augment.has_curse = false;
        d.shop_augment.price = -1;
        check(advise()["offers"][0]["verdict"] == "CONSIDER", "shop: no blind purchase of a scroll");
        d.shop_augment = {};
        d.owned_souvenir_ids.clear();
        d.gold = 1250;
        part = {};
        part.observed_price = 1250;
        part.item_id = "item_ogre_axe";
        part.has_augment = true;
        part.augment_tier = "common";
        part.augment_target_id = "legion_commander_overwhelming_odds_dc";
        first.components = {part};
        part.augment_target_id = "legion_commander_press_the_attack";
        second.components = {part};
        d.shop_columns = {first, second};
        clean["wishlist_items"] = {"item_ogre_axe"};
        clean["skill_augment_boosts"] = {"Q"};
        auto pickQ = offer(advise(), "item_ogre_axe");
        clean["skill_augment_boosts"] = {"W"};
        auto pickW = offer(advise(), "item_ogre_axe");
        check(pickQ["col_index"] == 1 && pickW["col_index"] == 2 &&
              pickW["reason"].get<std::string>().find("Press The Attack") != std::string::npos,
              "shop: pin changes the best copy at the same price and rarity");
        sig = core.ModalSignature(d);
        d.shop_columns[1].components[0].augment_effect = {{"id","hp_regen"}, {"stat","hp_regen"}};
        check(sig != core.ModalSignature(d), "shop: text-only changes invalidate live advice");
        d.shop_columns[1].components[0].has_curse = true;
        check(offer(advise(), "item_ogre_axe")["col_index"] == 1, "shop: curse overrides the preferred copy");
        d.shop_columns.clear();
        d.gold = 30000;
        for (const auto& id : db.Heroes().at(d.hero_id).at("pool_souvenirs"))
            d.limited_offers.push_back({id.get<std::string>(), "souvenir", 1, 3120, 250});
        d.shop_augment = {"", "rare", false, 1600};
        auto crowded = advise();
        check(crowded["offers"].size() == 17 && offer(crowded, glove)["price"] == 3120,
              "shop: side offers not lost after six entries");
        clean = RunStateStore::DefaultState();
        d = {};
        for (const auto& h : db.Heroes().items()) {
            d.hero_id = h.key();
            auto plan = advise()["target_build"];
            json items = json::array();
            for (const auto& slot : plan) items.push_back(slot.at("id"));
            const auto& coreIds = db.rules.at("curated_pve_cores").at(h.key());
            if (items.size() != 6 || items != coreIds || db.GetStrategiesForHero(h.key())[0]["recommended_wishlist"] != items)
                throw std::runtime_error("Mismatched shop and strategy targets for " + h.key());
        }
        check(true, "shop: all 31 live builds agree with their strategies");
        d = {};
        d.screen_type = "event_choice";
        d.hero_id = "axe";
        DetectedEventCard splash;
        splash.icon_id = "evt_plunge";
        splash.stat_gain = "str";
        splash.stat_loss = "agi";
        splash.stat_amount = 30;
        splash.stat_loss_amount = 20;
        d.event_cards = {splash};
        auto event = advise();
        check(event["offers"][0]["name"].get<std::string>().find("20 AGI") != std::string::npos, "R19 Plunge uses separate gain and loss");
        auto beforeSig = core.ModalSignature(d);
        d.shop_can_buy_life = true;
        check(beforeSig != core.ModalSignature(d), "R30 modal signature includes life availability");
        auto image = blank();
        auto detected = core.vision_.Analyze(image, db, true);
        check(core.vision_.Analyze(image, db, true).skipped_unchanged, "R11 identical frame cache hit");
        image.bgra[4 * (640 * image.w + 460)] = 255;
        check(!core.vision_.Analyze(image, db, true).skipped_unchanged, "R30 footer-only change invalidates frame");
        auto icons = IconsDir();
        image = blank();
        int i = 0;
        for (const auto& item : db.Souvenirs().items()) {
            paste(image, icons / "souvenirs" / (item.key() + ".png"), 947 + 32 * i, 740, 30, 30);
            if (++i == 6) break;
        }
        auto six = core.vision_.Analyze(image, db);
        std::cout << "souvenir count=" << six.owned_souvenir_ids.size() << '\n';
        check(six.owned_souvenir_ids.size() == 6, "R18 six different HUD souvenirs");
        store.RecordScan({{"detected_souvenir_ids", six.owned_souvenir_ids}}, true, true, false);
        store.RecordScan({{"detected_souvenir_ids", {glove, horn, glove}}}, true, true, false);
        RunStateStore reloaded;
        reloaded.Load();
        check(reloaded.Snapshot()["owned_souvenirs"].size() == 8,
              "shop: distinct souvenirs from later scans survive restart beyond six equipment slots");
        store.ResetRun(false);
        for (auto [w, h] : {std::pair{1920, 1080}, std::pair{1920, 1200}, std::pair{2560, 1080}}) {
            RgbaImage wide;
            wide.w = w;
            wide.h = h;
            wide.bgra.resize(4 * w * h);
            double scale = h / 788.0;
            int slot = 0;
            for (const auto& entry : db.Souvenirs().items()) {
                paste(wide, icons / "souvenirs" / (entry.key() + ".png"), w - (int)std::lround((1280 - 947 - 32 * slot) * scale),
                      h - (int)std::lround(48 * scale), (int)std::lround(30 * scale), (int)std::lround(30 * scale));
                if (++slot == 6) break;
            }
            auto results = core.vision_.Analyze(wide, db);
            std::cout << "HUD " << w << "x" << h << " slots=" << results.owned_souvenir_ids.size() << '\n';
            check(results.owned_souvenir_ids.size() == 6, "R18 all six slots after aspect normalization");
        }
        image = blank();
        for (int y = 145; y < 380; ++y)
            for (int x = 65; x < 107; ++x) {
                auto p = &image.bgra[4 * (y * image.w + x)];
                p[0] = 10;
                p[1] = 165;
                p[2] = 230;
            }
        auto itemIcon = [&](std::string id, int x, int y, int w, int h) { paste(image, icons / "items" / (id + ".png"), x, y, w, h); };
        itemIcon("item_moon_shard", 223, 134, 56, 41);
        itemIcon("item_power_treads", 444, 134, 56, 41);
        itemIcon("item_hyperstone", 161, 220, 44, 32);
        itemIcon("item_hyperstone", 161, 325, 44, 32);
        itemIcon("item_robe", 382, 238, 44, 32);
        itemIcon("item_ogre_axe", 830, 260, 44, 32);
        itemIcon("item_sange", 830, 400, 44, 32);
        auto shop = core.vision_.Analyze(image, db);
        int repeated = 0, alternate = 0;
        std::set<std::string> limited;
        for (const auto& c : shop.shop_columns)
            for (const auto& p : c.components) {
                if (p.item_id == "item_hyperstone") ++repeated;
                if (p.item_id == "item_robe") ++alternate;
            }
        for (const auto& l : shop.limited_offers)
            limited.insert(l.id);
        std::cout << "physical offers=" << repeated << "," << alternate << ", LTO=" << json(limited) << '\n';
        check(repeated == 2 && alternate == 1 && limited.contains("item_sange") && limited.contains("item_ogre_axe"), "R17 duplicate parts, alternative variant and two limited offers");
        auto mixed = image;
        std::fill(mixed.bgra.begin() + 4 * (380 * mixed.w), mixed.bgra.begin() + 4 * (456 * mixed.w), 0);
        paste(mixed, icons / "souvenirs" / (glove + ".png"), 832, 400, 30, 30);
        auto mixedShop = core.vision_.Analyze(mixed, db);
        check(mixedShop.limited_offers.size() == 2 &&
              std::any_of(mixedShop.limited_offers.begin(), mixedShop.limited_offers.end(),
                  [&](const auto& o) {return o.kind == "souvenir" && o.id == glove && o.price < 0;}),
              "shop: a second limited slot can be a souvenir with no visible price");
        // Synthetic 4-column shop (shop_slot_1) with purple wood + footer gold (no 3-col goldLavka tab)
        // and two compact 35x25 MultipleLimitedTimeOffers (lto_slot_1) in shifted SpecialsSection (+110px).
        auto shop4 = blank();
        for (int y = 66; y < 647; ++y)
            for (int x = 17; x < 1144; ++x) {
                auto p = &shop4.bgra[4 * (y * shop4.w + x)];
                p[0] = 51;
                p[1] = 34;
                p[2] = 44;
            }
        for (int y = 636; y < 658; ++y)
            for (int x = 460; x < 540; ++x) {
                auto p = &shop4.bgra[4 * (y * shop4.w + x)];
                p[0] = 25;
                p[1] = 195;
                p[2] = 240;
            }
        auto pasteShop4 = [&](std::string id, int x, int y, int w, int h) { paste(shop4, icons / "items" / (id + ".png"), x, y, w, h); };
        pasteShop4("item_moon_shard", 113, 134, 56, 41);
        pasteShop4("item_power_treads", 334, 134, 56, 41);
        pasteShop4("item_yasha", 554, 134, 56, 41);
        pasteShop4("item_sange", 774, 134, 56, 41);
        pasteShop4("item_hyperstone", 51, 220, 44, 32);
        pasteShop4("item_robe", 271, 238, 44, 32);
        pasteShop4("item_blade_of_alacrity", 492, 225, 44, 32);
        pasteShop4("item_ogre_axe", 712, 230, 44, 32);
        pasteShop4("item_soul_ring", 940, 260, 35, 25);
        pasteShop4("item_pipe", 940, 338, 35, 25);
        auto hit4 = core.vision_.Analyze(shop4, db);
        std::set<std::string> targets4, comps4, lto4;
        for (const auto& c : hit4.shop_columns) {
            targets4.insert(c.target_id);
            for (const auto& p : c.components) comps4.insert(p.item_id);
        }
        for (const auto& l : hit4.limited_offers) lto4.insert(l.id);
        std::cout << "shop4 cols=" << hit4.shop_columns.size() << " targets=" << json(targets4)
                  << " comps=" << json(comps4) << " lto=" << json(lto4) << '\n';
        check(hit4.screen_type == "shop" && hit4.shop_columns.size() == 4 &&
              targets4.contains("item_moon_shard") && targets4.contains("item_power_treads") &&
              targets4.contains("item_yasha") && targets4.contains("item_sange") &&
              comps4.contains("item_hyperstone") && comps4.contains("item_robe") &&
              comps4.contains("item_blade_of_alacrity") && comps4.contains("item_ogre_axe") &&
              lto4.contains("item_soul_ring") && lto4.contains("item_pipe"),
              "shop: 4-column shop_slot_1 layout and compact 35x25 MultipleLimitedTimeOffers");
        // Verify 4-heart HUD lives detection (max_life_1)
        auto lives4 = blank();
        paste(lives4, icons / "heroes/legion_commander.png", 116, 5, 76, 43);
        for (int y = 48; y < 57; ++y)
            for (int x = 128; x < 176; ++x) {
                auto p = &lives4.bgra[4 * (y * lives4.w + x)];
                p[0] = 30;
                p[1] = 35;
                p[2] = 220;
            }
        check(core.vision_.Analyze(lives4, db).lives == 4, "hud: 4 lives (max_life_1) detected");
        auto file = icons / "heroes/axe.png", hidden = file;
        hidden += L".fixture";
        fs::rename(file, hidden);
        core.vision_.Reload(&db);
        bool failed = !core.vision_.Ready() && core.vision_.ResourceError().find("axe.png") != std::string::npos;
        fs::rename(hidden, file);
        core.vision_.Reload(&db);
        check(failed && core.vision_.Ready(), "R35 missing one mandatory icon is diagnosed and recovers");
        if (!replayDir.empty()) {
            std::map<std::string, int> screens;
            bool exchange = false, upload = false;
            for (const auto& f : fs::directory_iterator(replayDir)) {
                if (f.path().extension() != L".jpg") continue;
                RgbaImage frame;
                if (!DecodeImageFile(f.path(), frame)) throw std::runtime_error("Invalid replay");
                auto hit = core.vision_.Analyze(frame, db);
                ++screens[hit.screen_type];
                if (f.path().stem() == L"17f5fb37df82" || f.path().stem() == L"d1a93ea1c04e") {
                    const bool pipe = f.path().stem() == L"17f5fb37df82";
                    auto compacted = core.vision_.Analyze(CompactUltrawideDota(frame), db);
                    auto compactAdvice = BuildLocalAdvice(compacted, db, RunStateStore::DefaultState(), "compact");
                    check(offer(compactAdvice, pipe ? "item_pipe" : "item_ogre_axe")["price"] == (pipe ? 2906 : 1000),
                          "shop: ultrawide compact capture preserves discounted and red prices");
                }
                if (f.path().stem() == L"abd79d6080b9" || f.path().stem() == L"fec20499f3de" ||
                    f.path().stem() == L"fffe05c4e18b") {
                    const bool jaw = f.path().stem() == L"abd79d6080b9";
                    std::string id = jaw ? "item_dark_carnival_relic_jaw_of_the_vile" : "item_dark_carnival_relic_tether";
                    const int expected = jaw ? 2808 : 4056;
                    auto scan = BuildLocalAdvice(hit, db, RunStateStore::DefaultState(), "shop");
                    auto special = offer(scan, id);
                    check(special.is_object() && special["source"] == "limited_offer" &&
                          special["price"] == expected && hit.shop_augment.price == (jaw ? 990 : 495),
                          "shop: recorded souvenir and standalone prices survive ranking");
                    if (jaw) {
                        check(hit.shop_augment.effect.value("stat", "") == "hp_regen" &&
                              offer(scan, "item_blade_of_alacrity").value("augment_id", "").ends_with("shield_duration") &&
                              offer(scan, "item_hyperstone").value("augment_id", "").ends_with("shard_barrier_per_captain"),
                              "shop: two augments on one ability distinguished by label");
                        // Construct an exact pixel-accurate 4-column shop from real Dota 2 scan abd79d6080b9:
                        // shift cols 0..2 left by 110px, duplicate col 1 (Sange) into col 3, shift Specials right by 110px.
                        auto canon = CanonicalizeTo1280x788(frame);
                        auto real4 = canon;
                        auto copyBand = [&](int srcX, int dstX, int w, int y0, int y1) {
                            for (int y = y0; y < y1; ++y)
                                memcpy(&real4.bgra[4 * (y * real4.w + dstX)],
                                       &canon.bgra[4 * (y * canon.w + srcX)], (size_t)w * 4);
                        };
                        copyBand(141, 31, 660, 75, 622);   // Cols 0, 1, 2 shifted -110px
                        copyBand(361, 691, 220, 75, 622);  // Col 3 (Sange)
                        copyBand(810, 920, 226, 75, 622);  // SpecialsSection shifted +110px
                        auto hitReal4 = core.vision_.Analyze(real4, db);
                        auto scanReal4 = BuildLocalAdvice(hitReal4, db, RunStateStore::DefaultState(), "shop4");
                        auto jawReal4 = offer(scanReal4, "item_dark_carnival_relic_jaw_of_the_vile");
                        std::cout << "real4 screen=" << hitReal4.screen_type << " cols=" << hitReal4.shop_columns.size()
                                  << " scroll=" << hitReal4.shop_augment.price << " jaw=" << jawReal4.value("price", -1)
                                  << " life=" << hitReal4.shop_life_price << " lives=" << hitReal4.lives
                                  << " gold=" << hitReal4.gold << '\n';
                        check(hitReal4.screen_type == "shop" && hitReal4.shop_columns.size() == 4 &&
                              hitReal4.shop_columns[0].target_id == "item_yasha" &&
                              hitReal4.shop_columns[1].target_id == "item_sange" &&
                              hitReal4.shop_columns[2].target_id == "item_assault" &&
                              hitReal4.shop_columns[3].target_id == "item_sange" &&
                              hitReal4.shop_augment.price == 990 &&
                              hitReal4.shop_augment.effect.value("stat", "") == "hp_regen" &&
                              jawReal4.is_object() && jawReal4["price"] == 2808 &&
                              hitReal4.shop_life_price == 595 && hitReal4.lives == 2 &&
                              hitReal4.gold == 3827 &&
                              offer(scanReal4, "item_blade_of_alacrity").value("augment_id", "").ends_with("shield_duration") &&
                              offer(scanReal4, "item_hyperstone").value("augment_id", "").ends_with("shard_barrier_per_captain"),
                              "shop: real-pixel 4-column layout preserves all 4 columns, prices, scroll, LTO and lives");
                    }
                }
                if (f.path().stem() == L"e5e960ca36b1") {
                    check(hit.screen_type == "shop" && hit.shop_columns.size() >= 2,
                          "shop: tooltip covering left ShopTab still detects shop");
                }
                if (f.path().stem() == L"b8d1aecfaf28") {
                    auto scan = BuildLocalAdvice(hit, db, RunStateStore::DefaultState(), "shop");
                    check(hit.shop_augment.effect.value("stat", "") == "AbilityCooldown" &&
                          hit.shop_augment.price == 495 && std::any_of(scan.at("offers").begin(), scan.at("offers").end(),
                          [](const json& o) {return o.value("source", "") == "shop_augment" && o.at("verdict") == "MUST_BUY";}),
                          "shop: recorded cooldown scroll benefits Warhorn");
                }
                if (f.path().stem() == L"abd79d6080b9") {
                    auto previousAi = core.analyzeAi_;
                    json observedShop;
                    core.analyzeAi_ = [&](const auto&, int, int, const auto&, const json& input,
                                          const auto&, const auto&, const auto&, json& response, std::string&) {
                        auto context = BuildAiContext(input, "");
                        observedShop = context["observed"]["shop"];
                        response = {{"engine", "ai"}, {"headline", "fixture"}, {"screen_type", "shop"}};
                        return true;
                    };
                    std::vector<uint8_t> bytes;
                    ReadFileBytes(f.path(), bytes);
                    std::string error;
                    auto reply = core.RunManualScan("upload", "", &bytes, "ai", error);
                    core.analyzeAi_ = [](const auto&, int, int, const auto&, const json&, const auto&, const auto&,
                                         const auto&, json& response, std::string&) {
                        response = {{"engine", "ai"}, {"headline", "invalid purchase"}, {"screen_type", "shop"},
                                    {"offers", json::array({{{"price", 3000}, {"verdict", "BUY"}},
                                                            {{"price", 1000}, {"verdict", "BUY"}}})}};
                        return true;
                    };
                    auto tooExpensive = core.RunManualScan("upload", "", &bytes, "ai", error);
                    core.analyzeAi_ = previousAi;
                    check(reply.is_object() && observedShop["shop_augment"]["price"] == 990 &&
                          observedShop["limited_offers"][0]["price"] == 2808 &&
                          observedShop["limited_offers"][0]["kind"] == "souvenir" &&
                          observedShop["components"].size() >= 2, "shop: AI context includes side offers and component modifiers");
                    check(reply["scan"]["engine"] == "ai" && reply["scan"]["offers"].size() == 2 &&
                          tooExpensive["scan"]["engine"] == "local" && tooExpensive["scan"]["headline"] != "invalid purchase",
                          "shop: missing side slots restored, conflicting AI budget replaced");
                }
                if (frame.w == 1280 && frame.h == 788 && hit.screen_type == "shop" &&
                    std::any_of(hit.shop_columns.begin(), hit.shop_columns.end(), [](const auto& c) { return c.target_id == "item_echo_sabre"; }) &&
                    std::any_of(hit.limited_offers.begin(), hit.limited_offers.end(), [](const auto& l) { return l.id == "item_soul_ring"; })) {
                    int axe = -1;
                    for (const auto& c : hit.shop_columns)
                        for (const auto& p : c.components)
                            if (p.item_id == "item_ogre_axe") axe = p.observed_price;
                    std::cout << "recorded prices: axe=" << axe << " limited=" << hit.limited_offers.front().price << " life=" << hit.shop_life_price << '\n';
                    check(axe == 975 && hit.limited_offers.front().price == 628 && hit.shop_life_price == 595, "R16 actual shop labels 975, 628, 595");
                }
                if (hit.strange_exchange_detected) {
                    std::vector<std::string> all;
                    for (auto& n : db.Blessings()["nodes"].items())
                        all.push_back(n.key());
                    core.SetMetaUnlocked(all);
                    core.vision_.ResetFrameCache();
                    for (int t = 0; t < 5; t++)
                        core.ProcessLiveFrame(frame, core.GetSettings());
                    check(core.meta_store_.GetUnlocked().size() == hit.detected_unlocked_nodes.size(), "R11 stable exchange reconciliation");
                    std::cout << "exchange=" << hit.detected_unlocked_nodes.size() << '\n';
                    exchange = true;
                }
                if (!upload) {
                    std::vector<uint8_t> bytes;
                    ReadFileBytes(f.path(), bytes);
                    std::string err;
                    auto result = core.RunManualScan("upload", "", &bytes, "local", err);
                    check(result.is_object() && result["scanning"] == false && result["scan"]["capture_source"] == "uploaded_image", "R37 successful local upload returns idle");
                    upload = true;
                }
            }
            check(exchange && upload, "saved frames include both scenarios");
            std::cout << "replay screens=" << json(screens) << '\n';
        }
        std::string raw;
        auto snapshot = store.Snapshot();
        std::string oldFile;
        ReadFileString(RunStatePath(), oldFile);
        HANDLE lockFile = CreateFileW(RunStatePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (lockFile == INVALID_HANDLE_VALUE) throw std::runtime_error("state fixture missing");
        bool caught = false;
        try {
            store.Update({{"difficulty", 5}});
        } catch (const std::runtime_error&) {
            caught = true;
        }
        CloseHandle(lockFile);
        check(caught && store.Snapshot() == snapshot && ReadFileString(RunStatePath(), raw) && raw == oldFile, "R27 failed replacement preserves memory and disk snapshot");
        std::vector<uint8_t> body;
        std::string readError;
        auto transfer = [&](bool queryOk, size_t length) {
            int calls = 0;
            return ReadResponseBody(128, length, [&](unsigned long& n) { n=calls++?0:3;return calls==1 || queryOk; }, [](uint8_t* p, unsigned long n, unsigned long& got) {memcpy(p,"abc",n);got=n;return true; }, body, readError);
        };
        check(!transfer(false, 3) && body.empty() && !transfer(true, 6) && body.empty() && transfer(true, 3) && body.size() == 3, "R28 error, truncated response and clean EOF");
        core.settings_.openai_api_key = "fixture";
        core.capture_ = [](const std::string&, bool, CaptureFrame& c) { c.img=blank();c.source="fixture_window";return true; };
        bool throws = false;
        core.analyzeAi_ = [&](const auto&, int, int, const auto&, const json& state, const auto&, const auto&, const auto&, json& out, std::string& error) {
            if (throws) throw std::runtime_error("simulated network error");
            error = "fixture unavailable";
            return false;
        };
        std::string scanError;
        auto rejected = core.AskAiWithFullContext("", scanError);
        check(rejected.is_null() && core.ai_pinned_sig_.empty() && !core.scanning_, "R29 unsuccessful AI never pins a previous result");
        throws = true;
        rejected = core.AskAiWithFullContext("", scanError);
        check(rejected.is_null() && !core.scanning_, "R29 exception clears scanning");
        core.analyzeAi_ = [](const auto&, int, int, const auto&, const json& state, const auto&, const auto&, const auto&, json& out, std::string&) {
            out = {{"engine", "ai"}, {"headline", "test reply"}};
            return state.contains("observed") && state.contains("meta_unlocked");
        };
        auto accepted = core.AskAiWithFullContext("", scanError);
        check(accepted.is_object() && accepted["scanning"] == false && !core.ai_pinned_sig_.empty() &&
                  accepted["scan"]["capture_source"] == "fixture_window",
              "R37/R52 successful AI reports final state and actual source");
        AppCore::WsPeer peer{};
        peer.socket = ~uintptr_t{0};
        for (int n = 0; n < 100; n++)
            peer.Enqueue("live_update", std::to_string(n));
        peer.Enqueue("scan_result", "done");
        peer.Enqueue("pong", "ack", 10);
        check(peer.queue.size() == 3 && peer.queue[0].payload == "99" && peer.queue[2].opcode == 10, "R25 single ordered queue coalesces stale live updates");
        for (int n = 0; n < 16; n++)
            peer.Enqueue("scan_result", "done");
        check(peer.stopped && peer.queue.size() <= 12, "R25 slow consumer queue remains bounded");
        check(!ValidImageSize(16384, 16384) && ValidImageSize(3840, 2160), "R31 upper decoded pixel budget");
        auto ai = BuildAiContext({{"difficulty", 5}, {"allies", {"axe"}}, {"strategy_name", "build"}, {"skill_augment_boosts", {"Q"}}, {"meta_unlocked", {"spell_amp_1"}}, {"observed", {{"gold", nullptr}}}, {"gold", 900}, {"openai_api_key", "fixture-secret"}}, "example");
        check(ai["difficulty"] == 5 && ai["last_known"]["gold"] == 900 && ai["observed"]["gold"].is_null() &&
                  ai.contains("allies") && ai.contains("meta_unlocked") && !ai.contains("openai_api_key"),
              "R52 structured AI context excludes secrets");
        std::vector<uint8_t> published;
        check(PublicWebFile("index.html") && !PublicWebFile("settings.json") &&
                  ReadPublishedFile(WebDir(), "index.html", published),
              "R02 only published paths served");
        check(!PublicWebFile("settings.json") && !ReadPublishedFile(WebDir(), "missing.png", published) &&
                  !ReadPublishedFile(WebDir(), SettingsPath().generic_string(), published),
              "R02 file containment and missing-file handling");
        CaptureFrame absent;
        check(!CaptureScreen("unknown", false, absent) && absent.img.empty(), "R04 monitor capture requires an explicit monitor mode");
        if (!FindWindowW(nullptr, L"Dota 2")) check(!CaptureScreen("dota", true, absent), "R04 missing Dota returns no screenshot");
        auto stable = store.Snapshot();
        WriteFileString(RunStatePath(), R"({"hero_id":"axe","skill_levels":"legacy-invalid","difficulty":"bad","gold":100})");
        RunStateStore migratedState;
        migratedState.Load();
        auto loaded = migratedState.Snapshot();
        check(loaded["hero_id"] == "axe" && loaded["gold"] == 100 && loaded["skill_levels"].is_array() && loaded["difficulty"] == 1, "R26 invalid legacy fields discarded individually");
        WriteFileString(RunStatePath(), stable.dump());
        const std::string abc = "abc";
        check(Sha256Hex((const uint8_t*)abc.data(), 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" &&
                  Base64Encode((const uint8_t*)Sha1Raw((const uint8_t*)abc.data(), 3).data(), 20) == "qZk+NkcGgWq6PiVxeFDCbJzQ2J0=",
              "R23 SHA-1 and SHA-256 reference vectors");
        // Fixture paths shadow any developer profile or real API credentials.
        WriteFileString(UserDataDir() / ".env", "HOST=127.0.0.1\nPORT=18888\nDOTA_PATH=C:/fixture-game\nOPENAI_REASONING_EFFORT=medium\n");
        auto envSettings = Settings::Load();
        check(envSettings.host == "127.0.0.1" && envSettings.port == 18888 && envSettings.dota_path == "C:/fixture-game" && envSettings.reasoning_effort == "medium", "R44 documented environment values loaded");
        auto wire = BuildVisionRequest(envSettings, "system", ai.dump(), "YQ==");
        auto serialized = json::parse(wire.dump());
        check(serialized["reasoning_effort"] == "medium" && json::parse(serialized["messages"][1]["content"][0]["text"].get<std::string>()) == ai, "R44/R52 serialized model effort and structured prompt");
        envSettings.openai_model = "gpt-4o";
        check(!BuildVisionRequest(envSettings, "system", "{}", "YQ==").contains("reasoning_effort"), "R44 optional effort omitted for non-reasoning model");
        WriteFileString(SettingsPath(), R"({"openai_api_key":"legacy-fixture","hotkey":"F10"})");
        auto migrated = Settings::Load();
        ReadFileString(SettingsPath(), raw);
        check(migrated.openai_api_key == "legacy-fixture" && raw.find("legacy-fixture") == std::string::npos && migrated.hotkey == "F10", "R06 legacy plaintext migrates without losing other settings");
        Settings settings = core.GetSettings();
        settings.openai_api_key = "test-key-private";
        settings.Save();
        ReadFileString(SettingsPath(), raw);
        check(raw.find("test-key-private") == std::string::npos && Settings::Load().openai_api_key == "test-key-private" && !settings.PublicJson().contains("openai_api_key"), "R06 Windows DPAPI persistence and redaction");
        std::string credentialBefore;
        ReadFileString(SettingsPath(), credentialBefore);
        HANDLE configLock = CreateFileW(SettingsPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (configLock == INVALID_HANDLE_VALUE) throw std::runtime_error("settings file lock failed");
        bool configFailed = false;
        try {
            settings.Save();
        } catch (const std::runtime_error&) {
            configFailed = true;
        }
        CloseHandle(configLock);
        check(configFailed && ReadFileString(SettingsPath(), raw) && raw == credentialBefore, "R27 failed settings write reports error and preserves old file");
        std::vector<uint8_t> jpg;
        auto protectedScan = ScansDir() / "write-check.jpg";
        WriteFileString(protectedScan, "previous");
        HANDLE scanLock = CreateFileW(protectedScan.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (scanLock == INVALID_HANDLE_VALUE) throw std::runtime_error("scan file lock failed");
        bool persisted = SaveScanJpeg(blank(), "write-check", jpg);
        CloseHandle(scanLock);
        check(!persisted && !jpg.empty() && ReadFileString(protectedScan, raw) && raw == "previous", "R27 encoded JPEG not reported saved after write refusal");
        settings.openai_api_key.clear();
        settings.Save();
        check(Settings::Load().openai_api_key.empty(), "R06 credential removal");
        UpdateInfo update;
        std::string err;
        check(!DownloadAndLaunchInstaller(update, err) && !err.empty(), "R01 rejected unverified release metadata");
        update.available = true;
        update.latest_version = "99.0.0";
        update.asset_name = "DotaHelperSetup.exe";
        const auto official = std::string("https://github.com/") + kGithubRepo + "/releases/download/v99.0.0/DotaHelperSetup.exe";
        update.download_url = official;
        std::vector<uint8_t> verified = {'a', 'b', 'c'};
        update.asset_bytes = 3;
        update.digest = "sha256:" + Sha256Hex(verified.data(), verified.size());
        check(update.Action() == UpdateAction::Download && !DownloadAndLaunchInstaller(update, err),
              "R01 unsigned update offers browser download only");
        update.trusted_publisher = true;
        check(update.Action() == UpdateAction::Install, "R01 signed app offers verified installation");
        update.download_url = official + ".other";
        check(update.Action() == UpdateAction::None, "R01 unexpected release link has no action");
        update.download_url = official;
        update.digest.back() = 'x';
        check(update.Action() == UpdateAction::None, "R01 malformed release digest has no action");
        update.digest = "sha256:" + Sha256Hex(verified.data(), verified.size());
        update.available = false;
        check(update.Action() == UpdateAction::None, "R01 current version offers no update");
        update.available = true;
        check(ReleaseContentMatches(update, verified), "R01 genuine catalogue digest and expected byte count");
        verified.back() = 'd';
        check(!ReleaseContentMatches(update, verified), "R01 wrong digest rejected");
        if (VerifiedPublisherKey(ExeDir() / L"DotaHelperChecks.exe").empty()) {
            check(!DownloadAndLaunchInstaller(update, err), "R01 unsigned desktop fails closed before download");
        }
        wchar_t signedA[32768]{}, signedB[32768]{};
        if (GetEnvironmentVariableW(L"DH_SIGNED_A", signedA, 32768) && GetEnvironmentVariableW(L"DH_SIGNED_B", signedB, 32768)) {
            auto a = VerifiedPublisherKey(signedA), b = VerifiedPublisherKey(signedB);
            check(!a.empty() && !b.empty() && a != b, "R01 two authentic Windows signatures yield distinct publisher keys");
        }
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            Microsoft::WRL::ComPtr<INetFwRule> rule;
            const auto exe = (ExeDir() / "DotaHelper.exe").wstring();
            if (FAILED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rule)))) throw std::runtime_error("Firewall COM object unavailable");
            check(ConfigurePrivateFirewallRule(rule.Get(), 8210, exe) && MatchesPrivateFirewallRule(rule.Get(), 8210, exe), "R42 in-memory Windows rule matches port, subnet, executable and private profile");
            check(!MatchesPrivateFirewallRule(rule.Get(), 8211, exe) && !MatchesPrivateFirewallRule(rule.Get(), 8210, L"other.exe"), "R42 other port or program rejected");
            rule->put_Profiles(NET_FW_PROFILE2_PUBLIC);
            check(!MatchesPrivateFirewallRule(rule.Get(), 8210, exe), "R42 public profile rejected");

            Microsoft::WRL::ComPtr<INetFwRule> legacy;
            if (FAILED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&legacy))))
                throw std::runtime_error("Legacy firewall fixture unavailable");
            BSTR port = SysAllocString(L"8210");
            const bool configured = SUCCEEDED(legacy->put_Protocol(NET_FW_IP_PROTOCOL_TCP)) && SUCCEEDED(legacy->put_LocalPorts(port)) &&
                SUCCEEDED(legacy->put_Profiles(NET_FW_PROFILE2_PRIVATE | NET_FW_PROFILE2_DOMAIN)) &&
                SUCCEEDED(legacy->put_Direction(NET_FW_RULE_DIR_IN)) && SUCCEEDED(legacy->put_Action(NET_FW_ACTION_ALLOW)) &&
                SUCCEEDED(legacy->put_Enabled(VARIANT_TRUE));
            SysFreeString(port);
            check(configured && ClassifyPhoneRule(legacy.Get(), 8210, exe) == PhoneRuleMatch::Legacy &&
                  !MatchesPrivateFirewallRule(legacy.Get(), 8210, exe), "R42 previous Domain+Private TCP rule allows the phone");
            check(ClassifyPhoneRule(legacy.Get(), 8211, exe) == PhoneRuleMatch::None, "R42 legacy rule for a different port rejected");
            legacy->put_Enabled(VARIANT_FALSE);
            check(ClassifyPhoneRule(legacy.Get(), 8210, exe) == PhoneRuleMatch::None, "R42 disabled legacy rule rejected");
            legacy->put_Enabled(VARIANT_TRUE);
            legacy->put_Action(NET_FW_ACTION_BLOCK);
            check(ClassifyPhoneRule(legacy.Get(), 8210, exe) == PhoneRuleMatch::None, "R42 block rule never counted as an allow");
            legacy->put_Action(NET_FW_ACTION_ALLOW);
            BSTR remote = SysAllocString(L"192.0.2.1");
            const HRESULT restricted = legacy->put_RemoteAddresses(remote);
            SysFreeString(remote);
            check(SUCCEEDED(restricted) && ClassifyPhoneRule(legacy.Get(), 8210, exe) == PhoneRuleMatch::None,
                  "R42 address-restricted rule is not mistaken for the legacy allow");
        }
        CoUninitialize();
        core.SetHotkeyStatus(settings.hotkey, false);
        check(!core.HotkeyStatus().at("active").get<bool>(), "R41 failed registration is visible");
        UINT mods = 0, vk = 0;
        check(ParseHotkey("Ctrl+Shift+F8", mods, vk) && !ParseHotkey("Ctrl+Oops+S", mods, vk), "R41 parsed and rejected key specifications");
        UiCanvas canvas;
        check(canvas.Init(), "R24 DirectWrite initialized");
        canvas.Resize(320, 180, 1.f);
        canvas.Clear(0x102030);
        canvas.Resize(640, 360, 1.5f);
        canvas.Clear(0x294665);
        auto previousWidth = canvas.WidthDip();
        canvas.Resize(INT_MAX, INT_MAX, 1.f);
        check(canvas.WidthDip() == previousWidth, "R24 rejected surface leaves previous geometry intact");
        check(canvas.WidthDip() > 400 && canvas.HeightDip() > 230, "R24 resized DIB usable at changed DPI");
        std::vector<std::thread> tasks;
        for (int n = 0; n < 6; ++n)
            tasks.emplace_back([] {for(int j=0;j<20;++j){GetResourceStats();MonotonicSec();} });
        for (auto& task : tasks)
            task.join();
        auto stats = GetResourceStats();
        check(stats.cpu_pct >= 0 && stats.cpu_pct <= 100, "R51 concurrent telemetry");

        // Developer video recorder checks: sizing, BT.709 BGRA->NV12, and end-to-end 60fps H.264 MP4 encoding
        int rw = 0, rh = 0;
        ComputeRecordSize(1920, 1080, rw, rh);
        check(rw == 1280 && rh == 720, "dev recorder maps 1080p to 1280x720");
        ComputeRecordSize(2560, 1440, rw, rh);
        check(rw == 1280 && rh == 720, "dev recorder maps 1440p to 1280x720");
        ComputeRecordSize(3440, 1440, rw, rh);
        check(rw == 1720 && rh == 720 && (rw & 1) == 0 && (rh & 1) == 0, "dev recorder keeps 720p crisp height on 21:9 ultrawide");
        ComputeRecordSize(3840, 1080, rw, rh);
        check(rw == 1920 && rh == 540 && (rw & 1) == 0 && (rh & 1) == 0, "dev recorder caps super-ultrawide width at 1920px");
        ComputeRecordSize(960, 540, rw, rh);
        check(rw == 960 && rh == 540, "dev recorder never upscales smaller windows");
        ComputeRecordSize(1024, 768, rw, rh);
        check(rw == 960 && rh == 720, "dev recorder caps 4:3 height at 720p");

        // Verify blank loading-screen immunity & lives==0 final-life urgency
        {
            auto emptyHit = core.vision_.Analyze(blank(), db);
            check(emptyHit.owned_souvenir_ids.empty() && emptyHit.screen_type == "other",
                  "blank loading screen produces zero false souvenir or modal detections");
            LocalDetection zeroLifeDet;
            zeroLifeDet.screen_type = "shop";
            zeroLifeDet.hero_id = "axe";
            zeroLifeDet.gold = 950;
            zeroLifeDet.lives = 0;
            zeroLifeDet.shop_can_buy_life = true;
            zeroLifeDet.shop_life_price = 800;
            auto zeroLifeScan = BuildLocalAdvice(zeroLifeDet, db, RunStateStore::DefaultState(), "life0");
            bool lifeMustBuy = false;
            for (const auto& o : zeroLifeScan.value("offers", json::array())) {
                if (o.value("name", "").find("+1") != std::string::npos && o.value("verdict", "") == "MUST_BUY") lifeMustBuy = true;
            }
            check(lifeMustBuy, "advisor treats 0 remaining lives as MUST_BUY urgency");
        }

        // Mystery Box engine sanity check (+ optional full 60 FPS real MP4 verification when DH_MYSTERY_BOX_MP4 is set)
        {
            MysteryBoxEngine mb;
            auto initSt = mb.GetState();
            auto initJson = initSt.ToJson();
            check(!initSt.active && initJson["cells"].size() == 24 && initJson["phase"] == "idle",
                  "MysteryBoxEngine initial state & JSON schema valid");
            check(!mb.IsFinished(), "MysteryBoxEngine does not report finished before frame 1");
            {
                RgbaImage firstF;
                firstF.w = 640; firstF.h = 360;
                firstF.bgra.assign((size_t)firstF.w * firstF.h * 4, 20);
                bool firstChanged = mb.ProcessFrame(firstF, 1.0);
                auto st1 = mb.GetState();
                check(firstChanged && st1.active && st1.phase == MysteryPhase::WaitingReveal && !mb.IsFinished(),
                      "MysteryBoxEngine publishes active WaitingReveal on frame 1");
                mb.Reset();
            }
            // High-FPS (158 Hz) + TAA noise + late golden-hero Heart occlusion regression check:
            // Must NOT abort 6s Revealing early at 3s from 158Hz noise, must preserve Heart under late gold aura,
            // and must NOT count fake shuffle steps during noisy settled 24-lid pauses!
            {
                constexpr int fw = 1280, fh = 536;
                constexpr float kLidY[4] = {0.1213f, 0.2313f, 0.3694f, 0.5485f};
                constexpr float kLidDx[4] = {0.1552f, 0.1746f, 0.1970f, 0.2265f};
                constexpr float kRewY[4] = {0.1570f, 0.2640f, 0.3980f, 0.5630f};
                constexpr float kRewDx[4] = {0.1490f, 0.1650f, 0.1850f, 0.2100f};
                auto paintRect = [&](RgbaImage& img, int cx, int cy, int rx, int ry, uint8_t b, uint8_t g, uint8_t r) {
                    for (int y = std::max(0, cy - ry); y <= std::min(img.h - 1, cy + ry); y++) {
                        uint8_t* rp = img.bgra.data() + (size_t)y * img.w * 4;
                        for (int x = std::max(0, cx - rx); x <= std::min(img.w - 1, cx + rx); x++) {
                            rp[x * 4 + 0] = b; rp[x * 4 + 1] = g; rp[x * 4 + 2] = r; rp[x * 4 + 3] = 255;
                        }
                    }
                };
                auto makeNoisyRing = [&](const RgbaImage& base) {
                    std::array<RgbaImage, 4> ring;
                    for (int k = 0; k < 4; k++) {
                        ring[k] = base;
                        uint32_t s = (uint32_t)(k + 1) * 2654435761u;
                        for (size_t i = 0; i < ring[k].bgra.size(); i += 4) {
                            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
                            int d = (int)(s % 5u) - 2;
                            ring[k].bgra[i + 0] = (uint8_t)std::clamp((int)ring[k].bgra[i + 0] + d, 0, 255);
                            ring[k].bgra[i + 1] = (uint8_t)std::clamp((int)ring[k].bgra[i + 1] + d, 0, 255);
                            ring[k].bgra[i + 2] = (uint8_t)std::clamp((int)ring[k].bgra[i + 2] + d, 0, 255);
                        }
                    }
                    return ring;
                };
                // Layout: slot 17 (r2c5) = Life; slots 2,19,20,21 = Tome; 12 Big500; 7 Small150
                auto buildReveal = [&](bool goldHeroOnHeart) {
                    RgbaImage img; img.w = fw; img.h = fh;
                    img.bgra.assign((size_t)fw * fh * 4, 24);
                    for (size_t i = 3; i < img.bgra.size(); i += 4) img.bgra[i] = 255;
                    static constexpr int kKind[24] = {
                        2, 2, 3, 2, 2, 2,
                        2, 2, 2, 1, 2, 1,
                        2, 1, 1, 1, 2, 4,
                        2, 3, 3, 3, 1, 1,
                    };
                    for (int i = 0; i < 24; i++) {
                        int r = i / 6, c = i % 6;
                        int cx = (int)std::lround(fw * 0.5f + (c - 2.5f) * kRewDx[r] * fh);
                        int cy = (int)std::lround(kRewY[r] * fh);
                        if (kKind[i] == 4) {
                            paintRect(img, cx, cy, 12, 12, 30, 35, 225);  // Red Heart
                            if (goldHeroOnHeart) {
                                // Simulate Dawnbreaker walking onto r2c5 late: huge gold aura overlapping Heart!
                                paintRect(img, cx + 4, cy + 4, 16, 16, 40, 210, 245);
                            }
                        } else if (kKind[i] == 3) {
                            paintRect(img, cx, cy, 12, 12, 210, 120, 40);  // Blue Tome
                        } else if (kKind[i] == 2) {
                            paintRect(img, cx, cy, 12, 12, 40, 200, 240);  // Big 500g
                        } else {
                            paintRect(img, cx, cy, 5, 5, 40, 195, 235);    // Small 150g
                        }
                    }
                    return img;
                };
                RgbaImage boxesBase; boxesBase.w = fw; boxesBase.h = fh;
                boxesBase.bgra.assign((size_t)fw * fh * 4, 24);
                for (size_t i = 3; i < boxesBase.bgra.size(); i += 4) boxesBase.bgra[i] = 255;
                for (int i = 0; i < 24; i++) {
                    int r = i / 6, c = i % 6;
                    int cx = (int)std::lround(fw * 0.5f + (c - 2.5f) * kLidDx[r] * fh);
                    int cy = (int)std::lround(kLidY[r] * fh);
                    paintRect(boxesBase, cx, cy, 14, 10, 70, 145, 165);  // Warm golden box lid
                }
                auto revEarly = makeNoisyRing(buildReveal(false));
                auto revLateHero = makeNoisyRing(buildReveal(true));
                auto boxesRing = makeNoisyRing(boxesBase);

                double t = 10.0;
                const double dt158 = 1.0 / 158.0;
                // 2.5s clean reveal + 2.5s reveal with golden hero covering Heart (5.0s total @ 158 Hz)
                for (int k = 0; k < 395; k++, t += dt158) mb.ProcessFrame(revEarly[k & 3], t);
                for (int k = 0; k < 395; k++, t += dt158) mb.ProcessFrame(revLateHero[k & 3], t);
                auto stMid = mb.GetState();
                check(stMid.phase == MysteryPhase::Revealing,
                      "MysteryBoxEngine 158Hz noisy reveal stays in Revealing until boxes physically drop");

                // Drop boxes and stay still for 2.0s @ 158 Hz with ±2 TAA noise
                for (int k = 0; k < 316; k++, t += dt158) mb.ProcessFrame(boxesRing[k & 3], t);
                auto stBoxes = mb.GetState();
                check(stBoxes.phase == MysteryPhase::Shuffling && stBoxes.shuffle_step == 0 && stBoxes.map_ready,
                      "MysteryBoxEngine 158Hz noisy static 24-lid pause enters Shuffling with 0 fake steps");
                check(stBoxes.cells[17].reward == MysteryReward::Life &&
                          stBoxes.cells[2].reward == MysteryReward::Tome &&
                          stBoxes.remaining_life == 1 && stBoxes.remaining_tomes == 4 &&
                          stBoxes.remaining_big == 12 && stBoxes.remaining_small == 7,
                      "MysteryBoxEngine preserves Heart under late golden-hero occlusion and classifies all 24 rewards");
                mb.Reset();
            }

            wchar_t mp4Env[1024]{};
            if (GetEnvironmentVariableW(L"DH_MYSTERY_BOX_MP4", mp4Env, 1024) > 0) {
                std::wstring cmd = L"ffmpeg -v error -i \"" + std::wstring(mp4Env) + L"\" -f rawvideo -pix_fmt bgra -";
                FILE* pipe = _wpopen(cmd.c_str(), L"rb");
                if (!pipe) throw std::runtime_error("Failed to open ffmpeg pipe for DH_MYSTERY_BOX_MP4");
                const int fw = 1280, fh = 536;
                RgbaImage fr;
                fr.w = fw;
                fr.h = fh;
                fr.bgra.resize((size_t)fw * fh * 4);
                int fidx = 0;
                while (fread(fr.bgra.data(), 1, fr.bgra.size(), pipe) == fr.bgra.size()) {
                    mb.ProcessFrame(fr, fidx / 60.0);
                    fidx++;
                }
                _pclose(pipe);
                auto finalSt = mb.GetState();
                std::cout << "MysteryBox C++20 replay: frames=" << fidx << " phase=" << MysteryPhaseCode(finalSt.phase)
                          << " steps=" << finalSt.shuffle_step << " ready=" << finalSt.shuffle_done << "\n";
                static const MysteryReward kExpected[24] = {
                    MysteryReward::Small150, MysteryReward::Big500,   MysteryReward::Life,     MysteryReward::Small150, MysteryReward::Big500,   MysteryReward::Small150,
                    MysteryReward::Small150, MysteryReward::Big500,   MysteryReward::Big500,   MysteryReward::Tome,     MysteryReward::Tome,     MysteryReward::Big500,
                    MysteryReward::Small150, MysteryReward::Big500,   MysteryReward::Small150, MysteryReward::Tome,     MysteryReward::Big500,   MysteryReward::Tome,
                    MysteryReward::Big500,   MysteryReward::Big500,   MysteryReward::Big500,   MysteryReward::Small150, MysteryReward::Big500,   MysteryReward::Big500,
                };
                int exactMatches = 0;
                for (int r = 0; r < 4; r++) {
                    std::cout << "  Row " << r << ":";
                    for (int c = 0; c < 6; c++) {
                        int idx = r * 6 + c;
                        const auto& cell = finalSt.cells[idx];
                        if (cell.reward == kExpected[idx]) exactMatches++;
                        std::cout << " " << MysteryRewardCode(cell.reward);
                    }
                    std::cout << "\n";
                }
                std::cout << "MysteryBox C++20 exact ground-truth match: " << exactMatches << "/24\n";
                check(finalSt.map_ready && finalSt.shuffle_done && finalSt.shuffle_step == 7 && exactMatches == 24,
                      "MysteryBoxEngine achieves 24/24 (100%) on real 60fps recording");
            }
        }

        // Hero Cannonball & Rolling Globe 60 FPS engines + advisor integration checks
        {
            HeroCannonballEngine hc;
            auto hcInit = hc.GetState().ToJson();
            check(!hcInit["active"].get<bool>() && hcInit["kind"] == "none",
                  "HeroCannonballEngine initial state & JSON schema valid");

            // Synthetic moving Golden Duck + nearby Red Duck -> verify tracking, forward lead & safe offset!
            RgbaImage syn;
            syn.w = 1280;
            syn.h = 536;
            syn.bgra.resize((size_t)syn.w * syn.h * 4);
            for (int f = 0; f < 8; f++) {
                // Static textured swamp/stone background so global camera-pan estimation stays anchored at (0,0)
                for (int y = 0; y < syn.h; y++) {
                    for (int x = 0; x < syn.w; x++) {
                        size_t p = ((size_t)y * syn.w + x) * 4;
                        uint8_t tex = (uint8_t)(((x / 24 + y / 24) & 1) ? 24 : 46);
                        syn.bgra[p + 0] = tex; syn.bgra[p + 1] = (uint8_t)(tex + 8); syn.bgra[p + 2] = (uint8_t)(tex - 4); syn.bgra[p + 3] = 255;
                    }
                }
                // Moving Golden Duck moving right (+3 px/frame @ 30fps = ~215 u/s) with dark bullseye center
                int gx = 520 + f * 3, gy = 250;
                for (int dy = -16; dy <= 16; dy++) {
                    for (int dx = -16; dx <= 16; dx++) {
                        int d2 = dx * dx + dy * dy;
                        if (d2 > 256) continue;
                        size_t off = ((size_t)(gy + dy) * syn.w + (gx + dx)) * 4;
                        if (d2 <= 36) {
                            syn.bgra[off + 0] = 18; syn.bgra[off + 1] = 22; syn.bgra[off + 2] = 40;
                        } else {
                            syn.bgra[off + 0] = 35; syn.bgra[off + 1] = 175; syn.bgra[off + 2] = 195;
                        }
                    }
                }
                hc.ProcessFrame(syn, f / 30.0);
            }
            auto hcSt = hc.GetState();
            bool hasHighArcLead = false;
            for (const auto& t : hcSt.cannon_targets) {
                // High-arc mortar flight time (~2.15..2.75s) -> +3 px/frame @ 30fps = +0.0703 norm/s -> ~+0.175 lead!
                if (t.kind == CannonTargetKind::Golden &&
                    t.flight_sec >= 2.15f && t.flight_sec <= 2.75f &&
                    t.lead_x > t.norm_x + 0.12f) {
                    hasHighArcLead = true;
                }
            }
            check(hcSt.active && hcSt.kind == SideshowKind::HeroCannonball && hcSt.cannon_golden_count >= 1 &&
                      hcSt.cannon_has_best && hasHighArcLead,
                  "HeroCannonballEngine tracks moving Golden Duck with calibrated high-arc (~2.5s) forward lead");

            // Static red carnival tent canopy must NOT trigger fake Life Heart; moving Life Heart MUST!
            HeroCannonballEngine hcLife;
            for (int f = 0; f < 6; f++) {
                for (int y = 0; y < syn.h; y++) {
                    for (int x = 0; x < syn.w; x++) {
                        size_t p = ((size_t)y * syn.w + x) * 4;
                        uint8_t tex = (uint8_t)(((x / 24 + y / 24) & 1) ? 24 : 46);
                        syn.bgra[p + 0] = tex; syn.bgra[p + 1] = (uint8_t)(tex + 8); syn.bgra[p + 2] = (uint8_t)(tex - 4); syn.bgra[p + 3] = 255;
                    }
                }
                auto drawRedBlob = [&](int cx, int cy) {
                    for (int dy = -11; dy <= 11; dy++) {
                        for (int dx = -11; dx <= 11; dx++) {
                            if (dx * dx + dy * dy > 100) continue;
                            size_t off = ((size_t)(cy + dy) * syn.w + (cx + dx)) * 4;
                            syn.bgra[off + 0] = 25; syn.bgra[off + 1] = 20; syn.bgra[off + 2] = 225;
                        }
                    }
                };
                drawRedBlob(260, 220);           // Static red tent stripe (v == 0)
                drawRedBlob(540 + f * 6, 300);   // Real fast-moving Life Heart (~495 u/s)
                hcLife.ProcessFrame(syn, f / 30.0);
            }
            auto lifeSt = hcLife.GetState();
            check(lifeSt.cannon_life_count == 1 && lifeSt.cannon_has_best &&
                      lifeSt.cannon_best_kind == CannonTargetKind::Life,
                  "HeroCannonballEngine tracks fast moving Life Heart and rejects static red carnival tent props");

            RollingGlobeEngine rg;
            auto rgInit = rg.GetState().ToJson();
            check(!rgInit["active"].get<bool>() && rgInit["kind"] == "none",
                  "RollingGlobeEngine initial state & JSON schema valid");

            // Synthetic wooden deck + neon magenta bomb + ruby-red Life heart + green wind ring
            for (int f = 0; f < 5; f++) {
                for (int y = 0; y < syn.h; y++) {
                    for (int x = 0; x < syn.w; x++) {
                        size_t off = ((size_t)y * syn.w + x) * 4;
                        // Warm dark wood across platform interior, black abyss outside
                        if (x >= 300 && x <= 1060 && y >= 50 && y <= 430) {
                            syn.bgra[off + 0] = 48; syn.bgra[off + 1] = 42; syn.bgra[off + 2] = 68;
                        } else {
                            syn.bgra[off + 0] = 5; syn.bgra[off + 1] = 5; syn.bgra[off + 2] = 5;
                        }
                        syn.bgra[off + 3] = 255;
                    }
                }
                // Neon magenta inner bomb disc at (500, 240)
                for (int dy = -34; dy <= 34; dy++) {
                    for (int dx = -44; dx <= 44; dx++) {
                        if ((dx * dx) / (44.0 * 44.0) + (dy * dy) / (34.0 * 34.0) <= 1.0) {
                            size_t off = ((size_t)(240 + dy) * syn.w + (500 + dx)) * 4;
                            syn.bgra[off + 0] = 210; syn.bgra[off + 1] = 20; syn.bgra[off + 2] = 240;
                        }
                    }
                }
                // Ruby-red Life heart at (820, 180)
                for (int dy = -11; dy <= 11; dy++) {
                    for (int dx = -9; dx <= 9; dx++) {
                        if (dx * dx + dy * dy <= 90) {
                            size_t off = ((size_t)(180 + dy) * syn.w + (820 + dx)) * 4;
                            syn.bgra[off + 0] = 25; syn.bgra[off + 1] = 20; syn.bgra[off + 2] = 230;
                        }
                    }
                }
                // Green wind vortex band near top edge
                for (int y = 55; y < 78; y++) {
                    for (int x = 340; x < 980; x++) {
                        size_t off = ((size_t)y * syn.w + x) * 4;
                        syn.bgra[off + 0] = 140; syn.bgra[off + 1] = 225; syn.bgra[off + 2] = 85;
                    }
                }
                rg.ProcessFrame(syn, 14.0 + f / 30.0);
            }
            auto rgSt = rg.GetState();
            bool sawLife = false;
            for (const auto& p : rgSt.globe_pickups) if (p.is_life) sawLife = true;
            check(rgSt.active && rgSt.kind == SideshowKind::RollingGlobe &&
                      rgSt.globe_bombs.size() == 1 && rgSt.globe_wind_active &&
                      rgSt.globe_has_safe && sawLife,
                  "RollingGlobeEngine detects magenta bomb, safe deck zone, wind gust, and ruby Life heart");

            // Verify localized advisor headlines for Hero Cannonball & Rolling Globe
            LocalDetection ssDet;
            ssDet.hero_id = "legion_commander";
            ssDet.screen_type = "sideshow";
            ssDet.sideshow_detected = true;
            ssDet.sideshow_hero_cannonball = true;
            auto hcAdv = BuildLocalAdvice(ssDet, db, RunStateStore::DefaultState(), "hc", "", 1280, 788, false, Lang::Ru);
            check(hcAdv.value("action_mode", "") == "SIDESHOW" &&
                      hcAdv.value("headline", "").find("Геройский залп") != std::string::npos,
                  "advisor reports Hero Cannonball sideshow mode");
            ssDet.sideshow_hero_cannonball = false;
            ssDet.sideshow_rolling_globe = true;
            auto rgAdv = BuildLocalAdvice(ssDet, db, RunStateStore::DefaultState(), "rg", "", 1280, 788, false, Lang::Ru);
            check(rgAdv.value("action_mode", "") == "SIDESHOW" &&
                      rgAdv.value("headline", "").find("Катание на мяче") != std::string::npos,
                  "advisor reports Rolling Globe sideshow mode");

            // --- UnicycleDerbyEngine, BalanceActEngine, BigTopBrawlEngine ---
            {
                RgbaImage uniFrame;
                uniFrame.w = 1280; uniFrame.h = 536;
                uniFrame.bgra.assign((size_t)1280 * 536 * 4, 0);
                for (size_t i = 0; i < uniFrame.bgra.size(); i += 4) {
                    uniFrame.bgra[i + 0] = 28; uniFrame.bgra[i + 1] = 44; uniFrame.bgra[i + 2] = 32; uniFrame.bgra[i + 3] = 255;
                }
                // Paint a lemon-yellow banana peel (3-petal shape at x=620, y=240)
                for (int dy = -12; dy <= 12; dy++) {
                    for (int dx = -16; dx <= 16; dx++) {
                        if (std::abs(dx) + std::abs(dy) <= 15 && !(std::abs(dx) < 3 && dy > 2)) {
                            size_t o = ((size_t)(240 + dy) * 1280 + (620 + dx)) * 4;
                            uniFrame.bgra[o + 0] = 55; uniFrame.bgra[o + 1] = 232; uniFrame.bgra[o + 2] = 240;
                        }
                    }
                }
                UnicycleDerbyEngine uni;
                uni.ProcessFrame(uniFrame, 1.0);
                auto uniSt = uni.GetState();
                check(uniSt.active && uniSt.kind == SideshowKind::UnicycleDerby && !uniSt.uni_bananas.empty(),
                      "UnicycleDerbyEngine detects lemon-yellow banana hazard");

                BalanceActEngine bal;
                bal.ProcessFrame(uniFrame, 10.0);
                auto balEarly = bal.GetState();
                bal.ProcessFrame(uniFrame, 28.0);
                auto balMid = bal.GetState();
                check(balEarly.active && !balEarly.bal_back_daggers_active && balMid.bal_back_daggers_active &&
                          balMid.bal_life_window_state == 1,
                      "BalanceActEngine tracks 5s rear-dagger countdown and 15-35s Life window");

                RgbaImage brawlFrame = uniFrame;
                // Paint 2 hero HP bars (1 green self bar + 1 red opponent bar)
                for (int y = 200; y < 206; y++) {
                    for (int x = 520; x < 564; x++) {
                        size_t o = ((size_t)y * 1280 + x) * 4;
                        brawlFrame.bgra[o + 0] = 20; brawlFrame.bgra[o + 1] = 225; brawlFrame.bgra[o + 2] = 65;
                    }
                    for (int x = 680; x < 724; x++) {
                        size_t o = ((size_t)y * 1280 + x) * 4;
                        brawlFrame.bgra[o + 0] = 25; brawlFrame.bgra[o + 1] = 32; brawlFrame.bgra[o + 2] = 235;
                    }
                }
                BigTopBrawlEngine br;
                br.ProcessFrame(brawlFrame, 100.0);
                br.ProcessFrame(brawlFrame, 136.0);
                auto brSt = br.GetState();
                check(brSt.active && brSt.kind == SideshowKind::BigTopBrawl && brSt.brawl_has_clump &&
                          brSt.brawl_heroes_visible >= 2 && brSt.brawl_final_phase,
                      "BigTopBrawlEngine detects brawl hero clump and final phase");

                ssDet.sideshow_rolling_globe = false;
                ssDet.sideshow_unicycle = true;
                auto uniAdv = BuildLocalAdvice(ssDet, db, RunStateStore::DefaultState(), "u", "", 1280, 788, false, Lang::Ru);
                check(uniAdv.value("headline", "").find("дерби") != std::string::npos, "advisor reports Unicycle Derby");
                ssDet.sideshow_unicycle = false;
                ssDet.sideshow_balance_act = true;
                auto balAdv = BuildLocalAdvice(ssDet, db, RunStateStore::DefaultState(), "b", "", 1280, 788, false, Lang::Ru);
                check(balAdv.value("headline", "").find("баланса") != std::string::npos, "advisor reports Balance Act");
                ssDet.sideshow_balance_act = false;
                ssDet.sideshow_big_top_brawl = true;
                auto brAdv = BuildLocalAdvice(ssDet, db, RunStateStore::DefaultState(), "br", "", 1280, 788, false, Lang::Ru);
                check(brAdv.value("headline", "").find("побоище") != std::string::npos, "advisor reports Big Top Brawl");
            }

            // --- CollectionStore, Hunt Mode & RunHistoryStore ---
            {
                auto colPath = UserDataDir() / "test_collection_check.json";
                auto histPath = UserDataDir() / "test_history_check.json";
                std::error_code ec;
                fs::remove(colPath, ec);
                fs::remove(histPath, ec);

                CollectionStore col;
                col.SetStoragePath(colPath);
                col.Load();
                check(!col.HuntMode(), "CollectionStore starts with hunt_mode disabled");
                col.SetHuntMode(true);
                check(col.HuntMode(), "CollectionStore toggles hunt_mode");

                // Find one souvenir and one antique from DB
                std::string sampleSouv = db.Souvenirs().begin().key();
                std::string sampleRelic;
                for (auto it = db.Items().begin(); it != db.Items().end(); ++it) {
                    if (it.value().value("is_antique", false)) { sampleRelic = it.key(); break; }
                }
                check(col.IsNewSouvenir(sampleSouv, db) && col.IsNewRelic(sampleRelic, db),
                      "uncollected souvenir & Antique reported as new");

                // Verify Hunt Mode boosts uncollected souvenir in souvenir_choice & BuildAdvisorOverlay marks it
                LocalDetection svDet;
                svDet.hero_id = "legion_commander";
                svDet.screen_type = "souvenir_choice";
                DetectedSouvenirCard sc1;
                sc1.slot_index = 0; sc1.kind = "souvenir"; sc1.souvenir_id = sampleSouv; sc1.score = 0.95f; sc1.canon_x = 474;
                svDet.souvenir_cards.push_back(sc1);
                auto svAdv = BuildLocalAdvice(svDet, db, RunStateStore::DefaultState(), "sv", "", 1280, 788, false, Lang::Ru, {}, "", &col);
                check(!svAdv["offers"].empty() && svAdv["offers"][0].value("collection_new", false) &&
                          svAdv["offers"][0].value("reason", "").find("КОЛЛЕКЦИЮ") != std::string::npos,
                      "Hunt Mode boosts and tags uncollected souvenir");
                auto svOvl = BuildAdvisorOverlay(svDet, svAdv, db, &col, Lang::Ru);
                check(svOvl.active && !svOvl.badges.empty() && svOvl.badges[0].label.find("НОВОЕ") != std::string::npos,
                      "BuildAdvisorOverlay highlights #1 new souvenir card");

                // Auto-observation marks souvenir & relic discovered and unlocks ability_level_8
                bool changed = col.RecordLiveObservations("legion_commander", {sampleRelic}, {sampleSouv}, {8, 1, 1, 1}, 1, db);
                check(changed && !col.IsNewSouvenir(sampleSouv, db) && !col.IsNewRelic(sampleRelic, db),
                      "CollectionStore auto-tracks live relics, souvenirs & achievements");

                // Reload persistence check
                CollectionStore colReload;
                colReload.SetStoragePath(colPath);
                colReload.Load();
                check(colReload.HuntMode() && !colReload.IsNewSouvenir(sampleSouv, db),
                      "CollectionStore persists hunt_mode and discovered items");

                // RunHistoryStore tracking, Win marking (auto-marks hero won!), analytics & delete
                RunHistoryStore hist;
                hist.SetStoragePath(histPath);
                hist.Load();
                json liveSt = RunStateStore::DefaultState();
                liveSt["hero_id"] = "legion_commander";
                liveSt["gold"] = 3400;
                liveSt["lives"] = 2;
                liveSt["inventory"] = json::array({sampleRelic, "item_dc_power_treads"});
                liveSt["owned_souvenirs"] = json::array({sampleSouv});
                hist.TrackLiveRun(liveSt, db, "big_top_brawl");
                std::string runId;
                check(hist.MarkRunOutcome("current", "win", db, &col, &runId) && !runId.empty(),
                      "RunHistoryStore archives current run on Win mark");
                check(col.IsHeroWon("legion_commander"),
                      "marking run as Win auto-records hero victory in CollectionStore");
                auto hJson = hist.ToJson(db, Lang::Ru);
                check(hJson["analytics"].value("wins", 0) == 1 && hJson["analytics"].value("winrate_pct", 0) == 100 &&
                          hJson["records"].size() == 1,
                      "RunHistoryStore computes personal winrate and hero/souvenir analytics");
                check(hist.DeleteRun(runId) && hist.SummaryJson().value("total_runs", -1) == 0,
                      "RunHistoryStore deletes archived run");

                // Combat gameplay overlay stays cleanly hidden even when skill_point_ready == true
                LocalDetection gpDet;
                gpDet.hero_id = "legion_commander";
                gpDet.screen_type = "gameplay";
                gpDet.skill_levels = {1, 0, 1, 0};
                gpDet.skill_point_ready = false;
                auto gpAdvOff = BuildLocalAdvice(gpDet, db, RunStateStore::DefaultState(), "g0", "", 1280, 788, false, Lang::Ru);
                auto gpOvlOff = BuildAdvisorOverlay(gpDet, gpAdvOff, db, &col, Lang::Ru);
                check(!gpOvlOff.active, "BuildAdvisorOverlay stays completely hidden in combat when no skill point ready");
                gpDet.skill_point_ready = true;
                auto gpAdvOn = BuildLocalAdvice(gpDet, db, RunStateStore::DefaultState(), "g1", "", 1280, 788, false, Lang::Ru);
                auto gpOvlOn = BuildAdvisorOverlay(gpDet, gpAdvOn, db, &col, Lang::Ru);
                check(!gpOvlOn.active && gpOvlOn.badges.empty(),
                      "BuildAdvisorOverlay hides skill-up badge in combat while companion UI keeps skill_advice");

                fs::remove(colPath, ec);
                fs::remove(histPath, ec);
            }
        }

        // Audit regression checks (B01, B03, B07, B08, B09, B10, B16, B23, B24, B26, B27, B29, B31, B35, B49)
        {
            std::error_code ec;
            auto colPath = UserDataDir() / "test_audit_col.json";
            auto histPath = UserDataDir() / "test_audit_hist.json";
            fs::remove(colPath, ec);
            fs::remove(histPath, ec);

            // B01 + B26: TrackLiveRun must not throw on gold == null, must capture strategy_name & emit cdn_image icons
            RunHistoryStore hNull;
            hNull.SetStoragePath(histPath);
            json nullGoldSt = RunStateStore::DefaultState();
            nullGoldSt["hero_id"] = "axe";
            nullGoldSt["strategy_name"] = "Tank Core";
            nullGoldSt["lives"] = 2;
            nullGoldSt["inventory"] = json::array({"item_dc_apex", "item_heart"});
            check(nullGoldSt["gold"].is_null(), "audit B01: DefaultState gold starts null");
            hNull.TrackLiveRun(nullGoldSt, db, "hero_cannonball");
            std::string rid;
            check(hNull.MarkRunOutcome("current", "win", db, nullptr, &rid) && !rid.empty(),
                  "audit B01: TrackLiveRun handles null gold without throwing");
            auto hj = hNull.ToJson(db, Lang::Ru);
            check(hj["records"].size() == 1 && hj["records"][0]["strategy"] == "Tank Core" &&
                  !hj["records"][0].value("hero_icon", "").empty(),
                  "audit B26: RunHistoryStore records strategy_name and non-empty hero_icon");

            // B16: Single malformed record in run_history.json does not discard valid subsequent records
            WriteFileString(histPath, R"({"version":1,"records":[{"id":"bad","hero_id":"axe","peak_gold":null,"difficulty":3},{"id":"ok1","hero_id":"axe","peak_gold":1200,"lives_left":2,"outcome":"win"}]})");
            RunHistoryStore hResilient;
            hResilient.SetStoragePath(histPath);
            hResilient.Load();
            check(hResilient.SummaryJson().value("total_runs", 0) == 2,
                  "audit B16: RunHistoryStore resiliently loads records with null/numeric fields");

            // B16 + B26 + B27: CollectionStore resilient hunt_mode, icons, points-based upgrades & derived untoggle
            WriteFileString(colPath, R"({"hunt_mode":null,"heroes_won":["axe"],"relics_discovered":["item_dc_apex"],"souvenirs_collected":[],"achievements_done":["discover_an_antique"]})");
            CollectionStore cAudit;
            cAudit.SetStoragePath(colPath);
            cAudit.Load();
            check(cAudit.IsHeroWon("axe") && !cAudit.IsNewRelic("item_dc_apex", db),
                  "audit B16: CollectionStore preserves sets when hunt_mode is null");
            bool outDone = true;
            check(cAudit.Toggle("achievement", "discover_an_antique", db, &outDone) && !outDone,
                  "audit B27: unchecking derived achievement returns accurate outDone=false");
            check(cAudit.RecordMetaPoints(40, db), "audit B27: 40 meta points unlocks upgrade_points_40");
            auto cj = cAudit.ToJson(db, Lang::En);
            bool has40 = false, has80 = false, hasHeroIcon = false;
            for (const auto& a : cj["achievements"]) {
                if (a["id"] == "upgrade_points_40" && a["done"] == true) has40 = true;
                if (a["id"] == "upgrade_points_80" && a["done"] == true) has80 = true;
            }
            if (!cj["heroes"].empty() && !cj["heroes"][0].value("icon", "").empty()) hasHeroIcon = true;
            check(has40 && !has80 && hasHeroIcon, "audit B26/B27: upgrade_points thresholds use spent points and heroes expose cdn_image");

            // B03: MysteryBoxEngine handles mid-session resize and square/narrow window without OOB
            {
                MysteryBoxEngine mb;
                RgbaImage smallImg; smallImg.w = 320; smallImg.h = 320; smallImg.bgra.assign(320 * 320 * 4, 40);
                RgbaImage bigImg; bigImg.w = 960; bigImg.h = 536; bigImg.bgra.assign(960 * 536 * 4, 40);
                mb.ProcessFrame(smallImg, 1.0);
                mb.ProcessFrame(bigImg, 1.5);
                check(mb.GetState().active, "audit B03: MysteryBoxEngine survives narrow window and mid-session resize");
            }

            // B07 + B24: LTO item gets source=limited_offer + overlay badge, and unaffordable LTO souvenir does not steal rank #1
            {
                LocalDetection sd;
                sd.screen_type = "shop";
                sd.hero_id = "axe";
                sd.gold = 1500;
                sd.limited_offers = {
                    {"item_aghanims_shard", "item", 1, 1000, 260},
                    {db.Souvenirs().begin().key(), "souvenir", 2, 3000, 350},
                };
                json st = RunStateStore::DefaultState();
                st["hero_id"] = "axe";
                auto adv = BuildLocalAdvice(sd, db, st, "lto_item", "test", 1280, 788, false, Lang::En);
                auto sh = offer(adv, "item_aghanims_shard");
                check(sh.is_object() && sh.value("source", "") == "limited_offer" && sh.value("priority_rank", 99) == 1,
                      "audit B07/B24: LTO item has source=limited_offer and ranks ahead of unaffordable souvenir");
                auto ovl = BuildAdvisorOverlay(sd, adv, db, nullptr, Lang::En);
                check(ovl.active && !ovl.badges.empty(), "audit B07: LTO item renders Advisor Overlay badge");
            }

            // B08: Multi-variant equal-cost recipe (Apex) does not mark alternative Mystic Staff as SKIP "already in inventory"
            {
                LocalDetection sd;
                sd.screen_type = "shop";
                sd.hero_id = "axe";
                sd.gold = 3500;
                DetectedShopColumn col;
                col.col_index = 0;
                col.target_id = "item_dc_apex";
                DetectedShopComponent comp;
                comp.item_id = "item_mystic_staff";
                comp.observed_price = 2800;
                col.components = {comp};
                sd.shop_columns = {col};
                json st = RunStateStore::DefaultState();
                st["hero_id"] = "axe";
                st["wishlist_items"] = {"item_dc_apex"};
                auto adv = BuildLocalAdvice(sd, db, st, "apex_alt", "test", 1280, 788, false, Lang::En);
                auto ms = offer(adv, "item_mystic_staff");
                check(ms.is_object() && ms.value("verdict", "") != "SKIP",
                      "audit B08: equal-cost recipe alternative (Apex -> Mystic Staff) not falsely marked SKIP");
            }

            // B09 + B10: event_choice verdict formula (i <= 1) and lives == 0 final-life safety for Precious Egg / Glass Cannon
            {
                LocalDetection ed;
                ed.screen_type = "event_choice";
                ed.hero_id = "axe";
                ed.lives = 0;
                DetectedEventCard cEgg, cLeave;
                cEgg.icon_id = "evt_precious_egg"; cEgg.slot_index = 0;
                cLeave.icon_id = "evt_leave"; cLeave.slot_index = 1;
                ed.event_cards = {cEgg, cLeave};
                auto eAdv = BuildLocalAdvice(ed, db, RunStateStore::DefaultState(), "egg0", "test", 1280, 788, false, Lang::En);
                check(!eAdv["offers"].empty() && eAdv["offers"][0]["verdict"] == "MUST_BUY" &&
                      eAdv["offers"][0]["name"].get<std::string>().find("Leave") != std::string::npos,
                      "audit B10: lives==0 advises Leave instead of Precious Egg");

                LocalDetection edMid;
                edMid.screen_type = "event_choice";
                edMid.hero_id = "axe";
                DetectedEventCard cAoe; cAoe.icon_id = "evt_aoe"; cAoe.slot_index = 0;
                DetectedEventCard cLv; cLv.icon_id = "evt_leave"; cLv.slot_index = 1;
                edMid.event_cards = {cAoe, cLv};
                auto eMidAdv = BuildLocalAdvice(edMid, db, RunStateStore::DefaultState(), "evmid", "test", 1280, 788, false, Lang::En);
                check(eMidAdv["offers"].size() == 2 && eMidAdv["offers"][0]["verdict"] == "CONSIDER",
                      "audit B09: #1 event card with score 52 gets CONSIDER, not SKIP");
            }

            // B23: Hunt Mode pinned new Antique is never told to UNPIN
            {
                CollectionStore cHunt;
                cHunt.SetStoragePath(colPath);
                fs::remove(colPath, ec);
                cHunt.Load();
                cHunt.SetHuntMode(true);
                LocalDetection sd;
                sd.screen_type = "shop";
                sd.hero_id = "axe";
                sd.gold = 200;
                DetectedShopColumn col;
                col.col_index = 0;
                col.target_id = "item_dc_telescope";
                col.is_pinned = true;
                DetectedShopComponent comp;
                comp.item_id = "item_aether_lens";
                comp.observed_price = 2275;
                col.components = {comp};
                sd.shop_columns = {col};
                auto adv = BuildLocalAdvice(sd, db, RunStateStore::DefaultState(), "hunt_pin", "test", 1280, 788, false, Lang::En, {}, "", &cHunt);
                bool hasUnpin = false;
                for (const auto& p : adv.value("pin_advice", json::array()))
                    if (p.value("action", "") == "UNPIN") hasUnpin = true;
                check(!hasUnpin, "audit B23: Hunt Mode never emits UNPIN for pinned uncollected Antique");
            }

            // B29: Russian archetype priorities render in Russian (non-ASCII Cyrillic), not English
            {
                auto strats = db.GetStrategiesForHero("axe", Lang::Ru);
                bool hasCyrillicPrio = false;
                for (const auto& s : strats) {
                    if (s.value("id", "") == "recommended") continue;
                    if (s.contains("priorities") && s["priorities"].is_array() && !s["priorities"].empty()) {
                        std::string p0 = s["priorities"][0].get<std::string>();
                        for (unsigned char ch : p0) if (ch >= 0x80) { hasCyrillicPrio = true; break; }
                        if (hasCyrillicPrio) break;
                    }
                }
                check(hasCyrillicPrio, "audit B29: Russian archetype strategy priorities render in Russian");
            }

            // B31 + B35 + B49: ConvertBgraToNv12 odd-size guard, .env key preserved over empty settings blob, ParseLang/ParseHotkey/UrlDecode
            {
                uint8_t dummyIn[64]{}, dummyOut[64]{};
                ConvertBgraToNv12(dummyIn, 20, 5, 5, dummyOut);
                ConvertBgraToNv12(dummyIn, -16, 4, 4, dummyOut);
                check(dummyOut[0] == 0, "audit B31: ConvertBgraToNv12 ignores odd sizes and invalid stride safely");

                WriteFileString(UserDataDir() / ".env", "OPENAI_API_KEY=env-secret-key\n");
                WriteFileString(SettingsPath(), R"({"openai_key_protected":"","language":"en"})");
                auto envLoaded = Settings::Load();
                check(envLoaded.openai_api_key == "env-secret-key", "audit B35: empty openai_key_protected preserves .env OPENAI_API_KEY");
                fs::remove(UserDataDir() / ".env", ec);
                fs::remove(SettingsPath(), ec);

                UINT m = 0, v = 0;
                check(ParseLang("zh-Hant-HK") == Lang::ZhTw && ParseLang(" zh-Hant-MO ") == Lang::ZhTw &&
                      !ParseHotkey("F 8", m, v) && !ParseHotkey("A", m, v) && ParseHotkey("Ctrl+A", m, v) &&
                      UrlDecode("a+b%20c", false) == "a+b c" && UrlDecode("a+b%20c", true) == "a b c",
                      "audit B49: ParseLang zh-Hant-*, strict ParseHotkey, and RFC-3986 path UrlDecode");
            }

            fs::remove(colPath, ec);
            fs::remove(histPath, ec);
        }

        // Display mode detection & sideshow false-positive regression checks
        {
            check(ParseDotaVideoCfg("\"setting.fullscreen\" \"1\"\n\"setting.coop_fullscreen\" \"0\"\n\"setting.nowindowborder\" \"1\"\n") == DotaDisplayMode::ExclusiveFullscreen,
                  "ParseDotaVideoCfg identifies Exclusive Fullscreen even with stale nowindowborder=1");
            check(ParseDotaVideoCfg("\"setting.fullscreen\" \"0\"\n\"setting.coop_fullscreen\" \"1\"\n\"setting.nowindowborder\" \"1\"\n") == DotaDisplayMode::Borderless,
                  "ParseDotaVideoCfg identifies coop Borderless Fullscreen");
            check(ParseDotaVideoCfg("\"setting.fullscreen\" \"0\"\n\"setting.coop_fullscreen\" \"0\"\n\"setting.nowindowborder\" \"1\"\n") == DotaDisplayMode::Borderless,
                  "ParseDotaVideoCfg identifies Borderless Window");
            check(ParseDotaVideoCfg("\"setting.fullscreen\" \"0\"\n\"setting.coop_fullscreen\" \"0\"\n\"setting.nowindowborder\" \"0\"\n") == DotaDisplayMode::Windowed,
                  "ParseDotaVideoCfg identifies Windowed mode");
            check(ParseDotaVideoCfg("") == DotaDisplayMode::Unknown,
                  "ParseDotaVideoCfg returns Unknown on empty config");

            // Build a 1280x536 (21:9) frame with Axe portrait + top banner + arena floor (no dark left scoreboard panel)
            RgbaImage fpFrame;
            fpFrame.w = 1280; fpFrame.h = 536;
            fpFrame.bgra.resize((size_t)fpFrame.w * fpFrame.h * 4);
            for (size_t p = 0; p < fpFrame.bgra.size(); p += 4) {
                fpFrame.bgra[p + 0] = 88; fpFrame.bgra[p + 1] = 104; fpFrame.bgra[p + 2] = 84; fpFrame.bgra[p + 3] = 255;
            }
            const float pp = 536.0f / 788.0f;
            paste(fpFrame, icons / "heroes" / "axe.png",
                  (int)std::lround(116.0f * pp), (int)std::lround(5.0f * pp),
                  (int)std::lround(76.0f * pp), (int)std::lround(43.0f * pp));
            // Top-center dark maroon ribbon + gold rim (canonical x=524..644, y=6..38)
            int bx0 = (int)std::lround(640.0f + (524.0f - 583.5294f) * pp);
            int bx1 = (int)std::lround(640.0f + (644.0f - 583.5294f) * pp);
            int by0 = (int)std::lround(6.0f * pp), by1 = (int)std::lround(38.0f * pp);
            for (int y = by0; y < by1; y++) {
                for (int x = bx0; x < bx1; x++) {
                    size_t o = ((size_t)y * fpFrame.w + x) * 4;
                    bool rim = (y <= by0 + 2 || y >= by1 - 3);
                    fpFrame.bgra[o + 0] = rim ? 30 : 20;
                    fpFrame.bgra[o + 1] = rim ? 170 : 18;
                    fpFrame.bgra[o + 2] = rim ? 225 : 32;
                }
            }
            // Add 2 small gold particle sparks on left arena (would false-trigger old unscaled >=12px big_top_brawl!)
            for (int rowIdx = 0; rowIdx < 2; rowIdx++) {
                int sy = (int)(0.265f * fpFrame.h) + rowIdx * 12;
                for (int y = sy; y < sy + 4; y++) {
                    for (int x = (int)(0.218f * fpFrame.h); x < (int)(0.232f * fpFrame.h); x++) {
                        size_t o = ((size_t)y * fpFrame.w + x) * 4;
                        fpFrame.bgra[o + 0] = 20; fpFrame.bgra[o + 1] = 195; fpFrame.bgra[o + 2] = 240;
                    }
                }
            }
            auto fpDet = core.vision_.Analyze(fpFrame, db, false);
            check(fpDet.hero_id == "axe" && !fpDet.sideshow_detected && !fpDet.sideshow_big_top_brawl,
                  "sideshow detector ignores gold arena sparks without left dark scoreboard panel");

            // Now paint the real dark opaque left Sideshow scoreboard panel + 2 crisp coin rows -> Big Top Brawl!
            RgbaImage brawlFrame = fpFrame;
            for (int y = (int)(0.17f * brawlFrame.h); y < (int)(0.47f * brawlFrame.h); y++) {
                for (int x = (int)(0.02f * brawlFrame.h); x < (int)(0.245f * brawlFrame.h); x++) {
                    size_t o = ((size_t)y * brawlFrame.w + x) * 4;
                    brawlFrame.bgra[o + 0] = 24; brawlFrame.bgra[o + 1] = 20; brawlFrame.bgra[o + 2] = 18;
                }
            }
            for (int rowIdx = 0; rowIdx < 2; rowIdx++) {
                int sy = (int)(0.265f * brawlFrame.h) + rowIdx * 14;
                for (int y = sy; y < sy + 5; y++) {
                    for (int x = (int)(0.214f * brawlFrame.h); x < (int)(0.238f * brawlFrame.h); x++) {
                        size_t o = ((size_t)y * brawlFrame.w + x) * 4;
                        brawlFrame.bgra[o + 0] = 20; brawlFrame.bgra[o + 1] = 195; brawlFrame.bgra[o + 2] = 240;
                    }
                }
            }
            auto brDet = core.vision_.Analyze(brawlFrame, db, false);
            check(brDet.hero_id == "axe" && brDet.sideshow_detected && brDet.sideshow_big_top_brawl,
                  "sideshow detector still detects Big Top Brawl when dark scoreboard panel + 2 coin rows are present");

            // Minimap-based 6/6 sideshow identification (works even in Mystery Box intro with 0 boxes & suppresses combat false positives!)
            const int mmX = (int)std::lround(0.0112f * brawlFrame.h);
            const int mmY = (int)std::lround(0.8041f * brawlFrame.h);
            const int mmSz = (int)std::lround(0.1847f * brawlFrame.h);
            auto pasteMinimap = [&](RgbaImage& dst, const std::string& ssId, bool rightSide) {
                RgbaImage mm;
                check(DecodeImageFile(IconsDir() / "sideshows" / (ssId + ".png"), mm, false),
                      ("sideshow minimap asset exists: " + ssId).c_str());
                RgbaImage rz = ResizeBgra(mm, mmSz, mmSz);
                int ox = rightSide ? (dst.w - mmX - mmSz) : mmX;
                for (int y = 0; y < mmSz; y++) {
                    memcpy(dst.bgra.data() + ((size_t)(mmY + y) * dst.w + ox) * 4,
                           rz.bgra.data() + (size_t)y * mmSz * 4, (size_t)mmSz * 4);
                }
            };
            {
                RgbaImage mbIntro = brawlFrame;
                pasteMinimap(mbIntro, "mystery_box", false);
                auto d = core.vision_.Analyze(mbIntro, db, false);
                check(d.sideshow_detected && d.sideshow_mystery_box && !d.sideshow_balance_act && !d.sideshow_big_top_brawl,
                      "minimap identifies Mystery Shuffle during intro before boxes drop");
            }
            {
                RgbaImage mbFlip = brawlFrame;
                pasteMinimap(mbFlip, "mystery_box", true);
                auto d = core.vision_.Analyze(mbFlip, db, false);
                check(d.sideshow_detected && d.sideshow_mystery_box,
                      "minimap identifies Mystery Shuffle on flipped right-side HUD");
            }
            {
                RgbaImage uniIntro = brawlFrame;
                pasteMinimap(uniIntro, "unicycle_derby", false);
                auto d = core.vision_.Analyze(uniIntro, db, false);
                check(d.sideshow_detected && d.sideshow_unicycle && !d.sideshow_balance_act,
                      "minimap identifies Unicycle Derby even before skills swap");
            }
            {
                RgbaImage balFrame = brawlFrame;
                pasteMinimap(balFrame, "balance_act", false);
                auto d = core.vision_.Analyze(balFrame, db, false);
                check(d.sideshow_detected && d.sideshow_balance_act,
                      "minimap identifies Balance Act");
            }
            {
                // Non-sideshow textured minimap suppresses combat gold-popup false positive!
                RgbaImage combatMm = brawlFrame;
                for (int y = 0; y < mmSz; y++) {
                    for (int x = 0; x < mmSz; x++) {
                        size_t o = ((size_t)(mmY + y) * combatMm.w + (mmX + x)) * 4;
                        bool chk = ((x / 8 + y / 8) % 2) == 0;
                        combatMm.bgra[o + 0] = chk ? 180 : 30;
                        combatMm.bgra[o + 1] = chk ? 40 : 120;
                        combatMm.bgra[o + 2] = chk ? 200 : 50;
                    }
                }
                auto d = core.vision_.Analyze(combatMm, db, false);
                check(!d.sideshow_detected && !d.sideshow_big_top_brawl,
                      "non-sideshow minimap suppresses gold-popup false Big Top Brawl");
            }

            // Strange Exchange (8x8 Cogs tree) overlay builder checks
            {
                LocalDetection exDet;
                exDet.screen_type = "strange_exchange";
                exDet.strange_exchange_detected = true;
                exDet.strange_exchange_has_grid = true;
                exDet.strange_exchange_has_unspent = true;
                exDet.strange_exchange_rad_n = 22.0f / 1080.0f;
                exDet.strange_exchange_rad_b = 27.0f / 1080.0f;
                exDet.strange_exchange_aspect = 3440.0f / 1440.0f;
                for (int i = 0; i < 8; i++) {
                    exDet.strange_exchange_nx[i] = 0.35f + i * 0.04f;
                    exDet.strange_exchange_ny[i] = 0.24f + i * 0.066f;
                }
                auto metaPayload = core.GetMetaTreeJson();
                const auto& recs = metaPayload["next_recommendations"];
                check(!recs.empty(), "Strange Exchange meta payload provides next recommendations");
                std::string topId = recs[0].value("node_id", "");
                // Mark top recommended node purple -> should display "★ #1 КАЧАТЬ!"
                const auto& brs = db.Blessings()["branches"];
                int topR = 0, topC = 0;
                for (int r = 0; r < 8 && r < (int)brs.size(); r++) {
                    const auto& nids = brs[r]["node_ids"];
                    for (int c = 0; c < 8 && c < (int)nids.size(); c++) {
                        if (nids[c] == topId) { topR = r; topC = c; }
                    }
                }
                exDet.strange_exchange_purple[topR][topC] = true;
                auto ovBuy = BuildStrangeExchangeOverlay(exDet, metaPayload, db, Lang::Ru);
                check(ovBuy.active && ovBuy.screen_type == "strange_exchange" && ovBuy.badges.size() >= 3 &&
                          ovBuy.badges[0].norm_coords && ovBuy.badges[0].circle_frame &&
                          ovBuy.badges[0].label.find("КАЧАТЬ") != std::string::npos && !ovBuy.banner.empty(),
                      "Strange Exchange overlay highlights #1..#3 circular nodes with КАЧАТЬ when purple");

                exDet.strange_exchange_purple[topR][topC] = false;
                auto ovSave = BuildStrangeExchangeOverlay(exDet, metaPayload, db, Lang::Ru);
                check(ovSave.active && ovSave.badges[0].label.find("КОПИТЬ") != std::string::npos,
                      "Strange Exchange overlay displays КОПИТЬ when points exist but #1 keystone is unaffordable");

                exDet.strange_exchange_has_unspent = false;
                auto ovNext = BuildStrangeExchangeOverlay(exDet, metaPayload, db, Lang::En);
                check(ovNext.active && ovNext.badges[0].label.find("NEXT") != std::string::npos,
                      "Strange Exchange overlay previews NEXT target with 0 unspent points");

                json respecPayload = metaPayload;
                respecPayload["respec_tip"] = "Reset early traps!";
                auto ovRespec = BuildStrangeExchangeOverlay(exDet, respecPayload, db, Lang::En);
                bool hasRespecBadge = false;
                for (const auto& b : ovRespec.badges) {
                    if (b.tone == OverlayTone::Purple && b.label.find("RESET") != std::string::npos) hasRespecBadge = true;
                }
                check(hasRespecBadge, "Strange Exchange overlay displays Respec hint badge when respec_tip is non-empty");

                // Block 1d: Strange Exchange left-panel hero unlock highlight at >=40 pts breakeven
                json breakPayload = metaPayload;
                breakPayload["hero_breakeven_reached"] = true;
                exDet.strange_exchange_locked_heroes.push_back({"largo", 0.22f, 0.35f, 0.04f, 0.03f, false});
                auto ovHeroUnlock = BuildStrangeExchangeOverlay(exDet, breakPayload, db, Lang::Ru);
                bool hasHeroUnlock = false;
                for (const auto& b : ovHeroUnlock.badges) {
                    if (b.tone == OverlayTone::Cyan && b.label.find("100") != std::string::npos) hasHeroUnlock = true;
                }
                check(hasHeroUnlock && ovHeroUnlock.banner.find("Largo") != std::string::npos,
                      "Strange Exchange overlay highlights locked top hero at >=40pt breakeven");
            }

            // Block 1a/1b/1c: Strategy (hero_select), Shop SKIP_AND_SAVE banner, and Souvenir/Event #2 + reason banner
            {
                LocalDetection stratDet;
                stratDet.screen_type = "hero_select";
                stratDet.hero_id = "legion_commander";
                stratDet.ally_ids = {"crystal_maiden", "lina"};
                json stratAdv = BuildLocalAdvice(stratDet, db, RunStateStore::DefaultState(), "strat1", "test", 1280, 788, false, Lang::Ru);
                auto ovStrat = BuildAdvisorOverlay(stratDet, stratAdv, db, nullptr, Lang::Ru);
                check(ovStrat.active && ovStrat.banner.find("ПЛАН") != std::string::npos && !ovStrat.badges.empty(),
                      "Strategy (hero_select) overlay displays build plan banner and top souvenirs pill");

                LocalDetection skipShopDet;
                skipShopDet.screen_type = "shop";
                skipShopDet.hero_id = "legion_commander";
                json skipShopAdv = {
                    {"action_mode", "SKIP_AND_SAVE"},
                    {"headline", "Копим золото на следующий зал"},
                    {"should_reroll", false},
                    {"offers", json::array()},
                };
                auto ovSkip = BuildAdvisorOverlay(skipShopDet, skipShopAdv, db, nullptr, Lang::Ru);
                check(ovSkip.active && ovSkip.badges.empty() && ovSkip.banner.find("Копим") != std::string::npos,
                      "Shop SKIP_AND_SAVE overlay stays active with explicit save-gold banner");

                LocalDetection souvDet;
                souvDet.screen_type = "souvenir_choice";
                souvDet.hero_id = "legion_commander";
                souvDet.souvenir_cards = {
                    {0, "souvenir", "item_dark_carnival_relic_stonehall_gauntlet", 0.9f, false, 410},
                    {1, "souvenir", "item_dark_carnival_relic_pyrebrand", 0.9f, false, 640},
                    {2, "souvenir", "item_dark_carnival_relic_tiny_boat", 0.9f, false, 870},
                };
                json souvAdv = {
                    {"offers", json::array({
                        {{"slot_index", 0}, {"score", 88}, {"verdict", "BUY"}, {"name", "Stonehall Gauntlet"}, {"reason", "Сильнейший сувенир LC"}},
                        {{"slot_index", 1}, {"score", 78}, {"verdict", "BUY"}, {"name", "Pyrebrand"}, {"reason", "Отличный запасной вариант"}},
                        {{"slot_index", 2}, {"score", 30}, {"verdict", "SKIP"}, {"name", "Tiny Boat"}, {"reason", "Слабо"}},
                    })},
                };
                auto ovSouv = BuildAdvisorOverlay(souvDet, souvAdv, db, nullptr, Lang::Ru);
                bool hasAlt = false;
                for (const auto& b : ovSouv.badges) if (b.tone == OverlayTone::Green && b.label.find("#2") != std::string::npos) hasAlt = true;
                check(ovSouv.active && hasAlt && ovSouv.banner.find("Stonehall") != std::string::npos,
                      "Souvenir overlay adds #2 backup badge and concise #1 reason banner");

                // Recording audit regressions:
                // 1) Skill-up advisor obeys per-slot HUD '+' mask (never recommends locked R), and combat overlay stays hidden
                LocalDetection skDet;
                skDet.screen_type = "gameplay";
                skDet.hero_id = "legion_commander";
                skDet.skill_levels = {2, 2, 1, 0};  // totalPts=5 -> nextLvl=6 would normally pick R, but HUD '+' mask says R is NOT upgradeable!
                skDet.skill_point_ready = true;
                skDet.has_skill_upgradeable = true;
                skDet.skill_upgradeable = {true, true, true, false};
                json skAdv = BuildLocalAdvice(skDet, db, RunStateStore::DefaultState(), "sk1", "test", 1280, 788, false, Lang::Ru);
                auto ovSk = BuildAdvisorOverlay(skDet, skAdv, db, nullptr, Lang::Ru);
                check(skAdv["skill_advice"].value("next_key", "") != "R" && !ovSk.active,
                      "Skill-up advisor obeys per-slot HUD '+' mask (never recommends locked R) and stays hidden in combat overlay");

                // 2) Augment-hunting + Переработус scrap + Legendary->Ковщик reforge meta!
                {
                    LocalDetection ahDet;
                    ahDet.screen_type = "shop";
                    ahDet.hero_id = "legion_commander";
                    ahDet.gold = 4800;
                    ahDet.lives = 3;
                    ahDet.inventory_ids = {"item_boots_of_bearing"};  // already owns completed boots!
                    // Col 0: truly off-build affordable component (Robe of the Magi under Kaya) carrying Rare +1 Level core augment -> BUY for Переработус!
                    DetectedShopColumn c0;
                    c0.col_index = 0; c0.target_id = "item_kaya"; c0.header_x = 113; c0.base_x = 51;
                    DetectedShopComponent robe;
                    robe.item_id = "item_robe"; robe.observed_price = 1250; robe.x = 51; robe.y = 220;
                    robe.has_augment = true; robe.augment_tier = "rare";
                    robe.augment_target_id = "legion_commander_press_the_attack";
                    robe.augment_effect = {{"id", "additional_levels"}, {"stat", "additional_levels"}, {"name_ru", "+1 уровень"}};
                    c0.components = {robe};
                    // Col 1: off-build affordable component carrying an OFF-SKILL Legendary augment -> BUY/MUST_BUY for Ковщик reforge!
                    DetectedShopColumn c1;
                    c1.col_index = 1; c1.target_id = "item_mask_of_madness"; c1.header_x = 334; c1.base_x = 271;
                    DetectedShopComponent mask;
                    mask.item_id = "item_quarterstaff"; mask.observed_price = 1650; mask.x = 271; mask.y = 220;
                    mask.has_augment = true; mask.augment_tier = "legendary";
                    mask.augment_target_id = "legion_commander_overwhelming_odds_dc";
                    c1.components = {mask};
                    // Col 2: EXPENSIVE off-build trash (Mystic Staff under Scythe of Vyse) carrying Rare augment -> must NOT auto-buy!
                    DetectedShopColumn c2;
                    c2.col_index = 2; c2.target_id = "item_sheepstick"; c2.header_x = 554; c2.base_x = 492;
                    DetectedShopComponent staff;
                    staff.item_id = "item_mystic_staff"; staff.observed_price = 3200; staff.x = 492; staff.y = 220;
                    staff.has_augment = true; staff.augment_tier = "rare";
                    staff.augment_target_id = "legion_commander_press_the_attack";
                    c2.components = {staff};
                    // Col 3: Weak Common off-skill augment on off-build item -> SKIP!
                    DetectedShopColumn c3;
                    c3.col_index = 3; c3.target_id = "item_yasha"; c3.header_x = 774; c3.base_x = 712;
                    DetectedShopComponent band;
                    band.item_id = "item_boots_of_elves"; band.observed_price = 950; band.x = 712; band.y = 220;
                    band.has_augment = true; band.augment_tier = "common";
                    band.augment_target_id = "legion_commander_overwhelming_odds_dc";
                    c3.components = {band};
                    ahDet.shop_columns = {c0, c1, c2, c3};
                    // Also off-skill Legendary standalone scroll -> MUST_BUY for Ковщик reforge!
                    ahDet.shop_augment = {"legion_commander_overwhelming_odds_dc", "legendary", false, 1400, json::object(), 918, 148};

                    json ahAdv = BuildLocalAdvice(ahDet, db, RunStateStore::DefaultState(), "ah1", "test", 1280, 788, false, Lang::Ru);
                    auto findOff = [&](const std::string& id) -> json {
                        for (const auto& o : ahAdv["offers"])
                            if (o.contains("matched_id") && o["matched_id"].is_string() && o["matched_id"] == id) return o;
                        return json::object();
                    };
                    json oBelt = findOff("item_robe");
                    json oQstaff = findOff("item_quarterstaff");
                    json oReaver = findOff("item_mystic_staff");
                    json oBand = findOff("item_boots_of_elves");
                    json oScroll = json::object();
                    for (const auto& o : ahAdv["offers"]) if (o.value("source", "") == "shop_augment") oScroll = o;

                    check((oBelt.value("verdict", "") == "BUY" || oBelt.value("verdict", "") == "MUST_BUY") &&
                              oBelt.value("bought_for_augment", false) &&
                              oBelt.value("reason", "").find("Переработус") != std::string::npos,
                          "Augment-hunting: affordable off-build item with Rare +Level core augment -> BUY with Переработус advice");
                    check((oQstaff.value("verdict", "") == "BUY" || oQstaff.value("verdict", "") == "MUST_BUY") &&
                              oQstaff.value("reason", "").find("Ковщик") != std::string::npos,
                          "Legendary reforge: affordable off-build item with off-skill Legendary -> BUY with Ковщик reforge advice");
                    check(oScroll.value("verdict", "") == "MUST_BUY" &&
                              oScroll.value("reason", "").find("Ковщик") != std::string::npos,
                          "Legendary reforge: off-skill Legendary shop scroll -> MUST_BUY with Ковщик advice");
                    check(oReaver.value("verdict", "") == "CONSIDER" || oReaver.value("verdict", "") == "SKIP",
                          "Augment-hunting guard: expensive off-build item (3200g) with Rare augment does NOT auto-buy");
                    check(oBand.value("verdict", "") == "SKIP",
                          "Augment-hunting guard: weak Common off-skill augment on off-build item stays SKIP");

                    auto ovAh = BuildAdvisorOverlay(ahDet, ahAdv, db, nullptr, Lang::Ru);
                    bool hasLegBadge = false, hasAugBadge = false, hasLegScroll = false;
                    for (const auto& b : ovAh.badges) {
                        if (b.label.find("ЛЕГЕНДАРКА") != std::string::npos) hasLegBadge = true;
                        if (b.label.find("ПРИМОЧКА") != std::string::npos) hasAugBadge = true;
                        if (b.label.find("ЛЕГ. СКРОЛЛ") != std::string::npos) hasLegScroll = true;
                    }
                    check(hasLegBadge && hasAugBadge && hasLegScroll,
                          "Shop overlay renders distinct ★ ЛЕГЕНДАРКА!, 💎 ПРИМОЧКА!, and ★ ЛЕГ. СКРОЛЛ! badges");
                }

                // 3) Augment Booster modal ignores dimmed 0/0 backpack slot and picks active filled item with open socket!
                {
                    LocalDetection bstDet;
                    bstDet.screen_type = "augment_choice";
                    bstDet.hero_id = "legion_commander";
                    bstDet.augment_pending_id = "evt_support_all";
                    bstDet.augment_slots = {
                        {"item_ultimate_scepter", 3, 1, 791, 590},  // active row 1, 3 filled + 1 open -> BEST!
                        {"item_pipe",             0, 1, 568, 636},  // backpack row 2, 0 filled + 1 open
                        {"item_lifesteal",        0, 0, 791, 636},  // backpack row 2, 0/0 -> MUST SKIP!
                    };
                    json bstAdv = BuildLocalAdvice(bstDet, db, RunStateStore::DefaultState(), "bst1", "test", 1280, 788, false, Lang::Ru);
                    check(!bstAdv["offers"].empty() &&
                              bstAdv["offers"][0].value("matched_id", "") == "item_ultimate_scepter" &&
                              bstAdv["offers"].back().value("matched_id", "") == "item_lifesteal" &&
                              bstAdv["offers"].back().value("verdict", "") == "SKIP",
                          "Augment Booster modal skips 0/0 dimmed backpack slot and recommends active item with 3/4 filled sockets");
                }

                // 2) Augment Upgrader modal (all sockets filled, modify_mode=true) highlights best endgame item with ★ УЛУЧШИТЬ!
                LocalDetection augModDet;
                augModDet.screen_type = "augment_choice";
                augModDet.hero_id = "legion_commander";
                augModDet.augment_modify_mode = true;
                augModDet.augment_slots = {
                    {"item_dc_arcanists_armor", 568, 544, 5, 0},
                    {"item_dc_ristuls_devotion", 1014, 544, 5, 0},
                };
                json augModAdv = BuildLocalAdvice(augModDet, db, RunStateStore::DefaultState(), "am1", "test", 1280, 788, false, Lang::Ru);
                auto ovAugMod = BuildAdvisorOverlay(augModDet, augModAdv, db, nullptr, Lang::Ru);
                check(ovAugMod.active && ovAugMod.badges.size() == 1 &&
                          ovAugMod.badges[0].label.find("УЛУЧШИТЬ") != std::string::npos,
                      "Augment Upgrader modal (modify_mode) highlights permanent filled slot with ★ УЛУЧШИТЬ!");
            }

            // Block 2: Pre-lock Hero Pick overlay (S-tier + team synergy + Hunt Mode unwon hero priority)
            {
                LocalDetection pickDet;
                pickDet.screen_type = "hero_pick";
                pickDet.hero_pick_detected = true;
                pickDet.ally_ids = {"crystal_maiden", "lina"};  // 2 magic allies -> needs frontline!
                pickDet.hero_pick_cards = {
                    {"legion_commander", 0.20f, 0.83f, 0.023f, 0.078f, true},
                    {"shredder",         0.25f, 0.83f, 0.023f, 0.078f, true},
                    {"dark_seer",        0.48f, 0.83f, 0.023f, 0.078f, true},
                    {"largo",            0.18f, 0.83f, 0.023f, 0.078f, false},  // locked!
                    {"lina",             0.55f, 0.83f, 0.023f, 0.078f, true},   // already picked by ally!
                };
                CollectionStore pickCol;
                pickCol.SetHuntMode(false);
                auto ovPick = BuildHeroPickOverlay(pickDet, db, &pickCol, Lang::Ru);
                check(ovPick.active && ovPick.badges.size() == 3 &&
                          std::fabs(ovPick.badges[0].box_cx - 0.20f) < 0.001f &&
                          ovPick.badges[0].label.find("#1") != std::string::npos &&
                          ovPick.banner.find("Legion Commander") != std::string::npos &&
                          ovPick.banner.find("фронтлайн") != std::string::npos,
                      "Hero Pick overlay highlights top available S-tier frontline pick and ignores locked/ally heroes");

                // Hunt Mode ON + LC already won -> should prioritize unwon available hero (Timbersaw / Dark Seer) with Pink trophy!
                pickCol.MarkHeroWon("legion_commander", db);
                pickCol.SetHuntMode(true);
                auto ovHunt = BuildHeroPickOverlay(pickDet, db, &pickCol, Lang::Ru);
                int wonCards = 0, unwonAvailCards = 0, dimmedCards = 0;
                for (const auto& hc : ovHunt.hero_challenge_cards) {
                    if (hc.won) wonCards++;
                    if (hc.available && !hc.won) unwonAvailCards++;
                    if (hc.dim_completed) dimmedCards++;
                }
                check(ovHunt.active && !ovHunt.badges.empty() &&
                          ovHunt.badges[0].tone == OverlayTone::Pink &&
                          std::fabs(ovHunt.badges[0].box_cx - 0.20f) > 0.01f &&
                          ovHunt.banner.find("ОХОТА") != std::string::npos &&
                          ovHunt.banner.find("1/31") != std::string::npos &&
                          wonCards == 1 && unwonAvailCards == 2 && dimmedCards == 1,
                      "Hero Pick Hunt Mode prioritizes best unwon available hero and emits per-card Hero Challenge overlays");

                // Hunt Mode OFF + LC won -> still marks completed (won=1) and uncompleted available (2) without dimming completed cards!
                pickCol.SetHuntMode(false);
                auto ovNonHunt = BuildHeroPickOverlay(pickDet, db, &pickCol, Lang::Ru);
                int nhWon = 0, nhUnwon = 0, nhDim = 0;
                for (const auto& hc : ovNonHunt.hero_challenge_cards) {
                    if (hc.won) nhWon++;
                    if (hc.available && !hc.won) nhUnwon++;
                    if (hc.dim_completed) nhDim++;
                }
                check(ovNonHunt.active && ovNonHunt.badges.size() == 3 &&
                          ovNonHunt.banner.find("1/31") != std::string::npos &&
                          nhWon == 1 && nhUnwon == 2 && nhDim == 0,
                      "Hero Pick non-Hunt mode still marks Hero Challenge progress on cards without dimming completed heroes");

                // CollectionStore::SyncHeroesWon + Strange Exchange tooltip sync banner + synthetic 31-hero tooltip CV check
                {
                    CollectionStore syncCol;
                    auto syncPath = UserDataDir() / "test_hero_challenge_sync.json";
                    fs::remove(syncPath);
                    syncCol.SetStoragePath(syncPath);
                    syncCol.Load();
                    check(syncCol.SyncHeroesWon({"axe", "lina", "invalid_hero"}, db) &&
                              syncCol.HeroesWonCount() == 2 && syncCol.IsHeroWon("axe") && syncCol.IsHeroWon("lina"),
                          "CollectionStore::SyncHeroesWon syncs valid heroes and ignores unknown IDs");
                    check(!syncCol.SyncHeroesWon({"lina", "axe"}, db),
                          "CollectionStore::SyncHeroesWon is idempotent for identical set");
                    check(syncCol.SyncHeroesWon({"kunkka"}, db) &&
                              syncCol.HeroesWonCount() == 1 && !syncCol.IsHeroWon("axe") && syncCol.IsHeroWon("kunkka"),
                          "CollectionStore::SyncHeroesWon atomically replaces stale heroes_won set");

                    std::vector<std::string> all31;
                    for (const auto& kv : db.Heroes().items()) all31.push_back(kv.key());
                    check(syncCol.SyncHeroesWon(all31, db) && syncCol.HeroesWonCount() == (int)all31.size(),
                          "CollectionStore::SyncHeroesWon supports full 31/31 completion");
                    auto colJ = syncCol.ToJson(db, Lang::Ru);
                    bool masterDone = false;
                    for (const auto& a : colJ["achievements"]) {
                        if (a["id"] == "beat_ascension_3_all_heroes") masterDone = a["done"].get<bool>();
                    }
                    check(masterDone, "CollectionStore::SyncHeroesWon auto-completes beat_ascension_3_all_heroes at 31/31");
                    fs::remove(syncPath);

                    // Strange Exchange overlay when Hero Challenge tooltip is detected
                    LocalDetection hcDet;
                    hcDet.strange_exchange_detected = true;
                    hcDet.hero_challenge_detected = true;
                    hcDet.hero_challenge_won = {"axe", "crystal_maiden", "gyrocopter", "kunkka",
                                                "legion_commander", "lina", "shredder", "windrunner"};
                    auto hcOvl = BuildStrangeExchangeOverlay(hcDet, json::object(), db, Lang::Ru);
                    check(hcOvl.active && hcOvl.badges.empty() &&
                              hcOvl.banner.find("8/31") != std::string::npos,
                          "BuildStrangeExchangeOverlay shows Hero Challenge synced banner without obscuring tooltip");

                    // Synthetic 1920x1080 frame with Valve's exact 700x148 #181d20 31-hero Achievement tooltip (8 colored + 23 gray)
                    RgbaImage tipImg;
                    tipImg.w = 1920;
                    tipImg.h = 1080;
                    tipImg.bgra.assign((size_t)1920 * 1080 * 4, 0);
                    const int tx0 = 510, ty0 = 420, tw = 696, th = 148;
                    for (int y = ty0; y < ty0 + th; y++) {
                        for (int x = tx0; x < tx0 + tw; x++) {
                            uint8_t* p = tipImg.bgra.data() + ((size_t)y * tipImg.w + x) * 4;
                            p[0] = 32; p[1] = 29; p[2] = 24; p[3] = 255;
                        }
                    }
                    std::vector<std::string> earned8 = {"axe", "crystal_maiden", "gyrocopter", "kunkka",
                                                        "legion_commander", "lina", "shredder", "windrunner"};
                    std::set<std::string> earnedSet(earned8.begin(), earned8.end());
                    std::vector<std::string> ordered = earned8;
                    std::vector<std::string> rest;
                    for (const auto& h : all31) if (!earnedSet.count(h)) rest.push_back(h);
                    std::sort(rest.begin(), rest.end());
                    ordered.insert(ordered.end(), rest.begin(), rest.end());
                    for (size_t idx = 0; idx < ordered.size() && idx < 31; idx++) {
                        int row = (int)idx / 15, col = (int)idx % 15;
                        RgbaImage mini;
                        check(DecodeImageFile(icons / "hero_mini" / (ordered[idx] + ".png"), mini, false),
                              "Decode hero_mini fixture icon");
                        bool isCol = (idx < earned8.size());
                        for (size_t k = 0; k < (size_t)mini.w * mini.h; k++) {
                            uint8_t* px = mini.bgra.data() + k * 4;
                            float a = px[3] / 255.0f;
                            float b = px[0], g = px[1], r = px[2];
                            if (!isCol) {
                                float lum = (0.114f * b + 0.587f * g + 0.299f * r) * 0.55f;
                                b = g = r = lum;
                            }
                            px[0] = (uint8_t)std::lround(b * a + 32.0f * (1.0f - a));
                            px[1] = (uint8_t)std::lround(g * a + 29.0f * (1.0f - a));
                            px[2] = (uint8_t)std::lround(r * a + 24.0f * (1.0f - a));
                            px[3] = 255;
                        }
                        mini = ResizeBgra(mini, 40, 40);
                        int dx0 = tx0 + 14 + col * 44;
                        int dy0 = ty0 + 10 + row * 44;
                        for (int y = 0; y < 40; y++) {
                            memcpy(tipImg.bgra.data() + ((size_t)(dy0 + y) * tipImg.w + dx0) * 4,
                                   mini.bgra.data() + (size_t)y * 40 * 4, 40 * 4);
                        }
                    }
                    auto tipDet = core.vision_.Analyze(tipImg, db, false);
                    std::sort(earned8.begin(), earned8.end());
                    check(tipDet.hero_challenge_detected && tipDet.screen_type == "strange_exchange" &&
                              tipDet.hero_challenge_won == earned8,
                          "LocalBitmapVision reads exact 8/31 earned heroes from 31-hero Achievement tooltip");
                }

                // Optional real Hero Challenge tooltip verification when DH_HERO_CHALLENGE_IMG env var is provided
                wchar_t hcImgPath[1024]{};
                if (GetEnvironmentVariableW(L"DH_HERO_CHALLENGE_IMG", hcImgPath, 1024) > 0) {
                    RgbaImage realHc;
                    check(DecodeImageFile(fs::path(hcImgPath), realHc, false), "Decode DH_HERO_CHALLENGE_IMG");
                    auto hd = core.vision_.Analyze(realHc, db, false);
                    std::cout << "Real HeroChallenge detect: detected=" << hd.hero_challenge_detected
                              << " won=" << hd.hero_challenge_won.size() << " -> " << json(hd.hero_challenge_won) << "\n";
                    check(hd.hero_challenge_detected && hd.hero_challenge_won.size() >= 7,
                          "LocalBitmapVision reads real Hero Challenge tooltip screenshot accurately");
                }

                // Optional real screenshot verification when DH_HERO_PICK_PNG / DH_STRANGE_EXCHANGE_PNG env vars are provided
                wchar_t pickPng[1024]{};
                if (GetEnvironmentVariableW(L"DH_HERO_PICK_PNG", pickPng, 1024) > 0) {
                    RgbaImage realPick;
                    check(DecodeImageFile(fs::path(pickPng), realPick, false), "Decode DH_HERO_PICK_PNG");
                    auto rd = core.vision_.Analyze(realPick, db, false);
                    int availCnt = 0;
                    for (const auto& c : rd.hero_pick_cards) if (c.available) availCnt++;
                    std::cout << "Real HeroPick detect: screen=" << rd.screen_type << " cards=" << rd.hero_pick_cards.size()
                              << " avail=" << availCnt << "\n";
                    check(rd.hero_pick_detected && rd.screen_type == "hero_pick" && rd.hero_pick_cards.size() == 31 && availCnt == 10,
                          "LocalBitmapVision detects real Hero Pick screen with exact 31 cards (10 unlocked)");
                }
                wchar_t sePng[1024]{};
                if (GetEnvironmentVariableW(L"DH_STRANGE_EXCHANGE_PNG", sePng, 1024) > 0) {
                    RgbaImage realSe;
                    check(DecodeImageFile(fs::path(sePng), realSe, false), "Decode DH_STRANGE_EXCHANGE_PNG");
                    auto sd = core.vision_.Analyze(realSe, db, false);
                    bool foundLargo = false;
                    for (const auto& lh : sd.strange_exchange_locked_heroes) if (lh.hero_id == "largo") foundLargo = true;
                    std::cout << "Real StrangeExchange detect: unlocked=" << sd.detected_unlocked_nodes.size()
                              << " locked_heroes=" << sd.strange_exchange_locked_heroes.size()
                              << " largo=" << foundLargo << "\n";
                    check(sd.strange_exchange_detected && sd.detected_unlocked_nodes.size() == 29 &&
                              !sd.strange_exchange_locked_heroes.empty() && foundLargo,
                          "LocalBitmapVision detects real Strange Exchange 29/64 nodes and locked Largo in left hero panel");
                }

                // Regression: exact Valve 108% LocalPlayer portrait (76x43 @ (116,5)) with half-HP bar, 4 hearts,
                // parallelogram clip, allies (56x32 @ (190/244/298,5)), Discord left-edge overlap, and bottom-HUD ability fallback!
                {
                    auto timber = blank();
                    paste(timber, icons / "heroes/shredder.png", 116, 5, 76, 43);
                    // Half-HP green/black bar covering top 5px of slot 0
                    for (int y = 5; y < 10; y++) {
                        for (int x = 116; x < 192; x++) {
                            auto p = &timber.bgra[4 * (y * timber.w + x)];
                            if (x < 154) { p[0] = 40; p[1] = 215; p[2] = 95; }
                            else { p[0] = 10; p[1] = 10; p[2] = 10; }
                        }
                    }
                    // 4 red life hearts overlapping bottom of slot 0 (y=36..55)
                    for (int y = 36; y < 56; y++) {
                        for (int x = 122; x < 186; x++) {
                            auto p = &timber.bgra[4 * (y * timber.w + x)];
                            p[0] = 30; p[1] = 35; p[2] = 220;
                        }
                    }
                    // Parallelogram mask cutout on slot 0 edges
                    for (int y = 5; y < 48; y++) {
                        int rel = y - 5;
                        int lx = 116 + (int)std::lround(7.0f - 0.15f * (float)rel);
                        int rx = 116 + (int)std::lround(75.0f - 0.15f * (float)rel);
                        for (int x = 116; x < 192; x++) {
                            if (x < lx || x > rx) {
                                auto p = &timber.bgra[4 * (y * timber.w + x)];
                                p[0] = 28; p[1] = 18; p[2] = 24;
                            }
                        }
                    }
                    // 3 allies (80% ui-scale -> 56x32 @ (190, 244, 298), y=5)
                    paste(timber, icons / "heroes/lina.png", 190, 5, 56, 32);
                    paste(timber, icons / "heroes/void_spirit.png", 244, 5, 56, 32);
                    paste(timber, icons / "heroes/dark_seer.png", 298, 5, 56, 32);

                    auto td = core.vision_.Analyze(timber, db, false);
                    std::set<std::string> gotAllies(td.ally_ids.begin(), td.ally_ids.end());
                    check(td.hero_id == "shredder" && td.hero_score >= 0.90f && td.lives == 4 &&
                              gotAllies == std::set<std::string>({"lina", "void_spirit", "dark_seer"}),
                          "hud: 76x43 masked LocalPlayer (Timbersaw + HP bar + 4 hearts) and 56x32 allies detected");

                    // Simulate Discord Voice Overlay pill covering left 18px of slot 0
                    auto discordTimber = timber;
                    for (int y = 12; y < 28; y++) {
                        for (int x = 116; x < 134; x++) {
                            auto p = &discordTimber.bgra[4 * (y * discordTimber.w + x)];
                            p[0] = 22; p[1] = 20; p[2] = 24;
                        }
                    }
                    auto dd = core.vision_.Analyze(discordTimber, db, false);
                    check(dd.hero_id == "shredder" && dd.hero_score >= 0.70f,
                          "hud: 76x43 masked portrait survives left-edge Discord overlay");

                    // Simulate 100% blocked slot 0 portrait + live bottom HUD HP bar + 5-slot Timbersaw E ability
                    auto occluded = blank();
                    for (int y = 5; y < 48; y++) {
                        for (int x = 116; x < 192; x++) {
                            auto p = &occluded.bgra[4 * (y * occluded.w + x)];
                            uint8_t v = ((x + y) & 4) ? 140 : 25;
                            p[0] = v; p[1] = v; p[2] = v;
                        }
                    }
                    for (int y = 742; y < 760; y++) {
                        for (int x = 462; x < 648; x++) {
                            auto p = &occluded.bgra[4 * (y * occluded.w + x)];
                            p[0] = 35; p[1] = 190; p[2] = 60;
                        }
                    }
                    paste(occluded, icons / "abilities/shredder_reactive_armor_dc.png", 556, 691, 38, 38);
                    auto od = core.vision_.Analyze(occluded, db, false);
                    check(od.hero_id == "shredder",
                          "hud: bottom-HUD 5-slot ability fallback recovers hero_id when top-left portrait is occluded");
                }
                wchar_t livePng[1024]{};
                if (GetEnvironmentVariableW(L"DH_TIMBER_LIVE_PNG", livePng, 1024) > 0) {
                    RgbaImage realLive;
                    check(DecodeImageFile(fs::path(livePng), realLive, false), "Decode DH_TIMBER_LIVE_PNG");
                    auto ld = core.vision_.Analyze(realLive, db, false);
                    std::set<std::string> gotAllies(ld.ally_ids.begin(), ld.ally_ids.end());
                    std::set<std::string> gotInv(ld.inventory_ids.begin(), ld.inventory_ids.end());
                    std::cout << "Real TimberLive detect: hero=" << ld.hero_id << " (" << ld.hero_score
                              << ") screen=" << ld.screen_type << " gold=" << ld.gold << " lives=" << ld.lives
                              << " allies=" << json(ld.ally_ids) << " inv=" << json(ld.inventory_ids)
                              << " skills=" << json(ld.skill_levels) << " souvs=" << json(ld.owned_souvenir_ids) << "\n";
                    check(ld.hero_id == "shredder" && ld.hero_score >= 0.90f && ld.screen_type == "gameplay" &&
                              ld.gold == 653 && ld.lives == 4 &&
                              gotAllies == std::set<std::string>({"lina", "void_spirit", "dark_seer"}) &&
                              gotInv.contains("item_shawl") && gotInv.contains("item_boots"),
                          "LocalBitmapVision detects real 3440x1440 Timbersaw gameplay frame completely");
                }

                // 5-ability shifted bottom HUD (+10px invX0=702, row pitch 35px, 6 augment hexagons, CD Arcane Boots, 5-ab skill pips)
                {
                    auto s5 = blank();
                    paste(s5, icons / "heroes/shredder.png", 116, 5, 76, 43);
                    // Metallic outer rims at x0=702 (x=697..699, 843..845) + dark inner edges + 48px vertical dividers (746..747, 794..795)
                    for (int y = 688; y < 762; y++) {
                        auto setCol = [&](int x0, int x1, uint8_t v) {
                            for (int x = x0; x < x1; x++) {
                                size_t o = ((size_t)y * s5.w + x) * 4;
                                s5.bgra[o + 0] = v; s5.bgra[o + 1] = v; s5.bgra[o + 2] = v; s5.bgra[o + 3] = 255;
                            }
                        };
                        setCol(697, 700, 125); setCol(700, 702, 18);
                        setCol(741, 745, 90);  setCol(746, 748, 12); setCol(750, 754, 90);
                        setCol(789, 793, 90);  setCol(794, 796, 12); setCol(798, 802, 90);
                        setCol(840, 843, 18);  setCol(843, 846, 125);
                    }
                    // (0,0) Bloodstone at (702,689) with 6 stacked bright augment hexagons up the entire left edge (x=1..13, y=10..30)
                    paste(s5, icons / "items/item_bloodstone.png", 702, 689, 44, 32);
                    for (int y = 699; y < 720; y++) {
                        for (int x = 703; x < 715; x++) {
                            size_t o = ((size_t)y * s5.w + x) * 4;
                            s5.bgra[o + 0] = 240; s5.bgra[o + 1] = (uint8_t)((y * 23) % 255); s5.bgra[o + 2] = 30;
                        }
                    }
                    // (1,0) Arcane Boots at (702,724) on cooldown (darkened 55% + bright white "24" center digits)
                    paste(s5, icons / "items/item_arcane_boots.png", 702, 724, 44, 32);
                    for (int y = 724; y < 756; y++) {
                        for (int x = 702; x < 746; x++) {
                            size_t o = ((size_t)y * s5.w + x) * 4;
                            s5.bgra[o + 0] = (uint8_t)(s5.bgra[o + 0] * 55 / 100);
                            s5.bgra[o + 1] = (uint8_t)(s5.bgra[o + 1] * 55 / 100);
                            s5.bgra[o + 2] = (uint8_t)(s5.bgra[o + 2] * 55 / 100);
                        }
                    }
                    for (int y = 735; y < 746; y++) {
                        for (int x = 718; x < 729; x++) {
                            if (x == 723) continue;
                            size_t o = ((size_t)y * s5.w + x) * 4;
                            s5.bgra[o + 0] = 235; s5.bgra[o + 1] = 235; s5.bgra[o + 2] = 235;
                        }
                    }
                    // (1,1) Kaya & Sange at (750,724)
                    paste(s5, icons / "items/item_kaya_and_sange.png", 750, 724, 44, 32);
                    // 5-ability skill pips: Q=4 (449..482), W=4 (491..524), E=4 (533..566), D=1 (589..594 skipped!), R=3 (618..645)
                    auto drawPip = [&](int px) {
                        for (int y = 732; y < 737; y++)
                            for (int x = px; x < px + 5; x++) {
                                size_t o = ((size_t)y * s5.w + x) * 4;
                                s5.bgra[o + 0] = 40; s5.bgra[o + 1] = 195; s5.bgra[o + 2] = 240;
                            }
                    };
                    for (int i = 0; i < 4; i++) { drawPip(449 + i * 9); drawPip(491 + i * 9); drawPip(533 + i * 9); }
                    drawPip(589);  // 5th sub-ability D (must NOT bleed into E or R!)
                    for (int i = 0; i < 3; i++) drawPip(618 + i * 10);

                    auto d5 = core.vision_.Analyze(s5, db, false);
                    std::set<std::string> inv5(d5.inventory_ids.begin(), d5.inventory_ids.end());
                    check(inv5.contains("item_bloodstone") && inv5.contains("item_arcane_boots") &&
                              inv5.contains("item_kaya_and_sange"),
                          "hud: 5-ability shifted inventory (+10px, 35px row pitch, 6 augment hexes, CD Arcane Boots) detected");
                    check(d5.skill_levels == std::vector<int>({4, 4, 4, 3}),
                          "hud: 5-ability skill pips read exact [4,4,4,3] while skipping sub-ability D");
                }

                // Victory banner detection ("ПОБЕДА" / "VICTORY") + auto-win run finalization
                {
                    auto vic = blank();
                    for (int y = 98; y < 148; y++) {
                        for (int x = 440; x < 730; x++) {
                            size_t o = ((size_t)y * vic.w + x) * 4;
                            vic.bgra[o + 0] = 55; vic.bgra[o + 1] = 135; vic.bgra[o + 2] = 42; vic.bgra[o + 3] = 255;
                        }
                    }
                    // White lettering inside top-center green ribbon (~10% white area)
                    for (int y = 112; y < 134; y++) {
                        for (int x = 520; x < 650; x++) {
                            if (((x / 4) & 1) == 0) continue;
                            size_t o = ((size_t)y * vic.w + x) * 4;
                            vic.bgra[o + 0] = 240; vic.bgra[o + 1] = 240; vic.bgra[o + 2] = 240;
                        }
                    }
                    auto vd = core.vision_.Analyze(vic, db, false);
                    check(vd.victory_detected && vd.screen_type == "victory",
                          "victory: top-center green ПОБЕДА/VICTORY banner detected cleanly");
                }

                // Cursed Legendary core-skill augment in Shop ranks near top of CONSIDER (never buried as filler, still warns!)
                {
                    LocalDetection curDet;
                    curDet.screen_type = "shop";
                    curDet.hero_id = "shredder";
                    curDet.gold = 4500;
                    curDet.lives = 3;
                    DetectedShopColumn col;
                    col.col_index = 0;
                    col.target_id = "item_vanguard";
                    DetectedShopComponent comp;
                    comp.item_id = "item_ring_of_health";
                    comp.observed_price = 1957;
                    comp.has_augment = true;
                    comp.has_curse = true;
                    comp.augment_tier = "legendary";
                    comp.augment_target_id = "shredder_whirling_death_dc";
                    col.components.push_back(comp);
                    curDet.shop_columns.push_back(col);
                    // Also add a plain non-augmented component in col 1 to prove Cursed Legendary core-skill ranks above it!
                    DetectedShopColumn col1;
                    col1.col_index = 1;
                    col1.target_id = "item_shivas_guard";
                    DetectedShopComponent plainComp;
                    plainComp.item_id = "item_platemail";
                    plainComp.observed_price = 1400;
                    col1.components.push_back(plainComp);
                    curDet.shop_columns.push_back(col1);

                    auto curAdv = BuildLocalAdvice(curDet, db, RunStateStore::DefaultState(), "cursed_leg",
                                                   "dota2_live", 1280, 788, false, Lang::Ru);
                    bool foundHighConsider = false;
                    for (const auto& o : curAdv.value("offers", json::array())) {
                        if (o.value("verdict", "") == "CONSIDER" && o.value("has_curse", false) &&
                            o.value("augment_tier", "") == "legendary" &&
                            o.value("reason", "").find("проклят") != std::string::npos) {
                            foundHighConsider = true;
                        }
                    }
                    if (!foundHighConsider) std::cout << "curAdv offers=" << curAdv.value("offers", json::array()).dump() << "\n";
                    check(foundHighConsider,
                          "advisor: cursed Legendary core-skill shop component surfaces in CONSIDER with curse warning");
                }

                // Optional end-to-end verification against extracted real Timbersaw final-match frames
                wchar_t finalDirEnv[1024]{};
                if (GetEnvironmentVariableW(L"DH_TIMBER_FINAL_DIR", finalDirEnv, 1024) > 0) {
                    fs::path fdir(finalDirEnv);
                    auto loadAnalyze = [&](const fs::path& rel) {
                        RgbaImage im;
                        check(DecodeImageFile(fdir / rel, im, false), WideToUtf8(rel.wstring()).c_str());
                        return core.vision_.Analyze(im, db, false);
                    };
                    // 1. Final boss 3440x1440 live frame (5-ability HUD, 6-socket items, pie-sweep CD safety)
                    {
                        auto d = loadAnalyze("dota_now2.png");
                        std::set<std::string> inv(d.inventory_ids.begin(), d.inventory_ids.end());
                        std::set<std::string> sv(d.owned_souvenir_ids.begin(), d.owned_souvenir_ids.end());
                        std::cout << "FinalBoss now2: hero=" << d.hero_id << " skills=" << json(d.skill_levels)
                                  << " inv=" << json(d.inventory_ids) << " souvs=" << json(d.owned_souvenir_ids) << "\n";
                        check(d.hero_id == "shredder" && d.skill_levels == std::vector<int>({4, 4, 4, 3}) &&
                                  inv.contains("item_bloodstone") &&
                                  inv.contains("item_kaya_and_sange") && inv.contains("item_dc_spell_prism") &&
                                  !inv.contains("item_precious_egg") && !inv.contains("item_orb_of_frost") &&
                                  !inv.contains("item_echo_sabre") && !inv.contains("item_quelling_blade") &&
                                  !inv.contains("item_magic_stick") &&
                                  sv == std::set<std::string>({"item_dark_carnival_relic_lifeline_chain", "item_dark_carnival_relic_warped_saw"}),
                              "real finale: dota_now2 detects 5-ab skills [4,4,4,3], shifted 6-hex inventory, 0 CD hallucinations, exact 2 souvs");
                    }
                    // 1b. 5-ability shifted full 6/6 inventory (incl. CD Arcane Boots & Arcanist's Armor)
                    {
                        auto d1 = loadAnalyze("audit_frames/shop_1600.png");
                        std::set<std::string> inv1(d1.inventory_ids.begin(), d1.inventory_ids.end());
                        auto d2 = loadAnalyze("finale_frames/f_1248_event.png");
                        std::set<std::string> inv2(d2.inventory_ids.begin(), d2.inventory_ids.end());
                        std::cout << "Finale 6/6 inv shop_1600=" << json(d1.inventory_ids)
                                  << " f_1248=" << json(d2.inventory_ids) << "\n";
                        check(inv1.contains("item_shawl") && inv1.contains("item_shivas_guard") &&
                                  inv1.contains("item_dc_spell_prism") && inv1.contains("item_arcane_boots") &&
                                  inv1.contains("item_kaya") && inv1.contains("item_cloak") &&
                                  inv2.contains("item_veil_of_discord") && inv2.contains("item_shivas_guard") &&
                                  inv2.contains("item_dc_arcanists_armor") && inv2.contains("item_arcane_boots") &&
                                  inv2.contains("item_kaya_and_sange") && inv2.contains("item_dc_spell_prism"),
                              "real finale: 5-ab shifted 6/6 inventory (incl. CD Arcane Boots & Arcanist's Armor) 100% exact");
                    }
                    // 2. Phantom souvenir rejection (blue crate + orange lamp in combat)
                    {
                        auto d = loadAnalyze("finale_frames/f_0200_souv4.png");
                        std::set<std::string> sv(d.owned_souvenir_ids.begin(), d.owned_souvenir_ids.end());
                        std::cout << "Finale souv4: souvs=" << json(d.owned_souvenir_ids) << "\n";
                        check(sv == std::set<std::string>({"item_dark_carnival_relic_lifeline_chain", "item_dark_carnival_relic_warped_saw"}),
                              "real finale: f_0200_souv4 rejects combat crate/lamp phantom souvenirs");
                    }
                    // 3. Shifted 3x3 Augment Modal + 6/7-socket counting
                    {
                        auto d = loadAnalyze("finale_frames/f_1324_aug_bs.png");
                        std::map<std::string, std::pair<int, int>> sm;
                        for (const auto& sl : d.augment_slots) sm[sl.item_id] = {sl.filled_sockets, sl.empty_sockets};
                        std::cout << "Finale aug_1324: screen=" << d.screen_type << " slots=" << d.augment_slots.size();
                        for (const auto& sl : d.augment_slots)
                            std::cout << " " << sl.item_id << "(" << sl.filled_sockets << "F/" << sl.empty_sockets << "E)";
                        std::cout << "\n";
                        check(d.screen_type == "augment_choice" &&
                                  sm.count("item_bloodstone") && sm["item_bloodstone"] == std::make_pair(3, 3) &&
                                  sm.count("item_kaya_and_sange") && sm["item_kaya_and_sange"] == std::make_pair(3, 1) &&
                                  sm.count("item_dc_arcanists_armor") && sm["item_dc_arcanists_armor"].second >= 4 &&
                                  sm.count("item_shivas_guard") && sm.count("item_arcane_boots") && sm.count("item_dc_spell_prism"),
                              "real finale: f_1324_aug_bs detects all 6 shifted items + exact 6-socket Bloodstone & 4-socket K&S");
                    }
                    // 4. Victory banner
                    {
                        auto d = loadAnalyze("finale_frames/f_1824_victory.png");
                        std::cout << "Finale victory: screen=" << d.screen_type << " vic=" << d.victory_detected << "\n";
                        check(d.screen_type == "victory" && d.victory_detected,
                              "real finale: f_1824_victory detects ПОБЕДА banner");
                    }
                    // 5. All 5 failed HUD gold frames
                    {
                        auto g1 = loadAnalyze("audit_frames/gold_0330_7672.png");
                        auto g2 = loadAnalyze("audit_frames/gold_0600_798.png");
                        auto g3 = loadAnalyze("audit_frames/gold_0010_5.png");
                        auto g4 = loadAnalyze("finale_frames/f_0312_gold3370.png");
                        auto g5 = loadAnalyze("finale_frames/f_1218_gold150.png");
                        std::cout << "Finale gold fixes: 2672->" << g1.gold << " 298->" << g2.gold
                                  << " 584->" << g3.gold << " 1370->" << g4.gold << " 1507->" << g5.gold << "\n";
                        check(g1.gold == 2672 && g2.gold == 298 && g3.gold == 584 && g4.gold == 1370 && g5.gold == 1507,
                              "real finale: all 5 HUD gold OCR failure cases (2672, 298, 584, 1370, 1507) now read 100% accurately");
                    }
                    // 6. Shop markup/discount 4-digit prices in f_0830_shop.png
                    {
                        auto s = loadAnalyze("finale_frames/f_0830_shop.png");
                        std::set<int> prices;
                        for (const auto& col : s.shop_columns)
                            for (const auto& cp : col.components)
                                if (cp.observed_price > 0) prices.insert(cp.observed_price);
                        for (const auto& lo : s.limited_offers)
                            if (lo.price > 0) prices.insert(lo.price);
                        std::cout << "Finale shop_0830 prices: " << json(prices) << "\n";
                        check(s.screen_type == "shop" && prices.count(1395) && prices.count(1163) &&
                                  prices.count(730) && prices.count(1606) && prices.count(4964),
                              "real finale: f_0830_shop reads marked-up 4-digit (1395, 1163) & discounted (730, 1606, 4964) prices");
                    }
                }
            }
        }

        // New regression checks (2026-12-18 match audit): Shared DXGI Tap, Phantom Shop/Boss rejection, Round-1 Boots fallback, Shop pill layout
        {
            // 1. Shared DXGI BGRA Tap publish/wait + zero-duplicate semantics
            SetSharedDxgiProviderActive(true);
            SetSharedDxgiTapConsumer(true, 320, 180, true);
            auto req = GetSharedDxgiTapRequest();
            check(req.active && req.high_rate_120 && req.dst_w == 320 && req.dst_h == 180 && IsSharedDxgiProviderActive(),
                  "Shared DXGI tap activates provider and propagates 120 FPS high-rate request");
            RgbaImage tapImg;
            tapImg.w = 320; tapImg.h = 180;
            tapImg.bgra.assign((size_t)320 * 180 * 4, 0);
            tapImg.bgra[0] = 42; tapImg.bgra[1] = 133; tapImg.bgra[2] = 211; tapImg.bgra[3] = 255;
            PublishSharedDxgiBgra(tapImg, 123.456);
            RgbaImage got;
            uint64_t seq = 0;
            double ts = 0.0;
            bool ok1 = WaitSharedDxgiBgra(got, seq, ts, 50);
            bool ok2 = WaitSharedDxgiBgra(got, seq, ts, 15);
            SetSharedDxgiTapConsumer(false, 0, 0, false);
            SetSharedDxgiProviderActive(false);
            check(ok1 && !ok2 && got.w == 320 && got.h == 180 && got.bgra[0] == 42 && got.bgra[2] == 211 &&
                      std::fabs(ts - 123.456) < 1e-6,
                  "Shared DXGI tap delivers fresh frame once and times out cleanly without returning stale duplicates");

            // 2. Phantom shop in combat (gold particles in #ShopTab + 2 stray headers, 0 components, no shop backdrop) MUST stay gameplay!
            RgbaImage fakeShop = blank();
            paste(fakeShop, icons / "heroes/crystal_maiden.png", 116, 5, 76, 43);
            for (int y = 145; y < 380; ++y)
                for (int x = 65; x < 107; ++x) {
                    auto* p = &fakeShop.bgra[4 * (y * fakeShop.w + x)];
                    p[0] = 10; p[1] = 165; p[2] = 230; p[3] = 255;
                }
            paste(fakeShop, icons / "items/item_moon_shard.png", 223, 134, 56, 41);
            paste(fakeShop, icons / "items/item_power_treads.png", 444, 134, 56, 41);
            auto fakeShopDet = core.vision_.Analyze(fakeShop, db);
            check(fakeShopDet.hero_id == "crystal_maiden" && fakeShopDet.screen_type == "gameplay" &&
                      fakeShopDet.shop_columns.empty(),
                  "combat gold particles with 0 recipe components never trigger a phantom Shop overlay");

            // 3. Final Boss fight ("ВЫХОД НА БИС" top banner + crimson Boss HP bar + bright floor spots) MUST NOT trigger Mystery Shuffle!
            RgbaImage bossFrame = blank();
            paste(bossFrame, icons / "heroes/crystal_maiden.png", 116, 5, 76, 43);
            // Top-center dark banner with gold rim
            for (int y = 6; y < 38; ++y)
                for (int x = 524; x < 644; ++x) {
                    auto* p = &bossFrame.bgra[4 * (y * bossFrame.w + x)];
                    bool rim = (y < 9 || y >= 35);
                    p[0] = rim ? 20 : 12; p[1] = rim ? 175 : 10; p[2] = rim ? 225 : 24; p[3] = 255;
                }
            // Muted grayscale inventory slots (2+ slots with contrast, low sat)
            for (int c = 0; c < 3; ++c) {
                int sx = 692 + c * 48, sy = 689;
                for (int y = sy + 6; y < sy + 32; ++y)
                    for (int x = sx + 6; x < sx + 40; ++x) {
                        uint8_t v = (uint8_t)(((x + y) & 4) ? 120 : 40);
                        auto* p = &bossFrame.bgra[4 * (y * bossFrame.w + x)];
                        p[0] = v; p[1] = v; p[2] = v; p[3] = 255;
                    }
            }
            // Crimson Final Boss HP bar at top-center (x=384..784, y=116..144)
            for (int y = 116; y < 144; ++y)
                for (int x = 400; x < 768; ++x) {
                    auto* p = &bossFrame.bgra[4 * (y * bossFrame.w + x)];
                    p[0] = 22; p[1] = 20; p[2] = 205; p[3] = 255;
                }
            // Bright warm spotlight circles at all 24 MysteryBox tile spots
            static constexpr float kMbY[4] = {0.1213f, 0.2313f, 0.3694f, 0.5485f};
            static constexpr float kMbDx[4] = {0.1552f, 0.1746f, 0.1970f, 0.2265f};
            for (int r = 0; r < 4; ++r) {
                int ly = (int)std::lround(kMbY[r] * 788.0f);
                for (int c = 0; c < 6; ++c) {
                    int px = (int)std::lround(583.53f + (c - 2.5f) * kMbDx[r] * 788.0f);
                    for (int y = std::max(0, ly - 10); y < std::min(bossFrame.h, ly + 10); ++y)
                        for (int x = std::max(0, px - 14); x < std::min(bossFrame.w, px + 14); ++x) {
                            auto* p = &bossFrame.bgra[4 * (y * bossFrame.w + x)];
                            p[0] = 60; p[1] = 160; p[2] = 180; p[3] = 255;
                        }
                }
            }
            auto bossDet = core.vision_.Analyze(bossFrame, db);
            check(!bossDet.sideshow_detected && !bossDet.sideshow_mystery_box,
                  "Final Boss arena with crimson Boss HP bar never triggers phantom Mystery Shuffle");

            // 4. Round-1 sole temp filler item (e.g. Bracer) augment modal promotes temp fallback & renders badge
            LocalDetection r1Aug;
            r1Aug.screen_type = "augment_choice";
            r1Aug.hero_id = "crystal_maiden";
            r1Aug.augment_slots = {{"item_bracer", 0, 1, 568, 545}};
            auto r1Adv = BuildLocalAdvice(r1Aug, db, RunStateStore::DefaultState(), "r1aug", "test", 1280, 788, false, Lang::Ru);
            auto r1Ovl = BuildAdvisorOverlay(r1Aug, r1Adv, db, nullptr, Lang::Ru);
            check(!r1Adv["offers"].empty() && r1Adv["offers"][0].value("verdict", "") == "BUY" &&
                      r1Adv["offers"][0].value("temp_fallback", false) &&
                      r1Ovl.active && r1Ovl.badges.size() == 1,
                  "Round-1 sole open-socket temp item promotes temp fallback and shows overlay badge");

            // 5. Shared DXGI consumer token prevents late Reset() of an older runner from killing a newer runner's tap
            SetSharedDxgiProviderActive(true);
            uint64_t tokA = AcquireSharedDxgiTapConsumer(320, 180, true);
            uint64_t tokB = AcquireSharedDxgiTapConsumer(640, 360, false);
            ReleaseSharedDxgiTapConsumer(tokA);
            auto reqAfterStaleRelease = GetSharedDxgiTapRequest();
            ReleaseSharedDxgiTapConsumer(tokB);
            auto reqAfterRealRelease = GetSharedDxgiTapRequest();
            SetSharedDxgiProviderActive(false);
            check(reqAfterStaleRelease.active && reqAfterStaleRelease.dst_w == 640 &&
                      !reqAfterStaleRelease.high_rate_120 && !reqAfterRealRelease.active,
                  "Shared DXGI consumer token prevents stale Reset() race between concurrent burst runners");

            // 6. Unaffordable unreadable LTO (e.g. 3600g Stormcrafter's Armor at 668g) must never nag 'Проверь цену'
            LocalDetection poorShop;
            poorShop.screen_type = "shop";
            poorShop.hero_id = "crystal_maiden";
            poorShop.gold = 668;
            poorShop.limited_offers = {{"souvenir", "item_dark_carnival_relic_stormcrafters_armor", 0.92f, -1, 910, 258}};
            auto poorAdv = BuildLocalAdvice(poorShop, db, RunStateStore::DefaultState(), "poor_lto", "test", 1280, 788, false, Lang::Ru);
            check(poorAdv.value("headline", "").find("Проверь цену") == std::string::npos,
                  "unreadable LTO far above current gold never nags Check price");

            // 7. Green common scroll above dark purple Shop wood (y=198..225) stays 'common', never misclassified as 'rare'
            RgbaImage scrollShop = blank();
            paste(scrollShop, icons / "heroes/crystal_maiden.png", 116, 5, 76, 43);
            for (int y = 75; y < 620; ++y)
                for (int x = 140; x < 1020; ++x) {
                    auto* p = &scrollShop.bgra[4 * (y * scrollShop.w + x)];
                    p[0] = 52; p[1] = 28; p[2] = 44; p[3] = 255;  // dark purple Shop wood (H~152, S~117, V~52)
                }
            for (int y = 145; y < 380; ++y)
                for (int x = 65; x < 107; ++x) {
                    auto* p = &scrollShop.bgra[4 * (y * scrollShop.w + x)];
                    p[0] = 10; p[1] = 165; p[2] = 230; p[3] = 255;
                }
            for (int y = 635; y < 658; ++y)
                for (int x = 460; x < 540; ++x) {
                    auto* p = &scrollShop.bgra[4 * (y * scrollShop.w + x)];
                    p[0] = 20; p[1] = 180; p[2] = 235; p[3] = 255;
                }
            paste(scrollShop, icons / "items/item_moon_shard.png", 223, 134, 56, 41);
            paste(scrollShop, icons / "items/item_hyperstone.png", 162, 215, 44, 32);
            paste(scrollShop, icons / "items/item_power_treads.png", 444, 134, 56, 41);
            paste(scrollShop, icons / "items/item_boots.png", 383, 215, 44, 32);
            // Bright green common scroll band inside y=120..178 + purple wood below y=198..225
            for (int y = 120; y < 178; ++y)
                for (int x = 828; x < 962; ++x) {
                    auto* p = &scrollShop.bgra[4 * (y * scrollShop.w + x)];
                    p[0] = 35; p[1] = 115; p[2] = 42; p[3] = 255;
                }
            paste(scrollShop, icons / "abilities/crystal_maiden_frostbite_dc.png", 972, 123, 24, 24);
            auto scrollShopDet = core.vision_.Analyze(scrollShop, db);
            check(scrollShopDet.screen_type == "shop" && scrollShopDet.shop_augment.tier == "common",
                  "green common scroll above purple shop wood is classified as common, never rare");

            // 8. Bright green combat grass with no dark top scrim or inter-card gaps never triggers phantom souvenir_choice
            RgbaImage grassFight = blank();
            paste(grassFight, icons / "heroes/crystal_maiden.png", 116, 5, 76, 43);
            for (int y = 160; y < 514; ++y)
                for (int x = 350; x < 1050; ++x) {
                    auto* p = &grassFight.bgra[4 * (y * grassFight.w + x)];
                    p[0] = 55; p[1] = 95; p[2] = 40; p[3] = 255;  // green combat forest across cards AND gaps AND y=210..236
                }
            for (int y = 515; y < 540; ++y)
                for (int x = 480; x < 920; ++x) {
                    auto* p = &grassFight.bgra[4 * (y * grassFight.w + x)];
                    p[0] = 12; p[1] = 15; p[2] = 12; p[3] = 255;  // dark trench below
                }
            paste(grassFight, icons / "souvenirs/item_dark_carnival_relic_stonehall_gauntlet.png", 453, 238, 40, 40);
            paste(grassFight, icons / "souvenirs/item_dark_carnival_relic_stormcrafters_armor.png", 682, 238, 40, 40);
            auto grassDet = core.vision_.Analyze(grassFight, db);
            check(grassDet.screen_type == "gameplay" && grassDet.souvenir_cards.empty() && grassDet.event_cards.empty(),
                  "green combat forest without dark modal header scrim or dark card gaps never triggers souvenir/event modal");

            // 9. Unaffordable augmented shop components (kind="component") never nag 'Проверь цену'
            {
                LocalDetection compShop;
                compShop.screen_type = "shop";
                compShop.hero_id = "crystal_maiden";
                compShop.gold = 710;
                DetectedShopColumn col;
                col.col_index = 0;
                col.target_id = "item_ultimate_scepter";
                DetectedShopComponent comp;
                comp.item_id = "item_blade_of_alacrity";
                comp.score = 0.92f;
                comp.observed_price = -1;
                comp.has_augment = true;
                comp.augment_tier = "common";
                comp.augment_target_id = "crystal_maiden_crystal_nova";
                col.components.push_back(comp);
                compShop.shop_columns.push_back(col);
                auto compAdv = BuildLocalAdvice(compShop, db, RunStateStore::DefaultState(), "comp_floor", "test", 1280, 788, false, Lang::Ru);
                check(compAdv.value("headline", "").find("Проверь цену") == std::string::npos,
                      "unreadable augmented shop component above current gold never nags Check price");
            }

            // 10. Augment Upgrader modal with header tool icon activates modify_mode even when an item has an empty socket
            {
                RgbaImage modImg = blank();
                paste(modImg, icons / "heroes/crystal_maiden.png", 116, 5, 76, 43);
                // Augment modal navy header (y=494..522) + dark 3x3 grid (y=528..658)
                for (int y = 494; y < 522; ++y)
                    for (int x = 550; x < 1190; ++x) {
                        auto* p = &modImg.bgra[4 * (y * modImg.w + x)];
                        p[0] = 68; p[1] = 46; p[2] = 36; p[3] = 255;  // navy H~110, S~120, V~68
                    }
                for (int y = 528; y < 658; ++y)
                    for (int x = 550; x < 1190; ++x) {
                        auto* p = &modImg.bgra[4 * (y * modImg.w + x)];
                        p[0] = 18; p[1] = 16; p[2] = 16; p[3] = 255;
                    }
                // Golden Upgrader tool icon inside header bar left of prompt text (x=660..678, y=500..518)
                for (int y = 500; y < 518; ++y)
                    for (int x = 660; x < 678; ++x) {
                        auto* p = &modImg.bgra[4 * (y * modImg.w + x)];
                        p[0] = 35; p[1] = 175; p[2] = 230; p[3] = 255;
                    }
                // Cell (0,0): Aghanim's Scepter with 1 filled colored socket (sx=607) + 1 empty socket (x=624..638)
                paste(modImg, icons / "items/item_ultimate_scepter.png", 550, 533, 35, 25);
                for (int dy = -8; dy <= 8; ++dy)
                    for (int dx = -8; dx <= 8; ++dx)
                        if (dx * dx + dy * dy <= 64) {
                            auto* p = &modImg.bgra[4 * ((546 + dy) * modImg.w + (607 + dx))];
                            p[0] = 210; p[1] = 130; p[2] = 40; p[3] = 255;
                        }
                for (int x = 624; x <= 638; ++x) {
                    for (int dy : {2, 3, 21, 22}) {
                        auto* p = &modImg.bgra[4 * ((533 + dy) * modImg.w + x)];
                        p[0] = 85; p[1] = 85; p[2] = 85; p[3] = 255;
                    }
                }
                auto modDet = core.vision_.Analyze(modImg, db);
                check(modDet.screen_type == "augment_choice" && modDet.augment_modify_mode &&
                          !modDet.augment_slots.empty() && modDet.augment_slots[0].empty_sockets >= 1,
                      "Augment Upgrader modal with header tool icon activates modify_mode even with empty sockets");
            }

            // 11. Hovered tooltip bleeding bright augment banner left of LTO column never spawns phantom LTO souvenir
            {
                RgbaImage tipShop = scrollShop;
                // Bright blue tooltip strip left of LTO column at y=365..400 + souvenir icon at y=370 and y=440
                for (int y = 368; y < 398; ++y)
                    for (int x = 785; x < 825; ++x) {
                        auto* p = &tipShop.bgra[4 * (y * tipShop.w + x)];
                        p[0] = 120; p[1] = 90; p[2] = 60; p[3] = 255;
                    }
                paste(tipShop, icons / "souvenirs/item_dark_carnival_relic_wisp_spirits.png", 832, 370, 30, 30);
                paste(tipShop, icons / "souvenirs/item_dark_carnival_relic_goblins_greed.png", 832, 440, 30, 30);
                auto tipDet = core.vision_.Analyze(tipShop, db);
                check(tipDet.screen_type == "shop" && tipDet.limited_offers.empty(),
                      "tooltip augment icons bleeding into Specials column never create phantom LTO souvenirs");
            }

            // 12. Match 4 audit: Dimmed backpack component (Blade of Alacrity @ canon_y=639) loses to active Maelstrom
            //     in augment_choice, while remaining a positive fallback when all active slots have 0 empty sockets.
            {
                LocalDetection bpDet;
                bpDet.screen_type = "augment_choice";
                bpDet.hero_id = "windrunner";
                bpDet.augment_slots = {
                    {"item_maelstrom",         0, 2, 568, 545},  // active row 0
                    {"item_dc_vambrace",       2, 1, 791, 545},  // active row 0
                    {"item_blade_of_alacrity", 0, 1, 568, 639},  // dimmed backpack row 2
                };
                json st = RunStateStore::DefaultState();
                st["hero_id"] = "windrunner";
                st["wishlist_items"] = json::array({"item_dc_apex", "item_mjollnir", "item_greater_crit"});
                json bpAdv = BuildLocalAdvice(bpDet, db, st, "bp_active", "test", 1280, 788, false, Lang::Ru);
                check(!bpAdv["offers"].empty() && bpAdv["offers"][0].value("matched_id", "") != "item_blade_of_alacrity",
                      "Match 4: active core item beats dimmed backpack wishlist component in augment_choice");

                LocalDetection bpFallback = bpDet;
                bpFallback.augment_slots = {
                    {"item_maelstrom",         2, 0, 568, 545},  // active full (0 empty)
                    {"item_blade_of_alacrity", 0, 1, 568, 639},  // backpack open fallback
                };
                json fbAdv = BuildLocalAdvice(bpFallback, db, st, "bp_fb", "test", 1280, 788, false, Lang::Ru);
                check(!fbAdv["offers"].empty() && fbAdv["offers"][0].value("matched_id", "") == "item_blade_of_alacrity",
                      "Match 4: dimmed backpack item still serves as fallback when all active slots are full");
            }

            // 13. Match 4 audit: Phantom 0-socket dark cobblestone combat frame (navy strip, 0 header text, 0 sockets)
            //     must NOT trigger augment_choice!
            {
                RgbaImage cobble = blank();
                paste(cobble, icons / "heroes/windrunner.png", 116, 5, 76, 43);
                for (int y = 494; y < 522; ++y)
                    for (int x = 550; x < 1190; ++x) {
                        auto* p = &cobble.bgra[4 * (y * cobble.w + x)];
                        p[0] = 68; p[1] = 46; p[2] = 36; p[3] = 255;  // navy matching isAugNavy, NO white text
                    }
                for (int y = 528; y < 658; ++y)
                    for (int x = 550; x < 1190; ++x) {
                        auto* p = &cobble.bgra[4 * (y * cobble.w + x)];
                        p[0] = 18; p[1] = 16; p[2] = 16; p[3] = 255;
                    }
                paste(cobble, icons / "items/item_dc_quickening_charm.png", 550, 533, 35, 25);  // 0 sockets!
                auto cobDet = core.vision_.Analyze(cobble, db, false);
                check(cobDet.screen_type == "gameplay" && cobDet.augment_slots.empty(),
                      "Match 4: phantom 0-socket cobblestone frame without header text stays gameplay");
            }

            // 14. Match 4 audit: 5-ability & 6-ability ally-click protection catches Hoodwink & Kunkka without hurting own WR!
            {
                RgbaImage ownWr = blank();
                paste(ownWr, icons / "heroes/windrunner.png", 116, 5, 76, 43);
                paste(ownWr, icons / "abilities/windrunner_shackleshot_dc.png", 460, 691, 38, 38);
                paste(ownWr, icons / "abilities/windrunner_powershot_dc.png", 508, 691, 38, 38);
                paste(ownWr, icons / "abilities/windrunner_windrun_dc.png", 556, 691, 38, 38);
                paste(ownWr, icons / "abilities/windrunner_focusfire_dc.png", 604, 691, 38, 38);
                paste(ownWr, icons / "items/item_mjollnir.png", 692, 689, 44, 32);
                auto ownDet = core.vision_.Analyze(ownWr, db, false);

                RgbaImage allyHw = blank();
                paste(allyHw, icons / "heroes/windrunner.png", 116, 5, 76, 43);
                paste(allyHw, icons / "abilities/hoodwink_acorn_shot.png", 460, 691, 38, 38);
                paste(allyHw, icons / "abilities/hoodwink_bushwhack.png", 508, 691, 38, 38);
                paste(allyHw, icons / "abilities/hoodwink_scurry.png", 556, 691, 38, 38);
                paste(allyHw, icons / "abilities/hoodwink_sharpshooter.png", 604, 691, 38, 38);
                paste(allyHw, icons / "items/item_satanic.png", 692, 689, 44, 32);
                auto hwDet = core.vision_.Analyze(allyHw, db, false);

                RgbaImage allyKk = blank();
                paste(allyKk, icons / "heroes/windrunner.png", 116, 5, 76, 43);
                paste(allyKk, icons / "abilities/kunkka_torrent.png", 446, 690, 36, 36);
                paste(allyKk, icons / "abilities/kunkka_ghostship.png", 616, 690, 36, 36);
                paste(allyKk, icons / "items/item_assault.png", 692, 689, 44, 32);
                auto kkDet = core.vision_.Analyze(allyKk, db, false);

                check(!ownDet.inspecting_ally && !ownDet.inventory_ids.empty() &&
                          hwDet.inspecting_ally && hwDet.inventory_ids.empty() &&
                          kkDet.inspecting_ally && kkDet.inventory_ids.empty(),
                      "Match 4: 5-ab & 6-ab ally inspection blocks Hoodwink/Kunkka inventory without flagging own Windranger");
            }

            // 15. Match 4 audit: HUD-less grayscale dead-hero portrait (no hearts/gold) never leaks phantom hero_id;
            //     and orange fire glow behind empty hearts does not inflate 2 crimson hearts into 3 lives.
            {
                RgbaImage hudlessDead = blank();
                paste(hudlessDead, icons / "heroes/lina.png", 116, 5, 76, 43);
                for (int y = 5; y < 48; ++y)
                    for (int x = 116; x < 192; ++x) {
                        auto* p = &hudlessDead.bgra[4 * (y * hudlessDead.w + x)];
                        uint8_t g = (uint8_t)((p[0] + p[1] + p[2]) / 3);
                        p[0] = g; p[1] = g; p[2] = g;
                    }
                auto deadDet = core.vision_.Analyze(hudlessDead, db, false);
                check(deadDet.hero_id.empty() && deadDet.screen_type == "other",
                      "Match 4: HUD-less grayscale portrait without hearts or gold does not falsely match dead hero");

                RgbaImage fireLives = blank();
                paste(fireLives, icons / "heroes/windrunner.png", 116, 5, 76, 43);
                // 2 filled crimson hearts (~180 px, H~2, S~210, V~210) at x=124..144
                for (int y = 48; y < 57; ++y)
                    for (int x = 124; x < 144; ++x) {
                        auto* p = &fireLives.bgra[4 * (y * fireLives.w + x)];
                        p[0] = 35; p[1] = 42; p[2] = 210; p[3] = 255;
                    }
                // Warm orange fire bleed over empty slots 2 & 3 (H~11, S~110, V~170) at x=150..176
                for (int y = 48; y < 57; ++y)
                    for (int x = 150; x < 176; ++x) {
                        auto* p = &fireLives.bgra[4 * (y * fireLives.w + x)];
                        p[0] = 96; p[1] = 123; p[2] = 170; p[3] = 255;
                    }
                auto fireDet = core.vision_.Analyze(fireLives, db, false);
                check(fireDet.lives == 2, "Match 4: warm fire bleed over empty hearts does not inflate 2 lives to 3");
            }

            // 15. Axe match audit (2026-12-19): 8 regression checks
            {
                // (1) Solid crimson Dota 2 loading splash never matches phantom Lina / 6x Havoc Hammer / 4 lives
                RgbaImage splash = blank();
                for (size_t i = 0; i < splash.bgra.size(); i += 4) {
                    splash.bgra[i + 0] = 23;
                    splash.bgra[i + 1] = 32;
                    splash.bgra[i + 2] = 99;
                    splash.bgra[i + 3] = 255;
                }
                auto spDet = core.vision_.Analyze(splash, db, false);
                check(spDet.hero_id.empty() && spDet.inventory_ids.empty() && spDet.lives == -1 && spDet.screen_type == "other",
                      "Axe audit: solid crimson loading splash rejects phantom hero, inventory, and lives");

                // (2) NPC-click HUD (0 ability icons + green HP bar) marks inspecting_ally and clears inventory
                RgbaImage npc = blank();
                paste(npc, icons / "heroes/axe.png", 116, 5, 76, 43);
                paste(npc, icons / "items/item_power_treads.png", 692, 689, 44, 32);
                for (int y = 740; y < 758; ++y)
                    for (int x = 455; x < 650; ++x) {
                        auto* p = &npc.bgra[4 * (y * npc.w + x)];
                        p[0] = 45; p[1] = 170; p[2] = 40; p[3] = 255;
                    }
                auto npcDet = core.vision_.Analyze(npc, db, false);
                check(npcDet.inspecting_ally && npcDet.inventory_ids.empty(),
                      "Axe audit: 0-ability NPC HUD with green HP bar sets inspecting_ally and protects inventory");

                // (3) RunStateStore::NewMatch blocks high-gold same-hero false splits, allows genuine Round 1
                json prevRun = RunStateStore::DefaultState();
                prevRun["hero_id"] = "axe";
                prevRun["skill_levels"] = {4, 5, 5, 2};
                prevRun["gold"] = 6989;
                check(!RunStateStore::NewMatch(prevRun, "axe", {0, 0, 0, 0}, 0, 6989),
                      "Axe audit: NewMatch rejects same-hero reset at 6989g");
                check(!RunStateStore::NewMatch(prevRun, "axe", {0, 1, 1, 0}, 0, 2274),
                      "Axe audit: NewMatch rejects same-hero reset at 2274g");
                check(RunStateStore::NewMatch(prevRun, "axe", {0, 1, 0, 0}, 1, 100),
                      "Axe audit: NewMatch still triggers for genuine Round 1 at 100g");

                // (4) Shop footer gold gap truncation: wide 36px gap before trailing icon stops phantom '7'
                RgbaImage gapShop = blank();
                paste(gapShop, icons / "heroes/axe.png", 116, 5, 76, 43);
                // Re-use real 971-like footer glyphs from a tiny rendered atlas? Verify via synthetic 4-column shop fixture
                // with gold digits painted directly in footer box (x=412..540, y=628..664) using gold_digits.bin!
                {
                    std::vector<uint8_t> gbytes;
                    if (ReadFileBytes(icons.parent_path() / "gold_digits.bin", gbytes) && gbytes.size() >= 10 * 192 * sizeof(float)) {
                        const float* atlas = reinterpret_cast<const float*>(gbytes.data());
                        auto drawDigit = [&](int digit, int dx, int dy) {
                            for (int r = 0; r < 14; ++r)
                                for (int c = 0; c < 12; ++c) {
                                    float v = atlas[digit * 192 + (1 + r) * 12 + c];
                                    if (v > 0.0f) {
                                        int px = dx + c, py = dy + r;
                                        auto* p = &gapShop.bgra[4 * (py * gapShop.w + px)];
                                        p[0] = 60; p[1] = 195; p[2] = 240; p[3] = 255;
                                    }
                                }
                        };
                        // Proven 4-column shop_slot_1 layout with dark footer pill and gold reroll banner
                        for (int y = 66; y < 647; ++y)
                            for (int x = 17; x < 1144; ++x) {
                                auto* p = &gapShop.bgra[4 * (y * gapShop.w + x)];
                                p[0] = 51; p[1] = 34; p[2] = 44; p[3] = 255;
                            }
                        for (int y = 628; y < 664; ++y)
                            for (int x = 412; x < 540; ++x) {
                                auto* p = &gapShop.bgra[4 * (y * gapShop.w + x)];
                                p[0] = 28; p[1] = 20; p[2] = 24; p[3] = 255;
                            }
                        for (int y = 636; y < 658; ++y)
                            for (int x = 550; x < 640; ++x) {
                                auto* p = &gapShop.bgra[4 * (y * gapShop.w + x)];
                                p[0] = 25; p[1] = 195; p[2] = 240; p[3] = 255;
                            }
                        paste(gapShop, icons / "items/item_moon_shard.png", 113, 134, 56, 41);
                        paste(gapShop, icons / "items/item_power_treads.png", 334, 134, 56, 41);
                        paste(gapShop, icons / "items/item_yasha.png", 554, 134, 56, 41);
                        paste(gapShop, icons / "items/item_sange.png", 774, 134, 56, 41);
                        paste(gapShop, icons / "items/item_hyperstone.png", 51, 220, 44, 32);
                        paste(gapShop, icons / "items/item_robe.png", 271, 238, 44, 32);
                        // "971" at x=445, 459, 473 (tight gaps), then fake trailing "7" >35px away at x=520
                        drawDigit(9, 445, 639);
                        drawDigit(7, 459, 639);
                        drawDigit(1, 473, 639);
                        drawDigit(7, 520, 639);
                        auto gDet = core.vision_.Analyze(gapShop, db, false);
                        check(gDet.screen_type == "shop" && gDet.gold == 971,
                              "Axe audit: shop footer gold truncates trailing icon across 36px gap (971 not 9717)");
                    }
                }

                // (5) Owned souvenir at even canonical (1042, 740) with dark bezel is detected via 1px refinement
                RgbaImage souvEven = blank();
                paste(souvEven, icons / "heroes/axe.png", 116, 5, 76, 43);
                for (int y = 735; y < 775; ++y)
                    for (int x = 1037; x < 1077; ++x) {
                        auto* p = &souvEven.bgra[4 * (y * souvEven.w + x)];
                        p[0] = 16; p[1] = 16; p[2] = 16; p[3] = 255;
                    }
                paste(souvEven, icons / "souvenirs/item_dark_carnival_relic_healing_ward.png", 1042, 740, 30, 30);
                auto svDet = core.vision_.Analyze(souvEven, db, false);
                bool foundHw = std::find(svDet.owned_souvenir_ids.begin(), svDet.owned_souvenir_ids.end(),
                                         "item_dark_carnival_relic_healing_ward") != svDet.owned_souvenir_ids.end();
                check(foundHw, "Axe audit: Calming Mask souvenir at even (1042,740) detected with 1px refinement");

                // (6) 3x3 Augment Modal matches 42x31 real-sized Power Treads & Arcanist's Armor cleanly
                RgbaImage aug44 = blank();
                paste(aug44, icons / "heroes/axe.png", 116, 5, 76, 43);
                for (int y = 494; y < 522; ++y)
                    for (int x = 550; x < 1190; ++x) {
                        auto* p = &aug44.bgra[4 * (y * aug44.w + x)];
                        p[0] = 68; p[1] = 46; p[2] = 36; p[3] = 255;
                    }
                for (int y = 528; y < 658; ++y)
                    for (int x = 540; x < 1190; ++x) {
                        auto* p = &aug44.bgra[4 * (y * aug44.w + x)];
                        p[0] = 18; p[1] = 16; p[2] = 16; p[3] = 255;
                    }
                paste(aug44, icons / "items/item_power_treads.png", 547, 530, 42, 31);
                paste(aug44, icons / "items/item_dc_arcanists_armor.png", 770, 530, 42, 31);
                // 1 empty socket right of each icon
                for (int bx0 : {610, 833}) {
                    for (int y = 535; y < 556; ++y)
                        for (int x = bx0; x < bx0 + 18; ++x) {
                            auto* p = &aug44.bgra[4 * (y * aug44.w + x)];
                            bool rim = (y < 538 || y >= 553);
                            uint8_t v = rim ? 65 : 10;
                            p[0] = v; p[1] = v; p[2] = v; p[3] = 255;
                        }
                }
                auto a44Det = core.vision_.Analyze(aug44, db, false);
                bool hasTreads = false, hasArcanist = false;
                for (const auto& sl : a44Det.augment_slots) {
                    if (sl.item_id == "item_power_treads") hasTreads = true;
                    if (sl.item_id == "item_dc_arcanists_armor") hasArcanist = true;
                }
                check(a44Det.screen_type == "augment_choice" && hasTreads && hasArcanist,
                      "Axe audit: 3x3 augment modal matches 42x31 Power Treads and Arcanist's Armor");

                // (7) Dead-hero grayscale portrait with 2 desaturated crimson hearts (H~2, S~75, V~140) reads lives == 2
                RgbaImage deadLives = blank();
                paste(deadLives, icons / "heroes/axe.png", 116, 5, 76, 43);
                for (int y = 5; y < 48; ++y)
                    for (int x = 116; x < 192; ++x) {
                        auto* p = &deadLives.bgra[4 * (y * deadLives.w + x)];
                        uint8_t g = (uint8_t)((p[0] + p[1] + p[2]) / 3);
                        p[0] = g; p[1] = g; p[2] = g;
                    }
                for (int y = 48; y < 57; ++y)
                    for (int x = 124; x < 145; ++x) {
                        auto* p = &deadLives.bgra[4 * (y * deadLives.w + x)];
                        p[0] = 99; p[1] = 102; p[2] = 140; p[3] = 255;
                    }
                auto dlDet = core.vision_.Analyze(deadLives, db, false);
                check(dlDet.hero_id == "axe" && dlDet.lives == 2,
                      "Axe audit: dead hero with desaturated crimson hearts reads lives == 2");

                // (8) ReadSkillPips ignores dim hollow preview pip when golden '+' upgrade button is active
                RgbaImage prevPip = blank();
                paste(prevPip, icons / "heroes/axe.png", 116, 5, 76, 43);
                // Golden '+' button above Q (x=458..503) and W (x=505..551)
                for (int y = 664; y < 676; ++y) {
                    for (int x = 472; x < 488; ++x) {
                        auto* p = &prevPip.bgra[4 * (y * prevPip.w + x)];
                        p[0] = 40; p[1] = 180; p[2] = 220; p[3] = 255;
                    }
                    for (int x = 519; x < 535; ++x) {
                        auto* p = &prevPip.bgra[4 * (y * prevPip.w + x)];
                        p[0] = 40; p[1] = 180; p[2] = 220; p[3] = 255;
                    }
                }
                // Q: 1 dim hollow preview pip (R=116, G=110, B=90) -> should read 0
                for (int y = 732; y < 737; ++y)
                    for (int x = 461; x < 467; ++x) {
                        auto* p = &prevPip.bgra[4 * (y * prevPip.w + x)];
                        p[0] = 90; p[1] = 110; p[2] = 116; p[3] = 255;
                    }
                // W: 2 bright learned pips (R=170, G=160, B=110) + 1 dim hollow preview pip (R=120, G=112, B=95) -> should read 2
                for (int y = 732; y < 737; ++y) {
                    for (int x = 510; x < 516; ++x) {
                        auto* p = &prevPip.bgra[4 * (y * prevPip.w + x)];
                        p[0] = 110; p[1] = 160; p[2] = 170; p[3] = 255;
                    }
                    for (int x = 519; x < 525; ++x) {
                        auto* p = &prevPip.bgra[4 * (y * prevPip.w + x)];
                        p[0] = 110; p[1] = 160; p[2] = 170; p[3] = 255;
                    }
                    for (int x = 528; x < 535; ++x) {
                        auto* p = &prevPip.bgra[4 * (y * prevPip.w + x)];
                        p[0] = 95; p[1] = 112; p[2] = 120; p[3] = 255;
                    }
                }
                auto ppDet = core.vision_.Analyze(prevPip, db, false);
                check(ppDet.skill_levels.size() == 4 && ppDet.skill_levels[0] == 0 && ppDet.skill_levels[1] == 2,
                      "Axe audit: ReadSkillPips ignores hollow preview pip when '+' upgrade button is active");
            }

            // 18. Dark Seer N5 match audit regressions:
            {
                // (1) Non-square 88x64 souvenir icon (Frostburn Skull) center-cropped inside circular HUD bezel
                RgbaImage fsHud = blank();
                paste(fsHud, icons / "heroes/dark_seer.png", 116, 5, 76, 43);
                // Dark medallion bezel ring around (994, 739) 30x30
                for (int y = 735; y < 773; ++y)
                    for (int x = 990; x < 1028; ++x) {
                        auto* p = &fsHud.bgra[4 * (y * fsHud.w + x)];
                        p[0] = 20; p[1] = 20; p[2] = 20; p[3] = 255;
                    }
                RgbaImage rawSkull;
                check(DecodeImageFile(icons / "souvenirs/item_dark_carnival_relic_frostbite_skull.png", rawSkull, false),
                      "Dark Seer audit: decode 88x64 frostbite_skull.png");
                // Center-crop 88x64 -> 64x64 (exact Valve stretch-to-cover-preserve-aspect) and paste into 30x30 circle
                int side = std::min(rawSkull.w, rawSkull.h);
                int sx0 = (rawSkull.w - side) / 2, sy0 = (rawSkull.h - side) / 2;
                RgbaImage sqSkull; sqSkull.w = side; sqSkull.h = side; sqSkull.bgra.resize((size_t)side * side * 4);
                for (int y = 0; y < side; ++y)
                    memcpy(sqSkull.bgra.data() + (size_t)y * side * 4,
                           rawSkull.bgra.data() + ((size_t)(sy0 + y) * rawSkull.w + sx0) * 4, (size_t)side * 4);
                RgbaImage sk30 = ResizeBgra(sqSkull, 30, 30);
                for (int y = 0; y < 30; ++y)
                    for (int x = 0; x < 30; ++x) {
                        float dx = (float)x - 14.5f, dy = (float)y - 14.5f;
                        if (dx * dx + dy * dy <= 13.5f * 13.5f) {
                            memcpy(&fsHud.bgra[4 * ((739 + y) * fsHud.w + (994 + x))], &sk30.bgra[4 * (y * 30 + x)], 4);
                        }
                    }
                auto fsDet = core.vision_.Analyze(fsHud, db, false);
                bool gotSkull = std::find(fsDet.owned_souvenir_ids.begin(), fsDet.owned_souvenir_ids.end(),
                                          "item_dark_carnival_relic_frostbite_skull") != fsDet.owned_souvenir_ids.end();
                check(gotSkull, "Dark Seer audit: center-cropped 88x64 Frostburn Skull detected in HUD souvenirs");

                // (2) Toggleable INT item states (Treads of Ermacor INT & Vambrace INT) detected in HUD & 3x3 Augment modal
                RgbaImage stHud = blank();
                paste(stHud, icons / "heroes/dark_seer.png", 116, 5, 76, 43);
                paste(stHud, icons / "item_states/item_treads_of_ermacor__int.png", 692, 689, 44, 32);
                paste(stHud, icons / "item_states/item_dc_vambrace__int.png", 740, 689, 44, 32);
                auto stDet = core.vision_.Analyze(stHud, db, false);
                std::set<std::string> stInv(stDet.inventory_ids.begin(), stDet.inventory_ids.end());
                check(stInv.contains("item_treads_of_ermacor") && stInv.contains("item_dc_vambrace"),
                      "Dark Seer audit: toggled INT Treads of Ermacor and Vambrace detected in HUD inventory");

                // (3) Dead hero does not read 1-pip respawn-relocate Q over real skill levels
                RgbaImage deadQ = blank();
                paste(deadQ, icons / "heroes/dark_seer.png", 116, 5, 76, 43);
                for (int y = 5; y < 48; ++y)
                    for (int x = 116; x < 192; ++x) {
                        auto* p = &deadQ.bgra[4 * (y * deadQ.w + x)];
                        uint8_t g = (uint8_t)((p[0] + p[1] + p[2]) / 3);
                        p[0] = g; p[1] = g; p[2] = g;
                    }
                for (int y = 732; y < 737; ++y)
                    for (int x = 461; x < 467; ++x) {
                        auto* p = &deadQ.bgra[4 * (y * deadQ.w + x)];
                        p[0] = 60; p[1] = 200; p[2] = 240; p[3] = 255;
                    }
                auto dqDet = core.vision_.Analyze(deadQ, db, false);
                check(dqDet.hero_id == "dark_seer" && dqDet.skill_levels.empty(),
                      "Dark Seer audit: dead hero skips ReadSkillPips so Q respawn-relocate never corrupts skill levels");

                // (4) Cursed component augment with top-left red Eldritch eye still identifies Ion Shell
                RgbaImage curShop = scrollShop;
                paste(curShop, icons / "heroes/dark_seer.png", 116, 5, 76, 43);
                paste(curShop, icons / "items/item_soul_booster.png", 223, 134, 56, 41);
                paste(curShop, icons / "items/item_energy_booster.png", 162, 215, 44, 32);
                // Common green augment band (y=260..295) + red curse band (y=298..322) under Energy Booster
                for (int y = 260; y < 296; ++y)
                    for (int x = 162; x < 345; ++x) {
                        auto* p = &curShop.bgra[4 * (y * curShop.w + x)];
                        p[0] = 35; p[1] = 115; p[2] = 42; p[3] = 255;
                    }
                for (int y = 298; y < 322; ++y)
                    for (int x = 162; x < 345; ++x) {
                        auto* p = &curShop.bgra[4 * (y * curShop.w + x)];
                        p[0] = 35; p[1] = 28; p[2] = 165; p[3] = 255;
                    }
                paste(curShop, icons / "abilities/dark_seer_ion_shell.png", 162 + 156 - 12, 215 + 57 - 12, 24, 24);
                // Paint Valve's top-left red/black Eldritch curse eye over the top-left quadrant of the 24x24 icon
                for (int y = 0; y < 12; ++y)
                    for (int x = 0; x < 12; ++x) {
                        float dx = (float)x - 3.5f, dy = (float)y - 3.5f;
                        if (dx * dx + dy * dy <= 8.5f * 8.5f) {
                            auto* p = &curShop.bgra[4 * ((215 + 57 - 12 + y) * curShop.w + (162 + 156 - 12 + x))];
                            bool pupil = (dx * dx + dy * dy <= 4.0f * 4.0f);
                            p[0] = 18; p[1] = 16; p[2] = pupil ? 225 : 24; p[3] = 255;
                        }
                    }
                auto csDet = core.vision_.Analyze(curShop, db, false);
                std::string gotAugTgt;
                bool gotCurse = false;
                for (const auto& col : csDet.shop_columns)
                    for (const auto& cp : col.components)
                        if (cp.item_id == "item_energy_booster") { gotAugTgt = cp.augment_target_id; gotCurse = cp.has_curse; }
                check(csDet.screen_type == "shop" && gotCurse && gotAugTgt == "dark_seer_ion_shell",
                      "Dark Seer audit: cursed augment with top-left red Eldritch eye still identifies dark_seer_ion_shell");

                // (5) Shop pin advisor never emits UNPIN for ready-to-combine pinned columns, boot upgrades, or needed target components
                {
                    LocalDetection pinDet;
                    pinDet.screen_type = "shop";
                    pinDet.hero_id = "dark_seer";
                    pinDet.gold = 403;
                    pinDet.inventory_ids = {"item_travel_boots", "item_fluffy_hat", "item_mantle"};

                    auto mkComp = [](std::string iid, int x, int y, bool dim, int price) {
                        DetectedShopComponent c;
                        c.item_id = std::move(iid);
                        c.score = 0.95f;
                        c.x = x;
                        c.y = y;
                        c.owned_dimmed = dim;
                        c.observed_price = price;
                        return c;
                    };
                    DetectedShopColumn cFairy;
                    cFairy.col_index = 0;
                    cFairy.target_id = "item_dc_fairy_trinket";
                    cFairy.is_pinned = true;
                    cFairy.components = {
                        mkComp("item_fluffy_hat", 100, 215, true, -1),
                        mkComp("item_mantle", 100, 265, true, -1),
                    };
                    DetectedShopColumn cBootUp;
                    cBootUp.col_index = 1;
                    cBootUp.target_id = "item_travel_boots_2";
                    cBootUp.is_pinned = true;
                    cBootUp.components = {
                        mkComp("item_travel_boots", 320, 215, true, -1),
                    };
                    DetectedShopColumn cAether;
                    cAether.col_index = 2;
                    cAether.target_id = "item_aether_lens";
                    cAether.is_pinned = true;
                    cAether.components = {
                        mkComp("item_energy_booster", 540, 215, false, 1050),
                    };
                    pinDet.shop_columns = {cFairy, cBootUp, cAether};

                    json pAdv = BuildLocalAdvice(pinDet, db, RunStateStore::DefaultState(), "pin_ds", "test", 1280, 788, false, Lang::Ru);
                    bool anyUnpin = false;
                    for (const auto& pa : pAdv.value("pin_advice", json::array()))
                        if (pa.value("action", "") == "UNPIN") anyUnpin = true;
                    check(!anyUnpin, "Dark Seer audit: pinned ready-to-combine, boot upgrade, and needed-component columns never emit UNPIN");
                }

                // 18. Troll Warlord match audit regressions (2026-12-20):
                // (1) Valve Panorama .DualAbility 50/50 split icon (Whirling Axes Ranged|Melee) + tall cursed Rare scroll (y=208..266)
                {
                    RgbaImage dualShop = scrollShop;
                    paste(dualShop, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    paste(dualShop, icons / "items/item_satanic.png", 223, 134, 56, 41);
                    paste(dualShop, icons / "items/item_reaver.png", 162, 215, 44, 32);
                    // Common green augment band under Reaver
                    for (int y = 260; y < 310; ++y)
                        for (int x = 162; x < 345; ++x) {
                            auto* p = &dualShop.bgra[4 * (y * dualShop.w + x)];
                            p[0] = 35; p[1] = 115; p[2] = 42; p[3] = 255;
                        }
                    // Paint Valve's exact .DualAbility 50/50 split (left=ranged[24..58], right=melee[9..42] of 69x69 -> 24x24)
                    RgbaImage rRaw, mRaw;
                    check(DecodeImageFile(icons / "abilities/troll_warlord_whirling_axes_ranged.png", rRaw, false) &&
                          DecodeImageFile(icons / "abilities/troll_warlord_whirling_axes_melee.png", mRaw, false),
                          "Troll audit: decode Whirling Axes ranged/melee icons");
                    RgbaImage r69 = ResizeBgra(rRaw, 69, 69), m69 = ResizeBgra(mRaw, 69, 69);
                    RgbaImage dual69; dual69.w = 69; dual69.h = 69; dual69.bgra.resize(69 * 69 * 4, 255);
                    for (int r = 0; r < 69; ++r) {
                        memcpy(&dual69.bgra[4 * (r * 69)], &r69.bgra[4 * (r * 69 + 24)], 35 * 4);
                        memcpy(&dual69.bgra[4 * (r * 69 + 35)], &m69.bgra[4 * (r * 69 + 9)], 34 * 4);
                    }
                    RgbaImage dual24 = ResizeBgra(dual69, 24, 24);
                    for (int r = 0; r < 24; ++r)
                        for (int c = 0; c < 24; ++c)
                            memcpy(&dualShop.bgra[4 * ((215 + 57 - 12 + r) * dualShop.w + (162 + 156 - 12 + c))],
                                   &dual24.bgra[4 * (r * 24 + c)], 4);

                    // Clear scroll area and draw a tall 7-line cursed Rare Whirling Axes scroll (rare band y=210..226, curse y=230..252)
                    for (int y = 116; y < 272; ++y)
                        for (int x = 823; x < 980; ++x) {
                            auto* p = &dualShop.bgra[4 * (y * dualShop.w + x)];
                            p[0] = 44; p[1] = 30; p[2] = 38; p[3] = 255;
                        }
                    for (int y = 210; y < 227; ++y)
                        for (int x = 828; x < 962; ++x) {
                            auto* p = &dualShop.bgra[4 * (y * dualShop.w + x)];
                            p[0] = 150; p[1] = 34; p[2] = 135; p[3] = 255;
                        }
                    for (int y = 232; y < 252; ++y)
                        for (int x = 828; x < 962; ++x) {
                            auto* p = &dualShop.bgra[4 * (y * dualShop.w + x)];
                            p[0] = 32; p[1] = 26; p[2] = 160; p[3] = 255;
                        }
                    for (int r = 0; r < 24; ++r)
                        for (int c = 0; c < 24; ++c)
                            memcpy(&dualShop.bgra[4 * ((135 - 12 + r) * dualShop.w + (984 - 12 + c))],
                                   &dual24.bgra[4 * (r * 24 + c)], 4);
                    // Paint top-left red Eldritch curse eye over the scroll's dual icon
                    for (int y = 0; y < 12; ++y)
                        for (int x = 0; x < 12; ++x) {
                            float dx = (float)x - 3.5f, dy = (float)y - 3.5f;
                            if (dx * dx + dy * dy <= 8.5f * 8.5f) {
                                auto* p = &dualShop.bgra[4 * ((135 - 12 + y) * dualShop.w + (984 - 12 + x))];
                                p[0] = 18; p[1] = 16; p[2] = (dx * dx + dy * dy <= 4.0f * 4.0f) ? 225 : 24; p[3] = 255;
                            }
                        }

                    auto dDet = core.vision_.Analyze(dualShop, db, false);
                    std::string compTgt;
                    for (const auto& col : dDet.shop_columns)
                        for (const auto& cp : col.components)
                            if (cp.item_id == "item_reaver") compTgt = cp.augment_target_id;
                    check(dDet.screen_type == "shop" &&
                          compTgt == "troll_warlord_whirling_axes_ranged" &&
                          dDet.shop_augment.tier == "rare" && dDet.shop_augment.has_curse &&
                          dDet.shop_augment.target_id == "troll_warlord_whirling_axes_ranged",
                          "Troll audit: .DualAbility split icon and tall cursed Rare scroll identify Whirling Axes");
                }

                // (2) Unaffordable red price OCR via Luma Y + ShopPriceMeta distinguishes plain red price vs green ▼ / red ▲
                {
                    RgbaImage pImg;
                    pImg.w = 120; pImg.h = 30;
                    pImg.bgra.assign(120 * 30 * 4, 255);
                    for (int i = 0; i < 120 * 30; ++i) {
                        pImg.bgra[4 * i + 0] = 42; pImg.bgra[4 * i + 1] = 34; pImg.bgra[4 * i + 2] = 44;
                    }
                    // Render canonical 19x11 gold coin at (68, 8) and blurred-red 4-digit "2 800" left of it
                    static constexpr char kCoin[19 * 11 + 1] =
                        "1111111001111111111"
                        "0111111112344320111"
                        "0245665336888873101"
                        "1588888667899885101"
                        "1588888777777663101"
                        "0246888877644441111"
                        "0014788888521210111"
                        "1003677766310001111"
                        "1012334333200001111"
                        "0001333232110111111"
                        "0000111111000111111";
                    static constexpr char kDigs[3][64] = {
                        "000100002686202697961497379359405955840585474057327647620466630", // 0
                        "011221114787411467972022389300027820114861113772103786421477663", // 2
                        "012320014887313884972388387226989412576841374157237636620366520", // 8
                    };
                    for (int r = 0; r < 11; ++r)
                        for (int c = 0; c < 19; ++c) {
                            int v = kCoin[r * 19 + c] - '0';
                            if (v <= 1) continue;
                            auto* p = &pImg.bgra[4 * ((8 + r) * pImg.w + (68 + c))];
                            p[0] = (uint8_t)(28 + v * 4); p[1] = (uint8_t)(30 + v * 21); p[2] = (uint8_t)(36 + v * 23);
                        }
                    auto drawRedGlyph = [&](int gx, int gy, const char* pat) {
                        for (int r = 0; r < 9; ++r)
                            for (int c = 0; c < 7; ++c) {
                                int v = pat[r * 7 + c] - '0';
                                auto* p = &pImg.bgra[4 * ((gy + r) * pImg.w + (gx + c))];
                                // Simulate 4:2:0 Cr smear in R while preserving crisp Luma in G/B
                                p[0] = (uint8_t)(34 + v * 6);
                                p[1] = (uint8_t)(28 + v * 6);
                                p[2] = (uint8_t)std::min(220, 44 + v * 17 + (r >= 2 && r <= 6 && c >= 2 && c <= 5 ? 38 : 0));
                            }
                    };
                    drawRedGlyph(36, 9, kDigs[1]); // 2
                    drawRedGlyph(45, 9, kDigs[2]); // 8
                    drawRedGlyph(52, 9, kDigs[0]); // 0
                    drawRedGlyph(59, 9, kDigs[0]); // 0
                    ShopPriceMeta pmPlain;
                    int pPlain = ReadShopPrice(pImg, 0, 0, 120, 30, &pmPlain);
                    check(pPlain == 2800 && !pmPlain.has_markup_arrow && !pmPlain.has_discount_arrow,
                          "Troll audit: plain unaffordable red '2 800' reads 2800 without false price_markup");
                    // Add a green ▼ arrow immediately left of '2' -> has_discount_arrow=true, has_markup_arrow=false
                    for (int r = 0; r < 5; ++r)
                        for (int c = r; c < 7 - r; ++c) {
                            auto* p = &pImg.bgra[4 * ((10 + r) * pImg.w + (26 + c))];
                            p[0] = 55; p[1] = 195; p[2] = 65;
                        }
                    ShopPriceMeta pmDisc;
                    int pDisc = ReadShopPrice(pImg, 0, 0, 120, 30, &pmDisc);
                    check(pDisc == 2800 && pmDisc.has_discount_arrow && !pmDisc.has_markup_arrow,
                          "Troll audit: unaffordable discounted '▼ 2 800' sets has_discount_arrow and not markup");
                }

                // (3) Dead hero with heavily desaturated hearts (S~45, V~125) reads exact lives == 2
                {
                    RgbaImage dl2 = blank();
                    paste(dl2, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    for (int y = 5; y < 48; ++y)
                        for (int x = 116; x < 192; ++x) {
                            auto* p = &dl2.bgra[4 * (y * dl2.w + x)];
                            uint8_t g = (uint8_t)((p[0] + p[1] + p[2]) / 3);
                            p[0] = g; p[1] = g; p[2] = g;
                        }
                    for (int hx : {124, 138})
                        for (int y = 49; y < 56; ++y)
                            for (int x = hx; x < hx + 11; ++x) {
                                auto* p = &dl2.bgra[4 * (y * dl2.w + x)];
                                p[0] = 102; p[1] = 103; p[2] = 128; p[3] = 255; // H~1, S~51, V=128
                            }
                    auto dl2Det = core.vision_.Analyze(dl2, db, false);
                    check(dl2Det.hero_id == "troll_warlord" && dl2Det.lives == 2,
                          "Troll audit: dead hero with heavily desaturated hearts (S~51) still reads lives == 2");
                }

                // (4) Single-card evt_leave (Smuggler item-picker modal covering Card 1) stays gameplay
                {
                    RgbaImage smug = blank();
                    paste(smug, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    // Only 1 green card on the right (x=700..884, y=240..512) with evt_leave door icon
                    for (int y = 240; y < 512; ++y)
                        for (int x = 700; x < 884; ++x) {
                            auto* p = &smug.bgra[4 * (y * smug.w + x)];
                            p[0] = 42; p[1] = 74; p[2] = 24; p[3] = 255;
                        }
                    paste(smug, icons / "events/evt_leave.png", 792 - 20, 265, 40, 40);
                    auto smDet = core.vision_.Analyze(smug, db, false);
                    check(smDet.screen_type == "gameplay" && smDet.event_cards.empty(),
                          "Troll audit: single-card evt_leave (Smuggler item picker) does not trigger event_choice");
                }

                // (5) Pinned intermediate items building into hero's pool_antiques/pool_items never emit UNPIN
                {
                    LocalDetection twPin;
                    twPin.screen_type = "shop";
                    twPin.hero_id = "troll_warlord";
                    twPin.gold = 3385;
                    twPin.inventory_ids = {"item_sange", "item_wraith_band", "item_ristuls_devotion", "item_power_treads", "item_broadsword"};

                    DetectedShopColumn cQuiv;
                    cQuiv.col_index = 0;
                    cQuiv.target_id = "item_dc_enchanted_quiver"; // builds_into -> item_dc_ballista (in pool_antiques!)
                    cQuiv.is_pinned = true;
                    // Intentionally empty components (simulating hover-tooltip occlusion like m2_seg2_0175!)
                    DetectedShopColumn cEcho;
                    cEcho.col_index = 1;
                    cEcho.target_id = "item_echo_sabre"; // builds_into -> item_harpoon (in pool_items!)
                    cEcho.is_pinned = true;
                    DetectedShopComponent broad;
                    broad.item_id = "item_broadsword"; broad.owned_dimmed = true; broad.score = 0.95f;
                    DetectedShopComponent ogre;
                    ogre.item_id = "item_ogre_axe"; ogre.observed_price = 1030; ogre.score = 0.95f;
                    cEcho.components = {broad, ogre};
                    twPin.shop_columns = {cQuiv, cEcho};

                    json twAdv = BuildLocalAdvice(twPin, db, RunStateStore::DefaultState(), "pin_tw", "test", 1280, 788, false, Lang::Ru);
                    bool anyUnpin = false;
                    for (const auto& pa : twAdv.value("pin_advice", json::array()))
                        if (pa.value("action", "") == "UNPIN") anyUnpin = true;
                    check(!anyUnpin, "Troll audit: pinned pool-upgrade intermediates (Enchanted Quiver, Echo Sabre) never emit UNPIN");
                }
                // === Troll Match 3 audit regression checks ===
                {
                    // (1) Phantom HUD souvenir without opaque dark bezel rejected; Admiral's Cutlass with white CD digit recovered
                    auto svImg = blank();
                    paste(svImg, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    // Bright green/gray arena floor patch (V=58..75) around (949, 737) with a souvenir icon — no opaque dark bezel
                    for (int yy = 720; yy < 782; ++yy)
                        for (int xx = 925; xx < 995; ++xx) {
                            auto* p = &svImg.bgra[4 * (yy * svImg.w + xx)];
                            p[0] = 58; p[1] = 66; p[2] = 54; p[3] = 255;
                        }
                    paste(svImg, icons / "souvenirs/item_dark_carnival_relic_scattering_prism.png", 949, 737, 30, 30);
                    // Real Admiral's Cutlass medallion at (1027, 741) on opaque dark bezel (V=14) with white cooldown digit '5' in center
                    for (int yy = 724; yy < 778; ++yy)
                        for (int xx = 1010; xx < 1064; ++xx) {
                            auto* p = &svImg.bgra[4 * (yy * svImg.w + xx)];
                            p[0] = 14; p[1] = 14; p[2] = 14; p[3] = 255;
                        }
                    paste(svImg, icons / "souvenirs/item_dark_carnival_relic_admirals_cutlass.png", 1027, 741, 30, 30);
                    // Dim interior slightly and stamp bright white center cooldown digit '5' (radius <= 6)
                    for (int yy = 741; yy < 771; ++yy)
                        for (int xx = 1027; xx < 1057; ++xx) {
                            auto* p = &svImg.bgra[4 * (yy * svImg.w + xx)];
                            p[0] = (uint8_t)(p[0] * 60 / 100);
                            p[1] = (uint8_t)(p[1] * 60 / 100);
                            p[2] = (uint8_t)(p[2] * 60 / 100);
                        }
                    for (int yy = 751; yy <= 761; ++yy)
                        for (int xx = 1039; xx <= 1044; ++xx) {
                            bool stroke = (yy == 751 || yy == 756 || yy == 761) || (yy < 756 && xx == 1039) || (yy > 756 && xx == 1044);
                            if (stroke) {
                                auto* p = &svImg.bgra[4 * (yy * svImg.w + xx)];
                                p[0] = 235; p[1] = 235; p[2] = 235; p[3] = 255;
                            }
                        }
                    auto svDet = core.vision_.Analyze(svImg, db);
                    bool hasCutlass = std::find(svDet.owned_souvenir_ids.begin(), svDet.owned_souvenir_ids.end(),
                                                "item_dark_carnival_relic_admirals_cutlass") != svDet.owned_souvenir_ids.end();
                    bool hasPhantom = std::find(svDet.owned_souvenir_ids.begin(), svDet.owned_souvenir_ids.end(),
                                                "item_dark_carnival_relic_scattering_prism") != svDet.owned_souvenir_ids.end();
                    check(hasCutlass && !hasPhantom, "Troll M3 audit: Admiral's Cutlass on CD recovered & arena-floor phantom souvenir rejected");

                    // (2) Bright owned shop component (Talisman of Evasion) with green OWNED text marked owned_dimmed=true
                    auto owImg = blank();
                    for (int yy = 145; yy < 380; ++yy)
                        for (int xx = 65; xx < 107; ++xx) {
                            auto* p = &owImg.bgra[4 * (yy * owImg.w + xx)];
                            p[0] = 10; p[1] = 165; p[2] = 230;
                        }
                    paste(owImg, icons / "items/item_slippers_of_the_abyss.png", 223, 134, 56, 41);
                    paste(owImg, icons / "items/item_power_treads.png", 444, 134, 56, 41);
                    paste(owImg, icons / "items/item_talisman_of_evasion.png", 161, 220, 44, 32);
                    paste(owImg, icons / "items/item_robe.png", 382, 238, 44, 32);
                    // Green "ЕСТЬ У ВАС" / "OWNED" text band right of Talisman of Evasion (no gold coin!)
                    for (int yy = 237; yy < 247; ++yy)
                        for (int xx = 212; xx < 285; xx += 2) {
                            auto* p = &owImg.bgra[4 * (yy * owImg.w + xx)];
                            p[0] = 85; p[1] = 195; p[2] = 75; p[3] = 255;
                        }
                    auto owDet = core.vision_.Analyze(owImg, db);
                    bool talismanOwned = false;
                    for (const auto& col : owDet.shop_columns)
                        for (const auto& comp : col.components)
                            if (comp.item_id == "item_talisman_of_evasion" && comp.owned_dimmed) talismanOwned = true;
                    check(talismanOwned, "Troll M3 audit: bright owned Talisman of Evasion with green OWNED label marked owned_dimmed");

                    // (3) Dark-teal hover tooltip (#10171C) covering Specials gutter suppresses phantom LTO
                    auto ttShop = shop4;
                    for (int yy = 230; yy < 340; ++yy)
                        for (int xx = 905; xx < 1125; ++xx) {
                            auto* p = &ttShop.bgra[4 * (yy * ttShop.w + xx)];
                            p[0] = 36; p[1] = 29; p[2] = 18; p[3] = 255;  // Dark teal tooltip body (B > G > R+2)
                        }
                    paste(ttShop, icons / "souvenirs/item_dark_carnival_relic_frenzied_whistle.png", 942, 265, 30, 30);
                    auto ttDet = core.vision_.Analyze(ttShop, db);
                    bool hasPhantomLto = std::any_of(ttDet.limited_offers.begin(), ttDet.limited_offers.end(),
                        [](const LimitedOffer& o) { return o.id == "item_dark_carnival_relic_frenzied_whistle"; });
                    check(!hasPhantomLto, "Troll M3 audit: dark-teal hover tooltip over Specials column suppresses phantom LTO");

                    // (4) Inspecting a dead teammate (desaturated Axe skills) triggers inspecting_ally and skips their inventory
                    auto deadAlly = blank();
                    paste(deadAlly, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    paste(deadAlly, icons / "heroes/axe.png", 190, 5, 56, 32);
                    const char* axeSkills[4] = {"axe_berserkers_call_dc", "axe_battle_hunger_dc", "axe_counter_helix_dc", "axe_culling_blade_dc"};
                    const int axX[4] = {460, 508, 556, 604};
                    for (int si = 0; si < 4; ++si) {
                        paste(deadAlly, icons / "abilities" / (std::string(axeSkills[si]) + ".png"), axX[si], 691, 38, 38);
                        // Desaturate and dim like a dead hero HUD
                        for (int yy = 691; yy < 729; ++yy)
                            for (int xx = axX[si]; xx < axX[si] + 38; ++xx) {
                                auto* p = &deadAlly.bgra[4 * (yy * deadAlly.w + xx)];
                                uint8_t g = (uint8_t)((0.11f * p[0] + 0.59f * p[1] + 0.30f * p[2]) * 0.72f);
                                p[0] = g; p[1] = g; p[2] = g;
                            }
                    }
                    paste(deadAlly, icons / "items/item_shivas_guard.png", 692, 689, 44, 32);
                    auto daDet = core.vision_.Analyze(deadAlly, db);
                    check(daDet.inspecting_ally && daDet.inventory_ids.empty(),
                          "Troll M3 audit: inspecting dead desaturated ally sets inspecting_ally and ignores ally items");

                    // (5) Cooldown-ready diagonal white glare on item_dc_ballista recovers Ballista instead of Quelling Blade
                    auto glareImg = blank();
                    paste(glareImg, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    paste(glareImg, icons / "items/item_ristuls_devotion.png", 692, 689, 44, 32);
                    paste(glareImg, icons / "items/item_dc_ballista.png", 692 + 48, 689, 44, 32);
                    paste(glareImg, icons / "items/item_ultimate_scepter.png", 692 + 96, 689, 44, 32);
                    // Stamp bright white diagonal cooldown-ready glare band across slot 1 (Ballista)
                    for (int r = 0; r < 32; ++r)
                        for (int c = 0; c < 44; ++c) {
                            int diag = c - r;
                            if (diag >= 4 && diag <= 15) {
                                auto* p = &glareImg.bgra[4 * ((689 + r) * glareImg.w + (692 + 48 + c))];
                                p[0] = 248; p[1] = 248; p[2] = 248; p[3] = 255;
                            }
                        }
                    auto glDet = core.vision_.Analyze(glareImg, db);
                    bool hasBallista = std::find(glDet.inventory_ids.begin(), glDet.inventory_ids.end(), "item_dc_ballista") != glDet.inventory_ids.end();
                    check(hasBallista, "Troll M3 audit: diagonal white cooldown-ready glare on Ballista still resolves item_dc_ballista");

                    // (6) Combat forest + tooltip dark bands with far-right noise at x=1013 stays gameplay (not event_choice)
                    auto fpEv = blank();
                    paste(fpEv, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    for (int yy = 350; yy < 512; ++yy)
                        for (int xx = 620; xx < 765; ++xx) {
                            auto* p = &fpEv.bgra[4 * (yy * fpEv.w + xx)];
                            p[0] = 52; p[1] = 95; p[2] = 48; p[3] = 255;
                        }
                    // Faint out-of-bounds green patch at x=980..1095 (outside [410..990])
                    for (int yy = 330; yy < 512; ++yy)
                        for (int xx = 995; xx < 1105; ++xx) {
                            auto* p = &fpEv.bgra[4 * (yy * fpEv.w + xx)];
                            p[0] = 52; p[1] = 95; p[2] = 48; p[3] = 255;
                        }
                    auto fpDet = core.vision_.Analyze(fpEv, db);
                    check(fpDet.screen_type == "gameplay" && fpDet.event_cards.empty(),
                          "Troll M3 audit: combat forest + tooltip dark bands never trigger false event_choice");
                }
                // === Troll Match 4 audit regression checks ===
                {
                    // (1) Tall 8-line cursed scroll (y=160..292) captures curse + pushes LTO scan down to y=442 (Assault Cuirass)
                    auto tallShop = shop4;
                    paste(tallShop, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    // Clear original LTOs in shop4
                    for (int yy = 230; yy < 480; ++yy)
                        for (int xx = 925; xx < 1140; ++xx) {
                            auto* p = &tallShop.bgra[4 * (yy * tallShop.w + xx)];
                            p[0] = 51; p[1] = 34; p[2] = 44; p[3] = 255;
                        }
                    // 8-line uncommon scroll body (y=160..270) + curse band (y=274..292) in Specials (sdx=110 -> x=933..1072)
                    for (int yy = 160; yy <= 270; ++yy)
                        for (int xx = 938; xx < 1070; ++xx) {
                            auto* p = &tallShop.bgra[4 * (yy * tallShop.w + xx)];
                            p[0] = 155; p[1] = 105; p[2] = 35; p[3] = 255;  // Uncommon blue
                        }
                    for (int yy = 274; yy <= 292; ++yy)
                        for (int xx = 938; xx < 1070; ++xx) {
                            auto* p = &tallShop.bgra[4 * (yy * tallShop.w + xx)];
                            p[0] = 32; p[1] = 26; p[2] = 155; p[3] = 255;  // Eldritch red curse
                        }
                    paste(tallShop, icons / "abilities/troll_warlord_battle_trance.png", 1094 - 12, 135 - 12, 24, 24);
                    // Push LTO #1 to y=368 and LTO #2 to y=442 (past old y=412 cutoff!)
                    paste(tallShop, icons / "items/item_cyclone.png", 940, 368, 35, 25);
                    paste(tallShop, icons / "items/item_assault.png", 940, 442, 35, 25);
                    auto tallDet = core.vision_.Analyze(tallShop, db);
                    bool hasLto2 = std::any_of(tallDet.limited_offers.begin(), tallDet.limited_offers.end(),
                        [](const LimitedOffer& o) { return o.id == "item_assault"; });
                    check(tallDet.shop_augment.tier == "uncommon" && tallDet.shop_augment.has_curse && hasLto2,
                          "Troll M4 audit: tall 8-line cursed scroll detects curse and dynamically captures pushed-down LTO #2 (y=442)");

                    // (2) Darker emerald discount arrow ▼ (g=96, r=65, b=62) left of 4-digit price with struck-through old price left of it
                    RgbaImage dImg;
                    dImg.w = 130; dImg.h = 30;
                    dImg.bgra.assign(130 * 30 * 4, 255);
                    for (int i = 0; i < 130 * 30; ++i) {
                        dImg.bgra[4 * i + 0] = 42; dImg.bgra[4 * i + 1] = 34; dImg.bgra[4 * i + 2] = 44;
                    }
                    static constexpr char kCoin4[19 * 11 + 1] =
                        "1111111001111111111"
                        "0111111112344320111"
                        "0245665336888873101"
                        "1588888667899885101"
                        "1588888777777663101"
                        "0246888877644441111"
                        "0014788888521210111"
                        "1003677766310001111"
                        "1012334333200001111"
                        "0001333232110111111"
                        "0000111111000111111";
                    static constexpr char kDig1386[4][64] = {
                        "000111001256300158940013794000038400003740000363000037300002530", // 1
                        "001221002687410256983011279400258620137851001157301226730246751", // 3
                        "012320014887313884972388387226989412576841374157237636620366520", // 8
                        "000132000157301158400149842026987522674473265017414644730245531", // 6
                    };
                    for (int r = 0; r < 11; ++r)
                        for (int c = 0; c < 19; ++c) {
                            int v = kCoin4[r * 19 + c] - '0';
                            if (v <= 1) continue;
                            auto* p = &dImg.bgra[4 * ((8 + r) * dImg.w + (78 + c))];
                            p[0] = (uint8_t)(28 + v * 4); p[1] = (uint8_t)(30 + v * 21); p[2] = (uint8_t)(36 + v * 23);
                        }
                    auto drawGoldGlyph = [&](int gx, int gy, const char* pat) {
                        for (int r = 0; r < 9; ++r)
                            for (int c = 0; c < 7; ++c) {
                                int v = pat[r * 7 + c] - '0';
                                auto* p = &dImg.bgra[4 * ((gy + r) * dImg.w + (gx + c))];
                                p[0] = (uint8_t)(32 + v * 5);
                                p[1] = (uint8_t)(34 + v * 19);
                                p[2] = (uint8_t)(42 + v * 21);
                            }
                    };
                    drawGoldGlyph(46, 9, kDig1386[0]); // 1
                    drawGoldGlyph(55, 9, kDig1386[1]); // 3
                    drawGoldGlyph(62, 9, kDig1386[2]); // 8
                    drawGoldGlyph(69, 9, kDig1386[3]); // 6
                    // Struck-through old price ink immediately left of ▼ (triggers 5-digit guard if ▼ is missed!)
                    for (int r = 10; r <= 14; ++r)
                        for (int c = 36; c <= 39; ++c) {
                            auto* p = &dImg.bgra[4 * (r * dImg.w + c)];
                            p[0] = 135; p[1] = 135; p[2] = 140;
                        }
                    // Darker emerald green ▼ discount arrow at x=39..45, y=10..15 (g=96, r=65, b=62 -> missed old g>110!)
                    for (int r = 0; r < 5; ++r)
                        for (int c = r; c < 7 - r; ++c) {
                            auto* p = &dImg.bgra[4 * ((10 + r) * dImg.w + (39 + c))];
                            p[0] = 62; p[1] = 96; p[2] = 65;
                        }
                    ShopPriceMeta emMeta;
                    int emPrice = ReadShopPrice(dImg, 0, 0, 130, 30, &emMeta);
                    check(emPrice == 1386 && emMeta.has_discount_arrow,
                          "Troll M4 audit: darker emerald ▼ arrow left of 1 386 prevents 5-digit truncation");

                    // (3) Narrow 65px yellow chat text below plain component does not trigger phantom legendary augment
                    auto chatShop = shop4;
                    // Draw 6 rows x 65px gold chat text below column 0 item_blade_of_alacrity (x=52, y=220 -> below at y=280..285)
                    for (int yy = 280; yy < 286; ++yy)
                        for (int xx = 60; xx < 125; ++xx) {
                            auto* p = &chatShop.bgra[4 * (yy * chatShop.w + xx)];
                            p[0] = 25; p[1] = 190; p[2] = 235; p[3] = 255;
                        }
                    auto chatDet = core.vision_.Analyze(chatShop, db);
                    bool anyPhantomLeg = false;
                    for (const auto& col : chatDet.shop_columns)
                        for (const auto& comp : col.components)
                            if (comp.augment_tier == "legendary") anyPhantomLeg = true;
                    check(!anyPhantomLeg, "Troll M4 audit: narrow gold chat text below plain shop card never triggers phantom legendary augment");

                    // (4) Thin anti-aliased cooldown digit '7' (V=165) on Phase Boots unlocks dynamic CD match
                    auto pbImg = blank();
                    paste(pbImg, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    paste(pbImg, icons / "items/item_lifesteal.png", 692, 689, 44, 32);
                    paste(pbImg, icons / "items/item_phase_boots.png", 692, 689 + 35, 44, 32);
                    // Dim slot 4 like cooldown pie sweep + draw thin anti-aliased '7' at V=165 (below old V>=175!)
                    for (int r = 0; r < 32; ++r)
                        for (int c = 0; c < 44; ++c) {
                            auto* p = &pbImg.bgra[4 * ((689 + 35 + r) * pbImg.w + (692 + c))];
                            p[0] = (uint8_t)(p[0] * 58 / 100);
                            p[1] = (uint8_t)(p[1] * 58 / 100);
                            p[2] = (uint8_t)(p[2] * 58 / 100);
                        }
                    for (int r = 12; r <= 20; ++r) {
                        int c = (r == 12) ? 19 : (24 - (r - 12) / 2);
                        for (int cc = (r == 12 ? 19 : c); cc <= (r == 12 ? 25 : c); ++cc) {
                            auto* p = &pbImg.bgra[4 * ((689 + 35 + r) * pbImg.w + (692 + cc))];
                            p[0] = 165; p[1] = 165; p[2] = 165;
                        }
                    }
                    auto pbDet = core.vision_.Analyze(pbImg, db);
                    bool hasPb = std::find(pbDet.inventory_ids.begin(), pbDet.inventory_ids.end(), "item_phase_boots") != pbDet.inventory_ids.end();
                    check(hasPb, "Troll M4 audit: thin anti-aliased cooldown digit '7' (V=165) on Phase Boots recovers item_phase_boots");

                    // (5) 4-line cursed RARE scroll with faint 65px purple header tint + 40px dark text body + solid РЕДКАЯ & curse banners + gold bottom border
                    auto rareShop = shop4;
                    paste(rareShop, icons / "heroes/troll_warlord.png", 116, 5, 76, 43);
                    for (int yy = 116; yy < 320; ++yy)
                        for (int xx = 933; xx < 1100; ++xx) {
                            auto* p = &rareShop.bgra[4 * (yy * rareShop.w + xx)];
                            p[0] = 44; p[1] = 30; p[2] = 42; p[3] = 255;
                        }
                    // Faint 65px purple header gradient (y=117..146) followed by 40px dark text body (y=147..185)
                    for (int yy = 117; yy <= 146; ++yy)
                        for (int xx = 938; xx < 1003; ++xx) {
                            auto* p = &rareShop.bgra[4 * (yy * rareShop.w + xx)];
                            p[0] = 145; p[1] = 45; p[2] = 145; p[3] = 255;
                        }
                    // Solid 130px РЕДКАЯ banner (y=186..203) + ЖУТКАЯ curse banner (y=205..223) + 2px gold bottom border (y=248..249)
                    for (int yy = 186; yy <= 203; ++yy)
                        for (int xx = 938; xx < 1068; ++xx) {
                            auto* p = &rareShop.bgra[4 * (yy * rareShop.w + xx)];
                            p[0] = 165; p[1] = 42; p[2] = 165; p[3] = 255;
                        }
                    for (int yy = 205; yy <= 223; ++yy)
                        for (int xx = 938; xx < 1068; ++xx) {
                            auto* p = &rareShop.bgra[4 * (yy * rareShop.w + xx)];
                            p[0] = 32; p[1] = 26; p[2] = 155; p[3] = 255;
                        }
                    for (int yy = 248; yy <= 249; ++yy)
                        for (int xx = 938; xx < 1072; ++xx) {
                            auto* p = &rareShop.bgra[4 * (yy * rareShop.w + xx)];
                            p[0] = 38; p[1] = 128; p[2] = 185; p[3] = 255;
                        }
                    // Draw price 1386 + coin inside the price strip (y=231, x=976..1079 -> digits at x=1016..1045, coin at x=1048)
                    for (int r = 0; r < 11; ++r)
                        for (int c = 0; c < 19; ++c) {
                            int v = kCoin4[r * 19 + c] - '0';
                            if (v <= 1) continue;
                            auto* p = &rareShop.bgra[4 * ((230 + r) * rareShop.w + (1048 + c))];
                            p[0] = (uint8_t)(28 + v * 4); p[1] = (uint8_t)(30 + v * 21); p[2] = (uint8_t)(36 + v * 23);
                        }
                    auto drawShopGoldGlyph = [&](int gx, int gy, const char* pat) {
                        for (int r = 0; r < 9; ++r)
                            for (int c = 0; c < 7; ++c) {
                                int v = pat[r * 7 + c] - '0';
                                auto* p = &rareShop.bgra[4 * ((gy + r) * rareShop.w + (gx + c))];
                                p[0] = (uint8_t)(32 + v * 5);
                                p[1] = (uint8_t)(34 + v * 19);
                                p[2] = (uint8_t)(42 + v * 21);
                            }
                    };
                    drawShopGoldGlyph(1016, 231, kDig1386[0]);
                    drawShopGoldGlyph(1025, 231, kDig1386[1]);
                    drawShopGoldGlyph(1032, 231, kDig1386[2]);
                    drawShopGoldGlyph(1039, 231, kDig1386[3]);
                    auto rareDet = core.vision_.Analyze(rareShop, db);
                    check(rareDet.shop_augment.tier == "rare" && rareDet.shop_augment.has_curse && rareDet.shop_augment.price == 1386,
                          "Troll M4 audit: multi-line cursed RARE scroll scans past dark text to read curse and price (1386)");
                }
            }
        }

        // 19. Normal Dota 2 (5v5) detector, isolation & Net Worth tracker checks
        {
            check(db.DotaItems().size() >= 180 && db.FindDotaItem("item_tango") != nullptr &&
                      db.FindDotaItem("item_tango")->unit_cost == 30 &&
                      db.FindDotaItem("item_urn_of_shadows")->cost == 875 &&
                      db.SnapDotaRecipeCost(368) == 370,
                  "dota5v5: VPK item catalog loaded with exact live prices and recipe snapping");

            // Build a 1720x720 (21:9) synthetic Normal Dota 5v5 frame with Valve's 10 player top-bar colors,
            // dark clock center, TP scroll circle, gold "775", and 3 inventory items (Sobi Mask + Boots + Urn).
            RgbaImage d5;
            d5.w = 1720;
            d5.h = 720;
            d5.bgra.assign((size_t)d5.w * d5.h * 4, 0);
            for (size_t i = 0; i < d5.bgra.size(); i += 4) { d5.bgra[i + 0] = 24; d5.bgra[i + 1] = 28; d5.bgra[i + 2] = 26; d5.bgra[i + 3] = 255; }
            const float pp = (float)d5.h / 788.0f;
            const float cx = d5.w * 0.5f;
            static constexpr float kSlotDx[10] = {-283.0f, -237.0f, -192.0f, -146.0f, -101.0f, 99.0f, 146.0f, 190.0f, 236.0f, 281.0f};
            static constexpr uint8_t kSlotBgr[10][3] = {
                {255, 117, 51}, {191, 255, 102}, {191, 0, 191}, {11, 240, 243}, {0, 107, 255},
                {194, 134, 254}, {71, 180, 161}, {247, 217, 101}, {33, 131, 0}, {0, 105, 164},
            };
            for (int i = 0; i < 10; i++) {
                int x0 = (int)std::lround(cx + (kSlotDx[i] - 18.0f) * pp);
                int x1 = (int)std::lround(cx + (kSlotDx[i] + 18.0f) * pp);
                int y1 = std::max(3, (int)std::lround(4.0f * pp));
                for (int y = 0; y < y1; y++)
                    for (int x = x0; x < x1; x++) {
                        auto* p = &d5.bgra[((size_t)y * d5.w + x) * 4];
                        p[0] = kSlotBgr[i][0]; p[1] = kSlotBgr[i][1]; p[2] = kSlotBgr[i][2]; p[3] = 255;
                    }
            }
            // Paste 3 items into 4-ability canonical inventory slots (x=692, 740, 788; y=689) + bright TP circle
            constexpr float kCxCanon = 1280.0f * ((0.50f - 0.19f) / 0.68f);
            const float canonL = cx - kCxCanon * pp;
            auto pasteRaw = [&](const fs::path& fp, float cxCan, float cyCan, float cwCan, float chCan) {
                RgbaImage icon;
                if (!DecodeImageFile(fp, icon, false)) return;
                int rx = (int)std::lround(canonL + cxCan * pp);
                int ry = (int)std::lround(cyCan * pp);
                int rw = std::max(4, (int)std::lround(cwCan * pp));
                int rh = std::max(4, (int)std::lround(chCan * pp));
                RgbaImage rz = ResizeBgra(icon, rw, rh);
                for (int y = 0; y < rh; y++)
                    for (int x = 0; x < rw; x++) {
                        int tx = rx + x, ty = ry + y;
                        if (tx < 0 || ty < 0 || tx >= d5.w || ty >= d5.h) continue;
                        memcpy(&d5.bgra[((size_t)ty * d5.w + tx) * 4], &rz.bgra[((size_t)y * rw + x) * 4], 4);
                    }
            };
            pasteRaw(icons / "items/item_sobi_mask.png", 692, 689, 44, 32);
            pasteRaw(icons / "items/item_boots.png", 740, 689, 44, 32);
            pasteRaw(icons / "items/item_urn_of_shadows.png", 788, 689, 44, 32);
            // Warm parchment TP scroll circle at (692+150..182, 746..778)
            pasteRaw(icons / "dota_items/item_tpscroll.png", 844, 748, 30, 28);
            // Draw gold "775" at right-anchored normal Dota gold box (canonical x=1068..1120, y=759..773)
            std::vector<uint8_t> gbytes;
            if (ReadFileBytes(icons.parent_path() / "gold_digits.bin", gbytes) && gbytes.size() >= 10 * 192 * sizeof(float)) {
                const float* atlas = reinterpret_cast<const float*>(gbytes.data());
                const int digs[3] = {7, 7, 5};
                for (int di = 0; di < 3; di++) {
                    for (int r = 0; r < 14; r++) {
                        for (int c = 0; c < 10; c++) {
                            float v = atlas[digs[di] * 192 + (1 + r) * 12 + (1 + c)];
                            if (v <= 0.0f) continue;
                            int rx = (int)std::lround((float)d5.w + (-202.0f + di * 12.0f + c) * pp);
                            int ry = (int)std::lround((float)d5.h + (-29.0f + r) * pp);
                            if (rx >= 0 && ry >= 0 && rx < d5.w && ry < d5.h) {
                                auto* p = &d5.bgra[((size_t)ry * d5.w + rx) * 4];
                                p[0] = 40; p[1] = 195; p[2] = 240; p[3] = 255;
                            }
                        }
                    }
                }
            }
            auto d5Det = core.vision_.Analyze(d5, db, false);
            if (!(d5Det.screen_type == "dota5v5" && d5Det.dota5v5.active && d5Det.hero_id.empty() && !d5Det.hero_pick_detected &&
                  d5Det.dota5v5.visible_inv_value == 1550 && d5Det.dota5v5.gold == 775 && d5Det.dota5v5.visible_net_worth == 2325)) {
                std::cout << "dota5v5 diag: scr=" << d5Det.screen_type << " active=" << d5Det.dota5v5.active
                          << " hero=" << d5Det.hero_id << " hpick=" << d5Det.hero_pick_detected
                          << " gold=" << d5Det.dota5v5.gold << " inv=" << d5Det.dota5v5.visible_inv_value
                          << " nw=" << d5Det.dota5v5.visible_net_worth << "\n";
            }
            check(d5Det.screen_type == "dota5v5" && d5Det.dota5v5.active && d5Det.hero_id.empty() && !d5Det.hero_pick_detected &&
                      d5Det.dota5v5.visible_inv_value == 1550 && d5Det.dota5v5.gold == 775 && d5Det.dota5v5.visible_net_worth == 2325,
                  "dota5v5: detects normal 5v5 HUD, blocks Dark Carnival hero/pick, reads 775g + 1550 items = 2325 NW");

            // Stateful tracker: stash->courier transfer, recipe snapping, courier delivery reconciliation, death gold loss
            Dota5v5NetWorthTracker tr;
            Dota5v5Detection f1;
            f1.active = true; f1.gold = 378; f1.visible_inv_value = 505;
            auto s1 = tr.Update(f1, db, 10.0);
            check(s1.net_worth == 883, "dota5v5 tracker: baseline gold + inv = 883");

            // Buy Urn recipe (370g) into Stash (gold drops 378 -> 9 with 1g passive tick)
            Dota5v5Detection f2 = f1;
            f2.gold = 9; f2.stash_visible = true;
            f2.stash = {{"item_recipe", 0, 1, 0, 0, 0.9f}};
            auto s2 = tr.Update(f2, db, 11.0);
            check(s2.recipe_value == 370 && s2.net_worth == 884,
                  "dota5v5 tracker: snaps stash recipe purchase to exact 370g (NW=884)");

            // Recipe moves from Stash onto Courier
            Dota5v5Detection f3 = f1;
            f3.gold = 38; f3.stash_visible = false; f3.courier_has_items = true;
            auto s3 = tr.Update(f3, db, 12.0);
            check(s3.courier_value == 370 && s3.net_worth == 913,
                  "dota5v5 tracker: carries stash recipe value onto courier in transit (NW=913)");

            // Courier delivers and combines into Urn of Shadows (875g)
            Dota5v5Detection f4;
            f4.active = true; f4.gold = 50; f4.visible_inv_value = 875; f4.courier_has_items = false;
            auto s4 = tr.Update(f4, db, 13.0);
            check(s4.courier_value == 0 && s4.recipe_value == 0 && s4.net_worth == 925,
                  "dota5v5 tracker: reconciles courier delivery cleanly with zero drift (NW=925)");

            // Hero dies and loses 52 unreliable gold -> must NOT be counted as purchase!
            Dota5v5Detection f5 = f4;
            f5.gold = 0; f5.hero_dead = true;
            auto s5 = tr.Update(f5, db, 14.0);
            check(s5.courier_value == 0 && s5.stash_value == 0 && s5.net_worth == 875,
                  "dota5v5 tracker: ignores death gold loss (NW drops cleanly to 875)");

            // Backpack -> Inventory 6s grayscale CD transfer preserves exact item cost!
            Dota5v5Detection f6;
            f6.active = true; f6.gold = 185; f6.visible_inv_value = 500; f6.visible_backpack_value = 875;
            f6.inventory = {{"item_boots", 1, 1, 500, 500, 0.9f}};
            f6.backpack = {{"item_urn_of_shadows", 1, 1, 875, 875, 0.77f}};
            auto s6 = tr.Update(f6, db, 15.0);
            Dota5v5Detection f7;
            f7.active = true; f7.gold = 197; f7.visible_inv_value = 500;
            f7.inventory = {{"item_boots", 1, 1, 500, 500, 0.9f}};
            f7.inv_slot_occupied_cd[2] = true;  // Urn just returned from Backpack into slot 2 on 6s grayscale CD!
            auto s7 = tr.Update(f7, db, 16.0);
            check(s6.net_worth == 1560 && s7.inv_value == 1375 && s7.net_worth == 1572,
                  "dota5v5 tracker: carries item from Backpack into 6s grayscale CD inventory slot (NW=1572)");

            auto ov5 = BuildDota5v5Overlay(s4, db, Lang::Ru);
            check(ov5.active && ov5.screen_type == "dota5v5" && !ov5.badges.empty() &&
                      ov5.badges[0].label.find("925") != std::string::npos,
                  "dota5v5: BuildDota5v5Overlay renders compact Net Worth badge");
        }

        {
            std::vector<uint8_t> grayBgra(4 * 4 * 4, 128);
            std::vector<uint8_t> nv12(4 * 4 * 3 / 2, 0);
            ConvertBgraToNv12(grayBgra.data(), 4 * 4, 4, 4, nv12.data());
            bool neutralOk = true;
            for (int i = 0; i < 16; i++) if (nv12[i] < 120 || nv12[i] > 132) neutralOk = false;
            for (int i = 16; i < 24; i++) if (nv12[i] != 128) neutralOk = false;
            check(neutralOk, "dev recorder BT.709 BGRA->NV12 preserves exact neutral gray");
        }
        {
            auto mp4Path = RecordingsDir() / "test_dev_rec.mp4";
            std::error_code ec;
            fs::remove(mp4Path, ec);
            Mp4Writer mw;
            bool hw = false;
            std::string err;
            bool opened = mw.Open(mp4Path, 1280, 720, 60, ComputeRecordBitrate(1280, 720, 60), hw, err);
            check(opened, ("dev recorder Mp4Writer opens (" + (hw ? std::string("HW") : std::string("SW")) + ")").c_str());
            std::vector<uint8_t> frameBgra((size_t)1280 * 720 * 4, 0);
            std::vector<uint8_t> frameNv12((size_t)1280 * 720 * 3 / 2, 0);
            constexpr int64_t kDur = 10000000 / 60;
            for (int f = 0; f < 60; f++) {
                // Dark swamp background with a moving bright golden box
                for (size_t p = 0; p < frameBgra.size(); p += 4) {
                    frameBgra[p + 0] = 18;
                    frameBgra[p + 1] = 28;
                    frameBgra[p + 2] = 16;
                    frameBgra[p + 3] = 255;
                }
                int bx = 100 + f * 12;
                int by = 260;
                for (int yy = by; yy < by + 64; yy++) {
                    for (int xx = bx; xx < bx + 64; xx++) {
                        size_t off = ((size_t)yy * 1280 + xx) * 4;
                        frameBgra[off + 0] = 74;
                        frameBgra[off + 1] = 165;
                        frameBgra[off + 2] = 212;
                    }
                }
                ConvertBgraToNv12(frameBgra.data(), 1280 * 4, 1280, 720, frameNv12.data());
                if (!mw.WriteNv12Frame(frameNv12.data(), 1280, 720, (int64_t)f * kDur, kDur))
                    throw std::runtime_error("WriteNv12Frame failed at frame " + std::to_string(f));
            }
            check(mw.Finalize(), "dev recorder Mp4Writer finalizes cleanly");
            std::vector<uint8_t> mp4Bytes;
            check(ReadFileBytes(mp4Path, mp4Bytes) && mp4Bytes.size() > 1024, "dev recorder produces non-empty MP4");
            std::string rawView((const char*)mp4Bytes.data(), mp4Bytes.size());
            check(rawView.find("ftyp") != std::string::npos && rawView.find("moov") != std::string::npos,
                  "dev recorder MP4 contains valid ftyp and moov atoms");
            fs::remove(mp4Path, ec);
        }
    }
};
}
int main(int argc, char** argv) {
    try {
        if (argc < 2 || !fs::exists(ExeDir() / L".review-fixture")) throw std::runtime_error("Run tests/review_checks.py with an isolated fixture");
        SetEnvironmentVariableW(L"LOCALAPPDATA", fs::absolute(argv[1]).c_str());
        std::cout << std::unitbuf;
        AppCoreTest::run(argc > 2 ? fs::path(argv[2]) : fs::path{});
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
