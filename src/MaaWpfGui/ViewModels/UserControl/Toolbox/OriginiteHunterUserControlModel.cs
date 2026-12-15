// <copyright file="OriginiteHunterUserControlModel.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.Settings;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Services;
using MaaWpfGui.States;
using MaaWpfGui.ViewModels.UI;
using Microsoft.Win32;
using Newtonsoft.Json.Linq;
using Serilog;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Toolbox;

/// <summary>
/// 牛杂 ｢源石巡检报告｣ 设置与异步运行控制。
/// </summary>
public class OriginiteHunterUserControlModel : PropertyChangedBase
{
    private static readonly ILogger _logger = Log.ForContext<OriginiteHunterUserControlModel>();
    private static readonly UTF8Encoding _utf8NoBom = new(false);

    private CancellationTokenSource? _runCts;

    static OriginiteHunterUserControlModel()
    {
        Instance = new();
        LocalizationHelper.LanguageChanged += Instance.RefreshLocalization;
        RunningState.Instance.StateChanged += (__, e) => {
            if (e.NewState.Stopping && Instance.IsRunning)
            {
                Instance.RequestStopHunter();
            }
        };
    }

    private OriginiteHunterUserControlModel()
    {
        RefreshProgressSummary();
    }

    public static OriginiteHunterUserControlModel Instance { get; }

    public static string DefaultSummaryFilePath => Path.Combine(PathsHelper.DataDir, $"{JsonDataKey.OriginiteHunterData}.json");

    public static string DefaultReportFilePath => Path.Combine(PathsHelper.DataDir, "OriginiteHunterReport.md");

    private static OriginiteHunter HunterConfig => ConfigFactory.CurrentConfig.Toolbox.MiniGame.OriginiteHunter;

    public bool IsRunning { get => field; private set => SetAndNotify(ref field, value); }

    public bool HasReportFile { get => field; private set => SetAndNotify(ref field, value); }

    public string ProgressSummaryText { get => field; private set => SetAndNotify(ref field, value); } = string.Empty;

    public bool IncludeMainStory
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.IncludeMainStory = value;
        }
    } = HunterConfig.IncludeMainStory;

    public bool IncludeSideStory
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.IncludeSideStory = value;
        }
    } = HunterConfig.IncludeSideStory;

    public void RefreshLocalization()
    {
        RefreshProgressSummary();
    }

    public void RefreshProgressSummary()
    {
        HasReportFile = File.Exists(DefaultReportFilePath);
        if (!File.Exists(DefaultSummaryFilePath))
        {
            ProgressSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Progress.Empty");
            return;
        }

        try
        {
            var data = JObject.Parse(File.ReadAllText(DefaultSummaryFilePath, Encoding.UTF8));
            if (data["unlocked_unclaimed_originite"] is null)
            {
                ProgressSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Progress.Empty");
                return;
            }

            bool completed = data["scan_completed"]?.Value<bool>() ?? false;
            int unclaimed = data["unlocked_unclaimed_originite"]?.Value<int>() ?? 0;
            if (completed)
            {
                int totalOp = data["total_catalog_originite"]?.Value<int>() ?? 0;
                int claimedOp = data["estimated_claimed_originite"]?.Value<int>() ?? 0;
                int fullCols = data["full_star_collections"]?.Value<int>() ?? 0;
                int totalCols = data["total_collections"]?.Value<int>() ?? 0;
                ProgressSummaryText = LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Progress.Summary",
                    totalOp,
                    claimedOp,
                    unclaimed,
                    fullCols,
                    totalCols);
            }
            else
            {
                int directOp = data["direct_unclaimed_originite"]?.Value<int>() ?? 0;
                int lockedOp = data["locked_unclaimed_originite"]?.Value<int>() ?? 0;
                ProgressSummaryText = LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Progress.PartialSummary",
                    unclaimed,
                    directOp,
                    lockedOp);
            }
        }
        catch
        {
            ProgressSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Progress.ReadError");
        }
    }

    [UsedImplicitly]
    public void ExportMarkdownReport()
    {
        if (!File.Exists(DefaultReportFilePath))
        {
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.NoReportYet"),
                UiLogColor.Warning);
            return;
        }

        try
        {
            var dialog = new SaveFileDialog {
                FileName = $"OriginiteReport_{DateTime.Now:yyyyMMdd_HHmmss}.md",
                Filter = "Markdown (*.md)|*.md",
                DefaultExt = ".md",
            };
            if (dialog.ShowDialog() != true)
            {
                return;
            }

            string content = File.ReadAllText(DefaultReportFilePath, Encoding.UTF8);
            File.WriteAllText(dialog.FileName, content, _utf8NoBom);
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.ExportSuccess", dialog.FileName),
                UiLogColor.Success);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to export OriginiteHunter markdown report");
            Instances.TaskQueueViewModel.AddLog(ex.Message, UiLogColor.Error);
        }
    }

    public void RequestStopHunter()
    {
        try
        {
            _runCts?.Cancel();
        }
        catch
        {
            // ignored
        }
    }

    public async Task StartHunterAsync()
    {
        if (IsRunning || !RunningState.Instance.GetIdle())
        {
            return;
        }

        if (SettingsViewModel.GameSettings.ClientType is not (ClientType.Official or ClientType.Bilibili))
        {
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetString("Common.NotAdapted"),
                UiLogColor.Warning);
            return;
        }

        if (!IncludeMainStory && !IncludeSideStory)
        {
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetString("TaskQueue.UnselectedTask"),
                UiLogColor.Warning);
            return;
        }

        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            Instances.TaskQueueViewModel.AddLog(reason, UiLogColor.Error);
            return;
        }

        Instances.TaskQueueViewModel.ClearLog();
        RunningState.Instance.BeginRun(RunOwner.MiniGame);
        Instances.TaskQueueViewModel.Running = true;
        IsRunning = true;

        using var cts = new CancellationTokenSource();
        _runCts = cts;

        try
        {
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.Starting"),
                UiLogColor.Info);

            var runOptions = new OriginiteHunterService.RunOptions {
                IncludeMainStory = IncludeMainStory,
                IncludeSideStory = IncludeSideStory,
                SummaryFilePath = DefaultSummaryFilePath,
                ReportFilePath = DefaultReportFilePath,
            };

            await Task.Run(
                () => Instances.OriginiteHunterService.RunAsync(runOptions, OnServiceProgress, cts.Token),
                cts.Token).ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
            _logger.Information("OriginiteHunter stopped by user cancellation");
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "OriginiteHunter execution failed");
            Instances.TaskQueueViewModel.AddLog(ex.Message, UiLogColor.Error);
        }
        finally
        {
            _runCts = null;
            await Execute.OnUIThreadAsync(() => {
                IsRunning = false;
                Instances.TaskQueueViewModel.Running = false;
                RefreshProgressSummary();
                Instances.TaskQueueViewModel.SetStopped();
            });
        }
    }

    private void OnServiceProgress(OriginiteHunterService.ProgressSnapshot snap)
    {
        Execute.OnUIThread(() => {
            ProgressSummaryText = LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Progress.LiveScan",
                snap.CurrentCollection,
                snap.UnclaimedTotal,
                snap.DirectUnclaimed,
                snap.LockedUnclaimed);
        });
    }
}
