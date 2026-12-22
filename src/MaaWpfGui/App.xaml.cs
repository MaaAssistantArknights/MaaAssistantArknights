// <copyright file="App.xaml.cs" company="MaaAssistantArknights">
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
using System.ComponentModel;
using System.Diagnostics;
using System.Windows;
using System.Windows.Documents;
using MaaWpfGui.Helper;
using MaaWpfGui.Services;
using MaaWpfGui.WineCompat;
using MaaWpfGui.WineCompat.FontConfig;
using Serilog;

namespace MaaWpfGui;

/// <summary>
/// App.xaml 的交互逻辑
/// </summary>
public partial class App : Application
{
    private static readonly ILogger _logger = Log.ForContext<App>();

    public void Hyperlink_Click(object sender, RoutedEventArgs e)
    {
        Hyperlink link = sender as Hyperlink;
        if (!string.IsNullOrEmpty(link?.NavigateUri?.AbsoluteUri))
        {
            OpenExternalUri(link.NavigateUri.AbsoluteUri);
            e.Handled = true;
        }
    }

    internal static void OpenExternalUri(string uri)
    {
        if (string.IsNullOrEmpty(uri))
        {
            return;
        }

        try
        {
            Process.Start(new ProcessStartInfo
            {
                FileName = uri,
                UseShellExecute = true,
            });
        }
        catch (Win32Exception ex)
        {
            _logger.Warning(ex, "Failed to open external URI {Uri} (NativeErrorCode={NativeErrorCode})", uri, ex.NativeErrorCode);
            ShowOpenUriErrorDialog();
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to open external URI {Uri}", uri);
            ShowOpenUriErrorDialog();
        }
    }

    private static void ShowOpenUriErrorDialog()
    {
        try
        {
            MessageBoxHelper.Show(
                LocalizationHelper.GetString("Error.Solution.SelectDefaultBrowser"),
                LocalizationHelper.GetString("Common.Error"),
                MessageBoxButton.OK,
                MessageBoxImage.Warning);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to display default browser warning dialog");
        }
    }

    protected override void OnStartup(StartupEventArgs e)
    {
        if (OcrCompatTestService.TryHandleHeadlessWorker(e.Args, out int workerExitCode))
        {
            Environment.Exit(workerExitCode);
            return;
        }

        if (WineRuntimeInformation.IsRunningUnderWine && MaaDesktopIntegration.Available)
        {
            // override buintin font map as early as possible
            FontConfigIntegration.Install();
        }

        base.OnStartup(e);
    }
}
