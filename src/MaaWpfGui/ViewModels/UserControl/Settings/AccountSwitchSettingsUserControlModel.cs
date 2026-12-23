// <copyright file="AccountSwitchSettingsUserControlModel.cs" company="MaaAssistantArknights">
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
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Helper;
using MaaWpfGui.ViewModels.UI;
using Stylet;

namespace MaaWpfGui.ViewModels.UserControl.Settings;

/// <summary>
/// 账号切换设置
/// </summary>
public class AccountSwitchSettingsUserControlModel : PropertyChangedBase
{
    static AccountSwitchSettingsUserControlModel()
    {
        Instance = new();
    }

    public static AccountSwitchSettingsUserControlModel Instance { get; }

    public bool AccountSwitchEnabled
    {
        get; set {
            if (!SetAndNotify(ref field, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.AccountSwitchSettings.AccountSwitchEnabled = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.AccountSwitchSettings.AccountSwitchEnabled;

    public string AccountName
    {
        get; set {
            value = value.Trim();
            if (value == field)
            {
                return;
            }

            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Gui.AccountSwitchSettings.AccountName = value;
        }
    } = ConfigFactory.CurrentConfig.Gui.AccountSwitchSettings.AccountName;

    // UI 绑定的方法
    [UsedImplicitly]
    public async void AccountSwitchManualRun()
    {
        await Instances.TaskQueueViewModel.LinkStartWithTasks([new StartUpTask()]);
    }
}
