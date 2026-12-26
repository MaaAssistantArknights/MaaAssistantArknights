// <copyright file="WorkshopOperatorItemViewModel.cs" company="MaaAssistantArknights">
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
using JetBrains.Annotations;
using MaaWpfGui.Helper;
using MaaWpfGui.Utilities.ValueType;
using Stylet;

namespace MaaWpfGui.ViewModels.Items;

/// <summary>
/// 加工站库存保持的合成干员配置项（干员来自写死的白名单，不可改效率/材料范围）。
/// </summary>
public partial class WorkshopOperatorItemViewModel : PropertyChangedBase
{
    private string _operatorId = string.Empty;
    private string _materialScope = "all";

    public string OperatorId
    {
        get => _operatorId;
        set {
            if (SetAndNotify(ref _operatorId, value))
            {
                RefreshTitle();
            }
        }
    }

    public string MaterialScope
    {
        get => _materialScope;
        set {
            if (SetAndNotify(ref _materialScope, value))
            {
                NotifyOfPropertyChange(nameof(ScopeText));
            }
        }
    }

    /// <summary>
    /// Gets 干员显示名，如「年 (精英0)」。
    /// </summary>
    public string Display => WorkshopOperatorCatalog.Find(OperatorId) is { } e
        ? $"{DataHelper.GetLocalizedCharacterName(DataHelper.Characters.GetValueOrDefault(e.OperatorId)) ?? e.OperatorId} ({e.EliteRequirement})"
        : OperatorId;

    /// <summary>
    /// Gets 效率说明，如「+100%」；芳汀/白铁按宿舍人数浮动，显示「最高100%」。
    /// </summary>
    public string SkillText => WorkshopOperatorCatalog.Find(OperatorId) is { } e
        ? e.VariableBonus
            ? LocalizationHelper.GetStringFormat("TaskQueue.WorkshopMaintain.BonusUpTo", "100")
            : $"+{e.MinBonus}%"
        : string.Empty;

    /// <summary>
    /// Gets a value indicating whether 该干员的材料品质范围可以选择（年/芳汀/白铁）。
    /// </summary>
    public bool CanSelectScope => WorkshopOperatorCatalog.Find(OperatorId)?.Kind == WorkshopOperatorCatalog.ScopeKind.Selectable;

    /// <summary>
    /// Gets 该干员的材料范围说明（固定范围时显示对应材料组）。
    /// </summary>
    public string ScopeText
    {
        get {
            if (WorkshopOperatorCatalog.Find(OperatorId) is not { } e)
            {
                return string.Empty;
            }
            if (e.Kind == WorkshopOperatorCatalog.ScopeKind.Selectable)
            {
                return MaterialScope switch {
                    "gold" => LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.ScopeGold"),
                    "purple" => LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.ScopePurple"),
                    _ => LocalizationHelper.GetString("TaskQueue.WorkshopMaintain.ScopeAll"),
                };
            }
            return string.Join("/", e.FixedMaterialIds.Where(ItemListHelper.ArkItems.ContainsKey).Select(id => ItemListHelper.GetItemName(id)));
        }
    }

    public void RefreshTitle()
    {
        NotifyOfPropertyChange(nameof(Display));
        NotifyOfPropertyChange(nameof(SkillText));
        NotifyOfPropertyChange(nameof(CanSelectScope));
        NotifyOfPropertyChange(nameof(ScopeText));
    }
}
