// <copyright file="ComputerUsageEvaluator.cs" company="MaaAssistantArknights">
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
/// 纯函数判定层：把系统快照与用户设置映射为是否拦截。
/// </summary>
internal static class ComputerUsageEvaluator
{
    public const int MinThresholdMinutes = 1;

    public const int MaxThresholdMinutes = 60;

    public const int DefaultThresholdMinutes = 5;

    /// <summary>
    /// Evaluates whether the computer is in use.
    /// </summary>
    /// <param name="enabled">Whether the computer usage check is enabled for the checkpoint being evaluated (scheduled start or post actions).</param>
    /// <param name="thresholdMinutes">Idle threshold in minutes; clamped to 1-60.</param>
    /// <param name="snapshot">Latest probe snapshot, or <see langword="null"/> on failure.</param>
    /// <returns>The decision.</returns>
    public static ComputerUsageDecision Evaluate(bool enabled, int thresholdMinutes, ComputerUsageSnapshot? snapshot)
    {
        int threshold = Math.Clamp(thresholdMinutes, MinThresholdMinutes, MaxThresholdMinutes);
        if (!enabled)
        {
            return new ComputerUsageDecision(ComputerUsageReason.Disabled, ThresholdMinutes: threshold);
        }

        if (snapshot is null)
        {
            return new ComputerUsageDecision(ComputerUsageReason.DetectionFailed, ThresholdMinutes: threshold, FailureDetail: "no snapshot");
        }

        // 锁屏后用户必然不在使用，即使前台残留全屏窗口、空闲尚未达到阈值或其它探测项失败也按未使用处理，
        // 否则锁屏后可能无法自动睡眠。锁屏状态由 WTS 或同会话 LogonUI.exe 确认，不依赖其它探测项。
        if (snapshot.IsSessionLocked)
        {
            return new ComputerUsageDecision(ComputerUsageReason.LockedSession, snapshot.IdleSeconds, threshold);
        }

        if (!string.IsNullOrWhiteSpace(snapshot.FailureReason))
        {
            return new ComputerUsageDecision(ComputerUsageReason.DetectionFailed, snapshot.IdleSeconds, threshold, FailureDetail: snapshot.FailureReason);
        }

        if (snapshot.IdleSeconds < threshold * 60)
        {
            return new ComputerUsageDecision(ComputerUsageReason.RecentInput, snapshot.IdleSeconds, threshold);
        }

        if (snapshot.FullscreenApplication is { } app)
        {
            return new ComputerUsageDecision(ComputerUsageReason.FullscreenApplication, snapshot.IdleSeconds, threshold, app);
        }

        return new ComputerUsageDecision(ComputerUsageReason.Idle, snapshot.IdleSeconds, threshold);
    }
}
