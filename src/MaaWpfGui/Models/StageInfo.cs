// <copyright file="StageInfo.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Helper;
using MaaWpfGui.Utilities.ValueType;

namespace MaaWpfGui.Models;

/// <summary>
/// Stage info
/// </summary>
public class StageInfo : CombinedData
{
    private string _tip = string.Empty;

    /// <summary>
    /// Gets or sets the stage tip; hides the per-item hover tip on the base class,
    /// which is reserved for dropdown options and kept null here.
    /// </summary>
    public new string Tip
    {
        get {
            if (!string.IsNullOrEmpty(_tip))
            {
                return _tip;
            }

            return !string.IsNullOrEmpty(TipKey)
                ? LocalizationHelper.GetString(TipKey)
                : string.Empty;
        }
        set => _tip = value;
    }

    /// <summary>
    /// Gets or sets the days of week when the stage is open (used for resource stages like CE-6, PR-A-1)
    /// Null or Empty means the stage is always open
    /// </summary>
    public IEnumerable<DayOfWeek>? OpenDaysOfWeek { get; set; } = null;

    /// <summary>
    /// Gets or sets the stage associated activity
    /// </summary>
    public StageActivityInfo? Activity { get; set; } = null;

    /// <summary>
    /// Gets or sets a value indicating whether the stage is hidden
    /// </summary>
    public bool IsHidden { get; set; }

    /// <summary>
    /// Gets or sets the stage drop
    /// </summary>
    public string? Drop { get; set; } = null;

    /// <summary>
    /// Gets or sets the orundum farming efficiency (orundum per sanity); positive value takes precedence over <see cref="Drop"/> in stage tips.
    /// </summary>
    public decimal? OrundumEfficiency { get; set; } = null;

    /// <summary>
    /// Gets or sets the stage drops grouped by stage (e.g. for chip stages PR-A-1 and PR-A-2)
    /// Each sub-list represents drops for one stage variant
    /// Example: [[drop1_stageA, drop2_stageA], [drop1_stageB, drop2_stageB]]
    /// </summary>
    public List<List<string>>? DropGroups { get; set; } = null;

    /// <summary>
    /// 构造时用于 Tip 模板 {0}、{1} 等占位符的本地化 key，序号与 DropGroups 掉落序一致，渲染时名称与库存数字按同一序号着色。
    /// </summary>
    public List<string>? TipArgKeys { get; set; } = null;

    /// <summary>
    /// 构造时用于 DropGroups 各掉落数字与 Tip 模板占位符着色的画刷资源 key，序号与 DropGroups 组内掉落序一致。
    /// </summary>
    public List<string>? DropBrushKeys { get; set; } = null;

    /// <summary>
    /// 按权重折算汇总后追加到 Tip 末尾的库存项列表（物品 ID 与折算权重），
    /// 适用于单物品库存（如龙门币）或多种物品折算为单一总值的库存（如作战记录折算为经验）。
    /// </summary>
    public List<(string ItemId, int Weight)>? WeightedDrops { get; set; } = null;

    /// <summary>
    /// Initializes a new instance of the <see cref="StageInfo"/> class.
    /// </summary>
    public StageInfo()
    {
    }

    /// <summary>
    /// 构造时用于 Display 的本地化 key，语言切换时用于刷新。
    /// </summary>
    public string? DisplayKey { get; set; }

    /// <summary>
    /// 构造时用于 Tip 的本地化 key，语言切换时用于刷新。
    /// </summary>
    public string? TipKey { get; set; }

    /// <summary>
    /// Initializes a new instance of the <see cref="StageInfo"/> class for resource stages with weekly schedule.
    /// Used for stages like CE-6 (Tuesday/Thursday/Saturday/Sunday), PR-A-1 (Monday/Thursday/Friday/Sunday), etc.
    /// </summary>
    /// <param name="stageName">Stage name，作为 Value 发给内核的任务值；未显式指定 localizationKey 时也兼作 Display 的本地化 key</param>
    /// <param name="tipLocalizationKey">Tip 的本地化 key，为空则不显示提示</param>
    /// <param name="openDaysOfWeek">Days of week when this stage is available</param>
    /// <param name="activity">Associated activity (typically resource collection activity)</param>
    /// <param name="dropGroups">Grouped drop items (used for chip stages with multiple variants)</param>
    /// <param name="tipArgKeys">Tip 模板占位符的本地化 key，序号与 dropGroups 掉落序一致</param>
    /// <param name="dropBrushKeys">DropGroups 各掉落数字与占位符着色的画刷资源 key，序号与 dropGroups 组内掉落序一致</param>
    /// <param name="localizationKey">Display 的本地化 key；为 null 时回退用 <paramref name="stageName"/> 作为本地化 key</param>
    /// <param name="weightedDrops">按权重折算汇总后追加到 Tip 末尾的库存项列表（物品 ID 与折算权重）</param>
    public StageInfo(string stageName, string tipLocalizationKey, IEnumerable<DayOfWeek> openDaysOfWeek, StageActivityInfo activity, List<List<string>>? dropGroups = null, List<string>? tipArgKeys = null, List<string>? dropBrushKeys = null, string? localizationKey = null, List<(string ItemId, int Weight)>? weightedDrops = null)
    {
        var displayKey = localizationKey ?? stageName;
        Value = stageName;
        Display = LocalizationHelper.GetString(displayKey);
        DisplayKey = displayKey;
        OpenDaysOfWeek = openDaysOfWeek;
        Activity = activity;
        DropGroups = dropGroups;
        TipArgKeys = tipArgKeys;
        DropBrushKeys = dropBrushKeys;
        WeightedDrops = weightedDrops;

        if (!string.IsNullOrEmpty(tipLocalizationKey))
        {
            Tip = LocalizationHelper.GetString(tipLocalizationKey);
            TipKey = tipLocalizationKey;
        }
    }

    /// <summary>
    /// Initializes a new instance of the <see cref="StageInfo"/> class for activity stages.
    /// </summary>
    /// <param name="display">Stage display name</param>
    /// <param name="value">Stage value</param>
    /// <param name="drop">Stage drop item</param>
    /// <param name="activity">Associated activity</param>
    public StageInfo(string display, string value, string? drop, StageActivityInfo activity)
    {
        Display = display;
        Value = value;
        Drop = drop;
        Activity = activity;
    }

    /// <summary>
    /// Determine whether the stage associated activity is closed
    /// </summary>
    /// <returns>Whether activity is closed</returns>
    public bool IsActivityClosed()
    {
        return Activity is { BeingOpen: false, IsResourceCollection: false };
    }

    /// <summary>
    /// Determine whether the stage is open
    /// </summary>
    /// <param name="dayOfWeek">Current day of week</param>
    /// <returns>Whether stage is open</returns>
    public bool IsStageOpen(DayOfWeek dayOfWeek)
    {
        if (Activity != null)
        {
            if (Activity.BeingOpen)
            {
                return true;
            }

            // expired activity
            if (!Activity.IsResourceCollection)
            {
                return false;
            }

            // expired resource activity, check open days
        }

        // resource stage
        if (OpenDaysOfWeek != null && OpenDaysOfWeek.Any())
        {
            return OpenDaysOfWeek.Contains(dayOfWeek);
        }

        // regular stage, always open
        return true;
    }

    /// <summary>
    /// Determine whether the stage is open or will open
    /// </summary>
    /// <returns>Whether stage is open</returns>
    public bool IsStageOpenOrWillOpen()
    {
        // 只有活动会过期且不开放
        if (Activity == null)
        {
            return true;
        }

        return !Activity.IsExpired ||
            Activity.IsResourceCollection;
    }
}
