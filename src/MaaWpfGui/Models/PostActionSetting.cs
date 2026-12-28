// <copyright file="PostActionSetting.cs" company="MaaAssistantArknights">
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
using System.Windows.Controls;
using System.Windows.Input;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Helper;
using MaaWpfGui.ViewModels.UserControl.Settings;
using Stylet;

namespace MaaWpfGui.Models;

public class PostActionSetting : PropertyChangedBase
{
    [Flags]
    public enum PostActions
    {
        /// <summary>
        /// 无动作
        /// </summary>
        None = 0,

        /// <summary>
        /// 退出明日方舟（仅模拟器连接时显示与执行）
        /// </summary>
        ExitArknights = 1 << 0,

        /// <summary>
        /// 返回模拟器首页
        /// </summary>
        BackToAndroidHome = 1 << 1,

        /// <summary>
        /// 退出模拟器（仅模拟器连接时显示与执行）
        /// </summary>
        ExitEmulator = 1 << 2,

        /// <summary>
        /// 退出MAA
        /// </summary>
        ExitSelf = 1 << 3,

        /// <summary>
        /// 如果没有其他MAA
        /// </summary>
        IfNoOtherMaa = 1 << 4,

        /// <summary>
        /// 休眠
        /// </summary>
        Hibernate = 1 << 5,

        /// <summary>
        /// 关机
        /// </summary>
        Shutdown = 1 << 6,

        /// <summary>
        /// 睡眠
        /// </summary>
        Sleep = 1 << 7,

        /// <summary>
        /// 任务出错时跳过所有完成后动作
        /// </summary>
        SkipOnError = 1 << 8,

        /// <summary>
        /// 锁屏
        /// </summary>
        LockScreen = 1 << 9,

        /// <summary>
        /// 退出 PC 客户端（仅 PC 端连接时显示与执行）
        /// </summary>
        ExitPCClient = 1 << 10,
    }

    private PostActions _postActions;

    private bool _once;

    public bool Once
    {
        get => _once;
        set {
            if (!SetAndNotify(ref _once, value))
            {
                return;
            }

            if (!value)
            {
                SaveActions();
            }

            ActionTitle = value ? $"{LocalizationHelper.GetString("TaskQueue.PostAction")} ({LocalizationHelper.GetString("TaskQueue.PostAction.Once")})" : LocalizationHelper.GetString("TaskQueue.PostAction");
        }
    }

    private bool _exitArknights;

    /// <summary>
    /// Gets or sets a value indicating whether 完成后退出明日方舟。仅模拟器下生效，PC 端由 ｢退出 PC 客户端｣ 代替，勾选予以保留。
    /// </summary>
    public bool ExitArknights
    {
        get => _exitArknights && !IsPCConnectConfig;
        set {
            if (!SetAndNotify(ref _exitArknights, value))
            {
                return;
            }

            if (value)
            {
                BackToAndroidHome = false;
            }

            UpdatePostAction(PostActions.ExitArknights, value);
        }
    }

    private bool _backToAndroidHome;

    /// <summary>
    /// Gets a value indicating whether AttachWindow 模式支持 Android 侧后处理动作。
    /// </summary>
    public bool AndroidControlPostActionsEnabled => !_exitEmulator && !ConnectSettingsUserControlModel.Instance.IsPCConnectConfig;

    public bool BackToAndroidHome
    {
        get => _backToAndroidHome;
        set {
            if (!SetAndNotify(ref _backToAndroidHome, value))
            {
                return;
            }

            if (value)
            {
                ExitArknights = false;
            }

            UpdatePostAction(PostActions.BackToAndroidHome, value);
        }
    }

    /// <summary>
    /// Gets a value indicating whether 当前为 PC 端（窗口绑定）连接：只显示 ｢退出 PC 客户端｣，隐藏 ｢退出明日方舟｣ 与 ｢退出模拟器｣。
    /// </summary>
    public bool IsPCConnectConfig => ConnectSettingsUserControlModel.Instance.IsPCConnectConfig;

    private bool _exitEmulator;

    /// <summary>
    /// Gets or sets a value indicating whether 完成后退出模拟器。仅模拟器下生效，PC 端下勾选予以保留，切回模拟器后恢复。
    /// </summary>
    public bool ExitEmulator
    {
        get => _exitEmulator && !IsPCConnectConfig;
        set {
            if (!SetAndNotify(ref _exitEmulator, value))
            {
                return;
            }

            NotifyOfPropertyChange(nameof(AndroidControlPostActionsEnabled));

            if (value)
            {
                ExitArknights = false;
                BackToAndroidHome = false;
            }

            UpdatePostAction(PostActions.ExitEmulator, value);
        }
    }

    private bool _exitPCClient;

    /// <summary>
    /// Gets or sets a value indicating whether 完成后退出 PC 客户端。仅 PC 端下生效，模拟器下勾选予以保留，切回 PC 端后恢复。
    /// </summary>
    public bool ExitPCClient
    {
        get => _exitPCClient && IsPCConnectConfig;
        set {
            if (!SetAndNotify(ref _exitPCClient, value))
            {
                return;
            }

            UpdatePostAction(PostActions.ExitPCClient, value);
        }
    }

    private bool _exitSelf;

    public bool ExitSelf
    {
        get => _exitSelf;
        set {
            if (!SetAndNotify(ref _exitSelf, value))
            {
                return;
            }

            if (!value)
            {
                IfNoOtherMaa = false;
            }

            UpdatePostAction(PostActions.ExitSelf, value);
        }
    }

    private bool _ifNoOtherMaa;

    public bool IfNoOtherMaa
    {
        get => _ifNoOtherMaa;
        set {
            if (!SetAndNotify(ref _ifNoOtherMaa, value))
            {
                return;
            }

            if (value)
            {
                ExitSelf = true;
            }

            UpdatePostAction(PostActions.IfNoOtherMaa, value);
        }
    }

    private bool _lockScreen;

    public bool LockScreen
    {
        get => _lockScreen;
        set {
            if (!SetAndNotify(ref _lockScreen, value))
            {
                return;
            }

            if (value)
            {
                Hibernate = false;
                Shutdown = false;
                Sleep = false;
            }
            else if (!Hibernate && !Shutdown && !Sleep)
            {
                IfNoOtherMaa = false;
            }

            UpdatePostAction(PostActions.LockScreen, value);
        }
    }

    private bool _hibernate;

    public bool Hibernate
    {
        get => _hibernate;
        set {
            if (!SetAndNotify(ref _hibernate, value))
            {
                return;
            }

            if (value)
            {
                Shutdown = false;
                Sleep = false;
                LockScreen = false;
            }
            else if (!Shutdown && !Sleep && !LockScreen)
            {
                IfNoOtherMaa = false;
            }

            UpdatePostAction(PostActions.Hibernate, value);
        }
    }

    private bool _shutdown;

    public bool Shutdown
    {
        get => _shutdown;
        set {
            if (!SetAndNotify(ref _shutdown, value))
            {
                return;
            }

            if (value)
            {
                ExitArknights = false;
                BackToAndroidHome = false;
                Hibernate = false;
                Sleep = false;
                LockScreen = false;
            }
            else if (!Hibernate && !Sleep && !LockScreen)
            {
                IfNoOtherMaa = false;
            }

            UpdatePostAction(PostActions.Shutdown, value);
        }
    }

    private bool _sleep;

    public bool Sleep
    {
        get => _sleep;
        set {
            if (!SetAndNotify(ref _sleep, value))
            {
                return;
            }

            if (value)
            {
                Hibernate = false;
                Shutdown = false;
                LockScreen = false;
            }
            else if (!Hibernate && !Shutdown && !LockScreen)
            {
                IfNoOtherMaa = false;
            }

            UpdatePostAction(PostActions.Sleep, value);
        }
    }

    private bool _skipOnError;

    /// <summary>
    /// Gets or sets a value indicating whether 任务队列中有任务出错时，跳过全部完成后动作。
    /// </summary>
    public bool SkipOnError
    {
        get => _skipOnError;
        set {
            if (!SetAndNotify(ref _skipOnError, value))
            {
                return;
            }

            UpdatePostAction(PostActions.SkipOnError, value);
        }
    }

    public static PostActionSetting Instance { get; } = new();

    /// <summary>
    /// 任务设置面板当前是否显示高级设置区，转发全局 TaskSettingVisibilityInfo 的同名开关。
    /// </summary>
    public bool EnableAdvancedSettings => TaskSettingVisibilityInfo.Instance.EnableAdvancedSettings;

    private string _actionTitle = LocalizationHelper.GetString("TaskQueue.PostAction");

    public string ActionTitle
    {
        get => _actionTitle;
        private set => SetAndNotify(ref _actionTitle, value);
    }

    private string _actionDescription = string.Empty;

    public string ActionDescription
    {
        get => _actionDescription;
        private set => SetAndNotify(ref _actionDescription, value);
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public void PostActionsAndOnce(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton != MouseButton.Right)
        {
            return;
        }

        CheckBox checkBox = (CheckBox)sender;
        Once = !checkBox.IsChecked ?? false;
        checkBox.IsChecked = !checkBox.IsChecked;
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public void PostActionsClear()
    {
        Once = false;
        _postActions = PostActions.None;
        SaveActions();
        LoadPostActions();
    }

    // UI 绑定的方法
    [UsedImplicitly]
    public void PostActionsClearOnce()
    {
        Once = true;
        ExitArknights = false;
        BackToAndroidHome = false;
        ExitEmulator = false;
        ExitPCClient = false;
        ExitSelf = false;
        IfNoOtherMaa = false;
        LockScreen = false;
        Hibernate = false;
        Shutdown = false;
        Sleep = false;
        SkipOnError = false;
        RefreshDescription();
    }

    private void RefreshDescription()
    {
        List<string> actions = [];

        if (BackToAndroidHome)
        {
            actions.Add(LocalizationHelper.GetString("TaskQueue.PostAction.BackToAndroidHome"));
        }

        if (ExitArknights)
        {
            actions.Add(LocalizationHelper.GetString("TaskQueue.PostAction.ExitArknights"));
        }

        if (ExitEmulator)
        {
            actions.Add(LocalizationHelper.GetString("TaskQueue.PostAction.ExitEmulator"));
        }

        if (ExitPCClient)
        {
            actions.Add(LocalizationHelper.GetString("TaskQueue.PostAction.ExitPCClient"));
        }

        if (ExitSelf)
        {
            actions.Add(LocalizationHelper.GetString("TaskQueue.PostAction.ExitSelf"));
        }

        var prefix = IfNoOtherMaa ? LocalizationHelper.GetString("TaskQueue.PostAction.IfNoOtherMaa") : string.Empty;
        if (LockScreen)
        {
            actions.Add(prefix + LocalizationHelper.GetString("TaskQueue.PostAction.LockScreen"));
        }

        if (Hibernate)
        {
            actions.Add(prefix + LocalizationHelper.GetString("TaskQueue.PostAction.Hibernate"));
        }

        if (Shutdown)
        {
            actions.Add(prefix + LocalizationHelper.GetString("TaskQueue.PostAction.Shutdown"));
        }

        if (Sleep)
        {
            actions.Add(prefix + LocalizationHelper.GetString("TaskQueue.PostAction.Sleep"));
        }

        ActionDescription = actions.Count == 0 ? LocalizationHelper.GetString("TaskQueue.PostAction.DoNothing") : string.Join(" -> ", actions);

        if (SkipOnError && actions.Count != 0)
        {
            ActionDescription += Environment.NewLine + LocalizationHelper.GetString("TaskQueue.PostAction.SkipOnError");
        }
    }

    private void UpdatePostAction(PostActions postActions, bool value)
    {
        if (value)
        {
            _postActions |= postActions;
        }
        else
        {
            _postActions &= ~postActions;
        }

        RefreshDescription();
        SaveActions();
    }

    private void SaveActions()
    {
        if (!_once)
        {
            ConfigFactory.CurrentConfig.Gui.PostActions = _postActions;
        }
    }

    public void LoadPostActions()
    {
        var savedActions = ConfigFactory.CurrentConfig.Gui.PostActions;
        _postActions = savedActions;
        ExitArknights = savedActions.HasFlag(PostActions.ExitArknights);
        BackToAndroidHome = savedActions.HasFlag(PostActions.BackToAndroidHome);
        ExitEmulator = savedActions.HasFlag(PostActions.ExitEmulator);
        ExitPCClient = savedActions.HasFlag(PostActions.ExitPCClient);
        ExitSelf = savedActions.HasFlag(PostActions.ExitSelf);
        LockScreen = savedActions.HasFlag(PostActions.LockScreen);
        Hibernate = savedActions.HasFlag(PostActions.Hibernate);
        Shutdown = savedActions.HasFlag(PostActions.Shutdown);
        Sleep = savedActions.HasFlag(PostActions.Sleep);

        // 互斥选项切换可能清除条件标志，最后从配置快照恢复。
        IfNoOtherMaa = savedActions.HasFlag(PostActions.IfNoOtherMaa);
        SkipOnError = savedActions.HasFlag(PostActions.SkipOnError);
        Once = false;
        ClearUnsupportedPostActionsForAttachWindow();
    }

    /// <summary>
    /// PC 端（窗口绑定）不支持 ADB 侧后处理动作：移除已保存的相关标志，且不触发额外联动。
    /// ｢退出明日方舟｣ ｢退出模拟器｣ 在 PC 端由 getter 过滤为不生效，勾选予以保留，切回模拟器后恢复。
    /// </summary>
    private void ClearUnsupportedPostActionsForAttachWindow()
    {
        if (!ConnectSettingsUserControlModel.Instance.IsPCConnectConfig)
        {
            return;
        }

        var changed = false;

        if (_backToAndroidHome)
        {
            _backToAndroidHome = false;
            _postActions &= ~PostActions.BackToAndroidHome;
            NotifyOfPropertyChange(nameof(BackToAndroidHome));
            changed = true;
        }

        /*
        if (_exitArknights)
        {
            _exitArknights = false;
            _postActions &= ~PostActions.ExitArknights;
            NotifyOfPropertyChange(nameof(ExitArknights));
            changed = true;
        }
        */

        if (!changed)
        {
            return;
        }

        NotifyOfPropertyChange(nameof(AndroidControlPostActionsEnabled));
        RefreshDescription();
        SaveActions();
    }

    private PostActionSetting()
    {
        // 本类型为 Instance 单例，构造仅执行一次，转发订阅后无需取消订阅
        TaskSettingVisibilityInfo.Instance.PropertyChanged += (_, e) => {
            if (e.PropertyName == nameof(TaskSettingVisibilityInfo.EnableAdvancedSettings))
            {
                NotifyOfPropertyChange(nameof(EnableAdvancedSettings));
            }
        };

        ConnectSettingsUserControlModel.Instance.PropertyChanged += (_, e) => {
            if (e.PropertyName is nameof(ConnectSettingsUserControlModel.ConnectConfig) or nameof(ConnectSettingsUserControlModel.IsPCConnectConfig))
            {
                NotifyOfPropertyChange(nameof(AndroidControlPostActionsEnabled));
                NotifyOfPropertyChange(nameof(IsPCConnectConfig));
                NotifyOfPropertyChange(nameof(ExitArknights));
                NotifyOfPropertyChange(nameof(ExitEmulator));
                NotifyOfPropertyChange(nameof(ExitPCClient));
                RefreshDescription();
                ClearUnsupportedPostActionsForAttachWindow();
            }
        };

        LoadPostActions();
        RefreshDescription();

        LocalizationHelper.LanguageChanged += () => {
            ActionTitle = _once
                ? $"{LocalizationHelper.GetString("TaskQueue.PostAction")} ({LocalizationHelper.GetString("TaskQueue.PostAction.Once")})"
                : LocalizationHelper.GetString("TaskQueue.PostAction");
            RefreshDescription();
        };
    }
}
