// <copyright file="ThemeHelper.cs" company="MaaAssistantArknights">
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

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Data;
using System.Windows.Media;
using HandyControl.Themes;
using HandyControl.Tools;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants;
using MaaWpfGui.WineCompat;
using Microsoft.Win32;
using Serilog;
using Stylet;

namespace MaaWpfGui.Helper;

public static class ThemeHelper
{
    private static readonly ILogger _logger = Log.ForContext(typeof(ThemeHelper));
    #region Swith Theme

    private static void SystemEvents_UserPreferenceChanged(object sender, UserPreferenceChangedEventArgs e)
    {
        ThemeManager.Current.ApplicationTheme = ThemeManager.GetSystemTheme(isSystemTheme: false);

        if (!WineRuntimeInformation.IsRunningUnderWine)
        {
            ThemeManager.Current.AccentColor = ThemeManager.Current.GetAccentColorFromSystem();
        }

        Application.Current.Resources["TitleBrush"] = ThemeManager.Current.AccentColor;

        // 系统主题切换后，莫奈调色板需要按新的明暗模式重新生成
        ReapplyMonet();
    }

    public static void SwitchToLightMode()
    {
        SystemEvents.UserPreferenceChanged -= SystemEvents_UserPreferenceChanged;
        ThemeManager.Current.UsingWindowsAppTheme = false;
        ThemeManager.Current.ApplicationTheme = ApplicationTheme.Light;
        Application.Current.Resources["TitleBrush"] = ThemeManager.Current.AccentColor;
        ReapplyMonet();
    }

    public static void SwitchToDarkMode()
    {
        SystemEvents.UserPreferenceChanged -= SystemEvents_UserPreferenceChanged;
        ThemeManager.Current.UsingWindowsAppTheme = false;
        ThemeManager.Current.ApplicationTheme = ApplicationTheme.Dark;
        Application.Current.Resources["TitleBrush"] = ThemeManager.Current.AccentColor;
        ReapplyMonet();
    }

    public static void SwitchToSyncWithOsMode()
    {
        if (WineRuntimeInformation.IsRunningUnderWine)
        {
            ThemeManager.Current.ApplicationTheme = ThemeManager.GetSystemTheme(isSystemTheme: false);
        }
        else
        {
            ThemeManager.Current.UsingWindowsAppTheme = true;
            SystemEvents.UserPreferenceChanged += SystemEvents_UserPreferenceChanged;
        }

        Application.Current.Resources["TitleBrush"] = ThemeManager.Current.AccentColor;
        ReapplyMonet();
    }

    #endregion Swith Theme

    #region Monet（莫奈取色）

    /// <summary>
    /// 莫奈自行创建并写入 <see cref="Application.Resources"/> 的可原地改色画刷与颜色载体。
    /// 画刷的 <see cref="SolidColorBrush.ColorProperty"/> 绑定到载体后 <see cref="Freezable.CanFreeze"/> 为 false，
    /// 不会被 <see cref="ResourceDictionary"/> 自动冻结，改色时直接经渲染通道同步，不触发全树 DynamicResource 重解析。
    /// </summary>
    private static readonly Dictionary<string, (MonetColorHolder Holder, SolidColorBrush Brush)> _monetBrushes = [];

    /// <summary>
    /// 缓存的莫奈调色板的生成参数，用于明暗切换与不透明度变化时重新生成。
    /// 为 null 表示莫奈取色未启用。
    /// </summary>
    private static Color? _monetBaseColor;

    /// <summary>
    /// 缓存的背景图不透明度，用于 ReapplyMonet 时重新生成调色板。
    /// </summary>
    private static int _monetBackgroundOpacity = 50;

    /// <summary>
    /// 已同步到 <see cref="ThemeManager.AccentColor"/> 的主色，仅在颜色变化时触发主题字典重建。
    /// </summary>
    private static Color? _lastAppliedAccentColor;

    /// <summary>
    /// 莫奈取色是否已启用（即是否已调用过 ApplyMonetPalette 且未 Revert）。
    /// </summary>
    public static bool IsMonetActive => _monetBaseColor != null;

    /// <summary>
    /// 获取当前是否处于深色模式。
    /// </summary>
    /// <returns>深色模式返回 true。</returns>
    public static bool IsDarkMode()
    {
        return ThemeManager.Current.ApplicationTheme == ApplicationTheme.Dark;
    }

    /// <summary>
    /// 应用莫奈调色板，覆盖主题资源中的主色系和背景色系。
    /// </summary>
    /// <param name="baseColor">提取或用户选定的主色。</param>
    /// <param name="backgroundOpacity">背景图不透明度 (0~100)，影响文字色与主色的明度选取。</param>
    public static void ApplyMonetPalette(Color baseColor, int backgroundOpacity = 50)
    {
        var isDark = IsDarkMode();
        _monetBaseColor = baseColor;
        _monetBackgroundOpacity = backgroundOpacity;

        // 调色板计算可在任意线程完成，无需占用 UI 线程
        var palette = MonetPaletteHelper.Generate(baseColor, isDark, backgroundOpacity);

        // 只有实际写入 WPF 资源才需要在 UI 线程执行
        Execute.OnUIThread(() =>
        {
            ApplyPaletteToResources(palette, baseColor);
        });
    }

    /// <summary>
    /// 异步应用莫奈调色板：计算在后台线程，资源写入在 UI 线程。
    /// 适用于切换背景图或选色等异步链路。
    /// </summary>
    /// <param name="baseColor">提取或用户选定的主色。</param>
    /// <param name="backgroundOpacity">背景图不透明度 (0~100)，影响文字色与主色的明度选取。</param>
    /// <param name="cancellationToken">取消令牌，用于防抖时取消过期的调色板计算。</param>
    /// <returns>表示异步操作的任务。</returns>
    public static async Task ApplyMonetPaletteAsync(Color baseColor, int backgroundOpacity = 50, CancellationToken cancellationToken = default)
    {
        var isDark = IsDarkMode();

        // 在后台线程计算调色板
        var palette = await Task.Run(() => MonetPaletteHelper.Generate(baseColor, isDark, backgroundOpacity), cancellationToken)
            .ConfigureAwait(true);

        cancellationToken.ThrowIfCancellationRequested();

        // 在 UI 线程写入资源
        await Execute.OnUIThreadAsync(() =>
        {
            // 应用前再核对一次取消状态，丢弃过时调色板且不向 Dispatcher 抛出取消异常
            if (cancellationToken.IsCancellationRequested)
            {
                return;
            }

            _monetBaseColor = baseColor;
            _monetBackgroundOpacity = backgroundOpacity;
            ApplyPaletteToResources(palette, baseColor);
        });
    }

    /// <summary>
    /// 仅按新的背景不透明度原地刷新当前已激活的莫奈调色板。
    /// 跳过 <see cref="ThemeManager.AccentColor"/> 重建与资源字典替换，供滑块拖动时零停顿更新。
    /// </summary>
    /// <param name="backgroundOpacity">新的背景图不透明度 (0~100)。</param>
    /// <returns>已激活且刷新完成返回 true；莫奈尚未激活返回 false。</returns>
    public static bool UpdateMonetOpacity(int backgroundOpacity)
    {
        if (_monetBaseColor is not { } baseColor)
        {
            return false;
        }

        if (_monetBackgroundOpacity == backgroundOpacity)
        {
            return true;
        }

        _monetBackgroundOpacity = backgroundOpacity;
        var palette = MonetPaletteHelper.Generate(baseColor, IsDarkMode(), backgroundOpacity);

        Execute.OnUIThread(() =>
        {
            ApplyPaletteToResources(palette, baseColor);
        });

        return true;
    }

    /// <summary>
    /// 复用已缓存的主色与不透明度重新应用当前莫奈调色板（例如切换遮罩中性开关时）。
    /// </summary>
    /// <returns>已激活且刷新完成返回 true；莫奈尚未激活返回 false。</returns>
    public static bool RefreshMonetPalette()
    {
        if (_monetBaseColor is not { } baseColor)
        {
            return false;
        }

        ApplyMonetPalette(baseColor, _monetBackgroundOpacity);
        return true;
    }

    /// <summary>
    /// 将已计算好的调色板写入 WPF 资源（必须在 UI 线程调用）。
    /// </summary>
    private static void ApplyPaletteToResources(Dictionary<string, Color> palette, Color baseColor)
    {
        // 仅在 baseColor 真正变化时才更新 AccentColor：每次赋值都会触发 HandyControl
        // 重建内部主题字典并引发整棵视觉树重算，是拖动不透明度滑块卡顿的主要来源
        if (_lastAppliedAccentColor != baseColor)
        {
            ThemeManager.Current.AccentColor = new SolidColorBrush(baseColor);
            _lastAppliedAccentColor = baseColor;
        }

        var keepMaskNeutral = ConfigFactory.Root.Gui.BackgroundMonetKeepMaskNeutral;
        var resources = Application.Current.Resources;

        foreach (var (key, color) in palette)
        {
            // 开关开启时：遮罩层（RegionBrushOpacity*）与标题栏遮罩（RegionBrush 等背景体系）
            // 不应用莫奈取色：移除莫奈直接覆盖项，让底层主题字典的默认值重新生效。
            // 不能只 continue，否则之前写入的莫奈色仍残留在资源里，界面不会即时变化
            if (keepMaskNeutral && MonetPaletteHelper.BackgroundMaskKeys.Contains(key))
            {
                if (_monetBrushes.Remove(key, out var removed))
                {
                    BindingOperations.ClearBinding(removed.Brush, SolidColorBrush.ColorProperty);
                }

                if (resources.Contains(key))
                {
                    resources.Remove(key);
                }

                continue;
            }

            // 原地修改莫奈自持画刷的颜色载体，避免重写 ResourceDictionary 引发全树 DynamicResource 失效与布局重算
            if (_monetBrushes.TryGetValue(key, out var existing)
                && resources.Contains(key)
                && ReferenceEquals(resources[key], existing.Brush))
            {
                if (existing.Holder.Color != color)
                {
                    existing.Holder.Color = color;
                }

                continue;
            }

            var holder = new MonetColorHolder { Color = color };
            var newBrush = new SolidColorBrush();
            BindingOperations.SetBinding(
                newBrush,
                SolidColorBrush.ColorProperty,
                new Binding(nameof(MonetColorHolder.Color)) { Source = holder });

            _monetBrushes[key] = (holder, newBrush);
            resources[key] = newBrush;
        }
    }

    private static void ClearMonetBrushes()
    {
        foreach (var (_, brush) in _monetBrushes.Values)
        {
            BindingOperations.ClearBinding(brush, SolidColorBrush.ColorProperty);
        }

        _monetBrushes.Clear();
    }

    /// <summary>
    /// 回退莫奈调色板，恢复所有被覆盖的 brush 到原始值。
    /// </summary>
    public static void RevertMonetPalette()
    {
        if (_monetBaseColor == null)
        {
            return;
        }

        _monetBaseColor = null;

        // 只有资源写入需要在 UI 线程
        Execute.OnUIThread(() =>
        {
            ClearMonetBrushes();
            _lastAppliedAccentColor = null;

            // 移除莫奈写入 Application.Current.Resources 的直接覆盖项，
            // 让底层主题字典的值（随明暗切换自动更新）重新生效。
            // 不能将保存的原始 brush 写回，它们是启用莫奈时的快照，
            // 写回后会成为永久的 app 级覆盖，导致后续亮色/暗色模式切换异常。
            foreach (var key in MonetPaletteHelper.PaletteKeys)
            {
                Application.Current.Resources.Remove(key);
            }

            // 恢复 AccentColor 到系统值（HandyControl 会据此重写内部 brush）
            if (!WineRuntimeInformation.IsRunningUnderWine)
            {
                ThemeManager.Current.AccentColor = ThemeManager.Current.GetAccentColorFromSystem();
            }

            Application.Current.Resources["TitleBrush"] = ThemeManager.Current.AccentColor;
        });
    }

    /// <summary>
    /// 当莫奈取色启用时，使用缓存的 baseColor 重新生成调色板。
    /// 用于明暗模式切换后同步更新。
    /// </summary>
    public static void ReapplyMonet()
    {
        if (_monetBaseColor is Color color)
        {
            var palette = MonetPaletteHelper.Generate(color, IsDarkMode(), _monetBackgroundOpacity);

            // 明暗模式切换后，HandyControl 会通过 ThemeResources 切换底层主题字典，
            // 在同一次 UI 回调中先清理旧直接覆盖项与画刷缓存，再写入新主题调色板，避免切换瞬间闪烁
            Execute.OnUIThread(() =>
            {
                _monetBrushes.Clear();
                _lastAppliedAccentColor = null;

                foreach (var key in MonetPaletteHelper.PaletteKeys)
                {
                    Application.Current.Resources.Remove(key);
                }

                ApplyPaletteToResources(palette, color);
            });
        }
    }

    private sealed class MonetColorHolder : DependencyObject
    {
        public static readonly DependencyProperty ColorProperty = DependencyProperty.Register(
            nameof(Color),
            typeof(Color),
            typeof(MonetColorHolder),
            new PropertyMetadata(Colors.Transparent));

        public Color Color
        {
            get => (Color)GetValue(ColorProperty);
            set => SetValue(ColorProperty, value);
        }
    }

    #endregion Monet（莫奈取色）

    #region Check UiLogColor

    // In official version, using ResourceHelper.GetSkin
    private static readonly Color _lightBackground = ((SolidColorBrush)ThemeResources.Current.GetThemeDictionary("Light")["RegionBrush"]).Color;

    private static readonly Color _darkBackground = ((SolidColorBrush)ThemeResources.Current.GetThemeDictionary("Dark")["RegionBrush"]).Color;

    public static bool SimilarToBackground(Color color)
    {
        return ColorDistance(color, _lightBackground) == 0 || ColorDistance(color, _darkBackground) == 0;
    }

    /// <summary>
    /// Gets the distance between colors c1 and c2.
    /// </summary>
    /// <param name="c1">The color c1.</param>
    /// <param name="c2">The color c2.</param>
    /// <returns>The distance from 0 to 35.</returns>
    public static int ColorDistance(Color c1, Color c2)
    {
        // https://www.compuphase.com/cmetric.htm
        long rmean = (c1.R + c2.R) / 2;
        long r = c1.R - c2.R;
        long g = c1.G - c2.G;
        long b = c1.B - c2.B;
        return (int)(((((512 + rmean) * r * r) >> 8) + (4 * g * g) + (((767 - rmean) * b * b) >> 8)) >> 14);
    }

    #endregion Check UiLogColor

    #region Convert

    public const string DefaultKey = UiLogColor.Message;

    public static SolidColorBrush DefaultBrush => ResourceHelper.GetResource<SolidColorBrush>(DefaultKey);

    public static Color DefaultColor => DefaultBrush.Color;

    public static string DefaultHexString => $"#{DefaultColor.A:X2}{DefaultColor.R:X2}{DefaultColor.G:X2}{DefaultColor.B:X2}";

    public static string Color2HexString(Color color, bool keepAlpha = false)
    {
        return keepAlpha
            ? $"#{color.A:X2}{color.R:X2}{color.G:X2}{color.B:X2}"
            : $"#FF{color.R:X2}{color.G:X2}{color.B:X2}";
    }

    [UsedImplicitly]
    public static string Brush2HexString(SolidColorBrush brush, bool keepAlpha = false)
    {
        return brush != null
            ? Color2HexString(brush.Color, keepAlpha)
            : DefaultHexString;
    }

    public static Color String2Color(string str)
    {
        if (string.IsNullOrWhiteSpace(str))
        {
            return DefaultColor;
        }

        try
        {
            object obj = ColorConverter.ConvertFromString(str);
            if (obj is Color color)
            {
                return color;
            }
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to parse color string {ColorString}, using default color", str);
            return DefaultColor;
        }

        return DefaultColor;
    }

    public static SolidColorBrush String2Brush(string str)
    {
        return new SolidColorBrush(String2Color(str));
    }

    #endregion Convert
}
