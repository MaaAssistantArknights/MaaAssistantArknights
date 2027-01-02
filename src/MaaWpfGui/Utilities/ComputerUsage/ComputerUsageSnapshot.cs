// <copyright file="ComputerUsageSnapshot.cs" company="MaaAssistantArknights">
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

namespace MaaWpfGui.Utilities.ComputerUsage;

/// <summary>
/// 一次电脑使用状态的原始快照。
/// </summary>
internal sealed record ComputerUsageSnapshot
{
    /// <summary>
    /// Gets the idle time reported by the system, in seconds.
    /// </summary>
    public int IdleSeconds { get; init; }

    /// <summary>
    /// Gets a value indicating whether the interactive session is locked (or on a non-default input desktop).
    /// </summary>
    public bool IsSessionLocked { get; init; }

    /// <summary>
    /// Gets the foreground fullscreen application, if any and if it is not MAA or an emulator.
    /// </summary>
    public FullscreenApplication? FullscreenApplication { get; init; }

    /// <summary>
    /// Gets the reason the snapshot could not be captured, or <see langword="null"/> when reliable.
    /// </summary>
    public string? FailureReason { get; init; }
}
