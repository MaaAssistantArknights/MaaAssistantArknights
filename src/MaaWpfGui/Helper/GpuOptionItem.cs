// <copyright file="GpuOptionItem.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Utilities.ValueType;
using Stylet;

namespace MaaWpfGui.Helper;

/// <summary>
/// GPU 选项的 ComboBox 视图项。用 <see cref="Display"/>（本地化字符串）承载显示文本，
/// 用 <see cref="Value"/>（<see cref="GpuOption"/>）承载业务值。
/// 这样语言切换时只需刷新 <see cref="Display"/>，选中项引用保持稳定，
/// 避开 ComboBox 选中框依赖 <see cref="object.Equals(object)"/> 判等导致的刷新陷阱。
/// </summary>
public class GpuOptionItem(GpuOption option) : PropertyChangedBase, ISelectableItem
{
    public GpuOption Value { get; } = option;

    /// <summary>
    /// 透传底层 <see cref="GpuOption.IsSelectable"/>，供 XAML 绑定下拉项的可用状态。
    /// </summary>
    public bool IsEnabled => Value.IsSelectable;

    private string _display = FormatDisplay(option);

    public string Display
    {
        get => _display;
        set => SetAndNotify(ref _display, value);
    }

    /// <summary>
    /// 重新从底层 <see cref="GpuOption"/> 读取显示文本（语言切换时调用）。
    /// </summary>
    public void RefreshDisplay() => Display = FormatDisplay(Value);

    /// <summary>
    /// 通知绑定重新读取 <see cref="IsEnabled"/>（<see cref="GpuOption.AllowDeprecatedGpu"/> 变化时调用）。
    /// </summary>
    public void RefreshEnabled() => NotifyOfPropertyChange(nameof(IsEnabled));

    /// <summary>
    /// 显示文本由显卡名称与不可用原因的后缀组成；后缀只取决于显卡自身的状态，
    /// 解锁不受推荐的显卡后仍然保留，用户选择时能看到它存在兼容性问题。
    /// </summary>
    /// <param name="option">底层 GPU 选项。</param>
    /// <returns>拼接状态后缀后的显示文本。</returns>
    private static string FormatDisplay(GpuOption option) => option switch
    {
        GpuOption.EnableOption x when x.IsUnavailable => $"{x} ({LocalizationHelper.GetString("Settings.Performance.Gpu.UnavailableSuffix")})",
        GpuOption.EnableOption x when x.IsDeprecated => $"{x} ({LocalizationHelper.GetString("Settings.Performance.Gpu.DeprecatedSuffix")})",
        _ => option?.ToString() ?? "NULL",
    };
}
