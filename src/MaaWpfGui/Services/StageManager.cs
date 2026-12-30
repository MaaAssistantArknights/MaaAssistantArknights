// <copyright file="StageManager.cs" company="MaaAssistantArknights">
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
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows.Documents;
using HandyControl.Controls;
using HandyControl.Data;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Models;
using MaaWpfGui.Models.MaaApi;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.Settings;
using Newtonsoft.Json.Linq;
using Semver;
using Serilog;
using Stylet;

namespace MaaWpfGui.Services;

/// <summary>
/// Stage manager
/// </summary>
public class StageManager
{
    private const string StageApi = "gui/StageActivityV2.json";
    private const string TasksApi = "resource/tasks.json";

    private static readonly ILogger _logger = Log.ForContext<StageManager>();

    // data
    private Dictionary<string, StageInfo> _stages = [];

    /// <summary>
    /// 匹配 Tip 模板中的 {n} 占位符，捕获组使 Split 结果保留占位符段。
    /// </summary>
    private static readonly Regex TipPlaceholderRegex = new(@"(\{\d+\})", RegexOptions.Compiled);

    /// <summary>
    /// 匹配五类常规资源关的精确编号代号（CE/LS 限 1–6，CA/AP/SK 限 1–5）。
    /// </summary>
    private static readonly Regex ResourceStageRegex = new(@"^(?:(?:CE|LS)-[1-6]|(?:CA|AP|SK)-[1-5])$", RegexOptions.Compiled | RegexOptions.IgnoreCase);

    /// <summary>
    /// 匹配 SideStory 普通关卡代号（两位字母加短横线加 1 到 2 位 ASCII 数字，如 UR-5、DS-4）。
    /// </summary>
    private static readonly Regex SideStoryStageRegex = new(@"^[A-Za-z]{2}-[0-9]{1,2}$", RegexOptions.Compiled);

    /// <summary>
    /// 匹配 SideStory 复刻代理代号（如 SSReopen-UR，忽略大小写）。
    /// </summary>
    private static readonly Regex SideStoryReopenRegex = new(@"^SSReopen-([A-Za-z]{2})$", RegexOptions.Compiled | RegexOptions.IgnoreCase);

    /// <summary>
    /// 刷新关卡列表的本地化文本。
    /// </summary>
    private void RefreshStageLocalization()
    {
        foreach (var stage in _stages.Values)
        {
            if (!string.IsNullOrEmpty(stage.DisplayKey))
            {
                stage.Display = LocalizationHelper.GetString(stage.DisplayKey);
            }

            if (string.IsNullOrEmpty(stage.Value))
            {
                stage.Display = LocalizationHelper.GetString("TaskQueue.Stage.Label.Default");
            }

            if (!string.IsNullOrEmpty(stage.TipKey))
            {
                stage.Tip = LocalizationHelper.GetString(stage.TipKey);
            }
        }
    }

    private Dictionary<string, SideStoryActivity> _activityList = [];

    public IReadOnlyDictionary<string, SideStoryActivity> ActivityList => _activityList.AsReadOnly();

    /// <summary>
    /// 关卡与活动数据重载完成（本地缓存加载或 OTA 更新后触发）。
    /// 可能在非 UI 线程触发，监听方自行处理线程上下文。
    /// </summary>
    public event EventHandler? StageDataChanged;

    // 资源全开放活动（resourceCollection），用于判断当前是否处于资源全开放期间
    private StageActivityInfo _resourceCollection = new() { IsResourceCollection = true };

    /// <summary>
    /// 判断当前是否有 SideStory（SideStory/故事集/别的限时）活动进行中。
    /// </summary>
    /// <returns>存在进行中的活动则返回 <c>true</c>。</returns>
    public bool IsActivityOpen()
    {
        var time = DateTimeOffset.Now;
        return _activityList.Any(ss => ss.Value.Info.StartTimeUtc <= time && time <= ss.Value.Info.ExpireTimeUtc);
    }

    /// <summary>
    /// 判断当前是否处于资源全开放活动（resourceCollection）期间。
    /// </summary>
    /// <returns>处于资源全开放期间则返回 <c>true</c>。</returns>
    public bool IsResourceCollectionOpen()
    {
        return _resourceCollection.BeingOpen;
    }

    // mini game entries exposed from StageActivityV2 (richer model including Tip/TipKey)
    private List<MiniGameEntry> _miniGameEntries = InitializeDefaultMiniGameEntries();

    /// <summary>
    /// 刷新小游戏条目的本地化文本。
    /// </summary>
    private void RefreshMiniGameLocalization()
    {
        foreach (var entry in _miniGameEntries)
        {
            if (!string.IsNullOrEmpty(entry.DisplayKey))
            {
                entry.Display = LocalizationHelper.GetString(entry.DisplayKey);
            }
        }
    }

    /// <summary>
    /// Initializes a new instance of the <see cref="StageManager"/> class.
    /// </summary>
    public StageManager()
    {
        UpdateStageLocal();
        LocalizationHelper.LanguageChanged += RefreshLocalization;
    }

    /// <summary>
    /// Gets mini game entries parsed from StageActivityV2 (richer model including Tip/TipKey).
    /// </summary>
    public IReadOnlyList<MiniGameEntry> MiniGameEntries => _miniGameEntries.AsReadOnly();

    public void UpdateStageLocal()
    {
        MergePermanentAndActivityStages(LoadLocalStages());
    }

    public async Task UpdateStageWeb()
    {
        // 清理旧的缓存文件
        string cacheAllFileDownloadComplete = PathsHelper.CacheDir + "allFileDownloadComplete.json";
        string lastUpdateTime = PathsHelper.CacheDir + "LastUpdateTime.json";
        string stageAndTasksUpdateTime = PathsHelper.CacheDir + "stageAndTasksUpdateTime.json";
        var filesToClean = new[] { cacheAllFileDownloadComplete, lastUpdateTime, stageAndTasksUpdateTime };

        foreach (var file in filesToClean)
        {
            try
            {
                if (File.Exists(file))
                {
                    File.Delete(file);
                }
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to delete stage cache file {File}", file);
                continue;
            }
        }

        var (loaded, cached) = await LoadWebStages();

        _ = Execute.OnUIThreadAsync(() => {
            var growlInfo = new GrowlInfo {
                IsCustom = true,
                IconKey = "HangoverGeometry",
                IconBrushKey = "PallasBrush",
            };

            if (!loaded)
            {
                growlInfo.Message = LocalizationHelper.GetString("VersionUpdate.Api.UpdateFailed");
            }
            else if (cached)
            {
                return;
            }
            else
            {
                growlInfo.Message = LocalizationHelper.GetString("VersionUpdate.Api.UpdateSuccess");
            }

            GrowlHelper.Info(growlInfo);
        });
    }

    private static ClientType GetClientType() => SettingsViewModel.GameSettings.ClientType switch {
        ClientType.Bilibili => ClientType.Official,
        _ => SettingsViewModel.GameSettings.ClientType,
    };

    private static JObject? LoadLocalStages()
    {
        JObject? activity = Instances.MaaApiService.LoadApiCache(StageApi);
        return activity;
    }

    /*
    private static async Task<bool> CheckWebUpdate()
    {
        // Check if we need to update from the web
        const string StageAndTasksUpdateTime = "stageAndTasksUpdateTime.json";
        const string AllFileDownloadCompleteFile = "allFileDownloadComplete.json";
        JObject localLastUpdatedJson = Instances.MaaApiService.LoadApiCache(StageAndTasksUpdateTime);
        JObject allFileDownloadCompleteJson = Instances.MaaApiService.LoadApiCache(AllFileDownloadCompleteFile);
        var (_, webLastUpdatedJson) = await Instances.MaaApiService.RequestMaaApiWithCache(StageAndTasksUpdateTime).ConfigureAwait(false);

        if (localLastUpdatedJson?["timestamp"] == null || webLastUpdatedJson?["timestamp"] == null)
        {
            return true;
        }

        long localTimestamp = localLastUpdatedJson["timestamp"]!.ToObject<long>();
        long webTimestamp = webLastUpdatedJson["timestamp"]!.ToObject<long>();
        bool allFileDownloadComplete = allFileDownloadCompleteJson?["allFileDownloadComplete"]?.ToObject<bool>() ?? false;
        return webTimestamp > localTimestamp || !allFileDownloadComplete;
    }
    */

    private async Task<(bool Success, bool Cached)> LoadWebStages()
    {
        var clientType = GetClientType();

        var activityTask = Instances.MaaApiService.RequestMaaApiWithCache(StageApi, false);
        var tasksTask = Instances.MaaApiService.RequestMaaApiWithCache(TasksApi, false);

        await Task.WhenAll(activityTask, tasksTask);

        var (activityCached, activityJson) = await activityTask;
        var (taskCached, tasksJson) = await tasksTask;
        JObject? globalTasksJson = null;
        bool globalTasksCached = true;
        if (clientType != ClientType.Official && tasksJson != null)
        {
            var tasksPath = "resource/global/" + clientType.ToCustomString() + '/' + TasksApi;

            // Download the client specific resources only when the Official ones are successfully downloaded so that the client specific resource version is the actual version
            // TODO: There may be an issue when the CN resource is loaded from cache (e.g. network down) while global resource is downloaded (e.g. network up again)
            // var tasksJsonClient = fromWeb ? WebService.RequestMaaApiWithCache(tasksPath) : WebService.RequestMaaApiWithCache(tasksPath);
            (globalTasksCached, globalTasksJson) = await Instances.MaaApiService.RequestMaaApiWithCache(tasksPath, false);
        }

        if (activityJson is null || tasksJson is null)
        {
            return (false, false);
        }

        if (clientType != ClientType.Official && globalTasksJson is null)
        {
            return (false, false);
        }

        // 检查是否所有资源都命中缓存
        bool allCached = activityCached && taskCached && globalTasksCached;

        if (!taskCached || !globalTasksCached)
        {
            await Task.Run(() => {
                _ = Instances.AsstProxy.LoadResourceWhenIdleAsync();
            });
        }

        if (!activityCached)
        {
            MergePermanentAndActivityStages(activityJson);
        }

        return (true, allCached);
    }

    private void MergePermanentAndActivityStages(JObject? activity)
    {
        var tempStage = InitializeDefaultStages();

        var clientType = GetClientType().ToCustomString();

        bool isDebugVersion = Instances.VersionUpdateDialogViewModel.IsDebugVersion();
        bool curVerParsed = TryParseVersion(VersionUpdateSettingsUserControlModel.CoreVersion, out var curVersionObj);

        // bool curResourceVerParsed = SemVersion.TryParse(
        //    tasksJsonClient?["ResourceVersion"]?.ToString() ?? tasksJson?["ResourceVersion"]?.ToString() ?? string.Empty,
        //    SemVersionStyles.AllowLowerV, out var curResourceVersionObj);
        var resourceCollection = InitializeResourceCollection(activity?[clientType]?["resourceCollection"]);

        if (activity?[clientType] != null && (isDebugVersion || (curVerParsed && curVersionObj != null)))
        {
            ParseActivityStages(activity[clientType], tempStage, curVerParsed, curVersionObj, isDebugVersion);
        }

        AddPermanentStages(tempStage, resourceCollection);

        _stages = tempStage;
        _resourceCollection = resourceCollection;

        // parse mini-game tasks from activity json if provided (use helper to populate temp list)
        var tempMiniGames = InitializeDefaultMiniGameEntries();
        ParseMiniGameEntries(activity?[clientType], tempMiniGames, curVerParsed, curVersionObj, isDebugVersion);
        _miniGameEntries = tempMiniGames;

        StageDataChanged?.Invoke(this, EventArgs.Empty);
    }

    private static Dictionary<string, StageInfo> InitializeDefaultStages()
    {
        return new()
        {
            // ｢当前/上次｣ 关卡导航
            { string.Empty, new() { Display = LocalizationHelper.GetString("TaskQueue.Stage.Label.Default"), Value = string.Empty } },

            // 周一和周日的关卡提示
            { "TaskQueue.Stage.Label.Prompt1", new() { TipKey = "TaskQueue.Stage.Label.Prompt1", OpenDaysOfWeek = [DayOfWeek.Monday], IsHidden = true } },
            { "TaskQueue.Stage.Label.Prompt2", new() { TipKey = "TaskQueue.Stage.Label.Prompt2", OpenDaysOfWeek = [DayOfWeek.Sunday], IsHidden = true } },
        };
    }

    /// <summary>
    /// 刷新构造时缓存的本地化列表文本。
    /// </summary>
    private void RefreshLocalization()
    {
        RefreshStageLocalization();
        RefreshMiniGameLocalization();
    }

    private static List<MiniGameEntry> InitializeDefaultMiniGameEntries()
    {
        var entries = new List<MiniGameEntry>
        {
            // 常驻活动
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.SecretFront"), DisplayKey = "Toolbox.MiniGame.SecretFront", Value = "MiniGame@SecretFront", TipKey = "Toolbox.MiniGame.SecretFront.Tip" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.Reclamation.Title"), DisplayKey = "Toolbox.MiniGame.Reclamation.Title", Value = "Reclamation", CategoryKey = "Toolbox.MiniGame.Category.Permanent" },

            // 撒尿牛丸
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.Name.SsStore"), DisplayKey = "Toolbox.MiniGame.Name.SsStore", Value = "SS@Store@Begin", TipKey = "Toolbox.MiniGame.Name.SsStore.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.Name.GreenTicketStore"), DisplayKey = "Toolbox.MiniGame.Name.GreenTicketStore", Value = "GreenTicket@Store@Begin", TipKey = "Toolbox.MiniGame.Name.GreenTicketStore.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.Name.YellowTicketStore"), DisplayKey = "Toolbox.MiniGame.Name.YellowTicketStore", Value = "YellowTicket@Store@Begin", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.Name.RedTicketStore"), DisplayKey = "Toolbox.MiniGame.Name.RedTicketStore", Value = "Monthly@RedTicket@Store@Begin", TipKey = "Toolbox.MiniGame.Name.RedTicketStore.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.Name.RAStore"), DisplayKey = "Toolbox.MiniGame.Name.RAStore", Value = "RA@Store@Begin", TipKey = "Toolbox.MiniGame.Name.RAStore.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.AutoRaisePotential"), DisplayKey = "Toolbox.MiniGame.AutoRaisePotential", Value = "MiniGame@AutoRaisePotential@Begin", TipKey = "Toolbox.MiniGame.AutoRaisePotential.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.MaterialSynthesis"), DisplayKey = "Toolbox.MiniGame.MaterialSynthesis", Value = "MiniGame@MaterialSynthesis@Begin", TipKey = "Toolbox.MiniGame.MaterialSynthesis.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.CursedRelic"), DisplayKey = "Toolbox.MiniGame.CursedRelic", Value = "MiniGame@CursedRelic@Begin", TipKey = "Toolbox.MiniGame.CursedRelic.Tip", CategoryKey = "Toolbox.MiniGame.Category.PermanentFeature" },

            // 卫戍协议常驻化后的极速模拟任务（刷角标 / 放生速通刷分），走 StrongholdProtocol 独立任务 + StrongholdProtocolTaskPlugin
            new() { Display = LocalizationHelper.GetString("Toolbox.MiniGame.StrongholdProtocol"), DisplayKey = "Toolbox.MiniGame.StrongholdProtocol", Value = "StrongholdProtocol@Farm@Begin", CategoryKey = "Toolbox.MiniGame.Category.Permanent" },
        };

        return entries;
    }

    private static MiniGameEntry? ParseMiniGameEntry(JToken? token)
    {
        if (token == null)
        {
            return null;
        }

        try
        {
            if (token.Type == JTokenType.String)
            {
                var val = token.ToString();
                return new MiniGameEntry { Display = val, Value = val };
            }

            var display = token["Display"]?.ToString();
            var displayKey = token["DisplayKey"]?.ToString();
            var value = token["Value"]?.ToString() ?? token["value"]?.ToString();
            var tip = token["Tip"]?.ToString();
            var tipKey = token["TipKey"]?.ToString();
            var category = token["Category"]?.ToString();
            var categoryKey = token["CategoryKey"]?.ToString();
            var minimumRequired = token["MinimumRequired"]?.ToString();
            var activity = token["Activity"]?.ToString();

            string finalDisplay = string.Empty;
            if (!string.IsNullOrEmpty(display))
            {
                finalDisplay = display;
            }
            else if (!string.IsNullOrEmpty(displayKey))
            {
                if (LocalizationHelper.TryGetString(displayKey, out var loc))
                {
                    finalDisplay = loc;
                }
                else if (!string.IsNullOrEmpty(value))
                {
                    finalDisplay = value;
                }
                else
                {
                    finalDisplay = displayKey;
                }
            }
            else if (!string.IsNullOrEmpty(value))
            {
                finalDisplay = value;
            }
            else
            {
                finalDisplay = token.ToString();
            }

            if (string.IsNullOrEmpty(value))
            {
                value = finalDisplay;
            }

            // parse optional activity times on the same level as Display (UtcStartTime/UtcExpireTime)
            DateTime utcStart = DateTime.MinValue;
            DateTime utcExpire = DateTime.MinValue;
            var startStr = token["UtcStartTime"]?.ToString();
            var expireStr = token["UtcExpireTime"]?.ToString();
            if (!string.IsNullOrEmpty(startStr))
            {
                try
                {
                    utcStart = ParseDateTime(token, "UtcStartTime");
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to parse mini-game UtcStartTime {Value}", startStr);
                    utcStart = DateTime.MinValue;
                }
            }

            if (!string.IsNullOrEmpty(expireStr))
            {
                try
                {
                    utcExpire = ParseDateTime(token, "UtcExpireTime");
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to parse mini-game UtcExpireTime {Value}", expireStr);
                    utcExpire = DateTime.MinValue;
                }
            }

            return new MiniGameEntry {
                Display = finalDisplay,
                DisplayKey = displayKey,
                Value = value,
                Tip = tip,
                TipKey = tipKey,
                Category = category,
                CategoryKey = categoryKey,
                MinimumRequired = minimumRequired,
                Activity = activity,
                UtcStartTime = utcStart,
                UtcExpireTime = utcExpire,
            };
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to parse mini-game entry");
            return null;
        }
    }

    private static bool TryParseVersion(string? version, out SemVersion? versionObj)
    {
        return SemVersion.TryParse(version, SemVersionStyles.AllowLowerV, out versionObj);
    }

    private static DateTime ParseDateTime(JToken? token, string key)
    {
        return DateTime.ParseExact(token?[key]?.ToString() ?? string.Empty, "yyyy/MM/dd HH:mm:ss", CultureInfo.InvariantCulture)
            .AddHours(-(token?["TimeZone"]?.ToObject<int>() ?? 0));
    }

    private static StageActivityInfo InitializeResourceCollection(JToken? resourceCollectionData)
    {
        if (resourceCollectionData == null)
        {
            return new() { IsResourceCollection = true };
        }

        // 资源全开放活动
        return new() {
            IsResourceCollection = true,
            Tip = resourceCollectionData["Tip"]?.ToString(),
            UtcStartTime = ParseDateTime(resourceCollectionData, "UtcStartTime"),
            UtcExpireTime = ParseDateTime(resourceCollectionData, "UtcExpireTime"),
        };
    }

    private void ParseActivityStages(JToken? clientData, Dictionary<string, StageInfo> tempStage, bool curVerParsed, SemVersion? curVersionObj, bool isDebugVersion)
    {
        try
        {
            var sideToken = clientData?["sideStoryStage"];
            if (sideToken == null || sideToken.Type != JTokenType.Object)
            {
                return;
            }

            // 后面的带了奇怪的最低版本二次兼容 和 大小写兼容, 暂时不改
            _activityList = sideToken.ToObject<Dictionary<string, SideStoryActivity>>() ?? [];

            // 新格式：sideStoryStage 为对象，按活动分组，组内包含 Activity 与 Stages 数组
            foreach (var prop in sideToken.Children<JProperty>())
            {
                var group = prop.Value;

                JToken? activityToken = group["Activity"] ?? group["activity"];
                var groupMinReqStr = group["MinimumRequired"]?.ToString() ?? group["minimumRequired"]?.ToString();

                JToken? stagesToken = group["Stages"] ?? group["stages"];
                if (stagesToken == null || stagesToken.Type != JTokenType.Array)
                {
                    // invalid group format, skip
                    continue;
                }

                foreach (var stageObj in stagesToken)
                {
                    var minReqStr = stageObj["MinimumRequired"]?.ToString() ?? groupMinReqStr;
                    if (!TryParseVersion(minReqStr, out var minRequiredObj))
                    {
                        continue;
                    }

                    bool unsupportedStages = !isDebugVersion && curVerParsed && curVersionObj!.CompareSortOrderTo(minRequiredObj) < 0;

                    var stageInfo = CreateStageInfo(stageObj, unsupportedStages, minRequiredObj, activityToken);
                    tempStage.TryAdd(stageInfo.Display, stageInfo);
                }
            }
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to parse Cache Stage resources");
        }
    }

    private static void ParseMiniGameEntries(JToken? clientData, List<MiniGameEntry> tempMiniGames, bool curVerParsed, SemVersion? curVersionObj, bool isDebugVersion)
    {
        if (clientData == null)
        {
            return;
        }

        var miniGameToken = clientData["miniGame"];
        if (miniGameToken == null)
        {
            return;
        }

        var parsedEntries = new List<MiniGameEntry>();

        if (miniGameToken.Type == JTokenType.Array)
        {
            foreach (var item in miniGameToken)
            {
                var entry = ParseMiniGameEntry(item);
                if (entry == null)
                {
                    continue;
                }

                var minReqStr = entry.MinimumRequired;
                if (!string.IsNullOrEmpty(minReqStr))
                {
                    if (!TryParseVersion(minReqStr, out var minReqObj))
                    {
                        entry.Tip = LocalizationHelper.GetString("VersionUpdate.LowVersion") + '\n' + LocalizationHelper.GetString("VersionUpdate.MinimumRequirements") + " " + minReqStr;
                        entry.TipKey = null;
                    }
                    else
                    {
                        bool unsupported = !isDebugVersion && curVerParsed && curVersionObj!.CompareSortOrderTo(minReqObj) < 0;
                        if (unsupported)
                        {
                            entry.Tip = LocalizationHelper.GetString("VersionUpdate.LowVersion") + '\n' + LocalizationHelper.GetString("VersionUpdate.MinimumRequirements") + " " + minReqStr;
                            entry.TipKey = null;
                        }
                    }
                }

                if (entry.BeingOpen)
                {
                    parsedEntries.Add(entry);
                }
            }
        }
        else
        {
            var entry = ParseMiniGameEntry(miniGameToken);
            if (entry != null)
            {
                var minReqStr = entry.MinimumRequired;
                if (!string.IsNullOrEmpty(minReqStr))
                {
                    if (!TryParseVersion(minReqStr, out var minReqObj))
                    {
                        entry.Tip = LocalizationHelper.GetString("VersionUpdate.LowVersion") + '\n' + LocalizationHelper.GetString("VersionUpdate.MinimumRequirements") + " " + minReqStr;
                        entry.TipKey = null;
                    }
                    else
                    {
                        bool unsupported = !isDebugVersion && curVerParsed && curVersionObj!.CompareSortOrderTo(minReqObj) < 0;
                        if (unsupported)
                        {
                            entry.Tip = LocalizationHelper.GetString("VersionUpdate.LowVersion") + '\n' + LocalizationHelper.GetString("VersionUpdate.MinimumRequirements") + " " + minReqStr;
                            entry.TipKey = null;
                        }
                    }
                }

                if (entry.BeingOpen)
                {
                    parsedEntries.Add(entry);
                }
            }
        }

        if (parsedEntries.Count > 0)
        {
            tempMiniGames.InsertRange(0, parsedEntries);
        }
    }

    /// <summary>
    /// 解析动态关卡代号的显示名：优先查 ｢TaskQueue.Stage.关卡代号｣ 形态的本地化 key（语言文件中该批 key 的值即代号原文），
    /// 查不到时回退代号原文，与直接使用代号显示的行为一致；命中本地化时返回该 key 作为 DisplayKey，供语言切换刷新。
    /// </summary>
    /// <param name="stage">关卡代号。</param>
    /// <returns>显示名与其本地化 key；未命中本地化时 key 为 null。</returns>
    private static (string Display, string? DisplayKey) ResolveStageDisplay(string stage)
    {
        // 帕拉斯语言下 TryGetString 恒真，会把语言文件中不存在的 key 写入 DisplayKey，
        // 切回正常语言后按 DisplayKey 刷新即显示占位符，因此跳过解析直接显示代号原文
        if (LocalizationHelper.CurrentCulture == "pallas")
        {
            return (stage, null);
        }

        var key = $"TaskQueue.Stage.{stage}";
        return LocalizationHelper.TryGetString(key, out var display) ? (display, key) : (stage, null);
    }

    private static StageInfo CreateStageInfo(JToken? stageObj, bool unsupportedStages, SemVersion? minRequiredObj, JToken? activityToken)
    {
        activityToken = stageObj?["Activity"] ?? activityToken;

        var display = stageObj?["Display"]?.ToString() ?? string.Empty;

        var value = stageObj?["Value"]?.ToString() ?? string.Empty;

        var drop = unsupportedStages
            ? LocalizationHelper.GetString("VersionUpdate.LowVersion") + '\n' + LocalizationHelper.GetString("VersionUpdate.MinimumRequirements") + minRequiredObj
            : stageObj?["Drop"]?.ToString();

        var orundumEfficiency = unsupportedStages
            ? null
            : SideStoryActivity.ParseOrundumEfficiency(stageObj?["OrundumEfficiency"] ?? stageObj?["orundumEfficiency"]);

        DateTime utcStart = DateTime.MinValue;
        DateTime utcExpire = DateTime.MinValue;
        if (activityToken != null)
        {
            var startStr = activityToken["UtcStartTime"]?.ToString();
            var expireStr = activityToken["UtcExpireTime"]?.ToString();
            if (!string.IsNullOrEmpty(startStr))
            {
                try
                {
                    utcStart = ParseDateTime(activityToken, "UtcStartTime");
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to parse activity UtcStartTime {Value}", startStr);
                    utcStart = DateTime.MinValue;
                }
            }

            if (!string.IsNullOrEmpty(expireStr))
            {
                try
                {
                    utcExpire = ParseDateTime(activityToken, "UtcExpireTime");
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to parse activity UtcExpireTime {Value}", expireStr);
                    utcExpire = DateTime.MinValue;
                }
            }
        }

        var activity = new StageActivityInfo {
            Tip = activityToken?["Tip"]?.ToString(),
            StageName = activityToken?["StageName"]?.ToString(),
            UtcStartTime = utcStart,
            UtcExpireTime = utcExpire,
        };

        var (resolvedDisplay, displayKey) = ResolveStageDisplay(display);

        return new StageInfo(resolvedDisplay, value, drop, activity) { DisplayKey = displayKey, OrundumEfficiency = orundumEfficiency };
    }

    private static void AddPermanentStages(Dictionary<string, StageInfo> tempStage, StageActivityInfo resourceCollection)
    {
        var permanentStages = new Dictionary<string, StageInfo>
        {
            // 主线关卡
            { "1-7", new() { Display = LocalizationHelper.GetString("TaskQueue.Stage.1-7"), DisplayKey = "TaskQueue.Stage.1-7", Value = "1-7" } },
            { "R8-11", new() { Display = "R8-11", Value = "R8-11" } },
            { "12-17-HARD", new() { Display = "12-17-HARD", Value = "12-17-HARD" } },

            // 资源本（无编号代号自动寻找最高可代理关，精确编号可通过手动输入指定）
            { "CE", new("CE", "TaskQueue.Stage.CE.Tip", [DayOfWeek.Tuesday, DayOfWeek.Thursday, DayOfWeek.Saturday, DayOfWeek.Sunday], resourceCollection, localizationKey: "TaskQueue.Stage.CE", weightedDrops: [("4001", 1)]) },
            { "AP", new("AP", "TaskQueue.Stage.AP.Tip", [DayOfWeek.Monday, DayOfWeek.Thursday, DayOfWeek.Saturday, DayOfWeek.Sunday], resourceCollection, localizationKey: "TaskQueue.Stage.AP") },
            { "CA", new("CA", "TaskQueue.Stage.CA.Tip", [DayOfWeek.Tuesday, DayOfWeek.Wednesday, DayOfWeek.Friday, DayOfWeek.Sunday], resourceCollection, [["3301", "3302", "3303"]], null, ["StageItemBrush.SkillBook1", "StageItemBrush.SkillBook2", "StageItemBrush.SkillBook3"], localizationKey: "TaskQueue.Stage.CA") },
            { "LS", new("LS", "TaskQueue.Stage.LS.Tip", [], resourceCollection, localizationKey: "TaskQueue.Stage.LS", weightedDrops: [("2001", 200), ("2002", 400), ("2003", 1000), ("2004", 2000)]) },
            { "SK", new("SK", "TaskQueue.Stage.SK.Tip", [DayOfWeek.Monday, DayOfWeek.Wednesday, DayOfWeek.Friday, DayOfWeek.Saturday], resourceCollection, localizationKey: "TaskQueue.Stage.SK") },

            // 剿灭模式
            { "Annihilation", new() { Display = LocalizationHelper.GetString("TaskQueue.Annihilation.Mode"), DisplayKey = "TaskQueue.Annihilation.Mode", Value = "Annihilation" } },

            // 芯片本 - dropGroups 格式：[[PR-X-1的掉落], [PR-X-2的掉落], [PR-X 两职业的双芯片]]
            { "PR-A-1", new("PR-A-1", "TaskQueue.Stage.PR-A.Tip", [DayOfWeek.Monday, DayOfWeek.Thursday, DayOfWeek.Friday, DayOfWeek.Sunday], resourceCollection, [["3261", "3231"], ["3262", "3232"], ["3263", "3233"]], ["TaskQueue.Stage.ChipShort.Medic", "TaskQueue.Stage.ChipShort.Defender"], ["StageItemBrush.Primary", "StageItemBrush.Secondary"], localizationKey: "TaskQueue.Stage.PR-A-1") },
            { "PR-A-2", new("PR-A-2", string.Empty, [DayOfWeek.Monday, DayOfWeek.Thursday, DayOfWeek.Friday, DayOfWeek.Sunday], resourceCollection, localizationKey: "TaskQueue.Stage.PR-A-2") },
            { "PR-B-1", new("PR-B-1", "TaskQueue.Stage.PR-B.Tip", [DayOfWeek.Monday, DayOfWeek.Tuesday, DayOfWeek.Friday, DayOfWeek.Saturday], resourceCollection, [["3251", "3241"], ["3252", "3242"], ["3253", "3243"]], ["TaskQueue.Stage.ChipShort.Caster", "TaskQueue.Stage.ChipShort.Sniper"], ["StageItemBrush.Primary", "StageItemBrush.Secondary"], localizationKey: "TaskQueue.Stage.PR-B-1") },
            { "PR-B-2", new("PR-B-2", string.Empty, [DayOfWeek.Monday, DayOfWeek.Tuesday, DayOfWeek.Friday, DayOfWeek.Saturday], resourceCollection, localizationKey: "TaskQueue.Stage.PR-B-2") },
            { "PR-C-1", new("PR-C-1", "TaskQueue.Stage.PR-C.Tip", [DayOfWeek.Wednesday, DayOfWeek.Thursday, DayOfWeek.Saturday, DayOfWeek.Sunday], resourceCollection, [["3211", "3271"], ["3212", "3272"], ["3213", "3273"]], ["TaskQueue.Stage.ChipShort.Vanguard", "TaskQueue.Stage.ChipShort.Supporter"], ["StageItemBrush.Primary", "StageItemBrush.Secondary"], localizationKey: "TaskQueue.Stage.PR-C-1") },
            { "PR-C-2", new("PR-C-2", string.Empty, [DayOfWeek.Wednesday, DayOfWeek.Thursday, DayOfWeek.Saturday, DayOfWeek.Sunday], resourceCollection, localizationKey: "TaskQueue.Stage.PR-C-2") },
            { "PR-D-1", new("PR-D-1", "TaskQueue.Stage.PR-D.Tip", [DayOfWeek.Tuesday, DayOfWeek.Wednesday, DayOfWeek.Saturday, DayOfWeek.Sunday], resourceCollection, [["3221", "3281"], ["3222", "3282"], ["3223", "3283"]], ["TaskQueue.Stage.ChipShort.Guard", "TaskQueue.Stage.ChipShort.Specialist"], ["StageItemBrush.Primary", "StageItemBrush.Secondary"], localizationKey: "TaskQueue.Stage.PR-D-1") },
            { "PR-D-2", new("PR-D-2", string.Empty, [DayOfWeek.Tuesday, DayOfWeek.Wednesday, DayOfWeek.Saturday, DayOfWeek.Sunday], resourceCollection, localizationKey: "TaskQueue.Stage.PR-D-2") },

            // 常驻活动关，隐藏但仍可通过手动输入访问
            { "OF-1", new() { Display = "OF-1", Value = "OF-1", IsHidden = true } },
            { "OF-F3", new() { Display = "OF-F3", Value = "OF-F3", IsHidden = true } },
        };

        foreach (var kvp in permanentStages)
        {
            tempStage.TryAdd(kvp.Key, kvp.Value);
        }
    }

    /// <summary>
    /// Gets stage by name
    /// </summary>
    /// <param name="stage">Stage name</param>
    /// <returns>Stage info</returns>
    public StageInfo GetStageInfo(string stage)
    {
        var stages = _stages;
        if (stages.TryGetValue(stage, out var stageInfo))
        {
            return stageInfo;
        }

        if (!string.IsNullOrEmpty(stage))
        {
            var matchedExact = stages
                .Where(kvp =>
                    string.Equals(kvp.Key, stage, StringComparison.OrdinalIgnoreCase) ||
                    (!string.IsNullOrEmpty(kvp.Value.Value) &&
                     string.Equals(kvp.Value.Value, stage, StringComparison.OrdinalIgnoreCase)))
                .OrderByDescending(kvp => kvp.Value.Activity?.BeingOpen ?? true)
                .ThenByDescending(kvp => kvp.Value.Activity?.UtcExpireTime ?? DateTime.MaxValue)
                .FirstOrDefault();
            if (matchedExact.Value != null)
            {
                return matchedExact.Value;
            }
        }

        // 五类常规资源关的合法精确编号按前缀复用对应资源本的开放星期与资源全开放活动
        if (!string.IsNullOrEmpty(stage) && ResourceStageRegex.IsMatch(stage))
        {
            var normalized = stage.ToUpperInvariant();
            if (stages.TryGetValue(normalized[..2], out var baseResource))
            {
                var (display, displayKey) = ResolveStageDisplay(normalized);
                return new StageInfo {
                    Display = display,
                    DisplayKey = displayKey,
                    Value = normalized,
                    OpenDaysOfWeek = baseResource.OpenDaysOfWeek,
                    Activity = baseResource.Activity,
                };
            }
        }

        // 两位字母加数字形态的关卡（如 UR-5、DS-4）先按同前缀复用 StageActivityV2 中对应 SideStory 活动的开放时间，
        // 优先选取进行中的活动；未出现在 API 中的活动前缀则按已过期活动处理，避免被误当成常驻关放行
        if (!string.IsNullOrEmpty(stage) && SideStoryStageRegex.IsMatch(stage))
        {
            var normalized = stage.ToUpperInvariant();
            var activity = FindSideStoryActivityByPrefix(stages, normalized[..2]) ?? new StageActivityInfo {
                UtcStartTime = DateTime.MinValue,
                UtcExpireTime = DateTime.MinValue,
            };
            var (display, displayKey) = ResolveStageDisplay(normalized);
            return new StageInfo(display, normalized, null, activity) { DisplayKey = displayKey };
        }

        // 未直接出现在 _stages 中的 SSReopen-XX 同样优先按同前缀复用对应 SideStory 活动开放时间，
        // 找不到对应活动时按已过期处理，避免穿透到常驻关兜底阻塞备选关卡
        if (!string.IsNullOrEmpty(stage))
        {
            var reopenMatch = SideStoryReopenRegex.Match(stage);
            if (reopenMatch.Success)
            {
                var prefix = reopenMatch.Groups[1].Value.ToUpperInvariant();
                var normalized = $"SSReopen-{prefix}";
                var activity = FindSideStoryActivityByPrefix(stages, prefix) ?? new StageActivityInfo {
                    UtcStartTime = DateTime.MinValue,
                    UtcExpireTime = DateTime.MinValue,
                };
                var (display, displayKey) = ResolveStageDisplay(normalized);
                return new StageInfo(display, normalized, null, activity) { DisplayKey = displayKey };
            }
        }

        // Fallback: treat as permanent stage
        var (fallbackDisplay, fallbackDisplayKey) = ResolveStageDisplay(stage);
        return new() { Display = fallbackDisplay, DisplayKey = fallbackDisplayKey, Value = stage };
    }

    private static StageActivityInfo? FindSideStoryActivityByPrefix(Dictionary<string, StageInfo> stages, string twoLetterPrefix)
    {
        var prefix = $"{twoLetterPrefix}-";
        var reopenValue = $"SSReopen-{twoLetterPrefix}";
        return stages.Values
            .Where(s =>
                s.Activity is { IsResourceCollection: false } &&
                !string.IsNullOrEmpty(s.Value) &&
                (s.Value.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) ||
                 string.Equals(s.Value, reopenValue, StringComparison.OrdinalIgnoreCase)))
            .OrderByDescending(s => s.Activity!.BeingOpen)
            .ThenByDescending(s => s.Activity!.UtcExpireTime)
            .FirstOrDefault()?.Activity;
    }

    /// <summary>
    /// 规范化关卡代号（如小写 annihilation、ce-6、ds-4、ssreopen-ur、avemujica-8），
    /// 保证传给 Core 的任务名、剿灭判定与理智消耗查表口径一致。
    /// </summary>
    /// <param name="stage">原始关卡代号。</param>
    /// <returns>规范化后的关卡代号；空串或无对应规范值时返回原串。</returns>
    public string NormalizeStage(string stage)
    {
        if (string.IsNullOrEmpty(stage))
        {
            return stage;
        }

        var resolvedValue = GetStageInfo(stage).Value;
        return !string.IsNullOrEmpty(resolvedValue) ? resolvedValue : stage;
    }

    public bool IsStageInStageList(string stage)
    {
        return _stages.ContainsKey(stage);
    }

    public void AddUnOpenStage(string stage)
    {
        var unopenActivity = new StageActivityInfo {
            UtcStartTime = DateTime.MinValue,
            UtcExpireTime = DateTime.MinValue,
        };
        var (display, displayKey) = ResolveStageDisplay(stage);
        _stages.Add(stage, new StageInfo(display, stage, null, unopenActivity) { DisplayKey = displayKey });
    }

    /// <summary>
    /// Determine whether stage is open
    /// </summary>
    /// <param name="stage">Stage name</param>
    /// <param name="dayOfWeek">Current day of week</param>
    /// <returns>Whether stage is open</returns>
    public bool IsStageOpen(string? stage, DayOfWeek dayOfWeek)
    {
        return stage is not null && GetStageInfo(stage).IsStageOpen(dayOfWeek);
    }

    /// <summary>
    /// Gets open stage tips at specified day of week
    /// </summary>
    /// <param name="dayOfWeek">Day of week</param>
    /// <returns>Open stages</returns>
    public IEnumerable<Inline> GetStageTipsInlines(DayOfWeek dayOfWeek)
    {
        var inlines = new List<Inline>();
        var shownSideStories = new HashSet<string>();
        bool resourceTipShown = false;
        DateTime now = DateTime.UtcNow;

        foreach (var stage in _stages.Values.Where(s => s.IsStageOpen(dayOfWeek)))
        {
            var activity = stage.Activity;

            // Resource collection tip - only show one
            if (!resourceTipShown && activity is { IsResourceCollection: true, BeingOpen: true })
            {
                if (inlines.Count > 0)
                {
                    inlines.Insert(0, new LineBreak());
                }
                inlines.Insert(0, new Run($"｢{activity.Tip}｣ {LocalizationHelper.GetString("TaskQueue.Stage.Label.DaysLeftOpen")}{GetDaysLeftText(activity.UtcExpireTime, now)}"));
                resourceTipShown = true;
            }

            // Side story tips
            if (!string.IsNullOrEmpty(activity?.StageName) && shownSideStories.Add(activity.StageName))
            {
                if (inlines.Count > 0)
                {
                    inlines.Add(new LineBreak());
                }

                inlines.Add(new Run($"｢{activity.StageName}｣ {LocalizationHelper.GetString("TaskQueue.Stage.Label.DaysLeftOpen")}{GetDaysLeftText(activity.UtcExpireTime, now)}"));

                var affiliatedGames = _miniGameEntries
                    .Where(g => g.Activity == activity.StageName && g.BeingOpen)
                    .ToList();
                if (affiliatedGames.Count > 0)
                {
                    foreach (var game in affiliatedGames)
                    {
                        var gameName = string.IsNullOrEmpty(game.DisplayKey)
                            ? game.Display
                            : (LocalizationHelper.TryGetString(game.DisplayKey, out var loc) ? loc : game.Display);
                        inlines.Add(new LineBreak());
                        inlines.Add(new Run($"{LocalizationHelper.GetString("Toolbox.Title")}→{LocalizationHelper.GetString("Toolbox.MiniGame.Title")}→{gameName}"));
                    }
                }
            }

            // Side story Drop item tips
            if (stage.OrundumEfficiency is > 0)
            {
                if (inlines.Count > 0)
                {
                    inlines.Add(new LineBreak());
                }

                var efficiency = stage.OrundumEfficiency.Value.ToString("0.############################", CultureInfo.InvariantCulture);
                var efficiencyText = LocalizationHelper.GetStringFormat("TaskQueue.Stage.Label.OrundumEfficiency", efficiency);
                inlines.Add(new Run($"{stage.Value}: {efficiencyText}"));
            }
            else if (!string.IsNullOrEmpty(stage.Drop))
            {
                if (inlines.Count > 0)
                {
                    inlines.Add(new LineBreak());
                }

                var str = $"{stage.Value}: {ItemListHelper.GetItemName(stage.Drop) ?? stage.Drop}";
                var count = Instances.ToolboxViewModel?.DepotResult?.FirstOrDefault(d => d.Id == stage.Drop)?.DisplayCount;
                if (!string.IsNullOrEmpty(count))
                {
                    str += $" ({LocalizationHelper.GetString("TaskQueue.Stage.Label.Inventory")} {count})";
                }
                inlines.Add(new Run(str));
            }

            // Normal stage tips
            if (!string.IsNullOrEmpty(stage.Tip))
            {
                if (inlines.Count > 0)
                {
                    inlines.Add(new LineBreak());
                }

                if (stage.TipArgKeys is { Count: > 0 })
                {
                    // Tip 是含 {n} 占位符的模板，占位符序号与 DropGroups 掉落序一致，名称与库存数字按同一序号着色
                    var tipArgs = stage.TipArgKeys.Select(k => LocalizationHelper.GetString(k)).ToArray();
                    foreach (var segment in TipPlaceholderRegex.Split(stage.Tip))
                    {
                        if (segment.Length == 0)
                        {
                            continue;
                        }

                        if (segment[0] == '{' && segment[^1] == '}' && int.TryParse(segment[1..^1], out var argIndex)
                            && argIndex < tipArgs.Length)
                        {
                            var argRun = new Run(tipArgs[argIndex]);
                            if (stage.DropBrushKeys != null && argIndex < stage.DropBrushKeys.Count)
                            {
                                argRun.SetResourceReference(TextElement.ForegroundProperty, stage.DropBrushKeys[argIndex]);
                            }

                            inlines.Add(argRun);
                        }
                        else
                        {
                            inlines.Add(new Run(segment));
                        }
                    }
                }
                else
                {
                    inlines.Add(new Run(stage.Tip));
                }

                if (stage.WeightedDrops is { Count: > 0 }
                    && TryCalculateWeightedInventory(stage.WeightedDrops, Instances.ToolboxViewModel?.DepotResult, out var weightedTotal))
                {
                    // 用不间断空格连接标签与数值，窄栏自动折行时保持整个括号段不断裂
                    inlines.Add(new Run($" ({LocalizationHelper.GetString("TaskQueue.Stage.Label.Inventory")}\u00A0{weightedTotal.FormatNumber(false)})"));
                }
            }

            // Drop groups tips (for chip stages like PR-A-1/2)
            if (stage.DropGroups != null && stage.DropGroups.Count > 0
                && stage.DropGroups.SelectMany(i => i).Select(dropId => Instances.ToolboxViewModel?.DepotResult?.FirstOrDefault(d => d.Id == dropId)?.Count).Any(x => x >= 0))
            {
                if (inlines.Count > 0)
                {
                    inlines.Add(new LineBreak());
                }

                inlines.Add(new Run($"({LocalizationHelper.GetString("TaskQueue.Stage.Label.Inventory")} "));

                for (int g = 0; g < stage.DropGroups.Count; g++)
                {
                    var dropGroup = stage.DropGroups[g];
                    if (g > 0)
                    {
                        inlines.Add(new Run(" / "));
                    }

                    for (int i = 0; i < dropGroup.Count; i++)
                    {
                        if (i > 0)
                        {
                            inlines.Add(new Run("&"));
                        }

                        var dropId = dropGroup[i];
                        string countStr = Instances.ToolboxViewModel?.DepotResult?.FirstOrDefault(d => d.Id == dropId)?.DisplayCount ?? "--";

                        var countRun = new Run(countStr);
                        if (stage.DropBrushKeys != null && i < stage.DropBrushKeys.Count)
                        {
                            countRun.SetResourceReference(TextElement.ForegroundProperty, stage.DropBrushKeys[i]);
                        }

                        inlines.Add(countRun);
                    }
                }
                inlines.Add(new Run(")"));
            }
        }

        return inlines;
    }

    /// <summary>
    /// 按权重折算汇总库存；仅当至少存在一项有效库存（数量非负）时返回 <c>true</c>。
    /// </summary>
    /// <param name="weightedDrops">物品 ID 与折算权重列表。</param>
    /// <param name="depotResult">仓库识别结果集合。</param>
    /// <param name="total">折算后的总库存值。</param>
    /// <returns>存在至少一项有效库存时返回 <c>true</c>，否则返回 <c>false</c>。</returns>
    internal static bool TryCalculateWeightedInventory(
        IReadOnlyList<(string ItemId, int Weight)> weightedDrops,
        IEnumerable<ToolboxViewModel.DepotResultDate>? depotResult,
        out long total)
    {
        total = 0;
        if (depotResult == null || weightedDrops.Count == 0)
        {
            return false;
        }

        bool hasAny = false;
        foreach (var (itemId, weight) in weightedDrops)
        {
            var item = depotResult.FirstOrDefault(d => d.Id == itemId);
            if (item is { Count: >= 0 })
            {
                total += (long)item.Count * weight;
                hasAny = true;
            }
        }

        return hasAny;
    }

    /// <summary>
    /// Gets the days left text
    /// </summary>
    /// <param name="expireTime">活动结束时间</param>
    /// <param name="now">当前时间</param>
    /// <returns>活动剩余日期</returns>
    private static string GetDaysLeftText(DateTime expireTime, DateTime now)
    {
        int daysLeft = (expireTime - now).Days;
        return daysLeft > 0 ? daysLeft.ToString() : LocalizationHelper.GetString("TaskQueue.Stage.Label.LessThanOneDay");
    }

    /// <summary>
    /// Gets open stage list at specified day of week
    /// </summary>
    /// <param name="dayOfWeek">Day of week</param>
    /// <returns>Open stage list</returns>
    public IEnumerable<StageInfo> GetStageList(DayOfWeek dayOfWeek)
    {
        return _stages.Values.Where(stage => !stage.IsHidden && stage.IsStageOpen(dayOfWeek));
    }

    /// <summary>
    /// Gets all open or will open stage list
    /// </summary>
    /// <returns>Open or will open stage list</returns>
    public IEnumerable<StageInfo> GetStageList()
    {
        return _stages.Values.Where(stage => !stage.IsHidden && stage.IsStageOpenOrWillOpen());
    }
}
