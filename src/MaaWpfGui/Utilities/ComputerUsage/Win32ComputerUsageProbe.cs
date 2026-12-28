// <copyright file="Win32ComputerUsageProbe.cs" company="MaaAssistantArknights">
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
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace MaaWpfGui.Utilities.ComputerUsage;

/// <summary>
/// Captures the raw computer usage state (idle time, session lock state and foreground fullscreen application) using Win32 APIs.
/// </summary>
internal static class Win32ComputerUsageProbe
{
    private const uint DesktopReadObjects = 0x0001;
    private const int UoiName = 2;
    private const uint ProcessQueryLimitedInformation = 0x1000;
    private const uint Th32CsSnapProcess = 0x00000002;
    private const uint MonitorDefaultToNearest = 2;
    private const int DpiAwarenessContextPerMonitorAwareV2 = -4;
    private const int FullscreenTolerancePixels = 8;
    private const int MaxWindowTitleLength = 1024;
    private const int MaxProcessImagePathLength = 32768;
    private const string DefaultDesktopName = "Default";
    private const string ConsentProcessName = "consent.exe";
    private const string LogonUiProcessName = "LogonUI.exe";
    private const uint WtsCurrentSession = 0xFFFFFFFF;
    private const int WtsInfoClassSessionInfoEx = 25;
    private const int WtsInfoExLevel1 = 1;
    private const int WtsInfoExMinSize = 20;

    // WTSINFOEXW layout (wtsapi32.h): DWORD Level at offset 0, 4 bytes padding, then the
    // WTSINFOEX_LEVEL1_W union at offset 8. Inside the union SessionId is at +0, SessionState
    // at +4 and SessionFlags at +8, so the absolute offsets are 8, 12 and 16 respectively.
    private const int WtsSessionIdOffset = 8;
    private const int WtsSessionFlagsOffset = 16;
    private const int WtsSessionStateLock = 0;
    private const int WtsSessionStateUnlock = 1;

    /// <summary>
    /// Captures a snapshot of the current computer usage state.
    /// </summary>
    /// <returns>The captured snapshot; failures are reported through <see cref="ComputerUsageSnapshot.FailureReason"/> instead of being thrown.</returns>
    internal static ComputerUsageSnapshot Capture()
    {
        try
        {
            var failures = new List<string>();

            if (!TryGetIdleSeconds(out int idleSeconds, out string? idleFailure))
            {
                failures.Add(idleFailure!);
            }

            bool isSessionLocked = false;
            if (TryGetSessionLocked(out bool locked, out string? lockFailure))
            {
                isSessionLocked = locked;
            }
            else
            {
                failures.Add(lockFailure!);
            }

            FullscreenApplication? fullscreenApplication = null;
            if (!isSessionLocked)
            {
                if (TryGetForegroundFullscreenApplication(out FullscreenApplication? application, out string? foregroundFailure))
                {
                    fullscreenApplication = application;
                }
                else
                {
                    failures.Add(foregroundFailure!);
                }
            }

            return new ComputerUsageSnapshot
            {
                IdleSeconds = idleSeconds,
                IsSessionLocked = isSessionLocked,
                FullscreenApplication = fullscreenApplication,
                FailureReason = failures.Count == 0 ? null : string.Join("; ", failures),
            };
        }
        catch (Exception ex)
        {
            return new ComputerUsageSnapshot
            {
                FailureReason = $"Computer usage probe failed unexpectedly ({ex.GetType().Name}): {ex.Message}",
            };
        }
    }

    /// <summary>
    /// Determines whether a process name belongs to MAA or an Android emulator that must never count as a foreground fullscreen application.
    /// </summary>
    /// <param name="processName">The process name, with or without its extension.</param>
    /// <returns><see langword="true"/> when the name starts with MAA, MuMu or Nemu (case-insensitive); otherwise <see langword="false"/>.</returns>
    internal static bool IsExcludedProcessName(string? processName)
    {
        if (string.IsNullOrEmpty(processName))
        {
            return false;
        }

        return processName.StartsWith("MAA", StringComparison.OrdinalIgnoreCase)
            || processName.StartsWith("MuMu", StringComparison.OrdinalIgnoreCase)
            || processName.StartsWith("Nemu", StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>
    /// Determines whether a foreground window process must be ignored instead of being reported as a fullscreen application.
    /// </summary>
    /// <param name="processName">The foreground process name, with or without its extension.</param>
    /// <param name="processId">The foreground process ID.</param>
    /// <returns><see langword="true"/> for the current MAA process itself or an MAA/MuMu/Nemu process; otherwise <see langword="false"/>.</returns>
    internal static bool IsIgnoredForegroundProcess(string? processName, uint processId)
    {
        return processId == GetCurrentProcessId() || IsExcludedProcessName(processName);
    }

    /// <summary>
    /// Interprets the session flags returned by <c>WTSQuerySessionInformation(WTSSessionInfoEx)</c>.
    /// </summary>
    /// <param name="level">The <c>WTSINFOEXW.Level</c> value.</param>
    /// <param name="sessionFlags">The <c>WTSINFOEX_LEVEL1_W.SessionFlags</c> value.</param>
    /// <returns><see langword="true"/> when locked, <see langword="false"/> when unlocked, or <see langword="null"/> when unknown.</returns>
    internal static bool? InterpretWtsSessionFlags(uint level, int sessionFlags)
    {
        if (level != WtsInfoExLevel1)
        {
            return null;
        }

        return sessionFlags switch
        {
            WtsSessionStateLock => true,
            WtsSessionStateUnlock => false,
            _ => null,
        };
    }

    /// <summary>
    /// Computes whole idle seconds from two 32-bit tick counts, including tick-counter wrap-around.
    /// </summary>
    /// <param name="nowTickCount">The current tick count from <c>GetTickCount</c>.</param>
    /// <param name="lastInputTickCount">The last input tick count from <c>LASTINPUTINFO.dwTime</c>.</param>
    /// <returns>Elapsed whole seconds, clamped to <see cref="int.MaxValue"/>.</returns>
    internal static int ComputeIdleSeconds(uint nowTickCount, uint lastInputTickCount)
    {
        // dwTime and GetTickCount are 32-bit millisecond counters that wrap about every 49.7 days.
        // Unsigned subtraction keeps the elapsed time correct when the counter wraps.
        uint elapsedMilliseconds = unchecked(nowTickCount - lastInputTickCount);
        ulong elapsedSeconds = elapsedMilliseconds / 1000u;
        return elapsedSeconds > int.MaxValue ? int.MaxValue : (int)elapsedSeconds;
    }

    private static bool TryGetIdleSeconds(out int idleSeconds, out string? failure)
    {
        idleSeconds = 0;
        failure = null;

        var lastInput = new LastInputInfo { CbSize = (uint)Marshal.SizeOf<LastInputInfo>() };
        if (!GetLastInputInfo(ref lastInput))
        {
            failure = $"GetLastInputInfo failed (Win32 error {Marshal.GetLastWin32Error()})";
            return false;
        }

        uint now = GetTickCount();
        idleSeconds = ComputeIdleSeconds(now, lastInput.DwTime);
        return true;
    }

    private static bool TryGetSessionLocked(out bool isSessionLocked, out string? failure)
    {
        isSessionLocked = false;
        failure = null;

        // OpenInputDesktop can fail with access denied while the workstation is locked, which would
        // otherwise make the lock screen look like a detection failure and block auto-sleep. The
        // session lock flag from WTSSessionInfoEx is available to a normal user process and is the
        // primary lock signal (the same source Chromium uses); the input desktop check below still
        // guards against contradictory or transitional states and handles UAC secure desktops.
        bool? wtsLocked = null;
        string? wtsFailure = null;
        if (!TryGetWtsLockState(out bool? reportedLocked, out string? wtsError))
        {
            wtsFailure = wtsError;
        }
        else
        {
            wtsLocked = reportedLocked;
        }

        if (wtsLocked == true)
        {
            isSessionLocked = true;
            return true;
        }

        nint desktop = OpenInputDesktop(0, false, DesktopReadObjects);
        if (desktop == 0)
        {
            // OpenInputDesktop can fail while the workstation is locked and WTS may be unavailable.
            // In that case LogonUI.exe in the current session is the remaining lock signal; a UAC
            // consent prompt still fails closed because the foreground desktop cannot be inspected.
            int error = Marshal.GetLastWin32Error();
            string wtsContext = wtsLocked == false
                ? $"OpenInputDesktop failed (Win32 error {error}) although WTS reported the session unlocked"
                : $"OpenInputDesktop failed (Win32 error {error}), and WTS session lock state was unavailable ({wtsFailure ?? "unknown error"})";
            if (!TryGetSecureDesktopProcesses(out bool consentRunning, out bool logonUiRunning, out string? processFailure))
            {
                failure = $"{wtsContext}; session processes could not be inspected: {processFailure}";
                return false;
            }

            if (consentRunning)
            {
                failure = $"{wtsContext}; a UAC consent prompt (consent.exe) is active on the secure desktop, so the lock state cannot be confirmed";
                return false;
            }

            if (logonUiRunning)
            {
                isSessionLocked = true;
                return true;
            }

            failure = $"{wtsContext}, and neither consent.exe nor LogonUI.exe is running in the current session";
            return false;
        }

        try
        {
            var buffer = new StringBuilder(256);
            if (!GetUserObjectInformation(desktop, UoiName, buffer, (uint)(buffer.Capacity * sizeof(char)), out uint requiredLength))
            {
                failure = $"GetUserObjectInformation(UOI_NAME) failed (Win32 error {Marshal.GetLastWin32Error()}, required length {requiredLength})";
                return false;
            }

            string desktopName = buffer.ToString();
            if (string.IsNullOrEmpty(desktopName))
            {
                failure = "GetUserObjectInformation(UOI_NAME) returned an empty desktop name";
                return false;
            }

            if (string.Equals(desktopName, DefaultDesktopName, StringComparison.OrdinalIgnoreCase))
            {
                return true;
            }

            // A non-default input desktop is not enough to call the session locked: the UAC consent
            // prompt also runs on the Winlogon secure desktop while the user is still at the computer.
            if (!TryGetSecureDesktopProcesses(out bool consentRunning, out bool logonUiRunning, out string? processFailure))
            {
                failure = $"Input desktop is '{desktopName}' instead of '{DefaultDesktopName}', and session processes could not be inspected: {processFailure} (WTS lock state: {FormatWtsLockState(wtsLocked)})";
                return false;
            }

            if (consentRunning)
            {
                // A UAC prompt is running on the secure desktop. The foreground window of the
                // default desktop no longer reflects what the user sees, so fail closed instead
                // of assuming the computer is idle based on stale foreground information.
                failure = "A UAC consent prompt (consent.exe) is active on the secure desktop; foreground fullscreen state cannot be verified";
                return false;
            }

            if (logonUiRunning)
            {
                // Winlogon desktop with LogonUI.exe in the same session confirms the lock or sign-in screen.
                isSessionLocked = true;
                return true;
            }

            failure = $"Input desktop is '{desktopName}' instead of '{DefaultDesktopName}', but neither consent.exe nor LogonUI.exe is running in the current session; lock state cannot be confirmed (WTS lock state: {FormatWtsLockState(wtsLocked)})";
            return false;
        }
        finally
        {
            _ = CloseDesktop(desktop);
        }
    }

    private static string FormatWtsLockState(bool? wtsLocked)
    {
        return wtsLocked switch
        {
            true => "locked",
            false => "unlocked",
            _ => "unavailable",
        };
    }

    /// <summary>
    /// Queries the current session lock state through <c>WTSQuerySessionInformation(WTSSessionInfoEx)</c>.
    /// </summary>
    /// <param name="isLocked"><see langword="true"/> when locked, <see langword="false"/> when unlocked, or <see langword="null"/> when unknown.</param>
    /// <param name="failure">Failure detail when the query could not produce a reliable lock state.</param>
    /// <returns><see langword="true"/> when a reliable lock state was obtained; otherwise <see langword="false"/>.</returns>
    internal static bool TryGetWtsLockState(out bool? isLocked, out string? failure)
    {
        isLocked = null;
        failure = null;

        nint buffer = 0;
        try
        {
            if (!WTSQuerySessionInformation(0, WtsCurrentSession, WtsInfoClassSessionInfoEx, out buffer, out uint bytesReturned))
            {
                failure = $"WTSQuerySessionInformation(WTSSessionInfoEx) failed (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            if (buffer == 0 || bytesReturned < WtsInfoExMinSize)
            {
                failure = $"WTSQuerySessionInformation(WTSSessionInfoEx) returned insufficient data ({bytesReturned} bytes)";
                return false;
            }

            if (!ProcessIdToSessionId(GetCurrentProcessId(), out uint currentSessionId))
            {
                failure = $"ProcessIdToSessionId failed for the current process (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            byte[] raw = new byte[bytesReturned];
            Marshal.Copy(buffer, raw, 0, raw.Length);
            return TryInterpretWtsSessionInfoEx(raw, currentSessionId, out isLocked, out failure);
        }
        finally
        {
            if (buffer != 0)
            {
                WTSFreeMemory(buffer);
            }
        }
    }

    /// <summary>
    /// Interprets the raw <c>WTSINFOEXW</c> buffer returned by <c>WTSQuerySessionInformation(WTSSessionInfoEx)</c>.
    /// </summary>
    /// <param name="buffer">The raw buffer; must be at least <see cref="WtsInfoExMinSize"/> bytes.</param>
    /// <param name="currentSessionId">The current process session ID that the buffer must describe.</param>
    /// <param name="isLocked"><see langword="true"/> when locked, <see langword="false"/> when unlocked, or <see langword="null"/> when unknown.</param>
    /// <param name="failure">Failure detail when the buffer does not describe a reliable lock state.</param>
    /// <returns><see langword="true"/> when a reliable lock state was obtained; otherwise <see langword="false"/>.</returns>
    internal static bool TryInterpretWtsSessionInfoEx(ReadOnlySpan<byte> buffer, uint currentSessionId, out bool? isLocked, out string? failure)
    {
        isLocked = null;
        failure = null;

        if (buffer.Length < WtsInfoExMinSize)
        {
            failure = $"WTSQuerySessionInformation(WTSSessionInfoEx) returned insufficient data ({buffer.Length} bytes)";
            return false;
        }

        uint level = BinaryPrimitives.ReadUInt32LittleEndian(buffer.Slice(0, sizeof(uint)));
        int sessionId = BinaryPrimitives.ReadInt32LittleEndian(buffer.Slice(WtsSessionIdOffset, sizeof(int)));
        int sessionFlags = BinaryPrimitives.ReadInt32LittleEndian(buffer.Slice(WtsSessionFlagsOffset, sizeof(int)));

        if ((uint)sessionId != currentSessionId)
        {
            failure = $"WTSQuerySessionInformation(WTSSessionInfoEx) returned session {sessionId}, expected {currentSessionId}";
            return false;
        }

        isLocked = InterpretWtsSessionFlags(level, sessionFlags);
        if (isLocked is null)
        {
            failure = $"WTSQuerySessionInformation(WTSSessionInfoEx) returned level {level} and unsupported SessionFlags {sessionFlags}";
            return false;
        }

        return true;
    }

    private static bool TryGetSecureDesktopProcesses(out bool consentRunning, out bool logonUiRunning, out string? failure)
    {
        consentRunning = false;
        logonUiRunning = false;
        failure = null;

        if (!ProcessIdToSessionId(GetCurrentProcessId(), out uint currentSessionId))
        {
            failure = $"ProcessIdToSessionId failed for the current process (Win32 error {Marshal.GetLastWin32Error()})";
            return false;
        }

        nint snapshot = CreateToolhelp32Snapshot(Th32CsSnapProcess, 0);
        if (snapshot == -1)
        {
            failure = $"CreateToolhelp32Snapshot failed (Win32 error {Marshal.GetLastWin32Error()})";
            return false;
        }

        try
        {
            var entry = new ProcessEntry32 { DwSize = (uint)Marshal.SizeOf<ProcessEntry32>() };
            if (!Process32First(snapshot, ref entry))
            {
                failure = $"Process32First failed (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            do
            {
                bool isConsent = string.Equals(entry.SzExeFile, ConsentProcessName, StringComparison.OrdinalIgnoreCase);
                bool isLogonUi = string.Equals(entry.SzExeFile, LogonUiProcessName, StringComparison.OrdinalIgnoreCase);
                if (!isConsent && !isLogonUi)
                {
                    continue;
                }

                if (ProcessIdToSessionId(entry.Th32ProcessId, out uint sessionId) && sessionId == currentSessionId)
                {
                    if (isConsent)
                    {
                        consentRunning = true;
                        return true;
                    }

                    logonUiRunning = true;
                }
            }
            while (Process32Next(snapshot, ref entry));

            return true;
        }
        finally
        {
            _ = CloseHandle(snapshot);
        }
    }

    private static bool TryGetForegroundFullscreenApplication(out FullscreenApplication? application, out string? failure)
    {
        application = null;
        failure = null;

        nint window = GetForegroundWindow();
        if (window == 0)
        {
            // Treat a missing foreground window as a probe failure instead of silently assuming idle.
            int error = Marshal.GetLastWin32Error();
            failure = error == 0
                ? "GetForegroundWindow returned no window"
                : $"GetForegroundWindow returned no window (Win32 error {error})";
            return false;
        }

        if (!IsWindowVisible(window) || IsIconic(window) || IsDesktopShellWindow(window))
        {
            return true;
        }

        if (!TryDoesWindowCoverMonitor(window, out bool coversMonitor, out string? geometryFailure))
        {
            failure = geometryFailure;
            return false;
        }

        if (!coversMonitor)
        {
            return true;
        }

        if (!TryGetWindowProcess(window, out string? processName, out uint processId, out string? processFailure))
        {
            failure = processFailure;
            return false;
        }

        if (IsIgnoredForegroundProcess(processName, processId))
        {
            return true;
        }

        application = new FullscreenApplication(processName!, GetWindowTitle(window), processId);
        return true;
    }

    private static bool TryDoesWindowCoverMonitor(nint window, out bool coversMonitor, out string? failure)
    {
        coversMonitor = false;
        failure = null;

        nint previousDpiContext = 0;
        bool dpiContextChanged = false;
        try
        {
            try
            {
                // Query the geometry in a per-monitor DPI aware context so GetWindowRect and
                // GetMonitorInfo both report physical pixels regardless of the host process DPI
                // awareness (the WPF app manifest declares system DPI awareness).
                previousDpiContext = SetThreadDpiAwarenessContext(DpiAwarenessContextPerMonitorAwareV2);
                dpiContextChanged = previousDpiContext != 0;
            }
            catch (EntryPointNotFoundException)
            {
                // Older systems without SetThreadDpiAwarenessContext: both geometry APIs then use
                // the thread's current DPI context, which is still self-consistent.
            }

            if (!GetWindowRect(window, out NativeRect windowRect))
            {
                failure = $"GetWindowRect failed (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            nint monitor = MonitorFromWindow(window, MonitorDefaultToNearest);
            if (monitor == 0)
            {
                failure = $"MonitorFromWindow failed (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            var monitorInfo = new MonitorInfo { CbSize = (uint)Marshal.SizeOf<MonitorInfo>() };
            if (!GetMonitorInfo(monitor, ref monitorInfo))
            {
                failure = $"GetMonitorInfo failed (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            NativeRect monitorRect = monitorInfo.RcMonitor;
            coversMonitor = windowRect.Left <= monitorRect.Left + FullscreenTolerancePixels
                && windowRect.Top <= monitorRect.Top + FullscreenTolerancePixels
                && windowRect.Right >= monitorRect.Right - FullscreenTolerancePixels
                && windowRect.Bottom >= monitorRect.Bottom - FullscreenTolerancePixels;
            return true;
        }
        finally
        {
            if (dpiContextChanged)
            {
                _ = SetThreadDpiAwarenessContext(previousDpiContext);
            }
        }
    }

    private static bool TryGetWindowProcess(nint window, out string? processName, out uint processId, out string? failure)
    {
        processName = null;
        processId = 0;
        failure = null;

        _ = GetWindowThreadProcessId(window, out processId);
        if (processId == 0)
        {
            failure = $"GetWindowThreadProcessId failed (Win32 error {Marshal.GetLastWin32Error()})";
            return false;
        }

        nint processHandle = OpenProcess(ProcessQueryLimitedInformation, false, processId);
        if (processHandle == 0)
        {
            failure = $"OpenProcess failed for foreground window process {processId} (Win32 error {Marshal.GetLastWin32Error()})";
            return false;
        }

        try
        {
            var buffer = new StringBuilder(MaxProcessImagePathLength);
            uint length = (uint)buffer.Capacity;
            if (!QueryFullProcessImageName(processHandle, 0, buffer, ref length))
            {
                failure = $"QueryFullProcessImageName failed for foreground window process {processId} (Win32 error {Marshal.GetLastWin32Error()})";
                return false;
            }

            processName = Path.GetFileNameWithoutExtension(buffer.ToString());
            if (string.IsNullOrEmpty(processName))
            {
                failure = $"Could not determine the image name of foreground window process {processId}";
                processName = null;
                return false;
            }

            return true;
        }
        finally
        {
            _ = CloseHandle(processHandle);
        }
    }

    private static string GetWindowTitle(nint window)
    {
        int length = GetWindowTextLength(window);
        if (length <= 0)
        {
            return string.Empty;
        }

        int capacity = Math.Min(length + 1, MaxWindowTitleLength);
        var buffer = new StringBuilder(capacity);
        int copied = GetWindowText(window, buffer, capacity);
        return copied > 0 ? buffer.ToString() : string.Empty;
    }

    private static bool IsDesktopShellWindow(nint window)
    {
        var buffer = new StringBuilder(64);
        if (GetClassName(window, buffer, buffer.Capacity) <= 0)
        {
            return false;
        }

        // The desktop shell itself (for example after "Show desktop") covers the monitor but is not
        // an application the user is watching or playing.
        return buffer.ToString() switch
        {
            "Progman" or "WorkerW" or "Shell_TrayWnd" or "Shell_SecondaryTrayWnd" => true,
            _ => false,
        };
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool GetLastInputInfo(ref LastInputInfo plii);

    [DllImport("kernel32.dll")]
    private static extern uint GetTickCount();

    [DllImport("user32.dll", SetLastError = true)]
    private static extern nint OpenInputDesktop(uint dwFlags, bool fInherit, uint dwDesiredAccess);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool CloseDesktop(nint hDesktop);

    [DllImport("user32.dll", EntryPoint = "GetUserObjectInformationW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool GetUserObjectInformation(nint hObj, int nIndex, StringBuilder pvInfo, uint nLength, out uint lpnLengthNeeded);

    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(nint hWnd);

    [DllImport("user32.dll")]
    private static extern bool IsIconic(nint hWnd);

    [DllImport("user32.dll", EntryPoint = "GetClassNameW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern int GetClassName(nint hWnd, StringBuilder lpClassName, int nMaxCount);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool GetWindowRect(nint hWnd, out NativeRect lpRect);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern nint MonitorFromWindow(nint hwnd, uint dwFlags);

    [DllImport("user32.dll", EntryPoint = "GetMonitorInfoW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool GetMonitorInfo(nint hMonitor, ref MonitorInfo lpmi);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint hWnd, out uint lpdwProcessId);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern nint OpenProcess(uint dwDesiredAccess, bool bInheritHandle, uint dwProcessId);

    [DllImport("kernel32.dll", EntryPoint = "QueryFullProcessImageNameW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool QueryFullProcessImageName(nint hProcess, uint dwFlags, StringBuilder lpExeName, ref uint lpdwSize);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(nint hObject);

    [DllImport("user32.dll", EntryPoint = "GetWindowTextLengthW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern int GetWindowTextLength(nint hWnd);

    [DllImport("user32.dll", EntryPoint = "GetWindowTextW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern int GetWindowText(nint hWnd, StringBuilder lpString, int nMaxCount);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern nint SetThreadDpiAwarenessContext(nint dpiContext);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern nint CreateToolhelp32Snapshot(uint dwFlags, uint th32ProcessID);

    [DllImport("kernel32.dll", EntryPoint = "Process32FirstW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Process32First(nint hSnapshot, ref ProcessEntry32 lppe);

    [DllImport("kernel32.dll", EntryPoint = "Process32NextW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Process32Next(nint hSnapshot, ref ProcessEntry32 lppe);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool ProcessIdToSessionId(uint dwProcessId, out uint pSessionId);

    [DllImport("kernel32.dll")]
    private static extern uint GetCurrentProcessId();

    [DllImport("wtsapi32.dll", EntryPoint = "WTSQuerySessionInformationW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool WTSQuerySessionInformation(nint hServer, uint sessionId, int wtsInfoClass, out nint ppBuffer, out uint pBytesReturned);

    [DllImport("wtsapi32.dll")]
    private static extern void WTSFreeMemory(nint pMemory);

    [StructLayout(LayoutKind.Sequential)]
    private struct LastInputInfo
    {
        public uint CbSize;
        public uint DwTime;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorInfo
    {
        public uint CbSize;
        public NativeRect RcMonitor;
        public NativeRect RcWork;
        public uint DwFlags;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct ProcessEntry32
    {
        public uint DwSize;
        public uint CntUsage;
        public uint Th32ProcessId;
        public nint Th32DefaultHeapId;
        public uint Th32ModuleId;
        public uint CntThreads;
        public uint Th32ParentProcessId;
        public int PcPriClassBase;
        public uint DwFlags;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
        public string? SzExeFile;
    }
}
