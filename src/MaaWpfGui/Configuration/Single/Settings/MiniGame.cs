// <copyright file="MiniGame.cs" company="MaaAssistantArknights">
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
using System.Text.Json.Serialization;
using MaaWpfGui.Models;
using static MaaWpfGui.Configuration.Factory.ConfigFactory;

namespace MaaWpfGui.Configuration.Single.Settings;

/// <summary>
/// 卫戍协议赛季主题。
/// </summary>
public enum StrongholdProtocolSeason
{
    /// <summary>规程（第 3 期）</summary>
    Regulation = 0,

    /// <summary>盟约（第 2 期，当前未开放）</summary>
    Alliance = 1,
}

/// <summary>
/// SideStory 复刻代理的关卡范围模式。
/// </summary>
public enum SSReopenStageMode
{
    /// <summary>代理活动全部普通关</summary>
    All = 0,

    /// <summary>从指定关一直打到活动最后一关</summary>
    FromStage = 1,

    /// <summary>按输入的序号与区间代理</summary>
    Custom = 2,
}

/// <summary>
/// 工具箱小游戏标签页相关设置
/// </summary>
public class MiniGame : NotifyPropertyChangedWithValue
{
    public void EventBinding(string prefix)
    {
        PropertyChanged += Handler.OnPropertyChangedFactory(prefix);
        Reclamation.EventBinding(prefix + nameof(Reclamation) + ".");
    }

    public string EventShopBlackList { get; set; } = string.Empty;

    /// <summary>
    /// 卫戍协议赛季主题，默认规程（第 3 期）；盟约（第 2 期）当前未开放。
    /// </summary>
    public StrongholdProtocolSeason StrongholdProtocolSeason { get; set; } = default;

    /// <summary>
    /// 卫戍协议极速模拟运行模式：badge = 刷角标（完整通关），score = 放生速通（刷分）。
    /// </summary>
    public string StrongholdProtocolMode { get; set; } = "badge";

    /// <summary>
    /// 卫戍协议角标目标通关次数：3 = 金色角标，6 = 彩色角标。
    /// </summary>
    public int StrongholdProtocolTarget { get; set; } = 3;

    /// <summary>
    /// 卫戍协议目标通关局数。
    /// </summary>
    public int StrongholdProtocolRuns { get; set; } = 60;

    /// <summary>
    /// SideStory 复刻代理的关卡范围模式，默认代理活动全部普通关。
    /// </summary>
    public SSReopenStageMode SSReopenStageMode { get; set; } = SSReopenStageMode.All;

    /// <summary>
    /// SideStory 复刻代理 ｢从指定关开始｣ 模式的起始关序号。
    /// </summary>
    public int SSReopenStartStage { get; set; } = 1;

    /// <summary>
    /// SideStory 复刻代理 ｢自定义｣ 模式的序号与区间输入，形如 1-8、4-、1,3,5-7。
    /// </summary>
    public string SSReopenCustomStages { get; set; } = string.Empty;

    /// <summary>
    /// SideStory 复刻代理是否消耗理智药。
    /// </summary>
    public bool SSReopenUseMedicine { get; set; } = false;

    /// <summary>
    /// SideStory 复刻代理最大吃药数量。
    /// </summary>
    public int SSReopenMedicineCount { get; set; } = 0;

    /// <summary>
    /// SideStory 复刻代理是否消耗源石。
    /// </summary>
    public bool SSReopenUseStone { get; set; } = false;

    /// <summary>
    /// SideStory 复刻代理最大碎石数量。
    /// </summary>
    public int SSReopenStoneCount { get; set; } = 0;

    /// <summary>
    /// SideStory 复刻代理上次选中的条目 Value，切换活动条目时据此重置关卡范围参数。
    /// </summary>
    public string SSReopenEntryValue { get; set; } = string.Empty;

    public bool EventShopBlackListDataSupplementInstrument { get; set; }

    public bool EventShopBlackListDataSupplementStick { get; set; }

    public bool EventShopBlackListLmd { get; set; }

    public bool EventShopBlackListFurniturePart { get; set; }

    public bool EventShopBlackListOther { get; set; }

    [JsonInclude]
    public Reclamation Reclamation { get; private set; } = new();
}
