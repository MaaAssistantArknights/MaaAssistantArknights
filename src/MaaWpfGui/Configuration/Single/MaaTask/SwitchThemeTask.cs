// <copyright file="SwitchThemeTask.cs" company="MaaAssistantArknights">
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
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.Configuration.Single.MaaTask;

public class SwitchThemeTask : BaseTask
{
    public SwitchThemeTask() => TaskType = TaskType.SwitchTheme;

    /// <summary>
    /// Gets or sets 候选主题名列表，多个时每次运行随机选择一个，为空时跳过任务。
    /// </summary>
    public List<string> Themes { get; set; } = [];

    /// <summary>
    /// Gets or sets a value indicating whether 运行本任务时先记下当前主题并关闭 ｢随机轮换｣，全部任务结束后再恢复。
    /// </summary>
    public bool UiConfigGuardEnabled { get; set; }

    /// <summary>
    /// Gets or sets 已记录但尚未恢复的主题名，用于中途停止或崩溃后下一轮继续恢复。
    /// </summary>
    public string UiConfigGuardPendingTheme { get; set; } = string.Empty;

    /// <summary>
    /// Gets or sets 已记录但尚未恢复的随机轮换状态，null 表示没有待恢复的记录。
    /// </summary>
    public bool? UiConfigGuardPendingRandom { get; set; }
}
