# ComputerUsageGuardTests

电脑使用检测（定时任务执行前判断用户是否在用电脑）的零依赖控制台测试工程。

- 直接以 `<Compile Include>` 链接编译 `src/MaaWpfGui/Utilities/ComputerUsage/*.cs` 生产源码，始终验证真实实现；新增或拆分源文件无需改 csproj。
- 不使用 xunit / NUnit / MSTest，不引用 MaaWpfGui 工程，不依赖任何 NuGet 包，可离线构建与运行。
- 输出目录固定为 `build/computer-usage-test-output/`（见 `Directory.Build.props`），避免与并行构建的 WPF 工程发生文件锁冲突；源码目录内不产生 `bin/`、`obj/`。
- 仅使用 Debug 构建（与仓库测试约定一致）。

## 运行

```powershell
& 'C:\Program Files\dotnet\dotnet.exe' run --project tools\ComputerUsageGuardTests\ComputerUsageGuardTests.csproj -c Debug
```

- 逐条输出 `[PASS]` / `[FAIL]` / `[SKIP]`，末尾汇总 `Summary: N passed, M failed, K skipped` 与 `RESULT: PASSED/FAILED`。
- 全部通过（含 SKIP）退出码为 `0`，任一失败退出码为 `1`。
- 用例 15、16、18 只读调用真实的 Win32 探针与 `ComputerUsageDetector.Instance`，不会修改系统状态、不发送输入。
- 用例 19 由当前进程派生一个自身子进程并创建 WinForms 无边框置顶全屏窗口，父进程在窗口成为前台后调用 `Win32ComputerUsageProbe.Capture()`，校验全屏应用检测结果，随后立即关闭子进程并恢复原前台窗口。

### 实机全屏用例（19）的安全性

- 默认在前台已是全屏窗口，或存在 `MAA*`、`MuMuPlayer`、`MuMuNxDevice`、`MuMuVMMHeadless`、`Nemu*` 进程时自动 SKIP，避免遮挡生产中的 MAA 或模拟器；`MuMuPlayerService` 服务进程不参与拦截。
- 需要实机验证时显式强制：`... run --project tools\ComputerUsageGuardTests\ComputerUsageGuardTests.csproj -c Debug -- --force-fullscreen`。
- 或主动跳过：`-- --no-fullscreen`，或设置环境变量 `COMPUTER_USAGE_GUARD_SKIP_FULLSCREEN=1`。
- 全屏窗口存活约 0.3 秒，内置 1 秒安全计时器到点自动关闭；父进程 `finally` 中通过 `WM_CLOSE` → 超时强杀清理子进程，并用 `AttachThreadInput` + `SetForegroundWindow` 恢复原前台窗口。
- 全程不发送任何键盘或鼠标输入，不锁屏、不休眠、不关机。
- 退出时输出清理后的前台窗口、探针快照，并断言测试进程的全屏应用不再被检测到、原前台窗口已恢复。

## 文件

- `Program.cs`：全部测试用例、断言辅助、Win32 前台窗口辅助函数，以及 `--fullscreen-window` 子进程窗体入口。
- `ComputerUsageGuardTests.csproj`：`net10.0-windows` 控制台工程，链接生产源码，开启 `TreatWarningsAsErrors`。
- `Directory.Build.props`：把 `bin/`、`obj/` 重定向到仓库的 `build/computer-usage-test-output/`。
- `app.manifest`：`asInvoker` 与 Windows 10/11 `supportedOS`；DPI 感知由代码中的 `Application.SetHighDpiMode(HighDpiMode.PerMonitorV2)` 设置（WinForms 分析器 WFO0003 要求清单中不写 DPI 设置）。

## 用例清单

1. `Evaluate`：功能关闭时恒为 `Disabled`，任何快照（含使用中、锁定、检测失败、null）都不拦截，阈值仍被钳制。
2. `Evaluate`：未达阈值（`idle < threshold * 60`）返回 `RecentInput` 并拦截，且优先于全屏应用。
3. `Evaluate`：达到/超过阈值且存在全屏应用（即使空闲一天）返回 `FullscreenApplication` 并拦截；`DiagnosticReason` 含进程名与标题。
4. `FullscreenApplication.DisplayName`：空白折叠、首尾裁剪、空标题回退进程名、超 80 字符截断加省略号。
5. `Evaluate`：达到/超过阈值且无全屏应用返回 `Idle`，不拦截。
6. `Evaluate`：`IsSessionLocked = true` 即使空闲 0 秒且有全屏应用也返回 `LockedSession`，不拦截。
7. `Evaluate`：检测失败兜底（null 快照、`FailureReason`、失败优先于锁定、空白 `FailureReason` 视为可靠、大空闲值不溢出）→ `DetectionFailed` 且 `ShouldIntercept = true`。
8. `Evaluate`：阈值钳制（`0/-1/int.MinValue → 1`，`61/999/int.MaxValue → 60`）及 59/60 秒、3599/3600 秒边界。
9. `Win32ComputerUsageProbe.IsExcludedProcessName`：`MAA*`、`MuMu*`、`Nemu*`（含大小写与 `.exe` 后缀）排除；`chrome`、`vlc`、`notepad`、`explorer`、`NotMAA` 等放行；null/空串/空白为 false；排除后经 `Evaluate` 得到 `Idle`。
10. `ComputerUsageDetector.CheckAsync(false, ...)`：不调用采集委托（含会抛异常的委托），阈值仍被钳制。
11. `ComputerUsageDetector` 注入假采集：`DefaultTimeout` 为 2 秒、null 委托抛 `ArgumentNullException`、正常路径依次返回 RecentInput/Idle/FullscreenApplication/FailureReason/null，采集调用次数正确。
12. 采集委托抛异常：fail closed 为 `DetectionFailed`，`FailureDetail` 为异常消息，快速返回不挂起。
13. 采集超时：按配置超时返回 `DetectionFailed`（`FailureDetail` 含 `probe timed out after 100 ms`），不等待慢采集结束，超时后检测器仍可正常使用。
14. `CheckAsync` 路径上的阈值钳制与边界。
15. 真实 `Win32ComputerUsageProbe.Capture()` 只读冒烟：非空、`FailureReason` 为空、`IdleSeconds >= 0`、未锁定、耗时远低于检测超时；打印真实快照与评估结果。
16. 真实 `ComputerUsageDetector.Instance.CheckAsync(true, 5)` 只读冒烟：不失败、`ShouldIntercept` 与 `Reason` 一致、耗时正常。
17. `Win32ComputerUsageProbe.InterpretWtsSessionFlags` 矩阵：`level == 1` 时 `flags == 0`（`WTS_SESSIONSTATE_LOCK`）→ `true`（已锁定）、`flags == 1`（`WTS_SESSIONSTATE_UNLOCK`）→ `false`（未锁定）、其他 flags（2、3、-1、`int.MaxValue`、`int.MinValue`）→ `null`（未知）；`level != 1`（0、2、3、`uint.MaxValue`）无论 flags 均为 `null`。
18. 真实 `Win32ComputerUsageProbe.TryGetWtsLockState` 只读冒烟：在当前未锁屏会话应返回 `true`、`isLocked == false`、`failure` 为 null/空，并打印实际返回值。
19. 真实全屏窗口实测：校验探针报告的进程名、PID、窗口标题与 `DisplayName`，并验证空闲一天时评估为 `FullscreenApplication` 且拦截；结束后校验探针不再报告该窗口、原前台窗口已恢复。
