// <copyright file="OcrCompatTestService.cs" company="MaaAssistantArknights">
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
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Constants.Enums;
using MaaWpfGui.Extensions;
using MaaWpfGui.Helper;
using MaaWpfGui.Main;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Serilog;
using Windows.Win32;
using Windows.Win32.Foundation;
using Windows.Win32.System.JobObjects;

namespace MaaWpfGui.Services;

/// <summary>
/// 在隔离无窗体子进程中执行 OCR 显卡与推理后端兼容性测试。
/// </summary>
public static class OcrCompatTestService
{
    public const string HeadlessWorkerArg = "--ocr-compat-test";

    private static readonly ILogger _logger = Log.ForContext(typeof(OcrCompatTestService));
    private static readonly TimeSpan DefaultTimeout = TimeSpan.FromSeconds(60);

    public enum TestVerdict
    {
        Passed,
        FallbackToCpu,
        RecognitionFailed,
        ProcessCrashed,
        TimedOut,
        Cancelled,
        SetupError,
    }

    public static bool TryHandleHeadlessWorker(string[] args, out int exitCode)
    {
        exitCode = 0;
        int flagIndex = Array.FindIndex(args, a => string.Equals(a, HeadlessWorkerArg, StringComparison.OrdinalIgnoreCase));
        if (flagIndex < 0)
        {
            return false;
        }

        if (flagIndex + 1 >= args.Length || string.IsNullOrWhiteSpace(args[flagIndex + 1]))
        {
            WriteWorkerEvent(new JObject
            {
                ["type"] = "error",
                ["message"] = "missing request file path",
            });
            exitCode = 2;
            return true;
        }

        exitCode = RunHeadlessWorker(args[flagIndex + 1]);
        return true;
    }

    public static async Task<TestReport> RunTestAsync(
        GpuOption gpuOption,
        InferenceBackend backend,
        ClientType clientType,
        IProgress<TestProgress>? progress,
        CancellationToken cancellationToken)
    {
        bool useGpu = gpuOption is GpuOption.EnableOption;
        string gpuSelector = string.Empty;
        string gpuDisplayName = gpuOption.ToString() ?? string.Empty;
        string driverInfo = string.Empty;
        bool isDeprecated = gpuOption.IsDeprecated;

        if (gpuOption is GpuOption.EnableOption enableOption)
        {
            gpuSelector = backend switch
            {
                InferenceBackend.WebGPU => $"webgpu:{enableOption.DeviceSelector}",
                InferenceBackend.DirectML => $"directml:{enableOption.DeviceSelector}",
                _ => enableOption.DeviceSelector,
            };
            if (enableOption.GpuInfo is { } info)
            {
                gpuDisplayName = info.Description;
                string ver = string.IsNullOrWhiteSpace(info.DriverVersion) ? "Unknown" : info.DriverVersion;
                string date = info.DriverDate?.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture) ?? "Unknown";
                driverInfo = $"{ver} ({date})";
            }
        }

        string clientKey = clientType.ToCustomString();
        string globalClient = clientType is ClientType.Official or ClientType.Bilibili
            ? string.Empty
            : clientKey;
        string clientTypeName = clientType.ToString();

        if (cancellationToken.IsCancellationRequested)
        {
            return CreateCancelledReport(
                useGpu,
                gpuDisplayName,
                gpuSelector,
                driverInfo,
                isDeprecated,
                backend,
                clientTypeName);
        }

        string manifestPath = Path.Combine(PathsHelper.ResourceDir, "ocr_compat", "cases.json");
        if (!File.Exists(manifestPath))
        {
            return CreateSetupErrorReport(
                useGpu,
                gpuDisplayName,
                gpuSelector,
                driverInfo,
                isDeprecated,
                backend,
                clientTypeName,
                $"Manifest not found: {manifestPath}");
        }

        List<CaseDefinition> selectedCases;
        try
        {
            var manifest = JsonConvert.DeserializeObject<Manifest>(
                await File.ReadAllTextAsync(manifestPath, Encoding.UTF8, cancellationToken).ConfigureAwait(false));
            if (manifest is null || manifest.Cases.Count == 0)
            {
                return CreateSetupErrorReport(
                    useGpu,
                    gpuDisplayName,
                    gpuSelector,
                    driverInfo,
                    isDeprecated,
                    backend,
                    clientTypeName,
                    "Manifest contains no test cases.");
            }

            selectedCases = FilterCasesForClient(manifest.Cases, clientKey);
            if (selectedCases.Count == 0)
            {
                return CreateSetupErrorReport(
                    useGpu,
                    gpuDisplayName,
                    gpuSelector,
                    driverInfo,
                    isDeprecated,
                    backend,
                    clientTypeName,
                    $"No test cases matched client: {clientTypeName}");
            }
        }
        catch (OperationCanceledException)
        {
            return CreateCancelledReport(
                useGpu,
                gpuDisplayName,
                gpuSelector,
                driverInfo,
                isDeprecated,
                backend,
                clientTypeName);
        }
        catch (Exception ex)
        {
            _logger.Error(ex, "Failed to load OCR compatibility manifest");
            return CreateSetupErrorReport(
                useGpu,
                gpuDisplayName,
                gpuSelector,
                driverInfo,
                isDeprecated,
                backend,
                clientTypeName,
                ex.Message);
        }

        string? exePath = Environment.ProcessPath;
        if (string.IsNullOrWhiteSpace(exePath) || !File.Exists(exePath))
        {
            return CreateSetupErrorReport(
                useGpu,
                gpuDisplayName,
                gpuSelector,
                driverInfo,
                isDeprecated,
                backend,
                clientTypeName,
                "Cannot locate current executable path.");
        }

        string tempRoot = Path.Combine(Path.GetTempPath(), $"maa-ocr-compat-{Guid.NewGuid():N}");
        Directory.CreateDirectory(tempRoot);
        string requestFile = Path.Combine(tempRoot, "request.json");
        string workerUserDir = Path.Combine(tempRoot, "user");
        Directory.CreateDirectory(workerUserDir);

        try
        {
            var workerRequest = new WorkerRequest
            {
                ResourceDir = PathsHelper.ResourceDir,
                UserDir = workerUserDir,
                GlobalClient = globalClient,
                UseGpu = useGpu,
                GpuSelector = gpuSelector,
                Cases = selectedCases,
            };

            await File.WriteAllTextAsync(
                requestFile,
                JsonConvert.SerializeObject(workerRequest, Formatting.Indented),
                new UTF8Encoding(false),
                cancellationToken).ConfigureAwait(false);

            var caseMap = selectedCases.ToDictionary(c => c.Id, StringComparer.Ordinal);
            var caseResults = new List<CaseResult>();
            string wordBackend = string.Empty;
            string charBackend = string.Empty;
            bool fellBackToCpu = false;
            string fallbackReason = string.Empty;
            string workerError = string.Empty;
            bool receivedDone = false;
            bool doneOk = false;

            var psi = new ProcessStartInfo
            {
                FileName = exePath,
                WorkingDirectory = AppContext.BaseDirectory,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8,
            };
            psi.ArgumentList.Add(HeadlessWorkerArg);
            psi.ArgumentList.Add(requestFile);

            using var process = new Process { StartInfo = psi };
            if (!process.Start())
            {
                return CreateSetupErrorReport(
                    useGpu,
                    gpuDisplayName,
                    gpuSelector,
                    driverInfo,
                    isDeprecated,
                    backend,
                    clientTypeName,
                    "Failed to start OCR compatibility test worker process.");
            }

            // 绑定 KILL_ON_JOB_CLOSE，避免父进程关闭或异常终止时卡在驱动调用中的测试子进程残留锁文件
            using var workerJob = ChildProcessJob.TryAttach(process);

            using var timeoutCts = new CancellationTokenSource(DefaultTimeout);
            using var linkedCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, timeoutCts.Token);

            var stderrTask = process.StandardError.ReadToEndAsync(linkedCts.Token);

            try
            {
                while (true)
                {
                    string? line = await process.StandardOutput.ReadLineAsync(linkedCts.Token).ConfigureAwait(false);
                    if (line is null)
                    {
                        break;
                    }

                    if (string.IsNullOrWhiteSpace(line) || line[0] != '{')
                    {
                        continue;
                    }

                    JObject evt;
                    try
                    {
                        evt = JObject.Parse(line);
                    }
                    catch (JsonException)
                    {
                        continue;
                    }

                    string? type = evt["type"]?.Value<string>();
                    if (string.Equals(type, "item", StringComparison.Ordinal))
                    {
                        if (evt["details"] is JObject details)
                        {
                            var result = EvaluateItem(details, caseMap);
                            caseResults.Add(result);

                            if (result.UseCharModel)
                            {
                                charBackend = result.ActiveBackend;
                            }
                            else
                            {
                                wordBackend = result.ActiveBackend;
                            }

                            if (result.FellBackToCpu)
                            {
                                fellBackToCpu = true;
                                if (string.IsNullOrEmpty(fallbackReason) && !string.IsNullOrEmpty(result.FallbackReason))
                                {
                                    fallbackReason = result.FallbackReason;
                                }
                            }

                            progress?.Report(new TestProgress
                            {
                                Completed = caseResults.Count,
                                Total = selectedCases.Count,
                                CurrentCaseId = result.Id,
                            });
                        }
                    }
                    else if (string.Equals(type, "summary", StringComparison.Ordinal))
                    {
                        if (evt["details"] is JObject summary)
                        {
                            ApplyRuntimeStatus(summary["word_ocr"] as JObject, ref wordBackend, ref fellBackToCpu, ref fallbackReason);
                            ApplyRuntimeStatus(summary["char_ocr"] as JObject, ref charBackend, ref fellBackToCpu, ref fallbackReason);
                        }
                    }
                    else if (string.Equals(type, "error", StringComparison.Ordinal))
                    {
                        workerError = evt["message"]?.Value<string>() ?? "Unknown worker error";
                    }
                    else if (string.Equals(type, "done", StringComparison.Ordinal))
                    {
                        receivedDone = true;
                        doneOk = evt["ok"]?.Value<bool>() ?? false;
                    }
                }

                await process.WaitForExitAsync(linkedCts.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                TryKillProcess(process);
                try
                {
                    // Kill 为异步请求，短暂等待进程退出以释放临时目录中的日志与句柄
                    await process.WaitForExitAsync(CancellationToken.None)
                        .WaitAsync(TimeSpan.FromSeconds(3))
                        .ConfigureAwait(false);
                }
                catch
                {
                    // 超时或进程状态异常时继续收尾，不阻塞取消返回
                }

                try
                {
                    await stderrTask.WaitAsync(TimeSpan.FromSeconds(1)).ConfigureAwait(false);
                }
                catch
                {
                    // 若仍未结束则挂接故障观察，避免进程释放后触发 UnobservedTaskException
                    _ = stderrTask.ContinueWith(
                        static t => _ = t.Exception,
                        CancellationToken.None,
                        TaskContinuationOptions.OnlyOnFaulted,
                        TaskScheduler.Default);
                }

                string logExcerpt = ReadCoreLogExcerpt(workerUserDir);
                bool isTimeout = !cancellationToken.IsCancellationRequested && timeoutCts.IsCancellationRequested;
                return new TestReport
                {
                    Verdict = isTimeout ? TestVerdict.TimedOut : TestVerdict.Cancelled,
                    UseGpu = useGpu,
                    GpuDisplayName = gpuDisplayName,
                    GpuSelector = gpuSelector,
                    DriverInfo = driverInfo,
                    IsDeprecatedGpu = isDeprecated,
                    RequestedBackend = backend,
                    WordActualBackend = wordBackend,
                    CharActualBackend = charBackend,
                    FellBackToCpu = fellBackToCpu,
                    FallbackReason = fallbackReason,
                    ClientTypeName = clientTypeName,
                    TotalCases = selectedCases.Count,
                    PassedCases = caseResults.Count(c => c.Passed),
                    ErrorDetail = isTimeout ? $"Timed out after {DefaultTimeout.TotalSeconds:0}s" : string.Empty,
                    CoreLogExcerpt = logExcerpt,
                    Cases = caseResults,
                };
            }

            string stderrText = string.Empty;
            try
            {
                stderrText = await stderrTask.ConfigureAwait(false);
            }
            catch
            {
                // 进程退出或取消时忽略 stderr 读取异常
            }

            int exitCode = process.ExitCode;
            string coreLogExcerpt = ReadCoreLogExcerpt(workerUserDir);
            int passedCount = caseResults.Count(c => c.Passed);

            TestVerdict verdict = DetermineVerdict(
                useGpu,
                backend,
                selectedCases.Count,
                caseResults,
                wordBackend,
                charBackend,
                ref fellBackToCpu,
                ref fallbackReason,
                receivedDone,
                doneOk,
                exitCode,
                workerError);

            string errorDetail = workerError;
            if (string.IsNullOrEmpty(errorDetail) && verdict == TestVerdict.ProcessCrashed)
            {
                errorDetail = $"Worker exited unexpectedly with code 0x{unchecked((uint)exitCode):X8}";
                if (!string.IsNullOrWhiteSpace(stderrText))
                {
                    errorDetail += Environment.NewLine + stderrText.Trim();
                }
            }
            else if (string.IsNullOrEmpty(errorDetail) && verdict == TestVerdict.SetupError)
            {
                errorDetail = "OCR evaluation failed before running test cases.";
            }

            return new TestReport
            {
                Verdict = verdict,
                UseGpu = useGpu,
                GpuDisplayName = gpuDisplayName,
                GpuSelector = gpuSelector,
                DriverInfo = driverInfo,
                IsDeprecatedGpu = isDeprecated,
                RequestedBackend = backend,
                WordActualBackend = wordBackend,
                CharActualBackend = charBackend,
                FellBackToCpu = fellBackToCpu,
                FallbackReason = fallbackReason,
                ClientTypeName = clientTypeName,
                TotalCases = selectedCases.Count,
                PassedCases = passedCount,
                ExitCode = exitCode,
                ErrorDetail = errorDetail,
                CoreLogExcerpt = coreLogExcerpt,
                Cases = caseResults,
            };
        }
        catch (OperationCanceledException)
        {
            return CreateCancelledReport(
                useGpu,
                gpuDisplayName,
                gpuSelector,
                driverInfo,
                isDeprecated,
                backend,
                clientTypeName,
                selectedCases.Count);
        }
        finally
        {
            try
            {
                Directory.Delete(tempRoot, recursive: true);
            }
            catch (Exception ex)
            {
                _logger.Debug(ex, "Failed to clean OCR compat temp directory {TempRoot}", tempRoot);
            }
        }
    }

    public static string BuildDiagnosticText(TestReport report)
    {
        var sb = new StringBuilder();
        sb.AppendLine("=== MAA OCR Compatibility Test Report ===");
        sb.AppendLine(CultureInfo.InvariantCulture, $"Time: {report.Timestamp:yyyy-MM-dd HH:mm:ss}");
        sb.AppendLine(CultureInfo.InvariantCulture, $"Verdict: {report.Verdict}");
        sb.AppendLine(CultureInfo.InvariantCulture, $"Client: {report.ClientTypeName}");
        sb.AppendLine(CultureInfo.InvariantCulture, $"GPU Enabled: {report.UseGpu}");
        sb.AppendLine(CultureInfo.InvariantCulture, $"GPU Device: {report.GpuDisplayName}");
        if (!string.IsNullOrWhiteSpace(report.GpuSelector))
        {
            sb.AppendLine(CultureInfo.InvariantCulture, $"GPU Selector: {report.GpuSelector}");
        }

        if (!string.IsNullOrWhiteSpace(report.DriverInfo))
        {
            sb.AppendLine(CultureInfo.InvariantCulture, $"Driver: {report.DriverInfo}");
        }

        if (report.IsDeprecatedGpu)
        {
            sb.AppendLine("Deprecated GPU: true");
        }

        sb.AppendLine(CultureInfo.InvariantCulture, $"Requested Backend: {(report.UseGpu ? report.RequestedBackend.ToString() : "CPU")}");
        sb.AppendLine(CultureInfo.InvariantCulture, $"Actual WordOcr Backend: {(string.IsNullOrEmpty(report.WordActualBackend) ? "n/a" : report.WordActualBackend)}");
        sb.AppendLine(CultureInfo.InvariantCulture, $"Actual CharOcr Backend: {(string.IsNullOrEmpty(report.CharActualBackend) ? "n/a" : report.CharActualBackend)}");
        if (report.FellBackToCpu)
        {
            sb.AppendLine(CultureInfo.InvariantCulture, $"Fell Back To CPU: true ({report.FallbackReason})");
        }

        sb.AppendLine(CultureInfo.InvariantCulture, $"Passed: {report.PassedCases}/{report.TotalCases}");
        if (report.ExitCode.HasValue && report.ExitCode.Value != 0)
        {
            sb.AppendLine(CultureInfo.InvariantCulture, $"Worker ExitCode: 0x{unchecked((uint)report.ExitCode.Value):X8}");
        }

        if (!string.IsNullOrWhiteSpace(report.ErrorDetail))
        {
            sb.AppendLine(CultureInfo.InvariantCulture, $"Error: {report.ErrorDetail}");
        }

        sb.AppendLine();
        sb.AppendLine("--- Cases ---");
        foreach (var c in report.Cases)
        {
            string model = c.UseCharModel ? "CharOcr" : "WordOcr";
            string det = c.WithoutDet ? "RecOnly" : "Det+Rec";
            string scoreStr = c.ObservedMinScore.HasValue
                ? c.ObservedMinScore.Value.ToString("0.0000", CultureInfo.InvariantCulture)
                : "n/a";
            sb.AppendLine(CultureInfo.InvariantCulture, $"[{(c.Passed ? "PASS" : "FAIL")}] {c.Id} ({model}, {det}, backend={c.ActiveBackend}, fallback={c.FellBackToCpu}, minScore={scoreStr}, {c.ElapsedMs}ms)");
            if (!c.Passed && !string.IsNullOrWhiteSpace(c.FailureReason))
            {
                sb.AppendLine(CultureInfo.InvariantCulture, $"  Reason: {c.FailureReason}");
            }

            string expected = c.ExpectedTexts.Count == 0 ? "<empty>" : string.Join(" | ", c.ExpectedTexts);
            string actual = c.ActualLines.Count == 0
                ? "<empty>"
                : string.Join(" | ", c.ActualLines.Select(l => $"{l.Text}({l.Score.ToString("0.000", CultureInfo.InvariantCulture)})"));
            sb.AppendLine(CultureInfo.InvariantCulture, $"  Expected: {expected}");
            sb.AppendLine(CultureInfo.InvariantCulture, $"  Actual:   {actual}");
        }

        if (!string.IsNullOrWhiteSpace(report.CoreLogExcerpt))
        {
            sb.AppendLine();
            sb.AppendLine("--- Core Log Excerpt ---");
            sb.AppendLine(report.CoreLogExcerpt);
        }

        return sb.ToString().TrimEnd();
    }

    private static int RunHeadlessWorker(string requestFilePath)
    {
        try
        {
            Directory.SetCurrentDirectory(AppContext.BaseDirectory);
            Console.OutputEncoding = new UTF8Encoding(false);

            if (!File.Exists(requestFilePath))
            {
                WriteWorkerEvent(new JObject
                {
                    ["type"] = "error",
                    ["message"] = $"request file not found: {requestFilePath}",
                });
                return 2;
            }

            var req = JsonConvert.DeserializeObject<WorkerRequest>(File.ReadAllText(requestFilePath, Encoding.UTF8));
            if (req is null || string.IsNullOrWhiteSpace(req.ResourceDir) || req.Cases.Count == 0)
            {
                WriteWorkerEvent(new JObject
                {
                    ["type"] = "error",
                    ["message"] = "invalid worker request",
                });
                return 2;
            }

            if (!string.IsNullOrWhiteSpace(req.UserDir))
            {
                Directory.CreateDirectory(req.UserDir);
                SetCoreUserDir(req.UserDir);
            }

            if (req.UseGpu)
            {
                if (!MaaService.AsstSetStaticOption(AsstStaticOptionKey.GpuOCR, req.GpuSelector))
                {
                    WriteWorkerEvent(new JObject
                    {
                        ["type"] = "error",
                        ["message"] = $"AsstSetStaticOption(GpuOCR, {req.GpuSelector}) failed",
                    });
                    return 3;
                }
            }
            else
            {
                MaaService.AsstSetStaticOption(AsstStaticOptionKey.CpuOCR, string.Empty);
            }

            var coreCases = new JArray();
            foreach (var c in req.Cases)
            {
                var item = new JObject
                {
                    ["id"] = c.Id,
                    ["image"] = c.Image,
                    ["use_char_model"] = c.UseCharModel,
                    ["without_det"] = c.WithoutDet,
                };
                if (c.Roi is { Length: 4 })
                {
                    item["roi"] = new JArray(c.Roi);
                }

                coreCases.Add(item);
            }

            var coreReq = new JObject
            {
                ["resource_dir"] = req.ResourceDir,
                ["cases"] = coreCases,
            };
            if (!string.IsNullOrWhiteSpace(req.GlobalClient))
            {
                coreReq["global_client"] = req.GlobalClient;
            }

            MaaService.CallbackDelegate callback = (msg, jsonPtr, customArg) =>
            {
                try
                {
                    string? payload = Marshal.PtrToStringUTF8(jsonPtr);
                    if (string.IsNullOrWhiteSpace(payload))
                    {
                        return;
                    }

                    var obj = JObject.Parse(payload);
                    string? what = obj["what"]?.Value<string>();
                    if (string.Equals(what, "OcrEvalItem", StringComparison.Ordinal))
                    {
                        WriteWorkerEvent(new JObject
                        {
                            ["type"] = "item",
                            ["details"] = obj["details"],
                        });
                    }
                    else if (string.Equals(what, "OcrEvalSummary", StringComparison.Ordinal))
                    {
                        WriteWorkerEvent(new JObject
                        {
                            ["type"] = "summary",
                            ["details"] = obj["details"],
                        });
                    }
                }
                catch
                {
                    // 回调不向 native 抛托管异常
                }
            };

            bool ok = MaaService.AsstEvalOcr(coreReq.ToString(Formatting.None), callback, IntPtr.Zero);
            GC.KeepAlive(callback);

            WriteWorkerEvent(new JObject
            {
                ["type"] = "done",
                ["ok"] = ok,
            });
            return ok ? 0 : 1;
        }
        catch (Exception ex)
        {
            WriteWorkerEvent(new JObject
            {
                ["type"] = "error",
                ["message"] = ex.Message,
            });
            return 4;
        }
    }

    private static unsafe void SetCoreUserDir(string dir)
    {
        byte[] bytes = Encoding.UTF8.GetBytes(dir + '\0');
        fixed (byte* ptr = bytes)
        {
            MaaService.AsstSetUserDir(ptr);
        }
    }

    private static void WriteWorkerEvent(JObject evt)
    {
        Console.Out.WriteLine(evt.ToString(Formatting.None));
        Console.Out.Flush();
    }

    private static List<CaseDefinition> FilterCasesForClient(
        List<CaseDefinition> cases,
        string clientKey)
    {
        var result = new List<CaseDefinition>();
        foreach (var c in cases)
        {
            if (c.Clients.Count == 0 ||
                c.Clients.Contains("all", StringComparer.OrdinalIgnoreCase) ||
                c.Clients.Contains(clientKey, StringComparer.OrdinalIgnoreCase))
            {
                result.Add(c);
            }
        }

        return result;
    }

    private static CaseResult EvaluateItem(
        JObject details,
        Dictionary<string, CaseDefinition> caseMap)
    {
        string id = details["id"]?.Value<string>() ?? string.Empty;
        bool useChar = details["use_char_model"]?.Value<bool>() ?? false;
        bool withoutDet = details["without_det"]?.Value<bool>() ?? false;
        bool ok = details["ok"]?.Value<bool>() ?? false;
        long elapsedMs = details["elapsed_ms"]?.Value<long>() ?? 0;
        string activeBackend = details["active_backend"]?.Value<string>() ?? string.Empty;
        bool fellBack = details["fell_back_to_cpu"]?.Value<bool>() ?? false;
        string fallbackReason = details["fallback_reason"]?.Value<string>() ?? string.Empty;
        string error = details["error"]?.Value<string>() ?? string.Empty;

        var actualLines = new List<RecognizedLine>();
        if (details["results"] is JArray arr)
        {
            foreach (var token in arr.OfType<JObject>())
            {
                actualLines.Add(new RecognizedLine
                {
                    Text = token["text"]?.Value<string>() ?? string.Empty,
                    Score = token["score"]?.Value<double>() ?? 0.0,
                });
            }
        }

        caseMap.TryGetValue(id, out var def);
        IReadOnlyList<string> expected = def?.ExpectedTexts ?? [];
        double minScoreThreshold = def?.MinScore ?? 0.80;
        double? observedMinScore = actualLines.Count > 0 ? actualLines.Min(l => l.Score) : null;

        bool passed = true;
        string failureReason = string.Empty;

        if (!ok)
        {
            passed = false;
            failureReason = string.IsNullOrWhiteSpace(error) ? "Core OCR evaluation failed" : error;
        }
        else if (expected.Count == 0)
        {
            if (actualLines.Count != 0)
            {
                passed = false;
                failureReason = $"Expected empty result, got {actualLines.Count} line(s)";
            }
        }
        else
        {
            if (actualLines.Count != expected.Count)
            {
                passed = false;
                failureReason = $"Expected {expected.Count} line(s), got {actualLines.Count}";
            }
            else
            {
                for (int i = 0; i < expected.Count; i++)
                {
                    string expNorm = NormalizeText(expected[i]);
                    string actNorm = NormalizeText(actualLines[i].Text);
                    if (!string.Equals(expNorm, actNorm, StringComparison.Ordinal))
                    {
                        passed = false;
                        failureReason = $"Line {i + 1} text mismatch: expected '{expNorm}', got '{actNorm}'";
                        break;
                    }

                    double score = actualLines[i].Score;
                    if (double.IsNaN(score) || double.IsInfinity(score) || score < minScoreThreshold)
                    {
                        passed = false;
                        failureReason = $"Line {i + 1} score too low: {score:0.0000} < {minScoreThreshold:0.00}";
                        break;
                    }
                }
            }
        }

        return new CaseResult
        {
            Id = id,
            UseCharModel = useChar,
            WithoutDet = withoutDet,
            Passed = passed,
            FailureReason = failureReason,
            ActiveBackend = activeBackend,
            FellBackToCpu = fellBack,
            FallbackReason = fallbackReason,
            ElapsedMs = elapsedMs,
            MinScoreThreshold = minScoreThreshold,
            ObservedMinScore = observedMinScore,
            ExpectedTexts = expected,
            ActualLines = actualLines,
        };
    }

    private static string NormalizeText(string text)
    {
        if (string.IsNullOrEmpty(text))
        {
            return string.Empty;
        }

        var sb = new StringBuilder(text.Length);
        foreach (char ch in text)
        {
            if (!char.IsWhiteSpace(ch))
            {
                sb.Append(ch);
            }
        }

        return sb.ToString();
    }

    private static void ApplyRuntimeStatus(
        JObject? statusObj,
        ref string activeBackend,
        ref bool fellBackToCpu,
        ref string fallbackReason)
    {
        if (statusObj is null)
        {
            return;
        }

        string? backend = statusObj["active_backend"]?.Value<string>();
        if (!string.IsNullOrWhiteSpace(backend))
        {
            activeBackend = backend;
        }

        if (statusObj["fell_back_to_cpu"]?.Value<bool>() == true)
        {
            fellBackToCpu = true;
            string? reason = statusObj["fallback_reason"]?.Value<string>();
            if (string.IsNullOrEmpty(fallbackReason) && !string.IsNullOrWhiteSpace(reason))
            {
                fallbackReason = reason;
            }
        }
    }

    private static TestVerdict DetermineVerdict(
        bool useGpu,
        InferenceBackend requestedBackend,
        int expectedCaseCount,
        List<CaseResult> results,
        string wordBackend,
        string charBackend,
        ref bool fellBackToCpu,
        ref string fallbackReason,
        bool receivedDone,
        bool doneOk,
        int exitCode,
        string workerError)
    {
        if (!receivedDone)
        {
            if (!string.IsNullOrWhiteSpace(workerError) && exitCode is 2 or 3 or 4)
            {
                return TestVerdict.SetupError;
            }

            return TestVerdict.ProcessCrashed;
        }

        // 即使识别阶段已输出 done，子进程在退出清理 GPU 或原生库时崩溃产生非预期退出码仍应判为崩溃
        bool expectedExitCode = doneOk ? exitCode == 0 : exitCode == 1;
        if (!expectedExitCode)
        {
            return TestVerdict.ProcessCrashed;
        }

        if (useGpu)
        {
            string expectedBackendName = requestedBackend == InferenceBackend.WebGPU ? "webgpu" : "directml";
            var observedBackends = new[] { wordBackend, charBackend }
                .Where(b => !string.IsNullOrWhiteSpace(b) && !string.Equals(b, "uninitialized", StringComparison.OrdinalIgnoreCase))
                .ToList();

            if (fellBackToCpu || observedBackends.Any(b => !string.Equals(b, expectedBackendName, StringComparison.OrdinalIgnoreCase)))
            {
                fellBackToCpu = true;
                if (string.IsNullOrEmpty(fallbackReason))
                {
                    fallbackReason = $"Expected backend '{expectedBackendName}', actual '{string.Join("/", observedBackends)}'";
                }

                return TestVerdict.FallbackToCpu;
            }
        }

        if (!doneOk || results.Count < expectedCaseCount || results.Any(r => !r.Passed))
        {
            return results.Count == 0 && !doneOk
                ? TestVerdict.SetupError
                : TestVerdict.RecognitionFailed;
        }

        return TestVerdict.Passed;
    }

    private static TestReport CreateCancelledReport(
        bool useGpu,
        string gpuDisplayName,
        string gpuSelector,
        string driverInfo,
        bool isDeprecated,
        InferenceBackend backend,
        string clientTypeName,
        int totalCases = 0)
    {
        return new TestReport
        {
            Verdict = TestVerdict.Cancelled,
            UseGpu = useGpu,
            GpuDisplayName = gpuDisplayName,
            GpuSelector = gpuSelector,
            DriverInfo = driverInfo,
            IsDeprecatedGpu = isDeprecated,
            RequestedBackend = backend,
            ClientTypeName = clientTypeName,
            TotalCases = totalCases,
        };
    }

    private static TestReport CreateSetupErrorReport(
        bool useGpu,
        string gpuDisplayName,
        string gpuSelector,
        string driverInfo,
        bool isDeprecated,
        InferenceBackend backend,
        string clientTypeName,
        string error)
    {
        return new TestReport
        {
            Verdict = TestVerdict.SetupError,
            UseGpu = useGpu,
            GpuDisplayName = gpuDisplayName,
            GpuSelector = gpuSelector,
            DriverInfo = driverInfo,
            IsDeprecatedGpu = isDeprecated,
            RequestedBackend = backend,
            ClientTypeName = clientTypeName,
            ErrorDetail = error,
        };
    }

    private static void TryKillProcess(Process process)
    {
        try
        {
            if (!process.HasExited)
            {
                process.Kill(entireProcessTree: true);
            }
        }
        catch
        {
            // 进程已退出时忽略
        }
    }

    private static string ReadCoreLogExcerpt(string workerUserDir)
    {
        try
        {
            string logPath = Path.Combine(workerUserDir, "debug", "asst.log");
            if (!File.Exists(logPath))
            {
                return string.Empty;
            }

            var lines = File.ReadLines(logPath, Encoding.UTF8)
                .Where(l => l.Contains("[ERR]", StringComparison.Ordinal) ||
                            l.Contains("[WRN]", StringComparison.Ordinal) ||
                            l.Contains("FastDeploy", StringComparison.Ordinal) ||
                            l.Contains("WebGPU", StringComparison.Ordinal) ||
                            l.Contains("DirectML", StringComparison.Ordinal))
                .TakeLast(25)
                .ToList();
            return string.Join(Environment.NewLine, lines);
        }
        catch
        {
            return string.Empty;
        }
    }

    public sealed class CaseDefinition
    {
        [JsonProperty("id")]
        public string Id { get; set; } = string.Empty;

        [JsonProperty("clients")]
        public List<string> Clients { get; set; } = [];

        [JsonProperty("image")]
        public string Image { get; set; } = string.Empty;

        [JsonProperty("roi")]
        public int[]? Roi { get; set; }

        [JsonProperty("use_char_model")]
        public bool UseCharModel { get; set; }

        [JsonProperty("without_det")]
        public bool WithoutDet { get; set; }

        [JsonProperty("min_score")]
        public double MinScore { get; set; } = 0.80;

        [JsonProperty("expected_texts")]
        public List<string> ExpectedTexts { get; set; } = [];
    }

    public sealed class Manifest
    {
        [JsonProperty("version")]
        public int Version { get; set; } = 1;

        [JsonProperty("cases")]
        public List<CaseDefinition> Cases { get; set; } = [];
    }

    public sealed class RecognizedLine
    {
        public string Text { get; init; } = string.Empty;

        public double Score { get; init; }
    }

    public sealed class CaseResult
    {
        public string Id { get; init; } = string.Empty;

        public bool UseCharModel { get; init; }

        public bool WithoutDet { get; init; }

        public bool Passed { get; init; }

        public string FailureReason { get; init; } = string.Empty;

        public string ActiveBackend { get; init; } = string.Empty;

        public bool FellBackToCpu { get; init; }

        public string FallbackReason { get; init; } = string.Empty;

        public long ElapsedMs { get; init; }

        public double MinScoreThreshold { get; init; }

        public double? ObservedMinScore { get; init; }

        public IReadOnlyList<string> ExpectedTexts { get; init; } = [];

        public IReadOnlyList<RecognizedLine> ActualLines { get; init; } = [];
    }

    public sealed class TestReport
    {
        public DateTime Timestamp { get; init; } = DateTime.Now;

        public TestVerdict Verdict { get; init; }

        public bool UseGpu { get; init; }

        public string GpuDisplayName { get; init; } = string.Empty;

        public string GpuSelector { get; init; } = string.Empty;

        public string DriverInfo { get; init; } = string.Empty;

        public bool IsDeprecatedGpu { get; init; }

        public InferenceBackend RequestedBackend { get; init; }

        public string WordActualBackend { get; init; } = string.Empty;

        public string CharActualBackend { get; init; } = string.Empty;

        public bool FellBackToCpu { get; init; }

        public string FallbackReason { get; init; } = string.Empty;

        public string ClientTypeName { get; init; } = string.Empty;

        public int TotalCases { get; init; }

        public int PassedCases { get; init; }

        public int? ExitCode { get; init; }

        public string ErrorDetail { get; init; } = string.Empty;

        public string CoreLogExcerpt { get; init; } = string.Empty;

        public IReadOnlyList<CaseResult> Cases { get; init; } = [];

        public string EffectiveBackendSummary
        {
            get
            {
                var backends = new[] { WordActualBackend, CharActualBackend }
                    .Where(b => !string.IsNullOrWhiteSpace(b) && !string.Equals(b, "uninitialized", StringComparison.OrdinalIgnoreCase))
                    .Distinct(StringComparer.OrdinalIgnoreCase)
                    .ToList();
                if (backends.Count == 0)
                {
                    return UseGpu ? "unknown" : "cpu";
                }

                return string.Join(" / ", backends);
            }
        }
    }

    public sealed class TestProgress
    {
        public int Completed { get; init; }

        public int Total { get; init; }

        public string CurrentCaseId { get; init; } = string.Empty;
    }

    private sealed class ChildProcessJob : IDisposable
    {
        private SafeHandle? _handle;

        private ChildProcessJob(SafeHandle handle)
        {
            _handle = handle;
        }

        public static ChildProcessJob? TryAttach(Process process)
        {
            SafeHandle? job = null;
            try
            {
                job = PInvoke.CreateJobObject(null, null);
                if (job.IsInvalid)
                {
                    _logger.Warning(
                        "Failed to create Job Object for OCR compatibility worker (Win32Error={Error})",
                        Marshal.GetLastWin32Error());
                    job.Dispose();
                    return null;
                }

                unsafe
                {
                    var info = new JOBOBJECT_EXTENDED_LIMIT_INFORMATION
                    {
                        BasicLimitInformation = new JOBOBJECT_BASIC_LIMIT_INFORMATION
                        {
                            LimitFlags = JOB_OBJECT_LIMIT.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE,
                        },
                    };

                    if (!PInvoke.SetInformationJobObject(
                        new HANDLE(job.DangerousGetHandle()),
                        JOBOBJECTINFOCLASS.JobObjectExtendedLimitInformation,
                        &info,
                        (uint)sizeof(JOBOBJECT_EXTENDED_LIMIT_INFORMATION)))
                    {
                        _logger.Warning(
                            "Failed to configure KILL_ON_JOB_CLOSE on OCR compatibility Job Object (Win32Error={Error})",
                            Marshal.GetLastWin32Error());
                        job.Dispose();
                        return null;
                    }
                }

                if (!PInvoke.AssignProcessToJobObject(job, process.SafeHandle))
                {
                    int err = Marshal.GetLastWin32Error();
                    if (process.HasExited)
                    {
                        _logger.Debug(
                            "OCR compatibility worker exited before Job Object assignment (Win32Error={Error})",
                            err);
                    }
                    else
                    {
                        _logger.Warning(
                            "Failed to assign OCR compatibility worker process {Pid} to Job Object (Win32Error={Error})",
                            process.Id,
                            err);
                    }

                    job.Dispose();
                    return null;
                }

                return new ChildProcessJob(job);
            }
            catch (Exception ex)
            {
                _logger.Warning(ex, "Failed to attach OCR compatibility worker process to Job Object");
                job?.Dispose();
                return null;
            }
        }

        public void Dispose()
        {
            _handle?.Dispose();
            _handle = null;
        }
    }

    private sealed class WorkerRequest
    {
        [JsonProperty("resource_dir")]
        public string ResourceDir { get; set; } = string.Empty;

        [JsonProperty("user_dir")]
        public string UserDir { get; set; } = string.Empty;

        [JsonProperty("global_client")]
        public string GlobalClient { get; set; } = string.Empty;

        [JsonProperty("use_gpu")]
        public bool UseGpu { get; set; }

        [JsonProperty("gpu_selector")]
        public string GpuSelector { get; set; } = string.Empty;

        [JsonProperty("cases")]
        public List<CaseDefinition> Cases { get; set; } = [];
    }
}
