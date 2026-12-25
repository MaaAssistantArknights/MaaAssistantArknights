// <copyright file="MaaUrls.cs" company="MaaAssistantArknights">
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

using MaaWpfGui.Helper;

namespace MaaWpfGui.Constants;

public static class MaaUrls
{
    public const string MaaPlus = "https://maa.plus";

    public const string Bilibili = "https://space.bilibili.com/3493274731940507";

    public const string BilibiliVideo = "https://www.bilibili.com/video/";

    public const string GitHub = "https://github.com/MaaAssistantArknights/MaaAssistantArknights";

    public const string GitHubApi = "https://api.github.com";

    public const string GitHubTokenSettings = "https://github.com/settings/tokens/new?description=MAA%20Update";

    public const string ResourceRepository = "https://github.com/MaaAssistantArknights/MaaResource";

    public const string GitHubIssues = "https://github.com/MaaAssistantArknights/MaaAssistantArknights/issues";

    // 用户协议全文（与官网页脚链接一致）
    public const string UserAgreement = "https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/terms-of-service.md";

    public const string Telegram = "https://t.me/+Mgc2Zngr-hs3ZjU1";

    public const string Discord = "https://discord.gg/23DfZ9uA4V";

    public const string PrtsPlus = "https://prts.plus";

    public const string YituliuOpenApiOperatorInfo = "https://backend.yituliu.cn/open-api/operator/info";

    // 一图流个人中心（第三方 API Token 生成处）
    public const string YituliuAccountHome = "https://ark.yituliu.cn/account/home";

    public const string PrtsPlusCopilotQuery = "https://prts.maa.plus/copilot/query";

    public const string PrtsPlusCopilotGet = "https://prts.maa.plus/copilot/get/";

    public const string PrtsPlusCopilotRating = "https://prts.maa.plus/copilot/rating";

    public const string PrtsPlusCopilotSetGet = "https://prts.maa.plus/set/get?id=";

    public const string MapPrts = "https://map.ark-nights.com/areas?coord_override=maa";

    // 明日方舟工具箱（精英材料计算，可在线编辑培养计划）
    public const string ArknightsToolbox = "https://arkntools.app/#/material";

    public const string MaaApi = "https://api.maa.plus/MaaAssistantArknights/api/";
    public const string MaaApi2 = "https://api2.maa.plus/MaaAssistantArknights/api/";

    public const string QqGroups = "https://api.maa.plus/MaaAssistantArknights/api/qqgroup/index.html?platform=windows";

    public const string QqChannel = "https://pd.qq.com/s/4j1ju9z47";

    public const string GoogleAdbDownloadUrl = "https://dl.google.com/android/repository/platform-tools-latest-windows.zip";
    public const string AdbMaaMirrorDownloadUrl = "https://api.maa.plus/MaaAssistantArknights/api/binaries/adb-windows.zip";
    public const string AdbMaaMirror2DownloadUrl = "https://api2.maa.plus/MaaAssistantArknights/api/binaries/adb-windows.zip";
    public const string GoogleAdbFilename = "adb-windows.zip";

    private static string Language => LocalizationHelper.CurrentCulture;

    private const string MaaDocs = "https://docs.maa.plus";

    // 常见问题
    public static string HelpUri => $"{MaaDocs}/{Language}/manual/faq.html";

    // YostarEN resolution info
    public static string YostarENResolution => $"{MaaDocs}/{Language}/";

    // 外服适配教程
    public static string OverseasAdaptation => $"{MaaDocs}/{Language}/develop/overseas-client-adaptation.html";

    // 基建排班协议文档
    public static string CustomInfrastGenerator => $"{MaaDocs}/{Language}/protocol/base-scheduling-schema.html";

    // 远程控制协议文档
    public static readonly string RemoteControlDocument = $"{MaaDocs}/{Language}/protocol/remote-control-schema.html";

    public static string NewIssueUri => Language switch {
        "zh-cn" => $"{GitHubIssues}/new?assignees=&labels=bug&template=cn-bug-report.yaml",
        "zh-tw" => $"{GitHubIssues}/new?assignees=&labels=bug&template=cn-bug-report.yaml",
        _ => $"{GitHubIssues}/new?assignees=&labels=bug&template=en-bug-report.yaml",
    };

    // 资源更新更新源
    public const string GithubResourceUpdate = "https://github.com/MaaAssistantArknights/MaaResource/archive/refs/heads/main.zip";

    // MirrorChyan
    public const string MirrorChyanDomain = "https://mirrorchyan.com";
    public const string MirrorChyanWebsite = $"{MirrorChyanDomain}?source=maawpfgui-settings";
    public const string MirrorChyanAppUpdate = $"{MirrorChyanDomain}/api/resources/MAA/latest";
    public const string MirrorChyanResourceUpdate = $"{MirrorChyanDomain}/api/resources/MaaResource/latest";
    public const string MirrorChyanManualUpdate = $"{MirrorChyanDomain}/zh/projects?rid=MAA&source=maawpfgui-manualupdate";

    // 企鹅物流
    public const string PenguinIoDomain = "https://penguin-stats.io";
    public static readonly string[] PenguinBackupDomains =
    [
        /*"https://penguin-stats.alvorna.com",*/
        "https://penguin-stats.cn"
    ];
}
