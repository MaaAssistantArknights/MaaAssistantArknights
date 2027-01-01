// <copyright file="OperProgressTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Text;
using System.Windows;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.Items;
using MaaWpfGui.ViewModels.UI;
using Newtonsoft.Json.Linq;
using Serilog;
using static MaaWpfGui.Configuration.Single.MaaTask.OperProgressTask;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public class OperProgressTaskUserControlModel : TaskSettingsViewModel, OperProgressTaskUserControlModel.ISerialize
{
    private static readonly ILogger _logger = Log.ForContext<OperProgressTaskUserControlModel>();

    static OperProgressTaskUserControlModel() => Instance = new();

    public OperProgressTaskUserControlModel()
    {
        Instances.AsstProxy.AsstSubTaskMsgEvent += ProcOperProgressMsg;

        // 语言与干员名语言切换后刷新卡片上的本地化显示
        LocalizationHelper.LanguageChanged += RefreshPlanItemLocalization;
        SettingsViewModel.GuiSettings.OperNameLanguageChanged += RefreshPlanItemLocalization;
    }

    public static OperProgressTaskUserControlModel Instance { get; }

    /// <summary>干员培养计划条目，每项对应一名干员。</summary>
    public ObservableCollection<OperProgressPlanItemViewModel> PlanItems { get; private set => SetAndNotify(ref field, value); } = [];

    /// <summary>为 true 时不响应集合变更，避免刷新期间把条目回写任务配置。</summary>
    private bool _isRefreshing;

    private readonly HashSet<OperProgressPlanItemViewModel> _subscribedPlanItems = [];

    private readonly Dictionary<int, Dictionary<(OperatorRole Role, string Name, string Step, int SkillIndex), MaterialRequirement[]>> _materialReports = [];

    private void RefreshPlanItems(OperProgressTask task)
    {
        PlanItems.CollectionChanged -= PlanItems_CollectionChanged;
        var list = task.Plans.Select((plan, index) => {
            int elite = plan.Elite;
            int mainSkillLevel = plan.SkillLevel;
            var specializationLevel = plan.SkillMastery;
            return new OperProgressPlanItemViewModel(index, plan.Role, plan.Name, elite, mainSkillLevel, specializationLevel, plan.ShowRole);
        }).ToList();
        PlanItems = [.. list];
        PlanItems.CollectionChanged += PlanItems_CollectionChanged;
        UpdatePlanItemSubscriptions();
    }

    private void SavePlan()
    {
        var list = PlanItems.Select(item => {
            var elite = item.IsEliteSelected ? item.Elite : 0;
            var mainSkillLevel = item.IsMainSkillLevelSelected ? item.MainSkillLevel : 0;
            var mastery = SkillMastery.Of(item.SpecializationSkillLevel[0], item.SpecializationSkillLevel[1], item.SpecializationSkillLevel[2]);
            return new Plan(item.Role, item.Name, elite, mainSkillLevel, mastery, item.ShowRole);
        }).ToList();
        SetTaskConfig<OperProgressTask>(t => t.Plans.SequenceEqual(list), t => t.Plans = list);
    }

    public record class OperItem(string Id, OperatorRole Role, string Name, string NameDisplay, int Rarity, bool HasSameRoleOpers);

    /// <summary>可选择的干员名列表，按稀有度降序、名称升序排列，实时取自干员数据</summary>
    public List<GenericCombinedData<OperItem>> OperatorNames => [.. DataHelper.Operators.Values

        // 暂时屏蔽三个阿米娅形态（本体/近卫/医疗），培养流程未验证前不可选。
        .Where(oper => oper.Id is not ("char_002_amiya" or "char_1001_amiya2" or "char_1037_amiya3"))
        .GroupBy(oper => oper.Name)
        .SelectMany(group => group.Select(oper => new OperItem(oper.Id, oper.Role, oper.Name!, DataHelper.GetLocalizedCharacterName(oper) ?? oper.Name!, oper.Rarity, group.Count() > 1)).Distinct())
        .OrderByDescending(entry => entry.Rarity)
        .ThenBy(entry => entry.NameDisplay, StringComparer.CurrentCultureIgnoreCase)
        .Select(oper => new GenericCombinedData<OperItem>($"{oper.NameDisplay}{(oper.HasSameRoleOpers ? "-" + LocalizationHelper.GetString(oper.Role.LocalizationKey()) : string.Empty)}",  oper))];

    public OperItem? OperSelect { get; set => SetAndNotify(ref field, value); }

    public override void RefreshUI(BaseTask? baseTask)
    {
        if (baseTask is not OperProgressTask task)
        {
            return;
        }

        _isRefreshing = true;
        RefreshPlanItems(task);
        Refresh();
        _isRefreshing = false;
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    /// <summary>
    /// 完成后移除已完成的条目
    /// </summary>
    /// <param name="taskId">任务 ID</param>
    public void RemoveFinishedPlans(int taskId)
    {
        var task = GetConfigByTaskId<OperProgressTask>(taskId);
        if (task is null)
        {
            _logger.Error("RemoveFinishedPlans: Could not find task with ID {TaskId}", taskId);
            return;
        }

        var list = task.Plans.ToList();
        if (list.Count == 0)
        {
            return;
        }

        task.Plans = [.. list.Where(plan => plan.Elite != 0 || plan.SkillLevel != 0 || plan.SkillMastery.ToArray().Any(x => x > 0))];
        RefreshUI(TaskSettingVisibilityInfo.CurrentTask);
    }

    public void CollapseAll()
    {
        foreach (var item in PlanItems)
        {
            item.IsExpanded = false;
        }
    }

    public void ClearPlan()
    {
        if (PlanItems.Count == 0)
        {
            return;
        }

        var result = MessageBoxHelper.Show(
            LocalizationHelper.GetString("TaskQueue.OperProgress.ClearPlansConfirm"),
            LocalizationHelper.GetString("Common.Warning"),
            MessageBoxButton.YesNo,
            MessageBoxImage.Warning);

        if (result != MessageBoxResult.Yes)
        {
            return;
        }

        PlanItems.Clear();
    }

    public void ParsePlan()
    {
        if (Clipboard.ContainsText())
        {
            var str = Clipboard.GetText().Trim();

            // {"role": "Warrior","name":"陈","elite":2,"skill_level": 7, "skill_mastery":[0,0,3]}
            try
            {
                var json = JArray.Parse(str);
                var list = GetTaskConfig<OperProgressTask>()?.Plans.ToList() ?? [];
                foreach (var item in json)
                {
                    var plan = ParsePlan(item as JObject);
                    var oper = FindOper(plan.Role, plan.Name);
                    if (plan.Role == OperatorRole.Unknown && oper is { } character)
                    {
                        plan = plan with { Role = oper.Role };
                    }
                    if (oper is null)
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.OperProgress.ParseFailed") + $"\nunknown oper: {plan.Role}-{plan.Name}", UiLogColor.Error);
                        return;
                    }
                    list.Add(new Plan(plan.Role, plan.Name, plan.Elite ?? 0, plan.MainSkillLevel ?? 0, plan.SkillMastery ?? SkillMastery.Of(0, 0, 0), false));
                }
                SetTaskConfig<OperProgressTask>(t => t.Plans.SequenceEqual(list), t => t.Plans = list);
                RefreshUI(TaskSettingVisibilityInfo.CurrentTask);
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to parse operator progress plan");
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.OperProgress.ParseFailed") + $"\n{ex.Message}", UiLogColor.Error);
                return;
            }
        }
    }

    private static DataHelper.CharacterInfo? FindOper(OperatorRole role, string name)
    {
        if (string.IsNullOrEmpty(name))
        {
            return null;
        }
        if (role != OperatorRole.Unknown)
        {
            return DataHelper.Operators.Values.FirstOrDefault(oper => oper.Role == role && NameMatch(oper, name));
        }
        else
        {
            return DataHelper.Operators.Values.FirstOrDefault(oper => NameMatch(oper, name));
        }

        bool NameMatch(DataHelper.CharacterInfo oper, string name) => oper.Name == name ||
            (!oper.NameEnUnavailable && oper.NameEn == name) ||
            (!oper.NameTwUnavailable && oper.NameTw == name) ||
            (!oper.NameJpUnavailable && oper.NameJp == name) ||
            (!oper.NameKrUnavailable && oper.NameKr == name);
    }

    /// <summary>
    /// 把当前选择的干员加入计划，新增的卡片自动展开。
    /// </summary>
    public void AddOperator()
    {
        if (OperSelect is null)
        {
            return;
        }

        PlanItems.Add(new OperProgressPlanItemViewModel(PlanItems.Count, OperSelect.Role, OperSelect.Name, 2, 7, SkillMastery.Of(3, 3, 3), OperSelect.HasSameRoleOpers) { IsExpanded = true });
    }

    /// <summary>
    /// 从计划中移除指定的干员条目
    /// </summary>
    /// <param name="item">要移除的干员条目</param>
    public void RemovePlan(OperProgressPlanItemViewModel? item)
    {
        if (item is null || !PlanItems.Remove(item))
        {
            return;
        }
    }

    private void PlanItems_CollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        UpdatePlanItemSubscriptions();

        if (_isRefreshing)
        {
            return;
        }

        ReindexPlanItems();
        SavePlan();
    }

    private void UpdatePlanItemSubscriptions()
    {
        var currentItems = PlanItems.ToHashSet();
        foreach (var item in _subscribedPlanItems.Except(currentItems).ToList())
        {
            item.PropertyChanged -= PlanItem_PropertyChanged;
            _subscribedPlanItems.Remove(item);
        }

        foreach (var item in currentItems)
        {
            if (_subscribedPlanItems.Add(item))
            {
                item.PropertyChanged += PlanItem_PropertyChanged;
            }
        }
    }

    private void PlanItem_PropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_isRefreshing || !OperProgressPlanItemViewModel.MainProperty.Contains(e.PropertyName))
        {
            return;
        }

        SavePlan();
    }

    /// <summary>语言或干员名语言切换后刷新卡片与专精等级下拉的本地化显示。</summary>
    private void RefreshPlanItemLocalization()
    {
        SpecializationSkillLevelList.RefreshLocalization();
        foreach (var item in PlanItems)
        {
            item.RefreshLocalizedText();
        }
    }

    /// <summary>
    /// 刷新Index
    /// </summary>
    private void ReindexPlanItems()
    {
        for (int index = 0; index < PlanItems.Count; ++index)
        {
            PlanItems[index].Index = index;
        }
    }

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not OperProgressTask operProgress)
            {
                return (null, []);
            }

            if (operProgress.Plans.Count == 0)
            {
                return (null, []);
            }

            if (taskId is null)
            {
                // 队列在执行前统一序列化，此时清理上轮中断后没有收到汇总的记录。
                Instance._materialReports.Clear();
            }
            var task = new AsstOperProgressTask { Plans = operProgress.Plans };
            return taskId switch {
                int id when id > 0 => (Instances.AsstProxy.AsstSetTaskParamsEncoded(id, task), [id]),
                null => FromSingle(Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.OperProgress, task)),
                _ => (null, []),
            };
        }
    }

    private void ProcOperProgressMsg(AsstMsg type, AsstSubTaskMsg? msg)
    {
        if (type != AsstMsg.SubTaskExtraInfo || msg?.TaskChain != nameof(TaskType.OperProgress))
        {
            return;
        }
        switch (msg.What)
        {
            case "OperProgressSummary":
                var summary = msg.Details?.ToObject<ProgressSummary>();
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat(
                        "TaskQueue.OperProgress.Summary",
                        summary?.Success ?? -1,
                        summary?.Failed ?? -1,
                        summary?.Skipped ?? -1),
                    (summary?.Failed ?? -1) > 0 ? UiLogColor.Warning : UiLogColor.Info);
                LogMaterialSummary(msg.TaskId);
                Instance.RemoveFinishedPlans(msg.TaskId);
                break;

            case "OperProgressDetail":
                {
                    var callback = ParsePlan(msg.Details);
                    var task = GetConfigByTaskId<OperProgressTask>(msg.TaskId);
                    var list = task?.Plans.ToList();
                    var plan = list?.FirstOrDefault(p => p.Role == callback.Role && p.Name == callback.Name) ?? task?.Plans.FirstOrDefault(p => p.Name == callback.Name);
                    if (callback is null || task is null || list is null || plan is null)
                    {
                        Instances.TaskQueueViewModel.AddLog("Could not find matching plan for OperProgressDetail", UiLogColor.Error);
                        break;
                    }

                    var index = list.IndexOf(plan);
                    bool isModified = false;
                    if (callback.Elite is int elite && elite >= plan.Elite)
                    {
                        isModified = true;
                        plan = plan with { Elite = 0 };
                    }
                    if (callback.MainSkillLevel is int mainSkill && mainSkill >= plan.SkillLevel)
                    {
                        isModified = true;
                        plan = plan with { SkillLevel = 0 };
                    }
                    if (callback.SkillMastery is SkillMastery callbackMastery)
                    {
                        int[] skillSpec = plan.SkillMastery.ToArray();
                        int[] callbackSkillSpec = callbackMastery.ToArray();
                        for (int i = 0; i < 3; ++i)
                        {
                            if (callbackSkillSpec[i] >= skillSpec[i])
                            {
                                skillSpec[i] = 0;
                            }
                        }
                        if (!skillSpec.SequenceEqual(plan.SkillMastery.ToArray()))
                        {
                            if (skillSpec.All(i => i == 0))
                            {
                                isModified = true; // 如果全部专精已完成, 则将技能等级重置为基础等级0
                                plan = plan with { SkillMastery = SkillMastery.Of(0, 0, 0) };
                            }
                            else
                            {
                                isModified = true;
                                plan = plan with { SkillMastery = SkillMastery.Of(skillSpec[0], skillSpec[1], skillSpec[2]) };
                            }
                        }
                    }
                    if (isModified)
                    {
                        list[index] = plan;
                        task.Plans = [.. list];
                    }
                    var status = msg.Details?["result"]?.ToString() ?? string.Empty;
                    RecordMaterials(msg.TaskId, callback);
                    var operName = DataHelper.GetLocalizedCharacterName(callback.Name) ?? callback.Name;
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(
                            "TaskQueue.OperProgress.Detail",
                            list.IndexOf(plan) + 1,
                            operName,
                            LocalizationHelper.GetString(status switch
                            {
                                "Success" => "Common.Success",
                                "Failed" => "Common.Failed",
                                "Skipped" => "Common.Skipped",
                                _ => status,
                            })) + BuildTargetCallbackDescription(callback),
                        UiLogColor.Info);

                    break;
                }
        }
    }

    private static ProgressCallback ParsePlan(JObject? json)
    {
        OperatorRole role = Enum.TryParse<OperatorRole>(json?.Value<string>("role") ?? string.Empty, out var parsedRole) ? parsedRole : OperatorRole.Unknown;
        string name = json?["name"]?.ToString() ?? string.Empty;
        int? elite = json?.Value<int?>("elite");
        int? mainSkillLevel = json?.Value<int?>("skill_level");
        SkillMastery? skillMastery = null;
        var skillLevelObj = json?["skill_mastery"];
        if (skillLevelObj?.Type == JTokenType.Array)
        {
            var list = skillLevelObj.ToObject<int[]>() ?? [];
            if (list.Length < 3)
            {
                Array.Resize(ref list, 3);
            }
            skillMastery = SkillMastery.Of(list[0], list[1], list[2]);
        }

        string? step = json?.Value<string>("step");
        int skillIndex = json?.Value<int?>("skill_index") ?? 0;
        int current = json?.Value<int?>("current") ?? -1;
        int target = json?.Value<int?>("target") ?? -1;
        MaterialRequirement[]? materials = null;
        if (json?.Value<string>("result") == "Failed" && json.Value<string>("result_detail") is "ResourceInsufficient" or "FormulaLocked" or "ChipNotCraftable")
        {
            materials = GetMaterialRequirements(role, name, step, current, target, skillIndex)
                ?.Select(m => new MaterialRequirement(m.Key, m.Value)).ToArray();
        }
        return new ProgressCallback(role, name, elite, mainSkillLevel, skillMastery,
            step, skillIndex, current, target, materials);
    }

    /// <summary>按职业与名字匹配形态，计算当前进度至计划目标的材料需求。</summary>
    /// <param name="role">干员职业。</param>
    /// <param name="name">任意已适配语言的干员名字。</param>
    /// <param name="step">培养步骤。</param>
    /// <param name="current">已达到的等级。</param>
    /// <param name="target">目标等级。</param>
    /// <param name="skillIndex">专精技能序号，1–3。</param>
    /// <returns>物品需求合计，无法计算时为 null。</returns>
    public static Dictionary<string, int>? GetMaterialRequirements(OperatorRole role, string name, string? step, int current, int target, int skillIndex)
    {
        var character = FindOper(role, name);
        if (character is null)
        {
            return null;
        }

        // 升变共享精英化和普通技能等级，但各职业的专精消耗不同。
        var id = step == "skill_mastery" ? character.Id : DataHelper.GetCanonicalOperId(character.Id);
        return OperProgressMaterialHelper.Calculate(DataHelper.OperProgressCosts, id, step, current, target, skillIndex);
    }

    private record ProgressCallback(OperatorRole Role, string Name, int? Elite, int? MainSkillLevel, SkillMastery? SkillMastery,
        string? Step, int SkillIndex, int Current, int Target, MaterialRequirement[]? Materials);

    private record ProgressSummary(int Success, int Failed, int Skipped);

    private record MaterialRequirement(string Id, int Required);

    private void RecordMaterials(int taskId, ProgressCallback callback)
    {
        if (callback.Materials is null)
        {
            return;
        }
        if (!_materialReports.TryGetValue(taskId, out var report))
        {
            _materialReports[taskId] = report = new();
        }
        report[(callback.Role, callback.Name, callback.Step!, callback.SkillIndex)] = callback.Materials;
    }

    private void LogMaterialSummary(int taskId)
    {
        if (!_materialReports.Remove(taskId, out var report))
        {
            return;
        }
        var depot = Instances.ToolboxViewModel?.GetDepotSnapshot();
        var lines = report.Values.SelectMany(m => m).GroupBy(m => m.Id)
            .Select(g => (Id: g.Key, Required: g.Sum(m => (long)m.Required), Owned: depot?.GetValueOrDefault(g.Key)))
            .Where(m => m.Owned is null || m.Required > m.Owned)
            .Select(m => m.Owned is int owned
                ? LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MaterialSummaryItem",
                    ItemListHelper.GetItemName(m.Id) ?? m.Id, m.Required - owned, m.Required, owned)
                : LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MaterialRequired",
                    ItemListHelper.GetItemName(m.Id) ?? m.Id, m.Required)).ToArray();
        if (lines.Length > 0)
        {
            var summary = LocalizationHelper.GetStringFormat(depot is null ? "TaskQueue.OperProgress.MaterialDemandSummary" : "TaskQueue.OperProgress.MaterialSummary",
                string.Join(Environment.NewLine, lines));
            if (depot is not null && Instances.ToolboxViewModel?.LastDepotSyncTimeText is { Length: > 0 } syncTime)
            {
                summary = LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MaterialSummaryWithSyncTime", syncTime, string.Join(Environment.NewLine, lines));
            }
            Instances.TaskQueueViewModel.AddLog(summary, UiLogColor.Warning);
        }
        else if (depot is not null)
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.OperProgress.MaterialInventoryOutdated"), UiLogColor.Warning);
        }
    }

    private static string BuildTargetCallbackDescription(ProgressCallback callback)
    {
        var str = new StringBuilder();
        if (callback.Elite is int elite)
        {
            str.AppendLine();
            str.Append(LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.EliteTarget", elite));
        }
        if (callback.MainSkillLevel is int mainSkill)
        {
            str.AppendLine();
            str.Append(LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.SkillLevelTarget", mainSkill));
        }
        if (callback.SkillMastery is SkillMastery mastery)
        {
            foreach (var (index, level) in mastery.ToArray().Index())
            {
                if (level > 0)
                {
                    str.AppendLine();
                    str.Append(LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MasteryTarget", index + 1, level));
                }
            }
        }
        if (callback.Step is not null)
        {
            str.AppendLine();
            str.Append(callback.Step switch
            {
                "elite" => LocalizationHelper.GetString("TaskQueue.OperProgress.Elite"),
                "skill_level" => LocalizationHelper.GetString("TaskQueue.OperProgress.SkillUpgrade"),
                "skill_mastery" => LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MasteryStep", callback.SkillIndex),
                _ => callback.Step,
            });
            if (callback.Current >= 0 && callback.Target >= callback.Current)
            {
                str.Append(LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.LevelRange", callback.Current, callback.Target));
            }
        }
        var depot = Instances.ToolboxViewModel?.GetDepotSnapshot();
        foreach (var material in callback.Materials ?? [])
        {
            str.AppendLine();
            str.Append(depot is null
                ? LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MaterialRequired",
                    ItemListHelper.GetItemName(material.Id) ?? material.Id, material.Required)
                : LocalizationHelper.GetStringFormat("TaskQueue.OperProgress.MaterialDetail",
                    ItemListHelper.GetItemName(material.Id) ?? material.Id, depot.GetValueOrDefault(material.Id), material.Required));
        }
        return str.ToString();
    }

    public static List<GenericCombinedData<int>> EliteList => [
        new("---", 0),
        new("1", 1),
        new("2", 2),
    ];

    public static List<GenericCombinedData<int>> MainSkillLevelList => [
        new("---", 0),
        new("Lv. 2", 2),
        new("Lv. 3", 3),
        new("Lv. 4", 4),
        new("Lv. 5", 5),
        new("Lv. 6", 6),
        new("Lv. 7", 7),
    ];

    public static LocalizedObservableList<int> SpecializationSkillLevelList { get; } = new(
        (0, "TaskQueue.OperProgress.NotSet"),
        (1, "TaskQueue.OperProgress.Mastery1"),
        (2, "TaskQueue.OperProgress.Mastery2"),
        (3, "TaskQueue.OperProgress.Mastery3"));
}
