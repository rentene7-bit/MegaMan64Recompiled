#ifndef GRAPHICS_POLICY_HPP
#define GRAPHICS_POLICY_HPP

/* The remaster used to force linear filtering and three-point sampling on
 * every GPU. Those stay with the graphics config. Windows Auto still picks
 * Vulkan, because RT64's Automatic choice selects D3D12 and that faults in
 * amdxc64.dll. Linux and the other platforms stay on Automatic. */

namespace remaster {

constexpr bool renderer_forces_texture_filtering() {
    return false;
}

enum class AutoGraphicsApi {
    Automatic,
    Vulkan
};

inline AutoGraphicsApi auto_graphics_api(bool windows) {
    return windows ? AutoGraphicsApi::Vulkan : AutoGraphicsApi::Automatic;
}

}

#endif
