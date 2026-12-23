// <copyright file="BitmapImageExtensions.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Linq;
using System.Windows.Media.Imaging;
using Serilog;

namespace MaaWpfGui.Extensions;

public static class BitmapImageExtensions
{
    private static readonly ILogger _logger = Log.ForContext(typeof(BitmapImageExtensions));

    public static bool IsEqual(this BitmapImage image1, BitmapImage image2)
    {
        if (image1 == null || image2 == null)
        {
            return false;
        }

        return image1.ToBytes().SequenceEqual(image2.ToBytes());
    }

    public static byte[] ToBytes(this BitmapImage image)
    {
        byte[] data = { };
        if (image == null)
        {
            return data;
        }

        try
        {
            var encoder = new BmpBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(image));
            using MemoryStream ms = new MemoryStream();
            encoder.Save(ms);
            data = ms.ToArray();

            return data;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to encode BitmapImage to bytes");
        }

        return data;
    }
}
