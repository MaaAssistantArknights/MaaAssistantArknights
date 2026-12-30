// <copyright file="FileLockHelper.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using Serilog;

namespace MaaWpfGui.Helper;

/// <summary>
/// 通过 Windows Restart Manager 查询并格式化正在占用指定文件的进程信息。
/// </summary>
internal static class FileLockHelper
{
    private const int ErrorSuccess = 0;
    private const int ErrorMoreData = 234;
    private const int HResultSharingViolation = unchecked((int)0x80070020);
    private const int HResultLockViolation = unchecked((int)0x80070021);
    private const uint ProcessQueryLimitedInformation = 0x1000;
    private const int MaxUiLockingProcesses = 5;

    private static readonly ILogger _logger = Log.ForContext(typeof(FileLockHelper));

    internal readonly record struct LockingProcessInfo(
        int Pid,
        string AppName,
        string ServiceShortName,
        string ImagePath,
        uint AppType);

    internal sealed record FileLockReport(
        string LockedFile,
        IReadOnlyList<string> LockingProcesses);

    /// <summary>
    /// 判断异常链中是否包含明确的共享冲突或文件锁定错误（ERROR_SHARING_VIOLATION / ERROR_LOCK_VIOLATION）。
    /// </summary>
    /// <param name="exception">待检查的异常。</param>
    /// <returns>包含共享冲突或文件锁定错误时返回 <c>true</c>。</returns>
    public static bool IsSharingOrLockViolation(Exception? exception)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            if (current is IOException ioEx &&
                ioEx.HResult is HResultSharingViolation or HResultLockViolation)
            {
                return true;
            }
        }

        return false;
    }

    /// <summary>
    /// 判断异常是否可能由文件占用引起（含共享/锁定冲突及 NTFS 覆盖占用文件时抛出的访问拒绝）。
    /// </summary>
    /// <param name="exception">待检查的异常。</param>
    /// <returns>值得调用 Restart Manager 排查时返回 <c>true</c>。</returns>
    public static bool CanBeFileLockException(Exception? exception)
    {
        if (IsSharingOrLockViolation(exception))
        {
            return true;
        }

        foreach (Exception current in EnumerateExceptions(exception))
        {
            if (current is UnauthorizedAccessException)
            {
                return true;
            }
        }

        return false;
    }

    /// <summary>
    /// 尝试从 .NET 文件 I/O 异常消息中提取现存的文件路径。
    /// </summary>
    /// <param name="exception">异常实例。</param>
    /// <returns>提取到的已存在文件路径；未找到时返回 <c>null</c>。</returns>
    public static string? TryExtractPathFromException(Exception? exception)
    {
        foreach (Exception current in EnumerateExceptions(exception))
        {
            string? path = TryExtractExistingFilePathFromMessage(current.Message);
            if (!string.IsNullOrEmpty(path))
            {
                return path;
            }
        }

        return null;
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

    /// <summary>
    /// 通过 Restart Manager 查询当前占用指定文件的用户态进程，并将完整结果写入日志。
    /// </summary>
    /// <param name="filePath">目标文件路径（不支持目录）。</param>
    /// <returns>占用进程信息列表；无结果或系统不支持时返回空列表。</returns>
    public static IReadOnlyList<LockingProcessInfo> QueryLockingProcesses(string? filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath))
        {
            return [];
        }

        string fullPath;
        try
        {
            fullPath = Path.GetFullPath(filePath);
        }
        catch
        {
            fullPath = filePath;
        }

        uint sessionHandle = 0;
        bool sessionStarted = false;
        try
        {
            // CCH_RM_SESSION_KEY 为 32，加上结尾 '\0' 共需 33 个 WCHAR
            var sessionKey = new char[33];
            int startErr = NativeMethods.RmStartSession(out sessionHandle, 0, sessionKey);
            if (startErr != ErrorSuccess)
            {
                _logger.Warning("RestartManager: RmStartSession failed for {FilePath} (error={ErrorCode})", fullPath, startErr);
                return [];
            }

            sessionStarted = true;

            int regErr = NativeMethods.RmRegisterResources(
                sessionHandle,
                1,
                [fullPath],
                0,
                IntPtr.Zero,
                0,
                null);
            if (regErr != ErrorSuccess)
            {
                _logger.Warning("RestartManager: RmRegisterResources failed for {FilePath} (error={ErrorCode})", fullPath, regErr);
                return [];
            }

            uint needed = 0;
            uint count = 0;
            uint rebootReasons = 0;
            NativeMethods.RM_PROCESS_INFO[]? rawInfos = null;
            int listErr = ErrorSuccess;

            for (int retry = 0; retry < 3; ++retry)
            {
                listErr = NativeMethods.RmGetList(sessionHandle, out needed, ref count, rawInfos, ref rebootReasons);
                if (listErr == ErrorMoreData && needed > 0)
                {
                    rawInfos = new NativeMethods.RM_PROCESS_INFO[needed];
                    count = needed;
                    continue;
                }

                break;
            }

            if (listErr != ErrorSuccess)
            {
                _logger.Warning("RestartManager: RmGetList failed for {FilePath} (error={ErrorCode})", fullPath, listErr);
                return [];
            }

            int selfPid = Environment.ProcessId;
            var results = new List<LockingProcessInfo>();
            var seenPids = new HashSet<int>();

            if (rawInfos is not null)
            {
                for (int i = 0; i < count && i < rawInfos.Length; ++i)
                {
                    NativeMethods.RM_PROCESS_INFO raw = rawInfos[i];
                    int pid = raw.Process.dwProcessId;
                    if (pid <= 0 || pid == selfPid || !seenPids.Add(pid))
                    {
                        continue;
                    }

                    string imagePath = TryGetProcessImagePath(pid, raw.Process.ProcessStartTime);
                    results.Add(new LockingProcessInfo(
                        pid,
                        raw.strAppName ?? string.Empty,
                        raw.strServiceShortName ?? string.Empty,
                        imagePath,
                        raw.ApplicationType));
                }
            }

            if (results.Count == 0)
            {
                _logger.Information("RestartManager: no user-mode process reported locking {FilePath}", fullPath);
                return [];
            }

            _logger.Warning("RestartManager: {Count} process(es) locking {FilePath}", results.Count, fullPath);
            foreach (LockingProcessInfo info in results)
            {
                _logger.Warning(
                    "  - PID={Pid}, App={AppName}, Service={ServiceName}, Type={AppType}, Path={ImagePath}",
                    info.Pid,
                    info.AppName,
                    info.ServiceShortName,
                    info.AppType,
                    string.IsNullOrEmpty(info.ImagePath) ? "<unavailable>" : info.ImagePath);
            }

            return results;
        }
        catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException)
        {
            _logger.Information("RestartManager: rstrtmgr.dll unavailable ({Message})", ex.Message);
            return [];
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "RestartManager: unexpected failure while querying {FilePath}", fullPath);
            return [];
        }
        finally
        {
            if (sessionStarted)
            {
                try
                {
                    NativeMethods.RmEndSession(sessionHandle);
                }
                catch
                {
                    // 清理失败无需中断调用方流程
                }
            }
        }
    }

    /// <summary>
    /// 仅在存在明确软件或进程名称时格式化为 UI 展示文本；无法识别名称时返回 <c>null</c>。
    /// </summary>
    /// <param name="info">Restart Manager 返回的进程信息。</param>
    /// <returns>格式化后的展示文本（含名称与 PID），或 <c>null</c>。</returns>
    public static string? FormatProcessForUi(LockingProcessInfo info)
    {
        if (info.Pid <= 0)
        {
            return null;
        }

        string appName = SanitizeSingleLine(info.AppName);
        string serviceName = SanitizeSingleLine(info.ServiceShortName);
        string exeName = SanitizeSingleLine(Path.GetFileName(info.ImagePath));
        string pidText = info.Pid.ToString();

        if (appName.Length > 0)
        {
            if (exeName.Length > 0)
            {
                string exeStem = StripExeExtension(exeName);
                if (string.Equals(appName, exeName, StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(appName, exeStem, StringComparison.OrdinalIgnoreCase))
                {
                    return $"{exeName} (PID: {pidText})";
                }

                return $"{appName} ({exeName}, PID: {pidText})";
            }

            if (serviceName.Length > 0 && !string.Equals(appName, serviceName, StringComparison.OrdinalIgnoreCase))
            {
                return $"{appName} ({serviceName}, PID: {pidText})";
            }

            return $"{appName} (PID: {pidText})";
        }

        if (exeName.Length > 0)
        {
            return $"{exeName} (PID: {pidText})";
        }

        if (serviceName.Length > 0)
        {
            return $"{serviceName} (PID: {pidText})";
        }

        return null;
    }

    /// <summary>
    /// 依次对候选文件路径调用 Restart Manager，返回首个能得到明确占用软件名称与 PID 的报告。
    /// </summary>
    /// <param name="candidateFiles">候选文件路径列表。</param>
    /// <returns>占用报告；未识别到明确占用软件时返回 <c>null</c>。</returns>
    public static FileLockReport? QueryFileLockReport(params string?[] candidateFiles)
    {
        var seenPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string? candidate in candidateFiles)
        {
            if (string.IsNullOrWhiteSpace(candidate) || !File.Exists(candidate))
            {
                continue;
            }

            string normalized;
            try
            {
                normalized = Path.GetFullPath(candidate);
            }
            catch
            {
                normalized = candidate;
            }

            if (!seenPaths.Add(normalized))
            {
                continue;
            }

            IReadOnlyList<LockingProcessInfo> processes = QueryLockingProcesses(normalized);
            if (processes.Count == 0)
            {
                continue;
            }

            var uiProcesses = new List<string>();
            foreach (LockingProcessInfo process in processes)
            {
                string? formatted = FormatProcessForUi(process);
                if (!string.IsNullOrEmpty(formatted))
                {
                    uiProcesses.Add(formatted);
                    if (uiProcesses.Count >= MaxUiLockingProcesses)
                    {
                        break;
                    }
                }
            }

            if (uiProcesses.Count > 0)
            {
                return new FileLockReport(normalized, uiProcesses);
            }
        }

        return null;
    }

    /// <summary>
    /// 在异常可能由文件占用引起时立即调用 Restart Manager 检查占用进程。
    /// </summary>
    /// <param name="exception">捕获到的异常。</param>
    /// <param name="extraCandidateFiles">调用方已知的候选文件路径（优先于异常文本提取的路径）。</param>
    /// <returns>查到明确占用软件时返回报告，否则返回 <c>null</c>。</returns>
    public static FileLockReport? TryInspectException(Exception? exception, params string?[] extraCandidateFiles)
    {
        if (!CanBeFileLockException(exception))
        {
            return null;
        }

        var candidates = new List<string?>(extraCandidateFiles.Length + 1);
        candidates.AddRange(extraCandidateFiles);
        candidates.Add(TryExtractPathFromException(exception));
        return QueryFileLockReport([.. candidates]);
    }

    /// <summary>
    /// 将安装目录内的路径缩短为相对路径以便 UI 展示；目录外或非标准路径保持原样。
    /// </summary>
    /// <param name="filePath">原始文件路径。</param>
    /// <returns>适合展示的路径文本。</returns>
    public static string FormatDisplayPath(string filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath))
        {
            return string.Empty;
        }

        try
        {
            string normalizedRoot = Path.GetFullPath(PathsHelper.BaseDir)
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
                + Path.DirectorySeparatorChar;
            string normalizedFile = Path.GetFullPath(filePath);
            if (normalizedFile.StartsWith(normalizedRoot, StringComparison.OrdinalIgnoreCase))
            {
                return normalizedFile[normalizedRoot.Length..];
            }
        }
        catch
        {
            // 非标准路径保持原样展示
        }

        return filePath;
    }

    /// <summary>
    /// 将占用进程展示列表格式化为多行项目符号文本。
    /// </summary>
    /// <param name="processes">占用进程展示字符串列表。</param>
    /// <returns>多行文本。</returns>
    public static string FormatProcessBulletList(IReadOnlyList<string> processes)
    {
        return string.Join("\n", processes.Select(static process => $"- {process}"));
    }

    /// <summary>
    /// 将 Restart Manager 查到的文件与占用进程信息按与 MAA.Updater 一致的格式附加到失败原因后。
    /// </summary>
    /// <param name="baseReason">基础英文失败原因。</param>
    /// <param name="report">占用报告；为空时直接返回基础原因。</param>
    /// <returns>附带 LockedFile / LockedBy 行的失败原因文本。</returns>
    public static string EnrichFailureReason(string baseReason, FileLockReport? report)
    {
        if (report is null || report.LockingProcesses.Count == 0)
        {
            return baseReason;
        }

        var sb = new StringBuilder(baseReason);
        sb.Append("\nLockedFile: ").Append(SanitizeSingleLine(report.LockedFile));
        foreach (string process in report.LockingProcesses)
        {
            sb.Append("\nLockedBy: ").Append(SanitizeSingleLine(process));
        }

        return sb.ToString();
    }

    private static string? TryExtractExistingFilePathFromMessage(string? message)
    {
        if (string.IsNullOrWhiteSpace(message))
        {
            return null;
        }

        foreach (char quote in new[] { '\'', '"' })
        {
            int pos = 0;
            while (pos < message.Length)
            {
                int start = message.IndexOf(quote, pos);
                if (start < 0)
                {
                    break;
                }

                int end = message.IndexOf(quote, start + 1);
                if (end < 0)
                {
                    break;
                }

                string candidate = message[(start + 1)..end].Trim();
                pos = end + 1;

                if (candidate.Length >= 3 &&
                    (candidate.Contains(Path.DirectorySeparatorChar) || candidate.Contains(Path.AltDirectorySeparatorChar)) &&
                    File.Exists(candidate))
                {
                    return candidate;
                }
            }
        }

        return null;
    }

    /// <summary>
    /// 查询进程的程序路径，MAA 未以管理员权限运行时也能查询以管理员权限运行的进程。
    /// </summary>
    /// <param name="pid">进程 ID。</param>
    /// <returns>程序的完整路径；查询失败时为空字符串。</returns>
    public static string GetProcessImagePath(int pid) => TryGetProcessImagePath(pid, default);

    private static string TryGetProcessImagePath(int pid, NativeMethods.FILETIME expectedStartTime)
    {
        nint hProcess = NativeMethods.OpenProcess(ProcessQueryLimitedInformation, false, (uint)pid);
        if (hProcess == 0)
        {
            return string.Empty;
        }

        try
        {
            bool hasExpectedStartTime = expectedStartTime.dwLowDateTime != 0 || expectedStartTime.dwHighDateTime != 0;
            if (hasExpectedStartTime)
            {
                if (!NativeMethods.GetProcessTimes(hProcess, out NativeMethods.FILETIME createTime, out _, out _, out _) ||
                    createTime.dwLowDateTime != expectedStartTime.dwLowDateTime ||
                    createTime.dwHighDateTime != expectedStartTime.dwHighDateTime)
                {
                    return string.Empty;
                }
            }

            var buffer = new StringBuilder(1024);
            uint size = (uint)buffer.Capacity;
            if (NativeMethods.QueryFullProcessImageName(hProcess, 0, buffer, ref size))
            {
                return buffer.ToString(0, (int)size);
            }

            return string.Empty;
        }
        finally
        {
            NativeMethods.CloseHandle(hProcess);
        }
    }

    private static string SanitizeSingleLine(string? text)
    {
        if (string.IsNullOrWhiteSpace(text))
        {
            return string.Empty;
        }

        return text.Replace('\r', ' ').Replace('\n', ' ').Trim();
    }

    private static string StripExeExtension(string name)
    {
        return name.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) && name.Length > 4
            ? name[..^4]
            : name;
    }

    private static class NativeMethods
    {
        [StructLayout(LayoutKind.Sequential)]
        internal struct FILETIME
        {
            public uint dwLowDateTime;
            public uint dwHighDateTime;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct RM_UNIQUE_PROCESS
        {
            public int dwProcessId;
            public FILETIME ProcessStartTime;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        internal struct RM_PROCESS_INFO
        {
            public RM_UNIQUE_PROCESS Process;

            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
            public string strAppName;

            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
            public string strServiceShortName;

            public uint ApplicationType;
            public uint AppStatus;
            public uint TSSessionId;

            [MarshalAs(UnmanagedType.Bool)]
            public bool bRestartable;
        }

        [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
        internal static extern int RmStartSession(out uint pSessionHandle, int dwSessionFlags, [Out] char[] strSessionKey);

        [DllImport("rstrtmgr.dll")]
        internal static extern int RmEndSession(uint pSessionHandle);

        [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
        internal static extern int RmRegisterResources(
            uint pSessionHandle,
            uint nFiles,
            string[] rgsFilenames,
            uint nApplications,
            IntPtr rgApplications,
            uint nServices,
            string[]? rgsServiceNames);

        [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
        internal static extern int RmGetList(
            uint dwSessionHandle,
            out uint pnProcInfoNeeded,
            ref uint pnProcInfo,
            [In, Out] RM_PROCESS_INFO[]? rgAffectedApps,
            ref uint lpdwRebootReasons);

        [DllImport("kernel32.dll", SetLastError = true)]
        internal static extern nint OpenProcess(uint dwDesiredAccess, [MarshalAs(UnmanagedType.Bool)] bool bInheritHandle, uint dwProcessId);

        [DllImport("kernel32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        internal static extern bool GetProcessTimes(
            nint hProcess,
            out FILETIME lpCreationTime,
            out FILETIME lpExitTime,
            out FILETIME lpKernelTime,
            out FILETIME lpUserTime);

        [DllImport("kernel32.dll", EntryPoint = "QueryFullProcessImageNameW", CharSet = CharSet.Unicode, SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        internal static extern bool QueryFullProcessImageName(
            nint hProcess,
            uint dwFlags,
            StringBuilder lpExeName,
            ref uint lpdwSize);

        [DllImport("kernel32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        internal static extern bool CloseHandle(nint hObject);
    }
}
