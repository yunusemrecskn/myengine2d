"""The QA runner must not turn missing, partial, hanging or invalid checks green."""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("qa", Path(__file__).resolve().parents[1] / "tools/qa.py")
qa = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qa)


class RunnerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.out = Path(self.temp.name)
        self.run = qa.Run(self.out, {"profile": "smoke"})

    def tearDown(self):
        self.temp.cleanup()

    def command(self, code, **kw):
        return self.run.command("probe", [sys.executable, "-c", code], **kw)

    def test_validation_error_overrides_zero_exit(self):
        self.assertFalse(self.command("print('Validation Error: bad lifetime')"))

    def test_single_config_ignores_leftover_debug_directory(self):
        (self.out / "Debug").mkdir()
        self.assertEqual(qa.binary_directory(self.out, "CMAKE_BUILD_TYPE:STRING=Debug", "Debug"), self.out)
        self.assertEqual(qa.binary_directory(self.out, "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release", "Release"), self.out / "Release")

    def test_missing_binary_is_blocked(self):
        self.assertFalse(self.run.command("missing", [self.out / "missing-executable"]))
        self.assertEqual(self.run.tests[0]["status"], "BLOCKED")

    def test_blank_game_with_startup_error_cannot_pass(self):
        self.assertFalse(self.command("print('[ERROR] Script module could not load')", strict_errors=True))

    def test_missing_completion_marker_fails(self):
        self.assertFalse(self.command("print('started')", marker="finished"))

    def test_missing_artifact_fails(self):
        self.assertFalse(self.command("print('done')", files=[self.out / "missing.png"]))

    def test_timeout_preserves_report(self):
        self.assertFalse(self.command("import time; time.sleep(30)", timeout=.2))
        result = json.loads((self.out / "results.json").read_text())
        self.assertEqual(result["tests"][0]["status"], "FAIL")
        self.assertFalse(result["passed_requested_checks"])

    def test_zero_exit_and_artifact_are_recorded(self):
        artifact = self.out / "image.png"
        artifact.touch()
        self.assertTrue(self.command("print('finished')", marker="finished", files=[artifact]))
        self.assertTrue(json.loads((self.out / "results.json").read_text())["passed_requested_checks"])


if __name__ == "__main__":
    unittest.main()
