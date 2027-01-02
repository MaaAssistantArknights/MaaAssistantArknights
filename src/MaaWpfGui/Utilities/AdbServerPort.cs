// <copyright file="AdbServerPort.cs" company="MaaAssistantArknights">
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
using System.ComponentModel;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using System.Windows;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using Serilog;

namespace MaaWpfGui.Utilities;

/// <summary>
/// 检测 ADB Server 默认端口是否被 Windows 保留，并提供修复。
/// </summary>
public static class AdbServerPort
{
    private static readonly ILogger _logger = Log.ForContext(typeof(AdbServerPort));

    private const int Port = 5037;

    // winnat 可能正占用包含该端口的动态保留范围，需先停止才能添加固定保留
    private static readonly string _reserveCommand =
        $"/c net stop winnat & netsh int ipv4 add excludedportrange protocol=tcp startport={Port} numberofports=1 & net start winnat";

    private static int _prompting;

    /// <summary>
    /// 检查端口是否无权绑定。端口被 ADB 正常占用时错误码为 AddressAlreadyInUse，不会误判。
    /// </summary>
    /// <returns>端口是否可能被 Windows 保留。</returns>
    public static bool IsReserved()
    {
        // 用户已通过环境变量改用其他 ADB Server 端口
        if (Environment.GetEnvironmentVariable("ADB_SERVER_SOCKET") is not null
            || Environment.GetEnvironmentVariable("ANDROID_ADB_SERVER_PORT") is not null)
        {
            return false;
        }

        try
        {
            using var listener = new TcpListener(IPAddress.Loopback, Port);
            listener.Start();
            return false;
        }
        catch (SocketException e)
        {
            _logger.Information("Binding ADB server port {Port} failed: {Error}", Port, e.SocketErrorCode);
            return e.SocketErrorCode == SocketError.AccessDenied;
        }
    }

    /// <summary>
    /// 说明修复内容，并在用户确认后以管理员权限执行。会阻塞至用户选择，勿在 UI 线程调用。
    /// </summary>
    public static void PromptReserve()
    {
        // 定时任务可能在弹窗未关闭时再次连接失败，避免重复弹出
        if (Interlocked.Exchange(ref _prompting, 1) == 1)
        {
            return;
        }

        try
        {
            var result = MessageBoxHelper.Show(
                LocalizationHelper.GetString("Connection.AdbPortReserved.Tip"),
                LocalizationHelper.GetString("Connection.ConnectFailed"),
                MessageBoxButton.YesNo,
                MessageBoxImage.Warning,
                yes: LocalizationHelper.GetString("Connection.AdbPortReserved.Fix"));
            if (result != MessageBoxResult.Yes)
            {
                return;
            }

            if (Reserve())
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.AdbPortReserved.FixSucceeded"), UiLogColor.Success);
            }
            else
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.AdbPortReserved.FixFailed"), UiLogColor.Error);
            }
        }
        finally
        {
            Interlocked.Exchange(ref _prompting, 0);
        }
    }

    private static bool Reserve()
    {
        try
        {
            using var process = Process.Start(new ProcessStartInfo {
                FileName = "cmd.exe",
                Arguments = _reserveCommand,
                WorkingDirectory = Environment.SystemDirectory,
                UseShellExecute = true,
                Verb = "runas",
            });
            process?.WaitForExit();
        }
        catch (Win32Exception e)
        {
            // 用户在 UAC 弹窗中选择了否
            _logger.Warning(e, "Failed to start the ADB server port reservation command");
            return false;
        }

        return !IsReserved();
    }
}
