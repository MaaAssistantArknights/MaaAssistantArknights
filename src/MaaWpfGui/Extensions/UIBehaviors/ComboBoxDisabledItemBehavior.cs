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

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using JetBrains.Annotations;
using MaaWpfGui.Utilities.ValueType;
using Serilog;

namespace MaaWpfGui.Extensions.UIBehaviors;

/// <summary>
/// 补齐 WPF <see cref="ComboBox"/> 在容器未生成或前缀搜索场景下对禁用项的输入处理：
/// 方向键、首尾键、聚焦滚轮与文本前缀搜索均跳过不可选项，并在 ViewModel setter 拒绝禁用项赋值后同步恢复选中索引。
/// </summary>
public static class ComboBoxDisabledItemBehavior
{
    private const long TextSearchTimeoutMs = 1000;

    private static readonly ILogger _logger = Log.ForContext(typeof(ComboBoxDisabledItemBehavior));

    private static readonly Type? _itemNavigateArgsType =
        typeof(ItemsControl).GetNestedType("ItemNavigateArgs", BindingFlags.NonPublic);

    private static readonly ConstructorInfo? _itemNavigateArgsCtor =
        _itemNavigateArgsType?.GetConstructor(
            BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public,
            binder: null,
            types: [typeof(InputDevice), typeof(ModifierKeys)],
            modifiers: null);

    private static readonly MethodInfo? _navigateToItemMethod =
        _itemNavigateArgsType is null
            ? null
            : typeof(ItemsControl).GetMethod(
                "NavigateToItem",
                BindingFlags.Instance | BindingFlags.NonPublic,
                binder: null,
                types: [typeof(object), typeof(int), _itemNavigateArgsType],
                modifiers: null);

    private static readonly PropertyInfo? _highlightedElementProperty =
        typeof(ComboBox).GetProperty("HighlightedElement", BindingFlags.Instance | BindingFlags.NonPublic);

    private static readonly HashSet<ComboBox> _revertingComboBoxes = [];
    private static readonly ConditionalWeakTable<ComboBox, TextSearchState> _textSearchStates = [];

    /// <summary>
    /// 附加到 <see cref="ComboBox"/>，启用禁用项跳过与索引同步。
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
        comboBox.PreviewTextInput -= OnPreviewTextInput;
        comboBox.SelectionChanged -= OnSelectionChanged;
        comboBox.Loaded -= OnComboBoxLoaded;
        comboBox.PreviewMouseWheel -= OnPreviewMouseWheel;

        if ((bool)e.NewValue)
        {
            comboBox.PreviewKeyDown += OnPreviewKeyDown;
            comboBox.PreviewTextInput += OnPreviewTextInput;
            comboBox.SelectionChanged += OnSelectionChanged;

            // 延迟到 Loaded 挂载滚轮处理，保证晚于 XAML 中显式声明的 PreviewMouseWheel（如 DisableComboBoxScrollWhenClosed）
            if (comboBox.IsLoaded)
            {
                comboBox.PreviewMouseWheel += OnPreviewMouseWheel;
            }
            else
            {
                comboBox.Loaded += OnComboBoxLoaded;
            }
        }
    }

    private static void OnComboBoxLoaded(object sender, RoutedEventArgs e)
    {
        if (sender is ComboBox comboBox)
        {
            comboBox.PreviewMouseWheel -= OnPreviewMouseWheel;
            comboBox.PreviewMouseWheel += OnPreviewMouseWheel;
        }
    }

    private static void OnPreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key is not (Key.Down or Key.Right or Key.Up or Key.Left or Key.Home or Key.End))
        {
            return;
        }

        // 与 WPF ComboBox.KeyDownHandler 一致：仅放行 Alt 组合键（开关下拉框），拦截 Ctrl/Shift 导航；
        // Left/Right/Home/End 在可编辑状态下留给内部文本框移动光标，Up/Down 仍会切换选项
        if ((Keyboard.Modifiers & ModifierKeys.Alt) != 0
            || sender is not ComboBox { IsDropDownOpen: false } comboBox
            || (comboBox.IsEditable && e.Key is not (Key.Up or Key.Down))
            || comboBox.Items.Count == 0
            || !HasDisabledItems(comboBox))
        {
            return;
        }

        var targetIndex = e.Key switch
        {
            Key.Down or Key.Right => FindSelectableIndex(comboBox, comboBox.SelectedIndex + 1, step: 1),
            Key.Up or Key.Left => FindPreviousSelectableIndex(comboBox),
            Key.Home => FindSelectableIndex(comboBox, 0, step: 1),
            Key.End => FindSelectableIndex(comboBox, comboBox.Items.Count - 1, step: -1),
            _ => -1,
        };

        if (targetIndex >= 0 && targetIndex != comboBox.SelectedIndex)
        {
            comboBox.SetCurrentValue(Selector.SelectedIndexProperty, targetIndex);
        }

        e.Handled = true;
    }

    private static void OnPreviewMouseWheel(object sender, MouseWheelEventArgs e)
    {
        if (e.Handled
            || e.Delta == 0
            || sender is not ComboBox { IsDropDownOpen: false, IsKeyboardFocusWithin: true } comboBox
            || comboBox.Items.Count == 0
            || !HasDisabledItems(comboBox))
        {
            return;
        }

        var targetIndex = e.Delta > 0
            ? FindPreviousSelectableIndex(comboBox)
            : FindSelectableIndex(comboBox, comboBox.SelectedIndex + 1, step: 1);

        if (targetIndex >= 0 && targetIndex != comboBox.SelectedIndex)
        {
            comboBox.SetCurrentValue(Selector.SelectedIndexProperty, targetIndex);
        }

        e.Handled = true;
    }

    private static void OnPreviewTextInput(object sender, TextCompositionEventArgs e)
    {
        if (e.Handled
            || string.IsNullOrEmpty(e.Text)
            || e.Text.All(char.IsControl)
            || sender is not ComboBox { IsEditable: false, IsTextSearchEnabled: true } comboBox
            || comboBox.Items.Count == 0
            || !HasDisabledItems(comboBox))
        {
            return;
        }

        var now = Environment.TickCount64;
        var state = _textSearchStates.GetOrCreateValue(comboBox);
        if (now - state.LastInputTickMs > TextSearchTimeoutMs)
        {
            state.Prefix = string.Empty;
        }

        state.LastInputTickMs = now;

        var comparison = comboBox.IsTextSearchCaseSensitive
            ? StringComparison.CurrentCulture
            : StringComparison.CurrentCultureIgnoreCase;

        var anchorIndex = GetSearchAnchorIndex(comboBox);
        int matchIndex;
        if (state.Prefix.Length > 0)
        {
            var extendedPrefix = state.Prefix + e.Text;
            var startFromCurrent = Math.Max(0, anchorIndex);
            matchIndex = FindSelectableByPrefix(comboBox, extendedPrefix, startFromCurrent, comparison);
            if (matchIndex >= 0)
            {
                state.Prefix = extendedPrefix;
            }
            else
            {
                // 延续前缀未命中时按单字从下一项循环查找（支持连续按同首字母在可用项间切换）
                var startFromNext = (anchorIndex + 1) % comboBox.Items.Count;
                matchIndex = FindSelectableByPrefix(comboBox, e.Text, startFromNext, comparison);
                state.Prefix = matchIndex >= 0 ? e.Text : string.Empty;
            }
        }
        else
        {
            var startFromNext = (anchorIndex + 1) % comboBox.Items.Count;
            matchIndex = FindSelectableByPrefix(comboBox, e.Text, startFromNext, comparison);
            state.Prefix = matchIndex >= 0 ? e.Text : string.Empty;
        }

        if (matchIndex >= 0)
        {
            if (comboBox.IsDropDownOpen)
            {
                FocusDropDownItem(comboBox, matchIndex);
            }
            else if (matchIndex != comboBox.SelectedIndex)
            {
                comboBox.SetCurrentValue(Selector.SelectedIndexProperty, matchIndex);
            }
        }

        // 无论是否命中可用项均吞掉事件，防止 WPF 内置 TextSearch 在后续 TextInput 阶段选中或高亮禁用项
        e.Handled = true;
    }

    private static void OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (sender is not ComboBox comboBox || _revertingComboBoxes.Contains(comboBox) || e.AddedItems.Count == 0)
        {
            return;
        }

        var added = e.AddedItems[0];
        if (IsItemSelectable(comboBox, added))
        {
            return;
        }

        // 仅在 ViewModel setter 明确拒绝禁用项赋值（SelectedItem 已拉回原值、但内部索引仍停留在被拒项）时恢复索引，
        // 避免误回滚档案切换或程序化加载的历史禁用配置
        if (ReferenceEquals(added, comboBox.SelectedItem))
        {
            return;
        }

        var restoreIndex = comboBox.SelectedItem is null ? -1 : comboBox.Items.IndexOf(comboBox.SelectedItem);
        if (restoreIndex == comboBox.SelectedIndex)
        {
            return;
        }

        _revertingComboBoxes.Add(comboBox);
        try
        {
            comboBox.SetCurrentValue(Selector.SelectedIndexProperty, restoreIndex);
        }
        finally
        {
            _revertingComboBoxes.Remove(comboBox);
        }
    }

    private static int GetSearchAnchorIndex(ComboBox comboBox)
    {
        if (comboBox.IsDropDownOpen)
        {
            if (TryGetHighlightedElement(comboBox) is { } highlighted)
            {
                var highlightedIndex = comboBox.ItemContainerGenerator.IndexFromContainer(highlighted);
                if (highlightedIndex >= 0)
                {
                    return highlightedIndex;
                }
            }

            if (Keyboard.FocusedElement is DependencyObject focused)
            {
                var container = ItemsControl.ContainerFromElement(comboBox, focused);
                if (container is not null)
                {
                    var focusedIndex = comboBox.ItemContainerGenerator.IndexFromContainer(container);
                    if (focusedIndex >= 0)
                    {
                        return focusedIndex;
                    }
                }
            }
        }

        return comboBox.SelectedIndex;
    }

    private static ComboBoxItem? TryGetHighlightedElement(ComboBox comboBox)
    {
        if (_highlightedElementProperty is null)
        {
            return null;
        }

        try
        {
            return _highlightedElementProperty.GetValue(comboBox) as ComboBoxItem;
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to read ComboBox HighlightedElement");
            return null;
        }
    }

    private static void FocusDropDownItem(ComboBox comboBox, int index)
    {
        // 优先走 WPF 内部 ItemsControl.NavigateToItem（与原生 TextSearch 同路径），
        // 一次性完成虚拟化滚动、容器聚焦与 ComboBox.HighlightedInfo 同步，避免按 Enter 或方向键时仍使用旧高亮项
        if (_navigateToItemMethod is not null && _itemNavigateArgsCtor is not null)
        {
            try
            {
                var navArgs = _itemNavigateArgsCtor.Invoke([Keyboard.PrimaryDevice, Keyboard.Modifiers]);
                _navigateToItemMethod.Invoke(comboBox, [comboBox.Items[index], index, navArgs]);
                return;
            }
            catch (Exception ex)
            {
                _logger.Debug(ex, "Failed to navigate ComboBox item via internal NavigateToItem; falling back to public API");
            }
        }

        var cbi = comboBox.ItemContainerGenerator.ContainerFromIndex(index) as ComboBoxItem;
        if (cbi is null && FindVirtualizingPanel(comboBox) is { } panel)
        {
            try
            {
                panel.BringIndexIntoViewPublic(index);
                panel.UpdateLayout();
                cbi = comboBox.ItemContainerGenerator.ContainerFromIndex(index) as ComboBoxItem;
            }
            catch (Exception ex)
            {
                _logger.Debug(ex, "Failed to bring virtualized ComboBox item {Index} into view", index);
            }
        }

        if (cbi is not null)
        {
            cbi.BringIntoView();
            cbi.Focus();
        }
    }

    private static VirtualizingPanel? FindVirtualizingPanel(ComboBox comboBox)
    {
        if (comboBox.Template?.FindName("PART_Popup", comboBox) is Popup { Child: { } popupChild })
        {
            if (FindItemsHostVirtualizingPanel(popupChild, comboBox) is { } popupPanel)
            {
                return popupPanel;
            }
        }

        return FindItemsHostVirtualizingPanel(comboBox, comboBox);
    }

    private static VirtualizingPanel? FindItemsHostVirtualizingPanel(DependencyObject root, ComboBox owner)
    {
        if (root is VirtualizingPanel { IsItemsHost: true } panel
            && ReferenceEquals(ItemsControl.GetItemsOwner(panel), owner))
        {
            return panel;
        }

        var count = VisualTreeHelper.GetChildrenCount(root);
        for (var i = 0; i < count; i++)
        {
            if (FindItemsHostVirtualizingPanel(VisualTreeHelper.GetChild(root, i), owner) is { } child)
            {
                return child;
            }
        }

        return null;
    }

    private static int FindSelectableByPrefix(ComboBox comboBox, string prefix, int startIndex, StringComparison comparison)
    {
        var count = comboBox.Items.Count;
        for (var offset = 0; offset < count; offset++)
        {
            var index = (startIndex + offset) % count;
            if (!IsItemSelectable(comboBox, index))
            {
                continue;
            }

            if (GetItemText(comboBox, comboBox.Items[index]).StartsWith(prefix, comparison))
            {
                return index;
            }
        }

        return -1;
    }

    private static string GetItemText(ComboBox comboBox, object? item)
    {
        if (item is null)
        {
            return string.Empty;
        }

        if (item is DependencyObject dependencyObject)
        {
            var attachedText = TextSearch.GetText(dependencyObject);
            if (!string.IsNullOrEmpty(attachedText))
            {
                return attachedText;
            }
        }

        var textPath = TextSearch.GetTextPath(comboBox);
        if (string.IsNullOrEmpty(textPath))
        {
            textPath = comboBox.DisplayMemberPath;
        }

        if (!string.IsNullOrEmpty(textPath))
        {
            var current = item;
            foreach (var segment in textPath.Split('.'))
            {
                if (current is null)
                {
                    break;
                }

                current = current.GetType().GetProperty(segment)?.GetValue(current);
            }

            if (current is not null)
            {
                return current.ToString() ?? string.Empty;
            }
        }

        if (item is ContentControl contentControl)
        {
            return contentControl.Content?.ToString() ?? string.Empty;
        }

        return item.ToString() ?? string.Empty;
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

    private static int FindPreviousSelectableIndex(ComboBox comboBox) =>
        comboBox.SelectedIndex > 0 ? FindSelectableIndex(comboBox, comboBox.SelectedIndex - 1, step: -1) : -1;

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

    private static bool IsItemSelectable(ComboBox comboBox, object? item)
    {
        if (item is not null && comboBox.ItemContainerGenerator.ContainerFromItem(item) is UIElement container)
        {
            return container.IsEnabled;
        }

        return IsItemSelectable(item);
    }

    private static bool IsItemSelectable(object? item) => item switch
    {
        UIElement element => element.IsEnabled,
        ISelectableItem selectable => selectable.IsEnabled,
        _ => true,
    };

    private sealed class TextSearchState
    {
        public string Prefix { get; set; } = string.Empty;

        public long LastInputTickMs { get; set; }
    }
}
