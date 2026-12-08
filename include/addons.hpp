#ifndef MM64R_ADDONS_HPP
#define MM64R_ADDONS_HPP

#include <cstdint>
#include <string>

/* Add-ons 1-23. New story bits use flag ids 0xC00 and up so they sit past the
 * weapon words at 0x80205640. 0xC01 and 0xC02 mean junk was found for the
 * Grapple and Sonar, not that those tools are built. Vanilla chest 0x440 /
 * 0x441 and door bits 0x7B1 / 0x7B2 / 0x617 are only read. */

namespace remaster {

constexpr uint32_t kFlagBase = 0x802055A8u;
constexpr int kAddonFlagOrigin = 0xC00;

constexpr uint32_t kZennyGuest = 0x801BC406u;
constexpr uint32_t kHpGuest = 0x80204A1Eu;
constexpr uint32_t kAreaGuest = 0x801BC438u;
constexpr uint32_t kEntranceGuest = 0x801BC439u;
constexpr uint32_t kLoadedAreaGuest = 0x801BC450u;

enum class AddonId : int {
    Grapple = 1,
    Sonar = 2,
    Decoy = 3,
    Coolant = 4,
    Arc = 5,
    Disc = 6,
    Sentry = 7,
    Patch = 8,
    Charge = 9,
    Pierce = 10,
    Bounce = 11,
    Overclock = 12,
    Fusion = 13,
    Resonance = 14,
    Mastery = 15,
    Lantern = 16,
    Dash = 17,
    WallKick = 18,
    Magnet = 19,
    Analyzer = 20,
    Relay = 21,
    DeepGate = 22,
    Vaults = 23
};

enum class AddonVerb : int {
    None = 0,
    FindJunk,
    Build,
    Upgrade,
    Ping,
    OpenVault,
    Fuse,
    DeepPush,
    DeepExtract,
    UseGear
};

struct AddonView {
    int area = 0;
    int entrance = 0;
    int zenny = 0;
    int hp = 0;
    /* Highest of the current HP, player+0xB0 when it is at least that, and the
     * highest player HP already recorded. +0xB0 is the spawn twin of HP, not a
     * confirmed max on a 160 HP continue. */
    int hp_max = 0;
    bool vanilla_right_chest = false; /* flag 0x440 */
    bool vanilla_left_chest = false;  /* flag 0x441 */
    bool tutorial_done = false;       /* flag 0x610 */
};

struct AddonEdit {
    int zenny_delta = 0;
    int hp_delta = 0;
    int hp_cap = 0;
    int flags_to_set[8] = {};
    int flag_count = 0;
    bool field_save = false;
    bool write_fusion = false;
    std::string note;
};

const char* addon_name(AddonId id);
bool addon_built(AddonId id);
int addon_level(AddonId id);
int addon_zenny_spent();
std::string addon_status_line(AddonId id);

/* Host commands. They spend zenny only through the returned edit. */
AddonEdit addon_command(AddonVerb verb, AddonId id, const AddonView& world);

/* Keyboard requests. F7 cycles, F8 builds or upgrades, F6 runs the item's special. */
void addon_request_cycle(int delta);
void addon_request_confirm();
void addon_request_special();
AddonEdit addon_apply_requests(const AddonView& world);
AddonId addon_selected();

/* Once per player tick. Auto-ping and vault/deep-gate rules live here. */
AddonEdit addon_tick(const AddonView& world);

std::string addon_save_blob();
void addon_load_blob(const std::string& blob);
void addon_reset();

/* Flag id for a built tool, or -1. */
int addon_built_flag(AddonId id);

/* Dev-room grant. Sets the same built bit the game reads, including dash and grapple. */
void addon_force_built(AddonId id);
void addon_force_all_built();

/* Buster shot halfwords written by func_8007B814. 0x6208 is the heavy path. */
constexpr int kShotLight = 0x4208;
constexpr int kShotHeavy = 0x6208;
constexpr uint32_t kPartByteGuest = 0x80204E00u;
/* Player+0x11C is the held word at 0x80204ACC. Fire is B, 0x8000.
 * 0x4000 in that word is A (jump). Pressed-edge is +0x11E (0x80204ACE). */
constexpr int kButtonHeld = 0x11C;
constexpr int kButtonPressed = 0x11E;
constexpr int kFireButton = 0x8000;
constexpr int kJumpButton = 0x4000;
constexpr int kActionButton = 0x2000;
constexpr int kLockButton = 0x200;

constexpr uint32_t kEnemyPool = 0x801FFBE0u;
constexpr int kEnemyStride = 0x3C8;
constexpr int kEnemySlots = 18;
/* Spawn func_8004EEAC sets bit (31 - slot) here. 0x801E8EB4 is the same
 * offset from the next 64K and stays 0. Despawn func_8004F418 clears the
 * actor's first byte at once and drops the bit on a later flush. */
constexpr uint32_t kEnemyLiveMask = 0x801D8EB4u;
constexpr uint32_t kPickupPool = 0x801ADD70u;
constexpr int kPickupStride = 0x58;
constexpr int kPickupSlots = 64;
constexpr int kPickupTypeOff = 0x2;
constexpr int kPickupDropType = 0x87;
constexpr uint32_t kLockOnId = 0x8017B664u;
constexpr uint32_t kPlayerGuest = 0x802049B0u;
constexpr uint32_t kPlayerPos16 = 0x802049C4u;
constexpr int kPlayerYaw = 0x56;
/* Spawn writes the same 80 here and at +0x6E. Not confirmed as the live max. */
constexpr int kPlayerHpTwin = 0xB0;
/* Past addon flags 0xC00-0xCFF (which end at 0x80205747).
 * The three aim hooks were not disassembled here, so this is not 6 bytes.
 * The copy is the player prefix through yaw: base+0x14 is the position the
 * hooks substitute, and base+0x56 is the facing halfword. */
constexpr uint32_t kDecoyBase = 0x80205800u;
constexpr uint32_t kDecoyBytes = 0x60u;
constexpr uint32_t kDecoyPosGuest = kDecoyBase + 0x14u;

struct ShotSpawn {
    int half = kShotLight;
    bool charge_built = false;
    int charge_meter = 0;
    bool locked = false;
};

struct ShotSpawnOut {
    int half = kShotLight;
    int charge_meter = 0;
    bool zero_rapid = false;
    bool heavy = false;
    bool locked = false;
};

ShotSpawnOut adjust_shot_spawn(const ShotSpawn& in);

struct ShotHit {
    int alive = 0;
    int tag = 0;
    int vel_x = 0;
    int vel_z = 0;
    bool pierce = false;
    bool bounce = false;
    bool arc = false;
    bool disc = false;
};

struct ShotHitOut {
    bool keep = false;
    int alive = 0;
    int tag = 0;
    int vel_x = 0;
    int vel_z = 0;
    bool chain = false;
};

ShotHitOut adjust_shot_hit(const ShotHit& in);

struct ShotSeek {
    int vel_x = 0;
    int vel_z = 0;
    int from_x = 0;
    int from_z = 0;
    int to_x = 0;
    int to_z = 0;
    bool seek = false;
};

struct ShotSeekOut {
    int vel_x = 0;
    int vel_z = 0;
};

ShotSeekOut steer_shot(const ShotSeek& in);
void addon_note_victim_pos(int x, int z);
bool addon_take_plant();
struct PlantTick {
    int lives = 0;
    int alive = 0;
};
struct PlantTickOut {
    bool keep = false;
    int lives = 0;
};
PlantTickOut plant_shot_tick(const PlantTick& in);
void addon_victim_pos(int& x, int& z);

struct OutgoingHit {
    int amount = 0;
    bool victim_is_player = false;
    bool heavy = false;
    int chain = 0;
    bool decoy = false;
    bool coolant = false;
    bool bounce_penalty = false;
    bool disc = false;
    bool yank = false;
    int stagger = 0;
    bool resonance = false;
    int mastery = 0;
};

struct OutgoingHitOut {
    int amount = 0;
    bool heavy_left = false;
    int chain_left = 0;
    bool yank_left = false;
    int stagger_left = 0;
    bool zero_velocity = false;
    int knockback = 0;
};

OutgoingHitOut adjust_outgoing_hit(const OutgoingHit& in);

/* Hybrid written to the live part byte. Never larger than the better input. */
int fusion_part_byte(int slot_a, int slot_b);

struct MoveStep {
    int vel_x = 0;
    int vel_z = 0;
    int dash_left = 0;
    bool kicked = false;
};

/* Area 0 is the Guild and the first ruin. A built Wall Kick must not treat it as a shaft. */
inline bool shaft_area(int area) {
    return area == 0x13 || area == 0x1A;
}

MoveStep step_motion(MoveStep in, bool want_dash, bool want_kick, bool in_shaft);
/* The move wrapper func_8006FC34 is after spd is loaded and before Obj_pos_set.
 * A boost applied to its arguments is what the collision sweep sees. */
bool player_speed_commit_safe();

/* Added local step is clamped to ±cap on each axis. cap 0x18 is under the
 * 0x20 body margin the fall check uses, so one injection cannot cross a thin wall. */
struct LocalBoost {
    int add_x = 0;
    int add_z = 0;
    int sound_id = 0;
};
void cap_local_boost(int x, int z, int add_x, int add_z, int cap, int& out_x, int& out_z);
LocalBoost take_local_boost(bool allowed);

struct WallTouch {
    int vel_x = 0;
    int vel_z = 0;
    bool stuck = false;
    bool in_shaft = false;
    bool built = false;
    bool already = false;
};

struct WallTouchOut {
    int vel_x = 0;
    int vel_z = 0;
    bool kicked = false;
};

WallTouchOut wall_contact(const WallTouch& in);

void addon_hold_fire(bool held);
void addon_set_charge_meter(int value);
void addon_set_heavy(bool heavy);
bool addon_heavy_pending();
void addon_set_chain(bool chain);
void addon_store_chain(int hits);
bool addon_chain_pending();
int addon_chain_hits();
bool addon_buster_locked();
int addon_decoy_ticks();
int addon_stagger_left();
void addon_set_stagger(int hits);
bool addon_yank_armed();
void addon_set_yank(bool armed);
int addon_mastery_bonus();
int lantern_fog_bonus();
void addon_start_freeze();
bool addon_freeze_step();
int resonance_zoom_q8(int base);
struct ActorRef {
    int slot = -1;
    uint32_t header = 0;
};

void addon_note_victim(int slot, uint32_t header);
void addon_clear_victim();
bool addon_peek_victim(ActorRef& out);
int addon_take_sentry_damage();
int addon_charge_meter();
bool addon_charge_built();
bool addon_request_scene_reload();
bool addon_take_scene_reload();

struct VaultDoor {
    int area = 0;
    int room = 0;
    int x = 0;
    int y = 0;
    int z = 0;
    int yaw = 0;
};

void addon_queue_vault_door(const VaultDoor& door);
bool addon_peek_vault_door(VaultDoor& door);
void addon_clear_vault_door();
bool addon_vault_door_expired();
void addon_note_vault_sent();
void addon_note_vault_dropped();
AddonEdit addon_settle_vault(int area, int room);
/* Story flags follow a save-file name, not the global config. An empty key
 * leaves the live flags clear. */
void addon_bind_story(const std::string& key);
void addon_mark_config_dirty();
bool addon_take_config_dirty();
/* A dev-room edit. Drops a pending general.json write and ignores new ones. */
void addon_hold_config_save();
bool addon_config_save_held();
/* The dev room releases this when its menu closes, so later progress can save. */
void addon_release_config_save();
void addon_note_player_shot();
bool addon_take_player_shot();
bool addon_resonance_on();
bool near_flutter_vault_door(int x, int y, int z);
AddonEdit addon_flutter_vault(int area, int room, int x, int y, int z, bool action, bool sonar_built);
void addon_note_enemy_hp(int hp);
void addon_note_enemy_hit(int hp, int damage);
void addon_set_lock_hp(int hp);
void addon_arm_decoy_place();
bool addon_take_decoy_place();
bool addon_retarget_active();

struct EnemySpot {
    int x = 0;
    int z = 0;
    bool live = false;
};

/* Index of the nearest live enemy that is not exclude, or -1. */
int nearest_other_enemy(const EnemySpot* spots, int count, int from_x, int from_z, int exclude, int* out_x, int* out_z);

struct DropNudge {
    int drop_x = 0;
    int drop_z = 0;
    int player_x = 0;
    int player_z = 0;
};

struct DropNudgeOut {
    int x = 0;
    int z = 0;
};

DropNudgeOut nudge_drop(const DropNudge& in);
int lock_on_slot(uint32_t id);
/* Mask bit from spawn, and a header byte despawn has not cleared. */
bool enemy_slot_live(uint32_t mask, int slot, int header);
/* Header byte 0. 0x07 is a chest or the same object class, not a fighter. */
bool enemy_header_targetable(int header);
std::string addon_hud_line();
std::string addon_menu_line();
MoveStep addon_take_motion(int vel_x, int vel_z, bool in_shaft, int pos_x, int pos_z);

} // namespace remaster

#endif
