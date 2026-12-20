// <copyright file="StageApCostHelper.cs" company="MaaAssistantArknights">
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
using System.Threading;
using Newtonsoft.Json.Linq;
using Serilog;

namespace MaaWpfGui.Helper;

/// <summary>
/// 关卡理智消耗（apCost）查询，数据来自 resource/stages.json。
/// 变更检测依据 resource/version.json 的 last_updated：资源合并时 version.json 最后写入，是整次更新成功的提交标记；
/// 文件 mtime 会随 zip 解压保留原始时间戳，不可作为变更信号。
/// </summary>
public static class StageApCostHelper
{
    private static readonly ILogger _logger = Log.ForContext(typeof(StageApCostHelper));

    /// <summary>
    /// 保护 <see cref="_apCosts"/> 与 <see cref="_version"/> 这对相关字段的检查与重建；
    /// 调用频率为每个战斗任务一次，加锁开销可忽略。
    /// </summary>
    private static readonly Lock _lock = new();

    /// <summary>
    /// 关卡名末尾可携带的难度后缀，匹配时忽略大小写；资源数据侧没有这些后缀，说明见 <see cref="GetApCost"/>。
    /// </summary>
    private static readonly string[] _difficultySuffixes = ["-Hard", "-Normal"];

    private static Dictionary<string, int>? _apCosts;

    private static HashSet<string>? _stageCodes;

    /// <summary>
    /// 已加载数据对应的资源版本（version.json 的 last_updated），读取失败为 null。
    /// </summary>
    private static string? _version;

    /// <summary>
    /// 获取关卡单次进图的理智消耗；关卡不在数据中（如手输活动关、复刻前缀）时返回 null。
    /// </summary>
    /// <param name="stage">关卡编号。</param>
    /// <returns>理智消耗，未知返回 null。</returns>
    public static int? GetApCost(string stage)
    {
        if (string.IsNullOrEmpty(stage))
        {
            return null;
        }

        lock (_lock)
        {
            EnsureLoaded();

            foreach (var suffix in _difficultySuffixes)
            {
                if (stage.EndsWith(suffix, StringComparison.OrdinalIgnoreCase))
                {
                    stage = stage[..^suffix.Length];
                }
            }

            return _apCosts!.TryGetValue(stage, out var cost) ? cost : null;
        }
    }

    /// <summary>
    /// 检查关卡代号是否存在于 stages.json。
    /// </summary>
    /// <param name="stage">关卡编号。</param>
    /// <returns>是否存在。</returns>
    public static bool ContainsStage(string stage)
    {
        if (string.IsNullOrEmpty(stage))
        {
            return false;
        }

        lock (_lock)
        {
            EnsureLoaded();
            return _stageCodes!.Contains(stage);
        }
    }

    private static void EnsureLoaded()
    {
        var version = ReadResourceVersion();
        if (_apCosts != null && _stageCodes != null && version == _version)
        {
            return;
        }

        _version = version;
        (_apCosts, _stageCodes) = Load(Path.Combine(PathsHelper.ResourceDir, "stages.json"));
    }

    /// <summary>
    /// 读取 resource/version.json 的 last_updated 作为资源版本戳；文件缺失或解析失败返回 null。
    /// </summary>
    /// <returns>版本戳字符串，未知返回 null。</returns>
    private static string? ReadResourceVersion()
    {
        try
        {
            var path = Path.Combine(PathsHelper.ResourceDir, "version.json");
            return File.Exists(path) ? (string?)JObject.Parse(File.ReadAllText(path))?["last_updated"] : null;
        }
        catch (Exception e)
        {
            _logger.Error(e, "StageApCostHelper: failed to read version.json");
            return null;
        }
    }

    private static (Dictionary<string, int> ApCosts, HashSet<string> StageCodes) Load(string path)
    {
        var result = new Dictionary<string, int>();
        var stageCodes = new HashSet<string>();
        try
        {
            if (!File.Exists(path))
            {
                _logger.Warning("StageApCostHelper: stages.json not found at {Path}", path);
                return (result, stageCodes);
            }

            foreach (var item in JArray.Parse(File.ReadAllText(path)))
            {
                var code = item["code"]?.ToString();
                var apCost = item["apCost"]?.ToObject<int>();
                if (string.IsNullOrEmpty(code))
                {
                    continue;
                }

                stageCodes.Add(code);
                if (apCost is > 0)
                {
                    result[code] = apCost.Value;
                }
            }

            _logger.Information("StageApCostHelper: loaded apCost of {Count} stages, {Total} stage codes", result.Count, stageCodes.Count);
        }
        catch (Exception e)
        {
            _logger.Error(e, "StageApCostHelper: failed to load stages.json");
        }

        return (result, stageCodes);
    }
}
