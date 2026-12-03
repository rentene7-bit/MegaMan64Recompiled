#include "recomp.h"
#include "librecomp/helpers.hpp"
#include "recomp_ui.h"
#include "remaster.hpp"
#include "xa_voice.hpp"
#ifdef MM64R_RESEARCH
#include "research.hpp"
#endif

#include <atomic>
#include <cstring>

namespace {

std::atomic<int32_t> g_player_guest{0};
int32_t g_scaled_victim = 0;
int32_t g_scaled_player = 0;
int g_scaled_amount = 0;
bool g_scaled_hit = false;

bool guest_ram(int32_t address) {
    const uint32_t value = static_cast<uint32_t>(address);
    return value >= 0x80000000u && value < 0x80800000u;
}

void remember_player(uint8_t* rdram, int32_t player) {
    if (!guest_ram(player)) {
        return;
    }
    g_player_guest.store(player);
    g_scaled_hit = false;
    const int hp = MEM_H(0x6E, player);
    remaster::note_actor_hp(0, hp);
    const int delta = remaster::take_weapon_cycle_delta();
    bool text_open = false;
    for (int slot = 0; slot < 5; ++slot) {
        const int64_t work = static_cast<int64_t>(static_cast<int32_t>(0x801D8870u + static_cast<uint32_t>(slot) * 0xC4u));
        if (MEM_W(0, work) != 0) {
            text_open = true;
            break;
        }
    }
    const bool scene_pad = (MEM_BU(0xBD, player) & 0x60) != 0;
    if (delta != 0 && remaster::weapon_switch_allowed(recompui::is_context_capturing_input(), remaster::cutscene_active(), scene_pad, text_open)) {
        const uint16_t owned = MEM_HU(0, static_cast<int64_t>(static_cast<int32_t>(0x80205640u)));
        const int current = MEM_BU(0x170, player);
        const int next = remaster::next_owned_special(owned, current, delta);
        if (next >= 2) {
            int right_no = 0;
            int tbl_sel = 0;
            int carry = 0;
            remaster::weapon_equip_fields(next, right_no, tbl_sel, carry);
            MEM_BU(0x170, player) = static_cast<uint8_t>(right_no);
            MEM_BU(0x172, player) = static_cast<uint8_t>(tbl_sel);
            MEM_BU(0x44F, player) = static_cast<uint8_t>(carry);
        }
    }
    remaster::note_equipped_weapon(MEM_BU(0x170, player));
}

} // namespace

extern "C" void remaster_note_player(uint8_t* rdram, recomp_context* ctx) {
    remember_player(rdram, _arg<0, s32>(rdram, ctx));
}

extern "C" void remaster_note_player_ctx(uint8_t* rdram, recomp_context* ctx) {
    remember_player(rdram, static_cast<int32_t>(ctx->r4));
}

extern "C" void remaster_scale_damage(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    const int32_t player = g_player_guest.load();
    const int32_t victim = static_cast<int32_t>(ctx->r16);
    const int32_t amount = static_cast<int32_t>(ctx->r17);
    const bool known = guest_ram(player);
    const bool is_player = known && victim == player;
    /* Both hurt sites call this. A second call in the same player tick sees the
     * scaled amount and must not scale it again. Unknown victims are left alone
     * so Easy's outgoing boost cannot land on the player. */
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
    g_scaled_amount = scaled;
    g_scaled_hit = true;
    ctx->r17 = static_cast<gpr>(static_cast<int64_t>(scaled));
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
    /* The graphics option defaults to RT64 Expand, which already widens the view.
     * Scaling the guest matrix on top of that was not verified, so this path stays off.
     * scale_projection_matrix itself reads m00 with the halfword swap if it is used later. */
}

extern "C" void remaster_set_cutscene_active(uint8_t* rdram, recomp_context* ctx) {
    remaster::set_cutscene_active(_arg<0, s32>(rdram, ctx) != 0);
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
