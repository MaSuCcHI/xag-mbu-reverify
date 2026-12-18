"""sin（最適化後）の CZ 上限ごとの量子ビット増減を SVG の棒グラフにする。
使い方: python3 -I make_fig_cz_sweep.py <sweep_verified_opt ディレクトリ> <出力.svg>"""
import json, sys, os
src, out = sys.argv[1], sys.argv[2]
caps = [1, 2, 4, 8, 16, 64, 0]
rows = []
for c in caps:
    d = json.load(open(os.path.join(src, f"sin__eager_xor_cz{c}_persfalse.json")))
    e, p = d["eager_baseline"], d["proposal"]
    rows.append(("上限なし" if c == 0 else str(c),
                 100 * (p["qubits"] - e["qubits"]) / e["qubits"],
                 p["cz_corrections"] / e["cz_corrections"]))
W, H, L, R, T, B = 640, 360, 70, 20, 50, 60
lo, hi = -12, 8
def y(v): return T + (hi - v) / (hi - lo) * (H - T - B)
bw = (W - L - R) / len(rows)
s = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" font-family="sans-serif" font-size="12">',
     f'<rect width="{W}" height="{H}" fill="white"/>',
     f'<text x="{W/2}" y="22" text-anchor="middle" font-size="14">sin（最適化後）: CZ上限ごとの量子ビット増減（Eager型との比較）</text>']
for v in range(lo, hi + 1, 4):
    s.append(f'<line x1="{L}" x2="{W-R}" y1="{y(v)}" y2="{y(v)}" stroke="#ddd"/>')
    s.append(f'<text x="{L-8}" y="{y(v)+4}" text-anchor="end">{v:+d}%</text>')
s.append(f'<line x1="{L}" x2="{W-R}" y1="{y(0)}" y2="{y(0)}" stroke="#333"/>')
for i, (lab, dq, czr) in enumerate(rows):
    x = L + i * bw + bw * 0.2; w = bw * 0.6
    top, bot = (y(dq), y(0)) if dq > 0 else (y(0), y(dq))
    col = "#c0504d" if dq > 0 else "#4f81bd"
    s.append(f'<rect x="{x:.1f}" y="{top:.1f}" width="{w:.1f}" height="{bot-top:.1f}" fill="{col}"/>')
    ty = top - 6 if dq > 0 else bot + 14
    s.append(f'<text x="{x+w/2:.1f}" y="{ty:.1f}" text-anchor="middle">{dq:+.1f}%</text>')
    s.append(f'<text x="{x+w/2:.1f}" y="{H-B+18}" text-anchor="middle">{lab}</text>')
    s.append(f'<text x="{x+w/2:.1f}" y="{H-B+34}" text-anchor="middle" fill="#666">CZ×{czr:.1f}</text>')
s.append(f'<text x="{W/2}" y="{H-6}" text-anchor="middle" fill="#333">1回の測定あたりのCZの上限（下段はEager型に対するCZの数の倍率）</text>')
s.append('</svg>')
open(out, "w").write("\n".join(s))
for r in rows: print(r)
