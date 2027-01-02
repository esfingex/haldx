#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generic lift driver for a cartridge project.

Reads the project's lift.conf, validates the user-supplied game executable,
normalizes it, scans seeds, catalogs functions and lifts the catalog to the
project's gen/ directory. Build/install/run remain the project's concern; the
generated C and work/ artifacts are local and never versioned.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def read_kv(path):
    values = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            line = line.split("#", 1)[0].strip()
            if not line or "=" not in line:
                continue
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip().strip('"').strip("'")
    return values


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def run(cmd, env=None):
    print("[lift]", " ".join(cmd), flush=True)
    subprocess.run(cmd, check=True, env=env)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--project", default=".")
    parser.add_argument("--game-root", required=True)
    parser.add_argument("--pcrecomp", required=True)
    parser.add_argument("--work-dir", default=None)
    parser.add_argument("--gen-dir", default=None)
    parser.add_argument("--reuse-catalog", action="store_true")
    parser.add_argument("--jobs", type=int, default=None,
                        help="parallel catalog workers (env HALDX_LIFT_JOBS, default min(cpu, 8))")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--check-only", action="store_true")
    args = parser.parse_args()

    project = os.path.abspath(args.project)
    game_root = os.path.abspath(args.game_root)
    pcrecomp = os.path.abspath(args.pcrecomp)
    profile_path = os.path.join(project, "lift.conf")
    if not os.path.isfile(profile_path):
        sys.exit(f"haldx lift: project manifest {profile_path} not found")
    profile = read_kv(profile_path)
    executable_name = profile.get("executable", "")
    if not executable_name:
        sys.exit("haldx lift: lift.conf is missing 'executable'")
    game_exe = os.path.join(game_root, executable_name)
    if not os.path.isfile(game_exe):
        sys.exit(f"haldx lift: game executable not found: {game_exe}")

    work_dir = args.work_dir or os.path.join(project, profile.get("work_dir", "work"))
    gen_dir = args.gen_dir or os.path.join(project, profile.get("gen_dir", "gen"))
    config_dir = os.path.join(project, profile.get("config_dir", "config"))
    try:
        split_functions = int(profile.get("split_functions", "400"))
        split_lines = int(profile.get("split_lines", "120000"))
    except ValueError:
        sys.exit("haldx lift: split_functions/split_lines must be integers")
    if split_functions < 1 or split_lines < 0:
        sys.exit("haldx lift: split_functions must be >= 1 and split_lines >= 0")
    work_dir = os.path.abspath(work_dir)
    gen_dir = os.path.abspath(gen_dir)
    jobs = args.jobs
    if jobs is None:
        try:
            jobs = int(os.environ.get("HALDX_LIFT_JOBS", "") or 0)
        except ValueError:
            jobs = 0
    if jobs <= 0:
        jobs = min(os.cpu_count() or 1, 8)

    try:
        import capstone  # noqa: F401
        import pefile  # noqa: F401
    except ImportError:
        sys.exit("haldx lift: Python modules capstone and pefile are required")
    for tool in ("tools/lift/lift32.py", "tools/pe/pe_analyze.py",
                 "tools/cpp/vtable_scan.py", "tools/cpp/rtti.py",
                 "runtime/recomp32/recomp_types.h"):
        if not os.path.isfile(os.path.join(pcrecomp, tool)):
            sys.exit(f"haldx lift: pcrecomp at {pcrecomp} is missing {tool}")

    expected_exe = profile.get("executable_sha256")
    if expected_exe:
        actual = sha256(game_exe)
        if actual != expected_exe:
            sys.exit(f"haldx lift: unsupported {executable_name} (sha256 {actual}; expected {expected_exe})")
    if args.check_only:
        print("[lift] check passed; game, project profile and pcrecomp are ready")
        return

    os.makedirs(work_dir, exist_ok=True)
    analysis = os.path.join(work_dir, executable_name + ".analysis.exe")
    print(f"[lift] normalizing {game_exe} -> {analysis}", flush=True)
    run([sys.executable, os.path.join(HERE, "normalize_exe.py"), game_exe, analysis])
    expected_analysis = profile.get("analysis_sha256")
    if expected_analysis:
        actual = sha256(analysis)
        if actual != expected_analysis:
            sys.exit(f"haldx lift: unexpected normalized analysis hash {actual} (expected {expected_analysis})")

    env = dict(os.environ)
    env["PCRECOMP"] = pcrecomp
    env["HALDX_LIFT_CONFIG"] = config_dir
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    vtable_seeds = os.path.join(work_dir, "vtable_seeds.json")
    rtti_seeds = os.path.join(work_dir, "rtti_seeds.json")
    all_seeds = os.path.join(work_dir, "seeds_all.json")
    print("[lift] scanning vtable and RTTI seeds", flush=True)
    run([sys.executable, os.path.join(pcrecomp, "tools/cpp/vtable_scan.py"), analysis,
         "--seeds", vtable_seeds], env=env)
    run([sys.executable, os.path.join(pcrecomp, "tools/cpp/rtti.py"), analysis,
         "--seeds", rtti_seeds], env=env)
    items = []
    seen = set()
    for path in (vtable_seeds, rtti_seeds):
        with open(path, encoding="utf-8") as handle:
            for item in json.load(handle):
                addr = item.get("address") if isinstance(item, dict) else item
                if addr is None:
                    addr = int(item, 0)
                addr = int(addr, 0) if isinstance(addr, str) else int(addr)
                if addr in seen:
                    continue
                seen.add(addr)
                if isinstance(item, dict):
                    items.append(item)
                else:
                    items.append({"address": addr, "address_hex": f"0x{addr:08X}"})
    items.sort(key=lambda item: item["address"])
    with open(all_seeds, "w", encoding="utf-8") as handle:
        json.dump(items, handle, indent=1)
    print(f"[lift] {len(items)} unique seeds -> {all_seeds}", flush=True)

    catalog = os.path.join(work_dir, "catalog.json")
    if args.reuse_catalog and not args.force and os.path.isfile(catalog):
        print(f"[lift] reusing {catalog}", flush=True)
    else:
        run([sys.executable, os.path.join(HERE, "run_lift.py"), "catalog",
             analysis, all_seeds, catalog, "--jobs", str(jobs)], env=env)

    if os.path.isdir(gen_dir) and os.listdir(gen_dir) and not args.force:
        sys.exit(f"haldx lift: {gen_dir} already exists; pass --force to regenerate it")
    shutil.rmtree(gen_dir, ignore_errors=True)
    os.makedirs(gen_dir, exist_ok=True)
    run([sys.executable, os.path.join(HERE, "run_lift.py"), "lift",
         analysis, catalog, gen_dir, "--split", str(split_functions),
         "--split-lines", str(split_lines), "--config-dir", config_dir], env=env)

    with open(os.path.join(gen_dir, "lift_stats.json"), encoding="utf-8") as handle:
        stats = json.load(handle)
    print(f"[lift] {stats.get('functions')} functions, {stats.get('files')} files, "
          f"{stats.get('c_lines')} C lines, failures={stats.get('lift_failures')}", flush=True)
    if stats.get("lift_failures"):
        sys.exit("haldx lift: lift failures reported in lift_stats.json")
    if not stats.get("functions") or not os.path.isfile(os.path.join(gen_dir, "recomp_funcs.h")):
        sys.exit("haldx lift: lift produced no functions")


if __name__ == "__main__":
    main()
