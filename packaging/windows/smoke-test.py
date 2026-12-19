#!/usr/bin/env python3
"""Run the Windows zip as a machine without Qt or Visual Studio would.

    packaging/windows/smoke-test.py <qmodem-X.Y.Z-windows-x64.zip> <out-dir>

Unpacks the zip into a fresh directory and runs it with PATH reduced to Windows'
own directories and Qt's variables removed: qmodemctl --version, the bundled
qmodem-sim (nRF9151), qmodemctl against it, and the GUI rendering pages
offscreen into <out-dir>. A GUI that exits badly, a missing capture, or a QML
module or library that does not load fails the test. Settings and state go to
a temporary directory.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

PAGES = ("overview", "radio", "sim", "esim", "data", "gnss", "terminal", "device", "settings", "setup")
FAILURES = re.compile(r'module "[^"]+" is not installed|is not a type|Component is not ready|'
                      r"Cannot load library|Could not load the Qt platform plugin|Failed to create RHI|"
                      r"plugin cannot be loaded", re.I)


def clean_env(home):
    windows = os.environ.get("SystemRoot", r"C:\Windows")
    env = {k: v for k, v in os.environ.items()
           if not k.upper().startswith(("QT_", "QML", "QML2_")) and k.upper() not in ("PATH", "VCTOOLSREDISTDIR")}
    env["PATH"] = os.pathsep.join((os.path.join(windows, "System32"), windows, os.path.join(windows, "System32", "Wbem")))
    env.update({
        "QT_QPA_PLATFORM": "offscreen",
        "QT_QPA_FONTDIR": os.path.join(windows, "Fonts"),
        "QT_QUICK_BACKEND": "software",
        "QT_FORCE_STDERR_LOGGING": "1",
        "XDG_CONFIG_HOME": os.path.join(home, "config"),
        "XDG_STATE_HOME": os.path.join(home, "state"),
    })
    return env


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    zip_path, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    os.makedirs(out, exist_ok=True)
    work = tempfile.mkdtemp(prefix="qmodem-smoke-")
    failures = []
    sim = None
    try:
        with zipfile.ZipFile(zip_path) as z:
            z.extractall(work)
        app = os.path.join(work, "qmodem")
        env = clean_env(work)

        def run(args, timeout=60):
            return subprocess.run([os.path.join(app, args[0]), *args[1:]], env=env, cwd=work,
                                  capture_output=True, text=True, errors="replace", timeout=timeout)

        version = run(["qmodemctl.exe", "--version"])
        print(f"qmodemctl --version: {version.stdout.strip() or version.stderr.strip()} (exit {version.returncode})")
        if version.returncode != 0 or not version.stdout.strip():
            failures.append("qmodemctl --version")

        info = os.path.join(work, "sim.info")
        sim = subprocess.Popen([os.path.join(app, "qmodem-sim.exe"), "--model", "nrf9151", "--fix-delay", "2", "--info", info],
                               env=env, cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        for _ in range(50):
            if os.path.exists(info) and os.path.getsize(info) > 0:
                break
            time.sleep(0.1)
        at = ""
        if os.path.exists(info):
            for line in open(info, encoding="latin-1").read().splitlines():
                if line.startswith("AT="):
                    at = line[3:]
        if not at:
            sys.exit("smoke-test.py: the bundled qmodem-sim did not start")
        cgmm = run(["qmodemctl.exe", "--port", at, "at", "AT+CGMM"])
        print(f"qmodemctl at AT+CGMM: {' '.join(cgmm.stdout.split())} (exit {cgmm.returncode})")
        if cgmm.returncode != 0 or "nRF9151" not in cgmm.stdout:
            failures.append("qmodemctl against the bundled simulator")

        for page in PAGES:
            png = os.path.join(out, f"{page}.png")
            if os.path.exists(png):
                os.remove(png)
            gui = run(["qmodem.exe", "--no-system", "--at", at, "--page", page, "--size", "1440x940",
                       "--screenshot", png, "--screenshot-delay", "5000"], timeout=90)
            with open(os.path.join(out, f"{page}.log"), "w", encoding="utf-8") as log:
                log.write(gui.stdout + gui.stderr)
            problems = sorted(set(FAILURES.findall(gui.stdout + gui.stderr)))
            ok = gui.returncode == 0 and os.path.exists(png) and os.path.getsize(png) > 0 and not problems
            print(f"{page}: {'ok' if ok else 'FAILED'} (exit {gui.returncode}{', ' + '; '.join(problems) if problems else ''})")
            if not ok:
                failures.append(page)
    finally:
        if sim:
            sim.kill()
            sim.wait()
        shutil.rmtree(work, ignore_errors=True)
    if failures:
        sys.exit("smoke-test.py: failed: " + ", ".join(failures))
    print(f"smoke-test.py: the zip runs without Qt or Visual Studio on PATH; captures in {out}")


if __name__ == "__main__":
    main()
