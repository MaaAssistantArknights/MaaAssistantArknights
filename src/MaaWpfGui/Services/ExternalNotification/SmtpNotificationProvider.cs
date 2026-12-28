// <copyright file="SmtpNotificationProvider.cs" company="MaaAssistantArknights">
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
using System.Globalization;
using System.IO;
using System.Net;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using MaaWpfGui.Constants;
using MaaWpfGui.Helper;
using MaaWpfGui.Models.ExternalNotification;
using MaaWpfGui.Services.Notification;
using MailKit.Net.Smtp;
using MimeKit;
using Serilog;

namespace MaaWpfGui.Services.ExternalNotification;

/// <inheritdoc />
public partial class SmtpNotificationProvider(SmtpConfig smtp) : IExternalNotificationProvider
{
    private const string FallbackEmailTemplate = "<!DOCTYPE html><html lang=\"{lang}\"><body><h1>{title}</h1><p>{content}</p></body></html>";

    private static readonly ILogger _logger = Log.ForContext<SmtpNotificationProvider>();
    private static readonly string _emailTemplate = LoadEmailTemplate();
    private static readonly byte[] _logoBytes = LoadLogoBytes();

    [GeneratedRegex(@"\[(.*?)\]\[(.*?)\]([\s\S]*?)(?=\n\[|$)")]
    private static partial Regex ContentRegex();

    [GeneratedRegex(@"\{([a-zA-Z]+)\}")]
    private static partial Regex TemplateTokenRegex();

    private static string ProcessContent(string content)
    {
        var matches = ContentRegex().Matches(content);
        if (matches.Count == 0)
        {
            return WebUtility.HtmlEncode(content);
        }

        var resultContent = new StringBuilder(content.Length);
        int lastIndex = 0;

        foreach (Match match in matches)
        {
            if (match.Index > lastIndex)
            {
                resultContent.Append(WebUtility.HtmlEncode(content[lastIndex..match.Index]));
            }

            string time = match.Groups[1].Value;
            string colorCode = match.Groups[2].Value;
            string contentText = match.Groups[3].Value;

            if (!TryResolveLogStyle(colorCode, out var cssClass, out var lightColor))
            {
                resultContent.Append(WebUtility.HtmlEncode(match.Value));
            }
            else
            {
                resultContent.Append($"<span class='log-trace' style='color:#6e7681;'>{WebUtility.HtmlEncode(time)}  </span><span class='{cssClass}' style='color:{lightColor};'>{WebUtility.HtmlEncode(contentText)}</span>");
            }

            lastIndex = match.Index + match.Length;
        }

        if (lastIndex < content.Length)
        {
            resultContent.Append(WebUtility.HtmlEncode(content[lastIndex..]));
        }

        return resultContent.ToString();

        static bool TryResolveLogStyle(string colorCode, out string cssClass, out string lightColor)
        {
            (cssClass, lightColor) = colorCode switch
            {
                UiLogColor.Trace or UiLogColor.RobotOperator or UiLogColor.Star1OperatorPotentialFull or UiLogColor.ExplorationAbandonedIS => ("log-trace", "#6e7681"),
                UiLogColor.Text or UiLogColor.Message or UiLogColor.Star1Operator => ("log-text", "#26292f"),
                UiLogColor.Info or UiLogColor.BoskyLegendIS or UiLogColor.EventIS => ("log-info", "#0b7285"),
                UiLogColor.Success or UiLogColor.SuccessIS or UiLogColor.TraderIS or UiLogColor.BoskyOmissionsIS => ("log-success", "#1f883d"),
                UiLogColor.Error or UiLogColor.BossIS or UiLogColor.EmergencyIS => ("log-error", "#cf222e"),
                UiLogColor.Warning or UiLogColor.Star5Operator or UiLogColor.Star5OperatorPotentialFull or UiLogColor.TruthIS or UiLogColor.BoskyDoubtsIS => ("log-warning", "#9a6700"),
                UiLogColor.RareOperator or UiLogColor.Star6Operator or UiLogColor.Star6OperatorPotentialFull or UiLogColor.Rainbow or UiLogColor.CombatIS or UiLogColor.BoskyOldShopIS or UiLogColor.BoskyPlaytimeIS => ("log-rare", "#c25900"),
                UiLogColor.Download or UiLogColor.Star4Operator or UiLogColor.Star4OperatorPotentialFull or UiLogColor.LdSpecialScreenshot or UiLogColor.BoskySchemeIS => ("log-purple", "#6f42c1"),
                UiLogColor.Star2Operator or UiLogColor.Star2OperatorPotentialFull => ("log-lime", "#5c8a00"),
                UiLogColor.Star3Operator or UiLogColor.Star3OperatorPotentialFull or UiLogColor.MuMuSpecialScreenshot or UiLogColor.SafehouseIS => ("log-blue", "#0969da"),
                _ => (null, null),
            };

            return cssClass is not null;
        }
    }

    public Task<bool> SendAsync(string title, string content) => SendAsync(title, content, null);

    public async Task<bool> SendAsync(string title, string content, NotificationKind? kind)
    {
        var smtpServer = smtp.Server;
        var smtpPortValid = int.TryParse(smtp.Port, out var smtpPort);
        var smtpUser = smtp.Username;
        var smtpPassword = smtp.Password;
        var smtpUseSsl = smtp.UseSsl;
        var smtpRequiresAuthentication = smtp.RequiresAuthentication;

        if (string.IsNullOrEmpty(smtpServer) || smtpPortValid is false)
        {
            _logger.Error("Failed to send Email notification, invalid SMTP configuration");
            return false;
        }

        var emailFrom = smtp.From;
        var emailTo = smtp.To;

        if (string.IsNullOrWhiteSpace(emailFrom) || string.IsNullOrWhiteSpace(emailTo))
        {
            _logger.Error("Failed to send Email notification, sender or recipient is empty");
            return false;
        }

        if (smtpRequiresAuthentication && (string.IsNullOrWhiteSpace(smtpUser) || string.IsNullOrWhiteSpace(smtpPassword)))
        {
            _logger.Error("Failed to send Email notification, authentication is enabled but credentials are incomplete");
            return false;
        }

        title = (title ?? string.Empty).Replace("\r", string.Empty).Replace("\n", string.Empty);
        content = ProcessContent((content ?? string.Empty).Replace("\r", string.Empty)).Replace("\n", "<br/>");
        string body = BuildEmailBody(title, content, kind);

        try
        {
            var message = new MimeMessage();
            message.From.Add(MailboxAddress.Parse(emailFrom));
            message.To.AddRange(InternetAddressList.Parse(emailTo));
            message.Subject = title;
            message.Body = BuildMessageBody(body);

            using var client = new SmtpClient();
            await client.ConnectAsync(smtpServer, smtpPort, smtpUseSsl);

            if (smtpRequiresAuthentication)
            {
                await client.AuthenticateAsync(smtpUser, smtpPassword);
            }

            await client.SendAsync(message);
            await client.DisconnectAsync(true);
            _logger.Information("Successfully sent Email notification to {EmailTo}", emailTo);
            return true;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to send Email notification to {EmailTo}", emailTo);
        }

        return false;
    }

    private static string BuildEmailBody(string title, string content, NotificationKind? kind)
    {
        var (chipColor, chipText) = kind switch
        {
            NotificationKind.TaskComplete => ("#1f883d", LocalizationHelper.GetString("ExternalNotification.Email.ChipTaskComplete")),
            NotificationKind.TaskError or NotificationKind.TaskCompleteWithErrors => ("#d1242f", LocalizationHelper.GetString("ExternalNotification.Email.ChipTaskError")),
            NotificationKind.Stalled => ("#9a6700", LocalizationHelper.GetString("ExternalNotification.Email.ChipStalled")),
            _ => ("#111214", LocalizationHelper.GetString("ExternalNotification.Email.ChipNotification")),
        };

        var lang = WebUtility.HtmlEncode(LocalizationHelper.CurrentCulture ?? "en-us");
        var pageTitle = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.PageTitle"));
        var encodedChipText = WebUtility.HtmlEncode(chipText);
        var time = WebUtility.HtmlEncode(DateTime.Now.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture));
        var greeting = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.Hello"));
        var encodedTitle = WebUtility.HtmlEncode(title);
        var footerLineOne = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.FooterLineOne"));
        var footerLineTwo = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.FooterLineTwo"));
        var officialSite = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.LinkOfficialSite"));
        var copilotSite = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.LinkCopilotSite"));
        var externalNotification = WebUtility.HtmlEncode(LocalizationHelper.GetString("ExternalNotification.Email.ExternalNotification"));

        return TemplateTokenRegex().Replace(_emailTemplate, match => match.Groups[1].Value switch
        {
            "lang" => lang,
            "pageTitle" => pageTitle,
            "chipColor" => chipColor,
            "chipText" => encodedChipText,
            "time" => time,
            "greeting" => greeting,
            "title" => encodedTitle,
            "content" => content,
            "footerLineOne" => footerLineOne,
            "footerLineTwo" => footerLineTwo,
            "officialSite" => officialSite,
            "copilotSite" => copilotSite,
            "externalNotification" => externalNotification,
            _ => match.Value,
        });
    }

    private static MimeEntity BuildMessageBody(string htmlBody)
    {
        var bodyBuilder = new BodyBuilder
        {
            HtmlBody = htmlBody,
        };
        if (_logoBytes.Length > 0)
        {
            var logo = bodyBuilder.LinkedResources.Add("maa-logo.png", _logoBytes, ContentType.Parse("image/png"));
            logo.ContentId = "maa-logo";
            logo.ContentDisposition = new ContentDisposition(ContentDisposition.Inline);
        }

        return bodyBuilder.ToMessageBody();
    }

    private static string LoadEmailTemplate()
    {
        var assembly = typeof(SmtpNotificationProvider).Assembly;
        using var stream = assembly.GetManifestResourceStream(typeof(SmtpNotificationProvider), "SmtpEmailTemplate.html");
        if (stream is null)
        {
            _logger.Error("Failed to load embedded SMTP email template resource");
            return FallbackEmailTemplate;
        }

        using var reader = new StreamReader(stream, Encoding.UTF8);
        return reader.ReadToEnd();
    }

    private static byte[] LoadLogoBytes()
    {
        var assembly = typeof(SmtpNotificationProvider).Assembly;
        using var stream = assembly.GetManifestResourceStream(typeof(SmtpNotificationProvider), "SmtpEmailLogo.png");
        if (stream is null)
        {
            _logger.Error("Failed to load embedded SMTP email logo resource");
            return [];
        }

        using var memoryStream = new MemoryStream();
        stream.CopyTo(memoryStream);
        return memoryStream.ToArray();
    }
}
