# ComputerUsageGuardTests

电脑使用检测（定时任务执行前判断用户是否在用电脑）的零依赖控制台测试工程。

- 通过 `<Compile Include>` 直接链接编译 `src/MaaWpfGui/Utilities/ComputerUsage/*.cs` 生产源码，不引用 MaaWpfGui 工程，不依赖任何 NuGet 包，可离线构建与运行。
- 输出目录固定为 `build/computer-usage-test-output/`（见 `Directory.Build.props`），仅使用 Debug 构建。

## 运行

```powershell
& 'C:\Program Files\dotnet\dotnet.exe' run --project tools\ComputerUsageGuardTests\ComputerUsageGuardTests.csproj -c Debug
```

- 逐条输出 `[PASS]` / `[FAIL]`，末尾汇总 `Summary: N passed, M failed, K skipped` 与 `RESULT: PASSED/FAILED`；任一失败退出码为 `1`。
- 共 20 个用例：`Evaluate` 判定矩阵（禁用/最近输入/全屏/锁屏/检测失败/阈值钳制）、`ComputerUsageDetector` 注入与超时/异常 fail-closed、前景进程排除矩阵、WTS flags 矩阵与 `WTSINFOEXW` 原始布局回归（`SessionId@8`、`SessionState@12`、`SessionFlags@16`）、空闲秒数回绕算术，以及真实 Win32 探针与 `ComputerUsageDetector.Instance` 的只读冒烟（真实空闲值会与独立的 `GetLastInputInfo` 读数交叉校验）。用例 15、16、19 不会修改系统状态或发送输入。
