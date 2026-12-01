# Add-on feedback audit

Question for each of the 46 new-content add-ons: when it triggers, does the player get visible feedback (an effect, a model, a HUD element, or text) and audible feedback (a sound effect)?

This is the state after the cues in this branch. Before them, none of the 46 played a sound effect. The add-on code never called the game's effect player. Several already changed something on screen. Those are marked as already visible. Dash, grapple, and the remaster weapon swap are left alone.

## Evidence

Visible text uses the add-on HUD that is already on screen. `addon_hud_line` in `src/remaster/addons.cpp` is copied into `#addon-hud` by `update_addon_hud` in `src/ui/ui_remaster.cpp`. The element is `assets/addon_hud.rml`. A cue string is appended there for about three seconds.

Audible feedback is an index into the sound-effect bank the game already loaded. The play call is libmus `MusStartEffect(int number)`:

- Symbol file `MegaMan64RecompSyms` (pinned `951dbc53`): `func_8008AA50_65E50` at VRAM `0x8008AA50`, size `0x80`. That address is `MusStartEffect` in the decomp `symbol_addrs.txt`.
- `func_8008B300_66700` at `0x8008B300` is `MusFxBankGetCurrent`.
- `func_8008B2E0_666E0` at `0x8008B2E0` is `MusFxBankNumberOfEffects`.
- `player_api.c` `MusStartEffect` calls `__MusIntFindChannelAndStart`. `player.c` `__MusIntStartEffect` then reads `header->effects[number].fxdata` and does not check `number_of_effects`.

`play_addon_se` in `src/game/remaster_api.cpp` reads the live bank and plays the index only when it is below that count. One queued index is played from the player hook `func_80069A64`. No new samples are added.

Other existing visuals, used when the trigger already had them:

- Shot actors from `func_8007B814` (heavy halfword `0x6208`, light `0x4208`).
- Effect and drop pool `D_801ADD70` (`EffectActor` in `patches/common_structs.h`, 64 slots of `0x58`). The zenny magnet steps drop type `0x87`.
- Fog distances in `remaster_adjust_fog`, plus the lantern bonus.
- Background color at `0x80204894`, which the sunken rooms and the mirror elite tint already write.
- Enemy positions in the pool at `0x801FFBE0`, and the HP halfword at actor `+0x6E` (the boss bar and the player HP bar).
- Room changes from the vault door writer and the Deep Gate reload.

A new effect actor is not spawned. `func_8004C270` calls `D_801AF428[unk3]` when `unk3 < 0x80`. A made-up index would jump through that table. The HUD line is the text path instead.

| SE id | `MusStartEffect` index | Used for |
| --- | --- | --- |
| 1 | `kSePing` | Sonar mark |
| 2 | `kSeItem` | Junk found, build, upgrade |
| 3 | `kSeHeal` | Patch Arm, Pocket Relay |
| 4 | `kSeShot` | Shots: charge, pierce, disc, bounce, arc, sentry, decoy, mastery |
| 5 | `kSeStop` | Freeze, overheat, wall kick, resonance knockback |
| 6 | `kSeDoor` | Vault door, Deep Gate floor |
| 7 | `kSeZenny` | Zenny: magnet, vault payout, Deep Gate extract, rival, fish catch |
| 8 | `kSeAlert` | Analyzer lock, lantern, custodian, titan, mimic wake, rival loss |
| 9 | `kSeWater` | Entering the sunken rooms |
| 10 | `kSeMove` | Mirror ruins moving a fighter |
| 11 | `kSeFish` | Casting the line |
| 12 | `kSePart` | Fusion and the Flutter refit |

The same add-on will not queue another cue for 20 frames, except a rising edge (analyzer lock, lantern, sunken entry) and the fish catch.

## Table

| Add-on | Trigger | Visual | Sound | Gaps |
| --- | --- | --- | --- | --- |
| 1 Grapple Arm | F6 arms a pull. It can also ask a marked vault to open. | No movement. The player hook is the entry of `func_80069A64`, before speed is committed, so the pull is not visible. A vault that does open is add-on 23. | No | Left for the other agent. The pull still does not move the player. |
| 2 Echo Sonar | Built sonar marks the ruin on a new area, and F6 pings. | Yes. HUD: "Sonar marked a sealed vault." The tutorial find is "Found a cracked speaker cone and a sonar diaphragm." | Yes. SE 1 on a mark. SE 2 on the find and on the build. | None. |
| 3 Decoy Beacon | F6 copies the player prefix to `0x80205800` and aim hooks read it for 180 ticks. | Yes. HUD: "Decoy beacon is soaking hits." No decoy model is spawned. The copy is only a position the aim hooks read. | Yes. SE 4. | None for the cue. There is still no decoy model in the effect pool. |
| 4 Coolant Sprayer | A player shot in `func_8007B814` is stretched, and a hit zeros the victim's speed for 24 ticks. | Yes. The shot moves faster, and the frozen actor stops. HUD: "Coolant froze the target." | Yes. SE 5 when the freeze starts. | None. |
| 5 Arc Chain | A kept shot in `func_8007BA60` steers toward the next live class `0x03` slot. | Yes. The shot turns. HUD: "Arc chain." | Yes. SE 4. | None. |
| 6 Ricochet Disc | A kept shot reverses and the hit is tripled. | Yes. The shot turns around. HUD: "Ricochet disc." | Yes. SE 4. | None. |
| 7 Sentry Pod | F6 plants the next shot. That shot stays and chips the victim. | Yes. The shot stops in the world. HUD: "The next shot stays put as the sentry." and "Sentry pod is holding." | Yes. SE 4. | None. |
| 8 Patch Arm | While built, every 30 ticks below 80 HP adds 1, capped by the seen maximum. | Yes. The existing "Patch heal" HUD line, the player HP bar, and "Patch Arm restored 1 HP." | Yes. SE 3 on each point of healing. | None. |
| 9 Charge Capacitor | Holding fire fills a meter. At 3 the shot halfword becomes `0x6208`. | Yes. The game's heavy shot path. HUD: "Charge shot." | Yes. SE 4. | None. |
| 10 Piercing Core | The first hit keeps the shot alive. | Yes. The shot does not disappear. HUD: "Piercing shot." | Yes. SE 4. | None. |
| 11 Bounce Lens | The first hit reverses the shot. | Yes. The shot turns around. HUD: "Bounce lens." | Yes. SE 4. | None. |
| 12 Overclock Chip | Heat reaches 100 and the shot halfword is cleared. | Yes. Shots stop, and the HUD says "Buster overheated." | Yes. SE 5. | None. |
| 13 Part fusion | F6 spends 20,000 zenny and writes the lower part byte at `0x80204E00`. | Yes. That byte is the buster part. Changing it changes the arm and the weapon gauge. HUD: "Roll fused a hybrid part." | Yes. SE 12. | None. |
| 14 Resonance pairs | F6 toggles it. A resonant hit adds knockback on Z. | Yes. The victim is nudged, and the HUD says "Resonance is on." or "Resonance knockback." The projection is not zoomed. `remaster_scale_projection` leaves the matrix alone. | Yes. SE 8 on the toggle. SE 5 on knockback. | The zoom is still not drawn. |
| 15 Weapon mastery | A hit adds up to 3 damage after the perk is built. | Yes. HUD: "Weapon mastery hit." The HP drop is the same bar the game already draws. | Yes. SE 4. | None. |
| 16 Digger's Lantern | While built, `lantern_fog_bonus` adds 150 to fog in `adjust_fog`. | Yes. Fog sits farther out. HUD, once, while it is active: "Digger's Lantern pushes the fog." | Yes. SE 8 on that rising edge. | None. |
| 17 Dash Thrusters | F6 asks for 8 ticks of forward speed. | No. The same player hook overwrites the speed before the game commits it. | No | Left for the other agent. |
| 18 Wall-Kick Soles | F6 arms a kick. A later stuck step in a shaft flips the returned velocity. | Yes. HUD: "Wall kick is armed for a marked shaft." The velocity write still happens before `func_80069A64` commits speed, so the body may not leave the wall. | Yes. SE 5. | The kick can still fail to move the player. The cue is the button and the contact, not a new animation. |
| 19 Zenny Magnet Belt | Drop type `0x87` in `0x801ADD70` steps toward the player. A small zenny gain adds a bonus. | Yes. The drop model slides. HUD: "Zenny magnet is pulling a drop." and "Zenny magnet caught a drop." | Yes. SE 7. | None. |
| 20 Analyzer Visor | While built, the HUD shows lock HP for a live class `0x03` slot, or the nearest one. | Yes. Existing "Lock HP" line. On the first lock: "Analyzer locked a target." | Yes. SE 8 when a lock is acquired. Not on every HP tick. | None. |
| 21 Pocket Relay | Once per ruin, HP below 40 and above 0 is raised by up to 40. | Yes. The player HP bar. HUD: "Pocket Relay: one field heal." | Yes. SE 3. | None. |
| 22 The Deep Gate | F6 in an opened slot-0 vault reloads the room and banks a find. Extract pays zenny. A fatal fall clears the unbanked find. | Yes. The reload is the game's own room load. HUD names the floor, the extract, or the fall. | Yes. SE 6 on a floor. SE 7 on extract. SE 8 on a fall. | None. |
| 23 Sealed vaults | A marked ruin, or C-down at the Flutter door, writes the door at `0x802047C0`. Zenny is paid when the destination room loads. | Yes. The room changes. HUD: "Vault door opening.", "Sealed vault door.", or "Sealed vault opened." | Yes. SE 6 for the door. SE 7 when the payout lands. | None. |
| 24 Sunken sub-gate | Area `0x1D` rooms 0–2 scale movement and cap player hits. The tint goes blue. | Yes. Slower movement and the background tint at `0x80204894`. HUD: "Sunken rooms. Movement is slow." or the water-gear line. | Yes. SE 9 once per entry. | None. No enemy is spawned there. The rooms have no air gauge and the hazard is not in the live mask. |
| 25 Collapse digs | `start_collapse` arms a timer. Nothing in the world calls it. | No | No | No in-game trigger, so a cue inside the helper would never reach the player. |
| 26 Mirror ruins | In area `0x1A`, one live class `0x03` fighter is moved to the room's remix spot. | Yes. That fighter changes position. HUD: "Mirror ruins shifted a fighter." | Yes. SE 10. | None. |
| 27 Elite variants | `strike_elite` changes HP by kind. The hurt hook does not see enemy victims, and `claim_actor` is not called from the game. | No. The red tint only runs while `elite_hp > 0`, which the game never sets. | No | No in-game trigger. |
| 28 Mimic chest | Census chest `0x44B` adopts a nearby class `0x03` fighter. An HP-0 kill counts as the defeat. | Yes. The fighter is moved to the chest. HUD: "Mimic chest woke a fighter." and "Mimic defeated." | Yes. SE 8 on the wake. SE 4 on the kill. | None. The chest still pays its original contents. |
| 29 Bonne sparring | `start_sparring` runs a rematch table. Nothing in the world calls it. | No | No | No in-game trigger. |
| 30 The Custodian | A boss bar in area `0x17` room 0 is buffed once per slot and header. | Yes. The bar's HP halfword changes when the buff adds health. HUD: "The Custodian reinforced the boss." | Yes. SE 8. | The room still has no confirmed boss. The cue runs only if a bar actor is actually updated. |
| 31 Roaming titan | At 36,000 play frames outside the sunken rooms, the titan flag is set. Nothing is spawned. | Yes. HUD: "A roaming titan is due." No titan model. | Yes. SE 8. | No actor is placed. There is no spawn for it in the live mask. |
| 32 Rival digger | Leaving area `0x1A` settles the race. A win pays 1,000 zenny once. | Yes. HUD: "Rival digger paid 1000 zenny." or "The rival digger beat the clock." The zenny counter updates on a win. | Yes. SE 7 on a win. SE 8 on a loss. | None. |
| 33 Digger's Guild board | `accept_contract` and `turn_in_contract` are host helpers. | No | No | No board in the world opens them. |
| 34 Lost Servbots | `find_servbot` is a host helper. | No | No | No world trigger finds one. |
| 35 Old City rebuild | `request_rebuild` spends a stage. Walking into `0x12` does not. | No | No | No world trigger. |
| 36 News photo jobs | `complete_photo` checks an area. Photo mode is not wired to a shot. | No | No | No world trigger. |
| 37 Flutter refit | Entering area `0x1B` with grapple, sonar, or fusion records a part. Three parts open the lab. | Yes. HUD: "Flutter took a refit part." or "Flutter lab is open." | Yes. SE 12. | None for the cue. The lab does not change the dock model. |
| 38 Parts appraiser | `appraise` is a fee table. | No | No | No shop trigger. |
| 39 Courier job | `finish_delivery` is a pay helper. | No | No | No delivery trigger. |
| 40 Refractor exchange | `sell_refractors` is a price helper. | No | No | No counter trigger. |
| 41 Lake fishing | C-down at area `0x0B` room 3 casts. Releasing the line resolves a catch. The first payout is once. | Yes. HUD: "Line cast." and "Caught <name>." | Yes. SE 11 on the cast. SE 7 on the catch. | None. No rod model is spawned. |
| 42 Weapon range | `record_range_score` stores a best score. | No | No | No range trigger. |
| 43 Digger journals | `read_journal` stores a page. | No | No | No page trigger. |
| 44 Music discs | `play_music_disc` can start a disc track through the jukebox callback. Nothing in the world calls it. | No | No. A host call would start music, not a sound effect. | No disc trigger in the world. |
| 45 Armor paint shop | `set_paint` stores a color. `scene_tint` does not read it. | No | No | No shop trigger, and paint is not applied to the arm. |
| 46 Karma epilogues | `epilogue` builds a paragraph from reputation. Nothing calls it at an ending. | No | No | No ending trigger. |

Weapon swap (`[` / `]` writing the equipped special at player `+0x170`) is not one of the 46. It is unchanged.

## Counts

- Already had both visible and audible feedback before this change: 0.
- Given both on a trigger the player can hit: 29 (add-ons 2–16 except 1 and 17, plus 18–24, 26, 28, 30–32, 37, and 41).
- Still lacking: 1 and 17, left for the other agent, and 25, 27, 29, 33–36, 38–40, and 42–46, because nothing in the running game calls them.
