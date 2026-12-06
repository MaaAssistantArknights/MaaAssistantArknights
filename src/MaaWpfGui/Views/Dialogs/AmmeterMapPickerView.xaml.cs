// <copyright file="AmmeterMapPickerView.xaml.cs" company="MaaAssistantArknights">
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
using System.Windows;
using System.Windows.Input;
using System.Windows.Media.Imaging;

namespace MaaWpfGui.Views.Dialogs;

public partial class AmmeterMapPickerView : HandyControl.Controls.Window
{
    private readonly BitmapSource _map;

    public AmmeterMapPickerView(BitmapSource map, Window owner)
    {
        InitializeComponent();
        _map = map;
        MapImage.Source = map;
        Owner = owner;
        if (owner.WindowState == WindowState.Maximized)
        {
            // 主窗口最大化时同步显示状态，选择窗口还原后使用主窗口的还原尺寸。
            Width = owner.RestoreBounds.Width;
            Height = owner.RestoreBounds.Height;
            WindowState = WindowState.Maximized;
        }
        else
        {
            Width = owner.ActualWidth;
            Height = owner.ActualHeight;
        }
    }

    public (int X, int Y)? SelectedPoint { get; private set; }

    private void OnMapClick(object sender, MouseButtonEventArgs e)
    {
        var point = e.GetPosition(MapImage);

        // Uniform 按比例显示图片，先求实际绘制区域，再扣除居中留白。
        double scale = Math.Min(MapImage.ActualWidth / _map.Width, MapImage.ActualHeight / _map.Height);
        double width = scale * _map.Width;
        double height = scale * _map.Height;
        double x = (point.X - ((MapImage.ActualWidth - width) / 2)) / width;
        double y = (point.Y - ((MapImage.ActualHeight - height) / 2)) / height;
        if (x is >= 0 and < 1 && y is >= 0 and < 1)
        {
            // 将有效点击映射到任务参数使用的 1920×1080 坐标。
            SelectedPoint = ((int)(x * 1920), (int)(y * 1080));
            DialogResult = true;
        }
    }

    private void OnPreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            e.Handled = true;
            DialogResult = false;
        }
    }
}
