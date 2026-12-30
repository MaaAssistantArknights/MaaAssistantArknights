// <copyright file="MuMuAdBlocker.cs" company="MaaAssistantArknights">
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
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Models.EmulatorConnectionExtra;
using MaaWpfGui.ViewModels.UI;
using Microsoft.Win32;
using Serilog;
using Windows.Win32;
using Windows.Win32.NetworkManagement.WindowsFirewall;
using Windows.Win32.System.Com;

namespace MaaWpfGui.Helper;

/// <summary>
/// 移除 MuMu 模拟器在桌面右下角弹出的广告。
/// 广告由独立的广告服务拉取并弹出，模拟器与 ADB 均不依赖该服务。拦截分为互不依赖的两层：
/// 映像劫持（IFEO）按文件名阻止服务启动，与 MuMu 的安装位置、版本及防火墙设置无关，是否移除以此为准；
/// 出站防火墙规则阻止服务联网，在映像劫持被安全软件清除后仍能阻止拉取新广告，防火墙不可用时不影响结果。
/// </summary>
public static class MuMuAdBlocker
{
    /// <summary>
    /// 广告服务拉取广告的地址。该域名还用于 MuMu 检查更新，不能通过 hosts 整体屏蔽。
    /// </summary>
    public const string AdUrl = "https://api.mumu.nie.netease.com/api/v2/program_message/fetch/";

    private const string IfeoKey = @"SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options";

    private const string FirewallRuleName = "MAA - Block MuMu ads";

    private static readonly ILogger _logger = Log.ForContext(typeof(MuMuAdBlocker));

    // CLSID_NetFwPolicy2（ProgID HNetCfg.FwPolicy2）
    private static readonly Guid ClsidNetFwPolicy2 = new("E2B3C97F-6AE1-41AC-817A-F6F92166D7DD");

    // 系统自带的空程序，启动后立即退出，没有窗口
    private static readonly string _stubPath = Path.Combine(Environment.SystemDirectory, "systray.exe");

    /// <summary>
    /// 移除或恢复广告的结果。
    /// </summary>
    public enum Outcome
    {
        /// <summary>
        /// 已移除。
        /// </summary>
        Removed,

        /// <summary>
        /// 已移除，但正在运行的广告服务未能结束，重启电脑后不再启动。
        /// </summary>
        RestartRequired,

        /// <summary>
        /// 已恢复。
        /// </summary>
        Restored,

        /// <summary>
        /// 未取得管理员权限，系统未作改动。
        /// </summary>
        PermissionDenied,

        /// <summary>
        /// 注册表未能修改，多为安全软件拦截。
        /// </summary>
        Failed,
    }

    /// <summary>
    /// Gets 广告服务的程序名，依次为现用名与旧版名。MuMuNxSVC 名称相近，但负责运行虚拟机，不可加入。
    /// </summary>
    public static IReadOnlyList<string> ServiceNames { get; } = ["MuMuNxService", "MuMuPlayerService"];

    /// <summary>
    /// Gets a value indicating whether 广告服务已被禁止启动。
    /// </summary>
    public static bool IsBlocked => ServiceNames.All(IsStartBlocked);

    /// <summary>
    /// 移除广告：禁止广告服务启动，结束正在运行的服务，并尽可能阻止其联网。
    /// </summary>
    /// <returns>移除结果，以及广告地址是否已由防火墙拦截。</returns>
    public static async Task<(Outcome Outcome, bool IsUrlBlocked)> BlockAsync()
    {
        var servicePaths = FindServicePaths();
        _logger.Information("Blocking MuMu ad service, found: {ServicePaths}", servicePaths);

        // 先写规则再结束进程，避免服务在两步之间被重新拉起
        List<string> commands =
        [
            .. ServiceNames.Select(name => $"{Tool("reg")} add \"{RuleKey(name)}\" /v Debugger /t REG_SZ /d \"{_stubPath}\" /f"),
            .. ServiceNames.Select(name => $"{Tool("taskkill")} /f /im {name}.exe"),
            DeleteFirewallRuleCommand,
        ];

        // 防火墙规则放在最后，整条命令的退出码即为添加规则的结果
        if (servicePaths.Count > 0)
        {
            commands.Add(string.Join(" && ", servicePaths.Select(path =>
                $"{Tool("netsh")} advfirewall firewall add rule name=\"{FirewallRuleName}\" dir=out action=block program=\"{path}\"")));
        }

        var exitCode = await RunElevatedAsync(commands).ConfigureAwait(false);
        if (exitCode is null)
        {
            return (Outcome.PermissionDenied, false);
        }

        // 只以系统的实际状态判断结果：安全软件可能拦截写入，却不让命令报错
        var outcome = !IsBlocked ? Outcome.Failed
            : await WaitForServiceExitAsync().ConfigureAwait(false) ? Outcome.Removed
            : Outcome.RestartRequired;
        var isUrlBlocked = servicePaths.Count > 0 && exitCode == 0 && IsFirewallActive();
        _logger.Information("Blocked MuMu ad service, outcome: {Outcome}, url blocked: {IsUrlBlocked}, exit code: {ExitCode}", outcome, isUrlBlocked, exitCode);
        return (outcome, isUrlBlocked);
    }

    /// <summary>
    /// 恢复广告：删除 <see cref="BlockAsync"/> 添加的全部规则，广告服务随 MuMu 下次启动。
    /// </summary>
    /// <returns>恢复结果；广告地址不再拦截。</returns>
    public static async Task<(Outcome Outcome, bool IsUrlBlocked)> RestoreAsync()
    {
        var exitCode = await RunElevatedAsync([.. ServiceNames.Select(DeleteStartRuleCommand), DeleteFirewallRuleCommand]).ConfigureAwait(false);
        var outcome = exitCode is null ? Outcome.PermissionDenied
            : ServiceNames.Any(IsStartBlocked) ? Outcome.Failed
            : Outcome.Restored;
        _logger.Information("Restored MuMu ad service, outcome: {Outcome}, exit code: {ExitCode}", outcome, exitCode);
        return (outcome, false);
    }

    private static string DeleteFirewallRuleCommand => $"{Tool("netsh")} advfirewall firewall delete rule name=\"{FirewallRuleName}\"";

    private static string RuleKey(string name) => $@"HKLM\{IfeoKey}\{name}.exe";

    // 使用完整路径，避免以管理员权限运行到其他目录中的同名程序
    private static string Tool(string name) => $"\"{Path.Combine(Environment.SystemDirectory, name)}.exe\"";

    private static string DeleteStartRuleCommand(string name)
    {
        // 该项下还有其他设置（如系统的漏洞防护）时，只删除本功能写入的值
        using var key = Registry.LocalMachine.OpenSubKey($@"{IfeoKey}\{name}.exe");
        var value = key is { SubKeyCount: 0, ValueCount: <= 1 } ? string.Empty : " /v Debugger";
        return $"{Tool("reg")} delete \"{RuleKey(name)}\"{value} /f";
    }

    private static bool IsStartBlocked(string name)
    {
        try
        {
            using var key = Registry.LocalMachine.OpenSubKey($@"{IfeoKey}\{name}.exe");
            return string.Equals(key?.GetValue("Debugger") as string, _stubPath, StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to read the start rule of {ServiceName}", name);
            return false;
        }
    }

    /// <summary>
    /// 查找本机的广告服务程序，供防火墙规则使用。用户可能装有多个版本，或移动过安装目录，因此合并多个来源。
    /// </summary>
    /// <returns>实际存在的程序路径。</returns>
    private static List<string> FindServicePaths()
    {
        var directories = new List<string>();
        foreach (var process in ServiceNames.Concat(["MuMuNxMain", "MuMuPlayer"]).SelectMany(Process.GetProcessesByName))
        {
            using (process)
            {
                if (Path.GetDirectoryName(FileLockHelper.GetProcessImagePath(process.Id)) is { Length: > 0 } directory)
                {
                    directories.Add(directory);
                }
            }
        }

        List<string> installPaths = [];
        try
        {
            installPaths = MuMu12Extra.GetInstallPaths();
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to read MuMu install paths from registry");
        }

        if (SettingsViewModel.ConnectSettings.ExtraConfig is MuMu12Extra { EmulatorPath: { Length: > 0 } emulatorPath })
        {
            installPaths.Add(emulatorPath);
        }

        directories.AddRange(installPaths.SelectMany(path => new[] { Path.Combine(path, "nx_main"), Path.Combine(path, "shell") }));

        // cmd 会展开引号内的 %，含有该字符的路径无法原样传递
        return [.. directories
            .SelectMany(directory => ServiceNames.Select(name => Path.Combine(directory, name + ".exe")))
            .Where(path => File.Exists(path) && !path.Contains('%'))
            .Distinct(StringComparer.OrdinalIgnoreCase)];
    }

    /// <summary>
    /// 以管理员权限依次执行命令。权限只授予执行命令的子进程，MAA 自身的权限不变。
    /// 只调用系统自带的 cmd、reg、taskkill 与 netsh，PowerShell 可能被用户或组策略禁用。
    /// </summary>
    /// <param name="commands">要执行的命令。</param>
    /// <returns>最后一条命令的退出码；无法得知时为 -1；未取得管理员权限时为 null。</returns>
    private static async Task<int?> RunElevatedAsync(IEnumerable<string> commands)
    {
        var startInfo = new ProcessStartInfo {
            FileName = Path.Combine(Environment.SystemDirectory, "cmd.exe"),
            Arguments = $"/d /s /c \"{string.Join(" & ", commands)}\"",
            WorkingDirectory = Environment.SystemDirectory,
            WindowStyle = ProcessWindowStyle.Hidden,
            UseShellExecute = true,
            Verb = "runas",
        };

        try
        {
            using var process = Process.Start(startInfo);
            if (process is null)
            {
                return -1;
            }

            // 安全软件可能逐条询问用户是否放行
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(2));
            await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false);
            return process.ExitCode;
        }
        catch (Win32Exception e)
        {
            // 用户拒绝、组策略禁止提权等情况的错误码不同，但都未能启动子进程
            _logger.Warning(e, "Administrator privileges were not granted");
            return null;
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to run commands as administrator");
            return -1;
        }
    }

    private static async Task<bool> WaitForServiceExitAsync()
    {
        for (var i = 0; i < 10; i++)
        {
            var processes = ServiceNames.SelectMany(Process.GetProcessesByName).ToList();
            processes.ForEach(process => process.Dispose());
            if (processes.Count == 0)
            {
                return true;
            }

            await Task.Delay(300).ConfigureAwait(false);
        }

        return false;
    }

    /// <summary>
    /// 判断新增的规则在当前网络下是否生效。防火墙服务停止、被关闭或由组策略接管时，规则能够写入但不起作用。
    /// </summary>
    /// <returns>规则是否生效。</returns>
    private static bool IsFirewallActive()
    {
        try
        {
            PInvoke.CoCreateInstance(ClsidNetFwPolicy2, null, CLSCTX.CLSCTX_ALL, out INetFwPolicy2 policy).ThrowOnFailure();
            var activeProfiles = policy.CurrentProfileTypes;
            return policy.LocalPolicyModifyState != NET_FW_MODIFY_STATE.NET_FW_MODIFY_STATE_GP_OVERRIDE
                && new[] { NET_FW_PROFILE_TYPE2.NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE_TYPE2.NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE_TYPE2.NET_FW_PROFILE2_PUBLIC }
                    .Where(profile => (activeProfiles & (int)profile) != 0)
                    .All(profile => policy.get_FirewallEnabled(profile));
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Windows Firewall is not available");
            return false;
        }
    }
}
