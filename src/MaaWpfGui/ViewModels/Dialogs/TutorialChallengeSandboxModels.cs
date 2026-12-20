// <copyright file="TutorialChallengeSandboxModels.cs" company="MaaAssistantArknights">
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
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Linq;
using MaaWpfGui.Configuration.Global;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Helper;
using MaaWpfGui.Utilities;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.UI;
using MaaWpfGui.ViewModels.UserControl.Settings;
using MaaWpfGui.ViewModels.UserControl.TaskQueue;
using ObservableCollections;

#pragma warning disable SA1402, SA1649 // 关卡沙盒 Model 小类集中放本文件
namespace MaaWpfGui.ViewModels.Dialogs;

/// <summary>
/// 理智作战任务的沙盒 Model：复用真实任务控件的全部行为，任务读写数据源指向关卡 VM 的沙盒任务集合，
/// core 下发被拦截（沙盒不产生真实 core 任务），高级设置开关转发关卡 VM。
/// </summary>
public sealed class SandboxFightTaskModel : FightTaskUserControlModel
{
    private readonly TutorialChallengeLevelViewModel _owner;

    /// <summary>
    /// Initializes a new instance of the <see cref="SandboxFightTaskModel"/> class.
    /// 构造时即填充活动信息行；沙盒不走会占用任务序列化锁的 UpdateStageList 链路，直接调用只读活动表刷新。
    /// </summary>
    /// <param name="owner">所属关卡 VM。</param>
    public SandboxFightTaskModel(TutorialChallengeLevelViewModel owner)
        : base(attachGlobalEvents: false)
    {
        _owner = owner;
        RefreshActivityInfo();
    }

    /// <inheritdoc/>
    protected override IList<BaseTask> TaskConfigQueue => _owner.SandboxTasks;

    /// <inheritdoc/>
    protected override int TaskConfigIndex => _owner.SelectedItem is { } item ? _owner.SandboxItems.IndexOf(item) : -1;

    /// <inheritdoc/> 弹窗自有开关，不联动主窗口
    public override bool EnableAdvancedSettings => _owner.EnableAdvancedSettings;

    /// <inheritdoc/> 沙盒任务永不运行
    public override bool IsCurrentTaskRunning => false;

    /// <inheritdoc/> 沙盒队列恒空闲，不受真实队列运行态联动
    public override bool IsQueueIdle => true;

    internal void OnStageDataChanged()
    {
        RefreshActivityInfo();
    }

    internal void OnLanguageChanged()
    {
        RefreshLocalization();
        RefreshActivityInfo();
        if (GetCurrentTaskConfigOrNull<FightTask>() is { } fight)
        {
            RefreshUI(fight);
        }
    }

    /// <inheritdoc/> 沙盒任务不序列化下发 core
    protected override bool? SetFightParams() => null;

    /// <inheritdoc/> 库存显示不读真实仓库识别缓存，指向与库存保持沙盒面板共享的关卡 VM 伪造库存
    protected override Dictionary<string, int>? GetDepotSnapshot() => _owner.GetFakeDepotSnapshot();

    /// <inheritdoc/> 沙盒无真实 core 任务，不命中任何任务的运行时库存缓存，库存显示恒走伪造库存快照
    protected override int? GetCurrentFightTaskId() => null;

    /// <summary>
    /// 关卡 VM 侧状态变化时转发为本 Model 的绑定通知。
    /// </summary>
    /// <param name="sender">事件发送者。</param>
    /// <param name="e">属性变更参数。</param>
    public void OnOwnerPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(TutorialChallengeLevelViewModel.EnableAdvancedSettings))
        {
            NotifyOfPropertyChange(nameof(EnableAdvancedSettings));
        }
    }

    /// <summary>
    /// 关卡关闭时清理跨实例属性依赖注册，避免被静态依赖表持有。
    /// </summary>
    public void Detach()
    {
        PropertyDependsOnUtility.UnInitializePropertyDependencies(this);
    }
}

/// <summary>
/// 公招任务的沙盒 Model：复用真实任务控件，任务读写数据源指向关卡 VM 的沙盒任务集合。
/// </summary>
/// <param name="owner">所属关卡 VM。</param>
public sealed class SandboxRecruitTaskModel(TutorialChallengeLevelViewModel owner) : RecruitTaskUserControlModel(attachGlobalEvents: false)
{
    /// <inheritdoc/>
    protected override IList<BaseTask> TaskConfigQueue => owner.SandboxTasks;

    /// <inheritdoc/>
    protected override int TaskConfigIndex => owner.SelectedItem is { } item ? owner.SandboxItems.IndexOf(item) : -1;

    /// <inheritdoc/> 弹窗自有开关，不联动主窗口
    public override bool EnableAdvancedSettings => owner.EnableAdvancedSettings;

    /// <inheritdoc/> 沙盒任务永不运行
    public override bool IsCurrentTaskRunning => false;

    /// <inheritdoc/> 沙盒队列恒空闲，不受真实队列运行态联动
    public override bool IsQueueIdle => true;

    /// <summary>
    /// 关卡 VM 侧状态变化时转发为本 Model 的绑定通知。
    /// </summary>
    /// <param name="sender">事件发送者。</param>
    /// <param name="e">属性变更参数。</param>
    public void OnOwnerPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(TutorialChallengeLevelViewModel.EnableAdvancedSettings))
        {
            NotifyOfPropertyChange(nameof(EnableAdvancedSettings));
        }
    }

    /// <summary>
    /// 关卡关闭时清理跨实例属性依赖注册，避免被静态依赖表持有。
    /// </summary>
    public void Detach()
    {
        PropertyDependsOnUtility.UnInitializePropertyDependencies(this);
    }
}

/// <summary>
/// 库存保持任务的沙盒 Model：复用真实任务控件，任务读写数据源指向关卡 VM 的沙盒任务集合，
/// 库存显示读关卡 VM 的共享伪造库存（与 Fight 沙盒面板同源），不暴露真实账号仓库识别数据。
/// </summary>
public sealed class SandboxDepotMaintainTaskModel : DepotMaintainTaskUserControlModel
{
    private readonly TutorialChallengeLevelViewModel _owner;

    /// <summary>
    /// Initializes a new instance of the <see cref="SandboxDepotMaintainTaskModel"/> class.
    /// </summary>
    /// <param name="owner">所属关卡 VM。</param>
    public SandboxDepotMaintainTaskModel(TutorialChallengeLevelViewModel owner)
        : base(attachGlobalEvents: false, growlTarget: owner.GrowlTarget)
    {
        _owner = owner;
        _owner.SandboxFightTaskModel.PropertyChanged += OnFightModelPropertyChanged;
    }

    /// <inheritdoc/>
    public override ObservableCollection<CombinedData> DropsList => _owner.SandboxFightTaskModel.DropsList;

    /// <inheritdoc/>
    public override bool ActivityExpireIn2Days => _owner.SandboxFightTaskModel.ActivityExpireIn2Days;

    /// <inheritdoc/>
    public override string ActivityInfo => _owner.SandboxFightTaskModel.ActivityInfo;

    /// <inheritdoc/> 库存显示不读真实仓库识别缓存，指向关卡 VM 的共享伪造库存
    protected override ObservableList<ToolboxViewModel.DepotResultDate>? DepotResultSource => _owner.FakeDepotResult;

    /// <inheritdoc/>
    protected override IList<BaseTask> TaskConfigQueue => _owner.SandboxTasks;

    /// <inheritdoc/>
    protected override int TaskConfigIndex => _owner.SelectedItem is { } item ? _owner.SandboxItems.IndexOf(item) : -1;

    /// <inheritdoc/> 弹窗自有开关，不联动主窗口
    public override bool EnableAdvancedSettings => _owner.EnableAdvancedSettings;

    /// <inheritdoc/> 沙盒任务永不运行
    public override bool IsCurrentTaskRunning => false;

    /// <inheritdoc/> 沙盒队列恒空闲，不受真实队列运行态联动
    public override bool IsQueueIdle => true;

    /// <summary>
    /// 关卡 VM 侧状态变化时转发为本 Model 的绑定通知。
    /// </summary>
    /// <param name="sender">事件发送者。</param>
    /// <param name="e">属性变更参数。</param>
    public void OnOwnerPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(TutorialChallengeLevelViewModel.EnableAdvancedSettings))
        {
            NotifyOfPropertyChange(nameof(EnableAdvancedSettings));
        }
    }

    /// <summary>
    /// 关卡关闭时释放事件订阅并清理跨实例属性依赖注册，避免被静态依赖表持有。
    /// </summary>
    public void Detach()
    {
        _owner.SandboxFightTaskModel.PropertyChanged -= OnFightModelPropertyChanged;
        PropertyDependsOnUtility.UnInitializePropertyDependencies(this);
    }

    /// <summary>
    /// 重新生成关卡 VM 的共享伪造库存（关卡重置时调用，Fight 沙盒面板的目标库存显示同源随之变化），并刷新计划摘要的库存显示。
    /// </summary>
    public void RegenerateFakeDepot()
    {
        _owner.FakeDepotResult.Clear();
        _owner.FakeDepotResult.AddRange(GenerateFakeDepot());
        NotifyOfPropertyChange(nameof(PlanInfo));
    }

    private void OnFightModelPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        switch (e.PropertyName)
        {
            case nameof(FightTaskUserControlModel.ActivityExpireIn2Days):
                NotifyOfPropertyChange(nameof(ActivityExpireIn2Days));
                break;
            case nameof(FightTaskUserControlModel.ActivityInfo):
                NotifyOfPropertyChange(nameof(ActivityInfo));
                break;
        }
    }

    /// <summary>
    /// 按库存保持静态预设的物品范围生成一组伪造库存，数量随机 0–29 且低于该物品的预设目标；
    /// 判定要求每种物品都有补库存计划，进关即达标的物品会让 ｢补到目标｣ 的文案与判定冲突。
    /// </summary>
    /// <returns>伪造库存条目集合。</returns>
    internal static ObservableList<ToolboxViewModel.DepotResultDate> GenerateFakeDepot() => [.. PresetData.Values
        .SelectMany(stages => stages.SelectMany(stage => stage.Drops.Select(id => (Id: id, Target: stage.DefaultCount))))
        .DistinctBy(item => item.Id)
        .Select(item => new ToolboxViewModel.DepotResultDate {
            Id = item.Id,
            Name = ItemListHelper.GetItemName(item.Id),
            Count = Random.Shared.Next(0, Math.Min(30, item.Target)),
        })];
}

/// <summary>
/// 定时设置的沙盒 Model：复用真实定时设置控件，读写数据源指向关卡 VM 的 <see cref="TutorialChallengeSandboxSchedule"/>
/// 持有的同一内存配置实例（判定谓词读同一对象），计划任务注册联动被拦截（沙盒不碰真实计划任务）。
/// </summary>
/// <param name="schedule">所属关卡的定时设置沙盒状态。</param>
public sealed class SandboxTimerSettingsModel(TutorialChallengeSandboxSchedule schedule) : TimerSettingsUserControlModel(attachGlobalEvents: false)
{
    /// <inheritdoc/>
    protected override TimerSettings TimerSettingsSource => schedule.Settings;

    /// <inheritdoc/> 沙盒队列恒空闲，定时配置项不受真实队列运行态禁用
    public override bool IsQueueIdle => true;

    /// <inheritdoc/> 沙盒不注册真实计划任务
    protected override void SyncScheduledWakeUpRegistrations()
    {
    }

    /// <summary>
    /// 关卡关闭时的清理挂钩。定时设置 Model 未订阅全局事件或跨实例属性依赖，当前无待清理项。
    /// </summary>
    public void Detach()
    {
    }
}
