#!/usr/bin/env python3
"""Segment-wise Clifford+T Post-Optimizer & MBU Barrier Fragmentation Analyzer.

Parses OpenQASM 2.0 files exported by `caterpillar_eval --export-qasm-dir`, splits
circuits at mid-circuit measurement + classical feedback barriers, decomposes
compute Toffolis into 4T clean-ancilla Clifford+T, and measures:
  1. Measurement barrier fragmentation (segments, gates/segment)
  2. Within-segment Phase-Polynomial T-merging / cancellation (Amy et al. / PyZX-style)
  3. Within-segment adjacent Clifford (CNOT / X / H) cancellation
  4. Optional `--backend pyzx` hook when PyZX is installed locally.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any


def parse_qasm(path: Path) -> tuple[int, list[tuple[str, tuple[int, ...], bool]]]:
    """Parse OpenQASM 2.0 into (num_qubits, ops).
    Each op is (name, qubits_tuple, is_classical_cond).
    """
    num_qubits = 0
    ops: list[tuple[str, tuple[int, ...], bool]] = []
    qreg_re = re.compile(r"qreg\s+\w+\[(\d+)\];")
    cond_re = re.compile(r"if\s*\([^)]+\)\s*(.+)")
    gate_re = re.compile(r"^(\w+)\s+([^;]+);")
    meas_re = re.compile(r"^measure\s+q\[(\d+)\]")
    qidx_re = re.compile(r"q\[(\d+)\]")

    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("//") or line.startswith("OPENQASM") or line.startswith("include") or line.startswith("creg"):
            continue
        m = qreg_re.match(line)
        if m:
            num_qubits = int(m.group(1))
            continue

        is_cond = False
        mc = cond_re.match(line)
        if mc:
            is_cond = True
            line = mc.group(1).strip()

        mm = meas_re.match(line)
        if mm:
            ops.append(("measure", (int(mm.group(1)),), False))
            continue

        mg = gate_re.match(line)
        if mg:
            gname = mg.group(1).lower()
            qs = tuple(int(x) for x in qidx_re.findall(mg.group(2)))
            ops.append((gname, qs, is_cond))

    return num_qubits, ops


def decompose_and_segment(
    num_qubits: int, ops: list[tuple[str, tuple[int, ...], bool]]
) -> tuple[list[list[tuple[str, tuple[int, ...]]]], int, int]:
    """Split ops into measurement-free unitary segments, expanding compute CCX into 4T
    clean-ancilla Clifford+T (Jones 2013 / Gidney 2018) and uncompute CCX into MBU barrier.

    Returns (segments, num_mbu_barriers, raw_t_count).
    """
    segments: list[list[tuple[str, tuple[int, ...]]]] = [[]]
    mask = [False] * num_qubits
    num_barriers = 0
    raw_t = 0

    for gname, qs, is_cond in ops:
        if gname == "measure" or is_cond:
            if segments[-1]:
                segments.append([])
            if gname == "measure":
                mask[qs[0]] = False
                num_barriers += 1
            continue

        if gname == "ccx":
            c1, c2, t = qs
            if not mask[t]:
                # Clean-ancilla 4T Toffoli decomposition (|0> target -> |c1 & c2>)
                # Uses H, CNOT, and 4 T/Tdg gates on {c1, c2, t}
                seg = segments[-1]
                seg.append(("h", (t,)))
                seg.append(("t", (t,)))
                seg.append(("cx", (c1, t)))
                seg.append(("cx", (c2, t)))
                seg.append(("cx", (t, c1)))
                seg.append(("cx", (t, c2)))
                seg.append(("tdg", (c1,)))
                seg.append(("tdg", (c2,)))
                seg.append(("t", (t,)))
                seg.append(("cx", (t, c1)))
                seg.append(("cx", (t, c2)))
                seg.append(("h", (t,)))
                seg.append(("s", (t,)))
                raw_t += 4
                mask[t] = True
            else:
                # 0T measurement-based uncomputation of Toffoli (barrier!)
                mask[t] = False
                num_barriers += 1
                if segments[-1]:
                    segments.append([])
        else:
            segments[-1].append((gname, qs))

    non_empty = [s for s in segments if s]
    return non_empty, num_barriers, raw_t


def optimize_phase_poly_segment(
    num_qubits: int, seg: list[tuple[str, tuple[int, ...]]]
) -> dict[str, int]:
    """Within a single measurement-free segment, partition into H-free {CNOT, X, T, Tdg, S, Z}
    phase-polynomial blocks and merge T/Tdg gates acting on identical linear parities.
    Also cancels adjacent identical self-inverse Clifford gates (cx, x, h).
    """
    # 1. Adjacent self-inverse Clifford cancellation
    cleaned: list[tuple[str, tuple[int, ...]]] = []
    for op in seg:
        if cleaned and cleaned[-1] == op and op[0] in ("cx", "x", "h", "z", "cz"):
            cleaned.pop()
        else:
            cleaned.append(op)
    clifford_saved = len(seg) - len(cleaned)

    # 2. Exact Phase-Polynomial T-merging inside each H-free sub-block
    # State of each wire q is represented as an integer bitmask of input parities (F_2^n)
    # plus a constant flip bit (from X gates).
    parity = [1 << q for q in range(num_qubits)]
    const_bit = [0] * num_qubits
    # Map parity_mask -> net phase in Z_8 (T=+1, Tdg=-1, S=+2, Z=+4)
    phase_acc: dict[int, int] = {}

    t_before = 0
    t_after = 0

    def flush_block() -> int:
        nonlocal phase_acc
        # Each distinct parity with odd net phase (mod 2 == 1) requires 1 T gate;
        # even net phase (0, 2, 4, 6 mod 8) is pure Clifford (I, S, Z, Sdg) -> 0 T gates!
        needed = sum(1 for v in phase_acc.values() if (v % 8) % 2 == 1)
        phase_acc = {}
        return needed

    for gname, qs in cleaned:
        if gname == "t":
            t_before += 1
            q = qs[0]
            sign = -1 if const_bit[q] else 1
            phase_acc[parity[q]] = (phase_acc.get(parity[q], 0) + sign) % 8
        elif gname == "tdg":
            t_before += 1
            q = qs[0]
            sign = 1 if const_bit[q] else -1
            phase_acc[parity[q]] = (phase_acc.get(parity[q], 0) + sign) % 8
        elif gname == "s":
            q = qs[0]
            phase_acc[parity[q]] = (phase_acc.get(parity[q], 0) + 2) % 8
        elif gname == "z":
            q = qs[0]
            phase_acc[parity[q]] = (phase_acc.get(parity[q], 0) + 4) % 8
        elif gname == "cx":
            c, t = qs
            parity[t] ^= parity[c]
            const_bit[t] ^= const_bit[c]
        elif gname == "x":
            q = qs[0]
            const_bit[q] ^= 1
        elif gname == "h":
            # Hadamard breaks the linear phase-polynomial block on wire qs[0];
            # flush accumulated phases on parities involving qs[0] (conservatively flush block).
            t_after += flush_block()
            parity = [1 << q for q in range(num_qubits)]
            const_bit = [0] * num_qubits

    t_after += flush_block()
    return {
        "t_before": t_before,
        "t_after": t_after,
        "t_saved": t_before - t_after,
        "clifford_saved": clifford_saved,
    }


def optimize_qasm_file(path: Path, backend: str = "phase_poly") -> dict[str, Any]:
    num_qubits, ops = parse_qasm(path)
    segments, num_barriers, raw_t = decompose_and_segment(num_qubits, ops)

    if backend == "pyzx":
        try:
            import pyzx as zx  # type: ignore
        except ImportError as exc:
            raise RuntimeError("PyZX is not installed. Run `pip install pyzx` or use --backend phase_poly.") from exc

        t_after = 0
        for seg in segments:
            c = zx.Circuit(num_qubits)
            for gname, qs in seg:
                if gname == "h":
                    c.add_gate("HAD", qs[0])
                elif gname == "x":
                    c.add_gate("NOT", qs[0])
                elif gname == "z":
                    c.add_gate("Z", qs[0])
                elif gname == "s":
                    c.add_gate("S", qs[0])
                elif gname == "t":
                    c.add_gate("T", qs[0], adjoint=False)
                elif gname == "tdg":
                    c.add_gate("T", qs[0], adjoint=True)
                elif gname == "cx":
                    c.add_gate("CNOT", qs[0], qs[1])
                elif gname == "cz":
                    c.add_gate("CZ", qs[0], qs[1])
            g = c.to_graph()
            zx.full_reduce(g)
            c_opt = zx.extract_circuit(g.copy())
            t_after += c_opt.tcount()
        return {
            "benchmark": path.stem,
            "qubits": num_qubits,
            "mbu_barriers": num_barriers,
            "segments": len(segments),
            "t_before": raw_t,
            "t_after": t_after,
            "t_saved": raw_t - t_after,
            "clifford_saved": 0,
        }

    t_before = 0
    t_after = 0
    cliff_saved = 0
    for seg in segments:
        st = optimize_phase_poly_segment(num_qubits, seg)
        t_before += st["t_before"]
        t_after += st["t_after"]
        cliff_saved += st["clifford_saved"]

    return {
        "benchmark": path.stem,
        "qubits": num_qubits,
        "mbu_barriers": num_barriers,
        "segments": len(segments),
        "t_before": t_before,
        "t_after": t_after,
        "t_saved": t_before - t_after,
        "clifford_saved": cliff_saved,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Analyze front-end MBU x post-pass Clifford+T optimization.")
    parser.add_argument("--qasm-dir", type=Path, required=True, help="Directory of exported .qasm files")
    parser.add_argument("--backend", choices=["phase_poly", "pyzx"], default="phase_poly")
    parser.add_argument("--output", type=Path, default=None)
    args = parser.parse_args()

    files = sorted(args.qasm_dir.glob("*.qasm"))
    if not files:
        print(f"No .qasm files in {args.qasm_dir}", file=sys.stderr)
        return 1

    rows = [optimize_qasm_file(f, backend=args.backend) for f in files]
    tot_t_bef = sum(r["t_before"] for r in rows)
    tot_t_aft = sum(r["t_after"] for r in rows)
    tot_barriers = sum(r["mbu_barriers"] for r in rows)
    tot_segs = sum(r["segments"] for r in rows)
    tot_cliff = sum(r["clifford_saved"] for r in rows)
    t_red_pct = 100.0 * (tot_t_bef - tot_t_aft) / tot_t_bef if tot_t_bef > 0 else 0.0

    summary = {
        "qasm_dir": str(args.qasm_dir),
        "backend": args.backend,
        "num_circuits": len(rows),
        "total_mbu_barriers": tot_barriers,
        "total_segments": tot_segs,
        "total_t_before": tot_t_bef,
        "total_t_after": tot_t_aft,
        "t_reduction_pct": round(t_red_pct, 2),
        "total_clifford_saved": tot_cliff,
        "per_circuit": rows,
    }

    print(
        f"[{args.qasm_dir.name}] N={len(rows)} | barriers={tot_barriers} segs={tot_segs} | "
        f"T: {tot_t_bef} -> {tot_t_aft} (-{t_red_pct:.2f}%) | clifford_saved={tot_cliff}"
    )

    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
