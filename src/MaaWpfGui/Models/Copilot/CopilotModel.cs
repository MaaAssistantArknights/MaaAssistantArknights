// <copyright file="CopilotModel.cs" company="MaaAssistantArknights">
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
using System.ComponentModel;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using Newtonsoft.Json;

namespace MaaWpfGui.Models.Copilot;

public class CopilotModel : CopilotBase
{
    /// <summary>
    /// Gets or sets 关卡名，必选。关卡中文名、code、stageId、levelId等，只要能保证唯一均可。
    /// </summary>
    [JsonProperty("stage_name")]
    public string StageName { get; set; } = string.Empty;

    [JsonProperty("opers")]
    public List<Oper> Opers { get; set; } = [];

    [JsonProperty("groups")]
    public List<Group> Groups { get; set; } = [];

    /// <summary>
    /// Gets or sets 战斗中的操作列表。有序，执行完前一个才会去执行下一个。必选
    /// </summary>
    [JsonProperty("actions")]
    public List<Action> Actions { get; set; } = [];

    /// <summary>
    /// Gets or sets 难度。可选，默认为 0
    /// </summary>
    [JsonProperty("difficulty")]
    public DifficultyFlags Difficulty { get; set; }

    public List<CopilotOutput> Output()
    {
        var output = new List<CopilotOutput>();
        if (Documentation is not null)
        {
            var title = Documentation.Title;
            if (!string.IsNullOrEmpty(title))
            {
                output.Add((title, Documentation.TitleColor ?? UiLogColor.Message));
            }

            var details = Documentation.Details;
            if (!string.IsNullOrEmpty(details))
            {
                output.Add((details, Documentation.DetailsColor ?? UiLogColor.Message));
            }
        }

        output.Add((string.Empty, null));
        output.Add(("------------------------------------------------", null));
        output.Add((string.Empty, null));
        var count = 0;
        foreach (var oper in Opers)
        {
            count++;
            var localizedName = DataHelper.GetLocalizedCharacterName(oper.Name) ?? oper.Name;
            var details = $"{PrintLevelInfo(oper)} {LocalizationHelper.GetString("Copilot.Skill")} {oper.Skill}{PrintSkillLevel(oper)} {GetModuleInfo(oper.Requirements)}".TrimEnd();
            output.Add(new CopilotOutput([new(localizedName, oper.Name), new(details)], UiLogColor.Message));
        }

        foreach (var group in Groups)
        {
            count++;
            var parts = new List<CopilotOutput.Part> { new(group.Name + ": ") };
            foreach (var oper in group.Opers)
            {
                if (parts.Count > 1)
                {
                    parts.Add(new(" / "));
                }

                parts.Add(new(DataHelper.GetLocalizedCharacterName(oper.Name) ?? oper.Name, oper.Name));
                parts.Add(new($" {oper.Skill}{PrintSkillLevel(oper)} {GetModuleInfo(oper.Requirements)}".TrimEnd()));
            }

            output.Add(new CopilotOutput(parts, UiLogColor.Message));
        }

        output.Add((LocalizationHelper.GetStringFormat("Copilot.TotalOperatorsCount", count), UiLogColor.Message));
        return output;
    }

    private static string PrintLevelInfo(Oper oper)
    {
        if (oper.Requirements is not { } req || (req.Elite == 0 && req.Level <= 0))
        {
            return string.Empty;
        }
        return $" [{LocalizationHelper.GetStringFormat("Copilot.FormationRequirement.Level", req.Elite, req.Level)}]";
    }

    private static string PrintSkillLevel(Oper oper)
    {
        if (oper.Requirements is not { } req || req.SkillLevel <= 0 || req.SkillLevel > 10)
        {
            return string.Empty;
        }
        return $" [Lv.{req.SkillLevel}]";
    }

    private static string GetModuleInfo(Requirements? req)
    {
        if (req is null || req.Module < 0)
        {
            return string.Empty;
        }

        string[] moduleName = [string.Empty, "χ", "γ", "α", "Δ", "β"];

        // var moduleLevel = req.ModuleLevel > 0 ? $" [Lv.{req.ModuleLevel}]" : string.Empty;

        // 模组编号 -1: 不切换模组 / 无要求, 0: 不使用模组, 1: 模组χ, 2: 模组γ, 3: 模组α, 4: 模组Δ, 5: 模组β
        return req.Module switch {
            0 => $"{LocalizationHelper.GetString("Copilot.WithoutModule")}",
            1 or 2 or 3 or 4 or 5 => $"{LocalizationHelper.GetString("Copilot.Module")} {moduleName[req.Module]}",
            _ => string.Empty,
        };
    }

    public class Oper
    {
        /// <summary>
        /// Gets or sets 职业名，可选
        /// </summary>
        [JsonProperty("role")]
        public OperatorRole? Role { get; set; }

        /// <summary>
        /// Gets or sets 干员名，必选
        /// </summary>
        [JsonProperty("name")]
        public string Name { get; set; } = string.Empty;

        /// <summary>
        /// Gets or sets 技能序号，可选，默认为 0，取值范围 [0, 3]
        /// </summary>
        [JsonProperty("skill")]
        public int Skill { get; set; }

        /// <summary>
        /// Gets or sets 技能用法。可选，默认为 0
        /// <list type="bullet">
        /// <item>0 - 不自动使用（依赖 "actions" 字段）</item>
        /// <item>1 - 好了就用，有多少次用多少次（例如干员 棘刺 3 技能、桃金娘 1 技能等）</item>
        /// <item>2 - 使用 X 次（例如干员 山 2 技能用 1 次、重岳 3 技能用 5 次，通过 "skill_times" 字段设置）</item>
        /// <item>3 - 自动判断使用时机（画饼.jpg）</item>
        /// </list>
        /// </summary>
        [JsonProperty("skill_usage")]
        public int SkillUsage { get; set; }

        /// <summary>
        /// Gets or sets 技能使用次数。可选，默认为 1
        /// </summary>
        [DefaultValue(1)]
        [JsonProperty("skill_times")]
        public int SkillTimes { get; set; } = 1;

        /// <summary>
        /// Gets or sets 练度要求。保留接口，暂未实现。可选，默认为空
        /// </summary>
        [JsonProperty("requirements")]
        public Requirements? Requirements { get; set; }
    }

    public class Group
    {
        /// <summary>
        /// Gets or sets 群组名，必选
        /// </summary>
        [JsonProperty("name")]
        public string Name { get; set; } = string.Empty;

        /// <summary>
        /// Gets or sets 干员列表。
        /// </summary>
        [JsonProperty("opers")]
        public List<Oper> Opers { get; set; } = [];
    }

    public class Action
    {
        /// <summary>
        /// Gets or sets 操作类型，可选，默认为 "Deploy"。
        /// <list type="bullet">
        /// <item>"Deploy" - 部署</item>
        /// <item>"Skill" - 技能</item>
        /// <item>"Retreat" - 撤退</item>
        /// <item>"SpeedUp" - 二倍速</item>
        /// <item>"BulletTime" - 子弹时间</item>
        /// <item>"SkillUsage" - 技能用法</item>
        /// <item>"DeployMode" - 部署模式</item>
        /// <item>"Output" - 打印</item>
        /// <item>"SkillDaemon" - 摆完挂机</item>
        /// <item>"ResetStopwatch" - 重置全局计时器</item>
        /// <item>"MoveCamera" - 移动镜头</item>
        /// <item>"Click" - 点击</item>
        /// <item>"Swipe" - 滑动</item>
        /// <item>"SetUnitLocation" - 设置单位坐标</item>
        /// </list>
        /// </summary>
        [DefaultValue("Deploy")]
        [JsonProperty("type")]
        public string Type { get; set; } = "Deploy";

        /// <summary>
        /// Gets or sets 击杀数条件，如果没达到就一直等待。可选，默认为 0，直接执行。
        /// </summary>
        [JsonProperty("kills")]
        public int Kills { get; set; }

        /// <summary>
        /// Gets or sets 费用条件，如果没达到就一直等待。可选，默认为 0，直接执行。
        /// </summary>
        [JsonProperty("costs")]
        public int Costs { get; set; }

        /// <summary>
        /// Gets or sets 费用变化量条件，如果没达到就一直等待。可选，默认为 0，直接执行。
        /// </summary>
        [JsonProperty("cost_changes")]
        public int CostChanges { get; set; }

        /// <summary>
        /// Gets or sets CD 中干员数量条件，如果没达到就一直等待。可选，默认为 -1，不识别。
        /// </summary>
        [DefaultValue(-1)]
        [JsonProperty("cooling")]
        public int Cooling { get; set; } = -1;

        /// <summary>
        /// Gets or sets 职业名，可选
        /// </summary>
        [JsonProperty("role")]
        public OperatorRole? Role { get; set; }

        /// <summary>
        /// Gets or sets 干员名 或 群组名， type 为 "部署" 时必选，为 "技能" | "撤退" 时可选，为 "设置单位坐标" 时必选。
        /// </summary>
        [JsonProperty("name")]
        public string? Name { get; set; }

        /// <summary>
        /// Gets or sets 部署干员的位置。type 为 "部署" 时必选。type 为 "技能" | "撤退" 时可选。type 为 "设置单位坐标" 时必选。
        /// </summary>
        [JsonProperty("location")]
        public List<int>? Location { get; set; }

        /// <summary>
        /// Gets or sets 点击的区域。type 为 "点击" 时与 location 至少填一个，同时填写时优先使用 rect，格式为 720p 基准像素矩形 [x, y, w, h]，点击时在区域内随机取点
        /// </summary>
        [JsonProperty("rect")]
        public List<int>? Rect { get; set; }

        /// <summary>
        /// Gets or sets 部署干员的干员朝向。 type 为 "部署" 时必选；type 为 "部署模式" 且为非手动模式（1/2）时必选。
        /// <list type="bullet">
        /// <item>"Left" - 左</item>
        /// <item>"Right" - 右</item>
        /// <item>"Up" - 上</item>
        /// <item>"Down" - 下</item>
        /// <item>"None" - 无</item>
        /// </list>
        /// </summary>
        [JsonProperty("direction")]
        public string? Direction { get; set; }

        /// <summary>
        /// Gets or sets 修改技能用法。当 type 为 "技能用法" 时必选。
        /// </summary>
        [JsonProperty("skill_usage")]
        public int SkillUsage { get; set; }

        /// <summary>
        /// Gets or sets 技能使用次数。可选，默认为 1。
        /// </summary>
        [DefaultValue(1)]
        [JsonProperty("skill_times")]
        public int SkillTimes { get; set; } = 1;

        /// <summary>
        /// Gets or sets 修改部署模式。当 type 为 "部署模式" 时必填。
        /// <list type="bullet">
        /// <item>0 - 手动部署（默认）</item>
        /// <item>1 - 满足条件即自动部署，不限次数</item>
        /// <item>2 - 自动部署 X 次（通过 "deploy_times" 字段设置）</item>
        /// </list>
        /// </summary>
        [JsonProperty("deploy_mode")]
        public int DeployMode { get; set; }

        /// <summary>
        /// Gets or sets 自动部署次数。可选，默认为 1。
        /// </summary>
        [DefaultValue(1)]
        [JsonProperty("deploy_times")]
        public int DeployTimes { get; set; } = 1;

        /// <summary>
        /// Gets or sets 前置延时。可选，默认为 0, 单位毫秒。
        /// </summary>
        [JsonProperty("pre_delay")]
        public int PreDelay { get; set; }

        /// <summary>
        /// Gets or sets 后置延时。可选，默认为 0, 单位毫秒。
        /// </summary>
        [JsonProperty("post_delay")]
        public int PostDelay { get; set; }

        /// <summary>
        /// Gets or sets 超时时间。可选，默认为 -1, 不作限制, 单位毫秒。仅在 type 为 "技能" 时有效
        /// </summary>
        [DefaultValue(-1)]
        [JsonProperty("timeout")]
        public int TimeoutMs { get; set; } = -1;

        /// <summary>
        /// Gets or sets 移动镜头的距离。type 为 "移动镜头" 时必选。
        /// </summary>
        [JsonProperty("distance")]
        public List<double>? Distance { get; set; }

        /// <summary>
        /// Gets or sets 移动镜头时是否不归零击杀数。type 为 "移动镜头" 时可选，默认为 false；
        /// 为 true 时不等待当前波次结束、击杀数不清零，适用于同一波次内移动镜头的场景
        /// </summary>
        [JsonProperty("keep_kills")]
        public bool KeepKills { get; set; }

        /// <summary>
        /// Gets or sets 滑动起点的区域。type 为 "滑动" 时必选，格式为 720p 基准像素矩形 [x, y, w, h]
        /// </summary>
        [JsonProperty("begin")]
        public List<int>? Begin { get; set; }

        /// <summary>
        /// Gets or sets 滑动终点的区域。type 为 "滑动" 时必选，格式为 720p 基准像素矩形 [x, y, w, h]
        /// </summary>
        [JsonProperty("end")]
        public List<int>? End { get; set; }

        /// <summary>
        /// Gets or sets 滑动持续时间，单位毫秒。可选，默认为 0
        /// </summary>
        [JsonProperty("duration")]
        public int Duration { get; set; }

        /// <summary>
        /// Gets or sets 主滑动结束后追加的补偿滑动方向，1/2/3/4 为上/下/左/右。可选，默认为 0（不启用）
        /// </summary>
        [JsonProperty("extra_swipe")]
        public int ExtraSwipe { get; set; }

        /// <summary>
        /// Gets or sets 滑动起始斜率，按 ×10 整数表示，10 即 1.0。可选，未填时 core 按 10 处理，显式 0 合法（即斜率 0.0）
        /// </summary>
        [DefaultValue(10)]
        [JsonProperty("slope_in")]
        public int SlopeIn { get; set; } = 10;

        /// <summary>
        /// Gets or sets 滑动结束斜率，按 ×10 整数表示，10 即 1.0。可选，未填时 core 按 10 处理，显式 0 合法（即斜率 0.0）
        /// </summary>
        [DefaultValue(10)]
        [JsonProperty("slope_out")]
        public int SlopeOut { get; set; } = 10;

        /// <summary>
        /// Gets or sets 滑动期间是否暂停。可选，默认为 false，仅部分触控模式支持
        /// </summary>
        [JsonProperty("with_pause")]
        public bool WithPause { get; set; }

        /// <summary>
        /// Gets or sets 是否启用高分辨率滑动修正。可选，默认为 false
        /// </summary>
        [JsonProperty("high_resolution_swipe_fix")]
        public bool HighResolutionSwipeFix { get; set; }

        /// <summary>
        /// Gets or sets 描述，可选。会显示在界面上，没有实际作用
        /// </summary>
        [JsonProperty("doc")]
        public string? Doc { get; set; }

        /// <summary>
        /// Gets or sets 描述颜色，可选，默认灰色。会显示在界面上，没有实际作用
        /// </summary>
        [JsonProperty("doc_color")]
        public string? DocColor { get; set; }
    }

    public class Requirements
    {
        /// <summary>
        /// Gets or sets 精英化等级。可选，默认为 0, 不要求精英化等级。
        /// </summary>
        [JsonProperty("elite")]
        public int Elite { get; set; }

        /// <summary>
        /// Gets or sets 干员等级。可选，默认为 0。
        /// </summary>
        [JsonProperty("level")]
        public int Level { get; set; }

        /// <summary>
        /// Gets or sets 技能等级。可选，默认为 0。
        /// </summary>
        [JsonProperty("skill_level")]
        public int SkillLevel { get; set; }

        /// <summary>
        /// Gets or sets 模组编号。可选，默认为 -1。
        /// </summary>
        [DefaultValue(-1)]
        [JsonProperty("module")]
        public int Module { get; set; } = -1;
        /*
        /// <summary>
        /// Gets or sets 模组编号。可选，默认为 -1。
        /// </summary>
        [JsonProperty("module_level")]
        public int ModuleLevel { get; set; } = 0;
        */

        /// <summary>
        /// Gets or sets 潜能要求。可选，默认为 0。
        /// </summary>
        [JsonProperty("potentiality")]
        public int Potentiality { get; set; }
    }

    [Flags]
    public enum DifficultyFlags
    {
        /// <summary>
        /// 缺省，未设置
        /// </summary>
        None = 0,

        /// <summary>
        /// 普通
        /// </summary>
        Normal = 1,

        /// <summary>
        /// 突袭
        /// </summary>
        Raid = 2,
    }
}
