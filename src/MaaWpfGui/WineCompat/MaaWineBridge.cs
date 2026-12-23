// <copyright file="MaaWineBridge.cs" company="MaaAssistantArknights">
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

#pragma warning disable SA1300 // P/Invoke 函数名镜像导出的 C 符号

using System;
using System.Runtime.InteropServices;
using Serilog;

namespace MaaWpfGui.WineCompat;

internal static class MaaWineBridge
{
    private static readonly ILogger _logger = Log.ForContext(typeof(MaaWineBridge));

    // MaaWineBridge
    [DllImport("MaaCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern int dl_has_maacore();

    public static WineBridgeAvailability Availability { get; }

    static MaaWineBridge()
    {
        if (!WineRuntimeInformation.IsRunningUnderWine)
        {
            Availability = WineBridgeAvailability.NotAvailable;
            return;
        }

        try
        {
            if (dl_has_maacore() != 0)
            {
                Availability = WineBridgeAvailability.Operational;
            }
            else
            {
                Availability = WineBridgeAvailability.Faulted;
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to probe MaaWineBridge under Wine");
            Availability = WineBridgeAvailability.NotAvailable;
        }
    }
}
