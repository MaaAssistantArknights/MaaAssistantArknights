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
/// 广告由独立的广告服务拉取并弹出，模拟器与 ADB 均不依赖该服务。拦截分为两层：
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
        /// 未能修改系统设置，多为安全软件拦截。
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
        // 只补充缺少的规则，不覆盖用户或其他工具设置的值
        var names = ServiceNames.Where(name => !IsStartBlocked(name)).ToList();
        var servicePaths = FindServicePaths();
        _logger.Information("Blocking MuMu ad service, rules to add: {ServiceNames}, found: {ServicePaths}", names, servicePaths);

        // 安全软件可能拦截写入，却不让命令报错，因此以查询结果为准；有规则缺失时撤销本次写入的规则并中止，不留下只完成一部分的改动
        var query = string.Join(" && ", names.Select(QueryStartRuleCommand));
        var rollback = string.Join(" & ", names.Select(DeleteStartRuleCommand));

        // 先写规则再结束进程，避免服务在两步之间被重新拉起。
        // 防火墙规则逐个添加，其中一个失败不影响其余；全部成功时退出码为 0
        var exitCode = await RunElevatedAsync(
        [
            .. names.Select(AddStartRuleCommand),
            $"({query}) || ({rollback} & exit 1)",
            .. ServiceNames.Select(name => $"{Tool("taskkill")} /f /im {name}.exe"),
            DeleteFirewallRuleCommand,
            .. servicePaths.Select(path => $"{Tool("netsh")} advfirewall firewall add rule name=\"{FirewallRuleName}\" dir=out action=block program=\"{path}\" || set MAA_FAILED=1"),
            "if defined MAA_FAILED exit 1",
        ]).ConfigureAwait(false);
        if (exitCode is null)
        {
            return (Outcome.PermissionDenied, false);
        }

        var outcome = !IsBlocked ? Outcome.Failed
            : await WaitForServiceExitAsync().ConfigureAwait(false) ? Outcome.Removed
            : Outcome.RestartRequired;
        var isUrlBlocked = servicePaths.Count > 0 && exitCode == 0 && IsFirewallActive();
        _logger.Information("Blocked MuMu ad service, outcome: {Outcome}, url blocked: {IsUrlBlocked}, exit code: {ExitCode}", outcome, isUrlBlocked, exitCode);
        return (outcome, isUrlBlocked);
    }

    /// <summary>
    /// 恢复广告：删除阻止广告服务启动和联网的规则。
    /// </summary>
    /// <returns>恢复结果；广告地址不再拦截。</returns>
    public static async Task<(Outcome Outcome, bool IsUrlBlocked)> RestoreAsync()
    {
        // 启动规则可能由用户或其他工具设置，删除前记录原值
        _logger.Information("Restoring MuMu ad service, current start rules: {StartRules}", ServiceNames.Select(GetStartRule));

        // 规则仍能查询到，说明未能删除，此时保持已移除的状态，以便再次恢复：
        // 防火墙规则未能删除时中止；启动规则未能全部删除时，重新写入已删除的部分
        var exitCode = await RunElevatedAsync(
        [
            DeleteFirewallRuleCommand,
            $"{Tool("netsh")} advfirewall firewall show rule name=\"{FirewallRuleName}\" && exit 1",
            .. ServiceNames.Select(DeleteStartRuleCommand),
            $"{string.Join(" || ", ServiceNames.Select(QueryStartRuleCommand))} || exit 0",
            .. ServiceNames.Select(AddStartRuleCommand),
            "exit 1",
        ]).ConfigureAwait(false);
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

    private static string AddStartRuleCommand(string name) => $"{Tool("reg")} add \"{RuleKey(name)}\" /v Debugger /t REG_SZ /d \"{_stubPath}\" /f";

    private static string QueryStartRuleCommand(string name) => $"{Tool("reg")} query \"{RuleKey(name)}\" /v Debugger";

    // 该项下可能还有其他设置（如系统的漏洞防护），因此只删除值；留下的空项没有作用
    private static string DeleteStartRuleCommand(string name) => $"{Tool("reg")} delete \"{RuleKey(name)}\" /v Debugger /f";

    // 只要设置了 Debugger，系统就会改为启动它指定的程序，无论由谁设置
    private static bool IsStartBlocked(string name) => GetStartRule(name) is { Length: > 0 };

    private static string? GetStartRule(string name)
    {
        try
        {
            using var key = Registry.LocalMachine.OpenSubKey($@"{IfeoKey}\{name}.exe");
            return key?.GetValue("Debugger") as string;
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to read the start rule of {ServiceName}", name);
            return null;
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

        // 路径可能来自配置文件，其中的“..”能使夹带命令的路径通过存在性检查，因此先规范化再用于以管理员权限执行的命令。
        // cmd 会解析引号，并展开引号内的 %，含有这两种字符的路径无法原样传递
        return [.. directories
            .SelectMany(directory => ServiceNames.Select(name => Path.Combine(directory, name + ".exe")))
            .Where(File.Exists)
            .Select(Path.GetFullPath)
            .Where(path => !path.Contains('"') && !path.Contains('%'))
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
        // 用户可能在注册表中关闭了命令扩展或开启了延迟展开，因此用 /e:on 和 /v:off 指定
        var startInfo = new ProcessStartInfo {
            FileName = Path.Combine(Environment.SystemDirectory, "cmd.exe"),
            Arguments = $"/d /e:on /v:off /s /c \"{string.Join(" & ", commands)}\"",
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
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
            await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false);
            return process.ExitCode;
        }
        catch (Win32Exception e)
        {
            // 用户拒绝、组策略禁止提权等情况的错误码不同，但都未能启动子进程
            _logger.Warning(e, "Administrator privileges were not granted");
            return null;
        }
        catch (OperationCanceledException)
        {
            // 子进程仍会执行完剩余的命令，再次点击按钮时按届时的实际状态处理
            _logger.Warning("The elevated commands are still running, reporting the current state");
            return -1;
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
