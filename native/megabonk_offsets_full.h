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
constexpr uintptr_t DAMAGE_RVA = 0x428220;
constexpr uintptr_t PH_KILLPLAYER_RVA = 0x428DB0; // PlayerHealth::KillPlayer (sets hp=0 then PlayerDied)
constexpr uintptr_t PH_PLAYERDIED_RVA = 0x429A40; // PlayerHealth::PlayerDied(this, mi) - hookable death gate

// Progression interactables (log-only hooks so E presses on portals/boss spawners are traceable)
constexpr uintptr_t PORTAL_INTERACT_RVA           = 0x4CCDB0; // InteractablePortal::Interact
constexpr uintptr_t PORTAL_FINAL_INTERACT_RVA     = 0x4CCA20; // InteractablePortalFinal::Interact
constexpr uintptr_t BOSS_FINAL_INTERACT_RVA       = 0x4C5210; // InteractableBossSpawnerFinal::Interact
constexpr uintptr_t BOSS_SPAWNER_INTERACT_RVA     = 0x4C5670; // InteractableBossSpawner::Interact
constexpr uintptr_t MAP_CONTROLLER_SLOT_RVA       = 0x2F58E08; // MapController class slot (RunConfig at static+0x30)   // PlayerHealth::Damage (prologue 40 53 56 57 48 83 EC 50)

// DetectInteractables
constexpr uintptr_t DI_CACHED_PTR           = 0x10;
constexpr uintptr_t DI_RANGE                = 0x20;
constexpr uintptr_t DI_LAYER_MASK           = 0x24;
constexpr uintptr_t DI_CURRENT_INTERACTABLE = 0x28;
constexpr uintptr_t DI_UPDATE_RVA           = 0x4526A0;   // DetectInteractables::Update (main-thread hook)
constexpr uint32_t  EXPECTED_DI_MASK_BITS   = 0x1200u;    // full mask is 0x21200; require core bits

// Interactable vtable slots (same IL2CPP class layout as demo; verified in full FixedUpdate/TryInteract):
//   [klass+0x178] Interact fn, [klass+0x180] Interact MethodInfo*
//   [klass+0x1A8] CanInteract fn, [klass+0x1B0] CanInteract MethodInfo*
constexpr uintptr_t DI_VTABLE_INTERACT_PTR     = 0x178;
constexpr uintptr_t DI_VTABLE_INTERACT_INFO    = 0x180;
constexpr uintptr_t DI_VTABLE_CANINTERACT_PTR  = 0x1A8;
constexpr uintptr_t DI_VTABLE_CANINTERACT_INFO = 0x1B0;

// Auto-collect free interactables (same mechanism as DetectInteractables::FixedUpdate):
//   Physics.OverlapSphere(pos, radius, mask, 0) -> Collider[]; each Collider.get_gameObject() ->
//   GameObject.GetComponent<BaseInteractable>() -> virtual CanInteract/Interact.
constexpr uintptr_t PHYSICS_OVERLAP_SPHERE_RVA            = 0x2328060; // UnityEngine.Physics::OverlapSphere
constexpr uintptr_t GET_COMPONENT_BASEINTERACTABLE_RVA    = 0x723930;  // GameObject.GetComponent<BaseInteractable>() body
constexpr uintptr_t GET_COMPONENT_MI_SLOT_RVA             = 0x2F8DDF0; // metadata usage slot -> MethodInfo*
constexpr uintptr_t COMPONENT_GET_TRANSFORM_RVA           = 0x22A7190; // UnityEngine.Component::get_transform
constexpr uintptr_t COMPONENT_GET_GAMEOBJECT_RVA          = 0x22A7010; // UnityEngine.Component::get_gameObject
constexpr uintptr_t TRANSFORM_GET_POSITION_RVA            = 0x22DAF00; // UnityEngine.Transform::get_position (sret rcx, this rdx, mi r8)
constexpr uintptr_t TRANSFORM_GET_FORWARD_RVA             = 0x22DA7D0; // UnityEngine.Transform::get_forward  (sret rcx, this rdx, mi r8)
constexpr uintptr_t IL2CPP_INIT_METHOD_RVA                = 0x2696C0;  // il2cpp_codegen_initialize_method(usage_slot*)

// Enemy no-clip: Physics.IgnoreLayerCollision(Player, Enemy, true) - the same call the game makes
// during damage i-frames (MyPlayer::OnDamage). Stops enemies from colliding with / pushing the
// player. Layer indices come from UnityEngine.LayerMask::NameToLayer on managed strings.
constexpr uintptr_t LAYERMASK_NAMETOLAYER_RVA     = 0x22ACDD0; // UnityEngine.LayerMask::NameToLayer(string, mi)
constexpr uintptr_t IGNORE_LAYER_COLLISION_RVA    = 0x2327610; // UnityEngine.Physics::IgnoreLayerCollision(int, int, bool, mi)
constexpr uintptr_t IL2CPP_STRING_NEW_RVA         = 0x2C4580;  // il2cpp_string_new(const char*) export

// Powerups: EPickup ids 2..9 = Health, Nuke (Atomic Bomb), Time (Time Freeze), Shield, Rage
// (purple lightning: damage + attack speed), Haste (speed), Stonks (gold), Magnet (all XP).
// PickupManager::SpawnPickup(this, ePickup, &pos, value, scatter, delay) instantiates the generic
// powerup prefab at pos (delay 0 = ready immediately). PickupManager.Instance = [klass+0xB8]+0x8
// (fallback: PoolManager static block +0x28).
constexpr int EPICKUP_HEALTH = 2;
constexpr int EPICKUP_NUKE   = 3;
constexpr int EPICKUP_TIME   = 4;
constexpr int EPICKUP_SHIELD = 5;
constexpr int EPICKUP_RAGE   = 6;
constexpr int EPICKUP_HASTE  = 7;
constexpr int EPICKUP_STONKS = 8;
constexpr int EPICKUP_MAGNET = 9;
constexpr uintptr_t PICKUP_MANAGER_SPAWN_RVA = 0x4DED60; // PickupManager::SpawnPickup
// Perma Stonks: PlayerStatusEffects::OnPickupTriggered(this, EPickup) applies/refreshes a powerup
// status effect (Stonks = 8). PlayerStatusEffects = PlayerInventory (+0x38);
// PlayerInventory = MyPlayer (+0x90).
constexpr uintptr_t PLAYER_STATUS_EFFECTS_OFF = 0x38;
constexpr uintptr_t PLAYER_STATUS_ON_PICKUP_TRIGGERED_RVA = 0x448D50; // PlayerStatusEffects::OnPickupTriggered(int ePickup)
constexpr uintptr_t PICKUP_MANAGER_INSTANCE_STATIC_OFF = 0x08;
constexpr uintptr_t POOL_MANAGER_SLOT        = 0x2F6F498; // PoolManager class slot
constexpr uintptr_t POOLMGR_PICKUP_MANAGER_OFF = 0x28;    // PoolManager static -> PickupManager instance

// Powerup auto-pickup ("magnet"): Pickup::OnTriggerStay has a distance gate (dist^2 <= 16 -> 4 units)
// for non-XP/Gold pickups (ignoreMagnetMultiplier==1: powerups, health, silver). NOP the 2-byte
// `72 18` (jb +0x18) at RVA 0x4D7398 so the big DetectPickups sphere pulls powerups just like XP.
constexpr uintptr_t PICKUP_OTSTAY_JB_RVA = 0x4D7398;

// Damage boost: hook Enemy::Damage(self, DamageContainer*) and temporarily raise
// DamageContainer.damage (+0x1c) by the smallest number of +10% steps that makes the hit lethal
// (auto mode = slider 10000: no step ceiling; 1x hits that already kill are left untouched).
// Enemy layout (verified in Enemy::Damage 0x4ac7b0): hp +0x80, flags +0xbc (bit0 = elite ->
// damage *= PlayerStats.GetStat(0x17) EliteDamageMultiplier), damageReduction +0xd8 (applied as
// damage *= 1 - reduction unless container flags +0x4c & 5 == 5), shield +0xb8.
constexpr uintptr_t ENEMY_DAMAGE_RVA              = 0x4AC7B0; // Assets.Scripts.Actors.Enemies.Enemy::Damage
constexpr uintptr_t DAMAGE_CONTAINER_DAMAGE_FIELD = 0x1C;     // DamageContainer.damage (float)
constexpr uintptr_t DAMAGE_CONTAINER_FLAGS_FIELD  = 0x4C;     // DamageContainer.flags (int)
constexpr uintptr_t ENEMY_HP_FIELD                = 0x80;     // Enemy.hp (float)
constexpr uintptr_t ENEMY_FLAGS_FIELD             = 0xBC;     // Enemy flags (int, bit0 elite)
constexpr uintptr_t ENEMY_DMG_REDUCTION_FIELD     = 0xD8;     // Enemy damage reduction (float)

// Bunnyhop: PlayerMovement::MovementTick checks the jump-pressed byte at +0x128 right before
// calling PlayerMovement::Jump(). Forcing it to 1 while Space is held and the player is grounded
// (+0xDF) makes the game call Jump() the moment CanJump() becomes true after landing.
constexpr uintptr_t PM_MOVEMENT_TICK_RVA = 0x33F770; // PlayerMovement::MovementTick
constexpr uintptr_t PM_GROUNDED_FIELD    = 0xDF;     // bool grounded (StartGrounded/StopGrounded)
constexpr uintptr_t PM_JUMP_INPUT_FIELD  = 0x128;    // jump-pressed byte checked by MovementTick

// Borgars ("burgers"): OnCollisionEnter heal pickups (not Pickup components).
constexpr uintptr_t BORGAR_FLAT_HEAL_FIELD    = 0x20;
constexpr uintptr_t BORGAR_RATIO_HEAL_FIELD   = 0x24;
constexpr uintptr_t BORGAR_TIMEOUT_TIME_FIELD = 0x2C;
constexpr uintptr_t BORGAR_UPDATE_RVA         = 0x48AF70; // Borgar::Update(this) - hook for live active instances
constexpr uintptr_t BORGAR_DESTROY_RVA        = 0x48AB30;
constexpr uintptr_t PH_GET_COMBINED_MAX_HP_RVA = 0x428A90;
constexpr uintptr_t PH_HEAL_RVA               = 0x428AF0;
constexpr uintptr_t PLAYER_HEALTH_FROM_INV_OFF = 0x40;

// Verified Interact RVAs of the free / auto-collectable interactable classes (full 1.0.69).
constexpr uintptr_t POT_INTERACT_RVA            = 0x472340; // Assets.Scripts.Inventory__Items__Pickups.Interactables.InteractablePot
constexpr uintptr_t BANANARANG_INTERACT_RVA     = 0x4C4ED0; // InteractableBananarang
constexpr uintptr_t SHRINE_MAGNET_INTERACT_RVA  = 0x4CEFC0; // InteractableShrineMagnet (PickupAllXp)
constexpr uintptr_t SHRINE_MOAI_INTERACT_RVA    = 0x4CF1C0; // InteractableShrineMoai (Moai upgrade encounter)
constexpr uintptr_t TUMBLEWEED_INTERACT_RVA     = 0x4D0020; // InteractableTumbleWeed (silver)
constexpr uintptr_t GIFT_INTERACT_RVA           = 0x4CB730; // InteractableGift
constexpr uintptr_t CAGEKEY_INTERACT_RVA        = 0x4C5F30; // InteractableCageKey (adds key item)
constexpr uintptr_t BOOMBOX_INTERACT_RVA        = 0x4C5090; // InteractableBoombox
constexpr uintptr_t UNLOCK_INTERACT_RVA         = 0x4D0850; // InteractableUnlock (weapon/tome/item unlock pedestal)
constexpr uintptr_t CAGE_INTERACT_RVA           = 0x4C60F0; // InteractableCage (CanInteract checks HasKey)
constexpr const char* POT_CLASS_NS              = "Assets.Scripts.Inventory__Items__Pickups.Interactables";
constexpr const char* POT_CLASS_NAME            = "InteractablePot";

// Monster-drop chests: OpenChest components (trigger-based, not BaseInteractable) that grant a
// random chest item when the player touches them. Opened by calling the game's own
// ChestUtility::OpenChestNoAnimation(chestType) (the "skip chest animation" path) + SetActive(false)
// + the static OpenChest.A_Open Action (item effects like Credit Card Green subscribe to it).
constexpr const char* OPENCHEST_CLASS_NS        = "Assets.Scripts.Inventory__Items__Pickups.Interactables";
constexpr const char* OPENCHEST_CLASS_NAME      = "OpenChest";
constexpr uintptr_t OPENCHEST_TYPE_FIELD        = 0x20; // EChest chestType (0 Normal, 1 Corrupt, 2 Free)
constexpr uintptr_t OPENCHEST_READY_FIELD       = 0x28; // float readyForPickupTime (MyTime.time)
constexpr uintptr_t OPENCHEST_PICKEDUP_FIELD    = 0x2C; // bool pickedup
constexpr uintptr_t OPENCHEST_AWAKE_RVA         = 0x46B720; // OpenChest::Awake(this) - hook registers live instances
constexpr uintptr_t CHEST_OPEN_NO_ANIM_RVA      = 0x451950; // ChestUtility::OpenChestNoAnimation(int chestType, mi)
constexpr uintptr_t GAMEOBJECT_SET_ACTIVE_RVA   = 0x22ABD20; // GameObject::SetActive(go, bool, mi)
constexpr uintptr_t GAMEOBJECT_GET_ACTIVE_SELF_RVA = 0x22AC430; // GameObject::get_activeSelf(go, mi)
constexpr uintptr_t SLOT_MY_TIME                = 0x2F62398; // MyTime class metadata-usage slot
constexpr uintptr_t MYTIME_TIME_FIELD           = 0x04;    // MyTime static: game Time.time (float)

// ChargeShrine (zone-charging shrines: stand inside their trigger, chargeProgress fills over
// currentChargeTime seconds; Update() calls Complete() at 1.0, then next Update fires
// EncounterWindows::AddEncounter(1) for the upgrade reward). Forcing the in-zone byte (+0x12D)
// makes every shrine think the player is inside its zone and start charging immediately.
constexpr const char* CHARGESHRINE_CLASS_NS    = "";
constexpr const char* CHARGESHRINE_CLASS_NAME  = "ChargeShrine";
constexpr uintptr_t CHARGESHRINE_AWAKE_RVA      = 0x4C1D60; // ChargeShrine::Awake(this) - hook registers live instances
constexpr uintptr_t CS_CHARGE_TIME_FIELD        = 0x58; // base charge duration (float seconds)
constexpr uintptr_t CS_CURRENT_CHARGE_FIELD     = 0x5C; // effective charge duration (float; init on enter)
constexpr uintptr_t CS_PROGRESS_FIELD           = 0x60; // chargeProgress 0..1 (float)
constexpr uintptr_t CS_INTERRUPTED_FIELD        = 0x100; // bool cleared on trigger exit
constexpr uintptr_t CS_COMPLETED_FIELD          = 0x124; // bool completed
constexpr uintptr_t CS_REWARD_TIME_FIELD        = 0x128; // float rewardTime
constexpr uintptr_t CS_REWARD_GIVEN_FIELD       = 0x12C; // bool rewardGiven
constexpr uintptr_t CS_IN_RANGE_FIELD           = 0x12D; // bool player-in-zone (set by OnTriggerEnter)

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
// Full 1.0.69 InteractableChest instance fields (verified in CanAfford/GetPrice/Interact):
//   chestType +0x58 (EChest: Normal=0, Corrupt=1, Free=2, FreeCrypt=3, Ghost=4), opening +0x68.
constexpr uintptr_t CHEST_TYPE_FIELD        = 0x58;
constexpr uintptr_t CHEST_OPENING_FIELD     = 0x68;

// Smart E interaction priority: hook DetectInteractables::TryInteract (E pressed) and pick the
// best actionable interactable in range: free things first, then affordable paid things by
// quality (chests Corrupt > Ghost > Normal; microwave by rarity), traders (ShadyGuy shop window)
// last. Unaffordable chests are skipped so E never gets stuck on "Can't afford".
constexpr uintptr_t DI_TRYINTERACT_RVA       = 0x452500; // Assets.Scripts.Inventory__Items__Pickups.Interactables.DetectInteractables::TryInteract
constexpr uintptr_t MYPLAYER_SLOT_RVA        = 0x2F620F8; // MyPlayer class metadata-usage slot
constexpr uintptr_t MYPLAYER_INVENTORY_OFF   = 0x90;      // MyPlayer.inventory (PlayerInventory*)
// Difficulty override (EStat.Difficulty = 0x26 = 38) + enemy cap + free chests hooks.
constexpr int       ESTAT_DIFFICULTY_ID              = 38;     // EStat.Difficulty (0-based enum value)
constexpr int       ESTAT_LUCK_ID                    = 30;     // EStat.Luck (0-based enum value)
constexpr uintptr_t STATS_NEW_GETSTAT_RVA            = 0x445A40; // float PlayerStatsNew::GetStat(this, int stat, mi)
constexpr uintptr_t ENEMY_MGR_GETMAXENEMIES_RVA      = 0x419D60; // int EnemyManager::GetNumMaxEnemies(this)
constexpr uintptr_t MONEY_GETCHESTPRICE_RVA          = 0x4697A0; // int MoneyUtility::GetChestPrice(mi)
constexpr uintptr_t CHEST_GETPRICE_RVA               = 0x452F50; // int InteractableChest::GetPrice(this)
constexpr uintptr_t CHEST_GETINTERACTSTRING_RVA      = 0x452E20; // string InteractableChest::GetInteractString(this)
constexpr uintptr_t INV_CHANGEGOLD_RVA               = 0x4DFF90; // void PlayerInventory::ChangeGold(this, int delta, bool)
constexpr uintptr_t CHEST_GOLD_DEDUCT_RET_RVA        = 0x4536C9; // return addr after ChangeGold call in OnChestWindowClose
// Spoofer: leaderboard score validation hook + Potato telemetry thresholds (static fields)
constexpr uintptr_t LB_CANSHOWSCORE_RVA               = 0x3E1A90; // Leaderboards::CanShowScore(ctx, score, int[] details, out msg, extra)
constexpr uintptr_t LB_XP_RATE_SLOT_RVA               = 0x2F6DB08; // metadata slot -> class with static float XP rate used by CanShowScore
constexpr uintptr_t LB_GEN_SCORE_HASH_RVA              = 0x3E2030; // int[] Leaderboards::GenerateScoreHash(int score)
constexpr uintptr_t LB_GEN_SCORE_HASH_NEW_RVA          = 0x3E1E10; // int[] Leaderboards::GenerateScoreHashNew(int score, ctx, mi)
// Spawn / Give menu: DataManager registries + give APIs (verified from InteractableUnlock::Interact call sites)
constexpr uintptr_t DATA_MANAGER_SLOT_RVA            = 0x2F85790; // DataManager class metadata slot
constexpr uintptr_t DATA_MANAGER_INSTANCE_STATIC_OFF = 0x8;       // DataManager.Instance static field
constexpr uintptr_t DM_WEAPONS_OFF                   = 0x90;      // WeaponData[]
constexpr uintptr_t DM_TOMES_OFF                     = 0xA0;      // TomeData[]
constexpr uintptr_t DM_ENEMIES_OFF                   = 0xA8;      // EnemyData[]
constexpr uintptr_t DM_ITEMS_OFF                     = 0xB8;      // ItemData[]
constexpr uintptr_t ITEMDATA_ID_OFF                  = 0x54;      // eItem enum (int)
constexpr uintptr_t WEAPONDATA_ID_OFF                = 0x50;      // eWeapon enum (int)
constexpr uintptr_t TOMEDATA_ID_OFF                  = 0x50;      // eTome enum (int)
constexpr uintptr_t ITEMDATA_GETINTERNALNAME_RVA     = 0x38A6E0;
constexpr uintptr_t WEAPONDATA_GETINTERNALNAME_RVA   = 0x39D830;
constexpr uintptr_t TOMEDATA_GETINTERNALNAME_RVA     = 0x391BF0;
constexpr uintptr_t ENEMYDATA_GETNAME_RVA            = 0x383BF0;
constexpr uintptr_t ITEM_INV_ADDITEM_RVA             = 0x4421C0; // AddItem(this, int itemId, bool)
constexpr uintptr_t WEAPON_INV_ADDWEAPON_RVA         = 0x4325E0; // AddWeapon(this, WeaponData*, 0, 0)
constexpr uintptr_t TOME_INV_ADDTOME_RVA             = 0x42F950; // AddTome(this, TomeData*, offer, 0, 0)
constexpr uintptr_t TOMEDATA_GETUPGRADEOFFER_RVA     = 0x391E20; // GetUpgradeOffer(this, 0, 0)
constexpr uintptr_t PLAYER_INV_STATS_OFF             = 0x10;     // PlayerInventory.playerStats (PlayerStatsNew*)
constexpr uintptr_t PLAYER_INV_ITEM_INV_OFF          = 0x20;     // PlayerInventory.itemInventory
constexpr uintptr_t ITEM_INV_GETAMOUNT_RVA           = 0x4427E0; // int ItemInventory.GetAmount(this, int eItem, mi)
constexpr uintptr_t PLAYER_INV_WEAPON_INV_OFF        = 0x28;     // PlayerInventory.weaponInventory
constexpr uintptr_t PLAYER_INV_TOME_INV_OFF          = 0x48;     // PlayerInventory.tomeInventory
constexpr uintptr_t POTATO_DMG_MIN1_MAX               = 0x20;   // float dmgMin1Max (Potato static)
constexpr uintptr_t POTATO_DMG_MIN2_MAX               = 0x24;
constexpr uintptr_t POTATO_DMG_MIN5_MAX               = 0x28;
constexpr uintptr_t POTATO_DMG_MIN10_MAX              = 0x2C;
constexpr uintptr_t POTATO_MAXKILLS1                  = 0x40;   // int maxKillsMinute1
constexpr uintptr_t POTATO_MAXKILLS2                  = 0x44;
constexpr uintptr_t POTATO_MAXKILLS5                  = 0x48;
constexpr uintptr_t POTATO_MAXKILLS10                 = 0x4C;
constexpr uintptr_t TRADER_BUY_RET_RVA               = 0x55F34A; // return addr after ChangeGold call in UpgradeButton::SelectUpgrade (paid shop/trader buys stay paid)
constexpr uintptr_t MICROWAVE_INTERACT_RVA           = 0x4CC180; // bool InteractableMicrowave::Interact(this)
constexpr uintptr_t MICROWAVE_GETINTERACTSTRING_RVA  = 0x4CBF10; // string InteractableMicrowave::GetInteractString(this)

constexpr uintptr_t PLAYER_INV_GOLD_OFF      = 0x68;      // PlayerInventory current gold (float)
constexpr uintptr_t MICROWAVE_GETPRICE_RVA   = 0x4CC0F0;  // InteractableMicrowave::GetPrice -> float (xmm0)
constexpr uintptr_t MICROWAVE_RARITY_FIELD   = 0x80;      // InteractableMicrowave.<rarity> (EItemRarity 0..3)

// Item description tooltips (better descriptions from megabonkinfo.org + microwave hover box)
constexpr uintptr_t TOOLTIP_SETTIP_RVA          = 0x378730; // ToolTip::SetTip(this, string, mi)
constexpr uintptr_t TOOLTIP_HIDETIP_RVA         = 0x36EC40; // ToolTip::HideTip(this, mi)
constexpr uintptr_t INVENTORY_ITEM_SETITEM_RVA  = 0x539550; // InventoryItemPrefabUI::SetItem(this, ItemBase*, mi)
constexpr uintptr_t INVENTORY_ITEM_SETITEM_ID_RVA = 0x539A50; // InventoryItemPrefabUI::SetItem(this, eItem int, mi)
constexpr uintptr_t MICROWAVE_BUTTON_STARTHOVER_RVA = 0x372C10; // MicrowaveItemButton::StartHover(this)
constexpr uintptr_t MICROWAVE_BUTTON_STOPHOVER_RVA  = 0x372690; // MicrowaveItemButton::StopHover(this)
constexpr uintptr_t MICROWAVE_BUTTON_SELECT_RVA     = 0x5511D0; // MicrowaveItemButton::SelectUpgrade(this, mi)
constexpr uintptr_t MICROWAVE_UI_CLOSESCREEN_RVA    = 0x5515D0; // MicrowaveUi::CloseScreen(this, mi)
constexpr uintptr_t MICROWAVE_UI_ONCLOSE_RVA        = 0x351150; // MicrowaveUi::OnClose(this, mi)
constexpr uintptr_t MICROWAVE_UI_OPEN_RVA           = 0x551620; // MicrowaveUi::Open(this, mi)
constexpr uintptr_t MICROWAVE_UI_UPDATE_RVA         = 0x551DA0; // MicrowaveUi::Update(this, mi)
constexpr uintptr_t MICROWAVE_UI_ITEMPREFABS_OFF    = 0x28;     // List<MicrowaveItemButton> spawned buttons
constexpr uintptr_t TOOLTIPOBJECT_TEXT_OFF      = 0x20; // ToolTipObject.text (Il2CppString*)
constexpr uintptr_t INV_ITEM_PREFAB_TOOLTIP_OFF = 0x38; // InventoryItemPrefabUI.toolTipObject (ToolTipObject*)
constexpr uintptr_t MW_BUTTON_ITEMDATA_OFF      = 0x68; // MicrowaveItemButton.itemData (ItemData*)

// Smart auto-upgrade: capture level-up cards and pick the highest-value offer.
constexpr uintptr_t UPGRADE_BUTTON_SETUPGRADE_RVA = 0x55F890; // UpgradeButton.SetUpgrade(this, upgrade, mi)
constexpr uintptr_t UPGRADE_BUTTON_SETITEM_RVA    = 0x55F590; // UpgradeButton.SetItem(this, ItemData*, mi)
constexpr uintptr_t UPGRADE_BUTTON_SELECT_RVA     = 0x55F0A0; // UpgradeButton.SelectUpgrade(this, mi)
constexpr uintptr_t UPGRADE_PICKER_SHUFFLE_RVA    = 0x561870; // UpgradePicker.ShuffleUpgrades(this, encounterType, mi)
constexpr uintptr_t UPGRADE_PICKER_UPDATE_RVA     = 0x561E60; // UpgradePicker.Update(this, mi)
constexpr uintptr_t UPGRADE_PICKER_AUTOSELECT_RVA = 0x560BE0; // UpgradePicker.AutoSelectUpgrade(this, mi)
constexpr uintptr_t ENCOUNTER_WINDOWS_ONLEVELUP_RVA = 0x3E02B0; // EncounterWindows.OnLevelUp(this, level, mi)
constexpr uintptr_t ENCOUNTER_WINDOWS_ADDENCOUNTER_RVA = 0x3DF700; // EncounterWindows.AddEncounter(this, type, mi)
// Instant replacement for the game's built-in auto-select + generic EncounterUi shrine offers.
constexpr uintptr_t INVENTORYUTILITY_GETRANDOMUPGRADES_RVA = 0x420EF0; // List<UpgradeData*> GetRandomUpgrades()
constexpr uintptr_t PLAYERSTATS_GETSTAT_RVA               = 0x42B6A0;  // float PlayerStats.GetStat(EStat)
constexpr uintptr_t RARITY_GETUPGRADEOFFERRARITY_RVA      = 0x42D2C0;  // int Rarity.GetUpgradeOfferRarity(float luck)
constexpr uintptr_t PLAYER_INV_ADDUPGRADE_RVA             = 0x4DFD80;  // PlayerInventory.AddUpgrade(this, upgrade, offer, rarity, mi)
constexpr uintptr_t UPGRADE_IFACE_USAGE_SLOT_RVA          = 0x2FB0920; // interface metadata usage slot
constexpr uintptr_t IL2CPP_IFACE_CALL_RVA                 = 0x2470;    // interface call helper (slot in ecx, iface in rdx, obj in r8)
constexpr uintptr_t IL2CPP_IFACE_CALL1_RVA                = 0x3080;    // interface call helper with int arg (slot ecx, iface rdx, obj r8, arg r9d)
constexpr uintptr_t ENCOUNTER_UI_OPEN_RVA                 = 0x54DB20;  // EncounterUi.Open(this, encounterType, mi)
constexpr uintptr_t ENCOUNTER_UI_UPDATE_RVA               = 0x54D980;  // EncounterUi.Update(this, mi)
constexpr uintptr_t ENCOUNTER_UI_CHOOSEOFFER_RVA          = 0x54D6F0;  // EncounterUi.ChooseOffer(this, index, mi)
constexpr uintptr_t ENCOUNTER_OFFER_GETDESC_RVA           = 0x3DF5B0;  // string EncounterOffer.GetEffectsDescription(this, mi)
constexpr uintptr_t ENCOUNTER_OFFER_CANACCEPT_RVA         = 0x3DF2A0;  // bool EncounterOffer.CanAccept(this, outReason, mi)
constexpr uintptr_t ENCOUNTER_UI_OFFERS_OFF               = 0x58;      // EncounterUi.offers (List<EncounterOffer>)
constexpr uintptr_t ENCOUNTER_OFFER_RARITY_OFF            = 0x10;      // EncounterOffer.rarity (int)
constexpr uintptr_t UPGRADE_BUTTON_PICKER_FIELD   = 0xB8; // UpgradeButton.upgradePicker
constexpr uintptr_t UPGRADE_BUTTON_ISITEM_FIELD   = 0xC8; // UpgradeButton.isItem
constexpr uintptr_t UPGRADE_BUTTON_ITEMDATA_FIELD = 0xD0; // UpgradeButton.itemData (ItemData*)
constexpr uintptr_t UPGRADE_BUTTON_RARITY_FIELD   = 0xD8; // UpgradeButton.rarity (int)
constexpr uintptr_t ITEMDATA_RARITY_OFF           = 0x60; // ItemData.rarity (EItemRarity int)
constexpr uintptr_t UPGRADE_PICKER_ENCOUNTER_FIELD = 0x40; // UpgradePicker.encounterType (0 = level-up)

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
