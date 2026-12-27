// <copyright file="TutorialChallengeProgress.cs" company="MaaAssistantArknights">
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
using System.Linq;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using Newtonsoft.Json;

namespace MaaWpfGui.Models.TutorialChallenge;

/// <summary>
/// 教程关卡进度存档，经 <see cref="JsonDataHelper"/> 存于 data/TutorialChallengeProgress.json，
/// 记录每关通关标记与商城已兑换项；牛牛币可用余额由已通关关卡总收入减去已兑换项总价推导，不单独落盘。
/// </summary>
public static class TutorialChallengeProgress
{
    private static HashSet<string> _clearedLevels = [];
    private static HashSet<string> _purchasedItems = [];
    private static bool _loaded;

    /// <summary>
    /// 通关标记或已兑换商品变更时触发，用于通知教程关卡清单页与商城同步刷新。
    /// </summary>
    public static event EventHandler? Changed;

    /// <summary>
    /// Gets 累计获得的牛牛币总量，等于已通关关卡的难度值之和。
    /// </summary>
    public static decimal TotalEarnedCoins
    {
        get
        {
            EnsureLoaded();
            return TutorialChallengeLevels.All
                .Where(level => _clearedLevels.Contains(level.Id))
                .Sum(level => (decimal)level.Difficulty);
        }
    }

    /// <summary>
    /// Gets 商城已消耗的牛牛币总量。
    /// </summary>
    public static decimal TotalSpentCoins
    {
        get
        {
            EnsureLoaded();
            return TutorialChallengeShopItems.All
                .Where(item => _purchasedItems.Contains(item.Id))
                .Sum(item => item.Price);
        }
    }

    /// <summary>
    /// Gets 当前可用的牛牛币余额。
    /// </summary>
    public static decimal CoinCount => Math.Max(0m, TotalEarnedCoins - TotalSpentCoins);

    /// <summary>
    /// 将牛牛币数值格式化为展示文本，整数省略小数点，小数最多保留两位且不带尾零。
    /// </summary>
    /// <param name="amount">牛牛币数量。</param>
    /// <returns>格式化后的数值文本。</returns>
    public static string FormatCoins(decimal amount) => amount.ToString("0.##", CultureInfo.InvariantCulture);

    /// <summary>
    /// 判断指定关卡是否已通关。
    /// </summary>
    /// <param name="levelId">关卡 Id。</param>
    /// <returns>已通关返回 true。</returns>
    public static bool IsCleared(string levelId)
    {
        EnsureLoaded();
        return _clearedLevels.Contains(levelId);
    }

    /// <summary>
    /// 判断指定商城商品是否已兑换。
    /// </summary>
    /// <param name="itemId">商品 Id。</param>
    /// <returns>已兑换返回 true。</returns>
    public static bool IsPurchased(string itemId)
    {
        EnsureLoaded();
        return _purchasedItems.Contains(itemId);
    }

    /// <summary>
    /// Gets 已通关关卡数（模拟空间奖章成就的进度源）。
    /// </summary>
    public static int ClearedCount
    {
        get
        {
            EnsureLoaded();
            return _clearedLevels.Count;
        }
    }

    /// <summary>
    /// 加载进度文件；文件缺失或损坏按空进度处理。
    /// </summary>
    public static void Load()
    {
        _clearedLevels = [];
        _purchasedItems = [];

        var data = JsonDataHelper.Get<ProgressData>(JsonDataKey.TutorialChallengeProgress);
        if (data?.ClearedLevels is { } list)
        {
            // 下线关卡的旧记录不计入通关数和奖章进度。
            var registered = TutorialChallengeLevels.All.Select(level => level.Id).ToHashSet();
            _clearedLevels = [.. list.Where(registered.Contains)];
        }

        if (data?.PurchasedItems is { } purchased)
        {
            var registeredItems = TutorialChallengeShopItems.All.Select(item => item.Id).ToHashSet();
            _purchasedItems = [.. purchased.Where(registeredItems.Contains)];
        }

        _loaded = true;
    }

    /// <summary>
    /// 标记关卡已通关并写盘；已在集合内则跳过。
    /// </summary>
    /// <param name="levelId">关卡 Id。</param>
    public static void MarkCleared(string levelId)
    {
        EnsureLoaded();
        if (!_clearedLevels.Add(levelId))
        {
            return;
        }

        Save();
        Changed?.Invoke(null, EventArgs.Empty);
    }

    /// <summary>
    /// 尝试使用牛牛币兑换指定商品；余额不足或商品未注册时返回 false。
    /// </summary>
    /// <param name="itemId">商品 Id。</param>
    /// <returns>兑换成功或本就已拥有返回 true，否则返回 false。</returns>
    public static bool TryPurchase(string itemId)
    {
        EnsureLoaded();
        var item = TutorialChallengeShopItems.FindById(itemId);
        if (item is null)
        {
            return false;
        }

        if (_purchasedItems.Contains(item.Id))
        {
            return true;
        }

        if (CoinCount < item.Price)
        {
            return false;
        }

        _purchasedItems.Add(item.Id);
        Save();
        Changed?.Invoke(null, EventArgs.Empty);
        return true;
    }

    private static void EnsureLoaded()
    {
        if (!_loaded)
        {
            Load();
        }
    }

    private static void Save()
    {
        var data = new ProgressData
        {
            ClearedLevels = [.. _clearedLevels],
            PurchasedItems = [.. _purchasedItems],
        };
        JsonDataHelper.Set(JsonDataKey.TutorialChallengeProgress, data);
    }

    private class ProgressData
    {
        [JsonProperty("clearedLevels")]
        public List<string> ClearedLevels { get; set; } = [];

        [JsonProperty("purchasedItems")]
        public List<string> PurchasedItems { get; set; } = [];
    }
}
