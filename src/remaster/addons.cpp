#include "addons.hpp"
#include "addon_feedback.hpp"
#include "addon_tools.hpp"
#include "remaster.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sstream>

namespace remaster {
namespace {

constexpr int kCount = 24;

struct Def {
    AddonId id;
    const char* name;
    int build_cost;
    int upgrade_cost;
    int max_level;
};

constexpr Def kDefs[] = {
    {AddonId::Grapple, "Grapple Arm", 3000, 25000, 5},
    {AddonId::Sonar, "Echo Sonar", 1500, 10000, 6},
    {AddonId::Decoy, "Decoy Beacon", 2000, 13000, 6},
    {AddonId::Coolant, "Coolant Sprayer", 4000, 33000, 6},
    {AddonId::Arc, "Arc Chain", 6000, 50000, 6},
    {AddonId::Disc, "Ricochet Disc", 2500, 20000, 6},
    {AddonId::Sentry, "Sentry Pod", 8000, 15000, 5},
    {AddonId::Patch, "Patch Arm", 5000, 16000, 5},
    {AddonId::Charge, "Charge Capacitor", 0, 0, 1},
    {AddonId::Pierce, "Piercing Core", 0, 0, 1},
    {AddonId::Bounce, "Bounce Lens", 3500, 0, 1},
    {AddonId::Overclock, "Overclock Chip", 9000, 0, 1},
    {AddonId::Fusion, "Part fusion", 20000, 0, 1},
    {AddonId::Resonance, "Resonance pairs", 7000, 0, 1},
    {AddonId::Mastery, "Weapon mastery", 10000, 0, 3},
    {AddonId::Lantern, "Digger's Lantern", 800, 0, 1},
    {AddonId::Dash, "Dash Thrusters", 4000, 0, 1},
    {AddonId::WallKick, "Wall-Kick Soles", 6000, 0, 1},
    {AddonId::Magnet, "Zenny Magnet Belt", 12000, 0, 1},
    {AddonId::Analyzer, "Analyzer Visor", 2500, 0, 1},
    {AddonId::Relay, "Pocket Relay", 3000, 0, 1},
    {AddonId::DeepGate, "The Deep Gate", 15000, 0, 1},
    {AddonId::Vaults, "Sealed vaults", 0, 0, 1},
};

struct State {
    bool junk[kCount] = {};
    bool built[kCount] = {};
    int level[kCount] = {};
    bool pinged[8] = {};
    bool vault_open[4] = {};
    int deep_floor = 0;
    int deep_unbanked = 0;
    bool deep_inside = false;
    int heat = 0;
    int charge = 0;
    int mastery[8] = {};
    bool relay_used_area[8] = {};
    int last_area = -1;
    int seen_hp = -1;
    int slow_heal = 0;
    int dash_left = 0;
    bool kick_request = false;
    bool kicked = false;
    bool heavy_pending = false;
    int chain_left = 0;
    bool scene_reload = false;
    bool vault_door_on = false;
    VaultDoor vault_door{};
    std::chrono::steady_clock::time_point vault_door_since{};
    bool flutter_vault = false;
    int enemy_hp = -1;
    int last_damage = -1;
    int decoy_ticks = 0;
    int stagger_left = 0;
    bool yank = false;
    int pull_left = 0;
    int sentry_ticks = 0;
    int victim_slot = -1;
    uint32_t victim_header = 0;
    int victim_x = 0;
    int victim_z = 0;
    bool plant_shot = false;
    bool have_pos = false;
    int last_x = 0;
    int last_z = 0;
    int seen_zenny = -1;
    int freeze_ticks = 0;
    bool decoy_place = false;
    bool vault_pay_on = false;
    bool vault_pay_sent = false;
    int vault_pay_slot = -1;
    int vault_from_area = -1;
    int vault_from_room = -1;
    int vault_dest_area = 0;
    int vault_dest_room = 0;
    int vault_loot = 0;
    int vault_flag = 0;
    bool vault_grant_grapple = false;
    bool vault_grant_parts = false;
    bool resonance_owned = false;
    std::chrono::steady_clock::time_point vault_pay_sent_at{};
};

struct StoryFlags {
    bool pinged[8] = {};
    bool vault_open[4] = {};
    bool flutter = false;
};

State g;
std::recursive_mutex g_mu;
std::map<std::string, StoryFlags> g_stories;
std::string g_story_key;
std::atomic<bool> g_config_dirty{false};
std::atomic<bool> g_config_hold{false};
std::string g_pre_dev_blob;
bool g_have_pre_dev = false;
std::atomic<int> g_confirm{0};

struct Lock {
    std::lock_guard<std::recursive_mutex> guard;
    Lock() : guard(g_mu) {}
};
std::atomic<int> g_special{0};
std::atomic<int> g_selected{static_cast<int>(AddonId::Sonar)};

int index_of(AddonId id) {
    const int n = static_cast<int>(id);
    return (n >= 1 && n < kCount) ? n : 0;
}

const Def* def_of(AddonId id) {
    for (const Def& def : kDefs) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

void note_flag(AddonEdit& edit, int flag) {
    if (flag < 0 || edit.flag_count >= 8) {
        return;
    }
    edit.flags_to_set[edit.flag_count++] = flag;
}

void merge_edit(AddonEdit& into, const AddonEdit& from) {
    into.zenny_delta += from.zenny_delta;
    into.hp_delta += from.hp_delta;
    into.field_save = into.field_save || from.field_save;
    into.write_fusion = into.write_fusion || from.write_fusion;
    if (from.hp_cap > 0 && (into.hp_cap <= 0 || from.hp_cap < into.hp_cap)) {
        into.hp_cap = from.hp_cap;
    }
    if (!from.note.empty()) {
        into.note = from.note;
    }
    for (int i = 0; i < from.flag_count; ++i) {
        note_flag(into, from.flags_to_set[i]);
    }
}

StoryFlags capture_story() {
    const Lock lock;
    StoryFlags story;
    for (int i = 0; i < 8; ++i) {
        story.pinged[i] = g.pinged[i];
    }
    for (int i = 0; i < 4; ++i) {
        story.vault_open[i] = g.vault_open[i];
    }
    story.flutter = g.flutter_vault;
    return story;
}

void apply_story(const StoryFlags& story) {
    const Lock lock;
    for (int i = 0; i < 8; ++i) {
        g.pinged[i] = story.pinged[i];
    }
    for (int i = 0; i < 4; ++i) {
        g.vault_open[i] = story.vault_open[i];
    }
    g.flutter_vault = story.flutter;
}

void clear_story() {
    apply_story(StoryFlags{});
}

VaultDoor ruin_door(int slot) {
    static const VaultDoor kDoors[] = {
        {0x00, 3, -256, -385, -1920, 2048},
        {0x13, 12, 192, -1, -352, 0},
        {0x1A, 6, -2304, -577, -3328, 0},
    };
    if (slot < 0 || slot > 2) {
        return {};
    }
    return kDoors[slot];
}

void clear_vault_pay() {
    const Lock lock;
    g.vault_pay_on = false;
    g.vault_pay_sent = false;
    g.vault_pay_slot = -1;
    g.vault_loot = 0;
    g.vault_flag = 0;
    g.vault_grant_grapple = false;
    g.vault_grant_parts = false;
}

int ruin_slot(int area) {
    if (area == 0) {
        return 0;
    }
    if (area == 0x13) {
        return 1;
    }
    if (area == 0x1A) {
        return 2;
    }
    return -1;
}

AddonEdit spend(AddonId id, int cost, const AddonView& world, const char* why) {
    AddonEdit edit;
    if (world.zenny < cost) {
        edit.note = "Not enough zenny.";
        return edit;
    }
    edit.zenny_delta = -cost;
    edit.note = why;
    note_flag(edit, kAddonFlagOrigin + index_of(id));
    return edit;
}

void grant_opening_junk(const AddonView& world, AddonEdit& edit) {
    const Lock lock;
    if (!world.tutorial_done) {
        return;
    }
    if (!g.junk[index_of(AddonId::Sonar)]) {
        g.junk[index_of(AddonId::Sonar)] = true;
        edit.note = "Found a cracked speaker cone and a sonar diaphragm.";
        note_flag(edit, kAddonFlagOrigin + 2);
    }
    if (world.vanilla_right_chest && !g.junk[index_of(AddonId::Grapple)]) {
        g.junk[index_of(AddonId::Grapple)] = true;
        note_flag(edit, kAddonFlagOrigin + 1);
    }
    const AddonId found[] = {
        AddonId::Coolant, AddonId::Disc, AddonId::Arc, AddonId::Sentry,
        AddonId::Magnet, AddonId::Decoy, AddonId::Bounce, AddonId::Overclock,
        AddonId::Patch, AddonId::Lantern, AddonId::Dash, AddonId::WallKick,
        AddonId::Analyzer, AddonId::Relay, AddonId::Resonance, AddonId::Mastery,
    };
    bool fresh_junk = false;
    for (AddonId id : found) {
        if (!g.junk[index_of(id)]) {
            g.junk[index_of(id)] = true;
            fresh_junk = true;
        }
    }
    if (edit.note.find("speaker") != std::string::npos) {
        addon_feedback(static_cast<int>(AddonId::Sonar), kSeItem, "Found a cracked speaker cone and a sonar diaphragm.");
    } else if (fresh_junk) {
        addon_feedback(static_cast<int>(AddonId::Patch), kSeItem, "Field junk recorded.");
    }
}

AddonEdit ping(const AddonView& world) {
    const Lock lock;
    AddonEdit edit;
    if (!g.built[index_of(AddonId::Sonar)]) {
        edit.note = "Echo Sonar is not built.";
        return edit;
    }
    const int slot = ruin_slot(world.area);
    if (slot < 0) {
        edit.note = "Sonar finds nothing in this area.";
        return edit;
    }
    g.pinged[slot] = true;
    g.built[index_of(AddonId::Vaults)] = true;
    g.stagger_left = 3;
    edit.note = "Sonar marked a sealed vault.";
    note_flag(edit, kAddonFlagOrigin + 0x80 + slot);
    addon_feedback(static_cast<int>(AddonId::Sonar), kSePing, "Sonar marked a sealed vault.");
    return edit;
}

AddonEdit open_vault(const AddonView& world) {
    const Lock lock;
    AddonEdit edit;
    const int slot = ruin_slot(world.area);
    if (slot < 0 || !g.pinged[slot]) {
        edit.note = "No marked vault here.";
        return edit;
    }
    if (g.vault_open[slot]) {
        edit.note = "This vault is already open.";
        return edit;
    }
    if (slot == 1 && !g.built[index_of(AddonId::Grapple)]) {
        edit.note = "The vault ring needs the Grapple Arm.";
        return edit;
    }
    if (slot == 2 && !g.built[index_of(AddonId::Arc)]) {
        edit.note = "The vault switch needs Arc Chain.";
        return edit;
    }
    const VaultDoor door = ruin_door(slot);
    /* Stand positions for these three doors are not in the research. The
     * verified gate is the marked ruin plus the tool. The payout waits until
     * the destination room is actually loaded. */
    if (world.area == door.area && world.entrance == door.room) {
        edit.note = "Already inside that vault room.";
        return edit;
    }
    int loot = 800 + 400 * slot;
    if (g.built[index_of(AddonId::Magnet)]) {
        loot += 200;
    }
    g.vault_pay_on = true;
    g.vault_pay_sent = false;
    g.vault_pay_slot = slot;
    g.vault_from_area = world.area;
    g.vault_from_room = world.entrance;
    g.vault_dest_area = door.area;
    g.vault_dest_room = door.room;
    g.vault_loot = loot;
    g.vault_flag = kAddonFlagOrigin + 0x90 + slot;
    g.vault_grant_grapple = slot == 0;
    g.vault_grant_parts = slot == 1;
    addon_queue_vault_door(door);
    edit.note = "Waiting on the vault door.";
    addon_feedback(static_cast<int>(AddonId::Vaults), kSeDoor, "Vault door opening.");
    return edit;
}

AddonEdit deep_push(const AddonView& world) {
    const Lock lock;
    AddonEdit edit;
    if (ruin_slot(world.area) < 0 || !g.vault_open[0]) {
        edit.note = "The Deep Gate is still sealed.";
        return edit;
    }
    if (!g.built[index_of(AddonId::DeepGate)]) {
        edit.note = "The Deep Gate is not built.";
        return edit;
    }
    g.deep_inside = true;
    g.deep_floor += 1;
    g.scene_reload = true;
    const int find = 150 * g.deep_floor;
    g.deep_unbanked += find;
    edit.note = "Deep Gate floor reached. Unbanked loot is not safe yet.";
    note_flag(edit, kAddonFlagOrigin + 0xA0);
    addon_feedback(static_cast<int>(AddonId::DeepGate), kSeDoor, "Deep Gate floor reached.");
    return edit;
}

AddonEdit deep_extract() {
    const Lock lock;
    AddonEdit edit;
    if (!g.deep_inside) {
        edit.note = "You are not in the Deep Gate.";
        return edit;
    }
    edit.zenny_delta = g.deep_unbanked;
    g.deep_unbanked = 0;
    g.deep_inside = false;
    edit.note = "Extracted from the Deep Gate. Loot banked.";
    addon_feedback(static_cast<int>(AddonId::DeepGate), kSeZenny, "Extracted from the Deep Gate. Loot banked.");
    return edit;
}

AddonEdit fuse(const AddonView& world) {
    const Lock lock;
    AddonEdit edit;
    const int pierce = index_of(AddonId::Pierce);
    const int bounce = index_of(AddonId::Bounce);
    if (!g.junk[pierce] || !g.junk[bounce] || g.level[pierce] < 1 || g.level[bounce] < 1) {
        edit.note = "Fusion needs two maxed low-tier parts.";
        return edit;
    }
    if (world.zenny < 20000) {
        edit.note = "Fusion costs 20,000 zenny.";
        return edit;
    }
    g.junk[pierce] = false;
    g.junk[bounce] = false;
    g.level[pierce] = 0;
    g.level[bounce] = 0;
    g.built[index_of(AddonId::Fusion)] = true;
    g.level[index_of(AddonId::Fusion)] = 1;
    edit.zenny_delta = -20000;
    edit.write_fusion = true;
    edit.note = "Roll fused a hybrid. It does not beat a top single part.";
    note_flag(edit, kAddonFlagOrigin + 13);
    addon_feedback(static_cast<int>(AddonId::Fusion), kSePart, "Roll fused a hybrid part.");
    return edit;
}

void on_hurt(const AddonView& world, AddonEdit& edit) {
    const Lock lock;
    if (!g.deep_inside) {
        g.seen_hp = world.hp;
        return;
    }
    if (g.seen_hp >= 0 && world.hp > 0 && world.hp < g.seen_hp) {
        /* Still alive. Unbanked loot stays. */
    }
    if (world.hp <= 0 && g.deep_unbanked > 0) {
        g.deep_unbanked = 0;
        g.deep_inside = false;
        edit.note = "Deep Gate fall. Unbanked finds are gone.";
        addon_feedback(static_cast<int>(AddonId::DeepGate), kSeAlert, "Deep Gate fall. Unbanked finds are gone.");
    }
    g.seen_hp = world.hp;
}

void gear_tick(const AddonView& world, AddonEdit& edit) {
    const Lock lock;
    const int slot = ruin_slot(world.area);
    if (slot >= 0 && g.built[index_of(AddonId::Relay)] && !g.relay_used_area[slot] && world.hp > 0 && world.hp < 40) {
        g.relay_used_area[slot] = true;
        int add = 40;
        if (world.hp_max > world.hp && world.hp + add > world.hp_max) {
            add = world.hp_max - world.hp;
        }
        if (add < 0) {
            add = 0;
        }
        edit.hp_delta += add;
        edit.hp_cap = world.hp_max;
        edit.field_save = true;
        edit.note = "Pocket Relay: one field heal.";
        if (add > 0) {
            addon_feedback(static_cast<int>(AddonId::Relay), kSeHeal, "Pocket Relay: one field heal.");
        }
    }
    if (g.built[index_of(AddonId::Patch)] && world.hp > 0 && world.hp < 80) {
        g.slow_heal += 1;
        if (g.slow_heal >= 30) {
            g.slow_heal = 0;
            edit.hp_delta += 1;
            addon_feedback(static_cast<int>(AddonId::Patch), kSeHeal, "Patch Arm restored 1 HP.");
        }
    }
    if (g.decoy_ticks > 0) {
        g.decoy_ticks -= 1;
    }
    if (g.built[index_of(AddonId::Magnet)] && g.seen_zenny >= 0 && world.zenny > g.seen_zenny) {
        const int gain = world.zenny - g.seen_zenny;
        if (gain > 0 && gain <= 200) {
            const int bonus = std::max(1, gain / 4);
            edit.zenny_delta += bonus;
            edit.note = "Zenny magnet caught a drop.";
            addon_feedback(static_cast<int>(AddonId::Magnet), kSeZenny, "Zenny magnet caught a drop.");
        }
    }
    g.seen_zenny = world.zenny + edit.zenny_delta;
    if (g.built[index_of(AddonId::Charge)] && g.charge > 3) {
        g.charge = 3;
    }
}

} // namespace

const char* addon_name(AddonId id) {
    const Def* def = def_of(id);
    return def != nullptr ? def->name : "Unknown";
}

bool addon_built(AddonId id) {
    const Lock lock;
    const int index = index_of(id);
    return index != 0 && g.built[index];
}

int addon_level(AddonId id) {
    const Lock lock;
    const int index = index_of(id);
    return index == 0 ? 0 : g.level[index];
}

int addon_zenny_spent() {
    const Lock lock;
    int spent = 0;
    for (const Def& def : kDefs) {
        const int index = index_of(def.id);
        if (!g.built[index]) {
            continue;
        }
        spent += def.build_cost;
        spent += def.upgrade_cost * g.level[index];
    }
    return spent;
}

std::string addon_status_line(AddonId id) {
    const Lock lock;
    const int index = index_of(id);
    if (index == 0) {
        return "missing";
    }
    std::ostringstream out;
    out << addon_name(id) << (g.built[index] ? " built" : (g.junk[index] ? " junk" : " unseen"));
    out << " lv" << g.level[index];
    return out.str();
}

void addon_force_built(AddonId id) {
    const Lock lock;
    const int index = index_of(id);
    if (index == 0) {
        return;
    }
    g.junk[index] = true;
    g.built[index] = true;
    if (g.level[index] < 1) {
        g.level[index] = 1;
    }
}

void addon_force_all_built() {
    for (int id = static_cast<int>(AddonId::Grapple); id <= static_cast<int>(AddonId::Vaults); ++id) {
        addon_force_built(static_cast<AddonId>(id));
    }
}

int addon_built_flag(AddonId id) {
    const Lock lock;
    const int index = index_of(id);
    if (index == 0 || !g.built[index]) {
        return -1;
    }
    return kAddonFlagOrigin + index;
}

AddonEdit addon_command(AddonVerb verb, AddonId id, const AddonView& world) {
    const Lock lock;
    const int index = index_of(id);
    const Def* def = def_of(id);
    if (verb == AddonVerb::Ping) {
        return ping(world);
    }
    if (verb == AddonVerb::OpenVault) {
        return open_vault(world);
    }
    if (verb == AddonVerb::DeepPush) {
        return deep_push(world);
    }
    if (verb == AddonVerb::DeepExtract) {
        return deep_extract();
    }
    if (verb == AddonVerb::Fuse) {
        return fuse(world);
    }
    if (index == 0 || def == nullptr) {
        AddonEdit edit;
        edit.note = "Unknown add-on.";
        return edit;
    }
    if (verb == AddonVerb::FindJunk) {
        g.junk[index] = true;
        AddonEdit edit;
        edit.note = "Junk recorded.";
        note_flag(edit, kAddonFlagOrigin + index);
        return edit;
    }
    if (verb == AddonVerb::Build) {
        if (g.built[index]) {
            AddonEdit edit;
            edit.note = "Already built.";
            return edit;
        }
        const bool needs_junk = def->build_cost > 0 || (index >= 9 && index <= 12);
        if (!g.junk[index] && needs_junk) {
            AddonEdit edit;
            edit.note = "Junk is missing.";
            return edit;
        }
        AddonEdit edit = spend(id, def->build_cost, world, "Roll finished the build.");
        if (edit.zenny_delta < 0 || def->build_cost == 0) {
            g.built[index] = true;
            if (id == AddonId::Resonance) {
                g.resonance_owned = true;
                g.level[index] = 1;
            }
            if (def->build_cost == 0) {
                edit.note = "Equipped.";
                note_flag(edit, kAddonFlagOrigin + index);
            }
            if (id != AddonId::Dash && id != AddonId::Grapple) {
                addon_feedback(index, kSeItem, "Roll finished the build.");
            }
        }
        return edit;
    }
    if (verb == AddonVerb::Upgrade) {
        if (!g.built[index] || g.level[index] >= def->max_level) {
            AddonEdit edit;
            edit.note = "Nothing to upgrade.";
            return edit;
        }
        AddonEdit edit = spend(id, def->upgrade_cost, world, "Upgrade paid.");
        if (edit.note == "Upgrade paid.") {
            g.level[index] += 1;
            if (index >= 1 && index <= 8) {
                g.mastery[index - 1] = std::min(3, g.level[index]);
            }
            if (id != AddonId::Dash && id != AddonId::Grapple) {
                addon_feedback(index, kSeItem, "Upgrade paid.");
            }
        }
        return edit;
    }
    if (verb == AddonVerb::UseGear) {
        AddonEdit edit;
        if (id == AddonId::Resonance) {
            if (!g.built[index]) {
                edit.note = "Resonance is not built.";
                return edit;
            }
            g.level[index] = g.level[index] > 0 ? 0 : 1;
            edit.note = g.level[index] > 0 ? "Resonance is on." : "Resonance is off.";
            addon_feedback(static_cast<int>(AddonId::Resonance), kSeAlert, edit.note.c_str());
            return edit;
        }
        if (!g.built[index]) {
            edit.note = "Not built.";
            return edit;
        }
        if (id == AddonId::Grapple) {
            g.pull_left = 6;
            g.yank = true;
            AddonEdit opened = open_vault(world);
            if (g.vault_pay_on) {
                opened.note = "Grapple pulled the vault open.";
                return opened;
            }
            edit.note = "Grapple adds local forward speed at the move wrapper. The jet start sound is 0x9F.";
            return edit;
        }
        if (id == AddonId::Decoy) {
            g.decoy_ticks = 180;
            g.decoy_place = true;
            edit.note = "Decoy beacon is soaking hits.";
            addon_feedback(static_cast<int>(AddonId::Decoy), kSeShot, "Decoy beacon is soaking hits.");
            return edit;
        }
        if (id == AddonId::Dash) {
            g.dash_left = 8;
            edit.note = "Dash adds local forward speed at the move wrapper. The boost sound is 0x8C.";
            return edit;
        }
        if (id == AddonId::WallKick) {
            g.kick_request = true;
            edit.note = "Wall kick is armed for a marked shaft.";
            addon_feedback(static_cast<int>(AddonId::WallKick), kSeStop, "Wall kick is armed for a marked shaft.");
            return edit;
        }
        if (id == AddonId::Sentry) {
            g.plant_shot = true;
            edit.note = "The next shot stays put as the sentry.";
            addon_feedback(static_cast<int>(AddonId::Sentry), kSeShot, "The next shot stays put as the sentry.");
            return edit;
        }
        if (id == AddonId::Analyzer) {
            edit.note = "Analyzer is reading the actor HP the remaster already tracks.";
            return edit;
        }
        edit.note = "Gear is active.";
        return edit;
    }
    AddonEdit edit;
    edit.note = "No such command.";
    return edit;
}

void addon_request_cycle(int delta) {
    if (delta == 0) {
        return;
    }
    int next = g_selected.load() + (delta > 0 ? 1 : -1);
    if (next < 1) {
        next = kCount - 1;
    }
    if (next >= kCount) {
        next = 1;
    }
    g_selected.store(next);
}

void addon_request_confirm() {
    g_confirm.fetch_add(1);
}

void addon_request_special() {
    g_special.fetch_add(1);
}

AddonId addon_selected() {
    return static_cast<AddonId>(g_selected.load());
}

AddonVerb special_for(AddonId id) {
    switch (id) {
    case AddonId::Grapple:
        return AddonVerb::UseGear;
    case AddonId::Sonar:
        return AddonVerb::Ping;
    case AddonId::Vaults:
        return AddonVerb::None;
    case AddonId::DeepGate:
        return AddonVerb::DeepPush;
    case AddonId::Fusion:
        return AddonVerb::Fuse;
    case AddonId::Dash:
    case AddonId::Resonance:
    case AddonId::Decoy:
    case AddonId::Analyzer:
    case AddonId::Lantern:
    case AddonId::WallKick:
    case AddonId::Sentry:
        return AddonVerb::UseGear;
    default:
        return AddonVerb::None;
    }
}

AddonEdit addon_apply_requests(const AddonView& world) {
    const Lock lock;
    AddonEdit edit;
    const int selected = g_selected.load();
    if (g_special.exchange(0) > 0) {
        const AddonId id = static_cast<AddonId>(selected);
        const AddonVerb verb = special_for(id);
        if (verb == AddonVerb::None) {
            edit.note = std::string(addon_name(id)) + " has no field action.";
        } else if (id == AddonId::DeepGate && g.deep_inside) {
            edit = deep_extract();
        } else {
            edit = addon_command(verb, id, world);
        }
    }
    if (g_confirm.exchange(0) > 0) {
        const AddonId id = static_cast<AddonId>(selected);
        const AddonVerb verb = g.built[index_of(id)] ? AddonVerb::Upgrade : AddonVerb::Build;
        merge_edit(edit, addon_command(verb, id, world));
    }
    return edit;
}

AddonEdit addon_tick(const AddonView& world) {
    const Lock lock;
    addon_feedback_tick();
    AddonEdit edit;
    grant_opening_junk(world, edit);
    if (world.area != g.last_area) {
        g.last_area = world.area;
        if (g.built[index_of(AddonId::Sonar)]) {
            merge_edit(edit, ping(world));
        }
    }
    AddonEdit hurt;
    on_hurt(world, hurt);
    merge_edit(edit, hurt);
    AddonEdit gear;
    gear_tick(world, gear);
    merge_edit(edit, gear);
    return edit;
}

std::string write_addon_blob() {
    if (!g_story_key.empty()) {
        g_stories[g_story_key] = capture_story();
    }
    std::ostringstream out;
    out << "v1";
    for (int i = 1; i < kCount; ++i) {
        out << '|' << (g.junk[i] ? 1 : 0) << (g.built[i] ? 1 : 0) << g.level[i];
    }
    out << ';' << g.deep_floor << ',' << g.deep_unbanked << ',' << (g.deep_inside ? 1 : 0);
    for (const auto& item : g_stories) {
        unsigned ping = 0;
        unsigned vault = 0;
        for (int i = 0; i < 8; ++i) {
            if (item.second.pinged[i]) {
                ping |= 1u << i;
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (item.second.vault_open[i]) {
                vault |= 1u << i;
            }
        }
        out << '\n' << item.first << '\t' << ping << '\t' << vault << '\t' << (item.second.flutter ? 1 : 0);
    }
    return out.str();
}

std::string addon_save_blob() {
    const Lock lock;
    if (g_config_hold.load() && g_have_pre_dev) {
        return g_pre_dev_blob;
    }
    return write_addon_blob();
}

void addon_load_blob(const std::string& blob) {
    const Lock lock;
    addon_reset();
    const auto newline = blob.find('\n');
    const std::string tools = newline == std::string::npos ? blob : blob.substr(0, newline);
    if (tools.rfind("v1", 0) != 0) {
        return;
    }
    const auto semi = tools.find(';');
    const std::string head = tools.substr(0, semi);
    std::istringstream items(head);
    std::string piece;
    std::getline(items, piece, '|');
    for (int i = 1; i < kCount && std::getline(items, piece, '|'); ++i) {
        if (piece.size() < 2) {
            continue;
        }
        g.junk[i] = piece[0] == '1';
        g.built[i] = piece[1] == '1';
        g.level[i] = std::clamp(std::atoi(piece.c_str() + 2), 0, 6);
    }
    if (semi != std::string::npos) {
        int inside = 0;
        std::sscanf(tools.c_str() + semi + 1, "%d,%d,%d", &g.deep_floor, &g.deep_unbanked, &inside);
        g.deep_floor = std::clamp(g.deep_floor, 0, 30);
        g.deep_unbanked = std::clamp(g.deep_unbanked, 0, 9999);
        g.deep_inside = inside != 0;
    }
    const int resonance = index_of(AddonId::Resonance);
    g.resonance_owned = g.built[resonance] || g.level[resonance] > 0;
    clear_story();
    if (newline == std::string::npos) {
        return;
    }
    std::istringstream lines(blob.substr(newline + 1));
    std::string line;
    while (std::getline(lines, line)) {
        const auto tab1 = line.find('\t');
        const auto tab2 = tab1 == std::string::npos ? std::string::npos : line.find('\t', tab1 + 1);
        const auto tab3 = tab2 == std::string::npos ? std::string::npos : line.find('\t', tab2 + 1);
        if (tab1 == std::string::npos || tab2 == std::string::npos || tab3 == std::string::npos) {
            continue;
        }
        StoryFlags story;
        const unsigned ping = static_cast<unsigned>(std::atoi(line.c_str() + tab1 + 1));
        const unsigned vault = static_cast<unsigned>(std::atoi(line.c_str() + tab2 + 1));
        story.flutter = std::atoi(line.c_str() + tab3 + 1) != 0;
        for (int i = 0; i < 8; ++i) {
            story.pinged[i] = (ping & (1u << i)) != 0;
        }
        for (int i = 0; i < 4; ++i) {
            story.vault_open[i] = (vault & (1u << i)) != 0;
        }
        g_stories[line.substr(0, tab1)] = story;
    }
}

void addon_reset() {
    const Lock lock;
    g = State{};
    g_stories.clear();
    g_story_key.clear();
    addon_feedback_reset();
}

ShotSpawnOut adjust_shot_spawn(const ShotSpawn& in) {
    ShotSpawnOut out;
    out.half = in.half;
    out.charge_meter = in.charge_meter;
    out.zero_rapid = in.charge_built;
    if (in.locked) {
        out.locked = true;
        out.half = 0;
        return out;
    }
    if (in.charge_built && in.charge_meter >= 3) {
        out.half = kShotHeavy;
        out.charge_meter = 0;
        out.heavy = true;
    }
    return out;
}

ShotHitOut adjust_shot_hit(const ShotHit& in) {
    ShotHitOut out;
    out.alive = in.alive;
    out.tag = in.tag;
    out.vel_x = in.vel_x;
    out.vel_z = in.vel_z;
    if (in.alive < 0x80) {
        return out;
    }
    if (in.pierce && (in.tag & 1) == 0) {
        out.keep = true;
        out.alive = 0;
        out.tag = in.tag | 1;
        return out;
    }
    const int disc_used = (in.tag >> 3) & 7;
    if (in.disc && disc_used < 3) {
        out.keep = true;
        out.alive = 0;
        out.tag = (in.tag & 7) | ((disc_used + 1) << 3);
        out.vel_x = -in.vel_x;
        out.vel_z = -in.vel_z;
        return out;
    }
    if (in.bounce && (in.tag & 2) == 0) {
        out.keep = true;
        out.alive = 0;
        out.tag = in.tag | 2;
        out.vel_x = -in.vel_x;
        out.vel_z = -in.vel_z;
        return out;
    }
    if (in.arc && (in.tag & 4) == 0) {
        out.keep = true;
        out.alive = 0;
        out.tag = in.tag | 4;
        out.chain = true;
        return out;
    }
    return out;
}

ShotSeekOut steer_shot(const ShotSeek& in) {
    ShotSeekOut out;
    out.vel_x = in.vel_x;
    out.vel_z = in.vel_z;
    if (!in.seek || (in.to_x == 0 && in.to_z == 0)) {
        return out;
    }
    int step_x = (in.to_x - in.from_x) >> 12;
    int step_z = (in.to_z - in.from_z) >> 12;
    if (step_x > 40) {
        step_x = 40;
    }
    if (step_x < -40) {
        step_x = -40;
    }
    if (step_z > 40) {
        step_z = 40;
    }
    if (step_z < -40) {
        step_z = -40;
    }
    if (step_x == 0 && step_z == 0) {
        step_x = in.to_x >= in.from_x ? 8 : -8;
    }
    out.vel_x = step_x;
    out.vel_z = step_z;
    return out;
}

bool addon_take_plant() {
    const Lock lock;
    const bool plant = g.plant_shot;
    g.plant_shot = false;
    return plant;
}

PlantTickOut plant_shot_tick(const PlantTick& in) {
    PlantTickOut out;
    out.lives = in.lives;
    if (in.lives > 0 && in.alive >= 0x80) {
        out.keep = true;
        out.lives = in.lives - 1;
    }
    return out;
}

void addon_note_victim_pos(int x, int z) {
    const Lock lock;
    g.victim_x = x;
    g.victim_z = z;
}

void addon_victim_pos(int& x, int& z) {
    const Lock lock;
    x = g.victim_x;
    z = g.victim_z;
}

OutgoingHitOut adjust_outgoing_hit(const OutgoingHit& in) {
    OutgoingHitOut out;
    out.amount = in.amount;
    out.heavy_left = in.heavy;
    out.chain_left = in.chain;
    out.yank_left = in.yank;
    out.stagger_left = in.stagger;
    if (in.amount <= 0) {
        return out;
    }
    if (in.victim_is_player) {
        if (in.decoy && out.amount > 1) {
            out.amount /= 2;
        }
        return out;
    }
    if (in.mastery > 0) {
        const int perk = in.mastery > 3 ? 3 : in.mastery;
        out.amount += perk;
    }
    if (in.heavy) {
        out.amount *= 3;
        out.heavy_left = false;
    }
    if (in.chain > 0) {
        out.amount *= 2;
        out.chain_left = in.chain - 1;
    }
    if (in.coolant) {
        out.amount *= 2;
        out.zero_velocity = true;
    }
    if (in.disc) {
        out.amount *= 3;
    }
    if (in.bounce_penalty && !in.disc && out.amount > 1) {
        out.amount = (out.amount * 3) / 4;
        if (out.amount < 1) {
            out.amount = 1;
        }
    }
    if (in.yank) {
        out.amount *= 2;
        out.yank_left = false;
    }
    if (in.stagger > 0) {
        out.zero_velocity = true;
        out.stagger_left = in.stagger - 1;
    }
    if (in.resonance) {
        out.knockback = 8;
    }
    return out;
}

int fusion_part_byte(int slot_a, int slot_b) {
    if (slot_a > 0 && slot_b > 0) {
        return slot_a < slot_b ? slot_a : slot_b;
    }
    if (slot_a > 0) {
        return slot_a;
    }
    if (slot_b > 0) {
        return slot_b;
    }
    return 1;
}

bool player_speed_commit_safe() {
    return true;
}

void cap_local_boost(int x, int z, int add_x, int add_z, int cap, int& out_x, int& out_z) {
    if (cap < 0) {
        cap = 0;
    }
    auto clamp = [cap](int value) {
        if (value > cap) {
            return cap;
        }
        if (value < -cap) {
            return -cap;
        }
        return value;
    };
    long next_x = static_cast<long>(x) + clamp(add_x);
    long next_z = static_cast<long>(z) + clamp(add_z);
    if (next_x > 32767) {
        next_x = 32767;
    }
    if (next_x < -32768) {
        next_x = -32768;
    }
    if (next_z > 32767) {
        next_z = 32767;
    }
    if (next_z < -32768) {
        next_z = -32768;
    }
    out_x = static_cast<int>(next_x);
    out_z = static_cast<int>(next_z);
}

LocalBoost take_local_boost(bool allowed) {
    const Lock lock;
    LocalBoost out;
    if (!allowed) {
        return out;
    }
    /* 0x18 is under the 0x20 margin the player fall check keeps around the body. */
    constexpr int kStep = 0x18;
    if (g.dash_left > 0) {
        if (g.dash_left == 8) {
            out.sound_id = 0x8C;
        }
        out.add_x += kStep;
        g.dash_left -= 1;
    }
    if (g.pull_left > 0) {
        if (out.sound_id == 0 && g.pull_left == 6) {
            out.sound_id = 0x9F;
        }
        out.add_x += kStep;
        g.pull_left -= 1;
    }
    return out;
}

MoveStep step_motion(MoveStep in, bool want_dash, bool want_kick, bool in_shaft) {
    MoveStep out = in;
    if (want_dash) {
        out.dash_left = 8;
    }
    if (out.dash_left > 0) {
        out.vel_x += 12;
        out.dash_left -= 1;
    }
    if (want_kick && in_shaft && !out.kicked) {
        out.vel_z += 12;
        out.kicked = true;
    }
    return out;
}

WallTouchOut wall_contact(const WallTouch& in) {
    WallTouchOut out;
    out.vel_x = in.vel_x;
    out.vel_z = in.vel_z;
    out.kicked = in.already;
    if (!in.built || !in.in_shaft || !in.stuck || in.already) {
        return out;
    }
    if (in.vel_x == 0 && in.vel_z == 0) {
        return out;
    }
    out.vel_x = -in.vel_x;
    out.vel_z = -in.vel_z;
    out.kicked = true;
    return out;
}

void addon_hold_fire(bool held) {
    const Lock lock;
    if (g.built[index_of(AddonId::Charge)]) {
        if (held) {
            g.charge = std::min(3, g.charge + 1);
        } else if (g.charge < 3) {
            g.charge = 0;
        }
    }
    if (g.built[index_of(AddonId::Overclock)]) {
        if (held) {
            g.heat = std::min(100, g.heat + 4);
        } else if (g.heat > 0) {
            g.heat -= 1;
        }
    }
}

int addon_charge_meter() {
    const Lock lock;
    return g.charge;
}

bool addon_charge_built() {
    const Lock lock;
    return g.built[index_of(AddonId::Charge)];
}

bool addon_request_scene_reload() {
    const Lock lock;
    return g.scene_reload;
}

bool addon_take_scene_reload() {
    const Lock lock;
    const bool pending = g.scene_reload;
    g.scene_reload = false;
    return pending;
}

void addon_queue_vault_door(const VaultDoor& door) {
    const Lock lock;
    g.vault_door = door;
    g.vault_door_on = true;
    g.vault_door_since = clock_now();
}

bool addon_peek_vault_door(VaultDoor& door) {
    const Lock lock;
    if (!g.vault_door_on) {
        return false;
    }
    door = g.vault_door;
    return true;
}

void addon_clear_vault_door() {
    const Lock lock;
    g.vault_door_on = false;
}

bool addon_vault_door_expired() {
    const Lock lock;
    return g.vault_door_on && clock_now() - g.vault_door_since > std::chrono::milliseconds(500);
}

bool near_flutter_vault_door(int x, int y, int z) {
    return std::abs(x - (-479)) <= 96 && std::abs(y - (-151)) <= 64 && std::abs(z - (-223)) <= 96;
}

AddonEdit addon_flutter_vault(int area, int room, int x, int y, int z, bool action, bool sonar_built) {
    const Lock lock;
    AddonEdit edit;
    if (!action || !sonar_built) {
        return edit;
    }
    if (area != 0x1B || room != 6 || !near_flutter_vault_door(x, y, z)) {
        return edit;
    }
    /* The room-6 spot does not start the game's own door. Each press asks
     * for room 7. The payout stays once. */
    addon_queue_vault_door(VaultDoor{0x1B, 7, 192, -1, -352, 0});
    addon_feedback(static_cast<int>(AddonId::Vaults), kSeDoor, "Sealed vault door.");
    if (g.flutter_vault || (g.vault_pay_on && g.vault_pay_slot == 3)) {
        edit.note = "Sealed vault door.";
        return edit;
    }
    g.vault_pay_on = true;
    g.vault_pay_sent = false;
    g.vault_pay_slot = 3;
    g.vault_from_area = area;
    g.vault_from_room = room;
    g.vault_dest_area = 0x1B;
    g.vault_dest_room = 7;
    g.vault_loot = 800;
    g.vault_flag = kAddonFlagOrigin + 0x93;
    g.vault_grant_grapple = false;
    g.vault_grant_parts = false;
    edit.note = "Waiting on the vault door.";
    return edit;
}

void addon_note_enemy_hp(int hp) {
    const Lock lock;
    if (hp >= 0) {
        g.enemy_hp = hp;
    }
}

void addon_note_enemy_hit(int hp, int damage) {
    const Lock lock;
    (void)hp;
    if (damage > 0) {
        g.last_damage = damage;
    }
}

void addon_set_lock_hp(int hp) {
    const Lock lock;
    g.enemy_hp = hp;
    addon_feedback_edge(static_cast<int>(AddonId::Analyzer), kSeAlert, "Analyzer locked a target.", hp >= 0);
}

void addon_arm_decoy_place() {
    const Lock lock;
    g.decoy_place = true;
}

bool addon_take_decoy_place() {
    const Lock lock;
    const bool place = g.decoy_place;
    g.decoy_place = false;
    return place;
}

bool addon_retarget_active() {
    const Lock lock;
    return g.decoy_ticks > 0;
}

int nearest_other_enemy(const EnemySpot* spots, int count, int from_x, int from_z, int exclude, int* out_x, int* out_z) {
    int best = -1;
    int64_t best_d = 0;
    for (int i = 0; i < count; ++i) {
        if (spots == nullptr || !spots[i].live || i == exclude) {
            continue;
        }
        const int64_t dx = static_cast<int64_t>(spots[i].x) - from_x;
        const int64_t dz = static_cast<int64_t>(spots[i].z) - from_z;
        const int64_t dist = dx * dx + dz * dz;
        if (best < 0 || dist < best_d) {
            best = i;
            best_d = dist;
            if (out_x != nullptr) {
                *out_x = spots[i].x;
            }
            if (out_z != nullptr) {
                *out_z = spots[i].z;
            }
        }
    }
    return best;
}

DropNudgeOut nudge_drop(const DropNudge& in) {
    auto step = [](int from, int to) {
        int delta = to - from;
        if (delta > 8) {
            delta = 8;
        }
        if (delta < -8) {
            delta = -8;
        }
        return from + delta;
    };
    DropNudgeOut out;
    out.x = step(in.drop_x, in.player_x);
    out.z = step(in.drop_z, in.player_z);
    return out;
}

int lock_on_slot(uint32_t id) {
    if (id == 0 || id == 0xFFFFFFFFu) {
        return -1;
    }
    /* func_8004DA68, then the 0x20 case of func_80053ED8. The low byte's
     * high bits are the actor class. 0x20 is an NPC in the 18-slot list,
     * and the slot is the low 5 bits. Class 0 is the player, so a small
     * id is not a slot. */
    const uint32_t low = id & 0xFFu;
    uint32_t kind = low < 0x20u ? (low & 0x10u) : (low & 0xE0u);
    if (kind == 0xA0u) {
        kind = 0x80u;
    }
    if (kind != 0x20u) {
        return -1;
    }
    const uint32_t slot = id & 0x1Fu;
    if (slot >= static_cast<uint32_t>(kEnemySlots)) {
        return -1;
    }
    return static_cast<int>(slot);
}

bool enemy_slot_live(uint32_t mask, int slot, int header) {
    if (slot < 0 || slot >= kEnemySlots) {
        return false;
    }
    if ((mask & (0x80000000u >> slot)) == 0) {
        return false;
    }
    return header != 0;
}

bool enemy_header_targetable(int header) {
    return header != 0 && header != 0x07;
}

std::string addon_hud_line() {
    const Lock lock;
    std::ostringstream out;
    if (g.built[index_of(AddonId::Patch)]) {
        out << "Patch heal";
    }
    if (g.built[index_of(AddonId::Analyzer)]) {
        if (!out.str().empty()) {
            out << "  ";
        }
        out << "Lock HP ";
        if (g.enemy_hp < 0) {
            out << "--";
        } else {
            out << g.enemy_hp;
        }
        if (g.last_damage >= 0) {
            out << " hit " << g.last_damage;
        }
    }
    const std::string cue = addon_feedback_line();
    if (!cue.empty()) {
        if (!out.str().empty()) {
            out << "  ";
        }
        out << cue;
    }
    return out.str();
}

std::string addon_menu_line() {
    return addon_status_line(static_cast<AddonId>(g_selected.load()));
}

MoveStep addon_take_motion(int vel_x, int vel_z, bool in_shaft, int pos_x, int pos_z) {
    const Lock lock;
    /* Dash and grapple are applied later, at func_8006FC34, after this tick
     * has copied pos into old. This entry hook only handles an armed wall kick. */
    if (g.have_pos && (pos_x != g.last_x || pos_z != g.last_z)) {
        g.kicked = false;
    }
    const bool stuck = g.have_pos && pos_x == g.last_x && pos_z == g.last_z;
    g.last_x = pos_x;
    g.last_z = pos_z;
    g.have_pos = true;
    MoveStep in;
    in.vel_x = vel_x;
    in.vel_z = vel_z;
    in.dash_left = 0;
    in.kicked = g.kicked;
    /* Building the soles must not rewrite walk speed, and this hook must not
     * clear a dash or grapple that func_8006FC34 has not consumed yet. */
    const bool armed = g.kick_request;
    const bool shaft = in_shaft && g.built[index_of(AddonId::WallKick)];
    MoveStep out = step_motion(in, false, armed && shaft, shaft);
    WallTouch touch;
    touch.vel_x = out.vel_x;
    touch.vel_z = out.vel_z;
    touch.stuck = stuck;
    touch.in_shaft = in_shaft && armed;
    touch.built = g.built[index_of(AddonId::WallKick)];
    touch.already = out.kicked;
    const WallTouchOut contact = wall_contact(touch);
    out.vel_x = contact.vel_x;
    out.vel_z = contact.vel_z;
    out.kicked = contact.kicked;
    if (contact.kicked && !touch.already) {
        addon_feedback(static_cast<int>(AddonId::WallKick), kSeStop, "Wall kick.");
    }
    g.kicked = out.kicked;
    if (contact.kicked) {
        g.kick_request = false;
    }
    return out;
}

void addon_set_charge_meter(int value) {
    const Lock lock;
    g.charge = value < 0 ? 0 : value;
}

void addon_set_heavy(bool heavy) {
    const Lock lock;
    g.heavy_pending = heavy;
}

bool addon_heavy_pending() {
    const Lock lock;
    return g.heavy_pending;
}

void addon_set_chain(bool chain) {
    const Lock lock;
    g.chain_left = chain ? 3 : 0;
}

void addon_store_chain(int hits) {
    const Lock lock;
    g.chain_left = hits < 0 ? 0 : hits;
}

bool addon_chain_pending() {
    const Lock lock;
    return g.chain_left > 0;
}

int addon_chain_hits() {
    const Lock lock;
    return g.chain_left;
}

bool addon_buster_locked() {
    const Lock lock;
    return g.built[index_of(AddonId::Overclock)] && g.heat >= 100;
}

int addon_decoy_ticks() {
    const Lock lock;
    return g.decoy_ticks;
}

int addon_stagger_left() {
    const Lock lock;
    return g.stagger_left;
}

void addon_set_stagger(int hits) {
    const Lock lock;
    g.stagger_left = hits < 0 ? 0 : hits;
}

bool addon_yank_armed() {
    const Lock lock;
    return g.yank;
}

void addon_set_yank(bool armed) {
    const Lock lock;
    g.yank = armed;
}

int addon_mastery_bonus() {
    const Lock lock;
    if (!g.built[index_of(AddonId::Mastery)]) {
        return 0;
    }
    int best = 0;
    for (int perk : g.mastery) {
        if (perk > best) {
            best = perk;
        }
    }
    return best > 3 ? 3 : best;
}

int lantern_fog_bonus() {
    const Lock lock;
    return g.built[index_of(AddonId::Lantern)] ? 150 : 0;
}

void addon_start_freeze() {
    const Lock lock;
    g.freeze_ticks = 24;
}

bool addon_freeze_step() {
    const Lock lock;
    if (g.freeze_ticks <= 0) {
        return false;
    }
    g.freeze_ticks -= 1;
    return true;
}

int resonance_zoom_q8(int base) {
    const Lock lock;
    if (!g.built[index_of(AddonId::Resonance)] || g.level[index_of(AddonId::Resonance)] <= 0 || base <= 0) {
        return base;
    }
    int zoomed = (base * 7) / 8;
    if (zoomed < 128) {
        zoomed = 128;
    }
    return zoomed;
}

void addon_note_victim(int slot, uint32_t header) {
    const Lock lock;
    if (slot < 0 || slot >= kEnemySlots || header == 0) {
        addon_clear_victim();
        return;
    }
    g.victim_slot = slot;
    g.victim_header = header;
}

void addon_clear_victim() {
    const Lock lock;
    g.victim_slot = -1;
    g.victim_header = 0;
    g.freeze_ticks = 0;
}

bool addon_peek_victim(ActorRef& out) {
    const Lock lock;
    if (g.victim_slot < 0) {
        return false;
    }
    out.slot = g.victim_slot;
    out.header = g.victim_header;
    return true;
}

void addon_note_vault_sent() {
    const Lock lock;
    if (g.vault_pay_on) {
        g.vault_pay_sent = true;
        g.vault_pay_sent_at = clock_now();
    }
}

void addon_note_vault_dropped() {
    const Lock lock;
    if (!g.vault_pay_sent) {
        clear_vault_pay();
    }
}

AddonEdit addon_settle_vault(int area, int room) {
    const Lock lock;
    AddonEdit edit;
    if (!g.vault_pay_on || !g.vault_pay_sent) {
        return edit;
    }
    if (clock_now() - g.vault_pay_sent_at > std::chrono::seconds(3)) {
        clear_vault_pay();
        edit.note = "The vault warp expired.";
        return edit;
    }
    if (area == g.vault_from_area && room == g.vault_from_room) {
        return edit;
    }
    if (area != g.vault_dest_area || room != g.vault_dest_room) {
        clear_vault_pay();
        return edit;
    }
    if (g.vault_pay_slot == 3) {
        g.flutter_vault = true;
    } else if (g.vault_pay_slot >= 0 && g.vault_pay_slot < 4) {
        g.vault_open[g.vault_pay_slot] = true;
    }
    g.built[index_of(AddonId::Vaults)] = true;
    if (g.vault_grant_grapple) {
        g.junk[index_of(AddonId::Grapple)] = true;
    }
    if (g.vault_grant_parts) {
        g.junk[index_of(AddonId::Charge)] = true;
        g.junk[index_of(AddonId::Pierce)] = true;
    }
    edit.zenny_delta = g.vault_loot;
    note_flag(edit, g.vault_flag);
    edit.note = "Sealed vault opened.";
    addon_feedback(static_cast<int>(AddonId::Vaults), kSeZenny, "Sealed vault opened.");
    clear_vault_pay();
    return edit;
}

void addon_bind_story(const std::string& key) {
    const Lock lock;
    if (key == g_story_key) {
        return;
    }
    const bool from_empty = g_story_key.empty();
    if (!from_empty) {
        g_stories[g_story_key] = capture_story();
    }
    g_story_key = key;
    if (key.empty()) {
        clear_story();
        return;
    }
    const auto found = g_stories.find(key);
    if (found != g_stories.end()) {
        apply_story(found->second);
        return;
    }
    if (from_empty) {
        g_stories[key] = capture_story();
        return;
    }
    clear_story();
}

std::atomic<bool> g_player_shot{false};

void addon_note_player_shot() {
    g_player_shot.store(true);
}

bool addon_take_player_shot() {
    return g_player_shot.exchange(false);
}

bool addon_resonance_on() {
    const Lock lock;
    const int index = index_of(AddonId::Resonance);
    return g.built[index] && g.level[index] > 0;
}

void addon_hold_config_save() {
    const Lock lock;
    if (!g_have_pre_dev) {
        g_pre_dev_blob = write_addon_blob();
        g_have_pre_dev = true;
    }
    g_config_hold.store(true);
    g_config_dirty.store(false);
}

void addon_release_config_save() {
    const Lock lock;
    g_config_hold.store(false);
    g_have_pre_dev = false;
    g_pre_dev_blob.clear();
}

bool addon_config_save_held() {
    return g_config_hold.load();
}

void addon_mark_config_dirty() {
    if (g_config_hold.load()) {
        return;
    }
    g_config_dirty.store(true);
}

bool addon_take_config_dirty() {
    if (g_config_hold.load()) {
        g_config_dirty.store(false);
        return false;
    }
    return g_config_dirty.exchange(false);
}

int addon_take_sentry_damage() {
    const Lock lock;
    if (!g.built[index_of(AddonId::Sentry)] || g.victim_slot < 0) {
        return 0;
    }
    g.sentry_ticks += 1;
    if (g.sentry_ticks < 45) {
        return 0;
    }
    g.sentry_ticks = 0;
    return 4 + 2 * g.level[index_of(AddonId::Sentry)];
}

namespace tools {

ToolHooks tool_hooks() {
    const Lock lock;
    ToolHooks hooks;
    hooks.sonar = g.built[static_cast<int>(AddonId::Sonar)];
    hooks.grapple = g.built[static_cast<int>(AddonId::Grapple)];
    hooks.coolant = g.built[static_cast<int>(AddonId::Coolant)];
    hooks.fusion = g.built[static_cast<int>(AddonId::Fusion)];
    return hooks;
}

bool sonar() {
    return tool_hooks().sonar;
}

bool grapple() {
    return tool_hooks().grapple;
}

bool coolant() {
    return tool_hooks().coolant;
}

bool fusion() {
    return tool_hooks().fusion;
}

int deep_gate_floor() {
    const Lock lock;
    return g.deep_floor;
}

void note_deep_gate_floor(int floor) {
    const Lock lock;
    if (floor < 0) {
        floor = 0;
    }
    g.deep_floor = floor;
    if (floor > 0) {
        g.built[static_cast<int>(AddonId::DeepGate)] = true;
    }
}

} // namespace tools

} // namespace remaster
