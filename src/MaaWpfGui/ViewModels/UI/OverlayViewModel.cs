// <copyright file="OverlayViewModel.cs" company="MaaAssistantArknights">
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
using System.Collections.ObjectModel;
using System.Diagnostics;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Helper;
using MaaWpfGui.ViewModels.Items;
using MaaWpfGui.Views.UI;
using Serilog;
using Stylet;
using Windows.Win32;

namespace MaaWpfGui.ViewModels.UI;

// ViewModel wrapper for overlay control; exposes methods for ViewModels and binding-friendly properties
public class OverlayViewModel : PropertyChangedBase
{
    private const string UnknownProcessName = "(unknown)";
    private static readonly ILogger _logger = Log.ForContext<OverlayViewModel>();

    public OverlayViewModel()
    {
        _logItemsSource = Instances.TaskQueueViewModel.LogItemViewModels;
    }

    private OverlayWindow? _overlay;

    public bool IsCreated => _overlay != null;

    private ObservableCollection<LogItemViewModel> _logItemsSource;

    public ObservableCollection<LogItemViewModel> LogItemsSource
    {
        get => _logItemsSource;
        set => SetAndNotify(ref _logItemsSource, value);
    }

    // 仅允许在窗口未显示的时候设置目标窗口，否则需要先关闭再设置
    public void SetTargetHwnd(IntPtr hwnd, bool persist = true)
    {
        if (hwnd == IntPtr.Zero)
        {
            return;
        }

        Execute.OnUIThread(() => _overlay?.SetTargetHwnd(hwnd));
        if (persist)
        {
            // persist target info (process id, name, title) only if changed
            try
            {
                var hwndVal = (Windows.Win32.Foundation.HWND)hwnd;
                PInvoke.GetWindowThreadProcessId(hwndVal, out var pid);
                var title = GetWindowTitle(hwnd);
                string name = UnknownProcessName;
                try
                {
                    using var process = Process.GetProcessById((int)pid);
                    name = process.ProcessName;
                }
                catch (Exception ex)
                {
                    _logger.Debug(ex, "Failed to resolve process name for overlay target PID {Pid}", pid);
                }

                var info = new OverlayTargetInfo { ProcessId = (int)pid, ProcessName = name, Title = title, Hwnd = hwnd.ToInt64() };
                ConfigFactory.Root.Gui.OverlayTarget = info;
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to persist overlay target info for HWND {Hwnd}", hwnd);
            }
        }
    }

    public void EnsureCreated()
    {
        // Ensure creation runs on UI thread; this avoids explicit locks and keeps the code simple
        Execute.OnUIThread(() => {
            if (_overlay != null)
            {
                return;
            }

            _overlay = new OverlayWindow();
            LoadConfig();
            _ = _overlay.InitializeAndShowAsync();
            NotifyOfPropertyChange(() => IsCreated);
        });
    }

    private void LoadConfig()
    {
        var found = TryFindWindow(ConfigFactory.Root.Gui.OverlayTarget);
        if (found != IntPtr.Zero)
        {
            SetTargetHwnd(found, false);
        }
    }

    public void Close()
    {
        Execute.OnUIThread(() => {
            try
            {
                _overlay?.Close();
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to close overlay window");
            }

            _overlay = null;
            NotifyOfPropertyChange(() => IsCreated);
        });
    }

    private static string GetWindowTitle(IntPtr hWnd)
    {
        try
        {
            var hwndVal = (Windows.Win32.Foundation.HWND)hWnd;
            var len = PInvoke.GetWindowTextLength(hwndVal);
            if (len <= 0)
            {
                return string.Empty;
            }

            Span<char> buffer = len <= 1024 ? stackalloc char[len + 1] : new char[len + 1];
            int written = PInvoke.GetWindowText(hwndVal, buffer);
            return new string(buffer[..Math.Max(0, Math.Min(written, buffer.Length))]);
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to get window title for HWND {Hwnd}", hWnd);
            return string.Empty;
        }
    }

    private static bool MatchesTargetProcess(uint pid, OverlayTargetInfo info)
    {
        // 与窗口选择器一致，旧 PID 即使被 MAA 自身复用也不能绑定。
        if (pid == 0 || pid == Environment.ProcessId)
        {
            return false;
        }

        // 未保存进程名时，只能在原 PID 内查找。
        if (string.IsNullOrWhiteSpace(info.ProcessName) || info.ProcessName == UnknownProcessName)
        {
            return pid == info.ProcessId;
        }

        try
        {
            using var process = Process.GetProcessById((int)pid);
            return process.ProcessName.Equals(info.ProcessName, StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to inspect candidate window process {Pid} while locating overlay target", pid);
            return false;
        }
    }

    private static IntPtr TryFindWindow(OverlayTargetInfo info)
    {
        IntPtr found = IntPtr.Zero;
        try
        {
            // 同一进程也可能复用已销毁的窗口句柄，有标题时必须一并校验。
            var savedTitle = info.Title;
            if (info.Hwnd != 0)
            {
                var h = (Windows.Win32.Foundation.HWND)new IntPtr(info.Hwnd);
                if (PInvoke.GetWindowThreadProcessId(h, out var pidCheck) != 0 &&
                    pidCheck == info.ProcessId && MatchesTargetProcess(pidCheck, info) &&
                    (string.IsNullOrWhiteSpace(savedTitle) || GetWindowTitle(h).Equals(savedTitle, StringComparison.OrdinalIgnoreCase)))
                {
                    return (IntPtr)h;
                }
            }

            if (string.IsNullOrWhiteSpace(savedTitle))
            {
                return IntPtr.Zero;
            }

            // 同一进程可有多个顶层窗口。优先完整标题，同等匹配依次优先原进程和原窗口。
            var best = (ExactTitle: false, SamePid: false, SameWindow: false);
            PInvoke.EnumWindows((hWnd, lParam) => {
                if (!PInvoke.IsWindowVisible(hWnd) || PInvoke.GetWindowThreadProcessId(hWnd, out var pid) == 0)
                {
                    return true;
                }

                var title = GetWindowTitle(hWnd);
                if (!title.Contains(savedTitle, StringComparison.OrdinalIgnoreCase) || !MatchesTargetProcess(pid, info))
                {
                    return true;
                }

                var match = (ExactTitle: title.Equals(savedTitle, StringComparison.OrdinalIgnoreCase),
                             SamePid: pid == info.ProcessId,
                             SameWindow: pid == info.ProcessId && ((IntPtr)hWnd).ToInt64() == info.Hwnd);
                if (found == IntPtr.Zero || match.CompareTo(best) > 0)
                {
                    found = hWnd;
                    best = match;
                }

                return !(best.ExactTitle && best.SamePid);
            }, IntPtr.Zero);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to enumerate windows while locating saved overlay target");
        }

        return found;
    }

    public class OverlayTargetInfo
    {
        public int ProcessId { get; set; }

        public string? ProcessName { get; set; }

        public string? Title { get; set; }

        public long Hwnd { get; set; }
    }
}
