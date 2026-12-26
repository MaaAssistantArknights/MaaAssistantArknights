// <copyright file="TaskQueueDropHandler.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.ViewModels;

namespace MaaWpfGui.Services;

/// <summary>
/// 在当前任务队列内按拖动的任务实例移动，重复任务也只移动选中的一行。
/// </summary>
public sealed class TaskQueueDropHandler : DefaultDropHandler
{
    /// <inheritdoc />
    public override void DragOver(IDropInfo dropInfo)
    {
        bool canMove = TryGetMove(dropInfo, out _, out _);
        dropInfo.Effects = canMove ? DragDropEffects.Move : DragDropEffects.None;
        dropInfo.DropTargetAdorner = canMove ? DropTargetAdorners.Insert : null;
    }

    /// <inheritdoc />
    public override void Drop(IDropInfo dropInfo)
    {
        if (TryGetMove(dropInfo, out int from, out int to))
        {
            ((ObservableCollection<TaskItemViewModel>)dropInfo.TargetCollection).Move(from, to);
        }
    }

    private static bool TryGetMove(IDropInfo dropInfo, out int from, out int to)
    {
        from = to = -1;
        if (dropInfo?.DragInfo?.SourceItem is not TaskItemViewModel item
            || dropInfo.TargetCollection is not ObservableCollection<TaskItemViewModel> tasks
            || !ReferenceEquals(dropInfo.DragInfo.SourceCollection, tasks)
            || !dropInfo.IsSameDragDropContextAsSource)
        {
            return false;
        }

        from = tasks.IndexOf(item);
        to = dropInfo.InsertIndex;
        if (from < 0 || to < 0 || to > tasks.Count)
        {
            return false;
        }

        if (to > from)
        {
            to--;
        }

        return from != to;
    }
}
