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
/// 基于内置离线关卡目录的至纯源石与关卡进度巡检报告服务。
/// </summary>
public sealed class OriginiteHunterService
{
    private const string TaskPrefix = "MiniGame@OriginiteHunter@";
    private const string NoOpTaskName = TaskPrefix + "NoOp";
    private const int ScreenW = AsstProxy.ScreencapWidth;
    private const int ScreenH = AsstProxy.ScreencapHeight;

    private static readonly ILogger _logger = Log.ForContext<OriginiteHunterService>();
    private static readonly UTF8Encoding _utf8NoBom = new(false);
    private static readonly Regex _progressFractionRegex = new(@"(\d{1,3})\s*/\s*(\d{1,3})", RegexOptions.Compiled);
    private static readonly Regex _slashlessFractionRegex = new(@"^(\d{1,2})[71](\d{2})$", RegexOptions.Compiled);
    private static readonly Regex _epGroupRegex = new(@"^(?:S|H)?(\d{1,2})-", RegexOptions.Compiled);
    private static readonly Regex _nonAlnumRegex = new(@"[^A-Z0-9]", RegexOptions.Compiled);
    private static readonly Regex _ocrPrefixStripRegex = new(@"^(?:OPERATION|DPERATION|PERATION|ERATION|TUTORIAL|UTORIAL|TORIAL)", RegexOptions.Compiled);
    private static readonly Regex _ocrZeroAfterDashRegex = new(@"-O(\d)", RegexOptions.Compiled);
    private static readonly Regex _ocrLeadingZeroAlphaRegex = new(@"^0([A-Z]-)", RegexOptions.Compiled);
    private static readonly Regex _ocrLeadingZeroDigitRegex = new(@"^[0O]+([1-9]\d?-)", RegexOptions.Compiled);
    private static readonly Regex _ocrHellPrefixFixRegex = new(@"^(?:II|N|M)(\d{1,2}-\d+)$", RegexOptions.Compiled);
    private static readonly Regex _ocrTutorialPrefixFixRegex = new(@"^(?:7R|1R|IR)-(\d+)$", RegexOptions.Compiled);
    private static readonly Regex _ocrTrailingDropDigitRegex = new(@"^([A-Z0-9]+-(?:EX-)?\d)\d$", RegexOptions.Compiled);
    private static readonly Regex _hellStageCodeRegex = new(@"^H\d{1,2}-\d+$", RegexOptions.Compiled | RegexOptions.IgnoreCase);
    private static readonly Regex _ocrTrailingOneRegex = new(@"-[IL\]]$", RegexOptions.Compiled);

    private static readonly int[] _fracColXs = [95, 295, 360, 510, 610, 720, 840, 930];
    private static readonly int[] _safeSwipeYs = [100, 205, 515, 355];
    private static readonly (int X, int Y)[] _panelDismissPoints = [(260, 155), (340, 525), (200, 355)];

    private static readonly string[] _navigationCandidates =
    [
        "PopupConfirmBtn",
        "OcrColTabs",
        "OcrThemeCollectionBtn",
        "OcrTerminalHome",
        "OcrMainTerminalBtn",
        "OcrMainHome",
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
        "回想",
        "剧情",
        "档案",
        "陈列",
        "情报",
        "画廊",
        "探索度",
        "工坊",
        "后院",
    ];

    private static readonly int[] _subTabStripXs = [630, 688, 746, 804, 862, 920, 978, 1036, 1094, 1152];
    private static readonly int[] _siracusanoDrawerBtnYs = [285, 375, 465, 555];
    private static readonly int[] _stultiferaZoneMenuYs = [200, 257, 317, 443, 560];
    private static readonly (int X, int Y)[] _threeSubmapFallbackSlots = [(1072, 645), (1124, 642), (1195, 645)];
    private static readonly (int X, int Y)[] _twoSubmapFallbackSlots = [(1172, 648), (1095, 648)];

    private readonly SemaphoreSlim _runGate = new(1, 1);
    private readonly List<UnclaimedStageItem> _sessionReportItems = [];
    private readonly List<CollectionProgressRecord> _collectionRecords = [];

    private RunOptions _options = new();
    private Action<ProgressSnapshot> _onProgress = static _ => { };
    private string _currentScanningTitle = string.Empty;
    private int _directUnclaimedOp;
    private int _lockedFrontierOp;

    private static OriginiteStageCatalog Catalog => Instances.OriginiteStageCatalog;

    public async Task RunAsync(
        RunOptions options,
        Action<ProgressSnapshot> onProgress,
        CancellationToken cancellationToken)
    {
        await _runGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        bool scanCompleted = false;
        try
        {
            _options = options;
            _onProgress = onProgress;
            _sessionReportItems.Clear();
            _collectionRecords.Clear();
            _currentScanningTitle = "-";
            _directUnclaimedOp = 0;
            _lockedFrontierOp = 0;

            LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.InitCatalog"));
            Catalog.Initialize(
                includeMainStory: options.IncludeMainStory,
                includeSideStory: options.IncludeSideStory);

            string exclDesc = Catalog.ExcludedEvents.Count > 0
                ? string.Join(", ", Catalog.ExcludedEvents.OrderBy(s => s, StringComparer.Ordinal))
                : LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.None");

            LogText(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.InitCatalogDone",
                Catalog.ActiveCollectionCount,
                Catalog.ActiveStageCount,
                Catalog.TotalActiveOriginite,
                exclDesc));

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
                scanCompleted = await RunAllCollectionsAsync(cancellationToken).ConfigureAwait(false);
            }
            finally
            {
                if (Instances.AsstProxy.AsstRunning())
                {
                    Instances.AsstProxy.AsstStop();
                    var stopSw = Stopwatch.StartNew();
                    while (Instances.AsstProxy.AsstRunning() && stopSw.ElapsedMilliseconds < 5000)
                    {
                        await Task.Delay(25, CancellationToken.None).ConfigureAwait(false);
                    }
                }

                Instances.AsstProxy.SuppressTaskChainLifecycle = false;
                if (scanCompleted || _collectionRecords.Count > 0 || _sessionReportItems.Count > 0)
                {
                    PersistSummaryAndMarkdownReport(scanCompleted);
                }

                EmitProgress();
            }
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
        if (code.StartsWith("TR-", StringComparison.OrdinalIgnoreCase))
        {
            return string.Empty;
        }

        var m = _epGroupRegex.Match(code);
        if (m.Success && int.TryParse(m.Groups[1].Value, out int ep))
        {
            return $"EP_{ep}";
        }

        if (code.StartsWith("R8-", StringComparison.OrdinalIgnoreCase)
            || code.StartsWith("M8-", StringComparison.OrdinalIgnoreCase)
            || code.StartsWith("JT8-", StringComparison.OrdinalIgnoreCase)
            || code.StartsWith("END8-", StringComparison.OrdinalIgnoreCase)
            || code.StartsWith("EG-", StringComparison.OrdinalIgnoreCase))
        {
            return "EP_8";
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

    private static int PickSafeSwipeYFromPills(IReadOnlyList<DetectedStagePill> pills)
    {
        if (pills.Count == 0)
        {
            return 205;
        }

        int bestY = 205;
        int bestDist = -1;
        foreach (int cy in _safeSwipeYs)
        {
            int minDist = pills.Min(p => Math.Abs(cy - p.TapY));
            if (minDist > bestDist)
            {
                bestDist = minDist;
                bestY = cy;
            }
        }

        return bestY;
    }

    private static string GetNormalModeDisplay(OriginiteStageCatalog.StageMeta meta)
    {
        if (meta.IsStory)
        {
            return LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Story");
        }

        if (meta.IsTutorial)
        {
            return LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Tutorial");
        }

        return LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Normal3Star");
    }

    private static string GetExtraModeDisplay(OriginiteStageCatalog.StageMeta meta)
    {
        if (meta.IsEp10To14)
        {
            return LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Tough");
        }

        if (meta.IsEp15Plus)
        {
            return LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Adverse");
        }

        return LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Mode.Raid");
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
            CurrentCollection: _currentScanningTitle,
            UnclaimedTotal: _directUnclaimedOp + _lockedFrontierOp,
            DirectUnclaimed: _directUnclaimedOp,
            LockedUnclaimed: _lockedFrontierOp));
    }

    private void RecordUnclaimedStage(
        CollectionScanContext ctx,
        OriginiteStageCatalog.StageMeta meta,
        bool isRaidMode,
        bool isLocked)
    {
        int opCount = isRaidMode ? Math.Max(1, meta.ExtraOp) : Math.Max(1, meta.NormalOp);
        string baseMode = isRaidMode ? GetExtraModeDisplay(meta) : GetNormalModeDisplay(meta);
        string modeKey = isRaidMode ? (meta.IsEp10To14 ? "tough" : meta.IsEp15Plus ? "adverse" : "raid") : meta.Kind;
        string unlockMethod = isLocked ? meta.GetUnlockMethod(isRaidMode) : string.Empty;
        var item = new UnclaimedStageItem(
            CollectionTitle: ctx.DisplayTitle,
            Code: meta.Code,
            StageName: meta.Name,
            ModeKey: modeKey,
            ModeDisplay: baseMode,
            UnlockMethod: unlockMethod,
            OriginiteCount: opCount,
            IsRaidMode: isRaidMode,
            IsLocked: isLocked);

        if (!ctx.TryAddItem(item))
        {
            return;
        }

        _sessionReportItems.Add(item);
        if (isLocked)
        {
            _lockedFrontierOp += opCount;
        }
        else
        {
            _directUnclaimedOp += opCount;
        }

        string namePart = string.IsNullOrWhiteSpace(meta.Name) ? string.Empty : $" {meta.Name}";
        string lockedPart = !isLocked
            ? string.Empty
            : string.IsNullOrWhiteSpace(unlockMethod)
                ? LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.LockedSuffix")
                : LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.LockedWithMethodSuffix", unlockMethod);
        LogMessage(LocalizationHelper.GetStringFormat(
            "Toolbox.MiniGame.OriginiteHunter.Log.FoundUnclaimedItem",
            meta.Code,
            namePart,
            baseMode + lockedPart));

        EmitProgress();
    }

    private void PersistSummaryAndMarkdownReport(bool scanCompleted)
    {
        int unlockedUnclaimedOp = _directUnclaimedOp + _lockedFrontierOp;
        int totalCatalogOp = Catalog.TotalActiveOriginite;
        int totalCatalogCols = Catalog.ActiveCollectionCount;
        int incompleteCols = _collectionRecords.Count;
        int fullStarCols = scanCompleted ? Math.Max(0, totalCatalogCols - incompleteCols) : 0;
        int estimatedClaimedOp = scanCompleted
            ? Math.Max(0, totalCatalogOp - unlockedUnclaimedOp)
            : 0;
        string lockedSuffix = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.LockedSuffix");

        if (unlockedUnclaimedOp == 0)
        {
            LogSuccess(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.ReportEmpty"));
        }
        else
        {
            LogSuccess(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.ReportHeader",
                unlockedUnclaimedOp,
                _directUnclaimedOp,
                _lockedFrontierOp));

            foreach (var grp in _sessionReportItems.GroupBy(i => i.CollectionTitle, StringComparer.Ordinal))
            {
                int colOp = grp.Sum(i => i.OriginiteCount);
                string itemsText = string.Join(
                    ", ",
                    grp.Select(i => $"{i.Code} ({i.ModeDisplay}{(i.IsLocked ? lockedSuffix : string.Empty)})"));
                LogMessage(LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Log.ReportCollectionLine",
                    grp.Key,
                    colOp,
                    itemsText));
            }
        }

        string mdContent = BuildMarkdownReport(
            scanCompleted: scanCompleted,
            totalCatalogCols: totalCatalogCols,
            fullStarCols: fullStarCols,
            totalCatalogOp: totalCatalogOp,
            estimatedClaimedOp: estimatedClaimedOp,
            unlockedUnclaimedOp: unlockedUnclaimedOp);

        if (!string.IsNullOrWhiteSpace(_options.ReportFilePath))
        {
            try
            {
                if (Path.GetDirectoryName(_options.ReportFilePath) is { Length: > 0 } reportDir)
                {
                    Directory.CreateDirectory(reportDir);
                }

                File.WriteAllText(_options.ReportFilePath, mdContent, _utf8NoBom);
                LogInfo(LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Log.ReportSaved",
                    _options.ReportFilePath));
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to write OriginiteHunter markdown report to {Path}", _options.ReportFilePath);
            }
        }

        if (!string.IsNullOrWhiteSpace(_options.SummaryFilePath))
        {
            try
            {
                if (Path.GetDirectoryName(_options.SummaryFilePath) is { Length: > 0 } dataDir)
                {
                    Directory.CreateDirectory(dataDir);
                }

                var summaryPayload = new JObject {
                    ["updated_at"] = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"),
                    ["scan_completed"] = scanCompleted,
                    ["total_catalog_originite"] = totalCatalogOp,
                    ["estimated_claimed_originite"] = estimatedClaimedOp,
                    ["unlocked_unclaimed_originite"] = unlockedUnclaimedOp,
                    ["direct_unclaimed_originite"] = _directUnclaimedOp,
                    ["locked_unclaimed_originite"] = _lockedFrontierOp,
                    ["total_collections"] = totalCatalogCols,
                    ["full_star_collections"] = fullStarCols,
                };

                File.WriteAllText(_options.SummaryFilePath, summaryPayload.ToString(Formatting.Indented), _utf8NoBom);
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to save OriginiteHunter summary to {Path}", _options.SummaryFilePath);
            }
        }
    }

    private string BuildMarkdownReport(
        bool scanCompleted,
        int totalCatalogCols,
        int fullStarCols,
        int totalCatalogOp,
        int estimatedClaimedOp,
        int unlockedUnclaimedOp)
    {
        var sb = new StringBuilder(4096);
        string scopeDesc = (_options.IncludeMainStory, _options.IncludeSideStory) switch {
            (true, true) => "主线章节 + 常驻插曲 / 别传（不含当期限时活动）",
            (true, false) => "仅主线章节（不含当期限时活动）",
            (false, true) => "仅常驻插曲 / 别传（不含当期限时活动）",
            _ => "-",
        };

        sb.AppendLine("# 明日方舟至纯源石与关卡进度巡检报告");
        sb.AppendLine();
        sb.AppendLine($"- **生成时间**：{DateTime.Now:yyyy-MM-dd HH:mm:ss}");
        sb.AppendLine($"- **巡检范围**：{scopeDesc}");
        if (!scanCompleted)
        {
            sb.AppendLine("- **扫描状态**：部分扫描（巡检中途停止，以下为已扫描章节的统计结果）");
        }

        sb.AppendLine();
        sb.AppendLine("## 一、源石与进度总体概览");
        sb.AppendLine();
        sb.AppendLine("| 统计项 | 数值 | 说明 |");
        sb.AppendLine("| --- | --- | --- |");
        sb.AppendLine($"| 巡检范围内总源石 | **{totalCatalogOp} 颗** | 所选主线与常驻插曲/别传全部首通源石总和 |");
        if (scanCompleted)
        {
            double pct = totalCatalogOp > 0 ? (100.0 * estimatedClaimedOp) / totalCatalogOp : 100.0;
            sb.AppendLine($"| 已满星章节 / 常驻活动 | **{fullStarCols} / {totalCatalogCols}** | ｢乐章收录｣ 已达成满星的章节与活动 |");
            sb.AppendLine($"| 估算已获取源石 | **{estimatedClaimedOp} 颗 ({pct:F1}%)** | 范围内已拿到的至纯源石 |");
        }

        sb.AppendLine($"| 剩余源石未获取 | **{unlockedUnclaimedOp} 颗** | 当前可直接挑战 **{_directUnclaimedOp} 颗**，前置未解锁 **{_lockedFrontierOp} 颗** |");

        int normal3Op = _sessionReportItems.Where(i => i.ModeKey is "combat" or "hell").Sum(i => i.OriginiteCount);
        int storyOp = _sessionReportItems.Where(i => i.ModeKey == "story").Sum(i => i.OriginiteCount);
        int tutorialOp = _sessionReportItems.Where(i => i.ModeKey == "tutorial").Sum(i => i.OriginiteCount);
        int raidOp = _sessionReportItems.Where(i => i.ModeKey == "raid").Sum(i => i.OriginiteCount);
        int toughOp = _sessionReportItems.Where(i => i.ModeKey == "tough").Sum(i => i.OriginiteCount);
        int adverseOp = _sessionReportItems.Where(i => i.ModeKey == "adverse").Sum(i => i.OriginiteCount);
        sb.AppendLine($"| 未获取源石类型分布 | **{unlockedUnclaimedOp} 颗** | 普通三星 {normal3Op} ｜ 剧情关 {storyOp} ｜ 教学关 {tutorialOp} ｜ 突袭 {raidOp} ｜ 磨难险地 {toughOp} ｜ 险地作战 {adverseOp} |");

        sb.AppendLine();
        sb.AppendLine("## 二、未满星章节与常驻活动进度总表");
        sb.AppendLine();
        if (_collectionRecords.Count == 0)
        {
            sb.AppendLine("所选范围内全部章节与常驻活动均已满星拿满至纯源石。");
        }
        else
        {
            sb.AppendLine("| 分类 | 章节 / 活动 | 星级进度 | 章节源石进度 | 剩余源石未获取 |");
            sb.AppendLine("| --- | --- | --- | --- | --- |");
            foreach (var rec in _collectionRecords)
            {
                string catLabel = rec.IsMainCategory ? "主线章节" : "插曲/别传";
                double starPct = 100.0 * rec.CurStars / rec.MaxStars;
                string starText = rec.MaxStars > 1
                    ? $"{rec.CurStars}/{rec.MaxStars} ({starPct:F1}%)"
                    : "-";
                int colUnclaimed = rec.Items.Sum(i => i.OriginiteCount);
                string opProgress = rec.Meta is not null
                    ? $"{Math.Max(0, rec.Meta.TotalOriginite - colUnclaimed)}/{rec.Meta.TotalOriginite}"
                    : "-";
                sb.AppendLine($"| {catLabel} | {rec.DisplayTitle} | {starText} | {opProgress} | **{colUnclaimed} 颗** |");
            }
        }

        sb.AppendLine();
        sb.AppendLine("## 三、未获取源石关卡明细");
        sb.AppendLine();
        var activeRecordsWithOp = _collectionRecords.Where(r => r.Items.Count > 0).ToList();
        if (activeRecordsWithOp.Count == 0)
        {
            sb.AppendLine("所选范围内章节与常驻活动中无未获取的至纯源石。");
        }
        else
        {
            foreach (var rec in activeRecordsWithOp)
            {
                int colOp = rec.Items.Sum(i => i.OriginiteCount);
                string starNote = rec.MaxStars > 1 ? $"星级进度 {rec.CurStars}/{rec.MaxStars}，" : string.Empty;
                sb.AppendLine($"### {rec.DisplayTitle}（{starNote}剩余源石未获取 {colOp} 颗）");
                sb.AppendLine();
                sb.AppendLine("| 关卡代号 | 关卡名称 | 获取方式 | 源石 | 状态与解锁方法 |");
                sb.AppendLine("| --- | --- | --- | --- | --- |");
                foreach (var item in rec.Items)
                {
                    string stageName = string.IsNullOrWhiteSpace(item.StageName) ? "-" : item.StageName.Replace("|", "\\|", StringComparison.Ordinal);
                    string unlockCell = !item.IsLocked
                        ? "可直接挑战"
                        : string.IsNullOrWhiteSpace(item.UnlockMethod)
                            ? "前置未解锁"
                            : $"前置未解锁：{item.UnlockMethod.Replace("|", "\\|", StringComparison.Ordinal)}";
                    sb.AppendLine($"| `{item.Code}` | {stageName} | {item.ModeDisplay} | +{item.OriginiteCount} | {unlockCell} |");
                }

                sb.AppendLine();
            }
        }

        return sb.ToString();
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
                    string text = res["text"]?.ToString() ?? res["template"]?.ToString() ?? string.Empty;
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

    private static byte[] BgrToGray(byte[] bgr)
    {
        var gray = new byte[ScreenW * ScreenH];
        for (int i = 0, p = 0; i < gray.Length; i++, p += 3)
        {
            gray[i] = (byte)(((bgr[p] * 29) + (bgr[p + 1] * 150) + (bgr[p + 2] * 77)) >> 8);
        }

        return gray;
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
            return BgrToGray(bgr);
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

    private async Task<bool> EnsureCollectionViewModeAsync(CancellationToken cancellationToken)
    {
        bool changed = false;
        var doneHit = await RunProbeOnceAsync(["Col_DoneTabActive"], cancellationToken).ConfigureAwait(false);
        if (doneHit is null)
        {
            changed = true;
            await TapAsync(958, 42, 550, cancellationToken).ConfigureAwait(false);
        }

        var yuezhangHit = await RunProbeOnceAsync(["Col_YuezhangActive"], cancellationToken).ConfigureAwait(false);
        if (yuezhangHit is null)
        {
            changed = true;
            await TapAsync(1215, 42, 850, cancellationToken).ConfigureAwait(false);
        }

        return changed;
    }

    private async Task ClickReturnAsync(int delayAfterMs, CancellationToken cancellationToken)
    {
        var retHit = await RunProbeOnceAsync(["NavReturnBtn", "FromStageSNFlag"], cancellationToken).ConfigureAwait(false);
        if (retHit is { Task: "FromStageSNFlag" })
        {
            await TapAsync(75, 38, 650, cancellationToken).ConfigureAwait(false);
            retHit = await RunProbeOnceAsync(["NavReturnBtn"], cancellationToken).ConfigureAwait(false);
        }

        if (retHit is { Task: "NavReturnBtn" } btn)
        {
            await TapAsync(btn.Cx, btn.Cy, delayAfterMs, cancellationToken).ConfigureAwait(false);
            return;
        }

        await TapAsync(55, 42, delayAfterMs, cancellationToken).ConfigureAwait(false);
    }

    private async Task ClickTerminalThemeAsync(int delayAfterMs, CancellationToken cancellationToken)
    {
        var themeHit = await RunProbeOnceAsync(["TerminalThemeBtn"], cancellationToken).ConfigureAwait(false);
        if (themeHit is { } th)
        {
            await TapAsync(th.Cx, th.Cy, delayAfterMs, cancellationToken).ConfigureAwait(false);
            return;
        }

        await TapAsync(275, 665, delayAfterMs, cancellationToken).ConfigureAwait(false);
    }

    private static List<(int Cx, int Cy, bool IsFiveColCard)> DetectCyanPrismPositions(byte[] bgr)
    {
        if (bgr.Length < ScreenW * ScreenH * 3)
        {
            return [];
        }

        const int YMin = 88, YMax = 675;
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

        List<(int X, int Y, int Score, int Kind)> raw = [];
        for (int y = 85; y < 575; y += 2)
        {
            for (int x = 28; x < 1185; x += 4)
            {
                if (TryFindBlackHeaderRow(x, y, out int blackY) && blackY + 32 < ScreenH)
                {
                    int whiteCnt = 0, darkCnt = 0, warmBossBgCnt = 0, neutralTutorialBgCnt = 0, pureCrimsonCnt = 0, brightWhiteTextCnt = 0, botCnt = 0;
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
                            else if (lum is >= 32 and <= 78 && sat <= 30)
                            {
                                neutralTutorialBgCnt++;
                            }

                            if (lum >= 200 && sat <= 45)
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

                    bool isWarmBossPill = pureCrimsonCnt <= 2 && ((double)warmBossBgCnt / botCnt) >= 0.40;
                    bool isDarkTutorialPill = pureCrimsonCnt <= 1 && ((double)neutralTutorialBgCnt / botCnt) >= 0.45;
                    if ((isWarmBossPill || isDarkTutorialPill)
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

                        int minOpLetters = isWarmBossPill ? 3 : 2;
                        if (opLetters >= minOpLetters)
                        {
                            int bgScore = isWarmBossPill ? warmBossBgCnt : neutralTutorialBgCnt;
                            raw.Add((x, blackY, 110 + bgScore + (brightWhiteTextCnt * 3), 1));
                            continue;
                        }
                    }
                }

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
                            continue;
                        }
                    }
                }

                // 15~17 章灰底胶片剧情铭牌（如 EG-7..EG-11、15-1..17-21，顶底细银框 + 中性灰底白字 + 左侧胶片圆或青色六边形）
                if (x >= 52 && y < 540)
                {
                    int topBorder = 0, botBorder = 0;
                    for (int dx = 8; dx < 74; dx += 6)
                    {
                        int tl = Math.Max(LumAt(x + dx, y), LumAt(x + dx, y + 1));
                        int bl = Math.Max(LumAt(x + dx, y + 34), LumAt(x + dx, y + 35));
                        if (tl is >= 120 and <= 232 && SatAt(x + dx, y) <= 28)
                        {
                            topBorder++;
                        }

                        if (bl is >= 115 and <= 232 && SatAt(x + dx, y + 34) <= 28)
                        {
                            botBorder++;
                        }
                    }

                    if (topBorder >= 8 && botBorder >= 8)
                    {
                        int greyMid = 0, whiteGlyph = 0, pureWhite = 0, midCnt = 0;
                        for (int dy = 6; dy <= 29; dy += 2)
                        {
                            for (int dx = 8; dx < 76; dx += 4)
                            {
                                int lum = LumAt(x + dx, y + dy);
                                int sat = SatAt(x + dx, y + dy);
                                if (lum is >= 48 and <= 145 && sat <= 26)
                                {
                                    greyMid++;
                                }
                                else if (lum >= 212 && sat <= 36)
                                {
                                    whiteGlyph++;
                                    if (lum >= 242)
                                    {
                                        pureWhite++;
                                    }
                                }

                                midCnt++;
                            }
                        }

                        if (((double)greyMid / midCnt) >= 0.52
                            && whiteGlyph is >= 5 and <= 68
                            && pureWhite <= (midCnt / 5))
                        {
                            int leftCyan = 0, leftReelWhite = 0;
                            for (int hy = Math.Max(2, y + 2); hy <= Math.Min(ScreenH - 2, y + 34); hy += 2)
                            {
                                for (int hx = Math.Max(2, x - 44); hx <= x - 2; hx += 2)
                                {
                                    int p = ((hy * ScreenW) + hx) * 3;
                                    BgrToOpenCvHsv(bgr[p], bgr[p + 1], bgr[p + 2], out int h, out int s, out int v);
                                    if (h is >= 88 and <= 115 && s >= 135 && v >= 155)
                                    {
                                        leftCyan++;
                                    }
                                    else if (s <= 26 && v >= 210)
                                    {
                                        leftReelWhite++;
                                    }
                                }
                            }

                            if (leftCyan >= 28 || leftReelWhite >= 32)
                            {
                                raw.Add((x, y, 102 + greyMid + (whiteGlyph * 2), 4));
                            }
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
            int minLeftLimit = Math.Max(12, px - 28);
            int bodyTopY = kind == 4 ? py + 2 : py + 10;

            if (kind is 0 or 1)
            {
                while (leftX > minLeftLimit)
                {
                    int minTopLum = Math.Min(LumAt(leftX - 1, py), LumAt(leftX - 1, py + 1));
                    if (minTopLum > 48)
                    {
                        break;
                    }

                    if (kind == 0)
                    {
                        int maxBodyLum = 0;
                        for (int by = py + 13; by <= py + 29; by += 3)
                        {
                            int bl = LumAt(leftX - 1, by);
                            if (bl > maxBodyLum)
                            {
                                maxBodyLum = bl;
                            }
                        }

                        // 防止暗色地图背景（如生于黑夜）下顺着黑色背景一直向左越出白色铭牌边界
                        if (maxBodyLum < 175)
                        {
                            break;
                        }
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
                while (leftX > minLeftLimit)
                {
                    int maxTopLum = Math.Max(LumAt(leftX - 1, py), LumAt(leftX - 1, py + 1));
                    if (maxTopLum < 220 || SatAt(leftX - 1, py) > 22)
                    {
                        break;
                    }

                    leftX--;
                }
            }
            else if (kind == 4)
            {
                while (leftX > minLeftLimit)
                {
                    int midLum = LumAt(leftX - 1, py + 17);
                    int midSat = SatAt(leftX - 1, py + 17);
                    if (midLum is < 45 or > 155 || midSat > 32)
                    {
                        break;
                    }

                    leftX--;
                }
            }
            else
            {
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
                if (glyphRightX is < 72 or > 1266)
                {
                    continue;
                }

                leftX = Math.Max(12, glyphRightX - 78);
                bodyTopY = Math.Max(94, glyphTopY - 6);

                string hellPillTask = SelectPillTaskName(leftX, bodyTopY);
                int hellTapX = Math.Clamp(glyphRightX - 28, 20, ScreenW - 20);
                int hellTapY = Math.Clamp(glyphTopY + 10, 95, ScreenH - 90);
                int hellBadgeCx = Math.Clamp(glyphRightX - 82, 16, ScreenW - 16);
                int hellBadgeCy = Math.Clamp(glyphTopY + 8, 86, ScreenH - 40);
                pills.Add(new DetectedStagePill(hellPillTask, leftX, bodyTopY, hellTapX, hellTapY, hellBadgeCx, hellBadgeCy));
                continue;
            }

            // 过滤紧贴屏幕左右边界被截断半截代号的铭牌（每次滑动重叠约 700px，所有铭牌均会在屏幕中部完整出现）
            if (leftX is < 24 or > 1190)
            {
                continue;
            }

            string pillTask = SelectPillTaskName(leftX, bodyTopY);
            int tapX = Math.Clamp(leftX + 34, 20, ScreenW - 20);
            int tapY = Math.Clamp(bodyTopY + 14, 95, ScreenH - 90);
            int badgeCx = Math.Clamp(leftX - 10, 16, ScreenW - 16);
            int badgeCy = Math.Clamp(py + 20, 86, ScreenH - 40);
            pills.Add(new DetectedStagePill(pillTask, leftX, bodyTopY, tapX, tapY, badgeCx, badgeCy));
        }

        return pills;
    }

    private static string SelectPillTaskName(int leftX, int whiteTopY)
    {
        // Pill ROI 宽 120px，(leftX - 2) / 12 令左起点落在 [leftX - 13, leftX - 2]，完整保留宽字符前缀（如 BB/WB/HE），左缘若偶有六边形噪点由右移一列兜底
        int bestC = Math.Clamp((leftX - 2) / 12, 0, 96);
        int bestR = Math.Clamp((int)Math.Round(((whiteTopY + 1) - 94.0) / 10.0), 0, 49);
        return $"Pill_R{bestR}_C{bestC}";
    }

    private static (string FullTask, string ThreeStarTask) SelectBadgeTaskNames(int badgeCx, int badgeCy)
    {
        int bestC = Math.Clamp((int)Math.Round((badgeCx - 48) / 24.0), 0, 49);
        int bestR = Math.Clamp((int)Math.Round((badgeCy - 36 - 68) / 18.0), 0, 29);
        return ($"BadgeFull_R{bestR}_C{bestC}", $"Badge3Star_R{bestR}_C{bestC}");
    }

    private static string SelectSnBadgeTaskName(int badgeCx, int badgeCy)
    {
        int bestC = Math.Clamp((int)Math.Round((badgeCx - 48) / 48.0), 0, 24);
        int bestR = Math.Clamp((int)Math.Round((badgeCy - 36 - 68) / 32.0), 0, 16);
        return $"SnBadge_R{bestR}_C{bestC}";
    }

    private static int ParseMatchedPanelStars(string? taskName) =>
        taskName switch {
            "Panel_Stars3" or "Panel_WhiteStars3" => 3,
            "Panel_Stars2" or "Panel_WhiteStars2" => 2,
            "Panel_Stars1" or "Panel_WhiteStar1" => 1,
            _ => 0,
        };

    private async Task<HexBadgeState> DetectMapBadgeByTemplateAsync(int badgeCx, int badgeCy, CancellationToken cancellationToken)
    {
        var (fullTask, threeStarTask) = SelectBadgeTaskNames(badgeCx, badgeCy);
        var hit = await RunProbeOnceAsync([fullTask, threeStarTask], cancellationToken).ConfigureAwait(false);
        if (hit is { Task.Length: > 0 } h)
        {
            if (h.Task.StartsWith("BadgeFull_", StringComparison.Ordinal))
            {
                return HexBadgeState.SilverBothCleared;
            }

            if (h.Task.StartsWith("Badge3Star_", StringComparison.Ordinal))
            {
                return HexBadgeState.BlueNormal3Star;
            }
        }

        return HexBadgeState.Uncleared;
    }

    private async Task<HexBadgeState> DetectStultiferaBadgeByTemplateAsync(int badgeCx, int badgeCy, CancellationToken cancellationToken)
    {
        string snTask = SelectSnBadgeTaskName(badgeCx, badgeCy);
        var hit = await RunProbeOnceAsync([snTask], cancellationToken).ConfigureAwait(false);
        return hit is not null ? HexBadgeState.BlueNormal3Star : HexBadgeState.Uncleared;
    }

    private async Task<bool> NavigateToCollectionAsync(bool scrollToTop, CancellationToken cancellationToken)
    {
        for (int attempt = 0; attempt < 10; attempt++)
        {
            var hit = await RunProbeOnceAsync(_navigationCandidates, cancellationToken).ConfigureAwait(false);
            if (hit is { } matched)
            {
                if (matched.Task == "PopupConfirmBtn")
                {
                    await TapAsync(matched.Cx, matched.Cy, 1200, cancellationToken).ConfigureAwait(false);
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
                    await ClickTerminalThemeAsync(1150, cancellationToken).ConfigureAwait(false);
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
            }

            if (attempt < 3)
            {
                await ClickReturnAsync(850, cancellationToken).ConfigureAwait(false);
            }
            else
            {
                await TapAsync(235, 42, 750, cancellationToken).ConfigureAwait(false);
                var confirmHit = await RunProbeOnceAsync(["PopupConfirmBtn"], cancellationToken).ConfigureAwait(false);
                if (confirmHit is { } c1)
                {
                    await TapAsync(c1.Cx, c1.Cy, 1300, cancellationToken).ConfigureAwait(false);
                }
            }
        }

        return false;
    }

    private async Task<bool> ReturnToCollectionAtStepAsync(int targetScrollStep, CancellationToken cancellationToken)
    {
        for (int back = 0; back < 4; back++)
        {
            await ClickReturnAsync(1150, cancellationToken).ConfigureAwait(false);
            var hit = await RunProbeOnceAsync(["OcrColTabs", "OcrThemeCollectionBtn", "OcrTerminalHome", "PopupConfirmBtn"], cancellationToken).ConfigureAwait(false);
            if (hit is null)
            {
                await Task.Delay(550, cancellationToken).ConfigureAwait(false);
                hit = await RunProbeOnceAsync(["OcrColTabs", "OcrThemeCollectionBtn", "OcrTerminalHome", "PopupConfirmBtn"], cancellationToken).ConfigureAwait(false);
            }

            if (hit is { Task: "PopupConfirmBtn" } popup)
            {
                await TapAsync(popup.Cx, popup.Cy, 1150, cancellationToken).ConfigureAwait(false);
                continue;
            }

            // 原地退回乐章收录时，游戏已保留当前滚动偏移与“完成进度 + 乐章”视图；仅当视图被切换时才重新滚回目标页
            if (hit is { Task: "OcrColTabs" })
            {
                bool viewChanged = await EnsureCollectionViewModeAsync(cancellationToken).ConfigureAwait(false);
                if (viewChanged)
                {
                    await ScrollCollectionToTopAsync(cancellationToken).ConfigureAwait(false);
                    for (int s = 0; s < targetScrollStep; s++)
                    {
                        await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
                    }
                }

                return true;
            }

            if (hit is { Task: "OcrTerminalHome" })
            {
                await ClickTerminalThemeAsync(1250, cancellationToken).ConfigureAwait(false);
                hit = await RunProbeOnceAsync(["OcrColTabs", "OcrThemeCollectionBtn"], cancellationToken).ConfigureAwait(false);
                if (hit is { Task: "OcrColTabs" })
                {
                    await EnsureCollectionViewModeAsync(cancellationToken).ConfigureAwait(false);
                    await ScrollCollectionToTopAsync(cancellationToken).ConfigureAwait(false);
                    for (int s = 0; s < targetScrollStep; s++)
                    {
                        await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
                    }

                    return true;
                }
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
                await ScrollCollectionToTopAsync(cancellationToken).ConfigureAwait(false);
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
        for (int i = 0; i < 28; i++)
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
        int viewGeneration,
        bool enteredSideStoryZone,
        ISet<string> visitedSessionKeys,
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

            // 主线章节固定排布在乐章收录最顶部（尚未滚过插曲区且 scrollStep <= 3）；底部“泰拉奇谈”虽同为 5 列方卡但属于别传
            bool likelyMainCard = isFiveColCard && !enteredSideStoryZone && scrollStep <= 3;
            if ((likelyMainCard && !_options.IncludeMainStory) || (!likelyMainCard && !_options.IncludeSideStory))
            {
                continue;
            }

            eligibleCategoryCount++;
            int xBucket = (cx + 25) / 60;
            int yBucket = (cy + 20) / 85;
            string baseSlotKey = $"g{viewGeneration}_r{yBucket}_c{xBucket}";
            if (visitedSessionKeys.Contains(baseSlotKey))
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

            string slotKey = $"{baseSlotKey}_{curStars}_{maxStars}";
            if (visitedSessionKeys.Contains(slotKey))
            {
                continue;
            }

            string fallbackTitle = $"#{idx} ({curStars}/{maxStars})";
            int tapX = Math.Min(1220, cx + 68);
            int tapY = Math.Min(680, cy + 72);

            return (new CollectionCard(baseSlotKey, slotKey, fallbackTitle, curStars, maxStars, tapX, tapY, likelyMainCard), eligibleCategoryCount);
        }

        return (null, eligibleCategoryCount);
    }

    private static string TrimLeadingAsciiPrefix(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
        {
            return string.Empty;
        }

        string s = raw.Trim();
        int firstCjk = -1;
        for (int ci = 0; ci < s.Length; ci++)
        {
            if (s[ci] is >= '\u4e00' and <= '\u9fff')
            {
                firstCjk = ci;
                break;
            }
        }

        if (firstCjk > 0 && s[..firstCjk].All(ch => !char.IsDigit(ch)))
        {
            return s[firstCjk..].Trim();
        }

        return s;
    }

    private static int CountCjkChars(string s) =>
        s.Count(ch => ch is >= '\u4e00' and <= '\u9fff');

    private async Task<IntroEnterResult> EnterFromIntroPageAsync(
        CollectionCard selected,
        ISet<string> visitedSessionKeys,
        CancellationToken cancellationToken)
    {
        var t1Hit = await RunProbeOnceAsync(["Intro_Title1"], cancellationToken).ConfigureAwait(false);
        var t2Hit = await RunProbeOnceAsync(["Intro_Title2"], cancellationToken).ConfigureAwait(false);
        var progHit = await RunProbeOnceAsync(["Intro_Progress"], cancellationToken).ConfigureAwait(false);

        int curStars = selected.CurStars;
        int maxStars = selected.MaxStars;
        if (progHit is { Text.Length: > 0 })
        {
            string compact = progHit.Value.Text
                .Replace(" ", string.Empty, StringComparison.Ordinal)
                .Replace("O", "0", StringComparison.OrdinalIgnoreCase)
                .Replace("I", "1", StringComparison.OrdinalIgnoreCase)
                .Replace("l", "1", StringComparison.Ordinal);
            var pm = _progressFractionRegex.Match(compact);
            if (pm.Success
                && int.TryParse(pm.Groups[1].Value, out int pCur)
                && int.TryParse(pm.Groups[2].Value, out int pMax)
                && pMax > 1
                && pCur <= pMax)
            {
                curStars = pCur;
                maxStars = pMax;
            }
        }

        string c2 = TrimLeadingAsciiPrefix(t2Hit is { Text.Length: >= 2 } ? t2Hit.Value.Text : string.Empty);
        string c1 = TrimLeadingAsciiPrefix(t1Hit is { Text.Length: >= 2 } ? t1Hit.Value.Text : string.Empty);

        // 主线详情页通常 Intro_Title1=EPxx、Intro_Title2=中文章名；插曲/别传通常 Intro_Title1=中文名、Intro_Title2=英文名，优先取含中文更多的候选去匹配关卡目录
        var orderedCandidates = new[] { c2, c1 }
            .Where(s => !string.IsNullOrWhiteSpace(s))
            .OrderByDescending(CountCjkChars)
            .ToList();

        OriginiteStageCatalog.CollectionMeta? matchedCol = null;
        string realTitle = orderedCandidates.FirstOrDefault() ?? string.Empty;
        bool? hintMain = selected.IsFiveColCard ? null : false;
        foreach (string cand in orderedCandidates)
        {
            var found = Catalog.FindCollection(cand, maxStars, hintMain);
            if (found is not null)
            {
                matchedCol = found;
                realTitle = cand;
                break;
            }
        }

        matchedCol ??= Catalog.FindCollection(realTitle, maxStars, selected.IsFiveColCard ? true : null);
        if (matchedCol is { CatalogMaxStars: > 1 }
            && matchedCol.CatalogMaxStars < maxStars
            && curStars <= matchedCol.CatalogMaxStars)
        {
            maxStars = matchedCol.CatalogMaxStars;
        }

        string checkTitle = matchedCol?.Title ?? realTitle;
        if (!string.IsNullOrWhiteSpace(checkTitle)
            && Catalog.ExcludedEvents.Any(ev => checkTitle.Contains(ev, StringComparison.OrdinalIgnoreCase)))
        {
            return new IntroEnterResult(false, false, true, realTitle, matchedCol, curStars, maxStars);
        }

        if (matchedCol is not null
            && ((matchedCol.IsMainCategory && !_options.IncludeMainStory) || (!matchedCol.IsMainCategory && !_options.IncludeSideStory)))
        {
            return new IntroEnterResult(false, true, false, realTitle, matchedCol, curStars, maxStars);
        }

        if (maxStars > 1 && curStars >= maxStars)
        {
            return new IntroEnterResult(false, true, false, realTitle, matchedCol, curStars, maxStars);
        }

        bool alreadyVisited = (matchedCol is not null && visitedSessionKeys.Contains($"col:{matchedCol.Id}"))
            || (matchedCol is null && !string.IsNullOrWhiteSpace(realTitle) && visitedSessionKeys.Contains(realTitle));
        if (alreadyVisited)
        {
            return new IntroEnterResult(false, true, false, realTitle, matchedCol, curStars, maxStars);
        }

        var btnHit = await RunProbeOnceAsync(["Intro_Enter"], cancellationToken).ConfigureAwait(false);
        if (btnHit is not { Task: "Intro_Enter" } enterHit)
        {
            return new IntroEnterResult(false, false, false, realTitle, matchedCol, curStars, maxStars);
        }

        await TapAsync(enterHit.Cx, enterHit.Cy, 1650, cancellationToken).ConfigureAwait(false);

        // 大型常驻活动（如叙拉古人、揭幕者们、愚人号）进入地图时会有约 2 秒黑屏渐变，等待画面淡入完毕再做首屏识别
        for (int fadeWait = 0; fadeWait < 3; fadeWait++)
        {
            var gray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            if (gray is null)
            {
                break;
            }

            long lumSum = 0;
            for (int i = 96 * ScreenW; i < 640 * ScreenW; i += 16)
            {
                lumSum += gray[i];
            }

            int samples = ((640 - 96) * ScreenW) / 16;
            if ((lumSum / Math.Max(1, samples)) >= 14)
            {
                break;
            }

            await Task.Delay(700, cancellationToken).ConfigureAwait(false);
        }

        return new IntroEnterResult(true, false, false, realTitle, matchedCol, curStars, maxStars);
    }

    private async Task<bool> CloseStagePanelIfOpenAsync(CancellationToken cancellationToken)
    {
        foreach (var (tx, ty) in _panelDismissPoints)
        {
            var openHit = await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false);
            if (openHit is null)
            {
                return true;
            }

            await TapAsync(tx, ty, 420, cancellationToken).ConfigureAwait(false);
        }

        return await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false) is null;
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

        if (_ocrTutorialPrefixFixRegex.Match(t) is { Success: true } mTr)
        {
            cands.Add("TR-" + mTr.Groups[1].Value);
        }

        if (_ocrTrailingDropDigitRegex.Match(t) is { Success: true } mTrail)
        {
            cands.Add(mTrail.Groups[1].Value);
        }

        return cands.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
    }

    private static bool IsOccludedByTopLeftMapBanner(OriginiteStageCatalog.CollectionMeta? col, DetectedStagePill pill)
    {
        if (col is null || !col.IsMainCategory)
        {
            return false;
        }

        // EP12~EP14 左上角固定悬浮“隐秘战线 / 尘封密室”入口（x=18..172, y=92..295），EP15~EP17 左上角悬浮“共享终端 / 用物清单”（x=18..165, y=95..215）
        if (col.Id is "EP12" or "EP13" or "EP14")
        {
            return pill.TapX < 216 && pill.TapY < 305;
        }

        if (col.Id is "EP15" or "EP16" or "EP17")
        {
            return pill.TapX < 190 && pill.TapY < 225;
        }

        return false;
    }

    private async Task<List<MapStageNode>> DetectVisibleStagesAsync(
        CollectionScanContext ctx,
        CancellationToken cancellationToken,
        IReadOnlySet<string>? checkedInPass = null,
        string? passSuffix = null,
        bool detectBadges = true)
    {
        var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        if (bgr is null)
        {
            return [];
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
            return [];
        }

        List<(DetectedStagePill Pill, List<string> Candidates)> ocrResults = new(pills.Count);
        Dictionary<string, int> groupVotes = new(StringComparer.OrdinalIgnoreCase);

        foreach (var pill in pills)
        {
            if (IsOccludedByTopLeftMapBanner(ctx.LockedCollection, pill))
            {
                continue;
            }

            var activePill = pill;
            var hit = await RunProbeOnceAsync([activePill.TaskName], cancellationToken).ConfigureAwait(false);
            if (hit is { Text.Length: > 0 } h0
                && h0.Text.Contains("PERAT", StringComparison.OrdinalIgnoreCase))
            {
                string shiftedUpLeft = SelectPillTaskName(Math.Max(12, h0.X - 55), Math.Max(94, h0.Y - 40));
                var upHit = await RunProbeOnceAsync([shiftedUpLeft], cancellationToken).ConfigureAwait(false);
                if (upHit is { Text.Length: > 0 } uh && CleanOcrStageCandidates(uh.Text).Count > 0)
                {
                    activePill = activePill with {
                        TaskName = shiftedUpLeft,
                        TapX = Math.Clamp(h0.X - 4, 20, ScreenW - 20),
                        TapY = Math.Clamp(h0.Y - 20, 95, ScreenH - 90),
                        BadgeCx = Math.Clamp(h0.X - 42, 16, ScreenW - 16),
                        BadgeCy = Math.Clamp(h0.Y - 14, 86, ScreenH - 40),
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

            if (hit is not { Text.Length: > 0 } && activePill.BodyTopY >= 114)
            {
                // 兼容玛莉娅·临光等将关卡代号（MN-1..MN-8）印在加高黑顶栏内、白底仅印 M.Nearl 的特殊铭牌
                string headerTask = SelectPillTaskName(activePill.LeftX, Math.Max(94, activePill.BodyTopY - 22));
                var headerHit = await RunProbeOnceAsync([headerTask], cancellationToken).ConfigureAwait(false);
                if (headerHit is { Text.Length: > 0 })
                {
                    activePill = activePill with { TaskName = headerTask };
                    hit = headerHit;
                }
            }

            if (hit is not { Text.Length: > 0 })
            {
                continue;
            }

            var cands = CleanOcrStageCandidates(hit.Value.Text);
            if (cands.Count == 0 && activePill.LeftX + 12 < ScreenW - 40)
            {
                // 若左侧六边形斜边落入 ROI 首框被识别为单数字噪点（如“9”），右移一列（+12px）避开六边形边框重读完整关卡代号
                string rightShiftTask = SelectPillTaskName(activePill.LeftX + 12, activePill.BodyTopY);
                if (!string.Equals(rightShiftTask, activePill.TaskName, StringComparison.Ordinal))
                {
                    var rightHit = await RunProbeOnceAsync([rightShiftTask], cancellationToken).ConfigureAwait(false);
                    if (rightHit is { Text.Length: > 0 })
                    {
                        var rightCands = CleanOcrStageCandidates(rightHit.Value.Text);
                        if (rightCands.Count > 0)
                        {
                            activePill = activePill with { TaskName = rightShiftTask };
                            cands = rightCands;
                        }
                    }
                }
            }

            if (ctx.LockedCollection is not null
                && activePill.BodyTopY >= 114
                && !cands.Any(c => Catalog.ResolveStage(c, ctx.LockedCollection) is not null))
            {
                string headerTask = SelectPillTaskName(activePill.LeftX, Math.Max(94, activePill.BodyTopY - 22));
                var headerHit = await RunProbeOnceAsync([headerTask], cancellationToken).ConfigureAwait(false);
                if (headerHit is { Text.Length: > 0 })
                {
                    var headerCands = CleanOcrStageCandidates(headerHit.Value.Text);
                    if (headerCands.Count > 0)
                    {
                        cands = headerCands;
                    }
                }
            }

            if (cands.Count == 0)
            {
                continue;
            }

            ocrResults.Add((activePill, cands));
            if (ctx.LockedCollection is null)
            {
                foreach (string cand in cands)
                {
                    var anyMeta = Catalog.ResolveStage(cand, lockedCollection: null, includeFilteredCategories: true);
                    if (anyMeta is not null)
                    {
                        string gk = GetStageGroupKey(anyMeta.Code);
                        if (!string.IsNullOrEmpty(gk))
                        {
                            groupVotes[gk] = groupVotes.GetValueOrDefault(gk) + 1;
                        }

                        break;
                    }
                }
            }
        }

        // 若进入详情页时标题 OCR 未能唯一定位所属章节，则按首屏关卡投票锁定当前所属章节，锁定后全图严格按该章节关卡列表匹配
        if (ctx.LockedCollection is null && groupVotes.Count > 0)
        {
            string topGroupKey = groupVotes.OrderByDescending(kv => kv.Value).First().Key;
            ctx.LastGroupKey = topGroupKey;
            var inferredCol = Catalog.FindCollection(ctx.RawTitle, ctx.HintMaxStars, ctx.HintIsMain, topGroupKey);
            if (inferredCol is not null)
            {
                ctx.BindCollection(inferredCol);
                _currentScanningTitle = ctx.DisplayTitle;
                EmitProgress();
            }
        }

        if (ctx.LockedCollection is null)
        {
            return [];
        }

        Dictionary<string, MapStageNode> nodes = new(StringComparer.OrdinalIgnoreCase);
        foreach (var (pill, cands) in ocrResults)
        {
            if (IsOccludedByTopLeftMapBanner(ctx.LockedCollection, pill))
            {
                continue;
            }

            OriginiteStageCatalog.StageMeta? matchedMeta = null;
            foreach (string cand in cands)
            {
                var meta = Catalog.ResolveStage(cand, ctx.LockedCollection);
                if (meta is not null)
                {
                    matchedMeta = meta;
                    break;
                }
            }

            if (matchedMeta is null || nodes.ContainsKey(matchedMeta.Code))
            {
                continue;
            }

            bool skipBadge = !detectBadges
                || !matchedMeta.HasAnyOriginite
                || (checkedInPass is not null && passSuffix is not null && checkedInPass.Contains($"{matchedMeta.Code}:{passSuffix}"));
            var badge = skipBadge
                ? HexBadgeState.Uncleared
                : await DetectMapBadgeByTemplateAsync(pill.BadgeCx, pill.BadgeCy, cancellationToken).ConfigureAwait(false);
            nodes[matchedMeta.Code] = new MapStageNode(
                matchedMeta.Code,
                matchedMeta,
                pill.TapX,
                pill.TapY,
                badge);
        }

        return nodes.Values.OrderBy(n => n.TapX).ThenBy(n => n.TapY).ToList();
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
                return new StagePanelStatus(false, false, false, 0);
            }
        }

        var raidStateHit = await RunProbeOnceAsync(["Panel_InRaid", "Panel_NormalBtn"], cancellationToken).ConfigureAwait(false);
        if (raidStateHit is not null && !inEp10To14ToughEnv)
        {
            await TapAsync(665, 660, 550, cancellationToken).ConfigureAwait(false);
        }

        bool isHellStage = node.Meta.IsHell || _hellStageCodeRegex.IsMatch(node.Code);
        if (inEp10To14ToughEnv)
        {
            var toughStarHit = await RunProbeOnceAsync(
                ["Panel_Stars3", "Panel_WhiteStars3", "Panel_Stars2", "Panel_WhiteStars2", "Panel_Stars1", "Panel_WhiteStar1"],
                cancellationToken).ConfigureAwait(false);
            int toughStars = ParseMatchedPanelStars(toughStarHit?.Task);
            bool cleared = toughStars >= 3;
            return new StagePanelStatus(true, cleared, cleared, toughStars);
        }

        string[] starProbes = isHellStage
            ? ["Panel_Stars3", "Panel_WhiteStars3", "Panel_Stars2", "Panel_WhiteStars2", "Panel_Stars1", "Panel_WhiteStar1"]
            : ["Panel_Stars3", "Panel_Stars2", "Panel_Stars1"];
        var starHit = await RunProbeOnceAsync(starProbes, cancellationToken).ConfigureAwait(false);
        int earnedStars = node.Badge == HexBadgeState.SilverBothCleared ? 3 : ParseMatchedPanelStars(starHit?.Task);
        bool normal3Star = earnedStars >= 3;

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
            var adverseStarHit = await RunProbeOnceAsync(["Panel_WhiteStar1", "Panel_Stars1"], cancellationToken).ConfigureAwait(false);
            raidCleared = adverseStarHit is not null;
            await TapAsync(665, 660, 500, cancellationToken).ConfigureAwait(false);
        }
        else
        {
            raidCleared = false;
        }

        return new StagePanelStatus(true, normal3Star, raidCleared, earnedStars);
    }

    private async Task<bool> ScanCurrentSubmapAsync(
        string label,
        CollectionScanContext ctx,
        bool inEp10To14ToughEnv,
        CancellationToken cancellationToken)
    {
        bool panelKnownClosed = await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);

        if (ctx.LockedCollection is null)
        {
            await DetectVisibleStagesAsync(ctx, cancellationToken, detectBadges: false).ConfigureAwait(false);
        }

        if (ctx.LockedCollection is { } lockedCol && !(_options.IncludeMainStory && _options.IncludeSideStory))
        {
            if ((lockedCol.IsMainCategory && !_options.IncludeMainStory) || (!lockedCol.IsMainCategory && !_options.IncludeSideStory))
            {
                LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CategoryFiltered", label));
                return false;
            }
        }

        int rewindY = 205;
        byte[]? prevRewindGray = null;
        var entryBgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
        if (entryBgr is not null)
        {
            try
            {
                rewindY = PickSafeSwipeYFromPills(DetectStagePills(entryBgr));
                prevRewindGray = BgrToGray(entryBgr);
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(entryBgr);
            }
        }

        byte[]? lastSettledGray = prevRewindGray;
        for (int i = 0; i < 6; i++)
        {
            prevRewindGray ??= await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            await RunActionTaskAsync($"SwipeMapRewind_{rewindY}", cancellationToken).ConfigureAwait(false);
            var nextRewindGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            lastSettledGray = nextRewindGray;
            if (ComputeMeanGrayAbsDiff(prevRewindGray, nextRewindGray, 120, 560) < 2.8)
            {
                break;
            }

            prevRewindGray = nextRewindGray;
        }

        string passSuffix = inEp10To14ToughEnv ? "tough" : "std";
        var activeSeenSet = inEp10To14ToughEnv ? ctx.SeenToughStageCodes : ctx.SeenStdStageCodes;
        HashSet<string> checkedInPass = new(StringComparer.OrdinalIgnoreCase);
        var curNodes = await DetectVisibleStagesAsync(ctx, cancellationToken, checkedInPass, passSuffix).ConfigureAwait(false);
        int stagnantSwipes = 0;
        int totalSwipes = 0;
        const int MaxSwipesPerSubmap = 18;
        bool needNodeRefresh = false;

        while (stagnantSwipes < 2 && totalSwipes < MaxSwipesPerSubmap)
        {
            bool inspectedPanelOnScreen = true;
            while (inspectedPanelOnScreen)
            {
                inspectedPanelOnScreen = false;
                cancellationToken.ThrowIfCancellationRequested();

                if (needNodeRefresh)
                {
                    curNodes = await DetectVisibleStagesAsync(ctx, cancellationToken, checkedInPass, passSuffix).ConfigureAwait(false);
                    needNodeRefresh = false;
                }

                // 先将同屏全部可见关卡记入已见集合，以便前置剧情/教学关即时根据同屏后继关卡排除误报
                foreach (var visible in curNodes)
                {
                    activeSeenSet.Add(visible.Code);
                }

                foreach (var node in curNodes)
                {
                    string code = node.Code;

                    string passKey = $"{code}:{(inEp10To14ToughEnv ? "tough" : "std")}";
                    if (checkedInPass.Contains(passKey))
                    {
                        continue;
                    }

                    if (!node.Meta.HasAnyOriginite)
                    {
                        checkedInPass.Add(passKey);
                        continue;
                    }

                    if (inEp10To14ToughEnv)
                    {
                        if (node.Meta.IsStoryOrTutorial || (!node.Meta.IsHell && !node.Meta.HasRaidOriginite))
                        {
                            checkedInPass.Add(passKey);
                            continue;
                        }

                        // 磨难险地环境下已满三星的磨难关卡与 H 绝境关卡在地图上直接呈现青蓝色实心六边形，无需逐一点开面板
                        if (node.Badge is HexBadgeState.BlueNormal3Star or HexBadgeState.SilverBothCleared)
                        {
                            if (node.Meta.IsHell)
                            {
                                ctx.MissingNormalStarsByCode[code] = 0;
                            }
                            else
                            {
                                ctx.MissingExtraStarsByCode[code] = 0;
                            }

                            checkedInPass.Add(passKey);
                            continue;
                        }
                    }
                    else if (node.Meta.IsStoryOrTutorial)
                    {
                        if (node.Badge is HexBadgeState.BlueNormal3Star or HexBadgeState.SilverBothCleared
                            || (ctx.LockedCollection?.IsPrerequisiteOfAnySeenStage(code, activeSeenSet) ?? false))
                        {
                            checkedInPass.Add(passKey);
                            continue;
                        }

                        if (node.TapX >= 72)
                        {
                            if (node.Meta.HasNormalOriginite)
                            {
                                RecordUnclaimedStage(ctx, node.Meta, isRaidMode: false, isLocked: false);
                            }

                            checkedInPass.Add(passKey);
                        }

                        continue;
                    }
                    else
                    {
                        // 银白实心六边形（含主线 15~17 章险地已通状态）：普通三星与附加难度源石均已拿满
                        if (node.Badge == HexBadgeState.SilverBothCleared && !node.Meta.IsEp10To14)
                        {
                            ctx.MissingNormalStarsByCode[code] = 0;
                            ctx.MissingExtraStarsByCode[code] = 0;
                            checkedInPass.Add(passKey);
                            continue;
                        }

                        if (node.Badge == HexBadgeState.BlueNormal3Star)
                        {
                            ctx.MissingNormalStarsByCode[code] = 0;
                            if (node.Meta.IsEp10To14)
                            {
                                checkedInPass.Add(passKey);
                                continue;
                            }

                            if (!node.Meta.HasRaidOriginite)
                            {
                                ctx.MissingExtraStarsByCode[code] = 0;
                                checkedInPass.Add(passKey);
                                continue;
                            }

                            if (!node.Meta.IsEp15Plus)
                            {
                                ctx.MissingExtraStarsByCode[code] = 1;
                                RecordUnclaimedStage(ctx, node.Meta, isRaidMode: true, isLocked: false);
                                checkedInPass.Add(passKey);
                                continue;
                            }
                        }
                    }

                    inspectedPanelOnScreen = true;
                    needNodeRefresh = true;
                    lastSettledGray = null;
                    var status = await InspectStagePanelAsync(node, inEp10To14ToughEnv, cancellationToken).ConfigureAwait(false);
                    panelKnownClosed = await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                    checkedInPass.Add(passKey);

                    if (!status.Opened)
                    {
                        continue;
                    }

                    if (inEp10To14ToughEnv)
                    {
                        int missing = Math.Max(0, 3 - status.EarnedStars);
                        if (node.Meta.IsHell)
                        {
                            ctx.MissingNormalStarsByCode[code] = missing;
                            if (!status.Normal3Star && node.Meta.HasNormalOriginite)
                            {
                                RecordUnclaimedStage(ctx, node.Meta, isRaidMode: false, isLocked: false);
                            }
                        }
                        else
                        {
                            ctx.MissingExtraStarsByCode[code] = missing;
                            if (!status.RaidCleared && node.Meta.HasRaidOriginite)
                            {
                                RecordUnclaimedStage(ctx, node.Meta, isRaidMode: true, isLocked: false);
                            }
                        }
                    }
                    else
                    {
                        ctx.MissingNormalStarsByCode[code] = Math.Max(0, 3 - status.EarnedStars);
                        if (!status.Normal3Star && node.Meta.HasNormalOriginite)
                        {
                            RecordUnclaimedStage(ctx, node.Meta, isRaidMode: false, isLocked: false);
                        }

                        if (!node.Meta.IsEp10To14)
                        {
                            if (!node.Meta.HasRaidOriginite || (status.Normal3Star && status.RaidCleared))
                            {
                                ctx.MissingExtraStarsByCode[code] = 0;
                            }
                            else
                            {
                                ctx.MissingExtraStarsByCode[code] = 1;
                                RecordUnclaimedStage(ctx, node.Meta, isRaidMode: true, isLocked: !status.Normal3Star);
                            }
                        }
                    }

                    break;
                }
            }

            if (!panelKnownClosed)
            {
                panelKnownClosed = await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                lastSettledGray = null;
            }

            if (needNodeRefresh)
            {
                curNodes = await DetectVisibleStagesAsync(ctx, cancellationToken, checkedInPass, passSuffix).ConfigureAwait(false);
                needNodeRefresh = false;
            }

            var prevGray = lastSettledGray ?? await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            int swipeY = PickSafeSwipeY(curNodes);
            await RunActionTaskAsync($"SwipeMapRight_{swipeY}", cancellationToken).ConfigureAwait(false);
            totalSwipes++;

            var nextGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            lastSettledGray = nextGray;
            if (ComputeMeanGrayAbsDiff(prevGray, nextGray, 120, 560) < 2.6)
            {
                stagnantSwipes++;
                continue;
            }

            // 只要地图仍在实质右移就绝不提前判停，防止长地图（如 EP06、EP15）中途已通关段落未触发面板核验而漏扫末尾 H 关
            stagnantSwipes = 0;
            curNodes = await DetectVisibleStagesAsync(ctx, cancellationToken, checkedInPass, passSuffix).ConfigureAwait(false);
            foreach (var visibleNode in curNodes)
            {
                activeSeenSet.Add(visibleNode.Code);
            }
        }

        return activeSeenSet.Count > 0;
    }

    private void PruneClearedStoryPrerequisites(CollectionScanContext ctx)
    {
        var colMeta = ctx.LockedCollection;
        if (colMeta is null || ctx.Items.Count == 0)
        {
            return;
        }

        HashSet<string> allSeen = new(ctx.SeenStdStageCodes, StringComparer.OrdinalIgnoreCase);
        allSeen.UnionWith(ctx.SeenToughStageCodes);
        if (allSeen.Count == 0)
        {
            return;
        }

        for (int i = ctx.Items.Count - 1; i >= 0; i--)
        {
            var item = ctx.Items[i];
            if (!item.IsRaidMode
                && item.ModeKey is "story" or "tutorial"
                && colMeta.IsPrerequisiteOfAnySeenStage(item.Code, allSeen))
            {
                ctx.RemoveItemAt(i);
                _sessionReportItems.Remove(item);
                if (item.IsLocked)
                {
                    _lockedFrontierOp = Math.Max(0, _lockedFrontierOp - item.OriginiteCount);
                }
                else
                {
                    _directUnclaimedOp = Math.Max(0, _directUnclaimedOp - item.OriginiteCount);
                }
            }
        }
    }

    private void DeduceLockedUnseenStages(CollectionCard selected, CollectionScanContext ctx)
    {
        PruneClearedStoryPrerequisites(ctx);

        var colMeta = ctx.LockedCollection;
        if (colMeta is null)
        {
            return;
        }

        bool hasRealStarFraction = selected.MaxStars > 1;
        int deducedCountBefore = ctx.Items.Count;

        // 异形地图兜底：若某个常驻活动因特殊界面未能识别出任何地图节点但已知当前星数未满，按内置关卡顺序与缺失星数推算剩余关卡
        if (ctx.SeenStdStageCodes.Count == 0 && ctx.SeenToughStageCodes.Count == 0)
        {
            if (colMeta.IsMainCategory || !hasRealStarFraction || selected.CurStars >= selected.MaxStars)
            {
                return;
            }

            int remainingClearedStars = selected.CurStars;
            foreach (var s in colMeta.Stages)
            {
                if (s.IsStoryOrTutorial)
                {
                    if (remainingClearedStars <= 0 && s.HasNormalOriginite)
                    {
                        RecordUnclaimedStage(ctx, s, isRaidMode: false, isLocked: true);
                    }

                    continue;
                }

                int fullStageStars = 3 + (s.HasRaidOriginite ? 1 : 0);
                if (remainingClearedStars >= fullStageStars)
                {
                    remainingClearedStars -= fullStageStars;
                    continue;
                }

                if (remainingClearedStars == 3 && s.HasRaidOriginite)
                {
                    remainingClearedStars = 0;
                    RecordUnclaimedStage(ctx, s, isRaidMode: true, isLocked: false);
                    continue;
                }

                bool locked = remainingClearedStars <= 0;
                remainingClearedStars = 0;
                if (s.HasNormalOriginite)
                {
                    RecordUnclaimedStage(ctx, s, isRaidMode: false, isLocked: locked);
                }

                if (s.HasRaidOriginite)
                {
                    RecordUnclaimedStage(ctx, s, isRaidMode: true, isLocked: true);
                }
            }

            int fallbackDeduced = ctx.Items.Count - deducedCountBefore;
            if (fallbackDeduced > 0)
            {
                LogInfo(LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Log.DeducedLockedStages",
                    ctx.DisplayTitle,
                    fallbackDeduced));
            }

            return;
        }

        static bool IsTrailingMainExtra(OriginiteStageCatalog.StageMeta s) =>
            s.IsMainCategory
            && (s.Code.StartsWith("TR-", StringComparison.OrdinalIgnoreCase)
                || s.Code.StartsWith("EG-", StringComparison.OrdinalIgnoreCase));

        if (colMeta.IsEp10To14)
        {
            int explainedStars = 0;
            int maxSeenStdPrimaryOrder = -1;
            int maxSeenToughOrder = -1;
            int maxSeenHellOrder = -1;
            bool anyStdCombatUncleared = false;
            bool anyToughUncleared = false;
            bool anyHellUncleared = false;

            foreach (var s in colMeta.Stages)
            {
                if (s.IsHell)
                {
                    if (ctx.SeenToughStageCodes.Contains(s.Code) || ctx.SeenStdStageCodes.Contains(s.Code))
                    {
                        if (s.OrderIndex > maxSeenHellOrder)
                        {
                            maxSeenHellOrder = s.OrderIndex;
                        }

                        int missH = ctx.MissingNormalStarsByCode.GetValueOrDefault(s.Code, 0);
                        explainedStars += missH;
                        if (missH > 0)
                        {
                            anyHellUncleared = true;
                        }
                    }

                    continue;
                }

                if (ctx.SeenStdStageCodes.Contains(s.Code) && !IsTrailingMainExtra(s))
                {
                    if (s.OrderIndex > maxSeenStdPrimaryOrder)
                    {
                        maxSeenStdPrimaryOrder = s.OrderIndex;
                    }

                    if (!s.IsStoryOrTutorial)
                    {
                        int missN = ctx.MissingNormalStarsByCode.GetValueOrDefault(s.Code, 0);
                        if (missN > 0)
                        {
                            anyStdCombatUncleared = true;
                            explainedStars += missN >= 3 && s.HasRaidOriginite ? 6 : missN;
                        }
                    }
                }

                if (s.HasRaidOriginite && ctx.SeenToughStageCodes.Contains(s.Code))
                {
                    if (s.OrderIndex > maxSeenToughOrder)
                    {
                        maxSeenToughOrder = s.OrderIndex;
                    }

                    int missT = ctx.MissingExtraStarsByCode.GetValueOrDefault(s.Code, 0);
                    explainedStars += missT;
                    if (missT > 0)
                    {
                        anyToughUncleared = true;
                    }
                }
            }

            int remainingMissingStars = hasRealStarFraction
                ? Math.Max(0, (selected.MaxStars - selected.CurStars) - explainedStars)
                : int.MaxValue;
            if (!hasRealStarFraction || remainingMissingStars > 0)
            {
                // 1. 实战环境主线链未解锁关卡
                bool anyLockedStdCombat = false;
                foreach (var s in colMeta.Stages)
                {
                    if (s.IsHell || IsTrailingMainExtra(s) || !s.HasNormalOriginite || ctx.SeenStdStageCodes.Contains(s.Code))
                    {
                        continue;
                    }

                    if (maxSeenStdPrimaryOrder >= 0 && s.OrderIndex > maxSeenStdPrimaryOrder)
                    {
                        if (s.IsStoryOrTutorial && !anyStdCombatUncleared && !anyLockedStdCombat)
                        {
                            continue;
                        }

                        int stdCost = s.IsStoryOrTutorial ? 0 : (s.HasRaidOriginite ? 6 : 3);
                        if (hasRealStarFraction && stdCost > 0)
                        {
                            if (remainingMissingStars < 3)
                            {
                                continue;
                            }

                            remainingMissingStars = Math.Max(0, remainingMissingStars - stdCost);
                        }

                        if (!s.IsStoryOrTutorial)
                        {
                            anyLockedStdCombat = true;
                        }

                        RecordUnclaimedStage(ctx, s, isRaidMode: false, isLocked: true);
                    }
                }

                // 2. 磨难险地环境链式未解锁关卡（例如仅打到 10-4 / 11-1 / 12-2 / 13-2 时后续全部磨难关卡均在磨难地图中隐藏锁定）
                foreach (var s in colMeta.Stages)
                {
                    if (s.IsHell || !s.HasRaidOriginite || ctx.SeenToughStageCodes.Contains(s.Code))
                    {
                        continue;
                    }

                    bool lockedInTough = (maxSeenToughOrder >= 0 && s.OrderIndex > maxSeenToughOrder && (anyToughUncleared || hasRealStarFraction))
                        || (maxSeenToughOrder < 0 && (anyStdCombatUncleared || hasRealStarFraction));
                    if (!lockedInTough)
                    {
                        continue;
                    }

                    if (hasRealStarFraction)
                    {
                        if (remainingMissingStars < 3)
                        {
                            continue;
                        }

                        remainingMissingStars = Math.Max(0, remainingMissingStars - 3);
                    }

                    RecordUnclaimedStage(ctx, s, isRaidMode: true, isLocked: true);
                }

                // 3. 10~14 章绝境作战 H 关卡（需先通关本章磨难险地首领关后依次链式解锁）
                foreach (var s in colMeta.Stages)
                {
                    if (!s.IsHell || ctx.SeenToughStageCodes.Contains(s.Code) || ctx.SeenStdStageCodes.Contains(s.Code))
                    {
                        continue;
                    }

                    bool lockedHell = (maxSeenHellOrder >= 0 && s.OrderIndex > maxSeenHellOrder && (anyHellUncleared || hasRealStarFraction))
                        || (maxSeenHellOrder < 0 && (anyToughUncleared || anyStdCombatUncleared || hasRealStarFraction));
                    if (!lockedHell)
                    {
                        continue;
                    }

                    if (hasRealStarFraction)
                    {
                        if (remainingMissingStars < 3)
                        {
                            continue;
                        }

                        remainingMissingStars = Math.Max(0, remainingMissingStars - 3);
                    }

                    RecordUnclaimedStage(ctx, s, isRaidMode: false, isLocked: true);
                }
            }
        }
        else
        {
            static bool IsEx(OriginiteStageCatalog.StageMeta s) =>
                s.Code.Contains("-EX", StringComparison.OrdinalIgnoreCase);

            static bool IsSpecialBranch(OriginiteStageCatalog.StageMeta s) =>
                !s.Code.StartsWith("TR-", StringComparison.OrdinalIgnoreCase)
                && (s.Code.Contains("-S-", StringComparison.OrdinalIgnoreCase)
                    || s.Code.Contains("-HX-", StringComparison.OrdinalIgnoreCase)
                    || s.Code.Contains("-MO-", StringComparison.OrdinalIgnoreCase)
                    || s.Code.Contains("-F", StringComparison.OrdinalIgnoreCase));

            int explainedMissingStars = ctx.MissingNormalStarsByCode.Values.Sum() + ctx.MissingExtraStarsByCode.Values.Sum();
            int remainingMissingStars = hasRealStarFraction
                ? Math.Max(0, (selected.MaxStars - selected.CurStars) - explainedMissingStars)
                : int.MaxValue;
            if (!hasRealStarFraction || remainingMissingStars > 0)
            {
                int maxSeenPrimaryOrder = -1;
                int maxSeenExOrder = -1;
                int maxSeenSpecialOrder = -1;
                int maxSeenHellOrder = -1;
                bool anyPrimaryCombatUncleared = false;
                bool anySeenHellUncleared = false;

                foreach (var s in colMeta.Stages)
                {
                    if (!ctx.SeenStdStageCodes.Contains(s.Code))
                    {
                        continue;
                    }

                    if (s.IsHell)
                    {
                        if (s.OrderIndex > maxSeenHellOrder)
                        {
                            maxSeenHellOrder = s.OrderIndex;
                        }

                        if (ctx.MissingNormalStarsByCode.GetValueOrDefault(s.Code) > 0)
                        {
                            anySeenHellUncleared = true;
                        }
                    }
                    else if (IsEx(s))
                    {
                        if (s.OrderIndex > maxSeenExOrder)
                        {
                            maxSeenExOrder = s.OrderIndex;
                        }
                    }
                    else if (IsSpecialBranch(s))
                    {
                        if (s.OrderIndex > maxSeenSpecialOrder)
                        {
                            maxSeenSpecialOrder = s.OrderIndex;
                        }
                    }
                    else if (!IsTrailingMainExtra(s))
                    {
                        if (s.OrderIndex > maxSeenPrimaryOrder)
                        {
                            maxSeenPrimaryOrder = s.OrderIndex;
                        }

                        if (!s.IsStoryOrTutorial && ctx.MissingNormalStarsByCode.GetValueOrDefault(s.Code) > 0)
                        {
                            anyPrimaryCombatUncleared = true;
                        }
                    }
                }

                bool lastPrimaryCombatLocked = anyPrimaryCombatUncleared;
                foreach (var s in colMeta.Stages)
                {
                    if (ctx.SeenStdStageCodes.Contains(s.Code))
                    {
                        if (!s.IsStoryOrTutorial && !s.IsHell && !IsEx(s) && !IsSpecialBranch(s) && !IsTrailingMainExtra(s))
                        {
                            lastPrimaryCombatLocked = ctx.MissingNormalStarsByCode.GetValueOrDefault(s.Code) >= 3;
                        }

                        continue;
                    }

                    if (!s.HasAnyOriginite || IsTrailingMainExtra(s))
                    {
                        continue;
                    }

                    bool isPrimaryChain = !s.IsHell && !IsEx(s) && !IsSpecialBranch(s);
                    bool isLockedBehindFrontier;
                    if (s.IsHell)
                    {
                        isLockedBehindFrontier = (maxSeenHellOrder >= 0 && s.OrderIndex > maxSeenHellOrder && (anySeenHellUncleared || hasRealStarFraction))
                            || (maxSeenHellOrder < 0 && (anyPrimaryCombatUncleared || hasRealStarFraction));
                    }
                    else if (IsEx(s))
                    {
                        isLockedBehindFrontier = (maxSeenExOrder >= 0 && s.OrderIndex > maxSeenExOrder)
                            || (maxSeenExOrder < 0 && hasRealStarFraction);
                    }
                    else if (IsSpecialBranch(s))
                    {
                        isLockedBehindFrontier = (maxSeenSpecialOrder >= 0 && s.OrderIndex > maxSeenSpecialOrder)
                            || (maxSeenSpecialOrder < 0 && hasRealStarFraction);
                    }
                    else
                    {
                        isLockedBehindFrontier = maxSeenPrimaryOrder >= 0
                            && s.OrderIndex > maxSeenPrimaryOrder
                            && (!s.IsStoryOrTutorial || lastPrimaryCombatLocked);
                    }

                    if (!isLockedBehindFrontier)
                    {
                        continue;
                    }

                    int stageStarCost = s.IsStoryOrTutorial ? 0 : 3 + (s.HasRaidOriginite ? 1 : 0);
                    if (hasRealStarFraction && stageStarCost > 0)
                    {
                        if (remainingMissingStars < 3)
                        {
                            if (isPrimaryChain && !s.IsStoryOrTutorial)
                            {
                                lastPrimaryCombatLocked = false;
                            }

                            continue;
                        }

                        remainingMissingStars = Math.Max(0, remainingMissingStars - stageStarCost);
                    }

                    if (isPrimaryChain && !s.IsStoryOrTutorial)
                    {
                        lastPrimaryCombatLocked = true;
                    }

                    if (s.HasNormalOriginite)
                    {
                        RecordUnclaimedStage(ctx, s, isRaidMode: false, isLocked: true);
                    }

                    if (s.HasRaidOriginite)
                    {
                        RecordUnclaimedStage(ctx, s, isRaidMode: true, isLocked: true);
                    }
                }
            }
        }

        // 主线隐藏特殊剧情关卡（EG-1..EG-11，不计入乐章收录星数，未达成特殊条件时在地图上隐藏不显示）
        if (ctx.SeenStdStageCodes.Count >= 5)
        {
            foreach (var s in colMeta.Stages)
            {
                if (s.HasNormalOriginite
                    && s.Code.StartsWith("EG-", StringComparison.OrdinalIgnoreCase)
                    && !ctx.SeenStdStageCodes.Contains(s.Code)
                    && !ctx.SeenToughStageCodes.Contains(s.Code))
                {
                    RecordUnclaimedStage(ctx, s, isRaidMode: false, isLocked: true);
                }
            }
        }

        int newlyDeduced = ctx.Items.Count - deducedCountBefore;
        if (newlyDeduced > 0)
        {
            LogInfo(LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Log.DeducedLockedStages",
                ctx.DisplayTitle,
                newlyDeduced));
        }
    }

    private static List<(int X, int Y)> DetectBottomRightSubmapEmblemPeaks(byte[] bgr)
    {
        if (bgr.Length < ScreenW * ScreenH * 3)
        {
            return [];
        }

        const int XMin = 905, XMax = 1255, YMin = 594, YMax = 696;
        int width = XMax - XMin;
        var colEnergy = new int[width];
        for (int x = XMin; x < XMax; x++)
        {
            int energy = 0;
            for (int y = YMin; y < YMax; y += 2)
            {
                int p = ((y * ScreenW) + x) * 3;
                int val = Math.Max(bgr[p], Math.Max(bgr[p + 1], bgr[p + 2]));
                int pLeft = ((y * ScreenW) + (x - 2)) * 3;
                int valLeft = Math.Max(bgr[pLeft], Math.Max(bgr[pLeft + 1], bgr[pLeft + 2]));
                int grad = Math.Abs(val - valLeft);
                if (val >= 155 || grad >= 32)
                {
                    energy += (val >= 185 ? 2 : 1) + (grad >= 45 ? 2 : 0);
                }
            }

            colEnergy[x - XMin] = energy;
        }

        var smoothed = new int[width];
        for (int i = 0; i < width; i++)
        {
            int s = 0, cnt = 0;
            for (int d = -16; d <= 16; d++)
            {
                int j = i + d;
                if ((uint)j < (uint)width)
                {
                    s += colEnergy[j];
                    cnt++;
                }
            }

            smoothed[i] = s / Math.Max(1, cnt);
        }

        List<(int X, int Score)> rawPeaks = [];
        for (int i = 20; i < width - 20; i++)
        {
            int val = smoothed[i];
            if (val < 15)
            {
                continue;
            }

            bool isLocalMax = true;
            for (int d = -20; d <= 20; d++)
            {
                int ni = i + d;
                if (d != 0 && (uint)ni < (uint)width && smoothed[ni] > val)
                {
                    isLocalMax = false;
                    break;
                }
            }

            if (isLocalMax)
            {
                rawPeaks.Add((XMin + i, val));
            }
        }

        rawPeaks.Sort((a, b) => b.Score.CompareTo(a.Score));
        List<int> keptXs = [];
        foreach (var (px, _) in rawPeaks)
        {
            if (keptXs.All(kx => Math.Abs(kx - px) >= 74))
            {
                keptXs.Add(px);
                if (keptXs.Count >= 4)
                {
                    break;
                }
            }
        }

        keptXs.Sort();
        return keptXs.Select(x => (x, 646)).ToList();
    }

    private async Task<List<(int X, int Y)>> DetectSideStorySubmapTabsAsync(CancellationToken cancellationToken)
    {
        List<(int X, int Y, string Text, double Quality)> rawHits = [];
        for (int i = 0; i < _subTabStripXs.Length; i++)
        {
            var subHit = await RunProbeOnceAsync([$"SubTab_{i}"], cancellationToken).ConfigureAwait(false);
            if (subHit is not { Text.Length: >= 2, Score: >= 0.62 } h)
            {
                continue;
            }

            string txt = h.Text.Trim();
            bool hasValidLabelChar = txt.Any(ch => ch is >= '\u4e00' and <= '\u9fff')
                || string.Equals(txt, "EX", StringComparison.OrdinalIgnoreCase)
                || txt.Contains("D.D.D", StringComparison.OrdinalIgnoreCase);
            if (!hasValidLabelChar
                || txt.All(char.IsAsciiDigit)
                || _subTabNoiseKeywords.Any(kw => txt.Contains(kw, StringComparison.OrdinalIgnoreCase))
                || _progressFractionRegex.IsMatch(txt))
            {
                continue;
            }

            int stripX = _subTabStripXs[i];
            int stripW = i == _subTabStripXs.Length - 1 ? 124 : 116;
            bool clippedEdge = (i > 0 && h.X <= stripX + 3)
                || (i < _subTabStripXs.Length - 1 && (h.X + h.W) >= (stripX + stripW - 3));
            double quality = (txt.Length * 2.0) + h.Score - (clippedEdge ? 3.5 : 0.0);
            rawHits.Add((h.Cx, h.Cy, txt, quality));
        }

        rawHits.Sort((a, b) => b.Quality.CompareTo(a.Quality));
        List<(int X, int Y, string Text)> kept = [];
        foreach (var cand in rawHits)
        {
            if (kept.Any(existing => Math.Abs(existing.X - cand.X) < 88
                || string.Equals(existing.Text, cand.Text, StringComparison.OrdinalIgnoreCase)))
            {
                continue;
            }

            kept.Add((cand.X, cand.Y, cand.Text));
        }

        return kept.Count >= 2
            ? kept.OrderBy(t => t.X).Select(t => (t.X, t.Y)).ToList()
            : [];
    }

    // 适配 ｢叙拉古人｣ 异形全景地图：通过右侧 4 个圆形列表按钮展开左侧纵向关卡抽屉扫描
    private async Task<bool> ScanSiracusanoAsync(CollectionScanContext ctx, CancellationToken cancellationToken)
    {
        if (ctx.LockedCollection is null)
        {
            return false;
        }

        LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanMultiSubmap", ctx.DisplayTitle, 4));
        HashSet<string> checkedCodes = new(StringComparer.OrdinalIgnoreCase);

        for (int dIdx = 0; dIdx < _siracusanoDrawerBtnYs.Length; dIdx++)
        {
            int btnY = _siracusanoDrawerBtnYs[dIdx];
            await TapAsync(1214, btnY, 950, cancellationToken).ConfigureAwait(false);

            bool drawerOpen = true;
            for (int scroll = 0; scroll < 4; scroll++)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
                if (bgr is null)
                {
                    break;
                }

                List<int> rowTopYs = [];
                byte[] drawerStepGray;
                try
                {
                    drawerStepGray = BgrToGray(bgr);
                    int lastRowY = -999;
                    for (int y = 108; y <= 595; y += 2)
                    {
                        if (y - lastRowY < 58)
                        {
                            continue;
                        }

                        int brightCnt = 0;
                        for (int x = 108; x <= 215; x += 3)
                        {
                            int p = ((y * ScreenW) + x) * 3;
                            int lum = (bgr[p] + bgr[p + 1] + bgr[p + 2]) / 3;
                            if (lum >= 205)
                            {
                                brightCnt++;
                            }
                        }

                        if (brightCnt >= 4)
                        {
                            lastRowY = y;
                            rowTopYs.Add(y);
                        }
                    }
                }
                finally
                {
                    ArrayPool<byte>.Shared.Return(bgr);
                }

                if (rowTopYs.Count == 0)
                {
                    break;
                }

                bool reopenedDrawer = false;
                foreach (int titleTopY in rowTopYs)
                {
                    string pillTask = SelectPillTaskName(108, Math.Max(94, titleTopY - 22));
                    var hit = await RunProbeOnceAsync([pillTask], cancellationToken).ConfigureAwait(false);
                    if (hit is not { Text.Length: > 0 })
                    {
                        continue;
                    }

                    OriginiteStageCatalog.StageMeta? meta = null;
                    foreach (string cand in CleanOcrStageCandidates(hit.Value.Text))
                    {
                        meta = Catalog.ResolveStage(cand, ctx.LockedCollection);
                        if (meta is not null)
                        {
                            break;
                        }
                    }

                    if (meta is null)
                    {
                        continue;
                    }

                    ctx.SeenStdStageCodes.Add(meta.Code);
                    if (!checkedCodes.Add(meta.Code) || !meta.HasAnyOriginite)
                    {
                        continue;
                    }

                    var badge = await DetectMapBadgeByTemplateAsync(82, Math.Max(86, titleTopY - 2), cancellationToken).ConfigureAwait(false);

                    if (meta.IsStoryOrTutorial)
                    {
                        if (badge is HexBadgeState.Uncleared
                            && !ctx.LockedCollection.IsPrerequisiteOfAnySeenStage(meta.Code, ctx.SeenStdStageCodes))
                        {
                            RecordUnclaimedStage(ctx, meta, isRaidMode: false, isLocked: false);
                        }

                        continue;
                    }

                    if (badge == HexBadgeState.SilverBothCleared)
                    {
                        ctx.MissingNormalStarsByCode[meta.Code] = 0;
                        ctx.MissingExtraStarsByCode[meta.Code] = 0;
                        continue;
                    }

                    if (badge == HexBadgeState.BlueNormal3Star)
                    {
                        ctx.MissingNormalStarsByCode[meta.Code] = 0;
                        if (meta.HasRaidOriginite)
                        {
                            ctx.MissingExtraStarsByCode[meta.Code] = 1;
                            RecordUnclaimedStage(ctx, meta, isRaidMode: true, isLocked: false);
                        }
                        else
                        {
                            ctx.MissingExtraStarsByCode[meta.Code] = 0;
                        }

                        continue;
                    }

                    var node = new MapStageNode(meta.Code, meta, 190, titleTopY, badge);
                    var status = await InspectStagePanelAsync(node, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
                    await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);

                    if (status.Opened)
                    {
                        ctx.MissingNormalStarsByCode[meta.Code] = Math.Max(0, 3 - status.EarnedStars);
                        if (!status.Normal3Star && meta.HasNormalOriginite)
                        {
                            RecordUnclaimedStage(ctx, meta, isRaidMode: false, isLocked: false);
                        }

                        if (!meta.HasRaidOriginite || (status.Normal3Star && status.RaidCleared))
                        {
                            ctx.MissingExtraStarsByCode[meta.Code] = 0;
                        }
                        else
                        {
                            ctx.MissingExtraStarsByCode[meta.Code] = 1;
                            RecordUnclaimedStage(ctx, meta, isRaidMode: true, isLocked: !status.Normal3Star);
                        }
                    }

                    // 点开关卡面板后抽屉会自动收起回全景地图，重新展开该抽屉并恢复滑动位置
                    await TapAsync(1214, btnY, 900, cancellationToken).ConfigureAwait(false);
                    for (int rs = 0; rs < scroll; rs++)
                    {
                        await RunActionTaskAsync("SwipeSiracusanoListDown", cancellationToken).ConfigureAwait(false);
                    }

                    reopenedDrawer = true;
                    break;
                }

                if (reopenedDrawer)
                {
                    scroll--;
                    continue;
                }

                var prevGray = drawerStepGray;
                await RunActionTaskAsync("SwipeSiracusanoListDown", cancellationToken).ConfigureAwait(false);
                var nextGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                if (nextGray is null)
                {
                    break;
                }

                long diffSum = 0;
                int diffCnt = 0;
                for (int y = 100; y < 600; y++)
                {
                    int rowBase = y * ScreenW;
                    for (int x = 40; x < 350; x++)
                    {
                        diffSum += Math.Abs(prevGray[rowBase + x] - nextGray[rowBase + x]);
                        diffCnt++;
                    }
                }

                if (((double)diffSum / Math.Max(1, diffCnt)) < 2.2)
                {
                    break;
                }
            }

            if (drawerOpen)
            {
                await ClickReturnAsync(800, cancellationToken).ConfigureAwait(false);
            }
        }

        return ctx.SeenStdStageCodes.Count > 0;
    }

    // 适配 ｢愚人号｣ 异形探索地图：遍历右下角“选择目的地” 5 张海图，识别金框交叉剑战斗节点及其下方白色 SN-* 代号
    private static List<DetectedStagePill> DetectStultiferaStagePills(byte[] bgr)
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

        List<(int Cx, int TextTopY, int Score)> raw = [];
        for (int y = 145; y < 585; y += 3)
        {
            for (int x = 55; x < 1215; x += 4)
            {
                int whiteGlyphs = 0;
                for (int dy = 0; dy <= 10; dy += 2)
                {
                    for (int dx = -22; dx <= 22; dx += 4)
                    {
                        if (LumAt(x + dx, y + dy) >= 205 && SatAt(x + dx, y + dy) <= 38)
                        {
                            whiteGlyphs++;
                        }
                    }
                }

                if (whiteGlyphs is < 5 or > 48)
                {
                    continue;
                }

                // 校验正上方 [y-62..y-24] 是否存在愚人号深色金框交叉剑节点方块
                int darkBox = 0, brightIcon = 0, goldBorder = 0;
                for (int sy = y - 62; sy <= y - 24; sy += 3)
                {
                    if (sy < 80)
                    {
                        continue;
                    }

                    for (int sx = x - 24; sx <= x + 24; sx += 3)
                    {
                        int p = ((sy * ScreenW) + sx) * 3;
                        int b = bgr[p], g = bgr[p + 1], r = bgr[p + 2];
                        int lum = (b + g + r) / 3;
                        if (lum <= 45)
                        {
                            darkBox++;
                        }
                        else if (lum >= 205 && Math.Abs(r - b) <= 35)
                        {
                            brightIcon++;
                        }
                        else if (r >= 135 && g >= 115 && (r - b) >= 28)
                        {
                            goldBorder++;
                        }
                    }
                }

                if (darkBox >= 18 && brightIcon >= 6 && goldBorder >= 8)
                {
                    raw.Add((x, y, darkBox + (brightIcon * 3) + (goldBorder * 2) + whiteGlyphs));
                }
            }
        }

        raw.Sort((a, b) => b.Score.CompareTo(a.Score));
        List<DetectedStagePill> pills = [];
        foreach (var (cx, textTopY, _) in raw)
        {
            if (pills.Any(p => Math.Abs(p.TapX - cx) < 62 && Math.Abs((p.BodyTopY + 6) - textTopY) < 48))
            {
                continue;
            }

            int leftX = Math.Max(12, cx - 44);
            int bodyTopY = Math.Max(94, textTopY - 6);
            string task = SelectPillTaskName(leftX, bodyTopY);
            pills.Add(new DetectedStagePill(
                task,
                leftX,
                bodyTopY,
                cx,
                Math.Max(95, textTopY - 42),
                Math.Clamp(cx, 16, ScreenW - 16),
                Math.Clamp(textTopY - 15, 86, ScreenH - 40)));
            if (pills.Count >= 14)
            {
                break;
            }
        }

        return pills;
    }

    // 适配 ｢愚人号｣ 底部横抽屉关卡面板：4 枚星级/突袭六边形棱镜横向并排在左下角金框内，按槽位做模板匹配判定
    private async Task<StagePanelStatus> InspectStultiferaStagePanelAsync(
        MapStageNode node,
        CancellationToken cancellationToken)
    {
        await TapAsync(node.TapX, node.TapY, 750, cancellationToken).ConfigureAwait(false);
        var openHit = await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false);
        if (openHit is null)
        {
            await TapAsync(node.TapX, node.TapY, 750, cancellationToken).ConfigureAwait(false);
            openHit = await RunProbeOnceAsync(["OcrPanelOpenCheck"], cancellationToken).ConfigureAwait(false);
            if (openHit is null)
            {
                return new StagePanelStatus(false, false, false, 0);
            }
        }

        var slotHit = await RunProbeOnceAsync(
            ["Stultifera_Slot4", "Stultifera_Slot3", "Stultifera_Slot2", "Stultifera_Slot1"],
            cancellationToken).ConfigureAwait(false);
        int maxLit = slotHit?.Task switch {
            "Stultifera_Slot4" => 4,
            "Stultifera_Slot3" => 3,
            "Stultifera_Slot2" => 2,
            "Stultifera_Slot1" => 1,
            _ => 0,
        };
        int earnedStars = Math.Clamp(maxLit, 0, 3);
        bool normal3Star = earnedStars >= 3;
        bool raidCleared = !node.Meta.HasRaidOriginite || (normal3Star && maxLit >= 4);
        return new StagePanelStatus(true, normal3Star, raidCleared, earnedStars);
    }

    private async Task<bool> ScanStultiferaNavisAsync(CollectionScanContext ctx, CancellationToken cancellationToken)
    {
        if (ctx.LockedCollection is null)
        {
            return false;
        }

        LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanMultiSubmap", ctx.DisplayTitle, 5));
        HashSet<string> checkedCodes = new(StringComparer.OrdinalIgnoreCase);

        for (int zIdx = 0; zIdx < _stultiferaZoneMenuYs.Length; zIdx++)
        {
            var destHit = await RunProbeOnceAsync(["Stultifera_DestBtn"], cancellationToken).ConfigureAwait(false);
            int destTapX = destHit is { } dh ? Math.Min(ScreenW - 40, dh.Cx + 55) : 1080;
            int destTapY = destHit is { } dh2 ? dh2.Cy : 665;
            await TapAsync(destTapX, destTapY, 850, cancellationToken).ConfigureAwait(false);
            await TapAsync(1040, _stultiferaZoneMenuYs[zIdx], 2100, cancellationToken).ConfigureAwait(false);

            var prevRewind = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            byte[]? lastZoneGray = prevRewind;
            for (int r = 0; r < 4; r++)
            {
                prevRewind ??= await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                await RunActionTaskAsync("SwipeMapRewind_205", cancellationToken).ConfigureAwait(false);
                var nextRewind = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                lastZoneGray = nextRewind;
                if (ComputeMeanGrayAbsDiff(prevRewind, nextRewind, 120, 560) < 2.6)
                {
                    break;
                }

                prevRewind = nextRewind;
            }

            int stagnant = 0;
            for (int step = 0; step < 10 && stagnant < 2; step++)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
                List<DetectedStagePill> pills = [];
                if (bgr is not null)
                {
                    try
                    {
                        pills = DetectStultiferaStagePills(bgr);
                    }
                    finally
                    {
                        ArrayPool<byte>.Shared.Return(bgr);
                    }
                }

                foreach (var pill in pills)
                {
                    var hit = await RunProbeOnceAsync([pill.TaskName], cancellationToken).ConfigureAwait(false);
                    if (hit is not { Text.Length: > 0 })
                    {
                        continue;
                    }

                    OriginiteStageCatalog.StageMeta? meta = null;
                    foreach (string cand in CleanOcrStageCandidates(hit.Value.Text))
                    {
                        meta = Catalog.ResolveStage(cand, ctx.LockedCollection);
                        if (meta is not null)
                        {
                            break;
                        }
                    }

                    if (meta is null)
                    {
                        continue;
                    }

                    ctx.SeenStdStageCodes.Add(meta.Code);
                    if (!checkedCodes.Add(meta.Code) || !meta.HasAnyOriginite)
                    {
                        continue;
                    }

                    var badge = await DetectStultiferaBadgeByTemplateAsync(pill.BadgeCx, pill.BadgeCy, cancellationToken).ConfigureAwait(false);
                    if (meta.IsStoryOrTutorial)
                    {
                        if (badge == HexBadgeState.Uncleared
                            && !ctx.LockedCollection.IsPrerequisiteOfAnySeenStage(meta.Code, ctx.SeenStdStageCodes))
                        {
                            RecordUnclaimedStage(ctx, meta, isRaidMode: false, isLocked: false);
                        }

                        continue;
                    }

                    if (badge == HexBadgeState.BlueNormal3Star && !meta.HasRaidOriginite)
                    {
                        ctx.MissingNormalStarsByCode[meta.Code] = 0;
                        ctx.MissingExtraStarsByCode[meta.Code] = 0;
                        continue;
                    }

                    var node = new MapStageNode(meta.Code, meta, pill.TapX, pill.TapY, badge);
                    lastZoneGray = null;
                    var status = await InspectStultiferaStagePanelAsync(node, cancellationToken).ConfigureAwait(false);
                    await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);

                    if (status.Opened)
                    {
                        ctx.MissingNormalStarsByCode[meta.Code] = Math.Max(0, 3 - status.EarnedStars);
                        if (!status.Normal3Star && meta.HasNormalOriginite)
                        {
                            RecordUnclaimedStage(ctx, meta, isRaidMode: false, isLocked: false);
                        }

                        if (!meta.HasRaidOriginite || (status.Normal3Star && status.RaidCleared))
                        {
                            ctx.MissingExtraStarsByCode[meta.Code] = 0;
                        }
                        else
                        {
                            ctx.MissingExtraStarsByCode[meta.Code] = 1;
                            RecordUnclaimedStage(ctx, meta, isRaidMode: true, isLocked: !status.Normal3Star);
                        }
                    }
                }

                var prevGray = lastZoneGray ?? await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                await RunActionTaskAsync("SwipeMapRight_205", cancellationToken).ConfigureAwait(false);
                var nextGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                lastZoneGray = nextGray;
                stagnant = ComputeMeanGrayAbsDiff(prevGray, nextGray, 120, 560) < 2.6 ? stagnant + 1 : 0;
            }
        }

        return ctx.SeenStdStageCodes.Count > 0;
    }

    private async Task ScanOpenCollectionAsync(
        CollectionCard selected,
        CollectionScanContext ctx,
        CancellationToken cancellationToken)
    {
        if (string.Equals(ctx.LockedCollection?.Id, "act21side", StringComparison.OrdinalIgnoreCase)
            || string.Equals(ctx.LockedCollection?.Title, "叙拉古人", StringComparison.Ordinal))
        {
            await ScanSiracusanoAsync(ctx, cancellationToken).ConfigureAwait(false);
            DeduceLockedUnseenStages(selected, ctx);
            return;
        }

        if (string.Equals(ctx.LockedCollection?.Id, "act17side", StringComparison.OrdinalIgnoreCase)
            || string.Equals(ctx.LockedCollection?.Title, "愚人号", StringComparison.Ordinal))
        {
            await ScanStultiferaNavisAsync(ctx, cancellationToken).ConfigureAwait(false);
            DeduceLockedUnseenStages(selected, ctx);
            return;
        }

        // 若进入详情页时标题为艺术字导致未能匹配目录条目，先用当前首屏关卡代号反查锁定标准标题
        if (ctx.LockedCollection is null)
        {
            await DetectVisibleStagesAsync(ctx, cancellationToken, detectBadges: false).ConfigureAwait(false);
        }

        var mapCtx = await RunProbeOnceAsync(["MapCtx_Ep10To14Env", "MapCtx_Episode"], cancellationToken).ConfigureAwait(false);
        string envText = mapCtx is { Task: "MapCtx_Ep10To14Env" } ? mapCtx.Value.Text : string.Empty;
        bool isMainMap = ctx.LockedCollection?.IsMainCategory ?? (mapCtx is { Task: "MapCtx_Episode" } || selected.IsFiveColCard);

        // 严格依据内置章节定义判断是否为 10~14 章双环境（避免第 9 章“剧情体验/标准实战”左下角标识被误判为 10~14 章磨难双环境）
        bool isEp10To14 = ctx.LockedCollection is not null
            ? ctx.LockedCollection.IsEp10To14
            : mapCtx is { Task: "MapCtx_Ep10To14Env" } && selected.MaxStars is 144 or 162 or 168 or 183 or 180;

        if (string.Equals(ctx.LockedCollection?.Id, "EP09", StringComparison.OrdinalIgnoreCase)
            && envText.Contains("体验", StringComparison.Ordinal))
        {
            await RunActionTaskAsync("ChapterDifficultyNormal", cancellationToken).ConfigureAwait(false);
            await Task.Delay(900, cancellationToken).ConfigureAwait(false);
        }

        if (isEp10To14)
        {
            if (!_options.IncludeMainStory)
            {
                LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CategoryFiltered", ctx.DisplayTitle));
                return;
            }

            LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanEp9To14Map", ctx.DisplayTitle));

            if (!envText.Contains("实战", StringComparison.Ordinal))
            {
                await RunActionTaskAsync("ChapterDifficultyNormal", cancellationToken).ConfigureAwait(false);
                await Task.Delay(900, cancellationToken).ConfigureAwait(false);
                envText = "实战环境";
            }

            bool okStd = await ScanCurrentSubmapAsync($"{ctx.DisplayTitle}-Std", ctx, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);

            if (!envText.Contains("险地", StringComparison.Ordinal) && !envText.Contains("磨难", StringComparison.Ordinal))
            {
                await RunActionTaskAsync("ChapterDifficultyHard", cancellationToken).ConfigureAwait(false);
                await Task.Delay(900, cancellationToken).ConfigureAwait(false);
            }

            bool okTough = await ScanCurrentSubmapAsync($"{ctx.DisplayTitle}-Tough", ctx, inEp10To14ToughEnv: true, cancellationToken).ConfigureAwait(false);

            if (okStd || okTough)
            {
                DeduceLockedUnseenStages(selected, ctx);
            }

            return;
        }

        if (!isMainMap)
        {
            if (!_options.IncludeSideStory)
            {
                LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.CategoryFiltered", ctx.DisplayTitle));
                return;
            }

            // 若常驻活动地图左下角展示源石关卡真实星级（如火山旅梦地图内 21/79 vs 外卡含风情街 21/88），同步修正当前星数与上限
            var mapProgHit = await RunProbeOnceAsync(["Map_BottomLeftProgress"], cancellationToken).ConfigureAwait(false);
            if (mapProgHit is { Text.Length: > 0 })
            {
                string compactProg = mapProgHit.Value.Text
                    .Replace(" ", string.Empty, StringComparison.Ordinal)
                    .Replace("O", "0", StringComparison.OrdinalIgnoreCase)
                    .Replace("I", "1", StringComparison.OrdinalIgnoreCase)
                    .Replace("l", "1", StringComparison.Ordinal);
                var pm = _progressFractionRegex.Match(compactProg);
                if (pm.Success
                    && int.TryParse(pm.Groups[1].Value, out int mCur)
                    && int.TryParse(pm.Groups[2].Value, out int mMax)
                    && mMax > 1
                    && mCur <= mMax)
                {
                    int finalMax = ctx.LockedCollection is { CatalogMaxStars: > 1 }
                        && ctx.LockedCollection.CatalogMaxStars < mMax
                        && mCur <= ctx.LockedCollection.CatalogMaxStars
                            ? ctx.LockedCollection.CatalogMaxStars
                            : mMax;
                    selected = selected with { CurStars = mCur, MaxStars = finalMax };
                    ctx.SyncedCurStars = mCur;
                    ctx.SyncedMaxStars = finalMax;
                }
            }

            var subTabs = await DetectSideStorySubmapTabsAsync(cancellationToken).ConfigureAwait(false);
            int expectedSubmaps = ctx.LockedCollection?.ExpectedStageSubmapCount ?? Math.Max(1, subTabs.Count);
            if (expectedSubmaps >= 2 || subTabs.Count >= 2)
            {
                LogInfo(LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Log.ScanMultiSubmap",
                    ctx.DisplayTitle,
                    Math.Max(expectedSubmaps, subTabs.Count)));
            }
            else
            {
                LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanSingleMap", ctx.DisplayTitle));
            }

            // 进入常驻活动默认已位于第 1 子区域（主线关卡图），先完整扫描当前首张子区域
            await ScanCurrentSubmapAsync($"{ctx.DisplayTitle}#1", ctx, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);

            bool HasUnseenEx() => ctx.LockedCollection is { HasExSubmap: true } col
                && !col.Stages.Any(s => (s.Code.Contains("-EX", StringComparison.OrdinalIgnoreCase)
                    || s.Code.Contains("-HX-", StringComparison.OrdinalIgnoreCase))
                    && ctx.SeenStdStageCodes.Contains(s.Code));

            bool HasUnseenSpecial() => ctx.LockedCollection is { HasSpecialSubmap: true } col
                && !col.Stages.Any(s => !s.Code.StartsWith("TR-", StringComparison.OrdinalIgnoreCase)
                    && (s.Code.Contains("-S-", StringComparison.OrdinalIgnoreCase)
                        || s.Code.Contains("-MO-", StringComparison.OrdinalIgnoreCase)
                        || s.Code.Contains("-F", StringComparison.OrdinalIgnoreCase))
                    && ctx.SeenStdStageCodes.Contains(s.Code));

            if (HasUnseenEx() || HasUnseenSpecial() || subTabs.Count >= 2)
            {
                List<(int X, int Y)> candidateTabs = [];
                if (subTabs.Count >= 2)
                {
                    candidateTabs.AddRange(subTabs.Skip(1));
                }

                var bgr = await Instances.AsstProxy.AsstGetFreshImageBgrDataAsync().ConfigureAwait(false);
                if (bgr is not null)
                {
                    try
                    {
                        var emblemPeaks = DetectBottomRightSubmapEmblemPeaks(bgr);
                        int tab1MaxX = expectedSubmaps >= 3 ? 1025 : 1090;
                        for (int pi = 0; pi < emblemPeaks.Count; pi++)
                        {
                            var peak = emblemPeaks[pi];
                            if (pi == 0 && peak.X < tab1MaxX)
                            {
                                continue;
                            }

                            if (candidateTabs.All(t => Math.Abs(t.X - peak.X) >= 58))
                            {
                                candidateTabs.Add(peak);
                            }
                        }
                    }
                    finally
                    {
                        ArrayPool<byte>.Shared.Return(bgr);
                    }
                }

                // 标准兜底坐标：覆盖 3 子区域纯图标活动（多索雷斯假日 1124/1205、理想城 1068/1185、火山旅梦 1085/1195、巴别塔/长夜临光 1075/1198）及 2 子区域图标活动
                var fallbackSlots = expectedSubmaps >= 3 ? _threeSubmapFallbackSlots : _twoSubmapFallbackSlots;
                foreach (var slot in fallbackSlots)
                {
                    if (candidateTabs.All(t => Math.Abs(t.X - slot.X) >= 44))
                    {
                        candidateTabs.Add(slot);
                    }
                }

                int subIdx = 2;
                foreach (var (tx, ty) in candidateTabs)
                {
                    if (!HasUnseenEx() && !HasUnseenSpecial() && subIdx > subTabs.Count)
                    {
                        break;
                    }

                    await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                    await TapAsync(tx, ty, 950, cancellationToken).ConfigureAwait(false);
                    await CloseStagePanelIfOpenAsync(cancellationToken).ConfigureAwait(false);
                    var probeNodes = await DetectVisibleStagesAsync(ctx, cancellationToken, detectBadges: false).ConfigureAwait(false);
                    if (probeNodes.Any(n => !ctx.SeenStdStageCodes.Contains(n.Code)))
                    {
                        await ScanCurrentSubmapAsync($"{ctx.DisplayTitle}#{subIdx}", ctx, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
                        subIdx++;
                    }
                }
            }

            DeduceLockedUnseenStages(selected, ctx);
            return;
        }

        LogInfo(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ScanSingleMap", ctx.DisplayTitle));
        bool okSingle = await ScanCurrentSubmapAsync(ctx.DisplayTitle, ctx, inEp10To14ToughEnv: false, cancellationToken).ConfigureAwait(false);
        if (okSingle)
        {
            DeduceLockedUnseenStages(selected, ctx);
        }
    }

    private async Task<bool> RunAllCollectionsAsync(CancellationToken cancellationToken)
    {
        LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.StartAllCollections"));
        if (!await NavigateToCollectionAsync(scrollToTop: true, cancellationToken).ConfigureAwait(false))
        {
            LogError(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.NavigateCollectionFailed"));
            return false;
        }

        HashSet<string> visitedSessionKeys = new(StringComparer.Ordinal);
        int scrollStep = 0;
        int viewGeneration = 0;
        int stagnantCollectionSwipes = 0;
        bool enteredSideStoryZone = false;
        byte[]? lastCollectionGray = null;
        const int MaxScrollSteps = 45;

        while (scrollStep < MaxScrollSteps)
        {
            cancellationToken.ThrowIfCancellationRequested();

            var (targetCard, eligibleCategoryCount) = await FindNextIncompleteCardAsync(
                scrollStep,
                viewGeneration,
                enteredSideStoryZone,
                visitedSessionKeys,
                cancellationToken).ConfigureAwait(false);

            if (_options.IncludeMainStory && !_options.IncludeSideStory && (enteredSideStoryZone || (scrollStep >= 2 && eligibleCategoryCount == 0)))
            {
                LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.AllCollectionsCompleted"));
                return true;
            }

            if (targetCard is { } selected)
            {
                stagnantCollectionSwipes = 0;
                visitedSessionKeys.Add(selected.BaseSlotKey);
                visitedSessionKeys.Add(selected.SlotKey);
                var beforeTapGray = lastCollectionGray ?? await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                lastCollectionGray = null;
                await TapAsync(selected.TapX, selected.TapY, 950, cancellationToken).ConfigureAwait(false);

                var intro = await EnterFromIntroPageAsync(selected, visitedSessionKeys, cancellationToken).ConfigureAwait(false);
                var matchedCol = intro.MatchedCol;
                if (matchedCol is { IsMainCategory: false })
                {
                    enteredSideStoryZone = true;
                }
                string rawTitle = intro.RawTitle;
                string displayTitle = matchedCol?.DisplayLabel
                    ?? (!string.IsNullOrWhiteSpace(rawTitle) ? rawTitle : selected.FallbackTitle);

                if (matchedCol is not null)
                {
                    visitedSessionKeys.Add($"col:{matchedCol.Id}");
                }
                else if (!string.IsNullOrWhiteSpace(rawTitle))
                {
                    visitedSessionKeys.Add(rawTitle);
                }

                var updatedCard = selected with {
                    CurStars = intro.CurStars,
                    MaxStars = intro.MaxStars,
                };

                if (intro.IsExcluded)
                {
                    LogWarning(LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ExcludedKeywordSkip", displayTitle));
                }
                else if (!intro.AlreadyVisited && intro.Entered)
                {
                    _currentScanningTitle = displayTitle;
                    EmitProgress();

                    LogMessage(LocalizationHelper.GetStringFormat(
                        "Toolbox.MiniGame.OriginiteHunter.Log.FoundIncompleteCollection",
                        displayTitle,
                        updatedCard.CurStars,
                        updatedCard.MaxStars));

                    var ctx = new CollectionScanContext(rawTitle, displayTitle, updatedCard.MaxStars, selected.IsFiveColCard, matchedCol);
                    await ScanOpenCollectionAsync(updatedCard, ctx, cancellationToken).ConfigureAwait(false);

                    if (ctx.SyncedCurStars.HasValue && ctx.SyncedMaxStars.HasValue)
                    {
                        updatedCard = updatedCard with {
                            CurStars = ctx.SyncedCurStars.Value,
                            MaxStars = ctx.SyncedMaxStars.Value,
                        };
                    }

                    if (ctx.LockedCollection is not null)
                    {
                        visitedSessionKeys.Add($"col:{ctx.LockedCollection.Id}");
                    }

                    int finalMaxStars = ctx.LockedCollection is { CatalogMaxStars: > 1 }
                        && ctx.LockedCollection.CatalogMaxStars < updatedCard.MaxStars
                        && updatedCard.CurStars <= ctx.LockedCollection.CatalogMaxStars
                            ? ctx.LockedCollection.CatalogMaxStars
                            : updatedCard.MaxStars;

                    _collectionRecords.Add(new CollectionProgressRecord(
                        Meta: ctx.LockedCollection,
                        DisplayTitle: ctx.DisplayTitle,
                        IsMainCategory: ctx.LockedCollection?.IsMainCategory ?? selected.IsFiveColCard,
                        CurStars: updatedCard.CurStars,
                        MaxStars: finalMaxStars,
                        Items: [.. ctx.Items]));
                }

                if (!await ReturnToCollectionAtStepAsync(scrollStep, cancellationToken).ConfigureAwait(false))
                {
                    LogError(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.NavigateCollectionFailed"));
                    return false;
                }

                // 退出底部行章节/活动时，游戏会自动上滚乐章收录以居中刚访问的卡片；检测到视图位移后递增 viewGeneration 防止新滚入行与上一屏行坐标槽位冲突漏扫
                var afterReturnGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
                lastCollectionGray = afterReturnGray;
                if (ComputeMeanGrayAbsDiff(beforeTapGray, afterReturnGray, 95, 670) >= 4.2)
                {
                    viewGeneration++;
                }

                continue;
            }

            var prevGray = lastCollectionGray ?? await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            await RunActionTaskAsync("SwipeCollectionDown", cancellationToken).ConfigureAwait(false);
            var nextGray = await CaptureGrayFrameAsync(cancellationToken).ConfigureAwait(false);
            lastCollectionGray = nextGray;
            if (ComputeMeanGrayAbsDiff(prevGray, nextGray, 90, 680) < 1.8)
            {
                stagnantCollectionSwipes++;
                if (stagnantCollectionSwipes >= 2)
                {
                    LogInfo(LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.AllCollectionsCompleted"));
                    return true;
                }

                await Task.Delay(350, cancellationToken).ConfigureAwait(false);
                continue;
            }

            stagnantCollectionSwipes = 0;
            scrollStep++;
            viewGeneration++;
        }

        return true;
    }

    private enum HexBadgeState
    {
        Uncleared,
        BlueNormal3Star,
        SilverBothCleared,
    }

    public readonly record struct ProgressSnapshot(
        string CurrentCollection,
        int UnclaimedTotal,
        int DirectUnclaimed,
        int LockedUnclaimed);

    public sealed record RunOptions
    {
        public bool IncludeMainStory { get; init; } = true;

        public bool IncludeSideStory { get; init; } = true;

        public string SummaryFilePath { get; init; } = string.Empty;

        public string ReportFilePath { get; init; } = string.Empty;
    }

    private readonly record struct IntroEnterResult(
        bool Entered,
        bool AlreadyVisited,
        bool IsExcluded,
        string RawTitle,
        OriginiteStageCatalog.CollectionMeta? MatchedCol,
        int CurStars,
        int MaxStars);

    private readonly record struct ProbeHit(string Task, string Text, int X, int Y, int W, int H, double Score)
    {
        public int Cx => X + (W / 2);

        public int Cy => Y + (H / 2);
    }

    private readonly record struct DetectedStagePill(
        string TaskName,
        int LeftX,
        int BodyTopY,
        int TapX,
        int TapY,
        int BadgeCx,
        int BadgeCy);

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
        OriginiteStageCatalog.StageMeta Meta,
        int TapX,
        int TapY,
        HexBadgeState Badge);

    private readonly record struct StagePanelStatus(
        bool Opened,
        bool Normal3Star,
        bool RaidCleared,
        int EarnedStars);

    private sealed record UnclaimedStageItem(
        string CollectionTitle,
        string Code,
        string StageName,
        string ModeKey,
        string ModeDisplay,
        string UnlockMethod,
        int OriginiteCount,
        bool IsRaidMode,
        bool IsLocked);

    private sealed record CollectionProgressRecord(
        OriginiteStageCatalog.CollectionMeta? Meta,
        string DisplayTitle,
        bool IsMainCategory,
        int CurStars,
        int MaxStars,
        IReadOnlyList<UnclaimedStageItem> Items);

    private sealed class CollectionScanContext(
        string rawTitle,
        string displayTitle,
        int hintMaxStars,
        bool hintIsMain,
        OriginiteStageCatalog.CollectionMeta? lockedCollection)
    {
        private readonly HashSet<string> _itemKeys = new(StringComparer.OrdinalIgnoreCase);

        public string RawTitle { get; } = rawTitle;

        public string DisplayTitle { get; private set; } = displayTitle;

        public int HintMaxStars { get; } = hintMaxStars;

        public bool HintIsMain { get; } = hintIsMain;

        public int? SyncedCurStars { get; set; }

        public int? SyncedMaxStars { get; set; }

        public OriginiteStageCatalog.CollectionMeta? LockedCollection { get; private set; } = lockedCollection;

        public string? LastGroupKey { get; set; }

        public HashSet<string> SeenStdStageCodes { get; } = new(StringComparer.OrdinalIgnoreCase);

        public HashSet<string> SeenToughStageCodes { get; } = new(StringComparer.OrdinalIgnoreCase);

        public Dictionary<string, int> MissingNormalStarsByCode { get; } = new(StringComparer.OrdinalIgnoreCase);

        public Dictionary<string, int> MissingExtraStarsByCode { get; } = new(StringComparer.OrdinalIgnoreCase);

        public List<UnclaimedStageItem> Items { get; } = [];

        public void BindCollection(OriginiteStageCatalog.CollectionMeta col)
        {
            LockedCollection = col;
            DisplayTitle = col.DisplayLabel;
        }

        public bool TryAddItem(UnclaimedStageItem item)
        {
            string key = $"{item.Code}:{(item.IsRaidMode ? "extra" : "normal")}";
            if (!_itemKeys.Add(key))
            {
                return false;
            }

            Items.Add(item);
            return true;
        }

        public void RemoveItemAt(int index)
        {
            var item = Items[index];
            string key = $"{item.Code}:{(item.IsRaidMode ? "extra" : "normal")}";
            _itemKeys.Remove(key);
            Items.RemoveAt(index);
        }
    }
}
