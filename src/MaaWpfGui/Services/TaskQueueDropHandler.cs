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
using GongSolutions.Wpf.DragDrop;
using MaaWpfGui.ViewModels;

namespace MaaWpfGui.Services;

/// <summary>
/// 在当前任务队列内按拖动的任务实例移动，重复任务也只移动选中的一行。
/// </summary>
public sealed class TaskQueueDropHandler : DefaultDropHandler
{
    /// <inheritdoc />
    public override void Drop(IDropInfo dropInfo)
    {
        if (dropInfo?.DragInfo?.SourceItem is not TaskItemViewModel item
            || dropInfo.TargetCollection is not ObservableCollection<TaskItemViewModel> tasks
            || !ReferenceEquals(dropInfo.DragInfo.SourceCollection, tasks)
            || !dropInfo.IsSameDragDropContextAsSource)
        {
            return;
        }

        int from = tasks.IndexOf(item);
        int to = dropInfo.InsertIndex;
        if (from < 0 || to < 0 || to > tasks.Count)
        {
            return;
        }

        if (to > from)
        {
            to--;
        }

        if (from != to)
        {
            tasks.Move(from, to);
        }
    }
}
