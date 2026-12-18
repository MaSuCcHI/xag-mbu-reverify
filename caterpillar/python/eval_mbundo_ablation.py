#!/usr/bin/env python3
"""4-regime ablation comparing Unitary XAG, Post-MBU (MBUndo-equivalent), and Front-end MBU-aware XAG + Post-MBU."""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
from pathlib import Path
from typing import Any


def geo_mean(vals: list[float]) -> float:
    pos = [v for v in vals if v > 0.0]
    if not pos:
        return 1.0
    return math.exp(sum(math.log(v) for v in pos) / len(pos))


def run_eval_batch(
    eval_bin: Path,
    manifest: Path,
    tiers: list[str] | None,
    policy: dict[str, Any],
    export_qasm_dir: Path | None = None,
) -> dict[str, Any]:
    cmd = [
        str(eval_bin),
        "--batch",
        str(manifest),
        "--strategy",
        "both",
        "--verify",
        "auto",
        "--policy",
        json.dumps(policy),
        "--compact",
    ]
    if tiers:
        cmd.extend(["--tier", ",".join(tiers)])
    if export_qasm_dir is not None:
        cmd.extend(["--export-qasm-dir", str(export_qasm_dir)])

    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        raise RuntimeError(f"caterpillar_eval failed: {proc.stderr.strip()}")
    return json.loads(proc.stdout)


def summarize_regime(
    results: list[dict[str, Any]],
    mode: str,
) -> dict[str, Any]:
    """Compute aggregate Q, T-count (4T / 7T), T-reduction vs unitary, and Vol ratio."""
    total_q = 0
    total_base_q = 0
    total_t = 0
    total_unitary_4t = 0
    total_unitary_7t = 0
    vol_ratios_vs_post_mbu: list[float] = []
    t_red_vs_u4_list: list[float] = []

    for r in results:
        if "error" in r:
            continue
        b = r["baseline"]
        p = r["proposal"]
        total_base_q += b["qubits"]
        total_unitary_4t += b["t_count_unitary_4t"]
        total_unitary_7t += b["t_count_unitary_7t"]

        if mode == "unitary_4t":
            total_q += b["qubits"]
            total_t += b["t_count_unitary_4t"]
            vol_ratios_vs_post_mbu.append(1.0)
            t_red_vs_u4_list.append(0.0)
        elif mode == "post_mbu":
            total_q += b["qubits"]
            total_t += b["t_count"]
            vol_ratios_vs_post_mbu.append(1.0)
            if b["t_count_unitary_4t"] > 0:
                t_red_vs_u4_list.append(
                    100.0 * (b["t_count_unitary_4t"] - b["t_count"]) / b["t_count_unitary_4t"]
                )
        elif mode == "proposal_plus_post_mbu":
            total_q += p["qubits"]
            total_t += p["t_count"]
            vol_ratios_vs_post_mbu.append(r["delta"]["volume_ratio"])
            if b["t_count_unitary_4t"] > 0:
                t_red_vs_u4_list.append(
                    100.0 * (b["t_count_unitary_4t"] - p["t_count"]) / b["t_count_unitary_4t"]
                )

    q_red_pct = 100.0 * (total_base_q - total_q) / total_base_q if total_base_q > 0 else 0.0
    t_red_vs_u4_agg = (
        100.0 * (total_unitary_4t - total_t) / total_unitary_4t if total_unitary_4t > 0 else 0.0
    )
    t_red_vs_u7_agg = (
        100.0 * (total_unitary_7t - total_t) / total_unitary_7t if total_unitary_7t > 0 else 0.0
    )

    return {
        "total_qubits": total_q,
        "qubit_reduction_pct": round(q_red_pct, 2),
        "total_t_count": total_t,
        "t_reduction_vs_unitary_4t_pct": round(t_red_vs_u4_agg, 2),
        "t_reduction_vs_unitary_7t_pct": round(t_red_vs_u7_agg, 2),
        "geomean_vol_ratio_vs_post_mbu": round(geo_mean(vol_ratios_vs_post_mbu), 4),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Evaluate Front-end MBU-aware XAG + Post-MBU (MBUndo-equivalent).")
    parser.add_argument("--eval-bin", type=Path, default=Path("build/tools/eval_cli/caterpillar_eval"))
    parser.add_argument("--manifest", type=Path, default=Path("benchmarks/manifest.json"))
    parser.add_argument("--tier", type=str, default="", help="Comma-separated tier filter")
    parser.add_argument("--export-qasm-dir", type=Path, default=None, help="Optional directory for OpenQASM 2.0 export")
    parser.add_argument("--output", type=Path, default=Path("results/mbundo_ablation.json"))
    args = parser.parse_args()

    tiers = [t.strip() for t in args.tier.split(",") if t.strip()] or None

    pol_qubit = {
        "schedule_mode": "critical_first",
        "rewrite_xag": True,
        "rewrite_and_factor": True,
        "max_cone_size": 3,
    }
    pol_vol = {
        "schedule_mode": "asap_level",
        "avoid_critical_path": True,
        "min_slack": 0,
        "rewrite_xag": True,
        "rewrite_and_factor": True,
    }

    run_q = run_eval_batch(
        args.eval_bin,
        args.manifest,
        tiers,
        pol_qubit,
        export_qasm_dir=(args.export_qasm_dir / "qubit_focused") if args.export_qasm_dir else None,
    )
    run_v = run_eval_batch(
        args.eval_bin,
        args.manifest,
        tiers,
        pol_vol,
        export_qasm_dir=(args.export_qasm_dir / "volume_focused") if args.export_qasm_dir else None,
    )

    tiers_present = sorted({r["tier"] for r in run_q["results"] if "error" not in r})
    report: dict[str, Any] = {"tiers": {}}

    for tier in tiers_present:
        res_q = [r for r in run_q["results"] if r.get("tier") == tier]
        res_v = [r for r in run_v["results"] if r.get("tier") == tier]

        regimes = {
            "1_Unitary_XAG_4T": summarize_regime(res_q, "unitary_4t"),
            "2_XAG_plus_PostMBU_MBUndo": summarize_regime(res_q, "post_mbu"),
            "3_FrontMBU_QubitOpt_plus_PostMBU": summarize_regime(res_q, "proposal_plus_post_mbu"),
            "4_FrontMBU_VolOpt_plus_PostMBU": summarize_regime(res_v, "proposal_plus_post_mbu"),
        }
        report["tiers"][tier] = {"count": len(res_q), "regimes": regimes}

        print(f"\n=== Tier: {tier} (N={len(res_q)}) ===")
        print(f"| Regime | Total Q | Q Red% | Total T | T Red vs U(4T) | T Red vs U(7T) | GM Vol vs PostMBU |")
        print(f"| :--- | ---: | ---: | ---: | ---: | ---: | ---: |")
        for rname, s in regimes.items():
            print(
                f"| {rname} | {s['total_qubits']} | {s['qubit_reduction_pct']:.2f}% | "
                f"{s['total_t_count']} | {s['t_reduction_vs_unitary_4t_pct']:.2f}% | "
                f"{s['t_reduction_vs_unitary_7t_pct']:.2f}% | {s['geomean_vol_ratio_vs_post_mbu']:.4f} |"
            )

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"\nSaved ablation report to {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
