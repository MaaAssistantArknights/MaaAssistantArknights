// <copyright file="SwitchThemeTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Linq;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Utilities;
using Stylet;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public class SwitchThemeTaskUserControlModel : TaskSettingsViewModel, SwitchThemeTaskUserControlModel.ISerialize
{
    static SwitchThemeTaskUserControlModel()
    {
        Instance = new();
        Instances.AsstProxy.AsstSubTaskMsgEvent += Instance.ProcSubTaskMsg;
    }

    public static SwitchThemeTaskUserControlModel Instance { get; }

    public bool UiConfigGuardEnabled
    {
        get => GetTaskConfig<SwitchThemeTask>().UiConfigGuardEnabled;
        set => SetTaskConfig<SwitchThemeTask>(t => t.UiConfigGuardEnabled == value, t => t.UiConfigGuardEnabled = value);
    }

    public ObservableCollection<ThemeItem> Themes { get; } = [];

    /// <summary>
    /// Gets or sets Core 本次随机选中的目标主题名，由 AsstProxy 从 SelectTheme 子任务回调的识别文本写入，供切换结果日志引用。
    /// </summary>
    public string CurrentTargetTheme { get; set; } = string.Empty;

    public SwitchThemeTaskUserControlModel()
    {
        Themes.CollectionChanged += Themes_CollectionChanged;
    }

    public void AddTheme()
    {
        var item = new ThemeItem();
        item.PropertyChanged += ThemeItem_PropertyChanged;
        Themes.Add(item);
    }

    public void RemoveTheme(ThemeItem theme)
    {
        Themes.Remove(theme);
    }

    /// <summary>
    /// 将主题名列表同步回任务配置，空白项不保存。
    /// </summary>
    private void SyncThemesToTaskConfig()
    {
        var list = Themes.Select(t => t.Name.Trim()).Where(name => !string.IsNullOrEmpty(name)).ToList();
        SetTaskConfig<SwitchThemeTask>(t => t.Themes.SequenceEqual(list), t => t.Themes = list);
    }

    private void Themes_CollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (e.Action is NotifyCollectionChangedAction.Remove or NotifyCollectionChangedAction.Replace)
        {
            e.OldItems?.OfType<ThemeItem>().ToList().ForEach(item => item.PropertyChanged -= ThemeItem_PropertyChanged);
        }
        SyncThemesToTaskConfig();
    }

    private void ThemeItem_PropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (!IsRefreshingUI)
        {
            SyncThemesToTaskConfig();
        }
    }

    /// <summary>
    /// 本轮队列里有启用随机轮换保护的更换主题任务时，在全部任务之后追加恢复任务。须在其余任务都追加完之后调用。
    /// </summary>
    /// <param name="tasks">本轮实际参与的任务</param>
    /// <returns>追加的 Core 任务 id，未追加时为空</returns>
    public static IEnumerable<int> AppendUiConfigGuardRestore(IEnumerable<BaseTask> tasks)
    {
        if (tasks.OfType<SwitchThemeTask>().FirstOrDefault(t => t.UiConfigGuardEnabled) is not { } theme)
        {
            return [];
        }

        var task = new AsstUiConfigGuardTask {
            Mode = "restore",
            Theme = theme.UiConfigGuardPendingTheme,
            Random = theme.UiConfigGuardPendingRandom,
        };
        var (isSuccess, id) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.SwitchTheme, task);
        return isSuccess ? [id] : [];
    }

    private static void SetUiConfigGuardPending(string theme, bool? random)
    {
        foreach (var task in ConfigFactory.CurrentConfig.TaskQueue.OfType<SwitchThemeTask>())
        {
            task.UiConfigGuardPendingTheme = theme;
            task.UiConfigGuardPendingRandom = random;
        }
    }

    public void ProcSubTaskMsg(AsstMsg msg, AsstSubTaskMsg? details)
    {
        if (msg != AsstMsg.SubTaskExtraInfo)
        {
            return;
        }

        switch (details?.What)
        {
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
        if (baseTask is not SwitchThemeTask task)
        {
            return;
        }

        IsRefreshingUI = true;
        foreach (var item in Themes)
        {
            item.PropertyChanged -= ThemeItem_PropertyChanged;
        }

        Themes.CollectionChanged -= Themes_CollectionChanged;
        Themes.Clear();
        foreach (var name in task.Themes)
        {
            var item = new ThemeItem(name);
            item.PropertyChanged += ThemeItem_PropertyChanged;
            Themes.Add(item);
        }

        Themes.CollectionChanged += Themes_CollectionChanged;
        NotifyOfPropertyChange(nameof(UiConfigGuardEnabled));
        IsRefreshingUI = false;
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not SwitchThemeTask theme || taskId > 0)
            {
                return (null, []);
            }

            // 未填写主题名且未开启随机轮换保护时跳过任务
            if (theme.Themes.Count == 0 && !theme.UiConfigGuardEnabled)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.SwitchTheme.Skipped"), UiLogColor.Info);
                return (null, []);
            }

            Instances.TaskQueueViewModel.AddLogSection(theme.NameOrTaskType);

            List<int> ids = [];
            if (theme.UiConfigGuardEnabled)
            {
                // 先记下当前主题并关闭随机轮换，再切到目标主题；恢复任务由 AppendUiConfigGuardRestore 追加在队列最后
                var (guardSuccess, guardId) = Instances.AsstProxy.AsstAppendTaskWithEncoding(
                    TaskType.SwitchTheme,
                    new AsstUiConfigGuardTask {
                        Mode = "save",
                        Theme = theme.UiConfigGuardPendingTheme,
                        Random = theme.UiConfigGuardPendingRandom,
                    });
                if (!guardSuccess)
                {
                    return (false, []);
                }

                ids.Add(guardId);
            }

            if (theme.Themes.Count > 0)
            {
                var (isSuccess, id) = Instances.AsstProxy.AsstAppendTaskWithEncoding(
                    TaskType.SwitchTheme,
                    new AsstSwitchThemeTask { Themes = theme.Themes });
                if (!isSuccess)
                {
                    return (false, []);
                }

                ids.Add(id);
            }

            return (true, ids);
        }
    }

    public class ThemeItem(string name = "") : PropertyChangedBase
    {
        public string Name { get => field; set => SetAndNotify(ref field, value); } = name;
    }
}
