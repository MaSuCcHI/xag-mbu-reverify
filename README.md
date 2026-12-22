# xag-mbu-reverify

Re-verification of my 2021 undergraduate thesis on reducing ancilla qubits in
XAG-based quantum circuit synthesis with measurement-based uncomputation (MBU),
redone five years later with the help of an LLM.

- Article (English): [`blog/en/article.md`](blog/en/article.md)
- Article (Japanese): [`blog/ja/article.md`](blog/ja/article.md)
- Published at https://blog.kmidel.com/xag-mbu-reverify/ (Japanese: `/ja/`)
- Build the HTML into `site/` and copy it into the blog repo:
  `blog/scripts/publish.sh [path/to/blog-repo]`
  (uses `blog/scripts/build_html.py`; `docs/` only redirects the old github.io URL)

## Layout

| Path | Contents |
|---|---|
| `caterpillar/` | Fork of [gmeuli/caterpillar](https://github.com/gmeuli/caterpillar) (MIT) with the thesis mapping strategy (`include/caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp`) and the evaluation CLI (`tools/eval_cli`) |
| `reverify/tools/` | C++ tools: QASM export, the 2021 T-count reproduction, AND-count optimization |
| `reverify/scripts/` | Python / shell scripts for independent recounting, state-vector checks and equivalence checks |
| `reverify/results/` | Raw results behind every number in the article |
| `reverify/RESULTS.md` | Notes on the re-verification |
| `blog/` | Article, figures, and figure scripts |

## Build

Needs a C++17 compiler. All dependencies are vendored under `caterpillar/lib/`.

```sh
cd caterpillar
INC="-I. -Iinclude -Ilib/mockturtle -Ilib/tweedledum -Ilib/kitty -Ilib/fmt \
  -Ilib/lorina -Ilib/rang -Ilib/json -Ilib/percy -Ilib/easy -Ilib/sparsepp \
  -Ilib/ez -Ilib/bill -Ilib/abcsat"
FLAGS="-std=c++17 -O2 -DDISABLE_NAUTY -DFMT_HEADER_ONLY"
g++ $FLAGS $INC tools/eval_cli/main.cpp -o caterpillar_eval
g++ $FLAGS $INC ../reverify/tools/export_circuits.cpp -o export_circuits

./caterpillar_eval --batch benchmarks/manifest.json \
  --policy policies/hybrid_pol.json --output result.json
```

## License

- `caterpillar/` keeps its original MIT license (`caterpillar/LICENSE`, EPFL). The libraries vendored under `caterpillar/lib/` are as shipped by upstream caterpillar, each under its own license (mostly MIT; see the file headers).
- Everything else in this repository is MIT licensed (`LICENSE`).
