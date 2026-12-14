#include "addons.hpp"
#include "remaster.hpp"
#include "remaster_addons.hpp"
#include "remaster_guest.hpp"
#include "tally.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool condition, const std::string& message) {
    test_tally(condition, message);
    if (!condition) {
        g_failed++;
    }
}

class GuestImage final : public remaster::guest::GuestMem {
public:
    GuestImage() : bytes_(0x800000, 0) {}

    uint8_t read_u8(uint32_t addr) const override {
        if (!contains(addr, 1)) {
            return 0;
        }
        return bytes_[index(addr)];
    }
    void write_u8(uint32_t addr, uint8_t value) override {
        if (contains(addr, 1)) {
            bytes_[index(addr)] = value;
        }
    }
    uint16_t read_u16(uint32_t addr) const override {
        if (!contains(addr, 2)) {
            return 0;
        }
        const size_t at = index(addr);
        return static_cast<uint16_t>((bytes_[at] << 8) | bytes_[at + 1]);
    }
    void write_u16(uint32_t addr, uint16_t value) override {
        if (!contains(addr, 2)) {
            return;
        }
        const size_t at = index(addr);
        bytes_[at] = static_cast<uint8_t>(value >> 8);
        bytes_[at + 1] = static_cast<uint8_t>(value);
    }
    int16_t read_s16(uint32_t addr) const override {
        return static_cast<int16_t>(read_u16(addr));
    }
    void write_s16(uint32_t addr, int16_t value) override {
        write_u16(addr, static_cast<uint16_t>(value));
    }
    uint32_t read_u32(uint32_t addr) const override {
        if (!contains(addr, 4)) {
            return 0;
        }
        const size_t at = index(addr);
        return (static_cast<uint32_t>(bytes_[at]) << 24) | (static_cast<uint32_t>(bytes_[at + 1]) << 16) |
            (static_cast<uint32_t>(bytes_[at + 2]) << 8) | bytes_[at + 3];
    }
    void write_u32(uint32_t addr, uint32_t value) override {
        if (!contains(addr, 4)) {
            return;
        }
        const size_t at = index(addr);
        bytes_[at] = static_cast<uint8_t>(value >> 24);
        bytes_[at + 1] = static_cast<uint8_t>(value >> 16);
        bytes_[at + 2] = static_cast<uint8_t>(value >> 8);
        bytes_[at + 3] = static_cast<uint8_t>(value);
    }
    int32_t read_s32(uint32_t addr) const override {
        return static_cast<int32_t>(read_u32(addr));
    }
    void write_s32(uint32_t addr, int32_t value) override {
        write_u32(addr, static_cast<uint32_t>(value));
    }

private:
    static size_t index(uint32_t addr) { return static_cast<size_t>(addr - 0x80000000u); }
    bool contains(uint32_t addr, size_t size) const {
        if (addr < 0x80000000u) {
            return false;
        }
        const uint64_t at = static_cast<uint64_t>(addr - 0x80000000u);
        return at + size <= bytes_.size();
    }
    std::vector<uint8_t> bytes_;
};

constexpr uint32_t kPool = 0x801FFBE0u;
constexpr uint32_t kStride = 0x3C8u;
constexpr uint32_t kMask = 0x801D8EB4u;
constexpr uint32_t kDecoyMask = 0x801E8EB4u;
constexpr uint32_t kZenny = 0x801BC406u;
constexpr uint32_t kArea = 0x801BC438u;
constexpr uint32_t kRoom = 0x801BC439u;
constexpr uint32_t kPlayer = 0x802049B0u;
constexpr uint32_t kLock = 0x8017B664u;
constexpr int kUnit = 1536 << 16;

uint32_t actor_at(int slot) {
    return kPool + static_cast<uint32_t>(slot) * kStride;
}

void set_slot(GuestImage& mem, int slot, uint32_t header, int hp, int x, int y, int z, bool live) {
    const uint32_t actor = actor_at(slot);
    mem.write_u32(actor, header);
    mem.write_s16(actor + 0x6E, static_cast<int16_t>(hp));
    mem.write_s32(actor + 0x1C, x);
    mem.write_s32(actor + 0x20, y);
    mem.write_s32(actor + 0x24, z);
    uint32_t mask = mem.read_u32(kMask);
    const uint32_t bit = 0x80000000u >> slot;
    mask = live ? (mask | bit) : (mask & ~bit);
    mem.write_u32(kMask, mask);
}

void build_analyzer() {
    remaster::addon_reset();
    remaster::AddonView world;
    world.zenny = 500000;
    world.hp = 80;
    world.tutorial_done = true;
    remaster::addon_command(remaster::AddonVerb::FindJunk, remaster::AddonId::Analyzer, world);
    remaster::addon_command(remaster::AddonVerb::Build, remaster::AddonId::Analyzer, world);
}

struct ClockGuard {
    ClockGuard() { remaster::clear_clock_override(); }
    ~ClockGuard() { remaster::clear_clock_override(); }
};

void test_lock_hp() {
    build_analyzer();
    GuestImage mem;
    mem.write_u32(kDecoyMask, 0xFFFFFFFFu);
    set_slot(mem, 0, 0x03214301u, 25, 0, 0, 0, true);
    mem.write_s16(actor_at(0) + 0xB0, 99);
    mem.write_u32(kLock, 0x20u);
    remaster::guest::note_lock_hp(mem);
    expect(remaster::addon_hud_line().find("HP 25") != std::string::npos, "lock HP is the +0x6E halfword of a class 0x03 fighter");
    expect(remaster::addon_hud_line().find("HP 99") == std::string::npos, "the spawn twin at +0xB0 is not the lock HP");

    mem.write_s16(actor_at(0) + 0x6E, 0);
    remaster::guest::note_lock_hp(mem);
    expect(remaster::addon_hud_line().find("HP --") != std::string::npos, "HP 0 clears the lock line");

    set_slot(mem, 0, 0x03214301u, 12, 0, 0, 0, false);
    mem.write_u32(kLock, 0x20u);
    remaster::guest::note_lock_hp(mem);
    expect(remaster::addon_hud_line().find("HP --") != std::string::npos, "a clear bit at 0x801D8EB4 is not a lock");
    expect(mem.read_u32(kDecoyMask) == 0xFFFFFFFFu, "0x801E8EB4 is not the live mask");

    set_slot(mem, 0, 0x07203500u, 40, 0, 0, 0, true);
    mem.write_u32(kLock, 0x20u);
    remaster::guest::note_lock_hp(mem);
    expect(remaster::addon_hud_line().find("HP --") != std::string::npos, "a class 0x07 chest is not a lock target");

    set_slot(mem, 0, 0x01200000u, 40, 0, 0, 0, true);
    remaster::guest::note_lock_hp(mem);
    expect(remaster::addon_hud_line().find("HP --") != std::string::npos, "class 0x01 is not the fighter class");

    set_slot(mem, 0, 0, 0, 0, 0, 0, false);
    set_slot(mem, 1, 0x03214301u, 7, 0, 0, 0, true);
    set_slot(mem, 4, 0x03214301u, 15, 500 << 16, 0, 0, true);
    mem.write_u32(kLock, 0);
    mem.write_s16(kPlayer + 0x14, 0);
    mem.write_s16(kPlayer + 0x18, 0);
    remaster::guest::note_lock_hp(mem);
    expect(remaster::addon_hud_line().find("HP 7") != std::string::npos, "a clear lock id falls back to the nearest class 0x03");

    const std::string shown = remaster::addon_hud_line();
    remaster::addon_reset();
    GuestImage bare;
    set_slot(bare, 0, 0x03214301u, 25, 0, 0, 0, true);
    bare.write_u32(kLock, 0x20u);
    remaster::guest::note_lock_hp(bare);
    expect(remaster::addon_hud_line().find("Lock") == std::string::npos, "the analyzer has to be built before a lock HP is shown");
    expect(shown.find("HP 7") != std::string::npos, "the built analyzer had a real target");
}

void test_zenny() {
    GuestImage mem;
    mem.write_u16(kZenny - 2, 0xFFFFu);
    mem.write_u16(kZenny + 2, 0xFFFFu);
    remaster::guest::write_zenny(mem, 40000);
    expect(remaster::guest::read_zenny(mem) == 40000, "zenny 40000 stays in the 16-bit halfword");
    expect(mem.read_u16(kZenny - 2) == 0xFFFFu && mem.read_u16(kZenny + 2) == 0xFFFFu, "the zenny store does not touch the neighbor halfwords");
    expect(kZenny == 0x801BC406u, "zenny is the halfword at 0x801BC406");
    expect(remaster::guest::clamp_zenny(65535 + 10) == 65535, "zenny saturates at 65535");
    expect(remaster::guest::clamp_zenny(-4) == 0, "zenny does not go below zero");
    remaster::guest::write_zenny(mem, remaster::guest::clamp_zenny(static_cast<int>(remaster::guest::read_zenny(mem)) + 30000));
    expect(remaster::guest::read_zenny(mem) == 65535, "a 16-bit add clamps instead of spilling into the next halfword");
    expect(mem.read_u16(kZenny + 2) == 0xFFFFu, "a saturated add still leaves the next halfword alone");
}

void test_pool_damage() {
    remaster::addon_reset();
    GuestImage mem;
    mem.write_u8(kArea, 4);
    mem.write_u8(kRoom, 1);
    mem.write_u32(kDecoyMask, 0xFFFFFFFFu);
    set_slot(mem, 0, 0x03214301u, 40, 0, 0, 0, true);
    remaster::guest::PoolState state;
    remaster::guest::tick_enemy_pool(mem, state);
    mem.write_s16(actor_at(0) + 0x6E, 30);
    remaster::guest::tick_enemy_pool(mem, state);
    expect(mem.read_s16(actor_at(0) + 0x6E) == 30, "pool damage does not apply the game's hit a second time");

    remaster::addon_set_heavy(true);
    mem.write_s16(actor_at(0) + 0x6E, 20);
    remaster::guest::tick_enemy_pool(mem, state);
    expect(mem.read_s16(actor_at(0) + 0x6E) == 1, "bonus damage can lower a living fighter and stops at 1");

    remaster::addon_set_heavy(true);
    mem.write_s16(actor_at(0) + 0x6E, 0);
    remaster::guest::tick_enemy_pool(mem, state);
    expect(mem.read_s16(actor_at(0) + 0x6E) == 0, "a lethal hit stays at 0");
    remaster::guest::tick_enemy_pool(mem, state);
    expect(mem.read_s16(actor_at(0) + 0x6E) == 0, "a later pool pass does not restore a dead fighter");

    set_slot(mem, 2, 0x07203500u, 40, 0, 0, 0, true);
    remaster::guest::tick_enemy_pool(mem, state);
    mem.write_s16(actor_at(2) + 0x6E, 10);
    remaster::addon_set_heavy(true);
    remaster::guest::tick_enemy_pool(mem, state);
    expect(mem.read_s16(actor_at(2) + 0x6E) == 10, "a class 0x07 chest is not pool damage");

    set_slot(mem, 3, 0x03214301u, 40, 0, 0, 0, true);
    remaster::guest::tick_enemy_pool(mem, state);
    uint32_t mask = mem.read_u32(kMask);
    mask &= ~(0x80000000u >> 3);
    mem.write_u32(kMask, mask);
    mem.write_s16(actor_at(3) + 0x6E, 5);
    remaster::addon_set_heavy(true);
    remaster::guest::tick_enemy_pool(mem, state);
    expect(mem.read_s16(actor_at(3) + 0x6E) == 5, "a fighter with a clear mask bit is left alone");
    expect(mem.read_u32(kDecoyMask) == 0xFFFFFFFFu, "pool damage reads 0x801D8EB4");
}

void test_flag_ranges() {
    GuestImage mem;
    const auto grapple = remaster::guest::flag_site(0xC01, 0xC00, 0xCFF);
    const auto sonar = remaster::guest::flag_site(0xC02, 0xC00, 0xCFF);
    expect(grapple.valid && grapple.address == 0x80205728u && grapple.mask == 0x40, "0xC01 is bit 1 of 0x80205728");
    expect(sonar.valid && sonar.address == grapple.address && sonar.mask == 0x20, "0xC02 is the next bit in that byte");
    expect(remaster::guest::raise_flag(mem, grapple), "0xC01 can be raised");
    expect(remaster::guest::read_flag(mem, grapple) && !remaster::guest::read_flag(mem, sonar), "junk bits are independent");

    const auto sunken = remaster::guest::flag_site(0xA00, 0xA00, 0xAFF);
    expect(sunken.valid && sunken.address == 0x802056E8u && sunken.mask == 0x80, "0xA00 is the first add-on B flag");
    const uint8_t before = mem.read_u8(grapple.address);
    expect(remaster::guest::raise_flag(mem, sunken), "0xA00 can be raised");
    expect(mem.read_u8(grapple.address) == before, "an add-on B flag does not write the add-on A byte");
    expect(!remaster::guest::flag_site(0xBFF, 0xC00, 0xCFF).valid, "0xBFF is outside add-on A");
    expect(!remaster::guest::flag_site(0xD00, 0xC00, 0xCFF).valid, "0xD00 is outside add-on A");
    expect(!remaster::guest::flag_site(0x9FF, 0xA00, 0xAFF).valid, "0x9FF is outside add-on B");
    expect(!remaster::guest::flag_site(0xB00, 0xA00, 0xAFF).valid, "0xB00 is outside add-on B");
    expect(!remaster::guest::raise_flag(mem, remaster::guest::flag_site(0xC01, 0xA00, 0xAFF)), "add-on B refuses an add-on A id");

    remaster::addon_reset();
    remaster::AddonView world;
    world.tutorial_done = true;
    world.vanilla_right_chest = true;
    world.zenny = 1000;
    world.hp = 80;
    const remaster::AddonEdit tick = remaster::addon_tick(world);
    bool saw_grapple = false;
    bool saw_sonar = false;
    for (int i = 0; i < tick.flag_count; ++i) {
        const int id = tick.flags_to_set[i];
        expect(id >= 0xC00 && id <= 0xCFF, "opening junk stays in 0xC00-0xCFF");
        saw_grapple = saw_grapple || id == 0xC01;
        saw_sonar = saw_sonar || id == 0xC02;
        remaster::guest::raise_flag(mem, remaster::guest::flag_site(id, 0xC00, 0xCFF));
    }
    expect(saw_grapple && saw_sonar, "0xC01 and 0xC02 are raised when junk is found");
    expect(!remaster::addon_built(remaster::AddonId::Grapple) && !remaster::addon_built(remaster::AddonId::Sonar), "those bits do not mean the tools are built");

    remaster::addons::reset();
    remaster::addons::NeighborView bits;
    bits.grapple = remaster::guest::read_flag(mem, grapple);
    bits.sonar = remaster::guest::read_flag(mem, sonar);
    remaster::addons::note_neighbor(bits);
    expect(!remaster::addons::tool_hooks().grapple && !remaster::addons::tool_hooks().sonar, "reading 0xC01 and 0xC02 does not turn the tools on");

    const auto coolant = remaster::guest::flag_site(0xC04, 0xC00, 0xCFF);
    const auto fusion = remaster::guest::flag_site(0xC0D, 0xC00, 0xCFF);
    remaster::guest::raise_flag(mem, coolant);
    remaster::guest::raise_flag(mem, fusion);
    bits = {};
    bits.coolant = remaster::guest::read_flag(mem, coolant);
    bits.fusion = remaster::guest::read_flag(mem, fusion);
    remaster::addons::note_neighbor(bits);
    expect(remaster::addons::tool_hooks().coolant && remaster::addons::tool_hooks().fusion, "0xC04 and 0xC0D are the built-tool bits");
    expect(!remaster::addons::tool_hooks().sonar, "sonar stays a junk bit");
}

void test_mimic() {
    remaster::addons::reset();
    GuestImage mem;
    mem.write_u8(kArea, 0x13);
    mem.write_u8(kRoom, 5);
    constexpr uint32_t kChest = 0x80120000u;
    constexpr int kChestX = 100 << 16;
    mem.write_s32(kChest + 0x1C, kChestX);
    mem.write_u8(kChest, 0x03);
    mem.write_u8(kChest + 0xC, 0x4B);
    remaster::guest::MimicTag tag;
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(tag.slot < 0, "a class 0x03 object is not a mimic chest");

    mem.write_u8(kChest, 0x07);
    mem.write_u8(kRoom, 8);
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(tag.slot < 0, "the mimic chest is room 5");
    mem.write_u8(kRoom, 5);

    set_slot(mem, 0, 0x07203500u, 200, kChestX, 0, 0, true);
    set_slot(mem, 2, 0x03000000u, 80, kChestX, 0, 0, true);
    set_slot(mem, 3, 0x03214301u, 0, kChestX, 0, 0, true);
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(tag.slot < 0 && mem.read_s32(actor_at(0) + 0x1C) == kChestX, "a chest, a blank type, and a dead fighter are not adopted");

    set_slot(mem, 1, 0x03214301u, 80, kChestX + (1537 << 16), 0, 0, true);
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(tag.slot < 0 && mem.read_s32(actor_at(1) + 0x1C) == kChestX + (1537 << 16), "1537 units is outside the mimic");

    set_slot(mem, 1, 0x03214301u, 80, kChestX + kUnit, 0, 0, true);
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(tag.slot == 1, "a class 0x03 fighter at 1536 units is adopted");
    expect(mem.read_u8(kChest) == 0x07, "the chest stays class 0x07");
    expect(mem.read_u32(actor_at(1)) == 0x03214301u, "the adopted actor stays a fighter");
    expect(mem.read_s32(actor_at(1) + 0x1C) == kChestX && mem.read_s16(actor_at(1) + 0x14) == 100, "the fighter is moved to the chest");
    expect(mem.read_s16(actor_at(1) + 0x6E) == 120, "adoption adds 40 HP once");
    expect(mem.read_u32(actor_at(0)) == 0x07203500u, "the nearby chest slot is not the fighter");
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(mem.read_s16(actor_at(1) + 0x6E) == 120, "a second open does not add HP again");

    mem.write_s16(actor_at(1) + 0x6E, 5);
    remaster::guest::watch_mimic(mem, tag);
    expect(tag.slot == 1, "HP 5 is not a mimic kill");
    bool defeated = false;
    for (int id : remaster::addons::flag_writes()) {
        defeated = defeated || id == remaster::addons::MimicDefeated;
    }
    expect(!defeated, "the defeat flag waits for HP 0");

    mem.write_s16(actor_at(1) + 0x6E, 0);
    remaster::guest::watch_mimic(mem, tag);
    expect(tag.slot < 0, "HP 0 ends the mimic");
    defeated = false;
    for (int id : remaster::addons::flag_writes()) {
        defeated = defeated || id == remaster::addons::MimicDefeated;
    }
    expect(defeated, "only an HP-0 kill counts as the defeat");

    remaster::addons::reset();
    tag = {};
    set_slot(mem, 1, 0x03214301u, 80, 0, 0, 0, true);
    remaster::guest::consider_mimic_chest(mem, tag, static_cast<int32_t>(kChest), 0);
    expect(tag.slot == 1, "the fighter can be adopted again");
    uint32_t mask = mem.read_u32(kMask);
    mask &= ~(0x80000000u >> 1);
    mem.write_u32(kMask, mask);
    remaster::guest::watch_mimic(mem, tag);
    defeated = false;
    for (int id : remaster::addons::flag_writes()) {
        defeated = defeated || id == remaster::addons::MimicDefeated;
    }
    expect(tag.slot < 0 && !defeated, "losing the live bit is not an HP-0 kill");
}

void test_custodian_cap() {
    remaster::addons::reset();
    remaster::addons::note_deep_gate_floor(10);
    remaster::addons::on_world(0x17, 0, 0);
    GuestImage mem;
    auto arm = [&](uint32_t bar, int slot, uint32_t header, int hp) {
        set_slot(mem, slot, header, hp, 0, 0, 0, true);
        mem.write_s32(bar + 0x20, static_cast<int32_t>(actor_at(slot)));
    };
    arm(0x80110000u, 0, 0x03214301u, 100);
    arm(0x80111000u, 1, 0x03214302u, 80);
    arm(0x80112000u, 2, 0x03214303u, 90);
    arm(0x80113000u, 3, 0x03214304u, 0);
    const auto first = remaster::guest::buff_boss_bar(mem, static_cast<int32_t>(0x80110000u));
    const auto second = remaster::guest::buff_boss_bar(mem, static_cast<int32_t>(0x80111000u));
    const auto third = remaster::guest::buff_boss_bar(mem, static_cast<int32_t>(0x80112000u));
    const auto dead = remaster::guest::buff_boss_bar(mem, static_cast<int32_t>(0x80113000u));
    expect(first.ok && mem.read_s16(actor_at(0) + 0x6E) == 200, "the first custodian bar gains the floor bonus");
    expect(second.ok && mem.read_s16(actor_at(1) + 0x6E) == 180, "a second bar can be buffed");
    expect(third.ok && mem.read_s16(actor_at(2) + 0x6E) == 90, "the buff cap of 2 leaves the third actor");
    expect(dead.ok && mem.read_s16(actor_at(3) + 0x6E) == 0, "a dead bar is not buffed");
    remaster::guest::buff_boss_bar(mem, static_cast<int32_t>(0x80110000u));
    expect(mem.read_s16(actor_at(0) + 0x6E) == 200, "the same actor is not buffed twice");
}

void test_pending_pay() {
    const ClockGuard guard;
    const auto t0 = std::chrono::steady_clock::time_point{};
    auto open_vault = [] {
        remaster::addon_reset();
        remaster::AddonView world;
        world.area = 0;
        world.entrance = 0;
        world.zenny = 500000;
        world.hp = 80;
        world.tutorial_done = true;
        remaster::addon_command(remaster::AddonVerb::FindJunk, remaster::AddonId::Sonar, world);
        remaster::addon_command(remaster::AddonVerb::Build, remaster::AddonId::Sonar, world);
        remaster::addon_command(remaster::AddonVerb::Ping, remaster::AddonId::Sonar, world);
        remaster::addon_command(remaster::AddonVerb::OpenVault, remaster::AddonId::Vaults, world);
    };
    open_vault();
    remaster::set_clock_override(t0);
    remaster::addon_note_vault_sent();
    remaster::set_clock_override(t0 + std::chrono::milliseconds(3000));
    const remaster::AddonEdit paid = remaster::addon_settle_vault(0, 3);
    expect(paid.zenny_delta == 800, "pending pay is still due at 3 seconds");

    open_vault();
    remaster::set_clock_override(t0);
    remaster::addon_note_vault_sent();
    remaster::set_clock_override(t0 + std::chrono::milliseconds(3001));
    const remaster::AddonEdit expired = remaster::addon_settle_vault(0, 3);
    expect(expired.zenny_delta == 0 && expired.note.find("expired") != std::string::npos, "pending pay expires after 3 seconds");
    const remaster::AddonEdit later = remaster::addon_settle_vault(0, 3);
    expect(later.zenny_delta == 0, "an expired vault does not pay on a later arrival");

    remaster::addon_reset();
    remaster::set_clock_override(t0);
    remaster::addon_queue_vault_door(remaster::VaultDoor{1, 2, 3, 4, 5, 6});
    remaster::set_clock_override(t0 + std::chrono::milliseconds(500));
    expect(!remaster::addon_vault_door_expired(), "a vault door is still open at 500 ms");
    remaster::set_clock_override(t0 + std::chrono::milliseconds(501));
    expect(remaster::addon_vault_door_expired(), "a vault door expires after 500 ms");
}

void test_weapons_and_identity() {
    expect(remaster::kWeaponGuest == 0x80205640u, "weapon ownership is the halfword at 0x80205640");
    for (int index = 0; index < 16; ++index) {
        const int flag = remaster::weapon_scene_flag(index);
        expect(flag == 0x4C0 + index, "weapon index N is scene flag 0x4C0+N");
        const auto site = remaster::guest::flag_site(flag, 0x4C0, 0x4CF);
        const uint32_t address = index < 8 ? 0x80205640u : 0x80205641u;
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (index & 7));
        expect(site.valid && site.address == address && site.mask == mask, "weapon flags are MSB-first in the halfword bytes");
        const uint16_t from_byte = index < 8 ? static_cast<uint16_t>(mask << 8) : mask;
        expect(remaster::weapon_ownership_bit(index) == from_byte, "halfword bit 15-N matches the scene flag");
    }
    expect(!remaster::special_weapon_owned(0xFFFFu, 1), "index 1 is skipped even when its bit is set");
    expect(remaster::next_owned_special(0xFFFFu, 1, 1) == 2, "the cycle steps from the Mega Buster to index 2");
    expect(remaster::next_owned_special(0xFFFFu, 1, -1) == 13, "the cycle steps backward to index 13");
    expect(remaster::next_owned_special(0x4000u, 0, 1) == -1, "index 1 alone owns no special");

    GuestImage mem;
    mem.write_u8(remaster::kWeaponGuest, 0x20);
    mem.write_u8(remaster::kWeaponGuest + 1, 0x04);
    const uint16_t owned = mem.read_u16(remaster::kWeaponGuest);
    expect(owned == remaster::weapon_half_from_scene_bytes(0x20, 0x04), "the guest halfword is the two scene-flag bytes");
    expect(remaster::special_weapon_owned(owned, 2) && remaster::special_weapon_owned(owned, 13), "bits 15-2 and 15-13 are specials");
    expect(!remaster::special_weapon_owned(owned, 1) && !remaster::special_weapon_owned(owned, 3), "unset weapon bits are not owned");

    expect(remaster::save_filename("Slot.BIN") && remaster::save_filename(".bin"), "save names accept a .bin suffix");
    expect(!remaster::save_filename("notes.txt") && !remaster::save_filename("noext") && !remaster::save_filename("a.bin.old"), "other suffixes are not saves");
    expect(remaster::save_identity_key({"b.bin", "a.bin"}) == "a.bin|b.bin|", "save identity sorts the file names");
    remaster::SaveIdentityCache cache;
    const auto t0 = std::chrono::steady_clock::time_point{};
    const std::string first = remaster::cached_save_identity(cache, t0, {"b.bin", "a.bin"});
    const std::string held = remaster::cached_save_identity(cache, t0 + std::chrono::milliseconds(2999), {"only.bin"});
    const std::string refreshed = remaster::cached_save_identity(cache, t0 + std::chrono::milliseconds(3000), {"only.bin"});
    expect(first == "a.bin|b.bin|" && held == first, "save identity is reused for 3 seconds");
    expect(refreshed == "only.bin|", "save identity refreshes at 3 seconds");
}

} // namespace

int run_guest_tests() {
    test_lock_hp();
    test_zenny();
    test_pool_damage();
    test_flag_ranges();
    test_mimic();
    test_custodian_cap();
    test_pending_pay();
    test_weapons_and_identity();
    return g_failed;
}
