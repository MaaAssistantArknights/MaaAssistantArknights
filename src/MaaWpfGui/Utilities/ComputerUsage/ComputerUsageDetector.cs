// <copyright file="ComputerUsageDetector.cs" company="MaaAssistantArknights">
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
using System.Threading.Tasks;

namespace MaaWpfGui.Utilities.ComputerUsage;

/// <summary>
/// 在后台抓取快照并给出判定，带超时与异常兜底（失败一律按使用中处理）。
/// </summary>
internal sealed class ComputerUsageDetector
{
    /// <summary>
    /// The default timeout for a single probe.
    /// </summary>
    public static readonly TimeSpan DefaultTimeout = TimeSpan.FromSeconds(2);

    private readonly Func<ComputerUsageSnapshot> _capture;
    private readonly TimeSpan _timeout;

    /// <summary>
    /// Initializes a new instance of the <see cref="ComputerUsageDetector"/> class.
    /// </summary>
    /// <param name="capture">The probe delegate.</param>
    /// <param name="timeout">Optional probe timeout.</param>
    internal ComputerUsageDetector(Func<ComputerUsageSnapshot> capture, TimeSpan? timeout = null)
    {
        _capture = capture ?? throw new ArgumentNullException(nameof(capture));
        _timeout = timeout ?? DefaultTimeout;
    }

    /// <summary>
    /// Gets the production detector backed by Win32 APIs.
    /// </summary>
    public static ComputerUsageDetector Instance { get; } = new(Win32ComputerUsageProbe.Capture);

    /// <summary>
    /// Captures a snapshot and evaluates it without blocking the caller's thread.
    /// </summary>
    /// <param name="enabled">Whether the feature is enabled.</param>
    /// <param name="thresholdMinutes">Idle threshold in minutes.</param>
    /// <returns>The decision; never throws for probe failures.</returns>
    public async Task<ComputerUsageDecision> CheckAsync(bool enabled, int thresholdMinutes)
    {
        int threshold = Math.Clamp(thresholdMinutes, ComputerUsageEvaluator.MinThresholdMinutes, ComputerUsageEvaluator.MaxThresholdMinutes);
        if (!enabled)
        {
            return new ComputerUsageDecision(ComputerUsageReason.Disabled, ThresholdMinutes: threshold);
        }

        try
        {
            ComputerUsageSnapshot snapshot = await Task.Run(_capture).WaitAsync(_timeout).ConfigureAwait(false);
            return ComputerUsageEvaluator.Evaluate(true, threshold, snapshot);
        }
        catch (TimeoutException)
        {
            return new ComputerUsageDecision(ComputerUsageReason.DetectionFailed, ThresholdMinutes: threshold, FailureDetail: $"probe timed out after {_timeout.TotalMilliseconds:0} ms");
        }
        catch (Exception ex)
        {
            return new ComputerUsageDecision(ComputerUsageReason.DetectionFailed, ThresholdMinutes: threshold, FailureDetail: ex.Message);
        }
    }
}
