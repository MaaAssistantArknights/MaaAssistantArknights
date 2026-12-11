// <copyright file="OriginiteHunter.cs" company="MaaAssistantArknights">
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

using MaaWpfGui.Models;
using static MaaWpfGui.Configuration.Factory.ConfigFactory;

namespace MaaWpfGui.Configuration.Single.Settings;

/// <summary>
/// 牛杂 ｢源石自动巡检作战｣ 配置项（自动持久化至 gui.new.json）。
/// </summary>
public class OriginiteHunter : NotifyPropertyChangedWithValue
{
    public void EventBinding(string prefix)
    {
        PropertyChanged += Handler.OnPropertyChangedFactory(prefix);
    }

    /// <summary>
    /// Gets or sets 执行模式：0 = 全自动巡检并直接作战；1 = 仅扫描预览报告。
    /// </summary>
    public int ExecutionMode { get; set; } = 0;

    /// <summary>
    /// Gets or sets a value indicating whether 巡检包含主线章节。
    /// </summary>
    public bool IncludeMainStory { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 巡检包含常驻插曲与别传。
    /// </summary>
    public bool IncludeSideStory { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 巡检包含当期限时活动（默认关闭）。
    /// </summary>
    public bool IncludeCurrentEvent { get; set; } = false;

    /// <summary>
    /// Gets or sets a value indicating whether 检测普通难度未满 3 星源石。
    /// </summary>
    public bool CheckNormal3Star { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 检测突袭 / 磨难 / 险地源石。
    /// </summary>
    public bool CheckRaidMode { get; set; } = true;

    /// <summary>
    /// Gets or sets 干员盒匹配策略：0 = 智能匹配（最多缺 1 人借助战）；1 = 严格全自有（0 缺人）；2 = 宽容练度匹配（最多缺 1 人 + 放宽等级）；3 = 不校验干员盒。
    /// </summary>
    public int BoxMatchMode { get; set; } = 0;

    /// <summary>
    /// Gets or sets 理智不足策略：0 = 自然理智耗尽即停（不吃药）；1 = 自动使用理智药。
    /// </summary>
    public int SanityStrategy { get; set; } = 0;
}
