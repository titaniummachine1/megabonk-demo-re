// Megabonk Demo — in-game D3D11 overlay (Dear ImGui + MinHook)
// Build: native/build.ps1 (MinGW-w64 g++ UCRT). Inject: native/inject.py.
// Unload: F11 in game, or `python native/inject.py --unload`.
//
// Keys: INSERT = show/hide overlay, F1..F8 = trainer hotkeys, F11 = unload & restore.

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "MinHook.h"
#include "megabonk_offsets.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// ---------------------------------------------------------------------------
// extra RVAs not in megabonk_offsets.h yet
// ---------------------------------------------------------------------------
static constexpr uintptr_t DI_UPDATE_RVA = 0x35F240;         // DetectInteractables::Update (main thread)
static constexpr uintptr_t SPHERECOLLIDER_SET_RADIUS_RVA = 0x17C5B60; // SphereCollider::set_radius
static constexpr uintptr_t TIME_SET_TIMESCALE_RVA = 0x176B130;       // UnityEngine.Time::set_timeScale(float in xmm0)
static constexpr uintptr_t DI_VTABLE_INTERACT_PTR = 0x178;   // [klass+0x178] Interact method ptr
static constexpr uintptr_t DI_VTABLE_INTERACT_INFO = 0x180;  // [klass+0x180] Interact MethodInfo*
static constexpr uintptr_t DP_COLLIDER_FIELD = 0x20;         // DetectPickups.collider (SphereCollider*)
static constexpr int       DP_PICKUP_STAT_ID = 0x1D;         // PlayerStats.GetStat(0x1D) = pickup range stat
static constexpr uintptr_t OBJ_CACHED_PTR = 0x10;            // UnityEngine.Object.m_CachedPtr
static constexpr const wchar_t* UNLOAD_EVENT_NAME = L"Local\\MegabonkOverlayUnload";

// auto-freebies (pots / bananarang / magnet shrine / pickup magnet)
static constexpr uintptr_t PHYSICS_OVERLAP_SPHERE_RVA = 0x17BF9B0;     // Physics.OverlapSphere(Vector3 const&, float, int, int)
static constexpr uintptr_t GET_COMPONENT_BASEINTERACTABLE_RVA = 0x4D3DD0; // GameObject.GetComponent<BaseInteractable>() generic body
static constexpr uintptr_t GET_COMPONENT_MI_SLOT_RVA = 0x2143510;     // metadata-usage slot -> MethodInfo* for GetComponent<BaseInteractable>
static constexpr uintptr_t COMPONENT_GET_TRANSFORM_RVA = 0x1757580;    // Component::get_transform
static constexpr uintptr_t COMPONENT_GET_GAMEOBJECT_RVA = 0x1757400;   // Component::get_gameObject
static constexpr uintptr_t TRANSFORM_GET_POSITION_RVA = 0x176EFF0;     // Transform::get_position (sret rcx, this rdx)
static constexpr uintptr_t IL2CPP_INIT_METHOD_RVA = 0x1BAA40;          // il2cpp_codegen_initialize_method(usage_slot*)
static constexpr uintptr_t POT_INTERACT_RVA = 0x361490;                // InteractablePot::Interact
static constexpr uintptr_t BANANARANG_INTERACT_RVA = 0x28A3E0;         // InteractableBananarang::Interact
static constexpr uintptr_t SHRINE_MAGNET_INTERACT_RVA = 0x28C5B0;      // InteractableShrineMagnet::Interact
static constexpr uintptr_t PICKUP_OTSTAY_JB_RVA = 0x291248;            // Pickup::OnTriggerStay: 72 18 (jb +0x18) distance gate for non-XP/gold pickups
static constexpr uintptr_t PICKUP_OTSTAY_JB_TARGET_RVA = 0x291262;     // skip target of that jb (for validation)
static constexpr uintptr_t PICKUP_CODE_CAVE_RVA = Off::PICKUP_CODE_CAVE_RVA;
static constexpr const char* POT_CLASS_NS = "Assets.Scripts.Inventory__Items__Pickups.Interactables";
static constexpr const char* POT_CLASS_STR = "InteractablePot";
static constexpr const char* BANANA_CLASS_STR = "InteractableBananarang";
static constexpr const char* MAGNET_SHRINE_CLASS_STR = "InteractableShrineMagnet";
static constexpr const char* MOAI_CLASS_STR = "InteractableShrineMoai";
static constexpr uintptr_t MOAI_INTERACT_RVA = 0x28C6D0; // InteractableShrineMoai::Interact (grants Moai upgrade encounter 6)
static constexpr float MOAI_SCAN_RADIUS = 5000.0f;       // effectively whole-map ("infinite") range for Moai obelisks
static constexpr const char* CHEST_CLASS_NS = "Assets.Scripts.Inventory__Items__Pickups.Chests";
static constexpr const char* CHEST_CLASS_STR = "InteractableChest";

// Enemy no-clip: same layer pair the game itself toggles for damage i-frames
// (MyPlayer::OnDamage -> IgnoreLayerCollision(Player,Enemy,true); DamageCooldownOver/Spawn -> false).
static constexpr uintptr_t LAYERMASK_NAMETOLAYER_RVA = 0x175D170;   // LayerMask.NameToLayer(string)
static constexpr uintptr_t IGNORE_LAYER_COLLISION_RVA = 0x17BF400;  // Physics.IgnoreLayerCollision(int,int,bool) (r9=MethodInfo*=0)
static constexpr uintptr_t LAYER_PLAYER_LITERAL_SLOT_RVA = 0x21400E8; // 0xa00031c7 -> "Player"
static constexpr uintptr_t LAYER_ENEMY_LITERAL_SLOT_RVA = 0x213D018;  // 0xa0001b91 -> "Enemy"

// chests / encounters / UI auto-pick / damage multiplier
static constexpr uintptr_t TRY_INTERACT_RVA = 0x35F0C0;             // DetectInteractables::TryInteract (E pressed)
static constexpr uintptr_t ADD_ENCOUNTER_RVA = 0x322CF0;            // EncounterWindows::AddEncounter(self, EEncounter)
static constexpr uintptr_t ENEMY_DAMAGE_RVA = 0x306520;             // Enemy::Damage(self, DamageContainer*)
static constexpr uintptr_t CHEST_CAN_AFFORD_RVA = 0x3608F0;         // InteractableChest::CanAfford(self)
static constexpr uintptr_t CHEST_GET_PRICE_RVA = 0x36B300;          // MoneyUtility::GetChestPrice() -> int (no args)
static constexpr uintptr_t CHEST_ON_WINDOW_CLOSE_RVA = 0x360D20;    // InteractableChest::OnChestWindowClose(self)
static constexpr uintptr_t CHEST_TAKE_BUTTON_RVA = 0x2B73E0;        // ChestWindowUi::TakeButton(self) - adds item at +0x68 and RewardFinished
static constexpr uintptr_t GET_RANDOM_CHEST_ITEM_RVA = 0x36A9F0;    // ItemUtility::GetRandomChestItem(chestType ecx, float luck xmm1, mi r8=0)
static constexpr uintptr_t ITEM_INVENTORY_ADD_ITEM_RVA = 0x367960;  // ItemInventory::AddItem(self, itemId edx, r8=0)
static constexpr uintptr_t ITEM_DATA_ID_FIELD = 0x20;               // ItemData.<item> (EItem int)
static constexpr uintptr_t CHEST_TYPE_FIELD = 0x50;                 // InteractableChest.chestType (EChest: 0 Normal, 1 Corrupt, 2 Free)
static constexpr uintptr_t CHEST_OPENING_FIELD = 0x60;              // InteractableChest.opening (bool)
static constexpr uintptr_t ENCOUNTER_WINDOWS_REWARD_FINISHED_RVA = 0x323C20; // RewardFinished(self)
static constexpr uintptr_t ENCOUNTER_UI_CHOOSE_OFFER_RVA = 0x2BB1B0;         // EncounterUi::ChooseOffer(self, int index)
static constexpr uintptr_t ENCOUNTER_OFFER_CAN_ACCEPT_RVA = 0x322940;        // EncounterOffer::CanAccept(self, out string reason)
static constexpr uintptr_t UPGRADE_BUTTON_SELECT_RVA = 0x2CB5D0;             // UpgradeButton::SelectUpgrade(self)
static constexpr uintptr_t GAMEOBJECT_GET_ACTIVE_SELF_RVA = 0x175BFE0;       // GameObject::get_activeSelf(self)
static constexpr uintptr_t UIMANAGER_ENCOUNTER_WINDOWS_FIELD = 0x30;         // UiManager.encounterWindows (EncounterWindows*)
static constexpr uintptr_t EW_LEVELUP_FIELD = 0x20;        // EncounterWindows.levelupScreen (LevelupScreen*)
static constexpr uintptr_t EW_GENERIC_FIELD = 0x28;        // EncounterWindows.genericEncounterWindow (EncounterUi*)
static constexpr uintptr_t EW_CHEST_FIELD = 0x30;          // EncounterWindows.chestWindow (ChestWindowUi*)
static constexpr uintptr_t EW_ACTIVE_FIELD = 0x40;         // EncounterWindows.activeEncounterWindow (BaseEncounterWindow*)
static constexpr uintptr_t LEVELUP_UPGRADEPICKER_FIELD = 0x48; // LevelupScreen.upgradePicker (UpgradePicker*)
static constexpr uintptr_t UPGRADEPICKER_BUTTONS_FIELD = 0x20; // UpgradePicker.buttons (UpgradeButton[]*)
static constexpr uintptr_t ENCOUNTERUI_OFFERS_FIELD = 0x58;    // EncounterUi.offers (EncounterOffer[]*)
static constexpr uintptr_t DAMAGE_CONTAINER_DAMAGE_FIELD = 0x1C; // DamageContainer damage float (Enemy::Damage uses [rdx+0x1c])
static constexpr uintptr_t UPLOAD_SCORE_RVA = 0x324A90;          // Leaderboards::UploadScore(int score ecx)
static constexpr uintptr_t MYTIME_TIME_FIELD = 0x04;             // MyTime static: Time.time
static constexpr uintptr_t MYTIME_RUN_ELAPSED_FIELD = 0x20;      // MyTime static: run elapsed seconds
static constexpr uintptr_t POTATO_LAST_COLLISION_TIME = 0x00;
static constexpr uintptr_t POTATO_FLAGS_FIELD = 0x08;
static constexpr uintptr_t POTATO_TOTAL_DAMAGE_DONE = 0x0C;
static constexpr uintptr_t ENEMY_STATIC_KILL_COUNTER = 0x00;
static const char* SETTINGS_PATH = "overlay_settings.txt";

// ---------------------------------------------------------------------------
// safe memory helpers
// ---------------------------------------------------------------------------
static uintptr_t g_ga = 0;

static bool readable(uintptr_t addr, size_t n = 1) {
    if (!addr) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFF;
    if (p == PAGE_NOACCESS || p == PAGE_GUARD || (mbi.Protect & PAGE_GUARD)) return false;
    uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return addr + n <= end && addr + n > addr;
}

template <typename T>
static inline T rd(uintptr_t a) {
    T v{};
    if (readable(a, sizeof(T))) memcpy(&v, (void*)a, sizeof(T));
    return v;
}

static bool safe_read(uintptr_t a, void* out, size_t n) {
    if (!readable(a, n)) return false;
    memcpy(out, (void*)a, n);
    return true;
}

static bool read_cstr(uintptr_t p, char* out, size_t maxlen) {
    if (!out || maxlen == 0) return false;
    out[0] = 0;
    if (!p) return false;
    for (size_t i = 0; i + 1 < maxlen; i++) {
        if (!readable(p + i, 1)) break;
        char c = *(char*)(p + i);
        out[i] = c;
        if (!c) return true;
    }
    out[maxlen - 1] = 0;
    return out[0] != 0;
}

static bool write_mem(uintptr_t addr, const void* data, size_t n, bool exec = false) {
    if (!addr || !data || !n) return false;
    DWORD old = 0;
    DWORD prot = exec ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
    if (!VirtualProtect((LPVOID)addr, n, prot, &old)) return false;
    memcpy((void*)addr, data, n);
    if (exec) FlushInstructionCache(GetCurrentProcess(), (LPCVOID)addr, n);
    DWORD tmp = 0;
    VirtualProtect((LPVOID)addr, n, old, &tmp);
    return true;
}

static bool klass_name(uintptr_t klass, char* out, size_t maxlen) {
    if (!out || maxlen == 0) return false;
    out[0] = 0;
    if (!klass || !readable(klass + Off::KLASS_NAME_PTR, 8)) return false;
    uintptr_t np = rd<uintptr_t>(klass + Off::KLASS_NAME_PTR);
    return read_cstr(np, out, maxlen) && out[0];
}

static uintptr_t resolve_class(uintptr_t slot_rva, const char* expected) {
    if (!g_ga) return 0;
    uintptr_t k = rd<uintptr_t>(g_ga + slot_rva);
    if (!k) return 0;
    char nm[64];
    if (!klass_name(k, nm, sizeof(nm))) return 0;
    return strcmp(nm, expected) == 0 ? k : 0;
}

template <typename F>
static uintptr_t scan_for_qword(uint64_t needle, F valid, size_t max_region = 0x20000000) {
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi;
    const size_t CHUNK = 8 * 1024 * 1024;
    std::vector<uint8_t> buf;
    while (addr < 0x7FFFFFFFFFFFULL) {
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t base = (uintptr_t)mbi.BaseAddress;
        size_t size = mbi.RegionSize;
        DWORD p = mbi.Protect & 0xFF;
        bool rw = (p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY);
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && rw && size > 0 && size <= max_region) {
            size_t off = 0;
            while (off < size) {
                size_t n = std::min(CHUNK, size - off);
                if (!readable(base + off, n)) break;
                buf.resize(n + 8);
                memcpy(buf.data(), (void*)(base + off), n);
                for (size_t i = 0; i + 8 <= n; i += 8) {
                    if (memcmp(buf.data() + i, &needle, 8) == 0) {
                        uintptr_t cand = base + off + i;
                        if (valid(cand)) return cand;
                    }
                }
                if (n < CHUNK) break;
                off += n;
            }
        }
        addr = base + size;
        if (size == 0) break;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// IL2CPP exported API (instant, no heap scans): class lookup + Time.timeScale
// ---------------------------------------------------------------------------
static bool g_il2cpp_ready = false;
static void* g_cs_image = nullptr;
static void* (*g_il2cpp_class_from_name)(void*, const char*, const char*) = nullptr;
static float (__fastcall* g_getTimeScale)() = nullptr;
static void (__fastcall* g_setTimeScale)(float) = nullptr;

static bool init_il2cpp_api() {
    if (g_il2cpp_ready) return g_cs_image != nullptr;
    g_il2cpp_ready = true;
    HMODULE ga = (HMODULE)g_ga;
    if (!ga) ga = GetModuleHandleW(L"GameAssembly.dll");
    if (!ga) return false;
    auto domain_get = (void* (*)())GetProcAddress(ga, "il2cpp_domain_get");
    auto asm_open = (void* (*)(void*, const char*))GetProcAddress(ga, "il2cpp_domain_assembly_open");
    auto asm_image = (void* (*)(void*))GetProcAddress(ga, "il2cpp_assembly_get_image");
    g_il2cpp_class_from_name = (void* (*)(void*, const char*, const char*))GetProcAddress(ga, "il2cpp_class_from_name");
    auto resolve_icall = (void* (*)(const char*))GetProcAddress(ga, "il2cpp_resolve_icall");
    if (resolve_icall) {
        g_getTimeScale = (float (__fastcall*)())resolve_icall("UnityEngine.Time::get_timeScale");
        g_setTimeScale = (void (__fastcall*)(float))resolve_icall("UnityEngine.Time::set_timeScale");
    }
    if (!domain_get || !asm_open || !asm_image || !g_il2cpp_class_from_name) return false;
    void* dom = domain_get();
    if (!dom) return false;
    void* as = asm_open(dom, "Assembly-CSharp.dll");
    if (!as) return false;
    g_cs_image = asm_image(as);
    return g_cs_image != nullptr;
}

static float read_time_scale() {
    if (g_getTimeScale) return g_getTimeScale();
    return 1.0f;
}

static void write_time_scale(float v) {
    if (g_setTimeScale) { g_setTimeScale(v); return; }
    if (!g_ga) return;
    typedef void (__fastcall *SetTS)(float);
    ((SetTS)(g_ga + TIME_SET_TIMESCALE_RVA))(v);
}

static uintptr_t il2cpp_class(const char* ns, const char* name) {
    if (!init_il2cpp_api() || !g_il2cpp_class_from_name || !g_cs_image) return 0;
    uintptr_t k = (uintptr_t)g_il2cpp_class_from_name(g_cs_image, ns, name);
    if (!k) return 0;
    char nm[64];
    if (!klass_name(k, nm, sizeof(nm)) || strcmp(nm, name) != 0) return 0;
    return k;
}

static bool g_show_menu = true; // declared early: trainer main-thread tick reads it
static float g_saved_timescale = 1.0f; // timeScale before our menu paused the game
static uintptr_t g_chest_opening = 0;  // chest currently being interacted (for AddEncounter hook)
static void* g_di_self = nullptr;      // DetectInteractables instance from Update hook
// background Moai instance scanner (find InteractableShrineMoai anywhere in the heap)
static SRWLOCK g_moai_lock = SRWLOCK_INIT;
static uintptr_t g_moai_cands[16];
static int g_moai_cand_count = 0;
static HANDLE g_moai_stop_evt = nullptr;
static HANDLE g_moai_thread = nullptr;

// ---------------------------------------------------------------------------
// trainer (in-process; settings/tick on render thread, main-thread actions in hook)
// ---------------------------------------------------------------------------
struct Trainer {
    // UI settings
    bool  god_mode = true;
    float speed = 2.0f;
    float interact = 100.0f;
    float pickup = 500.0f;
    bool  skip_chests = true;
    bool  auto_freebies = true;
    bool  pause_on_menu = true;
    int   enemy_cap = 350;   // max live hostile enemies (slider 0..400); 0 = game default (700)
    bool  enemy_noclip = true; // disable Player<->Enemy collision (stay unstuck)
    bool  instant_chests = true;    // skip chest UI/animation: grant item + finish chest instantly
    bool  free_chests = false;      // all chests cost 0 (GetChestPrice=0, CanAfford=true)
    bool  auto_open_chests = false; // auto-open affordable chests in range (best first, instant)
    bool  prefer_best_chest = true; // E prefers best affordable chest (Corrupt > Normal > Free)
    bool  auto_offer_pick = false;  // EncounterUi option menus: random valid offer after 5 s
    bool  auto_upgrade_pick = false; // LevelupScreen upgrades: random active button after 10 s
    bool  auto_moai = true;         // auto-activate all Moai upgrade obelisks anywhere (infinite range)
    float damage_mult = 0.0f;       // number of +10% damage steps (0 = off, 10 = x2.0, applied per hit only as much as needed to kill)
    bool  lb_safe = true;           // leaderboard-safe clamping: keep Potato flags 0 / under thresholds

    // classes
    uintptr_t pm_klass = 0, pmv_klass = 0, ph_klass = 0, potato_klass = 0, di_klass = 0, chest_klass = 0;
    uintptr_t dp_klass = 0;
    uintptr_t pot_klass = 0, banana_klass = 0, magnet_klass = 0, moai_klass = 0;
    uint64_t  last_moai_scan = 0;
    int       moai_activated = 0;
    uintptr_t potato_static = 0;
    uintptr_t my_time_static = 0, enemy_static = 0;
    uintptr_t em_klass = 0, em_static = 0;
    bool      em_orig_saved = false;
    int       em_orig_max = 700;
    int       em_cur = 0, em_eff_max = 0;
    int       layer_player = -1, layer_enemy = -1;
    bool      noclip_active = false;
    // chest / UI automation
    uintptr_t myplayer_klass = 0, ui_klass = 0;
    uintptr_t best_chest = 0;
    uint64_t  best_chest_time = 0;
    uintptr_t ui_active = 0;
    uint64_t  last_ui_action = 0;
    int       ui_attempts = 0;
    uint32_t  rng_state = 0x1234567u;
    int       last_chest_item = -1;
    int       chests_opened = 0;
    bool      settings_loaded = false;
    uint32_t  settings_hash = 0;
    uint64_t  settings_dirty_time = 0;

    // instances
    uintptr_t pm_inst = 0, mv_addr = 0, ph_addr = 0, di_addr = 0;
    uintptr_t dp_addr = 0;

    // speed bookkeeping
    bool  mv_has = false;
    float mv_base[3] = { 0, 0, 0 };
    float mv_written[3] = { 0, 0, 0 };

    // interact bookkeeping
    bool  di_has = false;
    float di_base = 0, di_written = 0;

    // health bookkeeping
    bool    damage_patched = false;
    uint8_t damage_orig = 0;

    // pickup bookkeeping
    bool    pickup_patched = false;
    uint8_t pickup_orig[3][5] = {};
    uint8_t pickup_cave_orig[16] = {};
    float   pickup_code_value = 0;
    float   pickup_applied_value = 0;   // last value pushed via SphereCollider::set_radius
    uintptr_t pickup_applied_collider = 0;

    // chest filter bookkeeping
    bool     chest_patched = false;
    uint8_t  chest_vt_orig[8] = {};
    uint8_t  chest_cave_orig[16] = {};

    // auto freebies bookkeeping (pots / bananarang / magnet shrine / pickup magnet patch)
    bool     auto_magnet_patched = false;
    uint8_t  auto_magnet_orig[2] = {};
    uint64_t last_freebie_scan = 0;
    int      last_freebie_pots = 0;
    uintptr_t freebie_recent[32] = {};
    int      freebie_recent_i = 0;

    // scan throttles
    uint64_t last_ph_scan = 0, last_di_scan = 0, last_chest_scan = 0, last_dp_scan = 0;

    // damage step diagnostics (for live verification)
    uint64_t dmg_hits = 0, dmg_onehit = 0, dmg_boosted = 0;
    double dmg_last_step = 0.0;   // auto mode can exceed int range in extreme final swarm

    char status[768] = "starting...";
    char err[256] = "";

    bool valid_health(uintptr_t a) {
        if (rd<uintptr_t>(a) != ph_klass) return false;
        int hp = rd<int>(a + Off::PH_HP);
        int mx = rd<int>(a + Off::PH_MAX_HP);
        return hp >= 1 && hp <= 100000 && mx >= 1 && mx <= 100000 && hp <= mx;
    }

    bool valid_interact(uintptr_t a) {
        if (rd<uintptr_t>(a) != di_klass) return false;
        if (!rd<uintptr_t>(a + Off::DI_CACHED_PTR)) return false;
        uint32_t mask = rd<uint32_t>(a + Off::DI_LAYER_MASK);
        if (mask != Off::EXPECTED_DI_MASK) return false;
        float r = rd<float>(a + Off::DI_RANGE);
        return r > 0.05f && r < 1e6f;
    }

    bool valid_pickups(uintptr_t a) {
        if (rd<uintptr_t>(a) != dp_klass) return false;
        uintptr_t col = rd<uintptr_t>(a + DP_COLLIDER_FIELD);
        if (!col) return false;
        char nm[64];
        if (!klass_name(rd<uintptr_t>(col), nm, sizeof(nm))) return false;
        if (strcmp(nm, "SphereCollider") != 0) return false;
        return rd<uintptr_t>(col + OBJ_CACHED_PTR) != 0;
    }

    void unpatch_damage() {
        if (!g_ga) return;
        uintptr_t pa = g_ga + Off::DAMAGE_RVA;
        uint8_t cur = rd<uint8_t>(pa);
        if (cur == 0xC3) {
            // Original first byte of PlayerHealth::Damage is 0x48 (REX.W 48 89 5c 24 08 ...).
            // Never restore a saved 0xC3 (leftover from a prior instance) or we'd stay invincible.
            uint8_t orig = (damage_orig && damage_orig != 0xC3) ? damage_orig : 0x48;
            write_mem(pa, &orig, 1, true);
        }
        damage_patched = false;
    }

    void apply_health() {
        if (!ph_addr) return;
        int hp = rd<int>(ph_addr + Off::PH_HP);
        int mx = rd<int>(ph_addr + Off::PH_MAX_HP);
        if (god_mode) {
            if (!damage_patched) {
                uintptr_t pa = g_ga + Off::DAMAGE_RVA;
                uint8_t cur = rd<uint8_t>(pa);
                damage_orig = (cur == 0xC3) ? 0x48 : cur; // known original first byte is 0x48
                uint8_t c3 = 0xC3;
                if (cur != c3) write_mem(pa, &c3, 1, true);
                damage_patched = true;
            }
            if (hp != mx && mx > 0) write_mem(ph_addr + Off::PH_HP, &mx, 4);
        } else {
            unpatch_damage();
        }
    }

    // Enemy cap: clamp EnemyManager.maxNumEnemies (static_fields+0x4, game default 700).
    // BaseSummoner::Tick/AddCredits/CanEarnCredits call EnemyManager::HasMaxEnemies()
    // (numEnemies >= maxNumEnemies) and stop gaining/spending spawn credits at the cap,
    // so spawning halts until the live count drops below it.
    uint32_t settings_signature() {
        uint32_t h = 2166136261u;
        auto mix = [&](const void* p, size_t n) {
            const uint8_t* b = (const uint8_t*)p;
            for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
        };
        mix(&god_mode, 1); mix(&speed, 4); mix(&interact, 4); mix(&pickup, 4);
        mix(&skip_chests, 1); mix(&auto_freebies, 1); mix(&pause_on_menu, 1);
        mix(&enemy_cap, 4); mix(&enemy_noclip, 1); mix(&instant_chests, 1);
        mix(&free_chests, 1);
        mix(&auto_open_chests, 1); mix(&prefer_best_chest, 1);
        mix(&auto_offer_pick, 1); mix(&auto_upgrade_pick, 1); mix(&auto_moai, 1); mix(&damage_mult, 4);
        mix(&lb_safe, 1);
        return h;
    }

    void load_settings() {
        FILE* f = fopen(SETTINGS_PATH, "r");
        if (!f) return;
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char key[64] = {}, val[128] = {};
            if (sscanf(line, "%63[^=]=%127s", key, val) != 2) continue;
            int iv = atoi(val);
            float fv = (float)atof(val);
            if (!strcmp(key, "god_mode")) god_mode = iv != 0;
            else if (!strcmp(key, "speed")) speed = fminf(10.0f, fmaxf(1.0f, fv));
            else if (!strcmp(key, "interact")) interact = fminf(500.0f, fmaxf(1.0f, fv));
            else if (!strcmp(key, "pickup")) pickup = fminf(2000.0f, fmaxf(0.0f, fv));
            else if (!strcmp(key, "skip_chests")) skip_chests = iv != 0;
            else if (!strcmp(key, "auto_freebies")) auto_freebies = iv != 0;
            else if (!strcmp(key, "pause_on_menu")) pause_on_menu = iv != 0;
            else if (!strcmp(key, "enemy_cap")) enemy_cap = iv < 0 ? 0 : (iv > 400 ? 400 : iv);
            else if (!strcmp(key, "enemy_noclip")) enemy_noclip = iv != 0;
            else if (!strcmp(key, "instant_chests")) instant_chests = iv != 0;
            else if (!strcmp(key, "free_chests")) free_chests = iv != 0;
            else if (!strcmp(key, "auto_open_chests")) auto_open_chests = iv != 0;
            else if (!strcmp(key, "prefer_best_chest")) prefer_best_chest = iv != 0;
            else if (!strcmp(key, "auto_offer_pick")) auto_offer_pick = iv != 0;
            else if (!strcmp(key, "auto_upgrade_pick")) auto_upgrade_pick = iv != 0;
            else if (!strcmp(key, "auto_moai")) auto_moai = iv != 0;
            else if (!strcmp(key, "damage_mult")) damage_mult = fminf(10000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "lb_safe")) lb_safe = iv != 0;
        }
        fclose(f);
    }

    void save_settings() {
        FILE* f = fopen(SETTINGS_PATH, "w");
        if (!f) return;
        fprintf(f, "god_mode=%d\nspeed=%.3f\ninteract=%.3f\npickup=%.3f\nskip_chests=%d\nauto_freebies=%d\npause_on_menu=%d\nenemy_cap=%d\nenemy_noclip=%d\ninstant_chests=%d\nfree_chests=%d\nauto_open_chests=%d\nprefer_best_chest=%d\nauto_offer_pick=%d\nauto_upgrade_pick=%d\nauto_moai=%d\ndamage_mult=%.3f\nlb_safe=%d\n",
                god_mode ? 1 : 0, speed, interact, pickup, skip_chests ? 1 : 0, auto_freebies ? 1 : 0,
                pause_on_menu ? 1 : 0, enemy_cap, enemy_noclip ? 1 : 0, instant_chests ? 1 : 0,
                free_chests ? 1 : 0,
                auto_open_chests ? 1 : 0, prefer_best_chest ? 1 : 0, auto_offer_pick ? 1 : 0,
                auto_upgrade_pick ? 1 : 0, auto_moai ? 1 : 0, damage_mult, lb_safe ? 1 : 0);
        fclose(f);
    }

    void apply_enemy_cap() {
        if (!em_klass) em_klass = resolve_class(Off::SLOT_ENEMY_MANAGER, "EnemyManager");
        if (!em_klass) return;
        if (!em_static) {
            em_static = rd<uintptr_t>(em_klass + Off::KLASS_STATIC_FIELDS);
            if (em_static && !em_orig_saved) {
                int v = rd<int>(em_static + Off::EM_STATIC_MAX_ENEMIES);
                if (v > 0 && v <= 100000) em_orig_max = v;
                em_orig_saved = true;
            }
        }
        if (!em_static) return;
        int desired = enemy_cap > 0 ? enemy_cap : em_orig_max;
        if (desired < 1) desired = 1;
        if (desired > 100000) desired = 100000;
        int cur_max = rd<int>(em_static + Off::EM_STATIC_MAX_ENEMIES);
        if (cur_max != desired) write_mem(em_static + Off::EM_STATIC_MAX_ENEMIES, &desired, 4);
        em_eff_max = desired;
        uintptr_t inst = rd<uintptr_t>(em_static + Off::EM_STATIC_INSTANCE);
        em_cur = (inst && rd<uintptr_t>(inst) == em_klass) ? rd<int>(inst + Off::EM_NUM_ENEMIES) : 0;
    }

    // Enemy no-clip: Physics.IgnoreLayerCollision(Player, Enemy, true) — the same call the
    // game makes during damage i-frames (MyPlayer::OnDamage). World collision layers are
    // untouched. With god mode the player never takes damage, so the game never grants
    // i-frames -> enemies physically pin the player; this option keeps them pass-through.
    bool resolve_layer_slot(uintptr_t slot_rva, int* out_layer) {
        uintptr_t slot = g_ga + slot_rva;
        uintptr_t s = rd<uintptr_t>(slot);
        if (s < 0x10000) {
            typedef void (__fastcall *InitMethodFn)(void*);
            ((InitMethodFn)(g_ga + IL2CPP_INIT_METHOD_RVA))((void*)slot);
            s = rd<uintptr_t>(slot);
        }
        if (s < 0x10000) return false;
        typedef int (__fastcall *NameToLayerFn)(void*, void*);
        int layer = ((NameToLayerFn)(g_ga + LAYERMASK_NAMETOLAYER_RVA))((void*)s, nullptr);
        if (layer < 0 || layer > 31) return false;
        *out_layer = layer;
        return true;
    }

    void apply_enemy_noclip() {
        if (layer_player < 0 || layer_enemy < 0) {
            if (layer_player < 0) resolve_layer_slot(LAYER_PLAYER_LITERAL_SLOT_RVA, &layer_player);
            if (layer_enemy < 0) resolve_layer_slot(LAYER_ENEMY_LITERAL_SLOT_RVA, &layer_enemy);
            if (layer_player < 0 || layer_enemy < 0 || layer_player == layer_enemy) return;
        }
        typedef void (__fastcall *IgnoreLayerFn)(int, int, uint8_t, void*);
        auto fn = (IgnoreLayerFn)(g_ga + IGNORE_LAYER_COLLISION_RVA);
        // No-clip only applies while god mode is ON. With god mode OFF, restore Player<->Enemy
        // collision so enemies can actually damage/hit the player (not pseudo-invincible).
        bool want = enemy_noclip && god_mode;
        if (want) {
            fn(layer_player, layer_enemy, 1, nullptr);
            noclip_active = true;
        } else if (noclip_active) {
            fn(layer_player, layer_enemy, 0, nullptr);
            noclip_active = false;
        }
    }

    // ---- chests / encounters / UI automation (main thread only) ----
    bool valid_chest_obj(uintptr_t c) {
        if (!c || !chest_klass || !readable(c, CHEST_OPENING_FIELD + 1)) return false;
        if (rd<uintptr_t>(c) != chest_klass) return false;
        return rd<uintptr_t>(c + OBJ_CACHED_PTR) != 0;
    }

    bool valid_chest(uintptr_t c) {
        return valid_chest_obj(c) && rd<uint8_t>(c + CHEST_OPENING_FIELD) == 0;
    }

    bool chest_can_afford(uintptr_t c) {
        if (free_chests) return true;
        typedef bool (__fastcall *CanAffordFn)(void*, void*);
        return ((CanAffordFn)(g_ga + CHEST_CAN_AFFORD_RVA))((void*)c, nullptr);
    }

    // Corrupt(1) = guaranteed top (Corrupted) rarity; Normal(0) = paid golden chest; Free(2) = free chest.
    int chest_rank(uintptr_t c) {
        int t = rd<int>(c + CHEST_TYPE_FIELD);
        if (t == 1) return 3;
        if (t == 0) return 2;
        if (t == 2) return 1;
        return 0;
    }

    // Instant chest open without ChestWindowUi: replicate ChestWindowUi.OpenButton + TakeButton,
    // then call InteractableChest.OnChestWindowClose to deduct gold / bump price / destroy chest.
    bool instant_open_chest(uintptr_t chest) {
        if (!valid_chest_obj(chest)) return false; // opening=true is already set by Interact at this point
        int ctype = rd<int>(chest + CHEST_TYPE_FIELD);
        if (ctype < 0 || ctype > 2) return false;
        if (!myplayer_klass) myplayer_klass = il2cpp_class("Assets.Scripts.Actors.Player", "MyPlayer");
        if (!myplayer_klass) return false;
        uintptr_t mp_st = rd<uintptr_t>(myplayer_klass + Off::KLASS_STATIC_FIELDS);
        uintptr_t mp = mp_st ? rd<uintptr_t>(mp_st + 0x8) : 0;
        if (!mp || rd<uintptr_t>(mp) != myplayer_klass) return false;
        uintptr_t pinv = rd<uintptr_t>(mp + 0x78); // MyPlayer.playerInventory
        if (!pinv) return false;
        uintptr_t itemInv = rd<uintptr_t>(pinv + 0x20); // PlayerInventory.itemInventory
        if (!itemInv) return false;
        typedef float (__fastcall *GetStatFn)(int, void*);
        float luck = ((GetStatFn)(g_ga + Off::PICKUP_GETSTAT_RVA))(0x1E, nullptr);
        typedef void* (__fastcall *GetChestItemFn)(int, float, void*);
        uintptr_t item = (uintptr_t)((GetChestItemFn)(g_ga + GET_RANDOM_CHEST_ITEM_RVA))(ctype, luck, nullptr);
        if (!item || !readable(item + ITEM_DATA_ID_FIELD, 4)) return false;
        int itemId = rd<int>(item + ITEM_DATA_ID_FIELD);
        if (itemId < 0 || itemId > 10000) return false;
        typedef void (__fastcall *AddItemFn)(void*, int, void*);
        ((AddItemFn)(g_ga + ITEM_INVENTORY_ADD_ITEM_RVA))((void*)itemInv, itemId, nullptr);
        last_chest_item = itemId;
        typedef void (__fastcall *CloseFn)(void*, void*);
        ((CloseFn)(g_ga + CHEST_ON_WINDOW_CLOSE_RVA))((void*)chest, nullptr);
        chests_opened++;
        return true;
    }

    void select_best_chest(void* di_self) {
        if (!prefer_best_chest || !di_self || !best_chest || !chest_klass) return;
        if (GetTickCount64() - best_chest_time > 2000) { best_chest = 0; return; }
        uintptr_t c = best_chest;
        if (!valid_chest(c) || !chest_can_afford(c)) { best_chest = 0; return; }
        uintptr_t cur = rd<uintptr_t>((uintptr_t)di_self + Off::DI_CURRENT_INTERACTABLE);
        if (cur != c) write_mem((uintptr_t)di_self + Off::DI_CURRENT_INTERACTABLE, &c, 8);
    }

    uintptr_t get_encounter_windows() {
        if (!ui_klass) ui_klass = il2cpp_class("", "UiManager");
        if (!ui_klass) return 0;
        uintptr_t st = rd<uintptr_t>(ui_klass + Off::KLASS_STATIC_FIELDS);
        uintptr_t inst = st ? rd<uintptr_t>(st) : 0; // UiManager static_fields[0] = Instance
        if (!inst || rd<uintptr_t>(inst) != ui_klass) return 0;
        return rd<uintptr_t>(inst + UIMANAGER_ENCOUNTER_WINDOWS_FIELD);
    }

    uint32_t next_rand() {
        rng_state = rng_state * 1664525u + 1013904223u;
        return rng_state >> 8;
    }

    void pick_random_offer(uintptr_t ew, uintptr_t ui) {
        uintptr_t offers = rd<uintptr_t>(ui + ENCOUNTERUI_OFFERS_FIELD);
        int len = offers ? rd<int>(offers + 0x18) : 0;
        int cand[64];
        int n = 0;
        if (offers && len > 0 && len <= 64) {
            typedef bool (__fastcall *CanAcceptFn)(void*, void**);
            for (int i = 0; i < len; i++) {
                uintptr_t offer = rd<uintptr_t>(offers + 0x20 + (size_t)i * 8);
                if (!offer) continue;
                uintptr_t reason = 0;
                if (((CanAcceptFn)(g_ga + ENCOUNTER_OFFER_CAN_ACCEPT_RVA))((void*)offer, (void**)&reason))
                    cand[n++] = i;
            }
        }
        if (n > 0) {
            int idx = cand[next_rand() % (uint32_t)n];
            typedef void (__fastcall *ChooseFn)(void*, int, void*);
            ((ChooseFn)(g_ga + ENCOUNTER_UI_CHOOSE_OFFER_RVA))((void*)ui, idx, nullptr);
        } else {
            typedef void (__fastcall *RewardFinishedFn)(void*, void*);
            ((RewardFinishedFn)(g_ga + ENCOUNTER_WINDOWS_REWARD_FINISHED_RVA))((void*)ew, nullptr);
        }
    }

    void pick_random_upgrade(uintptr_t ew, uintptr_t ls) {
        uintptr_t picker = rd<uintptr_t>(ls + LEVELUP_UPGRADEPICKER_FIELD);
        uintptr_t buttons = picker ? rd<uintptr_t>(picker + UPGRADEPICKER_BUTTONS_FIELD) : 0;
        int len = buttons ? rd<int>(buttons + 0x18) : 0;
        uintptr_t cand[32];
        int n = 0;
        if (buttons && len > 0 && len <= 32) {
            typedef void* (__fastcall *GetGOFn)(void*);
            typedef bool (__fastcall *ActiveSelfFn)(void*, void*);
            for (int i = 0; i < len; i++) {
                uintptr_t btn = rd<uintptr_t>(buttons + 0x20 + (size_t)i * 8);
                if (!btn || !rd<uintptr_t>(btn)) continue;
                uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + COMPONENT_GET_GAMEOBJECT_RVA))((void*)btn);
                if (!go) continue;
                if (!((ActiveSelfFn)(g_ga + GAMEOBJECT_GET_ACTIVE_SELF_RVA))((void*)go, nullptr)) continue;
                cand[n++] = btn;
            }
        }
        if (n > 0) {
            uintptr_t btn = cand[next_rand() % (uint32_t)n];
            typedef void (__fastcall *SelectFn)(void*, void*);
            ((SelectFn)(g_ga + UPGRADE_BUTTON_SELECT_RVA))((void*)btn, nullptr);
        } else {
            typedef void (__fastcall *RewardFinishedFn)(void*, void*);
            ((RewardFinishedFn)(g_ga + ENCOUNTER_WINDOWS_REWARD_FINISHED_RVA))((void*)ew, nullptr);
        }
    }

    void auto_ui_tick(uint64_t now) {
        if (!auto_offer_pick && !auto_upgrade_pick) { ui_active = 0; return; }
        uintptr_t ew = get_encounter_windows();
        if (!ew) { ui_active = 0; return; }
        uintptr_t active = rd<uintptr_t>(ew + EW_ACTIVE_FIELD);
        if (!active) { ui_active = 0; return; }
        if (active != ui_active) {
            ui_active = active;
            last_ui_action = now;
            ui_attempts = 0;
        }
        uintptr_t lvl = rd<uintptr_t>(ew + EW_LEVELUP_FIELD);
        uintptr_t gen = rd<uintptr_t>(ew + EW_GENERIC_FIELD);
        uintptr_t chest_win = rd<uintptr_t>(ew + EW_CHEST_FIELD);
        if (active == chest_win && instant_chests) {
            // Recover a chest window opened outside AddEncounter interception (e.g. chest already
            // open when the overlay was injected, or a path that bypassed the hook).
            if (now - last_ui_action >= 300) {
                uintptr_t item = rd<uintptr_t>(active + 0x68);
                if (item && rd<uintptr_t>(item)) {
                    last_ui_action = now;
                    typedef void (__fastcall *TakeChestFn)(void*, void*);
                    ((TakeChestFn)(g_ga + CHEST_TAKE_BUTTON_RVA))((void*)active, nullptr);
                    chests_opened++;
                }
            }
            return;
        }
        if (active == gen && auto_offer_pick) {
            if (now - last_ui_action >= 5000) {
                last_ui_action = now;
                pick_random_offer(ew, active);
            }
        } else if (active == lvl && auto_upgrade_pick) {
            if (now - last_ui_action >= 10000) {
                last_ui_action = now;
                ui_attempts++;
                pick_random_upgrade(ew, active);
                if (ui_attempts >= 3 && rd<uintptr_t>(ew + EW_ACTIVE_FIELD) == active) {
                    typedef void (__fastcall *RewardFinishedFn)(void*, void*);
                    ((RewardFinishedFn)(g_ga + ENCOUNTER_WINDOWS_REWARD_FINISHED_RVA))((void*)ew, nullptr);
                    ui_attempts = 0;
                }
            }
        }
    }

    void apply_speed() {
        if (!mv_addr) return;
        const uintptr_t offs[3] = { Off::PMV_MOVE_SPEED, Off::PMV_MAX_RUN_SPEED, Off::PMV_SLIDE_FORCE };
        float cur[3];
        for (int i = 0; i < 3; i++) cur[i] = rd<float>(mv_addr + offs[i]);
        if (speed <= 1.0001f) {
            if (mv_has) {
                bool dif = false;
                for (int i = 0; i < 3; i++) if (mv_written[i] != mv_base[i]) dif = true;
                if (dif) {
                    for (int i = 0; i < 3; i++) write_mem(mv_addr + offs[i], &mv_base[i], 4);
                    memcpy(mv_written, mv_base, sizeof(mv_base));
                }
            }
            return;
        }
        if (!mv_has) {
            memcpy(mv_base, cur, sizeof(cur));
            memcpy(mv_written, cur, sizeof(cur));
            mv_has = true;
        }
        for (int i = 0; i < 3; i++) {
            float tol = fmaxf(0.01f, fabsf(mv_written[i]) * 0.002f);
            if (fabsf(cur[i] - mv_written[i]) > tol) mv_base[i] = cur[i];
        }
        float tgt[3];
        for (int i = 0; i < 3; i++) tgt[i] = mv_base[i] * speed;
        for (int i = 0; i < 3; i++) {
            float tol = fmaxf(1e-4f, fabsf(tgt[i]) * 1e-6f);
            if (fabsf(cur[i] - tgt[i]) > tol) write_mem(mv_addr + offs[i], &tgt[i], 4);
        }
        memcpy(mv_written, tgt, sizeof(tgt));
    }

    void apply_interact() {
        if (!di_addr) return;
        float cur = rd<float>(di_addr + Off::DI_RANGE);
        if (interact <= 1.0001f) {
            if (di_has && di_written != di_base) {
                write_mem(di_addr + Off::DI_RANGE, &di_base, 4);
                di_written = di_base;
            }
            return;
        }
        if (!di_has) {
            di_base = di_written = cur;
            di_has = true;
        }
        float tol = fmaxf(0.01f, fabsf(di_written) * 0.002f);
        if (fabsf(cur - di_written) > tol) di_base = cur;
        float tgt = fminf(di_base * interact, 50000.0f);
        float dt = fmaxf(1e-4f, fabsf(tgt) * 1e-6f);
        if (fabsf(cur - tgt) > dt) write_mem(di_addr + Off::DI_RANGE, &tgt, 4);
        di_written = tgt;
    }

    static void fill_pickup_code(uint8_t code[16], float radius) {
        memset(code, 0xCC, 16);
        uint32_t bits = 0;
        memcpy(&bits, &radius, 4);
        code[0] = 0xB8;
        memcpy(code + 1, &bits, 4);
        code[5] = 0x66; code[6] = 0x0F; code[7] = 0x6E; code[8] = 0xC0;
        code[9] = 0xC3;
    }

    void unpatch_pickup() {
        if (pickup_patched) {
            for (int i = 0; i < 3; i++) {
                uintptr_t site = g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i];
                write_mem(site, pickup_orig[i], 5, true);
            }
            write_mem(g_ga + Off::PICKUP_CODE_CAVE_RVA, pickup_cave_orig, 16, true);
            pickup_patched = false;
            pickup_code_value = 0;
        }
    }

    void apply_pickup() {
        uintptr_t cave = g_ga + Off::PICKUP_CODE_CAVE_RVA;
        if (pickup <= 0.0f) {
            if (pickup_patched) unpatch_pickup();
            return;
        }
        if (!pickup_patched) {
            uint8_t cc[16];
            if (!safe_read(cave, cc, 16)) return;
            for (int i = 0; i < 16; i++) if (cc[i] != 0xCC) return;
            uint8_t origs[3][5];
            uintptr_t getstat = g_ga + Off::PICKUP_GETSTAT_RVA;
            for (int i = 0; i < 3; i++) {
                uintptr_t site = g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i];
                if (!safe_read(site, origs[i], 5) || origs[i][0] != 0xE8) return;
                int32_t rel = 0;
                memcpy(&rel, origs[i] + 1, 4);
                if ((uintptr_t)((int64_t)site + 5 + rel) != getstat) return;
            }
            uint8_t code[16];
            fill_pickup_code(code, pickup);
            if (!write_mem(cave, code, 16, true)) return;
            for (int i = 0; i < 3; i++) {
                uintptr_t site = g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i];
                uint8_t patch[5];
                patch[0] = 0xE8;
                int32_t rel = (int32_t)(cave - (site + 5));
                memcpy(patch + 1, &rel, 4);
                if (!write_mem(site, patch, 5, true)) return;
            }
            memcpy(pickup_orig, origs, sizeof(origs));
            memcpy(pickup_cave_orig, cc, 16);
            pickup_code_value = pickup;
            pickup_patched = true;
            return;
        }
        if (pickup_code_value != pickup) {
            uint8_t code[16];
            fill_pickup_code(code, pickup);
            if (write_mem(cave, code, 16, true)) pickup_code_value = pickup;
        }
    }

    uintptr_t find_chest_klass() {
        if (chest_klass) return chest_klass;
        uintptr_t K = il2cpp_class(CHEST_CLASS_NS, CHEST_CLASS_STR);
        if (K) {
            uintptr_t expected_vt = g_ga + Off::BASEINTERACTABLE_CANINTERACT_RVA;
            uintptr_t our_cave = g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA;
            uintptr_t slot_vt = rd<uintptr_t>(K + Off::CHEST_VTABLE_CANINTERACT_PTR);
            // accept base CanInteract OR our own cave pointer (leftover patch from a prior overlay instance)
            if (slot_vt == expected_vt || slot_vt == our_cave) chest_klass = K;
        }
        return chest_klass;
    }

    // ---- auto-freebies (pots / bananarang / magnet shrine / all-pickup magnet) ----
    void apply_auto_magnet(bool on) {
        uintptr_t site = g_ga + PICKUP_OTSTAY_JB_RVA;
        if (on) {
            if (auto_magnet_patched) return;
            uint8_t b[2];
            if (!safe_read(site, b, 2)) return;
            if (b[0] != 0x72) return; // expected short jb
            int8_t rel = (int8_t)b[1];
            if ((uintptr_t)((int64_t)site + 2 + rel) != g_ga + PICKUP_OTSTAY_JB_TARGET_RVA) return;
            uint8_t nop[2] = { 0x90, 0x90 };
            if (write_mem(site, nop, 2, true)) {
                auto_magnet_orig[0] = b[0];
                auto_magnet_orig[1] = b[1];
                auto_magnet_patched = true;
            }
        } else if (auto_magnet_patched) {
            write_mem(site, auto_magnet_orig, 2, true);
            auto_magnet_patched = false;
        }
    }

    void resolve_freebie_classes() {
        if (!pot_klass) {
            uintptr_t K = il2cpp_class(POT_CLASS_NS, POT_CLASS_STR);
            if (K && rd<uintptr_t>(K + DI_VTABLE_INTERACT_PTR) == g_ga + POT_INTERACT_RVA) pot_klass = K;
        }
        if (!banana_klass) {
            uintptr_t K = il2cpp_class("", BANANA_CLASS_STR);
            if (K && rd<uintptr_t>(K + DI_VTABLE_INTERACT_PTR) == g_ga + BANANARANG_INTERACT_RVA) banana_klass = K;
        }
        if (!magnet_klass) {
            uintptr_t K = il2cpp_class("", MAGNET_SHRINE_CLASS_STR);
            if (K && rd<uintptr_t>(K + DI_VTABLE_INTERACT_PTR) == g_ga + SHRINE_MAGNET_INTERACT_RVA) magnet_klass = K;
        }
    }

    bool freebie_recent_has(uintptr_t p) const {
        for (int i = 0; i < 32; i++) if (freebie_recent[i] == p) return true;
        return false;
    }
    void freebie_recent_add(uintptr_t p) {
        freebie_recent[freebie_recent_i & 31] = p;
        freebie_recent_i++;
    }

    void auto_freebies_scan(void* di_self, uint64_t now) {
        if (!di_self) return;
        bool want_chests = prefer_best_chest || (auto_open_chests && instant_chests);
        if (!auto_freebies && !want_chests) return;
        if (now - last_freebie_scan < 250) return;
        last_freebie_scan = now;
        if (auto_freebies) resolve_freebie_classes();
        if (want_chests && !chest_klass) find_chest_klass();
        if (!pot_klass && !banana_klass && !magnet_klass && !(want_chests && chest_klass)) return;

        float radius = pickup > 0.0f ? pickup : 15.0f;
        if (want_chests) {
            float di_r = rd<float>((uintptr_t)di_self + Off::DI_RANGE);
            if (di_r > radius) radius = di_r;
        }
        if (radius < 5.0f) radius = 5.0f;
        if (radius > 500.0f) radius = 500.0f;

        typedef void* (__fastcall* GetTransformFn)(void*);
        typedef void (__fastcall* GetPosFn)(void*, void*, void*);
        typedef void* (__fastcall* OverlapFn)(void*, float, int, int);
        typedef void* (__fastcall* GetGOFn)(void*);
        typedef void* (__fastcall* GetCompFn)(void*, void*);
        typedef void (__fastcall* InitMethodFn)(void*);
        typedef bool (__fastcall* InteractFn)(void*, void*);

        void* tr = ((GetTransformFn)(g_ga + COMPONENT_GET_TRANSFORM_RVA))(di_self);
        if (!tr) return;
        float pos[3] = { 0.0f, 0.0f, 0.0f };
        ((GetPosFn)(g_ga + TRANSFORM_GET_POSITION_RVA))(pos, tr, nullptr);

        // MethodInfo* for GameObject.GetComponent<BaseInteractable>() (same slot FixedUpdate lazy-inits)
        uintptr_t mislot = g_ga + GET_COMPONENT_MI_SLOT_RVA;
        uintptr_t mi = rd<uintptr_t>(mislot);
        if (mi < 0x10000) {
            ((InitMethodFn)(g_ga + IL2CPP_INIT_METHOD_RVA))((void*)mislot);
            mi = rd<uintptr_t>(mislot);
        }
        if (mi < 0x10000) return;

        uintptr_t arr = (uintptr_t)((OverlapFn)(g_ga + PHYSICS_OVERLAP_SPHERE_RVA))(pos, radius, Off::EXPECTED_DI_MASK, 0);
        if (!arr || !readable(arr + 0x18, 4)) return;
        int len = rd<int>(arr + 0x18);
        if (len <= 0 || len > 20000) return;

        int pots_done = 0;
        uintptr_t best = 0;
        int best_rank = -1;
        float best_d2 = 1e30f;
        for (int i = 0; i < len; i++) {
            uintptr_t col = rd<uintptr_t>(arr + 0x20 + (size_t)i * 8);
            if (!col) continue;
            uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + COMPONENT_GET_GAMEOBJECT_RVA))((void*)col);
            if (!go) continue;
            uintptr_t comp = (uintptr_t)((GetCompFn)(g_ga + GET_COMPONENT_BASEINTERACTABLE_RVA))((void*)go, (void*)mi);
            if (!comp) continue;
            if (!rd<uintptr_t>(comp + OBJ_CACHED_PTR)) continue;
            uintptr_t k = rd<uintptr_t>(comp);
            if (chest_klass && k == chest_klass) {
                if (!want_chests) continue;
                if (rd<uint8_t>(comp + CHEST_OPENING_FIELD) != 0) continue;
                if (!chest_can_afford(comp)) continue;
                void* ctr = ((GetTransformFn)(g_ga + COMPONENT_GET_TRANSFORM_RVA))((void*)comp);
                if (!ctr) continue;
                float cp[3] = { 0.0f, 0.0f, 0.0f };
                ((GetPosFn)(g_ga + TRANSFORM_GET_POSITION_RVA))(cp, ctr, nullptr);
                float dx = cp[0] - pos[0], dy = cp[1] - pos[1], dz = cp[2] - pos[2];
                float d2 = dx * dx + dy * dy + dz * dz;
                int rk = chest_rank(comp);
                if (rk > best_rank || (rk == best_rank && d2 < best_d2)) {
                    best = comp; best_rank = rk; best_d2 = d2;
                }
                continue;
            }
            if (!auto_freebies) continue;
            bool is_pot = (k && k == pot_klass);
            bool is_banana = (k && k == banana_klass);
            bool is_magnet = (k && k == magnet_klass);
            if (!is_pot && !is_banana && !is_magnet) continue;
            if (is_pot && pots_done >= 4) continue;
            if (freebie_recent_has(comp)) continue;
            freebie_recent_add(comp);
            uintptr_t fn = rd<uintptr_t>(k + DI_VTABLE_INTERACT_PTR);
            uintptr_t info = rd<uintptr_t>(k + DI_VTABLE_INTERACT_INFO);
            if (fn && readable(fn, 4)) {
                ((InteractFn)fn)((void*)comp, (void*)info);
                if (is_pot) pots_done++;
            }
        }
        best_chest = best;
        best_chest_time = now;
        if (auto_open_chests && instant_chests && best) {
            uintptr_t bk = rd<uintptr_t>(best);
            uintptr_t fn = rd<uintptr_t>(bk + DI_VTABLE_INTERACT_PTR);
            uintptr_t info = rd<uintptr_t>(bk + DI_VTABLE_INTERACT_INFO);
            if (fn && readable(fn, 4)) {
                g_chest_opening = best;
                ((InteractFn)fn)((void*)best, (void*)info);
                g_chest_opening = 0;
                best_chest = 0;
            }
        }
        last_freebie_pots = pots_done;
    }

    // Auto-activate InteractableShrineMoai ("Consult the Moai") anywhere on the map.
    // Uses heap candidates found by the background scanner (Physics.OverlapSphere with a huge
    // radius missed Moai whose collider is far/inactive).
    void auto_moai_scan(void* di_self, uint64_t now) {
        (void)di_self;
        if (!auto_moai) return;
        if (now - last_moai_scan < 1200) return;
        last_moai_scan = now;
        if (!moai_klass) {
            uintptr_t K = il2cpp_class("", MOAI_CLASS_STR);
            if (K && rd<uintptr_t>(K + DI_VTABLE_INTERACT_PTR) == g_ga + MOAI_INTERACT_RVA) moai_klass = K;
            if (!moai_klass) return;
        }
        AcquireSRWLockExclusive(&g_moai_lock);
        for (int i = 0; i < g_moai_cand_count; ) {
            uintptr_t c = g_moai_cands[i];
            bool ok = c && readable(c, 0x70) && rd<uintptr_t>(c) == moai_klass &&
                      rd<uint64_t>(c + 8) == 0 && rd<uintptr_t>(c + 0x10) != 0 &&
                      rd<uintptr_t>(c + 0x50) != 0 && rd<uintptr_t>(c + 0x58) != 0 &&
                      rd<uint8_t>(c + 0x60) == 0;
            if (!ok) {
                g_moai_cands[i] = g_moai_cands[--g_moai_cand_count];
                continue;
            }
            typedef bool (__fastcall* InteractFn)(void*, void*);
            uintptr_t fn = rd<uintptr_t>(moai_klass + DI_VTABLE_INTERACT_PTR);
            uintptr_t info = rd<uintptr_t>(moai_klass + DI_VTABLE_INTERACT_INFO);
            if (fn && readable(fn, 4)) {
                ((InteractFn)fn)((void*)c, (void*)info);
                moai_activated++;
            }
            g_moai_cands[i] = g_moai_cands[--g_moai_cand_count];
            break; // one Moai per scan (keeps encounter queue sane)
        }
        ReleaseSRWLockExclusive(&g_moai_lock);
    }

    void unpatch_chests() {
        if (chest_patched && chest_klass) {
            write_mem(chest_klass + Off::CHEST_VTABLE_CANINTERACT_PTR, chest_vt_orig, 8, true);
            write_mem(g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA, chest_cave_orig, 16, true);
        }
        chest_patched = false;
    }

    void apply_chests(uint64_t now) {
        if (!skip_chests) {
            if (chest_patched) unpatch_chests();
            return;
        }
        if (chest_patched) return;
        if (now - last_chest_scan < 2000) return;
        last_chest_scan = now;
        if (!chest_klass) find_chest_klass();
        if (!chest_klass) { snprintf(err, sizeof(err), "InteractableChest class not found yet"); return; }
        uintptr_t cave = g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA;
        uint64_t base_vt = (uint64_t)(g_ga + Off::BASEINTERACTABLE_CANINTERACT_RVA);
        uintptr_t slot = chest_klass + Off::CHEST_VTABLE_CANINTERACT_PTR;
        uint64_t vt = rd<uint64_t>(slot);
        uint8_t code[16];
        memset(code, 0xCC, 16);
        code[0] = 0xE9;
        int32_t rel = (int32_t)((g_ga + Off::CHEST_CANAFFORD_RVA) - (cave + 5));
        memcpy(code + 1, &rel, 4);
        if (vt == (uint64_t)cave) {
            // Already patched (leftover from a prior overlay instance): adopt it with known originals
            // so a later unload/toggle-off restores the chest class cleanly.
            uint8_t cur[16];
            if (!safe_read(cave, cur, 16) || memcmp(cur, code, 16) != 0) {
                snprintf(err, sizeof(err), "chest cave unexpected (already patched?)");
                return;
            }
            memcpy(chest_vt_orig, &base_vt, 8);
            memset(chest_cave_orig, 0xCC, 16);
            chest_patched = true;
            err[0] = 0;
            return;
        }
        if (vt != base_vt) {
            snprintf(err, sizeof(err), "unexpected chest vtable slot");
            return;
        }
        uint8_t cc[16];
        if (!safe_read(cave, cc, 16)) { snprintf(err, sizeof(err), "chest cave unreadable"); return; }
        for (int i = 0; i < 16; i++) if (cc[i] != 0xCC) { snprintf(err, sizeof(err), "chest cave not free"); return; }
        if (!write_mem(cave, code, 16, true)) return;
        uint64_t cv = (uint64_t)cave;
        if (!write_mem(slot, &cv, 8, true)) return;
        memcpy(chest_vt_orig, &base_vt, 8);
        memcpy(chest_cave_orig, cc, 16);
        chest_patched = true;
        err[0] = 0;
    }

    void restore_pickup_collider() {
        if (!pickup_applied_collider) return;
        uintptr_t col = pickup_applied_collider;
        if (rd<uintptr_t>(col + OBJ_CACHED_PTR)) {
            typedef float (__fastcall *GetStatFn)(int, void*);
            float base = ((GetStatFn)(g_ga + Off::PICKUP_GETSTAT_RVA))(DP_PICKUP_STAT_ID, nullptr);
            if (base > 0.0f && base < 1000.0f) {
                typedef void (__fastcall *SetRadiusFn)(void*, float);
                ((SetRadiusFn)(g_ga + SPHERECOLLIDER_SET_RADIUS_RVA))((void*)col, base);
            }
        }
        pickup_applied_collider = 0;
        pickup_applied_value = 0;
    }

    // ---- main-thread actions (called from DetectInteractables::Update hook; only runs during a run) ----
    void main_thread_tick(void* di_self, uint64_t now) {
        if (!g_ga) return;
        // 0) chest filter + enemy no-clip (main thread; Unity physics API safe here)
        apply_chests(now);
        apply_enemy_noclip();
        // 0b) leaderboard-safe safeguards: keep collision timer fresh + clear any stray Potato flags
        if (lb_safe && potato_static) {
            if (my_time_static) {
                float t = rd<float>(my_time_static + MYTIME_TIME_FIELD);
                float last = rd<float>(potato_static + POTATO_LAST_COLLISION_TIME);
                if (t - last > 30.0f) write_mem(potato_static + POTATO_LAST_COLLISION_TIME, &t, 4);
            }
            int flags = rd<int>(potato_static + POTATO_FLAGS_FIELD);
            if (flags != 0) {
                int z = 0;
                write_mem(potato_static + POTATO_FLAGS_FIELD, &z, 4);
            }
        }

        // 1) push pickup radius immediately to DetectPickups' SphereCollider
        if (pickup > 0.0f && pickup_patched) {
            bool need = false;
            uintptr_t col = 0;
            if (dp_addr && valid_pickups(dp_addr)) {
                col = rd<uintptr_t>(dp_addr + DP_COLLIDER_FIELD);
                if (pickup_applied_collider != col || pickup_applied_value != pickup) need = true;
            } else {
                dp_addr = 0;
                if (now - last_dp_scan >= 1500) {
                    last_dp_scan = now;
                    if (!dp_klass) dp_klass = il2cpp_class("", "DetectPickups");
                    if (dp_klass)
                        dp_addr = scan_for_qword((uint64_t)dp_klass, [this](uintptr_t a) { return valid_pickups(a); });
                }
                if (dp_addr) {
                    col = rd<uintptr_t>(dp_addr + DP_COLLIDER_FIELD);
                    if (col && pickup_applied_collider != col) need = true;
                }
            }
            if (need && col) {
                uintptr_t native = rd<uintptr_t>(col + OBJ_CACHED_PTR);
                if (native) {
                    typedef void (__fastcall *SetRadiusFn)(void*, float);
                    SetRadiusFn fn = (SetRadiusFn)(g_ga + SPHERECOLLIDER_SET_RADIUS_RVA);
                    fn((void*)col, pickup);
                    pickup_applied_collider = col;
                    pickup_applied_value = pickup;
                }
            }
        } else if (pickup <= 0.0f && pickup_applied_collider) {
            restore_pickup_collider();
        }

        // 2) auto-freebies / best-chest selection / auto-open chests.
        //    Skipped only while the game itself is paused (e.g. reward window), NOT while the
        //    ImGui overlay menu is open: with pause_on_menu=0 the game keeps running behind it.
        if (di_self && read_time_scale() > 0.0001f &&
            (auto_freebies || prefer_best_chest || (auto_open_chests && instant_chests))) {
            auto_freebies_scan(di_self, now);
            select_best_chest(di_self);
        }
        // 2b) auto-activate Moai upgrade obelisks anywhere on the map (infinite interaction range)
        if (auto_moai && di_self && read_time_scale() > 0.0001f) {
            auto_moai_scan(di_self, now);
        }
        // 3) auto-pick encounter option menus (5 s) and level-up upgrades (10 s).
        //    These windows pause the game via MyTime.Pause(), so this runs regardless of timeScale
        //    and regardless of whether the overlay menu is visible.
        auto_ui_tick(now);
    }

    void shutdown() {
        unpatch_damage();
        unpatch_pickup();
        unpatch_chests();
        apply_auto_magnet(false);
        if (noclip_active && layer_player >= 0 && layer_enemy >= 0 && layer_player != layer_enemy) {
            typedef void (__fastcall *IgnoreLayerFn)(int, int, uint8_t, void*);
            ((IgnoreLayerFn)(g_ga + IGNORE_LAYER_COLLISION_RVA))(layer_player, layer_enemy, 0, nullptr);
            noclip_active = false;
        }
        if (em_static && em_orig_saved) {
            int v = em_orig_max;
            write_mem(em_static + Off::EM_STATIC_MAX_ENEMIES, &v, 4);
        }
        if (mv_has && mv_addr) {
            const uintptr_t offs[3] = { Off::PMV_MOVE_SPEED, Off::PMV_MAX_RUN_SPEED, Off::PMV_SLIDE_FORCE };
            for (int i = 0; i < 3; i++) write_mem(mv_addr + offs[i], &mv_base[i], 4);
            mv_has = false;
        }
        if (di_has && di_addr) {
            write_mem(di_addr + Off::DI_RANGE, &di_base, 4);
            di_has = false;
        }
        if (settings_loaded) { save_settings(); settings_dirty_time = 0; }
        err[0] = 0;
    }

    void tick() {
        if (!settings_loaded) {
            settings_loaded = true;
            load_settings();
            settings_hash = settings_signature();
        }
        if (!g_ga) g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
        if (!g_ga) { snprintf(status, sizeof(status), "GameAssembly.dll not found"); return; }
        uint64_t now = GetTickCount64();

        if (!pm_klass) pm_klass = resolve_class(Off::SLOT_PLAYER_MOVEMENT, "PlayerMovement");
        if (!pmv_klass) pmv_klass = resolve_class(Off::SLOT_PLAYER_MOVEMENT_VALUES, "PlayerMovementValues");
        if (!ph_klass) ph_klass = resolve_class(Off::SLOT_PLAYER_HEALTH, "PlayerHealth");
        if (!potato_klass) {
            potato_klass = resolve_class(Off::SLOT_POTATO, "Potato");
            if (potato_klass) potato_static = rd<uintptr_t>(potato_klass + Off::KLASS_STATIC_FIELDS);
        }
        if (!di_klass) di_klass = resolve_class(Off::SLOT_DETECT_INTERACTABLES, "DetectInteractables");
        if (!my_time_static) {
            uintptr_t k = resolve_class(Off::SLOT_MY_TIME, "MyTime");
            if (k) my_time_static = rd<uintptr_t>(k + Off::KLASS_STATIC_FIELDS);
        }
        if (!enemy_static) {
            uintptr_t k = resolve_class(Off::SLOT_ENEMY, "Enemy");
            if (k) enemy_static = rd<uintptr_t>(k + Off::KLASS_STATIC_FIELDS);
        }

        if (pm_klass && pmv_klass) {
            uintptr_t st = rd<uintptr_t>(pm_klass + Off::KLASS_STATIC_FIELDS);
            uintptr_t inst = st ? rd<uintptr_t>(st + Off::PM_STATIC_INSTANCE) : 0;
            if (!inst || rd<uintptr_t>(inst) != pm_klass) { pm_inst = 0; mv_addr = 0; }
            else {
                uintptr_t mv = rd<uintptr_t>(inst + Off::PM_MOVEMENT_VALUES);
                if (mv && rd<uintptr_t>(mv) == pmv_klass) { pm_inst = inst; mv_addr = mv; }
                else mv_addr = 0;
            }
        }

        // Only scan the heap while an actual run is active (Potato.isRunning).
        // In the main menu / pause screens PlayerHealth and DetectInteractables don't exist;
        // repeated full-heap scans there froze the render thread and tanked FPS.
        bool in_run = potato_static && (rd<uint32_t>(potato_static + Off::POTATO_IS_RUNNING) != 0);

        if (god_mode && ph_klass && (in_run || ph_addr)) {
            if (!ph_addr || !valid_health(ph_addr)) {
                if (in_run && now - last_ph_scan >= 3000) {
                    last_ph_scan = now;
                    ph_addr = scan_for_qword((uint64_t)ph_klass, [this](uintptr_t a) { return valid_health(a); });
                }
            }
        }

        apply_speed();
        apply_enemy_cap();

        if (di_klass && (interact > 1.0001f || di_has) && (in_run || di_addr)) {
            if (!di_addr || !valid_interact(di_addr)) {
                di_addr = 0;
                di_has = false;
                if (in_run && now - last_di_scan >= 3000) {
                    last_di_scan = now;
                    di_addr = scan_for_qword((uint64_t)di_klass, [this](uintptr_t a) { return valid_interact(a); });
                    di_has = false;
                }
            }
        }
        apply_interact();
        apply_pickup();
        apply_auto_magnet(auto_freebies);
        if (ph_addr) apply_health();
        if (!god_mode) unpatch_damage(); // always guarantee Damage is restored when god mode is off

        char hp_s[48] = "hp ?";
        if (ph_addr && valid_health(ph_addr)) {
            int hp = rd<int>(ph_addr + Off::PH_HP);
            int mx = rd<int>(ph_addr + Off::PH_MAX_HP);
            snprintf(hp_s, sizeof(hp_s), "hp %d/%d%s", hp, mx, god_mode ? " [GOD]" : "");
        }
        char sp_s[64] = "speed ?";
        if (mv_addr) {
            float m = rd<float>(mv_addr + Off::PMV_MOVE_SPEED);
            float r = rd<float>(mv_addr + Off::PMV_MAX_RUN_SPEED);
            float sl = rd<float>(mv_addr + Off::PMV_SLIDE_FORCE);
            snprintf(sp_s, sizeof(sp_s), "move %.0f/%.1f/%.0f (x%.1f)", m, r, sl, speed);
        }
        char in_s[64] = "interact ?";
        if (di_addr) {
            float rg = rd<float>(di_addr + Off::DI_RANGE);
            uintptr_t tgt = rd<uintptr_t>(di_addr + Off::DI_CURRENT_INTERACTABLE);
            snprintf(in_s, sizeof(in_s), "interact %.0f (x%.0f)%s", rg, interact, tgt ? " [target]" : "");
        }
        uint32_t flags = 0, running = 0;
        if (potato_static) {
            flags = rd<uint32_t>(potato_static + Off::POTATO_FLAGS);
            running = rd<uint32_t>(potato_static + Off::POTATO_IS_RUNNING);
        }
        char pk_s[64];
        snprintf(pk_s, sizeof(pk_s), "pickup %.0f %s%s", pickup,
                 pickup_patched ? "[on]" : (pickup <= 0 ? "[off]" : "[pending]"),
                 pickup_applied_value == pickup && pickup_applied_collider ? " [live]" : "");
        char step_s[40];
        if (dmg_last_step < 1e12) snprintf(step_s, sizeof(step_s), "%.0f", dmg_last_step);
        else snprintf(step_s, sizeof(step_s), "%.4g", dmg_last_step);
        snprintf(status, sizeof(status),
                 "%s | %s | %s | %s | enemies=%d/%d | noclip=%s | skipchests=%s | freebies=%s | chests=%d | moai=%d | potato=0x%x run=%u | dmg steps=%d%s hits=%llu onehit=%llu boosted=%llu last=%s",
                 hp_s, sp_s, in_s, pk_s, em_cur, em_eff_max,
                 enemy_noclip ? (noclip_active ? "ON" : (god_mode ? "wait" : "off(god off)")) : "off",
                 chest_patched ? "ON" : (skip_chests ? "wait" : "off"),
                 auto_freebies ? (auto_magnet_patched ? "auto" : "auto?") : "off",
                 chests_opened, moai_activated, flags, running,
                 (int)lroundf(damage_mult), (lroundf(damage_mult) >= 10000 ? "(auto)" : ""),
                 (unsigned long long)dmg_hits, (unsigned long long)dmg_onehit,
                 (unsigned long long)dmg_boosted, step_s);
        // persist settings (debounced)
        uint32_t h = settings_signature();
        if (h != settings_hash) { settings_hash = h; settings_dirty_time = now; }
        if (settings_dirty_time && now - settings_dirty_time >= 800) {
            save_settings();
            settings_dirty_time = 0;
        }
    }
};

static Trainer g_trainer;

// Read-only background heap scanner: finds live InteractableShrineMoai components regardless
// of distance/collider state. Validation layout (real spawned Moai):
//   +0x00 klass == moai_klass, +0x08 monitor == 0, +0x10 m_CachedPtr != 0,
//   +0x50 and +0x58 icon/pfx refs != 0, +0x60 done byte == 0.
static bool moai_obj_plausible(uintptr_t c, uintptr_t target) {
    if (!c || !target || !readable(c, 0x70)) return false;
    if (rd<uintptr_t>(c) != target) return false;
    if (rd<uint64_t>(c + 8) != 0) return false;
    if (!rd<uintptr_t>(c + 0x10)) return false;
    if (!rd<uintptr_t>(c + 0x50) || !rd<uintptr_t>(c + 0x58)) return false;
    if (rd<uint8_t>(c + 0x60) != 0) return false;
    return true;
}

static DWORD WINAPI moai_scanner_thread(LPVOID) {
    std::vector<uint8_t> buf;
    while (g_moai_stop_evt && WaitForSingleObject(g_moai_stop_evt, 2500) == WAIT_TIMEOUT) {
        uintptr_t target = g_trainer.moai_klass;
        if (!target || !g_trainer.auto_moai) continue;
        std::vector<uintptr_t> found;
        uintptr_t addr = 0;
        MEMORY_BASIC_INFORMATION mbi;
        const size_t CHUNK = 4 * 1024 * 1024;
        while (addr < 0x7FFFFFFFFFFFULL && found.size() < 16) {
            if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
            uintptr_t base = (uintptr_t)mbi.BaseAddress;
            size_t size = mbi.RegionSize;
            DWORD p = mbi.Protect & 0xFF;
            bool rw = (p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY);
            if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && rw && size > 0 && size <= 0x40000000) {
                size_t off = 0;
                while (off < size && found.size() < 16) {
                    size_t n = std::min(CHUNK, size - off);
                    buf.resize(n);
                    SIZE_T got = 0;
                    if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(base + off), buf.data(), n, &got) || got < 8) break;
                    uint64_t needle = (uint64_t)target;
                    size_t lim = got;
                    for (size_t i = 0; i + 8 <= lim; i += 8) {
                        if (memcmp(buf.data() + i, &needle, 8) == 0) {
                            uintptr_t cand = base + off + i;
                            if (moai_obj_plausible(cand, target)) {
                                bool dup = false;
                                for (auto x : found) if (x == cand) { dup = true; break; }
                                if (!dup) found.push_back(cand);
                                if (found.size() >= 16) break;
                            }
                        }
                    }
                    if (n < CHUNK) break;
                    off += n;
                }
            }
            addr = base + size;
            if (size == 0) break;
        }
        AcquireSRWLockExclusive(&g_moai_lock);
        g_moai_cand_count = (int)found.size();
        for (int i = 0; i < g_moai_cand_count; i++) g_moai_cands[i] = found[i];
        ReleaseSRWLockExclusive(&g_moai_lock);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// D3D11 Present / ResizeBuffers hook + ImGui
// ---------------------------------------------------------------------------
static HMODULE g_hmod = nullptr;
static volatile LONG g_unload_requested = 0;
static volatile LONG g_render_done = 0;
static HANDLE g_render_done_evt = nullptr;
static HANDLE g_ext_unload_evt = nullptr;
static LPVOID g_present_target = nullptr;
static LPVOID g_resize_target = nullptr;
static LPVOID g_diupdate_target = nullptr;
static void* g_diupdate_orig = nullptr;

static bool g_imgui_ready = false;
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static UINT g_rtv_w = 0, g_rtv_h = 0;
static HWND g_hwnd = nullptr;
static WNDPROC g_orig_wndproc = nullptr;
static bool g_insert_prev = false;
static bool g_f11_prev = false;
static bool g_menu_was_open = false;
static int  g_cursor_restore_count = 0;
static bool g_paused_by_menu = false;
static bool g_hotkey_prev[8] = {};

typedef BOOL (WINAPI* PresentFn)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (WINAPI* ResizeBuffersFn)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
typedef void (__fastcall* DIUpdateFn)(void*, void*);
static PresentFn oPresent = nullptr;
static ResizeBuffersFn oResizeBuffers = nullptr;
static DIUpdateFn oDIUpdate = nullptr;

static void request_unload() {
    InterlockedExchange(&g_unload_requested, 1);
}

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_imgui_ready && g_show_menu) {
        if (msg == WM_SETCURSOR) {
            // force the normal arrow cursor while the overlay menu is open;
            // when hidden this branch is skipped so the game restores its own cursor state
            SetCursor(LoadCursorA(nullptr, IDC_ARROW));
            return TRUE;
        }
        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return 1;
    }
    return CallWindowProcW(g_orig_wndproc, hWnd, msg, wParam, lParam);
}

static void create_rtv(IDXGISwapChain* sw) {
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    DXGI_SWAP_CHAIN_DESC sd;
    if (FAILED(sw->GetDesc(&sd))) return;
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(sw->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) && back) {
        D3D11_TEXTURE2D_DESC td;
        back->GetDesc(&td);
        g_rtv_w = td.Width;
        g_rtv_h = td.Height;
        g_dev->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
}

static void draw_menu() {
    ImGui::SetNextWindowPos(ImVec2(40, 60), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(470, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Megabonk Trainer  [INSERT = hide, F11 = unload]", nullptr, ImGuiWindowFlags_AlwaysAutoResize);

    ImGui::TextColored(ImVec4(0.56f, 0.83f, 1.0f, 1.0f), "Megabonk Demo - in-game overlay");
    ImGui::Separator();
    ImGui::Checkbox("God mode / full health", &g_trainer.god_mode);
    int dmg_steps = (int)lroundf(g_trainer.damage_mult);
    if (dmg_steps < 0) dmg_steps = 0;
    if (dmg_steps > 10000) dmg_steps = 10000;
    if (ImGui::SliderInt("Damage boost: +10% steps (0=off, 10000=auto)", &dmg_steps, 0, 10000, "%d steps"))
        g_trainer.damage_mult = (float)dmg_steps;
    ImGui::SameLine();
    if (dmg_steps >= 10000) ImGui::Text("auto: smallest step count that kills (tracks final-swarm HP growth)");
    else ImGui::Text("cap x%.1f (only boosts hits that don't already 1-shot)", 1.0 + 0.1 * dmg_steps);
    ImGui::Checkbox("Leaderboard-safe clamping (keep Potato flags 0)", &g_trainer.lb_safe);
    ImGui::SliderFloat("Movement speed", &g_trainer.speed, 1.0f, 10.0f, "x%.1f");
    ImGui::SliderFloat("Interaction range", &g_trainer.interact, 1.0f, 500.0f, "x%.0f  (%.0f units)");
    ImGui::SliderFloat("Pickup radius (XP crystals / gold)", &g_trainer.pickup, 0.0f, 2000.0f, "%.0f");
    ImGui::SliderInt("Entity cap - hostile enemies (0 = default 700)", &g_trainer.enemy_cap, 0, 400);
    ImGui::Text("Enemies alive now: %d   |   spawn cap: %d%s", g_trainer.em_cur, g_trainer.em_eff_max,
                g_trainer.em_eff_max > 0 && g_trainer.em_cur >= g_trainer.em_eff_max ? "  (spawning paused)" : "");
    ImGui::Checkbox("Enemy no clip (only while god mode is ON)", &g_trainer.enemy_noclip);
    ImGui::Checkbox("Instant chests (no UI, item immediately)", &g_trainer.instant_chests);
    ImGui::Checkbox("Free chests (all chests cost 0)", &g_trainer.free_chests);
    ImGui::Checkbox("Auto-open chests (best affordable first)", &g_trainer.auto_open_chests);
    ImGui::Checkbox("Prefer best affordable chest on E", &g_trainer.prefer_best_chest);
    ImGui::Checkbox("Skip unaffordable chests", &g_trainer.skip_chests);
    if (ImGui::Button("Save settings now")) g_trainer.save_settings();
    ImGui::SameLine();
    ImGui::Text("%s", g_trainer.err[0] ? g_trainer.err : "settings auto-save");
    ImGui::Checkbox("Auto-collect freebies (pots/banana/shrine/powerups)", &g_trainer.auto_freebies);
    ImGui::Checkbox("Auto-pick offers randomly after 5s", &g_trainer.auto_offer_pick);
    ImGui::Checkbox("Auto-pick upgrade after 10s", &g_trainer.auto_upgrade_pick);
    ImGui::Checkbox("Auto-activate Moai upgrade obelisks (infinite range)", &g_trainer.auto_moai);
    ImGui::Checkbox("Pause game while this menu is open", &g_trainer.pause_on_menu);
    ImGui::Separator();
    ImGui::TextWrapped("%s", g_trainer.status);
    if (g_trainer.err[0]) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", g_trainer.err);
    ImGui::TextDisabled("Chest pick order: Corrupt > Normal > Free. E opens preferred affordable chest.");
    ImGui::Text("Chests opened instantly: %d (last item id %d) | chest class %s", g_trainer.chests_opened,
                g_trainer.last_chest_item, g_trainer.chest_klass ? "found" : "NOT FOUND");
    ImGui::TextDisabled("Instant chests grants the random chest item + deducts gold/destroys chest, no UI.");
    ImGui::TextDisabled("Pickup radius is pushed live to the magnet collider.");
    ImGui::End();
}

static HRESULT WINAPI hkResizeBuffers(IDXGISwapChain* sw, UINT bc, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    g_rtv_w = g_rtv_h = 0;
    return oResizeBuffers(sw, bc, w, h, fmt, flags);
}

static HRESULT WINAPI hkPresent(IDXGISwapChain* sw, UINT sync, UINT flags) {
    if (InterlockedCompareExchange(&g_unload_requested, 0, 0) || g_ext_unload_evt && WaitForSingleObject(g_ext_unload_evt, 0) == WAIT_OBJECT_0) {
        if (!g_render_done) {
            // restore everything and shut down ImGui while still inside the render thread
            if (g_paused_by_menu) {
                write_time_scale(g_saved_timescale);
                g_paused_by_menu = false;
            }
            if (g_cursor_restore_count > 0) {
                for (int i = 0; i < g_cursor_restore_count; i++) ShowCursor(FALSE);
                g_cursor_restore_count = 0;
            }
            g_trainer.shutdown();
            if (g_orig_wndproc && g_hwnd) {
                SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_orig_wndproc);
                g_orig_wndproc = nullptr;
            }
            if (g_imgui_ready) {
                ImGui_ImplDX11_Shutdown();
                ImGui_ImplWin32_Shutdown();
                ImGui::DestroyContext();
                g_imgui_ready = false;
            }
            if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
            if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
            if (g_dev) { g_dev->Release(); g_dev = nullptr; }
            HRESULT hr = oPresent(sw, sync, flags);
            InterlockedExchange(&g_render_done, 1);
            if (g_render_done_evt) SetEvent(g_render_done_evt);
            return hr;
        }
        return oPresent(sw, sync, flags);
    }

    if (!g_imgui_ready) {
        if (SUCCEEDED(sw->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) && g_dev) {
            g_dev->GetImmediateContext(&g_ctx);
            DXGI_SWAP_CHAIN_DESC sd;
            if (SUCCEEDED(sw->GetDesc(&sd)) && sd.OutputWindow) {
                g_hwnd = sd.OutputWindow;
                IMGUI_CHECKVERSION();
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.IniFilename = nullptr;
                io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
                ImGui_ImplWin32_Init(g_hwnd);
                ImGui_ImplDX11_Init(g_dev, g_ctx);
                create_rtv(sw);
                g_orig_wndproc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)WndProc);
                g_imgui_ready = true;
            }
        }
        if (!g_imgui_ready) return oPresent(sw, sync, flags);
    }

    DXGI_SWAP_CHAIN_DESC sd;
    if (SUCCEEDED(sw->GetDesc(&sd))) {
        if (!g_rtv || sd.BufferDesc.Width != g_rtv_w || sd.BufferDesc.Height != g_rtv_h) create_rtv(sw);
    }

    // INSERT toggles overlay, F11 unloads
    bool ins = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    if (ins && !g_insert_prev) g_show_menu = !g_show_menu;
    g_insert_prev = ins;
    bool f11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    if (f11 && !g_f11_prev) { g_f11_prev = f11; request_unload(); return oPresent(sw, sync, flags); }
    g_f11_prev = f11;

    // functional hotkeys F1..F8
    const int vks[8] = { VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8 };
    for (int i = 0; i < 8; i++) {
        bool d = (GetAsyncKeyState(vks[i]) & 0x8000) != 0;
        if (d && !g_hotkey_prev[i]) {
            switch (i) {
                case 0: g_trainer.god_mode = !g_trainer.god_mode; break;
                case 1: g_trainer.speed = fminf(10.0f, g_trainer.speed + 0.5f); break;
                case 2: g_trainer.speed = fmaxf(1.0f, g_trainer.speed - 0.5f); break;
                case 3: g_trainer.speed = 2.0f; break;
                case 4: g_trainer.ph_addr = 0; g_trainer.pm_inst = 0; g_trainer.mv_addr = 0; g_trainer.mv_has = false; g_trainer.di_addr = 0; g_trainer.di_has = false; g_trainer.dp_addr = 0; break;
                case 5: g_trainer.interact = (g_trainer.interact > 1.0001f) ? 1.0f : 100.0f; break;
                case 6: g_trainer.pickup = (g_trainer.pickup > 0.0f) ? 0.0f : 500.0f; break;
                case 7: g_trainer.skip_chests = !g_trainer.skip_chests; break;
            }
        }
        g_hotkey_prev[i] = d;
    }

    g_trainer.tick();

    // cursor: force the OS cursor visible only while the overlay menu is open;
    // restore the previous ShowCursor counter exactly when it closes (no double cursor).
    if (g_show_menu != g_menu_was_open) {
        if (g_show_menu) {
            for (int i = 0; i < 32; i++) {
                int r = ShowCursor(TRUE);
                g_cursor_restore_count++;
                if (r >= 0) break;
            }
        } else {
            for (int i = 0; i < g_cursor_restore_count; i++) ShowCursor(FALSE);
            g_cursor_restore_count = 0;
        }
        g_menu_was_open = g_show_menu;
    }
    if (g_show_menu) ClipCursor(nullptr);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::GetIO().MouseDrawCursor = false; // no software cursor -> no doubled cursor
    ImGui::NewFrame();
    if (g_show_menu) draw_menu();
    ImGui::Render();
    if (g_rtv) {
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }
    return oPresent(sw, sync, flags);
}

static LPVOID g_tryinteract_target = nullptr;
static LPVOID g_addencounter_target = nullptr;
static LPVOID g_enemydamage_target = nullptr;
static LPVOID g_getchestprice_target = nullptr;
static LPVOID g_canafford_target = nullptr;
static LPVOID g_uploadscore_target = nullptr;
static void (__fastcall* oTryInteract)(void*, void*) = nullptr;
static void (__fastcall* oAddEncounter)(void*, int, void*) = nullptr;
static void (__fastcall* oEnemyDamage)(void*, void*, void*) = nullptr;
static int (__fastcall* oGetChestPrice)(void*, void*) = nullptr;
static bool (__fastcall* oChestCanAfford)(void*, void*) = nullptr;
static void (__fastcall* oUploadScore)(int, void*) = nullptr;

// Last line of defense: clear Potato flags right before details[] is built for Steam upload
static void __fastcall hkUploadScore(int score, void* method) {
    if (g_trainer.lb_safe && g_trainer.potato_static) {
        int z = 0;
        write_mem(g_trainer.potato_static + POTATO_FLAGS_FIELD, &z, 4);
    }
    if (oUploadScore) oUploadScore(score, method);
}

// Free chests: MoneyUtility::GetChestPrice() -> 0 and InteractableChest::CanAfford() -> true
static int __fastcall hkGetChestPrice(void* a1, void* a2) {
    if (g_trainer.free_chests) return 0;
    return oGetChestPrice ? oGetChestPrice(a1, a2) : 0;
}
static bool __fastcall hkChestCanAfford(void* self, void* method) {
    if (g_trainer.free_chests) return true;
    return oChestCanAfford ? oChestCanAfford(self, method) : false;
}

// E pressed: prefer best affordable chest in interact range
static void __fastcall hkTryInteract(void* self, void* method) {
    if (g_ga && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done)
        g_trainer.select_best_chest(self);
    if (oTryInteract) oTryInteract(self, method);
}

// EncounterWindows::AddEncounter(self, EEncounter): instant chest reward for chest encounters (3/4/5)
static void __fastcall hkAddEncounter(void* self, int encounter, void* method) {
    if (g_ga && g_trainer.instant_chests && encounter >= 3 && encounter <= 5 &&
        !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) {
        if (!g_trainer.chest_klass) g_trainer.find_chest_klass();
        uintptr_t chest = g_chest_opening;
        if (!chest && g_di_self) {
            uintptr_t cur = rd<uintptr_t>((uintptr_t)g_di_self + Off::DI_CURRENT_INTERACTABLE);
            if (cur && g_trainer.valid_chest_obj(cur)) chest = cur;
        }
        if (chest && g_trainer.valid_chest_obj(chest)) {
            if (g_trainer.instant_open_chest(chest)) return; // UI swallowed
        }
    }
    if (oAddEncounter) oAddEncounter(self, encounter, method);
}

// Enemy::Damage(self, DamageContainer*): boost DamageContainer.damage (+0x1c) on entry, restore after.
// Damage boost semantics (+10% steps; slider N = extra +10% bonuses, 0 = off, 10000 = AUTO):
//   - 1x hit already kills: leave damage completely untouched (dmg_onehit); NO 1.5x cap. lb_safe
//     still enforces the early-run Potato 5-minute cap (4.9M safety margin) and KPM kill caps.
//   - 1x hit does not kill: use the smallest k >= 1 with (orig * (1 + 0.1*k)) * extra >= hp.
//     AUTO (slider at 10000) computes k against the CURRENT enemy hp, which tracks the game's
//     exponential final-swarm growth (5^(finalSwarmTimer/60)) without any fixed step ceiling.
//     A lower slider value caps k at N (still non-lethal if N is too small).
//     Step recorded in dmg_last_step; overshoot < 10%.
// lb_safe still clamps to Potato damage-bucket caps (50k/60s, 250k/120s, 5M/300s with margin)
// and blocks lethal hits once the cumulative kill cap for the elapsed bucket is reached.
static void __fastcall hkEnemyDamage(void* self, void* container, void* method) {
    float steps_f = g_trainer.damage_mult;
    bool wrote = false;
    float orig = 0.0f;
    if (container && readable((uintptr_t)container + DAMAGE_CONTAINER_DAMAGE_FIELD, 4)) {
        orig = *(float*)((char*)container + DAMAGE_CONTAINER_DAMAGE_FIELD);
        if (orig > 0.0f && orig < 1e30f) {
            g_trainer.dmg_hits++;
            float extra = 1.0f;
            if (rd<uint8_t>((uintptr_t)self + 0x80) != 0) {
                typedef float (__fastcall *GetStatFn)(int, void*);
                float st = ((GetStatFn)(g_ga + Off::PICKUP_GETSTAT_RVA))(0x17, nullptr);
                if (st > 0.01f && st < 1000.0f) extra = st;
            }
            float hp = rd<float>((uintptr_t)self + 0x84);
            int steps = (int)lroundf(steps_f);
            if (steps < 0) steps = 0;
            if (steps > 10000) steps = 10000;
            bool auto_steps = steps >= 10000; // max slider = auto: no step ceiling, track current HP
            float desired = orig;
            bool wantedLethal = false;
            if (hp > 0.0f && extra > 0.0f) {
                float baseActual = orig * extra; // exact 1x hit as Enemy::Damage applies it
                if (baseActual >= hp) {
                    // 1x already kills: do not boost and do not add an artificial overkill cap.
                    g_trainer.dmg_onehit++;
                    wantedLethal = true;
                } else if (steps > 0) {
                    // Smallest k with (orig * (1 + 0.1*k)) * extra >= hp.
                    double ratio = (double)hp / ((double)orig * (double)extra);
                    double kd = ceil((ratio - 1.0) * 10.0 - 1e-9);
                    if (kd < 1.0) kd = 1.0;
                    if (!auto_steps && kd > (double)steps) kd = (double)steps;
                    double k = kd;
                    float factor;
                    if (k <= 1e11) {
                        auto hitFor = [&](double s) -> float { return (orig * (float)(1.0 + 0.1 * s)) * extra; };
                        int g = 0;
                        while (hitFor(k) < hp && (auto_steps || k < (double)steps) && g++ < 64) k += 1.0;
                        g = 0;
                        while (k > 1.0 && hitFor(k - 1.0) >= hp && g++ < 64) k -= 1.0;
                        if (!auto_steps && k > (double)steps) k = (double)steps;
                        factor = (float)(1.0 + 0.1 * k);
                    } else {
                        // Huge final-swarm HP: float spacing is coarser than one 0.1 step; bump by ulps.
                        factor = (float)(1.0 + 0.1 * k);
                        if (!(factor < 3.0e38f)) factor = 3.0e38f;
                        int g = 0;
                        while ((orig * factor) * extra < hp && (auto_steps || k < (double)steps) && g++ < 64) {
                            if (factor >= 3.3e38f) break;
                            factor = nextafterf(factor, INFINITY);
                        }
                        k = ((double)factor - 1.0) * 10.0;
                    }
                    desired = orig * factor;
                    g_trainer.dmg_last_step = k;
                    if ((desired * extra) >= hp) {
                        wantedLethal = true;
                        g_trainer.dmg_boosted++;
                    }
                }
                // else: steps == 0, 1x hit doesn't kill -> leave untouched.
            }
            float capScaled = desired;
            if (g_trainer.lb_safe && g_trainer.potato_static) {
                float elapsed = g_trainer.my_time_static ? rd<float>(g_trainer.my_time_static + MYTIME_RUN_ELAPSED_FIELD) : 0.0f;
                float winMax = elapsed <= 60.0f ? 50000.0f : elapsed <= 120.0f ? 250000.0f : elapsed <= 300.0f ? 5000000.0f : 0.0f;
                if (winMax > 0.0f) {
                    float total = rd<float>(g_trainer.potato_static + POTATO_TOTAL_DAMAGE_DONE);
                    float margin = fmaxf(500.0f, winMax * 0.02f);
                    float remain = winMax - margin - total;
                    if (remain < 0.0f) remain = 0.0f;
                    float cap = remain / extra;
                    if (capScaled > cap) capScaled = cap;
                }
                if (wantedLethal && hp > 0.0f && capScaled * extra >= hp) {
                    int maxKills = elapsed <= 60.0f ? 500 : elapsed <= 120.0f ? 2000 : elapsed <= 300.0f ? 10000 : elapsed <= 600.0f ? 50000 : 0;
                    if (maxKills > 0 && g_trainer.enemy_static) {
                        int kills = rd<int>(g_trainer.enemy_static + ENEMY_STATIC_KILL_COUNTER);
                        if (kills >= maxKills) {
                            float capLife = (hp - 0.5f) / extra;
                            if (capLife < 0.0f) capLife = 0.0f;
                            if (capScaled > capLife) capScaled = capLife;
                        }
                    }
                }
            }
            if (capScaled < 0.0f) capScaled = 0.0f;
            if (capScaled != orig) {
                *(float*)((char*)container + DAMAGE_CONTAINER_DAMAGE_FIELD) = capScaled;
                wrote = true;
            }
        }
    }
    if (oEnemyDamage) oEnemyDamage(self, container, method);
    if (wrote) *(float*)((char*)container + DAMAGE_CONTAINER_DAMAGE_FIELD) = orig;
}

// main-thread hook on DetectInteractables::Update (RCX = this, RDX = MethodInfo*)
static void __fastcall hkDIUpdate(void* self, void* method) {
    if (g_ga && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) {
        init_il2cpp_api(); // main thread: safe for domain/assembly lookups
        g_di_self = self;
        g_trainer.select_best_chest(self); // prompt/UI before original Update reads it
    }
    if (oDIUpdate) oDIUpdate(self, method);
    if (InterlockedCompareExchange(&g_unload_requested, 0, 0) || g_render_done) return;
    if (!g_ga) return;
    if (g_trainer.pause_on_menu) {
        if (g_show_menu && !g_paused_by_menu) {
            g_saved_timescale = read_time_scale(); // preserve game's own pause state (e.g. chest window)
            write_time_scale(0.0f);
            g_paused_by_menu = true;
        } else if (!g_show_menu && g_paused_by_menu) {
            write_time_scale(g_saved_timescale);
            g_paused_by_menu = false;
        }
    } else if (g_paused_by_menu) {
        write_time_scale(g_saved_timescale);
        g_paused_by_menu = false;
    }
    g_trainer.main_thread_tick(self, GetTickCount64());
}

static DWORD WINAPI unload_watcher(LPVOID) {
    if (g_render_done_evt) WaitForSingleObject(g_render_done_evt, INFINITE);
    else return 0;
    if (g_present_target) MH_DisableHook(g_present_target);
    if (g_resize_target) MH_DisableHook(g_resize_target);
    if (g_diupdate_target) MH_DisableHook(g_diupdate_target);
    if (g_tryinteract_target) MH_DisableHook(g_tryinteract_target);
    if (g_addencounter_target) MH_DisableHook(g_addencounter_target);
    if (g_enemydamage_target) MH_DisableHook(g_enemydamage_target);
    if (g_getchestprice_target) MH_DisableHook(g_getchestprice_target);
    if (g_canafford_target) MH_DisableHook(g_canafford_target);
    if (g_uploadscore_target) MH_DisableHook(g_uploadscore_target);
    if (g_moai_stop_evt) SetEvent(g_moai_stop_evt);
    if (g_moai_thread) {
        WaitForSingleObject(g_moai_thread, 5000);
        CloseHandle(g_moai_thread);
        g_moai_thread = nullptr;
    }
    if (g_moai_stop_evt) { CloseHandle(g_moai_stop_evt); g_moai_stop_evt = nullptr; }
    MH_Uninitialize();
    Sleep(250);
    FreeLibraryAndExitThread(g_hmod, 0);
    return 0;
}

static DWORD WINAPI init_thread(LPVOID) {
    g_ext_unload_evt = CreateEventW(nullptr, TRUE, FALSE, UNLOAD_EVENT_NAME);
    if (g_ext_unload_evt) ResetEvent(g_ext_unload_evt);

    g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    if (!g_ga) return 0;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MbOverlayDummy";
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) return 0;
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = w;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    ID3D11Device* ddev = nullptr;
    ID3D11DeviceContext* dctx = nullptr;
    IDXGISwapChain* dswap = nullptr;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                               D3D11_SDK_VERSION, &sd, &dswap, &ddev, nullptr, &dctx);
    if (FAILED(hr) || !dswap) { DestroyWindow(w); UnregisterClassW(wc.lpszClassName, wc.hInstance); return 0; }
    void** vt = *(void***)dswap;
    g_present_target = vt[8];
    g_resize_target = vt[13];
    dswap->Release();
    if (dctx) dctx->Release();
    if (ddev) ddev->Release();
    DestroyWindow(w);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    if (MH_Initialize() != MH_OK) return 0;
    MH_CreateHook(g_present_target, (LPVOID)&hkPresent, (LPVOID*)&oPresent);
    MH_CreateHook(g_resize_target, (LPVOID)&hkResizeBuffers, (LPVOID*)&oResizeBuffers);
    g_diupdate_target = (LPVOID)(g_ga + DI_UPDATE_RVA);
    MH_CreateHook(g_diupdate_target, (LPVOID)&hkDIUpdate, (LPVOID*)&oDIUpdate);
    g_tryinteract_target = (LPVOID)(g_ga + TRY_INTERACT_RVA);
    MH_CreateHook(g_tryinteract_target, (LPVOID)&hkTryInteract, (LPVOID*)&oTryInteract);
    g_addencounter_target = (LPVOID)(g_ga + ADD_ENCOUNTER_RVA);
    MH_CreateHook(g_addencounter_target, (LPVOID)&hkAddEncounter, (LPVOID*)&oAddEncounter);
    g_enemydamage_target = (LPVOID)(g_ga + ENEMY_DAMAGE_RVA);
    MH_CreateHook(g_enemydamage_target, (LPVOID)&hkEnemyDamage, (LPVOID*)&oEnemyDamage);
    g_getchestprice_target = (LPVOID)(g_ga + CHEST_GET_PRICE_RVA);
    MH_CreateHook(g_getchestprice_target, (LPVOID)&hkGetChestPrice, (LPVOID*)&oGetChestPrice);
    g_canafford_target = (LPVOID)(g_ga + CHEST_CAN_AFFORD_RVA);
    MH_CreateHook(g_canafford_target, (LPVOID)&hkChestCanAfford, (LPVOID*)&oChestCanAfford);
    g_uploadscore_target = (LPVOID)(g_ga + UPLOAD_SCORE_RVA);
    MH_CreateHook(g_uploadscore_target, (LPVOID)&hkUploadScore, (LPVOID*)&oUploadScore);
    MH_EnableHook(MH_ALL_HOOKS);

    g_render_done_evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE uw = CreateThread(nullptr, 0, unload_watcher, nullptr, 0, nullptr);
    if (uw) CloseHandle(uw);
    g_moai_stop_evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_moai_stop_evt) {
        g_moai_thread = CreateThread(nullptr, 0, moai_scanner_thread, nullptr, 0, nullptr);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hmod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hmod = hmod;
        DisableThreadLibraryCalls(hmod);
        HANDLE th = CreateThread(nullptr, 0, init_thread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    return TRUE;
}
