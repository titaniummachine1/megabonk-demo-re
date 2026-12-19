# Branches — pick the one that matches your game build

The trainer patches exact RVAs inside `GameAssembly.dll`. A different game build has a different
code layout, so **only the branch matching your build may be used**. The trainer enforces this at
attach time: it hashes the running game's `GameAssembly.dll` and refuses to touch a build it does
not know (see `megabonk_profiles.py`).

| Branch  | Game build | Executable | GameAssembly.dll SHA-256 | Status |
|---------|------------|------------|--------------------------|--------|
| `demo`  | Megabonk Demo v0.6.1b | `Megabonk Demo.exe` | `64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d` | verified offsets, tested live |
| `latest`| Megabonk v1.0.69 (build 21750826) | `Megabonk.exe` | `4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e` | **handshake + metadata layer only; full offsets still being derived — full build is refused until then** |
| `main`  | Megabonk Demo v0.6.1b | `Megabonk Demo.exe` | `64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d` | frozen mirror of the original demo release |

## How the trainer decides

`megabonk_profiles.py` → `identify(pid)`:

1. Reads the process image path → `<dir>\GameAssembly.dll`.
2. SHA-256 of that file.
3. Looks the hash up in `PROFILES`.
   * unknown hash → **refuse** (`exit 2`): a game update changed the layout; old offsets would
     corrupt the process.
   * known hash but not in `SUPPORTED_OFFSETS` (e.g. `full_1_0_69` on `latest` today) → **refuse**
     with "no verified offsets for this build yet".
   * known + supported → attach and use that profile's offsets.

`SUPPORTED_OFFSETS` gains `full_1_0_69` only after its RVAs are derived from the 1.0.69
`GameAssembly.dll` and verified live (per-method: `PlayerHealth::Damage`, movement floats,
pickup call sites, chest vtable slot, interaction range, Potato flags).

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
  it, and `Quit & Restore` puts every original byte back.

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
