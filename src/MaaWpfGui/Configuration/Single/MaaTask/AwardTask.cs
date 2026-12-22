// <copyright file="AwardTask.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Extensions;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.Configuration.Single.MaaTask;

public class AwardTask : BaseTask
{
    public AwardTask() => TaskType = TaskType.Award;

    /// <summary>
    /// Gets or sets a value indicating whether 领取日常奖励
    /// </summary>
    public bool Award { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 领取邮件奖励
    /// </summary>
    public bool Mail { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 领取每日免费一抽
    /// </summary>
    public bool FreeGacha { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 领取幸运墙合成玉
    /// </summary>
    public bool Orundum { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 领挖矿合成玉
    /// </summary>
    public bool Mining { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 5周年特殊月卡
    /// </summary>
    public bool SpecialAccess { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 限时签到活动领取
    /// </summary>
    public bool SignInEvent { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 每月兑换绿票商店
    /// </summary>
    public bool GreenTicketStore { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 绿票商店第一层全部购买
    /// </summary>
    public bool GreenTicketFloor1 { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 绿票商店第二层购买寻访凭证
    /// </summary>
    public bool GreenTicketFloor2HeadhuntingPermit { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 绿票商店第二层购买招聘许可
    /// </summary>
    public bool GreenTicketFloor2RecruitmentPermit { get; set; } = true;

    /// <summary>
    /// Gets or sets 绿票商店最近一次兑换完成的游戏日
    /// </summary>
    public DateTime GreenTicketStoreLastDate { get; set; } = DateTime.MinValue;

    /// <summary>
    /// Gets or sets a value indicating whether 每月兑换黄票商店
    /// </summary>
    public bool YellowTicketStore { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether 黄票商店购买寻访凭证
    /// </summary>
    public bool YellowTicketHeadhuntingPermit { get; set; } = true;

    /// <summary>
    /// Gets or sets a value indicating whether 黄票商店购买模组数据块
    /// </summary>
    public bool YellowTicketModuleDataBlock { get; set; } = true;

    /// <summary>
    /// Gets or sets 黄票商店最近一次兑换完成的游戏日
    /// </summary>
    public DateTime YellowTicketStoreLastDate { get; set; } = DateTime.MinValue;

    /// <summary>
    /// Gets or sets a value indicating whether 每月兑换红票商店模组数据块
    /// </summary>
    public bool RedTicketStore { get; set; }

    /// <summary>
    /// Gets or sets 红票商店最近一次兑换完成的游戏日
    /// </summary>
    public DateTime RedTicketStoreLastDate { get; set; } = DateTime.MinValue;

    /// <summary>
    /// 判断某次兑换完成的游戏日是否在当前游戏月内
    /// </summary>
    /// <param name="lastDate">最近一次兑换完成的游戏日</param>
    /// <returns>当前游戏月已兑换完成时返回 true</returns>
    public static bool IsExchangedThisMonth(DateTime lastDate)
    {
        var today = DateTime.UtcNow.ToYjDate();
        return lastDate.Year == today.Year && lastDate.Month == today.Month;
    }

    /// <summary>
    /// 清除各商店的本月兑换完成记录
    /// </summary>
    public override void ClearInstanceRecords()
    {
        GreenTicketStoreLastDate = DateTime.MinValue;
        YellowTicketStoreLastDate = DateTime.MinValue;
        RedTicketStoreLastDate = DateTime.MinValue;
    }
}
