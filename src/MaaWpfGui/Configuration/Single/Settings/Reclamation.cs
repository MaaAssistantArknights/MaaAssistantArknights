// <copyright file="Reclamation.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Models;
using static MaaWpfGui.Configuration.Factory.ConfigFactory;

namespace MaaWpfGui.Configuration.Single.Settings;

/// <summary>
/// 生息演算设置
/// </summary>
public class Reclamation : NotifyPropertyChangedWithValue
{
    public void EventBinding(string prefix)
    {
        PropertyChanged += Handler.OnPropertyChangedFactory(prefix);
    }

    public ReclamationTheme Theme { get; set; } = ReclamationTheme.Tales;

    /// <summary>
    /// Gets or sets 生息演算模式
    /// </summary>
    public ReclamationMode Mode { get; set; } = ReclamationMode.ProsperityInSave;

    /// <summary>
    /// Gets or sets 要组装的支援道具
    /// </summary>
    public string ToolToCraft { get; set; } = string.Empty;

    public int IncrementMode { get; set; }

    /// <summary>
    /// Gets or sets 单次最大制造轮数
    /// </summary>
    public int MaxCraftCountPerRound { get; set; } = 16;

    /// <summary>
    /// Gets or sets a value indicating whether 商店购物
    /// </summary>
    public bool ClearStore { get; set; } = true;
}

public enum ReclamationTheme
{
    /// <summary>
    /// 沙中之火
    /// </summary>
    Fire,

    /// <summary>
    /// 沙洲遗闻
    /// </summary>
    Tales,

    /// <summary>
    /// 重启锚点（RELAUNCH ANCHOR）
    /// </summary>
    RelaunchAnchor,
}

[Flags]
public enum ReclamationMode
{
    /// <summary>
    /// #沙洲遗闻, 无存档，通过进出关卡刷生息点数
    /// </summary>
    ProsperityNoSave = 0,

    /// <summary>
    /// #沙洲遗闻, 有存档，通过组装支援道具刷生息点数
    /// </summary>
    ProsperityInSave = 1,

    /// <summary>
    /// Advance days in an existing Tales save to farm supplies and points.
    /// </summary>
    ResourceInSave = 2,

    /// <summary>
    /// #重启锚点, RA-1
    /// </summary>
    RA1 = 1 << 4,

    /// <summary>
    /// #重启锚点, RA-15
    /// </summary>
    RA15 = 2 << 4,

    /// <summary>
    /// #重启锚点, RA-4
    /// </summary>
    RA4 = 3 << 4,
}
