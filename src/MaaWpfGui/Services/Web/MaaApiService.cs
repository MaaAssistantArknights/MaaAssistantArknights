// <copyright file="MaaApiService.cs" company="MaaAssistantArknights">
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
using System.IO;
using System.Threading.Tasks;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Serilog;

namespace MaaWpfGui.Services.Web;

public class MaaApiService : IMaaApiService
{
    private static readonly ILogger _logger = Log.ForContext<MaaApiService>();
    private static readonly string _cacheDir = PathsHelper.CacheDir;

    public async Task<(bool Cached, JObject? Response)> RequestMaaApiWithCache(string api, bool allowFallbackToCache = true)
    {
        return await RequestWithFallback(api, MaaUrls.MaaApi, MaaUrls.MaaApi2, allowFallbackToCache);
    }

    private async Task<(bool Cached, JObject? Response)> RequestWithFallback(string api, string primaryBaseUrl, string? fallbackBaseUrl = null, bool allowFallbackToCache = true)
    {
        // 没有备用地址才会直接使用缓存
        var result = await TryRequest(api, primaryBaseUrl, string.IsNullOrEmpty(fallbackBaseUrl) && allowFallbackToCache);
        if (result.Response != null || string.IsNullOrEmpty(fallbackBaseUrl))
        {
            return result;
        }

        return await TryRequest(api, fallbackBaseUrl, allowFallbackToCache);
    }

    private static async Task<(bool Cached, JObject? Response)> TryRequest(string api, string baseUrl, bool allowFallbackToCache = true)
    {
        var url = baseUrl + api;
        var cachePath = GetCachePath(api, baseUrl);
        using var response = await ETagCache.FetchResponseWithEtag(url, !File.Exists(cachePath));
        if (response?.StatusCode == System.Net.HttpStatusCode.NotModified)
        {
            var cache = LoadApiCacheFile(cachePath);
            return (cache != null, cache);
        }

        if (response == null || response.StatusCode != System.Net.HttpStatusCode.OK)
        {
            if (!allowFallbackToCache)
            {
                return (false, null);
            }

            var cache = LoadApiCacheFile(cachePath);
            return (cache != null, cache);
        }

        var body = await HttpResponseHelper.GetStringAsync(response);
        if (string.IsNullOrEmpty(body))
        {
            var cache = LoadApiCacheFile(cachePath);
            return (cache != null, cache);
        }

        try
        {
            var json = (JObject?)JsonConvert.DeserializeObject(body);
            string? directoryPath = Path.GetDirectoryName(cachePath);

            if (!Directory.Exists(directoryPath))
            {
                Directory.CreateDirectory(directoryPath!);
            }

            await File.WriteAllTextAsync(cachePath, body);
            ETagCache.Set(response, url);

            return (false, json);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to request MaaApi {Url}", url);
            return (false, null);
        }
    }

    public JObject? LoadApiCache(string api)
    {
        return LoadApiCacheFile(GetCachePath(api, MaaUrls.MaaApi));
    }

    private static string GetCachePath(string api, string baseUrl)
    {
        var path = Path.Combine(_cacheDir, api);
        return baseUrl == MaaUrls.MaaApi ? path : path + ".api2";
    }

    private static JObject? LoadApiCacheFile(string cache)
    {
        if (!File.Exists(cache))
        {
            return null;
        }

        try
        {
            return (JObject?)JsonConvert.DeserializeObject(File.ReadAllText(cache));
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to load MaaApi cache file {CachePath}", cache);
            return null;
        }
    }
}
