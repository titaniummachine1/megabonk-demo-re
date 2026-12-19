# Megabonk Demo (v0.6) — Reverse Engineering Notes

## 1. Target & runtime

- Steam demo `Megabonk Demo`, build `v0.6` (`leaderboardVersion = "0_6_0"`), Unity IL2CPP
  metadata version 29, x64.
- Managed code is in `GameAssembly.dll` (`Assembly-CSharp.dll` image) with metadata in
  `Megabonk Demo_Data/il2cpp_data/Metadata/global-metadata.dat`.
- Metadata method pointers and RVAs are matched to `GameAssembly.dll`; class slots referenced
  throughout the docs are lazy `Il2CppClass*` pointers in the game image's `.data` segment.
- Static fields are at `klass + 0xB8`; managed arrays have bounds/length at `+0x18` and element
  data at `+0x20`; managed strings have length at `+0x10` and UTF-16 data at `+0x14`.

## 2. Leaderboard networking

Classes: `SteamLeaderboardsManager` (static manager), `Leaderboards` (details serialization and
validation helper), `LeaderboardContainer`, `LeaderboardEntry`, `LeaderboardUi` /
`LeaderboardEntryUi`.

### Boards and lifecycle

- Two Steam leaderboards keyed by `kills`: `kills_any_0_6_0` and `kills_any_friends`.
- `Init()` fills `leaderboardNames` and calls `FindLeaderboard(name)` for each board.
- `FindLeaderboard` wraps `SteamUserStats.FindLeaderboard(name)` in a
  `CallResult<LeaderboardFindResult_t>`; the callback stores the handle in a
  `LeaderboardContainer` (`+0x18` handle, `+0x20` global entries list, `+0x28` local entry).
- `UpdateLeaderboard(name)` downloads the top 250 global entries via
  `SteamUserStats.DownloadLeaderboardEntries(handle, request, 0, 250)`; the friends board uses
  `DownloadLeaderboardEntriesForUsers(handle, [localUser], 1)`.
- Download callbacks decode entries with `GetDownloadedLeaderboardEntry` into `LeaderboardEntry`
  objects (`LeaderboardEntry_t` inline from `+0x10`, `int[] details` at `+0x30`).
- `UploadScore(score)` (called when a run result is uploaded) builds the 64-int details blob and
  calls `SteamLeaderboardsManager.UploadLeaderboardScore` for both boards. The manager looks up
  the container, ignores uploads that are not better than the locally cached entry, and calls
  `SteamUserStats.UploadLeaderboardScore(handle, keepBest=1, score, details, details.Length)`.

### Details blob (`int[64]`)

Indices: 0 map, 1 player/character, 2 run seconds, 3–6 RunStats (gold earned/spent, chests
opened, items picked up), 7 character level, 8 XP gained, 9 Enemy kill counter, 10 kills,
11 elite kills, 12–19 score hash, 20–22 weapons, 23–25 tomes, 26–29 damage buckets at
1/2/5/10 minutes, 30–33 kill checkpoints at 1/2/5/10 minutes, 34 total damage done, 35–39
collision/damage counters and damage taken, 40 `Potato.flags`, 41–52 PlayerStats snapshots
(mostly ×100; index 45 is raw MaxHealth), 53–63 zero. Full source mapping is in
`OFFSETS.md` §4.

### Score hash (`Leaderboards.GenerateScoreHash`)

- `int[8]` = little-endian int32 view of `SHA256(UTF8(score.ToString() + GetSecretKey()))`.
- `GetSecretKey()` reads a 16-byte static array from `<PrivateImplementationDetails>`, XORs each
  byte with `0x55`, decodes it as UTF-8 with replacement fallback for invalid sequences, and
  re-encodes the resulting string as UTF-8.
- The secret is embedded in the client binary.

### Validation (`Leaderboards.CanShowScore(score, details, out msg)`)

Client-side filter run when leaderboard entries are displayed (`LeaderboardUi.Refresh`):

1. Recompute `GenerateScoreHash(score)` and compare with `details[12..19]`.
2. `details[2] > 0` (seconds played).
3. XP bound: `details[8] <= (int)((details[11]*10 + details[10]) * rate * 1.5)` (rate = 10.0f).
4. Kills equality: `details[9] == details[10] == score`.
5. `details[40] == 0` (`Potato.flags`); otherwise the error text reports the set flag names.

Global entries are shown if validation passes or if the entry belongs to a Steam friend; the
friends board is unfiltered. There is no server-side validation beyond Steam storing the
uploaded score/details blob.

## 3. Run validator `Potato`

`Potato` is a static class tracking run telemetry and checking for anomalies. Key fields live
in static storage (`+0x00` last collision time, `+0x08` flags, `+0x0C` total damage, damage
buckets `+0x10..+0x1C`, limits `+0x20..+0x2C`, kill checkpoints `+0x30..+0x3C`, kill limits
`+0x40..+0x4C`, collision/damage counters `+0x50..+0x60`, `isRunning +0x6C`). Flags:
`Collision 0x01`, `Kills 0x02`, `Gold 0x04`, `Hp 0x08`, `Damage 0x10`, `KillsPerMinute 0x20`,
`HpTamper 0x40`. Detailed trigger conditions and constants are in `OFFSETS.md` §3.4.

## 4. Game progression formulas

### Enemy HP

`EnemyStats.GetHp` (`0x33FC80`):

```text
hp = EnemyData.hp * (1 + runTimer/60*0.065 + (5^(finalSwarmTimer/60)-1)
                      + (4^stageIndex-1) + PlayerStats.GetStat(0x26))
     * (isElite ? 10 : 1)
```

`CombatScaling.GetHpMultiplierAddition` (`0x35CFF0`) returns the time, final-swarm and stage
terms; `GetFinalSwarmMultiplier` (`0x35CF80`) is `5^(finalSwarmTimer/60)-1`. `MyTime.Update`
advances `runTimer` during active runs and `finalSwarmTimer` only while `GameManager.IsFinalSwarm()`
is true. Common swarm EnemyData has base HP 8, damage 15, XP 1; other EnemyData entries observed
with base HP 2000/8000/9000/10000. Elite enemies have ×10 HP and ×10 XP.

### XP / character level

`PlayerXp.xp` (`+0x10`) accumulates XP scaled by `PlayerStats.GetStat(0x20)`
(`XpIncreaseMultiplier`); level (`+0x14`) is set by `XpUtility.XpToLevel` (`0x318650`), which
uses a 1000-entry threshold table at static slot `0x2170878` (`static+0x10`). Level 999 is the
cap at 3,086,717 XP. Sample thresholds: Lv10 298, Lv20 1107, Lv50 6778, Lv87 20761, Lv100
27554, Lv200 113451, Lv300 260463, Lv500 743573, Lv700 1485053, Lv900 2490270.

### Weapon and stat scaling

`StatModifier` (stat `+0x10`, modifyType `+0x14` where 0=Addition, 1=Multiplication, 2=Flat,
modification `+0x18`) contributes `modification * level` per upgrade. `WeaponBase.UpdateStat`
(`0x3559E0`) starts from `WeaponData.GetBaseStat` and combines the upgrades' add/mult/flat
contributions. Player stats are stored in a `Dictionary<int,float>` on `PlayerStatsNew`
(`PlayerInventory+0x10` → stats dict at `+0x10`), with live values for AttackDamageMultiplier,
AttackSpeed, CritChance, CritDamage, AttackSizeMultiplier, Difficulty, XpIncreaseMultiplier,
PickupRange and related fields documented in `OFFSETS.md` §8h.

## 5. Anti-cheat / anti-debug assessment

- No third-party anti-cheat driver or kernel component; no binary/assembly integrity or
  checksum validation of `GameAssembly.dll`; no process/module/debugger enumeration in managed
  gameplay code.
- The only game-side protection is the client-side `Potato` validator, embedded score hash and
  `CanShowScore` visibility filter. Timing thresholds can mark individual runs on collision,
  kill/gold spike, HP, damage-bucket or kills-per-minute checks; flagged runs are hidden from
  non-friend views of the global board.

## 6. Tooling

- `megabonk_offsets.py` — class slots, offsets, RVAs, constants.
- `tools/disasm.py` — Capstone disassembler with call target and string annotations.
- `tools/dump_types.py` — metadata type/member browser over an IL2CPP metadata dump.
- `tools/live_probe.py` — read-only process memory helpers.
- `tools/delegate_map*.py`, `tools/find_class_probe.py`, `tools/probe_interact.py` — helper
  probes used while mapping classes and delegates.
- `rea/disasm-*.txt` — saved disassembly evidence for referenced methods.

## 7. Scope

This repository contains research notes and read-only tooling only. It excludes trainers,
injection/overlay code, automation implementations, memory-patching payloads, leaderboard
upload tooling and any account or leaderboard datasets.
