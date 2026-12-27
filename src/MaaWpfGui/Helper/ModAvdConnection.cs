// <copyright file="ModAvdConnection.cs" company="MaaAssistantArknights">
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
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.RegularExpressions;
using Newtonsoft.Json.Linq;
using Serilog;

namespace MaaWpfGui.Helper;

/// <summary>
/// Detects running ModAVD instances from their process arguments.
/// Uses the ModAVD CLI to identify the instance to start or stop.
/// </summary>
internal static class ModAvdConnection
{
    private static readonly ILogger _logger = Log.ForContext(typeof(ModAvdConnection));

    // The emulator process: <root>\sdk\emulator\engine-next\bin\qemu-system-x86_64[-headless].exe
    private const int RootLevelsAboveProcessDirectory = 4;

    private const string RootMarkerFile = "mas-avd.json";

    private static readonly string _adbRelativePath = Path.Combine("sdk", "platform-tools", "adb.exe");

    // Only read host_port from the ADB device, not from other QEMU devices.
    private static readonly Regex _adbPortRegex = new(
        @"(?:^|\s)""?-device""?\s+""?virtio-goldfish-adb,(?:[^,\s""]+,)*host_port=(?<adb>[0-9]+)(?=$|[,\s""])",
        RegexOptions.CultureInvariant,
        TimeSpan.FromSeconds(1));

    // The manager and CLI share a file name. Only the executable under tools accepts the CLI arguments.
    public static bool IsCli(string path) =>
        string.Equals(Path.GetFileName(path), "modavd.exe", StringComparison.OrdinalIgnoreCase) &&
        string.Equals(Path.GetFileName(Path.GetDirectoryName(path)), "tools", StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Resolves the instance to start or stop. An empty address selects an instance only when there is exactly one.
    /// </summary>
    /// <param name="cli">Path to the ModAVD CLI.</param>
    /// <param name="address">ADB endpoint or emulator serial.</param>
    /// <param name="manualIndex">Explicit instance index, or null to match the address.</param>
    /// <returns>The instance index, or null if the target cannot be determined.</returns>
    public static int? ResolveIndex(string cli, string address, int? manualIndex)
    {
        if (manualIndex.HasValue)
        {
            return manualIndex >= 0 ? manualIndex : null;
        }

        if (!RunCli(cli, "--json list", 10000, out var output))
        {
            return null;
        }

        try
        {
            // Even powered-off instances have both addresses. The port base varies by installation.
            var instances = JObject.Parse(output)["data"]?["instances"] as JArray ?? [];

            // Before the first boot, auto-detection may not have populated the address yet.
            var noAddress = string.IsNullOrWhiteSpace(address);
            var endpoint = address.Replace("localhost:", "127.0.0.1:", StringComparison.OrdinalIgnoreCase);
            foreach (var instance in instances)
            {
                if (noAddress ? instances.Count == 1 : endpoint == (string?)instance["adb_address"] || endpoint == (string?)instance["serial"])
                {
                    var index = (int?)instance["index"];
                    return index >= 0 ? index : null;
                }
            }

            _logger.Warning("No ModAVD instance matches {Address}", address);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Cannot parse ModAVD instance list");
        }

        return null;
    }

    /// <summary>
    /// Builds the arguments to boot ModAVD and launch the game using the package name from the core resources.
    /// </summary>
    /// <param name="index">ModAVD instance index.</param>
    /// <param name="headless">Whether to boot without an emulator window.</param>
    /// <param name="client">Client key in the packageName mapping.</param>
    /// <returns>The CLI arguments, or an empty string if no valid package name is available.</returns>
    public static string GetStartCommand(int index, bool headless, string client)
    {
        try
        {
            var config = JObject.Parse(File.ReadAllText(Path.Combine(PathsHelper.ResourceDir, "config.json")));
            var package = (string?)config["packageName"]?[client];
            if (!string.IsNullOrWhiteSpace(package) && Regex.IsMatch(package, @"\A[A-Za-z0-9_.]+\z", RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1)))
            {
                return $"start {index} {(headless ? "--headless" : "--window")} --launch {package}";
            }

            _logger.Warning("No game package configured for {Client}", client);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Cannot load game package for {Client}", client);
        }

        return string.Empty;
    }

    public static bool Stop(string cli, int index) => RunCli(cli, $"stop {index}", 60000, out _);

    private static bool RunCli(string cli, string arguments, int timeout, out string output)
    {
        output = string.Empty;
        try
        {
            using var process = Process.Start(new ProcessStartInfo(cli, arguments) {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                StandardOutputEncoding = System.Text.Encoding.UTF8,
            });
            if (process == null)
            {
                return false;
            }

            // Drain stdout before waiting so a large instance list cannot block the CLI on a full pipe.
            var read = process.StandardOutput.ReadToEndAsync();
            if (!process.WaitForExit(timeout))
            {
                _logger.Warning("ModAVD timed out: {Arguments}", arguments);
                process.Kill();
                return false;
            }

            output = read.GetAwaiter().GetResult();
            if (process.ExitCode == 0)
            {
                return true;
            }

            _logger.Warning("ModAVD {Arguments} exited with code {Code}", arguments, process.ExitCode);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Cannot run ModAVD {Arguments} at {Path}", arguments, cli);
        }

        return false;
    }

    public static bool IsEmulatorProcessName(string processName) =>
        processName.Equals("qemu-system-x86_64", StringComparison.OrdinalIgnoreCase) ||
        processName.Equals("qemu-system-x86_64-headless", StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Gets the ModAVD root directory an emulator executable belongs to.
    /// </summary>
    /// <param name="processPath">The emulator executable path.</param>
    /// <returns>The root directory, or null when the emulator is not part of a ModAVD root (e.g. an Android Studio AVD).</returns>
    public static string? GetRoot(string? processPath)
    {
        if (string.IsNullOrEmpty(processPath))
        {
            return null;
        }

        var directory = Directory.GetParent(processPath);
        for (var i = 0; i < RootLevelsAboveProcessDirectory && directory != null; i++)
        {
            directory = directory.Parent;
        }

        return directory != null && File.Exists(Path.Combine(directory.FullName, RootMarkerFile)) ? directory.FullName : null;
    }

    public static string? GetAdbPath(string root)
    {
        var adbPath = Path.Combine(root, _adbRelativePath);
        return File.Exists(adbPath) ? adbPath : null;
    }

    /// <summary>
    /// Gets the adb address of the instance from the emulator command line.
    /// </summary>
    /// <param name="commandLine">The emulator process command line.</param>
    /// <returns>127.0.0.1:&lt;adb port&gt;, or null when the ADB device has no valid host_port.</returns>
    public static string? GetAddress(string? commandLine)
    {
        if (string.IsNullOrEmpty(commandLine))
        {
            return null;
        }

        try
        {
            var match = _adbPortRegex.Match(commandLine);
            if (!match.Success ||
                !int.TryParse(match.Groups["adb"].Value, NumberStyles.None, CultureInfo.InvariantCulture, out var port) ||
                port is <= 0 or > 65535)
            {
                return null;
            }

            return $"127.0.0.1:{port.ToString(CultureInfo.InvariantCulture)}";
        }
        catch (RegexMatchTimeoutException ex)
        {
            _logger.Warning(ex, "Timed out matching ModAVD adb port from command line");
            return null;
        }
    }
}
