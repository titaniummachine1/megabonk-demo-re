# Megabonk Demo â€” Reverse Engineering Notes & IL2CPP Offsets

> Offline RUNE Steam-emulator copy details (downloaded v1.0.69 copy, emulator is RUNE not
> Goldberg, same GameAssembly hash as the real game) live on the **rune** branch. Main/latest
> target the real Steam game; demo targets Megabonk Demo.

> Branch layout: **main** always carries the newest trainer for the latest game build
> (Megabonk v1.0.69, native overlay native/overlay_full.cpp; latest is kept in sync with main).
> The old Megabonk Demo v0.6.1b trainer lives on the separate demo branch. See BRANCHES.md.

Research workspace for the Steam demo **Megabonk Demo** (v0.6, Unity IL2CPP metadata v29, x64).
This repository documents the game's IL2CPP runtime layout, class/field offsets, method RVAs,
leaderboard serialization and validation logic, and the progression formulas found in
`GameAssembly.dll`.

## What is in this repository

- `megabonk_trainer.py` — external Python trainer (menu/hotkeys, console mode, diagnostics).
- `megabonk_offsets.py` — class slots, struct offsets, RVAs, constants.
- `native/overlay.cpp` — native C++ D3D11/ImGui in-game overlay source (MinHook hooks, menu, automation).
- `native/build.ps1`, `native/inject.py`, `native/megabonk_offsets.h` — MinGW build script, LoadLibrary injector/unload signal, C++ offsets header.
- `native/overlay_full.cpp`, `native/megabonk_offsets_full.h`, `native/build_full.ps1` - native D3D11/ImGui in-game overlay for Megabonk v1.0.69 (full build), offsets header and build script.
- `native/probe*.cpp`, `native/probe_chest.cpp` — exploration/probe source snapshots.
- `third_party/` — Dear ImGui and MinHook sources used by the build script.
- `docs/OFFSETS.md` â€” detailed offset & structure reference with live-verified evidence notes.
- `docs/REVERSE_ENGINEERING.md` â€” architecture notes: leaderboard networking, validation, run
  telemetry (`Potato`), and progression formulas.
- `tools/` â€” research helpers: Capstone disassembler with call/string annotations,
  IL2CPP metadata browser, and live memory probe.
- `rea/disasm-*.txt` â€” saved disassembly evidence for the methods referenced in the docs.
- `rea/il2cpp-linked.json` — generated IL2CPP metadata/method-address link table used by the tools.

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

The repository includes the local trainer, native overlay source, injection/build helpers and
research tooling. It intentionally **excludes** arbitrary leaderboard-entry upload payloads or
scripts, account/Steam identifiers, leaderboard entry datasets, local logs/settings, and
compiled binaries/DLLs. The trainer/overlay are for local single-player experimentation and
interoperability research on the demo.

## Tools

The Python helpers expect the game's `GameAssembly.dll` and `global-metadata.dat` at their
standard Steam installation paths (paths can be adjusted in the scripts). They use Capstone for
disassembly and ctypes for read-only live-process inspection.

## Disclaimer

Unofficial fan research, not affiliated with the developer or publisher. Game code and assets
belong to their respective owners.

