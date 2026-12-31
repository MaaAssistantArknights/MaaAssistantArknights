// <copyright file="TutorialChallengeShopView.xaml.cs" company="MaaAssistantArknights">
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
using Growl = HandyControl.Controls.Growl;

namespace MaaWpfGui.Views.Dialogs;

/// <summary>
/// TutorialChallengeShopView.xaml 的交互逻辑
/// </summary>
public partial class TutorialChallengeShopView
{
    /// <summary>
    /// Initializes a new instance of the <see cref="TutorialChallengeShopView"/> class.
    /// </summary>
    public TutorialChallengeShopView()
    {
        InitializeComponent();
    }

    /// <inheritdoc/>
    protected override void OnClosed(EventArgs e)
    {
        // 先执行 Closed 订阅链（由 WindowTarget.Detach 在 token 仍有效时清空通知），再注销容器 token
        base.OnClosed(e);
        Growl.SetToken(ShopGrowlPanel, null);
    }
}
