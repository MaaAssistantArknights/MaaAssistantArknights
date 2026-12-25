// <copyright file="ItemListHelper.cs" company="MaaAssistantArknights">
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
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Models;
using Serilog;

namespace MaaWpfGui.Helper;

public static class ItemListHelper
{
    public static Dictionary<string, ArkItem> ArkItems { get; private set; }

    private static readonly ILogger _logger = Log.ForContext(typeof(ItemListHelper));

    static ItemListHelper()
    {
        ArkItems = LoadItems();
    }

    /// <summary>
    /// 重新加载物品列表（语言切换时调用）。
    /// </summary>
    public static void Reload()
    {
        ArkItems = LoadItems();
    }

    private static Dictionary<string, ArkItem> LoadItems()
    {
        var language = ConfigFactory.Root.Gui.Localization;
        string filename = language switch {
            "zh-cn" or "pallas" => Path.Combine(PathsHelper.ResourceDir, "item_index.json"),
            _ => DataHelper.ClientDirectoryMapper.TryGetValue(language, out var clientType)
                ? Path.Combine(PathsHelper.ResourceDir, "global", clientType.ToCustomString(), "resource", "item_index.json")
                : string.Empty,
        };

        var tempItems = new Dictionary<string, ArkItem>();

        if (File.Exists(filename) is false)
        {
            _logger.Warning("Item list file not found: {Filename}", filename);
            return tempItems;
        }

        try
        {
            _logger.Information("Loading item list from {filename}", filename);
            var jsonStr = File.ReadAllText(filename);
            tempItems = JsonSerializer.Deserialize<Dictionary<string, ArkItem>>(jsonStr);
            if (language == "pallas" && tempItems is not null)
            {
                // 掉落下拉关闭时按显示名反查材料 ID，去重生成避免帕拉斯随机名碰撞导致误选同名材料
                HashSet<string> usedNames = new(tempItems.Count);
                foreach (var (id, item) in tempItems)
                {
                    string? uniqueName = null;
                    for (int attempt = 0; attempt < 32; attempt++)
                    {
                        var candidate = LocalizationHelper.GetPallasString();
                        if (usedNames.Add(candidate))
                        {
                            uniqueName = candidate;
                            break;
                        }
                    }

                    if (uniqueName is null)
                    {
                        uniqueName = $"{LocalizationHelper.GetPallasString()} ({id})";
                        usedNames.Add(uniqueName);
                    }

                    item.Name = uniqueName;
                }
            }
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to load item list from {filename}", filename);
        }

        return tempItems ?? [];
    }

    /// <summary>
    /// 获取当前语言下的物品名称 / Get the name of the item in the current language
    /// </summary>
    /// <param name="itemId">物品 id / Item id</param>
    /// <returns>物品名称</returns>
    public static string? GetItemName(string itemId)
    {
        return ArkItems.TryGetValue(itemId, out var item)
            ? item.Name
            : itemId;
    }

    /// <summary>
    /// 反查将指定物品作为合成材料的产物及其配方消耗数，如芯片组 → 对应职业双芯片（每个消耗 2 个芯片组）。
    /// </summary>
    /// <param name="materialId">材料物品 id。</param>
    /// <returns>产物 id 与配方中消耗该材料数量的列表，无合成产物时为空。</returns>
    public static List<KeyValuePair<string, int>> GetFormulaProducts(string materialId)
    {
        List<KeyValuePair<string, int>> products = [];
        foreach (var (itemId, item) in ArkItems)
        {
            if (item.Formula is { } formula && formula.TryGetValue(materialId, out var count) && count > 0)
            {
                products.Add(new(itemId, count));
            }
        }

        return products;
    }

    private static readonly ConcurrentDictionary<string, BitmapSource?> _imageCache = new();

    /// <summary>
    /// 获取对应物品的图标 / Get the icon of the corresponding item
    /// </summary>
    /// <param name="itemId">物品 id / Item id</param>
    /// <returns>物品图片</returns>
    public static BitmapSource? GetItemImage(string itemId)
    {
        if (_imageCache.TryGetValue(itemId, out var cachedImage))
        {
            return cachedImage;
        }

        var imagePath = Path.Combine(PathsHelper.ResourceDir, $"template/items/{itemId}.png");
        if (!File.Exists(imagePath))
        {
            _imageCache.TryAdd(itemId, null);
            return null;
        }

        try
        {
            var processedImage = ProcessBlackToTransparent(imagePath);
            _imageCache.TryAdd(itemId, processedImage);
            return processedImage;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to load item image for {ItemId} from {ImagePath}", itemId, imagePath);
            _imageCache.TryAdd(itemId, null);
            return null;
        }
    }

    private static BitmapSource ProcessBlackToTransparent(string imagePath)
    {
        var original = new BitmapImage();
        original.BeginInit();
        original.CacheOption = BitmapCacheOption.OnLoad;
        original.UriSource = new(imagePath, UriKind.RelativeOrAbsolute);
        original.EndInit();

        var convertedBitmap = new FormatConvertedBitmap(original, PixelFormats.Bgra32, null, 0);
        var writeable = new WriteableBitmap(convertedBitmap);

        writeable.Lock();
        try
        {
            unsafe
            {
                var pixels = (uint*)writeable.BackBuffer;
                int pixelCount = writeable.PixelWidth * writeable.PixelHeight;

                for (int i = 0; i < pixelCount; i++)
                {
                    uint pixel = pixels[i];
                    uint bgr = pixel & 0x00FFFFFF;

                    if (bgr == 0)
                    {
                        pixels[i] = 0x00000000;
                    }
                }
            }

            writeable.AddDirtyRect(new(0, 0, writeable.PixelWidth, writeable.PixelHeight));
        }
        finally
        {
            writeable.Unlock();
        }

        writeable.Freeze();
        return writeable;
    }
}
