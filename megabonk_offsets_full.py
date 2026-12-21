"""Megabonk full v1.0.69 (build 21750826) IL2CPP offsets for megabonk_trainer.py.

Verified against GameAssembly.dll SHA-256
4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e
via the metadata methodPointers map (Assembly-CSharp.dll module struct RVA 0x2737cf0 ->
methodPointers RVA 0x2f1c220, metadata methods 37211..46352) and live runtime inspection.

All RVAs are relative to the GameAssembly.dll image base (0x180000000).
"""

GAME_EXE = "Megabonk.exe"

# Class metadata-usage slots (found by scanning GameAssembly .data for Il2CppClass* with matching name)
SLOT_PLAYER_MOVEMENT = 0x2F6D670
SLOT_PLAYER_MOVEMENT_VALUES = None      # not initialised in the main menu; resolved from movementValues object at runtime
SLOT_PLAYER_HEALTH = 0x2F6D478
SLOT_POTATO = 0x2F6FC78
SLOT_DETECT_INTERACTABLES = 0x2F8CA60

# Il2CppClass layout (64-bit, v29)
KLASS_STATIC_FIELDS = 184               # 0xB8

# PlayerHealth fields
PH_HP = 16                              # 0x10
PH_MAX_HP = 20                          # 0x14
PH_OVERHEAL = 24                        # 0x18

# PlayerHealth::Damage (metadata method 44023)
DAMAGE_RVA = 0x428220
DAMAGE_PATCH = b"\xC3"                  # ret

# PlayerMovement fields
PM_STATIC_INSTANCE = 24                 # 0x18  static PlayerMovement Instance
PM_MOVEMENT_VALUES = 0x1B0              # movementValues (changed from 0x158 in demo)

# PlayerMovementValues fields (verified in CreateMovement/.ctor: moveSpeed +0x10, maxRunSpeed +0x14,
# airDeceleration +0x18, slideForce +0x1c, extraGravity +0x20, swimSpeed +0x24, inited +0x28)
PMV_MOVE_SPEED = 16
PMV_MAX_RUN_SPEED = 20
PMV_SLIDE_FORCE = 28

# Potato (run stats / anti-cheat buckets)
POTATO_FLAGS = 8
POTATO_IS_RUNNING = 108                 # 0x6c

# DetectInteractables fields (interaction range at +0x20, layer mask +0x24, current target +0x28)
DI_CACHED_PTR = 16
DI_RANGE = 32
DI_LAYER_MASK = 36
DI_CURRENT_INTERACTABLE = 40

# Pickup magnet radius hook: DetectPickups::UpdateRadius/OnInventoryInit (0x333880) and
# OnStatUpdated (0x3338d0) call PlayerStats::GetStat(0x1D) at these call sites.
PICKUP_GETSTAT_RVA = 0x42B6A0           # PlayerStats::GetStat
PICKUP_GETSTAT_CALL_RVAS = (0x33389F, 0x3338F3)
PICKUP_CODE_CAVE_RVA = 0x3492E0         # 16-byte 0xCC padding run at a function boundary
PICKUP_CODE_CAVE_SIZE = 16
PICKUP_RADIUS_DEFAULT = 500.0

# InteractableChest vtable CanInteract -> CanAfford swap (skip unaffordable chests)
CHEST_CLASS_NAME = "InteractableChest"
CHEST_CLASS_NAMESPACE = "Assets.Scripts.Inventory__Items__Pickups.Chests"
CHEST_VTABLE_CANINTERACT_PTR = 0x1A8    # vtable slot in InteractableChest class struct
CHEST_VTABLE_CANINTERACT_INFO = 0x1B0
BASEINTERACTABLE_CANINTERACT_RVA = 0x452BD0   # expected slot value: InteractableChest::CanInteract
CHEST_CANAFFORD_RVA = 0x452B00                 # InteractableChest::CanAfford
CHEST_FILTER_CODE_CAVE_RVA = 0x34B4D0   # 16-byte 0xCC padding run
CHEST_FILTER_CODE_CAVE_SIZE = 16

# Leaderboard gates (informational; the safety guard in megabonk_guard.py owns these patches)
UPLOAD_SCORE_RVA = 0x3E2820             # Leaderboards::UploadScore
SLM_UPLOAD_SCORE_RVA = 0x52A060         # SteamLeaderboardsManagerNew::UploadLeaderboardScore
