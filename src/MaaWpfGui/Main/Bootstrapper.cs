// <copyright file="Bootstrapper.cs" company="MaaAssistantArknights">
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
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using GlobalHotKey;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Properties;
using MaaWpfGui.Services;
using MaaWpfGui.Services.HotKeys;
using MaaWpfGui.Services.Managers;
using MaaWpfGui.Services.Notification;
using MaaWpfGui.Services.RemoteControl;
using MaaWpfGui.Services.Web;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.Settings;
using MaaWpfGui.Views.Dialogs;
using MaaWpfGui.WineCompat;
using Microsoft.Win32;
using Serilog;
using Serilog.Core;
using Serilog.Events;
using Stylet;
using StyletIoC;

namespace MaaWpfGui.Main;

/// <summary>
/// The bootstrapper.
/// </summary>
public class Bootstrapper : Bootstrapper<RootViewModel>
{
    private static ILogger _logger = Logger.None;

    private static Mutex _mutex;
    private static bool _hasMutex;
    private static EventWaitHandle _instanceActivationEvent;
    private static CancellationTokenSource _instanceActivationListenerCancellation;
    private static EventWaitHandle _instanceKeepAwakeEvent;
    private static CancellationTokenSource _instanceKeepAwakeListenerCancellation;
    private static MemoryMappedFile _keepAwakeDataFile;
    private static MemoryMappedViewAccessor _keepAwakeDataView;
    private static string _pendingUpdatePreApplyWarningReason;

    private static string KeepAwakeDataName => "MAA_KEEPAWAKEDATA_" + InstanceKey;

    public static readonly string UiLogFile = Path.Combine(PathsHelper.DebugDir, "gui.log");
    public static readonly string UiLogBakFile = Path.Combine(PathsHelper.DebugDir, "gui.bak.log");
    public static readonly string UiLogTmpFile = Path.Combine(PathsHelper.DebugDir, "gui.tmp.log");
    public static readonly string CoreLogFile = Path.Combine(PathsHelper.DebugDir, "asst.log");
    public static readonly string CoreLogBakFile = Path.Combine(PathsHelper.DebugDir, "asst.bak.log");

    [DllImport("kernel32.dll", CharSet = CharSet.Auto, SetLastError = true)]
    private static extern IntPtr LoadLibrary(string dllName);

    [DllImport("kernel32.dll", CharSet = CharSet.Auto)]
    private static extern bool FreeLibrary(IntPtr hModule);

    private static List<string> UnknownDllDetected()
    {
        try
        {
            // 属于 MAA 的 DLL 列表
            // 因为经常有人把 MAA 和别的东西解压到一起然后发生 DLL 劫持然后报错，遂检测
            var maaDlls = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "hostfxr.dll",
                "hostpolicy.dll",
                "libloader.dll",

                "DirectML.dll",
                "fastdeploy_ppocr_maa.dll",
                "MaaCore.dll",
                "onnxruntime_maa.dll",
                "opencv_world4_maa.dll",

                // Dawn（WebGPU 推理后端）的 D3D12 后端运行时加载的 DXC shader 编译器
                "dxcompiler.dll",
                "dxil.dll",

                // NetBeauty 关闭 patch（loader 模式）时 .NET 运行时核心件保留在安装目录根下
                "clrjit.dll",
                "coreclr.dll",
                "PresentationFramework.dll",
                "System.Collections.dll",
                "System.IO.FileSystem.dll",
                "System.IO.Packaging.dll",
                "System.Memory.dll",
                "System.Private.CoreLib.dll",
                "System.Runtime.dll",
                "System.Runtime.Extensions.dll",
                "System.Runtime.InteropServices.dll",
                "System.Runtime.InteropServices.RuntimeInformation.dll",
                "System.Runtime.Loader.dll",
                "System.Xaml.dll",
                "WindowsBase.dll",
            };

            var currentDirectory = AppDomain.CurrentDomain.BaseDirectory;

            var dllFiles = Directory.GetFiles(currentDirectory, "*.dll");

            return [.. dllFiles
                .Select(Path.GetFileName)
                .Where(fileName => !maaDlls.Contains(fileName) && !fileName.Contains("maa", StringComparison.OrdinalIgnoreCase))];
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to scan unknown DLLs in application directory");
            return [];
        }
    }

    private static bool IsVCppInstalled()
    {
        IntPtr handle = IntPtr.Zero;
        try
        {
            handle = LoadLibrary("MaaCore.dll");
            if (handle == IntPtr.Zero)
            {
                _logger.Warning("Failed to load MaaCore.dll during VC++ runtime check (Win32Error={Win32Error})", Marshal.GetLastWin32Error());
            }

            // 如果句柄非空，说明 DLL 存在且可加载
            return handle != IntPtr.Zero;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Exception occurred while checking VC++ runtime via LoadLibrary(MaaCore.dll)");
            return false;
        }
        finally
        {
            if (handle != IntPtr.Zero)
            {
                FreeLibrary(handle); // 释放 DLL 句柄
            }
        }
    }

    public static bool IsWritable(string path)
    {
        try
        {
            string testFile = Path.Combine(path, "write_test.tmp");
            File.WriteAllText(testFile, "test");
            File.Delete(testFile);
            return true;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Directory writability check failed for {Path}", path);
            return false;
        }
    }

    private static readonly Environment.SpecialFolder[] _unsupportedInstallLocationSpecialFolders =
    {
        Environment.SpecialFolder.CommonApplicationData,
        Environment.SpecialFolder.ApplicationData,
        Environment.SpecialFolder.LocalApplicationData,
        Environment.SpecialFolder.CommonProgramFiles,
        Environment.SpecialFolder.CommonProgramFilesX86,
        Environment.SpecialFolder.ProgramFiles,
        Environment.SpecialFolder.ProgramFilesX86,
        Environment.SpecialFolder.UserProfile,
        Environment.SpecialFolder.Windows,
    };

    private static bool TryGetUnsupportedInstallLocation(out string matchedLocation)
    {
        matchedLocation = string.Empty;

        try
        {
            string currentPath = NormalizeDirectoryPath(AppDomain.CurrentDomain.BaseDirectory);
            if (IsDriveRootDirectory(currentPath))
            {
                matchedLocation = currentPath;
                return true;
            }

            if (TryGetTempInstallLocation(currentPath, out matchedLocation))
            {
                return true;
            }

            foreach (string unsupportedLocation in GetUnsupportedInstallLocationPaths())
            {
                if (string.Equals(currentPath, unsupportedLocation, StringComparison.OrdinalIgnoreCase))
                {
                    matchedLocation = unsupportedLocation;
                    return true;
                }
            }

            return false;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to evaluate unsupported install location");
            return false;
        }
    }

    private static bool TryGetTempInstallLocation(string currentPath, out string matchedLocation)
    {
        matchedLocation = string.Empty;

        foreach (string tempPath in GetTempDirectoryPaths())
        {
            if (IsPathUnderDirectory(currentPath, tempPath))
            {
                matchedLocation = tempPath;
                return true;
            }
        }

        string currentDirectoryName = Path.GetFileName(currentPath);
        if (IsTempLikeDirectoryName(currentDirectoryName))
        {
            matchedLocation = currentPath;
            return true;
        }

        DirectoryInfo parent = Directory.GetParent(currentPath);
        if (parent != null && IsTempLikeDirectoryName(parent.Name))
        {
            matchedLocation = NormalizeDirectoryPath(parent.FullName);
            return true;
        }

        return false;
    }

    private static bool IsTempLikeDirectoryName(string directoryName)
    {
        return !string.IsNullOrWhiteSpace(directoryName)
            && (directoryName.StartsWith("temp", StringComparison.OrdinalIgnoreCase)
                || directoryName.StartsWith("tmp", StringComparison.OrdinalIgnoreCase));
    }

    private static HashSet<string> GetTempDirectoryPaths()
    {
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        AddCandidateDirectoryPath(paths, Path.GetTempPath());

        string[] envVars = ["TEMP", "TMP", "TMPDIR"];
        foreach (string envVar in envVars)
        {
            AddCandidateDirectoryPath(paths, Environment.GetEnvironmentVariable(envVar) ?? string.Empty);
        }

        return paths;
    }

    private static HashSet<string> GetUnsupportedInstallLocationPaths()
    {
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (Environment.SpecialFolder specialFolder in _unsupportedInstallLocationSpecialFolders)
        {
            AddCandidateDirectoryPath(paths, Environment.GetFolderPath(specialFolder));
        }

        string commonDocumentsPath = Environment.GetFolderPath(Environment.SpecialFolder.CommonDocuments);
        string publicUserPath = Directory.GetParent(NormalizeDirectoryPath(commonDocumentsPath))?.FullName ?? string.Empty;
        AddCandidateDirectoryPath(paths, publicUserPath);

        string windowsPath = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        AddCandidateDirectoryPath(paths, Path.Combine(windowsPath, "System32", "Drivers", "DriverData"));

        return paths;
    }

    private static void AddCandidateDirectoryPath(HashSet<string> paths, string path)
    {
        if (string.IsNullOrWhiteSpace(path))
        {
            return;
        }

        try
        {
            paths.Add(NormalizeDirectoryPath(path));
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to normalize candidate directory path {Path}", path);
        }
    }

    private static string NormalizeDirectoryPath(string path)
    {
        return Path.GetFullPath(path).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
    }

    private static bool IsDriveRootDirectory(string currentPath)
    {
        string rootPath = Path.GetPathRoot(currentPath)?.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        return !string.IsNullOrEmpty(rootPath)
            && rootPath.Length == 2
            && rootPath[1] == ':'
            && string.Equals(currentPath, rootPath, StringComparison.OrdinalIgnoreCase);
    }

    private static bool IsPathUnderDirectory(string currentPath, string parentPath)
    {
        return EnsureTrailingSeparator(currentPath)
            .StartsWith(EnsureTrailingSeparator(parentPath), StringComparison.OrdinalIgnoreCase);
    }

    private static string EnsureTrailingSeparator(string path)
    {
        return path.Length > 0 && (path[^1] == Path.DirectorySeparatorChar || path[^1] == Path.AltDirectorySeparatorChar)
            ? path
            : path + Path.DirectorySeparatorChar;
    }

    public static void ParseCrashLog()
    {
        var crashFile = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "crash.log");
        if (!File.Exists(crashFile))
        {
            return;
        }

        try
        {
            var localAppData = Environment.GetEnvironmentVariable("LocalAppData");
            if (localAppData is not null && Directory.Exists($"{localAppData}/CrashDumps"))
            {
                var crashDumpsSource = Path.Combine(localAppData, "CrashDumps");
                var dumpDir = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "debug", "dumps");
                if (Directory.Exists(dumpDir))
                {
                    Directory.Delete(dumpDir, true);
                }
                Directory.CreateDirectory(dumpDir);

                var time = File.GetLastWriteTime(crashFile);
                bool foundDump = false;
                foreach (var file in new DirectoryInfo(crashDumpsSource).EnumerateFiles("MAA.exe.*.dmp"))
                {
                    if (file.LastWriteTime >= time.AddMinutes(-10) && file.LastWriteTime <= time.AddMinutes(10))
                    {
                        _logger.Information("Found crash dump file: {CrashDumpFile}", file.FullName);
                        File.Copy(file.FullName, Path.Combine(dumpDir, file.Name), true);
                        foundDump = true;
                    }
                }
                if (foundDump)
                {
                    _logger.Information("Crash dumps are copied to {DumpDir}", dumpDir);
                }
            }
            else
            {
                _logger.Information("%LocalAppData%/CrashDumps not found");
            }

            string[] lines = File.ReadAllLines(crashFile, Encoding.UTF8);

            StringBuilder message = new StringBuilder();
            string currentReason = null;
            string currentDetail = null;

            foreach (var line in lines)
            {
                if (line.StartsWith("Reason: "))
                {
                    currentReason = line[7..].Trim();
                }
                else if (line.StartsWith("Detail: "))
                {
                    currentDetail = line[8..].Trim();
                }
                else if (line.StartsWith("==================="))
                {
                    if (!string.IsNullOrEmpty(currentReason))
                    {
                        message.AppendLine($"Reason: {currentReason}");
                        if (!string.IsNullOrEmpty(currentDetail))
                        {
                            message.AppendLine($"Detail: {currentDetail}");
                        }

                        message.AppendLine();
                    }

                    currentReason = null;
                    currentDetail = null;
                }
            }

            if (message.Length > 0)
            {
                message.AppendLine(LocalizationHelper.GetString("Error.CrashMessage.Header"));
                message.AppendLine();
                message.AppendLine(LocalizationHelper.GetString("Error.CrashMessage.OpenLog"));
                message.AppendLine(LocalizationHelper.GetString("Error.CrashMessage.GenerateReport"));
                message.AppendLine();
                message.AppendLine(LocalizationHelper.GetString("Error.CrashMessage.Help.Tip"));

                _logger.Warning(message.ToString());

                MessageBoxHelper.Show(
                    message.ToString(),
                    LocalizationHelper.GetString("Error.CrashDialog.Title"),
                    MessageBoxButton.OK,
                    MessageBoxImage.Error);
            }

            try
            {
                File.Delete(crashFile);
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to delete crash log file {CrashFile}", crashFile);
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to parse crash log {CrashFile}", crashFile);
        }
    }

    /// <inheritdoc/>
    /// <remarks>初始化些啥自己加。</remarks>
    protected override void OnStart()
    {
        // 相对路径启动参数须按启动时的工作目录解析，先于下面的 SetCurrentDirectory 记录
        string launchDir = Environment.CurrentDirectory;
        Directory.SetCurrentDirectory(AppContext.BaseDirectory);
        if (!Directory.Exists("debug"))
        {
            Directory.CreateDirectory("debug");
        }

        var args = Environment.GetCommandLineArgs();
        InitializeLogger(args);
        RegisterGlobalExceptionHandlers();
        ConfigureWineEnvironment();

        ParseEarlyLaunchArgs(args, launchDir);

        ConfigurationHelper.Load();
        LocalizationHelper.Load();

        // 单实例门禁先于一切会改动安装状态的启动逻辑（待更新包应用、更新结果消费、配置迁移）：
        // 常驻实例持有互斥锁期间，第二实例须在此处退让唤醒，不得在拿锁前进更新流程
        if (!HandleMultipleInstances())
        {
            FlushLogAndExit();
            return;
        }

        _hasMutex = true;

        ConsumeDelegatedUpdateResult();

        if (!VerifyInstallLocation() || !TryApplyPendingUpdatePackage())
        {
            return;
        }

        ConfigConverter.ConvertConfig();
        ETagCache.Load();

        ApplyDemoModeConfigOverrides();

        if (ConfigFactory.Root.Gui.Performance.IgnoreBadModulesAndUseSoftwareRendering)
        {
            RenderOptions.ProcessRenderMode = RenderMode.SoftwareOnly;
            _logger.Information("Using software rendering mode due to user preference (bad modules detected)");
        }

        if (!VerifyStartupEnvironment())
        {
            return;
        }

        if (!IsWritable(PathsHelper.BaseDir))
        {
            Task.Run(() => MessageBoxHelper.Show(LocalizationHelper.GetString("Boot.SoftwareLocationWarning"), LocalizationHelper.GetString("Common.Error"), MessageBoxButton.OK, MessageBoxImage.Error));
        }

        Task.Run(ParseCrashLog);

        base.OnStart();

        // --config <配置名>：启动时切换到指定配置（Config 内部会重启进程）
        if (ParseArgs(args, "--config").TryGetValue("--config", out string configArgs))
        {
            Config(configArgs);
        }
    }

    /// <summary>
    /// 解析启动早期即生效的命令行参数：跳过自动运行或最小化、keep-awake、skip-core-init 与 demo 截图模式。
    /// </summary>
    /// <param name="args">命令行参数。</param>
    /// <param name="launchDir">启动时的工作目录，相对路径参数按此解析。</param>
    private static void ParseEarlyLaunchArgs(string[] args, string launchDir)
    {
        // 尽早解析 skip 参数：pending 更新早退重启需要原样转发
        ShouldSkipStartupMinimize = args.Any(arg => string.Equals(arg, SkipStartupMinimizeArg, StringComparison.OrdinalIgnoreCase));
        _skipStartupAutoRun = args.Any(arg => string.Equals(arg, SkipStartupAutoRunArg, StringComparison.OrdinalIgnoreCase));
        if (_skipStartupAutoRun)
        {
            _logger.Information("Startup auto-run will be skipped due to {Arg}", SkipStartupAutoRunArg);
        }

        // 定时唤醒拉起：无人值守唤醒默认 2 分钟会被系统的无人值守睡眠超时送回睡眠，
        // 须保持唤醒一段时间撑过该窗口；之后任务运行期间是否阻止睡眠由运行设置决定
        if (args.Any(arg => string.Equals(arg, KeepAwakeArg, StringComparison.OrdinalIgnoreCase)))
        {
            var keepAwakeArgs = ParseArgs(args, KeepAwakeArg);
            int keepAwakeMinutes = keepAwakeArgs.TryGetValue(KeepAwakeArg, out string keepAwakeValue)
                && int.TryParse(keepAwakeValue, out int parsedMinutes) && parsedMinutes > 0
                ? parsedMinutes
                : DefaultKeepAwakeMinutes;
            _logger.Information("Keeping system awake for {Minutes} minutes due to {Arg}", keepAwakeMinutes, KeepAwakeArg);
            SleepManagement.KeepAwakeFor(TimeSpan.FromMinutes(keepAwakeMinutes));
        }

        // 尽早解析预览参数：AsstProxy 等构造期即需据此跳过全部 native 调用
        _skipCoreInit = args.Any(arg => string.Equals(arg, SkipCoreInitArg, StringComparison.OrdinalIgnoreCase));
        if (_skipCoreInit)
        {
            _logger.Information("Core init will be skipped due to {Arg}, UI preview mode", SkipCoreInitArg);
        }

        // 解析 README 截图演示模式参数
        var demoArgs = ParseArgs(args, DemoDataArg, ShotsDirArg);
        if (demoArgs.TryGetValue(DemoDataArg, out string demoDataPath))
        {
            if (demoDataPath.StartsWith("--", StringComparison.Ordinal))
            {
                // --demo 后紧跟另一个 flag 时 ParseArgs 会把该 flag 吞作值，按未启用处理
                _logger.Warning("{Arg} value looks like another flag ({Value}); demo shot mode is not enabled", DemoDataArg, demoDataPath);
            }
            else
            {
                _isDemoMode = true;
                _demoDataPath = Path.GetFullPath(demoDataPath, launchDir);
                _shotsOutputDir = demoArgs.TryGetValue(ShotsDirArg, out string shotsDir)
                    ? Path.GetFullPath(shotsDir, launchDir)
                    : launchDir;
                _logger.Information("Demo shot mode enabled, data: {DemoDataPath}, shots dir: {ShotsOutputDir}", _demoDataPath, _shotsOutputDir);
            }
        }
        else if (args.Any(arg => string.Equals(arg, DemoDataArg, StringComparison.OrdinalIgnoreCase)))
        {
            // --demo 位于末位无值，或大小写不符（ParseArgs 的 flag 匹配区分大小写）
            _logger.Warning("{Arg} present but not recognized (flags are case-sensitive) or has no value; demo shot mode is not enabled", DemoDataArg);
        }
    }

    /// <summary>
    /// Gets the MAA build environment: <c>Debug</c> only when MAA_ENVIRONMENT=Debug, otherwise <c>Production</c>.
    /// </summary>
    private static string MaaEnv => Environment.GetEnvironmentVariable("MAA_ENVIRONMENT") == "Debug"
        ? "Debug"
        : "Production";

    /// <summary>
    /// Gets a value indicating whether the running directory is a CMake build output folder
    /// (Debug/Release/RelWithDebInfo), where DLLs are unpacked and unknown-DLL detection is skipped.
    /// </summary>
    private static bool IsBuildOutputFolder
    {
        get {
            var folderName = Path.GetFileName(PathsHelper.BaseDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
            return string.Equals(folderName, "Release", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(folderName, "Debug", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(folderName, "RelWithDebInfo", StringComparison.OrdinalIgnoreCase);
        }
    }

    /// <summary>
    /// 建立全局日志器并输出启动横幅（版本、环境、命令行、管理员与 Wine 探测）。
    /// </summary>
    /// <param name="args">命令行参数，用于横幅记录。</param>
    private static void InitializeLogger(string[] args)
    {
        if (File.Exists(UiLogFile) && new FileInfo(UiLogFile).Length > 4 * 1024 * 1024)
        {
            try
            {
                // 先腾开 gui.log 再动 bak：日志句柄被另一实例持有时在此步失败，bak 完好，下次启动再滚动；
                // overwrite 覆盖上次滚动中途退出残留的 tmp
                File.Move(UiLogFile, UiLogTmpFile, overwrite: true);
                File.Delete(UiLogBakFile);
                File.Move(UiLogTmpFile, UiLogBakFile);
            }
            catch (Exception)
            {
                // 滚动失败（多实例占用、权限等）不挡启动，append 现有 gui.log 继续；此时 logger 未建，无法记日志
            }
        }

        // Bootstrap serilog
        var loggerConfiguration = new LoggerConfiguration()
            .WriteTo.Debug(outputTemplate: "[{Timestamp:HH:mm:ss}][{Level:u3}]{ClassName} <{ThreadId}> {Message:lj}{NewLine}{Exception}")
            .WriteTo.File(
                UiLogFile,
                outputTemplate: "[{Timestamp:yyyy-MM-dd HH:mm:ss.fff}][{Level:u3}]{ClassName} <{ThreadId}> {Message:lj}{NewLine}{Exception}")
            .Enrich.With<ClassNameEnricher>()
            .Enrich.FromLogContext()
            .Enrich.WithThreadId()
            .Enrich.WithThreadName();

        var uiVersion = Assembly.GetExecutingAssembly().GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion.Split('+')[0] ?? "0.0.1";
        uiVersion = uiVersion == "0.0.1" ? "DEBUG_VERSION" : uiVersion;
        var builtDate = Assembly.GetExecutingAssembly().GetCustomAttribute<BuildDateTimeAttribute>()?.BuildTime.ToLocalTime() ?? DateTimeOffset.MinValue;
        var withDebugFile = File.Exists("DEBUG") || File.Exists("DEBUG.txt");
        loggerConfiguration = (MaaEnv == "Debug" || withDebugFile)
            ? loggerConfiguration.MinimumLevel.Verbose()
            : loggerConfiguration.MinimumLevel.Information();

        Log.Logger = loggerConfiguration.CreateLogger();
        _logger = Log.Logger.ForContext<Bootstrapper>();
        _logger.Information("===================================");
        _logger.Information("MaaAssistantArknights GUI started");
        _logger.Information("Version {UiVersion}", uiVersion);
        _logger.Information("Built at {BuiltDate:O}", builtDate);
        _logger.Information("Maa ENV: {MaaEnv}", MaaEnv);
        _logger.Information("Command Line: {Join}", string.Join(' ', args));
        _logger.Information("User Dir {BaseDirectory}", PathsHelper.BaseDir);
        if (withDebugFile)
        {
            _logger.Information("Start with DEBUG file");
        }

        if (IsAdministratorWithUac())
        {
            _logger.Information("Run as Administrator");
        }

        _logger.Information("===================================");
    }

    /// <summary>
    /// Wine 环境探测与渲染设置：软件渲染 + 桥接可用性日志。
    /// </summary>
    private static void ConfigureWineEnvironment()
    {
        if (!WineRuntimeInformation.IsRunningUnderWine)
        {
            return;
        }

        _logger.Information("Running under Wine {WineVersion} on {HostSystemName}", WineRuntimeInformation.WineVersion, WineRuntimeInformation.HostSystemName);
        RenderOptions.ProcessRenderMode = RenderMode.SoftwareOnly;
        _logger.Information("MaaWineBridge status: {WineBridgeAvailability}", MaaWineBridge.Availability);
        _logger.Information("MaaDesktopIntegration available: {Available}", MaaDesktopIntegration.Available);
    }

    /// <summary>
    /// 消费上次委托外部 updater 的结果标志（成功仅记日志，失败置资源损坏标志并放行启动）。
    /// </summary>
    private static void ConsumeDelegatedUpdateResult()
    {
        if (PendingUpdateApplier.TryConsumeDelegatedUpdateSuccess())
        {
            _logger.Information("Delegated pending update completed successfully");
        }

        if (PendingUpdateApplier.TryReadDelegatedUpdateFailure(out string delegatedUpdateFailureReason))
        {
            // 上次委托更新失败：标志文件保留供后续启动检测，此处仅置资源损坏标志并放行启动，
            // 修复弹窗须等主窗口显示后（AsstProxy.Init）再弹，避免成为唯一窗口导致进程意外退出
            _logger.Error("Delegated pending update failed. Reason: {Reason}", delegatedUpdateFailureReason);
            MarkResourceBroken();
        }
    }

    /// <summary>
    /// 检查安装位置是否受支持。
    /// </summary>
    /// <returns>是否继续启动；false 时已弹窗并请求退出。</returns>
    private static bool VerifyInstallLocation()
    {
        if (!TryGetUnsupportedInstallLocation(out string unsupportedLocation))
        {
            return true;
        }

        string currentBaseDirectory = NormalizeDirectoryPath(AppDomain.CurrentDomain.BaseDirectory);
        _logger.Error(
            "Blocked startup from unsupported install location: currentPath={CurrentPath}, matchedLocation={MatchedLocation}",
            currentBaseDirectory,
            unsupportedLocation);
        MessageBoxHelper.Show(
            LocalizationHelper.GetStringFormat("Boot.UnsupportedInstallLocationError", currentBaseDirectory, unsupportedLocation),
            LocalizationHelper.GetString("Common.Error"),
            MessageBoxButton.OK,
            MessageBoxImage.Error);
        FlushLogAndExit();
        return false;
    }

    /// <summary>
    /// 应用待处理的更新包：委托外部 updater 或进程内应用，成功后早退重启。
    /// </summary>
    /// <returns>是否继续启动；false 时已请求退出或已触发重启。</returns>
    private static bool TryApplyPendingUpdatePackage()
    {
        if (!PendingUpdateApplier.HasPendingUpdatePackage())
        {
            return true;
        }

        _logger.Information("Pending update package detected, applying before full startup");
        var pendingUpdateResult = PendingUpdateApplier.TryApplyPendingUpdatePackage();
        if (pendingUpdateResult.Delegated)
        {
            _logger.Information("Pending update package handed off to external updater, exiting current process");
            FlushLogAndExit();
            return false;
        }

        if (pendingUpdateResult.Succeeded)
        {
            RestartAfterPendingUpdateEarly();
            return false;
        }

        if (pendingUpdateResult.Status == PendingUpdateApplyResult.StatusKind.MissingUpdaterExecutable)
        {
            _logger.Error("Pending update package could not be delegated because MAA.Updater.exe is missing. Reason: {Reason}", pendingUpdateResult.FailureReason);
            ShowPendingUpdateMissingUpdaterDialog();
            FlushLogAndExit();
            return false;
        }

        if (pendingUpdateResult.RequiresManualRecovery)
        {
            // 进程内应用失败且安装已变动：写入失败标志持久化，与委托更新失败共用
            // 主窗口显示后的修复弹窗路径，此处不退出
            _logger.Error("Pending update package left the installation in an incomplete state. Reason: {Reason}", pendingUpdateResult.FailureReason);
            PendingUpdateApplier.MarkDelegatedUpdateFailure(pendingUpdateResult.FailureReason ?? string.Empty);
            MarkResourceBroken();
        }
        else if (pendingUpdateResult.Status == PendingUpdateApplyResult.StatusKind.Failed &&
                 PendingUpdateApplier.HasFileLockDetails(pendingUpdateResult.FailureReason))
        {
            // 安装尚未改动但明确因文件被其他进程占用导致本次更新中止：延后至主窗口显示后提示具体占用软件
            _pendingUpdatePreApplyWarningReason = pendingUpdateResult.FailureReason;
        }

        _logger.Warning("Pending update package could not be applied, continuing with normal startup");
        return true;
    }

    /// <summary>
    /// 演示模式（README 截图）的配置整形。
    /// </summary>
    private static void ApplyDemoModeConfigOverrides()
    {
        if (!IsDemoMode)
        {
            return;
        }

        // 演示模式不落盘任何配置（ConfigFactory 保存链整体拦截），窗口位置由 DemoShotService
        // 统一归位；客户端类型固定为官服（与演示数据 zh-cn 组一致），使 Core 资源加载与启动时的
        // 关卡/活动解析都基于国服资源，不受运行目录遗留的外服配置影响；
        // 置空自定义背景路径并关闭莫奈取色，截图不携带运行目录遗留的背景图与取色主题；
        // 设置指引按已完成处理，避免全新配置首次启动时向导覆盖任务页截图。
        // 必须在 ConvertConfig 之后执行，否则未迁移旧配置的转换结果会覆盖这里的设置
        ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ClientType = MaaWpfGui.Constants.Enums.ClientType.Official;
        ConfigFactory.Root.Gui.Background.ImagePath = string.Empty;
        ConfigFactory.Root.Gui.Background.InteractiveBackgroundId = null;
        ConfigFactory.Root.Gui.BackgroundMonetEnabled = false;
        ConfigFactory.Root.Gui.GuideStep = SettingsViewModel.GuideMaxStep;
    }

    /// <summary>
    /// 启动环境检查：MaaCore 与 resource 存在性、未知 DLL 与 VC++ 运行库探测。
    /// </summary>
    /// <returns>是否继续启动；false 时已弹窗并请求退出。</returns>
    private static bool VerifyStartupEnvironment()
    {
        // UI 预览模式不加载 Core：跳过 Core 存在性检查（本会话不触碰任何 native，
        // DLL 缺失或依赖不全都不是预览模式的错误）
        if (!IsCoreInitSkipped)
        {
            // 检查 MaaCore.dll 是否存在
            if (!File.Exists("MaaCore.dll"))
            {
                throw new FileNotFoundException("MaaCore.dll not found!");
            }
        }

        // 检查 resource 文件夹是否存在
        if (!Directory.Exists(PathsHelper.ResourceDir))
        {
            throw new DirectoryNotFoundException("resource folder not found!");
        }

        // Debug 模式下 DLL 是未打包的
        if (MaaEnv != "Debug" && !IsBuildOutputFolder)
        {
            var unknownDlls = UnknownDllDetected();
            if (unknownDlls.Count > 0)
            {
                MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Boot.UnknownDllDetected") + "\n" + string.Join("\n", unknownDlls),
                    "MAA",
                    MessageBoxButton.OK,
                    MessageBoxImage.Error);
                _logger.Fatal("Unknown DLL(s) detected: {UnknownDlls}", string.Join(", ", unknownDlls));
                FlushLogAndExit();
                return false;
            }
        }

        // VC++ 探测本身通过加载 MaaCore.dll 实现，预览模式同样跳过
        if (!IsCoreInitSkipped && !IsVCppInstalled())
        {
            var ret = MessageBoxHelper.Show(
                LocalizationHelper.GetString("Boot.VcNotInstalled"),
                "MAA",
                MessageBoxButton.OKCancel,
                MessageBoxImage.Information,
                ok: LocalizationHelper.GetString("Common.Confirm"),
                cancel: LocalizationHelper.GetString("Common.Cancel"));
            if (ret == MessageBoxResult.OK)
            {
                var startInfo = new ProcessStartInfo {
                    FileName = "DependencySetup_依赖库安装.bat",
                    WorkingDirectory = AppDomain.CurrentDomain.BaseDirectory, // 设置工作目录
                    WindowStyle = ProcessWindowStyle.Normal, // 显示窗口让用户看到进度
                };

                Process.Start(startInfo);
            }

            FlushLogAndExit();
            return false;
        }

        return true;
    }

    public class ClassNameEnricher : ILogEventEnricher
    {
        public void Enrich(LogEvent logEvent, ILogEventPropertyFactory propertyFactory)
        {
            if (!logEvent.Properties.TryGetValue("SourceContext", out var sourceContextValue))
            {
                return;
            }

            var sourceContext = sourceContextValue.ToString().Trim('"');
            var className = sourceContext.Split('.').Last();
            className = ("[" + className + "]").PadRight(24);
            logEvent.AddOrUpdateProperty(propertyFactory.CreateProperty("ClassName", className));
        }
    }

    protected override void OnLaunch()
    {
        BadModules.CheckAndWarnBadInjectedModules();
    }

    private static bool HandleMultipleInstances()
    {
        string activationEventName = "MAA_SHOW_" + InstanceKey;
        string keepAwakeEventName = "MAA_KEEPAWAKE_" + InstanceKey;
        _mutex = new Mutex(true, MutexName, out var isOnlyInstance);

        try
        {
            if (isOnlyInstance || _mutex.WaitOne(500))
            {
                EnsureInstanceActivationEvent(activationEventName);
                EnsureInstanceKeepAwakeEvent(keepAwakeEventName);
                return true;
            }

            if (SignalExistingInstance(activationEventName))
            {
                // 本次唤醒拉起的保活窗口随本进程退出被回收，由常驻实例自行开窗接续
                SignalKeepAwakeToRunningInstance(keepAwakeEventName);
                return false;
            }

            MessageBoxHelper.Show(LocalizationHelper.GetString("Boot.MultiInstanceUnderSamePath"), "MAA", MessageBoxButton.OK, MessageBoxImage.Warning);
            return false;
        }
        catch (AbandonedMutexException ex)
        {
            // 上一个程序没有正常释放互斥量
            // 即使捕获到这个异常，此时也已经获得了锁
            _logger.Warning(ex, "Acquired abandoned instance mutex; previous instance may have exited abnormally");
            EnsureInstanceActivationEvent(activationEventName);
            EnsureInstanceKeepAwakeEvent(keepAwakeEventName);
            return true;
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed while checking single-instance mutex");
            MessageBoxHelper.Show(LocalizationHelper.GetString("Boot.MultiInstanceUnderSamePath") + e.Message, "MAA", MessageBoxButton.OK, MessageBoxImage.Warning);
            return false;
        }
    }

    /// <summary>
    /// 释放单实例互斥量并复位持有标志，幂等。除 <see cref="OnExit"/> 外，各 Environment.Exit
    /// 早退出口不经过 WPF 关闭流程，也须调用本方法显式释放；调用须在持有互斥量的 UI 线程上。
    /// </summary>
    internal static void ReleaseInstanceMutex()
    {
        if (!_hasMutex)
        {
            return;
        }

        _hasMutex = false;
        try
        {
            _mutex?.ReleaseMutex();
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to release instance mutex");
        }

        _mutex?.Dispose();
        _mutex = null;
    }

    public static string InstanceKey
    {
        get {
            var normalizedBaseDir = Path.GetFullPath(PathsHelper.BaseDir)
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
                .ToUpperInvariant();
            return normalizedBaseDir.StableHash();
        }
    }

    public static string MutexName => "MAA_" + InstanceKey;

    private static void EnsureInstanceActivationEvent(string activationEventName)
    {
        _instanceActivationEvent ??= new EventWaitHandle(false, EventResetMode.AutoReset, activationEventName);
    }

    private static void EnsureInstanceKeepAwakeEvent(string keepAwakeEventName)
    {
        _instanceKeepAwakeEvent ??= new EventWaitHandle(false, EventResetMode.AutoReset, keepAwakeEventName);
        if (_keepAwakeDataView != null)
        {
            return;
        }

        try
        {
            // 4 字节共享内存承载保活时长：唤醒拉起的第二个进程写入自己解析到的值后 Set 事件，
            // 常驻实例读出开窗，手动 --keep-awake 30 之类非缺省时长才不会在传递中丢失
            _keepAwakeDataFile = MemoryMappedFile.CreateOrOpen(KeepAwakeDataName, sizeof(int));
            _keepAwakeDataView = _keepAwakeDataFile.CreateViewAccessor();
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to create keep-awake shared memory");
        }
    }

    private static void SignalKeepAwakeToRunningInstance(string keepAwakeEventName)
    {
        int remainingMinutes = (int)Math.Ceiling(SleepManagement.KeepAwakeRemaining.TotalMinutes);
        if (remainingMinutes <= 0)
        {
            return;
        }

        try
        {
            using var dataFile = MemoryMappedFile.OpenExisting(KeepAwakeDataName);
            using var view = dataFile.CreateViewAccessor();
            view.Write(0, remainingMinutes);
            view.Flush();

            using var keepAwakeEvent = EventWaitHandle.OpenExisting(keepAwakeEventName);
            keepAwakeEvent.Set();
            _logger.Information("Keep-awake signal ({Minutes} min) sent to existing instance", remainingMinutes);
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to signal keep-awake to the existing instance");
        }
    }

    private static bool SignalExistingInstance(string activationEventName)
    {
        try
        {
            using var activationEvent = EventWaitHandle.OpenExisting(activationEventName);
            activationEvent.Set();
            _logger.Information("Secondary launch detected, activation signal sent to existing instance");
            return true;
        }
        catch (WaitHandleCannotBeOpenedException)
        {
            _logger.Warning("Secondary launch detected, but no activation listener was available");
            return false;
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to signal the existing instance");
            return false;
        }
    }

    private static void StartInstanceActivationListener()
    {
        if (_instanceActivationEvent == null || _instanceActivationListenerCancellation != null)
        {
            return;
        }

        _instanceActivationListenerCancellation = new CancellationTokenSource();
        _ = Task.Run(() => ListenForInstanceActivation(_instanceActivationListenerCancellation.Token));
    }

    private static void StartInstanceKeepAwakeListener()
    {
        if (_instanceKeepAwakeEvent == null || _instanceKeepAwakeListenerCancellation != null)
        {
            return;
        }

        _instanceKeepAwakeListenerCancellation = new CancellationTokenSource();
        _ = Task.Run(() => ListenForInstanceKeepAwake(_instanceKeepAwakeListenerCancellation.Token));
    }

    private static void ListenForInstanceKeepAwake(CancellationToken cancellationToken)
    {
        if (_instanceKeepAwakeEvent == null)
        {
            return;
        }

        WaitHandle[] waitHandles = [_instanceKeepAwakeEvent, cancellationToken.WaitHandle];

        try
        {
            while (true)
            {
                int signaledIndex = WaitHandle.WaitAny(waitHandles);
                if (signaledIndex != 0)
                {
                    return;
                }

                // 唤醒拉起的第二个进程即将退出，其保活窗口随进程回收，由常驻实例重新开窗接续
                _logger.Information("Keep-awake signal received from another launch");
                int minutes = 0;
                _keepAwakeDataView?.Read(0, out minutes);
                if (minutes <= 0)
                {
                    // 共享内存不可用或写入失败，退回计划任务写入的标准时长
                    minutes = ScheduledWakeUp.KeepAwakeMinutes;
                }

                SleepManagement.KeepAwakeFor(TimeSpan.FromMinutes(minutes));
            }
        }
        catch (ObjectDisposedException)
        {
            // ignored during shutdown
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Keep-awake listener stopped unexpectedly");
        }
    }

    private static void ListenForInstanceActivation(CancellationToken cancellationToken)
    {
        if (_instanceActivationEvent == null)
        {
            return;
        }

        WaitHandle[] waitHandles = [_instanceActivationEvent, cancellationToken.WaitHandle];

        try
        {
            while (true)
            {
                int signaledIndex = WaitHandle.WaitAny(waitHandles);
                if (signaledIndex != 0)
                {
                    return;
                }

                Application.Current?.Dispatcher.BeginInvoke(new Action(ActivateMainWindow), DispatcherPriority.Normal);
            }
        }
        catch (ObjectDisposedException)
        {
            // ignored during shutdown
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Existing instance activation listener stopped unexpectedly");
        }
    }

    private static void ActivateMainWindow()
    {
        if (Application.Current == null || Application.Current.IsShuttingDown())
        {
            return;
        }

        Instances.MainWindowManager.Show();
        _logger.Information("Existing instance window activated by a secondary launch");
    }

    public static bool IsUserAdministrator() => new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator);

    public static bool IsUacEnabled()
    {
        try
        {
            using var key = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System");
            if (key == null)
            {
                return true;
            }

            var value = key.GetValue("EnableLUA");
            if (value is int intValue)
            {
                return intValue != 0;
            }

            return true;
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to read UAC EnableLUA registry value, assuming enabled");
            return true;
        }
    }

    public static bool IsAdministratorWithUac() => IsUserAdministrator() && IsUacEnabled();

    /// <inheritdoc/>
    protected override void ConfigureIoC(IStyletIoCBuilder builder)
    {
        builder.Bind<TaskQueueViewModel>().ToSelf().InSingletonScope();
        builder.Bind<CopilotViewModel>().ToSelf().InSingletonScope();
        builder.Bind<ToolboxViewModel>().ToSelf().InSingletonScope();
        builder.Bind<SettingsViewModel>().ToSelf().InSingletonScope();

        builder.Bind<AsstProxy>().ToSelf().InSingletonScope();
        builder.Bind<StageManager>().ToSelf().InSingletonScope();

        builder.Bind<HotKeyManager>().ToSelf().InSingletonScope();

        builder.Bind<IMaaHotKeyManager>().To<MaaHotKeyManager>().InSingletonScope();
        builder.Bind<IMaaHotKeyActionHandler>().To<MaaHotKeyActionHandler>().InSingletonScope();

        builder.Bind<RemoteControlService>().To<RemoteControlService>().InSingletonScope();

        builder.Bind<IMainWindowManager>().To<MainWindowManager>().InSingletonScope();

        builder.Bind<IHttpService>().To<HttpService>().InSingletonScope();
        builder.Bind<IMaaApiService>().To<MaaApiService>().InSingletonScope();

        builder.Bind<NotificationService>().ToSelf().InSingletonScope();

        builder.Bind<OverlayViewModel>().ToSelf().InSingletonScope();
    }

    protected override void Configure()
    {
        base.Configure();
        Instances.Instantiate(Container);
        DailyReportCollector.Initialize(Instances.AsstProxy);
    }

    /// <inheritdoc/>
    protected override void DisplayRootView(object rootViewModel)
    {
        if (Application.Current.IsShuttingDown())
        {
            return;
        }

        bool wasFirstBoot = Instances.VersionUpdateDialogViewModel.IsFirstBootAfterUpdate;

        Instances.WindowManager.ShowWindow(rootViewModel);
        Instances.InstantiateOnRootViewDisplayed(Container);
        StartInstanceActivationListener();
        StartInstanceKeepAwakeListener();

        if (!string.IsNullOrEmpty(_pendingUpdatePreApplyWarningReason))
        {
            string warningReason = _pendingUpdatePreApplyWarningReason;
            _pendingUpdatePreApplyWarningReason = null;
            _ = Task.Run(() => MessageBoxHelper.Show(
                PendingUpdateApplier.GetDelegatedUpdateFailureDescription(warningReason),
                LocalizationHelper.GetString("Common.Warning"),
                MessageBoxButton.OK,
                MessageBoxImage.Warning));
        }

        // 如果 IsFirstBootAfterUpdate 从 false 变为 true，说明这次启动只是解压更新包，不用执行后续逻辑
        if (!wasFirstBoot && Instances.VersionUpdateDialogViewModel.IsFirstBootAfterUpdate)
        {
            return;
        }

        if (IsDemoMode)
        {
            // README 截图演示模式：跳过启动成就（Growl 通知会出现在截图内），主窗口显示后启动截图流程
            _ = DemoShot.DemoShotService.RunAsync(DemoDataPath!, ShotsOutputDir!);
            return;
        }

        AchievementTrackerHelper.Events.Startup();

        var buildTimeInterval = (DateTimeOffset.UtcNow - VersionUpdateSettingsUserControlModel.BuildDateTime).TotalDays;
        var resourceTimeInterval = (DateTimeOffset.UtcNow - SettingsViewModel.VersionUpdateSettings.ResourceDateTime).TotalDays;
        var maxTimeInterval = Math.Max(buildTimeInterval, resourceTimeInterval);
        if (maxTimeInterval > 90)
        {
            Instances.TaskQueueViewModel.LogItemViewModels.Add(new(LocalizationHelper.GetStringFormat("Achievement.Martian.ConditionsTip", (maxTimeInterval / 30.436875).ToString("F2")), UiLogColor.Error));
        }
    }

    /// <inheritdoc/>
    /// <remarks>退出时执行啥自己加。</remarks>
    protected override void OnExit(ExitEventArgs e)
    {
        // MessageBox.Show("O(∩_∩)O 拜拜");
        try
        {
            Instances.TaskQueueViewModel.ResetAllTemporaryVariable(false);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to reset temporary task variables during exit");
        }

        Release();

        if (!_isRestartingAfterUpdate)
        {
            // 如果是更新后重启，则不删除 .old
            if (Directory.Exists(".old"))
            {
                try
                {
                    Directory.Delete(".old", true);
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to delete residual .old directory on exit");
                }
            }

            foreach (var file in new DirectoryInfo(".").EnumerateFiles("*.old"))
            {
                try
                {
                    file.Delete();
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to delete residual .old file {FilePath} on exit", file.FullName);
                }
            }

            // 清理残留的 OTA 更新包临时文件
            foreach (var file in new DirectoryInfo(".").EnumerateFiles("MAAComponent-OTA*.temp"))
            {
                try
                {
                    file.Delete();
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to delete residual OTA temp file {FilePath} on exit", file.FullName);
                }
            }
        }

        _logger.Information("MaaAssistantArknights GUI exited");
        _logger.Information("{Message}", string.Empty);
        Log.CloseAndFlush();
        base.OnExit(e);

        if (_restartStartInfo is not null)
        {
            Process.Start(_restartStartInfo);
            return;
        }

        if (!_isRestartingWithoutArgs)
        {
            return;
        }

        if (Environment.ProcessPath is null)
        {
            return;
        }

        ProcessStartInfo startInfo = new ProcessStartInfo { FileName = Environment.ProcessPath, };

        // 手动切换配置只让下一个窗口保持可见，不继承本次启动的 skip 参数。
        AppendRestartArgs(startInfo.ArgumentList, _skipMinimizeOnRestart);

        Process.Start(startInfo);
    }

    public static void Release()
    {
        try
        {
            // Core 销毁会 join 全部工作线程，同步、不可中断且无超时参数，移至后台线程才能限时等待；
            // 超时放弃销毁，由进程退出兜底。Logger 等静态单例的析构挂在 CRT atexit，
            // 于 DLL_PROCESS_DETACH 执行，放弃销毁不会截断日志
            Task.Run(() => Instances.AsstProxy?.AsstDestroy()).Wait(TimeSpan.FromSeconds(3));
        }
        catch (Exception e)
        {
            _logger.Warning(e, "Failed to destroy MaaCore during shutdown");
        }

        _instanceActivationListenerCancellation?.Cancel();
        _instanceActivationListenerCancellation?.Dispose();
        _instanceActivationListenerCancellation = null;

        _instanceActivationEvent?.Dispose();
        _instanceActivationEvent = null;

        _instanceKeepAwakeListenerCancellation?.Cancel();
        _instanceKeepAwakeListenerCancellation?.Dispose();
        _instanceKeepAwakeListenerCancellation = null;

        _instanceKeepAwakeEvent?.Dispose();
        _instanceKeepAwakeEvent = null;

        _keepAwakeDataView?.Dispose();
        _keepAwakeDataView = null;

        _keepAwakeDataFile?.Dispose();
        _keepAwakeDataFile = null;

        ETagCache.Save();
        Instances.SettingsViewModel.Sober();
        Instances.MaaHotKeyManager.Release();

        // 关闭程序时清理操作中心中的通知
        ToastNotification.Cleanup();

        ConfigurationHelper.Release();
        ConfigFactory.Release();

        ReleaseInstanceMutex();
    }

    /// <summary>
    /// 更新后 ｢立即重启｣ 链写入的启动参数：本次进程跳过 ｢启动后直接运行 / 启动模拟器｣ 。
    /// 选择 ｢稍后｣ 再手动启动不会带此参数。
    /// </summary>
    public const string SkipStartupAutoRunArg = "--skip-startup-auto-run";

    private const string SkipStartupMinimizeArg = "--skip-startup-minimize";

    /// <summary>
    /// 定时唤醒拉起时由计划任务写入的启动参数：保持系统唤醒一段时间（值为分钟数，缺省
    /// <see cref="DefaultKeepAwakeMinutes"/>），防止无人值守唤醒被系统的无人值守睡眠超时送回睡眠；
    /// 之后是否阻止睡眠由运行设置决定。
    /// </summary>
    public const string KeepAwakeArg = "--keep-awake";

    /// <summary>
    /// <see cref="KeepAwakeArg"/> 未显式给出时长时的缺省分钟数，供手动调用者兜底；
    /// 定时唤醒链路显式传值，见 <see cref="Utilities.ScheduledWakeUp.KeepAwakeMinutes"/>。
    /// </summary>
    public const int DefaultKeepAwakeMinutes = 10;

    /// <summary>
    /// UI 预览模式启动参数：跳过 MaaCore 加载与资源读取，仅渲染界面。
    /// 开发者调试用（改 XAML / 文案 / 截图验证），不进用户手册。
    /// </summary>
    public const string SkipCoreInitArg = "--skip-core-init";

    /// <summary>
    /// README 截图演示模式参数：值为演示数据 JSON 路径。
    /// 演示模式跳过常规联网与模拟器连接，加载演示数据填充界面并自动截图退出；
    /// 仅标题版本段取 latest 时联网查询一次 GitHub 最新 Release。
    /// </summary>
    public const string DemoDataArg = "--demo";

    /// <summary>
    /// README 截图演示模式参数：值为截图输出目录（相对路径按启动时的工作目录解析），
    /// 缺省为启动时的工作目录。
    /// </summary>
    public const string ShotsDirArg = "--shots";

    private static bool _isRestartingWithoutArgs;
    private static volatile bool _skipMinimizeOnRestart;
    private static ProcessStartInfo _restartStartInfo;
    private static bool _skipStartupAutoRun;

#nullable enable

    private static bool _isDemoMode;
    private static string? _demoDataPath;
    private static string? _shotsOutputDir;

    /// <summary>
    /// Gets a value indicating whether the current process runs in README demo shot mode
    /// (offline UI population + automated screenshots + auto exit).
    /// </summary>
    public static bool IsDemoMode => _isDemoMode;

    /// <summary>
    /// Gets the demo data file path passed via <see cref="DemoDataArg"/>.
    /// </summary>
    public static string? DemoDataPath => _demoDataPath;

    /// <summary>
    /// Gets the screenshot output directory passed via <see cref="ShotsDirArg"/>.
    /// </summary>
    public static string? ShotsOutputDir => _shotsOutputDir;

#nullable restore

    /// <summary>
    /// Gets a value indicating whether the current process should skip startup auto-run
    /// (tasks / emulator launch after MAA start).
    /// </summary>
    public static bool ShouldSkipStartupAutoRun => _skipStartupAutoRun;

    /// <summary>
    /// Gets a value indicating whether the main window should stay visible for this launch.
    /// </summary>
    internal static bool ShouldSkipStartupMinimize { get; private set; }

    private static bool _skipCoreInit;

    /// <summary>
    /// Gets a value indicating whether the current process runs in UI preview mode
    /// (no MaaCore loading, no resource reading; task entries stay disabled).
    /// </summary>
    public static bool IsCoreInitSkipped => _skipCoreInit;

    private static bool _isResourceBroken;

    /// <summary>
    /// Gets a value indicating whether Core resource loading failed this session.
    /// 置位后所有任务入口（启动自动运行、按钮、热键、托盘、远程）均被拦截，
    /// 启动完整性检查也不再弹缺失修复窗，修复入口统一由资源损坏弹窗提供。
    /// </summary>
    public static bool IsResourceBroken => _isResourceBroken;

    /// <summary>
    /// 标记 Core 资源加载失败。必须在弹出资源损坏弹窗之前调用，
    /// 保证弹窗显示期间任务启动已被拦截。
    /// </summary>
    public static void MarkResourceBroken() => _isResourceBroken = true;

    private static bool _requiresRestart;

    /// <summary>
    /// Gets a value indicating whether the current session must restart before running new tasks.
    /// 停止超时强收后 Core 状态不可信（可能仍挂起并补发迟到回调），置位后禁止开始新任务，
    /// 拦截主队列 LinkStartWithTasks（热键/托盘/定时等汇入于此）、Copilot 启动、远程控制 LinkStart
    /// 与启动自动运行（AsstProxy.Init）。进程内标志，重启进程即解除。
    /// </summary>
    public static bool RequiresRestart => _requiresRestart;

    /// <summary>
    /// 标记本会话需重启后才能继续任务。在 Stop 超时强收时调用。
    /// </summary>
    public static void MarkRequiresRestart() => _requiresRestart = true;

#nullable enable

    /// <summary>
    /// 获取当前禁止开始新任务的原因文案；null 表示可启动。所有下发 Core 任务的入口统一经此判定：
    /// 资源损坏（缺任务时 Core 进程直接崩溃）优先于需重启（停止超时后 Core 状态不可信）。
    /// 内核尚未初始化时同时显示右上角通知，提示稍后重试。
    /// </summary>
    /// <returns>拦截原因的本地化文案；可启动时为 null。</returns>
    public static string? TryGetTaskBlockReason()
    {
        if (IsDemoMode)
        {
            // 演示模式禁止一切真实任务：热键/托盘/远程等入口统一汇入于此
            _logger.Warning("Task blocked: demo shot mode is active");
            return "README demo shot mode is active; task execution is disabled";
        }

        if (IsCoreInitSkipped)
        {
            // 预览模式禁止一切真实任务：Core 未加载，句柄为空；静默拦截，不弹 ｢正在加载｣ 误导提示
            _logger.Warning("Task blocked: UI preview mode is active");
            return "UI preview mode (--skip-core-init) is active; task execution is disabled";
        }

        if (IsResourceBroken)
        {
            _logger.Warning("Task blocked: resource broken");
            return LocalizationHelper.GetString("Boot.ResourceBrokenTaskBlocked");
        }

        if (RequiresRestart)
        {
            _logger.Warning("Task blocked: restart required");
            return LocalizationHelper.GetString("Boot.RestartRecommendation");
        }

        if (!RunningState.Instance.GetInit())
        {
            _logger.Warning("Task blocked: core is still loading");
            var reason = LocalizationHelper.GetString("Boot.CoreLoading.Tip");
            Execute.OnUIThread(() => GrowlHelper.Warning(reason));
            return reason;
        }

        return null;
    }
#nullable restore

    /// <summary>
    /// 在完整 GUI 尚未初始化前，应用待处理更新后立即重启。
    /// 主窗口尚未显示，将本次启动的跳过选项转发给下一进程。
    /// </summary>
    private static void RestartAfterPendingUpdateEarly()
    {
        _logger.Information("Pending update package applied, restarting application");
        Log.CloseAndFlush();
        if (Environment.ProcessPath is not null)
        {
            var startInfo = new ProcessStartInfo {
                FileName = Environment.ProcessPath,
                WorkingDirectory = AppDomain.CurrentDomain.BaseDirectory,
                UseShellExecute = false,
            };
            foreach (string arg in GetForwardableRestartArgs())
            {
                startInfo.ArgumentList.Add(arg);
            }

            Process.Start(startInfo);
        }

        // 紧邻进程退出再释放互斥量，缩小释放后第三实例抢锁插进来的窗口
        ReleaseInstanceMutex();
        Environment.Exit(0);
    }

    /// <summary>
    /// 获取应用待处理更新时需要转发的启动参数，包括跳过选项和剩余保活时长。
    /// </summary>
    /// <returns>需要转发的参数数组；无需转发时为空数组。</returns>
    public static string[] GetForwardableRestartArgs()
    {
        List<string> forwardable = [];
        if (ShouldSkipStartupAutoRun)
        {
            forwardable.Add(SkipStartupAutoRunArg);
        }

        AppendRestartArgs(forwardable, ShouldSkipStartupMinimize);

        return [.. forwardable];
    }

    /// <summary>
    /// 追加本次重启的窗口选项和剩余保活时长。只传剩余分钟数，避免重启延长保活窗口。
    /// </summary>
    /// <param name="args">待追加的目标集合。</param>
    /// <param name="skipStartupMinimize">是否跳过启动最小化。</param>
    private static void AppendRestartArgs(ICollection<string> args, bool skipStartupMinimize)
    {
        if (skipStartupMinimize)
        {
            args.Add(SkipStartupMinimizeArg);
        }

        int remainingMinutes = (int)Math.Ceiling(SleepManagement.KeepAwakeRemaining.TotalMinutes);
        if (remainingMinutes <= 0)
        {
            return;
        }

        args.Add(KeepAwakeArg);
        args.Add(remainingMinutes.ToString(System.Globalization.CultureInfo.InvariantCulture));
    }

    /// <summary>
    /// 若启动设置允许，返回 ｢更新后立即重启｣ 链应写入的参数；否则返回空。
    /// 仅用于自动安装或更新提示中选择立即重启； ｢稍后｣ 手动启动不调用此方法。
    /// </summary>
    /// <returns>应写入的参数数组；选项关闭时为空数组。</returns>
    public static string[] GetUpdateRestartArgsIfEnabled()
    {
        return ConfigFactory.CurrentConfig.Gui.StartUpSettings.SkipStartupAutoRunAfterUpdate
            ? [SkipStartupAutoRunArg]
            : [];
    }

    private static void ShowPendingUpdateMissingUpdaterDialog()
    {
        MessageBoxHelper.Show(
            LocalizationHelper.GetString("VersionUpdate.MissingUpdater"),
            LocalizationHelper.GetString("Common.Error"),
            icon: MessageBoxImage.Error);
    }

    /// <summary>
    /// 重启，不带用户启动参数（当前进程持有的 keep-awake 等内部可转发状态仍会带过去）。
    /// </summary>
    /// <param name="caller">Caller Member Name</param>
    /// <param name="skipStartupMinimize">仅在本次重启时跳过启动最小化。</param>
    public static void ShutdownAndRestartWithoutArgs([CallerMemberName] string caller = "", bool skipStartupMinimize = false)
    {
        // 退出前可能收到多次重启请求，保留手动切换配置时的显示请求。
        if (skipStartupMinimize)
        {
            _skipMinimizeOnRestart = true;
        }

        _isRestartingWithoutArgs = true;
        _logger.Information("Shutdown and restart without Args, call by `{Caller}`", caller);
        Execute.OnUIThread(Application.Current.Shutdown);
    }

    /// <summary>
    /// 重启，并带上指定启动参数。
    /// </summary>
    /// <param name="args">传给下一进程的参数，例如 <c>--skip-startup-auto-run</c>。</param>
    public static void ShutdownAndRestartWithArgs(params string[] args)
    {
        if (Environment.ProcessPath is null)
        {
            ShutdownAndRestartWithoutArgs();
            return;
        }

        var startInfo = new ProcessStartInfo {
            FileName = Environment.ProcessPath,
            WorkingDirectory = AppDomain.CurrentDomain.BaseDirectory,
            UseShellExecute = false,
        };
        if (args is not null)
        {
            foreach (string arg in args.Where(static a => !string.IsNullOrWhiteSpace(a)))
            {
                startInfo.ArgumentList.Add(arg);
            }
        }

        ShutdownAndRestartWith(startInfo);
    }

    /// <summary>
    /// 重启，使用自定义启动参数
    /// </summary>
    /// <param name="startInfo">新进程的启动参数。</param>
    /// <param name="caller">Caller Member Name</param>
    public static void ShutdownAndRestartWith(ProcessStartInfo startInfo, [CallerMemberName] string caller = "")
    {
        _restartStartInfo = startInfo;
        _logger.Information("Shutdown and restart with custom StartInfo, call by `{Caller}`", caller);
        Execute.OnUIThread(Application.Current.Shutdown);
    }

    private static bool _isRestartingAfterUpdate;

    public static void RestartAfterUpdate([CallerMemberName] string caller = "")
    {
        _isRestartingAfterUpdate = true;
        ShutdownAndRestartWithoutArgs();
    }

    public static void Shutdown([CallerMemberName] string caller = "")
    {
        _logger.Information("Shutdown called by `{Caller}`", caller);
        Execute.OnUIThread(Application.Current.Shutdown);
    }

    /// <summary>
    /// 释放单实例互斥量、落盘日志后立即结束进程，供启动中止分支使用。
    /// 调用时主窗口尚未创建，<see cref="OnExit"/> 的清理流程不适用；互斥量是否持有因调用分支而异
    /// （单实例门禁前移后，更新早退等分支在持锁状态下退出），由 <see cref="ReleaseInstanceMutex"/> 内部守卫区分。
    /// </summary>
    private static void FlushLogAndExit()
    {
        ReleaseInstanceMutex();

        // Environment.Exit 不经过 WPF 关闭流程，日志需先显式落盘
        Log.CloseAndFlush();
        Environment.Exit(0);
    }

    /// <summary>
    /// 以管理员权限重启应用，UAC 弹窗在退出时触发。
    /// </summary>
    public static void RestartAsAdmin()
    {
        if (Environment.ProcessPath is null)
        {
            return;
        }

        ShutdownAndRestartWith(new ProcessStartInfo {
            FileName = Environment.ProcessPath,
            UseShellExecute = true,
            Verb = "runas",
        });
    }

    private static bool _isWaitingToRestart;

    /// <summary>
    /// 等待空闲后重启。可选带上启动参数（如更新链的 <see cref="SkipStartupAutoRunArg"/>）。
    /// </summary>
    /// <param name="args">传给下一进程的参数；为空则无参重启。</param>
    /// <returns>表示异步等待的任务。</returns>
    public static async Task RestartAfterIdleAsync(params string[] args)
    {
        if (_isWaitingToRestart)
        {
            return;
        }

        _isWaitingToRestart = true;

        await RunningState.Instance.UntilIdleAsync();
        if (args is { Length: > 0 })
        {
            ShutdownAndRestartWithArgs(args);
        }
        else
        {
            ShutdownAndRestartWithoutArgs();
        }
    }

    private static void RegisterGlobalExceptionHandlers()
    {
        AppDomain.CurrentDomain.UnhandledException += OnAppDomainUnhandledException;
        TaskScheduler.UnobservedTaskException += OnUnobservedTaskException;
    }

    private static void OnAppDomainUnhandledException(object sender, UnhandledExceptionEventArgs e)
    {
        if (_logger == Logger.None)
        {
            return;
        }

        if (e.ExceptionObject is Exception ex)
        {
            _logger.Fatal(ex, "Unhandled AppDomain exception occurred (IsTerminating={IsTerminating})", e.IsTerminating);
        }
        else
        {
            _logger.Fatal("Unhandled non-Exception AppDomain error occurred (IsTerminating={IsTerminating}): {ExceptionObject}", e.IsTerminating, e.ExceptionObject);
        }

        if (e.IsTerminating)
        {
            Log.CloseAndFlush();
        }
    }

    private static void OnUnobservedTaskException(object sender, UnobservedTaskExceptionEventArgs e)
    {
        if (_logger != Logger.None)
        {
            _logger.Error(e.Exception, "Unobserved task exception occurred");
        }
    }

    /// <inheritdoc/>
    protected override void OnUnhandledException(DispatcherUnhandledExceptionEventArgs e)
    {
        // hc:Window 初始化竞态：SystemCommands.MaximizeWindowCommand.CanExecute 在 HWND
        // 未就绪时调 Win32 API 抛 ElementNotEnabledException（https://github.com/HandyOrg/HandyControl/issues/1757）。
        if (e.Exception is ElementNotEnabledException)
        {
            _logger.Debug(e.Exception, "Ignored transient ElementNotEnabledException during window initialization");
            e.Handled = true;
            return;
        }

        // DragDrop.DoDragSourceMove 会在拖拽时偶发 COMException，属瞬时竞态，不弹窗但记录告警日志。
        if (ErrorDialogView.IsDragDropSourceMoveException(e.Exception))
        {
            _logger.Warning(e.Exception, "Ignored transient DragDrop.DoDragSourceMove COMException");
            e.Handled = true;
            return;
        }

        // 立即查询占用进程，避免等错误弹窗打开后瞬时占用已释放
        FileLockHelper.FileLockReport fileLockReport = FileLockHelper.TryInspectException(e.Exception);
        LogUnhandledException(e.Exception);
        ShowErrorDialog(e.Exception, fileLockReport);
        e.Handled = true;
    }

    private static void LogUnhandledException(Exception exception)
    {
        if (_logger == Logger.None)
        {
            return;
        }

        _logger.Fatal(exception, "Unhandled exception occurred");
    }

    private static void ShowErrorDialog(Exception exception, FileLockHelper.FileLockReport fileLockReport = null)
    {
        Application.Current.Dispatcher.Invoke(() => {
            try
            {
                LocalizationHelper.EnsureLoaded();
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to ensure localization is loaded before showing ErrorDialogView");
            }

            // DWM 桌面组合被禁用（0x80263001）通常是瞬时的显卡驱动问题，DWM 会自行恢复，弹窗后不强制退出程序
            bool isDwmCompositionDisabledException = ErrorDialogView.IsDwmCompositionDisabledException(exception);

            var errorView = new ErrorDialogView(exception, shouldExit: !isDwmCompositionDisabledException, fileLockReport);
            errorView.ShowDialog();
        });
    }

    private static Dictionary<string, string> ParseArgs(string[] args, params string[] flags)
    {
        var result = new Dictionary<string, string>();
        var flagSet = new HashSet<string>(flags);

        for (int i = 0; i < args.Length; ++i)
        {
            if (flagSet.Contains(args[i]) && i + 1 < args.Length)
            {
                result[args[i]] = args[i + 1];
                ++i;
            }
        }

        return result;
    }

    /// <summary>
    /// 检查配置并切换，如果成功切换则重启
    /// </summary>
    /// <param name="desiredConfig">配置名</param>
    /// <returns>切换并重启</returns>
    private static bool Config(string desiredConfig)
    {
        const string ConfigFile = @".\config\gui.json";
        if (!File.Exists(ConfigFile) || string.IsNullOrEmpty(desiredConfig))
        {
            return false;
        }

        try
        {
            if (UpdateConfiguration(desiredConfig))
            {
                ShutdownAndRestartWithoutArgs();
                return true;
            }
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Error updating configuration: {DesiredConfig}", desiredConfig);
        }

        return false;
    }

    /// <summary>
    /// 切换配置
    /// </summary>
    /// <param name="desiredConfig">配置名</param>
    /// <returns>是否成功切换配置</returns>
    private static bool UpdateConfiguration(string desiredConfig)
    {
        // 配置名可能就包在引号中，需要转义符，如 \"a\"
        return ConfigFactory.Root.Current != desiredConfig && ConfigFactory.SwitchConfig(desiredConfig);
    }
}
