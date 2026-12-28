// <copyright file="TutorialChallengeLevels.cs" company="MaaAssistantArknights">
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
using System.Linq;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.ViewModels.Dialogs;
using MaaWpfGui.ViewModels.UserControl.TaskQueue;

namespace MaaWpfGui.Models.TutorialChallenge;

/// <summary>
/// 教程关卡静态注册表。新增关卡时在此追加定义与对应本地化 key，UI 与判定框架无需改动。
/// </summary>
public static class TutorialChallengeLevels
{
    // 关卡用到的关卡 code 与物品 id（游戏侧固定事实）
    private const string StageAp = "AP"; // 采购凭证（红票）自动最高关
    private const string StageAp5 = "AP-5"; // 龙门币外的采购凭证（红票）本
    private const string StageCe = "CE"; // 龙门币自动最高关
    private const string StageCe6 = "CE-6"; // 龙门币本
    private const string Stage17 = "1-7"; // 固源岩产地
    private const string ItemRock = "30012"; // 固源岩

    // TimerOnce 关卡的沙盒定时槽预置：4 个启用定时（6:00/12:00/18:00/0:00）+ 1 个空槽供玩家填仅一次定时；
    // 判定时要求前 4 项时刻未被改动，判定与预置共用本表防止两处失配
    private static readonly (bool? IsEnabled, int Hour, int Minute)[] _timerOnceSlots =
        [(true, 6, 0), (true, 12, 0), (true, 18, 0), (true, 0, 0), (false, 0, 0)];

    /// <summary>
    /// Gets 全部关卡，顺序即清单页建议学习路径，关卡间无解锁依赖。
    /// </summary>
    public static IReadOnlyList<TutorialChallengeLevel> All { get; } =
    [
        new(
            id: "AddFight",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (tasks, _) => tasks.OfType<FightTask>().Any(),
            panelKinds: [TutorialChallengePanelKind.None]),

        new(
            id: "StagePriority",
            sandboxFactory: () => [new StartUpTask(), new FightTask { StagePlan = [Stage17] }],
            goalPredicate: (tasks, _) => tasks.OfType<FightTask>().Any(fight =>
                fight.UseOptionalStage
                && fight.StagePlan.Count >= 3
                && (string.Equals(fight.StagePlan[0], StageAp, StringComparison.OrdinalIgnoreCase)
                    || string.Equals(fight.StagePlan[0], StageAp5, StringComparison.OrdinalIgnoreCase))
                && (string.Equals(fight.StagePlan[1], StageCe, StringComparison.OrdinalIgnoreCase)
                    || string.Equals(fight.StagePlan[1], StageCe6, StringComparison.OrdinalIgnoreCase))
                && string.Equals(fight.StagePlan[2], Stage17, StringComparison.OrdinalIgnoreCase)),
            panelKinds: [TutorialChallengePanelKind.Fight],
            difficulty: TutorialChallengeDifficulty.Medium),

        new(
            id: "TargetDrop",
            sandboxFactory: () => [new StartUpTask(), new FightTask { StagePlan = [Stage17], DropCount = 5 }],
            goalPredicate: (tasks, _) => tasks.OfType<FightTask>().Any(fight =>
                fight.StagePlan is [var first, ..] && string.Equals(first, Stage17, StringComparison.OrdinalIgnoreCase)
                && fight.EnableTargetDrop != false
                && !fight.IsInventoryTarget
                && fight.DropId == ItemRock
                && fight.DropCount == 10),
            panelKinds: [TutorialChallengePanelKind.Fight]),

        new(
            id: "InventoryTarget",
            sandboxFactory: () => [new StartUpTask(), new FightTask { StagePlan = [Stage17], DropCount = 50 }],
            goalPredicate: (tasks, _) => tasks.OfType<FightTask>().Any(fight =>
                fight.StagePlan is [var first, ..] && string.Equals(first, Stage17, StringComparison.OrdinalIgnoreCase)
                && fight.EnableTargetDrop != false
                && fight.DropId == ItemRock
                && fight.DropCount == 100
                && fight.IsInventoryTarget),
            panelKinds: [TutorialChallengePanelKind.Fight]),

        new(
            id: "ChipStock",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (tasks, _) => CoversChipStockTargets(tasks),
            panelKinds: [TutorialChallengePanelKind.DepotMaintain, TutorialChallengePanelKind.Fight],
            smartSolution: ((tasks, _) => IsChipStockByPresets(tasks), "Toolbox.TutorialChallenge.Level.ChipStock.Tip"),
            goalArgs: () => [PresetDefaultCount("Chip1"), PresetDefaultCount("Chip2")],
            difficulty: TutorialChallengeDifficulty.Medium),

        new(
            id: "ScheduledStart",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (_, vm) => vm.SandboxSchedule.TimerList.Any(timer =>
                timer.IsEnabled == true && timer.Hour == 17 && timer.Minute == 0),
            panelKinds: [TutorialChallengePanelKind.Settings],
            settingSectionKinds: [TutorialChallengeSettingSectionKind.Schedule]),

        // 传入的任务已按真实队列过滤为会执行的任务；肉鸽须排在开始唤醒之后，重启游戏后才能接着打。
        // 定时须在 4:00 闪断之后、挂机结束（文案示例 8:00）之前
        new(
            id: "DailyReconnect",
            sandboxFactory: () => [new StartUpTask { IsEnable = false }, new RoguelikeTask()],
            goalPredicate: (tasks, vm) => tasks.SkipWhile(t => t is not StartUpTask).Skip(1).OfType<RoguelikeTask>().Any()
                && vm.SandboxSchedule.TimerList.Count(timer => timer.IsEnabled != false) == 1
                && vm.SandboxSchedule.TimerList.Any(timer => timer.IsEnabled != false && timer.Hour is >= 4 and < 8)
                && vm.SandboxSchedule.ForceScheduledStart,
            smartSolution: (
                (_, vm) => vm.SandboxSchedule.TimerList.Any(timer => timer.IsEnabled != false && timer.Hour == 4 && timer.Minute == 10),
                "Toolbox.TutorialChallenge.Level.DailyReconnect.Tip"),
            panelKinds: [TutorialChallengePanelKind.None, TutorialChallengePanelKind.Settings],
            addableTaskTypes: [typeof(StartUpTask), typeof(RoguelikeTask)],
            settingSectionKinds: [TutorialChallengeSettingSectionKind.Schedule],
            difficulty: TutorialChallengeDifficulty.Medium),

        new(
            id: "TimerOnce",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (_, vm) =>
                vm.SandboxSchedule.TimerList.Any(timer => timer.IsEnabled == null && timer.Hour == 16 && timer.Minute == 0)
                && _timerOnceSlots.Take(4).All(preset =>
                    vm.SandboxSchedule.TimerList.Any(timer =>
                        timer.IsEnabled == true && timer.Hour == preset.Hour && timer.Minute == preset.Minute)),
            panelKinds: [TutorialChallengePanelKind.Settings],
            settingSectionKinds: [TutorialChallengeSettingSectionKind.Schedule],
            sandboxTimerSlots: _timerOnceSlots,
            difficulty: TutorialChallengeDifficulty.Medium),

        new(
            id: "RecruitRobot",
            sandboxFactory: () => [new StartUpTask(), new RecruitTask { PreserveTagList = [] }],
            goalPredicate: (tasks, _) => tasks.OfType<RecruitTask>().Any(recruit =>
                recruit.PreserveTagEnabled
                && recruit.PreserveTagList.Contains(RecruitTaskUserControlModel.LegacyRobotTag)),
            panelKinds: [TutorialChallengePanelKind.Recruit]),

        new(
            id: "ExportLogs",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (_, vm) => vm.ExportLogsClicked,
            panelKinds: [TutorialChallengePanelKind.Settings],
            settingSectionKinds: [TutorialChallengeSettingSectionKind.IssueReport]),

        new(
            id: "SettingsSearch",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (_, vm) => vm.SandboxDecoyTargetsAllChecked,
            panelKinds: [TutorialChallengePanelKind.Settings],
            settingSectionKinds: [TutorialChallengeSettingSectionKind.Decoy]),

        new(
            id: "DragDropUpdate",
            sandboxFactory: () => [new StartUpTask()],
            goalPredicate: (_, vm) => vm.DragDropAllPackagesIdentified,
            panelKinds: [TutorialChallengePanelKind.DropZone],
            difficulty: TutorialChallengeDifficulty.High),
    ];

    /// <summary>
    /// 芯片全套库存的更优解判定：存在库存保持任务，其计划覆盖芯片（Chip1）与芯片组（Chip2）两个预设展开的全部目标。
    /// </summary>
    /// <param name="tasks">沙盒任务列表。</param>
    /// <returns>覆盖全部芯片目标时返回 true。</returns>
    private static bool IsChipStockByPresets(IReadOnlyList<BaseTask> tasks)
    {
        var expected = ExpandChipPresets();
        return tasks.OfType<DepotMaintainTask>().Any(task => expected.All(expectedPlan
            => task.PlanList.Any(plan => string.Equals(plan.Stage, expectedPlan.Stage, StringComparison.OrdinalIgnoreCase)
                && plan.DropId == expectedPlan.DropId
                && plan.DropCount == expectedPlan.DropCount)));
    }

    private static bool CoversChipStockTargets(IReadOnlyList<BaseTask> tasks)
    {
        var targets = tasks.OfType<DepotMaintainTask>()
            .SelectMany(task => task.PlanList)
            .Select(plan => ((plan.Stage ?? string.Empty).ToUpperInvariant(), plan.DropId, plan.DropCount))
            .ToHashSet();

        foreach (var fight in tasks.OfType<FightTask>())
        {
            if (fight.EnableTargetDrop != false && fight.IsInventoryTarget && fight.StagePlan is [var stage, ..])
            {
                targets.Add(((stage ?? string.Empty).ToUpperInvariant(), fight.DropId, fight.DropCount));
            }
        }

        return targets.IsSupersetOf(ExpandChipPresets().Select(p => (p.Stage.ToUpperInvariant(), p.DropId, p.DropCount)));
    }

    /// <summary>
    /// 取库存保持预设的默认目标数量（同一预设内各关卡目标一致）。
    /// </summary>
    /// <param name="preset">预设 key。</param>
    /// <returns>该预设的默认目标数量。</returns>
    private static int PresetDefaultCount(string preset) => DepotMaintainTaskUserControlModel.PresetData[preset][0].DefaultCount;

    /// <summary>
    /// 将 Chip1 与 Chip2 预设展开为 (关卡, 物品, 目标数量) 计划清单，期望值与 DepotMaintain 预设数据同源。
    /// </summary>
    /// <returns>全部芯片与芯片组目标计划。</returns>
    private static List<(string Stage, string DropId, int DropCount)> ExpandChipPresets()
    {
        return [.. DepotMaintainTaskUserControlModel.PresetData["Chip1"]
            .Concat(DepotMaintainTaskUserControlModel.PresetData["Chip2"])
            .SelectMany(preset => preset.Drops.Select(dropId => (preset.Stage, DropId: dropId, DropCount: preset.DefaultCount)))];
    }
}
