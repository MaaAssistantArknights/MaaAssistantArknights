// <copyright file="GameWindowResizeManager.cs" company="MaaAssistantArknights">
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
using System;
using System.Runtime.InteropServices;
using MaaWpfGui.Constants.Enums;
using Serilog;
using Windows.Win32;
using Windows.Win32.Foundation;
using Windows.Win32.Graphics.Gdi;
using Windows.Win32.UI.WindowsAndMessaging;

namespace MaaWpfGui.Utilities;

/// <summary>
/// PC 客户端窗口大小调整：连接 Core 前把游戏窗口的客户区调整为所选大小。
/// <para>须在 <see cref="GameAudioMuteManager.CaptureWindowPlacement"/> 之后调用：那里记录的是调整前的窗口位置与大小，
/// 运行结束（含手动停止、出错）及退出时的窗口还原会据此把大小一并恢复。</para>
/// </summary>
internal static class GameWindowResizeManager
{
    private static readonly ILogger _logger = Log.ForContext(typeof(GameWindowResizeManager));

    private const SET_WINDOW_POS_FLAGS ResizeFlags = SET_WINDOW_POS_FLAGS.SWP_NOZORDER | SET_WINDOW_POS_FLAGS.SWP_NOACTIVATE;

    /// <summary>
    /// 游戏改写请求的尺寸后，按差值修正重试的最多次数。
    /// </summary>
    private const int MaxAttempts = 3;

    /// <summary>
    /// 重试前留给游戏异步调整窗口的时间（毫秒）。
    /// </summary>
    private const int RetryDelayMilliseconds = 50;

    /// <summary>
    /// 窗口大小调整结果。
    /// </summary>
    public enum ResizeResult
    {
        /// <summary>
        /// 客户区已是目标大小，窗口未改动
        /// </summary>
        AlreadyTarget,

        /// <summary>
        /// 已调整到目标大小
        /// </summary>
        Resized,

        /// <summary>
        /// 窗口不是 16:9，等比缩放不到目标大小，窗口未改动
        /// </summary>
        NotAspectRatio,

        /// <summary>
        /// 调整失败，窗口保持或已还原为调整前的大小
        /// </summary>
        Failed,
    }

    /// <summary>
    /// 窗口大小调整结果，以及调整前后的客户区尺寸。
    /// </summary>
    /// <param name="Result">调整结果。</param>
    /// <param name="OriginalWidth">调整前的客户区宽度，取不到时为 0。</param>
    /// <param name="OriginalHeight">调整前的客户区高度，取不到时为 0。</param>
    /// <param name="TargetWidth">目标客户区宽度。</param>
    /// <param name="TargetHeight">目标客户区高度。</param>
    public readonly record struct ResizeOutcome(
        ResizeResult Result,
        int OriginalWidth,
        int OriginalHeight,
        int TargetWidth,
        int TargetHeight);

    /// <summary>
    /// 把窗口的客户区调整为 <paramref name="size"/> 对应的大小。
    /// 窗口已是目标大小，或窗口不是 16:9（等比缩放不到目标大小）时不作改动。
    /// </summary>
    /// <param name="hwnd">游戏窗口句柄。</param>
    /// <param name="size">目标客户区大小。</param>
    /// <returns>调整结果与调整前后的客户区尺寸。</returns>
    public static ResizeOutcome Apply(IntPtr hwnd, PcClientWindowSize size)
    {
        var (targetWidth, targetHeight) = GetTargetSize(size);
        var window = (HWND)hwnd;
        var outcome = new ResizeOutcome(ResizeResult.Failed, 0, 0, targetWidth, targetHeight);
        if (targetWidth == 0 || !PInvoke.IsWindow(window))
        {
            return outcome;
        }

        // 目标是客户区大小，窗口矩形需加上边框；无边框窗口的边框为 0
        RECT frame = default;
        _ = PInvoke.AdjustWindowRectEx(
            ref frame,
            (WINDOW_STYLE)PInvoke.GetWindowLong(window, WINDOW_LONG_PTR_INDEX.GWL_STYLE),
            false,
            (WINDOW_EX_STYLE)PInvoke.GetWindowLong(window, WINDOW_LONG_PTR_INDEX.GWL_EXSTYLE));
        int frameWidth = frame.right - frame.left;
        int frameHeight = frame.bottom - frame.top;

        bool iconic = PInvoke.IsIconic(window);
        var placement = new WINDOWPLACEMENT { length = (uint)Marshal.SizeOf<WINDOWPLACEMENT>() };

        int clientWidth;
        int clientHeight;
        RECT current;
        if (iconic)
        {
            if (!PInvoke.GetWindowPlacement(window, ref placement))
            {
                LogWin32Failure("get game window placement", hwnd);
                return outcome;
            }

            // 最小化窗口的 GetWindowRect 是图标坐标、GetClientRect 为空，能调整的是还原后的尺寸，
            // 按 rcNormalPosition（工作区坐标）扣掉边框换算客户区
            current = placement.rcNormalPosition;
            clientWidth = current.right - current.left - frameWidth;
            clientHeight = current.bottom - current.top - frameHeight;
        }
        else if (!PInvoke.GetClientRect(window, out var client) || !PInvoke.GetWindowRect(window, out current))
        {
            LogWin32Failure("get game window rect", hwnd);
            return outcome;
        }
        else
        {
            clientWidth = client.right;
            clientHeight = client.bottom;
        }

        outcome = outcome with { OriginalWidth = clientWidth, OriginalHeight = clientHeight };
        if (clientWidth == targetWidth && clientHeight == targetHeight)
        {
            return outcome with { Result = ResizeResult.AlreadyTarget };
        }

        // 游戏窗口锁定纵横比，非 16:9 的窗口缩放不到目标大小；留少量余量容纳取整误差（如 1366x768）
        if (clientWidth <= 0 || clientHeight <= 0 ||
            Math.Abs((clientWidth * 9) - (clientHeight * 16)) > Math.Max(clientWidth, clientHeight) / 10)
        {
            return outcome with { Result = ResizeResult.NotAspectRatio };
        }

        var target = new RECT {
            left = current.left,
            top = current.top,
            right = current.left + targetWidth + frameWidth,
            bottom = current.top + targetHeight + frameHeight,
        };

        if (iconic)
        {
            // 最小化窗口保持最小化，只改还原尺寸。
            // rcNormalPosition 是工作区坐标，与屏幕坐标不通用，这里保持原左上角，不做屏幕内收
            placement.rcNormalPosition = target;
            if (!PInvoke.SetWindowPlacement(window, in placement))
            {
                LogWin32Failure("set game window placement", hwnd);
                return outcome;
            }

            return outcome with { Result = ResizeResult.Resized };
        }

        ClampToWorkArea(window, ref target);

        // 窗口一旦被改动，之后任何失败路径都要还原到调整前的窗口，不留一个改了一半的尺寸
        bool changed = false;

        void RestoreOriginal()
        {
            if (changed)
            {
                _ = ApplyOuterRect(window, current, hwnd);
            }
        }

        for (int attempt = 0; attempt < MaxAttempts; attempt++)
        {
            if (attempt > 0)
            {
                System.Threading.Thread.Sleep(RetryDelayMilliseconds);
            }

            if (!ApplyOuterRect(window, target, hwnd))
            {
                RestoreOriginal();
                return outcome;
            }

            changed = true;

            if (!PInvoke.GetClientRect(window, out var client))
            {
                LogWin32Failure("get game window client rect", hwnd);
                RestoreOriginal();
                return outcome;
            }

            // 游戏可能改写请求的尺寸，按实际客户区与目标的差值修正后重试
            int widthDelta = targetWidth - client.right;
            int heightDelta = targetHeight - client.bottom;
            if (widthDelta == 0 && heightDelta == 0)
            {
                return outcome with { Result = ResizeResult.Resized };
            }

            target.right += widthDelta;
            target.bottom += heightDelta;
            ClampToWorkArea(window, ref target);
        }

        // 始终到不了目标大小（如游戏只接受固定档位）
        RestoreOriginal();
        return outcome;
    }

    /// <summary>
    /// Gets <paramref name="size"/> 对应的目标客户区大小，未启用调整时为 0x0。
    /// </summary>
    /// <param name="size">目标客户区大小。</param>
    /// <returns>目标客户区的宽与高。</returns>
    public static (int Width, int Height) GetTargetSize(PcClientWindowSize size) => size switch
    {
        PcClientWindowSize.Size1280x720 => (1280, 720),
        PcClientWindowSize.Size1920x1080 => (1920, 1080),
        _ => (0, 0),
    };

    /// <summary>
    /// 读取窗口当前的客户区大小，窗口已失效、最小化或读取失败时为 null。
    /// </summary>
    /// <param name="hwnd">窗口句柄。</param>
    /// <returns>客户区的宽与高。</returns>
    public static (int Width, int Height)? GetClientSize(IntPtr hwnd)
    {
        var window = (HWND)hwnd;
        if (!PInvoke.IsWindow(window) || PInvoke.IsIconic(window) || !PInvoke.GetClientRect(window, out var client) ||
            client.right <= 0 || client.bottom <= 0)
        {
            return null;
        }

        return (client.right, client.bottom);
    }

    /// <summary>
    /// 把窗口矩形设为指定的外框矩形。
    /// </summary>
    /// <param name="window">窗口句柄。</param>
    /// <param name="rect">目标外框矩形。</param>
    /// <param name="hwnd">仅用于日志的窗口句柄。</param>
    /// <returns>是否设置成功。</returns>
    private static bool ApplyOuterRect(HWND window, RECT rect, IntPtr hwnd)
    {
        if (PInvoke.SetWindowPos(window, default, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, ResizeFlags))
        {
            return true;
        }

        LogWin32Failure("resize game window", hwnd);
        return false;
    }

    /// <summary>
    /// 把窗口矩形尽量收进窗口所在显示器的工作区：调整后超出屏幕的部分不可见，前台截图方式会截不全。
    /// 目标大小放不进工作区时保持左上角贴边。
    /// </summary>
    /// <param name="window">窗口句柄。</param>
    /// <param name="rect">待调整的窗口矩形，尺寸不变，仅移动位置。</param>
    private static void ClampToWorkArea(HWND window, ref RECT rect)
    {
        HMONITOR monitor = PInvoke.MonitorFromWindow(window, MONITOR_FROM_FLAGS.MONITOR_DEFAULTTONEAREST);
        var info = new MONITORINFO { cbSize = (uint)Marshal.SizeOf<MONITORINFO>() };
        if (monitor == default || !PInvoke.GetMonitorInfo(monitor, ref info))
        {
            return;
        }

        RECT work = info.rcWork;
        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;
        rect.left = Math.Clamp(rect.left, work.left, Math.Max(work.left, work.right - width));
        rect.top = Math.Clamp(rect.top, work.top, Math.Max(work.top, work.bottom - height));
        rect.right = rect.left + width;
        rect.bottom = rect.top + height;
    }

    private static void LogWin32Failure(string operation, IntPtr hwnd)
    {
        _logger.Warning("Failed to {Operation}, hwnd: {Hwnd}, last_error: {LastError}", operation, hwnd, Marshal.GetLastWin32Error());
    }
}
