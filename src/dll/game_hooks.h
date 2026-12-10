#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "common/ue5_runtime.h"

namespace winegod::cheats {

enum class PlayerMaxMode : int32_t {
    None         = 0,
    SuperIcicle  = 1, // -1
    ThousandCups = 2, // 666
    MjMode       = 3, // 91
};

struct CheatConfig {
    std::atomic<bool>    infiniteCoin{false};
    std::atomic<int32_t> playerMaxMode{static_cast<int32_t>(PlayerMaxMode::None)};
    std::atomic<bool>    lockBossDrunk666{false};

    // Edge-triggered one-shot requests processed on Game Thread
    std::atomic<bool> reqApplyCoinNow{false};
    std::atomic<bool> reqSyncPlayerMaxNow{false};
    std::atomic<bool> reqKnockoutBossNow{false};
    std::atomic<bool> reqApplyMjModeNow{false};
};

struct LiveSnapshot {
    bool     buildValid = false;
    bool     hooksInstalled = false;
    uint32_t timeDateStamp = 0;
    uint32_t sizeOfImage = 0;

    bool    hasProgress = false;
    int32_t coins = 0;
    int32_t maxCoins = 0;

    bool    hasPlayerStatus = false;
    int32_t playerAlcohol = 0;
    int32_t playerAlcoholMax = 0;
    bool    playerBusted = false;

    bool    hasBossStatus = false;
    int32_t bossAlcohol = 0;
    int32_t bossAlcoholMax = 0;
    bool    bossBusted = false;

    std::string statusText;
};

CheatConfig& Config() noexcept;
LiveSnapshot GetSnapshot();

// Validates module fingerprint and installs MinHook detours (assumes MH_Initialize already ran).
// On build mismatch, returns true with hooks gated off so the overlay can still show diagnostics.
bool Initialize(const ue5::BuildInfo& buildInfo);

// Disables game hooks on process shutdown (leaves DLL loaded safely if called).
void Shutdown();

// Must run on the UE5 Game Thread (dispatched from hooked WndProc).
void OnGameThreadTick();

// Convenience UI/hotkey helpers (thread-safe, can be called from Render Thread or WndProc).
PlayerMaxMode GetPlayerMaxMode() noexcept;
void ToggleInfiniteCoin();
void ToggleSuperIcicle();
void ToggleThousandCups();
void TriggerKnockoutBoss666();
void TriggerMjMode();
void SetInfiniteCoin(bool enabled);
void SetSuperIcicle(bool enabled);
void SetThousandCups(bool enabled);
void SetLockBossDrunk666(bool enabled);
void ResetPlayerMaxMode();

} // namespace winegod::cheats
