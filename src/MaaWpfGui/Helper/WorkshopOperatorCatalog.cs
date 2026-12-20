// <copyright file="WorkshopOperatorCatalog.cs" company="MaaAssistantArknights">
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
using System.Collections.Generic;
using System.Linq;

namespace MaaWpfGui.Helper;

/// <summary>
/// 加工站库存保持可用的合成干员白名单（写死）：只收副产品产出概率提升 90% 及以上的干员。
/// 目标是省干员心情（副产物优先），产量不是第一目标。
/// </summary>
public static class WorkshopOperatorCatalog
{
    /// <summary>
    /// 干员可用范围类型。
    /// </summary>
    public enum ScopeKind
    {
        /// <summary>固定：只对该技能原文指定的材料类生效（号角/贾维/泥岩/熔泉…）。</summary>
        Fixed,

        /// <summary>可选范围：精英材料全类，品质范围由用户选择（年/芳汀/白铁）。</summary>
        Selectable,
    }

    /// <summary>
    /// 一条白名单干员。
    /// </summary>
    /// <summary>
    /// 一条白名单干员。FixedMaterialIds 是固定范围时的材料 id 集合，可选范围时为空。
    /// </summary>
    /// <param name="OperatorId">干员 id。</param>
    /// <param name="EliteRequirement">解锁该技能所需的精英化等级。</param>
    /// <param name="SkillName">技能名。</param>
    /// <param name="MinBonus">副产品产出概率提升（%）。</param>
    /// <param name="Kind">范围类型。</param>
    /// <param name="FixedMaterialIds">固定范围的材料 id 集合。</param>
    /// <param name="VariableBonus">加成是否随宿舍人数浮动（显示为「最高100%」）。</param>
    public sealed record OperatorEntry(
        string OperatorId,
        string EliteRequirement,
        string SkillName,
        int MinBonus,
        ScopeKind Kind,
        IReadOnlyList<string> FixedMaterialIds,
        bool VariableBonus = false);

    // 源岩类：固源岩 / 固源岩组 / 提纯源岩
    private static readonly string[] OrirockIds = ["30012", "30013", "30014"];

    // 异铁类：异铁 / 异铁组 / 异铁块
    private static readonly string[] OrironIds = ["30042", "30043", "30044"];

    // 聚酸酯类：聚酸酯 / 聚酸酯组 / 聚酸酯块
    private static readonly string[] PolyesterIds = ["30032", "30033", "30034"];

    // 装置类：装置 / 全新装置 / 改量装置
    private static readonly string[] DeviceIds = ["30062", "30063", "30064"];

    /// <summary>
    /// Gets 允许的合成干员（写死），按每名干员一行。
    /// 芳汀/白铁的加成是「每个宿舍内心情达标的干员数 ×5%」：4 间宿舍各 5 名 → 最多 100%。
    /// </summary>
    public static IReadOnlyList<OperatorEntry> Entries { get; } =
    [
        new("char_4039_horn", "精二", "DIY·炽合金", 100, ScopeKind.Fixed, ["31024"]),
        new("char_2014_nian", "精英0", "稀有金属辨识", 100, ScopeKind.Selectable, []),

        // 芳汀/白铁的加成随宿舍里心情达标的人数浮动（每宿舍每名 +5%），
        // 按“效率达标才用”原则，要求必须叠满 100% 才使用，否则跳过换下一位。
        new("char_271_spikes", "精一", "“人善其事”", 100, ScopeKind.Selectable, [], VariableBonus: true),
        new("char_4072_ironmn", "精二", "意相通", 100, ScopeKind.Selectable, [], VariableBonus: true),
        new("char_349_chiave", "精二", "DIY·装置", 90, ScopeKind.Fixed, DeviceIds),
        new("char_311_mudrok", "精二", "DIY·源岩", 90, ScopeKind.Fixed, OrirockIds),
        new("char_4229_aphris", "精二", "DIY·源岩", 90, ScopeKind.Fixed, OrirockIds),
        new("char_363_toddi", "精二", "DIY·异铁", 90, ScopeKind.Fixed, OrironIds),
        new("char_4207_branch", "精二", "余料利用", 90, ScopeKind.Fixed, OrironIds),
        new("char_346_aosta", "精二", "DIY·聚酸酯", 90, ScopeKind.Fixed, PolyesterIds),
    ];

    /// <summary>
    /// 品质范围可选值（只对 ScopeKind.Selectable 的干员有意义）。
    /// </summary>
    public static IReadOnlyList<string> MaterialScopes { get; } = ["all", "gold", "purple"];

    /// <summary>
    /// 品质范围 → 允许的目标材料稀有度集合；all 返回空集合表示不限制。
    /// </summary>
    /// <param name="scope">品质范围 key。</param>
    /// <returns>稀有度集合。</returns>
    public static IReadOnlyCollection<int> ScopeToRarities(string scope) => scope switch {
        "gold" => [4],
        "purple" => [3],
        _ => [],
    };

    /// <summary>
    /// 查找干员条目。
    /// </summary>
    /// <param name="operatorId">干员 id。</param>
    /// <returns>条目或 null。</returns>
    public static OperatorEntry? Find(string operatorId) => Entries.FirstOrDefault(e => e.OperatorId == operatorId);
}
