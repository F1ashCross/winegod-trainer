#include <Windows.h>
#include <TlHelp32.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "common/offsets.h"

namespace {

struct UniqueHandle {
    HANDLE h = nullptr;
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : h(handle) {}
    ~UniqueHandle() {
        if (h && h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
        }
    }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    explicit operator bool() const noexcept { return h != nullptr && h != INVALID_HANDLE_VALUE; }
};

DWORD FindTargetProcessId(const wchar_t* exeName) {
    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return 0;
    }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap.h, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) {
                return pe.th32ProcessID;
            }
        } while (Process32NextW(snap.h, &pe));
    }
    return 0;
}

bool IsModuleLoadedInProcess(DWORD pid, const wchar_t* dllFileName) {
    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
    if (!snap) {
        return false;
    }
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap.h, &me)) {
        do {
            if (_wcsicmp(me.szModule, dllFileName) == 0) {
                return true;
            }
        } while (Module32NextW(snap.h, &me));
    }
    return false;
}

bool EnableDebugPrivilege() {
    HANDLE hTokenRaw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTokenRaw)) {
        return false;
    }
    UniqueHandle hToken(hTokenRaw);
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid)) {
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(hToken.h, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    return GetLastError() == ERROR_SUCCESS;
}

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    SetConsoleOutputCP(CP_UTF8);
    EnableDebugPrivilege();

    // Locate WineGodOverlay.dll next to this injector executable (or from argv[1])
    std::filesystem::path dllPath;
    if (argc >= 2) {
        dllPath = std::filesystem::weakly_canonical(argv[1]);
    } else {
        wchar_t exeBuf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
        dllPath = std::filesystem::path(exeBuf).parent_path() / L"WineGodOverlay.dll";
    }

    if (!std::filesystem::exists(dllPath)) {
        std::printf("[ERR] 未找到 DLL: %ls\n", dllPath.c_str());
        return 2;
    }

    const DWORD pid = FindTargetProcessId(winegod::offsets::kTargetExeName);
    if (pid == 0) {
        std::printf("[ERR] 未检测到运行中的游戏进程: %ls\n", winegod::offsets::kTargetExeName);
        std::printf("      请先启动《酒鬼女神的酒诡》后再运行本注入器。\n");
        return 3;
    }

    std::printf("[INFO] 发现目标进程 %ls (PID %lu)\n", winegod::offsets::kTargetExeName, pid);

    if (IsModuleLoadedInProcess(pid, dllPath.filename().c_str())) {
        std::printf("[OK] %ls 已加载到游戏进程中，无需重复注入。游戏内按 INSERT 显示/隐藏悬浮屏。\n",
                    dllPath.filename().c_str());
        return 0;
    }

    const DWORD access = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                         PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;
    UniqueHandle hProc(OpenProcess(access, FALSE, pid));
    if (!hProc) {
        std::printf("[ERR] OpenProcess 失败 (err=%lu)，如游戏以管理员权限运行请以管理员身份启动注入器。\n",
                    GetLastError());
        return 4;
    }

    BOOL isWow64 = FALSE;
    if (IsWow64Process(hProc.h, &isWow64) && isWow64) {
        std::printf("[ERR] 目标进程不是 64 位进程。\n");
        return 5;
    }

    const std::wstring dllStr = dllPath.wstring();
    const SIZE_T bytesNeeded = (dllStr.size() + 1) * sizeof(wchar_t);
    LPVOID remoteBuf = VirtualAllocEx(hProc.h, nullptr, bytesNeeded, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteBuf) {
        std::printf("[ERR] VirtualAllocEx 失败 (err=%lu)\n", GetLastError());
        return 6;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(hProc.h, remoteBuf, dllStr.c_str(), bytesNeeded, &written) ||
        written != bytesNeeded) {
        std::printf("[ERR] WriteProcessMemory 失败 (err=%lu)\n", GetLastError());
        VirtualFreeEx(hProc.h, remoteBuf, 0, MEM_RELEASE);
        return 7;
    }

    HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
    auto loadLibAddr = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(hKernel32, "LoadLibraryW"));
    if (!loadLibAddr) {
        std::printf("[ERR] 无法获取 LoadLibraryW 地址\n");
        VirtualFreeEx(hProc.h, remoteBuf, 0, MEM_RELEASE);
        return 8;
    }

    UniqueHandle hThread(CreateRemoteThread(hProc.h, nullptr, 0, loadLibAddr, remoteBuf, 0, nullptr));
    if (!hThread) {
        std::printf("[ERR] CreateRemoteThread 失败 (err=%lu)\n", GetLastError());
        VirtualFreeEx(hProc.h, remoteBuf, 0, MEM_RELEASE);
        return 9;
    }

    const DWORD waitRes = WaitForSingleObject(hThread.h, 10000);
    DWORD remoteModuleLow = 0;
    GetExitCodeThread(hThread.h, &remoteModuleLow);
    VirtualFreeEx(hProc.h, remoteBuf, 0, MEM_RELEASE);

    if (waitRes != WAIT_OBJECT_0) {
        std::printf("[ERR] 等待 LoadLibraryW 超时 (wait=%lu)\n", waitRes);
        return 10;
    }

    if (!IsModuleLoadedInProcess(pid, dllPath.filename().c_str())) {
        std::printf("[ERR] 远程 LoadLibraryW 未成功加载 DLL (exit=0x%08lX)\n", remoteModuleLow);
        return 11;
    }

    std::printf("[OK] 注入成功！DLL 已加载到游戏进程 (PID %lu)。\n", pid);
    std::printf("     游戏内快捷键: INSERT 显隐 | F1 无限硬币 | F2 超级冰锥(-1) | F3 蒙汗药(Boss=666) | F4 千杯不倒(上限666) | F5 MJ形态(67/91 & 67/78)\n");
    return 0;
}
