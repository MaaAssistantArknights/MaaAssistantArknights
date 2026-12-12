// <copyright file="OriginitePrtsService.cs" company="MaaAssistantArknights">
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
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Helper;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Serilog;

namespace MaaWpfGui.Services;

/// <summary>
/// PRTS Plus 关卡元数据加载、干员盒匹配评分与自动战斗作业下载服务。
/// </summary>
public sealed class OriginitePrtsService
{
    private const string PrtsApiBase = "https://prts.maa.plus";

    private static readonly ILogger _logger = Log.ForContext<OriginitePrtsService>();
    private static readonly UTF8Encoding _utf8NoBom = new(false);
    private static readonly Regex _stageParenRegex = new(@"[（(].*?[）)]", RegexOptions.Compiled);
    private static readonly Regex _epNumberRegex = new(@"^(?:H)?(\d{1,2})-", RegexOptions.Compiled);
    private static readonly Regex _safeFileCodeRegex = new(@"[^A-Za-z0-9_-]", RegexOptions.Compiled);

    private static readonly string[] _nonOperatorDeviceKeywords =
    [
        "装置", "中心", "榴弹", "箱", "祭坛", "炮", "车", "桩",
    ];

    private static readonly string[] _excludedCategoryOneKeywords =
    [
        "剿灭", "保全", "集成战略", "生息演算", "危机合约", "引航者", "悖论模拟", "卫戍协议",
    ];

    private static readonly Dictionary<string, string> _prtsHeaders = new() {
        ["Accept"] = "application/json",
        ["Origin"] = "https://prts.plus",
        ["Referer"] = "https://prts.plus/",
    };

    private readonly HashSet<string> _excludedEvents = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _excludedStagePrefixes = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, OwnedOperatorInfo> _ownedOpers = new(StringComparer.Ordinal);
    private readonly Dictionary<string, StageMeta> _stagesByCode = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, StageMeta> _allStagesByCode = new(StringComparer.OrdinalIgnoreCase);

    private int _maxMissingOpers = 1;
    private bool _ignoreOperBox;
    private bool _relaxedLevel;
    private bool _includeMainStory = true;
    private bool _includeSideStory = true;

    public int OwnedOperatorCount => _ownedOpers.Count;

    public int ActiveStageCount => _stagesByCode.Count;

    public IReadOnlyCollection<string> ExcludedEvents => _excludedEvents;

    public IReadOnlyDictionary<string, StageMeta> AllStagesByCode => _allStagesByCode;

    public static string NormalizeStageCode(string? rawCode)
    {
        if (string.IsNullOrWhiteSpace(rawCode))
        {
            return string.Empty;
        }

        string stripped = _stageParenRegex.Replace(rawCode, string.Empty).Trim().ToUpperInvariant();
        return stripped.Replace(" ", string.Empty, StringComparison.Ordinal);
    }

    public async Task InitializeAsync(
        int boxMatchMode,
        bool includeMainStory,
        bool includeSideStory,
        bool includeCurrentEvent,
        CancellationToken cancellationToken)
    {
        _excludedEvents.Clear();
        _excludedStagePrefixes.Clear();
        _stagesByCode.Clear();
        _allStagesByCode.Clear();

        if (!includeCurrentEvent)
        {
            _excludedEvents.Add("星星不愿入睡");
            var now = DateTimeOffset.Now;
            foreach (var (_, act) in Instances.StageManager.ActivityList)
            {
                if (act.Info.StartTimeUtc <= now && now <= act.Info.ExpireTimeUtc)
                {
                    if (!string.IsNullOrWhiteSpace(act.Info.StageName))
                    {
                        _excludedEvents.Add(act.Info.StageName.Trim());
                    }

                    foreach (var st in act.StageList)
                    {
                        var prefix = NormalizeStageCode(st.Value).Split('-')[0];
                        if (!string.IsNullOrWhiteSpace(prefix))
                        {
                            _excludedStagePrefixes.Add(prefix);
                        }
                    }
                }
            }
        }

        _maxMissingOpers = boxMatchMode switch {
            1 => 0,
            3 => 99,
            _ => 1,
        };
        _ignoreOperBox = boxMatchMode == 3;
        _relaxedLevel = boxMatchMode == 2;
        _includeMainStory = includeMainStory;
        _includeSideStory = includeSideStory;

        LoadOwnedOperators();
        await LoadLevelsAsync(cancellationToken).ConfigureAwait(false);
    }

    public StageMeta? GetStageMeta(string code)
    {
        var normalized = NormalizeStageCode(code);
        return _stagesByCode.GetValueOrDefault(normalized);
    }

    public async Task<List<CopilotCandidate>> QueryCandidatesAsync(
        string code,
        bool isRaid,
        ISet<int> excludedDocIds,
        CancellationToken cancellationToken,
        int limitPerStageId = 35)
    {
        var meta = GetStageMeta(code);
        if (meta is null)
        {
            return [];
        }

        List<string> queryStageIds = [];
        if (isRaid)
        {
            AddUniqueRange(queryStageIds, meta.ToughStageIds);
            AddUniqueRange(queryStageIds, meta.RaidStageIds);
            AddUniqueRange(queryStageIds, meta.NormalStageIds);
        }
        else
        {
            AddUniqueRange(queryStageIds, meta.NormalStageIds);
            AddUniqueRange(queryStageIds, meta.ToughStageIds);
        }

        Dictionary<int, JObject> rawItems = [];
        string[] orders = ["hot", "views"];
        foreach (var sid in queryStageIds)
        {
            foreach (var orderBy in orders)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var url = $"{PrtsApiBase}/copilot/query?level_keyword={Uri.EscapeDataString(sid)}&order_by={orderBy}&desc=true&page=1&limit={limitPerStageId}";
                var respText = await Instances.HttpService.GetStringAsync(new Uri(url), _prtsHeaders).ConfigureAwait(false);
                if (string.IsNullOrWhiteSpace(respText))
                {
                    continue;
                }

                try
                {
                    var root = JObject.Parse(respText);
                    if (root["data"]?["data"] is not JArray items)
                    {
                        continue;
                    }

                    foreach (var token in items)
                    {
                        if (token is not JObject itemObj)
                        {
                            continue;
                        }

                        int docId = itemObj["id"]?.Value<int>() ?? 0;
                        if (docId > 0 && !excludedDocIds.Contains(docId) && !rawItems.ContainsKey(docId))
                        {
                            rawItems[docId] = itemObj;
                        }
                    }
                }
                catch (Exception ex)
                {
                    _logger.Debug(ex, "Failed to parse PRTS Plus query response for {StageId}", sid);
                }
            }
        }

        HashSet<string> validStageIds = new(StringComparer.OrdinalIgnoreCase);
        validStageIds.UnionWith(meta.NormalStageIds);
        validStageIds.UnionWith(meta.RaidStageIds);
        validStageIds.UnionWith(meta.ToughStageIds);

        List<CopilotCandidate> candidates = [];
        foreach (var (docId, item) in rawItems)
        {
            if (item["available"]?.Value<bool>() == false)
            {
                continue;
            }

            JObject content;
            try
            {
                var contentStr = item["content"]?.ToString();
                if (string.IsNullOrWhiteSpace(contentStr))
                {
                    continue;
                }

                content = JObject.Parse(contentStr);
            }
            catch
            {
                continue;
            }

            string jobStage = (content["stage_name"]?.ToString() ?? string.Empty).Replace("#f#", string.Empty, StringComparison.Ordinal);
            if (validStageIds.Count > 0
                && !validStageIds.Contains(jobStage)
                && !string.Equals(NormalizeStageCode(jobStage), meta.Code, StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }

            int diff = content["difficulty"]?.Value<int>() ?? 0;
            var docInfo = content["doc"] as JObject;
            string title = docInfo?["title"]?.ToString() ?? string.Empty;
            string details = docInfo?["details"]?.ToString() ?? string.Empty;
            string combinedText = $"{title}\n{details}";

            if (isRaid)
            {
                if (diff == 1 && !jobStage.StartsWith("tough_", StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }
            }
            else
            {
                if (diff == 2
                    && !combinedText.Contains("通用", StringComparison.Ordinal)
                    && !combinedText.Contains("普通", StringComparison.Ordinal))
                {
                    continue;
                }
            }

            List<string> missing;
            List<string> underleveled;
            int operCount;
            double boxFitness;
            if (_ignoreOperBox)
            {
                missing = [];
                underleveled = [];
                operCount = ((content["opers"] as JArray)?.Count ?? 0) + ((content["groups"] as JArray)?.Count ?? 0);
                boxFitness = 1.0;
            }
            else
            {
                (missing, underleveled, operCount, boxFitness) = EvaluateJob(content);
                if (missing.Count > _maxMissingOpers)
                {
                    continue;
                }
            }

            int like = item["like"]?.Value<int>() ?? 0;
            int dislike = item["dislike"]?.Value<int>() ?? 0;
            int views = item["views"]?.Value<int>() ?? 0;
            double hotScore = item["hot_score"]?.Value<double>() ?? 0.0;
            double ratingRatio = item["rating_ratio"]?.Value<double>() ?? 0.0;
            if (like + dislike > 0 && ratingRatio == 0.0)
            {
                ratingRatio = (double)like / (like + dislike);
            }

            if ((like + dislike) >= 8 && ratingRatio < 0.65)
            {
                continue;
            }

            double diffBonus = 0.0;
            if (isRaid)
            {
                bool explicitRaidText = jobStage.StartsWith("tough_", StringComparison.OrdinalIgnoreCase)
                    || combinedText.Contains("突袭", StringComparison.Ordinal)
                    || combinedText.Contains("磨难", StringComparison.Ordinal)
                    || combinedText.Contains("险地", StringComparison.Ordinal);
                if (explicitRaidText)
                {
                    diffBonus = 22.0;
                }
                else if (diff is 2 or 3)
                {
                    diffBonus = 12.0;
                }
            }
            else if (diff is 1 or 3)
            {
                diffBonus = 10.0;
            }

            double afkBonus = (combinedText.Contains("摆完挂机", StringComparison.Ordinal)
                || title.Contains("挂机", StringComparison.Ordinal)
                || combinedText.Contains("解放双手", StringComparison.Ordinal))
                ? 8.0
                : 0.0;

            double zeroMissingBonus = missing.Count == 0 ? 40.0 : 0.0;
            double popularity = Math.Log10(Math.Max(1.0, (like * 5.0) + (views * 0.1) + hotScore));
            double score = zeroMissingBonus
                + (boxFitness * 25.0)
                - (underleveled.Count * 3.0)
                + diffBonus
                + (ratingRatio * 12.0)
                + Math.Min(15.0, popularity * 3.2)
                + afkBonus
                + Math.Max(0.0, (10 - operCount) * 0.4);

            candidates.Add(new CopilotCandidate {
                DocId = docId,
                Title = title,
                Uploader = item["uploader"]?.ToString() ?? string.Empty,
                StageName = jobStage,
                Difficulty = diff,
                Like = like,
                Views = views,
                MissingOpers = missing,
                UnderleveledOpers = underleveled,
                OperCount = operCount,
                Score = Math.Round(score, 2),
            });
        }

        candidates.Sort((a, b) => b.Score.CompareTo(a.Score));
        return candidates;
    }

    public async Task<string> DownloadJobJsonAsync(
        CopilotCandidate candidate,
        string code,
        bool isRaid,
        CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        string copilotDir = Path.Combine(PathsHelper.ConfigDir, "copilot");
        Directory.CreateDirectory(copilotDir);

        string modeTag = isRaid ? "raid" : "normal";
        string safeCode = _safeFileCodeRegex.Replace(code, "_");
        string outPath = Path.Combine(copilotDir, $"{safeCode}_{modeTag}_{candidate.DocId}.json");
        if (File.Exists(outPath) && new FileInfo(outPath).Length > 100)
        {
            return outPath;
        }

        var url = new Uri($"{PrtsApiBase}/copilot/get/{candidate.DocId}");
        var respText = await Instances.HttpService.GetStringAsync(url, _prtsHeaders).ConfigureAwait(false);
        if (string.IsNullOrWhiteSpace(respText))
        {
            throw new IOException($"PRTS Plus returned empty content for job #{candidate.DocId}");
        }

        var root = JObject.Parse(respText);
        var contentStr = root["data"]?["content"]?.ToString();
        if (string.IsNullOrWhiteSpace(contentStr))
        {
            throw new InvalidDataException($"PRTS Plus job #{candidate.DocId} contains no content field");
        }

        var jobObj = JObject.Parse(contentStr);
        if (string.IsNullOrWhiteSpace(jobObj["minimum_required"]?.ToString()))
        {
            jobObj["minimum_required"] = "v4.0.0";
        }

        if (jobObj["actions"] is JArray actions)
        {
            foreach (var token in actions)
            {
                if (token is not JObject act)
                {
                    continue;
                }

                string actType = act["type"]?.ToString() ?? "Deploy";
                if (actType is "Click" or "点击" && act["rect"] is not null && act["location"] is not null)
                {
                    act.Remove("location");
                }
            }
        }

        if (isRaid && (jobObj["difficulty"]?.Value<int>() ?? 0) == 0)
        {
            jobObj["difficulty"] = 3;
        }

        await File.WriteAllTextAsync(outPath, jobObj.ToString(Formatting.Indented), _utf8NoBom, cancellationToken).ConfigureAwait(false);
        return outPath;
    }

    private static void AddUniqueRange(List<string> target, IEnumerable<string> items)
    {
        foreach (var item in items)
        {
            if (!target.Contains(item, StringComparer.OrdinalIgnoreCase))
            {
                target.Add(item);
            }
        }
    }

    private void LoadOwnedOperators()
    {
        _ownedOpers.Clear();
        var path = OperBoxAssistHelper.OperBoxDataJsonPath;
        if (!File.Exists(path))
        {
            return;
        }

        try
        {
            var data = JObject.Parse(File.ReadAllText(path, Encoding.UTF8));
            if (data["own_opers"] is not JArray ownOpers)
            {
                return;
            }

            foreach (var token in ownOpers)
            {
                if (token is not JObject op || op["own"]?.Value<bool>() != true)
                {
                    continue;
                }

                var name = op["name"]?.ToString();
                if (string.IsNullOrWhiteSpace(name))
                {
                    continue;
                }

                _ownedOpers[name] = new OwnedOperatorInfo(
                    Elite: op["elite"]?.Value<int>() ?? 0,
                    Level: op["level"]?.Value<int>() ?? 1,
                    Rarity: op["rarity"]?.Value<int>() ?? 6);
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to parse OperBoxData.json at {Path}", path);
        }
    }

    private async Task LoadLevelsAsync(CancellationToken cancellationToken)
    {
        _stagesByCode.Clear();
        _allStagesByCode.Clear();

        Directory.CreateDirectory(PathsHelper.CacheDir);
        string cachePath = Path.Combine(PathsHelper.CacheDir, "prts_levels.json");
        JArray? rawLevels = null;

        if (File.Exists(cachePath) && (DateTime.UtcNow - File.GetLastWriteTimeUtc(cachePath)) < TimeSpan.FromHours(24))
        {
            try
            {
                rawLevels = JArray.Parse(await File.ReadAllTextAsync(cachePath, Encoding.UTF8, cancellationToken).ConfigureAwait(false));
            }
            catch (Exception ex)
            {
                _logger.Debug(ex, "Ignored invalid cached prts_levels.json");
            }
        }

        if (rawLevels is null || rawLevels.Count == 0)
        {
            var respText = await Instances.HttpService.GetStringAsync(new Uri($"{PrtsApiBase}/arknights/level"), _prtsHeaders).ConfigureAwait(false);
            if (!string.IsNullOrWhiteSpace(respText))
            {
                var payload = JObject.Parse(respText);
                rawLevels = payload["data"] as JArray;
                if (rawLevels is { Count: > 0 })
                {
                    await File.WriteAllTextAsync(cachePath, rawLevels.ToString(Formatting.Indented), _utf8NoBom, cancellationToken).ConfigureAwait(false);
                }
            }
            else if (File.Exists(cachePath))
            {
                rawLevels = JArray.Parse(await File.ReadAllTextAsync(cachePath, Encoding.UTF8, cancellationToken).ConfigureAwait(false));
            }
        }

        rawLevels ??= [];

        Dictionary<string, string> localStageMap = new(StringComparer.OrdinalIgnoreCase);
        string localStagesPath = Path.Combine(PathsHelper.ResourceDir, "stages.json");
        if (File.Exists(localStagesPath))
        {
            try
            {
                var localArr = JArray.Parse(await File.ReadAllTextAsync(localStagesPath, Encoding.UTF8, cancellationToken).ConfigureAwait(false));
                foreach (var item in localArr)
                {
                    string c = (item["code"]?.ToString() ?? string.Empty).Trim().ToUpperInvariant();
                    string sid = (item["stageId"]?.ToString() ?? string.Empty).Trim();
                    if (!string.IsNullOrEmpty(c) && !string.IsNullOrEmpty(sid))
                    {
                        localStageMap[c] = sid;
                    }
                }
            }
            catch (Exception ex)
            {
                _logger.Debug(ex, "Failed to parse local stages.json");
            }
        }

        foreach (var token in rawLevels)
        {
            if (token is not JObject entry)
            {
                continue;
            }

            string catOne = entry["cat_one"]?.ToString() ?? string.Empty;
            string catTwo = entry["cat_two"]?.ToString() ?? string.Empty;
            string rawCode = entry["cat_three"]?.ToString() ?? string.Empty;
            string stageId = entry["stage_id"]?.ToString() ?? string.Empty;
            string name = entry["name"]?.ToString() ?? string.Empty;

            if (string.IsNullOrWhiteSpace(rawCode) || string.IsNullOrWhiteSpace(stageId))
            {
                continue;
            }

            if (_excludedEvents.Count > 0 && _excludedEvents.Any(ev => catTwo.Contains(ev, StringComparison.OrdinalIgnoreCase)))
            {
                continue;
            }

            if (stageId.StartsWith("easy_", StringComparison.OrdinalIgnoreCase)
                || stageId.EndsWith("#s", StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }

            if (_excludedCategoryOneKeywords.Any(skip => catOne.Contains(skip, StringComparison.Ordinal)))
            {
                continue;
            }

            string code = NormalizeStageCode(rawCode);
            if (string.IsNullOrEmpty(code)
                || !code.Contains('-', StringComparison.Ordinal)
                || code.StartsWith("TR-", StringComparison.OrdinalIgnoreCase)
                || code.Contains("-TR-", StringComparison.OrdinalIgnoreCase)
                || code.Contains("-ST-", StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }

            if (_excludedStagePrefixes.Count > 0 && _excludedStagePrefixes.Contains(code.Split('-')[0]))
            {
                continue;
            }

            bool isMainCat = catOne == "主题曲"
                || stageId.StartsWith("main_", StringComparison.OrdinalIgnoreCase)
                || stageId.StartsWith("sub_", StringComparison.OrdinalIgnoreCase)
                || stageId.StartsWith("tough_", StringComparison.OrdinalIgnoreCase)
                || stageId.StartsWith("hard_", StringComparison.OrdinalIgnoreCase);

            int epNum = -1;
            var epMatch = _epNumberRegex.Match(code);
            if (epMatch.Success && int.TryParse(epMatch.Groups[1].Value, out var parsedEp))
            {
                epNum = parsedEp;
            }

            bool isEp10To14 = epNum is >= 10 and <= 14 && !code.StartsWith('H');
            bool isEp15Plus = epNum >= 15 && !code.StartsWith('H');

            if (!_allStagesByCode.ContainsKey(code))
            {
                _allStagesByCode[code] = new StageMeta {
                    Code = code,
                    Name = name,
                    CategoryOne = isMainCat ? "主题曲" : catOne,
                    CategoryTwo = catTwo,
                    IsEp10To14 = isEp10To14,
                    IsEp15Plus = isEp15Plus,
                };
            }

            if ((isMainCat && !_includeMainStory) || (!isMainCat && !_includeSideStory))
            {
                continue;
            }

            if (!_stagesByCode.TryGetValue(code, out var meta))
            {
                meta = new StageMeta {
                    Code = code,
                    Name = name,
                    CategoryOne = isMainCat ? "主题曲" : catOne,
                    CategoryTwo = catTwo,
                    IsEp10To14 = isEp10To14,
                    IsEp15Plus = isEp15Plus,
                };
                _stagesByCode[code] = meta;
            }

            if (stageId.EndsWith("#f#", StringComparison.OrdinalIgnoreCase))
            {
                string baseSid = stageId[..^3];
                if (!meta.RaidStageIds.Contains(baseSid, StringComparer.OrdinalIgnoreCase))
                {
                    meta.RaidStageIds.Add(baseSid);
                }

                meta.HasRaidOriginite = true;
            }
            else if (stageId.StartsWith("tough_", StringComparison.OrdinalIgnoreCase))
            {
                if (!meta.ToughStageIds.Contains(stageId, StringComparer.OrdinalIgnoreCase))
                {
                    meta.ToughStageIds.Add(stageId);
                }

                meta.HasRaidOriginite = true;
            }
            else
            {
                if (!meta.NormalStageIds.Contains(stageId, StringComparer.OrdinalIgnoreCase))
                {
                    meta.NormalStageIds.Add(stageId);
                }
            }

            if (meta.IsEp15Plus && stageId.StartsWith("main_", StringComparison.OrdinalIgnoreCase))
            {
                meta.HasRaidOriginite = true;
            }
        }

        foreach (var (code, sid) in localStageMap)
        {
            if (_stagesByCode.TryGetValue(code, out var meta)
                && !meta.NormalStageIds.Contains(sid, StringComparer.OrdinalIgnoreCase))
            {
                meta.NormalStageIds.Add(sid);
            }
        }
    }

    private (bool Usable, bool ExactLevel, double Quality) CheckSingleOperator(JObject reqOp)
    {
        string name = reqOp["name"]?.ToString() ?? string.Empty;
        if (string.IsNullOrWhiteSpace(name))
        {
            return (true, true, 1.0);
        }

        if (!_ownedOpers.TryGetValue(name, out var owned))
        {
            if (_nonOperatorDeviceKeywords.Any(kw => name.Contains(kw, StringComparison.Ordinal)))
            {
                return (true, true, 1.0);
            }

            return (false, false, 0.0);
        }

        int skillIdx = reqOp["skill"]?.Value<int>() ?? 1;
        if (skillIdx <= 0)
        {
            skillIdx = 1;
        }

        var reqs = reqOp["requirements"] as JObject;
        int reqElite = reqs?["elite"]?.Value<int>() ?? 0;
        int reqLevel = Math.Max(1, reqs?["level"]?.Value<int>() ?? 1);
        int reqModule = reqs?["module"]?.Value<int>() ?? 0;
        double modulePenalty = reqModule > 0 ? 0.18 : 0.0;

        if (skillIdx == 3 && owned.Rarity >= 4)
        {
            reqElite = Math.Max(reqElite, 2);
        }
        else if (skillIdx == 2 && owned.Rarity >= 3)
        {
            reqElite = Math.Max(reqElite, 1);
        }

        if (reqElite == 0 && owned.Rarity == 6 && skillIdx == 3)
        {
            reqElite = 2;
        }

        if (owned.Elite < reqElite)
        {
            return (false, false, 0.0);
        }

        if (owned.Elite > reqElite || owned.Level >= reqLevel)
        {
            return (true, reqModule == 0, Math.Max(0.65, 1.0 - modulePenalty));
        }

        int levelGap = reqLevel - owned.Level;
        if (_relaxedLevel)
        {
            return (true, false, Math.Max(0.50, 1.0 - (Math.Max(0, levelGap) / 100.0)));
        }

        if (owned.Elite == 2 && owned.Level >= 40 && levelGap <= 35)
        {
            return (true, false, Math.Max(0.55, 1.0 - (levelGap / 90.0)));
        }

        if (owned.Elite == 1 && owned.Level >= 40 && levelGap <= 25)
        {
            return (true, false, Math.Max(0.55, 1.0 - (levelGap / 70.0)));
        }

        if (owned.Elite == 0 && levelGap <= 20)
        {
            return (true, false, 0.7);
        }

        return (false, false, 0.0);
    }

    private (List<string> Missing, List<string> Underleveled, int TotalSlots, double Fitness) EvaluateJob(JObject content)
    {
        List<string> missing = [];
        List<string> underleveled = [];
        var opers = content["opers"] as JArray;
        var groups = content["groups"] as JArray;
        int totalSlots = (opers?.Count ?? 0) + (groups?.Count ?? 0);
        if (totalSlots == 0)
        {
            return ([], [], 0, 1.0);
        }

        double qualitySum = 0.0;
        if (opers is not null)
        {
            foreach (var token in opers)
            {
                if (token is not JObject op)
                {
                    continue;
                }

                var (usable, exact, quality) = CheckSingleOperator(op);
                string opName = op["name"]?.ToString() ?? "?";
                if (!usable)
                {
                    missing.Add(opName);
                }
                else
                {
                    qualitySum += quality;
                    if (!exact)
                    {
                        underleveled.Add(opName);
                    }
                }
            }
        }

        if (groups is not null)
        {
            foreach (var token in groups)
            {
                if (token is not JObject grp)
                {
                    continue;
                }

                string grpName = grp["name"]?.ToString() ?? "干员组";
                if (grp["opers"] is not JArray grpOpers || grpOpers.Count == 0)
                {
                    totalSlots--;
                    continue;
                }

                bool bestUsable = false;
                bool bestExact = false;
                double bestQuality = 0.0;
                foreach (var gToken in grpOpers)
                {
                    if (gToken is not JObject gop)
                    {
                        continue;
                    }

                    var (usable, exact, quality) = CheckSingleOperator(gop);
                    if (usable && quality > bestQuality)
                    {
                        bestUsable = true;
                        bestExact = exact;
                        bestQuality = quality;
                        if (exact)
                        {
                            break;
                        }
                    }
                }

                if (!bestUsable)
                {
                    missing.Add($"[{grpName}]");
                }
                else
                {
                    qualitySum += bestQuality;
                    if (!bestExact)
                    {
                        underleveled.Add($"[{grpName}]");
                    }
                }
            }
        }

        int normSlots = Math.Max(1, totalSlots);
        return (missing, underleveled, normSlots, qualitySum / normSlots);
    }

    public sealed class StageMeta
    {
        public required string Code { get; init; }

        public required string Name { get; init; }

        public required string CategoryOne { get; init; }

        public required string CategoryTwo { get; init; }

        public List<string> NormalStageIds { get; } = [];

        public List<string> RaidStageIds { get; } = [];

        public List<string> ToughStageIds { get; } = [];

        public bool HasRaidOriginite { get; set; }

        public bool IsEp10To14 { get; init; }

        public bool IsEp15Plus { get; init; }
    }

    public sealed class CopilotCandidate
    {
        public required int DocId { get; init; }

        public required string Title { get; init; }

        public required string Uploader { get; init; }

        public required string StageName { get; init; }

        public required int Difficulty { get; init; }

        public required int Like { get; init; }

        public required int Views { get; init; }

        public required List<string> MissingOpers { get; init; }

        public required List<string> UnderleveledOpers { get; init; }

        public required int OperCount { get; init; }

        public required double Score { get; init; }
    }

    private readonly record struct OwnedOperatorInfo(int Elite, int Level, int Rarity);
}
