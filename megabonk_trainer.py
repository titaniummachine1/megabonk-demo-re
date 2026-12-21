#!/usr/bin/env python3
"""
Megabonk Demo trainer  (IL2CPP / Unity 6 demo, v0.6.1b)

Features
  * God mode / full health: patches PlayerHealth::Damage() in-memory to `ret`
    (so every damage path - DamagePlayer, DamagePlayerExternal, direct Damage -
    becomes a no-op) and tops hp up to maxHp whenever it differs.
  * Speed multiplier: scales PlayerMovementValues.moveSpeed / maxRunSpeed /
    slideForce (base values are remembered and re-applied, so stat updates and
    character switches are handled).
  * Interaction range multiplier: scales DetectInteractables.interactableRange
    (default 5.0 -> 500.0 at x100), so E interacts with the closest interactable
    (chests, pots, shrines, pedestals...) found by the game's own OverlapSphere.
  * Pickup magnet radius: hooks the 3 DetectPickups PlayerStats::GetStat(0x1D)
    call sites through a 16-byte code cave that returns 500.0f, so the game's
    own SphereCollider::set_radius applies radius 500 on Start/OnInventoryInit/
    OnStatUpdated (xp/gold/pickup magnet).

Offsets come from megabonk_offsets.py (single source of truth).
Everything is restored when the script exits (Ctrl+C).
No external dependencies (stdlib ctypes only).

Usage:
  python megabonk_trainer.py                  # health ON, speed x2.0, interact x100, pickup 500
  python megabonk_trainer.py --speed 3.5
  python megabonk_trainer.py --interact 1     # disable interaction range scaling
  python megabonk_trainer.py --pickup 0       # disable pickup radius hook
  python megabonk_trainer.py --no-health --speed 2
  python megabonk_trainer.py --seconds 10     # auto-exit (for testing)
  python megabonk_trainer.py --diag           # print live state, no writes

Menu: tkinter always-on-top slider window (default; --no-menu for console mode).
  INSERT  show / hide the menu window
  The menu stays attached across a game restart (auto re-attach with same settings).

Hotkeys (global, while the trainer runs):
  F1  toggle god mode
  F2  speed +0.5
  F3  speed -0.5 (min 1.0)
  F4  speed reset to 2.0
  F5  rescan for PlayerHealth / PlayerMovement / DetectInteractables
  F6  toggle interaction range x100 / off
  F7  toggle pickup radius 500 / off
  F8  toggle "skip unaffordable chests" (chest CanInteract -> CanAfford)
  F10 exit
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import os
import struct
import sys
import threading
import time

import megabonk_guard

# ----------------------------------------------------------------------------
# Offsets: single source of truth lives in megabonk_offsets.py
# ----------------------------------------------------------------------------
from megabonk_profiles import PROFILES
from megabonk_offsets import (
    GAME_EXE,
    SLOT_PLAYER_MOVEMENT,
    SLOT_PLAYER_MOVEMENT_VALUES,
    SLOT_PLAYER_HEALTH,
    SLOT_POTATO,
    POTATO_FLAGS,
    POTATO_IS_RUNNING,
    KLASS_STATIC_FIELDS,
    PM_STATIC_INSTANCE,
    PM_MOVEMENT_VALUES,
    PMV_MOVE_SPEED,
    PMV_MAX_RUN_SPEED,
    PMV_SLIDE_FORCE,
    PH_HP,
    PH_MAX_HP,
    PH_OVERHEAL,
    DAMAGE_RVA,
    DAMAGE_PATCH,
    SLOT_DETECT_INTERACTABLES,
    DI_CACHED_PTR,
    DI_RANGE,
    DI_LAYER_MASK,
    DI_CURRENT_INTERACTABLE,
    PICKUP_GETSTAT_CALL_RVAS,
    PICKUP_GETSTAT_RVA,
    PICKUP_CODE_CAVE_RVA,
    PICKUP_CODE_CAVE_SIZE,
    PICKUP_RADIUS_DEFAULT,
    CHEST_CLASS_NAME,
    CHEST_CLASS_NAMESPACE,
    CHEST_VTABLE_CANINTERACT_PTR,
    CHEST_VTABLE_CANINTERACT_INFO,
    BASEINTERACTABLE_CANINTERACT_RVA,
    CHEST_CANAFFORD_RVA,
    CHEST_FILTER_CODE_CAVE_RVA,
    CHEST_FILTER_CODE_CAVE_SIZE,
    UPLOAD_SCORE_RVA,
    SLM_UPLOAD_SCORE_RVA,
)

# Names of the offset constants that differ per build profile.
_PROFILE_OFFSET_NAMES = (
    "GAME_EXE", "SLOT_PLAYER_MOVEMENT", "SLOT_PLAYER_MOVEMENT_VALUES", "SLOT_PLAYER_HEALTH",
    "SLOT_POTATO", "POTATO_FLAGS", "POTATO_IS_RUNNING", "KLASS_STATIC_FIELDS",
    "PM_STATIC_INSTANCE", "PM_MOVEMENT_VALUES", "PMV_MOVE_SPEED", "PMV_MAX_RUN_SPEED",
    "PMV_SLIDE_FORCE", "PH_HP", "PH_MAX_HP", "PH_OVERHEAL", "DAMAGE_RVA", "DAMAGE_PATCH",
    "SLOT_DETECT_INTERACTABLES", "DI_CACHED_PTR", "DI_RANGE", "DI_LAYER_MASK",
    "DI_CURRENT_INTERACTABLE", "PICKUP_GETSTAT_CALL_RVAS", "PICKUP_GETSTAT_RVA",
    "PICKUP_CODE_CAVE_RVA", "PICKUP_CODE_CAVE_SIZE", "PICKUP_RADIUS_DEFAULT",
    "CHEST_CLASS_NAME", "CHEST_CLASS_NAMESPACE", "CHEST_VTABLE_CANINTERACT_PTR",
    "CHEST_VTABLE_CANINTERACT_INFO", "BASEINTERACTABLE_CANINTERACT_RVA", "CHEST_CANAFFORD_RVA",
    "CHEST_FILTER_CODE_CAVE_RVA", "CHEST_FILTER_CODE_CAVE_SIZE", "UPLOAD_SCORE_RVA",
    "SLM_UPLOAD_SCORE_RVA",
)
_OFFSET_MODULE_BY_PROFILE = {
    "demo_0_6_1b": "megabonk_offsets",
    "full_1_0_69": "megabonk_offsets_full",
}


def load_offsets_for_profile(profile_key):
    """Bind module-level offset globals to the offsets module for the attached build."""
    import importlib
    mod = importlib.import_module(_OFFSET_MODULE_BY_PROFILE.get(profile_key, "megabonk_offsets"))
    g = globals()
    for name in _PROFILE_OFFSET_NAMES:
        g[name] = getattr(mod, name)
    return mod

# Safety guard ("anti-snitch"): leaderboard upload kill-switch + anti-cheat/mod-loader detection
# neutralisation are implemented per build profile in megabonk_guard.py.  Default ON and
# fail-closed: if the guard cannot be installed the trainer refuses to attach.
UPLOAD_PATCH = b"\xC3"
UPLOAD_PATCH_RVAS_DEFAULT = (UPLOAD_SCORE_RVA, SLM_UPLOAD_SCORE_RVA)  # legacy demo defaults (kept for reference)

# ----------------------------------------------------------------------------
# Win32 plumbing
# ----------------------------------------------------------------------------
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)
user32 = ctypes.WinDLL("user32", use_last_error=True)

PROCESS_ALL_ACCESS = 0x1F0FFF
LIST_MODULES_ALL = 0x03

k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.CloseHandle.argtypes = [wt.HANDLE]
k32.ReadProcessMemory.restype = wt.BOOL
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                  ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.WriteProcessMemory.restype = wt.BOOL
k32.WriteProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                   ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.VirtualProtectEx.restype = wt.BOOL
k32.VirtualProtectEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                                 wt.DWORD, ctypes.POINTER(wt.DWORD)]
k32.VirtualQueryEx.restype = ctypes.c_size_t
k32.VirtualQueryEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.CreateToolhelp32Snapshot.argtypes = [wt.DWORD, wt.DWORD]

psapi.EnumProcessModulesEx.restype = wt.BOOL
psapi.EnumProcessModulesEx.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.DWORD,
                                       ctypes.POINTER(wt.DWORD), wt.DWORD]
psapi.GetModuleBaseNameW.restype = wt.DWORD
psapi.GetModuleBaseNameW.argtypes = [wt.HANDLE, wt.HMODULE, wt.LPWSTR, wt.DWORD]
psapi.GetModuleInformation.restype = wt.BOOL
psapi.GetModuleInformation.argtypes = [wt.HANDLE, wt.HMODULE, ctypes.c_void_p, wt.DWORD]

user32.GetAsyncKeyState.restype = ctypes.c_short
user32.GetAsyncKeyState.argtypes = [ctypes.c_int]


class MODULEINFO(ctypes.Structure):
    _fields_ = [("lpBaseOfDll", ctypes.c_void_p),
                ("SizeOfImage", wt.DWORD),
                ("EntryPoint", ctypes.c_void_p)]


class MEMORY_BASIC_INFORMATION(ctypes.Structure):
    _fields_ = [("BaseAddress", ctypes.c_void_p),
                ("AllocationBase", ctypes.c_void_p),
                ("AllocationProtect", wt.DWORD),
                ("PartitionId", wt.WORD),
                ("RegionSize", ctypes.c_size_t),
                ("State", wt.DWORD),
                ("Protect", wt.DWORD),
                ("Type", wt.DWORD)]


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD),
                ("th32ProcessID", wt.DWORD), ("th32DefaultHeapID", ctypes.c_void_p),
                ("th32ModuleID", wt.DWORD), ("cntThreads", wt.DWORD),
                ("th32ParentProcessID", wt.DWORD), ("pcPriClassBase", ctypes.c_long),
                ("dwFlags", wt.DWORD), ("szExeFile", wt.WCHAR * 260)]


def find_game_pid(exe_name=None, supported_only=True):
    """Find a running Megabonk process.  With supported_only (default) only a process whose
    executable is one of the known profiles is returned (so an unknown/newer build is ignored)."""
    names = [exe_name] if exe_name else [p["exe"] for p in PROFILES.values()]
    snap = k32.CreateToolhelp32Snapshot(0x2, 0)
    if snap in (0, -1, ctypes.c_void_p(-1).value):
        return None
    try:
        entry = PROCESSENTRY32W()
        entry.dwSize = ctypes.sizeof(entry)
        ok = k32.Process32FirstW(snap, ctypes.byref(entry))
        while ok:
            if entry.szExeFile.lower() in [n.lower() for n in names]:
                return entry.th32ProcessID
            ok = k32.Process32NextW(snap, ctypes.byref(entry))
    finally:
        k32.CloseHandle(snap)
    return None


def attach_profile(pid, require_supported=True):
    """Return (profile_key, profile_dict, exe_path).  Raises RuntimeError with a clear message when
    the running build is not one the trainer has verified offsets for."""
    import megabonk_profiles
    return megabonk_profiles.identify(pid, require_supported=require_supported)


class Game:
    def __init__(self, pid):
        self.pid = pid
        self.h = k32.OpenProcess(PROCESS_ALL_ACCESS, False, pid)
        if not self.h:
            raise OSError(f"OpenProcess failed: {ctypes.get_last_error()}")
        self.ga_base = self._module_base("gameassembly.dll")
        if not self.ga_base:
            raise RuntimeError("GameAssembly.dll not found in process")

    def close(self):
        if getattr(self, "h", None):
            k32.CloseHandle(self.h)
            self.h = None

    def _module_base(self, name):
        arr = (wt.HMODULE * 2048)()
        needed = wt.DWORD()
        if not psapi.EnumProcessModulesEx(self.h, arr, ctypes.sizeof(arr),
                                          ctypes.byref(needed), LIST_MODULES_ALL):
            return None
        for i in range(needed.value // ctypes.sizeof(wt.HMODULE)):
            buf = ctypes.create_unicode_buffer(260)
            psapi.GetModuleBaseNameW(self.h, arr[i], buf, 260)
            if buf.value.lower() == name:
                mi = MODULEINFO()
                psapi.GetModuleInformation(self.h, arr[i], ctypes.byref(mi), ctypes.sizeof(mi))
                return mi.lpBaseOfDll
        return None

    # -- raw memory -----------------------------------------------------------
    def read(self, addr, size):
        if not addr:
            return None
        buf = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t()
        if not k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
            return None
        if got.value != size:
            return None
        return buf.raw

    def write(self, addr, data):
        got = ctypes.c_size_t()
        ok = k32.WriteProcessMemory(self.h, ctypes.c_void_p(addr), data, len(data), ctypes.byref(got))
        return bool(ok) and got.value == len(data)

    def write_exec(self, addr, data):
        """Write to (possibly RX) code page, restore protection afterwards."""
        old = wt.DWORD()
        if not k32.VirtualProtectEx(self.h, ctypes.c_void_p(addr), len(data), 0x40, ctypes.byref(old)):
            return False
        try:
            return self.write(addr, data)
        finally:
            tmp = wt.DWORD()
            k32.VirtualProtectEx(self.h, ctypes.c_void_p(addr), len(data), old.value, ctypes.byref(tmp))

    def u64(self, addr):
        b = self.read(addr, 8)
        return struct.unpack("<Q", b)[0] if b else None

    def u32(self, addr):
        b = self.read(addr, 4)
        return struct.unpack("<I", b)[0] if b else None

    def i32(self, addr):
        b = self.read(addr, 4)
        return struct.unpack("<i", b)[0] if b else None

    def f32(self, addr):
        b = self.read(addr, 4)
        return struct.unpack("<f", b)[0] if b else None

    def cstr(self, addr, maxlen=96):
        if not addr:
            return None
        out = b""
        # read in small chunks: string literals can sit right at a page/region end
        while len(out) < maxlen:
            chunk = self.read(addr + len(out), min(16, maxlen - len(out)))
            if not chunk:
                break
            z = chunk.find(b"\0")
            if z >= 0:
                out += chunk[:z]
                break
            out += chunk
        if not out:
            return None
        try:
            return out.decode("utf-8")
        except UnicodeDecodeError:
            return None

    def klass_name(self, klass):
        if not klass or klass < 0x10000:
            return None
        name_ptr = self.u64(klass + 0x10)
        return self.cstr(name_ptr)

    # -- IL2CPP helpers ---------------------------------------------------------
    def resolve_class(self, slot_rva, expected_name):
        """The metadata-usage slot is lazily patched with the Il2CppClass*."""
        klass = self.u64(self.ga_base + slot_rva)
        if klass and self.klass_name(klass) == expected_name:
            return klass
        return None

    def read_slot_raw(self, slot_rva):
        return self.u64(self.ga_base + slot_rva)

    # -- memory scanning --------------------------------------------------------
    def scan_for_klass(self, klass, validator):
        """Return address of first object whose first qword == klass and validator(addr) is true."""
        mbi = MEMORY_BASIC_INFORMATION()
        addr = 0
        needle = struct.pack("<Q", klass)
        while addr < 0x7FFFFFFFFFFF:
            if not k32.VirtualQueryEx(self.h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
                break
            base = mbi.BaseAddress or 0
            size = mbi.RegionSize
            # IL2CPP GC heap lives in committed MEM_PRIVATE RW regions
            if (mbi.State == 0x1000 and mbi.Type == 0x20000
                    and (mbi.Protect & 0xFF) in (0x02, 0x04, 0x08, 0x20, 0x40, 0x80)
                    and 0 < size <= 0x20000000):
                buf = self.read(base, size)
                if buf:
                    start = 0
                    while True:
                        i = buf.find(needle, start)
                        if i < 0:
                            break
                        cand = base + i
                        if validator(cand):
                            return cand
                        start = i + 1
            addr = base + size
        return None


class Trainer:
    def __init__(self, game, god_mode=True, speed=2.0, hotkeys=True, interact=100.0,
                 pickup=PICKUP_RADIUS_DEFAULT, skip_chests=True, no_upload=True,
                 profile_key=None, persist_guard=True):
        self.g = game
        self.god_mode = god_mode
        self.speed = max(1.0, float(speed))
        self.interact = max(1.0, float(interact))
        self.pickup = max(0.0, float(pickup))
        self.skip_chests = bool(skip_chests)
        self.no_upload = bool(no_upload)     # kill-switch: block uploads + anti-snitch
        self.persist_guard = bool(persist_guard)  # keep guard patches after trainer exit (until game restart)
        self.hotkeys = hotkeys
        self.profile_key = profile_key or getattr(game, "profile_key", None)
        self.exe_dir = getattr(game, "exe_dir", None)
        self._upload_orig = None             # legacy field (kept for compatibility)
        self.upload_blocked = False
        self.guard = None
        self.guard_error = None
        # Fail-closed safety guard: installs BEFORE any cheat patch.  If it cannot be installed
        # the trainer refuses to attach (raise) unless no_upload was explicitly disabled.
        if self.no_upload:
            if not self.profile_key:
                raise RuntimeError("safety guard: build profile unknown (refusing to attach)")
            guard = megabonk_guard.SafetyGuard(game, self.profile_key, self.exe_dir)
            if not guard.install():
                raise RuntimeError("safety guard failed (refusing to attach): " + "; ".join(guard.errors))
            self.guard = guard
            self.upload_blocked = guard.active
            self.guard_error = None
            if guard.warnings:
                print("[guard] warnings: " + "; ".join(guard.warnings))
            print("[guard] " + guard.summary())

        self.pm_klass = None
        self.pmv_klass = None
        self.ph_klass = None
        self.potato_klass = None
        self.potato_static = None
        self.di_klass = None

        self.pm_inst = None
        self.mv_addr = None
        self.ph_addr = None
        self.di_addr = None

        # interact-range bookkeeping
        self.di_base = None
        self.di_written = None

        # speed bookkeeping
        self.mv_base = None          # (move, maxrun, slide) base floats
        self.mv_written = None       # values we wrote last

        # health bookkeeping
        self.damage_patched = False
        self.damage_orig = None

        # pickup-radius (DetectPickups GetStat call-site hook) bookkeeping
        self.pickup_patched = False
        self.pickup_orig = None          # dict rva -> original 5 bytes
        self.pickup_cave_orig = None     # original 16 bytes at the code cave
        self.pickup_code_value = None    # float currently encoded in the cave

        # chest filter (InteractableChest vtable CanInteract -> CanAfford) bookkeeping
        self.chest_klass = None
        self.chest_patched = False
        self.chest_vtable_orig = None
        self.chest_cave_orig = None
        self._last_chest_scan = 0.0
        self.chest_error = None

        self._prev_keys = {}
        self._last_ph_scan = 0.0
        self._last_di_scan = 0.0
        self.last_error = None

    # -- class resolution -------------------------------------------------------
    def resolve_classes(self):
        if not self.pm_klass:
            self.pm_klass = self.g.resolve_class(SLOT_PLAYER_MOVEMENT, "PlayerMovement")
        if not self.pmv_klass and SLOT_PLAYER_MOVEMENT_VALUES:
            self.pmv_klass = self.g.resolve_class(SLOT_PLAYER_MOVEMENT_VALUES, "PlayerMovementValues")
        if not self.ph_klass:
            self.ph_klass = self.g.resolve_class(SLOT_PLAYER_HEALTH, "PlayerHealth")
        if not self.potato_klass:
            self.potato_klass = self.g.resolve_class(SLOT_POTATO, "Potato")
            if self.potato_klass:
                self.potato_static = self.g.u64(self.potato_klass + KLASS_STATIC_FIELDS)
        if not self.di_klass:
            self.di_klass = self.g.resolve_class(SLOT_DETECT_INTERACTABLES, "DetectInteractables")
        return bool(self.pm_klass and self.ph_klass and (self.pmv_klass or not SLOT_PLAYER_MOVEMENT_VALUES))

    # -- instances --------------------------------------------------------------
    def find_movement(self):
        if not self.pm_klass:
            return False
        static = self.g.u64(self.pm_klass + KLASS_STATIC_FIELDS)
        if not static:
            return False
        inst = self.g.u64(static + PM_STATIC_INSTANCE)
        if not inst or self.g.u64(inst) != self.pm_klass:
            self.pm_inst = None
            self.mv_addr = None
            return False
        mv = self.g.u64(inst + PM_MOVEMENT_VALUES)
        if not mv:
            self.mv_addr = None
            return False
        mv_klass = self.g.u64(mv)
        if self.pmv_klass:
            if mv_klass != self.pmv_klass:
                self.mv_addr = None
                return False
        else:
            # full 1.0.69 has no static slot for PlayerMovementValues in the main menu;
            # validate/learn its Il2CppClass* from the live movementValues object instead.
            if self.g.klass_name(mv_klass) != "PlayerMovementValues":
                self.mv_addr = None
                return False
            self.pmv_klass = mv_klass
        self.pm_inst = inst
        self.mv_addr = mv
        return True

    def _valid_health(self, addr):
        klass = self.g.u64(addr)
        if klass != self.ph_klass:
            return False
        hp = self.g.i32(addr + PH_HP)
        mx = self.g.i32(addr + PH_MAX_HP)
        if hp is None or mx is None:
            return False
        return 1 <= hp <= 100000 and 1 <= mx <= 100000 and hp <= mx

    def find_health(self):
        if not self.ph_klass:
            return False
        if self.ph_addr and self._valid_health(self.ph_addr):
            return True
        self.ph_addr = None
        addr = self.g.scan_for_klass(self.ph_klass, self._valid_health)
        if addr:
            self.ph_addr = addr
            return True
        return False

    def _valid_interact(self, addr):
        if not self.di_klass or self.g.u64(addr) != self.di_klass:
            return False
        # UnityEngine.Object.m_CachedPtr at +0x10: 0 once the native object was destroyed
        # (stale wrappers from previous scenes also match the klass and keep old field values)
        if not self.g.u64(addr + DI_CACHED_PTR):
            return False
        rng = self.g.f32(addr + DI_RANGE)
        mask = self.g.u32(addr + DI_LAYER_MASK)
        if rng is None or mask is None:
            return False
        # live default: range 5.0; mask is 0x1200 (layers 9+12) in demo, 0x21200 in full 1.0.69
        # (extra layer bit 0x20000). Requiring the core 0x1200 bits filters random metadata
        # pointers that share the klass pointer and a float-looking field.
        if (mask & 0x1200) != 0x1200:
            return False
        # range is normally 5.0; allow up to 1e6 so our own written value stays valid
        return 0.05 < rng < 1e6

    def find_interact(self):
        if not self.di_klass:
            return False
        if self.di_addr and self._valid_interact(self.di_addr):
            return True
        self.di_addr = None
        addr = self.g.scan_for_klass(self.di_klass, self._valid_interact)
        if addr:
            self.di_addr = addr
            return True
        return False

    # -- cheats -----------------------------------------------------------------
    def apply_health(self):
        if not self.ph_addr:
            return
        hp = self.g.i32(self.ph_addr + PH_HP)
        mx = self.g.i32(self.ph_addr + PH_MAX_HP)
        if hp is None or mx is None:
            return
        if self.god_mode:
            if not self.damage_patched:
                patch_addr = self.g.ga_base + DAMAGE_RVA
                orig = self.g.read(patch_addr, len(DAMAGE_PATCH))
                if orig is None:
                    return
                self.damage_orig = orig
                if orig != DAMAGE_PATCH:
                    if not self.g.write_exec(patch_addr, DAMAGE_PATCH):
                        return
                self.damage_patched = True
            if hp != mx:
                self.g.write(self.ph_addr + PH_HP, struct.pack("<i", mx))
        else:
            self.unpatch_damage()

    def unpatch_damage(self):
        if self.damage_patched and self.damage_orig is not None:
            self.g.write_exec(self.g.ga_base + DAMAGE_RVA, self.damage_orig)
        self.damage_patched = False

    # -- leaderboard upload / anti-snitch kill-switch --------------------------
    def apply_no_upload(self):
        """Re-assert the safety guard patches (upload kill-switch + Sus anti-snitch)."""
        if not self.no_upload:
            self.unpatch_no_upload()
            return
        if self.guard is None:
            if not self.profile_key:
                return
            g = megabonk_guard.SafetyGuard(self.g, self.profile_key, self.exe_dir)
            if not g.install():
                self.guard_error = "; ".join(g.errors)
                print("[guard] install failed:", self.guard_error)
                return
            self.guard = g
            if g.warnings:
                print("[guard] warnings: " + "; ".join(g.warnings))
            print("[guard] " + g.summary())
        else:
            ok = self.guard.verify()
            if not ok:
                print("[guard] WARNING: failed to re-assert one or more safety patches")
        self.upload_blocked = bool(self.guard and self.guard.active)

    def unpatch_no_upload(self):
        if self.guard is not None:
            self.guard.restore()
        self._upload_orig = None
        self.upload_blocked = False

    def set_guard_enabled(self, enabled):
        """Menu F9 toggle.  Turning it on re-installs and verifies; turning it off restores."""
        enabled = bool(enabled)
        if enabled:
            self.no_upload = True
            if self.guard is None:
                if not self.profile_key:
                    self.no_upload = False
                    return False, "no build profile for guard"
                g = megabonk_guard.SafetyGuard(self.g, self.profile_key, self.exe_dir)
                if not g.install():
                    self.no_upload = False
                    return False, "; ".join(g.errors)
                self.guard = g
            else:
                if not self.guard.install():
                    self.no_upload = False
                    return False, "; ".join(self.guard.errors)
            self.upload_blocked = self.guard.active
            return True, self.guard.summary()
        self.no_upload = False
        self.unpatch_no_upload()
        return True, "OFF"

    # -- pickup radius (DetectPickups -> SphereCollider.set_radius) --------------
    @staticmethod
    def _pickup_cave_code(radius):
        bits = struct.unpack("<I", struct.pack("<f", float(radius)))[0]
        code = b"\xB8" + struct.pack("<I", bits) + b"\x66\x0F\x6E\xC0\xC3"  # mov eax,bits; movd xmm0,eax; ret
        return code.ljust(PICKUP_CODE_CAVE_SIZE, b"\xCC")

    def apply_pickup(self):
        if self.pickup <= 0:
            if self.pickup_patched:
                self.unpatch_pickup()
            return
        cave = self.g.ga_base + PICKUP_CODE_CAVE_RVA
        if not self.pickup_patched:
            orig_cave = self.g.read(cave, PICKUP_CODE_CAVE_SIZE)
            if orig_cave is None or orig_cave != b"\xCC" * PICKUP_CODE_CAVE_SIZE:
                return  # cave is not free padding; leave game untouched
            getstat = self.g.ga_base + PICKUP_GETSTAT_RVA
            origs = {}
            for rva in PICKUP_GETSTAT_CALL_RVAS:
                site = self.g.ga_base + rva
                cur = self.g.read(site, 5)
                if cur is None or cur[0] != 0xE8:
                    return
                rel = struct.unpack("<i", cur[1:5])[0]
                if site + 5 + rel != getstat:
                    return  # unexpected code, do not patch
                origs[rva] = cur
            if not self.g.write_exec(cave, self._pickup_cave_code(self.pickup)):
                return
            for rva in PICKUP_GETSTAT_CALL_RVAS:
                site = self.g.ga_base + rva
                patch = b"\xE8" + struct.pack("<i", cave - (site + 5))
                if not self.g.write_exec(site, patch):
                    return
            self.pickup_orig = origs
            self.pickup_cave_orig = orig_cave
            self.pickup_code_value = self.pickup
            self.pickup_patched = True
            return
        # already patched: update the encoded float if the target changed
        if self.pickup_code_value != self.pickup:
            if self.g.write_exec(cave, self._pickup_cave_code(self.pickup)):
                self.pickup_code_value = self.pickup

    def unpatch_pickup(self):
        if self.pickup_patched:
            if self.pickup_orig:
                for rva, orig in self.pickup_orig.items():
                    self.g.write_exec(self.g.ga_base + rva, orig)
            if self.pickup_cave_orig is not None:
                self.g.write_exec(self.g.ga_base + PICKUP_CODE_CAVE_RVA, self.pickup_cave_orig)
        self.pickup_patched = False
        self.pickup_code_value = None

    # -- chest filter: InteractableChest vtable CanInteract -> CanAfford ----------
    def find_chest_klass(self):
        """Locate InteractableChest's Il2CppClass*: metadata name string -> klass name ptr."""
        if self.chest_klass:
            return self.chest_klass
        if not self.di_klass:
            return None
        mbi = MEMORY_BASIC_INFORMATION()
        di_name_ptr = self.g.u64(self.di_klass + 0x10)
        if not di_name_ptr:
            return None
        if not k32.VirtualQueryEx(self.g.h, ctypes.c_void_p(di_name_ptr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
            return None
        sbase = mbi.BaseAddress or 0
        ssize = mbi.RegionSize
        if not (0 < ssize <= 0x4000000):
            return None
        sbuf = self.g.read(sbase, ssize)
        if not sbuf:
            return None
        i = sbuf.find(CHEST_CLASS_NAME.encode() + b"\x00")
        if i < 0:
            return None
        nameaddr = sbase + i
        needle = struct.pack("<Q", nameaddr)
        expected_vt = self.g.ga_base + BASEINTERACTABLE_CANINTERACT_RVA

        def check(buf, bufbase):
            s = 0
            while True:
                j = buf.find(needle, s)
                if j < 0:
                    return None
                K = bufbase + j - 0x10
                ns = self.g.u64(K + 0x18)
                if ns and self.g.cstr(ns) == CHEST_CLASS_NAMESPACE:
                    if self.g.u64(K + CHEST_VTABLE_CANINTERACT_PTR) == expected_vt:
                        return K
                s = j + 1

        # same allocation region as the other IL2CPP classes first (fast, ~80 MB)
        if k32.VirtualQueryEx(self.g.h, ctypes.c_void_p(self.di_klass), ctypes.byref(mbi), ctypes.sizeof(mbi)):
            kb = mbi.BaseAddress or 0
            ks = mbi.RegionSize
            if 0 < ks <= 0x20000000:
                kbuf = self.g.read(kb, ks)
                if kbuf:
                    K = check(kbuf, kb)
                    if K:
                        self.chest_klass = K
                        return K
        # fallback: scan all private RW regions
        addr = 0
        while addr < 0x7FFFFFFFFFFF:
            if not k32.VirtualQueryEx(self.g.h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
                break
            b = mbi.BaseAddress or 0
            sz = mbi.RegionSize
            if (mbi.State == 0x1000 and mbi.Type == 0x20000 and 0 < sz <= 0x20000000
                    and (mbi.Protect & 0xFF) in (0x02, 0x04, 0x08, 0x20, 0x40, 0x80)):
                buf = self.g.read(b, sz)
                if buf:
                    K = check(buf, b)
                    if K:
                        self.chest_klass = K
                        return K
            addr = b + sz
        return None

    def apply_chests(self):
        if not self.skip_chests:
            if self.chest_patched:
                self.unpatch_chests()
            return
        if self.chest_patched:
            return
        now = time.time()
        if now - self._last_chest_scan < 2.0:
            return
        self._last_chest_scan = now
        K = self.find_chest_klass()
        if not K:
            self.chest_error = "InteractableChest class not found"
            return
        cave = self.g.ga_base + CHEST_FILTER_CODE_CAVE_RVA
        orig_cave = self.g.read(cave, CHEST_FILTER_CODE_CAVE_SIZE)
        if orig_cave is None or orig_cave != b"\xCC" * CHEST_FILTER_CODE_CAVE_SIZE:
            self.chest_error = "chest cave not free padding"
            return
        slot = K + CHEST_VTABLE_CANINTERACT_PTR
        orig_vt = self.g.read(slot, 8)
        if orig_vt is None:
            return
        expected = struct.pack("<Q", self.g.ga_base + BASEINTERACTABLE_CANINTERACT_RVA)
        if orig_vt != expected:
            self.chest_error = f"unexpected vtable slot value {orig_vt.hex()}"
            return
        # cave: jmp rel32 -> InteractableChest::CanAfford (same rcx = this), pad with CC
        tgt = self.g.ga_base + CHEST_CANAFFORD_RVA
        code = b"\xE9" + struct.pack("<i", tgt - (cave + 5))
        code = code.ljust(CHEST_FILTER_CODE_CAVE_SIZE, b"\xCC")
        if not self.g.write_exec(cave, code):
            return
        if not self.g.write_exec(slot, struct.pack("<Q", cave)):
            return
        self.chest_vtable_orig = orig_vt
        self.chest_cave_orig = orig_cave
        self.chest_patched = True
        self.chest_error = None

    def unpatch_chests(self):
        if self.chest_patched and self.chest_klass:
            if self.chest_vtable_orig is not None:
                self.g.write_exec(self.chest_klass + CHEST_VTABLE_CANINTERACT_PTR, self.chest_vtable_orig)
            if self.chest_cave_orig is not None:
                self.g.write_exec(self.g.ga_base + CHEST_FILTER_CODE_CAVE_RVA, self.chest_cave_orig)
        self.chest_patched = False

    def apply_speed(self):
        if not self.mv_addr:
            return
        cur = [self.g.f32(self.mv_addr + off) for off in
               (PMV_MOVE_SPEED, PMV_MAX_RUN_SPEED, PMV_SLIDE_FORCE)]
        if any(v is None for v in cur):
            return

        if self.speed <= 1.0001:
            # restore base once, then leave the game alone
            if self.mv_base is not None and self.mv_written != self.mv_base:
                for off, v in zip((PMV_MOVE_SPEED, PMV_MAX_RUN_SPEED, PMV_SLIDE_FORCE), self.mv_base):
                    self.g.write(self.mv_addr + off, struct.pack("<f", v))
                self.mv_written = tuple(self.mv_base)
            return

        if self.mv_base is None:
            self.mv_base = list(cur)
            self.mv_written = list(cur)

        # Detect game-side rewrites (stat update / character switch / Init()).
        for i in range(3):
            base = self.mv_base[i]
            written = self.mv_written[i]
            tol = max(0.01, abs(written) * 0.002)
            if abs(cur[i] - written) > tol:
                # game changed the value: treat the new value as the fresh base
                self.mv_base[i] = cur[i]

        targets = [b * self.speed for b in self.mv_base]
        for off, cur_v, tgt in zip((PMV_MOVE_SPEED, PMV_MAX_RUN_SPEED, PMV_SLIDE_FORCE),
                                   cur, targets):
            if abs(cur_v - tgt) > max(1e-4, abs(tgt) * 1e-6):
                self.g.write(self.mv_addr + off, struct.pack("<f", tgt))
        self.mv_written = targets

    def apply_interact(self):
        if not self.di_addr:
            return
        cur = self.g.f32(self.di_addr + DI_RANGE)
        if cur is None:
            return
        if self.interact <= 1.0001:
            if self.di_base is not None and self.di_written != self.di_base:
                self.g.write(self.di_addr + DI_RANGE, struct.pack("<f", self.di_base))
                self.di_written = self.di_base
            return
        if self.di_base is None:
            self.di_base = cur
            self.di_written = cur
        tol = max(0.01, abs(self.di_written) * 0.002)
        if abs(cur - self.di_written) > tol:
            # game rewrote the range (character/stat update): rebase
            self.di_base = cur
        target = min(self.di_base * self.interact, 50000.0)
        if abs(cur - target) > max(1e-4, abs(target) * 1e-6):
            self.g.write(self.di_addr + DI_RANGE, struct.pack("<f", target))
        self.di_written = target

    # -- hotkeys ----------------------------------------------------------------
    def _pressed(self, vk):
        down = bool(user32.GetAsyncKeyState(vk) & 0x8000)
        was = self._prev_keys.get(vk, False)
        self._prev_keys[vk] = down
        return down and not was

    def handle_hotkeys(self):
        if not self.hotkeys:
            return False
        if self._pressed(0x70):       # F1
            self.god_mode = not self.god_mode
            if not self.god_mode:
                self.unpatch_damage()
            print(f"[hotkey] god mode = {'ON' if self.god_mode else 'OFF'}")
        if self._pressed(0x71):       # F2
            self.speed = round(self.speed + 0.5, 2)
            print(f"[hotkey] speed multiplier = x{self.speed:g}")
        if self._pressed(0x72):       # F3
            self.speed = max(1.0, round(self.speed - 0.5, 2))
            print(f"[hotkey] speed multiplier = x{self.speed:g}")
        if self._pressed(0x73):       # F4
            self.speed = 2.0
            print(f"[hotkey] speed multiplier = x{self.speed:g}")
        if self._pressed(0x74):       # F5
            self.ph_addr = None
            self.pm_inst = None
            self.mv_addr = None
            self.mv_base = None
            self.mv_written = None
            self.di_addr = None
            self.di_base = None
            self.di_written = None
            print("[hotkey] rescanning...")
        if self._pressed(0x75):       # F6
            self.interact = 1.0 if self.interact > 1.0001 else 100.0
            print(f"[hotkey] interact range multiplier = x{self.interact:g}")
        if self._pressed(0x76):       # F7
            self.pickup = 0.0 if self.pickup > 0 else PICKUP_RADIUS_DEFAULT
            print(f"[hotkey] pickup radius = {self.pickup:g}")
        if self._pressed(0x77):       # F8
            self.skip_chests = not self.skip_chests
            print(f"[hotkey] skip unaffordable chests = {'ON' if self.skip_chests else 'OFF'}")
        if self._pressed(0x78):       # F9
            ok, msg = self.set_guard_enabled(not self.no_upload)
            if not ok:
                print("[hotkey] guard enable failed:", msg)
            print(f"[hotkey] block leaderboard uploads + anti-snitch = "
                  f"{'ON (' + msg + ')' if self.no_upload else 'OFF'}")
        if self._pressed(0x79):       # F10
            return True
        return False

    # -- status -----------------------------------------------------------------
    def status_line(self):
        parts = []
        if self.ph_addr:
            hp = self.g.i32(self.ph_addr + PH_HP)
            mx = self.g.i32(self.ph_addr + PH_MAX_HP)
            parts.append(f"hp {hp}/{mx} {'[GOD]' if self.god_mode else ''}")
        else:
            parts.append("hp ?")
        if self.mv_addr:
            vals = [self.g.f32(self.mv_addr + off) for off in
                    (PMV_MOVE_SPEED, PMV_MAX_RUN_SPEED, PMV_SLIDE_FORCE)]
            parts.append("speed=" + "/".join(f"{v:.1f}" if v is not None else "?" for v in vals) +
                         f" (x{self.speed:g})")
        else:
            parts.append("speed ?")
        if self.di_klass:
            if self.di_addr:
                rng = self.g.f32(self.di_addr + DI_RANGE)
                target = self.g.u64(self.di_addr + DI_CURRENT_INTERACTABLE)
                parts.append(f"interact={rng:.1f}(x{self.interact:g})" + (" [target]" if target else ""))
            else:
                parts.append("interact ?")
        parts.append(f"pickup={self.pickup:g}" + (" [on]" if self.pickup_patched else " [off]"))
        parts.append(f"skipchests={'ON' if self.chest_patched else ('off' if not self.skip_chests else 'wait')}")
        if self.no_upload and self.guard is not None and self.guard.active:
            parts.append("uploads=BLOCKED" + ("+anti-snitch" if self.guard.anticheat_covered else ""))
        elif self.no_upload:
            parts.append("uploads=UNPROTECTED")
        else:
            parts.append("uploads=allowed(guard off)")
        if self.potato_static:
            flags = self.g.u32(self.potato_static + POTATO_FLAGS)
            running = self.g.u32(self.potato_static + POTATO_IS_RUNNING)
            parts.append(f"potato=0x{flags & 0xFFFFFFFF:x} run={running}")
        return " | ".join(parts)

    def potato_flags(self):
        if not self.potato_static:
            return None
        return self.g.u32(self.potato_static + POTATO_FLAGS)

    def tick(self):
        # Hard safety first: block leaderboard uploads before anything else (independent of class
        # resolution, so it is active even before a run starts).
        self.apply_no_upload()
        if not self.resolve_classes():
            return
        if not self.pm_inst or not self.find_movement():
            self.find_movement()
        now = time.time()
        if self.god_mode:
            if not self.ph_addr or not self._valid_health(self.ph_addr):
                # full heap scan is slow; only retry every 1.5 s while waiting for a run
                if now - self._last_ph_scan >= 1.5:
                    self._last_ph_scan = now
                    self.find_health()
        self.apply_speed()
        if self.interact > 1.0001 or self.di_base is not None:
            if not self.di_addr or not self._valid_interact(self.di_addr):
                if now - self._last_di_scan >= 1.5:
                    self._last_di_scan = now
                    self.find_interact()
        self.apply_interact()
        self.apply_pickup()
        self.apply_chests()
        if self.ph_addr:
            self.apply_health()
        elif not self.god_mode:
            self.unpatch_damage()

    def cleanup(self):
        self.unpatch_damage()
        self.unpatch_pickup()
        self.unpatch_chests()
        if self.no_upload and self.guard is not None and self.guard.active and self.persist_guard:
            # Leave the anti-snitch / upload kill-switch patches in place for the rest of this
            # game process, even after the trainer exits.  Cheat patches above are restored.
            print("[guard] leaving upload/anti-snitch patches active after trainer exit "
                  "(persists until game restart; use --restore-guard to undo on exit)")
            self.upload_blocked = True
        else:
            self.unpatch_no_upload()
        # restore original movement values
        if self.mv_addr and self.mv_base is not None and self.g.u64(self.mv_addr) == self.pmv_klass:
            for off, v in zip((PMV_MOVE_SPEED, PMV_MAX_RUN_SPEED, PMV_SLIDE_FORCE), self.mv_base):
                self.g.write(self.mv_addr + off, struct.pack("<f", v))
        # restore interaction range
        if self.di_addr and self.di_base is not None and self.g.u64(self.di_addr) == self.di_klass:
            self.g.write(self.di_addr + DI_RANGE, struct.pack("<f", self.di_base))


def diag(game):
    tr = Trainer(game, god_mode=False, speed=1.0, hotkeys=False, interact=1.0, pickup=0.0, skip_chests=False,
                 no_upload=False)
    print("GameAssembly base:", hex(game.ga_base))
    for name, rva, exp in (("PlayerMovement", SLOT_PLAYER_MOVEMENT, "PlayerMovement"),
                           ("PlayerMovementValues", SLOT_PLAYER_MOVEMENT_VALUES, "PlayerMovementValues"),
                           ("PlayerHealth", SLOT_PLAYER_HEALTH, "PlayerHealth"),
                           ("DetectInteractables", SLOT_DETECT_INTERACTABLES, "DetectInteractables")):
        if not rva:
            print(f"slot {name:22s}: no static slot on this build (resolved from live object at runtime)")
            continue
        raw = game.read_slot_raw(rva)
        klass = tr.g.resolve_class(rva, exp)
        print(f"slot {name:22s} rva {rva:#x}: raw={raw:#x} " +
              (f"klass={klass:#x} name={game.klass_name(klass)}" if klass else "UNRESOLVED"))
    tr.resolve_classes()
    if tr.find_movement():
        print(f"PlayerMovement.Instance = {tr.pm_inst:#x}")
        print(f"movementValues          = {tr.mv_addr:#x}")
        for lbl, off in (("moveSpeed", PMV_MOVE_SPEED), ("maxRunSpeed", PMV_MAX_RUN_SPEED),
                         ("airDeceleration", 0x18), ("slideForce", PMV_SLIDE_FORCE),
                         ("extraGravity", 0x20), ("swimSpeed", 0x24), ("counterMovement", 0x30)):
            print(f"  {lbl:16s} +{off:#04x} = {game.f32(tr.mv_addr + off)!r}")
        print(f"  inited={game.u32(tr.mv_addr + 0x28)} currentCharacter={game.i32(tr.mv_addr + 0x2C)}")
        for lbl, off in (("currentMoveSpeed", 0x50), ("currentMaxSpeed", 0x54), ("slowMul", 0x70),
                         ("currentCharacter(inst)", 0x190)):
            print(f"  PM.{lbl:22s} +{off:#04x} = {game.f32(tr.pm_inst + off)!r}")
    else:
        print("PlayerMovement.Instance not available yet (are you in a run?)")
    if tr.find_health():
        print(f"PlayerHealth            = {tr.ph_addr:#x}")
        print(f"  hp={game.i32(tr.ph_addr + PH_HP)} maxHp={game.i32(tr.ph_addr + PH_MAX_HP)} "
              f"overheal={game.f32(tr.ph_addr + PH_OVERHEAL)} shield={game.f32(tr.ph_addr + 0x20)} "
              f"maxShield={game.f32(tr.ph_addr + 0x24)}")
        orig = game.read(game.ga_base + DAMAGE_RVA, 8)
        print(f"  Damage() bytes @ {game.ga_base + DAMAGE_RVA:#x}: {orig.hex()}")
    else:
        print("PlayerHealth instance not found")
    if tr.find_interact():
        print(f"DetectInteractables     = {tr.di_addr:#x}")
        print(f"  interactableRange (+0x20)={game.f32(tr.di_addr + DI_RANGE)} "
              f"whatIsInteractable (+0x24)={game.u32(tr.di_addr + DI_LAYER_MASK):#x} "
              f"currentInteractable (+0x28)={game.u64(tr.di_addr + DI_CURRENT_INTERACTABLE):#x}")
    else:
        print("DetectInteractables instance not found")
    # pickup radius hook status (read-only)
    getstat = game.ga_base + PICKUP_GETSTAT_RVA
    cave = game.ga_base + PICKUP_CODE_CAVE_RVA
    for rva in PICKUP_GETSTAT_CALL_RVAS:
        site = game.ga_base + rva
        b = game.read(site, 5)
        if b and b[0] == 0xE8:
            rel = struct.unpack("<i", b[1:5])[0]
            tgt = site + 5 + rel
            what = "cave" if tgt == cave else ("GetStat" if tgt == getstat else hex(tgt))
            print(f"pickup call site {rva:#x}: -> {what}")
        else:
            print(f"pickup call site {rva:#x}: unexpected bytes {b.hex() if b else None}")
    cb = game.read(cave, PICKUP_CODE_CAVE_SIZE)
    print(f"pickup cave {PICKUP_CODE_CAVE_RVA:#x}: {cb.hex() if cb else None}")
    # chest filter discovery (read-only)
    K = tr.find_chest_klass()
    if K:
        vt = game.u64(K + CHEST_VTABLE_CANINTERACT_PTR)
        print(f"InteractableChest klass  = {K:#x} vt[+0x1a8]={vt:#x} "
              f"(base CanInteract={game.ga_base + BASEINTERACTABLE_CANINTERACT_RVA:#x}, "
              f"cave={game.ga_base + CHEST_FILTER_CODE_CAVE_RVA:#x})")
    else:
        print("InteractableChest klass not found")


def _run_gui(trainer, pid, game, args):
    """Slider control window (tkinter). Trainer loop runs in a worker thread.
    INSERT toggles the window; if the game restarts, the trainer auto-reattaches."""
    import tkinter as tk
    from tkinter import ttk

    stop_evt = threading.Event()
    holder = {"trainer": trainer, "game": game, "pid": pid, "err": None}

    def worker():
        t0 = time.time()
        while not stop_evt.is_set():
            cur_pid = find_game_pid()
            tr = holder["trainer"]
            if cur_pid != holder["pid"]:
                if not cur_pid:
                    holder["err"] = "game not running — start Megabonk Demo, trainer will attach"
                    time.sleep(1.0)
                    continue
                # game restarted: drop old process and attach to the new one with the same settings
                try:
                    tr.cleanup()
                except Exception:
                    pass
                try:
                    holder["game"].close()
                except Exception:
                    pass
                try:
                    nkey, nprof, nga_path = attach_profile(cur_pid, require_supported=True)
                    load_offsets_for_profile(nkey)
                    ng = Game(cur_pid)
                    ng.profile_key = nkey
                    ng.exe_dir = os.path.dirname(nga_path)
                    nt = Trainer(ng, god_mode=tr.god_mode, speed=tr.speed, hotkeys=tr.hotkeys,
                                 interact=tr.interact, pickup=tr.pickup, skip_chests=tr.skip_chests,
                                 no_upload=tr.no_upload, profile_key=nkey, persist_guard=tr.persist_guard)
                    holder["trainer"] = nt
                    holder["game"] = ng
                    holder["pid"] = cur_pid
                    holder["err"] = None
                    print(f"reattached to new game pid {cur_pid} ({nprof['label']})")
                except Exception as e:
                    holder["err"] = f"attach failed: {e}"
                    time.sleep(1.0)
                continue
            try:
                tr.tick()
            except Exception as e:
                print("tick error:", e)
            try:
                if tr.handle_hotkeys():
                    stop_evt.set()
                    break
            except Exception as e:
                print("hotkey error:", e)
            if args.seconds and time.time() - t0 >= args.seconds:
                stop_evt.set()
                break
            time.sleep(0.02)

    root = tk.Tk()
    root.withdraw()
    # Borderless always-on-top overlay panel (no OS title bar, no taskbar button)
    root.overrideredirect(True)
    root.attributes("-topmost", True)
    root.attributes("-alpha", 0.94)
    bg, fg, accent = "#14151a", "#e8e8e8", "#2f3340"
    root.configure(bg="#6f97c4")  # thin outer border colour
    style = ttk.Style(root)
    try:
        style.theme_use("clam")
    except Exception:
        pass
    style.configure("TFrame", background=bg)
    style.configure("TLabel", background=bg, foreground=fg, font=("Segoe UI", 10))
    style.configure("Title.TLabel", background=bg, foreground="#8fd3ff", font=("Segoe UI", 12, "bold"))
    style.configure("Hint.TLabel", background=bg, foreground="#8a8f9c", font=("Segoe UI", 9))
    style.configure("Val.TLabel", background=bg, foreground="#ffd479", font=("Segoe UI", 10, "bold"))
    style.configure("TCheckbutton", background=bg, foreground=fg, font=("Segoe UI", 10))
    style.map("TCheckbutton", background=[("active", bg)], foreground=[("active", fg)])
    style.configure("Horizontal.TScale", background=bg, troughcolor=accent)
    style.configure("TButton", background=accent, foreground=fg, font=("Segoe UI", 10))

    outer = tk.Frame(root, bg=bg)
    outer.pack(fill="both", expand=True, padx=1, pady=1)
    frm = ttk.Frame(outer, padding=12)
    frm.pack(fill="both", expand=True)

    def T():
        return holder["trainer"]

    # custom draggable header (borderless window)
    hdr = ttk.Frame(frm)
    hdr.pack(fill="x")
    title_lbl = ttk.Label(hdr, text="MEGABONK TRAINER", style="Title.TLabel")
    title_lbl.pack(side="left")
    close_lbl = tk.Label(hdr, text="✕", bg=bg, fg="#ff7b7b", font=("Segoe UI", 11, "bold"), cursor="hand2")
    close_lbl.pack(side="right")
    close_lbl.bind("<Button-1>", lambda e: stop_evt.set())
    hint_lbl = ttk.Label(frm, text="INSERT show/hide  •  drag header to move  •  F10 quit", style="Hint.TLabel")
    hint_lbl.pack(anchor="w", pady=(0, 6))

    drag = {"x": 0, "y": 0}

    def _drag_start(e):
        drag["x"] = e.x_root - root.winfo_x()
        drag["y"] = e.y_root - root.winfo_y()

    def _drag_move(e):
        root.geometry(f"+{e.x_root - drag['x']}+{e.y_root - drag['y']}")

    for wdg in (title_lbl, hint_lbl, hdr, frm, outer):
        wdg.bind("<ButtonPress-1>", _drag_start)
        wdg.bind("<B1-Motion>", _drag_move)

    w, h = 478, 500
    sx = root.winfo_screenwidth()
    root.geometry(f"{w}x{h}+{max(20, sx - w - 28)}+70")

    status_var = tk.StringVar(value="starting...")
    ttk.Label(frm, textvariable=status_var, wraplength=430, justify="left").pack(anchor="w", pady=(2, 8))

    god_var = tk.BooleanVar(value=trainer.god_mode)

    def on_god():
        tr = T()
        tr.god_mode = bool(god_var.get())
        if not tr.god_mode:
            tr.unpatch_damage()

    ttk.Checkbutton(frm, text="God mode / full health  (F1)", variable=god_var, command=on_god).pack(anchor="w")

    speed_lbl = ttk.Label(frm, text="Movement speed", style="Val.TLabel")
    speed_lbl.pack(anchor="w", pady=(12, 0))
    speed_var = tk.DoubleVar(value=trainer.speed)

    def on_speed(v):
        T().speed = max(1.0, float(v))

    ttk.Scale(frm, from_=1.0, to=10.0, orient="horizontal", variable=speed_var, command=on_speed).pack(fill="x")

    interact_lbl = ttk.Label(frm, text="Interaction range", style="Val.TLabel")
    interact_lbl.pack(anchor="w", pady=(12, 0))
    interact_var = tk.DoubleVar(value=trainer.interact)

    def on_interact(v):
        T().interact = max(1.0, float(v))

    ttk.Scale(frm, from_=1.0, to=500.0, orient="horizontal", variable=interact_var, command=on_interact).pack(fill="x")

    pickup_lbl = ttk.Label(frm, text="Pickup radius (XP crystals / gold)", style="Val.TLabel")
    pickup_lbl.pack(anchor="w", pady=(12, 0))
    pickup_var = tk.DoubleVar(value=trainer.pickup)

    def on_pickup(v):
        T().pickup = max(0.0, float(v))

    ttk.Scale(frm, from_=0.0, to=2000.0, orient="horizontal", variable=pickup_var, command=on_pickup).pack(fill="x")

    chest_var = tk.BooleanVar(value=trainer.skip_chests)

    def on_chest():
        T().skip_chests = bool(chest_var.get())

    ttk.Checkbutton(frm, text="Skip unaffordable chests — prefer urns/pots  (F8)",
                    variable=chest_var, command=on_chest).pack(anchor="w", pady=(12, 0))

    upload_var = tk.BooleanVar(value=trainer.no_upload)

    def on_upload():
        want = bool(upload_var.get())
        tr = T()
        ok, msg = tr.set_guard_enabled(want)
        if not ok:
            # Fail-closed: if the guard cannot be installed, keep the box checked and show error.
            holder["err"] = f"SAFETY GUARD FAILED: {msg}"
            upload_var.set(bool(tr.no_upload))
        else:
            holder["err"] = None
            print(f"[menu] safety guard {'ON: ' + msg if tr.no_upload else 'OFF (uploads allowed!)'}")

    ttk.Checkbutton(frm, text="BLOCK leaderboard uploads + mod-detection anti-snitch  (F9)",
                    variable=upload_var, command=on_upload).pack(anchor="w", pady=(12, 0))

    btns = ttk.Frame(frm)
    btns.pack(fill="x", pady=(16, 0))

    def on_rescan():
        tr = T()
        tr.ph_addr = None
        tr.pm_inst = None
        tr.mv_addr = None
        tr.mv_base = None
        tr.mv_written = None
        tr.di_addr = None
        tr.di_base = None
        tr.di_written = None

    def on_quit():
        stop_evt.set()

    ttk.Button(btns, text="Rescan (F5)", command=on_rescan).pack(side="left")
    ttk.Button(btns, text="Quit & Restore", command=on_quit).pack(side="right")

    insert_prev = [False]

    def refresh():
        if stop_evt.is_set():
            try:
                root.destroy()
            except Exception:
                pass
            return
        try:
            # INSERT toggles the menu window (global hotkey)
            down = bool(user32.GetAsyncKeyState(0x2D) & 0x8000)
            if down and not insert_prev[0]:
                if root.state() == "withdrawn":
                    root.deiconify()
                    root.attributes("-topmost", True)
                    root.lift()
                else:
                    root.withdraw()
            insert_prev[0] = down

            tr = T()
            status_var.set(tr.status_line() + (("\n" + holder["err"]) if holder["err"] else ""))
            if abs(speed_var.get() - tr.speed) > 0.001:
                speed_var.set(tr.speed)
            if abs(interact_var.get() - tr.interact) > 0.001:
                interact_var.set(tr.interact)
            if abs(pickup_var.get() - tr.pickup) > 0.001:
                pickup_var.set(tr.pickup)
            if bool(god_var.get()) != bool(tr.god_mode):
                god_var.set(bool(tr.god_mode))
            if bool(chest_var.get()) != bool(tr.skip_chests):
                chest_var.set(bool(tr.skip_chests))
            if bool(upload_var.get()) != bool(tr.no_upload):
                upload_var.set(bool(tr.no_upload))
            speed_lbl.config(text=f"Movement speed:  x{tr.speed:.1f}")
            interact_lbl.config(text=f"Interaction range:  x{tr.interact:.0f}  ({5.0 * tr.interact:.0f} units)")
            pickup_lbl.config(text=f"Pickup radius:  {tr.pickup:.0f}" +
                                   ("  (off)" if tr.pickup <= 0 else "  [patch active]" if tr.pickup_patched else "  [patch pending]"))
        except Exception:
            pass
        root.after(100, refresh)

    th = threading.Thread(target=worker, daemon=True)
    th.start()
    root.deiconify()
    root.after(120, refresh)
    try:
        root.mainloop()
    finally:
        stop_evt.set()
        th.join(timeout=3.0)
        try:
            holder["trainer"].cleanup()
        except Exception:
            pass
        try:
            holder["game"].close()
        except Exception:
            pass
        print("Restored original code/values. Bye.")
    return 0


def main():
    ap = argparse.ArgumentParser(description="Megabonk Demo trainer")
    ap.add_argument("--speed", type=float, default=2.0, help="movement speed multiplier (default 2.0)")
    ap.add_argument("--interact", type=float, default=100.0,
                    help="interaction-range multiplier (default 100 = 5.0 -> 500.0; 1 = off)")
    ap.add_argument("--pickup", type=float, default=500.0,
                    help="pickup magnet radius in world units via DetectPickups hook (default 500; 0 = off)")
    ap.add_argument("--no-health", action="store_true", help="start with god mode off")
    ap.add_argument("--no-skip-chests", action="store_true", help="start with unaffordable-chest filter off")
    ap.add_argument("--no-menu", action="store_true", help="console mode (no slider window)")
    ap.add_argument("--no-hotkeys", action="store_true", help="disable global hotkeys")
    ap.add_argument("--diag", action="store_true", help="print live state and exit")
    ap.add_argument("--seconds", type=float, default=0, help="auto-exit after N seconds (0 = run until Ctrl+C/F10)")
    ap.add_argument("--game", choices=[p["exe"] for p in PROFILES.values()], default=None,
                    help="target executable name (default: any supported build that is running)")
    ap.add_argument("--allow-upload", action="store_true",
                    help="do NOT block leaderboard uploads (default: uploads are BLOCKED while attached)")
    ap.add_argument("--restore-guard", action="store_true",
                    help="restore the upload/anti-snitch patches on trainer exit (default: they stay "
                         "patched for the rest of the game process)")
    args = ap.parse_args()
    no_upload = not args.allow_upload
    persist_guard = not args.restore_guard

    pid = find_game_pid(exe_name=args.game)
    if not pid:
        if args.diag:
            print(f"{args.game or 'Megabonk'} is not running (supported: " +
                  ", ".join(p["exe"] for p in PROFILES.values()) + ").")
            return 1
        print(f"Waiting for {args.game or 'Megabonk (supported build)'} ...")
        while not pid:
            time.sleep(1.0)
            pid = find_game_pid(exe_name=args.game)
    try:
        prof_key, prof, ga_path = attach_profile(pid, require_supported=True)
    except RuntimeError as e:
        print("REFUSING TO ATTACH:")
        print(e)
        return 2
    load_offsets_for_profile(prof_key)
    game = Game(pid)
    game.profile_key = prof_key
    game.exe_dir = os.path.dirname(ga_path)
    print(f"Attached to {prof['label']} (profile {prof_key}) pid={pid}, GameAssembly base={game.ga_base:#x}")

    if args.diag:
        try:
            diag(game)
        finally:
            game.close()
        return 0

    try:
        trainer = Trainer(game, god_mode=not args.no_health, speed=args.speed,
                          hotkeys=not args.no_hotkeys, interact=args.interact, pickup=args.pickup,
                          skip_chests=not args.no_skip_chests, no_upload=no_upload, profile_key=prof_key,
                          persist_guard=persist_guard)
    except RuntimeError as e:
        print("REFUSING TO ATTACH:")
        print(e)
        game.close()
        return 2
    guard_txt = trainer.guard.summary() if trainer.guard is not None else "OFF (--allow-upload)"
    print(f"god mode={'ON' if trainer.god_mode else 'OFF'}  speed=x{trainer.speed:g}  "
          f"interact=x{trainer.interact:g}  pickup={trainer.pickup:g}  "
          f"skip_chests={'ON' if trainer.skip_chests else 'OFF'}")
    print(f"SAFETY GUARD: uploads/anti-snitch = {guard_txt}")
    print("Hotkeys: F1 god | F2 speed+ | F3 speed- | F4 x2 | F5 rescan | F6 interact x100/off | "
          "F7 pickup 500/off | F8 skip unaffordable chests | F9 block uploads/anti-snitch | F10/Ctrl+C quit")

    if not args.no_menu and not args.diag:
        return _run_gui(trainer, pid, game, args)

    t0 = time.time()
    last_status = 0.0
    try:
        while True:
            if find_game_pid() != pid:
                print("Game process exited.")
                break
            trainer.tick()
            if trainer.handle_hotkeys():
                break
            now = time.time()
            if now - last_status >= 2.0:
                print(time.strftime("%H:%M:%S"), trainer.status_line())
                last_status = now
            if args.seconds and now - t0 >= args.seconds:
                break
            time.sleep(0.02)
    except KeyboardInterrupt:
        pass
    finally:
        trainer.cleanup()
        game.close()
        print("Restored original code/values. Bye.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
