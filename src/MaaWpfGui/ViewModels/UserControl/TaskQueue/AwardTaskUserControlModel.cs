// <copyright file="AwardTaskUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Collections.Generic;
using System.Windows;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Constants;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.ViewModels.UserControl.TaskQueue;

public class AwardTaskUserControlModel : TaskSettingsViewModel, AwardTaskUserControlModel.ISerialize
{
    private const string GreenTicketStoreName = "TaskQueue.Award.MonthlyExchange.GreenTicketStore";
    private const string RedTicketStoreName = "TaskQueue.Award.MonthlyExchange.RedTicketStore";
    private const string YellowTicketStoreName = "TaskQueue.Award.MonthlyExchange.YellowTicketStore";

    static AwardTaskUserControlModel()
    {
        Instance = new();
        Instances.AsstProxy.AsstSubTaskMsgEvent += Instance.ProcSubTaskMsg;
    }

    public static AwardTaskUserControlModel Instance { get; }

    /// <summary>
    /// Gets or sets a value indicating whether receive award is enabled.
    /// </summary>
    public bool ReceiveAward
    {
        get => GetTaskConfig<AwardTask>().Award;
        set => SetTaskConfig<AwardTask>(t => t.Award == value, t => t.Award = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether receive mail is enabled.
    /// </summary>
    public bool ReceiveMail
    {
        get => GetTaskConfig<AwardTask>().Mail;
        set => SetTaskConfig<AwardTask>(t => t.Mail == value, t => t.Mail = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether receive mail is enabled.
    /// </summary>
    public bool ReceiveFreeGacha
    {
        get => GetTaskConfig<AwardTask>().FreeGacha;
        set {
            if (value)
            {
                var result = MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Gacha.Warning"),
                    LocalizationHelper.GetString("Common.Warning"),
                    MessageBoxButton.OKCancel,
                    MessageBoxImage.Warning,
                    ok: LocalizationHelper.GetString("Common.Confirm"),
                    cancel: LocalizationHelper.GetString("Common.Cancel"),
                    iconBrushKey: "DangerBrush",
                    defaultResult: MessageBoxResult.Cancel);
                if (result != MessageBoxResult.OK)
                {
                    return;
                }
            }

            SetTaskConfig<AwardTask>(t => t.FreeGacha == value, t => t.FreeGacha = value);
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether receive orundum is enabled.
    /// </summary>
    public bool ReceiveOrundum
    {
        get => GetTaskConfig<AwardTask>().Orundum;
        set => SetTaskConfig<AwardTask>(t => t.Orundum == value, t => t.Orundum = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether receive mining is enabled.
    /// </summary>
    public bool ReceiveMining
    {
        get => GetTaskConfig<AwardTask>().Mining;
        set => SetTaskConfig<AwardTask>(t => t.Mining == value, t => t.Mining = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to collect special access rewards.
    /// </summary>
    public bool ReceiveSpecialAccess
    {
        get => GetTaskConfig<AwardTask>().SpecialAccess;
        set => SetTaskConfig<AwardTask>(t => t.SpecialAccess == value, t => t.SpecialAccess = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to collect limited-time sign-in event rewards.
    /// </summary>
    public bool ReceiveSignInEvent
    {
        get => GetTaskConfig<AwardTask>().SignInEvent;
        set => SetTaskConfig<AwardTask>(t => t.SignInEvent == value, t => t.SignInEvent = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to exchange the green ticket store monthly.
    /// </summary>
    public bool GreenTicketStore
    {
        get => GetTaskConfig<AwardTask>().GreenTicketStore;
        set => SetTaskConfig<AwardTask>(t => t.GreenTicketStore == value, t => t.GreenTicketStore = value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether to buy everything on the first floor of the green ticket store.
    /// </summary>
    public bool GreenTicketFloor1
    {
        get => GetTaskConfig<AwardTask>().GreenTicketFloor1;
        set => SetTaskConfig<AwardTask>(t => t.GreenTicketFloor1 == value, t => SetGreenTicketTarget(t, () => t.GreenTicketFloor1 = value));
    }

    /// <summary>
    /// Gets or sets a value indicating whether to buy headhunting permits on the second floor of the green ticket store.
    /// </summary>
    public bool GreenTicketFloor2HeadhuntingPermit
    {
        get => GetTaskConfig<AwardTask>().GreenTicketFloor2HeadhuntingPermit;
        set => SetTaskConfig<AwardTask>(t => t.GreenTicketFloor2HeadhuntingPermit == value, t => SetGreenTicketTarget(t, () => t.GreenTicketFloor2HeadhuntingPermit = value));
    }

    /// <summary>
    /// Gets or sets a value indicating whether to buy recruitment permits on the second floor of the green ticket store.
    /// </summary>
    public bool GreenTicketFloor2RecruitmentPermit
    {
        get => GetTaskConfig<AwardTask>().GreenTicketFloor2RecruitmentPermit;
        set => SetTaskConfig<AwardTask>(t => t.GreenTicketFloor2RecruitmentPermit == value, t => SetGreenTicketTarget(t, () => t.GreenTicketFloor2RecruitmentPermit = value));
    }

    /// <summary>
    /// Gets or sets a value indicating whether to exchange the yellow ticket store monthly.
    /// </summary>
    public bool YellowTicketStore
    {
        get => GetTaskConfig<AwardTask>().YellowTicketStore;
        set {
            if (value && !YellowTicketStore)
            {
                var result = MessageBoxHelper.Show(
                    LocalizationHelper.GetString("TaskQueue.Award.YellowTicketStore.Warning"),
                    LocalizationHelper.GetString("Common.Warning"),
                    MessageBoxButton.OKCancel,
                    MessageBoxImage.Warning,
                    ok: LocalizationHelper.GetString("Common.Confirm"),
                    cancel: LocalizationHelper.GetString("Common.Cancel"),
                    iconBrushKey: "DangerBrush",
                    defaultResult: MessageBoxResult.Cancel);
                if (result != MessageBoxResult.OK)
                {
                    // Restore the checkbox after WPF finishes updating the binding source.
                    Application.Current.Dispatcher.InvokeAsync(() => NotifyOfPropertyChange(nameof(YellowTicketStore)));
                    return;
                }
            }

            SetTaskConfig<AwardTask>(t => t.YellowTicketStore == value, t => t.YellowTicketStore = value);
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether to buy headhunting permits in the yellow ticket store.
    /// </summary>
    public bool YellowTicketHeadhuntingPermit
    {
        get => GetTaskConfig<AwardTask>().YellowTicketHeadhuntingPermit;
        set => SetTaskConfig<AwardTask>(t => t.YellowTicketHeadhuntingPermit == value, t => SetYellowTicketTarget(t, () => t.YellowTicketHeadhuntingPermit = value));
    }

    /// <summary>
    /// Gets or sets a value indicating whether to buy module data blocks in the yellow ticket store.
    /// </summary>
    public bool YellowTicketModuleDataBlock
    {
        get => GetTaskConfig<AwardTask>().YellowTicketModuleDataBlock;
        set => SetTaskConfig<AwardTask>(t => t.YellowTicketModuleDataBlock == value, t => SetYellowTicketTarget(t, () => t.YellowTicketModuleDataBlock = value));
    }

    /// <summary>
    /// Gets or sets a value indicating whether to exchange module data blocks in the red ticket store monthly.
    /// </summary>
    public bool RedTicketStore
    {
        get => GetTaskConfig<AwardTask>().RedTicketStore;
        set => SetTaskConfig<AwardTask>(t => t.RedTicketStore == value, t => t.RedTicketStore = value);
    }

    // 修改绿票、黄票商店的购买目标后清除该商店的本月完成记录，使新增的目标在本月内也会被购买
    private static void SetGreenTicketTarget(AwardTask task, Action setValue)
    {
        setValue();
        task.GreenTicketStoreLastDate = DateTime.MinValue;
    }

    private static void SetYellowTicketTarget(AwardTask task, Action setValue)
    {
        setValue();
        task.YellowTicketStoreLastDate = DateTime.MinValue;
    }

    public override void RefreshUI(BaseTask baseTask)
    {
        if (baseTask is AwardTask)
        {
            Refresh();
        }
    }

    private void ProcSubTaskMsg(AsstMsg msg, AsstSubTaskMsg? details)
    {
        if (msg != AsstMsg.SubTaskCompleted || details is not { TaskChain: "Award", SubTask: "ProcessTask" })
        {
            return;
        }

        switch (details.Details?["task"]?.ToString())
        {
            case "MonthlyGreenTicketCompleted":
                GetConfigByTaskId<AwardTask>(details.TaskId)?.GreenTicketStoreLastDate = DateTime.UtcNow.ToYjDate();
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Completed", GreenTicketStoreName, UiLogColor.Success);
                break;

            case "MonthlyYellowTicketCompleted":
                GetConfigByTaskId<AwardTask>(details.TaskId)?.YellowTicketStoreLastDate = DateTime.UtcNow.ToYjDate();
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Completed", YellowTicketStoreName, UiLogColor.Success);
                break;

            case "MonthlyRedTicketCompleted":
                GetConfigByTaskId<AwardTask>(details.TaskId)?.RedTicketStoreLastDate = DateTime.UtcNow.ToYjDate();
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Completed", RedTicketStoreName, UiLogColor.Success);
                break;

            case "MonthlyGreenTicketUnderfunded":
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Underfunded", GreenTicketStoreName, UiLogColor.Warning);
                break;

            case "MonthlyYellowTicketBalanceUnrecognized":
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.BalanceUnrecognized", YellowTicketStoreName, UiLogColor.Warning);
                break;

            case "MonthlyYellowTicketUnderfunded":
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Underfunded", YellowTicketStoreName, UiLogColor.Warning);
                break;

            case "MonthlyRedTicketUnderfunded":
                LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Underfunded", RedTicketStoreName, UiLogColor.Warning);
                break;
        }
    }

    private static void LogMonthlyExchange(string formatKey, string storeKey, string color = UiLogColor.Trace)
    {
        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat(formatKey, LocalizationHelper.GetString(storeKey)), color);
    }

    public override (bool? IsSuccess, IEnumerable<int> TaskId) SerializeTask(BaseTask? baseTask, int? taskId = null) => (this as ISerialize).Serialize(baseTask, taskId);

    private interface ISerialize : ITaskQueueModelSerialize
    {
        (bool? IsSuccess, IEnumerable<int> TaskId) ITaskQueueModelSerialize.Serialize(BaseTask? baseTask, int? taskId)
        {
            if (baseTask is not AwardTask award)
            {
                return (null, []);
            }

            bool greenTicketDue = award.GreenTicketStore && !AwardTask.IsExchangedThisMonth(award.GreenTicketStoreLastDate);
            bool yellowTicketDue = award.YellowTicketStore && !AwardTask.IsExchangedThisMonth(award.YellowTicketStoreLastDate);
            bool redTicketDue = award.RedTicketStore && !AwardTask.IsExchangedThisMonth(award.RedTicketStoreLastDate);
            if (taskId is null)
            {
                if (award.GreenTicketStore && !greenTicketDue)
                {
                    LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Skipped", GreenTicketStoreName);
                }

                if (award.YellowTicketStore && !yellowTicketDue)
                {
                    LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Skipped", YellowTicketStoreName);
                }

                if (award.RedTicketStore && !redTicketDue)
                {
                    LogMonthlyExchange("TaskQueue.Award.MonthlyExchange.Skipped", RedTicketStoreName);
                }
            }

            // 第二层需要当月买空第一层才会解锁，未勾选第一层时第二层不下发
            bool greenTicketFloor1 = greenTicketDue && award.GreenTicketFloor1;
            var task = new AsstAwardTask() {
                Award = award.Award,
                Mail = award.Mail,
                FreeGacha = award.FreeGacha,
                Orundum = award.Orundum,
                Mining = award.Mining,
                SpecialAccess = award.SpecialAccess,
                SignInEvent = award.SignInEvent,
                GreenTicketFloor1 = greenTicketFloor1,
                GreenTicketFloor2HeadhuntingPermit = greenTicketFloor1 && award.GreenTicketFloor2HeadhuntingPermit,
                GreenTicketFloor2RecruitmentPermit = greenTicketFloor1 && award.GreenTicketFloor2RecruitmentPermit,
                YellowTicketHeadhuntingPermit = yellowTicketDue && award.YellowTicketHeadhuntingPermit,
                YellowTicketModuleDataBlock = yellowTicketDue && award.YellowTicketModuleDataBlock,
                RedTicketModuleDataBlock = redTicketDue,
            };
            return taskId switch {
                int id when id > 0 => (Instances.AsstProxy.AsstSetTaskParamsEncoded(id, task), [id]),
                null => FromSingle(Instances.AsstProxy.AsstAppendTaskWithEncoding(TaskType.Award, task)),
                _ => (null, []),
            };
        }
    }
}
