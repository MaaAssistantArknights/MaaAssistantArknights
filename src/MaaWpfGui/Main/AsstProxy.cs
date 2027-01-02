// <copyright file="AsstProxy.cs" company="MaaAssistantArknights">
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

#pragma warning disable SA1121, SA1300 // using 别名保留完整类型名，strlen 等 P/Invoke 函数名镜像 C 符号，对照 AsstCaller.h

#nullable enable

using System;
using System.Buffers;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using HandyControl.Data;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Configuration.Single.Settings;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Models.EmulatorConnectionExtra;
using MaaWpfGui.Services;
using MaaWpfGui.Services.Notification;
using MaaWpfGui.Services.Web;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.Settings;
using MaaWpfGui.ViewModels.UserControl.TaskQueue;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using ObservableCollections;
using Serilog;
using Stylet;
using Windows.Win32;
using Windows.Win32.Foundation;
using Windows.Win32.UI.WindowsAndMessaging;
using static MaaWpfGui.Extensions.LocalizationKeyExtensions;
using static MaaWpfGui.Helper.Instances.Data;
using AsstHandle = nint;
using AsstInstanceOptionKey = System.Int32;

using AsstTaskId = System.Int32;

using FightSetting = MaaWpfGui.ViewModels.UserControl.TaskQueue.FightTaskUserControlModel;
using ToastNotification = MaaWpfGui.Helper.ToastNotification;

namespace MaaWpfGui.Main;

/// <summary>
/// MaaCore 代理类。
/// </summary>
public class AsstProxy
{
    private readonly RunningState _runningState;
    private static readonly ILogger _logger = Log.ForContext<AsstProxy>();
    private readonly Dictionary<AsstTaskId, long> _taskChainStartTimes = [];

    // 最近一次 EnterFacility 开出的设施卡片标识（facility#序号），供保持原样等
    // 设施行 + 原因行提示判断是否复用该卡片；core 侧不感知 UI 卡片状态。
    // 回调处理为静态方法，AsstProxy 单例语义下静态字段与实例字段等价
    private static string? _lastFacilityCardKey;

    public DateTimeOffset StartTaskTime { get; set; }

    /// <summary>
    /// 输出 ｢当前设施 xxx NN｣ + 原因行的两句形态：同房间已有 EnterFacility 开出的设施卡片时，
    /// 原因行普通追加到该卡，不再重打设施行另起新卡；进设施前的拦截场景没有设施卡片，维持自起。
    /// </summary>
    private static void AddFacilityReasonLog(
        string facility,
        int index,
        string reasonText,
        string color = UiLogColor.Trace,
        bool updateCardImage = false)
    {
        var displayIndex = index + 1;
        var key = $"{facility}#{displayIndex}";
        if (key == _lastFacilityCardKey)
        {
            Instances.TaskQueueViewModel.AddLog(reasonText, color, updateCardImage: updateCardImage);
            return;
        }

        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ThisFacility") +
                                            LocalizationHelper.GetString(FacilityLocalizationKey(facility)) + " " + displayIndex.ToString("D2"),
                                            splitMode: TaskQueueViewModel.LogCardSplitMode.Before);
        Instances.TaskQueueViewModel.AddLog(reasonText, color, updateCardImage: updateCardImage);

        // 自起卡的首行就是该设施行，语义为 ｢最近一张以该设施行为首的卡片｣，
        // 同房间后续的原因提示据此正确追加
        _lastFacilityCardKey = key;
    }

    private static unsafe byte[] EncodeNullTerminatedUtf8(string s)
    {
        var enc = Encoding.UTF8.GetEncoder();
        fixed (char* c = s)
        {
            var len = enc.GetByteCount(c, s.Length, true);
            var buf = new byte[len + 1];
            fixed (byte* ptr = buf)
            {
                enc.Convert(c, s.Length, ptr, len, true, out _, out _, out _);
            }

            return buf;
        }
    }

    private static unsafe bool AsstSetUserDir(string dirname)
    {
        fixed (byte* ptr = EncodeNullTerminatedUtf8(dirname))
        {
            _logger.Information("AsstSetUserDir dirame: {Dirname}", dirname);
            var ret = MaaService.AsstSetUserDir(ptr);
            _logger.Information("AsstSetUserDir ret: {Ret}", ret);
            return ret;
        }
    }

    private static unsafe bool AsstLoadResource(string dirname)
    {
        fixed (byte* ptr = EncodeNullTerminatedUtf8(dirname))
        {
            _logger.Information("AsstLoadResource dirname: {Dirname}", dirname);
            var ret = MaaService.AsstLoadResource(ptr);
            _logger.Information("AsstLoadResource ret: {Ret}", ret);
            return ret;
        }
    }

    private static unsafe bool AsstSetInstanceOption(AsstHandle handle, AsstInstanceOptionKey key, string value)
    {
        fixed (byte* ptr1 = EncodeNullTerminatedUtf8(value))
        {
            return MaaService.AsstSetInstanceOption(handle, key, ptr1);
        }
    }

    private static unsafe bool AsstConnect(AsstHandle handle, string adbPath, string address, string config)
    {
        _logger.Information("handle: {Handle}, adbPath: {AdbPath}, address: {Address}, config: {Config}", (long)handle, adbPath, address, config);

        fixed (byte* ptr1 = EncodeNullTerminatedUtf8(adbPath),
            ptr2 = EncodeNullTerminatedUtf8(address),
            ptr3 = EncodeNullTerminatedUtf8(config))
        {
            bool ret = MaaService.AsstConnect(handle, ptr1, ptr2, ptr3);
            _logger.Information("handle: {Handle}, adbPath: {AdbPath}, address: {Address}, config: {Config}, return: {Ret}", (long)handle, adbPath, address, config, ret);
            return ret;
        }
    }

    private static unsafe void AsstSetConnectionExtras(string name, string extras)
    {
        _logger.Information("name: {Name}, extras: {Extras}", name, extras);

        fixed (byte* ptr1 = EncodeNullTerminatedUtf8(name),
            ptr2 = EncodeNullTerminatedUtf8(extras))
        {
            MaaService.AsstSetConnectionExtras(ptr1, ptr2);
        }
    }

    private static bool AsstAttachWindow(AsstHandle handle, IntPtr hwnd, ulong screencapMethod, ulong mouseMethod, ulong keyboardMethod)
    {
        _logger.Information("handle: {Handle}, hwnd: {Hwnd}, screencapMethod: {ScreencapMethod}, mouseMethod: {MouseMethod}, keyboardMethod: {KeyboardMethod}",
            (long)handle, hwnd, screencapMethod, mouseMethod, keyboardMethod);

        bool ret = MaaService.AsstAttachWindow(handle, hwnd, screencapMethod, mouseMethod, keyboardMethod);
        _logger.Information("handle: {Handle}, hwnd: {Hwnd}, return: {Ret}", (long)handle, hwnd, ret);
        return ret;
    }

    private static void AsstSetConnectionExtrasMuMu(string extras)
    {
        AsstSetConnectionExtras("MuMuEmulator12", extras);
    }

    private static void AsstSetConnectionExtrasLdPlayer(string extras)
    {
        AsstSetConnectionExtras("LDPlayer", extras);
    }

    private static void AsstSetConnectionExtrasModAvd(string extras)
    {
        AsstSetConnectionExtras("ModAVD", extras);
    }

    private static void AsstSetConnectionExtrasWsa(string extras)
    {
        AsstSetConnectionExtras("WSA", extras);
    }

    private static void AsstSetConnectionExtrasArps(string extras)
    {
        AsstSetConnectionExtras("ARPS", extras);
    }

    private static unsafe AsstTaskId AsstAppendTask(AsstHandle handle, string type, string taskParams)
    {
        fixed (byte* ptr1 = EncodeNullTerminatedUtf8(type),
            ptr2 = EncodeNullTerminatedUtf8(taskParams))
        {
            return MaaService.AsstAppendTask(handle, ptr1, ptr2);
        }
    }

    private static unsafe bool AsstSetTaskParams(AsstHandle handle, AsstTaskId id, string taskParams)
    {
        fixed (byte* ptr1 = EncodeNullTerminatedUtf8(taskParams))
        {
            return MaaService.AsstSetTaskParams(handle, id, ptr1);
        }
    }

    // 现在拆分了 core 和 UI 的日志，所以这个函数暂时没用到
    /*
    [DllImport("MaaCore.dll")]
    private static extern unsafe void AsstLog(byte* level, byte* message);

    /// <summary>
    /// 记录日志。
    /// </summary>
    /// <param name="message">日志内容。</param>
    public static unsafe void AsstLog(string message)
    {
        var level = new ReadOnlySpan<byte>(new byte[] { (byte)'G', (byte)'U', (byte)'I', 0 });
        fixed (byte* ptr1 = level, ptr2 = EncodeNullTerminatedUtf8(message))
        {
            AsstLog(ptr1, ptr2);
        }
    }
    */

    public static unsafe BitmapImage? AsstGetImage(AsstHandle handle)
    {
        var buffer = ArrayPool<byte>.Shared.Rent(1280 * 720 * 3);
        try
        {
            ulong readSize;
            fixed (byte* ptr = buffer)
            {
                readSize = MaaService.AsstGetImage(handle, ptr, (ulong)buffer.Length);
            }

            if (readSize == 0 || readSize == MaaService.AsstGetNullSize())
            {
                return null;
            }

            // buff is a png data
            var image = new BitmapImage();
            image.BeginInit();
            using var stream = new MemoryStream(buffer, 0, (int)readSize, false);
            image.StreamSource = stream;
            image.CacheOption = BitmapCacheOption.OnLoad;
            image.CreateOptions = BitmapCreateOptions.IgnoreColorProfile;
            image.EndInit();
            image.Freeze();
            return image;
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    public BitmapImage? AsstGetImage()
    {
        return AsstGetImage(GetHandle());
    }

    public BitmapImage? AsstGetImage(bool forceScreencap)
    {
        // UI 端有两类取图场景：
        // - 首页预览/缩略图：直接取 core 的缓存帧即可（避免频繁主动截图）
        // - 监控/诊断：需要强制触发一次截图以拿到“此刻”的帧
        var handle = GetHandle();
        if (forceScreencap)
        {
            MaaService.AsstAsyncScreencap(handle, true);
        }

        return AsstGetImage(handle);
    }

    public BitmapImage? AsstGetFreshImage()
    {
        return AsstGetImage(forceScreencap: true);
    }

    public async Task<BitmapImage?> AsstGetImageAsync()
    {
        return await Task.Run(() => AsstGetImage(GetHandle()));
    }

    public async Task<BitmapImage?> AsstGetImageAsync(bool forceScreencap)
    {
        // 每步现取句柄而非开头快照贯穿：销毁后 GetHandle() 得 Zero，native 判空安全失败；
        // 快照贯穿会把悬垂句柄带过阻塞截图与 Task.Run（use-after-free）
        if (forceScreencap)
        {
            MaaService.AsstAsyncScreencap(GetHandle(), true);
        }

        return await Task.Run(() => AsstGetImage(GetHandle()));
    }

    public async Task<BitmapImage?> AsstGetFreshImageAsync()
    {
        return await AsstGetImageAsync(forceScreencap: true);
    }

    // 需要外部调用 ArrayPool<byte>.Shared.Return(buffer)
    public static unsafe byte[]? AsstGetImageBgrData(AsstHandle handle)
    {
        const int Width = 1280, Height = 720, Channels = 3;
        const int TotalSize = Width * Height * Channels;

        var buffer = ArrayPool<byte>.Shared.Rent(TotalSize);

        ulong readSize;
        fixed (byte* ptr = buffer)
        {
            readSize = MaaService.AsstGetImageBgr(handle, ptr, TotalSize);
        }

        if (readSize != TotalSize)
        {
            ArrayPool<byte>.Shared.Return(buffer);
            return null;
        }

        // **不拷贝，直接返回池内存**
        // 外层代码用完必须调用 ArrayPool<byte>.Shared.Return(buffer)
        return buffer;
    }

    // 需要外部调用 ArrayPool<byte>.Shared.Return(buffer)
    public byte[]? AsstGetImageBgrData()
    {
        return AsstGetImageBgrData(GetHandle());
    }

    public byte[]? AsstGetImageBgrData(bool forceScreencap)
    {
        var handle = GetHandle();
        if (forceScreencap)
        {
            MaaService.AsstAsyncScreencap(handle, true);
        }

        return AsstGetImageBgrData(handle);
    }

    // 需要外部调用 ArrayPool<byte>.Shared.Return(buffer)
    public byte[]? AsstGetFreshImageBgrData()
    {
        return AsstGetImageBgrData(forceScreencap: true);
    }

    // 需要外部调用 ArrayPool<byte>.Shared.Return(buffer)
    public async Task<byte[]?> AsstGetImageBgrDataAsync()
    {
        return await Task.Run(() => AsstGetImageBgrData(GetHandle()));
    }

    public async Task<byte[]?> AsstGetImageBgrDataAsync(bool forceScreencap)
    {
        // 同 AsstGetImageAsync(bool)：每步现取句柄，避免快照悬垂跨阻塞截图与 Task.Run
        if (forceScreencap)
        {
            MaaService.AsstAsyncScreencap(GetHandle(), true);
        }

        return await Task.Run(() => AsstGetImageBgrData(GetHandle()));
    }

    // 需要外部调用 ArrayPool<byte>.Shared.Return(buffer)
    public async Task<byte[]?> AsstGetFreshImageBgrDataAsync()
    {
        return await AsstGetImageBgrDataAsync(forceScreencap: true);
    }

    public static WriteableBitmap WriteBgrToBitmap(byte[] bgrData, WriteableBitmap? targetBitmap)
    {
        const int Width = 1280, Height = 720;
        const int Stride = Width * 3;

        targetBitmap ??= new(Width, Height, 96, 96, PixelFormats.Bgr24, null);
        targetBitmap.Lock();
        targetBitmap.WritePixels(
            new(0, 0, Width, Height),
            bgrData,
            Stride,
            0);
        targetBitmap.Unlock();
        return targetBitmap;
    }

    public const int ScreencapWidth = 1280;
    public const int ScreencapHeight = 720;
    public const int ScreencapChannels = 3;

    public static BitmapSource? CreateBgrBitmapSourceScaled(byte[] bgrData, int targetWidth, int targetHeight)
    {
        if (targetWidth <= 0 || targetHeight <= 0)
        {
            _logger.Warning("Invalid target size: {Width}x{Height}", targetWidth, targetHeight);
            return null;
        }

        const int SrcWidth = ScreencapWidth;
        const int SrcHeight = ScreencapHeight;
        const int SrcStride = SrcWidth * ScreencapChannels;

        if (bgrData.Length < SrcHeight * SrcStride)
        {
            _logger.Warning("Invalid bgrData size: {Size}, expected at least {ExpectedSize}", bgrData.Length, SrcHeight * SrcStride);
            return null;
        }

        int dstStride = targetWidth * ScreencapChannels;

        // 直接生成小图，避免先构建大图再缩放导致不必要的内存峰值。
        var dst = new byte[targetHeight * dstStride];
        for (int y = 0; y < targetHeight; y++)
        {
            int srcY = y * SrcHeight / targetHeight;
            int srcRow = srcY * SrcStride;
            int dstRow = y * dstStride;
            for (int x = 0; x < targetWidth; x++)
            {
                int srcX = x * SrcWidth / targetWidth;
                int srcIndex = srcRow + (srcX * ScreencapChannels);
                int dstIndex = dstRow + (x * ScreencapChannels);
                dst[dstIndex] = bgrData[srcIndex];
                dst[dstIndex + 1] = bgrData[srcIndex + 1];
                dst[dstIndex + 2] = bgrData[srcIndex + 2];
            }
        }

        var bitmap = BitmapSource.Create(
            targetWidth,
            targetHeight,
            96,
            96,
            PixelFormats.Bgr24,
            null,
            dst,
            dstStride);
        bitmap.Freeze();
        return bitmap;
    }

    private readonly MaaService.CallbackDelegate _callback;

    /// <summary>
    /// Initializes a new instance of the <see cref="AsstProxy"/> class.
    /// </summary>
    public AsstProxy()
    {
        _callback = CallbackFunction;
        _runningState = RunningState.Instance;
        _tasksStatus.CollectionChanged += (in NotifyCollectionChangedEventArgs<KeyValuePair<AsstTaskId, (TaskType, TaskStatus)>> args) => {
            if (args.Action == NotifyCollectionChangedAction.Reset)
            {
                TaskSettingVisibilityInfo.Instance.NotifyOfTaskStatus();
                foreach (var i in Instances.TaskQueueViewModel.TaskItemViewModels)
                {
                    i.SetTaskIds([]);
                }
            }
        };

        if (Bootstrapper.IsCoreInitSkipped)
        {
            // UI 预览模式：本会话不加载 MaaCore，任何 native 调用（含缺失 DLL 时的 P/Invoke 解析）都必须避开；
            // cache 目录在日常链路由 Core 用户目录初始化或联网缓存写入隐式创建，预览模式跳过这些链路，
            // 由 UI 自建以保证退出时 ETagCache 等落盘写入不因目录缺失而失败
            Directory.CreateDirectory(PathsHelper.CacheDir);
            _logger.Information("Skip AsstSetUserDir: UI preview mode");
            return;
        }

        AsstSetUserDir(PathsHelper.BaseDir);
    }

    /// <summary>
    /// 加载全局资源。新版 core 全惰性加载资源，所以可以无脑调用
    /// </summary>
    /// <returns>是否成功。</returns>
    public bool LoadResource()
    {
        using var log = new LogScope(_logger);

        // 切客户端类型 / 资源更新 / 关卡列表等入口都会经此处触发重载；预览模式不触碰 native，
        // 返回成功以避免调用方的失败提示分支在预览态弹窗
        if (Bootstrapper.IsCoreInitSkipped)
        {
            _logger.Information("Skip LoadResource: UI preview mode");
            return true;
        }

        var clientType = SettingsViewModel.GameSettings.ClientType;

        string mainRes = PathsHelper.ResourceDir;
        string globalRes = Path.Combine(mainRes, "global", clientType.ToCustomString(), "resource");
        string mainCacheRes = PathsHelper.CacheResourceDir;
        string globalCacheRes = Path.Combine(mainCacheRes, "global", clientType.ToCustomString(), "resource");

        bool loaded;
        if (clientType is ClientType.Official or ClientType.Bilibili)
        {
            // Read resources first, then read cache
            CopyTasksJson(mainCacheRes);
            loaded = LoadResIfExists(mainRes);
            loaded &= LoadResIfExists(mainCacheRes);
        }
        else
        {
            // Read resources first, then read cache
            CopyTasksJson(mainCacheRes);
            CopyTasksJson(globalCacheRes);
            loaded = LoadResIfExists(mainRes) && LoadResIfExists(mainCacheRes);
            loaded &= LoadResIfExists(globalRes) && LoadResIfExists(globalCacheRes);
        }

        // 使用窗口绑定模式时，额外加载 PC 平台差异资源
        if (SettingsViewModel.ConnectSettings.IsPCConnectConfig)
        {
            string pcPlatformRes = Path.Combine(mainRes, "platform_diff", "PC", "resource");
            loaded &= LoadResIfExists(pcPlatformRes);
            if (clientType is not ClientType.Official and not ClientType.Bilibili)
            {
                loaded &= LoadResIfExists(Path.Combine(mainRes, "platform_diff", "PC", "global", clientType.ToCustomString(), "resource"));
            }
        }

        return loaded;

        static bool LoadResIfExists(string path)
        {
            if (!Directory.Exists(path))
            {
                _logger.Warning("Resource not found: {Path}", path);
                return true;
            }

            _logger.Information("Load resource: {Path}", path);

            // AsstLoadResource 需要的是 resource 的上级目录
            var parent = Directory.GetParent(path)?.FullName ?? string.Empty;
            if (string.IsNullOrEmpty(parent))
            {
                _logger.Warning("Resource path invalid: {Path}", path);
                return false;
            }

            return AsstLoadResource(parent);
        }

        // 新的目录结构为 tasks/tasks.json，api 为了兼容，仍然存在 resource/tasks.json
        static void CopyTasksJson(string oldResPath)
        {
            try
            {
                string tasksJsonPath = Path.Combine(oldResPath, @"tasks.json");
                string tasksFolderPath = Path.Combine(oldResPath, @"tasks");
                string newTasksJsonPath = Path.Combine(tasksFolderPath, "tasks.json");

                if (!File.Exists(tasksJsonPath))
                {
                    return;
                }

                if (!Directory.Exists(tasksFolderPath))
                {
                    Directory.CreateDirectory(tasksFolderPath);
                    _logger.Information("Created directory: {TasksFolderPath}", tasksFolderPath);
                }

                File.Copy(tasksJsonPath, newTasksJsonPath, true);
                _logger.Information("Moved {TasksJsonPath} to {NewTasksJsonPath}", tasksJsonPath, newTasksJsonPath);
            }
            catch (Exception ex)
            {
                _logger.Error(ex, "Failed to move tasks.json");
            }
        }
    }

    /// <summary>
    /// 异步加载资源
    /// </summary>
    /// <returns>是否成功。</returns>
    public async Task<bool> LoadResourceAsync()
    {
        return await Task.Run(() => LoadResource());
    }

    /// <summary>
    /// 等待系统空闲时异步加载资源，并返回操作是否成功的值。
    /// Asynchronously loads the resource when the system is idle and returns a value indicating whether the operation succeeded.
    /// </summary>
    /// <returns>
    /// 表示在系统空闲时异步加载操作的任务。如果资源加载成功，任务结果为 <see langword="true"/>；否则为 <see langword="false"/>。
    /// A task that represents the asynchronous load operation when the system is idle. The task result is <see langword="true"/> if the
    /// resource was loaded successfully; otherwise, <see langword="false"/>.
    /// </returns>
    public async Task<bool> LoadResourceWhenIdleAsync()
    {
        await _runningState.UntilIdleAsync();
        return await LoadResourceAsync();
    }

    /// <summary>
    /// 检查当前选中的 GPU，在任务队列与日志中输出相关提示。
    /// </summary>
    /// <remarks>
    /// 当 GPU 不受推荐（存在兼容性问题）、驱动版本过旧（超过两年）或驱动信息无法读取时，
    /// 会向任务队列写入警告级别的日志；系统默认 GPU 不可用、GPU 加速因此未启用时同样会提示。
    /// 提示一律依据启动（Init）时解析出的选择，不重新解析。
    /// 本方法在程序启动（Init）与每次开始运行时都会调用，
    /// 以保证提示在日志被清空后仍能重新显示，避免被自动运行刷掉。
    /// </remarks>
    public void LogGpuStatus()
    {
        if (Bootstrapper.IsDemoMode)
        {
            // README 截图演示模式：GPU 提示会污染注入的演示日志，直接跳过
            return;
        }

        if (_gpuSelection is not { } selection)
        {
            return;
        }

        if (selection.Option is GpuOption.EnableOption x)
        {
            LogGpuStatus(x);
        }
        else if (selection.UnusableDefault is { } unusableDefault)
        {
            LogGpuAutoFallback(unusableDefault);
        }
    }

    /// <summary>
    /// 系统默认 GPU 不可用、GPU 加速因此未启用时，在任务队列与日志中输出原因。
    /// </summary>
    /// <param name="systemDefault">不可用的系统默认 GPU。</param>
    private void LogGpuAutoFallback(GpuOption.SystemDefaultOption systemDefault)
    {
        var description = systemDefault.GpuInfo.Description;
        var unavailable = systemDefault.IsUnavailable;
        var message = LocalizationHelper.GetStringFormat(
            unavailable ? "Settings.Performance.Gpu.DefaultUnavailableMessage" : "Settings.Performance.Gpu.DefaultDeprecatedMessage",
            description);
        Instances.TaskQueueViewModel.AddLog(message, UiLogColor.Warning);
        _logger.Warning("GPU acceleration disabled: system default GPU {Description} is {Reason}", description, unavailable ? "unavailable" : "deprecated");
    }

    private void LogGpuStatus(GpuOption.EnableOption x)
    {
        var info = x.GpuInfo;
        var description = info?.Description;
        var version = info?.DriverVersion;
        var date = info?.DriverDate?.ToString("yyyy-MM-dd");

        if (x.IsDeprecated)
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Settings.Performance.Gpu.DeprecatedMessage", description), UiLogColor.Warning);
            _logger.Warning("Using deprecated GPU {0} (Driver {1} {2})", description, version, date);
        }
        else
        {
            _logger.Information("Using GPU {0} (Driver {1} {2})", description, version, date);
        }

        // Check if driver date is over two years old
        if (info is { DriverDate: { } driverDate })
        {
            var twoYearsAgo = DateTime.Now.AddYears(-2);
            if (driverDate < twoYearsAgo)
            {
                var dateStr = driverDate.ToString("yyyy-MM-dd");
                var driverAgeYears = Math.Round((DateTime.Now - driverDate).TotalDays / 365.25, 1);
                var message = LocalizationHelper.GetStringFormat("Settings.Performance.Gpu.DriverOutdatedMessage", description, version ?? "Unknown", dateStr, driverAgeYears);
                Instances.TaskQueueViewModel.AddLog(message, UiLogColor.Warning);
                _logger.Warning("Using GPU {0} with outdated driver {1} (release date: {2}, over {3} years old)", description, version, dateStr, driverAgeYears);
            }
        }
        else if (info is { DriverDate: null })
        {
            // DriverDate 缺失即版本与日期一并读不到（PnP 驱动属性查询失败），过旧检查无从进行，且该状态多为驱动安装异常
            var message = LocalizationHelper.GetStringFormat("Settings.Performance.Gpu.DriverInfoUnavailableMessage", description);
            Instances.TaskQueueViewModel.AddLog(message, UiLogColor.Warning);
            _logger.Warning("Using GPU {0} with unreadable driver info (DriverVersion/DriverDate unavailable)", description);
        }
    }

    /// <summary>
    /// 初始化。
    /// </summary>
    public void Init()
    {
        if (Bootstrapper.IsCoreInitSkipped)
        {
            // UI 预览模式：不加载 Core 与资源、不创建实例，Inited 保持 false（任务入口由 CanStart 置灰）；
            // 非 ResourceBroken/RequiresRestart 语义：无错误弹窗与修复引导，预览是安静的显式选择
            _logger.Information("Skip core init: UI preview mode");
            return;
        }

        var gpuSelection = GpuOption.ResolveCurrent(null);
        _gpuSelection = gpuSelection;
        LogGpuStatus();

        if (gpuSelection.Option is GpuOption.EnableOption x)
        {
            var backend = ConfigFactory.Root.Gui.Performance.Backend;
            var selector = backend switch {
                InferenceBackend.WebGPU => $"webgpu:{x.DeviceSelector}",
                InferenceBackend.DirectML => $"directml:{x.DeviceSelector}",
                _ => x.DeviceSelector,
            };
            AsstSetStaticOption(AsstStaticOptionKey.GpuOCR, selector);
        }

        // 上次更新失败的持久标志存在时跳过资源加载（安装可能处于半更新状态），视同资源损坏走修复流程；
        // 失败标志随完整包安装清场移除，因此修复成功重启后本检查自然不再命中
        bool delegatedUpdateFailure = PendingUpdateApplier.TryReadDelegatedUpdateFailure(out string? delegatedUpdateFailureReason);

        bool loaded = !delegatedUpdateFailure && LoadResource();

        var handle = MaaService.AsstCreateEx(_callback, AsstHandle.Zero);
        lock (_handleLock)
        {
            _handle = handle;
        }

        if (loaded == false || handle == AsstHandle.Zero)
        {
            _logger.Error("Resource loading failed, loaded: {0}, handle created: {1}", loaded, handle != AsstHandle.Zero);

            // 先置标志再弹窗：弹窗显示期间启动自动运行、热键/托盘/远程触发的任务都须被拦
            Bootstrapper.MarkResourceBroken();

            if (delegatedUpdateFailure)
            {
                // 上次更新失败：先弹说明窗展示失败原因，再由下方资源损坏弹窗提供修复入口
                MessageBoxHelper.Show(
                    LocalizationHelper.GetStringFormat(
                        "VersionUpdate.DelegatedFailure.Detected",
                        PendingUpdateApplier.GetDelegatedUpdateFailureDescription(delegatedUpdateFailureReason)),
                    LocalizationHelper.GetString("Common.Error"),
                    MessageBoxButton.OK,
                    MessageBoxImage.Error);
            }

            ShowResourceBrokenPrompt();
        }

        AsstSetInstanceOption(InstanceOptionKey.TouchMode, SettingsViewModel.ConnectSettings.TouchMode.ToCustomString());
        AsstSetInstanceOption(InstanceOptionKey.DeploymentWithPause, SettingsViewModel.GameSettings.DeploymentWithPause ? "1" : "0");
        AsstSetInstanceOption(InstanceOptionKey.AdbLiteEnabled, SettingsViewModel.ConnectSettings.AdbLiteEnabled ? "1" : "0");
        _runningState.SetInit(true);

        // Core 资源损坏待修复：修复完成重启前任务不可启动，也不进入启动自动运行
        if (Bootstrapper.IsResourceBroken)
        {
            _logger.Information("Skip startup auto-run due to broken resource");
            return;
        }

        // 停止超时强收后 Core 状态不可信：重启前不进入启动自动运行
        // 进程内实际不可达（Init 仅进程启动时调用一次，置位必然晚于它），保留作与 IsResourceBroken 对称的防御
        if (Bootstrapper.RequiresRestart)
        {
            _logger.Information("Skip startup auto-run: restart required");
            return;
        }

        if (Bootstrapper.IsDemoMode)
        {
            // README 截图演示模式：不连接模拟器，也不进入启动自动运行
            _logger.Information("Skip startup auto-run: demo shot mode");
            return;
        }

        // TODO: 之后把这个 OnUIThread 拆出来
        Execute.OnUIThread(
            async () => {
                bool runDirectly = SettingsViewModel.StartSettings.RunDirectly;
                bool isPcConnection = SettingsViewModel.ConnectSettings.IsPCConnectConfig;
                bool openConnectionTarget = isPcConnection
                    ? SettingsViewModel.StartSettings.OpenPcClientAfterLaunch
                    : SettingsViewModel.StartSettings.OpenEmulatorAfterLaunch;

                // 更新重启链写入的 --skip-startup-auto-run：跳过启动后自动开任务/连接目标
                if (Bootstrapper.ShouldSkipStartupAutoRun)
                {
                    _logger.Information("Skip startup auto-run due to {Arg}", Bootstrapper.SkipStartupAutoRunArg);
                    return;
                }

                // 会自动开任务或连接目标时，先给 10 秒反悔倒计时（不强制拉起主窗口）
                if (runDirectly || openConnectionTarget)
                {
                    string tipKey = (runDirectly, openConnectionTarget, isPcConnection) switch {
                        (true, true, true) => "Settings.Startup.AutoRunCountdown.TaskAndPcClient",
                        (true, true, false) => "Settings.Startup.AutoRunCountdown.TaskAndEmulator",
                        (true, false, _) => "Settings.Startup.AutoRunCountdown.TaskOnly",
                        (_, _, true) => "Settings.Startup.AutoRunCountdown.PcClientOnly",
                        _ => "Settings.Startup.AutoRunCountdown.EmulatorOnly",
                    };

                    if (await Instances.TaskQueueViewModel.ConfirmStartupAutoRunAsync(
                            LocalizationHelper.GetString("Settings.Startup.AutoRunCountdown.Title"),
                            LocalizationHelper.GetString(tipKey),
                            seconds: 10))
                    {
                        _logger.Information("Startup auto-run canceled by user during countdown");
                        return;
                    }
                }

                if (runDirectly)
                {
                    // 如果是直接运行模式，就先让按钮显示为运行
                    _runningState.BeginRun(RunOwner.TaskQueue);
                }

                await Task.Run(() => SettingsViewModel.StartSettings.TryToStartConnectionTarget(true));

                // 一般是点了“停止”按钮了
                if (_runningState.GetStopping())
                {
                    Instances.TaskQueueViewModel.SetStopped();
                    return;
                }

                if (runDirectly)
                {
                    // 重置按钮状态，不影响LinkStart判断
                    _runningState.SetIdle(true);
                    await Instances.TaskQueueViewModel.LinkStart();
                }
            });
    }

    private static void ShowResourceBrokenPrompt()
    {
        // Show 内部自行切 UI 线程，此处阻塞后台任务直至用户选择
        var repair = MessageBoxHelper.Show(
            LocalizationHelper.GetString("VersionUpdate.ResourceBroken"),
            LocalizationHelper.GetString("Common.Error"),
            MessageBoxButton.YesNo,
            MessageBoxImage.Error,
            iconKey: ResourceToken.FatalGeometry,
            iconBrushKey: ResourceToken.DangerBrush,
            yes: LocalizationHelper.GetString("VersionUpdate.IntegrityRepair.Yes"),
            no: LocalizationHelper.GetString("VersionUpdate.IntegrityRepair.No"));
        if (repair == MessageBoxResult.Yes)
        {
            _logger.Information("User chose auto repair on resource-broken dialog");

            // 修复流程需要 UI 上下文；期间应用保持运行（任务启动已被标志拦截），
            // 另一入口已在修复时由防重入兜底直接返回
            Execute.OnUIThread(() => _ = Instances.VersionUpdateDialogViewModel.RunIntegrityRepairAsync());
        }
        else
        {
            // 暂不处理：保持运行，保留拖入本地完整包等后续更新途径；任务入口已被标志拦截
            _logger.Information("User declined auto repair on resource-broken dialog, continuing");
        }
    }

    /// <summary>
    /// Determines the length of the specified string (not including the terminating null character).
    /// </summary>
    /// <param name="ptr">The null-terminated string to be checked.</param>
    /// <returns>
    /// The function returns the length of the string, in characters.
    /// If <paramref name="ptr"/> is <see cref="AsstHandle.Zero"/>, the function returns <c>0</c>.
    /// </returns>
    [DllImport("ucrtbase.dll", ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int strlen(AsstHandle ptr);

    private static string? PtrToStringCustom(AsstHandle ptr, Encoding enc)
    {
        if (ptr == AsstHandle.Zero)
        {
            return null;
        }

        int len = strlen(ptr);

        if (len == 0)
        {
            return string.Empty;
        }

        byte[] bytes = new byte[len];
        Marshal.Copy(ptr, bytes, 0, len);
        return enc.GetString(bytes);
    }

    private void CallbackFunction(int msg, AsstHandle jsonBuffer, AsstHandle customArg)
    {
        if (_destroying)
        {
            return;
        }

        var jsonStr = PtrToStringCustom(jsonBuffer, Encoding.UTF8);

        // Console.WriteLine(json_str);
        var json = (JObject?)JsonConvert.DeserializeObject(jsonStr ?? string.Empty);
        MaaService.ProcCallbackMsg dlg = ProcMsg;
        Execute.OnUIThread(
            () => {
                dlg((AsstMsg)msg, json);
            });
    }

    // 保护 _handle 的读写快照；销毁在锁内原子取走并清零，使并发调用者只会拿到销毁前句柄或 Zero
    private readonly object _handleLock = new();
    private AsstHandle _handle;

    // Init 时按配置与显卡可用性解析出的选择；内核的 GPU 设备在资源加载后不能切换，
    // 之后的 GPU 提示一律读它而不重新解析，避免运行期间显卡状态变化使提示与实际使用的设备不符
    private volatile GpuOption.GpuSelection? _gpuSelection;

    // 销毁开始（锁内置位）后 Core 回调一律丢弃
    private volatile bool _destroying;

    private AsstHandle GetHandle()
    {
        lock (_handleLock)
        {
            return _handle;
        }
    }

    public delegate void AsstSubTaskMsgDelegate(AsstMsg type, AsstSubTaskMsg? msg);

    public event AsstSubTaskMsgDelegate? AsstSubTaskMsgEvent;

    private void ProcMsg(AsstMsg msg, JObject details)
    {
        switch (msg)
        {
            case AsstMsg.InternalError:
                break;

            case AsstMsg.InitFailed:
                MessageBoxHelper.Show(LocalizationHelper.GetString("Asst.InitializationError"), LocalizationHelper.GetString("Common.Error"), iconKey: ResourceToken.FatalGeometry, iconBrushKey: ResourceToken.DangerBrush);
                Bootstrapper.Shutdown();
                break;

            case AsstMsg.ConnectionInfo:
                ProcConnectInfo(details);
                break;

            case AsstMsg.TaskChainStart:
                Instances.TaskQueueViewModel.Running = true;
                _lastFacilityCardKey = null; // 新任务链开始，上一链的设施卡片标识不再有效
                goto case AsstMsg.TaskChainExtraInfo; // fallthrough
            case AsstMsg.AllTasksCompleted:
            case AsstMsg.Destroyed:
            case AsstMsg.TaskChainError:
            case AsstMsg.TaskChainCompleted:
            case AsstMsg.TaskChainStopped:
                Instances.TaskQueueViewModel.Running = false;
                goto case AsstMsg.TaskChainExtraInfo; // fallthrough
            case AsstMsg.AsyncCallInfo:
            case AsstMsg.TaskChainExtraInfo:
                ProcTaskChainMsg(msg, details);
                break;

            case AsstMsg.SubTaskError:
            case AsstMsg.SubTaskStart:
            case AsstMsg.SubTaskCompleted:
            case AsstMsg.SubTaskExtraInfo:
                ProcSubTaskMsg(msg, details);
                try
                {
                    var payload = details.ToObject<AsstSubTaskMsg>() ?? null;
                    AsstSubTaskMsgEvent?.Invoke(msg, payload);
                }
                catch (Exception ex)
                {
                    _logger.Error(ex, "Failed to parse SubTaskMsg: {SubTaskMsg}", details);
                }
                break;

            case AsstMsg.SubTaskStopped:
                break;

            case AsstMsg.ReportRequest:
                _ = ProcReportRequest(details);
                break;

            default:
                throw new ArgumentOutOfRangeException(nameof(msg), msg, null);
        }
    }

    public bool Connected { get; set; }

    private string _connectedAdb = string.Empty;
    private string _connectedAddress = string.Empty;
    private string _lastConnectionError = string.Empty;
    private IntPtr _attachWindowHwnd = IntPtr.Zero;

    /// <summary>
    /// MuMu 触控增强是否实际生效（由 core 连接后通过 MuMuExtrasInputStatus 回调报告）。
    /// </summary>
    private bool _mumuExtrasInputAvailable;

    /// <summary>
    /// 连接时游戏尚未渲染、core 挂起了触控判定（等待游戏启动后自动恢复），
    /// 此时触控增强只是尚未生效，不能当作不可用处理。
    /// </summary>
    private bool _mumuExtrasInputDeferred;

    private void ProcConnectInfo(JObject details)
    {
        var what = details["what"]?.ToString() ?? string.Empty;
        switch (what)
        {
            case "Connected":
                Connected = true;
                _connectedAdb = details["details"]!["adb"]!.ToString();
                _connectedAddress = details["details"]!["address"]!.ToString();
                SettingsViewModel.ConnectSettings.ConnectAddress = _connectedAddress;
                _lastConnectionError = string.Empty;

                // MuMuExtrasInputStatus 在 Core 连接流程的 Connected 之后才发，此处清残留由本次报告重建；
                // 触控非 MuMu 模式时没有 MumuController 不会发该回调，不清会残留上次连接的旧状态
                _mumuExtrasInputAvailable = false;
                _mumuExtrasInputDeferred = false;

                break;

            case "UnsupportedResolution":
                Connected = false;
                {
                    int width = details["details"]?["width"]?.ToObject<int>() ?? 0;
                    int height = details["details"]?["height"]?.ToObject<int>() ?? 0;
                    var baseMsg = LocalizationHelper.GetString("Asst.Connection.ResolutionNotSupported");
                    _lastConnectionError = width > 0 && height > 0
                        ? $"{baseMsg} ({LocalizationHelper.GetStringFormat("Asst.Connection.CurrentResolution", width, height)})"
                        : baseMsg;
                    Instances.TaskQueueViewModel.AddLog(_lastConnectionError, UiLogColor.Error);
                }
                break;

            case "ResolutionChanged":
                {
                    Connected = false;
                    int width = details["details"]?["width"]?.ToObject<int>() ?? 0;
                    int height = details["details"]?["height"]?.ToObject<int>() ?? 0;
                    var baseMsg = LocalizationHelper.GetString("Asst.Connection.ResolutionChanged");
                    _lastConnectionError = width > 0 && height > 0
                        ? $"{baseMsg} ({LocalizationHelper.GetStringFormat("Asst.Connection.CurrentResolution", width, height)})"
                        : baseMsg;
                    Instances.TaskQueueViewModel.AddLog(_lastConnectionError, UiLogColor.Error);
                }

                break;

            case "ResolutionInfo":
                {
                    int width = details["details"]?["width"]?.ToObject<int>() ?? 0;
                    int height = details["details"]?["height"]?.ToObject<int>() ?? 0;
                    if (SettingsViewModel.GameSettings.ClientType == ClientType.EN && (width != 1920 || height != 1080))
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Settings.Game.ResolutionInfoYoStarEN"), UiLogColor.Error);
                    }
                }
                break;

            case "MuMuExtrasInputStatus":
                // core 报告 MuMu 触控增强状态；deferred 表示尚未判定（连接时游戏未渲染），
                // 会在游戏开始渲染后自动转为就绪或确认不可用
                bool wasDeferred = _mumuExtrasInputDeferred;
                _mumuExtrasInputAvailable = details["details"]?["available"]?.ToObject<bool>() ?? false;
                _mumuExtrasInputDeferred = !_mumuExtrasInputAvailable
                    && details["details"]?["deferred"]?.ToObject<bool>() == true;

                // 从挂起恢复就绪（Deferred → Ready）时不会再有 FastestWayToScreencap 回调，就绪提示在这里补上
                if (_mumuExtrasInputAvailable && wasDeferred)
                {
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetString("Asst.Connection.MuMu.FullExtrasReady"),
                        UiLogColor.Rainbow);
                    Instances.CopilotViewModel.AddLog(
                        LocalizationHelper.GetString("Asst.Connection.MuMu.FullExtrasReady"),
                        UiLogColor.Rainbow,
                        showTime: false);
                }

                // 保活开启但触控确认不可用 → 后台保活下无法操作，直接停止。
                // 触发点跟着状态回调走而不是只在连接时检测一次：挂起（deferred）的终态
                // 可能出现在任务执行中，此时也要停止
                if (!_mumuExtrasInputAvailable && !_mumuExtrasInputDeferred
                    && EmulatorHelper.CheckMuMuKeepAlive())
                {
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetString("Asst.Connection.MuMu.KeepAliveOn"),
                        UiLogColor.Error);
                    Instances.CopilotViewModel.AddLog(
                        LocalizationHelper.GetString("Asst.Connection.MuMu.KeepAliveOn"),
                        UiLogColor.Error, showTime: false);
                    Execute.OnUIThreadAsync(async () => {
                        Connected = false;
                        await Instances.TaskQueueViewModel.Stop();
                        Instances.TaskQueueViewModel.SetStopped();
                    });
                }

                break;

            case "ResolutionError":
                Connected = false;
                _lastConnectionError = LocalizationHelper.GetString("Asst.Connection.ResolutionAcquisitionFailure");
                Instances.TaskQueueViewModel.AddLog(_lastConnectionError, UiLogColor.Error);
                break;

            case "Reconnecting":
                Instances.TaskQueueViewModel.AddLog($"{LocalizationHelper.GetString("Asst.Connection.TryToReconnect")} ({Convert.ToUInt32(details!["details"]!["times"]) + 1})", UiLogColor.Error);
                break;

            case "Reconnected":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Connection.ReconnectSuccess"));
                break;

            case "Disconnect":
                Connected = false;
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Connection.ReconnectFailed"), UiLogColor.Error);
                if (_runningState.GetIdle())
                {
                    break;
                }

                if (!AsstStop())
                {
                    _logger.Warning("Failed to stop Asst");
                }

                break;

            case "ScreencapFailed":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Connection.ScreencapFailed"), UiLogColor.Error);
                break;

            case "TouchModeNotAvailable":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Connection.TouchModeNotAvailable"), UiLogColor.Error);
                Connected = false;
                break;

            case "FastestWayToScreencap":
                {
                    string costString = details["details"]?["cost"]?.ToString() ?? "???";
                    string method = details["details"]?["method"]?.ToString() ?? "???";
                    SettingsViewModel.ConnectSettings.ScreencapMethod = method;

                    List<(string Method, string Cost)>? screencapAlternatives = null;
                    var alternativesToken = details["details"]?["alternatives"];
                    if (alternativesToken is JArray { Count: > 1 } arr)
                    {
                        screencapAlternatives = arr.Select(item => {
                            string method1 = item?["method"]?.ToString() ?? "???";
                            string cost1 = item?["cost"]?.ToString() ?? "???";
                            return (method1, cost1);
                        }).ToList();
                    }

                    StringBuilder fastestScreencapStringBuilder = new();
                    string color = UiLogColor.Trace;
                    bool costParsed = int.TryParse(costString, out var timeCost);
                    if (costParsed)
                    {
                        switch (timeCost)
                        {
                            case > 800:
                                costString = timeCost.ToString("#,#");
                                color = UiLogColor.Warning;
                                break;

                            case > 400:
                                color = UiLogColor.Warning;
                                break;
                        }
                    }
                    else
                    {
                        color = UiLogColor.Error;
                    }

                    var needToStop = false;
                    switch (SettingsViewModel.ConnectSettings.ConnectConfig)
                    {
                        case ConnectConfig.MuMuEmulator12:

                            // 非 MuMu 触控不会上报 MuMuExtrasInputStatus，在此补查保活
                            // MuMu 触控增强仍由状态回调判定
                            if (SettingsViewModel.ConnectSettings.TouchMode != TouchMode.MumuExtras
                                && EmulatorHelper.CheckMuMuKeepAlive())
                            {
                                Instances.TaskQueueViewModel.AddLog(
                                    LocalizationHelper.GetString("Asst.Connection.MuMu.KeepAliveOn"),
                                    UiLogColor.Error);
                                Instances.CopilotViewModel.AddLog(
                                    LocalizationHelper.GetString("Asst.Connection.MuMu.KeepAliveOn"),
                                    UiLogColor.Error, showTime: false);
                                needToStop = true;
                            }

                            if (SettingsViewModel.ConnectSettings.ExtraConfig is not MuMu12Extra muMu12 || !muMu12.Enable)
                            {
                                break;
                            }

                            if (method != "MumuExtras")
                            {
                                var mumuExtrasMsg = string.IsNullOrEmpty(muMu12.EmulatorPath)
                                    ? LocalizationHelper.GetString("Connection.MuMu.EmulatorPathEmptyError")
                                    : LocalizationHelper.GetString("Connection.MuMu.ExtrasNotEnabledMessage");
                                Instances.TaskQueueViewModel.AddLog(mumuExtrasMsg, UiLogColor.Error);
                                Instances.CopilotViewModel.AddLog(mumuExtrasMsg, UiLogColor.Error, showTime: false);
                                needToStop = true;
                            }
                            else if (timeCost < 100)
                            {
                                color = UiLogColor.MuMuSpecialScreenshot;

                                // 截图 + 触控均生效，完整增强就绪
                                if (_mumuExtrasInputAvailable)
                                {
                                    Instances.TaskQueueViewModel.AddLog(
                                        LocalizationHelper.GetString("Asst.Connection.MuMu.FullExtrasReady"),
                                        UiLogColor.Rainbow);
                                }
                            }

                            break;

                        case ConnectConfig.LDPlayer:
                            if (SettingsViewModel.ConnectSettings.ExtraConfig is not LDPlayerExtra ldPlayer || !ldPlayer.Enable)
                            {
                                break;
                            }

                            if (method != "LDExtras")
                            {
                                var ldExtrasMsg = string.IsNullOrEmpty(ldPlayer.EmulatorPath)
                                    ? LocalizationHelper.GetString("Connection.LdPlayer.EmulatorPathEmptyError")
                                    : LocalizationHelper.GetString("Connection.LdPlayer.ExtrasNotEnabledMessage");
                                Instances.TaskQueueViewModel.AddLog(ldExtrasMsg, UiLogColor.Error);
                                Instances.CopilotViewModel.AddLog(ldExtrasMsg, UiLogColor.Error, showTime: false);
                                needToStop = true;
                            }
                            else if (timeCost < 100)
                            {
                                color = UiLogColor.LdSpecialScreenshot;
                            }

                            break;

                        case ConnectConfig.ModAVD:
                            // 根目录为空时只用 ADB 截图，不提示
                            if (SettingsViewModel.ConnectSettings.ExtraConfig is ModAvdExtra { RootPath: not "" } && method != "ModAvdExtras")
                            {
                                var modAvdExtrasMsg = LocalizationHelper.GetString("Connection.ModAVD.ExtrasNotEnabledMessage");
                                Instances.TaskQueueViewModel.AddLog(modAvdExtrasMsg, UiLogColor.Error);
                                Instances.CopilotViewModel.AddLog(modAvdExtrasMsg, UiLogColor.Error, showTime: false);
                                needToStop = true;
                            }

                            break;

                        case ConnectConfig.ARPS:
                            if (method != "ARPS")
                            {
                                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.ARPS.NotEnabledMessage"), UiLogColor.Error);
                                Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Connection.ARPS.NotEnabledMessage"), UiLogColor.Error, showTime: false);
                                needToStop = true;
                            }

                            break;
                    }

                    // 按实际最快截图方式判定：WsaExtras 耗时 < 100ms 时着专属色，不参与 needToStop 以免误停任务。
                    if (costParsed && method == "WsaExtras" && timeCost < 100)
                    {
                        color = UiLogColor.WsaSpecialScreenshot;
                    }

                    fastestScreencapStringBuilder.Insert(0, LocalizationHelper.GetStringFormat("Asst.Connection.FastestWayToScreencap", costString, method));
                    var fastestScreencapString = fastestScreencapStringBuilder.ToString();
                    SettingsViewModel.ConnectSettings.ScreencapTestCost = fastestScreencapString;
                    if (SettingsViewModel.ConnectSettings.IsPCConnectConfig)
                    {
                        SettingsViewModel.ConnectSettings.TestLinkInfo = fastestScreencapString;
                    }

                    Instances.TaskQueueViewModel.AddLog(fastestScreencapString, color, toolTip: screencapAlternatives.CreateScreencapTooltip());
                    Instances.CopilotViewModel.AddLog(fastestScreencapString, color, showTime: false);

                    // 保活与触控不兼容或截图增强未生效时停止任务
                    if (needToStop)
                    {
                        Execute.OnUIThreadAsync(async () => {
                            Connected = false;
                            await Instances.TaskQueueViewModel.Stop();
                            Instances.TaskQueueViewModel.SetStopped();
                        });
                    }
                }

                break;

            case "ScreencapCost":
                HandleScreencapCost(
                    details["details"]?["min"]?.ToString() ?? "???",
                    details["details"]?["avg"]?.ToString() ?? "???",
                    details["details"]?["max"]?.ToString() ?? "???");
                break;

            case "EmulatorFPS":
                var fpsValue = details["details"]?["fps"]?.ToString() ?? "???";
                if (!int.TryParse(fpsValue, out var fpsInt))
                {
                    break;
                }

                if (fpsInt <= 0)
                {
                    break;
                }

                if (fpsInt < 30)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.EmulatorFps.ErrorTip", fpsInt), UiLogColor.Error);
                    Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.EmulatorFps.ErrorTip", fpsInt), UiLogColor.Error, showTime: false);
                }
                else if (fpsInt < 60)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.EmulatorFps.WarningTip", fpsInt), UiLogColor.Warning);
                    Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.EmulatorFps.WarningTip", fpsInt), UiLogColor.Warning, showTime: false);
                }
                else if (fpsInt > 60 && !HasPrintedFpsHighTip)
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.EmulatorFps.HighTip", fpsInt), UiLogColor.Warning);
                    Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.EmulatorFps.HighTip", fpsInt), UiLogColor.Warning, showTime: false);
                    HasPrintedFpsHighTip = true;
                }

                break;
        }
    }

    private DispatcherTimer? _sanityRecoveryTimer;

    private void OnSanityRecoveryTimer(object? sender, EventArgs e)
    {
        if (FightSetting.SanityReport is not null)
        {
            var sanityReport = LocalizationHelper.GetString("Asst.Fight.SanityReport");
            var recoveryTime = FightSetting.SanityReport.ReportTime.AddMinutes(FightSetting.SanityReport.SanityCurrent < FightSetting.SanityReport.SanityMax ? (FightSetting.SanityReport.SanityMax - FightSetting.SanityReport.SanityCurrent) * 6 : 0);
            sanityReport = sanityReport.Replace("{DateTime}", recoveryTime.ToString("yyyy-MM-dd HH:mm")).Replace("{TimeDiff}", (recoveryTime - DateTimeOffset.Now).ToString(@"h\h\ m\m"));
            ToastNotification.ShowDirect(sanityReport);
        }

        DisposeTimer();
    }

    public void DisposeTimer()
    {
        if (_sanityRecoveryTimer is null)
        {
            return;
        }

        _sanityRecoveryTimer.Stop();
        _sanityRecoveryTimer.Tick -= OnSanityRecoveryTimer;
        _sanityRecoveryTimer = null;
    }

    private void HandleScreencapCost(string min, string avg, string max)
    {
        var currentTime = DateTimeOffset.Now.ToString("HH:mm:ss");
        SettingsViewModel.ConnectSettings.ScreencapCost = LocalizationHelper.GetStringFormat("Asst.Connection.ScreencapCost", min, avg, max, currentTime);

        if (!int.TryParse(avg, out var avgInt))
        {
            return;
        }

        if (!HasPrintedScreencapWarning && !SettingsViewModel.ConnectSettings.IsPCConnectConfig)
        {
            static void AddLog(string message, string color)
            {
                Instances.TaskQueueViewModel.AddLog(message, color);
                Instances.CopilotViewModel.AddLog(message, color, showTime: false);
                HasPrintedScreencapWarning = true;
            }

            switch (avgInt)
            {
                // 日志提示
                case >= 800:
                    AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.FastestWayToScreencap.ErrorTip", avgInt), UiLogColor.Warning);
                    break;

                case >= 400:
                    AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.FastestWayToScreencap.WarningTip", avgInt), UiLogColor.Warning);
                    break;

                default:
                    {
                        // 高配电脑未开截图增强时耗时也常在 100ms 以上，此档不告警，仅提示可优化
                        if (avgInt >= 100 && SettingsViewModel.ConnectSettings.ScreencapMethod is not ("MumuExtras" or "LDExtras" or "ModAvdExtras" or "WsaExtras" or "ARPS"))
                        {
                            AddLog(LocalizationHelper.GetStringFormat("Asst.Connection.FastestWayToScreencap.InfoTip", avgInt), UiLogColor.Info);
                        }

                        break;
                    }
            }
        }

        switch (avgInt)
        {
            case >= 800:
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.SnapshotChallenge1);
                break;

            case >= 400:
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.SnapshotChallenge2);
                break;

            default:
                AchievementTrackerHelper.Instance.Unlock(AchievementIds.SnapshotChallenge3);

                if (avgInt < 100)
                {
                    AchievementTrackerHelper.Instance.Unlock(AchievementIds.SnapshotChallenge4);
                }

                if (avgInt < 10)
                {
                    AchievementTrackerHelper.Instance.Unlock(AchievementIds.SnapshotChallenge5);
                }

                if (avgInt < 5)
                {
                    AchievementTrackerHelper.Instance.Unlock(AchievementIds.SnapshotChallenge6);
                }

                break;
        }
    }

    private void ProcTaskChainMsg(AsstMsg msg, JObject details)
    {
        string taskChain = details["taskchain"]?.ToString() ?? string.Empty;
        AsstTaskId taskId = details["taskid"]?.ToObject<AsstTaskId>() ?? 0;
        switch (taskChain)
        {
            case "CloseDown":
                return;

            case "Recruit":
                {
                    if (msg == AsstMsg.TaskChainError)
                    {
                        Instances.ToolboxViewModel.RecruitInfo = LocalizationHelper.GetString("Asst.Recruit.IdentifyTheMistakes");
                        ToastNotification.ShowDirect(LocalizationHelper.GetString("Asst.Recruit.IdentifyTheMistakes"));
                    }

                    break;
                }
        }

        bool isCopilotTaskChain = taskChain is "Copilot" or "SSSCopilot";

        switch (msg)
        {
            case AsstMsg.TaskChainStopped:
                {
                    // 手动停止、掉线、强制定时启动统一走到这里，把未定稿的作战日报 session 定稿
                    DailyReportCollector.OnQueueStopped();
                    Instances.TaskQueueViewModel.SetStopped();
                }

                // UpdateTaskStatus(taskId, TaskStatus.Completed);
                _tasksStatus.Clear();
                _taskChainStartTimes.Clear();
                break;

            case AsstMsg.TaskChainError:
                {
                    _taskChainStartTimes.Remove(taskId);
                    UpdateTaskStatus(taskId, TaskStatus.Error);

                    // details.details.error 为 Core 侧 TaskExceptionKind 名，普通识别错误无此字段
                    var exceptionKind = details["details"]?["error"]?.ToString();
                    var task = FindQueueTask(taskId);
                    var taskName = task?.NameOrTaskType ?? LocalizationHelper.GetString(TaskChainLocalizationKey(taskChain));
                    taskName += GetMultiChainTaskNameSuffix(task, taskChain, taskId);
                    if (exceptionKind == "GpuDeviceRemoved")
                    {
                        Bootstrapper.MarkRequiresRestart();
                    }

                    var log = exceptionKind switch {
                        "OutOfMemory" => LocalizationHelper.GetStringFormat("Asst.TaskQueue.OutOfMemory", taskName),
                        "GpuDeviceRemoved" => LocalizationHelper.GetStringFormat("Asst.TaskQueue.GpuDeviceRemoved", taskName),
                        _ => LocalizationHelper.GetString("Asst.TaskQueue.TaskError") + taskName,
                    };
                    void DisplayErrorLog() => Instances.TaskQueueViewModel.DisplayLog(log, UiLogColor.Error,
                        updateCardImage: true, fetchLatestImage: true, useCardImageAsToolTip: true);

                    if (isCopilotTaskChain)
                    {
                        DisplayErrorLog();
                        Instances.NotificationService.Notify(NotificationSource.Copilot, new(NotificationKind.TaskError, log, log),
                            UiLogColor.Error, logContent: LocalizationHelper.GetString("TaskQueue.CombatError"));
                        AchievementTrackerHelper.Instance.Unlock(AchievementIds.CopilotError);
                    }
                    else
                    {
                        Instances.NotificationService.Notify(NotificationSource.TaskQueue, new(NotificationKind.TaskError, log, log),
                            UiLogColor.Error, display: DisplayErrorLog);
                    }

                    break;
                }

            case AsstMsg.TaskChainStart:
                {
                    _taskChainStartTimes[taskId] = Stopwatch.GetTimestamp();
                    var task = FindQueueTask(taskId);
                    var taskName = task?.NameOrTaskType ?? $"({LocalizationHelper.GetString(TaskChainLocalizationKey(taskChain))})";
                    taskName += GetMultiChainTaskNameSuffix(task, taskChain, taskId);
                    Instances.TaskQueueViewModel.AddLogSection(LocalizationHelper.GetString("Asst.TaskQueue.StartTask") + taskName, decoratePlainText: false);
                    _logger.Information("Start Task Chain: {TaskChain}, Task ID: {TaskId}", taskChain, taskId);
                    UpdateTaskStatus(taskId, TaskStatus.InProgress);

                    // LinkStart 按钮也会修改，但小工具中的日志源需要在这里修改
                    Instances.OverlayViewModel.LogItemsSource = (taskChain is "Copilot" or "SSSCopilot")
                        ? Instances.CopilotViewModel.LogItemViewModels
                        : Instances.TaskQueueViewModel.LogItemViewModels;

                    break;
                }

            case AsstMsg.TaskChainCompleted:
                {
                    var completionLog = LocalizationHelper.GetString("Asst.TaskQueue.CompleteTask");
                    var taskTimeLog = _taskChainStartTimes.Remove(taskId, out var startTime)
                        ? LocalizationHelper.GetStringFormat("Asst.TaskQueue.TaskTime", Stopwatch.GetElapsedTime(startTime).ToString(@"h\h\ m\m\ s\s"))
                        : string.Empty;
                    UpdateTaskStatus(taskId, TaskStatus.Completed);

                    var task = FindQueueTask(taskId);
                    switch (taskChain)
                    {
                        case "Infrast":
                            {
                                if (task is InfrastTask infrastTask)
                                {
                                    InfrastTaskUserControlModel.IncreaseCustomInfrastPlanIndex(infrastTask);
                                }
                                break;
                            }
                    }

                    var taskName = task?.NameOrTaskType ?? $"({LocalizationHelper.GetString(TaskChainLocalizationKey(taskChain))})";
                    taskName += GetMultiChainTaskNameSuffix(task, taskChain, taskId);
                    completionLog += taskName + taskTimeLog;
                    if (taskChain == "Fight" && FightSetting.SanityReport is not null)
                    {
                        var sanityLog = "\n" + LocalizationHelper.GetStringFormat("Asst.Fight.CurrentSanity", FightSetting.SanityReport.SanityCurrent, FightSetting.SanityReport.SanityMax);
                        Instances.TaskQueueViewModel.AddLog(completionLog + sanityLog);

                        if (FightSetting.SanityReport.SanityCurrent == 0)
                        {
                            AchievementTrackerHelper.Instance.Unlock(AchievementIds.SanityPlanner);
                        }
                    }
                    else
                    {
                        Instances.TaskQueueViewModel.AddLog(completionLog);
                    }

                    _logger.Information("Completed Task Chain: {TaskChain}, Task ID: {TaskId}", taskChain, taskId);

                    if (isCopilotTaskChain)
                    {
                        AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.UseCopilotGroup);
                    }

                    break;
                }

            case AsstMsg.TaskChainExtraInfo:
                {
                    var what = details["what"]?.ToString();
                    var why = details["why"]?.ToString();

                    switch (what)
                    {
                        case "RoutingRestart":
                            string msgText = string.Empty;
                            switch (why)
                            {
                                case "TooManyBattlesAhead":
                                    var cost = details["node_cost"]?.ToString() ?? "?";
                                    msgText = LocalizationHelper.GetStringFormat("Asst.Roguelike.RoutingRestartTooManyBattles", cost);
                                    break;
                            }

                            Instances.TaskQueueViewModel.AddLog(msgText, UiLogColor.Warning);
                            break;
                    }

                    break;
                }

            case AsstMsg.AllTasksCompleted:
                var taskList = details["finished_tasks"]?.ToObject<AsstTaskId[]>();

                // 完成判定按发起归属而非 _tasksStatus 条目类型推断：条目 Type 与队列任务脱节
                // （更新数据/仓库维护展开的链不在白名单、copilot 启动失败残留条目误判轮次归属）。
                // 归属快照须在 SetIdle(true) 清零之前取得
                var runOwner = _runningState.Owner;
                if (runOwner == RunOwner.Copilot)
                {
                    if (SettingsViewModel.GameSettings.CopilotWithScript)
                    {
                        // 与手动停止入口共享发射权（copilot 日志走下方 AddLog，不进任务日志）
                        _ = Instances.TaskQueueViewModel.RunStopScriptOnceAsync(showLog: false);
                        if (SettingsViewModel.GameSettings.CanRunScript(GameSettingsUserControlModel.EndWithScriptKey))
                        {
                            Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString(GameSettingsUserControlModel.EndWithScriptKey));
                        }
                    }
                }

                bool buyWine = _tasksStatus.Any(t => t.Value.Type == TaskType.Mall) && Instances.SettingsViewModel.DidYouBuyWine();

                // 失败名单复用 ｢出错时跳过完成后动作｣ 的记录（TaskChainError 时点快照，自带任务名与多链后缀），
                // 同样覆盖 RemoteControlService 等绕过 LinkStartWithTasks 的启动入口；名单在下一轮开始时才清空，此处仍可读
                var failedTaskNames = Instances.TaskQueueViewModel.TaskItemViewModels.Where(i => i.StatusDisplay == TaskItemStatus.Error).Select(i => i.Name).ToArray();
                bool hasTaskErrors = failedTaskNames.Length > 0;
                _tasksStatus.Clear();
                _taskChainStartTimes.Clear();

                Instances.TaskQueueViewModel.ResetAllTemporaryVariable();
                var postActionToken = Instances.TaskQueueViewModel.CapturePostActionToken();
                _runningState.SetIdle(true);

                if (runOwner == RunOwner.TaskQueue && taskList?.Length > 0)
                {
                    var dateTimeNow = DateTimeOffset.Now;
                    var diffTaskTime = (dateTimeNow - StartTaskTime).ToString(@"h\h\ m\m\ s\s");

                    var allTaskCompleteTitle = hasTaskErrors ?
                        LocalizationHelper.GetStringFormat("Asst.TaskQueue.CompletedWithErrors", string.Join(", ", failedTaskNames), diffTaskTime) :
                        LocalizationHelper.GetStringFormat("Asst.TaskQueue.AllTasksComplete", diffTaskTime);
                    var sanityReport = string.Empty;

                    var configurationPreset = ConfigFactory.Root.Current;

                    var allTaskCompleteMessage = LocalizationHelper.GetString("Asst.TaskQueue.AllTaskCompleteContent");
                    allTaskCompleteMessage = allTaskCompleteMessage
                        .Replace("{DateTime}", dateTimeNow.ToString("yyyy-MM-dd HH:mm:ss"))
                        .Replace("{Preset}", configurationPreset)
                        .Replace("{TimeDiff}", diffTaskTime);

                    var allTaskCompleteLog = allTaskCompleteTitle;

                    if (FightSetting.SanityReport is not null)
                    {
                        var recoveryTime = FightSetting.SanityReport.ReportTime.AddMinutes(FightSetting.SanityReport.SanityCurrent < FightSetting.SanityReport.SanityMax ? (FightSetting.SanityReport.SanityMax - FightSetting.SanityReport.SanityCurrent) * 6 : 0);
                        sanityReport = LocalizationHelper.GetString("Asst.Fight.SanityReport").Replace("{DateTime}", recoveryTime.ToString("yyyy-MM-dd HH:mm")).Replace("{TimeDiff}", (recoveryTime - DateTimeOffset.Now).ToString(@"h\h\ m\m"));

                        allTaskCompleteLog = allTaskCompleteLog + Environment.NewLine + sanityReport;
                        if (_sanityRecoveryTimer is not null)
                        {
                            DisposeTimer();
                        }

                        var interval = recoveryTime - DateTimeOffset.Now.AddMinutes(6);
                        if (interval > TimeSpan.Zero)
                        {
                            _sanityRecoveryTimer = new DispatcherTimer {
                                Interval = interval,
                            };
                            _sanityRecoveryTimer.Tick += OnSanityRecoveryTimer;
                            _sanityRecoveryTimer.Start();
                        }
                    }

                    // 出错时保留完成上下文（时间/配置等）再附错误清单，避免通知正文只剩清单
                    var allTaskCompleteContent = hasTaskErrors
                        ? allTaskCompleteMessage + Environment.NewLine + BuildTaskErrorSummaryLog(failedTaskNames)
                        : allTaskCompleteMessage;
                    var notificationContent = string.IsNullOrEmpty(sanityReport)
                        ? allTaskCompleteContent
                        : allTaskCompleteContent + Environment.NewLine + sanityReport;
                    AddTaskCompletionLog(allTaskCompleteLog, hasTaskErrors,
                        new(hasTaskErrors ? NotificationKind.TaskCompleteWithErrors : NotificationKind.TaskComplete, allTaskCompleteTitle, notificationContent));

                    if (DateTime.UtcNow.ToYjDate().IsAprilFoolsDay())
                    {
                        if (Application.Current.MainWindow?.DataContext is RootViewModel rvm)
                        {
                            rvm.GifVisibility = true;
                            rvm.ChangeGif();
                        }
                    }

                    // Instances.TaskQueueViewModel.CheckAndShutdown();
                    _ = Instances.TaskQueueViewModel.CheckAfterCompleted(hasTaskErrors, postActionToken);

                    if (Instances.OverlayViewModel.IsCreated)
                    {
                        AchievementTrackerHelper.Instance.Unlock(AchievementIds.LogSupervisor);
                    }
                }
                else if (runOwner == RunOwner.Copilot)
                {
                    var message = LocalizationHelper.GetString("Asst.TaskQueue.CompleteTask") + LocalizationHelper.GetString(TaskChainLocalizationKey(taskChain));
                    Instances.NotificationService.Notify(NotificationSource.Copilot, new(NotificationKind.TaskComplete, message, message));
                }

                if (buyWine)
                {
                    Instances.SettingsViewModel.LastBuyWineTime = DateTimeOffset.UtcNow.ToYjDateTime();

                    // 非阻塞 Dialog：喝醉提示，用户点确认后再切换到 Pallas 语言
                    SettingsViewModel.ShowEasterEggDialog(
                        LocalizationHelper.GetString("EasterEgg.Burping"),
                        LocalizationHelper.GetString("EasterEgg.DrunkAndStaggering"),
                        LocalizationHelper.GetString("Common.Ok"),
                        () => Instances.SettingsViewModel.GetDrunk());
                }

                break;

            case AsstMsg.InternalError:
                break;

            case AsstMsg.InitFailed:
                break;

            case AsstMsg.ConnectionInfo:
                break;

            case AsstMsg.AsyncCallInfo:
                break;

            case AsstMsg.Destroyed:
                break;

            case AsstMsg.SubTaskError:
                break;

            case AsstMsg.SubTaskStart:
                break;

            case AsstMsg.SubTaskCompleted:
                break;

            case AsstMsg.SubTaskExtraInfo:
                break;

            case AsstMsg.SubTaskStopped:
                break;

            default:
                throw new ArgumentOutOfRangeException(nameof(msg), msg, null);
        }
    }

    private static BaseTask? FindQueueTask(AsstTaskId taskId)
    {
        if (taskId <= 0)
        {
            return null;
        }

        var index = Instances.TaskQueueViewModel.TaskItemViewModels.FirstOrDefault(i => i.TaskIds.Contains(taskId))?.Index ?? -1;
        return index >= 0 && index < ConfigFactory.CurrentConfig.TaskQueue.Count
            ? ConfigFactory.CurrentConfig.TaskQueue[index]
            : null;
    }

    /// <summary>
    /// 库存保持与更新用户数据在一个任务项里拼接多条独立任务链，默认日志任务名全部相同，需按链区分：
    /// 更新用户数据按链型追加半角括号功能名；库存保持 plan 链按 taskId 反查 PlanList 追加 " #N"、识别仓库链追加功能名，其余任务返回空串。
    /// </summary>
    private static string GetMultiChainTaskNameSuffix(BaseTask? task, string taskChain, int taskId)
    {
        if (task is UserDataUpdateTask)
        {
            return taskChain is "OperBox" or "Depot" ? $" ({LocalizationHelper.GetString(TaskChainLocalizationKey(taskChain))})" : string.Empty;
        }

        if (task is not DepotMaintainTask depot)
        {
            return string.Empty;
        }

        var planIndex = depot.PlanList.FindIndex(p => p.TaskId == taskId);
        if (planIndex >= 0)
        {
            return $" #{planIndex + 1}";
        }

        return taskChain == "Depot" ? $" ({LocalizationHelper.GetString("Depot.Title")})" : string.Empty;
    }

    private static void ProcSubTaskMsg(AsstMsg msg, JObject details)
    {
        // 下面几行注释暂时没用到，先注释起来...
        // string taskChain = details["taskchain"].ToString();
        // string classType = details["class"].ToString();
        switch (msg)
        {
            case AsstMsg.SubTaskError:
                ProcSubTaskError(details);
                break;

            case AsstMsg.SubTaskStart:
                ProcSubTaskStart(details);
                break;

            case AsstMsg.SubTaskCompleted:
                ProcSubTaskCompleted(details);
                break;

            case AsstMsg.SubTaskExtraInfo:
                ProcSubTaskExtraInfo(details);
                break;

            case AsstMsg.InternalError:
                break;

            case AsstMsg.InitFailed:
                break;

            case AsstMsg.ConnectionInfo:
                break;

            case AsstMsg.AllTasksCompleted:
                break;

            case AsstMsg.TaskChainError:
                break;

            case AsstMsg.TaskChainStart:
                break;

            case AsstMsg.TaskChainCompleted:
                break;

            case AsstMsg.TaskChainExtraInfo:
                break;

            case AsstMsg.TaskChainStopped:
                break;

            case AsstMsg.SubTaskStopped:
                break;

            default:
                throw new ArgumentOutOfRangeException(nameof(msg), msg, null);
        }
    }

    // 停止任务队列并恢复等待状态；仅应在 UI 线程调用（ProcSubTaskError 由回调统一投递至 UI 线程）。
    // fire-and-forget：Stop 内部自行处理停止失败，异常不打断回调链
    private static async Task StopTaskQueueAsync()
    {
        await Instances.TaskQueueViewModel.Stop();
        Instances.TaskQueueViewModel.SetStopped();
    }

    private static void ProcSubTaskError(JObject details)
    {
        string subTask = details["subtask"]?.ToString() ?? string.Empty;
        AsstTaskId taskId = details["taskid"]?.ToObject<AsstTaskId>() ?? 0;
        switch (subTask)
        {
            case "StartGameTask":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.FailedToOpenClient"), UiLogColor.Error);
                break;

            case "StopGameTask":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.PostAction.CloseArknightsFailed"), UiLogColor.Error);
                break;

            case "AutoRecruitTask":
                {
                    var whyStr = details.TryGetValue("why", out var why) ? why.ToString() : LocalizationHelper.GetString("Asst.TaskQueue.ErrorOccurred");
                    Instances.TaskQueueViewModel.AddLog(GetLocalizedWhy(whyStr) + ", " + LocalizationHelper.GetString("Asst.TaskQueue.HasReturned"), UiLogColor.Error);
                    break;
                }

            case "RecognizeDrops":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Drop.RecognitionError"), UiLogColor.Error);
                break;

            case "DepotRecognitionTask":
                {
                    if (details["what"]?.ToString() != "DepotTemplateLoadError")
                    {
                        break;
                    }

                    var itemIds = details["details"]?["item_ids"]?.Values<string>().Where(id => !string.IsNullOrEmpty(id)) ?? [];
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("Depot.TemplateLoadError", string.Join(", ", itemIds)),
                        UiLogColor.Error);

                    // 模板损坏按资源损坏处理：先置标志拦截任务，再弹修复弹窗
                    if (!Bootstrapper.IsResourceBroken)
                    {
                        Bootstrapper.MarkResourceBroken();
                        Task.Run(ShowResourceBrokenPrompt);
                    }

                    _ = StopTaskQueueAsync();

                    break;
                }

            case "ProcessTask":
                {
                    if (details["what"]?.ToString() != "UnknownTask")
                    {
                        // 访问好友失败被忽略、任务链仍报完成，单独提示（只认最外层 VisitBegin）
                        if (details["taskchain"]?.ToString() == "Mall"
                            && details["first"]?.Values<string>().Contains("VisitBegin") == true)
                        {
                            Instances.TaskQueueViewModel.AddLog(
                                LocalizationHelper.GetString("Asst.TaskQueue.TaskError") + LocalizationHelper.GetString("Mall.Visiting"),
                                UiLogColor.Warning);
                        }

                        break;
                    }

                    var tasks = details["details"]?["tasks"]?.Values<string>().Where(t => !string.IsNullOrEmpty(t)) ?? [];
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("Asst.TaskQueue.UnknownTaskInChain", string.Join(", ", tasks)),
                        UiLogColor.Error);

                    // 匹配列表引用未定义任务名说明资源与代码不匹配，按资源损坏处理：
                    // 置标志拦截弹窗期间新触发的任务，停止当前队列剩余任务，再弹修复引导
                    if (!Bootstrapper.IsResourceBroken)
                    {
                        Bootstrapper.MarkResourceBroken();
                        Task.Run(ShowResourceBrokenPrompt);
                    }

                    _ = StopTaskQueueAsync();

                    break;
                }

            case "ReportToPenguinStats":
                {
                    var why = details["why"]!.ToString();

                    // 剿灭放弃上传企鹅物流的特殊处理
                    Instances.AsstProxy.TasksStatus.TryGetValue(taskId, out var value);
                    if (value is { Type: TaskType.Fight }
                        && Instances.TaskQueueViewModel.TaskItemViewModels.FirstOrDefault(i => i.TaskIds.Contains(taskId))?.Index is int index and > -1
                        && index <= ConfigFactory.CurrentConfig.TaskQueue.Count
                        && ConfigFactory.CurrentConfig.TaskQueue[index] is Configuration.Single.MaaTask.FightTask fight
                        && string.Equals(FightTaskUserControlModel.GetFightStage(fight.StagePlan), FightTaskUserControlModel.AnnihilationName, StringComparison.OrdinalIgnoreCase))
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.Annihilation.Stage") + ", " + LocalizationHelper.GetString("Asst.Drop.GiveUpUploadingPenguins"));
                        break;
                    }

                    Instances.TaskQueueViewModel.AddLog(GetLocalizedWhy(why) + ", " + LocalizationHelper.GetString("Asst.Drop.GiveUpUploadingPenguins"), UiLogColor.Warning);
                    break;
                }

            case "CheckStageValid":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.TheEx"), UiLogColor.Error);
                break;

            case "BattleFormationTask":
                {
                    var why = details.TryGetValue("why", out var whyObj) ? whyObj.ToString() : string.Empty;
                    if (why == "OperatorMissing")
                    {
                        var missingOpers = details["details"]?["opers"]?.ToObject<Dictionary<string, JArray>>();
                        var str = new StringBuilder();
                        if (missingOpers is not null)
                        {
                            foreach (var (groupName, opers) in missingOpers)
                            {
                                if (opers.Count == 1)
                                {
                                    str.AppendLine($"{groupName}");
                                    continue;
                                }
                                else
                                {
                                    var operList = opers.Cast<dynamic>().ToList(); // 确保 opers 是动态类型
                                    str.AppendLine($"{groupName}=> {string.Join(" / ", operList.Select(i => i.name).ToList())}");
                                }
                            }
                        }

                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.MissingOperators", str.ToString()), UiLogColor.Error, showTime: false);

                        if (missingOpers is not null && missingOpers.Count >= 2)
                        {
                            AchievementTrackerHelper.Instance.Unlock(AchievementIds.Irreplaceable);
                        }
                    }
                    else if (why == "SSSToolMenInsufficient")
                    {
                        var role = details["details"]?["role"]?.ToString() ?? string.Empty;
                        var roleName = Enum.TryParse<OperatorRole>(role, true, out var roleEnum)
                            ? LocalizationHelper.GetString(roleEnum.LocalizationKey())
                            : role;
                        var location = details["details"]?["location"]?.ToString() ?? string.Empty;
                        var locationName = location switch {
                            "high" => LocalizationHelper.GetString("Copilot.ToolMenHigh"),
                            "any" => LocalizationHelper.GetString("Copilot.ToolMenAny"),
                            _ => LocalizationHelper.GetString("Copilot.ToolMenGround"),
                        };
                        var required = details["details"]?["required"]?.ToObject<int>() ?? 0;
                        var found = details["details"]?["found"]?.ToObject<int>() ?? 0;
                        Instances.CopilotViewModel.AddLog(
                            LocalizationHelper.GetStringFormat("Asst.Copilot.SSSToolMenInsufficient", roleName, locationName, required, found),
                            UiLogColor.Error,
                            showTime: false);
                    }
                    break;
                }
            case "CopilotTask":
                {
                    var what = details["what"]?.ToString() ?? string.Empty;
                    if (what == "OperatorPrecheckUnmatched")
                    {
                        var missingOpers = details["details"]?["opers"]?.ToObject<Dictionary<string, JArray>>();
                        var str = new StringBuilder();
                        if (missingOpers is not null)
                        {
                            foreach (var (groupName, opers) in missingOpers)
                            {
                                if (opers.Count == 1)
                                {
                                    str.AppendLine($"{groupName}");
                                    continue;
                                }
                                else
                                {
                                    var operList = opers.Cast<dynamic>().ToList(); // 确保 opers 是动态类型
                                    str.AppendLine($"{groupName}=> {string.Join(" / ", operList.Select(i => i.name).ToList())}");
                                }
                            }
                        }

                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.MissingOperators", str.ToString()), UiLogColor.Error, showTime: false);

                        if (missingOpers is not null && missingOpers.Count >= 2)
                        {
                            AchievementTrackerHelper.Instance.Unlock(AchievementIds.Irreplaceable);
                        }
                    }
                    if (what == "UserAdditionalOperInvalid")
                    {
                        var operName = details["details"]?["name"]?.ToString();
                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.UserAdditionalNameInvalid", operName ?? string.Empty), UiLogColor.Error, showTime: false);
                    }
                    if (what == "CopilotFileReadError")
                    {
                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Copilot.FileReadError"), UiLogColor.Error, showTime: false);
                    }
                    if (what == "OperboxDataParseFailed")
                    {
                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.OperboxDataParseFailed"), UiLogColor.Error, showTime: false);
                    }
                    break;
                }
            case "MultiCopilotTask":
                {
                    var what = details["what"]?.ToString() ?? string.Empty;
                    if (what == "CopilotStageNotSupported")
                    {
                        var stageName = details["details"]?["stage_name"]?.ToString();
                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.UnsupportedStages", stageName ?? string.Empty), UiLogColor.Error, showTime: false);
                    }
                    break;
                }
            case "SSSCopilotTask":
                {
                    var what = details["what"]?.ToString() ?? string.Empty;
                    if (what == "OperboxDataParseFailed")
                    {
                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.OperboxDataParseFailed"), UiLogColor.Error, showTime: false);
                    }
                    else if (what == "SSSFormationCountInsufficient")
                    {
                        var required = details["details"]?["required"]?.ToObject<int>() ?? 20;
                        var configured = details["details"]?["configured"]?.ToObject<int>() ?? 0;
                        var missing = details["details"]?["missing"]?.ToObject<int>() ?? Math.Max(0, required - configured);
                        Instances.CopilotViewModel.AddLog(
                            LocalizationHelper.GetStringFormat("Asst.Copilot.SSSFormationCountInsufficient", required, configured, missing),
                            UiLogColor.Error,
                            showTime: false);
                    }
                    else if (what == "SSSFormationCountExceeded")
                    {
                        var required = details["details"]?["required"]?.ToObject<int>() ?? 20;
                        var configured = details["details"]?["configured"]?.ToObject<int>() ?? 0;
                        var excess = details["details"]?["excess"]?.ToObject<int>() ?? Math.Max(0, configured - required);
                        Instances.CopilotViewModel.AddLog(
                            LocalizationHelper.GetStringFormat("Asst.Copilot.SSSFormationCountExceeded", required, configured, excess),
                            UiLogColor.Error,
                            showTime: false);
                    }
                    break;
                }
        }
    }

    /// <summary>
    /// 将 Core 回调的 why 值映射为本地化文本；未收录的值原样返回，Core 新增原因时不至于显示空白。
    /// </summary>
    /// <param name="why">Core 回调的 why 原始值</param>
    /// <returns>当前语言的原因文本</returns>
    private static string GetLocalizedWhy(string why)
    {
        return why switch {
            "recognition error" => LocalizationHelper.GetString("Asst.Recruit.IdentifyTheMistakes"),
            "refresh count reached the limit" => LocalizationHelper.GetString("Asst.Recruit.RefreshLimitReached"),
            "UnknownStage" => LocalizationHelper.GetString("Asst.Drop.PenguinUploadUnknownStage"),
            "NotThreeStars" => LocalizationHelper.GetString("Asst.Drop.PenguinUploadNotThreeStars"),
            "UnknownTimes" => LocalizationHelper.GetString("Asst.Drop.PenguinUploadUnknownTimes"),
            "UnknownDropType" => LocalizationHelper.GetString("Asst.Drop.PenguinUploadUnknownDropType"),
            "UnknownDrops" => LocalizationHelper.GetString("Asst.Drop.PenguinUploadUnknownDrops"),
            _ => why,
        };
    }

    private static void ProcSubTaskStart(JObject details)
    {
        string subTask = details["subtask"]?.ToString() ?? string.Empty;
        switch (subTask)
        {
            case "ProcessTask":
                {
                    string taskName = details!["details"]!["task"]!.ToString();
                    int execTimes = (int)details!["details"]!["exec_times"]!;

                    switch (taskName)
                    {
                        case "StartButton2":
                        case "AnnihilationConfirm":
                            StringBuilder missionStartLogBuilder = new();
                            if (FightSetting.FightReport is null)
                            {
                                missionStartLogBuilder.AppendLine(LocalizationHelper.GetStringFormat("Asst.Fight.MissionStartSummary", "???", "???"));
                            }
                            else
                            {
                                var times = FightSetting.FightReport.Series == 1 ? $"{FightSetting.FightReport.TimesFinished + 1}" : $"{FightSetting.FightReport.TimesFinished + 1}~{FightSetting.FightReport.TimesFinished + FightSetting.FightReport.Series}";
                                missionStartLogBuilder.AppendLine(LocalizationHelper.GetStringFormat("Asst.Fight.MissionStartSummary", times, FightSetting.FightReport.SanityCost));
                            }

                            if (FightSetting.SanityReport is not null)
                            {
                                missionStartLogBuilder.AppendFormat(LocalizationHelper.GetString("Asst.Fight.CurrentSanity"), FightSetting.SanityReport.SanityCurrent, FightSetting.SanityReport.SanityMax);
                            }

                            if (ExpiringMedicineUsedTimes > 0)
                            {
                                missionStartLogBuilder.AppendFormat(LocalizationHelper.GetString("Asst.Fight.MedicineUsedTimesWithExpiring"), MedicineUsedTimes, ExpiringMedicineUsedTimes);
                            }
                            else if (MedicineUsedTimes > 0)
                            {
                                missionStartLogBuilder.AppendFormat(LocalizationHelper.GetString("Asst.Fight.MedicineUsedTimes"), MedicineUsedTimes);
                            }

                            if (StoneUsedTimes > 0)
                            {
                                missionStartLogBuilder.AppendFormat(LocalizationHelper.GetString("Asst.Fight.StoneUsedTimes"), StoneUsedTimes);
                            }

                            Instances.TaskQueueViewModel.AddLog(missionStartLogBuilder.ToString().TrimEnd(), UiLogColor.Info, splitMode: TaskQueueViewModel.LogCardSplitMode.Before);
                            break;

                        case "StoneConfirm":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.StoneUsed") + $" {execTimes} " + LocalizationHelper.GetString("Asst.UnitTime"), UiLogColor.Info);
                            StoneUsedTimes++;
                            break;

                        case "AbandonAction":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.ActingCommandError"), UiLogColor.Error);
                            break;

                        case "FightMissionFailedAndStop":
                            var fightError = LocalizationHelper.GetString("Asst.Fight.MissionFailedAndStop");
                            Instances.NotificationService.Notify(NotificationSource.TaskQueue, new(NotificationKind.TaskError, fightError, fightError), UiLogColor.Error);
                            break;

                        case "CheckEncounter-Uncollected":
                            {
                                var title = LocalizationHelper.GetString("Toolbox.MiniGame.InteractiveExhibition.UncollectedNotification.Title");
                                var content = LocalizationHelper.GetString("Toolbox.MiniGame.InteractiveExhibition.UncollectedNotification.Content");

                                Instances.NotificationService.Notify(NotificationSource.TaskQueue, new(NotificationKind.TaskComplete, title, content),
                                    UiLogColor.Warning, display: () => Instances.TaskQueueViewModel.DisplayLog(content, UiLogColor.Warning, updateCardImage: true));

                                break;
                            }

                        case "RecruitRefreshConfirm":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.LabelsRefreshed"), UiLogColor.Info);
                            break;

                        case "RecruitConfirm":
                            RecruitConfirmTime++;
                            if (RecruitConfirmTime > AchievementTrackerHelper.Instance.GetProgressToGroup(AchievementIds.HrManager))
                            {
                                AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.HrManager);
                            }

                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.Confirm") + $" {RecruitConfirmTime}", UiLogColor.Info, updateCardImage: true);
                            break;

                        case "InfrastDormDoubleConfirmButton":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.DormDoubleConfirmed"), UiLogColor.Info);
                            break;

                        /* 肉鸽相关 */

                        // case "StartAction":
                        //    Instances.TaskQueueViewModel.AddLog("开始战斗");
                        //    break;
                        case "MissionCompletedFlag":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.FightCompleted"), UiLogColor.SuccessIS, updateCardImage: true);
                            break;

                        case "MissionFailedFlag":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.FightFailed"), UiLogColor.Error, updateCardImage: true);
                            break;

                        case "StageTrader":
                        case "StageTraderHD":
                        case "StageTraderCR":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.Trader"), UiLogColor.TraderIS);
                            break;

                        case "StageSafeHouse":
                        case "StageSafeHouseHD":
                        case "StageSafeHouseCR":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.SafeHouse"), UiLogColor.SafehouseIS);
                            break;

                        case "StageFilterTruth":
                        case "StageFilterTruthHD":
                        case "StageFilterTruthCR":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.FilterTruth"), UiLogColor.TruthIS);
                            break;

                        // case "StageBoonsEnter":
                        //    Instances.TaskQueueViewModel.AddLog("古堡馈赠");
                        //    break;
                        case "StageCombatOps":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.CombatOps"), UiLogColor.CombatIS);
                            break;

                        case "StageEmergencyOps":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.EmergencyOps"), UiLogColor.EmergencyIS);
                            break;

                        case "StageDreadfulFoe":
                        case "StageDreadfulFoe-5":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.DreadfulFoe"), UiLogColor.BossIS);
                            break;

                        case "StageTraderInvestSystemFull":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.UpperLimit"), UiLogColor.Info);
                            break;

                        case "OfflineConfirm":
                        case "OfflineConfirmAfterBattle":
                            // 回调中的节点名已由 Core 去掉 @ 前缀（AbstractTask::callback），开始唤醒命中的 StartUp@OfflineConfirm 同样报为 OfflineConfirm，
                            // 只能按任务链区分。开始唤醒会点击确认重连，属于正常的启动流程，不按掉线停止
                            if (details["taskchain"]?.ToString() == "StartUp")
                            {
                                break;
                            }

                            var log = LocalizationHelper.GetString("Asst.TaskQueue.GameDrop");
                            Instances.NotificationService.Notify(NotificationSource.TaskQueue, new(NotificationKind.TaskError, log, log), UiLogColor.Error);
                            _ = Instances.TaskQueueViewModel.Stop();
                            break;

                        case "GamePass":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.GamePass"), UiLogColor.RareOperator);
                            AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.RoguelikeGamePassGroup);
                            break;

                        case "BattleStartAll":
                            Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.MissionStart"), UiLogColor.Info);
                            break;

                        case "StageDrops-Stars-3":
                        case "StageDrops-Stars-Adverse":
                            {
                                Instances.CopilotViewModel.CopilotTaskSuccess();
                                Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.CompleteCombat"), UiLogColor.Info);
                                break;
                            }

                        case "StageTraderSpecialShoppingAfterRefresh":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.SpecialItemBought"), UiLogColor.RareOperator);
                            break;

                        case "DeepExplorationNotUnlockedComplain":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.DeepExplorationNotUnlocked"), UiLogColor.Warning);
                            break;

                        case "PNS-Resume":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Reclamation.PnsModeError"), UiLogColor.Error);
                            break;

                        case "PIS-Commence":
                            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Reclamation.PisModeError"), UiLogColor.Error);
                            break;
                    }

                    break;
                }

            case "CombatRecordRecognitionTask":
                {
                    var what = details["what"]?.ToString();
                    if (!string.IsNullOrEmpty(what))
                    {
                        Instances.CopilotViewModel.AddLog(what);
                    }

                    break;
                }
        }
    }

    private static void ProcSubTaskCompleted(JObject details)
    {
        string subTask = details["subtask"]?.ToString() ?? string.Empty;
        switch (subTask)
        {
            case "ProcessTask":
                var taskName = details["details"]?["task"]?.ToString();
                var taskChain = details["taskchain"]?.ToString();
                AsstTaskId taskId = details["taskid"]?.ToObject<AsstTaskId>() ?? 0;
                switch (taskChain)
                {
                    case "Infrast":
                        {
                            switch (taskName)
                            {
                                case "UnlockClues":
                                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ClueExchangeUnlocked"));
                                    AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.ClueUseGroup);
                                    AchievementTrackerHelper.Instance.ClueObsessionAdd();
                                    break;

                                case "SendClues":
                                    AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.ClueSendGroup);
                                    break;
                            }

                            break;
                        }

                    case "Roguelike":
                        {
                            int execTimes = (int)details!["details"]!["exec_times"]!;

                            if (taskName == "StartExplore")
                            {
                                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.BegunToExplore") + $" {execTimes} " + LocalizationHelper.GetString("Asst.UnitTime"), UiLogColor.Info, splitMode: TaskQueueViewModel.LogCardSplitMode.Before);
                            }
                            else if (taskName == "AbandonConfirm")
                            {
                                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.ExplorationAbandoned"), UiLogColor.ExplorationAbandonedIS);
                                AchievementTrackerHelper.Instance.AddProgress(AchievementIds.RoguelikeRetreat);
                            }

                            break;
                        }

                    case "Mall":
                        {
                            switch (taskName)
                            {
                                case "StageDrops-Stars-3": // Copilot@StageDrops-Stars-3
                                    {
                                        var index = Instances.TaskQueueViewModel.TaskItemViewModels.FirstOrDefault(i => i.TaskIds.Contains(taskId))?.Index ?? -1;
                                        if (index >= 0 && index < ConfigFactory.CurrentConfig.TaskQueue.Count && ConfigFactory.CurrentConfig.TaskQueue[index] is MallTask mall)
                                        {
                                            mall.CreditFightLastTime = DateTime.UtcNow.ToYjDate().ToFormattedString();
                                        }
                                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.CompleteTask") + LocalizationHelper.GetString("Mall.CreditFight"));
                                        AchievementTrackerHelper.Instance.AddProgress(AchievementIds.MosquitoLeg);
                                        break;
                                    }

                                case "VisitLimited" or "VisitNextBlack":
                                    {
                                        var index = Instances.TaskQueueViewModel.TaskItemViewModels.FirstOrDefault(i => i.TaskIds.Contains(taskId))?.Index ?? -1;
                                        if (index >= 0 && index < ConfigFactory.CurrentConfig.TaskQueue.Count && ConfigFactory.CurrentConfig.TaskQueue[index] is MallTask mall)
                                        {
                                            mall.VisitFriendsLastTime = DateTime.UtcNow.ToYjDate().ToFormattedString();
                                        }
                                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.TaskQueue.CompleteTask") + LocalizationHelper.GetString("Mall.Visiting"));
                                        break;
                                    }
                            }

                            break;
                        }

                    case "SwitchTheme":
                        {
                            // 随机选择在 Core，SelectTheme 识别文本即本次目标
                            var model = SwitchThemeTaskUserControlModel.Instance;
                            switch (taskName)
                            {
                                case "SwitchThemeByNameSelectTheme":
                                    model.CurrentTargetTheme = details["details"]?["result"]?["text"]?.ToString() ?? string.Empty;
                                    break;

                                case "SwitchThemeByNameConfirmTheme":
                                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.SwitchTheme.Succeeded", model.CurrentTargetTheme), UiLogColor.Success);
                                    break;

                                case "SwitchThemeByNameAlreadySet":
                                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.SwitchTheme.AlreadySet", model.CurrentTargetTheme), UiLogColor.Success);
                                    break;

                                case "SwitchThemeByNameLockedTheme":
                                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.SwitchTheme.Locked", model.CurrentTargetTheme), UiLogColor.Error);
                                    break;
                            }

                            break;
                        }
                }

                break;
        }
    }

    private static void ProcSubTaskExtraInfo(JObject details)
    {
        string taskChain = details["taskchain"]?.ToString() ?? string.Empty;
        switch (taskChain)
        {
            case "Recruit":
                ProcRecruitCalcMsg(details);
                break;
        }

        var subTaskDetails = details["details"];
        AsstTaskId taskId = details["taskid"]?.ToObject<AsstTaskId>() ?? 0;
        switch (taskChain)
        {
            case "Depot":
                Instances.ToolboxViewModel.DepotParse((JObject?)subTaskDetails, updateSyncTime: true, taskId);
                break;

            case "OperBox":
                Instances.ToolboxViewModel.OperBoxParse((JObject?)subTaskDetails, updateSyncTime: true, taskId);
                break;
        }

        string what = details["what"]?.ToString() ?? string.Empty;
        switch (what)
        {
            case "StageDrops":
                {
                    string allDrops = string.Empty;
                    var statistics = subTaskDetails!["stats"] ?? new JArray();
                    var stageInfo = subTaskDetails!["stage"] ?? new JObject();
                    int curTimes = (int)(subTaskDetails["cur_times"] ?? -1);
                    var drops = new List<(string ItemId, string ItemName, int Total, int Add)>();

                    foreach (var item in statistics)
                    {
                        var itemId = item["itemId"]?.ToString() ?? string.Empty;
                        var itemName = item["itemName"]?.ToString() ?? string.Empty;
                        if (itemName == "furni")
                        {
                            itemName = LocalizationHelper.GetString("Asst.Drop.Furniture");
                            itemId = "3401";
                        }

                        int totalQuantity = (int)(item["quantity"] ?? -1);
                        int addQuantity = (int)(item["addQuantity"] ?? -1);

                        drops.Add((itemId, itemName, totalQuantity, addQuantity));
                    }

                    // 先按新增数量降序，再按总数量降序
                    drops = [.. drops.OrderByDescending(x => x.Add).ThenByDescending(x => x.Total)];

                    foreach (var (_, itemName, totalQuantity, addQuantity) in drops)
                    {
                        allDrops += $"{itemName} : {totalQuantity.FormatNumber(false)}";
                        if (addQuantity > 0)
                        {
                            allDrops += $" (+{addQuantity.FormatNumber(false)})";
                        }

                        allDrops += "\n";
                    }

                    var stageCode = stageInfo["stageCode"]?.ToString();
                    allDrops = allDrops.EndsWith('\n') ? allDrops.TrimEnd('\n') : LocalizationHelper.GetString("Asst.Drop.NoDrop");

                    var dropsForTooltip = drops.Where(x => !string.IsNullOrEmpty(x.ItemId)).ToList();

                    var dropOutput = $"{stageCode} {LocalizationHelper.GetString("Asst.Drop.TotalDrop")}\n" + $"{allDrops}";
                    if (curTimes > 0)
                    {
                        dropOutput += $"\n{LocalizationHelper.GetString("Asst.Drop.CurTimes")} : {curTimes}";
                    }
                    if (subTaskDetails["annihilation_weekly_process"] is JArray limit && limit.Count == 2)
                    {
                        dropOutput += $"\n{LocalizationHelper.GetString("TaskQueue.Annihilation.Mode")} : {limit[0]} / {limit[1]}";
                    }

                    Instances.TaskQueueViewModel.AddLog(dropOutput,
                        toolTip: dropsForTooltip.CreateMaterialDropTooltip(),
                        updateCardImage: true);

                    AchievementTrackerHelper.Instance.AddProgressToGroup(AchievementIds.SanitySpenderGroup, curTimes > 0 ? curTimes : 1);

                    // 联动更新 Depot 数据
                    Instances.ToolboxViewModel.UpdateDepotFromDrops(drops);

                    break;
                }

            case "InfrastRecycleProduct":
                {
                    var drops = new List<(string ItemId, string ItemName, int Total, int Add)>();
                    foreach (var item in subTaskDetails?["drops"] ?? new JArray())
                    {
                        drops.Add((item["itemId"]?.ToString() ?? string.Empty,
                                   item["itemName"]?.ToString() ?? string.Empty,
                                   (int)(item["quantity"] ?? 0),
                                   0));
                    }

                    var allDrops = string.Join("\n", drops.Select(x => $"{x.ItemName} : {x.Total.FormatNumber(false)}"));
                    var recycleOutput = LocalizationHelper.GetString("Asst.Infrast.RecycleProduct");
                    if (allDrops.Length > 0)
                    {
                        recycleOutput += "\n" + allDrops;
                    }

                    Instances.TaskQueueViewModel.AddLog(recycleOutput, toolTip: drops.CreateMaterialDropTooltip());

                    break;
                }

            case "EnterFacility":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ThisFacility") +
                                                    LocalizationHelper.GetString(FacilityLocalizationKey($"{subTaskDetails?["facility"]}")) + " " +
                                                    ((int)(subTaskDetails?["index"] ?? -2) + 1).ToString("D2"),
                                                    splitMode: TaskQueueViewModel.LogCardSplitMode.Before);
                _lastFacilityCardKey = $"{subTaskDetails?["facility"]}#{(int)(subTaskDetails?["index"] ?? -2) + 1}";
                break;

            case "ProductIncorrect":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ProductIncorrect"), UiLogColor.Error);
                break;

            case "ProductUnknown":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ProductUnknown"), UiLogColor.Error);
                break;

            case "ProductChanged":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ProductChanged"), UiLogColor.Info);
                break;

            case "ProductChangeFail":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ProductChangeFail"), UiLogColor.Error);
                break;

            case "InfrastConfirmButton":
                Instances.TaskQueueViewModel.AddLog(string.Empty, updateCardImage: true, fetchLatestImage: true);
                break;

            case "RecruitTagsDetected":
                {
                    var tags = subTaskDetails!["tags"] ?? new JArray();
                    string logContent = tags.Select(tagName => tagName.ToString())
                        .Aggregate(string.Empty, (current, tagStr) => current + (tagStr + "\n"));

                    logContent = logContent.EndsWith('\n') ? logContent.TrimEnd('\n') : LocalizationHelper.GetString("Common.Error");
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.RecruitingResults") + "\n" + logContent, splitMode: TaskQueueViewModel.LogCardSplitMode.Before, updateCardImage: true);

                    break;
                }

            case "RecruitSpecialTag":
                {
                    string special = subTaskDetails!["tag"]!.ToString();
                    using var toast = new ToastNotification(LocalizationHelper.GetString("Asst.Recruit.RecruitingTips"));
                    toast.AppendContentText(special).ShowRecruit();

                    break;
                }

            case "RecruitPreservedTag":
                {
                    string preserved = subTaskDetails!["tag"]!.ToString();
                    using var toast = new ToastNotification(LocalizationHelper.GetString("Asst.Recruit.RecruitingTips"));
                    toast.AppendContentText(preserved);
                    if (preserved == "支援机械")
                    {
                        toast.ShowRecruitRobot();
                    }
                    else
                    {
                        toast.ShowRecruit();
                    }

                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.RecruitingTips") + "\n" + preserved);
                    break;
                }

            case "RecruitRobotTag":
                {
                    string special = subTaskDetails!["tag"]!.ToString();
                    using var toast = new ToastNotification(LocalizationHelper.GetString("Asst.Recruit.RecruitingTips"));
                    toast.AppendContentText(special).ShowRecruitRobot();

                    break;
                }

            case "RecruitResult":
                {
                    int level = (int)subTaskDetails!["level"]!;
                    var tooltip = Instances.ToolboxViewModel.RecruitResultInlines.CreateTooltip(PlacementMode.Center);
                    if (level >= 5)
                    {
                        using (var toast = new ToastNotification(LocalizationHelper.GetStringFormat("Asst.Recruit.RecruitmentOfStar", level)))
                        {
                            toast.AppendContentText(new string('★', level)).ShowRecruit(row: 2);
                        }

                        Instances.TaskQueueViewModel.AddLog(level + " ★ Tags", UiLogColor.RareOperator, "Bold", toolTip: tooltip);
                    }
                    else
                    {
                        Instances.TaskQueueViewModel.AddLog(level + " ★ Tags", UiLogColor.Info, toolTip: tooltip);
                    }

                    if (level == 6)
                    {
                        AchievementTrackerHelper.Instance.SetProgress(AchievementIds.RecruitNoSixStarStreak, 1);
                    }
                    else
                    {
                        AchievementTrackerHelper.Instance.AddProgress(AchievementIds.RecruitNoSixStar); // 累计
                        AchievementTrackerHelper.Instance.AddProgress(AchievementIds.RecruitNoSixStarStreak); // 连续
                    }

                    /*
                    bool robot = (bool)subTaskDetails["robot"];
                    if (robot)
                    {
                        using (var toast = new ToastNotification(Localization.GetString("Asst.Recruit.RecruitmentOfBot")))
                        {
                            toast.AppendContentText(new string('★', 1)).ShowRecruitRobot(row: 2);
                        }

                        Instances.TaskQueueViewModel.AddLog(1 + " ★ Tag", LogColor.RobotOperator, "Bold");
                    }
                    */

                    break;
                }

            case "RecruitSupportOperator":
                {
                    var name = subTaskDetails!["name"]!.ToString();
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Recruit.SupportOperator", name), UiLogColor.Info);
                    break;
                }

            case "RecruitTagsSelected":
                {
                    var selected = subTaskDetails!["tags"] ?? new JArray();
                    string selectedLog = selected.Aggregate(string.Empty, (current, tag) => current + (tag + "\n"));

                    selectedLog = selectedLog.EndsWith('\n') ? selectedLog.TrimEnd('\n') : LocalizationHelper.GetString("Asst.Drop.NoDrop");

                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Recruit.TagsSelectedLog", selectedLog));

                    break;
                }

            case "RecruitTagsRefreshed":
                {
                    int refreshCount = (int)subTaskDetails!["count"]!;
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.Refreshed") + refreshCount + LocalizationHelper.GetString("Asst.UnitTime"));
                    AchievementTrackerHelper.Instance.AddProgress(AchievementIds.RecruitGambler);
                    break;
                }

            case "RecruitNoPermit":
                {
                    bool continueRefresh = (bool)subTaskDetails!["continue"]!;
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString(continueRefresh ? "Asst.Recruit.ContinueRefresh" : "Asst.Recruit.NoRecruitmentPermit"));
                    break;
                }

            case "RecruitPermitReserved":
                {
                    int current = (int)subTaskDetails!["current"]!;
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Recruit.PermitReserved", current), UiLogColor.Info);
                    break;
                }

            case "RecruitPermitCountRecognitionFailed":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.PermitCountRecognitionFailed"), UiLogColor.Warning);
                break;

            case "NotEnoughStaff":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Recruit.NotEnoughStaff"), UiLogColor.Error);
                break;

            case "CreditFullOnlyBuyDiscount":
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Mall.CreditFullOnlyBuyDiscount") + subTaskDetails!["credit"], UiLogColor.Message);
                    break;
                }

            /* Roguelike */
            case "StageInfo":
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.StartCombat") + subTaskDetails!["name"]);
                    if (TaskQueueViewModel.RoguelikeTask.RoguelikeDelayAbortUntilCombatComplete)
                    {
                        Instances.TaskQueueViewModel.RoguelikeInCombatAndShowWait = true;
                    }

                    break;
                }

            case "StageInfoError":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Roguelike.StageInfoError"), UiLogColor.Error, splitMode: TaskQueueViewModel.LogCardSplitMode.Both, updateCardImage: true);
                break;

            case "CopilotPrecheckFile":
                var navName = subTaskDetails!["nav_name"]?.ToString() ?? string.Empty;
                var filename = subTaskDetails!["filename"]?.ToString() ?? string.Empty;
                Instances.CopilotViewModel.AddLog(navName + " - " + filename, UiLogColor.Info, showTime: false);
                break;

            case "BattleFormation":
                Instances.CopilotViewModel.AddLog(
                    LocalizationHelper.GetString("Asst.Copilot.BattleFormation") +
                    "\n[" +
                    string.Join(
                        ", ",
                        (subTaskDetails!["formation"]?.ToObject<List<string?>>() ?? [])
                            .Select(oper => DataHelper.GetLocalizedCharacterName(oper) ?? oper)
                            .Where(oper => !string.IsNullOrEmpty(oper))) + "]");
                break;

            case "BattleFormationParseFailed":
                Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.BattleFormationParseFailed"), showTime: false);
                break;

            case "BattleFormationSelected":
                {
                    var oper_name = DataHelper.GetLocalizedCharacterName(subTaskDetails!["selected"]?.ToString());
                    var group_name = subTaskDetails!["group_name"]?.ToString();
                    if (group_name is not null && oper_name != group_name)
                    {
                        oper_name = $"{group_name} => {oper_name}";
                    }

                    Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.BattleFormationSelected") + oper_name);
                    break;
                }

            case "BattleFormationOperUnavailable":
                {
                    Instances.CopilotViewModel.HasRequirementIgnored = true;
                    var oper_name = DataHelper.GetLocalizedCharacterName(subTaskDetails!["oper_name"]?.ToString());
                    var type = subTaskDetails["requirement_type"]?.ToString() ?? "Unknown Type";
                    bool isError = !Instances.CopilotViewModel.IgnoreRequirements;
                    switch (type)
                    {
                        case "elite":
                            type = LocalizationHelper.GetString("Asst.Copilot.OperUnavailable.Elite");
                            isError = true;
                            break;
                        case "level":
                            type = LocalizationHelper.GetString("Asst.Copilot.OperUnavailable.Level");
                            break;
                        case "skill_level":
                            type = LocalizationHelper.GetString("Asst.Copilot.OperUnavailable.SkillLevel");
                            break;
                        case "module":
                            type = LocalizationHelper.GetString("Asst.Copilot.OperUnavailable.Module");
                            break;
                        default:
                            break;
                    }

                    Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.OperUnavailable", oper_name ?? string.Empty, type), isError ? UiLogColor.Error : UiLogColor.Warning, showTime: false);
                    break;
                }

            case "BattleFormationOperboxMatched":
                {
                    var matchedGroups = subTaskDetails!["matched_groups"]?.ToObject<List<JObject>>() ?? [];
                    var sb = new StringBuilder();
                    sb.AppendLine(LocalizationHelper.GetString("Asst.Copilot.OperboxMatched"));
                    foreach (var group in matchedGroups)
                    {
                        var gn = group["group_name"]?.ToString() ?? string.Empty;
                        var on = DataHelper.GetLocalizedCharacterName(group["oper_name"]?.ToString());
                        sb.AppendLine($"{gn} => {on}");
                    }
                    Instances.CopilotViewModel.AddLog(sb.ToString().TrimEnd(), UiLogColor.Info, showTime: false);
                    break;
                }

            case "BattleFormationOperbox1Unmatched":
                {
                    // 仅借战模拟成功路径会带 may_borrow_oper 上报；无建议的失败统一走 OperatorMissing 协议
                    var groupName = subTaskDetails!["group_name"]?.ToString() ?? "Unknown Group";
                    var operName = DataHelper.GetLocalizedCharacterName(subTaskDetails["may_borrow_oper"]?.ToString()) ?? string.Empty;
                    Instances.CopilotViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("Asst.Copilot.Operbox1Unmatched", groupName, operName), UiLogColor.Warning, showTime: false);
                    break;
                }

            case "CopilotAction":
                {
                    var doc = subTaskDetails!["doc"]?.ToString();
                    if (!string.IsNullOrEmpty(doc))
                    {
                        var color = subTaskDetails["doc_color"]?.ToString();
                        Instances.CopilotViewModel.AddLog(doc, string.IsNullOrEmpty(color) ? UiLogColor.Message : color);
                    }

                    var target = subTaskDetails["target"]?.ToString();
                    var actionToken = subTaskDetails?["action"];
                    var actionString = actionToken?.ToString() ?? "UnknownAction";
                    Instances.CopilotViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(
                            "Asst.Copilot.CurrentSteps",
                            LocalizationHelper.GetString(ActionLocalizationKey(actionString)),
                            DataHelper.GetLocalizedCharacterName(target) ?? target));

                    var elapsed_time_str = subTaskDetails!["elapsed_time"]?.ToString();
                    if (int.TryParse(elapsed_time_str, out int elapsed_time_int) && elapsed_time_int >= 0)
                    {
                        Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.ElapsedTime", elapsed_time_int), UiLogColor.Message);
                    }

                    break;
                }

            case "CopilotListLoadTaskFileSuccess":
                Instances.CopilotViewModel.AddLog($"Parse {subTaskDetails!["file_name"]}[{subTaskDetails["stage_name"]}] Success");
                Instances.CopilotViewModel.HasRequirementIgnored = false;
                if (subTaskDetails["id"] is JToken { Type: JTokenType.Integer } id)
                {
                    Instances.CopilotViewModel.CurrentCopilotId = (int)id;
                }
                else
                {
                    Instances.CopilotViewModel.CurrentCopilotId = -1;
                }
                break;

            case "SSSStage":
                Instances.CopilotViewModel.AddLog(LocalizationHelper.GetStringFormat("Asst.Copilot.CurrentStage", subTaskDetails!["stage"]), UiLogColor.Info);
                break;

            case "SSSSettlement":
                Instances.CopilotViewModel.AddLog($"{details["why"]}", UiLogColor.Info);
                break;

            case "SSSGamePass":
                Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.SSSGamePass"), UiLogColor.RareOperator);
                break;

            case "UnsupportedLevel":
                Instances.CopilotViewModel.AddLog(LocalizationHelper.GetString("Asst.Copilot.UnsupportedLevel") + subTaskDetails!["level"], UiLogColor.Error);
                _ = ResourceUpdater.ResourceUpdateAndReloadAsync();
                break;

            case "CustomInfrastRoomGroupsMatch":
                // 选用xxx组编组
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.RoomGroupsMatch") + subTaskDetails!["group"]);
                break;

            case "CustomInfrastRoomGroupsMatchFailed":
                // 干员编组匹配失败，识别失败时无组名列表，其余情况回传组名列表
                if (subTaskDetails!["reason"]?.ToString() == "recognition_failed")
                {
                    Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.RoomGroupsMatchRecogFailed"));
                }
                else
                {
                    var groups = (JArray?)subTaskDetails["groups"];
                    if (groups != null)
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.RoomGroupsMatchFailed") + string.Join(", ", groups));
                    }
                }

                break;

            case "CustomInfrastRoomOperators":
                string nameStr = (subTaskDetails!["names"] ?? new JArray())
                    .Aggregate(string.Empty, (current, name) => current + DataHelper.GetLocalizedCharacterName(name.ToString()) + ", ");

                if (nameStr != string.Empty)
                {
                    nameStr = nameStr[..^2];
                }

                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.RoomOperators") + nameStr);
                break;

            case "CustomInfrastTraineeNotFound":
                {
                    // 训练位候选名单全部未命中（专精全满或名字写错），训练位保持原样；未匹配到干员信息时回退显示配置原名
                    var candidates = string.Join(", ", (subTaskDetails!["candidates"] as JArray ?? [])
                        .Select(name => DataHelper.GetLocalizedCharacterName(name.ToString()) ?? name.ToString()));
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat("Asst.Infrast.TraineeNotFound", candidates), UiLogColor.Warning);
                    break;
                }

            case "CustomInfrastAssistantNotFound":
                {
                    // 训练室协助者候选全部未命中，协助者保持原样；命中但在班/心情不足被排除的名单由核心侧
                    // 单独携带，有名单时提示计划内的排除，避免把配置正确的情况误报成名单错误
                    var workingExcluded = subTaskDetails!["working_excluded"] as JArray;
                    var lowMoodExcluded = subTaskDetails["low_mood_excluded"] as JArray;
                    var excludedArray = workingExcluded ?? lowMoodExcluded ?? [];
                    var excluded = excludedArray
                        .Select(name => DataHelper.GetLocalizedCharacterName(name.ToString()) ?? name.ToString())
                        .ToArray();
                    var names = string.Join(
                        ", ",
                        excluded.Length > 0
                            ? excluded
                            : (subTaskDetails["candidates"] as JArray ?? [])
                                .Select(name => DataHelper.GetLocalizedCharacterName(name.ToString()) ?? name.ToString()));
                    var key = workingExcluded is { Count: > 0 } ? "Asst.Infrast.AssistantWorkingExcluded"
                        : lowMoodExcluded is { Count: > 0 } ? "Asst.Infrast.AssistantLowMood"
                        : "Asst.Infrast.AssistantNotFound";
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(key, names), UiLogColor.Warning);
                    break;
                }

            case "CustomInfrastRoomKeptUnchanged":
                {
                    // 房间按配置保持原样并附原因；四类提示统一两句形态——首行 ｢当前设施 xxx NN｣ 以 Before 另起新卡
                    // （核心侧不补发 EnterFacility），次行为原因文案；facility_empty（整设施未配置房间）无有意义的房间序号，首行不带序号
                    var keptReason = subTaskDetails!["reason"]?.ToString();
                    if (keptReason == "facility_empty")
                    {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.ThisFacility") +
                                                            LocalizationHelper.GetString(FacilityLocalizationKey($"{subTaskDetails?["facility"]}")),
                                                            splitMode: TaskQueueViewModel.LogCardSplitMode.Before);
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.FacilityKeptUnchanged"));
                    }
                    else
                    {
                        // 候补不可用的三种原因分别提示：全部在班、心情不满足设施要求、名单有误；
                        // 其余 reason（空意图等）为房间无选人意图的通用保持原样；
                        // 设施卡片已存在时原因行直接追加，不另起新卡
                        var reasonKey = keptReason switch {
                            "candidates_working" => "Asst.Infrast.CandidatesWorking",
                            "candidates_low_mood" => "Asst.Infrast.CandidatesLowMood",
                            "candidates_unavailable" => "Asst.Infrast.CandidatesUnavailable",
                            _ => "Asst.Infrast.RoomKeptUnchanged",
                        };
                        AddFacilityReasonLog(
                            $"{subTaskDetails?["facility"]}",
                            (int)(subTaskDetails?["index"] ?? -2),
                            LocalizationHelper.GetString(reasonKey));
                    }

                    break;
                }

            case "CustomInfrastRoomsNotConfigured":
                // 自定义排班房间数组短于实际房间数，自该房间起的后续房间保持原样；设施卡片已存在时直接追加
                AddFacilityReasonLog(
                    $"{subTaskDetails?["facility"]}",
                    (int)(subTaskDetails?["index"] ?? -2),
                    ((int)(subTaskDetails?["index"] ?? -2) + 1).ToString("D2") + " " +
                    LocalizationHelper.GetString("Asst.Infrast.RoomsNotConfigured"));
                break;

            case "CustomInfrastPresetQueue":
                {
                    var status = subTaskDetails?["status"]?.ToString();
                    var presetQueue = (int)(subTaskDetails?["preset_queue"] ?? 0);
                    var (key, color) = status switch {
                        "switched" => ("Asst.Infrast.PresetQueue.Switched", UiLogColor.Info),
                        "already_active" => ("Asst.Infrast.PresetQueue.AlreadyActive", UiLogColor.Trace),
                        "queue_not_found" => ("Asst.Infrast.PresetQueue.NotFound", UiLogColor.Warning),
                        "queue_empty" => ("Asst.Infrast.PresetQueue.Empty", UiLogColor.Warning),
                        "queue_unavailable" => ("Asst.Infrast.PresetQueue.Unavailable", UiLogColor.Warning),
                        "room_not_found" => ("Asst.Infrast.PresetQueue.RoomNotFound", UiLogColor.Warning),
                        _ => ("Asst.Infrast.PresetQueue.SwitchFailed", UiLogColor.Warning),
                    };

                    // room_not_found 在翻页结束后补发，当前画面已非该房间，不附缩略图；其余状态均停在对应房间弹窗
                    AddFacilityReasonLog(
                        $"{subTaskDetails?["facility"]}",
                        (int)(subTaskDetails?["index"] ?? -2),
                        LocalizationHelper.GetStringFormat(key, presetQueue),
                        color,
                        updateCardImage: status != "room_not_found");
                    break;
                }

            case "CustomInfrastPresetQueueSync":
                {
                    var status = subTaskDetails?["status"]?.ToString();
                    var presetQueue = (int)(subTaskDetails?["preset_queue"] ?? 0);
                    var (key, color) = status switch {
                        "written" => ("Asst.Infrast.PresetQueue.Sync.Written", UiLogColor.Info),
                        "already_matched" => ("Asst.Infrast.PresetQueue.Sync.AlreadyMatched", UiLogColor.Trace),
                        "room_not_found" => ("Asst.Infrast.PresetQueue.Sync.RoomNotFound", UiLogColor.Warning),
                        _ => ("Asst.Infrast.PresetQueue.Sync.WriteFailed", UiLogColor.Warning),
                    };
                    AddFacilityReasonLog(
                        $"{subTaskDetails?["facility"]}",
                        (int)(subTaskDetails?["index"] ?? -2),
                        LocalizationHelper.GetStringFormat(key, presetQueue),
                        color,
                        updateCardImage: status != "room_not_found");
                    break;
                }

            case "InfrastTrainingIdle":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Infrast.TrainingIdle"), updateCardImage: true);
                break;

            case "InfrastTrainingCompleted":
                {
                    var operatorName = DataHelper.GetLocalizedCharacterName(subTaskDetails!["operator"]?.ToString()) ?? "UnKnown";
                    var skillName = subTaskDetails["skill"]?.ToString() ?? "UnKnown";
                    Instances.TaskQueueViewModel.AddLog(
                        $"[{operatorName}] {skillName}\n" +
                        $"{LocalizationHelper.GetString("Asst.Infrast.TrainingLevel")}: {(int)(subTaskDetails["level"] ?? -1)} {LocalizationHelper.GetString("Asst.Infrast.TrainingCompleted")}",
                        UiLogColor.Info,
                        updateCardImage: true);
                    break;
                }

            case "InfrastTrainingTimeLeft":
                {
                    var operatorName = DataHelper.GetLocalizedCharacterName(subTaskDetails!["operator"]?.ToString()) ?? "UnKnown";
                    var skillName = subTaskDetails["skill"]?.ToString() ?? "UnKnown";
                    Instances.TaskQueueViewModel.AddLog(
                        $"[{operatorName}] {skillName}\n" +
                        $"{LocalizationHelper.GetString("Asst.Infrast.TrainingLevel")}: {(int)(subTaskDetails["level"] ?? -1)}\n" +
                        $"{LocalizationHelper.GetString("Asst.Infrast.TrainingTimeLeft")}: {subTaskDetails["time"]}",
                        UiLogColor.Info,
                        updateCardImage: true);
                    break;
                }

            /* 生息演算 */
            case "ReclamationReport":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetString("Asst.Reclamation.AlgorithmFinish") + "\n" +
                    LocalizationHelper.GetString("Asst.Reclamation.AlgorithmBadge") + ": " + $"{(int)(subTaskDetails!["total_badges"] ?? -1)}(+{(int)(subTaskDetails["badges"] ?? -1)})" + "\n" +
                    LocalizationHelper.GetString("Asst.Reclamation.AlgorithmConstructionPoint") + ": " + $"{(int)(subTaskDetails["total_construction_points"] ?? -1)}(+{(int)(subTaskDetails["construction_points"] ?? -1)})");
                break;

            case "ReclamationProcedureStart":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.MissionStart") + $" {(int)(subTaskDetails!["times"] ?? -1)} " + LocalizationHelper.GetString("Asst.UnitTime"), UiLogColor.Info);
                break;

            case "ReclamationSmeltGold":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Reclamation.AlgorithmDoneSmeltGold") + $" {(int)(subTaskDetails!["times"] ?? -1)} " + LocalizationHelper.GetString("Asst.UnitTime"));
                break;

            case "SanityBeforeStage":
                {
                    FightSetting.SanityReport = null;
                    if (subTaskDetails?.ToObject<FightTaskUserControlModel.SanityInfo>() is { SanityMax: > 0 } report)
                    {
                        FightSetting.SanityReport = report;
                    }

                    break;
                }

            case "StageQueueUnableToAgent":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.StageQueue") + $" {subTaskDetails!["stage_code"]} " + LocalizationHelper.GetString("Asst.Fight.UnableToAgent"), UiLogColor.Info);
                break;

            case "AnnihilationEntryNotFound":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.AnnihilationEntryNotFound"), UiLogColor.Info);
                break;

            case "SwitchThemeSkipped":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("TaskQueue.SwitchTheme.Skipped"), UiLogColor.Info);
                break;

            case "SwitchThemeNotFound":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetStringFormat("TaskQueue.SwitchTheme.NotFound", subTaskDetails?["theme"] ?? string.Empty), UiLogColor.Error);
                break;

            case "StageQueueMissionCompleted":
                Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Asst.Fight.StageQueue") + $" {subTaskDetails!["stage_code"]} - {subTaskDetails["stars"]} ★", UiLogColor.Info);
                break;

            case var materialSynthesisWhat when materialSynthesisWhat.StartsWith("MaterialSynthesis", StringComparison.Ordinal):
                ProcMaterialSynthesisMsg(what, subTaskDetails);
                break;

            case "PixelPaintProgress":
                {
                    var done = (int)(subTaskDetails?["done"] ?? 0);
                    var total = (int)(subTaskDetails?["total"] ?? 0);
                    if (done >= total && total > 0)
                    {
                        Instances.TaskQueueViewModel.AddLog(
                            LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.DoneLog"),
                            UiLogColor.Success);
                    }
                    else
                    {
                        // 日志文字用当前绘制色号对应的实际颜色（浅色自动 fallback 到默认色）
                        var color = (int)(subTaskDetails?["color"] ?? 0);
                        var colorHex = PixelPaintHelper.GetPaletteColorHex(color) ?? UiLogColor.Trace;
                        Instances.TaskQueueViewModel.AddLog(
                            string.Format(LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.ProgressLog"), done, total),
                            colorHex);
                    }

                    break;
                }

            case "AutoRaisePotentialTotal":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("Toolbox.MiniGame.AutoRaisePotential.TotalLog", (int)(subTaskDetails?["total"] ?? 0)),
                    UiLogColor.Info);
                break;

            case "StrongholdStrategy":
                // 选定策略：策略名与当前通过次数/目标
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat(
                        "Toolbox.MiniGame.StrongholdProtocol.StrategyLog",
                        subTaskDetails?["name"]?.ToString() ?? string.Empty,
                        (int)(subTaskDetails?["passed"] ?? 0),
                        (int)(subTaskDetails?["target"] ?? 0)),
                    UiLogColor.Info);
                break;

            case "StrongholdSettlement":
                {
                    bool cleared = subTaskDetails?["cleared"]?.ToObject<bool>() ?? false;
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(
                            "Toolbox.MiniGame.StrongholdProtocol.SettlementLog",
                            LocalizationHelper.GetString(cleared
                                ? "Toolbox.MiniGame.StrongholdProtocol.Cleared"
                                : "Toolbox.MiniGame.StrongholdProtocol.Failed"),
                            (int)(subTaskDetails?["progress"] ?? 0),
                            (int)(subTaskDetails?["total"] ?? 0)),
                        cleared ? UiLogColor.Success : UiLogColor.Warning);
                    break;
                }

            case "AutoRaisePotentialProgress":
                {
                    int current = (int)(subTaskDetails?["current"] ?? 0);
                    int total = (int)(subTaskDetails?["total"] ?? 0);
                    bool hasPotential = subTaskDetails?["has_potential"]?.ToObject<bool>() ?? false;
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(
                            hasPotential ? "Toolbox.MiniGame.AutoRaisePotential.PotentialFoundLog" : "Toolbox.MiniGame.AutoRaisePotential.NoPotentialLog",
                            current,
                            total),
                        hasPotential ? UiLogColor.Success : UiLogColor.Trace);
                    break;
                }
        }
    }

    private static void ProcMaterialSynthesisMsg(string what, JToken? details)
    {
        var material = details?["material"]?.ToString() ?? string.Empty;
        switch (what)
        {
            case "MaterialSynthesisStart":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetString("Toolbox.MiniGame.MaterialSynthesis.StartLog"),
                    UiLogColor.Info,
                    splitMode: TaskQueueViewModel.LogCardSplitMode.Before);
                break;

            case "MaterialSynthesisMaterial":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat(
                        "Toolbox.MiniGame.MaterialSynthesis.MaterialLog",
                        material,
                        (int)(details?["count"] ?? 0),
                        (int)(details?["depth"] ?? 0) + 1),
                    UiLogColor.Info);
                break;

            case "MaterialSynthesisIngredient":
            case "MaterialSynthesisIngredientUnavailable":
                {
                    var localizationKey = what == "MaterialSynthesisIngredient"
                        ? "Toolbox.MiniGame.MaterialSynthesis.IngredientLog"
                        : "Toolbox.MiniGame.MaterialSynthesis.IngredientUnavailableLog";
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(
                            localizationKey,
                            material,
                            (int)(details?["ingredient"] ?? 0)),
                        what == "MaterialSynthesisIngredient" ? UiLogColor.Info : UiLogColor.Warning);
                    break;
                }

            case "MaterialSynthesisOperator":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("Toolbox.MiniGame.MaterialSynthesis.OperatorLog", material),
                    UiLogColor.Info);
                break;

            case "MaterialSynthesisCraft":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat(
                        "Toolbox.MiniGame.MaterialSynthesis.CraftLog",
                        material,
                        (int)(details?["count"] ?? 0)),
                    UiLogColor.Info);
                break;

            case "MaterialSynthesisReturn":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetStringFormat("Toolbox.MiniGame.MaterialSynthesis.ReturnLog", material),
                    UiLogColor.Info);
                break;

            case "MaterialSynthesisCompleted":
                Instances.TaskQueueViewModel.AddLog(
                    LocalizationHelper.GetString("Toolbox.MiniGame.MaterialSynthesis.DoneLog"),
                    UiLogColor.Success);
                break;

            case "MaterialSynthesisFailed":
                {
                    var result = details?["result"]?.ToString() ?? string.Empty;
                    var reasonKey = result switch {
                        "insufficient_resources" => "Toolbox.MiniGame.MaterialSynthesis.InsufficientResources",
                        "operator_unavailable" => "Toolbox.MiniGame.MaterialSynthesis.OperatorUnavailable",
                        "unsupported" => "Toolbox.MiniGame.MaterialSynthesis.Unsupported",
                        "navigation_failed" => "Toolbox.MiniGame.MaterialSynthesis.NavigationFailed",
                        _ => "Toolbox.MiniGame.MaterialSynthesis.UnknownFailure",
                    };
                    Instances.TaskQueueViewModel.AddLog(
                        LocalizationHelper.GetStringFormat(
                            "Toolbox.MiniGame.MaterialSynthesis.FailedLog",
                            LocalizationHelper.GetString(reasonKey)),
                        UiLogColor.Error,
                        updateCardImage: true,
                        fetchLatestImage: true,
                        useCardImageAsToolTip: true);
                    break;
                }
        }
    }

    private static void ProcRecruitCalcMsg(JObject details)
    {
        Instances.ToolboxViewModel.ProcRecruitMsg(details);
    }

    private static async Task ProcReportRequest(JObject details)
    {
        string? url = (string?)details["url"];
        if (string.IsNullOrEmpty(url))
        {
            _logger.Error("Report request received with empty URL.");
            return;
        }

        string subTask = details["subtask"]?.ToString() ?? string.Empty;

        // 企鹅物流不收集 txwy 客户端数据
        if (SettingsViewModel.GameSettings.ClientType == ClientType.Txwy && (subTask == "ReportToPenguinStats"))
        {
            _logger.Information("PenguinStats report skipped for txwy client type.");
            return;
        }

        string? reportTargetKey = subTask switch {
            "ReportToPenguinStats" => "Settings.ThirdParty.Group.Penguin",
            "ReportToYituliu" => "Settings.ThirdParty.Group.Yituliu",
            _ => null,
        };
        if (SettingsViewModel.ConnectSettings.IsPCConnectConfig && reportTargetKey is not null)
        {
            Instances.TaskQueueViewModel.AddLog(
                LocalizationHelper.GetStringFormat("Asst.Drop.ReportSkippedForPcClient", LocalizationHelper.GetString(reportTargetKey)),
                UiLogColor.Warning);
            return;
        }

        var headersToken = details["headers"];
        Dictionary<string, string> headers = [];
        if (headersToken is JObject headersObj)
        {
            foreach (var prop in headersObj.Properties())
            {
                headers[prop.Name] = prop.Value.ToString();
            }
        }

        string? body = (string?)details["body"];
        if (string.IsNullOrEmpty(body))
        {
            _logger.Error("Report request received with empty body.");
            return;
        }

        var content = new StringContent(body, Encoding.UTF8, "application/json");

        bool success = false;
        try
        {
            success = await GameDataReportService.PostWithRetryAsync(url, content, headers, subTask, penguinId => {
                if (string.IsNullOrWhiteSpace(SettingsViewModel.ThirdPartyServiceSettings.PenguinId))
                {
                    SettingsViewModel.ThirdPartyServiceSettings.PenguinId = penguinId;
                }

                _logger.Information("New PenguinId got: {PenguinId}", penguinId);
            });
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to report: {Url}", url);
        }

        if (!success)
        {
            Instances.TaskQueueViewModel.AddLog("Failed to report, " + LocalizationHelper.GetString("Asst.Drop.GiveUpUploadingPenguins"), UiLogColor.Warning);
        }
    }

    public bool AsstSetInstanceOption(InstanceOptionKey key, string value)
    {
        return AsstSetInstanceOption(GetHandle(), (AsstInstanceOptionKey)key, value);
    }

    public bool AsstSetStaticOption(AsstStaticOptionKey key, string value)
    {
        return MaaService.AsstSetStaticOption(key, value);
    }

    /// <summary>
    /// 使用 TCP 或 adb devices 命令检查连接。TCP 检测相比 adb devices 更快，但不支持实体机。
    /// </summary>
    /// <param name="adbPath">adb path，用于实体机检测</param>
    /// <param name="address">连接地址</param>
    /// <returns>设备是否在线</returns>
    private static bool CheckConnection(string adbPath, string? address)
    {
        if (string.IsNullOrEmpty(address))
        {
            return false;
        }

        // 实体机可能设备名 -> [host]
        if (!address.Contains(':') && !address.Contains('-'))
        {
            return WinAdapter.GetAdbAddresses(adbPath).Contains(address);
        }

        // normal -> [host]:[port]
        // LdPlayer -> emulator-[port]
        string[] hostAndPort = address.Split([':', '-'], StringSplitOptions.RemoveEmptyEntries);

        if (hostAndPort.Length != 2 || !int.TryParse(hostAndPort[1], out var port))
        {
            return false;
        }

        string host = hostAndPort[0];
        if (host.StartsWith("emulator"))
        {
            host = "127.0.0.1";
            port += 1;
        }

        using var client = new TcpClient();
        try
        {
            IAsyncResult result = client.BeginConnect(host, port, null, null);
            bool success = result.AsyncWaitHandle.WaitOne(TimeSpan.FromSeconds(0.5));

            if (success)
            {
                client.EndConnect(result);
                return true;
            }

            client.Close();
            return false;
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "ADB TCP probe failed for {Address}", address);
            return false;
        }
    }

    /// <summary>
    /// 连接模拟器。
    /// </summary>
    /// <param name="error">具体的连接错误。</param>
    /// <returns>是否成功。</returns>
    public bool AsstConnect(ref string error)
    {
        return AsstConnect(ref error, out _);
    }

    /// <summary>
    /// 连接设备，并区分是否未找到 PC 客户端窗口。
    /// </summary>
    /// <param name="error">具体的连接错误。</param>
    /// <param name="windowNotFound">仅在未找到 PC 客户端窗口时为 true。</param>
    /// <returns>是否成功。</returns>
    public bool AsstConnect(ref string error, out bool windowNotFound)
    {
        windowNotFound = false;

        // 如果启用了 AttachWindow 模式，则使用窗口绑定而非 ADB 连接
        if (SettingsViewModel.ConnectSettings.IsPCConnectConfig)
        {
            return AsstAttachWindowConnect(ref error, out windowNotFound);
        }

        return AsstAdbConnect(ref error);
    }

    /// <summary>
    /// 搜索指定窗口标题的窗口句柄。
    /// </summary>
    /// <param name="windowName">窗口标题（完全匹配）。</param>
    /// <returns>找到的窗口句柄列表。</returns>
    private static List<IntPtr> FindWindowsByName(string windowName)
    {
        var results = new List<IntPtr>();

        PInvoke.EnumWindows((hWnd, lParam) => {
            if (!PInvoke.IsWindowVisible(hWnd))
            {
                return true;
            }

            var len = PInvoke.GetWindowTextLength(hWnd);
            if (len <= 0)
            {
                return true;
            }

            Span<char> buffer = len <= 1024 ? stackalloc char[len + 1] : new char[len + 1];
            int written = PInvoke.GetWindowText(hWnd, buffer);
            var title = new string(buffer[..Math.Max(0, Math.Min(written, buffer.Length))]);

            if (title == windowName)
            {
                results.Add((IntPtr)hWnd);
            }

            return true;
        }, IntPtr.Zero);

        return results;
    }

    /// <summary>
    /// 将连接时绑定的明日方舟窗口从最小化恢复，并移动到主屏幕中央。
    /// </summary>
    public void RestoreGameWindowPosition()
    {
        if (_attachWindowHwnd == IntPtr.Zero)
        {
            _logger.Warning("RestoreGameWindowPosition: no attached window hwnd, connect first");
            return;
        }

        var hwnd = (HWND)_attachWindowHwnd;
        if (PInvoke.IsIconic(hwnd))
        {
            // A minimized window reports iconic coordinates; the restore button must show it before centering it.
            _ = PInvoke.ShowWindow(hwnd, SHOW_WINDOW_CMD.SW_RESTORE);
        }

        if (!PInvoke.GetWindowRect(hwnd, out var rect))
        {
            _logger.Warning("RestoreGameWindowPosition: GetWindowRect failed, hwnd: {Hwnd}", hwnd);
            return;
        }

        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;
        int screenWidth = PInvoke.GetSystemMetrics(SYSTEM_METRICS_INDEX.SM_CXSCREEN);
        int screenHeight = PInvoke.GetSystemMetrics(SYSTEM_METRICS_INDEX.SM_CYSCREEN);

        PInvoke.SetWindowPos(
            hwnd,
            (HWND)IntPtr.Zero,
            (screenWidth - width) / 2,
            (screenHeight - height) / 2,
            0,
            0,
            SET_WINDOW_POS_FLAGS.SWP_NOSIZE | SET_WINDOW_POS_FLAGS.SWP_NOZORDER | SET_WINDOW_POS_FLAGS.SWP_NOACTIVATE);

        _logger.Information("RestoreGameWindowPosition: moved window to screen center, hwnd: {Hwnd}", hwnd);
    }

    /// <summary>
    /// Minimizes the attached game window without waiting for its UI thread.
    /// </summary>
    public void MinimizeGameWindow()
    {
        var hwnd = (HWND)_attachWindowHwnd;
        if (_attachWindowHwnd == IntPtr.Zero || !PInvoke.IsWindow(hwnd))
        {
            _logger.Warning("Cannot minimize game window: no valid attached window, connect first");
            return;
        }

        if (!PInvoke.ShowWindowAsync(hwnd, SHOW_WINDOW_CMD.SW_FORCEMINIMIZE))
        {
            _logger.Warning("Failed to request game window minimization for HWND {Hwnd}, error: {Error}", hwnd, Marshal.GetLastWin32Error());
            return;
        }

        _logger.Information("Requested game window minimization for HWND {Hwnd}", hwnd);
    }

    /// <summary>
    /// Applies a task-time game audio mute setting change without reconnecting Core.
    /// </summary>
    /// <param name="enabled">Whether task-time muting is enabled.</param>
    public void UpdateGameAudioMute(bool enabled)
    {
        if (_attachWindowHwnd == IntPtr.Zero)
        {
            return;
        }

        if (!enabled)
        {
            if (_runningState.GetIdle())
            {
                GameAudioMuteManager.Restore();
            }
            else
            {
                GameAudioMuteManager.Restore(restoreWindow: false);
            }

            return;
        }

        if (!_runningState.GetIdle())
        {
            GameAudioMuteManager.Start(_attachWindowHwnd, () => !_runningState.GetIdle());
        }
    }

    /// <summary>
    /// 通过 AttachWindow 绑定 Win32 窗口。
    /// 自动搜索当前客户端版本对应的游戏窗口。
    /// </summary>
    /// <param name="error">具体的连接错误。</param>
    /// <param name="windowNotFound">仅在窗口搜索结果为空时为 true。</param>
    /// <returns>是否成功。</returns>
    private bool AsstAttachWindowConnect(ref string error, out bool windowNotFound)
    {
        windowNotFound = false;
        _lastConnectionError = string.Empty;

        if (!Bootstrapper.IsUserAdministrator())
        {
            var result = Application.Current.Dispatcher.Invoke(() =>
                MessageBoxHelper.Show(
                    LocalizationHelper.GetString("Connection.AttachWindow.NeedAdmin"),
                    "MAA",
                    MessageBoxButton.YesNo,
                    MessageBoxImage.Question));

            if (result == MessageBoxResult.No)
            {
                error = LocalizationHelper.GetString("Connection.AttachWindow.RestartAsAdminFailed");
                return false;
            }

            Bootstrapper.RestartAsAdmin();
            return false;
        }

        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.AttachWindow.Warning"), UiLogColor.Error);
        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.AttachWindow.WarningRecommendation"), UiLogColor.Rainbow);

        string targetWindowName = SettingsViewModel.GameSettings.ClientType.ToGameWindowName();
        var foundWindows = FindWindowsByName(targetWindowName);

        if (foundWindows.Count == 0)
        {
            windowNotFound = true;
            error = LocalizationHelper.GetStringFormat("Asst.Connection.AttachWindow.NotFound", targetWindowName);
            Instances.TaskQueueViewModel.AddLog(error, UiLogColor.Error);
            _logger.Warning("AttachWindow: No window found with name {WindowName}", targetWindowName);
            return false;
        }

        var hwnd = foundWindows[0];
        _attachWindowHwnd = hwnd;

        if (foundWindows.Count > 1)
        {
            // 找到多个窗口，使用第一个并记录日志
            var multipleMsg = LocalizationHelper.GetStringFormat("Asst.Connection.AttachWindow.MultipleFound", foundWindows.Count, targetWindowName);
            Instances.TaskQueueViewModel.AddLog(multipleMsg, UiLogColor.Info);
            _logger.Warning("AttachWindow: Multiple windows found with name {WindowName}, count: {Count}, using first one: {Hwnd}", targetWindowName, foundWindows.Count, hwnd);
        }
        else
        {
            var foundMsg = LocalizationHelper.GetStringFormat("Asst.Connection.AttachWindow.Found", targetWindowName);
            Instances.TaskQueueViewModel.AddLog(foundMsg, UiLogColor.Info);
            _logger.Information("AttachWindow: Found window \"{WindowName}\" with HWND: {Hwnd}", targetWindowName, hwnd);
        }

        if (SettingsViewModel.ConnectSettings.ExtraConfig is not Win32Extra win32Extra)
        {
            return false;
        }
        var screencapMethod = (ulong)win32Extra.ScreencapMethod;
        var mouseMethod = (ulong)win32Extra.MouseMethod;
        var keyboardMethod = (ulong)win32Extra.KeyboardMethod;

        // Connecting Core takes screenshots that can already move or transparently restore the window.
        GameAudioMuteManager.CaptureWindowPlacement(hwnd);
        bool ret = AsstAttachWindow(GetHandle(), hwnd, screencapMethod, mouseMethod, keyboardMethod);

        if (!ret)
        {
            GameAudioMuteManager.Restore();

            // 等待回调完成以获取详细错误信息
            System.Threading.Thread.Sleep(1000);

            if (!string.IsNullOrEmpty(_lastConnectionError))
            {
                error = _lastConnectionError;
            }
            else
            {
                error = LocalizationHelper.GetString("Asst.Connection.AttachWindow.Failed");
            }

            Instances.TaskQueueViewModel.AddLog(error, UiLogColor.Error);
        }

        return ret;
    }

    /// <summary>
    /// 通过 ADB 连接模拟器。
    /// </summary>
    /// <param name="error">具体的连接错误。</param>
    /// <returns>是否成功。</returns>
    private bool AsstAdbConnect(ref string error)
    {
        _lastConnectionError = string.Empty;

        if (SettingsViewModel.ConnectSettings.AutoDetectConnection)
        {
            if (!AutoDetectConnection(ref error))
            {
                return false;
            }
        }

        // 必须在自动探测之后下发：AutoDetectConnection 可能把 ConnectConfig / ConnectAddress
        // 换成另一个模拟器（例如从其他预设探测到 WSA）。若在下发连接前就取 Extras 与 ClientType，
        // 核心收到的仍是探测前的旧配置 —— 切到 WSA 时会拿不到 WsaExtra（窗口抓帧/触控退回通用实现）
        // 也拿不到 ClientType（游戏包名/窗口名匹配失败）。
        // 对 MuMu12 / LDPlayer / ModAVD 无副作用：探测只会把 ConnectConfig 改成它们之一，
        // 那时取到的正是探测结果对应的 Extras，与探测前保持一致的语义，链路反而更一致。
        ApplyConnectionExtras();

        if (Connected && _connectedAdb == SettingsViewModel.ConnectSettings.AdbPath &&
            _connectedAddress == SettingsViewModel.ConnectSettings.ConnectAddress)
        {
            var actualConnectionStatus = CheckConnection(_connectedAdb, _connectedAddress);
            if (!actualConnectionStatus)
            {
                Connected = false;
                _logger.Information("Connection lost to {ConnectedAdb} {ConnectedAddress}", _connectedAdb, _connectedAddress);
                error = LocalizationHelper.GetString("Connection.Lost");
            }
            else
            {
                _logger.Information("Already connected to {ConnectedAdb} {ConnectedAddress}", _connectedAdb, _connectedAddress);
                if (!Instances.TaskQueueViewModel.EnableAutoReload)
                {
                    return true;
                }

                _logger.Information("Forced reload resource");
                if (!LoadResource())
                {
                    error = LocalizationHelper.GetString("TaskQueue.LoadResourceFailed");
                    return false;
                }

                ToastNotification.ShowDirect("Auto Reload");

                return true;
            }
        }

        bool ret = AsstConnect(GetHandle(), SettingsViewModel.ConnectSettings.AdbPath, SettingsViewModel.ConnectSettings.ConnectAddress, SettingsViewModel.ConnectSettings.ConnectConfig.ToString());

        // 如果连接失败，等待回调完成以获取详细错误信息
        if (!ret)
        {
            System.Threading.Thread.Sleep(1000);
        }

        // 尝试默认的备选端口
        if (!ret && SettingsViewModel.ConnectSettings.AutoDetectConnection)
        {
            if (SettingsViewModel.ConnectSettings.DefaultAddress.TryGetValue(SettingsViewModel.ConnectSettings.ConnectConfig.ToString(), out var value))
            {
                foreach (var address in value
                             .TakeWhile(_ => !_runningState.GetIdle()))
                {
                    // 每轮现取句柄：循环跨越秒级等待，期间退出销毁会使快照句柄悬垂；
                    // 得 Zero 即实例已销毁（进程退出中），放弃重试
                    var handle = GetHandle();
                    if (handle == AsstHandle.Zero)
                    {
                        return false;
                    }

                    ret = AsstConnect(handle, SettingsViewModel.ConnectSettings.AdbPath, address, SettingsViewModel.ConnectSettings.ConnectConfig.ToString());
                    if (!ret)
                    {
                        continue;
                    }

                    SettingsViewModel.ConnectSettings.ConnectAddress = address;
                    break;
                }
            }
            else
            {
                Execute.OnUIThreadAsync(
                    () => {
                        Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Connection.AutoDetectConnection.NotSupported"), UiLogColor.Error);
                    });
            }
        }

        if (!ret)
        {
            // 等待回调完成以获取详细错误信息
            System.Threading.Thread.Sleep(1000);
            if (!string.IsNullOrEmpty(_lastConnectionError))
            {
                error = _lastConnectionError;
            }
            else
            {
                error = LocalizationHelper.GetString("Connection.ConnectFailed") + "\n" + LocalizationHelper.GetString("Connection.CheckSettings");
            }
        }
        else if (SettingsViewModel.ConnectSettings.AutoDetectConnection && !SettingsViewModel.ConnectSettings.AlwaysAutoDetectConnection)
        {
            SettingsViewModel.ConnectSettings.AutoDetectConnection = false;
        }

        return ret;
    }

    /// <summary>
    /// 下发当前连接配置对应的模拟器 Extras 与实例选项 <see cref="InstanceOptionKey.ClientType"/>。
    /// 必须在自动探测之后调用，否则核心拿到的是探测前的旧预设。
    /// </summary>
    private void ApplyConnectionExtras()
    {
        if (ConnectSettingsUserControlModel.Instance.ExtraConfig is MuMu12Extra mumu12)
        {
            AsstSetConnectionExtrasMuMu(mumu12.Config);
        }
        else if (ConnectSettingsUserControlModel.Instance.ExtraConfig is LDPlayerExtra ldPlayer)
        {
            AsstSetConnectionExtrasLdPlayer(ldPlayer.Config);
        }
        else if (SettingsViewModel.ConnectSettings.ExtraConfig is ModAvdExtra modAvd)
        {
            AsstSetConnectionExtrasModAvd(modAvd.Config);
        }
        else if (SettingsViewModel.ConnectSettings.ExtraConfig is WsaExtra wsa)
        {
            AsstSetConnectionExtrasWsa(wsa.Config);
        }
        else if (SettingsViewModel.ConnectSettings.ExtraConfig is ArpsExtra arps)
        {
            AsstSetConnectionExtrasArps(arps.Config);
        }

        switch (SettingsViewModel.ConnectSettings.ConnectConfig)
        {
            case ConnectConfig.WSA:
            case ConnectConfig.WSAOld:
            case ConnectConfig.Androws:
                AsstSetInstanceOption(InstanceOptionKey.ClientType, SettingsViewModel.GameSettings.ClientType.ToCustomString());
                break;
            default:
                AsstSetInstanceOption(InstanceOptionKey.ClientType, string.Empty);
                break;
        }
    }

    private static bool AutoDetectConnection(ref string error)
    {
        if (SettingsViewModel.ConnectSettings.ConnectConfig == ConnectConfig.MuMuArm)
        {
            return SettingsViewModel.ConnectSettings.DetectAdbConfig(ref error);
        }

        var adbPath = SettingsViewModel.ConnectSettings.AdbPath;
        bool adbResult = !string.IsNullOrEmpty(adbPath) &&
                         File.Exists(adbPath) &&
                         Path.GetFileName(adbPath).Contains("adb", StringComparison.InvariantCultureIgnoreCase) &&
                         CheckConnection(adbPath, SettingsViewModel.ConnectSettings.ConnectAddress);

        if (adbResult)
        {
            error = string.Empty;
            return true;
        }

        // 蓝叠的特殊处理
        {
            string bsHvAddress = SettingsViewModel.ConnectSettings.TryToSetBlueStacksHyperVAddress() ?? string.Empty;
            bool bsResult = CheckConnection(adbPath, bsHvAddress);
            if (bsResult)
            {
                error = string.Empty;
                if (string.IsNullOrEmpty(SettingsViewModel.ConnectSettings.AdbPath) && SettingsViewModel.ConnectSettings.DetectAdbConfig(ref error))
                {
                    return string.IsNullOrEmpty(error);
                }

                SettingsViewModel.ConnectSettings.ConnectAddress = bsHvAddress;
                return true;
            }
        }

        if (SettingsViewModel.ConnectSettings.DetectAdbConfig(ref error))
        {
            // https://github.com/MaaAssistantArknights/MaaAssistantArknights/issues/8547
            // DetectAdbConfig 会把 ConnectAddress 变成第一个不是 emulator 开头的地址，可能会存在多开问题
            error = string.Empty;
            return true;
        }

        return false;
    }

    private AsstTaskId AsstAppendTaskWithEncoding(AsstTaskType type, JObject? taskParams = null)
    {
        taskParams ??= [];
        return AsstAppendTask(GetHandle(), type.ToString(), JsonConvert.SerializeObject(taskParams));
    }

    private bool AsstSetTaskParamsWithEncoding(AsstTaskId id, JObject? taskParams = null)
    {
        if (id == 0)
        {
            return false;
        }

        taskParams ??= [];
        return AsstSetTaskParams(GetHandle(), id, JsonConvert.SerializeObject(taskParams));
    }

    /// <summary>
    /// WPF 区分任务的类型
    /// </summary>
    public enum TaskType
    {
        /// <summary>开始唤醒</summary>
        StartUp,

        /// <summary>关闭游戏</summary>
        CloseDown,

        /// <summary>理智作战</summary>
        Fight,

        /// <summary>干员培养</summary>
        OperProgress,

        /// <summary>自动公招</summary>
        Recruit,

        /// <summary>基建</summary>
        Infrast,

        /// <summary>获取信用点/访问好友/信用商店</summary>
        Mall,

        /// <summary>领奖励/邮箱/幸运墙等</summary>
        Award,

        /// <summary>自动肉鸽</summary>
        Roguelike,

        /// <summary>公招识别</summary>
        RecruitCalc,

        /// <summary>自动战斗</summary>
        Copilot,

        /// <summary>仓库识别</summary>
        Depot,

        /// <summary>干员识别</summary>
        OperBox,

        /// <summary>抽卡</summary>
        Gacha,

        /// <summary>生息演算</summary>
        Reclamation,

        /// <summary>卫戍协议</summary>
        StrongholdProtocol,

        /// <summary>更新用户数据</summary>
        UserDataUpdate,

        /// <summary>仓库维护</summary>
        DepotMaintain,

        /// <summary>更换主题</summary>
        SwitchTheme,

        /// <summary>小游戏</summary>
        MiniGame,

        /// <summary>自定义任务s</summary>
        Custom,
    }

    private readonly ObservableDictionary<AsstTaskId, (TaskType Type, TaskStatus Status)> _tasksStatus = [];

    public IReadOnlyDictionary<AsstTaskId, (TaskType Type, TaskStatus Status)> TasksStatus => new Dictionary<AsstTaskId, (TaskType, TaskStatus)>(_tasksStatus);

    public delegate void TaskStatusDelegate(int taskId, TaskItemStatus status);

    public event TaskStatusDelegate? OnTaskStatusChanged;

    private bool UpdateTaskStatus(AsstTaskId id, TaskStatus status)
    {
        if (id <= 0)
        {
            return false;
        }

        if (!_tasksStatus.TryGetValue(id, out var value))
        {
            _logger.Error("Task ID {TaskId} not found in _tasksStatus", id);
            return false;
        }

        if (value.Status == TaskStatus.Idle && status == TaskStatus.InProgress)
        {
            RunningState.Instance.ResetTimeout(); // 进入新任务时重置超时计时
        }

        _tasksStatus[id] = (value.Type, status);
        OnTaskStatusChanged?.Invoke(id, (TaskItemStatus)status);
        if (status == TaskStatus.InProgress)
        {
            TaskSettingVisibilityInfo.Instance.NotifyOfTaskStatus();
        }

        return true;
    }

    private static string BuildTaskErrorSummaryLog(string[] failedTaskNames)
    {
        if (failedTaskNames.Length == 0)
        {
            return string.Empty;
        }

        return string.Join('\n', failedTaskNames.Prepend(LocalizationHelper.GetString("Asst.TaskQueue.TaskErrorSummary.Title")));
    }

    private static void AddTaskCompletionLog(string completionLog, bool hasTaskErrors, NotificationMessage notification)
    {
        // 有错误时标题行标红单独成段，理智报告等后续内容留在下一段，避免整卡变红
        // 完成事件只发布一次，分段显示不能再次进入通知触发和历史记录。
        Instances.NotificationService.Notify(NotificationSource.TaskQueue, notification,
            hasTaskErrors ? UiLogColor.Error : UiLogColor.Trace, logContent: completionLog, display: () => {
                if (!hasTaskErrors)
                {
                    Instances.TaskQueueViewModel.DisplayLog(completionLog, splitMode: TaskQueueViewModel.LogCardSplitMode.Both);
                    return;
                }

                var (errorHeadline, extraContent) = SplitTaskCompletionLog(completionLog);
                var hasExtraContent = !string.IsNullOrWhiteSpace(extraContent);
                Instances.TaskQueueViewModel.DisplayLog(errorHeadline, UiLogColor.Error,
                    splitMode: hasExtraContent ? TaskQueueViewModel.LogCardSplitMode.Before : TaskQueueViewModel.LogCardSplitMode.Both);
                if (hasExtraContent)
                {
                    Instances.TaskQueueViewModel.DisplayLog(extraContent, splitMode: TaskQueueViewModel.LogCardSplitMode.After);
                }
            });
    }

    private static (string ErrorHeadline, string ExtraContent) SplitTaskCompletionLog(string completionLog)
    {
        if (string.IsNullOrWhiteSpace(completionLog))
        {
            return (string.Empty, string.Empty);
        }

        int lastLineEnd = completionLog.LastIndexOf('\n');
        if (lastLineEnd < 0)
        {
            return (completionLog, string.Empty);
        }

        string errorHeadline = completionLog[..lastLineEnd].TrimEnd('\r');
        string extraContent = completionLog[(lastLineEnd + 1)..].TrimStart('\r', '\n');
        return (errorHeadline, extraContent);
    }

    public bool AsstAppendCloseDown(ClientType clientType)
    {
        if (!AsstStop())
        {
            _logger.Warning("Failed to stop Asst");
        }

        var (type, param) = new AsstCloseDownTask() { ClientType = clientType }.Serialize();
        return AsstAppendTaskWithEncoding(TaskType.CloseDown, type, param);
    }

    /// <summary>
    /// <c>CloseDown</c> 任务。
    /// </summary>
    /// <param name="clientType">客户端版本。</param>
    /// <returns>是否成功。</returns>
    public bool AsstStartCloseDown(ClientType clientType)
    {
        return AsstAppendCloseDown(clientType) && AsstStart();
    }

    public bool AsstBackToHome()
    {
        return MaaService.AsstBackToHome(GetHandle());
    }

    /// <summary>
    /// 仓库识别。
    /// </summary>
    /// <param name="startImmediately">是否立刻启动。</param>
    /// <returns>是否成功。</returns>
    public bool AsstStartDepot(bool startImmediately = true)
    {
        return AsstAppendTaskWithEncoding(TaskType.Depot, AsstTaskType.Depot) &&
               (!startImmediately || AsstStart());
    }

    /// <summary>
    /// 干员识别。
    /// </summary>
    /// <param name="startImmediately">是否立刻启动。</param>
    /// <returns>是否成功。</returns>
    public bool AsstStartOperBox(bool startImmediately = true)
    {
        return AsstAppendTaskWithEncoding(TaskType.OperBox, AsstTaskType.OperBox) &&
               (!startImmediately || AsstStart());
    }

    /// <summary>
    /// 牛牛抽卡。
    /// </summary>
    /// <param name="once">是否为单抽，默认为 true</param>
    /// <returns>是否成功。</returns>
    public bool AsstStartGacha(bool once = true)
    {
        var task = new AsstCustomTask() {
            CustomTasks = [once ? "GachaOnce" : "GachaTenTimes"],
        };
        var (type, param) = task.Serialize();
        return AsstAppendTaskWithEncoding(TaskType.Gacha, type, param) && AsstStart();
    }

    /// <summary>
    /// 小游戏。
    /// </summary>
    /// <param name="taskName">任务名（tasks.json 中的 key）</param>
    /// <param name="eventShopBlackList">活动商店商品黑名单关键词。</param>
    /// <returns>是否成功。</returns>
    public bool AsstMiniGame(
        string taskName,
        IReadOnlyCollection<string>? eventShopBlackList = null)
    {
        var task = new AsstCustomTask() {
            CustomTasks = [taskName],
            Params = taskName == "SS@Store@Begin" && eventShopBlackList?.Count > 0
                ? JObject.FromObject(new {
                    event_shop = new {
                        blacklist = eventShopBlackList ?? Array.Empty<string>(),
                    },
                })
                : null,
        };

        var (type, param) = task.Serialize();
        return AsstAppendTaskWithEncoding(TaskType.MiniGame, type, param) && AsstStart();
    }

    /// <summary>
    /// 按顺序提交多条小游戏自定义任务并在单条任务链内依次执行。
    /// </summary>
    /// <param name="taskNames">要依次执行的任务名列表（tasks.json 中的 key）。</param>
    /// <returns>追加并启动成功时返回 true。</returns>
    public bool AsstMiniGame(IReadOnlyList<string> taskNames)
    {
        if (taskNames.Count == 0)
        {
            return false;
        }

        var task = new AsstCustomTask {
            CustomTasks = [.. taskNames],
            Sequential = taskNames.Count > 1 ? true : null,
        };
        var (type, param) = task.Serialize();
        return AsstAppendTaskWithEncoding(TaskType.MiniGame, type, param) && AsstStart();
    }

    /// <summary>
    /// 自动提升潜能（牛杂）。
    /// </summary>
    /// <param name="useNormalToken">中坚信物不足时是否消耗普通信物。</param>
    /// <returns>是否成功启动。</returns>
    public bool AsstAutoRaisePotential(bool useNormalToken = false)
    {
        var task = new AsstCustomTask {
            CustomTasks = ["MiniGame@AutoRaisePotential@Begin"],
            Params = useNormalToken
                ? JObject.FromObject(new {
                    auto_raise_potential = new {
                        use_normal_token = true,
                    },
                })
                : null,
        };

        var (type, param) = task.Serialize();
        return AsstAppendTaskWithEncoding(TaskType.MiniGame, type, param) && AsstStart();
    }

    /// <summary>
    /// 生息演算（牛杂）。不走 CustomTask 通道，直接以 Reclamation 任务类型提交；只追加不启动，启动由调用方负责。
    /// </summary>
    /// <param name="task">按当前配置构造的生息演算任务。</param>
    /// <returns>是否成功追加。</returns>
    public bool AsstReclamation(AsstReclamationTask task)
    {
        var (isSuccess, _) = AsstAppendTaskWithEncoding(TaskType.Reclamation, task);
        return isSuccess;
    }

    /// <summary>
    /// 启动卫戍协议极速模拟。
    /// </summary>
    /// <param name="mode">badge / score。</param>
    /// <param name="season">卫戍协议赛季主题（仅 badge）。</param>
    /// <param name="target">角标目标通关次数（3 金 / 6 彩，仅 badge）。</param>
    /// <param name="runs">目标通关局数。</param>
    /// <param name="attempts">总局数上限，0 不限（仅 badge）。</param>
    /// <returns>是否成功启动。</returns>
    public bool AsstStrongholdProtocol(string mode, StrongholdProtocolSeason season, int target, int runs, int attempts = 0)
    {
        var task = new AsstStrongholdProtocolTask {
            Mode = mode,
            Season = season,
            Target = target,
            Runs = runs,
            Attempts = attempts,
        };

        var (isSuccess, _) = AsstAppendTaskWithEncoding(TaskType.StrongholdProtocol, task);
        return isSuccess && AsstStart();
    }

    /// <summary>
    /// 像素画自动填色（牛杂）。短 task 入口 + params.pixel_paint 分组点列。
    /// </summary>
    /// <param name="groups">按色分组后的格子，color 为 0~39。</param>
    /// <param name="swipeEnabled">是否启用拖动绘制（同色同行连续格一次画完）。</param>
    /// <param name="gridDelay">每格额外等待（ms），默认 0；点击与拖动均会应用。</param>
    /// <returns>是否成功启动。</returns>
    public bool AsstPixelPaint(IReadOnlyList<PixelPaintHelper.ColorGroup> groups, bool swipeEnabled = true, int gridDelay = 0)
    {
        var task = new AsstCustomTask {
            CustomTasks = ["MiniGame@PixelPaint@Begin"],
            Params = JObject.FromObject(new {
                pixel_paint = new {
                    swipe = swipeEnabled,
                    grid_delay = gridDelay,
                    groups = groups.Select(g => new {
                        color = g.Color,
                        points = g.Points,
                    }).ToList(),
                },
            }),
        };
        var (type, param) = task.Serialize();
        return AsstAppendTaskWithEncoding(TaskType.MiniGame, type, param) && AsstStart();
    }

    public (bool IsSuccess, int TaskId) AsstAppendTaskWithEncoding(TaskType wpfTasktype, AsstBaseTask task)
    {
        return AsstAppendTaskWithEncoding(wpfTasktype, task.Serialize());
    }

    public (bool IsSuccess, int TaskId) AsstAppendTaskWithEncoding(TaskType wpfTaskType, (AsstTaskType Type, JObject? TaskParams) task)
    {
        task.TaskParams ??= [];
        AsstTaskId id = AsstAppendTask(GetHandle(), task.Type.ToString(), JsonConvert.SerializeObject(task.TaskParams));
        if (id == 0)
        {
            return (false, 0);
        }

        _tasksStatus.Add(id, (wpfTaskType, TaskStatus.Idle));
        return (true, id);
    }

    public bool AsstAppendTaskWithEncoding(TaskType wpfTaskType, AsstTaskType type, JObject? taskParams = null)
    {
        taskParams ??= [];
        AsstTaskId id = AsstAppendTask(GetHandle(), type.ToString(), JsonConvert.SerializeObject(taskParams));
        if (id == 0)
        {
            return false;
        }

        _tasksStatus.Add(id, (wpfTaskType, TaskStatus.Idle));
        return true;
    }

    public bool AsstSetTaskParamsEncoded(AsstTaskId id, AsstBaseTask task)
    {
        return AsstSetTaskParamsEncoded(id, task.Serialize().Params);
    }

    public bool AsstSetTaskParamsEncoded(AsstTaskId id, JObject? taskParams = null)
    {
        if (id == 0)
        {
            return false;
        }

        taskParams ??= [];
        return AsstSetTaskParams(GetHandle(), id, JsonConvert.SerializeObject(taskParams));
    }

    /// <summary>
    /// 启动。
    /// </summary>
    /// <returns>是否成功。</returns>
    public bool AsstStart()
    {
        var muteStarted = SettingsViewModel.ConnectSettings.ExtraConfig is Win32Extra { MuteWhileRunning: true } &&
                          GameAudioMuteManager.Start(_attachWindowHwnd, () => !_runningState.GetIdle());
        var result = MaaService.AsstStart(GetHandle());
        if (!result && muteStarted)
        {
            GameAudioMuteManager.Restore();
        }

        return result;
    }

    /// <summary>
    /// 运行中。
    /// </summary>
    /// <returns>是否正在运行。</returns>
    public bool AsstRunning()
    {
        return MaaService.AsstRunning(GetHandle());
    }

    /// <summary>
    /// 停止。
    /// </summary>
    /// <returns>是否成功。</returns>
    public bool AsstStop()
    {
        return MaaService.AsstStop(GetHandle());
    }

    /// <summary>
    /// 销毁 Core 实例。可重复调用，锁内原子取走 handle 并清零以保证只销毁一次，
    /// 销毁开始后到达的 Core 回调将被丢弃，销毁完成后恢复游戏音频。销毁统一由 Bootstrapper.Release 触发
    /// （AsstProxy 被静态根持有，终结器永远不会执行，故不设兜底）。
    /// </summary>
    public void AsstDestroy()
    {
        AsstHandle handle;
        lock (_handleLock)
        {
            if (_handle == AsstHandle.Zero)
            {
                return;
            }

            handle = _handle;
            _handle = AsstHandle.Zero;
            _destroying = true;
            Connected = false;
        }

        MaaService.AsstDestroy(handle);
        GameAudioMuteManager.Restore();
    }
}

/// <summary>
/// MaaCore 消息。
/// </summary>
public enum AsstMsg
{
    /* Global Info */

    /// <summary>
    /// 内部错误。
    /// </summary>
    InternalError = 0,

    /// <summary>
    /// 初始化失败。
    /// </summary>
    InitFailed,

    /// <summary>
    /// 连接相关错误。
    /// </summary>
    ConnectionInfo,

    /// <summary>
    /// 全部任务完成。
    /// </summary>
    AllTasksCompleted,

    /// <summary>
    /// 外部异步调用信息
    /// </summary>
    AsyncCallInfo,

    /// <summary>
    /// 实例已销毁
    /// </summary>
    Destroyed,

    /* TaskChain Info */

    /// <summary>
    /// 任务链执行/识别错误。
    /// </summary>
    TaskChainError = 10000,

    /// <summary>
    /// 任务链开始。
    /// </summary>
    TaskChainStart,

    /// <summary>
    /// 任务链完成。
    /// </summary>
    TaskChainCompleted,

    /// <summary>
    /// 任务链额外信息。
    /// </summary>
    TaskChainExtraInfo,

    /// <summary>
    /// 任务链手动停止
    /// </summary>
    TaskChainStopped,

    /* SubTask Info */

    /// <summary>
    /// 原子任务执行/识别错误。
    /// </summary>
    SubTaskError = 20000,

    /// <summary>
    /// 原子任务开始。
    /// </summary>
    SubTaskStart,

    /// <summary>
    /// 原子任务完成。
    /// </summary>
    SubTaskCompleted,

    /// <summary>
    /// 原子任务额外信息。
    /// </summary>
    SubTaskExtraInfo,

    /// <summary>
    /// 原子任务手动停止
    /// </summary>
    SubTaskStopped,

    /// <summary>
    /// 上报请求
    /// </summary>
    ReportRequest = 30000,
}

/// <summary>
/// 任务状态
/// </summary>
public enum TaskStatus
{
    /// <summary>
    /// 未开始
    /// </summary>
    Idle = 0,

    /// <summary>
    /// 进行中
    /// </summary>
    InProgress = 1,

    /// <summary>
    /// 已完成
    /// </summary>
    Completed = 2,

    /// <summary>
    /// 错误终止
    /// </summary>
    Error = 3,
}

public enum AsstStaticOptionKey
{
    /// <summary>
    /// 无效
    /// </summary>
    Invalid,

    /// <summary>
    /// 用CPU进行OCR
    /// </summary>
    CpuOCR,

    /// <summary>
    /// 用GPU进行OCR
    /// </summary>
    GpuOCR,
}

public enum InstanceOptionKey
{
    /* Deprecated */ // MinitouchEnabled = 1,

    /// <summary>
    /// Indicates the touch mode.
    /// </summary>
    TouchMode = 2,

    /// <summary>
    /// Indicates whether the deployment should be paused.
    /// </summary>
    DeploymentWithPause = 3,

    /// <summary>
    /// Indicates whether AdbLite is used.
    /// </summary>
    AdbLiteEnabled = 4,

    /// <summary>
    /// Indicates whether the ADB server process should be killed when the instance is exited.
    /// </summary>
    KillAdbOnExit = 5,

    /// <summary>
    /// Indicates the client type (game channel) used for resolving PackageName on connect.
    /// </summary>
    ClientType = 6,
}
