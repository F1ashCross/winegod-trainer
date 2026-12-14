#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "common/ue5_runtime.h"
#include "dll/object_scan.h"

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
    std::atomic<float>   gameSpeed{1.0f};
    std::atomic<bool>    showGlassEsp{true};

    // Edge-triggered one-shot requests processed on Game Thread
    std::atomic<bool> reqApplyCoinNow{false};
    std::atomic<bool> reqSyncPlayerMaxNow{false};
    std::atomic<bool> reqKnockoutBossNow{false};
    std::atomic<bool> reqApplyMjModeNow{false};

    // Edge-triggered single value writes (-1 = no pending request)
    std::atomic<int32_t> reqSetPlayerAlcohol{-1};
    std::atomic<int32_t> reqSetPlayerMax{-1};
    std::atomic<int32_t> reqSetBossAlcohol{-1};
    std::atomic<int32_t> reqSetBossMax{-1};
    std::atomic<int32_t> reqSetCoin{-1};

    // Cup score writes: score can legitimately be negative, so a separate pending
    // flag is used instead of a -1 sentinel.
    std::atomic<bool>    reqSetGlassScorePending[3]{};
    std::atomic<int32_t> reqSetGlassScoreValue[3]{};
};

struct LiveSnapshot {
    bool     buildValid = false;
    bool     hooksInstalled = false;
    bool     speedHackReady = false;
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

    // Live cups on the board and the drink each one holds
    std::vector<scan::GlassInfo> glasses;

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

// Game speed (CE-style time scaling). Safe to call from any thread.
void SetGameSpeed(float speed);
float GetGameSpeed();
void CycleGameSpeed();

// Custom value writes (applied on the next Game Thread tick).
void PlayerSoberUp(); // player Alcohol -> 0
void RequestSetPlayerAlcohol(int32_t value);
void RequestSetPlayerMax(int32_t value);
void RequestSetBossAlcohol(int32_t value);
void RequestSetBossMax(int32_t value);
void RequestSetCoin(int32_t value);
// Rewrites the score (查验 value) of the cup currently shown in row `row` (0..2).
void RequestSetGlassScore(int row, int32_t score);

// Glass ESP (score / proof of every cup on the board).
bool IsGlassEspEnabled() noexcept;
void SetGlassEsp(bool enabled);
void ToggleGlassEsp();

} // namespace winegod::cheats
