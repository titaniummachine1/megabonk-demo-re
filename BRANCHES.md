# Branches — pick the one that matches your game build

The trainer patches exact RVAs inside `GameAssembly.dll`. A different game build has a different
code layout, so **only the branch matching your build may be used**.

| Branch  | Game build | Executable | GameAssembly.dll SHA-256 |
|---------|------------|------------|--------------------------|
| `demo`  | Megabonk Demo v0.6.1b | `Megabonk Demo.exe` | `64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d` |
| `latest`| Megabonk v1.0.69 (build 21750826) + the demo | `Megabonk.exe` / `Megabonk Demo.exe` | `4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e` / `64c4dbfe…` |

`demo` is the frozen original demo release (v0.6 offsets, tested live).

`latest` is the version-gated trainer: it identifies the running game by the SHA-256 of its
`GameAssembly.dll` (`megabonk_profiles.py` → `identify(pid)`) before touching anything.
Unknown hash → refuses to attach (exit 2); known build without verified offsets → refuses too.
Today `latest` verifies the demo (`demo_0_6_1b`) and the full 1.0.69 build is recognised but
still refused until its offset set is derived and verified.
