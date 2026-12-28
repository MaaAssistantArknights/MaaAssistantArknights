// <copyright file="ScrollViewerBinding.cs" company="MaaAssistantArknights">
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
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Animation;
using JetBrains.Annotations;
using MaaWpfGui.Styles.Controls;
using ScrollViewer = System.Windows.Controls.ScrollViewer;

namespace MaaWpfGui.Styles.Properties;

/// <summary>
/// The scroll viewer properties.
/// </summary>
public static class ScrollViewerBinding
{
    #region VerticalOffset attached property

    /// <summary>
    /// VerticalOffset attached property.
    /// </summary>
    public static readonly DependencyProperty VerticalOffsetProperty =
        DependencyProperty.RegisterAttached("VerticalOffset", typeof(double),
        typeof(ScrollViewerBinding), new FrameworkPropertyMetadata(double.NaN,
            FrameworkPropertyMetadataOptions.BindsTwoWayByDefault,
            OnVerticalOffsetPropertyChanged));

    /// <summary>
    /// Just a flag that the binding has been applied.
    /// </summary>
    private static readonly DependencyProperty _verticalOffsetBindingProperty =
        DependencyProperty.RegisterAttached("_verticalOffsetBinding", typeof(bool?), typeof(ScrollViewerBinding));

    /// <summary>
    /// Gets vertical offset property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <returns>The property value.</returns>
    [UsedImplicitly]
    public static double GetVerticalOffset(DependencyObject depObj)
    {
        if (!(depObj is ScrollViewer))
        {
            return 0;
        }

        return (double)depObj.GetValue(VerticalOffsetProperty);
    }

    /// <summary>
    /// Sets vertical offset property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <param name="value">The new property value.</param>
    public static void SetVerticalOffset(DependencyObject depObj, double value)
    {
        if (!(depObj is ScrollViewer))
        {
            return;
        }

        depObj.SetValue(VerticalOffsetProperty, value);
    }

    private static void OnVerticalOffsetPropertyChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (!(d is ScrollViewer scrollViewer))
        {
            return;
        }

        // 绑定断开时属性回到默认值 NaN，表示没有滚动目标。
        if (e.NewValue is not double target || double.IsNaN(target))
        {
            return;
        }

        BindVerticalOffset(scrollViewer);
        scrollViewer.ScrollToVerticalOffset(target);
    }

    private static void BindVerticalOffset(ScrollViewer scrollViewer)
    {
        if (scrollViewer.GetValue(_verticalOffsetBindingProperty) != null)
        {
            return;
        }

        scrollViewer.SetValue(_verticalOffsetBindingProperty, true);
        scrollViewer.ScrollChanged += (s, se) => {
            if (se.VerticalChange == 0)
            {
                return;
            }

            // 程序化滚动期间（下拉打开、导航定位的变速滚动动画等）由 IsVerticalOffsetSyncSuspended 置位，
            // 暂停回写，避免滚动回调与程序推进的偏移交替拉扯滚动位置或污染左侧导航联动。
            if (GetIsVerticalOffsetSyncSuspended(scrollViewer))
            {
                return;
            }

            // ScrollChanged 是冒泡路由事件：Popup 弹层等子孙 ScrollViewer 的滚动也会冒泡到此。
            // 只认本 viewer 自身的滚动，弹层（如 TreeComboBox 下拉）的偏移不得回写成页面偏移，
            // 否则页面会被拉到弹层的滚动位置（如打开下拉时整页跳顶）
            if (!ReferenceEquals(se.OriginalSource, scrollViewer))
            {
                return;
            }

            // SetCurrentValue 只更新值并路由给绑定源，不会像 SetValue 的本地值那样
            // 替换掉属性上的绑定，否则一次回写就会切断后续由源驱动的滚动同步
            scrollViewer.SetCurrentValue(VerticalOffsetProperty, se.VerticalOffset);
        };
    }

    /// <summary>
    /// 暂停 <see cref="VerticalOffsetProperty"/> 由滚动到属性的回写。Popup（如 ComboBox 下拉）打开期间由
    /// MouseWheelHelper.IsolateParentScroll 置位：下拉会触发外层 ScrollViewer 的瞬时滚动（布局微调、
    /// 位置恢复等），若被回写成 ScrollOffset，会经设置页的滚动联动改写左侧导航 SelectedIndex
    /// （高亮跳顶）。置位后 ScrollChanged 不回写，下拉关闭后自动恢复。
    /// </summary>
    public static readonly DependencyProperty IsVerticalOffsetSyncSuspendedProperty =
        DependencyProperty.RegisterAttached(
            "IsVerticalOffsetSyncSuspended",
            typeof(bool),
            typeof(ScrollViewerBinding),
            new PropertyMetadata(false));

    /// <summary>
    /// Gets a value indicating whether vertical offset sync is suspended.
    /// </summary>
    /// <param name="element">The element.</param>
    /// <returns>True if suspended.</returns>
    [UsedImplicitly]
    public static bool GetIsVerticalOffsetSyncSuspended(DependencyObject element) =>
        (bool)element.GetValue(IsVerticalOffsetSyncSuspendedProperty);

    /// <summary>
    /// Sets a value indicating whether vertical offset sync is suspended.
    /// </summary>
    /// <param name="element">The element.</param>
    /// <param name="value">The value.</param>
    public static void SetIsVerticalOffsetSyncSuspended(DependencyObject element, bool value)
    {
        // SetCurrentValue 保留属性上可能存在的绑定，SetValue 的本地值会在首次置位时替换掉绑定
        element.SetCurrentValue(IsVerticalOffsetSyncSuspendedProperty, value);
    }

    /// <summary>
    /// 变速滚动目标偏移。值变化时由动画引擎直接驱动 <see cref="VerticalOffsetProperty"/>
    /// 从当前位置缓动（五次缓出，先快后慢）到目标，时长随距离自适应并按全局过渡档位同比缩放
    /// （无动画档不播动画直接就位）；动画期间动画值优先于 <see cref="VerticalOffsetProperty"/> 的绑定与回写，
    /// 结束后释放并把最终值路由回绑定源。仅由源（View 侧绑定）写入，从不回写，故注册为单向。
    /// </summary>
    public static readonly DependencyProperty SmoothScrollToProperty =
        DependencyProperty.RegisterAttached(
            "SmoothScrollTo",
            typeof(double),
            typeof(ScrollViewerBinding),
            new FrameworkPropertyMetadata(double.NaN, OnSmoothScrollToChanged));

    /// <summary>
    /// Gets the target offset of the smooth scroll animation.
    /// </summary>
    /// <param name="element">The element.</param>
    /// <returns>The target offset.</returns>
    [UsedImplicitly]
    public static double GetSmoothScrollTo(DependencyObject element) => (double)element.GetValue(SmoothScrollToProperty);

    /// <summary>
    /// Sets the target offset of the smooth scroll animation.
    /// </summary>
    /// <param name="element">The element.</param>
    /// <param name="value">The target offset.</param>
    [UsedImplicitly]
    public static void SetSmoothScrollTo(DependencyObject element, double value) => element.SetValue(SmoothScrollToProperty, value);

    private static void OnSmoothScrollToChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not ScrollViewer scrollViewer || e.NewValue is not double target)
        {
            return;
        }

        if (double.IsNaN(target))
        {
            // 目标置 NaN 时停止未完成的平滑动画并解除回写挂起，避免旧动画覆盖后续偏移复位
            scrollViewer.BeginAnimation(VerticalOffsetProperty, null);
            SetIsVerticalOffsetSyncSuspended(scrollViewer, false);
            return;
        }

        // 亚像素内的偏移差不可感知，不播空动画
        if (Math.Abs(target - scrollViewer.VerticalOffset) < 0.5)
        {
            return;
        }

        // 无动画档与页签过渡一致：释放可能仍在播的动画并清掉其挂起标志（旧时钟被替换后
        // Completed 不再触发，不清会永久拦住回写），随后直接就位；
        // 瞬移触发的滚动回写落在调用方（导航联动）的通知窗口内，由 ViewModel 吸收
        if (TransitioningContentControl.TransitionDuration <= TimeSpan.Zero)
        {
            scrollViewer.BeginAnimation(VerticalOffsetProperty, null);
            SetIsVerticalOffsetSyncSuspended(scrollViewer, false);
            scrollViewer.SetCurrentValue(VerticalOffsetProperty, target);
            return;
        }

        // 时长随距离自适应；120ms 为下界（上式已保证不小于 0，故 120+ 恒 ≥120），仅需钳上界；
        // 再按全局过渡档位同比缩放（原速 1.0，快速档与页签过渡一致地减半）
        var speedScale = TransitioningContentControl.TransitionDuration.TotalMilliseconds
            / TransitioningContentControl.NormalDurationMilliseconds;
        var duration = Math.Min((120 + (Math.Abs(target - scrollViewer.VerticalOffset) * 0.15)) * speedScale, 280 * speedScale);
        var animation = new DoubleAnimation(scrollViewer.VerticalOffset, target, TimeSpan.FromMilliseconds(duration)) {
            EasingFunction = new QuinticEase { EasingMode = EasingMode.EaseOut },
        };

        // 动画期间挂起偏移的回写：避免每帧 ScrollChanged 把中间偏移写成 ScrollOffset，
        // 经设置页滚动联动改写左侧导航 SelectedIndex（高亮扫过沿途分节 / 由落地偏移反推选中项）
        animation.Completed += (_, _) => {
            // 释放动画对属性的控制，经 SetCurrentValue 把最终值路由回绑定源
            scrollViewer.BeginAnimation(VerticalOffsetProperty, null);
            SetIsVerticalOffsetSyncSuspended(scrollViewer, false);
            scrollViewer.SetCurrentValue(VerticalOffsetProperty, target);
        };

        SetIsVerticalOffsetSyncSuspended(scrollViewer, true);
        scrollViewer.BeginAnimation(VerticalOffsetProperty, animation);
    }

    #endregion VerticalOffset attached property

    #region ViewportHeight attached property

    /// <summary>
    /// The viewport height property.
    /// </summary>
    public static readonly DependencyProperty ViewportHeightProperty =
        DependencyProperty.RegisterAttached("ViewportHeight", typeof(double),
        typeof(ScrollViewerBinding), new FrameworkPropertyMetadata(double.NaN,
            FrameworkPropertyMetadataOptions.BindsTwoWayByDefault,
            OnViewportHeightPropertyChanged));

    private static readonly DependencyProperty _viewportHeightBindingProperty =
        DependencyProperty.RegisterAttached("_viewportHeightBinding", typeof(bool?), typeof(ScrollViewerBinding));

    /// <summary>
    /// Gets viewport height property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <returns>The property value.</returns>
    [UsedImplicitly]
    public static double GetViewportHeight(DependencyObject depObj)
    {
        if (!(depObj is ScrollViewer scrollViewer))
        {
            return double.NaN;
        }

        return scrollViewer.ViewportHeight;
    }

    /// <summary>
    /// Sets viewport height property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <param name="value">The new property value.</param>
    public static void SetViewportHeight(DependencyObject depObj, double value)
    {
        if (!(depObj is ScrollViewer))
        {
            return;
        }

        depObj.SetValue(ViewportHeightProperty, value);
    }

    private static void OnViewportHeightPropertyChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (!(d is ScrollViewer scrollViewer))
        {
            return;
        }

        BindViewportHeight(scrollViewer);
    }

    private static void BindViewportHeight(ScrollViewer scrollViewer)
    {
        if (scrollViewer.GetValue(_viewportHeightBindingProperty) != null)
        {
            return;
        }

        scrollViewer.SetValue(_viewportHeightBindingProperty, true);

        scrollViewer.Loaded += (s, se) => {
            SetViewportHeight(scrollViewer, scrollViewer.ViewportHeight);
        };

        scrollViewer.ScrollChanged += (s, se) => {
            // 只认本 viewer 自身的滚动（ScrollChanged 会冒泡，忽略弹层等子孙 viewer 的事件）
            if (!ReferenceEquals(se.OriginalSource, scrollViewer))
            {
                return;
            }

            SetViewportHeight(scrollViewer, se.ViewportHeight);
        };
    }

    #endregion ViewportHeight attached property

    #region ExtentHeight attached property

    /// <summary>
    /// The extent height property.
    /// </summary>
    public static readonly DependencyProperty ExtentHeightProperty =
        DependencyProperty.RegisterAttached("ExtentHeight", typeof(double),
        typeof(ScrollViewerBinding), new FrameworkPropertyMetadata(double.NaN,
            FrameworkPropertyMetadataOptions.BindsTwoWayByDefault,
            OnExtentHeightPropertyChanged));

    private static readonly DependencyProperty _extentHeightBindingProperty =
        DependencyProperty.RegisterAttached("_extentHeightBinding", typeof(bool?), typeof(ScrollViewerBinding));

    /// <summary>
    /// Gets extent height property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <returns>The property value.</returns>
    [UsedImplicitly]
    public static double GetExtentHeight(DependencyObject depObj)
    {
        if (!(depObj is ScrollViewer scrollViewer))
        {
            return double.NaN;
        }

        return scrollViewer.ExtentHeight;
    }

    /// <summary>
    /// Sets extent height property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <param name="value">The new property value.</param>
    public static void SetExtentHeight(DependencyObject depObj, double value)
    {
        if (!(depObj is ScrollViewer))
        {
            return;
        }

        depObj.SetValue(ExtentHeightProperty, value);
    }

    private static void OnExtentHeightPropertyChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (!(d is ScrollViewer scrollViewer))
        {
            return;
        }

        BindExtentHeight(scrollViewer);
    }

    private static void BindExtentHeight(ScrollViewer scrollViewer)
    {
        if (scrollViewer.GetValue(_extentHeightBindingProperty) != null)
        {
            return;
        }

        scrollViewer.SetValue(_extentHeightBindingProperty, true);

        scrollViewer.Loaded += (s, se) => {
            SetExtentHeight(scrollViewer, scrollViewer.ExtentHeight);
        };

        scrollViewer.ScrollChanged += (s, se) => {
            if (!ReferenceEquals(se.OriginalSource, scrollViewer))
            {
                return;
            }

            SetExtentHeight(scrollViewer, se.ExtentHeight);
        };
    }

    #endregion ExtentHeight attached property

    #region DividerVerticalOffsetList attached property

    /// <summary>
    /// DividerIndex attached property.
    /// </summary>
    public static readonly DependencyProperty DividerVerticalOffsetListProperty =
        DependencyProperty.RegisterAttached("DividerVerticalOffsetList",
            typeof(List<double>),
            typeof(ScrollViewerBinding),
            new FrameworkPropertyMetadata(new List<double>(),
                FrameworkPropertyMetadataOptions.AffectsRender |
                FrameworkPropertyMetadataOptions.BindsTwoWayByDefault,
                OnDividerVerticalOffsetListPropertyChanged));

    /// <summary>
    /// Just a flag that the binding has been applied.
    /// </summary>
    private static readonly DependencyProperty _dividerVerticalOffsetListBindingProperty =
        DependencyProperty.RegisterAttached("_dividerVerticalOffsetListBinding", typeof(bool?), typeof(ScrollViewerBinding));

    /// <summary>
    /// Gets divider vertical offset property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <returns>The property value.</returns>
    [UsedImplicitly]
    public static List<double> GetDividerVerticalOffsetList(DependencyObject depObj)
    {
        return (List<double>)depObj.GetValue(DividerVerticalOffsetListProperty);
    }

    /// <summary>
    /// Sets divider vertical offset property.
    /// </summary>
    /// <param name="depObj">The <see cref="DependencyObject"/> instance.</param>
    /// <param name="value">The new property value.</param>
    public static void SetDividerVerticalOffsetList(DependencyObject depObj, List<double> value)
    {
        if (depObj is not ScrollViewer)
        {
            return;
        }

        depObj.SetValue(DividerVerticalOffsetListProperty, value);
    }

    private static void OnDividerVerticalOffsetListPropertyChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not ScrollViewer scrollViewer)
        {
            return;
        }

        BindDividerVerticalOffsetList(scrollViewer);
    }

    private static void BindDividerVerticalOffsetList(ScrollViewer scrollViewer)
    {
        if (scrollViewer.GetValue(_dividerVerticalOffsetListBindingProperty) != null)
        {
            return;
        }

        scrollViewer.SetValue(_dividerVerticalOffsetListBindingProperty, true);

        if (scrollViewer.Content is FrameworkElement content)
        {
            content.SizeChanged += (s, e) => {
                RefreshDividerOffsets(scrollViewer);
            };
        }
    }

    public static void RefreshDividerOffsets(ScrollViewer scrollViewer)
    {
        if (scrollViewer.Content is not Grid rootGrid)
        {
            return;
        }

        var point = new Point(10, scrollViewer.VerticalOffset);

        // 隐藏分区保留索引占位，避免搜索或收起高级分区后导航索引错位。
        var dividerOffsetList = (
            from child in rootGrid.Children.OfType<Grid>()
            orderby Grid.GetRow(child)
            let sectionHeader = FindFirstSectionHeader(child)
            where sectionHeader != null
            select child.Visibility == Visibility.Visible
                ? sectionHeader.TransformToVisual(scrollViewer).Transform(point).Y
                : double.NaN).ToList();

        SetDividerVerticalOffsetList(scrollViewer, dividerOffsetList);
    }

    private static FrameworkElement FindFirstSectionHeader(DependencyObject root)
    {
        int count = VisualTreeHelper.GetChildrenCount(root);
        for (int i = 0; i < count; i++)
        {
            var child = VisualTreeHelper.GetChild(root, i);
            if (child is HandyControl.Controls.Divider divider)
            {
                return divider;
            }

            if (child is Expander expander)
            {
                return expander;
            }

            var found = FindFirstSectionHeader(child);
            if (found != null)
            {
                return found;
            }
        }

        return null;
    }

    #endregion DividerVerticalOffsetList attached property
}
