#include "advisor.h"
#include "http_body.h"
#include "shop_price.h"
#include "capture.h"
#include "http_server.h"
#include "hud_access.h"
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
        paste(lives4, icons / "heroes/legion_commander.png", 119, 6, 68, 38);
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
