#!/usr/bin/env python3
"""Extract the DA14585 build recipe from ATC's Eclipse project.

Parses .project (the 88 linked source files) and .cproject (the DA14585
configuration: include paths, forced includes, per-group exclusions) and
emits two make fragments:

    mk/generated/target-sources.mk   TARGET_SRCS (68 translation units)
    mk/generated/target-includes.mk  TARGET_INCS (145 include dirs)

Paths in the fragments are repo-relative. Run from the repo root:

    python3 tools/extract_cproject.py

The fragments are checked in; rerun only if the Eclipse project changes
(it shouldn't -- we are replacing .cproject, not extending it).
Validates every count against docs/build-toolchain.md 3.4 and dies loudly
on any drift, so a wrong-config extraction can never build silently.
"""
import argparse
import os
import re
import sys
import xml.etree.ElementTree as ET
from urllib.parse import unquote

ECLIPSE = "Firmware_src/projects/target_apps/ble_examples/prox_reporter/Eclipse"
CONFIG = "DA14585"

EXPECTED_LINKED = 88
EXPECTED_COMPILED = 68
EXPECTED_INCS = 145
EXPECTED_FORCED = [
    "${workspace_loc:/${ProjName}/user_config/da1458x_config_basic.h}",
    "${workspace_loc:/${ProjName}/user_config/da1458x_config_advanced.h}",
    "${workspace_loc:/${ProjName}/user_config/user_config.h}",
]


def die(msg):
    sys.exit(f"extract_cproject: {msg}")


def resolve_uri(uri):
    """PARENT-N-PROJECT_LOC/<rest> -> repo-relative path (N dirs above Eclipse/)."""
    uri = unquote(uri).replace("${", "").replace("}", "")
    m = re.fullmatch(r"PARENT-(\d+)-PROJECT_LOC/(.*)", uri)
    if not m:
        die(f"unrecognized locationURI: {uri}")
    base = ECLIPSE
    for _ in range(int(m.group(1))):
        base = os.path.dirname(base)
    return os.path.normpath(os.path.join(base, m.group(2)))


def da14585_config(root):
    for cconf in root.iter("cconfiguration"):
        sm = cconf.find("storageModule[@moduleId='org.eclipse.cdt.core.settings']")
        if sm is not None and sm.get("name") == CONFIG:
            return cconf
    die(f"no {CONFIG} configuration in .cproject")


def option_values(cconf, suffix):
    for opt in cconf.iter("option"):
        if opt.get("superClass", "").endswith(suffix):
            vals = [v.get("value") for v in opt.findall("listOptionValue")]
            if vals:
                return vals
    return []


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--outdir", default="mk/generated")
    args = ap.parse_args()

    proj = ET.parse(f"{ECLIPSE}/.project").getroot()
    cconf = da14585_config(ET.parse(f"{ECLIPSE}/.cproject").getroot())

    # per-group exclusions from the DA14585 sourceEntries
    excluding = {}
    for entry in cconf.iter("entry"):
        if entry.get("kind") == "sourcePath" and entry.get("excluding"):
            excluding[entry.get("name")] = set(entry.get("excluding").split("|"))

    # linked source files from .project (type 1 = file; type 2 = virtual folder)
    groups = {}
    for link in proj.findall(".//linkedResources/link"):
        if link.find("type").text != "1":
            continue
        group, fname = link.find("name").text.split("/", 1)
        groups.setdefault(group, []).append(
            (fname, resolve_uri(link.find("locationURI").text)))

    linked = sum(len(v) for v in groups.values())
    srcs = [path
            for group in sorted(groups)
            for fname, path in groups[group]
            if fname.rsplit(".", 1)[-1] in ("c", "S", "s")
            and fname not in excluding.get(group, set())]

    # include paths from .cproject; order preserved -- it affects header resolution
    incs = []
    for val in option_values(cconf, "c.compiler.include.paths"):
        val = val.strip('"')
        if val.startswith("../../../../../../"):
            incs.append(os.path.normpath(
                val.replace("../../../../../../", "Firmware_src/", 1)))
        elif val.startswith("${ProjDirPath}/../"):
            incs.append(os.path.normpath(
                val.replace("${ProjDirPath}/../", os.path.dirname(ECLIPSE) + "/", 1)))
        else:
            die(f"unrecognized include path: {val}")

    forced = [v.strip('"') for v in option_values(cconf, "c.compiler.include.files")]

    if linked != EXPECTED_LINKED:
        die(f"linked files: {linked}, expected {EXPECTED_LINKED}")
    if len(srcs) != EXPECTED_COMPILED:
        die(f"compiled TUs: {len(srcs)}, expected {EXPECTED_COMPILED}")
    if len(incs) != EXPECTED_INCS:
        die(f"include dirs: {len(incs)}, expected {EXPECTED_INCS}")
    if forced != EXPECTED_FORCED:
        die(f"forced includes changed: {forced}")
    missing_srcs = [p for p in srcs if not os.path.exists(p)]
    if missing_srcs:
        die(f"source files not on disk: {missing_srcs}")
    # A missing -I dir is harmless (GCC ignores it); the .cproject names one
    # (driver/spi_hci) that this SDK copy doesn't ship. Keep it for fidelity.
    for p in incs:
        if not os.path.exists(p):
            print(f"extract_cproject: note: include dir not on disk "
                  f"(emitted anyway): {p}", file=sys.stderr)

    os.makedirs(args.outdir, exist_ok=True)
    header = "# Generated by tools/extract_cproject.py -- do not edit by hand.\n"
    with open(os.path.join(args.outdir, "target-sources.mk"), "w") as f:
        f.write(header + "TARGET_SRCS := \\\n")
        f.write(" \\\n".join(f"  {p}" for p in srcs) + "\n")
    with open(os.path.join(args.outdir, "target-includes.mk"), "w") as f:
        f.write(header + "TARGET_INCS := \\\n")
        f.write(" \\\n".join(f"  {p}" for p in incs) + "\n")
    print(f"wrote {args.outdir}/target-sources.mk ({len(srcs)} TUs) "
          f"and {args.outdir}/target-includes.mk ({len(incs)} dirs)")


if __name__ == "__main__":
    main()
