#include "remaster_guest.hpp"

#include "addon_feedback.hpp"
#include "addons.hpp"
#include "remaster_addons.hpp"

namespace remaster::guest {
namespace {

static_assert(remaster::kEnemySlots == 18, "pool state is sized for the 18 enemy slots");
static_assert(remaster::addons::kEnemySlots == 18, "add-on B uses the same enemy pool");
static_assert(remaster::kFlagBase == 0x802055A8u, "flag words start at 0x802055A8");
static_assert(remaster::addons::kFlagGuest == 0x802055A8u, "add-on B uses the same flag array");

constexpr uint32_t kFlagGuest = 0x802055A8u;
constexpr int kActorHp = 0x6E;

bool guest_range(uint32_t addr) {
    return addr >= 0x80000000u && addr < 0x80800000u;
}

uint32_t enemy_address(int slot) {
    return remaster::kEnemyPool + static_cast<uint32_t>(slot * remaster::kEnemyStride);
}

void apply_enemy_drop(GuestMem& mem, uint32_t actor, int drop) {
    remaster::OutgoingHit hit;
    hit.amount = drop;
    hit.victim_is_player = false;
    hit.heavy = remaster::addon_heavy_pending();
    hit.chain = remaster::addon_chain_hits();
    const int current_hp = mem.read_s16(actor + kActorHp);
    /* The game already stored this hit. A lethal result stays lethal. */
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
    mem.write_s16(actor + kActorHp, static_cast<int16_t>(next));
    remaster::addon_note_enemy_hit(next, out.amount);
    if (actor >= remaster::kEnemyPool) {
        const uint32_t delta = actor - remaster::kEnemyPool;
        if (delta % static_cast<uint32_t>(remaster::kEnemyStride) == 0) {
            const int slot = static_cast<int>(delta / static_cast<uint32_t>(remaster::kEnemyStride));
            const int header_byte = mem.read_u8(actor);
            const uint32_t header_word = mem.read_u32(actor);
            if (slot >= 0 && slot < remaster::kEnemySlots && header_byte == 0x03) {
                remaster::addon_note_victim(slot, header_word);
            }
        }
    }
    remaster::addon_note_victim_pos(mem.read_s32(actor + 0x1C), mem.read_s32(actor + 0x24));
    if (out.zero_velocity) {
        mem.write_s16(actor + 0x44, 0);
        mem.write_s16(actor + 0x48, 0);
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
        int vel = mem.read_s16(actor + 0x48) + out.knockback;
        if (vel > 32767) {
            vel = 32767;
        }
        if (vel < -32768) {
            vel = -32768;
        }
        mem.write_s16(actor + 0x48, static_cast<int16_t>(vel));
    }
}

void drop_tag(MimicTag& tag) {
    tag = {};
}

void refresh_tag(GuestMem& mem, MimicTag& tag, int area, int room) {
    if (tag.slot < 0) {
        return;
    }
    if (tag.area != area || tag.room != room) {
        drop_tag(tag);
        return;
    }
    const uint32_t mask = mem.read_u32(remaster::addons::kEnemyLiveMask);
    if (!remaster::addons::enemy_live(mask, tag.slot)) {
        drop_tag(tag);
        return;
    }
    const uint32_t header = mem.read_u32(enemy_address(tag.slot));
    const int cls = static_cast<int>((header >> 24) & 0xffu);
    if (cls != remaster::addons::kSlotClassFighter || header != tag.header) {
        drop_tag(tag);
    }
}

void place_enemy(GuestMem& mem, int slot, int x, int y, int z) {
    if (slot < 0 || slot >= remaster::addons::kEnemySlots) {
        return;
    }
    const uint32_t actor = enemy_address(slot);
    mem.write_s32(actor + remaster::addons::kActorPosX, x);
    mem.write_s32(actor + remaster::addons::kActorPosY, y);
    mem.write_s32(actor + remaster::addons::kActorPosZ, z);
    mem.write_s16(actor + remaster::addons::kActorIntX, static_cast<int16_t>(x >> 16));
    mem.write_s16(actor + remaster::addons::kActorIntY, static_cast<int16_t>(y >> 16));
    mem.write_s16(actor + remaster::addons::kActorIntZ, static_cast<int16_t>(z >> 16));
}

/* Nearest class-0x03 fighter within 1536 units of the chest. */
int room_fighter_near(GuestMem& mem, int x, int y, int z) {
    const int64_t limit = static_cast<int64_t>(1536) << 16;
    const int64_t limit2 = limit * limit;
    const uint32_t mask = mem.read_u32(remaster::addons::kEnemyLiveMask);
    int best = -1;
    int64_t best2 = 0;
    for (int slot = 0; slot < remaster::addons::kEnemySlots; slot++) {
        if (!remaster::addons::enemy_live(mask, slot)) {
            continue;
        }
        const uint32_t actor = enemy_address(slot);
        const uint32_t header = mem.read_u32(actor);
        if (!remaster::addons::actor_header_dispatches(header)) {
            continue;
        }
        if (mem.read_s16(actor + kActorHp) <= 0) {
            continue;
        }
        const int64_t dx = static_cast<int64_t>(mem.read_s32(actor + remaster::addons::kActorPosX)) - x;
        const int64_t dy = static_cast<int64_t>(mem.read_s32(actor + remaster::addons::kActorPosY)) - y;
        const int64_t dz = static_cast<int64_t>(mem.read_s32(actor + remaster::addons::kActorPosZ)) - z;
        const int64_t dist2 = dx * dx + dy * dy + dz * dz;
        if (dist2 > limit2) {
            continue;
        }
        if (best < 0 || dist2 < best2) {
            best = slot;
            best2 = dist2;
        }
    }
    return best;
}

bool move_room_fighter(GuestMem& mem, MimicTag& tag, int area, int room, int x, int y, int z, int extra_hp) {
    refresh_tag(mem, tag, area, room);
    if (tag.raised && tag.slot >= 0) {
        return true;
    }
    const int slot = room_fighter_near(mem, x, y, z);
    if (slot < 0) {
        return false;
    }
    const uint32_t actor = enemy_address(slot);
    const uint32_t header = mem.read_u32(actor);
    place_enemy(mem, slot, x, y, z);
    if (!tag.raised) {
        int hp = mem.read_s16(actor + kActorHp) + extra_hp;
        if (hp > 32767) {
            hp = 32767;
        }
        mem.write_s16(actor + kActorHp, static_cast<int16_t>(hp));
    }
    tag.slot = slot;
    tag.header = header;
    tag.area = area;
    tag.room = room;
    tag.raised = true;
    return true;
}

int enemy_slot_of(uint32_t addr) {
    const uint32_t pool = remaster::addons::kEnemyPool;
    const uint32_t stride = remaster::addons::kEnemyStride;
    if (addr < pool) {
        return -1;
    }
    const uint32_t off = addr - pool;
    if (stride == 0 || off / stride >= static_cast<uint32_t>(remaster::addons::kEnemySlots) || off % stride != 0) {
        return -1;
    }
    return static_cast<int>(off / stride);
}

} // namespace

FlagSite flag_site(int id, int lo, int hi) {
    FlagSite site;
    if (id < lo || id > hi) {
        return site;
    }
    site.valid = true;
    site.address = kFlagGuest + static_cast<uint32_t>(id >> 3);
    site.mask = static_cast<uint8_t>(0x80u >> (id & 7));
    return site;
}

bool read_flag(const GuestMem& mem, const FlagSite& site) {
    if (!site.valid) {
        return false;
    }
    return (mem.read_u8(site.address) & site.mask) != 0;
}

bool raise_flag(GuestMem& mem, const FlagSite& site) {
    if (!site.valid) {
        return false;
    }
    const uint8_t merged = static_cast<uint8_t>(mem.read_u8(site.address) | site.mask);
    mem.write_u8(site.address, merged);
    return true;
}

uint16_t read_zenny(const GuestMem& mem) {
    return mem.read_u16(remaster::kZennyGuest);
}

void write_zenny(GuestMem& mem, uint16_t value) {
    mem.write_u16(remaster::kZennyGuest, value);
}

uint16_t clamp_zenny(int value) {
    if (value < 0) {
        return 0;
    }
    if (value > 65535) {
        return 65535;
    }
    return static_cast<uint16_t>(value);
}

void fill_enemy_spots(GuestMem& mem, EnemySpot* spots, int count) {
    if (spots == nullptr || count <= 0) {
        return;
    }
    const int slots = count < remaster::kEnemySlots ? count : remaster::kEnemySlots;
    const uint32_t mask = mem.read_u32(remaster::kEnemyLiveMask);
    for (int slot = 0; slot < slots; ++slot) {
        const uint32_t actor = enemy_address(slot);
        const int header = mem.read_u8(actor);
        spots[slot].live = remaster::enemy_slot_live(mask, slot, header) && remaster::enemy_header_targetable(header);
        spots[slot].x = 0;
        spots[slot].z = 0;
        if (!spots[slot].live) {
            continue;
        }
        spots[slot].x = mem.read_s32(actor + 0x1C);
        spots[slot].z = mem.read_s32(actor + 0x24);
    }
}

void note_lock_hp(GuestMem& mem) {
    if (!remaster::addon_built(remaster::AddonId::Analyzer)) {
        return;
    }
    remaster::EnemySpot spots[remaster::kEnemySlots] = {};
    fill_enemy_spots(mem, spots, remaster::kEnemySlots);
    const uint32_t id = mem.read_u32(remaster::kLockOnId);
    int slot = remaster::lock_on_slot(id);
    if (slot < 0 || !spots[slot].live) {
        /* The game writes 0x8017B664 only when its own search finds a
         * candidate and both button halfwords have bit 0x200. Fall back
         * to the nearest live slot. */
        const uint32_t player = remaster::kPlayerGuest;
        const int from_x = static_cast<int>(mem.read_s16(player + 0x14)) << 16;
        const int from_z = static_cast<int>(mem.read_s16(player + 0x18)) << 16;
        slot = remaster::nearest_other_enemy(spots, remaster::kEnemySlots, from_x, from_z, -1, nullptr, nullptr);
    }
    if (slot < 0) {
        remaster::addon_set_lock_hp(-1);
        return;
    }
    const uint32_t actor = enemy_address(slot);
    const int hp = mem.read_s16(actor + kActorHp);
    const int header = mem.read_u8(actor);
    const uint32_t mask = mem.read_u32(remaster::kEnemyLiveMask);
    const bool armed = (mask & (0x80000000u >> slot)) != 0;
    /* HP 0, a non-03 class, or a clear mask bit is the same as no lock. */
    if (hp <= 0 || header != 0x03 || !armed) {
        remaster::addon_set_lock_hp(-1);
        return;
    }
    remaster::addon_set_lock_hp(hp);
}

void tick_enemy_pool(GuestMem& mem, PoolState& state) {
    const int area = mem.read_u8(remaster::kAreaGuest);
    const int room = mem.read_u8(remaster::kEntranceGuest);
    if (area != state.area || room != state.room) {
        state.area = area;
        state.room = room;
        for (int slot = 0; slot < remaster::kEnemySlots; ++slot) {
            state.seen[slot] = false;
            state.prev_header[slot] = 0;
        }
    }
    const uint32_t mask = mem.read_u32(remaster::kEnemyLiveMask);
    for (int slot = 0; slot < remaster::kEnemySlots; ++slot) {
        const uint32_t actor = enemy_address(slot);
        const int header = mem.read_u8(actor);
        const uint32_t header_word = mem.read_u32(actor);
        if (!remaster::enemy_slot_live(mask, slot, header) || header != 0x03) {
            state.seen[slot] = false;
            state.prev_header[slot] = 0;
            continue;
        }
        int hp_now = mem.read_s16(actor + kActorHp);
        if (!state.seen[slot] || state.prev_header[slot] != header_word) {
            state.prev_header[slot] = header_word;
            state.prev_hp[slot] = hp_now;
            state.seen[slot] = true;
            continue;
        }
        if (hp_now <= 0) {
            if (state.prev_hp[slot] > 0) {
                remaster::addons::note_fighter_defeated(state.prev_hp[slot]);
            }
            state.prev_hp[slot] = hp_now;
            state.prev_header[slot] = header_word;
            state.seen[slot] = true;
            continue;
        }
        if (hp_now < state.prev_hp[slot]) {
            const int dropped = state.prev_hp[slot] - hp_now;
            apply_enemy_drop(mem, actor, dropped);
            hp_now = mem.read_s16(actor + kActorHp);
            const remaster::addons::EliteApply elite = remaster::addons::apply_elite_hit(area, state.prev_hp[slot], dropped);
            if (elite.used && elite.blocked) {
                mem.write_s16(actor + kActorHp, static_cast<int16_t>(state.prev_hp[slot]));
                hp_now = state.prev_hp[slot];
            }
            remaster::addons::note_range_score_hit(mem.read_u8(remaster::kPlayerGuest + 0x170), dropped);
        }
        state.prev_hp[slot] = hp_now;
        state.prev_header[slot] = header_word;
        state.seen[slot] = true;
    }
}

PoolState& game_pool() {
    static PoolState state;
    return state;
}

void consider_mimic_chest(GuestMem& mem, MimicTag& tag, int32_t reg_a, int32_t reg_b) {
    const int32_t regs[2] = {reg_a, reg_b};
    uint32_t chest = 0;
    int chest_id = -1;
    for (int32_t ptr : regs) {
        const uint32_t addr = static_cast<uint32_t>(ptr);
        if (!guest_range(addr)) {
            continue;
        }
        if (mem.read_u8(addr) != remaster::addons::kChestClass) {
            continue;
        }
        const int id = static_cast<int>(static_cast<int8_t>(mem.read_u8(addr + 0xC)));
        const int area = mem.read_u8(0x801BC438u);
        const int room = mem.read_u8(0x801BC439u);
        const remaster::addons::ChestResult result = remaster::addons::consider_chest(id, area, room);
        if (!result.fight) {
            continue;
        }
        chest = addr;
        chest_id = id;
        break;
    }
    if (!guest_range(chest) || chest_id < 0) {
        return;
    }
    if (remaster::addons::chest_site(chest_id) == nullptr) {
        return;
    }
    if (remaster::addons::mimic_reward_is_key_item()) {
        return;
    }
    const int area = mem.read_u8(0x801BC438u);
    const int room = mem.read_u8(0x801BC439u);
    const int x = mem.read_s32(chest + remaster::addons::kActorPosX);
    const int y = mem.read_s32(chest + remaster::addons::kActorPosY);
    const int z = mem.read_s32(chest + remaster::addons::kActorPosZ);
    const bool local = room_fighter_near(mem, x, y, z) >= 0;
    if (remaster::addons::mimic_grants_reward(local)) {
        return;
    }
    if (!move_room_fighter(mem, tag, area, room, x, y, z, 40)) {
        return;
    }
    remaster::addons::note_mimic_placed(tag.slot);
}

void watch_mimic(GuestMem& mem, MimicTag& tag) {
    if (tag.slot < 0) {
        return;
    }
    const int area = mem.read_u8(0x801BC438u);
    const int entrance = mem.read_u8(0x801BC439u);
    const int slot = tag.slot;
    const uint32_t mask = mem.read_u32(remaster::addons::kEnemyLiveMask);
    const bool live = remaster::addons::enemy_live(mask, slot);
    const uint32_t header = live ? mem.read_u32(enemy_address(slot)) : 0;
    const int hp = live ? mem.read_s16(enemy_address(slot) + kActorHp) : 1;
    if (live && header == tag.header && hp <= 0) {
        remaster::addons::note_mimic_kill();
        drop_tag(tag);
        return;
    }
    const int before = tag.slot;
    refresh_tag(mem, tag, area, entrance);
    if (before >= 0 && tag.slot < 0) {
        remaster::addons::note_mimic_alive(false);
    }
}

MimicTag& game_mimic() {
    static MimicTag tag;
    return tag;
}

BossBarHit buff_boss_bar(GuestMem& mem, int32_t bar) {
    BossBarHit hit;
    const uint32_t bar_addr = static_cast<uint32_t>(bar);
    if (!guest_range(bar_addr)) {
        return hit;
    }
    const int32_t actor_signed = mem.read_s32(bar_addr + 0x20);
    const uint32_t actor = static_cast<uint32_t>(actor_signed);
    if (!guest_range(actor)) {
        return hit;
    }
    int hp = mem.read_s16(actor + kActorHp);
    const int slot = enemy_slot_of(actor);
    const uint32_t header = mem.read_u32(actor);
    if (remaster::addons::custodian_buff_due(static_cast<int>(actor_signed), hp, slot, header)) {
        int floor = remaster::addons::deep_gate_floor();
        if (floor < 10 || (floor % 10) != 0) {
            floor = 10;
        }
        const int buffed = remaster::addons::buff_existing_boss(hp, floor);
        if (buffed != hp) {
            hp = buffed;
            mem.write_s16(actor + kActorHp, static_cast<int16_t>(hp));
        }
        remaster::addons::note_custodian_buff(static_cast<int>(actor_signed), slot, header);
        remaster::addon_feedback(30, remaster::kSeAlert, "The Custodian reinforced the boss.");
    }
    hit.ok = true;
    hit.hp = hp;
    hit.actor = actor;
    return hit;
}

} // namespace remaster::guest
