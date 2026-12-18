#!/usr/bin/env python3
"""Python evaluation harness wrapping caterpillar_eval for benchmarking and LLM search."""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
from collections import defaultdict
from pathlib import Path
from typing import Any


def geo_mean(values: list[float]) -> float:
    pos = [v for v in values if v > 0.0]
    if not pos:
        return 1.0
    return math.exp(sum(math.log(v) for v in pos) / len(pos))


def evaluate_policy(
    eval_bin: Path,
    manifest: Path,
    tiers: list[str] | None = None,
    policy: dict[str, Any] | None = None,
    verify: str = "auto",
    verify_max_q: int = 14,
) -> dict[str, Any]:
    cmd = [
        str(eval_bin),
        "--batch",
        str(manifest),
        "--strategy",
        "both",
        "--verify",
        verify,
        "--verify-max-q",
        str(verify_max_q),
        "--policy",
        json.dumps(policy or {}),
        "--compact",
    ]
    if tiers:
        cmd.extend(["--tier", ",".join(tiers)])

    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        raise RuntimeError(
            f"caterpillar_eval failed (rc={proc.returncode}): {proc.stderr.strip()}"
        )

    raw = json.loads(proc.stdout)
    results = raw.get("results", [])

    by_tier: dict[str, list[dict[str, Any]]] = defaultdict(list)
    verify_pass = 0
    verify_fail = 0
    verify_skipped = 0
    zero_t_violations = 0
    errors = 0

    for r in results:
        if "error" in r:
            errors += 1
            continue
        by_tier[r["tier"]].append(r)
        ver = r.get("verification", {})
        status = ver.get("status", "")
        if status == "pass":
            verify_pass += 1
        elif status == "fail":
            verify_fail += 1
        else:
            verify_skipped += 1
        if not ver.get("zero_t_overhead", True):
            zero_t_violations += 1

    tier_summary: dict[str, dict[str, Any]] = {}
    all_vol_ratios: list[float] = []
    all_q_reds: list[float] = []

    for tier_name, items in sorted(by_tier.items()):
        q_reds = [x["delta"]["qubit_reduction_pct"] for x in items if "delta" in x]
        td_ratios = [x["delta"]["t_depth_ratio"] for x in items if "delta" in x]
        md_ratios = [x["delta"].get("m_depth_ratio", 1.0) for x in items if "delta" in x]
        ftqc_d_ratios = [x["delta"].get("ftqc_depth_r1_ratio", 1.0) for x in items if "delta" in x]
        vol_ratios = [x["delta"]["volume_ratio"] for x in items if "delta" in x]
        ftqc_vol_ratios = [x["delta"].get("ftqc_volume_r1_ratio", 1.0) for x in items if "delta" in x]
        total_base_q = sum(x["baseline"]["qubits"] for x in items)
        total_prop_q = sum(x["proposal"]["qubits"] for x in items)
        total_base_t = sum(x["baseline"]["t_count"] for x in items)
        total_prop_t = sum(x["proposal"]["t_count"] for x in items)

        all_vol_ratios.extend(vol_ratios)
        all_q_reds.extend(q_reds)

        tier_summary[tier_name] = {
            "count": len(items),
            "total_base_qubits": total_base_q,
            "total_prop_qubits": total_prop_q,
            "aggregate_qubit_reduction_pct": round(
                100.0 * (total_base_q - total_prop_q) / total_base_q, 2
            )
            if total_base_q > 0
            else 0.0,
            "mean_qubit_reduction_pct": round(sum(q_reds) / len(q_reds), 2) if q_reds else 0.0,
            "geomean_t_depth_ratio": round(geo_mean(td_ratios), 4),
            "geomean_m_depth_ratio": round(geo_mean(md_ratios), 4),
            "geomean_ftqc_depth_r1_ratio": round(geo_mean(ftqc_d_ratios), 4),
            "geomean_volume_ratio": round(geo_mean(vol_ratios), 4),
            "geomean_ftqc_volume_r1_ratio": round(geo_mean(ftqc_vol_ratios), 4),
            "total_base_m_count": sum(x["baseline"].get("m_count", 0) for x in items),
            "total_prop_m_count": sum(x["proposal"].get("m_count", 0) for x in items),
            "total_base_cz_corr": sum(x["baseline"].get("cz_corrections", 0) for x in items),
            "total_prop_cz_corr": sum(x["proposal"].get("cz_corrections", 0) for x in items),
            "t_count_diff_total": total_prop_t - total_base_t,
        }

    valid = (verify_fail == 0) and (zero_t_violations == 0) and (errors == 0)
    geomean_vol = geo_mean(all_vol_ratios)
    # Higher fitness is better; invalid candidates receive -1e9.
    fitness = round(1.0 / geomean_vol, 6) if (valid and geomean_vol > 0.0) else -1e9

    return {
        "valid": valid,
        "fitness": fitness,
        "gatekeeper": {
            "verify_pass": verify_pass,
            "verify_fail": verify_fail,
            "verify_skipped": verify_skipped,
            "zero_t_violations": zero_t_violations,
            "errors": errors,
        },
        "tier_summary": tier_summary,
        "results": results,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Run caterpillar_eval harness.")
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
        help="Path to benchmark manifest.json",
    )
    parser.add_argument(
        "--tier",
        type=str,
        default="",
        help="Comma-separated tier filter (e.g. tier_a_verify,tier_b_arithmetic)",
    )
    parser.add_argument(
        "--policy",
        type=str,
        default="{}",
        help="Policy JSON string",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Optional path to save full JSON summary",
    )
    args = parser.parse_args()

    tiers = [t.strip() for t in args.tier.split(",") if t.strip()] or None
    policy = json.loads(args.policy)

    summary = evaluate_policy(
        eval_bin=args.eval_bin,
        manifest=args.manifest,
        tiers=tiers,
        policy=policy,
    )

    gk = summary["gatekeeper"]
    print(
        f"VALID={summary['valid']} | FITNESS={summary['fitness']} | "
        f"verify_pass={gk['verify_pass']} fail={gk['verify_fail']} "
        f"skipped={gk['verify_skipped']} zero_t_violations={gk['zero_t_violations']}"
    )
    print("-" * 86)
    print(
        f"{'Tier':<22} {'N':>3} {'BaseQ':>6} {'PropQ':>6} {'Q_Red%':>7} "
        f"{'GM_Td':>7} {'GM_Md':>7} {'GM_Vol':>8} {'GM_FVol':>8} {'dT':>5}"
    )
    for tier, s in summary["tier_summary"].items():
        print(
            f"{tier:<22} {s['count']:>3} {s['total_base_qubits']:>6} {s['total_prop_qubits']:>6} "
            f"{s['aggregate_qubit_reduction_pct']:>6.2f}% {s['geomean_t_depth_ratio']:>7.3f} "
            f"{s['geomean_m_depth_ratio']:>7.3f} {s['geomean_volume_ratio']:>8.4f} "
            f"{s['geomean_ftqc_volume_r1_ratio']:>8.4f} {s['t_count_diff_total']:>5}"
        )

    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

    return 0 if summary["valid"] else 2


if __name__ == "__main__":
    sys.exit(main())
