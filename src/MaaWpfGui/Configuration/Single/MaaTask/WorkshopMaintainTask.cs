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
    /// Gets or sets 指定合成干员 ID（如 char_2014_nian），空串表示自动选择最优干员。
    /// </summary>
    public string PreferredOperatorId { get; set; } = string.Empty;

    public List<Plan> PlanList { get; set; } = [];

    public record class Plan(string MaterialId = "", int TargetCount = 0, [property: JsonIgnore] int TaskId = 0);
}
