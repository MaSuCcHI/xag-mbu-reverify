"""Independent recount for LARGE exported circuits (no state vector).

Bit-parallel classical simulation over random input samples (+ all-0 / all-1).
Measurement-based uncomputation (h; measure; if(c==1) x) is treated as a reset of
the measured qubit to |0>, phases are ignored (phase correctness is checked on the
small circuits by qsim.py).  Checks: outputs == f(x) and every ancilla back to 0;
classifies every unconditional Toffoli as compute / uncompute / general.
Usage: python3 -I qcount_large.py <verilog> <prefix> [nsamples]
"""
import json, random, sys, os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vsim  # noqa: E402
from qsim import parse_qasm, parse_net  # noqa: E402


def run(ins, outs, nq, ops, invals, mask):
    val = [0] * nq
    for q, v in zip(ins, invals):
        val[q] = v
    tof = {'compute': 0, 'uncomp': 0, 'general': 0}
    holds = [False] * nq
    pending_reset = None
    mbu = None  # (qubit, ancilla_value_before_H, accumulated_correction_parity)
    phase_bad = 0
    n_mbu = 0
    for name, a, cond in ops:
        if not cond and mbu is not None and name != 'measure':
            # all corrections of the previous MBU are collected: the |1> branch carries a phase
            # (-1)^{anc}; the corrections apply (-1)^{g}.  Correct iff anc == g on every sample.
            if (mbu[1] ^ mbu[2]) not in (0, mask):  # a constant residual is only a global sign
                phase_bad += 1
            mbu = None
        if cond:
            if mbu is None:
                raise ValueError('conditional op without measurement')
            if name == 'x' and a[0] == mbu[0]:
                pass  # reset of the measured qubit
            elif name == 'z':
                mbu[2] ^= val[a[0]]
            elif name == 'cz':
                mbu[2] ^= val[a[0]] & val[a[1]]
            elif name == 'h':
                pass  # part of the CCZ = H.CCX.H idiom
            elif name == 'ccx':
                mbu[2] ^= val[a[0]] & val[a[1]] & val[a[2]]
            else:
                raise ValueError(name)
            continue
        if name == 'x':
            val[a[0]] ^= mask
        elif name == 'cx':
            val[a[1]] ^= val[a[0]]
        elif name == 'ccx':
            c1, c2, t = a
            andv = val[c1] & val[c2]
            clean = val[t] == 0
            isand = val[t] == andv
            if clean and isand:
                kind = 'uncomp' if holds[t] else 'compute'
            else:
                kind = 'compute' if clean else ('uncomp' if isand else 'general')
            holds[t] = kind == 'compute'
            tof[kind] += 1
            val[t] ^= andv
        elif name == 'h':
            pending_reset = a[0]
            anc_before = val[a[0]]
        elif name == 'measure':
            assert pending_reset == a[0]
            val[a[0]] = 0  # H + measure + conditional X  ==> |0>
            mbu = [a[0], anc_before, 0]
            n_mbu += 1
            holds[a[0]] = False
            pending_reset = None
        elif name in ('z', 'cz'):
            pass
        else:
            raise ValueError(name)
    if mbu is not None and (mbu[1] ^ mbu[2]) not in (0, mask):
        phase_bad += 1
    return val, tof, n_mbu, phase_bad


def main():
    vpath, prefix = sys.argv[1], sys.argv[2]
    ns = int(sys.argv[3]) if len(sys.argv) > 3 else 256
    rng = random.Random(3)
    vins, vouts, _ = vsim.parse(vpath)
    mask = (1 << (ns + 2)) - 1
    invals = [(rng.getrandbits(ns) << 2) | 0b10 for _ in vins]
    _, ref = vsim.simulate(vpath, invals, mask)
    rep = json.load(open(prefix + '.metrics.json'))
    res = {'num_ands': rep['num_ands']}
    for tag in ('baseline', 'eager', 'hybrid', 'default'):
        path = prefix + ('.baseline.net' if tag == 'baseline' else f'.{tag}.qasm')
        ins, outs, nq, ops = (parse_net if tag == 'baseline' else parse_qasm)(path)
        val, tof, n_mbu, phase_bad = run(ins, outs, nq, ops, invals, mask)
        out_ok = all(val[q] == r for q, r in zip(outs, ref))
        anc = set(range(nq)) - set(ins) - set(outs)
        anc_ok = all(val[q] == 0 for q in anc)
        # caterpillar may place an output on an input qubit (input overwritten in place); only
        # inputs that are NOT output qubits must be preserved.
        in_ok = all(val[q] == v for q, v in zip(ins, invals) if q not in set(outs))
        inplace = len(set(ins) & set(outs))
        used = set(ins) | set(outs)
        for _, a, _ in ops:
            used |= set(a)
        res[tag] = {
            'func_ok': out_ok and anc_ok and in_ok,
            'explicit_mbu': n_mbu, 'mbu_phase_errors': phase_bad,
            'outputs_on_input_qubits': inplace,
            'qubits_used': len(used),
            'cnot': sum(1 for n, _, c in ops if n == 'cx' and not c),
            'measurements': sum(1 for n, _, _ in ops if n == 'measure'),
            'toffoli': tof,
            'T_indep_mbu': 4 * tof['compute'] + 7 * tof['general'],
            'reported': rep[tag],
        }
    print(json.dumps(res))


if __name__ == '__main__':
    main()
