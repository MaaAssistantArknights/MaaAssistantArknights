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
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using MaaWpfGui.Utilities.ComputerUsage;

namespace ComputerUsageGuardTests;

/// <summary>
/// Zero-dependency console test suite for the computer usage guard (evaluator, detector and Win32 probe).
/// Production sources are compiled directly into this assembly through the csproj Compile links.
/// </summary>
internal static class Program
{
    private const int FullscreenWindowSafetyMs = 1000;
    private const uint MonitorDefaultToNearest = 2;
    private const uint WmClose = 0x0010;
    private const int SwShow = 5;
    private const string FullscreenReadyMarker = "FULLSCREEN_READY";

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

        if (args.Contains("--fullscreen-window"))
        {
            return RunFullscreenWindow(args);
        }

        return RunAllTests(args);
    }

    private static int RunAllTests(string[] args)
    {
        List<TestCase> tests = BuildTestCases(args);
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

    private static List<TestCase> BuildTestCases(string[] args)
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
            new("09 Probe: IsExcludedProcessName excludes MAA/MuMu/Nemu and allows other apps", ProbeExcludedProcessNames),
            new("10 Detector: disabled feature does not invoke capture", DetectorDisabledSkipsCapture),
            new("11 Detector: injected fake capture normal path", DetectorFakeCaptureNormalPath),
            new("12 Detector: capture exception fails closed", DetectorCaptureException),
            new("13 Detector: timeout fails closed without hanging", DetectorTimeout),
            new("14 Detector: threshold clamping through CheckAsync", DetectorThresholdClamping),
            new("15 Probe: real Win32 Capture read-only smoke", ProbeCaptureSmoke),
            new("16 Detector: real Win32 Instance read-only smoke", DetectorInstanceSmoke),
            new("17 Probe: InterpretWtsSessionFlags matrix (level 1 flags 0/1/other; level != 1)", ProbeInterpretWtsSessionFlags),
            new("18 Probe: real TryGetWtsLockState read-only smoke (unlocked desktop)", ProbeWtsLockStateSmoke),
            new("19 Probe: real fullscreen window live detection (brief; auto-skips when unsafe)", () => FullscreenLiveTest(args)),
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

        // Failure takes precedence over a locked session: conservative fail-closed behavior.
        FullscreenApplication app = new("vlc", "Movie", 1);
        ComputerUsageDecision lockedFailure = ComputerUsageEvaluator.Evaluate(true, 5, Snap(0, locked: true, fullscreen: app, failureReason: "OpenInputDesktop failed (Win32 error 5)"));
        AssertEqual(ComputerUsageReason.DetectionFailed, lockedFailure.Reason, "FailureReason + locked: reason (fail closed)");
        AssertTrue(lockedFailure.ShouldIntercept, "FailureReason + locked: ShouldIntercept");
        AssertContains(lockedFailure.DiagnosticReason, "OpenInputDesktop failed (Win32 error 5)", "FailureReason + locked: DiagnosticReason");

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

        // End-to-end with the evaluator: the probe filters MAA/MuMu/Nemu out of FullscreenApplication,
        // so an excluded fullscreen foreground process reaches the evaluator as "no fullscreen app".
        foreach (string excludedName in new[] { "MAA", "MuMuPlayer", "NemuPlayer" })
        {
            AssertTrue(Win32ComputerUsageProbe.IsExcludedProcessName(excludedName), $"{excludedName} should be excluded");
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, 5, Snap(3600, locked: false, fullscreen: null));
            AssertEqual(ComputerUsageReason.Idle, decision.Reason, $"excluded process {excludedName}: evaluator reason");
            AssertFalse(decision.ShouldIntercept, $"excluded process {excludedName}: ShouldIntercept");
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
        AssertTrue(snapshot.IdleSeconds >= 0, $"IdleSeconds must be >= 0, got {snapshot.IdleSeconds}");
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
        AssertEqual<bool?>(false, isLocked, "TryGetWtsLockState: isLocked on the current unlocked desktop");
        AssertTrue(string.IsNullOrEmpty(failure), $"TryGetWtsLockState: failure should be null/empty on success; actual={failure ?? "<null>"}");
        return Task.CompletedTask;
    }

    private static Task FullscreenLiveTest(string[] args)
    {
        bool force = args.Contains("--force-fullscreen");
        string? skipEnv = Environment.GetEnvironmentVariable("COMPUTER_USAGE_GUARD_SKIP_FULLSCREEN");
        if (args.Contains("--no-fullscreen") || string.Equals(skipEnv, "1", StringComparison.Ordinal) || string.Equals(skipEnv, "true", StringComparison.OrdinalIgnoreCase))
        {
            throw new SkipTestException("skipped by --no-fullscreen / COMPUTER_USAGE_GUARD_SKIP_FULLSCREEN");
        }

        if (!Environment.UserInteractive)
        {
            throw new SkipTestException("current process is not interactive");
        }

        IntPtr previousForeground = GetForegroundWindow();
        if (previousForeground == IntPtr.Zero)
        {
            throw new SkipTestException("no foreground window available on the current desktop");
        }

        Console.WriteLine($"       previous foreground: {DescribeWindow(previousForeground)}");

        List<string> sensitiveProcesses = FindGuardSensitiveProcesses();
        if (!force && sensitiveProcesses.Count > 0)
        {
            throw new SkipTestException($"MAA/emulator process detected ({string.Join(", ", sensitiveProcesses)}); refusing to cover the screen and disturb the production instance. Re-run with --force-fullscreen to override.");
        }

        if (!force && IsWindowFullscreen(previousForeground))
        {
            throw new SkipTestException("another fullscreen application is currently in the foreground; refusing to cover it. Re-run with --force-fullscreen to override.");
        }

        string marker = "ComputerUsageGuardTests Fullscreen Probe " + Guid.NewGuid().ToString("N");
        string processPath = Environment.ProcessPath ?? throw new InvalidOperationException("Cannot determine the current executable path.");
        string? entryAssembly = Assembly.GetEntryAssembly()?.Location;
        ProcessStartInfo startInfo = new()
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true,
        };
        if (string.Equals(Path.GetFileNameWithoutExtension(processPath), "dotnet", StringComparison.OrdinalIgnoreCase) && !string.IsNullOrEmpty(entryAssembly))
        {
            startInfo.FileName = processPath;
            startInfo.ArgumentList.Add(entryAssembly);
        }
        else
        {
            startInfo.FileName = processPath;
        }

        startInfo.ArgumentList.Add("--fullscreen-window");
        startInfo.ArgumentList.Add("--title=" + marker);

        StringBuilder childStdout = new();
        StringBuilder childStderr = new();
        object gate = new();
        using Process child = new() { StartInfo = startInfo };
        child.OutputDataReceived += (_, e) =>
        {
            if (e.Data is not null)
            {
                lock (gate)
                {
                    childStdout.AppendLine(e.Data);
                }
            }
        };
        child.ErrorDataReceived += (_, e) =>
        {
            if (e.Data is not null)
            {
                lock (gate)
                {
                    childStderr.AppendLine(e.Data);
                }
            }
        };
        child.Start();
        child.BeginOutputReadLine();
        child.BeginErrorReadLine();
        int childPid = child.Id;
        string expectedProcessName;
        try
        {
            using Process childProcess = Process.GetProcessById(childPid);
            expectedProcessName = childProcess.ProcessName;
        }
        catch (ArgumentException)
        {
            expectedProcessName = Path.GetFileNameWithoutExtension(processPath);
        }

        IntPtr childHwnd = IntPtr.Zero;
        bool foregroundIsChild = false;
        bool childReady;
        ComputerUsageSnapshot? postSnapshot = null;
        bool restored = false;
        bool previousStillExists = false;
        try
        {
            Stopwatch sw = Stopwatch.StartNew();
            long lastNudge = -1000;
            while (sw.ElapsedMilliseconds < 4000)
            {
                if (child.HasExited)
                {
                    break;
                }

                if (childHwnd == IntPtr.Zero)
                {
                    childHwnd = child.MainWindowHandle;
                }

                IntPtr foreground = GetForegroundWindow();
                if (foreground != IntPtr.Zero)
                {
                    _ = GetWindowThreadProcessId(foreground, out uint foregroundPid);
                    if (foregroundPid == (uint)childPid)
                    {
                        foregroundIsChild = true;
                        childHwnd = foreground;
                        break;
                    }
                }

                if (childHwnd != IntPtr.Zero && sw.ElapsedMilliseconds - lastNudge >= 200)
                {
                    ForceForeground(childHwnd);
                    lastNudge = sw.ElapsedMilliseconds;
                }

                Thread.Sleep(20);
            }

            string stdoutDiag;
            string stderrDiag;
            lock (gate)
            {
                stdoutDiag = childStdout.ToString().Trim();
                stderrDiag = childStderr.ToString().Trim();
                childReady = stdoutDiag.Contains(FullscreenReadyMarker, StringComparison.Ordinal);
            }

            if (!foregroundIsChild)
            {
                if (child.HasExited)
                {
                    throw new AssertionException($"fullscreen test child exited early (exit code {child.ExitCode}); stdout=[{stdoutDiag}] stderr=[{stderrDiag}]");
                }

                throw new SkipTestException($"could not make the test fullscreen window foreground within 4 s (childReady={childReady}, childHwnd=0x{childHwnd.ToInt64():X}, foreground=0x{GetForegroundWindow().ToInt64():X}); stdout=[{stdoutDiag}] stderr=[{stderrDiag}]");
            }

            // Give DWM a moment to finish the foreground transition, then make sure we still own the foreground.
            Thread.Sleep(200);
            if (GetForegroundWindow() != childHwnd)
            {
                ForceForeground(childHwnd);
                Thread.Sleep(150);
            }

            if (GetForegroundWindow() != childHwnd)
            {
                throw new SkipTestException($"foreground was taken by another window before capture (expected 0x{childHwnd.ToInt64():X}, actual 0x{GetForegroundWindow().ToInt64():X}); skipping to avoid a flaky result");
            }

            ComputerUsageSnapshot snapshot = Win32ComputerUsageProbe.Capture();
            Console.WriteLine($"       foreground test window: pid={childPid}, expectedProcess={expectedProcessName}, hwnd=0x{childHwnd.ToInt64():X}, title=\"{marker}\"");
            Console.WriteLine($"       snapshot: {DescribeSnapshot(snapshot)}");
            AssertTrue(string.IsNullOrWhiteSpace(snapshot.FailureReason), $"probe reported FailureReason while a fullscreen test window was foreground: {snapshot.FailureReason ?? "<null>"}");
            FullscreenApplication? app = snapshot.FullscreenApplication;
            AssertTrue(app is not null, $"probe did not report the foreground fullscreen test window: {DescribeSnapshot(snapshot)}");
            AssertEqual((uint)childPid, app!.ProcessId, "FullscreenApplication.ProcessId");
            AssertTrue(string.Equals(app.ProcessName, expectedProcessName, StringComparison.OrdinalIgnoreCase), $"FullscreenApplication.ProcessName expected \"{expectedProcessName}\", actual \"{app.ProcessName}\"");
            AssertContains(app.WindowTitle, marker, "FullscreenApplication.WindowTitle");
            AssertContains(app.DisplayName, expectedProcessName, "FullscreenApplication.DisplayName process");
            AssertContains(app.DisplayName, marker, "FullscreenApplication.DisplayName title");
            ComputerUsageDecision decision = ComputerUsageEvaluator.Evaluate(true, 60, new ComputerUsageSnapshot { IdleSeconds = 86400, FullscreenApplication = app });
            AssertEqual(ComputerUsageReason.FullscreenApplication, decision.Reason, "Evaluator with real fullscreen app and 1-day idle");
            AssertTrue(decision.ShouldIntercept, "ShouldIntercept with real fullscreen app and 1-day idle");
            Console.WriteLine($"       Evaluate(true, 60, idle=86400, real detected app): Reason={decision.Reason}, ShouldIntercept={decision.ShouldIntercept}, DisplayName=\"{app.DisplayName}\"");
        }
        finally
        {
            CloseChild(child, childHwnd);
            restored = RestoreForeground(previousForeground);
            Thread.Sleep(150);
            postSnapshot = Win32ComputerUsageProbe.Capture();
            previousStillExists = IsWindow(previousForeground);
            Console.WriteLine($"       after cleanup: foregroundRestored={restored}, previousForegroundStillExists={previousStillExists}, currentForeground={DescribeWindow(GetForegroundWindow())}, postSnapshot={DescribeSnapshot(postSnapshot)}");
            if (!restored && previousStillExists)
            {
                Console.WriteLine("       [WARN] failed to restore the previously foreground window; the fullscreen test window itself has been closed.");
            }
        }

        AssertTrue(postSnapshot is not null, "post-cleanup snapshot must not be null");
        AssertTrue(string.IsNullOrWhiteSpace(postSnapshot!.FailureReason), $"probe failed after cleanup: {postSnapshot.FailureReason ?? "<null>"}");
        AssertTrue(postSnapshot.FullscreenApplication?.ProcessId != (uint)childPid, "closed fullscreen test process must not be reported after cleanup");
        AssertTrue(restored || !previousStillExists, $"previous foreground window was not restored (hwnd=0x{previousForeground.ToInt64():X})");
        Console.WriteLine("       fullscreen window closed and previous foreground restored");
        return Task.CompletedTask;
    }

    private static int RunFullscreenWindow(string[] args)
    {
        string title = "ComputerUsageGuardTests Fullscreen Probe";
        foreach (string arg in args)
        {
            if (arg.StartsWith("--title=", StringComparison.Ordinal))
            {
                title = arg["--title=".Length..];
            }
        }

        try
        {
            Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Screen? screen = Screen.PrimaryScreen ?? Screen.AllScreens.FirstOrDefault();
            if (screen is null)
            {
                Console.Error.WriteLine("No screen available for the fullscreen probe window.");
                return 2;
            }

            using Form form = new()
            {
                Text = title,
                FormBorderStyle = FormBorderStyle.None,
                StartPosition = FormStartPosition.Manual,
                AutoScaleMode = AutoScaleMode.None,
                ShowInTaskbar = false,
                TopMost = true,
                MinimizeBox = false,
                MaximizeBox = false,
                ControlBox = false,
                BackColor = System.Drawing.Color.FromArgb(16, 24, 40),
            };
            form.Bounds = screen.Bounds;
            using System.Windows.Forms.Timer safetyTimer = new() { Interval = FullscreenWindowSafetyMs };
            safetyTimer.Tick += (_, _) =>
            {
                safetyTimer.Stop();
                form.Close();
            };
            form.Shown += (_, _) =>
            {
                safetyTimer.Start();
                form.Activate();
                ForceForeground(form.Handle);
                Console.WriteLine($"{FullscreenReadyMarker} pid={Environment.ProcessId} hwnd=0x{form.Handle.ToInt64():X} form={form.Bounds.X},{form.Bounds.Y},{form.Bounds.Width},{form.Bounds.Height} screen={screen.Bounds.X},{screen.Bounds.Y},{screen.Bounds.Width},{screen.Bounds.Height}");
                Console.Out.Flush();
            };
            form.KeyDown += (_, e) =>
            {
                if (e.KeyCode == Keys.Escape)
                {
                    form.Close();
                }
            };
            Application.Run(form);
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("Fullscreen probe window failed: " + ex);
            return 3;
        }
    }

    private static void CloseChild(Process child, IntPtr hwnd)
    {
        try
        {
            if (child.HasExited)
            {
                return;
            }

            IntPtr target = hwnd != IntPtr.Zero ? hwnd : child.MainWindowHandle;
            if (target != IntPtr.Zero)
            {
                _ = PostMessage(target, WmClose, IntPtr.Zero, IntPtr.Zero);
            }

            if (!child.WaitForExit(1000))
            {
                child.Kill(entireProcessTree: true);
                _ = child.WaitForExit(1000);
            }
        }
        catch (Exception)
        {
            try
            {
                if (!child.HasExited)
                {
                    child.Kill();
                }
            }
            catch (Exception)
            {
            }
        }
    }

    private static bool RestoreForeground(IntPtr previousForeground)
    {
        if (previousForeground == IntPtr.Zero || !IsWindow(previousForeground))
        {
            return true;
        }

        for (int attempt = 0; attempt < 6; attempt++)
        {
            if (GetForegroundWindow() == previousForeground)
            {
                return true;
            }

            ForceForeground(previousForeground);
            Thread.Sleep(80);
        }

        return GetForegroundWindow() == previousForeground;
    }

    private static void ForceForeground(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero)
        {
            return;
        }

        uint foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), out _);
        uint currentThread = GetCurrentThreadId();
        bool attached = foregroundThread != 0 && foregroundThread != currentThread && AttachThreadInput(currentThread, foregroundThread, true);
        try
        {
            _ = ShowWindow(hwnd, SwShow);
            _ = BringWindowToTop(hwnd);
            _ = SetForegroundWindow(hwnd);
            _ = SetFocus(hwnd);
        }
        finally
        {
            if (attached)
            {
                _ = AttachThreadInput(currentThread, foregroundThread, false);
            }
        }
    }

    private static List<string> FindGuardSensitiveProcesses()
    {
        List<string> result = new();
        foreach (Process process in Process.GetProcesses())
        {
            using (process)
            {
                try
                {
                    string name = process.ProcessName;
                    bool sensitive = name.StartsWith("MAA", StringComparison.OrdinalIgnoreCase)
                        || name.Equals("MuMuPlayer", StringComparison.OrdinalIgnoreCase)
                        || name.StartsWith("MuMuNxDevice", StringComparison.OrdinalIgnoreCase)
                        || name.StartsWith("MuMuVMMHeadless", StringComparison.OrdinalIgnoreCase)
                        || name.StartsWith("Nemu", StringComparison.OrdinalIgnoreCase);
                    if (sensitive)
                    {
                        result.Add($"{name}({process.Id})");
                    }
                }
                catch (InvalidOperationException)
                {
                }
            }
        }

        result.Sort(StringComparer.Ordinal);
        return result;
    }

    private static bool IsWindowFullscreen(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero || !IsWindow(hwnd) || !GetWindowRect(hwnd, out RECT rect))
        {
            return false;
        }

        IntPtr monitor = MonitorFromWindow(hwnd, MonitorDefaultToNearest);
        if (monitor == IntPtr.Zero)
        {
            return false;
        }

        MONITORINFO info = new() { cbSize = Marshal.SizeOf<MONITORINFO>() };
        if (!GetMonitorInfo(monitor, ref info))
        {
            return false;
        }

        RECT screen = info.rcMonitor;
        const int tolerance = 8;
        return rect.Left <= screen.Left + tolerance
            && rect.Top <= screen.Top + tolerance
            && rect.Right >= screen.Right - tolerance
            && rect.Bottom >= screen.Bottom - tolerance;
    }

    private static string DescribeWindow(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero)
        {
            return "<none>";
        }

        _ = GetWindowThreadProcessId(hwnd, out uint pid);
        string processName = "?";
        try
        {
            using Process process = Process.GetProcessById((int)pid);
            processName = process.ProcessName;
        }
        catch (Exception)
        {
        }

        StringBuilder title = new(512);
        _ = GetWindowText(hwnd, title, title.Capacity);
        return $"hwnd=0x{hwnd.ToInt64():X}, pid={pid}, process={processName}, title=\"{title}\"";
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

    [StructLayout(LayoutKind.Sequential)]
    private struct RECT
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MONITORINFO
    {
        public int cbSize;
        public RECT rcMonitor;
        public RECT rcWork;
        public uint dwFlags;
    }

    [DllImport("user32.dll")]
    private static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetForegroundWindow(IntPtr hWnd);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool BringWindowToTop(IntPtr hWnd);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

    [DllImport("user32.dll")]
    private static extern IntPtr SetFocus(IntPtr hWnd);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, [MarshalAs(UnmanagedType.Bool)] bool fAttach);

    [DllImport("kernel32.dll")]
    private static extern uint GetCurrentThreadId();

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool IsWindow(IntPtr hWnd);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);

    [DllImport("user32.dll")]
    private static extern IntPtr MonitorFromWindow(IntPtr hwnd, uint flags);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetMonitorInfo(IntPtr hMonitor, ref MONITORINFO lpmi);

    [DllImport("user32.dll", EntryPoint = "GetWindowTextW", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
}
