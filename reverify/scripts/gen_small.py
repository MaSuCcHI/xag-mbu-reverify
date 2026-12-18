import os, shutil

import sys
out_dir = sys.argv[1]
W = int(sys.argv[2]); W2 = max(1, W // 2)
MUX1 = len(sys.argv) > 3 and sys.argv[3] == "mux1"
os.makedirs(out_dir, exist_ok=True)

class XagBuilder:
    def __init__(self, inputs):
        self.inputs = list(inputs)
        self.wires = []
        self.assigns = []
        self.cnt = 0

    def new_wire(self):
        w = f"n{self.cnt}"
        self.cnt += 1
        self.wires.append(w)
        return w

    def xor(self, a, b):
        w = self.new_wire()
        self.assigns.append((w, f"{a} ^ {b}"))
        return w

    def inv(self, a):
        return a[1:] if a.startswith("~") else f"~{a}"

    def and_(self, a, b):
        w = self.new_wire()
        self.assigns.append((w, f"{a} & {b}"))
        return w

    def mux(self, s, a, b):
        # 2-AND XOA mux: (s & a) ^ (~s & b)
        if MUX1:
            return self.xor(self.and_(s, self.xor(a, b)), b)
        t1 = self.and_(s, a)
        t2 = self.and_(self.inv(s), b)
        return self.xor(t1, t2)

    def lt_2and(self, a_bits, b_bits):
        # Returns 1 iff a < b (unsigned, LSB first)
        n = len(a_bits)
        c = self.and_(self.inv(a_bits[0]), b_bits[0])
        for i in range(1, n):
            eq = self.inv(self.xor(a_bits[i], b_bits[i]))
            g_lt = self.and_(self.inv(a_bits[i]), b_bits[i])
            g_eq = self.and_(eq, c)
            c = self.xor(g_lt, g_eq)
        return c

    def write(self, path, outputs):
        with open(path, "w") as f:
            all_ports = self.inputs + [o for o, _ in outputs]
            f.write(f"module top( {', '.join(all_ports)} );\n")
            f.write(f"  input {', '.join(self.inputs)} ;\n")
            f.write(f"  output {', '.join(o for o, _ in outputs)} ;\n")
            if self.wires:
                f.write(f"  wire {', '.join(self.wires)} ;\n")
            for lhs, rhs in self.assigns:
                f.write(f"  assign {lhs} = {rhs} ;\n")
            for o, sig in outputs:
                f.write(f"  assign {o} = {sig} ;\n")
            f.write("endmodule\n")

# 1. range_check: L <= X < R  (i.e. ~(X < L) & (X < R))
x = [f"x{i}" for i in range(W)]
l = [f"l{i}" for i in range(W)]
r = [f"r{i}" for i in range(W)]
b = XagBuilder(x + l + r)
c_xl = b.lt_2and(x, l)
c_xr = b.lt_2and(x, r)
y = b.and_(b.inv(c_xl), c_xr)
b.write(f"{out_dir}/range_check.v", [("y0", y)])

# 2. clamp: clamp(x, l, r) = (x < l) ? l : ((r < x) ? r : x)
b = XagBuilder(x + l + r)
is_lt_l = b.lt_2and(x, l)
is_gt_r = b.lt_2and(r, x)
outs = []
for i in range(W):
    t = b.mux(is_gt_r, r[i], x[i])
    outs.append((f"y{i}", b.mux(is_lt_l, l[i], t)))
b.write(f"{out_dir}/clamp.v", outs)

# 3. relu_thresh: (t < x) ? x : 0  (using t < x & x_i)
t_bits = [f"t{i}" for i in range(W)]
b = XagBuilder(x + t_bits)
gt = b.lt_2and(t_bits, x)
outs = [(f"y{i}", b.and_(gt, x[i])) for i in range(W)]
b.write(f"{out_dir}/relu_thresh.v", outs)

# 4. compare_swap: (min(a,b), max(a,b))
a = [f"a{i}" for i in range(W)]
b_in = [f"b{i}" for i in range(W)]
b = XagBuilder(a + b_in)
lt = b.lt_2and(a, b_in)
outs = []
for i in range(W):
    outs.append((f"min{i}", b.mux(lt, a[i], b_in[i])))
    outs.append((f"max{i}", b.mux(lt, b_in[i], a[i])))
b.write(f"{out_dir}/compare_swap.v", outs)

# 5. argmax: 4-way 16-bit argmax (returns 2-bit index)
v = [[f"v{k}_{i}" for i in range(W2)] for k in range(4)]
b = XagBuilder([bit for arr in v for bit in arr])
lt01 = b.lt_2and(v[0], v[1])
m01 = [b.mux(lt01, v[1][i], v[0][i]) for i in range(W2)]
lt23 = b.lt_2and(v[2], v[3])
m23 = [b.mux(lt23, v[3][i], v[2][i]) for i in range(W2)]
lt_top = b.lt_2and(m01, m23)
idx0 = b.mux(lt_top, lt23, lt01)
idx1 = lt_top
b.write(f"{out_dir}/argmax.v", [("idx0", idx0), ("idx1", idx1)])

# 6. carry_out_xoa
b = XagBuilder(a + b_in)
c = b.and_(a[0], b_in[0])
for i in range(1, W):
    p = b.xor(a[i], b_in[i])
    g = b.and_(a[i], b_in[i])
    pc = b.and_(p, c)
    c = b.xor(g, pc)
b.write(f"{out_dir}/carry_out_xoa.v", [("cout", c)])

# 7. mpc_auction: 4-bidder 32-bit sealed-bid auction (outputs winner idx + winning price)
w = [[f"b{k}_{i}" for i in range(W)] for k in range(4)]
b = XagBuilder([bit for arr in w for bit in arr])
lt01 = b.lt_2and(w[0], w[1])
m01 = [b.mux(lt01, w[1][i], w[0][i]) for i in range(W)]
lt23 = b.lt_2and(w[2], w[3])
m23 = [b.mux(lt23, w[3][i], w[2][i]) for i in range(W)]
lt_top = b.lt_2and(m01, m23)
win_idx0 = b.mux(lt_top, lt23, lt01)
win_idx1 = lt_top
outs = [("idx0", win_idx0), ("idx1", win_idx1)]
for i in range(W):
    outs.append((f"win{i}", b.mux(lt_top, m23[i], m01[i])))
b.write(f"{out_dir}/mpc_auction.v", outs)

print("Generated benchmarks in", out_dir)
