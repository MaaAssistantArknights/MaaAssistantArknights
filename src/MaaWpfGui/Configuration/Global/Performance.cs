// <copyright file="Performance.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Models;

namespace MaaWpfGui.Configuration.Global;

/// <summary>
/// 性能设置（全局，GPU 偏好与渲染模式为机器级语义，不随档案切换）
/// </summary>
public partial class Performance : NotifyPropertyChangedWithValue
{
    public bool UseGpu { get; set; } = true;

    public string GpuDescription { get; set; } = string.Empty;

    public string GpuInstancePath { get; set; } = string.Empty;

    public bool AllowDeprecatedGpu { get; set; }

    /// <summary>
    /// Gets or sets a value indicating whether to keep using the selected GPU even if it is unsupported.
    /// </summary>
    public bool DisableGpuAutoFallback { get; set; }

    public bool IgnoreBadModulesAndUseSoftwareRendering { get; set; }

    public InferenceBackend Backend { get; set; } = InferenceBackend.Auto;
}
