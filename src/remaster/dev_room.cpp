#include "dev_room.hpp"

#include "addons.hpp"
#include "addon_feedback.hpp"
#include "remaster.hpp"
#include "remaster_addons.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace remaster::dev_room {
namespace {

enum Row {
    Weapons = 0,
    Zenny,
    Parts,
    Built,
    Health,
    Invincible,
    Addon,
    Warp,
    Count
};

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_open{false};
std::atomic<bool> g_invincible{false};
std::atomic<int> g_row{0};
std::atomic<int> g_addon{1};
std::atomic<int> g_queued_addon{1};
std::atomic<int> g_pending{0};
std::mutex g_status_mu;
std::string g_status;
bool g_back = false;
bool g_stick = false;
bool g_combo = false;

void set_status(const std::string& text) {
    std::lock_guard<std::mutex> lock(g_status_mu);
    g_status = text;
}

std::string status() {
    std::lock_guard<std::mutex> lock(g_status_mu);
    return g_status;
}

const char* row_name(int row) {
    switch (row) {
    case Weapons:
        return "Grant special weapons";
    case Zenny:
        return "Max zenny";
    case Parts:
        return "Grant part byte";
    case Built:
        return "Build every add-on";
    case Health:
        return "Refill health";
    case Invincible:
        return "Invincible";
    case Addon:
        return "Add-on";
    case Warp:
        return "Warp";
    default:
        return "";
    }
}

std::string addon_label(int number) {
    if (number >= static_cast<int>(AddonId::Grapple) && number <= static_cast<int>(AddonId::Vaults)) {
        return addon_name(static_cast<AddonId>(number));
    }
    const char* name = remaster::addons::dev_addon_name(number);
    return name[0] == '\0' ? std::string("Unknown") : std::string(name);
}

void move_row(int delta) {
    int row = g_row.load();
    row = (row + delta) % Count;
    if (row < 0) {
        row += Count;
    }
    g_row.store(row);
}

void move_addon(int delta) {
    int number = g_addon.load() + delta;
    if (number > 46) {
        number = 1;
    }
    if (number < 1) {
        number = 46;
    }
    g_addon.store(number);
}

void confirm_row() {
    const int row = g_row.load();
    if (row == Invincible) {
        const bool on = !g_invincible.load();
        g_invincible.store(on);
        set_status(on ? "Invincible on. Hits are zeroed in the hurt hook." : "Invincible off.");
        return;
    }
    if (row == Warp) {
        set_status("Warp skipped: no safe scene change in this build.");
        return;
    }
    g_queued_addon.store(g_addon.load());
    g_pending.store(row + 1);
}

void release_config_hold() {
    remaster::addon_release_config_save();
}

void toggle_menu() {
    const bool open = !g_open.load();
    g_open.store(open);
    if (open) {
        set_status("RAM only. Nothing is saved until you save.");
    } else {
        release_config_hold();
    }
}

} // namespace

bool requested(int argc, char** argv, const char* env) {
    if (env != nullptr && env[0] == '1' && env[1] == '\0') {
        return true;
    }
    if (argv == nullptr) {
        return false;
    }
    for (int i = 1; i < argc; ++i) {
        if (argv[i] != nullptr && std::strcmp(argv[i], "--dev-room") == 0) {
            return true;
        }
    }
    return false;
}

void note_launch(int argc, char** argv) {
    const char* env = std::getenv("MM64_DEV");
    set_enabled(requested(argc, argv, env));
}

void set_enabled(bool on) {
    g_enabled.store(on);
    if (!on) {
        const bool was_open = g_open.load();
        g_open.store(false);
        g_pending.store(0);
        g_invincible.store(false);
        g_back = false;
        g_stick = false;
        g_combo = false;
        if (was_open) {
            release_config_hold();
        }
    }
}

bool enabled() {
    return g_enabled.load();
}

uint16_t special_weapon_half() {
    uint16_t half = 0;
    for (int index = 0; index <= 13; ++index) {
        half = static_cast<uint16_t>(half | weapon_ownership_bit(index));
    }
    return half;
}

bool blocks_damage() {
    return g_enabled.load() && g_invincible.load();
}

bool menu_open() {
    return g_enabled.load() && g_open.load();
}

std::string line() {
    if (!menu_open()) {
        return {};
    }
    const int row = g_row.load();
    std::string text = "DEV ";
    text += std::to_string(row + 1);
    text += "/";
    text += std::to_string(Count);
    text += "  ";
    text += row_name(row);
    if (row == Invincible) {
        text += g_invincible.load() ? ": on" : ": off";
    }
    if (row == Addon) {
        const int number = g_addon.load();
        text += " #";
        text += std::to_string(number);
        text += " ";
        text += addon_label(number);
    }
    if (row == Warp) {
        text += " unavailable";
    }
    const std::string note = status();
    if (!note.empty()) {
        text += "  |  ";
        text += note;
    }
    return text;
}

bool note_key(int scancode) {
    if (!g_enabled.load()) {
        return false;
    }
    if (scancode == kKeyF10) {
        toggle_menu();
        return true;
    }
    if (!g_open.load()) {
        return false;
    }
    if (scancode == kKeyEscape) {
        g_open.store(false);
        release_config_hold();
        return true;
    }
    if (scancode == kKeyUp) {
        move_row(-1);
        return true;
    }
    if (scancode == kKeyDown) {
        move_row(1);
        return true;
    }
    if (scancode == kKeyLeft || scancode == kKeyRight) {
        if (g_row.load() == Addon) {
            move_addon(scancode == kKeyRight ? 1 : -1);
        }
        return true;
    }
    if (scancode == kKeyReturn || scancode == kKeyKpEnter) {
        confirm_row();
        return true;
    }
    /* Every key is part of the menu while it is open, including ones it
     * does not use. Otherwise Enter and the arrows reach the game. */
    return true;
}

bool note_pad(int button, bool down) {
    if (!g_enabled.load()) {
        g_back = false;
        g_stick = false;
        g_combo = false;
        return false;
    }
    if (button == kPadBack) {
        g_back = down;
    } else if (button == kPadLeftStick) {
        g_stick = down;
    }
    if (g_back && g_stick) {
        if (!g_combo) {
            g_combo = true;
            toggle_menu();
            return true;
        }
    } else {
        g_combo = false;
    }
    if (!down || !g_open.load()) {
        return false;
    }
    if (button == kPadUp) {
        move_row(-1);
        return true;
    }
    if (button == kPadDown) {
        move_row(1);
        return true;
    }
    if (button == kPadLeft || button == kPadRight) {
        if (g_row.load() == Addon) {
            move_addon(button == kPadRight ? 1 : -1);
        }
        return true;
    }
    if (button == kPadA) {
        confirm_row();
        return true;
    }
    return true;
}

void apply(remaster::guest::GuestMem& mem) {
    if (!g_enabled.load()) {
        g_pending.store(0);
        return;
    }
    const int action = g_pending.exchange(0);
    if (action == 0) {
        return;
    }
    /* RAM only. The edit also skips this frame's add-on payouts, so max
     * zenny does not complete a photo job or a guild contract. */
    remaster::addons::note_external_edit();
    const int row = action - 1;
    if (row == Weapons) {
        const uint16_t half = static_cast<uint16_t>(mem.read_u16(kWeaponGuest) | special_weapon_half());
        mem.write_u16(kWeaponGuest, half);
        set_status("Weapons written to 0x80205640.");
        return;
    }
    if (row == Zenny) {
        remaster::guest::write_zenny(mem, 65535);
        set_status("Zenny set to 65535.");
        return;
    }
    if (row == Parts) {
        mem.write_u8(kPartByteGuest, 1);
        set_status("Part byte 0x80204E00 set to 1. No other item table is confirmed.");
        return;
    }
    if (row == Built) {
        addon_force_all_built();
        remaster::addons::note_built_tools(true, true, true, true);
        set_status("Add-ons 1-23 built, including dash and grapple.");
        return;
    }
    if (row == Health) {
        /* player+0xB0 is the spawn twin of +0x6E. Writing past it draws an
         * extra life-gauge segment. */
        constexpr uint32_t kHpMaxGuest = 0x80204A60u;
        const int hp = mem.read_s16(kHpGuest);
        int cap = mem.read_s16(kHpMaxGuest);
        if (cap < 1) {
            cap = hp;
        }
        if (hp < cap) {
            mem.write_s16(kHpGuest, static_cast<int16_t>(cap));
            set_status("Health refilled to max.");
        } else {
            set_status("Health already full.");
        }
        return;
    }
    if (row == Addon) {
        const int number = g_queued_addon.load();
        if (number >= static_cast<int>(AddonId::Grapple) && number <= static_cast<int>(AddonId::Vaults)) {
            const auto id = static_cast<AddonId>(number);
            addon_force_built(id);
            if (id == AddonId::Grapple || id == AddonId::Sonar || id == AddonId::Coolant || id == AddonId::Fusion) {
                remaster::addons::note_built_tools(id == AddonId::Sonar, id == AddonId::Grapple, id == AddonId::Coolant, id == AddonId::Fusion);
            }
            const std::string name = addon_name(id);
            addon_feedback(number, kSeItem, name.c_str(), true);
            set_status(name + " built.");
            return;
        }
        set_status(remaster::addons::dev_trigger(number));
    }
}

} // namespace remaster::dev_room
