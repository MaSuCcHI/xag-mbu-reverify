"""Independent bit-parallel simulator for simple gate-level Verilog (assign a = b op c).
Usage: python3 -I vsim.py ref.v other.v [nvec]
Compares outputs (by position) on random vectors + all-zero/all-one."""
import random, re, sys

def parse(path):
    txt = open(path).read()
    txt = re.sub(r'//.*', '', txt)
    m = re.search(r'\binput\b([^;]*);', txt)
    ins = [s.strip() for s in m.group(1).split(',') if s.strip()]
    m = re.search(r'\boutput\b([^;]*);', txt)
    outs = [s.strip() for s in m.group(1).split(',') if s.strip()]
    assigns = re.findall(r'assign\s+(\S+)\s*=\s*([^;]*);', txt)
    return ins, outs, assigns

def lit(tok, env, mask):
    tok = tok.strip()
    neg = False
    while tok.startswith('~'):
        neg = not neg; tok = tok[1:].strip()
    if tok.startswith('(') and tok.endswith(')'):
        v = expr(tok[1:-1], env, mask)
    elif tok in ("1'b0", "0"):
        v = 0
    elif tok in ("1'b1", "1"):
        v = mask
    else:
        v = env[tok]
    return (~v & mask) if neg else v

def expr(e, env, mask):
    e = e.strip()
    for op in ('^', '&', '|'):
        depth = 0
        for i, ch in enumerate(e):
            if ch == '(':
                depth += 1
            elif ch == ')':
                depth -= 1
            elif ch == op and depth == 0:
                a, b = expr(e[:i], env, mask), expr(e[i+1:], env, mask)
                return a ^ b if op == '^' else (a & b if op == '&' else a | b)
    return lit(e, env, mask)

def simulate(path, invals, mask):
    ins, outs, assigns = parse(path)
    env = dict(zip(ins, invals))
    pending = list(assigns)
    while pending:
        nxt = []
        for lhs, rhs in pending:
            try:
                env[lhs] = expr(rhs, env, mask)
            except KeyError:
                nxt.append((lhs, rhs))
        if len(nxt) == len(pending):
            raise RuntimeError(f'unresolved signals in {path}')
        pending = nxt
    return ins, [env[o] for o in outs]

if __name__ == '__main__':
    ref, oth = sys.argv[1], sys.argv[2]
    nvec = int(sys.argv[3]) if len(sys.argv) > 3 else 20000
    rng = random.Random(12345)
    ni = len(parse(ref)[0])
    assert ni == len(parse(oth)[0]), 'input count mismatch'
    mask = (1 << (nvec + 2)) - 1
    invals = [(rng.getrandbits(nvec) << 2) | 0b10 for _ in range(ni)]  # bit0=all-zero, bit1=all-one
    _, o1 = simulate(ref, invals, mask)
    _, o2 = simulate(oth, invals, mask)
    assert len(o1) == len(o2), 'output count mismatch'
    bad = sum(1 for a, b in zip(o1, o2) if a != b)
    print(f'{"EQUIV" if bad == 0 else "MISMATCH"} outputs={len(o1)} bad_outputs={bad} vectors={nvec+2}')
