// <copyright file="InfrastTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Linq;
using System.Windows;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Utilities;
using MaaWpfGui.Utilities.ValueType;
using Microsoft.Win32;
using Newtonsoft.Json;
using Serilog;
using static MaaWpfGui.Main.AsstProxy;
using Mode = MaaWpfGui.ViewModels.UserControl.TaskQueue.InfrastMode;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

/// <summary>
/// 基建任务
/// </summary>
public class InfrastTaskUserControlModel : TaskSettingsViewModel, InfrastTaskUserControlModel.ISerialize
{
    static InfrastTaskUserControlModel()
    {
        Instance = new();
        LocalizationHelper.LanguageChanged += Instance.RefreshLocalization;
    }

    public InfrastTaskUserControlModel()
    {
        foreach (var item in WeeklyScheduleSource)
        {
            item.PropertyChanged += (_, args) => {
                if (args.PropertyName == nameof(WeeklyScheduleItem.Value))
                {
                    SaveWeeklySchedule();
                }
            };
        }
    }

    public static InfrastTaskUserControlModel Instance { get; }

    private static readonly ILogger _logger = Log.ForContext<InfrastTaskUserControlModel>();

    // 默认模式的固定顺序，也是自定义模式未拖拽改序时的执行顺序；宿舍须在换人设施之后，否则换下的干员送不进宿舍
    private static readonly InfrastRoomType[] _normalFacilityOrder =
    [
        InfrastRoomType.Power,
        InfrastRoomType.Office,
        InfrastRoomType.Control,
        InfrastRoomType.Mfg,
        InfrastRoomType.Trade,
        InfrastRoomType.Reception,
        InfrastRoomType.Recycle,
        InfrastRoomType.Dorm,
        InfrastRoomType.Processing,
        InfrastRoomType.Training,
        InfrastRoomType.AssistantChange,
    ];

    private static readonly LocalizedEntry<string>[] _fiammettaTargetEntries =
    [
        ("清流", "Infrast.Fiammetta.Target.Purestream"),
        ("可露希尔", "Infrast.Fiammetta.Target.Closure"),
        ("但书", "Infrast.Fiammetta.Target.Proviso"),
        ("巫恋", "Infrast.Fiammetta.Target.Shamare"),
        ("龙舌兰", "Infrast.Fiammetta.Target.Tequila"),
        ("歌蕾蒂娅", "Infrast.Fiammetta.Target.Gladiia"),
        ("琴柳", "Infrast.Fiammetta.Target.Saileach"),
        ("承曦格雷伊", "Infrast.Fiammetta.Target.Greyy2"),
        ("温蒂", "Infrast.Fiammetta.Target.Weedy"),
        ("槐琥", "Infrast.Fiammetta.Target.WaaiFu"),
        ("至简", "Infrast.Fiammetta.Target.Minimalist"),
        ("旅骨", "Infrast.Fiammetta.Target.Hbound"),
    ];

    private void RefreshInfrastRoomList()
    {
        var preList = GetTaskConfig<InfrastTask>().RoomList;
        var set = new HashSet<InfrastRoomType>(preList.Select(i => i.Room));
        bool assistantChangeMissing = !set.Contains(InfrastRoomType.AssistantChange);

        // 房间列表不完整，补全
        if (set.Count != Enum.GetValues<InfrastRoomType>().Length || set.Count != preList.Count)
        {
            var list = new List<InfrastTask.RoomInfo>(preList);
            foreach (var room in Enum.GetValues<InfrastRoomType>())
            {
                if (!set.Contains(room))
                {
                    list.Add(new InfrastTask.RoomInfo(room, false));
                }
            }
            SetTaskConfig<InfrastTask>(t => t.RoomList.SequenceEqual(list), t => t.RoomList = list);
            preList = GetTaskConfig<InfrastTask>().RoomList;
        }
        if (!assistantChangeMissing && GetTaskConfig<InfrastTask>().Mode == Mode.Normal)
        {
            var list = new List<InfrastTask.RoomInfo>();
            foreach (var room in _normalFacilityOrder)
            {
                list.Add(preList.First(i => i.Room == room));
            }
            SetTaskConfig<InfrastTask>(t => t.RoomList.SequenceEqual(list), t => t.RoomList = list);
        }
        var roomList = new List<InfrastRoomItemViewModel>();
        foreach (var (room, isEnabled) in GetTaskConfig<InfrastTask>().RoomList)
        {
            var item = new InfrastRoomItemViewModel(room, isEnabled);
            item.PropertyChanged += (sender, args) => {
                if (args.PropertyName == nameof(InfrastRoomItemViewModel.IsEnabled))
                {
                    InfrastOrderSelectionChanged(sender, null);
                }
            };
            roomList.Add(item);
        }

        InfrastRoomModels = new ObservableCollection<InfrastRoomItemViewModel>(roomList);
        InfrastRoomModels.CollectionChanged += InfrastOrderSelectionChanged;
    }

    /// <summary>
    /// Gets or sets the infrast item view models.
    /// </summary>
    public ObservableCollection<InfrastRoomItemViewModel> InfrastRoomModels { get; set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// Gets the list of uses of drones.
    /// </summary>
    public LocalizedObservableList<string> UsesOfDronesList { get; } = new(
        ("_NotUse", "Infrast.Drones.NotUse"),
        ("Money", "Infrast.Drones.Money"),
        ("SyntheticJade", "Infrast.Drones.SyntheticJade"),
        ("CombatRecord", "Infrast.Drones.CombatRecord"),
        ("PureGold", "Infrast.Drones.PureGold"),
        ("OriginStone", "Infrast.Drones.OriginStone"),
        ("Chip", "Infrast.Drones.Chip"));

    /// <summary>
    /// Gets the list of uses of default infrast.
    /// </summary>
    public LocalizedObservableList<string> DefaultInfrastList { get; } = new(
        (UserDefined, "Infrast.Preset.UserDefined"),
        ("153_layout_3_times_a_day.json", "Infrast.Preset.153Time3"),
        ("153_layout_4_times_a_day.json", "Infrast.Preset.153Time4"),
        ("243_layout_3_times_a_day.json", "Infrast.Preset.243Time3"),
        ("243_layout_4_times_a_day.json", "Infrast.Preset.243Time4"),
        ("333_layout_for_Orundum_3_times_a_day.json", "Infrast.Preset.333Time3"));

    public LocalizedObservableList<string> FiammettaTargetList { get; } = new(_fiammettaTargetEntries);

    public LocalizedObservableList<string> OptionalFiammettaTargetList { get; } = new([
        (string.Empty, "Infrast.Fiammetta.Target.None"),
        .. _fiammettaTargetEntries,
    ]);

    /// <summary>
    /// Gets or sets the threshold to enter dormitory.
    /// </summary>
    public int DormThreshold
    {
        get => GetTaskConfig<InfrastTask>().DormThreshold;
        set => SetTaskConfig<InfrastTask>(t => t.DormThreshold == value, t => t.DormThreshold = value);
    }

    /// <summary>
    /// Gets infrast order list.
    /// </summary>
    /// <returns>The infrast order list.</returns>
    public List<string> GetInfrastOrderList() => [.. InfrastRoomModels.Where(i => i.IsEnabled).Select(i => i.Name)];

    // 批量设置房间启用状态期间抑制逐项回写，收尾统一写一次配置
    private bool _isBatchUpdatingInfrastItems;

    // UI 绑定的方法
    [UsedImplicitly]
    public void InfrastItemSelectedAll() => SetAllInfrastItemsEnabled(true);

    // UI 绑定的方法
    [UsedImplicitly]
    public void InfrastItemUnselectedAll() => SetAllInfrastItemsEnabled(false);

    /// <summary>
    /// 批量设置全部房间的启用状态；逐项属性通知照常发出，配置写入合并为收尾一次。
    /// </summary>
    /// <param name="isEnabled">目标启用状态。</param>
    private void SetAllInfrastItemsEnabled(bool isEnabled)
    {
        _isBatchUpdatingInfrastItems = true;
        try
        {
            foreach (var item in InfrastRoomModels)
            {
                item.IsEnabled = isEnabled;
            }
        }
        finally
        {
            _isBatchUpdatingInfrastItems = false;
        }

        InfrastOrderSelectionChanged(null, null);
    }

    /// <summary>
    /// 基建房间顺序、启用变更后存一下
    /// </summary>
    /// <param name="sender">ignored object</param>
    /// <param name="e">ignored NotifyCollectionChangedEventArgs</param>
    private void InfrastOrderSelectionChanged(object? sender, NotifyCollectionChangedEventArgs? e)
    {
        if (_isBatchUpdatingInfrastItems)
        {
            return;
        }

        var list = InfrastRoomModels.Select<InfrastRoomItemViewModel, InfrastTask.RoomInfo>(i => new(i.RoomType, i.IsEnabled)).ToList();
        SetTaskConfig<InfrastTask>(t => t.RoomList.SequenceEqual(list), t => t.RoomList = list);
    }

    /// <summary>
    /// Gets the list of uses of infrast mode.
    /// </summary>
    public LocalizedObservableList<Mode> InfrastModeList { get; } = new(
        (Mode.Normal, "Infrast.Mode.Normal"),
        (Mode.Rotation, "Infrast.Mode.Rotation"),
        (Mode.Custom, "Infrast.Mode.Custom"));

    /// <summary>
    /// Gets or sets the infrast mode.
    /// </summary>
    public Mode InfrastMode
    {
        get => GetTaskConfig<InfrastTask>().Mode;
        set {
            if (!SetTaskConfig<InfrastTask>(t => t.Mode == value, t => t.Mode = value))
            {
                return;
            }

            if (value == Mode.Normal)
            {
                RefreshInfrastRoomList();
            }

            ParseCustomInfrastPlan();
        }
    }

    /// <summary>
    /// Gets or sets the uses of drones.
    /// </summary>
    public string UsesOfDrones
    {
        get => GetTaskConfig<InfrastTask>().UsesOfDrones;
        set => SetTaskConfig<InfrastTask>(t => t.UsesOfDrones == value, t => t.UsesOfDrones = value);
    }

    public bool ReceptionMessageBoardReceive
    {
        get => GetTaskConfig<InfrastTask>().ReceptionMessageBoard;
        set => SetTaskConfig<InfrastTask>(t => t.ReceptionMessageBoard == value, t => t.ReceptionMessageBoard = value);
    }

    public bool ReceptionClueExchange
    {
        get => GetTaskConfig<InfrastTask>().ReceptionClueExchange;
        set => SetTaskConfig<InfrastTask>(t => t.ReceptionClueExchange == value, t => t.ReceptionClueExchange = value);
    }

    public bool ReceptionSendClue
    {
        get => GetTaskConfig<InfrastTask>().SendClue;
        set => SetTaskConfig<InfrastTask>(t => t.SendClue == value, t => t.SendClue = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to continue training after current training completed.
    /// </summary>
    public bool ContinueTraining
    {
        get => GetTaskConfig<InfrastTask>().ContinueTraining;
        set => SetTaskConfig<InfrastTask>(t => t.ContinueTraining == value, t => t.ContinueTraining = value);
    }

    public string FiammettaTarget1
    {
        get => GetTaskConfig<InfrastTask>().FiammettaTarget1;
        set => SetTaskConfig<InfrastTask>(t => t.FiammettaTarget1 == value, t => t.FiammettaTarget1 = value);
    }

    public string FiammettaTarget2
    {
        get => GetTaskConfig<InfrastTask>().FiammettaTarget2;
        set => SetTaskConfig<InfrastTask>(t => t.FiammettaTarget2 == value, t => t.FiammettaTarget2 = value);
    }

    public string FiammettaTarget3
    {
        get => GetTaskConfig<InfrastTask>().FiammettaTarget3;
        set => SetTaskConfig<InfrastTask>(t => t.FiammettaTarget3 == value, t => t.FiammettaTarget3 = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 常规模式换班开始时使用菲亚梅塔为恢复目标恢复心情。
    /// </summary>
    public bool FiammettaRecoveryEnabled
    {
        get => GetTaskConfig<InfrastTask>().FiammettaRecoveryEnabled;
        set => SetTaskConfig<InfrastTask>(t => t.FiammettaRecoveryEnabled == value, t => t.FiammettaRecoveryEnabled = value);
    }

    public bool UsePinusSylvestris
    {
        get => GetTaskConfig<InfrastTask>().UsePinusSylvestris;
        set => SetTaskConfig<InfrastTask>(t => t.UsePinusSylvestris == value, t => t.UsePinusSylvestris = value);
    }

    public bool UsePerceptionInformation
    {
        get => GetTaskConfig<InfrastTask>().UsePerceptionInformation;
        set => SetTaskConfig<InfrastTask>(
            t => t.UsePerceptionInformation == value,
            t => t.UsePerceptionInformation = value);
    }

    public bool UseWorldlyPlight
    {
        get => GetTaskConfig<InfrastTask>().UseWorldlyPlight;
        set => SetTaskConfig<InfrastTask>(t => t.UseWorldlyPlight == value, t => t.UseWorldlyPlight = value);
    }

    public bool UseAbyssalHunter
    {
        get => GetTaskConfig<InfrastTask>().UseAbyssalHunter;
        set => SetTaskConfig<InfrastTask>(t => t.UseAbyssalHunter == value, t => t.UseAbyssalHunter = value);
    }

    public const string UserDefined = "user_defined";

    public bool UseWeeklySchedule
    {
        get => GetTaskConfig<InfrastTask>().UseWeeklySchedule;
        set => SetTaskConfig<InfrastTask>(t => t.UseWeeklySchedule == value, t => t.UseWeeklySchedule = value);
    }

    public ObservableCollection<WeeklyScheduleItem> WeeklyScheduleSource { get; } = [.. Enum.GetValues<DayOfWeek>().Select(i => new WeeklyScheduleItem(i))];

    private void RefreshWeeklySchedule()
    {
        IsRefreshingUI = true;
        try
        {
            var plan = GetTaskConfig<InfrastTask>().WeeklySchedule;
            foreach (var item in WeeklyScheduleSource)
            {
                item.Value = !plan.TryGetValue(item.DayOfWeek, out var value) || value;
            }
        }
        finally
        {
            IsRefreshingUI = false;
        }
    }

    private void SaveWeeklySchedule()
    {
        if (IsRefreshingUI)
        {
            return;
        }

        var plan = WeeklyScheduleSource.ToDictionary(i => i.DayOfWeek, i => i.Value);
        SetTaskConfig<InfrastTask>(t => t.WeeklySchedule.SequenceEqual(plan), t => t.WeeklySchedule = plan);
    }

    /// <summary>
    /// Gets or sets the uses of drones.
    /// </summary>
    public string DefaultInfrast
    {
        get => GetTaskConfig<InfrastTask>().CustomFileType;
        set {
            SetTaskConfig<InfrastTask>(t => t.CustomFileType == value, t => t.CustomFileType = value);
            if (value != UserDefined)
            {
                CustomInfrastFile = Path.Combine(PathsHelper.ResourceDir, "custom_infrast", value);
            }
        }
    }

    [PropertyDependsOn(nameof(DefaultInfrast))]
    public bool IsCustomInfrastFileReadOnly => DefaultInfrast != UserDefined;

    /// <summary>
    /// Gets a value indicating whether 当前自定义排班表存在可写入预设队列的候选配置（用于提示文案与按钮可用态切换）。
    /// </summary>
    public bool HasSyncablePresetQueues { get; private set => SetAndNotify(ref field, value); }

    /// <summary>
    /// Gets a value indicating whether ｢写入游戏预设队列｣ 按钮当前可点击。
    /// </summary>
    [PropertyDependsOn(nameof(HasSyncablePresetQueues), nameof(IsQueueIdle))]
    public bool CanSyncPresetQueues => HasSyncablePresetQueues && IsQueueIdle;

    /// <summary>
    /// Gets or sets a value indicating whether the not stationed filter in dorm is enabled.
    /// </summary>
    public bool DormFilterNotStationedEnabled
    {
        get => GetTaskConfig<InfrastTask>().DormFilterNotStationed;
        set => SetTaskConfig<InfrastTask>(t => t.DormFilterNotStationed == value, t => t.DormFilterNotStationed = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to prioritize high-rarity base assistants.
    /// </summary>
    public bool AssistantPreferHighRarity
    {
        get => GetTaskConfig<InfrastTask>().AssistantPreferHighRarity;
        set => SetTaskConfig<InfrastTask>(t => t.AssistantPreferHighRarity == value, t => t.AssistantPreferHighRarity = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether trust in dorm is enabled.
    /// </summary>
    public bool DormTrustEnabled
    {
        get => GetTaskConfig<InfrastTask>().DormTrustEnabled;
        set => SetTaskConfig<InfrastTask>(t => t.DormTrustEnabled == value, t => t.DormTrustEnabled = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether Originium shard auto replenishment is enabled.
    /// </summary>
    public bool OriginiumShardAutoReplenishment
    {
        get => GetTaskConfig<InfrastTask>().OriginiumShardAutoReplenishment;
        set => SetTaskConfig<InfrastTask>(t => t.OriginiumShardAutoReplenishment == value, t => t.OriginiumShardAutoReplenishment = value);
    }

    /// <summary>
    /// Selects infrast config file.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void SelectCustomInfrastFile()
    {
        var dialog = new OpenFileDialog {
            Filter = LocalizationHelper.GetString("Infrast.Custom.File") + "|*.json",
        };

        if (dialog.ShowDialog() == true)
        {
            CustomInfrastFile = dialog.FileName;
        }

        DefaultInfrast = UserDefined;
        if (CustomInfrastPlanList.Count > 0)
        {
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.PrivateDormManager);
        }
    }

    public string CustomInfrastFile
    {
        get => GetTaskConfig<InfrastTask>().Filename;
        set {
            SetTaskConfig<InfrastTask>(t => t.Filename == value, t => t.Filename = value);
            ParseCustomInfrastPlan(true);

            int index = CustomInfrastPlanList.Any(i => i.Period.Count > 0) ? -1 : 0;
            if (index != CustomInfrastPlanSelect)
            {
                CustomInfrastPlanSelect = index;
            }
            else
            {
                NotifyOfPropertyChange(nameof(CustomInfrastPlanSelect));
            }
        }
    }

    /// <summary>
    /// Gets or sets 手动指定的自定义配置, -1: 时间轮换, 0~n: index轮换
    /// </summary>
    public int CustomInfrastPlanSelect
    {
        get => GetTaskConfig<InfrastTask>().PlanSelect;
        set {
            if (value < -1)
            {
                value = -1;
            }
            else if (value >= CustomInfrastPlanList.Count)
            {
                value = 0;
            }

            SetTaskConfig<InfrastTask>(t => t.PlanSelect == value, t => t.PlanSelect = value);
        }
    }

    private readonly GenericCombinedData<int> _defaultItem = new() { Display = LocalizationHelper.GetStringFormat("Infrast.Custom.TimeSchedule", string.Empty), Value = -1 };

    public List<CustomInfrastConfig.Plan> CustomInfrastPlanList
    {
        get => GetTaskConfig<InfrastTask>().InfrastPlan;
        set {
            SetTaskConfig<InfrastTask>(t => t.InfrastPlan == value, t => t.InfrastPlan = value);
            RefreshCustomInfrastPlanList();
        }
    }

    private readonly ObservableCollection<GenericCombinedData<int>> _customInfrastPlanListDisplay = [];

    public ObservableCollection<GenericCombinedData<int>> CustomPlanListDisplay
    {
        get => _customInfrastPlanListDisplay;
    }

    public void ParseCustomInfrastPlan(bool output = false)
    {
        if (InfrastMode != Mode.Custom || !File.Exists(CustomInfrastFile))
        {
            CustomInfrastPlanList = [];
            HasSyncablePresetQueues = false;
            return;
        }

        try
        {
            string jsonStr = File.ReadAllText(CustomInfrastFile);
            if (JsonConvert.DeserializeObject<CustomInfrastConfig>(jsonStr) is not CustomInfrastConfig root)
            {
                throw new JsonException("DeserializeObject returned null");
            }

            if (output)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Infrast.Custom.Title"), UiLogColor.Message, splitMode: UI.TaskQueueViewModel.LogCardSplitMode.Before);
                Instances.TaskQueueViewModel.AddLog($"title: {root.Title}", UiLogColor.Info);
                Instances.TaskQueueViewModel.AddLog($"description: {root.Description}", UiLogColor.Info);
            }

            var planList = root.Plans;
            var list = new List<CustomInfrastConfig.Plan>();
            var now = TimeOnly.FromDateTime(DateTime.Now.ToLocalTime());
            for (int i = 0; i < planList.Count; ++i)
            {
                var plan = planList[i];
                plan.Index = i;
                plan.Name ??= "Plan " + ((char)('A' + i));
                plan.Description ??= string.Empty;
                plan.DescriptionPost ??= string.Empty;
                list.Add(plan);

                if (output)
                {
                    Instances.TaskQueueViewModel.AddLog(plan.Name, UiLogColor.Message);
                    foreach (var period in plan.Period)
                    {
                        Instances.TaskQueueViewModel.AddLog($"[ {period[0]:HH:mm} - {period[1]:HH:mm} ]");
                    }

                    Instances.TaskQueueViewModel.AddLog(plan.Description);
                    Instances.TaskQueueViewModel.AddLog(plan.DescriptionPost);
                }
            }

            if (list.Any(i => i.Period.Count > 0) && list.Any(p => p.Period.Count == 0))
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Infrast.Custom.FileHasPlanNoPeriod"), UiLogColor.Warning);
            }

            Instances.TaskQueueViewModel.AddLog(string.Empty, splitMode: UI.TaskQueueViewModel.LogCardSplitMode.After);

            CustomInfrastPlanList = [.. list];
            UpdateHasSyncablePresetQueues();
            if (DefaultInfrast == UserDefined && list.Count > 0)
            {
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.PrivateDormManager);
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to parse custom infrast file");
            CustomInfrastPlanList = [];
            HasSyncablePresetQueues = false;
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Infrast.Custom.FileParseFailed"), UiLogColor.Error);
        }
    }

    private void UpdateHasSyncablePresetQueues()
    {
        if (InfrastMode != Mode.Custom || string.IsNullOrWhiteSpace(CustomInfrastFile) || !File.Exists(CustomInfrastFile))
        {
            HasSyncablePresetQueues = false;
            return;
        }

        try
        {
            HasSyncablePresetQueues = CustomInfrastPresetSyncPlan.ReadFile(CustomInfrastFile).HasAnyCandidate;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to inspect custom infrast preset queues: {File}", CustomInfrastFile);
            HasSyncablePresetQueues = false;
        }
    }

    /// <summary>
    /// 将当前自定义排班中的固定预设队列名单写入游戏内预设队列。
    /// UI 绑定的方法。
    /// </summary>
    [UsedImplicitly]
    public async void SyncCustomInfrastPresetQueues()
    {
        if (!IsQueueIdle)
        {
            return;
        }

        if (GetCurrentTaskConfigOrNull<InfrastTask>() is not { } currentInfrast || currentInfrast.Mode != Mode.Custom)
        {
            return;
        }

        if (string.IsNullOrWhiteSpace(currentInfrast.Filename) || !File.Exists(currentInfrast.Filename))
        {
            GrowlHelper.Error(LocalizationHelper.GetString("Infrast.Custom.FileParseFailed"));
            return;
        }

        var enabledFacilities = currentInfrast.RoomList
            .Where(r => r.IsEnabled)
            .Select(r => r.Room)
            .ToHashSet();

        CustomInfrastPresetSyncPlan plan;
        try
        {
            plan = CustomInfrastPresetSyncPlan.ReadFile(currentInfrast.Filename, enabledFacilities);
        }
        catch (JsonException ex)
        {
            _logger.Warning(ex, "Failed to parse custom infrast preset queues: {File}", currentInfrast.Filename);
            GrowlHelper.Error(LocalizationHelper.GetString("Infrast.Custom.FileParseFailed"));
            return;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _logger.Warning(ex, "Failed to read custom infrast file: {File}", currentInfrast.Filename);
            GrowlHelper.Error(LocalizationHelper.GetString("Infrast.Custom.SyncPresetQueues.IoError"));
            return;
        }

        var caption = LocalizationHelper.GetString("Infrast.Custom.SyncPresetQueues");
        if (plan.Issues.Count > 0)
        {
            MessageBoxHelper.Show(
                FormatPresetSyncIssue(plan.Issues[0]),
                caption,
                MessageBoxButton.OK,
                MessageBoxImage.Warning);
            return;
        }

        if (plan.Entries.Count == 0)
        {
            GrowlHelper.Warning(LocalizationHelper.GetString("Infrast.Custom.SyncPresetQueues.NoEnabledTarget"));
            return;
        }

        var roomGroups = plan.Entries
            .GroupBy(e => (e.Facility, e.RoomIndex))
            .ToList();
        const int maxListedRooms = 10;
        var summaryLines = roomGroups
            .Take(maxListedRooms)
            .Select(g => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.ConfirmQueueFormat",
                FormatRoomLabel(g.Key.Facility, g.Key.RoomIndex),
                string.Join(", ", g.Select(e => e.PresetQueue))))
            .ToList();
        if (roomGroups.Count > maxListedRooms)
        {
            summaryLines.Add(LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.ConfirmMoreRooms",
                roomGroups.Count - maxListedRooms));
        }

        var confirmText = LocalizationHelper.GetStringFormat(
            "Infrast.Custom.SyncPresetQueues.Confirm",
            plan.DistinctRoomCount,
            plan.Entries.Count,
            string.Join("\n", summaryLines));
        if (plan.SkippedDynamicCount > 0)
        {
            confirmText += "\n\n" + LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.ConfirmSkippedDynamic",
                plan.SkippedDynamicCount);
        }

        if (MessageBoxHelper.Show(
                confirmText,
                caption,
                MessageBoxButton.OKCancel,
                MessageBoxImage.Information) != MessageBoxResult.OK || !IsQueueIdle)
        {
            return;
        }

        var syncTask = new InfrastTask {
            Mode = Mode.Custom,
            Filename = currentInfrast.Filename,
            RoomList = [.. currentInfrast.RoomList],
            PlanSelect = -1,
            SyncPresetQueues = true,
        };
        await Instances.TaskQueueViewModel.LinkStartWithTasks([syncTask], skipPostActions: true);
    }

    private static string FormatRoomLabel(InfrastRoomType facility, int roomIndex)
    {
        var facilityName = LocalizationHelper.GetString(facility.LocalizationKey());
        if (roomIndex < 0 || CustomInfrastPresetSyncPlan.IsSingleRoomFacility(facility))
        {
            return facilityName;
        }

        return $"{facilityName} {roomIndex + 1:D2}";
    }

    private static string FormatPresetSyncIssue(CustomInfrastPresetSyncPlan.ValidationIssue issue)
    {
        var roomLabel = issue.Facility is { } facility
            ? FormatRoomLabel(facility, issue.RoomIndex)
            : issue.Detail;

        return issue.Kind switch {
            CustomInfrastPresetSyncPlan.IssueKind.InvalidPresetQueue => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.Error.InvalidPresetQueue",
                roomLabel,
                issue.Detail),
            CustomInfrastPresetSyncPlan.IssueKind.CapacityExceeded => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.Error.CapacityExceeded",
                roomLabel,
                issue.PresetQueue,
                issue.ActualCount,
                issue.Capacity),
            CustomInfrastPresetSyncPlan.IssueKind.DuplicateOperator => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.Error.DuplicateOperator",
                roomLabel,
                issue.PresetQueue,
                DataHelper.GetLocalizedCharacterName(issue.Detail) ?? issue.Detail),
            CustomInfrastPresetSyncPlan.IssueKind.EmptyOperator => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.Error.EmptyOperator",
                roomLabel,
                issue.PresetQueue),
            CustomInfrastPresetSyncPlan.IssueKind.RosterConflict => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.Error.RosterConflict",
                roomLabel,
                issue.PresetQueue),
            _ => LocalizationHelper.GetStringFormat(
                "Infrast.Custom.SyncPresetQueues.Error.InvalidStructure",
                issue.Detail),
        };
    }

    private void RefreshCustomInfrastPlanList()
    {
        _customInfrastPlanListDisplay.Clear();
        if (CustomInfrastPlanList.Any(i => i.Period.Count > 0))
        {
            var now = TimeOnly.FromDateTime(DateTime.Now.ToLocalTime());
            var plan = CustomInfrastPlanList.FirstOrDefault(i => i.Period.Any(p => p[0] <= now && now <= p[1]));
            plan ??= CustomInfrastPlanList.FirstOrDefault();
            plan ??= new();
            _defaultItem.Display = LocalizationHelper.GetStringFormat("Infrast.Custom.TimeSchedule", plan.Name ?? "???");
            _customInfrastPlanListDisplay.Add(_defaultItem);
        }

        foreach (var item in CustomInfrastPlanList)
        {
            _customInfrastPlanListDisplay.Add(new GenericCombinedData<int> {
                Display = item.Name,
                Value = item.Index,
            });
        }

        if (_customInfrastPlanListDisplay.Any(i => i.Value == CustomInfrastPlanSelect))
        {
            NotifyOfPropertyChange(nameof(CustomInfrastPlanSelect));
        }
        else
        {
            CustomInfrastPlanSelect = -1;
        }
    }

    /// <summary>
    /// 刷新自定义基建计划第一个时间轮换项显示, 每分钟调用一次
    /// </summary>
    public void RefreshInfrastTimeRotationDisplay()
    {
        if (InfrastMode != Mode.Custom || !CustomInfrastPlanList.Any(i => i.Period.Count > 0) || CustomPlanListDisplay.Count == 0 || CustomPlanListDisplay[0].Value != -1)
        {
            return;
        }

        var now = TimeOnly.FromDateTime(DateTime.Now.ToLocalTime());
        var plan = CustomInfrastPlanList.FirstOrDefault(i => i.Period.Any(p => p[0] <= now && now <= p[1]));
        plan ??= CustomInfrastPlanList.FirstOrDefault();
        plan ??= new();
        _defaultItem.Display = LocalizationHelper.GetStringFormat("Infrast.Custom.TimeSchedule", plan.Name ?? "???");
    }

    /// <summary>
    /// 基建任务完成一次后, 自动切换到下一个; 仅非时间轮换有效
    /// </summary>
    /// <param name="infrast">基建任务</param>
    public static void IncreaseCustomInfrastPlanIndex(InfrastTask? infrast)
    {
        if (infrast is null || infrast.SyncPresetQueues || infrast.Mode != Mode.Custom || infrast.PlanSelect == -1 || infrast.PlanSelect >= infrast.InfrastPlan.Count)
        {
            return;
        }

        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Infrast.Custom.PlanIndexAutoSwitch"), UiLogColor.Message);
        Instances.TaskQueueViewModel.AddLog(infrast.InfrastPlan[infrast.PlanSelect].DescriptionPost);

        ++infrast.PlanSelect;
        if (infrast.PlanSelect >= infrast.InfrastPlan.Count)
        {
            infrast.PlanSelect = 0;
        }
        if (TaskSettingVisibilityInfo.CurrentTask == infrast)
        {
            Instance.NotifyOfPropertyChange(nameof(CustomInfrastPlanSelect));
        }
        OutputCurrentCustomPlanInfo(infrast);
    }

    private static void OutputCurrentCustomPlanInfo(InfrastTask infrast)
    {
        if (infrast.Mode != Mode.Custom || infrast.PlanSelect >= infrast.InfrastPlan.Count)
        {
            return;
        }

        var now = TimeOnly.FromDateTime(DateTime.Now.ToLocalTime());
        CustomInfrastConfig.Plan? plan;
        if (infrast.PlanSelect == -1)
        {
            plan = infrast.InfrastPlan.FirstOrDefault(i => i.Period.Any(p => p[0] <= now && now <= p[1]));
            plan ??= infrast.InfrastPlan.First();
        }
        else
        {
            plan = infrast.InfrastPlan[infrast.PlanSelect];
        }

        Instances.TaskQueueViewModel.AddLog(plan.Name, UiLogColor.Message);
        foreach (var period in plan.Period)
        {
            Instances.TaskQueueViewModel.AddLog($"[ {period[0]:HH:mm} - {period[1]:HH:mm} ]");
        }

        Instances.TaskQueueViewModel.AddLog(plan.Description);
    }

    public override void RefreshUI(BaseTask baseTask)
    {
        if (baseTask is InfrastTask)
        {
            RefreshWeeklySchedule();
            RefreshInfrastRoomList();
            RefreshCustomInfrastPlanList();
            UpdateHasSyncablePresetQueues();
            Refresh();
        }
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    /// <summary>
    /// 刷新构造时缓存的本地化列表文本。
    /// </summary>
    private void RefreshLocalization()
    {
        UsesOfDronesList.RefreshLocalization();
        DefaultInfrastList.RefreshLocalization();
        InfrastModeList.RefreshLocalization();
        FiammettaTargetList.RefreshLocalization();
        OptionalFiammettaTargetList.RefreshLocalization();
        foreach (var item in WeeklyScheduleSource)
        {
            item.RefreshLocalization();
        }

        // 重建显示列表以刷新 _defaultItem 固化的 ｢自动切换（xx）｣ 前缀，选中值由重建逻辑保留
        RefreshCustomInfrastPlanList();
    }

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not InfrastTask infrast)
            {
                return (null, []);
            }

            if (infrast.UseWeeklySchedule && infrast.WeeklySchedule.TryGetValue(Instances.TaskQueueViewModel.CurDayOfWeek, out var isEnabled) && !isEnabled)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Infrast.SkippedWeeklySchedule"), UiLogColor.Info);
                return (null, []);
            }

            IEnumerable<InfrastTask.RoomInfo> rooms =
                infrast.Mode == Mode.Normal ? infrast.RoomList.OrderBy(i => i.Room) : infrast.RoomList;
            var task = new AsstInfrastTask {
                Mode = infrast.Mode,
                Facilitys = [.. rooms.Where(i => i.IsEnabled).Select(i => i.Room.ToString())],
                UsesOfDrones = infrast.UsesOfDrones,
                ContinueTraining = infrast.ContinueTraining,
                DormThreshold = infrast.DormThreshold / 100.0,
                DormFilterNotStationedEnabled = infrast.DormFilterNotStationed,
                AssistantPreferHighRarity = infrast.AssistantPreferHighRarity,
                DormTrustEnabled = infrast.DormTrustEnabled,
                OriginiumShardAutoReplenishment = infrast.OriginiumShardAutoReplenishment,
                ReceptionMessageBoard = infrast.ReceptionMessageBoard,
                ReceptionClueExchange = infrast.ReceptionClueExchange,
                ReceptionSendClue = infrast.SendClue,
                FiammettaTargets = [infrast.FiammettaTarget1, infrast.FiammettaTarget2, infrast.FiammettaTarget3],
                FiammettaRecoveryEnabled = infrast.FiammettaRecoveryEnabled,
                UsePinusSylvestris = infrast.UsePinusSylvestris,
                UsePerceptionInformation = infrast.UsePerceptionInformation,
                UseWorldlyPlight = infrast.UseWorldlyPlight,
                UseAbyssalHunter = infrast.UseAbyssalHunter,
                Filename = infrast.Filename,
                SyncPresetQueues = infrast.SyncPresetQueues,
            };

            if (infrast.Mode != Mode.Custom || infrast.SyncPresetQueues)
            {
            }
            else if (infrast.PlanSelect != -1 && infrast.InfrastPlan.Count <= infrast.PlanSelect)
            {
                throw new InvalidOperationException(LocalizationHelper.GetString("Infrast.Custom.PlanSelectOutOfIndex"));
            }
            else if (infrast.PlanSelect >= 0)
            {
                task.PlanIndex = infrast.PlanSelect;
            }
            else
            {
                var now = TimeOnly.FromDateTime(DateTime.Now.ToLocalTime());
                if (infrast.InfrastPlan.FirstOrDefault(i => i.Period.Any(p => p[0] <= now && now <= p[1])) is { } plan)
                {
                    task.PlanIndex = plan.Index;
                }
                else
                {
                    task.PlanIndex = 0;
                    _logger.Warning("No valid plan found for current time, use PlanIndex 0");
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Infrast.Custom.FileHasPlanNoPeriod"), UiLogColor.Error);
                }
            }

            return taskId switch {
                int id when id > 0 => (Instances.AsstProxy.AsstSetTaskParamsEncoded(id, task), [id]),
                null => FromSingle(Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.Infrast, task)),
                _ => (null, []),
            };
        }
    }
}

public enum InfrastMode
{
    /// <summary>
    /// 普通
    /// </summary>
    Normal,

    /// <summary>
    /// 自定义
    /// </summary>
    Custom = 10000,

    /// <summary>
    /// 轮换
    /// </summary>
    Rotation = 20000,
}
