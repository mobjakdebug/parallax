# Parallax benchmarks

[Home](../README.md) · [Move decisions](#north-decisions) · [Matches](#north-against-arc) · [External opponents](#external-opponents) · [Repetition](#repetition-positions) · [Build and test guide](../docs/GUIDE.md) · [Research notes](../EXPERIMENTS.md)

Run these commands from the repository root. The current build is `north`. Its control is `arc` (commit `7572bce`). The earlier comparisons use `meridian` and the original engine, `base`. To replay a match or rescore a decision table, you can skip `make` and use just Python 3.10+ and the `chess` package.

```sh
make -j2 native
python3 -m venv .venv
.venv/bin/python -m pip install chess
```

With Git history available, build the controls in separate directories. Use the same CPU and compiler. The last two commands are only needed for the older comparisons; `meridian` uses the same engine sources and Makefile in commits `e0cab9b` and `788abc5`.

```sh
git worktree add --detach ../parallax-arc 7572bce
make -C ../parallax-arc -j2 native
git worktree add --detach ../parallax-meridian e0cab9b
make -C ../parallax-meridian -j2 native
```

Use `../parallax-meridian/parallax` wherever the commands below show `/path/to/meridian`. For the provenance of the new network, see [Full-strength weights](../docs/GUIDE.md#full-strength-weights).

## Search speed and move generation

```sh
./parallax perft 4
./parallax bench 12
python3 tools/speed.py ./parallax --depth 12 --runs 5
```

`perft 4` counts **197,281** legal sequences from the initial position. `bench 12` searches eight positions with one worker. The Linux x86-64 native build (GCC 13.3.0, AMD EPYC 7571) produced the following reference trace:

| Position in [the suite](../src/main.cpp) | Best move | Nodes |
| ---: | --- | ---: |
| 1 | `e2e4` | 80,639 |
| 2 | `e2a6` | 228,178 |
| 3 | `b4f4` | 94,345 |
| 4 | `c3d5` | 109,191 |
| 5 | `a1b1` | 110,679 |
| 6 | `c8c1` | 55,181 |
| 7 | `a2a3` | 183,490 |
| 8 | `a3a4` | 217,429 |
| **Total** | | **1,079,132** |

`tools/speed.py` reports median wall-clock and process CPU throughput. To compare two executables, supply both paths before `--depth`. It alternates the run order and reports whether the moves and node counts agree. Record your CPU, compiler, build flags and workload when comparing speeds.

### Measured throughput changes

The earlier CPU study used previously reserved positions from openings, middlegames and endings. It compared `meridian` to `rampart` with the same search trees. Both engines ran on the same logical CPU with one thread and a cleared hash. Each block contained 24 positions. Ratios are geometric means over blocks; times are totals. See [search cost](../EXPERIMENTS.md#search-cost) for the subsequent measurements.

| Positions | Nodes each | Hash | Control CPU | Release CPU | Speed ratio (approx. 95% interval) |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 288 | 100,000 | 32 MiB | 35.412 s | 32.232 s | **1.099×** (1.087–1.110) |
| 192 | 40,000 | 8 MiB | 9.271 s | 8.702 s | **1.065×** (1.054–1.077) |

These figures describe the test host. The samples and budgets differ, so the rows cannot isolate the effect of hash size. The eight-position benchmark above is a separate, portable check.

## Puzzle accuracy

```sh
.venv/bin/python tools/puzzles.py --engine ./parallax --nodes 25000 --output build/puzzles.tsv
diff -u benchmarks/puzzles-north-25000.tsv build/puzzles.tsv
```

The [500 Lichess positions](../tests/puzzles.tsv) include the FEN after the opponent's move. The engine gets a fresh 8 MiB hash, one thread and at most 25,000 nodes. A solve requires the annotated first move. A different winning move still counts as a miss. The [reference output](puzzles-north-25000.tsv) records every answer, move, depth and node count. `diff` is silent on an exact match.

| Puzzle rating | [Arc](puzzles-25000.tsv) | [North](puzzles-north-25000.tsv) |
| --- | ---: | ---: |
| 800–1199 | 99 / 100 | 100 / 100 |
| 1200–1599 | 100 / 100 | 100 / 100 |
| 1600–1999 | 97 / 100 | 97 / 100 |
| 2000–2399 | 95 / 100 | 98 / 100 |
| 2400–2799 | 91 / 100 | 90 / 100 |
| **All** | **482 / 500 (96.4%)** | **485 / 500 (97.0%)** |

Seventeen first moves changed: nine gains, six losses and two different misses. This public set is development data. The historical [strict comparison](../EXPERIMENTS.md#direct-comparison-with-the-original-engine) excludes two positions after an overlap audit, giving 477/498 for `meridian` and 471/498 for `base`.

## North decisions

The [North decision table](decisions-north-9000.tsv) contains 1,000 puzzles and 600 game histories. The columns and scoring rules match the older comparison below. Here `control` is `arc`, `candidate` is `north`, and `fN` means the Nth packed **March 2026** game. Each position gets a new 8 MiB hash. The script checks the annotated puzzle answers, both engines' moves and node counts, and optionally the judgments on game disagreements.

```sh
.venv/bin/python tools/score_decisions.py benchmarks/decisions-north-9000.tsv
.venv/bin/python tools/score_decisions.py benchmarks/decisions-north-9000.tsv \
  --control ../parallax-arc/parallax --candidate ./parallax
```

To repeat the judgments, add `--judge /path/to/stockfish` using the Stockfish 16 build specified below. See [sample construction and results](../EXPERIMENTS.md#north-confirmation).

North solved **880/1,000** versus Arc's **871/1,000** (58 gains, 49 losses). On the 600 game histories Stockfish preferred North 124 times and Arc 84 times, with 16 ties and 376 identical moves. The mean difference was **+7.952 ± 1.899 cp** for North (paired standard error). To check the March source, pass `--games` with the March archive packed using `build/pack`.

### Check the March source

The published positions suffice for replay. To verify them against the original games, take the first 48 MiB of the March 2026 standard rated PGN **before decompression**. The archive prefix ends inside a line; pass only complete lines to the packer. The following commands use `curl`, Python's `zstandard` package and the normal little-endian build. Use a fresh output path.

```sh
make ARCH=-march=native build/pack
.venv/bin/python -m pip install zstandard
curl -fsSL --range 0-50331647 --max-filesize 50331648 \
  https://database.lichess.org/standard/lichess_db_standard_rated_2026-03.pgn.zst -o build/march.zst
.venv/bin/python - <<'PY'
import hashlib, io, pathlib, subprocess, zstandard
source = pathlib.Path('build/march.zst')
assert hashlib.sha256(source.read_bytes()).hexdigest() == 'd021103448130d05e81bee0ec8e2c047a90f826959f1771a1c807c490e881517'
target = pathlib.Path('build/march.games')
with source.open('rb') as src, zstandard.ZstdDecompressor().stream_reader(src) as stream:
    with subprocess.Popen(['build/pack', target], stdin=subprocess.PIPE) as pack:
        for line in io.BufferedReader(stream):
            if line.endswith(b'\n'):
                pack.stdin.write(line)
        pack.stdin.close()
        assert pack.wait() == 0
assert hashlib.sha256(target.read_bytes()).hexdigest() == '91aa454711f0f9491fd758ae7ded9d3aff407b476bc7b024b1fdf85b8037015f'
PY
.venv/bin/python tools/score_decisions.py benchmarks/decisions-north-9000.tsv --games build/march.games
.venv/bin/python tools/score_endings.py benchmarks/endings-north-8000.tsv --games build/march.games
```

## Replay the 9,000-node comparison

The [Arc decision table](decisions-9000.tsv) contains **2,000 puzzles and 750 game histories** from [Lichess](https://database.lichess.org/). The first command checks the positions, legal choices and paired scores. The second also runs `arc` on all 2,750 inputs and checks every first move and node count. Add `--control /path/to/meridian` to replay the previous build too.

```sh
.venv/bin/python tools/score_decisions.py benchmarks/decisions-9000.tsv
.venv/bin/python tools/score_decisions.py benchmarks/decisions-9000.tsv --candidate ../parallax-arc/parallax
```

Both builds solved **1,708/2,000** puzzles (34 gains, 34 losses). On the game histories they disagreed 112 times. Stockfish 16 preferred `arc` on 59, `meridian` on 46 and scored seven equally. The mean difference across all 750 was **+0.885 cp** for `arc` (paired SE 0.533 cp). See [results by phase](../EXPERIMENTS.md#final-move-comparison).

For puzzles, `position` is the FEN after the opponent's move. For games it lists all moves from the initial position, in UCI notation. `control` and `candidate` are `meridian` and `arc`, each with one thread, a fresh 8 MiB hash, no book and up to 9,000 nodes. For disagreements on game positions, the two `_cp` values are scores after each move from the original mover's perspective. The scorer clips the difference to ±300 cp and counts identical choices as zero.

To reproduce the individual judgments, add `--judge /path/to/stockfish`. We used Stockfish 16 (Linux executable SHA-256 `00628bd9c9855c1b7ff93d7f8d51b413586cdc6336fe637f9a14a61531a05aca`) with a fresh 8 MiB hash, one thread and 75,000 nodes per child. Other builds or networks may give different scores. To check the source data, `--puzzles` accepts the original Zstandard CSV with the Python `zstandard` package installed. `--games` accepts the [packed February archive](../EXPERIMENTS.md#position-sources-and-separation), where `fN` means the Nth game, counting from one.

We also rescored the same 112 disagreements at **225,000 judge nodes** per child. Stockfish then preferred each build 54 times, with four ties. The mean across all 750 histories fell to **+0.420 ± 0.589 cp**. This checks sensitivity to search depth on the same sample. To rescore the [second set of judgments](review-225000.tsv), run the following command. Add `--judge /path/to/stockfish` to repeat the searches.

```sh
.venv/bin/python tools/score_decisions.py benchmarks/decisions-9000.tsv \
  --review benchmarks/review-225000.tsv --judge-nodes 225000
```

## STS and Arasan

Use the [STS v5 LAN](https://raw.githubusercontent.com/fsmosca/STS-Rating/master/epd/STS1-STS15_LAN_v5.epd) and [Arasan 2026](https://www.arasanchess.org/arasan2026.epd) EPD files from their publishers. Save them in `build/` under the names below. The first executable is the control. Both versions used the same embedded tables. Use distinct build directories when comparing versions.

```sh
.venv/bin/python tools/epd.py ../parallax-arc/parallax ./parallax \
  --suites build/STS1-STS15_LAN_v5.epd build/arasan2026.epd \
  --exclude benchmarks/epd-exclusions.txt --nodes 12000 --output build/epd-north.tsv
diff -u benchmarks/epd-north-12000.tsv build/epd-north.tsv
```

The [exclusions](epd-exclusions.txt) identify the exact source files by SHA-256 and omit rows with piece placements seen in 20 earlier training or validation sources. Omit `--exclude` to score other file versions. The tool keeps the first scored occurrence of each placement, skips three flat STS rows, awards STS partial credit from `c8`/`c9`, and scores best or avoid moves on a 0–100 scale. It clears the 8 MiB hash per position, uses one thread with the opening book off, and checks the legality of the principal variation. Output paths must be new.

| Suite | Positions | `meridian` | `arc` | `north` | North minus Arc (0–100) ± paired SE |
| --- | ---: | ---: | ---: | ---: | ---: |
| STS v5 | 1,436 | 109,683 points | 110,525 points | 117,176 points | +4.632 ± 0.915 |
| Arasan 2026 | 173 | 31 solves | 36 solves | 24 solves | −6.936 ± 3.022 |

The [North results](epd-north-12000.tsv) use physical line numbers from the original EPDs. North improved on 377 STS positions and lost points on 259. It gained eight Arasan solves and lost 20. STS gave full credit on 735, 736 and 818 positions respectively. Both suites were used during development.

For the [earlier results](epd-12000.tsv), use `/path/to/meridian ../parallax-arc/parallax` as the executables, and change the output filename. Arc's mean changes against Meridian were +0.586 ± 0.668 on STS and +2.890 ± 2.517 on Arasan. Arc reproduced every move, node count and point total in the new comparison.

## Longer searches on three more suites

We ran these suites after selecting the build. The position limit was **100,000 nodes** per engine. To repeat the comparison, download the same revisions of the Eigenmann Rapid Engine Test, Eigenmann Endgame Test and Win at Chess. The two `sed` commands remove commas between alternative answers on ERET rows 11, 13 and 91, and keep the two explicit best moves on WAC row 274. That row also lists a move to avoid, which is absent from the best moves.

```sh
mkdir -p build/extra
repo=https://raw.githubusercontent.com
eret=Spill-The-Tea/SpilltheTea_EPD_Testsuite/1d4b80984ddd6372f939ad542d9da43e2814156b
arasan=jdart1/arasan-chess/3b2bb50dd8b77e4631ac8cd1da6c338887348250/tests
curl -fsSL "$repo/$eret/EPD_Repository/Eigenmann%20Rapid%20Engine%20Chess.epd" | sed 's/, / /g' > build/extra/eret.epd
curl -fsSL "$repo/$arasan/eet.epd" -o build/extra/eet.epd
curl -fsSL "$repo/$arasan/wacnew.epd" | sed 's/am Rd6; bm /bm /' > build/extra/wacnew.epd
.venv/bin/python tools/epd.py /path/to/meridian ../parallax-arc/parallax \
  --suites build/extra/eret.epd build/extra/eet.epd build/extra/wacnew.epd \
  --exclude benchmarks/epd-100000-exclusions.txt --nodes 100000 --output build/extra/results.tsv
diff -u benchmarks/epd-100000.tsv build/extra/results.tsv
```

The [exclusions](epd-100000-exclusions.txt) use hashes of the files after these edits. We compared piece placements with earlier samples, STS, Arasan, 20 training and validation sources and the February games. EET rows 26 and 40 duplicate ERET rows 31 and 82, so ERET takes priority. The [reference output](epd-100000.tsv) records both moves and node counts for each remaining position.

| Suite | Positions | `meridian` | `arc` | Gained · lost | Change ± paired SE (pp) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Eigenmann Rapid Engine Test | 80 | 35 | 35 | 6 · 6 | 0.00 ± 4.36 |
| Eigenmann Endgame Test | 90 | 24 | 28 | 6 · 2 | +4.44 ± 3.12 |
| Win at Chess | 196 | 173 | 171 | 2 · 4 | −1.02 ± 1.25 |

These counts use each file's best or avoid moves. WAC row 274 was excluded by the overlap check. The endgame score rose, the mixed test tied and the tactics score fell. The differences are small relative to their uncertainties.

## North against Arc

These matches use different sets of November 2025 Lichess openings. Each game starts with cleared search state, one thread, 16 MiB of hash, no book and the default three- and four-piece tables. The controller plays to checkmate, a draw under the rules or a draw after 300 plies including the opening. No engine evaluation ends a game.

```sh
.venv/bin/python tools/compare_matches.py benchmarks/match-north-4ms.pgn
.venv/bin/python tools/compare_matches.py benchmarks/match-north-8000.pgn
```

The first player in game one is the candidate. Each opening contributes the average score of two games with colors reversed. The replay verifies the moves, outcomes, player order, openings and per-player search totals. It prints the difference from 50% in percentage points (pp), an approximate 95% interval using the sample standard error over pairs, and an exact two-sided sign-flip test under exchangeability within pairs. For the complete audit, see [Games against Arc](../EXPERIMENTS.md#games-against-arc).

| Limit per move | North wins · draws · losses | Score | Approx. 95% interval | CPU seconds, North · Arc |
| --- | ---: | ---: | ---: | ---: |
| [4 ms CPU target](match-north-4ms.pgn) | 193 · 73 · 118 | 59.766% | 55.55–63.98% | 89.954 · 87.466 |
| [8,000 nodes](match-north-8000.pgn) | 151 · 27 · 14 | 85.677% | 81.85–89.50% | 202.391 · 82.498 |

### Reproduce the worker matches

On Linux with GCC, libstdc++ and a linker supporting `--wrap`, the following commands link the same engine objects against a controller that measures process CPU time. The normal `./parallax` binary always uses the ordinary clock. Run from this checkout after building `arc` as shown above. The outputs must be new files. Use `--pairs 2` for a quick check.

```sh
make -f Makefile -f tools/worker.mk ARCH=-march=native match-worker
make -C ../parallax-arc -f Makefile -f "$PWD/tools/worker.mk" ARCH=-march=native match-worker
.venv/bin/python tools/worker_match.py benchmarks/match-north-4ms.pgn \
  --workers build/match-worker ../parallax-arc/build/match-worker --names north arc \
  --ms 4 --pgn build/local-cpu.pgn
.venv/bin/python tools/worker_match.py benchmarks/match-north-8000.pgn \
  --workers build/match-worker ../parallax-arc/build/match-worker --names north arc \
  --nodes 8000 --pgn build/local-nodes.pgn
```

Only the opening moves are used to start the new games. Each search keeps the normal early stops and clock checks. CPU targets allow small overruns between checks. They exclude scheduling delays, while CPU throughput still depends on the machine and other activity. Expect variation in the timed results. Under the fixed node limit the CPU totals can still differ.

### Timed puzzles

Use the same workers to test tactical speed on the 1,000 puzzles in the [decision table](decisions-north-9000.tsv). The order here is **control first**. Both workers use 16 MiB of hash cleared before each puzzle. The search timer excludes the reset, FEN parsing and transfer of the result. The workers alternate which goes first. The stored columns include CPU microseconds, nodes and depth for each choice.

```sh
.venv/bin/python tools/worker_puzzles.py benchmarks/decisions-north-9000.tsv benchmarks/puzzles-north-4ms.tsv --ms 4
.venv/bin/python tools/worker_puzzles.py benchmarks/decisions-north-9000.tsv benchmarks/puzzles-north-16ms.tsv --ms 16
.venv/bin/python tools/worker_puzzles.py benchmarks/decisions-north-9000.tsv build/timed-puzzles.tsv \
  --ms 4 --workers ../parallax-arc/build/match-worker build/match-worker
```

The first two commands check and rescore the published results. The last runs a new comparison. See [tactical speed](../EXPERIMENTS.md#tactical-speed) for the measured cost of the larger network.

## External opponents

Both `arc` and `north` played [Weiss 2.0](https://github.com/TerjeKir/weiss/tree/v2.0) from the same 48 openings with colors reversed. The two-file command checks that the opponent, player limits and complete opening histories match, then compares the two scores **within each opening**. Both clock matches against [Velvet 8.1.1](https://github.com/mhonert/velvet-chess/releases/tag/v8.1.1) used a separate set of 16 openings. Each node-limited match used 32 new openings. See [the clock results and caveats](../EXPERIMENTS.md#games-against-external-engines) before interpreting these scores. The controller counts all flags, including a draw when the side with time left has insufficient mating material.

| North against Velvet | Wins · draws · losses | Score | Flags · capped draws |
| --- | ---: | ---: | ---: |
| [8 s + 80 ms, 15 ms overhead](north-velvet.pgn) | 14 · 11 · 7 | 60.94% | 12 · 0 |
| [8 s + 80 ms, 60 ms overhead](north-velvet-60.pgn) | 8 · 15 · 9 | 48.44% | 1 · 1 |
| [8,000 nodes each](north-velvet-8000.pgn) | 39 · 23 · 2 | 78.91% | 0 · 4 |
| [8,000 vs 10,000 nodes](north-velvet-8000-10000.pgn) | 30 · 20 · 14 | 62.50% | 0 · 5 |

```sh
.venv/bin/python tools/compare_matches.py benchmarks/arc-weiss.pgn benchmarks/north-weiss.pgn
.venv/bin/python tools/compare_matches.py benchmarks/north-velvet.pgn
.venv/bin/python tools/compare_matches.py benchmarks/north-velvet-60.pgn
.venv/bin/python tools/compare_matches.py benchmarks/north-velvet-8000.pgn
.venv/bin/python tools/compare_matches.py benchmarks/north-velvet-8000-10000.pgn
.venv/bin/python tools/uci_searches.py benchmarks/north-velvet-8000.pgn benchmarks/north-velvet-8000.tsv.gz
.venv/bin/python tools/uci_searches.py benchmarks/north-velvet-8000-10000.pgn benchmarks/north-velvet-8000-10000.tsv.gz
```

For the [fixed-node comparisons](../EXPERIMENTS.md#fixed-node-games-against-velvet), `tools/uci_searches.py` also checks the order and identity of every search and reports node overruns. The compressed TSVs store game number, one-based ply including the opening, UCI move, nodes reported by the engine, and process CPU nanoseconds measured around the UCI request. Add `--replay ./parallax /path/to/velvet` to repeat the searches with the same binaries. This checks moves and reported node counts. CPU time will vary.

To run these matches locally, export the original opening moves in order. Set the opponent paths to the UCI binaries. Use a quiet machine and a new output path for each run. The game clocks include the controller's communication time. The nominal overhead applies only where the engine provides the UCI `Move Overhead` option. Weiss 2.0 has no such option.

```sh
.venv/bin/python tools/worker_match.py benchmarks/arc-weiss.pgn --export build/weiss.txt
.venv/bin/python tools/worker_match.py benchmarks/north-velvet.pgn --export build/velvet.txt
.venv/bin/python tools/worker_match.py benchmarks/north-velvet-8000.pgn --export build/velvet-nodes.txt
.venv/bin/python tools/worker_match.py benchmarks/north-velvet-8000-10000.pgn --export build/velvet-adjusted.txt
.venv/bin/python tools/match.py --a ./parallax --a-name north --a-options '{"OwnBook":false}' \
  --b /path/to/weiss --b-name 'Weiss 2.0' --ordered --openings build/weiss.txt \
  --pairs 48 --clock 1.5 --inc 0.025 --overhead 6 --pgn build/local-weiss.pgn
.venv/bin/python tools/match.py --a ./parallax --a-name north --a-options '{"OwnBook":false}' \
  --b /path/to/velvet --b-name 'Velvet 8.1.1' --ordered --openings build/velvet.txt \
  --pairs 16 --clock 8 --inc 0.08 --overhead 60 --pgn build/local-velvet.pgn
.venv/bin/python tools/match.py --a ./parallax --a-name north --a-options '{"OwnBook":false}' \
  --b /path/to/velvet --b-name 'Velvet 8.1.1' --ordered --openings build/velvet-nodes.txt \
  --pairs 32 --nodes 8000 --pgn build/local-velvet-nodes.pgn
.venv/bin/python tools/match.py --a ./parallax --a-name north --a-options '{"OwnBook":false}' \
  --b /path/to/velvet --b-name 'Velvet 8.1.1' --ordered --openings build/velvet-adjusted.txt \
  --pairs 32 --nodes 8000 --b-nodes 10000 --pgn build/local-velvet-adjusted.pgn
```

For the control, replace `./parallax` with `../parallax-arc/parallax` and `north` with `arc` in the Weiss command. For the first Velvet run use `--overhead 15`. To check the endgame decisions in any of the matches, run `tools/score_match.py` with the PGN and `--syzygy runs/reference --pieces 5 --examples 10` using the [unrounded reference tables](../docs/GUIDE.md#independent-endgame-checks).

## Arc against Meridian

Each match uses 240 distinct openings played once with each color. The workers use one thread, 16 MiB of hash, a fresh history per game, no book and native three- and four-piece tables. Checkmate and draws under the rules end games; a game still in progress at 300 plies counts as a draw. Scores and uncertainties below are from `arc`'s perspective, treating each opening pair as one observation.

```sh
.venv/bin/python tools/score_match.py benchmarks/match-arc-3ms.pgn --ply-limit 300 --require-metrics
.venv/bin/python tools/score_match.py benchmarks/match-arc-8000.pgn --ply-limit 300 --require-metrics
```

| Match | Wins · draws · losses | Score | Paired SE | Approx. 95% interval |
| --- | ---: | ---: | ---: | ---: |
| [3 ms process CPU](match-arc-3ms.pgn) | 178 · 149 · 153 | 52.604% | 1.903 pp | 48.87–56.33% |
| [8,000 nodes](match-arc-8000.pgn) | 165 · 168 · 147 | 51.875% | 1.857 pp | 48.23–55.52% |

The CPU target allows early stops and small overruns between checks. The players used 93.328 and 93.221 CPU seconds respectively. The supplementary fixed-node test used a disjoint opening sample. Neither result rules out equal strength. See the [timing and outcome audit](../EXPERIMENTS.md#games-against-meridian). The following two 960-game matches are historical comparisons of `meridian` against `base`.

## Replay the 960-game match

The [complete match PGN](match-8000.pgn) includes opening lengths, moves, results, termination reasons and per-player search totals. No engine or external tables are required to replay it.

```sh
.venv/bin/python tools/score_match.py benchmarks/match-8000.pgn --ply-limit 300 --require-metrics
```

`meridian` and `base` each received **8,000 nodes per move**, one thread, 16 MiB of hash and a fresh search history per game. Each of 480 distinct openings was played twice with colors exchanged. The controllers used the engine objects from the corresponding UCI builds. There was no evaluation adjudication. The 32 games reaching 300 plies count as draws.

| Engine | Wins | Draws | Losses | Score | Searches | CPU seconds |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `meridian` | 319 | 369 | 272 | **52.448%** | 63,870 | 445.723 |
| `base` | 272 | 369 | 319 | 47.552% | 63,849 | 505.625 |

The score is `(wins + ½ × draws) / games`. The paired standard error is **1.189 percentage points**. Pair totals of 0, ½, 1, 1½ and 2 points occurred 29, 101, 195, 104 and 51 times respectively. A normal approximation over opening pairs gives a 95% interval of **50.12–54.78%**; a two-sided sign-flip test conditional on the margins gives *p* = 0.0445. These results give limited evidence at this node cap. They do not establish a tournament Elo rating or an equal-time advantage.

## Replay the 4 ms CPU match

The [second match PGN](match-cpu-4ms.pgn) records a separate test on 480 new openings, again played with colors reversed. Both players had a **4 ms process CPU target per move**, one thread, 16 MiB of hash and no opening book. The optional five-piece tables were off in both matches.

```sh
.venv/bin/python tools/score_match.py benchmarks/match-cpu-4ms.pgn --ply-limit 300 --require-metrics
```

| Engine | Wins | Draws | Losses | Score | Searches | CPU seconds |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `meridian` | 417 | 303 | 240 | **59.219%** | 63,777 | 240.193 |
| `base` | 240 | 303 | 417 | 40.781% | 63,698 | 251.989 |

The paired standard error is **1.231 percentage points**, giving an approximate 95% interval of **56.81–61.63%**. Pair totals of 0, ½, 1, 1½ and 2 points occurred 22, 76, 166, 135 and 81 times. The score includes 37 draws at the 300-ply cap.

The match workers measured time spent on the CPU. A search could finish early or cross the target between clock checks. The medians were 4.072 and 4.079 ms per move, respectively. This result describes very short searches on the test host. The two matches used different openings and limits, so the gap between their scores cannot be attributed to search speed alone. [Timing method and independent checks](../EXPERIMENTS.md#supplementary-process-cpu-match)

For each PGN, the replay tool checks legal moves, color reversals, matching opening moves, results, terminations and per-game search counts. The PGNs include aggregate search metrics for each player. The individual search logs, frozen opponents and reserved datasets remain outside the repository.

### Run your own match

Replace `/path/to/opponent` with a UCI executable. Choose a fresh PGN path because the match runner overwrites the target.

```sh
.venv/bin/python tools/match.py --a ./parallax --b /path/to/opponent --openings tests/openings.txt --seed 42 --pairs 32 --nodes 8000 --pgn build/local.pgn
.venv/bin/python tools/score_match.py build/local.pgn --book tests/openings.txt --seed 42 --offsets 0 --ply-limit 300
```

For a wall-clock test replace `--nodes 8000` with `--ms 100` for 100 ms per move or `--clock 60 --inc 0.5` for a minute per player plus half a second per move. The UCI runner uses elapsed time, so `--ms 4` would give a different test from the process CPU match. The included openings form a separate sample.

## Endgame checks

The [promotion puzzle PGN](last-pawn.pgn) contains the default engine's 61-ply continuation through checkmate. Try the [puzzle on the local board](http://127.0.0.1:8765/?example=promotion) before opening the solution.

```sh
make -j2 ARCH=-march=native FIVE=1 BUILD=build/five EXE=build/parallax-five all test
.venv/bin/python tests/rook_play.py --engine build/parallax-five
```

The [12 reference games](rook-endings.pgn) start at the last winning halfmove clock for each position. They include rook and knight underpromotions. The integrated version reached checkmate in every game with a one-node request at each turn, covering 519 plies. To check against external unrounded DTZ data, follow the [reference table instructions](../docs/GUIDE.md#independent-endgame-checks).

### Five-piece game positions

The [1,500 positions](endings-8000.tsv) come from the first capture that left five pieces in each of 1,500 different Lichess games. The halfmove clock is zero and earlier repetitions no longer matter. A move earns credit if it preserves the best achievable result, including a draw. In 590 positions a legal move could worsen the result. In 181 there was just one correct choice.

```sh
.venv/bin/python tools/score_endings.py benchmarks/endings-8000.tsv
.venv/bin/python tools/score_endings.py benchmarks/endings-8000.tsv --engine ../parallax-arc/parallax --verify candidate
.venv/bin/python tools/score_endings.py benchmarks/endings-8000.tsv --engine ./parallax
.venv/bin/python tools/score_endings.py benchmarks/endings-8000.tsv --engine build/parallax-five --verify five
```

`result` is a win (`1`), draw (`0`) or loss (`-1`) for the side to move. `preserving` lists every legal move with that result. `played` is the game move, `control` and `candidate` are `meridian` and `arc` with up to 8,000 nodes, and `five` is the optional build on covered positions only. A dash means the optional build was not tested on that row. The default engines worsened **4** and **3** results respectively. The optional tables preserved all **222** covered results, each with one table hit and zero search nodes. [Sample selection and remaining errors](../EXPERIMENTS.md#five-piece-game-positions)

The default `north` build preserved **1,500/1,500** outcomes at the same 8,000-node cap. Its three corrected draws are `f18651` (…g3), `f99547` (Kf2) and `f50144` (Kd3). Even the correct choices had negative search scores. This sample tests move selection; the default build still has no five-piece table.

Use `--engine PATH` without `--verify` to score another Parallax build. Add `--syzygy runs/reference` with [unrounded tables through five pieces](../docs/GUIDE.md#independent-endgame-checks) to check the 1,500 outcomes and all 15,674 legal replies against the reference.

### Five pieces with only one correct move

The [March table](endings-north-8000.tsv) includes all 543 eligible positions in which exactly one move held the win or draw. The `control` is Arc, the `candidate` is North, and `mN` means the Nth packed March game. Each engine used one thread, no book, a clean 8 MiB hash and at most 8,000 nodes.

```sh
.venv/bin/python tools/score_endings.py benchmarks/endings-north-8000.tsv
.venv/bin/python tools/score_endings.py benchmarks/endings-north-8000.tsv --engine ../parallax-arc/parallax --verify control
.venv/bin/python tools/score_endings.py benchmarks/endings-north-8000.tsv --engine ./parallax --verify candidate
.venv/bin/python tools/score_endings.py benchmarks/endings-north-8000.tsv --engine build/parallax-five --verify five
```

North preserved **537/543** outcomes versus Arc's **526/543**. The five-piece build solved all **116/116** covered positions without search. Add `--syzygy runs/reference` to verify all 4,447 legal moves. The optional [source check](#check-the-march-source) replays 61,219 plies through the recorded moves. For the older table use `--games` with the February pack. [Selection, results and all six misses](../EXPERIMENTS.md#five-piece-positions-with-one-correct-move)

### Repetition positions

The [compressed TSV](repetition.tsv.gz) contains the full benchmark: initial FEN, played moves, allowed root moves (`*` for all), requested MultiPV count and ordered `move:plies` answers. Positive plies mean mate for the mover, negative plies mean mate against the mover and zero means draw. Use the default tables. No external chess software is needed for the C++ replay.

```sh
make -j2 ARCH=-march=native build/proof-bench
gzip -dc benchmarks/repetition.tsv.gz | build/proof-bench
.venv/bin/python tests/mate_history.py
```

The benchmark checks the ranking and signed distance of each returned move, replays its legal continuation through mate, and independently reruns both child probes for each main line. An incorrect result stops the run. An exhausted proof is counted separately so the same test can compare different solvers. The `fallback` group consists of supplementary variations on development positions. It includes diagnostic answers for all three unresolved requests. The Python test checks that ordinary search takes over safely.

| Production limits | `meridian` | `arc` and `north` |
| --- | ---: | ---: |
| Main roots within 8,192 steps | 16,559 / 16,560 | 16,560 / 16,560 |
| Main root steps including failures | 846,393 | 726,655 |
| Main child scores within 4,096 steps | 34,006 / 34,008 | 34,012 / 34,012 |
| Main child lines within 4,096 steps | 34,006 / 34,008 | 34,012 / 34,012 |
| Supplemental roots | 457 / 461 | 458 / 461 |

To see the newly solved main case (`unseen-Qr-1-1-2`), send these commands to `./parallax` in a fresh UCI session. The history matters. All four allowed moves lead to mate in 33 for Black.

```text
uci
setoption name MultiPV value 4
isready
ucinewgame
position fen 3k3K/8/8/8/8/1R6/8/q7 w - - 8 1 moves h8g8 a1a5 b3f3 a5a6 g8g7 a6a5 g7g8 a5a6 g8g7 a6a5 f3f7 a5c5 f7f6 c5a5 f6f7 a5c5 f7f6 c5a5 g7g6 d8d7 f6b6 d7d8 b6f6 d8d7 f6b6 d7d8 b6e6 a5a6 g6h5 a6c8 h5g6 c8a6 g6h5 a6c8 h5g6 c8b7 e6e3
go nodes 1 searchmoves b7a8 b7c6 b7c7 d8c8
```

`meridian` fell back to search and returned a one-move line with `score cp 198`. `arc` reports `score mate 33` and the full 65 plies for each move, ordered `d8c8`, `b7c6`, `b7c7`, `b7a8`.

The three remaining requests are `stress:Qr-loss-162:d1d6:28`, `maze:Qr-win-34:e3e7:26` and `maze:Qr-loss-16:e7e4:32`. The uncompressed file has SHA-256 `f52a0d774a54308f8750dcbf79aee0d685e8a584ee410b6c90ce993cb7af2c8a`.

See [the proof study](../EXPERIMENTS.md#repetition-proofs-at-the-original-limits) for the independent minimax checks behind the expected scores. The benchmark replays those scores; it does not regenerate the external certificates.
