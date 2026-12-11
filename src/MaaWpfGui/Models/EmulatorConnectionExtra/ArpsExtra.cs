// <copyright file="ArpsExtra.cs" company="MaaAssistantArknights">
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
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Helper;
using MaaWpfGui.Utilities.ValueType;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace MaaWpfGui.Models.EmulatorConnectionExtra;

public class ArpsExtra : ExtraConfig
{
    public ArpsExtra()
    {
        LocalizationHelper.LanguageChanged += ExitPowerModeList.RefreshLocalization;
    }

    public LocalizedObservableList<ArpsExitPowerMode> ExitPowerModeList { get; } = new(
        (ArpsExitPowerMode.RestorePrevious, "Connection.ARPS.ExitPowerMode.RestorePrevious"),
        (ArpsExitPowerMode.KeepOn, "Connection.ARPS.ExitPowerMode.KeepOn"),
        (ArpsExitPowerMode.TurnOff, "Connection.ARPS.ExitPowerMode.TurnOff"));

    public bool PowerOnIfScreenOff
    {
        get; set {
            if (!SetAndNotify(ref field, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Arps.PowerOnIfScreenOff = value;
            Instances.AsstProxy.Connected = false;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Arps.PowerOnIfScreenOff;

    public bool KeepScreenOn
    {
        get; set {
            if (!SetAndNotify(ref field, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Arps.KeepScreenOn = value;
            Instances.AsstProxy.Connected = false;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Arps.KeepScreenOn;

    public ArpsExitPowerMode ExitPowerMode
    {
        get; set {
            if (!SetAndNotify(ref field, value))
            {
                return;
            }

            ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Arps.ExitPowerMode = value;
            Instances.AsstProxy.Connected = false;
        }
    } = ConfigFactory.CurrentConfig.Gui.ConnectSettings.Extras.Arps.ExitPowerMode;

    public string Config => JsonConvert.SerializeObject(new JObject
    {
        ["power_on_if_screen_off"] = PowerOnIfScreenOff,
        ["keep_screen_on"] = KeepScreenOn,
        ["exit_power_mode"] = ExitPowerMode switch {
            ArpsExitPowerMode.KeepOn => "keep_on",
            ArpsExitPowerMode.TurnOff => "turn_off",
            _ => "restore_previous",
        },
    });
}
