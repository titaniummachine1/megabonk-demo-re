// Megabonk v1.0.69 (full) - in-game D3D11 overlay (Dear ImGui + MinHook)
// Build: native/build_full.ps1 (MinGW-w64 g++). Inject: python native/inject.py native/megabonk_overlay_full.dll
// Unload: F11 in game, or `python native/inject.py --unload`.
//
// Keys: INSERT = show/hide overlay, F11 = unload & restore cheats (no other hotkeys).
// Safety guard (upload kill-switch + Sus anti-snitch) is installed FIRST and intentionally stays
// patched after overlay unload (persists until game restart).

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include <cwchar>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "MinHook.h"
#include "megabonk_offsets_full.h"
#include "megabonk_item_desc.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static const wchar_t* UNLOAD_EVENT_NAME = L"Local\\MegabonkOverlayUnload";

// Settings/log follow the game executable's directory. If that directory is not writable
// (e.g. protected Program Files install), fall back to %LOCALAPPDATA%\MegabonkOverlay\.
static wchar_t g_settings_path_w[MAX_PATH] = {};
static wchar_t g_log_path_w[MAX_PATH] = {};
static bool g_paths_ready = false;

static void build_overlay_paths() {
    if (g_paths_ready) return;
    wchar_t exe[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t dir[MAX_PATH] = {};
    if (n > 0 && n < MAX_PATH) {
        wcsncpy(dir, exe, MAX_PATH - 1);
        dir[MAX_PATH - 1] = 0;
        wchar_t* s1 = wcsrchr(dir, L'\\');
        wchar_t* s2 = wcsrchr(dir, L'/');
        if (s2 && (!s1 || s2 > s1)) s1 = s2;
        if (s1) *s1 = 0;
    }
    auto join_path = [](wchar_t* out, size_t cap, const wchar_t* base, const wchar_t* file) {
        if (cap < 2) return;
        out[0] = 0;
        if (base && base[0]) {
            wcsncpy(out, base, cap - 1);
            out[cap - 1] = 0;
            size_t len = wcslen(out);
            if (len + 1 < cap) { out[len++] = L'\\'; out[len] = 0; }
        }
        size_t len = wcslen(out);
        if (len + 1 < cap) {
            wcsncpy(out + len, file, cap - len - 1);
            out[cap - 1] = 0;
        }
    };
    wchar_t sp[MAX_PATH] = {}, lp[MAX_PATH] = {};
    if (dir[0]) {
        join_path(sp, MAX_PATH, dir, L"overlay_full_settings.txt");
        join_path(lp, MAX_PATH, dir, L"overlay_full_log.txt");
    }
    bool writable = false;
    if (lp[0]) {
        FILE* t = _wfopen(lp, L"a");
        if (t) { writable = true; fclose(t); }
    }
    if (!writable) {
        wchar_t la[MAX_PATH] = {};
        DWORD ln = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
        if (ln > 0 && ln < MAX_PATH) {
            wchar_t fb[MAX_PATH] = {};
            join_path(fb, MAX_PATH, la, L"MegabonkOverlay");
            CreateDirectoryW(fb, nullptr);
            join_path(sp, MAX_PATH, fb, L"overlay_full_settings.txt");
            join_path(lp, MAX_PATH, fb, L"overlay_full_log.txt");
        }
    }
    wcsncpy(g_settings_path_w, sp, MAX_PATH - 1);
    g_settings_path_w[MAX_PATH - 1] = 0;
    wcsncpy(g_log_path_w, lp, MAX_PATH - 1);
    g_log_path_w[MAX_PATH - 1] = 0;
    g_paths_ready = true;
}

// ---------------------------------------------------------------------------
// logging (events + periodic status; append to file)
// ---------------------------------------------------------------------------
static void log_line(const char* fmt, ...) {
    build_overlay_paths();
    FILE* f = g_log_path_w[0] ? _wfopen(g_log_path_w, L"a") : nullptr;
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

// High-resolution millisecond clock for profiling logs (GetTickCount64 has 15.6ms granularity).
static double qpc_ms() {
    static LARGE_INTEGER freq = {};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
}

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

// Direct volatile access for hot paths on game pointers already validated by the engine/hook
// (no VirtualQuery/VirtualProtect syscalls per access).
template <typename T>
static inline T rd_raw(uintptr_t a) { return *(volatile T*)a; }
template <typename T>
static inline void wr_raw(uintptr_t a, T v) { *(volatile T*)a = v; }

// ---------------------------------------------------------------------------
// Crash diagnostics: first-chance VEH that appends registers + stack return
// addresses into the overlay log once, then lets the exception continue.
// ---------------------------------------------------------------------------
static void crash_write(const char* s) {
    build_overlay_paths();
    if (!g_log_path_w[0]) return;
    HANDLE h = CreateFileW(g_log_path_w, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = (DWORD)strlen(s), w = 0;
    WriteFile(h, s, n, &w, nullptr);
    CloseHandle(h);
}

static LONG CALLBACK veh_crash_logger(EXCEPTION_POINTERS* ep) {
    static volatile LONG once = 0;
    DWORD code = ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_IN_PAGE_ERROR && code != 0xC0000409 && code != EXCEPTION_STACK_OVERFLOW)
        return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedCompareExchange(&once, 1, 0) != 0) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = ep->ContextRecord;
    uintptr_t rip = (uintptr_t)c->Rip;
    uintptr_t ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    uintptr_t up = (uintptr_t)GetModuleHandleW(L"UnityPlayer.dll");
    uintptr_t exe = (uintptr_t)GetModuleHandleW(nullptr);
    uintptr_t ov = (uintptr_t)GetModuleHandleW(L"megabonk_overlay_full.dll");
    const char* where = "other";
    uintptr_t off = rip;
    if (ga && rip >= ga && rip < ga + 0x4000000) { where = "GA"; off = rip - ga; }
    else if (up && rip >= up && rip < up + 0x4000000) { where = "UP"; off = rip - up; }
    else if (ov && rip >= ov && rip < ov + 0x4000000) { where = "OV"; off = rip - ov; }
    else if (exe && rip >= exe && rip < exe + 0x4000000) { where = "EXE"; off = rip - exe; }
    ULONG_PTR a0 = ep->ExceptionRecord->NumberParameters > 1 ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
    char buf[900];
    snprintf(buf, sizeof(buf),
        "\n[CRASH] code=0x%08lx rip=0x%llx (%s+0x%llx) fault_addr=0x%llx rsp=0x%llx rbp=0x%llx\n"
        "[CRASH] rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx rsi=0x%llx rdi=0x%llx\n"
        "[CRASH] r8=0x%llx r9=0x%llx r10=0x%llx r11=0x%llx r12=0x%llx r13=0x%llx r14=0x%llx r15=0x%llx\n"
        "[CRASH] ga=0x%llx up=0x%llx exe=0x%llx ov=0x%llx\n",
        (unsigned long)code, (unsigned long long)rip, where, (unsigned long long)off, (unsigned long long)a0,
        (unsigned long long)c->Rsp, (unsigned long long)c->Rbp,
        (unsigned long long)c->Rax, (unsigned long long)c->Rbx, (unsigned long long)c->Rcx, (unsigned long long)c->Rdx,
        (unsigned long long)c->Rsi, (unsigned long long)c->Rdi,
        (unsigned long long)c->R8, (unsigned long long)c->R9, (unsigned long long)c->R10, (unsigned long long)c->R11,
        (unsigned long long)c->R12, (unsigned long long)c->R13, (unsigned long long)c->R14, (unsigned long long)c->R15,
        (unsigned long long)ga, (unsigned long long)up, (unsigned long long)exe, (unsigned long long)ov);
    crash_write(buf);
    uintptr_t sp = (uintptr_t)c->Rsp;
    int emitted = 0;
    for (int i = 0; i < 384 && emitted < 60; i++) {
        uintptr_t a = sp + (size_t)i * 8;
        if (!readable(a, 8)) break;
        uint64_t v = rd<uint64_t>(a);
        const char* m = nullptr;
        uint64_t mo = 0;
        if (ga && v >= ga && v < ga + 0x4000000) { m = "GA"; mo = v - ga; }
        else if (up && v >= up && v < up + 0x4000000) { m = "UP"; mo = v - up; }
        else if (ov && v >= ov && v < ov + 0x4000000) { m = "OV"; mo = v - ov; }
        else if (exe && v >= exe && v < exe + 0x4000000) { m = "EXE"; mo = v - exe; }
        if (m) {
            snprintf(buf, sizeof(buf), "[CRASH] stack[%03d] sp+0x%x = %s+0x%llx\n", i, i * 8, m, (unsigned long long)mo);
            crash_write(buf);
            emitted++;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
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
        bool priv_rw = (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
                        (p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
                         p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) &&
                        size > 0 && size <= max_region);
        if (priv_rw) {
            size_t off = 0;
            while (off + 8 <= size) {
                size_t req = std::min(CHUNK, size - off);
                buf.resize(req);
                // ReadProcessMemory (self) fails gracefully if the region was freed/unmapped
                // concurrently (e.g., stage transition); direct memcpy here crashed the game.
                SIZE_T got = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(base + off), buf.data(), req, &got) || got < 8)
                    break;
                size_t n = (size_t)got;
                for (size_t i = 0; i + 8 <= n; i += 8) {
                    if (memcmp(buf.data() + i, &needle, 8) == 0) {
                        uintptr_t cand = base + off + i;
                        if (valid(cand)) return cand;
                    }
                }
                if (n < CHUNK) break;
                off += n - 8; // 8-byte overlap so objects across a chunk boundary are found
            }
        }
        uintptr_t next = base + size;
        if (next <= addr) break;
        addr = next;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// IL2CPP exported API (class lookup + Time.timeScale). Init-once, thread-safe.
// ---------------------------------------------------------------------------
static bool g_il2cpp_ready = false;
static void* g_cs_image = nullptr;
static void* (*g_il2cpp_class_from_name)(void*, const char*, const char*) = nullptr;
static void* (*g_il2cpp_class_get_field_from_name)(void*, const char*) = nullptr;
static void (*g_il2cpp_field_static_get_value)(void*, void*) = nullptr;
static void* (*g_il2cpp_string_new)(const char*) = nullptr;
static size_t (*g_il2cpp_field_get_offset)(void*) = nullptr;
static void* g_tmp_image = nullptr;
static float (__fastcall* g_getTimeScale)() = nullptr;
static void (__fastcall* g_setTimeScale)(float) = nullptr;
static INIT_ONCE g_il2cpp_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK init_il2cpp_once(PINIT_ONCE, PVOID, PVOID*) {
    HMODULE ga = (HMODULE)g_ga;
    if (!ga) ga = GetModuleHandleW(L"GameAssembly.dll");
    if (!ga) return TRUE;
    auto domain_get = (void* (*)())GetProcAddress(ga, "il2cpp_domain_get");
    auto asm_open = (void* (*)(void*, const char*))GetProcAddress(ga, "il2cpp_domain_assembly_open");
    auto asm_image = (void* (*)(void*))GetProcAddress(ga, "il2cpp_assembly_get_image");
    g_il2cpp_class_from_name = (void* (*)(void*, const char*, const char*))GetProcAddress(ga, "il2cpp_class_from_name");
    g_il2cpp_class_get_field_from_name = (void* (*)(void*, const char*))GetProcAddress(ga, "il2cpp_class_get_field_from_name");
    g_il2cpp_field_static_get_value = (void (*)(void*, void*))GetProcAddress(ga, "il2cpp_field_static_get_value");
    g_il2cpp_string_new = (void* (*)(const char*))GetProcAddress(ga, "il2cpp_string_new");
    g_il2cpp_field_get_offset = (size_t (*)(void*))GetProcAddress(ga, "il2cpp_field_get_offset");
    auto resolve_icall = (void* (*)(const char*))GetProcAddress(ga, "il2cpp_resolve_icall");
    if (resolve_icall) {
        g_getTimeScale = (float (__fastcall*)())resolve_icall("UnityEngine.Time::get_timeScale");
        g_setTimeScale = (void (__fastcall*)(float))resolve_icall("UnityEngine.Time::set_timeScale");
    }
    if (domain_get && asm_open && asm_image && g_il2cpp_class_from_name) {
        void* dom = domain_get();
        if (dom) {
            void* as = asm_open(dom, "Assembly-CSharp.dll");
            if (as) g_cs_image = asm_image(as);
            void* tas = asm_open(dom, "Unity.TextMeshPro.dll");
            if (tas) g_tmp_image = asm_image(tas);
        }
    }
    g_il2cpp_ready = (g_cs_image != nullptr);
    log_line("il2cpp init: ready=%d image=%p tmp=%p class_from_name=%p icall_get=%p icall_set=%p field_api=%p/%p/%p string_new=%p",
             g_il2cpp_ready ? 1 : 0, g_cs_image, g_tmp_image, (void*)g_il2cpp_class_from_name,
             (void*)g_getTimeScale, (void*)g_setTimeScale,
             (void*)g_il2cpp_class_get_field_from_name, (void*)g_il2cpp_field_static_get_value,
             (void*)g_il2cpp_field_get_offset,
             (void*)g_il2cpp_string_new);
    return TRUE;
}

static bool init_il2cpp_api() {
    InitOnceExecuteOnce(&g_il2cpp_once, init_il2cpp_once, nullptr, nullptr);
    return g_il2cpp_ready;
}

static float read_time_scale() {
    if (g_getTimeScale) return g_getTimeScale();
    return 1.0f;
}
static void write_time_scale(float v) {
    if (g_setTimeScale) g_setTimeScale(v);
}

static uintptr_t il2cpp_class(const char* ns, const char* name) {
    if (!init_il2cpp_api() || !g_il2cpp_class_from_name || !g_cs_image) return 0;
    uintptr_t k = (uintptr_t)g_il2cpp_class_from_name(g_cs_image, ns, name);
    if (!k) return 0;
    char nm[64];
    if (!klass_name(k, nm, sizeof(nm)) || strcmp(nm, name) != 0) return 0;
    return k;
}

// ---------------------------------------------------------------------------
// Safety guard (anti-snitch) - installed first, never restored on unload
// ---------------------------------------------------------------------------
struct GuardPatch {
    uintptr_t rva;
    uint8_t patch[3];
    size_t patch_len;
    uint8_t expect[8];
    size_t expect_len;
    const char* name;
};

static const GuardPatch kGuardPatches[] = {
    { Off::UPLOAD_SCORE_RVA,          {0xC3},            1, {0x89,0x4C,0x24,0x08,0x53},       5, "Leaderboards::UploadScore" },
    { Off::LB_SLM_UPLOAD_RVA,         {0xC3},            1, {0x40,0x55,0x56,0x57,0x41},       5, "SLMNew::UploadLeaderboardScore" },
    { Off::LB_QUEUE_UPLOAD_RVA,       {0xC3},            1, {0x40,0x53,0x55,0x56,0x57},       5, "SLMNew::QueueLeaderboardUpload" },
    { Off::LB_CHECK_UPLOAD_QUEUE_RVA, {0xC3},            1, {0x48,0x83,0xEC,0x38,0x80},       5, "SLMNew::CheckUploadQueue" },
    { Off::SUS_CHECKMODS_RVA,         {0x30,0xC0,0xC3},  3, {0x48,0x89,0x4C,0x24,0x08,0x53},  6, "Sus::CheckMods" },
};

static bool g_guard_ok = false;
static char g_guard_msg[384] = "not installed";
static char g_last_guard_log[384] = "";

static void guard_log_state(const char* s) {
    if (strcmp(s, g_last_guard_log) != 0) {
        strncpy(g_last_guard_log, s, sizeof(g_last_guard_log) - 1);
        g_last_guard_log[sizeof(g_last_guard_log) - 1] = 0;
        log_line("guard: %s", s);
    }
}

static volatile LONG g_block_uploads = 1; // 1 = leaderboard upload kill-switch active (default, fail-closed)
static bool g_native_patched = false;
static uintptr_t g_native_addr = 0;
static uint8_t g_native_orig[3] = {};

static bool guard_patches_intact() {
    if (!g_ga) return false;
    bool block = g_block_uploads != 0;
    for (const auto& gp : kGuardPatches) {
        uintptr_t a = g_ga + gp.rva;
        if (!readable(a, gp.patch_len)) return false;
        bool is_sus = (gp.rva == Off::SUS_CHECKMODS_RVA);
        if (is_sus || block) {
            if (memcmp((void*)a, gp.patch, gp.patch_len) != 0) return false;
        } else {
            if (memcmp((void*)a, gp.expect, gp.patch_len) != 0) return false;
        }
    }
    if (g_native_patched && g_native_addr) {
        if (!readable(g_native_addr, 3)) return false;
        if (block) {
            if (memcmp((void*)g_native_addr, "\x31\xC0\xC3", 3) != 0) return false;
        } else {
            if (memcmp((void*)g_native_addr, g_native_orig, 3) != 0) return false;
        }
    }
    return true;
}

// Installs/maintains the guard patches according to g_block_uploads:
//  - anti-snitch Sus::CheckMods -> false is ALWAYS patched;
//  - upload gates are patched (blocked) when g_block_uploads != 0, restored to original bytes
//    (uploads allowed) when 0.
static bool install_guard() {
    if (!g_ga) {
        g_guard_ok = false;
        snprintf(g_guard_msg, sizeof(g_guard_msg), "GameAssembly.dll base missing");
        guard_log_state(g_guard_msg);
        return false;
    }
    bool block = g_block_uploads != 0;
    int uploads = 0, ac = 0;
    for (const auto& gp : kGuardPatches) {
        bool is_sus = (gp.rva == Off::SUS_CHECKMODS_RVA);
        bool want_patch = is_sus || block;
        uintptr_t a = g_ga + gp.rva;
        if (!readable(a, gp.expect_len)) {
            g_guard_ok = false;
            snprintf(g_guard_msg, sizeof(g_guard_msg), "failed: cannot read %s at 0x%llx", gp.name, (unsigned long long)gp.rva);
            guard_log_state(g_guard_msg);
            return false;
        }
        uint8_t cur[8] = {};
        memcpy(cur, (void*)a, gp.patch_len);
        bool is_patched = memcmp(cur, gp.patch, gp.patch_len) == 0;
        if (is_patched && !want_patch) {
            if (!write_mem(a, gp.expect, gp.patch_len, true) || memcmp((void*)a, gp.expect, gp.patch_len) != 0) {
                g_guard_ok = false;
                snprintf(g_guard_msg, sizeof(g_guard_msg), "failed: restore %s failed", gp.name);
                guard_log_state(g_guard_msg);
                return false;
            }
        } else if (!is_patched && want_patch) {
            uint8_t full[8] = {};
            memcpy(full, (void*)a, gp.expect_len);
            if (memcmp(full, gp.expect, gp.expect_len) != 0) {
                g_guard_ok = false;
                snprintf(g_guard_msg, sizeof(g_guard_msg),
                         "failed: unexpected bytes for %s at 0x%llx (got %02x %02x %02x %02x %02x, wrong game build?)",
                         gp.name, (unsigned long long)gp.rva, full[0], full[1], full[2], full[3], full[4]);
                guard_log_state(g_guard_msg);
                return false;
            }
            if (!write_mem(a, gp.patch, gp.patch_len, true) || memcmp((void*)a, gp.patch, gp.patch_len) != 0) {
                g_guard_ok = false;
                snprintf(g_guard_msg, sizeof(g_guard_msg), "failed: write/verify %s failed", gp.name);
                guard_log_state(g_guard_msg);
                return false;
            }
        } else if (!is_patched && !want_patch) {
            // restored state expected: first patch_len bytes must equal original
            if (memcmp((void*)a, gp.expect, gp.patch_len) != 0) {
                g_guard_ok = false;
                snprintf(g_guard_msg, sizeof(g_guard_msg), "failed: unexpected bytes for %s at 0x%llx (wrong game build?)", gp.name, (unsigned long long)gp.rva);
                guard_log_state(g_guard_msg);
                return false;
            }
        }
        if (is_sus) ac++; else uploads++;
    }

    // native steam_api64.dll export backstop (only if stock Valve code; packed emulator skipped)
    const char* native_msg = "steam_api64 export not found";
    HMODULE st = GetModuleHandleW(L"steam_api64.dll");
    if (st) {
        if (!g_native_addr) {
            FARPROC p = GetProcAddress(st, Off::STEAM_UPLOAD_EXPORT);
            if (p) {
                uint8_t code[8] = {};
                bool can_read = readable((uintptr_t)p, 8);
                if (can_read) memcpy(code, (void*)p, 8);
                if (can_read && code[0] == 0x31 && code[1] == 0xC0 && code[2] == 0xC3) {
                    native_msg = "steam upload export already blocked";
                } else if (can_read && (code[0] == 0x48 || code[0] == 0x4C || code[0] == 0x40 ||
                                        code[0] == 0xE9 || code[0] == 0xFF || code[0] == 0x55 ||
                                        code[0] == 0x53)) {
                    if (block) {
                        uint8_t np[3] = {0x31, 0xC0, 0xC3}; // xor eax,eax; ret
                        if (write_mem((uintptr_t)p, np, 3, true) && memcmp((void*)p, np, 3) == 0) {
                            g_native_addr = (uintptr_t)p;
                            memcpy(g_native_orig, code, 3);
                            g_native_patched = true;
                            native_msg = "steam upload export blocked (native)";
                        } else {
                            native_msg = "native export patch failed (game gates active)";
                        }
                    } else {
                        native_msg = "steam upload export left untouched (uploads allowed)";
                    }
                } else {
                    native_msg = "packed/offline steam emulator (not patched, already offline)";
                }
            }
        } else if (g_native_patched && g_native_addr && readable(g_native_addr, 3)) {
            if (block) {
                uint8_t np[3] = {0x31, 0xC0, 0xC3};
                if (memcmp((void*)g_native_addr, np, 3) != 0) write_mem(g_native_addr, np, 3, true);
                native_msg = "steam upload export blocked (native)";
            } else {
                if (memcmp((void*)g_native_addr, g_native_orig, 3) != 0) write_mem(g_native_addr, g_native_orig, 3, true);
                native_msg = "steam upload export restored (uploads allowed)";
            }
        }
    }
    g_guard_ok = true;
    if (block)
        snprintf(g_guard_msg, sizeof(g_guard_msg),
                 "ON (%d upload gates BLOCKED + %d anti-snitch, %s; persists until game restart)", uploads, ac, native_msg);
    else
        snprintf(g_guard_msg, sizeof(g_guard_msg),
                 "ON (uploads ALLOWED by toggle, %d anti-snitch, %s)", ac, native_msg);
    guard_log_state(g_guard_msg);
    return true;
}

// ---------------------------------------------------------------------------
// background scanner: PlayerHealth + DetectPickups instances (full heap scan ~5.5 s each).
// Only scans while a run is active (Potato.isRunning); idle in menus.
// ---------------------------------------------------------------------------
static HANDLE g_scan_stop_evt = nullptr;
static HANDLE g_scan_thread = nullptr;
static volatile uintptr_t g_ph_addr_shared = 0;
static volatile uintptr_t g_dp_addr_shared = 0;
static uintptr_t g_ph_klass_shared = 0;
static uintptr_t g_dp_klass_shared = 0;
static volatile LONG g_run_generation = 0;

static bool valid_ph_for(uintptr_t a, uintptr_t klass) {
    if (!klass || rd<uintptr_t>(a) != klass) return false;
    int hp = rd<int>(a + Off::PH_HP);
    int mx = rd<int>(a + Off::PH_MAX_HP);
    return hp >= 1 && hp <= 100000 && mx >= 1 && mx <= 100000 && hp <= mx;
}

static bool valid_dp_for(uintptr_t a, uintptr_t klass) {
    if (!klass || rd<uintptr_t>(a) != klass) return false;
    uintptr_t col = rd<uintptr_t>(a + Off::DP_COLLIDER_FIELD);
    if (!col) return false;
    // Require the collider to be a UnityEngine.SphereCollider (filters false positives whose
    // +0x20 happens to point at some arbitrary heap object).
    char nm[64];
    if (!klass_name(rd<uintptr_t>(col), nm, sizeof(nm))) return false;
    if (strcmp(nm, "SphereCollider") != 0) return false;
    return rd<uintptr_t>(col + Off::OBJ_CACHED_PTR) != 0;
}

// Monster-drop chest (OpenChest) + ChargeShrine candidate lists shared between scanner and main.
static SRWLOCK g_oc_lock = SRWLOCK_INIT;
static uintptr_t g_oc_cands[64];
static int g_oc_cand_count = 0;
static uintptr_t g_oc_klass_shared = 0;
static volatile LONG g_auto_freebies_on = 1;
static uintptr_t g_cs_cands[128];
static int g_cs_cand_count = 0;
static uintptr_t g_cs_klass_shared = 0;
static volatile LONG g_shrine_charge_on = 1;
// Freebie-scan collider negative cache (direct-mapped; col pointer -> last checked ms).
static uintptr_t g_fb_cache_col[16384] = {};
static uint64_t  g_fb_cache_ts[16384] = {};
static uintptr_t g_chest_cache_col[16384] = {};
static uint64_t  g_chest_cache_ts[16384] = {};
static uintptr_t g_noint_cache_col[16384] = {}; // colliders with no BaseInteractable (skip in Smart E)
static uint64_t  g_noint_cache_ts[16384] = {};
static int g_oc_rr = 0, g_cs_rr = 0;

// Add a candidate pointer to a fixed list under g_oc_lock: dedupe, append until full, then
// round-robin replace so stale entries from earlier runs get recycled.
static void merge_cand(uintptr_t* arr, int& cnt, int max, int& rr, uintptr_t v) {
    for (int i = 0; i < cnt; i++) if (arr[i] == v) return;
    if (cnt < max) { arr[cnt++] = v; return; }
    if (max > 0) { arr[(rr++) % max] = v; }
}

static bool valid_oc_for(uintptr_t a, uintptr_t klass) {
    if (!klass || rd<uintptr_t>(a) != klass) return false;
    if (rd<uint64_t>(a + 8) != 0) return false;                     // monitor
    if (!rd<uintptr_t>(a + Off::OBJ_CACHED_PTR)) return false;      // native object alive
    int ct = rd<int>(a + Off::OPENCHEST_TYPE_FIELD);
    if (ct < 0 || ct > 2) return false;
    if (rd<uint8_t>(a + Off::OPENCHEST_PICKEDUP_FIELD) != 0) return false;
    float ready = rd<float>(a + Off::OPENCHEST_READY_FIELD);
    if (!(ready == ready) || ready < -1.0f || ready > 1e12f) return false;
    return true;
}

static bool valid_cs_for(uintptr_t a, uintptr_t klass) {
    if (!klass || rd<uintptr_t>(a) != klass) return false;
    if (rd<uint64_t>(a + 8) != 0) return false;
    if (!rd<uintptr_t>(a + Off::OBJ_CACHED_PTR)) return false;
    float base = rd<float>(a + Off::CS_CHARGE_TIME_FIELD);
    if (!(base > 0.0f) || base > 1e6f) return false;
    float cur = rd<float>(a + Off::CS_CURRENT_CHARGE_FIELD);
    if (cur == cur && (cur < -0.001f || cur > 1e6f)) return false;
    float prog = rd<float>(a + Off::CS_PROGRESS_FIELD);
    if (!(prog >= 0.0f) || prog > 1.001f) return false;
    if (rd<uint8_t>(a + Off::CS_COMPLETED_FIELD) > 1) return false;
    if (rd<uint8_t>(a + Off::CS_REWARD_GIVEN_FIELD) > 1) return false;
    if (rd<uint8_t>(a + Off::CS_IN_RANGE_FIELD) > 1) return false;
    return true;
}

// One heap sweep collecting matches for two class pointers (OpenChest + ChargeShrine).
template <typename F1, typename F2>
static void scan_heap_two(uint64_t n1, F1 v1, std::vector<uintptr_t>& o1, size_t max1,
                          uint64_t n2, F2 v2, std::vector<uintptr_t>& o2, size_t max2,
                          size_t max_region = 0x20000000) {
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi;
    const size_t CHUNK = 8 * 1024 * 1024;
    std::vector<uint8_t> buf;
    while (addr < 0x7FFFFFFFFFFFULL) {
        bool done1 = !n1 || o1.size() >= max1;
        bool done2 = !n2 || o2.size() >= max2;
        if (done1 && done2) break;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t base = (uintptr_t)mbi.BaseAddress;
        size_t size = mbi.RegionSize;
        DWORD p = mbi.Protect & 0xFF;
        bool priv_rw = (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
                        (p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
                         p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) &&
                        size > 0 && size <= max_region);
        if (priv_rw) {
            size_t off = 0;
            while (off + 8 <= size) {
                if (g_scan_stop_evt && WaitForSingleObject(g_scan_stop_evt, 0) == WAIT_OBJECT_0) return;
                done1 = !n1 || o1.size() >= max1;
                done2 = !n2 || o2.size() >= max2;
                if (done1 && done2) break;
                size_t req = std::min(CHUNK, size - off);
                buf.resize(req);
                // ReadProcessMemory (self) instead of memcpy: a region freed concurrently by a
                // stage transition makes RPM return FALSE instead of faulting in ucrtbase!memmove.
                SIZE_T got = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(base + off), buf.data(), req, &got) || got < 8)
                    break;
                size_t n = (size_t)got;
                for (size_t i = 0; i + 8 <= n; i += 8) {
                    uint64_t q = 0;
                    memcpy(&q, buf.data() + i, 8);
                    uintptr_t cand = base + off + i;
                    if (n1 && !done1 && q == n1 && v1(cand)) {
                        bool dup = false;
                        for (auto x : o1) if (x == cand) { dup = true; break; }
                        if (!dup) o1.push_back(cand);
                        done1 = o1.size() >= max1;
                    }
                    if (n2 && !done2 && q == n2 && v2(cand)) {
                        bool dup = false;
                        for (auto x : o2) if (x == cand) { dup = true; break; }
                        if (!dup) o2.push_back(cand);
                        done2 = o2.size() >= max2;
                    }
                    if (done1 && done2) break;
                }
                if (done1 && done2) break;
                if (n < CHUNK) break;
                off += n - 8;
                Sleep(0); // yield CPU to the game between heap chunks (lowest-priority scanner)
            }
        }
        uintptr_t next = base + size;
        if (next <= addr) break;
        addr = next;
    }
}

static DWORD WINAPI scanner_thread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    bool prev_in_run = false;
    bool run_swept = false;
    while (g_scan_stop_evt && WaitForSingleObject(g_scan_stop_evt, 1000) == WAIT_TIMEOUT) {
        if (!g_ga) continue;
        uintptr_t pst = resolve_class(Off::SLOT_POTATO, "Potato");
        uintptr_t psb = pst ? rd<uintptr_t>(pst + Off::KLASS_STATIC_FIELDS) : 0;
        bool in_run = psb && rd<uint32_t>(psb + Off::POTATO_IS_RUNNING) != 0;
        if (in_run && !prev_in_run) {
            InterlockedExchangePointer((PVOID volatile*)&g_ph_addr_shared, nullptr);
            InterlockedExchangePointer((PVOID volatile*)&g_dp_addr_shared, nullptr);
            run_swept = false; // one fallback sweep per run for instances created before inject/pool
            LONG gen = InterlockedIncrement(&g_run_generation);
            log_line("scanner: run started (generation %ld)", gen);
        } else if (!in_run && prev_in_run) {
            // Keep hook/fallback candidates across runs: pooled instances stay at the same
            // addresses and stale pointers are filtered by valid_oc_for/valid_cs_for.
            log_line("scanner: run ended");
        }
        prev_in_run = in_run;
        if (!in_run) continue;

        if (!g_ph_klass_shared) g_ph_klass_shared = resolve_class(Off::SLOT_PLAYER_HEALTH, "PlayerHealth");
        if (g_ph_klass_shared) {
            uintptr_t ph = (uintptr_t)InterlockedCompareExchangePointer((PVOID volatile*)&g_ph_addr_shared, nullptr, nullptr);
            bool valid = ph && valid_ph_for(ph, g_ph_klass_shared);
            if (ph && !valid) {
                InterlockedExchangePointer((PVOID volatile*)&g_ph_addr_shared, nullptr);
                log_line("scanner: PlayerHealth 0x%llx invalidated, rescanning", (unsigned long long)ph);
                ph = 0;
            }
            if (!valid) {
                uintptr_t k = g_ph_klass_shared;
                uintptr_t found = scan_for_qword((uint64_t)k, [k](uintptr_t a) { return valid_ph_for(a, k); });
                if (found) {
                    InterlockedExchangePointer((PVOID volatile*)&g_ph_addr_shared, (PVOID)found);
                    log_line("scanner: PlayerHealth = 0x%llx", (unsigned long long)found);
                } else {
                    log_line("scanner: PlayerHealth not found");
                }
            }
        }
        if (WaitForSingleObject(g_scan_stop_evt, 0) == WAIT_OBJECT_0) break;

        if (!g_dp_klass_shared) g_dp_klass_shared = il2cpp_class("", "DetectPickups");
        if (g_dp_klass_shared) {
            uintptr_t dp = (uintptr_t)InterlockedCompareExchangePointer((PVOID volatile*)&g_dp_addr_shared, nullptr, nullptr);
            bool valid = dp && valid_dp_for(dp, g_dp_klass_shared);
            if (dp && !valid) {
                InterlockedExchangePointer((PVOID volatile*)&g_dp_addr_shared, nullptr);
                log_line("scanner: DetectPickups 0x%llx invalidated, rescanning", (unsigned long long)dp);
                dp = 0;
            }
            if (!valid) {
                uintptr_t k = g_dp_klass_shared;
                uintptr_t found = scan_for_qword((uint64_t)k, [k](uintptr_t a) { return valid_dp_for(a, k); });
                if (found) {
                    InterlockedExchangePointer((PVOID volatile*)&g_dp_addr_shared, (PVOID)found);
                    log_line("scanner: DetectPickups = 0x%llx", (unsigned long long)found);
                } else {
                    log_line("scanner: DetectPickups not found");
                }
            }
        }
        if (WaitForSingleObject(g_scan_stop_evt, 0) == WAIT_OBJECT_0) break;

        // Monster-drop chest (OpenChest) + ChargeShrine candidates - one throttled heap sweep.
        bool want_oc = InterlockedCompareExchange(&g_auto_freebies_on, 0, 0) != 0;
        bool want_cs = InterlockedCompareExchange(&g_shrine_charge_on, 0, 0) != 0;
        if (want_oc || want_cs) {
            // Awake hooks register new instances. Run the expensive fallback heap sweep at most
            // ONCE per run: repeating it every 15s while a category is empty caused 2+ second
            // full-heap stalls during gameplay (OpenChest candidates can legitimately stay 0
            // until the first monster-drop chest exists).
            if (!run_swept) {
                run_swept = true;
                if (want_oc && !g_oc_klass_shared)
                    g_oc_klass_shared = il2cpp_class(Off::OPENCHEST_CLASS_NS, Off::OPENCHEST_CLASS_NAME);
                if (want_cs && !g_cs_klass_shared)
                    g_cs_klass_shared = il2cpp_class(Off::CHARGESHRINE_CLASS_NS, Off::CHARGESHRINE_CLASS_NAME);
                uintptr_t k_oc = want_oc ? g_oc_klass_shared : 0;
                uintptr_t k_cs = want_cs ? g_cs_klass_shared : 0;
                if (k_oc || k_cs) {
                    std::vector<uintptr_t> found_oc, found_cs;
                    double sw0 = qpc_ms();
                    scan_heap_two((uint64_t)k_oc, [k_oc](uintptr_t a) { return valid_oc_for(a, k_oc); }, found_oc, 64,
                                  (uint64_t)k_cs, [k_cs](uintptr_t a) { return valid_cs_for(a, k_cs); }, found_cs, 128);
                    double swe = qpc_ms() - sw0;
                    if (swe >= 50.0) log_line("scanner: oc/cs fallback heap sweep %.0f ms", swe);
                    AcquireSRWLockExclusive(&g_oc_lock);
                    if (want_oc) for (uintptr_t v : found_oc) merge_cand(g_oc_cands, g_oc_cand_count, 64, g_oc_rr, v);
                    if (want_cs) for (uintptr_t v : found_cs) merge_cand(g_cs_cands, g_cs_cand_count, 128, g_cs_rr, v);
                    ReleaseSRWLockExclusive(&g_oc_lock);
                    static int last_oc_logged = -1, last_cs_logged = -1;
                    if (want_oc && (int)found_oc.size() != last_oc_logged) {
                        last_oc_logged = (int)found_oc.size();
                        log_line("scanner: OpenChest candidates = %d", last_oc_logged);
                    }
                    if (want_cs && (int)found_cs.size() != last_cs_logged) {
                        last_cs_logged = (int)found_cs.size();
                        log_line("scanner: ChargeShrine candidates = %d", last_cs_logged);
                    }
                }
            }
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Powerup spawn request queue: menu buttons run on the render thread, spawning happens on the
// game's main thread inside the DetectInteractables::Update hook (Unity API safe).
// ---------------------------------------------------------------------------
static int g_pu_queue[64];
static volatile LONG g_pu_head = 0;
static volatile LONG g_pu_tail = 0;
static volatile LONG g_in_run_flag = 0;

static void queue_powerup_request(int ePickup) {
    if (!InterlockedCompareExchange(&g_in_run_flag, 0, 0)) {
        log_line("powerup spawn ignored: not in a run");
        return;
    }
    LONG t = InterlockedCompareExchange(&g_pu_tail, 0, 0);
    LONG h = InterlockedCompareExchange(&g_pu_head, 0, 0);
    if (t - h >= 64) return;
    g_pu_queue[t & 63] = ePickup;
    InterlockedIncrement(&g_pu_tail);
    log_line("powerup spawn requested: EPickup %d", ePickup);
}

// ---------------------------------------------------------------------------
// Spawn / Give menu: give request queue (menu render thread -> main thread)
// ---------------------------------------------------------------------------
enum GiveKind { GIVE_ITEM = 1, GIVE_WEAPON = 2, GIVE_TOME = 3 };
struct GiveReq { int kind; void* obj; int id; };
static GiveReq g_give_queue[64];
static SRWLOCK g_spawn_lock = SRWLOCK_INIT; // protects g_trainer.give_* / summon_enemies (main builds, render draws)
static volatile LONG g_die_requested = 0; // main-menu Die button (render thread) -> main thread KillPlayer
static volatile LONG g_give_head = 0;
static volatile LONG g_give_tail = 0;
static void queue_give_request(int kind, void* obj, int id) {
    LONG t = InterlockedCompareExchange(&g_give_tail, 0, 0);
    if (t - InterlockedCompareExchange(&g_give_head, 0, 0) >= 64) return;
    g_give_queue[t & 63] = { kind, obj, id };
    InterlockedIncrement(&g_give_tail);
}

static void il2cpp_str_to_ascii(void* s, char* out, size_t maxn) {
    out[0] = 0;
    if (!s || maxn < 2) return;
    uintptr_t sp = (uintptr_t)s;
    if (!readable(sp + 0x14, 4)) return;
    int len = rd<int>(sp + 0x10);
    if (len < 0 || len > 200) return;
    size_t o = 0;
    for (int i = 0; i < len && o + 1 < maxn; i++) {
        uint16_t c = rd<uint16_t>(sp + 0x14 + (uintptr_t)i * 2);
        out[o++] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    out[o] = 0;
}

// ---------------------------------------------------------------------------
// Trainer state
// ---------------------------------------------------------------------------
static void (__fastcall* oTryInteract)(void*, void*) = nullptr; // original DetectInteractables::TryInteract

// Last player-interact Physics.OverlapSphere result captured from the game's own
// DetectInteractables.FixedUpdate (hook) and reused by auto-collect / Smart E / auto-chest scans.
static std::vector<uintptr_t> g_game_scan_cols;
static uint64_t g_game_scan_ms = 0;
static float    g_game_scan_radius = 0.0f;
static uint32_t g_game_scan_mask = 0;
static volatile LONG g_our_overlap_guard = 0;
static void* (__fastcall* oOverlapSphere)(void*, float, int, int) = nullptr;
static LPVOID g_overlap_target = nullptr;

struct Trainer {
    bool  god_mode = true;
    float speed = 2.0f;
    float interact = 100.0f;
    float pickup = 500.0f;
    bool  pause_on_menu = false;
    bool  auto_freebies = true;   // auto-collect free interactables (pots, shrines, keys, ...)
    bool  enemy_noclip = true;    // disable Player<->Enemy collision (enemies don't push/hit by contact)
    bool  shrine_charge = true;   // every ChargeShrine thinks the player is in range (auto-charges)
    bool  smart_interact = true;  // E priority: free -> affordable paid best->worst -> traders last
    float damage_mult = 10000.0f; // number of +10% damage steps (0 = off, 10000 = AUTO: min steps to kill)
    bool  perma_stonks = true;    // keep the Stonks powerup effect active permanently
    bool  bunnyhop = true;        // holding Space jumps again as soon as possible after landing
    bool  free_chests = false;    // chests cost 0 gold (price display 0, no gold deducted on purchase)
    bool  free_interactions = true; // all gold costs 0 (summons, microwaves, shrines, level-up banish/refresh/skip, chests); trader buys stay paid
    bool  auto_chests = true;     // auto-open affordable chests in range, best quality (corrupt>ghost>normal, free first) to worst
    bool  block_uploads = true;   // leaderboard upload kill-switch toggle (default ON = never submit; OFF = allow normal uploads, anti-snitch stays)
    bool  spoofer = true;         // make uploaded data believable: natural Difficulty/Luck stats (sliders only affect gameplay consumers), clean Potato telemetry/flags
    int   max_enemies = 0;        // 0 = natural cap from EnemyManager::GetNumMaxEnemies; 1..1000 = direct cap override (independent of difficulty)
    bool  better_item_desc = true;  // pause-menu item tooltips show accurate megabonkinfo.org description + scaling
    bool  microwave_item_desc = true; // hovering microwave shop items shows the item info box (same game ToolTip)
    bool  smart_auto_upgrade = true; // override game auto-select (threshold setting) with smart instant policy
    bool  auto_shrine_upgrade = true; // auto-pick best Moai/obelisk item and 3-option shrine/encounter offer
    bool  auto_microwave = true; // auto-pick best offered item in microwave shop (uses curated item values)

    // classes
    uintptr_t pm_klass = 0, pmv_klass = 0, ph_klass = 0, potato_klass = 0, di_klass = 0, chest_klass = 0, dp_klass = 0;
    uintptr_t potato_static = 0;
    uint64_t last_chest_class_scan = 0;

    // auto-collect freebies classes + bookkeeping
    uintptr_t fb_pot = 0, fb_banana = 0, fb_magnet = 0, fb_moai = 0, fb_tumble = 0;
    uintptr_t fb_gift = 0, fb_cagekey = 0, fb_boombox = 0, fb_unlock = 0, fb_cage = 0;
    bool freebie_class_logged[10] = {};
    uintptr_t freebie_recent[64] = {};
    uint64_t freebie_recent_ts[64] = {};
    int freebie_recent_i = 0;
    uint64_t last_freebie_scan = 0;
    uint64_t last_freebie_class_scan = 0;
    int freebies_collected = 0;
    int freebie_log_budget = 40;
    int interact_event_log_budget = 20;

    // monster-drop chest auto-open bookkeeping
    uintptr_t openchest_klass = 0;
    uintptr_t my_time_static = 0;
    uint64_t last_dropped_chest_scan = 0;
    int dropped_chests = 0;
    int dropped_chest_log_budget = 40;

    // enemy no-clip bookkeeping
    int  layer_player = -1, layer_enemy = -1;
    bool noclip_active = false;

    // charge shrine bookkeeping
    uintptr_t chargeshrine_klass = 0;
    uint64_t last_shrine_force = 0;
    int shrines_forced = 0;
    int shrine_log_budget = 40;

    // powerup auto-pickup magnet + spawner bookkeeping
    bool      auto_magnet_patched = false;
    uint8_t   auto_magnet_orig[2] = {};
    uintptr_t pickup_mgr_klass = 0;
    int powerups_spawned = 0;

    // Borgar ("burger") auto-collect bookkeeping (hooked Borgar::Update -> live instances only)
    int burgers_collected = 0;
    int burger_log_budget = 20;
    bool borgar_cache_ok = false;
    float borgar_player_pos[3] = { 0, 0, 0 };
    uintptr_t borgar_ph = 0;
    int borgar_maxhp = 0;

    // smart E interaction priority bookkeeping
    uintptr_t shady_klass = 0, microwave_klass = 0;
    uintptr_t menu_klasses[4] = {};    // menu-opening shrines (Balance, Moai) -> tier 2
    int       menu_class_count = 0;
    uintptr_t special_klasses[16] = {}; // boss spawners / portals / crypts / fight triggers (close-only)
    const char* special_names[16] = {};
    int       special_class_count = 0;
    bool      smart_classes_resolved = false;
    int smart_interact_log_budget = 80;
    int smart_interact_count = 0;

    // damage boost diagnostics (for status)
    uint64_t dmg_hits = 0, dmg_onehit = 0, dmg_boosted = 0, dmg_split_hits = 0;
    int dmg_split_log_budget = 10;
    double   dmg_last_step = 0.0;

    // perma Stonks bookkeeping
    uint64_t last_stonks_refresh = 0;
    int stonks_refreshes = 0;
    int stonks_log_budget = 10;

    // Smart E shares the latest OverlapSphere collider list from auto_freebies_scan so pressing
    // E does not pay another 10-18ms physics query; consumed free targets are tracked.
    std::vector<uintptr_t> smart_scan_cols;
    uint64_t smart_scan_ms = 0;
    float smart_scan_radius = 0.0f;
    uintptr_t last_smart_free = 0;
    uintptr_t boss_spawner_klass = 0, boss_spawner_final_klass = 0;
    uintptr_t shrine_greed_klass = 0, shrine_cursed_klass = 0, shrine_challenge_klass = 0;
    uintptr_t player_camera_klass = 0; // PlayerCamera.Instance -> camera (+0x50) -> transform.forward (look dir)
    uintptr_t boss_spawn_used[16] = {};
    int boss_spawn_used_n = 0;
    uintptr_t last_smart_boss = 0;

    bool boss_spawn_used_has(uintptr_t c) const {
        for (int i = 0; i < boss_spawn_used_n; i++) if (boss_spawn_used[i] == c) return true;
        return false;
    }
    void boss_spawn_used_add(uintptr_t c) {
        if (!c || boss_spawn_used_has(c)) return;
        if (boss_spawn_used_n < 16) boss_spawn_used[boss_spawn_used_n++] = c;
        else { for (int i = 1; i < 16; i++) boss_spawn_used[i - 1] = boss_spawn_used[i]; boss_spawn_used[15] = c; }
    }

    // instances
    uintptr_t pm_inst = 0, mv_addr = 0, ph_addr = 0, di_addr = 0, dp_addr = 0;
    LONG last_run_gen = 0;

    // speed bookkeeping
    bool  mv_has = false;
    float mv_base[3] = { 0, 0, 0 };
    float mv_written[3] = { 0, 0, 0 };

    // interact bookkeeping
    bool  di_has = false;
    float di_base = 0, di_written = 0;

    // health
    bool    damage_repaired = false;

    // pickup hook
    bool      pickup_patched = false;
    uint8_t   pickup_orig[2][5] = {};
    uint8_t   pickup_cave_orig[16] = {};
    float     pickup_code_value = -1.0f;
    uintptr_t pickup_applied_collider = 0;
    float     pickup_applied_value = 0.0f;

    // auto-open affordable chests bookkeeping
    uint64_t last_auto_chest = 0;
    int auto_chests_opened = 0;
    int auto_chest_log_budget = 40;

    // free chests price-counter reset bookkeeping
    uintptr_t money_util_klass = 0;
    uint64_t  last_free_chest_price_reset = 0;
    int       free_chest_price_reset_logs = 0;

    // chest filter
    bool     chest_patched = false;
    uint8_t  chest_vt_orig[8] = {};
    uint8_t  chest_cave_orig[16] = {};
    uint64_t last_chest_scan = 0;

    // settings persistence
    bool settings_loaded = false;
    uint32_t settings_hash = 0;
    uint64_t settings_dirty_time = 0;

    // Spawn / Give menu state
    bool show_spawn_menu = true; // separate Spawn/Give window visible; persisted in settings
    int  give_kind = 0;          // 0 items, 1 weapons, 2 tomes
    char give_search[64] = "";
    char summon_search[64] = "";
    char spawn_toast[160] = "";
    uint64_t spawn_toast_until = 0;
    struct SpawnEntry { void* obj; int id; char name[96]; };
    std::vector<SpawnEntry> give_items, give_weapons, give_tomes, summon_enemies;
    // Favorites: kind 0 item, 1 weapon, 2 tome, 3 powerup, 4 enemy (right-click toggles)
    struct FavEntry { int kind; int id; char name[96]; };
    std::vector<FavEntry> favorites;
    char fav_search[64] = "";
    // Stats tab sliders: 0 = off (natural game value); percent/100 override fed into GetStat
    // locally for gameplay. Spoofed uploads always keep natural stats.
    float stat_dmg_pct = 0.0f;      // 0x0C DamageMultiplier
    float stat_aspd_pct = 0.0f;     // 0x0F AttackSpeed
    float stat_crit_pct = 0.0f;     // 0x12 CritChance (0..100%)
    float stat_critdmg_pct = 0.0f;  // 0x13 CritDamage
    float stat_movespd_pct = 0.0f;  // 0x19 MoveSpeedMultiplier
    float stat_lifesteal_pct = 0.0f;// 0x11 Lifesteal
    float stat_xp_pct = 0.0f;       // 0x20 XpIncreaseMultiplier
    float stat_gold_pct = 0.0f;     // 0x1F GoldIncreaseMultiplier
    float stat_proj = 0.0f;         // 0x10 Projectiles (0 = off, 1..30 override count)
    float stat_luck_pct = 0.0f;     // 0x1E Luck (0 = natural, 1..1000%)
    float stat_diff_pct = 0.0f;     // 0x26 Difficulty (0 = natural, 1..600%)
    float stat_maxhp = 0.0f;        // 0x00 MaxHealth
    float stat_hpregen = 0.0f;      // 0x01 HealthRegen
    float stat_overheal = 0.0f;     // 0x2F Overheal
    float stat_shield = 0.0f;       // 0x02 Shield
    float stat_armor_pct = 0.0f;    // 0x04 Armor
    float stat_evasion_pct = 0.0f;  // 0x05 Evasion
    float stat_thorns = 0.0f;       // 0x03 Thorns
    float stat_bounces = 0.0f;      // 0x2D ProjectileBounces
    float stat_size_pct = 0.0f;     // 0x09 SizeMultiplier
    float stat_projspeed_pct = 0.0f;// 0x0B ProjectileSpeedMultiplier
    float stat_duration_pct = 0.0f; // 0x0A DurationMultiplier
    float stat_elitedmg_pct = 0.0f; // 0x17 EliteDamageMultiplier
    float stat_knockback_pct = 0.0f;// 0x18 KnockbackMultiplier
    float stat_extra_jumps = 0.0f;  // 0x2E ExtraJumps
    float stat_jumpheight = 0.0f;   // 0x1A JumpHeight
    float stat_pickuprange = 0.0f;  // 0x1D PickupRange
    float stat_silver_pct = 0.0f;   // 0x31 SilverIncreaseMultiplier
    float stat_elitespawn_pct = 0.0f;// 0x27 EliteSpawnIncrease
    float stat_powerupmult_pct = 0.0f;// 0x28 PowerupBoostMultiplier
    float stat_powerupchance_pct = 0.0f;// 0x29 PowerupChance
    uintptr_t spawn_lists_sig = 0;
    bool spawn_lists_built = false;

    // status
    int last_hp = 0, last_max_hp = 0;
    char status[768] = "starting...";
    char err[256] = "";

    uint32_t settings_signature() {
        uint32_t h = 2166136261u;
        auto mix = [&](const void* p, size_t n) {
            const uint8_t* b = (const uint8_t*)p;
            for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
        };
        mix(&god_mode, 1); mix(&speed, 4); mix(&interact, 4); mix(&pickup, 4);
        mix(&pause_on_menu, 1); mix(&auto_freebies, 1);
        mix(&enemy_noclip, 1); mix(&shrine_charge, 1); mix(&smart_interact, 1);
        mix(&damage_mult, 4); mix(&perma_stonks, 1); mix(&bunnyhop, 1);
        mix(&free_chests, 1); mix(&free_interactions, 1);
        mix(&max_enemies, 4);
        mix(&auto_chests, 1); mix(&block_uploads, 1); mix(&spoofer, 1); mix(&show_spawn_menu, 1);
        mix(&better_item_desc, 1); mix(&microwave_item_desc, 1); mix(&smart_auto_upgrade, 1); mix(&auto_shrine_upgrade, 1); mix(&auto_microwave, 1);
        mix(&stat_dmg_pct, 4); mix(&stat_aspd_pct, 4); mix(&stat_crit_pct, 4); mix(&stat_critdmg_pct, 4);
        mix(&stat_movespd_pct, 4); mix(&stat_lifesteal_pct, 4); mix(&stat_xp_pct, 4); mix(&stat_gold_pct, 4);
        mix(&stat_proj, 4); mix(&stat_luck_pct, 4); mix(&stat_diff_pct, 4);
        mix(&stat_maxhp, 4); mix(&stat_hpregen, 4); mix(&stat_overheal, 4); mix(&stat_shield, 4);
        mix(&stat_armor_pct, 4); mix(&stat_evasion_pct, 4); mix(&stat_thorns, 4); mix(&stat_bounces, 4);
        mix(&stat_size_pct, 4); mix(&stat_projspeed_pct, 4); mix(&stat_duration_pct, 4);
        mix(&stat_elitedmg_pct, 4); mix(&stat_knockback_pct, 4); mix(&stat_extra_jumps, 4);
        mix(&stat_jumpheight, 4); mix(&stat_pickuprange, 4); mix(&stat_silver_pct, 4);
        mix(&stat_elitespawn_pct, 4); mix(&stat_powerupmult_pct, 4); mix(&stat_powerupchance_pct, 4);
        return h;
    }

    void load_settings() {
        build_overlay_paths();
        FILE* f = g_settings_path_w[0] ? _wfopen(g_settings_path_w, L"r") : nullptr;
        if (!f) return;
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char key[64] = {}, val[128] = {};
            if (sscanf(line, "%63[^=]=%127s", key, val) != 2) continue;
            int iv = atoi(val);
            float fv = (float)atof(val);
            if (!strcmp(key, "god_mode")) god_mode = iv != 0;
            else if (!strcmp(key, "speed")) speed = fminf(10.0f, fmaxf(1.0f, fv));
            else if (!strcmp(key, "interact")) interact = fminf(2000.0f, fmaxf(1.0f, fv));
            else if (!strcmp(key, "pickup")) pickup = fminf(2000.0f, fmaxf(0.0f, fv));
            else if (!strcmp(key, "pause_on_menu")) pause_on_menu = iv != 0;
            else if (!strcmp(key, "auto_freebies")) auto_freebies = iv != 0;
            else if (!strcmp(key, "enemy_noclip")) enemy_noclip = iv != 0;
            else if (!strcmp(key, "shrine_charge")) shrine_charge = iv != 0;
            else if (!strcmp(key, "smart_interact")) smart_interact = iv != 0;
            else if (!strcmp(key, "damage_mult")) damage_mult = fminf(10000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "perma_stonks")) perma_stonks = iv != 0;
            else if (!strcmp(key, "bunnyhop")) bunnyhop = iv != 0;
            else if (!strcmp(key, "free_chests")) free_chests = iv != 0;
            else if (!strcmp(key, "free_interactions")) free_interactions = iv != 0;
            else if (!strcmp(key, "auto_chests")) auto_chests = iv != 0;
            else if (!strcmp(key, "block_uploads")) block_uploads = iv != 0;
            else if (!strcmp(key, "spoofer")) spoofer = true; // mandatory anti-ban protection: always ON
            else if (!strcmp(key, "show_spawn_menu")) show_spawn_menu = iv != 0;
            else if (!strcmp(key, "better_desc")) better_item_desc = iv != 0;
            else if (!strcmp(key, "mw_desc")) microwave_item_desc = iv != 0;
            else if (!strcmp(key, "smart_auto_upgrade")) smart_auto_upgrade = iv != 0;
            else if (!strcmp(key, "auto_shrine_upgrade")) auto_shrine_upgrade = iv != 0;
            else if (!strcmp(key, "auto_microwave")) auto_microwave = iv != 0;
            // legacy keys (old main-menu Difficulty/Luck) migrate into the stat overrides
            else if (!strcmp(key, "enemy_difficulty")) stat_diff_pct = fminf(600.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "luck")) stat_luck_pct = fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_diff_pct")) stat_diff_pct = fminf(600.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_luck_pct")) stat_luck_pct = fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_maxhp")) stat_maxhp = fminf(100000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_hpregen")) stat_hpregen = fminf(100000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_overheal")) stat_overheal = fminf(100000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_shield")) stat_shield = fminf(100000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_armor_pct")) stat_armor_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_evasion_pct")) stat_evasion_pct = fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_thorns")) stat_thorns = fminf(100000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_bounces")) stat_bounces = fminf(100.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_size_pct")) stat_size_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_projspeed_pct")) stat_projspeed_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_duration_pct")) stat_duration_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_elitedmg_pct")) stat_elitedmg_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_knockback_pct")) stat_knockback_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_extra_jumps")) stat_extra_jumps = fminf(100.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_jumpheight")) stat_jumpheight = fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_pickuprange")) stat_pickuprange = fminf(2000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_silver_pct")) stat_silver_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_elitespawn_pct")) stat_elitespawn_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_powerupmult_pct")) stat_powerupmult_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_powerupchance_pct")) stat_powerupchance_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "max_enemies")) max_enemies = (int)fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_dmg_pct")) stat_dmg_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_aspd_pct")) stat_aspd_pct = fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_crit_pct")) stat_crit_pct = fminf(100.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_critdmg_pct")) stat_critdmg_pct = fminf(5000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_movespd_pct")) stat_movespd_pct = fminf(500.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_lifesteal_pct")) stat_lifesteal_pct = fminf(1000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_xp_pct")) stat_xp_pct = fminf(2000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_gold_pct")) stat_gold_pct = fminf(2000.0f, fmaxf(0.0f, roundf(fv)));
            else if (!strcmp(key, "stat_proj")) stat_proj = fminf(30.0f, fmaxf(0.0f, roundf(fv)));
        }
        fclose(f);
        log_line("settings loaded: god=%d speed=%.2f interact=%.0f pickup=%.0f pause=%d freebies=%d noclip=%d shrines=%d smartE=%d dmg=%.0f stonks=%d bhop=%d freechests=%d maxen=%d freeuse=%d autochest=%d blocklb=%d spoofer=%d betterdesc=%d mwdesc=%d smartup=%d shrineup=%d automw=%d",
                 god_mode ? 1 : 0, speed, interact, pickup, pause_on_menu ? 1 : 0,
                 auto_freebies ? 1 : 0, enemy_noclip ? 1 : 0, shrine_charge ? 1 : 0, smart_interact ? 1 : 0,
                 damage_mult, perma_stonks ? 1 : 0, bunnyhop ? 1 : 0, free_chests ? 1 : 0, max_enemies, free_interactions ? 1 : 0, auto_chests ? 1 : 0,
                 block_uploads ? 1 : 0, spoofer ? 1 : 0, better_item_desc ? 1 : 0, microwave_item_desc ? 1 : 0, smart_auto_upgrade ? 1 : 0, auto_shrine_upgrade ? 1 : 0, auto_microwave ? 1 : 0);
        log_line("settings stats loaded: dmg=%.0f aspd=%.0f crit=%.0f critdmg=%.0f move=%.0f ls=%.0f xp=%.0f gold=%.0f proj=%.0f luck=%.0f diff=%.0f (0=natural)",
                 stat_dmg_pct, stat_aspd_pct, stat_crit_pct, stat_critdmg_pct, stat_movespd_pct,
                 stat_lifesteal_pct, stat_xp_pct, stat_gold_pct, stat_proj, stat_luck_pct, stat_diff_pct);
        spoofer = true; // mandatory anti-ban protection: never disabled by settings
    }

    void save_settings() {
        build_overlay_paths();
        FILE* f = g_settings_path_w[0] ? _wfopen(g_settings_path_w, L"w") : nullptr;
        if (!f) return;
        fprintf(f, "god_mode=%d\nspeed=%.3f\ninteract=%.3f\npickup=%.3f\npause_on_menu=%d\nauto_freebies=%d\nenemy_noclip=%d\nshrine_charge=%d\nsmart_interact=%d\ndamage_mult=%.3f\nperma_stonks=%d\nbunnyhop=%d\nfree_chests=%d\nmax_enemies=%d\nfree_interactions=%d\nauto_chests=%d\nblock_uploads=%d\nspoofer=%d\nshow_spawn_menu=%d\nbetter_desc=%d\nmw_desc=%d\nsmart_auto_upgrade=%d\nauto_shrine_upgrade=%d\nauto_microwave=%d\nstat_dmg_pct=%.1f\nstat_aspd_pct=%.1f\nstat_crit_pct=%.1f\nstat_critdmg_pct=%.1f\nstat_movespd_pct=%.1f\nstat_lifesteal_pct=%.1f\nstat_xp_pct=%.1f\nstat_gold_pct=%.1f\nstat_proj=%.1f\nstat_luck_pct=%.1f\nstat_diff_pct=%.1f\nstat_maxhp=%.1f\nstat_hpregen=%.1f\nstat_overheal=%.1f\nstat_shield=%.1f\nstat_armor_pct=%.1f\nstat_evasion_pct=%.1f\nstat_thorns=%.1f\nstat_bounces=%.1f\nstat_size_pct=%.1f\nstat_projspeed_pct=%.1f\nstat_duration_pct=%.1f\nstat_elitedmg_pct=%.1f\nstat_knockback_pct=%.1f\nstat_extra_jumps=%.1f\nstat_jumpheight=%.1f\nstat_pickuprange=%.1f\nstat_silver_pct=%.1f\nstat_elitespawn_pct=%.1f\nstat_powerupmult_pct=%.1f\nstat_powerupchance_pct=%.1f\n",
                god_mode ? 1 : 0, speed, interact, pickup, pause_on_menu ? 1 : 0,
                auto_freebies ? 1 : 0, enemy_noclip ? 1 : 0, shrine_charge ? 1 : 0, smart_interact ? 1 : 0,
                damage_mult, perma_stonks ? 1 : 0, bunnyhop ? 1 : 0, free_chests ? 1 : 0, max_enemies, free_interactions ? 1 : 0, auto_chests ? 1 : 0,
                block_uploads ? 1 : 0, spoofer ? 1 : 0, show_spawn_menu ? 1 : 0,
                better_item_desc ? 1 : 0, microwave_item_desc ? 1 : 0, smart_auto_upgrade ? 1 : 0, auto_shrine_upgrade ? 1 : 0, auto_microwave ? 1 : 0,
                stat_dmg_pct, stat_aspd_pct, stat_crit_pct, stat_critdmg_pct, stat_movespd_pct,
                stat_lifesteal_pct, stat_xp_pct, stat_gold_pct, stat_proj, stat_luck_pct, stat_diff_pct,
                stat_maxhp, stat_hpregen, stat_overheal, stat_shield, stat_armor_pct, stat_evasion_pct,
                stat_thorns, stat_bounces, stat_size_pct, stat_projspeed_pct, stat_duration_pct,
                stat_elitedmg_pct, stat_knockback_pct, stat_extra_jumps, stat_jumpheight, stat_pickuprange,
                stat_silver_pct, stat_elitespawn_pct, stat_powerupmult_pct, stat_powerupchance_pct);
        fclose(f);
    }

    bool valid_health(uintptr_t a) { return ph_klass && valid_ph_for(a, ph_klass); }

    bool valid_interact(uintptr_t a) {
        if (!di_klass || rd<uintptr_t>(a) != di_klass) return false;
        if (!rd<uintptr_t>(a + Off::DI_CACHED_PTR)) return false;
        uint32_t mask = rd<uint32_t>(a + Off::DI_LAYER_MASK);
        if ((mask & Off::EXPECTED_DI_MASK_BITS) != Off::EXPECTED_DI_MASK_BITS) return false;
        float r = rd<float>(a + Off::DI_RANGE);
        return r > 0.05f && r < 1e6f;
    }

    void resolve_classes() {
        if (!pm_klass) pm_klass = resolve_class(Off::SLOT_PLAYER_MOVEMENT, "PlayerMovement");
        if (!pmv_klass) pmv_klass = il2cpp_class("Assets.Scripts.Player.Movement", "PlayerMovementValues");
        if (!ph_klass) ph_klass = resolve_class(Off::SLOT_PLAYER_HEALTH, "PlayerHealth");
        if (!potato_klass) {
            potato_klass = resolve_class(Off::SLOT_POTATO, "Potato");
            if (potato_klass) potato_static = rd<uintptr_t>(potato_klass + Off::KLASS_STATIC_FIELDS);
        }
        if (!di_klass) di_klass = resolve_class(Off::SLOT_DETECT_INTERACTABLES, "DetectInteractables");
        if (!dp_klass) {
            dp_klass = il2cpp_class("", "DetectPickups");
            if (dp_klass) log_line("class DetectPickups = 0x%llx", (unsigned long long)dp_klass);
        }
        if (!chest_klass) {
            chest_klass = il2cpp_class(Off::CHEST_CLASS_NAMESPACE, Off::CHEST_CLASS_NAME);
            if (chest_klass) {
                log_line("class InteractableChest = 0x%llx", (unsigned long long)chest_klass);
            } else {
                uint64_t now = GetTickCount64();
                if (now - last_chest_class_scan >= 3000) {
                    last_chest_class_scan = now;
                    chest_klass = find_chest_klass_by_scan();
                    log_line("chest klass scan: %s (0x%llx)",
                             chest_klass ? "found" : "not found", (unsigned long long)chest_klass);
                }
            }
        }
    }

    // Fallback InteractableChest lookup (does not depend on il2cpp_class_from_name):
    // find the class name string in the same metadata region as di_klass, then find the
    // Il2CppClass that references it with matching namespace and CanInteract vtable slot.
    uintptr_t find_chest_klass_by_scan() {
        if (!di_klass) return 0;
        uintptr_t di_name_ptr = rd<uintptr_t>(di_klass + Off::KLASS_NAME_PTR);
        if (!di_name_ptr) return 0;
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)di_name_ptr, &mbi, sizeof(mbi))) return 0;
        uintptr_t sbase = (uintptr_t)mbi.BaseAddress;
        size_t ssize = mbi.RegionSize;
        if (!(ssize > 0 && ssize <= 0x4000000)) return 0;
        std::vector<uint8_t> sbuf(ssize);
        if (!readable(sbase, ssize)) return 0;
        memcpy(sbuf.data(), (void*)sbase, ssize);
        const char* cname = Off::CHEST_CLASS_NAME;
        size_t clen = strlen(cname);
        size_t found_off = (size_t)-1;
        for (size_t i = 0; i + clen + 1 <= ssize; i++) {
            if (sbuf[i] == cname[0] && memcmp(sbuf.data() + i, cname, clen) == 0 && sbuf[i + clen] == 0) {
                found_off = i;
                break;
            }
        }
        if (found_off == (size_t)-1) return 0;
        uint64_t nameaddr = (uint64_t)(sbase + found_off);
        uint64_t expected_vt = (uint64_t)(g_ga + Off::BASEINTERACTABLE_CANINTERACT_RVA);
        uintptr_t K = 0;
        // scan the metadata region containing di_klass first (fast), then all private RW regions
        auto check_region = [&](uintptr_t rb, size_t rs) -> uintptr_t {
            if (!(rs > 0 && rs <= 0x20000000) || !readable(rb, rs)) return 0;
            std::vector<uint8_t> buf(rs);
            memcpy(buf.data(), (void*)rb, rs);
            for (size_t i = 0; i + 8 <= rs; i += 8) {
                if (memcmp(buf.data() + i, &nameaddr, 8) != 0) continue;
                if (i < 0x10) continue;
                uintptr_t kc = rb + i - 0x10;
                uintptr_t ns = rd<uintptr_t>(kc + 0x18);
                if (!ns || !readable(ns, 1)) continue;
                char nsbuf[128];
                if (!read_cstr(ns, nsbuf, sizeof(nsbuf))) continue;
                if (strcmp(nsbuf, Off::CHEST_CLASS_NAMESPACE) != 0) continue;
                if (rd<uint64_t>(kc + Off::CHEST_VTABLE_CANINTERACT_PTR) != expected_vt) continue;
                return kc;
            }
            return 0;
        };
        uintptr_t dkl = di_klass;
        if (VirtualQuery((LPCVOID)dkl, &mbi, sizeof(mbi))) {
            K = check_region((uintptr_t)mbi.BaseAddress, mbi.RegionSize);
            if (!K) {
                // try the larger region around the name string
                if (VirtualQuery((LPCVOID)di_name_ptr, &mbi, sizeof(mbi)))
                    K = check_region((uintptr_t)mbi.BaseAddress, mbi.RegionSize);
            }
            if (K) return K;
        }
        // fallback: all private RW regions
        uintptr_t addr = 0;
        while (addr < 0x7FFFFFFFFFFFULL) {
            if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
            uintptr_t b = (uintptr_t)mbi.BaseAddress;
            size_t sz = mbi.RegionSize;
            DWORD p = mbi.Protect & 0xFF;
            bool priv_rw = (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
                            (p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
                             p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) &&
                            sz > 0 && sz <= 0x20000000);
            if (priv_rw) {
                K = check_region(b, sz);
                if (K) return K;
            }
            uintptr_t next = b + sz;
            if (next <= addr) break;
            addr = next;
        }
        return 0;
    }

    // One-time repair for stale old-style god-mode byte patch (Damage prologue C3 -> 40).
    // Old overlay versions / swap_overlay gap guard wrote C3 to PlayerHealth::Damage; if the
    // new DLL starts with god_mode=0 that C3 used to stay forever (invincible but "god off").
    void repair_damage_prologue_once() {
        if (!g_ga) return;
        uintptr_t pa = g_ga + Off::DAMAGE_RVA;
        uint8_t cur[8] = {};
        if (!readable(pa, 8)) return;
        memcpy(cur, (void*)pa, 8);
        static const uint8_t kOrig[8] = {0x40,0x53,0x56,0x57,0x48,0x83,0xEC,0x50};
        if (cur[0] != 0xC3) return;
        if (memcmp(cur + 1, kOrig + 1, 7) == 0) {
            uint8_t b = kOrig[0];
            if (write_mem(pa, &b, 1, true))
                log_line("repaired stale PlayerHealth::Damage prologue (C3 -> 40)");
            else
                log_line("ERROR: failed to repair PlayerHealth::Damage prologue");
        } else {
            log_line("WARNING: PlayerHealth::Damage begins with C3 but prologue differs; not repaired");
        }
    }

    void apply_health() {
        if (!ph_klass) return;
        uintptr_t shared = (uintptr_t)InterlockedCompareExchangePointer((PVOID volatile*)&g_ph_addr_shared, nullptr, nullptr);
        if (shared && (!ph_addr || shared != ph_addr || !valid_health(ph_addr))) ph_addr = shared;
        if (!ph_addr || !valid_health(ph_addr)) return;
        int hp = rd_raw<int>(ph_addr + Off::PH_HP);
        int mx = rd_raw<int>(ph_addr + Off::PH_MAX_HP);
        last_hp = hp; last_max_hp = mx;
        // God mode no longer touches PlayerHealth::Damage or refills HP: hits/evasion/armor/
        // damage events all run normally, HP drops normally, and the PlayerDied hook clamps a
        // lethal result to 1 HP (this is just a safety floor in case a tick sees hp < 1).
        if (god_mode && hp < 1) wr_raw<int>(ph_addr + Off::PH_HP, 1);
    }

    void apply_speed() {
        if (pm_klass) {
            uintptr_t st = rd<uintptr_t>(pm_klass + Off::KLASS_STATIC_FIELDS);
            uintptr_t inst = st ? rd<uintptr_t>(st + Off::PM_STATIC_INSTANCE) : 0;
            if (!inst || rd<uintptr_t>(inst) != pm_klass) { pm_inst = 0; mv_addr = 0; }
            else {
                uintptr_t mv = rd<uintptr_t>(inst + Off::PM_MOVEMENT_VALUES);
                if (mv && rd<uintptr_t>(mv) != 0) {
                    if (!pmv_klass) {
                        char nm[64];
                        if (klass_name(rd<uintptr_t>(mv), nm, sizeof(nm)) && strcmp(nm, "PlayerMovementValues") == 0)
                            pmv_klass = rd<uintptr_t>(mv);
                    }
                    if (!pmv_klass || rd<uintptr_t>(mv) == pmv_klass) { pm_inst = inst; mv_addr = mv; }
                    else mv_addr = 0;
                } else mv_addr = 0;
            }
        }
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
        // Detect game-side rewrites (stat update / character switch / Init()): rebase.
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
        if (!di_addr || !valid_interact(di_addr)) return;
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
        float tgt = fminf(di_base * interact, 200000.0f);
        float dt = fmaxf(1e-4f, fabsf(tgt) * 1e-6f);
        if (fabsf(cur - tgt) > dt) write_mem(di_addr + Off::DI_RANGE, &tgt, 4);
        di_written = tgt;
    }

    static void fill_pickup_code(uint8_t code[16], float radius) {
        memset(code, 0xCC, 16);
        uint32_t bits = 0;
        memcpy(&bits, &radius, 4);
        code[0] = 0xB8; // mov eax, imm32
        memcpy(code + 1, &bits, 4);
        code[5] = 0x66; code[6] = 0x0F; code[7] = 0x6E; code[8] = 0xC0; // movd xmm0, eax
        code[9] = 0xC3; // ret
    }

    void unpatch_pickup() {
        if (!g_ga) return;
        if (pickup_patched) {
            for (int i = 0; i < 2; i++) write_mem(g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i], pickup_orig[i], 5, true);
            write_mem(g_ga + Off::PICKUP_CODE_CAVE_RVA, pickup_cave_orig, 16, true);
            pickup_patched = false;
            pickup_code_value = -1.0f;
        }
    }

    void apply_pickup() {
        if (pickup <= 0.0f) { if (pickup_patched) unpatch_pickup(); return; }
        uintptr_t cave = g_ga + Off::PICKUP_CODE_CAVE_RVA;
        if (!pickup_patched) {
            uint8_t cur_cave[16];
            if (!readable(cave, 16)) return;
            memcpy(cur_cave, (void*)cave, 16);
            bool all_cc = true;
            for (int i = 0; i < 16; i++) if (cur_cave[i] != 0xCC) all_cc = false;
            if (all_cc) {
                uint8_t origs[2][5];
                for (int i = 0; i < 2; i++) {
                    uintptr_t site = g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i];
                    if (!readable(site, 5)) return;
                    memcpy(origs[i], (void*)site, 5);
                    if (origs[i][0] != 0xE8) return;
                    int32_t rel = 0; memcpy(&rel, origs[i] + 1, 4);
                    if ((uintptr_t)(site + 5 + rel) != g_ga + Off::PICKUP_GETSTAT_RVA) return;
                }
                uint8_t code[16]; fill_pickup_code(code, pickup);
                if (!write_mem(cave, code, 16, true)) return;
                int written = 0;
                for (int i = 0; i < 2; i++) {
                    uintptr_t site = g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i];
                    uint8_t patch[5]; patch[0] = 0xE8;
                    int32_t rel = (int32_t)(cave - (site + 5));
                    memcpy(patch + 1, &rel, 4);
                    if (!write_mem(site, patch, 5, true)) {
                        // revert partial patch
                        for (int j = 0; j < written; j++)
                            write_mem(g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[j], origs[j], 5, true);
                        write_mem(cave, cur_cave, 16, true);
                        return;
                    }
                    written++;
                }
                memcpy(pickup_orig, origs, sizeof(origs));
                memcpy(pickup_cave_orig, cur_cave, 16);
                pickup_patched = true;
                pickup_code_value = pickup;
                return;
            }
            // Cave is not CC: maybe a previous overlay instance left our hook installed (e.g.,
            // rapid hot-swap race). Adopt it if the cave contains our stub and both call sites
            // still point at the cave; reconstruct the original E8 calls to GetStat.
            if (cur_cave[0] != 0xB8 || cur_cave[5] != 0x66 || cur_cave[6] != 0x0F ||
                cur_cave[7] != 0x6E || cur_cave[8] != 0xC0 || cur_cave[9] != 0xC3) return;
            for (int i = 10; i < 16; i++) if (cur_cave[i] != 0xCC) return;
            for (int i = 0; i < 2; i++) {
                uintptr_t site = g_ga + Off::PICKUP_GETSTAT_CALL_RVAS[i];
                if (!readable(site, 5)) return;
                uint8_t b[5]; memcpy(b, (void*)site, 5);
                if (b[0] != 0xE8) return;
                int32_t rel = 0; memcpy(&rel, b + 1, 4);
                if ((uintptr_t)(site + 5 + rel) != cave) return;
                int32_t orel = (int32_t)((g_ga + Off::PICKUP_GETSTAT_RVA) - (site + 5));
                pickup_orig[i][0] = 0xE8; memcpy(pickup_orig[i] + 1, &orel, 4);
            }
            memset(pickup_cave_orig, 0xCC, 16);
            uint32_t bits = 0; memcpy(&bits, cur_cave + 1, 4);
            float cur_radius = 0.0f; memcpy(&cur_radius, &bits, 4);
            pickup_patched = true;
            pickup_code_value = cur_radius;
            log_line("pickup hook adopted from existing patch (radius=%.0f)", cur_radius);
            // fall through to rewrite the encoded radius if it differs from the current setting
        }
        if (pickup_code_value != pickup) {
            uint8_t code[16]; fill_pickup_code(code, pickup);
            if (write_mem(cave, code, 16, true)) pickup_code_value = pickup;
        }
    }

    // Push the pickup radius live into DetectPickups' SphereCollider (main thread only).
    bool unity_obj_dead(uintptr_t obj) {
        typedef bool (__fastcall *ObjEqFn)(void*, void*);
        return ((ObjEqFn)(g_ga + Off::UNITY_OP_EQUALITY_RVA))((void*)obj, nullptr);
    }

    void apply_pickup_collider() {
        if (pickup > 0.0f && pickup_patched) {
            uintptr_t shared = (uintptr_t)InterlockedCompareExchangePointer((PVOID volatile*)&g_dp_addr_shared, nullptr, nullptr);
            if (shared && shared != dp_addr) dp_addr = shared;
            if (!dp_addr || !dp_klass || rd<uintptr_t>(dp_addr) != dp_klass) return;
            uintptr_t col = rd<uintptr_t>(dp_addr + Off::DP_COLLIDER_FIELD);
            if (!col || !rd<uintptr_t>(col + Off::OBJ_CACHED_PTR)) return;
            if (pickup_applied_collider == col && pickup_applied_value == pickup) return;
            // Final liveness check via UnityEngine.Object.op_Equality(obj, null) before touching
            // the native collider (a destroyed/stale wrapper would crash in set_radius_Injected).
            if (unity_obj_dead(dp_addr) || unity_obj_dead(col)) {
                dp_addr = 0;
                return;
            }
            typedef void (__fastcall *SetRadiusFn)(void*, float);
            ((SetRadiusFn)(g_ga + Off::SPHERECOLLIDER_SET_RADIUS_RVA))((void*)col, pickup);
            pickup_applied_collider = col;
            pickup_applied_value = pickup;
            log_line("pickup collider pushed: dp=0x%llx col=0x%llx radius=%.0f",
                     (unsigned long long)dp_addr, (unsigned long long)col, pickup);
        } else if (pickup <= 0.0f && pickup_applied_collider) {
            // pickup hook has already been unpatched in apply_pickup(), so GetStat returns base
            uintptr_t col = pickup_applied_collider;
            if (rd<uintptr_t>(col + Off::OBJ_CACHED_PTR) && !unity_obj_dead(col)) {
                typedef float (__fastcall *GetStatFn)(int, void*);
                float base = ((GetStatFn)(g_ga + Off::PICKUP_GETSTAT_RVA))(Off::DP_PICKUP_STAT_ID, nullptr);
                if (base > 0.0f && base < 1000.0f) {
                    typedef void (__fastcall *SetRadiusFn)(void*, float);
                    ((SetRadiusFn)(g_ga + Off::SPHERECOLLIDER_SET_RADIUS_RVA))((void*)col, base);
                }
            }
            pickup_applied_collider = 0;
            pickup_applied_value = 0.0f;
        }
    }

    void unpatch_chests() {
        if (!chest_klass || !g_ga) return;
        if (chest_patched) {
            write_mem(chest_klass + Off::CHEST_VTABLE_CANINTERACT_PTR, chest_vt_orig, 8, true);
            write_mem(g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA, chest_cave_orig, 16, true);
            chest_patched = false;
        }
    }

    // Free chests / free interactions: keep MoneyUtility.chestsPurchased at 0 while enabled so
    // opening free chests never inflates chest prices or ShadyGuy trader prices (both use it).
    void apply_free_chests(uint64_t now) {
        if (!(free_chests || free_interactions) || !g_ga) return;
        if (now - last_free_chest_price_reset < 200) return;
        last_free_chest_price_reset = now;
        if (!money_util_klass)
            money_util_klass = il2cpp_class("Assets.Scripts.Inventory__Items__Pickups.GoldAndMoney", "MoneyUtility");
        if (!money_util_klass) return;
        uintptr_t st = rd<uintptr_t>(money_util_klass + Off::KLASS_STATIC_FIELDS);
        if (!st || !readable(st + 0x4C, 4)) return;
        int n = rd<int>(st + 0x48); // MoneyUtility.chestsPurchased (static field +0x48)
        if (n != 0) {
            int zero = 0;
            write_mem(st + 0x48, &zero, 4);
            if (free_chest_price_reset_logs < 10) {
                free_chest_price_reset_logs++;
                log_line("free chests: reset price counter chestsPurchased %d -> 0", n);
            }
        }
    }

    // Unaffordable chests are handled by the universal Smart E priority (skipped/cleared last)
    // and auto-open's own CanAfford check; no global InteractableChest vtable patch is needed.
    void restore_legacy_chest_patch_once() {
        if (chest_patched) { unpatch_chests(); return; }
        if (!g_ga || !chest_klass) return;
        uintptr_t slot = chest_klass + Off::CHEST_VTABLE_CANINTERACT_PTR;
        uintptr_t cave = g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA;
        if (!readable(slot, 8)) return;
        if (rd<uintptr_t>(slot) != cave) return;
        uintptr_t expected = g_ga + Off::BASEINTERACTABLE_CANINTERACT_RVA;
        write_mem(slot, &expected, 8, true);
        uint8_t cc[16];
        memset(cc, 0xCC, 16);
        write_mem(cave, cc, 16, true);
    }

    bool overlap_sphere_shared(void* pos3, float radius, uint32_t mask, std::vector<uintptr_t>& cols) {
        uint64_t now = GetTickCount64();
        if (!g_game_scan_cols.empty() && now - g_game_scan_ms <= 1200u &&
            fabsf(g_game_scan_radius - radius) < 1.0f &&
            (g_game_scan_mask == mask || g_game_scan_mask == 0)) {
            cols = g_game_scan_cols;
            return true;
        }
        typedef void* (__fastcall* OverlapFn)(void*, float, int, int);
        InterlockedExchange(&g_our_overlap_guard, 1);
        uintptr_t arr = (uintptr_t)((OverlapFn)(g_ga + Off::PHYSICS_OVERLAP_SPHERE_RVA))(pos3, radius, (int)mask, 0);
        InterlockedExchange(&g_our_overlap_guard, 0);
        if (!arr || !readable(arr + 0x18, 4)) return false;
        int len = rd<int>(arr + 0x18);
        if (len <= 0 || len > 50000) return false;
        int n = len > 8192 ? 8192 : len;
        size_t bytes = (size_t)n * 8;
        if (!readable(arr + 0x20, bytes)) return false;
        cols.resize((size_t)n);
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(arr + 0x20), cols.data(), bytes, &got) ||
            got < bytes) return false;
        return true;
    }

    // ---- auto-collect free interactables -----------------------------------
    uintptr_t try_freebie_class(const char* ns, const char* name, uintptr_t interact_rva,
                                bool& logged, const char* label) {
        uintptr_t K = il2cpp_class(ns, name);
        if (!K) return 0;
        uintptr_t vt = rd<uintptr_t>(K + Off::DI_VTABLE_INTERACT_PTR);
        if (vt != g_ga + interact_rva) {
            if (!logged) {
                logged = true;
                log_line("freebie %s: vtable mismatch got 0x%llx expected 0x%llx (disabled)",
                         label, (unsigned long long)vt, (unsigned long long)(g_ga + interact_rva));
            }
            return 0;
        }
        if (!logged) {
            logged = true;
            log_line("freebie class %s = 0x%llx (Interact 0x%llx)",
                     label, (unsigned long long)K, (unsigned long long)interact_rva);
        }
        return K;
    }

    void resolve_freebie_classes() {
        if (!g_ga) return;
        if (!fb_pot) fb_pot = try_freebie_class(Off::POT_CLASS_NS, Off::POT_CLASS_NAME, Off::POT_INTERACT_RVA, freebie_class_logged[0], "pot");
        if (!fb_banana) fb_banana = try_freebie_class("", "InteractableBananarang", Off::BANANARANG_INTERACT_RVA, freebie_class_logged[1], "bananarang");
        if (!fb_magnet) fb_magnet = try_freebie_class("", "InteractableShrineMagnet", Off::SHRINE_MAGNET_INTERACT_RVA, freebie_class_logged[2], "shrine_magnet");
        if (!fb_moai) fb_moai = try_freebie_class("", "InteractableShrineMoai", Off::SHRINE_MOAI_INTERACT_RVA, freebie_class_logged[3], "shrine_moai");
        if (!fb_tumble) fb_tumble = try_freebie_class("", "InteractableTumbleWeed", Off::TUMBLEWEED_INTERACT_RVA, freebie_class_logged[4], "tumbleweed");
        if (!fb_gift) fb_gift = try_freebie_class("", "InteractableGift", Off::GIFT_INTERACT_RVA, freebie_class_logged[5], "gift");
        if (!fb_cagekey) fb_cagekey = try_freebie_class("", "InteractableCageKey", Off::CAGEKEY_INTERACT_RVA, freebie_class_logged[6], "cage_key");
        if (!fb_boombox) fb_boombox = try_freebie_class("", "InteractableBoombox", Off::BOOMBOX_INTERACT_RVA, freebie_class_logged[7], "boombox");
        if (!fb_unlock) fb_unlock = try_freebie_class("", "InteractableUnlock", Off::UNLOCK_INTERACT_RVA, freebie_class_logged[8], "unlock");
        if (!fb_cage) fb_cage = try_freebie_class("", "InteractableCage", Off::CAGE_INTERACT_RVA, freebie_class_logged[9], "cage");
    }

    const char* freebie_label(uintptr_t k, bool* is_pot) {
        if (is_pot) *is_pot = false;
        if (!k) return nullptr;
        if (k == fb_pot) { if (is_pot) *is_pot = true; return "pot"; }
        if (k == fb_banana) return "bananarang";
        if (k == fb_magnet) return "shrine_magnet";
        if (k == fb_moai) return "shrine_moai";
        if (k == fb_tumble) return "tumbleweed";
        if (k == fb_gift) return "gift";
        if (k == fb_cagekey) return "cage_key";
        if (k == fb_boombox) return "boombox";
        if (k == fb_unlock) return "unlock";
        if (k == fb_cage) return "cage";
        return nullptr;
    }

    bool freebie_recent_has(uintptr_t p) const {
        // Short-lived dedup only: pooled Unity objects reuse addresses after despawn, so a
        // permanent pointer list would permanently ignore respawned pots/tumbleweeds.
        uint64_t now = GetTickCount64();
        for (int i = 0; i < 64; i++) {
            if (freebie_recent[i] == p && now - freebie_recent_ts[i] < 1500u) return true;
        }
        return false;
    }
    void freebie_recent_add(uintptr_t p) {
        int i = freebie_recent_i & 63;
        freebie_recent[i] = p;
        freebie_recent_ts[i] = GetTickCount64();
        freebie_recent_i++;
    }

    // Replicate the static DetectInteractables event (Action<BaseInteractable,bool>) that
    // TryInteract invokes after every normal E interaction. Quest/stats trackers (Pots, Moais,
    // Magnet Shrines, Boomboxes, ...) subscribe to it, so direct Interact() calls from the
    // auto-collect scanner must fire it too or those counters stay 0.
    void notify_interact(uintptr_t comp, bool ok) {
        if (!g_ga) return;
        if (!di_klass) di_klass = resolve_class(Off::SLOT_DETECT_INTERACTABLES, "DetectInteractables");
        if (!di_klass) return;
        uintptr_t st = rd<uintptr_t>(di_klass + Off::KLASS_STATIC_FIELDS);
        uintptr_t del = st ? rd<uintptr_t>(st) : 0;
        if (!del || !readable(del + 0x48, 8)) return;
        uintptr_t fn = rd<uintptr_t>(del + 0x18);
        void* rcx = (void*)rd<uintptr_t>(del + 0x40);
        void* r9 = (void*)rd<uintptr_t>(del + 0x28);
        if (!fn || !readable(fn, 4)) return;
        typedef void (__fastcall* InteractEvtFn)(void*, void*, uint8_t, void*);
        ((InteractEvtFn)fn)(rcx, (void*)comp, ok ? (uint8_t)1 : (uint8_t)0, r9);
        if (interact_event_log_budget > 0) {
            interact_event_log_budget--;
            log_line("interact event fired: 0x%llx ok=%d", (unsigned long long)comp, ok ? 1 : 0);
        }
    }

    // Scan colliders around the player (same call FixedUpdate makes) and call virtual CanInteract +
    // Interact on whitelisted free classes. Main thread only.
    void auto_freebies_scan(void* di_self, uint64_t now) {
        if (!auto_freebies || !di_self || !g_ga) return;
        if (now - last_freebie_scan < 650) return;
        last_freebie_scan = now;
        double t_scan0 = qpc_ms(), t_cls = 0, t_ovl = 0;
        static uint64_t diag_last = 0;
        bool diag = (now - diag_last >= 30000);
        if (diag) diag_last = now;
        if (now - last_freebie_class_scan >= 2000) {
            last_freebie_class_scan = now;
            resolve_freebie_classes();
        }
        t_cls = qpc_ms();
        if (!fb_pot && !fb_banana && !fb_magnet && !fb_moai && !fb_tumble &&
            !fb_gift && !fb_cagekey && !fb_boombox && !fb_unlock && !fb_cage) return;

        float radius = rd<float>((uintptr_t)di_self + Off::DI_RANGE);
        if (radius < 3.0f) radius = 3.0f;
        if (radius > 10000.0f) radius = 10000.0f;
        uint32_t mask = rd<uint32_t>((uintptr_t)di_self + Off::DI_LAYER_MASK);
        if (!mask) mask = 0x21200u;

        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetPosFn)(void*, void*, void*);
        typedef void* (__fastcall* OverlapFn)(void*, float, int, int);
        typedef void* (__fastcall* GetGOFn)(void*, void*);
        typedef void* (__fastcall* GetCompFn)(void*, void*);
        typedef void  (__fastcall* InitMethodFn)(void*);
        typedef bool  (__fastcall* CanInteractFn)(void*, void*);
        typedef bool  (__fastcall* InteractFn)(void*, void*);

        // MethodInfo* for GameObject.GetComponent<BaseInteractable>() (lazy metadata slot).
        // Validate the pointer before calling the generated generic body (it dereferences
        // [mi+0x38] immediately; a stale/uninitialized slot crashed GameAssembly+0x72393A).
        uintptr_t mislot = g_ga + Off::GET_COMPONENT_MI_SLOT_RVA;
        auto mi_valid = [](uintptr_t p) -> bool {
            if (p < 0x10000 || !readable(p, 0x40)) return false;
            uintptr_t fn = rd<uintptr_t>(p);
            return fn && readable(fn, 4);
        };
        uintptr_t mi = rd<uintptr_t>(mislot);
        if (!mi_valid(mi)) {
            ((InitMethodFn)(g_ga + Off::IL2CPP_INIT_METHOD_RVA))((void*)mislot);
            mi = rd<uintptr_t>(mislot);
        }
        if (!mi_valid(mi)) {
            if (diag) log_line("freebie scan: MI slot not ready (0x%llx)", (unsigned long long)mi);
            return;
        }

        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))(di_self, nullptr);
        if (!tr) {
            if (diag) log_line("freebie scan: transform null");
            return;
        }
        float pos[3] = { 0.0f, 0.0f, 0.0f };
        ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(pos, tr, nullptr);

        std::vector<uintptr_t> cols;
        bool scan_ok = overlap_sphere_shared(pos, radius, mask, cols);
        t_ovl = qpc_ms();
        if (!scan_ok || cols.empty()) {
            if (diag) log_line("freebie scan: OverlapSphere failed pos=(%.1f,%.1f,%.1f) r=%.1f mask=0x%x",
                               pos[0], pos[1], pos[2], radius, mask);
            return;
        }
        int len = (int)cols.size();
        // Share this collider snapshot with Smart E (pressing E no longer repeats OverlapSphere).
        smart_scan_cols = cols;
        smart_scan_ms = now;
        smart_scan_radius = radius;

        int done = 0, pots_done = 0, base_n = 0, free_n = 0, cache_hits = 0, cache_miss = 0;
        for (int i = 0; i < len && done < 16; i++) {
            uintptr_t col = cols[i];
            if (!col) continue;
            // Negative cache: a collider already checked recently is almost never a
            // newly-spawned freebie; skipping GetGameObject/GetComponent keeps the scan cheap
            // when OverlapSphere returns hundreds of colliders (radius 2500). TTL is staggered
            // per pointer (8..24s) and misses are capped per scan so all 600+ entries never
            // expire and revalidate in one frame.
            uint32_t h = (uint32_t)(((col >> 4) * 2654435761u) >> 18) & 16383u;
            uint32_t jitter = (uint32_t)(((col >> 4) * 2246822519u) >> 18) & 0x3FFFu;
            if (g_fb_cache_col[h] == col && now - g_fb_cache_ts[h] < 8000u + jitter) { cache_hits++; continue; }
            if (cache_miss >= 96) break;
            cache_miss++;
            if (!readable(col + Off::OBJ_CACHED_PTR, 8) || !rd<uintptr_t>(col + Off::OBJ_CACHED_PTR)) continue;
            uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + Off::COMPONENT_GET_GAMEOBJECT_RVA))((void*)col, nullptr);
            if (!go || !readable(go + Off::OBJ_CACHED_PTR, 8) || !rd<uintptr_t>(go + Off::OBJ_CACHED_PTR)) continue;
            uintptr_t comp = (uintptr_t)((GetCompFn)(g_ga + Off::GET_COMPONENT_BASEINTERACTABLE_RVA))((void*)go, (void*)mi);
            if (!comp || !rd<uintptr_t>(comp + Off::OBJ_CACHED_PTR)) {
                g_fb_cache_col[h] = col; g_fb_cache_ts[h] = now;
                g_noint_cache_col[h] = col; g_noint_cache_ts[h] = now;
                continue;
            }
            base_n++;
            uintptr_t k = rd<uintptr_t>(comp);
            bool is_pot = false;
            const char* label = freebie_label(k, &is_pot);
            if (!label) { g_fb_cache_col[h] = col; g_fb_cache_ts[h] = now; continue; }
            free_n++;
            if (is_pot && pots_done >= 4) continue;
            if (freebie_recent_has(comp)) { g_fb_cache_col[h] = col; g_fb_cache_ts[h] = now; continue; }

            // Virtual CanInteract (BaseInteractable default true; Cage checks key, Boombox checks unused)
            uintptr_t can_fn = rd<uintptr_t>(k + Off::DI_VTABLE_CANINTERACT_PTR);
            uintptr_t can_mi = rd<uintptr_t>(k + Off::DI_VTABLE_CANINTERACT_INFO);
            if (can_fn && readable(can_fn, 4)) {
                if (!((CanInteractFn)can_fn)((void*)comp, (void*)can_mi)) { g_fb_cache_col[h] = col; g_fb_cache_ts[h] = now; continue; }
            }
            uintptr_t fn = rd<uintptr_t>(k + Off::DI_VTABLE_INTERACT_PTR);
            uintptr_t info = rd<uintptr_t>(k + Off::DI_VTABLE_INTERACT_INFO);
            if (!fn || !readable(fn, 4)) { g_fb_cache_col[h] = col; g_fb_cache_ts[h] = now; continue; }

            g_fb_cache_col[h] = col;
            g_fb_cache_ts[h] = now;
            bool interacted = ((InteractFn)fn)((void*)comp, (void*)info);
            notify_interact(comp, interacted);
            if (!interacted) continue; // e.g. already-consumed one-shot (TumbleWeed): retry later, don't blacklist
            freebie_recent_add(comp);
            if (is_pot) pots_done++;
            done++;
            freebies_collected++;
            if (freebie_log_budget > 0) {
                freebie_log_budget--;
                log_line("auto-collect: %s (0x%llx) [%d]",
                         label, (unsigned long long)comp, freebies_collected);
            }
        }
        if (diag) {
            double t_end = qpc_ms();
            log_line("freebie scan diag: pos=(%.1f,%.1f,%.1f) r=%.1f mask=0x%x colliders=%d base=%d free=%d done=%d hits=%d miss=%d ms=%.2f (cls=%.2f ovl=%.2f loop=%.2f)",
                     pos[0], pos[1], pos[2], radius, mask, len, base_n, free_n, done, cache_hits, cache_miss,
                     t_end - t_scan0, t_cls - t_scan0, t_ovl - t_cls, t_end - t_ovl);
        }
    }

    // ---- enemy no-clip -------------------------------------------------------
    // Disables Player<->Enemy layer collision so enemies cannot push/pin the player (same engine
    // call the game uses for damage i-frames). Independent of god mode; re-asserted every tick
    // because the game itself resets the pair when its i-frame window ends.
    bool resolve_layer_name(const char* name, int* out_layer) {
        if (!g_ga) return false;
        typedef void* (*StringNewFn)(const char*);
        auto string_new = (StringNewFn)GetProcAddress((HMODULE)g_ga, "il2cpp_string_new");
        if (!string_new) string_new = (StringNewFn)(g_ga + Off::IL2CPP_STRING_NEW_RVA);
        typedef int (__fastcall* NameToLayerFn)(void*, void*);
        void* s = string_new(name);
        if (!s) return false;
        int layer = ((NameToLayerFn)(g_ga + Off::LAYERMASK_NAMETOLAYER_RVA))((void*)s, nullptr);
        if (layer < 0 || layer > 31) return false;
        *out_layer = layer;
        log_line("noclip: layer %s = %d", name, layer);
        return true;
    }

    void apply_enemy_noclip() {
        if (layer_player < 0 || layer_enemy < 0) {
            if (layer_player < 0) resolve_layer_name("Player", &layer_player);
            if (layer_enemy < 0) resolve_layer_name("Enemy", &layer_enemy);
            if (layer_player < 0 || layer_enemy < 0 || layer_player == layer_enemy) return;
        }
        typedef void (__fastcall* IgnoreLayerFn)(int, int, uint8_t, void*);
        auto fn = (IgnoreLayerFn)(g_ga + Off::IGNORE_LAYER_COLLISION_RVA);
        if (enemy_noclip) {
            fn(layer_player, layer_enemy, 1, nullptr);
            if (!noclip_active) {
                noclip_active = true;
                log_line("noclip: ON (Player layer %d <-> Enemy layer %d collision ignored)",
                         layer_player, layer_enemy);
            }
        } else if (noclip_active) {
            fn(layer_player, layer_enemy, 0, nullptr);
            noclip_active = false;
            log_line("noclip: OFF (Player<->Enemy collision restored)");
        }
    }

    void restore_noclip_on_shutdown() {
        if (!noclip_active) return;
        if (layer_player < 0 || layer_enemy < 0 || layer_player == layer_enemy || !g_ga) return;
        typedef void (__fastcall* IgnoreLayerFn)(int, int, uint8_t, void*);
        ((IgnoreLayerFn)(g_ga + Off::IGNORE_LAYER_COLLISION_RVA))(layer_player, layer_enemy, 0, nullptr);
        noclip_active = false;
    }

    // Monster-drop chests (OpenChest): trigger-based chests dropped by enemies. Normally the
    // player must touch them; we open ready ones anywhere on the map by calling the game's own
    // skip-animation path (ChestUtility::OpenChestNoAnimation), deactivating the object and firing
    // OpenChest.A_Open (item effects such as Credit Card Green subscribe to it). Main thread only.
    void auto_dropped_chests_scan(uint64_t now) {
        if (!auto_freebies || !g_ga) return;
        if (now - last_dropped_chest_scan < 300) return;
        last_dropped_chest_scan = now;
        if (!openchest_klass) {
            openchest_klass = il2cpp_class(Off::OPENCHEST_CLASS_NS, Off::OPENCHEST_CLASS_NAME);
            if (openchest_klass) {
                uintptr_t st = rd<uintptr_t>(openchest_klass + Off::KLASS_STATIC_FIELDS);
                uintptr_t del = st ? rd<uintptr_t>(st) : 0;
                log_line("openchest class = 0x%llx static=%llx A_Open=%llx",
                         (unsigned long long)openchest_klass, (unsigned long long)st,
                         (unsigned long long)del);
            }
        }
        if (!openchest_klass) return;

        uintptr_t cands[64];
        int n = 0;
        AcquireSRWLockShared(&g_oc_lock);
        n = g_oc_cand_count;
        if (n > 64) n = 64;
        for (int i = 0; i < n; i++) cands[i] = g_oc_cands[i];
        ReleaseSRWLockShared(&g_oc_lock);
        if (n <= 0) return;

        if (!my_time_static) {
            uintptr_t mk = resolve_class(Off::SLOT_MY_TIME, "MyTime");
            if (mk) my_time_static = rd<uintptr_t>(mk + Off::KLASS_STATIC_FIELDS);
        }
        float now_time = my_time_static ? rd<float>(my_time_static + Off::MYTIME_TIME_FIELD) : 0.0f;

        typedef void* (__fastcall* GetGOFn)(void*, void*);
        typedef bool  (__fastcall* ActiveSelfFn)(void*, void*);
        typedef void  (__fastcall* SetActiveFn)(void*, uint8_t, void*);
        typedef void  (__fastcall* OpenNoAnimFn)(int, void*);

        int done = 0;
        for (int i = 0; i < n && done < 16; i++) {
            uintptr_t c = cands[i];
            bool ok = c && readable(c, 0x30) && rd<uintptr_t>(c) == openchest_klass &&
                      rd<uint64_t>(c + 8) == 0 && rd<uintptr_t>(c + 0x10) != 0 &&
                      rd<uint8_t>(c + Off::OPENCHEST_PICKEDUP_FIELD) == 0;
            int ctype = ok ? rd<int>(c + Off::OPENCHEST_TYPE_FIELD) : -1;
            if (!ok || ctype < 0 || ctype > 2) continue;
            uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + Off::COMPONENT_GET_GAMEOBJECT_RVA))((void*)c, nullptr);
            if (!go || !((ActiveSelfFn)(g_ga + Off::GAMEOBJECT_GET_ACTIVE_SELF_RVA))((void*)go, nullptr)) continue;
            float ready = rd<float>(c + Off::OPENCHEST_READY_FIELD);
            if (now_time > 0.0f && ready == ready && ready > now_time) continue; // wait out drop delay

            // Grant the chest item via the game's own no-animation path.
            ((OpenNoAnimFn)(g_ga + Off::CHEST_OPEN_NO_ANIM_RVA))(ctype, nullptr);
            // Deactivate the chest object.
            ((SetActiveFn)(g_ga + Off::GAMEOBJECT_SET_ACTIVE_RVA))((void*)go, 0, nullptr);
            // Fire OpenChest.A_Open (static Action) exactly like OpenChest::OnTriggerStay does.
            uintptr_t st = rd<uintptr_t>(openchest_klass + Off::KLASS_STATIC_FIELDS);
            uintptr_t del = st ? rd<uintptr_t>(st) : 0;
            if (del && readable(del + 0x48, 8)) {
                uintptr_t fn = rd<uintptr_t>(del + 0x18);
                uintptr_t rdx = rd<uintptr_t>(del + 0x28);
                uintptr_t rcx = rd<uintptr_t>(del + 0x40);
                if (fn && readable(fn, 4)) ((void (__fastcall*)(void*, void*))fn)((void*)rcx, (void*)rdx);
            }
            uint8_t one = 1;
            write_mem(c + Off::OPENCHEST_PICKEDUP_FIELD, &one, 1);
            done++;
            dropped_chests++;
            if (dropped_chest_log_budget > 0) {
                dropped_chest_log_budget--;
                log_line("auto-open dropped chest: type=%d (0x%llx) [%d]",
                         ctype, (unsigned long long)c, dropped_chests);
            }
        }
    }

    // ChargeShrine: force the "player in zone" byte (+0x12D) on every live shrine so they charge
    // even when the player is far away; Update() then fills chargeProgress and completes them,
    // which pops the upgrade reward encounter (EncounterWindows::AddEncounter(1)).
    void apply_charge_shrines(uint64_t now) {
        if (!shrine_charge || !g_ga) return;
        if (now - last_shrine_force < 250) return;
        last_shrine_force = now;
        if (!chargeshrine_klass) {
            chargeshrine_klass = il2cpp_class(Off::CHARGESHRINE_CLASS_NS, Off::CHARGESHRINE_CLASS_NAME);
            if (chargeshrine_klass)
                log_line("chargeshine class = 0x%llx", (unsigned long long)chargeshrine_klass);
        }
        if (!chargeshrine_klass) return;

        uintptr_t cands[128];
        int n = 0;
        AcquireSRWLockShared(&g_oc_lock);
        n = g_cs_cand_count;
        if (n > 128) n = 128;
        for (int i = 0; i < n; i++) cands[i] = g_cs_cands[i];
        ReleaseSRWLockShared(&g_oc_lock);
        if (n <= 0) return;

        typedef void* (__fastcall* GetGOFn)(void*, void*);
        typedef bool  (__fastcall* ActiveSelfFn)(void*, void*);
        for (int i = 0; i < n; i++) {
            uintptr_t c = cands[i];
            bool ok = c && readable(c + Off::CS_IN_RANGE_FIELD, 1) &&
                      rd<uintptr_t>(c) == chargeshrine_klass &&
                      rd<uint64_t>(c + 8) == 0 && rd<uintptr_t>(c + 0x10) != 0;
            if (!ok) continue;
            if (rd<uint8_t>(c + Off::CS_COMPLETED_FIELD) != 0) continue;
            if (rd<uint8_t>(c + Off::CS_REWARD_GIVEN_FIELD) != 0) continue;
            float base = rd<float>(c + Off::CS_CHARGE_TIME_FIELD);
            float cur = rd<float>(c + Off::CS_CURRENT_CHARGE_FIELD);
            float prog = rd<float>(c + Off::CS_PROGRESS_FIELD);
            if (!(base > 0.0f) || base > 1e6f) continue;
            if (!(prog >= 0.0f) || prog >= 1.0f) continue;
            if (!(cur > 0.0f) || cur > 1e6f) {
                // effective charge duration is normally initialized on trigger enter; use base
                if (!write_mem(c + Off::CS_CURRENT_CHARGE_FIELD, &base, 4)) continue;
                cur = base;
            }
            uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + Off::COMPONENT_GET_GAMEOBJECT_RVA))((void*)c, nullptr);
            if (!go || !((ActiveSelfFn)(g_ga + Off::GAMEOBJECT_GET_ACTIVE_SELF_RVA))((void*)go, nullptr)) continue;
            if (rd<uint8_t>(c + Off::CS_IN_RANGE_FIELD) == 0) {
                uint8_t one = 1;
                if (!write_mem(c + Off::CS_IN_RANGE_FIELD, &one, 1)) continue;
                shrines_forced++;
                if (shrine_log_budget > 0) {
                    shrine_log_budget--;
                    log_line("charge shrine in-range forced: 0x%llx base=%.1fs cur=%.1fs prog=%.2f [%d]",
                             (unsigned long long)c, base, cur, prog, shrines_forced);
                }
            }
        }
    }

    // ---- powerup auto-pickup magnet ------------------------------------------
    // Pickup::OnTriggerStay ignores non-XP/Gold pickups farther than 4 units (dist^2 > 16) even
    // when they overlap the player's huge DetectPickups sphere. NOP the `72 18` (jb) so powerups,
    // health and silver get pulled exactly like XP/gold within the pickup radius.
    void apply_auto_magnet(bool on) {
        if (!g_ga) return;
        uintptr_t site = g_ga + Off::PICKUP_OTSTAY_JB_RVA;
        if (on) {
            if (auto_magnet_patched) return;
            if (!readable(site, 2)) return;
            uint8_t b[2];
            memcpy(b, (void*)site, 2);
            if (b[0] == 0x90 && b[1] == 0x90) {
                // already patched (leftover from a previous overlay instance): adopt
                auto_magnet_orig[0] = 0x72;
                auto_magnet_orig[1] = 0x18;
                auto_magnet_patched = true;
                return;
            }
            if (b[0] != 0x72 || b[1] != 0x18) return; // unexpected code, leave untouched
            uint8_t nop[2] = { 0x90, 0x90 };
            if (write_mem(site, nop, 2, true)) {
                auto_magnet_orig[0] = b[0];
                auto_magnet_orig[1] = b[1];
                auto_magnet_patched = true;
                log_line("powerup magnet: OnTriggerStay distance gate NOPed (powerups pulled like XP)");
            }
        } else if (auto_magnet_patched) {
            write_mem(site, auto_magnet_orig, 2, true);
            auto_magnet_patched = false;
            log_line("powerup magnet: OnTriggerStay distance gate restored");
        }
    }

    void restore_auto_magnet_on_shutdown() {
        if (auto_magnet_patched && g_ga) {
            write_mem(g_ga + Off::PICKUP_OTSTAY_JB_RVA, auto_magnet_orig, 2, true);
            auto_magnet_patched = false;
        }
    }

    // ---- powerup spawner (main thread) ---------------------------------------
    uintptr_t find_pickup_manager() {
        if (!pickup_mgr_klass) pickup_mgr_klass = il2cpp_class("", "PickupManager");
        if (pickup_mgr_klass) {
            uintptr_t st = rd<uintptr_t>(pickup_mgr_klass + Off::KLASS_STATIC_FIELDS);
            if (st) {
                uintptr_t cand = rd<uintptr_t>(st + Off::PICKUP_MANAGER_INSTANCE_STATIC_OFF);
                if (cand && rd<uintptr_t>(cand) == pickup_mgr_klass &&
                    rd<uintptr_t>(cand + Off::OBJ_CACHED_PTR) != 0)
                    return cand;
            }
        }
        // fallback: PoolManager static block -> PickupManager instance
        uintptr_t pool_k = resolve_class(Off::POOL_MANAGER_SLOT, "PoolManager");
        if (pool_k) {
            uintptr_t st = rd<uintptr_t>(pool_k + Off::KLASS_STATIC_FIELDS);
            if (st) {
                uintptr_t cand = rd<uintptr_t>(st + Off::POOLMGR_PICKUP_MANAGER_OFF);
                char nm[64];
                if (cand && rd<uintptr_t>(cand + Off::OBJ_CACHED_PTR) != 0 &&
                    klass_name(rd<uintptr_t>(cand), nm, sizeof(nm)) && strcmp(nm, "PickupManager") == 0)
                    return cand;
            }
        }
        return 0;
    }

    void process_powerup_requests(void* di_self) {
        if (!g_ga || !di_self) return;
        LONG h = InterlockedCompareExchange(&g_pu_head, 0, 0);
        LONG t = InterlockedCompareExchange(&g_pu_tail, 0, 0);
        if (h == t) return;

        uintptr_t pm = find_pickup_manager();
        if (!pm) {
            static uint64_t last_log = 0;
            uint64_t now = GetTickCount64();
            if (now - last_log > 5000) {
                last_log = now;
                log_line("powerup spawn: PickupManager instance not found (dropping %ld requests)", t - h);
            }
            InterlockedExchange(&g_pu_head, t);
            return;
        }

        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetPosFn)(void*, void*, void*);
        typedef void* (__fastcall* SpawnPickupFn)(void*, int, void*, int, uint8_t, float);
        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))(di_self, nullptr);
        if (!tr) return;
        float base_pos[3] = { 0.0f, 0.0f, 0.0f };
        ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(base_pos, tr, nullptr);

        int done = 0;
        while (h != t && done < 16) {
            int etype = g_pu_queue[h & 63];
            InterlockedIncrement(&g_pu_head);
            h++;
            float pos[3] = { base_pos[0], base_pos[1], base_pos[2] };
            uintptr_t pk = (uintptr_t)((SpawnPickupFn)(g_ga + Off::PICKUP_MANAGER_SPAWN_RVA))(
                (void*)pm, etype, pos, 0, 0, 0.0f);
            done++;
            powerups_spawned++;
            log_line("powerup spawned: EPickup %d pickup=0x%llx pos=(%.1f,%.1f,%.1f)",
                     etype, (unsigned long long)pk, pos[0], pos[1], pos[2]);
            t = InterlockedCompareExchange(&g_pu_tail, 0, 0);
        }
    }

    // ---- smart E interaction priority ---------------------------------------
    // Hooked from DetectInteractables::TryInteract right before the original runs. Scans all
    // BaseInteractables in interaction range (the same OverlapSphere FixedUpdate uses) and
    // replaces currentInteractable with the best actionable target using a distance + view
    // weighted utility score (lower wins):
    //   base priority: free items 0.0 / free shrines 0.05 / free chest 0.30 /
    //                  corrupt 1.50 > ghost 1.60 > normal 1.70 / microwave 1.68..2.00 /
    //                  menu shrines 2.30 / trader 2.50 / game-prompted special 7.00
    //   distance penalty: 4*log10(1 + dist/10) - logarithmic fade with distance
    //   view penalty: 1.5 * angle / (1 + log10(1 + dist/10)) where angle is the ground-plane
    //                 angle from the camera look direction to the target (0 = looked at, pi =
    //                 behind). The same log distance factor scales view importance DOWN with
    //                 distance: nearby targets strongly follow where the player looks, far
    //                 targets are decided mostly by base priority and distance.
    // Unaffordable chests / unusable interactables (CanInteract false) are skipped; if nothing
    // actionable is in range currentInteractable is cleared so E never sticks on "Can't afford".

    // Camera look direction: PlayerCamera.Instance (static) -> camera field (+0x50) ->
    // Component.transform -> Transform.forward. Falls back to PlayerCamera's own transform.
    bool get_view_forward(float out[3]) {
        out[0] = out[1] = out[2] = 0.0f;
        if (!g_ga || !player_camera_klass || !g_il2cpp_class_get_field_from_name ||
            !g_il2cpp_field_static_get_value) return false;
        void* fld = g_il2cpp_class_get_field_from_name((void*)player_camera_klass, "Instance");
        if (!fld) return false;
        uintptr_t inst = 0;
        g_il2cpp_field_static_get_value(fld, &inst);
        if (!inst || !readable(inst + 0x50, 8)) return false;
        uintptr_t cam = rd<uintptr_t>(inst + 0x50);
        uintptr_t src = (cam && !unity_obj_dead(cam)) ? cam : inst;
        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetFwdFn)(void*, void*, void*);
        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))((void*)src, nullptr);
        if (!tr) return false;
        float f[3] = { 0.0f, 0.0f, 0.0f };
        ((GetFwdFn)(g_ga + Off::TRANSFORM_GET_FORWARD_RVA))(f, tr, nullptr);
        if (f[0] != f[0] || f[1] != f[1] || f[2] != f[2]) return false;
        float l2 = f[0] * f[0] + f[1] * f[1] + f[2] * f[2];
        if (l2 < 1e-6f) return false;
        out[0] = f[0]; out[1] = f[1]; out[2] = f[2];
        return true;
    }

    void select_best_interactable(void* di_self) {
        if (!smart_interact || !g_ga || !di_self) return;
        if (!chest_klass) chest_klass = il2cpp_class(Off::CHEST_CLASS_NAMESPACE, Off::CHEST_CLASS_NAME);
        if (!shady_klass) {
            shady_klass = il2cpp_class("", "InteractableShadyGuy");
            if (shady_klass) log_line("smart E: InteractableShadyGuy class = 0x%llx", (unsigned long long)shady_klass);
        }
        if (!microwave_klass) {
            microwave_klass = il2cpp_class("", "InteractableMicrowave");
            if (microwave_klass) log_line("smart E: InteractableMicrowave class = 0x%llx", (unsigned long long)microwave_klass);
        }
        if (!smart_classes_resolved) {
            smart_classes_resolved = true;
            static const char* kMenuNames[] = { "InteractableShrineBalance", "InteractableShrineMoai" };
            for (const char* nm : kMenuNames) {
                uintptr_t k = il2cpp_class("", nm);
                if (k && menu_class_count < 4) menu_klasses[menu_class_count++] = k;
            }
            // Progression / encounter triggers: NEVER scan-selected; only trusted via the game's
            // own currentInteractable (valid E prompt) and scored LAST.
            static const char* kSpecialNames[] = {
                "InteractableBossSpawner", "InteractableBossSpawnerFinal",
                "InteractablePortal", "InteractablePortalFinal",
                "InteractableCrypt", "InteractableCryptLeave", "InteractableGhostBossLeave",
                "InteractableCoffin", "InteractableDesertGrave", "InteractableGravestone",
                "InteractableSkeletonKingStatue", "InteractableCharacterFight", "InteractableEgg",
            };
            for (const char* nm : kSpecialNames) {
                uintptr_t k = il2cpp_class("", nm);
                if (k && special_class_count < 16) {
                    special_names[special_class_count] = nm;
                    special_klasses[special_class_count++] = k;
                }
                if (k && !strcmp(nm, "InteractableBossSpawner")) boss_spawner_klass = k;
                if (k && !strcmp(nm, "InteractableBossSpawnerFinal")) boss_spawner_final_klass = k;
            }
            shrine_greed_klass = il2cpp_class("", "InteractableShrineGreed");
            shrine_cursed_klass = il2cpp_class("", "InteractableShrineCursed");
            shrine_challenge_klass = il2cpp_class("", "InteractableShrineChallenge");
            player_camera_klass = il2cpp_class("", "PlayerCamera");
            resolve_freebie_classes();
            log_line("smart E: classes resolved: menu=%d special=%d shrines(greed=%d cursed=%d challenge=%d) camera=%d",
                     menu_class_count, special_class_count,
                     shrine_greed_klass ? 1 : 0, shrine_cursed_klass ? 1 : 0, shrine_challenge_klass ? 1 : 0,
                     player_camera_klass ? 1 : 0);
        }

        float radius = rd<float>((uintptr_t)di_self + Off::DI_RANGE);
        if (radius < 3.0f) radius = 3.0f;
        if (radius > 10000.0f) radius = 10000.0f;
        uint32_t mask = rd<uint32_t>((uintptr_t)di_self + Off::DI_LAYER_MASK);
        if (!mask) mask = 0x21200u;

        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetPosFn)(void*, void*, void*);
        typedef void* (__fastcall* OverlapFn)(void*, float, int, int);
        typedef void* (__fastcall* GetGOFn)(void*, void*);
        typedef void* (__fastcall* GetCompFn)(void*, void*);
        typedef void  (__fastcall* InitMethodFn)(void*);
        typedef bool  (__fastcall* CanInteractFn)(void*, void*);
        typedef bool  (__fastcall* CanAffordFn)(void*, void*);
        typedef float (__fastcall* GetPriceFn)(void*, void*);

        uintptr_t mislot = g_ga + Off::GET_COMPONENT_MI_SLOT_RVA;
        uintptr_t mi = rd<uintptr_t>(mislot);
        if (mi < 0x10000) {
            ((InitMethodFn)(g_ga + Off::IL2CPP_INIT_METHOD_RVA))((void*)mislot);
            mi = rd<uintptr_t>(mislot);
        }
        if (mi < 0x10000) return;

        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))(di_self, nullptr);
        if (!tr) return;
        float ppos[3] = { 0.0f, 0.0f, 0.0f };
        ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(ppos, tr, nullptr);

        uint64_t scan_now = GetTickCount64();
        std::vector<uintptr_t> cols;
        if (!smart_scan_cols.empty() && scan_now - smart_scan_ms <= 1200 &&
            fabsf(smart_scan_radius - radius) < 1.0f) {
            cols = smart_scan_cols;
        } else if (!overlap_sphere_shared(ppos, radius, mask, cols)) {
            return;
        }
        int ncols = (int)cols.size();
        if (ncols <= 0) return;
        float r2 = radius * radius;

        // player gold (for paid microwave affordability)
        float gold = -1.0f;
        {
            uintptr_t mpk = rd<uintptr_t>(g_ga + Off::MYPLAYER_SLOT_RVA);
            char nm[64];
            if (mpk && klass_name(mpk, nm, sizeof(nm)) && strcmp(nm, "MyPlayer") == 0) {
                uintptr_t st = rd<uintptr_t>(mpk + Off::KLASS_STATIC_FIELDS);
                uintptr_t mp = st ? rd<uintptr_t>(st + 0x8) : 0;
                uintptr_t inv = mp ? rd<uintptr_t>(mp + Off::MYPLAYER_INVENTORY_OFF) : 0;
                if (inv) gold = rd<float>(inv + Off::PLAYER_INV_GOLD_OFF);
            }
        }

        // Distance + view-aware utility score (lower wins): priority + 4*log10(1 + dist/10)
        // + 1.5*angle/(1 + log10(1 + dist/10)); see comment above select_best_interactable.
        float view_fwd[3] = { 0.0f, 0.0f, 0.0f };
        bool has_view = get_view_forward(view_fwd);
        auto score_candidate = [&](float prio, float dx, float dy, float dz, float d2,
                                   float* out_ang, float* out_vpen) -> float {
            float dist = sqrtf(d2 > 0.0f ? d2 : 0.0f);
            float logd = log10f(1.0f + dist / 10.0f);
            float ang = 0.0f, vpen = 0.0f;
            if (has_view) {
                float dot;
                float th = sqrtf(dx * dx + dz * dz);
                float fh = sqrtf(view_fwd[0] * view_fwd[0] + view_fwd[2] * view_fwd[2]);
                if (th > 1e-4f && fh > 0.15f) {
                    dot = (dx * view_fwd[0] + dz * view_fwd[2]) / (th * fh);
                } else if (dist > 1e-4f) {
                    dot = (dx * view_fwd[0] + dy * view_fwd[1] + dz * view_fwd[2]) / dist;
                } else {
                    dot = 1.0f;
                }
                if (dot > 1.0f) dot = 1.0f; else if (dot < -1.0f) dot = -1.0f;
                ang = acosf(dot);
                vpen = 1.5f * ang / (1.0f + logd);
            }
            if (out_ang) *out_ang = ang;
            if (out_vpen) *out_vpen = vpen;
            return prio + 4.0f * logd + vpen;
        };
        uintptr_t best_comp = 0;
        float best_score = 1e30f, best_d2 = 0.0f, best_prio = 0.0f;
        float best_ang = 0.0f, best_vpen = 0.0f;
        const char* best_label = "";
        bool best_is_free = false;
        bool best_is_boss = false;

        for (int i = 0; i < ncols; i++) {
            uintptr_t col = cols[i];
            if (!col) continue;
            uint32_t nh = (uint32_t)(((col >> 4) * 2654435761u) >> 18) & 16383u;
            uint32_t nj = (uint32_t)(((col >> 4) * 2246822519u) >> 18) & 0x3FFFu;
            if (g_noint_cache_col[nh] == col && scan_now - g_noint_cache_ts[nh] < 8000u + nj) continue;
            uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + Off::COMPONENT_GET_GAMEOBJECT_RVA))((void*)col, nullptr);
            if (!go) continue;
            uintptr_t comp = (uintptr_t)((GetCompFn)(g_ga + Off::GET_COMPONENT_BASEINTERACTABLE_RVA))((void*)go, (void*)mi);
            if (!comp || !rd<uintptr_t>(comp + Off::OBJ_CACHED_PTR)) {
                g_noint_cache_col[nh] = col; g_noint_cache_ts[nh] = scan_now;
                continue;
            }
            if (unity_obj_dead(comp)) continue;

            uintptr_t k = rd<uintptr_t>(comp);
            float prio = 100.0f;
            int quality = 0;
            const char* label = "";
            bool is_free_fallback = false;
            bool is_chest = chest_klass && k == chest_klass;
            bool is_trader = shady_klass && k == shady_klass;
            bool is_microwave = microwave_klass && k == microwave_klass;
            bool is_free_shrine = (shrine_greed_klass && k == shrine_greed_klass) ||
                                  (shrine_cursed_klass && k == shrine_cursed_klass) ||
                                  (shrine_challenge_klass && k == shrine_challenge_klass);

            if (is_chest) {
                int ctype = rd<int>(comp + Off::CHEST_TYPE_FIELD);
                if (rd<uint8_t>(comp + Off::CHEST_OPENING_FIELD) != 0) continue;
                if (ctype == 2 || ctype == 3) {
                    prio = 0.30f; quality = 0; label = "free_chest";
                } else {
                    if (!((CanAffordFn)(g_ga + Off::CHEST_CANAFFORD_RVA))((void*)comp, nullptr)) continue;
                    if (ctype == 1) { quality = 3; label = "corrupt_chest"; }
                    else if (ctype == 4) { quality = 2; label = "ghost_chest"; }
                    else { quality = 1; label = "normal_chest"; }
                    prio = 1.80f - 0.10f * (float)quality; // corrupt 1.50 > ghost 1.60 > normal 1.70
                }
            } else {
                uintptr_t can_fn = rd<uintptr_t>(k + Off::DI_VTABLE_CANINTERACT_PTR);
                uintptr_t can_mi = rd<uintptr_t>(k + Off::DI_VTABLE_CANINTERACT_INFO);
                bool can = true;
                if (can_fn && readable(can_fn, 4))
                    can = ((CanInteractFn)can_fn)((void*)comp, (void*)can_mi);
                if (!can) continue;
                bool is_menu = false;
                bool is_special_scan = false;
                for (int j = 0; j < menu_class_count; j++) if (k == menu_klasses[j]) { is_menu = true; break; }
                for (int j = 0; j < special_class_count; j++) if (k == special_klasses[j]) { is_special_scan = true; break; }
                if (is_special_scan) continue; // never scan-select progression specials
                if (is_trader) {
                    prio = 2.50f; label = "trader";
                } else if (is_menu) {
                    prio = 2.30f; quality = 1; label = "menu_shrine";
                } else if (is_microwave) {
                    float price = ((GetPriceFn)(g_ga + Off::MICROWAVE_GETPRICE_RVA))((void*)comp, nullptr);
                    if (!(price == price) || price < 0.0f) continue;
                    if (price > 0.0f && (gold < 0.0f || gold + 0.01f < price)) continue;
                    int rarity = rd<int>(comp + Off::MICROWAVE_RARITY_FIELD);
                    if (rarity < 0 || rarity > 4) rarity = 0;
                    quality = rarity;
                    prio = 2.00f - 0.08f * (float)rarity;
                    label = "microwave";
                } else if (is_free_shrine) {
                    if (freebie_recent_has(comp)) continue;
                    prio = 0.05f; label = (k == shrine_greed_klass) ? "shrine_greed"
                                        : (k == shrine_cursed_klass ? "shrine_cursed" : "shrine_challenge");
                    is_free_fallback = true;
                } else if (freebie_label(k, nullptr) != nullptr) {
                    if (freebie_recent_has(comp)) continue;
                    if (fb_tumble && k == fb_tumble && rd<uint8_t>(comp + 0x58) != 0) continue;
                    prio = 0.0f; label = "free";
                    is_free_fallback = true;
                } else {
                    continue; // unknown BaseInteractable: only game's own E prompt may handle it
                }
            }
            if (best_comp && prio >= best_score) continue;
            void* ctr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))((void*)comp, nullptr);
            if (!ctr) continue;
            float cpos[3] = { 0.0f, 0.0f, 0.0f };
            ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(cpos, ctr, nullptr);
            float dx = cpos[0] - ppos[0], dy = cpos[1] - ppos[1], dz = cpos[2] - ppos[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > r2 + 1.0f) continue;
            float ang = 0.0f, vpen = 0.0f;
            float score = score_candidate(prio, dx, dy, dz, d2, &ang, &vpen);
            if (!best_comp || score < best_score || (score == best_score && d2 < best_d2)) {
                best_comp = comp; best_score = score; best_d2 = d2; best_prio = prio;
                best_ang = ang; best_vpen = vpen;
                best_label = label; best_is_free = is_free_fallback;
            }
        }

        uintptr_t cur = rd<uintptr_t>((uintptr_t)di_self + Off::DI_CURRENT_INTERACTABLE);
        // Game-selected special (valid prompt): only candidate from special classes; scored last.
        uintptr_t special_comp = 0;
        float special_score = 1e30f, special_d2 = 0.0f, special_ang = 0.0f, special_vpen = 0.0f;
        const char* special_label = "";
        if (cur && readable(cur, 0x18)) {
            uintptr_t ck0 = rd<uintptr_t>(cur);
            int spidx = -1;
            for (int j = 0; j < special_class_count; j++) if (ck0 == special_klasses[j]) { spidx = j; break; }
            if (spidx >= 0) {
                bool used_boss = ((boss_spawner_klass && ck0 == boss_spawner_klass) ||
                                  (boss_spawner_final_klass && ck0 == boss_spawner_final_klass)) &&
                                 boss_spawn_used_has(cur);
                bool can = true;
                uintptr_t can_fn = rd<uintptr_t>(ck0 + Off::DI_VTABLE_CANINTERACT_PTR);
                uintptr_t can_mi = rd<uintptr_t>(ck0 + Off::DI_VTABLE_CANINTERACT_INFO);
                if (can_fn && readable(can_fn, 4))
                    can = ((CanInteractFn)can_fn)((void*)cur, (void*)can_mi);
                if (!used_boss && can) {
                    void* ctr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))((void*)cur, nullptr);
                    if (ctr) {
                        float cpos[3] = { 0.0f, 0.0f, 0.0f };
                        ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(cpos, ctr, nullptr);
                        float dx = cpos[0] - ppos[0], dy = cpos[1] - ppos[1], dz = cpos[2] - ppos[2];
                        float d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 <= r2 + 1.0f) {
                            special_comp = cur;
                            special_score = score_candidate(7.0f, dx, dy, dz, d2, &special_ang, &special_vpen);
                            special_d2 = d2;
                            special_label = special_names[spidx] ? special_names[spidx] : "special";
                        }
                    }
                }
            }
        }

        last_smart_free = 0;
        last_smart_boss = 0;
        // Progression specials (portals, stage exits, BossSpawnerFinal, crypts...) must never
        // beat a real actionable target: they are only kept when Smart E found nothing else.
        bool choose_best = best_comp != 0;
        if (choose_best) {
            if (cur != best_comp)
                write_mem((uintptr_t)di_self + Off::DI_CURRENT_INTERACTABLE, &best_comp, 8);
            if (best_is_free) last_smart_free = best_comp;
            smart_interact_count++;
            log_line("smart E: %s (0x%llx) score=%.2f prio=%.2f dist=%.1f ang=%.0f vpen=%.2f view=%d special=%s(score=%.2f)",
                     best_label, (unsigned long long)best_comp, best_score, best_prio, sqrtf(best_d2),
                     best_ang * 57.29578f, best_vpen, has_view ? 1 : 0,
                     special_comp ? special_label : "none", special_comp ? special_score : -1.0f);
        } else if (special_comp) {
            if ((boss_spawner_klass && rd<uintptr_t>(special_comp) == boss_spawner_klass) ||
                (boss_spawner_final_klass && rd<uintptr_t>(special_comp) == boss_spawner_final_klass))
                last_smart_boss = special_comp;
            log_line("smart E: keep game special %s (0x%llx) score=%.2f dist=%.1f ang=%.0f vpen=%.2f view=%d (best=%s score=%.2f)",
                     special_label, (unsigned long long)special_comp, special_score, sqrtf(special_d2),
                     special_ang * 57.29578f, special_vpen, has_view ? 1 : 0,
                     best_comp ? best_label : "none", best_comp ? best_score : -1.0f);
        } else if (cur) {
            // Nothing actionable: clear unaffordable/opening chest so E never sticks on Can't afford.
            uintptr_t ck = rd<uintptr_t>(cur);
            bool clear_cur = false;
            if (chest_klass && ck == chest_klass) {
                bool afford = ((CanAffordFn)(g_ga + Off::CHEST_CANAFFORD_RVA))((void*)cur, nullptr);
                if (!afford || rd<uint8_t>(cur + Off::CHEST_OPENING_FIELD) != 0) clear_cur = true;
            }
            if (clear_cur) {
                uintptr_t zero = 0;
                write_mem((uintptr_t)di_self + Off::DI_CURRENT_INTERACTABLE, &zero, 8);
            }
        }
    }

    // ---- perma Stonks --------------------------------------------------------
    // Stonks powerup = temporary status effect (all enemy kills give gold directly). Refresh it
    // before it expires by calling PlayerStatusEffects.OnPickupTriggered(self, EPickup.Stonks=8)
    // (the same call a Stonks pickup makes). Instance chain: MyPlayer static+8 -> +0x90
    // PlayerInventory -> +0x38 PlayerStatusEffects (re-read every time; new runs/new objects).
    void apply_perma_stonks(uint64_t now) {
        if (!perma_stonks || !g_ga) return;
        if (!potato_static || rd<uint32_t>(potato_static + Off::POTATO_IS_RUNNING) == 0) return;
        if (now - last_stonks_refresh < 3000) return;
        last_stonks_refresh = now;
        uintptr_t mpk = rd<uintptr_t>(g_ga + Off::MYPLAYER_SLOT_RVA);
        char nm[64];
        if (!mpk || !klass_name(mpk, nm, sizeof(nm)) || strcmp(nm, "MyPlayer") != 0) return;
        uintptr_t st = rd<uintptr_t>(mpk + Off::KLASS_STATIC_FIELDS);
        uintptr_t mp = st ? rd<uintptr_t>(st + 0x8) : 0;
        uintptr_t inv = mp ? rd<uintptr_t>(mp + Off::MYPLAYER_INVENTORY_OFF) : 0;
        uintptr_t pse = inv ? rd<uintptr_t>(inv + Off::PLAYER_STATUS_EFFECTS_OFF) : 0;
        if (!pse || !rd<uintptr_t>(pse + Off::OBJ_CACHED_PTR)) return;
        if (!klass_name(rd<uintptr_t>(pse), nm, sizeof(nm)) || strcmp(nm, "PlayerStatusEffects") != 0) return;
        typedef void (__fastcall* OnPickupTriggeredFn)(void*, int);
        ((OnPickupTriggeredFn)(g_ga + Off::PLAYER_STATUS_ON_PICKUP_TRIGGERED_RVA))((void*)pse, Off::EPICKUP_STONKS);
        stonks_refreshes++;
        if (stonks_log_budget > 0) {
            stonks_log_budget--;
            log_line("perma stonks: refreshed via OnPickupTriggered(8) [%d]", stonks_refreshes);
        }
    }

    // ---- auto-open affordable chests (same priority as smart E: best -> worst) ----
    // Scans colliders in the interact range every 1000ms, picks the best chest the same way
    // select_best_interactable does (free chests first, then paid: corrupt q3 > ghost q2 >
    // normal q1, nearest on ties) and triggers it through the game's own TryInteract path.
    void auto_chest_scan(void* di_self, uint64_t now) {
        if (!auto_chests || !g_ga || !di_self) return;
        if (now - last_auto_chest < 3000u) return;
        last_auto_chest = now;
        if (!chest_klass) chest_klass = il2cpp_class(Off::CHEST_CLASS_NAMESPACE, Off::CHEST_CLASS_NAME);
        if (!chest_klass) return;
        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetPosFn)(void*, void*, void*);
        typedef void* (__fastcall* OverlapFn)(void*, float, int, int);
        typedef void* (__fastcall* GetGOFn)(void*, void*);
        typedef void* (__fastcall* GetCompFn)(void*, void*);
        typedef void  (__fastcall* InitMethodFn)(void*);
        typedef bool  (__fastcall* CanAffordFn)(void*, void*);
        uintptr_t mislot = g_ga + Off::GET_COMPONENT_MI_SLOT_RVA;
        auto mi_valid = [](uintptr_t p) -> bool {
            if (p < 0x10000 || !readable(p, 0x40)) return false;
            uintptr_t fn = rd<uintptr_t>(p);
            return fn && readable(fn, 4);
        };
        uintptr_t mi = rd<uintptr_t>(mislot);
        if (!mi_valid(mi)) {
            ((InitMethodFn)(g_ga + Off::IL2CPP_INIT_METHOD_RVA))((void*)mislot);
            mi = rd<uintptr_t>(mislot);
        }
        if (!mi_valid(mi)) return;
        float radius = rd<float>((uintptr_t)di_self + Off::DI_RANGE);
        if (radius < 3.0f) radius = 3.0f;
        if (radius > 10000.0f) radius = 10000.0f;
        float r2 = radius * radius;
        uint32_t mask = rd<uint32_t>((uintptr_t)di_self + Off::DI_LAYER_MASK);
        if (!mask) mask = 0x21200u;
        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))(di_self, nullptr);
        if (!tr) return;
        float ppos[3] = { 0.0f, 0.0f, 0.0f };
        ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(ppos, tr, nullptr);
        std::vector<uintptr_t> cols;
        if (!overlap_sphere_shared(ppos, radius, mask, cols)) return;
        int len = (int)cols.size();
        if (len <= 0) return;

        uintptr_t best = 0;
        int best_tier = 99, best_q = -1;
        float best_d2 = 1e30f;
        const char* best_label = "";
        for (int i = 0; i < len; i++) {
            uintptr_t col = cols[i];
            if (!col) continue;
            uint32_t ch = (uint32_t)(((col >> 4) * 2654435761u) >> 18) & 16383u;
            uint32_t cj = (uint32_t)(((col >> 4) * 2246822519u) >> 18) & 0x1FFFu;
            uint64_t cnow = GetTickCount64();
            if (g_chest_cache_col[ch] == col && cnow - g_chest_cache_ts[ch] < 5000u + cj) continue;
            if (!readable(col + Off::OBJ_CACHED_PTR, 8) || !rd<uintptr_t>(col + Off::OBJ_CACHED_PTR)) continue;
            uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + Off::COMPONENT_GET_GAMEOBJECT_RVA))((void*)col, nullptr);
            if (!go || !readable(go + Off::OBJ_CACHED_PTR, 8) || !rd<uintptr_t>(go + Off::OBJ_CACHED_PTR)) continue;
            uintptr_t comp = (uintptr_t)((GetCompFn)(g_ga + Off::GET_COMPONENT_BASEINTERACTABLE_RVA))((void*)go, (void*)mi);
            if (!comp || !rd<uintptr_t>(comp + Off::OBJ_CACHED_PTR)) {
                g_chest_cache_col[ch] = col; g_chest_cache_ts[ch] = cnow;
                g_noint_cache_col[ch] = col; g_noint_cache_ts[ch] = cnow;
                continue;
            }
            uintptr_t k = rd<uintptr_t>(comp);
            if (k != chest_klass) { g_chest_cache_col[ch] = col; g_chest_cache_ts[ch] = cnow; continue; }
            if (rd<uint8_t>(comp + Off::CHEST_OPENING_FIELD) != 0) continue;
            int ctype = rd<int>(comp + Off::CHEST_TYPE_FIELD);
            int tier = 1, q = 1;
            const char* label = "normal_chest";
            if (ctype == 2 || ctype == 3) { tier = 0; q = 0; label = "free_chest"; }
            else {
                if (!((CanAffordFn)(g_ga + Off::CHEST_CANAFFORD_RVA))((void*)comp, nullptr)) continue;
                if (ctype == 1) { q = 3; label = "corrupt_chest"; }
                else if (ctype == 4) { q = 2; label = "ghost_chest"; }
                else { q = 1; label = "normal_chest"; }
            }
            if (unity_obj_dead(comp)) continue;
            void* ctr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))((void*)comp, nullptr);
            if (!ctr) continue;
            float cpos[3] = { 0.0f, 0.0f, 0.0f };
            ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(cpos, ctr, nullptr);
            float dx = cpos[0] - ppos[0], dy = cpos[1] - ppos[1], dz = cpos[2] - ppos[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > r2) continue;
            bool better = false;
            if (!best) better = true;
            else if (tier < best_tier) better = true;
            else if (tier == best_tier) {
                if (q > best_q) better = true;
                else if (q == best_q && d2 < best_d2) better = true;
            }
            if (better) { best = comp; best_tier = tier; best_q = q; best_d2 = d2; best_label = label; }
        }
        if (!best) return;
        write_mem((uintptr_t)di_self + Off::DI_CURRENT_INTERACTABLE, &best, 8);
        if (oTryInteract) oTryInteract(di_self, nullptr);
        auto_chests_opened++;
        if (auto_chest_log_budget > 0) {
            auto_chest_log_budget--;
            log_line("auto chest: opened %s q=%d d2=%.1f [%d]", best_label, best_q, best_d2, auto_chests_opened);
        }
    }

    // ---- auto-collect Borgars ("burgers") ------------------------------------
    // Borgars are OnCollisionEnter heal pickups (not Pickup components), so the pickup magnet
    // never touches them. We hook Borgar::Update (runs every frame on live, active, enabled
    // instances only) and collect inside the hook while `this` is guaranteed valid - no heap
    // scanning and no native calls on unverified pointers (old heap-scan version crashed in
    // UnityPlayer.dll get_gameObject/get_transform on false-positive candidates).
    // Player position / PlayerHealth / combined max HP are cached from main_thread_tick (same
    // Unity main thread); Borgar::Update uses the same formula as OnCollisionEnter:
    // max(flatHeal, ratioHeal * combinedMaxHp), then DestroyBorgar (deactivate + pool release).
    void update_borgar_cache(void* di_self) {
        borgar_cache_ok = false;
        borgar_ph = 0;
        borgar_maxhp = 0;
        if (!auto_freebies || !g_ga || !di_self) return;
        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetPosFn)(void*, void*, void*);
        typedef int   (__fastcall* GetMaxHpFn)(void*, void*);
        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))(di_self, nullptr);
        if (!tr) return;
        float pos[3] = { 0, 0, 0 };
        ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(pos, tr, nullptr);
        uintptr_t mpk = rd<uintptr_t>(g_ga + Off::MYPLAYER_SLOT_RVA);
        char nm[64];
        if (!mpk || !klass_name(mpk, nm, sizeof(nm)) || strcmp(nm, "MyPlayer") != 0) return;
        uintptr_t st = rd<uintptr_t>(mpk + Off::KLASS_STATIC_FIELDS);
        uintptr_t mp = st ? rd<uintptr_t>(st + 0x8) : 0;
        uintptr_t inv = mp ? rd<uintptr_t>(mp + Off::MYPLAYER_INVENTORY_OFF) : 0;
        uintptr_t ph = inv ? rd<uintptr_t>(inv + Off::PLAYER_HEALTH_FROM_INV_OFF) : 0;
        if (!ph || !rd<uintptr_t>(ph + Off::OBJ_CACHED_PTR)) return;
        int maxHp = ((GetMaxHpFn)(g_ga + Off::PH_GET_COMBINED_MAX_HP_RVA))((void*)ph, nullptr);
        if (maxHp < 0) maxHp = 0;
        borgar_player_pos[0] = pos[0];
        borgar_player_pos[1] = pos[1];
        borgar_player_pos[2] = pos[2];
        borgar_ph = ph;
        borgar_maxhp = maxHp;
        borgar_cache_ok = true;
        static bool logged_cache = false;
        if (!logged_cache) {
            logged_cache = true;
            log_line("borgar cache ready: ph=0x%llx maxhp=%d pos=(%.1f,%.1f,%.1f)",
                     (unsigned long long)ph, maxHp, pos[0], pos[1], pos[2]);
        }
    }

    // ---- Spawn / Give menu: registry lists + give requests (main thread) ----------------
    void ensure_spawn_lists() {
        if (!show_spawn_menu || !g_ga) return;
        uintptr_t klass = rd<uintptr_t>(g_ga + Off::DATA_MANAGER_SLOT_RVA);
        uintptr_t st = klass ? rd<uintptr_t>(klass + Off::KLASS_STATIC_FIELDS) : 0;
        uintptr_t dm = st ? rd<uintptr_t>(st + Off::DATA_MANAGER_INSTANCE_STATIC_OFF) : 0;
        if (!dm) return;
        // DataManager fields are Dictionary<enumId, Data> (Dictionary layout: count +0x20,
        // entries Il2CppArray at +0x18; Entry = {int hashCode, int next, int key, pad, void* value} 24 bytes).
        auto dict_hdr = [&](uintptr_t off, uintptr_t& dict, uintptr_t& entries, int& count) {
            dict = rd<uintptr_t>(dm + off);
            entries = 0;
            count = 0;
            if (dict && readable(dict + 0x20, 4)) {
                int c = rd<int>(dict + 0x20);
                uintptr_t e = rd<uintptr_t>(dict + 0x18);
                if (c >= 0 && c <= 4096 && e && readable(e + 0x20, 4)) {
                    entries = e;
                    count = c;
                } else dict = 0;
            }
        };
        uintptr_t d_items = 0, e_items = 0, d_weapons = 0, e_weapons = 0, d_tomes = 0, e_tomes = 0, d_enemies = 0, e_enemies = 0;
        int n_items = 0, n_weapons = 0, n_tomes = 0, n_enemies = 0;
        dict_hdr(Off::DM_ITEMS_OFF, d_items, e_items, n_items);
        dict_hdr(Off::DM_WEAPONS_OFF, d_weapons, e_weapons, n_weapons);
        dict_hdr(Off::DM_TOMES_OFF, d_tomes, e_tomes, n_tomes);
        dict_hdr(Off::DM_ENEMIES_OFF, d_enemies, e_enemies, n_enemies);
        uintptr_t sig = d_items ^ (d_weapons << 1) ^ (d_tomes << 2) ^ (d_enemies << 3) ^
                        ((uintptr_t)n_items << 24) ^ ((uintptr_t)n_weapons << 36) ^ ((uintptr_t)n_tomes << 44);
        if (spawn_lists_built && sig == spawn_lists_sig) return;
        spawn_lists_sig = sig;
        spawn_lists_built = true;

        typedef void* (__fastcall* NameFn)(void*, void*);
        std::vector<SpawnEntry> v_items, v_weapons, v_tomes, v_enemies;
        auto fill = [&](std::vector<SpawnEntry>& out, uintptr_t entries, uintptr_t name_rva) {
            out.clear();
            if (!entries) return;
            int len = rd<int>(entries + 0x18);
            if (len <= 0 || len > 4096) return;
            uintptr_t base = entries + 0x20;
            if (!readable(base, (size_t)len * 24)) return;
            NameFn namefn = name_rva ? (NameFn)(g_ga + name_rva) : nullptr;
            for (int i = 0; i < len; i++) {
                uintptr_t ep = base + (uintptr_t)i * 24;
                int key = rd<int>(ep + 8);
                void* obj = (void*)rd<uintptr_t>(ep + 16);
                if (!obj || key < 0 || !readable((uintptr_t)obj + 0x14, 4)) continue;
                SpawnEntry e{};
                e.obj = obj;
                e.id = key;
                if (namefn) {
                    void* str = namefn(obj, nullptr);
                    il2cpp_str_to_ascii(str, e.name, sizeof(e.name));
                }
                if (!e.name[0]) snprintf(e.name, sizeof(e.name), "data #%d (id %d)", i, e.id);
                out.push_back(e);
            }
        };
        fill(v_items, e_items, Off::ITEMDATA_GETINTERNALNAME_RVA);
        fill(v_weapons, e_weapons, Off::WEAPONDATA_GETINTERNALNAME_RVA);
        fill(v_tomes, e_tomes, Off::TOMEDATA_GETINTERNALNAME_RVA);
        fill(v_enemies, e_enemies, Off::ENEMYDATA_GETNAME_RVA);
        int n_items_loaded = (int)v_items.size(), n_weapons_loaded = (int)v_weapons.size();
        int n_tomes_loaded = (int)v_tomes.size(), n_enemies_loaded = (int)v_enemies.size();
        // Render thread draws these vectors in draw_spawn_menu; swap whole vectors under lock
        // so it can never iterate a vector mid-clear/push_back.
        AcquireSRWLockExclusive(&g_spawn_lock);
        give_items.swap(v_items);
        give_weapons.swap(v_weapons);
        give_tomes.swap(v_tomes);
        summon_enemies.swap(v_enemies);
        ReleaseSRWLockExclusive(&g_spawn_lock);
        log_line("spawn menu: data loaded items=%d weapons=%d tomes=%d enemies=%d",
                 n_items_loaded, n_weapons_loaded, n_tomes_loaded, n_enemies_loaded);
    }

    void process_give_requests(void* di_self) {
        if (!g_ga || !g_guard_ok) return;
        LONG h = InterlockedCompareExchange(&g_give_head, 0, 0);
        LONG t = InterlockedCompareExchange(&g_give_tail, 0, 0);
        if (h == t) return;
        uintptr_t mpk = rd<uintptr_t>(g_ga + Off::MYPLAYER_SLOT_RVA);
        char nm[64];
        uintptr_t mp = 0, inv = 0;
        if (mpk && klass_name(mpk, nm, sizeof(nm)) && strcmp(nm, "MyPlayer") == 0) {
            uintptr_t st = rd<uintptr_t>(mpk + Off::KLASS_STATIC_FIELDS);
            mp = st ? rd<uintptr_t>(st + 0x8) : 0;
            inv = mp ? rd<uintptr_t>(mp + Off::MYPLAYER_INVENTORY_OFF) : 0;
        }
        for (LONG i = h; i < t; i++) {
            GiveReq rq = g_give_queue[i & 63];
            if (!inv) {
                log_line("spawn menu: give failed (no inventory) kind=%d id=%d", rq.kind, rq.id);
                continue;
            }
            typedef void (__fastcall* AddItemFn)(void*, int, int);
            typedef void* (__fastcall* AddWeaponFn)(void*, void*, int, int);
            typedef void* (__fastcall* GetOfferFn)(void*, void*, void*);
            typedef void (__fastcall* AddTomeFn)(void*, void*, void*, int, uint64_t);
            if (rq.kind == GIVE_ITEM) {
                uintptr_t itemInv = rd<uintptr_t>(inv + Off::PLAYER_INV_ITEM_INV_OFF);
                if (itemInv) {
                    ((AddItemFn)(g_ga + Off::ITEM_INV_ADDITEM_RVA))((void*)itemInv, rq.id, 0);
                    log_line("spawn menu: gave item id=%d (inv=0x%llx)", rq.id, (unsigned long long)itemInv);
                    snprintf(spawn_toast, sizeof(spawn_toast), "Gave item id %d", rq.id);
                    spawn_toast_until = GetTickCount64() + 2500;
                }
            } else if (rq.kind == GIVE_WEAPON) {
                uintptr_t wInv = rd<uintptr_t>(inv + Off::PLAYER_INV_WEAPON_INV_OFF);
                if (wInv && rq.obj) {
                    ((AddWeaponFn)(g_ga + Off::WEAPON_INV_ADDWEAPON_RVA))((void*)wInv, rq.obj, 0, 0);
                    log_line("spawn menu: gave weapon id=%d (inv=0x%llx)", rq.id, (unsigned long long)wInv);
                    snprintf(spawn_toast, sizeof(spawn_toast), "Gave weapon id %d", rq.id);
                    spawn_toast_until = GetTickCount64() + 2500;
                }
            } else if (rq.kind == GIVE_TOME) {
                uintptr_t tInv = rd<uintptr_t>(inv + Off::PLAYER_INV_TOME_INV_OFF);
                if (tInv && rq.obj) {
                    void* offer = ((GetOfferFn)(g_ga + Off::TOMEDATA_GETUPGRADEOFFER_RVA))(rq.obj, nullptr, nullptr);
                    ((AddTomeFn)(g_ga + Off::TOME_INV_ADDTOME_RVA))((void*)tInv, rq.obj, offer, 0, 0);
                    log_line("spawn menu: gave tome id=%d (inv=0x%llx offer=%p)", rq.id, (unsigned long long)tInv, offer);
                    snprintf(spawn_toast, sizeof(spawn_toast), "Gave tome id %d", rq.id);
                    spawn_toast_until = GetTickCount64() + 2500;
                }
            }
        }
        InterlockedExchange(&g_give_head, t);
    }

    // Spoofer: keep Potato.flags clear in live memory so the run never accumulates cheat flags.
    void apply_spoofer() {
        uintptr_t ps = potato_static;
        if (!ps) return; // spoofer is mandatory / always ON
        // Ultra-cheap flag clear every tick (direct memory, no syscalls).
        if (rd_raw<int>(ps + Off::POTATO_FLAGS) != 0) wr_raw<int>(ps + Off::POTATO_FLAGS, 0);
        // Heavy shaping (buckets, collision time, gold sync) at 10 Hz; enough for the game's
        // cumulative validators and far cheaper than VirtualQuery/VirtualProtect every frame.
        static uint64_t last_shape = 0;
        uint64_t now = GetTickCount64();
        if (now - last_shape < 100) return;
        last_shape = now;
        if (rd_raw<uint32_t>(ps + Off::POTATO_IS_RUNNING) == 0) return;
        float dcaps[4] = {
            rd_raw<float>(ps + Off::POTATO_DMG_MIN1_MAX), rd_raw<float>(ps + Off::POTATO_DMG_MIN2_MAX),
            rd_raw<float>(ps + Off::POTATO_DMG_MIN5_MAX), rd_raw<float>(ps + Off::POTATO_DMG_MIN10_MAX) };
        for (int i = 0; i < 4; i++) {
            if (dcaps[i] > 0.0f) {
                float lim = dcaps[i] * 0.9f;
                uintptr_t a = ps + 0x10 + (uintptr_t)i * 4;
                if (rd_raw<float>(a) > lim) wr_raw<float>(a, lim);
            }
        }
        int mk[4] = {
            rd_raw<int>(ps + Off::POTATO_MAXKILLS1), rd_raw<int>(ps + Off::POTATO_MAXKILLS2),
            rd_raw<int>(ps + Off::POTATO_MAXKILLS5), rd_raw<int>(ps + Off::POTATO_MAXKILLS10) };
        for (int i = 0; i < 4; i++) {
            if (mk[i] > 0) {
                int lim = (int)((long long)mk[i] * 9 / 10);
                uintptr_t a = ps + 0x30 + (uintptr_t)i * 4;
                if (rd_raw<int>(a) > lim) wr_raw<int>(a, lim);
            }
        }
        // Keep lastCollisionTime fresh so CheckCollision never flags 60s without enemy contact.
        if (!my_time_static) {
            uintptr_t mkcls = resolve_class(Off::SLOT_MY_TIME, "MyTime");
            if (mkcls) my_time_static = rd<uintptr_t>(mkcls + Off::KLASS_STATIC_FIELDS);
        }
        if (my_time_static) {
            float t = rd_raw<float>(my_time_static + Off::MYTIME_TIME_FIELD);
            if (t >= 0.0f && t < 1e9f) wr_raw<float>(ps + 0x00, t);
        }
        // Keep lastGoldCount synced with current gold so VerifyGold never sees a >10% gold jump.
        uintptr_t mpk = rd<uintptr_t>(g_ga + Off::MYPLAYER_SLOT_RVA);
        char nm[64];
        if (mpk && klass_name(mpk, nm, sizeof(nm)) && strcmp(nm, "MyPlayer") == 0) {
            uintptr_t st = rd<uintptr_t>(mpk + Off::KLASS_STATIC_FIELDS);
            uintptr_t mp = st ? rd<uintptr_t>(st + 0x8) : 0;
            uintptr_t inv = mp ? rd<uintptr_t>(mp + Off::MYPLAYER_INVENTORY_OFF) : 0;
            if (inv) {
                float gold = rd_raw<float>(inv + Off::PLAYER_INV_GOLD_OFF);
                if (gold >= 0.0f && gold < 1e9f) wr_raw<int>(ps + 0x68, (int)gold);
            }
        }
    }

    void sync_run_generation() {
        LONG gen = InterlockedCompareExchange(&g_run_generation, 0, 0);
        if (gen != last_run_gen) {
            last_run_gen = gen;
            if (gen != 0) {
                ph_addr = 0; dp_addr = 0;
                memset(freebie_recent, 0, sizeof(freebie_recent));
                memset(freebie_recent_ts, 0, sizeof(freebie_recent_ts));
                freebie_recent_i = 0;
                freebies_collected = 0;
                last_freebie_scan = 0;
                last_freebie_class_scan = 0;
                dropped_chests = 0;
                last_dropped_chest_scan = 0;
                shrines_forced = 0;
                last_shrine_force = 0;
                last_stonks_refresh = 0;
                stonks_refreshes = 0;
                burgers_collected = 0;
                auto_chests_opened = 0;
                last_auto_chest = GetTickCount64(); // 3s pacing/grace before first chest
                memset(g_fb_cache_col, 0, sizeof(g_fb_cache_col));
                memset(g_fb_cache_ts, 0, sizeof(g_fb_cache_ts));
                memset(g_chest_cache_col, 0, sizeof(g_chest_cache_col));
                memset(g_chest_cache_ts, 0, sizeof(g_chest_cache_ts));
                memset(g_noint_cache_col, 0, sizeof(g_noint_cache_col));
                memset(g_noint_cache_ts, 0, sizeof(g_noint_cache_ts));
                smart_scan_cols.clear();
                smart_scan_ms = 0;
                smart_scan_radius = 0.0f;
                last_smart_free = 0;
                last_smart_boss = 0;
                boss_spawn_used_n = 0;
            }
        }
    }

    bool process_die_request() {
        if (!InterlockedCompareExchange(&g_die_requested, 0, 0)) return false;
        InterlockedExchange(&g_die_requested, 0);
        if (!g_ga) return false;
        if (!potato_static || rd<uint32_t>(potato_static + Off::POTATO_IS_RUNNING) == 0) {
            log_line("die request ignored: not in a run");
            return false;
        }
        uintptr_t shared = (uintptr_t)InterlockedCompareExchangePointer((PVOID volatile*)&g_ph_addr_shared, nullptr, nullptr);
        if (shared && (!ph_addr || shared != ph_addr || !valid_health(ph_addr))) ph_addr = shared;
        if (!ph_addr || !valid_health(ph_addr)) {
            log_line("die request: PlayerHealth not ready (ph=0x%llx)", (unsigned long long)ph_addr);
            return false;
        }
        int hp = rd<int>(ph_addr + Off::PH_HP);
        int mx = rd<int>(ph_addr + Off::PH_MAX_HP);
        god_mode = false;       // PlayerDied hook must let this death through
        log_line("die request: PlayerHealth::KillPlayer hp=%d/%d (end run)", hp, mx);
        typedef void (__fastcall* KillPlayerFn)(void*, void*);
        ((KillPlayerFn)(g_ga + Off::PH_KILLPLAYER_RVA))((void*)ph_addr, nullptr);
        return true;
    }

    void main_thread_tick(void* di_self, uint64_t now) {
        if (!g_ga) return;
        if (!g_guard_ok) {
            // Cheats are disabled while the safety guard is failed, but the spoofer is mandatory
            // anti-ban protection and must keep shaping telemetry at all times.
            sync_run_generation();
            apply_spoofer();
            return;
        }
        sync_run_generation();
        static bool logged_first_tick = false;
        if (!logged_first_tick) {
            logged_first_tick = true;
            log_line("main tick: first call di_self=%p ph=%d dp=%d chest=%d god=%d freebies=%d",
                     di_self, ph_addr ? 1 : 0, dp_addr ? 1 : 0, chest_klass ? 1 : 0, god_mode ? 1 : 0,
                     auto_freebies ? 1 : 0);
        }
        if (di_self && valid_interact((uintptr_t)di_self)) {
            if (di_addr != (uintptr_t)di_self) { di_addr = (uintptr_t)di_self; di_has = false; }
        }
        apply_health();
        if (process_die_request()) return;
        apply_speed();
        apply_interact();
        apply_enemy_noclip();
        apply_pickup();
        apply_pickup_collider();
        apply_free_chests(now);
        restore_legacy_chest_patch_once();
        auto_freebies_scan(di_self, now);
        auto_dropped_chests_scan(now);
        apply_charge_shrines(now);
        apply_auto_magnet(auto_freebies);
        process_powerup_requests(di_self);
        process_give_requests(di_self);
        ensure_spawn_lists();
        apply_perma_stonks(now);
        apply_spoofer();
        update_borgar_cache(di_self);
        auto_chest_scan(di_self, now);
    }

    void tick() {
        spoofer = true; // mandatory anti-ban protection: always ON
        if (!settings_loaded) {
            settings_loaded = true;
            load_settings();
            settings_hash = settings_signature();
        }
        if (!g_ga) g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
        if (!g_ga) { snprintf(status, sizeof(status), "GameAssembly.dll not found"); return; }
        if (!damage_repaired) { damage_repaired = true; repair_damage_prologue_once(); }
        sync_run_generation();
        resolve_classes();
        uint64_t now = GetTickCount64();

        // User toggle: leaderboard upload kill-switch (default ON = blocked, fail-closed).
        if (g_guard_ok && (int)InterlockedCompareExchange(&g_block_uploads, 0, 0) != (block_uploads ? 1 : 0)) {
            InterlockedExchange(&g_block_uploads, block_uploads ? 1 : 0);
            g_last_guard_log[0] = 0;
            install_guard();
            log_line("guard: user toggle -> uploads %s", block_uploads ? "BLOCKED" : "ALLOWED (anti-snitch stays on)");
            if (!g_guard_ok) {
                snprintf(status, sizeof(status), "SAFETY GUARD FAILED - cheats disabled: %s", g_guard_msg);
                return;
            }
        }

        // Safety guard: retry while failed, verify/re-assert periodically while active.
        static uint64_t last_guard_attempt = 0;
        if (!g_guard_ok) {
            if (now - last_guard_attempt >= 3000) {
                last_guard_attempt = now;
                g_last_guard_log[0] = 0;
                install_guard();
            }
            snprintf(status, sizeof(status), "SAFETY GUARD FAILED - cheats disabled: %s", g_guard_msg);
            return;
        } else if (now - last_guard_attempt >= 1000) {
            last_guard_attempt = now;
            if (!guard_patches_intact()) {
                log_line("guard: patches missing - re-installing");
                g_last_guard_log[0] = 0;
                install_guard();
                if (!g_guard_ok) {
                    snprintf(status, sizeof(status), "SAFETY GUARD LOST - cheats disabled: %s", g_guard_msg);
                    return;
                }
            }
        }

        uint32_t h = settings_signature();
        if (h != settings_hash) { settings_hash = h; settings_dirty_time = now; }
        if (settings_dirty_time && now - settings_dirty_time >= 800) { save_settings(); settings_dirty_time = 0; }
        InterlockedExchange(&g_auto_freebies_on, auto_freebies ? 1 : 0);
        InterlockedExchange(&g_shrine_charge_on, shrine_charge ? 1 : 0);

        bool in_run = potato_static && (rd<uint32_t>(potato_static + Off::POTATO_IS_RUNNING) != 0);
        InterlockedExchange(&g_in_run_flag, in_run ? 1 : 0);
        char fb_status[48];
        if (auto_freebies) snprintf(fb_status, sizeof(fb_status), "auto x%d b%d", freebies_collected, burgers_collected);
        else snprintf(fb_status, sizeof(fb_status), "off");
        const char* noclip_status = enemy_noclip ? (noclip_active ? "ON" : "wait") : "off";
        char stonks_status[32];
        if (perma_stonks) snprintf(stonks_status, sizeof(stonks_status), "PERMA x%d", stonks_refreshes);
        else snprintf(stonks_status, sizeof(stonks_status), "off");
        char maxen_status[24];
        if (max_enemies > 0) snprintf(maxen_status, sizeof(maxen_status), "%d", max_enemies);
        else strcpy(maxen_status, "natural");
        char dstep_s[40];
        if (dmg_last_step < 1e12) snprintf(dstep_s, sizeof(dstep_s), "%.0f", dmg_last_step);
        else snprintf(dstep_s, sizeof(dstep_s), "%.4g", dmg_last_step);
        int dmg_steps_s = (int)lroundf(damage_mult);
        if (dmg_steps_s < 0) dmg_steps_s = 0;
        if (dmg_steps_s > 10000) dmg_steps_s = 10000;
        snprintf(status, sizeof(status),
                 "hp %d/%d%s | speed x%.2f | interact x%.0f (range %.1f) | pickup %.0f%s | noclip %s | dmg %d%s last=+%s steps (+%.0f%%) | chests%s drops=%d | maxen %s freeuse %s spoof %s | ac x%d | freebies %s%s | shrines %s%d | stonks %s | pu %d | run=%d",
                 last_hp, last_max_hp, god_mode ? " [GOD]" : "",
                 speed, interact, di_addr && valid_interact(di_addr) ? rd<float>(di_addr + Off::DI_RANGE) : 0.0f,
                 pickup, (pickup > 0.0f && pickup_applied_collider && pickup_applied_value == pickup) ? " [live]" :
                         (pickup_patched ? " [hook]" : " [off]"),
                 noclip_status,
                 dmg_steps_s, dmg_steps_s >= 10000 ? "(auto)" : "", dstep_s, dmg_last_step * 10.0,
                 (free_chests || free_interactions) ? " FREE" : "",
                 dropped_chests,
                 maxen_status,
                 free_interactions ? "ON" : "off",
                 spoofer ? "ON" : "off",
                 auto_chests_opened,
                 fb_status, (auto_magnet_patched && auto_freebies) ? "+magnet" : "",
                 shrine_charge ? "in-range x" : "off x", shrines_forced,
                 stonks_status, powerups_spawned, in_run ? 1 : 0);

        static uint64_t last_status_log = 0;
        if (now - last_status_log >= 3000) {
            last_status_log = now;
            log_line("status: %s | err=%s | guard=%s", status, err[0] ? err : "-",
                     g_guard_ok ? (g_block_uploads ? "ON(blocked)" : "ON(uploads-allowed)") : "FAILED");
        }
    }

    void shutdown() {
        restore_noclip_on_shutdown();
        restore_auto_magnet_on_shutdown();
        unpatch_pickup();
        unpatch_chests();
        if (mv_has && mv_addr) {
            const uintptr_t offs[3] = { Off::PMV_MOVE_SPEED, Off::PMV_MAX_RUN_SPEED, Off::PMV_SLIDE_FORCE };
            for (int i = 0; i < 3; i++) write_mem(mv_addr + offs[i], &mv_base[i], 4);
            mv_has = false;
        }
        if (di_has && di_addr) write_mem(di_addr + Off::DI_RANGE, &di_base, 4);
        di_has = false;
        if (settings_loaded) save_settings();
        log_line("shutdown: cheats restored, guard left active (persists until game restart)");
    }
};

static Trainer g_trainer;
static bool g_show_menu = true;
static float g_saved_timescale = 1.0f;
static bool g_paused_by_menu = false;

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
static LPVOID g_tryinteract_target = nullptr;
static LPVOID g_enemydamage_target = nullptr;
static void (__fastcall* oEnemyDamage)(void*, void*, void*) = nullptr;
static LPVOID g_movementtick_target = nullptr;
static void (__fastcall* oMovementTick)(void*, void*) = nullptr;
static LPVOID g_borgarupdate_target = nullptr;
static void (__fastcall* oBorgarUpdate)(void*, void*) = nullptr;
static LPVOID g_ocawake_target = nullptr;
static void (__fastcall* oOpenChestAwake)(void*, void*) = nullptr;
static LPVOID g_csawake_target = nullptr;
static void (__fastcall* oChargeShrineAwake)(void*, void*) = nullptr;
static LPVOID g_getstat_target = nullptr;
static float (__fastcall* oGetStatNew)(void*, int, void*) = nullptr;
static LPVOID g_maxenemies_target = nullptr;
static int (__fastcall* oGetNumMaxEnemies)(void*, void*) = nullptr;
static LPVOID g_chestprice_target = nullptr;
static int (__fastcall* oGetChestPrice)(void*) = nullptr;
static LPVOID g_chestgetprice_target = nullptr;
static int (__fastcall* oChestGetPrice)(void*, void*) = nullptr;
static LPVOID g_chestcanafford_target = nullptr;
static bool (__fastcall* oChestCanAfford)(void*, void*) = nullptr;
static LPVOID g_chestinteractstr_target = nullptr;
static void* (__fastcall* oChestGetInteractString)(void*, void*) = nullptr;
static LPVOID g_changegold_target = nullptr;
static void (__fastcall* oChangeGold)(void*, int, unsigned char) = nullptr;
static volatile LONG g_free_price_ctx = 0;
static LPVOID g_canshow_target = nullptr;
static unsigned char (__fastcall* oCanShowScore)(void*, int, void*, void*, void*) = nullptr;
static LPVOID g_playerdied_target = nullptr;
static void (__fastcall* oPlayerDied)(void*, void*) = nullptr;
static LPVOID g_microwaveinteract_target = nullptr;
static bool (__fastcall* oMicrowaveInteract)(void*, void*) = nullptr;
static LPVOID g_microwavegetprice_target = nullptr;
static float (__fastcall* oMicrowaveGetPrice)(void*, void*) = nullptr;
static LPVOID g_microwaveinteractstr_target = nullptr;
static void* (__fastcall* oMicrowaveGetInteractString)(void*, void*) = nullptr;
static LPVOID g_tooltip_settip_target = nullptr;
static void (__fastcall* oToolTipSetTip)(void*, void*, void*) = nullptr;
static LPVOID g_inv_setitem_target = nullptr;
static void (__fastcall* oInvSetItem)(void*, void*, void*) = nullptr;
static LPVOID g_inv_setitem_id_target = nullptr;
static void (__fastcall* oInvSetItemId)(void*, int, void*) = nullptr;
static LPVOID g_mw_starthover_target = nullptr;
static void (__fastcall* oMwStartHover)(void*, void*) = nullptr;
static LPVOID g_mw_stophover_target = nullptr;
static void (__fastcall* oMwStopHover)(void*, void*) = nullptr;
static LPVOID g_mw_select_target = nullptr;
static void (__fastcall* oMwSelectUpgrade)(void*, void*) = nullptr;
static LPVOID g_mw_closescreen_target = nullptr;
static void (__fastcall* oMwCloseScreen)(void*, void*) = nullptr;
static LPVOID g_mw_onclose_target = nullptr;
static void (__fastcall* oMwOnClose)(void*, void*) = nullptr;
static LPVOID g_mw_ui_open_target = nullptr;
static void (__fastcall* oMwUiOpen)(void*, void*) = nullptr;
static LPVOID g_mw_ui_update_target = nullptr;
static void (__fastcall* oMwUiUpdate)(void*, void*) = nullptr;
static LPVOID g_upg_set_target = nullptr;
static void (__fastcall* oUpgSetUpgrade)(void*, void*, void*) = nullptr;
static LPVOID g_upg_setitem_target = nullptr;
static void (__fastcall* oUpgSetItem)(void*, void*, void*) = nullptr;
static LPVOID g_upg_shuffle_target = nullptr;
static void (__fastcall* oUpgShuffle)(void*, int, void*) = nullptr;
static LPVOID g_upg_update_target = nullptr;
static void (__fastcall* oUpgUpdate)(void*, void*) = nullptr;
static LPVOID g_upg_autoselect_target = nullptr;
static void (__fastcall* oUpgAutoSelect)(void*, void*) = nullptr;
static LPVOID g_enc_onlevelup_target = nullptr;
static void (__fastcall* oEncOnLevelUp)(void*, int, void*) = nullptr;
static LPVOID g_encui_open_target = nullptr;
static void (__fastcall* oEncUiOpen)(void*, int, void*) = nullptr;
static LPVOID g_encui_update_target = nullptr;
static void (__fastcall* oEncUiUpdate)(void*, void*) = nullptr;
static PVOID g_veh_handle = nullptr;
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

typedef BOOL (WINAPI* PresentFn)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (WINAPI* ResizeBuffersFn)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
typedef void (__fastcall* DIUpdateFn)(void*, void*);
static PresentFn oPresent = nullptr;
static ResizeBuffersFn oResizeBuffers = nullptr;
static DIUpdateFn oDIUpdate = nullptr;

static void request_unload() { InterlockedExchange(&g_unload_requested, 1); }

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_imgui_ready && g_show_menu) {
        if (msg == WM_SETCURSOR) {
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

static int fuzzy_score(const char* query, const char* text) {
    if (!query || !*query) return 1;
    int qi = 0, score = 0, consec = 0;
    for (const char* p = text; *p && query[qi]; p++) {
        char a = *p, b = query[qi];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a == b) {
            qi++;
            consec++;
            score += 10 + consec * 5;
        } else {
            consec = 0;
        }
    }
    return query[qi] ? 0 : score;
}

static bool fav_has(int kind, int id) {
    for (const auto& e : g_trainer.favorites)
        if (e.kind == kind && e.id == id) return true;
    return false;
}
static bool fav_toggle(int kind, int id, const char* name) {
    auto& fav = g_trainer.favorites;
    for (size_t i = 0; i < fav.size(); i++) {
        if (fav[i].kind == kind && fav[i].id == id) {
            fav.erase(fav.begin() + i);
            return false;
        }
    }
    Trainer::FavEntry e{};
    e.kind = kind;
    e.id = id;
    strncpy(e.name, name ? name : "", sizeof(e.name) - 1);
    fav.push_back(e);
    return true;
}

struct PwDef { int id; const char* name; };
static const PwDef kPwDefs[] = {
    { Off::EPICKUP_NUKE,   "Atomic Bomb (Nuke)" },
    { Off::EPICKUP_RAGE,   "Lightning / Rage" },
    { Off::EPICKUP_HASTE,  "Haste" },
    { Off::EPICKUP_TIME,   "Time Freeze" },
    { Off::EPICKUP_SHIELD, "Shield" },
    { Off::EPICKUP_STONKS, "Stonks (gold)" },
    { Off::EPICKUP_MAGNET, "Magnet (all XP)" },
    { Off::EPICKUP_HEALTH, "Health" },
};

static void fav_powerup_button(const PwDef& p) {
    bool star = fav_has(3, p.id);
    char label[96];
    snprintf(label, sizeof(label), "%s%s", star ? "* " : "", p.name);
    if (ImGui::Button(label)) queue_powerup_request(p.id);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) fav_toggle(3, p.id, p.name);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Left click: summon  |  Right click: toggle favorite");
}

static Trainer::SpawnEntry* give_find(std::vector<Trainer::SpawnEntry>& v, int id) {
    for (auto& e : v) if (e.id == id) return &e;
    return nullptr;
}

static void hover_tip(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetIO().DisplaySize.x * 0.35f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static void draw_spawn_menu() {
    ImGui::SetNextWindowPos(ImVec2(600, 50), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(600, 760), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Spawn / Give  [separate window]", &g_trainer.show_spawn_menu)) {
        ImGui::End();
        return;
    }
    AcquireSRWLockShared(&g_spawn_lock);
    ImGui::TextWrapped("Right-click rows to favorite/unfavorite (Give and Summon kept separate).");
    if (ImGui::BeginTabBar("##spawn_tabs")) {
        if (ImGui::BeginTabItem("Give")) {
            static const char* kKinds[3] = { "Items", "Weapons", "Tomes" };
            for (int k = 0; k < 3; k++) {
                if (k) ImGui::SameLine();
                if (ImGui::RadioButton(kKinds[k], g_trainer.give_kind == k)) g_trainer.give_kind = k;
            }
            ImGui::InputTextWithHint("##give_search", "Fuzzy search (name or id)...", g_trainer.give_search, sizeof(g_trainer.give_search));
            hover_tip("Case-insensitive fuzzy filter by entry name or numeric id. Empty = show all.");
            std::vector<Trainer::SpawnEntry>* list = g_trainer.give_kind == 0 ? &g_trainer.give_items :
                (g_trainer.give_kind == 1 ? &g_trainer.give_weapons : &g_trainer.give_tomes);
            struct Hit { int score; int idx; };
            static std::vector<Hit> hits;
            hits.clear();
            char idbuf[32];
            for (int i = 0; i < (int)list->size(); i++) {
                const auto& e = (*list)[i];
                snprintf(idbuf, sizeof(idbuf), "%d", e.id);
                int sc = fuzzy_score(g_trainer.give_search, e.name);
                int sid = fuzzy_score(g_trainer.give_search, idbuf);
                if (sid > sc) sc = sid;
                if (sc > 0) hits.push_back({ sc, i });
            }
            std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
                if (a.score != b.score) return a.score > b.score;
                return a.idx < b.idx;
            });
            ImGui::TextDisabled("%d / %d entries", (int)hits.size(), (int)list->size());
            ImGui::BeginChild("##give_list", ImVec2(0, 580), true);
            if (hits.empty()) {
                if (list->empty())
                    ImGui::TextWrapped("Registry not loaded yet - start a run; Give lists load from DataManager on the game main thread during a run.");
                else
                    ImGui::TextDisabled("No entries match the search.");
            }
            for (size_t hi = 0; hi < hits.size() && hi < 400; hi++) {
                const auto& e = (*list)[hits[hi].idx];
                ImGui::PushID(hits[hi].idx);
                bool fav = fav_has(g_trainer.give_kind, e.id);
                char label[192];
                snprintf(label, sizeof(label), "%s%s  (id %d)", fav ? "* " : "", e.name, e.id);
                ImGui::Selectable(label, false, 0, ImVec2(ImGui::GetWindowWidth() - 80, 0));
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) fav_toggle(g_trainer.give_kind, e.id, e.name);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Right-click: toggle favorite");
                ImGui::SameLine(ImGui::GetWindowWidth() - 72);
                if (ImGui::SmallButton("Give")) {
                    queue_give_request(g_trainer.give_kind == 0 ? GIVE_ITEM :
                                       (g_trainer.give_kind == 1 ? GIVE_WEAPON : GIVE_TOME), e.obj, e.id);
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            if (g_trainer.spawn_toast[0] && GetTickCount64() < g_trainer.spawn_toast_until)
                ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.55f, 1.0f), "%s", g_trainer.spawn_toast);
            else
                ImGui::TextDisabled("Give runs on the game main thread (in-run only).");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Summon")) {
            ImGui::InputTextWithHint("##summon_search", "Fuzzy search (powerups / entities)...", g_trainer.summon_search, sizeof(g_trainer.summon_search));
            hover_tip("Case-insensitive fuzzy filter for powerup buttons and the enemy list.");
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.56f, 0.83f, 1.0f, 1.0f), "Powerups (spawn at feet; in-run)");
            bool has_q = g_trainer.summon_search[0] != 0;
            int shown_pw = 0;
            for (int i = 0; i < (int)(sizeof(kPwDefs) / sizeof(kPwDefs[0])); i++) {
                if (has_q && fuzzy_score(g_trainer.summon_search, kPwDefs[i].name) <= 0) continue;
                if (shown_pw % 3) ImGui::SameLine();
                fav_powerup_button(kPwDefs[i]);
                shown_pw++;
            }
            if (shown_pw == 0) ImGui::TextDisabled("No powerup matches the search.");
            if (!has_q || fuzzy_score(g_trainer.summon_search, "Combo Nuke Rage Haste") > 0) {
                if (ImGui::Button("Combo: Nuke + Rage + Haste")) {
                    queue_powerup_request(Off::EPICKUP_NUKE);
                    queue_powerup_request(Off::EPICKUP_RAGE);
                    queue_powerup_request(Off::EPICKUP_HASTE);
                }
                hover_tip("Queues three powerups at your feet at once: Atomic Bomb (Nuke), Lightning/Rage and Haste.");
            }
            ImGui::TextDisabled("spawned: %d", g_trainer.powerups_spawned);
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.56f, 0.83f, 1.0f, 1.0f), "Entities (right-click = favorite)");
            if (g_trainer.summon_enemies.empty()) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("Enemy registry loads during a run. Enemy/chest summoning is not wired yet (needs the spawn/pool pipeline).");
                ImGui::PopTextWrapPos();
            } else {
                ImGui::BeginChild("##enemy_list", ImVec2(0, 460), true);
                int shown = 0;
                for (int i = 0; i < (int)g_trainer.summon_enemies.size() && shown < 300; i++) {
                    const auto& e = g_trainer.summon_enemies[i];
                    if (fuzzy_score(g_trainer.summon_search, e.name) <= 0) continue;
                    ImGui::PushID(10000 + i);
                    bool fav = fav_has(4, e.id);
                    char label[160];
                    snprintf(label, sizeof(label), "%s%s (id %d)", fav ? "* " : "", e.name, e.id);
                    ImGui::Selectable(label, false, 0, ImVec2(ImGui::GetWindowWidth() - 100, 0));
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) fav_toggle(4, e.id, e.name);
                    ImGui::SameLine(ImGui::GetWindowWidth() - 92);
                    ImGui::BeginDisabled();
                    ImGui::SmallButton("Spawn (soon)");
                    ImGui::EndDisabled();
                    ImGui::PopID();
                    shown++;
                }
                ImGui::EndChild();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Stats")) {
            ImGui::TextWrapped("0 = natural. Values match the game Stats panel order (percent = %%, multipliers = x; 100%% = x1.0). Spoofed uploads always keep natural stats.");
            hover_tip("Each slider is an absolute override of that EStat shown to local gameplay formulas. 0 disables it so the game's own stacked stat is used. Leaderboard upload snapshots are rebuilt from natural stats regardless of these sliders.");
            ImGui::Separator();
            const char* pf;
            // --- exact order of the in-game Stats panel ---
            pf = g_trainer.stat_maxhp < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Max HP  (0x00)", &g_trainer.stat_maxhp, 0.0f, 100000.0f, pf); hover_tip("Overrides EStat.MaxHealth (0x00): maximum HP. 0 = natural.");
            pf = g_trainer.stat_hpregen < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("HP Regen  (0x01)", &g_trainer.stat_hpregen, 0.0f, 100000.0f, pf); hover_tip("Overrides EStat.HealthRegen (0x01): HP regeneration value. 0 = natural.");
            pf = g_trainer.stat_overheal < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Overheal  (0x2F)", &g_trainer.stat_overheal, 0.0f, 100000.0f, pf); hover_tip("Overrides EStat.Overheal (0x2F): overheal capacity. 0 = natural.");
            pf = g_trainer.stat_shield < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Shield  (0x02)", &g_trainer.stat_shield, 0.0f, 100000.0f, pf); hover_tip("Overrides EStat.Shield (0x02): shield amount. 0 = natural.");
            pf = g_trainer.stat_armor_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Armor %  (0x04)", &g_trainer.stat_armor_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.Armor (0x04): percentage damage reduction stat (100% = 1.0). 0 = natural.");
            pf = g_trainer.stat_evasion_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Evasion %  (0x05)", &g_trainer.stat_evasion_pct, 0.0f, 1000.0f, pf); hover_tip("Overrides EStat.Evasion (0x05): evasion stat; real dodge chance = E/(E+1). 0 = natural.");
            pf = g_trainer.stat_lifesteal_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Lifesteal %  (0x11)", &g_trainer.stat_lifesteal_pct, 0.0f, 1000.0f, pf); hover_tip("Overrides EStat.Lifesteal (0x11): fraction of damage healed back (100% = 1.0). 0 = natural.");
            pf = g_trainer.stat_thorns < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Thorns  (0x03)", &g_trainer.stat_thorns, 0.0f, 100000.0f, pf); hover_tip("Overrides EStat.Thorns (0x03): reflected damage stat. 0 = natural.");
            ImGui::Separator();
            pf = g_trainer.stat_dmg_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Damage %  (0x0C)", &g_trainer.stat_dmg_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.DamageMultiplier (0x0C) inside damage formulas (100% = x1.0; 1060% = x10.6). Separate from main-menu Damage boost (+10% per-hit lethal steps); both stack. 0 = natural.");
            pf = g_trainer.stat_crit_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Crit Chance %  (0x12)", &g_trainer.stat_crit_pct, 0.0f, 100.0f, pf); hover_tip("Overrides EStat.CritChance (0x12). 100% = every hit crits (overcrits still apply above 100% if game allows). 0 = natural.");
            pf = g_trainer.stat_critdmg_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Crit Damage %  (0x13)", &g_trainer.stat_critdmg_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.CritDamage (0x13): critical multiplier (360% = x3.6). 0 = natural.");
            pf = g_trainer.stat_aspd_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Attack Speed %  (0x0F)", &g_trainer.stat_aspd_pct, 0.0f, 1000.0f, pf); hover_tip("Overrides EStat.AttackSpeed (0x0F): attack/cooldown speed (100% = x1.0). 0 = natural.");
            pf = g_trainer.stat_proj < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Projectile Count  (0x10)", &g_trainer.stat_proj, 0.0f, 30.0f, pf); hover_tip("Overrides EStat.Projectiles (0x10) count (rounded integer). 0 = natural.");
            pf = g_trainer.stat_bounces < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Projectile Bounces  (0x2D)", &g_trainer.stat_bounces, 0.0f, 100.0f, pf); hover_tip("Overrides EStat.ProjectileBounces (0x2D): extra projectile bounces (rounded integer). 0 = natural.");
            ImGui::Separator();
            pf = g_trainer.stat_size_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Size %  (0x09)", &g_trainer.stat_size_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.SizeMultiplier (0x09): hitbox/area size (660% = x6.6). 0 = natural.");
            pf = g_trainer.stat_projspeed_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Projectile Speed %  (0x0B)", &g_trainer.stat_projspeed_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.ProjectileSpeedMultiplier (0x0B) (120% = x1.2). 0 = natural.");
            pf = g_trainer.stat_duration_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Duration %  (0x0A)", &g_trainer.stat_duration_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.DurationMultiplier (0x0A): projectile/effect/debuff duration (170% = x1.7). 0 = natural.");
            pf = g_trainer.stat_elitedmg_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Damage to Elites %  (0x17)", &g_trainer.stat_elitedmg_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.EliteDamageMultiplier (0x17): damage to elites/bosses (100% = x1.0). 0 = natural.");
            pf = g_trainer.stat_knockback_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Knockback %  (0x18)", &g_trainer.stat_knockback_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.KnockbackMultiplier (0x18): knockback force (140% = x1.4). 0 = natural.");
            pf = g_trainer.stat_movespd_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Movement Speed %  (0x19)", &g_trainer.stat_movespd_pct, 0.0f, 500.0f, pf); hover_tip("Overrides EStat.MoveSpeedMultiplier (0x19) used by PlayerMovementValues (216% = x2.16). 0 = natural.");
            ImGui::Separator();
            pf = g_trainer.stat_extra_jumps < 0.5f ? "natural" : "%.0f"; ImGui::SliderFloat("Extra Jumps  (0x2E)", &g_trainer.stat_extra_jumps, 0.0f, 100.0f, pf); hover_tip("Overrides EStat.ExtraJumps (0x2E): extra airborne jumps (rounded integer). 0 = natural.");
            pf = g_trainer.stat_jumpheight < 0.5f ? "natural" : "%.1f"; ImGui::SliderFloat("Jump Height  (0x1A)", &g_trainer.stat_jumpheight, 0.0f, 1000.0f, pf); hover_tip("Overrides EStat.JumpHeight (0x1A): jump strength/height stat. 0 = natural.");
            pf = g_trainer.stat_luck_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Luck %  (0x1E)", &g_trainer.stat_luck_pct, 0.0f, 1000.0f, pf); hover_tip("Overrides EStat.Luck (0x1E): loot/chest/upgrade-offer rolls (600% = x6 luck). 0 = natural. Uploads always use natural Luck.");
            pf = g_trainer.stat_diff_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Difficulty %  (0x26)", &g_trainer.stat_diff_pct, 0.0f, 600.0f, pf); hover_tip("Overrides EStat.Difficulty (0x26): enemy stats/scaling, summoner multipliers, stage/swarm target counts, summon interval (600% = hard). 0 = natural. Uploads always use natural Difficulty; Max enemies cap is the separate main-menu slider.");
            ImGui::Separator();
            pf = g_trainer.stat_pickuprange < 0.5f ? "natural" : "%.1f"; ImGui::SliderFloat("Pickup Range  (0x1D)", &g_trainer.stat_pickuprange, 0.0f, 2000.0f, pf); hover_tip("Overrides EStat.PickupRange (0x1D) used by DetectPickups (world units). 0 = natural.");
            pf = g_trainer.stat_xp_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("XP Gain %  (0x20)", &g_trainer.stat_xp_pct, 0.0f, 2000.0f, pf); hover_tip("Overrides EStat.XpIncreaseMultiplier (0x20): XP gained (230% = x2.3). 0 = natural.");
            pf = g_trainer.stat_gold_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Gold Gain %  (0x1F)", &g_trainer.stat_gold_pct, 0.0f, 2000.0f, pf); hover_tip("Overrides EStat.GoldIncreaseMultiplier (0x1F): gold gained (100% = x1.0). 0 = natural.");
            pf = g_trainer.stat_silver_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Silver Gain %  (0x31)", &g_trainer.stat_silver_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.SilverIncreaseMultiplier (0x31): silver gained (240% = x2.4). 0 = natural.");
            pf = g_trainer.stat_elitespawn_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Elite Spawn Increase %  (0x27)", &g_trainer.stat_elitespawn_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.EliteSpawnIncrease (0x27): elite spawn rate (170% = x1.7). 0 = natural.");
            pf = g_trainer.stat_powerupmult_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Powerup Multiplier %  (0x28)", &g_trainer.stat_powerupmult_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.PowerupBoostMultiplier (0x28): powerup strength (240% = x2.4). 0 = natural.");
            pf = g_trainer.stat_powerupchance_pct < 0.5f ? "natural" : "%.0f%%"; ImGui::SliderFloat("Powerup Drop Chance %  (0x29)", &g_trainer.stat_powerupchance_pct, 0.0f, 5000.0f, pf); hover_tip("Overrides EStat.PowerupChance (0x29): powerup drop chance multiplier (150% = x1.5). 0 = natural.");
            if (ImGui::Button("Reset all stat sliders")) {
                g_trainer.stat_dmg_pct = g_trainer.stat_aspd_pct = g_trainer.stat_crit_pct = 0.0f;
                g_trainer.stat_critdmg_pct = g_trainer.stat_movespd_pct = g_trainer.stat_lifesteal_pct = 0.0f;
                g_trainer.stat_xp_pct = g_trainer.stat_gold_pct = g_trainer.stat_proj = 0.0f;
                g_trainer.stat_luck_pct = g_trainer.stat_diff_pct = 0.0f;
                g_trainer.stat_maxhp = g_trainer.stat_hpregen = g_trainer.stat_overheal = g_trainer.stat_shield = 0.0f;
                g_trainer.stat_armor_pct = g_trainer.stat_evasion_pct = g_trainer.stat_thorns = g_trainer.stat_bounces = 0.0f;
                g_trainer.stat_size_pct = g_trainer.stat_projspeed_pct = g_trainer.stat_duration_pct = 0.0f;
                g_trainer.stat_elitedmg_pct = g_trainer.stat_knockback_pct = g_trainer.stat_extra_jumps = 0.0f;
                g_trainer.stat_jumpheight = g_trainer.stat_pickuprange = g_trainer.stat_silver_pct = 0.0f;
                g_trainer.stat_elitespawn_pct = g_trainer.stat_powerupmult_pct = g_trainer.stat_powerupchance_pct = 0.0f;
            }
            hover_tip("Resets all stat override sliders to 0 (natural game stats).");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Favorites")) {
            ImGui::InputTextWithHint("##fav_search", "Fuzzy search favorites...", g_trainer.fav_search, sizeof(g_trainer.fav_search));
            hover_tip("Case-insensitive fuzzy filter favorites by entry name or kind (Item/Weapon/Tome/Powerup/Enemy).");
            static const char* kKindNames[5] = { "Item", "Weapon", "Tome", "Powerup", "Enemy" };
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.56f, 0.83f, 1.0f, 1.0f), "Favorite Gives");
            int give_favs = 0;
            for (int i = 0; i < (int)g_trainer.favorites.size(); i++) {
                auto& f = g_trainer.favorites[i];
                if (f.kind > 2) continue;
                if (fuzzy_score(g_trainer.fav_search, f.name) <= 0 && fuzzy_score(g_trainer.fav_search, kKindNames[f.kind]) <= 0) continue;
                give_favs++;
                ImGui::PushID(i);
                char label[192];
                snprintf(label, sizeof(label), "* [%s] %s (id %d)", kKindNames[f.kind], f.name, f.id);
                ImGui::Selectable(label, false, 0, ImVec2(ImGui::GetWindowWidth() - 120, 0));
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { fav_toggle(f.kind, f.id, f.name); ImGui::PopID(); i--; continue; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Right-click: remove favorite");
                ImGui::SameLine(ImGui::GetWindowWidth() - 110);
                auto* listp = f.kind == 0 ? &g_trainer.give_items : (f.kind == 1 ? &g_trainer.give_weapons : &g_trainer.give_tomes);
                Trainer::SpawnEntry* ent = give_find(*listp, f.id);
                if (ent) {
                    if (ImGui::SmallButton("Give")) {
                        queue_give_request(f.kind == 0 ? GIVE_ITEM : (f.kind == 1 ? GIVE_WEAPON : GIVE_TOME), ent->obj, f.id);
                    }
                } else {
                    ImGui::BeginDisabled();
                    ImGui::SmallButton("Give");
                    ImGui::EndDisabled();
                }
                ImGui::PopID();
            }
            if (!give_favs) ImGui::TextDisabled("  (none yet - right-click an entry in the Give tab)");
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.56f, 0.83f, 1.0f, 1.0f), "Favorite Summons");
            int summon_favs = 0;
            for (size_t i = 0; i < g_trainer.favorites.size(); ) {
                auto& f = g_trainer.favorites[i];
                if (f.kind < 3) { i++; continue; }
                if (fuzzy_score(g_trainer.fav_search, f.name) <= 0 && fuzzy_score(g_trainer.fav_search, kKindNames[f.kind]) <= 0) { i++; continue; }
                summon_favs++;
                ImGui::PushID((int)i + 50000);
                if (f.kind == 3) {
                    char label[128];
                    snprintf(label, sizeof(label), "* %s", f.name);
                    if (ImGui::Button(label)) queue_powerup_request(f.id);
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { fav_toggle(f.kind, f.id, f.name); ImGui::PopID(); continue; }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Left click: summon  |  Right click: remove favorite");
                    ImGui::SameLine();
                    ImGui::TextDisabled("(Powerup)");
                } else {
                    char label[160];
                    snprintf(label, sizeof(label), "* %s (id %d)  [Enemy - spawn soon]", f.name, f.id);
                    ImGui::Selectable(label, false, 0, ImVec2(ImGui::GetWindowWidth() - 10, 0));
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { fav_toggle(f.kind, f.id, f.name); ImGui::PopID(); continue; }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Right-click: remove favorite");
                }
                ImGui::PopID();
                i++;
            }
            if (!summon_favs) ImGui::TextDisabled("  (none yet - right-click an entry in the Summon tab)");
            if (g_trainer.spawn_toast[0] && GetTickCount64() < g_trainer.spawn_toast_until)
                ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.55f, 1.0f), "%s", g_trainer.spawn_toast);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ReleaseSRWLockShared(&g_spawn_lock);
    ImGui::End();
}

static void draw_menu() {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(40, 30), ImGuiCond_FirstUseEver);
    // Fixed, screen-clamped window height with scrolling: content can never run off the bottom
    // of the display (AlwaysAutoResize used to push the guard/settings/status section off-screen).
    ImGui::SetNextWindowSize(ImVec2(520.0f, fminf(804.0f, fmaxf(300.0f, disp.y - 40.0f))), ImGuiCond_FirstUseEver);
    ImGui::Begin("Megabonk Trainer v1.0.69  [INSERT = hide, F11 = unload]", nullptr, ImGuiWindowFlags_None);
    ImGui::TextColored(ImVec4(0.56f, 0.83f, 1.0f, 1.0f), "Megabonk v1.0.69 - in-game overlay");
    ImGui::SeparatorText("Player / Combat");
    ImGui::Checkbox("God mode", &g_trainer.god_mode);
    hover_tip("Real damage still registers: armor, evasion, i-frames and on-damage effects run normally. HP drops normally but a lethal hit is clamped to 1 HP (death suppressed); HP is not refilled.");
    {
        bool in_run_now = InterlockedCompareExchange(&g_in_run_flag, 0, 0) != 0;
        if (!in_run_now) ImGui::BeginDisabled();
        if (ImGui::Button("Die / end run now", ImVec2(-1.0f, 0.0f))) {
            g_trainer.pause_on_menu = false;
            InterlockedExchange(&g_die_requested, 1);
        }
        hover_tip("Kills the player through PlayerHealth::KillPlayer (hp=0 -> normal PlayerDied/end-run flow) so you can stop an endless run and return to the menu. Turns God mode off first. Disabled outside a run.");
        if (!in_run_now) ImGui::EndDisabled();
    }
    ImGui::Checkbox("Enemy no-clip", &g_trainer.enemy_noclip);
    hover_tip("Disables Player <-> Enemy physics collision: enemies cannot push, pin or body-block you. Restores on toggle-off/unload.");
    {
        int dmg_steps = (int)lroundf(g_trainer.damage_mult);
        if (dmg_steps < 0) dmg_steps = 0;
        if (dmg_steps > 10000) dmg_steps = 10000;
        if (ImGui::SliderInt("Damage boost steps", &dmg_steps, 0, 10000, "%d"))
            g_trainer.damage_mult = (float)dmg_steps;
        hover_tip("Per-hit damage boost: adds the smallest integer number of +10% damage steps needed to make the hit lethal. 0 = off (vanilla damage). 10000 = AUTO (no cap, tracks enemy HP). Already-lethal 1x hits are untouched. Separate from the Stats tab DamageMultiplier stat; both stack.");
        if (dmg_steps >= 10000)
            ImGui::TextDisabled("AUTO: minimum steps to kill (no cap)");
        else
            ImGui::TextDisabled("cap x%.2f (+%.0f%%), boosts non-lethal hits only", 1.0 + 0.1 * dmg_steps, 10.0 * dmg_steps);
        char dstep_s[40];
        if (g_trainer.dmg_last_step < 1e12) snprintf(dstep_s, sizeof(dstep_s), "%.0f", g_trainer.dmg_last_step);
        else snprintf(dstep_s, sizeof(dstep_s), "%.4g", g_trainer.dmg_last_step);
        ImGui::TextDisabled("last +%s steps (+%.0f%% dmg) | hits %llu 1-shot %llu boosted %llu",
                            dstep_s, g_trainer.dmg_last_step * 10.0,
                            (unsigned long long)g_trainer.dmg_hits, (unsigned long long)g_trainer.dmg_onehit,
                            (unsigned long long)g_trainer.dmg_boosted);
    }
    ImGui::SliderFloat("Move speed", &g_trainer.speed, 1.0f, 10.0f, "x%.2f");
    hover_tip("Movement speed multiplier applied to PlayerMovementValues (move speed, max run speed, slide force). 1.0 = natural game speed.");
    ImGui::SliderFloat("Interact range", &g_trainer.interact, 1.0f, 2000.0f, "x%.0f");
    hover_tip("Multiplier on DetectInteractables range (x1 = natural; up to x2000). Also expands the scan radius of Smart E, auto-collect and auto-open (very large values cost FPS).");
    ImGui::SliderFloat("Pickup radius", &g_trainer.pickup, 0.0f, 2000.0f, "%.0f");
    hover_tip("Forces the pickup radius stat (0x1D) and DetectPickups sphere radius in world units. 0 = game's natural pickup stat.");

    ImGui::SeparatorText("Loot / Automation");
    ImGui::Checkbox("Spawn / Give window", &g_trainer.show_spawn_menu);
    hover_tip("Shows the separate Spawn / Give window: fuzzy search, give items/weapons/tomes, spawn powerups, Stats tab, Favorites tab (right-click rows to favorite).");
    ImGui::Checkbox("Free chests", &g_trainer.free_chests);
    hover_tip("Chest price is shown as 0 and the gold deduction on opening is cancelled. Also resets MoneyUtility.chestsPurchased to 0 so free chests don't inflate chest/trader prices.");
    ImGui::Checkbox("Free interactions", &g_trainer.free_interactions);
    hover_tip("All non-trader gold costs become 0: summons, microwaves, shrines, level-up banish/refresh/skip, chests. Trader shop buys stay paid.");
    ImGui::Checkbox("Auto-open chests", &g_trainer.auto_chests);
    hover_tip("Periodically opens the best affordable chest in range: free first, then corrupt > ghost > normal, nearest on ties (same order as Smart E). 3s pacing with spoofer.");
    ImGui::Checkbox("Auto-collect freebies", &g_trainer.auto_freebies);
    hover_tip("Auto-collects free interactables in range: pots, bananarang, magnet/Moai shrines, tumbleweed, gifts, boombox, cage keys, unlock pedestals, cages (with key), monster-drop chests and burgers.");
    ImGui::Checkbox("Smart E priority", &g_trainer.smart_interact);
    hover_tip("When pressing E, picks the best actionable target in range: free things -> affordable paid items by quality -> traders/menu shrines last; skips unaffordable chests.");
    ImGui::Checkbox("Better item descriptions", &g_trainer.better_item_desc);
    hover_tip("Item tooltips show accurate megabonkinfo.org v1.0.69 descriptions and scaling details instead of the game's vague/short description.");
    ImGui::Checkbox("Show item info in microwave", &g_trainer.microwave_item_desc);
    hover_tip("Hovering an item in the microwave shop shows the same game info box as the pause menu (with Better item descriptions details when enabled).");
    ImGui::Checkbox("Smart auto-upgrade", &g_trainer.smart_auto_upgrade);
    hover_tip("Hooks the game's own auto level-up upgrade (the one that starts after your configured auto-select level/threshold) and replaces its pure-rarity pick with our stat-aware marginal-value pick, granted instantly without opening any menu. Toggle OFF = vanilla game auto-select.");
    ImGui::Checkbox("Auto-pick shrine upgrades", &g_trainer.auto_shrine_upgrade);
    hover_tip("Auto-picks the best option in Moai/obelisk 3-item choices and 3-option shrine/encounter offer windows using the same stat-aware value weights. Does not touch manual level-up card picks below the game's auto-select threshold.");
    ImGui::Checkbox("Auto-pick microwave items", &g_trainer.auto_microwave);
    hover_tip("Auto-picks the best offered item in the microwave shop after ~350ms using curated item values (Joe's Dagger/Lamp/Cursed Doll high; Golden Sneakers/pure gold low; god-mode/speed-cheat context applied).");
    ImGui::Checkbox("Auto-charge shrines", &g_trainer.shrine_charge);
    hover_tip("Every live ChargeShrine thinks you are inside its zone, so all of them charge and complete automatically (each pops its reward encounter).");
    ImGui::Checkbox("Perma Stonks", &g_trainer.perma_stonks);
    hover_tip("Refreshes the Stonks gold powerup status effect every 3s during a run so it never expires (all kills give gold).");
    ImGui::Checkbox("Bunnyhop", &g_trainer.bunnyhop);
    hover_tip("Hold Space: when grounded, forces the jump-pressed input so MovementTick jumps again the moment the jump cooldown/ground check allows.");

    ImGui::SeparatorText("Enemy cap");
    {
        int max_en = g_trainer.max_enemies;
        if (max_en < 0) max_en = 0;
        if (max_en > 1000) max_en = 1000;
        if (ImGui::SliderInt("Max enemies cap", &max_en, 0, 1000, max_en <= 0 ? "game's own" : "%d"))
            g_trainer.max_enemies = max_en;
        hover_tip("0 = leave EnemyManager::GetNumMaxEnemies untouched (the game decides its natural cap). 1..1000 = force that exact concurrent enemy cap. Independent from the Difficulty stat in the Stats tab; mainly a performance/optimization control.");
        if (g_trainer.max_enemies <= 0)
            ImGui::TextDisabled("0 = game's own max-enemy cap");
        else
            ImGui::TextDisabled("cap forced to %d (independent of difficulty)", g_trainer.max_enemies);
    }
    ImGui::SeparatorText("Safety / Spoofer");
    {
        bool spoofer_always_on = true;
        ImGui::BeginDisabled();
        ImGui::Checkbox("Spoofer (ALWAYS ON)", &spoofer_always_on);
        ImGui::EndDisabled();
        hover_tip("Mandatory anti-ban protection, cannot be disabled. Sanitizes uploaded leaderboard details, rebuilds the stat block from natural stats, keeps Potato flags/telemetry plausible, runs a fail-closed upload gate, and keeps live telemetry shaping running even if the safety guard fails.");
    }
    ImGui::Checkbox("Block leaderboard uploads", &g_trainer.block_uploads);
    hover_tip("Upload kill-switch (default ON). ON = scores are never submitted (guard patches upload functions to return immediately). OFF = game may upload normally; the spoofer still sanitizes and the fail-closed upload gate still rejects invalid submissions. Sus anti-snitch is always ON and persists until restart.");
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", g_trainer.status);
    ImGui::PopTextWrapPos();
    if (g_trainer.err[0]) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", g_trainer.err);

    ImGui::SeparatorText("Guard / Settings");
    ImGui::PushTextWrapPos(0.0f);
    if (g_guard_ok)
        ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.55f, 1.0f), "SAFETY GUARD: %s", g_guard_msg);
    else
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "SAFETY GUARD FAILED: %s", g_guard_msg);
    ImGui::PopTextWrapPos();
    ImGui::Checkbox("Pause game while menu open", &g_trainer.pause_on_menu);
    hover_tip("Sets Time.timeScale to 0 while this overlay is visible; restores it when you hide the menu or unload.");
    if (ImGui::Button("Save settings now")) g_trainer.save_settings();
    hover_tip("Immediately writes all toggles/sliders to overlay_full_settings.txt next to the game exe (fallback %LOCALAPPDATA%\\MegabonkOverlay). Settings also auto-save ~0.8s after changes.");
    ImGui::SameLine();
    ImGui::TextDisabled("auto-saved next to the game exe");
    ImGui::TextDisabled("Cheats restore on unload (F11).");
    ImGui::End();
}

static HRESULT WINAPI hkResizeBuffers(IDXGISwapChain* sw, UINT bc, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    g_rtv_w = g_rtv_h = 0;
    return oResizeBuffers(sw, bc, w, h, fmt, flags);
}

static void draw_ui_item_tooltip();

static HRESULT WINAPI hkPresent(IDXGISwapChain* sw, UINT sync, UINT flags) {
    if (InterlockedCompareExchange(&g_unload_requested, 0, 0) ||
        (g_ext_unload_evt && WaitForSingleObject(g_ext_unload_evt, 0) == WAIT_OBJECT_0)) {
        if (!g_render_done) {
            if (g_paused_by_menu) { write_time_scale(g_saved_timescale); g_paused_by_menu = false; }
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
                log_line("imgui ready: hwnd=%p", (void*)g_hwnd);
            }
        }
        if (!g_imgui_ready) return oPresent(sw, sync, flags);
    }

    DXGI_SWAP_CHAIN_DESC sd;
    if (SUCCEEDED(sw->GetDesc(&sd))) {
        if (!g_rtv || sd.BufferDesc.Width != g_rtv_w || sd.BufferDesc.Height != g_rtv_h) create_rtv(sw);
    }

    // Global GetAsyncKeyState: only act on hotkeys while one of this process's windows is
    // foreground (otherwise F11 in a browser or F5 elsewhere would unload/rescan the overlay).
    bool focused = false;
    {
        HWND fg = GetForegroundWindow();
        DWORD fg_pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fg_pid);
        focused = (fg_pid != 0 && fg_pid == GetCurrentProcessId());
    }
    bool ins = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    if (ins && !g_insert_prev && focused) g_show_menu = !g_show_menu;
    g_insert_prev = ins;
    bool f11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    if (f11 && !g_f11_prev && focused) {
        g_f11_prev = f11;
        log_line("unload requested (F11)");
        request_unload();
        return oPresent(sw, sync, flags);
    }
    g_f11_prev = f11;

    g_trainer.tick();

    if (g_show_menu != g_menu_was_open) {
        log_line("menu %s", g_show_menu ? "shown" : "hidden");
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
    ImGui::GetIO().MouseDrawCursor = false;
    ImGui::NewFrame();
    if (!g_show_menu) {
        // ImGui backend only gets mouse-move events while the menu windows proc forwards them;
        // when the overlay menu is hidden, poll the real cursor so item tooltips stay under it.
        POINT cp;
        if (GetCursorPos(&cp) && ScreenToClient(g_hwnd, &cp))
            ImGui::GetIO().MousePos = ImVec2((float)cp.x, (float)cp.y);
    }
    if (g_show_menu) draw_menu();
    if (g_show_menu && g_trainer.show_spawn_menu) draw_spawn_menu();
    if (!g_show_menu) draw_ui_item_tooltip();
    ImGui::Render();
    if (g_rtv) {
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }
    return oPresent(sw, sync, flags);
}

static void __fastcall hkDIUpdate(void* self, void* method) {
    bool ext_unload = g_ext_unload_evt && WaitForSingleObject(g_ext_unload_evt, 0) == WAIT_OBJECT_0;
    if (g_ga && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !ext_unload && !g_render_done) {
        init_il2cpp_api();
        if (g_guard_ok && g_trainer.pause_on_menu) {
            if (g_show_menu && !g_paused_by_menu) {
                g_saved_timescale = read_time_scale();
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
    if (oDIUpdate) oDIUpdate(self, method);
}

// E pressed: pick the prioritized interactable (free -> affordable paid best quality -> traders)
// before the game's TryInteract reads currentInteractable (+0x28) and calls virtual Interact.
static const char* cls_name_of(uintptr_t obj, char* buf, size_t bufsz) {
    buf[0] = 0;
    if (!obj || !g_ga || !readable(obj, 0x18)) return "none";
    uintptr_t k = rd<uintptr_t>(obj);
    if (!klass_name(k, buf, bufsz) || !buf[0]) return "unknown";
    return buf;
}

static void __fastcall hkTryInteract(void* self, void* method) {
    char cb0[64], cb1[64];
    uintptr_t cur0 = self ? rd<uintptr_t>((uintptr_t)self + Off::DI_CURRENT_INTERACTABLE) : 0;
    const char* n0 = cls_name_of(cur0, cb0, sizeof(cb0));
    if (g_ga && g_guard_ok && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done)
        g_trainer.select_best_interactable(self);
    uintptr_t cur1 = self ? rd<uintptr_t>((uintptr_t)self + Off::DI_CURRENT_INTERACTABLE) : 0;
    const char* n1 = cls_name_of(cur1, cb1, sizeof(cb1));
    log_line("E press: before=%s(0x%llx) after=%s(0x%llx)", n0, (unsigned long long)cur0, n1, (unsigned long long)cur1);
    if (oTryInteract) oTryInteract(self, method);
    if (g_trainer.last_smart_free) {
        g_trainer.freebie_recent_add(g_trainer.last_smart_free);
        g_trainer.last_smart_free = 0;
    }
    if (g_trainer.last_smart_boss) {
        g_trainer.boss_spawn_used_add(g_trainer.last_smart_boss);
        g_trainer.last_smart_boss = 0;
    }
}

// Enemy::Damage(self, DamageContainer*): raise DamageContainer.damage (+0x1c) by the smallest
// integer number of +10% steps needed to make this hit lethal, then restore it after the original.
//  - 1x hit already kills: leave damage completely untouched (no overkill cap / no early clamp).
//  - otherwise (slider N > 0): smallest k >= 1 with (orig * (1 + 0.1*k)) * extra >= hp, capped at
//    N unless AUTO (N = 10000, no step ceiling). extra = elite damage multiplier (flags bit0) *
//    damage reduction factor (1 - [enemy+0xd8] unless container flags &5==5), mirroring
//    Enemy::Damage's own post-entry multipliers.
//  - steps == 0: normal hits are left unchanged.
static void spoof_clear_flags_fast();

static void __fastcall hkEnemyDamage(void* self, void* container, void* method) {
    if (!g_ga || !g_guard_ok || InterlockedCompareExchange(&g_unload_requested, 0, 0) || g_render_done) {
        if (oEnemyDamage) oEnemyDamage(self, container, method);
        if (g_ga && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) spoof_clear_flags_fast();
        return;
    }
    float steps_f = g_trainer.damage_mult;
    // Damage boost off (0 = natural damage): hot path is just the original call + 2-instruction
    // spoofer flag check. Massive-kill AoE calls Enemy::Damage thousands of times per second.
    if (steps_f <= 0.0001f) {
        if (oEnemyDamage) oEnemyDamage(self, container, method);
        spoof_clear_flags_fast();
        return;
    }
    bool wrote = false;
    float orig = 0.0f;
    if (container && self) {
        orig = *(volatile float*)((char*)container + Off::DAMAGE_CONTAINER_DAMAGE_FIELD);
        if (orig > 0.0f && orig < 1e30f) {
            g_trainer.dmg_hits++;
            float extra = 1.0f;
            if (rd_raw<uint32_t>((uintptr_t)self + Off::ENEMY_FLAGS_FIELD) & 1u) {
                typedef float (__fastcall* GetStatFn)(int, void*);
                float st = ((GetStatFn)(g_ga + Off::PICKUP_GETSTAT_RVA))(0x17, nullptr);
                if (st > 0.01f && st < 1000.0f) extra *= st;
            }
            float red = rd_raw<float>((uintptr_t)self + Off::ENEMY_DMG_REDUCTION_FIELD);
            uint32_t cflags = rd_raw<uint32_t>((uintptr_t)container + Off::DAMAGE_CONTAINER_FLAGS_FIELD);
            if (red > 0.0f && red < 0.999f && (cflags & 5u) != 5u) extra *= (1.0f - red);

            float hp = rd_raw<float>((uintptr_t)self + Off::ENEMY_HP_FIELD);
            int steps = (int)lroundf(steps_f);
            if (steps < 0) steps = 0;
            if (steps > 10000) steps = 10000;
            bool auto_steps = steps >= 10000; // max slider = auto: no step ceiling
            float desired = orig;
            if (hp > 0.0f && extra > 0.0f) {
                float baseActual = orig * extra;
                if (baseActual >= hp) {
                    // 1x already kills: do not boost and do not add an artificial overkill cap.
                    g_trainer.dmg_onehit++;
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
                    if ((desired * extra) >= hp) g_trainer.dmg_boosted++;
                }
            }
            if (desired < 0.0f) desired = 0.0f;
            // Spoofer multi-hit: if the required boost is > x2.0 and can be split into 2..16
            // plausible hits (each <= x2.0), deliver them as separate Enemy::Damage calls so the
            // monster dies from several believable hits instead of one huge hit.
            if (orig > 0.0f && desired > orig && hp > 0.0f) {
                float need_factor = desired / orig;
                if (need_factor > 2.0f) {
                    int n = (int)ceilf(need_factor / 2.0f);
                    if (n >= 2 && n <= 16) {
                        int done_hits = 0;
                        for (int h = 0; h < n; h++) {
                            float hp_now = rd_raw<float>((uintptr_t)self + Off::ENEMY_HP_FIELD);
                            if (!(hp_now > 0.0f)) break;
                            float need_f = (hp_now * 1.02f) / (orig * extra);
                            float use_f = need_f > 2.0f ? 2.0f : need_f;
                            if (use_f < 1.0f) use_f = 1.0f;
                            float dmg = orig * use_f;
                            *(float*)((char*)container + Off::DAMAGE_CONTAINER_DAMAGE_FIELD) = dmg;
                            if (oEnemyDamage) oEnemyDamage(self, container, method);
                            done_hits++;
                            g_trainer.dmg_split_hits++;
                        }
                        *(float*)((char*)container + Off::DAMAGE_CONTAINER_DAMAGE_FIELD) = orig;
                        spoof_clear_flags_fast();
                        if (g_trainer.dmg_split_log_budget > 0) {
                            g_trainer.dmg_split_log_budget--;
                            log_line("spoofer: split hit into %d believable hits (orig=%.1f needed x%.2f)", done_hits, orig, desired / orig);
                        }
                        return;
                    }
                }
            }
            if (desired != orig) {
                *(volatile float*)((char*)container + Off::DAMAGE_CONTAINER_DAMAGE_FIELD) = desired;
                wrote = true;
            }
        }
    }
    if (oEnemyDamage) oEnemyDamage(self, container, method);
    if (wrote) *(volatile float*)((char*)container + Off::DAMAGE_CONTAINER_DAMAGE_FIELD) = orig;
    spoof_clear_flags_fast();
}

// Bunnyhop: while Space is held and the player is grounded, force PlayerMovement's jump-pressed
// byte (+0x128) before MovementTick reads it; MovementTick then calls Jump() as soon as CanJump()
// allows (i.e., the moment the player is grounded and off jump cooldown).
static void __fastcall hkMovementTick(void* self, void* method) {
    if (g_ga && g_guard_ok && self && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) {
        if (g_trainer.bunnyhop && (GetAsyncKeyState(VK_SPACE) & 0x8000) &&
            rd<uint8_t>((uintptr_t)self + Off::PM_GROUNDED_FIELD) != 0) {
            wr_raw<uint8_t>((uintptr_t)self + Off::PM_JUMP_INPUT_FIELD, 1);
        }
    }
    if (oMovementTick) oMovementTick(self, method);
}

// Borgar ("burger") auto-collect: Borgar::Update runs every frame on live, active, enabled
// instances only, so `self` is guaranteed valid here (unlike heap-scanned candidates). If the
// burger is within the pickup radius, heal with the same formula as Borgar::OnCollisionEnter
// (max(flatHeal, ratioHeal * combinedMaxHp)) and call DestroyBorgar (deactivate + pool release),
// then skip the original Update since the object is gone. Otherwise run the original Update
// (its timeout/despawn logic).
static void __fastcall hkBorgarUpdate(void* self, void* method) {
    if (self && g_ga && g_guard_ok && g_trainer.auto_freebies && g_trainer.borgar_cache_ok &&
        g_trainer.borgar_ph &&
        !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) {
        float radius = g_trainer.pickup;
        if (radius <= 0.0f) {
            // 0 = natural pickup radius: use the game's own stat (pickup hook is unpatched then).
            typedef float (__fastcall* GetStatFn)(int, void*);
            radius = ((GetStatFn)(g_ga + Off::PICKUP_GETSTAT_RVA))(Off::DP_PICKUP_STAT_ID, nullptr);
            if (!(radius > 0.0f) || radius > 3000.0f) radius = 3.0f;
        }
        if (radius < 3.0f) radius = 3.0f;
        if (radius > 3000.0f) radius = 3000.0f;
        float r2 = radius * radius;
        typedef void* (__fastcall* GetTransformFn)(void*, void*);
        typedef void  (__fastcall* GetPosFn)(void*, void*, void*);
        void* tr = ((GetTransformFn)(g_ga + Off::COMPONENT_GET_TRANSFORM_RVA))(self, nullptr);
        if (tr) {
            float bpos[3] = { 0, 0, 0 };
            ((GetPosFn)(g_ga + Off::TRANSFORM_GET_POSITION_RVA))(bpos, tr, nullptr);
            float dx = bpos[0] - g_trainer.borgar_player_pos[0];
            float dy = bpos[1] - g_trainer.borgar_player_pos[1];
            float dz = bpos[2] - g_trainer.borgar_player_pos[2];
            if (dx * dx + dy * dy + dz * dz <= r2) {
                typedef void (__fastcall* HealFn)(void*, float, uint8_t, void*);
                typedef void (__fastcall* DestroyBorgarFn)(void*, void*);
                int flat = rd<int>((uintptr_t)self + Off::BORGAR_FLAT_HEAL_FIELD);
                float ratio = rd<float>((uintptr_t)self + Off::BORGAR_RATIO_HEAL_FIELD);
                if (flat < 0) flat = 0;
                if (!(ratio >= 0.0f) || ratio > 1000.0f) ratio = 0.0f;
                float heal_f = (float)flat;
                float rh = (float)g_trainer.borgar_maxhp * ratio;
                if (rh > heal_f) heal_f = rh;
                int heal_i = (int)heal_f;
                if (heal_i < 0) heal_i = 0;
                float heal_amt = (float)heal_i;
                ((HealFn)(g_ga + Off::PH_HEAL_RVA))((void*)g_trainer.borgar_ph, heal_amt, 1, nullptr);
                ((DestroyBorgarFn)(g_ga + Off::BORGAR_DESTROY_RVA))(self, nullptr);
                g_trainer.burgers_collected++;
                if (g_trainer.burger_log_budget > 0) {
                    g_trainer.burger_log_budget--;
                    log_line("auto-collected burger: heal=%.0f (flat=%d ratio=%.3f maxhp=%d) [%d]",
                             heal_amt, flat, ratio, g_trainer.borgar_maxhp, g_trainer.burgers_collected);
                }
                return;
            }
        }
    }
    if (oBorgarUpdate) oBorgarUpdate(self, method);
}

// OpenChest / ChargeShrine instance capture: Awake fires once per component instance, so
// registering `this` avoids the expensive full-heap sweeps (1.2GB every 2.5s) that were
// dropping FPS. The scanner keeps a slow 30s fallback sweep for objects created before a
// mid-run overlay injection.
static void __fastcall hkOpenChestAwake(void* self, void* method) {
    if (oOpenChestAwake) oOpenChestAwake(self, method);
    if (self && g_ga && g_guard_ok && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) {
        AcquireSRWLockExclusive(&g_oc_lock);
        merge_cand(g_oc_cands, g_oc_cand_count, 64, g_oc_rr, (uintptr_t)self);
        ReleaseSRWLockExclusive(&g_oc_lock);
    }
}

static void __fastcall hkChargeShrineAwake(void* self, void* method) {
    if (oChargeShrineAwake) oChargeShrineAwake(self, method);
    if (self && g_ga && g_guard_ok && !InterlockedCompareExchange(&g_unload_requested, 0, 0) && !g_render_done) {
        AcquireSRWLockExclusive(&g_oc_lock);
        merge_cand(g_cs_cands, g_cs_cand_count, 128, g_cs_rr, (uintptr_t)self);
        ReleaseSRWLockExclusive(&g_oc_lock);
    }
}

// ---- stat modifiers (GetStat hook) -----------------------------------------
// Stats tab sliders (including Luck 0x1E and Difficulty 0x26) override EStat values for all
// local gameplay readers (0 = natural). Leaderboards::UploadScore's 15 stat reads are guarded by
// return address and the spoofer rebuilds uploaded stats from natural values (ctx flag).
static volatile LONG g_spoof_natural_stat_ctx = 0; // when set: GetStat returns natural values (upload/spoofer)

static bool spoof_ret_in(uintptr_t ret, const uint32_t* list, int n) {
    for (int i = 0; i < n; i++) if (ret == list[i]) return true;
    return false;
}

static float __fastcall hkStatsNewGetStat(void* self, int stat, void* a2) {
    if (g_ga && g_guard_ok) {
        // UploadScore's 15 stat reads must always see natural values (never slider overrides).
        static const uint32_t kUploadRets[15] = {
            0x3E3113, 0x3E313F, 0x3E3163, 0x3E3187, 0x3E31A8, 0x3E31C8, 0x3E31EC, 0x3E3210,
            0x3E3234, 0x3E3258, 0x3E327C, 0x3E32A0, 0x3E32C4, 0x3E32E4, 0x3E3308 };
        float ov = 0.0f;
        bool slider = false;
        switch (stat) {
            // Round to whole percent / integer projectile count (matches UI labels + game rounding).
            case 0x00: if (g_trainer.stat_maxhp > 0.5f) { ov = roundf(g_trainer.stat_maxhp); slider = true; } break;
            case 0x01: if (g_trainer.stat_hpregen > 0.5f) { ov = g_trainer.stat_hpregen; slider = true; } break;
            case 0x2F: if (g_trainer.stat_overheal > 0.5f) { ov = g_trainer.stat_overheal; slider = true; } break;
            case 0x02: if (g_trainer.stat_shield > 0.5f) { ov = g_trainer.stat_shield; slider = true; } break;
            case 0x04: if (g_trainer.stat_armor_pct > 0.5f) { ov = roundf(g_trainer.stat_armor_pct) * 0.01f; slider = true; } break;
            case 0x05: if (g_trainer.stat_evasion_pct > 0.5f) { ov = roundf(g_trainer.stat_evasion_pct) * 0.01f; slider = true; } break;
            case 0x11: if (g_trainer.stat_lifesteal_pct > 0.5f) { ov = roundf(g_trainer.stat_lifesteal_pct) * 0.01f; slider = true; } break;
            case 0x03: if (g_trainer.stat_thorns > 0.5f) { ov = g_trainer.stat_thorns; slider = true; } break;
            case 0x0C: if (g_trainer.stat_dmg_pct > 0.5f) { ov = roundf(g_trainer.stat_dmg_pct) * 0.01f; slider = true; } break;
            case 0x12: if (g_trainer.stat_crit_pct > 0.5f) { ov = roundf(g_trainer.stat_crit_pct) * 0.01f; slider = true; } break;
            case 0x13: if (g_trainer.stat_critdmg_pct > 0.5f) { ov = roundf(g_trainer.stat_critdmg_pct) * 0.01f; slider = true; } break;
            case 0x0F: if (g_trainer.stat_aspd_pct > 0.5f) { ov = roundf(g_trainer.stat_aspd_pct) * 0.01f; slider = true; } break;
            case 0x10: if (g_trainer.stat_proj > 0.5f) { ov = (float)lroundf(g_trainer.stat_proj); slider = true; } break;
            case 0x2D: if (g_trainer.stat_bounces > 0.5f) { ov = (float)lroundf(g_trainer.stat_bounces); slider = true; } break;
            case 0x09: if (g_trainer.stat_size_pct > 0.5f) { ov = roundf(g_trainer.stat_size_pct) * 0.01f; slider = true; } break;
            case 0x0B: if (g_trainer.stat_projspeed_pct > 0.5f) { ov = roundf(g_trainer.stat_projspeed_pct) * 0.01f; slider = true; } break;
            case 0x0A: if (g_trainer.stat_duration_pct > 0.5f) { ov = roundf(g_trainer.stat_duration_pct) * 0.01f; slider = true; } break;
            case 0x17: if (g_trainer.stat_elitedmg_pct > 0.5f) { ov = roundf(g_trainer.stat_elitedmg_pct) * 0.01f; slider = true; } break;
            case 0x18: if (g_trainer.stat_knockback_pct > 0.5f) { ov = roundf(g_trainer.stat_knockback_pct) * 0.01f; slider = true; } break;
            case 0x19: if (g_trainer.stat_movespd_pct > 0.5f) { ov = roundf(g_trainer.stat_movespd_pct) * 0.01f; slider = true; } break;
            case 0x2E: if (g_trainer.stat_extra_jumps > 0.5f) { ov = (float)lroundf(g_trainer.stat_extra_jumps); slider = true; } break;
            case 0x1A: if (g_trainer.stat_jumpheight > 0.5f) { ov = g_trainer.stat_jumpheight; slider = true; } break;
            case 0x1E: if (g_trainer.stat_luck_pct > 0.5f) { ov = roundf(g_trainer.stat_luck_pct) * 0.01f; slider = true; } break;
            case 0x26: if (g_trainer.stat_diff_pct > 0.5f) { ov = roundf(g_trainer.stat_diff_pct) * 0.01f; slider = true; } break;
            case 0x1D: if (g_trainer.stat_pickuprange > 0.5f) { ov = g_trainer.stat_pickuprange; slider = true; } break;
            case 0x20: if (g_trainer.stat_xp_pct > 0.5f) { ov = roundf(g_trainer.stat_xp_pct) * 0.01f; slider = true; } break;
            case 0x1F: if (g_trainer.stat_gold_pct > 0.5f) { ov = roundf(g_trainer.stat_gold_pct) * 0.01f; slider = true; } break;
            case 0x31: if (g_trainer.stat_silver_pct > 0.5f) { ov = roundf(g_trainer.stat_silver_pct) * 0.01f; slider = true; } break;
            case 0x27: if (g_trainer.stat_elitespawn_pct > 0.5f) { ov = roundf(g_trainer.stat_elitespawn_pct) * 0.01f; slider = true; } break;
            case 0x28: if (g_trainer.stat_powerupmult_pct > 0.5f) { ov = roundf(g_trainer.stat_powerupmult_pct) * 0.01f; slider = true; } break;
            case 0x29: if (g_trainer.stat_powerupchance_pct > 0.5f) { ov = roundf(g_trainer.stat_powerupchance_pct) * 0.01f; slider = true; } break;
            default: break;
        }
        if (slider) {
            if (!InterlockedCompareExchange(&g_spoof_natural_stat_ctx, 0, 0)) {
                uintptr_t ret = (uintptr_t)__builtin_return_address(0) - g_ga;
                bool upload_read = (ret >= 0x3E3100 && ret <= 0x3E3320) && spoof_ret_in(ret, kUploadRets, 15);
                if (!upload_read) return ov;
            }
        }
    }
    if (!oGetStatNew) return 0.0f;
    return oGetStatNew(self, stat, a2);
}

// ---- Spoofer: leaderboard upload sanitizer ------------------------------------------------
// Hook Leaderboards::CanShowScore(ctx, score, int[] details, out msg, extra). UploadScore fills
// the details blob (incl. Potato flags/telemetry at 26..40 and the 15 player stats at 41..55)
// and calls CanShowScore with that same array before queueing it. When the spoofer is ON we
// clean the array in place: clear Potato.flags (details[40]) and clamp the damage/kills-per-minute
// telemetry under 75% of the game's own Potato thresholds, so the run passes validation and the
// uploaded telemetry stays plausible. Hash, score, kills and XP fields are left untouched.
static int g_spoof_log_budget = 20;

static uint32_t spoof_rand_u32() {
    static uint32_t st = 0;
    if (!st) st = (uint32_t)GetTickCount64() ^ 0x9E3779B9u;
    st ^= st << 13; st ^= st >> 17; st ^= st << 5;
    return st;
}
static float spoof_rand_range(float lo, float hi) {
    return lo + (hi - lo) * (float)(spoof_rand_u32() & 0xFFFFFFu) / 16777215.0f;
}

static void spoof_sanitize_details(int* d, bool from_upload) {
    if (!d) return;
    const int orig_sec = d[2], orig_flags = d[40], orig_xp = d[8];
    d[40] = 0; // Potato.flags (incl. Gold / Damage / KillsPerMinute / Collision / Hp / Kills)

    // 1) Auto-fix run time: CanShowScore requires kills <= max(10000, sec*500) and
    //    details[6] <= min(sec/60, 1500) + 420. Bump played seconds minimally when needed.
    int kills = d[10] > d[9] ? d[10] : d[9];
    long long need_sec = 0;
    if (kills > 10000) need_sec = ((long long)kills + 499) / 500;
    // believable minimum run time from the game's kill-per-minute thresholds (90% caps:
    // 450 kills by 1min, 1800 by 2min, 9000 by 5min, 45000 by 10min; beyond that <=500 kills/s)
    if (kills > 450) {
        long long tmin;
        if (kills <= 1800) tmin = 120;
        else if (kills <= 9000) tmin = 300;
        else if (kills <= 45000) tmin = 600;
        else tmin = 600 + ((long long)kills - 45000 + 499) / 500;
        if (tmin > need_sec) need_sec = tmin;
    }
    if (d[6] > 420) {
        long long need6 = (long long)(d[6] - 420) * 60;
        if (need6 > need_sec) need_sec = need6;
    }
    if (need_sec > 0) {
        int pct = 15 + (int)(spoof_rand_u32() % 26u); // random 15..40% margin above the exact bound
        need_sec += need_sec * pct / 100;
    }
    if (d[2] < 1) d[2] = 1;
    if (need_sec > d[2]) d[2] = (int)(need_sec > 2000000000LL ? 2000000000LL : need_sec);
    if (d[2] > 2000000000) d[2] = 2000000000;

    // 2) Clamp XP under CanShowScore bound: d[8] <= (d[11]*10 + d[10]) * rate * 1.5
    {
        float rate = 0.0f;
        uintptr_t k = rd<uintptr_t>(g_ga + Off::LB_XP_RATE_SLOT_RVA);
        if (k && readable(k + 0xB8, 8)) {
            uintptr_t st = rd<uintptr_t>(k + 0xB8);
            if (st) {
                float r = rd<float>(st);
                if (r > 0.0001f && r < 1e6f) rate = r;
            }
        }
        if (rate > 0.0f) {
            double xpbound_d = (double)((long long)d[11] * 10 + d[10]) * (double)rate * 1.5;
            if (xpbound_d < 0.0) xpbound_d = 0.0;
            if (xpbound_d > 2000000000.0) xpbound_d = 2000000000.0;
            int xpbound = (int)(xpbound_d * 0.9); // 10% safety margin
            if (d[8] < 0) d[8] = 0;
            if (d[8] > xpbound) d[8] = xpbound;
        }
    }

    // 3) Potato telemetry: clamp damage / kills-per-minute buckets under 75% of the game's
    //    own thresholds and make them rise progressively with run time instead of spiking.
    uintptr_t ps = g_trainer.potato_static;
    if (ps && readable(ps + 0x50, 4)) {
        float caps[4] = {
            rd<float>(ps + Off::POTATO_DMG_MIN1_MAX), rd<float>(ps + Off::POTATO_DMG_MIN2_MAX),
            rd<float>(ps + Off::POTATO_DMG_MIN5_MAX), rd<float>(ps + Off::POTATO_DMG_MIN10_MAX) };
        for (int i = 0; i < 4; i++) {
            int v = d[26 + i];
            if (v < 0) { d[26 + i] = 0; continue; }
            if (caps[i] > 0.0f) {
                int lim = (int)(caps[i] * spoof_rand_range(0.72f, 0.88f));
                if (v > lim) d[26 + i] = lim;
            }
        }
        for (int i = 1; i < 4; i++)
            if (d[26 + i] < d[26 + i - 1]) d[26 + i] = d[26 + i - 1];

        int km[4] = {
            rd<int>(ps + Off::POTATO_MAXKILLS1), rd<int>(ps + Off::POTATO_MAXKILLS2),
            rd<int>(ps + Off::POTATO_MAXKILLS5), rd<int>(ps + Off::POTATO_MAXKILLS10) };
        static const int kMinMark[4] = { 1, 2, 5, 10 };
        double secs = d[2] > 0 ? (double)d[2] : 1.0;
        int prev = 0;
        for (int i = 0; i < 4; i++) {
            int v = d[30 + i];
            if (v < 0) v = 0;
            if (v > kills) v = kills;
            if (km[i] > 0) {
                int lim = (int)((double)km[i] * spoof_rand_range(0.86f, 0.95f)); // random margin under threshold
                if (v > lim) v = lim;
            }
            // smooth cumulative curve with light per-run randomness (looks like organic farming,
            // never pinned at exact threshold caps)
            double curve = spoof_rand_range(0.86f, 0.97f);
            double frac = ((double)kMinMark[i] * 60.0) / secs;
            if (frac > 1.0) frac = 1.0;
            int target = (int)((double)kills * frac * curve + 0.5);
            if (v > target) v = target;
            if (v < prev) v = prev;
            d[30 + i] = v;
            prev = v;
        }
    }
    // 4) Hard guarantee: rebuild the uploaded 15-stat block (details[41..55]) from the game's
    //    real PlayerStats::GetStat values (same stat ids/multipliers UploadScore uses). This
    //    ensures cheat sliders (Difficulty, Luck, interact/pickup radius, speed, ...) never leak
    //    into the uploaded snapshot — only the game's own item-derived stats are exposed.
    //    Only done for UploadScore calls (run-end context, player inventory alive).
    if (from_upload && g_ga) {
        static const int kDStat[15] = {
            0x26, 0x1E, 0x04, 0x19, 0x00, 0x0C, 0x0F, 0x12, 0x13, 0x09, 0x20, 0x1D, 0x10, 0x11, 0x1F };
        static const unsigned char kDmul[15] = { 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1 };
        typedef float (__fastcall* GetStatIdxFn)(int, void*);
        GetStatIdxFn gs = (GetStatIdxFn)(g_ga + Off::PICKUP_GETSTAT_RVA);
        InterlockedExchange(&g_spoof_natural_stat_ctx, 1);
        for (int i = 0; i < 15; i++) {
            float v = gs(kDStat[i], nullptr);
            if (v == v && v >= 0.0f && v < 1.0e6f) {
                int iv = kDmul[i] ? (int)(v * 100.0f) : (int)v;
                if (iv < 0) iv = 0;
                d[41 + i] = iv;
            }
        }
        InterlockedExchange(&g_spoof_natural_stat_ctx, 0);
    }
    if (d[41] < 0) d[41] = 0;
    if (d[42] < 0) d[42] = 0;
    if (d[34] < 0) d[34] = 0;
    {
        int maxb = d[26];
        for (int i = 1; i < 4; i++) if (d[26 + i] > maxb) maxb = d[26 + i];
        if (d[34] < maxb) d[34] = maxb;
    }
    for (int i = 35; i <= 39; i++) if (d[i] < 0) d[i] = 0;

    if (g_spoof_log_budget > 0 && (d[2] != orig_sec || orig_flags != 0 || d[8] != orig_xp)) {
        g_spoof_log_budget--;
        log_line("spoofer: sanitized details kills=%d sec %d->%d xp %d->%d flags %d->0 km=[%d,%d,%d,%d] dmg=[%d,%d,%d,%d]",
                 kills, orig_sec, d[2], orig_xp, d[8], orig_flags,
                 d[30], d[31], d[32], d[33], d[26], d[27], d[28], d[29]);
    }
}

static int g_upload_capture_budget = 30;

static void spoof_log_capture(int score, int* d, int canshow) {
    log_line("upload capture: score=%d canshow=%d sec=%d lvl=%d kills=%d enemyKills=%d xp=%d flags=%d dmg=[%d,%d,%d,%d] km=[%d,%d,%d,%d] totDmg=%d coll=%d pdmgCalls=%d blocks=%d taken=%d totTaken=%d",
             score, canshow, d[2], d[7], d[10], d[9], d[8], d[40],
             d[26], d[27], d[28], d[29], d[30], d[31], d[32], d[33],
             d[34], d[35], d[36], d[37], d[38], d[39]);
    log_line("upload capture stats (natural item stats): diff=%d luck=%d armor=%d move=%d maxhp=%d dmgx=%d aspd=%d crit=%d critdmg=%d size=%d xpGain=%d pickupRange=%d proj=%d lifesteal=%d goldGain=%d",
             d[41], d[42], d[43], d[44], d[45], d[46], d[47], d[48], d[49], d[50], d[51], d[52], d[53], d[54], d[55]);
}

static bool spoof_hash_arr_matches(void* arr, int* d, bool& valid) {
    valid = false;
    if (!arr || !readable((uintptr_t)arr + 0x18, 4)) return false;
    int len = rd<int>((uintptr_t)arr + 0x18);
    uintptr_t data = (uintptr_t)arr + 0x20;
    if (len < 8 || !readable(data, 8 * 4)) return false;
    valid = true;
    for (int i = 0; i < 8; i++) {
        int expected = rd<int>(data + (uintptr_t)i * 4);
        if (expected != d[12 + i]) return false;
    }
    return true;
}

// CanShowScore accepts details[12..19] matching EITHER GenerateScoreHashNew(score, ctx) OR
// GenerateScoreHash(score). The old gate only checked the legacy hash and falsely rejected
// valid UploadScore submissions (log 01:14:46: orig canshow=1 'All checks passed', reason=9).
static bool spoof_verify_hash(int score, int* d, void* ctx) {
    if (!g_ga) return true;
    bool verified = false, valid = false;
    typedef void* (__fastcall* GenHashFn)(int, void*);
    void* arr = ((GenHashFn)(g_ga + Off::LB_GEN_SCORE_HASH_RVA))(score, nullptr);
    bool match = spoof_hash_arr_matches(arr, d, valid);
    if (valid) verified = true;
    if (match) return true;
    typedef void* (__fastcall* GenHashNewFn)(int, void*, void*);
    void* arr2 = ((GenHashNewFn)(g_ga + Off::LB_GEN_SCORE_HASH_NEW_RVA))(score, ctx, nullptr);
    valid = false;
    match = spoof_hash_arr_matches(arr2, d, valid);
    if (valid) verified = true;
    if (match) return true;
    return !verified; // cannot verify either hash: rely on the game's own validator
}

static void spoof_clear_flags_fast() {
    uintptr_t ps = g_trainer.potato_static;
    if (!ps) return; // spoofer always ON
    if (rd_raw<int>(ps + Off::POTATO_FLAGS) != 0) wr_raw<int>(ps + Off::POTATO_FLAGS, 0);
}

static void read_il2cpp_string_ascii(void* s, char* out, size_t maxn) {
    out[0] = 0;
    if (!s) return;
    uintptr_t sp = (uintptr_t)s;
    if (!readable(sp + 0x14, 4)) return;
    int len = rd<int>(sp + 0x10);
    if (len < 0 || len > 240) return;
    size_t o = 0;
    for (int i = 0; i < len && o + 1 < maxn; i++) {
        uint16_t c = rd<uint16_t>(sp + 0x14 + (uintptr_t)i * 2);
        out[o++] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    out[o] = 0;
}

static unsigned char __fastcall hkCanShowScore(void* ctx, int score, void* details, void* outmsg, void* extra) {
    bool from_upload = false;
    if (g_ga) {
        uintptr_t ret = (uintptr_t)__builtin_return_address(0) - g_ga;
        from_upload = (ret == 0x3E34BC); // UploadScore's call site
    }
    // Spoofer is mandatory and always runs. If the safety guard is failed (upload gate patches
    // not installed) our own upload is still fail-closed via the kill-switch below.
    if (!g_ga) {
        if (from_upload && InterlockedCompareExchange(&g_block_uploads, 0, 0) != 0) return 0;
        return oCanShowScore ? oCanShowScore(ctx, score, details, outmsg, extra) : 0;
    }
    if (from_upload && !g_guard_ok && InterlockedCompareExchange(&g_block_uploads, 0, 0) != 0) return 0;
    int len = 0;
    int* dp = nullptr;
    if (details && readable((uintptr_t)details + 0x18, 4)) {
        len = rd<int>((uintptr_t)details + 0x18);
        uintptr_t data = (uintptr_t)details + 0x20;
        if (len >= 56 && readable(data, 56 * 4)) dp = (int*)data;
    }
    // Sanitize only our own UploadScore submission. Other CanShowScore callers
    // (LeaderboardUtility::GetEntriesKills, SteamLeaderboardNew::OnDownloadResultsGlobal,
    // LeaderboardUiNew::Refresh) validate downloaded/global entries; mutating their detail
    // arrays would alter/clean OTHER players' entries in our local view.
    if (dp && from_upload) spoof_sanitize_details(dp, true);
    unsigned char r = oCanShowScore ? oCanShowScore(ctx, score, details, outmsg, extra) : 0;
    if (from_upload) {
        char msg[160] = "";
        if (outmsg && readable((uintptr_t)outmsg, 8)) {
            void* msgstr = rd<void*>((uintptr_t)outmsg);
            read_il2cpp_string_ascii(msgstr, msg, sizeof(msg));
        }
        // Fail-closed upload gate: only let a submission through if the game's own validator
        // accepted it AND all critical invariants hold. If anything cannot be fixed/validated,
        // reject the submission (force CanShowScore false -> UploadScore skips the upload) and
        // automatically re-engage the upload kill-switch.
        bool ok = (r != 0) && dp != nullptr;
        int why = ok ? 0 : 1; // 1 = original CanShowScore rejected / missing details
        if (ok) {
            if (dp[40] != 0) { ok = false; why = 2; }                          // Potato flags not clean
            else if (dp[9] != dp[10] || dp[10] != score) { ok = false; why = 3; } // kills/score mismatch
            else if (dp[2] <= 0) { ok = false; why = 4; }                      // invalid run time
            else if (dp[10] > 10000 && (long long)dp[2] * 500 < (long long)dp[10]) { ok = false; why = 5; } // kills/sec
            else if (dp[8] < 0) { ok = false; why = 6; }                       // negative XP
            for (int i = 41; i <= 55 && ok; i++)
                if (dp[i] < 0 || dp[i] > 100000000) { ok = false; why = 7; }   // absurd stat
            for (int i = 26; i <= 33 && ok; i++)
                if (dp[i] < 0) { ok = false; why = 8; }
            if (ok && !spoof_verify_hash(score, dp, ctx)) { ok = false; why = 9; } // score hash self-check (new or legacy)
        }
        if (g_upload_capture_budget > 0 && dp) {
            g_upload_capture_budget--;
            spoof_log_capture(score, dp, ok ? 1 : 0);
        }
        if (ok) {
            log_line("upload gate: ACCEPTED score=%d (orig canshow=1, invariants + hash verified)", score);
        }
        if (!ok) {
            log_line("upload gate: REJECTED invalid submission (score=%d reason=%d orig_canshow=%d msg='%s') -> auto re-engaging upload kill-switch",
                     score, why, (int)r, msg);
            g_trainer.block_uploads = true; // fail-closed: next render tick restores the upload kill-switch patches
            if (!g_guard_ok) InterlockedExchange(&g_block_uploads, 1); // guard failed: enforce immediately too
            return 0;
        }
    }
    return r;
}

static int __fastcall hkEnemyGetNumMaxEnemies(void* self, void* a2) {
    int orig = oGetNumMaxEnemies ? oGetNumMaxEnemies(self, a2) : 400;
    if (!g_ga || !g_guard_ok) return orig;
    int cap = g_trainer.max_enemies;
    if (cap <= 0) return orig; // 0 = natural cap controlled by the game
    if (cap > 1000) cap = 1000;
    return cap;
}

// ---- free chests (0 gold) ---------------------------------------------------
// GetChestPrice is shared with pot money / microwave / greed rewards, so it is only
// zeroed while g_free_price_ctx is set (chest price UI + chest prompt), and the gold
// deduction in InteractableChest::OnChestWindowClose (ChangeGold return address check)
// is neutralised separately.
static bool free_prices_on() {
    return g_guard_ok && (g_trainer.free_chests || g_trainer.free_interactions);
}

static int __fastcall hkGetChestPrice(void* mi) {
    if (free_prices_on() && InterlockedCompareExchange(&g_free_price_ctx, 0, 0) != 0) return 0;
    return oGetChestPrice ? oGetChestPrice(mi) : 0;
}

static int __fastcall hkChestGetPrice(void* self, void* method) {
    if (free_prices_on()) {
        InterlockedExchange(&g_free_price_ctx, 1);
        int r = oChestGetPrice ? oChestGetPrice(self, method) : 0;
        InterlockedExchange(&g_free_price_ctx, 0);
        return 0;
    }
    return oChestGetPrice ? oChestGetPrice(self, method) : 0;
}

static bool __fastcall hkChestCanAfford(void* self, void* method) {
    if (free_prices_on()) {
        InterlockedExchange(&g_free_price_ctx, 1);
        bool r = oChestCanAfford ? oChestCanAfford(self, method) : true;
        InterlockedExchange(&g_free_price_ctx, 0);
        return true;
    }
    return oChestCanAfford ? oChestCanAfford(self, method) : false;
}

static void* __fastcall hkChestGetInteractString(void* self, void* method) {
    if (free_prices_on()) {
        InterlockedExchange(&g_free_price_ctx, 1);
        void* r = oChestGetInteractString ? oChestGetInteractString(self, method) : nullptr;
        InterlockedExchange(&g_free_price_ctx, 0);
        return r;
    }
    return oChestGetInteractString ? oChestGetInteractString(self, method) : nullptr;
}

static void __fastcall hkChangeGold(void* self, int delta, unsigned char a3) {
    if (g_guard_ok && delta < 0 && g_ga) {
        uintptr_t ret = (uintptr_t)__builtin_return_address(0) - g_ga;
        if (ret == Off::TRADER_BUY_RET_RVA) {
            // Trader / paid shop buys (UpgradeButton::SelectUpgrade): keep charging gold.
        } else if (ret == Off::CHEST_GOLD_DEDUCT_RET_RVA) {
            if (g_trainer.free_chests || g_trainer.free_interactions) delta = 0;
        } else if (g_trainer.free_interactions) {
            // All other gold costs: boss summon/altars, microwave cooking, shrines, level-up
            // banish/refresh/skip, chest windows, etc.
            delta = 0;
        }
    }
    if (oChangeGold) oChangeGold(self, delta, a3);
}

// Free interactions for microwaves: let the gold affordability check see price 0 and report
// price 0 in prompts/menus (cooking cost deduction is neutralised in hkChangeGold).
static bool __fastcall hkMicrowaveInteract(void* self, void* method) {
    if (g_guard_ok && g_trainer.free_interactions) {
        InterlockedExchange(&g_free_price_ctx, 1);
        bool r = oMicrowaveInteract ? oMicrowaveInteract(self, method) : false;
        InterlockedExchange(&g_free_price_ctx, 0);
        return r;
    }
    return oMicrowaveInteract ? oMicrowaveInteract(self, method) : false;
}

static float __fastcall hkMicrowaveGetPrice(void* a0, void* a1) {
    if (g_guard_ok && g_trainer.free_interactions) {
        InterlockedExchange(&g_free_price_ctx, 1);
        float r = oMicrowaveGetPrice ? oMicrowaveGetPrice(a0, a1) : 0.0f;
        InterlockedExchange(&g_free_price_ctx, 0);
        (void)r;
        return 0.0f;
    }
    return oMicrowaveGetPrice ? oMicrowaveGetPrice(a0, a1) : 0.0f;
}

static void* __fastcall hkMicrowaveGetInteractString(void* self, void* method) {
    if (g_guard_ok && g_trainer.free_interactions) {
        InterlockedExchange(&g_free_price_ctx, 1);
        void* r = oMicrowaveGetInteractString ? oMicrowaveGetInteractString(self, method) : nullptr;
        InterlockedExchange(&g_free_price_ctx, 0);
        return r;
    }
    return oMicrowaveGetInteractString ? oMicrowaveGetInteractString(self, method) : nullptr;
}

// ---------------------------------------------------------------------------
// Item description tooltips: better descriptions (megabonkinfo.org data) in pause-menu item
// tooltips + same game info box when hovering items in the microwave shop.
// ---------------------------------------------------------------------------
static bool cs_string_read(uintptr_t str, char* out, size_t cap) {
    if (!out || cap < 2) return false;
    out[0] = 0;
    if (!str || !readable(str + 0x10, 8)) return false;
    int len = rd<int>(str + 0x10);
    if (len <= 0 || len > 16384) return false;
    size_t bytes = (size_t)len * 2;
    if (!readable(str + 0x14, bytes)) return false;
    size_t o = 0;
    for (int i = 0; i < len && o + 1 < cap; i++) {
        uint16_t ch = rd<uint16_t>(str + 0x14 + (uintptr_t)i * 2);
        out[o++] = (ch >= 32 && ch < 127) ? (char)ch : (ch == '\n' ? '\n' : ' ');
    }
    out[o] = 0;
    return o > 0;
}

static void* cs_string_new_utf8(const char* s) {
    if (!s || !*s || !g_il2cpp_string_new) return nullptr;
    return g_il2cpp_string_new(s);
}

static uintptr_t get_tooltip_instance() {
    static uintptr_t tip_klass = 0;
    static void* inst_field = nullptr;
    if (!g_il2cpp_class_from_name || !g_il2cpp_class_get_field_from_name || !g_il2cpp_field_static_get_value) return 0;
    if (!tip_klass) tip_klass = il2cpp_class("", "ToolTip");
    if (!tip_klass) return 0;
    if (!inst_field) inst_field = g_il2cpp_class_get_field_from_name((void*)tip_klass, "Instance");
    if (!inst_field) return 0;
    uintptr_t inst = 0;
    g_il2cpp_field_static_get_value(inst_field, &inst);
    return inst;
}

static int item_by_class_name(const char* cls) {
    if (!cls || !cls[0]) return -1;
    for (int i = 0; i < kMbItemCount; i++) {
        if (kMbItems[i].cls[0] && strcmp(kMbItems[i].cls, cls) == 0) return i;
    }
    return -1;
}

static int item_by_tooltip_text(const char* text) {
    if (!text || !text[0]) return -1;
    int best = -1;
    size_t best_len = 0;
    for (int i = 0; i < kMbItemCount; i++) {
        const char* nm = kMbItems[i].name;
        if (!nm || !nm[0] || !kMbItems[i].desc[0]) continue;
        size_t nl = strlen(nm);
        if (nl < 3 || nl > 64) continue;
        const char* p = strstr(text, nm);
        if (!p) continue;
        // only accept name at a line/word boundary (avoid "Key" inside other words)
        if (p != text && p[-1] != '\n' && p[-1] != ' ') continue;
        char after = p[nl];
        if (after && ((after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z'))) continue;
        if (nl > best_len) { best_len = nl; best = i; }
    }
    return best;
}

static void append_wrapped_text(std::string& out, const char* text, size_t width) {
    if (!text) return;
    const char* p = text;
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t seglen = nl ? (size_t)(nl - p) : strlen(p);
        if (seglen == 0) {
            out += '\n';
        } else {
            size_t pos = 0;
            while (pos < seglen) {
                size_t remain = seglen - pos;
                size_t cut = remain <= width ? remain : width;
                if (remain > width) {
                    size_t sp = cut;
                    while (sp > 0 && p[pos + sp] != ' ') sp--;
                    if (sp > 0) cut = sp;
                }
                out.append(p + pos, cut);
                pos += cut;
                while (pos < seglen && p[pos] == ' ') pos++;
                if (pos < seglen) out += '\n';
            }
        }
        if (!nl) break;
        out += '\n';
        p = nl + 1;
    }
}

static const char* item_rarity_color(const char* rarity) {
    if (!rarity) return "#FFFFFF";
    if (strstr(rarity, "Legendary")) return "#FFB020";
    if (strstr(rarity, "Epic")) return "#C77DFF";
    if (strstr(rarity, "Rare")) return "#58B2FF";
    if (strstr(rarity, "Common")) return "#D8DEE9";
    return "#FFFFFF";
}

// Computed item-effect preview for human tooltips: current -> next stack, positives in green,
// negatives/drawbacks in red, estimated DPS change when the effect maps to an offensive stat.
static uintptr_t get_player_inventory_ptr() {
    if (!g_ga) return 0;
    uintptr_t mpk = rd<uintptr_t>(g_ga + Off::MYPLAYER_SLOT_RVA);
    char nm[64];
    if (!mpk || !klass_name(mpk, nm, sizeof(nm)) || strcmp(nm, "MyPlayer") != 0) return 0;
    uintptr_t st = rd<uintptr_t>(mpk + Off::KLASS_STATIC_FIELDS);
    uintptr_t mp = st ? rd<uintptr_t>(st + 0x8) : 0;
    return mp ? rd<uintptr_t>(mp + Off::MYPLAYER_INVENTORY_OFF) : 0;
}

static int item_stacks_for_tooltip(int eItem) {
    uintptr_t inv = get_player_inventory_ptr();
    if (!inv) return 0;
    uintptr_t ii = rd<uintptr_t>(inv + Off::PLAYER_INV_ITEM_INV_OFF);
    if (!ii || !readable(ii + 0x10, 8)) return 0;
    char nm[64];
    uintptr_t k = rd<uintptr_t>(ii);
    if (!k || !klass_name(k, nm, sizeof(nm)) || strcmp(nm, "ItemInventory") != 0) return 0;
    typedef int (__fastcall* GetAmountFn)(void*, int, void*);
    int n = ((GetAmountFn)(g_ga + Off::ITEM_INV_GETAMOUNT_RVA))((void*)ii, eItem, nullptr);
    if (n < 0) n = 0;
    if (n > 999) n = 999;
    return n;
}

static float get_player_stat_eff(int statId) {
    uintptr_t inv = get_player_inventory_ptr();
    if (!inv) return -1.0f;
    uintptr_t stats = rd<uintptr_t>(inv + Off::PLAYER_INV_STATS_OFF);
    if (!stats || !readable(stats + 0x10, 8)) return -1.0f;
    char nm[64];
    uintptr_t k = rd<uintptr_t>(stats);
    if (!k || !klass_name(k, nm, sizeof(nm)) || strcmp(nm, "PlayerStatsNew") != 0) return -1.0f;
    return hkStatsNewGetStat((void*)stats, statId, nullptr);
}

enum { TEFF_ADD = 0, TEFF_MUL = 1, TEFF_HYP = 2 };
struct ToolEffDef {
    int eItem;
    int statId;       // EStat id for stat-based notes/DPS; -1 = effect known only from item text
    const char* label;
    int mode;         // ADD / MUL / HYP
    float per;        // ADD delta per stack; MUL factor per stack
    float maxv;       // HYP asymptote
    float k;          // HYP k in maxv*n/(n+k)
    bool pct;         // display as percent
    bool harmful;     // negative / drawback -> red
};

static const ToolEffDef kToolEffs[] = {
    {0,  -1, "Free Chest Chance", TEFF_HYP, 0, 1.0f, 10.0f, true, false},
    {1,  12, "Damage", TEFF_ADD, 0.20f, 0, 0, true, false},
    {1,  0,  "Max HP", TEFF_ADD, 0.05f, 0, 0, true, true},
    {2,  -1, "Armor", TEFF_HYP, 0, 1.0f, 7.5f, true, false},
    {4,  -1, "Evasion", TEFF_HYP, 0, 1.0f, 6.6666667f, true, false},
    {5,  25, "Move Speed", TEFF_ADD, 0.05f, 0, 0, true, false},
    {6,  12, "Damage", TEFF_ADD, 0.10f, 0, 0, true, false},
    {7,  15, "Attack Speed", TEFF_ADD, 0.08f, 0, 0, true, false},
    {9,  18, "Crit Chance", TEFF_ADD, 0.10f, 0, 0, true, false},
    {12, 18, "Crit Chance", TEFF_ADD, 0.15f, 0, 0, true, false},
    {12, -1, "Megacrit Chance", TEFF_ADD, 0.14f, 0, 0, true, false},
    {13, -1, "Poison Chance", TEFF_ADD, 0.40f, 0, 0, true, false},
    {16, 47, "Overheal", TEFF_ADD, 0.75f, 0, 0, true, false},
    {16, 17, "Lifesteal", TEFF_ADD, 0.20f, 0, 0, true, false},
    {23, 31, "Gold Gain", TEFF_ADD, 0.15f, 0, 0, true, false},
    {25, -1, "Cheat-death Uses", TEFF_ADD, 1.0f, 0, 0, false, false},
    {26, -1, "Extra Proc Rolls", TEFF_ADD, 1.0f, 0, 0, false, false},
    {27, 46, "Extra Jumps", TEFF_ADD, 1.0f, 0, 0, false, false},
    {27, 26, "Jump Height", TEFF_ADD, 0.15f, 0, 0, false, false},
    {28, -1, "Ghosts Summoned", TEFF_ADD, 6.0f, 0, 0, false, false},
    {29, -1, "Missile Proc Chance", TEFF_HYP, 0, 0.6f, 2.0f, true, false},
    {30, 25, "Move Speed", TEFF_ADD, 0.15f, 0, 0, true, false},
    {32, -1, "Extra XP Shard Chance", TEFF_ADD, 0.12f, 0, 0, true, false},
    {34, 16, "Projectile Count", TEFF_ADD, 1.0f, 0, 0, false, false},
    {35, 30, "Luck", TEFF_ADD, 0.10f, 0, 0, true, false},
    {36, 1,  "HP Regen (standing still)", TEFF_ADD, 1100.0f, 0, 0, false, false},
    {38, 38, "Difficulty", TEFF_ADD, 0.07f, 0, 0, true, true},
    {40, -1, "Damage (airborne)", TEFF_ADD, 0.50f, 0, 0, true, false},
    {41, -1, "Extra Weapon Upgrade Stat", TEFF_ADD, 1.0f, 0, 0, false, false},
    {42, 0,  "Max HP", TEFF_ADD, 25.0f, 0, 0, false, false},
    {43, -1, "Max Cursed Enemies", TEFF_ADD, 2.0f, 0, 0, false, false},
    {44, -1, "Orbs per Burst", TEFF_ADD, 2.0f, 0, 0, false, false},
    {45, -1, "Shock Targets", TEFF_ADD, 4.0f, 0, 0, false, false},
    {48, -1, "Reflected Damage", TEFF_ADD, 0.25f, 0, 0, true, false},
    {49, -1, "Damage per Execute", TEFF_ADD, 0.01f, 0, 0, true, false},
    {54, 0,  "Max HP", TEFF_ADD, 100.0f, 0, 0, false, false},
    {54, 1,  "HP Regen", TEFF_ADD, 50.0f, 0, 0, false, false},
    {54, 47, "Overheal", TEFF_ADD, 0.25f, 0, 0, true, false},
    {55, -1, "Damage (nearby)", TEFF_ADD, 0.25f, 0, 0, true, false},
    {55, -1, "Nearby Radius", TEFF_ADD, 2.0f, 0, 0, false, false},
    {56, -1, "Max Damage Bonus", TEFF_ADD, 1.00f, 0, 0, true, false},
    {56, -1, "Time to Max", TEFF_ADD, 25.0f, 0, 0, false, false},
    {57, -1, "Self-damage Proc", TEFF_ADD, 0.25f, 0, 0, true, true},
    {58, -1, "Borgar Spawn Chance", TEFF_ADD, 0.02f, 0, 0, true, false},
    {59, 1,  "HP Regen", TEFF_ADD, 45.0f, 0, 0, false, false},
    {61, -1, "Bloodmark Chance", TEFF_ADD, 0.35f, 0, 0, true, false},
    {62, -1, "Bloodmark Chance on Hit", TEFF_ADD, 0.50f, 0, 0, true, false},
    {63, -1, "Damage after Chest", TEFF_ADD, 0.025f, 0, 0, true, false},
    {64, -1, "Luck after Chest", TEFF_ADD, 0.02f, 0, 0, true, false},
    {64, -1, "Chest Price", TEFF_ADD, 0.10f, 0, 0, true, true},
    {65, -1, "Damage vs Elites/Bosses", TEFF_ADD, 0.15f, 0, 0, true, false},
    {66, 0,  "Max HP", TEFF_ADD, 50.0f, 0, 0, false, false},
    {66, -1, "HP Regen", TEFF_MUL, 0.5f, 0, 0, true, true},
    {67, -1, "Damage vs >90% HP", TEFF_ADD, 0.20f, 0, 0, true, false},
    {70, -1, "Freeze Chance", TEFF_HYP, 0, 1.0f, 10.0f, true, false},
    {71, 32, "XP Gain", TEFF_ADD, 0.08f, 0, 0, true, false},
    {75, 38, "Difficulty", TEFF_ADD, 0.10f, 0, 0, true, true},
    {75, 0,  "Max HP", TEFF_MUL, 0.8f, 0, 0, true, true},
    {77, -1, "Shrine Reward Bonus", TEFF_ADD, 0.075f, 0, 0, true, false},
    {78, -1, "Extra Future Charge Shrines", TEFF_ADD, 2.0f, 0, 0, false, false},
    {82, 39, "Elite Spawn Increase", TEFF_ADD, 0.15f, 0, 0, true, false},
    {83, -1, "Poison Stacks on Hit", TEFF_ADD, 4.0f, 0, 0, false, false},
    {83, -1, "Poison Burst Chance", TEFF_ADD, 0.05f, 0, 0, true, false},
    {86, -1, "Extra Future Pots", TEFF_ADD, 8.0f, 0, 0, false, false},
    {86, -1, "Pot Reward", TEFF_ADD, 0.18f, 0, 0, true, false},
};

static std::string tool_fmt_num(float v, bool pct) {
    char b[48];
    if (pct) {
        float p = v * 100.0f;
        if (fabsf(p - roundf(p)) < 0.05f) snprintf(b, sizeof(b), "%.0f%%", p);
        else snprintf(b, sizeof(b), "%.1f%%", p);
    } else {
        if (fabsf(v - roundf(v)) < 0.05f) snprintf(b, sizeof(b), "%.0f", v);
        else snprintf(b, sizeof(b), "%.2f", v);
    }
    return std::string(b);
}

static float tool_hyp_val(const ToolEffDef& d, int n) {
    if (n <= 0) return 0.0f;
    float nn = (float)n;
    return d.maxv * nn / (nn + d.k);
}

static bool tool_stat_is_defensive(int id) {
    return id == 0 || id == 1 || id == 2 || id == 3 || id == 4 || id == 5 || id == 17 || id == 47 || id == 48;
}
static bool tool_stat_is_movement(int id) {
    return id == 25 || id == 26 || id == 27 || id == 28 || id == 46;
}

static float tool_estimate_dps_pct(int statId, float deltaEff) {
    if (statId != 12 && statId != 15 && statId != 16 && statId != 18) return 0.0f;
    float s0 = get_player_stat_eff(statId);
    if (s0 < 0.0f) return 0.0f;
    if (statId == 12 || statId == 15) {
        if (s0 < 0.05f) s0 = 1.0f;
        return (deltaEff / s0) * 100.0f;
    }
    if (statId == 18) {
        float cc = s0;
        float cd = get_player_stat_eff(19);
        if (cd < 1.05f) cd = 2.0f;
        float before = 1.0f + cc * (cd - 1.0f);
        float after = 1.0f + (cc + deltaEff) * (cd - 1.0f);
        if (before <= 0.01f) return 0.0f;
        return (after / before - 1.0f) * 100.0f;
    }
    // projectile count
    if (s0 < 1.0f) s0 = 1.0f;
    return (deltaEff / s0) * 100.0f;
}

static std::string build_item_calc_top(int eItem, int stacks) {
    std::string out;
    char buf[512];
    bool any = false;
    float dpsPct = 0.0f;
    bool dpsValid = false;

    // Custom multi-stat item formulas that are not simple one-row effects.
    if (eItem == 21) { // Beefy Ring
        float hp = get_player_stat_eff(0);
        if (hp < 1.0f) hp = 100.0f;
        float curHp = 10.0f * (float)stacks;
        float nxtHp = 10.0f * (float)(stacks + 1);
        float curBonus = 0.20f * hp * (float)stacks;
        float nxtBonus = 0.20f * (hp + 10.0f) * (float)(stacks + 1);
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Max HP: +%s now -> +%s next</color>\n",
                 tool_fmt_num(curHp, false).c_str(), tool_fmt_num(nxtHp, false).c_str());
        out += buf;
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Damage Bonus: +%.1f%% now -> +%.1f%% next (+%.1f%%; +0.2%% per Max HP per copy)</color>\n",
                 curBonus, nxtBonus, nxtBonus - curBonus);
        out += buf;
        if (g_trainer.god_mode)
            out += "<color=#9AA6B2>Note: Max HP still feeds this damage bonus in God Mode.</color>\n";
        any = true;
    } else if (eItem == 33) { // Sucky Magnet
        int n0 = stacks > 0 ? stacks : 1;
        int n1 = (stacks + 1) > 0 ? stacks + 1 : 1;
        float curInt = 15.0f / (float)n0;
        float nxtInt = 15.0f / (float)n1;
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Pull Interval: %.1fs now -> %.1fs next</color>\n", curInt, nxtInt);
        out += buf;
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Pull Range: +%.0f now -> +%.0f next</color>\n", 50.0f * stacks, 50.0f * (stacks + 1));
        out += buf;
        any = true;
    } else if (eItem == 37) { // Turbo Skates (Rollerblades)
        float cur = 0.4f * (float)stacks * (float)stacks;
        float nxt = 0.4f * (float)(stacks + 1) * (float)(stacks + 1);
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Max Attack Speed Bonus: +%s now -> +%s next (+%s)</color>\n",
                 tool_fmt_num(cur, true).c_str(), tool_fmt_num(nxt, true).c_str(), tool_fmt_num(nxt - cur, true).c_str());
        out += buf;
        if (g_trainer.speed > 1.05f)
            out += "<color=#9AA6B2>Note: still powers attack speed when moving even with speed cheat.</color>\n";
        any = true;
    } else if (eItem == 77) { // Wrench charge time
        float cur = 5.0f * (1.0f - 0.04f * (float)stacks);
        float nxt = 5.0f * (1.0f - 0.04f * (float)(stacks + 1));
        if (cur < 0.2f) cur = 0.2f;
        if (nxt < 0.2f) nxt = 0.2f;
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Shrine Charge Time: %.2fs now -> %.2fs next (min 0.2s)</color>\n", cur, nxt);
        out += buf;
    } else if (eItem == 85) { // Bob's Light
        float curCd = 45.0f - 3.0f * (float)stacks;
        float nxtCd = 45.0f - 3.0f * (float)(stacks + 1);
        if (curCd < 5.0f) curCd = 5.0f;
        if (nxtCd < 5.0f) nxtCd = 5.0f;
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Explosion Cooldown: %.0fs now -> %.0fs next (min 5s)</color>\n", curCd, nxtCd);
        out += buf;
        snprintf(buf, sizeof(buf), "<color=#7DFF9B>+ Radius Bonus: +%.0f now -> +%.0f next (+10, cap +250)</color>\n",
                 10.0f * stacks, 10.0f * (stacks + 1));
        out += buf;
        any = true;
    }

    for (const ToolEffDef& d : kToolEffs) {
        if (d.eItem != eItem) continue;
        float cur = 0.0f, nxt = 0.0f, delta = 0.0f;
        if (d.mode == TEFF_HYP) {
            cur = tool_hyp_val(d, stacks);
            nxt = tool_hyp_val(d, stacks + 1);
            delta = nxt - cur;
        } else if (d.mode == TEFF_MUL) {
            cur = powf(d.per, (float)stacks);
            nxt = powf(d.per, (float)(stacks + 1));
            delta = d.per - 1.0f;
        } else {
            cur = d.per * (float)stacks;
            nxt = d.per * (float)(stacks + 1);
            delta = d.per;
        }
        const char* col = d.harmful ? "#FF6B6B" : "#7DFF9B";
        if (d.mode == TEFF_MUL) {
            snprintf(buf, sizeof(buf), "<color=%s>%s %s: x%.2f now -> x%.2f next (%.0f%%)</color>\n",
                     col, d.harmful ? "-" : "+", d.label, cur, nxt, delta * 100.0f);
        } else if (stacks <= 0) {
            snprintf(buf, sizeof(buf), "<color=%s>%s %s: next pick +%s</color>\n",
                     col, d.harmful ? "-" : "+", d.label, tool_fmt_num(d.harmful ? -fabsf(nxt) : nxt, d.pct).c_str());
        } else {
            snprintf(buf, sizeof(buf), "<color=%s>%s %s: %s%s now -> %s%s next (%s%s)</color>\n",
                     col, d.harmful ? "-" : "+", d.label,
                     d.harmful ? "-" : "+", tool_fmt_num(fabsf(cur), d.pct).c_str(),
                     d.harmful ? "-" : "+", tool_fmt_num(fabsf(nxt), d.pct).c_str(),
                     (d.pct && d.mode == TEFF_HYP) ? "+" : (d.harmful ? "-" : "+"),
                     tool_fmt_num(fabsf(delta), d.pct).c_str());
        }
        out += buf;
        any = true;
        if (d.statId >= 0) {
            if (!d.harmful) {
                float dp = tool_estimate_dps_pct(d.statId, delta);
                if (fabsf(dp) >= 0.05f) { dpsPct += dp; dpsValid = true; }
                if (g_trainer.god_mode && tool_stat_is_defensive(d.statId))
                    out += "<color=#9AA6B2>  low value: God Mode ON</color>\n";
                if ((g_trainer.speed > 1.05f || g_trainer.stat_movespd_pct > 0.5f) && tool_stat_is_movement(d.statId))
                    out += "<color=#9AA6B2>  low value: speed cheat ON</color>\n";
            } else if (g_trainer.god_mode && tool_stat_is_defensive(d.statId)) {
                out += "<color=#9AA6B2>  drawback irrelevant: God Mode ON</color>\n";
            }
        }
    }

    if (!any) return std::string();
    if (dpsValid) {
        snprintf(buf, sizeof(buf), "<color=#FFE066>DPS next pick: %+.1f%% (estimated from current stats)</color>\n", dpsPct);
        out += buf;
    }
    return out;
}

static std::string build_item_tooltip(int eItem, bool better) {
    if (eItem < 0 || eItem >= kMbItemCount) return std::string();
    const MbItemInfo& it = kMbItems[eItem];
    if (!it.name || !it.name[0] || !it.desc || !it.desc[0]) return std::string();
    int stacks = item_stacks_for_tooltip(eItem);
    std::string top = build_item_calc_top(eItem, stacks);
    std::string out;
    out += "<b>";
    out += it.name;
    out += "</b>";
    if (it.rarity && it.rarity[0]) {
        out += "  <color=";
        out += item_rarity_color(it.rarity);
        out += ">";
        out += it.rarity;
        out += "</color>";
    }
    if (top.empty()) {
        out += "\n\n";
    } else {
        char sb[64];
        snprintf(sb, sizeof(sb), "\n<color=#A8B6C8>Stacks: %d -> %d</color>\n", stacks, stacks + 1);
        out += sb;
        out += top;
        out += "\n<color=#9FE3FF>Wiki</color>\n";
    }
    append_wrapped_text(out, it.desc, 54);
    if (better && it.scaling && it.scaling[0] && top.empty()) {
        out += "\n<color=#8FA3B8>Scaling: ";
        append_wrapped_text(out, it.scaling, 54);
        out += "</color>";
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

// ---- custom ImGui item tooltip (readable, colored, follows mouse) --------
static volatile LONG g_ui_tip_item = -1;
static volatile LONG g_ui_tip_kind = 0; // 1 = microwave button, 2 = pause-menu ToolTipObject
static uintptr_t g_ui_tip_mw_btn = 0;
static uintptr_t g_ui_tip_pause_tt = 0;
static char g_ui_tip_text[4096] = {};
static int  g_ui_tip_text_len = 0;

static void ui_item_tip_show(int eItem, int kind, uintptr_t mw_btn, uintptr_t pause_tt) {
    if (eItem < 0 || eItem >= kMbItemCount) { InterlockedExchange(&g_ui_tip_item, -1); return; }
    std::string t = build_item_tooltip(eItem, g_trainer.better_item_desc);
    if (t.empty()) { InterlockedExchange(&g_ui_tip_item, -1); return; }
    int len = (int)t.size();
    if (len > (int)sizeof(g_ui_tip_text) - 1) len = (int)sizeof(g_ui_tip_text) - 1;
    memcpy(g_ui_tip_text, t.data(), (size_t)len);
    g_ui_tip_text[len] = 0;
    g_ui_tip_text_len = len;
    g_ui_tip_mw_btn = mw_btn;
    g_ui_tip_pause_tt = pause_tt;
    InterlockedExchange(&g_ui_tip_kind, kind);
    InterlockedExchange(&g_ui_tip_item, eItem);
}

static void ui_item_tip_clear(int kind) {
    if (kind != 0 && (int)InterlockedCompareExchange(&g_ui_tip_kind, 0, 0) != kind) return;
    InterlockedExchange(&g_ui_tip_item, -1);
    InterlockedExchange(&g_ui_tip_kind, 0);
    g_ui_tip_mw_btn = 0;
    g_ui_tip_pause_tt = 0;
}

static int ui_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool ui_parse_hex_color(const char* p, ImVec4& out) {
    if (!p || p[0] != '#') return false;
    int d[6];
    for (int i = 0; i < 6; i++) { d[i] = ui_hex_digit(p[1 + i]); if (d[i] < 0) return false; }
    out = ImVec4(((d[0] * 16 + d[1]) / 255.0f), ((d[2] * 16 + d[3]) / 255.0f),
                 ((d[4] * 16 + d[5]) / 255.0f), 1.0f);
    return true;
}

// Strip TMP markup from one line, picking up an explicit <color=#RRGGBB> if present.
static void ui_strip_tmp_line(const char* line, std::string& out, ImVec4& col, bool& hasCol) {
    out.clear();
    hasCol = false;
    for (const char* p = line; *p; ) {
        if (*p == '<') {
            const char* gt = strchr(p, '>');
            if (!gt) break;
            std::string tag(p, (size_t)(gt - p + 1));
            for (char& ch : tag) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
            if (tag.find("<color=#") == 0) {
                ImVec4 c;
                if (ui_parse_hex_color(tag.c_str() + 7, c)) { col = c; hasCol = true; }
            }
            p = gt + 1;
        } else {
            out += *p++;
        }
    }
}

static void draw_ui_item_tooltip() {
    if (g_show_menu) return;
    int item = (int)InterlockedCompareExchange(&g_ui_tip_item, 0, 0);
    int kind = (int)InterlockedCompareExchange(&g_ui_tip_kind, 0, 0);
    if (item < 0 || item >= kMbItemCount || kind == 0) return;
    if (kind == 1) {
        uintptr_t btn = g_ui_tip_mw_btn;
        if (!btn || !readable(btn + 0x20, 1) || rd<uint8_t>(btn + 0x20) == 0) { ui_item_tip_clear(1); return; }
    } else if (kind == 2) {
        uintptr_t tt = g_ui_tip_pause_tt;
        if (tt && readable(tt + 0x30, 2) && rd<uint8_t>(tt + 0x30) == 0 && rd<uint8_t>(tt + 0x31) == 0) {
            ui_item_tip_clear(2); return;
        }
    }
    int len = g_ui_tip_text_len;
    if (len <= 0 || len >= (int)sizeof(g_ui_tip_text)) return;
    char text[4096];
    memcpy(text, g_ui_tip_text, (size_t)len);
    text[len] = 0;

    ImGuiIO& io = ImGui::GetIO();
    if (io.MousePos.x < -1000.0f || io.MousePos.y < -1000.0f) return;
    float maxW = 460.0f;
    ImVec2 pos(io.MousePos.x + 22.0f, io.MousePos.y + 20.0f);
    if (pos.x + maxW > io.DisplaySize.x - 8.0f) pos.x = io.MousePos.x - maxW - 12.0f;
    if (pos.x < 8.0f) pos.x = 8.0f;
    if (pos.y + 240.0f > io.DisplaySize.y - 8.0f) pos.y = io.DisplaySize.y - 250.0f;
    if (pos.y < 8.0f) pos.y = 8.0f;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 11));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 7.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 4));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.045f, 0.055f, 0.075f, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.55f, 0.64f, 0.72f, 0.95f));
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(280.0f, 0.0f), ImVec2(maxW, 560.0f));
    ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoScrollbar;
    ImGui::Begin("##item_tooltip_ui", nullptr, fl);
    ImGui::SetWindowFontScale(1.18f);
    const char* p = text;
    bool firstLine = true;
    while (*p && p < text + len) {
        const char* nl = strchr(p, '\n');
        std::string line = nl ? std::string(p, (size_t)(nl - p)) : std::string(p);
        ImVec4 col(0.92f, 0.94f, 0.97f, 1.0f);
        bool hasCol = false;
        std::string plain;
        ui_strip_tmp_line(line.c_str(), plain, col, hasCol);
        // trim trailing CR/spaces
        while (!plain.empty() && (plain.back() == '\r' || plain.back() == ' ')) plain.pop_back();
        if (plain.empty()) {
            ImGui::Dummy(ImVec2(0.0f, 3.0f));
        } else if (firstLine) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.84f, 0.38f, 1.0f));
            ImGui::SetWindowFontScale(1.28f);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0f);
            ImGui::TextWrapped("%s", plain.c_str());
            ImGui::PopTextWrapPos();
            ImGui::SetWindowFontScale(1.18f);
            ImGui::PopStyleColor();
            firstLine = false;
        } else {
            if (hasCol) {
                // use parsed color
            } else if (plain[0] == '+') {
                col = ImVec4(0.49f, 1.0f, 0.61f, 1.0f);
            } else if (plain[0] == '-') {
                col = ImVec4(1.0f, 0.42f, 0.42f, 1.0f);
            } else if (plain.rfind("Wiki", 0) == 0) {
                col = ImVec4(0.62f, 0.89f, 1.0f, 1.0f);
            } else if (plain.rfind("DPS", 0) == 0) {
                col = ImVec4(1.0f, 0.88f, 0.40f, 1.0f);
            } else if (plain.rfind("Stacks", 0) == 0 || plain.rfind("low value", 0) != std::string::npos ||
                       plain.rfind("drawback", 0) != std::string::npos || plain.rfind("Note:", 0) == 0) {
                col = ImVec4(0.68f, 0.73f, 0.80f, 1.0f);
            }
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0f);
            ImGui::TextWrapped("%s", plain.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        if (!nl) break;
        p = nl + 1;
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(4);
}

struct ItemTipEntry {
    uintptr_t tt_obj;
    int eItem;
    uintptr_t vanilla_str;
    uint64_t stamp;
};
static ItemTipEntry g_item_tips[64] = {};
static int g_item_tip_next = 0;
static uint64_t g_item_tip_seq = 0;

static void item_tip_map_set(uintptr_t tt_obj, int eItem, uintptr_t vanilla_str) {
    if (!tt_obj || eItem < 0 || eItem >= kMbItemCount) return;
    ItemTipEntry* slot = nullptr;
    for (int i = 0; i < 64; i++) {
        if (g_item_tips[i].tt_obj == tt_obj) { slot = &g_item_tips[i]; break; }
    }
    if (!slot) {
        for (int i = 0; i < 64; i++) {
            if (!g_item_tips[i].tt_obj) { slot = &g_item_tips[i]; break; }
        }
    }
    if (!slot) slot = &g_item_tips[g_item_tip_next++ & 63];
    memset(slot, 0, sizeof(*slot));
    slot->tt_obj = tt_obj;
    slot->eItem = eItem;
    slot->vanilla_str = vanilla_str;
    slot->stamp = ++g_item_tip_seq;
    // No GCHandle needed: ToolTipObject holds the string in its own field; we only compare
    // the pointer at SetTip time and never overwrite the ToolTipObject.
}

static int item_tip_lookup_by_text(uintptr_t text, uintptr_t* out_tt = nullptr) {
    if (!text) return -1;
    for (int i = 0; i < 64; i++) {
        if (g_item_tips[i].tt_obj && g_item_tips[i].vanilla_str == text) {
            if (out_tt) *out_tt = g_item_tips[i].tt_obj;
            return g_item_tips[i].eItem;
        }
    }
    return -1;
}

static uintptr_t g_mw_button_klass = 0;
static uintptr_t g_mw_hovered_btn = 0;
static int g_item_tip_log_budget = 20;
static LPVOID g_tooltip_hidetip_target = nullptr;
static void (__fastcall* oToolTipHideTip)(void*, void*) = nullptr;

static void microwave_hide_tooltip() {
    g_mw_hovered_btn = 0;
    ui_item_tip_clear(1);
}

static void __fastcall hkToolTipHideTip(void* self, void* method) {
    if (oToolTipHideTip) oToolTipHideTip(self, method);
    if ((int)InterlockedCompareExchange(&g_ui_tip_kind, 0, 0) == 2) ui_item_tip_clear(2);
}

static void __fastcall hkToolTipSetTip(void* self, void* text, void* method) {
    if (text && g_trainer.better_item_desc) {
        uintptr_t tt = 0;
        int eItem = item_tip_lookup_by_text((uintptr_t)text, &tt);
        if (eItem < 0) {
            // Overlay attached mid-run: pause-menu slots populated before the hooks existed.
            char tbuf[1536];
            if (cs_string_read((uintptr_t)text, tbuf, sizeof(tbuf))) eItem = item_by_tooltip_text(tbuf);
        }
        if (eItem >= 0) {
            ui_item_tip_show(eItem, 2, 0, tt);
            if (g_item_tip_log_budget > 0) {
                g_item_tip_log_budget--;
                log_line("item tooltip (ui): %s (eItem=%d)", kMbItems[eItem].name, eItem);
            }
            return; // suppress the game's TMP tooltip; overlay draws the clean ImGui one
        }
    }
    if (oToolTipSetTip) oToolTipSetTip(self, text, method);
}

static void __fastcall hkInvSetItem(void* self, void* item, void* method) {
    if (oInvSetItem) oInvSetItem(self, item, method);
    if (!self || !item) return;
    uintptr_t tt = rd<uintptr_t>((uintptr_t)self + Off::INV_ITEM_PREFAB_TOOLTIP_OFF);
    if (!tt || !readable(tt + Off::TOOLTIPOBJECT_TEXT_OFF, 8)) return;
    uintptr_t vstr = rd<uintptr_t>(tt + Off::TOOLTIPOBJECT_TEXT_OFF);
    char cls[64] = {};
    uintptr_t k = rd<uintptr_t>((uintptr_t)item);
    int eItem = -1;
    if (k && klass_name(k, cls, sizeof(cls))) eItem = item_by_class_name(cls);
    if (eItem < 0) {
        char buf[1024];
        if (cs_string_read(vstr, buf, sizeof(buf))) eItem = item_by_tooltip_text(buf);
    }
    if (eItem >= 0) item_tip_map_set(tt, eItem, vstr);
}

static void __fastcall hkInvSetItemId(void* self, int eItem, void* method) {
    if (oInvSetItemId) oInvSetItemId(self, eItem, method);
    if (!self || eItem < 0 || eItem >= kMbItemCount) return;
    uintptr_t tt = rd<uintptr_t>((uintptr_t)self + Off::INV_ITEM_PREFAB_TOOLTIP_OFF);
    if (!tt || !readable(tt + Off::TOOLTIPOBJECT_TEXT_OFF, 8)) return;
    item_tip_map_set(tt, eItem, rd<uintptr_t>(tt + Off::TOOLTIPOBJECT_TEXT_OFF));
}

static void __fastcall hkMwStartHover(void* self, void* method) {
    if (oMwStartHover) oMwStartHover(self, method);
    if (!self || !g_ga) return;
    if (!g_mw_button_klass) g_mw_button_klass = il2cpp_class("", "MicrowaveItemButton");
    if (g_mw_button_klass && rd<uintptr_t>((uintptr_t)self) == g_mw_button_klass) {
        g_mw_hovered_btn = (uintptr_t)self;
        if (g_trainer.microwave_item_desc) {
            uintptr_t itemData = rd<uintptr_t>((uintptr_t)self + Off::MW_BUTTON_ITEMDATA_OFF);
            if (itemData && readable(itemData + Off::ITEMDATA_ID_OFF, 4)) {
                int eItem = rd<int>(itemData + Off::ITEMDATA_ID_OFF);
                ui_item_tip_show(eItem, 1, (uintptr_t)self, 0);
                if (g_item_tip_log_budget > 0) {
                    g_item_tip_log_budget--;
                    log_line("microwave tooltip (ui): %s (eItem=%d btn=0x%llx better=%d)",
                             (eItem >= 0 && eItem < kMbItemCount) ? kMbItems[eItem].name : "?",
                             eItem, (unsigned long long)(uintptr_t)self, g_trainer.better_item_desc ? 1 : 0);
                }
            }
        }
    }
}

static void __fastcall hkMwStopHover(void* self, void* method) {
    if (oMwStopHover) oMwStopHover(self, method);
    if (self && g_mw_hovered_btn == (uintptr_t)self) {
        if (g_item_tip_log_budget > 0) { g_item_tip_log_budget--; log_line("microwave stop hover: btn=0x%llx", (unsigned long long)(uintptr_t)self); }
        microwave_hide_tooltip();
    }
}

static void __fastcall hkMwSelectUpgrade(void* self, void* method) {
    microwave_hide_tooltip();
    if (oMwSelectUpgrade) oMwSelectUpgrade(self, method);
}

static void __fastcall hkMwCloseScreen(void* self, void* method) {
    microwave_hide_tooltip();
    if (oMwCloseScreen) oMwCloseScreen(self, method);
}

static float item_choice_score(int eItem);

static void __fastcall hkMwOnClose(void* self, void* method) {
    microwave_hide_tooltip();
    if (oMwOnClose) oMwOnClose(self, method);
}

// Auto-pick the best microwave shop offer (same curated item values as Moai choices).
static uintptr_t g_mw_auto_ui = 0, g_mw_auto_btn = 0;
static uint64_t g_mw_auto_ready_ms = 0;
static int g_mw_auto_item = -1;
static int g_mw_auto_log_budget = 20;

static void __fastcall hkMwUiOpen(void* self, void* method) {
    if (oMwUiOpen) oMwUiOpen(self, method);
    g_mw_auto_ui = 0; g_mw_auto_btn = 0; g_mw_auto_item = -1;
    if (!g_trainer.auto_microwave || !g_ga || !self) return;
    uintptr_t list = rd<uintptr_t>((uintptr_t)self + Off::MICROWAVE_UI_ITEMPREFABS_OFF);
    if (!list || !readable(list + 0x10, 16)) return;
    uintptr_t arr = rd<uintptr_t>(list + 0x10);
    int cnt = rd<int>(list + 0x18);
    if (!arr || cnt <= 0 || cnt > 8) return;
    typedef void* (__fastcall* GetGOFn)(void*, void*);
    typedef uint8_t (__fastcall* GetActiveFn)(void*, void*);
    uintptr_t bestBtn = 0; int bestItem = -1; float bestScore = -1e30f;
    for (int i = 0; i < cnt; i++) {
        uintptr_t btn = rd<uintptr_t>(arr + 0x20 + (uintptr_t)i * 8);
        if (!btn || !readable(btn + Off::MW_BUTTON_ITEMDATA_OFF, 8)) continue;
        uintptr_t go = (uintptr_t)((GetGOFn)(g_ga + Off::COMPONENT_GET_GAMEOBJECT_RVA))((void*)btn, nullptr);
        if (go) {
            uint8_t act = ((GetActiveFn)(g_ga + Off::GAMEOBJECT_GET_ACTIVE_SELF_RVA))((void*)go, nullptr);
            if (!act) continue;
        }
        uintptr_t itemData = rd<uintptr_t>(btn + Off::MW_BUTTON_ITEMDATA_OFF);
        if (!itemData || !readable(itemData + Off::ITEMDATA_ID_OFF, 4)) continue;
        int eItem = rd<int>(itemData + Off::ITEMDATA_ID_OFF);
        if (eItem < 0 || eItem >= kMbItemCount) continue;
        float score = item_choice_score(eItem);
        if (score > bestScore) { bestScore = score; bestBtn = btn; bestItem = eItem; }
    }
    if (!bestBtn) return;
    g_mw_auto_ui = (uintptr_t)self;
    g_mw_auto_btn = bestBtn;
    g_mw_auto_item = bestItem;
    g_mw_auto_ready_ms = GetTickCount64() + 350;
    if (g_mw_auto_log_budget > 0) {
        g_mw_auto_log_budget--;
        log_line("auto microwave: best %s (eItem=%d score=%.1f) of %d", kMbItems[bestItem].name, bestItem, bestScore, cnt);
    }
}

static void __fastcall hkMwUiUpdate(void* self, void* method) {
    if (oMwUiUpdate) oMwUiUpdate(self, method);
    if (!g_trainer.auto_microwave || !g_ga || !g_mw_auto_ui) return;
    if ((uintptr_t)self != g_mw_auto_ui || GetTickCount64() < g_mw_auto_ready_ms) return;
    uintptr_t btn = g_mw_auto_btn;
    int eItem = g_mw_auto_item;
    g_mw_auto_ui = 0; g_mw_auto_btn = 0; g_mw_auto_item = -1;
    if (!btn || !readable(btn + Off::MW_BUTTON_ITEMDATA_OFF, 8)) return;
    microwave_hide_tooltip();
    if (g_mw_auto_log_budget > 0) {
        g_mw_auto_log_budget--;
        log_line("auto microwave: pick %s (eItem=%d)",
                 (eItem >= 0 && eItem < kMbItemCount) ? kMbItems[eItem].name : "?", eItem);
    }
    typedef void (__fastcall* MwSelectFn)(void*, void*);
    ((MwSelectFn)(g_ga + Off::MICROWAVE_BUTTON_SELECT_RVA))((void*)btn, nullptr);
}

// ---------------------------------------------------------------------------
// Smart auto-upgrade: capture level-up upgrade cards and pick the best-value card
// ~0.7s after offers appear. Score = rarity multiplier^2 * stat-aware effect value.
// God mode makes health/defense/life-preserving upgrades near-worthless; active speed
// cheat makes movement-speed upgrades near-worthless; overridden stats lower own value.
// ---------------------------------------------------------------------------
static void* g_upg_ub_klass = nullptr;
static void* g_upg_tmp_klass = nullptr;
static int g_upg_off_name = -1, g_upg_off_desc = -1, g_upg_off_level = -1, g_upg_off_rarity_txt = -1;
static int g_upg_off_rarity = -1, g_upg_off_picker = -1, g_upg_off_isitem = -1, g_upg_off_mtext = -1;
static bool g_upg_ui_ready = false, g_upg_ui_logged = false;

static int il2cpp_field_offset(void* klass, const char* name) {
    if (!klass || !g_il2cpp_class_get_field_from_name || !g_il2cpp_field_get_offset) return -1;
    void* f = g_il2cpp_class_get_field_from_name(klass, name);
    if (!f) return -1;
    size_t off = g_il2cpp_field_get_offset(f);
    if (off == 0 || off > 0x2000) return -1;
    return (int)off;
}

static void ensure_upgrade_ui() {
    if (g_upg_ui_ready) return;
    if (!g_upg_ub_klass) g_upg_ub_klass = (void*)il2cpp_class("", "UpgradeButton");
    if (!g_upg_tmp_klass && g_tmp_image && g_il2cpp_class_from_name)
        g_upg_tmp_klass = g_il2cpp_class_from_name(g_tmp_image, "TMPro", "TMP_Text");
    g_upg_off_name = il2cpp_field_offset(g_upg_ub_klass, "t_name");
    g_upg_off_desc = il2cpp_field_offset(g_upg_ub_klass, "t_description");
    g_upg_off_level = il2cpp_field_offset(g_upg_ub_klass, "t_level");
    g_upg_off_rarity_txt = il2cpp_field_offset(g_upg_ub_klass, "t_rarity");
    g_upg_off_rarity = il2cpp_field_offset(g_upg_ub_klass, "rarity");
    g_upg_off_picker = il2cpp_field_offset(g_upg_ub_klass, "upgradePicker");
    g_upg_off_isitem = il2cpp_field_offset(g_upg_ub_klass, "isItem");
    g_upg_off_mtext = il2cpp_field_offset(g_upg_tmp_klass, "m_text");
    if (!g_upg_ui_logged) {
        g_upg_ui_logged = true;
        log_line("auto-upgrade ui: ub=%p tmp=%p offsets name=%d desc=%d level=%d rarityTxt=%d rarity=%d picker=%d isItem=%d mtext=%d",
                 g_upg_ub_klass, g_upg_tmp_klass, g_upg_off_name, g_upg_off_desc, g_upg_off_level,
                 g_upg_off_rarity_txt, g_upg_off_rarity, g_upg_off_picker, g_upg_off_isitem, g_upg_off_mtext);
    }
    g_upg_ui_ready = (g_upg_off_name > 0 && g_upg_off_desc > 0 && g_upg_off_mtext > 0);
}

static bool read_upg_tmp_text(int field_off, uintptr_t button, char* out, size_t cap) {
    if (!out || cap < 2) return false;
    out[0] = 0;
    if (field_off <= 0 || g_upg_off_mtext <= 0 || !button) return false;
    if (!readable(button + (uintptr_t)field_off, 8)) return false;
    uintptr_t comp = rd<uintptr_t>(button + (uintptr_t)field_off);
    if (!comp || !readable(comp + (uintptr_t)g_upg_off_mtext, 8)) return false;
    uintptr_t str = rd<uintptr_t>(comp + (uintptr_t)g_upg_off_mtext);
    return str && cs_string_read(str, out, cap);
}

static float upg_rarity_mult(int r) {
    if (r >= 5) return 2.0f;
    if (r == 4) return 1.6f;
    if (r == 3) return 1.4f;
    if (r == 2) return 1.2f;
    return 1.0f;
}

static bool upg_has(const char* low, const char* key) {
    return low && key && strstr(low, key) != nullptr;
}

static float upg_first_number(const char* s) {
    if (!s) return 0.0f;
    for (const char* p = s; *p; p++) {
        if (*p >= '0' && *p <= '9') {
            char* end = nullptr;
            float v = strtof(p, &end);
            if (end != p && v > 0.0f) return v;
        }
    }
    return 0.0f;
}

// Normalize TMP rich text from upgrade cards: <sprite name=arrow> -> " -> ", strip other tags,
// turn decimal commas into dots. Returns "" only if nothing usable.
static void upg_clean_text(const char* raw, std::string& out) {
    out.clear();
    if (!raw) return;
    for (const char* p = raw; *p; ) {
        if (*p == '<') {
            const char* gt = strchr(p, '>');
            if (!gt) break;
            std::string tag(p, (size_t)(gt - p));
            for (char& ch : tag) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
            if (tag.find("sprite") != std::string::npos && tag.find("arrow") != std::string::npos)
                out += " -> ";
            p = gt + 1;
        } else if (*p == ',') {
            char prev = p > raw ? p[-1] : 0;
            char next = p[1];
            if (prev >= '0' && prev <= '9' && next >= '0' && next <= '9') out += '.';
            else out += ' ';
            p++;
        } else {
            out += *p++;
        }
    }
}

static bool upg_parse_num_at(const char* s, const char* end, const char*& p, float& val, bool& pct) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    if (p >= end) return false;
    if (!((*p >= '0' && *p <= '9') || (*p == '-' && p + 1 < end && p[1] >= '0' && p[1] <= '9') || *p == '.'))
        return false;
    char* e = nullptr;
    val = strtof(p, &e);
    if (e == p) return false;
    p = e;
    pct = false;
    const char* q = p;
    while (q < end && (*q == ' ' || *q == '\t')) q++;
    if (q < end && *q == '%') { pct = true; p = q + 1; }
    return true;
}

static void upg_trim_lower(std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) b--;
    s = s.substr(a, b - a);
    for (char& ch : s) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
}

static float upg_label_weight(const char* l) {
    if (!l || !l[0]) return 0.65f;
    if (upg_has(l, "projectile speed")) return 0.03f;
    if (upg_has(l, "knockback")) return 0.03f;
    if (upg_has(l, "pickup")) return (g_trainer.pickup > 0.5f || g_trainer.stat_pickuprange > 0.5f) ? 0.03f : 0.30f;
    if (upg_has(l, "difficulty") || upg_has(l, "enemy")) return -0.25f;
    if (upg_has(l, "thorns")) return g_trainer.god_mode ? 0.25f : 0.70f;
    if (upg_has(l, "damage taken") || upg_has(l, "max health") || upg_has(l, "max hp") ||
        upg_has(l, "hp regen") || upg_has(l, "health regen") || upg_has(l, "lifesteal") ||
        upg_has(l, "life steal") || upg_has(l, "shield") || upg_has(l, "armor") ||
        upg_has(l, "evasion") || upg_has(l, "invulnerab") || upg_has(l, "overheal") ||
        upg_has(l, "heal"))
        return g_trainer.god_mode ? 0.01f : 0.80f;
    if (upg_has(l, "move speed") || upg_has(l, "movement") || upg_has(l, "sprint") || upg_has(l, "slide"))
        return (g_trainer.speed > 1.05f || g_trainer.stat_movespd_pct > 0.5f) ? 0.02f : 0.70f;
    if (upg_has(l, "jump") || upg_has(l, "fall") || upg_has(l, "air control")) return 0.15f;
    if (upg_has(l, "projectile") && (upg_has(l, "count") || upg_has(l, "projectiles"))) return 2.0f;
    if (upg_has(l, "attack speed") || upg_has(l, "attack rate") || upg_has(l, "cooldown")) return 1.30f;
    if (upg_has(l, "crit")) return 1.15f;
    if (upg_has(l, "damage")) {
        if (upg_has(l, "elite") || upg_has(l, "boss")) return 0.32f;
        if (upg_has(l, "airborne")) return 0.50f;
        if (upg_has(l, "nearby")) return 0.85f;
        if (upg_has(l, "above 90") || upg_has(l, "full hp") || upg_has(l, "high hp")) return 0.70f;
        float w = 1.30f;
        if (g_trainer.stat_dmg_pct > 50.0f) w *= 0.85f;
        return w;
    }
    if (upg_has(l, "area") || upg_has(l, "size")) return 0.65f;
    if (upg_has(l, "duration")) return 0.45f;
    if (upg_has(l, "bounce") || upg_has(l, "pierce") || upg_has(l, "chain")) return 0.90f;
    if (upg_has(l, "projectile")) return 0.50f;
    if (upg_has(l, "elite spawn") || upg_has(l, "elite chance")) return 0.45f;
    if (upg_has(l, "powerup")) return 0.45f;
    if (upg_has(l, "xp") || upg_has(l, "experience")) return 0.70f;
    if (upg_has(l, "luck")) return 0.50f;
    if (upg_has(l, "silver")) return 0.30f;
    if (upg_has(l, "gold")) return 0.40f;
    if (upg_has(l, "poison") || upg_has(l, "burn") || upg_has(l, "fire") || upg_has(l, "ice") ||
        upg_has(l, "lightning") || upg_has(l, "freeze") || upg_has(l, "stun") || upg_has(l, "bloodmark"))
        return 0.80f;
    if (upg_has(l, "proc") || upg_has(l, "chance") || upg_has(l, "on hit")) return 0.70f;
    return 0.65f;
}

static float upg_score_card(const char* name, const char* desc, int rarity) {
    std::string clean;
    upg_clean_text(desc && desc[0] ? desc : name, clean);
    float total = 0.0f;
    int lines = 0;
    const char* base = clean.c_str();
    const char* end = base + clean.size();
    const char* p = base;
    while (p < end) {
        const char* arrow = strstr(p, "->");
        if (!arrow) break;
        const char* colon = nullptr;
        for (const char* q = p; q < arrow; ++q) if (*q == ':') colon = q;
        if (!colon) { p = arrow + 2; continue; }
        std::string label(p, (size_t)(colon - p));
        upg_trim_lower(label);
        // old value = last number between colon and arrow
        float oldv = 0.0f, newv = 0.0f;
        bool oldOk = false, oldPct = false, newPct = false;
        const char* q = colon + 1;
        while (q < arrow) {
            const char* r = q;
            float v = 0.0f; bool pc = false;
            if (upg_parse_num_at(base, arrow, r, v, pc)) {
                oldv = v; oldPct = pc; oldOk = true; q = r;
            } else {
                q++;
            }
        }
        const char* q2 = arrow + 2;
        bool newOk = upg_parse_num_at(base, end, q2, newv, newPct);
        if (!oldOk || !newOk) { p = arrow + 2; continue; }
        float delta = newv - oldv;
        bool pct = newPct || oldPct;
        float gain = 0.0f;
        if (upg_has(label.c_str(), "attack speed") || upg_has(label.c_str(), "attack rate") ||
            upg_has(label.c_str(), "cooldown")) {
            // Game shows the bonus percent (e.g. 91% -> 106% = final 1.91x -> 2.06x).
            gain = pct ? (delta / fmaxf(1.0f, 100.0f + oldv)) : (oldv > 0.01f ? delta / oldv : 0.0f);
        } else if (upg_has(label.c_str(), "crit chance")) {
            if (pct) {
                float cd = get_player_stat_eff(19); // CritDamage multiplier (2.4x etc.)
                if (cd < 1.05f) cd = 2.0f;
                float b = 1.0f + (oldv / 100.0f) * (cd - 1.0f);
                float a = 1.0f + (newv / 100.0f) * (cd - 1.0f);
                gain = (b > 0.01f) ? (a / b - 1.0f) : (delta / 100.0f);
            } else {
                gain = (oldv > 0.01f) ? (delta / oldv) : 0.0f;
            }
        } else if (pct) {
            // Stat values shown as % (Size 295%->319%, Duration, Area, etc.) are relative values:
            // use relative growth; 0 -> X uses percentage points.
            gain = (oldv > 0.01f) ? (delta / oldv) : (delta / 100.0f);
        } else {
            gain = delta / fmaxf(fabsf(oldv), 0.5f);
        }
        float w = upg_label_weight(label.c_str());
        total += gain * w;
        lines++;
        p = q2;
    }
    if (lines > 0) return total + 0.0001f * (float)rarity;

    // Fallback for plain-text descriptions (item offers / non-arrow text): strip tags/units.
    std::string low = clean;
    upg_trim_lower(low);
    float num = 0.0f;
    bool pct = false;
    const char* lp = low.c_str();
    const char* lend = lp + low.size();
    while (lp < lend) {
        const char* r = lp;
        float v = 0.0f; bool pc = false;
        if (upg_parse_num_at(low.c_str(), lend, r, v, pc) && v > 0.0f) {
            num = v; pct = pc; break;
        }
        lp++;
    }
    if (num <= 0.0f) num = 10.0f;
    float gain = pct ? (num / 100.0f) : (num <= 5.0f ? num * 0.20f : num / 10.0f);
    float score = gain * upg_label_weight(low.c_str());
    return score + 0.0001f * (float)rarity;
}

struct AutoUpgradeCard {
    uintptr_t button;
    int rarity;
    float score;
    char name[96];
    char desc[256];
};
static AutoUpgradeCard g_auto_cards[8] = {};
static int g_auto_card_count = 0;
static uintptr_t g_auto_pick_picker = 0;
static uint64_t g_auto_pick_ready_ms = 0;
static bool g_auto_pick_pending = false;
static int g_auto_card_log_budget = 90;
static int g_auto_pick_log_budget = 30;
static uintptr_t g_onlevelup_self = 0;
static bool g_in_onlevelup = false;

static void upg_sanitize(char* s) {
    if (!s) return;
    for (char* p = s; *p; p++) if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
}

// Curated item-choice prior (Moai / obelisk item picks). Items do not scale with rarity grade the
// same way stat cards do, so score by combat/scaling value + build context, not text magnitude.
static float item_choice_score(int eItem) {
    bool god = g_trainer.god_mode;
    bool spd = g_trainer.speed > 1.05f || g_trainer.stat_movespd_pct > 0.5f;
    bool pick_cheat = g_trainer.pickup > 0.5f || g_trainer.stat_pickuprange > 0.5f;
    switch (eItem) {
        case 49: return 110.0f; // Joe's Dagger (execute + stacking damage)
        case 26: return 105.0f; // Overpowered Lamp (+1 proc roll per stack)
        case 43: return 95.0f;  // Cursed Doll (max HP % damage)
        case 34: return 92.0f;  // Backpack (+1 projectile)
        case 12: return 90.0f;  // Giant Fork (crit/megacrit)
        case 41: return 88.0f;  // Anvil (+1 weapon upgrade stat)
        case 15: return 85.0f;  // Spicy Meatball
        case 21: return 85.0f;  // Beefy Ring (HP -> damage)
        case 85: return 84.0f;  // Bob's Light (periodic AoE nuke)
        case 84: case 87: return 80.0f; // Pot / Wizard's Hat (max levels)
        case 3:  return 80.0f;  // Big Bonk
        case 83: return 78.0f;  // Snek (poison stacking/burst)
        case 54: return god ? 70.0f : 90.0f; // Holy Book
        case 16: return god ? 55.0f : 88.0f; // Chonkplate
        case 72: case 73: case 74: case 76: return 72.0f; // proc gloves
        case 75: return 68.0f;  // Cursed Grabbies (HP penalty irrelevant in god mode)
        case 17: case 18: case 22: return 70.0f; // Lightning Orb / Ice Cube / Dragonfire
        case 44: case 47: return 72.0f; // Energy Core / Soul Harvester
        case 37: return 66.0f;  // Turbo Skates (AS scaling)
        case 61: case 62: case 20: case 68: case 11: case 46: return 62.0f;
        case 55: case 40: case 67: case 65: case 6: case 7: case 9: case 13: return 60.0f;
        case 1:  return 65.0f;  // Beer (damage up, HP penalty irrelevant in god mode)
        case 66: return god ? 62.0f : 55.0f; // Leeching Crystal
        case 70: case 35: case 71: case 31: case 58: case 10: case 28: case 29: return 55.0f;
        case 45: case 32: case 39: case 80: case 53: case 52: return 50.0f;
        case 33: return pick_cheat ? 10.0f : 45.0f; // Sucky Magnet
        case 30: case 5: return spd ? 12.0f : 55.0f; // speed items
        case 27: return 40.0f; // Feathers
        case 63: return 48.0f; // Credit Card Red
        case 77: case 24: case 51: case 56: return 45.0f;
        case 82: return 40.0f; // Old Mask
        case 78: return 42.0f; // Beacon
        case 19: return god ? 40.0f : 60.0f; // Demonic Blood
        case 42: case 59: case 36: case 48: case 57: case 60: return god ? 15.0f : 55.0f;
        case 4:  return god ? 10.0f : 58.0f; // Slippery Ring
        case 2:  return god ? 20.0f : 55.0f; // Spiky Shield
        case 25: return god ? 3.0f : 45.0f;  // Za Warudo
        case 38: return 25.0f; // Skuleg (difficulty)
        case 23: return 32.0f; // Golden Glove
        case 14: return 18.0f; // Golden Sneakers (gold per meter - low priority)
        case 64: return 30.0f; // Credit Card Green
        case 86: return 35.0f; // Pumpkin
        case 69: case 81: return 40.0f; // Cage/Crypt Keys
        case 50: return 30.0f; // Weeb Headset (legacy)
        case 79: return 1.0f;  // Golden Ring (no effect)
        default: return 50.0f;
    }
}

static void auto_card_record(uintptr_t button, uintptr_t picker, int display_rarity, int score_rarity,
                             const char* name, const char* desc, const char* kind, float forced_score = -1.0f) {
    if (g_auto_pick_picker && g_auto_pick_picker != picker) g_auto_card_count = 0;
    g_auto_pick_picker = picker;
    if (display_rarity < 0) display_rarity = 0;
    if (display_rarity > 5) display_rarity = 5;
    float score = forced_score >= 0.0f ? forced_score : upg_score_card(name, desc, score_rarity);
    int slot = -1;
    for (int i = 0; i < g_auto_card_count; i++) if (g_auto_cards[i].button == button) { slot = i; break; }
    if (slot < 0) {
        if (g_auto_card_count >= 8) return;
        slot = g_auto_card_count++;
    }
    g_auto_cards[slot].button = button;
    g_auto_cards[slot].rarity = display_rarity;
    g_auto_cards[slot].score = score;
    snprintf(g_auto_cards[slot].name, sizeof(g_auto_cards[slot].name), "%s", name ? name : "");
    snprintf(g_auto_cards[slot].desc, sizeof(g_auto_cards[slot].desc), "%s", desc ? desc : "");
    g_auto_pick_ready_ms = GetTickCount64() + 700;
    g_auto_pick_pending = true;
    if (g_auto_card_log_budget > 0) {
        g_auto_card_log_budget--;
        log_line("auto-upgrade card: type=%s rarity=%d score=%.2f name='%s' desc='%s'",
                 kind, display_rarity, score, g_auto_cards[slot].name, g_auto_cards[slot].desc);
    }
}

static void __fastcall hkUpgradePickerShuffle(void* self, int encounterType, void* method) {
    // encounterType 6 = Moai shrine item choice (3 items). Level-up (0) stays manual/vanilla UI;
    // when the game's own auto-select threshold is reached, AutoSelectUpgrade is replaced directly.
    if (g_trainer.auto_shrine_upgrade && encounterType == 6) {
        g_auto_card_count = 0;
        g_auto_pick_pending = false;
        g_auto_pick_picker = (uintptr_t)self;
        g_auto_pick_ready_ms = 0;
    }
    if (oUpgShuffle) oUpgShuffle(self, encounterType, method);
}

static void __fastcall hkUpgradeButtonSetUpgrade(void* self, void* upgrade, void* method) {
    if (oUpgSetUpgrade) oUpgSetUpgrade(self, upgrade, method);
}

static void __fastcall hkUpgradeButtonSetItem(void* self, void* itemData, void* method) {
    if (oUpgSetItem) oUpgSetItem(self, itemData, method);
    if (!g_trainer.auto_shrine_upgrade || !g_ga || !self) return;
    ensure_upgrade_ui();
    int off_picker = g_upg_off_picker > 0 ? g_upg_off_picker : (int)Off::UPGRADE_BUTTON_PICKER_FIELD;
    if (!readable((uintptr_t)self + off_picker, 8)) return;
    uintptr_t picker = rd<uintptr_t>((uintptr_t)self + (uintptr_t)off_picker);
    if (!picker) return;
    int enc = readable(picker + Off::UPGRADE_PICKER_ENCOUNTER_FIELD, 4)
                  ? rd<int>(picker + Off::UPGRADE_PICKER_ENCOUNTER_FIELD) : -1;
    if (enc != 6) return; // Moai reward item choice only (not trader/shop lists)

    uintptr_t idata = rd<uintptr_t>((uintptr_t)self + Off::UPGRADE_BUTTON_ITEMDATA_FIELD);
    if (!idata) idata = (uintptr_t)itemData;
    int eItem = -1, itemRarity = 0;
    if (idata) {
        if (readable(idata + Off::ITEMDATA_ID_OFF, 4)) eItem = rd<int>(idata + Off::ITEMDATA_ID_OFF);
        if (readable(idata + Off::ITEMDATA_RARITY_OFF, 4)) itemRarity = rd<int>(idata + Off::ITEMDATA_RARITY_OFF);
    }
    char name[96] = {}, desc[256] = {};
    if (eItem >= 0 && eItem < kMbItemCount && kMbItems[eItem].name[0] && kMbItems[eItem].desc[0]) {
        snprintf(name, sizeof(name), "%s", kMbItems[eItem].name);
        snprintf(desc, sizeof(desc), "%s %s", kMbItems[eItem].desc, kMbItems[eItem].scaling);
    } else {
        read_upg_tmp_text(g_upg_off_name, (uintptr_t)self, name, sizeof(name));
        read_upg_tmp_text(g_upg_off_desc, (uintptr_t)self, desc, sizeof(desc));
    }
    upg_sanitize(name);
    upg_sanitize(desc);
    if (itemRarity < 0) itemRarity = 0;
    if (itemRarity > 5) itemRarity = 5;
    float item_score = (eItem >= 0 && eItem < kMbItemCount) ? item_choice_score(eItem) : -1.0f;
    auto_card_record((uintptr_t)self, picker, itemRarity, itemRarity + 1, name, desc, "moai-item", item_score);
}

static void __fastcall hkUpgradePickerUpdate(void* self, void* method) {
    if (oUpgUpdate) oUpgUpdate(self, method);
    if (!g_trainer.auto_shrine_upgrade || !g_ga || !g_auto_pick_pending) return;
    if ((uintptr_t)self != g_auto_pick_picker) return;
    if (GetTickCount64() < g_auto_pick_ready_ms) return;
    if (g_auto_card_count <= 0) { g_auto_pick_pending = false; return; }
    int best = -1;
    for (int i = 0; i < g_auto_card_count; i++) {
        if (best < 0 || g_auto_cards[i].score > g_auto_cards[best].score ||
            (g_auto_cards[i].score == g_auto_cards[best].score && g_auto_cards[i].rarity > g_auto_cards[best].rarity))
            best = i;
    }
    g_auto_pick_pending = false;
    if (best < 0) return;
    AutoUpgradeCard chosen = g_auto_cards[best];
    if (!chosen.button || !readable(chosen.button, 0x20)) return;
    if (g_auto_pick_log_budget > 0) {
        g_auto_pick_log_budget--;
        log_line("smart auto-upgrade: pick '%s' rarity=%d score=%.2f (of %d) desc='%s'",
                 chosen.name, chosen.rarity, chosen.score, g_auto_card_count, chosen.desc);
    }
    typedef void (__fastcall* UpgradeButtonSelectFn)(void*, void*);
    ((UpgradeButtonSelectFn)(g_ga + Off::UPGRADE_BUTTON_SELECT_RVA))((void*)chosen.button, nullptr);
}

// Instant smart replacement for the game's own AutoSelectUpgrade (invoked by EncounterWindows
// OnLevelUp only after the in-game auto-select threshold level). Roles the same fresh offer list
// and Luck-based rarities as vanilla, scores every offer by our stat-aware marginal value, then
// grants the best offer through PlayerInventory.AddUpgrade WITHOUT opening any picker UI.
static bool g_upg_iface_tried = false, g_upg_iface_ok = false;
static void* g_upg_iface = nullptr;

static bool ensure_upg_iface() {
    if (g_upg_iface_tried) return g_upg_iface_ok;
    g_upg_iface_tried = true;
    if (!g_ga) return false;
    typedef void (__fastcall* InitMetaFn)(void*);
    ((InitMetaFn)(g_ga + Off::IL2CPP_INIT_METHOD_RVA))((void*)(g_ga + Off::UPGRADE_IFACE_USAGE_SLOT_RVA));
    uintptr_t v = rd<uintptr_t>(g_ga + Off::UPGRADE_IFACE_USAGE_SLOT_RVA);
    if (v && readable(v + 0x10, 8)) { g_upg_iface = (void*)v; g_upg_iface_ok = true; }
    log_line("auto-upgrade interface: slot=0x%llx ok=%d", (unsigned long long)v, g_upg_iface_ok ? 1 : 0);
    return g_upg_iface_ok;
}

static bool upg_call_desc(void* cand, int level, void* offer, int rarity, char* out, size_t cap) {
    if (!out || cap < 2) return false;
    out[0] = 0;
    if (!cand || !g_upg_iface) return false;
    uintptr_t klass = rd<uintptr_t>((uintptr_t)cand);
    if (!klass || !readable(klass + 0xb0, 8)) return false;
    uint16_t icount = rd<uint16_t>(klass + 0x12e);
    uintptr_t itab = rd<uintptr_t>(klass + 0xb0);
    if (!itab || icount == 0 || icount > 256) return false;
    int idx = -1;
    // Il2CppRuntimeInterfaceOffsetPair[] at klass+0xb0: 16-byte pairs {Il2CppClass* iface, uint32 offset}.
    for (int i = 0; i < (int)icount; i++) {
        if (rd<uintptr_t>(itab + (uintptr_t)i * 16) == (uintptr_t)g_upg_iface) { idx = i; break; }
    }
    if (idx < 0) return false;
    uint32_t iface_off = rd<uint32_t>(itab + (uintptr_t)idx * 16 + 8);
    uint32_t slot = iface_off + 1;
    uintptr_t entry = klass + 0x138 + (uintptr_t)slot * 16;
    if (!readable(entry, 16)) return false;
    void* fn = (void*)rd<uintptr_t>(entry);
    void* mi = (void*)rd<uintptr_t>(entry + 8);
    if (!fn || !readable((uintptr_t)fn, 4)) return false;
    typedef void* (__fastcall* DescFn)(void*, int, void*, int, void*);
    uintptr_t str = (uintptr_t)((DescFn)fn)(cand, level, offer, rarity, mi);
    return str && cs_string_read(str, out, cap);
}

static void __fastcall hkUpgradePickerAutoSelect(void* self, void* method) {
    if (!g_trainer.smart_auto_upgrade || !g_ga) {
        if (oUpgAutoSelect) oUpgAutoSelect(self, method);
        return;
    }
    if (!ensure_upg_iface()) {
        if (oUpgAutoSelect) oUpgAutoSelect(self, method);
        return;
    }
    typedef void* (__fastcall* GetRandomUpgradesFn)(void*);
    typedef void* (__fastcall* IfaceCallFn)(int, void*, void*);
    typedef int (__fastcall* IfaceIntFn)(int, void*, void*);
    typedef void* (__fastcall* IfaceOfferFn)(int, void*, void*, int);
    typedef float (__fastcall* GetStatFn)(int, void*);
    typedef int (__fastcall* GetRarityFn)(float, void*);
    typedef void (__fastcall* AddUpgradeFn)(void*, void*, void*, int, void*);

    uintptr_t list = (uintptr_t)((GetRandomUpgradesFn)(g_ga + Off::INVENTORYUTILITY_GETRANDOMUPGRADES_RVA))(nullptr);
    if (!list || !readable(list + 0x10, 16)) {
        if (oUpgAutoSelect) oUpgAutoSelect(self, method);
        return;
    }
    uintptr_t items = rd<uintptr_t>(list + 0x10);
    int cnt = rd<int>(list + 0x18);
    if (!items || cnt <= 0 || cnt > 16) {
        if (oUpgAutoSelect) oUpgAutoSelect(self, method);
        return;
    }
    float luck = ((GetStatFn)(g_ga + Off::PLAYERSTATS_GETSTAT_RVA))(0x1e, nullptr);
    uintptr_t bestCand = 0; void* bestOffer = nullptr; int bestRarity = 1; float bestScore = -1e30f;
    char bestName[96] = {}, bestDesc[512] = {};
    for (int i = 0; i < cnt; i++) {
        uintptr_t cand = rd<uintptr_t>(items + 0x20 + (uintptr_t)i * 8);
        if (!cand || !readable(cand, 8)) continue;
        int level = ((IfaceIntFn)(g_ga + Off::IL2CPP_IFACE_CALL_RVA))(3, g_upg_iface, (void*)cand);
        int rarity = 1;
        if (level > 0)
            rarity = ((GetRarityFn)(g_ga + Off::RARITY_GETUPGRADEOFFERRARITY_RVA))(luck, nullptr);
        void* offer = ((IfaceOfferFn)(g_ga + Off::IL2CPP_IFACE_CALL1_RVA))(5, g_upg_iface, (void*)cand, rarity);
        if (!offer) continue;
        char name[96] = {}, desc[512] = {};
        void* nameStr = ((IfaceCallFn)(g_ga + Off::IL2CPP_IFACE_CALL_RVA))(0, g_upg_iface, (void*)cand);
        if (nameStr) cs_string_read((uintptr_t)nameStr, name, sizeof(name));
        if (!upg_call_desc((void*)cand, level, offer, rarity, desc, sizeof(desc))) desc[0] = 0;
        float score = upg_score_card(name, desc, rarity);
        if (g_auto_card_log_budget > 0) {
            g_auto_card_log_budget--;
            char ln[96], ld[512];
            snprintf(ln, sizeof(ln), "%s", name); upg_sanitize(ln);
            snprintf(ld, sizeof(ld), "%s", desc); upg_sanitize(ld);
            log_line("auto-upgrade roll: rarity=%d score=%.2f name='%s' desc='%s'", rarity, score, ln, ld);
        }
        if (score > bestScore) {
            bestScore = score; bestCand = cand; bestOffer = offer; bestRarity = rarity;
            snprintf(bestName, sizeof(bestName), "%s", name);
            snprintf(bestDesc, sizeof(bestDesc), "%s", desc);
        }
    }
    if (!bestCand || !bestOffer) {
        if (oUpgAutoSelect) oUpgAutoSelect(self, method);
        return;
    }
    uintptr_t inv = get_player_inventory_ptr();
    if (!inv) {
        if (oUpgAutoSelect) oUpgAutoSelect(self, method);
        return;
    }
    ((AddUpgradeFn)(g_ga + Off::PLAYER_INV_ADDUPGRADE_RVA))((void*)inv, (void*)bestCand, bestOffer, bestRarity, nullptr);
    if (g_auto_pick_log_budget > 0) {
        g_auto_pick_log_budget--;
        char ln[96], ld[512];
        snprintf(ln, sizeof(ln), "%s", bestName); upg_sanitize(ln);
        snprintf(ld, sizeof(ld), "%s", bestDesc); upg_sanitize(ld);
        log_line("smart auto-upgrade (instant): pick '%s' rarity=%d score=%.2f (of %d) desc='%s'",
                 ln, bestRarity, bestScore, cnt, ld);
    }
}

// ---- generic 3-option shrine/reward window (EncounterUi) -------------------
static uintptr_t g_enc_pending_self = 0, g_enc_pending_offers = 0;
static int g_enc_pending_index = -1;
static uint64_t g_enc_pending_ready = 0;
static char g_enc_pending_desc[384] = {};
static int g_enc_log_budget = 24;

static void __fastcall hkEncounterUiOpen(void* self, int encounterType, void* method) {
    if (oEncUiOpen) oEncUiOpen(self, encounterType, method);
    if (!g_trainer.auto_shrine_upgrade || !g_ga || !self) return;
    uintptr_t offers = rd<uintptr_t>((uintptr_t)self + Off::ENCOUNTER_UI_OFFERS_OFF);
    // EncounterUi.offers is a managed EncounterOffer[] (Il2CppArray: length +0x18, data +0x20).
    if (!offers || !readable(offers + 0x18, 8)) return;
    int cnt = rd<int>(offers + 0x18);
    if (cnt <= 0 || cnt > 16) return;
    typedef bool (__fastcall* CanAcceptFn)(void*, void*, void*);
    typedef void* (__fastcall* GetDescFn)(void*, void*);
    int best = -1; float bestScore = -1e30f; char bestDesc[384] = {};
    for (int i = 0; i < cnt; i++) {
        uintptr_t offer = rd<uintptr_t>(offers + 0x20 + (uintptr_t)i * 8);
        if (!offer || !readable(offer, 0x20)) continue;
        uint8_t cbuf[32] = {};
        bool can = ((CanAcceptFn)(g_ga + Off::ENCOUNTER_OFFER_CANACCEPT_RVA))((void*)offer, cbuf, nullptr);
        if (!can) continue;
        int rarity = rd<int>(offer + Off::ENCOUNTER_OFFER_RARITY_OFF);
        void* dstr = ((GetDescFn)(g_ga + Off::ENCOUNTER_OFFER_GETDESC_RVA))((void*)offer, nullptr);
        char desc[384] = {};
        if (dstr) cs_string_read((uintptr_t)dstr, desc, sizeof(desc));
        float score = upg_score_card("", desc, rarity);
        if (g_enc_log_budget > 0) {
            g_enc_log_budget--;
            char ld[384]; snprintf(ld, sizeof(ld), "%s", desc); upg_sanitize(ld);
            log_line("shrine offer: type=%d rarity=%d score=%.2f desc='%s'", encounterType, rarity, score, ld);
        }
        if (score > bestScore) { bestScore = score; best = i; snprintf(bestDesc, sizeof(bestDesc), "%s", desc); }
    }
    if (best < 0) return;
    g_enc_pending_self = (uintptr_t)self;
    g_enc_pending_offers = offers;
    g_enc_pending_index = best;
    g_enc_pending_ready = GetTickCount64() + 350;
    snprintf(g_enc_pending_desc, sizeof(g_enc_pending_desc), "%s", bestDesc);
}

static void __fastcall hkEncounterUiUpdate(void* self, void* method) {
    if (oEncUiUpdate) oEncUiUpdate(self, method);
    if (!g_trainer.auto_shrine_upgrade || !g_ga || !g_enc_pending_self) return;
    if ((uintptr_t)self != g_enc_pending_self) return;
    if (GetTickCount64() < g_enc_pending_ready) return;
    if (rd<uintptr_t>((uintptr_t)self + Off::ENCOUNTER_UI_OFFERS_OFF) != g_enc_pending_offers) {
        g_enc_pending_self = 0; g_enc_pending_index = -1; return;
    }
    int idx = g_enc_pending_index;
    g_enc_pending_self = 0; g_enc_pending_index = -1; g_enc_pending_offers = 0;
    if (idx < 0) return;
    char ld[384]; snprintf(ld, sizeof(ld), "%s", g_enc_pending_desc); upg_sanitize(ld);
    if (g_auto_pick_log_budget > 0) {
        g_auto_pick_log_budget--;
        log_line("smart shrine/encounter pick: index=%d desc='%s'", idx, ld);
    }
    typedef void (__fastcall* ChooseOfferFn)(void*, int, void*);
    ((ChooseOfferFn)(g_ga + Off::ENCOUNTER_UI_CHOOSEOFFER_RVA))((void*)self, idx, nullptr);
}

static void __fastcall hkEncounterOnLevelUp(void* self, int level, void* method) {
    uintptr_t prev_self = g_onlevelup_self;
    bool prev_in = g_in_onlevelup;
    g_onlevelup_self = (uintptr_t)self;
    g_in_onlevelup = true;
    if (oEncOnLevelUp) oEncOnLevelUp(self, level, method);
    g_onlevelup_self = prev_self;
    g_in_onlevelup = prev_in;
}

// Capture the game's own player-interact Physics.OverlapSphere result (DetectInteractables.FixedUpdate)
// so auto-collect / Smart E / auto-chest reuse it instead of running expensive duplicate scans.
static void* __fastcall hkOverlapSphere(void* pos, float radius, int mask, int query) {
    void* res = oOverlapSphere ? oOverlapSphere(pos, radius, mask, query) : nullptr;
    if (res && !InterlockedCompareExchange(&g_our_overlap_guard, 0, 0)) {
        uintptr_t di = g_trainer.di_addr;
        bool match = false;
        if (di && readable(di + Off::DI_RANGE, 8)) {
            float r0 = rd<float>(di + Off::DI_RANGE);
            if (r0 < 3.0f) r0 = 3.0f;
            if (r0 > 10000.0f) r0 = 10000.0f;
            uint32_t m0 = rd<uint32_t>(di + Off::DI_LAYER_MASK);
            match = fabsf(radius - r0) < 2.0f &&
                    (((uint32_t)mask == m0) ||
                     (m0 == 0 && (((uint32_t)mask & Off::EXPECTED_DI_MASK_BITS) == Off::EXPECTED_DI_MASK_BITS)));
        }
        if (match && readable((uintptr_t)res + 0x18, 4)) {
            int len = rd<int>((uintptr_t)res + 0x18);
            if (len > 0 && len <= 50000) {
                int n = len > 8192 ? 8192 : len;
                size_t bytes = (size_t)n * 8;
                uintptr_t arr = (uintptr_t)res;
                if (readable(arr + 0x20, bytes)) {
                    g_game_scan_cols.resize((size_t)n);
                    SIZE_T got = 0;
                    if (ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(arr + 0x20), g_game_scan_cols.data(), bytes, &got) &&
                        got == bytes) {
                        g_game_scan_ms = GetTickCount64();
                        g_game_scan_radius = radius;
                        g_game_scan_mask = (uint32_t)mask;
                    }
                }
            }
        }
    }
    return res;
}

// PlayerHealth::PlayerDied(this, mi): called from PlayerHealth::Damage when hp <= 0 and from
// CheckDead. God mode clamps HP to 1 and suppresses the death instead of patching Damage out:
// hit/evasion/armor/on-damage events already ran normally before this point.
static LPVOID g_portal_interact_target = nullptr, g_portal_final_interact_target = nullptr;
static LPVOID g_boss_final_interact_target = nullptr, g_boss_spawner_interact_target = nullptr;
static bool (__fastcall* oPortalInteract)(void*, void*) = nullptr;
static bool (__fastcall* oPortalFinalInteract)(void*, void*) = nullptr;
static bool (__fastcall* oBossFinalInteract)(void*, void*) = nullptr;
static bool (__fastcall* oBossSpawnerInteract)(void*, void*) = nullptr;

static void log_finish_context(const char* where) {
    if (!g_ga) return;
    uintptr_t mck = rd<uintptr_t>(g_ga + Off::MAP_CONTROLLER_SLOT_RVA);
    uintptr_t mcst = mck ? rd<uintptr_t>(mck + Off::KLASS_STATIC_FIELDS) : 0;
    uintptr_t rc = mcst ? rd<uintptr_t>(mcst + 0x30) : 0;
    uintptr_t challenge = rc ? rd<uintptr_t>(rc + 0x28) : 0;
    log_line("finish context (%s): RunConfig=%p challenge=%p (%s)", where, (void*)rc, (void*)challenge,
             challenge ? "NON-NULL: game UploadScore returns early for challenge runs" : "null: normal run upload allowed");
}

static bool __fastcall hkPortalInteract(void* self, void* method) {
    log_line("special interact: InteractablePortal::Interact self=0x%llx", (unsigned long long)self);
    log_finish_context("Portal");
    bool r = oPortalInteract ? oPortalInteract(self, method) : false;
    log_line("special interact: InteractablePortal::Interact -> %d", r ? 1 : 0);
    return r;
}
static bool __fastcall hkPortalFinalInteract(void* self, void* method) {
    log_line("special interact: InteractablePortalFinal::Interact self=0x%llx", (unsigned long long)self);
    log_finish_context("PortalFinal");
    bool r = oPortalFinalInteract ? oPortalFinalInteract(self, method) : false;
    log_line("special interact: InteractablePortalFinal::Interact -> %d", r ? 1 : 0);
    return r;
}
static bool __fastcall hkBossFinalInteract(void* self, void* method) {
    log_line("special interact: InteractableBossSpawnerFinal::Interact self=0x%llx", (unsigned long long)self);
    log_finish_context("BossSpawnerFinal");
    bool r = oBossFinalInteract ? oBossFinalInteract(self, method) : false;
    log_line("special interact: InteractableBossSpawnerFinal::Interact -> %d", r ? 1 : 0);
    return r;
}
static bool __fastcall hkBossSpawnerInteract(void* self, void* method) {
    log_line("special interact: InteractableBossSpawner::Interact self=0x%llx", (unsigned long long)self);
    log_finish_context("BossSpawner");
    bool r = oBossSpawnerInteract ? oBossSpawnerInteract(self, method) : false;
    log_line("special interact: InteractableBossSpawner::Interact -> %d", r ? 1 : 0);
    return r;
}

static void __fastcall hkPlayerHealthDied(void* self, void* method) {
    if (self && g_ga && g_guard_ok && g_trainer.god_mode) {
        wr_raw<int>((uintptr_t)self + Off::PH_HP, 1);
        static volatile LONG logged = 0;
        if (InterlockedCompareExchange(&logged, 1, 0) == 0)
            log_line("god mode: lethal hit clamped to 1 hp (PlayerDied suppressed)");
        return;
    }
    if (oPlayerDied) oPlayerDied(self, method);
}

static DWORD WINAPI unload_watcher(LPVOID) {
    if (g_render_done_evt) WaitForSingleObject(g_render_done_evt, INFINITE);
    else return 0;
    if (g_present_target) MH_DisableHook(g_present_target);
    if (g_resize_target) MH_DisableHook(g_resize_target);
    if (g_diupdate_target) MH_DisableHook(g_diupdate_target);
    if (g_tryinteract_target) MH_DisableHook(g_tryinteract_target);
    if (g_enemydamage_target) MH_DisableHook(g_enemydamage_target);
    if (g_movementtick_target) MH_DisableHook(g_movementtick_target);
    if (g_borgarupdate_target) MH_DisableHook(g_borgarupdate_target);
    if (g_ocawake_target) MH_DisableHook(g_ocawake_target);
    if (g_csawake_target) MH_DisableHook(g_csawake_target);
    if (g_getstat_target) MH_DisableHook(g_getstat_target);
    if (g_maxenemies_target) MH_DisableHook(g_maxenemies_target);
    if (g_chestprice_target) MH_DisableHook(g_chestprice_target);
    if (g_chestgetprice_target) MH_DisableHook(g_chestgetprice_target);
    if (g_chestcanafford_target) MH_DisableHook(g_chestcanafford_target);
    if (g_chestinteractstr_target) MH_DisableHook(g_chestinteractstr_target);
    if (g_changegold_target) MH_DisableHook(g_changegold_target);
    if (g_microwaveinteract_target) MH_DisableHook(g_microwaveinteract_target);
    if (g_microwavegetprice_target) MH_DisableHook(g_microwavegetprice_target);
    if (g_microwaveinteractstr_target) MH_DisableHook(g_microwaveinteractstr_target);
    if (g_canshow_target) MH_DisableHook(g_canshow_target);
    if (g_playerdied_target) MH_DisableHook(g_playerdied_target);
    if (g_portal_interact_target) MH_DisableHook(g_portal_interact_target);
    if (g_portal_final_interact_target) MH_DisableHook(g_portal_final_interact_target);
    if (g_boss_final_interact_target) MH_DisableHook(g_boss_final_interact_target);
    if (g_boss_spawner_interact_target) MH_DisableHook(g_boss_spawner_interact_target);
    if (g_tooltip_settip_target) MH_DisableHook(g_tooltip_settip_target);
    if (g_tooltip_hidetip_target) MH_DisableHook(g_tooltip_hidetip_target);
    if (g_inv_setitem_target) MH_DisableHook(g_inv_setitem_target);
    if (g_inv_setitem_id_target) MH_DisableHook(g_inv_setitem_id_target);
    if (g_mw_starthover_target) MH_DisableHook(g_mw_starthover_target);
    if (g_mw_stophover_target) MH_DisableHook(g_mw_stophover_target);
    if (g_mw_select_target) MH_DisableHook(g_mw_select_target);
    if (g_mw_closescreen_target) MH_DisableHook(g_mw_closescreen_target);
    if (g_mw_onclose_target) MH_DisableHook(g_mw_onclose_target);
    if (g_mw_ui_open_target) MH_DisableHook(g_mw_ui_open_target);
    if (g_mw_ui_update_target) MH_DisableHook(g_mw_ui_update_target);
    if (g_overlap_target) MH_DisableHook(g_overlap_target);
    if (g_upg_set_target) MH_DisableHook(g_upg_set_target);
    if (g_upg_setitem_target) MH_DisableHook(g_upg_setitem_target);
    if (g_upg_shuffle_target) MH_DisableHook(g_upg_shuffle_target);
    if (g_upg_update_target) MH_DisableHook(g_upg_update_target);
    if (g_upg_autoselect_target) MH_DisableHook(g_upg_autoselect_target);
    if (g_enc_onlevelup_target) MH_DisableHook(g_enc_onlevelup_target);
    if (g_encui_open_target) MH_DisableHook(g_encui_open_target);
    if (g_encui_update_target) MH_DisableHook(g_encui_update_target);
    if (g_veh_handle) { RemoveVectoredExceptionHandler(g_veh_handle); g_veh_handle = nullptr; }
    if (g_scan_stop_evt) SetEvent(g_scan_stop_evt);
    if (g_scan_thread) {
        WaitForSingleObject(g_scan_thread, 7000);
        CloseHandle(g_scan_thread);
        g_scan_thread = nullptr;
    }
    if (g_scan_stop_evt) { CloseHandle(g_scan_stop_evt); g_scan_stop_evt = nullptr; }
    MH_Uninitialize();
    Sleep(250);
    log_line("overlay unloaded (F11/external)");
    FreeLibraryAndExitThread(g_hmod, 0);
    return 0;
}

static DWORD WINAPI init_thread(LPVOID) {
    g_veh_handle = AddVectoredExceptionHandler(1, veh_crash_logger);
    g_ext_unload_evt = CreateEventW(nullptr, TRUE, FALSE, UNLOAD_EVENT_NAME);
    if (g_ext_unload_evt) ResetEvent(g_ext_unload_evt);

    g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    log_line("init: GameAssembly base=0x%llx", (unsigned long long)g_ga);
    if (!g_ga) return 0;

    // 1) Safety guard FIRST (fail-closed: cheats stay disabled unless guard succeeds).
    install_guard();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MbOverlayDummyFull";
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) { log_line("init: dummy window failed"); return 0; }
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
    if (FAILED(hr) || !dswap) {
        log_line("init: D3D11CreateDeviceAndSwapChain failed hr=0x%08lx", (unsigned long)hr);
        DestroyWindow(w);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 0;
    }
    void** vt = *(void***)dswap;
    g_present_target = vt[8];
    g_resize_target = vt[13];
    dswap->Release();
    if (dctx) dctx->Release();
    if (ddev) ddev->Release();
    DestroyWindow(w);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    if (MH_Initialize() != MH_OK) { log_line("init: MH_Initialize failed"); return 0; }
    MH_STATUS s1 = MH_CreateHook(g_present_target, (LPVOID)&hkPresent, (LPVOID*)&oPresent);
    MH_STATUS s2 = MH_CreateHook(g_resize_target, (LPVOID)&hkResizeBuffers, (LPVOID*)&oResizeBuffers);
    g_diupdate_target = (LPVOID)(g_ga + Off::DI_UPDATE_RVA);
    MH_STATUS s3 = MH_CreateHook(g_diupdate_target, (LPVOID)&hkDIUpdate, (LPVOID*)&oDIUpdate);
    g_tryinteract_target = (LPVOID)(g_ga + Off::DI_TRYINTERACT_RVA);
    MH_STATUS s5 = MH_CreateHook(g_tryinteract_target, (LPVOID)&hkTryInteract, (LPVOID*)&oTryInteract);
    g_enemydamage_target = (LPVOID)(g_ga + Off::ENEMY_DAMAGE_RVA);
    MH_STATUS s6 = MH_CreateHook(g_enemydamage_target, (LPVOID)&hkEnemyDamage, (LPVOID*)&oEnemyDamage);
    g_movementtick_target = (LPVOID)(g_ga + Off::PM_MOVEMENT_TICK_RVA);
    MH_STATUS s7 = MH_CreateHook(g_movementtick_target, (LPVOID)&hkMovementTick, (LPVOID*)&oMovementTick);
    g_borgarupdate_target = (LPVOID)(g_ga + Off::BORGAR_UPDATE_RVA);
    MH_STATUS s8 = MH_CreateHook(g_borgarupdate_target, (LPVOID)&hkBorgarUpdate, (LPVOID*)&oBorgarUpdate);
    g_ocawake_target = (LPVOID)(g_ga + Off::OPENCHEST_AWAKE_RVA);
    MH_STATUS s9 = MH_CreateHook(g_ocawake_target, (LPVOID)&hkOpenChestAwake, (LPVOID*)&oOpenChestAwake);
    g_csawake_target = (LPVOID)(g_ga + Off::CHARGESHRINE_AWAKE_RVA);
    MH_STATUS s10 = MH_CreateHook(g_csawake_target, (LPVOID)&hkChargeShrineAwake, (LPVOID*)&oChargeShrineAwake);
    g_getstat_target = (LPVOID)(g_ga + Off::STATS_NEW_GETSTAT_RVA);
    MH_STATUS s11 = MH_CreateHook(g_getstat_target, (LPVOID)&hkStatsNewGetStat, (LPVOID*)&oGetStatNew);
    g_maxenemies_target = (LPVOID)(g_ga + Off::ENEMY_MGR_GETMAXENEMIES_RVA);
    MH_STATUS s12 = MH_CreateHook(g_maxenemies_target, (LPVOID)&hkEnemyGetNumMaxEnemies, (LPVOID*)&oGetNumMaxEnemies);
    g_chestprice_target = (LPVOID)(g_ga + Off::MONEY_GETCHESTPRICE_RVA);
    MH_STATUS s13 = MH_CreateHook(g_chestprice_target, (LPVOID)&hkGetChestPrice, (LPVOID*)&oGetChestPrice);
    g_chestgetprice_target = (LPVOID)(g_ga + Off::CHEST_GETPRICE_RVA);
    MH_STATUS s14 = MH_CreateHook(g_chestgetprice_target, (LPVOID)&hkChestGetPrice, (LPVOID*)&oChestGetPrice);
    g_chestcanafford_target = (LPVOID)(g_ga + Off::CHEST_CANAFFORD_RVA);
    MH_STATUS s15 = MH_CreateHook(g_chestcanafford_target, (LPVOID)&hkChestCanAfford, (LPVOID*)&oChestCanAfford);
    g_chestinteractstr_target = (LPVOID)(g_ga + Off::CHEST_GETINTERACTSTRING_RVA);
    MH_STATUS s16 = MH_CreateHook(g_chestinteractstr_target, (LPVOID)&hkChestGetInteractString, (LPVOID*)&oChestGetInteractString);
    g_changegold_target = (LPVOID)(g_ga + Off::INV_CHANGEGOLD_RVA);
    MH_STATUS s17 = MH_CreateHook(g_changegold_target, (LPVOID)&hkChangeGold, (LPVOID*)&oChangeGold);
    g_microwaveinteract_target = (LPVOID)(g_ga + Off::MICROWAVE_INTERACT_RVA);
    MH_STATUS s18 = MH_CreateHook(g_microwaveinteract_target, (LPVOID)&hkMicrowaveInteract, (LPVOID*)&oMicrowaveInteract);
    g_microwavegetprice_target = (LPVOID)(g_ga + Off::MICROWAVE_GETPRICE_RVA);
    MH_STATUS s19 = MH_CreateHook(g_microwavegetprice_target, (LPVOID)&hkMicrowaveGetPrice, (LPVOID*)&oMicrowaveGetPrice);
    g_microwaveinteractstr_target = (LPVOID)(g_ga + Off::MICROWAVE_GETINTERACTSTRING_RVA);
    MH_STATUS s20 = MH_CreateHook(g_microwaveinteractstr_target, (LPVOID)&hkMicrowaveGetInteractString, (LPVOID*)&oMicrowaveGetInteractString);
    g_canshow_target = (LPVOID)(g_ga + Off::LB_CANSHOWSCORE_RVA);
    MH_STATUS s21 = MH_CreateHook(g_canshow_target, (LPVOID)&hkCanShowScore, (LPVOID*)&oCanShowScore);
    g_playerdied_target = (LPVOID)(g_ga + Off::PH_PLAYERDIED_RVA);
    MH_STATUS s22 = MH_CreateHook(g_playerdied_target, (LPVOID)&hkPlayerHealthDied, (LPVOID*)&oPlayerDied);
    g_portal_interact_target = (LPVOID)(g_ga + Off::PORTAL_INTERACT_RVA);
    MH_STATUS s23 = MH_CreateHook(g_portal_interact_target, (LPVOID)&hkPortalInteract, (LPVOID*)&oPortalInteract);
    g_portal_final_interact_target = (LPVOID)(g_ga + Off::PORTAL_FINAL_INTERACT_RVA);
    MH_STATUS s24 = MH_CreateHook(g_portal_final_interact_target, (LPVOID)&hkPortalFinalInteract, (LPVOID*)&oPortalFinalInteract);
    g_boss_final_interact_target = (LPVOID)(g_ga + Off::BOSS_FINAL_INTERACT_RVA);
    MH_STATUS s25 = MH_CreateHook(g_boss_final_interact_target, (LPVOID)&hkBossFinalInteract, (LPVOID*)&oBossFinalInteract);
    g_boss_spawner_interact_target = (LPVOID)(g_ga + Off::BOSS_SPAWNER_INTERACT_RVA);
    MH_STATUS s26 = MH_CreateHook(g_boss_spawner_interact_target, (LPVOID)&hkBossSpawnerInteract, (LPVOID*)&oBossSpawnerInteract);
    g_tooltip_settip_target = (LPVOID)(g_ga + Off::TOOLTIP_SETTIP_RVA);
    MH_STATUS s27 = MH_CreateHook(g_tooltip_settip_target, (LPVOID)&hkToolTipSetTip, (LPVOID*)&oToolTipSetTip);
    g_tooltip_hidetip_target = (LPVOID)(g_ga + Off::TOOLTIP_HIDETIP_RVA);
    MH_STATUS s42 = MH_CreateHook(g_tooltip_hidetip_target, (LPVOID)&hkToolTipHideTip, (LPVOID*)&oToolTipHideTip);
    g_inv_setitem_target = (LPVOID)(g_ga + Off::INVENTORY_ITEM_SETITEM_RVA);
    MH_STATUS s28 = MH_CreateHook(g_inv_setitem_target, (LPVOID)&hkInvSetItem, (LPVOID*)&oInvSetItem);
    g_inv_setitem_id_target = (LPVOID)(g_ga + Off::INVENTORY_ITEM_SETITEM_ID_RVA);
    MH_STATUS s29 = MH_CreateHook(g_inv_setitem_id_target, (LPVOID)&hkInvSetItemId, (LPVOID*)&oInvSetItemId);
    g_mw_starthover_target = (LPVOID)(g_ga + Off::MICROWAVE_BUTTON_STARTHOVER_RVA);
    MH_STATUS s30 = MH_CreateHook(g_mw_starthover_target, (LPVOID)&hkMwStartHover, (LPVOID*)&oMwStartHover);
    g_mw_stophover_target = (LPVOID)(g_ga + Off::MICROWAVE_BUTTON_STOPHOVER_RVA);
    MH_STATUS s31 = MH_CreateHook(g_mw_stophover_target, (LPVOID)&hkMwStopHover, (LPVOID*)&oMwStopHover);
    g_mw_select_target = (LPVOID)(g_ga + Off::MICROWAVE_BUTTON_SELECT_RVA);
    MH_STATUS s32 = MH_CreateHook(g_mw_select_target, (LPVOID)&hkMwSelectUpgrade, (LPVOID*)&oMwSelectUpgrade);
    g_mw_closescreen_target = (LPVOID)(g_ga + Off::MICROWAVE_UI_CLOSESCREEN_RVA);
    MH_STATUS s33 = MH_CreateHook(g_mw_closescreen_target, (LPVOID)&hkMwCloseScreen, (LPVOID*)&oMwCloseScreen);
    g_upg_set_target = (LPVOID)(g_ga + Off::UPGRADE_BUTTON_SETUPGRADE_RVA);
    MH_STATUS s34 = MH_CreateHook(g_upg_set_target, (LPVOID)&hkUpgradeButtonSetUpgrade, (LPVOID*)&oUpgSetUpgrade);
    g_upg_setitem_target = (LPVOID)(g_ga + Off::UPGRADE_BUTTON_SETITEM_RVA);
    MH_STATUS s39 = MH_CreateHook(g_upg_setitem_target, (LPVOID)&hkUpgradeButtonSetItem, (LPVOID*)&oUpgSetItem);
    g_upg_shuffle_target = (LPVOID)(g_ga + Off::UPGRADE_PICKER_SHUFFLE_RVA);
    MH_STATUS s35 = MH_CreateHook(g_upg_shuffle_target, (LPVOID)&hkUpgradePickerShuffle, (LPVOID*)&oUpgShuffle);
    g_upg_update_target = (LPVOID)(g_ga + Off::UPGRADE_PICKER_UPDATE_RVA);
    MH_STATUS s36 = MH_CreateHook(g_upg_update_target, (LPVOID)&hkUpgradePickerUpdate, (LPVOID*)&oUpgUpdate);
    g_upg_autoselect_target = (LPVOID)(g_ga + Off::UPGRADE_PICKER_AUTOSELECT_RVA);
    MH_STATUS s37 = MH_CreateHook(g_upg_autoselect_target, (LPVOID)&hkUpgradePickerAutoSelect, (LPVOID*)&oUpgAutoSelect);
    g_enc_onlevelup_target = (LPVOID)(g_ga + Off::ENCOUNTER_WINDOWS_ONLEVELUP_RVA);
    MH_STATUS s38 = MH_CreateHook(g_enc_onlevelup_target, (LPVOID)&hkEncounterOnLevelUp, (LPVOID*)&oEncOnLevelUp);
    g_encui_open_target = (LPVOID)(g_ga + Off::ENCOUNTER_UI_OPEN_RVA);
    MH_STATUS s40 = MH_CreateHook(g_encui_open_target, (LPVOID)&hkEncounterUiOpen, (LPVOID*)&oEncUiOpen);
    g_encui_update_target = (LPVOID)(g_ga + Off::ENCOUNTER_UI_UPDATE_RVA);
    MH_STATUS s41 = MH_CreateHook(g_encui_update_target, (LPVOID)&hkEncounterUiUpdate, (LPVOID*)&oEncUiUpdate);
    g_mw_onclose_target = (LPVOID)(g_ga + Off::MICROWAVE_UI_ONCLOSE_RVA);
    MH_STATUS s43 = MH_CreateHook(g_mw_onclose_target, (LPVOID)&hkMwOnClose, (LPVOID*)&oMwOnClose);
    g_mw_ui_open_target = (LPVOID)(g_ga + Off::MICROWAVE_UI_OPEN_RVA);
    MH_STATUS s44 = MH_CreateHook(g_mw_ui_open_target, (LPVOID)&hkMwUiOpen, (LPVOID*)&oMwUiOpen);
    g_mw_ui_update_target = (LPVOID)(g_ga + Off::MICROWAVE_UI_UPDATE_RVA);
    MH_STATUS s45 = MH_CreateHook(g_mw_ui_update_target, (LPVOID)&hkMwUiUpdate, (LPVOID*)&oMwUiUpdate);
    g_overlap_target = (LPVOID)(g_ga + Off::PHYSICS_OVERLAP_SPHERE_RVA);
    MH_STATUS s46 = MH_CreateHook(g_overlap_target, (LPVOID)&hkOverlapSphere, (LPVOID*)&oOverlapSphere);
    MH_STATUS s4 = MH_EnableHook(MH_ALL_HOOKS);
    log_line("init: hooks present=%d resize=%d diupdate=%d tryinteract=%d enemydamage=%d moveTick=%d borgar=%d ocAwake=%d csAwake=%d getstat=%d maxen=%d chestprice=%d chestgp=%d canafford=%d interactstr=%d gold=%d mic=%d micp=%d mics=%d canshow=%d playerdied=%d enable=%d guard=%d tooltip=%d invitem=%d invitemid=%d mwhover=%d mwhoverstop=%d mwselect=%d mwclose=%d upgset=%d upgitem=%d upgshuf=%d upgupd=%d upgauto=%d onlvl=%d encui=%d encuiupd=%d tthide=%d mwclose=%d mwopen=%d mwupd=%d overlaps=%d",
             (int)s1, (int)s2, (int)s3, (int)s5, (int)s6, (int)s7, (int)s8, (int)s9, (int)s10,
             (int)s11, (int)s12, (int)s13, (int)s14, (int)s15, (int)s16, (int)s17, (int)s18, (int)s19, (int)s20, (int)s21, (int)s22, (int)s4, g_guard_ok ? 1 : 0,
             (int)s27, (int)s28, (int)s29, (int)s30, (int)s31, (int)s32, (int)s33,
             (int)s34, (int)s39, (int)s35, (int)s36, (int)s37, (int)s38, (int)s40, (int)s41, (int)s42, (int)s43, (int)s44, (int)s45, (int)s46);
    if (s1 != MH_OK || s2 != MH_OK || s3 != MH_OK || s5 != MH_OK || s6 != MH_OK || s7 != MH_OK || s8 != MH_OK || s9 != MH_OK || s10 != MH_OK ||
        s11 != MH_OK || s12 != MH_OK || s13 != MH_OK || s14 != MH_OK || s15 != MH_OK || s16 != MH_OK || s17 != MH_OK ||
        s18 != MH_OK || s19 != MH_OK || s20 != MH_OK || s21 != MH_OK || s22 != MH_OK || s23 != MH_OK || s24 != MH_OK ||
        s25 != MH_OK || s26 != MH_OK || s27 != MH_OK || s28 != MH_OK || s29 != MH_OK || s30 != MH_OK || s31 != MH_OK ||
        s32 != MH_OK || s33 != MH_OK || s34 != MH_OK || s39 != MH_OK || s35 != MH_OK || s36 != MH_OK || s37 != MH_OK || s38 != MH_OK || s40 != MH_OK || s41 != MH_OK || s42 != MH_OK || s43 != MH_OK || s44 != MH_OK || s45 != MH_OK || s46 != MH_OK || s4 != MH_OK) {
        log_line("init: hook install failed; cleaning up");
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        return 0;
    }

    g_render_done_evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE uw = CreateThread(nullptr, 0, unload_watcher, nullptr, 0, nullptr);
    if (uw) CloseHandle(uw);

    g_scan_stop_evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_scan_stop_evt) {
        g_scan_thread = CreateThread(nullptr, 0, scanner_thread, nullptr, 0, nullptr);
    }
    ensure_upgrade_ui();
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
