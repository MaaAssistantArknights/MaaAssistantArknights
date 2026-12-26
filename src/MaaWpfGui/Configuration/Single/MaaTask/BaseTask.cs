// <copyright file="BaseTask.cs" company="MaaAssistantArknights">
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
using System.Text.Json.Serialization;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Models;
using static MaaWpfGui.Main.AsstProxy;

namespace MaaWpfGui.Configuration.Single.MaaTask;

[JsonDerivedType(typeof(StartUpTask), typeDiscriminator: nameof(StartUpTask))]
[JsonDerivedType(typeof(CloseDownTask), typeDiscriminator: nameof(CloseDownTask))]
[JsonDerivedType(typeof(FightTask), typeDiscriminator: nameof(FightTask))]
[JsonDerivedType(typeof(OperProgressTask), typeDiscriminator: nameof(OperProgressTask))]
[JsonDerivedType(typeof(AwardTask), typeDiscriminator: nameof(AwardTask))]
[JsonDerivedType(typeof(MallTask), typeDiscriminator: nameof(MallTask))]
[JsonDerivedType(typeof(InfrastTask), typeDiscriminator: nameof(InfrastTask))]
[JsonDerivedType(typeof(RecruitTask), typeDiscriminator: nameof(RecruitTask))]
[JsonDerivedType(typeof(RoguelikeTask), typeDiscriminator: nameof(RoguelikeTask))]
[JsonDerivedType(typeof(CopilotTask), typeDiscriminator: nameof(CopilotTask))]
[JsonDerivedType(typeof(SSSCopilotTask), typeDiscriminator: nameof(SSSCopilotTask))]
[JsonDerivedType(typeof(SingleStepTask), typeDiscriminator: nameof(SingleStepTask))]
[JsonDerivedType(typeof(DepotTask), typeDiscriminator: nameof(DepotTask))]
[JsonDerivedType(typeof(OperBoxTask), typeDiscriminator: nameof(OperBoxTask))]
[JsonDerivedType(typeof(UserDataUpdateTask), typeDiscriminator: nameof(UserDataUpdateTask))]
[JsonDerivedType(typeof(DepotMaintainTask), typeDiscriminator: nameof(DepotMaintainTask))]
[JsonDerivedType(typeof(WorkshopMaintainTask), typeDiscriminator: nameof(WorkshopMaintainTask))]
[JsonDerivedType(typeof(SwitchThemeTask), typeDiscriminator: nameof(SwitchThemeTask))]
[JsonDerivedType(typeof(CustomTask), typeDiscriminator: nameof(CustomTask))]
public class BaseTask : NotifyPropertyChangedWithValue
{
    public string Name { get; set; } = string.Empty;

    [JsonIgnore]
    public string NameOrTaskType => string.IsNullOrEmpty(Name) ? LocalizationHelper.GetString(TaskType.LocalizationKey()) : Name;

    public bool? IsEnable { get; set; } = true;

    /// <summary>
    /// Gets 任务类型，用于添加任务时使用
    /// </summary>
    public TaskType TaskType { get; init; }

    /// <summary>
    /// 清除只属于本任务实例的执行记录，复制出的新任务从空记录开始
    /// </summary>
    public virtual void ClearInstanceRecords()
    {
    }
}

#pragma warning disable SA1402 // 同族任务小类集中放本文件
public class CloseDownTask : BaseTask
{
}

public class CopilotTask : BaseTask
{
}

public class SSSCopilotTask : BaseTask
{
}

public class SingleStepTask : BaseTask
{
}

public class DepotTask : BaseTask
{
}

public class OperBoxTask : BaseTask
{
}

#pragma warning restore SA1402 // 同族任务小类集中放本文件
