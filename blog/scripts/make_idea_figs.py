"""「試したアイデア」の説明図（SVG）を作る。
使い方: python3 -I make_idea_figs.py <出力ディレクトリ>"""
import os, sys

out = sys.argv[1]
FONT = 'font-family="sans-serif" font-size="13"'


def svg(w, h, body):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" {FONT}>'
            f'<rect width="{w}" height="{h}" fill="white"/>' + "".join(body) + "</svg>")


def text(x, y, t, anchor="middle", size=13, fill="#222", weight="normal"):
    return f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" fill="{fill}" font-weight="{weight}">{t}</text>'


def rect(x, y, w, h, fill, stroke="none", rx=3):
    return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{fill}" stroke="{stroke}" rx="{rx}"/>'


def line(x1, y1, x2, y2, stroke="#333", w=1.5, dash=None, marker=False):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    m = ' marker-end="url(#arr)"' if marker else ""
    return f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{stroke}" stroke-width="{w}"{d}{m}/>'


ARROW = ('<defs><marker id="arr" markerWidth="10" markerHeight="10" refX="9" refY="3" orient="auto">'
         '<path d="M0,0 L9,3 L0,6 z" fill="#333"/></marker></defs>')
BLUE, RED, GRAY, GREEN = "#4f81bd", "#c0504d", "#bbbbbb", "#6aa84f"

# 図A: 値をいつまで持っておくか（補助量子ビットの寿命）
b = [text(330, 24, "値をいつまで持っておくか（補助量子ビットの使われ方）", size=15, weight="bold")]
steps = 8
x0, sw = 150, 55


def panel(y, title, bars):
    p = [text(20, y - 10, title, anchor="start", weight="bold")]
    for t in range(steps):
        p.append(text(x0 + t * sw + sw / 2, y + 4, f"t{t+1}", size=11, fill="#888"))
    for i, (q, segs) in enumerate(bars):
        yy = y + 14 + i * 30
        p.append(text(x0 - 10, yy + 15, q, anchor="end"))
        for (s, e, lab, col) in segs:
            p.append(rect(x0 + s * sw + 2, yy, (e - s) * sw - 4, 22, col))
            p.append(text(x0 + (s + e) * sw / 2, yy + 15, lab, fill="white", size=12))
    return p


b += panel(60, "Bennett型：全部計算してから、最後にまとめて逆計算", [
    ("補助1", [(0, 8, "a = x0∧x1（最後まで持っておく）", GRAY)]),
    ("補助2", [(1, 8, "b = a∧x2（最後まで持っておく）", GRAY)]),
    ("補助3", [(3, 8, "c = x3∧x4（最後まで持っておく）", GRAY)]),
])
b += panel(200, "すぐ解放：最後に使われたら測定で0に戻して、次のANDに使い回す", [
    ("補助1", [(0, 2, "a", BLUE), (3, 8, "c = x3∧x4（再利用）", GREEN)]),
    ("補助2", [(1, 8, "b = a∧x2（出力まで必要）", BLUE)]),
])
b.append(text(x0 + 2 * sw + 27, 290, "↑ aはbの計算で最後に使われるので、ここで測定して解放", size=12, fill=RED))
b.append(text(330, 318, "参照カウント（あと何回使われるか）が0になったら解放。まだ使う値はピン留めして解放しない", size=12, fill="#555"))
open(os.path.join(out, "fig_idea_lifetime.svg"), "w").write(svg(660, 335, b))

# 図B: クリティカルパスでは無理にまとめない
b = [ARROW, text(330, 24, "クリティカルパスでは無理にまとめない", size=15, weight="bold")]
nodes = {  # name: (x, y, critical)
    "n1": (110, 90, True), "n2": (110, 200, False),
    "n3": (260, 90, True), "n4": (260, 200, False),
    "n5": (410, 90, True), "out": (560, 140, True),
}
edges = [("n1", "n3"), ("n3", "n5"), ("n5", "out"), ("n2", "n4"), ("n4", "out"), ("n1", "n4")]
for a_, c_ in edges:
    xa, ya, ca = nodes[a_]; xc, yc, cc = nodes[c_]
    crit = ca and cc
    b.append(line(xa + 32, ya, xc - 34, yc, stroke=RED if crit else "#888", w=3 if crit else 1.5, marker=True))
for n, (x, y, crit) in nodes.items():
    col = RED if crit else BLUE
    b.append(f'<circle cx="{x}" cy="{y}" r="30" fill="white" stroke="{col}" stroke-width="3"/>')
    b.append(text(x, y + 5, "出力" if n == "out" else "AND"))
b.append(text(260, 52, "クリティカルパス（余裕なし）：まとめずに普通に解放", fill=RED, size=12))
b.append(text(185, 252, "余裕（スラック）あり：XORでまとめて逆計算してOK", fill=BLUE, size=12))
b.append(text(330, 285, "余裕 ＝ 一番遅くてもいいタイミング（ALAP）− 一番早く計算できるタイミング（ASAP）", size=12, fill="#555"))
b.append(text(330, 305, "まとめると測定→CZ補正の待ちが入るので、余裕のないところでまとめるとT-depthが伸びる", size=12, fill="#555"))
open(os.path.join(out, "fig_idea_slack.svg"), "w").write(svg(660, 320, b))

# 図C: CZの数に上限をつける
b = [text(330, 24, "1回の測定あたりのCZの数に上限をつける", size=15, weight="bold")]
b.append(text(165, 55, "上限なし", weight="bold"))
b.append(rect(130, 70, 70, 34, "#333"))
b.append(text(165, 92, "測定", fill="white"))
for i in range(12):
    x = 40 + i * 22
    b.append(line(165, 104, x + 8, 160, stroke=RED, w=1))
    b.append(rect(x, 160, 16, 16, RED, rx=2))
b.append(text(165, 200, "1回の測定に大量のCZが集中", size=12))
b.append(text(165, 218, "（voterでは1回に477,797個）", size=12, fill=RED))
b.append(text(495, 55, "上限4", weight="bold"))
for g in range(3):
    cx = 395 + g * 100
    b.append(rect(cx - 30, 70, 60, 34, "#333"))
    b.append(text(cx, 92, "測定", fill="white"))
    for i in range(4):
        x = cx - 38 + i * 20
        b.append(line(cx, 104, x + 8, 160, stroke=BLUE, w=1))
        b.append(rect(x, 160, 16, 16, BLUE, rx=2))
b.append(text(495, 200, "まとめる範囲を分けて、1回あたり4個まで", size=12))
b.append(text(495, 218, "そのぶん測定の回数と、持っておく量子ビットは増える", size=12, fill="#555"))
open(os.path.join(out, "fig_idea_czcap.svg"), "w").write(svg(660, 235, b))

# 図D: 悪くなりそうなときはまとめない（ゲートキーパー）
b = [ARROW, text(330, 24, "悪くなりそうなときはまとめない（ゲートキーパー）", size=15, weight="bold")]
boxes = [
    (60, "XORでまとめられそうなANDの組", "#eeeeee"),
    (130, "まだ後で使う値（ピン留め）が含まれていない？", "#dde7f3"),
    (200, "XORのつながりは3つ以上ある？", "#dde7f3"),
    (270, "必要なCZは上限（4組）以内？", "#dde7f3"),
    (340, "XORでまとめて1回の測定で逆計算", "#d9ead3"),
]
for (y, t, col) in boxes:
    b.append(rect(170, y - 22, 320, 34, col, stroke="#888"))
    b.append(text(330, y, t))
for i in range(len(boxes) - 1):
    b.append(line(330, boxes[i][0] + 12, 330, boxes[i + 1][0] - 24, marker=True))
    if i >= 1:
        b.append(text(345, boxes[i][0] + 30, "はい", anchor="start", size=11))
for (y, _, _) in boxes[1:4]:
    b.append(line(490, y - 5, 540, y - 5, marker=True))
    b.append(text(515, y - 10, "いいえ", size=11))
b.append(rect(545, 115, 100, 180, "#f4cccc", stroke="#888"))
b.append(text(595, 190, "まとめずに", size=12))
b.append(text(595, 208, "1個ずつ", size=12))
b.append(text(595, 226, "すぐ解放", size=12))
open(os.path.join(out, "fig_idea_gatekeeper.svg"), "w").write(svg(660, 370, b))
print("ok")
