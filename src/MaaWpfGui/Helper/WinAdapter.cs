// <copyright file="WinAdapter.cs" company="MaaAssistantArknights">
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
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Management;
using MaaWpfGui.Constants.Enums;
using Microsoft.Win32;
using Serilog;

namespace MaaWpfGui.Helper;

/// <summary>
/// The emulator adapter.
/// </summary>
public class WinAdapter
{
    private static readonly ILogger _logger = Log.ForContext<WinAdapter>();

    public sealed class DetectedEmulatorInfo(ConnectConfig emulatorName, string? adbPath, string? address = null, string? rootPath = null)
    {
        public ConnectConfig EmulatorName { get; } = emulatorName;

        public string? AdbPath { get; } = adbPath;

        public string? Address { get; } = address;

        /// <summary>
        /// Gets the ModAVD root directory (ModAVD only).
        /// </summary>
        public string? RootPath { get; } = rootPath;

        public string SelectionDisplayText => (string.IsNullOrEmpty(AdbPath)
            ? EmulatorName.ToString()
            : $"{EmulatorName} ({AdbPath})") + (Address == null ? string.Empty : $" - {Address}");
    }

    private static readonly Dictionary<string, ConnectConfig> _emulatorIdDict = new()
    {
        { "HD-Player", ConnectConfig.BlueStacks },
        { "dnplayer", ConnectConfig.LDPlayer },
        { "Nox", ConnectConfig.Nox },
        { "MuMuPlayer", ConnectConfig.MuMuEmulator12 },
        { "MuMuNxDevice", ConnectConfig.MuMuEmulator12 },
        { "nemux-shell-winui", ConnectConfig.MuMuArm },
        { "MEmu", ConnectConfig.XYAZ },
    };

    private static readonly Dictionary<ConnectConfig, List<string>> _adbRelativePathDict = new()
    {
        {
            ConnectConfig.BlueStacks, [
                @".\HD-Adb.exe",
                @".\Engine\ProgramFiles\HD-Adb.exe"
            ]
        },
        { ConnectConfig.LDPlayer, [@".\adb.exe"] },
        { ConnectConfig.Nox, [@".\nox_adb.exe"] },
        {
            ConnectConfig.MuMuEmulator12, [
                @"..\..\..\nx_main\adb.exe",

                @"..\vmonitor\bin\adb_server.exe",
                @"..\..\MuMu\emulator\nemu\vmonitor\bin\adb_server.exe",
                @".\adb.exe"
            ]
        },
        { ConnectConfig.XYAZ, [@".\adb.exe"] },
        { ConnectConfig.MuMuArm, [@".\adb.exe"] },
    };

    /// <summary>
    /// Refreshes emulator information.
    /// </summary>
    /// <returns>The detected emulator infos.</returns>
    public List<DetectedEmulatorInfo> RefreshEmulatorsInfo()
    {
        var allProcess = Process.GetProcesses();
        var emulators = new List<DetectedEmulatorInfo>();
        var detectedEmulators = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        bool hasWsaProcess = false;
        bool hasWsaListeningPort = false;
        string? wsaAdbPath = null;
        foreach (var process in allProcess)
        {
            if (ModAvdConnection.IsEmulatorProcessName(process.ProcessName))
            {
                var modAvd = GetModAvdInfo(process);
                if (modAvd != null && detectedEmulators.Add($"{ConnectConfig.ModAVD}\n{modAvd.AdbPath}\n{modAvd.Address}"))
                {
                    emulators.Add(modAvd);
                }

                continue;
            }

            if (WsaConnection.IsWsaProcessName(process.ProcessName))
            {
                hasWsaProcess = true;
                var wsaAddress = WsaConnection.TryGetListeningAdbAddress(process.Id);
                if (wsaAddress != null)
                {
                    hasWsaListeningPort = true;

                    // WSA 本身不附带 adb，必须外部解析；否则 DetectAdbConfig 会因 AdbPath 为空直接失败
                    wsaAdbPath ??= WsaConnection.FindAdbExecutable();
                    if (detectedEmulators.Add($"{ConnectConfig.WSA}\n{wsaAdbPath}\n{wsaAddress}"))
                    {
                        emulators.Add(new DetectedEmulatorInfo(ConnectConfig.WSA, wsaAdbPath, wsaAddress));
                    }
                }

                continue;
            }

            if (!_emulatorIdDict.TryGetValue(process.ProcessName, out var emulatorId))
            {
                continue;
            }

            var processPath = process.MainModule?.FileName;
            var adbPath = GetAdbPathByProcessPath(processPath, emulatorId);
            var address = emulatorId == ConnectConfig.MuMuArm
                ? GetMuMuArmAddress(process.Id, processPath)
                : null;
            var detectionKey = $"{emulatorId}\n{adbPath}\n{address}";
            if (detectedEmulators.Add(detectionKey))
            {
                emulators.Add(new DetectedEmulatorInfo(emulatorId, adbPath, address));
            }
        }

        // WSA 常驻多个 WsaClient.exe 进程且通常仅其一监听 ADB 端口；仅当全部进程均未查到监听端口时回退默认端口
        if (hasWsaProcess && !hasWsaListeningPort)
        {
            wsaAdbPath ??= WsaConnection.FindAdbExecutable();
            var fallbackAddress = WsaConnection.DefaultWsaAdbAddress;
            if (detectedEmulators.Add($"{ConnectConfig.WSA}\n{wsaAdbPath}\n{fallbackAddress}"))
            {
                emulators.Add(new DetectedEmulatorInfo(ConnectConfig.WSA, wsaAdbPath, fallbackAddress));
            }
        }

        var androwsAdbPath = GetAndrowsAdbPathFromRegistry();
        if (androwsAdbPath != null && detectedEmulators.Add($"Androws\n{androwsAdbPath}"))
        {
            emulators.Add(new DetectedEmulatorInfo(ConnectConfig.Androws, androwsAdbPath));
        }

        return emulators;
    }

    private static string? GetMuMuArmAddress(int processId, string? processPath)
    {
        var commandLine = GetCommandLine(processId);
        return commandLine == null ? null : MuMuArmConnection.GetAddress(processPath, commandLine);
    }

    /// <summary>
    /// Gets a running ModAVD instance: the emulator process of a ModAVD root, with the adb port from its command line.
    /// </summary>
    /// <param name="process">A qemu-system-x86_64 process.</param>
    /// <returns>The instance, or null when the process is not a ModAVD instance or cannot be read.</returns>
    private static DetectedEmulatorInfo? GetModAvdInfo(Process process)
    {
        string? processPath;
        try
        {
            processPath = process.MainModule?.FileName;
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to read the path of emulator process {ProcessId}", process.Id);
            return null;
        }

        var root = ModAvdConnection.GetRoot(processPath);
        if (root == null)
        {
            return null;
        }

        var address = ModAvdConnection.GetAddress(GetCommandLine(process.Id));
        if (address == null)
        {
            return null;
        }

        return new(ConnectConfig.ModAVD, ModAvdConnection.GetAdbPath(root), address, root);
    }

    private static string? GetCommandLine(int processId)
    {
        try
        {
            using var searcher = new ManagementObjectSearcher($"SELECT CommandLine FROM Win32_Process WHERE ProcessId = {processId}");
            using var results = searcher.Get();
            foreach (ManagementObject result in results)
            {
                using (result)
                {
                    return result["CommandLine"] as string;
                }
            }
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to read the command line of process {ProcessId}", processId);
        }

        return null;
    }

    /// <summary>
    /// Gets the ADB path for Androws emulator from Windows Registry.
    /// Androws runs as an elevated process, so its path cannot be obtained via process.MainModule.
    /// </summary>
    /// <returns>The ADB executable path, or null if Androws is not installed.</returns>
    private static string? GetAndrowsAdbPathFromRegistry()
    {
        try
        {
            using var installKey = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Tencent\Androws");
            if (installKey == null)
            {
                return null;
            }

            var installPath = installKey.GetValue("InstallPath") as string;
            if (string.IsNullOrEmpty(installPath))
            {
                return null;
            }

            using var appKey = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Tencent\Androws\Androws");
            var version = appKey?.GetValue("Version") as string;
            if (string.IsNullOrEmpty(version))
            {
                return null;
            }

            var adbPath = Path.Combine(installPath, "Application", version, "adb.exe");
            return File.Exists(adbPath) ? adbPath : null;
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to get Androws adb path from registry");
            return null;
        }
    }

    /// <summary>
    /// Gets the preferred ADB path for a process.
    /// </summary>
    /// <param name="processPath">The emulator executable path.</param>
    /// <param name="emulatorName">The name of the emulator.</param>
    /// <returns>The ADB path of the emulator.</returns>
    private static string? GetAdbPathByProcessPath(string? processPath, ConnectConfig emulatorName)
    {
        var processDirectory = Path.GetDirectoryName(processPath);
        if (string.IsNullOrEmpty(processDirectory))
        {
            return null;
        }

        return _adbRelativePathDict[emulatorName]
            .Select(path => Path.GetFullPath(Path.Combine(processDirectory, path)))
            .FirstOrDefault(File.Exists);
    }

    /// <summary>
    /// Gets ADB addresses by an ADB path.
    /// </summary>
    /// <param name="adbPath">The ADB path.</param>
    /// <returns>The list of ADB addresses.</returns>
    public static List<string> GetAdbAddresses(string adbPath)
    {
        string output = ExecuteAdbCommand(adbPath, "devices");
        _logger.Information(output);
        var lines = output.Split('\r', '\n');
        return [.. lines
            .Where(line => !line.StartsWith("List of devices attached") &&
                           !string.IsNullOrWhiteSpace(line) &&
                           line.Contains("device"))
            .Select(line => line.Split('\t')[0])];
    }

    /// <summary>
    /// Executes an ADB command.
    /// </summary>
    /// <param name="adbPath">adb path</param>
    /// <param name="command">adb command</param>
    /// <returns>output</returns>
    public static string ExecuteAdbCommand(string adbPath, string command)
    {
        try
        {
            var process = new Process
            {
                StartInfo = new()
                {
                    FileName = adbPath,
                    Arguments = command,
                    RedirectStandardOutput = true,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                },
            };

            process.Start();
            string output = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            return output;
        }
        catch (Exception e)
        {
            _logger.Error(e, "WinAdapter operation failed");
            return string.Empty;
        }
    }
}
