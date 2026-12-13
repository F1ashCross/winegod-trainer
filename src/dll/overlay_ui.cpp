#include "dll/overlay_ui.h"

#include <Windows.h>
#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cstdio>

#include "dll/game_hooks.h"

namespace winegod::ui {

namespace {
std::atomic<bool> g_visible{true};
}

bool IsOverlayVisible() noexcept {
    return g_visible.load(std::memory_order_relaxed);
}

void ToggleOverlayVisible() noexcept {
    g_visible.store(!g_visible.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

void SetupStyleAndFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // Do not pollute game directory with imgui.ini

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding    = 8.0f;
    style.FrameRounding     = 5.0f;
    style.GrabRounding      = 4.0f;
    style.WindowBorderSize  = 1.0f;
    style.WindowPadding     = ImVec2(12.0f, 10.0f);
    style.ItemSpacing       = ImVec2(8.0f, 7.0f);

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg]       = ImVec4(0.08f, 0.08f, 0.11f, 0.88f);
    colors[ImGuiCol_TitleBg]        = ImVec4(0.16f, 0.10f, 0.22f, 0.94f);
    colors[ImGuiCol_TitleBgActive]  = ImVec4(0.32f, 0.14f, 0.42f, 0.96f);
    colors[ImGuiCol_Button]         = ImVec4(0.35f, 0.18f, 0.48f, 0.90f);
    colors[ImGuiCol_ButtonHovered]  = ImVec4(0.48f, 0.24f, 0.64f, 1.00f);
    colors[ImGuiCol_ButtonActive]   = ImVec4(0.58f, 0.28f, 0.76f, 1.00f);
    colors[ImGuiCol_CheckMark]      = ImVec4(0.95f, 0.72f, 0.25f, 1.00f);
    colors[ImGuiCol_FrameBg]        = ImVec4(0.18f, 0.18f, 0.24f, 0.90f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.26f, 0.22f, 0.34f, 1.00f);

    // Load Chinese font from Windows Fonts directory so CJK labels render crisply.
    const char* fontCandidates[] = {
        "C:\\Windows\\Fonts\\msyh.ttc",
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simhei.ttf",
        "C:\\Windows\\Fonts\\simsun.ttc",
    };
    bool loaded = false;
    for (const char* path : fontCandidates) {
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            if (io.Fonts->AddFontFromFileTTF(path, 17.0f, nullptr, io.Fonts->GetGlyphRangesChineseFull())) {
                loaded = true;
                break;
            }
        }
    }
    if (!loaded) {
        io.Fonts->AddFontDefault();
    }
}

void RenderOverlay(const char* backendName) {
    if (!IsOverlayVisible()) {
        return;
    }

    const cheats::LiveSnapshot snap = cheats::GetSnapshot();
    auto& cfg = cheats::Config();

    ImGui::SetNextWindowPos(ImVec2(24.0f, 24.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(350.0f, 0.0f), ImGuiCond_FirstUseEver);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
    bool open = true;
    if (!ImGui::Begin("酒鬼女神的酒诡 - 悬浮修改器 [INS 隐藏]###WineGodOverlay", &open, flags)) {
        ImGui::End();
        return;
    }
    if (!open) {
        g_visible.store(false, std::memory_order_relaxed);
    }

    if (!snap.buildValid) {
        ImGui::TextColored(
            ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
            "版本不匹配 (TS=0x%08X, Img=0x%08X)",
            snap.timeDateStamp, snap.sizeOfImage);
        ImGui::TextWrapped("检测到游戏二进制指纹与已验证构建不一致，已锁定修改功能以防崩溃。");
        ImGui::End();
        return;
    }

    // Live status telemetry
    ImGui::TextDisabled("渲染后端: %s  |  快捷键: INS / F1~F8", backendName ? backendName : "DXGI");
    ImGui::Separator();

    if (snap.hasProgress) {
        ImGui::Text("硬币: %d / %d", snap.coins, snap.maxCoins);
    } else {
        ImGui::TextDisabled("硬币: 等待读取存档子系统...");
    }

    // Glass ESP toggle + live cup list
    bool glassEsp = cheats::IsGlassEspEnabled();
    if (ImGui::Checkbox("[F8] 酒杯透视 (分数)", &glassEsp)) {
        cheats::SetGlassEsp(glassEsp);
    }
    if (glassEsp) {
        if (!snap.glasses.empty()) {
            ImGui::TextDisabled("场上 %d 杯（行序 = 屏幕左 -> 右）", static_cast<int>(snap.glasses.size()));
            int idx = 0;
            for (const auto& g : snap.glasses) {
                ++idx;
                ImGui::Text("杯%d", idx);
                ImGui::SameLine(56.0f);
                ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.30f, 1.0f), "%d 分", g.score);
                ImGui::SameLine(122.0f);
                ImGui::TextDisabled("%d°", g.proof);
                if (!g.hasLateral) {
                    ImGui::SameLine(170.0f);
                    ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.25f, 1.0f), "位置未知");
                }
            }
        } else {
            ImGui::TextDisabled("场上没有酒杯（不在查验界面）");
        }
    }

    if (snap.hasPlayerStatus || snap.hasBossStatus) {
        if (snap.hasPlayerStatus) {
            ImGui::Text("玩家醉酒度: %d / %d%s",
                        snap.playerAlcohol, snap.playerAlcoholMax,
                        snap.playerBusted ? " [已醉倒]" : "");
        }
        if (snap.hasBossStatus) {
            ImGui::Text("Boss 醉酒度: %d / %d%s",
                        snap.bossAlcohol, snap.bossAlcoholMax,
                        snap.bossBusted ? " [已醉倒]" : "");
        }
    } else {
        ImGui::TextDisabled("玩家醉酒度: 未在对局中");
        ImGui::TextDisabled("Boss 醉酒度: 未在对局中");
    }

    ImGui::Separator();

    // Feature 1: Infinite Coins
    bool infCoin = cfg.infiniteCoin.load(std::memory_order_relaxed);
    if (ImGui::Checkbox("[F1] 1. 无限硬币", &infCoin)) {
        cheats::SetInfiniteCoin(infCoin);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("立即拉满##coin")) {
        cfg.reqApplyCoinNow.store(true, std::memory_order_release);
    }

    // Feature 2: Super Icicle (Player AlcoholMax -> -1)
    const auto maxMode = cheats::GetPlayerMaxMode();
    bool icicle = (maxMode == cheats::PlayerMaxMode::SuperIcicle);
    if (ImGui::Checkbox("[F2] 2. 超级冰锥 (醉酒度上限 = -1)", &icicle)) {
        cheats::SetSuperIcicle(icicle);
    }

    // Feature 4: Thousand Cups (Player AlcoholMax -> 666)
    bool thousandCups = (maxMode == cheats::PlayerMaxMode::ThousandCups);
    if (ImGui::Checkbox("[F4] 4. 千杯不倒 (玩家醉酒上限 = 666)", &thousandCups)) {
        cheats::SetThousandCups(thousandCups);
    }

    // Feature 3: Knockout Drug (Boss CurrentAlcohol -> 666)
    if (ImGui::Button("[F3] 3. 蒙汗药 (Boss 醉酒度 -> 666)", ImVec2(-1.0f, 30.0f))) {
        cheats::TriggerKnockoutBoss666();
    }
    bool lockBoss = cfg.lockBossDrunk666.load(std::memory_order_relaxed);
    if (ImGui::Checkbox("持续锁定 Boss 醉酒度为 666", &lockBoss)) {
        cheats::SetLockBossDrunk666(lockBoss);
    }

    // Feature 5: MJ Mode (Player 67/91, Boss 67/78)
    if (ImGui::Button("[F5] 5. MJ形态 (玩家 67/91, Boss 67/78)", ImVec2(-1.0f, 30.0f))) {
        cheats::TriggerMjMode();
    }
    if (maxMode == cheats::PlayerMaxMode::MjMode) {
        if (ImGui::SmallButton("恢复玩家正常醉酒上限##mj_restore")) {
            cheats::ResetPlayerMaxMode();
        }
    }

    ImGui::Separator();

    // F7 sober-up (no panel, hotkey only)
    if (ImGui::SmallButton("[F7] 醒酒 (玩家醉酒度归零)")) {
        cheats::PlayerSoberUp();
    }

    ImGui::Separator();

    // Custom value panel: player / boss alcohol + caps, coins, cup scores
    static bool custPrevOpen = false;
    const bool custOpen = ImGui::CollapsingHeader("自定义数值 (玩家 / Boss / 硬币 / 酒杯分数)");
    const bool custReopened = custOpen && !custPrevOpen;
    custPrevOpen = custOpen;
    if (custOpen) {
        static int cPlyAlc = 0;
        static int cPlyMax = 10;
        static int cBossAlc = 0;
        static int cBossMax = 10;
        static int cCoinVal = 0;
        static int cGlassScore[3] = {0, 0, 0};

        if (custReopened || ImGui::SmallButton("读取当前数值##cust_sync")) {
            cPlyAlc = snap.playerAlcohol;
            cPlyMax = snap.playerAlcoholMax > 0 ? snap.playerAlcoholMax : cPlyMax;
            cBossAlc = snap.bossAlcohol;
            cBossMax = snap.bossAlcoholMax > 0 ? snap.bossAlcoholMax : cBossMax;
            cCoinVal = snap.coins;
            for (int i = 0; i < 3; ++i) {
                cGlassScore[i] = static_cast<int>(i) < static_cast<int>(snap.glasses.size())
                                     ? snap.glasses[static_cast<size_t>(i)].score
                                     : 0;
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("改完点「应用」，下一帧写入");

        ImGui::PushItemWidth(110.0f);
        ImGui::InputInt("玩家醉酒度##ply_alc", &cPlyAlc, 1, 10);
        ImGui::SameLine();
        if (ImGui::SmallButton("应用##ply_alc_apply")) {
            cheats::RequestSetPlayerAlcohol(cPlyAlc);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("当前 %d", snap.playerAlcohol);

        ImGui::InputInt("玩家醉酒度上限##ply_max", &cPlyMax, 1, 10);
        ImGui::SameLine();
        if (ImGui::SmallButton("应用##ply_max_apply")) {
            cheats::RequestSetPlayerMax(cPlyMax);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("当前 %d", snap.playerAlcoholMax);

        ImGui::InputInt("Boss 醉酒度##boss_alc", &cBossAlc, 1, 10);
        ImGui::SameLine();
        if (ImGui::SmallButton("应用##boss_alc_apply")) {
            cheats::RequestSetBossAlcohol(cBossAlc);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("当前 %d", snap.bossAlcohol);

        ImGui::InputInt("Boss 醉酒度上限##boss_max", &cBossMax, 1, 10);
        ImGui::SameLine();
        if (ImGui::SmallButton("应用##boss_max_apply")) {
            cheats::RequestSetBossMax(cBossMax);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("当前 %d", snap.bossAlcoholMax);

        ImGui::InputInt("硬币##coin_val", &cCoinVal, 10, 100);
        ImGui::SameLine();
        if (ImGui::SmallButton("应用##coin_val_apply")) {
            cheats::RequestSetCoin(cCoinVal);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("当前 %d / %d", snap.coins, snap.maxCoins);

        ImGui::Separator();
        if (snap.glasses.empty()) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.25f, 1.0f), "场上没有酒杯");
        }
        for (int i = 0; i < 3; ++i) {
            const bool present = static_cast<size_t>(i) < snap.glasses.size();
            char label[48]{};
            std::snprintf(label, sizeof(label), "杯%d 分数##glass%d", i + 1, i);
            char btn[48]{};
            std::snprintf(btn, sizeof(btn), "应用##glass%d_apply", i);
            ImGui::BeginDisabled(!present);
            ImGui::InputInt(label, &cGlassScore[i], 1, 10);
            ImGui::SameLine();
            if (ImGui::SmallButton(btn) && present) {
                cheats::RequestSetGlassScore(i, cGlassScore[i]);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (present) {
                const auto& g = snap.glasses[static_cast<size_t>(i)];
                ImGui::TextDisabled("当前 %d  (%d°)", g.score, g.proof);
            } else {
                ImGui::TextDisabled("场上无此杯");
            }
        }
        ImGui::PopItemWidth();
    }

    ImGui::Separator();

    // Feature 6: game speed (CE-style timer scaling)
    ImGui::Text("游戏倍速: %.2fx%s", cheats::GetGameSpeed(),
                snap.speedHackReady ? "" : "  [未启用]");
    const float kSpeeds[] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 5.0f};
    for (size_t i = 0; i < sizeof(kSpeeds) / sizeof(kSpeeds[0]); ++i) {
        if (i > 0) {
            ImGui::SameLine();
        }
        char label[16]{};
        std::snprintf(label, sizeof(label), "%.1fx##sp%zu", kSpeeds[i], i);
        const bool active = (cheats::GetGameSpeed() == kSpeeds[i]);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.88f, 0.58f, 0.16f, 0.95f));
        }
        if (ImGui::SmallButton(label)) {
            cheats::SetGameSpeed(kSpeeds[i]);
        }
        if (active) {
            ImGui::PopStyleColor();
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("[F6] 循环")) {
        cheats::CycleGameSpeed();
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.75f, 0.90f, 1.0f, 1.0f), "状态: %s",
                       snap.statusText.empty() ? "就绪" : snap.statusText.c_str());

    ImGui::End();
}

} // namespace winegod::ui
