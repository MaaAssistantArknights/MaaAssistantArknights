// <copyright file="FightTaskUserControlModel.Callback.cs" company="MaaAssistantArknights">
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
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using Newtonsoft.Json.Linq;
using static MaaWpfGui.Helper.Instances.Data;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public partial class FightTaskUserControlModel
{
    private static async Task SearchReopenCopilotAsync(AsstSubTaskMsg msg, string stage, string requestId)
    {
        var queue = Instances.TaskQueueViewModel;
        var filename = string.Empty;
        try
        {
            queue.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenSearching") + " " + stage, UiLogColor.Info);
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(24));
            if (msg.Details?["own_opers"] is JArray roster)
            {
                var match = await ReopenCopilotSearch.FindAsync(stage, roster, msg.Details.Value<bool>("use_support"), timeout.Token,
                    msg.Details["exclude_filenames"]?.ToObject<string[]>());
                if (match != null && !Instance._runningState.Idle && !Instance._runningState.GetStopping())
                {
                    filename = match.Filename;
                    var support = match.Support == null ? string.Empty : $" · {LocalizationHelper.GetString("Copilot.SupportUnitUsage")} {match.Support}";
                    queue.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenCopilotReady") + $" {stage} · prts://{match.Id}{support}", UiLogColor.Info);
                }
            }
        }
        catch (Exception e)
        {
            Serilog.Log.Warning(e, "Failed to select a rerun script for {Stage}", stage);
            queue.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenSearchFailed") + " " + stage, UiLogColor.Warning);
        }

        if (!Instance._runningState.Idle && !Instance._runningState.GetStopping())
        {
            Instances.AsstProxy.AsstSetTaskParamsEncoded(msg.TaskId, new JObject {
                ["reopen_search_result"] = new JObject { ["stage_code"] = stage, ["request_id"] = requestId, ["filename"] = filename },
            });
        }
    }

    private static void ProcSubTaskMsg(AsstMsg type, AsstSubTaskMsg? msg)
    {
        if (type != AsstMsg.SubTaskExtraInfo || msg is null)
        {
            return;
        }

        switch (msg.What)
        {
            case "ReopenMissionScanned":
                if (Instance.GetConfigByTaskId<FightTask>(msg.TaskId) is { AutoReopen: true } scanned)
                {
                    scanned.ReopenCompleted = msg.Details?["completed"]?.ToObject<string[]>()?.ToList() ?? [];
                    Instance.NotifyOfPropertyChange(nameof(ReopenSummary));
                    var unknown = msg.Details?["unknown"]?.ToObject<string[]>() ?? [];
                    if (unknown.Length > 0)
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenMissionUnknown") + " " + string.Join(", ", unknown), UiLogColor.Warning);
                    }

                    var pending = msg.Details?["pending"]?.ToObject<string[]>() ?? [];
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenMissionScanned") + $" {pending.Length}  " + string.Join(", ", pending), UiLogColor.Info);
                }

                break;

            case "ReopenStageCompleted":
                if (msg.Details?["stage_code"]?.ToString() is { Length: > 0 } code &&
                    Instance.GetConfigByTaskId<FightTask>(msg.TaskId) is { AutoReopen: true } fight &&
                    !fight.ReopenCompleted.Contains(code))
                {
                    fight.ReopenCompleted = [.. fight.ReopenCompleted, code];
                    Instance.NotifyOfPropertyChange(nameof(ReopenSummary));
                    Instances.TaskQueueViewModel.AddLog($"{LocalizationHelper.GetString("Asst.Fight.StageQueue")} {code} - 3 ★", UiLogColor.Info);
                }

                break;

            case "ReopenProxyRetry":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenProxyRetry") + $" {msg.Details?["stage_code"]}", UiLogColor.Info);
                break;

            case "ReopenCopilotRequest":
                if (msg.Details?["stage_code"]?.ToString() is { Length: > 0 } stage &&
                    msg.Details["request_id"]?.ToString() is { Length: > 0 } requestId)
                {
                    _ = SearchReopenCopilotAsync(msg, stage, requestId);
                }

                break;

            case "ReopenCopilotStart":
                var attempt = msg.Details?.Value<int>("attempt") ?? 0;
                var limit = msg.Details?.Value<int>("limit") ?? 0;
                var count = limit > 1 && attempt > 0 ? $" ({attempt}/{limit})" : string.Empty;
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.ReopenCopilotStart") + $" {msg.Details?["stage_code"]}" + count, UiLogColor.Info);
                break;

            case "ReopenFormationRetry":
            case "ReopenFormationSkipped":
            case "ReopenDefeatSkipped":
            case "ReopenRosterEmpty":
            case "ReopenCopilotFailed":
            case "ReopenNoProxy":
            case "ReopenSanityShort":
            case "ReopenMissionFailed":
            case "ReopenEXEntryMissing":
            case "ReopenBattleFailed":
            case "StageQueueStageNotFound":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString($"Asst.Fight.{msg.What}") + $" {msg.Details?["stage_code"]}", UiLogColor.Warning);
                break;

            case "UseMedicine":
                var report = msg.Details?.ToObject<MedicineUsingInfo>();
                if (report is null)
                {
                    break;
                }

                string medicineLog;
                if (!report.IsExpiring)
                {
                    MedicineUsedTimes += report.Count;
                    medicineLog = LocalizationHelper.GetString("Asst.Fight.MedicineUsed") + $" {MedicineUsedTimes}(+{report.Count})";
                }
                else
                {
                    ExpiringMedicineUsedTimes += report.Count;
                    var item = Instances.TaskQueueViewModel.TaskItemViewModels.FirstOrDefault(i => i.TaskIds.Contains(msg.TaskId));
                    var expireOut = "--";
                    if (item is not null && item.Index >= 0 && item.Index < ConfigFactory.CurrentConfig.TaskQueue.Count)
                    {
                        expireOut = ConfigFactory.CurrentConfig.TaskQueue[item.Index] switch {
                            FightTask fightTask => $"{GetMedicineExpireDays(fightTask)}",
                            DepotMaintainTask depotTask => $"{DepotMaintainTaskUserControlModel.GetMedicineExpireDays(depotTask)}",
                            _ => expireOut,
                        };
                    }
                    medicineLog = LocalizationHelper.GetStringFormat("Asst.Fight.ExpiringMedicineUsed", expireOut) + $" {ExpiringMedicineUsedTimes}(+{report.Count})";
                    AchievementTrackerHelper.Instance.SetProgress(AchievementIds.SanityExpire, ExpiringMedicineUsedTimes);
                }

                AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.SanitySaverGroup, report.Count);
                if (report.Medicines?.Count > 0)
                {
                    var list = report.Medicines?.Select(i => LocalizationHelper.GetStringFormat("Asst.Fight.MedicineInfo", i.Use, i.Inventory)).ToList();
                    medicineLog += "\n" + string.Join("\n", list ?? []);
                }
                Instances.TaskQueueViewModel.AddLog(medicineLog, UiLogColor.Info);
                break;

            case "FightTimes":
                {
                    FightReport = null;
                    if ((msg.Details?.Children())?.Any() is true)
                    {
                        FightReport = msg.Details.ToObject<FightTimes>()!;
                        if (FightReport.TimesFinished > 0)
                        {
                            AchievementTrackerHelper.Instance.SetProgress(AchievementIds.OverLimitAgent, FightReport.TimesFinished);
                        }

                        var task = Instance.GetConfigByTaskId<FightTask>(msg.TaskId);
                        if (task is { AutoReopen: false } && task.EnableTimesLimit != false && FightReport.IsFinished && FightReport.TimesFinished < task.TimesLimit)
                        {
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Fight.TimesUnused", FightReport.TimesFinished, FightReport.Series, FightReport.TimesFinished + FightReport.Series, task.TimesLimit), UiLogColor.Warning);
                        }
                    }

                    break;
                }
        }
    }
}
