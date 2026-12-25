// <copyright file="DepotMaintainTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Services;
using MaaWpfGui.Utilities;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.Items;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.Settings;
using ObservableCollections;
using Serilog;
using Stylet;
using static MaaWpfGui.Main.AsstProxy;
using static MaaWpfGui.ViewModels.UserControl.TaskQueue.FightTaskUserControlModel;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public class DepotMaintainTaskUserControlModel : TaskSettingsViewModel, DepotMaintainTaskUserControlModel.ISerialize
{
    private readonly ILogger _logger = Log.ForContext<DepotMaintainTaskUserControlModel>();
    private readonly GrowlHelper.WindowTarget? _growlTarget;

    /// <summary>
    /// 本轮已序列化（参与过计划评估）的库存保持任务。
    /// 任何仓库识别（本任务前置识别或队列中独立的数据更新任务）完成后对其未下发计划复查缓存翻转，每任务只复查一次；
    /// 新一轮运行重复登记幂等，任务从队列移除后的残留引用因无后续回调无副作用。
    /// </summary>
    private static readonly HashSet<DepotMaintainTask> _serializedDepotMaintainTasks = [];

    static DepotMaintainTaskUserControlModel()
    {
        Instance = new();
    }

    public DepotMaintainTaskUserControlModel()
        : this(attachGlobalEvents: true)
    {
    }

    /// <summary>
    /// Initializes a new instance of the <see cref="DepotMaintainTaskUserControlModel"/> class.
    /// </summary>
    /// <param name="attachGlobalEvents">是否订阅全局事件（core 任务回调、仓库识别、关卡数据变化）。
    /// 默认单例构造传 true；短生命周期派生 Model（如教程沙盒）传 false 以隔离真实任务事件与静态引用。</param>
    /// <param name="growlTarget">显示任务提示的窗口。省略时使用主窗口。</param>
    protected DepotMaintainTaskUserControlModel(bool attachGlobalEvents, GrowlHelper.WindowTarget? growlTarget = null)
        : base(attachGlobalEvents)
    {
        _growlTarget = growlTarget;
        PlanList.CollectionChanged += PlanList_CollectionChanged;

        if (attachGlobalEvents)
        {
            // 仓库数据变化时刷新计划显示（当前库存数量）
            if (DepotResultSource is { } depotResult)
            {
                depotResult.CollectionChanged += (in NotifyCollectionChangedEventArgs<ToolboxViewModel.DepotResultDate> _) => {
                    NotifyOfPropertyChange(nameof(PlanInfo));
                };
            }

            // 任务开始时用最新库存重算该 plan 的缺口；任务正常结束但未达标时记录临期药耗尽证明
            Instances.AsstProxy.OnTaskStatusChanged += OnTaskStatusChanged;

            // 关卡数据（本地缓存或 OTA）重载后刷新活动预设列表；触发可能在非 UI 线程，异步投递回 UI 线程
            Instances.StageManager.StageDataChanged += (_, _) => _ = Execute.OnUIThreadAsync(RefreshActivityPresetList);

            // 转发理智作战的活动剩余时间提示；本类型为单例，订阅后无需退订
            FightTaskUserControlModel.Instance.PropertyChanged += ForwardFightActivityChanged;
        }

        RefreshActivityPresetList();
    }

    private void ForwardFightActivityChanged(object? sender, PropertyChangedEventArgs e)
    {
        switch (e.PropertyName)
        {
            case nameof(FightTaskUserControlModel.ActivityExpireIn2Days):
                NotifyOfPropertyChange(nameof(ActivityExpireIn2Days));
                break;
            case nameof(FightTaskUserControlModel.ActivityInfo):
                NotifyOfPropertyChange(nameof(ActivityInfo));
                break;
        }
    }

    public void OnLanguageChanged()
    {
        PresetList.RefreshLocalization();
        RefreshActivityPresetList();
        if (GetCurrentTaskConfigOrNull<DepotMaintainTask>() is null)
        {
            return;
        }

        using var refresh = new UiRefreshingScope(this);
        RefreshStageList();
        foreach (var plan in PlanList)
        {
            plan.DropName = ResolvePlanDropName(plan.DropId);
            plan.RefreshTitle();
        }
    }

    private string ResolvePlanDropName(string dropId)
    {
        if (DropsList.FirstOrDefault(item => item.Value == dropId) is { } item)
        {
            return item.Display;
        }

        if (ItemListHelper.ArkItems.Count == 0 && !string.IsNullOrEmpty(dropId))
        {
            return dropId;
        }

        return LocalizationHelper.GetString("Common.NotSelected");
    }

    private void OnTaskStatusChanged(int taskId, TaskItemStatus status)
    {
        if (taskId <= 0)
        {
            return;
        }

        // 任意仓库识别（库存保持自身前置的或独立的数据更新任务）完成后，复查被跳过计划是否出现 ｢预检充足、实际不足｣ 的翻转
        if (status == TaskItemStatus.Completed &&
            Instances.AsstProxy.TasksStatus.TryGetValue(taskId, out var taskInfo) && taskInfo.Type == TaskType.Depot)
        {
            ReviewSkippedPlansAfterDepotSync();
        }

        var task = ConfigFactory.CurrentConfig.TaskQueue.OfType<DepotMaintainTask>().FirstOrDefault(t => t.PlanList.Any(p => p.TaskId == taskId));
        if (task == null || task.PlanList.FirstOrDefault(plan => plan.TaskId == taskId) is not { } plan)
        {
            return;
        }

        if (string.IsNullOrEmpty(plan.DropId) || plan.DropCount <= 0)
        {
            return;
        }

        if (status == TaskItemStatus.Completed)
        {
            // 库存任务无次数上限，未达库存目标即正常结束说明理智打不动了，记录其可吃的临期药已吃完
            UpdateProvenExhaustedMedicineDays(GetMedicineExpireDays(task), plan.DropId, plan.DropCount);
            return;
        }

        if (status != TaskItemStatus.InProgress)
        {
            return;
        }

        // 复用 FightSettings 的公共方法，用最新库存重算缺口
        var stage = GetFightStage([plan.Stage]);
        if (!string.IsNullOrEmpty(stage))
        {
            var fight = new AsstFightTask() {
                Stage = Instances.StageManager.NormalizeStage(stage),
                Medicine = task.UseMedicine && plan.UseMedicine ? plan.MedicineCount : 0,
                Stone = task.UseStone && plan.UseStone ? plan.StoneCount : 0,
                MedicineExpireDays = GetMedicineExpireDays(task),
                Series = task.UseAutoSeries ? 0 : 1,
                MaxTimes = int.MaxValue,
                ReportToPenguin = SettingsViewModel.ThirdPartyServiceSettings.EnablePenguin,
                ReportToYituliu = SettingsViewModel.ThirdPartyServiceSettings.EnableYituliu,
                PenguinId = SettingsViewModel.ThirdPartyServiceSettings.PenguinId,
                ServerType = Instances.SettingsViewModel.ServerType,
                ClientType = SettingsViewModel.GameSettings.ClientType,
            };
            RefreshFightTaskDrops(taskId, plan.DropId, plan.DropCount,
                $"{task.PlanList.IndexOf(plan) + 1}",
                fight,
                task.CountDualChipAsChipPack);
        }
    }

    /// <summary>
    /// 仓库识别完成后复查本轮被预检跳过（未下发）的计划：
    /// 预检基于识别前的缓存，若识别纠正后出现 ｢预检充足、实际不足｣ 的向下翻转，逐条提示，避免静默漏刷一轮。
    /// 与预检同口径：配置无效或当日不可执行的计划不提示；仅执行第一个不足计划时，只提示第一个翻转的计划。
    /// 触发源不限于库存保持自身的前置识别，队列中独立数据更新任务的识别同样触发。
    /// </summary>
    private static void ReviewSkippedPlansAfterDepotSync()
    {
        foreach (var task in _serializedDepotMaintainTasks.ToList())
        {
            _serializedDepotMaintainTasks.Remove(task);

            // 没有任何库存数据时无从判断翻转，按 0 计会误报计划不足
            if (Instances.ToolboxViewModel?.GetDepotSnapshot() is not { } depotList)
            {
                continue;
            }

            // SortByProgress 开启时按下发口径（达成率升序）挑选提示对象，与实际执行顺序一致
            var plans = task.PlanList.Select((plan, index) => (plan, index));
            if (task.SortByProgress)
            {
                plans = plans.OrderBy(p => PlanProgress(p.plan, depotList, task.CountDualChipAsChipPack));
            }

            foreach (var (plan, index) in plans)
            {
                if (plan.TaskId > 0 || string.IsNullOrEmpty(plan.DropId) || plan.DropCount <= 0 ||
                    !Instances.StageManager.IsStageOpen(plan.Stage, Instances.TaskQueueViewModel.CurDayOfWeek))
                {
                    continue;
                }

                var currentCount = depotList.TryGetValue(plan.DropId, out var value) ? value : 0;
                if (task.CountDualChipAsChipPack)
                {
                    currentCount += GetDualChipConversion(plan.DropId, depotList);
                }

                if (plan.DropCount - currentCount <= 0)
                {
                    continue;
                }

                var dropName = ItemListHelper.GetItemName(plan.DropId) ?? plan.DropId;
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanCacheStaleSkipped", (index + 1).ToString(), dropName, currentCount.ToString("N0"), plan.DropCount.ToString("N0")),
                    UiLogColor.Warning);
                if (task.OnlyFirstInsufficientPlan)
                {
                    break;
                }
            }
        }
    }

    public static DepotMaintainTaskUserControlModel Instance { get; }

    public bool UpdateDepot
    {
        get => GetTaskConfig<DepotMaintainTask>().UpdateDepot;
        set => SetTaskConfig<DepotMaintainTask>(t => t.UpdateDepot == value, t => t.UpdateDepot = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 活动期间跳过整个库存保持任务。
    /// </summary>
    public bool SkipDuringActivity
    {
        get => GetTaskConfig<DepotMaintainTask>().SkipDuringActivity;
        set => SetTaskConfig<DepotMaintainTask>(t => t.SkipDuringActivity == value, t => t.SkipDuringActivity = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 资源全开放期间跳过整个库存保持任务。
    /// </summary>
    public bool SkipDuringResourceCollection
    {
        get => GetTaskConfig<DepotMaintainTask>().SkipDuringResourceCollection;
        set => SetTaskConfig<DepotMaintainTask>(t => t.SkipDuringResourceCollection == value, t => t.SkipDuringResourceCollection = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 仅下发第一个库存不足且当日可执行的计划，其补满后由下次运行继续后续计划。
    /// </summary>
    public bool OnlyFirstInsufficientPlan
    {
        get => GetTaskConfig<DepotMaintainTask>().OnlyFirstInsufficientPlan;
        set => SetTaskConfig<DepotMaintainTask>(t => t.OnlyFirstInsufficientPlan == value, t => t.OnlyFirstInsufficientPlan = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 序列化时按库存达成率（当前÷目标，升序）临时排序下发计划。
    /// 默认关闭（按列表顺序执行）；开启后缺口比例最大的计划优先获得理智，配置中的列表顺序保持不变。
    /// </summary>
    public bool SortByProgress
    {
        get => GetTaskConfig<DepotMaintainTask>().SortByProgress;
        set => SetTaskConfig<DepotMaintainTask>(t => t.SortByProgress == value, t => t.SortByProgress = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 统计芯片组库存时把对应双芯片按合成配方折算计入。
    /// 默认关闭；开启后计划摘要以 ｢原始 (+折算)｣ 形式显示，达标判定与缺口计算使用折算后数量。
    /// </summary>
    public bool CountDualChipAsChipPack
    {
        get => GetTaskConfig<DepotMaintainTask>().CountDualChipAsChipPack;
        set => SetTaskConfig<DepotMaintainTask>(t => t.CountDualChipAsChipPack == value, t => t.CountDualChipAsChipPack = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 使用 AUTO 代理倍率（Series = 0）。
    /// 默认关闭（按 1 倍刷取）；开启后单次进入可能因高倍率超过目标库存上限。
    /// </summary>
    public bool UseAutoSeries
    {
        get => GetTaskConfig<DepotMaintainTask>().UseAutoSeries;
        set => SetTaskConfig<DepotMaintainTask>(t => t.UseAutoSeries == value, t => t.UseAutoSeries = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 启用 ｢使用药剂｣ 勾选框。
    /// 默认开启；关闭后各 Plan 不显示药剂行，序列化时强制传 0。
    /// </summary>
    public bool UseMedicine
    {
        get => GetTaskConfig<DepotMaintainTask>().UseMedicine;
        set => SetTaskConfig<DepotMaintainTask>(t => t.UseMedicine == value, t => t.UseMedicine = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 启用 ｢使用源石｣ 勾选框。
    /// 默认开启；关闭后各 Plan 不显示源石行，序列化时强制传 0。
    /// </summary>
    public bool UseStone
    {
        get => GetTaskConfig<DepotMaintainTask>().UseStone;
        set => SetTaskConfig<DepotMaintainTask>(t => t.UseStone == value, t => t.UseStone = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 使用 48 小时内过期的理智药。
    /// 默认关闭；开启后所有 Plan 均使用临期药（固定 2 天阈值）。
    /// </summary>
    public bool UseExpiringMedicine
    {
        get => GetTaskConfig<DepotMaintainTask>().UseExpiringMedicine;
        set => SetTaskConfig<DepotMaintainTask>(t => t.UseExpiringMedicine == value, t => t.UseExpiringMedicine = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 活动结束前 48 小时内使用当周过期的理智药。
    /// 默认关闭；开启后当前活动剩余不足 2 天时，所有 Plan 的临期药天数延长到本周结束（与 <see cref="UseExpiringMedicine"/> 取较大值）。
    /// </summary>
    public bool UseExpireMedicineForActivity
    {
        get => GetTaskConfig<DepotMaintainTask>().UseExpireMedicineForActivity;
        set => SetTaskConfig<DepotMaintainTask>(t => t.UseExpireMedicineForActivity == value, t => t.UseExpireMedicineForActivity = value);
    }

    /// <summary>
    /// 计算库存保持各计划下发的临期药天数，取固定 2 天与活动临期药天数的较大值。
    /// </summary>
    /// <param name="task">库存保持任务配置。</param>
    /// <returns>临期药天数，均未启用时为 0。</returns>
    public static int GetMedicineExpireDays(DepotMaintainTask task)
    {
        return Math.Max(
            task.UseExpiringMedicine ? DepotMaintainTask.ExpiringMedicineDays : 0,
            task.UseExpireMedicineForActivity ? GetActivityExpireMedicineDays() : 0);
    }

    public virtual ObservableCollection<CombinedData> DropsList => FightTaskUserControlModel.Instance.DropsList;

    public virtual bool ActivityExpireIn2Days => FightTaskUserControlModel.Instance.ActivityExpireIn2Days;

    public virtual string ActivityInfo => FightTaskUserControlModel.Instance.ActivityInfo;

    public ObservableCollection<DepotPlanItemViewModel> PlanList { get; private set => SetAndNotify(ref field, value); } = [];

    public void AddPlan()
    {
        PlanList.Add(new(this) { Index = PlanList.Count, });
    }

    public void RemovePlan(DepotPlanItemViewModel plan)
    {
        PlanList.Remove(plan);
    }

    public void ClearPlans()
    {
        if (PlanList.Count == 0)
        {
            return;
        }

        var result = MessageBoxHelper.Show(
            LocalizationHelper.GetString("TaskQueue.DepotMaintain.ClearPlansConfirm"),
            LocalizationHelper.GetString("Common.Warning"),
            MessageBoxButton.YesNo,
            MessageBoxImage.Warning);
        if (result != MessageBoxResult.Yes)
        {
            return;
        }

        PlanList.Clear();
    }

    /// <summary>
    /// 预设列表。
    /// </summary>
    public LocalizedObservableList<string> PresetList { get; } = new(
        ("Chip1", "TaskQueue.DepotMaintain.PresetChip1"),
        ("Chip2", "TaskQueue.DepotMaintain.PresetChip2"),
        ("CE", "TaskQueue.DepotMaintain.PresetLmd"),
        ("AP", "TaskQueue.DepotMaintain.PresetCertificate"),
        ("CA", "TaskQueue.DepotMaintain.PresetSkillSummary"));

    /// <summary>
    /// 预设数据：预设 key → [(关卡, 掉落物 itemId 列表, 默认目标数量), ...]。
    /// </summary>
    internal static readonly Dictionary<string, (string Stage, string[] Drops, int DefaultCount)[]> PresetData = new() {
        ["Chip1"] = [
            ("PR-A-1", ["3261", "3231"], 20),  // 医疗芯片、重装芯片
            ("PR-B-1", ["3251", "3241"], 20),  // 术师芯片、狙击芯片
            ("PR-C-1", ["3211", "3271"], 20),  // 先锋芯片、辅助芯片
            ("PR-D-1", ["3221", "3281"], 20),  // 近卫芯片、特种芯片
        ],
        ["Chip2"] = [
            ("PR-A-2", ["3262", "3232"], 32),  // 医疗芯片组、重装芯片组
            ("PR-B-2", ["3252", "3242"], 32),  // 术师芯片组、狙击芯片组
            ("PR-C-2", ["3212", "3272"], 32),  // 先锋芯片组、辅助芯片组
            ("PR-D-2", ["3222", "3282"], 32),  // 近卫芯片组、特种芯片组
        ],
        ["CE"] = [("CE", ["4001"], 5000000)],       // 龙门币
        ["AP"] = [("AP", ["4006"], 8000)],          // 采购凭证（红票）
        ["CA"] = [("CA", ["3303"], 400)],           // 技巧概要·卷3
    };

    /// <summary>
    /// 活动预设默认目标数量，导入后按个人兑换计划调整。
    /// </summary>
    private const int ActivityPresetDefaultCount = 200;

    /// <summary>
    /// 当前进行中活动的预设列表（Display 为活动名，Value 为 <see cref="StageManager.ActivityList"/> 的 key），
    /// 随关卡数据重载刷新；无进行中活动时为空，菜单隐藏活动分组。
    /// </summary>
    public ObservableCollection<GenericCombinedData<string>> ActivityPresetList { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// 刷新活动预设列表：筛当前进行中的活动，且至少含一个非搓玉关且掉落为已知物品的关卡（省略 Drop、文案型 Drop 或搓玉效率关均不生成计划）。
    /// </summary>
    private void RefreshActivityPresetList()
    {
        var time = DateTimeOffset.Now;
        var list = Instances.StageManager.ActivityList
            .Where(a => a.Value.Info.StartTimeUtc <= time && time <= a.Value.Info.ExpireTimeUtc)
            .Where(a => a.Value.StageList.Any(s => s.OrundumEfficiency is not > 0 && !string.IsNullOrEmpty(s.Drop) && ItemListHelper.ArkItems.ContainsKey(s.Drop)))
            .Select(a => new GenericCombinedData<string>(string.IsNullOrEmpty(a.Value.Info.StageName) ? a.Key : a.Value.Info.StageName, a.Key))
            .ToList();
        ActivityPresetList = [.. list];
    }

    /// <summary>
    /// 导入指定进行中活动的预设：为非搓玉关且掉落为已知物品的关卡一对一生成计划，目标数量为统一默认值。
    /// </summary>
    /// <param name="activityKey"><see cref="StageManager.ActivityList"/> 的活动 key。</param>
    public void AddActivityPresetPlan(string activityKey)
    {
        var activityList = Instances.StageManager.ActivityList;
        if (!activityList.TryGetValue(activityKey, out var activity))
        {
            return;
        }

        var plans = activity.StageList
            .Where(s => s.OrundumEfficiency is not > 0 && !string.IsNullOrEmpty(s.Drop) && ItemListHelper.ArkItems.ContainsKey(s.Drop))
            .Select(s => (s.Value, DropId: s.Drop!, Count: ActivityPresetDefaultCount));
        AppendPlans(plans);

        // 快捷导入不干预运行语义， ｢活动期间跳过｣ 开启时仅提示，导入的计划在活动期间不会执行
        if (GetTaskConfig<DepotMaintainTask>().SkipDuringActivity)
        {
            GrowlHelper.Warning(LocalizationHelper.GetString("TaskQueue.DepotMaintain.PresetActivitySkipConflict"), _growlTarget);
        }
    }

    public void AddPresetPlan(string presetValue)
    {
        if (PresetData.TryGetValue(presetValue, out var stages))
        {
            AppendPlans(stages.SelectMany(t => t.Drops.Select(dropId => (t.Stage, DropId: dropId, Count: t.DefaultCount))));
            return;
        }

        // 静态预设未命中时按活动预设分发（预设菜单的统一入口）
        AddActivityPresetPlan(presetValue);
    }

    /// <summary>
    /// 批量追加计划并同步配置。
    /// </summary>
    /// <param name="plans">(关卡, 材料 id, 目标数量) 序列。</param>
    private void AppendPlans(IEnumerable<(string Stage, string DropId, int Count)> plans)
    {
        var list = PlanList.ToList();
        foreach (var (stage, dropId, count) in plans)
        {
            var dropName = ItemListHelper.GetItemName(dropId) ?? LocalizationHelper.GetString("Common.NotSelected");
            var plan = new DepotPlanItemViewModel(this, stage, dropId, dropName, count);
            plan.PropertyChanged += PlanItem_PropertyChanged;
            list.Add(plan);
        }

        PlanList = new(list);
        PlanList.CollectionChanged += PlanList_CollectionChanged;

        // new(list) 的 Reset 发生在构造阶段，此时 CollectionChanged 尚未挂载，需手动重排一次
        ReindexPlans();
        SyncPlanListToTaskConfig();
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    /// <summary>
    /// 预设下拉打开时重估活动时间窗口：活动开始/结束时刻不触发关卡数据事件，以打开时刻的墙钟重查一次。
    /// </summary>
    /// <param name="sender">事件发送者。</param>
    /// <param name="e">可见性变化参数。</param>
    [UsedImplicitly]
    public void PresetDropDownVisibilityChanged(object sender, DependencyPropertyChangedEventArgs e)
    {
        if (e.NewValue is true)
        {
            RefreshActivityPresetList();
        }
    }

    /// <summary>
    /// Menu 的 MenuItem.Click 事件处理，从点击的菜单项 DataContext 提取预设 Value。
    /// </summary>
    /// <param name="sender">事件发送者。</param>
    /// <param name="e">路由事件参数。</param>
    [UsedImplicitly]
    public void PresetMenuClick(object sender, RoutedEventArgs e)
    {
        if (e.OriginalSource is MenuItem { DataContext: GenericCombinedData<string> item })
        {
            AddPresetPlan(item.Value);
        }
    }

    public bool IsStageManually
    {
        get => GetTaskConfig<DepotMaintainTask>().IsStageManually;
        set {
            bool ret = SetTaskConfig<DepotMaintainTask>(t => t.IsStageManually == value, t => t.IsStageManually = value);
            if (ret && !value)
            {
                var stageList = Instances.StageManager.GetStageList().Where(p => p.Value != AnnihilationName).ToList();
                for (int i = 0; i < PlanList.Count; i++)
                {
                    var normalized = Instances.StageManager.NormalizeStage(PlanList[i].Stage);
                    PlanList[i].Stage = stageList.Any(p => p.Value == normalized) ? normalized : string.Empty;
                }

                // 同步原地移除手动输入期间补入 StageListSource 的非下拉残留项，避免切回下拉框后仍可选中
                for (int i = StageListSource.Count - 1; i >= 0; i--)
                {
                    if (!stageList.Any(p => p.Value == StageListSource[i].Value))
                    {
                        StageListSource.RemoveAt(i);
                    }
                }
            }
        }
    }

    /// <summary>
    /// Gets or private sets a value indicating whether 关卡列表。
    /// </summary>
    public ObservableCollection<StageSourceItem> StageListSource { get; private set => SetAndNotify(ref field, value); } = [];

    [PropertyDependsOn(typeof(GuiSettingsUserControlModel), nameof(GuiSettingsUserControlModel.Language))]
    [PropertyDependsOn(nameof(CountDualChipAsChipPack))]
    public string PlanInfo => string.Join("\n", PlanList.Select((t, i) => $"{i + 1}: {StageListSource.FirstOrDefault(i => i.Value == t.Stage)?.Display ?? t.Stage} - {t.DropName} {GetInventoryCountDisplay(t.DropId)}/{t.DropCount.FormatNumber(false)}"));

    /// <summary>
    /// Gets 库存显示数据源（仓库识别缓存）。默认取全局仓库识别结果；
    /// 短生命周期派生 Model（如教程沙盒）可覆写指向自建集合，隔离真实账号仓库数据。
    /// </summary>
    protected virtual ObservableList<ToolboxViewModel.DepotResultDate>? DepotResultSource => Instances.ToolboxViewModel?.DepotResult;

    /// <summary>
    /// 获取指定掉落物当前库存数量，无数据时返回 "--"。
    /// </summary>
    private string GetCurrentInventoryCount(string dropId)
    {
        if (string.IsNullOrEmpty(dropId))
        {
            return "--";
        }

        var depot = DepotResultSource;
        if (depot == null || depot.Count == 0)
        {
            return "--";
        }

        var item = depot.FirstOrDefault(i => i.Id == dropId);
        return item?.Count >= 0 ? item.Count.ToString() : "--";
    }

    /// <summary>
    /// 获取计划摘要行的现有库存显示文本：开启双芯片折算且有折算量时为 ｢原始 (+折算)｣，否则为原始值。
    /// </summary>
    private string GetInventoryCountDisplay(string dropId)
    {
        var raw = GetCurrentInventoryCount(dropId).FormatNumber(false);
        if (raw == "--" || !CountDualChipAsChipPack)
        {
            return raw;
        }

        var depot = DepotResultSource;
        if (depot == null || depot.Count == 0)
        {
            return raw;
        }

        var depotList = depot.Where(item => item.Count >= 0).ToDictionary(item => item.Id, item => item.Count);
        var conversion = GetDualChipConversion(dropId, depotList);
        return conversion > 0 ? $"{raw} (+{conversion.FormatNumber(false)})" : raw;
    }

    /// <summary>
    /// 计算芯片组按双芯片配方折算的库存增量，即仓库中以 dropId 为材料的双芯片数量 × 配方消耗数之和，
    /// 当前数据每个双芯片折算为 2 个芯片组。非芯片组或双芯片无库存时为 0。
    /// </summary>
    /// <param name="dropId">计划目标物品 id。</param>
    /// <param name="depotList">识别缓存的库存数量表。</param>
    /// <returns>折算增量。</returns>
    public static int GetDualChipConversion(string dropId, IReadOnlyDictionary<string, int> depotList)
    {
        var conversion = 0;
        foreach (var (productId, materialCount) in ItemListHelper.GetFormulaProducts(dropId))
        {
            if (!IsDualChip(productId))
            {
                continue;
            }

            if (depotList.TryGetValue(productId, out var count))
            {
                conversion += count * materialCount;
            }
        }

        return conversion;
    }

    /// <summary>
    /// 判断物品是否为双芯片，依据是配方含芯片助剂（32001）。
    /// </summary>
    /// <param name="itemId">物品 id。</param>
    /// <returns>是双芯片时为 true。</returns>
    private static bool IsDualChip(string itemId)
    {
        return ItemListHelper.ArkItems.TryGetValue(itemId, out var item)
            && item.Formula?.ContainsKey("32001") == true;
    }

    /// <summary>
    /// 计算计划的库存达成率（当前÷目标），供 <see cref="SortByProgress"/> 排序。
    /// 无效计划（未选材料或目标为 0）排最后；未识别过的材料按 0 计，与预检口径一致，缺口最大优先。
    /// </summary>
    /// <param name="plan">计划。</param>
    /// <param name="depotList">识别缓存的库存数量表。</param>
    /// <param name="countDualChipAsChipPack">是否将双芯片按合成配方折算计入当前数量。</param>
    /// <returns>达成率，0 起步；无效计划返回 <see cref="double.MaxValue"/>。</returns>
    private static double PlanProgress(DepotMaintainTask.Plan plan, IReadOnlyDictionary<string, int> depotList, bool countDualChipAsChipPack)
    {
        if (string.IsNullOrEmpty(plan.DropId) || plan.DropCount <= 0)
        {
            return double.MaxValue;
        }

        var currentCount = depotList.TryGetValue(plan.DropId, out var value) ? value : 0;
        if (countDualChipAsChipPack)
        {
            currentCount += GetDualChipConversion(plan.DropId, depotList);
        }

        return (double)currentCount / plan.DropCount;
    }

    /// <summary>
    /// 更新关卡列表。
    /// 使用手动输入时，只更新关卡列表，不更新关卡选择
    /// 使用隐藏当日不开放时，更新关卡列表，关卡选择为未开放的关卡时清空
    /// 使用备选关卡时，更新关卡列表，关卡选择为未开放的关卡时在关卡列表中添加对应未开放关卡，避免清空导致进入上次关卡
    /// 啥都不选时，更新关卡列表，关卡选择为未开放的关卡时在关卡列表中添加对应未开放关卡，避免清空导致进入上次关卡
    /// 除手动输入外所有情况下，如果剩余理智为未开放的关卡，会被清空
    /// </summary>
    /// <returns>更新任务列表的Task</returns>
    // FIXME：被注入对象只能在 private 函数内使用，只有 Model 显示之后才会被注入。如果 Model 还没有触发 OnInitialActivate 时调用此函数，会导致空引用异常。
    // 这个函数被声明为 public，意味着它可能会在注入对象前被调用。
    public Task UpdateStageList()
    {
        return Execute.OnUIThreadAsync(async () => {
            using var log = new LogScope(_logger);
            await TaskQueueViewModel.TaskQueueSerializingLock.WaitAsync();

            RefreshStageList();
            TaskQueueViewModel.TaskQueueSerializingLock.Release();
        });
    }

    private void RefreshStageList()
    {
        if (GetCurrentTaskConfigOrNull<DepotMaintainTask>() is not { } current)
        {
            return;
        }

        using var refresh = new UiRefreshingScope(this);
        var stageList = Instances.StageManager.GetStageList().Where(i => i.Value != AnnihilationName).ToList();
        var listCurrent = current.PlanList.ToList();

        var listSource = stageList.Select(i => new StageSourceItem() { Display = i.Display, Value = i.Value, IsVisible = true, IsOpen = Instances.StageManager.GetStageList().FirstOrDefault(p => p.Value == i.Value)?.IsStageOpen(Instances.TaskQueueViewModel.CurDayOfWeek) ?? true }).ToList();

        // 补过期关卡进来
        foreach (var item in listCurrent.Where(i => !listSource.Any(p => p.Value == i.Stage)))
        {
            listSource.Add(new StageSourceItem() { Display = item.Stage, Value = item.Stage, IsOpen = false, IsVisible = true });
        }
        StageListSource = [.. listSource];
        foreach (var (plan, currentPlan) in PlanList.Zip(listCurrent))
        {
            plan.Stage = currentPlan.Stage; // StageListSource更新后, 恢复StagePlan
        }
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public void CollapseAll()
    {
        foreach (var plan in PlanList)
        {
            plan.IsExpanded = false;
        }
    }

    public override void RefreshUI(BaseTask baseTask)
    {
        if (baseTask is not DepotMaintainTask task)
        {
            return;
        }

        using var refresh = new UiRefreshingScope(this);
        var list = new List<DepotPlanItemViewModel>();
        int index = 0;
        foreach (var plan in task.PlanList)
        {
            // 根据 DropId 从掉落列表恢复 DropName，避免初始化显示为"不选择"
            var dropName = ResolvePlanDropName(plan.DropId);

            var uiPlan = new DepotPlanItemViewModel(this, plan.Stage, plan.DropId, dropName, plan.DropCount, plan.UseMedicine, plan.MedicineCount, plan.UseStone, plan.StoneCount, plan.TaskId) {
                Index = index,
            };
            list.Add(uiPlan);
            uiPlan.PropertyChanged += PlanItem_PropertyChanged;
            ++index;
        }
        foreach (var plan in PlanList)
        {
            plan.PropertyChanged -= PlanItem_PropertyChanged;
        }
        PlanList = [.. list];
        PlanList.CollectionChanged += PlanList_CollectionChanged;
        NotifyOfPropertyChange(nameof(PlanInfo));
        RefreshStageList();
        Refresh();
    }

    private void PlanItem_PropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (!IsRefreshingUI)
        {
            if (e.PropertyName is not nameof(DepotPlanItemViewModel.IsExpanded) and not nameof(DepotPlanItemViewModel.Title) and not nameof(DepotPlanItemViewModel.Index) && sender is DepotPlanItemViewModel plan)
            {
                var list = GetTaskConfig<DepotMaintainTask>().PlanList.ToList();
                if (plan.Index < 0 || plan.Index >= list.Count)
                {
                    _logger.Warning("PlanItem_PropertyChanged: index {Index} out of range (Count={Count}), skip and resync", plan.Index, list.Count);
                    SyncPlanListToTaskConfig();
                }
                else
                {
                    list[plan.Index] = new DepotMaintainTask.Plan(plan.Stage, plan.DropId, plan.DropCount, plan.UseMedicine, plan.MedicineCount, plan.UseStone, plan.StoneCount, plan.TaskId);
                    SetTaskConfig<DepotMaintainTask>(t => t.PlanList.SequenceEqual(list), t => t.PlanList = list);
                }
            }
        }
        if (e.PropertyName is nameof(DepotPlanItemViewModel.Title))
        {
            NotifyOfPropertyChange(nameof(PlanInfo));
        }
    }

    private void PlanList_CollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        NotifyOfPropertyChange(nameof(PlanInfo));
        if (e.Action is NotifyCollectionChangedAction.Remove or NotifyCollectionChangedAction.Replace)
        {
            e.OldItems?.OfType<DepotPlanItemViewModel>().ToList().ForEach(plan => {
                plan.PropertyChanged -= PlanItem_PropertyChanged;
            });
        }
        if (e.Action is NotifyCollectionChangedAction.Add or NotifyCollectionChangedAction.Replace)
        {
            e.NewItems?.OfType<DepotPlanItemViewModel>().ToList().ForEach(plan => {
                plan.PropertyChanged += PlanItem_PropertyChanged;
            });
        }
        ReindexPlans();
        SyncPlanListToTaskConfig();
    }

    /// <summary>
    /// 按当前 <see cref="PlanList"/> 顺序重排每项 <see cref="DepotPlanItemViewModel.Index"/>。
    /// Title 依赖 Index，Fody 已在 Index setter 织入 Title 的通知，赋值即自动刷新显示。
    /// </summary>
    private void ReindexPlans()
    {
        foreach (var (plan, index) in PlanList.Select((plan, index) => (plan, index)))
        {
            plan.Index = index;
        }
    }

    /// <summary>
    /// 将 <see cref="PlanList"/> 同步回 <see cref="DepotMaintainTask.PlanList"/>。
    /// 供 <see cref="PlanList_CollectionChanged"/>、<see cref="ClearPlans"/>、<see cref="AddPresetPlan"/>
    /// 等挂起 CollectionChanged 的批量操作复用，替代已删除的 SavePlan。
    /// </summary>
    private void SyncPlanListToTaskConfig()
    {
        var list = PlanList.Select(plan => new DepotMaintainTask.Plan(plan.Stage, plan.DropId, plan.DropCount, plan.UseMedicine, plan.MedicineCount, plan.UseStone, plan.StoneCount, plan.TaskId)).ToList();
        SetTaskConfig<DepotMaintainTask>(t => t.PlanList.SequenceEqual(list), t => t.PlanList = list);
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not DepotMaintainTask depot || taskId > 0)
            {
                return (null, []);
            }

            // 活动期间跳过：当有 SideStory 活动进行中时跳过整个库存保持任务
            if (depot.SkipDuringActivity && Instances.StageManager.IsActivityOpen())
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.DepotMaintain.PlanSkippedActivity"), UiLogColor.Info);
                return (null, []);
            }

            // 资源全开放期间跳过：当资源全开放活动进行中时跳过整个库存保持任务
            if (depot.SkipDuringResourceCollection && Instances.StageManager.IsResourceCollectionOpen())
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.DepotMaintain.PlanSkippedResourceCollection"), UiLogColor.Info);
                return (null, []);
            }

            var taskIds = new List<int>();

            // 任务开始前更新库存数据：先追加仓库识别任务，刷新库存后再执行计划
            // 每个 plan 开始时会通过 OnTaskStatusChanged 用最新库存重算缺口
            if (depot.UpdateDepot)
            {
                var (result, depotTaskId) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.Depot, (AsstTaskType.Depot, null));
                if (!result)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.DepotMaintain.PlanUpdateDepotFailed"), UiLogColor.Error);
                    return (false, []);
                }
                Instances.ToolboxViewModel.MarkDepotRecognitionSyncTimeForReset(depotTaskId);
                taskIds.Add(depotTaskId);
            }

            // 空计划且未追加前置仓库识别时整任务没有 core 任务，须说明跳过原因；计划非空时各 plan 已有逐条日志
            if (depot.PlanList.Count == 0 && !depot.UpdateDepot)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.DepotMaintain.PlanNoPlan"), UiLogColor.Error);
                return (null, []);
            }

            Instances.TaskQueueViewModel.AddLogSection(depot.NameOrTaskType);

            // 登记本轮参与评估，任意识别完成后复查未下发计划的缓存翻转（含 UpdateDepot=false 的场景）
            _ = _serializedDepotMaintainTasks.Add(depot);

            // 预检空缓存按 0 计（各计划开始时会用最新库存重算缺口并拦截无数据场景），
            // UpdateDepot 开启时的首轮识别正是靠这个行为把计划照常下发后由重算纠正
            var depotList = Instances.ToolboxViewModel?.GetDepotSnapshot() ?? [];

            // 按达成率排序时仅调整下发顺序（升序，缺口比例最大优先），配置中的列表顺序不变；写回 TaskId 与日志序号仍用原列表索引，与 UI 列表对应
            var order = Enumerable.Range(0, depot.PlanList.Count).ToList();
            if (depot.SortByProgress && depot.PlanList.Count > 1)
            {
                order = [.. order.OrderBy(i => PlanProgress(depot.PlanList[i], depotList, depot.CountDualChipAsChipPack))];
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.DepotMaintain.PlanSortedByProgress"), UiLogColor.Info);
            }

            foreach (var i in order)
            {
                var plan = depot.PlanList[i];
                depot.PlanList[i] = plan with { TaskId = 0 }; // 主动重置 TaskId
                if (string.IsNullOrEmpty(plan.DropId))
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanInvalidDropItem", i + 1), UiLogColor.Error);
                    continue;
                }
                if (plan.DropCount <= 0)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanZeroDropCount", i + 1), UiLogColor.Error);
                    continue;
                }

                var currentCount = depotList.TryGetValue(plan.DropId, out var value) ? value : 0;
                if (depot.CountDualChipAsChipPack)
                {
                    currentCount += GetDualChipConversion(plan.DropId, depotList);
                }

                var need = plan.DropCount - currentCount;
                var dropName = ItemListHelper.GetItemName(plan.DropId) ?? plan.DropId;
                if (need <= 0)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanInventoryEnough", i + 1, dropName, currentCount.ToString("N0"), plan.DropCount.ToString("N0")));
                    continue;
                }

                var stage = GetFightStage([plan.Stage]);
                if (string.IsNullOrEmpty(stage))
                {
                    if (string.IsNullOrEmpty(plan.Stage))
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanNoStage", i + 1), UiLogColor.Error);
                    }
                    else
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanStageNotOpen", i + 1, plan.Stage));
                    }

                    continue;
                }

                var fight = new AsstFightTask() {
                    Stage = Instances.StageManager.NormalizeStage(stage),
                    Drops = new() { { plan.DropId, need } },
                    MaxTimes = need > 0 ? int.MaxValue : 0,
                    Medicine = depot.UseMedicine && plan.UseMedicine ? plan.MedicineCount : 0,
                    Stone = depot.UseStone && plan.UseStone ? plan.StoneCount : 0,
                    MedicineExpireDays = GetMedicineExpireDays(depot),
                    Series = depot.UseAutoSeries ? 0 : 1,
                    ReportToPenguin = SettingsViewModel.ThirdPartyServiceSettings.EnablePenguin,
                    ReportToYituliu = SettingsViewModel.ThirdPartyServiceSettings.EnableYituliu,
                    PenguinId = SettingsViewModel.ThirdPartyServiceSettings.PenguinId,
                    ServerType = Instances.SettingsViewModel.ServerType,
                    ClientType = SettingsViewModel.GameSettings.ClientType,
                };
                var (ret, id) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.Fight, fight);
                if (!ret)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanAddTaskFailed", i + 1), UiLogColor.Error);
                }
                else
                {
                    taskIds.Add(id);
                    depot.PlanList[i] = plan with { TaskId = id };
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.DepotMaintain.PlanInventoryInsufficient", i + 1, dropName, currentCount.ToString("N0"), plan.DropCount.ToString("N0"), need.ToString("N0")));
                    if (depot.OnlyFirstInsufficientPlan)
                    {
                        break; // 仅下发第一个库存不足的计划，其后计划本轮不评估也不输出日志
                    }
                }
            }

            Instances.TaskQueueViewModel.AddLog(string.Empty, splitMode: TaskQueueViewModel.LogCardSplitMode.Before);

            if (taskIds.Any(id => id > 0))
            {
                return (true, taskIds);
            }
            return (null, []);
        }
    }

    // UI 刷新嵌套深度按实例计数：真实与沙盒实例各自独立，跨实例嵌套刷新时互不影响对方的 IsRefreshingUI 生命周期
    private int _uiRefreshDepth;

    /// <summary>
    /// UI 刷新作用域，防止刷新期间 ComboBox 等控件的绑定回写覆盖配置。
    /// </summary>
    private struct UiRefreshingScope : IDisposable
    {
        private readonly DepotMaintainTaskUserControlModel _owner;

        public UiRefreshingScope(DepotMaintainTaskUserControlModel owner)
        {
            _owner = owner;
            ++_owner._uiRefreshDepth;
            _owner.IsRefreshingUI = true;
        }

        readonly void IDisposable.Dispose()
        {
            if (--_owner._uiRefreshDepth == 0)
            {
                _owner.IsRefreshingUI = false;
            }
        }
    }
}
