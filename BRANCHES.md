# Branches — pick the one that matches your game build

The trainer patches exact RVAs inside `GameAssembly.dll`. A different game build has a different
code layout, so **only the branch matching your build may be used**. The trainer enforces this at
attach time: it hashes the running game's `GameAssembly.dll` and refuses to touch a build it does
not know (see `megabonk_profiles.py`).

| Branch  | Game build | Executable | GameAssembly.dll SHA-256 | Status |
|---------|------------|------------|--------------------------|--------|
| `main`  | Megabonk v1.0.69 (build 21750826) | `Megabonk.exe` | `4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e` | **newest full trainer** (native/overlay_full.cpp); `main` always carries the latest trainer for the latest game build |
| `latest`| Megabonk v1.0.69 (build 21750826) | `Megabonk.exe` | `4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e` | kept in sync with `main` |
| `demo`  | Megabonk Demo v0.6.1b | `Megabonk Demo.exe` | `64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d` | demo-only trainer/overlay for the old demo build (separate branch) |
| `rune`  | Megabonk v1.0.69 (build 21750826) - offline RUNE Steam-emulator copy | `Megabonk.exe` | `4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e` (same GameAssembly) | same trainer/overlay as `main`; docs for the downloaded offline copy (RUNE steam emulator, not Goldberg) |

Branch targets: `main`/`latest` target the real Steam Megabonk v1.0.69 game; `rune` targets the
downloaded offline copy of the same v1.0.69 build (RUNE Steam emulator: `steam_api64.dll` +
`steam_api64.rne` + `steam_emu.ini`, AppId 3405340). The `GameAssembly.dll` SHA-256 is identical,
so the same overlay binary/offsets work on both; only the Steam layer differs (the guard leaves
the offline emulator export untouched and the upload gates still apply).

The newest trainer (full v1.0.69 native ImGui overlay) lives on **`main`** (and `latest`, kept in
sync): god mode, movement speed, interaction range, pickup radius hook, chest filter, auto-collect
free things (pots, shrines, gifts, boombox, cages, monster-drop chests, burgers), enemy no-clip,
Charge Shrine in-range, powerup spawner + pickup magnet, smart E priority, damage boost, perma
Stonks, bunnyhop, enemy difficulty slider, Luck slider, free chests, free interactions (traders
stay paid), auto-open affordable chests — all verified live on Megabonk v1.0.69. The old demo build
(v0.6.1b) is supported only by the separate **`demo`** branch.

## How the trainer decides

`megabonk_profiles.py` → `identify(pid)`:

1. Reads the process image path → `<dir>\GameAssembly.dll`.
2. SHA-256 of that file.
3. Looks the hash up in `PROFILES`.
   * unknown hash → **refuse** (`exit 2`): a game update changed the layout; old offsets would
     corrupt the process.
   * known hash but not in `SUPPORTED_OFFSETS` -> **refuse** with "no verified offsets for this build yet".
   * known + supported -> attach and use that profile's offsets (`megabonk_offsets.py` for demo, `megabonk_offsets_full.py` for full 1.0.69).

Full 1.0.69 offsets (`megabonk_offsets_full.py`): class slots were read from the live `.data`
(all except `PlayerMovementValues`, which is learned from the `movementValues` object), field
offsets from runtime `FieldInfo`, method RVAs from the metadata `methodPointers` map:
`PlayerHealth::Damage` `0x428220`, `PlayerMovement` slot `0x2f6d670` / `movementValues +0x1b0`,
`PlayerHealth` slot `0x2f6d478` (`hp +0x10`, `maxHp +0x14`), `Potato` slot `0x2f6fc78`,
`DetectInteractables` slot `0x2f8ca60` (`range +0x20`, `mask +0x24`, `current +0x28`),
pickup hook call sites `0x33389f`/`0x3338f3` -> `PlayerStats::GetStat` `0x42b6a0` (cave `0x3492e0`),
chest vtable `K+0x1a8` `CanInteract 0x452bd0` -> `CanAfford 0x452b00` (cave `0x34b4d0`).

## Safety guard (default ON, fail-closed)

`megabonk_guard.py` is installed **before any cheat patch** and is verified every tick:

* **Leaderboard upload kill-switch** (patches verified against the exact build's original bytes):
  * `Leaderboards::UploadScore` -> `ret`
  * `SteamLeaderboardsManager(New)::UploadLeaderboardScore` -> `ret`
  * full 1.0.69 additionally: `QueueLeaderboardUpload`, `CheckUploadQueue` -> `ret`
  * native `steam_api64.dll` export `SteamAPI_ISteamUserStats_UploadLeaderboardScore` ->
    `xor eax,eax; ret` (only when it is the stock Valve DLL; the packed Goldberg/RUNE emulator is
    left untouched because it is already offline)
* **Anti-snitch** (full 1.0.69): `Assets.Scripts.Steam.LeaderboardsNew.Sus::CheckMods` ->
  returns `false`, so the game's scan for BepInEx/MelonLoader/Harmony assemblies and suspicious
  mod folders never flags the session ("Not legit, skipping weekly global lb" / sus score).
* If the guard cannot be installed on a known profile, the trainer **refuses to attach**
  (`exit 2`) unless `--allow-upload` is passed explicitly. In the menu F9 / the checkbox toggles
  it.
* **Persistent after trainer exit (default):** upload kill-switch + `Sus` anti-snitch patches stay
  in place for the rest of the game process, so unloading the trainer (even while dying) does not
  re-enable uploads or `Sus` checks. Cheat patches (god mode/speed/pickup/chests/interact) still
  restore normally. Pass `--restore-guard` to opt back into restoring the guard on exit; restarting
  the game always clears all memory patches.
* Note: once patches have been left persistent in a process, re-attaching can no longer recover
  the original bytes for that process (they are already patched) - restart the game to fully reset.

## Native full 1.0.69 overlay (in-game ImGui menu)

`native/overlay_full.cpp` + `native/megabonk_offsets_full.h` implement the full-version trainer as
a native D3D11 / Dear ImGui overlay inside the game (no Tkinter window). Build and inject offline:

```
powershell -ExecutionPolicy Bypass -File native\build_full.ps1      # -> native/megabonk_overlay_full.dll
python native\inject.py native\megabonk_overlay_full.dll            # attach to running Megabonk.exe
```

- `INSERT` show/hide menu, `F11` unload (or `python native\inject.py --unload`).
- `F1` god mode, `F2`/`F3`/`F4` speed +/-0.5 / reset, `F5` rescan, `F6` interact x100/off,
  `F7` pickup radius 500/off, `F8` skip unaffordable chests, `F9` auto-collect free things,
  `F10` enemy no-clip.
- **Auto-collect free things** (`F9`, default ON): scans colliders around the player within the
  current interaction range (`Physics.OverlapSphere` + `GetComponent<BaseInteractable>`, the same
  path `DetectInteractables::FixedUpdate` uses) and calls the verified virtual `CanInteract` /
  `Interact` on free interactables: pots/urns, bananarang, magnet and Moai shrines, tumbleweed,
  gifts, boomboxes (when unused), cage keys, unlock pedestals (weapon/tome/item), cages when a
  key is held, and monster-drop chests (`OpenChest`). Verified live: 72 pickups on a new run
  (pots, Moai shrines, magnet shrines).
- **Quest/stats accounting for auto-collect**: `DetectInteractables::TryInteract` fires the static
  `Action<BaseInteractable,bool>` event (DetectInteractables static field 0 at `[klass+0xB8]`)
  after every E interaction; the quest/stat trackers (Pots, Magnet Shrines, Moais, Boomboxes, ...)
  subscribe to it. Auto-collect's direct virtual `Interact` calls now invoke the same event with
  the interactable and `Interact()`'s bool result, so auto-broken pots and auto-activated shrines
  count toward quests/stats exactly like manual E interactions.
- **Monster-drop chests** (`OpenChest`, trigger-based chests dropped by enemies, included in
  auto-collect / `F9`): a throttled background heap sweep finds live `OpenChest` instances; the
  main thread waits out the 0.6 s drop delay (`readyForPickupTime` vs `MyTime.time`) and grants
  the item through the game's own `ChestUtility::OpenChestNoAnimation(chestType)` (same call as
  the `skip_chest_animation` setting, uses luck stat + `ItemUtility::GetRandomChestItem` +
  `ItemInventory::AddItem`), deactivates the chest (`GameObject::SetActive(go,false)`), fires the
  static `OpenChest.A_Open` Action (Credit Card Green etc. subscribe to it) and sets `pickedup`.
  Verified live: `auto-open dropped chest: type=0 [1]` (status `drops=1`).
- **Charge Shrines always in range** (menu checkbox, default ON): the heap sweep also collects live
  `ChargeShrine` instances; the main thread forces the in-zone byte `+0x12D` (set by
  `OnTriggerEnter`, cleared by `OnTriggerExit`) on each active, not-yet-completed shrine every
  250 ms and initializes the effective charge duration `+0x5C` from the base charge time `+0x58`
  when the player never entered. `ChargeShrine::Update` then fills `chargeProgress` (`+0x60`),
  calls `Complete()` and fires `EncounterWindows::AddEncounter(1)` for the reward offer.
  Verified live: 16 Forest shrines forced in-range, Charge Shrine reward window appeared in ~5 s.
- **Powerup spawner** (menu buttons, in-run): spawns a chosen powerup pickup at the player's feet
  via `PickupManager::SpawnPickup(this, ePickup, &pos, 0, scatter=false, delay=0)` (RVA `0x4ded60`,
  `PickupManager.Instance = [klass+0xB8]+0x8`, fallback PoolManager static `+0x28`). Buttons:
  Atomic Bomb (Nuke, EPickup 3), Lightning / Rage (6: damage + attack speed), Haste (7: speed),
  Time Freeze (4), Shield (5), Stonks (8: gold), Magnet (9: all XP), Health (2), plus
  "Combo: Nuke + Rage + Haste". Requests are queued from the menu render thread and executed on
  the main thread inside the `DetectInteractables::Update` hook. Verified live: `powerup spawned:
  EPickup 3 pickup=0x... pos=(feet)` (status `pu N`).
- **Powerup pickup magnet** (part of Auto-collect / `F9`, default ON): `Pickup::OnTriggerStay` has
  a 4-unit distance gate (`72 18` jb at RVA `0x4d7398`, `dist^2 <= 16`) for non-XP/Gold pickups
  (powerups, health, silver) even when they overlap the player's giant `DetectPickups` sphere.
  The overlay NOPs those 2 bytes while Auto-collect is ON (restored on toggle-off / unload), so
  powerups inside the pickup radius are pulled in exactly like XP/gold. Status shows
  `freebies auto +magnet`.
- **Smart E interaction priority** (menu checkbox, default ON): hooks
  `DetectInteractables::TryInteract` (RVA `0x452500`) and before the original runs scans all
  `BaseInteractable`s in interaction range (`Physics.OverlapSphere`), then overrides
  `currentInteractable` (+0x28) with the best actionable target:
  1. **free things first**: free chests (`EChest.Free`/`FreeCrypt`, chestType 2/3 at `+0x58`) and
     every other non-special free interactable that passes the virtual `CanInteract`;
  2. **affordable paid things, best quality first**: chests Corrupt (1) > Ghost (4) > Normal (0)
     with a real gold check via `InteractableChest::CanAfford` (opening chests at `+0x68`
     skipped); `InteractableMicrowave` ranked by rarity with price via
     `InteractableMicrowave::GetPrice` vs gold (`MyPlayer.inventory` `+0x90` ->
     PlayerInventory gold `+0x68`);
  3. **menu-opening things last**: `InteractableShrineBalance` / `InteractableShrineMoai`, then
     traders (`InteractableShadyGuy` shop window).
  Boss spawners, portals, crypts and fight triggers (13 classes: BossSpawner/BossSpawnerFinal,
  Portal/PortalFinal, Crypt/CryptLeave/GhostBossLeave, Coffin, DesertGrave, Gravestone,
  SkeletonKingStatue, CharacterFight, Egg) form tier 2: prioritized BEFORE the menu-opening
  shrines/traders (tier 3), but only accepted when the player is actually near them (distance
  <= 50 units) so they are never fired remotely across the huge interact range. When nothing
  priority-worthy is in range the game's normal nearest selection is left untouched. Unaffordable
  chests are skipped (and cleared from `currentInteractable` if the game had selected one), so E
  never gets stuck on "Can't afford".
- **Damage boost** (menu `Damage boost: +10% steps` slider, default `10000` = AUTO): hooks
  `Enemy::Damage` (RVA `0x4ac7b0`) and before the original runs raises
  `DamageContainer.damage` (`+0x1c`) by the smallest integer number of +10% steps that makes the
  hit lethal, then restores the container after. `1x` hits that already kill are left untouched
  (`dmg_onehot`, no overkill cap / no early clamp); otherwise `k >= 1` with
  `(orig * (1 + 0.1*k)) * extra >= hp` against `Enemy.hp` (`+0x80`), where `extra` mirrors
  `Enemy::Damage`'s own multipliers: elite damage multiplier (`flags +0xbc` bit0 ->
  `GetStat(0x17)`) and damage reduction (`+0xd8` -> `1 - reduction` unless container flags
  `+0x4c & 5 == 5`). Slider 10000 = AUTO (no step ceiling; tracks final-swarm HP growth); lower
  values cap `k` at N; 0 = off. Status shows `dmg <steps>(auto) last=+<k> steps (+<10k>%)`; menu
  shows cap `x1+0.1N` / AUTO, last boosted hit (+steps, +%, x-factor), and hits/1-shot/boosted
  counters. Verified live: auto computed k=601456 / 646250 on the stacked high-HP bosses, and a
  manual 573-step cap (x58.36) boosted normal hits.
- **Perma Stonks** (menu checkbox, default ON): keeps the Stonks powerup status effect active
  permanently by refreshing it every 3 s via `PlayerStatusEffects::OnPickupTriggered(self, 8)`
  (RVA `0x448d50`, same call a Stonks pickup makes). Instance chain: MyPlayer static `+0x8` ->
  `+0x90` PlayerInventory -> `+0x38` PlayerStatusEffects (re-read each refresh, gated on
  `Potato.isRunning`). Status shows `stonks PERMA xN` (refresh counter).
- **Bunnyhop** (menu checkbox, default ON): hooks `PlayerMovement::MovementTick` (RVA
  `0x33f770`); while Space is held and the player is grounded (`PlayerMovement +0xDF`), it sets
  the jump-pressed byte `+0x128` right before the original MovementTick runs, so MovementTick's
  own `cmp [rbx+0x128]` -> `PlayerMovement::Jump()` path fires the instant `CanJump()` is true
  (grounded + off jump reset cooldown); airborne ticks are untouched so extra jumps aren't wasted.
- **Background scanner crash fix**: the heap sweeps (`scan_for_qword`, `scan_heap_two`) now copy
  with `ReadProcessMemory(GetCurrentProcess(), ...)` instead of a direct `memcpy` after a
  `VirtualQuery` check. During a stage transition the game could free a region between the check
  and the copy, faulting in `ucrtbase!memmove` (the overlay imports CRT via UCRT); RPM fails
  gracefully instead.
- **Enemy no-clip** (`F10`, default ON, independent of god mode): calls
  `Physics.IgnoreLayerCollision(Player, Enemy, true)` every tick (layers resolved via
  `LayerMask::NameToLayer`), the same pair the game toggles for damage i-frames, so enemies cannot
  push/pin the player. Restored on unload.
- Safety guard is installed first (fail-closed) and stays active after overlay unload until the
  game restarts; cheat patches restore on unload. Settings auto-save to `native/overlay_full_settings.txt`.
- Background scanner only scans while `Potato.isRunning` is set (idle in menus); instances are
  re-scanned on each new run.
- The Python trainer's Tkinter window (`megabonk_trainer.py` GUI) is a debug fallback only; the
  native overlay above is the intended full-version GUI.

## Full 1.0.69 method map (no Ghidra needed)

`Assembly-CSharp.dll` module struct at RVA `0x2737cf0`, `methodPointers` array RVA `0x2f1c220`
(9,141 entries, metadata methods `37211..46352`). Leaderboard / anti-snitch RVAs:

| Method | RVA |
|---|---|
| `Leaderboards::UploadScore` | `0x3e2820` |
| `Leaderboards::CanShowScore` | `0x3e1a90` |
| `Leaderboards::GenerateScoreHashNew` | `0x3e1e10` |
| `Leaderboards::GenerateScoreHash` | `0x3e2030` |
| `Leaderboards::GetSecretKey` | `0x3e2270` |
| `Leaderboards::IsLegitCharacter` | `0x3e2750` |
| `SteamLeaderboardsManagerNew::UploadLeaderboardScore` | `0x52a060` |
| `SteamLeaderboardsManagerNew::QueueLeaderboardUpload` | `0x529e40` |
| `SteamLeaderboardsManagerNew::CheckUploadQueue` | `0x528050` |
| `SteamLeaderboardsManagerNew::IsCheater` | `0x528d30` |
| `Sus::CheckMods` | `0x3f13a0` |
| `Sus::Check` | `0x3f1b40` |

## Offline RUNE Steam-emulator copy (this branch)

This branch documents the downloaded offline copy of Megabonk v1.0.69 that was used for
testing (not the real Steam install):

- The emulator is **RUNE**, not Goldberg: `Megabonk_Data/Plugins/x86_64/steam_api64.dll`
  (SHA-256 `5413F30F7871145351DC2BEC908174DBC6E740E9B7E99290982B498C58A12728`) is paired with
  `steam_api64.rne` and `steam_emu.ini` (`AppId=3405340`, `UserName=RUNE`).
- `GameAssembly.dll` is byte-identical to the real v1.0.69 build
  (`4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e`), so every offset, RVA,
  hook and the native overlay (`native/overlay_full.cpp`) are the same as on `main`; no
  separate compatibility build is needed.
- Only the Steam API DLL differs: the safety guard's native steam_api64 export backstop
  detects the packed RUNE DLL prologue and leaves it untouched ("packed/offline steam emulator
  (not patched, already offline)"); the 4 GameAssembly upload gates + Sus anti-snitch behave
  exactly as on `main`.
- Main: real Steam game. `latest`: kept in sync with main. `rune` (this branch): offline RUNE
  copy notes. `demo`: Megabonk Demo v0.6.1b.
