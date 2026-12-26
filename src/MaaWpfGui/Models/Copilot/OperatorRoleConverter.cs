// <copyright file="OperatorRoleConverter.cs" company="MaaAssistantArknights">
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
using System.Linq;
using MaaWpfGui.Constants.Enums;
using Newtonsoft.Json;

namespace MaaWpfGui.Models.Copilot;

/// <summary>
/// 干员职业 JSON 转换器，兼容中英文别名读取并始终输出规范英文枚举名。
/// </summary>
public class OperatorRoleConverter : JsonConverter<OperatorRole?>
{
    private static readonly Dictionary<OperatorRole, string[]> _roleAliases = new()
    {
        { OperatorRole.Unknown, ["Unknown"] },
        { OperatorRole.Warrior, ["Warrior", "Guard", "近卫"] },
        { OperatorRole.Pioneer, ["Pioneer", "Vanguard", "先锋"] },
        { OperatorRole.Medic, ["Medic", "医疗"] },
        { OperatorRole.Tank, ["Tank", "Defender", "重装", "坦克"] },
        { OperatorRole.Sniper, ["Sniper", "狙击"] },
        { OperatorRole.Caster, ["Caster", "术师", "术士", "法师"] },
        { OperatorRole.Support, ["Support", "Supporter", "辅助", "支援"] },
        { OperatorRole.Special, ["Special", "Specialist", "特种"] },
        { OperatorRole.Drone, ["Drone", "Summon", "Token", "无人机", "召唤物"] },
        { OperatorRole.Trap, ["Trap", "装置"] },
    };

    private static readonly Dictionary<string, OperatorRole> _nameToRole =
        _roleAliases.SelectMany(kv => kv.Value.Select(v => new { Name = v, Role = kv.Key }))
            .ToDictionary(x => x.Name, x => x.Role, StringComparer.OrdinalIgnoreCase);

    /// <summary>
    /// 按职业名称或别名（大小写不敏感）解析为 <see cref="OperatorRole"/>。
    /// </summary>
    /// <param name="name">职业名称或别名。</param>
    /// <param name="role">解析成功时返回对应职业枚举。</param>
    /// <returns>是否解析成功。</returns>
    public static bool TryParse(string? name, out OperatorRole role)
    {
        if (string.IsNullOrWhiteSpace(name))
        {
            role = OperatorRole.Unknown;
            return false;
        }

        return _nameToRole.TryGetValue(name.Trim(), out role);
    }

    /// <inheritdoc/>
    public override void WriteJson(JsonWriter writer, OperatorRole? value, JsonSerializer serializer)
    {
        if (!value.HasValue)
        {
            writer.WriteNull();
            return;
        }

        writer.WriteValue(value.Value.ToString());
    }

    /// <inheritdoc/>
    public override OperatorRole? ReadJson(
        JsonReader reader,
        Type objectType,
        OperatorRole? existingValue,
        bool hasExistingValue,
        JsonSerializer serializer)
    {
        if (reader.TokenType == JsonToken.Null)
        {
            return null;
        }

        if (reader.TokenType == JsonToken.String)
        {
            var raw = reader.Value?.ToString();
            if (string.IsNullOrWhiteSpace(raw))
            {
                return null;
            }

            if (TryParse(raw, out var role))
            {
                return role;
            }

            throw new JsonSerializationException($"Unknown operator role: '{raw}'.");
        }

        if (reader.TokenType == JsonToken.Integer)
        {
            var intValue = Convert.ToInt32(reader.Value);
            if (Enum.IsDefined(typeof(OperatorRole), intValue))
            {
                return (OperatorRole)intValue;
            }

            throw new JsonSerializationException($"Unknown operator role integer value: {intValue}.");
        }

        throw new JsonSerializationException($"Unexpected token {reader.TokenType} when parsing OperatorRole.");
    }
}
