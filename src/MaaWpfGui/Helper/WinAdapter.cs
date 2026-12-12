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
using System.Text;
using System.Threading.Tasks;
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
    private static readonly TimeSpan DefaultAdbCommandTimeout = TimeSpan.FromSeconds(10);

    private const int ProcessWaitPollIntervalMs = 100;
    private const int OutputDrainTimeoutMs = 1000;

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
        return QueryAdbDevices(adbPath).Addresses;
    }

    /// <summary>
    /// Queries online ADB device addresses with a bounded timeout and optional cancellation check.
    /// </summary>
    /// <param name="adbPath">The ADB executable path.</param>
    /// <param name="timeout">Maximum time to wait for the ADB command to complete.</param>
    /// <param name="shouldStop">Optional callback polled to abort the command early.</param>
    /// <param name="logOutput">Whether to log the raw ADB devices output.</param>
    /// <returns>Whether the command completed successfully and the list of online device addresses.</returns>
    public static (bool Completed, List<string> Addresses) QueryAdbDevices(
        string adbPath,
        TimeSpan? timeout = null,
        Func<bool>? shouldStop = null,
        bool logOutput = true)
    {
        var (completed, output) = RunAdbCommand(adbPath, "devices", timeout ?? DefaultAdbCommandTimeout, shouldStop);
        if (!completed)
        {
            return (false, []);
        }

        if (logOutput)
        {
            _logger.Information("ADB devices output: {Output}", output);
        }

        return (true, ParseAdbAddresses(output));
    }

    /// <summary>
    /// Executes an ADB command.
    /// </summary>
    /// <param name="adbPath">adb path</param>
    /// <param name="command">adb command</param>
    /// <returns>output</returns>
    public static string ExecuteAdbCommand(string adbPath, string command)
    {
        return RunAdbCommand(adbPath, command, DefaultAdbCommandTimeout).StandardOutput;
    }

    private static List<string> ParseAdbAddresses(string output)
    {
        var addresses = new List<string>();
        foreach (var rawLine in output.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries))
        {
            if (rawLine.StartsWith("List of devices attached", StringComparison.Ordinal))
            {
                continue;
            }

            var parts = rawLine.Split('\t', StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length >= 2 && parts[1].Trim().Equals("device", StringComparison.Ordinal))
            {
                addresses.Add(parts[0].Trim());
            }
        }

        return addresses;
    }

    private static (bool Completed, string StandardOutput) RunAdbCommand(
        string adbPath,
        string command,
        TimeSpan timeout,
        Func<bool>? shouldStop = null)
    {
        if (string.IsNullOrEmpty(adbPath) || timeout <= TimeSpan.Zero || shouldStop?.Invoke() == true)
        {
            return (false, string.Empty);
        }

        try
        {
            using var process = new Process
            {
                StartInfo = new()
                {
                    FileName = adbPath,
                    Arguments = command,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                },
            };

            var outputLock = new object();
            var standardOutput = new StringBuilder();
            var standardError = new StringBuilder();
            var stdoutCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            var stderrCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

            process.OutputDataReceived += (_, e) => {
                if (e.Data is null)
                {
                    stdoutCompleted.TrySetResult();
                    return;
                }

                lock (outputLock)
                {
                    standardOutput.AppendLine(e.Data);
                }
            };

            process.ErrorDataReceived += (_, e) => {
                if (e.Data is null)
                {
                    stderrCompleted.TrySetResult();
                    return;
                }

                lock (outputLock)
                {
                    standardError.AppendLine(e.Data);
                }
            };

            process.Start();
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();

            var startTimestamp = Stopwatch.GetTimestamp();
            while (true)
            {
                if (shouldStop?.Invoke() == true)
                {
                    TryKillProcess(process, adbPath, command, "cancelled");
                    return (false, string.Empty);
                }

                var remaining = timeout - Stopwatch.GetElapsedTime(startTimestamp);
                if (remaining <= TimeSpan.Zero)
                {
                    TryKillProcess(process, adbPath, command, "timed out");
                    return (false, string.Empty);
                }

                var waitMs = (int)Math.Min(ProcessWaitPollIntervalMs, Math.Ceiling(remaining.TotalMilliseconds));
                if (process.WaitForExit(waitMs))
                {
                    break;
                }
            }

            // 进程退出后短暂等待异步输出排空；设上限以防派生的 adb daemon 继承了管道句柄导致永久挂起
            var drainTask = Task.WhenAll(stdoutCompleted.Task, stderrCompleted.Task);
            var drainStart = Stopwatch.GetTimestamp();
            while (!drainTask.IsCompleted && Stopwatch.GetElapsedTime(drainStart).TotalMilliseconds < OutputDrainTimeoutMs)
            {
                if (shouldStop?.Invoke() == true)
                {
                    return (false, string.Empty);
                }

                drainTask.Wait(ProcessWaitPollIntervalMs);
            }

            string stdoutText;
            string stderrText;
            lock (outputLock)
            {
                stdoutText = standardOutput.ToString();
                stderrText = standardError.ToString();
            }

            if (stdoutText.Contains("daemon started successfully", StringComparison.Ordinal) ||
                stderrText.Contains("daemon started successfully", StringComparison.Ordinal))
            {
                _logger.Information("ADB server started by {AdbPath}", adbPath);
            }

            if (process.ExitCode != 0)
            {
                _logger.Warning(
                    "ADB command {Command} using {AdbPath} exited with code {ExitCode}: {ErrorOutput}",
                    command,
                    adbPath,
                    process.ExitCode,
                    stderrText.Trim());
                return (false, stdoutText);
            }

            return (true, stdoutText);
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to execute ADB command {Command} using {AdbPath}", command, adbPath);
            return (false, string.Empty);
        }
    }

    private static void TryKillProcess(Process process, string adbPath, string command, string reason)
    {
        try
        {
            if (!process.HasExited)
            {
                process.Kill();
                process.WaitForExit(1000);
            }
        }
        catch (InvalidOperationException)
        {
            // 进程已在终止前退出
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to terminate ADB command {Command} using {AdbPath} after {Reason}", command, adbPath, reason);
        }

        _logger.Warning("ADB command {Command} using {AdbPath} {Reason}", command, adbPath, reason);
    }
}
