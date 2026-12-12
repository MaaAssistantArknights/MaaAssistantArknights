// <copyright file="OriginiteHunterService.cs" company="MaaAssistantArknights">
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
using System.Buffers;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Serilog;

namespace MaaWpfGui.Services;

/// <summary>
/// 源石自动巡检与自动战斗服务。
/// </summary>
public sealed class OriginiteHunterService
{
    private const string TaskPrefix = "MiniGame@OriginiteHunter@";
    private const string NoOpTaskName = TaskPrefix + "NoOp";
    private const int ScreenW = AsstProxy.ScreencapWidth;
    private const int ScreenH = AsstProxy.ScreencapHeight;
    private const int DefaultMaxRetriesPerStage = 3;

    private static readonly ILogger _logger = Log.ForContext<OriginiteHunterService>();
    private static readonly UTF8Encoding _utf8NoBom = new(false);
    private static readonly Regex _progressFractionRegex = new(@"(\d{1,3})\s*/\s*(\d{1,3})", RegexOptions.Compiled);
    private static readonly Regex _slashlessFractionRegex = new(@"^(\d{1,2})[71](\d{2})$", RegexOptions.Compiled);
    private static readonly Regex _stageCostRegex = new(@"-?\s*(\d{1,2})\b", RegexOptions.Compiled);
    private static readonly Regex _epGroupRegex = new(@"^(?:S|H)?(\d{1,2})-", RegexOptions.Compiled);
    private static readonly Regex _nonAlnumRegex = new(@"[^A-Z0-9]", RegexOptions.Compiled);
    private static readonly Regex _ocrPrefixStripRegex = new(@"^(?:OPERATION|DPERATION|PERATION|TUTORIAL)", RegexOptions.Compiled);
    private static readonly Regex _ocrZeroAfterDashRegex = new(@"-O(\d)", RegexOptions.Compiled);
    private static readonly Regex _ocrLeadingZeroAlphaRegex = new(@"^0([A-Z]-)", RegexOptions.Compiled);
    private static readonly Regex _ocrLeadingZeroDigitRegex = new(@"^[0O]+([1-9]\d?-)", RegexOptions.Compiled);
    private static readonly Regex _ocrSpuriousLeadingOneRegex = new(@"^[1I](\d-\d+)$", RegexOptions.Compiled);
    private static readonly Regex _ocrHellPrefixFixRegex = new(@"^(?:II|N|M)(\d{1,2}-\d+)$", RegexOptions.Compiled);
    private static readonly Regex _ocrTrailingDropDigitRegex = new(@"^([A-Z0-9]+-(?:EX-)?\d)\d$", RegexOptions.Compiled);
    private static readonly Regex _hellStageCodeRegex = new(@"^H\d{1,2}-\d+$", RegexOptions.Compiled | RegexOptions.IgnoreCase);
    private static readonly Regex _ocrTrailingOneRegex = new(@"-[IL\]]$", RegexOptions.Compiled);

    private static readonly int[] _fracColXs = [95, 295, 360, 510, 610, 720, 840, 930];
    private static readonly int[] _safeSwipeYs = [100, 205, 515, 355];
    private static readonly (int X, int Y)[] _panelDismissPoints = [(260, 155), (340, 525), (200, 355)];

    private static readonly string[] _navigationCandidates =
    [
        "OcrSanityPotion",
        "OcrSanityStone",
        "OcrColTabs",
        "OcrThemeCollectionBtn",
        "OcrTerminalHome",
        "OcrMainTerminalBtn",
        "OcrMainHome",
        "OcrPopupConfirm",
    ];

    private static readonly string[] _postBattleCandidates =
    [
        "OcrSanityPotion",
        "OcrSanityStone",
        "OcrPostBattleResult",
        "OcrPostBattleSquad",
        "OcrPanelOpenCheck",
    ];

    private static readonly string[] _subTabNoiseKeywords =
    [
        "记录修复",
        "前往",
        "EPISODE",
        "当前进度",
        "商店",
        "兑换",
        "任务",
    ];

    private readonly SemaphoreSlim _runGate = new(1, 1);

    private RunOptions _options = new();
    private Action<ProgressSnapshot> _onProgress = static _ => { };
    private OriginiteProgressStore _progress = new(string.Empty);

    private int _sessionOriginiteEarned;
    private int _detectedUnclaimedCount;

    private static OriginitePrtsService Prts => Instances.OriginitePrtsService;

    private bool IsNonCombatMode => _options.ExecutionMode != 0;

    private string CurrentModeMask => $"{(_options.CheckNormal3Star ? 1 : 0)}{(_options.CheckRaidMode ? 1 : 0)}";

    public async Task RunAsync(
        RunOptions options,
        Action<ProgressSnapshot> onProgress,
        CancellationToken cancellationToken)
    {
        await _runGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            _options = options;
            _onProgress = onProgress;
            _progress = new OriginiteProgressStore(options.ProgressFilePath);
            _sessionOriginiteEarned = 0;
            _detectedUnclaimedCount = 0;

            LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.InitPrts"));
            await Prts.InitializeAsync(
                boxMatchMode: options.BoxMatchMode,
                includeMainStory: options.IncludeMainStory,
                includeSideStory: options.IncludeSideStory,
                includeCurrentEvent: options.IncludeCurrentEvent,
                cancellationToken: cancellationToken).ConfigureAwait(false);

            string exclDesc = Prts.ExcludedEvents.Count > 0
                ? string.Join(", ", Prts.ExcludedEvents.OrderBy(s => s, StringComparer.Ordinal))
                : LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.None");

            LogText(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.InitPrtsDone",
                Prts.OwnedOperatorCount,
                Prts.ActiveStageCount,
                exclDesc));

            LogText(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.ProgressLoaded",
                _progress.FilePath,
                _progress.OriginiteEarned,
                _progress.ClaimedNormal.Count,
                _progress.ClaimedRaid.Count));

            EmitProgress();

            LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.ConnectingCore"));
            string connectErr = string.Empty;
            bool connected = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref connectErr), cancellationToken).ConfigureAwait(false);
            if (!connected)
            {
                LogError(string.IsNullOrWhiteSpace(connectErr)
                    ? LocalizationHelper.GetString("Connection.ConnectFailed")
                    : connectErr);
                return;
            }

            Instances.AsstProxy.SuppressTaskChainLifecycle = true;
            try
            {
                await RunAllCollectionsAsync(cancellationToken).ConfigureAwait(false);
            }
            catch (OriginiteSanityExhaustedException ex)
            {
                LogWarning(ex.Message);
            }
            finally
            {
                if (Instances.AsstProxy.AsstRunning())
                {
                    Instances.AsstProxy.AsstStop();
                }

                Instances.AsstProxy.SuppressTaskChainLifecycle = false;
                _progress.Save();
                EmitProgress();
            }

            LogInfo(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.RunFinishedSummary",
                _sessionOriginiteEarned,
                _progress.OriginiteEarned));
        }
        finally
        {
            _runGate.Release();
        }
    }

    private static string QualifyTaskName(string name)
    {
        return name.StartsWith(TaskPrefix, StringComparison.Ordinal)
            || name is "ChapterDifficultyNormal" or "ChapterDifficultyHard"
            ? name
            : TaskPrefix + name;
    }

    private static string GetStageGroupKey(string code)
    {
        var m = _epGroupRegex.Match(code);
        if (m.Success && int.TryParse(m.Groups[1].Value, out int ep))
        {
            return $"EP_{ep}";
        }

        string prefix = code.Split('-')[0];
        return $"SS_{_nonAlnumRegex.Replace(prefix, "_")}";
    }

    private static int PickSafeSwipeY(IReadOnlyList<MapStageNode> nodes)
    {
        if (nodes.Count == 0)
        {
            return 205;
        }

        int bestY = 205;
        int bestDist = -1;
        foreach (int cy in _safeSwipeYs)
        {
            int minDist = nodes.Min(n => Math.Abs(cy - n.TapY));
            if (minDist > bestDist)
            {
                bestDist = minDist;
                bestY = cy;
            }
        }

        return bestY;
    }

    private static void LogText(string msg)
    {
        RunningState.Instance.NotifyOutputActivity();
        Instances.TaskQueueViewModel.AddLog(msg, UiLogColor.Text);
    }

    private static void LogInfo(string msg)
    {
        RunningState.Instance.NotifyOutputActivity();
        Instances.TaskQueueViewModel.AddLog(msg, UiLogColor.Info);
    }

    private static void LogMessage(string msg)
    {
        RunningState.Instance.NotifyOutputActivity();
        Instances.TaskQueueViewModel.AddLog(msg, UiLogColor.Message);
    }

    private static void LogWarning(string msg)
    {
        RunningState.Instance.NotifyOutputActivity();
        Instances.TaskQueueViewModel.AddLog(msg, UiLogColor.Warning);
    }

    private static void LogSuccess(string msg)
    {
        RunningState.Instance.NotifyOutputActivity();
        Instances.TaskQueueViewModel.AddLog(msg, UiLogColor.Success);
    }

    private static void LogError(string msg)
    {
        RunningState.Instance.NotifyOutputActivity();
        Instances.TaskQueueViewModel.AddLog(msg, UiLogColor.Error);
    }

    private void EmitProgress()
    {
        _onProgress(new ProgressSnapshot(
            EarnedTotal: _progress.OriginiteEarned,
            EarnedSession: _sessionOriginiteEarned,
            ClaimedNormalCount: _progress.ClaimedNormal.Count,
            ClaimedRaidCount: _progress.ClaimedRaid.Count,
            DetectedCount: _detectedUnclaimedCount));
    }

    private async Task TapAsync(int x, int y, int delayAfterMs, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        await Task.Run(() => Instances.AsstProxy.AsstClick(x, y, block: true), cancellationToken).ConfigureAwait(false);
        if (delayAfterMs > 0)
        {
            await Task.Delay(delayAfterMs, cancellationToken).ConfigureAwait(false);
        }
    }

    private static async Task WaitForCoreIdleAsync(CancellationToken cancellationToken)
    {
        if (!Instances.AsstProxy.AsstRunning())
        {
            return;
        }

        var sw = Stopwatch.StartNew();
        while (Instances.AsstProxy.AsstRunning())
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (sw.ElapsedMilliseconds >= 3000)
            {
                Instances.AsstProxy.AsstStop();
                break;
            }

            await Task.Delay(15, cancellationToken).ConfigureAwait(false);
        }
    }

    /// <summary>
    /// 单帧零延迟探测：所有候选任务无后继链且以 NoOp 兜底，完成后立即触发 AsstStop 唤醒底层条件变量等待。
    /// </summary>
    private async Task<ProbeHit?> RunProbeOnceAsync(IReadOnlyList<string> candidateNames, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (candidateNames.Count == 0)
        {
            return null;
        }

        List<string> taskList = new(candidateNames.Count + 1);
        foreach (string name in candidateNames)
        {
            taskList.Add(QualifyTaskName(name));
        }

        taskList.Add(NoOpTaskName);

        var hits = await ExecuteCoreCustomTasksAsync(taskList, cancellationToken).ConfigureAwait(false);
        foreach (var hit in hits)
        {
            if (hit.Task != "NoOp")
            {
                return hit;
            }
        }

        return null;
    }

    private Task RunActionTaskAsync(string actionTaskName, CancellationToken cancellationToken)
    {
        return ExecuteCoreCustomTasksAsync([QualifyTaskName(actionTaskName)], cancellationToken);
    }

    private async Task<List<ProbeHit>> ExecuteCoreCustomTasksAsync(IReadOnlyList<string> fullTaskNames, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (fullTaskNames.Count == 0)
        {
            return [];
        }

        await WaitForCoreIdleAsync(cancellationToken).ConfigureAwait(false);

        ConcurrentQueue<ProbeHit> hits = new();
        var tcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);

        void OnRawCallback(AsstMsg msg, JObject details)
        {
            if (msg == AsstMsg.SubTaskCompleted && details["subtask"]?.ToString() == "ProcessTask")
            {
                var det = details["details"] as JObject;
                string task = det?["task"]?.ToString() ?? string.Empty;
                if (task.StartsWith(TaskPrefix, StringComparison.Ordinal))
                {
                    task = task[TaskPrefix.Length..];
                }

                var res = det?["result"] as JObject;
                if (!string.IsNullOrEmpty(task) && task != "NoOp" && res is { HasValues: true })
                {
                    string text = res["text"]?.ToString() ?? string.Empty;
                    double score = res["score"]?.Value<double>() ?? 0.0;
                    int rx = 0, ry = 0, rw = 0, rh = 0;
                    if (res["rect"] is JArray { Count: >= 4 } rectArr)
                    {
                        rx = rectArr[0].Value<int>();
                        ry = rectArr[1].Value<int>();
                        rw = rectArr[2].Value<int>();
                        rh = rectArr[3].Value<int>();
                    }

                    hits.Enqueue(new ProbeHit(task, text, rx, ry, rw, rh, score));
                }
            }
            else if (msg is AsstMsg.AllTasksCompleted or AsstMsg.TaskChainStopped)
            {
                tcs.TrySetResult(true);
            }
        }

        Instances.AsstProxy.RawCallbackReceived += OnRawCallback;
        try
        {
            var customTask = new AsstCustomTask { CustomTasks = [.. fullTaskNames] };
            var (appended, _) = Instances.AsstProxy.AsstAppendTaskWithEncoding(AsstProxy.TaskType.MiniGame, customTask);
            if (!appended)
            {
                return [];
            }

            if (!Instances.AsstProxy.AsstStart())
            {
                await WaitForCoreIdleAsync(cancellationToken).ConfigureAwait(false);
                if (!Instances.AsstProxy.AsstStart())
                {
                    Instances.AsstProxy.AsstStop();
                    return [];
                }
            }

            await using var reg = cancellationToken.Register(() => {
                Instances.AsstProxy.AsstStop();
                tcs.TrySetCanceled(cancellationToken);
            });

            await tcs.Task.ConfigureAwait(false);

            // 收到 AllTasksCompleted 后立即唤醒底层 working_proc 的 500ms wait_for，实现零等待返回
            if (Instances.AsstProxy.AsstRunning())
            {
                Instances.AsstProxy.AsstStop();
            }

            await WaitForCoreIdleAsync(cancellationToken).ConfigureAwait(false);
        }
        finally
        {
            Instances.AsstProxy.RawCallbackReceived -= OnRawCallback;
        }

        return [.. hits];
    }

    private async Task<byte[]?> CaptureGrayFrameAsync(CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        if (bgr is null)
        {
            return null;
        }

        try
        {
            var gray = new byte[ScreenW * ScreenH];
            for (int i = 0, p = 0; i < gray.Length; i++, p += 3)
            {
                gray[i] = (byte)(((bgr[p] * 29) + (bgr[p + 1] * 150) + (bgr[p + 2] * 77)) >> 8);
            }

            return gray;
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(bgr);
        }
    }

    private static double ComputeMeanGrayAbsDiff(byte[]? prevGray, byte[]? curGray, int y0, int y1)
    {
        if (prevGray is null || curGray is null)
        {
            return 999.0;
        }

        long sum = 0;
        int start = Math.Clamp(y0, 0, ScreenH - 1) * ScreenW;
        int end = Math.Clamp(y1, 1, ScreenH) * ScreenW;
        int count = Math.Max(1, end - start);
        for (int i = start; i < end; i++)
        {
            sum += Math.Abs(prevGray[i] - curGray[i]);
        }

        return (double)sum / count;
    }

    private static void BgrToOpenCvHsv(byte b, byte g, byte r, out int h180, out int s255, out int v255)
    {
        int max = Math.Max(r, Math.Max(g, b));
        int min = Math.Min(r, Math.Min(g, b));
        v255 = max;
        int delta = max - min;
        if (max == 0 || delta == 0)
        {
            s255 = 0;
            h180 = 0;
            return;
        }

        s255 = (delta * 255) / max;
        double hue60 = max == r
            ? (double)(g - b) / delta
            : max == g
                ? 2.0 + ((double)(b - r) / delta)
                : 4.0 + ((double)(r - g) / delta);
        if (hue60 < 0)
        {
            hue60 += 6.0;
        }

        h180 = (int)Math.Round(hue60 * 30.0) % 180;
    }

    private static bool IsDoneTabUnderlineActive(byte[] bgr)
    {
        int cyanCount = 0;
        for (int y = 55; y <= 65; y++)
        {
            for (int x = 920; x <= 995; x++)
            {
                int p = ((y * ScreenW) + x) * 3;
                BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out int h, out int s, out int v);
                if (h is >= 85 and <= 115 && s >= 120 && v >= 150)
                {
                    cyanCount++;
                }
            }
        }

        return cyanCount >= 25;
    }

    private static bool IsYuezhangPillActive(byte[] bgr)
    {
        long sum = 0;
        int count = 0;
        for (int y = 28; y <= 54; y++)
        {
            for (int x = 1190; x <= 1245; x++)
            {
                int p = ((y * ScreenW) + x) * 3;
                sum += (bgr[p] + bgr[p + 1] + bgr[p + 2]) / 3;
                count++;
            }
        }

        return count > 0 && (sum / count) >= 165;
    }

    /// <summary>
    /// 确保 ｢乐章收录｣ 处于 ｢完成进度 + 乐章｣ 分类视图。返回切换前是否已处于 ｢乐章｣ 模式。
    /// </summary>
    private async Task<bool> EnsureCollectionViewModeAsync(CancellationToken cancellationToken)
    {
        bool wasAlreadyYuezhang = false;
        var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        if (bgr is null)
        {
            await TapAsync(958, 42, 550, cancellationToken).ConfigureAwait(false);
            await TapAsync(1215, 42, 650, cancellationToken).ConfigureAwait(false);
            return false;
        }

        bool doneActive;
        try
        {
            doneActive = IsDoneTabUnderlineActive(bgr);
            wasAlreadyYuezhang = IsYuezhangPillActive(bgr);
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(bgr);
        }

        if (!doneActive)
        {
            await TapAsync(958, 42, 550, cancellationToken).ConfigureAwait(false);
            var bgrAfterDone = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
            if (bgrAfterDone is not null)
            {
                try
                {
                    wasAlreadyYuezhang = IsYuezhangPillActive(bgrAfterDone);
                }
                finally
                {
                    ArrayPool<byte>.Shared.Return(bgrAfterDone);
                }
            }
        }

        if (!wasAlreadyYuezhang)
        {
            await TapAsync(1215, 42, 850, cancellationToken).ConfigureAwait(false);
        }

        return wasAlreadyYuezhang && doneActive;
    }

    /// <summary>
    /// 检测 ｢乐章收录｣ 画面中的所有未满星青色棱镜（兼容 5 列主线与 4 列插曲/别传布局）。
    /// </summary>
    private static List<(int Cx, int Cy, bool IsFiveColCard)> DetectCyanPrismPositions(byte[] bgr)
    {
        const int YMin = 100, YMax = 675;
        const int XMin = 35, XMax = 1060;
        var visited = new bool[ScreenW * ScreenH];
        var queue = new int[8192];
        List<(int Cx, int Cy)> rawPrisms = [];

        bool IsCyan(int x, int y)
        {
            int p = ((y * ScreenW) + x) * 3;
            BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out int h, out int s, out int v);
            return h is >= 86 and <= 112 && s >= 145 && v >= 165;
        }

        for (int y = YMin; y < YMax; y++)
        {
            for (int x = XMin; x < XMax; x++)
            {
                int idx = (y * ScreenW) + x;
                if (visited[idx] || !IsCyan(x, y))
                {
                    visited[idx] = true;
                    continue;
                }

                int head = 0, tail = 0;
                queue[tail++] = idx;
                visited[idx] = true;

                int minX = x, maxX = x, minY = y, maxY = y;
                long sumX = 0, sumY = 0;
                int area = 0;

                while (head < tail)
                {
                    int cur = queue[head++];
                    int cy = cur / ScreenW;
                    int cx = cur - (cy * ScreenW);
                    area++;
                    sumX += cx;
                    sumY += cy;
                    if (cx < minX)
                    {
                        minX = cx;
                    }

                    if (cx > maxX)
                    {
                        maxX = cx;
                    }

                    if (cy < minY)
                    {
                        minY = cy;
                    }

                    if (cy > maxY)
                    {
                        maxY = cy;
                    }

                    ReadOnlySpan<(int Dx, int Dy)> dirs = [(-1, 0), (1, 0), (0, -1), (0, 1)];
                    foreach (var (dx, dy) in dirs)
                    {
                        int nx = cx + dx;
                        int ny = cy + dy;
                        if (nx < XMin || nx >= XMax || ny < YMin || ny >= YMax)
                        {
                            continue;
                        }

                        int nIdx = (ny * ScreenW) + nx;
                        if (visited[nIdx])
                        {
                            continue;
                        }

                        visited[nIdx] = true;
                        if (IsCyan(nx, ny) && tail < queue.Length)
                        {
                            queue[tail++] = nIdx;
                        }
                    }
                }

                int bw = maxX - minX + 1;
                int bh = maxY - minY + 1;
                if (area is >= 250 and <= 1500 && bw is >= 20 and <= 58 && bh is >= 20 and <= 58)
                {
                    rawPrisms.Add(((int)(sumX / area), (int)(sumY / area)));
                }
            }
        }

        rawPrisms.Sort((a, b) => {
            int rowCmp = (a.Cy / 85).CompareTo(b.Cy / 85);
            return rowCmp != 0 ? rowCmp : a.Cx.CompareTo(b.Cx);
        });

        // 5 列主线卡片宽度 192px（列 0 与列 1 之间 x=257..271 为深色背景间隙），4 列插曲/别传卡片宽度 250px（x=257..271 位于卡片内部）
        List<(int Cx, int Cy, bool IsFiveColCard)> result = new(rawPrisms.Count);
        foreach (var (cx, cy) in rawPrisms)
        {
            bool rowHasFiveColX = rawPrisms.Any(other =>
                Math.Abs(other.Cy - cy) <= 28
                && (Math.Abs(other.Cx - 508) <= 22 || Math.Abs(other.Cx - 718) <= 22 || Math.Abs(other.Cx - 928) <= 22));

            bool gapAt264 = IsVerticalCardGap(bgr, 264, cy + 40, cy + 120);
            result.Add((cx, cy, rowHasFiveColX || gapAt264));
        }

        return result;
    }

    private static bool IsVerticalCardGap(byte[] bgr, int x, int y0, int y1)
    {
        int cy0 = Math.Clamp(y0, 100, ScreenH - 20);
        int cy1 = Math.Clamp(y1, cy0 + 10, ScreenH - 5);
        long sum = 0;
        int count = 0;
        for (int y = cy0; y < cy1; y += 2)
        {
            for (int dx = -3; dx <= 3; dx += 3)
            {
                int p = ((y * ScreenW) + (x + dx)) * 3;
                sum += (bgr[p] + bgr[p + 1] + bgr[p + 2]) / 3;
                count++;
            }
        }

        return count > 0 && (sum / count) <= 36;
    }

    private static string SelectFractionTaskName(int prismCx, int prismCy)
    {
        int bestC = 0;
        int bestScore = int.MinValue;
        for (int c = 0; c < _fracColXs.Length; c++)
        {
            int rx = _fracColXs[c];
            if (rx <= prismCx + 22)
            {
                int rightMargin = (rx + 145) - (prismCx + 16);
                int leftPenalty = Math.Abs((prismCx + 12) - rx);
                int score = rightMargin - (leftPenalty * 2);
                if (score > bestScore)
                {
                    bestScore = score;
                    bestC = c;
                }
            }
        }

        int bestR = Math.Clamp((int)Math.Round((prismCy - 26.0 - 98.0) / 30.0), 0, 17);
        return $"Frac_R{bestR}_C{bestC}";
    }

    /// <summary>
    /// 检测关卡地图上的四类关卡铭牌（标准黑顶白底、首领黑顶深暖色底、S 支线白顶灰底、H 绝境作战红黑框白字）并判定三态徽章。
    /// </summary>
    private static List<DetectedStagePill> DetectStagePills(byte[] bgr)
    {
        int LumAt(int x, int y)
        {
            int p = ((y * ScreenW) + x) * 3;
            return (bgr[p] + bgr[p + 1] + bgr[p + 2]) / 3;
        }

        int SatAt(int x, int y)
        {
            int p = ((y * ScreenW) + x) * 3;
            int b = bgr[p], g = bgr[p + 1], r = bgr[p + 2];
            int max = Math.Max(r, Math.Max(g, b));
            int min = Math.Min(r, Math.Min(g, b));
            return max == 0 ? 0 : (255 * (max - min)) / max;
        }

        bool IsPureBloodCrimson(int x, int y)
        {
            int p = ((y * ScreenW) + x) * 3;
            int b = bgr[p], g = bgr[p + 1], r = bgr[p + 2];
            return r >= 115 && g <= 22 && b <= 22;
        }

        bool TryFindBlackHeaderRow(int x, int y, out int blackRowY)
        {
            for (int dy = 0; dy <= 1; dy++)
            {
                int sum = 0, cnt = 0, maxL = 0;
                for (int dx = 10; dx < 68; dx += 6)
                {
                    int lum = LumAt(x + dx, y + dy);
                    sum += lum;
                    cnt++;
                    if (lum > maxL)
                    {
                        maxL = lum;
                    }
                }

                if ((sum / cnt) <= 28 && maxL <= 65)
                {
                    blackRowY = y + dy;
                    return true;
                }
            }

            blackRowY = y;
            return false;
        }

        // Kind: 0 = 标准黑顶白底, 1 = 首领黑顶深色底白字, 2 = S 支线白顶银灰底, 3 = H 绝境作战红黑底白字
        List<(int X, int Y, int Score, int Kind)> raw = [];
        for (int y = 85; y < 575; y += 2)
        {
            for (int x = 20; x < 1208; x += 4)
            {
                if (TryFindBlackHeaderRow(x, y, out int blackY) && blackY + 32 < ScreenH)
                {
                    int whiteCnt = 0, darkCnt = 0, warmBossBgCnt = 0, pureCrimsonCnt = 0, brightWhiteTextCnt = 0, botCnt = 0;
                    for (int dy = 13; dy < 31; dy += 2)
                    {
                        for (int dx = 8; dx < 72; dx += 4)
                        {
                            int p = (((blackY + dy) * ScreenW) + (x + dx)) * 3;
                            int b = bgr[p], g = bgr[p + 1], r = bgr[p + 2];
                            int lum = (b + g + r) / 3;
                            int max = Math.Max(r, Math.Max(g, b));
                            int min = Math.Min(r, Math.Min(g, b));
                            int sat = max == 0 ? 0 : (255 * (max - min)) / max;
                            if (lum >= 210)
                            {
                                whiteCnt++;
                            }

                            if (lum <= 95)
                            {
                                darkCnt++;
                            }

                            if (r >= 115 && g <= 24 && b <= 24)
                            {
                                pureCrimsonCnt++;
                            }
                            else if (r >= 42 && g >= 22 && (r - b) >= 28 && (r - g) <= 75 && lum <= 115)
                            {
                                warmBossBgCnt++;
                            }

                            if (lum >= 205 && sat <= 45)
                            {
                                brightWhiteTextCnt++;
                            }

                            botCnt++;
                        }
                    }

                    if (((double)whiteCnt / botCnt) >= 0.50 && darkCnt >= 3)
                    {
                        raw.Add((x, blackY, 120 + (whiteCnt * 2) + darkCnt, 0));
                        continue;
                    }

                    if (pureCrimsonCnt <= 2
                        && ((double)warmBossBgCnt / botCnt) >= 0.40
                        && brightWhiteTextCnt >= 4
                        && brightWhiteTextCnt <= (botCnt / 2))
                    {
                        int opLetters = 0;
                        for (int dy = 3; dy <= 6; dy++)
                        {
                            for (int dx = 16; dx < 62; dx += 4)
                            {
                                if (LumAt(x + dx, blackY + dy) >= 85)
                                {
                                    opLetters++;
                                }
                            }
                        }

                        if (opLetters >= 3)
                        {
                            raw.Add((x, blackY, 110 + warmBossBgCnt + (brightWhiteTextCnt * 3), 1));
                            continue;
                        }
                    }
                }

                // S 支线关卡：纯白 OPERATION 顶栏 + 均匀银灰底栏（亮度约 216）+ 深色代号
                int wSum = 0, wCnt = 0, wMin = 255, wMaxSat = 0;
                for (int dx = 10; dx < 68; dx += 6)
                {
                    int l = LumAt(x + dx, y);
                    int s = SatAt(x + dx, y);
                    wSum += l;
                    wCnt++;
                    if (l < wMin)
                    {
                        wMin = l;
                    }

                    if (s > wMaxSat)
                    {
                        wMaxSat = s;
                    }
                }

                if ((wSum / wCnt) >= 245 && wMin >= 230 && wMaxSat <= 15)
                {
                    int greyBodyCnt = 0, darkTextCnt = 0, pureWhiteCnt = 0, botCnt = 0;
                    for (int dy = 13; dy < 31; dy += 2)
                    {
                        for (int dx = 8; dx < 72; dx += 4)
                        {
                            int lum = LumAt(x + dx, y + dy);
                            int sat = SatAt(x + dx, y + dy);
                            if (lum is >= 188 and <= 232 && sat <= 18)
                            {
                                greyBodyCnt++;
                            }
                            else if (lum >= 242)
                            {
                                pureWhiteCnt++;
                            }
                            else if (lum <= 95)
                            {
                                darkTextCnt++;
                            }

                            botCnt++;
                        }
                    }

                    if (((double)greyBodyCnt / botCnt) >= 0.50 && pureWhiteCnt <= (botCnt / 6) && darkTextCnt >= 4)
                    {
                        raw.Add((x, y, 105 + (greyBodyCnt * 2) + darkTextCnt, 2));
                        continue;
                    }
                }

                // H 绝境作战（H5-1..H14-4）：上下纯血红尖刺/绶带夹持中性炭黑底条与高对比纯白代号
                if (y < 520)
                {
                    int crimTop = 0, crimBot = 0;
                    for (int dx = 6; dx < 78; dx += 6)
                    {
                        if (IsPureBloodCrimson(x + dx, y + 4) || IsPureBloodCrimson(x + dx, y + 9))
                        {
                            crimTop++;
                        }

                        if (IsPureBloodCrimson(x + dx, y + 44) || IsPureBloodCrimson(x + dx, y + 51))
                        {
                            crimBot++;
                        }
                    }

                    if (crimTop >= 5 && crimBot >= 5)
                    {
                        int charcoalMid = 0, whiteGlyph = 0, midCnt = 0;
                        for (int dy = 18; dy <= 36; dy += 2)
                        {
                            for (int dx = 10; dx < 74; dx += 4)
                            {
                                int p = (((y + dy) * ScreenW) + (x + dx)) * 3;
                                int b = bgr[p], g = bgr[p + 1], r = bgr[p + 2];
                                int lum = (b + g + r) / 3;
                                int max = Math.Max(r, Math.Max(g, b));
                                int min = Math.Min(r, Math.Min(g, b));
                                int sat = max == 0 ? 0 : (255 * (max - min)) / max;
                                if (lum <= 72 && (r - g) <= 28)
                                {
                                    charcoalMid++;
                                }
                                else if (lum >= 210 && sat <= 40)
                                {
                                    whiteGlyph++;
                                }

                                midCnt++;
                            }
                        }

                        if (((double)charcoalMid / midCnt) >= 0.36 && whiteGlyph >= 4)
                        {
                            raw.Add((x, y + 10, 115 + (crimTop * 4) + (crimBot * 4) + (whiteGlyph * 3), 3));
                        }
                    }
                }
            }
        }

        raw.Sort((a, b) => b.Score.CompareTo(a.Score));
        List<(int X, int Y, int Kind)> kept = [];
        foreach (var (rx, ry, _, kind) in raw)
        {
            if (kept.Any(k => Math.Abs(k.X - rx) < 85 && Math.Abs(k.Y - ry) < 36))
            {
                continue;
            }

            kept.Add((rx, ry, kind));
            if (kept.Count >= 18)
            {
                break;
            }
        }

        kept.Sort((a, b) => a.X != b.X ? a.X.CompareTo(b.X) : a.Y.CompareTo(b.Y));

        List<DetectedStagePill> pills = new(kept.Count);
        foreach (var (px, py, kind) in kept)
        {
            int leftX = Math.Min(ScreenW - 20, px + 20);
            int bodyTopY = py + 10;

            if (kind is 0 or 1)
            {
                while (leftX > 12)
                {
                    int minTopLum = Math.Min(LumAt(leftX - 1, py), LumAt(leftX - 1, py + 1));
                    if (minTopLum > 48)
                    {
                        break;
                    }

                    leftX--;
                }

                if (kind == 0)
                {
                    for (int wy = py + 7; wy <= py + 16; wy++)
                    {
                        int rowSum = 0, rowCnt = 0;
                        int xEnd = Math.Min(ScreenW - 4, leftX + 54);
                        for (int wx = leftX + 6; wx <= xEnd; wx += 4)
                        {
                            rowSum += LumAt(wx, wy);
                            rowCnt++;
                        }

                        if (rowCnt > 0 && (rowSum / rowCnt) >= 205)
                        {
                            bodyTopY = wy;
                            break;
                        }
                    }
                }
            }
            else if (kind == 2)
            {
                while (leftX > 12)
                {
                    int maxTopLum = Math.Max(LumAt(leftX - 1, py), LumAt(leftX - 1, py + 1));
                    if (maxTopLum < 220 || SatAt(leftX - 1, py) > 22)
                    {
                        break;
                    }

                    leftX--;
                }
            }
            else
            {
                // 在上下血红绶带限定的高度带内直接定位 19px 高纯白关卡代号的右边界与上边界（免疫深色背景建筑与左侧徽章白边干扰）
                int scanY0 = Math.Max(90, py - 4);
                int scanY1 = Math.Min(ScreenH - 25, py + 34);
                int scanX0 = Math.Max(16, px - 20);
                int scanX1 = Math.Min(ScreenW - 16, px + 112);

                int minWY = 9999, maxWY = 0;
                for (int gy = scanY0; gy <= scanY1; gy++)
                {
                    int rowWhite = 0;
                    for (int gx = scanX0; gx <= scanX1; gx++)
                    {
                        if (LumAt(gx, gy) >= 210 && SatAt(gx, gy) <= 38)
                        {
                            rowWhite++;
                        }
                    }

                    if (rowWhite >= 6)
                    {
                        if (gy < minWY)
                        {
                            minWY = gy;
                        }

                        if (gy > maxWY && (gy - minWY) <= 26)
                        {
                            maxWY = gy;
                        }
                    }
                }

                int glyphTopY = minWY < 9000 ? minWY : Math.Max(94, py + 6);
                int glyphBotY = maxWY >= glyphTopY ? maxWY : Math.Min(ScreenH - 10, glyphTopY + 20);
                int maxWX = 0;
                for (int gx = scanX0; gx <= scanX1; gx++)
                {
                    int colWhite = 0;
                    for (int gy = glyphTopY; gy <= glyphBotY; gy++)
                    {
                        if (LumAt(gx, gy) >= 210 && SatAt(gx, gy) <= 38)
                        {
                            colWhite++;
                        }
                    }

                    if (colWhite >= 6 && gx > maxWX)
                    {
                        maxWX = gx;
                    }
                }

                int glyphRightX = maxWX > 0 ? maxWX : Math.Min(ScreenW - 20, px + 72);
                leftX = Math.Max(12, glyphRightX - 78);
                bodyTopY = Math.Max(94, glyphTopY - 6);

                // H 绝境作战通关后左侧（相对最右白字约 -105..-62px）出现青蓝色实心六边形徽章，可直接快速跳过
                int hellBlue = 0;
                int hx0 = Math.Max(2, glyphRightX - 105);
                int hx1 = Math.Max(hx0, glyphRightX - 62);
                int hy0 = Math.Clamp(glyphTopY - 4, 2, ScreenH - 28);
                int hy1 = Math.Min(ScreenH - 2, glyphTopY + 22);
                for (int hy = hy0; hy <= hy1; hy += 2)
                {
                    for (int hx = hx0; hx <= hx1; hx += 2)
                    {
                        int p = ((hy * ScreenW) + hx) * 3;
                        BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out int h, out int s, out int v);
                        if (h is >= 88 and <= 115 && s >= 135 && v >= 155)
                        {
                            hellBlue++;
                        }
                    }
                }

                var hellBadge = hellBlue >= 18 ? HexBadgeState.BlueNormal3Star : HexBadgeState.Uncleared;
                string hellPillTask = SelectPillTaskName(leftX, bodyTopY);
                int hellTapX = Math.Clamp(glyphRightX - 28, 20, ScreenW - 20);
                int hellTapY = Math.Clamp(glyphTopY + 10, 95, ScreenH - 90);
                pills.Add(new DetectedStagePill(hellPillTask, hellTapX, hellTapY, hellBadge));
                continue;
            }

            var badge = kind == 3 ? HexBadgeState.Uncleared : ClassifyHexBadge(bgr, leftX, py);
            string pillTask = SelectPillTaskName(leftX, bodyTopY);
            int tapX = Math.Clamp(leftX + 34, 20, ScreenW - 20);
            int tapY = Math.Clamp(bodyTopY + 14, 95, ScreenH - 90);
            pills.Add(new DetectedStagePill(pillTask, tapX, tapY, badge));
        }

        return pills;
    }

    private static HexBadgeState ClassifyHexBadge(byte[] bgr, int leftX, int py)
    {
        int hx0 = Math.Max(2, leftX - 11);
        int hx1 = Math.Max(hx0, leftX - 1);
        int hy0 = Math.Clamp(py + 11, 2, ScreenH - 16);
        int hy1 = Math.Min(ScreenH - 2, py + 23);

        int blue = 0, silver = 0, total = 0;
        for (int hy = hy0; hy <= hy1; hy++)
        {
            for (int hx = hx0; hx <= hx1; hx++)
            {
                int p = ((hy * ScreenW) + hx) * 3;
                BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out int h, out int s, out int v);
                total++;
                if (h is >= 88 and <= 115 && s >= 135 && v >= 155)
                {
                    blue++;
                }
                else if (s <= 28 && v is >= 175 and <= 242)
                {
                    silver++;
                }
            }
        }

        if (total == 0)
        {
            return HexBadgeState.Uncleared;
        }

        double blueRatio = (double)blue / total;
        if (blueRatio >= 0.35)
        {
            return HexBadgeState.BlueNormal3Star;
        }

        double silverRatio = (double)silver / total;
        if (silverRatio >= 0.38)
        {
            // 校验六边形中心 5x5 是否为实心银白（排除未通关空心黑底）
            int cx0 = Math.Max(2, leftX - 8);
            int cx1 = Math.Max(cx0, leftX - 4);
            int cy0 = Math.Clamp(py + 15, 2, ScreenH - 8);
            int cy1 = Math.Min(ScreenH - 2, py + 19);
            int sumV = 0, maxS = 0, centerCnt = 0;
            for (int cy = cy0; cy <= cy1; cy++)
            {
                for (int cx = cx0; cx <= cx1; cx++)
                {
                    int p = ((cy * ScreenW) + cx) * 3;
                    BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out _, out int s, out int v);
                    sumV += v;
                    if (s > maxS)
                    {
                        maxS = s;
                    }

                    centerCnt++;
                }
            }

            if (centerCnt > 0 && (sumV / centerCnt) >= 188 && maxS <= 34)
            {
                return HexBadgeState.SilverBothCleared;
            }
        }

        return HexBadgeState.Uncleared;
    }

    private static string SelectPillTaskName(int leftX, int whiteTopY)
    {
        int bestC = Math.Clamp((leftX + 12) / 12, 0, 97);
        int bestR = Math.Clamp((int)Math.Round(((whiteTopY + 1) - 94.0) / 10.0), 0, 49);
        return $"Pill_R{bestR}_C{bestC}";
    }

    private static int CountPanelStarBlobs(byte[] bgr, int x0, int x1, int y0, int y1, bool cyanStars)
    {
        int w = x1 - x0;
        int h = y1 - y0;
        var visited = new bool[w * h];
        var queue = new int[w * h];
        int blobs = 0;

        bool Match(int gx, int gy)
        {
            int p = (((y0 + gy) * ScreenW) + (x0 + gx)) * 3;
            BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out int hue, out int sat, out int val);
            return cyanStars
                ? hue is >= 86 and <= 112 && sat >= 125 && val >= 155
                : val >= 185;
        }

        for (int gy = 0; gy < h; gy++)
        {
            for (int gx = 0; gx < w; gx++)
            {
                int idx = (gy * w) + gx;
                if (visited[idx] || !Match(gx, gy))
                {
                    visited[idx] = true;
                    continue;
                }

                int head = 0, tail = 0;
                queue[tail++] = idx;
                visited[idx] = true;
                int area = 0;

                while (head < tail)
                {
                    int cur = queue[head++];
                    int cy = cur / w;
                    int cx = cur - (cy * w);
                    area++;
                    ReadOnlySpan<(int Dx, int Dy)> dirs = [(-1, 0), (1, 0), (0, -1), (0, 1)];
                    foreach (var (dx, dy) in dirs)
                    {
                        int nx = cx + dx;
                        int ny = cy + dy;
                        if ((uint)nx >= (uint)w || (uint)ny >= (uint)h)
                        {
                            continue;
                        }

                        int nIdx = (ny * w) + nx;
                        if (!visited[nIdx])
                        {
                            visited[nIdx] = true;
                            if (Match(nx, ny))
                            {
                                queue[tail++] = nIdx;
                            }
                        }
                    }
                }

                int minArea = cyanStars ? 280 : 250;
                if (area >= minArea && area <= 5500)
                {
                    blobs++;
                }
            }
        }

        return blobs;
    }

    private async Task<bool> CheckAndDismissSanityPopupAsync(CancellationToken cancellationToken)
    {
        var hit = await RunProbeOnceAsync(["OcrSanityPotion", "OcrSanityStone"], cancellationToken).ConfigureAwait(false);
        if (hit is { Task: "OcrSanityPotion" or "OcrSanityStone" })
        {
            await TapAsync(780, 595, 700, cancellationToken).ConfigureAwait(false);
            return true;
        }

        return false;
    }

    private async Task<bool> NavigateToCollectionAsync(bool scrollToTop, CancellationToken cancellationToken)
    {
        for (int attempt = 0; attempt < 10; attempt++)
        {
            var hit = await RunProbeOnceAsync(_navigationCandidates, cancellationToken).ConfigureAwait(false);
            if (hit is { } matched)
            {
                if (matched.Task is "OcrSanityPotion" or "OcrSanityStone")
                {
                    await TapAsync(780, 595, 700, cancellationToken).ConfigureAwait(false);
                    continue;
                }

                if (matched.Task == "OcrColTabs")
                {
                    await EnsureCollectionViewModeAsync(cancellationToken).ConfigureAwait(false);
                    if (scrollToTop)
                    {
                        await ScrollCollectionToTopAsync(cancellationToken).ConfigureAwait(false);
                    }

                    return true;
                }

                if (matched.Task == "OcrThemeCollectionBtn")
                {
                    await TapAsync(matched.Cx, matched.Cy, 1100, cancellationToken).ConfigureAwait(false);
                    continue;
                }

                if (matched.Task == "OcrTerminalHome")
                {
                    await TapAsync(275, 665, 1150, cancellationToken).ConfigureAwait(false);
                    continue;
                }

                if (matched.Task == "OcrMainTerminalBtn")
                {
                    await TapAsync(matched.Cx, matched.Cy, 1800, cancellationToken).ConfigureAwait(false);
                    continue;
                }

                if (matched.Task == "OcrMainHome")
                {
                    await TapAsync(960, 175, 1800, cancellationToken).ConfigureAwait(false);
                    continue;
                }

                if (matched.Task == "OcrPopupConfirm")
                {
                    await TapAsync(matched.Cx, matched.Cy, 1200, cancellationToken).ConfigureAwait(false);
                    continue;
                }
            }

            // 优先使用左上角返回键逐层退回曲谱/乐章收录，失败再使用顶部快捷导航栏
            if (attempt < 3)
            {
                await TapAsync(55, 42, 850, cancellationToken).ConfigureAwait(false);
            }
            else
            {
                await TapAsync(235, 42, 750, cancellationToken).ConfigureAwait(false);
                var confirm1 = await RunProbeOnceAsync(["OcrPopupConfirm"], cancellationToken).ConfigureAwait(false);
                if (confirm1 is { } c1)
                {
                    await TapAsync(c1.Cx, c1.Cy, 1300, cancellationToken).ConfigureAwait(false);
                    continue;
                }

                await TapAsync(525, 75, 1600, cancellationToken).ConfigureAwait(false);
                var confirm2 = await RunProbeOnceAsync(["OcrPopupConfirm"], cancellationToken).ConfigureAwait(false);
                if (confirm2 is { } c2)
                {
                    await TapAsync(c2.Cx, c2.Cy, 1400, cancellationToken).ConfigureAwait(false);
                }
            }
        }

        return false;
    }

    /// <summary>
    /// 从详情页或关卡地图快速退回 ｢乐章收录｣ 并恢复目标页位置。
    /// </summary>
    private async Task<bool> ReturnToCollectionAtStepAsync(int targetScrollStep, CancellationToken cancellationToken)
    {
        for (int back = 0; back < 3; back++)
        {
            await TapAsync(55, 42, 1350, cancellationToken).ConfigureAwait(false);
            var hit = await RunProbeOnceAsync(["OcrColTabs", "OcrThemeCollectionBtn", "OcrTerminalHome", "OcrPopupConfirm"], cancellationToken).ConfigureAwait(false);
            if (hit is null)
            {
                await Task.Delay(650, cancellationToken).ConfigureAwait(false);
                hit = await RunProbeOnceAsync(["OcrColTabs", "OcrThemeCollectionBtn", "OcrTerminalHome", "OcrPopupConfirm"], cancellationToken).ConfigureAwait(false);
            }

            if (hit is { Task: "OcrPopupConfirm" } popup)
            {
                await TapAsync(popup.Cx, popup.Cy, 1150, cancellationToken).ConfigureAwait(false);
                continue;
            }

            if (hit is { Task: "OcrTerminalHome" })
            {
                await TapAsync(275, 665, 1250, cancellationToken).ConfigureAwait(false);
                hit = await RunProbeOnceAsync(["OcrColTabs", "OcrThemeCollectionBtn"], cancellationToken).ConfigureAwait(false);
            }

            if (hit is { Task: "OcrColTabs" })
            {
                bool preservedView = await EnsureCollectionViewModeAsync(cancellationToken).ConfigureAwait(false);
                if (!preservedView || targetScrollStep == 0)
                {
                    await ScrollCollectionToTopAsync(cancellationToken).ConfigureAwait(false);
                    for (int s = 0; s < targetScrollStep; s++)
                    {
                        await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
                    }
                }

                return true;
            }

            if (hit is { Task: "OcrThemeCollectionBtn" } btn)
            {
                await TapAsync(btn.Cx, btn.Cy, 1250, cancellationToken).ConfigureAwait(false);
                var colCheck = await RunProbeOnceAsync(["OcrColTabs"], cancellationToken).ConfigureAwait(false);
                if (colCheck is null)
                {
                    await TapAsync(btn.Cx, btn.Cy, 1250, cancellationToken).ConfigureAwait(false);
                }

                await EnsureCollectionViewModeAsync(cancellationToken).ConfigureAwait(false);
                for (int s = 0; s < targetScrollStep; s++)
                {
                    await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
                }

                return true;
            }
        }

        if (!await NavigateToCollectionAsync(scrollToTop: true, cancellationToken).ConfigureAwait(false))
        {
            return false;
        }

        for (int s = 0; s < targetScrollStep; s++)
        {
            await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
        }

        return true;
    }

    private async Task ScrollCollectionToTopAsync(CancellationToken cancellationToken)
    {
        var prevGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
        for (int i = 0; i < 8; i++)
        {
            await RunActionTaskAsync("SwipeCollectionUp", cancellationToken).ConfigureAwait(false);
            var curGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            if (ComputeMeanGrayAbsDiff(prevGray, curGray, 90, 680) < 2.2)
            {
                break;
            }

            prevGray = curGray;
        }
    }

    private async Task<(CollectionCard? NextCard, int FilteredCount)> FindNextIncompleteCardAsync(
        int scrollStep,
        ISet<string> visitedSessionKeys,
        string modeMask,
        CancellationToken cancellationToken)
    {
        var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        if (bgr is null)
        {
            return (null, 0);
        }

        List<(int Cx, int Cy, bool IsFiveColCard)> prisms;
        try
        {
            prisms = DetectCyanPrismPositions(bgr);
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(bgr);
        }

        if (prisms.Count == 0)
        {
            return (null, 0);
        }

        int eligibleCategoryCount = 0;
        int idx = 0;
        foreach (var (cx, cy, isFiveColCard) in prisms)
        {
            idx++;
            if ((isFiveColCard && !_options.IncludeMainStory) || (!isFiveColCard && !_options.IncludeSideStory))
            {
                continue;
            }

            eligibleCategoryCount++;
            int xBucket = (cx + 25) / 60;
            int yBucket = (cy + 20) / 85;
            string baseSlotKey = $"s{scrollStep}_r{yBucket}_c{xBucket}";
            if (visitedSessionKeys.Contains(baseSlotKey)
                || _progress.CompletedCollections.Contains(baseSlotKey)
                || _progress.CrystalLockedCollections.Contains(baseSlotKey))
            {
                continue;
            }

            string fracTask = SelectFractionTaskName(cx, cy);
            var fracHit = await RunProbeOnceAsync([fracTask], cancellationToken).ConfigureAwait(false);

            int curStars = 0, maxStars = 1;
            if (fracHit is { Text.Length: > 0 })
            {
                string compact = fracHit.Value.Text
                    .Replace(" ", string.Empty, StringComparison.Ordinal)
                    .Replace("O", "0", StringComparison.OrdinalIgnoreCase)
                    .Replace("I", "1", StringComparison.OrdinalIgnoreCase)
                    .Replace("l", "1", StringComparison.Ordinal);
                var m = _progressFractionRegex.Match(compact);
                if (m.Success
                    && int.TryParse(m.Groups[1].Value, out int parsedCur)
                    && int.TryParse(m.Groups[2].Value, out int parsedMax)
                    && parsedMax > 0)
                {
                    if (parsedCur > parsedMax && m.Groups[1].Value.Length == 3 && int.TryParse(m.Groups[1].Value[1..], out int trimmedCur))
                    {
                        parsedCur = trimmedCur;
                    }

                    if (parsedCur >= parsedMax)
                    {
                        visitedSessionKeys.Add(baseSlotKey);
                        continue;
                    }

                    curStars = parsedCur;
                    maxStars = parsedMax;
                }
                else
                {
                    string digitsOnly = new string(compact.Where(char.IsAsciiDigit).ToArray());
                    var ms = _slashlessFractionRegex.Match(digitsOnly);
                    if (ms.Success
                        && int.TryParse(ms.Groups[1].Value, out int sCur)
                        && int.TryParse(ms.Groups[2].Value, out int sMax)
                        && sMax > 0
                        && sCur < sMax)
                    {
                        curStars = sCur;
                        maxStars = sMax;
                    }
                }
            }

            string slotKey = $"{baseSlotKey}_{maxStars}";
            if (visitedSessionKeys.Contains(slotKey)
                || _progress.CompletedCollections.Contains(slotKey)
                || _progress.CrystalLockedCollections.Contains(slotKey))
            {
                continue;
            }

            if (!IsNonCombatMode && _progress.IsSnapshotVerified(baseSlotKey, curStars, maxStars, modeMask))
            {
                continue;
            }

            if (!IsNonCombatMode && _progress.IsSnapshotVerified(slotKey, curStars, maxStars, modeMask))
            {
                continue;
            }

            string fallbackTitle = $"#{idx} ({curStars}/{maxStars})";
            int tapX = Math.Min(1220, cx + 68);
            int tapY = Math.Min(680, cy + 72);

            return (new CollectionCard(baseSlotKey, slotKey, fallbackTitle, curStars, maxStars, tapX, tapY, isFiveColCard), eligibleCategoryCount);
        }

        return (null, eligibleCategoryCount);
    }

    private async Task<(bool Entered, string RealTitle, bool CrystalLocked)> EnterFromIntroPageAsync(
        CollectionCard selected,
        CancellationToken cancellationToken)
    {
        var t1Hit = await RunProbeOnceAsync(["Intro_Title1"], cancellationToken).ConfigureAwait(false);
        var t2Hit = await RunProbeOnceAsync(["Intro_Title2"], cancellationToken).ConfigureAwait(false);

        string t2 = t2Hit is { Text.Length: >= 2 } ? t2Hit.Value.Text.Trim() : string.Empty;
        string t1 = t1Hit is { Text.Length: >= 2 } ? t1Hit.Value.Text.Trim() : string.Empty;
        string realTitle = !string.IsNullOrEmpty(t2) ? t2 : t1;
        int firstCjk = -1;
        for (int ci = 0; ci < realTitle.Length; ci++)
        {
            if (realTitle[ci] is >= '\u4e00' and <= '\u9fff')
            {
                firstCjk = ci;
                break;
            }
        }

        if (firstCjk > 0 && realTitle[..firstCjk].All(ch => char.IsAsciiLetter(ch) || char.IsWhiteSpace(ch)))
        {
            realTitle = realTitle[firstCjk..].Trim();
        }

        // 若标题已命中排除词、已锁定记录或当前进度快照已核验完毕，无需点进地图加载直接返回
        if (!string.IsNullOrWhiteSpace(realTitle))
        {
            if (Prts.ExcludedEvents.Any(ev => realTitle.Contains(ev, StringComparison.OrdinalIgnoreCase)))
            {
                return (false, realTitle, false);
            }

            if (_progress.CrystalLockedCollections.Contains(realTitle))
            {
                return (false, realTitle, true);
            }

            if (!IsNonCombatMode && _progress.IsSnapshotVerified(realTitle, selected.CurStars, selected.MaxStars, CurrentModeMask))
            {
                return (false, realTitle, false);
            }
        }

        var btnHit = await RunProbeOnceAsync(["Intro_Unlock", "Intro_Enter"], cancellationToken).ConfigureAwait(false);
        if (btnHit is { Task: "Intro_Unlock" })
        {
            return (false, realTitle, true);
        }

        if (btnHit is not { Task: "Intro_Enter" } enterHit)
        {
            return (false, realTitle, false);
        }

        await TapAsync(enterHit.Cx, enterHit.Cy, 1650, cancellationToken).ConfigureAwait(false);

        var crystalPopup = await RunProbeOnceAsync(["OcrCrystalPopup"], cancellationToken).ConfigureAwait(false);
        if (crystalPopup is not null)
        {
            await TapAsync(440, 500, 550, cancellationToken).ConfigureAwait(false);
            return (false, realTitle, true);
        }

        return (true, realTitle, false);
    }

    private async Task CloseStagePanelIfOpenAsync(CancellationToken cancellationToken)
    {
        foreach (var (tx, ty) in _panelDismissPoints)
        {
            var openHit = await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false);
            if (openHit is null)
            {
                return;
            }

            await TapAsync(tx, ty, 420, cancellationToken).ConfigureAwait(false);
        }
    }

    private static List<string> CleanOcrStageCandidates(string rawText)
    {
        if (string.IsNullOrWhiteSpace(rawText))
        {
            return [];
        }

        string t = _ocrPrefixStripRegex.Replace(rawText.ToUpperInvariant().Trim(), string.Empty).Trim();
        t = t.Replace(" ", string.Empty, StringComparison.Ordinal)
            .Replace("—", "-", StringComparison.Ordinal)
            .Replace("–", "-", StringComparison.Ordinal)
            .Replace("一", "-", StringComparison.Ordinal)
            .Replace("_", "-", StringComparison.Ordinal)
            .Replace("'", string.Empty, StringComparison.Ordinal);

        if (string.IsNullOrEmpty(t) || !t.Contains('-', StringComparison.Ordinal))
        {
            return [];
        }

        List<string> cands =
        [
            t,
            _ocrLeadingZeroDigitRegex.Replace(t, "$1"),
            _ocrZeroAfterDashRegex.Replace(t, "-0$1"),
            _ocrLeadingZeroAlphaRegex.Replace(t, "O$1"),
            _ocrTrailingOneRegex.Replace(t, "-1"),
        ];

        if (t.StartsWith('S') && t.Contains("-O", StringComparison.Ordinal))
        {
            cands.Add(t.Replace("-O", "-0", StringComparison.Ordinal));
        }

        if (_ocrHellPrefixFixRegex.Match(t) is { Success: true } mHell)
        {
            cands.Add("H" + mHell.Groups[1].Value);
        }

        if (_ocrTrailingDropDigitRegex.Match(t) is { Success: true } mTrail)
        {
            cands.Add(mTrail.Groups[1].Value);
        }

        if (_ocrSpuriousLeadingOneRegex.Match(t) is { Success: true } mLeadOne)
        {
            cands.Add(mLeadOne.Groups[1].Value);
        }

        return cands.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
    }

    private async Task<(string? ActiveGroupKey, List<MapStageNode> Nodes)> DetectVisibleStagesAsync(
        string? knownGroupKey,
        CancellationToken cancellationToken)
    {
        var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        if (bgr is null)
        {
            return (knownGroupKey, []);
        }

        List<DetectedStagePill> pills;
        try
        {
            pills = DetectStagePills(bgr);
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(bgr);
        }

        if (pills.Count == 0)
        {
            return (knownGroupKey, []);
        }

        List<(DetectedStagePill Pill, List<string> Candidates)> ocrResults = new(pills.Count);
        Dictionary<string, int> groupVotes = new(StringComparer.OrdinalIgnoreCase);

        foreach (var pill in pills)
        {
            var activePill = pill;
            var hit = await RunProbeOnceAsync([activePill.TaskName], cancellationToken).ConfigureAwait(false);
            if (hit is { Text.Length: > 0 } h0
                && h0.Text.Contains("PERAT", StringComparison.OrdinalIgnoreCase))
            {
                // H 绝境关卡底部绶带 OPERATION 相对左上角 H 代号存在固定几何偏移（dx ≈ +29, dy ≈ +35）
                string shiftedUpLeft = SelectPillTaskName(Math.Max(12, h0.X - 55), Math.Max(94, h0.Y - 40));
                var upHit = await RunProbeOnceAsync([shiftedUpLeft], cancellationToken).ConfigureAwait(false);
                if (upHit is { Text.Length: > 0 } uh && CleanOcrStageCandidates(uh.Text).Count > 0)
                {
                    activePill = activePill with {
                        TaskName = shiftedUpLeft,
                        TapX = Math.Clamp(h0.X - 4, 20, ScreenW - 20),
                        TapY = Math.Clamp(h0.Y - 20, 95, ScreenH - 90),
                    };
                    hit = upHit;
                }
                else
                {
                    string shiftedDown = SelectPillTaskName(Math.Max(12, h0.X - 24), Math.Min(584, h0.Y + 10));
                    activePill = activePill with { TaskName = shiftedDown };
                    hit = await RunProbeOnceAsync([shiftedDown], cancellationToken).ConfigureAwait(false);
                }
            }

            if (hit is not { Text.Length: > 0 })
            {
                continue;
            }

            var cands = CleanOcrStageCandidates(hit.Value.Text);
            if (cands.Count == 0)
            {
                continue;
            }

            ocrResults.Add((activePill, cands));
            foreach (string cand in cands)
            {
                if (Prts.AllStagesByCode.TryGetValue(cand, out var anyMeta))
                {
                    string gk = GetStageGroupKey(anyMeta.Code);
                    groupVotes[gk] = groupVotes.GetValueOrDefault(gk) + 1;
                    break;
                }
            }
        }

        string? detectedGroupKey = !string.IsNullOrEmpty(knownGroupKey)
            ? knownGroupKey
            : groupVotes.OrderByDescending(kv => kv.Value).Select(kv => kv.Key).FirstOrDefault();

        Dictionary<string, MapStageNode> nodes = new(StringComparer.OrdinalIgnoreCase);
        foreach (var (pill, cands) in ocrResults)
        {
            OriginitePrtsService.StageMeta? matchedMeta = null;
            if (!string.IsNullOrEmpty(detectedGroupKey))
            {
                foreach (string cand in cands)
                {
                    var meta = Prts.GetStageMeta(cand);
                    if (meta is not null && string.Equals(GetStageGroupKey(meta.Code), detectedGroupKey, StringComparison.OrdinalIgnoreCase))
                    {
                        matchedMeta = meta;
                        break;
                    }
                }
            }

            if (matchedMeta is null)
            {
                foreach (string cand in cands)
                {
                    var meta = Prts.GetStageMeta(cand);
                    if (meta is not null)
                    {
                        matchedMeta = meta;
                        break;
                    }
                }
            }

            if (matchedMeta is null)
            {
                continue;
            }

            detectedGroupKey ??= GetStageGroupKey(matchedMeta.Code);
            nodes[matchedMeta.Code] = new MapStageNode(
                matchedMeta.Code,
                matchedMeta,
                pill.TapX,
                pill.TapY,
                pill.Badge);
        }

        var sorted = nodes.Values.OrderBy(n => n.TapX).ThenBy(n => n.TapY).ToList();
        return (detectedGroupKey, sorted);
    }

    private async Task<StagePanelStatus> InspectStagePanelAsync(
        MapStageNode node,
        bool inEp10To14ToughEnv,
        CancellationToken cancellationToken)
    {
        await TapAsync(node.TapX, node.TapY, 650, cancellationToken).ConfigureAwait(false);
        var openHit = await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false);
        if (openHit is null)
        {
            await TapAsync(node.TapX, node.TapY, 650, cancellationToken).ConfigureAwait(false);
            openHit = await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false);
            if (openHit is null)
            {
                return new StagePanelStatus(false, node.Code, false, false, null, null);
            }
        }

        int? curSanity = null;
        int? stageCost = null;
        if (_options.ExecutionMode == 0 && _options.SanityStrategy == 0)
        {
            var sanHit = await RunProbeOnceAsync(["Panel_Sanity"], cancellationToken).ConfigureAwait(false);
            if (sanHit is { Text.Length: > 0 })
            {
                var mSan = _progressFractionRegex.Match(sanHit.Value.Text);
                if (mSan.Success && int.TryParse(mSan.Groups[1].Value, out int parsedSan))
                {
                    curSanity = parsedSan;
                }
            }

            var costHit = await RunProbeOnceAsync(["Panel_Cost"], cancellationToken).ConfigureAwait(false);
            if (costHit is { Text.Length: > 0 })
            {
                var mCost = _stageCostRegex.Match(costHit.Value.Text.Trim());
                if (mCost.Success && int.TryParse(mCost.Groups[1].Value, out int parsedCost))
                {
                    stageCost = parsedCost;
                }
            }
        }

        var raidStateHit = await RunProbeOnceAsync(["Panel_InRaid", "Panel_NormalBtn"], cancellationToken).ConfigureAwait(false);
        if (raidStateHit is not null && !inEp10To14ToughEnv)
        {
            await TapAsync(665, 660, 550, cancellationToken).ConfigureAwait(false);
        }

        var stars3Hit = !inEp10To14ToughEnv
            ? await RunProbeOnceAsync(["Panel_Stars3"], cancellationToken).ConfigureAwait(false)
            : null;

        var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        try
        {
            if (inEp10To14ToughEnv)
            {
                bool toughDone = bgr is not null && CountPanelStarBlobs(bgr, 1010, 1265, 60, 165, cyanStars: false) >= 3;
                return new StagePanelStatus(true, node.Code, true, toughDone, curSanity, stageCost);
            }

            bool isHellStage = _hellStageCodeRegex.IsMatch(node.Code);
            int cyanStars = stars3Hit is not null
                ? 3
                : (bgr is not null ? CountPanelStarBlobs(bgr, 1010, 1265, 60, 165, cyanStars: true) : 0);
            int whiteStars = isHellStage && cyanStars < 3 && bgr is not null
                ? CountPanelStarBlobs(bgr, 1010, 1265, 60, 165, cyanStars: false)
                : 0;
            bool normal3Star = cyanStars >= 3
                || whiteStars >= 3
                || node.Badge is HexBadgeState.BlueNormal3Star or HexBadgeState.SilverBothCleared;

            bool raidCleared;
            if (!node.Meta.HasRaidOriginite)
            {
                raidCleared = true;
            }
            else if (!normal3Star)
            {
                raidCleared = false;
            }
            else if (node.Meta.IsEp10To14)
            {
                raidCleared = true;
            }
            else if (node.Badge == HexBadgeState.SilverBothCleared)
            {
                raidCleared = true;
            }
            else if (node.Meta.IsEp15Plus)
            {
                await TapAsync(665, 660, 600, cancellationToken).ConfigureAwait(false);
                var bgrRaid = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
                try
                {
                    raidCleared = bgrRaid is not null && CountPanelStarBlobs(bgrRaid, 1010, 1265, 60, 165, cyanStars: false) >= 1;
                }
                finally
                {
                    if (bgrRaid is not null)
                    {
                        ArrayPool<byte>.Shared.Return(bgrRaid);
                    }
                }

                await TapAsync(665, 660, 500, cancellationToken).ConfigureAwait(false);
            }
            else
            {
                // 主线 0~9 章与插曲/别传：地图六边形仍为青蓝色说明仅通关普通三星、尚未通关突袭
                raidCleared = false;
            }

            return new StagePanelStatus(true, node.Code, normal3Star, raidCleared, curSanity, stageCost);
        }
        finally
        {
            if (bgr is not null)
            {
                ArrayPool<byte>.Shared.Return(bgr);
            }
        }
    }

    private async Task EnsureReturnedToStageMapAsync(CancellationToken cancellationToken)
    {
        bool dismissedPostBattleResult = false;
        for (int i = 0; i < 8; i++)
        {
            var hit = await RunProbeOnceAsync(_postBattleCandidates, cancellationToken).ConfigureAwait(false);
            if (hit is not { } matched)
            {
                break;
            }

            if (matched.Task is "OcrSanityPotion" or "OcrSanityStone")
            {
                await TapAsync(780, 595, 700, cancellationToken).ConfigureAwait(false);
                if (_options.SanityStrategy == 0 || matched.Task == "OcrSanityStone")
                {
                    throw new OriginiteSanityExhaustedException(
                        LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.SanityExhausted"));
                }

                continue;
            }

            if (matched.Task == "OcrPostBattleResult")
            {
                dismissedPostBattleResult = true;
                await TapAsync(640, 670, 750, cancellationToken).ConfigureAwait(false);
                await TapAsync(640, 670, 1250, cancellationToken).ConfigureAwait(false);
                continue;
            }

            if (matched.Task == "OcrPostBattleSquad")
            {
                await TapAsync(55, 42, 1000, cancellationToken).ConfigureAwait(false);
                continue;
            }

            if (matched.Task == "OcrPanelOpenCheck")
            {
                break;
            }
        }

        // H 绝境关卡首通结算由本方法点击 ｢行动结束｣ 退出，随后需等待约 4~5 秒黑屏 Loading 过场加载出关卡地图
        if (dismissedPostBattleResult)
        {
            for (int wait = 0; wait < 7; wait++)
            {
                var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
                int pillCount = 0;
                try
                {
                    if (bgr is not null)
                    {
                        pillCount = DetectStagePills(bgr).Count;
                    }
                }
                finally
                {
                    if (bgr is not null)
                    {
                        ArrayPool<byte>.Shared.Return(bgr);
                    }
                }

                if (pillCount > 0)
                {
                    break;
                }

                await Task.Delay(950, cancellationToken).ConfigureAwait(false);
            }
        }

        await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
    }

    private async Task<bool> VerifyStageClearedAfterBattleAsync(
        string code,
        bool isRaid,
        bool inEp10To14ToughEnv,
        CancellationToken cancellationToken)
    {
        string grp = GetStageGroupKey(code);
        MapStageNode? node = null;
        for (int attempt = 0; attempt < 5; attempt++)
        {
            var (_, nodes) = await DetectVisibleStagesAsync(grp, cancellationToken).ConfigureAwait(false);
            node = nodes.FirstOrDefault(n => string.Equals(n.Code, code, StringComparison.OrdinalIgnoreCase));
            if (node is not null || nodes.Count > 0)
            {
                break;
            }

            if (attempt == 1)
            {
                await EnsureReturnedToStageMapAsync(cancellationToken).ConfigureAwait(false);
            }
            else
            {
                await Task.Delay(1000, cancellationToken).ConfigureAwait(false);
            }
        }

        if (node is null)
        {
            return false;
        }

        if (!inEp10To14ToughEnv)
        {
            if (!isRaid && node.Badge is HexBadgeState.BlueNormal3Star or HexBadgeState.SilverBothCleared)
            {
                return true;
            }

            if (isRaid && node.Badge == HexBadgeState.SilverBothCleared)
            {
                return true;
            }
        }

        var status = await InspectStagePanelAsync(node, inEp10To14ToughEnv, cancellationToken).ConfigureAwait(false);
        await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
        return status.Opened && (isRaid ? status.RaidCleared : status.Normal3Star);
    }

    private async Task<bool> ExecuteStageBattleAsync(
        string code,
        bool isRaid,
        bool inEp10To14ToughEnv,
        CancellationToken cancellationToken)
    {
        string modeStr = isRaid
            ? LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Raid")
            : LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Normal3Star");

        _detectedUnclaimedCount++;
        var failedIds = _progress.GetFailedJobs(code, isRaid);
        var candidates = await Prts.QueryCandidatesAsync(code, isRaid, failedIds, cancellationToken).ConfigureAwait(false);

        if (candidates.Count == 0)
        {
            LogWarning(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.NoMatchingCopilot",
                code,
                modeStr));
            EmitProgress();
            return false;
        }

        if (IsNonCombatMode)
        {
            var top = candidates[0];
            string borrow = top.MissingOpers.Count > 0
                ? LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.BorrowFormat", top.MissingOpers[0])
                : LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.OwnedAll");
            LogMessage(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.ScanReportItem",
                code,
                modeStr,
                top.DocId,
                top.Title,
                borrow,
                top.Like,
                top.Score));
            EmitProgress();
            return false;
        }

        int attempts = Math.Min(DefaultMaxRetriesPerStage, candidates.Count);
        bool usePotion = _options.SanityStrategy == 1;
        bool allowSupportBorrow = _options.BoxMatchMode != 1;

        for (int idx = 0; idx < attempts; idx++)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var cand = candidates[idx];
            string borrow = cand.MissingOpers.Count > 0
                ? LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.BorrowFormat", cand.MissingOpers[0])
                : LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.OwnedAll");

            LogInfo(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.AttemptStart",
                idx + 1,
                attempts,
                code,
                modeStr,
                cand.DocId,
                cand.Title,
                borrow,
                cand.Score,
                cand.Like));

            string jobFile;
            try
            {
                jobFile = await Prts.DownloadJobJsonAsync(cand, code, isRaid, cancellationToken).ConfigureAwait(false);
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to download PRTS job #{DocId}", cand.DocId);
                LogError(ex.Message);
                _progress.MarkFailedJob(code, isRaid, cand.DocId);
                continue;
            }

            await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
            bool maaIsRaid = !inEp10To14ToughEnv && isRaid;

            var outcome = await RunSingleCopilotBattleAsync(
                jobFile: jobFile,
                isRaid: maaIsRaid,
                needSupportUnit: allowSupportBorrow || cand.MissingOpers.Count > 0,
                usePotion: usePotion,
                cancellationToken: cancellationToken).ConfigureAwait(false);

            if (outcome.SanityInsufficient)
            {
                await CheckAndDismissSanityPopupAsync(cancellationToken).ConfigureAwait(false);
                throw new OriginiteSanityExhaustedException(
                    LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.SanityExhausted"));
            }

            await Task.Delay(1200, cancellationToken).ConfigureAwait(false);
            await EnsureReturnedToStageMapAsync(cancellationToken).ConfigureAwait(false);

            bool verified = await VerifyStageClearedAfterBattleAsync(code, isRaid, inEp10To14ToughEnv, cancellationToken).ConfigureAwait(false);
            if (!verified && outcome.BattleStars == 3 && !outcome.MissionFailed)
            {
                verified = true;
            }

            if (verified)
            {
                _progress.RecordClear(code, isRaid, cand.DocId, cand.Title, modeStr);
                _sessionOriginiteEarned++;
                EmitProgress();

                LogSuccess(LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Log.OriginiteEarned",
                    code,
                    modeStr,
                    _sessionOriginiteEarned,
                    _progress.OriginiteEarned));

                return true;
            }

            LogWarning(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.AttemptFailedRetry",
                cand.DocId,
                code,
                modeStr));
            _progress.MarkFailedJob(code, isRaid, cand.DocId);
        }

        LogWarning(LocalizationHelper.GetStringFormat(
            "Toolbox.MiniGame.OriginiteHunter.Log.StageDeferred",
            code,
            modeStr,
            attempts));
        return false;
    }

    private async Task<BattleRunOutcome> RunSingleCopilotBattleAsync(
        string jobFile,
        bool isRaid,
        bool needSupportUnit,
        bool usePotion,
        CancellationToken cancellationToken)
    {
        bool missionFailed = false;
        bool formationError = false;
        bool sanityInsufficient = false;
        int? battleStars = null;

        var tcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);

        void OnRawCallback(AsstMsg msg, JObject details)
        {
            if (msg == AsstMsg.SubTaskStart)
            {
                string tname = details["details"]?["task"]?.ToString() ?? details["subtask"]?.ToString() ?? string.Empty;
                if (tname is "FightMissionFailed" or "FightMissionFailedAndStop")
                {
                    missionFailed = true;
                }
                else if (tname is "Copilot@StageDrops-Stars-3"
                    or "StageDrops-Stars-3"
                    or "Copilot@StageDrops-Stars-Adverse"
                    or "StageDrops-Stars-Adverse")
                {
                    battleStars = 3;
                }
                else if (tname is "StageQueue@UseMedicine" or "UseMedicine")
                {
                    if (_options.SanityStrategy == 0)
                    {
                        sanityInsufficient = true;
                        Instances.AsstProxy.AsstStop();
                    }
                }
                else if (tname is "StageQueue@NoStone" or "StageQueue@UseStone" or "NoStone" or "UseStone")
                {
                    if (_options.SanityStrategy is 0 or 1)
                    {
                        sanityInsufficient = true;
                        Instances.AsstProxy.AsstStop();
                    }
                }
            }
            else if (msg == AsstMsg.SubTaskExtraInfo)
            {
                string what = details["what"]?.ToString() ?? string.Empty;
                if (what == "StageDrops" && details["details"]?["stars"] is { Type: JTokenType.Integer } starsTok)
                {
                    battleStars = starsTok.Value<int>();
                }
            }
            else if (msg == AsstMsg.SubTaskError)
            {
                if (details["subtask"]?.ToString() == "BattleFormationTask")
                {
                    formationError = true;
                    Instances.AsstProxy.AsstStop();
                }
            }
            else if (msg is AsstMsg.AllTasksCompleted or AsstMsg.TaskChainStopped)
            {
                tcs.TrySetResult(true);
            }
        }

        var copilotTask = new AsstCopilotTask {
            Formation = true,
            FormationIndex = _options.FormationIndex,
            SupportUnitUsage = needSupportUnit ? 1 : 0,
            AddTrust = _options.AddTrust,
            IgnoreRequirements = true,
            LoopTimes = 1,
            UseSanityPotion = usePotion,
            OperBoxDataPath = _options.OperBoxDataPath,
            MultiTasks =
            [
                new AsstCopilotTask.MultiTask {
                    Index = 0,
                    FileName = jobFile,
                    IsRaid = isRaid,
                },
            ],
        };

        await WaitForCoreIdleAsync(cancellationToken).ConfigureAwait(false);

        Instances.AsstProxy.RawCallbackReceived += OnRawCallback;
        try
        {
            var (appended, _) = Instances.AsstProxy.AsstAppendTaskWithEncoding(AsstProxy.TaskType.Copilot, copilotTask);
            if (!appended)
            {
                return new BattleRunOutcome(true, false, false, null);
            }

            if (!Instances.AsstProxy.AsstStart())
            {
                await WaitForCoreIdleAsync(cancellationToken).ConfigureAwait(false);
                if (!Instances.AsstProxy.AsstStart())
                {
                    Instances.AsstProxy.AsstStop();
                    return new BattleRunOutcome(true, false, false, null);
                }
            }

            using var timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeoutCts.CancelAfter(TimeSpan.FromMinutes(18));

            await using var reg = timeoutCts.Token.Register(() => {
                Instances.AsstProxy.AsstStop();
                tcs.TrySetResult(false);
            });

            await tcs.Task.ConfigureAwait(false);
            await WaitForCoreIdleAsync(cancellationToken).ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();

            if (formationError)
            {
                LogWarning(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.FormationMissingAbort"));
            }

            return new BattleRunOutcome(missionFailed, formationError, sanityInsufficient, battleStars);
        }
        finally
        {
            Instances.AsstProxy.RawCallbackReceived -= OnRawCallback;
        }
    }

    private async Task<(int ClearedCount, bool AllVisibleDone)> ScanAndClearCurrentSubmapAsync(
        string label,
        bool inEp10To14ToughEnv,
        CancellationToken cancellationToken)
    {
        await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);

        var (mapGroupKey, initialNodes) = await DetectVisibleStagesAsync(null, cancellationToken).ConfigureAwait(false);
        if (!string.IsNullOrEmpty(mapGroupKey) && !(_options.IncludeMainStory && _options.IncludeSideStory))
        {
            bool isMain = mapGroupKey.StartsWith("EP_", StringComparison.Ordinal);
            if ((isMain && !_options.IncludeMainStory) || (!isMain && !_options.IncludeSideStory))
            {
                LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CategoryFiltered", label));
                return (0, false);
            }
        }

        // 将横版关卡地图快速回拉至最左侧起点（若已在最左侧则第 1 次对比即退出）
        var curNodes = initialNodes;
        int rewindY = PickSafeSwipeY(curNodes);
        for (int i = 0; i < 6; i++)
        {
            var prevRewindGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            await RunActionTaskAsync($"SwipeMapRewind_{rewindY}", cancellationToken).ConfigureAwait(false);
            var nextRewindGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            if (ComputeMeanGrayAbsDiff(prevRewindGray, nextRewindGray, 120, 560) < 2.8)
            {
                break;
            }
        }

        (mapGroupKey, curNodes) = await DetectVisibleStagesAsync(mapGroupKey, cancellationToken).ConfigureAwait(false);

        HashSet<string> checkedInPass = new(StringComparer.OrdinalIgnoreCase);
        int clearedHere = 0;
        int clearedSinceLastFullSweep = 0;
        bool anyUnclaimedLeft = false;
        int stagnantSwipes = 0;
        bool needNodeRefresh = false;

        while (stagnantSwipes < 2)
        {
            bool madeProgressOnScreen = true;
            while (madeProgressOnScreen)
            {
                madeProgressOnScreen = false;
                cancellationToken.ThrowIfCancellationRequested();

                if (_options.SanityStrategy == 0 && await CheckAndDismissSanityPopupAsync(cancellationToken).ConfigureAwait(false))
                {
                    throw new OriginiteSanityExhaustedException(
                        LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.SanityExhausted"));
                }

                if (needNodeRefresh)
                {
                    (mapGroupKey, curNodes) = await DetectVisibleStagesAsync(mapGroupKey, cancellationToken).ConfigureAwait(false);
                    needNodeRefresh = false;
                }

                bool progressDirtied = false;
                foreach (var node in curNodes)
                {
                    string code = node.Code;
                    string passKey = $"{code}:{(inEp10To14ToughEnv ? "tough" : "std")}";
                    if (checkedInPass.Contains(passKey))
                    {
                        continue;
                    }

                    bool checkNormal = _options.CheckNormal3Star;
                    bool needRaid = _options.CheckRaidMode && node.Meta.HasRaidOriginite && !node.Meta.IsEp10To14;

                    if (inEp10To14ToughEnv)
                    {
                        if (!_options.CheckRaidMode || _progress.ClaimedRaid.Contains(code))
                        {
                            checkedInPass.Add(passKey);
                            continue;
                        }
                    }
                    else
                    {
                        bool normalKnownDone = !checkNormal || _progress.ClaimedNormal.Contains(code);
                        bool raidKnownDone = !needRaid || _progress.ClaimedRaid.Contains(code);
                        if (normalKnownDone && raidKnownDone)
                        {
                            checkedInPass.Add(passKey);
                            continue;
                        }

                        // 银白实心六边形：普通三星与突袭均已通关，无需点开关卡面板
                        if (node.Badge == HexBadgeState.SilverBothCleared && !node.Meta.IsEp10To14 && !node.Meta.IsEp15Plus)
                        {
                            if (_progress.ClaimedNormal.Add(code) | _progress.ClaimedRaid.Add(code))
                            {
                                progressDirtied = true;
                            }

                            checkedInPass.Add(passKey);
                            continue;
                        }

                        // 青蓝实心六边形：普通三星已通关；若该关无突袭源石则直接双项跳过，无需点开面板
                        if (node.Badge == HexBadgeState.BlueNormal3Star)
                        {
                            if (_progress.ClaimedNormal.Add(code))
                            {
                                progressDirtied = true;
                            }

                            if (!node.Meta.HasRaidOriginite && !node.Meta.IsEp10To14)
                            {
                                if (_progress.ClaimedRaid.Add(code))
                                {
                                    progressDirtied = true;
                                }
                            }

                            if (!needRaid)
                            {
                                checkedInPass.Add(passKey);
                                continue;
                            }
                        }
                    }

                    if (progressDirtied)
                    {
                        _progress.Save();
                        EmitProgress();
                        progressDirtied = false;
                    }

                    madeProgressOnScreen = true;
                    needNodeRefresh = true;
                    var status = await InspectStagePanelAsync(node, inEp10To14ToughEnv, cancellationToken).ConfigureAwait(false);
                    if (!status.Opened)
                    {
                        anyUnclaimedLeft = true;
                        checkedInPass.Add(passKey);
                        continue;
                    }

                    if (inEp10To14ToughEnv)
                    {
                        if (status.RaidCleared)
                        {
                            _progress.ClaimedRaid.Add(code);
                            _progress.Save();
                            EmitProgress();
                            await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                            checkedInPass.Add(passKey);
                            continue;
                        }
                    }
                    else
                    {
                        if (status.Normal3Star)
                        {
                            _progress.ClaimedNormal.Add(code);
                        }

                        if ((status.RaidCleared || !node.Meta.HasRaidOriginite) && status.Normal3Star && !node.Meta.IsEp10To14)
                        {
                            _progress.ClaimedRaid.Add(code);
                        }

                        bool wantNormal = checkNormal && !status.Normal3Star;
                        bool wantRaid = needRaid && !status.RaidCleared;
                        if (!wantNormal && !wantRaid)
                        {
                            _progress.Save();
                            EmitProgress();
                            await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                            checkedInPass.Add(passKey);
                            continue;
                        }
                    }

                    if (_options.ExecutionMode == 0
                        && _options.SanityStrategy == 0
                        && status.CurrentSanity is { } curSan
                        && status.StageCost is { } stgCost
                        && curSan < stgCost)
                    {
                        await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                        throw new OriginiteSanityExhaustedException(
                            LocalizationHelper.GetStringFormat(
                                "Toolbox.MiniGame.OriginiteHunter.Log.NaturalSanityBelowCost",
                                curSan,
                                code,
                                stgCost));
                    }

                    await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);

                    if (inEp10To14ToughEnv)
                    {
                        bool ok = await ExecuteStageBattleAsync(code, isRaid: true, inEp10To14ToughEnv: true, cancellationToken).ConfigureAwait(false);
                        if (ok)
                        {
                            clearedHere++;
                            clearedSinceLastFullSweep++;
                            madeProgressOnScreen = true;
                        }
                        else
                        {
                            anyUnclaimedLeft = true;
                        }
                    }
                    else
                    {
                        bool normalOk = status.Normal3Star;
                        if (checkNormal && !normalOk)
                        {
                            normalOk = await ExecuteStageBattleAsync(code, isRaid: false, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
                            if (normalOk)
                            {
                                clearedHere++;
                                clearedSinceLastFullSweep++;
                                madeProgressOnScreen = true;
                            }
                            else
                            {
                                anyUnclaimedLeft = true;
                            }
                        }

                        bool canQueueRaid = normalOk || (IsNonCombatMode && checkNormal);
                        if (canQueueRaid && needRaid && !status.RaidCleared)
                        {
                            if (_options.ExecutionMode == 0 && _options.SanityStrategy == 0)
                            {
                                var (_, refreshedNodes) = await DetectVisibleStagesAsync(mapGroupKey, cancellationToken).ConfigureAwait(false);
                                var rNode = refreshedNodes.FirstOrDefault(n => string.Equals(n.Code, code, StringComparison.OrdinalIgnoreCase));
                                if (rNode is not null)
                                {
                                    var st2 = await InspectStagePanelAsync(rNode, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
                                    await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                                    if (st2.CurrentSanity is { } curSan2 && st2.StageCost is { } stgCost2 && curSan2 < stgCost2)
                                    {
                                        throw new OriginiteSanityExhaustedException(
                                            LocalizationHelper.GetStringFormat(
                                                "Toolbox.MiniGame.OriginiteHunter.Log.NaturalSanityBelowCost",
                                                curSan2,
                                                code,
                                                stgCost2));
                                    }
                                }
                            }

                            bool raidOk = await ExecuteStageBattleAsync(code, isRaid: true, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
                            if (raidOk)
                            {
                                clearedHere++;
                                clearedSinceLastFullSweep++;
                                madeProgressOnScreen = true;
                            }
                            else
                            {
                                anyUnclaimedLeft = true;
                            }
                        }
                    }

                    checkedInPass.Add(passKey);
                    if (madeProgressOnScreen && !IsNonCombatMode)
                    {
                        break;
                    }
                }

                if (progressDirtied)
                {
                    _progress.Save();
                    EmitProgress();
                }
            }

            await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
            if (needNodeRefresh)
            {
                (mapGroupKey, curNodes) = await DetectVisibleStagesAsync(mapGroupKey, cancellationToken).ConfigureAwait(false);
                needNodeRefresh = false;
            }

            var prevGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            int swipeY = PickSafeSwipeY(curNodes);

            await RunActionTaskAsync($"SwipeMapRight_{swipeY}", cancellationToken).ConfigureAwait(false);

            var nextGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            double diff = ComputeMeanGrayAbsDiff(prevGray, nextGray, 120, 560);
            if (diff < 2.8)
            {
                stagnantSwipes++;
                continue;
            }

            (mapGroupKey, curNodes) = await DetectVisibleStagesAsync(mapGroupKey, cancellationToken).ConfigureAwait(false);
            bool hasUnchecked = curNodes.Any(n => !checkedInPass.Contains($"{n.Code}:{(inEp10To14ToughEnv ? "tough" : "std")}"));
            stagnantSwipes = hasUnchecked ? 0 : stagnantSwipes + 1;

            // 若本轮通关了关卡（可能新解锁后续关卡或 H 绝境关卡），到达右端后回拉复核一轮确保链式解锁不遗漏
            if (stagnantSwipes >= 2 && clearedSinceLastFullSweep > 0)
            {
                clearedSinceLastFullSweep = 0;
                stagnantSwipes = 0;
                int rwY = PickSafeSwipeY(curNodes);
                for (int i = 0; i < 6; i++)
                {
                    var pGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                    await RunActionTaskAsync($"SwipeMapRewind_{rwY}", cancellationToken).ConfigureAwait(false);
                    var nGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                    if (ComputeMeanGrayAbsDiff(pGray, nGray, 120, 560) < 2.8)
                    {
                        break;
                    }
                }

                (mapGroupKey, curNodes) = await DetectVisibleStagesAsync(mapGroupKey, cancellationToken).ConfigureAwait(false);
            }
        }

        return (clearedHere, checkedInPass.Count > 0 && !anyUnclaimedLeft);
    }

    private async Task<List<(int X, int Y)>> DetectSideStorySubmapTabsAsync(CancellationToken cancellationToken)
    {
        List<(int X, int Y, string Text)> hits = [];
        for (int i = 0; i < 6; i++)
        {
            var subHit = await RunProbeOnceAsync([$"SubTab_{i}"], cancellationToken).ConfigureAwait(false);
            if (subHit is not { Text.Length: >= 2 } h)
            {
                continue;
            }

            string txt = h.Text.Trim();
            if (txt.All(char.IsAsciiDigit)
                || _subTabNoiseKeywords.Any(kw => txt.Contains(kw, StringComparison.OrdinalIgnoreCase))
                || _progressFractionRegex.IsMatch(txt))
            {
                continue;
            }

            if (hits.Any(existing => Math.Abs(existing.X - h.Cx) < 92
                || string.Equals(existing.Text, txt, StringComparison.OrdinalIgnoreCase)))
            {
                continue;
            }

            hits.Add((h.Cx, h.Cy, txt));
        }

        return hits.Count >= 2
            ? hits.OrderBy(t => t.X).Select(t => (t.X, t.Y)).ToList()
            : [];
    }

    private async Task<bool> ScanAndClearOpenChapterOrEventAsync(string title, CancellationToken cancellationToken)
    {
        var mapCtx = await RunProbeOnceAsync(["MapCtx_Ep10To14Env", "MapCtx_Episode"], cancellationToken).ConfigureAwait(false);
        bool isEp10To14 = mapCtx is { Task: "MapCtx_Ep10To14Env" };
        bool hasEpisodeSwitcher = mapCtx is { Task: "MapCtx_Episode" };

        if (isEp10To14)
        {
            if (!_options.IncludeMainStory)
            {
                LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CategoryFiltered", title));
                return false;
            }

            LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanEp9To14Map", title));
            string envText = mapCtx?.Text ?? string.Empty;
            bool okStd = true, okTough = true;

            if (_options.CheckNormal3Star)
            {
                if (!envText.Contains("实战", StringComparison.Ordinal))
                {
                    await RunActionTaskAsync("ChapterDifficultyNormal", cancellationToken).ConfigureAwait(false);
                    await Task.Delay(900, cancellationToken).ConfigureAwait(false);
                    envText = "实战环境";
                }

                (_, okStd) = await ScanAndClearCurrentSubmapAsync($"{title}-Std", inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
            }

            if (_options.CheckRaidMode)
            {
                if (!envText.Contains("险地", StringComparison.Ordinal) && !envText.Contains("磨难", StringComparison.Ordinal))
                {
                    await RunActionTaskAsync("ChapterDifficultyHard", cancellationToken).ConfigureAwait(false);
                    await Task.Delay(900, cancellationToken).ConfigureAwait(false);
                }

                (_, okTough) = await ScanAndClearCurrentSubmapAsync($"{title}-Tough", inEp10To14ToughEnv: true, cancellationToken).ConfigureAwait(false);
            }

            return okStd && okTough;
        }

        if (!hasEpisodeSwitcher)
        {
            var subTabs = await DetectSideStorySubmapTabsAsync(cancellationToken).ConfigureAwait(false);
            if (subTabs.Count >= 2)
            {
                if (!_options.IncludeSideStory)
                {
                    LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CategoryFiltered", title));
                    return false;
                }

                LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanMultiSubmap", title, subTabs.Count));
                bool allOk = true;
                for (int idx = 0; idx < subTabs.Count; idx++)
                {
                    var (tx, ty) = subTabs[idx];
                    await TapAsync(tx, ty, 950, cancellationToken).ConfigureAwait(false);
                    var (_, okSub) = await ScanAndClearCurrentSubmapAsync($"{title}#{idx + 1}", inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
                    allOk &= okSub;
                }

                return allOk;
            }
        }

        LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanSingleMap", title));
        var (_, ok) = await ScanAndClearCurrentSubmapAsync(title, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
        return ok;
    }

    private async Task RunAllCollectionsAsync(CancellationToken cancellationToken)
    {
        LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.StartAllCollections"));
        if (!await NavigateToCollectionAsync(scrollToTop: true, cancellationToken).ConfigureAwait(false))
        {
            LogError(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.NavigateCollectionFailed"));
            return;
        }

        HashSet<string> visitedSessionKeys = new(StringComparer.Ordinal);
        int scrollStep = 0;
        const int MaxScrollSteps = 24;
        string modeMask = CurrentModeMask;

        int initialSkipSteps = _progress.LastScrollStep;
        if (initialSkipSteps > 0)
        {
            LogInfo(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.ResumingScrollStep",
                initialSkipSteps,
                _progress.LastCollection));
            for (int i = 0; i < Math.Min(initialSkipSteps, MaxScrollSteps - 1); i++)
            {
                await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
                scrollStep++;
            }
        }

        while (scrollStep < MaxScrollSteps)
        {
            cancellationToken.ThrowIfCancellationRequested();

            _progress.LastScrollStep = scrollStep;
            var (targetCard, eligibleCategoryCount) = await FindNextIncompleteCardAsync(
                scrollStep,
                visitedSessionKeys,
                modeMask,
                cancellationToken).ConfigureAwait(false);

            // 若仅勾选主线章节且当前翻页已进入 4 列插曲/别传区（本页无任何 5 列主线卡片且 scrollStep >= 1），直接结束巡检
            if (_options.IncludeMainStory && !_options.IncludeSideStory && scrollStep >= 1 && eligibleCategoryCount == 0)
            {
                LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.AllCollectionsCompleted"));
                _progress.LastScrollStep = 0;
                _progress.Save();
                break;
            }

            if (targetCard is { } selected)
            {
                visitedSessionKeys.Add(selected.BaseSlotKey);
                visitedSessionKeys.Add(selected.SlotKey);
                await TapAsync(selected.TapX, selected.TapY, 950, cancellationToken).ConfigureAwait(false);

                var (entered, realTitle, crystalLocked) = await EnterFromIntroPageAsync(selected, cancellationToken).ConfigureAwait(false);
                string displayTitle = !string.IsNullOrWhiteSpace(realTitle) ? realTitle : selected.FallbackTitle;

                if (!string.IsNullOrWhiteSpace(realTitle))
                {
                    visitedSessionKeys.Add(realTitle);
                }

                _progress.LastCollection = displayTitle;
                _progress.LastScrollStep = scrollStep;
                _progress.Save();

                if (Prts.ExcludedEvents.Any(ev => displayTitle.Contains(ev, StringComparison.OrdinalIgnoreCase)))
                {
                    LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ExcludedKeywordSkip", displayTitle));
                }
                else if (crystalLocked)
                {
                    LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CrystalLockedSkip", displayTitle));
                    _progress.CrystalLockedCollections.Add(selected.BaseSlotKey);
                    _progress.CrystalLockedCollections.Add(selected.SlotKey);
                    if (!string.IsNullOrWhiteSpace(realTitle))
                    {
                        _progress.CrystalLockedCollections.Add(realTitle);
                    }

                    _progress.Save();
                }
                else if (!IsNonCombatMode
                    && !string.IsNullOrWhiteSpace(realTitle)
                    && _progress.IsSnapshotVerified(realTitle, selected.CurStars, selected.MaxStars, modeMask))
                {
                    _progress.RecordVerifiedSnapshot(selected.BaseSlotKey, selected.SlotKey, realTitle, selected.CurStars, selected.MaxStars, modeMask);
                }
                else if (entered)
                {
                    LogMessage(LocalizationHelper.GetStringFormat(
                        "Toolbox.MiniGame.OriginiteHunter.Log.FoundIncompleteCollection",
                        displayTitle,
                        selected.CurStars,
                        selected.MaxStars));

                    bool allVisibleDone = await ScanAndClearOpenChapterOrEventAsync(displayTitle, cancellationToken).ConfigureAwait(false);
                    if (allVisibleDone && !IsNonCombatMode)
                    {
                        _progress.RecordVerifiedSnapshot(selected.BaseSlotKey, selected.SlotKey, realTitle, selected.CurStars, selected.MaxStars, modeMask);
                        if (selected.CurStars < selected.MaxStars)
                        {
                            LogInfo(LocalizationHelper.GetStringFormat(
                                "Toolbox.MiniGame.OriginiteHunter.Log.VisibleStagesExhausted",
                                displayTitle,
                                selected.CurStars,
                                selected.MaxStars));
                        }
                    }
                }

                if (!await ReturnToCollectionAtStepAsync(scrollStep, cancellationToken).ConfigureAwait(false))
                {
                    LogError(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.NavigateCollectionFailed"));
                    return;
                }

                continue;
            }

            var prevGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
            var nextGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            if (ComputeMeanGrayAbsDiff(prevGray, nextGray, 90, 680) < 2.2)
            {
                LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.AllCollectionsCompleted"));
                _progress.LastScrollStep = 0;
                _progress.Save();
                break;
            }

            scrollStep++;
        }
    }

    private enum HexBadgeState
    {
        Uncleared,
        BlueNormal3Star,
        SilverBothCleared,
    }

    public readonly record struct ProgressSnapshot(
        int EarnedTotal,
        int EarnedSession,
        int ClaimedNormalCount,
        int ClaimedRaidCount,
        int DetectedCount);

    public sealed record RunOptions
    {
        public int ExecutionMode { get; init; }

        public bool IncludeMainStory { get; init; } = true;

        public bool IncludeSideStory { get; init; } = true;

        public bool IncludeCurrentEvent { get; init; }

        public bool CheckNormal3Star { get; init; } = true;

        public bool CheckRaidMode { get; init; } = true;

        public int BoxMatchMode { get; init; }

        public int SanityStrategy { get; init; }

        public int FormationIndex { get; init; }

        public bool AddTrust { get; init; }

        public string OperBoxDataPath { get; init; } = string.Empty;

        public string ProgressFilePath { get; init; } = string.Empty;
    }

    private readonly record struct ProbeHit(string Task, string Text, int X, int Y, int W, int H, double Score)
    {
        public int Cx => X + (W / 2);

        public int Cy => Y + (H / 2);
    }

    private readonly record struct DetectedStagePill(string TaskName, int TapX, int TapY, HexBadgeState Badge);

    private readonly record struct CollectionCard(
        string BaseSlotKey,
        string SlotKey,
        string FallbackTitle,
        int CurStars,
        int MaxStars,
        int TapX,
        int TapY,
        bool IsFiveColCard);

    private sealed record MapStageNode(
        string Code,
        OriginitePrtsService.StageMeta Meta,
        int TapX,
        int TapY,
        HexBadgeState Badge);

    private readonly record struct StagePanelStatus(
        bool Opened,
        string StageCode,
        bool Normal3Star,
        bool RaidCleared,
        int? CurrentSanity,
        int? StageCost);

    private readonly record struct BattleRunOutcome(
        bool MissionFailed,
        bool FormationError,
        bool SanityInsufficient,
        int? BattleStars);

    private sealed class OriginiteSanityExhaustedException(string message) : Exception(message);

    private sealed class OriginiteProgressStore
    {
        private readonly Dictionary<string, HashSet<int>> _failedJobs = new(StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, string> _verifiedSnapshots = new(StringComparer.Ordinal);
        private readonly List<JObject> _history = [];

        public OriginiteProgressStore(string path)
        {
            FilePath = path;
            Load();
        }

        public string FilePath { get; }

        public HashSet<string> ClaimedNormal { get; } = new(StringComparer.OrdinalIgnoreCase);

        public HashSet<string> ClaimedRaid { get; } = new(StringComparer.OrdinalIgnoreCase);

        public HashSet<string> CompletedCollections { get; } = new(StringComparer.Ordinal);

        public HashSet<string> CrystalLockedCollections { get; } = new(StringComparer.Ordinal);

        public int OriginiteEarned { get; private set; }

        public int LastScrollStep { get; set; }

        public string LastCollection { get; set; } = string.Empty;

        public bool IsSnapshotVerified(string key, int curStars, int maxStars, string modeMask)
        {
            if (string.IsNullOrWhiteSpace(key))
            {
                return false;
            }

            string expected = $"{curStars}/{maxStars}:{modeMask}";
            return _verifiedSnapshots.TryGetValue(key, out var recorded)
                && string.Equals(recorded, expected, StringComparison.Ordinal);
        }

        public void RecordVerifiedSnapshot(string baseSlotKey, string slotKey, string? realTitle, int curStars, int maxStars, string modeMask)
        {
            string stamp = $"{curStars}/{maxStars}:{modeMask}";
            _verifiedSnapshots[baseSlotKey] = stamp;
            _verifiedSnapshots[slotKey] = stamp;
            if (!string.IsNullOrWhiteSpace(realTitle))
            {
                _verifiedSnapshots[realTitle] = stamp;
            }

            Save();
        }

        public ISet<int> GetFailedJobs(string code, bool isRaid)
        {
            string key = $"{code}:{(isRaid ? "raid" : "normal")}";
            return _failedJobs.TryGetValue(key, out var set)
                ? new HashSet<int>(set)
                : new HashSet<int>();
        }

        public void MarkFailedJob(string code, bool isRaid, int docId)
        {
            string key = $"{code}:{(isRaid ? "raid" : "normal")}";
            if (!_failedJobs.TryGetValue(key, out var set))
            {
                set = [];
                _failedJobs[key] = set;
            }

            set.Add(docId);
            Save();
        }

        public void RecordClear(string code, bool isRaid, int docId, string title, string modeDisplay)
        {
            if (isRaid)
            {
                ClaimedRaid.Add(code);
            }
            else
            {
                ClaimedNormal.Add(code);
            }

            OriginiteEarned++;
            _history.Add(new JObject {
                ["time"] = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"),
                ["stage"] = code,
                ["mode"] = modeDisplay,
                ["copilot_id"] = docId,
                ["title"] = title,
            });
            Save();
        }

        public void Save()
        {
            try
            {
                if (Path.GetDirectoryName(FilePath) is { Length: > 0 } dir)
                {
                    Directory.CreateDirectory(dir);
                }

                var failedObj = new JObject();
                foreach (var (k, v) in _failedJobs.OrderBy(p => p.Key, StringComparer.Ordinal))
                {
                    failedObj[k] = new JArray(v.OrderBy(id => id));
                }

                var snapObj = new JObject();
                foreach (var (k, v) in _verifiedSnapshots.OrderBy(p => p.Key, StringComparer.Ordinal))
                {
                    snapObj[k] = v;
                }

                var payload = new JObject {
                    ["updated_at"] = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"),
                    ["originite_earned"] = OriginiteEarned,
                    ["last_scroll_step"] = LastScrollStep,
                    ["last_collection"] = LastCollection,
                    ["claimed_normal"] = new JArray(ClaimedNormal.OrderBy(s => s, StringComparer.Ordinal)),
                    ["claimed_raid"] = new JArray(ClaimedRaid.OrderBy(s => s, StringComparer.Ordinal)),
                    ["completed_collections"] = new JArray(CompletedCollections.OrderBy(s => s, StringComparer.Ordinal)),
                    ["crystal_locked_collections"] = new JArray(CrystalLockedCollections.OrderBy(s => s, StringComparer.Ordinal)),
                    ["verified_snapshots"] = snapObj,
                    ["failed_jobs"] = failedObj,
                    ["history"] = new JArray(_history.TakeLast(200)),
                };

                File.WriteAllText(FilePath, payload.ToString(Formatting.Indented), _utf8NoBom);
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to save OriginiteHunter progress to {Path}", FilePath);
            }
        }

        private void Load()
        {
            if (!File.Exists(FilePath))
            {
                return;
            }

            try
            {
                var data = JObject.Parse(File.ReadAllText(FilePath, Encoding.UTF8));
                OriginiteEarned = data["originite_earned"]?.Value<int>() ?? 0;
                LastScrollStep = Math.Max(0, data["last_scroll_step"]?.Value<int>() ?? 0);
                LastCollection = data["last_collection"]?.ToString() ?? string.Empty;

                if (data["claimed_normal"] is JArray normArr)
                {
                    foreach (var s in normArr.Values<string>().Where(v => !string.IsNullOrWhiteSpace(v)))
                    {
                        ClaimedNormal.Add(s!);
                    }
                }

                if (data["claimed_raid"] is JArray raidArr)
                {
                    foreach (var s in raidArr.Values<string>().Where(v => !string.IsNullOrWhiteSpace(v)))
                    {
                        ClaimedRaid.Add(s!);
                    }
                }

                if (data["completed_collections"] is JArray compArr)
                {
                    foreach (var s in compArr.Values<string>().Where(v => !string.IsNullOrWhiteSpace(v)))
                    {
                        CompletedCollections.Add(s!);
                    }
                }

                if (data["crystal_locked_collections"] is JArray cryArr)
                {
                    foreach (var s in cryArr.Values<string>().Where(v => !string.IsNullOrWhiteSpace(v)))
                    {
                        CrystalLockedCollections.Add(s!);
                    }
                }

                if (data["verified_snapshots"] is JObject snapObj)
                {
                    foreach (var prop in snapObj.Properties())
                    {
                        string val = prop.Value.ToString();
                        if (!string.IsNullOrWhiteSpace(val))
                        {
                            _verifiedSnapshots[prop.Name] = val;
                        }
                    }
                }

                if (data["failed_jobs"] is JObject failedObj)
                {
                    foreach (var prop in failedObj.Properties())
                    {
                        if (prop.Value is JArray idArr)
                        {
                            _failedJobs[prop.Name] = [.. idArr.Values<int>()];
                        }
                    }
                }

                if (data["history"] is JArray histArr)
                {
                    foreach (var item in histArr.OfType<JObject>())
                    {
                        _history.Add(item);
                    }
                }
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to read OriginiteHunter progress at {Path}", FilePath);
            }
        }
    }
}
