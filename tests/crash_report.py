#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""SHELL-16: crashes the program on purpose and checks the report zip.

Usage: crash_report.py <program>

For every kind of crash (segmentation fault, abort, uncaught exception, qFatal) the program must
die, and the report process it starts must leave a zip with report.txt, actions.txt, log.txt and
system.txt in the crash folder. Runs with its own HOME, offscreen and without the dialog.
"""
import os
import subprocess
import sys
import tempfile
import time
import zipfile

KINDS = {
    "segv": "SIGSEGV",
    "abort": "SIGABRT",
    "exception": "uncaught exception: crash test",
    "fatal": "qFatal: crash test",
}


def main(program: str) -> int:
    failures = []
    for kind, expected in KINDS.items():
        before = len(failures)
        with tempfile.TemporaryDirectory() as home:
            crashes = os.path.join(home, "crashes")
            env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "config"),
                       XDG_STATE_HOME=os.path.join(home, "state"), ZEN_CRASH_DIR=crashes,
                       ZEN_RECOVERY_DIR=os.path.join(home, "recovery"), ZEN_CRASH_NO_DIALOG="1",
                       QT_QPA_PLATFORM="offscreen", ZEN_LANGUAGE="en")
            result = subprocess.run([program, "--crash-test", kind], env=env, capture_output=True, timeout=60)
            if result.returncode >= 0 and result.returncode < 128:
                failures.append(f"{kind}: program did not crash (exit {result.returncode})")
                continue
            zips = []
            for _ in range(100):  # the report process runs on its own
                zips = [f for f in os.listdir(crashes) if f.endswith(".zip")] if os.path.isdir(crashes) else []
                leftovers = [f for f in os.listdir(crashes) if not f.endswith(".zip")] if zips else ["?"]
                if zips and not leftovers:
                    break
                time.sleep(0.2)
            if len(zips) != 1:
                failures.append(f"{kind}: expected one zip, found {zips} in {crashes}")
                continue
            with zipfile.ZipFile(os.path.join(crashes, zips[0])) as archive:
                if archive.testzip() is not None:
                    failures.append(f"{kind}: damaged zip")
                    continue
                names = archive.namelist()
                if names != ["report.txt", "actions.txt", "log.txt", "system.txt"]:
                    failures.append(f"{kind}: unexpected files {names}")
                    continue
                report = archive.read("report.txt").decode()
                actions = archive.read("actions.txt").decode()
                system = archive.read("system.txt").decode()
                if expected not in report or "[stack]" not in report or "build-id: " not in report:
                    failures.append(f"{kind}: report.txt lacks the error or the stack trace:\n{report}")
                if f"crash test: {kind}" not in actions:
                    failures.append(f"{kind}: actions.txt lacks the last action:\n{actions}")
                if "[System]" not in system:
                    failures.append(f"{kind}: system.txt lacks the system information")
                if home in report + actions + system:
                    failures.append(f"{kind}: the home folder appears in the report")
            if len(failures) == before:
                print(f"{kind}: ok ({zips[0]})")
    for failure in failures:
        print("FAIL", failure)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
