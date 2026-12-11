// <copyright file="Win32Extra.cs" company="MaaAssistantArknights">
// Part of the MaaWpfGui project, maintained by the MaaAssistantArknights team (Maa Team)
// Copyright (C) 2021-2026 MaaAssistantArknights Contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License v3.0 only as published by
// the Free Software Foundation, either version 3 of the License, or
// any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY
// </copyright>
#nullable enable
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Constants.Enums.Core;
using MaaWpfGui.Helper;
using MaaWpfGui.Utilities.ValueType;

namespace MaaWpfGui.Models.EmulatorConnectionExtra;

public class Win32Extra : ExtraConfig
{
    /// <summary>
    /// Win32 截图方式列表（与 AsstCaller.h 中 AsstWin32ScreencapMethodEnum 对应）
    /// </summary>
    private static readonly LocalizedObservableList<AsstWin32ScreencapMethod> _screencapMethodList =
        new(
            (AsstWin32ScreencapMethod.FramePool, "Connection.AttachWindow.Screencap.FramePool"),
            (AsstWin32ScreencapMethod.PrintWindow, "Connection.AttachWindow.Screencap.PrintWindow"),
            (AsstWin32ScreencapMethod.ScreenDC, "Connection.AttachWindow.Screencap.ScreenDC"),
            (AsstWin32ScreencapMethod.DesktopDupWindow, "Connection.AttachWindow.Screencap.DesktopDupWindow"));

    public LocalizedObservableList<AsstWin32ScreencapMethod> ScreencapMethodList => _screencapMethodList;

    /// <summary>
    /// Gets or sets the screencap method for AttachWindow mode.
    /// </summary>
    public AsstWin32ScreencapMethod ScreencapMethod
    {
        get; set {
            // 鼠标输入方式为 *WithWindowPos 时，截图方式仅支持 PrintWindow
            if (MouseMethod is AsstWin32InputMethod.SendMessageWithWindowPos or AsstWin32InputMethod.PostMessageWithWindowPos)
            {
                value = AsstWin32ScreencapMethod.PrintWindow;
            }

            Instances.AsstProxy.Connected = false;
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.ScreencapMethod = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.ScreencapMethod;

    /// <summary>
    /// Win32 鼠标输入方式列表（与 AsstCaller.h 中 AsstWin32InputMethodEnum 对应，按枚举值排序）
    /// </summary>
    /// <remarks>
    /// 纯 SendMsg / PostMsg 仅列出作展示：明日方舟 PC 端按真实光标位置取坐标、不读取消息中的坐标，
    /// 纯消息点击会落点无效（原神等游戏读取消息坐标，故同类工具纯后台可用），因此永久禁用，
    /// 界面中以置灰选项呈现。
    /// SendMsg-CursorPos / SendMsg-WindowPos 同样禁用：SendMessage 每步同步等待游戏窗口过程返回，
    /// 滑动节奏下每步开销数倍于 PostMessage（实测滑动耗时约为两倍），延迟过高，
    /// 由对应的 PostMsg 变体取代。
    /// </remarks>
    private static readonly LocalizedObservableList<AsstWin32InputMethod> _mouseMethodList =
        new(
            (AsstWin32InputMethod.Seize, "Connection.AttachWindow.InputSeize"),
            (AsstWin32InputMethod.SendMessage, "Connection.AttachWindow.Mouse.SendMsgDisabled").WithEnabled(false),
            (AsstWin32InputMethod.PostMessage, "Connection.AttachWindow.Mouse.PostMsgDisabled").WithEnabled(false),
            (AsstWin32InputMethod.SendMessageWithCursorPos, "Connection.AttachWindow.Mouse.SendMsgCursorPosDisabled").WithEnabled(false),
            (AsstWin32InputMethod.PostMessageWithCursorPos, "Connection.AttachWindow.Mouse.PostMsgCursorPos"),
            (AsstWin32InputMethod.SendMessageWithWindowPos, "Connection.AttachWindow.Mouse.SendMsgWindowPosDisabled").WithEnabled(false),
            (AsstWin32InputMethod.PostMessageWithWindowPos, "Connection.AttachWindow.Mouse.PostMsgWindowPos"),
            (AsstWin32InputMethod.AnchoredTouch, "Connection.AttachWindow.Mouse.AnchoredTouch"));

    public LocalizedObservableList<AsstWin32InputMethod> MouseMethodList => _mouseMethodList;

    static Win32Extra()
    {
        // 列表为 static，静态构造订阅一次即可
        LocalizationHelper.LanguageChanged += RefreshListsLocalization;
    }

    private static void RefreshListsLocalization()
    {
        _screencapMethodList.RefreshLocalization();
        _mouseMethodList.RefreshLocalization();
        _keyboardMethodList.RefreshLocalization();
        _windowSizeList.RefreshLocalization();
    }

    /// <summary>
    /// Gets or sets the mouse input method for AttachWindow mode.
    /// </summary>
    public AsstWin32InputMethod MouseMethod
    {
        get; set {
            Instances.AsstProxy.Connected = false;
            SetAndNotify(ref field, value);

            // 鼠标输入方式为 *WithWindowPos 时，截图方式仅支持 PrintWindow
            if (value is AsstWin32InputMethod.SendMessageWithWindowPos or AsstWin32InputMethod.PostMessageWithWindowPos)
            {
                ScreencapMethod = AsstWin32ScreencapMethod.PrintWindow;
            }

            UpdateScreencapMethodAvailability();
            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.MouseMethod = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.MouseMethod;

    /// <summary>
    /// 根据当前鼠标输入方式刷新截图方式选项的可用状态
    /// </summary>
    public void UpdateScreencapMethodAvailability()
    {
        foreach (var item in _screencapMethodList.Items)
        {
            item.IsEnabled = MouseMethod is not (AsstWin32InputMethod.SendMessageWithWindowPos or AsstWin32InputMethod.PostMessageWithWindowPos) || item.Value == AsstWin32ScreencapMethod.PrintWindow;
        }
    }

    /// <summary>
    /// Win32 键盘输入方式列表（与 AsstCaller.h 中 AsstWin32InputMethodEnum 对应）
    /// </summary>
    private static readonly LocalizedObservableList<AsstWin32KeyboardInputMethod> _keyboardMethodList =
        new(
            (AsstWin32KeyboardInputMethod.Seize, "Connection.AttachWindow.InputSeize"),
            (AsstWin32KeyboardInputMethod.SendMessage, "Connection.AttachWindow.Keyboard.SendMsg"),
            (AsstWin32KeyboardInputMethod.PostMessage, "Connection.AttachWindow.Keyboard.PostMsg"));

    public LocalizedObservableList<AsstWin32KeyboardInputMethod> KeyboardMethodList => _keyboardMethodList;

    /// <summary>
    /// Gets or sets the keyboard input method for AttachWindow mode.
    /// </summary>
    public AsstWin32KeyboardInputMethod KeyboardMethod
    {
        get; set {
            Instances.AsstProxy.Connected = false;
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.KeyboardMethod = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.KeyboardMethod;

    /// <summary>
    /// PC 客户端窗口大小列表：连接前把游戏窗口客户区调整到所选大小，None 表示不调整
    /// </summary>
    private static readonly LocalizedObservableList<PcClientWindowSize> _windowSizeList = new(
        (PcClientWindowSize.None, "Connection.AttachWindow.WindowSize.None"),
        (PcClientWindowSize.Size1280x720, "Connection.AttachWindow.WindowSize.Size1280x720"),
        (PcClientWindowSize.Size1920x1080, "Connection.AttachWindow.WindowSize.Size1920x1080"));

    public LocalizedObservableList<PcClientWindowSize> WindowSizeList => _windowSizeList;

    /// <summary>
    /// Gets or sets the client size to resize the PC client window to before connecting.
    /// </summary>
    public PcClientWindowSize WindowSize
    {
        get; set {
            Instances.AsstProxy.Connected = false;
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.WindowSize = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.WindowSize;

    /// <summary>
    /// Gets or sets a value indicating whether the attached game process is muted while tasks are running.
    /// </summary>
    public bool MuteWhileRunning
    {
        get; set {
            if (!SetAndNotify(ref field, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.MuteWhileRunning = value;
            Instances.AsstProxy.UpdateGameAudioMute(value);
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Win32Extra.MuteWhileRunning;
}
