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
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Services;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.Views.Dialogs;
using Serilog;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Settings;

/// <summary>
/// 性能设置
/// </summary>
public class PerformanceUserControlModel : PropertyChangedBase
{
    private static readonly ILogger _logger = Log.ForContext<PerformanceUserControlModel>();

    private List<GpuOptionItem>? _gpuOptions;
    private GpuOptionItem? _activeGpuOption;
    private CancellationTokenSource? _ocrCompatCts;
    private bool _isTestingOcrCompat;
    private OcrCompatTestService.TestReport? _lastOcrCompatReport;
    private int _ocrCompatCompleted;
    private int _ocrCompatTotal;

    static PerformanceUserControlModel()
    {
        Instance = new();
        LocalizationHelper.LanguageChanged += Instance.RefreshLocalization;
    }

    public static PerformanceUserControlModel Instance { get; }

    public List<GpuOptionItem> GpuOptions => _gpuOptions ??= [.. GpuOption.GetGpuOptions().Select(o => new GpuOptionItem(o))];

    public GpuOptionItem? ActiveGpuOption
    {
        get
        {
            if (_activeGpuOption is not null)
            {
                return _activeGpuOption;
            }

            var options = GpuOptions;
            var selection = GpuOption.ResolveCurrent(options.Select(x => x.Value));
            var displayGpu = selection.UnusableDefault ?? selection.Option;
            return _activeGpuOption = options.FirstOrDefault(x => x.Value.Equals(displayGpu));
        }

        set
        {
            // 防御前缀搜索或外部路径写入禁用项，避免落盘配置或弹出重启提示
            if (value is { IsEnabled: false })
            {
                return;
            }

            if (!SetAndNotify(ref _activeGpuOption, value) || value is null)
            {
                return;
            }

            GpuOption.SetCurrent(value.Value);
            ClearOcrCompatResult();
            NotifyOfPropertyChange(nameof(IsGpuEnabled));
            NotifyOfPropertyChange(nameof(CanChangeBackend));
            SettingsViewModel.AskRestartToApplySettings();
        }
    }

    public bool IsGpuEnabled => ActiveGpuOption?.Value is GpuOption.EnableOption opt
        && (opt is not GpuOption.SystemDefaultOption || opt.IsSelectable);

    public bool IsTestingOcrCompat
    {
        get => _isTestingOcrCompat;
        private set
        {
            if (!SetAndNotify(ref _isTestingOcrCompat, value))
            {
                return;
            }

            NotifyOcrCompatDisplayProperties();
        }
    }

    public bool CanChangeGpuOptions => !IsTestingOcrCompat;

    public bool CanChangeBackend => IsGpuEnabled && !IsTestingOcrCompat;

    public bool CanInvokeOcrCompatTest => !Bootstrapper.IsCoreInitSkipped;

    public string OcrCompatTestButtonText => LocalizationHelper.GetString(
        IsTestingOcrCompat ? "Settings.Performance.OcrTest.Cancel" : "Settings.Performance.OcrTest.Button");

    public bool ShowOcrCompatStatus => IsTestingOcrCompat || _lastOcrCompatReport is not null;

    public bool HasOcrCompatReport => !IsTestingOcrCompat && _lastOcrCompatReport is not null;

    public bool IsOcrCompatPassed => !IsTestingOcrCompat && _lastOcrCompatReport?.Verdict == OcrCompatTestService.TestVerdict.Passed;

    public bool IsOcrCompatFailed => !IsTestingOcrCompat &&
        _lastOcrCompatReport is { Verdict: not OcrCompatTestService.TestVerdict.Passed and not OcrCompatTestService.TestVerdict.Cancelled };

    public string OcrCompatStatusText
    {
        get
        {
            if (IsTestingOcrCompat)
            {
                return _ocrCompatTotal > 0
                    ? LocalizationHelper.GetStringFormat("Settings.Performance.OcrTest.Progress", _ocrCompatCompleted, _ocrCompatTotal)
                    : LocalizationHelper.GetString("Settings.Performance.OcrTest.Preparing");
            }

            return _lastOcrCompatReport is null ? string.Empty : FormatReportHeadline(_lastOcrCompatReport);
        }
    }

    public string OcrCompatSuggestionText =>
        IsTestingOcrCompat || _lastOcrCompatReport is null ? string.Empty : FormatReportSuggestion(_lastOcrCompatReport);

    public bool HasOcrCompatSuggestion => !string.IsNullOrWhiteSpace(OcrCompatSuggestionText);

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
            ClearOcrCompatResult();
            NotifyOfPropertyChange();
            SettingsViewModel.AskRestartToApplySettings();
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

            ClearOcrCompatResult();
            NotifyOfPropertyChange(nameof(IsGpuEnabled));
            NotifyOfPropertyChange(nameof(CanChangeBackend));
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether to ignore bad modules and use software rendering.
    /// </summary>
    public bool IgnoreBadModulesAndUseSoftwareRendering
    {
        get => ConfigFactory.Root.Gui.Performance.IgnoreBadModulesAndUseSoftwareRendering;
        set
        {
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

    public async void ToggleOcrCompatTest()
    {
        if (IsTestingOcrCompat)
        {
            _ocrCompatCts?.Cancel();
            return;
        }

        if (Bootstrapper.IsCoreInitSkipped)
        {
            return;
        }

        var gpuOption = IsGpuEnabled && ActiveGpuOption?.Value is not null
            ? ActiveGpuOption.Value
            : GpuOption.Disable;
        var backend = ActiveBackend;
        var clientType = SettingsViewModel.GameSettings.ClientType;

        _ocrCompatCts?.Dispose();
        _ocrCompatCts = new CancellationTokenSource();
        var ct = _ocrCompatCts.Token;

        _lastOcrCompatReport = null;
        _ocrCompatCompleted = 0;
        _ocrCompatTotal = 0;
        IsTestingOcrCompat = true;

        var progress = new Progress<OcrCompatTestService.TestProgress>(p =>
        {
            _ocrCompatCompleted = p.Completed;
            _ocrCompatTotal = p.Total;
            NotifyOfPropertyChange(nameof(OcrCompatStatusText));
        });

        try
        {
            if (gpuOption is GpuOption.EnableOption)
            {
                gpuOption = await Task.Run(() => GpuOption.RefreshOption(gpuOption), ct);
            }

            var report = await OcrCompatTestService.RunTestAsync(gpuOption, backend, clientType, progress, ct);
            _lastOcrCompatReport = report;
            _logger.Information(
                "OCR compatibility test finished: Verdict={Verdict}, Passed={Passed}/{Total}, Requested={Requested}, Actual={Actual}, Fallback={Fallback}",
                report.Verdict,
                report.PassedCases,
                report.TotalCases,
                report.UseGpu ? report.RequestedBackend.ToString() : "CPU",
                report.EffectiveBackendSummary,
                report.FellBackToCpu);
        }
        catch (OperationCanceledException)
        {
            _lastOcrCompatReport = new OcrCompatTestService.TestReport
            {
                Verdict = OcrCompatTestService.TestVerdict.Cancelled,
                UseGpu = gpuOption is GpuOption.EnableOption,
                GpuDisplayName = gpuOption.ToString() ?? string.Empty,
                RequestedBackend = backend,
                ClientTypeName = clientType.ToString(),
            };
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Unexpected error while running OCR compatibility test");
            _lastOcrCompatReport = new OcrCompatTestService.TestReport
            {
                Verdict = OcrCompatTestService.TestVerdict.SetupError,
                UseGpu = gpuOption is GpuOption.EnableOption,
                GpuDisplayName = gpuOption.ToString() ?? string.Empty,
                RequestedBackend = backend,
                ClientTypeName = clientType.ToString(),
                ErrorDetail = ex.Message,
            };
        }
        finally
        {
            IsTestingOcrCompat = false;
            NotifyOcrCompatDisplayProperties();
        }
    }

    public void ShowOcrCompatDetails()
    {
        if (_lastOcrCompatReport is null)
        {
            return;
        }

        var dialog = new OcrCompatTestDialogView(
            _lastOcrCompatReport,
            FormatReportHeadline(_lastOcrCompatReport),
            FormatReportSuggestion(_lastOcrCompatReport),
            FormatRequestedBackend(_lastOcrCompatReport),
            FormatActualBackend(_lastOcrCompatReport))
        {
            Owner = Application.Current?.MainWindow,
        };
        dialog.ShowDialog();
    }

    private static string FormatBackendName(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
        {
            return LocalizationHelper.GetString("Settings.Performance.OcrTest.Backend.Unknown");
        }

        return raw.Trim().ToLowerInvariant() switch
        {
            "cpu" => LocalizationHelper.GetString("Settings.Performance.OcrTest.Backend.Cpu"),
            "directml" => LocalizationHelper.GetString("Settings.Performance.OcrTest.Backend.DirectML"),
            "webgpu" => LocalizationHelper.GetString("Settings.Performance.OcrTest.Backend.WebGPU"),
            _ => raw,
        };
    }

    private static string FormatRequestedBackend(OcrCompatTestService.TestReport report)
    {
        if (!report.UseGpu)
        {
            return LocalizationHelper.GetString("Settings.Performance.OcrTest.Backend.Cpu");
        }

        return report.RequestedBackend switch
        {
            InferenceBackend.DirectML => LocalizationHelper.GetString("InferenceBackendDirectML"),
            InferenceBackend.WebGPU => LocalizationHelper.GetString("InferenceBackendWebGpu"),
            _ => LocalizationHelper.GetString("InferenceBackendAuto"),
        };
    }

    private static string FormatActualBackend(OcrCompatTestService.TestReport report)
    {
        var parts = report.EffectiveBackendSummary
            .Split(" / ", StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .Select(FormatBackendName);
        string text = string.Join(" / ", parts);
        return string.IsNullOrWhiteSpace(text)
            ? LocalizationHelper.GetString("Settings.Performance.OcrTest.Backend.Unknown")
            : text;
    }

    private static string FormatReportHeadline(OcrCompatTestService.TestReport report)
    {
        return report.Verdict switch
        {
            OcrCompatTestService.TestVerdict.Passed => LocalizationHelper.GetStringFormat(
                "Settings.Performance.OcrTest.Result.Passed",
                report.PassedCases,
                report.TotalCases,
                FormatActualBackend(report)),
            OcrCompatTestService.TestVerdict.FallbackToCpu => LocalizationHelper.GetString("Settings.Performance.OcrTest.Result.FallbackToCpu"),
            OcrCompatTestService.TestVerdict.RecognitionFailed => LocalizationHelper.GetStringFormat(
                "Settings.Performance.OcrTest.Result.RecognitionFailed",
                report.TotalCases - report.PassedCases,
                report.TotalCases,
                FormatActualBackend(report)),
            OcrCompatTestService.TestVerdict.ProcessCrashed => LocalizationHelper.GetStringFormat(
                "Settings.Performance.OcrTest.Result.Crashed",
                report.ExitCode.HasValue ? $"0x{unchecked((uint)report.ExitCode.Value):X8}" : "Unknown"),
            OcrCompatTestService.TestVerdict.TimedOut => LocalizationHelper.GetString("Settings.Performance.OcrTest.Result.TimedOut"),
            OcrCompatTestService.TestVerdict.Cancelled => LocalizationHelper.GetString("Settings.Performance.OcrTest.Result.Cancelled"),
            _ => LocalizationHelper.GetStringFormat(
                "Settings.Performance.OcrTest.Result.SetupError",
                string.IsNullOrWhiteSpace(report.ErrorDetail) ? "Unknown" : report.ErrorDetail),
        };
    }

    private static string FormatReportSuggestion(OcrCompatTestService.TestReport report)
    {
        if (report.Verdict is OcrCompatTestService.TestVerdict.Passed or OcrCompatTestService.TestVerdict.Cancelled)
        {
            return string.Empty;
        }

        if (report.Verdict == OcrCompatTestService.TestVerdict.SetupError)
        {
            return string.Empty;
        }

        return report.UseGpu
            ? LocalizationHelper.GetString("Settings.Performance.OcrTest.Suggestion.SwitchBackendOrDisableGpu")
            : LocalizationHelper.GetString("Settings.Performance.OcrTest.Suggestion.CpuFailed");
    }

    private void ClearOcrCompatResult()
    {
        if (_lastOcrCompatReport is null)
        {
            return;
        }

        _lastOcrCompatReport = null;
        NotifyOcrCompatDisplayProperties();
    }

    private void NotifyOcrCompatDisplayProperties()
    {
        NotifyOfPropertyChange(nameof(CanChangeGpuOptions));
        NotifyOfPropertyChange(nameof(CanChangeBackend));
        NotifyOfPropertyChange(nameof(OcrCompatTestButtonText));
        NotifyOfPropertyChange(nameof(ShowOcrCompatStatus));
        NotifyOfPropertyChange(nameof(HasOcrCompatReport));
        NotifyOfPropertyChange(nameof(IsOcrCompatPassed));
        NotifyOfPropertyChange(nameof(IsOcrCompatFailed));
        NotifyOfPropertyChange(nameof(OcrCompatStatusText));
        NotifyOfPropertyChange(nameof(OcrCompatSuggestionText));
        NotifyOfPropertyChange(nameof(HasOcrCompatSuggestion));
    }

    /// <summary>
    /// 刷新本地化选项显示文本（语言切换时调用）。
    /// </summary>
    private void RefreshLocalization()
    {
        RefreshGpuOptions();
        BackendOptions.RefreshLocalization();
        NotifyOcrCompatDisplayProperties();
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
}
