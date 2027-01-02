---
order: 4
icon: mdi:plug
---

# 连接设置

## 自动检测

MAA 可以通过当前**正在运行的单个模拟器**自动检测并填充 ADB 路径、连接地址和连接配置。

截止至 MAA v6.16.8 支持自动检测的模拟器及连接地址如下：

- BlueStacks 5：`127.0.0.1:5555/5556/5565/5575/5585/5595/5554`
- MuMu 模拟器：`127.0.0.1:16384/16416/16448/16480/16512/16544/16576`
- 雷电模拟器 9：`emulator-5554/5556/5558/5560`、`127.0.0.1:5555/5557/5559/5561`
- 夜神模拟器：`127.0.0.1:62001/59865`
- 逍遥模拟器：`127.0.0.1:21503`
- 腾讯应用宝 (5.10.56.xx之后)：`127.0.0.1:5555`

若检测失败，请尝试使用 UAC 管理员权限启动 MAA 并再次检测。若仍失败，则请阅读下文手动设置，并参考上述列表进行反馈。

## ADB 路径

::: info 技术细节  
自动检测使用的是模拟器的 ADB，当自动检测出现问题时才需要手动设置。  
`强制替换 ADB` 会自动下载谷歌提供的 ADB 后自动填写路径。  
当环境变量中存在可用的 ADB 时，可直接填写 `adb`。  
:::

### 使用模拟器提供的 ADB

前往模拟器安装路径，Windows 可在模拟器运行时在任务管理器中右键进程点击 `打开文件所在的位置`。

顶层或下层目录中应该会有一个名字中带有 `adb` 的 exe 文件，可以使用搜索功能，然后选择。

::: details 一些例子  
`adb.exe` `HD-adb.exe` `adb_server.exe` `nox_adb.exe`  
:::

### 使用谷歌提供的 ADB

[点击下载](https://dl.google.com/android/repository/platform-tools-latest-windows.zip)后解压，然后选择其中的 `adb.exe`。

推荐直接解压到 MAA 文件夹下，这样可以直接在 ADB 路径中填写 `.\platform-tools\adb.exe`，也可以随着 MAA 文件夹一起移动。

## 连接地址

::: tip  
运行在本机的模拟器连接地址应该是 `127.0.0.1:<端口号>` 或 `emulator-<四位数字>`。  
:::

### 模拟器端口相关文档

- [Bluestacks 5](https://support.bluestacks.com/hc/zh-tw/articles/360061342631-%E5%A6%82%E4%BD%95%E5%B0%87%E6%82%A8%E7%9A%84%E6%87%89%E7%94%A8%E5%BE%9EBlueStacks-4%E8%BD%89%E7%A7%BB%E5%88%B0BlueStacks-5#%E2%80%9C2%E2%80%9D)：模拟器设置→高级中可查看当前多开的连接地址。
- [MuMu 模拟器](https://mumu.163.com/help/20240807/40912_1073151.html?maa)：主窗口（多开器）右上角菜单按钮→设置中心→底部 `ADB 端口` 可查看正在运行的多开端口。
- [MuMu 模拟器 Pro](https://mumu.163.com/mac/function/20240126/40028_1134600.html)
- [雷电模拟器 9](https://help.ldmnq.com/docs/LD9adbserver#edc3863750608062bcb3feea256413dc)
- [夜神模拟器](https://support.yeshen.com/zh-CN/qt/ml)
- [逍遥模拟器](https://bbs.xyaz.cn/forum.php?mod=viewthread&tid=365537)
- [腾讯应用宝](https://sj.qq.com/faq/3878)：ADB 端口固定为 `127.0.0.1:5555`，ADB 路径示例：`C:\Program Files\Tencent\Androws\Application\版本号\adb.exe`。

其他模拟器可参考 [赵青青的博客](https://www.cnblogs.com/zhaoqingqing/p/15238464.html)。

::: details 备选方案

- 方案 1 : 使用 ADB 命令查看模拟器端口
  1. 启动**一个**模拟器，并确保没有其他安卓设备连接在此计算机上。
  2. 在存放有 ADB 可执行文件的文件夹中启动终端。
  3. 执行以下命令。

  ```sh
  # Windows 命令提示符
  adb devices
  # Windows PowerShell
  .\adb devices
  ```

  以下为输出内容的例子：

  ```text
  List of devices attached
  127.0.0.1:<端口号>   device
  emulator-<四位数字>  device
  ```

  使用 `127.0.0.1:<端口>` 或 `emulator-<四位数字>` 作为连接地址。

- 方案 2 : 查找已建立的 ADB 连接
  1. 执行方案 1。
  2. 按 `徽标键+S` 打开搜索栏，输入 `资源监视器` 并打开。
  3. 切换到 `网络` 选项卡，在 `侦听端口` 的名称列中查找模拟器进程名，如 `HD-Player.exe`。
  4. 记录模拟器进程的所有侦听端口。
  5. 在 `TCP 连接` 的名称列中查找 `adb.exe`，在远程端口列中与模拟器侦听端口一致的端口即为模拟器调试端口。

:::

### 蓝叠模拟器 Hyper-V 每次启动端口号都不一样

在 `连接设置` 中设置 `连接配置` 为 `蓝叠模拟器` ，随后勾选 `自动检测连接` 和 `每次重新检测`。

通常情况下这样就可以连接。如果无法连接，可能是存在多个模拟器核心或出现了问题，请阅读下文进行额外设置。

:::: steps

1. 指定 `ConfigKeyword`

   ::: info 注意  
   如果启用了多开功能或安装了多个模拟器核心，则需要进行额外设置来指定使用的模拟器编号  
   :::

   在 `gui.new.json` 中找到当前配置（可在 设置-切换配置 中查看，默认为 `Default`）下的 `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigKeyword` 字段，内容为 `"bst.instance.<模拟器编号>.status.adb_port"`，模拟器编号可在模拟器路径的 `BlueStacks_nxt\Engine` 中 看到

   ::: details 示例  
   Nougat64 核心：

   ```json
   "ConfigKeyword": "bst.instance.Nougat64.status.adb_port"
   ```

   Pie64_2 核心：（核心名称后的数字代表这是一个多开核心）

   ```json
   "ConfigKeyword": "bst.instance.Pie64_2.status.adb_port"
   ```

   :::

2. 指定 `ConfigPath`

   ::: info 注意  
   MAA 现在会尝试从注册表中读取 `bluestacks.conf` 的存储位置，当该功能无法工作时，则需要手动指定配置文件路径  
   :::
   1. 在蓝叠模拟器的数据目录下找到 `bluestacks.conf` 这个文件
      - 国际版默认路径为 `C:\ProgramData\BlueStacks_nxt\bluestacks.conf`
      - 中国内地版默认路径为 `C:\ProgramData\BlueStacks_nxt_cn\bluestacks.conf`

      注：`C:\ProgramData`为隐藏目录，必要时请在文件资源管理器的地址栏中直接粘贴该地址，以便进入目录并进行寻找。

   2. 如果是第一次使用，请运行一次 MAA，使 MAA 自动生成配置文件。
   3. **先关闭** MAA，**然后**打开 `gui.new.json`，找到当前配置名字段（可在 设置-切换配置 中查看，默认为 `Default`）下的 `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigPath` 字段， 填 入 `bluestacks.conf` 的完整路径。（注意斜杠要用转义 `\\`）

   ::: details 示例  
   以 `C:\ProgramData\BlueStacks_nxt\bluestacks.conf` 为例

   ```json
   {
     "Configurations": {
       "Default": {
         "Gui": {
           "ConnectSettings": {
             "Extras": {
               "BluestacksExtra": {
                 "ConfigPath": "C:\\ProgramData\\BlueStacks_nxt\\bluestacks.conf"
               }
             }
           }
         }
       }
     }
   }
   ```

   :::

3. 返回 MAA 并测试

   你可以使用 `设置` - `连接设置` 中的 `截图测试` 功能来检查连接到的是否为预期的模拟器核心

::::

## 连接配置

需选择对应模拟器的配置，若列表中没有则选择通用模式。若通用模式不可用请尝试并选择其他任一可用的配置。

具体区别可以阅读[源码](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/config.json#L57)。

### MuMu 截图增强模式

::: tip  
此处介绍的截图和触控增强功能适用于 Windows x64 版 MuMu。  
:::

**版本要求**：官版/方舟专版 MuMu V4.1.26 及以上，或国际版 MuMu V5.21.3 及以上。<!-- 官版 V3.8.13 支持初版截图增强 -->

1. `设置` - `连接设置`，勾选 `启用 MuMu 截图增强`，MAA 会在勾选开关时自动尝试通过注册表获取安装路径。

2. `MuMu 安装路径` 填写 MuMu 安装目录的根目录（即包含 `nx_device` 或 `shell` 文件夹的目录），如 `C:\Program Files\Netease\MuMuPlayer`。

3. 若正在使用 MuMu 网络桥接，则需勾选 `MuMu 网络桥接模式` 后手动填写 MuMu 多开器内对应模拟器的实例编号，如主多开为 `0`。

**MuMu 触控增强模式**：需官方版 MuMu V6.3.2 及以上，目前方舟专版与国际版均不支持。勾选 `启用 MuMu 截图增强` 后，再勾选其下方的 `启用 MuMu 触控增强` 即可启用。

### 雷电截图增强模式

需使用官版或国际版雷电模拟器 9 V9.1.32 及更新版本。<!-- 官版 V9.0.78 支持初版截图增强 但存在高分辨率失效问题 V9.1.29 修复-->

1. `设置` - `连接设置`，勾选 `启用 LD 截图增强`，MAA 会在勾选开关时自动尝试通过注册表获取安装路径。

2. `LD 安装路径` 填写 `LDPlayer9` 文件夹的路径，如 `C:\leidian\LDPlayer9\`。

3. `实例编号` 填写雷电多开器内对应模拟器的编号（ID），如主多开为 `0`。

### ModAVD 截图增强模式

ModAVD 已弃用旧引擎。MAA 的自动检测连接仅支持新引擎 `engine-next`。

适用于 [ModAVD](https://github.com/ModAVD/ModAVD) 模拟器。MAA 通过 ModAVD 提供的 `modavd_extras` 库直接读取模拟器画面，不经过 ADB；触控可以选 `ModAVD 触控`，同样由这个库从模拟器这边直接点击，也可以用 MaaTouch。

1. `设置` - `连接设置` - `连接配置` 选择 `ModAVD`，也可通过 `自动检测连接` 识别正在运行的 ModAVD 实例。

2. `ModAVD 根目录` 填写 ModAVD 的根目录（即 `ModAVD.exe` 所在的目录），也可以点击 `选择` 浏览。该目录下需要有 `extras\modavd_extras.dll`：ModAVD 0.39.0 起的发布包自带；更早的版本请先更新 ModAVD，或从 [ModAVDExtras 的 Release](https://github.com/ModAVD/ModAVDExtras/releases) 下载 `modavd_extras.dll`，放入其中的 `extras` 文件夹。

3. `连接地址` 填写对应实例的 `127.0.0.1:<ADB 端口>`，ADB 端口 = 控制台端口 + 1。默认端口下 0 号实例为 `127.0.0.1:20001`，之后每号加 10（`127.0.0.1:20011`、`127.0.0.1:20021`……）；也可以填写 `emulator-<控制台端口>`。不需要填写实例编号。`ADB 路径` 可填写 ModAVD 根目录下的 `sdk\platform-tools\adb.exe`。

4. `触控模式` 选择 `ModAVD 触控`，或者 `MaaTouch`。ModAVD 的 SELinux 为 `Enforcing` 模式，默认的 Minitouch 无法使用。

`ModAVD 根目录` 留空时，MAA 只用 ADB 截图。

#### 启动 ModAVD 并打开明日方舟

配置好 ModAVD 根目录、连接地址和客户端后，在 `启动设置` 中将 `模拟器路径` 和 `附加命令` 留空，MAA 会自动显示根目录下的 `tools\modavd.exe` 和对应的启动命令。以 1 号实例、官服为例，命令为 `start 1 --window --launch com.hypergryph.arknights`。点击 `测试` 可立即启动。

勾选 `无头模式启动` 可不显示模拟器窗口。MAA 按连接地址匹配要启动或关闭的实例。地址为空时，只有一个实例才会自动选中，多开时可勾选 `手动填写 ｢实例编号｣` 指定。手填的附加命令优先，清空后恢复自动生成。

### WSA 窗口截图增强模式

适用于 Windows Subsystem for Android（WSA），兼容 Android 11 / 12L / 13 / 16 等各版本 WSA，无需 Root 或额外第三方库。MAA 通过 Windows Graphics Capture（`FramePool`）直接抓取目标游戏窗口画面，不经过 ADB 截图，且支持同时运行多个服务器客户端窗口。

1. `设置` - `连接设置` - `连接配置` 选择 `WSA`，也可通过 `自动检测连接` 自动识别正在运行的 `WsaClient` 及其监听的 ADB 端口（默认 `127.0.0.1:58526` 或自定义端口）。

2. 勾选 `启用 WSA 窗口截图增强`（默认开启）。通常无需填写 `WSA 窗口标题`，MAA 会按当前客户端包名与窗口 AUMID 自动定位游戏窗口；仅在多开同名窗口时手动指定标题。

3. `触控模式` 选择 `WSA 增强触控`：默认使用独立的 [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra)（与常规模拟器的原版 `MaaTouch` 隔离；主屏不可用时自动回退 `minitouch`，不回退 ADB Input）并按 WSA 自由窗口所在的 Display 与实时 `Task bounds` 自动换算坐标，无需把游戏拉伸铺满整个虚拟屏；勾选 `启用 WSA 宿主 Win32 输入` 后，当 `MaaTouch` / `minitouch` 不可用时会启用与 PC 端相同的 `AnchoredTouch` 合成触控作为单指兜底（Win10 1809+，不抢鼠标不挪窗）。

`WSA 窗口截图增强` 仅在 `触控模式` 为 `WSA 增强触控` 时生效。连接或操作期间，若游戏窗口不是 16:9 比例、处于最大化或内容区低于 `1280x720`，MAA 会自动退出最大化并将窗口调整为 `1280x720`（显示器工作区不足 `1280x720` 时跳过自动调整）；已经是标准 16:9 且不低于 720p 的窗口会保持原有尺寸。使用 WSA 2203 或更老版本时，可继续选择独立的 `WSA 旧版本` 连接配置。

### ARPS 截图模式

::: warning  
该功能为实验性功能，目前只在少量设备上测试过。  
:::

适用于 Android 12 及以上的实体机。MAA 会把 [ARPS](https://github.com/VisoTC/ARPS) 设备端程序推送到 `/data/local/tmp` 并以 shell 权限运行（不安装应用），每次截图时经 `adb reverse` 取回一帧 LZ4 压缩的原始画面，能明显降低实体机的截图耗时。

1. 参考 [Android 实体设备](./device/android.md) 完成 ADB 连接，推荐使用有线连接。

2. `设置` - `连接设置` - `连接配置` 选择 `ARPS（实验性）`。

3. 按需调整以下选项：
   - `熄屏时点亮屏幕`：开始截图时若屏幕已熄灭，自动按电源键点亮。
   - `保持屏幕常亮`：截图期间阻止系统自动熄屏，空闲 5 秒后释放。
   - `断开后的屏幕状态`：MAA 断开连接后恢复连接前的状态、保持亮屏或熄屏。

ARPS 未能生效时 MAA 会停止任务并提示，请检查 Android 版本与 ADB 连接，或改用 `通用模式`。

## 触控模式

1. [Minitouch](https://github.com/DeviceFarmer/minitouch)：使用 C 编写的 Android 触控事件器，操作 `evdev` 设备，提供 Socket 接口供外部程序触发触控事件和手势。从 Android 10 开始，Minitouch 在 SELinux 为 `Enforcing` 模式时不再可用。<sup>[源](https://github.com/DeviceFarmer/minitouch?tab=readme-ov-file#for-android-10-and-up)</sup>（默认）
2. [MaaTouch](https://github.com/MaaAssistantArknights/MaaTouch)：由 MAA 基于 Java 对 Minitouch 的重新实现，使用安卓原生的 `InputDevice`，并添加了额外特性。（实验功能）
3. ADB Input：直接调用 ADB 使用安卓的 `input` 命令进行触控操作，仅用于兼容系统版本过低的实体机设备，能用其他模式时不要选择。ADB Input 的滑动容易拖飞，为避免此问题，滑动速度会设置得非常慢，且滑动距离与其他模式不同，在需要精确控制坐标的场景下无法使用。（不推荐使用）
4. MuMu 触控增强：调用 MuMu 模拟器外部渲染进程的触控接口，需勾选 `启用 MuMu 截图增强` 后才会出现在触控模式下拉框中，不可用时自动回退为 Minitouch（实验功能）。需官方版 MuMu V6.3.2 及以上，方舟专版与国际版暂不支持。支持 MuMu ｢应用保活｣（后台挂机）场景下操作。
5. ModAVD 触控：通过 ModAVD 自带的 `modavd_extras` 库，经模拟器控制台把触控发到模拟器自己的虚拟触屏，客体里不用运行 MaaTouch。仅 `ModAVD` 连接配置可用，库不支持或不可用时自动回退为 MaaTouch（实验功能）。
6. WSA 增强触控：专为 `WSA` 自由窗口模式设计，自动在游戏窗口客户区与 WSA 主屏/副屏自由窗口的实时 `Task bounds` 坐标之间换算；默认经独立的 [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra) 执行后台点击与多指手势（不影响其他连接配置使用的原版 `MaaTouch`，主屏不可用时回退 `minitouch`），不可用时可按需回退 PC 端同款 `AnchoredTouch` 宿主输入，不回退 ADB Input（实验功能）。

## ADB Lite

由 MAA 独立实现的 ADB Client，使用 TCP 直接与 ADB Server 通信。相较原版 ADB 可以避免不停开启多个 ADB 进程，减少性能开销，但部分截图方式不可用。<sup>[PR](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/3315)</sup>

推荐启用，但具体优缺点尚待反馈。~~帮我们做做测试 x3~~

## MAA 和模拟器多开

::: info 如何实现  
若需要多开模拟器同时操作，可将 MAA 文件夹复制多份，使用 **不同的 MAA**、**同一个 adb.exe**、**不同的连接地址** 来进行连接。  
:::

### 自动启动多开模拟器

以[蓝叠国际版](./device/windows.md)为例，介绍两种自动启动多开模拟器的方式。

#### 通过附加命令启动

1. 启动**单一**模拟器多开。
2. 打开任务管理器，找到对应模拟器进程，转到详细信息选项卡，右键列首，点击 `选择列`，勾选 `命令行`。
3. 在多出来的 `命令行` 列中找到 `...\Bluestacks_nxt\HD-Player.exe"` 后的内容。
4. 将找到的类似于 `--instance Nougat32` 的内容填写到 `启动设置` - `附加命令` 中。

::: note  
操作结束后建议重新隐藏 `步骤 2` 中打开的 `命令行` 列以防止卡顿  
:::

::: details 示例

```text
多开1:
模拟器路径: C:\Program Files\BlueStacks_nxt\HD-Player.exe
附加命令: --instance Nougat32 --cmd launchApp --package "com.hypergryph.arknights"
多开2:
模拟器路径: C:\Program Files\BlueStacks_nxt\HD-Player.exe
附加命令: --instance Nougat32_1 --cmd launchApp --package "com.hypergryph.arknights.bilibili"
```

其中 `--cmd launchApp --package` 部分为启动后自动运行指定包名应用，可自行更改。  
:::

#### 通过模拟器的快捷方式启动

部分模拟器支持创建应用快捷方式，可直接使用应用的快捷方式直接启动模拟器并打开明日方舟。

1. 打开多开管理器，新增对应模拟器的快捷方式。
2. 将模拟器快捷方式的路径填入 `启动设置` - `模拟器路径` 中

::: details 示例

```text
多开1:
模拟器路径: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\多开1.lnk
多开2:
模拟器路径: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\多开2-明日方舟.lnk
```

:::

若使用 `模拟器路径` 进行多开操作，建议将 `启动设置` - `附加命令` 置空。
