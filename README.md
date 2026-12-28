<p align="center">
  <img src="docs/parallax.svg" width="100%" alt="Parallax">
</p>

<p align="center"><strong>What does the engine recommend? What would a 1500 play?</strong></p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#the-last-pawn">Try a puzzle</a> ·
  <a href="docs/GUIDE.md">Full guide</a> ·
  <a href="docs/GUIDE.md#uci-example">UCI reference</a> ·
  <a href="benchmarks/README.md">Benchmarks</a> ·
  <a href="EXPERIMENTS.md">Research notes</a>
</p>

Parallax is a **C++20 chess engine** with a local browser board and a UCI interface. Play at a target rating, inspect the replies you might miss, or switch to full-strength analysis. The trained weights and opening book come with the source. The engine builds its own endgame tables from the rules of chess.

## Quick start

Install **GNU Make**, a **C++20 compiler** with thread support and **Python 3** for the board. On Ubuntu: `sudo apt install build-essential python3`.

```sh
git clone https://github.com/mobjakdebug/parallax.git
cd parallax
make -j2 native
python3 web/server.py
```

**[Open the board](http://127.0.0.1:8765)** and choose **New game** to play or **Position** to load a FEN or PGN. For a UCI GUI, select the `parallax` executable in the project root.

For a faster first build, use `make -j2 FOUR=0` to skip generating the embedded tables. [Build options and platform notes →](docs/GUIDE.md#build-and-play)

## One position, two questions

In the [Evans Gambit](http://127.0.0.1:8765/?example=evans), White has given up a pawn for a lead in development. Black has just played **8…Bb6**. How would you use that extra time?

<p align="center">
  <a href="http://127.0.0.1:8765/?example=evans"><img src="docs/board.png" width="880" alt="The local Parallax board analyzing the Evans Gambit after 8…Bb6. An arrow shows the white bishop moving from c1 to b2."></a>
</p>

- **What does the engine like?** In the one-second search above, **9.Bb2** edged out **9.h3** by one centipawn. Select **Explore line** and drag the slider to see how a variation unfolds. Press **Esc** to return.
- **What would a player choose?** Switch to **Play** at **1500**. The model puts **9.Nc3** first at **19.8%**, followed by **9.d5** at **18.5%**. Select a move to see the strongest reply the model found and how easy it might be to overlook.

<details>
<summary>See the move forecast for this position</summary>

<p align="center"><img src="docs/forecast.png" width="356" alt="Move forecast at 1500: Nc3 19.8%, d5 18.5%, Bb2 13.1%, Qb3 6.9%. The best reply to Nc3 is Nge7."></p>

The percentages estimate move choices at the selected rating. **Visibility** estimates the chance of spotting a near-best reply. Here, after **9.Nc3**, the model gives Black a 97.5% chance of finding such a reply in three independent looks. The rating slider spans 400–2800 and approximates Lichess play. [How the model works →](docs/GUIDE.md#reading-a-move-forecast)

</details>

## The last pawn

<p align="center">
  <a href="http://127.0.0.1:8765/?example=promotion"><img src="docs/last-pawn.svg" width="880" alt="White to move with king a8, pawn b7 and knight b3 against the black king on a6. After 99 halfmoves without a capture or pawn move, which promotion wins?"></a>
</p>

**[Play the puzzle](http://127.0.0.1:8765/?example=promotion)** on the running local board. Try any piece or move the pawn yourself. The board keeps the answer hidden until you move or select **Show solution**.

<details>
<summary>Why only one promotion wins</summary>

**1. b8=B!** leaves Black two squares, **b5** and **b6**. With help from the king, the bishop and knight can force mate. A queen or rook covers both escape squares and stalemates Black. A second knight gives check but cannot force mate here.

```sh
./parallax analyze 1000 'K7/1P6/k7/8/8/1N6/8/8 w - - 99 1'
```

The default build returns `bestmove b7b8b`, `score mate 31` and the [complete 61-ply line](benchmarks/last-pawn.pgn). To jump to the final position, choose **Show solution → Explore line** and press **End**.

</details>

One more to try: **[Down a queen](http://127.0.0.1:8765/?example=repetition)**. Remove and restore the move history to see the same board change from a draw to mate in seven. All three examples are available under **Position → Try an example**. **My board** returns to your saved game.

## Benchmarks

The release played the original engine under two limits. Each match used **480 distinct openings**, played once with each color. The two opening sets were disjoint.

| Limit per move | Wins · draws · losses | Score | Approx. 95% interval | Games |
| --- | ---: | ---: | ---: | --- |
| [8,000 nodes](benchmarks/README.md#replay-the-960-game-match) | 319 · 369 · 272 | **52.45%** | 50.12–54.78% | [PGN](benchmarks/match-8000.pgn) |
| [4 ms process CPU target](benchmarks/README.md#replay-the-4-ms-cpu-match) | 417 · 303 · 240 | **59.22%** | 56.81–61.63% | [PGN](benchmarks/match-cpu-4ms.pgn) |

Both results describe this opponent and these short searches. The scores count a draw as half a point. Neither result establishes a tournament Elo rating.

| Test | Result | Conditions |
| --- | ---: | --- |
| [Included puzzle suite](benchmarks/puzzles-25000.tsv) | **479 / 500** | 25,000 nodes per puzzle · exact first move |
| [Confirmation puzzles](EXPERIMENTS.md#confirmation-at-18000-nodes) | **1,671 / 1,988** | 27 more solved than the original at 18,000 nodes |
| [Search throughput](EXPERIMENTS.md#cpu-measurements) | **+6.5% to +9.9%** | Two CPU tests against the previous control · 480 identical search trees |
| [Endgames with repetition history](EXPERIMENTS.md#selection-at-a-fixed-proof-budget) | **16,559 / 16,560** | Independently verified decisions · ordinary search on exhaustion |

[Replay all 1,920 games and run the benchmarks →](benchmarks/README.md)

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
