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
        get => _activeGpuOption ??= GpuOptions.FirstOrDefault(x => x.Value.Equals(GpuOption.GetCurrent()));
        set
        {
            if (!SetAndNotify(ref _activeGpuOption, value) || value is null)
            {
                return;
            }

            GpuOption.SetCurrent(value.Value);
            NotifyOfPropertyChange(nameof(IsGpuEnabled));
            SettingsViewModel.AskRestartToApplySettings();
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
        foreach (var item in GpuOptions)
        {
            item.RefreshDisplay();
        }
    }

    public bool AllowDeprecatedGpu
    {
        get => GpuOption.AllowDeprecatedGpu;
        set {
            GpuOption.AllowDeprecatedGpu = value;
            NotifyOfPropertyChange();
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether to keep using the selected GPU even if it is unusable.
    /// </summary>
    public bool DisableAutoFallback
    {
        get => GpuOption.DisableAutoFallback;
        set {
            if (value == GpuOption.DisableAutoFallback)
            {
                return;
            }

            if (value)
            {
                var result = MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Settings.Performance.Gpu.DisableAutoFallback.Tip"),
                    icon: MessageBoxImage.Warning,
                    buttons: MessageBoxButton.OKCancel,
                    ok: LocalizationHelper.GetString("Common.Confirm"),
                    cancel: LocalizationHelper.GetString("Common.Cancel"),
                    defaultResult: MessageBoxResult.Cancel);
                if (result != MessageBoxResult.OK)
                {
                    // 取消勾选：属性值未变化，需通知界面回滚到未勾选状态
                    NotifyOfPropertyChange();
                    return;
                }
            }

            GpuOption.DisableAutoFallback = value;
            NotifyOfPropertyChange();
            SettingsViewModel.AskRestartToApplySettings();
        }
    }

    /// <summary>
    /// 后台自动回退 GPU 后同步设置页的选中项。
    /// </summary>
    /// <param name="option">回退后的选择。</param>
    public void RefreshActiveGpuOption(GpuOption option)
    {
        Execute.OnUIThread(() => {
            var item = GpuOptions.FirstOrDefault(x => x.Value.Equals(option));
            if (item is null || ReferenceEquals(item, _activeGpuOption))
            {
                return;
            }

            _activeGpuOption = item;
            NotifyOfPropertyChange(nameof(ActiveGpuOption));
            NotifyOfPropertyChange(nameof(IsGpuEnabled));
        });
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
