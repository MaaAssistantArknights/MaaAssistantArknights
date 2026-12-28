// <copyright file="WorkshopMaterialOption.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Helper;

namespace MaaWpfGui.ViewModels.Items;

/// <summary>
/// 加工站材料下拉项：材料 id、显示名、品质底色资源键。
/// </summary>
public class WorkshopMaterialOption
{
    public WorkshopMaterialOption(string materialId)
    {
        Value = materialId;
        Display = ItemListHelper.GetItemName(materialId) ?? materialId;
        var rarity = ItemListHelper.ArkItems.TryGetValue(materialId, out var item) ? item.Rarity ?? 0 : 0;
        BrushKey = $"ItemRarityBrush.{rarity}";
    }

    public string Value { get; }

    public string Display { get; }

    /// <summary>
    /// Gets 品质底色资源键（ItemRarityBrush.0..5）。
    /// </summary>
    public string BrushKey { get; }
}
