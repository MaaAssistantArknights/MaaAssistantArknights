// <copyright file="GazeBackgroundControl.xaml.cs" company="MaaAssistantArknights">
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
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;
using MaaWpfGui.Models.TutorialChallenge;
using Windows.Win32;

namespace MaaWpfGui.Styles.Controls;

/// <summary>
/// 动态凝视背景控件，根据鼠标屏幕位置驱动双眼瞳孔平滑转向。
/// </summary>
public partial class GazeBackgroundControl : UserControl
{
    private const double GazeMaxOffset = 76.0;
    private const double PallasMaxOffset = 70.0;
    private const double PigMaxOffset = 46.0;
    private const double SensitivityRadius = 260.0;
    private const double FollowStiffness = 14.0;
    private const double SettleThreshold = 0.15;

    private static readonly Point GazeLeftEyeCenter = new(280, 330);
    private static readonly Point GazeRightEyeCenter = new(920, 330);
    private static readonly Point PallasLeftEyeCenter = new(295, 386);
    private static readonly Point PallasRightEyeCenter = new(905, 386);
    private static readonly Point PigLeftEyeCenter = new(348, 342);
    private static readonly Point PigRightEyeCenter = new(852, 342);

    private DispatcherTimer? _cursorTimer;
    private Window? _hostWindow;
    private bool _isRenderingSubscribed;
    private long _lastRenderTick;
    private bool _hasLastCursor;
    private int _lastCursorX;
    private int _lastCursorY;

    private Vector _leftCurrent;
    private Vector _leftTarget;
    private Vector _rightCurrent;
    private Vector _rightTarget;

    /// <summary>
    /// 标识当前展示的动态背景样式。
    /// </summary>
    public static readonly DependencyProperty StyleIdProperty = DependencyProperty.Register(
        nameof(StyleId),
        typeof(string),
        typeof(GazeBackgroundControl),
        new PropertyMetadata(null, OnStyleIdChanged));

    /// <summary>
    /// 控制是否启用鼠标追踪。缩略图场景可关闭以保持静态。
    /// </summary>
    public static readonly DependencyProperty IsTrackingEnabledProperty = DependencyProperty.Register(
        nameof(IsTrackingEnabled),
        typeof(bool),
        typeof(GazeBackgroundControl),
        new PropertyMetadata(true, OnIsTrackingEnabledChanged));

    /// <summary>
    /// Initializes a new instance of the <see cref="GazeBackgroundControl"/> class.
    /// </summary>
    public GazeBackgroundControl()
    {
        InitializeComponent();

        Loaded += OnLoaded;
        Unloaded += OnUnloaded;
        IsVisibleChanged += OnIsVisibleChanged;
    }

    /// <summary>
    /// Gets or sets 动态背景样式标识。
    /// </summary>
    public string? StyleId
    {
        get => (string?)GetValue(StyleIdProperty);
        set => SetValue(StyleIdProperty, value);
    }

    /// <summary>
    /// Gets or sets a value indicating whether 是否实时追踪鼠标方向。
    /// </summary>
    public bool IsTrackingEnabled
    {
        get => (bool)GetValue(IsTrackingEnabledProperty);
        set => SetValue(IsTrackingEnabledProperty, value);
    }

    private static void OnStyleIdChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is GazeBackgroundControl control)
        {
            control.ApplyStyleVisibility();
            control.ResetPupils();
            control.UpdateTrackingState();
        }
    }

    private static void OnIsTrackingEnabledChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is GazeBackgroundControl control)
        {
            control.UpdateTrackingState();
            if (!control.IsTrackingEnabled)
            {
                control.ResetPupils();
            }
        }
    }

    private void OnLoaded(object sender, RoutedEventArgs e)
    {
        AttachHostWindow();
        ApplyStyleVisibility();
        UpdateTrackingState();
    }

    private void OnUnloaded(object sender, RoutedEventArgs e)
    {
        DetachHostWindow();
        StopTracking();
    }

    private void OnIsVisibleChanged(object sender, DependencyPropertyChangedEventArgs e)
    {
        UpdateTrackingState();
    }

    private void AttachHostWindow()
    {
        DetachHostWindow();
        _hostWindow = Window.GetWindow(this);
        if (_hostWindow is not null)
        {
            _hostWindow.StateChanged += OnHostWindowStateChanged;
            _hostWindow.IsVisibleChanged += OnHostWindowVisibleChanged;
        }
    }

    private void DetachHostWindow()
    {
        if (_hostWindow is not null)
        {
            _hostWindow.StateChanged -= OnHostWindowStateChanged;
            _hostWindow.IsVisibleChanged -= OnHostWindowVisibleChanged;
            _hostWindow = null;
        }
    }

    private void OnHostWindowStateChanged(object? sender, EventArgs e)
    {
        UpdateTrackingState();
    }

    private void OnHostWindowVisibleChanged(object sender, DependencyPropertyChangedEventArgs e)
    {
        UpdateTrackingState();
    }

    private void ApplyStyleVisibility()
    {
        var isPallas = string.Equals(StyleId, TutorialChallengeShopItems.InteractivePallasGazeId, StringComparison.Ordinal);
        var isGaze = string.Equals(StyleId, TutorialChallengeShopItems.InteractiveGazeId, StringComparison.Ordinal);
        var isPig = string.Equals(StyleId, TutorialChallengeShopItems.InteractivePigGazeId, StringComparison.Ordinal);

        GazeScene.Visibility = isGaze ? Visibility.Visible : Visibility.Collapsed;
        PallasGazeScene.Visibility = isPallas ? Visibility.Visible : Visibility.Collapsed;
        PigGazeScene.Visibility = isPig ? Visibility.Visible : Visibility.Collapsed;
    }

    private bool ShouldTrack()
    {
        if (!IsLoaded || !IsVisible || !IsTrackingEnabled)
        {
            return false;
        }

        if (GazeScene.Visibility != Visibility.Visible
            && PallasGazeScene.Visibility != Visibility.Visible
            && PigGazeScene.Visibility != Visibility.Visible)
        {
            return false;
        }

        if (_hostWindow is not null && (!_hostWindow.IsVisible || _hostWindow.WindowState == WindowState.Minimized))
        {
            return false;
        }

        return true;
    }

    private void UpdateTrackingState()
    {
        if (ShouldTrack())
        {
            if (_cursorTimer is null)
            {
                _cursorTimer = new DispatcherTimer(DispatcherPriority.Render)
                {
                    Interval = TimeSpan.FromMilliseconds(33),
                };
                _cursorTimer.Tick += OnCursorTimerTick;
            }

            if (!_cursorTimer.IsEnabled)
            {
                _hasLastCursor = false;
                _cursorTimer.Start();
                SampleCursorAndScheduleRender();
            }
        }
        else
        {
            StopTracking();
        }
    }

    private void StopTracking()
    {
        _cursorTimer?.Stop();
        UnsubscribeRendering();
    }

    private void OnCursorTimerTick(object? sender, EventArgs e)
    {
        if (!ShouldTrack())
        {
            StopTracking();
            return;
        }

        SampleCursorAndScheduleRender();
    }

    private void SampleCursorAndScheduleRender()
    {
        if (!PInvoke.GetCursorPos(out var screenPt))
        {
            return;
        }

        if (_hasLastCursor && screenPt.X == _lastCursorX && screenPt.Y == _lastCursorY)
        {
            return;
        }

        _lastCursorX = screenPt.X;
        _lastCursorY = screenPt.Y;
        _hasLastCursor = true;

        if (!TryConvertScreenToScene(screenPt.X, screenPt.Y, out var sceneCursor))
        {
            return;
        }

        var (leftCenter, rightCenter, maxOffset) = GetCurrentEyeMetrics();
        _leftTarget = ComputeTargetOffset(sceneCursor, leftCenter, maxOffset);
        _rightTarget = ComputeTargetOffset(sceneCursor, rightCenter, maxOffset);

        EnsureRenderingSubscribed();
    }

    private bool TryConvertScreenToScene(int screenX, int screenY, out Point scenePoint)
    {
        scenePoint = default;
        if (PresentationSource.FromVisual(this) is null || ActualWidth <= 0 || ActualHeight <= 0)
        {
            return false;
        }

        try
        {
            var localPoint = PointFromScreen(new Point(screenX, screenY));
            var transform = TransformToDescendant(SceneCanvas);
            if (transform is null)
            {
                return false;
            }

            scenePoint = transform.Transform(localPoint);
            return true;
        }
        catch (InvalidOperationException)
        {
            return false;
        }
    }

    private void EnsureRenderingSubscribed()
    {
        if (_isRenderingSubscribed)
        {
            return;
        }

        _isRenderingSubscribed = true;
        _lastRenderTick = Stopwatch.GetTimestamp();
        CompositionTarget.Rendering += OnCompositionRendering;
    }

    private void UnsubscribeRendering()
    {
        if (!_isRenderingSubscribed)
        {
            return;
        }

        _isRenderingSubscribed = false;
        CompositionTarget.Rendering -= OnCompositionRendering;
    }

    private void OnCompositionRendering(object? sender, EventArgs e)
    {
        var now = Stopwatch.GetTimestamp();
        var dt = (now - _lastRenderTick) / (double)Stopwatch.Frequency;
        _lastRenderTick = now;

        // 限制帧间隔上限，避免窗口恢复或卡顿瞬间产生突跳
        dt = Math.Clamp(dt, 0.001, 0.05);
        var alpha = 1.0 - Math.Exp(-FollowStiffness * dt);

        var leftDelta = _leftTarget - _leftCurrent;
        var rightDelta = _rightTarget - _rightCurrent;

        var leftSettled = leftDelta.Length <= SettleThreshold;
        var rightSettled = rightDelta.Length <= SettleThreshold;

        _leftCurrent = leftSettled ? _leftTarget : _leftCurrent + (leftDelta * alpha);
        _rightCurrent = rightSettled ? _rightTarget : _rightCurrent + (rightDelta * alpha);

        ApplyCurrentTransforms();

        if (leftSettled && rightSettled)
        {
            UnsubscribeRendering();
        }
    }

    private void ResetPupils()
    {
        _leftCurrent = default;
        _leftTarget = default;
        _rightCurrent = default;
        _rightTarget = default;
        _hasLastCursor = false;
        ApplyCurrentTransforms();
    }

    private void ApplyCurrentTransforms()
    {
        if (GazeScene.Visibility == Visibility.Visible)
        {
            ApplyPupilTransform(GazeLeftPupilScale, GazeLeftPupilRotate, GazeLeftPupilTranslate, _leftCurrent, GazeMaxOffset);
            ApplyPupilTransform(GazeRightPupilScale, GazeRightPupilRotate, GazeRightPupilTranslate, _rightCurrent, GazeMaxOffset);
        }

        if (PallasGazeScene.Visibility == Visibility.Visible)
        {
            ApplyPupilTransform(PallasLeftPupilScale, PallasLeftPupilRotate, PallasLeftPupilTranslate, _leftCurrent, PallasMaxOffset);
            ApplyPupilTransform(PallasRightPupilScale, PallasRightPupilRotate, PallasRightPupilTranslate, _rightCurrent, PallasMaxOffset);
        }

        if (PigGazeScene.Visibility == Visibility.Visible)
        {
            PigLeftPupilTranslate.X = _leftCurrent.X;
            PigLeftPupilTranslate.Y = _leftCurrent.Y;
            PigRightPupilTranslate.X = _rightCurrent.X;
            PigRightPupilTranslate.Y = _rightCurrent.Y;
        }
    }

    private static void ApplyPupilTransform(
        ScaleTransform scale,
        RotateTransform rotate,
        TranslateTransform translate,
        Vector offset,
        double maxOffset)
    {
        var dist = offset.Length;
        var ratio = maxOffset > 0 ? Math.Clamp(dist / maxOffset, 0.0, 1.0) : 0.0;
        var sq = ratio * ratio;

        // 沿偏移方向轻微压扁椭圆，模拟球面透视
        scale.ScaleX = 1.0 - (0.14 * sq);
        scale.ScaleY = 1.0 - (0.03 * sq);
        rotate.Angle = dist > 1e-3 ? Math.Atan2(offset.Y, offset.X) * (180.0 / Math.PI) : 0.0;
        translate.X = offset.X;
        translate.Y = offset.Y;
    }

    private static Vector ComputeTargetOffset(Point cursor, Point eyeCenter, double maxOffset)
    {
        var dx = cursor.X - eyeCenter.X;
        var dy = cursor.Y - eyeCenter.Y;
        var dist = Math.Sqrt((dx * dx) + (dy * dy));
        if (dist <= 1e-3)
        {
            return default;
        }

        var mag = maxOffset * (dist / (dist + SensitivityRadius));
        return new Vector(dx / dist * mag, dy / dist * mag);
    }

    private (Point LeftCenter, Point RightCenter, double MaxOffset) GetCurrentEyeMetrics()
    {
        return StyleId switch
        {
            TutorialChallengeShopItems.InteractivePallasGazeId => (PallasLeftEyeCenter, PallasRightEyeCenter, PallasMaxOffset),
            TutorialChallengeShopItems.InteractivePigGazeId => (PigLeftEyeCenter, PigRightEyeCenter, PigMaxOffset),
            _ => (GazeLeftEyeCenter, GazeRightEyeCenter, GazeMaxOffset),
        };
    }
}
