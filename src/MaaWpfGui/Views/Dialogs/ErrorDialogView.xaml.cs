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
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Documents;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using Serilog;

namespace MaaWpfGui.Views.Dialogs;

/// <summary>
///     ErrorDialogView.xaml 的交互逻辑
/// </summary>
public partial class ErrorDialogView : INotifyPropertyChanged
{
    private const int DwmECompositionDisabled = unchecked((int)0x80263001);
    private const int Win32ErrorNoAssociation = 1155;

    private static readonly ILogger _logger = Log.ForContext<ErrorDialogView>();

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

        var isZhCn = LocalizationHelper.CurrentCulture == "zh-cn";
        ErrorQqGroupLink.Visibility = isZhCn ? Visibility.Visible : Visibility.Collapsed;

        try
        {
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.CongratulationError);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to unlock CongratulationError achievement");
        }
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    internal static bool IsDragDropSourceMoveException(Exception? exception)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            if (current is COMException &&
                current.ToString().Contains("DragDrop.DoDragSourceMove", StringComparison.Ordinal))
            {
                return true;
            }
        }

        return false;
    }

    internal static bool IsDwmCompositionDisabledException(Exception? exception)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            if (current is COMException comEx &&
                (comEx.HResult == DwmECompositionDisabled ||
                 comEx.Message.Contains("Desktop composition is disabled", StringComparison.OrdinalIgnoreCase) ||
                 comEx.ToString().Contains("0x80263001", StringComparison.OrdinalIgnoreCase)))
            {
                return true;
            }
        }

        return false;
    }

    internal static string GetSolution(string error, string details, Exception exception, FileLockHelper.FileLockReport? fileLockReport)
    {
        _ = error; // To avoid warning
        if (IsMovedExeOutOfFolderException(exception))
        {
            return LocalizationHelper.GetString("Error.Solution.MoveMaaExeOutOfFolder");
        }

        if (fileLockReport is { LockingProcesses.Count: > 0 })
        {
            string displayPath = FileLockHelper.FormatDisplayPath(fileLockReport.LockedFile);
            string processList = FileLockHelper.FormatProcessBulletList(fileLockReport.LockingProcesses);
            return LocalizationHelper.GetStringFormat(
                "Error.Solution.FileLockedByProcess",
                displayPath,
                processList);
        }

        if (FileLockHelper.IsSharingOrLockViolation(exception))
        {
            return LocalizationHelper.GetString("Error.Solution.FailedToMove");
        }

        if (IsAssemblyOrNativeLibraryLoadFailure(exception))
        {
            return LocalizationHelper.GetString("Error.Solution.Crash");
        }

        if (IsHyperlinkOpenFailure(exception, details))
        {
            return LocalizationHelper.GetString("Error.Solution.SelectDefaultBrowser");
        }

        // DWM 桌面组合被禁用（0x80263001），通常是瞬时的显卡驱动问题
        if (IsDwmCompositionDisabledException(exception))
        {
            return LocalizationHelper.GetString("Error.Solution.DesktopCompositionDisabled");
        }

        try
        {
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.UnexpectedCrash);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to unlock UnexpectedCrash achievement");
        }

        return $"{LocalizationHelper.GetString("Error.UnknownErrorOccurs")}\n" +
               $"{LocalizationHelper.GetString("Error.CrashMessage.OpenLog")}\n" +
               $"{LocalizationHelper.GetString("Error.CrashMessage.GenerateReport")}\n" +
               $"{LocalizationHelper.GetString("Error.CrashMessage.Help.Tip")}";
    }

    private static IEnumerable<Exception> EnumerateExceptions(Exception? root)
    {
        if (root is null)
        {
            yield break;
        }

        var stack = new Stack<Exception>();
        stack.Push(root);
        while (stack.Count > 0)
        {
            Exception current = stack.Pop();
            yield return current;

            if (current is AggregateException aggregateException)
            {
                for (int i = aggregateException.InnerExceptions.Count - 1; i >= 0; i--)
                {
                    if (aggregateException.InnerExceptions[i] is { } inner)
                    {
                        stack.Push(inner);
                    }
                }
            }
            else if (current.InnerException is not null)
            {
                stack.Push(current.InnerException);
            }
        }
    }

    private static bool IsMovedExeOutOfFolderException(Exception exception)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            if ((current is FileNotFoundException &&
                 string.Equals(current.Message, "MaaCore.dll not found!", StringComparison.Ordinal)) ||
                (current is DirectoryNotFoundException &&
                 string.Equals(current.Message, "resource folder not found!", StringComparison.Ordinal)))
            {
                return true;
            }
        }

        return false;
    }

    private static bool IsAssemblyOrNativeLibraryLoadFailure(Exception exception)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            if (current is DllNotFoundException or BadImageFormatException or EntryPointNotFoundException or FileLoadException)
            {
                return true;
            }

            if (current is FileNotFoundException fnf &&
                ((fnf.FileName?.Contains(", Version=", StringComparison.OrdinalIgnoreCase) ?? false) ||
                 fnf.Message.Contains("Could not load file or assembly", StringComparison.OrdinalIgnoreCase) ||
                 fnf.Message.Contains("未能加载文件或程序集", StringComparison.Ordinal)))
            {
                return true;
            }
        }

        return false;
    }

    private static bool IsHyperlinkOpenFailure(Exception exception, string details)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            if (current is Win32Exception win32Ex)
            {
                bool isHyperlinkStack =
                    details.Contains("Hyperlink_Click", StringComparison.Ordinal) ||
                    details.Contains("Hyperlink_OnClick", StringComparison.Ordinal) ||
                    details.Contains("StartWithShellExecuteEx", StringComparison.Ordinal);
                if (isHyperlinkStack &&
                    (win32Ex.NativeErrorCode == Win32ErrorNoAssociation ||
                     details.Contains("Hyperlink_Click", StringComparison.Ordinal) ||
                     details.Contains("Hyperlink_OnClick", StringComparison.Ordinal)))
                {
                    return true;
                }
            }
        }

        return false;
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
        if (sender is Hyperlink { NavigateUri.AbsoluteUri: { Length: > 0 } uri })
        {
            App.OpenExternalUri(uri);
            e.Handled = true;
        }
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
        catch (Exception ex)
        {
            // 有时候报错了也能复制上去，这个时候复制不了也没办法了
            _logger.Warning(ex, "Failed to copy error details to clipboard");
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
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to handle CopyErrorMessage click");
        }
    }
}
