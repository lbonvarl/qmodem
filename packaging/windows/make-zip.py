#!/usr/bin/env python3
"""Assemble a portable qmodem for Windows (the GUI, qmodemctl and qmodem-sim)
from an MSVC build, and zip it.

    packaging/windows/make-zip.py <build-dir> <out-dir>

Run it in the MSVC environment (vcvars64.bat), with Qt's windeployqt on PATH or
QT_ROOT_DIR set. It prints the zip's path. The folder <out-dir>/qmodem is left
in place for a look or a run.

  - windeployqt brings the Qt DLLs, plugins and the QML modules the pages import
    (the Qmodem module itself is compiled into qmodem.exe), without translations,
    the software OpenGL renderer or the system shader compilers (Direct3D 11
    uses Qt's precompiled shaders).
  - The offscreen platform plugin is added, for --screenshot without a display.
  - The MSVC runtime DLLs go next to the executables (app-local deployment), so
    no redistributable has to be installed. windeployqt would bring the 25 MB
    vc_redist installer instead.
  - The QML rule of packaging/macos/prune-bundle.py then keeps the modules the
    pages import and what those import; the QML debugger plugins go.
  - Qt DLLs that nothing left imports go, and every import that is left must be
    in the folder or in Windows (System32), with the MSVC runtime in the folder.
"""
import glob
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXECUTABLES = ("qmodem.exe", "qmodemctl.exe", "qmodem-sim.exe")
# Plugin directories the app never loads: QML debugging and profiling.
DROPPED_PLUGIN_DIRS = ("qmltooling",)
RUNTIME_PREFIXES = ("msvcp140", "vcruntime140", "concrt140")


def load_prune_bundle():
    sys.dont_write_bytecode = True  # no __pycache__ in packaging/macos
    spec = importlib.util.spec_from_file_location(
        "prune_bundle", os.path.join(ROOT, "packaging", "macos", "prune-bundle.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def tool(name):
    found = shutil.which(name)
    if not found and os.environ.get("QT_ROOT_DIR"):
        candidate = os.path.join(os.environ["QT_ROOT_DIR"], "bin", name + ".exe")
        found = candidate if os.path.isfile(candidate) else None
    if not found:
        sys.exit(f"make-zip.py: {name} is not on PATH (or in QT_ROOT_DIR\\bin)")
    return found


# ---- PE imports, without third-party modules ------------------------------------

def pe_imports(path):
    """The DLL names (lower case) a PE file imports, normal and delay-loaded."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"MZ":
        return set()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        return set()
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    optional = pe + 24
    magic = struct.unpack_from("<H", data, optional)[0]
    directories = optional + (112 if magic == 0x20B else 96)  # PE32+ or PE32
    table = optional + optional_size
    spans = []
    for i in range(sections):
        s = table + 40 * i
        size, rva, raw_size, raw = struct.unpack_from("<IIII", data, s + 8)
        spans.append((rva, max(size, raw_size), raw))

    def offset(rva):
        for start, size, raw in spans:
            if start <= rva < start + size:
                return raw + rva - start
        return None

    def name_at(rva):
        o = offset(rva)
        return data[o:data.index(b"\0", o)].decode("ascii", "replace").lower() if o is not None else None

    names = set()
    for index, entry_size, name_field in ((1, 20, 12), (13, 32, 4)):  # imports, delay imports
        rva = struct.unpack_from("<I", data, directories + 8 * index)[0]
        o = offset(rva) if rva else None
        while o is not None and o + entry_size <= len(data):
            name_rva = struct.unpack_from("<I", data, o + name_field)[0]
            if not name_rva:
                break
            name = name_at(name_rva)
            if name:
                names.add(name)
            o += entry_size
    return names


def binaries(folder):
    for root, _, files in os.walk(folder):
        for name in files:
            if name.lower().endswith((".exe", ".dll")):
                yield os.path.join(root, name)


def prune_dlls(folder):
    """Drop the top-level DLLs that no executable or plugin imports, directly or
    through another kept DLL."""
    top = {name.lower(): os.path.join(folder, name) for name in os.listdir(folder) if name.lower().endswith(".dll")}
    roots = [p for p in binaries(folder) if os.path.dirname(p) != folder or p.lower().endswith(".exe")]
    keep, queue = set(), [n for p in roots for n in pe_imports(p)]
    while queue:
        name = queue.pop()
        if name in keep or name not in top:
            continue
        keep.add(name)
        queue.extend(pe_imports(top[name]))
    for name in sorted(set(top) - keep):
        os.remove(top[name])
    return sorted(set(top) - keep)


def check_imports(folder):
    """Every import must be in the folder or in Windows; the MSVC runtime must be
    in the folder (a CI runner has Visual Studio's copy in System32)."""
    present = {name.lower() for name in os.listdir(folder)}
    system = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")
    missing = []
    for path in binaries(folder):
        for name in pe_imports(path):
            if name in present or name.startswith(("api-ms-win-", "ext-ms-")):
                continue
            if name.startswith(RUNTIME_PREFIXES) or not os.path.exists(os.path.join(system, name)):
                missing.append(f"{os.path.relpath(path, folder)} needs {name}")
    return missing


def copy_runtime(folder):
    """The MSVC runtime DLLs the binaries import, from Visual Studio's redist folder."""
    redist = os.environ.get("VCToolsRedistDir")
    if not redist:
        sys.exit("make-zip.py: VCToolsRedistDir is not set: run in the MSVC environment (vcvars64.bat)")
    crt = glob.glob(os.path.join(redist, "x64", "Microsoft.VC*.CRT"))
    if not crt:
        sys.exit(f"make-zip.py: no Microsoft.VC*.CRT under {redist}x64")
    wanted = {n for p in binaries(folder) for n in pe_imports(p) if n.startswith(RUNTIME_PREFIXES)}
    available = {name.lower(): os.path.join(crt[0], name) for name in os.listdir(crt[0])}
    for name in sorted(wanted):
        if name not in available:
            sys.exit(f"make-zip.py: {name} is not in {crt[0]}")
        shutil.copy2(available[name], folder)
    # Their own imports (msvcp140 needs vcruntime140).
    more = {n for name in wanted for n in pe_imports(available[name]) if n.startswith(RUNTIME_PREFIXES)} - wanted
    for name in sorted(more):
        shutil.copy2(available[name], folder)
    return sorted(wanted | more)


def size_mb(path):
    return sum(os.path.getsize(p) for p in (os.path.join(r, f) for r, _, fs in os.walk(path) for f in fs)) / 1e6


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    build, out = (os.path.abspath(a) for a in sys.argv[1:])
    version = subprocess.run([os.path.join(build, "qmodemctl.exe"), "--version"], check=True,
                             capture_output=True, text=True).stdout.split()[-1]
    folder = os.path.join(out, "qmodem")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    for name in EXECUTABLES:
        shutil.copy2(os.path.join(build, name), folder)
    shutil.copy2(os.path.join(ROOT, "LICENSE"), folder)
    shutil.copy2(os.path.join(ROOT, "data", "fonts", "FontAwesome-OFL.txt"), folder)

    subprocess.run([tool("windeployqt"), "--qmldir", os.path.join(ROOT, "src", "app", "qml"),
                    "--no-translations", "--no-opengl-sw", "--no-system-d3d-compiler", "--no-system-dxc-compiler",
                    "--no-ffmpeg", "--no-compiler-runtime", "--verbose", "0",
                    *(os.path.join(folder, name) for name in EXECUTABLES)], check=True)
    qmake = subprocess.run([tool("qmake"), "-query", "QT_INSTALL_PLUGINS"], check=True, capture_output=True, text=True)
    shutil.copy2(os.path.join(qmake.stdout.strip(), "platforms", "qoffscreen.dll"), os.path.join(folder, "platforms"))
    runtime = copy_runtime(folder)
    deployed = size_mb(folder)

    prune = load_prune_bundle()
    qml_root = os.path.join(folder, "qml")
    # Modules Qt imports by itself (prune-bundle.py's IMPLIED_MODULES): no page
    # names them, so windeployqt leaves out QtQuick.Controls, which the attached
    # ToolTip needs. Their own files, not the modules below them.
    qt_qml = subprocess.run([tool("qmake"), "-query", "QT_INSTALL_QML"], check=True, capture_output=True, text=True).stdout.strip()
    for name in prune.IMPLIED_MODULES:
        source = os.path.join(qt_qml, *name.split("."))
        target = os.path.join(qml_root, *name.split("."))
        if os.path.isfile(os.path.join(target, "qmldir")) or not os.path.isfile(os.path.join(source, "qmldir")):
            continue
        os.makedirs(target, exist_ok=True)
        entries = os.listdir(source)
        for entry in entries:
            path = os.path.join(source, entry)
            debug = entry.lower().endswith("d.dll") and entry[:-5] + ".dll" in entries  # fooplugind.dll
            if os.path.isfile(path) and not debug and not entry.lower().endswith(".pdb"):
                shutil.copy2(path, target)
    modules = prune.modules_in(qml_root)
    keep = prune.needed_modules(modules, prune.qml_imports(os.path.join(ROOT, "src", "app", "qml")) | set(prune.IMPLIED_MODULES))
    if not keep - set(prune.IMPLIED_MODULES):
        sys.exit(f"make-zip.py: none of the modules the pages import is in {qml_root}")
    prune.prune_qml(qml_root, modules, keep)
    # windeployqt leaves empty directories for the styles it did not copy.
    for root, _, _ in os.walk(qml_root, topdown=False):
        if not os.listdir(root):
            os.rmdir(root)
    for name in DROPPED_PLUGIN_DIRS:
        shutil.rmtree(os.path.join(folder, name), ignore_errors=True)
    dropped = prune_dlls(folder)
    missing = check_imports(folder)
    if missing:
        sys.exit("make-zip.py: missing after pruning:\n  " + "\n  ".join(missing))

    zip_path = os.path.join(out, f"qmodem-{version}-windows-x64.zip")
    if os.path.exists(zip_path):
        os.remove(zip_path)
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for root, _, files in os.walk(folder):
            for name in sorted(files):
                path = os.path.join(root, name)
                z.write(path, os.path.relpath(path, out))
    print(f"make-zip.py: {deployed:.0f} MB deployed -> {size_mb(folder):.0f} MB, zip {os.path.getsize(zip_path) / 1e6:.1f} MB; "
          f"MSVC runtime: {' '.join(runtime)}; QML modules: {' '.join(sorted(keep))}; "
          f"DLLs dropped: {' '.join(dropped) or 'none'}", file=sys.stderr)
    print(zip_path)


if __name__ == "__main__":
    main()
