#include "play_gate.h"
#include "recomp.h"
#include "librecomp/helpers.hpp"
#include "recomp_ui.h"
#include "remaster.hpp"
#include "life_gauge.h"
#include "remaster_addons.hpp"
#include "addons.hpp"
#include "addon_feedback.hpp"
#include "addon_tools.hpp"
#include "zelda_config.h"
#include "xa_voice.hpp"
#ifdef MM64R_RESEARCH
#include "research.hpp"
#endif

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

void sync_weapon_page(uint8_t* rdram);
void burst_known_effect(uint8_t* rdram, int x, int z);
void age_effect_burst(uint8_t* rdram);

namespace {

#ifndef MM64R_ADDON_B_EXPERIMENTS
#define MM64R_ADDON_B_EXPERIMENTS 0
#endif

std::atomic<int32_t> g_player_guest{0};
int prev_enemy_hp[remaster::kEnemySlots] = {};
uint32_t prev_enemy_header[remaster::kEnemySlots] = {};
bool seen_enemy_hp[remaster::kEnemySlots] = {};
int pool_area = -1;
int pool_room = -1;
int seen_area = -1;
int seen_room = -1;
int32_t g_scaled_victim = 0;
int32_t g_scaled_player = 0;
int g_scaled_amount = 0;
bool g_scaled_hit = false;

bool guest_ram(int32_t address) {
    const uint32_t value = static_cast<uint32_t>(address);
    return value >= 0x80000000u && value < 0x80800000u;
}

int64_t guest_at(uint32_t address) {
    return static_cast<int64_t>(static_cast<int32_t>(address));
}

void nudge_pickups(uint8_t* rdram, int32_t player);
void note_lock_on(uint8_t* rdram);

/* func_8002A2F8 is Sound_call: it appends mode 0, the id, and two args to the
 * queue at 0x802102A0 while the cursor at 0x801ADC8C is below 0x80210480. */
void play_game_se(uint8_t* rdram, uint32_t id, int32_t arg1, int32_t arg2) {
    recomp_func_t* play = get_function(static_cast<int32_t>(0x8002A2F8u));
    if (play == nullptr) {
        return;
    }
    recomp_context scratch{};
    scratch.r4 = id;
    scratch.r5 = static_cast<gpr>(static_cast<int64_t>(arg1));
    scratch.r6 = static_cast<gpr>(static_cast<int64_t>(arg2));
    play(rdram, &scratch);
}

bool control_blocked(uint8_t* rdram, int32_t player) {
    if (recompui::is_context_capturing_input()) {
        return true;
    }
    if (guest_ram(player) && cutscene_blocks_control(0, MEM_BU(0xBD, player))) {
        return true;
    }
    for (int slot = 0; slot < 5; ++slot) {
        const int64_t work = static_cast<int64_t>(static_cast<int32_t>(0x801D8870u + static_cast<uint32_t>(slot) * 0xC4u));
        if (moji_box_open(static_cast<unsigned>(MEM_W(0, work)))) {
            return true;
        }
    }
    return false;
}

bool read_flag(uint8_t* rdram, int id) {
    const int64_t at = guest_at(remaster::kFlagBase + static_cast<uint32_t>(id >> 3));
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (id & 7));
    return (MEM_BU(0, at) & mask) != 0;
}

void write_flag(uint8_t* rdram, int id) {
    if (id < remaster::kAddonFlagOrigin || id >= remaster::kAddonFlagOrigin + 0x100) {
        return;
    }
    const int64_t at = guest_at(remaster::kFlagBase + static_cast<uint32_t>(id >> 3));
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (id & 7));
    MEM_BU(0, at) = static_cast<uint8_t>(MEM_BU(0, at) | mask);
}

void apply_edit(uint8_t* rdram, int32_t player, const remaster::AddonEdit& edit) {
    const bool persist = edit.zenny_delta != 0 || edit.flag_count > 0;
    if (edit.zenny_delta != 0) {
        const int64_t at = guest_at(remaster::kZennyGuest);
        int next = static_cast<int>(MEM_HU(0, at)) + edit.zenny_delta;
        if (next < 0) {
            next = 0;
        }
        if (next > 65535) {
            next = 65535;
        }
        MEM_HU(0, at) = static_cast<uint16_t>(next);
    }
    if (edit.hp_delta != 0) {
        int next = MEM_H(0x6E, player) + edit.hp_delta;
        const int cap = edit.hp_cap > 0 ? edit.hp_cap : 999;
        if (next < 0) {
            next = 0;
        }
        if (next > cap) {
            next = cap;
        }
        MEM_H(0x6E, player) = static_cast<int16_t>(next);
    }
    for (int i = 0; i < edit.flag_count; ++i) {
        write_flag(rdram, edit.flags_to_set[i]);
    }
    if (edit.field_save) {
        remaster::request_field_save();
    }
    if (edit.write_fusion) {
        const int64_t part = guest_at(remaster::kPartByteGuest);
        const int hybrid = remaster::fusion_part_byte(MEM_BU(0, part), MEM_BU(0, part + 1));
        MEM_BU(0, part) = static_cast<uint8_t>(hybrid);
    }
    if (persist) {
        remaster::addon_mark_config_dirty();
    }
}

void remember_player(uint8_t* rdram, int32_t player) {
    if (!guest_ram(player)) {
        return;
    }
    g_player_guest.store(player);
    g_scaled_hit = false;
    const int hp = MEM_H(0x6E, player);
    remaster::note_actor_hp(0, hp);
    remaster::AddonView world;
    world.area = MEM_BU(0, guest_at(remaster::kAreaGuest));
    world.entrance = MEM_BU(0, guest_at(remaster::kEntranceGuest));
    world.zenny = MEM_HU(0, guest_at(remaster::kZennyGuest));
    world.hp = hp;
    int hp_max = hp;
    const int twin = MEM_H(remaster::kPlayerHpTwin, player);
    if (twin > hp_max) {
        hp_max = twin;
    }
    const int seen_max = remaster::actor_max_hp(0);
    if (seen_max > hp_max) {
        hp_max = seen_max;
    }
    world.hp_max = hp_max;
    world.vanilla_right_chest = read_flag(rdram, 0x440);
    world.vanilla_left_chest = read_flag(rdram, 0x441);
    world.tutorial_done = read_flag(rdram, 0x610);
    if (world.area != seen_area || world.entrance != seen_room) {
        if (seen_area >= 0) {
            remaster::addon_clear_victim();
        }
        seen_area = world.area;
        seen_room = world.entrance;
    }
    remaster::addon_bind_story(remaster::save_file_identity());
    apply_edit(rdram, player, remaster::addon_tick(world));
    world.zenny = MEM_HU(0, guest_at(remaster::kZennyGuest));
    world.hp = MEM_H(0x6E, player);
    apply_edit(rdram, player, remaster::addon_apply_requests(world));
    const bool action = (MEM_HU(remaster::kButtonPressed, player) & remaster::kActionButton) != 0;
    const remaster::AddonEdit flutter = remaster::addon_flutter_vault(
        world.area, world.entrance, MEM_W(0, guest_at(0x80162830u)), MEM_W(0, guest_at(0x80162834u)),
        MEM_W(0, guest_at(0x80162838u)), action, remaster::addon_built(remaster::AddonId::Sonar));
    apply_edit(rdram, player, flutter);
    apply_edit(rdram, player, remaster::addon_settle_vault(world.area, world.entrance));
    const int buttons = MEM_HU(remaster::kButtonHeld, player);
    remaster::addon_hold_fire((buttons & remaster::kFireButton) != 0);
    if (remaster::addon_take_decoy_place()) {
        /* Aim hooks receive player+0x14. Copy the prefix through yaw so a read
         * past the three position halfwords still lands in the decoy. */
        const int64_t decoy = guest_at(remaster::kDecoyBase);
        for (uint32_t byte = 0; byte < remaster::kDecoyBytes; ++byte) {
            MEM_B(byte, decoy) = MEM_B(byte, player);
        }
    }
    if (remaster::addon_charge_built()) {
        MEM_BU(0, guest_at(remaster::kPartByteGuest + 1u)) = 0;
    }
    const bool shaft = remaster::shaft_area(world.area);
    const int vel_x = MEM_H(0x44, player);
    const int vel_z = MEM_H(0x48, player);
    const remaster::MoveStep step = remaster::addon_take_motion(
        vel_x, vel_z, shaft, MEM_W(0x1C, player), MEM_W(0x24, player));
    if (step.vel_x != vel_x) {
        int next = step.vel_x;
        if (next > 32767) {
            next = 32767;
        }
        if (next < -32768) {
            next = -32768;
        }
        MEM_H(0x44, player) = static_cast<int16_t>(next);
    }
    if (step.vel_z != vel_z) {
        int next = step.vel_z;
        if (next > 32767) {
            next = 32767;
        }
        if (next < -32768) {
            next = -32768;
        }
        MEM_H(0x48, player) = static_cast<int16_t>(next);
    }
    remaster::ActorRef victim;
    const bool have_victim = remaster::addon_peek_victim(victim);
    int64_t victim_actor = 0;
    bool victim_ok = false;
    if (have_victim) {
        victim_actor = guest_at(remaster::kEnemyPool + static_cast<uint32_t>(victim.slot * remaster::kEnemyStride));
        const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::kEnemyLiveMask)));
        const int header_byte = MEM_BU(0, victim_actor);
        const uint32_t header_word = static_cast<uint32_t>(MEM_W(0, victim_actor));
        const bool bit = (mask & (0x80000000u >> victim.slot)) != 0;
        victim_ok = bit && header_byte == 0x03 && header_word == victim.header && MEM_H(0x6E, victim_actor) > 0;
        if (!victim_ok) {
            remaster::addon_clear_victim();
        }
    }
    if (remaster::addon_freeze_step() && victim_ok) {
        MEM_H(0x44, victim_actor) = 0;
        MEM_H(0x48, victim_actor) = 0;
    }
    const int sentry = remaster::addon_take_sentry_damage();
    if (sentry > 0 && victim_ok) {
        int hp = MEM_H(0x6E, victim_actor) - sentry;
        if (hp < 1) {
            hp = 1;
        }
        MEM_H(0x6E, victim_actor) = static_cast<int16_t>(hp);
        prev_enemy_hp[victim.slot] = hp;
        prev_enemy_header[victim.slot] = victim.header;
        seen_enemy_hp[victim.slot] = true;
        remaster::addon_note_enemy_hp(hp);
    }
    const int delta = remaster::take_weapon_cycle_delta();
    if (delta != 0 && !control_blocked(rdram, player)) {
        const uint16_t owned = MEM_HU(0, static_cast<int64_t>(static_cast<int32_t>(0x80205640u)));
        const int current = MEM_BU(0x170, player);
        const int next = remaster::next_owned_special(owned, current, delta);
        if (next >= 2) {
            int right_no = 0;
            int tbl_sel = 0;
            int carry = 0;
            int menu_latch = 0;
            remaster::weapon_equip_fields(next, right_no, tbl_sel, carry, menu_latch);
            MEM_BU(0x170, player) = static_cast<uint8_t>(right_no);
            MEM_BU(0x172, player) = static_cast<uint8_t>(tbl_sel);
            MEM_BU(0x44E, player) = static_cast<uint8_t>(menu_latch);
            MEM_BU(0x44F, player) = static_cast<uint8_t>(carry);
            /* Menu confirm. sub_scrn.c plays Sound_call(SE_DECISION, 1, 0) and SE_DECISION is 0x82. */
            play_game_se(rdram, 0x82u, 1, 0);
        }
    }
    remaster::note_equipped_weapon(MEM_BU(0x170, player));
    sync_weapon_page(rdram);
    nudge_pickups(rdram, player);
    note_lock_on(rdram);
}

bool enemy_live(uint32_t mask, int slot, int header) {
    return remaster::enemy_slot_live(mask, slot, header);
}

int64_t enemy_addr(int slot) {
    return guest_at(remaster::kEnemyPool + static_cast<uint32_t>(slot * remaster::kEnemyStride));
}

void read_enemy_spots(uint8_t* rdram, remaster::EnemySpot* spots) {
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::kEnemyLiveMask)));
    for (int slot = 0; slot < remaster::kEnemySlots; ++slot) {
        const int64_t actor = enemy_addr(slot);
        const int header = MEM_BU(0, actor);
        spots[slot].live = enemy_live(mask, slot, header) && remaster::enemy_header_targetable(header);
        if (!spots[slot].live) {
            continue;
        }
        spots[slot].x = MEM_W(0x1C, actor);
        spots[slot].z = MEM_W(0x24, actor);
    }
}

void apply_enemy_drop(uint8_t* rdram, int32_t actor, int drop) {
    remaster::OutgoingHit hit;
    hit.amount = drop;
    hit.victim_is_player = false;
    hit.heavy = remaster::addon_heavy_pending();
    hit.chain = remaster::addon_chain_hits();
    const int current_hp = MEM_H(0x6E, actor);
    if (current_hp <= 0) {
        return;
    }
    const bool player_shot = remaster::addon_take_player_shot();
    hit.coolant = player_shot && remaster::addon_built(remaster::AddonId::Coolant);
    hit.bounce_penalty = player_shot && remaster::addon_built(remaster::AddonId::Bounce);
    hit.disc = player_shot && remaster::addon_built(remaster::AddonId::Disc);
    hit.yank = remaster::addon_yank_armed();
    hit.stagger = remaster::addon_stagger_left();
    hit.resonance = player_shot && remaster::addon_resonance_on();
    hit.mastery = remaster::addon_mastery_bonus();
    const remaster::OutgoingHitOut out = remaster::adjust_outgoing_hit(hit);
    remaster::addon_set_heavy(out.heavy_left);
    remaster::addon_store_chain(out.chain_left);
    remaster::addon_set_stagger(out.stagger_left);
    remaster::addon_set_yank(out.yank_left);
    const int extra = out.amount - drop;
    int next = current_hp - extra;
    if (next < 1) {
        next = 1;
    }
    if (next > 32767) {
        next = 32767;
    }
    MEM_H(0x6E, actor) = static_cast<int16_t>(next);
    remaster::addon_note_enemy_hit(next, out.amount);
    const uint32_t guest = static_cast<uint32_t>(actor);
    if (guest >= remaster::kEnemyPool) {
        const uint32_t delta = guest - remaster::kEnemyPool;
        if (delta % static_cast<uint32_t>(remaster::kEnemyStride) == 0) {
            const int slot = static_cast<int>(delta / static_cast<uint32_t>(remaster::kEnemyStride));
            const int header_byte = MEM_BU(0, actor);
            const uint32_t header_word = static_cast<uint32_t>(MEM_W(0, actor));
            if (slot >= 0 && slot < remaster::kEnemySlots && header_byte == 0x03) {
                remaster::addon_note_victim(slot, header_word);
            }
        }
    }
    remaster::addon_note_victim_pos(MEM_W(0x1C, actor), MEM_W(0x24, actor));
    if (out.zero_velocity) {
        MEM_H(0x44, actor) = 0;
        MEM_H(0x48, actor) = 0;
        if (hit.coolant) {
            remaster::addon_start_freeze();
            remaster::addon_feedback(static_cast<int>(remaster::AddonId::Coolant), remaster::kSeStop, "Coolant froze the target.");
        }
    }
    if (hit.mastery > 0 && out.amount > drop) {
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Mastery), remaster::kSeShot, "Weapon mastery hit.");
    }
    if (out.knockback != 0) {
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Resonance), remaster::kSeStop, "Resonance knockback.");
        int vel = MEM_H(0x48, actor) + out.knockback;
        if (vel > 32767) {
            vel = 32767;
        }
        if (vel < -32768) {
            vel = -32768;
        }
        MEM_H(0x48, actor) = static_cast<int16_t>(vel);
    }
}

void nudge_pickups(uint8_t* rdram, int32_t player) {
    if (!remaster::addon_built(remaster::AddonId::Magnet) || !guest_ram(player)) {
        return;
    }
    const int player_x = MEM_H(0x14, player);
    const int player_z = MEM_H(0x18, player);
    for (int slot = 0; slot < remaster::kPickupSlots; ++slot) {
        const int64_t drop = guest_at(remaster::kPickupPool + static_cast<uint32_t>(slot * remaster::kPickupStride));
        if (MEM_BU(remaster::kPickupTypeOff, drop) != remaster::kPickupDropType) {
            continue;
        }
        remaster::DropNudge nudge;
        nudge.drop_x = MEM_H(0x38, drop);
        nudge.drop_z = MEM_H(0x3C, drop);
        nudge.player_x = player_x;
        nudge.player_z = player_z;
        const remaster::DropNudgeOut moved = remaster::nudge_drop(nudge);
        MEM_H(0x38, drop) = static_cast<int16_t>(moved.x);
        MEM_H(0x3C, drop) = static_cast<int16_t>(moved.z);
        if (moved.x != nudge.drop_x || moved.z != nudge.drop_z) {
            remaster::addon_feedback(static_cast<int>(remaster::AddonId::Magnet), remaster::kSeZenny, "Zenny magnet is pulling a drop.");
            burst_known_effect(rdram, player_x, player_z);
        }
    }
}

void note_lock_on(uint8_t* rdram) {
    if (!remaster::addon_built(remaster::AddonId::Analyzer)) {
        return;
    }
    remaster::EnemySpot spots[remaster::kEnemySlots];
    read_enemy_spots(rdram, spots);
    const uint32_t id = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::kLockOnId)));
    int slot = remaster::lock_on_slot(id);
    if (slot < 0 || !spots[slot].live) {
        /* The game writes 0x8017B664 only when its own search finds a
         * candidate and both button halfwords 0x801D87C2 and 0x801D87C6
         * have bit 0x200. Scripted Z, R, and L leave the id at 0.
         * Fall back to the nearest live slot. */
        const int64_t player = guest_at(0x802049B0u);
        slot = remaster::nearest_other_enemy(
            spots, remaster::kEnemySlots, MEM_H(0x14, player) << 16, MEM_H(0x18, player) << 16, -1, nullptr, nullptr);
    }
    if (slot < 0) {
        remaster::addon_set_lock_hp(-1);
        return;
    }
    const int64_t actor = enemy_addr(slot);
    const int hp = MEM_H(0x6E, actor);
    const int header = MEM_BU(0, actor);
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::kEnemyLiveMask)));
    const bool armed = (mask & (0x80000000u >> slot)) != 0;
    /* HP 0, a non-03 class, or a clear mask bit is the same as no lock. */
    if (hp <= 0 || header != 0x03 || !armed) {
        remaster::addon_set_lock_hp(-1);
        return;
    }
    remaster::addon_set_lock_hp(hp);
}

} // namespace

extern "C" void remaster_note_player(uint8_t* rdram, recomp_context* ctx) {
    remember_player(rdram, _arg<0, s32>(rdram, ctx));
}

extern "C" void remaster_note_player_ctx(uint8_t* rdram, recomp_context* ctx) {
    remember_player(rdram, static_cast<int32_t>(ctx->r4));
}

/* func_8006FC34 loads yaw at +0x56 and the turn offset at +0x116, subtracts,
 * calls the position integrator, then restores the yaw. Its arguments are the
 * local step already copied from spd. Adding to them happens before that
 * integrator, and Obj_map_push_out still compares the result with old. */
extern "C" void remaster_player_motion(uint8_t* rdram, recomp_context* ctx) {
    const int32_t object = static_cast<int32_t>(ctx->r4);
    if (static_cast<uint32_t>(object) != 0x802049B0u) {
        return;
    }
    const bool allowed = !control_blocked(rdram, object);
    const remaster::LocalBoost boost = remaster::take_local_boost(allowed);
    if (boost.add_x == 0 && boost.add_z == 0) {
        return;
    }
    const int x = static_cast<int>(static_cast<int16_t>(ctx->r5));
    const int z = static_cast<int>(static_cast<int16_t>(ctx->r7));
    int next_x = x;
    int next_z = z;
    remaster::cap_local_boost(x, z, boost.add_x, boost.add_z, 0x18, next_x, next_z);
    ctx->r5 = static_cast<gpr>(static_cast<int64_t>(static_cast<int16_t>(next_x)));
    ctx->r7 = static_cast<gpr>(static_cast<int64_t>(static_cast<int16_t>(next_z)));
    MEM_H(0x44, object) = static_cast<int16_t>(next_x);
    MEM_H(0x48, object) = static_cast<int16_t>(next_z);
    if (boost.sound_id != 0) {
        play_game_se(rdram, static_cast<uint32_t>(boost.sound_id), 0, 0);
    }
}

extern "C" void remaster_scale_damage(uint8_t* rdram, recomp_context* ctx) {
    const int32_t player = g_player_guest.load();
    const int32_t victim = static_cast<int32_t>(ctx->r16);
    const int32_t amount = static_cast<int32_t>(ctx->r17);
    const bool known = guest_ram(player);
    const bool is_player = known && victim == player;
    if (is_player && g_scaled_hit && victim == g_scaled_victim && player == g_scaled_player && amount == g_scaled_amount) {
        return;
    }
    if (!is_player) {
        return;
    }
    int adjusted = amount;
    {
        std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
        adjusted = remaster::addons::on_hurt(victim, true, amount);
    }
    int scaled = remaster::scale_damage_amount(true, true, adjusted);
    if (amount > 0 && scaled > amount) {
        scaled = amount;
    }
    g_scaled_victim = victim;
    g_scaled_player = player;
    remaster::OutgoingHit hit;
    hit.amount = scaled;
    hit.victim_is_player = true;
    hit.decoy = remaster::addon_decoy_ticks() > 0;
    const remaster::OutgoingHitOut out = remaster::adjust_outgoing_hit(hit);
    g_scaled_amount = out.amount;
    g_scaled_hit = true;
    ctx->r17 = static_cast<gpr>(static_cast<int64_t>(out.amount));
}

extern "C" void remaster_enemy_pool(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    const int area = MEM_BU(0, guest_at(remaster::kAreaGuest));
    const int room = MEM_BU(0, guest_at(remaster::kEntranceGuest));
    if (area != pool_area || room != pool_room) {
        pool_area = area;
        pool_room = room;
        for (int slot = 0; slot < remaster::kEnemySlots; ++slot) {
            seen_enemy_hp[slot] = false;
            prev_enemy_header[slot] = 0;
        }
    }
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::kEnemyLiveMask)));
    for (int slot = 0; slot < remaster::kEnemySlots; ++slot) {
        const int64_t actor = enemy_addr(slot);
        const int header = MEM_BU(0, actor);
        const uint32_t header_word = static_cast<uint32_t>(MEM_W(0, actor));
        if (!enemy_live(mask, slot, header) || header != 0x03) {
            seen_enemy_hp[slot] = false;
            prev_enemy_header[slot] = 0;
            continue;
        }
        int hp_now = MEM_H(0x6E, actor);
        if (!seen_enemy_hp[slot] || prev_enemy_header[slot] != header_word) {
            prev_enemy_header[slot] = header_word;
            prev_enemy_hp[slot] = hp_now;
            seen_enemy_hp[slot] = true;
            continue;
        }
        if (hp_now <= 0) {
            if (prev_enemy_hp[slot] > 0) {
                std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
                remaster::addons::note_fighter_defeated(prev_enemy_hp[slot]);
            }
            prev_enemy_hp[slot] = hp_now;
            prev_enemy_header[slot] = header_word;
            seen_enemy_hp[slot] = true;
            continue;
        }
        if (hp_now < prev_enemy_hp[slot]) {
            const int dropped = prev_enemy_hp[slot] - hp_now;
            apply_enemy_drop(rdram, static_cast<int32_t>(actor), dropped);
            hp_now = MEM_H(0x6E, actor);
            {
                std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
                const remaster::addons::EliteApply elite = remaster::addons::apply_elite_hit(area, prev_enemy_hp[slot], dropped);
                if (elite.used && elite.blocked) {
                    MEM_H(0x6E, actor) = static_cast<int16_t>(prev_enemy_hp[slot]);
                    hp_now = prev_enemy_hp[slot];
                }
                const int32_t player = static_cast<int32_t>(remaster::kPlayerGuest);
                remaster::addons::note_range_score_hit(MEM_BU(0x170, player), dropped);
            }
            burst_known_effect(rdram, MEM_H(0x14, actor), MEM_H(0x18, actor));
        }
        prev_enemy_hp[slot] = hp_now;
        prev_enemy_header[slot] = header_word;
        seen_enemy_hp[slot] = true;
    }
}

extern "C" void remaster_retarget_player(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    if (!remaster::addon_retarget_active()) {
        return;
    }
    const gpr player_pos = static_cast<gpr>(static_cast<int64_t>(static_cast<int32_t>(remaster::kPlayerPos16)));
    const gpr decoy = static_cast<gpr>(static_cast<int64_t>(static_cast<int32_t>(remaster::kDecoyPosGuest)));
    if (static_cast<int32_t>(ctx->r4) == static_cast<int32_t>(player_pos)) {
        ctx->r4 = decoy;
    }
    if (static_cast<int32_t>(ctx->r5) == static_cast<int32_t>(player_pos)) {
        ctx->r5 = decoy;
    }
    if (static_cast<int32_t>(ctx->r6) == static_cast<int32_t>(player_pos)) {
        ctx->r6 = decoy;
    }
}

extern "C" void remaster_shot_spawn(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    remaster::ShotSpawn in;
    in.half = static_cast<int>(ctx->r2);
    in.charge_built = remaster::addon_charge_built();
    in.charge_meter = remaster::addon_charge_meter();
    in.locked = remaster::addon_buster_locked();
    const remaster::ShotSpawnOut out = remaster::adjust_shot_spawn(in);
    ctx->r2 = static_cast<gpr>(out.half);
    remaster::addon_set_charge_meter(out.charge_meter);
    if (out.locked) {
        const int32_t shot = static_cast<int32_t>(ctx->r17);
        if (static_cast<uint32_t>(shot) >= 0x80000000u && static_cast<uint32_t>(shot) < 0x80800000u) {
            MEM_B(0x3, shot) = static_cast<int8_t>(0x80);
        }
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Overclock), remaster::kSeStop, "Buster overheated.");
    }
    if (out.heavy) {
        remaster::addon_set_heavy(true);
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Charge), remaster::kSeShot, "Charge shot.");
        const int32_t heavy_shot = static_cast<int32_t>(ctx->r17);
        if (static_cast<uint32_t>(heavy_shot) >= 0x80000000u && static_cast<uint32_t>(heavy_shot) < 0x80800000u) {
            burst_known_effect(rdram, MEM_H(0x14, heavy_shot), MEM_H(0x18, heavy_shot));
        }
    }
    if (out.zero_rapid) {
        const int64_t rapid = static_cast<int64_t>(static_cast<int32_t>(remaster::kPartByteGuest + 1u));
        MEM_BU(0, rapid) = 0;
    }
    if (remaster::addon_take_plant()) {
        const int32_t shot = static_cast<int32_t>(ctx->r17);
        if (static_cast<uint32_t>(shot) >= 0x80000000u && static_cast<uint32_t>(shot) < 0x80800000u) {
            MEM_B(0x9, shot) = 8;
            MEM_H(0x44, shot) = 0;
            MEM_H(0x48, shot) = 0;
        }
    } else if (remaster::addon_built(remaster::AddonId::Coolant)) {
        const int32_t shot = static_cast<int32_t>(ctx->r17);
        if (static_cast<uint32_t>(shot) >= 0x80000000u && static_cast<uint32_t>(shot) < 0x80800000u) {
            auto stretch = [](int value) {
                value *= 2;
                if (value > 32767) {
                    value = 32767;
                }
                if (value < -32768) {
                    value = -32768;
                }
                return static_cast<int16_t>(value);
            };
            MEM_H(0x44, shot) = stretch(MEM_H(0x44, shot));
            MEM_H(0x48, shot) = stretch(MEM_H(0x48, shot));
        }
    }
}

extern "C" void remaster_shot_hit(uint8_t* rdram, recomp_context* ctx) {
    const int32_t shot = static_cast<int32_t>(ctx->r17);
    if (static_cast<uint32_t>(shot) < 0x80000000u || static_cast<uint32_t>(shot) >= 0x80800000u) {
        return;
    }
    remaster::addon_note_player_shot();
    remaster::PlantTick plant;
    plant.lives = MEM_B(0x9, shot);
    plant.alive = static_cast<int>(ctx->r2);
    const remaster::PlantTickOut planted = remaster::plant_shot_tick(plant);
    if (planted.keep) {
        ctx->r2 = 0;
        MEM_B(0x3, shot) = 0;
        MEM_B(0x9, shot) = static_cast<int8_t>(planted.lives);
        MEM_H(0x44, shot) = 0;
        MEM_H(0x48, shot) = 0;
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Sentry), remaster::kSeShot, "Sentry pod is holding.");
        burst_known_effect(rdram, MEM_H(0x14, shot), MEM_H(0x18, shot));
        return;
    }
    remaster::ShotHit in;
    in.alive = static_cast<int>(ctx->r2);
    in.tag = MEM_B(0xB, shot);
    in.vel_x = MEM_H(0x44, shot);
    in.vel_z = MEM_H(0x48, shot);
    in.pierce = remaster::addon_built(remaster::AddonId::Pierce);
    in.bounce = remaster::addon_built(remaster::AddonId::Bounce);
    in.arc = remaster::addon_built(remaster::AddonId::Arc);
    in.disc = remaster::addon_built(remaster::AddonId::Disc);
    const remaster::ShotHitOut out = remaster::adjust_shot_hit(in);
    if (!out.keep) {
        return;
    }
    if (in.pierce && (in.tag & 1) == 0) {
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Pierce), remaster::kSeShot, "Piercing shot.");
    } else if (in.disc && ((in.tag >> 3) & 7) < 3) {
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Disc), remaster::kSeShot, "Ricochet disc.");
    } else if (in.bounce && (in.tag & 2) == 0) {
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Bounce), remaster::kSeShot, "Bounce lens.");
    } else if (in.arc && (in.tag & 4) == 0) {
        remaster::addon_feedback(static_cast<int>(remaster::AddonId::Arc), remaster::kSeShot, "Arc chain.");
    }
    burst_known_effect(rdram, MEM_H(0x14, shot), MEM_H(0x18, shot));
    ctx->r2 = 0;
    MEM_B(0x3, shot) = 0;
    MEM_B(0xB, shot) = static_cast<int8_t>(out.tag);
    int vel_x = out.vel_x;
    int vel_z = out.vel_z;
    if (out.chain) {
        remaster::ShotSeek seek;
        seek.seek = true;
        seek.vel_x = vel_x;
        seek.vel_z = vel_z;
        seek.from_x = MEM_W(0x1C, shot);
        seek.from_z = MEM_W(0x24, shot);
        remaster::EnemySpot spots[remaster::kEnemySlots];
        read_enemy_spots(rdram, spots);
        /* The enemy nearest the shot is the one just hit. Steer toward the
         * next live slot. Lock-on is not part of this. */
        const int hit_slot = remaster::nearest_other_enemy(
            spots, remaster::kEnemySlots, seek.from_x, seek.from_z, -1, nullptr, nullptr);
        int chain_x = 0;
        int chain_z = 0;
        const int chain_slot = remaster::nearest_other_enemy(
            spots, remaster::kEnemySlots, seek.from_x, seek.from_z, hit_slot, &chain_x, &chain_z);
        if (chain_slot >= 0) {
            seek.to_x = chain_x;
            seek.to_z = chain_z;
        }
        const remaster::ShotSeekOut steered = remaster::steer_shot(seek);
        vel_x = steered.vel_x;
        vel_z = steered.vel_z;
    }
    MEM_H(0x44, shot) = static_cast<int16_t>(vel_x);
    MEM_H(0x48, shot) = static_cast<int16_t>(vel_z);
    if (out.chain) {
        remaster::addon_set_chain(true);
    }
}

bool vault_door_gates(uint8_t* rdram);

extern "C" void remaster_scene_reload(uint8_t* rdram, recomp_context* ctx) {
    if (!remaster::addon_request_scene_reload()) {
        return;
    }
    /* Same gates as a vault door: no cutscene, fade, or pause. Leave the
     * request armed when the game is not ready to reload. */
    if (!vault_door_gates(rdram)) {
        return;
    }
    if (!remaster::addon_take_scene_reload()) {
        return;
    }
    /* Loaded-area halfword is r2. Area is r16. A mismatch takes the game's
     * own reload path. The area byte is left as the ruin the player is in. */
    ctx->r2 = ctx->r16 + 1;
}

namespace {

bool addon_flag_set(uint8_t* rdram, int id) {
    const uint32_t addr = remaster::addons::kFlagGuest + static_cast<uint32_t>(id >> 3);
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (id & 7));
    return (MEM_BU(0, guest_at(addr)) & mask) != 0;
}

void place_enemy(uint8_t* rdram, int slot, int x, int y, int z) {
    if (slot < 0 || slot >= remaster::addons::kEnemySlots) return;
    const uint32_t actor = remaster::addons::kEnemyPool + static_cast<uint32_t>(slot) * remaster::addons::kEnemyStride;
    const int64_t guest = guest_at(actor);
    MEM_W(remaster::addons::kActorPosX, guest) = x;
    MEM_W(remaster::addons::kActorPosY, guest) = y;
    MEM_W(remaster::addons::kActorPosZ, guest) = z;
    /* Integer copy documented beside the 16.16 position. */
    MEM_H(remaster::addons::kActorIntX, guest) = static_cast<int16_t>(x >> 16);
    MEM_H(remaster::addons::kActorIntY, guest) = static_cast<int16_t>(y >> 16);
    MEM_H(remaster::addons::kActorIntZ, guest) = static_cast<int16_t>(z >> 16);
}

int64_t enemy_guest(int slot) {
    return guest_at(remaster::addons::kEnemyPool + static_cast<uint32_t>(slot) * remaster::addons::kEnemyStride);
}

#if MM64R_ADDON_B_EXPERIMENTS
void set_enemy_live(uint8_t* rdram, int slot, bool on) {
    const uint32_t bit = 0x80000000u >> slot;
    const int64_t at = guest_at(remaster::addons::kEnemyLiveMask);
    uint32_t mask = static_cast<uint32_t>(MEM_W(0, at));
    mask = on ? (mask | bit) : (mask & ~bit);
    MEM_W(0, at) = static_cast<int32_t>(mask);
}

constexpr int kSlotWords = static_cast<int>(remaster::addons::kEnemyStride / 4u);

int free_enemy_slot(uint8_t* rdram) {
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::addons::kEnemyLiveMask)));
    for (int i = 0; i < remaster::addons::kEnemySlots; i++) {
        if ((mask & (0x80000000u >> i)) == 0) return i;
    }
    return -1;
}
#endif

/* Nearest class-0x03 fighter within 1536 units of the chest. */
int room_fighter_near(uint8_t* rdram, int x, int y, int z) {
    const int64_t limit = static_cast<int64_t>(1536) << 16;
    const int64_t limit2 = limit * limit;
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::addons::kEnemyLiveMask)));
    int best = -1;
    int64_t best2 = 0;
    for (int slot = 0; slot < remaster::addons::kEnemySlots; slot++) {
        if (!remaster::addons::enemy_live(mask, slot)) continue;
        const int64_t actor = enemy_guest(slot);
        const uint32_t header = static_cast<uint32_t>(MEM_W(0, actor));
        if (!remaster::addons::actor_header_dispatches(header)) continue;
        if (MEM_H(0x6E, actor) <= 0) continue;
        const int64_t dx = static_cast<int64_t>(MEM_W(remaster::addons::kActorPosX, actor)) - x;
        const int64_t dy = static_cast<int64_t>(MEM_W(remaster::addons::kActorPosY, actor)) - y;
        const int64_t dz = static_cast<int64_t>(MEM_W(remaster::addons::kActorPosZ, actor)) - z;
        const int64_t dist2 = dx * dx + dy * dy + dz * dz;
        if (dist2 > limit2) continue;
        if (best < 0 || dist2 < best2) {
            best = slot;
            best2 = dist2;
        }
    }
    return best;
}

/* A class-0x03 slot the current room is already updating. */
int room_fighter_source(uint8_t* rdram) {
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::addons::kEnemyLiveMask)));
    for (int slot = 0; slot < remaster::addons::kEnemySlots; slot++) {
        if (!remaster::addons::enemy_live(mask, slot)) continue;
        const uint32_t header = static_cast<uint32_t>(MEM_W(0, enemy_guest(slot)));
        if (!remaster::addons::actor_header_dispatches(header)) continue;
        if (MEM_H(0x6E, enemy_guest(slot)) > 0) return slot;
    }
    return -1;
}

/* Duplicate that slot, then set the live bit. A blank or class-1 slot is never
 * marked live. func_8004EEAC's header 00200000 has no update function. */
#if MM64R_ADDON_B_EXPERIMENTS
int duplicate_room_fighter(uint8_t* rdram) {
    const int src = room_fighter_source(rdram);
    const int dst = free_enemy_slot(rdram);
    if (src < 0 || dst < 0 || src == dst) return -1;
    const uint32_t src_base = remaster::addons::kEnemyPool + static_cast<uint32_t>(src) * remaster::addons::kEnemyStride;
    const uint32_t dst_base = remaster::addons::kEnemyPool + static_cast<uint32_t>(dst) * remaster::addons::kEnemyStride;
    const int64_t from = enemy_guest(src);
    const int64_t actor = enemy_guest(dst);
    for (int i = 0; i < kSlotWords; i++) {
        uint32_t word = static_cast<uint32_t>(MEM_W(i * 4, from));
        if (word >= src_base && word < src_base + remaster::addons::kEnemyStride) {
            word = dst_base + (word - src_base);
        }
        MEM_W(i * 4, actor) = static_cast<int32_t>(word);
    }
    const uint32_t header = static_cast<uint32_t>(MEM_W(0, actor));
    if (!remaster::addons::actor_header_dispatches(header)) {
        for (int i = 0; i < kSlotWords; i++) MEM_W(i * 4, actor) = 0;
        return -1;
    }
    set_enemy_live(rdram, dst, true);
    return dst;
}
#endif

uint32_t fighters_now(uint8_t* rdram) {
    const uint32_t raw = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::addons::kEnemyLiveMask)));
    int hp[remaster::addons::kEnemySlots];
    int type[remaster::addons::kEnemySlots];
    for (int slot = 0; slot < remaster::addons::kEnemySlots; slot++) {
        hp[slot] = 0;
        type[slot] = 0;
        if (!remaster::addons::enemy_live(raw, slot)) continue;
        hp[slot] = MEM_H(0x6E, enemy_guest(slot));
        type[slot] = MEM_BU(0, enemy_guest(slot));
    }
    return remaster::addons::fighter_slots(raw, hp, type, remaster::addons::kEnemySlots);
}

struct ActorTag {
    int slot = -1;
    uint32_t header = 0;
    int area = -1;
    int room = -1;
    bool raised = false;
};

ActorTag g_mimic_tag;

void drop_tag(ActorTag& tag) { tag = {}; }

void refresh_tag(uint8_t* rdram, ActorTag& tag, int area, int room) {
    if (tag.slot < 0) return;
    if (tag.area != area || tag.room != room) {
        drop_tag(tag);
        return;
    }
    const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::addons::kEnemyLiveMask)));
    if (!remaster::addons::enemy_live(mask, tag.slot)) {
        drop_tag(tag);
        return;
    }
    const uint32_t header = static_cast<uint32_t>(MEM_W(0, enemy_guest(tag.slot)));
    const int cls = static_cast<int>((header >> 24) & 0xffu);
    if (cls != remaster::addons::kSlotClassFighter || header != tag.header) drop_tag(tag);
}

bool move_room_fighter(uint8_t* rdram, ActorTag& tag, int area, int room, int x, int y, int z, int extra_hp) {
    refresh_tag(rdram, tag, area, room);
    if (tag.raised && tag.slot >= 0) return true;
    const int slot = room_fighter_near(rdram, x, y, z);
    if (slot < 0) return false;
    const uint32_t header = static_cast<uint32_t>(MEM_W(0, enemy_guest(slot)));
    place_enemy(rdram, slot, x, y, z);
    if (!tag.raised) {
        int hp = MEM_H(0x6E, enemy_guest(slot)) + extra_hp;
        if (hp > 32767) hp = 32767;
        MEM_H(0x6E, enemy_guest(slot)) = static_cast<int16_t>(hp);
    }
    tag.slot = slot;
    tag.header = header;
    tag.area = area;
    tag.room = room;
    tag.raised = true;
    return true;
}

void addon_flag_raise(uint8_t* rdram, int id) {
    if (id < remaster::addons::kFlagLo || id > remaster::addons::kFlagHi) {
        return;
    }
    const uint32_t addr = remaster::addons::kFlagGuest + static_cast<uint32_t>(id >> 3);
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (id & 7));
    const int64_t guest = guest_at(addr);
    MEM_BU(0, guest) = static_cast<uint8_t>(MEM_BU(0, guest) | mask);
}

} // namespace

void sync_built_tools() {
    const remaster::tools::ToolHooks built = remaster::tools::tool_hooks();
    remaster::addons::note_built_tools(built.sonar, built.grapple, built.coolant, built.fusion);
}

int enemy_slot_of(int32_t actor) {
    const uint32_t addr = static_cast<uint32_t>(actor);
    const uint32_t pool = remaster::addons::kEnemyPool;
    const uint32_t stride = remaster::addons::kEnemyStride;
    if (addr < pool) return -1;
    const uint32_t off = addr - pool;
    if (stride == 0 || off / stride >= static_cast<uint32_t>(remaster::addons::kEnemySlots) || off % stride != 0) return -1;
    return static_cast<int>(off / stride);
}

/* MusStartEffect is func_8008AA50_65E50 (VRAM 0x8008AA50, size 0x80 in
 * MegaMan64RecompSyms). MusFxBankGetCurrent is func_8008B300_66700.
 * MusFxBankNumberOfEffects is func_8008B2E0_666E0. The effect index is a0. */
extern "C" void func_8008AA50_65E50(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_8008B300_66700(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_8008B2E0_666E0(uint8_t* rdram, recomp_context* ctx);
/* MusStartSong, func_8008A7D0_65BD0, size 0x30. a0 is the song address. */
extern "C" void func_8008A7D0_65BD0(uint8_t* rdram, recomp_context* ctx);

int32_t g_game_song = 0;
bool g_in_song = false;
int g_burst_slot = -1;
int g_burst_ttl = 0;

void age_effect_burst(uint8_t* rdram) {
    if (g_burst_ttl <= 0 || g_burst_slot < 0) return;
    g_burst_ttl -= 1;
    if (g_burst_ttl > 0) return;
    const int64_t actor = guest_at(remaster::kPickupPool + static_cast<uint32_t>(g_burst_slot * remaster::kPickupStride));
    for (int i = 0; i < remaster::kPickupStride / 4; i++) MEM_W(i * 4, actor) = 0;
    g_burst_slot = -1;
}

/* Copy a drop (type 0x87) or a live effect the room is already updating.
 * func_8004C270 calls D_801AF428[unk3] only when unk3 < 0x80, so a copied
 * drop does not enter that table. Internal pointers are retargeted the same
 * way the fighter copy rewrites words inside its slot. */
void burst_known_effect(uint8_t* rdram, int x, int z) {
    if (g_burst_ttl > 0) return;
    const int stride = remaster::kPickupStride;
    const int slots = remaster::kPickupSlots;
    int drop = -1;
    int effect = -1;
    for (int i = 0; i < slots; i++) {
        const int64_t actor = guest_at(remaster::kPickupPool + static_cast<uint32_t>(i * stride));
        const int func = MEM_B(0, actor);
        const int flag = MEM_BU(6, actor);
        const int kind = MEM_BU(2, actor);
        if (func == 0) continue;
        if (kind == remaster::kPickupDropType) {
            drop = i;
            break;
        }
        if (effect < 0 && (func & flag & 1) != 0 && kind > 0 && kind < 0x80) effect = i;
    }
    const int src = drop >= 0 ? drop : effect;
    if (src < 0) return;
    int dst = -1;
    for (int i = 0; i < slots; i++) {
        if (i == src) continue;
        const int64_t actor = guest_at(remaster::kPickupPool + static_cast<uint32_t>(i * stride));
        if (MEM_B(0, actor) == 0 && MEM_BU(6, actor) == 0) {
            dst = i;
            break;
        }
    }
    if (dst < 0) return;
    const uint32_t src_base = remaster::kPickupPool + static_cast<uint32_t>(src * stride);
    const uint32_t dst_base = remaster::kPickupPool + static_cast<uint32_t>(dst * stride);
    const int64_t from = guest_at(src_base);
    const int64_t actor = guest_at(dst_base);
    for (int i = 0; i < stride / 4; i++) {
        uint32_t word = static_cast<uint32_t>(MEM_W(i * 4, from));
        if (word >= src_base && word < src_base + static_cast<uint32_t>(stride)) {
            word = dst_base + (word - src_base);
        }
        MEM_W(i * 4, actor) = static_cast<int32_t>(word);
    }
    auto clamp16 = [](int value) {
        if (value > 32767) return 32767;
        if (value < -32768) return -32768;
        return value;
    };
    MEM_H(0x38, actor) = static_cast<int16_t>(clamp16(x));
    MEM_H(0x3C, actor) = static_cast<int16_t>(clamp16(z));
    g_burst_slot = dst;
    g_burst_ttl = 45;
}

void play_addon_se(uint8_t* rdram, recomp_context* ctx, int se) {
    if (ctx == nullptr || se < 0) {
        return;
    }
    recomp_context saved = *ctx;
    func_8008B300_66700(rdram, ctx);
    const int32_t bank = static_cast<int32_t>(ctx->r2);
    *ctx = saved;
    if (static_cast<uint32_t>(bank) < 0x80000000u || static_cast<uint32_t>(bank) >= 0x80800000u) {
        return;
    }
    saved = *ctx;
    ctx->r4 = static_cast<gpr>(static_cast<int64_t>(bank));
    func_8008B2E0_666E0(rdram, ctx);
    const int count = static_cast<int32_t>(ctx->r2);
    *ctx = saved;
    if (count <= 0 || se >= count) {
        return;
    }
    saved = *ctx;
    ctx->r4 = static_cast<gpr>(static_cast<int64_t>(se));
    func_8008AA50_65E50(rdram, ctx);
    *ctx = saved;
}

void replay_game_song(uint8_t* rdram, recomp_context* ctx) {
    if (ctx == nullptr || g_in_song) return;
    if (static_cast<uint32_t>(g_game_song) < 0x80000000u || static_cast<uint32_t>(g_game_song) >= 0x80800000u) return;
    g_in_song = true;
    recomp_context saved = *ctx;
    ctx->r4 = static_cast<gpr>(static_cast<int64_t>(g_game_song));
    func_8008A7D0_65BD0(rdram, ctx);
    *ctx = saved;
    g_in_song = false;
}

extern "C" void remaster_note_song(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    if (g_in_song || ctx == nullptr) return;
    const int32_t song = static_cast<int32_t>(ctx->r4);
    if (static_cast<uint32_t>(song) >= 0x80000000u && static_cast<uint32_t>(song) < 0x80800000u) {
        g_game_song = song;
    }
}

extern "C" void remaster_addons_on_player(uint8_t* rdram, recomp_context* ctx) {
    int pending_se = -1;
    bool replay = false;
    age_effect_burst(rdram);
    {
    std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
    remaster::addons::bind_save_key(remaster::save_file_identity());
    static uint64_t raised_sig = 0;
    static bool drop_tint = false;
    if (remaster::addons::take_flag_adopt()) {
        drop_tint = true;
        for (int id = remaster::addons::kFlagLo; id <= remaster::addons::kFlagHi; ++id) {
            if (addon_flag_set(rdram, id)) remaster::addons::adopt_saved_flag(id, true);
        }
        raised_sig = remaster::addons::current_flags().signature;
    }
    const int area = MEM_BU(0, guest_at(0x801BC438));
    const int entrance = MEM_BU(0, guest_at(0x801BC439));
    const int zenny = static_cast<uint16_t>(MEM_H(0, guest_at(0x801BC406)));
    const int frames = static_cast<uint16_t>(MEM_H(0, guest_at(0x801BC3F6)));
    remaster::addons::note_zenny(zenny);

    remaster::addons::NeighborView bits;
    bits.grapple = addon_flag_set(rdram, remaster::addons::kNeighborGrapple);
    bits.sonar = addon_flag_set(rdram, remaster::addons::kNeighborSonar);
    bits.coolant = addon_flag_set(rdram, remaster::addons::kNeighborCoolant);
    bits.fusion = addon_flag_set(rdram, remaster::addons::kNeighborFusion);
    bits.deep_gate = addon_flag_set(rdram, remaster::addons::kNeighborDeepGate);
    int marks = 0;
    for (int slot = 0; slot < 8; slot++) {
        if (addon_flag_set(rdram, remaster::addons::kNeighborSonarMark + slot)) {
            marks++;
        }
    }
    bits.sonar_marks = marks;
    sync_built_tools();
    remaster::addons::note_neighbor(bits);
    remaster::addons::note_underwater(area, entrance, bits.coolant || remaster::addons::tool_hooks().coolant);
    remaster::addons::on_world(area, entrance, frames);

    const int32_t player = static_cast<int32_t>(remaster::addons::kPlayerGuest);
    const int px = MEM_W(remaster::addons::kActorPosX, player);
    const int py = MEM_W(remaster::addons::kActorPosY, player);
    const int pz = MEM_W(remaster::addons::kActorPosZ, player);
    /* Just-pressed, held, and released action words. Not player+0x7C. */
    const auto pressed = static_cast<uint16_t>(MEM_H(0, guest_at(remaster::addons::kPlayerPressedGuest)));
    const auto held = static_cast<uint16_t>(MEM_H(0, guest_at(remaster::addons::kPlayerHeldGuest)));
    const auto released = static_cast<uint16_t>(MEM_H(0, guest_at(remaster::addons::kPlayerReleasedGuest)));
    remaster::addons::update_cast(remaster::addons::player_at_shore(area, entrance, px, py, pz), pressed, held, released, 1.0 / 60.0);
    remaster::addons::on_field_action(area, entrance, pressed);

    remaster::addons::EnemyMove moves[remaster::addons::kEnemySlots];
    const uint32_t fought = fighters_now(rdram);
    const int move_count = remaster::addons::take_mirror_plan(fought, moves, remaster::addons::kEnemySlots);
    for (int i = 0; i < move_count; i++) {
        place_enemy(rdram, moves[i].slot, moves[i].x, moves[i].y, moves[i].z);
    }
    if (move_count > 0) {
        remaster::addon_feedback(26, remaster::kSeMove, "Mirror ruins shifted a fighter.");
    }
    if (g_mimic_tag.slot >= 0) {
        const int slot = g_mimic_tag.slot;
        const uint32_t mask = static_cast<uint32_t>(MEM_W(0, guest_at(remaster::addons::kEnemyLiveMask)));
        const bool live = remaster::addons::enemy_live(mask, slot);
        const uint32_t header = live ? static_cast<uint32_t>(MEM_W(0, enemy_guest(slot))) : 0;
        const int hp = live ? MEM_H(0x6E, enemy_guest(slot)) : 1;
        if (live && header == g_mimic_tag.header && hp <= 0) {
            remaster::addons::note_mimic_kill();
            drop_tag(g_mimic_tag);
        } else {
            const int before = g_mimic_tag.slot;
            refresh_tag(rdram, g_mimic_tag, area, entrance);
            if (before >= 0 && g_mimic_tag.slot < 0) remaster::addons::note_mimic_alive(false);
        }
    }
#if MM64R_ADDON_B_EXPERIMENTS
    if ((pressed & remaster::addons::kFireButton) != 0 && g_mimic_tag.slot >= 0) {
        int hp = MEM_H(0x6E, enemy_guest(g_mimic_tag.slot));
        if (hp > 8) MEM_H(0x6E, enemy_guest(g_mimic_tag.slot)) = static_cast<int16_t>(hp - 8);
    }
#else
    (void)pressed;
#endif
    const int settled = remaster::addons::settle_zenny(zenny);
    if (settled != zenny) {
        MEM_H(0, guest_at(0x801BC406)) = static_cast<int16_t>(static_cast<uint16_t>(settled));
    }

    const remaster::addons::FlagSpan span = remaster::addons::current_flags();
    if (span.signature != raised_sig) {
        for (int i = 0; i < span.count; i++) addon_flag_raise(rdram, span.ids[i]);
        raised_sig = span.signature;
    }

    /* Fog colour is GfxContext +0x98 (0x80204888). The sky clear and the
     * widescreen margin fill read bgPrim at +0xA4 (0x80204894) and stay on
     * the game's colour. The tint fades back to the fog the game had. */
    struct TintHold {
        bool have_base = false;
        bool covered = false;
        int base_r = 0;
        int base_g = 0;
        int base_b = 0;
        int shown_r = 0;
        int shown_g = 0;
        int shown_b = 0;
    };
    static TintHold tint_hold;
    if (drop_tint) {
        tint_hold = {};
        drop_tint = false;
    }
    const remaster::addons::RgbTint tint = remaster::addons::scene_tint(!remaster::cutscene_active());
    auto step = [](int cur, int goal) {
        if (cur < goal) return std::min(goal, cur + 24);
        if (cur > goal) return std::max(goal, cur - 24);
        return cur;
    };
    if (tint.active) {
        if (!tint_hold.have_base) {
            tint_hold.base_r = MEM_BU(0, guest_at(remaster::addons::kSceneTintGuest));
            tint_hold.base_g = MEM_BU(0, guest_at(remaster::addons::kSceneTintGuest + 1));
            tint_hold.base_b = MEM_BU(0, guest_at(remaster::addons::kSceneTintGuest + 2));
            tint_hold.have_base = true;
        }
        tint_hold.shown_r = tint.r;
        tint_hold.shown_g = tint.g;
        tint_hold.shown_b = tint.b;
        tint_hold.covered = true;
    } else if (tint_hold.covered && tint_hold.have_base) {
        tint_hold.shown_r = step(tint_hold.shown_r, tint_hold.base_r);
        tint_hold.shown_g = step(tint_hold.shown_g, tint_hold.base_g);
        tint_hold.shown_b = step(tint_hold.shown_b, tint_hold.base_b);
        if (tint_hold.shown_r == tint_hold.base_r && tint_hold.shown_g == tint_hold.base_g && tint_hold.shown_b == tint_hold.base_b) {
            tint_hold.covered = false;
            tint_hold.have_base = false;
        }
    }
    if (tint_hold.covered) {
        MEM_BU(0, guest_at(remaster::addons::kSceneTintGuest)) = static_cast<uint8_t>(tint_hold.shown_r);
        MEM_BU(0, guest_at(remaster::addons::kSceneTintGuest + 1)) = static_cast<uint8_t>(tint_hold.shown_g);
        MEM_BU(0, guest_at(remaster::addons::kSceneTintGuest + 2)) = static_cast<uint8_t>(tint_hold.shown_b);
    }
    replay = remaster::addons::take_disc_replay();
    remaster::addon_feedback_take_se(pending_se);
    }
    if (replay) replay_game_song(rdram, ctx);
    if (pending_se >= 0) {
        play_addon_se(rdram, ctx, pending_se);
    }
}

extern "C" void remaster_note_boss_bar(uint8_t* rdram, recomp_context* ctx) {
    const int32_t bar = static_cast<int32_t>(ctx->r4);
    if (!guest_ram(bar)) {
        return;
    }
    const int32_t actor = MEM_W(0x20, bar);
    if (!guest_ram(actor)) {
        return;
    }
    int hp = MEM_H(0x6E, actor);
    const int slot = enemy_slot_of(actor);
    const uint32_t header = static_cast<uint32_t>(MEM_W(0, actor));
    {
        std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
        if (remaster::addons::custodian_buff_due(actor, hp, slot, header)) {
            int floor = remaster::addons::deep_gate_floor();
            if (floor < 10 || (floor % 10) != 0) floor = 10;
            const int buffed = remaster::addons::buff_existing_boss(hp, floor);
            if (buffed != hp) {
                hp = buffed;
                MEM_H(0x6E, actor) = static_cast<int16_t>(hp);
            }
            remaster::addons::note_custodian_buff(actor, slot, header);
            remaster::addon_feedback(30, remaster::kSeAlert, "The Custodian reinforced the boss.");
        }
    }
    int id = static_cast<int>((static_cast<uint32_t>(actor) >> 4) & 0x7fffu);
    if (id == 0) {
        id = 1;
    }
    remaster::note_actor_hp(id, hp);
}

extern "C" void remaster_scale_move(uint8_t* rdram, recomp_context* ctx) {
    const int32_t mover = static_cast<int32_t>(ctx->r4);
    const int32_t player = g_player_guest.load();
    if (mover != player && static_cast<uint32_t>(mover) != remaster::addons::kPlayerGuest) return;
    const int area = MEM_BU(0, guest_at(0x801BC438));
    const int room = MEM_BU(0, guest_at(0x801BC439));
    std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
    const bool gear = addon_flag_set(rdram, remaster::addons::kNeighborCoolant) || remaster::addons::tool_hooks().coolant;
    ctx->r5 = static_cast<gpr>(static_cast<int64_t>(remaster::addons::scale_axis(area, room, gear, static_cast<int32_t>(ctx->r5))));
    ctx->r6 = static_cast<gpr>(static_cast<int64_t>(remaster::addons::scale_axis(area, room, gear, static_cast<int32_t>(ctx->r6))));
    ctx->r7 = static_cast<gpr>(static_cast<int64_t>(remaster::addons::scale_axis(area, room, gear, static_cast<int32_t>(ctx->r7))));
}

extern "C" void remaster_chest_reward(uint8_t* rdram, recomp_context* ctx) {
    std::lock_guard<std::recursive_mutex> lock(remaster::addons::state_mutex());
    sync_built_tools();
    const int32_t regs[2] = {static_cast<int32_t>(ctx->r16), static_cast<int32_t>(ctx->r17)};
    int32_t chest = 0;
    int chest_id = -1;
    for (int32_t ptr : regs) {
        if (!guest_ram(ptr)) continue;
        if (MEM_BU(0, ptr) != remaster::addons::kChestClass) continue;
        const int id = static_cast<int>(static_cast<int8_t>(MEM_BU(0xC, ptr)));
        const int area = MEM_BU(0, guest_at(0x801BC438));
        const int room = MEM_BU(0, guest_at(0x801BC439));
        const remaster::addons::ChestResult result = remaster::addons::consider_chest(id, area, room);
        if (!result.fight) continue;
        chest = ptr;
        chest_id = id;
        break;
    }
    if (!guest_ram(chest) || chest_id < 0) return;
    if (remaster::addons::chest_site(chest_id) == nullptr) return;
    if (remaster::addons::mimic_reward_is_key_item()) return;
    const int area = MEM_BU(0, guest_at(0x801BC438));
    const int room = MEM_BU(0, guest_at(0x801BC439));
    const int x = MEM_W(remaster::addons::kActorPosX, chest);
    const int y = MEM_W(remaster::addons::kActorPosY, chest);
    const int z = MEM_W(remaster::addons::kActorPosZ, chest);
    const bool local = room_fighter_near(rdram, x, y, z) >= 0;
    if (remaster::addons::mimic_grants_reward(local)) return;
    if (!move_room_fighter(rdram, g_mimic_tag, area, room, x, y, z, 40)) return;
    /* Leave r5/r6 alone. 0x44B is not a key item, and its contents are not in
     * this tree, so the chest function pays the original reward. */
    remaster::addons::note_mimic_placed(g_mimic_tag.slot);
}

extern "C" void remaster_patch_flags(uint8_t* rdram, recomp_context* ctx) {
#ifdef MM64R_RESEARCH
    mm64r::note_rdram(rdram);
#else
    (void)rdram;
#endif
    _return(ctx, remaster::patch_flags());
}

extern "C" void remaster_fade_steps(uint8_t* rdram, recomp_context* ctx) {
    _return(ctx, remaster::fade_steps());
}

extern "C" void remaster_bilerp_mode(uint8_t* rdram, recomp_context* ctx) {
    _return(ctx, remaster::bilerp_mode());
}

/* Incremented once per rendered frame. The gauge gate reads it. A static
 * inside the recompiled gauge function does not keep its value. */
static int g_present_generation = 0;
static int g_life_gauge_generation = -1;

extern "C" void remaster_note_frame(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    (void)ctx;
    g_present_generation++;
}

extern "C" void remaster_begin_life_gauge(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    _return(ctx, life_gauge_accept_draw(g_present_generation, &g_life_gauge_generation));
}

int16_t read_swapped_s16(const void* pointer) {
    const auto addr = reinterpret_cast<uintptr_t>(pointer) ^ static_cast<uintptr_t>(2);
    int16_t value = 0;
    std::memcpy(&value, reinterpret_cast<const void*>(addr), sizeof(value));
    return value;
}

void write_swapped_s16(void* pointer, int16_t value) {
    const auto addr = reinterpret_cast<uintptr_t>(pointer) ^ static_cast<uintptr_t>(2);
    std::memcpy(reinterpret_cast<void*>(addr), &value, sizeof(value));
}

extern "C" void remaster_adjust_fog(uint8_t* rdram, recomp_context* ctx) {
    s16* start = _arg<0, s16*>(rdram, ctx);
    s16* end = _arg<1, s16*>(rdram, ctx);
    if (start == nullptr || end == nullptr) {
        return;
    }
    /* Guest halfwords are stored at address^2. A plain load reads the neighbor. */
    int16_t fog_start = read_swapped_s16(start);
    int16_t fog_end = read_swapped_s16(end);
    remaster::adjust_fog(fog_start, fog_end);
    remaster::addon_feedback_edge(
        static_cast<int>(remaster::AddonId::Lantern), remaster::kSeAlert,
        "Digger's Lantern pushes the fog.", remaster::lantern_fog_bonus() > 0);
    if (fog_end <= fog_start) {
        fog_end = static_cast<int16_t>(fog_start == 32767 ? fog_start : fog_start + 1);
    }
    write_swapped_s16(start, fog_start);
    write_swapped_s16(end, fog_end);
}

extern "C" void remaster_scale_projection(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    (void)ctx;
    /* RT64 Expand already widens the view. Scaling the guest matrix on top of
     * that was not verified, so resonance zoom is not applied here either. */
}

void sync_weapon_page(uint8_t* rdram) {
    /* The weapons list is moji task 1 (0x801D8934). sel_71 is the highlighted
     * row and the name logo (item + 9, so 0 is Normal Arm). The status popup
     * is task 0 and the list command sets the cursor back to 0 when it
     * starts, which is after the popup, so this runs every frame the page
     * is up. The render hook calls it too: the pause menu does not tick
     * the player. */
    static bool user = false;
    static int prev = -1;
    bool page = false;
    int list = 1;
    for (int slot = 0; slot < 5; ++slot) {
        const int64_t work = static_cast<int64_t>(static_cast<int32_t>(0x801D8870u + static_cast<uint32_t>(slot) * 0xC4u));
        const int mes = MEM_HU(0xC2, work);
        if (!remaster::weapon_page_message(mes)) {
            continue;
        }
        page = true;
        if (mes == 0x2F) {
            list = slot;
        }
    }
    const int64_t menu = static_cast<int64_t>(static_cast<int32_t>(0x801D8870u + static_cast<uint32_t>(list) * 0xC4u));
    const int sel = MEM_BU(0x71, menu);
    const int equipped = MEM_BU(0x170, static_cast<int64_t>(static_cast<int32_t>(0x802049B0u)));
    const remaster::WeaponPageStep step = remaster::step_weapon_page(page, sel, equipped, user, prev);
    user = step.user;
    prev = step.prev;
    if (!step.write) {
        return;
    }
    MEM_BU(0x71, menu) = static_cast<uint8_t>(step.cursor);
    MEM_BU(0x79, menu) = static_cast<uint8_t>(step.cursor);
}

extern "C" void remaster_set_cutscene_active(uint8_t* rdram, recomp_context* ctx) {
    remaster::set_cutscene_active(_arg<0, s32>(rdram, ctx) != 0);
    sync_weapon_page(rdram);
}

extern "C" void remaster_consume_cutscene_skip(uint8_t* rdram, recomp_context* ctx) {
    _return(ctx, remaster::consume_cutscene_skip() ? 1 : 0);
}

extern "C" void remaster_text_pointer(uint8_t* rdram, recomp_context* ctx) {
    /* v0 already points one byte past the glyph this tick revealed. */
    const int32_t pointer = static_cast<int32_t>(ctx->r2);
    uint8_t upcoming[2] = {};
    int count = 0;
    for (int i = 0; i < 2; i++) {
        const int32_t at = pointer + i;
        const uint32_t guest = static_cast<uint32_t>(at);
        if (guest < 0x80000000u || guest >= 0x80800000u) {
            break;
        }
        upcoming[i] = MEM_BU(0, static_cast<int64_t>(static_cast<int32_t>(at)));
        if (upcoming[i] == 0) {
            break;
        }
        count++;
    }
    ctx->r2 = static_cast<gpr>(static_cast<int64_t>(static_cast<int32_t>(pointer + remaster::dialogue_extra_advance(upcoming, count))));
}

void shrink_wait(recomp_context* ctx, int floor_at) {
    int32_t value = static_cast<int32_t>(ctx->r2);
    if (value < 0) {
        value = 0;
    }
    int cut = 0;
    switch (remaster::text_speed()) {
    case remaster::TextSpeed::Normal:
        cut = 0;
        break;
    case remaster::TextSpeed::Instant:
        cut = value;
        break;
    case remaster::TextSpeed::Fast:
    default:
        cut = 2;
        break;
    }
    if (cut > value) {
        cut = value;
    }
    int result = value - cut;
    if (result < floor_at) {
        result = floor_at;
    }
    ctx->r2 = static_cast<gpr>(static_cast<uint32_t>(result));
}

extern "C" void remaster_shrink_wait(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    /* 0xA4 already subtracted 1 before this store. Zero is a finished wait. */
    shrink_wait(ctx, 0);
}

extern "C" void remaster_shrink_wait_pre(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    /* The next instruction subtracts 1. Leaving 1 makes that land on 0. */
    shrink_wait(ctx, 1);
}

extern "C" void remaster_play_voice(uint8_t* rdram, recomp_context* ctx) {
    _return(ctx, remaster::play_voice(_arg<0, s32>(rdram, ctx)) ? 1 : 0);
}

bool vault_door_gates(uint8_t* rdram) {
    if (MEM_BU(0, guest_at(0x801BC3E8u)) != 3 || MEM_BU(0, guest_at(0x801BC3E9u)) != 2) {
        return false;
    }
    if (MEM_B(0, guest_at(0x802047CCu)) != 0) {
        return false;
    }
    if (MEM_H(0, guest_at(0x801FF39Au)) != 0) {
        return false;
    }
    if ((static_cast<uint32_t>(MEM_W(0, guest_at(0x80203FF0u))) & 0x0F000000u) != 0) {
        return false;
    }
    if (MEM_BU(0, guest_at(0x801BC5B0u)) != 0) {
        return false;
    }
    const int64_t player = guest_at(0x802049B0u);
    if (MEM_H(0x6E, player) < 0 || MEM_BU(0xBD, player) != 0 || MEM_BU(0x08, player) != 1) {
        return false;
    }
    return true;
}

extern "C" void remaster_apply_vault_door(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    remaster::VaultDoor door;
    if (!remaster::addon_peek_vault_door(door)) {
        return;
    }
    /* One chance. A request that cannot be written this entry is dropped,
     * so a later room does not inherit it. */
    if (remaster::addon_vault_door_expired() || !vault_door_gates(rdram)) {
        remaster::addon_clear_vault_door();
        remaster::addon_note_vault_dropped();
        return;
    }
    const int64_t base = guest_at(0x802047C0u);
    MEM_H(0, base) = static_cast<int16_t>(door.x);
    MEM_H(2, base) = static_cast<int16_t>(door.y);
    MEM_H(4, base) = static_cast<int16_t>(door.z);
    MEM_H(6, base) = static_cast<int16_t>(door.yaw);
    MEM_HU(0xA, base) = static_cast<uint16_t>(door.yaw);
    MEM_B(0, guest_at(0x802047CDu)) = 0;
    MEM_B(0, guest_at(0x802047CEu)) = static_cast<int8_t>(door.area);
    MEM_B(0, guest_at(0x802047CFu)) = static_cast<int8_t>(door.room);
    MEM_B(0, guest_at(0x802047D0u)) = 2;
    MEM_B(0, guest_at(0x802047D1u)) = static_cast<int8_t>(0x15);
    MEM_B(0, guest_at(0x802047CCu)) = 2;
    remaster::addon_note_vault_sent();
    remaster::addon_clear_vault_door();
}

#ifndef MM64R_RESEARCH
extern "C" void remaster_warp_pad(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    (void)ctx;
}
extern "C" void remaster_warp_frame(uint8_t* rdram, recomp_context* ctx) {
    remaster_apply_vault_door(rdram, ctx);
}
extern "C" void remaster_warp_flag_test(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    (void)ctx;
}
extern "C" void remaster_warp_flag_set(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    (void)ctx;
}
#endif

static int64_t moji_work(int32_t arg) {
    if (arg >= 0 && arg < 5) {
        return static_cast<int64_t>(static_cast<int32_t>(0x801D8870u + static_cast<uint32_t>(arg) * 0xC4u));
    }
    const uint32_t guest = static_cast<uint32_t>(arg);
    if (guest >= 0x80000000u && guest < 0x80800000u) {
        return static_cast<int64_t>(arg);
    }
    return 0;
}

extern "C" void remaster_xa_line(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    /* Voice id handler is opcode 0x8F, func_80062338, and no other slot.
     * func_80061838 at 0x800619BC loads the opcode, and when it is >= 0x84
     * subtracts 0x84 (0x800619C8) and jalr's one pointer from 0x800B07BC
     * (0x80061A80..0x80061A98). 0xD7 is func_800660C0 and 0xDD is func_800667C4.
     * Those add 5 to +0x6C and never load the next bytes, and this jalr does
     * not call both for one opcode.
     * func_80062338 reads the id only while flags bit 0x01000000 is clear
     * (0x8006234C). The bytes at +1 are little-endian, same as PS1 get_le32
     * in func_800548C4:
     *   80062364 lbu v0, 2(a0) / 80062368 lbu a1, 1(a0)
     *   8006236C lbu v1, 3(a0) / 80062370 lbu a0, 4(a0)
     *   sll 8, addu, sll 16, addu, sll 24, addu -> a0 for jal func_80036B1C.
     * That is the only jal to func_80036B1C. Opcode 0xA4 (func_8006331C)
     * uses the same lbu-then-shift shape for its 16-bit payload, not lhu. */
    const int64_t work = moji_work(static_cast<int32_t>(ctx->r4));
    if (work == 0) {
        return;
    }
    const uint32_t flags = static_cast<uint32_t>(MEM_W(0, work));
    if ((flags & 0x01000000u) != 0) {
        return;
    }
    const int32_t pointer = MEM_W(0x6C, work);
    const uint32_t guest = static_cast<uint32_t>(pointer);
    if (guest < 0x80000000u || guest >= 0x80800000u) {
        return;
    }
    const uint8_t opcode = static_cast<uint8_t>(MEM_BU(0, static_cast<int64_t>(static_cast<int32_t>(pointer))));
    if (opcode != remaster::kDialogueVoiceOpcode || !remaster::xa_dialogue_pointer_ok(guest, opcode)) {
        return;
    }
    uint8_t bytes[4];
    for (int i = 0; i < 4; i++) {
        bytes[i] = static_cast<uint8_t>(MEM_BU(1 + i, static_cast<int64_t>(static_cast<int32_t>(pointer))));
    }
    const uint32_t id = remaster::xa_id_from_bytes(bytes, remaster::kDialogueVoiceIdBigEndian);
    remaster::play_dialogue_id(id);
}

extern "C" void remaster_xa_stop(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    (void)ctx;
    remaster::stop_voice();
}
