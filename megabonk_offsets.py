#!/usr/bin/env python3
"""
megabonk_offsets.py -- single source of truth for Megabonk Demo (v0.6.1b) IL2CPP offsets.

All RVAs are relative to the GameAssembly.dll image base (0x180000000):
    live_va = module_base + RVA

Confidence tags used in docs/OFFSETS.md:
    [V] verified by disassembly and/or live process memory
    [I] inferred (metadata declaration order + live values)

Nothing in this module touches a process; import it from trainers/tools.
Docs: docs/REVERSE_ENGINEERING.md (architecture) and docs/OFFSETS.md (full tables).
"""

# ---------------------------------------------------------------------------
# Target
# ---------------------------------------------------------------------------
GAME_EXE = "Megabonk Demo.exe"
GAME_MODULE = "gameassembly.dll"
IMAGE_BASE = 0x180000000

GAMEASSEMBLY_SHA256 = "64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d"
GLOBAL_METADATA_SHA256 = "fddfe09123a99afaffa7386c02808151f9c03e69976f16b169e6a7d66ce99924"

# ---------------------------------------------------------------------------
# Generic IL2CPP runtime layout (Unity 6 / metadata v29, x64)
# ---------------------------------------------------------------------------
# Il2CppObject header: +0x00 klass*, +0x08 monitor*
IL2CPP_OBJECT_KLASS = 0x00
IL2CPP_OBJECT_MONITOR = 0x08

# Il2CppClass
IL2CPP_CLASS_NAME_PTR = 0x10        # const char* name (read pointer, then C string)
IL2CPP_CLASS_NAMESPACE_PTR = 0x18   # const char* namespace
IL2CPP_CLASS_STATIC_FIELDS = 0xB8   # void* static_fields block
IL2CPP_CLASS_CCTOR_FLAG = 0xE4      # uint32 class-init / cctor state
KLASS_STATIC_FIELDS = IL2CPP_CLASS_STATIC_FIELDS  # alias used by older tools

# Il2CppArray<T> (SZArray)
IL2CPP_ARRAY_LENGTH = 0x18          # int32 length
IL2CPP_ARRAY_DATA = 0x20            # first element

# Il2CppFieldInfo
IL2CPP_FIELDINFO_NAME = 0x00        # const char*
IL2CPP_FIELDINFO_TYPE = 0x08        # const Il2CppType*
IL2CPP_FIELDINFO_PARENT = 0x10      # Il2CppClass*
IL2CPP_FIELDINFO_OFFSET = 0x18      # int32 field offset
IL2CPP_FIELDINFO_TOKEN = 0x1C       # uint32 metadata token

# Metadata-usage slot encoding (lazy resolver at GameAssembly RVA 0x1C8050):
#   slot >> 29 gives usage kind (1-based): 1=type/class (0x2000xxxx) ...
#   index = (slot >> 1) & 0x0FFFFFFF
#   string-literal cache slots hold 0xA0000000 | (literalIndex << 1)
def decode_usage_index(raw_slot):
    """Return (kind_raw, index) for an unresolved metadata-usage slot value."""
    return (raw_slot >> 29) & 0x7, (raw_slot >> 1) & 0x0FFFFFFF

# ---------------------------------------------------------------------------
# Lazy class slots in GameAssembly.dll .data (RVA of slot holding Il2CppClass*)
# ---------------------------------------------------------------------------
SLOT_MY_TIME = 0x2142878                    # MyTime
SLOT_MY_PLAYER = 0x21426B8                  # MyPlayer
SLOT_UNITY_OBJECT = 0x21448D8               # UnityEngine.Object
SLOT_LEADERBOARDS = 0x213A830               # Leaderboards
SLOT_MAP_CONTROLLER = 0x213D460             # MapController
SLOT_PLAYER_HEALTH = 0x2147E98              # PlayerHealth
SLOT_PLAYER_MOVEMENT = 0x2147F78            # PlayerMovement
SLOT_PLAYER_MOVEMENT_VALUES = 0x2147FE8     # PlayerMovementValues
SLOT_POTATO = 0x2149558                     # Potato
SLOT_RUN_STATS = 0x214ED68                  # RunStats
SLOT_SAVE_MANAGER = 0x21504D0               # SaveManager
SLOT_STEAM_LEADERBOARDS_MANAGER = 0x2157110 # SteamLeaderboardsManager
SLOT_ENEMY = 0x2170D48                      # Enemy
SLOT_ENEMY_MANAGER = 0x2170EA8              # EnemyManager
SLOT_GAME_MANAGER = 0x2175DB8               # GameManager
SLOT_DETECT_INTERACTABLES = 0x216DDC0       # DetectInteractables

# Field-handle usage slot (lazy FieldInfo* of <PrivateImplementationDetails> static array)
SLOT_SECRET_KEY_FIELD_HANDLE = 0x21634A0

# name -> (slot RVA, expected Il2CppClass name)
CLASS_SLOTS = {
    "MyTime": (SLOT_MY_TIME, "MyTime"),
    "MyPlayer": (SLOT_MY_PLAYER, "MyPlayer"),
    "UnityEngine.Object": (SLOT_UNITY_OBJECT, "Object"),
    "Leaderboards": (SLOT_LEADERBOARDS, "Leaderboards"),
    "MapController": (SLOT_MAP_CONTROLLER, "MapController"),
    "PlayerHealth": (SLOT_PLAYER_HEALTH, "PlayerHealth"),
    "PlayerMovement": (SLOT_PLAYER_MOVEMENT, "PlayerMovement"),
    "PlayerMovementValues": (SLOT_PLAYER_MOVEMENT_VALUES, "PlayerMovementValues"),
    "Potato": (SLOT_POTATO, "Potato"),
    "RunStats": (SLOT_RUN_STATS, "RunStats"),
    "SaveManager": (SLOT_SAVE_MANAGER, "SaveManager"),
    "SteamLeaderboardsManager": (SLOT_STEAM_LEADERBOARDS_MANAGER, "SteamLeaderboardsManager"),
    "Enemy": (SLOT_ENEMY, "Enemy"),
    "EnemyManager": (SLOT_ENEMY_MANAGER, "EnemyManager"),
    "GameManager": (SLOT_GAME_MANAGER, "GameManager"),
    "DetectInteractables": (SLOT_DETECT_INTERACTABLES, "DetectInteractables"),
}

# ---------------------------------------------------------------------------
# DetectInteractables (MonoBehaviour, class slot SLOT_DETECT_INTERACTABLES)
# ---------------------------------------------------------------------------
DI_STATIC_A_INTERACTED = 0x00       # static_fields[0]: static Action<BaseInteractable,bool> delegate
DI_CACHED_PTR = 0x10                # UnityEngine.Object.m_CachedPtr (native object*; 0 after Destroy)
DI_RANGE = 0x20                     # float interactableRange (live default 5.0)
DI_LAYER_MASK = 0x24                # LayerMask whatIsInteractable (live 0x1200 = layers 9 + 12)
DI_CURRENT_INTERACTABLE = 0x28      # BaseInteractable* currentInteractable (null when none)
DI_T_INTERACT = 0x30                # TMPro.TextMeshProUGUI* t_interact
DI_UI_PARENT = 0x38                 # Transform* uiParent
DI_GLYPH_CONTAINER = 0x40           # GlyphContainer* glyphContainer
DI_ANIMATION_TIME = 0x48            # float animationTime (live 0.3)
DI_ANIMATE_OVER_TIME = 0x4C         # float animateOverTime (live 0.3)
DI_FROM_SCALE = 0x50                # Vector3 fromScale (live 1,1,1)
DI_TO_SCALE = 0x5C                  # Vector3 toScale [I]

# BaseInteractable base-class fields (object header 0x10; inherits Component/Object)
BI_OUTLINE = 0x20                   # Outline* outline [I]
BI_DETECT_INTERACTABLES = 0x28      # DetectInteractables* detectInteractables [I]
BI_TEXT_OFFSET = 0x30               # Vector3 textOffset [I]
BI_TEXT_OFFSET_CALCULATED = 0x3C    # Vector3 textOffsetCalculated [I]
BI_SHOW_OUTLINE = 0x48              # bool showOutline [I]

# ---------------------------------------------------------------------------
# DetectPickups (MonoBehaviour, pickup magnet sphere; class name slot not needed)
# ---------------------------------------------------------------------------
# Object field: +0x20 = UnityEngine.SphereCollider* collider (verified in Start/OnStatUpdated)
DP_COLLIDER = 0x20                  # SphereCollider* collider
DP_PICKUP_STAT = 0x1D               # PlayerStats.GetStat(0x1D) = pickup radius stat [V]
# SphereCollider native binding:
#   SphereCollider::set_radius (managed, RVA 0x17C5B60) tail-jumps to the
#   resolved icall set_radius_Injected(nativePtr, float).
SPHERECOLLIDER_SET_RADIUS_RVA = 0x17C5B60
SPHERECOLLIDER_SET_RADIUS_INJECTED_RVA = 0x17C5B10
# Three DetectPickups call sites call PlayerStats::GetStat(0x1D) and pass xmm0 to set_radius:
#   Start (0x2ED446), OnStatUpdated (0x2ED2A3), UpdateRadius/OnInventoryInit (0x2ED24F)
# Each is a 5-byte rel32 CALL (E8) to PlayerStats::GetStat @ 0x34C0C0.
PICKUP_GETSTAT_RVA = 0x34C0C0
PICKUP_GETSTAT_CALL_RVAS = (0x2ED24F, 0x2ED2A3, 0x2ED446)
# 16-byte 0xCC padding cave inside .il2cpp (preceded by `ret`, followed by next function):
#   rva 0x1A85830, original bytes CC*16. Shellcode written by trainer:
#   B8 <float bits> 66 0F 6E C0 C3  => mov eax, bits; movd xmm0, eax; ret
PICKUP_CODE_CAVE_RVA = 0x1A85830
PICKUP_CODE_CAVE_SIZE = 16
PICKUP_STAT_SCALE = 100.0           # UploadScore eStat scale (same stat 0x1D -> details[52])
PICKUP_RADIUS_DEFAULT = 500.0

# ---------------------------------------------------------------------------
# Chest filter: InteractableChest virtual CanInteract -> CanAfford
# ---------------------------------------------------------------------------
# DetectInteractables::FixedUpdate (0x35E6D0) accepts a candidate only if the
# virtual call `[klass+0x1A8](this)` (CanInteract) returns true. InteractableChest
# does not override CanInteract (inherits BaseInteractable::CanInteract = true),
# so unaffordable chests block pots/urns. Patch the chest class vtable slot
# (klass+0x1A8 method pointer) to a cave that tail-jumps to CanAfford().
CHEST_CLASS_NAME = "InteractableChest"
CHEST_CLASS_NAMESPACE = "Assets.Scripts.Inventory__Items__Pickups.Chests"
CHEST_VTABLE_CANINTERACT_PTR = 0x1A8   # [Il2CppClass + 0x1A8]
CHEST_VTABLE_CANINTERACT_INFO = 0x1B0  # [Il2CppClass + 0x1B0]
BASEINTERACTABLE_CANINTERACT_RVA = 0x281A50
CHEST_CANAFFORD_RVA = 0x3608F0
CHEST_INTERACT_RVA = 0x360B50
CHEST_GETPRICE_RVA = 0x360AF0
CHEST_FILTER_CODE_CAVE_RVA = 0x1A8CEE0  # 16-byte 0xCC padding cave (after `ret`)
CHEST_FILTER_CODE_CAVE_SIZE = 16

# ---------------------------------------------------------------------------
# Auto-freebies (pots / bananarang / magnet shrine / all-pickup magnet)
# ---------------------------------------------------------------------------
# Class name -> runtime Il2CppClass* via exported il2cpp_domain_get /
# il2cpp_domain_assembly_open("Assembly-CSharp.dll") / il2cpp_assembly_get_image /
# il2cpp_class_from_name(image, ns, name). Verified live (probe4): instant, no heap scan.
# Overlay vtable slots in Il2CppClass: +0x178 Interact method ptr, +0x180 MethodInfo*,
# +0x188 GetInteractString, +0x190 MI, +0x198 GetColor, +0x1A0 MI, +0x1A8 CanInteract,
# +0x1B0 MI (inline VirtualInvokeData table starts around +0xF0; verified live).
AUTO_FREEBIE_CLASSES = {
    # (namespace, class name, expected Interact vtable method RVA)
    "InteractablePot": ("Assets.Scripts.Inventory__Items__Pickups.Interactables", "InteractablePot", 0x361490),
    "InteractableBananarang": ("", "InteractableBananarang", 0x28A3E0),
    "InteractableShrineMagnet": ("", "InteractableShrineMagnet", 0x28C5B0),
}
# Free (no-menu) interactables only. Do NOT auto-interact:
#   InteractableChest (gold + encounter window), AltarGreed/ShrineBalance/ShrineMoai/ShadyGuy
#   (EncounterWindows::AddEncounter UI), ShrineChallenge (starts challenge), Portal (PortalDemoUi),
#   BossSpawner (boss fight). InteractablePot/Bananarang/ShrineMagnet just act + destroy self.
PHYSICS_OVERLAP_SPHERE_RVA = 0x17BF9B0          # Physics.OverlapSphere(Vector3 const&, float radius, int mask, int query)
GET_COMPONENT_BASEINTERACTABLE_RVA = 0x4D3DD0    # GameObject.GetComponent<BaseInteractable>() generic body (rcx=go, rdx=MethodInfo*)
GET_COMPONENT_MI_SLOT_RVA = 0x2143510            # metadata usage slot -> MethodInfo* (lazy init via il2cpp_codegen_initialize_method)
IL2CPP_INIT_METHOD_RVA = 0x1BAA40                # il2cpp_codegen_initialize_method(usage_slot*)
COMPONENT_GET_TRANSFORM_RVA = 0x1757580
COMPONENT_GET_GAMEOBJECT_RVA = 0x1757400
TRANSFORM_GET_POSITION_RVA = 0x176EFF0           # sret: rcx=&Vector3 out, rdx=Transform*, r8=0
# Pickup::OnTriggerStay at 0x2911f3..0x291248: powerups (ignoreMagnetMultiplier=1) require
# dist^2 <= 16.0f (4 units) before StartFollowingPlayer; short jb at 0x291248 (72 18 -> 90 90)
# removes the gate so everything inside the giant DetectPickups sphere magnetizes to the player.
PICKUP_OTSTAY_JB_RVA = 0x291248
PICKUP_OTSTAY_JB_TARGET_RVA = 0x291262
# Overlay-only hooks
DI_UPDATE_RVA = 0x35F240                         # DetectInteractables::Update (main-thread hook)
DI_VTABLE_INTERACT_PTR = 0x178
DI_VTABLE_INTERACT_INFO = 0x180
TIME_SET_TIMESCALE_RVA = 0x176B130               # managed wrapper; native icall via il2cpp_resolve_icall
# Time.timeScale getter/setter are not managed methods in metadata; resolve native icalls:
#   il2cpp_resolve_icall("UnityEngine.Time::get_timeScale") / ("...set_timeScale")
# (resolve_icall matches the prefix before '(' and returns the same ptr for any signature suffix).
# ---------------------------------------------------------------------------
# Chests / encounters / UI auto-pick / enemy damage multiplier (verified 02:04, 19.12.2026)
# ---------------------------------------------------------------------------
# InteractableChest: chestType +0x50 (EChest Normal=0, Corrupt=1, Free=2), opening +0x60.
# Flow: Interact -> CanAfford -> opening=1 -> ChestTypeToEncounter(0->3,1->5,2->4) ->
#   UiManager.Instance[static+0]+0x30 (EncounterWindows*).AddEncounter(type) ->
#   EncounterWindows +0x48 queue / +0x40 active window; PopReward opens chestWindow +0x30.
# ChestWindowUi.OpenButton: PlayerStats.GetStat(0x1E) -> ItemUtility.GetRandomChestItem(chestType,luck);
#   TakeButton: MyPlayer.Instance(+8)->PlayerInventory(+0x78)->ItemInventory(+0x20)
#   .AddItem(itemData+0x20 EItem); OnChestWindowClose: deduct gold/increase counter/destroy chest.
CHEST_TYPE_FIELD = 0x50
CHEST_OPENING_FIELD = 0x60
CHEST_CANAFFORD_RVA = 0x3608F0
CHEST_ON_WINDOW_CLOSE_RVA = 0x360D20
GET_RANDOM_CHEST_ITEM_RVA = 0x36A9F0     # static: ecx=chestType, xmm1=luck, r8=0 -> ItemData*
ITEM_INVENTORY_ADD_ITEM_RVA = 0x367960   # instance: rcx=ItemInventory, edx=itemId, r8=0
ITEM_DATA_ID_FIELD = 0x20
MYPLAYER_STATIC_INSTANCE = 0x8
MYPLAYER_PLAYER_INVENTORY = 0x78
PLAYERINVENTORY_ITEM_INVENTORY_FIELD = 0x20
REWARD_STAT_LUCK = 0x1E                  # PlayerStats.GetStat(0x1E) used by ChestWindowUi.OpenButton
# EncounterWindows (reachable via UiManager class slot 0x21627C0 -> static[0] Instance -> +0x30):
UIMANAGER_CLASS_SLOT = 0x21627C0
UIMANAGER_ENCOUNTER_WINDOWS_FIELD = 0x30
EW_LEVELUP_FIELD = 0x20                  # LevelupScreen* (Encounter 0 Levelup, 6 Moai, 7 ShadyGuy)
EW_GENERIC_FIELD = 0x28                  # EncounterUi* (RandomStats/GreedAltar/BalanceShrine/...)
EW_CHEST_FIELD = 0x30                    # ChestWindowUi* (ChestNormal 3, ChestFree 4, ChestEvil 5)
EW_ACTIVE_FIELD = 0x40                   # BaseEncounterWindow* currently open (0 when none)
EW_QUEUE_FIELD = 0x48                    # Queue<EEncounter>
EW_INPROGRESS_FIELD = 0x50               # byte encounterInProgress, +0x51 closedEncounterThisFrame
ADD_ENCOUNTER_RVA = 0x322CF0             # EncounterWindows::AddEncounter(self, EEncounter edx, r8=0)
ENCOUNTER_WINDOWS_REWARD_FINISHED_RVA = 0x323C20  # RewardFinished(self) closes active window/unpauses
ENCOUNTER_UI_CHOOSE_OFFER_RVA = 0x2BB1B0 # EncounterUi::ChooseOffer(self, index edx, r8=0)
ENCOUNTERUI_OFFERS_FIELD = 0x58          # EncounterOffer[]* array (len +0x18, data +0x20)
ENCOUNTER_OFFER_CAN_ACCEPT_RVA = 0x322940 # EncounterOffer::CanAccept(self, out string reason rdx)
UPGRADE_BUTTON_SELECT_RVA = 0x2CB5D0     # UpgradeButton::SelectUpgrade(self, rdx=0)
LEVELUP_UPGRADEPICKER_FIELD = 0x48       # LevelupScreen.upgradePicker
LEVELUP_ENCOUNTER_TYPE_FIELD = 0x98      # LevelupScreen.encounterType (0 Levelup,6 Moai,7 ShadyGuy)
UPGRADEPICKER_BUTTONS_FIELD = 0x20       # UpgradePicker.buttons UpgradeButton[]* (len +0x18, data +0x20)
UPGRADEPICKER_LEVELUPSCREEN_FIELD = 0x28
UPGRADEPICKER_ENCOUNTER_TYPE_FIELD = 0x40
GAMEOBJECT_GET_ACTIVE_SELF_RVA = 0x175BFE0
TRY_INTERACT_RVA = 0x35F0C0              # DetectInteractables::TryInteract (E)
# Enemy::Damage (RVA 0x306520): rcx=enemy, rdx=DamageContainer*, r8=0. Reads damage float at
# container+0x1C; hp float at enemy+0x84, last hp dup at +0xB8. No invulnerability timer:
# takes every hit while hp>0 and [enemy+0xA8]!=1. Enemy white flash = MakeWhite (white material)
# + ResetMaterial Invoke; purely visual (no damage immunity).
ENEMY_DAMAGE_RVA = 0x306520
ENEMY_HP_FIELD = 0x84
ENEMY_WHITE_TIME_FIELD = 0xF0
DAMAGE_CONTAINER_DAMAGE_FIELD = 0x1C
# Overlay hooks installed: Present, ResizeBuffers, DI Update 0x35F240, TryInteract 0x35F0C0,
# AddEncounter 0x322CF0, Enemy::Damage 0x306520.
# Auto-pick timers: EncounterUi offers random CanAccept after 5 s; LevelupScreen UpgradeButton
# random activeSelf after 10 s (after 3 failed attempts RewardFinished).
# Chest preference rank: Corrupt(1)=3 > Normal(0)=2 > Free(2)=1; tie-break nearest.
# Moai upgrade obelisk + upload hook + leaderboard dump (03:10, 19.12.2026)
MOAI_CLASS_NAME = "InteractableShrineMoai"       # namespace ""
MOAI_INTERACT_RVA = 0x28C6D0                     # vtable [+0x178]; opens EncounterWindows encounter 6 (LevelupScreen Moai upgrades)
MOAI_SCAN_RADIUS = 5000.0                         # ~whole-map OverlapSphere radius used by overlay auto_moai_scan
UPLOAD_SCORE_RVA = 0x324A90                       # Leaderboards::UploadScore(int score ecx); overlay hook zeroes Potato.flags before details build
SLM_UPLOAD_SCORE_RVA = 0x335A50                   # SteamLeaderboardsManager::UploadLeaderboardScore(name, score, details, mode) - second upload gate (both boards go through it)
UPLOAD_GATE_RVAS = (UPLOAD_SCORE_RVA, SLM_UPLOAD_SCORE_RVA)   # no-upload kill-switch targets (patched to `ret`)
LEADERBOARD_RATE_SLOT = 0x21481A8                 # class slot; static_fields+0 = float rate (live 10.0) for XP bound
# Secret key reconstruction (for verification scripts):
SECRET_RAW = bytes.fromhex("925320c3baee2e51a5a330e569a2e40f")
# key = bytes(b ^ 0x55 for b in SECRET_RAW).decode("utf-8", "replace").encode("utf-8")
# hash ints = little-endian int32[8] of sha256(str(score).encode("utf-8") + key)
# Leaderboard dump layout: SLM class slot 0x2157110 -> static_fields+0xB8 -> +0x28 Dictionary;
# dict +0x18 entries array (+0x20 count), entry stride 0x18 (key +8, value +0x10);
# LeaderboardContainer +0x20 global_entries List (+0x10 array, +0x18 size), +0x28 local_entry;
# LeaderboardEntry +0x10 steamID u64, +0x18 rank int, +0x1C score int, +0x20 detailsCnt int, +0x30 details int[].
# Live 03:10: kills_any_0_6_0 250 entries, 28 visible, highest hidden rank1 score 2147483136 (INT_MAX-511,
# d9 2147483189, flags 44), highest visible rank109 score 554708; local rank6973 score13237 flags16.
POT_BROKEN_OFFSET = 0x70                         # InteractablePot.broken runtime offset (from Interact disasm; fields inferred)
E_PICKUP_XP = 0
E_PICKUP_GOLD = 1
E_PICKUP_HEALTH = 2                              # Pickup.Set: ePickup 0/1 ignoreMagnetMultiplier=0, others =1

# ---------------------------------------------------------------------------
# PlayerMovement (class slot SLOT_PLAYER_MOVEMENT)
# ---------------------------------------------------------------------------
PM_STATIC_INSTANCE = 0x18          # static_fields+0x18 : PlayerMovement* Instance
PM_RIGIDBODY = 0x48                # Rigidbody* used by MovementTick (Component::get_transform)
PM_CURRENT_MOVE_SPEED = 0x50       # float currentMoveSpeed  = GetMoveSpeed()*speedFactor
PM_CURRENT_MAX_SPEED = 0x54        # float currentMaxSpeed  = GetMaxSpeed() (x0.5 when crouching)
PM_SPEED_FACTOR = 0x70             # float slow/charge factor multiplying currentMoveSpeed (~1.0)
PM_MOVEMENT_VALUES = 0x158         # PlayerMovementValues* movementValues (created in Initialize)
PM_CROUCH_STATE = 0xE8             # int crouch state (0 none, 1 crouching...)
PM_CURRENT_CHARACTER_ARG = 0x190   # int passed to GetMoveSpeed (edx) in MovementTick

# ---------------------------------------------------------------------------
# PlayerMovementValues (class slot SLOT_PLAYER_MOVEMENT_VALUES)
# ---------------------------------------------------------------------------
PMV_MOVE_SPEED = 0x10              # float <moveSpeed> backing field (default mass*2600)
PMV_MAX_RUN_SPEED = 0x14           # float <maxRunSpeed> backing field (default 9.0)
PMV_AIR_DECELERATION = 0x18        # float <airDeceleration> backing field (default 0.006)
PMV_SLIDE_FORCE = 0x1C             # float <slideForce> backing field (default mass*200)
PMV_EXTRA_GRAVITY = 0x20           # float <extraGravity> backing field (default mass*2600)
PMV_SWIM_SPEED = 0x24              # float <swimSpeed> backing field (default 50)
PMV_INITED = 0x28                  # bool inited
PMV_CURRENT_CHARACTER = 0x2C       # int ECharacter currentCharacter
PMV_COUNTER_MOVEMENT = 0x30        # float counterMovement (1.4 default / 0.42 for char 1)

# ---------------------------------------------------------------------------
# PlayerHealth (class slot SLOT_PLAYER_HEALTH)
# ---------------------------------------------------------------------------
PH_HP = 0x10                       # int hp
PH_MAX_HP = 0x14                   # int maxHp
PH_OVERHEAL = 0x18                 # float overheal
PH_MAX_OVERHEAL = 0x1C             # float maxOverheal
PH_SHIELD = 0x20                   # float shield
PH_MAX_SHIELD = 0x24               # float maxShield
PH_BASE_HP = 0x28                  # float baseHp (live 100.0) [I]
PH_BASE_SHIELD = 0x2C              # float baseShield (live 25.0) [I]
PH_MIN_FALL_DAMAGE_SPEED = 0x30    # float (live 30.0) [I]
PH_MAX_FALL_DAMAGE_SPEED = 0x34    # float (live 140.0) [I]
PH_SHIELD_RECHARGE_AT_TIME = 0x38  # float shieldRechargeAtTime = Time.time + cooldown [V: Damage]
PH_SHIELD_REGEN_COOLDOWN_TIME = 0x3C  # float shieldRegenCooldownTime (live 6.0) [V: Damage]
PH_NUM_LIFESTEAL_HITS = 0x40       # int numLifestealHits [I]
PH_LEFT_OVER_HEAL = 0x44           # float leftOverHeal fractional accumulator [V: Heal]
PH_OVERHEAL_REMOVAL_FRAC = 0x48    # float overhealRemovalFractionPerSecond (live 0.025) [I]
PH_SHIELD_HEALING_PER_TICK = 0x4C  # float shieldHealingPerTick (live 25.0) [I]
PH_SHIELD_HEALING_VALUE = 0x50     # float shieldHealingValue [I]
PH_HEALING_VALUE = 0x54            # float healingValue [I]
PH_HEALING_TIME = 0x58             # float healingTime (live 5.04) [I]
PH_HEAL_INTERVAL = 0x5C            # float healInterval (live 6.0) [I]
PH_HEAL_PER_INTERVAL = 0x60        # float healPerInterval (live 1.0) [I]
PH_HEALING_PER_MINUTE = 0x64       # float healingPerMinute (live 10.0) [I]
PH_DAMAGE_COOLDOWN = 0x68          # float damageCooldown, compared with 0.1f [V: Damage/CanTakeDamage]

# PlayerHealth static_fields block (start = *(Il2CppClass + 0x94?) *)
PH_STATIC_MAX_MAX_HP = 0x00        # int maxMaxHp = 10000 [V]
# static event delegates (Action/Action`1/Action`3) observed live at +0x08..+0x58:
PH_STATIC_A_TAKE_DAMAGE = 0x08         # Action<PlayerHealth,DamageContainer,bool> [I]
PH_STATIC_A_HEAL = 0x10                # Action<PlayerHealth,float,bool> [I]
PH_STATIC_A_MAX_VALUES_CHANGED = 0x18  # Action<PlayerHealth> [V: UpdateMaxValues]
PH_STATIC_A_OVERHEAL_UPDATE = 0x20     # Action<PlayerHealth> [I]
PH_STATIC_A_COOLDOWN_OVER = 0x28       # Action [I]
PH_STATIC_A_DIED = 0x30                # Action [V: Damage hp<=0 path]
PH_STATIC_A_EVADED = 0x38              # Action<Enemy> [I]
PH_STATIC_A_STOPPED_DAMAGE = 0x48      # Action [I]
PH_STATIC_A_DAMAGE_PLAYER_CALLED = 0x50  # Action [V: Damage entry]
PH_STATIC_A_LIFESTEAL_HEALING = 0x58   # Action<int> [I]

# ---------------------------------------------------------------------------
# Potato (class slot SLOT_POTATO) -- STATIC class, all state in static_fields
# ---------------------------------------------------------------------------
POTATO_LAST_COLLISION_TIME = 0x00          # float lastCollisionTime
POTATO_NO_COLLISION_TIME_THRESHOLD = 0x04  # float noCollisionTimeThreshold (60.0)
POTATO_FLAGS = 0x08                        # int EPotatoFlags flags
POTATO_TOTAL_DAMAGE_DONE = 0x0C            # float totalDamageDone
POTATO_DMG_MIN1 = 0x10                     # float
POTATO_DMG_MIN2 = 0x14                     # float
POTATO_DMG_MIN5 = 0x18                     # float
POTATO_DMG_MIN10 = 0x1C                    # float
POTATO_DMG_MIN1_MAX = 0x20                 # float 50000
POTATO_DMG_MIN2_MAX = 0x24                 # float 250000
POTATO_DMG_MIN5_MAX = 0x28                 # float 5000000
POTATO_DMG_MIN10_MAX = 0x2C                # float (live 0)
POTATO_KILLS_MINUTE1 = 0x30                # int
POTATO_KILLS_MINUTE2 = 0x34                # int
POTATO_KILLS_MINUTE5 = 0x38                # int
POTATO_KILLS_MINUTE10 = 0x3C               # int
POTATO_MAX_KILLS_MINUTE1 = 0x40            # int 500
POTATO_MAX_KILLS_MINUTE2 = 0x44            # int 2000
POTATO_MAX_KILLS_MINUTE5 = 0x48            # int 10000
POTATO_MAX_KILLS_MINUTE10 = 0x4C           # int 50000
POTATO_ENEMY_COLLISION_CALLS = 0x50        # int
POTATO_PLAYER_DAMAGE_CALLS = 0x54          # int
POTATO_DAMAGE_BLOCKS_COUNT = 0x58          # int
POTATO_DAMAGE_TAKEN_COUNT = 0x5C           # int
POTATO_TOTAL_DAMAGE_TAKEN = 0x60           # int
POTATO_LAST_KILL_COUNT = 0x64              # int
POTATO_LAST_GOLD_COUNT = 0x68              # int
POTATO_IS_RUNNING = 0x6C                   # bool
POTATO_NEXT_CHECK_TIME = 0x70              # float

try:
    from enum import IntEnum

    class EPotatoFlags(IntEnum):
        NONE = 0
        COLLISION = 1
        KILLS = 2
        GOLD = 4
        HP = 8
        DAMAGE = 0x10
        KILLS_PER_MINUTE = 0x20
        HP_TAMPER = 0x40
except Exception:  # pragma: no cover
    pass

# ---------------------------------------------------------------------------
# SteamLeaderboardsManager (class slot SLOT_STEAM_LEADERBOARDS_MANAGER) static fields
# ---------------------------------------------------------------------------
SLM_LEADERBOARD_VERSION = 0x00             # string "0_6_0"
SLM_LEADERBOARD_VERSION_DISPLAY = 0x08     # string "v0.6"
SLM_LB_NAME_KILLS_ANY_FRIENDS = 0x10       # string "kills_any_friends"
SLM_LB_NAME_KILLS_ANY = 0x18               # string "kills_any_0_6_0"
SLM_LEADERBOARD_NAMES = 0x20               # string[]
SLM_LEADERBOARDS = 0x28                    # Dictionary<string, LeaderboardContainer>
SLM_A_LEADERBOARD_SCORE_DOWNLOADED = 0x30  # Action<string>
SLM_A_LEADERBOARD_SCORE_DOWNLOADED_LOCAL = 0x38  # Action<string>
SLM_LEADERBOARD_FIND_RESULTS = 0x40        # Dictionary<string, CallResult<LeaderboardFindResult_t>>
SLM_LEADERBOARD_SCORES_DOWNLOADED_RESULTS = 0x48
SLM_LEADERBOARD_SCORES_DOWNLOADED_LOCAL_RESULTS = 0x50
SLM_LEADERBOARD_SCORE_UPLOAD_RESULTS = 0x58
SLM_A_LEADERBOARD_SCORE_UPLOADED = 0x60    # Action<string> (last field; [I] offset)

LB_NAME_KILLS_ANY = "kills_any_0_6_0"
LB_NAME_KILLS_ANY_FRIENDS = "kills_any_friends"
LB_LEADERBOARD_VERSION = "0_6_0"

# LeaderboardContainer (object fields)
LBC_NUM_ENTRIES = 0x10
LBC_HANDLE = 0x18
LBC_GLOBAL_ENTRIES = 0x20          # List<LeaderboardEntry>
LBC_LOCAL_ENTRY = 0x28             # LeaderboardEntry

# LeaderboardEntry (object layout: LeaderboardEntry_t inline at +0x10, details int[] ref at +0x30)
LBE_STEAM_ID = 0x10                # CSteamID m_steamIDUser (uint64)
LBE_GLOBAL_RANK = 0x18             # int
LBE_SCORE = 0x1C                   # int m_nScore
LBE_DETAILS_COUNT = 0x20           # int m_cDetails
LBE_UGC_HANDLE = 0x28              # UGCHandle_t m_hUGC
LBE_DETAILS = 0x30                 # int[] details

# Leaderboards static fields (class slot SLOT_LEADERBOARDS)
LB_STATIC_NUM_MAX_DETAILS = 0x00   # int numMaxDeatils = 64

# ---------------------------------------------------------------------------
# Other classes referenced by leaderboard/validation code (verified fields)
# ---------------------------------------------------------------------------
# MyTime static fields
MYTIME_TIME = 0x04                 # float Time.time (scale: seconds)
MYTIME_RUN_ELAPSED = 0x20          # float seconds played in current run (details[2])

# MapController static fields
MC_STATIC_STAGE_DATA = 0x18        # StageData*
MC_STATIC_MAP_DATA = 0x10          # MapData* (field +0x28 = int used as details[0])
MAPDATA_FIELD_28 = 0x28            # int details[0] (map/dungeon id)

# MyPlayer
MYPLAYER_STATIC_INSTANCE = 0x08    # static_fields+0x08 -> MyPlayer* Instance
MYPLAYER_FIELD_40 = 0x40           # int details[1]
MYPLAYER_PLAYER_INVENTORY = 0x78   # PlayerInventory*
PLAYER_INVENTORY_CHARACTER_LEVEL = None  # via PlayerInventory::GetCharacterLevel() [V]

# RunStats (class slot SLOT_RUN_STATS) static fields
RUNSTATS_GAMES = 0x00              # Dictionary<x,y>
RUNSTATS_STATS = 0x08              # Dictionary<x,y>
RUNSTATS_LIST = 0x10
RUNSTATS_PLAYER = 0x48             # MyPlayer* (observed non-null)
# RUNSTATS static delegates live at +0x18, +0x20, +0x28, +0x30, +0x40, +0x50, +0x58
RUNSTATS_DELEGATE_SLOTS = (0x18, 0x20, 0x28, 0x30, 0x40, 0x50, 0x58)

# Enemy (class slot SLOT_ENEMY) static fields
ENEMY_STATIC_KILL_COUNTER = 0x00   # int live enemy/kill counter (details[9])

# EnemyManager (class slot SLOT_ENEMY_MANAGER 0x2170EA8) -- hostile entity cap
# static_fields: +0x0 maxNumEnemiesPooled (700), +0x4 maxNumEnemies (700; cctor 0x33FA62),
# +0x8 Instance. instance+0x48 numEnemies (GetNumEnemies 0x33EFF0 reads [rcx+0x48]).
# HasMaxEnemies (0x33F000): numEnemies >= maxNumEnemies; CanSpawnEnemy (0x33EAB0): numEnemies < maxNumEnemies.
# BaseSummoner::Tick (0x35B570) / AddCredits / CanEarnCredits call HasMaxEnemies() and stop
# earning/spending spawn credits once true (spawn loop still runs within remaining credits).
EM_STATIC_MAX_POOLED = 0x0
EM_STATIC_MAX_ENEMIES = 0x4
EM_STATIC_INSTANCE = 0x8
EM_NUM_ENEMIES = 0x48
EM_DEFAULT_MAX_ENEMIES = 700
ENEMY_MANAGER_RVA_GET_NUM_ENEMIES = 0x33EFF0
ENEMY_MANAGER_RVA_HAS_MAX_ENEMIES = 0x33F000
ENEMY_MANAGER_RVA_CAN_SPAWN_ENEMY = 0x33EAB0
ENEMY_MANAGER_RVA_SPAWN_ENEMY = 0x33F500      # EnemyData*, pos? -> Enemy
ENEMY_MANAGER_RVA_SPAWN_ENEMY_RANDOM = 0x33F7D0
ENEMY_MANAGER_RVA_SPAWN_BOSS = 0x33F340
ENEMY_MANAGER_RVA_SPAWN_BOSS2 = 0x33F400
BASE_SUMMONER_RVA_TICK = 0x35B570

# ---------------------------------------------------------------------------
# Leaderboard details int[] (Leaderboards.numMaxDeatils = 64)
# ---------------------------------------------------------------------------
DETAILS_LENGTH = 64

class DetailsIndex(IntEnum):
    MAP_DATA = 0
    MY_PLAYER_FIELD_40 = 1
    SECONDS_PLAYED = 2
    RUN_STAT_1 = 3
    RUN_STAT_2 = 4
    RUN_STAT_3 = 5
    RUN_STAT_4 = 6
    CHARACTER_LEVEL = 7
    XP_GAINED = 8
    ENEMY_KILL_COUNTER = 9
    KILLS = 10
    RUN_STAT_5 = 11
    HASH_START = 12
    HASH_END = 19            # inclusive: HASH_START..HASH_END = 8 ints
    WEAPONS_START = 20       # 20,21,22
    TOMES_START = 23         # 23,24,25
    POTATO_DMG_MIN1 = 26
    POTATO_DMG_MIN2 = 27
    POTATO_DMG_MIN5 = 28
    POTATO_DMG_MIN10 = 29
    POTATO_KILLS_MINUTE1 = 30
    POTATO_KILLS_MINUTE2 = 31
    POTATO_KILLS_MINUTE5 = 32
    POTATO_KILLS_MINUTE10 = 33
    POTATO_TOTAL_DAMAGE_DONE = 34
    POTATO_ENEMY_COLLISION_CALLS = 35
    POTATO_PLAYER_DAMAGE_CALLS = 36
    POTATO_DAMAGE_BLOCKS_COUNT = 37
    POTATO_DAMAGE_TAKEN_COUNT = 38
    POTATO_TOTAL_DAMAGE_TAKEN = 39
    POTATO_FLAGS = 40
    STAT_BLOCK_START = 41    # 41..52: (int)(PlayerStats.GetStat(eStat) * 100)
    STAT_BLOCK_END = 52

# eStat values whose (raw/100x) values are written to details[41..52]
DETAILS_STATS = [
    (41, 0x26, True), (42, 0x1E, True), (43, 0x04, True), (44, 0x19, True),
    (45, 0x00, False), (46, 0x0C, True), (47, 0x0F, True), (48, 0x12, True),
    (49, 0x13, True), (50, 0x09, True), (51, 0x20, True), (52, 0x1D, True),
]
STAT_SCALE = 100.0

# ---------------------------------------------------------------------------
# String literal indices into global-metadata.dat stringLiterals (0-based)
# ---------------------------------------------------------------------------
LIT_EMPTY = 0
LIT_ALL_CHECKS_PASSED = 1591
LIT_CANT_UPDATE_LEADERBOARD = 2260
LIT_CANT_UPLOAD_SCORE_TO_LEADERBOARD = 2261
LIT_CHEATER_FLAGS_PREFIX = 2610
LIT_DEATHS_MISMATCH_FMT = 3211
LIT_ERROR_FINDING_LEADERBOARD = 3644
LIT_ERROR_RECEIVING_LOCAL_SCORES = 3645
LIT_ERROR_RECEIVING_SCORES = 3646
LIT_ERROR_UPLOADING = 3647
LIT_HASHES_DONT_MATCH = 4252
LIT_PLAYED_LESS_THAN_1_SECOND = 6370
LIT_SCORE_NOT_BETTER = 6953
LIT_XP_TOO_HIGH = 9282

STRING_LITERALS = {
    LIT_ALL_CHECKS_PASSED: "All checks passed",
    LIT_CANT_UPDATE_LEADERBOARD: "Can't update leaderboard ",
    LIT_CANT_UPLOAD_SCORE_TO_LEADERBOARD: "Can't upload score to leaderboard ",
    LIT_CHEATER_FLAGS_PREFIX: "Cheater flags are set: ",
    LIT_DEATHS_MISMATCH_FMT: "Deaths({0}) is not identical to enemieskilled({1}) or score({2})",
    LIT_ERROR_FINDING_LEADERBOARD: "Error when finding leaderboard",
    LIT_ERROR_RECEIVING_LOCAL_SCORES: "Error when receiving LOCAL leaderboard scores",
    LIT_ERROR_RECEIVING_SCORES: "Error when receiving leaderboard scores",
    LIT_ERROR_UPLOADING: "Error when uploading to leaderboard",
    LIT_HASHES_DONT_MATCH: "Hashes don't match, score is invalid",
    LIT_PLAYED_LESS_THAN_1_SECOND: "Played less than 1 second",
    LIT_SCORE_NOT_BETTER: "Score is not better than current score, not uploading",
    LIT_XP_TOO_HIGH: "Xp gained is larger than whats theoretically possible, given enemies killed",
}

# Error strings written by CanShowScore into its out-string slot
CANSHOW_ERROR_LITERALS = {
    "hash_mismatch": LIT_HASHES_DONT_MATCH,
    "too_short": LIT_PLAYED_LESS_THAN_1_SECOND,
    "xp_too_high": LIT_XP_TOO_HIGH,
    "kills_mismatch": LIT_DEATHS_MISMATCH_FMT,
    "cheater_flags": LIT_CHEATER_FLAGS_PREFIX,
    "ok": LIT_ALL_CHECKS_PASSED,
}

# ---------------------------------------------------------------------------
# Method RVAs (verified via rea/il2cpp-linked.json + disassembly)
# ---------------------------------------------------------------------------
METHODS = {
    # --- Leaderboards ---
    "Leaderboards::UploadScore": 0x324A90,
    "Leaderboards::GetWeapons": 0x324890,
    "Leaderboards::GetTomes": 0x3246A0,
    "Leaderboards::GetCharacter": 0x3245C0,
    "Leaderboards::CanShowScore": 0x323FA0,
    "Leaderboards::GetSecretKey": 0x3245F0,
    "Leaderboards::GenerateScoreHash": 0x324350,
    "Leaderboards::.ctor": 0x295990,
    "Leaderboards::.cctor": 0x325380,

    # --- SteamLeaderboardsManager ---
    "SteamLeaderboardsManager::Init": 0x334130,
    "SteamLeaderboardsManager::TryFindAllLeaderboards": 0x3354E0,
    "SteamLeaderboardsManager::FindLeaderboard": 0x333ED0,
    "SteamLeaderboardsManager::UpdateLeaderboard": 0x335620,
    "SteamLeaderboardsManager::UploadLeaderboardScore": 0x335A50,
    "SteamLeaderboardsManager::LeaderboardFound": 0x334300,
    "SteamLeaderboardsManager::LeaderboardScoresDownloaded": 0x334BB0,
    "SteamLeaderboardsManager::LeaderboardScoresDownloadedLocal": 0x334710,
    "SteamLeaderboardsManager::LeaderboardScoreUploaded": 0x334530,
    "SteamLeaderboardsManager::HasLocalScore": 0x333FF0,
    "SteamLeaderboardsManager::OnDestroy": 0x335000,
    "SteamLeaderboardsManager::.cctor": 0x335E20,

    # --- Leaderboard UI ---
    "LeaderboardUi::Start": 0x2DA100,
    "LeaderboardUi::OnDestroy": 0x2D9380,
    "LeaderboardUi::Refresh": 0x2D9890,
    "LeaderboardUi::OnLeaderboardTypeSelected": 0x2D96C0,
    "LeaderboardUi::OnLeaderboardScoreDownloaded": 0x2D9680,
    "LeaderboardUi::OnLeaderboardScoreDownloadedLocal": 0x2D9680,
    "LeaderboardUi::.ctor": 0x2DA5B0,
    "LeaderboardEntryUi::Awake": 0x2D8AA0,
    "LeaderboardEntryUi::OnDestroy": 0x2D8C10,
    "LeaderboardEntryUi::Set": 0x2D8DA0,
    "LeaderboardEntryUi::OnPlayerInformationArrived": 0x2D8D40,
    "LeaderboardEntryUi::LoadAvatar": 0x2D8BD0,
    "LeaderboardEntryUi::Clear": 0x283450,
    "LeaderboardResetTimer::Update": 0x2D9100,
    "LeaderboardResetTimer::GetNextMonday": 0x2D8FE0,

    # --- PlayerHealth ---
    "PlayerHealth::.ctor": 0x348C00,
    "PlayerHealth::OnDestroy": 0x347AC0,
    "PlayerHealth::OnPickup": 0x347F10,
    "PlayerHealth::OnStatUpdate": 0x348160,
    "PlayerHealth::UpdateRegenValues": 0x348AF0,
    "PlayerHealth::OnPlayerLanded": 0x347F70,
    "PlayerHealth::UpdateMaxValues": 0x3488E0,
    "PlayerHealth::DamagePlayer": 0x3472C0,
    "PlayerHealth::DamagePlayerExternal": 0x347240,
    "PlayerHealth::Damage": 0x347320,
    "PlayerHealth::CheckStopDamage": 0x346C10,
    "PlayerHealth::WillDamageKill": 0x348B70,
    "PlayerHealth::Evade": 0x3475D0,
    "PlayerHealth::Retaliate": 0x348290,
    "PlayerHealth::GetDamageCooldown": 0x347870,
    "PlayerHealth::OnEnemyDamaged": 0x347EF0,
    "PlayerHealth::CheckLifestealHits": 0x346A60,
    "PlayerHealth::Heal": 0x347890,
    "PlayerHealth::Tick": 0x3483E0,
    "PlayerHealth::UpdateHealthRegen": 0x3488A0,
    "PlayerHealth::PlayerDied": 0x348220,
    "PlayerHealth::IsDead": 0x347AB0,
    "PlayerHealth::CanTakeDamage": 0x346A40,
    "PlayerHealth::GetCombinedHp": 0x347830,
    "PlayerHealth::GetCombinedMaxHp": 0x347850,
    "PlayerHealth::DamageCooldown": 0x347230,
    "PlayerHealth::CanHeal": 0x346A00,
    "PlayerHealth::CanLifesteal": 0x346A20,
    "PlayerHealth::.cctor": 0x348BC0,

    # --- PlayerMovement ---
    "PlayerMovement::Update": 0x2816A0,
    "PlayerMovement::IsInitialized": 0x2F5260,
    "PlayerMovement::Initialize": 0x2F4B10,
    "PlayerMovement::ResetState": 0x2F7940,
    "PlayerMovement::UpdateTickRate": 0x2F87D0,
    "PlayerMovement::MovementTick": 0x2F5BE0,
    "PlayerMovement::Freeze": 0x2F4420,
    "PlayerMovement::Jump": 0x2F5700,
    "PlayerMovement::CounterMovement": 0x2F3B00,
    "PlayerMovement::GetWishDir": 0x2F4900,
    "PlayerMovement::GetSpeedHorizontal": 0x2F47F0,

    # --- PlayerMovementValues ---
    "PlayerMovementValues::Init": 0x3108E0,
    "PlayerMovementValues::CreateMovement": 0x3106C0,
    "PlayerMovementValues::GetMoveSpeed": 0x310850,
    "PlayerMovementValues::GetMaxSpeed": 0x310810,
    "PlayerMovementValues::GetMoveSpeedMultiplier": 0x310840,
    "PlayerMovementValues::GetSlowdownMultiplier": 0x3108C0,
    "PlayerMovementValues::GetCounterMovementMultiplier": 0x3107F0,
    "PlayerMovementValues::get_moveSpeed": 0x3109A0,
    "PlayerMovementValues::set_moveSpeed": 0x310A00,
    "PlayerMovementValues::get_maxRunSpeed": 0x310990,
    "PlayerMovementValues::get_airDeceleration": 0x310970,
    "PlayerMovementValues::get_slideForce": 0x3109B0,
    "PlayerMovementValues::get_extraGravity": 0x310980,
    "PlayerMovementValues::get_swimSpeed": 0x3109C0,

    # --- Potato ---
    "Potato::Init": 0x32E430,
    "Potato::Cleanup": 0x32DB90,
    "Potato::OnRunStarted": 0x32F4B0,
    "Potato::OnRunOver": 0x32F460,
    "Potato::OnRunEnded": 0x32F410,
    "Potato::OnPlayerCollided": 0x32F360,
    "Potato::Update": 0x32F660,
    "Potato::TestInput": 0x2816A0,
    "Potato::CheckCollision": 0x32DA50,
    "Potato::VerifyKillCount": 0x330480,
    "Potato::VerifyGold": 0x32FD40,
    "Potato::VerifyHp": 0x32FF00,
    "Potato::OnEnemyDamaged": 0x32EEC0,
    "Potato::VerifyKillCountPerMinute": 0x330090,
    "Potato::OnHpTamper": 0x32F2A0,
    "Potato::OnEnemyCollision": 0x32EE60,
    "Potato::OnDamageCalled": 0x32ED30,
    "Potato::OnDamageStopped": 0x32ED90,
    "Potato::OnDamageTaken": 0x32EDF0,
    "Potato::MarkPotato": 0x32ECD0,
    "Potato::.cctor": 0x330620,

    # --- DetectInteractables ---
    "DetectInteractables::Awake": 0x35E600,
    "DetectInteractables::FixedUpdate": 0x35E6D0,
    "DetectInteractables::TryInteract": 0x35F0C0,
    "DetectInteractables::CanInteract": 0x35E640,
    "DetectInteractables::Update": 0x35F240,
    "DetectInteractables::StartHovering": 0x35EE80,
    "DetectInteractables::StopHovering": 0x35F020,
    "DetectInteractables::InteractableDestroyed": 0x35EC90,
    "DetectInteractables::RefreshGlyphContainer": 0x35ECA0,
    "DetectInteractables::.ctor": 0x35F510,
    "BaseInteractable::Start": 0x281D00,
    "BaseInteractable::StartHover": 0x281BC0,
    "BaseInteractable::StopHover": 0x281E40,
    "BaseInteractable::OnDestroy": 0x281AB0,
    "BaseInteractable::GetColor": 0x281A60,
    "BaseInteractable::CanInteract": 0x281A50,
    "BaseInteractable::GetOffset": 0x281A90,
    "BaseInteractable::.ctor": 0x281EF0,

    # --- DetectPickups (pickup magnet radius via SphereCollider::set_radius) ---
    "DetectPickups::Start": 0x2ED2D0,
    "DetectPickups::OnInventoryInit": 0x2ED230,
    "DetectPickups::UpdateRadius": 0x2ED230,
    "DetectPickups::OnStatUpdated": 0x2ED280,
    "DetectPickups::OnDestroy": 0x2ED010,
    "PlayerStats::GetStat": 0x34C0C0,
    "PlayerStats::HasStats": 0x34C1F0,
    "SphereCollider::set_radius": 0x17C5B60,
    "SphereCollider::set_radius_Injected": 0x17C5B10,

    # --- InteractableChest / chest filter ---
    "InteractableChest::Awake": 0x3607C0,
    "InteractableChest::OnDestroy": 0x361180,
    "InteractableChest::Start": 0x3612B0,
    "InteractableChest::Interact": 0x360B50,
    "InteractableChest::OnChestWindowClose": 0x360D20,
    "InteractableChest::GetInteractString": 0x360A50,
    "InteractableChest::GetColor": 0x3609A0,
    "InteractableChest::GetPrice": 0x360AF0,
    "InteractableChest::CanAfford": 0x3608F0,
    "InteractableChest::.ctor": 0x361450,
    "InteractablePot::Interact": 0x361490,
    "InteractablePot::SpawnStuff": 0x361A90,
    "InteractablePot::GetInteractString": 0x361460,
    "InteractablePot::.ctor": 0x361D80,
    "OpenChest::Awake": 0x36C220,
    "OpenChest::OnTriggerStay": 0x36C2F0,
    "OpenChest::CanPickup": 0x36C280,
    "OpenChest::.ctor": 0x36C420,
}

# Flat aliases used by the trainer
DAMAGE_RVA = METHODS["PlayerHealth::Damage"]
DAMAGE_PATCH = b"\xC3"  # ret

# ---------------------------------------------------------------------------
# Reference float constants in GameAssembly.dll .rdata (RVA, float32)
# ---------------------------------------------------------------------------
CONST_FLOATS = {
    0x1AB2BAC: 0.25,    # GetMoveSpeed: stat curve slope *0.25
    0x1AB2BB4: 0.4,     # GetMoveSpeed: character==1 speed multiplier / slowdown 0.4
    0x1AB2BD0: 1.0,     # 1.0f
    0x1AB2BD8: 1.5,     # GetMoveSpeed: stat baseline 1.5f
    0x1AB2C00: 4.0,     # GetMoveSpeed: clamped stat multiplier max 4.0f
    0x1AB2C18: 10.0,    # CanShowScore: XP bound kills factor 10.0f
    0x1AB2C48: 100.0,   # UploadScore: eStat -> int scale 100.0f
    0x1AB2C54: 200.0,   # CreateMovement: slideForce = mass * 200
    0x1AB2EF0: 2600.0,  # CreateMovement: moveSpeed / extraGravity = mass * 2600
    0x1AB2F10: 1.2,     # VerifyHp: maxMaxHp * 1.2 = 12000 threshold
    0x1AB2F20: 600.0,   # VerifyKillCountPerMinute: elapsed gate for 10-minute bucket
    0x1AB2C40: 60.0,    # VerifyKillCountPerMinute: elapsed gate for 1-minute bucket
    0x1AB2C4C: 120.0,   # VerifyKillCountPerMinute: elapsed gate for 2-minute bucket
    0x1AB2EE8: 300.0,   # VerifyKillCountPerMinute: elapsed gate for 5-minute bucket
    0x1AB2C08: 5.0,     # VerifyKillCountPerMinute: nextCheckTime interval
    0x1AB2CD0: 1.1,     # VerifyGold: gold delta factor 1.1
}
