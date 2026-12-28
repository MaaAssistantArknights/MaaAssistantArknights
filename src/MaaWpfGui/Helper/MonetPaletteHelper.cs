// <copyright file="MonetPaletteHelper.cs" company="MaaAssistantArknights">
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
using System.Windows.Media;

namespace MaaWpfGui.Helper;

/// <summary>
/// 根据提取到的主色，通过 HSL 与 WCAG 相对亮度计算生成 Material You 风格的主题色板。
/// <para>
/// 背景体系与文字色沿明暗方向分配明度；主色系（<c>PrimaryBrush</c> / <c>DarkPrimaryBrush</c>）
/// 按 WCAG 相对亮度约束上界，保证其上的亮色图标与文字（<c>TextIconBrush</c>）在任意色相与背景不透明度下均保持清晰对比度。
/// </para>
/// </summary>
public static class MonetPaletteHelper
{
    /// <summary>
    /// 需要生成的主题资源 key 列表。
    /// </summary>
    public static readonly string[] PaletteKeys =
    [
        "PrimaryBrush",
        "DarkPrimaryBrush",
        "LightPrimaryBrush",
        "TitleBrush",
        "RegionBrush",
        "SecondaryRegionBrush",
        "RegionBrushOpacity10",
        "RegionBrushOpacity25",
        "RegionBrushOpacity50",
        "RegionBrushOpacity75",
        "MouseOverRegionBrush",
        "MouseOverRegionBrushOpacity10",
        "MouseOverRegionBrushOpacity25",
        "MouseOverRegionBrushOpacity50",
        "MouseOverRegionBrushOpacity75",

        // 边框色：固定明度角色，跟随背景体系
        "BorderBrush",

        // 亮度依赖的文字色：随明暗模式翻转，需跟随 region 明度适配
        "PrimaryTextBrush",
        "ThirdlyTextBrush",
        "TraceLogBrush",
        "MessageLogBrush",
    ];

    /// <summary>
    /// 背景/遮罩系 key：莫奈取色时不覆盖这些资源，保持主题默认值。
    /// 对应 issue #18245 的诉求：遮罩层与标题栏遮罩不跟随莫奈取色。
    /// </summary>
    public static readonly HashSet<string> BackgroundMaskKeys =
    [
        "RegionBrush",
        "SecondaryRegionBrush",
        "RegionBrushOpacity10",
        "RegionBrushOpacity25",
        "RegionBrushOpacity50",
        "RegionBrushOpacity75",
        "MouseOverRegionBrush",
        "MouseOverRegionBrushOpacity10",
        "MouseOverRegionBrushOpacity25",
        "MouseOverRegionBrushOpacity50",
        "MouseOverRegionBrushOpacity75",
        "BorderBrush",
    ];

    // 原 Dark.xaml / Light.xaml 的 Alpha 值，保持不变
    private const byte Alpha10 = 0x19; // 10%
    private const byte Alpha25 = 0x40; // 25%
    private const byte Alpha50 = 0x7F; // 50%
    private const byte Alpha75 = 0xBF; // 75%

    // ── 色调（饱和度）基准 ──

    /// <summary>
    /// 无彩色判定阈值：低于该饱和度的中性灰壁纸保持原饱和度，避免被染出伪色相。
    /// </summary>
    private const double NeutralSatThreshold = 0.08;

    /// <summary>
    /// 主色饱和度占原始色饱和度的缩放比例，在中暗明度下维持清晰色彩感。
    /// </summary>
    private const double PrimarySatRatio = 0.72;

    /// <summary>
    /// 有彩色壁纸的主色饱和度下限。
    /// </summary>
    private const double PrimarySatMin = 0.42;

    /// <summary>
    /// 有彩色壁纸的主色饱和度上限。
    /// </summary>
    private const double PrimarySatMax = 0.56;

    /// <summary>
    /// 背景体系（Region / MouseOver / Border）饱和度上限。
    /// </summary>
    private const double BackgroundSaturation = 0.16;

    /// <summary>
    /// 主要文字色饱和度占原始色饱和度的比例。
    /// 文字色保持低饱和但不至于完全丢失主色调。
    /// </summary>
    private const double TextSatRatio = 0.20;

    /// <summary>
    /// 文字色饱和度上限，避免影响可读性。
    /// </summary>
    private const double TextSatMax = 0.18;

    /// <summary>
    /// 文字色饱和度下限，保证有彩色壁纸至少能感知到色调。
    /// </summary>
    private const double TextSatMin = 0.04;

    // ── 对比度与相对亮度基准 ──

    /// <summary>
    /// 文字与有效背景之间要求的最小亮度差。
    /// 原版深色主题：Text L=0.90 vs Region L=0.11，差 ≈ 0.80。
    /// </summary>
    private const double TextContrastDistance = 0.80;

    /// <summary>
    /// 主色按钮与 <c>TextIconBrush</c> 之间的最小 WCAG 对比度（AA 级正文标准）。
    /// </summary>
    private const double MinOnPrimaryContrast = 4.5;

    /// <summary>
    /// 浅色主题 <c>TextIconBrush</c>（#FFFFFF）的相对亮度。
    /// </summary>
    private const double LightTextIconLuminance = 1.0;

    /// <summary>
    /// 深色主题在亮背景高不透明度下，主色的目标相对亮度下限。
    /// 既拉开与较亮背景的明暗层次，又避免黄绿等色相过暗发褐。
    /// </summary>
    private const double DarkPrimaryHighBgTargetLuminance = 0.082;

    /// <summary>
    /// 浅色主题在暗背景高不透明度下，主色的目标相对亮度下限，避免按钮过黑。
    /// </summary>
    private const double LightPrimaryDarkBgTargetLuminance = 0.115;

    // ── 亮度锚点 ──

    /// <summary>
    /// 浅色模式背景基础亮度。
    /// </summary>
    private const double LightBgL = 0.95;

    /// <summary>
    /// 深色模式背景基础亮度。
    /// </summary>
    private const double DarkBgL = 0.10;

    // 背景体系角色亮度（深色模式）
    private const double DarkSecondaryRegionL = 0.15;
    private const double DarkMouseOverL = 0.20;
    private const double DarkBorderL = 0.25;

    // 背景体系角色亮度（浅色模式）
    private const double LightSecondaryRegionL = 0.90;
    private const double LightMouseOverL = 0.80;
    private const double LightBorderL = 0.80;

    // 主色系辅助角色亮度
    private const double DarkPrimaryVariantDelta = 0.09; // DarkPrimary 比 Primary 暗多少
    private const double DarkLightPrimaryL = 0.10; // 深色模式 LightPrimary 亮度
    private const double LightLightPrimaryL = 0.85; // 浅色模式 LightPrimary 亮度

    // 文字色亮度物理边界
    private const double TextMaxL = 0.95;
    private const double TextMinL = 0.05;
    private const double SecondaryTextMaxL = 0.85;
    private const double SecondaryTextMinL = 0.15;

    // 主色亮度搜索边界
    private const double PrimaryMaxL = 0.72;
    private const double PrimaryMinL = 0.18;
    private const double DarkPrimaryMinL = 0.12;

    /// <summary>
    /// 背景图对文字层的有效穿透率。
    /// <para>
    /// UI 层次：RegionBrush(固态) → Image(α) → RegionBrushOpacity25 → RegionBrushOpacity25 → 文字。
    /// 每层 RegionBrushOpacity25 的 Alpha = 0x40/255 ≈ 0.251，透光率 = 0.749。
    /// 两层叠加后背景图穿透率 = 0.749² ≈ 0.561。
    /// </para>
    /// <para>
    /// 有效背景亮度 = regionL×(1 - 穿透率×α) + baseL×(穿透率×α)。
    /// α=0 时为纯 Region 色，α=1 时为 Region×0.439 + BaseColor×0.561。
    /// </para>
    /// </summary>
    private const double BgImageVisibility = 0.561;

    /// <summary>
    /// 深色主题 <c>TextIconBrush</c>（Dark.xaml 中为 #E6E6E6）的相对亮度。
    /// </summary>
    private static readonly double _darkTextIconLuminance = ComputeRelativeLuminance(Color.FromRgb(0xE6, 0xE6, 0xE6));

    /// <summary>
    /// 计算有效背景亮度。
    /// 背景图透过两层 25% 蒙版影响文字层，穿透率 = <see cref="BgImageVisibility"/>。
    /// <para>
    /// 有效背景 = Region×(1 - 穿透率×α) + BaseColor×(穿透率×α)。
    /// </para>
    /// </summary>
    /// <param name="baseL">提取色的 HSL 亮度。</param>
    /// <param name="isDark">当前是否为深色模式。</param>
    /// <param name="backgroundOpacity">背景图不透明度 (0~100)。</param>
    /// <returns>文字层实际感受到的背景亮度。</returns>
    private static double ComputeEffectiveBgL(double baseL, bool isDark, int backgroundOpacity)
    {
        var bgAlpha = Math.Clamp(backgroundOpacity / 100.0, 0.0, 1.0);
        var regionBaseL = isDark ? DarkBgL : LightBgL;
        var bgInfluence = BgImageVisibility * bgAlpha;
        return (regionBaseL * (1 - bgInfluence)) + (baseL * bgInfluence);
    }

    /// <summary>
    /// 根据基础主色生成调色板。
    /// </summary>
    /// <param name="baseColor">提取或用户选定的主色。</param>
    /// <param name="isDark">当前是否为深色模式。</param>
    /// <param name="backgroundOpacity">背景图不透明度 (0~100)，影响背景有效亮度。</param>
    /// <returns>资源 key → 颜色的映射。</returns>
    public static Dictionary<string, Color> Generate(Color baseColor, bool isDark, int backgroundOpacity = 50)
    {
        var (hue, sat, baseL) = RgbToHsl(baseColor);

        // 主色饱和度：保留无彩色灰阶，有彩色壁纸保持足够饱和度避免中暗明度发灰
        var primarySat = sat < NeutralSatThreshold
            ? sat
            : Math.Clamp(sat * PrimarySatRatio, PrimarySatMin, PrimarySatMax);

        // 背景与文字饱和度同样保留无彩色灰阶，避免黑白壁纸染出红色偏色
        var bgSat = Math.Min(sat, BackgroundSaturation);
        var textSat = sat < TextSatMin
            ? sat
            : Math.Clamp(sat * TextSatRatio, TextSatMin, TextSatMax);
        var traceLogSat = sat < TextSatMin * 1.5
            ? sat
            : Math.Clamp(sat * TextSatRatio * 1.25, TextSatMin * 1.5, TextSatMax * 1.5);

        // 计算有效背景亮度（背景图透过两层 25% 蒙版影响文字层）
        var bgAlpha = Math.Clamp(backgroundOpacity / 100.0, 0.0, 1.0);
        var bgInfluence = BgImageVisibility * bgAlpha;
        var effectiveBgL = ComputeEffectiveBgL(baseL, isDark, backgroundOpacity);

        // ── 从背景亮度推导文字角色亮度 ──
        var textL = isDark
            ? Math.Min(effectiveBgL + TextContrastDistance, TextMaxL)
            : Math.Max(effectiveBgL - TextContrastDistance, TextMinL);
        var secondaryTextL = isDark
            ? Math.Min(effectiveBgL + (TextContrastDistance * 0.7), SecondaryTextMaxL)
            : Math.Max(effectiveBgL - (TextContrastDistance * 0.7), SecondaryTextMinL);

        // 背景体系亮度
        var regionL = isDark ? DarkBgL : LightBgL;
        var secondaryRegionL = isDark ? DarkSecondaryRegionL : LightSecondaryRegionL;
        var mouseOverL = isDark ? DarkMouseOverL : LightMouseOverL;
        var borderL = isDark ? DarkBorderL : LightBorderL;

        // ── 生成背景体系颜色 ──
        var region = HslToRgb(hue, bgSat, regionL);
        var secondaryRegion = HslToRgb(hue, bgSat, secondaryRegionL);
        var mouseOver = HslToRgb(hue, bgSat, mouseOverL);
        var border = HslToRgb(hue, bgSat, borderL);

        // ── 按 WCAG 相对亮度生成主色系 ──
        // 按钮与复选框在 PrimaryBrush 上固定绘制浅色 TextIconBrush，
        // 必须由相对亮度上限约束而非线性叠加背景亮度，避免亮壁纸高不透明度下褪成灰白
        var effectiveBgColor = LerpColor(region, baseColor, bgInfluence);
        var effectiveBgLuminance = ComputeRelativeLuminance(effectiveBgColor);
        var textIconLuminance = isDark ? _darkTextIconLuminance : LightTextIconLuminance;
        var maxPrimaryLuminance = ((textIconLuminance + 0.05) / MinOnPrimaryContrast) - 0.05;

        double targetPrimaryLuminance;
        if (isDark)
        {
            // 背景变亮时平滑压低主色相对亮度，兼顾按钮轮廓区分与白字可读性
            var brightBgFactor = Math.Clamp((effectiveBgLuminance - 0.04) / 0.18, 0.0, 1.0);
            targetPrimaryLuminance = (maxPrimaryLuminance * (1.0 - brightBgFactor))
                + (DarkPrimaryHighBgTargetLuminance * brightBgFactor);
        }
        else
        {
            // 浅色模式下背景被暗壁纸压暗时仅温和下调，不落入纯黑区间
            var darkBgFactor = Math.Clamp((0.35 - effectiveBgLuminance) / 0.25, 0.0, 1.0);
            targetPrimaryLuminance = (maxPrimaryLuminance * (1.0 - darkBgFactor))
                + (LightPrimaryDarkBgTargetLuminance * darkBgFactor);
        }

        var (primary, primaryL) = FindColorForMaxLuminance(hue, primarySat, targetPrimaryLuminance);
        var darkPrimary = HslToRgb(hue, primarySat, Math.Max(primaryL - DarkPrimaryVariantDelta, DarkPrimaryMinL));
        var lightPrimary = HslToRgb(hue, primarySat, isDark ? DarkLightPrimaryL : LightLightPrimaryL);

        var primaryText = HslToRgb(hue, textSat, textL);
        var traceLog = HslToRgb(hue, traceLogSat, secondaryTextL);

        var palette = new Dictionary<string, Color>
        {
            ["PrimaryBrush"] = primary,
            ["DarkPrimaryBrush"] = darkPrimary,
            ["LightPrimaryBrush"] = lightPrimary,
            ["TitleBrush"] = primary,
            ["RegionBrush"] = region,
            ["MouseOverRegionBrush"] = mouseOver,
            ["BorderBrush"] = border,
            ["PrimaryTextBrush"] = primaryText,
            ["SecondaryRegionBrush"] = secondaryRegion,
            ["ThirdlyTextBrush"] = Color.FromArgb(0x7F, primaryText.R, primaryText.G, primaryText.B),
            ["TraceLogBrush"] = traceLog,
            ["MessageLogBrush"] = primaryText,
        };

        // Opacity 系列
        palette["RegionBrushOpacity10"] = Color.FromArgb(Alpha10, region.R, region.G, region.B);
        palette["RegionBrushOpacity25"] = Color.FromArgb(Alpha25, region.R, region.G, region.B);
        palette["RegionBrushOpacity50"] = Color.FromArgb(Alpha50, region.R, region.G, region.B);
        palette["RegionBrushOpacity75"] = Color.FromArgb(Alpha75, region.R, region.G, region.B);

        palette["MouseOverRegionBrushOpacity10"] = Color.FromArgb(Alpha10, mouseOver.R, mouseOver.G, mouseOver.B);
        palette["MouseOverRegionBrushOpacity25"] = Color.FromArgb(Alpha25, mouseOver.R, mouseOver.G, mouseOver.B);
        palette["MouseOverRegionBrushOpacity50"] = Color.FromArgb(Alpha50, mouseOver.R, mouseOver.G, mouseOver.B);
        palette["MouseOverRegionBrushOpacity75"] = Color.FromArgb(Alpha75, mouseOver.R, mouseOver.G, mouseOver.B);

        return palette;
    }

    /// <summary>
    /// 在指定色相与饱和度下，二分查找相对亮度不超过 <paramref name="maxLuminance"/> 的最亮颜色。
    /// </summary>
    private static (Color Color, double Lightness) FindColorForMaxLuminance(double hue, double saturation, double maxLuminance)
    {
        var lo = PrimaryMinL;
        var hi = PrimaryMaxL;

        // 16 轮二分步长 < 1e-5，远高于 8-bit 通道分辨率
        for (var i = 0; i < 16; i++)
        {
            var mid = (lo + hi) * 0.5;
            if (ComputeRelativeLuminance(HslToRgb(hue, saturation, mid)) <= maxLuminance)
            {
                lo = mid;
            }
            else
            {
                hi = mid;
            }
        }

        return (HslToRgb(hue, saturation, lo), lo);
    }

    /// <summary>
    /// 按 WCAG 2.1 定义计算 sRGB 颜色的相对亮度（0~1）。
    /// </summary>
    private static double ComputeRelativeLuminance(Color color)
    {
        return (0.2126 * LinearizeChannel(color.R))
            + (0.7152 * LinearizeChannel(color.G))
            + (0.0722 * LinearizeChannel(color.B));
    }

    private static double LinearizeChannel(byte channel)
    {
        var s = channel / 255.0;
        return s <= 0.04045 ? s / 12.92 : Math.Pow((s + 0.055) / 1.055, 2.4);
    }

    private static Color LerpColor(Color from, Color to, double t)
    {
        return Color.FromRgb(
            (byte)Math.Clamp((int)Math.Round(from.R + ((to.R - from.R) * t)), 0, 255),
            (byte)Math.Clamp((int)Math.Round(from.G + ((to.G - from.G) * t)), 0, 255),
            (byte)Math.Clamp((int)Math.Round(from.B + ((to.B - from.B) * t)), 0, 255));
    }

    /// <summary>
    /// RGB → HSL 转换。
    /// </summary>
    private static (double H, double S, double L) RgbToHsl(Color color)
    {
        var r = color.R / 255.0;
        var g = color.G / 255.0;
        var b = color.B / 255.0;

        var max = Math.Max(r, Math.Max(g, b));
        var min = Math.Min(r, Math.Min(g, b));
        var delta = max - min;

        var l = (max + min) / 2.0;

        if (delta == 0)
        {
            return (0, 0, l);
        }

        var s = delta / (1 - Math.Abs((2 * l) - 1));

        double h;
        if (max == r)
        {
            h = ((g - b) / delta) % 6;
        }
        else if (max == g)
        {
            h = ((b - r) / delta) + 2;
        }
        else
        {
            h = ((r - g) / delta) + 4;
        }

        h *= 60;
        if (h < 0)
        {
            h += 360;
        }

        return (h, s, l);
    }

    /// <summary>
    /// HSL → RGB 转换。
    /// </summary>
    private static Color HslToRgb(double h, double s, double l)
    {
        if (s == 0)
        {
            var gray = (byte)Math.Clamp((int)Math.Round(l * 255), 0, 255);
            return Color.FromRgb(gray, gray, gray);
        }

        var c = (1 - Math.Abs((2 * l) - 1)) * s;
        var hp = h / 60.0;
        var x = c * (1 - Math.Abs((hp % 2) - 1));

        double r1, g1, b1;
        switch ((int)hp)
        {
            case 0: r1 = c; g1 = x; b1 = 0; break;
            case 1: r1 = x; g1 = c; b1 = 0; break;
            case 2: r1 = 0; g1 = c; b1 = x; break;
            case 3: r1 = 0; g1 = x; b1 = c; break;
            case 4: r1 = x; g1 = 0; b1 = c; break;
            default: r1 = c; g1 = 0; b1 = x; break;
        }

        var m = l - (c / 2.0);
        return Color.FromRgb(
            (byte)Math.Clamp((int)Math.Round((r1 + m) * 255), 0, 255),
            (byte)Math.Clamp((int)Math.Round((g1 + m) * 255), 0, 255),
            (byte)Math.Clamp((int)Math.Round((b1 + m) * 255), 0, 255));
    }
}
