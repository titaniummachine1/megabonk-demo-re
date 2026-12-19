"""Fail-closed "anti-snitch" safety guard for the Megabonk trainer.

While the trainer is attached this module makes sure the game cannot report a modified run
or flag the machine as modded/cheating:

  1. Leaderboard upload kill-switch (all game builds):
       - Leaderboards::UploadScore                       - top-level run-end upload
       - SteamLeaderboardsManager(New)::UploadLeaderboardScore
       - SteamLeaderboardsManagerNew::QueueLeaderboardUpload
       - SteamLeaderboardsManagerNew::CheckUploadQueue
       - native steam_api64.dll export
         SteamAPI_ISteamUserStats_UploadLeaderboardScore (only when it is the stock Valve DLL;
         the Goldberg/RUNE crack DLL is packed and already offline, so it is left alone)

  2. Mod-loader / anti-cheat detection neutralised (full 1.0.69):
       - Assets.Scripts.Steam.LeaderboardsNew.Sus::CheckMods  -> returns false ("clean")
         (it scans loaded assemblies for BepInEx/MelonLoader/Harmony and scans the game
          directory for mod-loader files/folders; the external Python trainer itself does not
          inject anything, but any loader installed in the game folder would make the game
          flag the run as non-legit / "sus")

Every patch is checked against the expected original bytes for the exact build, verified after
writing, re-verified while active and restored on exit.  If any required patch cannot be
installed the guard fails closed and the trainer refuses to attach unless the user explicitly
passes --allow-upload.
"""
import glob
import os
import struct


# (name, gameassembly RVA, patch bytes, expected original prefix, category)
GUARD_PROFILES = {
    "demo_0_6_1b": {
        "patches": [
            ("Leaderboards::UploadScore", 0x324A90, b"\xC3",
             b"\x40\x56\x48\x83\xEC", "upload"),
            ("SteamLeaderboardsManager::UploadLeaderboardScore", 0x335A50, b"\xC3",
             b"\x48\x89\x5C\x24\x08", "upload"),
        ],
        "steam_export": True,
        "label": "Megabonk Demo v0.6.1b",
    },
    "full_1_0_69": {
        "patches": [
            ("Leaderboards::UploadScore", 0x3E2820, b"\xC3",
             b"\x89\x4C\x24\x08\x53", "upload"),
            ("SteamLeaderboardsManagerNew::UploadLeaderboardScore", 0x52A060, b"\xC3",
             b"\x40\x55\x56\x57\x41", "upload"),
            ("SteamLeaderboardsManagerNew::QueueLeaderboardUpload", 0x529E40, b"\xC3",
             b"\x40\x53\x55\x56\x57", "upload"),
            ("SteamLeaderboardsManagerNew::CheckUploadQueue", 0x528050, b"\xC3",
             b"\x48\x83\xEC\x38\x80", "upload"),
            # Sus::CheckMods(out string reason) -> bool suspicious.  Return false (clean).
            ("Sus::CheckMods", 0x3F13A0, b"\x30\xC0\xC3",
             b"\x48\x89\x4C\x24\x08\x53", "anticheat"),
        ],
        "steam_export": True,
        "label": "Megabonk v1.0.69",
    },
}

STEAM_UPLOAD_EXPORT = "SteamAPI_ISteamUserStats_UploadLeaderboardScore"
# xor eax, eax ; ret  -> SteamAPICall_t 0 (invalid/failure), no upload
STEAM_EXPORT_PATCH = b"\x31\xC0\xC3"


def _pe_export_rva(path, export_name):
    """Return the RVA of an export from a PE file (stdlib only). None if not found."""
    with open(path, "rb") as f:
        b = f.read()
    if len(b) < 0x40 or b[:2] != b"MZ":
        return None
    e_lfanew = struct.unpack_from("<I", b, 0x3C)[0]
    if b[e_lfanew:e_lfanew + 4] != b"PE\0\0":
        return None
    coff = e_lfanew + 4
    nsec = struct.unpack_from("<H", b, coff + 2)[0]
    optsz = struct.unpack_from("<H", b, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", b, opt)[0]
    dd = opt + (112 if magic == 0x20B else 96)
    exp_rva, exp_sz = struct.unpack_from("<II", b, dd)
    if not exp_rva:
        return None
    secs = []
    so = opt + optsz
    for i in range(nsec):
        o = so + i * 40
        vs, va, rs, pr = struct.unpack_from("<IIII", b, o + 8)
        secs.append((va, vs, pr, rs))

    def rva_to_off(rva):
        for va, vs, pr, rs in secs:
            if va <= rva < va + max(vs, rs):
                off = pr + (rva - va)
                if off < len(b):
                    return off
        return None

    eo = rva_to_off(exp_rva)
    if eo is None or eo + 40 > len(b):
        return None
    (flags, ts, mj, mn, name_rva, base, nfuncs, nnames,
     addr_funcs, addr_names, addr_ords) = struct.unpack_from("<IIHHIIIIIII", b, eo)
    names_off = rva_to_off(addr_names)
    ords_off = rva_to_off(addr_ords)
    funcs_off = rva_to_off(addr_funcs)
    if names_off is None or ords_off is None or funcs_off is None:
        return None
    name_b = export_name.encode("ascii")
    for i in range(nnames):
        nr = struct.unpack_from("<I", b, names_off + 4 * i)[0]
        no = rva_to_off(nr)
        if no is None:
            continue
        end = b.find(b"\0", no, no + 256)
        if end < 0:
            continue
        if b[no:end] != name_b:
            continue
        ordi = struct.unpack_from("<H", b, ords_off + 2 * i)[0]
        if ordi >= nfuncs:
            return None
        return struct.unpack_from("<I", b, funcs_off + 4 * ordi)[0]
    return None


def _looks_like_x64_function(bytes8):
    """Heuristic: only patch a steam_api64 export that is normal un-packed Valve code.
    The Goldberg/RUNE crack DLL has packed/random bytes at the export RVA (and is offline
    anyway), so we must not clobber it."""
    if not bytes8:
        return False
    b0 = bytes8[0]
    # Common Windows x64 prologues:
    #   48 89/8B/83/81/8D ...  (REX.W mov/sub/lea)
    #   40 53/55/56/57 ...     (REX push)
    #   4C 8B/89 ...           (REX.WR)
    #   E9 ...                 (jmp thunk)
    #   FF 25 ...              (jmp [rip+disp] import thunk)
    if b0 in (0x48, 0x4C, 0x40, 0xE9, 0xFF, 0x55, 0x53):
        return True
    return False


class SafetyGuard:
    """Installs, verifies and restores all anti-snitch patches for a build profile."""

    def __init__(self, game, profile_key, exe_dir=None):
        self.g = game
        self.profile_key = profile_key
        self.exe_dir = exe_dir
        self.spec = GUARD_PROFILES.get(profile_key)
        self.active = False
        self.patches = {}        # addr -> {name, orig, new, cat}
        self.native = None       # {addr, orig, new, path, rva}
        self.native_status = "not attempted"
        self.errors = []
        self.warnings = []
        self.anticheat_covered = False

    # -- helpers ---------------------------------------------------------------
    def _steam_dll_path(self):
        if not self.exe_dir:
            return None
        cands = []
        for pat in ("*_Data/Plugins/x86_64/steam_api64.dll",
                    "*/Plugins/x86_64/steam_api64.dll",
                    "steam_api64.dll"):
            cands += glob.glob(os.path.join(self.exe_dir, pat))
        for c in cands:
            if os.path.isfile(c):
                return c
        return None

    # -- install / verify / restore -------------------------------------------
    def install(self):
        self.errors = []
        self.warnings = []
        self.patches = {}
        self.native = None
        if not self.spec:
            self.errors.append(f"no safety-guard profile for {self.profile_key!r}")
            return False

        for name, rva, patch, expect, cat in self.spec["patches"]:
            addr = self.g.ga_base + rva
            cur = self.g.read(addr, max(len(patch), len(expect)))
            if cur is None:
                self.errors.append(f"{name}: cannot read code at {addr:#x}")
                continue
            if cur[:len(patch)] == patch:
                # already patched (e.g. previous crashed trainer run) - treat as active
                self.patches[addr] = {"name": name, "orig": cur[:len(patch)],
                                      "new": patch, "cat": cat}
                continue
            if cur[:len(expect)] != expect:
                self.errors.append(
                    f"{name}: unexpected code bytes at {addr:#x} (got {cur[:len(expect)].hex()} "
                    f"expected {expect.hex()}) - wrong game build?")
                continue
            if not self.g.write_exec(addr, patch):
                self.errors.append(f"{name}: write failed at {addr:#x}")
                continue
            if self.g.read(addr, len(patch)) != patch:
                self.errors.append(f"{name}: verify failed at {addr:#x}")
                continue
            self.patches[addr] = {"name": name, "orig": cur[:len(patch)],
                                  "new": patch, "cat": cat}

        # anti-snitch: Sus::CheckMods must be among the successfully patched targets
        self.anticheat_covered = any(p["cat"] == "anticheat" for p in self.patches.values())
        if any(cat == "anticheat" for _, _, _, _, cat in self.spec["patches"]) and not self.anticheat_covered:
            self.errors.append("Sus::CheckMods anti-detection patch was not installed")

        # native steam_api64 export backstop (best effort, never touches the packed emulator)
        self._install_native()

        if self.errors:
            self.restore()
            return False
        self.active = True
        return True

    def _install_native(self):
        self.native_status = "not attempted"
        if not self.spec.get("steam_export", True):
            self.native_status = "disabled by profile"
            return
        path = self._steam_dll_path()
        if not path:
            self.native_status = "steam_api64.dll not found (skipped)"
            self.warnings.append(self.native_status)
            return
        rva = _pe_export_rva(path, STEAM_UPLOAD_EXPORT)
        if rva is None:
            self.native_status = "export not found (skipped)"
            self.warnings.append(self.native_status)
            return
        base = self.g._module_base("steam_api64.dll")
        if not base:
            self.native_status = "module not loaded yet (game-level upload patches active)"
            self.warnings.append(self.native_status)
            return
        addr = base + rva
        cur = self.g.read(addr, max(len(STEAM_EXPORT_PATCH), 8))
        if cur is None:
            self.native_status = "cannot read export code (skipped)"
            self.warnings.append(self.native_status)
            return
        if cur[:len(STEAM_EXPORT_PATCH)] == STEAM_EXPORT_PATCH:
            self.native = {"addr": addr, "orig": cur[:len(STEAM_EXPORT_PATCH)],
                           "new": STEAM_EXPORT_PATCH, "path": path, "rva": rva}
            self.native_status = "export already patched (Steam uploads blocked natively)"
            return
        if not _looks_like_x64_function(cur[:8]):
            # packed/virtualized emulator DLL (Goldberg/RUNE) - already offline, do not patch
            self.native_status = "packed/offline emulator steam_api64.dll (not patched, already offline)"
            return
        if not self.g.write_exec(addr, STEAM_EXPORT_PATCH):
            self.native_status = "export patch write failed (game-level upload patches active)"
            self.warnings.append(self.native_status)
            return
        if self.g.read(addr, len(STEAM_EXPORT_PATCH)) != STEAM_EXPORT_PATCH:
            self.native_status = "export patch verify failed (game-level upload patches active)"
            self.warnings.append(self.native_status)
            return
        self.native = {"addr": addr, "orig": cur[:len(STEAM_EXPORT_PATCH)],
                       "new": STEAM_EXPORT_PATCH, "path": path, "rva": rva}
        self.native_status = "steam_api64 upload export blocked (native backstop)"

    def verify(self):
        """Re-assert every patch if the game (or anything else) overwrote it."""
        if not self.active:
            return True
        ok = True
        for addr, info in self.patches.items():
            cur = self.g.read(addr, len(info["new"]))
            if cur != info["new"]:
                if not self.g.write_exec(addr, info["new"]):
                    ok = False
                elif self.g.read(addr, len(info["new"])) != info["new"]:
                    ok = False
        if self.native:
            cur = self.g.read(self.native["addr"], len(self.native["new"]))
            if cur != self.native["new"]:
                if not self.g.write_exec(self.native["addr"], self.native["new"]):
                    ok = False
        return ok

    def restore(self):
        for addr, info in list(self.patches.items()):
            try:
                # only restore if our patch is still there (or always - we own the bytes)
                if self.g.read(addr, len(info["new"])) == info["new"]:
                    self.g.write_exec(addr, info["orig"])
            except Exception:
                pass
        self.patches = {}
        if self.native:
            try:
                if self.g.read(self.native["addr"], len(self.native["new"])) == self.native["new"]:
                    self.g.write_exec(self.native["addr"], self.native["orig"])
            except Exception:
                pass
            self.native = None
        self.active = False
        self.anticheat_covered = False

    # -- reporting -------------------------------------------------------------
    def summary(self):
        if not self.active:
            return "OFF"
        upload_n = sum(1 for p in self.patches.values() if p["cat"] == "upload")
        ac = "anti-snitch ON" if self.anticheat_covered else "anti-snitch n/a"
        ns = self.native_status
        if len(ns) > 48:
            ns = ns[:45] + "..."
        return f"ON ({upload_n} upload patches, {ac}, {ns})"
