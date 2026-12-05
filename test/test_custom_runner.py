import re

import click
from platformio.test.result import TestCase, TestStatus
from platformio.test.runners.base import TestRunnerBase


class CustomTestRunner(TestRunnerBase):
    """Minimal offline runner parsing [PASS]/[FAIL] lines from native binaries."""

    TESTCASE_PARSE_RE = re.compile(
        r"^\[(?P<status>PASS|FAIL)\]\s+(?P<name>[^:]+)(?::\s*(?P<message>.*))?$"
    )

    def configure_build_env(self, env):
        env.Append(PIOTEST_SRC_FILTER=["+<native/*.cpp>"])
        return env

    def on_testing_line_output(self, line):
        click.echo(line, nl=False)
        stripped = (line or "").strip()
        match = self.TESTCASE_PARSE_RE.match(stripped)
        if not match:
            return
        status = (
            TestStatus.PASSED
            if match.group("status") == "PASS"
            else TestStatus.FAILED
        )
        self.test_suite.add_case(
            TestCase(
                name=match.group("name").strip(),
                status=status,
                message=(match.group("message") or "").strip() or None,
                stdout=stripped,
            )
        )
