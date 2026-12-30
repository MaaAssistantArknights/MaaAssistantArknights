// <copyright file="AsstCustomTask.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Services;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models.AsstTasks;

public class AsstCustomTask : AsstBaseTask
{
    public override AsstTaskType TaskType => AsstTaskType.Custom;

    [JsonProperty("task_names")]
    public List<string> CustomTasks { get; set; } = [];

    /// <summary>是否按顺序依次执行 <see cref="CustomTasks"/> 中的每个任务；未设置时按默认候选匹配语义执行。</summary>
    [JsonProperty("sequential", NullValueHandling = NullValueHandling.Ignore)]
    public bool? Sequential { get; set; }

    /// <summary>任务附加参数，如像素画的 params.pixel_paint.groups。无参数时不出现在 JSON 中。</summary>
    [JsonProperty("params", NullValueHandling = NullValueHandling.Ignore)]
    public JObject? Params { get; set; }

    public override (AsstTaskType TaskType, JObject Params) Serialize() => (TaskType, JObject.FromObject(this));
}
