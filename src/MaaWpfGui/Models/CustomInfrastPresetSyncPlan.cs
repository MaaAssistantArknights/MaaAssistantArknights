// <copyright file="CustomInfrastPresetSyncPlan.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Linq;
using MaaWpfGui.Constants.Enums;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models;

/// <summary>
/// 自定义基建排班写入游戏内预设队列的解析与校验结果。
/// </summary>
public sealed class CustomInfrastPresetSyncPlan
{
    public const int MaxFileSize = 1024 * 1024;

    private static readonly Dictionary<string, (InfrastRoomType Facility, int Capacity, int Order)> _facilityMeta = new(StringComparer.Ordinal) {
        ["control"] = (InfrastRoomType.Control, 5, 0),
        ["meeting"] = (InfrastRoomType.Reception, 2, 1),
        ["manufacture"] = (InfrastRoomType.Mfg, 3, 2),
        ["trading"] = (InfrastRoomType.Trade, 3, 3),
        ["power"] = (InfrastRoomType.Power, 1, 4),
        ["hire"] = (InfrastRoomType.Office, 1, 5),
        ["recycle"] = (InfrastRoomType.Recycle, 2, 6),
    };

    private static readonly Dictionary<InfrastRoomType, int> _facilityOrder =
        _facilityMeta.Values.ToDictionary(v => v.Facility, v => v.Order);

    public enum IssueKind
    {
        InvalidStructure,
        InvalidPresetQueue,
        CapacityExceeded,
        EmptyOperator,
        DuplicateOperator,
        RosterConflict,
    }

    public List<Entry> Entries { get; } = [];

    public List<ValidationIssue> Issues { get; } = [];

    public int SkippedDynamicCount { get; private set; }

    public int SkippedEmptyOperatorsCount { get; private set; }

    public bool HasAnyCandidate => Entries.Count > 0 || Issues.Any(i => i.Kind != IssueKind.InvalidStructure || i.PresetQueue > 0);

    public int DistinctRoomCount => Entries.Select(e => (e.Facility, e.RoomIndex)).Distinct().Count();

    public static bool IsSingleRoomFacility(InfrastRoomType facility) =>
        facility is InfrastRoomType.Control or InfrastRoomType.Reception or InfrastRoomType.Office or InfrastRoomType.Recycle;

    /// <summary>
    /// 从自定义排班文件读取并解析可写入游戏预设队列的目标条目。
    /// </summary>
    /// <param name="path">自定义排班文件路径。</param>
    /// <param name="enabledFacilities">允许纳入的设施集合；为 null 时包含全部支持预设队列的工作区设施。</param>
    /// <returns>解析与校验结果。</returns>
    public static CustomInfrastPresetSyncPlan ReadFile(string path, IReadOnlySet<InfrastRoomType>? enabledFacilities = null)
    {
        using var file = File.OpenRead(path);
        if (file.Length > MaxFileSize)
        {
            throw new JsonSerializationException("Schedule files must not exceed 1 MiB.");
        }

        // 读取时同步限制字节上限，防止文件在长度检查后继续增长
        var buffer = new byte[MaxFileSize + 1];
        int count = file.ReadAtLeast(buffer, buffer.Length, throwOnEndOfStream: false);
        if (count > MaxFileSize)
        {
            throw new JsonSerializationException("Schedule files must not exceed 1 MiB.");
        }

        using var content = new MemoryStream(buffer, 0, count);
        using var reader = new StreamReader(content);
        return Parse(reader.ReadToEnd(), enabledFacilities);
    }

    /// <summary>
    /// 解析排班 JSON 文本并校验预设队列固定名单。
    /// </summary>
    /// <param name="json">排班 JSON 文本。</param>
    /// <param name="enabledFacilities">允许纳入的设施集合；为 null 时包含全部支持预设队列的工作区设施。</param>
    /// <returns>解析与校验结果。</returns>
    public static CustomInfrastPresetSyncPlan Parse(string json, IReadOnlySet<InfrastRoomType>? enabledFacilities = null)
    {
        if (json.Length > MaxFileSize)
        {
            throw new JsonSerializationException("Schedule text must not exceed 1,048,576 characters.");
        }

        var result = new CustomInfrastPresetSyncPlan();
        var document = JObject.Parse(json);
        if (document["plans"] is not JArray plans)
        {
            result.Issues.Add(new ValidationIssue(IssueKind.InvalidStructure, null, -1, 0, "plans"));
            return result;
        }

        var merged = new Dictionary<(InfrastRoomType Facility, int RoomIndex, int PresetQueue), List<string>>();
        var conflictedKeys = new HashSet<(InfrastRoomType Facility, int RoomIndex, int PresetQueue)>();

        foreach (var planToken in plans)
        {
            if (planToken is not JObject plan || plan["rooms"] is not JObject rooms)
            {
                continue;
            }

            foreach (var facilityProp in rooms.Properties())
            {
                if (!_facilityMeta.TryGetValue(facilityProp.Name, out var meta))
                {
                    continue;
                }

                if (enabledFacilities is not null && !enabledFacilities.Contains(meta.Facility))
                {
                    continue;
                }

                if (facilityProp.Value is not JArray roomArray)
                {
                    result.Issues.Add(new ValidationIssue(IssueKind.InvalidStructure, meta.Facility, -1, 0, facilityProp.Name));
                    continue;
                }

                for (int roomIdx = 0; roomIdx < roomArray.Count; ++roomIdx)
                {
                    if (roomArray[roomIdx] is not JObject roomObj)
                    {
                        result.Issues.Add(new ValidationIssue(IssueKind.InvalidStructure, meta.Facility, roomIdx, 0, facilityProp.Name));
                        continue;
                    }

                    if (roomObj["skip"] is { Type: JTokenType.Boolean } skipToken && skipToken.Value<bool>())
                    {
                        continue;
                    }

                    var pqToken = roomObj["preset_queue"];
                    if (pqToken is null)
                    {
                        continue;
                    }

                    if (!TryReadPresetQueue(pqToken, out int presetQueue))
                    {
                        result.Issues.Add(new ValidationIssue(
                            IssueKind.InvalidPresetQueue,
                            meta.Facility,
                            roomIdx,
                            0,
                            pqToken.ToString(Formatting.None)));
                        continue;
                    }

                    bool useGroups = roomObj["use_operator_groups"] is { Type: JTokenType.Boolean } gToken && gToken.Value<bool>();
                    bool autofill = roomObj["autofill"] is { Type: JTokenType.Boolean } aToken && aToken.Value<bool>();
                    bool hasCandidates = roomObj["candidates"] is JArray { Count: > 0 };
                    if (useGroups || autofill || hasCandidates)
                    {
                        ++result.SkippedDynamicCount;
                        continue;
                    }

                    var opersToken = roomObj["operators"];
                    if (opersToken is null || opersToken.Type == JTokenType.Null)
                    {
                        ++result.SkippedEmptyOperatorsCount;
                        continue;
                    }

                    if (opersToken is not JArray opersArray)
                    {
                        result.Issues.Add(new ValidationIssue(IssueKind.InvalidStructure, meta.Facility, roomIdx, presetQueue, "operators"));
                        continue;
                    }

                    if (opersArray.Count == 0)
                    {
                        ++result.SkippedEmptyOperatorsCount;
                        continue;
                    }

                    if (opersArray.Count > meta.Capacity)
                    {
                        result.Issues.Add(new ValidationIssue(
                            IssueKind.CapacityExceeded,
                            meta.Facility,
                            roomIdx,
                            presetQueue,
                            string.Empty,
                            opersArray.Count,
                            meta.Capacity));
                        continue;
                    }

                    var operators = new List<string>(opersArray.Count);
                    var seen = new HashSet<string>(StringComparer.Ordinal);
                    bool roomValid = true;
                    foreach (var operToken in opersArray)
                    {
                        if (operToken.Type != JTokenType.String || string.IsNullOrEmpty(operToken.Value<string>()))
                        {
                            result.Issues.Add(new ValidationIssue(IssueKind.EmptyOperator, meta.Facility, roomIdx, presetQueue));
                            roomValid = false;
                            break;
                        }

                        var name = operToken.Value<string>()!;
                        if (!seen.Add(name))
                        {
                            result.Issues.Add(new ValidationIssue(IssueKind.DuplicateOperator, meta.Facility, roomIdx, presetQueue, name));
                            roomValid = false;
                            break;
                        }

                        operators.Add(name);
                    }

                    if (!roomValid)
                    {
                        continue;
                    }

                    var key = (meta.Facility, roomIdx, presetQueue);
                    if (merged.TryGetValue(key, out var existing))
                    {
                        if (!existing.SequenceEqual(operators, StringComparer.Ordinal) && conflictedKeys.Add(key))
                        {
                            result.Issues.Add(new ValidationIssue(IssueKind.RosterConflict, meta.Facility, roomIdx, presetQueue));
                        }
                    }
                    else
                    {
                        merged.Add(key, operators);
                    }
                }
            }
        }

        foreach (var kv in merged
            .OrderBy(kv => _facilityOrder[kv.Key.Facility])
            .ThenBy(kv => kv.Key.RoomIndex)
            .ThenBy(kv => kv.Key.PresetQueue))
        {
            result.Entries.Add(new Entry(kv.Key.Facility, kv.Key.RoomIndex, kv.Key.PresetQueue, kv.Value));
        }

        return result;
    }

    private static bool TryReadPresetQueue(JToken token, out int presetQueue)
    {
        presetQueue = 0;
        if (token.Type == JTokenType.Integer)
        {
            try
            {
                long val = token.Value<long>();
                if (val is >= 1 and <= 3)
                {
                    presetQueue = (int)val;
                    return true;
                }
            }
            catch (OverflowException)
            {
                return false;
            }
            return false;
        }

        if (token.Type == JTokenType.Float)
        {
            double val = token.Value<double>();
            if (Math.Truncate(val) == val && val is >= 1 and <= 3)
            {
                presetQueue = (int)val;
                return true;
            }
        }

        return false;
    }

    public sealed record Entry(
        InfrastRoomType Facility,
        int RoomIndex,
        int PresetQueue,
        IReadOnlyList<string> Operators);

    public sealed record ValidationIssue(
        IssueKind Kind,
        InfrastRoomType? Facility,
        int RoomIndex,
        int PresetQueue,
        string Detail = "",
        int ActualCount = 0,
        int Capacity = 0);
}
