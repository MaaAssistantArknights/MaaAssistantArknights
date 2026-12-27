// <copyright file="TutorialChallengeShopItems.cs" company="MaaAssistantArknights">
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
using System.Windows.Media;

namespace MaaWpfGui.Models.TutorialChallenge;

/// <summary>
/// 牛牛币商城静态商品注册表。
/// </summary>
public static class TutorialChallengeShopItems
{
    /// <summary>
    /// 动态背景：凝视。
    /// </summary>
    public const string InteractiveGazeId = "InteractiveBackground.Gaze";

    /// <summary>
    /// 动态背景：帕拉斯的凝视。
    /// </summary>
    public const string InteractivePallasGazeId = "InteractiveBackground.PallasGaze";

    /// <summary>
    /// 动态背景：群友。
    /// </summary>
    public const string InteractivePigGazeId = "InteractiveBackground.PigGaze";

    /// <summary>
    /// Gets 商城全部在架商品，展示顺序与本表一致。
    /// </summary>
    public static IReadOnlyList<TutorialChallengeShopItem> All { get; } =
    [
        new(
            id: InteractiveGazeId,
            kind: TutorialChallengeShopItemKind.InteractiveBackground,
            nameKey: "Toolbox.TutorialChallenge.Shop.Item.Gaze.Name",
            descriptionKey: "Toolbox.TutorialChallenge.Shop.Item.Gaze.Desc",
            price: 3.25m,
            monetSeedColor: Color.FromRgb(0xF5, 0xC7, 0x31)),

        new(
            id: InteractivePallasGazeId,
            kind: TutorialChallengeShopItemKind.InteractiveBackground,
            nameKey: "Toolbox.TutorialChallenge.Shop.Item.PallasGaze.Name",
            descriptionKey: "Toolbox.TutorialChallenge.Shop.Item.PallasGaze.Desc",
            price: 7.99m,
            monetSeedColor: Color.FromRgb(0x5B, 0x9A, 0x82)),

        new(
            id: InteractivePigGazeId,
            kind: TutorialChallengeShopItemKind.InteractiveBackground,
            nameKey: "Toolbox.TutorialChallenge.Shop.Item.PigGaze.Name",
            descriptionKey: "Toolbox.TutorialChallenge.Shop.Item.PigGaze.Desc",
            price: 3.25m,
            monetSeedColor: Color.FromRgb(0xF4, 0x96, 0x7E)),
    ];

    /// <summary>
    /// 按标识查找商品。
    /// </summary>
    /// <param name="id">商品标识。</param>
    /// <returns>匹配的商品；未找到时返回 null。</returns>
    public static TutorialChallengeShopItem? FindById(string? id)
    {
        if (string.IsNullOrEmpty(id))
        {
            return null;
        }

        return All.FirstOrDefault(item => string.Equals(item.Id, id, StringComparison.Ordinal));
    }
}
