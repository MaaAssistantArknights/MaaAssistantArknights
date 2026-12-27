// <copyright file="Background.cs" company="MaaAssistantArknights">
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
using System.Windows.Media;
using MaaWpfGui.Models;

namespace MaaWpfGui.Configuration.Global;

/// <summary>
/// 背景设置
/// </summary>
public partial class Background : NotifyPropertyChangedWithValue
{
    public string ImagePath { get; set; } = "Res/Backgrounds/Wallpapers/background.png";

    /// <summary>
    /// Gets or sets 当前启用的交互式动态背景标识；为空时展示 <see cref="ImagePath"/> 对应的静态壁纸。
    /// </summary>
    public string? InteractiveBackgroundId { get; set; }

    public Stretch StretchMode { get; set; } = Stretch.Fill;

    public int Opacity { get; set; } = 50;

    public int BlurEffectRadius { get; set; } = 5;
}
