#ifndef REMASTER_API_H
#define REMASTER_API_H

#include <cstdint>

#include "recomp.h"

extern "C" {
void remaster_patch_flags(uint8_t* rdram, recomp_context* ctx);
void remaster_fade_steps(uint8_t* rdram, recomp_context* ctx);
void remaster_bilerp_mode(uint8_t* rdram, recomp_context* ctx);
void remaster_adjust_fog(uint8_t* rdram, recomp_context* ctx);
void remaster_scale_projection(uint8_t* rdram, recomp_context* ctx);
void remaster_set_cutscene_active(uint8_t* rdram, recomp_context* ctx);
void remaster_consume_cutscene_skip(uint8_t* rdram, recomp_context* ctx);
void remaster_play_voice(uint8_t* rdram, recomp_context* ctx);
void remaster_xa_line(uint8_t* rdram, recomp_context* ctx);
void remaster_xa_stop(uint8_t* rdram, recomp_context* ctx);
void remaster_text_pointer(uint8_t* rdram, recomp_context* ctx);
void remaster_shrink_wait(uint8_t* rdram, recomp_context* ctx);
void remaster_shrink_wait_pre(uint8_t* rdram, recomp_context* ctx);
void remaster_note_player(uint8_t* rdram, recomp_context* ctx);
void remaster_note_player_ctx(uint8_t* rdram, recomp_context* ctx);
void remaster_player_motion(uint8_t* rdram, recomp_context* ctx);
void remaster_scale_damage(uint8_t* rdram, recomp_context* ctx);
void remaster_enemy_pool(uint8_t* rdram, recomp_context* ctx);
void remaster_retarget_player(uint8_t* rdram, recomp_context* ctx);
void remaster_note_boss_bar(uint8_t* rdram, recomp_context* ctx);
void remaster_addons_on_player(uint8_t* rdram, recomp_context* ctx);
void remaster_scale_move(uint8_t* rdram, recomp_context* ctx);
void remaster_chest_reward(uint8_t* rdram, recomp_context* ctx);
void remaster_shot_spawn(uint8_t* rdram, recomp_context* ctx);
void remaster_shot_hit(uint8_t* rdram, recomp_context* ctx);
void remaster_scene_reload(uint8_t* rdram, recomp_context* ctx);
void remaster_warp_pad(uint8_t* rdram, recomp_context* ctx);
void remaster_warp_frame(uint8_t* rdram, recomp_context* ctx);
void remaster_warp_flag_test(uint8_t* rdram, recomp_context* ctx);
void remaster_warp_flag_set(uint8_t* rdram, recomp_context* ctx);
void recomp_get_camera_inputs(uint8_t* rdram, recomp_context* ctx);
}

#endif
