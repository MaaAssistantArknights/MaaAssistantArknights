// <copyright file="WorkshopOperatorDropHandler.cs" company="MaaAssistantArknights">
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

using System.Collections.ObjectModel;
using System.Windows;
using GongSolutions.Wpf.DragDrop;
using MaaWpfGui.ViewModels.Items;

namespace MaaWpfGui.Services;

/// <summary>
/// 加工站合成干员规则列表的拖动排序：同列表内直接 Move，顺序变化会同步回配置。
/// </summary>
/// <param name="rules">干员规则列表。</param>
public class WorkshopOperatorDropHandler(ObservableCollection<WorkshopOperatorItemViewModel> rules) : DefaultDropHandler
{
    /// <inheritdoc />
    public override void DragOver(IDropInfo dropInfo)
    {
        if (dropInfo.Data is WorkshopOperatorItemViewModel source && rules.Contains(source) &&
            dropInfo.TargetItem is WorkshopOperatorItemViewModel target && rules.Contains(target))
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
        if (dropInfo.Data is not WorkshopOperatorItemViewModel source ||
            dropInfo.TargetItem is not WorkshopOperatorItemViewModel target)
        {
            return;
        }
        var sourceIndex = rules.IndexOf(source);
        var targetIndex = rules.IndexOf(target);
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
            rules.Move(sourceIndex, targetIndex);
        }
    }
}
