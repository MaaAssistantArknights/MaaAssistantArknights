// <copyright file="Program.cs" company="MaaAssistantArknights">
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
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using MaaWpfGui.Utilities.ComputerUsage;

namespace ComputerUsageGuardTests;

/// <summary>
/// Zero-dependency console test suite for the computer usage guard (evaluator, detector and Win32 probe).
/// Production sources are compiled directly into this assembly through the csproj Compile links.
/// </summary>
internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        try
        {
            Console.OutputEncoding = new UTF8Encoding(false);
        }
        catch (IOException)
        {
        }
        catch (PlatformNotSupportedException)
        {
        }

        return RunAllTests();
    }

    private static int RunAllTests()
    {
        List<TestCase> tests = BuildTestCases();
        Console.WriteLine("=== ComputerUsageGuardTests ===");
        Console.WriteLine($"Runtime: {RuntimeInformation.FrameworkDescription} | {RuntimeInformation.OSDescription} | {(Environment.Is64BitProcess ? "x64" : "x86")}");
        Console.WriteLine($"Time: {DateTime.Now:yyyy-MM-dd HH:mm:ss} | Linked production sources: src/MaaWpfGui/Utilities/ComputerUsage/*.cs");
        Console.WriteLine();

        int passed = 0;
        int failed = 0;
        int skipped = 0;
        List<string> failures = new();
        Stopwatch total = Stopwatch.StartNew();
        foreach (TestCase test in tests)
        {
            Stopwatch sw = Stopwatch.StartNew();
            try
            {
                test.Body().GetAwaiter().GetResult();
                sw.Stop();
                passed++;
                Console.WriteLine($"[PASS] {test.Name} ({sw.ElapsedMilliseconds} ms)");
            }
            catch (SkipTestException ex)
            {
                skipped++;
                Console.WriteLine($"[SKIP] {test.Name}: {ex.Message}");
            }
            catch (Exception ex)
            {
                sw.Stop();
                failed++;
                failures.Add($"{test.Name}: {ex.Message}");
                Console.WriteLine($"[FAIL] {test.Name} ({sw.ElapsedMilliseconds} ms)");
                Console.WriteLine($"       {ex.GetType().Name}: {ex.Message}");
                if (ex is not AssertionException)
                {
                    string stack = ex.StackTrace ?? string.Empty;
                    Console.WriteLine("       " + stack.Replace("\n", "\n       ", StringComparison.Ordinal));
                }
            }
        }

        total.Stop();
        Console.WriteLine();
        Console.WriteLine($"Summary: {passed} passed, {failed} failed, {skipped} skipped, {tests.Count} total ({total.ElapsedMilliseconds} ms)");
        if (failed > 0)
        {
            Console.WriteLine("Failed tests:");
            foreach (string failure in failures)
            {
                Console.WriteLine("  - " + failure);
            }

            Console.WriteLine("RESULT: FAILED");
            return 1;
        }

        Console.WriteLine(skipped > 0 ? $"RESULT: PASSED ({skipped} skipped)" : "RESULT: PASSED");
        return 0;
    }

    private static List<TestCase> BuildTestCases()
    {
        return new List<TestCase>
        {
            new("01 Evaluate: disabled feature is always Disabled and never intercepts", EvaluateDisabled),
            new("02 Evaluate: recent input below threshold returns RecentInput", EvaluateRecentInput),
            new("03 Evaluate: fullscreen application intercepts at/above threshold even after a day idle", EvaluateFullscreenApplication),
            new("04 Evaluate: FullscreenApplication.DisplayName normalization, truncation and DiagnosticReason", EvaluateDisplayName),
            new("05 Evaluate: idle at/above threshold without fullscreen returns Idle", EvaluateIdle),
            new("06 Evaluate: locked session returns LockedSession and never intercepts", EvaluateLockedSession),
            new("07 Evaluate: detection failure fallback (null snapshot / FailureReason)", EvaluateDetectionFailure),
            new("08 Evaluate: threshold clamping boundaries (0/-1 -> 1, 61/999 -> 60)", EvaluateThresholdClamping),
            new("09 Probe: foreground process exclusion used by probe ignores MAA/MuMu/Nemu/current process", ProbeExcludedProcessNames),
            new("10 Detector: disabled feature does not invoke capture", DetectorDisabledSkipsCapture),
            new("11 Detector: injected fake capture normal path", DetectorFakeCaptureNormalPath),
            new("12 Detector: capture exception fails closed", DetectorCaptureException),
            new("13 Detector: timeout fails closed without hanging", DetectorTimeout),
            new("14 Detector: threshold clamping through CheckAsync", DetectorThresholdClamping),
            new("15 Probe: real Win32 Capture read-only smoke", ProbeCaptureSmoke),
            new("16 Detector: real Win32 Instance read-only smoke", DetectorInstanceSmoke),
            new("17 Probe: InterpretWtsSessionFlags matrix (level 1 flags 0/1/other; level != 1)", ProbeInterpretWtsSessionFlags),
            new("18 Probe: TryInterpretWtsSessionInfoEx raw WTSINFOEXW layout (SessionId@8, SessionState@12, SessionFlags@16)", ProbeWtsSessionInfoExLayout),
            new("19 Probe: real TryGetWtsLockState + raw WTSINFOEXW layout read-only smoke", ProbeWtsLockStateSmoke),
            new("20 Probe: ComputeIdleSeconds arithmetic and tick wrap-around", ProbeIdleSecondsArithmetic),
        };
    }

    private static Task EvaluateDisabled()
    {
        FullscreenApplication app = new("vlc", "Movie", 4321);
        (string Label, ComputerUsageSnapshot? Snapshot)[] cases =
        {
            ("recent input", Snap(0)),
            ("fullscreen app", Snap(0, fullscreen: app)),
            ("idle", Snap(3600)),
            ("locked + fullscreen", Snap(0, locked: true, fullscreen: app)),
            ("failure", Snap(0, failureReason: "probe exploded")),
            ("null snapshot", null),
        };
        foreach ((string label, ComputerUsageSnapshot? snapshot) in cases)
        {
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(false, 5, snapshot);
            AssertEqual(ComputerUsageReason.Disabled, decision.Reason, $"{label}: reason");
            AssertFalse(decision.IsComputerInUse, $"{label}: IsComputerInUse");
            AssertFalse(decision.ShouldIntercept, $"{label}: ShouldIntercept");
            AssertFalse(decision.IsDetectionFailure, $"{label}: IsDetectionFailure");
            AssertEqual(5, decision.ThresholdMinutes, $"{label}: ThresholdMinutes");
            AssertEqual("computer usage check is disabled", decision.DiagnosticReason, $"{label}: DiagnosticReason");
            AssertTrue(decision.FullscreenApplication is null, $"{label}: FullscreenApplication should be null");
            AssertTrue(decision.FailureDetail is null, $"{label}: FailureDetail should be null");
        }

        // Threshold is still clamped for the Disabled decision.
        AssertEqual(ComputerUsageEvaluator.MinThresholdMinutes, ComputerUsageEvaluator.Evaluate(false, 0, null).ThresholdMinutes, "disabled + threshold 0");
        AssertEqual(ComputerUsageEvaluator.MinThresholdMinutes, ComputerUsageEvaluator.Evaluate(false, -1, null).ThresholdMinutes, "disabled + threshold -1");
        AssertEqual(ComputerUsageEvaluator.MaxThresholdMinutes, ComputerUsageEvaluator.Evaluate(false, 999, null).ThresholdMinutes, "disabled + threshold 999");
        return Task.CompletedTask;
    }

    private static Task EvaluateRecentInput()
    {
        (int Threshold, int Idle)[] cases =
        {
            (5, 0),
            (5, 1),
            (5, 299),
            (1, 0),
            (1, 59),
            (60, 0),
            (60, 3599),
        };
        foreach ((int threshold, int idle) in cases)
        {
            string label = $"threshold={threshold}, idle={idle}";
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, threshold, Snap(idle));
            AssertEqual(ComputerUsageReason.RecentInput, decision.Reason, $"{label}: reason");
            AssertTrue(decision.IsComputerInUse, $"{label}: IsComputerInUse");
            AssertTrue(decision.ShouldIntercept, $"{label}: ShouldIntercept");
            AssertFalse(decision.IsDetectionFailure, $"{label}: IsDetectionFailure");
            AssertEqual(idle, decision.IdleSeconds, $"{label}: IdleSeconds");
            AssertEqual(threshold, decision.ThresholdMinutes, $"{label}: ThresholdMinutes");
            AssertTrue(decision.FullscreenApplication is null, $"{label}: FullscreenApplication should be null");
            AssertContains(decision.DiagnosticReason, "recent keyboard or mouse activity", $"{label}: DiagnosticReason");
            AssertContains(decision.DiagnosticReason, $"idle {idle}s", $"{label}: DiagnosticReason");
            AssertContains(decision.DiagnosticReason, $"threshold {threshold}min", $"{label}: DiagnosticReason");
        }

        // Recent input takes precedence over a foreground fullscreen application.
        ComputerUsageDecision withFullscreen = ComputerUsageEvaluator.Evaluate(true, 5, Snap(10, fullscreen: new FullscreenApplication("vlc", "Movie", 1)));
        AssertEqual(ComputerUsageReason.RecentInput, withFullscreen.Reason, "recent input + fullscreen app: reason");
        AssertTrue(withFullscreen.ShouldIntercept, "recent input + fullscreen app: ShouldIntercept");
        return Task.CompletedTask;
    }

    private static Task EvaluateFullscreenApplication()
    {
        FullscreenApplication app = new("vlc", "  Movie   Night  ", 1234);
        (int Threshold, int Idle)[] cases =
        {
            (5, 300),
            (5, 301),
            (5, 86400),
            (1, 60),
            (60, 3600),
        };
        foreach ((int threshold, int idle) in cases)
        {
            string label = $"threshold={threshold}, idle={idle}";
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, threshold, Snap(idle, fullscreen: app));
            AssertEqual(ComputerUsageReason.FullscreenApplication, decision.Reason, $"{label}: reason");
            AssertTrue(decision.IsComputerInUse, $"{label}: IsComputerInUse");
            AssertTrue(decision.ShouldIntercept, $"{label}: ShouldIntercept");
            AssertFalse(decision.IsDetectionFailure, $"{label}: IsDetectionFailure");
            AssertEqual(idle, decision.IdleSeconds, $"{label}: IdleSeconds");
            AssertEqual(threshold, decision.ThresholdMinutes, $"{label}: ThresholdMinutes");
            AssertEqual(app, decision.FullscreenApplication, $"{label}: FullscreenApplication");
            AssertEqual("vlc - Movie Night", decision.FullscreenApplication!.DisplayName, $"{label}: DisplayName");
            AssertContains(decision.DiagnosticReason, "foreground fullscreen application", $"{label}: DiagnosticReason");
            AssertContains(decision.DiagnosticReason, "vlc", $"{label}: DiagnosticReason process");
            AssertContains(decision.DiagnosticReason, "Movie Night", $"{label}: DiagnosticReason title");
        }

        return Task.CompletedTask;
    }

    private static Task EvaluateDisplayName()
    {
        AssertEqual("vlc - Movie Night", new FullscreenApplication("vlc", "  Movie   Night  ", 1).DisplayName, "collapses surrounding/repeated whitespace");
        AssertEqual("vlc - Line1 Line2", new FullscreenApplication("vlc", " Line1\t\n  Line2 ", 1).DisplayName, "collapses tabs and newlines");
        AssertEqual("vlc", new FullscreenApplication("vlc", string.Empty, 1).DisplayName, "empty title");
        AssertEqual("vlc", new FullscreenApplication("vlc", "   \t ", 1).DisplayName, "whitespace-only title");
        AssertEqual("vlc", new FullscreenApplication("vlc", null!, 1).DisplayName, "null title");
        string longTitle = new('x', 100);
        AssertEqual("game - " + new string('x', 80) + "...", new FullscreenApplication("game", longTitle, 1).DisplayName, "truncates title to 80 chars plus ellipsis");
        FullscreenApplication app = new("game", "  My   Game  ", 7);
        ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, 5, Snap(300, fullscreen: app));
        AssertEqual("game - My Game", decision.FullscreenApplication!.DisplayName, "decision carries DisplayName");
        AssertEqual("foreground fullscreen application game - My Game is running", decision.DiagnosticReason, "DiagnosticReason uses DisplayName");
        return Task.CompletedTask;
    }

    private static Task EvaluateIdle()
    {
        (int Threshold, int Idle)[] cases =
        {
            (5, 300),
            (5, 301),
            (5, 100000),
            (1, 60),
            (60, 3600),
        };
        foreach ((int threshold, int idle) in cases)
        {
            string label = $"threshold={threshold}, idle={idle}";
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, threshold, Snap(idle, locked: false));
            AssertEqual(ComputerUsageReason.Idle, decision.Reason, $"{label}: reason");
            AssertFalse(decision.IsComputerInUse, $"{label}: IsComputerInUse");
            AssertFalse(decision.ShouldIntercept, $"{label}: ShouldIntercept");
            AssertFalse(decision.IsDetectionFailure, $"{label}: IsDetectionFailure");
            AssertEqual(idle, decision.IdleSeconds, $"{label}: IdleSeconds");
            AssertEqual(threshold, decision.ThresholdMinutes, $"{label}: ThresholdMinutes");
            AssertTrue(decision.FullscreenApplication is null, $"{label}: FullscreenApplication should be null");
            AssertContains(decision.DiagnosticReason, $"idle for {idle}s", $"{label}: DiagnosticReason");
            AssertContains(decision.DiagnosticReason, $"threshold {threshold}min", $"{label}: DiagnosticReason");
            AssertContains(decision.DiagnosticReason, "no foreground fullscreen application", $"{label}: DiagnosticReason");
        }

        return Task.CompletedTask;
    }

    private static Task EvaluateLockedSession()
    {
        FullscreenApplication app = new("vlc", "Movie", 99);
        (string Label, ComputerUsageSnapshot Snapshot, int ExpectedIdle)[] cases =
        {
            ("locked + idle 0 + fullscreen app", Snap(0, locked: true, fullscreen: app), 0),
            ("locked + idle 10 (below threshold) + fullscreen app", Snap(10, locked: true, fullscreen: app), 10),
            ("locked + huge idle + no fullscreen", Snap(99999, locked: true), 99999),
            ("locked + fullscreen app + best-effort foreground failure", Snap(0, locked: true, fullscreen: app, failureReason: "GetForegroundWindow failed (Win32 error 0)"), 0),
        };
        foreach ((string label, ComputerUsageSnapshot snapshot, int expectedIdle) in cases)
        {
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, 5, snapshot);
            AssertEqual(ComputerUsageReason.LockedSession, decision.Reason, $"{label}: reason");
            AssertFalse(decision.IsComputerInUse, $"{label}: IsComputerInUse");
            AssertFalse(decision.ShouldIntercept, $"{label}: ShouldIntercept");
            AssertFalse(decision.IsDetectionFailure, $"{label}: IsDetectionFailure");
            AssertEqual(expectedIdle, decision.IdleSeconds, $"{label}: IdleSeconds");
            AssertEqual(5, decision.ThresholdMinutes, $"{label}: ThresholdMinutes");
            AssertEqual("session is locked", decision.DiagnosticReason, $"{label}: DiagnosticReason");
        }

        return Task.CompletedTask;
    }

    private static Task EvaluateDetectionFailure()
    {
        ComputerUsageDecision missing = ComputerUsageEvaluator.Evaluate(true, 5, null);
        AssertEqual(ComputerUsageReason.DetectionFailed, missing.Reason, "null snapshot: reason");
        AssertTrue(missing.IsDetectionFailure, "null snapshot: IsDetectionFailure");
        AssertTrue(missing.ShouldIntercept, "null snapshot: ShouldIntercept");
        AssertFalse(missing.IsComputerInUse, "null snapshot: IsComputerInUse");
        AssertEqual("no snapshot", missing.FailureDetail, "null snapshot: FailureDetail");
        AssertEqual(5, missing.ThresholdMinutes, "null snapshot: ThresholdMinutes");
        AssertContains(missing.DiagnosticReason, "usage detection failed", "null snapshot: DiagnosticReason");
        AssertContains(missing.DiagnosticReason, "no snapshot", "null snapshot: DiagnosticReason");

        const string failureReason = "GetLastInputInfo failed (Win32 error 5)";
        ComputerUsageDecision fromFailure = ComputerUsageEvaluator.Evaluate(true, 5, Snap(123, failureReason: failureReason));
        AssertEqual(ComputerUsageReason.DetectionFailed, fromFailure.Reason, "FailureReason: reason");
        AssertTrue(fromFailure.IsDetectionFailure, "FailureReason: IsDetectionFailure");
        AssertTrue(fromFailure.ShouldIntercept, "FailureReason: ShouldIntercept");
        AssertFalse(fromFailure.IsComputerInUse, "FailureReason: IsComputerInUse");
        AssertEqual(123, fromFailure.IdleSeconds, "FailureReason: IdleSeconds");
        AssertEqual(failureReason, fromFailure.FailureDetail, "FailureReason: FailureDetail");
        AssertEqual(5, fromFailure.ThresholdMinutes, "FailureReason: ThresholdMinutes");
        AssertContains(fromFailure.DiagnosticReason, "usage detection failed", "FailureReason: DiagnosticReason");
        AssertContains(fromFailure.DiagnosticReason, failureReason, "FailureReason: DiagnosticReason detail");

        // A locked session takes precedence over best-effort foreground detection failures:
        // the session lock has already been verified, and a locked screen must stay eligible for idle actions.
        FullscreenApplication app = new("vlc", "Movie", 1);
        ComputerUsageDecision lockedFailure = ComputerUsageEvaluator.Evaluate(true, 5, Snap(0, locked: true, fullscreen: app, failureReason: "OpenInputDesktop failed (Win32 error 5)"));
        AssertEqual(ComputerUsageReason.LockedSession, lockedFailure.Reason, "FailureReason + locked: reason");
        AssertFalse(lockedFailure.ShouldIntercept, "FailureReason + locked: ShouldIntercept");
        AssertFalse(lockedFailure.IsDetectionFailure, "FailureReason + locked: IsDetectionFailure");
        AssertEqual("session is locked", lockedFailure.DiagnosticReason, "FailureReason + locked: DiagnosticReason");
        AssertTrue(lockedFailure.FailureDetail is null, "FailureReason + locked: irrelevant FailureDetail should not leak into a verified locked decision");

        // An empty or whitespace-only FailureReason is not a failure.
        ComputerUsageDecision blankFailure = ComputerUsageEvaluator.Evaluate(true, 5, Snap(300, failureReason: "   "));
        AssertEqual(ComputerUsageReason.Idle, blankFailure.Reason, "blank FailureReason should be treated as reliable");
        AssertFalse(blankFailure.ShouldIntercept, "blank FailureReason: ShouldIntercept");

        // Large idle values must not overflow the threshold multiplication.
        ComputerUsageDecision largeIdleWithApp = ComputerUsageEvaluator.Evaluate(true, 60, Snap(int.MaxValue, fullscreen: app));
        AssertEqual(ComputerUsageReason.FullscreenApplication, largeIdleWithApp.Reason, "int.MaxValue idle + fullscreen");
        AssertEqual(ComputerUsageReason.Idle, ComputerUsageEvaluator.Evaluate(true, 60, Snap(int.MaxValue)).Reason, "int.MaxValue idle without fullscreen");
        return Task.CompletedTask;
    }

    private static Task EvaluateThresholdClamping()
    {
        AssertEqual(1, ComputerUsageEvaluator.MinThresholdMinutes, "MinThresholdMinutes");
        AssertEqual(60, ComputerUsageEvaluator.MaxThresholdMinutes, "MaxThresholdMinutes");
        AssertEqual(5, ComputerUsageEvaluator.DefaultThresholdMinutes, "DefaultThresholdMinutes");

        foreach (int raw in new[] { 0, -1, int.MinValue })
        {
            ComputerUsageDecision below = ComputerUsageEvaluator.Evaluate(true, raw, Snap(59));
            AssertEqual(ComputerUsageReason.RecentInput, below.Reason, $"threshold {raw}, idle 59s: reason");
            AssertEqual(1, below.ThresholdMinutes, $"threshold {raw}: clamped threshold");
            AssertTrue(below.ShouldIntercept, $"threshold {raw}, idle 59s: ShouldIntercept");
            ComputerUsageDecision at = ComputerUsageEvaluator.Evaluate(true, raw, Snap(60));
            AssertEqual(ComputerUsageReason.Idle, at.Reason, $"threshold {raw}, idle 60s: reason");
            AssertEqual(1, at.ThresholdMinutes, $"threshold {raw}: clamped threshold");
            AssertFalse(at.ShouldIntercept, $"threshold {raw}, idle 60s: ShouldIntercept");
        }

        foreach (int raw in new[] { 61, 999, int.MaxValue })
        {
            ComputerUsageDecision below = ComputerUsageEvaluator.Evaluate(true, raw, Snap(3599));
            AssertEqual(ComputerUsageReason.RecentInput, below.Reason, $"threshold {raw}, idle 3599s: reason");
            AssertEqual(60, below.ThresholdMinutes, $"threshold {raw}: clamped threshold");
            AssertTrue(below.ShouldIntercept, $"threshold {raw}, idle 3599s: ShouldIntercept");
            ComputerUsageDecision at = ComputerUsageEvaluator.Evaluate(true, raw, Snap(3600));
            AssertEqual(ComputerUsageReason.Idle, at.Reason, $"threshold {raw}, idle 3600s: reason");
            AssertEqual(60, at.ThresholdMinutes, $"threshold {raw}: clamped threshold");
            AssertFalse(at.ShouldIntercept, $"threshold {raw}, idle 3600s: ShouldIntercept");
        }

        // In-range values are preserved and the threshold boundary is exact.
        foreach (int threshold in new[] { 2, 5, 30, 60 })
        {
            int boundary = threshold * 60;
            ComputerUsageDecision below = ComputerUsageEvaluator.Evaluate(true, threshold, Snap(boundary - 1));
            AssertEqual(ComputerUsageReason.RecentInput, below.Reason, $"threshold {threshold}, idle {boundary - 1}s: reason");
            ComputerUsageDecision at = ComputerUsageEvaluator.Evaluate(true, threshold, Snap(boundary));
            AssertEqual(ComputerUsageReason.Idle, at.Reason, $"threshold {threshold}, idle {boundary}s: reason");
        }

        return Task.CompletedTask;
    }

    private static Task ProbeExcludedProcessNames()
    {
        string[] excluded =
        {
            "MAA", "Maa", "maa", "MAA.exe", "maa.EXE",
            "MAAUpdater",
            "MuMuPlayer", "mumuplayer", "MuMuPlayer.exe", "muMuPlayEr",
            "MuMuNxDevice", "MuMuVMMHeadless",
            "NemuPlayer", "NemuHeadless", "nemuplayer",
        };
        foreach (string name in excluded)
        {
            AssertTrue(Win32ComputerUsageProbe.IsExcludedProcessName(name), $"IsExcludedProcessName(\"{name}\") should be true");
        }

        string[] allowed =
        {
            "chrome", "Chrome", "notepad", "vlc", "VLC",
            "ApplicationFrameHost", "explorer", "msedge", "firefox", "Code",
            "NotMAA", "XMuMu", "NotNemu",
        };
        foreach (string name in allowed)
        {
            AssertFalse(Win32ComputerUsageProbe.IsExcludedProcessName(name), $"IsExcludedProcessName(\"{name}\") should be false");
        }

        string?[] empty = { null, string.Empty, "   " };
        foreach (string? name in empty)
        {
            string display = name is null ? "null" : "\"" + name + "\"";
            AssertFalse(Win32ComputerUsageProbe.IsExcludedProcessName(name), $"IsExcludedProcessName({display}) should be false");
        }

        // The probe must also ignore its own process even when the process name is not on the list.
        uint currentProcessId = (uint)Environment.ProcessId;
        foreach (string? currentName in new string?[] { "MAA", "MuMuPlayer", "NemuPlayer", "python", "ComputerUsageGuardTests", null })
        {
            string display = currentName is null ? "<null>" : "\"" + currentName + "\"";
            AssertTrue(Win32ComputerUsageProbe.IsIgnoredForegroundProcess(currentName, currentProcessId), $"current process {display} (pid {currentProcessId}) should be ignored");
        }

        foreach (string excludedName in new[] { "MAA", "MuMuPlayer", "NemuPlayer", "maa", "NemuHeadless" })
        {
            AssertTrue(Win32ComputerUsageProbe.IsIgnoredForegroundProcess(excludedName, 424242), $"excluded process \"{excludedName}\" with another pid should be ignored");
        }

        foreach (string? allowedName in new string?[] { "chrome", "Code", "vlc", "msedge", "notepad", string.Empty, null })
        {
            string display = allowedName is null ? "<null>" : "\"" + allowedName + "\"";
            AssertFalse(Win32ComputerUsageProbe.IsIgnoredForegroundProcess(allowedName, 424242), $"unrelated process {display} with another pid should not be ignored");
        }

        return Task.CompletedTask;
    }

    private static async Task DetectorDisabledSkipsCapture()
    {
        int calls = 0;
        ComputerUsageDetector detector = new(
            () =>
            {
                Interlocked.Increment(ref calls);
                return Snap(0, fullscreen: new FullscreenApplication("vlc", "Movie", 1));
            },
            TimeSpan.FromMilliseconds(500));

        ComputerUsageDecision disabled = await detector.CheckAsync(false, 5);
        AssertEqual(ComputerUsageReason.Disabled, disabled.Reason, "disabled: reason");
        AssertFalse(disabled.ShouldIntercept, "disabled: ShouldIntercept");
        AssertFalse(disabled.IsComputerInUse, "disabled: IsComputerInUse");
        AssertEqual(5, disabled.ThresholdMinutes, "disabled: ThresholdMinutes");
        AssertEqual(0, Volatile.Read(ref calls), "disabled: capture must not be invoked");

        ComputerUsageDecision clampedHigh = await detector.CheckAsync(false, 999);
        AssertEqual(ComputerUsageReason.Disabled, clampedHigh.Reason, "disabled + 999: reason");
        AssertEqual(60, clampedHigh.ThresholdMinutes, "disabled + 999: clamped threshold");
        AssertFalse(clampedHigh.ShouldIntercept, "disabled + 999: ShouldIntercept");

        ComputerUsageDecision clampedLow = await detector.CheckAsync(false, 0);
        AssertEqual(ComputerUsageReason.Disabled, clampedLow.Reason, "disabled + 0: reason");
        AssertEqual(1, clampedLow.ThresholdMinutes, "disabled + 0: clamped threshold");
        AssertFalse(clampedLow.ShouldIntercept, "disabled + 0: ShouldIntercept");
        AssertEqual(0, Volatile.Read(ref calls), "disabled variants: capture must not be invoked");

        // Even a capture delegate that throws must not run while disabled.
        int throwingCalls = 0;
        ComputerUsageDetector throwingDetector = new(
            () =>
            {
                Interlocked.Increment(ref throwingCalls);
                throw new InvalidOperationException("capture must not be invoked while disabled");
            },
            TimeSpan.FromMilliseconds(500));
        ComputerUsageDecision disabledThrowing = await throwingDetector.CheckAsync(false, 5);
        AssertEqual(ComputerUsageReason.Disabled, disabledThrowing.Reason, "disabled + throwing capture: reason");
        AssertFalse(disabledThrowing.ShouldIntercept, "disabled + throwing capture: ShouldIntercept");
        AssertEqual(0, Volatile.Read(ref throwingCalls), "disabled + throwing capture: capture must not be invoked");
    }

    private static async Task DetectorFakeCaptureNormalPath()
    {
        AssertEqual(TimeSpan.FromSeconds(2), ComputerUsageDetector.DefaultTimeout, "DefaultTimeout");
        bool nullCaptureThrew = false;
        try
        {
            _ = new ComputerUsageDetector(null!);
        }
        catch (ArgumentNullException)
        {
            nullCaptureThrew = true;
        }

        AssertTrue(nullCaptureThrew, "null capture delegate should throw ArgumentNullException");

        ComputerUsageSnapshot next = Snap(10);
        int calls = 0;
        ComputerUsageDetector detector = new(
            () =>
            {
                Interlocked.Increment(ref calls);
                return next;
            },
            TimeSpan.FromMilliseconds(500));

        ComputerUsageDecision recent = await detector.CheckAsync(true, 5);
        AssertEqual(ComputerUsageReason.RecentInput, recent.Reason, "idle 10s: reason");
        AssertTrue(recent.IsComputerInUse, "idle 10s: IsComputerInUse");
        AssertTrue(recent.ShouldIntercept, "idle 10s: ShouldIntercept");
        AssertEqual(5, recent.ThresholdMinutes, "idle 10s: ThresholdMinutes");
        AssertEqual(1, Volatile.Read(ref calls), "capture call count after first CheckAsync");

        next = Snap(400);
        ComputerUsageDecision idle = await detector.CheckAsync(true, 5);
        AssertEqual(ComputerUsageReason.Idle, idle.Reason, "idle 400s: reason");
        AssertFalse(idle.ShouldIntercept, "idle 400s: ShouldIntercept");
        AssertEqual(2, Volatile.Read(ref calls), "capture call count after second CheckAsync");

        FullscreenApplication app = new("vlc", "Movie", 77);
        next = Snap(400, fullscreen: app);
        ComputerUsageDecision fullscreen = await detector.CheckAsync(true, 5);
        AssertEqual(ComputerUsageReason.FullscreenApplication, fullscreen.Reason, "fullscreen app: reason");
        AssertTrue(fullscreen.ShouldIntercept, "fullscreen app: ShouldIntercept");
        AssertEqual(app, fullscreen.FullscreenApplication, "fullscreen app: decision app");
        AssertEqual(3, Volatile.Read(ref calls), "capture call count after third CheckAsync");

        next = Snap(400, failureReason: "probe unavailable");
        ComputerUsageDecision failed = await detector.CheckAsync(true, 5);
        AssertEqual(ComputerUsageReason.DetectionFailed, failed.Reason, "snapshot with FailureReason: reason");
        AssertTrue(failed.IsDetectionFailure, "snapshot with FailureReason: IsDetectionFailure");
        AssertTrue(failed.ShouldIntercept, "snapshot with FailureReason: ShouldIntercept");
        AssertEqual("probe unavailable", failed.FailureDetail, "snapshot with FailureReason: FailureDetail");
        AssertContains(failed.DiagnosticReason, "probe unavailable", "snapshot with FailureReason: DiagnosticReason");
        AssertEqual(4, Volatile.Read(ref calls), "capture call count after fourth CheckAsync");

        next = null!;
        ComputerUsageDecision nullSnapshot = await detector.CheckAsync(true, 5);
        AssertEqual(ComputerUsageReason.DetectionFailed, nullSnapshot.Reason, "null snapshot: reason");
        AssertTrue(nullSnapshot.ShouldIntercept, "null snapshot: ShouldIntercept");
        AssertContains(nullSnapshot.DiagnosticReason, "no snapshot", "null snapshot: DiagnosticReason");
        AssertEqual(5, Volatile.Read(ref calls), "capture call count after fifth CheckAsync");
    }

    private static async Task DetectorCaptureException()
    {
        ComputerUsageDetector detector = new(
            () => throw new InvalidOperationException("simulated capture boom"),
            TimeSpan.FromMilliseconds(500));
        Stopwatch sw = Stopwatch.StartNew();
        ComputerUsageDecision decision = await detector.CheckAsync(true, 5);
        sw.Stop();
        AssertEqual(ComputerUsageReason.DetectionFailed, decision.Reason, "throwing capture: reason");
        AssertTrue(decision.IsDetectionFailure, "throwing capture: IsDetectionFailure");
        AssertTrue(decision.ShouldIntercept, "throwing capture: ShouldIntercept");
        AssertFalse(decision.IsComputerInUse, "throwing capture: IsComputerInUse");
        AssertEqual(5, decision.ThresholdMinutes, "throwing capture: ThresholdMinutes");
        AssertEqual("simulated capture boom", decision.FailureDetail, "throwing capture: FailureDetail");
        AssertContains(decision.DiagnosticReason, "usage detection failed", "throwing capture: DiagnosticReason");
        AssertContains(decision.DiagnosticReason, "simulated capture boom", "throwing capture: DiagnosticReason detail");
        AssertTrue(sw.ElapsedMilliseconds < 1000, $"throwing capture should fail fast, took {sw.ElapsedMilliseconds} ms");
    }

    private static async Task DetectorTimeout()
    {
        int started = 0;
        int finished = 0;
        using ManualResetEventSlim release = new(false);
        ComputerUsageDetector detector = new(
            () =>
            {
                Interlocked.Increment(ref started);
                release.Wait(3000);
                Interlocked.Increment(ref finished);
                return Snap(0);
            },
            TimeSpan.FromMilliseconds(100));
        Stopwatch sw = Stopwatch.StartNew();
        ComputerUsageDecision decision = await detector.CheckAsync(true, 5);
        long elapsed = sw.ElapsedMilliseconds;
        AssertEqual(ComputerUsageReason.DetectionFailed, decision.Reason, "timeout: reason");
        AssertTrue(decision.IsDetectionFailure, "timeout: IsDetectionFailure");
        AssertTrue(decision.ShouldIntercept, "timeout: ShouldIntercept");
        AssertFalse(decision.IsComputerInUse, "timeout: IsComputerInUse");
        AssertEqual(5, decision.ThresholdMinutes, "timeout: ThresholdMinutes");
        AssertContains(decision.DiagnosticReason, "usage detection failed", "timeout: DiagnosticReason");
        AssertContains(decision.DiagnosticReason, "probe timed out after 100 ms", "timeout: DiagnosticReason detail");
        AssertContains(decision.FailureDetail ?? string.Empty, "probe timed out after 100 ms", "timeout: FailureDetail");
        AssertTrue(elapsed >= 50, $"CheckAsync returned before the 100 ms timeout elapsed ({elapsed} ms)");
        AssertTrue(elapsed < 1000, $"CheckAsync hung instead of returning near the 100 ms timeout ({elapsed} ms)");
        AssertTrue(SpinWait.SpinUntil(() => Volatile.Read(ref started) == 1, 1500), "capture delegate should have been invoked");
        release.Set();
        AssertTrue(SpinWait.SpinUntil(() => Volatile.Read(ref finished) == 1, 1500), "fake capture should finish after release");

        // The detector is still usable after a timeout.
        ComputerUsageDetector fast = new(() => Snap(10), TimeSpan.FromMilliseconds(500));
        ComputerUsageDecision after = await fast.CheckAsync(true, 5);
        AssertEqual(ComputerUsageReason.RecentInput, after.Reason, "fast detector after timeout: reason");
        AssertTrue(after.ShouldIntercept, "fast detector after timeout: ShouldIntercept");
    }

    private static async Task DetectorThresholdClamping()
    {
        ComputerUsageSnapshot next = Snap(3600);
        ComputerUsageDetector detector = new(() => next, TimeSpan.FromMilliseconds(500));

        ComputerUsageDecision high61 = await detector.CheckAsync(true, 61);
        AssertEqual(ComputerUsageReason.Idle, high61.Reason, "threshold 61, idle 3600s: reason");
        AssertEqual(60, high61.ThresholdMinutes, "threshold 61: clamped");
        AssertFalse(high61.ShouldIntercept, "threshold 61, idle 3600s: ShouldIntercept");

        ComputerUsageDecision high999 = await detector.CheckAsync(true, 999);
        AssertEqual(ComputerUsageReason.Idle, high999.Reason, "threshold 999, idle 3600s: reason");
        AssertEqual(60, high999.ThresholdMinutes, "threshold 999: clamped");
        AssertFalse(high999.ShouldIntercept, "threshold 999, idle 3600s: ShouldIntercept");

        next = Snap(3599);
        ComputerUsageDecision belowHigh = await detector.CheckAsync(true, 61);
        AssertEqual(ComputerUsageReason.RecentInput, belowHigh.Reason, "threshold 61, idle 3599s: reason");
        AssertEqual(60, belowHigh.ThresholdMinutes, "threshold 61, idle 3599s: clamped");
        AssertTrue(belowHigh.ShouldIntercept, "threshold 61, idle 3599s: ShouldIntercept");

        next = Snap(60);
        ComputerUsageDecision low0At = await detector.CheckAsync(true, 0);
        AssertEqual(ComputerUsageReason.Idle, low0At.Reason, "threshold 0, idle 60s: reason");
        AssertEqual(1, low0At.ThresholdMinutes, "threshold 0: clamped");
        AssertFalse(low0At.ShouldIntercept, "threshold 0, idle 60s: ShouldIntercept");

        next = Snap(59);
        ComputerUsageDecision low0Below = await detector.CheckAsync(true, 0);
        AssertEqual(ComputerUsageReason.RecentInput, low0Below.Reason, "threshold 0, idle 59s: reason");
        AssertEqual(1, low0Below.ThresholdMinutes, "threshold 0, idle 59s: clamped");
        AssertTrue(low0Below.ShouldIntercept, "threshold 0, idle 59s: ShouldIntercept");

        ComputerUsageDecision lowNegBelow = await detector.CheckAsync(true, -1);
        AssertEqual(ComputerUsageReason.RecentInput, lowNegBelow.Reason, "threshold -1, idle 59s: reason");
        AssertEqual(1, lowNegBelow.ThresholdMinutes, "threshold -1: clamped");
        AssertTrue(lowNegBelow.ShouldIntercept, "threshold -1, idle 59s: ShouldIntercept");

        next = Snap(60);
        ComputerUsageDecision lowNegAt = await detector.CheckAsync(true, -1);
        AssertEqual(ComputerUsageReason.Idle, lowNegAt.Reason, "threshold -1, idle 60s: reason");
        AssertEqual(1, lowNegAt.ThresholdMinutes, "threshold -1, idle 60s: clamped");
        AssertFalse(lowNegAt.ShouldIntercept, "threshold -1, idle 60s: ShouldIntercept");
    }

    private static Task ProbeCaptureSmoke()
    {
        Stopwatch sw = Stopwatch.StartNew();
        ComputerUsageSnapshot? captured = Win32ComputerUsageProbe.Capture();
        sw.Stop();
        AssertTrue(captured is not null, "Capture() must return a non-null snapshot");
        ComputerUsageSnapshot snapshot = captured!;
        Console.WriteLine($"       Capture(): {DescribeSnapshot(snapshot)} ({sw.ElapsedMilliseconds} ms)");
        AssertTrue(string.IsNullOrWhiteSpace(snapshot.FailureReason), $"Capture() must succeed on the current interactive desktop; FailureReason={snapshot.FailureReason ?? "<null>"}");

        // Cross-check the probe's idle value against an independent GetLastInputInfo/GetTickCount measurement.
        // Capture() and this measurement both use absolute input/tick timestamps, so the two idle readings
        // must agree within a small tolerance instead of merely being non-negative.
        LastInputInfoTest lastInput = new() { CbSize = (uint)Marshal.SizeOf<LastInputInfoTest>() };
        bool independentOk = GetLastInputInfo(ref lastInput);
        int independentError = Marshal.GetLastWin32Error();
        AssertTrue(independentOk, $"independent GetLastInputInfo should succeed; Win32 error {independentError}");
        uint nowTick = GetTickCount();
        int independentIdle = (int)(unchecked(nowTick - lastInput.DwTime) / 1000u);
        int idleDelta = Math.Abs(snapshot.IdleSeconds - independentIdle);
        Console.WriteLine($"       Independent idle: {independentIdle}s (nowTick={nowTick}, lastInputTick={lastInput.DwTime}); probe delta={idleDelta}s");
        AssertTrue(idleDelta <= 3, $"IdleSeconds ({snapshot.IdleSeconds}) should agree with independent GetLastInputInfo measurement ({independentIdle}) within 3s; delta={idleDelta}s");
        AssertFalse(snapshot.IsSessionLocked, "IsSessionLocked should be false on the current unlocked desktop");
        AssertTrue(sw.ElapsedMilliseconds < 2000, $"Capture() should finish far below the 2 s detector timeout, took {sw.ElapsedMilliseconds} ms");
        if (snapshot.FullscreenApplication is { } app)
        {
            AssertFalse(string.IsNullOrWhiteSpace(app.ProcessName), "FullscreenApplication.ProcessName must not be empty");
            AssertTrue(app.ProcessId != 0, "FullscreenApplication.ProcessId must not be 0");
            AssertFalse(Win32ComputerUsageProbe.IsExcludedProcessName(app.ProcessName), $"fullscreen app \"{app.ProcessName}\" must not be an excluded MAA/emulator process");
        }

        ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, ComputerUsageEvaluator.DefaultThresholdMinutes, snapshot);
        AssertFalse(decision.IsDetectionFailure, $"real snapshot must not evaluate as DetectionFailed: {decision.DiagnosticReason}");
        AssertTrue(decision.Reason is ComputerUsageReason.RecentInput or ComputerUsageReason.FullscreenApplication or ComputerUsageReason.Idle or ComputerUsageReason.LockedSession, $"unexpected real snapshot reason {decision.Reason}");
        AssertTrue(decision.ShouldIntercept == (decision.Reason is ComputerUsageReason.RecentInput or ComputerUsageReason.FullscreenApplication), "ShouldIntercept must match the real snapshot reason");
        Console.WriteLine($"       Evaluate(true, {ComputerUsageEvaluator.DefaultThresholdMinutes}, real snapshot): Reason={decision.Reason}, ShouldIntercept={decision.ShouldIntercept}, IdleSeconds={decision.IdleSeconds}");
        return Task.CompletedTask;
    }

    private static async Task DetectorInstanceSmoke()
    {
        ComputerUsageDetector? instance = ComputerUsageDetector.Instance;
        AssertTrue(instance is not null, "ComputerUsageDetector.Instance must not be null");
        Stopwatch sw = Stopwatch.StartNew();
        ComputerUsageDecision decision = await instance!.CheckAsync(true, 5);
        sw.Stop();
        Console.WriteLine($"       Instance.CheckAsync(true, 5): Reason={decision.Reason}, ShouldIntercept={decision.ShouldIntercept}, IdleSeconds={decision.IdleSeconds}, ThresholdMinutes={decision.ThresholdMinutes}, elapsed={sw.ElapsedMilliseconds} ms, DiagnosticReason=\"{decision.DiagnosticReason}\"");
        AssertFalse(decision.IsDetectionFailure, $"production detector must not fail on the current desktop: {decision.DiagnosticReason}");
        AssertTrue(decision.ShouldIntercept == (decision.Reason is ComputerUsageReason.RecentInput or ComputerUsageReason.FullscreenApplication), "real Instance: ShouldIntercept must match reason");
        AssertEqual(5, decision.ThresholdMinutes, "real Instance: ThresholdMinutes");
        AssertTrue(sw.ElapsedMilliseconds < 2000, $"real Instance probe should finish below the 2 s timeout, took {sw.ElapsedMilliseconds} ms");
    }

    private static Task ProbeInterpretWtsSessionFlags()
    {
        // WTS_SESSIONSTATE_LOCK = 0, WTS_SESSIONSTATE_UNLOCK = 1, only for WTSINFOEX_LEVEL1_W (level 1).
        AssertEqual<bool?>(true, Win32ComputerUsageProbe.InterpretWtsSessionFlags(1, 0), "level 1, flags 0 (locked)");
        AssertEqual<bool?>(false, Win32ComputerUsageProbe.InterpretWtsSessionFlags(1, 1), "level 1, flags 1 (unlocked)");

        foreach (int flags in new[] { 2, 3, -1, int.MaxValue, int.MinValue })
        {
            AssertTrue(Win32ComputerUsageProbe.InterpretWtsSessionFlags(1, flags) is null, $"level 1, unsupported flags {flags} should be unknown (null)");
        }

        foreach (uint level in new uint[] { 0, 2, 3, uint.MaxValue })
        {
            AssertTrue(Win32ComputerUsageProbe.InterpretWtsSessionFlags(level, 0) is null, $"level {level}, flags 0 should be unknown (null)");
            AssertTrue(Win32ComputerUsageProbe.InterpretWtsSessionFlags(level, 1) is null, $"level {level}, flags 1 should be unknown (null)");
            AssertTrue(Win32ComputerUsageProbe.InterpretWtsSessionFlags(level, 2) is null, $"level {level}, flags 2 should be unknown (null)");
        }

        // The matrix never throws and always returns one of true/false/null.
        bool locked = Win32ComputerUsageProbe.InterpretWtsSessionFlags(1, 0) == true;
        bool unlocked = Win32ComputerUsageProbe.InterpretWtsSessionFlags(1, 1) == false;
        AssertTrue(locked && unlocked, "level 1 flags 0/1 should map to locked/unlocked respectively");
        return Task.CompletedTask;
    }

    private static Task ProbeWtsLockStateSmoke()
    {
        bool ok = Win32ComputerUsageProbe.TryGetWtsLockState(out bool? isLocked, out string? failure);
        Console.WriteLine($"       TryGetWtsLockState(): returned={ok}, isLocked={isLocked?.ToString() ?? "<null>"}, failure={(failure is null ? "<null>" : "\"" + failure + "\"")}");
        AssertTrue(ok, $"TryGetWtsLockState should succeed on the current interactive session; failure={failure ?? "<null>"}");
        AssertTrue(string.IsNullOrEmpty(failure), $"TryGetWtsLockState: failure should be null/empty on success; actual={failure ?? "<null>"}");

        // Independently query WTSINFOEXW and read its documented layout from the raw buffer:
        // Level @ 0, padding @ 4, union @ 8 { SessionId @ +0 (=8), SessionState @ +4 (=12), SessionFlags @ +8 (=16) }.
        // This catches accidentally reading SessionState (offset 12) or a stale offset as SessionFlags.
        const int WtsInfoClassSessionInfoEx = 25;
        bool rawOk = WTSQuerySessionInformationW(0, unchecked((uint)-1), WtsInfoClassSessionInfoEx, out nint buffer, out uint bytesReturned);
        int rawError = Marshal.GetLastWin32Error();
        AssertTrue(rawOk && buffer != 0, $"raw WTSQuerySessionInformation(WTSSessionInfoEx) should succeed; Win32 error {rawError}");
        try
        {
            AssertTrue(bytesReturned >= 20, $"raw WTSINFOEXW should be at least 20 bytes, got {bytesReturned}");
            uint level = unchecked((uint)Marshal.ReadInt32(buffer, 0));
            int sessionId = Marshal.ReadInt32(buffer, 8);
            int sessionState = Marshal.ReadInt32(buffer, 12);
            int sessionFlags = Marshal.ReadInt32(buffer, 16);
            Console.WriteLine($"       raw WTSINFOEXW: bytes={bytesReturned}, Level={level}, SessionId={sessionId}, SessionState={sessionState}, SessionFlags={sessionFlags}");
            AssertEqual(1u, level, "raw WTSINFOEXW Level at offset 0 should be 1 (WTSINFOEX_LEVEL1_W)");
            AssertTrue(ProcessIdToSessionId((uint)Environment.ProcessId, out uint currentSessionId), "ProcessIdToSessionId(current) should succeed");
            AssertEqual((int)currentSessionId, sessionId, "raw WTSINFOEXW SessionId at offset 8 should match the current process session");
            AssertTrue(sessionFlags is 0 or 1, $"raw WTSINFOEXW SessionFlags at offset 16 should be 0 or 1, got {sessionFlags}");
            AssertEqual<bool?>(sessionFlags == 0, isLocked, "TryGetWtsLockState should agree with raw WTSINFOEXW SessionFlags at offset 16");
        }
        finally
        {
            WTSFreeMemory(buffer);
        }

        return Task.CompletedTask;
    }

    private static Task ProbeWtsSessionInfoExLayout()
    {
        static byte[] Make(uint level, int sessionId, int sessionState, int sessionFlags)
        {
            byte[] buffer = new byte[232];
            BinaryPrimitives.WriteUInt32LittleEndian(buffer.AsSpan(0, sizeof(uint)), level);
            BinaryPrimitives.WriteInt32LittleEndian(buffer.AsSpan(4, sizeof(int)), 0x5A5A5A5A); // padding must be ignored
            BinaryPrimitives.WriteInt32LittleEndian(buffer.AsSpan(8, sizeof(int)), sessionId);
            BinaryPrimitives.WriteInt32LittleEndian(buffer.AsSpan(12, sizeof(int)), sessionState);
            BinaryPrimitives.WriteInt32LittleEndian(buffer.AsSpan(16, sizeof(int)), sessionFlags);
            return buffer;
        }

        bool ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(1, 4242, 0, 1), 4242, out bool? isLocked, out string? failure);
        AssertTrue(ok, $"unlocked layout: should succeed; failure={failure ?? "<null>"}");
        AssertEqual<bool?>(false, isLocked, "unlocked layout: SessionFlags @16 = 1 should mean unlocked");
        AssertTrue(failure is null, "unlocked layout: failure should be null");

        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(1, 4242, 1, 0), 4242, out isLocked, out failure);
        AssertTrue(ok, $"locked layout: should succeed; failure={failure ?? "<null>"}");
        AssertEqual<bool?>(true, isLocked, "locked layout: SessionFlags @16 = 0 should mean locked");

        // SessionState @12 = 1 (WsActive) is NOT the lock indicator; SessionFlags @16 must drive the result.
        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(1, 4242, 1, 1), 4242, out isLocked, out failure);
        AssertTrue(ok, "SessionState=1 with SessionFlags=1: should succeed");
        AssertEqual<bool?>(false, isLocked, "SessionState=1 with SessionFlags=1: must use SessionFlags @16, not SessionState @12");
        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(1, 4242, 0, 0), 4242, out isLocked, out failure);
        AssertTrue(ok, "SessionState=0 with SessionFlags=0: should succeed");
        AssertEqual<bool?>(true, isLocked, "SessionState=0 with SessionFlags=0: locked");

        // Minimal buffer: the helper only needs the Level, SessionId and SessionFlags fields.
        byte[] minimal = Make(1, 4242, 0, 1).AsSpan(0, 20).ToArray();
        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(minimal, 4242, out isLocked, out failure);
        AssertTrue(ok, "20-byte minimal WTSINFOEXW buffer: should succeed");
        AssertEqual<bool?>(false, isLocked, "20-byte minimal WTSINFOEXW buffer: unlocked");

        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(1, 4243, 0, 1), 4242, out isLocked, out failure);
        AssertFalse(ok, "wrong session: should fail");
        AssertTrue(isLocked is null, "wrong session: isLocked should be null");
        AssertContains(failure ?? string.Empty, "session 4243, expected 4242", "wrong session: failure detail");

        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(2, 4242, 0, 1), 4242, out isLocked, out failure);
        AssertFalse(ok, "unsupported level: should fail");
        AssertTrue(isLocked is null, "unsupported level: isLocked should be null");
        AssertContains(failure ?? string.Empty, "level 2", "unsupported level: failure detail");
        AssertContains(failure ?? string.Empty, "unsupported SessionFlags 1", "unsupported level: failure detail");

        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(Make(1, 4242, 0, 2), 4242, out isLocked, out failure);
        AssertFalse(ok, "unsupported flags: should fail");
        AssertTrue(isLocked is null, "unsupported flags: isLocked should be null");
        AssertContains(failure ?? string.Empty, "unsupported SessionFlags 2", "unsupported flags: failure detail");

        ok = Win32ComputerUsageProbe.TryInterpretWtsSessionInfoEx(new byte[19], 4242, out isLocked, out failure);
        AssertFalse(ok, "short buffer: should fail");
        AssertTrue(isLocked is null, "short buffer: isLocked should be null");
        AssertContains(failure ?? string.Empty, "insufficient data (19 bytes)", "short buffer: failure detail");

        return Task.CompletedTask;
    }

    [DllImport("wtsapi32.dll", EntryPoint = "WTSQuerySessionInformationW", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool WTSQuerySessionInformationW(nint hServer, uint sessionId, int wtsInfoClass, out nint ppBuffer, out uint pBytesReturned);

    [DllImport("wtsapi32.dll")]
    private static extern void WTSFreeMemory(nint pMemory);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool ProcessIdToSessionId(uint dwProcessId, out uint pSessionId);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetLastInputInfo(ref LastInputInfoTest plii);

    [DllImport("kernel32.dll")]
    private static extern uint GetTickCount();

    private static Task ProbeIdleSecondsArithmetic()
    {
        AssertEqual(0, Win32ComputerUsageProbe.ComputeIdleSeconds(123456, 123456), "equal ticks");
        AssertEqual(60, Win32ComputerUsageProbe.ComputeIdleSeconds(100000, 40000), "60000 ms -> 60s");
        AssertEqual(59, Win32ComputerUsageProbe.ComputeIdleSeconds(99999, 40000), "floor at 59s");
        AssertEqual(1, Win32ComputerUsageProbe.ComputeIdleSeconds(500, uint.MaxValue - 499), "tick wrap: 1000 ms -> 1s");
        AssertEqual(4, Win32ComputerUsageProbe.ComputeIdleSeconds(2000, uint.MaxValue - 1999), "tick wrap: 4000 ms -> 4s");
        AssertEqual(4294967, Win32ComputerUsageProbe.ComputeIdleSeconds(uint.MaxValue, 0), "maximum 32-bit tick difference");
        return Task.CompletedTask;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct LastInputInfoTest
    {
        public uint CbSize;
        public uint DwTime;
    }

    private static ComputerUsageSnapshot Snap(int idleSeconds = 0, bool locked = false, FullscreenApplication? fullscreen = null, string? failureReason = null)
    {
        return new ComputerUsageSnapshot
        {
            IdleSeconds = idleSeconds,
            IsSessionLocked = locked,
            FullscreenApplication = fullscreen,
            FailureReason = failureReason,
        };
    }

    private static string DescribeSnapshot(ComputerUsageSnapshot? snapshot)
    {
        if (snapshot is null)
        {
            return "<null>";
        }

        string failure = snapshot.FailureReason is null ? "<null>" : $"\"{snapshot.FailureReason}\"";
        string fullscreen = snapshot.FullscreenApplication is { } app
            ? $"{app.ProcessName} | title=\"{app.WindowTitle}\" | pid={app.ProcessId} | DisplayName=\"{app.DisplayName}\""
            : "<null>";
        return $"IdleSeconds={snapshot.IdleSeconds}, IsSessionLocked={snapshot.IsSessionLocked}, FailureReason={failure}, FullscreenApplication={fullscreen}";
    }

    private static void AssertTrue(bool condition, string what)
    {
        if (!condition)
        {
            throw new AssertionException($"expected true: {what}");
        }
    }

    private static void AssertFalse(bool condition, string what)
    {
        if (condition)
        {
            throw new AssertionException($"expected false: {what}");
        }
    }

    private static void AssertEqual<T>(T expected, T actual, string what)
    {
        if (!EqualityComparer<T>.Default.Equals(expected, actual))
        {
            throw new AssertionException($"{what}: expected [{FormatValue(expected)}], actual [{FormatValue(actual)}]");
        }
    }

    private static void AssertContains(string haystack, string needle, string what)
    {
        if (haystack is null || !haystack.Contains(needle, StringComparison.Ordinal))
        {
            throw new AssertionException($"{what}: expected to contain [{needle}], actual [{haystack ?? "<null>"}]");
        }
    }

    private static string FormatValue<T>(T value)
    {
        return value switch
        {
            null => "<null>",
            string s => "\"" + s + "\"",
            _ => value.ToString() ?? "<null>",
        };
    }

    private sealed class TestCase
    {
        public TestCase(string name, Func<Task> body)
        {
            Name = name;
            Body = body;
        }

        public string Name { get; }

        public Func<Task> Body { get; }
    }

    private sealed class SkipTestException : Exception
    {
        public SkipTestException(string message)
            : base(message)
        {
        }
    }

    private sealed class AssertionException : Exception
    {
        public AssertionException(string message)
            : base(message)
        {
        }
    }
}
