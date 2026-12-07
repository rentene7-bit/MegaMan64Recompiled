#ifndef MM64R_DEV_ROOM_HPP
#define MM64R_DEV_ROOM_HPP

#include "remaster_guest.hpp"

#include <cstdint>
#include <string>

/* Play-test menu. It is compiled on this branch and stays inert unless the
 * process was started with --dev-room or MM64_DEV=1. It never toggles the
 * remaster, and it never writes a save file. */

namespace remaster::dev_room {

/* SDL scancodes. Tests pass these without linking SDL. */
constexpr int kKeyF10 = 67;
constexpr int kKeyReturn = 40;
constexpr int kKeyEscape = 41;
constexpr int kKeyRight = 79;
constexpr int kKeyLeft = 80;
constexpr int kKeyDown = 81;
constexpr int kKeyUp = 82;
constexpr int kKeyKpEnter = 88;

/* SDL_GameControllerButton values. */
constexpr int kPadA = 0;
constexpr int kPadBack = 4;
constexpr int kPadLeftStick = 7;
constexpr int kPadUp = 11;
constexpr int kPadDown = 12;
constexpr int kPadLeft = 13;
constexpr int kPadRight = 14;

bool requested(int argc, char** argv, const char* env);
void note_launch(int argc, char** argv);
void set_enabled(bool on);
bool enabled();

/* Bits 15..2 of the weapon halfword: index 0, the buster at index 1, and
 * specials 2..13. Index N is bit 15-N. Indices 14 and 15 stay clear. */
uint16_t special_weapon_half();

bool blocks_damage();
bool menu_open();
std::string line();

/* True when the event was used by the menu and should not reach the game. */
bool note_key(int scancode);
bool note_pad(int button, bool down);

void apply(remaster::guest::GuestMem& mem);

} // namespace remaster::dev_room

#endif
