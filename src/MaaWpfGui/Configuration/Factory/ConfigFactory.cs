// <copyright file="ConfigFactory.cs" company="MaaAssistantArknights">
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
using System.Collections.Specialized;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Json.Serialization.Metadata;
using System.Text.Unicode;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Configuration.Converter;
using MaaWpfGui.Configuration.Converter.Specific;
using MaaWpfGui.Configuration.Single;
using MaaWpfGui.Configuration.Single.MaaTask;
using MaaWpfGui.Helper;
using ObservableCollections;
using Serilog;
using static MaaWpfGui.Helper.PathsHelper;

[assembly: PropertyChanged.FilterType("MaaWpfGui.Configuration.")]

namespace MaaWpfGui.Configuration.Factory;

public static class ConfigFactory
{
    public static readonly string ConfigFile = Path.Combine(ConfigDir, "gui.new.json");

    // TODO: write backup method. WIP: https://github.com/Cryolitia/MaaAssistantArknights/tree/config
    private static readonly string _configBakFile = Path.Combine(ConfigDir, "gui.new.json.bak");

    private static readonly ILogger _logger = Log.ForContext(typeof(ConfigFactory));

    private static readonly Lock _lock = new();
    private static Task? _saveTask;
    private const int PendingDelayMs = 200;

    private static bool _isReleasing = false;

    private static readonly Timer _debounceTimer = new(CreateSaveTask, null, Timeout.Infinite, Timeout.Infinite);

    private static readonly SemaphoreSlim _semaphore = new(1, 1);

    public delegate void ConfigurationUpdateEventHandler(string key, object? oldValue, object? newValue);

    public static event ConfigurationUpdateEventHandler? ConfigurationUpdateEvent;

    private static readonly JsonSerializerOptions _options = new() { WriteIndented = true, Converters = { new DiscordWebhookFixConverter(), new GlobalGuiRenameConverter(), new SettingsPageReorgMigrationConverter(), new ToolboxSectionMigrationConverter(), new ThirdPartyMigrationConverter(), new NotificationSettingsMigrationConverter(), new TouchModeMigrationConverter(), new RecruitTaskHoldTagsConverter(), new RoguelikeStartingOpersConverter(), new ResourceStageMigrationConverter(), new FaultTolerantRootConverter(), new TolerantEnumConverterFactory() }, Encoder = JavaScriptEncoder.Create(UnicodeRanges.All), DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull, TypeInfoResolver = new DefaultJsonTypeInfoResolver { Modifiers = { JsonPredictSerializationModifier.Modify } } };

    private static readonly List<string> _brokenConfigs = [];

    // TODO: 参考 ConfigurationHelper ，拆几个函数出来
    // 短暂占用时重试；重试耗尽仍抛出，避免静默用空配置覆盖用户设置
    private static string ReadAllTextWithRetry(string path)
    {
        for (var attempt = 1; ; attempt++)
        {
            try
            {
                return File.ReadAllText(path);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException && attempt < 5)
            {
                Thread.Sleep(200 * attempt);
            }
        }
    }

    private static readonly Lazy<Root> _rootConfig = new(() => {
        lock (_lock)
        {
            if (Directory.Exists(ConfigDir) is false)
            {
                Directory.CreateDirectory(ConfigDir);
            }

            Root? parsed = null;
            if (File.Exists(ConfigFile))
            {
                // 文件读取放在解析异常捕获之外：文件被占用或无权限时直接抛出，避免静默重建空配置覆盖用户原有设置
                string configJson = ReadAllTextWithRetry(ConfigFile);
                try
                {
                    parsed = JsonSerializer.Deserialize<Root>(configJson, _options);
                    if (parsed is null)
                    {
                        _logger.Warning("Failed to load configuration file, copying configuration file to error file");
                        TryCopyToErrorFile(ConfigFile, ConfigFile + ".err");
                    }
                }
                catch (Exception e)
                {
                    _logger.Warning(e, "Failed to parse configuration file {ConfigFile}", ConfigFile);
                    TryCopyToErrorFile(ConfigFile, ConfigFile + ".err");
                }
            }

            if (parsed is null && File.Exists(_configBakFile))
            {
                _logger.Information("trying to use backup file");
                string bakJson = ReadAllTextWithRetry(_configBakFile);
                try
                {
                    parsed = JsonSerializer.Deserialize<Root>(bakJson, _options);
                    if (parsed is not null)
                    {
                        _logger.Information("Backup file loaded successfully, copying backup file to configuration file");
                        try
                        {
                            File.Copy(_configBakFile, ConfigFile, true);
                        }
                        catch (Exception copyEx)
                        {
                            _logger.Warning(copyEx, "Failed to restore backup file {BackupFile} to {ConfigFile}", _configBakFile, ConfigFile);
                        }
                    }
                    else
                    {
                        _logger.Warning("Failed to load backup file, copying backup file to error file");
                        TryCopyToErrorFile(_configBakFile, _configBakFile + ".err");
                    }
                }
                catch (Exception e)
                {
                    _logger.Warning(e, "Failed to parse backup configuration file {BackupFile}", _configBakFile);
                    TryCopyToErrorFile(_configBakFile, _configBakFile + ".err");
                }
            }

            if (parsed is null)
            {
                if (File.Exists(ConfigFile) || File.Exists(_configBakFile))
                {
                    _logger.Warning("Failed to load configuration file, creating a new one");
                }
                else
                {
                    _logger.Information("Configuration file not found, creating a new one");
                }

                parsed = new Root();
                GpuOption.ApplyInitialSelection(parsed.Gui.Performance);
                parsed.Configurations.Add(parsed.Current, new SpecificConfig());
            }

            static void TryCopyToErrorFile(string sourceFile, string errorFile)
            {
                try
                {
                    File.Copy(sourceFile, errorFile, true);
                }
                catch (Exception copyEx)
                {
                    _logger.Warning(copyEx, "Failed to copy broken configuration file {SourceFile} to {ErrorFile}", sourceFile, errorFile);
                }
            }

            parsed.PropertyChanged += Handler.OnPropertyChangedFactory("Root.");
            parsed.EventBinding("Root.");
            parsed.Configurations.CollectionChanged += (in NotifyCollectionChangedEventArgs<KeyValuePair<string, SpecificConfig>> args) => {
                switch (args.Action)
                {
                    case NotifyCollectionChangedAction.Add:
                    case NotifyCollectionChangedAction.Replace:
                        if (args.IsSingleItem)
                        {
                            SpecificConfigBind(args.NewItem.Key, args.NewItem.Value);
                        }
                        else
                        {
                            foreach (var value in args.NewItems)
                            {
                                SpecificConfigBind(value.Key, value.Value);
                            }
                        }

                        break;
                    case NotifyCollectionChangedAction.Remove:
                    case NotifyCollectionChangedAction.Move:
                    case NotifyCollectionChangedAction.Reset:
                        break;
                    default:
                        throw new ArgumentOutOfRangeException();
                }

                OnPropertyChanged("Root.Configurations." + args.NewItem.Key, args.OldItem.Value, args.NewItem.Value);
            };

            foreach (var keyValue in parsed.Configurations)
            {
                SpecificConfigBind(keyValue.Key, keyValue.Value);
            }

            if (Save(_configBakFile, parsed))
            {
                _logger.Information("{File} saved", _configBakFile);
            }
            else
            {
                _logger.Warning("{File} save failed", _configBakFile);
            }

            // 检查当前配置是否存在，如果不存在则补上新的配置
            if (parsed.Configurations.All(i => i.Key != parsed.Current))
            {
                _brokenConfigs.Add(parsed.Current);
                parsed.Configurations.Add(parsed.Current, new SpecificConfig());
            }

            return parsed;

            void SpecificConfigBind(string name, SpecificConfig config)
            {
                var key = "Root.Configurations." + name + ".";
                config.EventBinding(key);
                config.TaskQueue.CollectionChanged += (in NotifyCollectionChangedEventArgs<BaseTask> args) => {
                    switch (args.Action)
                    {
                        case NotifyCollectionChangedAction.Add:
                        case NotifyCollectionChangedAction.Replace:
                            if (args.IsSingleItem)
                            {
                                args.NewItem.PropertyChanged += Handler.TaskQueueItemOnPropertyChangedFactory(config.TaskQueue, key);
                            }
                            else
                            {
                                foreach (var value in args.NewItems)
                                {
                                    value.PropertyChanged += Handler.TaskQueueItemOnPropertyChangedFactory(config.TaskQueue, key);
                                }
                            }
                            OnPropertyChanged($"({args.Action}){key}TaskQueue[{args.NewStartingIndex}]", args.OldItem, args.NewItem);
                            break;
                        case NotifyCollectionChangedAction.Move:
                            OnPropertyChanged($"({args.Action}){key}TaskQueue[{args.OldStartingIndex}]->[{args.NewStartingIndex}]", args.OldItem, args.NewItem);
                            break;
                        case NotifyCollectionChangedAction.Remove:
                        case NotifyCollectionChangedAction.Reset:
                            OnPropertyChanged($"({args.Action}){key}TaskQueue[{args.NewStartingIndex}]", args.OldItem, args.NewItem);
                            break;
                        default:
                            throw new ArgumentOutOfRangeException();
                    }
                };
                foreach (var task in config.TaskQueue)
                {
                    task.PropertyChanged += Handler.TaskQueueItemOnPropertyChangedFactory(config.TaskQueue, key);
                }
            }
        }
    });

    public static string? ConsumePendingRecoveryMessage()
    {
        if (_brokenConfigs.Count == 0)
        {
            return null;
        }

        var messages = LocalizationHelper.GetStringFormat("Error.ConfigurationRecoveredNotification", string.Join(", ", _brokenConfigs));
        _brokenConfigs.Clear();
        return messages;
    }

    public static class Handler
    {
        public static PropertyChangedEventHandler OnPropertyChangedFactory(string key, object? oldValue, object? newValue)
        {
            return (o, args) => {
                var after = newValue;
                if (after == null && args is PropertyChangedEventDetailArgs detailArgs)
                {
                    after = detailArgs.NewValue;
                }

                OnPropertyChanged(key + args.PropertyName, oldValue, after);
            };
        }

        public static PropertyChangedEventHandler OnPropertyChangedFactory(string key = "")
        {
            return (o, args) => {
                object? oldValue = null;
                object? newValue = null;
                if (args is PropertyChangedEventDetailArgs detailArgs)
                {
                    oldValue = detailArgs.OldValue;
                    newValue = detailArgs.NewValue;
                }

                OnPropertyChanged(key + args.PropertyName, oldValue, newValue);
            };
        }

        public static PropertyChangedEventHandler TaskQueueItemOnPropertyChangedFactory(ObservableList<BaseTask> taskQueue, string key = "")
        {
            return (o, args) => {
                object? oldValue = null;
                object? newValue = null;
                if (args is PropertyChangedEventDetailArgs detailArgs)
                {
                    oldValue = detailArgs.OldValue;
                    newValue = detailArgs.NewValue;
                }

                int index = -1;
                var taskName = string.Empty;
                if (o is BaseTask task)
                {
                    index = taskQueue.IndexOf(task);
                    taskName = task.Name;
                }
                OnPropertyChanged($"{key}[{index}]{taskName}({o?.GetType().Name})." + args.PropertyName, oldValue, newValue);
            };
        }

        public static NotifyCollectionChangedEventHandler OnCollectionChangedFactory<T>(string key)
        {
            return (object? sender, NotifyCollectionChangedEventArgs e) => {
                OnPropertyChanged(key + $"[{e.NewStartingIndex}].", e.OldItems?.Count > 0 ? e.OldItems : null, e.NewItems?.Count > 0 ? e.NewItems : null);
            };
        }

        public static NotifyCollectionChangedEventHandler<T> OnObservableChangedFactory<T>(string key)
        {
            return (in NotifyCollectionChangedEventArgs<T> e) => {
                OnPropertyChanged(key + $"[{e.NewStartingIndex}]", e.OldItem, e.NewItem);
            };
        }

        public static NotifyCollectionChangedEventHandler<KeyValuePair<T1, T2>> OnCollectionChangedFactory<T1, T2>(string key)
        {
            return (in NotifyCollectionChangedEventArgs<KeyValuePair<T1, T2>> args) => {
                OnPropertyChanged(key + args.NewItem.Key, args.OldItem.Value, args.NewItem.Value);
            };
        }
    }

    public static Root Root => _rootConfig.Value;

    public static SpecificConfig CurrentConfig => Root.CurrentConfig;

    private static void OnPropertyChanged(string key, object? oldValue, object? newValue)
    {
        _debounceTimer.Change(PendingDelayMs, Timeout.Infinite);

        ConfigurationUpdateEvent?.Invoke(key, oldValue, newValue);
        if (key is "Root.Update.GitHubToken" or "Root.Update.MirrorChyanCdk")
        {
            _logger.Information("Configuration {Key} has been updated, save scheduled", key);
            return;
        }

        _logger.Information("Configuration {Key} has been set: `{OldValue}` -> `{NewValue}`, save scheduled", key, oldValue, newValue);
    }

    private static void CreateSaveTask(object? state)
    {
        if (_isReleasing)
        {
            _logger.Error("Application is releasing, skip create save task");
            return;
        }

        // 创建保存任务（只在 Timer 触发时才创建）
        _saveTask = Task.Run(async () => {
            try
            {
                var result = await SaveAsync();
                if (result)
                {
                    _logger.Debug("Configuration saved");
                }
            }
            catch (Exception e)
            {
                _logger.Error(e, "Failed to save configuration");
            }
        });
    }

    private static bool Save(string? file = null, Root? root = null)
    {
        if (Main.Bootstrapper.IsDemoMode)
        {
            // README 截图演示模式：不落盘任何配置文件，进程内状态退出即弃
            return true;
        }

        _semaphore.Wait();
        try
        {
            File.WriteAllText(file ?? ConfigFile, JsonSerializer.Serialize(root ?? Root, _options));
            return true;
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to save configuration file.");
            return false;
        }
        finally
        {
            _semaphore.Release();
        }
    }

    private static async Task<bool> SaveAsync(string? file = null)
    {
        if (Main.Bootstrapper.IsDemoMode)
        {
            // README 截图演示模式：不落盘任何配置文件，进程内状态退出即弃
            return true;
        }

        await _semaphore.WaitAsync();
        try
        {
            var filePath = file ?? ConfigFile;
            var jsonString = JsonSerializer.Serialize(Root, _options);
            await File.WriteAllTextAsync(filePath, jsonString);
            return true;
        }
        catch (Exception e)
        {
            _logger.Error(e, "Failed to save configuration file.");
            return false;
        }
        finally
        {
            _semaphore.Release();
        }
    }

    public static void Release()
    {
        _isReleasing = true;
        if (_saveTask is not null)
        {
            _logger.Information("Waiting for save task to complete");
            _saveTask.Wait();
        }

        if (!_rootConfig.IsValueCreated)
        {
            return;
        }

        if (Save())
        {
            _logger.Information("{File} saved", ConfigFile);
        }
        else
        {
            _logger.Warning("{File} save failed", ConfigFile);
        }
    }

    public static bool SwitchConfig(string configName)
    {
        if (Root.Configurations.ContainsKey(configName) is false)
        {
            _logger.Warning("Configuration {ConfigName} does not exist", configName);
            return false;
        }

        Root.Current = configName;
        return true;
    }

    /// <summary>
    /// 检查指定名称的配置是否存在。
    /// </summary>
    /// <param name="configName">配置名称</param>
    /// <returns>存在则返回 <c>true</c>，否则返回 <c>false</c></returns>
    public static bool ConfigurationExists(string configName) => Root.Configurations.ContainsKey(configName);

    public static bool AddConfiguration(string configName, string? copyFrom = null)
    {
        if (string.IsNullOrEmpty(configName))
        {
            return false;
        }

        if (Root.Configurations.ContainsKey(configName))
        {
            _logger.Warning("Configuration {ConfigName} already exists", configName);
            return false;
        }

        if (copyFrom is null)
        {
            Root.Configurations[configName] = new();
        }
        else
        {
            if (Root.Configurations.ContainsKey(copyFrom) is false)
            {
                _logger.Warning("Configuration {ConfigName} does not exist", copyFrom);
                return false;
            }

            var config = JsonSerializer.Deserialize<SpecificConfig>(JsonSerializer.Serialize(Root.Configurations[copyFrom], _options), _options) ?? new();
            foreach (var task in config.TaskQueue)
            {
                task.ClearInstanceRecords();
            }

            Root.Configurations[configName] = config;
        }

        return true;
    }

    public static bool DeleteConfiguration(string configName)
    {
        if (Root.Configurations.ContainsKey(configName) is false)
        {
            _logger.Warning("Configuration {ConfigName} does not exist", configName);
            return false;
        }

        if (Root.Current == configName)
        {
            _logger.Warning("Configuration {ConfigName} is current configuration, cannot delete", configName);
            return false;
        }

        Root.Configurations.Remove(configName);
        return true;
    }

    public static List<string> ConfigKeys
    {
        get {
            var lists = new List<string>(Root.Configurations.Count);
            using var enumerator = Root.Configurations.GetEnumerator();
            while (enumerator.MoveNext())
            {
                lists.Add(enumerator.Current.Key);
            }

            return lists;
        }
    }
}
