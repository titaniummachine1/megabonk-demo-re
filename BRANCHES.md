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
