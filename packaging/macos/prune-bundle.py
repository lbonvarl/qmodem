#!/usr/bin/env python3
"""Remove from a deployed qmodem.app what the app cannot load.

    prune-bundle.py <qmodem.app> <qml source dir>

macdeployqt copies every QML module the import scanner reaches, and the scanner
follows the optional imports of QtQuick.Controls: all eight styles, and through
them Dialogs, Particles, LocalStorage, the SQL drivers and QtWidgets. qmodem
uses the Basic style only. This keeps:

  - the QML modules the app's own QML imports, and those they import in turn;
  - the plugins of the kept modules and every non-QML plugin type except those
    in DROPPED_PLUGIN_TYPES;
  - the frameworks and libraries that what is left links against.

It then checks that nothing left links against something that is gone, so a
wrong guess fails the build rather than the app. Run it before signing.
"""
import os
import re
import shutil
import subprocess
import sys

# Plugin types that only serve Qt modules the app does not link:
# sqldrivers (QtSql, from QtQuick.LocalStorage) and styles (QtWidgets).
DROPPED_PLUGIN_TYPES = ("sqldrivers", "styles")
# Read by Qt Creator and qmllint, never at run time.
TOOLING_FILES = (".qmltypes",)
TOOLING_DIRS = ("designer",)
# Modules Qt imports by itself. No QML file names them, so only a run shows they
# are missing ("QQmlComponent: Component is not ready", with nothing drawn):
#   QtQml           every QML document
#   QtQuick.Controls  QtQuick.Templates builds the attached ToolTip from
#                   "import QtQuick.Controls"; it resolves to the Basic style.
IMPLIED_MODULES = ("QtQml", "QtQuick.Controls")

IMPORT = re.compile(r"^\s*import\s+([A-Za-z_][\w.]*)", re.M)
QMLDIR_DEP = re.compile(r"^\s*(?:default\s+)?(?:import|depends)\s+([A-Za-z_][\w.]*)", re.M)
QMLDIR_MODULE = re.compile(r"^\s*module\s+([\w.]+)", re.M)
LOAD_PATH = re.compile(r"^\s+(@(?:rpath|executable_path|loader_path)/\S+)", re.M)


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def qml_imports(directory, stop_at=()):
    """Modules imported by the .qml and .js files under directory, without
    descending into the directories in stop_at (other modules)."""
    found = set()
    for root, dirs, files in os.walk(directory):
        dirs[:] = [d for d in dirs if os.path.join(root, d) not in stop_at]
        for name in files:
            if name.endswith((".qml", ".js", ".mjs")):
                found.update(IMPORT.findall(read(os.path.join(root, name))))
    return found


def modules_in(qml_root):
    """{module name: its directory} for every qmldir under qml_root."""
    modules = {}
    for root, _, files in os.walk(qml_root):
        if "qmldir" in files:
            match = QMLDIR_MODULE.search(read(os.path.join(root, "qmldir")))
            if match:
                modules[match.group(1)] = root
    return modules


def needed_modules(modules, wanted):
    """wanted plus everything those modules import, as far as it is bundled.
    "optional import" lines are not followed: in QtQuick.Controls they name the
    styles to choose from, and "default import" names the one used (Basic)."""
    module_dirs = set(modules.values())
    keep, queue = set(), list(wanted)
    while queue:
        name = queue.pop()
        if name in keep or name not in modules:
            continue
        keep.add(name)
        directory = modules[name]
        queue.extend(QMLDIR_DEP.findall(read(os.path.join(directory, "qmldir"))))
        queue.extend(qml_imports(directory, stop_at=module_dirs - {directory}))
    return keep


def remove(path):
    if os.path.islink(path) or os.path.isfile(path):
        os.remove(path)
    elif os.path.isdir(path):
        shutil.rmtree(path)


def prune_qml(qml_root, modules, keep):
    kept_dirs = {modules[name] for name in keep}

    def holds_kept(directory):
        return any(d == directory or d.startswith(directory + os.sep) for d in kept_dirs)

    # Deepest first, so a dropped module nested in a dropped module goes once.
    for name in sorted(modules, key=lambda n: -modules[n].count(os.sep)):
        directory = modules[name]
        if name in keep or not os.path.isdir(directory):
            continue
        if not holds_kept(directory):
            remove(directory)
            continue
        # A dropped module with a kept one below it: keep only the way down.
        for entry in os.listdir(directory):
            path = os.path.join(directory, entry)
            if not (os.path.isdir(path) and not os.path.islink(path) and holds_kept(path)):
                remove(path)

    for root, dirs, files in os.walk(qml_root):
        for name in list(dirs):
            if name in TOOLING_DIRS:
                remove(os.path.join(root, name))
                dirs.remove(name)
        for name in files:
            if name.endswith(TOOLING_FILES):
                remove(os.path.join(root, name))


def prune_qml_plugins(contents, qml_root):
    """QML plugins live in PlugIns/quick, linked from their module directory:
    drop those whose module is gone."""
    quick = os.path.join(contents, "PlugIns", "quick")
    if not os.path.isdir(quick):
        return
    linked = set()
    for root, _, files in os.walk(qml_root):
        for name in files:
            path = os.path.join(root, name)
            if os.path.islink(path):
                linked.add(os.path.realpath(path))
    for name in os.listdir(quick):
        path = os.path.join(quick, name)
        if os.path.realpath(path) not in linked:
            remove(path)


def is_macho(path):
    if os.path.islink(path) or not os.path.isfile(path):
        return False
    with open(path, "rb") as f:
        magic = f.read(4)
    return magic in (b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",  # universal
                     b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf",  # 64-bit
                     b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xce")  # 32-bit


def macho_files(directory):
    for root, _, files in os.walk(directory):
        for name in files:
            path = os.path.join(root, name)
            if is_macho(path):
                yield path


def links(path):
    """The bundle-relative libraries a Mach-O file loads (every architecture)."""
    out = subprocess.run(["otool", "-L", path], check=True, capture_output=True, text=True).stdout
    return set(LOAD_PATH.findall(out))


def bundle_unit(contents, load_path):
    """The framework or library in Contents/Frameworks that a load path names."""
    match = re.search(r"([^/]+\.framework)/|([^/]+\.dylib)$", load_path)
    if not match:
        return None
    unit = os.path.join(contents, "Frameworks", match.group(1) or match.group(2))
    return unit if os.path.exists(unit) else None


def prune_frameworks(contents):
    """Drop the frameworks and libraries nothing outside Contents/Frameworks
    links against, directly or through another framework."""
    frameworks = os.path.join(contents, "Frameworks")
    units = {os.path.join(frameworks, name) for name in os.listdir(frameworks)
             if name.endswith((".framework", ".dylib"))}
    needs = {}  # unit -> units it links against

    def unit_links(files):
        found = set()
        for path in files:
            for load_path in links(path):
                unit = bundle_unit(contents, load_path)
                if unit:
                    found.add(unit)
        return found

    for unit in units:
        if os.path.islink(unit):  # libfoo.1.dylib -> libfoo.1.2.dylib
            target = os.path.join(frameworks, os.path.basename(os.path.realpath(unit)))
            needs[unit] = {target} & units
            continue
        files = macho_files(unit) if os.path.isdir(unit) else ([unit] if is_macho(unit) else [])
        needs[unit] = unit_links(files) - {unit}

    roots = [p for d in ("MacOS", "PlugIns", "Resources") for p in macho_files(os.path.join(contents, d))]
    keep, queue = set(), list(unit_links(roots))
    while queue:
        unit = queue.pop()
        if unit not in keep:
            keep.add(unit)
            queue.extend(needs.get(unit, ()))
    for unit in sorted(units - keep):
        remove(unit)


def check_links(contents):
    """Every bundle-relative library a remaining file loads must still exist."""
    missing = []
    for path in macho_files(contents):
        for load_path in links(path):
            if "/Frameworks/" not in load_path and not load_path.startswith("@rpath/"):
                continue
            name = load_path.split("/Frameworks/")[-1].replace("@rpath/", "")
            if not os.path.exists(os.path.join(contents, "Frameworks", name)):
                missing.append(f"{os.path.relpath(path, contents)} needs {load_path}")
    return missing


def size_mb(path):
    total = 0
    for root, _, files in os.walk(path):
        for name in files:
            file_path = os.path.join(root, name)
            if not os.path.islink(file_path):
                total += os.path.getsize(file_path)
    return total / 1e6


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    app, qml_sources = sys.argv[1], sys.argv[2]
    contents = os.path.join(app, "Contents")
    qml_root = os.path.join(contents, "Resources", "qml")
    if not os.path.isdir(qml_root):
        sys.exit(f"{qml_root}: not a deployed bundle (run macdeployqt first)")
    before = size_mb(app)

    modules = modules_in(qml_root)
    # The app's own modules are compiled into the executable, so they are not in modules.
    wanted = qml_imports(qml_sources) | set(IMPLIED_MODULES)
    keep = needed_modules(modules, wanted)
    if not keep - set(IMPLIED_MODULES):
        sys.exit(f"none of the modules imported under {qml_sources} is in {qml_root}")
    prune_qml(qml_root, modules, keep)
    prune_qml_plugins(contents, qml_root)
    for plugin_type in DROPPED_PLUGIN_TYPES:
        remove(os.path.join(contents, "PlugIns", plugin_type))
    prune_frameworks(contents)

    missing = check_links(contents)
    if missing:
        sys.exit("prune-bundle.py removed something still needed:\n  " + "\n  ".join(missing))
    print(f"prune-bundle.py: {before:.0f} MB -> {size_mb(app):.0f} MB, "
          f"QML modules kept: {' '.join(sorted(keep))}", file=sys.stderr)


if __name__ == "__main__":
    main()
