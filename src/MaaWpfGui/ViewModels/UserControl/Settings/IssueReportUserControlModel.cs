// <copyright file="IssueReportUserControlModel.cs" company="MaaAssistantArknights">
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
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using HandyControl.Controls;
using HandyControl.Data;
using JetBrains.Annotations;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Serilog;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Settings;

/// <summary>
/// 问题反馈
/// </summary>
public class IssueReportUserControlModel : PropertyChangedBase
{
    private static readonly ILogger _logger = Log.ForContext<IssueReportUserControlModel>();

    static IssueReportUserControlModel()
    {
        Instance = new();
    }

    public static IssueReportUserControlModel Instance { get; }

    public void OpenDebugFolder()
    {
        try
        {
            if (!Directory.Exists(PathsHelper.DebugDir))
            {
                Directory.CreateDirectory(PathsHelper.DebugDir);
            }

            Process.Start("explorer.exe", PathsHelper.DebugDir);
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.BackstageExplorer);
        }
        catch (Exception ex)
        {
            ToastNotification.ShowDirect(LocalizationHelper.GetStringFormat("Error.FailedToOpenFolder", ex.Message));
            _logger.Error(ex, "Failed to open debug folder");
        }
    }

    public void OpenReportsFolder()
    {
        try
        {
            if (!Directory.Exists(PathsHelper.ReportsDir))
            {
                Directory.CreateDirectory(PathsHelper.ReportsDir);
            }

            Process.Start("explorer.exe", PathsHelper.ReportsDir);
        }
        catch (Exception ex)
        {
            ToastNotification.ShowDirect(LocalizationHelper.GetStringFormat("Error.FailedToOpenFolder", ex.Message));
            _logger.Error(ex, "Failed to open reports folder");
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether 图片缓存清空中。
    /// </summary>
    public bool IsClearingImageCache
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                NotifyOfPropertyChange(nameof(CanClearImageCache));
            }
        }
    }

    /// <summary>
    /// Gets a value indicating whether 当前可清空图片缓存（非清空中）。
    /// </summary>
    public bool CanClearImageCache => !IsClearingImageCache;

    /// <summary>
    /// 清空图片缓存 仅删除 cache 目录和 debug 目录中的图片文件，保留文件夹结构
    /// </summary>
    /// <returns>Task</returns>
    public Task ClearImageCache() => ClearImageCache(null);

    internal async Task ClearImageCache(GrowlHelper.WindowTarget? target)
    {
        var result = MessageBoxHelper.Show(
            LocalizationHelper.GetString("Error.ClearImageCache.Tip"),
            LocalizationHelper.GetString("Common.Warning"),
            MessageBoxButton.OKCancel,
            MessageBoxImage.Error,
            ok: LocalizationHelper.GetString("Common.Confirm"),
            cancel: LocalizationHelper.GetString("Common.Cancel"),
            defaultResult: MessageBoxResult.Cancel);
        if (result != MessageBoxResult.OK)
        {
            return;
        }

        IsClearingImageCache = true;
        try
        {
            var imageExtensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                ".jpg", ".jpeg", ".png",
            };

            // 枚举与删除为纯 IO，移入后台线程避免文件多时冻结 UI；结束后需回 UI 线程展示结果，故不加 ConfigureAwait(false)
            int deletedCount = await Task.Run(() => {
                int count = 0;

                if (Directory.Exists(PathsHelper.CacheDir))
                {
                    count += DeleteImageFiles(PathsHelper.CacheDir, imageExtensions);
                }

                if (Directory.Exists(PathsHelper.DebugDir))
                {
                    count += DeleteImageFiles(PathsHelper.DebugDir, imageExtensions);
                }

                return count;
            });

            var messageKey = deletedCount > 0 ? "Error.ClearImageCacheSuccessful" : "Error.ClearImageCacheAlreadyEmpty";
            ShowGrowl(LocalizationHelper.GetString(messageKey), target);
        }
        catch (Exception ex)
        {
            ShowGrowl($"{LocalizationHelper.GetString("Error.ClearImageCacheException")}\n{ex.Message}", target);
            _logger.Error(ex, "Failed to clear image cache");
        }
        finally
        {
            IsClearingImageCache = false;
        }
    }

    /// <summary>
    /// 删除指定目录及其子目录中的所有图片文件。
    /// </summary>
    private static int DeleteImageFiles(string dir, HashSet<string> imageExtensions)
    {
        int deletedCount = 0;
        foreach (var file in Directory.EnumerateFiles(dir, "*", SearchOption.AllDirectories))
        {
            string extension = Path.GetExtension(file);
            if (imageExtensions.Contains(extension))
            {
                try
                {
                    File.Delete(file);
                    deletedCount++;
                }
                catch (Exception ex)
                {
                    _logger.Warning(ex, "Failed to delete image file: {File}", file);
                }
            }
        }

        return deletedCount;
    }

    /// <summary>
    /// Gets or sets a value indicating whether 日志压缩包生成中。
    /// </summary>
    public bool IsGeneratingSupportPayload
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                NotifyOfPropertyChange(nameof(CanGenerateSupportPayload));
            }
        }
    }

    /// <summary>
    /// Gets a value indicating whether 当前可生成日志压缩包（非生成中）。
    /// </summary>
    public bool CanGenerateSupportPayload => !IsGeneratingSupportPayload;

    /// <summary>
    /// 生成日志压缩包
    /// </summary>
    /// <returns>Task</returns>
    public async Task GenerateSupportPayload()
    {
        IsGeneratingSupportPayload = true;
        try
        {
            const int PartSize = 20 * 1024 * 1024; // 20 MB
            string reportNameBase = $"report_{DateTimeOffset.Now:MM-dd_HH-mm-ss}";
            string fullZipPath = Path.Combine(PathsHelper.ReportsDir, $"{reportNameBase}.zip");

            // 目录复制与压缩为纯 IO，移入后台线程避免冻结 UI；结束后需回 UI 线程展示结果，故不加 ConfigureAwait(false)
            await Task.Run(() => {
                string tempPath = Path.Combine(PathsHelper.ReportsDir, $"maa-report-{Guid.NewGuid()}");
                Directory.CreateDirectory(tempPath);

                if (!Directory.Exists(PathsHelper.ReportsDir))
                {
                    Directory.CreateDirectory(PathsHelper.ReportsDir);
                }

                // 复制文件
                CopyDirectoryIfExists(PathsHelper.DebugDir, Path.Combine(tempPath, "debug"),
                    f => { return !Path.GetFileName(f).StartsWith("report", StringComparison.OrdinalIgnoreCase); });
                CopyDirectoryIfExists(PathsHelper.ResourceDir, Path.Combine(tempPath, "resource"),
                    f => { return Path.GetFileName(f).Contains("_custom.", StringComparison.OrdinalIgnoreCase); });
                CopyDirectoryIfExists(PathsHelper.ConfigDir, Path.Combine(tempPath, "config"));
                RedactUpdateCredentials(Path.Combine(tempPath, "config"));
                CopyDirectoryIfExists(PathsHelper.CacheDir, Path.Combine(tempPath, "cache"));

                string partsFolder = Path.Combine(PathsHelper.ReportsDir, $"{reportNameBase}_parts");
                if (!Directory.Exists(partsFolder))
                {
                    Directory.CreateDirectory(partsFolder);
                }

                // ====== part01：config + resource + cache + debug 根目录文件 ======
                List<string> part01Files = [];

                string[] categories = ["config", "resource", "cache"];
                foreach (string category in categories)
                {
                    string categoryPath = Path.Combine(tempPath, category);
                    if (Directory.Exists(categoryPath))
                    {
                        part01Files.AddRange(Directory.EnumerateFiles(categoryPath, "*", SearchOption.AllDirectories));
                    }
                }

                string debugPath = Path.Combine(tempPath, "debug");
                if (Directory.Exists(debugPath))
                {
                    // 只取 debug 根目录文件
                    var debugRootFiles = Directory.EnumerateFiles(debugPath, "*", SearchOption.TopDirectoryOnly).ToList();
                    part01Files.AddRange(debugRootFiles);
                }

                if (part01Files.Count > 0)
                {
                    string part01Path = Path.Combine(partsFolder, $"{reportNameBase}_part01.zip");
                    using var fs = new FileStream(part01Path, FileMode.Create);
                    using var archive = new ZipArchive(fs, ZipArchiveMode.Create);
                    foreach (var file in part01Files)
                    {
                        string entryName = Path.GetRelativePath(tempPath, file).Replace("\\", "/");
                        var entry = archive.CreateEntry(entryName, CompressionLevel.SmallestSize);

                        using var entryStream = entry.Open();
                        using var fileStream = File.OpenRead(file);
                        fileStream.CopyTo(entryStream);
                    }
                }

                // ====== part02：debug 子目录文件按 PartSize 分卷 ======
                var threeDaysAgo = DateTime.Now.AddDays(-3);
                var debugSubFiles = Directory.EnumerateFiles(debugPath, "*", SearchOption.AllDirectories)
                    .Where(f => Path.GetDirectoryName(f) != debugPath)
                    .Where(f => new FileInfo(f).LastWriteTime >= threeDaysAgo)
                    .ToList();

                int partNumber = 2;
                while (debugSubFiles.Count > 0)
                {
                    string partFileName = $"{reportNameBase}_part{partNumber:D2}.zip";
                    string partPath = Path.Combine(partsFolder, partFileName);

                    using (var fs = new FileStream(partPath, FileMode.Create))
                    {
                        using var archive = new ZipArchive(fs, ZipArchiveMode.Create);
                        long currentSize = 0;
                        List<string> processedFiles = [];

                        foreach (var file in debugSubFiles.ToList())
                        {
                            var fileInfo = new FileInfo(file);

                            if (currentSize + fileInfo.Length > PartSize && currentSize > 0)
                            {
                                break;
                            }

                            string entryName = Path.GetRelativePath(tempPath, file).Replace("\\", "/");
                            var entry = archive.CreateEntry(entryName, CompressionLevel.SmallestSize);

                            using (var entryStream = entry.Open())
                            {
                                using var fileStream = File.OpenRead(file);
                                fileStream.CopyTo(entryStream);
                            }

                            currentSize += fileInfo.Length;
                            processedFiles.Add(file);
                        }

                        debugSubFiles.RemoveAll(f => processedFiles.Contains(f));
                    }

                    partNumber++;
                }

                // ====== 生成完整压缩包 ======
                ZipFile.CreateFromDirectory(tempPath, fullZipPath, CompressionLevel.SmallestSize, includeBaseDirectory: false);

                // 清理临时目录
                Directory.Delete(tempPath, recursive: true);
            });

            ShowGrowl($"{LocalizationHelper.GetString("Error.GenerateSupportPayloadSuccessful")}\n{fullZipPath}");
            OpenReportsFolder();
        }
        catch (Exception ex)
        {
            ShowGrowl($"{LocalizationHelper.GetString("Error.GenerateSupportPayloadException")}\n{ex.Message}");
            _logger.Error(ex, "Failed to create support payload");
        }
        finally
        {
            IsGeneratingSupportPayload = false;
        }
    }

    private static void RedactUpdateCredentials(string configDir)
    {
        if (!Directory.Exists(configDir))
        {
            return;
        }

        foreach (string file in Directory.EnumerateFiles(configDir, "gui.new.json*", SearchOption.AllDirectories))
        {
            JObject config;
            try
            {
                config = JObject.Parse(File.ReadAllText(file));
            }
            catch (JsonException ex)
            {
                // 损坏的配置无法可靠移除凭据，不将其收入反馈包；仅删除临时副本。
                File.Delete(file);
                _logger.Warning(ex, "Excluded unreadable configuration from support payload: {File}", Path.GetFileName(file));
                continue;
            }

            var credentials = config.Descendants().OfType<JProperty>()
                .Where(property => property.Name.Equals("GitHubToken", StringComparison.OrdinalIgnoreCase) ||
                    property.Name.Equals("MirrorChyanCdk", StringComparison.OrdinalIgnoreCase))
                .ToList();
            if (credentials.Count == 0)
            {
                continue;
            }

            foreach (var credential in credentials)
            {
                credential.Remove();
            }

            File.WriteAllText(file, config.ToString());
        }
    }

    /*
    /// <summary>
    /// 删除目录下的所有文件和子目录，排除指定的文件名。
    /// </summary>
    private static void DeleteDirectoryContentsExcept(string dir, IEnumerable<string> excludeFileNames)
    {
        var excludeSet = excludeFileNames.ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var file in Directory.EnumerateFiles(dir))
        {
            if (excludeSet.Contains(Path.GetFileName(file)))
            {
                continue;
            }

            File.Delete(file);
        }

        foreach (var subDir in Directory.EnumerateDirectories(dir))
        {
            Directory.Delete(subDir, recursive: true);
        }
    }
    */

    /// <summary>
    /// 从 sourceDir 复制文件到 targetDir，支持过滤。
    /// </summary>
    private static void CopyDirectoryIfExists(string? sourceDir, string targetDir, Func<string, bool>? filter = null)
    {
        if (string.IsNullOrWhiteSpace(sourceDir) || !Directory.Exists(sourceDir))
        {
            return;
        }

        foreach (var file in Directory.EnumerateFiles(sourceDir, "*", SearchOption.AllDirectories))
        {
            if (filter != null && !filter(file))
            {
                continue;
            }

            string relative = Path.GetRelativePath(sourceDir, file);
            string dest = Path.Combine(targetDir, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
            try
            {
                File.Copy(file, dest, true);
            }
            catch (IOException ex)
            {
                // 某些文件可能被占用，忽略复制失败
                _logger.Warning(ex, "Skipped locked or unreadable file {File} while collecting issue report", file);
            }
            catch (UnauthorizedAccessException ex)
            {
                // 也忽略权限问题
                _logger.Warning(ex, "Skipped inaccessible file {File} while collecting issue report", file);
            }
        }
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public void SetAcknowledgedNightlyWarning()
    {
        // 其实不应该放这里，但懒得写一个新的方法，就塞到这里了
        AchievementTrackerHelper.Instance.Unlock(AchievementIds.ProblemFeedback);
        VersionUpdateSettingsUserControlModel.Instance.HasAcknowledgedNightlyWarning = true;
    }

    private static void ShowGrowl(string message, GrowlHelper.WindowTarget? target = null)
    {
        var growlInfo = new GrowlInfo {
            IsCustom = true,
            Message = message,
            Token = target?.Token,
            IconKey = "HangoverGeometry",
            IconBrushKey = "PallasBrush",
        };
        GrowlHelper.Show(InfoType.Info, message, () => Growl.Info(growlInfo), target);
    }
}
