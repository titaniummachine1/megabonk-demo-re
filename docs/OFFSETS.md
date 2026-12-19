# Megabonk Demo (v0.6) — Offset & Structure Reference

Single source of truth in code: [`megabonk_offsets.py`](../megabonk_offsets.py) — import it instead of
hardcoding numbers. Architecture and call flows: [`REVERSE_ENGINEERING.md`](REVERSE_ENGINEERING.md).

## Conventions

- All RVAs are relative to the `GameAssembly.dll` image base (`0x180000000`): `live_va = module_base + RVA`.
- Confidence: **[V]** verified by disassembly and/or live process memory; **[I]** inferred from metadata
  declaration order + live values (name likely, offset worth re-verifying before relying on it).
- Object header is 16 bytes (`klass*` at `+0x00`, `monitor*` at `+0x08`), first field at `+0x10`.
- Confidence / target identity:
  - `GameAssembly.dll`: 38,218,752 bytes, SHA-256 `64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d`
  - `global-metadata.dat`: 8,431,132 bytes, metadata v29, SHA-256 `fddfe09123a99afaffa7386c02808151f9c03e69976f16b169e6a7d66ce99924`

## 1. IL2CPP runtime structures (Unity 6 / metadata v29, x64)

### Il2CppObject header
| Offset | Type | Field | Notes |
|---|---|---|---|
| `+0x00` | `Il2CppClass*` | `klass` | runtime type pointer |
| `+0x08` | `void*` | `monitor` | synchronisation object (usually 0) |
| `+0x10` | — | first instance field | |

### Il2CppClass
| Offset | Type | Field | Notes |
|---|---|---|---|
| `+0x10` | `const char*` | `name` | pointer to name C-string (dereference first) |
| `+0x18` | `const char*` | `namespaze` | pointer to namespace C-string |
| `+0x40` | `Il2CppClass*` | `element_class/castClass` | same as class for non-arrays |
| `+0xB8` | `void*` | `static_fields` | static-field block for this class |
| `+0xE4` | `uint32` | cctor/init flag | nonzero once class init done |

### Il2CppArray (`SZArray`)
| Offset | Type | Field |
|---|---|---|
| `+0x18` | `int32` | length |
| `+0x20` | `T[]` | first element |

### Il2CppFieldInfo (live-verified via secret-key handle slot)
| Offset | Type | Field |
|---|---|---|
| `+0x00` | `const char*` | name (e.g. `144A3A25E68EF8...`) |
| `+0x08` | `const Il2CppType*` | type |
| `+0x10` | `Il2CppClass*` | parent |
| `+0x18` | `int32` | offset |
| `+0x1C` | `uint32` | token (live `0x04000FC9`) |

### Lazy metadata-usage slots (`.data`, resolver RVA `0x1C8050`)

| Unresolved value pattern | Usage | Decode |
|---|---|---|
| `0x2000_xxxx` (kind 1) | type/class info | `index = (v >> 1) & 0x0FFFFFFF`; slot becomes `Il2CppClass*` after init |
| `0xa000_xxxx` (kind 5) | string literal cache | `index = (v >> 1) & 0x0FFFFFFF` -> `stringLiterals[index]` |
| `0x8000_0003` (kind 4) | field handle (static array init) | slot becomes `FieldInfo*` |
| `0xc000_xxxx` | method info / generic method usage | resolved to `MethodInfo*` |

All slot tables below are RVAs in `GameAssembly.dll`; reading the qword at `module_base + RVA` before the
slot is resolved returns the encoded value (small int like `0x20008475`), after resolution returns a
heap/class pointer (`0x21a...`).

## 2. Class slots (lazy `Il2CppClass*` pointers)

| Constant | RVA | Resolves to class | Verified |
|---|---|---|---|
| `SLOT_MY_TIME` | `0x2142878` | `MyTime` | [V] |
| `SLOT_MY_PLAYER` | `0x21426B8` | `MyPlayer` | [V] |
| `SLOT_UNITY_OBJECT` | `0x21448D8` | `UnityEngine.Object` | [V] |
| `SLOT_LEADERBOARDS` | `0x213A830` | `Leaderboards` | [V] |
| `SLOT_MAP_CONTROLLER` | `0x213D460` | `MapController` | [V] |
| `SLOT_PLAYER_HEALTH` | `0x2147E98` | `PlayerHealth` | [V] |
| `SLOT_PLAYER_MOVEMENT` | `0x2147F78` | `PlayerMovement` | [V] |
| `SLOT_PLAYER_MOVEMENT_VALUES` | `0x2147FE8` | `PlayerMovementValues` | [V] |
| `SLOT_POTATO` | `0x2149558` | `Potato` | [V] |
| `SLOT_RUN_STATS` | `0x214ED68` | `RunStats` | [V] |
| `SLOT_SAVE_MANAGER` | `0x21504D0` | `SaveManager` | [V] |
| `SLOT_STEAM_LEADERBOARDS_MANAGER` | `0x2157110` | `SteamLeaderboardsManager` | [V] |
| `SLOT_ENEMY` | `0x2170D48` | `Enemy` | [V] |
| `SLOT_ENEMY_MANAGER` | `0x2170EA8` | `EnemyManager` | [V] |
| `SLOT_GAME_MANAGER` | `0x2175DB8` | `GameManager` | [V] |
| `SLOT_DETECT_INTERACTABLES` | `0x216DDC0` | `DetectInteractables` | [V] |
| `SLOT_SECRET_KEY_FIELD_HANDLE` | `0x21634A0` | `FieldInfo*` for `<PrivateImplementationDetails>::144A3A25E68EF88D6930E33E673F02E901F2FF9E4ACD280B598E9E353F95FCD1` | [V] |

## 3. Data structures

### 3.1 `PlayerMovement` (`Assets.Scripts.PlayerMovement`, slot `0x2147F78`)

Static fields block (`klass + 0xB8`):

| Static off | Type | Field | Notes |
|---|---|---|---|
| `+0x18` | `PlayerMovement*` | `Instance` | set in `Initialize()`; [V] |

Instance fields:

| Offset | Type | Field | Notes |
|---|---|---|---|
| `+0x48` | `Rigidbody*` | `rb` (attached component used via `Component::get_transform`) | [V: MovementTick] |
| `+0x50` | `float` | `currentMoveSpeed` | `= GetMoveSpeed() * speedFactor`; [V] |
| `+0x54` | `float` | `currentMaxSpeed` | `= GetMaxSpeed()` (x0.5 when crouch state==1); [V] |
| `+0x70` | `float` | `speedFactor` (slow/charge factor) | multiplies `currentMoveSpeed`; live 0.12..1.0; [V] |
| `+0xE8` | `int` | `crouchState` (0/1/2) | read in `MovementTick`; [V offset, I name] |
| `+0x158` | `PlayerMovementValues*` | `movementValues` | allocated in `Initialize()`; [V] |
| `+0x190` | `int` | character arg passed to `GetMoveSpeed` (`edx`) | [V] |

Other verified offsets inside `MovementTick`/`Initialize`: `+0x28` transform component, `+0x9E` bool,
`+0x104` float, `+0x108..0x12C` int cooldown/counter fields, `+0x16C` etc. — not needed for trainer.

### 3.2 `PlayerMovementValues` (`Assets.Scripts.Player.Movement.PlayerMovementValues`, slot `0x2147FE8`)

| Offset | Type | Field | Notes |
|---|---|---|---|
| `+0x10` | `float` | `<moveSpeed>k__BackingField` (`moveSpeed`) | default `mass * 2600.0`; [V] |
| `+0x14` | `float` | `<maxRunSpeed>k__BackingField` (`maxRunSpeed`) | default `9.0`; [V] |
| `+0x18` | `float` | `<airDeceleration>k__BackingField` | default `0.006`; [V] |
| `+0x1C` | `float` | `<slideForce>k__BackingField` | default `mass * 200.0`; [V] |
| `+0x20` | `float` | `<extraGravity>k__BackingField` | default `mass * 2600.0`; [V] |
| `+0x24` | `float` | `<swimSpeed>k__BackingField` | default `50.0`; [V] |
| `+0x28` | `bool/byte` | `inited` | set to 1 by `CreateMovement`; [V] |
| `+0x2C` | `int` | `currentCharacter` (`ECharacter`) | [V] |
| `+0x30` | `float` | `counterMovement` | 1.4 default, 0.42 for character 1; [V] |

Live example (default character, mass 60): `moveSpeed=156000`, `maxRunSpeed=9`, `airDecel=0.006`,
`slideForce=12000`, `extraGravity=660`, `swimSpeed=50`, `inited=1`, `currentCharacter=0..2`, `counterMovement=1.0`.

Formulas (RVA in section 8):
- `GetMoveSpeed(character)` = `moveSpeed * clamp(1 + (GetStat(0x19) - 1.5) * 0.25, 1.0, 4.0) * (character==1 ? 0.4 : 1.0)`.
- `GetMaxSpeed()` = `maxRunSpeed * GetStat(0x19)`.
- `GetMoveSpeedMultiplier()` returns constant 1.4f; `GetSlowdownMultiplier(0)` 0.4f, `(1)` 0.4f, else 1.4f.

### 3.3 `PlayerHealth` (`Assets.Scripts.Inventory__Items__Pickups.PlayerHealth`, slot `0x2147E98`)

Instance fields:

| Offset | Type | Field | Status / notes |
|---|---|---|---|
| `+0x10` | `int` | `hp` | [V] |
| `+0x14` | `int` | `maxHp` | [V] |
| `+0x18` | `float` | `overheal` | [V] |
| `+0x1C` | `float` | `maxOverheal` | [V] |
| `+0x20` | `float` | `shield` | [V] |
| `+0x24` | `float` | `maxShield` | [V] |
| `+0x28` | `float` | `baseHp` | [I] live 100.0 |
| `+0x2C` | `float` | `baseShield` | [I] live 25.0 |
| `+0x30` | `float` | `minFallDamageSpeed` | [I] live 30.0 |
| `+0x34` | `float` | `maxFallDamageSpeed` | [I] live 140.0 |
| `+0x38` | `float` | `shieldRechargeAtTime` | [V: Damage] `MyTime+0x04 + shieldRegenCooldownTime` |
| `+0x3C` | `float` | `shieldRegenCooldownTime` | [V: Damage] live 6.0 |
| `+0x40` | `int` | `numLifestealHits` | [I] |
| `+0x44` | `float` | `leftOverHeal` | [V: Heal] fractional heal accumulator |
| `+0x48` | `float` | `overhealRemovalFractionPerSecond` | [I] live 0.025 |
| `+0x4C` | `float` | `shieldHealingPerTick` | [I] live 25.0 |
| `+0x50` | `float` | `shieldHealingValue` | [I] |
| `+0x54` | `float` | `healingValue` | [I] |
| `+0x58` | `float` | `healingTime` | [I] live 5.04 |
| `+0x5C` | `float` | `healInterval` | [I] live 6.0 |
| `+0x60` | `float` | `healPerInterval` | [I] live 1.0 |
| `+0x64` | `float` | `healingPerMinute` | [I] live 10.0 |
| `+0x68` | `float` | `damageCooldown` | [V] compared with `0.1f` in `DamagePlayer`/`Damage`/`CanTakeDamage` |

Static fields block (`klass + 0xB8`):

| Static off | Type | Field | Notes |
|---|---|---|---|
| `+0x00` | `int` | `maxMaxHp` | live `10000`; [V] (`UpdateMaxValues`, `VerifyHp`) |
| `+0x08` | `Action<PlayerHealth,DamageContainer,bool>` | `A_TakeDamage` | [I mapping], invoked after hp modification in `Damage` |
| `+0x10` | `Action<PlayerHealth,float,bool>` | `A_Heal` | [I mapping], invoked in `Heal` |
| `+0x18` | `Action<PlayerHealth>` | `A_MaxValuesChanged` | [V: invoked in `UpdateMaxValues`] |
| `+0x20` | `Action<PlayerHealth>` | `A_OverhealUpdate` | [I] |
| `+0x28` | `Action` | `A_CooldownOver` | [I] |
| `+0x30` | `Action` | `A_Died` | [V: invoked when hp <= 0 in `Damage`] |
| `+0x38` | `Action<Enemy>` | `A_Evaded` | [I] |
| `+0x40` | — | (null slot) | live 0 |
| `+0x48` | `Action` | `A_StoppedDamage` | [I] |
| `+0x50` | `Action` | `A_DamagePlayerCalled` | [V: invoked at start of `Damage`] |
| `+0x58` | `Action<int>` | `A_LifestealHealing` | [I] |

Damage flow (RVA table in section 8): `DamagePlayer` / `DamagePlayerExternal` build a `DamageContainer`
via `DamageUtility::GetPlayerDamage` then tail-jump to `Damage(PlayerHealth*, DamageContainer*, bool, ...)`.
`Damage` checks `hp > 0`, `damageCooldown <= 0.1f`, `CheckStopDamage`, `Retaliate`, then subtracts from
`shield` / `overheal` / `hp`, invokes static events, clamps hp at 0 -> `A_Died` -> `PlayerDied`.
Patching the first byte of `Damage` to `0xC3` (`ret`) disables all damage paths.

### 3.4 `Potato` (`Assets.Scripts.Tools.Potato`, slot `0x2149558`) — STATIC class

All state lives in `static_fields` (`klass + 0xB8`):

| Static off | Type | Field | Live default / value |
|---|---|---|---|
| `+0x00` | `float` | `lastCollisionTime` | `MyTime`-based |
| `+0x04` | `float` | `noCollisionTimeThreshold` | `60.0` |
| `+0x08` | `int` (`EPotatoFlags`) | `flags` | `0` at run start |
| `+0x0C` | `float` | `totalDamageDone` | accumulated |
| `+0x10` | `float` | `dmgMin1` | 1-min damage bucket |
| `+0x14` | `float` | `dmgMin2` | 2-min damage bucket |
| `+0x18` | `float` | `dmgMin5` | 5-min damage bucket |
| `+0x1C` | `float` | `dmgMin10` | 10-min damage bucket |
| `+0x20` | `float` | `dmgMin1Max` | `50000` |
| `+0x24` | `float` | `dmgMin2Max` | `250000` |
| `+0x28` | `float` | `dmgMin5Max` | `5000000` |
| `+0x2C` | `float` | `dmgMin10Max` | live `0` |
| `+0x30` | `int` | `killsMinute1` | running count (live 37) |
| `+0x34` | `int` | `killsMinute2` | running count (live 117) |
| `+0x38` | `int` | `killsMinute5` | running count (live 317) |
| `+0x3C` | `int` | `killsMinute10` | running count (live 317) |
| `+0x40` | `int` | `maxKillsMinute1` | `500` |
| `+0x44` | `int` | `maxKillsMinute2` | `2000` |
| `+0x48` | `int` | `maxKillsMinute5` | `10000` |
| `+0x4C` | `int` | `maxKillsMinute10` | `50000` |
| `+0x50` | `int` | `enemyCollisionCalls` | live 13 |
| `+0x54` | `int` | `playerDamageCalls` | live 17 |
| `+0x58` | `int` | `damageBlocksCount` | live 5 |
| `+0x5C` | `int` | `damageTakenCount` | live 0 |
| `+0x60` | `int` | `totalDamageTaken` | live 235 |
| `+0x64` | `int` | `lastKillCount` | live 327 |
| `+0x68` | `int` | `lastGoldCount` | live 78 |
| `+0x6C` | `bool` | `isRunning` | 0/1 |
| `+0x70` | `float` | `nextCheckTime` | live 584.68 |

`EPotatoFlags` (`Assets.Scripts.Tools.EPotatoFlags`):

| Name | Value | Meaning |
|---|---|---|
| `None` | `0` | clean |
| `Collision` | `0x01` | no enemy collision for > threshold |
| `Kills` | `0x02` | kill counter mismatch |
| `Gold` | `0x04` | gold mismatch |
| `Hp` | `0x08` | hp/maxHp/shield > `maxMaxHp * 1.2` (12000) (`VerifyHp`) |
| `Damage` | `0x10` | damage anomalies |
| `KillsPerMinute` | `0x20` | > maxKillsMinute1/2/5/10 thresholds |
| `HpTamper` | `0x40` | `OnHpTamper` called |

Decoded check formulas (method RVAs in §7; constants in `CONST_FLOATS`):

| Flag | Method | Condition (set bit if true) |
|---|---|---|
| `Collision` (0x01) | `CheckCollision` `0x32DA50` | `MyTime.Time.time ([MyTime static+0x04]) - Potato.lastCollisionTime (+0x00) > noCollisionTimeThreshold (+0x04 = 60.0)` (skipped once bit set; `OnPlayerCollided` sets `lastCollisionTime = Time.time`) |
| `Kills` (0x02) | `VerifyKillCount` `0x330480` | `RunStats.GetStat(0) - lastKillCount (+0x64) > (int)(EnemyManager static[0] * 1.5f)`; then `lastKillCount = RunStats.GetStat(0)` |
| `Gold` (0x04) | `VerifyGold` `0x32FD40` | `PlayerInventory+0x68 gold - lastGoldCount (+0x68) > (int)(governorInt * 1.1f)` where governorInt = class slot `0x2147F08` (`0x20008955`) static `+0x08`; then `lastGoldCount = gold` |
| `Hp` (0x08) | `VerifyHp` `0x32FF00` | `hp > maxMaxHp*1.2` OR `maxHp > maxMaxHp*1.2` OR `shield > maxMaxHp*1.2` (`maxMaxHp = 10000`, threshold `12000`) |
| `Damage` (0x10) | `Potato::Update` / `OnEnemyDamaged` | damage-window checks (`dmgMin1/2/5/10` vs `dmgMin1Max/2Max/5Max/10Max = 50000/250000/5000000/…`); exact formula in `rea/subagent-potato-audit.md` |
| `KillsPerMinute` (0x20) | `VerifyKillCountPerMinute` `0x330090` | throttled by `nextCheckTime (+0x70) = Time.time + 5.0`; when `MyTime run elapsed (+0x20) <= 60` → `killsMinute1 (+0x30) = GetStat(0)`, flag if `> maxKillsMinute1 (+0x40 = 500)`; `<=120` → `killsMinute2 (+0x34) > 2000 (+0x44)`; `<=300` → `killsMinute5 (+0x38) > 10000 (+0x48)`; `<=600` → `killsMinute10 (+0x3C) > 50000 (+0x4C)` |
| `HpTamper` (0x40) | `OnHpTamper` `0x32F2A0` | invoked by subscribed health event; trigger condition in `rea/subagent-potato-audit.md` |

### 3.5 `SteamLeaderboardsManager` static fields (slot `0x2157110`)

| Static off | Type | Field | Live value |
|---|---|---|---|
| `+0x00` | `string` | `leaderboardVersion` | `"0_6_0"` |
| `+0x08` | `string` | `leaderboardVersionDisplayText` | `"v0.6"` |
| `+0x10` | `string` | `lbNameKillsAnyFriends` | `"kills_any_friends"` |
| `+0x18` | `string` | `lbNameKillsAny` | `"kills_any_0_6_0"` |
| `+0x20` | `string[]` | `leaderboardNames` | board name array |
| `+0x28` | `Dictionary<string, LeaderboardContainer>` | `leaderboards` | runtime |
| `+0x30` | `Action<string>` | `A_LeaderboardScoreDownloaded` | [I] |
| `+0x38` | `Action<string>` | `A_LeaderboardScoreDownloadedLocal` | [I] |
| `+0x40` | `Dictionary<string, CallResult<LeaderboardFindResult_t>>` | `leaderboardFindResults` | [I] |
| `+0x48` | `Dictionary<string, CallResult<LeaderboardScoresDownloaded_t>>` | `leaderboardScoresDownloadedResults` | [V: used in UpdateLeaderboard] |
| `+0x50` | `Dictionary<...>` | `leaderboardScoresDownloadedLocalResults` | [I] |
| `+0x58` | `Dictionary<string, CallResult<LeaderboardScoreUploaded_t>>` | `leaderboardScoreUploadResults` | [V: used in UploadLeaderboardScore] |
| `+0x60` | `Action<string>` | `A_LeaderboardScoreUploaded` | [I] |

### 3.6 Leaderboard data objects

`LeaderboardContainer`:

| Offset | Type | Field |
|---|---|---|
| `+0x10` | `int` | `numEntries` (set from `SteamUserStats.GetLeaderboardEntryCount`) |
| `+0x18` | `SteamLeaderboard_t` (`uint64`) | `handle` |
| `+0x20` | `List<LeaderboardEntry>` | `globalEntries` |
| `+0x28` | `LeaderboardEntry` | `localEntry` |

`LeaderboardEntry` (object: `LeaderboardEntry_t` struct inline at `+0x10`, `int[] details` ref at `+0x30`):

| Offset | Type | Field |
|---|---|---|
| `+0x10` | `CSteamID` (`uint64`) | `m_steamIDUser` |
| `+0x18` | `int` | `m_nGlobalRank` |
| `+0x1C` | `int` | `m_nScore` |
| `+0x20` | `int` | `m_cDetails` (details count) |
| `+0x28` | `UGCHandle_t` (`uint64`) | `m_hUGC` |
| `+0x30` | `int[]` | `details` (reference) |

`Leaderboards` static fields (slot `0x213A830`):

| Static off | Type | Field | Live value |
|---|---|---|---|
| `+0x00` | `int` | `numMaxDeatils` (sic) | `64` |

### 3.7 Supporting classes

`MyTime` static fields (slot `0x2142878`):

| Static off | Type | Meaning | Live |
|---|---|---|---|
| `+0x04` | `float` | `Time.time` (used in `PlayerHealth.Damage`: `+0x04 + cooldown`) | ~866.13 |
| `+0x08` | `float` | fixed delta (~0.0665) | [I] |
| `+0x0C` | `float` | 0.02 | [I] |
| `+0x10` | `float` | 1.0 | [I] |
| `+0x20` | `float` | run elapsed seconds -> `details[2]` | 87.85 |

`MapController` static fields (slot `0x213D460`):

| Static off | Type | Field |
|---|---|---|
| `+0x00` | `PlayerInventory*` | [I] |
| `+0x10` | `MapData*` | [V: used in UploadScore] |
| `+0x18` | `StageData*` | [I] |

`MapData` object: `+0x28` `int` -> `details[0]` (live value `1`).

`MyPlayer` (slot `0x21426B8`):

| Offset | Type | Field | Notes |
|---|---|---|---|
| static `+0x08` | `MyPlayer*` | `Instance` | used for null checks in Potato/UpdateMaxValues |
| `+0x40` | `int` | field used as `details[1]` | live `2` |
| `+0x78` | `PlayerInventory*` | `playerInventory` | `GetCharacterLevel()` -> `details[7]` |

`RunStats` (slot `0x214ED68`): static `+0x00` Dictionary, `+0x08` Dictionary, `+0x10` List, `+0x18..0x58`
delegates, `+0x48` MyPlayer* (live). `RunStats::GetStat(EStat)` at RVA `0x331990`.

`Enemy` (slot `0x2170D48`): static `+0x00` `int` counter (live kill counter) -> `details[9]`.
`EnemyManager` (slot `0x2170EA8`): static `+0x00` `int` enemy counter, read by `Potato::VerifyKillCount`
(`delta kills > EnemyManager[0] * 1.5` -> `Kills` flag).

### 3.8 `DetectInteractables` (`Assets.Scripts.Inventory__Items__Pickups.Interactables.DetectInteractables`, slot `0x216DDC0`)

MonoBehaviour on the player. `Awake` reparents UI; `FixedUpdate` (RVA `0x35E6D0`) performs:

```
pos    = transform.position
radius = this->interactableRange        // +0x20
mask   = this->whatIsInteractable       // +0x24
cols   = Physics.OverlapSphere(pos, radius, mask)
for each col: if CompareTag("Interactable") compute distance, keep nearest
currentInteractable = nearest           // +0x28
```

| Offset | Type | Field | Status / notes |
|---|---|---|---|
| static `+0x00` | `Action<BaseInteractable,bool>` | static interaction event (`InteractStatic`) | [V: invoked in `TryInteract` with `(currentInteractable, Interact())`] |
| `+0x10` | `IntPtr` | UnityEngine.Object base (`m_CachedPtr`) | [V: nonzero on active object, `0` on destroyed/stale wrapper] |
| `+0x18` | `IntPtr` | padding/base | [I] |
| `+0x20` | `float` | `interactableRange` | [V] live default `5.0` |
| `+0x24` | `int` (`LayerMask`) | `whatIsInteractable` | [V] live `0x1200` (layers 9 and 12) |
| `+0x28` | `BaseInteractable*` | `currentInteractable` | [V] null when none |
| `+0x30` | `TMP_Text*` | `t_interact` | [V] |
| `+0x38` | `Transform*` | `uiParent` | [V] |
| `+0x40` | `GlyphContainer*` | `glyphContainer` | [V] |
| `+0x48` | `float` | `animationTime` | [V] live `0.3` |
| `+0x4C` | `float` | `animateOverTime` | [V] live `0.3` |
| `+0x50` | `Vector3` | `fromScale` | [V] live `(1,1,1)` |
| `+0x5C` | `Vector3` | `toScale` | [I] |

`BaseInteractable` (base class of chests/pots/shrines/portals/pedestals, tag `"Interactable"`):

| Offset | Type | Field | Status |
|---|---|---|---|
| `+0x20` | `Outline*` | `outline` | [I] |
| `+0x28` | `DetectInteractables*` | `detectInteractables` | [I] |
| `+0x30` | `Vector3` | `textOffset` | [I] |
| `+0x3C` | `Vector3` | `textOffsetCalculated` | [I] |
| `+0x48` | `bool` | `showOutline` | [I] |

Interact flow: `DetectInteractables::TryInteract` (RVA `0x35F0C0`) checks `UiManager`/`MyPlayer`
state, calls virtual `BaseInteractable::Interact()` on `currentInteractable`, stops hovering on
destroyed object, then invokes the static interaction event. `Update` handles the E input and
`StartHovering`/`StopHovering`. Scaling `interactableRange` (trainer `--interact`, default x100 ->
`5.0 * 100 = 500.0`) expands the `OverlapSphere` radius while the game's own nearest-distance
selection stays in charge.

Candidate selection inside `FixedUpdate` (loop over `OverlapSphere` colliders):
`CompareTag("Interactable")` -> `Collider::ClosestPoint` distance -> `GetComponent<BaseInteractable>`
-> virtual call `[klass+0x1A8](this)` (`CanInteract`) -> if true and distance is smaller than the
current best, select collider's GameObject. Because `InteractableChest` does not override
`CanInteract`, it inherits `BaseInteractable::CanInteract` (always true), so an unaffordable chest
could win and swallow E. **Trainer chest filter patch**: replace `InteractableChest`'s vtable slot
`[klass+0x1A8]` with a code cave (`0x1A8CEE0`) that is a 5-byte `jmp rel32` to
`InteractableChest::CanAfford` (RVA `0x3608F0`). Then unaffordable chests fail the selection test
and the nearest pot/urn/shrine wins. Restored on trainer exit.

### 3.9 `DetectPickups`

`DetectPickups` is a MonoBehaviour with field `+0x20` `UnityEngine.SphereCollider* collider`.
`UpdateRadius`/`OnInventoryInit` (RVA `0x2ED230`), `OnStatUpdated` (RVA `0x2ED280`) and `Start`
(RVA `0x2ED2D0`) call `PlayerStats::GetStat(0x1D)` (pickup radius stat, RVA `0x34C0C0`) and pass
the result to `UnityEngine.SphereCollider::set_radius` (RVA `0x17C5B60`) which tail-jumps to the
resolved icall `set_radius_Injected` (RVA `0x17C5B10`).

## 4. Leaderboard details array (`int[64]`)

Written by `Leaderboards::UploadScore`; read/validated by `Leaderboards::CanShowScore` and
`LeaderboardUi::Refresh`. Array index -> byte offset in data = `0x20 + 4*index`.

| idx | Source | Used by |
|---|---|---|
| 0 | `MapData` object `+0x28` via `MapController` static `+0x10` | – |
| 1 | `MyPlayer.Instance + 0x40` | – |
| 2 | `(int)MyTime.<static+0x20>` seconds played | must be `> 0` |
| 3 | `RunStats.GetStat(1)` | – |
| 4 | `RunStats.GetStat(2)` | – |
| 5 | `RunStats.GetStat(3)` | – |
| 6 | `RunStats.GetStat(4)` | – |
| 7 | `PlayerInventory.GetCharacterLevel()` | – |
| 8 | `RunStats.GetStat(7)` (XP gained) | XP upper-bound check |
| 9 | `Enemy` static `[0]` | must equal idx 10 and score |
| 10 | `RunStats.GetStat(0)` (kills) | XP check + equality |
| 11 | `RunStats.GetStat(5)` | XP check: `details[11]*10 + details[10]` |
| 12..19 | score hash (`int[8]`) | SHA-256 check |
| 20..22 | `GetWeapons()[0..2]` | – |
| 23..25 | `GetTomes()[0..2]` | – |
| 26 | `(int)Potato.dmgMin1` | telemetry/validation |
| 27 | `(int)Potato.dmgMin2` | |
| 28 | `(int)Potato.dmgMin5` | |
| 29 | `(int)Potato.dmgMin10` | |
| 30 | `Potato.killsMinute1` | |
| 31 | `Potato.killsMinute2` | |
| 32 | `Potato.killsMinute5` | |
| 33 | `Potato.killsMinute10` | |
| 34 | `(int)Potato.totalDamageDone` | |
| 35 | `Potato.enemyCollisionCalls` | |
| 36 | `Potato.playerDamageCalls` | |
| 37 | `Potato.damageBlocksCount` | |
| 38 | `Potato.damageTakenCount` | |
| 39 | `Potato.totalDamageTaken` | |
| 40 | `Potato.flags` | `!= 0` -> `"Cheater flags are set: <Flag>"` |
| 41 | `(int)(PlayerStats.GetStat(0x26) * 100)` | telemetry |
| 42 | `(int)(PlayerStats.GetStat(0x1E) * 100)` | |
| 43 | `(int)(PlayerStats.GetStat(0x04) * 100)` | |
| 44 | `(int)(PlayerStats.GetStat(0x19) * 100)` | MoveSpeed stat |
| 45 | `(int)PlayerStats.GetStat(0x00)` (raw, no *100) | |
| 46 | `(int)(PlayerStats.GetStat(0x0C) * 100)` | |
| 47 | `(int)(PlayerStats.GetStat(0x0F) * 100)` | |
| 48 | `(int)(PlayerStats.GetStat(0x12) * 100)` | |
| 49 | `(int)(PlayerStats.GetStat(0x13) * 100)` | |
| 50 | `(int)(PlayerStats.GetStat(0x09) * 100)` | |
| 51 | `(int)(PlayerStats.GetStat(0x20) * 100)` | |
| 52 | `(int)(PlayerStats.GetStat(0x1D) * 100)` | |
| 53..63 | zero-initialised | |

## 5. Score hash

`Leaderboards::GenerateScoreHash(int score)` RVA `0x324350`:

```
plain  = score.ToString() + GetSecretKey()        // decimal score + key string
digest = SHA256(Encoding.UTF8.GetBytes(plain))
out[i] = BitConverter.ToInt32(digest, 4*i)         // i = 0..7, little-endian int32
```

`Leaderboards::GetSecretKey()` RVA `0x3245F0`:
- array: 16 bytes from `<PrivateImplementationDetails>::144A3A25E68EF88D6930E33E673F02E901F2FF9E4ACD280B598E9E353F95FCD1`
  (metadata `fieldDefaultValues`, data offset `4437136` = `fieldAndParameterDefaultValueData` + 12832; FieldInfo token `0x04000FC9`);
- each byte XOR `0x55`;
- `Encoding.UTF8.GetString(array)`.

| Stage | Hex |
|---|---|
| raw field data | `92 53 20 c3 ba ee 2e 51 a5 a3 30 e5 69 a2 e4 0f` |
| XOR `0x55` | `c7 06 75 96 ef bb 7b 04 f0 f6 65 b0 3c f7 b1 5a` |

## 6. `CanShowScore(int score, int[] details, out string msg)` — check order & message literals

RVA `0x323FA0`. Returns `true` only if all pass; `msg` = `stringLiterals[index]`:

| Step | Condition -> error | Literal index | Text |
|---|---|---|---|
| init | `msg = ""` | 0 | `""` |
| 1 | `details[12..19] != GenerateScoreHash(score)` | 4252 | `Hashes don't match, score is invalid` |
| 2 | `details[2] <= 0` | 6370 | `Played less than 1 second` |
| 3 | `details[8] > (int)((details[11]*10 + details[10]) * rate * 1.5)` | 9282 | `Xp gained is larger than whats theoretically possible, given enemies killed` |
| 4 | `details[9] != details[10] || details[9] != score` | 3211 | `Deaths({0}) is not identical to enemieskilled({1}) or score({2})` |
| 5 | `details[40] != 0` (`Potato.flags`) | 2610 | `Cheater flags are set: ` + `((EPotatoFlags)details[40]).ToString()` |
| ok | all pass | 1591 | `All checks passed` |

`rate` is read from a static field of a rate class (used at `0x180324194`: `rax = [slot 0x1821481A8 class static+0xB8]; *(float*)rax`).

Other leaderboard literals:

| Index | Text |
|---|---|
| 2260 | `Can't update leaderboard ` |
| 2261 | `Can't upload score to leaderboard ` |
| 3644 | `Error when finding leaderboard` |
| 3645 | `Error when receiving LOCAL leaderboard scores` |
| 3646 | `Error when receiving leaderboard scores` |
| 3647 | `Error when uploading to leaderboard` |
| 6953 | `Score is not better than current score, not uploading` |

## 7. Method RVAs (subset used by tools; full dict in `megabonk_offsets.METHODS`, 111 entries)

### Leaderboards
| Method | RVA |
|---|---|
| `UploadScore(int score)` | `0x324A90` |
| `GetWeapons()` | `0x324890` |
| `GetTomes()` | `0x3246A0` |
| `GetCharacter(int[] details)` | `0x3245C0` |
| `CanShowScore(int, int[], out string)` | `0x323FA0` |
| `GetSecretKey()` | `0x3245F0` |
| `GenerateScoreHash(int)` | `0x324350` |
| `.cctor` | `0x325380` |

### SteamLeaderboardsManager
| Method | RVA |
|---|---|
| `Init()` | `0x334130` |
| `TryFindAllLeaderboards()` | `0x3354E0` |
| `FindLeaderboard(string)` | `0x333ED0` |
| `UpdateLeaderboard(string)` | `0x335620` |
| `UploadLeaderboardScore(string, int, int[])` | `0x335A50` |
| `LeaderboardFound(...)` | `0x334300` |
| `LeaderboardScoresDownloaded(...)` | `0x334BB0` |
| `LeaderboardScoresDownloadedLocal(...)` | `0x334710` |
| `LeaderboardScoreUploaded(...)` | `0x334530` |
| `HasLocalScore(string)` | `0x333FF0` |
| `OnDestroy()` | `0x335000` |
| `.cctor` | `0x335E20` |

### Leaderboard UI
| Method | RVA |
|---|---|
| `LeaderboardUi::Start` | `0x2DA100` |
| `LeaderboardUi::OnDestroy` | `0x2D9380` |
| `LeaderboardUi::Refresh` | `0x2D9890` |
| `LeaderboardUi::OnLeaderboardTypeSelected` | `0x2D96C0` |
| `LeaderboardUi::OnLeaderboardScoreDownloaded` | `0x2D9680` |
| `LeaderboardUi::OnLeaderboardScoreDownloadedLocal` | `0x2D9680` |
| `LeaderboardUi::.ctor` | `0x2DA5B0` |
| `LeaderboardEntryUi::Awake` | `0x2D8AA0` |
| `LeaderboardEntryUi::Set` | `0x2D8DA0` |
| `LeaderboardEntryUi::LoadAvatar` | `0x2D8BD0` |
| `LeaderboardEntryUi::OnPlayerInformationArrived` | `0x2D8D40` |
| `LeaderboardEntryUi::Clear` | `0x283450` |
| `LeaderboardResetTimer::Update` | `0x2D9100` |
| `LeaderboardResetTimer::GetNextMonday` | `0x2D8FE0` |

### PlayerHealth
| Method | RVA |
|---|---|
| `Damage` | `0x347320` |
| `DamagePlayer` | `0x3472C0` |
| `DamagePlayerExternal` | `0x347240` |
| `CanTakeDamage` | `0x346A40` |
| `CheckStopDamage` | `0x346C10` |
| `WillDamageKill` | `0x348B70` |
| `Retaliate` | `0x348290` |
| `Evade` | `0x3475D0` |
| `Heal` | `0x347890` |
| `Tick` | `0x3483E0` |
| `UpdateHealthRegen` | `0x3488A0` |
| `UpdateMaxValues` | `0x3488E0` |
| `UpdateRegenValues` | `0x348AF0` |
| `OnPickup` | `0x347F10` |
| `OnStatUpdate` | `0x348160` |
| `OnPlayerLanded` | `0x347F70` |
| `OnEnemyDamaged` | `0x347EF0` |
| `CheckLifestealHits` | `0x346A60` |
| `PlayerDied` | `0x348220` |
| `IsDead` | `0x347AB0` |
| `GetCombinedHp` | `0x347830` |
| `GetCombinedMaxHp` | `0x347850` |
| `GetDamageCooldown` | `0x347870` |
| `DamageCooldown` | `0x347230` |
| `CanHeal` | `0x346A00` |
| `CanLifesteal` | `0x346A20` |
| `OnDestroy` | `0x347AC0` |
| `.ctor` | `0x348C00` |
| `.cctor` | `0x348BC0` |

### DetectInteractables / BaseInteractable
| Method | RVA |
|---|---|
| `DetectInteractables::Awake` | `0x35E600` |
| `DetectInteractables::FixedUpdate` | `0x35E6D0` |
| `DetectInteractables::TryInteract` | `0x35F0C0` |
| `DetectInteractables::CanInteract` | `0x35E640` |
| `DetectInteractables::Update` | `0x35F240` |
| `DetectInteractables::StartHovering` | `0x35EE80` |
| `DetectInteractables::StopHovering` | `0x35F020` |
| `DetectInteractables::InteractableDestroyed` | `0x35EC90` |
| `DetectInteractables::RefreshGlyphContainer` | `0x35ECA0` |
| `DetectInteractables::.ctor` | `0x35F510` |
| `BaseInteractable::Start` | `0x281D00` |
| `BaseInteractable::StartHover` | `0x281BC0` |
| `BaseInteractable::StopHover` | `0x281E40` |
| `BaseInteractable::OnDestroy` | `0x281AB0` |
| `BaseInteractable::GetColor` | `0x281A60` |
| `BaseInteractable::CanInteract` | `0x281A50` |
| `BaseInteractable::GetOffset` | `0x281A90` |
| `BaseInteractable::.ctor` | `0x281EF0` |

### PlayerMovement / PlayerMovementValues
| Method | RVA |
|---|---|
| `PlayerMovement::Initialize` | `0x2F4B10` |
| `PlayerMovement::ResetState` | `0x2F7940` |
| `PlayerMovement::MovementTick` | `0x2F5BE0` |
| `PlayerMovement::Update` | `0x2816A0` |
| `PlayerMovement::UpdateTickRate` | `0x2F87D0` |
| `PlayerMovement::Freeze` | `0x2F4420` |
| `PlayerMovement::Jump` | `0x2F5700` |
| `PlayerMovement::CounterMovement` | `0x2F3B00` |
| `PlayerMovement::GetWishDir` | `0x2F4900` |
| `PlayerMovementValues::Init` | `0x3108E0` |
| `PlayerMovementValues::CreateMovement` | `0x3106C0` |
| `PlayerMovementValues::GetMoveSpeed` | `0x310850` |
| `PlayerMovementValues::GetMaxSpeed` | `0x310810` |
| `PlayerMovementValues::GetMoveSpeedMultiplier` | `0x310840` |
| `PlayerMovementValues::GetSlowdownMultiplier` | `0x3108C0` |
| `PlayerMovementValues::GetCounterMovementMultiplier` | `0x3107D0` (overload `0x3107F0`) |
| `PlayerMovementValues::get/set_moveSpeed` | `0x3109A0` / `0x310A00` |
| `PlayerMovementValues::get_maxRunSpeed` | `0x310990` |
| `PlayerMovementValues::get_airDeceleration` | `0x310970` |
| `PlayerMovementValues::get_slideForce` | `0x3109B0` |
| `PlayerMovementValues::get_extraGravity` | `0x310980` |
| `PlayerMovementValues::get_swimSpeed` | `0x3109C0` |

### Potato
| Method | RVA |
|---|---|
| `Init` | `0x32E430` |
| `Cleanup` | `0x32DB90` |
| `OnRunStarted` | `0x32F4B0` |
| `OnRunOver` | `0x32F460` |
| `OnRunEnded` | `0x32F410` |
| `OnPlayerCollided` | `0x32F360` |
| `Update` | `0x32F660` |
| `CheckCollision` | `0x32DA50` |
| `VerifyKillCount` | `0x330480` |
| `VerifyGold` | `0x32FD40` |
| `VerifyHp` | `0x32FF00` |
| `OnEnemyDamaged` | `0x32EEC0` |
| `VerifyKillCountPerMinute` | `0x330090` |
| `OnHpTamper` | `0x32F2A0` |
| `OnEnemyCollision` | `0x32EE60` |
| `OnDamageCalled` | `0x32ED30` |
| `OnDamageStopped` | `0x32ED90` |
| `OnDamageTaken` | `0x32EDF0` |
| `MarkPotato(int flag)` | `0x32ECD0` |
| `.cctor` | `0x330620` |

## 8. Reference float constants in `.rdata`

| RVA | Float | Used by |
|---|---|---|
| `0x1AB2BAC` | `0.25` | `GetMoveSpeed` stat curve: `1 + (stat-1.5)*0.25` |
| `0x1AB2BB4` | `0.4` | `GetMoveSpeed` character==1 multiplier; `GetSlowdownMultiplier(0/1)` |
| `0x1AB2BD0` | `1.0` | generic 1.0f |
| `0x1AB2BD8` | `1.5` | `GetMoveSpeed` stat baseline |
| `0x1AB2C00` | `4.0` | `GetMoveSpeed` stat multiplier clamp max |
| `0x1AB2C18` | `10.0` | `CanShowScore` XP bound: `kills * 10` |
| `0x1AB2C48` | `100.0` | `UploadScore` eStat -> int scale |
| `0x1AB2C54` | `200.0` | `CreateMovement` slideForce = mass * 200 |
| `0x1AB2EF0` | `2600.0` | `CreateMovement` moveSpeed / extraGravity = mass * 2600 |
| `0x1AB2F10` | `1.2` | `VerifyHp` threshold = `maxMaxHp * 1.2` (12000) |

## 8h. Game progression formulas: enemy HP, XP/levels, weapon upgrades (04:25, 19.12.2026)

- **Enemy HP** `EnemyStats::GetHp` RVA `0x33fc80`:
  `hp = EnemyData.hp * (1 + runTimer/60*0.065 + (5^(finalSwarmTimer/60)-1) + (4^stageIndex-1) + PlayerStats.GetStat(0x26)) * (isElite ? 10 : 1)`.
  - `CombatScaling::GetHpMultiplierAddition` `0x35cff0` returns timeTerm + finalSwarmTerm + stageTerm.
  - `CombatScaling` cctor constants (`0x35d520`): hpMultiplicationPerMinute = 0.065, speed 0.065,
    damage 0.025, knockbackResistance 0.05, stageSpeed 0.15, stageKnockback 0.25.
  - `GetFinalSwarmMultiplier` `0x35cf80`: `pow(5.0, MyTime.finalSwarmTimer/60) - 1`.
  - `MyTime.Update` `0x30e9c0`: runTimer(static+0x20) += deltaTime while unpaused/run active;
    finalSwarmTimer(static+0x24) += deltaTime only while `GameManager.IsFinalSwarm()` true (observed
    starting at runTimer=600s). `OnNewStageStarted` resets stageTimer/finalSwarmTimer.
  - `MapController.GetStageIndex` `0x342e80` returns static+0x8. `EnemyData.hp` int at +0x68;
    enemyData pointer on Enemy at +0x20. Live common swarm EnemyData: hp=8, dmg=15, xp(+0x90)=1;
    other data hp 2000/8000/9000/10000. Elite HP ×10; `EnemyData.GetEliteXp` `0x2ed570` xp ×10
    (static slot `0x2170878` static+0 = 10.0).
  - Live check: runTimer 1126.7s, finalSwarm 526.6s -> 5^8.78≈2.7M multiplier; Enemy HP ranged
    from ~5M to ~54M for base-8/elite spawns, matching 8,931,960 etc.
- **XP / character level**:
  - `PlayerInventory.GetCharacterLevel` `0x2a5850` returns `[playerXp+0x14]`; PlayerXp fields:
    xp +0x10 int, level +0x14 int, leftOverXp +0x18 float. `AddXp` `0x310a30` scales input by
    `PlayerStats.GetStat(0x20)` (XpIncreaseMultiplier) then sets level = `XpUtility.XpToLevel(totalXp)`.
  - `XpUtility.XpToLevel` `0x318650`: thresholds int[1000] at static slot `0x2170878` static+0x10
    (array data +0x20). Level = largest i (<=999) with xp >= arr[i]. Sample thresholds:
    arr[1]=8, arr[10]=298, arr[20]=1107, arr[50]=6778, arr[87]=20761, arr[100]=27554,
    arr[200]=113451, arr[300]=260463, arr[500]=743573, arr[700]=1485053, arr[900]=2490270,
    arr[999]=3086717.
- **Weapon / stat scaling**:
  - `StatModifier` fields: stat +0x10 int, modifyType +0x14 int (0 Addition, 1 Multiplication,
    2 Flat), modification +0x18 float. `GetModificationTotal(level)` `0x352260` = modification*level.
  - `WeaponBase.UpdateStat` `0x3559e0`: base value from WeaponData.GetBaseStat; iterates upgrade
    list, matches stat, accumulates add/mult/flat; live Aura lvl26 damage 6.0*(1+6.72)=46.32,
    size 1.0*(1+3.66)=4.66. Weapon upgrades stored as List<StatModifier> entries at WeaponBase+0x30
    (List size +0x18, items array +0x10).
  - PlayerStatsNew at PlayerInventory+0x10; stats Dictionary<int,float> at +0x10 (entry stride
    0x10: hash0,next4,key8,value float 0xc; data entries+0x20; count +0x20). Live lvl121 values:
    AttackDamageMultiplier(0x0c)=5.52575, AttackSpeed(0x0f)=2.2, CritChance(0x12)=0.69,
    CritDamage(0x13)=1.0, AttackSizeMultiplier(0x09)=0.5, Difficulty(0x26)=0.61,
    XpIncreaseMultiplier(0x20)=1.0, EliteDamageMultiplier(0x17)=2.24, PickupRange(0x1d)=4.0,
    Luck(0x1e)=0.25, MoveSpeedMultiplier(0x19)=1.1025, MaxHealth(0x00)=220.
  - Details stats mapping [41..52]: Difficulty*100, Luck*100, Armor*100, MoveSpeedMultiplier*100,
    MaxHealth raw, AttackDamageMultiplier*100, AttackSpeed*100, CritChance*100, CritDamage*100,
    AttackSizeMultiplier*100, XpIncreaseMultiplier*100, PickupRange*100.

## 9. Code map

| File | Contains |
|---|---|
| `megabonk_offsets.py` | all constants above as importable Python (class slots, struct offsets, `EPotatoFlags`, `DetailsIndex`, literals, `METHODS`, `CONST_FLOATS`) |
| `megabonk_trainer.py` | live trainer importing offsets from `megabonk_offsets.py` |
| `tools/dump_types.py` | metadata type/member browser over `rea/il2cpp-linked.json` |
| `tools/disasm.py` | Capstone disassembler with call-target / string annotation |
| `tools/live_probe.py` | ctypes process memory primitives |
| `tools/delegate_map2.py` | static delegate/event subscriber resolver |
| `rea/il2cpp-linked.json` | REA IL2CPP metadata + GameAssembly method address link |
| `rea/disasm-*.txt` | saved disassemblies |
