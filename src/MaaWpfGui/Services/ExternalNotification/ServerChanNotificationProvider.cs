// <copyright file="ServerChanNotificationProvider.cs" company="MaaAssistantArknights">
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

using System;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using MaaWpfGui.Models.ExternalNotification;
using MaaWpfGui.Services.Web;
using MaaWpfGui.ViewModels.UI;
using Serilog;

namespace MaaWpfGui.Services.ExternalNotification;

public class ServerChanNotificationProvider(IHttpService httpService, ServerChanConfig serverChan) : IExternalNotificationProvider
{
    private readonly ILogger _logger = Log.ForContext<ServerChanNotificationProvider>();

    public async Task<bool> SendAsync(string title, string content)
    {
        // 去掉 title 中的换行符
        title = title.Replace("\n", string.Empty);

        // 确保 title 的长度不超过 32 个字符
        if (title.Length > 32)
        {
            title = title[..32]; // 截取前 32 个字符
        }

        var sendKey = serverChan.SendKey;

        try
        {
            var url = ConstructUrl(sendKey);
            var postData = $"text={Uri.EscapeDataString(title)}&desp={Uri.EscapeDataString(content)}";

            // sendKey 在 path 中，日志须截断到域名，避免随日志泄漏
            var response = await httpService.PostAsync(new(url), new StringContent(postData, Encoding.UTF8, "application/x-www-form-urlencoded"), uriPartial: UriPartial.Authority);
            var responseContent = await response.Content.ReadAsStringAsync();

            var responseRoot = JsonDocument.Parse(responseContent).RootElement;
            if (responseRoot.TryGetProperty("code", out var codeElement) && codeElement.TryGetInt32(out var code))
            {
                if (code == 0)
                {
                    return true;
                }

                _logger.Warning("Failed to send ServerChan notification, code: {Value}", code);
            }
            else
            {
                _logger.Warning("Failed to send ServerChan notification, unknown response: {ResponseContent}", responseContent);
            }
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Exception occurred while sending ServerChan notification.");
        }

        return false;
    }

    private static string ConstructUrl(string sendKey)
    {
        var trimmedKey = sendKey?.Trim() ?? string.Empty;
        if (string.IsNullOrEmpty(trimmedKey))
        {
            throw new ArgumentException("Invalid ServerChan send key: key is empty.");
        }

        if (trimmedKey.StartsWith("scx-", StringComparison.Ordinal))
        {
            // Server酱 Max
            var maxMatch = Regex.Match(trimmedKey, @"^scx-([1-9][0-9]{0,19})-(.+)$");
            if (!maxMatch.Success)
            {
                throw new ArgumentException("Invalid key format for ServerChan Max.");
            }

            var uid = maxMatch.Groups[1].Value;
            return $"https://{uid}.max.ft07.com/{trimmedKey}.send";
        }

        if (trimmedKey.StartsWith("sctp", StringComparison.Ordinal))
        {
            // Server酱3
            var match = Regex.Match(trimmedKey, @"^sctp(\d+)t");
            if (!match.Success)
            {
                throw new ArgumentException("Invalid key format for sctp.");
            }

            var num = match.Groups[1].Value;
            return $"https://{num}.push.ft07.com/send/{trimmedKey}.send";
        }

        return $"https://sctapi.ftqq.com/{trimmedKey}.send";
    }
}
