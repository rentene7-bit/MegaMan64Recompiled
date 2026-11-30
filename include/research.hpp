#ifndef MM64_RESEARCH_HPP
#define MM64_RESEARCH_HPP

#include <cstdint>

struct SDL_Window;

namespace mm64r {

void note_rdram(uint8_t* rdram);
void note_window(SDL_Window* window);
void on_vi();
bool script_active();
void apply_input(uint16_t* buttons, float* x, float* y);
bool wants_autostart();

/* Add-ons A owns mm64r::install_quit_signals. This branch keeps a private
 * pair so the two objects can link. */
namespace addons_b {
void install_quit_signals();
bool quit_requested();
}

} // namespace mm64r

#endif
