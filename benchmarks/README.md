# Parallax benchmarks

[Home](../README.md) · [Fixed nodes](#replay-the-960-game-match) · [Process CPU time](#replay-the-4-ms-cpu-match) · [Build and test guide](../docs/GUIDE.md) · [Research notes](../EXPERIMENTS.md)

Run these commands from the repository root. The native benchmark needs only the engine. To replay either match, you can skip `make` and use just Python and the `chess` package.

```sh
make -j2 native
python3 -m venv .venv
.venv/bin/python -m pip install chess
```

## Search speed and move generation

```sh
./parallax perft 4
./parallax bench 12
python3 tools/speed.py ./parallax --depth 12 --runs 5
```

`perft 4` counts **197,281** legal sequences from the initial position. `bench 12` searches eight positions with one worker. The Linux x86-64 native build (GCC 13.3.0, AMD EPYC 7571) produced the following reference trace:

| Position in [the suite](../src/main.cpp) | Best move | Nodes |
| ---: | --- | ---: |
| 1 | `e2e4` | 222,818 |
| 2 | `e2a6` | 247,003 |
| 3 | `b4f4` | 45,157 |
| 4 | `c3d5` | 303,710 |
| 5 | `h2h3` | 100,239 |
| 6 | `c8c1` | 59,248 |
| 7 | `e2d3` | 361,230 |
| 8 | `a3a4` | 1,147,377 |
| **Total** | | **2,486,782** |

`tools/speed.py` reports median wall-clock and process CPU throughput. To compare two executables, supply both paths before `--depth`. It alternates the run order and reports whether the moves and node counts agree. Record your CPU, compiler, build flags and workload when comparing speeds.

### Measured throughput changes

The published CPU study used previously reserved positions from openings, middlegames and endings. It compared the release (`meridian`) to the previous control (`rampart`) with the same search trees. Both engines ran on the same logical CPU with one thread and a cleared hash. Each block contained 24 positions. Ratios are geometric means over blocks; times are totals.

| Positions | Nodes each | Hash | Control CPU | Release CPU | Speed ratio (approx. 95% interval) |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 288 | 100,000 | 32 MiB | 35.412 s | 32.232 s | **1.099×** (1.087–1.110) |
| 192 | 40,000 | 8 MiB | 9.271 s | 8.702 s | **1.065×** (1.054–1.077) |

These figures describe the test host. The samples and budgets differ, so the rows cannot isolate the effect of hash size. The eight-position benchmark above is a separate, portable check.

## Puzzle accuracy

```sh
.venv/bin/python tools/puzzles.py --engine ./parallax --nodes 25000 --output build/puzzles.tsv
diff -u benchmarks/puzzles-25000.tsv build/puzzles.tsv
```

The [500 Lichess positions](../tests/puzzles.tsv) include the FEN after the opponent's move. The engine gets a fresh 8 MiB hash, one thread and at most 25,000 nodes. A solve requires the annotated first move. A different winning move still counts as a miss. The [reference output](puzzles-25000.tsv) records every answer, move, depth and node count. `diff` is silent on an exact match.

| Puzzle rating | Solved |
| --- | ---: |
| 800–1199 | 98 / 100 |
| 1200–1599 | 100 / 100 |
| 1600–1999 | 97 / 100 |
| 2000–2399 | 94 / 100 |
| 2400–2799 | 90 / 100 |
| **All** | **479 / 500 (95.8%)** |

The historical [strict comparison](../EXPERIMENTS.md#direct-comparison-with-the-original-engine) excludes two positions after an overlap audit, giving 477/498 for the release and 471/498 for the original. Both public scores describe development data. A separate 18,000-node confirmation on 1,988 harder puzzles yielded 1,671 solves versus 1,644, with 70 gains and 43 losses.

## Replay the 960-game match

The [complete match PGN](match-8000.pgn) includes opening lengths, moves, results, termination reasons and per-player search totals. No engine or external tables are required to replay it.

```sh
.venv/bin/python tools/score_match.py benchmarks/match-8000.pgn --ply-limit 300 --require-metrics
```

`meridian` is the release, `base` the original engine. Each received **8,000 nodes per move**, one thread, 16 MiB of hash and a fresh search history per game. Each of 480 distinct openings was played twice with colors exchanged. The controllers used the engine objects from the corresponding UCI builds. There was no evaluation adjudication. The 32 games reaching 300 plies count as draws.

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

The [repetition study](../EXPERIMENTS.md#selection-at-a-fixed-proof-budget) verified 16,559 of 16,560 root requests and all 34,008 returned lines. One restricted queen-versus-rook request reached the 8,192-step proof limit. The engine fell back to ordinary search. The two incomplete internal calls at the 4,096-step limit are reported separately.
