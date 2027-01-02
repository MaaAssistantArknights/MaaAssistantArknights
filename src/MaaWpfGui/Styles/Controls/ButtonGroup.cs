// <copyright file="ButtonGroup.cs" company="MaaAssistantArknights">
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
using System.Windows.Automation.Peers;

namespace MaaWpfGui.Styles.Controls;

/// <summary>
/// 保留 <see cref="HandyControl.Controls.ButtonGroup"/> 的分段布局与样式，同时绕开
/// <see cref="System.Windows.Controls.ItemsControl"/> 默认创建的内部封装 Peer
/// （会将子按钮包装为无交互 Pattern 的 DataItem），使子按钮以原生控件类型和 Pattern 暴露给 UIA。
/// </summary>
public class ButtonGroup : HandyControl.Controls.ButtonGroup
{
    /// <summary>
    /// 返回基于 <see cref="FrameworkElementAutomationPeer"/> 的分组 Peer，按可视树暴露内部子按钮。
    /// 不能返回 <see langword="null"/>，否则 WPF 的 <c>UIElement.CreateAutomationPeer</c> 会回落到
    /// <see cref="System.Windows.Controls.ItemsControl"/> 的内部封装实现。
    /// </summary>
    /// <returns>用于本按钮组的 <see cref="AutomationPeer"/> 实例。</returns>
    protected override AutomationPeer OnCreateAutomationPeer() => new ButtonGroupAutomationPeer(this);

    private sealed class ButtonGroupAutomationPeer(ButtonGroup owner) : FrameworkElementAutomationPeer(owner)
    {
        protected override string GetClassNameCore() => nameof(ButtonGroup);

        protected override AutomationControlType GetAutomationControlTypeCore() => AutomationControlType.Group;
    }
}
