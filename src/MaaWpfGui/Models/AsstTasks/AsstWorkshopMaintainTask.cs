// <copyright file="AsstWorkshopMaintainTask.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Services;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models.AsstTasks;

/// <summary>
/// 加工站库存保持任务：以 Custom 通道驱动 MaterialSynthesisTaskPlugin 的维护模式。
/// </summary>
public class AsstWorkshopMaintainTask : AsstBaseTask
{
    public override AsstTaskType TaskType => AsstTaskType.Custom;

    public string MaterialId { get; set; } = string.Empty;

    public int Count { get; set; }

    /// <summary>
    /// Gets or sets 加工计划列表（材料 id 与其库存缺口）。非空时优先于 MaterialId/Count。
    /// </summary>
    public List<PlanItem> Plans { get; set; } = [];

    /// <summary>
    /// 一条加工计划。
    /// </summary>
    /// <param name="MaterialId">材料 id。</param>
    /// <param name="Count">需要合成的数量（库存缺口）。</param>
    public record class PlanItem(string MaterialId, int Count);

    /// <summary>
    /// Gets or sets 合成干员配置（按顺序）：干员、材料 id 范围、稀有度范围、要求提升。
    /// </summary>
    public List<AsstOperator> Operators { get; set; } = [];

    /// <summary>
    /// 下发到 Core 的干员规格。
    /// </summary>
    /// <param name="OperatorId">干员 id。</param>
    /// <param name="MaterialIds">只对这些材料生效；空=不限。</param>
    /// <param name="Rarities">只对这些稀有度生效；空=不限。</param>
    /// <param name="MinBonus">要求的提升率（%）。</param>
    /// <param name="RearrangeBefore">使用该干员前是否先撤下加工站干员并重排宿舍（芳汀/白铁）。</param>
    public record class AsstOperator(
        string OperatorId,
        IReadOnlyList<string> MaterialIds,
        IReadOnlyList<int> Rarities,
        int MinBonus,
        bool RearrangeBefore = false);

    /// <summary>
    /// Gets or sets 按品质（稀有度）的素材保留量。
    /// </summary>
    public Dictionary<int, int> ReserveByRarity { get; set; } = [];

    public bool RearrangeDorm { get; set; }

    public override (AsstTaskType TaskType, JObject Params) Serialize()
    {
        var taskParams = new JObject
        {
            ["task_names"] = new JArray("MiniGame@MaterialSynthesis@Maintain@Begin"),
            ["params"] = new JObject
            {
                ["material_synthesis_maintain"] = new JObject
                {
                    ["material_id"] = MaterialId,
                    ["count"] = Count,
                    ["plans"] = new JArray(Plans.Select(p => new JObject {
                        ["material_id"] = p.MaterialId,
                        ["count"] = p.Count,
                    })),
                    ["operators"] = new JArray(Operators.Select(o => new JObject {
                        ["operator_id"] = o.OperatorId,
                        ["material_ids"] = new JArray(o.MaterialIds),
                        ["rarities"] = new JArray(o.Rarities),
                        ["min_bonus"] = o.MinBonus,
                        ["rearrange_before"] = o.RearrangeBefore,
                    })),
                    ["reserve_by_rarity"] = JObject.FromObject(ReserveByRarity.ToDictionary(kv => kv.Key.ToString(), kv => kv.Value)),
                    ["rearrange_dorm"] = RearrangeDorm,
                },
            },
        };
        return (TaskType, taskParams);
    }
}
