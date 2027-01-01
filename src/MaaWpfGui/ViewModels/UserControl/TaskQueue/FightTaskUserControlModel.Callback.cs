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
using System.Linq;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using static MaaWpfGui.Helper.Instances.Data;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public partial class FightTaskUserControlModel
{
    private static void ProcSubTaskMsg(AsstMsg type, AsstSubTaskMsg? msg)
    {
        if (type != AsstMsg.SubTaskExtraInfo || msg is null)
        {
            return;
        }

        switch (msg.What)
        {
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
                        if (task is not null && task.EnableTimesLimit != false && FightReport.IsFinished && !FightReport.MinSeriesSkipped && FightReport.TimesFinished < task.TimesLimit)
                        {
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Fight.TimesUnused", FightReport.TimesFinished, FightReport.Series, FightReport.TimesFinished + FightReport.Series, task.TimesLimit), UiLogColor.Warning);
                        }

                        if (FightReport.MinSeriesSkipped)
                        {
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Fight.MinSeriesSkipped", FightReport.Series, FightReport.MinSeries), UiLogColor.Info);
                        }
                    }

                    break;
                }
        }
    }
}
