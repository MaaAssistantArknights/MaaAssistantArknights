// <copyright file="UpdateCheckTimeModel.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Utilities;
using Stylet;

namespace MaaWpfGui.Models;

/// <summary>
/// 一项每日更新检查时间。未自定义时显示服务器默认时间。
/// </summary>
public sealed class UpdateCheckTimeModel : PropertyChangedBase
{
    private readonly Action<TimeOnly?> _save;
    private TimeOnly? _customTime;

    public UpdateCheckTimeModel(int number, TimeOnly defaultTime, TimeOnly? customTime, Action<TimeOnly?> save)
    {
        Number = number;
        DefaultTime = defaultTime;
        _customTime = customTime is { } time ? new TimeOnly(time.Hour, time.Minute) : null;
        _save = save;
        PropertyDependsOnUtility.InitializePropertyDependencies(this);
    }

    public int Number { get; }

    public TimeOnly DefaultTime { get; }

    public TimeOnly? CustomTime
    {
        get => _customTime;
        private set {
            if (SetAndNotify(ref _customTime, value))
            {
                _save(value);
            }
        }
    }

    [PropertyDependsOn(nameof(CustomTime))]
    public bool IsCustom
    {
        get => CustomTime.HasValue;
        set => CustomTime = value ? CustomTime ?? DefaultTime : null;
    }

    // 数字框初始化时也会回写显示值，只有勾选自定义后才接受时分变更。
    [PropertyDependsOn(nameof(CustomTime))]
    public int Hour
    {
        get => (CustomTime ?? DefaultTime).Hour;
        set {
            if (CustomTime is { } time)
            {
                CustomTime = new TimeOnly(value, time.Minute);
            }
        }
    }

    [PropertyDependsOn(nameof(CustomTime))]
    public int Minute
    {
        get => (CustomTime ?? DefaultTime).Minute;
        set {
            if (CustomTime is { } time)
            {
                CustomTime = new TimeOnly(time.Hour, value);
            }
        }
    }
}
