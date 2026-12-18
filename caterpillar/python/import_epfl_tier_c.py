#!/usr/bin/env python3
"""Import EPFL Combinational Benchmark Suite (.aig / .v) into Tier C of manifest.json.

Usage example:
  git clone https://github.com/lsils/benchmarks.git /tmp/epfl_benchmarks
  python3 python/import_epfl_tier_c.py \
      --epfl-dir /tmp/epfl_benchmarks \
      --eval-bin build/tools/eval_cli/caterpillar_eval \
      --manifest benchmarks/manifest.json
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

DEFAULT_EPFL_CIRCUITS = [
    "ctrl",
    "dec",
    "router",
    "int2float",
    "cavlc",
    "priority",
    "i2c",
    "bar",
    "adder",
    "max",
    "sin",
    "arbiter",
    "voter",
    "multiplier",
    "sqrt",
    "log2",
]


def discover_sources(epfl_dir: Path, names: list[str] | None, import_all: bool) -> list[tuple[str, Path]]:
    """Find matching .v or .aig files (preferring .v if both exist)."""
    found: dict[str, Path] = {}
    for ext in (".aig", ".v"):
        for p in sorted(epfl_dir.rglob(f"*{ext}")):
            stem = p.stem
            # Prefer .v over .aig if both exist for the same circuit name
            if ext == ".v" or stem not in found:
                found[stem] = p

    if import_all:
        return sorted(found.items(), key=lambda kv: kv[0])

    target_names = names if names else DEFAULT_EPFL_CIRCUITS
    selected: list[tuple[str, Path]] = []
    for n in target_names:
        if n in found:
            selected.append((n, found[n]))
    return selected


def main() -> int:
    parser = argparse.ArgumentParser(description="Import EPFL benchmarks into Tier C.")
    parser.add_argument("--epfl-dir", type=Path, required=True, help="Directory containing EPFL .v or .aig files")
    parser.add_argument(
        "--eval-bin",
        type=Path,
        default=Path("build/tools/eval_cli/caterpillar_eval"),
        help="Path to caterpillar_eval binary",
    )
    parser.add_argument(
        "--manifest",
        type=Path,
        default=Path("benchmarks/manifest.json"),
        help="Path to benchmarks/manifest.json",
    )
    parser.add_argument("--tier", type=str, default="tier_c_epfl_xag", help="Tier name in manifest.json")
    parser.add_argument(
        "--circuits",
        type=str,
        default="",
        help="Comma-separated circuit names to import (default: standard 16 EPFL subset)",
    )
    parser.add_argument("--all", action="store_true", help="Import all .v/.aig files found under --epfl-dir")
    parser.add_argument("--max-ands", type=int, default=0, help="Skip circuits with > max_ands AND gates (0=unlimited)")
    args = parser.parse_args()

    if not args.epfl_dir.exists():
        print(f"Error: EPFL directory not found: {args.epfl_dir}", file=sys.stderr)
        return 1

    names = [c.strip() for c in args.circuits.split(",") if c.strip()] or None
    sources = discover_sources(args.epfl_dir, names, args.all)
    if not sources:
        print(f"No matching .v/.aig benchmarks found under {args.epfl_dir}", file=sys.stderr)
        return 1

    bench_root = args.manifest.parent
    tier_dir = bench_root / args.tier
    tier_dir.mkdir(parents=True, exist_ok=True)

    if args.manifest.exists():
        manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    else:
        manifest = {"version": "1.0", "description": "caterpillar MBU benchmark suite", "benchmarks": []}

    # Keep all non-Tier-C entries intact
    kept_entries = [e for e in manifest.get("benchmarks", []) if e.get("tier") != args.tier]
    imported_entries = []

    print(f"{'Circuit':<18} {'PIs':>5} {'POs':>5} {'ANDs':>7} {'XORs':>7} {'AND_D':>6}  Source")
    print("-" * 78)

    for name, src_path in sources:
        out_v = tier_dir / f"{name}.v"
        cmd = [str(args.eval_bin), "--input", str(src_path), "--export-xag", str(out_v)]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            print(f"[SKIP] {name}: {proc.stderr.strip()}", file=sys.stderr)
            continue

        info = json.loads(proc.stdout)
        if args.max_ands > 0 and info["num_ands"] > args.max_ands:
            out_v.unlink(missing_ok=True)
            print(f"[SKIP] {name}: num_ands={info['num_ands']} > max_ands={args.max_ands}")
            continue

        rel_path = f"{args.tier}/{name}.v"
        imported_entries.append(
            {
                "name": name,
                "tier": args.tier,
                "path": rel_path,
                "description": f"EPFL benchmark ({src_path.name}, cleaned XAG)",
            }
        )
        print(
            f"{name:<18} {info['num_pis']:>5} {info['num_pos']:>5} "
            f"{info['num_ands']:>7} {info['num_xors']:>7} {info['and_depth']:>6}  {src_path.name}"
        )

    manifest["benchmarks"] = kept_entries + imported_entries
    args.manifest.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"\nImported {len(imported_entries)} Tier C benchmarks into {args.manifest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
