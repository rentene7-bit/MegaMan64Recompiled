#include "remaster_ui.h"

#include "addons.hpp"
#include "dev_room.hpp"
#include "recomp_ui.h"
#include "zelda_config.h"
#include "zelda_support.h"
#ifdef MM64R_RESEARCH
#include "research.hpp"
#endif

#include "RmlUi/Core.h"

#include <atomic>
#include <string>

namespace {

recompui::ContextId title_context = recompui::ContextId::null();
recompui::ContextId hud_context = recompui::ContextId::null();
bool hud_ready = false;
bool hud_shown = false;
bool title_ready = false;
std::atomic<bool> title_shown{false};
std::atomic<bool> title_dismissed{false};

void hide_title() {
    if (!title_shown.load() || title_context == recompui::ContextId::null()) {
        title_shown.store(false);
        return;
    }
    if (recompui::is_context_shown(title_context)) {
        recompui::hide_context(title_context);
    }
    title_shown.store(false);
}

} // namespace

void remaster_ui::init() {
    if (title_ready) {
        return;
    }
    title_context = recompui::create_context(zelda64::get_asset_path("remaster_title.rml"));
    title_context.set_captures_input(false);
    title_context.set_captures_mouse(false);
    if (Rml::ElementDocument* document = title_context.get_document()) {
        document->Hide();
    }
    title_ready = true;
}

void remaster_ui::show_title_overlay() {
    init();
    if (!title_ready || title_shown.load()) {
        return;
    }
    title_context.set_captures_input(false);
    title_context.set_captures_mouse(false);
    recompui::show_context(title_context, "");
    title_shown.store(true);
}

void remaster_ui::on_game_buttons(uint16_t buttons) {
    /* Game thread. Only record the press. draw_hook applies it on the UI thread. */
    if (!title_shown.load() || (buttons & (0x8000u | 0x1000u)) == 0) {
        return;
    }
    title_dismissed.store(true);
}

void update_addon_hud(bool game_started) {
    if (!hud_ready) {
        hud_context = recompui::create_context(zelda64::get_asset_path("addon_hud.rml"));
        hud_context.set_captures_input(false);
        hud_context.set_captures_mouse(false);
        if (Rml::ElementDocument* document = hud_context.get_document()) {
            document->Hide();
        }
        hud_ready = true;
    }
    std::string line = game_started ? remaster::addon_hud_line() : std::string();
    const std::string dev_line = remaster::dev_room::line();
    if (!dev_line.empty()) {
        line = dev_line + (line.empty() ? "" : "  |  ") + line;
    }
#ifdef MM64R_RESEARCH
    if (game_started) {
        const char* menu = mm64r::warp_menu_line();
        const char* banner = mm64r::warp_banner();
        if (menu != nullptr && menu[0] != '\0') {
            line = std::string(menu) + (line.empty() ? "" : "  ") + line;
        }
        if (banner != nullptr && banner[0] != '\0') {
            if (!line.empty()) {
                line += "  ";
            }
            line += banner;
        }
    }
#endif
    Rml::ElementDocument* document = hud_context.get_document();
    if (document == nullptr) {
        return;
    }
    if (line.empty()) {
        if (hud_shown) {
            recompui::hide_context(hud_context);
            hud_shown = false;
        }
        return;
    }
    if (Rml::Element* row = document->GetElementById("addon-hud")) {
        row->SetInnerRML(line);
    }
    if (!hud_shown) {
        hud_context.set_captures_input(false);
        hud_context.set_captures_mouse(false);
        recompui::show_context(hud_context, "");
        hud_shown = true;
    }
}

void remaster_ui::on_frame(bool game_started) {
    if (remaster::addon_take_config_dirty()) {
        zelda64::save_config();
    }
    update_addon_hud(game_started);
    if (!game_started) {
        title_dismissed.store(false);
        if (title_shown.load()) {
            hide_title();
        }
        return;
    }
    if (title_dismissed.load()) {
        if (title_shown.load()) {
            hide_title();
        }
        return;
    }
    if (!title_shown.load()) {
        show_title_overlay();
    }
}
