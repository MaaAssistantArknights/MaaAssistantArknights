// <copyright file="WorkshopMaintainTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Services;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.Items;
using Serilog;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

/// <summary>
/// 加工站库存保持任务Model：按目标库存算缺口，逐条下发 Core 的合成维护任务。
/// </summary>
public class WorkshopMaintainTaskUserControlModel : TaskSettingsViewModel, WorkshopMaintainTaskUserControlModel.ISerialize
{
    private readonly ILogger _logger = Log.ForContext<WorkshopMaintainTaskUserControlModel>();

    static WorkshopMaintainTaskUserControlModel()
    {
        Instance = new();
    }

    // 本轮已下发的加工站库存保持：任务 Id → 该任务的计划（用于仓库识别完成后按最新库存重算缺口）
    private static readonly Dictionary<int, AsstWorkshopMaintainTask> _serializedTasks = [];
    private static readonly Dictionary<int, List<WorkshopMaintainTask.Plan>> _taskPlans = [];

    public WorkshopMaintainTaskUserControlModel()
    {
        RefreshMaterialList();
        LocalizationHelper.LanguageChanged += RefreshMaterialList;
        Instances.AsstProxy.OnTaskStatusChanged += OnTaskStatusChanged;
    }

    /// <summary>
    /// Gets 干员规则列表的拖动排序处理器。
    /// </summary>
    public WorkshopOperatorDropHandler OperatorDropHandler => _operatorDropHandler ??= new(OperatorRules);

    private WorkshopOperatorDropHandler? _operatorDropHandler;

    /// <summary>
    /// Gets 加工计划列表的拖动排序处理器：顺序即合成优先级。
    /// </summary>
    public WorkshopPlanDropHandler PlanDropHandler => _planDropHandler ??= new(PlanList, OnPlanReordered);

    private WorkshopPlanDropHandler? _planDropHandler;

    public static WorkshopMaintainTaskUserControlModel Instance { get; }

    /// <summary>
    /// Gets or sets a value indicating whether 任务开始前先执行一次仓库识别刷新库存缓存。
    /// </summary>
    public bool UpdateDepot
    {
        get => GetTaskConfig<WorkshopMaintainTask>().UpdateDepot;
        set => SetTaskConfig<WorkshopMaintainTask>(t => t.UpdateDepot == value, t => t.UpdateDepot = value);
    }

    /// <summary>
    /// Gets 合成干员配置列表（按使用顺序，可拖动排序）。
    /// </summary>
    public ObservableCollection<WorkshopOperatorItemViewModel> OperatorRules { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// Gets or sets 稀有度 2（蓝）素材的保留量。
    /// </summary>
    public int ReserveRarity2
    {
        get => GetReserve(2);
        set => SetReserve(2, value);
    }

    /// <summary>
    /// Gets or sets 稀有度 3（紫）素材的保留量。
    /// </summary>
    public int ReserveRarity3
    {
        get => GetReserve(3);
        set => SetReserve(3, value);
    }

    private int GetReserve(int rarity) =>
        GetTaskConfig<WorkshopMaintainTask>().ReserveByRarity.TryGetValue(rarity, out var value) ? value : 0;

    private void SetReserve(int rarity, int value)
    {
        SetTaskConfig<WorkshopMaintainTask>(
            t => t.ReserveByRarity.TryGetValue(rarity, out var v) && v == value,
            t => t.ReserveByRarity[rarity] = value);
    }

    /// <summary>
    /// Gets or sets 全部完成后是否重排宿舍。
    /// </summary>
    public bool RearrangeDorm
    {
        get => GetTaskConfig<WorkshopMaintainTask>().RearrangeDorm;
        set => SetTaskConfig<WorkshopMaintainTask>(t => t.RearrangeDorm == value, t => t.RearrangeDorm = value);
    }

    /// <summary>
    /// Gets or sets 使用芳汀、白铁前是否先撤下加工站干员并重排宿舍。
    /// </summary>
    public bool RearrangeBeforeVariable
    {
        get => GetTaskConfig<WorkshopMaintainTask>().RearrangeBeforeVariable;
        set => SetTaskConfig<WorkshopMaintainTask>(t => t.RearrangeBeforeVariable == value, t => t.RearrangeBeforeVariable = value);
    }

    private void OnPlanReordered()
    {
        ReindexPlans();
        SyncPlanListToTaskConfig();
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    public ObservableCollection<WorkshopPlanItemViewModel> PlanList { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// Gets 可合成材料下拉源（有配方、且非双芯片）。
    /// </summary>
    public ObservableCollection<WorkshopMaterialOption> MaterialList { get; private set => SetAndNotify(ref field, value); } = [];

    private bool _isSyncingOperators;

    /// <summary>
    /// 刷新干员规则列表（可选干员来自写死的白名单）。
    /// </summary>
    public void RefreshOperatorList()
    {
        _isSyncingOperators = true;
        try
        {
            foreach (var rule in OperatorRules)
            {
                rule.PropertyChanged -= OperatorRule_PropertyChanged;
            }
            OperatorRules.CollectionChanged -= OperatorRules_CollectionChanged;

            var rules = GetTaskConfig<WorkshopMaintainTask>().OperatorRules
                .Select(r => new WorkshopOperatorItemViewModel {
                    OperatorId = r.OperatorId,
                    MaterialScope = r.MaterialScope,
                })
                .ToList();
            foreach (var rule in rules)
            {
                rule.PropertyChanged += OperatorRule_PropertyChanged;
            }
            OperatorRules = [.. rules];
            OperatorRules.CollectionChanged += OperatorRules_CollectionChanged;
            _operatorDropHandler = null;
        }
        finally
        {
            _isSyncingOperators = false;
        }
        NotifyOfPropertyChange(nameof(OperatorDropHandler));
        NotifyOfPropertyChange(nameof(AvailableOperators));
    }

    /// <summary>
    /// Gets 白名单里还没被加入的干员（供「添加干员」下拉）。
    /// </summary>
    public ObservableCollection<GenericCombinedData<string>> AvailableOperators
    {
        get {
            var used = OperatorRules.Select(r => r.OperatorId).ToHashSet();
            return
            [
                .. WorkshopOperatorCatalog.Entries
                    .Where(e => !used.Contains(e.OperatorId))
                    .Select(e => new GenericCombinedData<string>(
                        $"{DataHelper.GetLocalizedCharacterName(DataHelper.Characters.GetValueOrDefault(e.OperatorId)) ?? e.OperatorId} ({e.EliteRequirement}) · {e.SkillName} +{e.MinBonus}%",
                        e.OperatorId)),
            ];
        }
    }

    /// <summary>
    /// Gets 品质范围下拉（全部 / 卓越(金) / 杰出(紫)）。
    /// </summary>
    public static LocalizedObservableList<string> MaterialScopeList { get; } = new(
        ("all", "TaskQueue.WorkshopMaintain.ScopeAll"),
        ("gold", "TaskQueue.WorkshopMaintain.ScopeGold"),
        ("purple", "TaskQueue.WorkshopMaintain.ScopePurple"));

    private void OperatorRule_PropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_isSyncingOperators)
        {
            return;
        }
        if (sender is WorkshopOperatorItemViewModel rule &&
            e.PropertyName is nameof(WorkshopOperatorItemViewModel.OperatorId)
                or nameof(WorkshopOperatorItemViewModel.MaterialScope))
        {
            SyncOperatorRulesToConfig();
        }
    }

    private void OperatorRules_CollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (!_isSyncingOperators)
        {
            SyncOperatorRulesToConfig();
            NotifyOfPropertyChange(nameof(AvailableOperators));
        }
    }

    /// <summary>
    /// 把配置里的干员规则转成下发给 Core 的规格（写死干员参数，品质范围转成稀有度集合）。
    /// </summary>
    /// <param name="rule">干员规则。</param>
    /// <param name="rearrangeBeforeVariable">是否在使用芳汀/白铁前先撤下干员并重排宿舍。</param>
    /// <returns>Core 规格。</returns>
    private static AsstWorkshopMaintainTask.AsstOperator BuildAsstOperator(WorkshopMaintainTask.OperatorRule rule, bool rearrangeBeforeVariable)
    {
        if (WorkshopOperatorCatalog.Find(rule.OperatorId) is not { } entry)
        {
            return new AsstWorkshopMaintainTask.AsstOperator(rule.OperatorId, [], [], 0);
        }
        var rarities = entry.Kind == WorkshopOperatorCatalog.ScopeKind.Selectable
            ? WorkshopOperatorCatalog.ScopeToRarities(rule.MaterialScope).ToArray()
            : [];
        var rearrangeBefore = rearrangeBeforeVariable && entry.VariableBonus;
        return new AsstWorkshopMaintainTask.AsstOperator(entry.OperatorId, [.. entry.FixedMaterialIds], rarities, entry.MinBonus, rearrangeBefore);
    }

    private void SyncOperatorRulesToConfig()
    {
        var list = OperatorRules
            .Where(r => !string.IsNullOrEmpty(r.OperatorId))
            .Select(r => new WorkshopMaintainTask.OperatorRule(r.OperatorId, r.MaterialScope))
            .ToList();
        SetTaskConfig<WorkshopMaintainTask>(t => t.OperatorRules.SequenceEqual(list), t => t.OperatorRules = list);
        NotifyOfPropertyChange(nameof(AvailableOperators));
    }

    /// <summary>
    /// 「添加干员」菜单点击：从被点中的菜单项取干员 id。
    /// </summary>
    /// <param name="sender">事件发送者（Menu）。</param>
    /// <param name="eventArgs">路由事件参数，被点中的 MenuItem 在 OriginalSource 里。</param>
    [UsedImplicitly]
    public void AddOperatorRule(object sender, System.Windows.RoutedEventArgs eventArgs)
    {
        if (eventArgs.OriginalSource is not System.Windows.Controls.MenuItem { DataContext: GenericCombinedData<string> item })
        {
            return;
        }
        AddOperatorRule(item.Value);
    }

    private void AddOperatorRule(string operatorId)
    {
        if (string.IsNullOrEmpty(operatorId) || OperatorRules.Any(r => r.OperatorId == operatorId))
        {
            return;
        }
        var rule = new WorkshopOperatorItemViewModel {
            OperatorId = operatorId,
            MaterialScope = "all",
        };
        rule.PropertyChanged += OperatorRule_PropertyChanged;
        OperatorRules.Add(rule);
    }

    [UsedImplicitly]
    public void RemoveOperatorRule(WorkshopOperatorItemViewModel rule)
    {
        rule.PropertyChanged -= OperatorRule_PropertyChanged;
        OperatorRules.Remove(rule);
        NotifyOfPropertyChange(nameof(AvailableOperators));
    }

    /// <summary>
    /// 仓库识别（本任务前置的 Depot 或独立的数据更新任务）完成后，按最新库存重算计划缺口并回写任务参数。
    /// 否则一次运行里看到的永远是下发时的旧快照（实测：聚合剂已 15 个还报“不足 14/15，需合成 1”）。
    /// </summary>
    /// <param name="taskId">任务 id。</param>
    /// <param name="status">任务状态。</param>
    private void OnTaskStatusChanged(int taskId, TaskItemStatus status)
    {
        if (taskId <= 0)
        {
            return;
        }
        if (status != TaskItemStatus.Completed ||
            !Instances.AsstProxy.TasksStatus.TryGetValue(taskId, out var info) ||
            info.Type != TaskType.Depot)
        {
            return;
        }
        if (_serializedTasks.Count == 0)
        {
            return;
        }
        if (Instances.ToolboxViewModel?.GetDepotSnapshot() is not { } depotList)
        {
            return;
        }
        foreach (var (id, stored) in _serializedTasks.ToList())
        {
            if (!Instances.AsstProxy.TasksStatus.ContainsKey(id))
            {
                _serializedTasks.Remove(id);
                continue;
            }
            var plans = new List<AsstWorkshopMaintainTask.PlanItem>();
            foreach (var plan in _taskPlans[id])
            {
                if (string.IsNullOrEmpty(plan.MaterialId))
                {
                    continue;
                }
                var have = depotList.TryGetValue(plan.MaterialId, out var value) ? value : 0;
                var need = plan.TargetCount - have;
                if (need > 0)
                {
                    plans.Add(new AsstWorkshopMaintainTask.PlanItem(plan.MaterialId, need));
                }
            }
            if (plans.Count == 0)
            {
                // 全部达标：不追加参数改动，Core 已下发的任务会按剩余缺口自然结束
                continue;
            }

            // 只改 plans，干员名单 / 保留量 / 任务行为沿用原任务：这些字段清空会让 Core
            // 退回自动选最优干员（实测选到了蓝毒）。
            stored.Plans = plans;
            stored.MaterialId = plans[0].MaterialId;
            stored.Count = plans[0].Count;
            Instances.AsstProxy.AsstSetTaskParamsEncoded(id, stored);
            _logger.Information("WorkshopMaintain {taskId} plans recalculated after depot sync: {Count} plans", id, plans.Count);
        }
    }

    public void RefreshMaterialList()
    {
        PresetList.RefreshLocalization();
        RefreshOperatorList();
        var list = GetEliteMaterials()
            .OrderByDescending(kv => kv.Value.Rarity ?? -1)
            .ThenByDescending(kv => kv.Value.SortId)
            .Select(kv => new WorkshopMaterialOption(kv.Key))
            .ToList();
        MaterialList = [.. list];
        foreach (var plan in PlanList)
        {
            plan.MaterialName = !string.IsNullOrEmpty(plan.MaterialId)
                ? ItemListHelper.GetItemName(plan.MaterialId) ?? LocalizationHelper.GetString("Common.NotSelected")
                : LocalizationHelper.GetString("Common.NotSelected");
            plan.RefreshTitle();
        }
        foreach (var rule in OperatorRules)
        {
            rule.RefreshTitle();
        }
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    /// <summary>
    /// 精英材料：sortId 在 [100000, 200000) 且有配方。
    /// </summary>
    /// <returns>材料 id 与物品信息。</returns>
    public static IEnumerable<KeyValuePair<string, ArkItem>> GetEliteMaterials() =>
        ItemListHelper.ArkItems.Where(kv =>
            kv.Value.Formula is { Count: > 0 }
            && kv.Value.SortId is >= 100000 and < 200000);

    /// <summary>
    /// Gets 预设列表。
    /// </summary>
    public static LocalizedObservableList<string> PresetList { get; } = new(
        ("Gold10", "TaskQueue.WorkshopMaintain.PresetGold"),
        ("Gold15", "TaskQueue.WorkshopMaintain.PresetGold15"),
        ("Gold20", "TaskQueue.WorkshopMaintain.PresetGold20"),
        ("Purple20", "TaskQueue.WorkshopMaintain.PresetPurple"),
        ("Purple30", "TaskQueue.WorkshopMaintain.PresetPurple30"),
        ("Purple40", "TaskQueue.WorkshopMaintain.PresetPurple40"));

    /// <summary>
    /// SplitButton 点击（含左半边）时展开预设下拉。
    /// </summary>
    /// <param name="sender">触发事件的控件。</param>
    /// <param name="eventArgs">事件参数。</param>
    [UsedImplicitly]
    public void OpenPresetDropDown(object sender, System.EventArgs eventArgs)
    {
        if (sender is HandyControl.Controls.SplitButton splitButton)
        {
            splitButton.IsDropDownOpen = true;
        }
    }

    /// <summary>
    /// 预设菜单点击，从被点中的菜单项取预设值导入。
    /// </summary>
    /// <param name="sender">事件发送者（Menu）。</param>
    /// <param name="eventArgs">路由事件参数，被点中的 MenuItem 在 OriginalSource 里。</param>
    [UsedImplicitly]
    public void PresetMenuClick(object sender, System.Windows.RoutedEventArgs eventArgs)
    {
        if (eventArgs.OriginalSource is System.Windows.Controls.MenuItem { DataContext: GenericCombinedData<string> item })
        {
            AddPresetPlan(item.Value);
        }
    }

    public void AddPresetPlan(string preset)
    {
        var items = MaterialList.Select(i => i.Value).ToList();  // WorkshopMaterialOption.Value 即材料 id
        static IEnumerable<(string Id, int Count)> Pick(IEnumerable<string> ids, int rarity, int count) =>
            ids.Where(id => ItemListHelper.ArkItems[id].Rarity == rarity).Select(id => (id, count));

        IEnumerable<(string Id, int Count)> picks = preset switch {
            "Gold10" => Pick(items, 4, 10),
            "Gold15" => Pick(items, 4, 15),
            "Gold20" => Pick(items, 4, 20),
            "Purple20" => Pick(items, 3, 20),
            "Purple30" => Pick(items, 3, 30),
            "Purple40" => Pick(items, 3, 40),
            _ => [],
        };
        foreach (var (id, count) in picks)
        {
            var plan = new WorkshopPlanItemViewModel(id, ItemListHelper.GetItemName(id) ?? id, count) { Index = PlanList.Count };
            plan.PropertyChanged += PlanItem_PropertyChanged;
            PlanList.Add(plan);
        }
        SyncPlanListToTaskConfig();
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    public void AddPlan()
    {
        var plan = new WorkshopPlanItemViewModel { Index = PlanList.Count };
        plan.PropertyChanged += PlanItem_PropertyChanged;
        PlanList.Add(plan);
        SyncPlanListToTaskConfig();
    }

    public void RemovePlan(WorkshopPlanItemViewModel plan)
    {
        plan.PropertyChanged -= PlanItem_PropertyChanged;
        PlanList.Remove(plan);
        ReindexPlans();
        SyncPlanListToTaskConfig();
    }

    [UsedImplicitly]
    public void ClearPlans()
    {
        foreach (var plan in PlanList)
        {
            plan.PropertyChanged -= PlanItem_PropertyChanged;
        }
        PlanList.Clear();
        SyncPlanListToTaskConfig();
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    private void ReindexPlans()
    {
        int i = 0;
        foreach (var plan in PlanList)
        {
            plan.Index = i++;
            plan.RefreshTitle();
        }
    }

    private void SyncPlanListToTaskConfig()
    {
        var list = PlanList.Select(p => new WorkshopMaintainTask.Plan(p.MaterialId, p.TargetCount)).ToList();
        SetTaskConfig<WorkshopMaintainTask>(t => t.PlanList.SequenceEqual(list), t => t.PlanList = list);
    }

    private void PlanItem_PropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (!IsRefreshingUI && sender is WorkshopPlanItemViewModel plan &&
            e.PropertyName is nameof(WorkshopPlanItemViewModel.MaterialId) or nameof(WorkshopPlanItemViewModel.TargetCount))
        {
            if (!string.IsNullOrEmpty(plan.MaterialId))
            {
                plan.MaterialName = ItemListHelper.GetItemName(plan.MaterialId) ?? plan.MaterialId;
            }
            SyncPlanListToTaskConfig();
            NotifyOfPropertyChange(nameof(PlanInfo));
        }
    }

    public string PlanInfo => string.Join("\n", PlanList.Select(p => p.Title));

    public override void RefreshUI(BaseTask baseTask)
    {
        if (baseTask is not WorkshopMaintainTask task)
        {
            return;
        }
        IsRefreshingUI = true;
        try
        {
            var list = new List<WorkshopPlanItemViewModel>();
            int index = 0;
            foreach (var plan in task.PlanList)
            {
                var name = !string.IsNullOrEmpty(plan.MaterialId)
                    ? ItemListHelper.GetItemName(plan.MaterialId) ?? LocalizationHelper.GetString("Common.NotSelected")
                    : LocalizationHelper.GetString("Common.NotSelected");
                var vm = new WorkshopPlanItemViewModel(plan.MaterialId, name, plan.TargetCount) { Index = index++ };
                vm.PropertyChanged += PlanItem_PropertyChanged;
                list.Add(vm);
            }
            PlanList = [.. list];
            RefreshOperatorList();
            NotifyOfPropertyChange(nameof(PlanInfo));
            NotifyOfPropertyChange(nameof(UpdateDepot));
            NotifyOfPropertyChange(nameof(ReserveRarity2));
            NotifyOfPropertyChange(nameof(ReserveRarity3));
            NotifyOfPropertyChange(nameof(RearrangeDorm));
            NotifyOfPropertyChange(nameof(RearrangeBeforeVariable));
            _planDropHandler = null;
            NotifyOfPropertyChange(nameof(PlanDropHandler));
            Refresh();
        }
        finally
        {
            IsRefreshingUI = false;
        }
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not WorkshopMaintainTask task || taskId > 0)
            {
                return (null, []);
            }

            if (task.PlanList.Count == 0)
            {
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.NoPlan"), UiLogColor.Error);
                return (null, []);
            }

            var taskIds = new List<int>();
            if (task.UpdateDepot)
            {
                var (ok, depotTaskId) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.Depot, (AsstTaskType.Depot, null));
                if (!ok)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.UpdateDepotFailed"), UiLogColor.Error);
                    return (false, []);
                }
                taskIds.Add(depotTaskId);
            }

            var depotList = Instances.ToolboxViewModel?.GetDepotSnapshot() ?? [];

            // 外层按干员顺序、内层按材料顺序，由 Core 在一次进入加工站后按缺口依次合成：
            // 库存已达到目标的材料不进列表（自然被跳过，不消耗干员心情）。
            var plans = new List<AsstWorkshopMaintainTask.PlanItem>();
            var logLines = new List<string>();
            int index = 0;
            foreach (var plan in task.PlanList)
            {
                ++index;
                if (string.IsNullOrEmpty(plan.MaterialId))
                {
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("TaskQueue.WorkshopMaintain.PlanInvalid", index), UiLogColor.Error);
                    continue;
                }
                var current = depotList.TryGetValue(plan.MaterialId, out var have) ? have : 0;
                var need = plan.TargetCount - current;
                var name = ItemListHelper.GetItemName(plan.MaterialId) ?? plan.MaterialId;
                if (need <= 0)
                {
                    logLines.Add(LocalizationHelper.GetStringFormat(
                        "TaskQueue.WorkshopMaintain.PlanEnough", index, name, current.ToString("N0"), plan.TargetCount.ToString("N0")));
                    continue;
                }
                plans.Add(new AsstWorkshopMaintainTask.PlanItem(plan.MaterialId, need));
                logLines.Add(LocalizationHelper.GetStringFormat(
                    "TaskQueue.WorkshopMaintain.PlanInsufficient", index, name, current.ToString("N0"), plan.TargetCount.ToString("N0"), need.ToString("N0")));
            }

            if (plans.Count == 0)
            {
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.AllEnough"), UiLogColor.Info);
                return (null, []);
            }

            foreach (var line in logLines)
            {
                Instances.TaskQueueViewModel.AddLog(line, UiLogColor.Info);
            }

            var asstTask = new AsstWorkshopMaintainTask {
                MaterialId = plans[0].MaterialId,
                Count = plans[0].Count,
                Plans = plans,
                Operators = task.OperatorRules.Select(r => BuildAsstOperator(r, task.RearrangeBeforeVariable)).ToList(),
                ReserveByRarity = task.ReserveByRarity
                    .Where(kv => kv.Value > 0 && kv.Key is 2 or 3)
                    .ToDictionary(kv => kv.Key, kv => kv.Value),
                RearrangeDorm = task.RearrangeDorm,
            };
            var (added, id) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.WorkshopMaintain, asstTask);
            if (!added)
            {
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.PlanAddTaskFailed2"), UiLogColor.Error);
                return (null, []);
            }
            _serializedTasks[id] = asstTask;
            _taskPlans[id] = [.. task.PlanList];
            taskIds.Add(id);

            return taskIds.Count > 0 ? (true, taskIds) : (null, []);
        }
    }
}
