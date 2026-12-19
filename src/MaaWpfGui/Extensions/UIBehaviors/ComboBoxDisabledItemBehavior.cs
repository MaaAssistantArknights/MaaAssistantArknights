// <copyright file="ComboBoxDisabledItemBehavior.cs" company="MaaAssistantArknights">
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

using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using JetBrains.Annotations;
using MaaWpfGui.Utilities.ValueType;

namespace MaaWpfGui.Extensions.UIBehaviors;

/// <summary>
/// 补齐 WPF <see cref="ComboBox"/> 在下拉框闭合、容器未生成时对禁用项的键盘处理：
/// 方向键与首尾导航自动跳过不可选项，并在 ViewModel setter 拒绝禁用项赋值后同步恢复选中索引。
/// </summary>
public static class ComboBoxDisabledItemBehavior
{
    /// <summary>
    /// 附加到 <see cref="ComboBox"/>，启用闭合态禁用项跳过与索引同步。
    /// </summary>
    public static readonly DependencyProperty SkipDisabledItemsProperty =
        DependencyProperty.RegisterAttached(
            "SkipDisabledItems",
            typeof(bool),
            typeof(ComboBoxDisabledItemBehavior),
            new PropertyMetadata(false, OnSkipDisabledItemsChanged));

    /// <summary>
    /// Gets a value indicating whether disabled-item skipping is enabled.
    /// </summary>
    /// <param name="element">目标控件。</param>
    /// <returns>是否启用。</returns>
    [UsedImplicitly]
    public static bool GetSkipDisabledItems(DependencyObject element) =>
        (bool)element.GetValue(SkipDisabledItemsProperty);

    /// <summary>
    /// Sets a value indicating whether disabled-item skipping is enabled.
    /// </summary>
    /// <param name="element">目标控件。</param>
    /// <param name="value">是否启用。</param>
    public static void SetSkipDisabledItems(DependencyObject element, bool value) =>
        element.SetValue(SkipDisabledItemsProperty, value);

    private static void OnSkipDisabledItemsChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not ComboBox comboBox)
        {
            return;
        }

        comboBox.PreviewKeyDown -= OnPreviewKeyDown;
        comboBox.SelectionChanged -= OnSelectionChanged;

        if ((bool)e.NewValue)
        {
            comboBox.PreviewKeyDown += OnPreviewKeyDown;
            comboBox.SelectionChanged += OnSelectionChanged;
        }
    }

    private static void OnPreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (sender is not ComboBox { IsDropDownOpen: false, IsEditable: false } comboBox
            || Keyboard.Modifiers != ModifierKeys.None
            || comboBox.Items.Count == 0
            || !HasDisabledItems(comboBox))
        {
            return;
        }

        int targetIndex;
        switch (e.Key)
        {
            case Key.Down:
            case Key.Right:
            case Key.PageDown:
                targetIndex = FindSelectableIndex(comboBox, comboBox.SelectedIndex + 1, step: 1);
                break;
            case Key.Up:
            case Key.Left:
            case Key.PageUp:
                var start = comboBox.SelectedIndex < 0 ? comboBox.Items.Count - 1 : comboBox.SelectedIndex - 1;
                targetIndex = FindSelectableIndex(comboBox, start, step: -1);
                break;
            case Key.Home:
                targetIndex = FindSelectableIndex(comboBox, 0, step: 1);
                break;
            case Key.End:
                targetIndex = FindSelectableIndex(comboBox, comboBox.Items.Count - 1, step: -1);
                break;
            default:
                return;
        }

        if (targetIndex >= 0 && targetIndex != comboBox.SelectedIndex)
        {
            comboBox.SetCurrentValue(Selector.SelectedIndexProperty, targetIndex);
        }

        e.Handled = true;
    }

    private static void OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (sender is not ComboBox comboBox)
        {
            return;
        }

        // 若 ViewModel setter 拒绝了禁用项（如闭合态前缀搜索命中），SelectedItem 已保持原值，
        // 但 Selector 内部索引与选中框文本已指向被拒项，此处将索引同步回实际选中项
        if (e.AddedItems.Count > 0
            && !IsItemSelectable(e.AddedItems[0])
            && !ReferenceEquals(e.AddedItems[0], comboBox.SelectedItem))
        {
            var currentIndex = comboBox.Items.IndexOf(comboBox.SelectedItem);
            if (currentIndex >= 0)
            {
                comboBox.SetCurrentValue(Selector.SelectedIndexProperty, currentIndex);
            }
        }
    }

    private static bool HasDisabledItems(ComboBox comboBox)
    {
        for (var i = 0; i < comboBox.Items.Count; i++)
        {
            if (!IsItemSelectable(comboBox, i))
            {
                return true;
            }
        }

        return false;
    }

    private static int FindSelectableIndex(ComboBox comboBox, int startIndex, int step)
    {
        for (var i = startIndex; i >= 0 && i < comboBox.Items.Count; i += step)
        {
            if (IsItemSelectable(comboBox, i))
            {
                return i;
            }
        }

        return -1;
    }

    private static bool IsItemSelectable(ComboBox comboBox, int index)
    {
        if (index < 0 || index >= comboBox.Items.Count)
        {
            return false;
        }

        if (comboBox.ItemContainerGenerator.ContainerFromIndex(index) is UIElement container)
        {
            return container.IsEnabled;
        }

        return IsItemSelectable(comboBox.Items[index]);
    }

    private static bool IsItemSelectable(object? item) => item switch
    {
        UIElement element => element.IsEnabled,
        ISelectableItem selectable => selectable.IsEnabled,
        _ => true,
    };
}
