// <copyright file="TouchMode.cs" company="MaaAssistantArknights">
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

namespace MaaWpfGui.Constants.Enums;

public enum TouchMode
{
    /// <summary>
    /// MiniTouch 触控模式，适用于大多数设备，默认。
    /// </summary>
    MiniTouch = 0,

    /// <summary>
    /// MaaTouch 触控模式，适用于部分设备，雷电模拟器用可能会有拖动问题。
    /// </summary>
    MaaTouch = 1,

    /// <summary>
    /// Adb 触控模式，适用于部分设备，巨几把慢。
    /// </summary>
    Adb = 2,

    /// <summary>
    /// MuMu external renderer IPC 触控，仅截图增强启用时可选。
    /// </summary>
    MumuExtras = 4,

    /// <summary>
    /// ModAVD 宿主侧触控（modavd_extras 库），不可用时 Core 自动降级为 MaaTouch。
    /// </summary>
    ModAvdExtras = 5,

    /// <summary>
    /// WSA 增强触控（自动换算 WSA freeform 窗口坐标，优先 MaaTouch-WSA-extra，按需回退 Win32 宿主 AnchoredTouch，不回退 ADB）。
    /// </summary>
    WsaExtras = 6,

    /// <summary>
    /// MaaFw 插件控制单元模式（选中后显示自定义控制单元下拉列表，由其指定加载的插件库）。
    /// </summary>
    MaaFw = 7,
}
