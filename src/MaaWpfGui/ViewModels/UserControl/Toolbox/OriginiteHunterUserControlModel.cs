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
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.Settings;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Services;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.UI;
using Microsoft.Win32;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Serilog;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Toolbox;

/// <summary>
/// 牛杂 ｢源石自动巡检作战｣ 设置与异步运行控制。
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
        PropertyDependsOnUtility.InitializePropertyDependencies(Instance);
        OperBoxAssistHelper.StateChanged += Instance.RefreshOperBoxSummary;
        RunningState.Instance.StateChanged += (__, e) => {
            if (e.NewState.Stopping && Instance.IsRunning)
            {
                Instance.RequestStopHunter();
            }
        };
    }

    private OriginiteHunterUserControlModel()
    {
        MigrateLegacyProgressIfNeeded();
        RefreshOperBoxSummary();
        RefreshProgressSummary();
    }

    public static OriginiteHunterUserControlModel Instance { get; }

    public static string DefaultProgressFilePath => Path.Combine(PathsHelper.DataDir, $"{JsonDataKey.OriginiteHunterData}.json");

    public static string DefaultBackupsDirectory => Path.Combine(PathsHelper.DataDir, "OriginiteHunterBackups");

    private static OriginiteHunter HunterConfig => ConfigFactory.CurrentConfig.Toolbox.MiniGame.OriginiteHunter;

    public bool IsRunning { get => field; private set => SetAndNotify(ref field, value); }

    public string OperBoxSummaryText { get => field; private set => SetAndNotify(ref field, value); } = string.Empty;

    public string ProgressSummaryText { get => field; private set => SetAndNotify(ref field, value); } = string.Empty;

    public LocalizedObservableList<int> ExecutionModeList { get; } = new(
        (0, "Toolbox.MiniGame.OriginiteHunter.ExecutionMode.DirectCombat"),
        (1, "Toolbox.MiniGame.OriginiteHunter.ExecutionMode.ScanOnly"));

    public LocalizedObservableList<int> BoxMatchModeList { get; } = new(
        (0, "Toolbox.MiniGame.OriginiteHunter.BoxMatchMode.SmartBorrowOne"),
        (1, "Toolbox.MiniGame.OriginiteHunter.BoxMatchMode.OwnedOnly"),
        (2, "Toolbox.MiniGame.OriginiteHunter.BoxMatchMode.RelaxedLevel"),
        (3, "Toolbox.MiniGame.OriginiteHunter.BoxMatchMode.IgnoreBox"));

    public LocalizedObservableList<int> SanityStrategyList { get; } = new(
        (0, "Toolbox.MiniGame.OriginiteHunter.SanityStrategy.NaturalOnly"),
        (1, "Toolbox.MiniGame.OriginiteHunter.SanityStrategy.PotionOnly"));

    public int ExecutionMode
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.ExecutionMode = value;
        }
    } = HunterConfig.ExecutionMode == 0 ? 0 : 1;

    [PropertyDependsOn(nameof(ExecutionMode))]
    public bool IsDirectCombatMode => ExecutionMode == 0;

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

    public bool IncludeCurrentEvent
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.IncludeCurrentEvent = value;
        }
    } = HunterConfig.IncludeCurrentEvent;

    public bool CheckNormal3Star
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.CheckNormal3Star = value;
        }
    } = HunterConfig.CheckNormal3Star;

    public bool CheckRaidMode
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.CheckRaidMode = value;
        }
    } = HunterConfig.CheckRaidMode;

    public int BoxMatchMode
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.BoxMatchMode = value;
        }
    } = HunterConfig.BoxMatchMode;

    public int SanityStrategy
    {
        get;
        set {
            SetAndNotify(ref field, value);
            HunterConfig.SanityStrategy = value;
        }
    } = Math.Clamp(HunterConfig.SanityStrategy, 0, 1);

    public void RefreshOperBoxSummary()
    {
        try
        {
            var path = OperBoxAssistHelper.OperBoxDataJsonPath;
            if (!File.Exists(path))
            {
                OperBoxSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.OperBox.Missing");
                return;
            }

            var json = JObject.Parse(File.ReadAllText(path, Encoding.UTF8));
            int ownedCount = (json["own_opers"] as JArray)?.Count(op => op["own"]?.Value<bool>() == true) ?? 0;
            OperBoxSummaryText = ownedCount > 0
                ? LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.OperBox.Ready", ownedCount)
                : LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.OperBox.Empty");
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to read OperBoxData.json summary");
            OperBoxSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.OperBox.ReadError");
        }
    }

    public void RefreshProgressSummary()
    {
        try
        {
            if (!File.Exists(DefaultProgressFilePath))
            {
                ProgressSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Progress.Empty");
                return;
            }

            var json = JObject.Parse(File.ReadAllText(DefaultProgressFilePath, Encoding.UTF8));
            int earned = json["originite_earned"]?.Value<int>() ?? 0;
            int normalDone = (json["claimed_normal"] as JArray)?.Count ?? 0;
            int raidDone = (json["claimed_raid"] as JArray)?.Count ?? 0;
            ProgressSummaryText = LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Progress.Summary",
                earned,
                normalDone,
                raidDone);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to read OriginiteHunter progress summary");
            ProgressSummaryText = LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Progress.ReadError");
        }
    }

    [UsedImplicitly]
    public void BackupProgressCache()
    {
        try
        {
            Directory.CreateDirectory(DefaultBackupsDirectory);
            var dialog = new SaveFileDialog {
                InitialDirectory = DefaultBackupsDirectory,
                FileName = $"OriginiteHunterData_backup_{DateTime.Now:yyyyMMdd_HHmmss}.json",
                Filter = "JSON (*.json)|*.json",
                DefaultExt = ".json",
            };
            if (dialog.ShowDialog() != true)
            {
                return;
            }

            string content;
            if (File.Exists(DefaultProgressFilePath))
            {
                content = File.ReadAllText(DefaultProgressFilePath, Encoding.UTF8);
            }
            else
            {
                var emptyObj = new JObject {
                    ["updated_at"] = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"),
                    ["originite_earned"] = 0,
                    ["last_scroll_step"] = 0,
                    ["last_collection"] = string.Empty,
                    ["claimed_normal"] = new JArray(),
                    ["claimed_raid"] = new JArray(),
                    ["completed_collections"] = new JArray(),
                    ["crystal_locked_collections"] = new JArray(),
                    ["verified_snapshots"] = new JObject(),
                    ["failed_jobs"] = new JObject(),
                    ["history"] = new JArray(),
                };
                content = emptyObj.ToString(Formatting.Indented);
            }

            File.WriteAllText(dialog.FileName, content, _utf8NoBom);
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.BackupSuccess", dialog.FileName),
                UiLogColor.Success);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to backup OriginiteHunter progress");
            Instances.TaskQueueViewModel.AddLog(ex.Message, UiLogColor.Error);
        }
    }

    [UsedImplicitly]
    public void LoadProgressCache()
    {
        if (IsRunning)
        {
            return;
        }

        try
        {
            Directory.CreateDirectory(DefaultBackupsDirectory);
            var dialog = new OpenFileDialog {
                InitialDirectory = DefaultBackupsDirectory,
                Filter = "JSON (*.json)|*.json",
                CheckFileExists = true,
                Multiselect = false,
            };
            if (dialog.ShowDialog() != true)
            {
                return;
            }

            var rawText = File.ReadAllText(dialog.FileName, Encoding.UTF8);
            JObject parsed;
            try
            {
                parsed = JObject.Parse(rawText);
            }
            catch
            {
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.LoadInvalidJson", dialog.FileName),
                    UiLogColor.Error);
                return;
            }

            if (parsed["claimed_normal"] is null && parsed["claimed_raid"] is null && parsed["originite_earned"] is null)
            {
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.LoadInvalidJson", dialog.FileName),
                    UiLogColor.Error);
                return;
            }

            if (!string.Equals(Path.GetFullPath(dialog.FileName), Path.GetFullPath(DefaultProgressFilePath), StringComparison.OrdinalIgnoreCase))
            {
                if (AutoBackupCurrentProgress("before_load") is { } autoBak)
                {
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.AutoBackupBeforeOverwrite", autoBak),
                        UiLogColor.Info);
                }

                Directory.CreateDirectory(PathsHelper.DataDir);
                File.WriteAllText(DefaultProgressFilePath, parsed.ToString(Formatting.Indented), _utf8NoBom);
            }

            int earned = parsed["originite_earned"]?.Value<int>() ?? 0;
            int normalCount = (parsed["claimed_normal"] as JArray)?.Count ?? 0;
            int raidCount = (parsed["claimed_raid"] as JArray)?.Count ?? 0;
            RefreshProgressSummary();
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetStringFormat(
                    "Toolbox.MiniGame.OriginiteHunter.Log.LoadSuccess",
                    dialog.FileName,
                    earned,
                    normalCount,
                    raidCount),
                UiLogColor.Success);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to load OriginiteHunter progress");
            Instances.TaskQueueViewModel.AddLog(ex.Message, UiLogColor.Error);
        }
    }

    [UsedImplicitly]
    public void ResetProgressCache()
    {
        if (IsRunning)
        {
            return;
        }

        var result = MessageBoxHelper.Show(
            LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.ResetProgress.ConfirmPrompt"),
            LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.ResetProgress.ConfirmTitle"),
            MessageBoxButton.YesNo,
            MessageBoxImage.Question);
        if (result != MessageBoxResult.Yes)
        {
            return;
        }

        try
        {
            if (AutoBackupCurrentProgress("before_reset") is { } autoBak)
            {
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("Toolbox.MiniGame.OriginiteHunter.Log.AutoBackupBeforeOverwrite", autoBak),
                    UiLogColor.Info);
            }

            if (File.Exists(DefaultProgressFilePath))
            {
                File.Delete(DefaultProgressFilePath);
            }

            RefreshProgressSummary();
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.ResetProgress.Done"),
                UiLogColor.Info);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to reset OriginiteHunter progress");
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

        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            Instances.TaskQueueViewModel.AddLog(reason, UiLogColor.Error);
            return;
        }

        RefreshOperBoxSummary();
        Instances.TaskQueueViewModel.ClearLog();
        RunningState.Instance.BeginRun(RunOwner.MiniGame);
        IsRunning = true;

        using var cts = new CancellationTokenSource();
        _runCts = cts;

        try
        {
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetString("Toolbox.MiniGame.OriginiteHunter.Log.Starting"),
                UiLogColor.Info);

            var runOptions = BuildRunOptions();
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
                RefreshProgressSummary();
                RefreshOperBoxSummary();
                Instances.TaskQueueViewModel.SetStopped();
            });
        }
    }

    private static void MigrateLegacyProgressIfNeeded()
    {
        try
        {
            if (File.Exists(DefaultProgressFilePath))
            {
                return;
            }

            var legacyPath = Path.Combine(PathsHelper.BaseDir, "auto_originite", "progress.json");
            if (!File.Exists(legacyPath))
            {
                return;
            }

            Directory.CreateDirectory(PathsHelper.DataDir);
            File.Copy(legacyPath, DefaultProgressFilePath, overwrite: false);
            _logger.Information("Migrated OriginiteHunter progress from {LegacyPath} to {DefaultPath}", legacyPath, DefaultProgressFilePath);
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Skipped legacy OriginiteHunter progress migration");
        }
    }

    private static string? AutoBackupCurrentProgress(string tag)
    {
        try
        {
            if (!File.Exists(DefaultProgressFilePath))
            {
                return null;
            }

            Directory.CreateDirectory(DefaultBackupsDirectory);
            var bakPath = Path.Combine(DefaultBackupsDirectory, $"OriginiteHunterData_auto_{tag}_{DateTime.Now:yyyyMMdd_HHmmss}.json");
            File.Copy(DefaultProgressFilePath, bakPath, overwrite: true);
            return bakPath;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to create auto-backup for OriginiteHunter progress");
            return null;
        }
    }

    private void OnServiceProgress(OriginiteHunterService.ProgressSnapshot snap)
    {
        Execute.OnUIThread(() => {
            ProgressSummaryText = LocalizationHelper.GetStringFormat(
                "Toolbox.MiniGame.OriginiteHunter.Progress.LiveCombat",
                snap.EarnedSession,
                snap.EarnedTotal,
                snap.ClaimedNormalCount,
                snap.ClaimedRaidCount);
        });
    }

    private OriginiteHunterService.RunOptions BuildRunOptions()
    {
        var copilotVm = Instances.CopilotViewModel;
        int effectiveFormation = copilotVm.UseFormation ? Math.Clamp(copilotVm.FormationIndex, 1, 4) : 0;
        string operBoxAssistPath = OperBoxAssistHelper.CheckData().Usable
            ? OperBoxAssistHelper.OperBoxDataJsonPath
            : string.Empty;

        return new OriginiteHunterService.RunOptions {
            ExecutionMode = ExecutionMode,
            IncludeMainStory = IncludeMainStory,
            IncludeSideStory = IncludeSideStory,
            IncludeCurrentEvent = IncludeCurrentEvent,
            CheckNormal3Star = CheckNormal3Star,
            CheckRaidMode = CheckRaidMode,
            BoxMatchMode = BoxMatchMode,
            SanityStrategy = SanityStrategy,
            FormationIndex = effectiveFormation,
            AddTrust = copilotVm.AddTrust,
            OperBoxDataPath = operBoxAssistPath,
            ProgressFilePath = DefaultProgressFilePath,
        };
    }

    private void RefreshLocalization()
    {
        ExecutionModeList.RefreshLocalization();
        BoxMatchModeList.RefreshLocalization();
        SanityStrategyList.RefreshLocalization();
        RefreshOperBoxSummary();
        RefreshProgressSummary();
    }
}
