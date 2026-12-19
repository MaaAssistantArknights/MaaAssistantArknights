// <copyright file="PerformanceUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.UI;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Settings;

/// <summary>
/// 性能设置
/// </summary>
public class PerformanceUserControlModel : PropertyChangedBase
{
    static PerformanceUserControlModel()
    {
        Instance = new();
        LocalizationHelper.LanguageChanged += Instance.RefreshLocalization;
    }

    public static PerformanceUserControlModel Instance { get; }

    private List<GpuOptionItem>? _gpuOptions;

    public List<GpuOptionItem> GpuOptions => _gpuOptions ??= [.. GpuOption.GetGpuOptions().Select(o => new GpuOptionItem(o))];

    private GpuOptionItem? _activeGpuOption;

    public GpuOptionItem? ActiveGpuOption
    {
        get
        {
            if (_activeGpuOption is not null)
            {
                return _activeGpuOption;
            }

            var options = GpuOptions;
            var currentGpu = GpuOption.GetCurrent(options.Select(x => x.Value));
            return _activeGpuOption = options.FirstOrDefault(x => x.Value.Equals(currentGpu));
        }

        set
        {
            // 下拉未展开、容器未生成时，ComboBox 键盘导航会跳过 ComboBoxItem.IsEnabled 直接写入禁用项
            if (value is { IsEnabled: false })
            {
                return;
            }

            if (!SetAndNotify(ref _activeGpuOption, value) || value is null)
            {
                return;
            }

            GpuOption.SetCurrent(value.Value);
            NotifyOfPropertyChange(nameof(IsGpuEnabled));
            SettingsViewModel.AskRestartToApplySettings();
        }
    }

    /// <summary>
    /// 在 <see cref="ActiveGpuOption"/> 拒绝禁用项赋值后，将 ComboBox 索引同步回当前选中项，
    /// 避免 <see cref="Selector.SelectedIndex"/> 与选中框文本停留在被拒的禁用项。
    /// </summary>
    /// <param name="sender">触发事件的 ComboBox。</param>
    /// <param name="e">选择变更事件参数。</param>
    public static void RevertDisabledGpuSelection(object sender, SelectionChangedEventArgs e)
    {
        if (sender is not ComboBox comboBox)
        {
            return;
        }

        if (e.AddedItems.Count > 0
            && e.AddedItems[0] is GpuOptionItem { IsEnabled: false } added
            && !ReferenceEquals(added, comboBox.SelectedItem))
        {
            var currentIndex = comboBox.Items.IndexOf(comboBox.SelectedItem);
            if (currentIndex >= 0)
            {
                comboBox.SetCurrentValue(Selector.SelectedIndexProperty, currentIndex);
            }
        }
    }

    public bool IsGpuEnabled => ActiveGpuOption?.Value is not GpuOption.DisableOption;

    public LocalizedObservableList<InferenceBackend> BackendOptions { get; } = new(
        (InferenceBackend.Auto, "InferenceBackendAuto"),
        (InferenceBackend.DirectML, "InferenceBackendDirectML"),
        (InferenceBackend.WebGPU, "InferenceBackendWebGpu"));

    public InferenceBackend ActiveBackend
    {
        get => ConfigFactory.Root.Gui.Performance.Backend;
        set
        {
            if (ConfigFactory.Root.Gui.Performance.Backend == value)
            {
                return;
            }

            ConfigFactory.Root.Gui.Performance.Backend = value;
            NotifyOfPropertyChange();
            SettingsViewModel.AskRestartToApplySettings();
        }
    }

    /// <summary>
    /// 刷新本地化选项显示文本（语言切换时调用）。
    /// </summary>
    private void RefreshLocalization()
    {
        RefreshGpuOptions();
        BackendOptions.RefreshLocalization();
    }

    /// <summary>
    /// 刷新 GPU 选项的显示文本。
    /// 只更新每个 item 的 Display 字符串，选中项引用保持稳定，避免 ComboBox 选中框刷新问题。
    /// </summary>
    private void RefreshGpuOptions()
    {
        if (_gpuOptions is null)
        {
            return;
        }

        foreach (var item in _gpuOptions)
        {
            item.RefreshDisplay();
        }
    }

    public bool AllowDeprecatedGpu
    {
        get => GpuOption.AllowDeprecatedGpu;
        set
        {
            if (GpuOption.AllowDeprecatedGpu == value)
            {
                return;
            }

            GpuOption.AllowDeprecatedGpu = value;
            NotifyOfPropertyChange();
            if (_gpuOptions is not null)
            {
                foreach (var item in _gpuOptions)
                {
                    item.RefreshEnabled();
                }
            }
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether to ignore bad modules and use software rendering.
    /// </summary>
    public bool IgnoreBadModulesAndUseSoftwareRendering
    {
        get => ConfigFactory.Root.Gui.Performance.IgnoreBadModulesAndUseSoftwareRendering;
        set {
            ConfigFactory.Root.Gui.Performance.IgnoreBadModulesAndUseSoftwareRendering = value;
            NotifyOfPropertyChange();
            if (value)
            {
                MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Error.BadModules.ResetWarning"),
                    LocalizationHelper.GetString("Common.Tip"),
                    MessageBoxButton.OK,
                    MessageBoxImage.Information);
            }
            else
            {
                var mainWindow = Application.Current.MainWindow;
                if (mainWindow != null)
                {
                    mainWindow.Show();
                    mainWindow.WindowState = WindowState.Normal;
                    mainWindow.Activate();
                }

                var result = MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Error.BadModules.ResetSuccess"),
                    LocalizationHelper.GetString("Common.Tip"),
                    MessageBoxButton.OKCancel,
                    MessageBoxImage.Information,
                    ok: LocalizationHelper.GetString("Common.Confirm"),
                    cancel: LocalizationHelper.GetString("Common.ManualRestart"));
                if (result == MessageBoxResult.OK)
                {
                    Bootstrapper.ShutdownAndRestartWithoutArgs();
                }
            }
        }
    }
}
