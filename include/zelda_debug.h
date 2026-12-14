#ifndef __ZELDA_DEBUG_H__
#define __ZELDA_DEBUG_H__

#include <cstdint>
#include <string>
#include <vector>

namespace zelda64 {
    struct SceneWarps {
        int index;
        std::string name;
        std::vector<std::string> entrances;
    };

    struct AreaWarps {
        std::string name;
        std::vector<SceneWarps> scenes;
    };

    extern std::vector<AreaWarps> game_warps;

    /* The debug list is a note, not a Mega Man room. Do not queue it. */
    inline constexpr const char* kResearchWarpNote = "In game, not this menu";

    /* The old debug warp packed a scene index and an entrance into the word
     * the game polls. A list that is only the research note does not queue
     * one, and an index past the list does not either. */
    inline bool queueable_warp(const std::vector<AreaWarps>& warps, int area, int scene, int entrance, uint16_t& word) {
        if (area < 0 || scene < 0 || entrance < 0) {
            return false;
        }
        if (static_cast<size_t>(area) >= warps.size()) {
            return false;
        }
        const auto& scenes = warps[static_cast<size_t>(area)].scenes;
        if (static_cast<size_t>(scene) >= scenes.size()) {
            return false;
        }
        const SceneWarps& game_scene = scenes[static_cast<size_t>(scene)];
        if (game_scene.entrances.empty() || static_cast<size_t>(entrance) >= game_scene.entrances.size()) {
            return false;
        }
        if (game_scene.entrances.size() == 1 && game_scene.entrances[0] == kResearchWarpNote) {
            return false;
        }
        word = static_cast<uint16_t>(((game_scene.index & 0xFF) << 8) | ((entrance & 0x0F) << 4));
        return true;
    }

    void do_warp(int area, int scene, int entrance);
    void set_time(uint8_t day, uint8_t hour, uint8_t minute);
}

#endif
