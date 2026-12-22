# I re-checked my 2021 quantum circuit synthesis thesis with an LLM

## Intro
Hi, it's been a while.

I got married last year, and this December I gave my wife a Lindt chocolate advent calendar. She turned out to be picky about the flavors, so I'm eating about half of it myself lol

This time I dug up the undergraduate thesis I submitted in 2021. I went back over it with an LLM (a large language model, the kind of AI behind ChatGPT and Claude), and the idea I thought was the main one back then turned out to matter much less than I believed. So I'm writing it up here as a kind of memorial for the thesis.

The thesis was about reducing the number of ancilla qubits in quantum circuits without increasing the number of T gates, and its results table says "up to about 60% fewer ancillas."
But I always had a nagging feeling that the code had bugs in it.
These days having AI write code for you is pretty normal, so I thought: while I'm re-checking it, maybe an LLM can also squeeze some interesting results out of circuit optimization? And I gave it a try.

The results weren't as good as I hoped, but as a grown-up's summer-vacation project it was a lot of fun.

I'm sure some of my understanding of quantum circuit synthesis is wrong or rough, so please go easy on me. (If you spot mistakes, though, I'd like to hear about them and fix them.)

A note on language: I'm Japanese and this post was originally written in Japanese. The English version was translated with help from an LLM.

## What the thesis did
First, a quick summary of what the thesis was about.

Quite a few quantum algorithms use classical logic as a building block. Shor's factoring algorithm is mostly multiplication and modular reduction, Grover's search needs a circuit (an oracle) that checks whether an input satisfies some condition, and simulations in quantum chemistry and elsewhere sometimes compute functions like sin or sqrt to decide rotation angles.
These computations have to run on inputs that are in superposition, so you can't hand them off to a normal CPU. They have to be built as quantum circuits.

When you run classical logic (say, a circuit that approximates sin) on a quantum computer, the circuit has to be reversible. Reversible means you can uniquely recover the inputs from the outputs.
A classical AND doesn't let you tell what the inputs were when the output is 0, so you can't use it as is. In a quantum circuit you keep the inputs as they are and write the result of the AND to a separate qubit. The qubits that hold these results are the ancilla qubits.

On top of that, if you want to reuse an ancilla for another computation, you have to retrace the computation backwards and bring it back to 0. This is called uncomputation.

![Compute, copy out the result, then uncompute back to 0](../images/fig_reversible_uncompute.png)

On an error-corrected quantum computer, logical qubits are very precious, so how far you can cut down these ancillas matters.

### How circuits are evaluated
Quantum circuits are mostly compared on these numbers:

- Qubit count: what I wanted to reduce
- T-count: the number of T gates
- T-depth: the number of layers of T gates that can't run in parallel. A rough proxy for run time

The T gate is the troublemaker here. It is an expensive operation.
On an error-corrected quantum computer, Clifford gates such as CNOT, H and CZ are relatively cheap, but a T gate can't be executed directly. You make a special state called a magic state somewhere else and consume it to apply the gate. The factories that make magic states take up a lot of space and time, so the cost of a quantum circuit is usually measured by its number of T gates.

I looked up how expensive it is:

- Around 2021, when I wrote the thesis, the common understanding was that a T gate costs a few hundred times a Clifford gate. [The 2017 review by Campbell et al.](https://arxiv.org/abs/1612.07330) puts it at about that
- But in 2019 [Litinski reworked how factories are built](https://arxiv.org/abs/1905.06903) and estimated that the factory part alone can come down to a few to about ten times a logical CNOT depending on conditions, and to about one logical CNOT in extreme settings (I didn't know this at the time...)
- In 2024 Gidney et al. at Google proposed [magic state cultivation](https://arxiv.org/abs/2409.17595). Reportedly a magic state now costs about one CNOT of the same reliability, and a full T gate about two CNOTs

The numbers vary a lot with how you estimate them, but T has gotten much cheaper in five years. It's still more expensive than a Clifford gate, though, so reducing T is still the baseline.

There are also metrics I didn't see much five years ago. They come up later in this post, so here they are:

- M-depth: the number of layers of measurements. Each next step waits for a measurement result, so this affects waiting time
- Spacetime volume: number of qubits × run time. How much space and time you use
- Active Volume: [a concept Litinski and coworkers proposed in 2022](https://arxiv.org/abs/2211.15465). It counts only the volume that is doing computation

This time I estimated them like this. (All of these are simple formulas I wrote for this project, not numbers from real hardware.)

- M-depth: how many "measure, look at the result, correct" steps are chained. Each step costs the time it takes for the measurement result to come back (the reaction time), so more steps means slower
- Run time and spacetime volume: I set one layer of T gates to 10 µs and the reaction time to 1, 10 or 50 µs, computed the time to run the circuit in dependency order, and multiplied it by the number of qubits to get the spacetime volume. There is also a version where each CZ correction takes 10 µs and they run one after another. The spacetime volume later in this post is that version
- Active Volume: the idle time of qubits that aren't doing anything is not counted, and a fixed size per operation is summed up. Here I used 35 per AND (with magic state factories) or 20 (with cultivation), 2 per CNOT, and 1 per CZ and per measurement

### Computing and uncomputing an AND
If you build a quantum circuit from a logic network made of only ANDs and XORs (an XAG, XOR-AND-Inverter Graph), each AND needs one ancilla qubit, and computing an AND takes four T gates.

![Computing an AND (4 T gates)](../images/fig_and_compute_4t.png)

For the uncomputation, there's a trick. With [Gidney's method (2018)](https://arxiv.org/abs/1709.06648), all you need is a measurement and a correction with one CZ gate. No T gates.

![Uncomputing an AND with a measurement (no T gates)](../images/fig_and_uncompute_mbu.png)

### What the thesis proposed
The goal of the thesis was to reduce ancilla qubits while adding as few T gates as possible. To do that, I extended Gidney's method and did these two things:

1. Uncompute several ANDs connected by XOR (for example `(a∧b) ⊕ (c∧d)`) together, with a single measurement. The correction is just a handful of CZs
2. While building the circuit from the bottom up, uncompute each AND with a measurement as soon as it's no longer used, and reuse the freed ancilla for the next AND

I found the first one while playing around with Qiskit when I was looking for a thesis topic, and back then I thought of it as the main contribution.

![Uncomputing ANDs connected by XOR together](../images/fig_xor_mbu.png)

<details>
<summary>Aside: why can they be uncomputed together? (click to open)</summary>

Let's check with the example x₀x₁ ⊕ x₂x₃.
Write |A₀⟩ for the superposition of inputs where this value is 0, and |A₁⟩ for the inputs where it's 1. Then the state with the result in the ancilla is

```text
|A₀⟩|0⟩ + |A₁⟩|1⟩
```

Applying an H gate to the ancilla gives (dropping normalization)

```text
|A₀⟩|0⟩ + |A₁⟩|1⟩  --H-->  (|A₀⟩ + |A₁⟩)|0⟩ + (|A₀⟩ - |A₁⟩)|1⟩
```

Now measure the ancilla. If you get 0, the inputs are back in their original state |A₀⟩ + |A₁⟩, and the uncomputation is done.

If you get 1, you have |A₀⟩ - |A₁⟩: only the inputs where the value is 1 have their phase flipped. The ancilla can be reset to 0 with an X gate, so all that's left is to fix this phase.
Per input, the flipped phase splits as

```text
(-1)^(x₀x₁ ⊕ x₂x₃) = (-1)^(x₀x₁) × (-1)^(x₂x₃)
```

(-1)^(x₀x₁) is exactly the phase a CZ gate on x₀ and x₁ applies, so a CZ on x₀, x₁ and another on x₂, x₃ puts everything back.

(In the thesis I wrote out all 16 basis states and applied the CZs one by one to check lol)

With more terms, x₀x₁ ⊕ x₂x₃ ⊕ …, you just need one CZ per term.
A single-variable term like in x₀x₁ ⊕ x₂ needs a Z gate, and a product of three variables like in x₀x₁ ⊕ x₂x₃x₄ needs a CCZ gate. A CCZ costs T gates, so in the thesis I didn't group terms when a product of three variables showed up.

</details>

Put the two together and you get a circuit like this:

![A circuit synthesized with the proposed method](../images/fig_proposal_mapping_en.svg)

The thesis algorithm implemented the second idea with two rules: "uncompute a value as soon as nothing uses it anymore," and "don't pick a value that's still needed later as the target that an XOR result is written into (so it doesn't get overwritten by accident)."

![How long to keep each value](../images/fig_idea_lifetime_en.svg)

In 2021 I implemented and evaluated this on top of [caterpillar](https://github.com/gmeuli/caterpillar).
caterpillar is a C++ library developed at a lab at EPFL for generating large quantum circuits for logic functions. You give it a logic network (an XAG, for example) and it outputs a quantum circuit that computes it.
The strategy for what to compute in which order and where to uncompute is pluggable, and for the thesis I implemented one more strategy.

The baseline was the Bennett-style synthesis that ships with caterpillar: compute everything first, then uncompute everything.
For benchmarks I used the EPFL combinational benchmark suite. It has arithmetic circuits such as an adder, a barrel shifter (bar), division (div), a multiplier, sin, sqrt, square, and max, and control circuits such as an arbiter, cavlc (a variable-length coder used in video coding), a decoder, an i2c controller, int-to-float conversion (int2float), a priority encoder, a router, and a majority voter (voter). The thesis used versions of these optimized for the minimum number of ANDs ([lsils/date2020_experiments](https://github.com/lsils/date2020_experiments)) as input.

Across these 20 circuits, cavlc for example went from 405 qubits to 145 (0.36×), with the same number of T gates.

Back then I was thrilled: "60% fewer!!"
Now for the part five years later.

By the way, I'm a Japanese engineer and now work at a company that runs a Japanese e-commerce site. Lately I've been working on improving releases for a service aimed at large enterprises. So on quantum computing I knew nothing about the last five years of progress, and this was a second attempt with an LLM teaching me along the way.

## Starting by fixing the old code
The old code was still on GitHub, so I started by handing it to an LLM and having it read it.
As I suspected, it pointed out several bugs...

- The grouped XOR uncomputation was unfinished: the X gate that resets the ancilla to 0 when the measurement result is 1 was missing
- Linear terms of the grouped expression (the Z corrections) were dropped
- Phases on complemented (NOT) edges weren't handled
- An assert in the dependency check that kept firing had been commented out to get past it (me back then...)
- caterpillar's T-counting function didn't account for ancillas reset by measurement, and undercounted T

So the bugs I'd been worried about were really there lol

## Ideas I tried
Fixing the program was a given, but I also tried a bunch of ideas I had mentioned in the thesis but couldn't build back then for lack of time and skill, discussing them with the LLM as I went.
(These discussions were what I learned the most from this time.)

### Don't force grouping on the critical path
Grouped uncomputation has to wait from the measurement until the CZ corrections, so it can make the T-depth longer.
To avoid that, I made it compute, from the logic graph, when each node's value is needed, by when it has to be made, and when it's safe to release.
Concretely, for each node it takes the earliest and latest possible times (ASAP/ALAP), gets the slack from them, delays synthesis of nodes with slack, and doesn't group on the critical path where there is no slack. The aim is to group only where it doesn't make the critical path worse.
(For grouped XORs, it also tracks the grouped contents as a quadratic expression and computes the CZ corrections needed at measurement time from it.)

![Don't force grouping on the critical path](../images/fig_idea_slack_en.svg)

### Rewriting the XAG to group more
To increase the number of ANDs that can be grouped into one measurement, I also added passes that rewrite the XAG:

- Rewiring XORs: flatten multi-level XORs into one, cancel anything that appears twice (x ⊕ x = 0), and place ANDs that aren't used anywhere else next to each other. This makes the chains of ANDs that one measurement can group longer
- Reordering the computation: compute the light parts first so the number of ancillas held at once doesn't grow too large
- Factoring ANDs: pull out shared inputs. For example (a∧b) ⊕ (a∧c) = a∧(b ⊕ c) removes one AND (4 fewer T gates and one fewer ancilla)

The single-AND rewrites that come up later are the same family. For example (a∧b) ⊕ ((a⊕b)∧c) = ((a⊕b)∧(a⊕c)) ⊕ a (the adder carry) and the MUX (s∧a) ⊕ (¬s∧b) = (s∧(a⊕b)) ⊕ b turn a two-AND expression into a single AND.

### Capping the number of CZs
When I tried the EPFL voter circuit, I got a circuit with 477,797 CZs attached to a single measurement lol (recounting gave the same number)
That's obviously not realistic, so I added a cap on the number of CZs per measurement. (The CZ discussion later in the post comes back to this.)

![Capping the number of CZs](../images/fig_idea_czcap_en.svg)

### Also clearing cubic terms by measurement (dropped)
Cubic terms, like a product of three ANDs, need a CCZ gate for the correction, which costs T gates. I built an option to do this locally, but after looking into it, an existing method that builds a three-input AND with six T gates (Yu et al., 2025) was better, so I dropped it.

### Don't group when it would make things worse
I added a check (a gatekeeper) that falls back to plain uncomputation when the XOR chain is short or the CZs would grow too much.

![Don't group when it would make things worse](../images/fig_idea_gatekeeper_en.svg)

### Metrics for error-corrected quantum computers
Besides T-count, I also had it compute measurement depth (M-depth), run time taking into account how long measurement results take to come back (1/10/50 µs), spacetime volume, and so on.

With all of this in, it got to an average of 26% fewer qubits than Bennett-style across 17 EPFL circuits.

## Looking only at the effect of grouping XORs
From here, though, things were harder than I expected.
We went back and forth about 99 times, and when I had the LLM run a critical-review-and-improve loop, the conclusion flipped about four times lol

| | Comparison | Conclusion at the time |
|---|---|---|
| 1 | Against Bennett-style (17 EPFL circuits) | 26% fewer qubits on average!! |
| 2 | Against a version with only the XOR grouping removed (Eager) | XOR grouping adds only 0.6 points on average (5.4 points even for sin, the largest)... |
| 3 | Focus on comparator and range-check circuits | −23.6% on a 32-bit comparator, −27.8% on a range check. There's a use case! |
| 4 | Rewrite comparators etc. into single-AND form first, then compare | Zero difference on all 7 comparator-style circuits |

(All numbers in the table were later recounted with a separate implementation.)

There are two reasons it finally settled at 0%.

The first is the comparison. If you take the thesis method and remove only the "group XORs and uncompute together" part, so each AND is just released as soon as it's used up (I'll call this Eager), the difference almost disappears.
The qubit savings came mainly from the second idea, "release immediately and reuse," and XOR grouping was adding almost nothing on top.

The second is that comparators and MUX circuits can be rewritten from two ANDs into one. Once you do that, there's nothing left to group with in the first place.
For a 32-bit comparator, for example, the thesis method (keeping two ANDs) gives 97 qubits and 252 T gates. Rewriting to a single AND and building it with Eager gives 96 qubits and 128 T gates. About the same qubits, half the T... At that point grouping XORs is pretty much pointless.

But when the numbers change this many times, you start doubting whether the evaluation code itself is right. Honestly, I wasn't sure I could trust any of it.

## Recounting with a separate implementation
I built a way to recount, separate from the evaluation code:

1. Export the synthesized circuits as QASM (a text format for quantum circuits)
2. Read them with a separately written Python script and count qubits, T gates, CNOTs and measurements
3. Check by simulation that each circuit computes the right function and returns its ancillas to 0 (small circuits with a state vector, down to the phase; large circuits by checking each measurement's phase correction one by one)

I counted 636 circuits in total, and all of them matched.
The 7,328 places in the large circuits that use grouped uncomputation all had correct phase corrections, too.

Thinking the checker might just be too lenient, I also tried circuits with one correction CZ removed and with an extra Z added, and it caught them properly.

The evaluation code's numbers were right.

## Summary of the re-verification
Now that I knew the evaluation code's numbers were right, I looked again at what the thesis's "up to about 60% fewer ancillas" was made of, using cavlc, the circuit with the biggest reduction.

| Synthesis method | Qubits | T-count | T-depth |
|---|---|---|---|
| Bennett-style (the thesis baseline) | 405 | 1576 | 110 |
| Eager (just release immediately and reuse) | 136 | 1576 | 160 |
| Thesis method (+ grouped XOR release) | 135 | 1576 | 153 |

All values are from the rewritten code and were recounted with the separate implementation.

It goes from 405 to 135 without increasing T-count, so the thesis's goal, "reduce ancillas without increasing T," was achieved. The trade-off is a longer T-depth, which I also wrote about in the thesis at the time.

Looking inside, though, almost all of the drop from 405 to 136 came from the second idea, "release each AND as soon as it's used up and reuse it."
The XOR grouping I thought was the main idea contributed only the step from 136 to 135, one qubit...

caterpillar has had a strategy named "eager" since 2019. So I wondered whether the second idea was already existing work too, and read the code. It turned out to be quite different:

- caterpillar's eager only starts uncomputing when an output has been computed. Values that are no longer needed partway through are held until it reaches an output
- It also uses a new ancilla for every XOR

For a circuit like the 32-bit comparator, which has a single output at the very end, almost nothing gets released along the way. When I compared them, caterpillar's eager used 189 qubits, and the thesis approach (write XORs into existing qubits, release each AND by measurement right when it's used up) used 127 qubits (without the XOR grouping).

I think "release immediately and reuse" was not in caterpillar's existing strategies, and it's the part of the thesis that worked.

## Small wins for the proposed method
Not everything disappeared, though. On some EPFL circuits, even after reducing the AND count, grouped uncomputation still saved a few qubits. At first I saw −5.5% on sin, −1.7% on voter, and −1.1% on sqrt, with no increase in T.

To check whether this really holds, I ran the same comparison after an optimization that reduces the AND count further. Another problem turned up here.

### The optimization was breaking circuits
The heavy optimization code the LLM wrote didn't work as is.
After I got it running, the AND count of sin dropped from 2603 to 1823. 30% fewer.

Before celebrating, I checked all inputs exhaustively (2^24 of them), and all 24 outputs differed from the original circuit...

I changed it to apply the optimization steps one at a time, check each time that it's still the same function as the original, and keep only the ones that are. With that, sin goes from 2603 to 1993. I verified exhaustively that this one computes the same function.

### Trading for CZs
Comparing on the optimized sin, the qubit reduction grew to about −10%. But look at the breakdown:

| | T-count | CZ corrections | Qubits |
|---|---|---|---|
| Eager | 7,972 | 1,972 | 1,990 |
| Thesis method | 7,972 | 58,998 | 1,782 |

The CZs grew to more than seven times the T-count. There was even a spot with 7,012 CZs on one measurement lol

One CZ is much cheaper than one T. T gates are expensive because the factories that make magic states take space and time, and a CZ doesn't need one.
Still, with the surface code on superconducting hardware, a single CZ should take about as long as a single T. On top of that, these CZs can only be applied after seeing the measurement result, and they concentrate on the same qubits, so they're hard to parallelize. Line up tens of thousands of them and in total they cost more than the T gates. (In fact, with the cost formulas I wrote for this project, the spacetime volume came out about 4× larger.)

![Qubit change and CZ count on sin for each CZ cap](../images/fig_cz_sweep_sin_en.svg)

Capping CZs at 16 per measurement made the gain on sin disappear, and it used more qubits than Eager.
On voter, cavlc, div and square, adding a few percent to about 50% more CZs reduces qubits by 1–4%. That's about all the gain there is.

My guess is that this method only wins on a machine where logical qubits are the scarcest resource and CZs are nearly free.
This apparently depends a lot on the type of quantum computer, so I put a rough summary of what I found below. (I haven't been able to follow five years of progress, so apologies if any of it is wrong.)

| Platform | How qubits connect | How CZ between logical qubits is done |
|---|---|---|
| Superconducting (Google, IBM, etc.) | Fixed on the chip, nearest neighbors only | Lattice surgery connects them. Takes roughly code-distance rounds of error correction each time, and needs space in between |
| Neutral atoms (QuEra, Atom Computing, etc.) | Atoms are held by lasers and can be moved | Move a whole logical-qubit block next to another and apply CZ to all the physical qubits at once (transversal CZ). Easy to do many pairs in parallel |
| Trapped ions (Quantinuum, etc.) | Ions are shuttled and rearranged, so any pair can connect | Like neutral atoms, transversal CNOT/CZ between code blocks is possible |

Roughly speaking, superconducting machines have fast cycles, but CZ between logical qubits is heavy and hard to parallelize. Neutral atoms and trapped ions can apply CZ in one shot and parallelize it easily, but moving atoms or ions makes each operation slow. Some estimates say a transversal CNOT on neutral atoms is 10–100× slower in wall-clock time than lattice surgery.

The XOR grouping here trades fewer qubits for tens of thousands more CZs, so on superconducting hardware those CZs pile straight onto the run time. On neutral atoms or trapped ions, the cost grows less with the number of CZs, so the qubit savings could win. But given that the operations themselves are slow and CZs on the same qubit can't run in parallel, you can't tell whether it pays off without estimating with real hardware numbers.

At least for superconducting setups, I decided there's almost no chance it wins, and the final code has this disabled by default.

## Was it new as of 2021?
After all this, I also wondered whether the method was even new at the time, so I looked into it a bit.
This is only as far as I could find. (It's not a proper survey.)

Measuring out a whole function and fixing up the phase seems to have already been used for uncomputing table lookups in [a 2019 paper by Berry, Gidney and coworkers](https://arxiv.org/abs/1902.02134).
The thesis's "group XORs and uncompute together" is the quadratic case of that. The correction is just CZs precisely because it's quadratic, so I think it's hard to call that alone new.

On the other hand, I couldn't find a paper from 2021 or earlier that evaluated, as a synthesis algorithm for XAGs, releasing each AND by measurement as soon as it's used up and reusing it to reduce qubits without increasing T.
[Meuli et al.'s 2019 work](https://arxiv.org/abs/1904.02121), also from EPFL, reduces qubits too, but without measurements, so T goes up. However, something effectively equivalent may already have been happening inside language toolchains, like Q#'s measurement-based AND, so I can't say for sure.

If T is now down to about two CNOTs, I did briefly wonder whether this research is meaningless now.
My take:

- Release immediately and reuse: release by measurement uses no T at all, so cheaper T doesn't hurt it. If anything, the cheaper T gets, the more qubit count matters relatively, so I think it still makes sense
- XOR grouping: it trades fewer qubits for a lot more CZs, so the smaller the gap between T and CNOT, the more the cost stands out

Also, in November 2026 a paper called MBUndo came out that automatically replaces uncomputation in arbitrary quantum circuits with measurements. Its goal is to reduce T, which is a bit different from the thesis, which wanted to reduce qubits.

## What I thought after doing this
A few notes, including some regrets.

The best thing I did was recount with a separate implementation. Running the same code again just gives you the same numbers, so that alone isn't verification. This time, thanks to the recount, I could confirm the evaluation code's numbers were right.

The regret is that I didn't evaluate the two parts of the proposal separately. In the thesis I only looked at "60% fewer overall compared with Bennett-style," so I never noticed that the XOR grouping I considered the main idea barely did anything. Comparing against a version without XOR grouping would have shown it...

With optimization, you have to check that it's still the same function. The sin circuit I was happy about at 30% fewer ANDs had every output wrong.

As for the LLM, taking its "I checked it" at face value is still scary. Still, the final numbers were right, so my impression is that it's quite usable as long as you can verify things some other way.

## Reproduction and limitations
The code and scripts are at [github.com/MaSuCcHI/xag-mbu-reverify](https://github.com/MaSuCcHI/xag-mbu-reverify). Roughly:

- `caterpillar/`: the rebuilt caterpillar. Contains the thesis method (`proposal2_mapping_strategy.hpp`) and the evaluation command (`caterpillar_eval`)
- `reverify/tools/`: C++ tools to export circuits as QASM, reproduce the 2021 T-counting, and run the AND-count optimization
- `reverify/scripts/`: Python scripts for recounting (circuit recount, state-vector checks, exhaustive equivalence checks, etc.) and shell scripts to run them in bulk
- `reverify/results/`: the raw data behind the numbers in this post

Any compiler that handles C++17 should do. All dependencies are bundled in caterpillar's `lib/`, so you only need to list the include paths.

```sh
cd caterpillar
INC="-I. -Iinclude -Ilib/mockturtle -Ilib/tweedledum -Ilib/kitty -Ilib/fmt \
  -Ilib/lorina -Ilib/rang -Ilib/json -Ilib/percy -Ilib/easy -Ilib/sparsepp \
  -Ilib/ez -Ilib/bill -Ilib/abcsat"
FLAGS="-std=c++17 -O2 -DDISABLE_NAUTY -DFMT_HEADER_ONLY"
g++ $FLAGS $INC tools/eval_cli/main.cpp -o caterpillar_eval
g++ $FLAGS $INC ../reverify/tools/export_circuits.cpp -o export_circuits
```

Run the evaluation by passing a benchmark list and a policy file:

```sh
./caterpillar_eval --batch benchmarks/manifest.json \
  --policy policies/hybrid_pol.json --output result.json
```

Some limitations:

- Correctness of the large circuits was checked with random inputs and per-measurement phase checks, not proven with a SAT solver
- Costs such as spacetime volume are estimates from simple formulas I wrote, not measured with a real hardware compiler
- The 2021 code was heavily rewritten, so I couldn't check the exact circuits it produced back then. For one circuit, bar, I couldn't reproduce the thesis's 764 qubits (the current code gives 1031)
- This work was done together with an LLM. Every number was regenerated by scripts, but those scripts were also written together with the LLM

## Wrapping up
The thesis's goal, cutting ancillas by 60% without increasing T, held up. But what was doing the work was almost entirely releasing each AND right after use and reusing it, and the XOR grouping I thought was the main idea only helps a little, on a machine where CZs are nearly free.

My hope that an LLM might produce interesting results didn't pan out, but I finally found out what the old bugs were after five years and got to try the ideas I couldn't finish back then, so it was plenty of fun as a grown-up's summer project. I feel like most of that nagging feeling is gone now.

The part that might have been new was the release-and-reuse one, but I don't think the undergrad me had the skills to push the implementation and evaluation further from there. (Well, I'll tell myself it was good enough for a 2021 undergraduate thesis.)

If I'd had an LLM like today's back then, I think even undergrad me could have gotten as far as I did this time. But I'd also have found out early that it doesn't lead to big improvements, so I might have cut my losses and moved to a different topic.

For undergrad and master's theses these days, implementing and verifying things must be much easier thanks to LLMs. But finding interesting ideas and topics probably got harder. I wonder what labs are like now.

Finally, thanks to my thesis advisor and everyone in the lab back then for all the advice and discussions. Five years later, I finally got to check my answers.

I'm sure there are plenty of mistakes and gaps in my explanations, so if anything bothers you, feel free to open an issue on the GitHub repo.

That's all. Thanks for reading!
