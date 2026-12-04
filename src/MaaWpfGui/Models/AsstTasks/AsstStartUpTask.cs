// <copyright file="AsstStartUpTask.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Services;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models.AsstTasks;

public class AsstStartUpTask : AsstBaseTask
{
    public override AsstTaskType TaskType => AsstTaskType.StartUp;

    /// <summary>
    /// Gets or sets 客户端版本
    /// </summary>
    public ClientType ClientType { get; set; } = ClientType.Official;

    /// <summary>
    /// Gets or sets a value indicating whether 是否自动启动客户端
    /// </summary>
    [JsonProperty("start_game_enabled")]
    public bool StartGame { get; set; }

    /// <summary>
    /// Gets or sets 需要切换到的登录名，留空以禁用
    /// </summary>
    [JsonProperty("account_name", DefaultValueHandling = DefaultValueHandling.Ignore)]
    [DefaultValue("")]
    public string AccountName { get; set; } = string.Empty;

    /// <summary>
    /// Gets or sets a value indicating whether 到达主界面后记下界面配置并关闭随机轮换
    /// </summary>
    [JsonProperty("ui_config_guard")]
    public bool UiConfigGuard { get; set; }

    /// <summary>
    /// Gets or sets 上一轮未恢复的主题名（兜底），留空表示没有
    /// </summary>
    [JsonProperty("ui_config_guard_theme", DefaultValueHandling = DefaultValueHandling.Ignore)]
    [DefaultValue("")]
    public string UiConfigGuardTheme { get; set; } = string.Empty;

    /// <summary>
    /// Gets or sets 上一轮未恢复的随机轮换状态（兜底），null 表示没有
    /// </summary>
    [JsonProperty("ui_config_guard_random", NullValueHandling = NullValueHandling.Ignore)]
    public bool? UiConfigGuardRandom { get; set; }

    /// <summary>
    /// 开始唤醒。
    /// </summary>
    /// <returns>是否成功。</returns>
    public override (AsstTaskType TaskType, JObject Params) Serialize()
    {
        var (type, task) = (TaskType, JObject.FromObject(this));
        task["client_type"] = ClientType.ToCustomString();

        return (type, task);
    }
}
