#include "dll/speed_hack.h"

#include <Windows.h>
#include <MinHook.h>

#include <atomic>

namespace winegod::speedhack {

namespace {

// Cheat Engine style "virtual clock": we keep a virtual timeline that advances at
// `speed` times the rate of the real timeline. Changing the speed re-bases the
// virtual timeline on the real one so time never jumps backwards.
//
// QueryPerformanceCounter drives UE5's FPlatformTime::Seconds(), which is what the
// engine uses for DeltaTime; GetTickCount64 / timeGetTime are hooked as well so
// unrelated subsystems (audio, timeouts) stay on the same timeline.

using FnQpc     = BOOL(WINAPI*)(LARGE_INTEGER*);
using FnTick64  = ULONGLONG(WINAPI*)(void);
using FnTimeGet = DWORD(WINAPI*)(void);

FnQpc     g_origQpc    = nullptr;
FnTick64  g_origTick64 = nullptr;
FnTimeGet g_origTimeGet = nullptr;

void* g_targetQpc    = nullptr;
void* g_targetTick64 = nullptr;
void* g_targetTimeGet = nullptr;

SRWLOCK  g_lock = SRWLOCK_INIT;
std::atomic<float> g_speed{1.0f};
bool     g_installed = false;

// QPC domain
LONGLONG g_qpcRealBase = 0;
LONGLONG g_qpcVirtBase = 0;
bool     g_qpcReady    = false;

// Millisecond domain
ULONGLONG g_msRealBase = 0;
ULONGLONG g_msVirtBase = 0;
bool      g_msReady    = false;

bool Scaled(float& outSpeed) noexcept {
    const float s = g_speed.load(std::memory_order_relaxed);
    if (s == 1.0f) {
        return false;
    }
    outSpeed = s;
    return true;
}

LONGLONG CurrentVirtualQpcLocked(LONGLONG realNow) noexcept {
    if (!g_qpcReady) {
        g_qpcRealBase = realNow;
        g_qpcVirtBase = realNow;
        g_qpcReady    = true;
        return realNow;
    }
    const float s = g_speed.load(std::memory_order_relaxed);
    const double delta = static_cast<double>(realNow - g_qpcRealBase) * static_cast<double>(s);
    return g_qpcVirtBase + static_cast<LONGLONG>(delta);
}

BOOL WINAPI QpcDetour(LARGE_INTEGER* out) {
    LARGE_INTEGER real{};
    if (!g_origQpc(&real)) {
        return FALSE;
    }
    float s = 1.0f;
    if (!Scaled(s)) {
        // At 1.0x we are a pure pass-through. SetSpeed() re-bases before switching
        // speed, so the virtual timeline stays continuous without locking here.
        *out = real;
        return TRUE;
    }
    AcquireSRWLockExclusive(&g_lock);
    const LONGLONG virt = CurrentVirtualQpcLocked(real.QuadPart);
    ReleaseSRWLockExclusive(&g_lock);
    out->QuadPart = virt;
    return TRUE;
}

ULONGLONG ScaledMs(ULONGLONG realNow, bool& ready, ULONGLONG& realBase, ULONGLONG& virtBase, float s) noexcept {
    if (!ready) {
        realBase = realNow;
        virtBase = realNow;
        ready = true;
        return realNow;
    }
    const double delta = static_cast<double>(realNow - realBase) * static_cast<double>(s);
    return virtBase + static_cast<ULONGLONG>(delta);
}

ULONGLONG WINAPI Tick64Detour(void) {
    const ULONGLONG real = g_origTick64();
    float s = 1.0f;
    if (!Scaled(s)) {
        return real;
    }
    AcquireSRWLockExclusive(&g_lock);
    const ULONGLONG virt = ScaledMs(real, g_msReady, g_msRealBase, g_msVirtBase, s);
    ReleaseSRWLockExclusive(&g_lock);
    return virt;
}

DWORD WINAPI TimeGetDetour(void) {
    const DWORD real = g_origTimeGet();
    float s = 1.0f;
    if (!Scaled(s)) {
        return real;
    }
    AcquireSRWLockExclusive(&g_lock);
    const ULONGLONG virt = ScaledMs(real, g_msReady, g_msRealBase, g_msVirtBase, s);
    ReleaseSRWLockExclusive(&g_lock);
    return static_cast<DWORD>(virt);
}

} // namespace

bool Install() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    HMODULE winmm = LoadLibraryW(L"winmm.dll");
    if (!k32) {
        return false;
    }

    g_targetQpc    = reinterpret_cast<void*>(GetProcAddress(k32, "QueryPerformanceCounter"));
    g_targetTick64 = reinterpret_cast<void*>(GetProcAddress(k32, "GetTickCount64"));
    if (winmm) {
        g_targetTimeGet = reinterpret_cast<void*>(GetProcAddress(winmm, "timeGetTime"));
    }
    if (!g_targetQpc || !g_targetTick64) {
        return false;
    }

    if (MH_CreateHook(g_targetQpc, &QpcDetour, reinterpret_cast<void**>(&g_origQpc)) != MH_OK) {
        return false;
    }
    if (MH_EnableHook(g_targetQpc) != MH_OK) {
        MH_RemoveHook(g_targetQpc);
        g_targetQpc = nullptr;
        return false;
    }

    if (MH_CreateHook(g_targetTick64, &Tick64Detour, reinterpret_cast<void**>(&g_origTick64)) == MH_OK &&
        MH_EnableHook(g_targetTick64) == MH_OK) {
        // enable 32-bit wrapper too (it is built on the 64-bit source; hooking the
        // 64-bit one is enough, but the wrapper shares the virtual timeline anyway)
    } else {
        g_targetTick64 = nullptr;
    }

    if (g_targetTimeGet &&
        MH_CreateHook(g_targetTimeGet, &TimeGetDetour, reinterpret_cast<void**>(&g_origTimeGet)) == MH_OK &&
        MH_EnableHook(g_targetTimeGet) == MH_OK) {
        // ok
    } else {
        g_targetTimeGet = nullptr;
    }

    // Establish bases immediately so the first scaled frame has a sane reference.
    LARGE_INTEGER li{};
    if (g_origQpc(&li)) {
        AcquireSRWLockExclusive(&g_lock);
        g_qpcRealBase = li.QuadPart;
        g_qpcVirtBase = li.QuadPart;
        g_qpcReady    = true;
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_installed = true;
    return true;
}

void Shutdown() {
    if (!g_installed) {
        return;
    }
    g_speed.store(1.0f, std::memory_order_relaxed);
    if (g_targetTimeGet) {
        MH_DisableHook(g_targetTimeGet);
    }
    if (g_targetTick64) {
        MH_DisableHook(g_targetTick64);
    }
    if (g_targetQpc) {
        MH_DisableHook(g_targetQpc);
    }
    g_installed = false;
}

void SetSpeed(float speed) {
    if (speed < 0.1f) speed = 0.1f;
    if (speed > 10.0f) speed = 10.0f;

    AcquireSRWLockExclusive(&g_lock);
    // Freeze the virtual timeline at its current position, then rebase on the real one.
    if (g_origQpc && g_qpcReady) {
        LARGE_INTEGER li{};
        if (g_origQpc(&li)) {
            const LONGLONG virtNow = CurrentVirtualQpcLocked(li.QuadPart);
            g_qpcVirtBase = virtNow;
            g_qpcRealBase = li.QuadPart;
        }
    }
    if (g_origTick64 && g_msReady) {
        const ULONGLONG realNow = g_origTick64();
        const float oldSpeed = g_speed.load(std::memory_order_relaxed);
        const double delta = static_cast<double>(realNow - g_msRealBase) * static_cast<double>(oldSpeed);
        g_msVirtBase = g_msVirtBase + static_cast<ULONGLONG>(delta);
        g_msRealBase = realNow;
    }
    g_speed.store(speed, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_lock);
}

float GetSpeed() {
    return g_speed.load(std::memory_order_relaxed);
}

} // namespace winegod::speedhack
