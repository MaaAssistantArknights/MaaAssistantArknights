// <copyright file="UILogColor.cs" company="MaaAssistantArknights">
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

using JetBrains.Annotations;

namespace MaaWpfGui.Constants;

/// <summary>
/// The recommended colors for logs.
/// </summary>
public static class UiLogColor
{
    public const string Text = "PrimaryTextBrush";

    /// <summary>
    /// The recommended color for success logs.
    /// </summary>
    public const string Success = "SuccessLogBrush";

    /// <summary>
    /// The recommended color for error logs.
    /// </summary>
    public const string Error = "ErrorLogBrush";

    /// <summary>
    /// The recommended color for warning logs.
    /// </summary>
    public const string Warning = "WarningLogBrush";

    /// <summary>
    /// The recommended color for info logs.
    /// </summary>
    public const string Info = "InfoLogBrush";

    /// <summary>
    /// The recommended color for trace logs.
    /// </summary>
    public const string Trace = "TraceLogBrush";

    /// <summary>
    /// The recommended color for message logs.
    /// </summary>
    public const string Message = "MessageLogBrush";

    /// <summary>
    /// The recommended color for rare operator logs.
    /// </summary>
    public const string RareOperator = "RareOperatorLogBrush";

    /// <summary>
    /// The recommended color for robot operator logs.
    /// </summary>
    [UsedImplicitly]
    public const string RobotOperator = "RobotOperatorLogBrush";

    #region 公招

    /// <summary>
    /// The recommended color for 1-star operators (also used for robot operators).
    /// </summary>
    public const string Star1Operator = "Star1OperatorLogBrush";

    /// <summary>
    /// The recommended color for 1-star operators when potential is full.
    /// </summary>
    public const string Star1OperatorPotentialFull = "Star1OperatorLogBrushPotentialFull";

    /// <summary>
    /// The recommended color for 2-star operators.
    /// </summary>
    public const string Star2Operator = "Star2OperatorLogBrush";

    /// <summary>
    /// The recommended color for 2-star operators when potential is full.
    /// </summary>
    public const string Star2OperatorPotentialFull = "Star2OperatorLogBrushPotentialFull";

    /// <summary>
    /// The recommended color for 3-star operators.
    /// </summary>
    public const string Star3Operator = "Star3OperatorLogBrush";

    /// <summary>
    /// The recommended color for 3-star operators when potential is full.
    /// </summary>
    public const string Star3OperatorPotentialFull = "Star3OperatorLogBrushPotentialFull";

    /// <summary>
    /// The recommended color for 4-star operators.
    /// </summary>
    public const string Star4Operator = "Star4OperatorLogBrush";

    /// <summary>
    /// The recommended color for 4-star operators when potential is full.
    /// </summary>
    public const string Star4OperatorPotentialFull = "Star4OperatorLogBrushPotentialFull";

    /// <summary>
    /// The recommended color for 5-star operators.
    /// </summary>
    public const string Star5Operator = "Star5OperatorLogBrush";

    /// <summary>
    /// The recommended color for 5-star operators when potential is full.
    /// </summary>
    public const string Star5OperatorPotentialFull = "Star5OperatorLogBrushPotentialFull";

    /// <summary>
    /// The recommended color for 6-star operators.
    /// </summary>
    public const string Star6Operator = "Star6OperatorLogBrush";

    /// <summary>
    /// The recommended color for 6-star operators when potential is full.
    /// </summary>
    public const string Star6OperatorPotentialFull = "Star6OperatorLogBrushPotentialFull";

    #endregion

    /// <summary>
    /// The recommended color for file downloading or downloaded or download failed.
    /// </summary>
    public const string Download = "DownloadLogBrush";

    /// <summary>
    /// Rainbow flowing brush for celebratory / fully-enhanced logs.
    /// </summary>
    public const string Rainbow = "RainbowFlowBrush";

    /// <summary>
    /// The recommended color for MuMu special screenshot.
    /// </summary>
    public const string MuMuSpecialScreenshot = "MuMuSpecialScreenshot";

    /// <summary>
    /// The recommended color for LD special screenshot.
    /// </summary>
    public const string LdSpecialScreenshot = "LdSpecialScreenshot";

    /// <summary>
    /// The recommended color for WSA special screenshot.
    /// </summary>
    public const string WsaSpecialScreenshot = "WsaSpecialScreenshot";

    // I.S. Colors

    /// <summary>
    /// The recommended color for success fights.
    /// </summary>
    public const string SuccessIS = "SuccessIS";

    /// <summary>
    /// The recommended color for Safe House events.
    /// </summary>
    public const string SafehouseIS = "SafehouseIS";

    /// <summary>
    /// The recommended color for Trader events.
    /// </summary>
    public const string TraderIS = "TraderIS";

    /// <summary>
    /// The recommended color for standard events.
    /// </summary>
    public const string EventIS = "EventIS";

    /// <summary>
    /// The recommended color for truth events.
    /// </summary>
    public const string TruthIS = "TruthIS";

    /// <summary>
    /// The recommended color for standard fights.
    /// </summary>
    public const string CombatIS = "CombatIS";

    /// <summary>
    /// The recommended color for emergency fights.
    /// </summary>
    public const string EmergencyIS = "EmergencyIS";

    /// <summary>
    /// The recommended color for boss fights.
    /// </summary>
    public const string BossIS = "BossIS";

    /// <summary>
    /// The recommended color for abandoned.
    /// </summary>
    public const string ExplorationAbandonedIS = "ExplorationAbandonedIS";

    // Bosky Passage Node Colors (JieGarden Theme)

    /// <summary>
    /// The recommended color for Omissions node (拾遗).
    /// </summary>
    public const string BoskyOmissionsIS = "BoskyOmissionsIS";

    /// <summary>
    /// The recommended color for Legend node (传说).
    /// </summary>
    public const string BoskyLegendIS = "BoskyLegendIS";

    /// <summary>
    /// The recommended color for OldShop node (故肆).
    /// </summary>
    public const string BoskyOldShopIS = "BoskyOldShopIS";

    /// <summary>
    /// The recommended color for Scheme node (筹谋).
    /// </summary>
    public const string BoskySchemeIS = "BoskySchemeIS";

    /// <summary>
    /// The recommended color for Playtime node (常乐).
    /// </summary>
    public const string BoskyPlaytimeIS = "BoskyPlaytimeIS";

    /// <summary>
    /// The recommended color for Doubts node (杂疑).
    /// </summary>
    public const string BoskyDoubtsIS = "BoskyDoubtsIS";

    // 颜色在MaaWpfGui\Res\Themes中定义
    // Brush are defined in MaaWpfGui\Res\Themes
}
