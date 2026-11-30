# ScreencapAgent

MaaCore 的设备内截图代理，对应截图方式 `ScreencapAgent`。产物为 `resource/screencap_agent/agent.dex`，随资源一起分发。

## 工作方式

- 默认关闭。连接前调用 `AsstSetInstanceOption(handle, 7, "1")`（`ScreencapAgentEnabled`）允许使用代理，传 `"0"` 关闭；修改只在下次连接时生效，不切换当前连接的截图后端。关闭时不会推送、启动或测速代理，也不会为其创建监听端口。该设置独立于是否允许 Gzip，不会给代理数据叠加 Gzip 压缩。
- MaaCore 在启用代理并连接设备后把 `agent.dex` 推送到 `/data/local/tmp/`，用 `app_process` 拉起，不需要安装。
- 代理主动连回 MaaCore 监听的临时端口，此后请求与应答都走这条 TCP 连接，不经过 ADB。MaaCore 给出的宿主地址只是首选，代理会同时尝试设备邻居表里的其余地址，先完成双向认证的连接生效。协议版本 3 使用经 ADB 传入的两个独立 128 位凭据认证随机挑战；凭据不会在 TCP 上发送，成功握手后请求与帧数据均使用派生的方向会话密钥加密并认证，降低重放与中继窃听风险。
- 每次请求截一帧：由系统合成器把画面缩小到指定的短边尺寸后读回，按 16×16 的区块与上一帧比较，只回传发生变化的区块（BGR888，不压缩）；变化的区块超过 90% 时回传整幅画面，避免中等变化量提前切换整帧而增加传输延迟。
- Android 12L 优先通过系统隐藏接口直接映射截图的 `HardwareBuffer`，把有效像素按行读入复用数组，避免额外的软件位图分配与读回；接口不可用或映射失败时改用原来的 `Bitmap.copy`。其他支持版本保留原读回方式。
- macOS 宿主接收大负载时最多累计 64KiB 后再唤醒读取，尾块按剩余长度等待；握手和帧头等小消息使用低水位 1，减少碎包造成的回调与 CPU 开销。
- 连接断开，或 5 分钟内没有请求时，代理自行退出；MaaCore 下次截图发现连接已断会尝试重新拉起，因此该次截图可能耗时更长。macOS 的原生 POSIX 进程句柄释放时会等待回收子进程，忽略正常终止信号的进程会在限时后被强制结束。
- 截图耗时通过帧头回传，由宿主记录慢帧；设备端截图与读回路径不逐帧写 shell 日志，避免输出无人读取而产生背压。未捕获异常仍会在退出前向 shell 输出堆栈；宿主在代理未连接回来时读取 shell 输出辅助排查。

协议细节见 [Agent.java](src/plus/maa/screencap/Agent.java) 顶部注释，宿主侧实现见 `src/MaaCore/Controller/ScreencapAgent.cpp`。

## 适用范围

仅支持 macOS 宿主；实例选项、配置和宿主后端均只在 macOS 构建中提供。非 macOS 宿主调用 `AsstSetInstanceOption(handle, 7, ...)` 会返回 false，不会推送、启动或测速代理。设备端依赖 `SurfaceControl.captureDisplay(DisplayCaptureArgs)`，仅 Android 12 ~ 13（API 31 ~ 33）可用，目前只在 Android 12L 上实测过。其余 Android 版本上 MaaCore 不会拉起代理，直接使用 ADB 截图。

## 构建

需要 JDK 11+ 与 Android SDK（`platforms`、`build-tools` 各至少一个版本），SDK 位置取自 `ANDROID_HOME` 或 `ANDROID_SDK_ROOT`。

```sh
./build.sh
```

修改协议时须同步更新 `Agent.java` 与 `ScreencapAgent.cpp` 两侧，并重新构建、提交 `agent.dex`。

## 回归测试

在 macOS 构建 Debug MaaCore（开启 `CMAKE_EXPORT_COMPILE_COMMANDS`）并运行上述代理构建脚本后，从仓库根目录执行：

```sh
python3 tools/ScreencapAgent/tests/run_tests.py
```

测试直接链接 Debug MaaCore，检查代理认证、连续截图、SDK 范围、重新测速后的旋转与分辨率检测，以及已退出、正常终止和忽略 SIGTERM 的 POSIX 子进程回收；JVM 测试检查凭据解析、错误凭据、旧版协议和候选宿主竞争。记录层还检查篡改与重放拒绝，并使用 JDK 密码库和生产 C++/Java 两端交叉验证，不需要 Android 设备。可用 `--build-dir` 指定其他构建目录。

已有 Android 12 ~ 13 设备时，可运行仅连接、截图的烟测；它不会执行任务或发送点击。两种 ADB 路径分别运行，并要求测速实际选中代理：

```sh
python3 tools/ScreencapAgent/tests/device_smoke.py --adb <adb路径> --address <设备地址> --mode native
python3 tools/ScreencapAgent/tests/device_smoke.py --adb <adb路径> --address <设备地址> --mode adblite
```

默认连续截图 100 次，使用 Debug MaaCore；结果和内核日志保留在构建目录的 `screencap-*` 子目录中。
