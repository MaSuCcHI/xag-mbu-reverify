"""Independent recount + state-vector check of exported circuits.

Does not use any caterpillar / Gemini code.  Reads
  - <prefix>.{eager,hybrid,default}.qasm  (OpenQASM 2.0 with measurement feedback)
  - <prefix>.baseline.net                 (Toffoli-level netlist dump)
and the original Verilog (for the reference function, via vsim.py).

For every circuit it:
  * counts qubits actually used, CNOTs, measurements, conditional corrections;
  * classifies every unconditional Toffoli by the simulated state of its target:
      compute  = target is |0> in every branch          (4T, Gidney/Jones)
      uncomp   = target == AND(controls) in every branch (0T if done by MBU)
      general  = anything else                          (7T, full Toffoli)
  * simulates the superposition of ALL inputs through the circuit, taking
    measurement outcomes according to several policies (all-0, all-1, random),
    and checks that the final state is sum_x |x>|f(x)>|0...0> with the SAME
    amplitude for every x (i.e. no relative phase errors left by the MBU corrections).
Usage: python3 -I qsim.py <verilog> <prefix> [n_random_runs]
"""
import json, math, random, re, sys, os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vsim  # noqa: E402

EPS = 1e-9


def parse_header(lines):
    ins = outs = None
    nq = None
    for l in lines:
        if l.startswith('// inputs'):
            ins = [int(t) for t in l.split()[2:]]
        elif l.startswith('// outputs'):
            outs = [int(t) for t in l.split()[2:]]
        elif l.startswith('// qubits'):
            nq = int(l.split()[2])
        m = re.match(r'qreg q\[(\d+)\];', l)
        if m:
            nq = int(m.group(1))
    return ins, outs, nq


def parse_qasm(path):
    lines = open(path).read().splitlines()
    ins, outs, nq = parse_header(lines)
    ops = []
    for l in lines:
        l = l.strip()
        if not l or l.startswith('//') or l.startswith('OPENQASM') or l.startswith('include') \
                or l.startswith('qreg') or l.startswith('creg'):
            continue
        cond = False
        m = re.match(r'if \(c==1\) (.*)', l)
        if m:
            cond, l = True, m.group(1)
        m = re.match(r'measure q\[(\d+)\] -> c\[0\];', l)
        if m:
            ops.append(('measure', [int(m.group(1))], cond))
            continue
        m = re.match(r'(\w+) (.*);', l)
        name, args = m.group(1), [int(a) for a in re.findall(r'q\[(\d+)\]', m.group(2))]
        assert name in ('x', 'z', 'h', 'cx', 'cz', 'ccx'), l
        ops.append((name, args, cond))
    return ins, outs, nq, ops


def parse_net(path):
    """baseline netlist: 'x > t', 'cx [!]c > t', 'mcx [!]c1 [!]c2 > t'. Polarity is expanded into X gates."""
    lines = open(path).read().splitlines()
    ins, outs, nq = parse_header(lines)
    ops = []
    for l in lines:
        if not l or l.startswith('//'):
            continue
        lhs, t = l.split('>')
        toks = lhs.split()
        name, ctrls, t = toks[0], toks[1:], int(t)
        assert name in ('x', 'cx', 'mcx'), l
        cs = [(int(c.lstrip('!')), c.startswith('!')) for c in ctrls]
        if len(cs) == 2 and cs[0][0] == cs[1][0]:
            if cs[0][1] != cs[1][1]:
                continue  # AND(a, ~a) = 0 -> no-op
            cs = cs[:1]   # AND(a, a) = a
        for q, neg in cs:
            if neg:
                ops.append(('x', [q], False))
        if len(cs) == 0:
            ops.append(('x', [t], False))
        elif len(cs) == 1:
            ops.append(('cx', [cs[0][0], t], False))
        elif len(cs) == 2:
            ops.append(('ccx', [cs[0][0], cs[1][0], t], False))
        else:
            raise ValueError(l)
        for q, neg in cs:
            if neg:
                ops.append(('x', [q], False))
    return ins, outs, nq, ops


def run(ins, nq, ops, policy, rng, classify=None):
    n = len(ins)
    amp0 = 1.0 / math.sqrt(2 ** n)
    st = {}
    for x in range(2 ** n):
        idx = 0
        for i, q in enumerate(ins):
            if (x >> i) & 1:
                idx |= 1 << q
        st[idx] = amp0
    c = 0
    holds = {}
    for k, (name, a, cond) in enumerate(ops):
        if cond and c == 0:
            continue
        if name == 'x':
            b = 1 << a[0]
            st = {i ^ b: v for i, v in st.items()}
        elif name == 'z':
            b = 1 << a[0]
            st = {i: (-v if i & b else v) for i, v in st.items()}
        elif name == 'cz':
            b = (1 << a[0]) | (1 << a[1])
            st = {i: (-v if (i & b) == b else v) for i, v in st.items()}
        elif name == 'cx':
            cb, tb = 1 << a[0], 1 << a[1]
            st = {(i ^ tb if i & cb else i): v for i, v in st.items()}
        elif name == 'ccx':
            cb = (1 << a[0]) | (1 << a[1])
            tb = 1 << a[2]
            if classify is not None and not cond:
                clean = all(not (i & tb) for i in st)
                isand = all(bool(i & tb) == ((i & cb) == cb) for i in st)
                if clean and isand:  # AND is constant 0 here: decide by whether target holds a computed AND
                    kind = 'uncomp' if holds.get(a[2]) else 'compute'
                else:
                    kind = 'compute' if clean else ('uncomp' if isand else 'general')
                holds[a[2]] = (kind == 'compute')
                prev = classify.get(k)
                classify[k] = kind if prev in (None, kind) else 'general'
            st = {(i ^ tb if (i & cb) == cb else i): v for i, v in st.items()}
        elif name == 'h':
            b = 1 << a[0]
            ns = {}
            s = 1 / math.sqrt(2)
            for i, v in st.items():
                i0 = i & ~b
                ns[i0] = ns.get(i0, 0.0) + v * s
                ns[i0 | b] = ns.get(i0 | b, 0.0) + (-v * s if i & b else v * s)
            st = {i: v for i, v in ns.items() if abs(v) > EPS}
        elif name == 'measure':
            b = 1 << a[0]
            p1 = sum(v * v for i, v in st.items() if i & b)
            if policy == 'zero':
                out = 0 if p1 < 1 - EPS else 1
            elif policy == 'one':
                out = 1 if p1 > EPS else 0
            else:
                out = 1 if rng.random() < p1 else 0
            p = p1 if out else 1 - p1
            st = {i: v / math.sqrt(p) for i, v in st.items() if bool(i & b) == bool(out)}
            holds[a[0]] = False
            c = out
        else:
            raise ValueError(name)
    return st


def check_final(st, ins, outs, nq, fvals):
    """fvals[x] = tuple of output bits.  Returns (ok, message)."""
    n = len(ins)
    if len(st) != 2 ** n:
        return False, f'final state has {len(st)} basis states, expected {2 ** n}'
    ref = None
    seen = set()
    for i, v in st.items():
        x = sum(((i >> q) & 1) << k for k, q in enumerate(ins))
        y = tuple((i >> q) & 1 for q in outs)
        if y != fvals[x]:
            return False, f'wrong output for input {x}'
        rest = i
        for q in ins:
            rest &= ~(1 << q)
        for q in outs:
            rest &= ~(1 << q)
        if rest:
            return False, f'dirty ancilla for input {x}: {bin(rest)}'
        if ref is None:
            ref = v
        elif abs(v - ref) > 1e-7:
            return False, f'relative phase/amplitude error for input {x}: {v} vs {ref}'
        seen.add(x)
    return len(seen) == 2 ** n, 'ok'


def count(ops, ins, outs, classify):
    used = set(ins) | set(outs)
    for _, a, _ in ops:
        used |= set(a)
    tof = {'compute': 0, 'uncomp': 0, 'general': 0}
    for k, kind in classify.items():
        tof[kind] += 1
    return {
        'qubits_used': len(used),
        'cnot': sum(1 for n, _, c in ops if n == 'cx' and not c),
        'measurements': sum(1 for n, _, _ in ops if n == 'measure'),
        'cond_z': sum(1 for n, _, c in ops if n == 'z' and c),
        'cond_cz': sum(1 for n, _, c in ops if n == 'cz' and c),
        'cond_ccz': sum(1 for n, _, c in ops if n == 'ccx' and c),
        'toffoli': tof,
    }


def main():
    vpath, prefix = sys.argv[1], sys.argv[2]
    nrand = int(sys.argv[3]) if len(sys.argv) > 3 else 8
    rng = random.Random(1)
    vins, vouts, _ = vsim.parse(vpath)
    n = len(vins)
    mask = (1 << (2 ** n)) - 1
    invals = []
    for i in range(n):
        v = 0
        for x in range(2 ** n):
            if (x >> i) & 1:
                v |= 1 << x
        invals.append(v)
    _, ovals = vsim.simulate(vpath, invals, mask)
    fvals = [tuple((o >> x) & 1 for o in ovals) for x in range(2 ** n)]
    reported = json.load(open(prefix + '.metrics.json'))
    res = {'n_inputs': n, 'num_ands': reported['num_ands']}
    for tag in ('baseline', 'eager', 'hybrid', 'default'):
        path = prefix + ('.baseline.net' if tag == 'baseline' else f'.{tag}.qasm')
        ins, outs, nq, ops = (parse_net if tag == 'baseline' else parse_qasm)(path)
        assert len(ins) == n and len(outs) == len(vouts), (tag, len(ins), len(outs))
        classify = {}
        verdicts = []
        for pol in ['zero', 'one'] + ['rand'] * nrand:
            st = run(ins, nq, ops, pol, rng, classify)
            verdicts.append(check_final(st, ins, outs, nq, fvals))
        cnt = count(ops, ins, outs, classify)
        t = cnt['toffoli']
        cnt['T_indep_mbu'] = 4 * t['compute'] + 7 * t['general'] + (0 if tag != 'baseline' else 0)
        cnt['T_indep_note'] = '4T per clean-target Toffoli, 7T per general Toffoli; uncompute Toffolis counted 0T (MBU)'
        cnt['sim_ok'] = all(ok for ok, _ in verdicts)
        cnt['sim_msgs'] = sorted({m for ok, m in verdicts if not ok})
        cnt['reported'] = reported[tag]
        res[tag] = cnt
    print(json.dumps(res))


if __name__ == '__main__':
    main()
