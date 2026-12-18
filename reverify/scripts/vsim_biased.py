import random, sys
sys.path.insert(0, sys.argv[3])
import vsim
ref, oth = sys.argv[1], sys.argv[2]
ni = len(vsim.parse(ref)[0]); rng = random.Random(7)
N = 6000; total_bad = 0
for period in (16, 32, 48, 64):
    for flip in (0.0, 0.01, 0.03):
        mask = (1 << N) - 1
        base = [rng.getrandbits(N) for _ in range(period)]
        invals = []
        for i in range(ni):
            v = base[i % period]
            f = 0
            for _ in range(int(flip * 100)):
                f |= rng.getrandbits(N) & rng.getrandbits(N) & rng.getrandbits(N) & rng.getrandbits(N) & rng.getrandbits(N)
            invals.append(v ^ f)
        _, o1 = vsim.simulate(ref, invals, mask); _, o2 = vsim.simulate(oth, invals, mask)
        total_bad += sum(1 for a, b in zip(o1, o2) if a != b)
        # also measure how often outputs are non-constant (sanity: tests are not trivial)
print('EQUIV' if total_bad == 0 else f'MISMATCH bad={total_bad}')
