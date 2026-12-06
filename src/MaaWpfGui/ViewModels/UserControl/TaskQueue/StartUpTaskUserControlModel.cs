// <copyright file="StartUpTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Collections.Generic;
using System.Linq;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.ViewModels.UI;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public class StartUpTaskUserControlModel : TaskSettingsViewModel, StartUpTaskUserControlModel.ISerialize
{
    static StartUpTaskUserControlModel()
    {
        Instance = new();
        Instances.AsstProxy.AsstSubTaskMsgEvent += Instance.ProcSubTaskMsg;
    }

    public static StartUpTaskUserControlModel Instance { get; }

    public string AccountName
    {
        get => GetTaskConfig<StartUpTask>().AccountName;
        set {
            value = value.Trim();
            SetTaskConfig<StartUpTask>(t => t.AccountName == value, t => t.AccountName = value);
        }
    }

    public bool AccountSwitchEnabled
    {
        get => GetTaskConfig<StartUpTask>().AccountSwitchEnabled ?? false;
        set => SetTaskConfig<StartUpTask>(t => t.AccountSwitchEnabled == value, t => t.AccountSwitchEnabled = value);
    }

    public bool UiConfigGuardEnabled
    {
        get => GetTaskConfig<StartUpTask>().UiConfigGuardEnabled;
        set => SetTaskConfig<StartUpTask>(t => t.UiConfigGuardEnabled == value, t => t.UiConfigGuardEnabled = value);
    }

    /// <summary>
    /// 本轮队列里启用了界面配置保护时，在全部任务之后追加恢复任务。须在其余任务都追加完之后调用。
    /// </summary>
    /// <param name="tasks">本轮实际参与的任务</param>
    /// <returns>追加的 Core 任务 id，未追加时为空</returns>
    public static IEnumerable<int> AppendUiConfigGuardRestore(IEnumerable<BaseTask> tasks)
    {
        if (tasks.OfType<StartUpTask>().FirstOrDefault(t => t.UiConfigGuardEnabled) is not { } startUp)
        {
            return [];
        }

        var task = new AsstUiConfigGuardTask {
            Mode = "restore",
            Theme = startUp.UiConfigGuardPendingTheme,
            Random = startUp.UiConfigGuardPendingRandom,
        };
        var (isSuccess, id) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.StartUp, task);
        return isSuccess ? [id] : [];
    }

    private static void SetUiConfigGuardPending(string theme, bool? random)
    {
        foreach (var startUp in ConfigFactory.CurrentConfig.TaskQueue.OfType<StartUpTask>())
        {
            startUp.UiConfigGuardPendingTheme = theme;
            startUp.UiConfigGuardPendingRandom = random;
        }
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public async void AccountSwitchManualRun()
    {
        if (TaskSettingVisibilityInfo.CurrentTask is not StartUpTask startUp)
        {
            Instances.TaskQueueViewModel.AddLog("Current task is not StartUpTask", UiLogColor.Error);
            return;
        }
        var task = new StartUpTask() { AccountSwitchEnabled = true, AccountName = startUp.AccountName };
        await Instances.TaskQueueViewModel.LinkStartWithTasks([task]);
    }

    public void ProcSubTaskMsg(AsstMsg msg, AsstSubTaskMsg? details)
    {
        if (msg != AsstMsg.SubTaskExtraInfo)
        {
            return;
        }

        switch (details?.What)
        {
            case "AccountSwitch":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.AccountSwitch") + $" -->> {details?.Details?["account_name"]}", UiLogColor.Info); // subTaskDetails!["current_account"]
                break;

            case "UiConfigGuardSaved":
                {
                    var theme = details!.Details?["theme"]?.ToString() ?? string.Empty;
                    var random = details!.Details?["random"]?.ToObject<bool>() ?? false;
                    SetUiConfigGuardPending(theme, random);
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.UiConfigGuard.Saved", theme), UiLogColor.Info);
                    if (details!.Details?["random_turned_off"]?.ToObject<bool>() is true)
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.UiConfigGuard.RandomTurnedOff"), UiLogColor.Info);
                    }

                    break;
                }

            case "UiConfigGuardRestored":
                {
                    SetUiConfigGuardPending(string.Empty, null);
                    var theme = details!.Details?["theme"]?.ToString() ?? string.Empty;
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.UiConfigGuard.Restored", theme), UiLogColor.Success);
                    if (details!.Details?["random"]?.ToObject<bool>() is true)
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.UiConfigGuard.RandomRestored"), UiLogColor.Success);
                    }

                    break;
                }

            case "UiConfigGuardSaveFailed":
                {
                    // 开关可能已被点过时 Core 会带上记录，照样持久化，结束时或下一轮据此恢复
                    var theme = details!.Details?["theme"]?.ToString();
                    if (!string.IsNullOrEmpty(theme))
                    {
                        SetUiConfigGuardPending(theme, details!.Details?["random"]?.ToObject<bool>() ?? false);
                    }

                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.UiConfigGuard.SaveFailed"), UiLogColor.Warning);
                    break;
                }

            case "UiConfigGuardNothingToRestore":
                SetUiConfigGuardPending(string.Empty, null);
                break;

            case "UiConfigGuardRestoreFailed":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.UiConfigGuard.RestoreFailed"), UiLogColor.Warning);
                break;

            case "UiConfigGuardUnsupported":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.UiConfigGuard.Unsupported"), UiLogColor.Warning);
                break;
        }
    }

    public override void RefreshUI(BaseTask baseTask)
    {
        if (baseTask is StartUpTask)
        {
            Refresh();
        }
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not StartUpTask startUp)
            {
                return (null, []);
            }

            var clientType = SettingsViewModel.GameSettings.ClientType;
            var accountName = !SettingsViewModel.ConnectSettings.IsPCConnectConfig &&
                clientType is ClientType.Official or ClientType.Bilibili or ClientType.Txwy or ClientType.KR &&
                startUp.AccountSwitchEnabled is true
                    ? startUp.AccountName
                    : string.Empty;

            var task = new AsstStartUpTask() {
                ClientType = clientType,
                StartGame = SettingsViewModel.GameSettings.StartGame,
                AccountName = accountName,
                UiConfigGuard = startUp.UiConfigGuardEnabled,
                UiConfigGuardTheme = startUp.UiConfigGuardEnabled ? startUp.UiConfigGuardPendingTheme : string.Empty,
                UiConfigGuardRandom = startUp.UiConfigGuardEnabled ? startUp.UiConfigGuardPendingRandom : null,
            };

            return taskId switch {
                int id when id > 0 => (Instances.AsstProxy.AsstSetTaskParamsEncoded(id, task), [id]),
                null => FromSingle(Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.StartUp, task)),
                _ => (null, []),
            };
        }
    }
}
