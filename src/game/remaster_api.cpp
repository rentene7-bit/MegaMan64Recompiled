#include "play_gate.h"
#include "recomp.h"
#include "librecomp/helpers.hpp"
#include "recomp_ui.h"
#include "remaster.hpp"
#include "life_gauge.h"
#include "addons.hpp"
#include "zelda_config.h"
#ifdef MM64R_RESEARCH
#include "research.hpp"
#endif

#include <atomic>
#include <cstring>
#include <string>

void sync_weapon_page(uint8_t* rdram);

namespace {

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
        }
    }
    if (out.knockback != 0) {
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
    int scaled = remaster::scale_damage_amount(true, true, amount);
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
            prev_enemy_hp[slot] = hp_now;
            prev_enemy_header[slot] = header_word;
            seen_enemy_hp[slot] = true;
            continue;
        }
        if (hp_now < prev_enemy_hp[slot]) {
            apply_enemy_drop(rdram, static_cast<int32_t>(actor), prev_enemy_hp[slot] - hp_now);
            hp_now = MEM_H(0x6E, actor);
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
    }
    if (out.heavy) {
        remaster::addon_set_heavy(true);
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

extern "C" void remaster_note_boss_bar(uint8_t* rdram, recomp_context* ctx) {
    const int32_t bar = static_cast<int32_t>(ctx->r4);
    if (!guest_ram(bar)) {
        return;
    }
    const int32_t actor = MEM_W(0x20, bar);
    if (!guest_ram(actor)) {
        return;
    }
    const int hp = MEM_H(0x6E, actor);
    int id = static_cast<int>((static_cast<uint32_t>(actor) >> 4) & 0x7fffu);
    if (id == 0) {
        id = 1;
    }
    remaster::note_actor_hp(id, hp);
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
