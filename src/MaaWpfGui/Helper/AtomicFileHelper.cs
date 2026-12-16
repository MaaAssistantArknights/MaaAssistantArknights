// <copyright file="AtomicFileHelper.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Serilog;

namespace MaaWpfGui.Helper;

/// <summary>
/// 先写同目录临时文件再改名替换，写入中途崩溃时目标文件保持完整；flushToDisk 为 false 时不防断电。
/// </summary>
public static class AtomicFileHelper
{
    private const string TempSuffix = ".tmp";
    private const int MoveRetryCount = 3;
    private const int MoveRetryDelayMs = 50;

    private static readonly UTF8Encoding _utf8NoBom = new(false);
    private static readonly ILogger _logger = Log.ForContext(typeof(AtomicFileHelper));

    public static void WriteAllText(string path, string content, bool flushToDisk = true)
    {
        var target = ResolveFinalPath(path);
        var temp = target + TempSuffix;
        using (var fs = new FileStream(temp, FileMode.Create, FileAccess.Write, FileShare.None))
        {
            fs.Write(_utf8NoBom.GetBytes(content));
            if (flushToDisk)
            {
                fs.Flush(flushToDisk: true);
            }
        }

        for (var attempt = 1; ; ++attempt)
        {
            try
            {
                File.Move(temp, target, overwrite: true);
                return;
            }
            catch (Exception e) when (attempt < MoveRetryCount && e is IOException or UnauthorizedAccessException)
            {
                Thread.Sleep(MoveRetryDelayMs);
            }
        }
    }

    public static async Task WriteAllTextAsync(string path, string content, bool flushToDisk = true, CancellationToken cancellationToken = default)
    {
        var target = ResolveFinalPath(path);
        var temp = target + TempSuffix;
        await using (var fs = new FileStream(temp, FileMode.Create, FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous))
        {
            await fs.WriteAsync(_utf8NoBom.GetBytes(content), cancellationToken).ConfigureAwait(false);
            if (flushToDisk)
            {
                fs.Flush(flushToDisk: true);
            }
        }

        for (var attempt = 1; ; ++attempt)
        {
            try
            {
                File.Move(temp, target, overwrite: true);
                return;
            }
            catch (Exception e) when (attempt < MoveRetryCount && e is IOException or UnauthorizedAccessException)
            {
                await Task.Delay(MoveRetryDelayMs, cancellationToken).ConfigureAwait(false);
            }
        }
    }

    // 直接对符号链接改名会把链接本身替换成普通文件
    private static string ResolveFinalPath(string path)
    {
        try
        {
            var info = new FileInfo(path);
            if (info.LinkTarget is null)
            {
                return path;
            }

            return info.ResolveLinkTarget(returnFinalTarget: true)?.FullName ?? path;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            _logger.Warning(e, "Failed to resolve link target of {Path}, writing to the path itself", path);
            return path;
        }
    }
}
