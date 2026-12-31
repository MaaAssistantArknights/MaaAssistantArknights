// <copyright file="TutorialChallengeShopViewModel.cs" company="MaaAssistantArknights">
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
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Linq;
using System.Windows;
using MaaWpfGui.Helper;
using MaaWpfGui.Models.TutorialChallenge;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.Settings;
using Stylet;

namespace MaaWpfGui.ViewModels.Dialogs;

/// <summary>
/// 牛牛币商城视图模型。
/// </summary>
public class TutorialChallengeShopViewModel : PropertyChangedBase
{
    private readonly GrowlHelper.WindowTarget? _growlTarget;
    private bool _detached;

    /// <summary>
    /// Initializes a new instance of the <see cref="TutorialChallengeShopViewModel"/> class.
    /// </summary>
    /// <param name="window">显示商城的窗口，用于将兑换提示定向到商城窗内。</param>
    public TutorialChallengeShopViewModel(Window? window = null)
    {
        _growlTarget = window is null ? null : new GrowlHelper.WindowTarget(window, "TutorialChallengeShop");
        ShopItems = [.. TutorialChallengeShopItems.All.Select(item => new TutorialChallengeShopItemViewModel(item))];
        TutorialChallengeProgress.Changed += OnProgressChanged;
        SettingsViewModel.BackgroundSettings.PropertyChanged += OnBackgroundSettingsPropertyChanged;
        LocalizationHelper.LanguageChanged += OnLanguageChanged;
    }

    /// <summary>
    /// Gets 商城货架商品列表。
    /// </summary>
    public ObservableCollection<TutorialChallengeShopItemViewModel> ShopItems { get; }

    /// <summary>
    /// Gets 当前可用的牛牛币余额。
    /// </summary>
    public decimal CoinBalance => TutorialChallengeProgress.CoinCount;

    /// <summary>
    /// Gets 当前可用余额格式化文本。
    /// </summary>
    public string CoinBalanceText => TutorialChallengeProgress.FormatCoins(CoinBalance);

    /// <summary>
    /// 使用牛牛币兑换指定商品。
    /// </summary>
    /// <param name="item">商品卡片模型。</param>
    public void PurchaseItem(TutorialChallengeShopItemViewModel? item)
    {
        if (item is null || item.IsPurchased)
        {
            return;
        }

        if (!TutorialChallengeProgress.TryPurchase(item.Item.Id))
        {
            GrowlHelper.Warning(LocalizationHelper.GetString("Toolbox.TutorialChallenge.Shop.InsufficientCoins"), _growlTarget);
            RefreshAll();
            return;
        }

        GrowlHelper.Success(
            string.Format(
                LocalizationHelper.GetString("Toolbox.TutorialChallenge.Shop.PurchasedNotice"),
                item.Name),
            _growlTarget);
    }

    /// <summary>
    /// 启用已兑换的动态背景。
    /// </summary>
    /// <param name="item">商品卡片模型。</param>
    public void ActivateItem(TutorialChallengeShopItemViewModel? item)
    {
        if (item is null || !item.IsPurchased)
        {
            return;
        }

        if (item.Item.Kind == TutorialChallengeShopItemKind.InteractiveBackground)
        {
            SettingsViewModel.BackgroundSettings.ActivateInteractiveBackground(item.Item.Id);
        }
    }

    /// <summary>
    /// 停用当前动态背景，恢复原有静态壁纸。
    /// </summary>
    /// <param name="item">商品卡片模型。</param>
    public void DeactivateItem(TutorialChallengeShopItemViewModel? item)
    {
        if (item is null || !item.IsActive)
        {
            return;
        }

        if (item.Item.Kind == TutorialChallengeShopItemKind.InteractiveBackground)
        {
            SettingsViewModel.BackgroundSettings.DeactivateInteractiveBackground();
        }
    }

    /// <summary>
    /// 窗口关闭时解除全部全局事件订阅。
    /// </summary>
    public void Detach()
    {
        if (_detached)
        {
            return;
        }

        _detached = true;
        _growlTarget?.Detach();
        TutorialChallengeProgress.Changed -= OnProgressChanged;
        SettingsViewModel.BackgroundSettings.PropertyChanged -= OnBackgroundSettingsPropertyChanged;
        LocalizationHelper.LanguageChanged -= OnLanguageChanged;
    }

    private void OnProgressChanged(object? sender, EventArgs e)
    {
        Execute.OnUIThread(RefreshAll);
    }

    private void OnBackgroundSettingsPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(BackgroundSettingsUserControlModel.ActiveInteractiveBackgroundId) or null or "")
        {
            Execute.OnUIThread(RefreshAll);
        }
    }

    private void OnLanguageChanged()
    {
        Execute.OnUIThread(() =>
        {
            foreach (var item in ShopItems)
            {
                item.RefreshLocalization();
            }
        });
    }

    private void RefreshAll()
    {
        NotifyOfPropertyChange(nameof(CoinBalance));
        NotifyOfPropertyChange(nameof(CoinBalanceText));
        foreach (var item in ShopItems)
        {
            item.RefreshState();
        }
    }
}
