# WineGodTrainer（《酒鬼女神的酒诡》游戏内悬浮修改器）

面向 Steam 单机游戏 **PUKEY GODDESS SHOT TRICK**（`PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe`，UE 5.8.4 `++UE5+Release-5.8-CL-58902052`）的内部 DLL 悬浮修改器（Dear ImGui + MinHook，自动兼容 D3D11 / D3D12）及配套注入器。

## 功能

1. **无限硬币**（快捷键 `F1` / 悬浮窗勾选）：将硬币拉满至游戏配置上限（`MaxCoins`），并拦截 `UBCS_PlayerProgressSubsystem::SetCoinInternal` 防止消耗。
2. **超级冰锥：醉酒度上限 = -1**（快捷键 `F2` / 悬浮窗勾选）：Hook `UBCS_PlayerProgressSubsystem::GetAlcoholMax` 与 `UBCS_DrinkerStatusComponent::SetAlcoholMax` 绕过游戏原有的 `< 0 -> 0` 钳位，将玩家醉酒度上限设为 `-1` 并广播 UI 更新委托；取消勾选后自动恢复正常上限。
3. **蒙汗药：Boss 醉酒度 = 666**（快捷键 `F3` / 悬浮窗按钮，可选持续锁定）：在游戏主线程调用 `UBCS_DrinkerStatusComponent::SetCurrentAlcohol(bossStatus, 666, true)`，直接把 Boss（`ABCS_Drinker_Bartender`）当前醉酒度设为 `666` 并刷新 UI 状态。
4. **千杯不倒：玩家醉酒度上限 = 666**（快捷键 `F4` / 悬浮窗勾选）：通过 `GetAlcoholMax` / `SetAlcoholMax` Hook 绕过游戏配置上限 `MaxAlcoholMax = 99`，将玩家醉酒度上限锁定为 `666` 并刷新 UI；取消勾选自动恢复正常上限。
5. **MJ形态：玩家 67/91、Boss 67/78**（快捷键 `F5` / 悬浮窗按钮）：一键将玩家醉酒度与上限设为 `67 / 91`，将 Boss 醉酒度与上限设为 `67 / 78`（先设上限再设当前值以保证百分比与醉酒状态同步），并自动解除 Boss 666 锁定。
6. **游戏内悬浮屏**（快捷键 `INSERT` 显隐）：直接渲染在游戏 DXGI 帧缓冲内，支持全屏/无边框/窗口模式，内置中文系统字体与实时数值状态显示。

## 构建环境与命令

- 编译器：MSVC 19.42（Visual Studio 2022, x64, C++20）
- 依赖（CMake FetchContent 固定标签）：
  - Dear ImGui `v1.91.8`
  - MinHook `v1.3.3`

```bat
:: 在 x64 Native Tools Command Prompt for VS 2022 中执行
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
```

产物位于 `build\bin\`：
- `build\bin\WineGodOverlay.dll`
- `build\bin\WineGodInjector.exe`

## 使用方法

1. 启动游戏《酒鬼女神的酒诡》。
2. 从 GitHub Releases 下载并解压 `WineGodTrainer-v1.0.0-win64.zip`（或使用自行编译的 `build\bin\`），确保 `WineGodInjector.exe` 与 `WineGodOverlay.dll` 位于同一目录。
3. 运行 `WineGodInjector.exe`（自动查找 `PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe` 并注入 `WineGodOverlay.dll`）。
4. 进入游戏后悬浮屏默认显示，按 `INSERT` 可切换显示/隐藏；日志输出至同目录 `WineGodOverlay.log`。

## 构建指纹校验

DLL 启动时会校验目标主模块的 PE `TimeDateStamp`（`0x231E6451`）与 `SizeOfImage`（`0x093D9000`）。如游戏后续更新导致指纹不匹配，所有游戏内存 Hook 会自动禁用并在悬浮窗给出红色提示。
