// <copyright file="DateTimeExtension.cs" company="MaaAssistantArknights">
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
using System.Globalization;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;

namespace MaaWpfGui.Extensions;

public static class DateTimeExtension
{
    private const int YjDayStartHour = 4;

    private static ClientType ClientType => ConfigFactory.CurrentConfig.Gui.RuntimeSettings.ClientType;

    private static readonly Dictionary<ClientType, int> _clientTypeTimezone = new()
    {
        { ClientType.Official, 8 },
        { ClientType.Bilibili, 8 },
        { ClientType.Txwy, 8 },
        { ClientType.EN, -7 },
        { ClientType.JP, 9 },
        { ClientType.KR, 9 },
    };

    public static DateTime ToYjDateTime(this DateTime dt)
    {
        return dt.AddHours(_clientTypeTimezone[ClientType] - YjDayStartHour);
    }

    public static DateTime ToYjDate(this DateTime dt)
    {
        return dt.ToYjDateTime().Date;
    }

    public static DateTimeOffset ToServerDateTime(this DateTimeOffset dt)
    {
        return dt.ToOffset(TimeSpan.FromHours(_clientTypeTimezone[ClientType]));
    }

    public static DateTimeOffset ToYjDateTime(this DateTimeOffset dt)
    {
        return dt.ToServerDateTime().AddHours(-YjDayStartHour);
    }

    public static string ToFormattedString(this DateTimeOffset dt)
    {
        return dt.ToString("yyyy/MM/dd HH:mm:ss zzz", DateTimeFormatInfo.InvariantInfo);
    }

    public static string ToFormattedString(this DateTime dt)
    {
        return dt.ToString("yyyy/MM/dd HH:mm:ss", DateTimeFormatInfo.InvariantInfo);
    }

    public static bool IsAprilFoolsDay(this DateTimeOffset dt)
    {
        // return true;
        return dt is { Month: 4, Day: 1 };
    }

    public static bool IsAprilFoolsDay(this DateTime dt)
    {
        // return true;
        return dt is { Month: 4, Day: 1 };
    }

    public static CultureInfo CustomCultureInfo => LocalizationHelper.CustomCultureInfo;

    public static string ToLocalTimeString(this DateTimeOffset dt, string? format = null)
    {
        var localTime = dt.ToLocalTime();
        if (!string.IsNullOrEmpty(format))
        {
            return localTime.ToString(format, CustomCultureInfo);
        }

        var dateTimeFormat = LocalizationHelper.FormatDateTime(localTime);
        return localTime.ToString($"{dateTimeFormat} HH:mm:ss", CustomCultureInfo);
    }

    public static string ToLocalTimeString(this DateTime dt, string? format = null)
    {
        var localTime = dt.Kind switch {
            DateTimeKind.Utc => dt.ToLocalTime(),
            DateTimeKind.Local => dt,
            _ => DateTime.SpecifyKind(dt, DateTimeKind.Utc).ToLocalTime(),
        };

        if (!string.IsNullOrEmpty(format))
        {
            return localTime.ToString(format, CustomCultureInfo);
        }

        var dateTimeFormat = LocalizationHelper.FormatDateTime(localTime);
        return localTime.ToString($"{dateTimeFormat} HH:mm:ss", CustomCultureInfo);
    }

    public static DateTime ToDateTime(this System.Runtime.InteropServices.ComTypes.FILETIME filetime)
    {
        return DateTime.FromFileTime(((long)filetime.dwHighDateTime << 32) | (uint)filetime.dwLowDateTime);
    }
}
