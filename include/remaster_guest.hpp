#ifndef REMASTER_GUEST_HPP
#define REMASTER_GUEST_HPP

#include <cstdint>

/* Guest-RAM rules shared by the player hooks and the remaster tests.
 * Addresses are N64 virtual addresses. Multi-byte values are the guest's
 * own numbers: a halfword is 16 bits and a word is 32, independent of the
 * host byte swap the recompiler uses to load them. */

namespace remaster {
struct EnemySpot;
}

namespace remaster::guest {

class GuestMem {
public:
    virtual ~GuestMem() = default;
    virtual uint8_t read_u8(uint32_t addr) const = 0;
    virtual void write_u8(uint32_t addr, uint8_t value) = 0;
    virtual uint16_t read_u16(uint32_t addr) const = 0;
    virtual void write_u16(uint32_t addr, uint16_t value) = 0;
    virtual int16_t read_s16(uint32_t addr) const = 0;
    virtual void write_s16(uint32_t addr, int16_t value) = 0;
    virtual uint32_t read_u32(uint32_t addr) const = 0;
    virtual void write_u32(uint32_t addr, uint32_t value) = 0;
    virtual int32_t read_s32(uint32_t addr) const = 0;
    virtual void write_s32(uint32_t addr, int32_t value) = 0;
};

struct PoolState {
    int area = -1;
    int room = -1;
    int prev_hp[18] = {};
    uint32_t prev_header[18] = {};
    bool seen[18] = {};
};

struct MimicTag {
    int slot = -1;
    uint32_t header = 0;
    int area = -1;
    int room = -1;
    bool raised = false;
};

struct FlagSite {
    bool valid = false;
    uint32_t address = 0;
    uint8_t mask = 0;
};

/* MSB-first bit of flag id in the array at 0x802055A8. Invalid outside lo..hi. */
FlagSite flag_site(int id, int lo, int hi);
bool read_flag(const GuestMem& mem, const FlagSite& site);
bool raise_flag(GuestMem& mem, const FlagSite& site);

/* 0x801BC406. The value stays in that halfword. */
uint16_t read_zenny(const GuestMem& mem);
void write_zenny(GuestMem& mem, uint16_t value);
uint16_t clamp_zenny(int value);

void fill_enemy_spots(GuestMem& mem, EnemySpot* spots, int count);
void note_lock_hp(GuestMem& mem);

/* Bonus damage is applied only while the fighter is still alive. A hit that
 * has already reached 0 is left at 0. */
void tick_enemy_pool(GuestMem& mem, PoolState& state);
PoolState& game_pool();

void consider_mimic_chest(GuestMem& mem, MimicTag& tag, int32_t reg_a, int32_t reg_b);
void watch_mimic(GuestMem& mem, MimicTag& tag);
MimicTag& game_mimic();

struct BossBarHit {
    bool ok = false;
    int hp = 0;
    uint32_t actor = 0;
};

/* Writes the custodian bonus into actor HP at +0x6E, at most twice.
 * The caller records the bar after it drops the add-on lock. */
BossBarHit buff_boss_bar(GuestMem& mem, int32_t bar);

} // namespace remaster::guest

#endif
