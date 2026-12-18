"""Make English versions of the generated SVG figures by replacing labels.
Usage: python3 -I translate_figs.py <images_dir>   (writes *_en.svg next to the originals)"""
import os, sys

T = {
 "fig_idea_lifetime.svg": [
  ("値をいつまで持っておくか（補助量子ビットの使われ方）", "How long to keep each value (how ancillas are used)"),
  ("Bennett型：全部計算してから、最後にまとめて逆計算", "Bennett-style: compute everything, then uncompute everything at the end"),
  ("a = x0∧x1（最後まで持っておく）", "a = x0∧x1 (held until the end)"),
  ("b = a∧x2（最後まで持っておく）", "b = a∧x2 (held until the end)"),
  ("c = x3∧x4（最後まで持っておく）", "c = x3∧x4 (held until the end)"),
  ("すぐ解放：最後に使われたら測定で0に戻して、次のANDに使い回す", "Release immediately: after its last use, reset by measurement and reuse for the next AND"),
  ("c = x3∧x4（再利用）", "c = x3∧x4 (reused)"),
  ("b = a∧x2（出力まで必要）", "b = a∧x2 (needed until output)"),
  ("↑ aはbの計算で最後に使われるので、ここで測定して解放", "↑ a is last used by b, so it is measured and released here"),
  ("参照カウント（あと何回使われるか）が0になったら解放。まだ使う値はピン留めして解放しない", "Release when the reference count (remaining uses) hits 0. Values still needed are pinned"),
  ("補助", "anc "),
 ],
 "fig_idea_slack.svg": [
  ("クリティカルパスでは無理にまとめない", "Don't force grouping on the critical path"),
  ("クリティカルパス（余裕なし）：まとめずに普通に解放", "Critical path (no slack): release normally, no grouping"),
  ("余裕（スラック）あり：XORでまとめて逆計算してOK", "Has slack: OK to group with XOR and uncompute together"),
  ("余裕 ＝ 一番遅くてもいいタイミング（ALAP）− 一番早く計算できるタイミング（ASAP）", "slack = latest allowed time (ALAP) − earliest possible time (ASAP)"),
  ("まとめると測定→CZ補正の待ちが入るので、余裕のないところでまとめるとT-depthが伸びる", "Grouping adds a wait for measure → CZ correction, so grouping without slack makes T-depth longer"),
  (">出力<", ">out<"),
 ],
 "fig_idea_czcap.svg": [
  ("1回の測定あたりのCZの数に上限をつける", "Cap the number of CZs per measurement"),
  ("上限なし", "No cap"), ("上限4", "Cap = 4"),
  ("1回の測定に大量のCZが集中", "Huge number of CZs on one measurement"),
  ("（voterでは1回に477,797個）", "(477,797 in one go on voter)"),
  ("まとめる範囲を分けて、1回あたり4個まで", "Split the group: at most 4 per measurement"),
  ("そのぶん測定の回数と、持っておく量子ビットは増える", "Costs more measurements and more qubits held"),
  (">測定<", ">measure<"),
 ],
 "fig_idea_gatekeeper.svg": [
  ("悪くなりそうなときはまとめない（ゲートキーパー）", "Don't group when it would make things worse (gatekeeper)"),
  ("XORでまとめられそうなANDの組", "A set of ANDs that could be grouped by XOR"),
  ("まだ後で使う値（ピン留め）が含まれていない？", "No values still needed later (pinned)?"),
  ("XORのつながりは3つ以上ある？", "XOR chain has 3 or more terms?"),
  ("必要なCZは上限（4組）以内？", "Needed CZs within the cap (4 pairs)?"),
  ("XORでまとめて1回の測定で逆計算", "Group by XOR, uncompute with one measurement"),
  (">はい<", ">yes<"), (">いいえ<", ">no<"),
  ("まとめずに", "Don't group:"), ("1個ずつ", "release each"), ("すぐ解放", "right away"),
 ],
 "fig_cz_sweep_sin.svg": [
  ("sin（最適化後）: CZ上限ごとの量子ビット増減（Eager型との比較）", "sin (optimized): qubit change per CZ cap (vs. Eager)"),
  ("上限なし", "none"),
  ("1回の測定あたりのCZの上限（下段はEager型に対するCZの数の倍率）", "CZ cap per measurement (bottom row: CZ count relative to Eager)"),
 ],
}
d = sys.argv[1]
import re
for name, pairs in T.items():
    s = open(os.path.join(d, name), encoding="utf-8").read()
    for a, b in pairs:
        if a not in s: raise SystemExit(f"{name}: missing {a!r}")
        s = s.replace(a, b)
    left = re.findall(r"[぀-ヿ一-鿿]+", s)
    if left: raise SystemExit(f"{name}: untranslated {left}")
    open(os.path.join(d, name.replace(".svg", "_en.svg")), "w", encoding="utf-8").write(s)
print("ok")
# fig_proposal_mapping_en.svg wraps the thesis PNG and covers its one Japanese label
# ("回路合成") with English text; see the build notes in the README.
