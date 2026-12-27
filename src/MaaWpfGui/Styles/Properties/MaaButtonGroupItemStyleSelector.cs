// <copyright file="MaaButtonGroupItemStyleSelector.cs" company="MaaAssistantArknights">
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
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Controls;
using HandyControl.Controls;
using HandyControl.Tools;

namespace MaaWpfGui.Styles.Properties;

/// <summary>
/// 包装 HandyControl 默认的 <see cref="ButtonGroupItemStyleSelector"/>，
/// 在保留分段圆角与边框规则的前提下，将子项默认与高亮背景统一为半透明 <c>RegionBrushOpacity25</c>。
/// </summary>
public sealed class MaaButtonGroupItemStyleSelector : ButtonGroupItemStyleSelector
{
    private readonly ConditionalWeakTable<Style, Style> _translucentStyles = new();

    /// <inheritdoc />
    public override Style? SelectStyle(object item, DependencyObject container)
    {
        var baseStyle = base.SelectStyle(item, container);
        if (baseStyle is null)
        {
            return null;
        }

        return _translucentStyles.GetValue(baseStyle, CreateTranslucentStyle);
    }

    private static Style CreateTranslucentStyle(Style baseStyle)
    {
        var style = new Style(baseStyle.TargetType, baseStyle);

        var brushRef = new DynamicResourceExtension("RegionBrushOpacity25");
        style.Setters.Add(new Setter(Control.BackgroundProperty, brushRef));
        style.Setters.Add(new Setter(VisualElement.HighlightBackgroundProperty, brushRef));
        style.Seal();
        return style;
    }
}
