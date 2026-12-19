#pragma once
#include <cstdint>

// Megabonk full v1.0.69 (build 21750826) offsets for the native in-game overlay.
// GameAssembly.dll SHA-256: 4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e
// All RVAs relative to the GameAssembly.dll image base (0x180000000).
namespace Off {

// Class metadata-usage slots
constexpr uintptr_t SLOT_PLAYER_MOVEMENT      = 0x2F6D670;
constexpr uintptr_t SLOT_PLAYER_HEALTH        = 0x2F6D478;
constexpr uintptr_t SLOT_POTATO               = 0x2F6FC78;
constexpr uintptr_t SLOT_DETECT_INTERACTABLES = 0x2F8CA60;

constexpr uintptr_t KLASS_NAME_PTR      = 0x10;
constexpr uintptr_t KLASS_STATIC_FIELDS = 0xB8;

// UnityEngine.Object.m_CachedPtr (0 once the native object was destroyed)
constexpr uintptr_t OBJ_CACHED_PTR = 0x10;
// UnityEngine.Object::op_Equality(object, null) -> true if destroyed/fake-null (main thread only)
constexpr uintptr_t UNITY_OP_EQUALITY_RVA = 0x22B39E0;

// PlayerMovement
constexpr uintptr_t PM_STATIC_INSTANCE  = 0x18;
constexpr uintptr_t PM_MOVEMENT_VALUES  = 0x1B0;

// PlayerMovementValues
constexpr uintptr_t PMV_MOVE_SPEED    = 0x10;
constexpr uintptr_t PMV_MAX_RUN_SPEED = 0x14;
constexpr uintptr_t PMV_SLIDE_FORCE   = 0x1C;

// PlayerHealth
constexpr uintptr_t PH_HP     = 0x10;
constexpr uintptr_t PH_MAX_HP = 0x14;
constexpr uintptr_t DAMAGE_RVA = 0x428220;   // PlayerHealth::Damage (prologue 40 53 56 57 48 83 EC 50)

// DetectInteractables
constexpr uintptr_t DI_CACHED_PTR           = 0x10;
constexpr uintptr_t DI_RANGE                = 0x20;
constexpr uintptr_t DI_LAYER_MASK           = 0x24;
constexpr uintptr_t DI_CURRENT_INTERACTABLE = 0x28;
constexpr uintptr_t DI_UPDATE_RVA           = 0x4526A0;   // DetectInteractables::Update (main-thread hook)
constexpr uint32_t  EXPECTED_DI_MASK_BITS   = 0x1200u;    // full mask is 0x21200; require core bits

// Potato (run stats)
constexpr uintptr_t POTATO_FLAGS      = 0x08;
constexpr uintptr_t POTATO_IS_RUNNING = 0x6C;

// Pickup radius hook: DetectPickups::UpdateRadius (0x333880) and OnStatUpdated (0x3338D0)
// call PlayerStats::GetStat(0x1D) at these call sites.
constexpr uintptr_t PICKUP_GETSTAT_RVA = 0x42B6A0;        // PlayerStats::GetStat
constexpr uintptr_t PICKUP_GETSTAT_CALL_RVAS[2] = { 0x33389F, 0x3338F3 };
constexpr uintptr_t PICKUP_CODE_CAVE_RVA = 0x3492E0;      // 16-byte 0xCC padding
constexpr size_t    PICKUP_CODE_CAVE_SIZE = 16;
constexpr int       DP_PICKUP_STAT_ID = 0x1D;             // PlayerStats.GetStat(0x1D) = pickup range
constexpr uintptr_t DETECT_PICKUPS_UPDATE_RADIUS_RVA = 0x333880;
constexpr uintptr_t DP_COLLIDER_FIELD = 0x20;             // DetectPickups.collider (SphereCollider)
constexpr uintptr_t SPHERECOLLIDER_SET_RADIUS_RVA = 0x232EA50; // UnityEngine.SphereCollider::set_radius

// Chest filter: InteractableChest vtable CanInteract slot -> jmp cave -> CanAfford
constexpr uintptr_t CHEST_VTABLE_CANINTERACT_PTR = 0x1A8;
constexpr uintptr_t BASEINTERACTABLE_CANINTERACT_RVA = 0x452BD0; // expected vtable slot value (InteractableChest::CanInteract)
constexpr uintptr_t CHEST_CANAFFORD_RVA      = 0x452B00;
constexpr uintptr_t CHEST_FILTER_CODE_CAVE_RVA = 0x34B4D0;       // 16-byte 0xCC padding
constexpr size_t    CHEST_FILTER_CODE_CAVE_SIZE = 16;
constexpr const char* CHEST_CLASS_NAME      = "InteractableChest";
constexpr const char* CHEST_CLASS_NAMESPACE = "Assets.Scripts.Inventory__Items__Pickups.Chests";

// Safety guard ("anti-snitch"): leaderboard upload gates + Sus::CheckMods. Applied at init and
// intentionally left in place after overlay unload (persists until game restart).
constexpr uintptr_t UPLOAD_SCORE_RVA           = 0x3E2820; // Leaderboards::UploadScore
constexpr uintptr_t LB_QUEUE_UPLOAD_RVA        = 0x529E40; // SteamLeaderboardsManagerNew::QueueLeaderboardUpload
constexpr uintptr_t LB_CHECK_UPLOAD_QUEUE_RVA  = 0x528050; // SteamLeaderboardsManagerNew::CheckUploadQueue
constexpr uintptr_t LB_SLM_UPLOAD_RVA          = 0x52A060; // SteamLeaderboardsManagerNew::UploadLeaderboardScore
constexpr uintptr_t SUS_CHECKMODS_RVA          = 0x3F13A0; // Sus::CheckMods -> xor al,al; ret
constexpr const char* STEAM_UPLOAD_EXPORT      = "SteamAPI_ISteamUserStats_UploadLeaderboardScore";

constexpr float DEFAULT_INTERACT_RANGE = 5.0f;
} // namespace Off
