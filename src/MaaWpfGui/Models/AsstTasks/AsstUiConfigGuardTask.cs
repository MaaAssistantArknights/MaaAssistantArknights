// <copyright file="AsstUiConfigGuardTask.cs" company="MaaAssistantArknights">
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
using System.ComponentModel;
using MaaWpfGui.Services;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models.AsstTasks;

/// <summary>
/// 界面配置保护任务：恢复开始唤醒时记下的主题与随机轮换。
/// </summary>
public class AsstUiConfigGuardTask : AsstBaseTask
{
    public override AsstTaskType TaskType => AsstTaskType.UiConfigGuard;

    /// <summary>
    /// Gets or sets 模式，save 或 restore
    /// </summary>
    [JsonProperty("mode")]
    public string Mode { get; set; } = "restore";

    /// <summary>
    /// Gets or sets 兜底主题名：Core 本轮没有记录时使用（例如上一轮中途停止）
    /// </summary>
    [JsonProperty("theme", DefaultValueHandling = DefaultValueHandling.Ignore)]
    [DefaultValue("")]
    public string Theme { get; set; } = string.Empty;

    /// <summary>
    /// Gets or sets 兜底随机轮换状态
    /// </summary>
    [JsonProperty("random", NullValueHandling = NullValueHandling.Ignore)]
    public bool? Random { get; set; }

    public override (AsstTaskType TaskType, JObject Params) Serialize() => (TaskType, JObject.FromObject(this));
}
