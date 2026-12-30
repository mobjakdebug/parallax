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

For the strongest opponent, move the slider all the way to **3200 target** or turn on **Full power**. Both select unrestricted search with one second per move. The [3200 Elo target remains unverified](#benchmarks). Choose **400–2800** for human-style play.

For a faster first build, use `make -j2 FOUR=0` to skip generating the embedded tables. [Build options and platform notes →](docs/GUIDE.md#build-and-play)

## One position, two questions

In the [Evans Gambit](http://127.0.0.1:8765/?example=evans), White has given up a pawn for a lead in development. Black has just played **8…Bb6**. How would you use that extra time?

<p align="center">
  <a href="http://127.0.0.1:8765/?example=evans"><img src="docs/board.png" width="880" alt="The local Parallax board analyzing the Evans Gambit after 8…Bb6. An arrow shows the white bishop moving from c1 to b2."></a>
</p>

- **What does the engine like?** The screenshot shows an earlier build choosing **9.Bb2**. In a 25,000-node search with three lines, the new build put **9.Bb5** one centipawn ahead of **9.Qb3**. Select **Explore line** and drag the slider to see how a variation unfolds. Press **Esc** to return.
- **What would a player choose?** Switch to **Play** at **1500**. The model puts **9.Nc3** first at **19.8%**, followed by **9.d5** at **18.5%**. Select a move to see the strongest reply the model found and how easy it might be to overlook.

<details>
<summary>See the move forecast for this position</summary>

<p align="center"><img src="docs/forecast.png" width="356" alt="Move forecast at 1500: Nc3 19.8%, d5 18.5%, Bb2 13.1%, Qb3 6.9%. The best reply to Nc3 is Nge7."></p>

The percentages estimate move choices at the selected rating. **Visibility** estimates the chance of spotting a near-best reply. Here, after **9.Nc3**, the model gives Black a 97.5% chance of finding such a reply in three independent looks. The human model approximates Lichess play. [How the model works →](docs/GUIDE.md#reading-a-move-forecast)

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

The current build, **North**, scored **59.77%** against the previous version, **Arc**, in [384 games](benchmarks/match-north-4ms.pgn) with a 4 ms process CPU target per move. North won 193, drew 73 and lost 118. Each opening was played with both colors. The approximate 95% interval over opening pairs was 55.55–63.98%.

North uses a [1,024-channel neural evaluator](EXPERIMENTS.md#full-strength-evaluation) for unrestricted play. It searched about 44% as many nodes per CPU second in this match. The human model retains its original 128-channel network. All **1,550 seeded searches** and **43,575 move explanations** matched Arc.

| Test | Arc | North | Conditions |
| --- | ---: | ---: | --- |
| [Included puzzles](benchmarks/README.md#puzzle-accuracy) | 482 / 500 | **485 / 500** | 25,000 nodes · development set |
| [Fresh puzzles](benchmarks/README.md#north-decisions) | 871 / 1,000 | 880 / 1,000 | 9,000 nodes · 58 gains, 49 losses; inconclusive |
| [Same puzzles, timed](benchmarks/README.md#timed-puzzles) | **818 and 876** | 759 and 851 | Solves out of 1,000 at 4 ms and 16 ms of CPU time respectively |
| [Fresh game positions](EXPERIMENTS.md#north-confirmation) | 84 preferred | **124 preferred** | Stockfish 16 judged 224 disagreements, including 16 ties, across 600 positions |
| [Strategic Test Suite](benchmarks/README.md#sts-and-arasan) | 110,525 | **117,176** | 12,000 nodes · 1,436 positions with partial credit |
| [Arasan 2026](benchmarks/README.md#sts-and-arasan) | **36 / 173** | 24 / 173 | 12,000 nodes · best or avoid moves |
| [Five-piece game positions](benchmarks/README.md#five-piece-game-positions) | 3 errors | **0 errors** | 8,000 nodes · 590 of 1,500 positions had a move that could worsen the outcome |
| [Five pieces, only move](benchmarks/README.md#five-pieces-with-only-one-correct-move) | 526 / 543 | **537 / 543** | 8,000 nodes · one move held the win or draw in each position |
| [Endgames with repetition](benchmarks/README.md#repetition-positions) | 16,560 / 16,560 | 16,560 / 16,560 | All main proof positions, including 34,012 child continuations |

In [192 games at 8,000 nodes per move](benchmarks/match-north-8000.pgn), North scored **85.68%** and used **2.45×** Arc's CPU time. The 4 ms match above is the better guide to strength under time pressure.

**How close is 3200?** At 8 seconds plus 80 ms per move, North scored 8 wins, 15 draws and 9 losses in a [rematch with Velvet 8.1.1](benchmarks/north-velvet-60.pgn), a 3201-rated opponent on the Computer Chess Index short list. That small sample, on different hardware and with one clock forfeit, leaves 3200 unverified. North also scored **62.50%** in [64 games](EXPERIMENTS.md#fixed-node-games-against-velvet) at 8,000 nodes to Velvet's 10,000, with similar total CPU time. Those games bypassed the clock.

[External match conditions and caveats](EXPERIMENTS.md#games-against-external-engines) · [Replay the benchmarks](benchmarks/README.md) · [Earlier results](EXPERIMENTS.md#search-and-endgame-experiments-after-meridian)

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

The unrestricted evaluator uses [Akimbo v1.0.0 weights](https://github.com/jw1912/akimbo/tree/v1.0.0) by Jamie Whiting ([MIT license](AKIMBO-LICENSE.txt)). The [conversion instructions](docs/GUIDE.md#full-strength-weights) reproduce the bundled coefficients. Include the license when redistributing builds with those weights.

The opening book adapts [evaluations and statistics by MyChessLab](https://mychesslab.uk/) ([source data](https://huggingface.co/datasets/mychesslab/open-chess-evals/tree/f5e7175b4b9d910f0d08240ae095a98617e0e9d4), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)). Games, puzzles and analysis data come from the [Lichess open database](https://database.lichess.org/). The board uses DM Sans under the [SIL Open Font License](web/OFL.txt).
