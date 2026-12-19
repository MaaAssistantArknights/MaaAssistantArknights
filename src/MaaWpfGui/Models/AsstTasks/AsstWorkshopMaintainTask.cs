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

    public string PreferredOperatorId { get; set; } = string.Empty;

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
                    ["preferred_operator"] = PreferredOperatorId,
                },
            },
        };
        return (TaskType, taskParams);
    }
}
