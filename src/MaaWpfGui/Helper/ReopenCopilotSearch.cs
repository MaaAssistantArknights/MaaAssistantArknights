// <copyright file="ReopenCopilotSearch.cs" company="MaaAssistantArknights">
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
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Constants;
using MaaWpfGui.Models.Copilot;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Helper;

/// <summary>
/// 仅按关卡查询公开作业，干员及练度只在本机匹配。
/// </summary>
internal static class ReopenCopilotSearch
{
    private const int MaxPages = 10;
    private const int MaxDownloads = 8;

    internal sealed record Match(int Id, string Filename, string? Support);

    private sealed record Candidate(int Id, bool NeedsSupport, int Modules, int Likes, int Count);

    private sealed record Owned(int Elite, int Level, int Potential);

    internal static async Task<Match?> FindAsync(string stage, JArray roster, bool allowSupport, CancellationToken token, string[]? excludedFilenames = null)
    {
        var raid = stage.EndsWith("-Raid", StringComparison.Ordinal);
        var code = raid ? stage[..^5] : stage;
        var owned = new Dictionary<string, Owned>(StringComparer.Ordinal);
        foreach (var entry in roster.OfType<JObject>())
        {
            if (entry.Value<bool>("own") && entry.Value<string>("name") is { Length: > 0 } name)
            {
                owned[name] = new Owned(entry.Value<int>("elite"), entry.Value<int>("level"), entry.Value<int>("potential"));
            }
        }

        if (owned.Count == 0)
        {
            return null;
        }

        // 手填神秘代码和自动下载的作业所在目录不同，按文件名中的作业 ID 去重。
        var excludedIds = (excludedFilenames ?? []).Select(path => Path.GetFileNameWithoutExtension(path)).ToHashSet();
        var candidates = new Dictionary<int, Candidate>();
        var checkedIds = new HashSet<int>();
        for (var page = 1; page <= MaxPages; ++page)
        {
            token.ThrowIfCancellationRequested();
            var uri = new Uri($"{MaaUrls.PrtsPlusCopilotQuery}?document={Uri.EscapeDataString(code)}&page={page}&limit=50");
            using var listResponse = await Instances.HttpService.GetAsync(uri, token: token).ConfigureAwait(false);
            listResponse.EnsureSuccessStatusCode();
            var result = JObject.Parse(await listResponse.Content.ReadAsStringAsync(token).ConfigureAwait(false));
            if (result.Value<int>("status_code") != 200 || result["data"]?["data"] is not JArray entries)
            {
                throw new InvalidDataException("Invalid Copilot list");
            }

            foreach (var entry in entries.OfType<JObject>())
            {
                try
                {
                    var summary = entry.ToObject<CopilotHelper.PrtsCopilotModel.CopilotData>();
                    if (summary is not { Available: true, Id: > 0, Content: CopilotModel job } ||
                        excludedIds.Contains(summary.Id.ToString()) || summary.Dislike > summary.Like || !MatchesStage(job, code, raid) ||
                        !TryAssign(job, owned, allowSupport, out var support))
                    {
                        continue;
                    }

                    // 干员扫描无法确认模组。相同助战条件下，优先选择对指定模组依赖较少的作业。
                    var modules = job.Opers.Count(op => op.Requirements?.Module > 0)
                        + job.Groups.Count(group => group.Opers.All(op => op.Requirements?.Module > 0));
                    candidates.TryAdd(summary.Id, new Candidate(summary.Id, support != null, modules, summary.Like - summary.Dislike, job.Opers.Count + job.Groups.Count));
                }
                catch (JsonException)
                {
                    // 单条作业格式不兼容时继续检查其余候选。
                }
            }

            // 先按原有的两页候选排序。没有可用作业时再向后查，限制单次请求的页数和下载数。
            var hasMore = result["data"]?.Value<bool>("has_next") == true && page < MaxPages;
            if (hasMore && page % 2 != 0)
            {
                continue;
            }

            // 查询结果不含完整动作。下载后再次核验，防止作业在查询期间被修改。
            var batch = candidates.Values.Where(c => !checkedIds.Contains(c.Id))
                .OrderBy(c => c.NeedsSupport).ThenBy(c => c.Modules)
                .ThenByDescending(c => c.Likes).ThenBy(c => c.Count)
                .Take(Math.Min(hasMore ? 4 : MaxDownloads, MaxDownloads - checkedIds.Count));
            foreach (var candidate in batch)
            {
                token.ThrowIfCancellationRequested();
                checkedIds.Add(candidate.Id);
                var (status, response) = await CopilotHelper.RequestCopilotAsync(candidate.Id, token, showError: false).ConfigureAwait(false);
                if (status != CopilotHelper.PrtsStatus.Success || response?.Data is not { Available: true, Content: CopilotModel job } data ||
                    data.Id != candidate.Id || !MatchesStage(job, code, raid) || !IsAutomatic(job) ||
                    !TryAssign(job, owned, allowSupport, out var support) || candidate.NeedsSupport != (support != null))
                {
                    continue;
                }

                var dir = Path.Combine(PathsHelper.CacheDir, "reopen", "auto");
                Directory.CreateDirectory(dir);
                var filename = Path.Combine(dir, $"{candidate.Id}.json");
                var json = JsonConvert.SerializeObject(job, new JsonSerializerSettings { NullValueHandling = NullValueHandling.Ignore });
                await File.WriteAllTextAsync(filename, json, token).ConfigureAwait(false);
                return new Match(candidate.Id, filename, support);
            }

            if (!hasMore || checkedIds.Count >= MaxDownloads)
            {
                break;
            }
        }

        return null;
    }

    private static bool MatchesStage(CopilotModel job, string code, bool raid)
    {
        if (string.IsNullOrWhiteSpace(job.StageName) || DataHelper.FindMap(job.StageName)?.Code != code)
        {
            return false;
        }

        if (raid)
        {
            return job.Difficulty.HasFlag(CopilotModel.DifficultyFlags.Raid);
        }

        return !job.StageName.EndsWith("#f#", StringComparison.Ordinal) &&
            (job.Difficulty == CopilotModel.DifficultyFlags.None || job.Difficulty.HasFlag(CopilotModel.DifficultyFlags.Normal));
    }

    // 自动选取时排除需要手动操作、任意点击或滑动的脚本。
    private static bool IsAutomatic(CopilotModel job)
        => job.Actions is { Count: > 0 } && job.Actions.All(a => a != null && a.Type is
            "Deploy" or "Skill" or "Retreat" or "SpeedUp" or "BulletTime" or "SkillUsage" or
            "Output" or "SkillDaemon" or "ResetStopwatch" or "MoveCamera" or "SetUnitLocation" or
            "部署" or "技能" or "撤退" or "二倍速" or "子弹时间" or "技能用法" or "输出" or "摆完挂机") &&
            job.Actions.Any(a => a.Type is "Deploy" or "部署");

    private static bool TryAssign(CopilotModel job, Dictionary<string, Owned> owned, bool allowSupport, out string? support)
    {
        support = null;
        if (job.Opers == null || job.Groups == null || job.Opers.Count + job.Groups.Count is < 1 or > 13 ||
            job.Groups.Any(g => g == null || string.IsNullOrWhiteSpace(g.Name) || g.Opers is not { Count: > 0 }))
        {
            return false;
        }

        var groups = job.Opers.Select(op => new List<CopilotModel.Oper> { op }).Concat(job.Groups.Select(g => g.Opers)).ToList();
        foreach (var op in groups.SelectMany(g => g))
        {
            if (op == null || string.IsNullOrWhiteSpace(op.Name) || op.Skill is < 0 or > 3)
            {
                return false;
            }

            var req = op.Requirements ??= new CopilotModel.Requirements();

            // 和内核一致，从技能序号、专精和模组推导最低精英化等级。
            var elite = req.SkillLevel > 7 || req.Module > 0 ? 2 : req.SkillLevel > 4 ? 1 : 0;
            req.Elite = Math.Max(req.Elite, Math.Max(elite, op.Skill - 1));
        }

        bool Meets(CopilotModel.Oper op)
        {
            var req = op.Requirements!;
            return owned.TryGetValue(op.Name, out var actual) && actual.Potential >= req.Potentiality &&
                (actual.Elite > req.Elite || (actual.Elite == req.Elite && actual.Level >= req.Level));
        }

        // 增广路匹配保证同一名干员不能同时填两个组。先尝试全自有，再逐组尝试借一名。
        var assigned = new Dictionary<string, int>(StringComparer.Ordinal);
        bool Assign(int index, HashSet<string> seen, string? borrowed)
        {
            foreach (var op in groups[index])
            {
                if (op.Name == borrowed || !Meets(op) || !seen.Add(op.Name))
                {
                    continue;
                }

                if (!assigned.TryGetValue(op.Name, out var previous) || Assign(previous, seen, borrowed))
                {
                    assigned[op.Name] = index;
                    return true;
                }
            }

            return false;
        }

        bool Fit(int skip, string? borrowed)
        {
            assigned.Clear();
            for (var i = 0; i < groups.Count; i++)
            {
                if (i != skip && !Assign(i, [], borrowed))
                {
                    return false;
                }
            }

            return true;
        }

        if (groups.Count <= 12 && Fit(-1, null))
        {
            return true;
        }

        if (allowSupport)
        {
            for (var i = 0; i < groups.Count; ++i)
            {
                foreach (var op in groups[i])
                {
                    if (!Meets(op) && Fit(i, op.Name))
                    {
                        support = op.Name;
                        return true;
                    }
                }
            }
        }

        return false;
    }
}
