// <copyright file="SSSCopilotModel.cs" company="MaaAssistantArknights">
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
using System.Linq;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models.Copilot;

public class SSSCopilotModel : CopilotBase
{
    /// <summary>
    /// Gets 协议类型，SSS 表示保全派驻，必选，不可修改
    /// </summary>
    [JsonProperty("type")]
    public string Type { get; } = "SSS";

    /// <summary>
    /// Gets or sets 保全派驻地图名，必选，例：多索雷斯在建地块
    /// </summary>
    [JsonProperty("stage_name")]
    public string StageName { get; set; } = string.Empty;

    /// <summary>
    /// Gets or sets 开局导能元件选择，可选
    /// </summary>
    [JsonProperty("buff")]
    public string? Buff { get; set; }

    /// <summary>
    /// Gets or sets 开局装备选择，横着数，可选
    /// </summary>
    [JsonProperty("equipment")]
    public List<string>? Equipment { get; set; }

    /// <summary>
    /// Gets or sets 初始策略，可选。优选策略 或 自由策略
    /// </summary>
    [JsonProperty("strategy")]
    public string? Strategy { get; set; }

    /// <summary>
    /// Gets or sets 指定干员，可选
    /// </summary>
    [JsonProperty("opers")]
    public List<Oper>? Opers { get; set; }

    /// <summary>
    /// Gets or sets 干员编组，可选
    /// </summary>
    [JsonProperty("groups")]
    public List<CopilotModel.Group>? Groups { get; set; }

    /// <summary>
    /// Gets or sets 剩余所需各职业工具人数量，必选。
    /// 值可为非负整数（按职业默认位置）或包含 ground / high / any 的对象
    /// </summary>
    [JsonProperty("tool_men")]
    [JsonConverter(typeof(ToolMenConverter))]
    public Dictionary<string, ToolMenCount>? ToolMen { get; set; }

    /// <summary>
    /// Gets or sets 各职业工具人优先级及干员组合优先级，可选
    /// </summary>
    [JsonProperty("tool_men_priority")]
    [JsonConverter(typeof(ToolMenPriorityConverter))]
    public ToolMenPriorityConfig? ToolMenPriority { get; set; }

    /// <summary>
    /// Gets or sets 战斗开始时和战斗中途，招募干员、获取装备优先级
    /// </summary>
    [JsonProperty("drops")]
    public List<string>? Drops { get; set; }

    /// <summary>
    /// Gets or sets 黑名单，可选。在 drops 里不会选这些人，自动编队时也不会选为工具人。
    /// </summary>
    [JsonProperty("blacklist")]
    public List<string>? Blacklist { get; set; }

    /// <summary>
    /// Gets or sets 关卡信息
    /// </summary>
    [JsonProperty("stages")]
    public List<Stage>? Stages { get; set; }

    private static string GetLocalizedToolmenName(string key)
    {
        return OperatorRoleConverter.TryParse(key, out var operType) && operType != OperatorRole.Unknown && operType != OperatorRole.Trap
            ? LocalizationHelper.GetString(operType.LocalizationKey())
            : key;
    }

    public List<CopilotOutput> Output()
    {
        var output = new List<CopilotOutput>();

        if (Documentation is not null)
        {
            var title = Documentation.Title;
            if (!string.IsNullOrEmpty(title))
            {
                output.Add((title, Documentation.TitleColor));
            }

            var details = Documentation.Details;
            if (!string.IsNullOrEmpty(details))
            {
                output.Add((details, Documentation.DetailsColor));
            }
        }

        output.Add((string.Empty, null));
        output.Add(("------------------------------------------------", null));
        output.Add((string.Empty, null));

        var count = 0;
        foreach (var oper in Opers ?? [])
        {
            count++;
            var localizedName = DataHelper.GetLocalizedCharacterName(oper.Name) ?? oper.Name;
            output.Add(new CopilotOutput([new(localizedName, oper.Name), new($", {LocalizationHelper.GetString("Copilot.Skill")} {oper.Skill}")], null));
        }

        output.Add((LocalizationHelper.GetStringFormat("Copilot.TotalOperatorsCount", count), null));

        if (ToolMen is not null)
        {
            var toolMenLog = LocalizationHelper.GetString("Copilot.OtherOperators");
            var lines = new List<string>();
            foreach (var (key, value) in ToolMen)
            {
                if (value.Total <= 0)
                {
                    continue;
                }

                if (value.Count.HasValue)
                {
                    lines.Add($"{GetLocalizedToolmenName(key)}: {value.Count.Value}");
                }
                else
                {
                    var ground = LocalizationHelper.GetString("Copilot.ToolMenGround");
                    var high = LocalizationHelper.GetString("Copilot.ToolMenHigh");
                    var line = $"{GetLocalizedToolmenName(key)}: {ground} {value.Ground}, {high} {value.High}";
                    if (value.Any > 0)
                    {
                        var any = LocalizationHelper.GetString("Copilot.ToolMenAny");
                        line += $", {any} {value.Any}";
                    }
                    lines.Add(line);
                }
            }

            output.Add((toolMenLog + "\n" + string.Join("\n", lines), null));
        }

        if (Buff is not null)
        {
            var buffLog = LocalizationHelper.GetString("Copilot.DirectiveECTerm");
            var localizedBuffName = DataHelper.GetLocalizedCharacterName(Buff);
            output.Add((buffLog + (string.IsNullOrEmpty(localizedBuffName) ? Buff : localizedBuffName), null));
        }

        if (Equipment is not null)
        {
            var equipmentLog = LocalizationHelper.GetString("Copilot.InitialEquipmentHorizontal") + '\n';
            output.Add((equipmentLog + string.Join('\n', Equipment.Chunk(4).Select(i => string.Join(",", i))), null));
        }

        if (Strategy is not null)
        {
            var strategyLog = LocalizationHelper.GetString("Copilot.InitialStrategy");
            output.Add((strategyLog + Strategy, null));
        }

        return output;
    }

    public class Oper
    {
        [JsonProperty("role")]
        [JsonConverter(typeof(OperatorRoleConverter))]
        public OperatorRole? Role { get; set; }

        [JsonProperty("name")]
        public string Name { get; set; } = string.Empty;

        [JsonProperty("skill")]
        public int Skill { get; set; }

        [JsonProperty("skill_usage")]
        public int SkillUsage { get; set; }

        [DefaultValue(1)]
        [JsonProperty("skill_times")]
        public int SkillTimes { get; set; } = 1;

        [JsonProperty("requirements")]
        public CopilotModel.Requirements? Requirements { get; set; }
    }

    public class ToolMenPriorityOper
    {
        [JsonProperty("name")]
        public string Name { get; set; } = string.Empty;

        [JsonProperty("skill")]
        public int Skill { get; set; }
    }

    public class ToolMenPriorityCombo
    {
        [JsonProperty("name")]
        public string Name { get; set; } = string.Empty;

        [JsonProperty("count")]
        public int Count { get; set; }

        [JsonProperty("ordered")]
        public bool? Ordered { get; set; }

        [JsonProperty("required")]
        public List<ToolMenPriorityOper>? Required { get; set; }

        [JsonProperty("optional")]
        public List<ToolMenPriorityOper>? Optional { get; set; }
    }

    public class ToolMenPriorityConfig
    {
        public Dictionary<string, List<ToolMenPriorityOper>> Roles { get; set; } = new();

        public List<ToolMenPriorityCombo>? Combos { get; set; }
    }

    public class ToolMenPriorityConverter : JsonConverter<ToolMenPriorityConfig>
    {
        public override void WriteJson(JsonWriter writer, ToolMenPriorityConfig? value, JsonSerializer serializer)
        {
            if (value is null)
            {
                writer.WriteNull();
                return;
            }

            writer.WriteStartObject();
            foreach (var (key, opers) in value.Roles)
            {
                writer.WritePropertyName(key);
                serializer.Serialize(writer, opers);
            }

            if (value.Combos is not null)
            {
                writer.WritePropertyName("combos");
                serializer.Serialize(writer, value.Combos);
            }

            writer.WriteEndObject();
        }

        public override ToolMenPriorityConfig? ReadJson(JsonReader reader, Type objectType, ToolMenPriorityConfig? existingValue, bool hasExistingValue, JsonSerializer serializer)
        {
            var token = JToken.Load(reader);
            if (token.Type == JTokenType.Null)
            {
                return null;
            }

            if (token is not JObject obj)
            {
                throw new JsonSerializationException("tool_men_priority must be an object.");
            }

            var result = new ToolMenPriorityConfig();
            foreach (var property in obj.Properties())
            {
                if (string.Equals(property.Name, "combos", StringComparison.OrdinalIgnoreCase))
                {
                    if (property.Value is JArray combos)
                    {
                        result.Combos = combos.ToObject<List<ToolMenPriorityCombo>>(serializer);
                    }
                    continue;
                }

                if (property.Value is JArray opers)
                {
                    result.Roles[property.Name] = opers.ToObject<List<ToolMenPriorityOper>>(serializer) ?? [];
                }
            }

            return result;
        }
    }

    public class ToolMenCount
    {
        /// <summary>
        /// Gets or sets 整数写法时的总数量；对象写法时为 null
        /// </summary>
        public int? Count { get; set; }

        public int Ground { get; set; }

        public int High { get; set; }

        /// <summary>
        /// Gets or sets 不区分地面与高台的数量，任意位置的干员均可计入
        /// </summary>
        public int Any { get; set; }

        public int Total => Count ?? (Ground + High + Any);
    }

    public class ToolMenConverter : JsonConverter<Dictionary<string, ToolMenCount>>
    {
        public override void WriteJson(JsonWriter writer, Dictionary<string, ToolMenCount>? value, JsonSerializer serializer)
        {
            if (value is null)
            {
                writer.WriteNull();
                return;
            }

            writer.WriteStartObject();
            foreach (var (key, count) in value)
            {
                writer.WritePropertyName(key);
                if (count.Count.HasValue)
                {
                    writer.WriteValue(count.Count.Value);
                }
                else
                {
                    writer.WriteStartObject();
                    writer.WritePropertyName("ground");
                    writer.WriteValue(count.Ground);
                    writer.WritePropertyName("high");
                    writer.WriteValue(count.High);
                    if (count.Any > 0)
                    {
                        writer.WritePropertyName("any");
                        writer.WriteValue(count.Any);
                    }
                    writer.WriteEndObject();
                }
            }

            writer.WriteEndObject();
        }

        public override Dictionary<string, ToolMenCount>? ReadJson(JsonReader reader, Type objectType, Dictionary<string, ToolMenCount>? existingValue, bool hasExistingValue, JsonSerializer serializer)
        {
            var token = JToken.Load(reader);
            if (token.Type == JTokenType.Null)
            {
                return null;
            }

            if (token is not JObject obj)
            {
                throw new JsonSerializationException("tool_men must be an object.");
            }

            var result = new Dictionary<string, ToolMenCount>();
            foreach (var property in obj.Properties())
            {
                if (property.Value.Type == JTokenType.Integer)
                {
                    result[property.Name] = new ToolMenCount { Count = ParseNonNegativeInt(property.Value, property.Name) };
                }
                else if (property.Value is JObject countObj)
                {
                    var count = new ToolMenCount();
                    foreach (var slotProp in countObj.Properties())
                    {
                        var val = ParseNonNegativeInt(slotProp.Value, $"{property.Name}.{slotProp.Name}");
                        if (slotProp.Name.Equals("ground", StringComparison.OrdinalIgnoreCase) || slotProp.Name == "地面")
                        {
                            count.Ground = val;
                        }
                        else if (slotProp.Name.Equals("high", StringComparison.OrdinalIgnoreCase) || slotProp.Name == "高台")
                        {
                            count.High = val;
                        }
                        else if (slotProp.Name.Equals("any", StringComparison.OrdinalIgnoreCase) || slotProp.Name == "任意")
                        {
                            count.Any = val;
                        }
                        else
                        {
                            throw new JsonSerializationException($"Unknown tool_men slot key '{slotProp.Name}' for {property.Name}.");
                        }
                    }

                    result[property.Name] = count;
                }
                else
                {
                    throw new JsonSerializationException($"Invalid tool_men value for {property.Name}.");
                }
            }

            return result;
        }

        private static int ParseNonNegativeInt(JToken token, string fieldName)
        {
            if (token.Type != JTokenType.Integer)
            {
                throw new JsonSerializationException($"Invalid integer value for tool_men.{fieldName}.");
            }

            var value = token.Value<int>();
            if (value < 0)
            {
                throw new JsonSerializationException($"Negative value is not allowed for tool_men.{fieldName}.");
            }

            return value;
        }
    }

    public class Stage
    {
        /// <summary>
        /// Gets or sets 关卡名，必选，Core在识别时会转为识别LT-1~6
        /// </summary>
        [JsonProperty("stage_name")]
        public string StageName { get; set; } = string.Empty;

        [JsonProperty("strategies")]
        public List<Strategy>? Strategies { get; set; }

        [JsonProperty("draw_as_possible")]
        public bool? DrawAsPossible { get; set; }

        [JsonProperty("ranged_on_ground")]
        public bool? RangedOnGround { get; set; }

        [JsonProperty("actions")]
        public List<Action>? Actions { get; set; }

        [JsonProperty("retry_times")]
        public int? RetryTimes { get; set; }

        public class Strategy
        {
            [JsonProperty("core")]
            public string? Core { get; set; }

            [JsonProperty("tool_men")]
            public Dictionary<string, int>? ToolMen { get; set; }

            [JsonProperty("location")]
            public List<int>? Location { get; set; }

            [JsonProperty("direction")]
            public string? Direction { get; set; }
        }

        public class Action
        {
            [JsonProperty("type")]
            public string Type { get; set; } = string.Empty;

            [JsonProperty("name")]
            public string? Name { get; set; }

            [JsonProperty("location")]
            public List<int>? Location { get; set; }

            [JsonProperty("kills")]
            public int? Kills { get; set; }

            // Click 的点击区域，与 location 至少填一个，同时填写时优先使用 rect；begin/end 为 Swipe 起终点区域；均为 720p 基准像素矩形 [x, y, w, h]
            [JsonProperty("rect")]
            public List<int>? Rect { get; set; }

            [JsonProperty("begin")]
            public List<int>? Begin { get; set; }

            [JsonProperty("end")]
            public List<int>? End { get; set; }

            [JsonProperty("duration")]
            public int? Duration { get; set; }

            [JsonProperty("extra_swipe")]
            public int? ExtraSwipe { get; set; }

            // slope 为 ×10 整数，10 即 1.0；null（未填）时 core 按 10 处理，显式 0 合法（即斜率 0.0）
            [JsonProperty("slope_in")]
            public int? SlopeIn { get; set; }

            [JsonProperty("slope_out")]
            public int? SlopeOut { get; set; }

            [JsonProperty("with_pause")]
            public bool? WithPause { get; set; }

            [JsonProperty("high_resolution_swipe_fix")]
            public bool? HighResolutionSwipeFix { get; set; }

            // MoveCamera 专用：true 时不等待当前波次结束、击杀数不清零，用于同一波次内移动镜头；null（未填）时 core 按 false 处理
            [JsonProperty("keep_kills")]
            public bool? KeepKills { get; set; }

            // MoveCamera 专用：镜头移动量 [x 格数, y 格数]，可小数可负
            [JsonProperty("distance")]
            public List<double>? Distance { get; set; }
        }
    }
}
