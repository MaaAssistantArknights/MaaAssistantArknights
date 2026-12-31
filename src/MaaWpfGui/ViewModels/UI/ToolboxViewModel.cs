// <copyright file="ToolboxViewModel.cs" company="MaaAssistantArknights">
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
using System.Buffers;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using HandyControl.Controls;
using JetBrains.Annotations;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using MaaWpfGui.Models;
using MaaWpfGui.Models.AsstTasks;
using MaaWpfGui.Services.Web;
using MaaWpfGui.States;
using MaaWpfGui.Utilities;
using MaaWpfGui.Utilities.ValueType;
using MaaWpfGui.ViewModels.UserControl.Toolbox;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using ObservableCollections;
using Serilog;
using Stylet;
using Season = MaaWpfGui.Configuration.Single.Settings.StrongholdProtocolSeason;
using Timer = System.Timers.Timer;

namespace MaaWpfGui.ViewModels.UI;

/// <summary>
/// The view model of recruit.
/// </summary>
public class ToolboxViewModel : Screen
{
    private const string DataSupplementInstrumentItemId = "mod_update_token_2";
    private const string DataSupplementStickItemId = "mod_update_token_1";
    private const string LmdItemId = "4001";
    private const string FurniturePartItemId = "3401";

    private readonly RunningState _runningState;
    private static readonly ILogger _logger = Log.ForContext<ToolboxViewModel>();

    /// <summary>
    /// Initializes a new instance of the <see cref="ToolboxViewModel"/> class.
    /// </summary>
    public ToolboxViewModel()
    {
        PropertyDependsOnUtility.InitializePropertyDependencies(this);
        DisplayName = LocalizationHelper.GetString("Toolbox.Title");
        _runningState = RunningState.Instance;
        _runningState.StateChanged += (__, e) => {
            if (e.NewState.Stopping && Peeping && !IsPeepTransitioning)
            {
                _ = Peep();
            }
        };
        _peepImageTimer.Elapsed += PeepImageTimerElapsed;

        // 本类型由 Stylet IoC 容器管理，全应用生命周期唯一实例，订阅后无需取消订阅
        LocalizationHelper.LanguageChanged += () => {
            DisplayName = LocalizationHelper.GetString("Toolbox.Title");
            RecruitInfo = LocalizationHelper.GetString("Recruit.Recognition.Tip");
            PixelPaintFitModeList.RefreshLocalization();
            PixelPaintDitherModeList.RefreshLocalization();
            SecretFrontEventList.RefreshLocalization();
            EventShopBlackListItems.RefreshLocalization();
            StrongholdProtocolSeasonList.RefreshLocalization();
            StrongholdProtocolModeList.RefreshLocalization();
            StrongholdProtocolTargetList.RefreshLocalization();
            if ((SelectedMiniGameItem?.IsStrongholdProtocol == true && IsStrongholdProtocolParamsVisible)
                || SelectedMiniGameItem?.IsYellowTicketStore == true)
            {
                MiniGameTip = GetMiniGameTip(MiniGameTaskName);
            }

            // CheckComboBox 未设 DisplayMemberPath（WPF 禁止与 ItemTemplate 并存），选中 tag 显示的是
            // ToString 快照；重赋选中数组触发 tag 重建，使 tag 文字跟随切换后的语言
            RebuildEventShopBlackListSelectedItems();
            ExportOptionList.RefreshLocalization();
            OperBoxExportOptionList.RefreshLocalization();
            Application.Current.Dispatcher.InvokeAsync(
                () => {
                    RefreshDepotLocalization();
                    RefreshOperBoxLocalization(refreshStatusText: true);
                },
                DispatcherPriority.Loaded);
        };

        // 卫戍协议提示含仅 PC 连接显示的设置要求，切换连接方式后重新生成
        SettingsViewModel.ConnectSettings.PropertyChanged += (_, e) => {
            if (e.PropertyName == nameof(SettingsViewModel.ConnectSettings.IsPCConnectConfig))
            {
                MiniGameTip = GetMiniGameTip(MiniGameTaskName);
            }
        };
        SettingsViewModel.GuiSettings.OperNameLanguageChanged += () => {
            Application.Current.Dispatcher.InvokeAsync(
                () => RefreshOperBoxLocalization(refreshStatusText: false),
                DispatcherPriority.Loaded);
        };
        _peepImageTimer.Interval = 1000d / PeepTargetFps;
        _gachaTimer.Tick += RefreshGachaTip;
        LoadDepotDetails();
        LoadOperBoxDetails();
        InitializeDepotRowPresentation();
        InitializeOperBoxRowPresentation();
        OperBoxSelectedIndex = OperBoxNotHaveList.Count > 0 ? 0 : 1;

        UpdateMiniGameTaskList();
        RebuildEventShopBlackListSelectedItems();
    }

    /// <summary>
    /// 按各黑名单勾选状态重建活动商店黑名单的选中数组；语言切换时也调用，以触发 CheckComboBox 重建选中 tag。
    /// </summary>
    private void RebuildEventShopBlackListSelectedItems()
    {
        EventShopBlackListSelectedItems = [.. EventShopBlackListItems.Where(item => item.Value switch
        {
            DataSupplementInstrumentItemId => EventShopBlackListDataSupplementInstrument,
            DataSupplementStickItemId => EventShopBlackListDataSupplementStick,
            LmdItemId => EventShopBlackListLmd,
            FurniturePartItemId => EventShopBlackListFurniturePart,
            _ => false,
        })];
    }

    /// <summary>
    /// Gets the shared run control state for run-state bindings.
    /// </summary>
    public RunControlState Run => RunControlState.Instance;

    private int _toolboxSelectedIndex;

    /// <summary>
    /// Gets or sets 外层功能 Tab 的选中索引（0 公招识别、1 干员识别、2 仓库识别，后续为隐藏/其他页）。
    /// XAML 的外层 TabControl 原本无 VM 绑定，此属性供 README 截图演示模式等场景程序化切页。
    /// </summary>
    public int ToolboxSelectedIndex
    {
        get => _toolboxSelectedIndex;
        set => SetAndNotify(ref _toolboxSelectedIndex, value);
    }

    #region Recruit

    /// <summary>
    /// Gets or sets the recruit info.
    /// </summary>
    public string RecruitInfo { get => field; set => SetAndNotify(ref field, value); } = LocalizationHelper.GetString("Recruit.Recognition.Tip");

    public ObservableCollection<Inline> RecruitResultInlines { get => field; set => SetAndNotify(ref field, value); } = [];

    public void UpdateRecruitResult(JArray? resultArray)
    {
        ObservableCollection<Inline> recruitResultInlines = [];

        foreach (var combs in resultArray ?? [])
        {
            int tagLevel = (int)(combs["level"] ?? -1);
            var tagStr = $"{tagLevel}★ Tags:    ";
            tagStr = ((JArray?)combs["tags"] ?? []).Aggregate(tagStr, (current, tag) => current + $"{tag}    ");
            var tagRun = new Run(tagStr);
            tagRun.SetResourceReference(TextElement.ForegroundProperty, UiLogColor.Text);
            tagRun.Tag = UiLogColor.Text;

            recruitResultInlines.Add(tagRun);

            recruitResultInlines.Add(new LineBreak());

            var opersArray = (JArray?)combs["opers"] ?? [];

            var opersWithPotential = opersArray.Select(oper => {
                int operLevel = (int)(oper["level"] ?? -1);
                var operId = oper["id"]?.ToString();

                int pot = -1;
                if (RecruitmentShowPotential && OperBoxPotential != null && operId != null && (tagLevel >= 4 || operLevel == 1))
                {
                    if (OperBoxPotential.TryGetValue(operId, out var potentialValue))
                    {
                        pot = potentialValue;
                    }
                }

                return new { Oper = oper, Potential = pot, OperLevel = operLevel };
            })
            .OrderByDescending(x => x.OperLevel)
            .ThenBy(x => x.Potential)
            .ToList();

            foreach (var x in opersWithPotential)
            {
                var oper = x.Oper;
                int operLevel = x.OperLevel;
                var operId = oper["id"]?.ToString();
                var operName = DataHelper.GetLocalizedCharacterName(oper["name"]?.ToString());

                bool isMaxPot = false;
                string potentialText = string.Empty;

                if (RecruitmentShowPotential && OperBoxPotential != null && operId != null && (tagLevel >= 4 || operLevel == 1))
                {
                    if (OperBoxPotential.TryGetValue(operId, out var pot))
                    {
                        potentialText = $" ( {pot} )";
                        if (pot == 6)
                        {
                            isMaxPot = true;
                            potentialText = " ( MAX )";
                        }
                    }
                    else
                    {
                        potentialText = " ( !!! NEW !!! )";
                    }
                }

                var brushKey = GetBrushKeyByStar(operLevel, isMaxPot);

                // 头像+名字拼成一体元素，防止在名字与头像之间换行
                var badge = OperAvatarHelper.CreateOperBadge(operId ?? string.Empty, $"{operName}{potentialText}", 18, brushKey);
                recruitResultInlines.Add(new InlineUIContainer(badge) { BaselineAlignment = BaselineAlignment.Bottom });
                recruitResultInlines.Add(new Run("    "));
            }

            recruitResultInlines.Add(new LineBreak());
            recruitResultInlines.Add(new LineBreak());
        }

        RecruitResultInlines = recruitResultInlines;
        return;

        string GetBrushKeyByStar(int level, bool isMax)
        {
            return (level, isMax) switch {
                (6, true) => UiLogColor.Star6OperatorPotentialFull,
                (6, false) => UiLogColor.Star6Operator,
                (5, true) => UiLogColor.Star5OperatorPotentialFull,
                (5, false) => UiLogColor.Star5Operator,
                (4, true) => UiLogColor.Star4OperatorPotentialFull,
                (4, false) => UiLogColor.Star4Operator,
                (3, true) => UiLogColor.Star3OperatorPotentialFull,
                (3, false) => UiLogColor.Star3Operator,
                (2, true) => UiLogColor.Star2OperatorPotentialFull,
                (2, false) => UiLogColor.Star2Operator,
                (1, true) => UiLogColor.Star1OperatorPotentialFull,
                (1, false) => UiLogColor.Star1Operator,
                _ => UiLogColor.Text,
            };
        }
    }

    /// <summary>
    /// Gets or sets a value indicating whether to choose level 3.
    /// </summary>
    public bool ChooseLevel3
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel3 = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel3;

    /// <summary>
    /// Gets or sets a value indicating whether to choose level 4.
    /// </summary>
    public bool ChooseLevel4
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel4 = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel4;

    /// <summary>
    /// Gets or sets a value indicating whether to choose level 5.
    /// </summary>
    public bool ChooseLevel5
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel5 = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel5;

    /// <summary>
    /// Gets or sets a value indicating whether to choose level 6.
    /// </summary>
    public bool ChooseLevel6
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel6 = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel6;

    [PropertyDependsOn(nameof(ChooseLevel3Time))]
    public int ChooseLevel3Hour
    {
        get => ChooseLevel3Time / 60;
        set => ChooseLevel3Time = (value * 60) + ChooseLevel3Min;
    }

    [PropertyDependsOn(nameof(ChooseLevel3Time))]
    public int ChooseLevel3Min
    {
        get => (ChooseLevel3Time % 60) / 10 * 10;
        set => ChooseLevel3Time = (ChooseLevel3Hour * 60) + value;
    }

    public int ChooseLevel3Time
    {
        get; set {
            value = value switch {
                < 60 => 9 * 60,
                > 9 * 60 => 60,
                _ => value / 10 * 10,
            };
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel3Time = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel3Time;

    [PropertyDependsOn(nameof(ChooseLevel4Time))]
    public int ChooseLevel4Hour
    {
        get => ChooseLevel4Time / 60;
        set => ChooseLevel4Time = (value * 60) + ChooseLevel4Min;
    }

    [PropertyDependsOn(nameof(ChooseLevel4Time))]
    public int ChooseLevel4Min
    {
        get => (ChooseLevel4Time % 60) / 10 * 10;
        set => ChooseLevel4Time = (ChooseLevel4Hour * 60) + value;
    }

    public int ChooseLevel4Time
    {
        get; set {
            value = value switch {
                < 60 => 9 * 60,
                > 9 * 60 => 60,
                _ => value / 10 * 10,
            };
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel4Time = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ChooseLevel4Time;

    /// <summary>
    /// Gets or sets a value indicating whether to set time automatically.
    /// </summary>
    public bool RecruitAutoSetTime
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.AutoSetTime = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.AutoSetTime;

    /// <summary>
    /// Starts calculation.
    /// UI 绑定的方法
    /// </summary>
    /// <returns>Task</returns>
    [UsedImplicitly]
    public async Task RecruitStartCalc()
    {
        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            RecruitInfo = reason;
            return;
        }

        string errMsg = string.Empty;
        RecruitInfo = LocalizationHelper.GetString("Connection.Connecting");
        _runningState.BeginRun(RunOwner.Toolbox);
        var recruitCaught = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        if (!recruitCaught)
        {
            RecruitInfo = errMsg;
            _runningState.SetIdle(true);
            return;
        }

        RecruitInfo = LocalizationHelper.GetString("Recognition.Identifying");

        var levelList = new List<int>();

        if (ChooseLevel3)
        {
            levelList.Add(3);
        }

        if (ChooseLevel4)
        {
            levelList.Add(4);
        }

        if (ChooseLevel5)
        {
            levelList.Add(5);
        }

        if (ChooseLevel6)
        {
            levelList.Add(6);
        }

        var task = new AsstRecruitTask() {
            SelectList = levelList,
            ConfirmList = [-1], // 仅公招识别时将-1加入comfirm_level
            SetRecruitTime = RecruitAutoSetTime,
            ChooseLevel3Time = ChooseLevel3Time,
            ChooseLevel4Time = ChooseLevel4Time,
            ServerType = Instances.SettingsViewModel.ServerType,
        };
        var (type, taskParams) = task.Serialize();
        bool ret = Instances.AsstProxy.AsstAppendTaskWithEncoding(AsstProxy.TaskType.RecruitCalc, type, taskParams);
        ret &= Instances.AsstProxy.AsstStart();
    }

    public bool RecruitmentShowPotential
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Recruitment.ShowPotential = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Recruitment.ShowPotential;

    public void ProcRecruitMsg(JObject details)
    {
        string? what = details["what"]?.ToString();
        var subTaskDetails = details["details"];

        switch (what)
        {
            case "RecruitTagsDetected":
                {
                    JArray? tags = (JArray?)subTaskDetails?["tags"];
                    string infoContent = LocalizationHelper.GetString("Asst.Recruit.TagsDetected");
                    tags ??= [];
                    infoContent = tags.Select(tagName => tagName.ToString()).Aggregate(infoContent, (current, tagStr) => current + (tagStr + "    "));

                    RecruitInfo = infoContent;
                }

                break;

            case "RecruitResult":
                {
                    JArray? resultArray = (JArray?)subTaskDetails?["result"];
                    UpdateRecruitResult(resultArray);
                }

                break;
        }
    }

    #endregion Recruit

    #region Depot

    private string _depotInfo = string.Empty;
    private string? _depotInfoLocalizationKey;

    /// <summary>
    /// Gets the depot info.
    /// </summary>
    public string DepotInfo
    {
        get => _depotInfo;
        private set => SetAndNotify(ref _depotInfo, value);
    }

    private void SetLocalizedDepotInfo(string localizationKey)
    {
        _depotInfoLocalizationKey = localizationKey;
        DepotInfo = LocalizationHelper.GetString(localizationKey);
    }

    private void SetCustomDepotInfo(string message)
    {
        _depotInfoLocalizationKey = null;
        DepotInfo = message;
    }

    private void RefreshDepotLocalization()
    {
        if (_depotInfoLocalizationKey is not null)
        {
            DepotInfo = LocalizationHelper.GetString(_depotInfoLocalizationKey);
        }

        NotifyOfPropertyChange(nameof(LastDepotSyncTimeText));

        if (DepotResult.Count == 0)
        {
            return;
        }

        // 原地更新现有集合实例，既保住外部面板对 CollectionChanged 的订阅，也避免从磁盘重载旧存档覆盖 ｢正在识别｣ 状态或触发多余写盘
        var refreshed = DepotResult.Select(item => new DepotResultDate {
            Id = item.Id,
            Name = ItemListHelper.GetItemName(item.Id),
            Image = item.Image ?? ItemListHelper.GetItemImage(item.Id),
            Count = item.Count,
        }).OrderBy(r => r).ToList();

        DepotResult.Clear();
        DepotResult.AddRange(refreshed);
        InvalidateDepotCache();
    }

    /// <summary>
    /// Gets or sets 上次仓库同步时间（UTC 时间）
    /// </summary>
    public DateTimeOffset? LastDepotSyncTime { get => field; set => SetAndNotify(ref field, value); }

    /// <summary>
    /// Gets 上次仓库同步时间的显示文本（本地时间）
    /// </summary>
    [PropertyDependsOn(nameof(LastDepotSyncTime))]
    public string LastDepotSyncTimeText
    {
        get {
            if (LastDepotSyncTime == null)
            {
                return string.Empty;
            }

            // 将 UTC 时间转换为本地时间显示
            return LastDepotSyncTime.Value.ToLocalTimeString();
        }
    }

    private const int DepotRowSize = 5;

    private ObservableList<DepotResultDate> _depotResult = [];

    /// <summary>
    /// Gets or sets the depot result.
    /// </summary>
    public ObservableList<DepotResultDate> DepotResult
    {
        get => _depotResult;
        set {
            if (ReferenceEquals(_depotResult, value))
            {
                RefreshDepotRows();
                InvalidateDepotCache();
                return;
            }

            _depotResult.CollectionChanged -= DepotResultCollectionChanged;
            SetAndNotify(ref _depotResult, value);
            _depotResult.CollectionChanged += DepotResultCollectionChanged;
            RefreshDepotRows();
            InvalidateDepotCache();
        }
    }

    private ObservableCollection<ObservableCollection<DepotResultDate>> _depotRows = [];

    /// <summary>
    /// 获取当前库存数据快照（过滤无效数量）。
    /// </summary>
    /// <returns> itemId 到数量的映射；没有任何库存数据时为 null。</returns>
    public Dictionary<string, int>? GetDepotSnapshot()
    {
        var snapshot = DepotResult.Where(item => item.Count >= 0).ToDictionary(item => item.Id, item => item.Count);
        return snapshot.Count > 0 ? snapshot : null;
    }

    public ObservableCollection<ObservableCollection<DepotResultDate>> DepotRows
    {
        get => _depotRows;
        private set => SetAndNotify(ref _depotRows, value);
    }

    public int DepotColumnCount => GetColumnCount(DepotResult.Count, DepotRowSize);

    // 缓存相关字段
    private bool _depotCacheInvalid = true;
    private string? _cachedArkPlannerResult;
    private string? _cachedLoliconResult;
    private readonly HashSet<int> _pendingDepotSyncTimeResetTaskIds = [];

    public void MarkDepotRecognitionSyncTimeForReset(int taskId)
    {
        if (taskId > 0)
        {
            _pendingDepotSyncTimeResetTaskIds.Add(taskId);
        }
    }

    /// <summary>
    /// 标记仓库缓存失效
    /// </summary>
    private void InvalidateDepotCache()
    {
        _depotCacheInvalid = true;
        _cachedArkPlannerResult = null;
        _cachedLoliconResult = null;
    }

    public class DepotResultDate : IComparable<DepotResultDate>
    {
        public string? Name { get; set; }

        public string Id { get; set; } = null!;

        public BitmapSource? Image { get; set; }

        /// <summary>
        /// Gets or sets 物品数量（原始数值）
        /// </summary>
        public int Count { get; set; }

        /// <summary>
        /// Gets 格式化后的显示数量（用于 UI 绑定）
        /// </summary>
        public string? DisplayCount => Count >= 0 ? Count.FormatNumber(false) : null;

        /// <summary>
        /// 创建后懒加载缓存的 sortId，避免每次比较都查字典。
        /// </summary>
        private int? _cachedSortId;

        private int SortId => _cachedSortId ??=
            ItemListHelper.ArkItems != null &&
            ItemListHelper.ArkItems.TryGetValue(Id, out var item)
                ? item.SortId
                : int.MaxValue;

        /// <summary>
        /// 按游戏内置 sortId 排序（值越小越靠前），查不到的按 ID 文本兜底。
        /// </summary>
        /// <param name="other">要比较的另一个 DepotResultDate 对象</param>
        /// <returns>比较结果</returns>
        public int CompareTo(DepotResultDate? other)
        {
            if (other is null)
            {
                return 1;
            }

            if (SortId != other.SortId)
            {
                return SortId.CompareTo(other.SortId);
            }

            return string.Compare(Id, other.Id, StringComparison.OrdinalIgnoreCase);
        }
    }

    private void InitializeDepotRowPresentation()
    {
        _depotResult.CollectionChanged += DepotResultCollectionChanged;
        RefreshDepotRows();
    }

    private void DepotResultCollectionChanged(in NotifyCollectionChangedEventArgs<DepotResultDate> e) => RefreshDepotRows();

    private void RefreshDepotRows()
    {
        DepotRows = BuildRows(DepotResult, DepotRowSize);
        NotifyOfPropertyChange(nameof(DepotColumnCount));
    }

    /// <summary>
    /// 保存仓库详情数据
    /// </summary>
    private void SaveDepotDetails()
    {
        // 构建简化格式：{"itemId": count}
        var details = new JObject {
            ["done"] = true,
            ["data"] = JObject.FromObject(DepotResult.Where(item => item.Count >= 0).ToDictionary(item => item.Id, item => item.Count)),
        };

        // 保存同步时间为 UTC（如果有）；统一 Z 后缀形态，读取侧按时刻解析，兼容历史 +offset 形态
        if (LastDepotSyncTime.HasValue)
        {
            details["syncTime"] = LastDepotSyncTime.Value.UtcDateTime.ToString("o"); // ISO 8601 格式
        }

        JsonDataHelper.Set(JsonDataKey.DepotData, details);
    }

    private void LoadDepotDetails()
    {
        var json = JsonDataHelper.Get(JsonDataKey.DepotData, string.Empty);
        if (string.IsNullOrWhiteSpace(json))
        {
            return;
        }

        try
        {
            var details = JObject.Parse(json);
            DepotParse(details);
        }
        catch (Exception ex)
        {
            _logger.Error("parse depot json failed,\n{str}", json, ex);
        }
    }

    /// <summary>
    /// Gets 获取 ArkPlanner 导出格式（带缓存）
    /// </summary>
    public string ArkPlannerResult
    {
        get {
            if (DepotResult.Count == 0)
            {
                return string.Empty;
            }

            // 使用缓存
            if (!_depotCacheInvalid && _cachedArkPlannerResult != null)
            {
                return _cachedArkPlannerResult;
            }

            // 重新计算
            var items = DepotResult
                .Where(item => item.Count >= 0)
                .Select(item => new JObject {
                    ["id"] = item.Id,
                    ["have"] = item.Count,
                    ["name"] = item.Name ?? string.Empty,
                });

            var result = new JObject {
                ["@type"] = "@penguin-statistics/depot",
                ["items"] = new JArray(items),
            };

            _cachedArkPlannerResult = result.ToString(Formatting.None);
            _depotCacheInvalid = false; // 标记缓存已更新
            return _cachedArkPlannerResult;
        }
    }

    /// <summary>
    /// Gets 获取 工具箱 导出格式（带缓存）
    /// </summary>
    public string LoliconResult
    {
        get {
            if (DepotResult.Count == 0)
            {
                return string.Empty;
            }

            // 使用缓存
            if (!_depotCacheInvalid && _cachedLoliconResult != null)
            {
                return _cachedLoliconResult;
            }

            // 重新计算
            var depotData = new JObject();
            foreach (var item in DepotResult)
            {
                if (item.Count >= 0)
                {
                    depotData[item.Id] = item.Count;
                }
            }

            _cachedLoliconResult = depotData.ToString(Formatting.None);
            _depotCacheInvalid = false; // 标记缓存已更新
            return _cachedLoliconResult;
        }
    }

    /// <summary>
    /// 解析仓库识别结果（兼容新旧格式）
    /// </summary>
    /// <param name="details">详细的 JSON 参数</param>
    /// <param name="updateSyncTime">是否更新同步时间为当前时间（从 Core 获取新数据时为 true，从本地加载时为 false）</param>
    /// <param name="taskId">传入对应的任务 ID 以便在收到回调后重置识别状态</param>
    /// <returns>是否成功</returns>
    public bool DepotParse(JObject? details, bool updateSyncTime = false, int taskId = 0)
    {
        if (details == null)
        {
            return false;
        }

        Dictionary<string, int> depotItems = [];

        // 尝试解析新格式
        var dataToken = details["data"];
        if (dataToken is JObject dataObj)
        {
            foreach (var prop in dataObj.Properties())
            {
                if (int.TryParse(prop.Value.ToString(), out var count))
                {
                    depotItems[prop.Name] = count;
                }
            }
        }
        else if (dataToken?.ToString() is string dataStr && !string.IsNullOrEmpty(dataStr))
        { // 旧版格式迁移
            try
            {
                var dataO = JObject.Parse(dataStr);
                foreach (var prop in dataO.Properties())
                {
                    if (int.TryParse(prop.Value.ToString(), out var count))
                    {
                        depotItems[prop.Name] = count;
                    }
                }
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to parse depot data format");
            }
        }

        // 如果新格式解析失败，尝试旧格式
        if (depotItems.Count == 0)
        {
            var arkplannerItems = details["arkplanner"]?["object"]?["items"]?.Cast<JObject>() ?? [];

            foreach (var item in arkplannerItems)
            {
                var id = (string?)item["id"];
                if (string.IsNullOrEmpty(id))
                {
                    continue;
                }

                if (item["have"] != null && int.TryParse(item["have"]?.ToString(), out var count))
                {
                    depotItems[id] = count;
                }
            }
        }

        // 识别回调结果为空说明识别流程出错（如误进其他界面），正常识别必含基础物品；
        // 保留原有库存数据与同步时间，等同这次识别未发生，等待下次识别纠正，避免空数据清掉缓存后被按 0 库存刷取；
        // 本地加载与演示回放的空数据不在此列，照常走清空流程
        if (depotItems.Count == 0 && updateSyncTime)
        {
            _pendingDepotSyncTimeResetTaskIds.Remove(taskId);
            _logger.Warning("Depot recognition returned no items, keep existing depot data");
            SetLocalizedDepotInfo("Depot.EmptyResult");
            return true;
        }

        if (_pendingDepotSyncTimeResetTaskIds.Remove(taskId))
        {
            ResetDepotRecognitionState();
        }

        // 构建结果并检查成就，按游戏内置 sortId 排序
        var results = depotItems.Select(kvp => new DepotResultDate {
            Id = kvp.Key,
            Name = ItemListHelper.GetItemName(kvp.Key),
            Image = ItemListHelper.GetItemImage(kvp.Key),
            Count = kvp.Value,
        }).OrderBy(r => r).ToList();

        foreach (var result in results)
        {
            if (result.Count > 0 &&
                result.Count > AchievementTrackerHelper.Instance.GetProgress(AchievementIds.WarehouseMiser))
            {
                AchievementTrackerHelper.Instance.SetProgress(AchievementIds.WarehouseMiser, result.Count);
            }
        }

        DepotResult.Clear();
        DepotResult.AddRange(results);

        // 标记缓存失效
        InvalidateDepotCache();

        bool done = (bool)(details["done"] ?? false);
        if (!done)
        {
            return true;
        }

        if (updateSyncTime)
        {
            // 从 Core 获取新数据，更新为当前 UTC 时间
            AchievementTrackerHelper.Instance.CheckResyncAfterDays(LastDepotSyncTime?.UtcDateTime, 7, AchievementIds.ResumeRecord);
            LastDepotSyncTime = DateTimeOffset.UtcNow;
        }
        else
        {
            // 从本地加载，读取保存的时间
            var syncTimeStr = details["syncTime"]?.ToString(Formatting.None)?.Trim('"');
            if (!string.IsNullOrEmpty(syncTimeStr) && DateTimeOffset.TryParse(syncTimeStr, null, DateTimeStyles.AssumeUniversal, out var lastDepotSyncTime))
            {
                LastDepotSyncTime = lastDepotSyncTime;
            }
        }

        SetLocalizedDepotInfo("Recognition.Completed");
        SaveDepotDetails();
        Instances.TaskQueueViewModel.UpdateDatePrompt();

        return true;
    }

    /// <summary>
    /// 仓库导出格式
    /// </summary>
    public enum DepotExportFormat
    {
        /// <summary>
        /// https://github.com/penguin-statistics/ArkPlanner
        /// </summary>
        Arkplanner = 0,

        /// <summary>
        /// https://arkntools.app/#/material
        /// </summary>
        Lolicon = 1,

        /// <summary>
        /// Specifies that the content is formatted using Markdown syntax.
        /// </summary>
        Markdown = 2,

        /// <summary>
        /// Specifies that the content is formatted as comma-separated values (CSV).
        /// </summary>
        Csv = 3,
    }

    /// <summary>
    /// 干员BOX导出格式
    /// </summary>
    public enum OperBoxExportFormat
    {
        /// <summary>
        /// Represents the clipboard as a data source or destination.
        /// </summary>
        Clipboard = 0,

        /// <summary>
        /// Specifies that the content type is JSON format.
        /// </summary>
        Json = 1,

        /// <summary>
        /// Specifies that the content is formatted using Markdown syntax.
        /// </summary>
        Markdown = 2,

        /// <summary>
        /// Specifies that the data format is comma-separated values (CSV).
        /// </summary>
        Csv = 3,
    }

    /// <summary>
    /// Gets 仓库导出格式选项，文案随语言热切换自动刷新。
    /// </summary>
    public LocalizedObservableList<int> ExportOptionList { get; } = new(
        ((int)DepotExportFormat.Arkplanner, "Depot.Export.Arkplanner"),
        ((int)DepotExportFormat.Lolicon, "Depot.Export.Lolicon"),
        ((int)DepotExportFormat.Markdown, "Depot.Export.Markdown"),
        ((int)DepotExportFormat.Csv, "Depot.Export.Csv"));

    private int _selectedExportValue;

    public int SelectedExportValue
    {
        get => _selectedExportValue;
        set => SetAndNotify(ref _selectedExportValue, value);
    }

    [UsedImplicitly]
    public void ExecuteSelectedExport()
    {
        switch ((DepotExportFormat)_selectedExportValue)
        {
            case DepotExportFormat.Arkplanner: ExportToArkplanner(); break;
            case DepotExportFormat.Lolicon: ExportToLolicon(); break;
            case DepotExportFormat.Markdown: ExportToMarkdown(); break;
            case DepotExportFormat.Csv: ExportToCsv(); break;
        }
    }

    /// <summary>
    /// Export depot info to ArkPlanner.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void ExportToArkplanner()
    {
        Clipboard.Clear();
        Clipboard.SetDataObject(ArkPlannerResult);
        GrowlHelper.Info(LocalizationHelper.GetString("Recognition.CopiedToClipboard"));
    }

    /// <summary>
    /// Export depot info to Lolicon.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void ExportToLolicon()
    {
        Clipboard.Clear();
        Clipboard.SetDataObject(LoliconResult);
        GrowlHelper.Info(LocalizationHelper.GetString("Recognition.CopiedToClipboard"));
    }

    /// <summary>
    /// Export depot info to Markdown file.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void ExportToMarkdown()
    {
        ExportDepot(BuildMarkdownExportLines, "Markdown files (*.md)|*.md|All files (*.*)|*.*", ".md", "Arknights_Depot_Export.md");
    }

    /// <summary>
    /// Export depot info to CSV file.
    /// UI 绑定的方法
    /// </summary>
    [UsedImplicitly]
    public void ExportToCsv()
    {
        ExportDepot(BuildCsvExportLines, "CSV files (*.csv)|*.csv|All files (*.*)|*.*", ".csv", "Arknights_Depot_Export.csv");
    }

    private void ExportDepot(Func<IReadOnlyList<DepotResultDate>, IEnumerable<string>> lineBuilder, string filter, string defaultExt, string defaultFileName)
    {
        var items = DepotResult.Where(item => item.Count >= 0).ToList();
        if (items.Count == 0)
        {
            return;
        }

        var content = string.Join(Environment.NewLine, lineBuilder(items));

        var dialog = new Microsoft.Win32.SaveFileDialog {
            Filter = filter,
            DefaultExt = defaultExt,
            FileName = defaultFileName,
        };

        if (dialog.ShowDialog() != true)
        {
            return;
        }

        File.WriteAllText(dialog.FileName, content);
        GrowlHelper.Info(LocalizationHelper.GetString("Recognition.ExportedToFile"));
    }

    private static IEnumerable<string> BuildMarkdownExportLines(IReadOnlyList<DepotResultDate> items)
    {
        var lines = new List<string> { "# Arknights Depot Export", string.Empty, "| ID | Name | Count |", "| --- | --- | --- |" };
        foreach (var item in items)
        {
            lines.Add($"| {item.Id} | {item.Name ?? string.Empty} | {item.Count} |");
        }

        return lines;
    }

    private static IEnumerable<string> BuildCsvExportLines(IReadOnlyList<DepotResultDate> items)
    {
        var lines = new List<string> { "ID,Name,Count" };
        foreach (var item in items)
        {
            var name = item.Name ?? string.Empty;
            if (name.Contains(',') || name.Contains('"') || name.Contains('\n'))
            {
                name = "\"" + name.Replace("\"", "\"\"") + "\"";
            }

            lines.Add($"{item.Id},{name},{item.Count}");
        }

        return lines;
    }

    /*
    private void DepotClear()
    {
        DepotResult.Clear();
        InvalidateDepotCache();
    }
    */

    // 需要排除的物品 ID（不统计到仓库）
    private static readonly HashSet<string> _excludedItemIds =
    [
        "3401", // 家具
        "3112", "3113", "3114", // 碳
        "5001", // 经验
    ];

    /// <summary>
    /// 检查物品 ID 是否应该被排除（不统计到仓库）
    /// </summary>
    /// <param name="itemId">物品 ID</param>
    /// <returns>true 表示应该排除</returns>
    private static bool ShouldExcludeItem(string itemId)
    {
        // 排除特定 ID
        if (_excludedItemIds.Contains(itemId))
        {
            return true;
        }

        // 排除非纯数字的 ID
        if (!int.TryParse(itemId, out _))
        {
            return true;
        }

        return false;
    }

    /// <summary>
    /// 根据 StageDrops 数据更新仓库
    /// </summary>
    /// <param name="drops">关卡掉落数据列表 (ItemId, ItemName, Total, Add)</param>
    public void UpdateDepotFromDrops(List<(string ItemId, string ItemName, int Total, int Add)> drops)
    {
        if (drops == null || drops.Count == 0)
        {
            return;
        }

        // 库存基线为空说明从未成功识别过库存，对空基线做增量只会得到残缺数据，
        // 保持空状态以便消费侧按 ｢没有任何库存数据｣ 处理
        if (GetDepotSnapshot() is null)
        {
            return;
        }

        bool hasUpdates = false;

        foreach (var (itemId, _, total, add) in drops)
        {
            if (string.IsNullOrEmpty(itemId) || add <= 0)
            {
                continue;
            }

            // 过滤不需要统计的物品
            if (ShouldExcludeItem(itemId))
            {
                continue;
            }

            // 查找现有仓库项
            var existingItem = DepotResult.FirstOrDefault(x => x.Id == itemId);
            if (existingItem != null)
            {
                // 更新现有物品数量
                if (existingItem.Count >= 0)
                {
                    var newCount = existingItem.Count + add;
                    existingItem.Count = newCount;
                    hasUpdates = true;

                    // 更新成就进度
                    if (newCount > AchievementTrackerHelper.Instance.GetProgress(AchievementIds.WarehouseMiser))
                    {
                        AchievementTrackerHelper.Instance.SetProgress(AchievementIds.WarehouseMiser, newCount);
                    }
                }
            }
            else
            {
                // 添加新物品
                var newItem = new DepotResultDate {
                    Id = itemId,
                    Name = ItemListHelper.GetItemName(itemId),
                    Image = ItemListHelper.GetItemImage(itemId),
                    Count = add,
                };
                DepotResult.Add(newItem);
                hasUpdates = true;
            }
        }

        // 如果有更新，重新排序并保存
        if (hasUpdates)
        {
            // 按游戏内置 sortId 排序
            DepotResult.Sort();

            // 标记缓存失效
            InvalidateDepotCache();

            // 保存更新后的数据
            SaveDepotDetails();
            Instances.TaskQueueViewModel.UpdateDatePrompt();

            _logger.Information("Depot updated from stage drops, {Count} items processed", drops.Count);
        }
    }

    /// <summary>
    /// 重置仓库识别状态。
    /// </summary>
    public void ResetDepotRecognitionState()
    {
        // DepotParse 方法已在识别结果非空时处理数据清除和缓存失效，这里不需要重复调用
        // DepotClear();
        LastDepotSyncTime = null;
    }

    /// <summary>
    /// 追加或启动仓库识别任务。
    /// </summary>
    /// <param name="startImmediately">是否立刻启动。</param>
    /// <returns>是否成功。</returns>
    public bool StartDepotRecognitionTask(bool startImmediately = true)
    {
        bool ret = Instances.AsstProxy.AsstStartDepot(startImmediately);
        if (ret && startImmediately)
        {
            SetLocalizedDepotInfo("Recognition.Identifying");
        }

        return ret;
    }

    /// <summary>
    /// Starts depot recognition.
    /// UI 绑定的方法
    /// </summary>
    /// <returns>Task</returns>
    [UsedImplicitly]
    public async Task StartDepot()
    {
        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            SetCustomDepotInfo(reason);
            return;
        }

        _runningState.BeginRun(RunOwner.Toolbox);
        string errMsg = string.Empty;
        SetLocalizedDepotInfo("Connection.Connecting");
        bool caught = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        if (!caught)
        {
            SetCustomDepotInfo(errMsg);
            _runningState.SetIdle(true);
            return;
        }

        StartDepotRecognitionTask();
    }

    #endregion Depot

    #region OperBox

    /// <summary>
    /// Gets or sets 上次干员同步时间
    /// </summary>
    public DateTimeOffset? LastOperBoxSyncTime { get => field; set => SetAndNotify(ref field, value); }

    /// <summary>
    /// Gets 上次干员同步时间的显示文本
    /// </summary>
    [PropertyDependsOn(nameof(LastOperBoxSyncTime))]
    public string LastOperBoxSyncTimeText
    {
        get {
            if (LastOperBoxSyncTime == null)
            {
                return string.Empty;
            }

            return LastOperBoxSyncTime.Value.ToLocalTimeString();
        }
    }

    private int _operBoxSelectedIndex = 0;

    public int OperBoxSelectedIndex
    {
        get => _operBoxSelectedIndex;
        set => SetAndNotify(ref _operBoxSelectedIndex, value);
    }

    private enum OperBoxInfoKind
    {
        Tip,
        Connecting,
        Identifying,
        FetchingFromYituliu,
        Completed,
        Custom,
    }

    private OperBoxInfoKind _operBoxInfoKind = OperBoxInfoKind.Tip;
    private string _operBoxInfo = LocalizationHelper.GetString("OperBox.Tip");

    public string OperBoxInfo
    {
        get => _operBoxInfo;
        private set => SetAndNotify(ref _operBoxInfo, value);
    }

    private void SetOperBoxInfo(OperBoxInfoKind kind)
    {
        _operBoxInfoKind = kind;
        OperBoxInfo = FormatOperBoxInfo(kind);
    }

    private void SetCustomOperBoxInfo(string message)
    {
        _operBoxInfoKind = OperBoxInfoKind.Custom;
        OperBoxInfo = message;
    }

    private static string FormatOperBoxInfo(OperBoxInfoKind kind)
    {
        return kind switch {
            OperBoxInfoKind.Tip => LocalizationHelper.GetString("OperBox.Tip"),
            OperBoxInfoKind.Connecting => LocalizationHelper.GetString("Connection.Connecting"),
            OperBoxInfoKind.Identifying => LocalizationHelper.GetString("Recognition.Identifying"),
            OperBoxInfoKind.FetchingFromYituliu => LocalizationHelper.GetString("OperBox.FetchingFromYituliu"),
            OperBoxInfoKind.Completed => $"{LocalizationHelper.GetString("Recognition.Completed")}  {LocalizationHelper.GetString("OperBox.Tip")}",
            _ => string.Empty,
        };
    }

    private void RefreshOperBoxLocalization(bool refreshStatusText)
    {
        if (refreshStatusText)
        {
            if (_operBoxInfoKind != OperBoxInfoKind.Custom)
            {
                OperBoxInfo = FormatOperBoxInfo(_operBoxInfoKind);
            }

            NotifyOfPropertyChange(nameof(LastOperBoxSyncTimeText));
        }

        // 仅按内存现有条目重建展示名，保留正在进行中的去重集合与识别进度，避免从磁盘重载旧数据导致后续回调重复追加
        if (OperBoxHaveList.Count == 0 && OperBoxNotHaveList.Count == 0)
        {
            return;
        }

        var operators = DataHelper.Operators;
        if (OperBoxHaveList.Count > 0)
        {
            OperBoxHaveList = [.. OperBoxHaveList.Select(op => RecreateLocalizedOperator(op, operators))];
        }

        if (OperBoxNotHaveList.Count > 0)
        {
            OperBoxNotHaveList = [.. OperBoxNotHaveList.Select(op => RecreateLocalizedOperator(op, operators))];
        }
    }

    private static Operator RecreateLocalizedOperator(Operator op, IReadOnlyDictionary<string, DataHelper.CharacterInfo> operators)
    {
        operators.TryGetValue(op.Id, out var operInfo);
        var name = DataHelper.GetLocalizedCharacterName(operInfo) ?? "???";
        return new Operator(
            op.Id,
            name,
            op.Rarity,
            op.Elite,
            op.Level,
            op.Potential,
            op.FavorPercent,
            op.MainSkillLevel,
            op.Skills,
            op.Equips,
            op.Owned);
    }

    /// <summary>
    /// Gets OperBoxDataArray from OperBoxHaveList for backward compatibility
    /// </summary>
    [Obsolete("Use OperBoxHaveList instead")]
    public List<OperBoxData.OperData> OperBoxDataArray
    {
        get => [.. OperBoxHaveList.Select(op => new OperBoxData.OperData {
            Id = op.Id,
            Name = op.Name,
            Rarity = op.Rarity,
            Elite = op.Elite,
            Level = op.Level,
            Potential = op.Potential,
            Own = true,
        })];
    }

    private Dictionary<string, int>? _operBoxPotential;

    public Dictionary<string, int>? OperBoxPotential
    {
        get {
            if (_operBoxPotential != null)
            {
                return _operBoxPotential;
            }

            Dictionary<string, int> potentialMap = new(OperBoxHaveList.Count);
            foreach (var oper in OperBoxHaveList)
            {
                potentialMap[oper.Id] = oper.Potential;
            }

            _operBoxPotential = potentialMap;
            return _operBoxPotential;
        }
    }

    public class Operator(string id, string name, int rarity, int elite = 0, int level = 0, int potential = 0,
        int? favorPercent = null, int? mainSkillLevel = null, List<OperBoxData.SkillData>? skills = null,
        List<OperBoxData.EquipData>? equips = null, bool owned = true)
    {
        [JsonProperty("id")]
        public string Id { get; } = id;

        [JsonProperty("name")]
        public string Name { get; } = name;

        [JsonProperty("rarity")]
        public int Rarity { get; } = rarity;

        [JsonProperty("elite")]
        public int Elite { get; } = elite;

        [JsonProperty("level")]
        public int Level { get; } = level;

        [JsonProperty("potential")]
        public int Potential { get; } = potential;

        /// <summary>
        /// Gets 信赖度百分比（0~200），仅从一图流 OpenAPI 获取的数据有值
        /// </summary>
        [JsonProperty("favorPercent", NullValueHandling = NullValueHandling.Ignore)]
        public int? FavorPercent { get; } = favorPercent;

        /// <summary>
        /// Gets 当前主技能等级（1~7），仅从一图流 OpenAPI 获取的数据有值
        /// </summary>
        [JsonProperty("mainSkillLevel", NullValueHandling = NullValueHandling.Ignore)]
        public int? MainSkillLevel { get; } = mainSkillLevel;

        /// <summary>
        /// Gets 技能专精，仅从一图流 OpenAPI 获取的数据有值
        /// </summary>
        [JsonProperty("skills", NullValueHandling = NullValueHandling.Ignore)]
        public List<OperBoxData.SkillData>? Skills { get; } = skills;

        /// <summary>
        /// Gets 模组，仅从一图流 OpenAPI 获取的数据有值
        /// </summary>
        [JsonProperty("equips", NullValueHandling = NullValueHandling.Ignore)]
        public List<OperBoxData.EquipData>? Equips { get; } = equips;

        public int IdNumber { get; } = ExtractIdNumber(id);

        public string RarityStars => (IsPallas && Level > 0) ? LocalizationHelper.GetPallasString(6, 6) : new('★', Rarity);

        /// <summary>
        /// Gets 星级文本的字号：帕拉斯的星级为 6 个 emoji，宽度远超同字号的星字符——文字模式会经共享卡宽行为抬升整行卡宽，头像模式则撑爆顶行，故帕拉斯单独缩小
        /// </summary>
        public double RarityStarsFontSize => IsPallas ? 7 : 10;

        /// <summary>
        /// Gets the path to the Elite icon image
        /// </summary>
        public string EliteIconPath => $"/Res/Img/Operator/Elite_{Elite}.png";

        /// <summary>
        /// Gets the path to the Potential icon image
        /// </summary>
        public string PotentialIconPath => Potential > 0 && Potential <= 6
            ? $"/Res/Img/Operator/Potential_{Potential}.png"
            : "/Res/Img/Operator/Potential_1.png";

        /// <summary>
        /// Gets 干员头像（裁自 resource/template/avatar 的单图，未拥有干员为降饱和版本）。
        /// 帕拉斯在干员识别中特殊处理：显示 MAA 图标而非上游头像，未拥有时同样降饱和
        /// </summary>
        public BitmapSource? Avatar => IsPallas
            ? OperAvatarHelper.GetMaaIcon(!Owned) ?? OperAvatarHelper.GetOperAvatar(Id, !Owned)
            : OperAvatarHelper.GetOperAvatar(Id, !Owned);

        /// <summary>
        /// Gets a value indicating whether 该干员在识别结果中为已拥有
        /// </summary>
        public bool Owned { get; } = owned;

        /// <summary>
        /// Gets 干员职业（取自 battle_data，识别不到时为 Unknown）
        /// </summary>
        public OperatorRole Role => DataHelper.GetCharacterById(Id)?.Role ?? OperatorRole.Unknown;

        /// <summary>
        /// Gets 职业的本地化名称（供职业图标 tooltip 等展示），职业无法识别（Unknown）时为 <c>null</c>（不显示 tooltip）
        /// </summary>
        public string? RoleString => Role == OperatorRole.Unknown ? null : LocalizationHelper.GetString(Role.LocalizationKey());

        /// <summary>
        /// Gets 职业图标（复用识别用职业旗标模板，无图标时为 null）
        /// </summary>
        public BitmapSource? RoleIcon => OperAvatarHelper.GetRoleIcon(Role);

        /// <summary>
        /// Gets the resource key based on rarity
        /// </summary>
        public string RarityColorResourceKey => (IsPallas && Level > 0) ? "AchievementBrush.Rare.LinearGradientBrush" : $"Star{Rarity}OperatorLogBrush";

        /// <summary>
        /// Gets 技能练度与模组区是否可见，Core 识别路径无主技能等级数据，整块隐藏
        /// </summary>
        public bool ShowSkillDetails => MainSkillLevel.HasValue;

        /// <summary>
        /// Gets 无任何专精（含未满 7 级与 7 级未专精）时显示单个 RANK 徽章，有任一专精则隐藏
        /// </summary>
        public bool ShowRankBadge => MainSkillLevel.HasValue && !HasAnyMastery;

        public string RankText => $"RANK {MainSkillLevel}";

        private bool HasAnyMastery => Skills?.Any(s => s.Level >= 1) == true;

        /// <summary>
        /// Gets 逐技能槽位的专精品字角标，skills 数组按槽位序全量给出（长度=干员技能数），无需按 id 对位
        /// </summary>
        public List<MasteryBadge> MasteryBadges => Skills?.Select(s => new MasteryBadge(s.Level)).ToList() ?? [];

        public bool HasMods => Equips?.Any(e => e.Level > 0) == true;

        /// <summary>
        /// Gets 模组徽章文本（如 γ₃），分支映射 A/B/X/Y/D → α/β/χ/γ/Δ，等级用 Unicode 下标字符；
        /// 等级 0 表示模组未开启，不显示
        /// </summary>
        public List<string> ModBadges =>
        [
            .. Equips?.Where(e => e.Level > 0).Select(e => $"{_modTypeDisplay.GetValueOrDefault(e.Type, e.Type)}{e.Level}") ?? [],
        ];

        private static readonly Dictionary<string, string> _modTypeDisplay = new()
        {
            ["A"] = "α",
            ["B"] = "β",
            ["X"] = "χ",
            ["Y"] = "γ",
            ["D"] = "Δ",
        };

        /// <summary>
        /// 单技能格的品字三圆角标，点亮顺序为用户裁定：专 1 亮上圆、专 2 加亮右下圆、专 3 全亮；
        /// 颜色由主题资源 OperBox.MasteryOnBrush/OffBrush 控制，随浅深主题切换
        /// </summary>
        public class MasteryBadge(int level)
        {
            public bool TopOn => level >= 1;

            public bool BottomRightOn => level >= 2;

            public bool BottomLeftOn => level >= 3;
        }

        public bool Equals(Operator? other) => other != null && Name == other.Name && Rarity == other.Rarity;

        public override bool Equals(object? obj) => obj is Operator other && Equals(other);

        public override int GetHashCode() => HashCode.Combine(Id, Name, Rarity);

        public override string ToString() => $"{Name} (★{Rarity})";

        public bool IsPallas => Id == "char_485_pallas";

        private static int ExtractIdNumber(string id)
        {
            // Expected format: "char_002_amiya"
            if (string.IsNullOrEmpty(id))
            {
                return 0;
            }

            int firstUnderscore = id.IndexOf('_');
            if (firstUnderscore < 0 || firstUnderscore >= id.Length - 1)
            {
                return 0;
            }

            int secondUnderscore = id.IndexOf('_', firstUnderscore + 1);
            if (secondUnderscore < 0 || secondUnderscore <= firstUnderscore + 1)
            {
                return 0;
            }

            ReadOnlySpan<char> numericSpan = id.AsSpan(firstUnderscore + 1, secondUnderscore - firstUnderscore - 1);
            if (int.TryParse(numericSpan, out int value))
            {
                return value;
            }

            return 0;
        }
    }

    private const int OperBoxRowSize = 5;

    /// <summary>
    /// 头像卡片每行列数：格子比纯文字卡片小，同宽一行可多容纳一列。
    /// </summary>
    private const int OperBoxAvatarRowSize = 6;

    /// <summary>
    /// Gets 当前模式的每行元素数，行分组与 UniformGrid 列数共用：两者必须同源，否则行末会留空格。
    /// </summary>
    private int OperBoxCurrentRowSize => OperBoxAvatarMode ? OperBoxAvatarRowSize : OperBoxRowSize;

    private ObservableCollection<Operator> _operBoxHaveList = [];

    public ObservableCollection<Operator> OperBoxHaveList
    {
        get => _operBoxHaveList;
        set {
            _operBoxPotential = null;
            if (ReferenceEquals(_operBoxHaveList, value))
            {
                RefreshOperBoxHaveRows();
                return;
            }

            _operBoxHaveList.CollectionChanged -= OperBoxHaveListCollectionChanged;
            SetAndNotify(ref _operBoxHaveList, value);
            _operBoxHaveList.CollectionChanged += OperBoxHaveListCollectionChanged;
            RefreshOperBoxHaveRows();
        }
    }

    private ObservableCollection<ObservableCollection<Operator>> _operBoxHaveRows = [];

    public ObservableCollection<ObservableCollection<Operator>> OperBoxHaveRows
    {
        get => _operBoxHaveRows;
        private set => SetAndNotify(ref _operBoxHaveRows, value);
    }

    public int OperBoxHaveColumnCount => GetColumnCount(OperBoxHaveList.Count, OperBoxCurrentRowSize);

    private ObservableCollection<Operator> _operBoxNotHaveList = [];

    public ObservableCollection<Operator> OperBoxNotHaveList
    {
        get => _operBoxNotHaveList;
        set {
            if (ReferenceEquals(_operBoxNotHaveList, value))
            {
                RefreshOperBoxNotHaveRows();
                return;
            }

            _operBoxNotHaveList.CollectionChanged -= OperBoxNotHaveListCollectionChanged;
            SetAndNotify(ref _operBoxNotHaveList, value);
            _operBoxNotHaveList.CollectionChanged += OperBoxNotHaveListCollectionChanged;
            RefreshOperBoxNotHaveRows();
        }
    }

    private ObservableCollection<ObservableCollection<Operator>> _operBoxNotHaveRows = [];

    public ObservableCollection<ObservableCollection<Operator>> OperBoxNotHaveRows
    {
        get => _operBoxNotHaveRows;
        private set => SetAndNotify(ref _operBoxNotHaveRows, value);
    }

    public int OperBoxNotHaveColumnCount => GetColumnCount(OperBoxNotHaveList.Count, OperBoxCurrentRowSize);

    private void InitializeOperBoxRowPresentation()
    {
        _operBoxHaveList.CollectionChanged += OperBoxHaveListCollectionChanged;
        _operBoxNotHaveList.CollectionChanged += OperBoxNotHaveListCollectionChanged;
        RefreshOperBoxHaveRows();
        RefreshOperBoxNotHaveRows();

        // 缓存加载发生在订阅 CollectionChanged 之前，启动路径不会触发预热，这里补一次
        ScheduleOperBoxAvatarWarmUp();
    }

    private void OperBoxHaveListCollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        _operBoxPotential = null;
        RefreshOperBoxHaveRows();
        ScheduleOperBoxAvatarWarmUp();
    }

    private void OperBoxNotHaveListCollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        RefreshOperBoxNotHaveRows();
        ScheduleOperBoxAvatarWarmUp();
    }

    private CancellationTokenSource? _operBoxAvatarWarmUpCts;

    /// <summary>
    /// 列表就绪或变化后在后台预解码全部干员头像填充缓存，滚动新行实例化时绑定只走缓存，
    /// 避免头像按需解码（磁盘 IO + PNG 解码）落在 UI 线程造成滚动卡顿。
    /// </summary>
    private void ScheduleOperBoxAvatarWarmUp()
    {
        // 先在 UI 线程快照 id 再后台解码，避免后台枚举正被 UI 修改的集合
        var haveIds = OperBoxHaveList.Select(o => o.Id).ToList();
        var notHaveIds = OperBoxNotHaveList.Select(o => o.Id).ToList();
        _operBoxAvatarWarmUpCts?.Cancel();
        var token = (_operBoxAvatarWarmUpCts = new CancellationTokenSource()).Token;
        _ = Task.Run(
            () =>
            {
                foreach (var id in haveIds)
                {
                    if (token.IsCancellationRequested)
                    {
                        return;
                    }

                    OperAvatarHelper.GetOperAvatar(id);
                }

                foreach (var id in notHaveIds)
                {
                    if (token.IsCancellationRequested)
                    {
                        return;
                    }

                    OperAvatarHelper.GetOperAvatar(id, desaturated: true);
                }
            },
            token);
    }

    private void RefreshOperBoxHaveRows()
    {
        OperBoxHaveRows = BuildRows(OperBoxHaveList, OperBoxCurrentRowSize);
        NotifyOfPropertyChange(nameof(OperBoxHaveColumnCount));
    }

    private void RefreshOperBoxNotHaveRows()
    {
        OperBoxNotHaveRows = BuildRows(OperBoxNotHaveList, OperBoxCurrentRowSize);
        NotifyOfPropertyChange(nameof(OperBoxNotHaveColumnCount));
    }

    private static ObservableCollection<ObservableCollection<T>> BuildRows<T>(IEnumerable<T> items, int rowSize)
    {
        ObservableCollection<ObservableCollection<T>> rows = [];

        foreach (var row in items.Chunk(rowSize))
        {
            rows.Add(new ObservableCollection<T>(row));
        }

        return rows;
    }

    private static int GetColumnCount(int count, int rowSize)
    {
        return count <= 0 ? 1 : Math.Min(count, rowSize);
    }

    private void SaveOperBoxDetails(List<OperBoxData.OperData> details, string source)
    {
        var data = new JObject {
            ["done"] = true,
            ["own_opers"] = JArray.FromObject(details),
            ["source"] = source,
        };

        if (LastOperBoxSyncTime.HasValue)
        {
            data["syncTime"] = LastOperBoxSyncTime.Value.ToLocalTime().ToString("o");
        }

        JsonDataHelper.Set(JsonDataKey.OperBoxData, data);
        OperBoxAssistHelper.RaiseStateChanged();
    }

    private void SortOperBoxLists()
    {
        OperBoxHaveList = SortOperBoxList(OperBoxHaveList);
        OperBoxNotHaveList = SortOperBoxList(OperBoxNotHaveList);
    }

    private static ObservableCollection<Operator> SortOperBoxList(ObservableCollection<Operator> list)
    {
        if (list == null || list.Count <= 0)
        {
            return list ?? [];
        }

        return [.. list
            .OrderByDescending(x => x.IsPallas && x.Level > 0)
            .ThenByDescending(x => x.Rarity)
            .ThenByDescending(x => x.Elite)
            .ThenByDescending(x => x.Level)
            .ThenByDescending(x => x.Potential)
            .ThenByDescending(x => x.IdNumber)];
    }

    private void LoadOperBoxDetails()
    {
        var json = JsonDataHelper.Get(JsonDataKey.OperBoxData, string.Empty);
        if (string.IsNullOrWhiteSpace(json))
        {
            return;
        }

        try
        {
            var token = JToken.Parse(json);
            if (token is JArray oldArray)
            {
                var ownOpers = oldArray
                    .ToObject<List<OperBoxData.OperData>>()?
                    .Where(i => !string.IsNullOrEmpty(i.Id))
                    .ToList();
                if (ownOpers is null)
                {
                    return;
                }
                LoadOperBoxList(ownOpers);
                return;
            }
            else if (token is JObject details)
            {
                OperBoxParse(details, updateSyncTime: false);
            }
        }
        catch (Exception ex)
        {
            // 兼容老数据或异常时忽略
            _logger.Warning(ex, "Failed to load saved operator box details");
        }

        void LoadOperBoxList(List<OperBoxData.OperData> ownOpers)
        {
            Dictionary<string, OperBoxData.OperData> operDataMap = new(ownOpers.Count);
            foreach (var operData in ownOpers)
            {
                operDataMap[operData.Id] = operData;
            }

            foreach (var (id, oper) in DataHelper.Operators)
            {
                if (!DataHelper.IsCharacterAvailableInClient(oper, SettingsViewModel.GameSettings.ClientType.ToCustomString()))
                {
                    continue;
                }

                var name = DataHelper.GetLocalizedCharacterName(oper) ?? "???";
                if (operDataMap.TryGetValue(id, out var operData))
                {
                    OperBoxHaveList.Add(new Operator(id, name, oper.Rarity, operData.Elite, operData.Level, operData.Potential,
                        favorPercent: operData.FavorPercent));

                    if (id == "char_485_pallas")
                    {
                        AchievementTrackerHelper.Instance.Unlock(AchievementIds.WarehouseKeeper);
                    }
                }
                else
                {
                    OperBoxNotHaveList.Add(new Operator(id, name, oper.Rarity, owned: false));
                }
            }

            SortOperBoxLists();
        }
    }

    /// <summary>
    /// 干员识别数据的来源（local 或 yituliu），决定导出时是否包含专精/模组字段
    /// </summary>
    private string _operBoxDataSource = "local";

    /// <summary>
    /// 每次传进来的都是完整数据, 临时缓存去重
    /// </summary>
    private HashSet<string> _tempOperHaveSet = [];

    /// <summary>
    /// 已拥有干员的名字集合，未拥有列表判定用：升变形态同名不同 ID，按名字等价不依赖硬编码升变表
    /// </summary>
    private HashSet<string> _tempOperHaveNames = [];

    private readonly HashSet<int> _pendingOperBoxRecognitionResetTaskIds = [];

    public void MarkOperBoxRecognitionDataForReset(int taskId)
    {
        if (taskId > 0)
        {
            _pendingOperBoxRecognitionResetTaskIds.Add(taskId);
        }
    }

    private void ClearOperBoxRecognitionData()
    {
        OperBoxSelectedIndex = 1;
        _operBoxPotential = null;
        _tempOperHaveSet = [];
        _tempOperHaveNames = [];
        OperBoxHaveList = [];
        OperBoxNotHaveList = [];
        LastOperBoxSyncTime = null;
    }

    /// <summary>
    /// 解析干员识别结果
    /// </summary>
    /// <param name="details">新增的干员数据</param>
    /// <param name="updateSyncTime">是否更新同步时间（从 Core 获取新数据时为 true，从本地加载时为 false）</param>
    /// <param name="taskId">传入对应的任务 ID 以便在收到回调后重置识别状态</param>
    /// <returns>是否成功</returns>
    public bool OperBoxParse(JObject? details, bool updateSyncTime = true, int taskId = 0)
    {
        if (details == null)
        {
            return false;
        }

        if (_pendingOperBoxRecognitionResetTaskIds.Remove(taskId))
        {
            ResetOperBoxRecognitionState();
        }

        _operBoxDataSource = details["source"]?.ToString() == "yituliu" ? "yituliu" : "local";

        // 阿米娅这类升变干员在 battle_data 里每个形态一条记录（基础/近卫/医疗……）。原始 ID 直接保留：
        // 一图流数据含全部形态条目，拥有列表与落盘都如实展示/保存（预匹配按形态 ID 精确对位）。
        // 未拥有判定按名字等价——升变形态同名不同 ID，且新的升变形态 ID 无法及时进
        // DataHelper 的硬编码升变表，按 ID 归一化判定会在表滞后时把已拥有的基础形态当成未拥有
        var ownOpers = (details["own_opers"] as JArray)?.ToObject<List<OperBoxData.OperData>>()?
            .Where(o => !string.IsNullOrEmpty(o.Id))
            .ToList();
        if (ownOpers is null)
        {
            return false;
        }

        var operators = DataHelper.Operators;

        // 若外部在未清空列表的情况下再次进入解析，补齐去重集合以避免向 OperBoxHaveList 追加重复 ID
        if (_tempOperHaveSet.Count == 0 && OperBoxHaveList.Count > 0)
        {
            foreach (var existing in OperBoxHaveList)
            {
                _tempOperHaveSet.Add(existing.Id);
                operators.TryGetValue(existing.Id, out var existingInfo);
                _tempOperHaveNames.Add(existingInfo?.Name ?? existing.Name);
            }
        }

        foreach (var oper in ownOpers)
        {
            operators.TryGetValue(oper.Id, out var operInfo);
            var name = DataHelper.GetLocalizedCharacterName(operInfo) ?? "???";
            if (_tempOperHaveSet.Add(oper.Id))
            {
                OperBoxHaveList.Add(new Operator(oper.Id, name, oper.Rarity, oper.Elite, oper.Level, oper.Potential,
                    oper.FavorPercent, oper.MainSkillLevel, oper.Skills, oper.Equips));
                if (oper.Id == "char_485_pallas")
                {
                    AchievementTrackerHelper.Instance.Unlock(AchievementIds.WarehouseKeeper);
                }
            }

            // 判定集合与下方 Contains 的 oper.Name 同用基准名；展示名跟随干员名语言设置，两者语言不同时不相等
            _tempOperHaveNames.Add(operInfo?.Name ?? name);
        }

        bool done = (bool)(details["done"] ?? false);
        if (!done)
        {
            return true;
        }

        ObservableCollection<Operator> notHaveList = [];
        foreach (var (id, oper) in operators)
        {
            // 未拥有判定走名字集合（见上方注释）；升变形态条目额外跳过，避免未拥有时每个形态各冒一条
            if (!_tempOperHaveNames.Contains(oper.Name!) && !DataHelper.IsPromotedOperId(id) && DataHelper.IsCharacterAvailableInClient(oper, SettingsViewModel.GameSettings.ClientType.ToCustomString()))
            {
                var name = DataHelper.GetLocalizedCharacterName(oper) ?? "???";
                notHaveList.Add(new Operator(id, name, oper.Rarity, owned: false));
            }
        }

        OperBoxHaveList = SortOperBoxList(OperBoxHaveList);
        OperBoxNotHaveList = SortOperBoxList(notHaveList);
        ScheduleOperBoxAvatarWarmUp();

        if (OperBoxNotHaveList.Count > 0)
        {
            OperBoxSelectedIndex = 0;
        }

        if (updateSyncTime)
        {
            AchievementTrackerHelper.Instance.CheckResyncAfterDays(LastOperBoxSyncTime?.UtcDateTime, 7, AchievementIds.ResumeRecord);
            LastOperBoxSyncTime = DateTimeOffset.UtcNow;
        }
        else
        {
            var syncTimeStr = details["syncTime"]?.ToString(Formatting.None)?.Trim('"');
            if (!string.IsNullOrEmpty(syncTimeStr) && DateTimeOffset.TryParse(syncTimeStr, null, DateTimeStyles.AssumeUniversal, out var lastOperBoxSyncTime))
            {
                LastOperBoxSyncTime = lastOperBoxSyncTime;
            }
        }

        SetOperBoxInfo(OperBoxInfoKind.Completed);
        SaveOperBoxDetails(ownOpers, _operBoxDataSource);
        _tempOperHaveSet = [];
        _tempOperHaveNames = [];
        return true;
    }

    /// <summary>
    /// 重置干员识别状态。
    /// </summary>
    public void ResetOperBoxRecognitionState()
    {
        ClearOperBoxRecognitionData();
        LastOperBoxSyncTime = null;
    }

    /// <summary>
    /// 追加或启动干员识别任务。
    /// </summary>
    /// <param name="startImmediately">是否立刻启动。</param>
    /// <returns>是否成功。</returns>
    public bool StartOperBoxRecognitionTask(bool startImmediately = true)
    {
        bool ret = Instances.AsstProxy.AsstStartOperBox(startImmediately);
        if (ret && startImmediately)
        {
            SetOperBoxInfo(OperBoxInfoKind.Identifying);
        }

        return ret;
    }

    /// <summary>
    /// 从一图流 OpenAPI 拉取的结果，供各入口（工具箱拉取、设置页验证、Copilot 同步）统一映射提示。
    /// </summary>
    public enum YituliuFetchResult
    {
        /// <summary>拉取成功且已落盘。</summary>
        Success,

        /// <summary>一图流 OpenAPI token 为空。</summary>
        TokenEmpty,

        /// <summary>token 有效但只有写入权限，无法读取。</summary>
        WriteOnly,

        /// <summary>token 无效或已失效。</summary>
        Invalid,

        /// <summary>网络请求失败。</summary>
        NetworkError,

        /// <summary>账号未绑定或未导入练度，接口返回空列表。</summary>
        NoData,
    }

    /// <summary>
    /// 从一图流 OpenAPI 拉取干员练度数据并落盘，不附带任何 UI 反馈，供工具箱拉取、设置页验证、Copilot 同步按钮共用。
    /// 拉取失败不回退 core 本地识别：开关开着是用户显式选择，静默回退会突然要求连接模拟器，无人值守队列下不可预期。
    /// 账号未绑定或未导入练度返回 <see cref="YituliuFetchResult.NoData"/> 并保留旧落盘数据，不覆盖。
    /// </summary>
    /// <returns>拉取结果与干员数量（仅 Success 时有意义）。</returns>
    public async Task<(YituliuFetchResult Result, int OperatorCount)> FetchAndSaveYituliuOperBoxAsync()
    {
        var token = SettingsViewModel.ThirdPartyServiceSettings.YituliuOpenApiToken.Trim();
        if (string.IsNullOrEmpty(token))
        {
            return (YituliuFetchResult.TokenEmpty, 0);
        }

        try
        {
            var (result, data) = await YituliuApiService.GetOperatorInfoAsync(token);
            if (result != YituliuApiService.TokenValidationResult.Valid || data is null)
            {
                return (ToFetchResult(result), 0);
            }

            var details = ConvertYituliuDataToDetails(data);
            if ((details["own_opers"] as JArray) is not { Count: > 0 } ownOpers)
            {
                // 账号未绑定或未导入练度时接口返回空列表（本地资源过旧跳过全部干员时同样为空），此时保留本地数据，不落盘覆盖
                return (YituliuFetchResult.NoData, 0);
            }

            // 拉取成功后才清空内存中的旧识别数据与同步时间，失败时原样保留
            ResetOperBoxRecognitionState();
            var parsed = OperBoxParse(details, updateSyncTime: true);
            return parsed ? (YituliuFetchResult.Success, ownOpers.Count) : (YituliuFetchResult.NetworkError, 0);
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to load operator box from yituliu open-api");
            return (YituliuFetchResult.NetworkError, 0);
        }
    }

    private static YituliuFetchResult ToFetchResult(YituliuApiService.TokenValidationResult result)
    {
        return result switch {
            YituliuApiService.TokenValidationResult.WriteOnly => YituliuFetchResult.WriteOnly,
            YituliuApiService.TokenValidationResult.Invalid => YituliuFetchResult.Invalid,
            _ => YituliuFetchResult.NetworkError,
        };
    }

    /// <summary>
    /// 从一图流 OpenAPI 拉取干员练度数据并按识别结果填充，不依赖模拟器连接。运行状态（Idle）由调用方负责收尾。
    /// </summary>
    /// <returns>是否成功。</returns>
    public async Task<bool> StartOperBoxFromYituliuApiAsync()
    {
        SetOperBoxInfo(OperBoxInfoKind.FetchingFromYituliu);

        var (result, _) = await FetchAndSaveYituliuOperBoxAsync();
        if (result == YituliuFetchResult.Success)
        {
            return true;
        }

        SetCustomOperBoxInfo(result switch {
            YituliuFetchResult.TokenEmpty => LocalizationHelper.GetString("Settings.ThirdParty.Yituliu.TokenEmpty"),
            YituliuFetchResult.WriteOnly => LocalizationHelper.GetStringFormat("OperBox.YituliuFetchFailed", LocalizationHelper.GetString("Settings.ThirdParty.Yituliu.TokenWriteOnly")),
            YituliuFetchResult.Invalid => LocalizationHelper.GetStringFormat("OperBox.YituliuFetchFailed", LocalizationHelper.GetString("Settings.ThirdParty.Yituliu.TokenInvalid")),
            YituliuFetchResult.NoData => LocalizationHelper.GetString("OperBox.YituliuNoOperBoxData"),
            _ => LocalizationHelper.GetString("Settings.ThirdParty.Yituliu.TokenNetworkError"),
        });
        Instances.TaskQueueViewModel.AddLog(OperBoxInfo, UiLogColor.Error);
        return false;
    }

    /// <summary>
    /// 将一图流 OpenAPI 返回的干员数据转换为 <see cref="OperBoxParse"/> 的输入格式，
    /// 用本地干员表补全名称与星级，无法识别的干员（通常是本地资源过旧）跳过并记日志。
    /// </summary>
    /// <param name="data">一图流干员数据</param>
    /// <returns>识别结果 details</returns>
    private static JObject ConvertYituliuDataToDetails(List<YituliuApiService.OperatorInfo> data)
    {
        var ownOpers = new JArray();
        var operators = DataHelper.Operators;
        foreach (var oper in data)
        {
            if (!operators.TryGetValue(oper.Id, out var charInfo))
            {
                _logger.Information("Skipped unknown operator from yituliu open-api: {Id}", oper.Id);
                continue;
            }

            var entry = new JObject {
                ["id"] = oper.Id,
                ["name"] = DataHelper.GetLocalizedCharacterName(charInfo) ?? "???",
                ["own"] = true,
                ["elite"] = oper.EvolvePhase,
                ["level"] = oper.Level,
                ["potential"] = oper.PotentialRank,
                ["favorPercent"] = oper.FavorPercent,
                ["mainSkillLevel"] = oper.MainSkillLevel,
                ["rarity"] = charInfo.Rarity,
            };
            if (oper.Skills is not null)
            {
                entry["skills"] = JArray.FromObject(oper.Skills);
            }

            if (oper.Equips is not null)
            {
                entry["equips"] = JArray.FromObject(oper.Equips);
            }

            ownOpers.Add(entry);
        }

        return new JObject {
            ["done"] = true,
            ["own_opers"] = ownOpers,
            ["source"] = "yituliu",
        };
    }

    /// <summary>
    /// 开始识别干员，按设置分派到一图流 OpenAPI 拉取或 core 本地识别。
    /// UI 绑定的方法
    /// </summary>
    /// <returns>Task</returns>
    [UsedImplicitly]
    public async Task StartOperBox()
    {
        // 只拦 Core 本地识别分支；一图流 API 拉取不发 Core 任务，不受限
        var useYituliuApi = SettingsViewModel.ThirdPartyServiceSettings.EnableOperBoxYituliuApi;
        if (!useYituliuApi && Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            SetCustomOperBoxInfo(reason);
            return;
        }

        _runningState.BeginRun(RunOwner.Toolbox);
        if (useYituliuApi)
        {
            await StartOperBoxFromYituliuApiAsync();
            _runningState.SetIdle(true);
        }
        else
        {
            await StartOperBoxFromCoreAsync();
        }
    }

    /// <summary>
    /// 连接模拟器并开始 core 本地识别。点击即清空旧识别数据；
    /// 运行状态只在连接失败时于此复位，识别完成由 core 回调收尾。
    /// </summary>
    /// <returns>Task</returns>
    private async Task StartOperBoxFromCoreAsync()
    {
        ResetOperBoxRecognitionState();
        string errMsg = string.Empty;
        SetOperBoxInfo(OperBoxInfoKind.Connecting);
        bool caught = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        if (!caught)
        {
            SetCustomOperBoxInfo(errMsg);
            _runningState.SetIdle(true);
            return;
        }

        StartOperBoxRecognitionTask();
    }

    /// <summary>
    /// Gets or sets a value indicating whether 干员识别卡片以干员头像为底板展示（重启后保留）。
    /// </summary>
    public bool OperBoxAvatarMode
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.OperBox.OperBoxAvatarMode = value;
            RefreshOperBoxHaveRows();
            RefreshOperBoxNotHaveRows();
        }
    } = ConfigFactory.CurrentConfig.Toolbox.OperBox.OperBoxAvatarMode;

    /// <summary>
    /// Gets 干员识别导出格式选项，文案随语言热切换自动刷新。
    /// </summary>
    public LocalizedObservableList<OperBoxExportFormat> OperBoxExportOptionList { get; } = new(
        (OperBoxExportFormat.Clipboard, "OperBox.Export.Clipboard"),
        (OperBoxExportFormat.Json, "OperBox.Export.Json"),
        (OperBoxExportFormat.Markdown, "Depot.Export.Markdown"),
        (OperBoxExportFormat.Csv, "Depot.Export.Csv"));

    public OperBoxExportFormat SelectedOperBoxExportValue
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.OperBox.OperBoxExportFormat = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.OperBox.OperBoxExportFormat;

    // UI 绑定的方法
    [UsedImplicitly]
    public void ExportOperBox()
    {
        switch (SelectedOperBoxExportValue)
        {
            case OperBoxExportFormat.Clipboard: ExportOperBoxToClipboard(); break;
            case OperBoxExportFormat.Json: ExportOperBoxToJson(); break;
            case OperBoxExportFormat.Markdown: ExportOperBoxToMarkdown(); break;
            case OperBoxExportFormat.Csv: ExportOperBoxToCsv(); break;
        }
    }

    private List<OperBoxData.OperData> BuildOperBoxExportList()
    {
        if (OperBoxHaveList.Count == 0)
        {
            return [];
        }

        var exportList = new List<OperBoxData.OperData>();
        Dictionary<string, Operator> userOperMap = new(OperBoxHaveList.Count);
        foreach (var op in OperBoxHaveList)
        {
            userOperMap[op.Id] = op;
        }

        var operators = DataHelper.Operators;

        // 同名归一用基准中文名（Id 反查）：条目展示名跟随干员名语言设置，外文名下与全表 operInfo.Name 永不相等
        var ownedNames = OperBoxHaveList
            .Select(op => operators.TryGetValue(op.Id, out var info) ? info.Name : null)
            .OfType<string>()
            .ToHashSet();

        foreach (var (operId, operInfo) in operators)
        {
            if (!DataHelper.IsCharacterAvailableInClient(operInfo, SettingsViewModel.GameSettings.ClientType.ToCustomString()))
            {
                continue;
            }

            var operName = DataHelper.GetLocalizedCharacterName(operInfo) ?? "???";
            if (userOperMap.TryGetValue(operId, out var value))
            {
                exportList.Add(new OperBoxData.OperData() {
                    Id = value.Id,
                    Name = value.Name,
                    Rarity = value.Rarity,
                    Elite = value.Elite,
                    Level = value.Level,
                    Potential = value.Potential,
                    Own = true,
                    FavorPercent = value.FavorPercent,
                    MainSkillLevel = value.MainSkillLevel,
                    Skills = value.Skills,
                    Equips = value.Equips,
                });
            }
            else if (ownedNames.Contains(operInfo.Name!))
            {
                // 升变等同名形态条目已被拥有的形态覆盖（本地识别只含当前形态），不导出为未拥有，与列表显示同构
                continue;
            }
            else
            {
                exportList.Add(new OperBoxData.OperData() {
                    Id = operId,
                    Name = operName,
                    Rarity = operInfo.Rarity,
                    Own = false,
                });
            }
        }

        return exportList;
    }

    private void ExportOperBoxToClipboard()
    {
        var exportList = BuildOperBoxExportList();
        if (exportList.Count == 0)
        {
            return;
        }

        Clipboard.Clear();
        Clipboard.SetDataObject(JsonConvert.SerializeObject(exportList, Formatting.Indented));
        GrowlHelper.Info(LocalizationHelper.GetString("Recognition.CopiedToClipboard"));
        AchievementTrackerHelper.Instance.Unlock(AchievementIds.OperatorRoster);
    }

    private void ExportOperBoxToFile(Func<IReadOnlyList<OperBoxData.OperData>, string> contentBuilder, string filter, string defaultExt, string defaultFileName)
    {
        var exportList = BuildOperBoxExportList();
        if (exportList.Count == 0)
        {
            return;
        }

        var content = contentBuilder(exportList);

        var dialog = new Microsoft.Win32.SaveFileDialog {
            Filter = filter,
            DefaultExt = defaultExt,
            FileName = defaultFileName,
        };

        if (dialog.ShowDialog() != true)
        {
            return;
        }

        File.WriteAllText(dialog.FileName, content, new UTF8Encoding(true));
        GrowlHelper.Info(LocalizationHelper.GetString("Recognition.ExportedToFile"));
        AchievementTrackerHelper.Instance.Unlock(AchievementIds.OperatorRoster);
    }

    private void ExportOperBoxToJson()
    {
        ExportOperBoxToFile(
            list => JsonConvert.SerializeObject(list, Formatting.Indented),
            "JSON files (*.json)|*.json|All files (*.*)|*.*",
            ".json",
            "Arknights_OperBox_Export.json");
    }

    private void ExportOperBoxToMarkdown()
    {
        ExportOperBoxToFile(
            list => string.Join(Environment.NewLine, BuildOperBoxMarkdownExportLines(list, _operBoxDataSource == "yituliu")),
            "Markdown files (*.md)|*.md|All files (*.*)|*.*",
            ".md",
            "Arknights_OperBox_Export.md");
    }

    private void ExportOperBoxToCsv()
    {
        ExportOperBoxToFile(
            list => string.Join(Environment.NewLine, BuildOperBoxCsvExportLines(list, _operBoxDataSource == "yituliu")),
            "CSV files (*.csv)|*.csv|All files (*.*)|*.*",
            ".csv",
            "Arknights_OperBox_Export.csv");
    }

    private static IEnumerable<string> BuildOperBoxMarkdownExportLines(IReadOnlyList<OperBoxData.OperData> items, bool includeYituliuFields)
    {
        var nameHeader = LocalizationHelper.GetString("OperBox.Export.Header.Name");
        var idHeader = LocalizationHelper.GetString("OperBox.Export.Header.Id");
        var rarityHeader = LocalizationHelper.GetString("OperBox.Export.Header.Rarity");
        var eliteHeader = LocalizationHelper.GetString("OperBox.Export.Header.Elite");
        var levelHeader = LocalizationHelper.GetString("OperBox.Export.Header.Level");
        var ownHeader = LocalizationHelper.GetString("OperBox.Export.Header.Own");
        var potentialHeader = LocalizationHelper.GetString("OperBox.Export.Header.Potential");
        var yes = LocalizationHelper.GetString("OperBox.Export.Yes");
        var no = LocalizationHelper.GetString("OperBox.Export.No");

        var mainSkillHeader = LocalizationHelper.GetString("OperBox.Export.Header.MainSkillLevel");
        var skillsHeader = LocalizationHelper.GetString("OperBox.Export.Header.Skills");
        var equipsHeader = LocalizationHelper.GetString("OperBox.Export.Header.Equips");

        yield return includeYituliuFields
            ? $"| {nameHeader} | {idHeader} | {rarityHeader} | {eliteHeader} | {levelHeader} | {ownHeader} | {potentialHeader} | {mainSkillHeader} | {skillsHeader} | {equipsHeader} |"
            : $"| {nameHeader} | {idHeader} | {rarityHeader} | {eliteHeader} | {levelHeader} | {ownHeader} | {potentialHeader} |";
        yield return includeYituliuFields
            ? "| :-- | :-- | :-- | :-- | :-- | :-- | :-- | :-- | :-- | :-- |"
            : "| :-- | :-- | :-- | :-- | :-- | :-- | :-- |";
        foreach (var item in items)
        {
            var baseColumns = $"| {item.Name} | {item.Id} | {item.Rarity} | {item.Elite} | {item.Level} | {(item.Own ? yes : no)} | {item.Potential} |";
            yield return includeYituliuFields ? baseColumns + $" {FormatMainSkillColumn(item)} | {FormatSkillsColumn(item)} | {FormatEquipsColumn(item)} |" : baseColumns;
        }
    }

    /// <summary>
    /// 主技能等级列（1~7），无该数据的干员为空。
    /// </summary>
    private static string FormatMainSkillColumn(OperBoxData.OperData item)
    {
        return item.MainSkillLevel?.ToString() ?? string.Empty;
    }

    /// <summary>
    /// 技能专精列：按技能顺序拼接专精等级（如 3/3/0），无专精技能为空。
    /// </summary>
    private static string FormatSkillsColumn(OperBoxData.OperData item)
    {
        return item.Skills is { Count: > 0 } ? string.Join("/", item.Skills.Select(s => s.Level)) : string.Empty;
    }

    /// <summary>
    /// 模组列：分支字母加等级（如 X3 Y1），过滤等级为 0 的占位条目。
    /// </summary>
    private static string FormatEquipsColumn(OperBoxData.OperData item)
    {
        return item.Equips is { Count: > 0 }
            ? string.Join(" ", item.Equips.Where(e => e.Level > 0).Select(e => $"{e.Type}{e.Level}"))
            : string.Empty;
    }

    private static IEnumerable<string> BuildOperBoxCsvExportLines(IReadOnlyList<OperBoxData.OperData> items, bool includeYituliuFields)
    {
        var nameHeader = LocalizationHelper.GetString("OperBox.Export.Header.Name");
        var idHeader = LocalizationHelper.GetString("OperBox.Export.Header.Id");
        var rarityHeader = LocalizationHelper.GetString("OperBox.Export.Header.Rarity");
        var eliteHeader = LocalizationHelper.GetString("OperBox.Export.Header.Elite");
        var levelHeader = LocalizationHelper.GetString("OperBox.Export.Header.Level");
        var ownHeader = LocalizationHelper.GetString("OperBox.Export.Header.Own");
        var potentialHeader = LocalizationHelper.GetString("OperBox.Export.Header.Potential");
        var yes = LocalizationHelper.GetString("OperBox.Export.Yes");
        var no = LocalizationHelper.GetString("OperBox.Export.No");

        var mainSkillHeader = LocalizationHelper.GetString("OperBox.Export.Header.MainSkillLevel");
        var skillsHeader = LocalizationHelper.GetString("OperBox.Export.Header.Skills");
        var equipsHeader = LocalizationHelper.GetString("OperBox.Export.Header.Equips");

        yield return includeYituliuFields
            ? $"{nameHeader},{idHeader},{rarityHeader},{eliteHeader},{levelHeader},{ownHeader},{potentialHeader},{mainSkillHeader},{skillsHeader},{equipsHeader}"
            : $"{nameHeader},{idHeader},{rarityHeader},{eliteHeader},{levelHeader},{ownHeader},{potentialHeader}";
        foreach (var item in items)
        {
            var name = item.Name ?? string.Empty;
            if (name.Contains(',') || name.Contains('"') || name.Contains('\n'))
            {
                name = "\"" + name.Replace("\"", "\"\"") + "\"";
            }

            var baseColumns = $"{name},{item.Id},{item.Rarity},{item.Elite},{item.Level},{(item.Own ? yes : no)},{item.Potential}";
            yield return includeYituliuFields ? baseColumns + $",{FormatMainSkillColumn(item)},{FormatSkillsColumn(item)},{FormatEquipsColumn(item)}" : baseColumns;
        }
    }

    #endregion OperBox

    #region Gacha

    private string _gachaInfo = LocalizationHelper.GetString("Gacha.Init.Tip");

    public string GachaInfo
    {
        get => _gachaInfo;
        set => SetAndNotify(ref _gachaInfo, value);
    }

    // UI 绑定的方法
    public async Task GachaOnce()
    {
        await StartGacha();
    }

    // UI 绑定的方法
    public async Task GachaTenTimes()
    {
        await StartGacha(false);
    }

    private bool _isGachaInProgress;

    public bool IsGachaInProgress
    {
        get => _isGachaInProgress;
        set {
            if (!SetAndNotify(ref _isGachaInProgress, value))
            {
                return;
            }

            if (!value)
            {
                _gachaTimer.Stop();
                GachaInfo = LocalizationHelper.GetString("Gacha.Init.Tip");
            }
        }
    }

    public async Task StartGacha(bool once = true)
    {
        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            GachaInfo = reason;
            return;
        }

        _runningState.BeginRun(RunOwner.Toolbox);

        string errMsg = string.Empty;
        GachaInfo = LocalizationHelper.GetString("Connection.Connecting");
        bool caught = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg) && Instances.AsstProxy.AsstStartGacha(once));
        if (!caught)
        {
            GachaInfo = errMsg;
            _runningState.SetIdle(true);
            return;
        }

        _gachaTimer.Interval = TimeSpan.FromSeconds(5);
        _gachaTimer.Start();

        RefreshGachaTip(null, null);
        IsGachaInProgress = true;
        _ = Peep();
    }

    private void RefreshGachaTip(object? sender, EventArgs? e)
    {
        var rd = new Random();
        GachaInfo = LocalizationHelper.GetString($"Gacha.Tip{rd.Next(1, 18)}");
    }

    // DO NOT CHANGE
    // 请勿更改
    // 請勿更改
    // このコードを変更しないでください
    // 변경하지 마십시오
    private bool _gachaShowDisclaimer = true;

    public bool GachaShowDisclaimer
    {
        get => _gachaShowDisclaimer;
        set {
            SetAndNotify(ref _gachaShowDisclaimer, value);
        }
    }

    public bool GachaShowDisclaimerNoMore
    {
        get; set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.Gacha.GachaShowDisclaimerNoMore = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Gacha.GachaShowDisclaimerNoMore;

    // UI 绑定的方法
    [UsedImplicitly]
    public void GachaAgreeDisclaimer()
    {
        var result = MessageBoxHelper.Show(
            LocalizationHelper.GetString("Gacha.Warning"),
            LocalizationHelper.GetString("Common.Warning"),
            MessageBoxButton.OKCancel,
            MessageBoxImage.Warning,
            ok: LocalizationHelper.GetString("Common.Confirm"),
            cancel: LocalizationHelper.GetString("Common.Cancel"),
            iconBrushKey: "DangerBrush",
            defaultResult: MessageBoxResult.Cancel);
        if (result != MessageBoxResult.OK)
        {
            return;
        }

        AchievementTrackerHelper.Instance.Unlock(AchievementIds.RealGacha);

        GachaShowDisclaimer = false;
    }

    #endregion Gacha

    #region Peep

    private bool _peeping;

    public bool Peeping
    {
        get => _peeping;
        set {
            if (!SetAndNotify(ref _peeping, value))
            {
                return;
            }

            if (!value)
            {
                _peepImageTimer.Stop();
            }
        }
    }

    private bool _isPeepInProgress;

    /// <summary>
    /// Gets or sets a value indicating whether由 Peep 方法启动的 Peep
    /// </summary>
    public bool IsPeepInProgress
    {
        get => _isPeepInProgress;
        set {
            if (!SetAndNotify(ref _isPeepInProgress, value))
            {
                return;
            }

            if (!value)
            {
                _peepImageTimer.Stop();
            }
        }
    }

    private WriteableBitmap? _peepImage;

    public WriteableBitmap? PeepImage
    {
        get => _peepImage;
        set => SetAndNotify(ref _peepImage, value);
    }

    private double _peepScreenFpf;

    public double PeepScreenFpf
    {
        get => _peepScreenFpf;
        set => SetAndNotify(ref _peepScreenFpf, value);
    }

    public int PeepTargetFps
    {
        get; set {
            value = value switch {
                > 600 => 600,
                < 1 => 1,
                _ => value,
            };

            SetAndNotify(ref field, value);
            _peepImageTimer.Interval = 1000d / field;
            ConfigFactory.CurrentConfig.Toolbox.Peep.PeepTargetFps = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.Peep.PeepTargetFps;

    private DateTime _lastFpsUpdateTime = DateTime.MinValue;
    private int _frameCount;

    private readonly Timer _peepImageTimer = new();
    private readonly DispatcherTimer _gachaTimer = new() { Interval = TimeSpan.FromSeconds(5) };

    private int _peepImageCount;
    private int _peepImageNewestCount;

    private static int _peepImageSemaphoreCurrentCount = 2;
    private const int PeepImageSemaphoreMaxCount = 5;
    private static int _peepImageSemaphoreFailCount = 0;
    private static readonly SemaphoreSlim _peepImageSemaphore = new(_peepImageSemaphoreCurrentCount, PeepImageSemaphoreMaxCount);

    private async void PeepImageTimerElapsed(object? sender, EventArgs? e)
    {
        try
        {
            await RefreshPeepImageAsync();
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "PeepImageTimerElapsed failed");
        }
    }

    private readonly WriteableBitmap?[] _peepImageCache = new WriteableBitmap?[PeepImageSemaphoreMaxCount];

    private async Task RefreshPeepImageAsync()
    {
        if (!await _peepImageSemaphore.WaitAsync(0))
        {
            // 一秒内连续三次未能获取信号量，降低 FPS
            if (++_peepImageSemaphoreFailCount < 3)
            {
                return;
            }

            _peepImageSemaphoreFailCount = 0;

            if (_peepImageSemaphoreCurrentCount < PeepImageSemaphoreMaxCount)
            {
                _peepImageSemaphoreCurrentCount++;
                _peepImageSemaphore.Release();
                _logger.Information("Screenshot Semaphore Full, increase semaphore count to {PeepImageSemaphoreCurrentCount}", _peepImageSemaphoreCurrentCount);
                return;
            }

            _logger.Warning("Screenshot Semaphore Full, Reduce Target FPS count to {PeepTargetFps}", --PeepTargetFps);
            _ = Execute.OnUIThreadAsync(() => {
                Growl.Clear();
                GrowlHelper.Warning(LocalizationHelper.GetStringFormat("Gacha.Peep.ScreenshotTooLong", PeepTargetFps));
            });
            return;
        }

        try
        {
            var count = Interlocked.Increment(ref _peepImageCount);
            var index = count % _peepImageCache.Length;
            var frameData = await Instances.AsstProxy.AsstGetImageBgrDataAsync(forceScreencap: true);
            if (frameData is null || frameData.Length == 0)
            {
                _logger.Warning("Peep image data is null or empty.");
                return;
            }

            // 若不满足条件，提前释放 frameData 避免内存泄露
            if (!Peeping || count <= _peepImageNewestCount)
            {
                _logger.Debug("Peep image count {Count} is not the newest, skip updating image.", count);
                ArrayPool<byte>.Shared.Return(frameData);
                return;
            }

            await Execute.OnUIThreadAsync(() => {
                _peepImageCache[index] = AsstProxy.WriteBgrToBitmap(frameData, _peepImageCache[index]);
            });

            PeepImage = _peepImageCache[index];
            ArrayPool<byte>.Shared.Return(frameData);
            Interlocked.Exchange(ref _peepImageNewestCount, count);

            var now = DateTime.Now;
            Interlocked.Increment(ref _frameCount);
            var totalSeconds = (now - _lastFpsUpdateTime).TotalSeconds;
            if (totalSeconds < 1)
            {
                return;
            }

            var frameCount = Interlocked.Exchange(ref _frameCount, 0);
            _lastFpsUpdateTime = now;
            PeepScreenFpf = frameCount / totalSeconds;
            _peepImageSemaphoreFailCount = 0;
        }
        finally
        {
            _peepImageSemaphore.Release();
        }
    }

    private bool _isPeepTransitioning;

    public bool IsPeepTransitioning
    {
        get => _isPeepTransitioning;
        set => SetAndNotify(ref _isPeepTransitioning, value);
    }

    /// <summary>
    /// 获取或停止获取实时截图，在抽卡时额外停止抽卡
    /// </summary>
    /// <returns>Task</returns>
    public async Task Peep()
    {
        if (IsPeepTransitioning)
        {
            return;
        }

        if (!Peeping && Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            GachaInfo = reason;
            return;
        }

        IsPeepTransitioning = true;

        try
        {
            // 正在 Peep 时，点击按钮停止 Peep
            if (Peeping)
            {
                Peeping = false;
                _peepImageTimer.Stop();
                Array.Fill(_peepImageCache, null);

                // 由 Peep() 方法启动的 Peep 也需要停止，Block 不会自动停止
                if (IsGachaInProgress || IsPeepInProgress)
                {
                    await Instances.TaskQueueViewModel.Stop();
                    Instances.TaskQueueViewModel.SetStopped();
                }

                IsPeepInProgress = false;
                IsGachaInProgress = false;
                return;
            }

            // 点击按钮开始 Peep
            Peeping = true;

            AchievementTrackerHelper.Instance.Unlock(AchievementIds.PeekScreen);

            // 如果没任务在运行，需要先连接，并标记是由 Peep() 方法启动的 Peep
            if (_runningState.GetIdle())
            {
                _runningState.BeginRun(RunOwner.Toolbox);
                string errMsg = string.Empty;
                bool caught = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
                if (!caught)
                {
                    Peeping = false;
                    GachaInfo = errMsg;
                    _runningState.SetIdle(true);
                    return;
                }

                IsPeepInProgress = true;
            }

            PeepScreenFpf = 0;
            _peepImageCount = 0;
            _peepImageNewestCount = 0;
            _peepImageTimer.Start();
        }
        finally
        {
            IsPeepTransitioning = false;
        }
    }

    #endregion

    #region MiniGame

    public class MiniGameCategoryItem : PropertyChangedBase
    {
        public string Display { get; set; } = string.Empty;

        public string Value { get; set; } = string.Empty;

        public string Category { get; set; } = string.Empty;

        public bool IsSecretFront => Value == "MiniGame@SecretFront";

        public bool IsPixelPaint => Value is "MiniGame@PixelPaint" or "MiniGame@PixelPaint@Begin";

        public bool IsAutoRaisePotential => Value == "MiniGame@AutoRaisePotential@Begin";

        public bool IsMaterialSynthesis => Value == "MiniGame@MaterialSynthesis@Begin";

        public bool IsEventShop => Value == "SS@Store@Begin";

        public bool IsYellowTicketStore => Value == "YellowTicket@Store@Begin";

        public bool IsReclamation => Value == "Reclamation";

        public bool IsStrongholdProtocol => Value == "StrongholdProtocol@Farm@Begin";
    }

    public static string MaterialSynthesisVideoPath => Path.Combine(PathsHelper.BaseDir, "Res", "Video", "MaterialSynthesis.mp4");

    public ObservableCollection<MiniGameCategoryItem> MiniGameCategoryItems { get; } = [];

    private MiniGameCategoryItem? _selectedMiniGameItem;

    public MiniGameCategoryItem? SelectedMiniGameItem
    {
        get => _selectedMiniGameItem;
        set {
            if (!SetAndNotify(ref _selectedMiniGameItem, value) || value == null)
            {
                return;
            }

            MiniGameTaskName = value.Value;
        }
    }

    /// <summary>
    /// Gets the index of the selected mini game in the list.
    /// </summary>
    // 注：MiniGameCategoryItems 在 UpdateMiniGameTaskList 中会 Clear+重建，若此刻未选中项已不在列表，
    // IndexOf 返回 -1（随后由 setter 重新对齐）；
    [PropertyDependsOn(nameof(SelectedMiniGameItem))]
    public int SelectedMiniGameIndex => SelectedMiniGameItem is { } selected
        ? MiniGameCategoryItems.IndexOf(selected)
        : -1;

    public bool IsPixelPaintSelected => SelectedMiniGameItem?.IsPixelPaint == true;

    public bool IsAutoRaisePotentialSelected => SelectedMiniGameItem?.IsAutoRaisePotential == true;

    public bool IsReclamationSelected => SelectedMiniGameItem?.IsReclamation == true;

    public static void UpdateMiniGameTaskList()
    {
        var categorizedItems = Instances.StageManager.MiniGameEntries
            .Select(t => {
                var isCurrentEvent = t.UtcStartTime != DateTime.MinValue || t.UtcExpireTime != DateTime.MinValue;
                var defaultCategoryKey = isCurrentEvent ? "Toolbox.MiniGame.Category.CurrentEvent" : "Toolbox.MiniGame.Category.Permanent";
                var category = !string.IsNullOrEmpty(t.CategoryKey)
                    && LocalizationHelper.TryGetString(t.CategoryKey, out var localizedCategory)
                    ? localizedCategory
                    : t.Category;
                if (string.IsNullOrEmpty(category))
                {
                    category = LocalizationHelper.GetString(defaultCategoryKey);
                }

                return new MiniGameCategoryItem {
                    Display = string.IsNullOrEmpty(t.DisplayKey)
                        ? t.Display
                        : (LocalizationHelper.TryGetString(t.DisplayKey, out var loc) ? loc : t.Display),
                    Value = t.Value,
                    Category = category,
                };
            })
            .ToList();

        Execute.OnUIThread(() => {
            var toolbox = Instances.ToolboxViewModel;
            if (toolbox == null)
            {
                return;
            }

            var prevSelected = toolbox.SelectedMiniGameItem?.Value;

            toolbox.MiniGameCategoryItems.Clear();
            foreach (var item in categorizedItems)
            {
                toolbox.MiniGameCategoryItems.Add(item);
            }

            toolbox.SelectedMiniGameItem = toolbox.MiniGameCategoryItems
                .FirstOrDefault(i => i.Value == prevSelected)
                ?? toolbox.MiniGameCategoryItems.FirstOrDefault();
        });
    }

    public string MiniGameTaskName
    {
        get; set {
            SetAndNotify(ref field, value);
            MiniGameTip = GetMiniGameTip(value);
        }
    } = "SS@Store@Begin";

    public string GetMiniGameTask()
    {
        return MiniGameTaskName switch {
            "MiniGame@SecretFront" => $"{MiniGameTaskName}@Begin@Ending{SecretFrontEnding}{(string.IsNullOrEmpty(SecretFrontEvent) ? string.Empty : $"@{SecretFrontEvent}")}",
            _ => MiniGameTaskName,
        };
    }

    private string? _miniGameTip;

    public string MiniGameTip
    {
        get {
            _miniGameTip ??= GetMiniGameTip(MiniGameTaskName);
            return _miniGameTip;
        }
        set => SetAndNotify(ref _miniGameTip, value);
    }

    private string GetMiniGameTip(string name)
    {
        if (name == "StrongholdProtocol@Farm@Begin")
        {
            return GetStrongholdProtocolTip();
        }

        if (name == "YellowTicket@Store@Begin")
        {
            return GetYellowTicketStoreTip();
        }

        return GetMiniGameTipCore(name);
    }

    private string GetYellowTicketStoreTip()
    {
        List<string> tips = [];
        if (YellowTicketHeadhuntingPermit)
        {
            tips.Add(LocalizationHelper.GetString("Toolbox.MiniGame.YellowTicketStore.HeadhuntingPermit.Tip"));
        }

        if (YellowTicketModuleDataBlock)
        {
            tips.Add(LocalizationHelper.GetString("Toolbox.MiniGame.YellowTicketStore.ModuleDataBlock.Tip"));
        }

        return tips.Count > 0
            ? string.Join(Environment.NewLine + Environment.NewLine, tips)
            : LocalizationHelper.GetString("Toolbox.MiniGame.YellowTicketStore.NeedTarget");
    }

    // 卫戍协议提示按赛季区分：盟约未开放只显示未开放提示，规程刷角标与刷分各用各的操作说明，
    // PC 连接时在操作说明后追加 PC 端的设置要求
    private string GetStrongholdProtocolTip()
    {
        switch (StrongholdProtocolSeason)
        {
            case Season.Alliance:

                return LocalizationHelper.GetString("Toolbox.MiniGame.StrongholdProtocol.Alliance.Tip");

            case Season.Regulation:

                var tip = IsStrongholdProtocolBadgeMode
                    ? GetRegulationBadgeTip()
                    : LocalizationHelper.GetString("Toolbox.MiniGame.StrongholdProtocol.Regulation.Tip.Score");
                if (SettingsViewModel.ConnectSettings.IsPCConnectConfig)
                {
                    tip += Environment.NewLine + Environment.NewLine + LocalizationHelper.GetString("Toolbox.MiniGame.StrongholdProtocol.Regulation.PC.Tip");
                }

                return tip;
        }

        return string.Empty;
    }

    private static string GetRegulationBadgeTip()
    {
        // 基础文件替换整份配置。资源根目录的自定义文件仅覆盖已声明的字段，旧版姓名数组沿用基础名单。
        JArray priority = [];
        priority = ReadRegulationPriority(Path.Combine(PathsHelper.ResourceDir, "stronghold_protocol", "regulation", "purchase.json"), custom: false) ?? priority;
        priority = ReadRegulationPriority(Path.Combine(PathsHelper.ResourceDir, "purchase_custom.json"), custom: true) ?? priority;

        List<string> squad = [];
        List<string> shop = [];
        foreach (var entry in priority)
        {
            var oper = DataHelper.GetCharacterById(entry.Value<string>("id")!);
            var name = DataHelper.GetLocalizedCharacterName(oper, LocalizationHelper.CurrentCulture);
            if (string.IsNullOrWhiteSpace(name))
            {
                continue;
            }

            shop.Add(name);
            if (entry.Value<bool>("squad"))
            {
                squad.Add(name);
            }
        }

        return LocalizationHelper.GetStringFormat(
            "Toolbox.MiniGame.StrongholdProtocol.Regulation.Tip.Badge",
            squad.Count > 0 ? string.Join(" → ", squad) : "—",
            shop.Count > 0 ? string.Join(" → ", shop) : "—");
    }

    private static JArray? ReadRegulationPriority(string path, bool custom)
    {
        if (!File.Exists(path))
        {
            return null;
        }

        try
        {
            var config = JObject.Parse(File.ReadAllText(path));
            if (!config.TryGetValue("priority", out var token))
            {
                return custom ? null : [];
            }

            return token is JArray entries && entries.All(entry => entry is JObject obj
                && obj["id"]?.Type == JTokenType.String
                && obj["squad"] is null or { Type: JTokenType.Boolean }) ? entries : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            _logger.Warning(ex, "Failed to read Stronghold Protocol priorities from {Path}", path);
            return null;
        }
    }

    private static string GetMiniGameTipCore(string name)
    {
        if (string.IsNullOrEmpty(name))
        {
            return LocalizationHelper.GetString("Toolbox.MiniGame.NameEmpty.Tip");
        }

        var entry = Instances.StageManager.MiniGameEntries.FirstOrDefault(e => e.Value == name);
        if (entry == null)
        {
            return LocalizationHelper.GetString("Toolbox.MiniGame.NameEmpty.Tip");
        }

        // 优先使用 TipKey 的本地化
        if (!string.IsNullOrEmpty(entry.TipKey) && LocalizationHelper.TryGetString(entry.TipKey, out var tipFromKey))
        {
            return tipFromKey;
        }

        // 然后使用 API Tip
        if (!string.IsNullOrEmpty(entry.Tip))
        {
            return entry.Tip;
        }

        // 若不存在 Tip，再尝试使用 DisplayKey + ".Tip" 的约定键
        if (!string.IsNullOrEmpty(entry.DisplayKey))
        {
            var displayTipKey = entry.DisplayKey + ".Tip";
            if (LocalizationHelper.TryGetString(displayTipKey, out var displayTip))
            {
                return displayTip;
            }

            // 最后回退为 Display 的本地化或原始 Display
            if (LocalizationHelper.TryGetString(entry.DisplayKey, out var displayLoc))
            {
                return displayLoc;
            }
        }

        if (!string.IsNullOrEmpty(entry.Display))
        {
            return entry.Display;
        }

        return string.Empty;
    }

    public List<string> SecretFrontEndingList { get; set; } = ["A", "B", "C", "D", "E"];

    public string SecretFrontEnding { get; set => SetAndNotify(ref field, value); } = "A";

    public LocalizedObservableList<string> SecretFrontEventList { get; } = new(
        (string.Empty, "Common.NotSelected"),
        ("支援作战平台", "Toolbox.MiniGame.SecretFront.Event1"),
        ("游侠", "Toolbox.MiniGame.SecretFront.Event2"),
        ("诡影迷踪", "Toolbox.MiniGame.SecretFront.Event3"));

    public string SecretFrontEvent { get; set => SetAndNotify(ref field, value); } = string.Empty;

    /// <summary>
    /// Gets or sets 自动提升潜能：中坚信物不足时是否消耗普通信物继续提升（不勾选时点 × 跳过该次提升）。
    /// </summary>
    public bool MiniGameUseNormalToken { get; set => SetAndNotify(ref field, value); }

    /// <summary>卫戍协议赛季主题。盟约（第 2 期）当前未开放，条目带未开放后缀。</summary>
    public LocalizedObservableList<Season> StrongholdProtocolSeasonList { get; } = new(
        (Season.Alliance, "Toolbox.MiniGame.StrongholdProtocol.Theme.Alliance")
            .WithSecondaryKey("Toolbox.MiniGame.StrongholdProtocol.ClosedTheme"),
        (Season.Regulation, "Toolbox.MiniGame.StrongholdProtocol.Theme.Regulation"));

    public Season StrongholdProtocolSeason
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolSeason = value;
            MiniGameTip = GetMiniGameTip(MiniGameTaskName);
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolSeason;

    /// <summary>盟约（第 2 期）未开放，所有参数不会生效。</summary>
    [PropertyDependsOn(nameof(StrongholdProtocolSeason))]
    public bool IsStrongholdProtocolAlliance => StrongholdProtocolSeason == Season.Alliance;

    /// <summary>角标目标与通关局数仅在刷角标模式且规程期生效（score 速通不传参数，盟约空跑）。</summary>
    [PropertyDependsOn(nameof(StrongholdProtocolSeason), nameof(StrongholdProtocolMode))]
    public bool IsStrongholdProtocolParamsVisible => IsStrongholdProtocolBadgeMode && !IsStrongholdProtocolAlliance;

    /// <summary>卫戍协议极速模拟运行模式。</summary>
    public LocalizedObservableList<string> StrongholdProtocolModeList { get; } = new(
        ("badge", "Toolbox.MiniGame.StrongholdProtocol.Mode.Badge"),
        ("score", "Toolbox.MiniGame.StrongholdProtocol.Mode.Score"));

    public string StrongholdProtocolMode
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolMode = value;
            MiniGameTip = GetMiniGameTip(MiniGameTaskName);
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolMode;

    /// <summary>卫戍协议角标目标。</summary>
    public LocalizedObservableList<int> StrongholdProtocolTargetList { get; } = new(
        (3, "Toolbox.MiniGame.StrongholdProtocol.Target.Gold"),
        (6, "Toolbox.MiniGame.StrongholdProtocol.Target.Color"));

    public int StrongholdProtocolTarget
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolTarget = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolTarget;

    public int StrongholdProtocolRuns
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolRuns = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.StrongholdProtocolRuns;

    /// <summary>刷角标模式才有角标目标选项，放生速通时隐藏。</summary>
    [PropertyDependsOn(nameof(StrongholdProtocolMode))]
    public bool IsStrongholdProtocolBadgeMode => StrongholdProtocolMode == "badge";

    public LocalizedObservableList<string> EventShopBlackListItems { get; } = new(
        (DataSupplementInstrumentItemId, "Toolbox.MiniGame.EventShop.DataSupplementInstrument"),
        (DataSupplementStickItemId, "Toolbox.MiniGame.EventShop.DataSupplementStick"),
        (LmdItemId, "Toolbox.MiniGame.EventShop.Lmd"),
        (FurniturePartItemId, "Toolbox.MiniGame.EventShop.FurniturePart"));

    public object[] EventShopBlackListSelectedItems
    {
        get;
        set {
            SetAndNotify(ref field, value);
            var selectedIds = value.Cast<GenericCombinedData<string>>().Select(item => item.Value).ToHashSet();
            EventShopBlackListDataSupplementInstrument = selectedIds.Contains(DataSupplementInstrumentItemId);
            EventShopBlackListDataSupplementStick = selectedIds.Contains(DataSupplementStickItemId);
            EventShopBlackListLmd = selectedIds.Contains(LmdItemId);
            EventShopBlackListFurniturePart = selectedIds.Contains(FurniturePartItemId);
        }
    } = [];

    public bool EventShopBlackListDataSupplementInstrument
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListDataSupplementInstrument = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListDataSupplementInstrument;

    public bool EventShopBlackListDataSupplementStick
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListDataSupplementStick = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListDataSupplementStick;

    public bool EventShopBlackListLmd
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListLmd = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListLmd;

    public bool EventShopBlackListFurniturePart
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListFurniturePart = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListFurniturePart;

    public bool EventShopBlackListOther
    {
        get;
        set {
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListOther = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackListOther;

    public string EventShopBlackList
    {
        get;
        set {
            value = value.Replace("；", ";").Trim();
            SetAndNotify(ref field, value);
            ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackList = value;
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.EventShopBlackList;

    /// <summary>
    /// Gets or sets a value indicating whether 黄票商店勾选兑换寻访凭证。
    /// </summary>
    public bool YellowTicketHeadhuntingPermit
    {
        get;
        set {
            if (SetAndNotify(ref field, value))
            {
                ConfigFactory.CurrentConfig.Toolbox.MiniGame.YellowTicketHeadhuntingPermit = value;
                if (SelectedMiniGameItem?.IsYellowTicketStore == true)
                {
                    MiniGameTip = GetMiniGameTip(MiniGameTaskName);
                }
            }
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.YellowTicketHeadhuntingPermit;

    /// <summary>
    /// Gets or sets a value indicating whether 黄票商店勾选兑换模组数据块。
    /// </summary>
    public bool YellowTicketModuleDataBlock
    {
        get;
        set {
            if (SetAndNotify(ref field, value))
            {
                ConfigFactory.CurrentConfig.Toolbox.MiniGame.YellowTicketModuleDataBlock = value;
                if (SelectedMiniGameItem?.IsYellowTicketStore == true)
                {
                    MiniGameTip = GetMiniGameTip(MiniGameTaskName);
                }
            }
        }
    } = ConfigFactory.CurrentConfig.Toolbox.MiniGame.YellowTicketModuleDataBlock;

    #region PixelPaint

    /// <summary>像素画支持的图片扩展名，文件对话框过滤器与剪贴板文件判断共用。</summary>
    private static readonly string[] _pixelPaintImageExtensions = [".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif"];

    private BitmapSource? _pixelPaintSourceImage;

    private BitmapSource? _pixelPaintPreview;

    public BitmapSource? PixelPaintPreview
    {
        get => _pixelPaintPreview;
        private set => SetAndNotify(ref _pixelPaintPreview, value);
    }

    private string _pixelPaintStatusText = string.Empty;

    public string PixelPaintStatusText
    {
        get => _pixelPaintStatusText;
        private set => SetAndNotify(ref _pixelPaintStatusText, value);
    }

    private PixelPaintHelper.PreparedImage? _pixelPaintPrepared;

    private PixelPaintHelper.ConvertResult? _pixelPaintResult;

    /// <summary>相对去边后内容图的归一化取景（0~1）。</summary>
    private System.Windows.Rect _pixelPaintView = new(0, 0, 1, 1);

    private System.Windows.Point? _pixelPaintDragStart;

    private System.Windows.Rect _pixelPaintDragOriginView;

    public LocalizedObservableList<string> PixelPaintFitModeList { get; } = new(
        ("Crop", "Toolbox.MiniGame.PixelPaint.FitCrop"),
        ("Contain", "Toolbox.MiniGame.PixelPaint.FitContain"),
        ("Stretch", "Toolbox.MiniGame.PixelPaint.FitStretch"));

    public string PixelPaintFitMode
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                ReconvertPixelPaint();
            }
        }
    } = "Crop";

    public LocalizedObservableList<string> PixelPaintDitherModeList { get; } = new(
        ("Illustration", "Toolbox.MiniGame.PixelPaint.DitherIllustration"),
        ("None", "Toolbox.MiniGame.PixelPaint.DitherNone"),
        ("FloydSteinberg", "Toolbox.MiniGame.PixelPaint.DitherFS"),
        ("Atkinson", "Toolbox.MiniGame.PixelPaint.DitherAtkinson"));

    public string PixelPaintDitherMode
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                ReconvertPixelPaint();
            }
        }
    } = "Illustration";

    public double PixelPaintContrast
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                ReconvertPixelPaint();
            }
        }
    } = 100;

    public double PixelPaintBrightness
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                ReconvertPixelPaint();
            }
        }
    } = 100;

    public double PixelPaintSaturation
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                ReconvertPixelPaint();
            }
        }
    } = 100;

    public bool PixelPaintPaintWhite
    {
        get; set {
            if (SetAndNotify(ref field, value))
            {
                ReconvertPixelPaint();
            }
        }
    }

    /// <summary>拖动绘制开关：同色同行连续格一次画完（更快，部分触控模式可能丢点）。</summary>
    public bool PixelPaintSwipeEnabled { get; set; } = true;

    /// <summary>每格额外等待（ms），默认 0；点击后等待与拖动时长均会累加（各触控方式自带基础间隔）。</summary>
    public int PixelPaintGridDelay { get; set; } = 0;

    public void PixelPaintPickImage()
    {
        if (!_runningState.GetIdle())
        {
            return;
        }

        var dialog = new Microsoft.Win32.OpenFileDialog {
            Filter = "Image|" + string.Join(";", _pixelPaintImageExtensions.Select(ext => "*" + ext)) + "|All|*.*",
            CheckFileExists = true,
            Multiselect = false,
        };
        if (dialog.ShowDialog() != true)
        {
            return;
        }

        LoadPixelPaintImage(dialog.FileName);
    }

    public void PixelPaintDrop(object sender, DragEventArgs e)
    {
        if (!_runningState.GetIdle() || e.Data == null)
        {
            return;
        }

        if (!e.Data.GetDataPresent(DataFormats.FileDrop))
        {
            return;
        }

        if (e.Data.GetData(DataFormats.FileDrop) is not string[] files || files.Length == 0)
        {
            return;
        }

        LoadPixelPaintImage(files[0]);
    }

    public void PixelPaintDragOver(object sender, DragEventArgs e)
    {
        e.Effects = (_runningState.GetIdle() && e.Data?.GetDataPresent(DataFormats.FileDrop) == true)
            ? DragDropEffects.Copy
            : DragDropEffects.None;
        e.Handled = true;
    }

    /// <summary>
    /// 像素画：响应 Ctrl+V，从剪贴板粘贴。
    /// 优先剪贴板位图（截图、浏览器 ｢复制图片｣ 等无文件场景），
    /// 其次已复制的图片文件，最后剪贴板文字——文字会渲染成四角布局图片；
    /// 加载失败时与文件加载一致地提示。
    /// </summary>
    /// <param name="sender">事件源（绑定 KeyDown 的 MiniGame Grid）。</param>
    /// <param name="e">按键事件数据。</param>
    public void PixelPaintKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.V || Keyboard.Modifiers != ModifierKeys.Control || !IsPixelPaintSelected || !_runningState.GetIdle())
        {
            return;
        }

        try
        {
            if (Clipboard.ContainsImage() || Clipboard.ContainsData(DataFormats.Dib))
            {
                var bmp = GetClipboardImage();
                if (bmp != null)
                {
                    LoadPixelPaintImage(bmp);
                }
            }
            else if (Clipboard.GetFileDropList() is { Count: > 0 } files && files[0] is { } file)
            {
                var ext = Path.GetExtension(file).ToLowerInvariant();
                if (_pixelPaintImageExtensions.Contains(ext))
                {
                    LoadPixelPaintImage(file);
                }
            }
            else if (Clipboard.ContainsText())
            {
                // 复制的是文字：渲染成四角布局图片（取前 4 个字素）
                var text = Clipboard.GetText().Trim();
                if (text.Length > 0)
                {
                    LoadPixelPaintImage(PixelPaintHelper.RenderTextToBitmap(text));
                }
            }
        }
        catch (Exception ex)
        {
            // 剪贴板位图加载异常（如格式不被 Prepare 支持），与文件加载一致地提示
            _logger.Warning(ex, "Paste pixel paint image failed");
            PixelPaintStatusText = LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.LoadFailed");
        }
    }

    /// <summary>
    /// 从剪贴板取图。优先用 DIB 原始数据自行解码——
    /// WPF 的 Clipboard.GetImage() 对 DIB 的转换存在通道错乱/尺寸错乱问题，
    /// 重建 BMP 文件头自行解码可规避该缺陷；失败则回退到 GetImage()。
    /// </summary>
    /// <returns>解码后的 BitmapSource；剪贴板无图或解码失败时返回 null。</returns>
    private static BitmapSource? GetClipboardImage()
    {
        try
        {
            if (Clipboard.ContainsData(DataFormats.Dib) && Clipboard.GetData(DataFormats.Dib) is Stream dib)
            {
                return DecodeDibAsBmp(dib);
            }
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to decode DIB image from clipboard, falling back to Clipboard.GetImage");
        }

        try
        {
            return Clipboard.GetImage();
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to read image from clipboard");
            return null;
        }
    }

    /// <summary>
    /// 将剪贴板 DIB（BITMAPINFOHEADER + 调色板 + 像素数据）解码为 BitmapSource：
    /// 在前面补一个 14 字节的 BITMAPFILEHEADER，拼成完整 BMP 后交给解码器。
    /// </summary>
    /// <param name="dib">剪贴板 DIB 数据流（BITMAPINFOHEADER + 调色板 + 像素）。</param>
    /// <returns>解码后的 BitmapSource；数据非法或过短时返回 null。</returns>
    private static BitmapSource? DecodeDibAsBmp(Stream dib)
    {
        if (dib.Length < 40)
        {
            return null;
        }

        // 读取 BITMAPINFOHEADER 固定前 40 字节，计算像素数据在文件中的偏移
        var info = new byte[40];
        dib.Position = 0;
        dib.ReadExactly(info, 0, info.Length);
        var biSize = BitConverter.ToInt32(info, 0);
        var biBitCount = BitConverter.ToInt16(info, 14);
        var biClrUsed = BitConverter.ToInt32(info, 32);
        var paletteSize = biBitCount <= 8
            ? (biClrUsed > 0 ? biClrUsed : 1 << biBitCount) * 4
            : 0;
        var offset = 14 + biSize + paletteSize;
        if (biSize < 40 || offset > dib.Length)
        {
            return null;
        }

        // 构造 BMP 文件头：'BM' 标志、文件总长度、像素数据偏移
        var header = new byte[14];
        header[0] = (byte)'B';
        header[1] = (byte)'M';
        BitConverter.GetBytes((int)dib.Length + 14).CopyTo(header, 2);
        BitConverter.GetBytes(offset).CopyTo(header, 10);

        var merged = new MemoryStream();
        merged.Write(header, 0, header.Length);
        dib.Position = 0;
        dib.CopyTo(merged);
        merged.Position = 0;

        var bmp = new BitmapImage();
        bmp.BeginInit();
        bmp.CacheOption = BitmapCacheOption.OnLoad;
        bmp.StreamSource = merged;
        bmp.EndInit();
        bmp.Freeze();
        return bmp;
    }

    public void PixelPaintPreviewMouseWheel(object sender, MouseWheelEventArgs e)
    {
        if (!_runningState.GetIdle() || _pixelPaintSourceImage == null)
        {
            return;
        }

        // 滚轮缩放取景：向上放大（缩小 view），向下缩小（放大 view）
        var factor = e.Delta > 0 ? 0.9 : 1.0 / 0.9;
        var cx = _pixelPaintView.X + (_pixelPaintView.Width / 2);
        var cy = _pixelPaintView.Y + (_pixelPaintView.Height / 2);
        var nw = Math.Clamp(_pixelPaintView.Width * factor, 0.05, 1.0);
        var nh = Math.Clamp(_pixelPaintView.Height * factor, 0.05, 1.0);
        var nx = Math.Clamp(cx - (nw / 2), 0, 1 - nw);
        var ny = Math.Clamp(cy - (nh / 2), 0, 1 - nh);
        _pixelPaintView = new System.Windows.Rect(nx, ny, nw, nh);
        ReconvertPixelPaint();
        e.Handled = true;
    }

    public void PixelPaintPreviewMouseLeftButtonDown(object sender, MouseButtonEventArgs e)
    {
        if (!_runningState.GetIdle() || _pixelPaintSourceImage == null)
        {
            return;
        }

        if (sender is not IInputElement el)
        {
            return;
        }

        _pixelPaintDragStart = e.GetPosition(el);
        _pixelPaintDragOriginView = _pixelPaintView;
        el.CaptureMouse();
        e.Handled = true;
    }

    public void PixelPaintPreviewMouseMove(object sender, MouseEventArgs e)
    {
        if (_pixelPaintDragStart is null || !_runningState.GetIdle())
        {
            return;
        }

        if (sender is not FrameworkElement el)
        {
            return;
        }

        var pos = e.GetPosition(el);
        var dx = (pos.X - _pixelPaintDragStart.Value.X) / Math.Max(1.0, el.ActualWidth);
        var dy = (pos.Y - _pixelPaintDragStart.Value.Y) / Math.Max(1.0, el.ActualHeight);

        // 拖图像：鼠标右移时内容左移（view.X 减小）
        var nx = Math.Clamp(_pixelPaintDragOriginView.X - (dx * _pixelPaintDragOriginView.Width), 0, 1 - _pixelPaintDragOriginView.Width);
        var ny = Math.Clamp(_pixelPaintDragOriginView.Y - (dy * _pixelPaintDragOriginView.Height), 0, 1 - _pixelPaintDragOriginView.Height);
        _pixelPaintView = new System.Windows.Rect(nx, ny, _pixelPaintDragOriginView.Width, _pixelPaintDragOriginView.Height);
        ReconvertPixelPaint();
        e.Handled = true;
    }

    public void PixelPaintPreviewMouseLeftButtonUp(object sender, MouseButtonEventArgs e)
    {
        if (sender is IInputElement el && el.IsMouseCaptured)
        {
            el.ReleaseMouseCapture();
        }

        _pixelPaintDragStart = null;
        e.Handled = true;
    }

    public void PixelPaintResetView()
    {
        if (!_runningState.GetIdle())
        {
            return;
        }

        _pixelPaintView = new System.Windows.Rect(0, 0, 1, 1);
        ReconvertPixelPaint();
    }

    public void PixelPaintResetParameters()
    {
        if (!_runningState.GetIdle())
        {
            return;
        }

        _pixelPaintView = new System.Windows.Rect(0, 0, 1, 1);
        PixelPaintFitMode = "Crop";
        PixelPaintDitherMode = "Illustration";
        PixelPaintContrast = 100;
        PixelPaintBrightness = 100;
        PixelPaintSaturation = 100;
        PixelPaintPaintWhite = false;
        ReconvertPixelPaint();
    }

    private void LoadPixelPaintImage(string path)
    {
        try
        {
            var bmp = new BitmapImage();
            bmp.BeginInit();
            bmp.CacheOption = BitmapCacheOption.OnLoad;
            bmp.UriSource = new Uri(path);
            bmp.EndInit();
            bmp.Freeze();

            LoadPixelPaintImage(bmp);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Load pixel paint image failed: {Path}", path);
            PixelPaintStatusText = LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.LoadFailed");
        }
    }

    private void LoadPixelPaintImage(BitmapSource bmp)
    {
        if (bmp.CanFreeze)
        {
            bmp.Freeze();
        }

        _pixelPaintSourceImage = bmp;
        _pixelPaintPrepared = PixelPaintHelper.Prepare(bmp, trimEmptyBorder: true);
        _pixelPaintView = new System.Windows.Rect(0, 0, 1, 1);
        ReconvertPixelPaint();
    }

    private void ReconvertPixelPaint()
    {
        if (!_runningState.GetIdle() || _pixelPaintSourceImage == null)
        {
            return;
        }

        try
        {
            var fit = PixelPaintFitMode switch {
                "Contain" => PixelPaintHelper.FitMode.Contain,
                "Stretch" => PixelPaintHelper.FitMode.Stretch,
                _ => PixelPaintHelper.FitMode.Crop,
            };
            var dither = PixelPaintDitherMode switch {
                "None" => PixelPaintHelper.DitherMode.None,
                "Atkinson" => PixelPaintHelper.DitherMode.Atkinson,
                "Illustration" => PixelPaintHelper.DitherMode.Illustration,
                _ => PixelPaintHelper.DitherMode.FloydSteinberg,
            };

            var options = new PixelPaintHelper.ConvertOptions {
                Fit = fit,
                Dither = dither,
                ContrastPercent = PixelPaintContrast,
                BrightnessPercent = PixelPaintBrightness,
                SaturationPercent = PixelPaintSaturation,
                ContentViewNormalized = _pixelPaintView,
                TrimEmptyBorder = true,
            };

            if (_pixelPaintPrepared == null)
            {
                return;
            }

            var result = PixelPaintHelper.Convert(_pixelPaintPrepared, options, skipWhite: !PixelPaintPaintWhite);
            _pixelPaintResult = result;
            PixelPaintPreview = result.Preview;
            PixelPaintStatusText = string.Format(
                LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.ReadyStatus"),
                result.PaintedCellCount,
                result.Groups.Count);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Pixel paint convert failed");
            _pixelPaintResult = null;
            PixelPaintPreview = null;
            PixelPaintStatusText = LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.ConvertFailed");
        }
    }

    #endregion

    public void StartMiniGame()
    {
        _ = StartMiniGameAsync();
    }

    /// <summary>
    /// 停止小游戏；其他任务运行时作为跨页停止入口，走手动停止核心。
    /// UI 绑定的方法
    /// </summary>
    /// <returns>Task</returns>
    [UsedImplicitly]
    public async Task StopMiniGame()
    {
        // 小游戏自身运行中的停止是清场，不发射结束脚本；
        // 其他归属的运行经此停止属手动停止语义，脚本条件由运行归属判定
        if (_runningState.Owner == RunOwner.MiniGame)
        {
            await Instances.TaskQueueViewModel.Stop();
        }
        else
        {
            await Instances.TaskQueueViewModel.StopManuallyAsync();
        }
    }

    private async Task StartMiniGameAsync()
    {
        if (!CheckSelectedMiniGameReady())
        {
            return;
        }

        await StartMiniGameAsync(StartSelectedMiniGame);
    }

    /// <summary>
    /// 启动生息演算任务，含入口前置检查与模拟器连接。
    /// </summary>
    /// <returns>Task</returns>
    public async Task StartReclamation()
    {
        await StartMiniGameAsync(ReclamationUserControlModel.Instance.AppendAndStartReclamationTask);
    }

    /// <summary>小游戏启动骨架：前置检查、连接与提交由各入口复用，submit 为条目提交动作。</summary>
    /// <param name="submit">条目提交动作，返回任务是否成功提交。</param>
    /// <returns>Task</returns>
    private async Task StartMiniGameAsync(Func<bool> submit)
    {
        if (Bootstrapper.TryGetTaskBlockReason() is { } reason)
        {
            Instances.TaskQueueViewModel.AddLog(reason, UiLogColor.Error);
            return;
        }

        Instances.TaskQueueViewModel.ClearLog();

        _runningState.BeginRun(RunOwner.MiniGame);

        string errMsg = string.Empty;
        var caught = await Task.Run(() => Instances.AsstProxy.AsstConnect(ref errMsg));
        if (!caught)
        {
            Instances.TaskQueueViewModel.AddLog(errMsg, UiLogColor.Error);
            _runningState.SetIdle(true);
            return;
        }

        if (_runningState.GetStopping())
        {
            Instances.TaskQueueViewModel.SetStopped();
            return;
        }

        caught = submit();
        if (!caught)
        {
            _runningState.SetIdle(true);
        }
        else
        {
            AchievementTrackerHelper.Instance.Unlock(AchievementIds.SlackingOff);
        }
    }

    /// <summary>校验选中任务的前置条件，不满足时已输出日志。</summary>
    /// <returns>是否可以启动。</returns>
    private bool CheckSelectedMiniGameReady()
    {
        if (IsPixelPaintSelected && (_pixelPaintResult == null || _pixelPaintResult.Groups.Count == 0))
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.NeedImage"), UiLogColor.Warning);
            return false;
        }

        if (SelectedMiniGameItem?.IsYellowTicketStore == true && !YellowTicketHeadhuntingPermit && !YellowTicketModuleDataBlock)
        {
            Instances.TaskQueueViewModel.AddLog(LocalizationHelper.GetString("Toolbox.MiniGame.YellowTicketStore.NeedTarget"), UiLogColor.Warning);
            return false;
        }

        return true;
    }

    /// <summary>按选中任务分派对应的启动入口。新增带参数任务在此补一个分支。</summary>
    /// <returns>任务是否成功提交。</returns>
    private bool StartSelectedMiniGame()
    {
        if (IsPixelPaintSelected)
        {
            return StartPixelPaint();
        }

        if (IsReclamationSelected)
        {
            return ReclamationUserControlModel.Instance.AppendAndStartReclamationTask();
        }

        if (IsAutoRaisePotentialSelected)
        {
            return Instances.AsstProxy.AsstAutoRaisePotential(MiniGameUseNormalToken);
        }

        if (SelectedMiniGameItem?.IsEventShop == true)
        {
            return StartEventShop();
        }

        if (SelectedMiniGameItem?.IsYellowTicketStore == true)
        {
            return StartYellowTicketStore();
        }

        if (SelectedMiniGameItem?.IsStrongholdProtocol == true)
        {
            return StartStrongholdProtocol();
        }

        return Instances.AsstProxy.AsstMiniGame(GetMiniGameTask());
    }

    /// <summary>黄票商店启动：按寻访凭证优先、模组数据块其次的顺序追加已勾选任务。</summary>
    /// <returns>任务是否成功提交。</returns>
    private bool StartYellowTicketStore()
    {
        List<string> taskNames = [];
        if (YellowTicketHeadhuntingPermit)
        {
            taskNames.Add("YellowTicket@Store@Begin");
        }

        if (YellowTicketModuleDataBlock)
        {
            taskNames.Add("YellowTicketModuleDataBlock@Store@Begin");
        }

        return Instances.AsstProxy.AsstMiniGame(taskNames);
    }

    /// <summary>卫戍协议极速模拟启动：badge 走 StrongholdProtocol 独立任务，score 走 Custom 通道的 SPA 挂机链。</summary>
    /// <returns>任务是否成功提交。</returns>
    private bool StartStrongholdProtocol()
    {
        return Instances.AsstProxy.AsstStrongholdProtocol(StrongholdProtocolMode, StrongholdProtocolSeason, StrongholdProtocolTarget, StrongholdProtocolRuns);
    }

    /// <summary>活动商店启动：提交自定义及游戏客户端语言下的预设黑名单关键词。</summary>
    /// <returns>任务是否成功提交。</returns>
    private bool StartEventShop()
    {
        var eventShopBlackList = EventShopBlackListOther
            ? EventShopBlackList
                .Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .Distinct()
                .ToList()
            : [];

        // 与信用商店一样直接提交关键词，不通过物品 ID 补成全名；匹配语言由游戏客户端而非 GUI 语言决定。
        var (dataSupplementInstrument, dataSupplementStick, lmd, furniturePart) = SettingsViewModel.GameSettings.ClientType switch
        {
            ClientType.EN => ("Data Supplement Instrument", "Data Supplement Stick", "LMD", "Furniture Part"),
            ClientType.JP => ("データ補完マシン", "データ補完チップ", "龍門幣", "家具"),
            ClientType.KR => ("데이터 리더기", "데이터 메모리", "용문폐", "가구 부품"),
            ClientType.Txwy => ("數據增補儀", "數據增補條", "龍門幣", "傢俱"),
            _ => ("数据增补仪", "数据增补条", "龙门币", "家具"),
        };

        if (EventShopBlackListDataSupplementInstrument)
        {
            eventShopBlackList.Add(dataSupplementInstrument);
        }

        if (EventShopBlackListDataSupplementStick)
        {
            eventShopBlackList.Add(dataSupplementStick);
        }

        if (EventShopBlackListLmd)
        {
            eventShopBlackList.Add(lmd);
        }

        if (EventShopBlackListFurniturePart)
        {
            eventShopBlackList.Add(furniturePart);
        }

        return Instances.AsstProxy.AsstMiniGame(GetMiniGameTask(), eventShopBlackList.Distinct().ToList());
    }

    /// <summary>像素画启动：提交分组点列，成功时输出统计日志。</summary>
    /// <returns>任务是否成功提交。</returns>
    private bool StartPixelPaint()
    {
        var groups = _pixelPaintResult!.Groups;
        var caught = Instances.AsstProxy.AsstPixelPaint(groups, PixelPaintSwipeEnabled, PixelPaintGridDelay);
        if (caught)
        {
            Instances.TaskQueueViewModel.AddLog(
                string.Format(
                    LocalizationHelper.GetString("Toolbox.MiniGame.PixelPaint.StartLog"),
                    groups.Sum(g => g.Points.Count),
                    groups.Count),
                UiLogColor.Info);
        }

        return caught;
    }

    #endregion
}
