"""Regression coverage for MaaAssistantArknights#19508.

The WPF GUI has no standalone unit-test host in this repository, so this test
checks the source-level contract at the boundary that caused the bug: a value
loaded from configuration must be pushed to Core during a fresh startup, not
only from the settings setter. It also protects the Core opt-in default and the
release guard that must remain in place.

Before the fix, a saved KillAdbOnExit=true is initialized without invoking the
setter; AsstProxy.Init pushes only keys 2/3/4, so Core keeps its false default
and never runs the release command.
"""

from __future__ import annotations

import re
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]
ASST_PROXY = ROOT / "src/MaaWpfGui/Main/AsstProxy.cs"
CONNECT_MODEL = (
    ROOT
    / "src/MaaWpfGui/ViewModels/UserControl/Settings/ConnectSettingsUserControlModel.cs"
)
ADB_CONTROLLER = ROOT / "src/MaaCore/Controller/AdbController.cpp"
ADB_CONTROLLER_HEADER = ROOT / "src/MaaCore/Controller/AdbController.h"
FAILURE_MARKER = "MAA19508_REGRESSION_FAIL_STARTUP_KILL_ADB_NOT_RESTORED"


def method_section(source: str, signature: str, end_marker: str) -> str:
    start = source.index(signature)
    end = source.index(end_marker, start)
    return source[start:end]


def startup_option_source(asst_proxy: str, connect_model: str) -> str:
    startup = method_section(
        asst_proxy, "public void Init()", "_runningState.SetInit(true);"
    )
    if re.search(
        r"SettingsViewModel\.ConnectSettings\.UpdateInstanceSettings\(\)", startup
    ):
        return method_section(
            connect_model,
            "public void UpdateInstanceSettings()",
            "\n    /// <summary>",
        )
    return startup


def kill_adb_expression(option_source: str) -> str | None:
    match = re.search(
        r"AsstSetInstanceOption\(\s*InstanceOptionKey\.KillAdbOnExit\s*,\s*"
        r"(?P<expression>[^;]+?)\s*\);",
        option_source,
    )
    return match.group("expression") if match else None


def kill_adb_property(connect_model: str) -> str:
    start = connect_model.index("public bool KillAdbOnExit")
    initializer = "} = ConfigFactory.CurrentConfig.Gui.ConnectSettings.KillAdbOnExit;"
    end = connect_model.index(initializer, start) + len(initializer)
    return connect_model[start:end]


class MarkerResult(unittest.TextTestResult):
    """Print a stable marker for workflow automation when a test fails."""

    def _write_marker(self) -> None:
        self.stream.writeln(FAILURE_MARKER)

    def addFailure(self, test, err):  # noqa: N802 - unittest API
        super().addFailure(test, err)
        self._write_marker()

    def addError(self, test, err):  # noqa: N802 - unittest API
        super().addError(test, err)
        self._write_marker()


class KillAdbOnExitStartupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.asst_proxy = ASST_PROXY.read_text(encoding="utf-8-sig")
        cls.connect_model = CONNECT_MODEL.read_text(encoding="utf-8-sig")
        cls.adb_controller = ADB_CONTROLLER.read_text(encoding="utf-8-sig")
        cls.adb_controller_header = ADB_CONTROLLER_HEADER.read_text(
            encoding="utf-8-sig"
        )
        cls.option_source = startup_option_source(
            cls.asst_proxy, cls.connect_model
        )

    def test_saved_enabled_value_is_pushed_during_startup(self):
        expression = kill_adb_expression(self.option_source)
        self.assertIsNotNone(
            expression,
            "fresh startup does not push InstanceOptionKey.KillAdbOnExit",
        )
        self.assertRegex(
            expression,
            r'KillAdbOnExit\s*\?\s*"1"\s*:\s*"0"',
            "startup must map saved true to key 5 value '1' and false to '0'",
        )

    def test_saved_disabled_value_is_pushed_during_startup(self):
        expression = kill_adb_expression(self.option_source)
        self.assertIsNotNone(
            expression,
            "fresh startup does not push InstanceOptionKey.KillAdbOnExit",
        )
        self.assertRegex(
            expression,
            r'KillAdbOnExit\s*\?\s*"1"\s*:\s*"0"',
            "an explicitly saved false must also be restored to Core",
        )

    def test_setter_still_pushes_runtime_changes(self):
        property_source = kill_adb_property(self.connect_model)
        self.assertRegex(
            property_source,
            r"UpdateInstanceSettings\(\)\s*;",
            "changing the setting at runtime must keep updating Core",
        )
        self.assertRegex(
            method_section(
                self.connect_model,
                "public void UpdateInstanceSettings()",
                "\n    /// <summary>",
            ),
            r"AsstSetInstanceOption\(\s*InstanceOptionKey\.KillAdbOnExit\s*,",
            "UpdateInstanceSettings must contain the key 5 push",
        )

    def test_core_option_defaults_to_disabled(self):
        self.assertRegex(
            self.adb_controller_header,
            r"bool m_kill_adb_on_exit\s*=\s*false\s*;",
            "Core must remain opt-in when no startup value is supplied",
        )

    def test_release_requires_option_and_release_command(self):
        self.assertRegex(
            self.adb_controller,
            r"(?s)void asst::AdbController::release\(\).*?"
            r"if \(m_kill_adb_on_exit && !m_adb\.release\.empty\(\)\).*?"
            r"release_adb\(m_adb\.release, 20'000\)",
            "release must stay gated by both the option and a configured command",
        )


if __name__ == "__main__":
    unittest.main(testRunner=unittest.TextTestRunner(resultclass=MarkerResult))
