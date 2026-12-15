// <copyright file="OriginiteStageCatalog.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Helper;
using Newtonsoft.Json.Linq;
using Serilog;

namespace MaaWpfGui.Services;

/// <summary>
/// 离线至纯源石关卡目录（仅匹配主线与常驻插曲/别传，不匹配当期限时活动）。
/// </summary>
public class OriginiteStageCatalog
{
    private static readonly ILogger _logger = Log.ForContext<OriginiteStageCatalog>();
    private static readonly Regex _stageParenRegex = new(@"[（(].*?[）)]", RegexOptions.Compiled);
    private static readonly Regex _epNumberRegex = new(@"^(?:[A-Z]{0,3})(\d+)-", RegexOptions.Compiled);
    private static readonly Regex _epGroupKeyRegex = new(@"^EP_(\d+)$", RegexOptions.Compiled);
    private static readonly Regex _unlockCodeTokenRegex = new(@"(?<![A-Za-z0-9-])([A-Za-z0-9]+(?:-[A-Za-z0-9]+)+)(?![A-Za-z0-9-])", RegexOptions.Compiled);

    private readonly List<CollectionMeta> _collections = [];
    private readonly List<CollectionMeta> _activeCollections = [];
    private readonly Dictionary<string, CollectionMeta> _collectionsById = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, StageMeta> _primaryStagesByCode = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _excludedEvents = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _excludedStagePrefixes = new(StringComparer.OrdinalIgnoreCase);

    private bool _includeMainStory = true;
    private bool _includeSideStory = true;

    public IReadOnlyCollection<string> ExcludedEvents => _excludedEvents;

    public IReadOnlyList<CollectionMeta> ActiveCollections => _activeCollections;

    public int ActiveStageCount { get; private set; }

    public int ActiveCollectionCount => _activeCollections.Count;

    public int TotalActiveOriginite { get; private set; }

    public static string NormalizeStageCode(string? rawCode)
    {
        if (string.IsNullOrWhiteSpace(rawCode))
        {
            return string.Empty;
        }

        string stripped = _stageParenRegex.Replace(rawCode, string.Empty).Trim().ToUpperInvariant();
        return stripped.Replace(" ", string.Empty, StringComparison.Ordinal);
    }

    public static string NormalizeTitleKey(string? rawTitle)
    {
        if (string.IsNullOrWhiteSpace(rawTitle))
        {
            return string.Empty;
        }

        var sb = new StringBuilder(rawTitle.Length);
        foreach (char ch in rawTitle)
        {
            if (char.IsLetterOrDigit(ch))
            {
                sb.Append(char.ToUpperInvariant(ch));
            }
        }

        return sb.ToString();
    }

    public void Initialize(bool includeMainStory, bool includeSideStory)
    {
        _includeMainStory = includeMainStory;
        _includeSideStory = includeSideStory;
        _collections.Clear();
        _activeCollections.Clear();
        _collectionsById.Clear();
        _primaryStagesByCode.Clear();
        _excludedEvents.Clear();
        _excludedStagePrefixes.Clear();
        ActiveStageCount = 0;
        TotalActiveOriginite = 0;

        // 始终排除当期限时活动（当期活动不进入乐章收录巡检匹配）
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
                    string prefix = NormalizeStageCode(st.Value).Split('-')[0];
                    if (!string.IsNullOrWhiteSpace(prefix))
                    {
                        _excludedStagePrefixes.Add(prefix);
                    }
                }
            }
        }

        string cacheCatalogPath = Path.Combine(PathsHelper.CacheDir, "resource", "originite_stages.json");
        string builtinCatalogPath = Path.Combine(PathsHelper.ResourceDir, "originite_stages.json");
        string targetPath = File.Exists(cacheCatalogPath) ? cacheCatalogPath : builtinCatalogPath;
        if (!File.Exists(targetPath))
        {
            _logger.Warning("Originite stage catalog file not found at {Path}", targetPath);
            return;
        }

        try
        {
            var root = JObject.Parse(File.ReadAllText(targetPath, Encoding.UTF8));
            if (root["collections"] is not JArray colsArr)
            {
                return;
            }

            foreach (var colTok in colsArr.OfType<JObject>())
            {
                string id = colTok["id"]?.ToString() ?? string.Empty;
                string title = colTok["title"]?.ToString() ?? string.Empty;
                string category = colTok["category"]?.ToString() ?? "sidestory";
                if (string.IsNullOrWhiteSpace(title)
                    || string.Equals(category, "story", StringComparison.OrdinalIgnoreCase)
                    || colTok["stages"] is not JArray stArr)
                {
                    continue;
                }

                if (_excludedEvents.Count > 0 && _excludedEvents.Any(ev => title.Contains(ev, StringComparison.OrdinalIgnoreCase)))
                {
                    continue;
                }

                bool isMainCat = string.Equals(category, "main", StringComparison.OrdinalIgnoreCase);
                List<StageMeta> stages = new(stArr.Count);
                int orderIdx = 0;
                foreach (var rowTok in stArr.OfType<JArray>())
                {
                    if (rowTok.Count < 7)
                    {
                        continue;
                    }

                    string code = NormalizeStageCode(rowTok[0]?.ToString());
                    if (string.IsNullOrEmpty(code))
                    {
                        continue;
                    }

                    if (!isMainCat && _excludedStagePrefixes.Count > 0 && _excludedStagePrefixes.Contains(code.Split('-')[0]))
                    {
                        continue;
                    }

                    string name = rowTok[1]?.ToString() ?? string.Empty;
                    string stageId = rowTok[2]?.ToString() ?? string.Empty;
                    string kind = rowTok[3]?.ToString() ?? "combat";
                    int normalOp = rowTok[4]?.Value<int>() ?? 0;
                    int extraOp = rowTok[5]?.Value<int>() ?? 0;
                    string extraMode = rowTok[6]?.ToString() ?? "none";
                    string normalUnlock = rowTok.Count >= 9 ? (rowTok[7]?.ToString() ?? string.Empty) : string.Empty;
                    string extraUnlock = rowTok.Count >= 9 ? (rowTok[8]?.ToString() ?? string.Empty) : string.Empty;

                    var (isEp10To14, isEp15Plus) = DetectMainEpisodeFlags(code, isMainCat, kind);
                    var stageMeta = new StageMeta(
                        Code: code,
                        Name: name,
                        StageId: stageId,
                        CollectionId: id,
                        CollectionTitle: title,
                        Category: category,
                        Kind: kind,
                        NormalOp: normalOp,
                        ExtraOp: extraOp,
                        ExtraMode: extraMode,
                        NormalUnlock: normalUnlock,
                        ExtraUnlock: extraUnlock,
                        OrderIndex: orderIdx++,
                        IsEp10To14: isEp10To14,
                        IsEp15Plus: isEp15Plus);

                    stages.Add(stageMeta);
                    _primaryStagesByCode.TryAdd(code, stageMeta);
                }

                if (stages.Count == 0)
                {
                    continue;
                }

                var (catalogMaxStars, outerCardMaxStars) = ComputeCatalogMaxStars(id, stages);
                int normalOpSum = stages.Sum(s => s.NormalOp);
                int extraOpSum = stages.Sum(s => s.ExtraOp);
                var transitivePrereqs = BuildTransitivePrerequisites(stages);
                var colMeta = new CollectionMeta(
                    Id: id,
                    Title: title,
                    NormalizedTitle: NormalizeTitleKey(title),
                    Category: category,
                    CatalogMaxStars: catalogMaxStars,
                    OuterCardMaxStars: outerCardMaxStars,
                    NormalOriginite: normalOpSum,
                    ExtraOriginite: extraOpSum,
                    TotalOriginite: normalOpSum + extraOpSum,
                    Stages: stages,
                    TransitivePrerequisitesByStage: transitivePrereqs);

                _collections.Add(colMeta);
                if (!string.IsNullOrEmpty(id))
                {
                    _collectionsById[id] = colMeta;
                }

                if (IsCategoryEnabled(isMainCat))
                {
                    _activeCollections.Add(colMeta);
                    ActiveStageCount += stages.Count(s => s.HasAnyOriginite);
                    TotalActiveOriginite += colMeta.TotalOriginite;
                }
            }
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Failed to load Originite stage catalog from {Path}", targetPath);
        }
    }

    public CollectionMeta? FindCollection(
        string? collectionTitle,
        int hintMaxStars = 0,
        bool? hintIsMain = null,
        string? mapGroupKey = null)
    {
        if (!string.IsNullOrWhiteSpace(mapGroupKey))
        {
            var byGroup = FindCollectionByGroupKey(mapGroupKey);
            if (byGroup is not null && string.IsNullOrWhiteSpace(collectionTitle))
            {
                return byGroup;
            }
        }

        string normQuery = NormalizeTitleKey(collectionTitle);
        if (normQuery.Length >= 2)
        {
            var exact = _collections
                .FirstOrDefault(c => string.Equals(c.NormalizedTitle, normQuery, StringComparison.OrdinalIgnoreCase));
            if (exact is not null)
            {
                return exact;
            }

            var partial = _collections
                .Where(c => c.NormalizedTitle.Length >= 2
                    && (c.NormalizedTitle.Contains(normQuery, StringComparison.OrdinalIgnoreCase)
                        || normQuery.Contains(c.NormalizedTitle, StringComparison.OrdinalIgnoreCase)))
                .OrderByDescending(c => hintMaxStars > 1 && (c.CatalogMaxStars == hintMaxStars || c.OuterCardMaxStars == hintMaxStars) ? 1 : 0)
                .ThenByDescending(c => hintIsMain.HasValue && c.IsMainCategory == hintIsMain.Value ? 1 : 0)
                .ThenByDescending(c => c.NormalizedTitle.Length)
                .FirstOrDefault();
            if (partial is not null)
            {
                return partial;
            }

            // 容忍 OCR 简繁异体或单字误识（例如“苦难搖篮” -> “苦难摇篮”）
            if (normQuery.Length >= 3)
            {
                CollectionMeta? bestFuzzy = null;
                double bestScore = 0;
                foreach (var c in _collections)
                {
                    if (hintIsMain.HasValue && c.IsMainCategory != hintIsMain.Value)
                    {
                        continue;
                    }

                    int common = CountPositionalOrSharedChars(normQuery, c.NormalizedTitle);
                    int denom = Math.Max(normQuery.Length, c.NormalizedTitle.Length);
                    double ratio = denom > 0 ? (double)common / denom : 0;
                    if (hintMaxStars > 1 && (c.CatalogMaxStars == hintMaxStars || c.OuterCardMaxStars == hintMaxStars))
                    {
                        ratio += 0.20;
                    }

                    if (ratio >= 0.74 && ratio > bestScore)
                    {
                        bestScore = ratio;
                        bestFuzzy = c;
                    }
                }

                if (bestFuzzy is not null)
                {
                    return bestFuzzy;
                }
            }
        }

        if (!string.IsNullOrWhiteSpace(mapGroupKey))
        {
            var byGroup = FindCollectionByGroupKey(mapGroupKey);
            if (byGroup is not null)
            {
                return byGroup;
            }
        }

        // 若标题 OCR 完全失败但主线章节星数上限唯一（如 44/46/53/70/152/144/162/168/183/180/78/77），按分类+星数上限唯一定位
        if (hintMaxStars > 1 && hintIsMain.HasValue)
        {
            var sameMax = _collections
                .Where(c => c.IsMainCategory == hintIsMain.Value
                    && (c.CatalogMaxStars == hintMaxStars || c.OuterCardMaxStars == hintMaxStars))
                .ToList();
            if (sameMax.Count == 1)
            {
                return sameMax[0];
            }
        }

        return null;
    }

    // 严格以内置离线关卡目录为准匹配关卡：当已知当前所属章节/活动时，仅允许匹配该章节/活动名下的关卡，杜绝跨章串号。
    public StageMeta? ResolveStage(
        string? rawCode,
        CollectionMeta? lockedCollection,
        bool includeFilteredCategories = false)
    {
        string code = NormalizeStageCode(rawCode);
        if (string.IsNullOrEmpty(code))
        {
            return null;
        }

        StageMeta? found;
        if (lockedCollection is not null)
        {
            found = lockedCollection.Stages.FirstOrDefault(s => string.Equals(s.Code, code, StringComparison.OrdinalIgnoreCase));
            if (found is null && !lockedCollection.IsMainCategory)
            {
                found = TryResolveSideStoryClippedStage(code, lockedCollection);
            }
        }
        else
        {
            _primaryStagesByCode.TryGetValue(code, out found);
        }

        if (found is null)
        {
            return null;
        }

        if (!includeFilteredCategories && !IsCategoryEnabled(found.IsMainCategory))
        {
            return null;
        }

        return found;
    }

    private static StageMeta? TryResolveSideStoryClippedStage(string code, CollectionMeta lockedCollection)
    {
        // 已锁定具体常驻插曲/别传时，兼容铭牌左缘首字母被截断或形近误识（如 BB-EX-2 -> 3B-EX-2/B-EX-2、HE-EX-1 -> IE-EX-1/EX-1、WB-ST-3 -> NB-ST-3）
        ReadOnlySpan<string> markers = ["-EX-", "-ST-", "-TR-", "-HX-", "-MO-", "-S-"];
        foreach (string marker in markers)
        {
            int idx = code.IndexOf(marker, StringComparison.OrdinalIgnoreCase);
            if (idx < 0 && code.StartsWith(marker[1..], StringComparison.OrdinalIgnoreCase))
            {
                string withHyphen = "-" + code;
                var directMatches = lockedCollection.Stages
                    .Where(s => s.Code.EndsWith(withHyphen, StringComparison.OrdinalIgnoreCase))
                    .ToList();
                if (directMatches.Count == 1)
                {
                    return directMatches[0];
                }
            }
            else if (idx >= 0 && idx <= 4)
            {
                string suffix = code[idx..];
                var suffixMatches = lockedCollection.Stages
                    .Where(s => s.Code.EndsWith(suffix, StringComparison.OrdinalIgnoreCase))
                    .ToList();
                if (suffixMatches.Count == 1)
                {
                    return suffixMatches[0];
                }
            }
        }

        return null;
    }

    private static int CountPositionalOrSharedChars(string a, string b)
    {
        int minLen = Math.Min(a.Length, b.Length);
        int posMatches = 0;
        for (int i = 0; i < minLen; i++)
        {
            if (char.ToUpperInvariant(a[i]) == char.ToUpperInvariant(b[i]))
            {
                posMatches++;
            }
        }

        int shared = a.Count(ch => b.Contains(ch, StringComparison.OrdinalIgnoreCase));
        return Math.Max(posMatches, shared);
    }

    private static (int OriginiteMaxStars, int OuterCardMaxStars) ComputeCatalogMaxStars(string collectionId, IReadOnlyList<StageMeta> stages)
    {
        if (string.Equals(collectionId, "EP09", StringComparison.OrdinalIgnoreCase))
        {
            return (152, 152);
        }

        bool isEp10To14 = collectionId is "EP10" or "EP11" or "EP12" or "EP13" or "EP14";
        int originiteStars = 0;
        int outerStars = 0;
        foreach (var s in stages)
        {
            if (s.IsStoryOrTutorial)
            {
                continue;
            }

            int pts = isEp10To14
                ? (s.Kind == "hell" ? 3 : (s.HasRaidOriginite ? 9 : 3))
                : (3 + (s.HasRaidOriginite ? 1 : 0));
            outerStars += pts;
            if (s.HasAnyOriginite)
            {
                originiteStars += pts;
            }
        }

        return (originiteStars > 0 ? originiteStars : outerStars, outerStars);
    }

    private static (bool IsEp10To14, bool IsEp15Plus) DetectMainEpisodeFlags(string code, bool isMainCat, string kind)
    {
        if (!isMainCat || kind != "combat")
        {
            return (false, false);
        }

        var m = _epNumberRegex.Match(code);
        if (!m.Success || !int.TryParse(m.Groups[1].Value, out int ep))
        {
            return (false, false);
        }

        return (ep is >= 10 and <= 14, ep >= 15);
    }

    private CollectionMeta? FindCollectionByGroupKey(string mapGroupKey)
    {
        var epM = _epGroupKeyRegex.Match(mapGroupKey);
        if (epM.Success && int.TryParse(epM.Groups[1].Value, out int epNum))
        {
            string epId = $"EP{epNum:D2}";
            if (_collectionsById.TryGetValue(epId, out var epCol))
            {
                return epCol;
            }
        }
        else if (mapGroupKey.StartsWith("SS_", StringComparison.Ordinal))
        {
            string prefix = mapGroupKey[3..];
            if (!string.IsNullOrWhiteSpace(prefix))
            {
                return _collections.FirstOrDefault(c =>
                    !c.IsMainCategory
                    && c.Stages.Any(s => string.Equals(s.Code.Split('-')[0], prefix, StringComparison.OrdinalIgnoreCase)));
            }
        }

        return null;
    }

    private static Dictionary<string, HashSet<string>> BuildTransitivePrerequisites(IReadOnlyList<StageMeta> stages)
    {
        HashSet<string> validCodes = new(stages.Select(s => s.Code), StringComparer.OrdinalIgnoreCase);
        Dictionary<string, List<string>> direct = new(StringComparer.OrdinalIgnoreCase);
        foreach (var s in stages)
        {
            List<string> reqs = [];
            if (!string.IsNullOrWhiteSpace(s.NormalUnlock))
            {
                foreach (Match m in _unlockCodeTokenRegex.Matches(s.NormalUnlock))
                {
                    string token = NormalizeStageCode(m.Groups[1].Value);
                    if (!string.IsNullOrEmpty(token)
                        && !string.Equals(token, s.Code, StringComparison.OrdinalIgnoreCase)
                        && validCodes.Contains(token))
                    {
                        reqs.Add(token);
                    }
                }
            }

            direct[s.Code] = reqs;
        }

        Dictionary<string, HashSet<string>> closure = new(StringComparer.OrdinalIgnoreCase);
        foreach (var s in stages)
        {
            HashSet<string> visited = new(StringComparer.OrdinalIgnoreCase);
            Queue<string> q = new();
            foreach (string r in direct[s.Code])
            {
                if (visited.Add(r))
                {
                    q.Enqueue(r);
                }
            }

            while (q.Count > 0)
            {
                string cur = q.Dequeue();
                if (direct.TryGetValue(cur, out var nextList))
                {
                    foreach (string nr in nextList)
                    {
                        if (!string.Equals(nr, s.Code, StringComparison.OrdinalIgnoreCase) && visited.Add(nr))
                        {
                            q.Enqueue(nr);
                        }
                    }
                }
            }

            closure[s.Code] = visited;
        }

        return closure;
    }

    private bool IsCategoryEnabled(bool isMainCat) =>
        (isMainCat && _includeMainStory) || (!isMainCat && _includeSideStory);

    public sealed record CollectionMeta(
        string Id,
        string Title,
        string NormalizedTitle,
        string Category,
        int CatalogMaxStars,
        int OuterCardMaxStars,
        int NormalOriginite,
        int ExtraOriginite,
        int TotalOriginite,
        IReadOnlyList<StageMeta> Stages,
        IReadOnlyDictionary<string, HashSet<string>> TransitivePrerequisitesByStage)
    {
        public bool IsMainCategory => string.Equals(Category, "main", StringComparison.OrdinalIgnoreCase);

        public bool IsEp10To14 => Id is "EP10" or "EP11" or "EP12" or "EP13" or "EP14";

        public bool HasExSubmap => !IsMainCategory && Stages.Any(s =>
            s.HasAnyOriginite
            && (s.Code.Contains("-EX", StringComparison.OrdinalIgnoreCase)
                || s.Code.Contains("-HX-", StringComparison.OrdinalIgnoreCase)));

        public bool HasSpecialSubmap => !IsMainCategory && Stages.Any(s =>
            s.HasAnyOriginite
            && !s.Code.StartsWith("TR-", StringComparison.OrdinalIgnoreCase)
            && (s.Code.Contains("-S-", StringComparison.OrdinalIgnoreCase)
                || s.Code.Contains("-MO-", StringComparison.OrdinalIgnoreCase)
                || s.Code.Contains("-F", StringComparison.OrdinalIgnoreCase)));

        public int ExpectedStageSubmapCount => IsMainCategory
            ? 1
            : 1 + (HasExSubmap ? 1 : 0) + (HasSpecialSubmap ? 1 : 0);

        public string DisplayLabel => IsMainCategory && !string.IsNullOrEmpty(Id)
            ? $"{Id} {Title}"
            : Title;

        public bool IsPrerequisiteOfAnySeenStage(string stageCode, IEnumerable<string> seenStageCodes)
        {
            foreach (string seen in seenStageCodes)
            {
                if (!string.Equals(seen, stageCode, StringComparison.OrdinalIgnoreCase)
                    && TransitivePrerequisitesByStage.TryGetValue(seen, out var prereqs)
                    && prereqs.Contains(stageCode))
                {
                    return true;
                }
            }

            return false;
        }
    }

    public sealed record StageMeta(
        string Code,
        string Name,
        string StageId,
        string CollectionId,
        string CollectionTitle,
        string Category,
        string Kind,
        int NormalOp,
        int ExtraOp,
        string ExtraMode,
        string NormalUnlock,
        string ExtraUnlock,
        int OrderIndex,
        bool IsEp10To14,
        bool IsEp15Plus)
    {
        public bool IsMainCategory => string.Equals(Category, "main", StringComparison.OrdinalIgnoreCase);

        public bool IsStory => string.Equals(Kind, "story", StringComparison.OrdinalIgnoreCase);

        public bool IsTutorial => string.Equals(Kind, "tutorial", StringComparison.OrdinalIgnoreCase);

        public bool IsHell => string.Equals(Kind, "hell", StringComparison.OrdinalIgnoreCase);

        public bool IsStoryOrTutorial => IsStory || IsTutorial;

        public bool HasNormalOriginite => NormalOp > 0;

        public bool HasRaidOriginite => ExtraOp > 0;

        public bool HasAnyOriginite => NormalOp > 0 || ExtraOp > 0;

        public string GetUnlockMethod(bool isExtraMode) =>
            isExtraMode && !string.IsNullOrWhiteSpace(ExtraUnlock) ? ExtraUnlock : NormalUnlock;
    }
}
