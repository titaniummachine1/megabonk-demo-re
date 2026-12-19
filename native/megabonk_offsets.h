#pragma once
#include <cstdint>

// Single source of truth in Python: megabonk_offsets.py (keep in sync).
// All RVAs relative to GameAssembly.dll image base.
namespace Off {
constexpr uintptr_t SLOT_PLAYER_MOVEMENT        = 0x2147F78;
constexpr uintptr_t SLOT_PLAYER_MOVEMENT_VALUES = 0x2147FE8;
constexpr uintptr_t SLOT_PLAYER_HEALTH          = 0x2147E98;
constexpr uintptr_t SLOT_POTATO                 = 0x2149558;
constexpr uintptr_t SLOT_DETECT_INTERACTABLES   = 0x216DDC0;
constexpr uintptr_t SLOT_MY_TIME                = 0x2142878;
constexpr uintptr_t SLOT_ENEMY                  = 0x2170D48;

constexpr uintptr_t KLASS_NAME_PTR      = 0x10;
constexpr uintptr_t KLASS_NAMESPACE_PTR = 0x18;
constexpr uintptr_t KLASS_STATIC_FIELDS = 0xB8;

constexpr uintptr_t PM_STATIC_INSTANCE  = 0x18;
constexpr uintptr_t PM_MOVEMENT_VALUES  = 0x158;

constexpr uintptr_t PMV_MOVE_SPEED    = 0x10;
constexpr uintptr_t PMV_MAX_RUN_SPEED = 0x14;
constexpr uintptr_t PMV_SLIDE_FORCE   = 0x1C;

constexpr uintptr_t PH_HP     = 0x10;
constexpr uintptr_t PH_MAX_HP = 0x14;

constexpr uintptr_t DAMAGE_RVA = 0x347320;

constexpr uintptr_t DI_CACHED_PTR           = 0x10;
constexpr uintptr_t DI_RANGE                = 0x20;
constexpr uintptr_t DI_LAYER_MASK           = 0x24;
constexpr uintptr_t DI_CURRENT_INTERACTABLE = 0x28;

constexpr uintptr_t POTATO_FLAGS      = 0x08;
constexpr uintptr_t POTATO_IS_RUNNING = 0x6C;

// EnemyManager (class slot 0x2170EA8): static_fields block layout + instance fields
constexpr uintptr_t SLOT_ENEMY_MANAGER        = 0x2170EA8;
constexpr uintptr_t EM_STATIC_MAX_POOLED      = 0x0;   // int maxNumEnemiesPooled (default 700)
constexpr uintptr_t EM_STATIC_MAX_ENEMIES     = 0x4;   // int maxNumEnemies (default 700, checked by HasMaxEnemies/CanSpawnEnemy)
constexpr uintptr_t EM_STATIC_INSTANCE        = 0x8;   // EnemyManager* Instance
constexpr uintptr_t EM_NUM_ENEMIES            = 0x48;  // int numEnemies (GetNumEnemies)
constexpr int       EM_DEFAULT_MAX_ENEMIES    = 700;

// pickup radius hook: three E8 calls to PlayerStats::GetStat -> 16-byte CC cave
constexpr uintptr_t PICKUP_GETSTAT_RVA = 0x34C0C0;
constexpr uintptr_t PICKUP_GETSTAT_CALL_RVAS[3] = { 0x2ED24F, 0x2ED2A3, 0x2ED446 };
constexpr uintptr_t PICKUP_CODE_CAVE_RVA  = 0x1A85830;
constexpr size_t    PICKUP_CODE_CAVE_SIZE = 16;

// chest filter: InteractableChest vtable CanInteract slot -> 5-byte jmp cave -> CanAfford
constexpr uintptr_t CHEST_VTABLE_CANINTERACT_PTR = 0x1A8;
constexpr uintptr_t BASEINTERACTABLE_CANINTERACT_RVA = 0x281A50;
constexpr uintptr_t CHEST_CANAFFORD_RVA      = 0x3608F0;
constexpr uintptr_t CHEST_FILTER_CODE_CAVE_RVA = 0x1A8CEE0;
constexpr size_t    CHEST_FILTER_CODE_CAVE_SIZE = 16;
constexpr const char* CHEST_CLASS_NAME      = "InteractableChest";
constexpr const char* CHEST_CLASS_NAMESPACE = "Assets.Scripts.Inventory__Items__Pickups.Chests";

// overlay hooks / trainer RVAs
constexpr uintptr_t DI_UPDATE_RVA = 0x35F240;                  // DetectInteractables::Update (main-thread hook)
constexpr uintptr_t SPHERECOLLIDER_SET_RADIUS_RVA = 0x17C5B60; // SphereCollider::set_radius
constexpr uintptr_t TIME_SET_TIMESCALE_RVA = 0x176B130;        // Time::set_timeScale(float)
constexpr uintptr_t DI_VTABLE_INTERACT_PTR = 0x178;            // [klass+0x178] Interact method ptr
constexpr uintptr_t DI_VTABLE_INTERACT_INFO = 0x180;           // [klass+0x180] Interact MethodInfo*

// IL2CPP exports (resolved by name from GameAssembly.dll): il2cpp_domain_get,
// il2cpp_domain_assembly_open, il2cpp_assembly_get_image, il2cpp_class_from_name,
// il2cpp_resolve_icall ("UnityEngine.Time::get_timeScale" / "set_timeScale").

// auto-freebies: enumerate BaseInteractables in radius via Physics.OverlapSphere + GetComponent<BaseInteractable>
constexpr uintptr_t PHYSICS_OVERLAP_SPHERE_RVA          = 0x17BF9B0; // Physics.OverlapSphere(Vector3 const&, float, int, int)
constexpr uintptr_t GET_COMPONENT_BASEINTERACTABLE_RVA  = 0x4D3DD0;  // GameObject.GetComponent<BaseInteractable>()
constexpr uintptr_t GET_COMPONENT_MI_SLOT_RVA           = 0x2143510; // usage slot -> MethodInfo*
constexpr uintptr_t COMPONENT_GET_TRANSFORM_RVA         = 0x1757580;
constexpr uintptr_t COMPONENT_GET_GAMEOBJECT_RVA        = 0x1757400;
constexpr uintptr_t TRANSFORM_GET_POSITION_RVA          = 0x176EFF0;
constexpr uintptr_t IL2CPP_INIT_METHOD_RVA              = 0x1BAA40;
constexpr uintptr_t POT_INTERACT_RVA                    = 0x361490; // InteractablePot::Interact
constexpr uintptr_t BANANARANG_INTERACT_RVA             = 0x28A3E0; // InteractableBananarang::Interact
constexpr uintptr_t SHRINE_MAGNET_INTERACT_RVA          = 0x28C5B0; // InteractableShrineMagnet::Interact
// Pickup::OnTriggerStay distance gate for non-XP/gold pickups (powerups): 72 18 (jb +0x18) -> 90 90
constexpr uintptr_t PICKUP_OTSTAY_JB_RVA        = 0x291248;
constexpr uintptr_t PICKUP_OTSTAY_JB_TARGET_RVA = 0x291262;

// chests / encounters / UI auto-pick / enemy damage multiplier
constexpr uintptr_t TRY_INTERACT_RVA = 0x35F0C0;
constexpr uintptr_t ADD_ENCOUNTER_RVA = 0x322CF0;
constexpr uintptr_t ENEMY_DAMAGE_RVA = 0x306520;
constexpr uintptr_t CHEST_CAN_AFFORD_RVA = 0x3608F0;
constexpr uintptr_t CHEST_ON_WINDOW_CLOSE_RVA = 0x360D20;
constexpr uintptr_t GET_RANDOM_CHEST_ITEM_RVA = 0x36A9F0;
constexpr uintptr_t ITEM_INVENTORY_ADD_ITEM_RVA = 0x367960;
constexpr uintptr_t ITEM_DATA_ID_FIELD = 0x20;
constexpr uintptr_t CHEST_TYPE_FIELD = 0x50;
constexpr uintptr_t CHEST_OPENING_FIELD = 0x60;
constexpr uintptr_t ENCOUNTER_WINDOWS_REWARD_FINISHED_RVA = 0x323C20;
constexpr uintptr_t ENCOUNTER_UI_CHOOSE_OFFER_RVA = 0x2BB1B0;
constexpr uintptr_t ENCOUNTER_OFFER_CAN_ACCEPT_RVA = 0x322940;
constexpr uintptr_t UPGRADE_BUTTON_SELECT_RVA = 0x2CB5D0;
constexpr uintptr_t GAMEOBJECT_GET_ACTIVE_SELF_RVA = 0x175BFE0;
constexpr uintptr_t UIMANAGER_ENCOUNTER_WINDOWS_FIELD = 0x30;

// Moai upgrade obelisk + leaderboard upload hook
constexpr uintptr_t MOAI_INTERACT_RVA = 0x28C6D0;   // InteractableShrineMoai::Interact
constexpr uintptr_t UPLOAD_SCORE_RVA = 0x324A90;    // Leaderboards::UploadScore(int)
constexpr float MOAI_SCAN_RADIUS = 5000.0f;

// sane live defaults
constexpr float DEFAULT_INTERACT_RANGE = 5.0f;
constexpr uint32_t EXPECTED_DI_MASK    = 0x1200u;
} // namespace Off
