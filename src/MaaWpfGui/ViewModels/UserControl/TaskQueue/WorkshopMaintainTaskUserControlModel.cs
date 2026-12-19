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
using System.ComponentModel;
using System.Linq;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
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

    public WorkshopMaintainTaskUserControlModel()
    {
        RefreshMaterialList();
        LocalizationHelper.LanguageChanged += RefreshMaterialList;
    }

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
    /// Gets 指定合成干员下拉源：仅列有加工站技能的干员，首项为空串（自动最优）。
    /// </summary>
    public ObservableCollection<GenericCombinedData<string>> OperatorList { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// Gets or sets 指定合成干员 ID，空串表示自动选择最优干员。
    /// </summary>
    public string PreferredOperatorId
    {
        get => GetTaskConfig<WorkshopMaintainTask>().PreferredOperatorId;
        set => SetTaskConfig<WorkshopMaintainTask>(t => t.PreferredOperatorId == value, t => t.PreferredOperatorId = value);
    }

    public ObservableCollection<WorkshopPlanItemViewModel> PlanList { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// Gets 可合成材料下拉源（有配方、且非双芯片）。
    /// </summary>
    public ObservableCollection<GenericCombinedData<string>> MaterialList { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>
    /// 从 infrast.json 的加工站技能表取有加工站技能的干员，显示名走 battle_data 本地化名。
    /// </summary>
    public void RefreshOperatorList()
    {
        var list = new List<GenericCombinedData<string>> {
            new(LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.OperatorAuto"), string.Empty),
        };
        foreach (var operId in GetProcessingSkillOperatorIds()
                     .Where(DataHelper.Characters.ContainsKey)
                     .Distinct()
                     .OrderBy(id => DataHelper.GetLocalizedCharacterName(DataHelper.Characters[id]) ?? id))
        {
            var name = DataHelper.GetLocalizedCharacterName(DataHelper.Characters[operId]) ?? operId;
            list.Add(new GenericCombinedData<string>(name, operId));
        }
        OperatorList = [.. list];
    }

    private static readonly ILogger _operatorListLogger = Log.ForContext(typeof(WorkshopMaintainTaskUserControlModel));

    private static readonly Dictionary<string, List<string>> _processingSkillOperIds = LoadProcessingSkillOperators();

    /// <summary>
    /// 读取 infrast.json 中 Processing.skills 的 operatorIds（加工站技能干员全集）。
    /// </summary>
    private static Dictionary<string, List<string>> LoadProcessingSkillOperators()
    {
        var result = new Dictionary<string, List<string>>();
        try
        {
            var path = System.IO.Path.Combine(PathsHelper.ResourceDir, "infrast.json");
            if (!System.IO.File.Exists(path))
            {
                return result;
            }
            using var doc = System.Text.Json.JsonDocument.Parse(System.IO.File.ReadAllText(path));
            if (doc.RootElement.TryGetProperty("Processing", out var processing)
                && processing.TryGetProperty("skills", out var skills))
            {
                foreach (var skill in skills.EnumerateObject())
                {
                    if (!skill.Value.TryGetProperty("operatorIds", out var ids) || ids.ValueKind != System.Text.Json.JsonValueKind.Array)
                    {
                        continue;
                    }
                    var list = ids.EnumerateArray().Select(i => i.GetString()).Where(s => !string.IsNullOrEmpty(s)).Select(s => s!).ToList();
                    if (list.Count > 0)
                    {
                        result[skill.Name] = list;
                    }
                }
            }
        }
        catch (Exception e)
        {
            _operatorListLogger.Warning(e, "Failed to load infrast.json processing skills");
        }
        return result;
    }

    private static IEnumerable<string> GetProcessingSkillOperatorIds()
    {
        return _processingSkillOperIds.Values.SelectMany(v => v).Distinct();
    }

    public void RefreshMaterialList()
    {
        PresetList.RefreshLocalization();
        RefreshOperatorList();
        var list = ItemListHelper.ArkItems
            .Where(kv => kv.Value.Formula is { Count: > 0 } && !kv.Value.Formula.ContainsKey("32001"))
            .OrderByDescending(kv => kv.Value.Rarity ?? -1)
            .ThenByDescending(kv => kv.Value.SortId)
            .Select(kv => new GenericCombinedData<string>(kv.Value.Name, kv.Key))
            .ToList();
        MaterialList = [.. list];
        foreach (var plan in PlanList)
        {
            plan.MaterialName = !string.IsNullOrEmpty(plan.MaterialId)
                ? ItemListHelper.GetItemName(plan.MaterialId) ?? LocalizationHelper.GetString("Common.NotSelected")
                : LocalizationHelper.GetString("Common.NotSelected");
            plan.RefreshTitle();
        }
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    /// <summary>
    /// Gets 预设列表。
    /// </summary>
    public static LocalizedObservableList<string> PresetList { get; } = new(
        ("Gold", "TaskQueue.WorkshopMaintain.PresetGold"),
        ("Purple", "TaskQueue.WorkshopMaintain.PresetPurple"),
        ("BlueRock", "TaskQueue.WorkshopMaintain.PresetBlueRock"));

    /// <summary>
    /// SplitButton 点击（含左半边）时展开预设下拉。
    /// </summary>
    /// <param name="sender">触发事件的控件。</param>
    [UsedImplicitly]
    public void OpenPresetDropDown(object sender)
    {
        if (sender is HandyControl.Controls.SplitButton splitButton)
        {
            splitButton.IsDropDownOpen = true;
        }
    }

    /// <summary>
    /// 预设菜单点击，从被点中的菜单项取预设值导入。
    /// </summary>
    /// <param name="sender">事件发送者。</param>
    [UsedImplicitly]
    public void PresetMenuClick(object sender)
    {
        if (sender is System.Windows.Controls.MenuItem { DataContext: GenericCombinedData<string> item })
        {
            AddPresetPlan(item.Value);
        }
    }

    public void AddPresetPlan(string preset)
    {
        var items = MaterialList.Select(i => i.Value).ToList();
        IEnumerable<(string Id, int Count)> picks = preset switch {
            "Gold" => items.Where(id => ItemListHelper.ArkItems[id].Rarity == 4).Select(id => (id, 10)),
            "Purple" => items.Where(id => ItemListHelper.ArkItems[id].Rarity == 3).Select(id => (id, 20)),
            "BlueRock" => [("30013", 100)],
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
            NotifyOfPropertyChange(nameof(PlanInfo));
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
            int index = 0;
            foreach (var plan in task.PlanList)
            {
                ++index;
                if (string.IsNullOrEmpty(plan.MaterialId) || plan.TargetCount <= 0)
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
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("TaskQueue.WorkshopMaintain.PlanEnough", index, name, current.ToString("N0"), plan.TargetCount.ToString("N0")), UiLogColor.Info);
                    continue;
                }

                var asstTask = new AsstWorkshopMaintainTask {
                    MaterialId = plan.MaterialId,
                    Count = need,
                    PreferredOperatorId = task.PreferredOperatorId,
                };
                var (ok, id) = Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.WorkshopMaintain, asstTask);
                if (!ok)
                {
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("TaskQueue.WorkshopMaintain.PlanAddTaskFailed", index), UiLogColor.Error);
                    continue;
                }
                taskIds.Add(id);
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("TaskQueue.WorkshopMaintain.PlanInsufficient", index, name, current.ToString("N0"), plan.TargetCount.ToString("N0"), need.ToString("N0")), UiLogColor.Info);
            }

            return taskIds.Count > 0 ? (true, taskIds) : (null, []);
        }
    }
}
