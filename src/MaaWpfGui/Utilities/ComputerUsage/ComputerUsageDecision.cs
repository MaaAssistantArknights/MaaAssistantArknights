// <copyright file="ComputerUsageDecision.cs" company="MaaAssistantArknights">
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
/// 一次电脑使用判定的结果。
/// </summary>
/// <param name="Reason">判定原因。</param>
/// <param name="IdleSeconds">系统上报的空闲秒数。</param>
/// <param name="ThresholdMinutes">生效的空闲阈值（分钟）。</param>
/// <param name="FullscreenApplication">前台全屏应用。</param>
/// <param name="FailureDetail">检测失败的细节。</param>
internal sealed record ComputerUsageDecision(
    ComputerUsageReason Reason,
    int IdleSeconds = 0,
    int ThresholdMinutes = 0,
    FullscreenApplication? FullscreenApplication = null,
    string? FailureDetail = null)
{
    /// <summary>
    /// Gets a value indicating whether an actual user activity was detected.
    /// </summary>
    public bool IsComputerInUse => Reason is ComputerUsageReason.RecentInput or ComputerUsageReason.FullscreenApplication;

    /// <summary>
    /// Gets a value indicating whether detection failed and must be treated as in use.
    /// </summary>
    public bool IsDetectionFailure => Reason == ComputerUsageReason.DetectionFailed;

    /// <summary>
    /// Gets a value indicating whether the caller must skip the scheduled start or disruptive post actions.
    /// </summary>
    public bool ShouldIntercept => IsComputerInUse || IsDetectionFailure;

    /// <summary>
    /// Gets a concise English reason for Serilog diagnostics.
    /// </summary>
    public string DiagnosticReason {
        get {
            return Reason switch {
                ComputerUsageReason.RecentInput => $"recent keyboard or mouse activity (idle {IdleSeconds}s, threshold {ThresholdMinutes}min)",
                ComputerUsageReason.FullscreenApplication => $"foreground fullscreen application {FullscreenApplication?.DisplayName ?? "unknown"} is running",
                ComputerUsageReason.DetectionFailed => $"usage detection failed: {FailureDetail ?? "unknown error"}",
                ComputerUsageReason.LockedSession => "session is locked",
                ComputerUsageReason.Idle => $"idle for {IdleSeconds}s (threshold {ThresholdMinutes}min) with no foreground fullscreen application",
                ComputerUsageReason.Disabled => "computer usage check is disabled",
                _ => "unknown computer usage state",
            };
        }
    }
}
