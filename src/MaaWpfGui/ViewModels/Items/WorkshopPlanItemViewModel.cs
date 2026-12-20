// <copyright file="WorkshopPlanItemViewModel.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.ViewModels.UserControl.TaskQueue;
using Stylet;

[assembly: PropertyChanged.FilterType("MaaWpfGui.ViewModels.Items.WorkshopPlanItemViewModel")]
[assembly: PropertyChanged.FilterType("MaaWpfGui.ViewModels.Items.WorkshopOperatorToggleViewModel")]

namespace MaaWpfGui.ViewModels.Items;

/// <summary>
/// 加工站库存保持计划项。
/// </summary>
/// <param name="materialId">材料 id。</param>
/// <param name="materialName">材料名。</param>
/// <param name="targetCount">目标数量。</param>
public partial class WorkshopPlanItemViewModel(string materialId, string materialName, int targetCount) : PropertyChangedBase
{
    public WorkshopPlanItemViewModel()
        : this(string.Empty, string.Empty, 0)
    {
    }

    public int Index { get; set; }

    public string Title => $"{Index + 1}: {MaterialName} ×{TargetCount.FormatNumber(false)}";

    /// <summary>
    /// 增删计划或语言切换后刷新 Title 显示。
    /// </summary>
    public void RefreshTitle() => NotifyOfPropertyChange(nameof(Title));

    public string MaterialId
    {
        get;
        set => SetAndNotify(ref field, value);
    } = materialId;

    public string MaterialName
    {
        get;
        set => SetAndNotify(ref field, value);
    } = string.IsNullOrEmpty(materialName) ? LocalizationHelper.GetString("Common.NotSelected") : materialName;

    public int TargetCount
    {
        get;
        set {
            SetAndNotify(ref field, value);
            NotifyOfPropertyChange(nameof(Title));
        }
    } = targetCount;
}
