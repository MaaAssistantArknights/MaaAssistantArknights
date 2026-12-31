// <copyright file="OcrCompatTestDialogView.xaml.cs" company="MaaAssistantArknights">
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
using System.Globalization;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media;
using MaaWpfGui.Helper;
using MaaWpfGui.Services;
using Serilog;

namespace MaaWpfGui.Views.Dialogs;

/// <summary>
/// OCR 兼容性测试详情窗口。
/// </summary>
public partial class OcrCompatTestDialogView
{
    private static readonly ILogger _logger = Log.ForContext<OcrCompatTestDialogView>();

    private readonly string _diagnosticText;
    private CancellationTokenSource? _copiedTipCts;

    public OcrCompatTestDialogView(
        OcrCompatTestService.TestReport report,
        string headline,
        string suggestion,
        string requestedBackendText,
        string actualBackendText)
    {
        InitializeComponent();
        _diagnosticText = OcrCompatTestService.BuildDiagnosticText(report);

        var successBrush = ResolveBrush("SuccessBrush", Brushes.ForestGreen);
        var dangerBrush = ResolveBrush("DangerBrush", Brushes.IndianRed);
        var warningBrush = ResolveBrush("WarningBrush", Brushes.DarkOrange);

        SummaryHeadlineText.Text = headline;
        SummaryHeadlineText.Foreground = report.Verdict switch
        {
            OcrCompatTestService.TestVerdict.Passed => successBrush,
            OcrCompatTestService.TestVerdict.Cancelled => warningBrush,
            _ => dangerBrush,
        };

        if (!string.IsNullOrWhiteSpace(suggestion))
        {
            SummarySuggestionText.Text = suggestion;
            SummarySuggestionText.Visibility = Visibility.Visible;
        }

        DeviceValueText.Text = report.GpuDisplayName;
        if (string.IsNullOrWhiteSpace(report.DriverInfo))
        {
            DriverLabelText.Visibility = Visibility.Collapsed;
            DriverValueText.Visibility = Visibility.Collapsed;
        }
        else
        {
            DriverValueText.Text = report.DriverInfo;
        }

        RequestedBackendValueText.Text = requestedBackendText;
        ActualBackendValueText.Text = actualBackendText;
        ClientTypeValueText.Text = report.ClientTypeName;

        if (report.FellBackToCpu && !string.IsNullOrWhiteSpace(report.FallbackReason))
        {
            FallbackLabelText.Visibility = Visibility.Visible;
            FallbackValueText.Visibility = Visibility.Visible;
            FallbackValueText.Text = report.FallbackReason;
        }

        string passLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Dialog.CasePassed");
        string failLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Dialog.CaseFailed");
        string wordModelLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Model.Word");
        string charModelLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Model.Char");
        string withoutDetLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Model.WithoutDet");
        string expectedPrefix = LocalizationHelper.GetString("Settings.Performance.OcrTest.Dialog.Expected");
        string actualPrefix = LocalizationHelper.GetString("Settings.Performance.OcrTest.Dialog.Actual");
        string scoreLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Dialog.Score");
        string emptyTextLabel = LocalizationHelper.GetString("Settings.Performance.OcrTest.Dialog.EmptyText");

        var rows = new List<CaseRow>();
        foreach (var c in report.Cases)
        {
            string modelTag = c.UseCharModel ? charModelLabel : wordModelLabel;
            if (c.WithoutDet)
            {
                modelTag += $" / {withoutDetLabel}";
            }

            string scorePart = c.ObservedMinScore.HasValue
                ? $" · {scoreLabel} {c.ObservedMinScore.Value.ToString("0.00", CultureInfo.InvariantCulture)}"
                : string.Empty;

            string expectedText = c.ExpectedTexts.Count == 0
                ? emptyTextLabel
                : string.Join(" | ", c.ExpectedTexts);
            string actualText = c.ActualLines.Count == 0
                ? emptyTextLabel
                : string.Join(" | ", c.ActualLines.Select(l => l.Text));

            rows.Add(new CaseRow
            {
                Id = c.Id,
                StatusText = c.Passed ? $"[{passLabel}]" : $"[{failLabel}]",
                StatusBrush = c.Passed ? successBrush : dangerBrush,
                MetaText = $"{modelTag}{scorePart} · {c.ElapsedMs} ms",
                FailureReason = c.FailureReason,
                ExpectedDisplay = $"{expectedPrefix}: {expectedText}",
                ActualDisplay = $"{actualPrefix}: {actualText}",
            });
        }

        CasesItemsControl.ItemsSource = rows;

        string extraDetails = string.Join(
            Environment.NewLine + Environment.NewLine,
            new[] { report.ErrorDetail, report.CoreLogExcerpt }.Where(s => !string.IsNullOrWhiteSpace(s)));
        if (!string.IsNullOrWhiteSpace(extraDetails))
        {
            ExtraErrorTextBox.Text = extraDetails;
            ExtraErrorBorder.Visibility = Visibility.Visible;
        }
    }

    private Brush ResolveBrush(string key, Brush fallback)
    {
        return TryFindResource(key) as Brush ?? fallback;
    }

    protected override void OnClosed(EventArgs e)
    {
        _copiedTipCts?.Cancel();
        _copiedTipCts?.Dispose();
        _copiedTipCts = null;
        base.OnClosed(e);
    }

    private async void CopyReportButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            Clipboard.SetDataObject(_diagnosticText, true);
            CopiedTip.IsOpen = true;

            _copiedTipCts?.Cancel();
            _copiedTipCts?.Dispose();
            var cts = new CancellationTokenSource();
            _copiedTipCts = cts;

            await Task.Delay(1800, cts.Token);
            if (ReferenceEquals(_copiedTipCts, cts) && IsLoaded)
            {
                CopiedTip.IsOpen = false;
            }
        }
        catch (OperationCanceledException)
        {
            // 连续点击或窗口关闭时取消前一次定时隐藏
        }
        catch (Exception ex)
        {
            // 剪贴板被其他进程占用时记录警告，避免中断弹窗操作
            _logger.Warning(ex, "Failed to copy OCR compatibility diagnostic text to clipboard");
        }
    }

    private void CloseButton_Click(object sender, RoutedEventArgs e)
    {
        Close();
    }

    private sealed class CaseRow
    {
        public string Id { get; init; } = string.Empty;

        public string StatusText { get; init; } = string.Empty;

        public Brush StatusBrush { get; init; } = Brushes.Gray;

        public string MetaText { get; init; } = string.Empty;

        public string FailureReason { get; init; } = string.Empty;

        public Visibility FailureVisibility => string.IsNullOrWhiteSpace(FailureReason)
            ? Visibility.Collapsed
            : Visibility.Visible;

        public string ExpectedDisplay { get; init; } = string.Empty;

        public string ActualDisplay { get; init; } = string.Empty;
    }
}
