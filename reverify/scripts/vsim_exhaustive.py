"""Exhaustive equivalence check (all 2^n input patterns) for networks with n <= ~26 inputs."""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vsim
a, b = sys.argv[1], sys.argv[2]
n = len(vsim.parse(a)[0]); assert n == len(vsim.parse(b)[0])
N = 1 << n; mask = (1 << N) - 1
invals = []
for i in range(n):
    blk = ((1 << (1 << i)) - 1) << (1 << i)          # 2^i zeros then 2^i ones
    period = 1 << (i + 1)
    v = blk
    w = period
    while w < N:                                     # repeat by doubling
        v |= v << w; w <<= 1
    invals.append(v & mask)
_, o1 = vsim.simulate(a, invals, mask); _, o2 = vsim.simulate(b, invals, mask)
bad = sum(x != y for x, y in zip(o1, o2))
print(('EQUIV' if bad == 0 else 'MISMATCH'), f'exhaustive 2^{n} patterns, bad_outputs={bad}')
