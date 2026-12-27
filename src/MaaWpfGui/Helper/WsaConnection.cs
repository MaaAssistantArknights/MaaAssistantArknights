// <copyright file="WsaConnection.cs" company="MaaAssistantArknights">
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
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Runtime.InteropServices;

namespace MaaWpfGui.Helper;

/// <summary>
/// Detects a running Windows Subsystem for Android (WSA) instance and resolves its listening ADB address.
/// Supports both the default port (58526) and custom ADB ports exposed by WsaClient.exe.
/// </summary>
internal static class WsaConnection
{
    private const int DefaultWsaAdbPort = 58526;
    private const int AfInet = 2;
    private const int AfInet6 = 23;
    private const int TcpTableOwnerPidListener = 3;

    public static string DefaultWsaAdbAddress => $"127.0.0.1:{DefaultWsaAdbPort.ToString(CultureInfo.InvariantCulture)}";

    /// <summary>
    /// Ports that WSA builds are known to use for the ADB bridge, in preference order.
    /// WSA-AOSP16 (r45) exposes 55826 instead of the historical 58526.
    /// </summary>
    private static readonly int[] KnownWsaAdbPorts = [DefaultWsaAdbPort, 55826, 58525, 58527];

    public static bool IsWsaProcessName(string processName) =>
        processName.Equals("WsaClient", StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Queries the listening TCP ports owned by a single WsaClient.exe process.
    /// WSA listens on a dual-stack socket, so both the IPv4 and the IPv6 TCP tables must be inspected.
    /// </summary>
    /// <param name="processId">The PID of WsaClient.exe.</param>
    /// <returns>127.0.0.1:&lt;port&gt; if the process owns a listening port; otherwise null.</returns>
    public static string? TryGetListeningAdbAddress(int processId)
    {
        var port = FindListeningPort(processId);
        return port.HasValue ? $"127.0.0.1:{port.Value.ToString(CultureInfo.InvariantCulture)}" : null;
    }

    /// <summary>
    /// Queries the listening TCP ports owned by WsaClient.exe and picks the most likely ADB bridge port.
    /// Falls back to the historical default 58526 when no listening port is found.
    /// </summary>
    /// <param name="processId">The PID of WsaClient.exe.</param>
    /// <returns>127.0.0.1:&lt;port&gt; for ADB connection.</returns>
    public static string GetListeningAdbAddress(int processId)
    {
        return TryGetListeningAdbAddress(processId) ?? DefaultWsaAdbAddress;
    }

    /// <summary>
    /// Finds a usable adb executable. WSA has no bundled adb, so without this the auto-detected
    /// WSA entry would have an empty AdbPath and DetectAdbConfig would abort with "AdbException".
    /// </summary>
    /// <returns>Full path of adb.exe, or null.</returns>
    public static string? FindAdbExecutable()
    {
        var candidates = new List<string>
        {
            // 优先匹配 ｢强制替换 ADB｣ 解压到安装目录的内置 adb
            Path.Combine(PathsHelper.BaseDir, "adb", "platform-tools", "adb.exe"),
        };

        var localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (!string.IsNullOrEmpty(localAppData))
        {
            candidates.Add(Path.Combine(localAppData, @"Android\Sdk\platform-tools\adb.exe"));
        }

        var programFiles = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
        if (!string.IsNullOrEmpty(programFiles))
        {
            candidates.Add(Path.Combine(programFiles, @"Android\platform-tools\adb.exe"));
        }

        var path = Environment.GetEnvironmentVariable("PATH") ?? string.Empty;
        foreach (var dir in path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            try
            {
                candidates.Add(Path.Combine(dir.Trim(), "adb.exe"));
            }
            catch (ArgumentException)
            {
                // 忽略 PATH 中的非法路径片段
            }
        }

        foreach (var candidate in candidates)
        {
            if (!string.IsNullOrWhiteSpace(candidate) && File.Exists(candidate))
            {
                return candidate;
            }
        }

        return null;
    }

    private static int? FindListeningPort(int processId)
    {
        var ports = new HashSet<int>();
        CollectPorts4(processId, ports);
        CollectPorts6(processId, ports);
        if (ports.Count == 0)
        {
            return null;
        }

        foreach (var known in KnownWsaAdbPorts)
        {
            if (ports.Contains(known))
            {
                return known;
            }
        }

        // 没有已知端口时取最小的非特权端口：ADB 桥接端口通常远小于 WSA 自己的多媒体/串流端口
        var highPorts = ports.Where(p => p >= 1024).OrderBy(p => p).ToList();
        if (highPorts.Count > 0)
        {
            return highPorts[0];
        }

        return ports.OrderBy(p => p).First();
    }

    private static void CollectPorts4(int processId, HashSet<int> ports)
    {
        var rows = ReadTcpTable(AfInet, StructSize4);
        if (rows == IntPtr.Zero)
        {
            return;
        }

        try
        {
            int rowCount = Marshal.ReadInt32(rows);
            int rowSize = Marshal.SizeOf<MibTcpRowOwnerPid>();
            var rowPtr = IntPtr.Add(rows, sizeof(int));
            for (int i = 0; i < rowCount; i++)
            {
                var row = Marshal.PtrToStructure<MibTcpRowOwnerPid>(rowPtr);
                rowPtr = IntPtr.Add(rowPtr, rowSize);
                if (row.OwningPid == processId)
                {
                    ports.Add(NetworkToHostPort(row.LocalPort));
                }
            }
        }
        finally
        {
            Marshal.FreeHGlobal(rows);
        }
    }

    private static void CollectPorts6(int processId, HashSet<int> ports)
    {
        var rows = ReadTcpTable(AfInet6, StructSize6);
        if (rows == IntPtr.Zero)
        {
            return;
        }

        try
        {
            int rowCount = Marshal.ReadInt32(rows);
            int rowSize = Marshal.SizeOf<MibTcp6RowOwnerPid>();
            var rowPtr = IntPtr.Add(rows, sizeof(int));
            for (int i = 0; i < rowCount; i++)
            {
                var row = Marshal.PtrToStructure<MibTcp6RowOwnerPid>(rowPtr);
                rowPtr = IntPtr.Add(rowPtr, rowSize);
                if (row.OwningPid == processId)
                {
                    ports.Add(NetworkToHostPort(row.LocalPort));
                }
            }
        }
        finally
        {
            Marshal.FreeHGlobal(rows);
        }
    }

    private static IntPtr ReadTcpTable(int addressFamily, int rowSizeHint)
    {
        _ = rowSizeHint;
        try
        {
            int bufferSize = 0;
            _ = GetExtendedTcpTable(IntPtr.Zero, ref bufferSize, false, addressFamily, TcpTableOwnerPidListener, 0);
            if (bufferSize <= 0)
            {
                return IntPtr.Zero;
            }

            IntPtr buffer = Marshal.AllocHGlobal(bufferSize);
            if (GetExtendedTcpTable(buffer, ref bufferSize, false, addressFamily, TcpTableOwnerPidListener, 0) != 0)
            {
                Marshal.FreeHGlobal(buffer);
                return IntPtr.Zero;
            }

            return buffer;
        }
        catch (EntryPointNotFoundException)
        {
            return IntPtr.Zero;
        }
        catch (DllNotFoundException)
        {
            return IntPtr.Zero;
        }
    }

    private static int NetworkToHostPort(uint localPort) =>
        (ushort)IPAddress.NetworkToHostOrder((short)localPort);

    private static readonly int StructSize4 = Marshal.SizeOf<MibTcpRowOwnerPid>();
    private static readonly int StructSize6 = Marshal.SizeOf<MibTcp6RowOwnerPid>();

    [DllImport("iphlpapi.dll", SetLastError = true)]
    private static extern uint GetExtendedTcpTable(
        IntPtr pTcpTable,
        ref int pdwSize,
        bool bOrder,
        int ulAf,
        int tableClass,
        uint reserved);

    [StructLayout(LayoutKind.Sequential)]
    private struct MibTcpRowOwnerPid
    {
        public uint State;
        public uint LocalAddr;
        public uint LocalPort;
        public uint RemoteAddr;
        public uint RemotePort;
        public int OwningPid;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MibTcp6RowOwnerPid
    {
        public uint LocalAddr0;
        public uint LocalAddr1;
        public uint LocalAddr2;
        public uint LocalAddr3;
        public uint LocalScopeId;
        public uint LocalPort;
        public uint RemoteAddr0;
        public uint RemoteAddr1;
        public uint RemoteAddr2;
        public uint RemoteAddr3;
        public uint RemoteScopeId;
        public uint RemotePort;
        public uint State;
        public int OwningPid;
    }
}
