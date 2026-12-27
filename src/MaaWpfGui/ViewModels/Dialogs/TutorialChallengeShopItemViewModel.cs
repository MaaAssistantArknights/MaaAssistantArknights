// <copyright file="TutorialChallengeShopItemViewModel.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Helper;
using MaaWpfGui.Models.TutorialChallenge;
using MaaWpfGui.ViewModels.UI;
using Stylet;

namespace MaaWpfGui.ViewModels.Dialogs;

/// <summary>
/// 牛牛币商城单件商品卡片模型。
/// </summary>
public sealed class TutorialChallengeShopItemViewModel : PropertyChangedBase
{
    /// <summary>
    /// Initializes a new instance of the <see cref="TutorialChallengeShopItemViewModel"/> class.
    /// </summary>
    /// <param name="item">商品定义。</param>
    public TutorialChallengeShopItemViewModel(TutorialChallengeShopItem item)
    {
        Item = item;
    }

    /// <summary>
    /// Gets 商品静态定义。
    /// </summary>
    public TutorialChallengeShopItem Item { get; }

    /// <summary>
    /// Gets 商品本地化名称。
    /// </summary>
    public string Name => LocalizationHelper.GetString(Item.NameKey);

    /// <summary>
    /// Gets 商品本地化简介。
    /// </summary>
    public string Description => LocalizationHelper.GetString(Item.DescriptionKey);

    /// <summary>
    /// Gets 按商品类别提供的切换或使用位置说明；无需说明时返回 null。
    /// </summary>
    public string? KindHint => Item.Kind switch
    {
        TutorialChallengeShopItemKind.InteractiveBackground => LocalizationHelper.GetString("Toolbox.TutorialChallenge.Shop.Kind.InteractiveBackground.Hint"),
        _ => null,
    };

    /// <summary>
    /// Gets a value indicating whether 是否展示商品类别补充说明。
    /// </summary>
    public bool HasKindHint => !string.IsNullOrEmpty(KindHint);

    /// <summary>
    /// Gets 价格展示文本。
    /// </summary>
    public string PriceText => TutorialChallengeProgress.FormatCoins(Item.Price);

    /// <summary>
    /// Gets a value indicating whether 商品是否已兑换。
    /// </summary>
    public bool IsPurchased => TutorialChallengeProgress.IsPurchased(Item.Id);

    /// <summary>
    /// Gets a value indicating whether 该动态背景当前是否正在使用。
    /// </summary>
    public bool IsActive =>
        Item.Kind == TutorialChallengeShopItemKind.InteractiveBackground
        && string.Equals(SettingsViewModel.BackgroundSettings.ActiveInteractiveBackgroundId, Item.Id, StringComparison.Ordinal);

    /// <summary>
    /// Gets a value indicating whether 当前余额足够兑换该商品。
    /// </summary>
    public bool CanPurchase => !IsPurchased && TutorialChallengeProgress.CoinCount >= Item.Price;

    /// <summary>
    /// Gets a value indicating whether 是否显示兑换按钮。
    /// </summary>
    public bool ShowPurchaseButton => !IsPurchased;

    /// <summary>
    /// Gets a value indicating whether 是否显示启用按钮。
    /// </summary>
    public bool ShowActivateButton => IsPurchased && !IsActive;

    /// <summary>
    /// Gets a value indicating whether 是否显示停用按钮。
    /// </summary>
    public bool ShowDeactivateButton => IsPurchased && IsActive;

    /// <summary>
    /// Gets a value indicating whether 是否显示已拥有徽章。
    /// </summary>
    public bool ShowOwnedBadge => IsPurchased && !IsActive;

    /// <summary>
    /// Gets 兑换按钮悬浮提示；余额不足时说明原因。
    /// </summary>
    public string? PurchaseToolTip =>
        !IsPurchased && !CanPurchase
            ? LocalizationHelper.GetString("Toolbox.TutorialChallenge.Shop.InsufficientCoins")
            : null;

    /// <summary>
    /// 刷新购买状态、启用状态与按钮可用性。
    /// </summary>
    public void RefreshState()
    {
        NotifyOfPropertyChange(nameof(IsPurchased));
        NotifyOfPropertyChange(nameof(IsActive));
        NotifyOfPropertyChange(nameof(CanPurchase));
        NotifyOfPropertyChange(nameof(ShowPurchaseButton));
        NotifyOfPropertyChange(nameof(ShowActivateButton));
        NotifyOfPropertyChange(nameof(ShowDeactivateButton));
        NotifyOfPropertyChange(nameof(ShowOwnedBadge));
        NotifyOfPropertyChange(nameof(PurchaseToolTip));
    }

    /// <summary>
    /// 切换语言时刷新所有本地化文案。
    /// </summary>
    public void RefreshLocalization()
    {
        NotifyOfPropertyChange(nameof(Name));
        NotifyOfPropertyChange(nameof(Description));
        NotifyOfPropertyChange(nameof(KindHint));
        NotifyOfPropertyChange(nameof(HasKindHint));
        NotifyOfPropertyChange(nameof(PurchaseToolTip));
    }
}
