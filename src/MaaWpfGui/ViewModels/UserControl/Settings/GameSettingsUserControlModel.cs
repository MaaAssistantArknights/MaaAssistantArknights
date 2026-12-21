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
            ToolboxViewModel.UpdateMiniGameTaskList();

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
        ToolboxViewModel.UpdateMiniGameTaskList();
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

    public void RunScript(string str, bool showLog = true)
    {
        if (!CanRunScript(str))
        {
            return;
        }

        Func<bool> func = str switch {
            StartWithScriptKey => () => ExecuteScript(StartsWithScript),
            EndWithScriptKey => () => ExecuteScript(EndsWithScript),
            _ => () => false,
        };

        if (!showLog)
        {
            if (!func())
            {
                _logger.Warning("Failed to execute the script.");
            }

            return;
        }

        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.StartTask") + LocalizationHelper.GetString(str));
        if (func())
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.CompleteTask") + LocalizationHelper.GetString(str));
        }
        else
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.TaskError") + LocalizationHelper.GetString(str), UiLogColor.Warning);
        }
    }

    private static bool ExecuteScript(string scriptPath)
    {
        try
        {
            scriptPath = scriptPath.Trim();

            if (string.IsNullOrWhiteSpace(scriptPath))
            {
                return false;
            }

            scriptPath = Regex.Replace(scriptPath, @"\p{C}", string.Empty);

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

            var process = new Process {
                StartInfo = new ProcessStartInfo {
                    FileName = fileName,
                    Arguments = arguments,
                    WindowStyle = minimized ? ProcessWindowStyle.Minimized : ProcessWindowStyle.Normal,
                    CreateNoWindow = createNoWindow,
                    UseShellExecute = !createNoWindow,
                },
            };
            process.Start();
            process.WaitForExit();
            return true;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to execute script {ScriptPath}", scriptPath);
            return false;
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
