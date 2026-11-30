#include "remaster_ui.h"

#include "recomp_ui.h"
#include "zelda_support.h"

#include "RmlUi/Core.h"

#include <atomic>

namespace {

recompui::ContextId title_context = recompui::ContextId::null();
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

void remaster_ui::on_frame(bool game_started) {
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
