// <copyright file="WorkshopPlanDropHandler.cs" company="MaaAssistantArknights">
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

using System;
using System.Collections.ObjectModel;
using System.Windows;
using GongSolutions.Wpf.DragDrop;
using MaaWpfGui.ViewModels.Items;

namespace MaaWpfGui.Services;

/// <summary>
/// 加工站库存保持计划列表的拖动排序：同列表内直接 Move，顺序即合成优先级。
/// </summary>
/// <param name="plans">计划列表。</param>
/// <param name="onReordered">顺序变化后的回调（重新编号并同步回配置）。</param>
public class WorkshopPlanDropHandler(ObservableCollection<WorkshopPlanItemViewModel> plans, Action onReordered) : DefaultDropHandler
{
    /// <inheritdoc />
    public override void DragOver(IDropInfo dropInfo)
    {
        if (dropInfo.Data is WorkshopPlanItemViewModel source && plans.Contains(source) &&
            dropInfo.TargetItem is WorkshopPlanItemViewModel target && plans.Contains(target))
        {
            dropInfo.Effects = DragDropEffects.Move;
            dropInfo.DropTargetAdorner = DropTargetAdorners.Insert;
        }
        else
        {
            dropInfo.Effects = DragDropEffects.None;
        }
    }

    /// <inheritdoc />
    public override void Drop(IDropInfo dropInfo)
    {
        if (dropInfo.Data is not WorkshopPlanItemViewModel source ||
            dropInfo.TargetItem is not WorkshopPlanItemViewModel target)
        {
            return;
        }
        var sourceIndex = plans.IndexOf(source);
        var targetIndex = plans.IndexOf(target);
        if (sourceIndex < 0 || targetIndex < 0)
        {
            return;
        }
        if (dropInfo.InsertPosition.HasFlag(RelativeInsertPosition.AfterTargetItem))
        {
            targetIndex++;
        }
        if (sourceIndex < targetIndex)
        {
            targetIndex--;
        }
        if (sourceIndex != targetIndex)
        {
            plans.Move(sourceIndex, targetIndex);
            onReordered();
        }
    }
}
