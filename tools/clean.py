#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
#
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
#
# Delete generated files and test data from an OpenDelivery checkout.
# Tracked files are kept. The open-logic and uvvm submodules are not entered.
#
#   python tools/clean.py
#   python tools/clean.py --dry-run

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

# Submodules are separate checkouts. Their own gitignores cover their output.
SKIP_WALK = {".git", "open-logic", "uvvm"}

# Whole directories of generated output, relative to the repository root.
OUTPUT_DIRS = (
    "vunit_out",
    "tools/renode/build",
    "tools/yamcs/run",
    "sw/fds/build",
    "sw/linux/.tmp_versions",
    ".pytest_cache",
    ".mypy_cache",
)

FILE_NAMES = {
    "UVVM_Alert.txt",
    "UVVM_Log.txt",
    "transcript",
    "modelsim.ini",
    "CMakeCache.txt",
    "cmake_install.cmake",
    "CTestTestfile.cmake",
    "compile_commands.json",
    "bitbake-cookerdaemon.log",
    "bitbake.lock",
    "Module.symvers",
    "modules.order",
}

FILE_SUFFIXES = {
    ".pyc",
    ".pyo",
    ".wlf",
    ".vcd",
    ".ghw",
    ".fst",
    ".vstf",
    ".ucdb",
    ".dtmp",
    ".tmp",
    ".bak",
}

# Kernel objects produced by an out-of-tree build of sw/linux.
LINUX_SUFFIXES = {".o", ".ko", ".mod", ".mod.c", ".cmd", ".dwo", ".dtb", ".dtbo"}


def repository_root() -> Path:
    here = Path(__file__).resolve().parent.parent
    if not (here / ".git").exists() or not (here / "run.py").is_file():
        sys.exit("clean.py: cannot find the OpenDelivery root")
    return here


def tracked_paths(root: Path) -> set[str]:
    output = subprocess.run(
        ["git", "ls-files", "-z"],
        cwd=root,
        check=True,
        capture_output=True,
    )
    names = output.stdout.decode("utf-8", errors="surrogateescape").split("\0")
    return {name for name in names if name}


def contains_tracked(relative: str, tracked: set[str]) -> bool:
    prefix = relative + "/"
    return relative in tracked or any(name.startswith(prefix) for name in tracked)


def generated_file(relative: str, name: str) -> bool:
    if name in FILE_NAMES or Path(name).suffix in FILE_SUFFIXES:
        return True
    if name.startswith("work-obj") and name.endswith(".cf"):
        return True
    if name.startswith("e~") and name.endswith(".o"):
        return True
    if name.startswith("wlft"):
        return True
    if relative.startswith("sw/linux/") and (
        Path(name).suffix in LINUX_SUFFIXES
        or name.endswith(".mod.c")
        or (name.startswith(".") and name.endswith(".cmd"))
    ):
        return True
    return False


def remove_path(path: Path, dry_run: bool) -> None:
    print(path)
    if dry_run:
        return
    if path.is_dir() and not path.is_symlink():
        shutil.rmtree(path)
    else:
        path.unlink()


def main() -> int:
    parser = argparse.ArgumentParser(description="Remove generated files and test data.")
    parser.add_argument("--dry-run", action="store_true", help="print paths without deleting them")
    args = parser.parse_args()

    root = repository_root()
    tracked = tracked_paths(root)
    removed = 0

    for relative in OUTPUT_DIRS:
        path = root / relative
        if not path.exists():
            continue
        if contains_tracked(relative, tracked):
            print(f"kept {relative} (tracked files inside)", file=sys.stderr)
            continue
        remove_path(path, args.dry_run)
        removed += 1

    for child in root.iterdir():
        if not child.is_dir():
            continue
        if child.name == "tmp" or child.name.startswith("tmp-"):
            relative = child.name
            if contains_tracked(relative, tracked):
                print(f"kept {relative} (tracked files inside)", file=sys.stderr)
                continue
            remove_path(child, args.dry_run)
            removed += 1

    for current, dirs, files in os.walk(root):
        current = Path(current)
        dirs[:] = [name for name in dirs if name not in SKIP_WALK]
        relative_dir = current.relative_to(root).as_posix()
        if relative_dir == ".":
            relative_dir = ""
        if relative_dir.startswith(("vunit_out", "tools/renode/build", "tools/yamcs/run", "sw/fds/build")):
            dirs.clear()
            continue

        doomed = []
        for name in dirs:
            path = current / name
            relative = path.relative_to(root).as_posix()
            cmake_build = name in {"__pycache__", "CMakeFiles", ".pytest_cache", ".mypy_cache", ".tmp_versions"}
            local_build = name == "build" or name.startswith("build-")
            local_build = local_build and relative_dir in {"", "sw/fds", "tools/renode"}
            if not cmake_build and not local_build:
                continue
            if contains_tracked(relative, tracked):
                print(f"kept {relative} (tracked files inside)", file=sys.stderr)
                continue
            doomed.append(name)
            remove_path(path, args.dry_run)
            removed += 1
        for name in doomed:
            dirs.remove(name)

        for name in files:
            path = current / name
            relative = path.relative_to(root).as_posix()
            if not generated_file(relative, name):
                continue
            if relative in tracked:
                print(f"kept {relative} (tracked)", file=sys.stderr)
                continue
            remove_path(path, args.dry_run)
            removed += 1

    if removed == 0:
        print("nothing to remove")
    return 0


if __name__ == "__main__":
    sys.exit(main())
