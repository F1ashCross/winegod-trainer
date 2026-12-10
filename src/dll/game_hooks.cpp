#include "dll/game_hooks.h"

#include <Windows.h>
#include <MinHook.h>

#include <algorithm>
#include <mutex>

#include "common/offsets.h"

namespace winegod::cheats {

namespace {

using FnSetCoin                = void(__fastcall*)(void* self, int32_t newCoin);
using FnSetCoinInternal        = void(__fastcall*)(void* self, int32_t newCoin, uint8_t bNotify);
using FnGetAlcoholMax          = int32_t(__fastcall*)(void* self);
using FnRefreshAlcoholMax      = void(__fastcall*)(void* self);
using FnDrinkerSetAlcoholMax   = void(__fastcall*)(void* self, int32_t newMax);
using FnDrinkerSetCurrentAlco  = void(__fastcall*)(void* self, int32_t newAlcohol, uint8_t bUpdatePrev);
using FnWeakObjectPtrGet       = void*(__fastcall*)(const void* weakPtr);
using FnProcessMulticast       = void(__fastcall*)(const void* multicastDelegate, void* params);

CheatConfig g_cfg{};
ue5::BuildInfo g_build{};
bool g_hooksInstalled = false;

std::mutex g_snapMutex;
LiveSnapshot g_snapshot{};

FnSetCoin               g_fnSetCoin               = nullptr;
FnSetCoinInternal       g_origSetCoinInternal     = nullptr;
FnGetAlcoholMax         g_origGetAlcoholMax       = nullptr;
FnRefreshAlcoholMax     g_fnRefreshAlcoholMax     = nullptr;
FnDrinkerSetAlcoholMax  g_origDrinkerSetAlcoMax   = nullptr;
FnDrinkerSetCurrentAlco g_fnDrinkerSetCurrentAlco = nullptr;
FnWeakObjectPtrGet      g_fnWeakPtrGet            = nullptr;
FnProcessMulticast      g_fnProcessMulticast      = nullptr;

void* g_targetSetCoinInternal   = nullptr;
void* g_targetGetAlcoholMax     = nullptr;
void* g_targetDrinkerSetAlcoMax = nullptr;

constexpr int32_t kInfiniteCoinTarget  = 999999;
constexpr int32_t kSuperIcicleMaxValue = -1;
constexpr int32_t kThousandCupsMaxVal  = 666;
constexpr int32_t kKnockoutBossAlcohol = 666;
constexpr int32_t kMjCurrentAlcohol    = 67;
constexpr int32_t kMjPlayerAlcoholMax  = 91;
constexpr int32_t kMjBossAlcoholMax    = 78;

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

    // Broadcast OnUpdatedAlcoholMax(OwnerDrinker) identically to 0x4DA8B05..0x4DA8B26.
    if (g_fnWeakPtrGet && g_fnProcessMulticast) {
        void* ownerDrinker = g_fnWeakPtrGet(
            reinterpret_cast<const void*>(compAddr + offsets::drinker_status::kOwnerDrinkerWeakPtr));
        void* param = ownerDrinker;
        g_fnProcessMulticast(
            reinterpret_cast<const void*>(compAddr + offsets::drinker_status::kOnUpdatedAlcoholMaxDelegate),
            &param);
    }
}

void __fastcall DetourSetCoinInternal(void* self, int32_t newCoin, uint8_t bNotify) {
    if (g_cfg.infiniteCoin.load(std::memory_order_relaxed)) {
        if (newCoin < kInfiniteCoinTarget) {
            newCoin = kInfiniteCoinTarget;
        }
    }
    g_origSetCoinInternal(self, newCoin, bNotify);
}

int32_t __fastcall DetourGetAlcoholMax(void* self) {
    int32_t overrideVal = 0;
    if (TryGetPlayerMaxOverride(overrideVal)) {
        return overrideVal;
    }
    return g_origGetAlcoholMax(self);
}

void __fastcall DetourDrinkerSetAlcoholMax(void* self, int32_t newMax) {
    int32_t overrideVal = 0;
    if (TryGetPlayerMaxOverride(overrideVal) && IsPlayerDrinkerStatusComponent(self)) {
        ApplyDrinkerAlcoholMaxUnclamped(self, overrideVal);
        return;
    }
    g_origDrinkerSetAlcoMax(self, newMax);
}

int32_t ReadMaxCoins(void* playerProgress) noexcept {
    if (!ue5::IsCanonicalUserPtr(playerProgress)) {
        return kInfiniteCoinTarget;
    }
    const auto addr = reinterpret_cast<uintptr_t>(playerProgress);
    void* cfg = ue5::ReadPtr(addr + offsets::player_progress::kConfigAssetPtr);
    if (ue5::IsCanonicalUserPtr(cfg)) {
        const int32_t cap = ue5::ReadI32(
            reinterpret_cast<uintptr_t>(cfg) + offsets::player_progress::kConfigMaxCoins);
        if (cap > 0) {
            return cap;
        }
    }
    return kInfiniteCoinTarget;
}

void UpdateStatusMessage(const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_snapMutex);
    g_snapshot.statusText = msg;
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
    g_fnSetCoin               = reinterpret_cast<FnSetCoin>(base + offsets::kRvaPlayerProgressSetCoin);
    g_fnRefreshAlcoholMax     = reinterpret_cast<FnRefreshAlcoholMax>(base + offsets::kRvaPlayerProgressRefreshAlcoholMax);
    g_fnDrinkerSetCurrentAlco = reinterpret_cast<FnDrinkerSetCurrentAlco>(base + offsets::kRvaDrinkerStatusSetCurrentAlcohol);
    g_fnWeakPtrGet            = reinterpret_cast<FnWeakObjectPtrGet>(base + offsets::kRvaWeakObjectPtrGet);
    g_fnProcessMulticast      = reinterpret_cast<FnProcessMulticast>(base + offsets::kRvaProcessMulticastDelegate);

    g_targetSetCoinInternal   = reinterpret_cast<void*>(base + offsets::kRvaPlayerProgressSetCoinInternal);
    g_targetGetAlcoholMax     = reinterpret_cast<void*>(base + offsets::kRvaPlayerProgressGetAlcoholMax);
    g_targetDrinkerSetAlcoMax = reinterpret_cast<void*>(base + offsets::kRvaDrinkerStatusSetAlcoholMax);

    bool created1 = false, created2 = false, created3 = false;
    bool enabled1 = false, enabled2 = false, enabled3 = false;

    auto rollback = [&]() {
        if (enabled3) MH_DisableHook(g_targetDrinkerSetAlcoMax);
        if (enabled2) MH_DisableHook(g_targetGetAlcoholMax);
        if (enabled1) MH_DisableHook(g_targetSetCoinInternal);
        if (created3) MH_RemoveHook(g_targetDrinkerSetAlcoMax);
        if (created2) MH_RemoveHook(g_targetGetAlcoholMax);
        if (created1) MH_RemoveHook(g_targetSetCoinInternal);
        g_hooksInstalled = false;
    };

    if (MH_CreateHook(g_targetSetCoinInternal, &DetourSetCoinInternal,
                      reinterpret_cast<void**>(&g_origSetCoinInternal)) != MH_OK) {
        rollback();
        UpdateStatusMessage("安装 SetCoin Hook 失败");
        return false;
    }
    created1 = true;

    if (MH_CreateHook(g_targetGetAlcoholMax, &DetourGetAlcoholMax,
                      reinterpret_cast<void**>(&g_origGetAlcoholMax)) != MH_OK) {
        rollback();
        UpdateStatusMessage("安装 GetAlcoholMax Hook 失败");
        return false;
    }
    created2 = true;

    if (MH_CreateHook(g_targetDrinkerSetAlcoMax, &DetourDrinkerSetAlcoholMax,
                      reinterpret_cast<void**>(&g_origDrinkerSetAlcoMax)) != MH_OK) {
        rollback();
        UpdateStatusMessage("安装 DrinkerStatus::SetAlcoholMax Hook 失败");
        return false;
    }
    created3 = true;

    if (MH_EnableHook(g_targetSetCoinInternal) != MH_OK) {
        rollback();
        UpdateStatusMessage("启用 SetCoin Hook 失败");
        return false;
    }
    enabled1 = true;

    if (MH_EnableHook(g_targetGetAlcoholMax) != MH_OK) {
        rollback();
        UpdateStatusMessage("启用 GetAlcoholMax Hook 失败");
        return false;
    }
    enabled2 = true;

    if (MH_EnableHook(g_targetDrinkerSetAlcoMax) != MH_OK) {
        rollback();
        UpdateStatusMessage("启用 DrinkerStatus::SetAlcoholMax Hook 失败");
        return false;
    }
    enabled3 = true;

    g_hooksInstalled = true;
    {
        std::lock_guard<std::mutex> lock(g_snapMutex);
        g_snapshot.hooksInstalled = true;
        g_snapshot.statusText = "就绪（构建校验通过，Hook 已激活）";
    }
    return true;
}

void Shutdown() {
    g_cfg.infiniteCoin.store(false);
    g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::None));
    g_cfg.lockBossDrunk666.store(false);
    if (g_hooksInstalled) {
        MH_DisableHook(g_targetDrinkerSetAlcoMax);
        MH_DisableHook(g_targetGetAlcoholMax);
        MH_DisableHook(g_targetSetCoinInternal);
        g_hooksInstalled = false;
    }
}

void OnGameThreadTick() {
    if (!g_build.fingerprintOk || !g_hooksInstalled) {
        return;
    }

    const ue5::BacchusHandles handles = ue5::ResolveBacchusHandles(g_build.moduleBase);
    std::string newStatus;

    // 1. Infinite Coins
    const bool infCoin = g_cfg.infiniteCoin.load(std::memory_order_relaxed);
    const bool applyCoin = g_cfg.reqApplyCoinNow.exchange(false, std::memory_order_acq_rel);
    if (handles.playerProgressSubsystem && (infCoin || applyCoin)) {
        const auto progAddr = reinterpret_cast<uintptr_t>(handles.playerProgressSubsystem);
        const int32_t curCoins = ue5::ReadI32(progAddr + offsets::player_progress::kCoin);
        const int32_t capCoins = ReadMaxCoins(handles.playerProgressSubsystem);
        const int32_t desired  = std::min(kInfiniteCoinTarget, capCoins);
        if (curCoins < desired) {
            g_fnSetCoin(handles.playerProgressSubsystem, desired);
            if (applyCoin) {
                newStatus = "无限硬币已生效";
            }
        }
    }

    // 2. Player AlcoholMax override (Super Icicle = -1, Thousand Cups = 666, MJ Mode = 91)
    int32_t overrideMax = 0;
    const bool hasMaxOverride = TryGetPlayerMaxOverride(overrideMax);
    const bool syncMax = g_cfg.reqSyncPlayerMaxNow.exchange(false, std::memory_order_acq_rel);
    if (hasMaxOverride) {
        if (handles.playerProgressSubsystem) {
            const auto progAddr = reinterpret_cast<uintptr_t>(handles.playerProgressSubsystem);
            if (syncMax || ue5::ReadI32(progAddr + offsets::player_progress::kCachedAlcoholMax) != overrideMax) {
                g_fnRefreshAlcoholMax(handles.playerProgressSubsystem);
            }
        }
        if (handles.playerStatusComponent) {
            const auto compAddr = reinterpret_cast<uintptr_t>(handles.playerStatusComponent);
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
        int32_t restoredMax = 0;
        if (handles.playerProgressSubsystem) {
            g_fnRefreshAlcoholMax(handles.playerProgressSubsystem);
            restoredMax = g_origGetAlcoholMax(handles.playerProgressSubsystem);
        }
        if (handles.playerStatusComponent && restoredMax > 0) {
            g_origDrinkerSetAlcoMax(handles.playerStatusComponent, restoredMax);
        }
        newStatus = "已恢复玩家正常醉酒度上限";
    }

    // 3. MJ Mode (Player: 67 / 91, Boss: 67 / 78)
    // Set AlcoholMax BEFORE CurrentAlcohol so AlcoholPercent and DrinkerAlcoholState compute cleanly.
    const bool applyMj = g_cfg.reqApplyMjModeNow.exchange(false, std::memory_order_acq_rel);
    if (applyMj) {
        if (handles.playerProgressSubsystem) {
            g_fnRefreshAlcoholMax(handles.playerProgressSubsystem);
        }
        bool playerOk = false;
        bool bossOk = false;
        if (handles.playerStatusComponent) {
            ApplyDrinkerAlcoholMaxUnclamped(handles.playerStatusComponent, kMjPlayerAlcoholMax);
            g_fnDrinkerSetCurrentAlco(handles.playerStatusComponent, kMjCurrentAlcohol, 1);
            playerOk = true;
        }
        if (handles.bossStatusComponent) {
            g_origDrinkerSetAlcoMax(handles.bossStatusComponent, kMjBossAlcoholMax);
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

    // Publish fresh snapshot for the render thread
    LiveSnapshot snap{};
    snap.buildValid     = g_build.fingerprintOk;
    snap.hooksInstalled = g_hooksInstalled;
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
    // Disarm Boss 666 lock so it does not overwrite Boss alcohol 67.
    g_cfg.lockBossDrunk666.store(false, std::memory_order_relaxed);
    g_cfg.playerMaxMode.store(static_cast<int32_t>(PlayerMaxMode::MjMode), std::memory_order_relaxed);
    g_cfg.reqApplyMjModeNow.store(true, std::memory_order_release);
}

} // namespace winegod::cheats
