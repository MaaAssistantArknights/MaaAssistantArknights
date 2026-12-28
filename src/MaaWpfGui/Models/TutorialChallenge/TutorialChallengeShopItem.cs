// <copyright file="TutorialChallengeShopItem.cs" company="MaaAssistantArknights">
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
using System.Windows.Media;

namespace MaaWpfGui.Models.TutorialChallenge;

/// <summary>
/// 牛牛币商城商品定义。
/// </summary>
public sealed class TutorialChallengeShopItem
{
    /// <summary>
    /// Initializes a new instance of the <see cref="TutorialChallengeShopItem"/> class.
    /// </summary>
    /// <param name="id">稳定持久化的商品标识。</param>
    /// <param name="kind">商品类别。</param>
    /// <param name="nameKey">商品名称本地化键。</param>
    /// <param name="descriptionKey">商品描述本地化键。</param>
    /// <param name="price">兑换所需牛牛币数量。</param>
    /// <param name="monetSeedColor">自动莫奈取色使用的代表主色。</param>
    public TutorialChallengeShopItem(
        string id,
        TutorialChallengeShopItemKind kind,
        string nameKey,
        string descriptionKey,
        decimal price,
        Color monetSeedColor)
    {
        Id = id;
        Kind = kind;
        NameKey = nameKey;
        DescriptionKey = descriptionKey;
        Price = price;
        MonetSeedColor = monetSeedColor;
    }

    /// <summary>
    /// Gets 商品唯一标识。
    /// </summary>
    public string Id { get; }

    /// <summary>
    /// Gets 商品类别。
    /// </summary>
    public TutorialChallengeShopItemKind Kind { get; }

    /// <summary>
    /// Gets 名称本地化键。
    /// </summary>
    public string NameKey { get; }

    /// <summary>
    /// Gets 描述本地化键。
    /// </summary>
    public string DescriptionKey { get; }

    /// <summary>
    /// Gets 兑换价格。
    /// </summary>
    public decimal Price { get; }

    /// <summary>
    /// Gets 自动莫奈取色代表主色。
    /// </summary>
    public Color MonetSeedColor { get; }
}
