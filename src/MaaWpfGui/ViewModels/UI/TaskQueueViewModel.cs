// <copyright file="TaskQueueViewModel.cs" company="MaaAssistantArknights">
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
using System.Buffers;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media.Imaging;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Services.Notification;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using MaaWpfGui.Utilities.ComputerUsage;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.Items;
using MaaWpfGui.ViewModels.UserControl.Settings;
using MaaWpfGui.ViewModels.UserControl.TaskQueue;
using MaaWpfGui.Views.Dialogs;
using Semver;
using Serilog;
using Stylet;
using Stylet.Xaml;
using static MaaWpfGui.Configuration.Global.Gui;
using static MaaWpfGui.Main.AsstProxy;
using Application = System.Windows.Application;
using Screen = Stylet.Screen;
using Task = System.Threading.Tasks.Task;

namespace MaaWpfGui.ViewModels.UI;

/// <summary>
/// The view model of task queue.
/// </summary>
// 通过 container.Get<TaskQueueViewModel>(); 实例化或获取实例
public class TaskQueueViewModel : Screen
{
    private readonly RunningState _runningState;

    private static readonly ILogger _logger = Log.ForContext<TaskQueueViewModel>();

    public static SemaphoreSlim TaskQueueSerializingLock { get; } = new(1, 1);

    /// <summary>
    /// Gets or private sets the view models of task items.
    /// </summary>
    public ObservableCollection<TaskItemViewModel> TaskItemViewModels { get; private set; } = [];

    /// <summary>
    /// Gets the visibility of task setting views.
    /// </summary>
    public static TaskSettingVisibilityInfo TaskSettingVisibilities => TaskSettingVisibilityInfo.Instance;

    public static SettingsViewModel TaskSettingDataContext => Instances.SettingsViewModel;

    /// <summary>
    /// Gets the after action setting.
    /// </summary>
    public PostActionSetting PostActionSetting { get; } = PostActionSetting.Instance;

    #region 长草任务Model

    /// <summary>
    /// Gets 连接任务Model
    /// </summary>
    public static StartUpTaskUserControlModel StartUpTask => StartUpTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 战斗任务Model
    /// </summary>
    public static FightTaskUserControlModel FightTask => FightTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 干员培养任务Model
    /// </summary>
    public static OperProgressTaskUserControlModel OperProgressTask => OperProgressTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 招募任务Model
    /// </summary>
    public static RecruitTaskUserControlModel RecruitTask => RecruitTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 信用及购物任务Model
    /// </summary>
    public static MallTaskUserControlModel MallTask => MallTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 基建任务Model
    /// </summary>
    public static InfrastTaskUserControlModel InfrastTask => InfrastTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 领取奖励任务
    /// </summary>
    public static AwardTaskUserControlModel AwardTask => AwardTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 肉鸽任务Model
    /// </summary>
    public static RoguelikeTaskUserControlModel RoguelikeTask => RoguelikeTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 更新用户数据任务Model
    /// </summary>
    public static UserDataUpdateTaskUserControlModel UserDataUpdateTask => UserDataUpdateTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 库存维持任务Model
    /// </summary>
    public static DepotMaintainTaskUserControlModel DepotMaintainTask => DepotMaintainTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 更换主题任务Model
    /// </summary>
    public static SwitchThemeTaskUserControlModel SwitchThemeTask => SwitchThemeTaskUserControlModel.Instance;

    /// <summary>
    /// Gets 生稀盐酸任务Model
    /// </summary>
    public static CustomTaskUserControlModel CustomTask => CustomTaskUserControlModel.Instance;

    #endregion 长草任务Model

    private static readonly IEnumerable<TaskSettingsViewModel> _taskViewModelTypes = InitTaskViewModelList();

    /// <summary>
    /// 实时更新任务顺序与依赖任务列表的派生属性
    /// </summary>
    /// <param name="sender">ignored object</param>
    /// <param name="e">ignored NotifyCollectionChangedEventArgs</param>
    public void TaskItemSelectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        Application.Current.Dispatcher.InvokeAsync(() => {
            if (e.Action == NotifyCollectionChangedAction.Move)
            {
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.SortingMaster);
                int oldIndex = e.OldStartingIndex;
                int newIndex = e.NewStartingIndex;

                ConfigFactory.CurrentConfig.TaskQueue.Move(oldIndex, newIndex);

                int start = Math.Min(oldIndex, newIndex);
                int end = Math.Max(oldIndex, newIndex);

                // Move 会导致区间内所有任务顺序变化，必须全部更新
                for (int i = start; i <= end; i++)
                {
                    TaskItemViewModels[i].Index = i;
                }

                int currentIndex = TaskSettingVisibilities.CurrentIndex;
                if (currentIndex == oldIndex)
                {
                    TaskSettingVisibilities.CurrentIndex = newIndex;
                }
                else if (currentIndex >= start && currentIndex <= end)
                {
                    TaskSettingVisibilities.CurrentIndex = currentIndex + (oldIndex < newIndex ? -1 : 1);
                }
            }
            else if (e.Action == NotifyCollectionChangedAction.Add)
            {
                EnableAfterActionSetting = false;
                TaskItemViewModels[e.NewStartingIndex].Index = e.NewStartingIndex;
                TaskItemViewModels.FirstOrDefault(i => i.EnableSetting)?.EnableSetting = false;
                TaskItemViewModels[e.NewStartingIndex].EnableSetting = true;

                for (int i = e.NewStartingIndex + 1; i < TaskItemViewModels.Count; i++)
                {
                    TaskItemViewModels[i].Index = i;
                }

                NotifyTaskMoveAvailability();
            }
            else if (e.Action == NotifyCollectionChangedAction.Remove)
            {
                foreach (var item in e.OldItems?.OfType<TaskItemViewModel>() ?? [])
                {
                    (item as IDisposable)?.Dispose(); // 释放事件订阅
                }

                int currentIndex = TaskSettingVisibilities.CurrentIndex;
                if (e.OldStartingIndex >= 0 && e.OldStartingIndex < ConfigFactory.CurrentConfig.TaskQueue.Count)
                {
                    TaskSettingVisibilities.Set(e.OldStartingIndex, false);
                    ConfigFactory.CurrentConfig.TaskQueue.RemoveAt(e.OldStartingIndex);
                }

                // 更新后续任务的索引
                for (int i = e.OldStartingIndex; i < TaskItemViewModels.Count; i++)
                {
                    TaskItemViewModels[i].Index = i;
                }
                if (e.OldStartingIndex == currentIndex)
                {
                    var task = TaskItemViewModels.FirstOrDefault(i => i.Index == e.OldStartingIndex);
                    task ??= TaskItemViewModels.FirstOrDefault(i => i.Index == e.OldStartingIndex - 1);
                    task?.EnableSetting = true;
                }
                else if (e.OldStartingIndex < currentIndex)
                {
                    TaskSettingVisibilities.CurrentIndex = currentIndex - 1;
                }

                NotifyTaskMoveAvailability();
            }
            else if (e.Action == NotifyCollectionChangedAction.Reset)
            {
                ConfigFactory.CurrentConfig.TaskQueue.Clear();
                TaskSettingVisibilities.SetPostAction(true);
            }

            // Move 不改变队列内容，其余操作都可能增删开始唤醒任务
            if (e.Action != NotifyCollectionChangedAction.Move)
            {
                NotifyOfPropertyChange(nameof(StartUpTaskCount));
            }
        });
    }

    /// <summary>
    /// 行数增减后全量补发上移/下移可用性通知：末行判定依赖集合总数，
    /// Index 不变的行（插入点/删除点之前）不会经 Index 依赖链刷新
    /// </summary>
    private void NotifyTaskMoveAvailability()
    {
        foreach (var item in TaskItemViewModels)
        {
            item.NotifyMoveAvailabilityChanged();
        }
    }

    #region Overlay

    public static void ChooseOverlayTarget()
    {
        try
        {
            var owner = Application.Current.MainWindow;
            var picker = new ProcessPickerDialogView { Owner = owner };
            var ok = picker.ShowDialog();
            if (ok == true && picker.SelectedHwnd != IntPtr.Zero)
            {
                var overlayVm = Instances.OverlayViewModel;
                if (overlayVm != null)
                {
                    overlayVm.SetTargetHwnd(picker.SelectedHwnd);
                    if (overlayVm.IsCreated)
                    {
                        overlayVm.Close();
                        overlayVm.EnsureCreated();
                    }
                }
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to choose overlay target");
        }
    }

    public bool IsOverlayEnabled { get => field; set => SetAndNotify(ref field, value); }

    public static void EnableOverlay()
    {
        if (Instances.TaskQueueViewModel.IsOverlayEnabled)
        {
            return;
        }

        Instances.TaskQueueViewModel.IsOverlayEnabled = true;
        Instances.OverlayViewModel?.EnsureCreated();
    }

    public static void DisableOverlay()
    {
        if (!Instances.TaskQueueViewModel.IsOverlayEnabled)
        {
            return;
        }

        Instances.TaskQueueViewModel.IsOverlayEnabled = false;
        Instances.OverlayViewModel?.Close();
    }

    public static void ToggleOverlay()
    {
        if (Instances.TaskQueueViewModel.IsOverlayEnabled)
        {
            DisableOverlay();
        }
        else
        {
            EnableOverlay();
        }
    }

    #endregion Overlay

    /// <summary>
    /// Gets or private sets the view models of log items.
    /// </summary>
    public ObservableCollection<LogItemViewModel> LogItemViewModels { get; private set; } = [];

    /// <summary>
    /// Gets the grouped log cards. Each card contains multiple <see cref="LogItemViewModel"/>.
    /// </summary>
    public ObservableCollection<LogCardItemViewModel> LogCardViewModels { get; private set; } = [];

    private static readonly Random _logRandom = new();

    private bool TryMergeIntoLastCard(string content, string color, string weight, ToolTip? toolTip)
    {
        // Merge into last existing card when it exists and is not sealed.
        if (LogCardViewModels.Count == 0)
        {
            return false;
        }

        var lastCard = LogCardViewModels[^1];
        var log = new LogItemViewModel(content, color, weight, toolTip: toolTip);

        var isAprilFools = DateTime.UtcNow.ToYjDate().IsAprilFoolsDay();
        if (isAprilFools)
        {
            log.Content = "thinking 🤔";
        }

        LogItemViewModels.Add(log);
        lastCard.Items.Add(log);

        if (isAprilFools)
        {
            Execute.OnUIThread(async () => {
                await Task.Delay(_logRandom.Next(800, 1500));
                log.Content = string.Empty;
                foreach (var ch in content)
                {
                    log.Content += ch;
                    await Task.Delay(_logRandom.Next(10, 35));
                }
            });
        }
        return true;
    }

    /// <summary>
    /// Gets or private sets the single download-related log item.
    /// Use a single LogItemViewModel instead of a collection because only one entry is shown.
    /// </summary>
    private LogItemViewModel _downloadLogItemViewModel = new(string.Empty);

    public LogItemViewModel DownloadLogItemViewModel
    {
        get => _downloadLogItemViewModel;
        private set => SetAndNotify(ref _downloadLogItemViewModel, value);
    }

    #region LogThumbnails

    private readonly SemaphoreSlim _logThumbnailSemaphore = new(1, 1);

    private const int LogThumbnailWidth = 640;
    private const int LogThumbnailHeight = 360;

    private static int MaxLogItemsWithThumbnails => SettingsViewModel.GuiSettings.MaxNumberOfLogThumbnails;

    private async Task AttachThumbnailToCardAsync(LogCardItemViewModel card, bool forceScreencap, bool setToolTipOnLastLogItem = false)
    {
        if (card is null)
        {
            _logger.Warning("Cannot attach thumbnail to null log card.");
            return;
        }

        try
        {
            var thumbnail = await GetOrCaptureLogThumbnailAsync(forceScreencap).ConfigureAwait(false);
            if (thumbnail is null)
            {
                return;
            }

            await Execute.OnUIThreadAsync(() => {
                // 检查卡片是否还在集合中，避免给已清空的卡片赋值
                if (!LogCardViewModels.Contains(card))
                {
                    return;
                }
                card.Thumbnail = thumbnail;
                TrimOldThumbnails();

                // 若需要将当前 Card 图片作为 ToolTip，在缩略图挂载完成后设置最后一条日志的 ToolTip
                if (setToolTipOnLastLogItem && card.Items.Count > 0)
                {
                    var lastLogItem = card.Items[^1];
                    lastLogItem.ToolTip = thumbnail?.CreateTooltip();
                }
            });
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to attach thumbnail to log card");
        }
    }

    private async Task<BitmapSource?> GetOrCaptureLogThumbnailAsync(bool forceScreencap = false)
    {
        if (!await _logThumbnailSemaphore.WaitAsync(100))
        {
            return null;
        }

        try
        {
            var frameData = await Instances.AsstProxy.AsstGetImageBgrDataAsync(forceScreencap: forceScreencap).ConfigureAwait(false);
            if (frameData is null || frameData.Length == 0)
            {
                return null;
            }

            try
            {
                // 只保留小图，避免日志列表长期运行时占用过多内存。
                var thumbnail = AsstProxy.CreateBgrBitmapSourceScaled(frameData, LogThumbnailWidth, LogThumbnailHeight);
                return thumbnail;
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(frameData);
            }
        }
        finally
        {
            _logThumbnailSemaphore.Release();
        }
    }

    private void TrimOldThumbnails()
    {
        var thumbnailIndices = LogCardViewModels
            .Select((vm, index) => new { vm, index })
            .Where(x => x.vm.Thumbnail != null)
            .Select(x => x.index)
            .ToList();

        if (thumbnailIndices.Count > MaxLogItemsWithThumbnails)
        {
            for (int i = 0; i < thumbnailIndices.Count - MaxLogItemsWithThumbnails; i++)
            {
                LogCardViewModels[thumbnailIndices[i]].Thumbnail = null;
            }
        }
    }

    #endregion

    #region ActionAfterTasks

    private bool _enableAfterActionSetting;

    /// <summary>
    ///  Gets or sets a value indicating whether to show after task queue actions
    /// </summary>
    public bool EnableAfterActionSetting
    {
        get => _enableAfterActionSetting;
        set {
            SetAndNotify(ref _enableAfterActionSetting, value);
            TaskSettingVisibilityInfo.Instance.SetPostAction(value);
        }
    }

    /// <summary>
    /// 快照当前运行轮次的代次令牌与跳过标志，须在置空闲或任何异步等待之前调用。
    /// </summary>
    /// <returns>包含当前轮次代次与是否跳过完成后动作的快照。</returns>
    public (long Generation, bool SkipPostActions) CapturePostActionToken() =>
        (Volatile.Read(ref _runGeneration), _skipPostActions);

    /// <summary>
    /// 自然完成后的收尾：执行结束脚本后执行完成后动作。仅由 <see cref="AsstProxy"/> 的
    /// <c>AllTasksCompleted</c> 回调调用，结束脚本恒执行。
    /// </summary>
    /// <param name="hasErrorTask">存在出错的任务</param>
    /// <param name="postActionToken">置空闲前捕获的本轮代次与跳过标志快照</param>
    /// <returns>Task</returns>
    public async Task CheckAfterCompleted(bool hasErrorTask = false, (long Generation, bool SkipPostActions)? postActionToken = null)
    {
        var token = postActionToken ?? CapturePostActionToken();
        RunningState.Instance.LockInterrupt();
        try
        {
            await RunStopScriptOnceAsync();
            await RunPostActionsCoreAsync(hasErrorTask, token);
        }
        finally
        {
            RunningState.Instance.UnlockInterrupt();
        }
    }

    /// <summary>
    /// 手动停止路径（时长上限到点）的完成后动作；结束脚本已由 <see cref="StopManuallyAsync"/> 按开关发射。
    /// </summary>
    /// <param name="postActionToken">停止等待前捕获的本轮代次与跳过标志快照</param>
    /// <returns>Task</returns>
    private async Task RunPostActionsAfterManualStopAsync((long Generation, bool SkipPostActions) postActionToken)
    {
        RunningState.Instance.LockInterrupt();
        try
        {
            await RunPostActionsCoreAsync(postActionToken: postActionToken);
        }
        finally
        {
            RunningState.Instance.UnlockInterrupt();
        }
    }

    private async Task RunPostActionsCoreAsync(bool hasErrorTask = false, (long Generation, bool SkipPostActions)? postActionToken = null)
    {
        var (generation, skipPostActions) = postActionToken ?? CapturePostActionToken();

        // 写入预设队列等一次性配置任务跳过完成后动作，同时保留用户的 ｢仅当次｣ 勾选供后续主任务队列使用；
        // 先于 _postActionsLaunched 置位返回，避免结束脚本期间启动的新任务发射权被污染
        if (skipPostActions)
        {
            _logger.Information("Post actions skipped for current run");
            return;
        }

        // 若等待停止或结束脚本期间已启动新一轮任务，放弃旧轮次的完成后动作，防止误伤正在运行的新任务
        if (generation != Volatile.Read(ref _runGeneration))
        {
            _logger.Information("New run started, skip stale post actions");
            return;
        }

        // per-run 幂等：时长上限到点停止与 AllTasksCompleted 自然完成赛跑时只执行一次
        if (Interlocked.CompareExchange(ref _postActionsLaunched, 1, 0) is not 0)
        {
            return;
        }

        var actions = PostActionSetting;
        _logger.Information("Post actions: " + actions.ActionDescription);

        // 退出类选项的 getter 按当前连接方式过滤，在任何 await 之前取值，避免等待期间切换连接配置后关错客户端或模拟器
        var exitArknights = actions.ExitArknights;
        var exitPCClient = actions.ExitPCClient;
        var exitEmulator = actions.ExitEmulator;

        if (actions.SkipOnError && hasErrorTask)
        {
            _logger.Information("Post actions skipped, due to error tasks");
            AddLog(LocalizationHelper.GetStringFormat("TaskQueue.PostAction.SkippedDueToError"), UiLogColor.Warning);

            // 仍需还原 ｢仅当次｣ 的临时勾选，保持与正常路径一致
            actions.LoadPostActions();
            return;
        }

        // 电脑正在使用或检测失败时，只允许退出 MAA 自身，其余会改变模拟器、游戏、桌面或电源状态的动作全部跳过
        bool hasDisruptiveActions = actions.BackToAndroidHome || exitArknights || exitPCClient || exitEmulator
            || actions.LockScreen || actions.Hibernate || actions.Shutdown || actions.Sleep;

        async Task<bool> ShouldSkipForComputerUsageAsync()
        {
            ComputerUsageDecision usage = await ComputerUsageDetector.Instance.CheckAsync(
                SettingsViewModel.TimerSettings.CheckComputerUsageBeforePostActions,
                SettingsViewModel.TimerSettings.IdleThresholdMinutes);
            if (!usage.ShouldIntercept)
            {
                return false;
            }

            _logger.Warning("Post actions skipped: computer usage check intercepted ({Reason})", usage.DiagnosticReason);
            AddLog(
                usage.IsDetectionFailure
                    ? LocalizationHelper.GetStringFormat("TaskQueue.PostAction.UsageDetectionFailed", usage.FailureDetail ?? "unknown error")
                    : LocalizationHelper.GetStringFormat("TaskQueue.PostAction.SkippedComputerInUse", FormatComputerUsageReason(usage)),
                UiLogColor.Warning);
            return true;
        }

        void FinishSkippedPostActions()
        {
            if (actions.ExitSelf)
            {
                Bootstrapper.Shutdown();
            }

            actions.LoadPostActions();
        }

        if (hasDisruptiveActions && await ShouldSkipForComputerUsageAsync())
        {
            FinishSkippedPostActions();
            return;
        }

        if (actions.BackToAndroidHome)
        {
            if (await ShouldSkipForComputerUsageAsync())
            {
                FinishSkippedPostActions();
                return;
            }

            Instances.AsstProxy.AsstBackToHome();
            await Task.Delay(1000);
        }

        if (exitArknights || exitPCClient)
        {
            if (await ShouldSkipForComputerUsageAsync())
            {
                FinishSkippedPostActions();
                return;
            }

            var clientType = SettingsViewModel.GameSettings.ClientType;
            if (!Instances.AsstProxy.AsstStartCloseDown(clientType))
            {
                AddLog(LocalizationHelper.GetString("TaskQueue.PostAction.CloseArknightsFailed"), UiLogColor.Error);
            }

            await Task.Delay(1000);
        }

        if (exitEmulator)
        {
            if (await ShouldSkipForComputerUsageAsync())
            {
                FinishSkippedPostActions();
                return;
            }

            DoKillEmulator();
            await Task.Delay(1000);
        }

        if (actions.ExitSelf && !(actions.LockScreen || actions.Hibernate || actions.Shutdown || actions.Sleep))
        {
            Bootstrapper.Shutdown();
        }

        if (actions.LockScreen)
        {
            if (actions.IfNoOtherMaa && HasOtherMaa())
            {
                Bootstrapper.Shutdown();
            }
            else
            {
                if (!await DoLockScreen())
                {
                    FinishSkippedPostActions();
                    return;
                }
            }
        }

        if (actions.Hibernate)
        {
            if (actions.IfNoOtherMaa && HasOtherMaa())
            {
                Bootstrapper.Shutdown();
            }
            else
            {
                if (!await DoHibernate())
                {
                    FinishSkippedPostActions();
                    return;
                }
            }
        }

        if (actions.Shutdown)
        {
            if (actions.IfNoOtherMaa && HasOtherMaa())
            {
                Bootstrapper.Shutdown();
            }
            else
            {
                if (!await DoShutDown())
                {
                    FinishSkippedPostActions();
                    return;
                }
            }
        }

        if (actions.Sleep)
        {
            if (actions.IfNoOtherMaa && HasOtherMaa())
            {
                Bootstrapper.Shutdown();
            }
            else
            {
                if (!await DoSleep())
                {
                    FinishSkippedPostActions();
                    return;
                }
            }
        }

        if (actions.ExitSelf)
        {
            Bootstrapper.Shutdown();
        }

        actions.LoadPostActions();
        return;

        bool HasOtherMaa()
        {
            var processesCount = Process.GetProcessesByName("MAA").Length;
            _logger.Information("MAA processes count: {ProcessesCount}", processesCount);
            return processesCount > 1;
        }

        void DoKillEmulator()
        {
            if (!EmulatorHelper.KillEmulatorModeSwitcher())
            {
                AddLog(LocalizationHelper.GetString("TaskQueue.PostAction.ExitEmulatorFailed"), UiLogColor.Error);
            }
        }

        // 每个倒计时结束后、真正改变桌面或电源状态前再次检测，返回 false 表示跳过剩余完成后动作
        async Task<bool> DoLockScreen()
        {
            await Execute.OnUIThreadAsync(() => Instances.MainWindowManager?.Show());
            if (await TimerCanceledAsync(
                    LocalizationHelper.GetString("TaskQueue.PostAction.LockScreen"),
                    LocalizationHelper.GetString("TaskQueue.PostAction.LockScreen.Tip"),
                    LocalizationHelper.GetString("Common.Cancel"),
                    60,
                    preventSleep: true))
            {
                return true;
            }

            if (await ShouldSkipForComputerUsageAsync())
            {
                return false;
            }

            _logger.Information("Lock screen not canceled, proceeding to lock workstation.");
            if (!PowerManagement.LockScreen())
            {
                AddLog(LocalizationHelper.GetString("TaskQueue.PostAction.LockScreenFailed"), UiLogColor.Error);
            }

            return true;
        }

        async Task<bool> DoHibernate()
        {
            actions.LoadPostActions();

            await Execute.OnUIThreadAsync(() => Instances.MainWindowManager?.Show());
            if (await TimerCanceledAsync(
                    LocalizationHelper.GetString("TaskQueue.PostAction.Hibernate"),
                    LocalizationHelper.GetString("TaskQueue.PostAction.Hibernate.Prompt"),
                    LocalizationHelper.GetString("Common.Cancel"),
                    60,
                    preventSleep: true))
            {
                return true;
            }

            if (await ShouldSkipForComputerUsageAsync())
            {
                return false;
            }

            _logger.Information("Hibernate not canceled, proceeding to hibernate.");
            PowerManagement.Hibernate();
            return true;
        }

        async Task<bool> DoShutDown()
        {
            if (await ShouldSkipForComputerUsageAsync())
            {
                return false;
            }

            PowerManagement.Shutdown();

            await Execute.OnUIThreadAsync(() => Instances.MainWindowManager?.Show());
            if (await TimerCanceledAsync(
                    LocalizationHelper.GetString("TaskQueue.PostAction.Shutdown"),
                    LocalizationHelper.GetString("TaskQueue.PostAction.AboutToShutdown"),
                    LocalizationHelper.GetString("Common.Cancel"),
                    60,
                    preventSleep: true))
            {
                PowerManagement.AbortShutdown();
                return true;
            }

            if (await ShouldSkipForComputerUsageAsync())
            {
                _logger.Warning("Shutdown aborted: computer usage check intercepted while the countdown was active.");
                PowerManagement.AbortShutdown();
                return false;
            }

            _logger.Information("Shutdown not canceled, proceeding to exit application.");
            Bootstrapper.Shutdown();
            return true;
        }

        async Task<bool> DoSleep()
        {
            actions.LoadPostActions();

            await Execute.OnUIThreadAsync(() => Instances.MainWindowManager?.Show());
            if (await TimerCanceledAsync(
                    LocalizationHelper.GetString("TaskQueue.PostAction.Sleep"),
                    LocalizationHelper.GetString("TaskQueue.PostAction.Sleep.Prompt"),
                    LocalizationHelper.GetString("Common.Cancel"),
                    60,
                    preventSleep: true))
            {
                return true;
            }

            if (await ShouldSkipForComputerUsageAsync())
            {
                return false;
            }

            _logger.Information("Sleep not canceled, proceeding to sleep.");
            PowerManagement.Sleep();
            return true;
        }
    }

    #endregion

    /// <summary>
    /// Initializes a new instance of the <see cref="TaskQueueViewModel"/> class.
    /// </summary>
    public TaskQueueViewModel()
    {
        _runningState = RunningState.Instance;
        _runningState.StateChanged += (_, e) => {
            // 回到空闲的变化沿时清零主任务进度分母并隐藏任务栏进度
            // （空闲期内其他状态字段的广播不重复触发）
            if (!e.OldState.Idle && e.NewState.Idle)
            {
                _mainTasksTotalCount = 0;
                RefreshMainTasksProgress();
                _ = GameAudioMuteManager.RestoreWhenCoreIdleAsync(Instances.AsstProxy.AsstRunning);
            }

            if (!e.NewState.Idle)
            {
                Instances.Data.ClearCache();
            }

            // 每轮运行开始（离开空闲）时递增轮次代次并重置结束脚本与完成后动作发射权；停止中不重置，避免把已合法发射的标志清零导致二次发射
            if (e.OldState.Idle && !e.NewState.Idle)
            {
                Interlocked.Increment(ref _runGeneration);
                Interlocked.Exchange(ref _stopScriptLaunched, 0);
                Interlocked.Exchange(ref _postActionsLaunched, 0);
                _skipPostActions = false;
            }

            if (e.NewState.Idle && _runDurationLimitOnce)
            {
                _runDurationLimitOnce = false;
                SettingsViewModel.GameSettings.EnableRunDurationLimit ??= false;
            }
        };

        if (Instances.VersionUpdateDialogViewModel.IsDebugVersion() || File.Exists("DEBUG") || File.Exists("DEBUG.txt"))
        {
            // Debug 版专属的 ｢自动重载资源｣ 勾选项不进 README 演示截图
            CanShowAutoReload = !Bootstrapper.IsDemoMode;
            ShowDebugTask = true;
        }

        UpdateTaskTypeBadges();
    }

    protected override void OnInitialActivate()
    {
        base.OnInitialActivate();

        DisplayName = LocalizationHelper.GetString("TaskQueue.Farming");
        LogItemViewModels = [];
        InitializeItems();
        InitTimer();

        _ = UpdateDatePromptAndStagesWeb();

        LocalizationHelper.LanguageChanged += () => {
            DisplayName = LocalizationHelper.GetString("TaskQueue.Farming");
            RefreshTaskTypeListLocalization();

            // 刷新反选按钮的两个本地化文本
            RefreshInverseModeText();

            // 延迟到所有 LanguageChanged 回调执行完毕后再更新关卡列表
            // 确保 StageManager.RefreshLocalization 已更新 StageInfo 的 Display/Tip
            Application.Current.Dispatcher.InvokeAsync(
                () => UpdateDatePromptAndStagesLocally(),
                System.Windows.Threading.DispatcherPriority.Loaded);
        };
    }

    /// <inheritdoc/>
    protected override void OnClose()
    {
        base.OnClose();
    }

    /*
    public void ShowButton()
    {
       Visible = Visibility.Visible;
       Hibernate = true;
    }

    private Visibility _visible = Visibility.Collapsed;

    public Visibility Visible
    {
       get => _visible;
       set => SetAndNotify(ref _visible, value);
    }
    */

    public bool Running { get; set; }

    public bool Closing { get; set; }

    private readonly System.Timers.Timer _timer = new();

    public bool ConfirmExit()
    {
        if (Closing)
        {
            return false;
        }

        Closing = true;
        if (Application.Current.IsShuttingDown())
        {
            // allow close if application is shutting down
            return true;
        }

        if (SettingsViewModel.VersionUpdateSettings.IsCheckingForUpdates)
        {
            var result = MessageBoxHelper.Show(
                LocalizationHelper.GetString("TaskQueue.UpdateConfirmExit.Text"),
                LocalizationHelper.GetString("TaskQueue.UpdateConfirmExit.Title"),
                MessageBoxButton.YesNo,
                MessageBoxImage.Question);
            Closing = false;
            return result == MessageBoxResult.Yes;
        }

        if (!Running)
        {
            // no need to confirm if no running task
            return true;
        }

        var confirmResult = MessageBoxHelper.Show(
            LocalizationHelper.GetString("TaskQueue.ConfirmExit.Text"),
            LocalizationHelper.GetString("TaskQueue.ConfirmExit.Title"),
            MessageBoxButton.YesNo,
            MessageBoxImage.Question);
        Closing = false;
        return confirmResult == MessageBoxResult.Yes;
    }

    public override Task<bool> CanCloseAsync()
    {
        return Task.FromResult(this.ConfirmExit());
    }

    private void InitTimer()
    {
        if (Bootstrapper.IsDemoMode)
        {
            // README 截图演示模式：定时器链含更新检查与定时自动任务，全部停用
            return;
        }

        _timer.Interval = 30 * 1000;
        _timer.Elapsed += Timer1_Elapsed;
        _timer.Start();
    }

    private DateTime _lastTimerElapsed = DateTime.MinValue;

    private async void Timer1_Elapsed(object? sender, EventArgs e)
    {
        try
        {
            // 提前记录时间，避免等待超过定时时间
            DateTime currentTime = DateTime.Now;
            currentTime = new(currentTime.Year, currentTime.Month, currentTime.Day, currentTime.Hour, currentTime.Minute, 0);

            if (currentTime <= _lastTimerElapsed)
            {
                return;
            }

            _lastTimerElapsed = currentTime;

            if ((currentTime.Hour == 3 || currentTime.Hour == 13 || currentTime.Hour == 23) && currentTime.Minute == 25 && !_runningState.GetIdle())
            {
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.Time325);
            }

            VersionUpdateSettingsUserControlModel.Instance.RefreshUpdateCredentials();
            HandleDatePromptUpdate();
            HandleCheckForUpdates();

            InfrastTask.RefreshInfrastTimeRotationDisplay();

            await HandleTimerLogic(currentTime);

            await HandleRunDurationLimit();
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Timer1_Elapsed failed");
        }
    }

    private async Task HandleRunDurationLimit()
    {
        if (!_runningState.TryConsumeRunDeadline(out var limitMinutes, out var executePostActions))
        {
            return;
        }

        await StopByRunDurationLimitAsync(limitMinutes, executePostActions);
    }

    private async Task StopByRunDurationLimitAsync(int limitMinutes, bool executePostActions)
    {
        try
        {
            if (_runningState.GetStopping() || _runningState.GetIdle())
            {
                return;
            }

            // 用于识别等待期间本轮是否已结束，并由定时执行开始了新一轮
            var startTaskTime = Instances.AsstProxy.StartTaskTime;
            var postActionToken = CapturePostActionToken();

            _logger.Information("Run duration limit reached: {LimitMinutes} min, stopping", limitMinutes);
            var message = LocalizationHelper.GetStringFormat("TaskQueue.RunDurationLimit.Reached", limitMinutes);
            AddLog(message, UiLogColor.Warning);
            ToastNotification.ShowDirect(message);

            var waited = false;
            if (RoguelikeTask.RoguelikeDelayAbortUntilCombatComplete && RoguelikeInCombatAndShowWait)
            {
                Waiting = true;
                waited = true;
                AddLog(LocalizationHelper.GetString("TaskQueue.Waiting"));
                await WaitUntilRoguelikeCombatComplete();
            }

            // 等待期间本轮已自然结束或定时执行已开始新一轮时不再停止，交由原流程处理完成后动作；
            // 这两种情况不会经过 SetStopped，需自行恢复等待状态
            if (Instances.AsstProxy.StartTaskTime != startTaskTime || !Instances.AsstProxy.AsstRunning())
            {
                if (waited)
                {
                    Waiting = false;
                }

                _logger.Information("Run already ended or a new run started, skip stopping by run duration limit");
                return;
            }

            // 已在停止中时交由原流程处理，避免重复执行完成后动作
            if (_runningState.GetStopping())
            {
                return;
            }

            // 到点视为一次手动停止（设置开且肉鸽战斗中时前面已等待过战斗结束），结束脚本按当前任务链的开关闭合
            var stopped = await StopManuallyAsync();

            if (!stopped || !executePostActions)
            {
                return;
            }

            await RunPostActionsAfterManualStopAsync(postActionToken);
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Failed to stop by run duration limit");
        }
    }

    // 本轮时长上限来自右键半选（仅生效一次），本轮结束后恢复为未勾选
    private bool _runDurationLimitOnce;

    /// <summary>
    /// 按当前设置设置运行时长截止时间，各启动路径在 <c>AsstStart</c> 成功后调用。
    /// </summary>
    public void SetRunDeadlineFromSettings()
    {
        var runtimeSettings = ConfigFactory.CurrentConfig.Gui.RuntimeSettings;
        if (runtimeSettings.EnableRunDurationLimit != false)
        {
            _runningState.SetRunDeadline(runtimeSettings.RunDurationLimitMinutes, runtimeSettings.RunDurationLimitExecutePostActions);
            _runDurationLimitOnce = runtimeSettings.EnableRunDurationLimit == null;
        }
    }

    private static int CalculateRandomDelay()
    {
        Random random = new Random();
        int delayTime = random.Next(0, 60 * 60 * 1000);
        return delayTime;
    }

    private bool _isUpdatingDatePrompt;

    private void HandleDatePromptUpdate()
    {
        if (!NeedToUpdateDatePrompt() || _isUpdatingDatePrompt)
        {
            return;
        }

        _isUpdatingDatePrompt = true;
        UpdateDatePromptAndStagesLocally(true);
        Execute.OnUIThread(() => NotifyOfPropertyChange(nameof(ShowDeepSleepIcon)));

        var delayTime = CalculateRandomDelay();
        _ = Task.Run(async () => {
            await Task.Delay(delayTime);
            await _runningState.UntilIdleAsync();
            await UpdateDatePromptAndStagesWeb();
            _isUpdatingDatePrompt = false;
        });
    }

    private bool _isCheckingForUpdates;

    private void HandleCheckForUpdates()
    {
        if (Bootstrapper.IsCoreInitSkipped)
        {
            // UI 预览模式：跳过版本与资源更新检查，避免联网弹窗与 Core 资源重载
            return;
        }

        if (!SettingsViewModel.VersionUpdateSettings.UpdateAutoCheck)
        {
            return;
        }

        if (!NeedToCheckForUpdates() || _isCheckingForUpdates)
        {
            return;
        }

        _isCheckingForUpdates = true;
        var delayTime = CalculateRandomDelay();
        _ = Task.Run(async () => {
            _logger.Information("waiting for update check: {DelayTime}", delayTime);
            await Task.Delay(delayTime);
            await Instances.VersionUpdateDialogViewModel.VersionUpdateAndAskToRestartAsync();
            await ResourceUpdater.ResourceUpdateAndReloadAsync();

            _isCheckingForUpdates = false;
        });
    }

    private static (bool _timeToStart, bool _timeToChangeConfig, int _configIndex) CheckTimers(DateTime currentTime)
    {
        bool timeToStart = false;
        bool timeToChangeConfig = false;
        int configIndex = 0;

        for (int i = 0; i < 8; ++i)
        {
            var timer = SettingsViewModel.TimerSettings.TimerList[i];
            if (timer.IsEnabled == false)
            {
                continue;
            }

            DateTime startTime = new DateTime(currentTime.Year,
                currentTime.Month,
                currentTime.Day,
                timer.Hour,
                timer.Minute,
                0);
            DateTime restartDateTime = startTime.AddMinutes(-2);

            // 确保0点的定时会在当日的23:58重启
            if (restartDateTime.Day != startTime.Day)
            {
                restartDateTime = restartDateTime.AddDays(1);
            }

            if (currentTime == restartDateTime && SettingsViewModel.TimerSettings.CustomConfig &&
                Instances.SettingsViewModel.CurrentConfiguration != timer.Config)
            {
                timeToChangeConfig = true;
                configIndex = i;
                break;
            }

            if (currentTime == startTime)
            {
                timeToStart = true;
                configIndex = i;
                break;
            }
        }

        return (timeToStart, timeToChangeConfig, configIndex);
    }

    private static void HandleScheduledStartNotifications(DateTime currentTime)
    {
        var settings = SettingsViewModel.TimerSettings;
        var notifyDesktop = settings.NotifyBeforeScheduledStart;
        var delivery = SettingsViewModel.ExternalNotificationSettings.DeliverySettings;
        var notifyExternal = delivery.Enable && delivery.SendBeforeScheduledStart;
        if (!notifyDesktop && !notifyExternal)
        {
            return;
        }

        // 比较提前后的时刻，兼容跨午夜的定时任务。
        var startTime = currentTime.AddMinutes(settings.ScheduledStartNotificationMinutes);
        for (int i = 0; i < settings.TimerList.Count; ++i)
        {
            var timer = settings.TimerList[i];
            if (timer.IsEnabled == false || timer.Hour != startTime.Hour || timer.Minute != startTime.Minute)
            {
                continue;
            }

            var title = LocalizationHelper.GetString("TaskQueue.Schedule.Notification.Title");
            var content = string.Format(
                LocalizationHelper.GetString("TaskQueue.Schedule.Notification.Content"),
                i + 1,
                startTime.ToString("HH:mm"),
                settings.ScheduledStartNotificationMinutes);

            _logger.Information("Scheduled start notification: Timer Index: {TimerIndex}, Start Time: {StartTime}", i, startTime);
            if (notifyDesktop)
            {
                using var toast = new ToastNotification(title);
                toast.AppendContentText(content).Show();
            }

            if (notifyExternal)
            {
                Instances.NotificationService.NotifyScheduledStart(title, content);
            }
        }
    }

    private async Task HandleTimerLogic(DateTime currentTime)
    {
        if (!_runningState.CanInterrupt() && !SettingsViewModel.TimerSettings.ForceScheduledStart)
        {
            return;
        }

        await Execute.OnUIThreadAsync(() => HandleScheduledStartNotifications(currentTime));

        var (timeToStart, timeToChangeConfig, timerIndex) = CheckTimers(currentTime);

        if (timeToChangeConfig)
        {
            _logger.Information("Scheduled configuration change: Timer Index: {TimerIndex}", timerIndex);
            HandleConfigChange(timerIndex);
            return;
        }

        if (timeToStart)
        {
            _logger.Information("Scheduled start: Timer Index: {TimerIndex}", timerIndex);
            await HandleScheduledStart(timerIndex);

            SettingsViewModel.TimerSettings.TimerList[timerIndex].IsEnabled ??= false;
        }
    }

    private void HandleConfigChange(int timerIndex)
    {
        if (_runningState.GetIdle() || SettingsViewModel.TimerSettings.ForceScheduledStart)
        {
            Instances.SettingsViewModel.CurrentConfiguration = SettingsViewModel.TimerSettings.TimerList[timerIndex].Config;
        }
    }

    private async Task HandleScheduledStart(int configIndex)
    {
        if (!IsScheduledTimerEnabled(configIndex))
        {
            LogScheduledTimerDisabled(configIndex);
            return;
        }

        // 使用中或检测失败时整轮跳过：不切配置、不显示主窗、不倒计时、不停止当前任务、不启动本轮任务
        if (await ShouldSkipScheduledStartAsync(configIndex))
        {
            return;
        }

        // 使用探测期间用户可能关闭该定时，真正执行前再确认一次
        if (!IsScheduledTimerEnabled(configIndex))
        {
            LogScheduledTimerDisabled(configIndex);
            return;
        }

        if (SettingsViewModel.TimerSettings.ForceScheduledStart)
        {
            if (SettingsViewModel.TimerSettings.CustomConfig &&
                Instances.SettingsViewModel.CurrentConfiguration != SettingsViewModel.TimerSettings.TimerList[configIndex].Config)
            {
                _logger.Warning(
                    "Scheduled start skipped: Custom configuration is enabled, but the current configuration does not match the scheduled timer configuration (Timer Index: {ConfigIndex}). Current Configuration: {CurrentConfiguration}, Scheduled Configuration: {TimerConfig}",
                    configIndex,
                    Instances.SettingsViewModel.CurrentConfiguration,
                    SettingsViewModel.TimerSettings.TimerList[configIndex].Config);
                return;
            }

            if (SettingsViewModel.TimerSettings.ShowWindowBeforeForceScheduledStart)
            {
                await Execute.OnUIThreadAsync(() => Instances.MainWindowManager?.Show());
            }

            if (await TimerCanceledAsync(
                    LocalizationHelper.GetString("TaskQueue.Schedule.ForceScheduledStart"),
                    LocalizationHelper.GetString("TaskQueue.Schedule.ForceScheduledStart.Tip"),
                    LocalizationHelper.GetString("Common.Cancel")))
            {
                return;
            }

            // 倒计时期间用户可能开始使用电脑，真正停止当前任务或启动前再确认一次
            if (await ShouldSkipScheduledStartAsync(configIndex))
            {
                return;
            }

            if (!IsScheduledTimerEnabled(configIndex))
            {
                LogScheduledTimerDisabled(configIndex);
                return;
            }

            if (!_runningState.GetIdle())
            {
                _logger.Information("Not idle, Stop and CloseDown");
                await Stop();
                SetStopped();

                // Stop() 最多等待 60 秒；等待结束后、关闭游戏或启动新一轮前再确认一次
                if (await ShouldSkipScheduledStartAsync(configIndex))
                {
                    return;
                }

                if (!IsScheduledTimerEnabled(configIndex))
                {
                    LogScheduledTimerDisabled(configIndex);
                    return;
                }
            }

            var mode = SettingsViewModel.GameSettings.ClientType;
            if (!Instances.AsstProxy.AsstAppendCloseDown(mode))
            {
                AddLog(LocalizationHelper.GetString("TaskQueue.PostAction.CloseArknightsFailed"), UiLogColor.Error);
            }

            ResetAllTemporaryVariable();
        }

        await LinkStart();

        AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.ScheduleMasterGroup);
    }

    private static bool IsScheduledTimerEnabled(int configIndex)
    {
        var timerList = SettingsViewModel.TimerSettings.TimerList;
        return configIndex >= 0 && configIndex < timerList.Count && timerList[configIndex].IsEnabled != false;
    }

    private static void LogScheduledTimerDisabled(int configIndex)
    {
        _logger.Information("Scheduled start skipped: timer is no longer enabled (Timer Index: {ConfigIndex})", configIndex);
    }

    private async Task<bool> ShouldSkipScheduledStartAsync(int configIndex)
    {
        ComputerUsageDecision usage = await ComputerUsageDetector.Instance.CheckAsync(
            SettingsViewModel.TimerSettings.CheckComputerUsageBeforeScheduledStart,
            SettingsViewModel.TimerSettings.IdleThresholdMinutes);
        if (!usage.ShouldIntercept)
        {
            return false;
        }

        _logger.Warning(
            "Scheduled start skipped: computer usage check intercepted (Timer Index: {ConfigIndex}, {Reason})",
            configIndex,
            usage.DiagnosticReason);
        AddLog(
            usage.IsDetectionFailure
                ? LocalizationHelper.GetStringFormat("TaskQueue.Schedule.UsageDetectionFailed", usage.FailureDetail ?? "unknown error")
                : LocalizationHelper.GetStringFormat("TaskQueue.Schedule.SkippedComputerInUse", FormatComputerUsageReason(usage)),
            UiLogColor.Warning);
        return true;
    }

    private static string FormatComputerUsageReason(ComputerUsageDecision decision)
    {
        return decision.Reason switch
        {
            ComputerUsageReason.RecentInput => LocalizationHelper.GetStringFormat(
                "TaskQueue.Schedule.ComputerUsage.Reason.RecentInput",
                decision.IdleSeconds,
                decision.ThresholdMinutes),
            ComputerUsageReason.FullscreenApplication => LocalizationHelper.GetStringFormat(
                "TaskQueue.Schedule.ComputerUsage.Reason.FullscreenApplication",
                decision.FullscreenApplication?.DisplayName ?? string.Empty),
            _ => decision.DiagnosticReason,
        };
    }

    /// <summary>
    /// 启动后自动运行前的倒计时确认。超时返回 <see langword="false"/>（继续自动开），
    /// 用户点取消返回 <see langword="true"/>（本次不自动开）。
    /// 不强制显示主窗口（与关机倒计时不同）。
    /// </summary>
    /// <param name="content">主文案</param>
    /// <param name="tipContent">提示文案</param>
    /// <param name="seconds">倒计时秒数</param>
    /// <returns>是否被用户取消</returns>
    public Task<bool> ConfirmStartupAutoRunAsync(string content, string tipContent, int seconds = 10)
    {
        return TimerCanceledAsync(
            content,
            tipContent,
            LocalizationHelper.GetString("Common.Cancel"),
            seconds);
    }

    private static async Task<bool> TimerCanceledAsync(
        string content = "",
        string tipContent = "",
        string buttonContent = "",
        int seconds = 10,
        bool preventSleep = false)
    {
        if (Application.Current.Dispatcher.CheckAccess())
        {
            return await ShowDialogAsync();
        }

        return await await Application.Current.Dispatcher.InvokeAsync(ShowDialogAsync);

        async Task<bool> ShowDialogAsync()
        {
            var canceled = false;
            var delay = TimeSpan.FromSeconds(seconds);

            // 完成后动作进入倒计时前已回到空闲态，须防止无人值守唤醒再次睡眠并冻结倒计时。
            // 独立 Power Request 只释放本倒计时的保护，不会清除其间启动任务所持有的休眠阻止状态。
            using var keepAwakeRequest = preventSleep
                ? SleepManagement.CreateKeepAwakeRequest("MAA post-action countdown")
                : null;

            RunningState.Instance.LockInterrupt();
            try
            {
                var dialogUserControl = new Views.Dialogs.TextWithTimerDialogView(
                    content,
                    tipContent,
                    buttonContent,
                    delay.TotalMilliseconds);
                var dialog = HandyControl.Controls.Dialog.Show(dialogUserControl, nameof(Views.UI.RootView));
                var tcs = new TaskCompletionSource<bool>();
                dialogUserControl.Click += (_, _) => {
                    canceled = true;
                    dialog.Close();
                    tcs.TrySetResult(true);
                };
                _logger.Information("Timer wait time: {Seconds}", seconds);
                await Task.WhenAny(Task.Delay(delay), tcs.Task);
                dialog.Close();
                _logger.Information("Timer canceled: {Canceled}", canceled);
                return canceled;
            }
            finally
            {
                RunningState.Instance.UnlockInterrupt();
            }
        }
    }

    /// <summary>
    /// Initializes items.
    /// </summary>
    private void InitializeItems()
    {
        if (ConfigFactory.CurrentConfig.TaskQueue.Count == 0)
        {
            ConfigFactory.CurrentConfig.TaskQueue.Add(new StartUpTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new FightTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new InfrastTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new RecruitTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new MallTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new AwardTask());

            // ConfigFactory.CurrentConfig.TaskQueue.Add(new OperProgressTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new RoguelikeTask());
            ConfigFactory.CurrentConfig.TaskQueue.Add(new UserDataUpdateTask());
        }

        // 临时补足到8个，支持添加删除后移除此代码
        if (ConfigFactory.Root.Timers.List.Count < 8)
        {
            for (int i = ConfigFactory.Root.Timers.List.Count; i < 8; i++)
            {
                ConfigFactory.Root.Timers.List.Add(new(i, string.Empty));
            }
        }
        List<TaskItemViewModel> taskqueue = [];
        for (int i = 0; i < ConfigFactory.CurrentConfig.TaskQueue.Count; i++)
        {
            var task = ConfigFactory.CurrentConfig.TaskQueue.ElementAt(i);
            if (task is not null)
            {
                taskqueue.Add(new TaskItemViewModel(task.IsEnable) { Index = i });
            }
        }

        TaskItemViewModels = [.. taskqueue];
        TaskItemViewModels.CollectionChanged += TaskItemSelectionChanged;
        var taskItem = TaskItemViewModels.ElementAtOrDefault(ConfigFactory.CurrentConfig.TaskSelectedIndex);
        taskItem ??= TaskItemViewModels.FirstOrDefault(i => ConfigFactory.CurrentConfig.TaskQueue[i.Index] is FightTask);
        taskItem ??= TaskItemViewModels.FirstOrDefault();
        if (taskItem is { })
        {
            taskItem.EnableSetting = true;
        }

        NeedToUpdateDatePrompt();
        UpdateDatePromptAndStagesLocally();

        if (DateTime.UtcNow.ToYjDate().IsAprilFoolsDay())
        {
            AddLog(LocalizationHelper.GetString("EasterEgg.BuyWineOnAprilFoolsDay"), UiLogColor.Info);
        }
    }

    /// <summary>
    /// README 截图演示模式专用（仅供 <see cref="MaaWpfGui.Main.DemoShot.DemoShotService"/> 调用）：
    /// 把配置任务集合整体替换为给定固定序列，并以理智作战（FightTask）行为选中行重建任务条目列表。
    /// 集合替换、条目重建与选中恢复都在调用线程同步一次成型，不经 <see cref="TaskItemSelectionChanged"/>
    /// 的 Dispatcher 排队回写，与截图时序无竞争；非演示路径不调用本方法。
    /// </summary>
    /// <param name="orderedTasks">演示数据工厂新建的目标序列，调用方已写好每条 <see cref="BaseTask.IsEnable"/>。</param>
    public void ApplyDemoTaskSequence(IReadOnlyList<BaseTask> orderedTasks)
    {
        var configQueue = ConfigFactory.CurrentConfig.TaskQueue;

        // 固定序列整体替换配置集合：序列实例均不在旧集合中，无从 Move 重排；Clear/Add 的集合变更
        // 只联动同步防抖保存（演示模式已整体拦截），不产生 Dispatcher 排队回调
        configQueue.Clear();
        foreach (var task in orderedTasks)
        {
            configQueue.Add(task);
        }

        // 选中理智作战行：TaskSelectedIndex 决定 InitializeItems 的 EnableSetting 落点，任务设置面板与
        // 候选关卡注入（InjectDemoStages）都要求 CurrentTask 为 FightTask；序列不含 FightTask 时保持 -1，
        // 由 InitializeItems 走既有回退
        ConfigFactory.CurrentConfig.TaskSelectedIndex = -1;
        for (int i = 0; i < orderedTasks.Count; i++)
        {
            if (orderedTasks[i] is FightTask)
            {
                ConfigFactory.CurrentConfig.TaskSelectedIndex = i;
                break;
            }
        }

        // 旧条目随重建废弃，按条目集合 Remove 分支同样的方式释放事件订阅
        foreach (var item in TaskItemViewModels)
        {
            (item as IDisposable)?.Dispose();
        }

        InitializeItems();

        // InitializeItems 以新集合实例整体替换 TaskItemViewModels 且该属性 setter 不发通知，
        // 显式发通知让 ItemsSource 绑定重读到新列表
        NotifyOfPropertyChange(nameof(TaskItemViewModels));
    }

    public DayOfWeek CurDayOfWeek { get; private set; }

    public bool ShowDeepSleepIcon => DateTime.UtcNow.ToYjDate().IsAprilFoolsDay();

    /// <summary>
    /// Determine whether the specified stage is open
    /// </summary>
    /// <param name="name">stage name</param>
    /// <returns>Whether the specified stage is open</returns>
    public bool IsStageOpen(string name) => Instances.StageManager.IsStageOpen(name, CurDayOfWeek);

    /// <summary>
    /// Returns the valid stage if it is open, otherwise returns an empty string.
    /// </summary>
    /// <param name="stage">The stage to check.</param>
    /// <returns>The valid stage or an empty string.</returns>
    public string GetValidStage(string stage) => IsStageOpen(stage) ? stage : string.Empty;

    /// <summary>
    /// Returns whether the task is enabled
    /// </summary>
    /// <param name="baseTask">The TaskQueue task</param>
    /// <returns>whether the task is enabled</returns>
    public static bool IsTaskEnable(BaseTask baseTask) => baseTask.IsEnable is true || (baseTask.IsEnable is null && !GuiSettingsUserControlModel.Instance.MainTasksInvertNullFunction);

    /// <summary>
    /// 更新日期提示和关卡列表
    /// </summary>
    /// <param name="waitStageListUpdated">是否等待关卡列表更新完成</param>
    public void UpdateDatePromptAndStagesLocally(bool waitStageListUpdated = false)
    {
        UpdateDatePrompt();
        var task = FightTask.UpdateStageList();
        var task2 = DepotMaintainTask.UpdateStageList();
        if (waitStageListUpdated)
        {
            Task.WaitAll(task, task2);
        }
        ToolboxViewModel.UpdateMiniGameTaskList();
    }

    /// <summary>
    /// 访问 api 获取更新后更新日期提示和关卡列表
    /// </summary>
    /// <returns>可等待</returns>
    public async Task UpdateDatePromptAndStagesWeb()
    {
        if (Bootstrapper.IsDemoMode || Bootstrapper.IsCoreInitSkipped)
        {
            // README 截图演示模式 / UI 预览模式：跳过活动关卡联网更新，仅做本地刷新
            UpdateDatePromptAndStagesLocally();
            return;
        }

        await Instances.StageManager.UpdateStageWeb();
        UpdateDatePromptAndStagesLocally();
    }

    private DateOnly _lastPromptDate;

    private bool NeedToUpdateDatePrompt()
    {
        var now = DateTime.UtcNow.ToYjDateTime();

        CurDayOfWeek = now.DayOfWeek;

        // yj历的 4/16 点
        var today = DateOnly.FromDateTime(now);

        bool isCriticalTime = now is { Minute: 0, Hour: 0 or 12 };
        bool isNewDate = today != _lastPromptDate;

        if (!isCriticalTime && !isNewDate)
        {
            return false;
        }

        _lastPromptDate = today;
        return true;
    }

    private static bool NeedToCheckForUpdates()
    {
        var now = DateTime.UtcNow.ToYjDateTime();

        // yj历的 4/22 点
        return now is { Minute: 0, Hour: 0 or 18 };
    }

    /// <summary>
    /// Updates date prompt.
    /// </summary>
    // FIXME: 被注入对象只能在private函数内使用，只有Model显示之后才会被注入。如果Model还没有触发OnInitialActivate时调用函数会NullPointerException
    // 这个函数被列为public可见，意味着他注入对象前被调用
    public void UpdateDatePrompt()
    {
        Execute.OnUIThread(() => {
            // 复用既有集合以 CollectionChanged 增量更新，避免整表重建导致绑定闪烁
            var inlines = StagesOfTodayInlines ?? [];
            inlines.Clear();
            inlines.Add(new Run(LocalizationHelper.GetString("TaskQueue.Stage.TodaysStage.Tip") + "\n"));

            // Open stages today
            var openStages = Instances.StageManager.GetStageTipsInlines(CurDayOfWeek);
            if (openStages != null)
            {
                foreach (var inline in openStages)
                {
                    inlines.Add(inline);
                }
            }

            StagesOfTodayInlines = inlines;
        });
    }

    private ObservableCollection<Inline>? _stagesOfTodayInlines;

    public ObservableCollection<Inline>? StagesOfTodayInlines
    {
        get => _stagesOfTodayInlines;
        private set => SetAndNotify(ref _stagesOfTodayInlines, value);
    }

    private static Views.Dialogs.DailyReportDialogView? _dailyReportWindow;

    /// <summary>
    /// 打开作战日报窗口（Command 绑定入口）。
    /// </summary>
    public void OpenDailyReport()
    {
        if (_dailyReportWindow is null)
        {
            _dailyReportWindow = new Views.Dialogs.DailyReportDialogView();
            _dailyReportWindow.Loaded += (_, _) => MaaWpfGui.Helper.WindowManager.MoveWindowToRootCenter(_dailyReportWindow);
            _dailyReportWindow.Closed += (_, _) => {
                _dailyReportWindow = null;
            };
        }

        MaaWpfGui.Helper.WindowManager.ShowWindow(_dailyReportWindow);
    }

    public enum LogCardSplitMode
    {
        /// <summary>
        /// 不拆分日志卡片
        /// </summary>
        None = 0,

        /// <summary>
        /// 插入日志前拆分卡片
        /// </summary>
        Before = 1,

        /// <summary>
        /// 插入日志后拆分卡片
        /// </summary>
        After = 2,

        /// <summary>
        /// 插入日志前后都拆分卡片
        /// </summary>
        Both = 3,
    }

    /// <summary>
    /// Adds log.
    /// </summary>
    /// <param name="content">The content.</param>
    /// <param name="color">The font color.</param>
    /// <param name="weight">The font weight.</param>
    /// <param name="toolTip">The toolTip</param>
    /// <param name="updateCardImage">Whether to update the containing card's image/thumbnail.</param>
    /// <param name="fetchLatestImage">Whether to force fetching a fresh screenshot instead of using cache.</param>
    /// <param name="useCardImageAsToolTip">Whether to use the current card's image as toolTip.</param>
    /// <param name="splitMode">Whether to split cards before/after this log.</param>
    /// <param name="notifyActivity">Whether this log should notify activity (and reset idle timer).</param>
    public void AddLog(string? content,
        string color = UiLogColor.Trace,
        string weight = "Regular",
        ToolTip? toolTip = null,
        bool updateCardImage = false,
        bool fetchLatestImage = false,
        bool useCardImageAsToolTip = false,
        LogCardSplitMode splitMode = LogCardSplitMode.None,
        bool notifyActivity = true)
    {
        if (notifyActivity)
        {
            RunningState.Instance.NotifyOutputActivity();
        }

        Instances.NotificationService.PublishLog(NotificationSource.TaskQueue, content,
            () => DisplayLog(content, color, weight, toolTip, updateCardImage, fetchLatestImage, useCardImageAsToolTip, splitMode), color);
    }

    // Presentation only: mirrors and notification callbacks do not publish another event.
    internal void DisplayLog(string? content,
        string color = UiLogColor.Trace,
        string weight = "Regular",
        ToolTip? toolTip = null,
        bool updateCardImage = false,
        bool fetchLatestImage = false,
        bool useCardImageAsToolTip = false,
        LogCardSplitMode splitMode = LogCardSplitMode.None)
    {
        bool isEmpty = string.IsNullOrEmpty(content);
        bool needsBeforeSplit = splitMode == LogCardSplitMode.Before || splitMode == LogCardSplitMode.Both;
        bool needsAfterSplit = splitMode == LogCardSplitMode.After || splitMode == LogCardSplitMode.Both;

        // 记录日志
        if (!isEmpty)
        {
            switch (color)
            {
                case UiLogColor.Error:
                    _logger.Error("{Content}", content);
                    break;
                case UiLogColor.Warning:
                    _logger.Warning("{Content}", content);
                    break;
                default:
                    _logger.Information("{Content}", content);
                    break;
            }
        }

        Execute.OnUIThread(() => {
            if (needsBeforeSplit)
            {
                CreateNewCard();
            }

            // 确保至少有一个卡片（如果没有内容且不需要切割，也需要确保有卡片才能更新图片）
            if (LogCardViewModels.Count <= 0 && (!isEmpty || updateCardImage))
            {
                CreateNewCard();
            }

            if (LogCardViewModels.Count > 0)
            {
                if (!isEmpty)
                {
                    TryMergeIntoLastCard(content!, color, weight, toolTip);
                }

                if (updateCardImage)
                {
                    _ = AttachThumbnailToCardAsync(LogCardViewModels[^1], fetchLatestImage, setToolTipOnLastLogItem: useCardImageAsToolTip);
                }
            }

            if (needsAfterSplit)
            {
                CreateNewCard();
            }
        });
    }

    private void CreateNewCard()
    {
        if (LogCardViewModels.Count > 0 && LogCardViewModels[^1].Items.Count <= 0 && !LogCardViewModels[^1].IsDivider)
        {
            return;
        }

        var card = new LogCardItemViewModel();
        LogCardViewModels.Add(card);
    }

    /// <summary>
    /// Inserts a section divider into the log: an <c>hc:Divider</c> card (card log style)
    /// plus a text line (plain-text log style). By default the plain-text line is
    /// decorated as "-----{header}-----"; set <paramref name="decoratePlainText"/> to
    /// <see langword="false"/> to show <paramref name="header"/> verbatim instead.
    /// Pass <see langword="null"/> for <paramref name="header"/> to insert a plain divider line.
    /// </summary>
    /// <param name="header">Optional divider title text.</param>
    /// <param name="decoratePlainText">Whether to wrap the header as "-----{header}-----"
    /// in plain-text log style. When <see langword="false"/>, <paramref name="header"/>
    /// is shown verbatim. Defaults to <see langword="true"/>.</param>
    public void AddLogSection(string? header = null, bool decoratePlainText = true)
    {
        RunningState.Instance.NotifyOutputActivity();
        _logger.Information("{Header}", header);
        var plainText = header is null ? "-----" : decoratePlainText ? $"-----{header}-----" : header;
        Instances.NotificationService.PublishLog(NotificationSource.TaskQueue, plainText, () => {
            LogItemViewModels.Add(new LogItemViewModel(plainText));

            // Card log style: render a real hc:Divider as its own card.
            var divider = new LogCardItemViewModel { IsDivider = true, Header = header };
            LogCardViewModels.Add(divider);
            CreateNewCard();
        });
    }

    /// <summary>
    /// Clears log.
    /// </summary>
    public void ClearLog()
    {
        Execute.OnUIThread(() => {
            Instances.NotificationService.Clear(NotificationSource.TaskQueue);
            LogItemViewModels.Clear();
            LogCardViewModels.Clear();
            DownloadLogItemViewModel = new(string.Empty);
            _logger.Information("Main windows log clear.");
            _logger.Information("{Empty}", string.Empty);
        });
    }

    /// <summary>
    /// Update the dedicated download log area. Thread-safe and will run on UI thread.
    /// Mirrors previous logic which updated the first download log entry.
    /// </summary>
    /// <param name="fullText">The full text to show in download area.</param>
    /// <param name="toolTip">Optional tooltip.</param>
    public void UpdateDownloadLog(string fullText, string? toolTip = null)
    {
        Execute.OnUIThread(() => {
            // Keep download area limited to a single entry.
            if (string.IsNullOrEmpty(fullText))
            {
                DownloadLogItemViewModel = new(string.Empty);
                return;
            }

            var log = new LogItemViewModel(fullText, UiLogColor.Download, toolTip: toolTip?.CreateTooltip());
            DownloadLogItemViewModel = log;
        });
    }

    /// <summary>
    /// Selects all.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void SelectedAll()
    {
        foreach (var item in TaskItemViewModels)
        {
            switch (ConfigFactory.CurrentConfig.TaskQueue[item.Index].TaskType)
            {
                case TaskType.Roguelike:
                case TaskType.Custom:
                    continue;
            }

            item.IsEnable = true;
        }
    }

    /// <summary>
    /// Gets the number of StartUp tasks in the task queue.
    /// 开始唤醒任务至多一个，用于限制添加菜单与复制入口。
    /// </summary>
    public int StartUpTaskCount => ConfigFactory.CurrentConfig.TaskQueue.Count(t => t is StartUpTask);

    public static ReadOnlyCollection<TaskTypeItem> TaskTypeList { get; } = Array.AsReadOnly(
        [
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.StartUp"), typeof(StartUpTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Fight"), typeof(FightTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Infrast"), typeof(InfrastTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Recruit"), typeof(RecruitTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Mall"), typeof(MallTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Award"), typeof(AwardTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.OperProgress"), typeof(OperProgressTask), introducedVersion: "6.19.0-beta.2"),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Roguelike"), typeof(RoguelikeTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.UserDataUpdate"), typeof(UserDataUpdateTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.DepotMaintain"), typeof(DepotMaintainTask)),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.SwitchTheme"), typeof(SwitchThemeTask), introducedVersion: "6.19.0-beta.2"),
            new TaskTypeItem(LocalizationHelper.GetString("TaskQueue.Task.Custom"), typeof(CustomTask), isDebugOnly: true),
        ]);

    private void RefreshTaskTypeListLocalization()
    {
        foreach (var item in TaskTypeList)
        {
            item.Display = item.Value.Name switch {
                nameof(StartUpTask) => LocalizationHelper.GetString("TaskQueue.Task.StartUp"),
                nameof(FightTask) => LocalizationHelper.GetString("TaskQueue.Task.Fight"),
                nameof(InfrastTask) => LocalizationHelper.GetString("TaskQueue.Task.Infrast"),
                nameof(RecruitTask) => LocalizationHelper.GetString("TaskQueue.Task.Recruit"),
                nameof(MallTask) => LocalizationHelper.GetString("TaskQueue.Task.Mall"),
                nameof(AwardTask) => LocalizationHelper.GetString("TaskQueue.Task.Award"),
                nameof(OperProgressTask) => LocalizationHelper.GetString("TaskQueue.Task.OperProgress"),
                nameof(RoguelikeTask) => LocalizationHelper.GetString("TaskQueue.Task.Roguelike"),
                nameof(UserDataUpdateTask) => LocalizationHelper.GetString("TaskQueue.Task.UserDataUpdate"),
                nameof(DepotMaintainTask) => LocalizationHelper.GetString("TaskQueue.Task.DepotMaintain"),
                nameof(SwitchThemeTask) => LocalizationHelper.GetString("TaskQueue.Task.SwitchTheme"),
                nameof(CustomTask) => LocalizationHelper.GetString("TaskQueue.Task.Custom"),
                _ => item.Display,
            };
        }
    }

    private CommandAction? _addTaskQueueTaskCommand;

    /// <summary>
    /// Gets ｢添加任务｣ 菜单命令，包装 <see cref="AddTaskQueueTask"/>。生成式菜单的容器样式里 Setter.Value
    /// 不接受 s:Action（WPF 仅放行 DynamicResource 与 Binding），故以显式 target 构造 Stylet 的 CommandAction（s:Action 的底层实现）经 Binding 绑定。
    /// </summary>
    public CommandAction AddTaskQueueTaskCommand => _addTaskQueueTaskCommand ??= new CommandAction(
        this,
        nameof(AddTaskQueueTask),
        ActionUnavailableBehaviour.Throw,
        ActionUnavailableBehaviour.Throw);

    private bool _isAddTaskMenuOpen;

    /// <summary>
    /// Gets or sets ｢添加任务｣ 下拉弹层的开合状态，双向绑定 MenuButton.IsPopupOpen。
    /// 从 true 变为 false（弹层关闭）即视为浏览过菜单：记下当前版本为基准并刷新红点。
    /// </summary>
    public bool IsAddTaskMenuOpen
    {
        get => _isAddTaskMenuOpen;
        set {
            if (!SetAndNotify(ref _isAddTaskMenuOpen, value) || value)
            {
                return;
            }

            var seen = GetTaskMenuSeenVersionToRecord();
            if (seen is not null)
            {
                ConfigFactory.Root.Gui.AddTaskMenuSeenVersion = seen;
            }

            UpdateTaskTypeBadges();
        }
    }

    /// <summary>
    /// Gets 浏览菜单后应记录的基准版本；没有任何登记引入版本时返回 null（无可亮的红点，跳过写入）。
    /// 正常取当前软件版本；版本号不可解析（本地 dev 的 DEBUG_VERSION）时改取已登记引入版本的最大值，
    /// 代表 ｢已看过当前全部已登记任务｣ ——dev 下红点正常消失、将来登记新任务时会再亮，同时避免把
    /// 不可解析的哨兵写进配置，让共享同一配置的正式版按 ｢基准解析失败恒不亮｣ 静默失效。
    /// </summary>
    /// <returns>要写入 Root.Gui.AddTaskMenuSeenVersion 的版本号，或 null 表示跳过写入。</returns>
    private static string? GetTaskMenuSeenVersionToRecord()
    {
        var uiVersion = VersionUpdateSettingsUserControlModel.UiVersion;
        if (SemVersion.TryParse(uiVersion, SemVersionStyles.Any, out _))
        {
            return uiVersion;
        }

        // SemVersion 不实现 IComparable（版本优先级与全序不同，库方有意为之），LINQ Max()
        // 的运行时检查会抛 ArgumentException 且被绑定引擎吞掉，必须用 ComparePrecedenceTo 聚合
        var versions = TaskTypeList
            .Select(item => item.IntroducedVersion)
            .Where(version => version is not null)
            .Select(version => SemVersion.Parse(version!, SemVersionStyles.Any))
            .ToList();
        return versions.Count > 0
            ? versions.Aggregate((max, v) => v.ComparePrecedenceTo(max) > 0 ? v : max).ToString()
            : null;
    }

    private bool _hasNewTaskType;

    /// <summary>
    /// Gets ｢添加任务｣ 按钮是否显示新任务红点：任一任务条目相对上次浏览菜单的版本为新。
    /// </summary>
    public bool HasNewTaskType
    {
        get => _hasNewTaskType;
        set => SetAndNotify(ref _hasNewTaskType, value);
    }

    /// <summary>
    /// 按基准版本（Root.Gui.AddTaskMenuSeenVersion）重算各任务条目的 <see cref="TaskTypeItem.IsNew"/>
    /// 与 <see cref="HasNewTaskType"/>。基准为空（从未记录）时按当前运行版本正常比较并特判
    /// v6.19，见 <see cref="IsNewerThanBaseline"/>。
    /// </summary>
    private void UpdateTaskTypeBadges()
    {
        var seen = ConfigFactory.Root.Gui.AddTaskMenuSeenVersion;
        foreach (var item in TaskTypeList)
        {
            item.IsNew = item.IntroducedVersion is { } introduced && IsNewerThanBaseline(introduced, seen);
        }

        HasNewTaskType = TaskTypeList.Any(item => item.IsNew);
    }

    // 引入版本相对基准是否算 ｢新｣ ：
    // - 有基准：引入版本晚于基准即新（语义化版本的优先级比较，忽略 build 元数据）
    // - 空基准（首次启动，从未浏览过菜单）：按当前运行版本正常比较（视为已浏览过当前版本）；
    //   特判 v6.19——红点功能于 6.19.0-beta.2 上线，期间首启的用户属 6.19 系列，本系列
    //   登记的任务（6.19.0-beta.2）直接显示；6.20 及以后空基准无此豁免
    // 任一侧版本无法解析（如本地 dev 的 DEBUG_VERSION）时返回 false——宁可漏标不误标；
    // 例外是 dev 的当前版本解析失败时全亮，保持本地可测
    private static bool IsNewerThanBaseline(string introduced, string seen)
    {
        if (!SemVersion.TryParse(introduced, SemVersionStyles.Any, out var v))
        {
            return false;
        }

        if (string.IsNullOrEmpty(seen))
        {
            return !SemVersion.TryParse(VersionUpdateSettingsUserControlModel.UiVersion, SemVersionStyles.Any, out var current)
                || v.ComparePrecedenceTo(current) > 0
                || (current.Major == 6 && current.Minor == 19 && v.Major == 6 && v.Minor == 19);
        }

        return SemVersion.TryParse(seen, SemVersionStyles.Any, out var b) && v.ComparePrecedenceTo(b) > 0;
    }

    public void AddTaskQueueTask(Type taskName)
    {
        // 开始唤醒任务至多一个，菜单项禁用之外的行为兜底
        if (taskName == typeof(StartUpTask) && StartUpTaskCount >= 1)
        {
            return;
        }

        if (Activator.CreateInstance(taskName) is BaseTask task)
        {
            ConfigFactory.CurrentConfig.TaskQueue.Add(task);
            TaskItemViewModels.Add(new TaskItemViewModel());
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.QueueExpansion);
            AchievementTrackerHelper.Instance.TrackManualTaskAddition(
                task.TaskType.ToString(),
                TaskTypeList.Count(item => ShowDebugTask || !item.IsDebugOnly));
        }
        else
        {
            AddLog("could NOT create instance of " + taskName, UiLogColor.Error);
        }
    }

    /// <summary>
    /// 重命名任务
    /// </summary>
    /// <param name="taskItem">任务项</param>
    [UsedImplicitly]
    public void RenameTask(TaskItemViewModel taskItem)
    {
        if (taskItem == null || !_runningState.GetIdle())
        {
            return;
        }

        var taskType = ConfigFactory.CurrentConfig.TaskQueue[taskItem.Index].TaskType;
        var currentName = taskItem.Name.Replace("\r", string.Empty).Replace("\n", string.Empty);
        var dialog = new Views.Dialogs.TextDialogView(
            LocalizationHelper.GetString("TaskQueue.RenameTask") + $" {taskItem.Index + 1}-{LocalizationHelper.GetString(taskType.LocalizationKey())}",
            LocalizationHelper.GetString("TaskQueue.RenameTaskPrompt"),
            currentName) {
            Owner = Application.Current.MainWindow,
        };

        var result = dialog.ShowDialog();

        if (result == true && !string.IsNullOrWhiteSpace(dialog.InputText))
        {
            var newName = dialog.InputText.Trim().Replace("\r", string.Empty).Replace("\n", string.Empty);
            if (taskItem.Index < ConfigFactory.CurrentConfig.TaskQueue.Count)
            {
                ConfigFactory.CurrentConfig.TaskQueue[taskItem.Index].Name = newName;
                taskItem.Name = ConfigFactory.CurrentConfig.TaskQueue[taskItem.Index].NameOrTaskType;
                AddLog(LocalizationHelper.GetStringFormat("TaskQueue.TaskRenamed", newName), UiLogColor.Info);
            }
            else
            {
                AddLog(LocalizationHelper.GetString("TaskQueue.TaskRenameFailed"), UiLogColor.Error);
            }
        }
    }

    /// <summary>
    /// 单次运行任务。
    /// </summary>
    /// <param name="taskItem">任务项</param>
    /// <returns>A <see cref="Task"/>representing the asynchronous operation.</returns>
    [UsedImplicitly]
    public async Task RunTaskOnce(TaskItemViewModel taskItem)
    {
        if (taskItem == null || !_runningState.GetIdle())
        {
            return;
        }

        if (taskItem.Index < 0 || taskItem.Index >= ConfigFactory.CurrentConfig.TaskQueue.Count)
        {
            return;
        }

        var task = ConfigFactory.CurrentConfig.TaskQueue[taskItem.Index];
        var originalIsEnable = task.IsEnable;

        try
        {
            // 单次运行应只受当前右键操作影响，不改变任务的持久启用状态。
            task.IsEnable = true;
            await LinkStartWithTasks([task]);
        }
        finally
        {
            task.IsEnable = originalIsEnable;
        }
    }

    /// <summary>
    /// 从指定任务或其后第一个启用的任务开始运行。
    /// </summary>
    /// <param name="taskItem">任务项</param>
    /// <returns>A <see cref="Task"/>representing the asynchronous operation.</returns>
    [UsedImplicitly]
    public async Task RunTasksFromHere(TaskItemViewModel taskItem)
    {
        if (taskItem == null || !_runningState.GetIdle())
        {
            return;
        }

        var taskQueue = ConfigFactory.CurrentConfig.TaskQueue;
        if (taskItem.Index < 0 || taskItem.Index >= taskQueue.Count)
        {
            return;
        }

        await LinkStartWithTasks(taskQueue.Skip(taskItem.Index).ToArray());
    }

    /// <summary>
    /// 复制任务
    /// </summary>
    /// <param name="taskItem">任务项</param>
    [UsedImplicitly]
    public void CopyTask(TaskItemViewModel taskItem)
    {
        if (taskItem == null || !_runningState.GetIdle())
        {
            return;
        }

        var index = taskItem.Index;
        if (index < 0 || index >= ConfigFactory.CurrentConfig.TaskQueue.Count)
        {
            return;
        }

        var oldTask = ConfigFactory.CurrentConfig.TaskQueue[index];

        // 开始唤醒任务至多一个，入口按钮禁用之外的行为兜底
        if (oldTask is StartUpTask && StartUpTaskCount >= 1)
        {
            return;
        }

        var oldTaskJson = JsonSerializer.Serialize(oldTask);
        if (JsonSerializer.Deserialize(oldTaskJson, oldTask.GetType()) is not BaseTask newTask)
        {
            AddLog(LocalizationHelper.GetString("TaskQueue.TaskCopyFailed"), UiLogColor.Error);
            return;
        }
        newTask.Name = newTask.NameOrTaskType + " (2)";
        newTask.ClearTaskData();
        ConfigFactory.CurrentConfig.TaskQueue.Insert(index + 1, newTask);
        TaskItemViewModels.Insert(index + 1, new TaskItemViewModel(oldTask.IsEnable));
        AddLog(LocalizationHelper.GetStringFormat("TaskQueue.TaskCopied", newTask.NameOrTaskType), UiLogColor.Info);
    }

    /// <summary>
    /// 删除任务
    /// </summary>
    /// <param name="taskItem">任务项</param>
    [UsedImplicitly]
    public void RemoveTask(TaskItemViewModel taskItem)
    {
        if (taskItem == null || !_runningState.GetIdle())
        {
            return;
        }

        var taskType = ConfigFactory.CurrentConfig.TaskQueue[taskItem.Index].TaskType;
        var result = MessageBoxHelper.Show(
            LocalizationHelper.GetStringFormat("TaskQueue.ConfirmDeleteTaskMessage", $"{taskItem.Index + 1}-{LocalizationHelper.GetString(taskType.LocalizationKey())}", taskItem.Name),
            LocalizationHelper.GetString("TaskQueue.ConfirmDeleteTask"),
            MessageBoxButton.YesNo,
            MessageBoxImage.Question);

        if (result == MessageBoxResult.Yes && _runningState.GetIdle())
        {
            var index = taskItem.Index;
            if (index < ConfigFactory.CurrentConfig.TaskQueue.Count)
            {
                TaskItemViewModels.RemoveAt(index);
                AddLog(LocalizationHelper.GetStringFormat("TaskQueue.TaskDeleted", taskItem.Name), UiLogColor.Info);
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.QueueSimplifier);
            }
        }
    }

    /// <summary>
    /// 上移任务一行
    /// </summary>
    /// <param name="taskItem">任务项</param>
    [UsedImplicitly]
    public void MoveTaskUp(TaskItemViewModel taskItem)
    {
        MoveTask(taskItem, -1);
    }

    /// <summary>
    /// 下移任务一行
    /// </summary>
    /// <param name="taskItem">任务项</param>
    [UsedImplicitly]
    public void MoveTaskDown(TaskItemViewModel taskItem)
    {
        MoveTask(taskItem, 1);
    }

    /// <summary>
    /// 移动任务一行，负值上移、正值下移；配置队列同步与 Index 重算由集合变更处理器完成
    /// </summary>
    /// <param name="taskItem">任务项</param>
    /// <param name="offset">移动偏移</param>
    private void MoveTask(TaskItemViewModel taskItem, int offset)
    {
        if (taskItem == null || !_runningState.GetIdle())
        {
            return;
        }

        var index = taskItem.Index;
        var newIndex = index + offset;
        if (index < 0 || index >= TaskItemViewModels.Count || newIndex < 0 || newIndex >= TaskItemViewModels.Count)
        {
            return;
        }

        TaskItemViewModels.Move(index, newIndex);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to use inverse mode.
    /// </summary>
    public bool InverseMode
    {
        get; set {
            SetAndNotify(ref field, value);
            RefreshInverseModeText();
            ConfigFactory.Root.Gui.TaskQueueInverseMode = value;
        }
    } = ConfigFactory.Root.Gui.TaskQueueInverseMode;

    /// <summary>
    /// 刷新反选按钮的两个本地化文本（语言切换时调用）。
    /// </summary>
    private void RefreshInverseModeText()
    {
        InverseShowText = InverseMode ? LocalizationHelper.GetString("TaskQueue.InverseClear.Inverse") : LocalizationHelper.GetString("Common.Clear");
        InverseMenuText = InverseMode ? LocalizationHelper.GetString("Common.Clear") : LocalizationHelper.GetString("TaskQueue.InverseClear.Inverse");
    }

    /// <summary>
    /// The width of "Select All" when both.
    /// </summary>
    public const int SelectedAllWidthWhenBoth = 80;

    /// <summary>
    /// Gets or sets the width of "Select All".
    /// </summary>
    public int SelectedAllWidth { get; set => SetAndNotify(ref field, value); } = ConfigFactory.Root.Gui.InverseClearMode == InverseClearType.ClearInverse ? SelectedAllWidthWhenBoth : 85;

    /// <summary>
    /// Gets or sets a value indicating whether "Select inversely" is visible.
    /// </summary>
    public bool ShowInverse { get; set => SetAndNotify(ref field, value); } = ConfigFactory.Root.Gui.InverseClearMode == InverseClearType.ClearInverse;

    private string _inverseShowText = ConfigFactory.Root.Gui.TaskQueueInverseMode
        ? LocalizationHelper.GetString("TaskQueue.InverseClear.Inverse")
        : LocalizationHelper.GetString("Common.Clear");

    /// <summary>
    /// Gets or private Sets the text to be displayed for "Select inversely".
    /// </summary>
    public string InverseShowText
    {
        get => _inverseShowText;
        private set => SetAndNotify(ref _inverseShowText, value);
    }

    private string _inverseMenuText = ConfigFactory.Root.Gui.TaskQueueInverseMode
        ? LocalizationHelper.GetString("Common.Clear")
        : LocalizationHelper.GetString("TaskQueue.InverseClear.Inverse");

    /// <summary>
    /// Gets or private sets the text of inversion menu.
    /// </summary>
    public string InverseMenuText
    {
        get => _inverseMenuText;
        private set => SetAndNotify(ref _inverseMenuText, value);
    }

    /// <summary>
    /// Changes inversion mode.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void ChangeInverseMode()
    {
        InverseMode = !InverseMode;
    }

    /// <summary>
    /// Selects inversely.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void InverseSelected()
    {
        if (InverseMode)
        {
            foreach (var item in TaskItemViewModels)
            {
                switch (ConfigFactory.CurrentConfig.TaskQueue[item.Index].TaskType)
                {
                    case TaskType.Roguelike:
                    case TaskType.Custom:
                        continue;
                }

                item.IsEnable = !(item.IsEnable ?? true);
            }
        }
        else
        {
            DeselectTasks();
        }
    }

    private void DeselectTasks()
    {
        if (System.Windows.Input.Keyboard.Modifiers == System.Windows.Input.ModifierKeys.Control)
        {
            var result = MessageBoxHelper.Show(
                "Clear all tasks?",
                "Clear tasks warning!",
                MessageBoxButton.YesNo,
                MessageBoxImage.Warning);
            if (result == MessageBoxResult.Yes && _runningState.GetIdle())
            {
                // Clear 只发出 Reset 通知，届时已无法取回旧条目。
                foreach (IDisposable item in TaskItemViewModels)
                {
                    item.Dispose();
                }

                TaskItemViewModels.Clear();
            }

            return;
        }
        foreach (var item in TaskItemViewModels)
        {
            item.IsEnable = false;
        }
    }

    /// <summary>
    /// Reset unsaved task selection.
    /// </summary>
    public void ResetTaskSelection()
    {
        foreach (var item in TaskItemViewModels)
        {
            item.IsEnable ??= GuiSettingsUserControlModel.Instance.MainTasksInvertNullFunction;
        }
    }

    /// <summary>
    /// 还原所有临时变量（右键半选）
    /// </summary>
    /// <param name="refreshUI">是否刷新UI</param>
    public void ResetAllTemporaryVariable(bool refreshUI = true)
    {
        foreach (var item in ConfigFactory.CurrentConfig.TaskQueue.ToList())
        {
            switch (item)
            {
                case FightTask fight:
                    FightTaskUserControlModel.ResetFightVariables(fight);
                    if (refreshUI && TaskSettingVisibilityInfo.CurrentTask == fight)
                    {
                        RefreshTaskModel(fight);
                    }
                    break;

                case RecruitTask recruit:
                    RecruitTaskUserControlModel.ResetRecruitVariables(recruit);
                    if (refreshUI && TaskSettingVisibilityInfo.CurrentTask == recruit)
                    {
                        RefreshTaskModel(recruit);
                    }
                    break;
            }
        }
        ResetTaskSelection();
    }

    internal async Task<bool> ConnectToConnectionTarget()
    {
        string errMsg = string.Empty;
        bool windowNotFound = false;
        bool connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg, out windowNotFound));

        if (!connected
            && SettingsViewModel.ConnectSettings.IsPCConnectConfig
            && windowNotFound
            && SettingsViewModel.ConnectSettings.RetryPcClientOnDisconnected)
        {
            AddLog(LocalizationHelper.GetString("Connection.ConnectFailed") + "\n" + LocalizationHelper.GetString("Connection.TryToStartPcClient"));

            await Task.Run(() => SettingsViewModel.StartSettings.TryToStartPcClient());

            if (_runningState.GetStopping())
            {
                SetStopped();
                return false;
            }

            connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        }

        // Window attachment does not use ADB recovery.
        if (!connected && SettingsViewModel.ConnectSettings.IsPCConnectConfig)
        {
            AddLog(errMsg, UiLogColor.Error);
            SetStopped();
            return false;
        }

        // 尝试启动模拟器
        if (!connected && SettingsViewModel.ConnectSettings.RetryOnDisconnected)
        {
            AddLog(LocalizationHelper.GetString("Connection.ConnectFailed") + "\n" + LocalizationHelper.GetString("Connection.TryToStartEmulator"));

            await Task.Run(() => SettingsViewModel.StartSettings.TryToStartEmulator());

            if (_runningState.GetStopping())
            {
                SetStopped();
                return false;
            }

            connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        }

        // 尝试断开连接, 然后重新连接
        if (!connected)
        {
            AddLog(LocalizationHelper.GetString("Connection.ConnectFailed") + "\n" + LocalizationHelper.GetString("Connection.TryToReconnectByAdb"));
            await Task.Run(() => SettingsViewModel.StartSettings.ReconnectByAdb());

            if (_runningState.GetStopping())
            {
                SetStopped();
                return false;
            }

            Instances.AsstProxy.Connected = false;
            connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        }

        // 尝试重启 ADB
        if (!connected && SettingsViewModel.ConnectSettings.AllowAdbRestart)
        {
            AddLog(LocalizationHelper.GetString("Connection.ConnectFailed") + "\n" + LocalizationHelper.GetString("Connection.RestartAdb"));

            await Task.Run(() => SettingsViewModel.StartSettings.RestartAdb());

            if (_runningState.GetStopping())
            {
                SetStopped();
                return false;
            }

            connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        }

        // 尝试杀掉 ADB 进程
        if (!connected && SettingsViewModel.ConnectSettings.AllowAdbHardRestart)
        {
            AddLog(LocalizationHelper.GetString("Connection.ConnectFailed") + "\n" + LocalizationHelper.GetString("Connection.HardRestartAdb"));

            await Task.Run(() => SettingsViewModel.StartSettings.HardRestartAdb());

            if (_runningState.GetStopping())
            {
                SetStopped();
                return false;
            }

            connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        }

        if (connected)
        {
            return true;
        }

        AddLog(errMsg, UiLogColor.Error);
        SetStopped();
        return false;
    }

    /// <summary>
    /// 本轮参与条目的有效 chain 总数（LinkStart 序列化产出的 Core 任务 id 数，防御性排除非正 id），
    /// 作为任务栏进度的分母；0 表示当前无产生进度的主任务轮次。
    /// </summary>
    private int _mainTasksTotalCount;

    /// <summary>
    /// Recomputes the main tasks progress from item statuses and pushes it to the taskbar.
    /// 分子为各条目已处理（完成或出错）的 chain 数之和（未参与条目的 id 映射已在轮首清空，自然贡献 0）；
    /// 分母为 0（无进行中的轮次）或分子走满时隐藏进度。
    /// </summary>
    public void RefreshMainTasksProgress()
    {
        var rvm = (RootViewModel?)Parent;
        if (rvm is null)
        {
            return;
        }

        if (_mainTasksTotalCount == 0)
        {
            rvm.TaskProgress = null;
            return;
        }

        var completedChainCount = TaskItemViewModels.Sum(x => x.CompletedChainCount);
        rvm.TaskProgress = completedChainCount >= _mainTasksTotalCount ? null : (completedChainCount, _mainTasksTotalCount);
    }

    public bool ShowDebugTask { get => field; set => SetAndNotify(ref field, value); }

    public bool CanShowAutoReload { get => field; set => SetAndNotify(ref field, value); }

    public bool EnableAutoReload { get => field; set => SetAndNotify(ref field, value); }

    private DateTime? _taskStartTime;

    /// <summary>
    /// Starts.
    /// </summary>
    /// <returns>Task</returns>
    public async Task LinkStart()
    {
        // 调试：按住 Ctrl + Shift 点击 LinkStart，不执行真实任务，改为灌入大量日志以压测日志列表
#if DEBUG
        if (System.Windows.Input.Keyboard.Modifiers == (System.Windows.Input.ModifierKeys.Control | System.Windows.Input.ModifierKeys.Shift))
        {
            await RunLogVirtualizationStressTestAsync();
            return;
        }
#endif

        using var log = new LogScope(_logger);
        await TaskQueueSerializingLock.WaitAsync();
        await LinkStartWithTasks(ConfigFactory.CurrentConfig.TaskQueue.ToArray());
        TaskQueueSerializingLock.Release();
    }

#if DEBUG
    /// <summary>
    /// 日志列表虚拟化压力测试：灌入大量卡片 + 日志 + 缩略图，用于验证滚动/渲染/句柄占用。
    /// 触发方式：按住 Shift 点击 LinkStart。
    /// </summary>
    private async Task RunLogVirtualizationStressTestAsync()
    {
        ClearLog();
        Instances.OverlayViewModel.LogItemsSource = LogItemViewModels;

        const int cardCount = 500;        // 卡片数量
        const int logsPerCard = 5;        // 每张卡片日志条数

        AddLog(LocalizationHelper.GetString("TaskQueue.LinkStart"), UiLogColor.Info, splitMode: LogCardSplitMode.Before);

        for (int i = 1; i <= cardCount; i++)
        {
            // 每 10 张卡片前拆分一次，模拟任务边界；并为部分卡片附加缩略图
            var split = (i % 10 == 1) ? LogCardSplitMode.Before : LogCardSplitMode.None;
            string[] colors = [UiLogColor.Trace, UiLogColor.Message, UiLogColor.Info, UiLogColor.Warning, UiLogColor.Error];
            var color = colors[i % 5];

            for (int j = 1; j <= logsPerCard; j++)
            {
                AddLog(
                    $"压力测试日志 #{i}-{j}：这是一条用于验证日志列表虚拟化的长文本，" +
                    $"请观察滚动流畅度与任务管理器中的用户对象数量变化。",
                    color,
                    weight: j == 1 ? "Bold" : "Regular",
                    splitMode: split);
                split = LogCardSplitMode.None;  // 仅第一条带 Before
            }

            // 避免阻塞 UI 线程，每批让出一次
            if (i % 20 == 0)
            {
                await Task.Delay(1).ConfigureAwait(false);
            }
        }

        AddLog($"压力测试完成：共生成 {cardCount} 张卡片 × {logsPerCard} 条日志。", UiLogColor.Info, weight: "Bold", splitMode: LogCardSplitMode.Both);
    }
#endif

    public async Task LinkStartWithTasks(IEnumerable<BaseTask> tasks, bool skipPostActions = false)
    {
        if (!_runningState.Idle)
        {
            _logger.Information("Not idle, return.");
            return;
        }

        // 拦截判定收敛于 Bootstrapper.TryGetTaskBlockReason；热键/托盘/远程等入口汇入于此（启动自动运行在 AsstProxy 另有前置检查）
        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            AddLog(reason, UiLogColor.Error);
            return;
        }

        _taskStartTime = DateTime.Now;
        ClearLog();

        Instances.OverlayViewModel.LogItemsSource = LogItemViewModels;

        var buildDateTimeLong = VersionUpdateSettingsUserControlModel.BuildDateTimeCurrentCultureString;
        var resourceDateTimeLong = SettingsViewModel.VersionUpdateSettings.ResourceDateTimeCurrentCultureString;
        AddLog($"Build Time:\n{buildDateTimeLong}\nResource Time:\n{resourceDateTimeLong}");

        var buildTimeInterval = (DateTimeOffset.UtcNow - VersionUpdateSettingsUserControlModel.BuildDateTime).TotalDays;
        var resourceTimeInterval = (DateTimeOffset.UtcNow - SettingsViewModel.VersionUpdateSettings.ResourceDateTime).TotalDays;
        var maxTimeInterval = Math.Max(buildTimeInterval, resourceTimeInterval);
        if (maxTimeInterval > 90)
        {
            AddLog(
                LocalizationHelper.GetStringFormat(
                    "Achievement.Martian.ConditionsTip",
                    Math.Round(maxTimeInterval / 30, 1)),
                UiLogColor.Error);
        }

        var uiVersion = VersionUpdateSettingsUserControlModel.UiVersion;
        var coreVersion = VersionUpdateSettingsUserControlModel.CoreVersion;
        if (!Instances.VersionUpdateDialogViewModel.IsDebugVersion() && uiVersion != coreVersion)
        {
            AddLog(LocalizationHelper.GetStringFormat("VersionUpdate.VersionMismatch", uiVersion, coreVersion), UiLogColor.Error);
            return;
        }

        // 雷电模拟器 + maatouch 组合存在滑动异常缓慢的问题（滑动持续时间远大于预期），给出警告
        if (SettingsViewModel.ConnectSettings.ConnectConfig == ConnectConfig.LDPlayer &&
            SettingsViewModel.ConnectSettings.TouchMode == TouchMode.MaaTouch)
        {
            AddLog(LocalizationHelper.GetString("TaskQueue.LDPlayerMaaTouchWarning"), UiLogColor.Warning);
        }

        // GPU 相关提示在每次开始运行时重新输出，避免被 ClearLog 清空
        Instances.AsstProxy.LogGpuStatus();

        _mainTasksTotalCount = 0;
        ResetTaskItemStatuses();

        // 所有提前 return 都要放在进入运行态之前，否则会导致无法再次点击开始
        _runningState.BeginRun(RunOwner.TaskQueue);
        _skipPostActions = skipPostActions;

        // 虽然更改时已经保存过了，不过保险起见在点击开始之后再次保存任务和基建列表
        // TaskItemSelectionChanged();
        // InfrastTask.InfrastOrderSelectionChanged();
        await Task.Run(() => SettingsViewModel.GameSettings.RunScript(GameSettingsUserControlModel.StartWithScriptKey));

        AddLog(LocalizationHelper.GetString("Connection.Connecting"));

        /*
        // 现在的主流模拟器都已经更新过自带的 adb 了，不再需要替换
        if (!Instances.SettingsViewModel.AdbReplaced && !Instances.SettingsViewModel.IsAdbTouchMode())
        {
            AddLog(LocalizationHelper.GetString("TaskQueue.AdbReplacementTips"), UiLogColor.Info);
        }
        */

        // 一般是点了“停止”按钮了
        if (_runningState.GetStopping())
        {
            SetStopped();
            return;
        }

        if (!await ConnectToConnectionTarget())
        {
            return;
        }

        // 一般是点了“停止”按钮了
        if (_runningState.GetStopping())
        {
            SetStopped();
            return;
        }

        bool taskRet = true;

        // 直接遍历TaskItemViewModels里面的内容，是排序后的
        int count = 0;
        int participatingChainCount = 0;
        List<int> coreTaskIds = [];
        bool serializeFailed = false;

        for (int i = 0; i < ConfigFactory.CurrentConfig.TaskQueue.Count; i++)
        {
            SetTaskItemStatus(i, TaskItemStatus.Skipped);
        }
        foreach (var item in tasks)
        {
            var index = ConfigFactory.CurrentConfig.TaskQueue.IndexOf(item);
            _logger.Information("Index {Index}, Type {TaskType}, Name {TaskName}, IsEnable {IsEnable}",
                index,
                item.TaskType,
                item.NameOrTaskType,
                item.IsEnable);
            if (!IsTaskEnable(item))
            {
                continue;
            }

            try
            {
                var (isSuccess, taskIds) = SerializeTask(item);
                switch (isSuccess)
                {
                    case true:
                        ++count;
                        var taskIdList = taskIds.ToList();
                        coreTaskIds.AddRange(taskIdList);

                        // 进度分母按 Core chain 粒度累计，仅计有效任务 id（防御性过滤 id <= 0：
                        // 无对应 Core 任务的 id 永无回调，若被计入则分子永远差格、进度走不满）；一图流-only 条目序列化成功但无 Core chain，
                        // 贡献 0 格；index 为 -1 的临时任务如手动切账号不在配置队列，取不到条目，天然不计入；
                        // count 另含这类临时任务，仍用于空任务判定与成就统计，两个计数不可合并
                        if (Instances.TaskQueueViewModel.TaskItemViewModels.ElementAtOrDefault(index) is { } itemViewModel)
                        {
                            itemViewModel.SetTaskIds(taskIdList);
                            participatingChainCount += taskIdList.Count(id => id > 0);
                        }
                        SetTaskItemStatus(index, TaskItemStatus.Idle);
                        break;
                    case false:
                        serializeFailed = true;
                        AddLog(LocalizationHelper.GetStringFormat("TaskQueue.TaskSerialize.Error", LocalizationHelper.GetString(item.TaskType.LocalizationKey()), item.NameOrTaskType), UiLogColor.Error);
                        SetTaskItemStatus(index, TaskItemStatus.Error);
                        break;
                    case null:
                        AddLog(LocalizationHelper.GetStringFormat("TaskQueue.TaskAppend.Skip", LocalizationHelper.GetString(item.TaskType.LocalizationKey()), item.NameOrTaskType), UiLogColor.Info);
                        break;
                }
            }
            catch (Exception ex)
            {
                _logger.Error(ex, "Failed to serialize task {TaskType} ({TaskName})", item.TaskType, item.NameOrTaskType);
                serializeFailed = true;
                AddLog(LocalizationHelper.GetStringFormat("TaskQueue.TaskSerialize.Error", LocalizationHelper.GetString(item.TaskType.LocalizationKey()), item.NameOrTaskType) + "\n" + ex.Message, UiLogColor.Error);
                SetTaskItemStatus(index, TaskItemStatus.Error);
            }
        }

        if (serializeFailed)
        {
            // 有任务序列化失败则整轮不启动（失败任务已各自记录错误并标记条目），与 AsstStart 失败的 ｢出现未知错误｣ 区分开
            Instances.AsstProxy.AsstStop();
            SetStopped();
            return;
        }

        if (count == 0)
        {
            AddLog(LocalizationHelper.GetString("TaskQueue.UnselectedTask"));
            Instances.AsstProxy.AsstStop();
            SetStopped();
            return;
        }

        // 分母定死为本轮参与条目的有效 chain 总数（含仅一图流后台执行、无 Core 任务 id 的条目贡献的 0）；分母为 0 时不显示进度
        _mainTasksTotalCount = participatingChainCount;
        RefreshMainTasksProgress();

        if (coreTaskIds.Count == 0)
        {
            // 本轮所有任务都不需要 core 执行（例如更新数据仅勾选干员识别且从一图流 OpenAPI 获取），直接收尾
            Instances.AsstProxy.AsstStop();
            SetStopped();
            return;
        }

        AchievementTrackerHelper.Instance.SetProgress(AchievementIds.TaskChainKing, count);

        taskRet &= Instances.AsstProxy.AsstStart();
        if (taskRet)
        {
            AddLog(LocalizationHelper.GetString("TaskQueue.Running"));
            Instances.AsstProxy.StartTaskTime = DateTimeOffset.Now;
            if (!skipPostActions)
            {
                SetRunDeadlineFromSettings();
            }
        }
        else
        {
            AddLog(LocalizationHelper.GetString("Error.UnknownErrorOccurs"));
            await Stop();
            SetStopped();
        }

        AchievementTrackerHelper.Instance.MissionStartCountAdd();
        AchievementTrackerHelper.Instance.UseDailyAdd();

        static void SetTaskItemStatus(int index, TaskItemStatus status)
        {
            if (index < 0 || index >= Instances.TaskQueueViewModel.TaskItemViewModels.Count)
            {
                return;
            }

            Instances.TaskQueueViewModel.TaskItemViewModels[index].StatusDisplay = status;
        }
    }

    // 轮首清空各条目的 id 映射并重置显示状态：超时强制恢复的 SetStopped 不清 _taskIds，
    // 上一轮残留的 id 映射会被迟到的 Core 回调继续写入（污染 chain 分子、改写条目标签）；
    // 清空后未参与条目的 StatusList 为空、CompletedChainCount 恒 0，进度分子无需参与标记
    public void ResetTaskItemStatuses()
    {
        foreach (var item in TaskItemViewModels)
        {
            item.SetTaskIds([]);
            item.StatusDisplay = TaskItemStatus.Idle;
        }
    }

    public void ManualStop()
    {
        if (_runningState.GetStopping() || _runningState.GetIdle())
        {
            _logger.Information("Already stopping or idle, return.");
            return;
        }

        _ = StopManuallyAsync();
        AchievementTrackerHelper.Instance.Unlock(AchievementIds.TacticalRetreat);

        if (_taskStartTime is null)
        {
            return;
        }

        var duration = DateTime.Now - _taskStartTime.Value;
        if (duration.TotalSeconds < 5)
        {
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.TaskStartCancel);
        }
    }

    /// <summary>
    /// <para>通知 Core 停止当前任务并等待其完成。</para>
    /// <para>通常 Core 停止后会发送 <c>TaskChainStopped</c> 回调，由 <see cref="AsstProxy"/> 调用 <see cref="SetStopped"/> 恢复 UI 状态。</para>
    /// <para>若未通过任务链调用 Core（如 Peep），则不会收到回调，需在调用 <see cref="Stop"/> 后手动调用 <see cref="SetStopped"/>。</para>
    /// <para>超时后会自动调用 <see cref="SetStopped"/> 强制恢复 UI 状态。</para>
    /// <para>Notifies Core to stop the current task and waits for completion.</para>
    /// <para>Normally Core sends <c>TaskChainStopped</c> callback after stopping, and <see cref="AsstProxy"/> calls <see cref="SetStopped"/> to reset UI state.</para>
    /// <para>If Core was not invoked via task chain (e.g. Peep), no callback will be received; caller must manually call <see cref="SetStopped"/> after calling <see cref="Stop"/>.</para>
    /// <para>On timeout, <see cref="SetStopped"/> is called automatically to force-reset UI state.</para>
    /// </summary>
    /// <param name="timeout">Timeout millisecond</param>
    /// <returns>
    /// 是否在超时内确认 Core 停止；<see langword="false"/> 表示超时后由强制收口恢复。
    /// <para>尝试等待 core 成功停止运行，默认超时时间一分钟</para>
    /// <para>Try to wait for the core to stop running, the default timeout is one minute</para>
    /// </returns>
    public async Task<bool> Stop(int timeout = 60 * 1000)
    {
        _runningState.SetStopping(true);
        AddLog(LocalizationHelper.GetString("TaskQueue.Stopping"), splitMode: LogCardSplitMode.Both);
        await Task.Run(() => {
            if (!Instances.AsstProxy.AsstStop())
            {
                _logger.Warning("Failed to stop Asst");
            }
        });

        int count = 0;
        while (Instances.AsstProxy.AsstRunning() && count <= timeout / 100)
        {
            await Task.Delay(100);
            count++;
        }

        if (Instances.AsstProxy.AsstRunning())
        {
            // 超时：Core 未在超时内停止，强制恢复 UI 状态
            _logger.Warning("Stop timeout, force resetting UI state");
            AddLog(LocalizationHelper.GetString("TaskQueue.StopTimeout") + "\n" + LocalizationHelper.GetString("Boot.RestartRecommendation"), UiLogColor.Error);

            // Core 可能仍挂起并补发迟到 TaskChainStopped，若此后放行新任务，回调会把新运行的归属清掉，故重启前禁止再开任务
            Bootstrapper.MarkRequiresRestart();
            SetStopped();
            return false;
        }

        return true;
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public async Task WaitAndStop()
    {
        Waiting = true;
        AddLog(LocalizationHelper.GetString("TaskQueue.Waiting"));
        await WaitUntilRoguelikeCombatComplete();
        await StopManuallyAsync();
    }

    /// <summary>
    /// 等待肉鸽战斗结束，10分钟强制退出
    /// </summary>
    private async Task WaitUntilRoguelikeCombatComplete()
    {
        int time = 0;
        while (RoguelikeTask.RoguelikeDelayAbortUntilCombatComplete && RoguelikeInCombatAndShowWait && time < 600 && !_runningState.GetStopping())
        {
            await Task.Delay(1000);
            ++time;
        }
    }

    public bool RoguelikeInCombatAndShowWait { get => field; set => SetAndNotify(ref field, value); }

    // 手动停止的结束脚本发射权，每轮运行开始（离开空闲）时重置；多个手动入口并发时保证只发射一次
    private int _stopScriptLaunched;

    // 每轮运行开始（离开空闲）时递增，用于校验完成后动作是否仍归属当前轮次
    private long _runGeneration;

    // 完成后动作发射权，每轮运行开始（离开空闲）时重置；时长上限停止与自然完成赛跑时保证只执行一次
    private int _postActionsLaunched;

    // 本轮运行是否跳过完成后动作（每轮离开空闲时在 StateChanged 同步复位，再由 LinkStartWithTasks 按需置位）
    private volatile bool _skipPostActions;

    /// <summary>
    /// 按 Interlocked 标志去重地执行一次结束脚本（EndsWithScript）。手动停止各入口与自然完成
    /// 回调共享发射权，手动停止与自然完成赛跑时只执行一次。
    /// </summary>
    /// <param name="showLog">是否在任务日志记录脚本执行。</param>
    /// <returns>Task</returns>
    public async Task RunStopScriptOnceAsync(bool showLog = true)
    {
        if (Interlocked.CompareExchange(ref _stopScriptLaunched, 1, 0) is not 0)
        {
            return;
        }

        await Task.Run(() => SettingsViewModel.GameSettings.RunScript(GameSettingsUserControlModel.EndWithScriptKey, showLog));
    }

    /// <summary>
    /// 手动停止核心：等待 Core 停止、UI 状态恢复（TaskChainStopped 回调，或 Stop 超时强制）后，
    /// 按运行归属发射结束脚本（仅主任务队列与 copilot 归属）——非 copilot 须 ｢手动停止时启用上述脚本｣ 开启，
    /// copilot 还须 ｢自动战斗时启用上述脚本｣ 同时开启。归属在开始入口声明，跨页停止也能正确判定。
    /// 所有手动语义入口（手动停止 / 等待并停止 / 时长上限 / 热键 / 远控 StopTask / 各页停止按钮）收敛到此；
    /// 非手动场景（异常停止、挤停、启动失败等）直接调用 <see cref="Stop"/> 与 <see cref="SetStopped"/>，不发射脚本。
    /// </summary>
    /// <returns>是否完整走完本次手动停止（等到空闲且未被新一轮运行抢占）；false 时调用方不应再执行后续动作。</returns>
    public async Task<bool> StopManuallyAsync()
    {
        if (_runningState.GetStopping() || _runningState.GetIdle())
        {
            return false;
        }

        // 仅主任务队列与 copilot 发射结束脚本；小游戏/工具箱轮次从不跑开始脚本，各停止入口统一不发
        var owner = _runningState.Owner;
        var runScript = owner is RunOwner.TaskQueue or RunOwner.Copilot
            && SettingsViewModel.GameSettings.ManualStopWithScript
            && (owner != RunOwner.Copilot || SettingsViewModel.GameSettings.CopilotWithScript);

        // 等 Idle 是等 ｢本次停止完成｣ ：Stop() 正常出口不置 Idle（收口归异步在途的 TaskChainStopped 回调）；
        // 启动链路进行中点停止则要等链路走到下一个 Stopping 检查点（模拟器等待等环节每秒检查，通常秒级，
        // 开始前脚本阶段则要等脚本跑完、可任意长）；超时出口已自行强制置位，此处立即通过。
        // timeout 不针对现有场景（均有收口方），仅防御未来出现无收口方的情况
        var stoppedWithinTimeout = await Stop();
        if (!await _runningState.UntilIdleAsync(confirmTimes: 0, timeout: 600_000))
        {
            _logger.Warning("Manual stop: idle not reached before wait limit, skip stop script");
            return false;
        }

        // 等待窗口内新一轮可能已开始，放弃本次发射；Stop() 超时强制收口时 Core 挂死仍在运行，仍应发射，
        // 用是否超时区分这两种 AsstRunning == true 的情况
        if (stoppedWithinTimeout && Instances.AsstProxy.AsstRunning())
        {
            return false;
        }

        if (runScript)
        {
            // 脚本运行期间持有 InterruptLock，防止等待空闲的自动更新安装/定时启动放行打断收尾
            RunningState.Instance.LockInterrupt();
            try
            {
                await RunStopScriptOnceAsync();
            }
            finally
            {
                RunningState.Instance.UnlockInterrupt();
            }
        }

        return true;
    }

    /// <summary>
    /// 重置 UI 状态为已停止（仅重置状态，不执行结束脚本；脚本发射归 <see cref="StopManuallyAsync"/> 与自然完成回调）。
    /// </summary>
    /// <returns>是否实际执行了状态重置（false 表示被幂等保护跳过）。</returns>
    public bool SetStopped()
    {
        // 幂等保护：已经空闲且不在停止中，跳过
        // 防止超时 SetStopped 后 Core 延迟回调再次触发导致打断新任务
        if (_runningState.GetIdle() && !_runningState.GetStopping())
        {
            return false;
        }

        SleepManagement.AllowSleep();
        if (!_runningState.GetIdle() || _runningState.GetStopping())
        {
            AddLog(LocalizationHelper.GetString("TaskQueue.Stopped"), splitMode: LogCardSplitMode.Both);
        }

        Waiting = false;
        _runningState.SetStopping(false);
        _runningState.SetIdle(true);

        return true;
    }

    public bool EnableSetFightParams { get; set; } = true;

    /// <summary>
    /// Gets the shared run control state for run-state bindings.
    /// </summary>
    public RunControlState Run => RunControlState.Instance;

    private bool _waiting;

    /// <summary>
    /// Gets a value indicating whether waiting for roguelike combat complete.
    /// </summary>
    public bool Waiting
    {
        // UI 会根据这个值来改变 Visibility
        [UsedImplicitly]
        get => _waiting;
        private set => SetAndNotify(ref _waiting, value);
    }

    /*
    private bool _shutdown = false;

    public bool Shutdown
    {
        get => return _shutdown;
        set
        {
            SetAndNotify(ref _shutdown, value);

            if (value)
            {
                Hibernate = false;
                Suspend = false;
            }
        }
    }

    private bool _hibernate = false;  // 休眠

    public bool Hibernate
    {
        get => return _hibernate;
        set
        {
            SetAndNotify(ref _hibernate, value);

            if (value)
            {
                Shutdown = false;
                Suspend = false;
            }
        }
    }

    private bool _suspend = false;  // 待机

    public bool Suspend
    {
        get => return _suspend;
        set
        {
            SetAndNotify(ref _suspend, value);

            if (value)
            {
                Shutdown = false;
                Hibernate = false;
            }
        }
    }
    */

    private static IEnumerable<TaskSettingsViewModel> InitTaskViewModelList()
    {
        var types = Assembly.GetExecutingAssembly()
            .GetTypes()
            .Where(t => t is { Namespace: "MaaWpfGui.ViewModels.UserControl.TaskQueue", IsClass: true, IsAbstract: false } && t.IsSubclassOf(typeof(TaskSettingsViewModel)));
        foreach (var type in types)
        {
            // 获取 Instance 字段
            if (type.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static) is not { } property)
            {
                continue;
            }

            // 获取实例
            if (property.GetValue(null) is TaskSettingsViewModel instance)
            {
                yield return instance;
            }
        }
    }

    public void RefreshTaskModel(BaseTask task)
    {
        foreach (var instance in _taskViewModelTypes)
        {
            instance.RefreshUI(task);
        }
    }

    /// <summary>序列化任务</summary>
    /// <param name="task">存储的任务</param>
    /// <param name="taskId">任务id, null时追加任务, 非null为设置任务参数</param>
    /// <returns>null为未序列化, false失败, true成功</returns>
    private static (bool? IsSuccess, IEnumerable<int> TaskIds) SerializeTask(BaseTask task, int? taskId = null)
    {
        bool? ret = null;
        IEnumerable<int> id = [];
        foreach (var instance in _taskViewModelTypes)
        {
            if (ret is null)
            {
                var (isSuccess, id2) = instance.SerializeTask(task, taskId);
                ret = isSuccess;
                id = id2;
            }
        }
        return (ret, id);
    }
}
