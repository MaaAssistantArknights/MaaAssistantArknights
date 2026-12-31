// <copyright file="GameSettingsUserControlModel.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.TaskQueue;
using MaaWpfGui.ViewModels.UserControl.Toolbox;
using Serilog;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Settings;

public class GameSettingsUserControlModel : PropertyChangedBase
{
    static GameSettingsUserControlModel()
    {
        Instance = new();
        LocalizationHelper.LanguageChanged += Instance.RefreshLocalization;
    }

    public static GameSettingsUserControlModel Instance { get; }

    private static readonly ILogger _logger = Log.ForContext<GameSettingsUserControlModel>();

    private static VersionUpdateSettingsUserControlModel VersionUpdateSettings => SettingsViewModel.VersionUpdateSettings;

    public bool StartGame
    {
        get => SettingsViewModel.ConnectSettings.IsPCConnectConfig ? false : field;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.StartGame = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.StartGame;

    /// <summary>
    /// Gets the list of the client types.
    /// </summary>
    public LocalizedObservableList<ClientType> ClientTypeList { get; } = new(
        (ClientType.Official, "Settings.Game.ClientType.Official"),
        (ClientType.Bilibili, "Settings.Game.ClientType.Bilibili"),
        (ClientType.EN, "Settings.Game.ClientType.YoStarEN"),
        (ClientType.JP, "Settings.Game.ClientType.YoStarJP"),
        (ClientType.KR, "Settings.Game.ClientType.YoStarKR"),
        (ClientType.Txwy, "Settings.Game.ClientType.Txwy"));

    private ClientType _clientType = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ClientType;

    /// <summary>
    /// Gets or sets the client type.
    /// 写入配置并联动刷新关卡列表；跨资源组切换（官服/B 服互切除外）时重载 Core 资源并询问重启。
    /// </summary>
    public ClientType ClientType
    {
        get => _clientType;
        set {
            var oldValue = _clientType;
            if (!SetAndNotify(ref _clientType, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ClientType = value;
            VersionUpdateSettings.ResourceInfoUpdate();
            FightTaskUserControlModel.Instance.UpdateStageList();
            DepotMaintainTaskUserControlModel.Instance.UpdateStageList();
            Instances.TaskQueueViewModel.UpdateDatePrompt();

            // 主题列表的 ｢未适配｣ 后缀按客户端类型求值
            RoguelikeTaskUserControlModel.Instance.RoguelikeThemeList.RefreshLocalization();
            ReclamationUserControlModel.Instance.ReclamationThemeList.RefreshLocalization();

            if (!NeedRestartAfterClientTypeChange(oldValue, value))
            {
                Instances.AsstProxy.Connected = false;
                return;
            }

            Task.Run(() => { Instances.AsstProxy.LoadResource(); });

            SettingsViewModel.AskRestartToApplySettings(value is ClientType.EN);
        }
    }

    /// <summary>
    /// 绕开 <see cref="ClientType"/> 属性 setter 的副作用（资源重载、联网刷新与重启询问），
    /// 仅写配置与后备字段，并以全量属性变更通知刷新绑定。仅供 README 截图演示模式使用。
    /// </summary>
    /// <param name="clientType">目标客户端类型。</param>
    public void SetClientTypeQuietly(ClientType clientType)
    {
        ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ClientType = clientType;
        _clientType = clientType;
        Refresh();
    }

    private static bool NeedRestartAfterClientTypeChange(ClientType oldType, ClientType newType)
    {
        if (oldType == newType)
        {
            return false;
        }

        // 官服 <-> B服 之间切换不需要重启
        return (oldType != ClientType.Official || newType != ClientType.Bilibili) &&
               (oldType != ClientType.Bilibili || newType != ClientType.Official);
    }

    public bool DeploymentWithPause
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.DeployWithPause = value;
            SettingsViewModel.ConnectSettings.UpdateInstanceSettings();
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.DeployWithPause;

    public bool EnablePreRunScript
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.EnablePreRunScript = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.EnablePreRunScript ?? false;

    public string StartsWithScript
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.PreRunScript = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.PreRunScript;

    public bool EnablePostRunScript
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.EnablePostRunScript = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.EnablePostRunScript ?? false;

    public string EndsWithScript
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.PostRunScript = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.PostRunScript;

    public bool CopilotWithScript
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ExecuteScriptOnCopilot = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ExecuteScriptOnCopilot;

    public bool ManualStopWithScript
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ExecuteScriptOnManualStop = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ExecuteScriptOnManualStop;

    /// <summary>
    /// RunScript 的 ｢开始前脚本｣ 参数值，兼作任务日志显示用的本地化 key。
    /// 内部 switch 与全部调用方共用此常量，两侧保持一致，改名只动这里。
    /// </summary>
    public const string StartWithScriptKey = "Settings.Game.StartsWithScript";

    /// <summary>
    /// RunScript 的 ｢结束后脚本｣ 参数值，兼作任务日志显示用的本地化 key。
    /// 内部 switch 与全部调用方共用此常量，两侧保持一致，改名只动这里。
    /// </summary>
    public const string EndWithScriptKey = "Settings.Game.EndsWithScript";

    public bool CanRunScript(string key) => key switch {
        StartWithScriptKey => EnablePreRunScript && !string.IsNullOrWhiteSpace(StartsWithScript),
        EndWithScriptKey => EnablePostRunScript && !string.IsNullOrWhiteSpace(EndsWithScript),
        _ => false,
    };

    /// <summary>
    /// 执行脚本。未启用时返回 null，启动失败时 ExitCode 为 null。
    /// </summary>
    /// <param name="key">脚本设置项。</param>
    /// <param name="showLog">是否写入主队列日志。自动战斗在自己的页面显示结果。</param>
    /// <returns>退出码、日志文本和仅供本地悬浮提示使用的错误详情。</returns>
    public (int? ExitCode, string Message, string? Error)? RunScript(string key, bool showLog = true)
    {
        if (!CanRunScript(key))
        {
            return null;
        }

        var scriptPath = key == StartWithScriptKey ? StartsWithScript : EndsWithScript;
        if (showLog)
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.StartTask") + LocalizationHelper.GetString(key));
        }

        var (exitCode, error) = ExecuteScript(scriptPath);
        var name = LocalizationHelper.GetString(key);
        if (exitCode == 0)
        {
            if (showLog)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.CompleteTask") + name);
            }

            return (exitCode, name, null);
        }

        if (exitCode.HasValue)
        {
            name = LocalizationHelper.GetStringFormat("Asst.TaskQueue.ScriptExitCode", name, exitCode.Value);
        }

        // 脚本输出可能含敏感信息，只在本地悬浮提示中显示，不写入任务日志正文和通知。
        var message = LocalizationHelper.GetString("Asst.TaskQueue.TaskError") + name;
        if (showLog)
        {
            Execute.OnUIThread(() => {
                var toolTip = string.IsNullOrWhiteSpace(error) ? null : error.CreateTooltip();
                Instances.TaskQueueViewModel.AddLog(message, UiLogColor.Warning, toolTip: toolTip);
            });
        }

        return (exitCode, message, error);
    }

    private static (int? ExitCode, string? Error) ExecuteScript(string scriptPath)
    {
        try
        {
            scriptPath = Regex.Replace(scriptPath.Trim(), @"\p{C}", string.Empty);

            string fileName;
            string arguments;

            if (scriptPath.StartsWith('\"'))
            {
                var parts = scriptPath.Split("\"", 3);
                fileName = parts[1];
                arguments = parts.Length > 2 ? parts[2] : string.Empty;
            }
            else
            {
                fileName = scriptPath;
                arguments = string.Empty;
            }

            bool createNoWindow = arguments.Contains("-noWindow");
            bool minimized = arguments.Contains("-minimized");

            if (createNoWindow)
            {
                arguments = arguments.Replace("-noWindow", string.Empty).Trim();
            }

            if (minimized)
            {
                arguments = arguments.Replace("-minimized", string.Empty).Trim();
            }

            using var process = new Process {
                StartInfo = new ProcessStartInfo {
                    FileName = fileName,
                    Arguments = arguments,
                    WindowStyle = minimized ? ProcessWindowStyle.Minimized : ProcessWindowStyle.Normal,
                    CreateNoWindow = createNoWindow,
                    UseShellExecute = !createNoWindow,
                    RedirectStandardError = createNoWindow,
                },
            };
            if (!process.Start())
            {
                _logger.Warning("Failed to start script");
                return (null, null);
            }

            using var reader = process.StartInfo.RedirectStandardError ? process.StandardError : null;
            var error = new StringBuilder();
            var readError = reader is null ? null : ReadScriptErrorAsync(reader, error);
            process.WaitForExit();
            var exitCode = process.ExitCode;
            if (exitCode == 0)
            {
                return (exitCode, null);
            }

            _logger.Warning("Script exited with code {ExitCode}", exitCode);

            // 子进程可能继承管道，超时后只显示已收到的内容。
            readError?.Wait(TimeSpan.FromSeconds(1));
            lock (error)
            {
                return (exitCode, error.ToString().Trim());
            }
        }
        catch (Exception ex)
        {
            // 启动异常的消息可能包含命令行参数。
            _logger.Warning("Failed to execute script: {ExceptionType} ({HResult})", ex.GetType().Name, ex.HResult);
            return (null, ex.Message);
        }
    }

    private static async Task ReadScriptErrorAsync(StreamReader reader, StringBuilder error)
    {
        try
        {
            var buffer = new char[1024];
            int count;
            while ((count = await reader.ReadAsync(buffer.AsMemory()).ConfigureAwait(false)) > 0)
            {
                // 提示只保留开头的报错，读满后仍需排空管道，否则脚本可能阻塞。
                lock (error)
                {
                    error.Append(buffer, 0, Math.Min(count, buffer.Length - error.Length));
                }
            }
        }
        catch (Exception ex) when (ex is IOException or ObjectDisposedException)
        {
            _logger.Debug(ex, "Script stderr pipe closed while reading");
        }
    }

    public bool BlockSleep
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.BlockSleep = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.BlockSleep;

    public bool BlockSleepWithScreenOn
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.BlockSleepWithScreenOn = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.BlockSleepWithScreenOn;

    #region 任务超时

    public const int TimeoutMaxMinutes = 11451;

    /// <summary>
    /// Gets or sets a value indicating whether 是否启用运行时长上限，null 为右键半选，仅生效一次
    /// </summary>
    public bool? EnableRunDurationLimit
    {
        get; set {
            SetAndNotify(ref field, value);
            NotifyOfPropertyChange(nameof(RunDurationLimitActive));
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.EnableRunDurationLimit = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.EnableRunDurationLimit;

    /// <summary>
    /// Gets a value indicating whether 运行时长上限生效（勾选或右键半选）
    /// </summary>
    public bool RunDurationLimitActive => EnableRunDurationLimit != false;

    public int RunDurationLimitMinutes
    {
        get; set {
            value = value.Clamp(1, TimeoutMaxMinutes);
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.RunDurationLimitMinutes = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.RunDurationLimitMinutes;

    /// <summary>
    /// Gets or sets a value indicating whether 到达运行时长上限停止后是否执行完成后动作
    /// </summary>
    public bool RunDurationLimitExecutePostActions
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.RuntimeSettings.RunDurationLimitExecutePostActions = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.RuntimeSettings.RunDurationLimitExecutePostActions;

    #endregion 任务超时

    /// <summary>
    /// 刷新构造时缓存的本地化列表文本。
    /// </summary>
    private void RefreshLocalization()
    {
        ClientTypeList.RefreshLocalization();
    }
}
