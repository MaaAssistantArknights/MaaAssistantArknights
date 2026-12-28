// <copyright file="TouchModeMigrationConverter.cs" company="MaaAssistantArknights">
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
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using MaaWpfGui.Configuration.Single;
using MaaWpfGui.Configuration.Single.Settings;
using MaaWpfGui.Constants.Enums;

namespace MaaWpfGui.Configuration.Converter.Specific;

// Migrate removed TouchMode values at the JsonNode level before normal deserialization
// so legacy configurations recover silently without triggering fault-tolerant drops.
internal sealed class TouchModeMigrationConverter : JsonConverter<Root>
{
    private const string RemovedMaaFwAdbName = "MaaFwAdb";
    private const long RemovedMaaFwAdbValue = 3;

    public override Root? Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        var node = JsonNode.Parse(ref reader);
        if (node is not JsonObject root)
        {
            return node?.Deserialize<Root>(WithoutThisConverter(options));
        }

        if (root[nameof(Root.Configurations)] is JsonObject configurations)
        {
            foreach (var (_, configNode) in configurations)
            {
                if (configNode is not JsonObject profile ||
                    profile[nameof(SpecificConfig.Gui)] is not JsonObject gui ||
                    gui[nameof(Gui.ConnectSettings)] is not JsonObject connectSettings)
                {
                    continue;
                }

                if (!IsRemovedMaaFwAdb(connectSettings[nameof(ConnectSettings.TouchMode)]))
                {
                    continue;
                }

                var fallback = IsAvdConnectConfig(connectSettings[nameof(ConnectSettings.Config)])
                    ? nameof(TouchMode.MaaTouch)
                    : nameof(TouchMode.MiniTouch);
                connectSettings[nameof(ConnectSettings.TouchMode)] = fallback;
            }
        }

        return root.Deserialize<Root>(WithoutThisConverter(options));
    }

    public override void Write(Utf8JsonWriter writer, Root value, JsonSerializerOptions options) =>
        JsonSerializer.Serialize(writer, value, WithoutThisConverter(options));

    private static bool IsRemovedMaaFwAdb(JsonNode? node)
    {
        if (node is not JsonValue value)
        {
            return false;
        }

        if (value.TryGetValue<string>(out var str))
        {
            return string.Equals(str, RemovedMaaFwAdbName, StringComparison.OrdinalIgnoreCase);
        }

        return value.TryGetValue<long>(out var num) && num == RemovedMaaFwAdbValue;
    }

    private static bool IsAvdConnectConfig(JsonNode? node)
    {
        if (node is not JsonValue value)
        {
            return false;
        }

        if (value.TryGetValue<string>(out var str))
        {
            return string.Equals(str, nameof(ConnectConfig.AVD), StringComparison.OrdinalIgnoreCase);
        }

        return value.TryGetValue<long>(out var num) && num == (long)ConnectConfig.AVD;
    }

    private static JsonSerializerOptions WithoutThisConverter(JsonSerializerOptions options)
    {
        var copy = new JsonSerializerOptions(options);
        for (var index = copy.Converters.Count - 1; index >= 0; --index)
        {
            if (copy.Converters[index] is TouchModeMigrationConverter)
            {
                copy.Converters.RemoveAt(index);
            }
        }

        return copy;
    }
}
