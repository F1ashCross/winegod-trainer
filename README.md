# WineGodTrainer（《酒鬼女神的酒诡》游戏内悬浮修改器）

面向 Steam 单机游戏 **PUKEY GODDESS SHOT TRICK**（`PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe`，UE 5.8.4 `++UE5+Release-5.8-CL-58902052`）的内部 DLL 悬浮修改器（Dear ImGui + MinHook，自动兼容 D3D11 / D3D12）及配套注入器。

## 功能

1. **无限硬币**（快捷键 `F1` / 悬浮窗勾选）：将硬币拉满至游戏配置上限（`MaxCoins`，当前版本为 `999`），并在每个游戏线程帧持续补回，抵消消耗。
2. **超级冰锥：醉酒度上限 = -1**（快捷键 `F2` / 悬浮窗勾选）：Hook `UBCS_DrinkerStatusComponent::SetAlcoholMax` 绕过游戏原有的 `< 0 -> 0` 钳位，并把玩家状态组件上限逐帧锁定为 `-1`、重算百分比并广播 UI 更新委托；取消勾选后恢复进入前的正常上限。
3. **蒙汗药：Boss 醉酒度 = 666**（快捷键 `F3` / 悬浮窗按钮，可选持续锁定）：在游戏主线程调用 `UBCS_DrinkerStatusComponent::SetCurrentAlcohol(bossStatus, 666, true)`，直接把 Boss（`ABCS_Drinker_Bartender`）当前醉酒度设为 `666` 并刷新 UI 状态。
4. **千杯不倒：玩家醉酒度上限 = 666**（快捷键 `F4` / 悬浮窗勾选）：通过 `SetAlcoholMax` Hook 绕过游戏配置上限 `MaxAlcoholMax = 99`，将玩家醉酒度上限锁定为 `666` 并刷新 UI；取消勾选自动恢复正常上限。
5. **MJ形态：玩家 67/91、Boss 67/78**（快捷键 `F5` / 悬浮窗按钮）：一键将玩家醉酒度与上限设为 `67 / 91`，将 Boss 醉酒度与上限设为 `67 / 78`（先设上限再设当前值以保证百分比与醉酒状态同步），并自动解除 Boss 666 锁定。
6. **游戏倍速**（快捷键 `F6` 循环 / 悬浮窗 `0.5x~5x` 按钮）：CE 式计时器缩放——MinHook 挂 `QueryPerformanceCounter` / `GetTickCount64` / `timeGetTime`，用虚拟时间轴按倍率返回，改速度时自动重定基准，时间不会回跳；不依赖任何游戏内存字段，游戏更新也不易失效。
7. **醒酒**（快捷键 `F7` / 悬浮窗按钮）：把玩家当前醉酒度归零。
7.1 **自定义数值**（悬浮窗「自定义数值 (玩家 / Boss / 硬币)」折叠面板）：玩家醉酒度、玩家醉酒度上限、Boss 醉酒度、Boss 醉酒度上限、硬币五个输入框，改完点「应用」，由下一帧游戏线程写入（醉酒度走 `SetCurrentAlcohol`，上限走原生 `SetAlcoholMax`，硬币直接写存档子系统 `+0x238`）。写入时自动解除冲突的锁定（设上限会退出超级冰锥/千杯/MJ，写 Boss 数值会关掉蒙汗药的 666 锁定），避免下一帧又被覆盖。范围 0~9999，硬币按 `MaxCoins` 上限夹取。
8. **酒杯透视**（快捷键 `F8` 开关 / 悬浮窗勾选框）：遍历 `GUObjectArray`，按 `UStruct::SuperStruct` 继承链找出场上所有 `ABCS_Glass` 的蓝图子类实例，读取每只杯子挂的 `UBCS_DrinkDataAsset`，显示该杯的**分数**（游戏「查验」揭示的值，`+0x4C`）与**度数**（`+0x34`）。列表**按杯子的实际摆位排序**：根组件 `+0x110` 的 double 是同一排杯子之间唯一变化的坐标（同排的 `+0x108` 深度与 `+0x118` 高度恒定），按它升序即得屏幕左→右顺序（已在本机实测确认方向正确）。约 4Hz 刷新（杯子在对局中被挪动时会跟着更新），关闭开关时完全停止扫描；全部读取经 SEH 保护，异常指针不写入、不崩溃。
9. **游戏内悬浮屏**（快捷键 `INSERT` 显隐）：直接渲染在游戏 DXGI 帧缓冲内，支持全屏/无边框/窗口模式，内置中文系统字体与实时数值状态显示。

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
5. 快捷键一览：`INS` 显隐 | `F1` 无限硬币 | `F2` 超级冰锥 | `F3` 蒙汗药 | `F4` 千杯不倒 | `F5` MJ形态 | `F6` 循环倍速 | `F7` 玩家醒酒 | `F8` 酒杯透视开关。

## 构建指纹校验

DLL 启动时会校验目标主模块的 PE `TimeDateStamp`（`0xE5534AB5`）与 `SizeOfImage`（`0x093E0000`）。如游戏后续更新导致指纹不匹配，所有游戏内存 Hook 会自动禁用并在悬浮窗给出红色提示。
