// <copyright file="FullscreenApplication.cs" company="MaaAssistantArknights">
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

namespace MaaWpfGui.Utilities.ComputerUsage;

/// <summary>
/// 前台全屏应用的进程与窗口信息。
/// </summary>
/// <param name="ProcessName">进程名（不含扩展名）。</param>
/// <param name="WindowTitle">窗口标题，可能为空。</param>
/// <param name="ProcessId">进程 ID。</param>
internal sealed record FullscreenApplication(string ProcessName, string WindowTitle, uint ProcessId)
{
    /// <summary>
    /// Gets the display text used in logs.
    /// </summary>
    public string DisplayName {
        get {
            string title = string.Join(' ', (WindowTitle ?? string.Empty).Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
            if (title.Length > 80)
            {
                title = title[..80] + "...";
            }

            return string.IsNullOrEmpty(title) ? ProcessName : $"{ProcessName} - {title}";
        }
    }
}
