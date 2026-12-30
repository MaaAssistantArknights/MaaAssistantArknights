---
order: 4
icon: mdi:plug
---

# Connection Settings

## Auto Detection

MAA can automatically detect and fill in the ADB path, connection address, and connection configuration for a **single currently running emulator**.

As of MAA v6.16.8, the following emulators and connection addresses are supported for detection:

- BlueStacks 5: `127.0.0.1:5555/5556/5565/5575/5585/5595/5554`
- MuMu Player: `127.0.0.1:16384/16416/16448/16480/16512/16544/16576`
- LDPlayer 9: `emulator-5554/5556/5558/5560`, `127.0.0.1:5555/5557/5559/5561`
- NoxPlayer: `127.0.0.1:62001/59865`
- MEmu Play: `127.0.0.1:21503`
- Tencent App Store (after 5.10.56.xx): `127.0.0.1:5555`

If detection fails, try launching MAA with UAC administrator privileges and detect again. If it still fails, refer to the manual setup instructions below and verify that your emulator and connection address are included in the list above.

## ADB Path

::: info Technical details  
Auto detection uses the emulator's ADB. Manual configuration is only required if auto detection fails.  
`Force Replace ADB` will download Google's ADB and use it automatically.  
If ADB is available in the environment variables, just fill in `adb`.  
:::

### Use emulator's ADB

Go to your emulator's installation directory. On Windows, you can right-click the process in Task Manager while the emulator is running and select `Open file location`.

Look for an exe file with `adb` in its name in the top-level or subdirectories. You can use search to find it.

::: details Examples  
`adb.exe` `HD-adb.exe` `adb_server.exe` `nox_adb.exe`  
:::

### Use Google's ADB

[Download here](https://dl.google.com/android/repository/platform-tools-latest-windows.zip), extract it, and select `adb.exe`.

We recommend extracting it directly to the MAA folder so you can enter `.\platform-tools\adb.exe` as the ADB path, allowing it to move with the MAA folder.

## Connection Address

::: tip  
Emulators running on your local machine should use addresses like `127.0.0.1:<port number>` or `emulator-<four digits>`.  
:::

### Emulator documentation and reference addresses

- [Bluestacks 5](https://support.bluestacks.com/hc/en-us/articles/360061342631-How-to-transfer-your-apps-from-BlueStacks-4-to-BlueStacks-5): Emulator settings show current multi-instance ports.
- [MuMu Player](https://mumu.163.com/help/20240807/40912_1073151.html?maa): Multi-instance manager shows running ports in the top-right corner.
- [MuMu Player Pro](https://mumu.163.com/mac/function/20240126/40028_1134600.html) `127.0.0.1:16384`
- [LDPlayer 9](https://help.ldmnq.com/docs/LD9adbserver) `emulator-5554`
- [NoxPlayer](https://support.yeshen.com/zh-CN/qt/ml) `127.0.0.1:62001`
- [MEmu Play](https://bbs.xyaz.cn/forum.php?mod=viewthread&tid=365537) `127.0.0.1:21503`
- [Tencent App Store](https://sj.qq.com/faq/3878): ADB port is fixed at `127.0.0.1:5555`. ADB path example: `C:\Program Files\Tencent\Androws\Application\<version>\adb.exe`.

For other emulators, refer to [Zhao Qingqing's blog](https://www.cnblogs.com/zhaoqingqing/p/15238464.html).

::: details Alternative methods

- Method 1: Check emulator ports using ADB commands
  1. Launch **one** emulator and ensure no other Android devices are connected to your computer.
  2. Open a terminal in the folder containing the ADB executable.
  3. Run the following command:

  ```sh
  # Windows command prompt
  adb devices
  # Windows PowerShell
  .\adb devices
  ```

  Example output:

  ```text
  List of devices attached
  127.0.0.1:<port number>   device
  emulator-<four digits>  device
  ```

  Use `127.0.0.1:<port>` or `emulator-<four digits>` as your connection address.

- Method 2: Find established ADB connections
  1. Follow Method 1.
  2. Press `Windows key+S` to open search, type `Resource Monitor` and open it.
  3. Go to the `Network` tab and find the emulator process name in the `Listening Ports` name column, such as `HD-Player.exe`.
  4. Note all listening ports for the emulator process.
  5. In the `TCP Connections` name column, find `adb.exe` and identify the remote port matching the emulator's listening port - this is the emulator's debug port.

:::

### BlueStacks with Hyper-V port changes on every startup

In `Connection Settings`, set `Connection Configuration` to `BlueStacks`, then check both `Auto Detect Connection` and `Re-detect Each Time`.

This should work in most cases. If connection still fails, you may have multiple emulator cores or issues requiring additional settings as explained below.

#### Specifying `ConfigKeyword`

::: info Note  
If you're using multi-instance or have multiple emulator cores installed, you'll need additional settings to specify which emulator number to use  
:::

In `gui.new.json`, find your current configuration name (viewable in Settings-Switch Configuration, default is `Default`) and locate the `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigKeyword` field containing `"bst.instance.<emulator number>.status.adb_port"`. Find the emulator number in the `BlueStacks_nxt\Engine` folder in the emulator path.

::: details Examples  
Nougat64 core:

```json
"ConfigKeyword": "bst.instance.Nougat64.status.adb_port"
```

Pie64_2 core: (the number after the core name indicates a multi-instance core)

```json
"ConfigKeyword": "bst.instance.Pie64_2.status.adb_port"
```

:::

#### Specifying `ConfigPath`

::: info Note  
MAA now attempts to read the `bluestacks.conf` storage location from the registry. When this fails, you need to manually specify the configuration file path  
:::

1. Find the `bluestacks.conf` file in the BlueStacks data directory
   - International version default: `C:\ProgramData\BlueStacks_nxt\bluestacks.conf`
   - Chinese version default: `C:\ProgramData\BlueStacks_nxt_cn\bluestacks.conf`

   Note: `C:\ProgramData` is a hidden directory. If necessary, paste this address directly into the file explorer's address bar to access it.

2. If this is your first time, run MAA once so it automatically generates the configuration file.

3. **First close** MAA, **then** open `gui.new.json`, find your current configuration name (viewable in Settings-Switch Configuration, default is `Default`), locate the `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigPath` field, and enter the full path to `bluestacks.conf`. (Note: use escaped backslashes `\\`)

::: details Example  
For `C:\ProgramData\BlueStacks_nxt\bluestacks.conf`:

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

#### Return to MAA and Test

You can use the `Screenshot Test` function in `Settings` - `Connection Settings` to check that the connected emulator core is the expected one.

## Connection Configuration

Select the configuration matching your emulator. If not listed, choose General Mode. If that doesn't work, try any other available configuration.

For specific differences, see the [source code](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/config.json#L57).

### MuMu Screenshot Enhanced Mode

::: tip  
The screenshot and touch enhancements described here apply to MuMu for Windows x64.  
:::

**Version Requirement**: Official/Arknights-specific MuMu V4.1.26 or above, or Global MuMu V5.21.3 or above. <!-- Official V3.8.13 supports initial enhanced screenshots -->

1. In `Settings` - `Connection Settings`, check `Enable MuMu Screenshot Enhanced Mode`. MAA will automatically try to get the installation path from the registry when you check this option.

2. Enter the root directory of the MuMu installation (i.e., the directory containing the `nx_device` or `shell` folder) in `MuMu Installation Path`, e.g., `C:\Program Files\Netease\MuMuPlayer`.

3. If using MuMu Network Bridge, check `MuMu Network Bridge Mode` and manually enter the instance number of the corresponding emulator in the MuMu multi-instance manager, such as `0` for the main instance.

**MuMu Touch Enhanced Mode**: Requires the official MuMu V6.3.2 or above; the Arknights-specific and Global editions are currently not supported. After `Enable MuMu Screenshot Enhanced Mode` is checked, check the `Enable MuMu Touch Enhancement` option below it to enable.

### Remove MuMu Pop-up Ads

With `Connection Preset` set to `MuMu Emulator`, click `Remove MuMu pop-up ads` in `Settings` - `Connection Settings` to remove the ads MuMu shows in the bottom-right corner of the desktop. Click it again to restore them. Ads inside the emulator and on its startup screen are not covered.

MAA adds the following system rules, which do not affect the emulator, ADB connections, or MuMu updates:

- A registry rule that stops the MuMu ad service (`MuMuNxService.exe`, or `MuMuPlayerService.exe` in older versions) from starting.
- A Windows Firewall rule that keeps the ad service from going online. It has no effect if the firewall is turned off or managed by other software, but the ads are still removed.

Windows asks for administrator privileges when the rules are added. MAA itself does not need to run as administrator. If security software blocks the registry change, allow it and try again.

### LD Screenshot Enhanced Mode

Requires official or international LDPlayer 9 V9.1.32 or newer. <!-- Official V9.0.78 supports initial enhanced screenshots but has high-resolution issues that V9.1.29 fixes -->

1. In `Settings` - `Connection Settings`, check `Enable LD Screenshot Enhanced Mode`. MAA will automatically try to get the installation path from the registry when you check this option.

2. Enter the path to the `LDPlayer9` folder in `LD Installation Path`, e.g., `C:\leidian\LDPlayer9\`.

3. Enter the number (ID) of the corresponding emulator in the LDPlayer multi-instance manager in `Instance Number`, such as `0` for the main instance.

### ModAVD Screenshot Enhanced Mode

For the [ModAVD](https://github.com/ModAVD/ModAVD) emulator. MAA reads the emulator screen directly through the `modavd_extras` library that ModAVD provides, without going through ADB. For touch, choose `ModAVD Touch`, which uses the same library to touch from the emulator side, or MaaTouch.

1. In `Settings` - `Connection` - `Connection Preset`, select `ModAVD`, or use `Auto detect connection` to detect a running ModAVD instance.

2. Set `ModAVD root` to the ModAVD root folder (the folder that contains `ModAVD.exe`), or click `Select` to browse for it. The folder must contain `extras\modavd_extras.dll`. ModAVD release packages include it since 0.39.0; for an older version, update ModAVD first, or download `modavd_extras.dll` from the [ModAVDExtras releases](https://github.com/ModAVD/ModAVDExtras/releases) and put it in the `extras` folder there.

3. Set `Connection address` to `127.0.0.1:<ADB port>` of the instance, where the ADB port is the console port + 1. With the default ports, instance 0 is `127.0.0.1:20001` and each following instance adds 10 (`127.0.0.1:20011`, `127.0.0.1:20021`, ...). `emulator-<console port>` also works. No instance number is needed. For `ADB path`, you can use `sdk\platform-tools\adb.exe` under the ModAVD root.

4. For `Touch Mode`, select `ModAVD Touch` or `MaaTouch`. ModAVD runs SELinux in `Enforcing` mode, so the default Minitouch does not work.

If `ModAVD root` is left empty, MAA takes screenshots through ADB only.

### WSA Window Screenshot Enhanced Mode

For Windows Subsystem for Android (WSA), compatible with Android 11 / 12L / 13 / 16 WSA without requiring root or external third-party libraries. MAA captures the target game window directly via Windows Graphics Capture (`FramePool`) without ADB screencap, and supports running multiple server client windows simultaneously.

1. In `Settings` - `Connection` - `Connection Preset`, select `WSA`, or use `Auto detect connection` to detect the running `WsaClient` and its listening ADB port (default `127.0.0.1:58526` or custom ports).

2. Check `Enable WSA Window Screencap Enhanced` (enabled by default). `WSA Window Title` can usually be left blank so MAA matches the game window automatically by package name / AUMID; fill it in only when multiple windows share the same title.

3. For `Touch Mode`, select `WSA Touch`: by default it uses the dedicated [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra) binary (isolated from the stock `MaaTouch` used by regular emulators; falls back to `minitouch` on the primary display when unavailable and never falls back to ADB Input) and maps coordinates dynamically using the WSA freeform display and live `Task bounds`, without stretching the game across the entire virtual display. Checking `Enable WSA Win32 Host Input` enables PC-style `AnchoredTouch` synthetic touch injection (Win10 1809+, no cursor capture or window move) as a single-touch fallback when `MaaTouch` / `minitouch` is unavailable.

`WSA Window Screencap Enhanced` takes effect only when `Touch Mode` is set to `WSA Touch`. During connection or input, if the game window is maximized, not in a 16:9 aspect ratio, or smaller than `1280x720`, MAA automatically restores it and resizes the content area to `1280x720` (skipping automatic resizing if the monitor work area cannot fit `1280x720`). Windows that are already 16:9 and at least 720p keep their original size. For WSA 2203 or earlier, keep using the separate `WSA (Legacy)` preset.

### ARPS Screenshot Mode

::: warning  
This feature is experimental and has only been tested on a few devices.  
:::

For physical devices running Android 12 or later. MAA pushes the [ARPS](https://github.com/VisoTC/ARPS) device-side program to `/data/local/tmp` and runs it with shell permission (no app is installed). Each screenshot fetches one LZ4-compressed raw frame through `adb reverse`, which noticeably reduces screenshot latency on physical devices.

1. Set up the ADB connection by following [Android Physical Devices](./device/android.md). A wired connection is recommended.

2. In `Settings` - `Connection` - `Connection Preset`, select `ARPS (Experimental)`.

3. Adjust the following options as needed:
   - `Wake screen if off`: wakes the screen with the power key when capturing starts and the screen is off.
   - `Keep screen on`: prevents the system from turning the screen off while capturing; released after 5 seconds of inactivity.
   - `Screen after disconnect`: after MAA disconnects, restore the previous state, keep the screen on, or turn it off.

If ARPS does not take effect, MAA stops the task and shows a message. Check the Android version and the ADB connection, or switch back to `General Mode`.

## Touch Mode

1. [Minitouch](https://github.com/DeviceFarmer/minitouch): An Android touch event handler written in C that operates on `evdev` devices and provides a Socket interface for external programs to trigger touch events and gestures. Starting with Android 10, Minitouch is no longer available when SELinux is in `Enforcing` mode.<sup>[source](https://github.com/DeviceFarmer/minitouch?tab=readme-ov-file#for-android-10-and-up)</sup> (Default)
2. [MaaTouch](https://github.com/MaaAssistantArknights/MaaTouch): MAA's Java reimplementation of Minitouch that uses Android's native `InputDevice` and adds extra features. (Experimental)
3. ADB Input: Directly calls ADB to use Android's `input` command for touch operations. Only for physical devices running an older OS version; do not use it if other modes work. ADB Input swipes tend to drift — to avoid this, swipe speed is set very slow and swipe distances differ from other modes, so it cannot be used in scenarios requiring precise coordinate control. (Deprecated)
4. MuMu Touch Enhancement: Calls the touch interface of MuMu's external renderer process. Only appears in the touch mode dropdown after `Enable MuMu's screenshot enhancement mode` is checked, and automatically falls back to Minitouch when unavailable (experimental). Requires the official MuMu V6.3.2 or above; the Arknights-specific and Global editions are not supported yet. Supports operation in the MuMu "App Keep-Alive" (background keep-alive) scenario.
5. ModAVD Touch: Sends touches through the emulator console to the emulator's own virtual touch screen, using the `modavd_extras` library that comes with ModAVD, so nothing like MaaTouch runs in the guest. Only for the `ModAVD` connection config; falls back to MaaTouch when the library does not support it or is unavailable (experimental).
6. WSA Touch: Designed for `WSA` freeform windows; automatically maps coordinates between the game window client area and live primary/secondary WSA display `Task bounds`. Uses the dedicated [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra) backend by default (without affecting stock `MaaTouch` used by other presets; falls back to `minitouch` on the primary display), with optional PC-style `AnchoredTouch` Win32 host input fallback when unavailable, without falling back to ADB Input (experimental).

## ADB Lite

MAA's independent ADB Client implementation that communicates directly with the ADB Server via TCP. Compared to the original ADB, it avoids constantly launching multiple ADB processes, reducing performance overhead, but some screenshot methods aren't available.<sup>[PR](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/3315)</sup>

We recommend enabling it, but specific pros and cons need feedback. ~~Help us test it x3~~

## Running multiple MAA and emulator instances

::: info How to do it  
To operate multiple emulators simultaneously, copy the MAA folder multiple times and use **different MAA instances**, **the same adb.exe**, and **different connection addresses** to connect.  
:::

### Auto-starting multiple emulator instances

Using [BlueStacks International](./device/windows.md) as an example, here are two ways to auto-start multiple emulator instances:

#### Start via additional commands

1. Launch a single multi-instance emulator.
2. Open Task Manager, find the corresponding emulator process, go to the Details tab, right-click the column header, click `Select Columns`, and check `Command line`.
3. In the new `Command line` column, find the content after `...\Bluestacks_nxt\HD-Player.exe"`.
4. Add the content you found (similar to `--instance Nougat32`) to `Startup Settings` - `Additional Commands`.

::: note  
After finishing, we recommend hiding the `Command line` column opened in `Step 2` to prevent slowdowns  
:::

::: details Example

```text
Instance 1:
Emulator Path: C:\Program Files\BlueStacks_nxt\HD-Player.exe
Additional Commands: --instance Nougat32 --cmd launchApp --package "com.hypergryph.arknights"
Instance 2:
Emulator Path: C:\Program Files\BlueStacks_nxt\HD-Player.exe
Additional Commands: --instance Nougat32_1 --cmd launchApp --package "com.hypergryph.arknights.bilibili"
```

The `--cmd launchApp --package` part auto-launches the specified package after startup; modify as needed.  
:::

#### Start via emulator shortcuts

Some emulators support creating application shortcuts that directly launch the emulator and open Arknights.

1. Open the multi-instance manager and create shortcuts for the corresponding emulators.
2. Enter the emulator shortcut path in `Startup Settings` - `Emulator Path`

::: details Example

```text
Instance 1:
Emulator Path: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\Instance 1.lnk
Instance 2:
Emulator Path: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\Instance 2-Arknights.lnk
```

:::

When using `Emulator Path` for multi-instance operation, we recommend leaving `Startup Settings` -
