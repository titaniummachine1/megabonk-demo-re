#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
static FILE* g_log = nullptr;
static void L(const char* fmt, ...) { if (!g_log) return; va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); fprintf(g_log, "\n"); fflush(g_log); va_end(ap); }
typedef void* (*ResolveFn)(const char*);
typedef float (*GetFn)();
typedef void (*SetFn)(float);
static DWORD WINAPI thr_x(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe6.log", "w");
    HMODULE ga = GetModuleHandleW(L"GameAssembly.dll");
    auto resolve = (ResolveFn)GetProcAddress(ga, "il2cpp_resolve_icall");
    auto get = (GetFn)resolve("UnityEngine.Time::get_timeScale");
    auto set = (SetFn)resolve("UnityEngine.Time::set_timeScale");
    L("before: %.3f", get ? get() : -1.0f);
    if (set) set(1.0f);
    L("after: %.3f", get ? get() : -1.0f);
    fclose(g_log);
    return 0;
}
BOOL APIENTRY DllMain(HMODULE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(h); HANDLE t = CreateThread(nullptr, 0, thr_x, nullptr, 0, nullptr); if (t) CloseHandle(t); }
    return TRUE;
}
