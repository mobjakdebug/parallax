# Parallax · User and developer guide

[Home](../README.md) · [Build](#build-and-play) · [Web board](#web-board) · [Command line](#command-line) · [UCI](#uci-example) · [Endgames](#endgame-examples) · [Tests](#verification-and-measurement) · [Training](#data-and-training) · [Troubleshooting](#troubleshooting)

All commands below start in the root of a Parallax checkout. The engine and web board work offline after checkout. The Python test tools and optional reference tables have their own dependencies.

## Build and play

The repository ships source, trained weights and table generators. Build the version you want with GNU Make, a C++20 compiler and thread support. On Ubuntu, `sudo apt install build-essential python3` provides the standard build tools. On macOS, install the Command Line Tools with `xcode-select --install` and use a recent Apple Clang. On Windows, use the Linux instructions in WSL2. The measurements below are from Linux.

```sh
git clone https://github.com/mobjakdebug/parallax.git
cd parallax
make -j2 native
python3 web/server.py
```

Open **http://127.0.0.1:8765**. The web server uses only the Python standard library. Press `Ctrl+C` in the terminal to stop it. You can also select the `parallax` executable in a UCI chess GUI. To select another build for the board, pass its path with `--engine`.

| Executable | Endgame support | Example size |
| --- | --- | ---: |
| `./parallax` | Embedded three- and four-piece tables | 76.2 MiB |
| `build/parallax-lite` | Three pieces and selected four-piece endings on demand | 8.9 MiB |
| `build/parallax-five` | Default tables plus five rook-ending families | 150.3 MiB |
| `build/parallax-combo` | Five-piece build plus the Fathom reader for external Syzygy files | 150.4 MiB |

The example sizes are for Linux x86-64. The lightweight executable used the compiler's default CPU target. The other three used the build host's native instructions. The example combined binary linked Fathom statically. Supply Fathom separately to build it. `make clean` removes the default executable and `build/`, including any additional builds there.

`make native` enables instructions available on the build machine. Use `make` for the compiler's default architecture. The first build on Linux, macOS and FreeBSD generates and embeds three- and four-piece tables from chess rules. It requires no downloads. `make FOUR=0` skips this step, useful for small binaries and cross-compilation. That version constructs three-piece tables and selected four-piece endings on demand when time permits. Use separate `BUILD` and `EXE` names to keep several builds side by side:

```sh
make FOUR=0 BUILD=build/lite EXE=build/parallax-lite
make ARCH=-march=native FIVE=1 BUILD=build/five EXE=build/parallax-five all test
```

`FIVE=1` adds five-piece endings with **king, rook and one extra piece against king and rook**. The extra piece can be a pawn, knight, bishop, rook or queen. This option requires `FOUR=1` for captures. It adds 74.2 MiB to the executable and several minutes to the first build on the test host. The default and lightweight builds omit it. To play with the larger engine, run `python3 web/server.py --engine build/parallax-five`.

On Linux, hash tables of at least 2 MiB request transparent huge pages in a separate mapping. The kernel can ignore the hint. A resize releases the old mapping. Other platforms use standard allocation. The evaluator selects AVX2 or AArch64 NEON at compile time when available and also has a scalar path.

All four builds include two neural networks. For a smaller executable, `make FOUR=0 PLAYNET=0` retains just the 128-channel model and uses it in both modes. When distributing a build with the full-strength network, include [AKIMBO-LICENSE.txt](../AKIMBO-LICENSE.txt) with the executable.

## Web board

1. Select **New game**, choose White, Black or random, then set the playing strength. Drag a piece or select its source and destination. A promotion opens a four-piece chooser.
2. In rating mode, **Move forecast** shows how often the model expects each move. Select one to inspect the reply. **Independent looks** allows the same reply to be considered more than once. **Distinct replies** samples without replacement. The number of looks changes the explanation only.
3. Open **Analyze** to search for 250 ms, 1 s, 3 s or 5 s. Select a candidate and **Explore line**. Use the arrows for individual moves or drag the slider to jump through a longer line. The preview holds the selected line steady even if the search finds a new favorite. Press **Esc** to return to your position. The board reports evaluations from White's perspective.
4. Use **Position** to import a FEN or a single PGN game, or to copy your current FEN or PGN. The importer follows the main line and skips comments and variations. Paste a PGN when repetition history matters. The browser stores the game locally when storage is available.

In **Play** and **New game**, the slider offers human-style ratings from **400 to 2800** in steps of 25. The next step, **3200 target**, switches on **Full power**. This gives the engine one second per move with no rating limit. [3200 Elo remains an unverified goal](../README.md#benchmarks). Turn the switch off to restore your previous human rating, or move the slider left to choose another one.

| Key | Action |
| --- | --- |
| `F` | Flip the board |
| `←` / `→` | Step through game history or a preview |
| `Home` / `End` in a preview | Jump to the first or last move in the line |
| Arrow keys with a square focused | Move the board cursor |
| `Space` | Select a square or play the move |
| `Esc` | Leave the preview or dismiss the open dialog |

### Try an example

Choose **Position → Try an example**, or follow a link below with the [local server](#build-and-play) running on its default port. Examples use a temporary board. **Reset** reloads the example. **My board** returns to the game saved in this browser. To keep a line you played or previewed, use **Position → Copy PGN** before leaving the example.

| Example | What to try |
| --- | --- |
| [The last pawn](http://127.0.0.1:8765/?example=promotion) | Move the pawn from b7 to b8 or choose one of the four pieces. The engine waits for your choice before analyzing. **Show solution** compares all four promotions from the starting position. The default build can show every move through mate. |
| [Evans Gambit](http://127.0.0.1:8765/?example=evans) | Compare the leading lines after 8…Bb6. Switch to **Play** at 1500 without moving a piece. What does the forecast put first? Change the rating to see how the probabilities shift. |
| [Down a queen](http://127.0.0.1:8765/?example=repetition) | Compare **Remove move history** and **Restore move history**. Both views start with the same board, player to move and halfmove clock. Only the game with a history allows Black to claim a draw. |

### Reading a move forecast

In **Play** with **Full power** off, each percentage estimates how often a player at the selected rating would choose that move. The board shows up to four choices, so their probabilities can sum to less than 100%. Select one to inspect the opponent's replies:

- **Best reply** is the strongest reply found by the rating model's shallow search. A longer full-strength search can give a different answer.
- **Visibility** estimates the chance of finding at least one reply within 55 centipawns of that best reply. If the probability for one look is `q`, the chance over `k` independent looks is `1 − (1 − q)ᵏ`.
- **Hidden risk** is the average gap, in centipawns, between perfect defense in this search and the best reply among the choices considered. The model caps each reply's gap at six pawns.

The [Evans Gambit forecast](forecast.png) illustrates the difference. At 1500 the model gives White **19.8%** for **9.Nc3**. After that move, it gives Black **97.5%** visibility in three independent looks. That second number includes every reply close enough to **9…Nge7**. Switch to **Distinct replies** to consider sets of different replies, weighted by the product of their individual probabilities. The display settings leave the engine's move selection unchanged.

## Command line

```sh
./parallax --help
./parallax analyze 1000
./parallax play 1500 500
./parallax analyze 1000 'K7/1P6/k7/8/8/1N6/8/8 w - - 99 1'
./parallax perft 4
./parallax bench 12
```

`analyze` and `play` take milliseconds and an optional six-field FEN. `play` first takes the rating setting. Both print a single `bestmove`. `perft` counts legal move sequences to the specified depth; the initial position has 197,281 leaves at depth four. `bench` runs eight fixed positions at the requested depth. Without arguments, the executable waits for UCI commands on standard input.

## UCI example

Send each command on a separate line. Wait for `bestmove` before starting another search.

```text
uci
setoption name Hash value 128
setoption name Threads value 1
isready
ucinewgame
position startpos moves e2e4 c7c5 g1f3
go nodes 100000
```

For a seeded rating search in the same session, wait for the first `bestmove`, then send:

```text
setoption name UCI_LimitStrength value true
setoption name UCI_Elo value 1500
setoption name Seed value 42
setoption name Explain value true
ucinewgame
position startpos moves e2e4 c7c5 g1f3
go nodes 8000
```

Use `stop` to end `go infinite` and `quit` to exit. Set `UCI_LimitStrength` to `false` to resume full-strength play. For reproducible comparisons keep the CPU target, executable, position history, seed and node limit fixed, clear the hash between positions and use one thread.

| Option | Default | Purpose |
| --- | --- | --- |
| `Hash` / `Clear Hash` | 32 MiB / button | Resize the transposition table (1–1024 MiB) or clear search state. |
| `Threads` | 1 | Up to 64 full-strength workers. Rating search uses one. |
| `MultiPV` | 1 | Return up to 256 ranked lines, subject to the legal move count. |
| `Move Overhead` | 10 ms | Reserve time for communication (0–5000 ms). |
| `Ponder` | false | Enable pondering with a compatible GUI and `ponderhit`. |
| `UCI_LimitStrength` / `UCI_Elo` | false / 1500 | Enable the human move model and set its target (400–2800). |
| `Seed` / `Explain` | 1 / false | Control sampling and print rating-mode choice details. |
| `Neural` | true | Use the incremental neural evaluator; disable to use the linear evaluator. |
| `OwnBook` | true | Use the embedded repertoire during eligible clock games. |
| `Perspective` | true | Adjust clock allocation for how surprising the expected reply is. |
| `NativeFour` | true | Enable native four-piece support for this build. |
| `NativeFive` | true when built | Enable the five rook-ending families with `FIVE=1`. |
| `SyzygyPath` | empty when built | Select an external table directory with `SYZYGY=1`. |

- `MultiPV` requests multiple alternatives. `go searchmoves ...` restricts the root. `OwnBook` is used in clock games; explicit node, time-per-move and depth limits bypass the repertoire.
- With `Neural` enabled, ordinary full-strength searches, `go mate` and `go infinite` use the 1,024-channel network. Regular `UCI_LimitStrength` searches use the 128-channel model that the human move forecasts were fitted with. The 400–2800 range describes the target playing style. Changes between these search modes clear incompatible hash entries and move histories.
- `eval` prints the static neural and linear scores for the side to move. It selects the neural score by `UCI_LimitStrength` even if `Neural` is disabled for search. For example, after `position startpos moves e2e4`, the bundled networks give +4 cp in full-strength mode and −17 cp in rating mode. The linear score is −11 cp in both.
- `NativeFive` appears only in `FIVE=1` builds and defaults to `true`. It is independent of `NativeFour`. Disabling either option lets a configured Syzygy installation handle the corresponding roots. The five-piece solver is disabled in rating mode and for `go mate`.
- The score is from the side to move. A `lowerbound` marks a move that beat the previous leader before the wider search was interrupted. A bound carries no speculative continuation. Self-play omits these evaluations from training labels.
- A solved root can return immediately with `tbhits 1` and `nodes 0`. Large decisive scores encode the distance to a capture, pawn move or mate (DTZ). `score mate` is reserved for a mate distance. The web board distinguishes solved results from ordinary centipawn estimates.

## Endgame examples

Try `position fen K7/1P6/k7/8/8/1N6/8/8 w - - 99 1` followed by `go nodes 1` in the embedded build. Only **b8=B** wins. The queen and rook promotions stalemate.

The king-and-pawn solver accounts for the fifty-move clock when choosing the fastest mate. In `k7/8/1KP5/8/8/8/8/8 w - - 95 90`, **Kc7** wins in 21 plies. Change the halfmove count from 95 to 93 and mate takes 19 plies. At 96 the defender can draw. The full build can report the entire line even at one node. A cold lightweight build can use the distance to the next pawn move under a short clock.

The embedded three- and four-piece solvers take precedence over optional Syzygy probes for the positions they cover. Four-piece tables include signed distance-to-zeroing and clock-dependent mate continuations; the root solver checks repetition history and can return a complete mating line even with a one-node limit. Legal en-passant captures are resolved through the resulting smaller ending. Positions with castling rights use ordinary search. `NativeFour=false` allows a Syzygy-enabled build to use its external tables instead. A lightweight build (`FOUR=0`) omits the 66.7 MiB four-piece image and prepares selected endings on demand.

Supply the move history with `position ... moves ...` when a repetition matters. A FEN contains the halfmove clock but cannot tell the solver which diagrams have occurred twice. For example, try the following two searches, waiting for `bestmove` between them:

```text
position fen 8/6Q1/8/8/6k1/8/8/5K2 b - - 67 4
go nodes 1
position fen 8/6Q1/8/8/7k/8/8/5K2 w - - 60 1 moves g7h7 h4g4 h7g7 g4h4 g7h7 h4g4 h7g7
go nodes 1
```

The first search reports mate in seven for White. With the history, Black draws by playing **Kh4** for the third occurrence. The web board preserves the same distinction when importing PGN. A proof can spend up to 8,192 steps at the root or 4,096 inside search. When a proof cannot settle the result, Parallax resumes ordinary search. Rating mode keeps its own search behavior across transitions to full strength, `go mate` and `go infinite`.

The optional rook tables rank legal moves by the fifty-move clock and distance to the next reset or checkmate. They can show up to eight plies of a decisive line. They take precedence over Fathom for covered roots. With a prior repetition, an unproved decisive continuation through a reversible move falls back to search. Inside search, the five-piece solver returns an outcome only immediately after a pawn move or capture. Try `position fen 6R1/5P1k/4K3/8/8/8/5r2/8 w - - 99 1` and `go nodes 1`: only promotion to a rook wins among the promotions.

For a game example, send `position fen 8/8/8/p4R2/7K/r7/4k3/8 b - - 0 50` and `go nodes 1` to `build/parallax-five`. Black preserves the win with **50...a4** (`a5a4`). The ordinary search chose **50...Kd1** at both 8,000 and 50,000 nodes, allowing a draw.

In this [second rook ending](../EXPERIMENTS.md#five-piece-game-positions), Black has just one way to draw. Try these commands in a fresh session with the default engine:

```text
uci
setoption name Hash value 8
ucinewgame
position fen 8/8/8/2R2k2/8/KP3r2/8/8 b - - 0 60
go nodes 8000
```

The new search finds **60…Ke6!** (`f5e6`). Its estimate of −165 centipawns still favors White. The five-piece build returns the same move and an exact draw immediately. The previous default build played **60…Kf6?** at this limit and found the draw at 32,000 nodes.

## Independent endgame checks

Install the [test dependencies](#verification-and-measurement) first. The [sample rook games](../benchmarks/rook-endings.pgn) can also be opened directly in a chess GUI.

With the five-piece engine and the Python `chess` package, play twelve test endings through checkmate. Each starts at the last halfmove clock that still permits a win. The test requests a fresh one-node decision on every turn, preserving the history. The optional `--pgn` path must be new.

```sh
.venv/bin/python tests/rook_play.py --engine build/parallax-five --pgn build/rook-play.pgn
```

For additional coverage, build with a recent [Fathom](https://github.com/jdart1/Fathom) library. With `tbprobe.h` and `libfathom` installed on the compiler's search paths:

```sh
make SYZYGY=1 BUILD=build/syzygy EXE=build/parallax-syzygy
make ARCH=-march=native FOUR=1 FIVE=1 SYZYGY=1 BUILD=build/combo EXE=build/parallax-combo
```

For a local installation pass `FATHOM_CPPFLAGS=-I/path/to/include` and `LDFLAGS=-L/path/to/lib`, and make the library available to the dynamic loader. Set `SyzygyPath` in the GUI or UCI to the directory containing the Syzygy WDL and DTZ files. Castling rights require ordinary search. The native generator is independent of Fathom and Syzygy.

To enable both readers in a single build, combine `FIVE=1` and `SYZYGY=1`. If your installation supplies a static `libfathom.a`, use a library directory containing just that archive to link Fathom into the executable. Include the Fathom license when distributing it. The external WDL and DTZ files are separate and remain optional.

`tools/endgames/reference.py` downloads unrounded reference tables from Lichess and checks SHA-256 digests. A four-piece set takes about 5 MiB; `--pieces 5` takes about 1 GiB. Use unrounded DTZ for exact halfmove comparisons.

```sh
python3 tools/endgames/reference.py runs/reference --pieces 4
python3 tools/endgames/reference.py runs/gaviota --gaviota
make test build/fourbase
./build/fourbase runs/reference 10000
.venv/bin/python tests/differential.py --syzygy runs/reference --gaviota runs/gaviota --three-roots 1200 --four-roots 3000
.venv/bin/python tests/mate_history.py --engine ./parallax
.venv/bin/python tests/history_reference.py runs/reference runs/gaviota --engine ./parallax
.venv/bin/python tests/fourmate.py runs/reference runs/gaviota --engine ./parallax --count 2400
```

`build/fourbase` requires Fathom for the independent reference. For the native five-piece build above, use:

```sh
python3 tools/endgames/reference.py runs/reference --pieces 5
.venv/bin/python tests/fivebase.py runs/reference --engine build/parallax-five --count 1000
.venv/bin/python tests/rook_play.py --syzygy runs/reference --engine build/parallax-five
.venv/bin/python tools/score_endings.py benchmarks/endings-8000.tsv --syzygy runs/reference --engine build/parallax-five --verify five
```

With both readers available, run `.venv/bin/python tests/table_modes.py runs/reference --engine build/parallax-combo` to check native precedence, option changes and rating behavior with Syzygy loaded. This uses `./parallax` as the rating reference. Build the two executables for the same CPU target.

To check the external five-piece path, build the matching test executable with `make ... test` using the same flags, and add `--engine build/parallax-syzygy --build build/syzygy --five-roots 1100` to the differential test. The default exporter is `build/engine_test`. `--gaviota` checks the three-piece pawn mate distances for all clock values using NumPy and independent Gaviota data. Run just that check with `.venv/bin/python tests/pawnmate.py runs/gaviota`.

## Verification and measurement

`make test` needs only the C++ build tools. For the Python checks use Python 3.11 or later and an isolated environment. The browser test uses Playwright and a local Chromium installation. The sanitizer build needs a compiler with ASan and UBSan support.

```sh
python3 -m venv .venv
.venv/bin/pip install chess numpy zstandard playwright
make ARCH=-march=native all test long-test training-test PYTHON=.venv/bin/python
make ARCH=-march=native network-wide-test
make ARCH=-march=native selfplay-test PYTHON=.venv/bin/python
make sanitize
.venv/bin/python tests/differential.py
.venv/bin/python tests/parallel_search.py
.venv/bin/python tests/rating_cache.py
.venv/bin/python tests/evaluation_modes.py
.venv/bin/python tests/mate_history.py
.venv/bin/python tests/compare_matches_test.py
.venv/bin/python tests/epd_test.py
.venv/bin/python tests/decisions_test.py
.venv/bin/python tests/endings_test.py
.venv/bin/python tests/web_test.py --browser /usr/bin/google-chrome
.venv/bin/python tools/puzzles.py --nodes 25000
```

`make test` checks both deployed networks against separate 64-bit calculations. `tests/evaluation_modes.py` checks the bundled models through UCI, including mate and infinite searches while rating mode is enabled. Pass `--compact` for the `PLAYNET=0` build. `network-wide-test` uses synthetic 256-channel coefficients in its own build directory to exercise arithmetic near the signed 32-bit limit. To force the scalar evaluator, add `ARCH=-DPARALLAX_SCALAR` to either test command.

Adjust the browser executable to your local Chromium installation. The browser test also accepts `--engine build/parallax-lite --lite` and `--engine build/parallax-five --five`. It checks the different endgame displays, all four promotion choices, preview navigation, repetition with and without history, and restoration of the saved game after visiting the examples.

For a quick installation check, run `.venv/bin/python tests/installed.py`. Add `--lite`, `--five` or `--combo` to check the corresponding `build/parallax-*` files alongside the default engine. The check launches each executable in an empty directory with no extra library path. It replays the lines for the repetition, bishop promotion and rook examples above.

`tests/equivalence.py` compares two executables on identical positions, including all reported score bounds, moves, PVs and node counts. Use `.venv/bin/python tests/rating_equivalence.py path/to/control ./parallax --history-positions --analysis-round-trips` to compare seeded rating choices and check that switching to mate or infinite analysis leaves subsequent rating searches reproducible. `tools/speed.py` alternates benchmark runs and reports CPU time as well as wall time.

`tests/parallel_search.py` checks shared node limits, MultiPV, restricted moves and the return to rating mode with two to six search threads. `tests/rating_cache.py` checks a promotion decision before and after solving a bishop-and-knight ending in the same process. Both accept `--engine PATH`. For exact comparisons of the rating model's floating-point explanations, compile both engines for the same CPU target.

The [9,000-node comparison](../benchmarks/README.md#north-decisions) includes the positions and first moves for both builds. For an external position test, see the [STS and Arasan benchmark](../benchmarks/README.md#sts-and-arasan). It compares two Parallax builds on the same diagrams, with partial credit for STS moves and support for EPD `bm` and `am` answers. The [repetition benchmark](../benchmarks/README.md#repetition-positions) checks mate distances, move rankings and proof budgets at the root and again after each first move.

For a match against a second UCI engine that honors node limits:

```sh
.venv/bin/python tools/match.py --b /path/to/opponent --pairs 32 --nodes 8000 --pgn match.pgn
.venv/bin/python tools/score_match.py match.pgn
```

The runner plays both colors from each opening. It reports paired standard errors, time forfeits and games drawn at the ply limit. Equal nodes measure decisions at a fixed tree budget; use `--clock` with `--inc` or `--ms` to measure play under wall-clock limits. For engines that ignore node limits, `--depth` requests a fixed UCI depth. Each engine may search a different number of nodes at that depth. See the [benchmark guide](../benchmarks/README.md#north-against-arc) for replay commands and the [experiment notes](../EXPERIMENTS.md) for results and uncertainty.

## Data and training

### Full-strength weights

The 1,024-channel model uses Jamie Whiting's [Akimbo v1.0.0 weights](https://github.com/jw1912/akimbo/tree/v1.0.0) under the [MIT license](../AKIMBO-LICENSE.txt). Parallax implements the inference, search and endgame handling. To check the bundled data, run:

```sh
mkdir -p build
curl -fsSL https://raw.githubusercontent.com/jw1912/akimbo/v1.0.0/resources/net.bin -o build/akimbo-1.bin
python3 tools/import_playnet.py build/akimbo-1.bin > build/playnet.inc
cmp build/playnet.inc src/playnet.inc
.venv/bin/python tests/playnet_reference.py build/akimbo-1.bin
```

The converter checks the original SHA-256 and integer bounds before writing any weights. It reads signed little-endian coefficients. `src/playnet.inc` stores integer initializers so the engine needs no runtime model file. The optional last command needs a built engine, NumPy and python-chess. It computes static scores directly from the original file and checks the engine on the same positions with both colors. For the selection tests and score scaling see [the experiment notes](../EXPERIMENTS.md#full-strength-evaluation).

### Training the compact model

`make tools` builds the offline tools under `build/`. `training/pack.cpp` converts annotated PGNs into compact games. `training/analysis.py` filters a Lichess evaluation archive into position samples. `training/network.cpp` trains and checkpoints the compact value network. `training/order.cpp` fits a quiet-move prior on principal variations. The generated `src/*.inc` inputs are already present; routine builds need no training corpus.

Setting `NETWORK` to a custom checkpoint path or using `WIDE=1` defaults to `PLAYNET=0`, so the supplied model is evaluated during full-strength tests too. To change only the rating model, set `PLAYNET=1` explicitly. Self-play uses the selected full-strength evaluator.

To try a separate value network, use two disjoint Lichess standard PGN exports with player ratings and `[%eval ...]` annotations. Use the original one-line movetext format. Keep the evaluation sample separate from the training games. The following example uses locally supplied, uncompressed exports:

```sh
make ARCH=-march=native tools
mkdir -p runs
build/pack runs/train.games < train.pgn
build/pack runs/valid.games < valid.pgn
build/network --init src/network.inc --checkpoint runs/network.ckpt runs/candidate.inc 2 runs/valid.games runs/train.games
make ARCH=-march=native NETWORK=runs/candidate.inc BUILD=build/trial EXE=build/parallax-trial all network-test
.venv/bin/python tools/puzzles.py --engine build/parallax-trial --nodes 25000
```

Repeat the same trainer command to resume an interrupted checkpoint. Keep input paths and training options unchanged. This example exercises the training pipeline. Reproducing the historical weights requires the original training corpora and training schedule. `WIDE=1` expects a compatible 256-channel model; the bundled rating network has 128 channels.

The opening book adapts evaluations and statistics by [MyChessLab](https://mychesslab.uk/) under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) with games from [Lichess](https://database.lichess.org/). Lichess also supplies the public-domain puzzles and analysis data used in development. DM Sans is distributed with its [SIL Open Font License](../web/OFL.txt).

## Troubleshooting

| Symptom | What to do |
| --- | --- |
| `make` is still generating tables | The first build solves endings from chess rules. Let it finish, or build `FOUR=0` in a separate directory for a faster start. |
| `Illegal instruction` after copying an executable | Run `make` on the destination host without `-march=native`. |
| Port 8765 is in use | Run `python3 web/server.py --port 8766` and open the printed URL. The default bind address is loopback; keep this local server private. |
| `tbprobe.h` or `libfathom` is missing | Build with `SYZYGY=0`, or configure the include, linker and runtime library paths above. |
| FEN gives a different result from a game | Supply the full move history in PGN or `position … moves …` so the engine can account for earlier repetitions. |
| An analysis reports zero nodes | Check `tbhits`. A table hit can supply the answer before search starts. |
