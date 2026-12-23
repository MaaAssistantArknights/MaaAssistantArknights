// <copyright file="ISelectableItem.cs" company="MaaAssistantArknights">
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

namespace MaaWpfGui.Utilities.ValueType;

/// <summary>
/// 表示可供选择控件（如 ComboBox）区分可用状态的条目。
/// </summary>
public interface ISelectableItem
{
    /// <summary>
    /// Gets a value indicating whether the item can be selected.
    /// </summary>
    bool IsEnabled { get; }
}
