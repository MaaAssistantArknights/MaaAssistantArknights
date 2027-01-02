// <copyright file="ComputerUsageReason.cs" company="MaaAssistantArknights">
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
/// 电脑使用状态的判定原因。
/// </summary>
internal enum ComputerUsageReason
{
    /// <summary>未判定（理论上不出现）。</summary>
    None,

    /// <summary>功能开关已关闭，不做判定。</summary>
    Disabled,

    /// <summary>已锁屏，按未使用处理。</summary>
    LockedSession,

    /// <summary>最近有键鼠活动，空闲时间未达到阈值。</summary>
    RecentInput,

    /// <summary>空闲达到阈值但前台有非 MAA、非模拟器的全屏应用。</summary>
    FullscreenApplication,

    /// <summary>空闲达到阈值且前台无非 MAA、非模拟器的全屏应用。</summary>
    Idle,

    /// <summary>检测失败，保守地按使用中处理。</summary>
    DetectionFailed,
}
