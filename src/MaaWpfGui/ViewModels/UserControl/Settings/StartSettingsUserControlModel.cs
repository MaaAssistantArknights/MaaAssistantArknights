// <copyright file="StartSettingsUserControlModel.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Linq;
using System.Management;
using System.Runtime.InteropServices.ComTypes;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using HandyControl.Controls;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using MaaWpfGui.ViewModels.UI;
using Microsoft.Win32;
using Serilog;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Settings;

/// <summary>
/// 启动设置
/// </summary>
public class StartSettingsUserControlModel : PropertyChangedBase
{
    private readonly RunningState _runningState = RunningState.Instance;

    static StartSettingsUserControlModel()
    {
        Instance = new();
    }

    public static StartSettingsUserControlModel Instance { get; }

    private static readonly ILogger _logger = Log.ForContext<StartSettingsUserControlModel>();

    private static ConnectSettingsUserControlModel ConnectSettings => SettingsViewModel.ConnectSettings;

    private static VersionUpdateSettingsUserControlModel VersionUpdateSettings => SettingsViewModel.VersionUpdateSettings;

    private static readonly Regex _modAvdMode = new(
        @"(?<=\s)--(window|headless)(?=\s|$)", RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1));

    private string _modAvdPreview = string.Empty;
    private int? _detectedModAvdIndex;
    private int _previewVersion;

    public StartSettingsUserControlModel()
    {
        PropertyDependsOnUtility.InitializePropertyDependencies(this);
    }

    /// <summary>
    /// Subscribes to connection and client changes after the settings models have been initialized.
    /// </summary>
    internal void InitializeModAvd()
    {
        ConnectSettings.PropertyChanged += (_, e) => {
            if (e.PropertyName is nameof(ConnectSettings.ConnectConfig) or nameof(ConnectSettings.ConnectAddress))
            {
                Execute.OnUIThread(RefreshModAvd);
            }
        };
        ConnectSettings.ModAvd.PropertyChanged += (_, _) => Execute.OnUIThread(RefreshModAvd);
        SettingsViewModel.GameSettings.PropertyChanged += (_, e) => {
            if (e.PropertyName == nameof(GameSettingsUserControlModel.ClientType))
            {
                Execute.OnUIThread(RefreshModAvd);
            }
        };
        RefreshModAvd();
    }

    /// <summary>
    /// Gets a value indicating whether to show the ModAVD startup options.
    /// </summary>
    public bool IsModAvd => ConnectSettings.ConnectConfig == ConnectConfig.ModAVD;

    /// <summary>
    /// Gets the selected CLI path, falling back to the ModAVD root in connection settings.
    /// </summary>
    internal string ModAvdCli => ModAvdConnection.IsCli(_emulatorPath)
        ? _emulatorPath
        : ConnectSettings.ModAvd.RootPath is { Length: > 0 } root ? Path.Combine(root, "tools", "modavd.exe") : string.Empty;

    private bool AutoModAvdCommand => IsModAvd && ModAvdConnection.IsCli(EmulatorPath) && string.IsNullOrWhiteSpace(_emulatorAddCommand);

    /// <summary>
    /// Gets a value indicating whether the command is generated or contains an explicit window mode.
    /// </summary>
    [PropertyDependsOn(nameof(EmulatorAddCommand))]
    public bool CanSetModAvdMode => AutoModAvdCommand ||
        (ModAvdConnection.IsCli(EmulatorPath) && _modAvdMode.IsMatch(_emulatorAddCommand));

    private bool _modAvdHeadless = ConfigFactory.CurrentConfig.Gui.StartUpSettings.ModAvdHeadless;

    /// <summary>
    /// Gets or sets a value indicating whether to start ModAVD without a window.
    /// </summary>
    [PropertyDependsOn(nameof(EmulatorAddCommand))]
    public bool ModAvdHeadless
    {
        get => AutoModAvdCommand ? _modAvdHeadless : _modAvdMode.Match(_emulatorAddCommand).Value == "--headless";
        set {
            if (AutoModAvdCommand)
            {
                SetAndNotify(ref _modAvdHeadless, value);
                ConfigFactory.CurrentConfig.Gui.StartUpSettings.ModAvdHeadless = value;
                RefreshModAvd();
            }
            else if (CanSetModAvdMode)
            {
                EmulatorAddCommand = _modAvdMode.Replace(_emulatorAddCommand, value ? "--headless" : "--window", 1);
            }
        }
    }

    /// <summary>
    /// Gets a value indicating whether the automatic instance lookup has finished.
    /// </summary>
    public bool CanSetModAvdIndex { get; private set => SetAndNotify(ref field, value); } = true;

    /// <summary>
    /// Gets or sets a value indicating whether to specify the ModAVD instance index manually.
    /// </summary>
    public bool ModAvdManualSetIndex
    {
        get; set {
            if (!SetAndNotify(ref field, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.StartUpSettings.ModAvdManualSetIndex = value;

            // 切换到手动填写时沿用当前实例，避免多开时跳回默认的 0 号实例。
            if (value && _detectedModAvdIndex is int index)
            {
                ModAvdInstanceIndex = index;
                return;
            }

            RefreshModAvd();
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.ModAvdManualSetIndex;

    /// <summary>
    /// Gets or sets the manual instance index used for both startup and shutdown.
    /// </summary>
    public int ModAvdInstanceIndex
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.ModAvdInstanceIndex = value;
            RefreshModAvd();
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.ModAvdInstanceIndex;

    internal int? ModAvdIndexOverride => ModAvdManualSetIndex ? ModAvdInstanceIndex : null;

    private (int? Index, string Command) BuildModAvdCommand(string cli)
    {
        var client = SettingsViewModel.GameSettings.ClientType.ToCustomString();
        var headless = _modAvdHeadless;
        var index = ModAvdConnection.ResolveIndex(cli, ConnectSettings.ConnectAddress, ModAvdIndexOverride);
        return (index, index.HasValue ? ModAvdConnection.GetStartCommand(index.Value, headless, client) : string.Empty);
    }

    // The generated preview is separate from persisted user overrides.
    private async void RefreshModAvd()
    {
        var version = Interlocked.Increment(ref _previewVersion);
        _modAvdPreview = string.Empty;
        _detectedModAvdIndex = null;
        NotifyOfPropertyChange(nameof(IsModAvd));
        NotifyOfPropertyChange(nameof(EmulatorPath));
        NotifyOfPropertyChange(nameof(EmulatorAddCommand));
        var cli = ModAvdCli;
        if (!AutoModAvdCommand || !File.Exists(cli))
        {
            CanSetModAvdIndex = true;
            return;
        }

        // 自动匹配完成后再允许切换到手动填写，避免沿用上次保存的实例编号。
        CanSetModAvdIndex = ModAvdManualSetIndex;
        var (index, command) = await Task.Run(() => BuildModAvdCommand(cli));

        // 查询期间可能切换了连接地址或客户端，只显示最后一次请求的结果。
        if (version == _previewVersion)
        {
            _detectedModAvdIndex = index;
            _modAvdPreview = command;
            CanSetModAvdIndex = true;
            NotifyOfPropertyChange(nameof(EmulatorAddCommand));
        }
    }

    private bool _startSelf = AutoStart.CheckStart();

    /// <summary>
    /// Gets or sets a value indicating whether to start itself.
    /// </summary>
    public bool StartSelf
    {
        get => _startSelf;
        set {
            if (!AutoStart.SetStart(value, out var error))
            {
                _logger.Error("Failed to set startup: {Error}", error);
                MessageBoxHelper.Show(error, LocalizationHelper.GetString("Common.Warning"), icon: MessageBoxImage.Warning);
                return;
            }

            SetAndNotify(ref _startSelf, value);
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.StartupBoot);
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether to run directly.
    /// </summary>
    public bool RunDirectly
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.RunDirectly = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.RunDirectly;

    /// <summary>
    /// Gets or sets a value indicating whether to skip startup auto-run when restarting immediately for an update
    /// (auto-install or choosing restart now). Choosing “later” then starting MAA manually is a normal launch.
    /// </summary>
    public bool SkipStartupAutoRunAfterUpdate
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.SkipStartupAutoRunAfterUpdate = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.SkipStartupAutoRunAfterUpdate;

    /// <summary>
    /// Gets or sets a value indicating whether to minimize directly.
    /// </summary>
    public bool MinimizeDirectly
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.Root.Gui.MinimizeOnStartup = value;
        }
    } = ConfigFactory.Root.Gui.MinimizeOnStartup;

    /// <summary>
    /// Gets or sets a value indicating whether to start emulator.
    /// </summary>
    public bool OpenEmulatorAfterLaunch
    {
        get; set {
            if (string.IsNullOrEmpty(SettingsViewModel.StartSettings.EmulatorPath))
            {
                MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Connection.RetryOnDisconnectedEmulatorPathEmptyError"),
                    LocalizationHelper.GetString("Common.Tip"),
                    MessageBoxButton.OK,
                    MessageBoxImage.Warning);
                value = false;
            }

            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.StartEmulator = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.StartEmulator;

    /// <summary>
    /// Gets or sets a value indicating whether to start the PC client after MAA launches.
    /// </summary>
    public bool OpenPcClientAfterLaunch
    {
        get; set {
            if (value && string.IsNullOrEmpty(PcClientPath))
            {
                MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Settings.Startup.PcClientPathEmptyError"),
                    LocalizationHelper.GetString("Common.Tip"),
                    MessageBoxButton.OK,
                    MessageBoxImage.Warning);
                value = false;
            }

            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.StartPcClient = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.StartPcClient;

    private string _emulatorPath = ConfigFactory.CurrentConfig.Gui.StartUpSettings.EmulatorPath;

    /// <summary>
    /// Gets or sets the emulator path.
    /// </summary>
    public string EmulatorPath
    {
        get => IsModAvd && string.IsNullOrWhiteSpace(_emulatorPath) ? ModAvdCli : _emulatorPath;
        set {
            value = value.Trim();

            // 这里不用 SetAndNotify 判断
            if (value == EmulatorPath)
            {
                return;
            }

            if (Path.GetFileName(value).Contains("maa", StringComparison.OrdinalIgnoreCase))
            {
                int count = 3;
                while (count-- > 0)
                {
                    var result = MessageBoxHelper.Show(
                        LocalizationHelper.GetString("Settings.Startup.EmulatorPathSelectionErrorPrompt"),
                        LocalizationHelper.GetString("Common.Tip"),
                        MessageBoxButton.OKCancel,
                        MessageBoxImage.Warning,
                        ok: LocalizationHelper.GetString("Settings.Startup.EmulatorPathSelectionErrorImSure") + $"({count + 1})",
                        cancel: LocalizationHelper.GetString("Settings.Startup.EmulatorPathSelectionErrorSelectAgain"));
                    if (result == MessageBoxResult.Cancel)
                    {
                        return;
                    }
                }
            }

            var useModAvdDefault = IsModAvd && !string.IsNullOrWhiteSpace(ConnectSettings.ModAvd.RootPath);
            if (string.IsNullOrEmpty(value) && !useModAvdDefault)
            {
                if (ConnectSettings.RetryOnDisconnected || OpenEmulatorAfterLaunch)
                {
                    ConnectSettings.RetryOnDisconnected = false;
                    OpenEmulatorAfterLaunch = false;
                    GrowlHelper.Warning(LocalizationHelper.GetString("Settings.Startup.EmulatorPathEmptyWarning"));
                }
            }
            else if (value.Length > 0 && !File.Exists(value))
            {
                GrowlHelper.Warning(LocalizationHelper.GetString("Settings.Startup.EmulatorPathNotExist"));
            }

            SetAndNotify(ref _emulatorPath, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.EmulatorPath = value;
            RefreshModAvd();
        }
    }

    private string _emulatorAddCommand = ConfigFactory.CurrentConfig.Gui.StartUpSettings.EmulatorAddCommand;

    /// <summary>
    /// Gets or sets the command to append after the emulator command.
    /// </summary>
    public string EmulatorAddCommand
    {
        get => AutoModAvdCommand ? _modAvdPreview : _emulatorAddCommand;
        set {
            if (value == EmulatorAddCommand)
            {
                return;
            }

            SetAndNotify(ref _emulatorAddCommand, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.EmulatorAddCommand = value;
            RefreshModAvd();
        }
    }

    /// <summary>
    /// Gets or sets the seconds to wait for the emulator.
    /// </summary>
    public int EmulatorWaitSeconds
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.EmulatorWaitSeconds = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.EmulatorWaitSeconds;

    /// <summary>
    /// Gets or sets the PC client executable path.
    /// </summary>
    public string PcClientPath
    {
        get; set {
            value = value.Trim();
            if (value == field)
            {
                return;
            }

            if (Path.GetFileName(value).Contains("maa", StringComparison.OrdinalIgnoreCase))
            {
                int count = 3;
                while (count-- > 0)
                {
                    var result = MessageBoxHelper.Show(
                        LocalizationHelper.GetString("Settings.Startup.EmulatorPathSelectionErrorPrompt"),
                        LocalizationHelper.GetString("Common.Tip"),
                        MessageBoxButton.OKCancel,
                        MessageBoxImage.Warning,
                        ok: LocalizationHelper.GetString("Settings.Startup.EmulatorPathSelectionErrorImSure") + $"({count + 1})",
                        cancel: LocalizationHelper.GetString("Settings.Startup.EmulatorPathSelectionErrorSelectAgain"));
                    if (result == MessageBoxResult.Cancel)
                    {
                        return;
                    }
                }
            }

            if (string.IsNullOrEmpty(value))
            {
                if (ConnectSettings.RetryPcClientOnDisconnected || OpenPcClientAfterLaunch)
                {
                    ConnectSettings.RetryPcClientOnDisconnected = false;
                    OpenPcClientAfterLaunch = false;
                    GrowlHelper.Warning(LocalizationHelper.GetString("Settings.Startup.PcClientPathEmptyWarning"));
                }
            }
            else if (!File.Exists(value))
            {
                GrowlHelper.Warning(LocalizationHelper.GetString("Settings.Startup.PcClientPathNotExist"));
            }

            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.PcClientPath = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.PcClientPath;

    /// <summary>
    /// Gets or sets the command to append after the PC client command.
    /// </summary>
    public string PcClientAddCommand
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.PcClientAddCommand = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.PcClientAddCommand;

    /// <summary>
    /// Gets or sets the seconds to wait for the PC client.
    /// </summary>
    public int PcClientWaitSeconds
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.StartUpSettings.PcClientWaitSeconds = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.StartUpSettings.PcClientWaitSeconds;

    private readonly record struct ConnectionTargetLaunchSettings(
        string Path,
        string AddCommand,
        int WaitSeconds,
        bool OpenAfterMaaLaunch,
        string LogName,
        string WaitTextKey,
        string StartFailedTextKey);

    private ConnectionTargetLaunchSettings GetEmulatorLaunchSettings() => new(
        EmulatorPath,
        EmulatorAddCommand,
        EmulatorWaitSeconds,
        OpenEmulatorAfterLaunch,
        "emulator",
        "Settings.Startup.WaitForEmulator",
        "Settings.Startup.EmulatorStartFailed");

    private ConnectionTargetLaunchSettings GetPcClientLaunchSettings() => new(
        PcClientPath,
        PcClientAddCommand,
        PcClientWaitSeconds,
        OpenPcClientAfterLaunch,
        "PC client",
        "Settings.Startup.WaitForPcClient",
        "Settings.Startup.PcClientStartFailed");

    private ConnectionTargetLaunchSettings GetCurrentConnectionTargetLaunchSettings() =>
        ConnectSettings.IsPCConnectConfig ? GetPcClientLaunchSettings() : GetEmulatorLaunchSettings();

    private static (string FileName, string Arguments) ResolveShortcut(string path, string addCommand)
    {
        string fileName = string.Empty;
        string arguments = string.Empty;

        if (Path.GetExtension(path).Equals(".lnk", StringComparison.CurrentCultureIgnoreCase))
        {
            var link = (IShellLink)new ShellLink();
            var file = (IPersistFile)link;
            file.Load(path, 0); // STGM_READ
            link.Resolve(IntPtr.Zero, 1); // SLR_NO_UI
            var buf = new char[32768];
            unsafe
            {
                fixed (char* ptr = buf)
                {
                    link.GetPath(ptr, 260, IntPtr.Zero, 0); // MAX_PATH
                    var len = Array.IndexOf(buf, '\0');
                    if (len != -1)
                    {
                        fileName = new string(buf, 0, len);
                    }

                    link.GetArguments(ptr, 32768);
                    len = Array.IndexOf(buf, '\0');
                    if (len != -1)
                    {
                        arguments = new string(buf, 0, len);
                    }
                }
            }
        }
        else
        {
            fileName = path;
            arguments = addCommand;
        }

        return (fileName, arguments);
    }

    private void WaitForConnectionTargetStart(int delay, ConnectionTargetLaunchSettings settings)
    {
        bool idle = _runningState.GetIdle();
        _runningState.SetIdle(false);
        try
        {
            for (var i = 0; i < delay; ++i)
            {
                if (_runningState.GetStopping())
                {
                    _logger.Information("Stop waiting for the {TargetName} to start", settings.LogName);
                    return;
                }

                if (i % 10 == 0)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString(settings.WaitTextKey) + ": " + (delay - i) + "s");
                    _logger.Information("Waiting for the {TargetName} to start: {RemainingSeconds}s", settings.LogName, delay - i);
                }

                Thread.Sleep(1000);
            }

            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Settings.Startup.WaitForEmulatorFinish"));
            _logger.Information("Waiting for the {TargetName} is over", settings.LogName);
        }
        finally
        {
            _runningState.SetIdle(idle);
        }
    }

    /// <summary>
    /// Starts the launch target associated with the current connection mode.
    /// </summary>
    /// <param name="openWithMaaLaunch">Whether the target is being started automatically when MAA launches.</param>
    /// <param name="test">Whether to test the launch without checking auto-start settings or waiting.</param>
    public void TryToStartConnectionTarget(bool openWithMaaLaunch = false, bool test = false)
    {
        TryToStartConnectionTarget(GetCurrentConnectionTargetLaunchSettings(), openWithMaaLaunch, test);
    }

    /// <summary>
    /// 尝试启动模拟器
    /// </summary>
    /// <param name="openWithMaaLaunch">启动 MAA 后自动开启模拟器</param>
    /// <param name="test">测试启动模拟器，即使配置中未设置自动启动，不读取等待时间</param>
    public void TryToStartEmulator(bool openWithMaaLaunch = false, bool test = false)
    {
        TryToStartConnectionTarget(GetEmulatorLaunchSettings(), openWithMaaLaunch, test);
    }

    /// <summary>
    /// 尝试启动 PC 客户端。
    /// </summary>
    /// <param name="openWithMaaLaunch">启动 MAA 后自动开启 PC 客户端。</param>
    /// <param name="test">测试启动 PC 客户端，即使配置中未设置自动启动，不读取等待时间。</param>
    public void TryToStartPcClient(bool openWithMaaLaunch = false, bool test = false)
    {
        TryToStartConnectionTarget(GetPcClientLaunchSettings(), openWithMaaLaunch, test);
    }

    // 模拟器开机成功后，打开游戏仍可能失败。单独检查退出码，保留原有的启动等待时间。
    private static async Task ObserveModAvdLaunchAsync(Process process)
    {
        using (process)
        {
            try
            {
                await process.WaitForExitAsync().ConfigureAwait(false);
                if (process.ExitCode != 0)
                {
                    _logger.Warning("ModAVD launch exited with code {Code}", process.ExitCode);
                    var message = LocalizationHelper.GetString("Settings.Startup.ModAVD.LaunchFailed");
                    Instances.TaskQueueViewModel.AddLog($"{message} ({process.ExitCode})", UiLogColor.Error);
                }
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Could not check ModAVD launch result");
            }
        }
    }

    private void TryToStartConnectionTarget(
        ConnectionTargetLaunchSettings settings,
        bool openWithMaaLaunch,
        bool test)
    {
        if (string.IsNullOrEmpty(settings.Path)
            || !File.Exists(settings.Path)
            || (!test && openWithMaaLaunch && !settings.OpenAfterMaaLaunch))
        {
            return;
        }

        if (AutoModAvdCommand && ModAvdConnection.IsCli(settings.Path))
        {
            // 实例列表可能在预览后发生变化，实际启动时重新匹配。
            var command = BuildModAvdCommand(settings.Path).Command;
            if (command.Length == 0)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Settings.Startup.ModAVD.ResolveFailed"), UiLogColor.Error);
                return;
            }

            settings = settings with { AddCommand = command };
        }

        int delay = test ? 0 : settings.WaitSeconds;
        try
        {
            var (fileName, arguments) = ResolveShortcut(settings.Path, settings.AddCommand);
            var isModAvdCli = IsModAvd && ModAvdConnection.IsCli(fileName);
            var startInfo = new ProcessStartInfo(fileName, arguments) {
                UseShellExecute = false,
                CreateNoWindow = isModAvdCli,
            };

            _logger.Information(
                "Try to start {TargetName}:\nfileName: {FileName}\narguments: {Arguments}",
                settings.LogName,
                fileName,
                arguments);
            var process = Process.Start(startInfo);
            if (isModAvdCli && process != null)
            {
                _ = ObserveModAvdLaunchAsync(process);
            }
            else
            {
                process?.Dispose();
            }
        }
        catch (Exception ex)
        {
            _logger.Information(
                ex,
                "Start {TargetName} error, try to start using the shell:\npath: {Path}\narguments: {Arguments}",
                settings.LogName,
                settings.Path,
                settings.AddCommand);
            try
            {
                Process.Start(new ProcessStartInfo(settings.Path, settings.AddCommand) { UseShellExecute = true, });
            }
            catch (Exception e)
            {
                if (e is Win32Exception { NativeErrorCode: 740 })
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString(settings.StartFailedTextKey), UiLogColor.Warning);
                    _logger.Warning(e, "Insufficient permissions to start the {TargetName}: {Path}", settings.LogName, settings.Path);
                }
                else
                {
                    _logger.Warning(e, "{TargetName} start failed", settings.LogName);
                }

                return;
            }
        }

        WaitForConnectionTargetStart(delay, settings);
    }

    /// <summary>
    /// Restarts the ADB (Android Debug Bridge).
    /// </summary>
    public void RestartAdb()
    {
        if (!ConnectSettings.AllowAdbRestart)
        {
            return;
        }

        string adbPath = ConnectSettings.AdbPath;

        if (string.IsNullOrEmpty(adbPath))
        {
            return;
        }

        ProcessStartInfo processStartInfo = new ProcessStartInfo {
            FileName = "cmd.exe",
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            CreateNoWindow = true,
            UseShellExecute = false,
        };

        using Process process = new Process {
            StartInfo = processStartInfo,
        };

        process.Start();
        process.StandardInput.WriteLine($"\"{adbPath}\" kill-server");
        process.StandardInput.WriteLine($"\"{adbPath}\" start-server");
        process.StandardInput.WriteLine("exit");
        process.WaitForExit();
    }

    /// <summary>
    /// Reconnect by ADB (Android Debug Bridge).
    /// </summary>
    public void ReconnectByAdb()
    {
        string adbPath = ConnectSettings.AdbPath;
        string address = ConnectSettings.ConnectAddress;

        if (string.IsNullOrEmpty(adbPath))
        {
            return;
        }

        ProcessStartInfo processStartInfo = new ProcessStartInfo {
            FileName = "cmd.exe",
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            CreateNoWindow = true,
            UseShellExecute = false,
        };

        using Process process = new Process { StartInfo = processStartInfo, };

        process.Start();
        process.StandardInput.WriteLine($"\"{adbPath}\" disconnect {address}");
        process.StandardInput.WriteLine("exit");
        process.WaitForExit();
    }

    /// <summary>
    /// Kill and restart the ADB (Android Debug Bridge) process.
    /// </summary>
    public void HardRestartAdb()
    {
        if (!ConnectSettings.AllowAdbHardRestart)
        {
            return;
        }

        string adbPath = ConnectSettings.AdbPath;

        if (string.IsNullOrEmpty(adbPath))
        {
            return;
        }

        try
        {
            // This allows for SQL injection, but since it is not on a real database nothing horrible would happen.
            // The following query string does what I want, but WMI does not accept it.
            // var wmiQueryString = string.Format("SELECT ProcessId, CommandLine FROM Win32_Process WHERE ExecutablePath='{0}'", adbPath);
            const string WmiQueryString = "SELECT ProcessId, ExecutablePath, CommandLine FROM Win32_Process";
            using var searcher = new ManagementObjectSearcher(WmiQueryString);
            using var results = searcher.Get();
            var query = from p in Process.GetProcesses()
                        join mo in results.Cast<ManagementObject>()
                            on p.Id equals (int)(uint)mo["ProcessId"]
                        select new { Process = p, Path = (string)mo["ExecutablePath"], };
            foreach (var item in query)
            {
                if (item.Path != adbPath)
                {
                    continue;
                }

                // Some emulators start their ADB with administrator privilege.
                // Not sure if this is necessary
                try
                {
                    item.Process.Kill();
                    item.Process.WaitForExit();
                }
                catch (Exception ex)
                {
                    _logger.Error(ex, "Error in HardRestartAdb while stopping process");
                }
            }
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Error in HardRestartAdb");
        }
    }

    /// <summary>
    /// Selects the emulator to execute.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void SelectEmulatorExec()
    {
        var dialog = new OpenFileDialog {
            Filter = LocalizationHelper.GetString("Settings.Startup.Executable") + "|*.exe;*.bat;*.lnk",
        };

        if (dialog.ShowDialog() == true)
        {
            EmulatorPath = dialog.FileName;
        }
    }

    /// <summary>
    /// Selects the PC client to execute.
    /// </summary>
    [UsedImplicitly]
    public void SelectPcClientExec()
    {
        var dialog = new OpenFileDialog {
            Filter = LocalizationHelper.GetString("Settings.Startup.Executable") + "|*.exe;*.bat;*.lnk",
        };

        if (dialog.ShowDialog() == true)
        {
            PcClientPath = dialog.FileName;
        }
    }

    /// <summary>
    /// Tests the emulator path by trying to start the emulator.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void TestEmulatorExec()
    {
        if (EmulatorPath.Length == 0)
        {
            MessageBoxHelper.Show(LocalizationHelper.GetString("Settings.Startup.EmulatorPathEmptyWarning"), LocalizationHelper.GetString("Common.Warning"), icon: MessageBoxImage.Warning);
            return;
        }

        if (!File.Exists(EmulatorPath))
        {
            MessageBoxHelper.Show(LocalizationHelper.GetString("Settings.Startup.EmulatorPathNotExist"), LocalizationHelper.GetString("Common.Warning"), icon: MessageBoxImage.Warning);
            return;
        }

        Task.Run(() => TryToStartEmulator(test: true));
    }

    /// <summary>
    /// Tests the PC client path by trying to start it.
    /// </summary>
    [UsedImplicitly]
    public void TestPcClientExec()
    {
        if (PcClientPath.Length == 0)
        {
            MessageBoxHelper.Show(LocalizationHelper.GetString("Settings.Startup.PcClientPathEmptyError"), LocalizationHelper.GetString("Common.Warning"), icon: MessageBoxImage.Warning);
            return;
        }

        if (!File.Exists(PcClientPath))
        {
            MessageBoxHelper.Show(LocalizationHelper.GetString("Settings.Startup.PcClientPathNotExist"), LocalizationHelper.GetString("Common.Warning"), icon: MessageBoxImage.Warning);
            return;
        }

        Task.Run(() => TryToStartPcClient(test: true));
    }
}
