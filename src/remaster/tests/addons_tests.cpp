#include "addons.hpp"
#include "addon_feedback.hpp"
#include "addon_tools.hpp"
#include "tally.hpp"
#include "remaster_addons.hpp"
#include "play_gate.h"

#include <iostream>
#include <string>

namespace {

int g_failed = 0;

void expect(bool ok, const char* name) {
    test_tally(ok, name);
    if (!ok) {
        g_failed += 1;
    }
}

remaster::AddonView rich() {
    remaster::AddonView world;
    world.area = 0;
    world.zenny = 500000;
    world.hp = 80;
    world.tutorial_done = true;
    return world;
}

} // namespace

int run_addon_tests() {
    using namespace remaster;
    addon_reset();

    AddonView world = rich();
    AddonEdit tick = addon_tick(world);
    expect(tick.note.find("speaker") != std::string::npos, "tutorial grants sonar junk");
    expect(!addon_built(AddonId::Sonar), "sonar is not built yet");

    AddonEdit built = addon_command(AddonVerb::Build, AddonId::Sonar, world);
    expect(built.zenny_delta == -1500, "sonar costs 1500");
    expect(addon_built(AddonId::Sonar), "sonar is built");
    expect(addon_built_flag(AddonId::Sonar) == kAddonFlagOrigin + 2, "sonar flag is 0xC02");

    world.area = 0;
    addon_reset();
    addon_command(AddonVerb::FindJunk, AddonId::Sonar, world);
    addon_command(AddonVerb::Build, AddonId::Sonar, world);
    AddonEdit marked = addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    expect(marked.flag_count == 1, "ping sets a mark flag");
    AddonEdit vault = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(vault.zenny_delta == 0, "area 0 vault waits for the room change");
    addon_note_vault_sent();
    AddonEdit paid = addon_settle_vault(0, 3);
    expect(paid.zenny_delta == 800, "area 0 vault pays 800 after the warp");
    AddonEdit again = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(again.zenny_delta == 0, "vault does not pay twice");

    world.area = 0x13;
    AddonEdit need_grapple = addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    expect(need_grapple.flag_count == 1, "second ruin pings");
    AddonEdit locked = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(locked.zenny_delta == 0, "grapple vault stays shut");
    addon_command(AddonVerb::FindJunk, AddonId::Grapple, world);
    addon_command(AddonVerb::Build, AddonId::Grapple, world);
    AddonEdit opened = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(opened.zenny_delta == 0, "grapple vault waits for the corridor");
    addon_note_vault_sent();
    opened = addon_settle_vault(0x13, 12);
    expect(opened.zenny_delta == 1200, "grapple vault pays 1200 after the warp");

    addon_command(AddonVerb::FindJunk, AddonId::Magnet, world);
    addon_command(AddonVerb::Build, AddonId::Magnet, world);
    world.area = 0x1A;
    addon_command(AddonVerb::FindJunk, AddonId::Arc, world);
    addon_command(AddonVerb::Build, AddonId::Arc, world);
    addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    AddonEdit magnet = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    addon_note_vault_sent();
    magnet = addon_settle_vault(0x1A, 6);
    expect(magnet.zenny_delta == 800 + 800 + 200, "arc vault adds the magnet bonus");

    addon_reset();
    world = rich();
    world.vanilla_right_chest = true;
    addon_tick(world);
    expect(addon_status_line(AddonId::Grapple).find("junk") != std::string::npos, "right chest leaves grapple junk");

    addon_command(AddonVerb::FindJunk, AddonId::Sonar, world);
    addon_command(AddonVerb::Build, AddonId::Sonar, world);
    addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    addon_note_vault_sent();
    expect(addon_settle_vault(0, 3).zenny_delta == 800, "deep gate waits until the vault room loads");
    addon_command(AddonVerb::FindJunk, AddonId::DeepGate, world);
    addon_command(AddonVerb::Build, AddonId::DeepGate, world);
    AddonEdit floor1 = addon_command(AddonVerb::DeepPush, AddonId::DeepGate, world);
    expect(floor1.zenny_delta == 0, "deep gate does not bank on the way down");
    addon_command(AddonVerb::DeepPush, AddonId::DeepGate, world);
    AddonEdit banked = addon_command(AddonVerb::DeepExtract, AddonId::DeepGate, world);
    expect(banked.zenny_delta == 150 + 300, "two floors bank 450");

    AddonEdit down = addon_command(AddonVerb::DeepPush, AddonId::DeepGate, world);
    expect(down.zenny_delta == 0, "third floor is unbanked");
    world.hp = 0;
    AddonEdit dead = addon_tick(world);
    expect(dead.note.find("Unbanked") != std::string::npos, "death drops unbanked loot");
    AddonEdit empty = addon_command(AddonVerb::DeepExtract, AddonId::DeepGate, world);
    expect(empty.zenny_delta == 0, "extract after death banks nothing");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Pierce, world);
    addon_command(AddonVerb::FindJunk, AddonId::Bounce, world);
    addon_command(AddonVerb::Build, AddonId::Pierce, world);
    addon_command(AddonVerb::Build, AddonId::Bounce, world);
    AddonEdit early = addon_command(AddonVerb::Fuse, AddonId::Fusion, world);
    expect(!addon_built(AddonId::Fusion), "fusion waits for maxed parts");
    addon_command(AddonVerb::Upgrade, AddonId::Pierce, world);
    addon_command(AddonVerb::Upgrade, AddonId::Bounce, world);
    AddonEdit fused = addon_command(AddonVerb::Fuse, AddonId::Fusion, world);
    expect(fused.zenny_delta == -20000, "fusion spends 20,000");
    expect(addon_built(AddonId::Fusion), "hybrid exists");
    expect(addon_level(AddonId::Pierce) == 0, "low-tier parts are consumed");

    const std::string blob = addon_save_blob();
    addon_reset();
    expect(!addon_built(AddonId::Fusion), "reset clears fusion");
    addon_load_blob(blob);
    expect(addon_built(AddonId::Fusion), "save blob restores fusion");
    addon_load_blob("nope");
    expect(!addon_built(AddonId::Fusion), "bad blob does not keep stale state");

    addon_reset();
    world = rich();
    world.hp = 20;
    world.hp_max = 50;
    addon_command(AddonVerb::FindJunk, AddonId::Relay, world);
    addon_command(AddonVerb::Build, AddonId::Relay, world);
    AddonEdit heal = addon_tick(world);
    expect(heal.hp_delta == 30 && heal.field_save && heal.hp_cap == 50, "pocket relay heals up to the known max");
    AddonEdit second = addon_tick(world);
    expect(second.hp_delta == 0, "pocket relay does not repeat in the same ruin");

    AddonEdit poor = addon_command(AddonVerb::Build, AddonId::Sentry, AddonView{});
    expect(poor.zenny_delta == 0, "a build without junk or zenny spends nothing");

    ShotSpawn light;
    light.charge_built = true;
    light.charge_meter = 2;
    light.half = kShotLight;
    ShotSpawnOut still = adjust_shot_spawn(light);
    expect(still.half == kShotLight && !still.heavy, "a short hold stays a light shot");
    light.charge_meter = 3;
    ShotSpawnOut heavy = adjust_shot_spawn(light);
    expect(heavy.half == kShotHeavy && heavy.heavy && heavy.zero_rapid, "a full hold is the heavy shot");

    ShotHit hit;
    hit.alive = 0x80;
    hit.vel_x = 5;
    hit.vel_z = -2;
    hit.pierce = true;
    ShotHitOut passed = adjust_shot_hit(hit);
    expect(passed.keep && passed.alive == 0 && (passed.tag & 1) != 0, "pierce keeps the shot");
    hit.tag = passed.tag;
    hit.pierce = false;
    hit.bounce = true;
    ShotHitOut bounced = adjust_shot_hit(hit);
    expect(bounced.keep && bounced.vel_x == -5 && bounced.vel_z == 2, "bounce reverses the shot");
    hit.tag = bounced.tag;
    hit.bounce = false;
    hit.arc = true;
    hit.vel_x = 5;
    ShotHitOut chained = adjust_shot_hit(hit);
    expect(chained.chain && chained.keep, "arc chain lets the shot continue");
    hit.tag = chained.tag;
    ShotHitOut done = adjust_shot_hit(hit);
    expect(!done.keep, "a shot dies after pierce, bounce, and arc");

    OutgoingHit blow;
    blow.amount = 4;
    blow.heavy = true;
    blow.chain = true;
    OutgoingHitOut scaled = adjust_outgoing_hit(blow);
    expect(scaled.amount == 24 && !scaled.heavy_left && !scaled.chain_left, "heavy and chain multiply once");
    blow.victim_is_player = true;
    OutgoingHitOut player_hit = adjust_outgoing_hit(blow);
    expect(player_hit.amount == 4, "player hits are not boosted");

    expect(fusion_part_byte(9, 4) == 4, "fusion keeps the smaller part byte");
    expect(fusion_part_byte(0, 0) == 1, "an empty pair writes the low hybrid");

    MoveStep move;
    move = step_motion(move, true, false, false);
    expect(move.vel_x == 12 && move.dash_left == 7, "dash adds the existing velocity step");
    expect(player_speed_commit_safe(), "the move wrapper can take a local boost");
    int capped_x = 0;
    int capped_z = 0;
    cap_local_boost(0x280, 0, 0x40, 0, 0x18, capped_x, capped_z);
    expect(capped_x == 0x280 + 0x18 && capped_z == 0, "the added step stays under the body margin");
    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Dash, world);
    addon_command(AddonVerb::Build, AddonId::Dash, world);
    addon_command(AddonVerb::UseGear, AddonId::Dash, world);
    LocalBoost first = take_local_boost(false);
    expect(first.add_x == 0 && first.sound_id == 0, "a text box or cutscene does not spend the dash");
    first = take_local_boost(true);
    expect(first.add_x == 0x18 && first.sound_id == 0x8C, "the first dash frame uses the boost sound");
    LocalBoost later = take_local_boost(true);
    expect(later.add_x == 0x18 && later.sound_id == 0, "later dash frames stay quiet");
    MoveStep kick;
    kick = step_motion(kick, false, true, true);
    expect(kick.vel_z == 12 && kick.kicked, "wall kick only fires in a shaft");
    MoveStep blocked = step_motion(MoveStep{}, false, true, false);
    expect(blocked.vel_z == 0 && !blocked.kicked, "wall kick does not fire in an old room");
    expect(!shaft_area(0), "area 0 is the guild, not a shaft");
    expect(shaft_area(0x13) && shaft_area(0x1A), "the marked ruins are the shaft areas");
    expect(!moji_box_open(0x00508000u), "a closed message word does not block controls");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::WallKick, world);
    addon_command(AddonVerb::Build, AddonId::WallKick, world);
    MoveStep guild = addon_take_motion(512, 0, shaft_area(0), 10, 20);
    expect(guild.vel_x == 512, "a built wall kick leaves the guild walk alone");
    MoveStep guild_again = addon_take_motion(512, 0, shaft_area(0), 10, 20);
    expect(guild_again.vel_x == 512, "a second guild sample does not reverse walk speed");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Dash, world);
    addon_command(AddonVerb::Build, AddonId::Dash, world);
    addon_command(AddonVerb::UseGear, AddonId::Dash, world);
    addon_take_motion(0, 0, false, 1, 1);
    LocalBoost kept = take_local_boost(true);
    expect(kept.add_x == 0x18 && kept.sound_id == 0x8C, "the player entry does not cancel the dash");
    addon_reset();
    addon_command(AddonVerb::FindJunk, AddonId::Grapple, world);
    addon_command(AddonVerb::Build, AddonId::Grapple, world);
    addon_command(AddonVerb::UseGear, AddonId::Grapple, world);
    addon_take_motion(0, 0, false, 2, 2);
    LocalBoost yank = take_local_boost(true);
    expect(yank.add_x == 0x18 && yank.sound_id == 0x9F, "the player entry does not cancel the grapple");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Sonar, world);
    addon_command(AddonVerb::Build, AddonId::Sonar, world);
    expect(tools::sonar(), "sonar() matches the built tool");
    expect(tools::tool_hooks().sonar && !tools::fusion(), "ToolHooks reports sonar only");
    expect(tools::kFlagLo == 0xC00 && tools::kFlagHi == 0xCFF, "published flag range is 0xC00-0xCFF");
    addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    addon_note_vault_sent();
    addon_settle_vault(0, 3);
    addon_command(AddonVerb::FindJunk, AddonId::DeepGate, world);
    addon_command(AddonVerb::Build, AddonId::DeepGate, world);
    addon_command(AddonVerb::DeepPush, AddonId::DeepGate, world);
    expect(tools::deep_gate_floor() == 1, "deep gate floor is visible to the other branch");
    expect(addon_take_scene_reload(), "descending requests the scene reload");
    tools::note_deep_gate_floor(4);
    expect(tools::deep_gate_floor() == 4, "the other branch can record a floor");
    OutgoingHit soaked;
    soaked.amount = 8;
    soaked.victim_is_player = true;
    soaked.decoy = true;
    expect(adjust_outgoing_hit(soaked).amount == 4, "decoy halves damage taken");

    OutgoingHit cold;
    cold.amount = 5;
    cold.coolant = true;
    OutgoingHitOut slowed = adjust_outgoing_hit(cold);
    expect(slowed.amount == 10 && slowed.zero_velocity, "coolant hits harder and stops the victim");

    ShotHit disc_hit;
    disc_hit.alive = 0x80;
    disc_hit.vel_x = 4;
    disc_hit.disc = true;
    ShotHitOut bounce1 = adjust_shot_hit(disc_hit);
    disc_hit.tag = bounce1.tag;
    ShotHitOut bounce2 = adjust_shot_hit(disc_hit);
    disc_hit.tag = bounce2.tag;
    ShotHitOut bounce3 = adjust_shot_hit(disc_hit);
    disc_hit.tag = bounce3.tag;
    expect(bounce1.keep && bounce2.keep && bounce3.keep, "the disc bounces three times");
    expect(!adjust_shot_hit(disc_hit).keep, "the disc dies on the fourth impact");
    OutgoingHit disc_damage;
    disc_damage.amount = 2;
    disc_damage.disc = true;
    expect(adjust_outgoing_hit(disc_damage).amount == 6, "disc hits deal triple damage");

    ShotSpawn overheated;
    overheated.locked = true;
    overheated.half = kShotLight;
    expect(adjust_shot_spawn(overheated).locked && adjust_shot_spawn(overheated).half == 0, "overclock lock suppresses the shot");

    OutgoingHit skilled;
    skilled.amount = 4;
    skilled.mastery = 2;
    expect(adjust_outgoing_hit(skilled).amount == 6, "mastery adds its perk");

    OutgoingHit soft;
    soft.amount = 8;
    soft.bounce_penalty = true;
    expect(adjust_outgoing_hit(soft).amount == 6, "bounce lens lowers attack");

    OutgoingHit yanked;
    yanked.amount = 3;
    yanked.yank = true;
    OutgoingHitOut pull = adjust_outgoing_hit(yanked);
    expect(pull.amount == 6 && !pull.yank_left, "grapple yank spends itself");

    OutgoingHit pulse;
    pulse.amount = 4;
    pulse.stagger = 2;
    OutgoingHitOut pulsed = adjust_outgoing_hit(pulse);
    expect(pulsed.zero_velocity && pulsed.stagger_left == 1, "sonar stagger stops the victim");

    OutgoingHit shove;
    shove.amount = 4;
    shove.resonance = true;
    expect(adjust_outgoing_hit(shove).knockback == 8, "resonance knocks the victim back");

    addon_reset();
    expect(lantern_fog_bonus() == 0, "lantern is dark until it is built");
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Lantern, world);
    addon_command(AddonVerb::Build, AddonId::Lantern, world);
    expect(lantern_fog_bonus() == 150, "lantern pushes fog");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Magnet, world);
    addon_command(AddonVerb::Build, AddonId::Magnet, world);
    world.zenny = 40;
    addon_tick(world);
    world.zenny = 80;
    AddonEdit caught = addon_tick(world);
    expect(caught.zenny_delta == 10, "magnet adds a quarter of a small gain");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Sentry, world);
    addon_command(AddonVerb::Build, AddonId::Sentry, world);
    addon_note_victim(0, 0x03201100u);
    int sentry_hits = 0;
    for (int i = 0; i < 45; ++i) {
        sentry_hits += addon_take_sentry_damage();
    }
    expect(sentry_hits == 4, "sentry chips the last actor once it is due");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Sonar, world);
    addon_command(AddonVerb::Build, AddonId::Sonar, world);
    addon_command(AddonVerb::FindJunk, AddonId::Grapple, world);
    addon_command(AddonVerb::Build, AddonId::Grapple, world);
    world.area = 0x13;
    addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    AddonEdit grabbed = addon_command(AddonVerb::UseGear, AddonId::Grapple, world);
    expect(grabbed.zenny_delta == 0, "grapple action requests the vault");
    addon_note_vault_sent();
    grabbed = addon_settle_vault(0x13, 12);
    expect(grabbed.zenny_delta == 1200, "grapple action pays after the room changes");
    VaultDoor door;
    expect(addon_peek_vault_door(door) && door.area == 0x13 && door.room == 12, "grapple vault requests the corridor");
    expect(door.x == 192 && door.y == -1 && door.z == -352 && door.yaw == 0, "corridor arrival matches the door trace");

    addon_reset();
    expect(!near_flutter_vault_door(0, 0, 0), "the flutter door is a specific spot");
    expect(near_flutter_vault_door(-479, -151, -223), "the traced press is at the flutter door");
    AddonEdit away = addon_flutter_vault(0x1B, 6, 0, 0, 0, true, true);
    expect(away.zenny_delta == 0, "c-down away from the door does not open it");
    AddonEdit closed = addon_flutter_vault(0x1B, 6, -479, -151, -223, true, false);
    expect(closed.zenny_delta == 0, "the flutter vault stays shut without sonar");
    AddonEdit opened_door = addon_flutter_vault(0x1B, 6, -490, -151, -210, true, true);
    expect(opened_door.zenny_delta == 0, "sonar and c-down request the flutter door");
    addon_note_vault_sent();
    opened_door = addon_settle_vault(0x1B, 7);
    expect(opened_door.zenny_delta == 800, "the flutter vault pays after room 7 loads");
    expect(addon_peek_vault_door(door) && door.area == 0x1B && door.room == 7, "the press requests room 7");
    expect(door.x == 192 && door.y == -1 && door.z == -352 && door.yaw == 0, "room 7 arrival matches the trace");
    AddonEdit twice = addon_flutter_vault(0x1B, 6, -479, -151, -223, true, true);
    expect(twice.zenny_delta == 0, "the flutter vault pays once");
    expect(addon_peek_vault_door(door) && door.room == 7, "a later press requests the door again");

    ShotSeek seek;
    seek.seek = true;
    seek.from_x = 0;
    seek.from_z = 0;
    seek.to_x = 0x50000;
    seek.to_z = -0x20000;
    ShotSeekOut steered = steer_shot(seek);
    expect(steered.vel_x > 0 && steered.vel_z < 0, "arc chain steers toward the last victim");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Sentry, world);
    addon_command(AddonVerb::Build, AddonId::Sentry, world);
    addon_command(AddonVerb::UseGear, AddonId::Sentry, world);
    expect(addon_take_plant(), "sentry action plants the next shot");
    expect(!addon_take_plant(), "only one shot is planted");
    PlantTick planted;
    planted.lives = 2;
    planted.alive = 0x80;
    PlantTickOut stayed = plant_shot_tick(planted);
    expect(stayed.keep && stayed.lives == 1, "a planted shot stays and counts down");

    WallTouch touching;
    touching.vel_x = 10;
    touching.vel_z = 0;
    touching.stuck = true;
    touching.in_shaft = true;
    touching.built = true;
    WallTouchOut bounced_off = wall_contact(touching);
    expect(bounced_off.kicked && bounced_off.vel_x == -10, "wall kick reverses a stuck step in a shaft");
    touching.in_shaft = false;
    expect(!wall_contact(touching).kicked, "wall kick ignores a stuck step outside a shaft");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Decoy, world);
    addon_command(AddonVerb::Build, AddonId::Decoy, world);
    while (addon_selected() != AddonId::Decoy) {
        addon_request_cycle(1);
    }
    addon_request_special();
    AddonEdit beacon = addon_apply_requests(world);
    expect(beacon.note.find("no field action") == std::string::npos, "decoy has a field action");
    expect(addon_decoy_ticks() == 180, "the decoy action places the beacon");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Analyzer, world);
    addon_command(AddonVerb::Build, AddonId::Analyzer, world);
    addon_set_lock_hp(40);
    addon_note_enemy_hit(12, 7);
    const std::string hud = addon_hud_line();
    expect(hud.find("HP 40") != std::string::npos && hud.find("hit 7") != std::string::npos, "analyzer shows the lock-on hp and the last hit");
    expect(kFireButton == 0x8000 && kJumpButton == 0x4000, "fire is B on the held word");
    expect(lock_on_slot(0x23) == 3 && lock_on_slot(0x24) == 4, "lock-on class 0x20 is an npc slot");
    expect(lock_on_slot(0) == -1 && lock_on_slot(3) == -1, "a clear lock id is not an enemy slot");
    expect(enemy_slot_live(0x80000000u, 0, 1) && !enemy_slot_live(0, 0, 1), "a live enemy needs its spawn bit");
    expect(!enemy_slot_live(0x80000000u, 0, 0), "despawn clears the actor header before the mask bit");
    expect(!enemy_header_targetable(0x07) && enemy_header_targetable(1), "a chest header is not a fighter");
    EnemySpot spots[3];
    spots[0] = {0, 0, true};
    spots[1] = {100, 0, true};
    spots[2] = {10, 0, true};
    int ox = 0;
    int oz = 0;
    expect(nearest_other_enemy(spots, 3, 0, 0, 0, &ox, &oz) == 2 && ox == 10, "arc chain picks the nearest other enemy");
    spots[0].live = false;
    expect(nearest_other_enemy(spots, 3, 0, 0, -1, &ox, &oz) == 2, "a chest slot is not a chain or analyzer target");
    DropNudge nudge;
    nudge.drop_x = 0;
    nudge.drop_z = 0;
    nudge.player_x = 100;
    nudge.player_z = -3;
    DropNudgeOut pulled = nudge_drop(nudge);
    expect(pulled.x == 8 && pulled.z == -3, "magnet steps a drop toward the player");

    addon_reset();
    expect(resonance_zoom_q8(256) == 256, "projection stays put without resonance");
    int frozen = 0;
    addon_start_freeze();
    for (int i = 0; i < 30; ++i) {
        if (addon_freeze_step()) {
            frozen += 1;
        }
    }
    expect(frozen == 24, "coolant keeps a victim frozen for 24 steps");
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Resonance, world);
    addon_command(AddonVerb::Build, AddonId::Resonance, world);
    expect(resonance_zoom_q8(256) == 224, "resonance narrows the projection");
    addon_command(AddonVerb::UseGear, AddonId::Resonance, world);
    expect(resonance_zoom_q8(256) == 256, "resonance can be turned off");
    addon_command(AddonVerb::UseGear, AddonId::Resonance, world);
    expect(resonance_zoom_q8(256) == 224, "resonance can be turned back on");
    seek.to_x = 0;
    seek.to_z = 0;
    expect(steer_shot(seek).vel_x == 0, "arc chain keeps its velocity without a victim");

    addon_reset();
    world = rich();
    addon_bind_story("slot-a.bin|");
    addon_command(AddonVerb::FindJunk, AddonId::Sonar, world);
    addon_command(AddonVerb::Build, AddonId::Sonar, world);
    addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    const std::string saved = addon_save_blob();
    addon_bind_story("slot-b.bin|");
    AddonEdit other = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(other.note.find("No marked") != std::string::npos, "a second save file starts with no vault mark");
    addon_reset();
    addon_load_blob(saved);
    AddonEdit unbound = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(unbound.note.find("No marked") != std::string::npos, "a new game does not inherit another file's mark");
    addon_bind_story("slot-a.bin|");
    AddonEdit restored = addon_command(AddonVerb::OpenVault, AddonId::Vaults, world);
    expect(restored.note.find("Waiting") != std::string::npos, "the marked save still has its ping");

    addon_reset();
    world = rich();
    world.area = 0x13;
    addon_command(AddonVerb::FindJunk, AddonId::Sonar, world);
    addon_command(AddonVerb::Build, AddonId::Sonar, world);
    addon_feedback_reset();
    AddonEdit pinged = addon_command(AddonVerb::Ping, AddonId::Sonar, world);
    expect(pinged.note.find("marked") != std::string::npos, "sonar ping still marks a vault");
    expect(addon_feedback_line().find("Sonar marked") != std::string::npos, "sonar ping is on the addon hud");
    int se = -1;
    expect(addon_feedback_take_se(se) && se == kSePing, "sonar ping queues MusStartEffect index 1");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Dash, world);
    addon_command(AddonVerb::Build, AddonId::Dash, world);
    addon_command(AddonVerb::UseGear, AddonId::Dash, world);
    expect(!addon_feedback_take_se(se), "dash does not take a cue");
    expect(addon_feedback_line().empty(), "dash does not write the addon hud");

    addon_reset();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Grapple, world);
    addon_command(AddonVerb::Build, AddonId::Grapple, world);
    addon_command(AddonVerb::UseGear, AddonId::Grapple, world);
    expect(!addon_feedback_take_se(se), "grapple does not take a cue");
    expect(addon_feedback_line().empty(), "grapple does not write the addon hud");

    remaster::addons::reset();
    remaster::addon_feedback_reset();
    remaster::addons::note_zenny(0);
    remaster::addons::on_world(0x1A, 2, 0);
    expect(!remaster::addons::start_collapse(1, 1.0), "entering the gate starts the collapse dig");
    int dig_se = -1;
    expect(remaster::addon_feedback_take_se(dig_se) && dig_se == kSeAlert, "the dig queues MusStartEffect index 8");
    remaster::addons::on_field_action(0x1A, 2, remaster::addons::kActionButton);
    expect(remaster::addons::collapse_banked(), "C-down banks the dig");
    expect(!remaster::addons::journals_complete(), "one gate page is not the whole journal");

    remaster::addons::reset();
    remaster::addon_feedback_reset();
    remaster::addons::note_zenny(400);
    remaster::addons::on_field_action(0x13, 0, remaster::addons::kActionButton);
    expect(remaster::addons::zenny() == 600, "the market photo pays 300 and the appraiser takes 100");
    expect(remaster::addon_feedback_line().find("Appraised") != std::string::npos, "the appraisal is on the hud");

    remaster::addons::reset();
    remaster::addon_feedback_reset();
    remaster::addons::on_world(0x17, 0, 0);
    remaster::addons::on_field_action(0x1A, 0, remaster::addons::kActionButton);
    expect(remaster::addons::sparring_hp() > 0, "C-down after the boss district starts a sparring machine");
    remaster::addons::note_fighter_defeated(1000);
    expect(remaster::addons::sparring_hp() == 0, "a fighter defeat finishes the machine");

    remaster::addons::on_world(0x00, 0, 0);
    expect(remaster::addon_feedback_line().find("city") != std::string::npos || remaster::addon_feedback_line().find("island") != std::string::npos
        || remaster::addon_feedback_line().find("roofs") != std::string::npos || remaster::addon_feedback_line().find("ruins") != std::string::npos,
        "returning to the tower shows an epilogue");

    remaster::addons::note_range_score_hit(2, 40);
    remaster::addons::note_range_score_hit(2, 10);
    expect(remaster::addons::best_range_score(2) == 40, "a lighter hit does not erase the range best");

    const remaster::addons::EliteApply elite_elsewhere = remaster::addons::apply_elite_hit(0x13, 20, 5);
    expect(!elite_elsewhere.used, "elites are only the mirror gate");

    remaster::addons::on_field_action(0x12, 1, remaster::addons::kActionButton);
    expect(remaster::addon_feedback_line().find("arm mesh") != std::string::npos, "paint says the arm mesh is unchanged");

    addon_reset();
    const std::string before_dev = addon_save_blob();
    addon_hold_config_save();
    world = rich();
    addon_command(AddonVerb::FindJunk, AddonId::Dash, world);
    addon_command(AddonVerb::Build, AddonId::Dash, world);
    addon_mark_config_dirty();
    expect(addon_config_save_held() && !addon_take_config_dirty(), "a dev edit does not queue general.json");
    expect(addon_save_blob() == before_dev, "settings save keeps the pre-dev add-on blob");
    expect(addon_built(AddonId::Dash), "the dev build still applies in memory");

    return g_failed;
}
