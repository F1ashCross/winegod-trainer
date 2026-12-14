#include "dll/game_hooks.h"

#include <Windows.h>
#include <MinHook.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>

#include "common/offsets.h"
#include "dll/speed_hack.h"

namespace winegod::cheats {

namespace {

using FnGetCoin              = void(__fastcall*)(void* self);
using FnSetCoin              = void(__fastcall*)(void* self, int32_t newCoin);
using FnGetAlcoholMax        = int32_t(__fastcall*)(void* self);
using FnDrinkerSetAlcoholMax = void(__fastcall*)(void* self, int32_t newMax);
using FnDrinkerSetCurrentAlc = void(__fastcall*)(void* self, int32_t newAlcohol, uint8_t bUpdatePrev);
using FnWeakObjectPtrGet     = void*(__fastcall*)(const void* weakPtr);
using FnProcessMulticast     = void(__fastcall*)(const void* multicastDelegate, void* params);

CheatConfig g_cfg{};
ue5::BuildInfo g_build{};
bool g_hooksInstalled = false;

std::mutex g_snapMutex;
LiveSnapshot g_snapshot{};

// Verified native addresses for the current Steam build.
FnDrinkerSetAlcoholMax  g_origDrinkerSetAlcoMax   = nullptr;
FnDrinkerSetCurrentAlc g_fnDrinkerSetCurrentAlco = nullptr;
FnWeakObjectPtrGet      g_fnWeakPtrGet            = nullptr;
FnProcessMulticast      g_fnProcessMulticast      = nullptr;

void* g_targetDrinkerSetAlcoMax = nullptr;

constexpr int32_t kInfiniteCoinTarget  = 999999;
constexpr int32_t kSuperIcicleMaxValue = -1;
constexpr int32_t kThousandCupsMaxVal  = 666;
constexpr int32_t kKnockoutBossAlcohol = 666;
constexpr int32_t kMjCurrentAlcohol    = 67;
constexpr int32_t kMjPlayerAlcoholMax  = 91;
constexpr int32_t kMjBossAlcoholMax    = 78;

HMODULE g_selfModuleForLog = nullptr;
bool  g_loggedHandles    = false;

// Captured "natural" values so unchecking restores gameplay instead of leaving 666 forever.
int32_t g_capturedPlayerMax = -1;
bool    g_playerMaxCaptured = false;

std::vector<scan::GlassInfo> g_glasses;
int32_t g_drinkerScanCooldown = 0;
std::string g_lastGlassSig;
bool    g_speedHackReady = false;

void LogLine(const std::string& msg) {
    HMODULE hMod = g_selfModuleForLog;
    if (!hMod) {
        HMODULE found = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(reinterpret_cast<void*>(&LogLine)), &found);
        hMod = found;
        g_selfModuleForLog = found;
    }
    if (!hMod) {
        return;
    }
    wchar_t dllPath[MAX_PATH]{};
    if (GetModuleFileNameW(hMod, dllPath, MAX_PATH) == 0) {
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
        ofs << msg << "\n";
    }
}

bool TryGetPlayerMaxOverride(int32_t& outMax) noexcept {
    switch (static_cast<PlayerMaxMode>(g_cfg.playerMaxMode.load(std::memory_order_relaxed))) {
    case PlayerMaxMode::SuperIcicle:
        outMax = kSuperIcicleMaxValue;
        return true;
    case PlayerMaxMode::ThousandCups:
        outMax = kThousandCupsMaxVal;
        return true;
    case PlayerMaxMode::MjMode:
        outMax = kMjPlayerAlcoholMax;
        return true;
    case PlayerMaxMode::None:
    default:
        return false;
    }
}

bool IsPlayerDrinkerStatusComponent(void* statusComp) noexcept {
    if (!g_build.fingerprintOk || !ue5::IsCanonicalUserPtr(statusComp)) {
        return false;
    }
    const auto compAddr = reinterpret_cast<uintptr_t>(statusComp);
    void* owner = ue5::ReadPtr(compAddr + offsets::drinker_status::kOwnerActorPtr);
    const void* clsPlayer = ue5::ReadPtr(g_build.moduleBase + offsets::kRvaClassDrinkerPlayer);
    if (clsPlayer && ue5::IsObjectA(owner, clsPlayer)) {
        return true;
    }
    if (g_fnWeakPtrGet && clsPlayer) {
        void* weakOwner = g_fnWeakPtrGet(
            reinterpret_cast<const void*>(compAddr + offsets::drinker_status::kOwnerDrinkerWeakPtr));
        if (ue5::IsObjectA(weakOwner, clsPlayer)) {
            return true;
        }
    }
    return false;
}

void ApplyDrinkerAlcoholMaxUnclamped(void* statusComp, int32_t newMax) noexcept {
    if (!ue5::IsCanonicalUserPtr(statusComp)) {
        return;
    }
    const auto compAddr = reinterpret_cast<uintptr_t>(statusComp);
    ue5::WriteI32(compAddr + offsets::drinker_status::kAlcoholMax, newMax);
    if (newMax > 0) {
        const int32_t cur = ue5::ReadI32(compAddr + offsets::drinker_status::kCurrentAlcohol);
        float pct = static_cast<float>(cur) / static_cast<float>(newMax);
        if (pct > 1.0f) pct = 1.0f;
        if (pct < 0.0f) pct = 0.0f;
        ue5::WriteF32(compAddr + offsets::drinker_status::kAlcoholPercent, pct);
    } else {
        ue5::WriteF32(compAddr + offsets::drinker_status::kAlcoholPercent, 0.0f);
    }

    // Broadcast OnUpdatedAlcoholMax(OwnerDrinker) exactly like the native setter does.
    if (g_fnWeakPtrGet && g_fnProcessMulticast) {
        void* ownerDrinker = g_fnWeakPtrGet(
            reinterpret_cast<const void*>(compAddr + offsets::drinker_status::kOwnerDrinkerWeakPtr));
        void* param = ownerDrinker;
        g_fnProcessMulticast(
            reinterpret_cast<const void*>(compAddr + offsets::drinker_status::kOnUpdatedAlcoholMaxDelegate),
            &param);
    }
}

void __fastcall DetourDrinkerSetAlcoholMax(void* self, int32_t newMax) {
    int32_t overrideVal = 0;
    if (TryGetPlayerMaxOverride(overrideVal) && IsPlayerDrinkerStatusComponent(self)) {
        ApplyDrinkerAlcoholMaxUnclamped(self, overrideVal);
        return;
    }
    g_origDrinkerSetAlcoMax(self, newMax);
}

// Reads the coin cap from the progress config asset. Falls back to a conservative cap when
// the config layout does not look sane (keeps us from writing garbage into the save state).
int32_t ReadMaxCoins(void* playerProgress) noexcept {
    if (!ue5::IsCanonicalUserPtr(playerProgress)) {
        return kInfiniteCoinTarget;
    }
    const auto addr = reinterpret_cast<uintptr_t>(playerProgress);
    void* cfg = ue5::ReadPtr(addr + offsets::player_progress::kConfigAssetPtr);
    if (ue5::IsCanonicalUserPtr(cfg)) {
        const auto cfgAddr = reinterpret_cast<uintptr_t>(cfg);
        const int32_t cap = ue5::ReadI32(cfgAddr + offsets::player_progress::kConfigMaxCoins);
        if (cap > 0 && cap <= 10000000) {
            return cap;
        }
    }
    return kInfiniteCoinTarget;
}

void UpdateStatusMessage(const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_snapMutex);
    g_snapshot.statusText = msg;
}

// Optional one-shot self test: if "winegod_selftest.flag" sits next to the DLL, apply the
// Thousand Cups override once and log the resulting component state. Read-only for saves.
bool SelfTestRequested() {
    static int cached = -1;
    if (cached >= 0) {
        return cached == 1;
    }
    HMODULE hMod = g_selfModuleForLog;
    if (!hMod) {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(reinterpret_cast<void*>(&SelfTestRequested)), &hMod);
    }
    wchar_t dllPath[MAX_PATH]{};
    if (!hMod || GetModuleFileNameW(hMod, dllPath, MAX_PATH) == 0) {
        cached = 0;
        return false;
    }
    std::wstring flagPath(dllPath);
    const size_t slash = flagPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        flagPath = flagPath.substr(0, slash + 1) + L"winegod_selftest.flag";
    } else {
        flagPath = L"winegod_selftest.flag";
    }
    const DWORD attrs = GetFileAttributesW(flagPath.c_str());
    cached = (attrs != INVALID_FILE_ATTRIBUTES) ? 1 : 0;
    return cached == 1;
}

void LogResolvedHandles(const ue5::BacchusHandles& h) {
    if (g_loggedHandles) {
        return;
    }
    if (!h.playerProgressSubsystem && !h.mainGameSubsystem) {
        return;
    }
    g_loggedHandles = true;

    char buf[512]{};
    const auto prog = reinterpret_cast<uintptr_t>(h.playerProgressSubsystem);
    const int32_t coin = h.playerProgressSubsystem
        ? ue5::ReadI32(prog + offsets::player_progress::kCoin) : -1;
    void* cfg = h.playerProgressSubsystem
        ? ue5::ReadPtr(prog + offsets::player_progress::kConfigAssetPtr) : nullptr;
    const uintptr_t cfgAddr = reinterpret_cast<uintptr_t>(cfg);
    int32_t cfgC0 = 0, cfgC4 = 0, cfgD8 = 0, cfg100 = 0;
    if (ue5::IsCanonicalUserPtr(cfg)) {
        cfgC0  = ue5::ReadI32(cfgAddr + 0x00C0);
        cfgC4  = ue5::ReadI32(cfgAddr + 0x00C4);
        cfgD8  = ue5::ReadI32(cfgAddr + 0x00D8);
        cfg100 = ue5::ReadI32(cfgAddr + 0x0100);
    }
    std::snprintf(buf, sizeof(buf),
                  "[WineGod] resolved prog=0x%llX mainGame=0x%llX playerDrinker=0x%llX bossDrinker=0x%llX "
                  "playerComp=0x%llX bossComp=0x%llX coin=%d cfg=0x%llX cfg[C0]=%d cfg[C4]=%d cfg[D8]=%d cfg[100]=%d",
                  static_cast<unsigned long long>(prog),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h.mainGameSubsystem)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h.activePlayerDrinker)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h.activeBartenderDrinker)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h.playerStatusComponent)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h.bossStatusComponent)),
                  coin,
                  static_cast<unsigned long long>(cfgAddr),
                  cfgC0, cfgC4, cfgD8, cfg100);
    LogLine(buf);

    if (h.playerStatusComponent) {
        const auto c = reinterpret_cast<uintptr_t>(h.playerStatusComponent);
        std::snprintf(buf, sizeof(buf),
                      "[WineGod] playerComp cur=%d max=%d pctOffset=0x%X owner=0x%llX",
                      ue5::ReadI32(c + offsets::drinker_status::kCurrentAlcohol),
                      ue5::ReadI32(c + offsets::drinker_status::kAlcoholMax),
                      static_cast<unsigned>(offsets::drinker_status::kAlcoholPercent),
                      static_cast<unsigned long long>(
                          reinterpret_cast<uintptr_t>(ue5::ReadPtr(c + offsets::drinker_status::kOwnerActorPtr))));
        LogLine(buf);
    }
    if (h.bossStatusComponent) {
        const auto c = reinterpret_cast<uintptr_t>(h.bossStatusComponent);
        std::snprintf(buf, sizeof(buf),
                      "[WineGod] bossComp   cur=%d max=%d",
                      ue5::ReadI32(c + offsets::drinker_status::kCurrentAlcohol),
                      ue5::ReadI32(c + offsets::drinker_status::kAlcoholMax));
        LogLine(buf);
    }
}

} // namespace

CheatConfig& Config() noexcept {
    return g_cfg;
}

LiveSnapshot GetSnapshot() {
    std::lock_guard<std::mutex> lock(g_snapMutex);
    return g_snapshot;
}

bool Initialize(const ue5::BuildInfo& buildInfo) {
    g_build = buildInfo;
    {
        std::lock_guard<std::mutex> lock(g_snapMutex);
        g_snapshot.buildValid    = buildInfo.fingerprintOk;
        g_snapshot.timeDateStamp = buildInfo.timeDateStamp;
        g_snapshot.sizeOfImage   = buildInfo.sizeOfImage;
        g_snapshot.hooksInstalled = false;
        if (!buildInfo.fingerprintOk) {
            g_snapshot.statusText = "构建指纹不匹配，已禁用游戏内存修改以防崩溃";
        }
    }

    if (!buildInfo.fingerprintOk) {
        return true;
    }

    const uintptr_t base = buildInfo.moduleBase;
    g_fnDrinkerSetCurrentAlco = reinterpret_cast<FnDrinkerSetCurrentAlc>(base + offsets::kRvaDrinkerStatusSetCurrentAlcohol);
    g_fnWeakPtrGet            = reinterpret_cast<FnWeakObjectPtrGet>(base + offsets::kRvaWeakObjectPtrGet);
    g_fnProcessMulticast      = reinterpret_cast<FnProcessMulticast>(base + offsets::kRvaProcessMulticastDelegate);

    g_targetDrinkerSetAlcoMax = reinterpret_cast<void*>(base + offsets::kRvaDrinkerStatusSetAlcoholMax);

    {
        const auto* p = static_cast<const uint8_t*>(g_targetDrinkerSetAlcoMax);
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
                      "[WineGod] hook target 0x%llX before = %02X %02X %02X %02X %02X %02X %02X %02X",
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(p)),
                      p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
        LogLine(buf);
    }

    if (MH_CreateHook(g_targetDrinkerSetAlcoMax, &DetourDrinkerSetAlcoholMax,
                      reinterpret_cast<void**>(&g_origDrinkerSetAlcoMax)) != MH_OK) {
        UpdateStatusMessage("安装 DrinkerStatus::SetAlcoholMax Hook 失败");
        g_origDrinkerSetAlcoMax = nullptr;
        return true;
    }

    if (MH_EnableHook(g_targetDrinkerSetAlcoMax) != MH_OK) {
        MH_RemoveHook(g_targetDrinkerSetAlcoMax);
        g_targetDrinkerSetAlcoMax = nullptr;
        g_origDrinkerSetAlcoMax = nullptr;
        UpdateStatusMessage("启用 DrinkerStatus::SetAlcoholMax Hook 失败");
        return true;
    }

    {
        const auto* p = static_cast<const uint8_t*>(g_targetDrinkerSetAlcoMax);
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
                      "[WineGod] hook target after  = %02X %02X %02X %02X %02X %02X %02X %02X (trampoline=0x%llX)",
                      p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7],
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_origDrinkerSetAlcoMax)));
        LogLine(buf);
    }

    g_hooksInstalled = true;
    {
        std::lock_guard<std::mutex> lock(g_snapMutex);
        g_snapshot.hooksInstalled = true;
        g_snapshot.statusText = "就绪（已适配最新版本构建）";
    }
    LogLine("[WineGod] SetAlcoholMax hook installed");

    // CE-style speed hack: independent of the game build, only needs the process to be the
    // right executable (it scales Win32 timers, not game memory).
    if (buildInfo.moduleNameOk) {
        if (speedhack::Install()) {
            LogLine("[WineGod] speedhack installed (QPC + GetTickCount64 + timeGetTime)");
            g_speedHackReady = true;
            g_snapshot.speedHackReady = true;
        } else {
            LogLine("[WineGod] speedhack install FAILED");
        }
    }
    return true;
}

void Shutdown() {
    g_cfg.infiniteCoin.store(false);
    g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::None));
    g_cfg.lockBossDrunk666.store(false);
    speedhack::Shutdown();
    if (g_hooksInstalled && g_targetDrinkerSetAlcoMax) {
        MH_DisableHook(g_targetDrinkerSetAlcoMax);
        g_hooksInstalled = false;
    }
}

void OnGameThreadTick() {
    if (!g_build.fingerprintOk) {
        return;
    }
    if (!g_fnDrinkerSetCurrentAlco) {
        return;
    }

    const ue5::BacchusHandles handles = ue5::ResolveBacchusHandles(g_build.moduleBase);
    LogResolvedHandles(handles);

    // ---- optional self test (only when winegod_selftest.flag exists next to the DLL) ----
    static int  s_selfTestStage = 0;
    if (SelfTestRequested() && handles.playerStatusComponent && s_selfTestStage < 3) {
        const auto c = reinterpret_cast<uintptr_t>(handles.playerStatusComponent);
        char buf[256]{};
        if (s_selfTestStage == 0) {
            std::snprintf(buf, sizeof(buf), "[WineGod] selftest before: max=%d cur=%d",
                          ue5::ReadI32(c + offsets::drinker_status::kAlcoholMax),
                          ue5::ReadI32(c + offsets::drinker_status::kCurrentAlcohol));
            LogLine(buf);
            SetThousandCups(true);
            s_selfTestStage = 1;
        } else if (s_selfTestStage == 1) {
            std::snprintf(buf, sizeof(buf), "[WineGod] selftest applied: max=%d cur=%d busted=%d",
                          ue5::ReadI32(c + offsets::drinker_status::kAlcoholMax),
                          ue5::ReadI32(c + offsets::drinker_status::kCurrentAlcohol),
                          static_cast<int>(*reinterpret_cast<const uint8_t*>(c + offsets::drinker_status::kIsBusted)));
            LogLine(buf);
            ResetPlayerMaxMode();
            s_selfTestStage = 2;
        } else {
            std::snprintf(buf, sizeof(buf), "[WineGod] selftest restored: max=%d cur=%d",
                          ue5::ReadI32(c + offsets::drinker_status::kAlcoholMax),
                          ue5::ReadI32(c + offsets::drinker_status::kCurrentAlcohol));
            LogLine(buf);
            s_selfTestStage = 3;
        }
    }

    std::string newStatus;

    // 1. Infinite Coins — the current build no longer exposes SetCoinInternal in a way we can
    //    hook safely, so the coin counter is topped up on every game-thread tick instead.
    const bool infCoin = g_cfg.infiniteCoin.load(std::memory_order_relaxed);
    const bool applyCoin = g_cfg.reqApplyCoinNow.exchange(false, std::memory_order_acq_rel);
    if (handles.playerProgressSubsystem && (infCoin || applyCoin)) {
        const auto progAddr = reinterpret_cast<uintptr_t>(handles.playerProgressSubsystem);
        const int32_t curCoins = ue5::ReadI32(progAddr + offsets::player_progress::kCoin);
        const int32_t capCoins = ReadMaxCoins(handles.playerProgressSubsystem);
        const int32_t desired  = std::min(kInfiniteCoinTarget, capCoins);
        if (curCoins >= 0 && curCoins < desired) {
            ue5::WriteI32(progAddr + offsets::player_progress::kCoin, desired);
            if (applyCoin) {
                newStatus = "无限硬币已生效";
            }
        } else if (applyCoin) {
            newStatus = "无限硬币已生效";
        }
    }

    // 2. Player AlcoholMax override (Super Icicle = -1, Thousand Cups = 666, MJ Mode = 91)
    int32_t overrideMax = 0;
    const bool hasMaxOverride = TryGetPlayerMaxOverride(overrideMax);
    const bool syncMax = g_cfg.reqSyncPlayerMaxNow.exchange(false, std::memory_order_acq_rel);
    if (hasMaxOverride) {
        if (handles.playerStatusComponent) {
            const auto compAddr = reinterpret_cast<uintptr_t>(handles.playerStatusComponent);
            if (!g_playerMaxCaptured) {
                g_capturedPlayerMax = ue5::ReadI32(compAddr + offsets::drinker_status::kAlcoholMax);
                g_playerMaxCaptured = true;
            }
            if (syncMax || ue5::ReadI32(compAddr + offsets::drinker_status::kAlcoholMax) != overrideMax) {
                ApplyDrinkerAlcoholMaxUnclamped(handles.playerStatusComponent, overrideMax);
            }
        }
        if (syncMax) {
            const auto mode = GetPlayerMaxMode();
            if (mode == PlayerMaxMode::SuperIcicle) {
                newStatus = handles.playerStatusComponent
                    ? "超级冰锥已激活：玩家醉酒度上限 = -1"
                    : "超级冰锥已激活（进入对局后将自动同步为 -1）";
            } else if (mode == PlayerMaxMode::ThousandCups) {
                newStatus = handles.playerStatusComponent
                    ? "千杯不倒已激活：玩家醉酒度上限 = 666"
                    : "千杯不倒已激活（进入对局后将自动同步为 666）";
            }
        }
    } else if (syncMax) {
        if (handles.playerStatusComponent && g_playerMaxCaptured) {
            const auto compAddr = reinterpret_cast<uintptr_t>(handles.playerStatusComponent);
            ue5::WriteI32(compAddr + offsets::drinker_status::kAlcoholMax, g_capturedPlayerMax);
            g_fnDrinkerSetCurrentAlco(handles.playerStatusComponent,
                                      ue5::ReadI32(compAddr + offsets::drinker_status::kCurrentAlcohol), 1);
        }
        g_playerMaxCaptured = false;
        g_capturedPlayerMax = -1;
        newStatus = "已恢复玩家正常醉酒度上限";
    }

    // 3. MJ Mode (Player: 67 / 91, Boss: 67 / 78)
    // Set AlcoholMax BEFORE CurrentAlcohol so AlcoholPercent / DrinkerAlcoholState recompute cleanly.
    const bool applyMj = g_cfg.reqApplyMjModeNow.exchange(false, std::memory_order_acq_rel);
    if (applyMj) {
        bool playerOk = false;
        bool bossOk = false;
        if (handles.playerStatusComponent) {
            ApplyDrinkerAlcoholMaxUnclamped(handles.playerStatusComponent, kMjPlayerAlcoholMax);
            g_fnDrinkerSetCurrentAlco(handles.playerStatusComponent, kMjCurrentAlcohol, 1);
            playerOk = true;
        }
        if (handles.bossStatusComponent) {
            if (g_origDrinkerSetAlcoMax) {
                g_origDrinkerSetAlcoMax(handles.bossStatusComponent, kMjBossAlcoholMax);
            } else {
                ApplyDrinkerAlcoholMaxUnclamped(handles.bossStatusComponent, kMjBossAlcoholMax);
            }
            g_fnDrinkerSetCurrentAlco(handles.bossStatusComponent, kMjCurrentAlcohol, 1);
            bossOk = true;
        }
        if (playerOk && bossOk) {
            newStatus = "MJ形态已生效：玩家 67/91，Boss 67/78";
        } else if (playerOk || bossOk) {
            newStatus = "MJ形态已部分生效（部分对局对象未就绪）";
        } else {
            newStatus = "未找到对局角色对象（请先进入酒局战斗）";
        }
    }

    // 4. Knockout Drug (Boss CurrentAlcohol -> 666)
    const bool lockBoss = g_cfg.lockBossDrunk666.load(std::memory_order_relaxed);
    const bool triggerBoss = g_cfg.reqKnockoutBossNow.exchange(false, std::memory_order_acq_rel);
    if (triggerBoss || lockBoss) {
        if (handles.bossStatusComponent) {
            const auto bossAddr = reinterpret_cast<uintptr_t>(handles.bossStatusComponent);
            const int32_t curBoss = ue5::ReadI32(bossAddr + offsets::drinker_status::kCurrentAlcohol);
            if (triggerBoss || curBoss != kKnockoutBossAlcohol) {
                g_fnDrinkerSetCurrentAlco(handles.bossStatusComponent, kKnockoutBossAlcohol, 1);
                if (triggerBoss) {
                    newStatus = "蒙汗药已生效：Boss 醉酒度 = 666";
                }
            }
        } else if (triggerBoss) {
            newStatus = "未找到 Boss 对局对象（请先进入酒局战斗）";
        }
    }

    // 5. F7 sober-up: player Alcohol -> 0
    const int32_t setPlayerAlc = g_cfg.reqSetPlayerAlcohol.exchange(-1, std::memory_order_acq_rel);
    if (setPlayerAlc >= 0) {
        if (handles.playerStatusComponent) {
            int32_t v = setPlayerAlc;
            if (v > 9999) v = 9999;
            g_fnDrinkerSetCurrentAlco(handles.playerStatusComponent, v, 1);
            newStatus = (v == 0) ? "已醒酒：玩家醉酒度归零" : "玩家醉酒度已更新";
        } else {
            newStatus = "未找到玩家对局对象（请先进入酒局战斗）";
        }
    }

    // 6. Custom value panel (player / boss alcohol + cap, coins)
    const int32_t setPlayerMax = g_cfg.reqSetPlayerMax.exchange(-1, std::memory_order_acq_rel);
    if (setPlayerMax >= 0) {
        if (handles.playerStatusComponent) {
            int32_t v = setPlayerMax > 9999 ? 9999 : setPlayerMax;
            g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::None),
                                      std::memory_order_relaxed);
            g_playerMaxCaptured = false; // a later mode re-captures from here
            if (g_origDrinkerSetAlcoMax) {
                g_origDrinkerSetAlcoMax(handles.playerStatusComponent, v);
            } else {
                ApplyDrinkerAlcoholMaxUnclamped(handles.playerStatusComponent, v);
            }
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "玩家醉酒度上限已设为 %d", v);
            newStatus = buf;
        } else {
            newStatus = "未找到玩家对局对象（请先进入酒局战斗）";
        }
    }

    const int32_t setBossAlc = g_cfg.reqSetBossAlcohol.exchange(-1, std::memory_order_acq_rel);
    if (setBossAlc >= 0) {
        if (handles.bossStatusComponent) {
            int32_t v = setBossAlc > 9999 ? 9999 : setBossAlc;
            g_cfg.lockBossDrunk666.store(false, std::memory_order_relaxed); // stop the 666 pin
            g_fnDrinkerSetCurrentAlco(handles.bossStatusComponent, v, 1);
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Boss 醉酒度已设为 %d", v);
            newStatus = buf;
        } else {
            newStatus = "未找到 Boss 对局对象（请先进入酒局战斗）";
        }
    }

    const int32_t setBossMax = g_cfg.reqSetBossMax.exchange(-1, std::memory_order_acq_rel);
    if (setBossMax >= 0) {
        if (handles.bossStatusComponent) {
            int32_t v = setBossMax > 9999 ? 9999 : setBossMax;
            g_cfg.lockBossDrunk666.store(false, std::memory_order_relaxed);
            if (g_origDrinkerSetAlcoMax) {
                g_origDrinkerSetAlcoMax(handles.bossStatusComponent, v);
            } else {
                ApplyDrinkerAlcoholMaxUnclamped(handles.bossStatusComponent, v);
            }
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Boss 醉酒度上限已设为 %d", v);
            newStatus = buf;
        } else {
            newStatus = "未找到 Boss 对局对象（请先进入酒局战斗）";
        }
    }

    const int32_t setCoinVal = g_cfg.reqSetCoin.exchange(-1, std::memory_order_acq_rel);
    if (setCoinVal >= 0) {
        if (handles.playerProgressSubsystem) {
            const auto progAddr = reinterpret_cast<uintptr_t>(handles.playerProgressSubsystem);
            const int32_t cap = ReadMaxCoins(handles.playerProgressSubsystem);
            int32_t v = setCoinVal;
            if (cap > 0 && v > cap) v = cap;
            if (v < 0) v = 0;
            ue5::WriteI32(progAddr + offsets::player_progress::kCoin, v);
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "硬币已设为 %d", v);
            newStatus = buf;
        } else {
            newStatus = "未找到存档子系统（仍在加载存档）";
        }
    }

    // Publish fresh snapshot for the render thread
    LiveSnapshot snap{};
    snap.buildValid     = g_build.fingerprintOk;
    snap.hooksInstalled = g_hooksInstalled || (g_origDrinkerSetAlcoMax != nullptr);
    snap.speedHackReady = g_speedHackReady;
    snap.timeDateStamp  = g_build.timeDateStamp;
    snap.sizeOfImage    = g_build.sizeOfImage;

    if (handles.playerProgressSubsystem) {
        const auto progAddr = reinterpret_cast<uintptr_t>(handles.playerProgressSubsystem);
        snap.hasProgress = true;
        snap.coins       = ue5::ReadI32(progAddr + offsets::player_progress::kCoin);
        snap.maxCoins    = ReadMaxCoins(handles.playerProgressSubsystem);
    }

    if (handles.playerStatusComponent) {
        const auto addr = reinterpret_cast<uintptr_t>(handles.playerStatusComponent);
        snap.hasPlayerStatus  = true;
        snap.playerAlcohol    = ue5::ReadI32(addr + offsets::drinker_status::kCurrentAlcohol);
        snap.playerAlcoholMax = ue5::ReadI32(addr + offsets::drinker_status::kAlcoholMax);
        snap.playerBusted     = (*reinterpret_cast<const uint8_t*>(addr + offsets::drinker_status::kIsBusted)) != 0;
    }

    if (handles.bossStatusComponent) {
        const auto addr = reinterpret_cast<uintptr_t>(handles.bossStatusComponent);
        snap.hasBossStatus  = true;
        snap.bossAlcohol    = ue5::ReadI32(addr + offsets::drinker_status::kCurrentAlcohol);
        snap.bossAlcoholMax = ue5::ReadI32(addr + offsets::drinker_status::kAlcoholMax);
        snap.bossBusted     = (*reinterpret_cast<const uint8_t*>(addr + offsets::drinker_status::kIsBusted)) != 0;
    }

    // Cup census: every live glass that holds a drink, refreshed at ~4 Hz so a
    // mid-round shuffle of the cups is picked up quickly.
    if (g_cfg.showGlassEsp.load(std::memory_order_relaxed)) {
        if (g_drinkerScanCooldown <= 0) {
            scan::ScanGlasses(g_build.moduleBase, g_glasses);
            g_drinkerScanCooldown = 10;
        } else {
            --g_drinkerScanCooldown;
        }
    } else {
        g_glasses.clear();
        g_drinkerScanCooldown = 0;
    }
    snap.glasses = g_glasses;

    // Cup score writes from the custom panel. Applied against the freshly scanned
    // row list, so "杯1" means the left-most cup the player currently sees.
    for (int i = 0; i < 3; ++i) {
        if (!g_cfg.reqSetGlassScorePending[i].exchange(false, std::memory_order_acq_rel)) {
            continue;
        }
        const int32_t v = g_cfg.reqSetGlassScoreValue[i].load(std::memory_order_relaxed);
        if (static_cast<size_t>(i) >= g_glasses.size() || !g_glasses[i].drinkData) {
            newStatus = "场上没有该杯，分数未写入";
            continue;
        }
        ue5::WriteI32(reinterpret_cast<uintptr_t>(g_glasses[i].drinkData) + offsets::drink_data::kScore, v);
        g_glasses[i].score = v;
        snap.glasses = g_glasses;
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "杯%d 分数已设为 %d", i + 1, v);
        newStatus = buf;
    }

    // Log the row order whenever it changes, so a mirrored axis can be identified
    // afterwards without guessing (lateral sign + score per row).
    {
        std::string sig;
        for (const auto& g : g_glasses) {
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "%.0f:%d/", g.hasLateral ? g.lateral : 0.0, g.score);
            sig += buf;
        }
        if (sig != g_lastGlassSig) {
            g_lastGlassSig = sig;
            if (g_glasses.empty()) {
                LogLine("[WineGod] cups: none");
            } else {
                std::string line = "[WineGod] cups L->R:";
                for (const auto& g : g_glasses) {
                    char buf[64]{};
                    std::snprintf(buf, sizeof(buf), "  lateral=%.1f score=%d proof=%d",
                                  g.hasLateral ? g.lateral : 0.0, g.score, g.proof);
                    line += buf;
                }
                LogLine(line);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_snapMutex);
        if (newStatus.empty()) {
            snap.statusText = g_snapshot.statusText;
        } else {
            snap.statusText = std::move(newStatus);
        }
        g_snapshot = std::move(snap);
    }
}

PlayerMaxMode GetPlayerMaxMode() noexcept {
    return static_cast<PlayerMaxMode>(g_cfg.playerMaxMode.load(std::memory_order_relaxed));
}

void SetInfiniteCoin(bool enabled) {
    g_cfg.infiniteCoin.store(enabled, std::memory_order_relaxed);
    if (enabled) {
        g_cfg.reqApplyCoinNow.store(true, std::memory_order_release);
    } else {
        UpdateStatusMessage("无限硬币已关闭");
    }
}

void SetSuperIcicle(bool enabled) {
    if (enabled) {
        g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::SuperIcicle), std::memory_order_relaxed);
    } else if (GetPlayerMaxMode() == PlayerMaxMode::SuperIcicle) {
        g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::None), std::memory_order_relaxed);
    }
    g_cfg.reqSyncPlayerMaxNow.store(true, std::memory_order_release);
}

void SetThousandCups(bool enabled) {
    if (enabled) {
        g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::ThousandCups), std::memory_order_relaxed);
    } else if (GetPlayerMaxMode() == PlayerMaxMode::ThousandCups) {
        g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::None), std::memory_order_relaxed);
    }
    g_cfg.reqSyncPlayerMaxNow.store(true, std::memory_order_release);
}

void ResetPlayerMaxMode() {
    g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::None), std::memory_order_relaxed);
    g_cfg.reqSyncPlayerMaxNow.store(true, std::memory_order_release);
}

void SetLockBossDrunk666(bool enabled) {
    g_cfg.lockBossDrunk666.store(enabled, std::memory_order_relaxed);
    if (enabled) {
        g_cfg.reqKnockoutBossNow.store(true, std::memory_order_release);
    } else {
        UpdateStatusMessage("已取消锁定 Boss 醉酒度");
    }
}

void ToggleInfiniteCoin() {
    SetInfiniteCoin(!g_cfg.infiniteCoin.load(std::memory_order_relaxed));
}

void ToggleSuperIcicle() {
    SetSuperIcicle(GetPlayerMaxMode() != PlayerMaxMode::SuperIcicle);
}

void ToggleThousandCups() {
    SetThousandCups(GetPlayerMaxMode() != PlayerMaxMode::ThousandCups);
}

void TriggerKnockoutBoss666() {
    g_cfg.reqKnockoutBossNow.store(true, std::memory_order_release);
}

void TriggerMjMode() {
    g_cfg.lockBossDrunk666.store(false, std::memory_order_relaxed);
    g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::MjMode), std::memory_order_relaxed);
    g_cfg.reqApplyMjModeNow.store(true, std::memory_order_release);
}

void SetGameSpeed(float speed) {
    if (speed < 0.1f) speed = 0.1f;
    if (speed > 10.0f) speed = 10.0f;
    speedhack::SetSpeed(speed);
    g_cfg.gameSpeed.store(speed, std::memory_order_relaxed);
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "游戏倍速: %.2fx", speed);
    UpdateStatusMessage(buf);
}

float GetGameSpeed() {
    return speedhack::GetSpeed();
}

void CycleGameSpeed() {
    static const float kSteps[] = {1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 0.5f};
    const float cur = speedhack::GetSpeed();
    size_t next = 0;
    for (size_t i = 0; i < sizeof(kSteps) / sizeof(kSteps[0]); ++i) {
        if (kSteps[i] > cur + 0.001f) {
            next = i;
            break;
        }
    }
    SetGameSpeed(kSteps[next]);
}

void PlayerSoberUp() {
    g_cfg.reqSetPlayerAlcohol.store(0, std::memory_order_release);
}

// Negative input is meaningless here and -1 is the "no request" sentinel, so clamp.
static int32_t ClampRequest(int32_t value) noexcept {
    if (value < 0) return 0;
    if (value > 9999) return 9999;
    return value;
}

void RequestSetPlayerAlcohol(int32_t value) {
    g_cfg.reqSetPlayerAlcohol.store(ClampRequest(value), std::memory_order_release);
}

void RequestSetPlayerMax(int32_t value) {
    g_cfg.reqSetPlayerMax.store(ClampRequest(value), std::memory_order_release);
}

void RequestSetBossAlcohol(int32_t value) {
    g_cfg.reqSetBossAlcohol.store(ClampRequest(value), std::memory_order_release);
}

void RequestSetBossMax(int32_t value) {
    g_cfg.reqSetBossMax.store(ClampRequest(value), std::memory_order_release);
}

void RequestSetCoin(int32_t value) {
    g_cfg.reqSetCoin.store(value < 0 ? 0 : value, std::memory_order_release);
}

void RequestSetGlassScore(int row, int32_t score) {
    if (row < 0 || row >= 3) {
        return;
    }
    if (score < -9999) score = -9999;
    if (score > 9999) score = 9999;
    g_cfg.reqSetGlassScoreValue[row].store(score, std::memory_order_relaxed);
    g_cfg.reqSetGlassScorePending[row].store(true, std::memory_order_release);
}

bool IsGlassEspEnabled() noexcept {
    return g_cfg.showGlassEsp.load(std::memory_order_relaxed);
}

void SetGlassEsp(bool enabled) {
    g_cfg.showGlassEsp.store(enabled, std::memory_order_relaxed);
    UpdateStatusMessage(enabled ? "酒杯透视已开启" : "酒杯透视已关闭");
}

void ToggleGlassEsp() {
    SetGlassEsp(!IsGlassEspEnabled());
}

} // namespace winegod::cheats
