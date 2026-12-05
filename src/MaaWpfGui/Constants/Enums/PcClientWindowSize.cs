// <copyright file="PcClientWindowSize.cs" company="MaaAssistantArknights">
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

namespace MaaWpfGui.Constants.Enums;

/// <summary>
/// 连接 PC 客户端前希望把游戏窗口客户区调整到的大小
/// </summary>
public enum PcClientWindowSize
{
    /// <summary>
    /// 不调整
    /// </summary>
    None,

    /// <summary>
    /// 1280x720
    /// </summary>
    Size1280x720,

    /// <summary>
    /// 1920x1080
    /// </summary>
    Size1920x1080,
}
