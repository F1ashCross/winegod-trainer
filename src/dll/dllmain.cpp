#include <Windows.h>
#include <MinHook.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "common/ue5_runtime.h"
#include "dll/game_hooks.h"
#include "dll/overlay_dxgi.h"

namespace {

HMODULE g_selfModule = nullptr;
bool    g_mhInitialized = false;

void WriteBootLog(const std::string& line) {
    wchar_t dllPath[MAX_PATH]{};
    if (!g_selfModule || GetModuleFileNameW(g_selfModule, dllPath, MAX_PATH) == 0) {
        return;
    }
    std::wstring logPath(dllPath);
    const size_t slash = logPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        logPath = logPath.substr(0, slash + 1) + L"WineGodOverlay.log";
    } else {
        logPath = L"WineGodOverlay.log";
    }
    std::ofstream ofs(logPath.c_str(), std::ios::app);
    if (ofs) {
        ofs << line << "\n";
    }
}

DWORD WINAPI BootstrapThread(LPVOID) {
    WriteBootLog("[WineGod] Bootstrap started");

    const auto build = winegod::ue5::ValidateMainModule();
    {
        char buf[256]{};
        std::snprintf(buf, sizeof(buf),
                      "[WineGod] MainModule base=0x%llX ts=0x%08X img=0x%08X nameOk=%d fpOk=%d",
                      static_cast<unsigned long long>(build.moduleBase),
                      build.timeDateStamp, build.sizeOfImage,
                      build.moduleNameOk ? 1 : 0, build.fingerprintOk ? 1 : 0);
        WriteBootLog(buf);
    }

    if (MH_Initialize() != MH_OK) {
        WriteBootLog("[WineGod] MH_Initialize failed");
        return 1;
    }
    g_mhInitialized = true;

    if (!winegod::cheats::Initialize(build)) {
        WriteBootLog("[WineGod] Game hooks init failed");
    } else {
        WriteBootLog("[WineGod] Game hooks initialized");
    }

    if (!winegod::overlay::Initialize()) {
        WriteBootLog("[WineGod] DXGI overlay hook init failed");
        winegod::cheats::Shutdown();
        return 1;
    }

    WriteBootLog("[WineGod] DXGI overlay hook initialized successfully");
    // Intentionally stay loaded until process exit so hooks are never freed while reachable.
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);
        HANDLE hThread = CreateThread(nullptr, 0, BootstrapThread, nullptr, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        }
    } else if (reason == DLL_PROCESS_DETACH && lpReserved == nullptr) {
        winegod::overlay::Shutdown();
        winegod::cheats::Shutdown();
        if (g_mhInitialized) {
            MH_Uninitialize();
            g_mhInitialized = false;
        }
    }
    return TRUE;
}
