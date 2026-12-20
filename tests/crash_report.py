#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""SHELL-16: crashes the program on purpose and checks the report zip.

Usage: crash_report.py <program> [<plugin that crashes in zen_plugin_init>]

For every kind of crash (segmentation fault, abort, uncaught exception, qFatal) the program must
die, and the report process it starts must leave a zip with report.txt, actions.txt, log.txt and
system.txt in the crash folder. Runs with its own HOME, offscreen and without the dialog.
With a crashing plugin, the report must name it, and the next start must leave it turned off.
"""
import shutil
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


def environment(home):
    return dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "config"),
                XDG_STATE_HOME=os.path.join(home, "state"), ZEN_CRASH_DIR=os.path.join(home, "crashes"),
                ZEN_RECOVERY_DIR=os.path.join(home, "recovery"), ZEN_CRASH_NO_DIALOG="1",
                QT_QPA_PLATFORM="offscreen", ZEN_LANGUAGE="en")


def wait_for_zip(crashes):
    zips = []
    for _ in range(100):  # the report process runs on its own
        zips = [f for f in os.listdir(crashes) if f.endswith(".zip")] if os.path.isdir(crashes) else []
        leftovers = [f for f in os.listdir(crashes) if not f.endswith(".zip")] if zips else ["?"]
        if zips and not leftovers:
            break
        time.sleep(0.2)
    return zips


def plugin_crash(program, plugin):
    """A plugin that crashes while starting is named in the report and turned off afterwards."""
    with tempfile.TemporaryDirectory() as home:
        plugins = os.path.join(home, "plugins")
        os.makedirs(plugins)
        shutil.copy(plugin, os.path.join(plugins, "crasher.so"))
        env = dict(environment(home), ZEN_PLUGIN_PATH=plugins)
        result = subprocess.run([program, "--new-instance"], env=env, capture_output=True, timeout=60)
        if result.returncode >= 0 and result.returncode < 128:
            return [f"plugin: program did not crash (exit {result.returncode})"]
        crashes = env["ZEN_CRASH_DIR"]
        zips = wait_for_zip(crashes)
        if len(zips) != 1:
            return [f"plugin: expected one zip, found {zips}"]
        with zipfile.ZipFile(os.path.join(crashes, zips[0])) as archive:
            report = archive.read("report.txt").decode()
        if "crashed-in-plugin: crasher" not in report:
            return [f"plugin: report.txt does not name the plugin:\n{report}"]
        settings = ""
        for root, _, files in os.walk(env["XDG_CONFIG_HOME"]):
            for name in files:
                with open(os.path.join(root, name), encoding="utf-8", errors="replace") as f:
                    settings += f.read()
        if "crasher" not in settings or "crashed" not in settings:
            return [f"plugin: the plugin was not turned off:\n{settings}"]
        print("plugin: ok")
    return []


def main(program: str, plugin: str = "") -> int:
    failures = plugin_crash(program, plugin) if plugin else []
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
    sys.exit(main(*sys.argv[1:3]))
