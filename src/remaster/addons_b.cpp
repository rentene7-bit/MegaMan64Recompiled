#include "remaster_addons.hpp"
#include "addon_feedback.hpp"
#include "addons.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace remaster::addons {
namespace {

struct State {
    ToolHooks tools;
    bool story = false;
    int zenny = 0;
    int zenny_pending = 0;
    int area = 0;
    int entrance = 0;
    int deep_floor = 0;
    bool lab = false;
    bool trophy = false;
    int reputation = 0;

    int spar_index = -1;
    int spar_hp = 0;
    bool spar_prize[5] = {};

    int contract = -1;
    int contract_progress = 0;
    bool contract_done[6] = {};

    bool servbot[24] = {};
    int servbot_paid = 0;

    int rebuild = 0;

    bool paint_open[4] = {true, false, false, false};
    Rgb paint[4] = {};

    bool photo[6] = {};
    int range_best[8] = {};
    bool journal[8] = {};
    bool disc_found[6] = {};
    bool disc_played = false;

    bool sunken = false;
    bool water_gear = false;
    bool collapse = false;
    double collapse_left = 0;
    int collapse_prize = 0;
    bool collapse_banked = false;

    int flutter_parts[4] = {};
    int flutter_count = 0;

    int shards_sold_day = -1;
    int shards_sold = 0;

    int (*track_count)(int) = nullptr;
    bool (*play)(int, int) = nullptr;
    bool saw_deep = false;
    int sonar_marks = 0;
    int mimic_id = -1;
    bool mimic_pull = false;
    int mimic_x = 0;
    int mimic_y = 0;
    int mimic_z = 0;
    int mimic_slot = -1;
    bool mimic_defeated = false;
    bool mirror_dirty = false;
    int mirror_hold = 0;
    bool custodian_here = false;
    bool custodian_actor_set = false;
    bool casting = false;
    double cast_time = 0;
    int cast_serial = 1;
    bool fish_done = false;
    bool fish_paid = false;
    bool rival_paid = false;
    int room_serial = 0;
    int tint_r = 0;
    int tint_g = 0;
    int tint_b = 0;
    uint32_t mimic_header = 0;
    bool mimic_raised = false;
    uint32_t custodian_header = 0;
    bool custodian_raised = false;
    int custodian_actor = 0;
    int custodian_floor = -1;
    struct SeenBuff {
        int slot = -1;
        int actor = 0;
        uint32_t header = 0;
    };
    SeenBuff buffs[4] = {};
    int buff_count = 0;
    bool mirror_on = false;
    int elite_hp = 0;
    int elite_max = 36;
    int elite_kind = 0;
    bool elite_front = true;
    bool elite_done = false;
    bool titan_alive = false;
    bool titan_fought = false;
    int titan_hp = 0;
    bool custodian_done = false;
    int tagged = 0;
    int role = 0;
    bool rival_on = false;
    bool rival_won = false;
    double rival_time = 0;
    int rival_area = -1;
    bool delivery_on = false;
    double delivery_time = 0;
    bool epilogue_shown = false;
    bool disc_replay = false;
    int paint_spin = 0;
    SpawnRequest spawns[8] = {};
    int spawn_count = 0;
    std::filesystem::path folder;
    double save_wait = 0;
    bool loaded = false;
};

State g;
bool g_disk_held = false;
bool g_external_edit = false;

int clamp_byte(int value) {
    return std::clamp(value, 0, 255);
}

const char* kMachines[] = {
    "Gesellschaft drill",
    "Gesellschaft bomber",
    "Gesellschaft tank",
    "Gesellschaft bird",
    "Gesellschaft flagship"
};
const int kMachineHp[] = {40, 55, 70, 48, 90};
const int kMachinePart[] = {41, 42, 43, 44, 45};

struct ContractDef {
    const char* title;
    int goal;
    int payout;
};
const ContractDef kContracts[] = {
    {"Cull the burrowers on the west shelf", 4, 800},
    {"Bring back a sealed relay from the gate", 1, 1200},
    {"Walk the surveyor to the lift", 1, 1500},
    {"Cull the shielded pair in the mirror hall", 2, 1800},
    {"Recover the guild stamp from the collapse", 1, 2000},
    {"Escort the lamp tender across the span", 1, 2200}
};

struct ServbotDef {
    int area;
    const char* hint;
};
const ServbotDef kServbots[] = {
    {0x1A, "Behind the gate crane, under a loose plate."},
    {0x1A, "In the ticket booth, asleep on the ledger."},
    {0x1B, "Under Roll's console, hugging a cable."},
    {0x1B, "In the corridor locker with the spare bulbs."},
    {0x00, "On the tower's first landing, behind the rod."},
    {0x00, "Wedged in the tutorial door track."},
    {0x13, "At the market stall that sells nothing."},
    {0x13, "On the bakery roof, counting birds."},
    {0x1D, "By the sub-gate dock piling."},
    {0x1D, "Inside the empty cargo pod."},
    {0x12, "In the old city's dry fountain."},
    {0x12, "On the boarded hotel sign."},
    {0x07, "At the lake spillway, fishing with a stick."},
    {0x07, "Under the pier where the paint cans are."},
    {0x1A, "In the guild notice box, reading the notices."},
    {0x1B, "Folded in the wardrobe with the spare scarves."},
    {0x00, "On the chest that is not a chest."},
    {0x13, "Behind the courier bench."},
    {0x1B, "In the Flutter's tool drawer."},
    {0x12, "On the rebuild scaffold, holding a nail."},
    {0x07, "In the reed bed, only the antenna showing."},
    {0x1A, "Under the sparring yard tarp."},
    {0x00, "At the top of the last tower stair."},
    {0x12, "In the paint shop's color cabinet."}
};

struct StageDef {
    const char* name;
    int zenny;
    int supplies;
    const char* shop;
};
const StageDef kStages[] = {
    {"Clear the rubble", 2000, 2, "Scrap counter"},
    {"Restore the well", 5000, 3, "Water office"},
    {"Raise the first roof", 9000, 4, "Parts stall"},
    {"Light the street", 14000, 5, "Lampwright"},
    {"Open the guild hall", 20000, 6, "Digger's desk"}
};

const char* kJournals[] = {
    "Day 3. The gate eats compasses. I marked the walls with chalk instead.",
    "Day 6. The servbots copy our routes. Leave them a light and they stay.",
    "Day 9. Zenny in the left chest, a tool in the right. Always.",
    "Day 12. Water in the lower gallery does not recede. Bring a coat that floats.",
    "Day 15. When the ceiling ticks, you have already stayed too long.",
    "Day 18. The mirror halls move the same stones into new arguments.",
    "Day 21. The pirates drill on the yard after dark. They bow if you bow.",
    "Day 24. The city comes back one roof at a time, if anyone pays for the nails."
};

const char* kDiscs[] = {
    "Yard whistle",
    "Sub-gate hum",
    "Market brass",
    "Ruin drip",
    "Flutter night",
    "Closing bell"
};

const char* kJunk[] = {
    "a bent survey pin",
    "a cracked gauge glass",
    "a salt-stained coil",
    "a guild token with no number",
    "a speaker cone full of sand"
};

} // namespace

void reset() {
    const bool held = g_disk_held;
    g = State{};
    g_disk_held = held;
    g_external_edit = false;
    addon_feedback_reset();
}

void set_tool_hooks(ToolHooks hooks) { g.tools = hooks; }
ToolHooks tool_hooks() { return g.tools; }
void note_built_tools(bool sonar, bool grapple, bool coolant, bool fusion) {
    if (sonar) g.tools.sonar = true;
    if (grapple) g.tools.grapple = true;
    if (coolant) g.tools.coolant = true;
    if (fusion) g.tools.fusion = true;
}
void note_neighbor(const NeighborView& view) {
    /* 0xC01 and 0xC02 are raised when junk is found, not when a tool is built.
     * Sonar and grapple stay on B's own host state (set_tool_hooks). */
    if (view.coolant) g.tools.coolant = true;
    if (view.fusion) g.tools.fusion = true;
    if (view.deep_gate) g.saw_deep = true;
}
NeighborView neighbor() {
    NeighborView view;
    view.grapple = g.tools.grapple;
    view.sonar = g.tools.sonar;
    view.coolant = g.tools.coolant;
    view.fusion = g.tools.fusion;
    view.deep_gate = g.saw_deep;
    view.sonar_marks = g.sonar_marks;
    return view;
}

void note_story_complete(bool done) { g.story = done; }
bool story_complete() { return g.story; }
void note_zenny(int amount) { g.zenny = std::max(0, amount); }
int zenny() { return g.zenny; }
int settle_zenny(int game_zenny) {
    const int pending = g.zenny_pending;
    g.zenny_pending = 0;
    /* 0x801BC406 is the confirmed zenny halfword (GameShark, a 100% continue
     * read 10240). 0x801BC404 was not confirmed as the high half of the same
     * word, so the total stays in that halfword. */
    const int settled = std::clamp(std::max(0, game_zenny) + pending, 0, 65535);
    g.zenny = settled;
    return settled;
}
bool spend_zenny(int amount) {
    if (amount < 0 || g.zenny < amount) return false;
    g.zenny -= amount;
    g.zenny_pending -= amount;
    return true;
}
void grant_zenny(int amount) {
    if (amount > 0) {
        g.zenny += amount;
        g.zenny_pending += amount;
    }
}
void note_area(int area_id, int entrance) {
    g.area = area_id;
    g.entrance = entrance;
}
int area() { return g.area; }
void note_deep_gate_floor(int floor) { g.deep_floor = std::max(0, floor); }
int deep_gate_floor() { return g.deep_floor; }
bool lab_ready() { return g.lab; }

bool sparring_available() { return g.story; }
int sparring_machine_count() { return 5; }
const char* sparring_machine_name(int index) {
    if (index < 0 || index >= 5) return "";
    return kMachines[index];
}
bool start_sparring(int index) {
    if (!g.story || index < 0 || index >= 5 || g.spar_index >= 0) return false;
    g.spar_index = index;
    g.spar_hp = kMachineHp[index];
    return true;
}
int sparring_hp() { return g.spar_hp; }
int strike_sparring(int damage) {
    if (g.spar_index < 0 || damage <= 0) return g.spar_hp;
    g.spar_hp = std::max(0, g.spar_hp - damage);
    if (g.spar_hp == 0) {
        g.spar_prize[g.spar_index] = true;
        g.reputation += 1;
        g.spar_index = -1;
    }
    return g.spar_hp;
}
bool sparring_prize_claimed(int index) {
    return index >= 0 && index < 5 && g.spar_prize[index];
}
int sparring_prize_part(int index) {
    if (!sparring_prize_claimed(index)) return 0;
    return kMachinePart[index];
}

int contract_count() { return 6; }
const char* contract_title(int index) {
    if (index < 0 || index >= 6) return "";
    return kContracts[index].title;
}
int contract_payout(int index) {
    if (index < 0 || index >= 6) return 0;
    return kContracts[index].payout;
}
bool guild_board(int area, int room) {
    /* Entrance 0 is the tower. Entrance 2 is the chest room and entrance 3
     * is the start-wall door; those are the opening ruin, not the board. */
    return area == 0x00 && room == 0;
}

void note_external_edit() {
    g_disk_held = true;
    g_external_edit = true;
    addon_hold_config_save();
}

bool disk_save_held() {
    return g_disk_held;
}

void release_disk_save() {
    g_disk_held = false;
}

bool accept_contract(int index) {
    if (index < 0 || index >= 6 || g.contract >= 0) return false;
    g.contract = index;
    g.contract_progress = 0;
    return true;
}
int active_contract() { return g.contract; }
bool report_contract_progress(int amount) {
    if (g.contract < 0 || amount <= 0) return false;
    g.contract_progress += amount;
    return g.contract_progress >= kContracts[g.contract].goal;
}
bool turn_in_contract() {
    if (g.contract < 0) return false;
    if (g.contract_progress < kContracts[g.contract].goal) return false;
    grant_zenny(kContracts[g.contract].payout);
    g.contract_done[g.contract] = true;
    g.reputation += 1;
    g.contract = -1;
    g.contract_progress = 0;
    return true;
}

int servbot_count() { return 24; }
const char* servbot_hint(int index) {
    if (index < 0 || index >= 24) return "";
    return kServbots[index].hint;
}
int servbot_area(int index) {
    if (index < 0 || index >= 24) return -1;
    return kServbots[index].area;
}
bool find_servbot(int index) {
    if (index < 0 || index >= 24 || g.servbot[index]) return false;
    g.servbot[index] = true;
    const int tiers[] = {6, 12, 18, 24};
    const int pays[] = {500, 1000, 2000, 4000};
    const int found = servbots_returned();
    for (int i = 0; i < 4; i++) {
        if (found >= tiers[i] && g.servbot_paid < tiers[i]) {
            grant_zenny(pays[i]);
            g.servbot_paid = tiers[i];
            g.reputation += 1;
        }
    }
    return true;
}
int servbots_returned() {
    return static_cast<int>(std::count(std::begin(g.servbot), std::end(g.servbot), true));
}
int servbot_reward_zenny() {
    int pay = 0;
    if (g.servbot_paid >= 6) pay += 500;
    if (g.servbot_paid >= 12) pay += 1000;
    if (g.servbot_paid >= 18) pay += 2000;
    if (g.servbot_paid >= 24) pay += 4000;
    return pay;
}

int rebuild_stage_count() { return 5; }
int rebuild_stage() { return g.rebuild; }
const char* rebuild_stage_name(int stage) {
    if (stage < 0 || stage >= 5) return "";
    return kStages[stage].name;
}
int rebuild_cost(int stage) {
    if (stage < 0 || stage >= 5) return 0;
    return kStages[stage].zenny;
}
const char* rebuild_shop(int stage) {
    if (stage < 0 || stage > g.rebuild || stage >= 5) return "";
    if (stage == g.rebuild) return "";
    return kStages[stage].shop;
}
bool fund_rebuild(int supplies) {
    if (g.rebuild >= 5) return false;
    const StageDef& stage = kStages[g.rebuild];
    if (supplies < stage.supplies) return false;
    if (!spend_zenny(stage.zenny)) return false;
    g.rebuild++;
    g.reputation += 2;
    if (g.rebuild >= 5) unlock_paint_slot(3);
    return true;
}
bool request_rebuild() {
    if (g.area != 0x12 || g.rebuild >= 5) return false;
    return fund_rebuild(kStages[g.rebuild].supplies);
}

bool paint_slot_unlocked(int slot) {
    return slot >= 0 && slot < 4 && g.paint_open[slot];
}
void unlock_paint_slot(int slot) {
    if (slot >= 0 && slot < 4) g.paint_open[slot] = true;
}
bool set_paint(int slot, Rgb color) {
    if (!paint_slot_unlocked(slot)) return false;
    g.paint[slot] = Rgb{clamp_byte(color.r), clamp_byte(color.g), clamp_byte(color.b)};
    return true;
}
Rgb paint(int slot) {
    if (slot < 0 || slot >= 4) return {};
    return g.paint[slot];
}

int photo_job_count() { return 6; }
bool complete_photo(int job, int area_id, bool photo_mode) {
    if (!photo_mode || job < 0 || job >= 6 || g.photo[job]) return false;
    const int wanted[] = {0x1A, 0x1B, 0x00, 0x13, 0x12, 0x07};
    if (area_id != wanted[job]) return false;
    g.photo[job] = true;
    grant_zenny(300);
    return true;
}
int photo_payout() {
    return static_cast<int>(std::count(std::begin(g.photo), std::end(g.photo), true)) * 300;
}

Appraisal appraise(int rarity) {
    Appraisal out;
    rarity = std::clamp(rarity, 1, 5);
    out.fee = rarity * 100;
    if (!spend_zenny(out.fee)) return {};
    out.ok = true;
    out.name = kJunk[rarity - 1];
    return out;
}

int refractor_price(int day) {
    day = std::max(0, day);
    const int table[] = {40, 55, 35, 70, 50, 45, 80};
    return table[day % 7];
}
int sell_refractors(int shards, int day) {
    if (shards <= 0) return 0;
    if (g.shards_sold_day != day) {
        g.shards_sold_day = day;
        g.shards_sold = 0;
    }
    const int room = std::max(0, 20 - g.shards_sold);
    const int sold = std::min(shards, room);
    g.shards_sold += sold;
    const int pay = sold * refractor_price(day);
    grant_zenny(pay);
    return pay;
}

int record_range_score(int weapon, int score) {
    if (weapon < 0 || weapon >= 8 || score < 0) return 0;
    g.range_best[weapon] = std::max(g.range_best[weapon], score);
    return g.range_best[weapon];
}
int best_range_score(int weapon) {
    if (weapon < 0 || weapon >= 8) return 0;
    return g.range_best[weapon];
}

int journal_count() { return 8; }
const char* journal_page(int index) {
    if (index < 0 || index >= 8) return "";
    return kJournals[index];
}
bool read_journal(int index) {
    if (index < 0 || index >= 8) return false;
    g.journal[index] = true;
    return true;
}
bool journals_complete() {
    return std::count(std::begin(g.journal), std::end(g.journal), true) == 8;
}

void set_disc_player(int (*track_count)(int), bool (*play)(int, int)) {
    g.track_count = track_count;
    g.play = play;
}
int music_disc_count() { return 6; }
bool find_music_disc(int index) {
    if (index < 0 || index >= 6 || g.disc_found[index]) return false;
    g.disc_found[index] = true;
    return true;
}
DiscCue play_music_disc(int index) {
    DiscCue cue;
    if (index < 0 || index >= 6 || !g.disc_found[index]) return cue;
    cue.disc = 0;
    cue.track = index;
    cue.title = kDiscs[index];
    const int count = g.track_count ? g.track_count(0) : 0;
    if (count <= index || g.play == nullptr) return cue;
    cue.ready = g.play(0, index);
    if (cue.ready) g.disc_played = true;
    return cue;
}

int reputation() { return g.reputation; }
std::string epilogue() {
    std::ostringstream out;
    if (g.rebuild >= 5 && g.reputation >= 8) {
        out << "The old city keeps its lights on. Diggers leave their stamps in the new hall, and the servbots have stopped hiding.";
    } else if (g.rebuild > 0) {
        out << "A few roofs are back. The rest of the district still smells of wet stone, waiting on the next purse of zenny.";
    } else if (g.reputation > 0) {
        out << "The island remembers the work, even if the streets do not show it yet.";
    } else {
        out << "You left the ruins as you found them. The city stays dark, and the guild board yellows in its case.";
    }
    return out.str();
}

float sunken_move_scale() {
    if (!g.sunken) return 1.0f;
    if (g.water_gear) return 0.85f;
    return 0.45f;
}
bool enter_sunken() {
    g.sunken = true;
    return true;
}
bool equip_water_gear() {
    g.water_gear = true;
    return true;
}
bool sunken_chest_marked() {
    return g.sunken && (g.tools.sonar || g.sonar_marks > 0);
}

/* Area 0x1D rooms 0-2. Arrival r0 is (512, -1, 8960) yaw 0.
 * The game over there was contact damage from an underwater enemy. That enemy
 * is not in the live mask at 0x801E8EB4, and there is no air gauge. Do not
 * spawn or move an actor here. Player hits are softened while this is active. */
struct SunkenRoom {
    int area;
    int room;
};
const SunkenRoom kSunkenRooms[] = {
    {0x1D, 0},
    {0x1D, 1},
    {0x1D, 2},
};

bool sunken_room(int area, int room) {
    for (const SunkenRoom& flooded : kSunkenRooms) {
        if (flooded.area == area && flooded.room == room) return true;
    }
    return false;
}

bool sunken_area(int area) {
    for (const SunkenRoom& flooded : kSunkenRooms) {
        if (flooded.area == area) return true;
    }
    return false;
}

void note_underwater(int area, int room, bool coolant) {
    g.sunken = sunken_room(area, room);
    if (g.sunken && coolant) g.water_gear = true;
    const char* line = g.water_gear ? "Sunken rooms. Water gear is on." : "Sunken rooms. Movement is slow.";
    addon_feedback_edge(24, kSeWater, line, g.sunken);
}
bool underwater() { return g.sunken; }

int scale_axis(int area, int room, bool water_gear, int speed) {
    if (!sunken_room(area, room)) return speed;
    g.sunken = true;
    if (water_gear) g.water_gear = true;
    const int permille = water_gear ? 850 : 450;
    const int64_t num = static_cast<int64_t>(speed) * permille;
    const int64_t rounded = num >= 0 ? (num + 500) / 1000 : (num - 500) / 1000;
    if (rounded > 32767) return 32767;
    if (rounded < -32768) return -32768;
    return static_cast<int>(rounded);
}

void designate_mimic_chest(int id) { g.mimic_id = id; }
int designated_mimic_chest() {
    return kDesignatedMimicChest >= 0 ? kDesignatedMimicChest : g.mimic_id;
}

/* Flags TESTed on room load. Chest id is flag - 0x400. 0x440 stays a normal chest. */
const ChestSite kChestCensus[] = {
    {0x440, 0x00, 2},
    {0x441, 0x00, 2},
    {0x442, 0x09, 0},
    {0x443, 0x09, 1},
    {0x446, 0x09, 1},
    {0x451, 0x09, 1},
    {0x461, 0x09, 1},
    {0x45F, 0x09, 4},
    {0x460, 0x09, 4},
    {0x462, 0x09, 5},
    {0x449, 0x09, 6},
    {0x44A, 0x09, 6},
    {0x452, 0x09, 6},
    {0x453, 0x09, 6},
    {0x45B, 0x09, 7},
    {0x45D, 0x09, 7},
    {0x45E, 0x09, 7},
    {0x447, 0x09, 8},
    {0x44D, 0x09, 8},
    {0x44E, 0x09, 8},
    {0x45C, 0x09, 8},
    {0x445, 0x0E, 1},
    {0x444, 0x0E, 2},
    {0x44B, 0x13, 5},
    {0x458, 0x13, 5},
    {0x459, 0x13, 8},
    {0x45A, 0x13, 8},
    {0x44C, 0x13, 9},
    {0x448, 0x14, 0},
    {0x454, 0x14, 1},
    {0x455, 0x14, 2},
    {0x456, 0x14, 2},
    {0x457, 0x14, 2},
    {0x450, 0x1A, 0},
    {0x466, 0x1A, 1},
    {0x44F, 0x1A, 6},
};

bool mimic_reward_is_key_item() { return false; }

const ChestSite* chest_site(int chest_id) {
    if (chest_id < 0) return nullptr;
    const int flag = 0x400 + chest_id;
    for (const ChestSite& site : kChestCensus) {
        if (site.flag == flag) return &site;
    }
    return nullptr;
}

bool mimic_id(int chest_id) {
    if (chest_id < 0 || chest_id == kVanillaRightChest) return false;
    if (chest_id == kDesignatedMimicChest) return true;
    return g.mimic_id >= 0 && chest_id == g.mimic_id;
}

ChestResult consider_chest(int chest_id, int area, int room) {
    ChestResult result;
    if (!mimic_id(chest_id)) return result;
    if (area >= 0) {
        const ChestSite* site = chest_site(chest_id);
        if (site == nullptr || site->area != area || site->room != room) return result;
    }
    if (g.tools.sonar || g.sonar_marks > 0) return result;
    result.skip_reward = true;
    result.fight = true;
    return result;
}

void arm_mimic_at(int x, int y, int z) {
    g.mimic_pull = true;
    g.mimic_x = x;
    g.mimic_y = y;
    g.mimic_z = z;
}
bool mimic_grants_reward(bool local_fighter_ready) { return !local_fighter_ready; }
bool mimic_pending() { return g.mimic_pull; }
int mimic_pending_x() { return g.mimic_x; }
int mimic_pending_y() { return g.mimic_y; }
int mimic_pending_z() { return g.mimic_z; }
void note_mimic_placed(int slot) {
    g.mimic_pull = false;
    g.mimic_slot = slot;
    addon_feedback(28, kSeAlert, "Mimic chest woke a fighter.");
}
int mimic_slot() { return g.mimic_slot; }
void note_mimic_alive(bool alive) {
    if (g.mimic_slot < 0 || alive) return;
    g.mimic_slot = -1;
}

void note_mimic_kill() {
    if (g.mimic_slot < 0) return;
    g.mimic_defeated = true;
    g.mimic_slot = -1;
    addon_feedback(28, kSeShot, "Mimic defeated.");
    /* The chest function still grants 0x44B. Its contents are not a key item
     * (mimic_reward_is_key_item) and are not listed in this tree, so they are
     * not replayed here. */
}

/* 0x0B room 3. Actor Y is the warp frame (-1), not the integer floor (-151). */
const ShorePoint kShores[] = {
    {0x0B, static_cast<int>(0x24000000u), static_cast<int>(0xFFFF0000u), static_cast<int>(0xF4000000u), static_cast<int>(0x01000000u), 3},
};

int shore_count() { return static_cast<int>(sizeof(kShores) / sizeof(kShores[0])); }

bool player_at_shore(int area, int room, int x, int y, int z) {
    return at_shore(area, room, x, y, z, kShores, shore_count());
}

bool at_shore(int area, int room, int x, int y, int z, const ShorePoint* shores, int count) {
    if (shores == nullptr || count <= 0) return false;
    for (int i = 0; i < count; i++) {
        const ShorePoint& shore = shores[i];
        if (shore.area != area || shore.radius <= 0) continue;
        if (shore.room >= 0 && shore.room != room) continue;
        const int64_t dx = static_cast<int64_t>(x) - shore.x;
        const int64_t dy = static_cast<int64_t>(y) - shore.y;
        const int64_t dz = static_cast<int64_t>(z) - shore.z;
        const int64_t radius = shore.radius;
        if (dx * dx + dy * dy + dz * dz <= radius * radius) return true;
    }
    return false;
}

CastUpdate update_cast(bool on_shore, uint16_t pressed, uint16_t held, uint16_t released, double dt) {
    CastUpdate update;
    const bool down = (pressed & kActionButton) != 0;
    const bool holding = (held & kActionButton) != 0;
    const bool up = (released & kActionButton) != 0;
    if (!g.casting && on_shore && down) {
        g.casting = true;
        g.cast_time = 0;
        update.started = true;
        addon_feedback(41, kSeFish, "Line cast.");
        return update;
    }
    if (!g.casting) return update;
    if (holding && dt > 0) g.cast_time += dt;
    if (up || !holding) {
        update.caught = reel_fish(g.cast_serial++, g.cast_time);
        update.finished = true;
        g.casting = false;
        g.fish_done = true;
        std::string line = std::string("Caught ") + update.caught.name + ".";
        addon_feedback(41, kSeZenny, line.c_str(), true);
    }
    return update;
}

bool enemy_live(uint32_t mask, int slot) {
    if (slot < 0 || slot >= kEnemySlots) return false;
    return (mask & (0x80000000u >> slot)) != 0;
}

int first_live_enemy(uint32_t mask) {
    for (int slot = 0; slot < kEnemySlots; slot++) {
        if (enemy_live(mask, slot)) return slot;
    }
    return -1;
}

bool fighter_class(int type) {
    return type == kSlotClassFighter;
}

bool actor_header_dispatches(uint32_t header) {
    const int cls = static_cast<int>((header >> 24) & 0xffu);
    const int kind = static_cast<int>((header >> 8) & 0xffu);
    return cls == kSlotClassFighter && kind != 0;
}

uint32_t fighter_slots(uint32_t live_mask, const int* hp, const int* type, int slots) {
    if (hp == nullptr || type == nullptr || slots <= 0) return 0;
    uint32_t out = 0;
    const int count = slots < kEnemySlots ? slots : kEnemySlots;
    for (int slot = 0; slot < count; slot++) {
        if (!enemy_live(live_mask, slot) || hp[slot] <= 0) continue;
        if (!fighter_class(type[slot])) continue;
        out |= 0x80000000u >> slot;
    }
    return out;
}

int plan_enemy_moves(uint32_t live_mask, const RemixPoint* points, int count, EnemyMove* out, int cap) {
    if (points == nullptr || out == nullptr || count <= 0 || cap <= 0) return 0;
    int written = 0;
    int point = 0;
    for (int slot = 0; slot < kEnemySlots && point < count && written < cap; slot++) {
        if (!enemy_live(live_mask, slot)) continue;
        out[written++] = EnemyMove{slot, points[point].x, points[point].y, points[point].z};
        point++;
    }
    return written;
}

/* Main Gate 0x1A. 16.16 positions of rooms 2, 3, 4 and 6. */
struct MirrorSlot {
    int room;
    int x;
    int y;
    int z;
    bool enabled;
};
/* Y is the actor frame: integer floor + 150, then << 16. X and Z are the integer << 16. */
const MirrorSlot kMirrorSlots[] = {
    {2, static_cast<int>(0x17000000u), static_cast<int>(0xFFFF0000u), static_cast<int>(0xEE800000u), true},
    {3, static_cast<int>(0x00800000u), static_cast<int>(0xFFFF0000u), static_cast<int>(0xB5000000u), true},
    {4, static_cast<int>(0xF7000000u), static_cast<int>(0xFF3F0000u), static_cast<int>(0xC7000000u), true},
    {6, static_cast<int>(0xF7000000u), static_cast<int>(0xFDBF0000u), static_cast<int>(0xF3000000u), true},
};

int mirror_point_count() {
    int count = 0;
    for (const MirrorSlot& slot : kMirrorSlots) {
        if (slot.enabled) count++;
    }
    return count;
}

/* 640 units of X, in 16.16. The recorded spots are Mega Man's arrival points. */
constexpr int kMirrorClearX = 0x02800000;

int take_mirror_plan(uint32_t live_mask, EnemyMove* out, int cap) {
    if (g.area != 0x1A) {
        g.mirror_dirty = false;
        g.mirror_hold = 0;
        return 0;
    }
    if (g.mirror_hold <= 0) return 0;
    RemixPoint points[4];
    int count = 0;
    for (const MirrorSlot& slot : kMirrorSlots) {
        if (!slot.enabled || slot.room != g.entrance || count >= 4) continue;
        points[count++] = RemixPoint{slot.x + kMirrorClearX, slot.y, slot.z};
    }
    if (count == 0 || first_live_enemy(live_mask) < 0) return 0;
    g.mirror_hold--;
    return plan_enemy_moves(live_mask, points, count, out, cap);
}

/* 0x17 room 0, warp (0, -1, 0) yaw 0, stable at integer (33, -151, 0).
 * Room 2 is a void and room 3 is the airship boss. Do not list those. */
const BossRoom kCustodianRooms[] = {
    {0x17, 0},
};

int custodian_room_count() {
    int count = 0;
    for (const BossRoom& room : kCustodianRooms) {
        if (room.area >= 0) count++;
    }
    return count;
}

bool custodian_room(int area, int entrance, const BossRoom* rooms, int count) {
    if (rooms == nullptr || count <= 0) return false;
    for (int i = 0; i < count; i++) {
        if (rooms[i].area < 0) continue;
        if (rooms[i].area == area && rooms[i].entrance == entrance) return true;
    }
    return false;
}

Custodian custodian_for_floor(int floor);

int buff_existing_boss(int hp, int floor) {
    const Custodian boss = custodian_for_floor(floor);
    if (!boss.active || hp <= 0) return hp;
    const int buffed = hp + boss.hp;
    return buffed > 32767 ? 32767 : buffed;
}

bool custodian_buff_due(int actor, int hp, int slot, uint32_t header) {
    if (actor == 0 || hp <= 0 || !g.custodian_here) return false;
    for (int i = 0; i < g.buff_count; i++) {
        const State::SeenBuff& seen = g.buffs[i];
        if (seen.header == header && (slot >= 0 ? seen.slot == slot : seen.actor == actor)) return false;
    }
    return g.buff_count < 2;
}

void note_custodian_buff(int actor, int slot, uint32_t header) {
    if (actor == 0 || g.buff_count >= 2) return;
    for (int i = 0; i < g.buff_count; i++) {
        const State::SeenBuff& seen = g.buffs[i];
        if (seen.header == header && (slot >= 0 ? seen.slot == slot : seen.actor == actor)) return;
    }
    g.buffs[g.buff_count++] = State::SeenBuff{slot, actor, header};
    g.custodian_actor = actor;
    g.custodian_header = header;
    g.custodian_floor = g.deep_floor;
}

bool custodian_ready() { return g.custodian_here; }

void custodian_spot(int* x, int* y, int* z, int* hp) {
    /* Stable integer stand (33, -151, 0), actor Y in the warp frame.
     * Shifted 640 units on X so the actor is not inside Mega Man. */
    if (x) *x = static_cast<int>(0x00210000u) + kMirrorClearX;
    if (y) *y = static_cast<int>(0xFFFF0000u);
    if (z) *z = 0;
    int floor = g.deep_floor;
    if (floor < 10 || (floor % 10) != 0) floor = 10;
    if (hp) *hp = custodian_for_floor(floor).hp;
}

bool custodian_actor_placed() { return g.custodian_actor_set; }
void note_custodian_actor_placed() { g.custodian_actor_set = true; }
void note_custodian_down() {
    g.custodian_done = true;
    g.custodian_actor_set = true;
}

bool custodian_beaten() { return g.custodian_done; }

bool start_collapse(int prize, double seconds) {
    if (g.collapse || prize <= 0 || seconds <= 0) return false;
    g.collapse = true;
    g.collapse_prize = prize;
    g.collapse_left = seconds;
    g.collapse_banked = false;
    return true;
}
void tick(double dt) {
    std::lock_guard<std::recursive_mutex> lock(state_mutex());
    const double step = std::clamp(dt, 0.0, 0.1);
    if (g.rival_on) g.rival_time += step;
    if (g.delivery_on) g.delivery_time += step;
    if (g.collapse) {
        g.collapse_left -= step;
        if (g.collapse_left <= 0) {
            g.collapse = false;
            g.collapse_prize = 0;
        }
    }
    if (g.folder.empty()) return;
    g.save_wait += step;
    if (g.save_wait < 5.0) return;
    g.save_wait = 0;
    save_to_folder(g.folder);
}
bool escape_collapse() {
    if (!g.collapse || g.collapse_left <= 0) return false;
    grant_zenny(g.collapse_prize);
    g.collapse = false;
    g.collapse_banked = true;
    g.collapse_prize = 0;
    return true;
}
bool collapse_banked() { return g.collapse_banked; }

int photo_job_for(int area_id) {
    const int wanted[] = {0x1A, 0x1B, 0x00, 0x13, 0x12, 0x07};
    for (int i = 0; i < 6; i++) {
        if (wanted[i] == area_id) return i;
    }
    return -1;
}

int journal_for_area(int area_id) {
    const int areas[] = {0x00, 0x07, 0x0B, 0x12, 0x13, 0x1A, 0x1B, 0x1D};
    for (int i = 0; i < 8; i++) {
        if (areas[i] == area_id) return i;
    }
    return -1;
}

int disc_for_area(int area_id) {
    const int areas[] = {0x00, 0x07, 0x0B, 0x12, 0x13, 0x1A};
    for (int i = 0; i < 6; i++) {
        if (areas[i] == area_id) return i;
    }
    return -1;
}

int servbot_in_area(int area_id) {
    for (int i = 0; i < 24; i++) {
        if (kServbots[i].area == area_id && !g.servbot[i]) return i;
    }
    return -1;
}

void on_world(int area_id, int entrance, int play_frames) {
    const int previous = g.area;
    const bool changed = area_id != g.area;
    const bool room_changed = entrance != g.entrance;
    if (changed || room_changed) {
        g.room_serial++;
        g.tagged = 0;
        g.mimic_slot = -1;
        g.mimic_header = 0;
        g.mimic_raised = false;
        g.custodian_actor = 0;
        g.custodian_header = 0;
        g.custodian_raised = false;
        g.custodian_actor_set = false;
        g.buff_count = 0;
        g.tint_r = g.tint_g = g.tint_b = 0;
    }
    if (changed && g.area == 0x1A) {
        g.mirror_dirty = false;
        g.mirror_hold = 0;
    }
    note_area(area_id, entrance);
    g.custodian_here = area_id == 0x17 && entrance == 0;
    if (changed && g.rival_on) {
        if (!g.rival_paid) {
            const RaceResult result = finish_race(g.rival_time, 45.0, 1000);
            g.rival_won = result.won;
            if (result.won) {
                g.rival_paid = true;
                addon_feedback(32, kSeZenny, "Rival digger paid 1000 zenny.");
            } else {
                addon_feedback(32, kSeAlert, "The rival digger beat the clock.");
            }
        }
        g.rival_on = false;
    } else if (changed && area_id == 0x1A && !g.rival_on && !g.rival_paid) {
        g.rival_on = true;
        g.rival_time = 0;
        g.rival_area = area_id;
    }
    if (area_id == 0x1B) {
        RefitPart parts[3];
        if (g.tools.grapple) parts[0] = add_flutter_part(1);
        if (g.tools.sonar) parts[1] = add_flutter_part(2);
        if (g.tools.fusion) parts[2] = add_flutter_part(3);
        if (parts[0].added || parts[1].added || parts[2].added) {
            addon_feedback(37, kSePart, parts[0].lab || parts[1].lab || parts[2].lab
                ? "Flutter lab is open."
                : "Flutter took a refit part.");
        }
    }
    if (area_id == 0x1A && (changed || room_changed)) {
        g.mirror_dirty = true;
        g.mirror_hold = 1;
    }
    if (area_id == 0x1A && !g.mirror_on) {
        g.mirror_on = true;
        const auto remix = mirror_remix(area_id);
        if (!remix.empty()) {
            g.elite_kind = remix[0].enemy % 3;
            g.elite_max = 24 + remix[0].count * 12;
        }
    }
    /* 0x801BC3F6 is the confirmed low half. 0x801BC3F4 sits beside it but was
     * not confirmed as the high half, and 36000 fits in 16 bits. */
    if (!g.titan_fought && play_frames >= 36000 && !sunken_room(area_id, entrance)) {
        g.titan_fought = true;
        g.titan_alive = true;
        g.titan_hp = 120;
        addon_feedback(31, kSeAlert, "A roaming titan is due.");
    }
    if (!changed) return;
    if (area_id == 0x17) note_story_complete(true);
    if (previous == 0x1A && area_id != 0x1A && g.collapse) {
        addon_feedback(25, kSeAlert, "The ceiling is still ticking.");
    }
    if (area_id == 0x1A && !g.collapse && !g.collapse_banked) {
        if (start_collapse(900, 30.0)) {
            addon_feedback(25, kSeAlert, "The ceiling is ticking. C-down climbs out.");
        }
    }
    if (g.delivery_on && (area_id == 0x12 || area_id == 0x13)) {
        const Delivery done = finish_delivery(g.delivery_time, 90.0, true);
        g.delivery_on = false;
        if (done.finished) {
            addon_feedback(39, kSeZenny, "Courier run paid.");
        }
    }
    if (previous == 0x00 && area_id != 0x00 && !g.delivery_on) {
        g.delivery_on = true;
        g.delivery_time = 0;
        addon_feedback(39, kSeItem, "Courier run started.");
    }
    if (area_id == 0x12 && !g_external_edit && request_rebuild()) {
        addon_feedback(35, kSeZenny, "Old City rebuild paid a stage.");
    }
    const int bot = servbot_in_area(area_id);
    if (bot >= 0 && find_servbot(bot)) {
        std::string line = std::string("Servbot: ") + servbot_hint(bot);
        addon_feedback(34, kSeItem, line.c_str(), true);
    }
    const int page = journal_for_area(area_id);
    if (page >= 0 && !g.journal[page] && read_journal(page)) {
        addon_feedback(43, kSeItem, journal_page(page), true);
    }
    const int disc = disc_for_area(area_id);
    if (disc >= 0 && find_music_disc(disc)) {
        std::string line = std::string("Found the disc ") + kDiscs[disc] + ".";
        addon_feedback(44, kSeItem, line.c_str(), true);
    }
    if (area_id == 0x00 && g.story && !g.epilogue_shown) {
        g.epilogue_shown = true;
        const std::string ending = epilogue();
        addon_feedback(46, kSeAlert, ending.c_str(), true);
    }
}
int room_serial() { return g.room_serial; }

void on_field_action(int area, int room, uint16_t pressed) {
    if (g_external_edit) {
        g_external_edit = false;
        return;
    }
    if ((pressed & kActionButton) == 0) return;
    if (area == 0x1A && g.collapse) {
        if (escape_collapse()) addon_feedback(25, kSeZenny, "Climbed out. The dig is banked.", true);
        return;
    }
    if (area == 0x1A && g.story && g.spar_index < 0) {
        for (int i = 0; i < 5; i++) {
            if (g.spar_prize[i]) continue;
            if (start_sparring(i)) {
                std::string line = std::string("Sparring: ") + sparring_machine_name(i);
                addon_feedback(29, kSeAlert, line.c_str(), true);
                return;
            }
        }
    }
    if (guild_board(area, room)) {
        if (g.contract >= 0 && g.contract_progress >= kContracts[g.contract].goal) {
            if (turn_in_contract()) addon_feedback(33, kSeZenny, "Guild contract paid.", true);
            return;
        }
        if (g.contract < 0) {
            for (int i = 0; i < 6; i++) {
                if (g.contract_done[i]) continue;
                if (accept_contract(i)) {
                    std::string line = std::string("Guild: ") + contract_title(i);
                    addon_feedback(33, kSeItem, line.c_str(), true);
                    return;
                }
            }
        }
    }
    const int job = photo_job_for(area);
    if (job >= 0 && complete_photo(job, area, true)) {
        addon_feedback(36, kSeItem, "Photo job paid.", true);
    }
    if (area == 0x07) {
        const int pay = sell_refractors(1, g.room_serial % 7);
        if (pay > 0) addon_feedback(40, kSeZenny, "Refractor sold.", true);
    }
    if (area == 0x13) {
        const Appraisal slip = appraise(1);
        if (slip.ok) {
            std::string line = std::string("Appraised ") + slip.name + ".";
            addon_feedback(38, kSeItem, line.c_str(), true);
        } else {
            addon_feedback(38, kSeAlert, "The appraiser needs more zenny.", true);
        }
    }
    if (area == 0x12) {
        g.paint_spin = (g.paint_spin + 40) % 256;
        if (set_paint(0, Rgb{g.paint_spin, 40, 180 - g.paint_spin / 2})) {
            addon_feedback(45, kSePart, "Helmet paint stored. PlayerState has no color byte, so the arm mesh is unchanged.", true);
        }
    }
    if (area == 0x1B && room != 6) {
        int disc = -1;
        for (int i = 0; i < 6; i++) {
            if (g.disc_found[i]) disc = i;
        }
        if (disc >= 0) {
            play_music_disc(disc);
            g.disc_played = true;
            g.disc_replay = true;
            std::string line = std::string("Playing ") + kDiscs[disc] + ".";
            addon_feedback(44, kSeAlert, line.c_str(), true);
        }
    }
}

EliteApply apply_elite_hit(int area, int before, int damage) {
    EliteApply out;
    if (area != 0x1A || !g.mirror_on || damage <= 0 || before <= 0 || g.elite_done) return out;
    out.used = true;
    if (g.elite_hp <= 0) g.elite_hp = g.elite_max > 0 ? g.elite_max : before;
    EliteKind kind = EliteKind::Split;
    if (g.elite_kind == 0) kind = EliteKind::Shield;
    else if (g.elite_kind == 2) kind = EliteKind::Burrow;
    const EliteHit hit = strike_elite(kind, before, damage, false, true);
    out.blocked = !hit.damaged;
    out.hp = hit.damaged ? before - damage : before;
    if (hit.damaged) g.elite_hp = std::max(0, g.elite_hp - damage);
    if (g.elite_hp == 0) g.elite_done = true;
    if (hit.spawned > 0) addon_feedback(27, kSeShot, "Elite split. The room's fighter is not copied.");
    else if (out.blocked) addon_feedback(27, kSeStop, "Elite shield held.");
    else addon_feedback(27, kSeShot, "Elite variant hit.");
    return out;
}

void note_fighter_defeated(int damage) {
    if (g.spar_index >= 0) {
        const int left = strike_sparring(damage > 0 ? damage : 1);
        addon_feedback(29, kSeShot, left == 0 ? "Sparring machine down." : "Sparring hit.", true);
    }
    if (report_contract_progress(1)) {
        addon_feedback(33, kSeAlert, "Contract goal met. C-down at the tower.", true);
    }
}

void note_range_score_hit(int weapon, int damage) {
    if (damage <= 0 || weapon < 0) return;
    const int slot = weapon < 8 ? weapon : weapon % 8;
    const int before = best_range_score(slot);
    const int best = record_range_score(slot, damage);
    if (best > before) addon_feedback(42, kSeShot, "New range score.");
}

bool take_disc_replay() {
    if (!g.disc_replay) return false;
    g.disc_replay = false;
    return true;
}

int claim_actor(int victim_key) {
    if (victim_key == 0) return -1;
    if (g.tagged != 0 && g.tagged != victim_key) return -1;
    if (g.tagged == 0) {
        if (g.area == 0x1A && g.titan_alive) {
            g.tagged = victim_key;
            g.role = 1;
        } else if (g.area == 0x1A && g.mirror_on && !g.elite_done) {
            g.tagged = victim_key;
            g.role = 3;
            if (g.elite_hp <= 0) g.elite_hp = g.elite_max;
        } else {
            return -1;
        }
    }
    if (g.role == 1) return g.titan_hp;
    if (g.role == 3) return g.elite_hp;
    return -1;
}

int sunken_allowed_drop(int dropped) {
    if (!g.sunken || dropped <= 0) return dropped;
    const int cap = g.water_gear ? 8 : 16;
    /* A hit one over the cap is the cap. 17 must not land when the cap is 16. */
    if (dropped > cap && dropped <= cap + 1) return cap;
    const int kept = g.water_gear ? dropped / 4 : dropped / 2;
    return std::min(cap, std::max(1, kept));
}

int sunken_hp_after(int before, int after) {
    if (!g.sunken || after >= before) return after;
    if (after <= 0) return after;
    return before - sunken_allowed_drop(before - after);
}

int on_hurt(int victim_key, bool victim_is_player, int damage) {
    (void)victim_key;
    if (damage <= 0) return damage;
    /* func_8006E838 runs from the player update, so this is player damage.
     * Elite, titan, and sparring are not applied here. */
    if (!victim_is_player) return damage;
    return sunken_allowed_drop(damage);
}

RgbTint scene_tint(bool gameplay) {
    int goal_r = 0;
    int goal_g = 0;
    int goal_b = 0;
    const bool elite = g.elite_hp > 0 && !g.elite_done;
    if (gameplay && g.sunken) {
        goal_r = 40;
        goal_g = 90;
        goal_b = 150;
    } else if (gameplay && elite) {
        goal_r = 170;
        goal_g = 50;
        goal_b = 40;
    } else if (gameplay && g.rebuild > 0) {
        goal_r = 150;
        goal_g = 110;
        goal_b = 60;
    }
    if (goal_r != 0 || goal_g != 0 || goal_b != 0) {
        g.tint_r = goal_r;
        g.tint_g = goal_g;
        g.tint_b = goal_b;
    }
    RgbTint tint;
    tint.r = g.tint_r;
    tint.g = g.tint_g;
    tint.b = g.tint_b;
    tint.active = goal_r != 0 || goal_g != 0 || goal_b != 0;
    return tint;
}

int spawn_request_count() { return g.spawn_count; }
SpawnRequest spawn_request(int index) {
    if (index < 0 || index >= g.spawn_count) return {};
    return g.spawns[index];
}
void clear_spawn_requests() { g.spawn_count = 0; }

std::vector<RemixSlot> mirror_remix(int gate_id) {
    uint32_t mix = static_cast<uint32_t>(gate_id) * 16777619u + 0xA26u;
    std::vector<RemixSlot> slots;
    const int kinds[] = {1, 2, 3, 4};
    for (int i = 0; i < 4; i++) {
        mix = mix * 1664525u + 1013904223u;
        slots.push_back(RemixSlot{kinds[mix % 4], 1 + static_cast<int>((mix >> 8) % 3)});
    }
    return slots;
}

EliteHit strike_elite(EliteKind kind, int hp, int damage, bool from_front, bool surfaced) {
    EliteHit hit;
    hit.hp = std::max(0, hp);
    if (damage <= 0) return hit;
    if (kind == EliteKind::Shield && from_front) return hit;
    if (kind == EliteKind::Burrow && !surfaced) return hit;
    hit.damaged = true;
    hit.hp = std::max(0, hit.hp - damage);
    if (kind == EliteKind::Split && hit.hp > 0 && hit.hp <= hp / 2) {
        hit.spawned = 2;
    }
    return hit;
}

ChestOpen open_chest(bool mimic) {
    if (!mimic) return ChestOpen::Loot;
    if (g.tools.sonar || g.sonar_marks > 0) return ChestOpen::Safe;
    return ChestOpen::Fight;
}

Custodian custodian_for_floor(int floor) {
    Custodian boss;
    if (floor < 10 || (floor % 10) != 0) return boss;
    static const char* pieces[] = {"drill head", "bomber bell", "tank tread", "bird wing"};
    boss.active = true;
    boss.module = (floor / 10) % 4;
    boss.hp = 80 + boss.module * 20;
    boss.piece = pieces[boss.module];
    return boss;
}

bool titan_due(double world_seconds) {
    return world_seconds >= 600.0;
}
TitanDrop defeat_titan() {
    TitanDrop drop;
    g.reputation += 2;
    if (g.tools.fusion) {
        drop.material = true;
        return drop;
    }
    drop.zenny = 2500;
    grant_zenny(drop.zenny);
    return drop;
}

RaceResult finish_race(double elapsed, double par, int prize) {
    RaceResult result;
    if (elapsed <= par) {
        result.won = true;
        grant_zenny(prize);
        g.reputation += 1;
        return result;
    }
    result.buyout = std::max(0, prize * 3 / 2);
    return result;
}

RefitPart add_flutter_part(int part_id) {
    RefitPart out;
    if (part_id <= 0) return out;
    for (int i = 0; i < g.flutter_count; i++) {
        if (g.flutter_parts[i] == part_id) return out;
    }
    if (g.flutter_count >= 4) return out;
    g.flutter_parts[g.flutter_count++] = part_id;
    out.added = true;
    if (g.flutter_count >= 3) {
        g.lab = true;
        g.trophy = true;
        out.lab = true;
    }
    return out;
}
bool flutter_trophy() { return g.trophy; }

Delivery finish_delivery(double elapsed, double par, bool has_skates) {
    Delivery out;
    if (!has_skates || elapsed < 0) return out;
    out.finished = true;
    out.pay = 400;
    if (elapsed <= par) out.pay += 250;
    grant_zenny(out.pay);
    return out;
}

Catch reel_fish(int cast_id, double seconds) {
    Catch caught;
    if (seconds < 0.4) {
        caught.name = "a snapped line";
        return caught;
    }
    const int roll = (cast_id * 17 + static_cast<int>(seconds * 10.0)) % 5;
    if (roll == 0) {
        caught.name = "a lake trout";
        caught.zenny = 150;
    } else if (roll == 1) {
        caught.name = "a sunken servo";
        caught.fusion_junk = g.tools.fusion;
        caught.zenny = g.tools.fusion ? 0 : 200;
    } else if (roll == 2) {
        caught.name = "a coil of wet wire";
        caught.fusion_junk = g.tools.fusion;
        caught.zenny = g.tools.fusion ? 0 : 80;
    } else if (roll == 3) {
        caught.name = "a pale crab";
        caught.zenny = 60;
    } else {
        caught.name = "an empty can";
        caught.zenny = 10;
    }
    if (caught.zenny > 0) {
        if (g.fish_paid) {
            caught.zenny = 0;
        } else {
            g.fish_paid = true;
            grant_zenny(caught.zenny);
        }
    }
    return caught;
}

namespace {
std::recursive_mutex g_save_mu;
std::map<std::string, std::string> g_blobs;
std::string g_bound_key;
bool g_bound_ready = false;
bool g_unkeyed = false;
bool g_adopt = false;
int g_flag_ids[96];
int g_flag_count = 0;
uint64_t g_flag_sig = 0;
std::string g_saved_text;

void fill_flags(int* ids, int& count) {
    count = 0;
    auto push = [&](int id) {
        if (count < 96) ids[count++] = id;
    };
    if (g.sunken) push(SunkenEntered);
    if (g.water_gear) push(WaterGear);
    if (g.collapse_banked) push(CollapseBanked);
    if (g.story) push(SparringUnlocked);
    for (int i = 0; i < 5; i++) {
        if (g.spar_prize[i]) push(SparringClear0 + i);
    }
    for (int i = 0; i < 6; i++) {
        if (g.contract_done[i]) push(GuildTurnIn + i);
    }
    for (int i = 0; i < 24; i++) {
        if (g.servbot[i]) push(Servbot0 + i);
    }
    for (int i = 0; i < g.rebuild; i++) push(RebuildStage0 + i);
    if (g.lab) push(FlutterLab);
    if (g.trophy) push(FlutterTrophy);
    if (journals_complete()) push(JournalsComplete);
    if (g.disc_played) push(DiscPlayed);
    if (g.fish_done) push(FishingCast);
    if (g.mimic_defeated) push(MimicDefeated);
    if (g.paint_open[1] || g.paint_open[2] || g.paint_open[3]) push(PaintUnlocked);
    if (g.mirror_on) push(EliteEnabled);
    if (g.elite_done) push(MirrorCleared0);
    if (g.custodian_done) push(CustodianSeen);
    if (g.titan_fought && !g.titan_alive) push(TitanDown);
    if (g.rival_won) push(RivalWon);
}

uint64_t flag_signature() {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(g.sunken);
    mix(g.water_gear);
    mix(g.collapse_banked);
    mix(g.story);
    mix(g.lab);
    mix(g.trophy);
    mix(g.rebuild);
    mix(g.disc_played);
    mix(g.fish_done);
    mix(g.mimic_defeated);
    mix(g.mirror_on);
    mix(g.elite_done);
    mix(g.custodian_done);
    mix(g.titan_fought);
    mix(g.titan_alive);
    mix(g.rival_won);
    for (bool bit : g.spar_prize) mix(bit);
    for (bool bit : g.contract_done) mix(bit);
    for (bool bit : g.servbot) mix(bit);
    for (bool bit : g.paint_open) mix(bit);
    return h;
}
} // namespace

std::recursive_mutex& state_mutex() { return g_save_mu; }

void bind_save_key(const std::string& key) {
    std::lock_guard<std::recursive_mutex> lock(g_save_mu);
    if (g_bound_ready && key == g_bound_key) return;
    if (!g_bound_ready && g_unkeyed) {
        g_blobs[key] = serialize();
        g_unkeyed = false;
    } else if (g_bound_ready) {
        if (!g_disk_held) {
            g_blobs[g_bound_key] = serialize();
        }
        const std::filesystem::path folder = g.folder;
        reset();
        g.folder = folder;
        g.loaded = true;
        const auto found = g_blobs.find(key);
        if (found != g_blobs.end()) deserialize(found->second);
    } else {
        const auto found = g_blobs.find(key);
        if (found != g_blobs.end()) deserialize(found->second);
    }
    g_bound_key = key;
    g_bound_ready = true;
    g_flag_sig = 0;
    g_adopt = true;
}

bool take_flag_adopt() {
    std::lock_guard<std::recursive_mutex> lock(g_save_mu);
    const bool adopt = g_adopt;
    g_adopt = false;
    return adopt;
}

FlagSpan current_flags() {
    std::lock_guard<std::recursive_mutex> lock(g_save_mu);
    const uint64_t sig = flag_signature();
    if (sig != g_flag_sig) {
        fill_flags(g_flag_ids, g_flag_count);
        g_flag_sig = sig;
    }
    return FlagSpan{g_flag_ids, g_flag_count, g_flag_sig};
}

std::vector<int> flag_writes() {
    const FlagSpan span = current_flags();
    return std::vector<int>(span.ids, span.ids + span.count);
}

void adopt_saved_flag(int id, bool on) {
    if (!on) return;
    if (id == SunkenEntered) g.sunken = true;
    else if (id == WaterGear) g.water_gear = true;
    else if (id == CollapseBanked) g.collapse_banked = true;
    else if (id == SparringUnlocked) g.story = true;
    else if (id >= SparringClear0 && id < SparringClear0 + 5) g.spar_prize[id - SparringClear0] = true;
    else if (id >= GuildTurnIn && id < GuildTurnIn + 6) g.contract_done[id - GuildTurnIn] = true;
    else if (id >= Servbot0 && id < Servbot0 + 24) g.servbot[id - Servbot0] = true;
    else if (id >= RebuildStage0 && id < RebuildStage0 + 5 && g.rebuild < (id - RebuildStage0 + 1)) g.rebuild = id - RebuildStage0 + 1;
    else if (id == FlutterLab) g.lab = true;
    else if (id == FlutterTrophy) g.trophy = true;
    else if (id == JournalsComplete) {
        for (bool& page : g.journal) page = true;
    } else if (id == DiscPlayed) g.disc_played = true;
    else if (id == FishingCast) {
        g.fish_done = true;
        g.fish_paid = true;
    } else if (id == MimicDefeated) g.mimic_defeated = true;
    else if (id == PaintUnlocked) {
        g.paint_open[1] = g.paint_open[2] = g.paint_open[3] = true;
    } else if (id == EliteEnabled) g.mirror_on = true;
    else if (id == MirrorCleared0) g.elite_done = true;
    else if (id == CustodianSeen) g.custodian_done = true;
    else if (id == TitanDown) {
        g.titan_fought = true;
        g.titan_alive = false;
    } else if (id == RivalWon) {
        g.rival_won = true;
        g.rival_paid = true;
    }
}

std::string serialize() {
    std::ostringstream out;
    out << "zenny=" << g.zenny << "\n";
    out << "story=" << (g.story ? 1 : 0) << "\n";
    out << "reputation=" << g.reputation << "\n";
    out << "rebuild=" << g.rebuild << "\n";
    out << "lab=" << (g.lab ? 1 : 0) << "\n";
    out << "water=" << (g.water_gear ? 1 : 0) << "\n";
    out << "servbots=";
    for (bool found : g.servbot) out << (found ? '1' : '0');
    out << "\n";
    out << "spar=";
    for (bool claimed : g.spar_prize) out << (claimed ? '1' : '0');
    out << "\n";
    out << "mirror=" << (g.mirror_on ? 1 : 0) << "\n";
    out << "elite_done=" << (g.elite_done ? 1 : 0) << "\n";
    out << "titan_fought=" << (g.titan_fought ? 1 : 0) << "\n";
    out << "titan_alive=" << (g.titan_alive ? 1 : 0) << "\n";
    out << "custodian_done=" << (g.custodian_done ? 1 : 0) << "\n";
    out << "rival_won=" << (g.rival_won ? 1 : 0) << "\n";
    out << "rival_paid=" << (g.rival_paid ? 1 : 0) << "\n";
    out << "fish_paid=" << (g.fish_paid ? 1 : 0) << "\n";
    out << "contracts=";
    for (bool done : g.contract_done) out << (done ? '1' : '0');
    out << "\n";
    out << "photos=";
    for (bool shot : g.photo) out << (shot ? '1' : '0');
    out << "\n";
    out << "journals=";
    for (bool page : g.journal) out << (page ? '1' : '0');
    out << "\n";
    out << "discs=";
    for (bool disc : g.disc_found) out << (disc ? '1' : '0');
    out << "\n";
    out << "paint=";
    for (const Rgb& color : g.paint) out << color.r << ',' << color.g << ',' << color.b << ';';
    out << "\n";
    out << "flutter=";
    for (int i = 0; i < g.flutter_count; i++) out << g.flutter_parts[i] << ',';
    out << "\n";
    out << "mimic_defeated=" << (g.mimic_defeated ? 1 : 0) << "\n";
    out << "range_best=";
    for (int i = 0; i < 8; i++) out << g.range_best[i] << (i + 1 == 8 ? '\n' : ',');
    out << "paint_open=";
    for (bool open : g.paint_open) out << (open ? '1' : '0');
    out << "\n";
    out << "servbot_paid=" << g.servbot_paid << "\n";
    out << "disc_played=" << (g.disc_played ? 1 : 0) << "\n";
    out << "collapse_banked=" << (g.collapse_banked ? 1 : 0) << "\n";
    return out.str();
}

void strip_cr(std::string& line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
}

bool deserialize(const std::string& text) {
    const ToolHooks tools = g.tools;
    const auto track_count = g.track_count;
    const auto play = g.play;
    const std::filesystem::path folder = g.folder;
    const bool loaded = g.loaded;
    reset();
    g.tools = tools;
    g.track_count = track_count;
    g.play = play;
    g.folder = folder;
    g.loaded = loaded;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        strip_cr(line);
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key == "zenny") g.zenny = std::max(0, std::atoi(value.c_str()));
        else if (key == "story") g.story = value == "1";
        else if (key == "reputation") g.reputation = std::max(0, std::atoi(value.c_str()));
        else if (key == "rebuild") g.rebuild = std::clamp(std::atoi(value.c_str()), 0, 5);
        else if (key == "lab") g.lab = value == "1";
        else if (key == "water") g.water_gear = value == "1";
        else if (key == "servbots") {
            for (size_t i = 0; i < value.size() && i < 24; i++) g.servbot[i] = value[i] == '1';
        } else if (key == "spar") {
            for (size_t i = 0; i < value.size() && i < 5; i++) g.spar_prize[i] = value[i] == '1';
        } else if (key == "mirror") g.mirror_on = value == "1";
        else if (key == "elite_done") g.elite_done = value == "1";
        else if (key == "titan_fought") g.titan_fought = value == "1";
        else if (key == "titan_alive") {
            g.titan_alive = value == "1";
            if (g.titan_alive) g.titan_hp = 120;
        } else if (key == "custodian_done") g.custodian_done = value == "1";
        else if (key == "rival_won") g.rival_won = value == "1";
        else if (key == "rival_paid") g.rival_paid = value == "1";
        else if (key == "fish_paid") g.fish_paid = value == "1";
        else if (key == "contracts") {
            for (size_t i = 0; i < value.size() && i < 6; i++) g.contract_done[i] = value[i] == '1';
        } else if (key == "photos") {
            for (size_t i = 0; i < value.size() && i < 6; i++) g.photo[i] = value[i] == '1';
        } else if (key == "journals") {
            for (size_t i = 0; i < value.size() && i < 8; i++) g.journal[i] = value[i] == '1';
        } else if (key == "discs") {
            for (size_t i = 0; i < value.size() && i < 6; i++) g.disc_found[i] = value[i] == '1';
        } else if (key == "flutter") {
            g.flutter_count = 0;
            int part = 0;
            for (char ch : value) {
                if (ch == ',') {
                    if (g.flutter_count < 4 && part > 0) g.flutter_parts[g.flutter_count++] = part;
                    part = 0;
                } else if (ch >= '0' && ch <= '9') part = part * 10 + (ch - '0');
            }
        } else if (key == "mimic_defeated") g.mimic_defeated = value == "1";
        else if (key == "servbot_paid") g.servbot_paid = std::max(0, std::atoi(value.c_str()));
        else if (key == "disc_played") g.disc_played = value == "1";
        else if (key == "collapse_banked") g.collapse_banked = value == "1";
        else if (key == "paint_open") {
            for (size_t i = 0; i < value.size() && i < 4; i++) g.paint_open[i] = value[i] == '1';
        } else if (key == "range_best") {
            int index = 0;
            int score = 0;
            bool any = false;
            for (char ch : value) {
                if (ch == ',') {
                    if (index < 8) g.range_best[index++] = score;
                    score = 0;
                    any = false;
                } else if (ch >= '0' && ch <= '9') {
                    score = score * 10 + (ch - '0');
                    any = true;
                }
            }
            if (any && index < 8) g.range_best[index] = score;
        }
    }
    g.trophy = g.lab;
    return true;
}

bool save_to_folder(const std::filesystem::path& folder) {
    std::lock_guard<std::recursive_mutex> lock(g_save_mu);
    if (g_disk_held) return true;
    if (folder.empty()) return false;
    if (g_bound_ready) g_blobs[g_bound_key] = serialize();
    std::string text = serialize();
    if (g_blobs.size() > 1) {
        text.clear();
        for (const auto& entry : g_blobs) {
            text += "@@";
            text += entry.first;
            text += "\n";
            text += entry.second;
            if (entry.second.empty() || entry.second.back() != '\n') text.push_back('\n');
        }
    }
    if (text == g_saved_text) return true;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const std::filesystem::path dest = std::filesystem::path(folder) / "remaster-addons-b.txt";
    const std::filesystem::path temp = std::filesystem::path(folder) / "remaster-addons-b.txt.tmp";
    {
        std::ofstream out(temp, std::ios::binary);
        if (!out) return false;
        out << text;
        if (!out.good()) return false;
    }
    std::filesystem::rename(temp, dest, ec);
    if (ec) return false;
    g_saved_text = text;
    return true;
}

bool load_from_folder(const std::filesystem::path& folder) {
    std::ifstream in(folder / "remaster-addons-b.txt", std::ios::binary);
    if (!in) return false;
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    if (text.rfind("@@", 0) != 0) {
        g_unkeyed = true;
        return deserialize(text);
    }
    g_blobs.clear();
    std::string key;
    std::string body;
    bool in_section = false;
    std::istringstream lines(text);
    std::string line;
    auto flush = [&]() {
        if (!in_section) return;
        g_blobs[key] = body;
        body.clear();
    };
    while (std::getline(lines, line)) {
        strip_cr(line);
        if (line.rfind("@@", 0) == 0) {
            flush();
            key = line.substr(2);
            in_section = true;
            continue;
        }
        if (in_section) {
            body += line;
            body.push_back('\n');
        }
    }
    flush();
    g_unkeyed = false;
    return !g_blobs.empty();
}

void bind_save_folder(const std::filesystem::path& folder) {
    g.folder = folder;
    if (g.loaded || folder.empty()) return;
    load_from_folder(folder);
    g.loaded = true;
}

std::vector<ItemReport> reports() {
    return {
        {24, ItemStatus::Done, "Sunken sub-gate", "Area 0x1D rooms 0-2 slow movement and soften player hits. The hazard is an unlisted underwater enemy, so nothing is spawned there."},
        {25, ItemStatus::Done, "Collapse digs", "Entering area 0x1A starts a 30s dig. C-down banks it. Leaving does not pay, so the rival race stays 1000 zenny."},
        {26, ItemStatus::Done, "Mirror ruins", "Live class 0x03 enemies in area 0x1A move once to rooms 2, 3, 4 and 6."},
        {27, ItemStatus::Partial, "Elite variants", "func_8004BFB0 HP drops in area 0x1A call strike_elite. A blocked hit is written back. Split does not copy a fighter."},
        {28, ItemStatus::Partial, "Mimic chest", "Census chest 0x44B (class 0x07, area 0x13 room 5) adopts a class 0x03 fighter within 1536 units. 0x44B is not a key item. Its contents are not in this tree, so the chest function pays them. Only an HP-0 kill counts as a defeat."},
        {29, ItemStatus::Partial, "Bonne sparring", "After area 0x17, C-down in 0x1A starts a machine. Its HP is host-side. A fighter defeat in the pool strikes it. No sparring actor is spawned."},
        {30, ItemStatus::Partial, "The Custodian", "A boss bar in area 0x17 room 0 is buffed once. That room has no confirmed boss, so the add waits."},
        {31, ItemStatus::Partial, "Roaming titan", "The play-time half marks the titan. Nothing in the world spawns it."},
        {32, ItemStatus::Done, "Rival digger", "Leaving area 0x1A pays 1000 zenny once."},
        {33, ItemStatus::Done, "Digger's Guild board", "C-down in area 0x00 accepts or turns in. A fighter defeat in func_8004BFB0 adds progress."},
        {34, ItemStatus::Done, "Lost Servbots", "Entering a listed area finds that area's next servbot."},
        {35, ItemStatus::Done, "Old City rebuild", "Walking into area 0x12 calls request_rebuild when zenny covers the stage."},
        {36, ItemStatus::Done, "News photo jobs", "C-down in the job's area passes photo_mode. There is no separate camera byte."},
        {37, ItemStatus::Partial, "Flutter refit", "Docking at 0x1B opens the lab only after B's own tool state is set."},
        {38, ItemStatus::Done, "Parts appraiser", "C-down in area 0x13 appraises one rank and spends the fee."},
        {39, ItemStatus::Done, "Courier job", "Leaving area 0x00 starts a run. Entering 0x12 or 0x13 later pays it. No skate byte exists, so the walk counts."},
        {40, ItemStatus::Done, "Refractor exchange", "C-down in area 0x07 sells one shard at the day's price."},
        {41, ItemStatus::Done, "Lake fishing", "C-down casts at area 0x0B room 3. The first catch pays once."},
        {42, ItemStatus::Done, "Weapon range", "A fighter HP drop records the equipped byte at player+0x170, folded into the 8 score slots."},
        {43, ItemStatus::Done, "Digger journals", "The first visit to each of eight areas reads that page onto the addon HUD."},
        {44, ItemStatus::Done, "Music discs", "Entering a listed area finds the disc. C-down in area 0x1B outside room 6 replays the last song pointer MusStartSong received."},
        {45, ItemStatus::Partial, "Armor paint shop", "C-down in area 0x12 stores helmet paint. PlayerState has no color or palette field, and +0x170 is the weapon, so the arm mesh is not recolored."},
        {46, ItemStatus::Partial, "Karma epilogues", "Returning to area 0x00 after area 0x17 shows the paragraph. No credits function is identified in this tree."}
    };
}

const char* dev_addon_name(int number) {
    for (const ItemReport& item : reports()) {
        if (item.number == number) {
            return item.name;
        }
    }
    return "";
}

std::string dev_trigger(int number) {
    const char* name = dev_addon_name(number);
    if (name[0] == '\0') {
        return "No such add-on.";
    }
    switch (number) {
    case 24:
        note_underwater(0x1D, 0, true);
        enter_sunken();
        equip_water_gear();
        break;
    case 25:
        start_collapse(1000, 30.0);
        break;
    case 26:
        adopt_saved_flag(static_cast<int>(Flag::MirrorCleared0), true);
        break;
    case 27:
        adopt_saved_flag(static_cast<int>(Flag::EliteEnabled), true);
        break;
    case 28:
        designate_mimic_chest(0x44B);
        break;
    case 29:
        note_story_complete(true);
        adopt_saved_flag(static_cast<int>(Flag::SparringUnlocked), true);
        start_sparring(0);
        break;
    case 30:
        adopt_saved_flag(static_cast<int>(Flag::CustodianSeen), true);
        (void)buff_existing_boss(80, 10);
        break;
    case 31:
        (void)titan_due(600.0);
        break;
    case 32:
        adopt_saved_flag(static_cast<int>(Flag::RivalWon), true);
        break;
    case 33:
        accept_contract(0);
        break;
    case 34:
        find_servbot(0);
        break;
    case 35:
        adopt_saved_flag(static_cast<int>(Flag::RebuildStage0), true);
        break;
    case 36:
        complete_photo(0, 0x1A, true);
        break;
    case 37:
        note_built_tools(true, true, true, true);
        add_flutter_part(1);
        break;
    case 38:
        note_zenny(65535);
        (void)appraise(1);
        break;
    case 39:
        (void)finish_delivery(10.0, 90.0, true);
        break;
    case 40:
        sell_refractors(1, 0);
        break;
    case 41:
        adopt_saved_flag(static_cast<int>(Flag::FishingCast), true);
        break;
    case 42:
        record_range_score(1, 1);
        break;
    case 43:
        read_journal(0);
        break;
    case 44:
        find_music_disc(0);
        break;
    case 45:
        unlock_paint_slot(0);
        set_paint(0, Rgb{40, 80, 180});
        break;
    case 46:
        note_story_complete(true);
        (void)epilogue();
        adopt_saved_flag(static_cast<int>(Flag::EpilogueSeen), true);
        break;
    default:
        break;
    }
    addon_feedback(number, kSeAlert, name, true);
    return name;
}

std::string checklist() {
    std::ostringstream out;
    for (const ItemReport& item : reports()) {
        const char* status = "partial";
        if (item.status == ItemStatus::Done) status = "done";
        if (item.status == ItemStatus::Blocked) status = "blocked";
        out << "#" << item.number << " " << status << " " << item.name << " — " << item.note << "\n";
    }
    return out.str();
}

} // namespace remaster::addons
