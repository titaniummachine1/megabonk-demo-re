# Megabonk Demo â€” Reverse Engineering Notes & IL2CPP Offsets

Research workspace for the Steam demo **Megabonk Demo** (v0.6, Unity IL2CPP metadata v29, x64).
This repository documents the game's IL2CPP runtime layout, class/field offsets, method RVAs,
leaderboard serialization and validation logic, and the progression formulas found in
`GameAssembly.dll`.

## What is in this repository

- `megabonk_offsets.py` â€” single source of truth for class slots, struct offsets, field constants,
  enum values, method RVAs and reference floats used by the tooling.
- `docs/OFFSETS.md` â€” detailed offset & structure reference with live-verified evidence notes.
- `docs/REVERSE_ENGINEERING.md` â€” architecture notes: leaderboard networking, validation, run
  telemetry (`Potato`), and progression formulas.
- `tools/` â€” read-only research helpers: Capstone disassembler with call/string annotations,
  IL2CPP metadata browser, live memory probe, delegate mapping helpers.
- `rea/disasm-*.txt` â€” saved disassembly evidence for the methods referenced in the docs.

## Highlights

- **IL2CPP runtime layout**: class slots are lazy `Il2CppClass*` pointers resolved from
  `GameAssembly.dll`; static fields live at `klass + 0xB8`; managed arrays carry length at `+0x18`
  and data at `+0x20`.
- **Leaderboard details blob**: `Leaderboards.UploadScore` builds a 64-int `details` array
  containing RunStats, level/XP, kill counter, weapons/tomes, 1/2/5/10-minute damage and kill
  buckets, collision/damage counters, `Potato` flags and 12 PlayerStats values.
- **Score hash**: `SHA256(str(score) + secret)` truncated to 8 little-endian int32 values. The
  secret is embedded in the client (16 bytes XOR `0x55`, UTF-8 decoded with replacement then
  re-encoded). Validation is entirely client-side (`Leaderboards.CanShowScore`).
- **Potato validator**: flag checks for collisions, kill spikes, gold spikes, HP limits, damage
  buckets and kills-per-minute thresholds; details in `docs/OFFSETS.md` Â§3.4 and
  `docs/REVERSE_ENGINEERING.md`.
- **Enemy HP scaling**: `EnemyData.hp Ă— (1 + runTimer/60Ă—0.065 + (5^(finalSwarmTimer/60)â’1) +
  (4^stageIndexâ’1) + Difficulty) Ă— (elite ? 10 : 1)`.
- **XP / levels**: 1000-entry threshold table, max level 999 at 3,086,717 XP; XP gain scales with
  elite kills (Ă—10) and `XpIncreaseMultiplier`.
- **Weapon scaling**: per-stat `StatModifier` additions/multiplications summed across weapon
  upgrades; live Aura example documented in `docs/OFFSETS.md` Â§8h.

## Scope / omissions

This repository is **research notes and read-only tooling only**. It intentionally does not
include cheat/trainer implementations, injection or automation code, memory-patching payloads,
leaderboard upload tooling, account/Steam identifiers, or leaderboard entry datasets. The saved
disassemblies and offsets are for interoperability research and documentation of the demo's
client-side systems.

## Tools

The Python helpers expect the game's `GameAssembly.dll` and `global-metadata.dat` at their
standard Steam installation paths (paths can be adjusted in the scripts). They use Capstone for
disassembly and ctypes for read-only live-process inspection.

## Disclaimer

Unofficial fan research, not affiliated with the developer or publisher. Game code and assets
belong to their respective owners.

