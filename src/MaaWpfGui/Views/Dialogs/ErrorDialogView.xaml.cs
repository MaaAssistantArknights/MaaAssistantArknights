// <copyright file="ErrorDialogView.xaml.cs" company="MaaAssistantArknights">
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
using System.ComponentModel;
using System.Diagnostics;
using System.Text;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Documents;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;

namespace MaaWpfGui.Views.Dialogs;

/// <summary>
///     ErrorDialogView.xaml 的交互逻辑
/// </summary>
public partial class ErrorDialogView : INotifyPropertyChanged
{
    protected bool ShouldExit { get; set; } = true;

    public string ExceptionMessage { get; set; } = string.Empty;

    public string PossibleSolution { get; set; } = string.Empty;

    public string ExceptionDetails { get; set; } = string.Empty;

#if DEBUG
    private bool _congratulationsOnError;
#else
    private bool _congratulationsOnError = true;
#endif

    public string ErrorString { get; set; } = LocalizationHelper.GetString("Common.Error");

    public string ErrorCongratulationsString { get; set; } = LocalizationHelper.GetString("Error.Congratulations");

    /// <summary>
    /// Gets or sets a value indicating whether to enable congratulation mode for ErrorDialogView.
    /// </summary>
    public bool CongratulationsOnError
    {
        get => _congratulationsOnError;
        set {
            _congratulationsOnError = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(CongratulationsOnError)));
        }
    }

    public ErrorDialogView()
    {
        InitializeComponent();
    }

    public ErrorDialogView(Exception exc, bool shouldExit)
        : this(exc, shouldExit, null)
    {
    }

    internal ErrorDialogView(Exception exc, bool shouldExit, FileLockHelper.FileLockReport? fileLockReport)
    {
        InitializeComponent();
        var exc0 = exc;
        var errorStr = new StringBuilder();
        while (true)
        {
            errorStr.Append(exc.Message);
            if (exc.InnerException != null)
            {
                errorStr.AppendLine();
                exc = exc.InnerException;
            }
            else
            {
                break;
            }
        }

        var error = errorStr.ToString();
        var details = exc0.ToString();
        ExceptionMessage = error;
        ExceptionDetails = details;
        PossibleSolution = GetSolution(error, details, exc0, fileLockReport);
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(ExceptionMessage)));
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(PossibleSolution)));
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(ExceptionDetails)));
        ShouldExit = shouldExit;

        var isZhCn = ConfigFactory.Root.Gui.Localization == "zh-cn";
        ErrorQqGroupLink.Visibility = isZhCn ? Visibility.Visible : Visibility.Collapsed;

        try
        {
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.CongratulationError);
        }
        catch
        {
            // ignored
        }
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    private static string GetSolution(string error, string details, Exception exception, FileLockHelper.FileLockReport? fileLockReport)
    {
        _ = error; // To avoid warning
        if (details.Contains("MaaCore.dll not found!") ||
            details.Contains("resource folder not found!"))
        {
            return LocalizationHelper.GetString("Error.Solution.MoveMaaExeOutOfFolder");
        }

        // 文件占用判定须先于 lambda_method 等宽泛关键词，启动期经 StyletIoC 触发的异常栈必然包含 lambda_method
        if (fileLockReport is { LockingProcesses.Count: > 0 })
        {
            string displayPath = FileLockHelper.FormatDisplayPath(fileLockReport.LockedFile);
            string processList = FileLockHelper.FormatProcessBulletList(fileLockReport.LockingProcesses);
            return LocalizationHelper.GetStringFormat(
                "Error.Solution.FileLockedByProcess",
                displayPath,
                processList);
        }

        if (details.Contains("CheckAndUpdateNow()") && (details.Contains("MoveFile") || details.Contains("DeleteFile")))
        {
            return LocalizationHelper.GetString("Error.Solution.UpdatePackageExtractionFailed");
        }

        if (details.Contains("System.IO.File.InternalMove") || FileLockHelper.IsSharingOrLockViolation(exception))
        {
            return LocalizationHelper.GetString("Error.Solution.FailedToMove");
        }

        if (details.Contains("AsstGetVersion()") ||
            details.Contains("DllNotFoundException") ||
            details.Contains("lambda_method") ||
            details.Contains("HandyControl") ||
            (details.Contains("System.Net.Http") && details.Contains("Version")))
        {
            return LocalizationHelper.GetString("Error.Solution.Crash");
        }

        if (details.Contains("Hyperlink_Click") && details.Contains("StartWithShellExecuteEx"))
        {
            return LocalizationHelper.GetString("Error.Solution.SelectDefaultBrowser");
        }

        // DWM 桌面组合被禁用（0x80263001），通常是瞬时的显卡驱动问题
        if (details.Contains("Desktop composition is disabled") || details.Contains("0x80263001"))
        {
            return LocalizationHelper.GetString("Error.Solution.DesktopCompositionDisabled");
        }

        // 拖拽正在执行时重复拖动导致的偶发崩溃，可忽略
        if (details.Contains("DragDrop.DoDragSourceMove"))
        {
            return LocalizationHelper.GetString("Error.Solution.DragDrop");
        }

        AchievementTrackerHelper.Instance.Unlock(AchievementIds.UnexpectedCrash);

        return $"{LocalizationHelper.GetString("Error.UnknownErrorOccurs")}\n" +
               $"{LocalizationHelper.GetString("Error.CrashMessage.OpenLog")}\n" +
               $"{LocalizationHelper.GetString("Error.CrashMessage.GenerateReport")}\n" +
               $"{LocalizationHelper.GetString("Error.CrashMessage.Help.Tip")}";
    }

    protected override void OnClosed(EventArgs e)
    {
        if (ShouldExit)
        {
            // Environment.Exit 不经过 WPF 关闭流程，须显式释放单实例互斥量
            Bootstrapper.ReleaseInstanceMutex();
            Environment.Exit(1);
        }

        base.OnClosed(e);
    }

    private void Hyperlink_OnClick(object sender, RoutedEventArgs e)
    {
        Process.Start(new ProcessStartInfo(((Hyperlink)sender).NavigateUri.AbsoluteUri) { UseShellExecute = true });
    }

    private void CopyToClipboard()
    {
        var data = new DataObject();
        var textToCopy =
            $"{LocalizationHelper.GetString("Error.Prolog")}\n" +
            $"\t{ExceptionMessage}\n" +
            $"{LocalizationHelper.GetString("Error.Solution")}\n" +
            $"\t{PossibleSolution}\n" +
            $"{LocalizationHelper.GetString("Error.Details")}\n" +
            $"{ExceptionDetails}";
        data.SetText(textToCopy);

        try
        {
            Clipboard.Clear();
            Clipboard.SetDataObject(data, true);
        }
        catch
        {
            // 有时候报错了也能复制上去，这个时候复制不了也没办法了
        }
    }

    private async void CopyErrorMessage_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            CopyToClipboard();
            CopiedTip.IsOpen = true;
            await Task.Delay(3000);
            CopiedTip.IsOpen = false;
        }
        catch
        {
            // ignored
        }
    }
}
