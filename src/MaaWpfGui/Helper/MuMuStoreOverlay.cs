// <copyright file="MuMuStoreOverlay.cs" company="MaaAssistantArknights">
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
using System.Threading;
using System.Threading.Tasks;
using Serilog;

namespace MaaWpfGui.Helper;

internal static class MuMuStoreOverlay
{
    private static readonly ILogger _logger = Log.ForContext(typeof(MuMuStoreOverlay));

    public static async Task<bool> EnsureBlockedAsync(string adbPath, string address)
    {
        if (string.IsNullOrWhiteSpace(adbPath) || string.IsNullOrWhiteSpace(address))
        {
            return false;
        }

        // The store can share the system UID. Only change the per-package AppOp.
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
        try
        {
            var mode = ParseMode(await RunAsync("get").ConfigureAwait(false));
            switch (mode)
            {
                case "ignore":
                case "deny":
                    return true;
                case "allow":
                case "default":
                    if (await RunAsync("set").ConfigureAwait(false) is null)
                    {
                        return false;
                    }

                    return ParseMode(await RunAsync("get").ConfigureAwait(false)) is "ignore" or "deny";
                default:
                    return false;
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Could not check the MuMu Store overlay on {Address}", address);
            return false;
        }

        async Task<string?> RunAsync(string action)
        {
            var token = timeout.Token;
            token.ThrowIfCancellationRequested();
            var startInfo = new ProcessStartInfo(adbPath) {
                ArgumentList = { "-s", address, "shell", "cmd", "appops", action, "--user", "current", "com.mumu.store", "SYSTEM_ALERT_WINDOW" },
                CreateNoWindow = true,
                UseShellExecute = false,
                RedirectStandardOutput = true,
            };
            if (action == "set")
            {
                startInfo.ArgumentList.Add("ignore");
            }

            using var process = Process.Start(startInfo);
            if (process == null)
            {
                return null;
            }

            try
            {
                var output = await process.StandardOutput.ReadToEndAsync(token).ConfigureAwait(false);
                await process.WaitForExitAsync(token).ConfigureAwait(false);
                return process.ExitCode == 0 ? output.Trim() : null;
            }
            catch (OperationCanceledException)
            {
                process.Kill();
                throw;
            }
        }
    }

    private static string? ParseMode(string? output)
    {
        // AppOps reports the default separately when the store has no access history.
        if (output?.ReplaceLineEndings("\n") == "No operations.\nDefault mode: default")
        {
            return "default";
        }

        const string Prefix = "SYSTEM_ALERT_WINDOW: ";
        return output != null && output.StartsWith(Prefix, StringComparison.Ordinal) && !output.Contains('\n')
            ? output[Prefix.Length..].Split(';', 2)[0].Trim()
            : null;
    }
}
