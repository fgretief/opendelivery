# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""VUnit regression runner of OpenDelivery.

Compiles Open Logic into the library olo, the UVVM components used by the testbenches into their own
libraries, and tb/*.vhd plus every module of component_list.txt into the library opendelivery, then runs
the testbenches. GHDL is the simulator.
"""

import importlib.util
import os
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent

# Used when ghdl is not already on PATH.
# GHDL_HOME is the installation directory (it contains bin). GHDL_BIN is that bin directory.
ghdl_home = os.environ.get("GHDL_HOME")
ghdl_bin = str(Path(ghdl_home) / "bin") if ghdl_home else os.environ.get("GHDL_BIN")
if shutil.which("ghdl") is None and ghdl_bin:
    os.environ["PATH"] = ghdl_bin + os.pathsep + os.environ.get("PATH", "")

# The shell may already point VUnit at ModelSim. This runner uses GHDL.
os.environ["VUNIT_SIMULATOR"] = "ghdl"

from vunit import VUnit  # noqa: E402  (import after the simulator selection)

# Open Logic areas compiled into the library olo. The fix area is not used.
OLO_AREAS = ("base", "axi", "intf", "ft")

# UVVM components used by the testbenches, in dependency order. Same set as OpenFibre.
UVVM_COMPONENTS = (
    "uvvm_util",
    "uvvm_vvc_framework",
    "bitvis_vip_scoreboard",
    "bitvis_vip_clock_generator",
    "bitvis_vip_axistream",
    "bitvis_vip_axilite",
)


def add_open_logic(vu):
    lib = vu.add_library("olo")
    for line in (ROOT / "open-logic" / "compile_order.txt").read_text(encoding="utf-8").splitlines():
        rel = line.strip()
        if rel and rel.split("/")[1] in OLO_AREAS:
            lib.add_source_file(ROOT / "open-logic" / rel)


def add_uvvm(vu):
    for component in UVVM_COMPONENTS:
        lib = vu.add_library(component)
        script_dir = ROOT / "uvvm" / component / "script"
        for line in (script_dir / "compile_order.txt").read_text(encoding="utf-8").splitlines():
            rel = line.strip()
            if rel and not rel.startswith("#"):
                lib.add_source_file((script_dir / rel).resolve())


def read_component_list():
    modules = []
    for line in (ROOT / "component_list.txt").read_text(encoding="utf-8").splitlines():
        name = line.strip()
        if name and not name.startswith("#"):
            modules.append(name)
    return modules


def add_sources(lib):
    synthesis = []
    shared = sorted((ROOT / "tb").glob("*.vhd"))
    if shared:
        lib.add_source_files(shared)
    for module in read_component_list():
        for sub in ("src", "tb"):
            files = sorted((ROOT / module / sub).glob("*.vhd"))
            if files:
                added = lib.add_source_files(files)
                if sub == "src":
                    synthesis.append(added)
    return synthesis


def set_simulator_options(vu, synthesis_sources):
    # UVVM uses shared variables of non-protected types. GHDL accepts them with -frelaxed.
    # The OpenDelivery sources under hdl/*/src stay strict VHDL-2008.
    vu.add_compile_option("ghdl.a_flags", ["-frelaxed", "-Wno-hide", "-Wno-shared"])
    for files in synthesis_sources:
        for source in files:
            source.set_compile_option("ghdl.a_flags", [])
    vu.set_sim_option("ghdl.elab_flags", ["-frelaxed"])
    vu.set_sim_option("disable_ieee_warnings", True)


def apply_module_configs(lib):
    """A module can add VUnit configurations in hdl/<module>/tb/vunit_config.py (function configure(lib))."""
    for module in read_component_list():
        cfg = ROOT / module / "tb" / "vunit_config.py"
        if cfg.exists():
            spec = importlib.util.spec_from_file_location(f"vunit_config_{Path(module).name}", cfg)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            mod.configure(lib)


def main():
    if shutil.which("ghdl") is None:
        sys.exit("ghdl was not found on PATH")
    for needed in (ROOT / "open-logic" / "compile_order.txt", ROOT / "uvvm" / "uvvm_util" / "script" / "compile_order.txt"):
        if not needed.exists():
            sys.exit(f"{needed.relative_to(ROOT)} is missing. Run: git submodule update --init")
    # VUnit 5 removed compile_builtins. add_vhdl_builtins() is the replacement.
    vu = VUnit.from_argv()
    vu.add_vhdl_builtins()
    add_open_logic(vu)
    add_uvvm(vu)
    lib = vu.add_library("opendelivery")
    synthesis = add_sources(lib)
    apply_module_configs(lib)
    set_simulator_options(vu, synthesis)
    vu.main()


if __name__ == "__main__":
    main()
