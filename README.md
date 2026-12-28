<p align="center">
  <img src="docs/parallax.svg" width="100%" alt="Parallax">
</p>

<p align="center"><strong>A C++20 chess engine that can show you both the strongest move and the one a player might choose.</strong></p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="docs/GUIDE.md">Full guide</a> ·
  <a href="docs/GUIDE.md#uci-example">UCI reference</a> ·
  <a href="benchmarks/README.md">Benchmarks</a> ·
  <a href="EXPERIMENTS.md">Research notes</a>
</p>

Play against Parallax in your browser, review a PGN, or plug the engine into a UCI chess GUI. Everything runs locally. The trained weights and opening book are included, and the engine builds its own endgame tables from the rules of chess.

## Quick start

Install **GNU Make**, a **C++20 compiler** with thread support and **Python 3** for the board. On Ubuntu: `sudo apt install build-essential python3`.

```sh
git clone https://github.com/mobjakdebug/parallax.git
cd parallax
make -j2 native
python3 web/server.py
```

Open **[127.0.0.1:8765](http://127.0.0.1:8765)**. Choose **New game** to play, or **Position** to load a FEN or PGN. For a UCI GUI, select the `parallax` executable in the project root.

The first build generates the endgame tables. For a smaller, faster first build, substitute `make -j2 FOUR=0` for the `make` command above.

<p align="center">
  <img src="docs/board.png" width="880" alt="The local Parallax board analyzing the Evans Gambit, with four candidate lines and a move preview from d4 to d5">
  <br><em>The Evans Gambit after 8…Bb6. Select a line to explore it without changing the game.</em>
</p>

## Two ways to study a position

- **Play at a target rating.** Pick a setting from 400 to 2800. Move forecast shows which moves the model expects a player to choose and how likely they are to spot a strong reply. The setting approximates Lichess play; it is not a tournament rating.
- **Analyze at full strength.** Follow live evaluations, compare principal variations and step through a line. The engine uses iterative deepening, alpha-beta search, learned move ordering and an incremental integer neural network.

### Try a promotion puzzle

White has a pawn on b7, a knight on b3 and one move left before a fifty-move draw. What should the pawn become?

```sh
./parallax analyze 1000 'K7/1P6/k7/8/8/1N6/8/8 w - - 99 1'
```

<details>
<summary>Show the answer</summary>

**1. b8=B!** The queen and rook promotions stalemate Black. Two knights cannot force mate here. A bishop and knight can. The default build returns `bestmove b7b8b`, `score mate 31` and the complete 61-ply line from its tables.

</details>

## Benchmarks

| Test | Result | Conditions |
| --- | ---: | --- |
| [Match against the original engine](benchmarks/match-8000.pgn) | **52.45%** | 319 wins, 369 draws, 272 losses · 8,000 nodes/move |
| [Included puzzle suite](benchmarks/puzzles-25000.tsv) | **479 / 500** | 25,000 nodes per puzzle · exact first move |
| [Confirmation puzzles](EXPERIMENTS.md#confirmation-at-18000-nodes) | **1,671 / 1,988** | 27 more solved than the original at 18,000 nodes |
| [Search throughput](EXPERIMENTS.md#cpu-measurements) | **+6.5% to +9.9%** | Two CPU tests against the previous control · 480 identical search trees |
| [Endgames with repetition history](EXPERIMENTS.md#selection-at-a-fixed-proof-budget) | **16,559 / 16,560** | Independently verified decisions · ordinary search on exhaustion |

The match used 480 openings with colors reversed. The approximate 95% interval for the score is **50.12–54.78%**. The result applies to this opponent and node budget. [Replay the games and run the benchmarks yourself →](benchmarks/README.md)

## Choose a build

| Build | Command | Native endgames |
| --- | --- | --- |
| Default | `make` | Three and four pieces |
| Host-optimized | `make native` | Same tables, compiled for this CPU |
| Lightweight | `make FOUR=0` | Three pieces and selected four-piece endings on demand |
| Extended | `make FIVE=1` | Adds rook and pawn, knight, bishop, rook or queen against rook |

All commands above produce `./parallax`. See the [full guide](docs/GUIDE.md) for side-by-side builds, optional [Fathom](https://github.com/jdart1/Fathom) and Syzygy support, rating settings, training and troubleshooting.

## Inside the repository

| Path | Contents |
| --- | --- |
| [`src/`](src/) | Board, search, evaluator, UCI protocol, human move model and weights |
| [`web/`](web/) | Local Python server and browser board |
| [`tools/endgames/`](tools/endgames/) | Native table generators and independent reference downloads |
| [`training/`](training/) | Data preparation, self-play, fitting and checkpoint tools |
| [`tests/`](tests/) | Rules, search, evaluator, UCI, browser and endgame checks |
| [`benchmarks/`](benchmarks/) | Replayable games, puzzle answers and measurement instructions |

### Credits

The opening book adapts [evaluations and statistics by MyChessLab](https://mychesslab.uk/) ([source data](https://huggingface.co/datasets/mychesslab/open-chess-evals/tree/f5e7175b4b9d910f0d08240ae095a98617e0e9d4), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)). Games, puzzles and analysis data come from the [Lichess open database](https://database.lichess.org/). The board uses DM Sans under the [SIL Open Font License](web/OFL.txt).
