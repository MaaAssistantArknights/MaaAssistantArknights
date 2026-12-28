// <copyright file="ResourceStageMigrationConverter.cs" company="MaaAssistantArknights">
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
using System.Text.Json;
using System.Text.Json.Serialization;
using MaaWpfGui.Configuration.Single.MaaTask;

namespace MaaWpfGui.Configuration.Converter.Specific;

/// <summary>
/// 下拉列表常规资源关改为无编号自动最高可代理关后的旧配置迁移：
/// 仅迁移未启用手动输入的理智作战与库存保持配置，已启用手动输入的精确关卡编号保持不变。
/// </summary>
internal class ResourceStageMigrationConverter : JsonConverter<Root>
{
    private static readonly Dictionary<string, string> LegacyResourceStageMap = new(StringComparer.Ordinal) {
        ["CE-6"] = "CE",
        ["LS-6"] = "LS",
        ["CA-5"] = "CA",
        ["AP-5"] = "AP",
        ["SK-5"] = "SK",
    };

    /// <summary>
    /// 将旧版下拉列表中的五类资源本顶关代号映射为无编号代号，其余关卡保持不变。
    /// </summary>
    /// <param name="stage">原始关卡代号。</param>
    /// <returns>迁移后的关卡代号。</returns>
    internal static string MigrateLegacyResourceStage(string stage)
    {
        return !string.IsNullOrEmpty(stage) && LegacyResourceStageMap.TryGetValue(stage, out var migrated)
            ? migrated
            : stage;
    }

    public override Root? Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        if (reader.TokenType != JsonTokenType.StartObject)
        {
            throw new JsonException("Expected StartObject token");
        }

        using var jsonDoc = JsonDocument.ParseValue(ref reader);
        var rootObj = JsonSerializer.Deserialize<Root>(jsonDoc.RootElement.GetRawText(), GetOptionsWithoutThisConverter(options));
        if (rootObj?.Configurations == null)
        {
            return rootObj;
        }

        foreach (var (_, config) in rootObj.Configurations)
        {
            if (config?.TaskQueue == null)
            {
                continue;
            }

            foreach (var baseTask in config.TaskQueue)
            {
                if (baseTask is FightTask { IsStageManually: false, StagePlan: not null } fight)
                {
                    for (int i = 0; i < fight.StagePlan.Count; i++)
                    {
                        fight.StagePlan[i] = MigrateLegacyResourceStage(fight.StagePlan[i]);
                    }
                }
                else if (baseTask is DepotMaintainTask { IsStageManually: false, PlanList: not null } depot)
                {
                    for (int i = 0; i < depot.PlanList.Count; i++)
                    {
                        var plan = depot.PlanList[i];
                        if (plan is null)
                        {
                            continue;
                        }

                        var migrated = MigrateLegacyResourceStage(plan.Stage);
                        if (!string.Equals(migrated, plan.Stage, StringComparison.Ordinal))
                        {
                            depot.PlanList[i] = plan with { Stage = migrated };
                        }
                    }
                }
            }
        }

        return rootObj;
    }

    public override void Write(Utf8JsonWriter writer, Root value, JsonSerializerOptions options)
    {
        JsonSerializer.Serialize(writer, value, GetOptionsWithoutThisConverter(options));
    }

    private static JsonSerializerOptions GetOptionsWithoutThisConverter(JsonSerializerOptions options)
    {
        var newOptions = new JsonSerializerOptions(options);
        for (int i = newOptions.Converters.Count - 1; i >= 0; i--)
        {
            if (newOptions.Converters[i] is ResourceStageMigrationConverter)
            {
                newOptions.Converters.RemoveAt(i);
            }
        }

        return newOptions;
    }
}
