// <copyright file="WorkshopMaintainTask.cs" company="MaaAssistantArknights">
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
using System.Text.Json.Serialization;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.Configuration.Single.MaaTask;

public class WorkshopMaintainTask : BaseTask
{
    public WorkshopMaintainTask() => TaskType = TaskType.WorkshopMaintain;

    /// <summary>
    /// Gets or sets a value indicating whether 任务开始前先执行一次仓库识别刷新库存缓存。
    /// </summary>
    public bool UpdateDepot { get; set; } = true;

    /// <summary>
    /// Gets or sets 合成干员配置（按使用顺序）；可选干员与技能参数见 <c>WorkshopOperatorCatalog</c>。
    /// </summary>
    public List<OperatorRule> OperatorRules { get; set; } =
    [
        new("char_4039_horn"),
        new("char_2014_nian", "all"),
    ];

    /// <summary>
    /// Gets or sets 按品质（稀有度 0-4）的素材保留量：配料时保证该品质的下级素材不低于该值。
    /// </summary>
    public Dictionary<int, int> ReserveByRarity { get; set; } = new()
    {
        [2] = 100,
        [3] = 20,
    };

    /// <summary>
    /// Gets or sets 全部完成后是否撤下加工站干员并重排宿舍（同基建换班的宿舍轮）。
    /// </summary>
    public bool RearrangeDorm { get; set; } = true;

    /// <summary>
    /// Gets or sets 使用芳汀/白铁（加成随宿舍人数浮动的干员）前是否先撤下加工站干员并重排宿舍。
    /// </summary>
    public bool RearrangeBeforeVariable { get; set; } = true;

    public List<Plan> PlanList { get; set; } = [];

    public record class Plan(string MaterialId = "", int TargetCount = 0, [property: JsonIgnore] int TaskId = 0);

    /// <summary>
    /// 干员规则。MaterialScope 只对可自选品质范围的干员（年/芳汀/白铁）有意义：
    /// all = 全部精英材料，gold = 卓越(金, 稀有度4)，purple = 杰出(紫, 稀有度3)。
    /// </summary>
    public record class OperatorRule(string OperatorId = "", string MaterialScope = "all");
}
