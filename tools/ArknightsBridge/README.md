# 方舟直连（实验性）

方舟直连让 Mac 版 MAA 通过已有的 `MacPlayTools` 协议操作从 Mac App Store 安装的国服《明日方舟》。游戏、方舟直连和 MAA 在同一台 Mac 上运行。游戏通过 App Store 更新。

适用于 Apple 芯片、macOS 14 及以上版本，当前仅识别国服 iOS 客户端 `com.hypergryph.arknights`。请使用 [MAA 的 macOS 安装包](https://github.com/MaaAssistantArknights/MaaAssistantArknights/releases) 和 [国服《明日方舟》](https://apps.apple.com/cn/app/id1454663939)。

## 构建

安装 Xcode 命令行工具后，在 MAA 源码仓库根目录运行以下命令。只需构建这个工具，MAA 可以直接使用发布版。

```bash
bash tools/ArknightsBridge/build.sh
open build/ArknightsBridge/方舟直连.app
```

单独下载本目录时，在包含 `build.sh` 的目录执行 `bash build.sh`，打开相同的输出路径。构建脚本默认使用 Debug 配置，从 GitHub 下载指定版本的依赖并检查 SHA-256，然后在本机签名。可用 `BRIDGE_BUILD_DIR` 和 `BRIDGE_OUTPUT_DIR` 分别指定缓存和输出目录。

## 首次使用

1. 手动打开游戏，进入主界面。保留一个横向游戏窗口，放在当前桌面。
2. 打开方舟直连，按提示授予它屏幕录制和辅助功能权限。前者用于截取游戏窗口，后者用于发送手势。若 macOS 提示重新打开应用，请重启方舟直连。
3. 点击 ｢获取预览｣。如果预览里出现标题栏或黑边，调整相应的裁剪边距，保留完整游戏画面。边距使用 macOS 窗口坐标中的点。游戏区域应尽量接近 16∶9。
4. 点击 ｢启动连接｣，等到出现 ｢等待 MAA 连接｣。在 MAA 的 ｢设置｣ 中填写下表各项。

| 位置 | 选项 | 值 |
| --- | --- | --- |
| 游戏设置 | 客户端类型 | 官服 |
| 连接设置 | 触控模式 | `MacPlayTools` |
| 连接设置 | 连接地址 | `127.0.0.1:17179` |
| 连接设置 | 截图模式 | 优化加速模式 |

在 MAA 的 ｢一键长草｣ → ｢开始唤醒｣ 中取消勾选 ｢自动启动客户端｣，同时取消勾选 ｢关闭游戏｣ 任务。游戏的启动和退出由用户操作。

进入 MAA 的 ｢实用工具｣ → ｢分辨率指南｣，点击 ｢测试｣。确认显示 ｢成功！｣、截图尺寸为 1280 × 720，且截图与当前游戏画面一致。测试连接在取图后会断开，方舟直连将继续等待下一次连接。

以后每次使用时，先打开游戏，在方舟直连中预览并启动连接，再运行 MAA 任务。结束时先停止 MAA 任务，再在方舟直连中点击 ｢停止连接｣。

## 检查点击和拖动

在游戏中手动打开仓库的 ｢全部｣ 页，然后在 MAA 的 ｢实用工具｣ → ｢仓库材料｣ 中点击开始。观察游戏是否切到 ｢养成材料｣ 并横向翻页。仓库里有多页物品时，MAA 应能陆续显示不同页的识别结果。这个测试只读取材料列表。

## 常见问题

- **找不到游戏窗口**　检查游戏版本、屏幕录制权限和窗口状态。游戏窗口应保持在当前桌面，宽度至少为 600 点，高度至少为 300 点。
- **连接失败**　确认方舟直连正在等待连接，地址为 `127.0.0.1:17179`，截图模式为 ｢优化加速模式｣。选择 ｢系统屏幕捕捉｣ 会让 MAA 自行寻找 PlayCover 窗口。更正设置后重新启动连接。如果原来的任务仍持有旧连接，请先退出并重新打开 MAA。
- **点击偏移或画面变形**　先停止连接，将窗口调整到接近 16∶9，重新预览并核对裁剪边距。预览和输入共用同一个裁剪区域，输出为固定的 1280 × 720。窗口最小化、切换桌面或移动到另一台显示器都可能影响截图。
- **能截图但没有操作**　在 ｢系统设置｣ → ｢隐私与安全性｣ → ｢辅助功能｣ 检查方舟直连的授权。重新构建应用后，系统可能要求重新授权。

## 实现与验证范围

方舟直连只监听本机回环地址，按进程和 TCP 端口检查连接来源，一次服务一个 Mac 版 MAA 客户端。它按请求使用 ScreenCaptureKit 截取指定窗口，通过 [PlayToolsController](../../src/MaaCore/Controller/PlayToolsController.cpp) 使用的协议传递画面和触控指令。手势由 MaaFramework 的 macOS 控制器发送。断开连接时会尝试释放正在进行的手势。

在 macOS 26.5.1、MAA v6.23.4 和国服客户端 2.8.01 上，已验证分辨率测试、开始唤醒与仓库材料横向翻页。当前手势仅支持单触点，使用了 macOS 私有接口。系统更新可能影响手势投递。战斗中的干员落点、朝向选择及长时间运行稳定性仍待验证。详见 [MaaFramework 手势控制的已知限制](https://github.com/MaaXYZ/MaaFramework/pull/1558)。

构建脚本动态链接 [MaaFramework v6.1.0-rc.1](https://github.com/MaaXYZ/MaaFramework/tree/v6.1.0-rc.1) 的控制器及其随附的 OpenCV 运行库，从 [MaaDeps v3.0.2](https://github.com/MaaXYZ/MaaDeps/releases/tag/v3.0.2) 获取 OpenCV 头文件。应用包的 `Contents/Resources/Licenses` 目录包含 MaaFramework 的 LGPL v3、GPL v3 和 OpenCV 许可文本。
