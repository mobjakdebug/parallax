# Measuring Parallax

The [benchmark guide](benchmarks/README.md) lists commands you can run from a fresh checkout, including replays of the [fixed-node](benchmarks/match-8000.pgn) and [process CPU](benchmarks/match-cpu-4ms.pgn) matches. This notebook describes the development environment. Names such as `meridian` and `base` identify frozen builds. Paths under `runs/` refer to local research data outside the repository. Neither a frozen opponent nor a downloaded table is required to build the engine.

## Direct comparison with the original engine

`meridian` is installed as `./parallax` (SHA-256 `1acbdabf22ec51bed31834e0f0e3a183db05c9327ad62b1937a4da2568ae710a`). We compared its UCI output with saved answers from `base` (`fb370c9a2640bab49c419b0a92e92cc3049c57a1a138a05c23bb393882b32260`). The strict development split below excludes five of the original 2,000 hard puzzles. Both engines used one thread, 8 MiB of hash cleared between puzzles and a 12,000-node limit.

| Puzzle rating | Positions | `base` solved | `meridian` solved | Gained | Lost |
| --- | ---: | ---: | ---: | ---: | ---: |
| 2000–2199 | 400 | 370 | 375 | 7 | 2 |
| 2200–2399 | 397 | 340 | 344 | 14 | 10 |
| 2400–2599 | 399 | 326 | 334 | 17 | 9 |
| 2600–2799 | 400 | 285 | 294 | 17 | 8 |
| 2800–2999 | 399 | 264 | 278 | 22 | 8 |
| **Total** | **1,995** | **1,585** | **1,625** | **77** | **37** |

The gain was **2.005 ± 0.533 percentage points** (paired SE). The engines disagreed on 157 first moves. In 55 positions `meridian` reached the cap with a lower bound and reported only the root move. Those 55 accounted for 31 gains and two losses. The other 1,940 positions accounted for 46 gains and 35 losses. The split by bound is descriptive: it depends on how the new engine searched. On this suite `meridian` matched `citadel` on every move, score, depth and node count, so the CPU optimizations do not explain the puzzle gain at equal nodes.

The strict public suite retained 498 of 500 puzzles. At **25,000 nodes** `meridian` solved **477**, up from 471 for `base` (nine gains, three losses and two other changed choices). The difference was +1.205 ± 0.694 percentage points. These counts use the annotated first move. Both this test and the harder development suite have been used during development.

On **3,344 scored development histories**, the original and release UCI executables each searched 40,128,000 nodes (12,000 per position). Mean annotated loss fell from **18.855 to 18.126 cp**, a paired improvement of **0.729 ± 0.304 cp**. Of 147 changed moves, 77 scored better, 65 worse and five tied. Each position has an annotation for every legal move. Loss is measured against its best annotation and capped at 400 cp. The release again matched every `citadel` move, score, depth and node count.

### Confirmation at 18,000 nodes

We ran the two UCI executables on the previously allocated confirmation sets, preserving the blind and final sets. The order of the 4,224 positions and the engine order within each pair were frozen before the run. Both engines used one thread, a fresh 8 MiB hash and a cap of 18,000 nodes per position. `runs/next/decision_audit.py` reconstructed the sample from the original annotations, checked all 8,448 recorded lines against the legal game histories and independently recomputed the results.

| Sample | `base` | `meridian` | Better / worse | Paired improvement (approx. 95% interval) |
| --- | ---: | ---: | ---: | ---: |
| Puzzles solved | 1,644 / 1,988 | **1,671 / 1,988** | 70 / 43 | **+1.36 pp** (+0.31 to +2.40) |
| Mean loss on 2,236 scored histories | 15.729 cp | **15.319 cp** | 63 / 43 | **+0.409 cp** (−0.174 to +0.992) |

The puzzle result gives an exact two-sided paired sign-test probability of 0.0141 on the 113 disagreements in correctness. Among the 33 puzzles where `meridian` returned a lower bound, there were 22 gains and one loss. On scored histories the 21 lower bounds included 15 gains and three losses. The scored comparison excludes `g4285` and is inconclusive. These positions were also used to compare earlier candidates. The intervals describe variation across positions and do not account for candidate selection.

`meridian` matched the archived `citadel` move, score, depth and node count on all 4,224 positions. Against `base`, throughput rose **5.90%** (log SE 0.0010) over 176 alternating blocks of 24 positions. `base` used 84.558 process CPU seconds for 75,334,648 nodes; `meridian` used 79.766 seconds for 75,264,309. A few searches ended below the cap. The comparison with `rampart` below isolates throughput with identical search trees.

### Independent move review

In a separate sample of **3,655 development games**, `meridian` differed from `base` on 302 decisions at 12,000 nodes and agreed with `citadel` on all 3,655. Stockfish 16 evaluated each of the two resulting positions with the game history, one thread and a fresh 8 MiB hash. The comparison reused all 604 archived child scores at 50,000 nodes. At 250,000 nodes it reused 360 scores and calculated the missing 244. The table reports gains for `meridian` in cp, clipping each signed difference to ±300 and counting agreements as zero.

| Judge nodes per child | Opening (483) | Middle (2,184) | Ending (988) | All (3,655) | Better / tied / worse among 302 changes |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 50,000 | +0.240 ± 0.148 | +1.052 ± 0.448 | +0.877 ± 1.125 | **+0.897 ± 0.406** | 158 / 37 / 107 |
| 250,000 | +0.520 ± 0.241 | +0.884 ± 0.465 | +1.334 ± 1.347 | **+0.957 ± 0.459** | 147 / 67 / 88 |

The deeper review found 29 gains and 19 losses of at least 100 cp. The two budgets evaluated identical moves, so their estimates are correlated. The average also depends on how strongly large changes are weighted: clipping at ±100 cp gives +0.744 ± 0.227 cp at the deeper budget, and ±500 gives +0.947 ± 0.562 cp. All positions required ordinary search at the root. These are development measurements with a finite judge budget.

### Rating behavior

We compared `base`, the corrected `rampart` control and `meridian` at settings 400, 875, 1500, 2175 and 2800. The sample used 96 opening, 96 middlegame and 96 endgame histories from different development games, excluding all 864 timing positions and the archive overlap. The five caps (127, 1,200, 3,600, 6,400 and 9,200 nodes) rotated among settings. **All 1,440 searches** matched across the three engines, including moves, ponder replies, lines, scores, node counts and the explanations for 41,905 candidate moves. The comparison ignores elapsed time and NPS.

In a separate test of eleven constructed small endings, we supplied each position both with its game history and as a fresh FEN. All **110** transcripts matched `rampart`. Relative to `base`, 45 of 55 history transcripts changed, including 11 first moves. All affected histories contained repeated diagrams. The older mate lookup could ignore a future draw claim, whereas the corrected rating solver checks branches and resumes ordinary search when its proof allowance runs out.

Five of 55 fresh-FEN transcripts changed relative to `base`, including two first moves. All five came from `k5B1/3P4/2K5/8/8/8/8/8 w - - 8 5`. In isolation the original program reproduced all five release answers. Searching a bishop-and-knight ending first changed all five original transcripts, even with `ucinewgame` between searches, and changed the sampled moves at 2175 and 2800. Knight promotion could use a previously initialized mate table. `tests/rating_cache.py` reproduces the sequence. `meridian` gave the same five answers before and after that search, as did the lightweight and five-piece builds on their respective CPU targets. A separate cold run of the original also matched all five release answers for the history version of this promotion fixture.

Across the default, lightweight, five-piece and bundled Fathom executables, `tests/parallel_search.py` checked 192 different openings at two, three, four or six threads. This included 96 MultiPV requests, 64 move restrictions and 39 additional interrupted infinite searches. All 192 seeded rating searches reproduced their clean transcripts after analysis, with no intervening hash clear.

The first lightweight comparison mixed a portable build with a host-specific `-march=native` control. Printed explanations differed on the first position. We kept the failure log and repeated the comparison with a full-size control built for each target. **All 576 rating transcripts per target** matched, as did 36 strength switches, 108 mate/infinite round trips and two checks for the two-minor cache. Comparing the two CPU targets directly, 425 of 576 explanations differed; the search lines, best moves and ponder replies all matched. The native compiler used fused multiply-add instructions for some floating-point computations in the rating model. This target dependence is separate from the integer position evaluator.

## Search interruption

The first search of a late root move asks only whether it beats the current leader. On a fail-high, a normal search then establishes the value and a continuation. A deadline in between used to discard the move. Parallax now retains a successful **full-depth** probe through an aspiration retry. For an interrupted in-window verification the scout must have exceeded the leader by at least 10 centipawns. A reduced search alone cannot replace the leader. Only `alpha + 1` is reported as a lower bound. Completed MultiPV rankings and existing mating lines are protected.

The control with this rule (`anchor`) solved **1,627/2,000** hard development puzzles at 12,000 nodes, compared with **1,589/2,000** for `base`. The 41 gains and three regressions were on matched positions. This set was used to select the threshold. It is a development result.

An independent judge checked 4,000 balanced development positions, one per game, with histories. Both players received 12,000 nodes, one thread and 8 MiB of hash, cleared between positions. For disagreements, Stockfish 16 evaluated each resulting position separately for 50,000 nodes with fresh hash. The signed difference was clipped to ±300 cp before averaging across **all** positions. The change affected 65 decisions; 12 gained at least 100 cp and three lost at least 100 cp. The mean improvement was **0.715 ± 0.249 cp** (one standard error). The judge is itself a limited search. This run preceded the corpus-overlap audit below.

## Paired matches

Each row reports results for the first player. The engine workers use one thread, 16 MiB of hash, fresh search histories at the start of each game, and no opening book after the supplied line. The match controller checks every chosen move and caps games at 300 plies. No position is adjudicated by its evaluation.

| Players | Nodes/move | Pairs | Wins | Draws | Losses | Score ± SE | Ply caps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `anchor` vs `base` | 8,000 | 480 | 340 | 358 | 262 | 54.06% ± 0.92% | 23 |
| `spear2` vs `anchor` | 5,500 | 512 | 386 | 351 | 287 | 54.83% ± 1.22% | 37 |
| `guard2` vs `spear2` | 8,000 | 512 | 326 | 372 | 326 | 50.00% ± 1.26% | 18 |
| `focus3` vs `anchor` | 8,000 | 512 | 328 | 381 | 315 | 50.63% ± 1.21% | 28 |
| `parry0` vs `spear2` | 8,000 | 640 | 413 | 497 | 370 | 51.68% ± 1.08% | 33 |
| `spear2` vs `anchor` | 14,000 | 448 | 293 | 369 | 234 | 53.29% ± 1.26% | 18 |
| `parry2` vs `spear2` | 8,000 | 320 | 208 | 248 | 184 | 51.88% ± 1.53% | 18 |
| `corr2` vs `anchor` | 8,000 | 320 | 202 | 223 | 215 | 48.98% ± 1.54% | 23 |
| `parry8` vs `spear2` | 8,000 | 320 | 213 | 229 | 198 | 51.17% ± 1.51% | 12 |
| `vector` vs `citadel` | 10,000 | 648 | 417 | 483 | 396 | 50.81% ± 1.09% | 69 |
| `vanguard` vs `citadel` | 12,000 | 640 | 406 | 500 | 374 | 51.25% ± 1.07% | 67 |
| `marshal` vs `insulated` | 12,000 | 960 | 631 | 734 | 555 | 51.98% ± 0.86% | 87 |
| **`meridian` vs `base`** | **8,000** | **480** | **319** | **369** | **272** | **52.45% ± 1.19%** | **32** |

The installed release scored **52.45% against the original** on 480 new openings, with an approximate 95% interval of **50.12–54.78%**. Pair totals of 0, ½, 1, 1½ and 2 points occurred 29, 101, 195, 104 and 51 times respectively. The exact two-sided sign-flip probability was 0.0445, conditional on the pair margins. This is a narrow result for these engines and this budget. Both workers used the same objects as the corresponding UCI binary and matched 32 UCI searches apiece before play. All 960 games passed independent replay, including opening, termination and search accounting. Across all 13 fixed-node comparisons the ledger counted 6,312 distinct opening diagrams.

`meridian` used 445.72 CPU seconds for 467,931,006 nodes and `base` used 505.63 for 493,292,854. Exact table answers can finish below the node cap. Syzygy found 20 and 21 outcome regressions respectively among 6,446 five-piece decisions, and none among 6,907 four-piece and 1,583 three-piece decisions. The optional five-piece tables were disabled for the match.

Separately, the first eligible reset in each game yielded 312 four-piece positions and 79 five-piece rook endings across all five supported families. At a one-node limit the default and five-piece builds respectively returned table answers preserving the theoretical result in all 391 cases. The original game moves also preserved the result at those entries. This checks table behavior on real game histories; the match score above uses the original moves.

`anchor` includes the search-interruption rule and the earlier on-demand endgames; it predates the embedded tables. `spear2` changes the quiet-move features, weights and scaling together. It rewards threats to more valuable pieces, forks and interpositions. Its value network is identical to `anchor`'s. The game scores describe these opponents and budgets only.

The PGN opening moves identify the books and shuffled offsets as follows. The earlier note identifying December as the first book was incorrect. Paths are relative to `runs/next/`.

| Book | Seed | First player and starting offset |
| --- | ---: | --- |
| `starts-jan.new.txt` | 738156 | `anchor` 0 |
| `starts-nov.new.txt` | 620018 | `spear2` 0, `guard2` 512, `focus3` 1024, `parry0` 1536 |
| `starts-jan.new.txt` | 448017 | `spear2` 0, `parry2` 448, `corr2` 768, `parry8` 1088, `vector` 1408 |
| `openings/fresh.txt` | 629133 | `vanguard` 0, `marshal` 640, `meridian` 1600 |

Every diagram occurs once per match, with both colors. Different shuffles of January share openings with `anchor`–`base`. Excluding those openings leaves 349 pairs for `spear2` at 14,000 nodes (53.51% ± 1.42%), 237 for `parry2` (52.95% ± 1.74%), 239 for `corr2` (50.31% ± 1.79%), 250 for `parry8` (51.50% ± 1.75%) and 501 for `vector` (50.45% ± 1.25%). These subsets describe sensitivity to overlap. They are part of the original matches. `runs/next/ledger.py` checks segment boundaries against the saved games and records input hashes, results and overlap. `tools/score_match.py` separately replays the games, verifies terminations and checks search totals where the original PGNs include them.

Independent replay of the 1,296 `vector`–`citadel` games verified all 648 opening pairs, including the 147 previously used diagrams. The paired result is consistent with equal strength. Five-piece Syzygy found 15 moves that worsened the theoretical outcome in 5,277 five-piece decisions for `vector` and 18 in 5,235 for `citadel`. Neither engine worsened an outcome in the combined 9,064 four-piece or 1,346 three-piece decisions.

For subsequent matches, `runs/next/openings.py` sampled balanced November 2025 positions after 12–24 plies. Both players had a rating of at least 1650, each game lasted at least 40 plies and the annotation was within 50 cp of equality. The selection excluded previously used diagrams, evaluation sets, and training and validation overlaps. `check_openings.py` independently replayed all 4,404 selected starts, checked SAN and source annotations, and excluded six additional development-game prefixes. The resulting **4,398** starts in `openings/fresh.txt` have SHA-256 `3dc7e646ad4d4dfc7ddb089143af889fb880b0ab1435f092c05509ac39006378`. `fresh.py` assigns disjoint intervals of the same shuffle (seed 629133), saves each completed game and verifies the PGN against the book.

All 1,280 `vanguard`–`citadel` games passed replay and search accounting. The ledger found 640 new opening diagrams, bringing the total to 4,872. `vanguard` searched 1,011,336,413 nodes in 1,102.74 CPU seconds; `citadel` searched 1,011,077,063 in 1,088.82. Syzygy found 16 and 17 outcome regressions respectively in 9,155 five-piece decisions, and none in 9,418 four-piece or 1,451 three-piece decisions. The score does not establish an advantage for the quiet-move prior.

`marshal` won its fixed-node comparison with `insulated` on 960 additional pairs. The approximate 95% interval was 50.28–53.67%, with a two-sided paired sign-flip probability of 0.0242. All 1,920 games passed independent replay. The two engines searched 1,495,577,485 and 1,495,332,051 nodes respectively in 1,671.53 and 1,588.39 CPU seconds. This amounts to **4.96% lower throughput** for `marshal`. The opening losses in the separate judge study, cost per node and number of candidates tested warrant an independent comparison under equal time before changing the production prior.

### Supplementary process CPU match

After the fixed-node test, `meridian` and `base` played [960 more games](benchmarks/match-cpu-4ms.pgn) with **4 ms of process CPU time per move**. The release scored **59.219%** (417 wins, 303 draws, 240 losses), 59.69% as White and 58.75% as Black. The approximate 95% interval over 480 opening pairs is **56.81–61.63%**. The two-sided sign-flip probability conditional on the observed pair margins is 6.23 × 10⁻¹³. This result applies to these engines at a very short time control on this machine. The fixed-node result above remains a separate comparison.

The openings occupied offsets 2080–2559 of `openings/fresh.txt` with seed 629133. All 480 diagrams were distinct from the 6,312 used in previous matches. Each pair ran on the same logical CPU with colors exchanged. The 37 games capped at 300 plies counted as draws. Excluding both games in each affected pair leaves 444 pairs and a release score of 59.57%.

The workers linked the same engine objects as the fixed-node match and each passed 32 UCI comparisons before play. Both used one thread, 16 MiB of hash, zero move overhead and no opening book. Only the match workers substituted `CLOCK_PROCESS_CPUTIME_ID` for the steady clock. They checked time every 128 search nodes and at iteration boundaries. A separate `std::clock` measurement around each search recorded actual usage. Searches reaching the target averaged 4.085 ms for `meridian` and 4.088 ms for `base`. Other moves finished early, including 3,859 zero-node table answers for `meridian`. There were no time forfeits.

Independent replay verified all 960 games and 127,475 search records against the opening assignments and per-player totals. `meridian` searched 251,533,526 nodes in 240.193 CPU seconds and `base` searched 244,237,143 in 251.989. Syzygy found zero outcome regressions in the release's 3,218 four-piece and 641 three-piece moves. With five pieces, the release worsened the result on 29 of 3,383 moves and the original on 32 of 3,386. Both used the default builds. The [public replay command](benchmarks/README.md#replay-the-4-ms-cpu-match) checks the PGN and its aggregate metrics.

## Independent position sets

The split script compares complete piece placement, ignoring turn, castling rights, en passant and the clocks. It drops diagrams found in the checked training or validation corpora, then gives each remaining diagram to the first set in which it appeared. The audit covers the action, paired, human, teacher and validation samples; `deep.rows`, `pv64.rows` and `wide.compact`; the self-play archive; and every position after a move in the June–October 2025 game archives. It cannot exclude unseen sources or relationships between different positions from the same opening.

The frozen manifest `runs/next/ratings/independent.json` has SHA-256 `ac4faf33df1f9cfa032a47e76912d3c2b117144c9bdfadd69dbd899cee65a04f`. It contains 23,367 distinct diagrams from 25,543 records. The final sets contain 1,986 of 2,000 puzzles and 3,644 of 4,000 positions with game histories (470 opening, 2,182 middlegame and 992 endgame). Separate confirmation data includes 1,989 puzzles and 2,247 positions with scores for all legal moves.

New comparisons use `runs/next/ratings/strict.json` (SHA-256 `337c87ff7f7bcbf53743a87a9a6a304fce4be4655a235de22e0b9b235dbd74e8`). The stricter audit also checks the first eight plies of the source principal variations, the January validation sample and the opening diagrams. It retains 1,988 confirmation puzzles, 2,237 scored holdout positions and 3,656 development games.

The five-piece archive study incidentally included eight diagrams from this manifest: one development game, one scored holdout, three final games and three blind games. `runs/next/bridge/overlap.json` (SHA-256 `f59763d8f6df462227a7955608564897d04e986fcf2fd100c8e68c387c1ad1fd`) records these exclusions separately so existing manifests and results remain reproducible. The archive analysis below omits all eight. Future reserved game evaluations exclude the six affected IDs, leaving **1,093 final and 5,336 blind game positions**. All 1,984 final puzzles remain reserved.

## Full-strength candidates

`citadel` is the control with embedded three- and four-piece endings. `vanguard` applies the new quiet-move prior only to full-strength play. `vector` adds a faster integer network implementation, and `vectorblend` also changes the value weights. The table gives the **change in loss** relative to `citadel`, averaged over 24 node limits up to 18,000 per position. Negative values favor the candidate. Puzzle loss is measured in percentage points; the scored positions use centipawns.

| Candidate | Confirmation puzzles | Scored holdout | Solved at 18,000 nodes |
| --- | ---: | ---: | ---: |
| `citadel` | baseline | baseline | 1,671/1,988 |
| `vanguard` and `vector` | +0.036 ± 0.396 | −0.677 ± 0.405 | 1,672/1,988 |
| `vectorblend` | +0.731 ± 0.494 | −0.289 ± 0.508 | 1,659/1,988 |

`vanguard` and `vector` made identical choices at every measured budget. The `vector` comparison gained 74 puzzles and lost 73 at the last budget. With 12,000 nodes per engine, Stockfish 16 judged the 774 disagreements on the development games at 50,000 nodes per resulting board. The mean clipped gain across all 3,656 positions was +0.130 ± 0.520 cp, including −2.600 ± 1.011 cp across 483 openings.

The later `marshal` confirmation uses the same 1,988 puzzles and **2,236** scored positions after the archive exclusion (`g4285`). Both controls were rescored on the same subset. Against `citadel`, the mean puzzle loss changed by +0.036 ± 0.411 percentage points and scored loss by −1.098 ± 0.380 cp. Against `vanguard`, the differences were +0.000 ± 0.335 points and −0.422 ± 0.350 cp. At the last budget `marshal` solved 1,677 puzzles, with 74 gains and 68 losses against `citadel`. The paired game comparison above followed this test.

Increasing the judge's budget to 250,000 nodes on those same disagreements gave +0.197 ± 0.559 cp overall. The split was −2.484 ± 1.032 cp in the opening, +0.596 ± 0.664 cp in the middlegame and +0.625 ± 1.368 cp in the ending. The two judging budgets use the same positions and engine choices, so their errors are correlated. The opening result and the January match leave the benefit of this prior uncertain.

For the rating model, `tests/rating_equivalence.py` compares seeded UCI transcripts, replays PVs and replies and checks the move probabilities. Each of `vanguard`, `vector`, `vectorauto` and `classic` matched `citadel` on 576 comparisons including 36 full-strength round trips. `vectorblend` changed 448 transcripts and 25 best moves. Its network stays separate from production.

Two cache interactions required separate controls. `policy` clears the transposition table and move histories when switching between the rating model and analysis, including `go mate` and `go infinite`. `insulated` also prevents a previous analysis of a two-minor ending from changing a later rating search that captures into that material. A direct request for the two-minor ending remains eligible for the original solver. `policy` and `insulated` produced identical full-strength evaluations, PVs, scores, depths, node counts and best moves on 768 positions at 6,300 nodes. With five-piece Syzygy loaded, the latest build passed 80 analysis transitions and two checks for the two-minor cache.

The frozen `insulated` executable has SHA-256 `fd639af14637c067fd7dbdde704087713cbff0f9b3f96306caf3c8dba214a126`. Both `citadel` versus `insulated` and `insulated` versus the lightweight build matched on all 576 rating comparisons, with 36 strength changes per engine. Each candidate also passed 108 transitions through mate and infinite searches and two checks for analysis warming the two-minor solver. The latter tests begin with a capture into KBNK and compare the **entire** rating transcript. Before the fix the move stayed the same, but the evaluation changed from +1,837 cp to mate in 26.

### Development screens

These comparisons use 1,995 hard puzzles and 3,344 scored positions from the strict development split. Each position contributes one paired change in mean loss over 24 node limits up to 12,000. Negative changes favor the candidate. The two speed columns give the ratio of nodes per process CPU second to `citadel` in the same test. The candidates change the tree, so these ratios describe the cost of reaching a fixed node count. These screens were used to select experiments and are subject to selection bias.

| Candidate | Puzzle loss (pp) | Scored loss (cp) | Puzzle speed | Scored speed |
| --- | ---: | ---: | ---: | ---: |
| `citadel` | 23.020 baseline | 20.724 baseline | 1.000 | 1.000 |
| `vanguard` | −1.109 ± 0.380 | −0.682 ± 0.367 | 0.983 | 0.991 |
| `marshal` | −1.247 ± 0.390 | −1.293 ± 0.368 | 0.949 | 0.945 |
| `sentry` | −0.660 ± 0.386 | −1.259 ± 0.379 | 0.901 | 0.902 |
| `herald` | −1.239 ± 0.389 | −1.243 ± 0.325 | 0.946 | 0.953 |
| `lancer` | −1.222 ± 0.389 | −1.267 ± 0.378 | 0.949 | 0.937 |
| `pierce` | −0.909 ± 0.387 | −1.274 ± 0.368 | 0.959 | 0.954 |
| `harrier` | −0.675 ± 0.278 | −0.382 ± 0.250 | 0.988 | 0.986 |
| `stoop` | −0.207 ± 0.228 | +0.142 ± 0.205 | 0.990 | 0.983 |
| `glide` | +0.614 ± 0.421 | −0.275 ± 0.389 | 0.958 | 0.976 |
| `contour` | +0.785 ± 0.370 | −0.029 ± 0.338 | 0.967 | 0.966 |

`marshal` augments the quiet prior with information about repeated replies to earlier candidate moves. `sentry` restricts which cutoffs supply that information. With at least 29 pieces left, `herald` keeps the original prior and `lancer` keeps the original scaling. All 736 seeded `marshal` rating comparisons matched `insulated`, including the history fixtures. `harrier` tests tighter quiescence pruning separately.

Stockfish 16 judged the same 805 `marshal` disagreements at two budgets per child. The changes below are **gains** across all positions, including agreements. Each pair of judge runs used the same moves and game histories. The overall result remains inconclusive, with a possible loss in the opening.

| Judge nodes | Opening (483) | Middle (2,184) | Ending (989) | All (3,656) |
| ---: | ---: | ---: | ---: | ---: |
| 50,000 | −1.476 ± 0.832 | +0.433 ± 0.729 | +0.185 ± 1.284 | +0.114 ± 0.568 cp |
| 250,000 | −1.909 ± 0.861 | +0.888 ± 0.750 | +0.053 ± 1.405 | +0.292 ± 0.598 cp |

`glide` and `contour` interpolate the four value heads. The feature weights and the rating evaluator are unchanged. Both integer implementations passed independent scalar comparisons on 166,363 validation positions and 125,666 positions from a second corpus. Slight improvements in the static prediction metric did not carry over to the puzzle screen. The fitted heads remain experimental.

### Capture ordering

The capture study samples the first eight plies of principal variations containing a choice between captures. It uses 1,600,000 training decisions and 50,000 validation rows. No complete state was shared between the two sets. Removing repeated validation diagrams and 35 placements also seen in training left 49,852 distinct diagrams. The exported integer model (`runs/next/captures/prior.inc`, SHA-256 `fb044ce7945b3062fb0aff220815b6c27a430d1fbc8962250d375de4fffaf82c`) was evaluated separately from the floating-point trainer.

| Capture priority | Annotated move first | Mean rank |
| --- | ---: | ---: |
| Static | 34,269 (68.74%) | 1.4164 |
| Static with a recapture bonus | 34,527 (69.26%) | 1.4064 |
| Learned | 37,578 (75.38%) | 1.3169 |

Relative to the static order, 7,234 decisions improved to first place and 3,925 fell from first place. This measures prediction of a principal-variation move. Search also pays for feature extraction, often has a hash move already, and can prefer a different move that produces a cutoff sooner. The weights remain experimental.

### CPU measurements

The network experiments preserve integer arithmetic. `classic` uses the `citadel` ordering; `vectorauto` and `vector` use the `vanguard` ordering. `classic` and `vector` request a 256-bit preferred vector width for the network translation unit. `vectorauto` leaves that choice to the compiler. The ratios below are geometric means of paired speeds; 1.02 means 2% more nodes per process CPU second. Parentheses give the standard error of the log ratio.

| Candidate / control | 20 alternating benchmark rounds | 576 development histories |
| --- | ---: | ---: |
| `classic` / `citadel` | 1.0194 (0.0085) | 1.0118 (0.0031) |
| `vectorauto` / `vanguard` | 1.0289 (0.0065) | 1.0277 (0.0029) |
| `vector` / `vanguard` | 1.0263 (0.0061) | 1.0133 (0.0031) |

`runs/next/field_speed.py` compares the per-position benchmark moves, depths and node totals. `runs/next/position_speed.py` checks the UCI output after removing only time and NPS. All comparisons matched within the groups above. The history test uses 24 blocks of 24 positions, eight from each phase, sampled from strict development games with seed 813149. Each engine searched 18,432,000 nodes (32,000 per position) with one thread and fresh 8 MiB hash. The runs alternated order on the same logical CPU on an AMD EPYC 7571 virtual machine. These speed ratios depend on the host and compiler.

On the next 576 histories from that shuffle, GCC profile-guided compilation (`guided`) achieved 1.0051 (0.0048) relative to `policy`; the link-time trial (`linked`) achieved 0.9837 (0.0031). All three produced identical UCI trees. With `insulated` as control, the first 576 positions of a new shuffle (seed 553713, 40,000 nodes, 8 MiB hash) gave 1.0318 (0.0045) for the `vanilla` integer kernel and 1.0394 (0.0037) for `bigpages`. These are separate experiments; the effects cannot be added. An aligned heap allocation could leave huge-page advice on memory retained by the allocator after a resize. A separate Linux mapping releases the advice when the table shrinks.

The next 576 and 288 histories of that shuffle gave the following paired speed ratios against `insulated`. The 8 MiB run searched 23,002,922 nodes per engine and the 32 MiB run 27,648,000. All UCI transcripts matched after removing time and NPS. The two columns use different budgets and positions, so they do not isolate the effect of hash capacity.

| Candidate | 8 MiB, 40,000 nodes | 32 MiB, 96,000 nodes |
| --- | ---: | ---: |
| `vanilla` (integer kernel) | 1.0230 | 1.0216 |
| `mapalign` (aligned mapping) | 1.0319 | 1.0585 |
| `alignnet` (mapping and alternate kernel) | 1.0519 | 1.0745 |
| `alignvanilla` (mapping and `vanilla`) | 1.0676 | 1.0974 |

`alignvanilla` took 26.103 versus 27.864 CPU seconds with 8 MiB and 31.200 versus 34.241 with 32 MiB. The standard errors of its log ratios were 0.0028 and 0.0020. It matched all 736 rating comparisons, including 46 switches to full strength and back, and passed 138 mate/infinite transitions. Linux can ignore huge-page advice, and the actual backing varied across runs.

The next comparison reserved 864 distinct histories in advance, 288 each from opening, middle and ending. For openings it took previously unused game prefixes after 12–24 plies and rejected known evaluation diagrams. `runs/next/cpu/disjoint.json` records the allocation (seed 7530439, SHA-256 `28e06496fe9c3d89c5fecf672f9e84c8811f911b6328195f93a070a395237c22`). The first 384 histories were used for selection. Each engine searched 18,432,000 nodes with 32 MiB of hash. All 384 UCI trees matched. Relative to `insulated` (23.256 CPU seconds), `alignvanilla` reached 1.0294× (22.587 s, log SE 0.0040) and `breeze` reached **1.0585×** (21.968 s, log SE 0.0045).

`breeze` combines a separate aligned Linux hash mapping with precomputed feature offsets and integer evaluation. The AVX2 path squares clipped activations before shifting two bits. A square modulo four is always zero or one, so this gives the same result as rounding to the nearest integer. The 256-channel path widens the two sums before subtraction. Both widths passed 14,889 position checks and 3,472 output comparisons each with the native and scalar implementations. The wide test uses synthetic coefficients; production keeps the 128-channel weights (SHA-256 `05cf3cf2cd99f39ddf7ebaf3e2bcb73626b791395bdbc2d6ce416994c9edae9a`).

`meridian` combines that kernel with the selected history solver below. The remaining **480 histories** were reserved for the combined executable. The test pinned both engines to the same logical CPU, alternated their order in pairs, cleared the hash before each position, and compared every UCI information line and best move after dropping time and NPS. All 480 transcripts were identical. Both arms used every allocated node.

| Positions | Nodes per position | Hash | `rampart` CPU | `meridian` CPU | Paired speed ratio (log SE) |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 288 | 100,000 | 32 MiB | 35.412 s | 32.232 s | **1.0987** (0.0047) |
| 192 | 40,000 | 8 MiB | 9.271 s | 8.702 s | **1.0654** (0.0045) |

The ratios are geometric means over blocks of 24 histories, eight from each phase. The corresponding approximate 95% intervals using Student's *t* on the block log ratios are 1.087–1.110 and 1.054–1.077. They describe variation among the blocks on this host. The table sizes and work limits use different positions. These results measure throughput; playing strength requires a game comparison.

The release evaluator matched the scalar reference on 166,363 and 125,666 positions in two validation corpora. Ten successive hash settings (1, 2, 3, 8, 31, 32, 64, 5, 4, 1 MiB) reproduced the control's searches. No huge-page hint reached the heap, and shrinking to 1 MiB released the last hinted mapping. A separate Linux test under AddressSanitizer and UndefinedBehaviorSanitizer rejected ten allocations and ten huge-page hints deliberately. Every hash bucket remained usable, and the allocator released all 20 successful mappings including their alignment padding.

## Exact endgames

The default build generates 69,949,259 bytes of four-piece data and 561,152 bytes of three-piece data. The four-piece image includes signed distance-to-zeroing, clock-dependent mate transitions and continuations. The native and Fathom-enabled generators produced identical images. In a seeded sample, all 450,000 four-piece probes (15,000 per material class) and another 92 en-passant probes matched unrounded Syzygy. Native solvers run first for covered material; optional Fathom handles other eligible positions and serves as a reference library.

For KPK a win can require different mate lengths depending on the halfmove clock. Each side has a dictionary of curves indexed by the extra time beyond the first winning push deadline. `tests/pawnmate.py` solves the king moves independently, using Gaviota after pawn moves. All 19,857,408 entries (24 pawn squares × 2 turns × 64² king placements × 101 deadlines, including empty slots) agreed. There are 165,676 legal states and 111,282 wins on a fresh clock. The longest mate is 56 plies fresh and 60 when the first push has a deadline.

An independent Gaviota comparison covered 146,957,924 fresh legal four-piece entries. An 0x88 Bellman verifier separately checked 14,842,750,324 clock/state entries and 1,718,251,101 legal moves, including 92,106,104 reset transitions and 21,183 en-passant cases. Assertion-enabled generation reproduced all archived placements, transitions and signed-DTZ values. The encoder round-tripped 127,460,693 distinct placements. Generation plus verification used about 77.5 CPU seconds and 214 MiB peak resident memory.

For the on-demand lightweight pawn tables, `tests/pawnbase.cpp` compared **44,040,637** legal entries against unrounded Syzygy. All outcomes and distances matched, including 41,255,805 winning entries. The maximum DTZ was 15 plies for KPPK, 26 for KNPK and KBPK, and six for KRPK and KQPK. The count covers the canonical pawn files a–d, both turns and every legal placement of the kings and companion piece.

Checkpointed UCI comparisons with unrounded Syzygy covered 12,629 moves at 1,200 three-piece roots and 38,343 moves at 3,000 four-piece roots spanning all 30 material classes. A separate four-piece mate sample replayed **199,642 plies** from 30,325 moves at 2,400 roots, including 10,432 decisive lines and 436 restricted roots. These samples use the `rampart` executable; the result files record each completed position, offsets and input hashes under `runs/next/recovery/`.

Generating a complete mate line costs more than stopping at the first pawn move. The current `sprint` measurements reduced median single-line CPU time to 8.10 µs for KPK, 7.35 µs for KRK, and 5.85 µs for KQK, from 18.22, 20.68, and 15.32 µs in `clockmate`. Measurements used the process CPU clock on an AMD EPYC 7571 virtual machine with concurrent workloads.

### Repetition and mate distance

`tests/history_reference.py` uses python-chess legal moves and bounded minimax, with Gaviota giving a lower bound on mate length and Syzygy checking the remaining fifty-move budget. All twelve constructed histories, their fresh counterparts at the same clocks, and the chosen children of decisive positions passed (5,040 reference nodes). Ten histories lengthen mate by two to eight plies; the other two turn wins into draws. A replay of the principal variation alone can miss a drawing defense.

For positions with up to four pieces, the engine packs the pieces, turn, castling rights and legally usable en-passant square into a single 64-bit history entry. The full-strength proof treats diagrams already seen twice as draws on entry. Between resets a return to the same diagram would leave less time on the clock, while a shortest forced mate must get strictly shorter on every branch. A capture or pawn move makes the previous diagrams unreachable. This allows the solver to reuse results for the same diagram and clock within one proof. The rating model retains its earlier branch order and repetition accounting.

The `rampart` control (`d3a19b717565033a085e22c76c1044a8c8e84a1c5a6ae0e48884125caa06739e`) combines distance bounds, memoization, bounded backward propagation and forward minimax. The root allowance is 8,192 proof steps. An unfinished proof returns control to the search. At 8,000 nodes `rampart` matched `insulated` on 1,024 full-strength searches. It also matched all 736 seeded rating transcripts and passed 46 strength changes, 138 mate/infinite transitions and two tests for the two-minor cache.

| History set | Roots | Original solver completed | `rampart` completed | `rampart` mean steps |
| --- | ---: | ---: | ---: | ---: |
| Constructed development | 3,360 | 2,046 | 3,359 | 60.72 |
| Longer constructed histories | 3,960 | 2,661 | 3,960 | 53.76 |
| Game archive | 7,862 | 6,232 | 7,858 | 15.61 |

All **15,177** `rampart` decisions in these three sets passed independent root minimax and checks with counts updated along individual branches. Separate checks followed 9,887 development lines, 14,215 challenge lines and 7,858 archive lines to verify the choices after the root move. The 768 restricted queen endings added 729 successful decisions and 12,377 continuation checks. These counts measure proof completion under a fixed work limit. In an actual game each unresolved case still receives an ordinary search.

### Selection at a fixed proof budget

The revised solver first asks whether a previous diagram can be reached soon enough to affect mate. It works backward from possible draw claims as the forward search grows, sharing completed layers across the requested root moves. For queen versus pawn it can also prove a draw by checking that every winning try stays inside a set of positions the defender can hold. A failed or interrupted attempt discards tentative cycles. The solver keeps a move that refutes a shorter mate, so a defender can play the longest line even when that move differs from the fresh-board table choice.

Both finalists solved all 16,400 development histories, including two earlier regressions, 768 restricted queen endings, 320 histories with multiple choices (`maze`) and 128 longer histories (`gauntlet`). The control solved 16,290. With the same 8,192-step root allowance, `watch` used 751,590 steps in total (peak 5,417), `windowpane` 757,783 (peak 6,212), and `rampart` 1,900,903 (peak 8,192). Both finalists also completed 33,714 of 33,715 isolated child lines at 4,096 steps. We chose `watch` for the lower total and peak work. The selection, CPU kernel and reserved test digest were recorded in `runs/next/repetition/selected.json` before testing the reserved histories.

Process CPU speed ratios for `watch` over `rampart` in eight shuffled rounds were 1.115× on development histories, 1.034× on longer constructed histories, 1.362× on the archive, 2.518× on restricted queen endings and 2.124× on `maze`. The measurements include failed proofs. Some easy positions took longer: the median on the first set rose from 48.23 to 50.77 µs. At the 99th percentile the restricted queen endings fell from 28.05 to 20.60 ms and `maze` from 28.41 to 18.56 ms. These measurements cover the root solver only.

| History set | Roots | `rampart` solved | `watch` solved | Reported lines | Plies |
| --- | ---: | ---: | ---: | ---: | ---: |
| Constructed development | 3,360 | 3,359 | 3,360 | 9,916 | 154,139 |
| Longer constructed histories | 3,960 | 3,960 | 3,960 | 14,215 | 160,390 |
| Game archive | 7,862 | 7,858 | 7,862 | 7,862 | 48,410 |
| Earlier regressions | 2 | 2 | 2 | 2 | 73 |
| Restricted queen endings | 768 | 729 | 768 | 768 | 26,786 |
| `maze` | 320 | 297 | 320 | 708 | 20,747 |
| `gauntlet` | 128 | 85 | 128 | 244 | 11,802 |
| Reserved histories (`unseen`) | 160 | 117 | 159 | 293 | 12,996 |
| **Total** | **16,560** | **16,407** | **16,559** | **34,008** | **435,343** |

The 160 reserved histories had 4,469 played plies, 1,453 twice-seen diagrams and 386 candidate moves. `watch` gained 42 decisions and retained every previous choice and continuation. One restricted queen-versus-rook position (`unseen-Qr-1-1-2`) exhausted 8,192 steps for both solvers. The limit stayed fixed. Separately, 461 variations of development clocks and move restrictions produced four exhaustions for `watch`. These derivatives are excluded from the table. Two of them test the fallback to ordinary search in `tests/engine_test.cpp` and `tests/mate_history.py`.

Across all eight sets the isolated child tests completed **34,006 of 34,008** lines, compared with 33,768 for `rampart`, gaining 238 lines and 237 scores with no losses. The two remaining child calls were `maze:Qr-win-34` after `a5a6` and `unseen-Qr-0-0-5` after `c5c6`. Both were solved at the root. During an actual search each worker also has a shared allowance of 32,768 steps for branching proofs. Direct table walks remain available after that allowance runs out.

An isolated diagnostic gave each of the two failed child probes the full shared allowance while retaining the original limit on reverse expansions. The scores took 4,201 and 4,304 steps, and their complete continuations took 4,265 and 4,365. Both lines exactly reproduced the independently certified root continuations. The production limit remains 4,096 and the two failures remain in the counts above.

The combined `meridian` solver reproduced the selected moves, scores, proof costs and lines for all eight sets and all 461 additional variants. It used **846,393** root steps versus **2,328,719** for `rampart`, a 63.65% reduction including exhaustions. The 152 additional decisions comprised 79 wins, 52 losses and 21 draws from the mover's perspective. Five had an unrestricted root and 147 used a move subset. All 16,407 previously solved move and score lists stayed unchanged; 27 roots had a different continuation. The isolated child results matched the selected pilot byte for byte.

The independent audit (`runs/next/repetition/meridian-verified.json`) verified **16,559 decisions** by both ordered minimax and a separate solver tracking the occurrence counts on each branch. The continuation checks covered **all 34,008 lines**. The audit reuses a completed certificate only when the input history, move restrictions, requested line count and claimed scores match. For a continuation it also checks the exact move sequence. This allowed the original budgets, exhausted cases and completed parts of interrupted checks to stay on record.

The UCI executable handled **all 16,560 requests** with a one-node limit. The 16,559 exact decisions returned `nodes 0` and `tbhits 1`. We checked move order, scores and all 435,343 plies of the 34,008 lines. This includes the 537 lines and 24,798 plies already recorded for `gauntlet` and `unseen`. For the other six sets, one persistent process with `Ponder` enabled also had to return the correct reply when the line contained one. At the unresolved root the engine used ordinary search at one node. Asked for depth three, it searched 743 nodes and completed all four legal choices in the requested subset. The failed proof remains in the totals.

#### Extended proof diagnostics

With a larger diagnostic allowance the reserved queen-versus-rook request completed in **8,198 steps**, six beyond the production limit. The four additional clock and move-restriction variants needed 12,380, 17,996, 19,349 and 33,029 steps. Independent checks verified all five root results, eight lines and 401 continuation proofs. These diagnostics preserve the original five exhaustions and the two child failures reported above. The installed engine still uses 8,192 steps at the root and 4,096 per interior call.

### Five-piece rook endings

Experimental R+X-versus-R streams are stored separately. The original `P.bin`, `QR.bin` and `NB.bin` files total 241,256,127 bytes. Syzygy comparisons covered 1.219 billion legal positions, 14.30 million sampled oracle probes and 214.62 million symmetry checks with no discrepancies. The June 2025–January 2026 archive scan found KRPKR in 21,532 of 2,706,387 games (0.796%) and 228,511 of 1,411,057 five-piece positions (16.19%).

The compact image stores one turn per family and derives the other by looking at legal successors. It occupies 77,751,967 bytes (32.23% of the earlier files). Verification reproduced all 10,448 saved search rows, 5,224 table decisions and 83,130 root and child distances from the original study. A complete table decision, including draw tie-breaking and continuation, averaged 360 µs of process CPU time.

The encoder retained 487,108,923 distinct placements after symmetry reduction. The compact verifier compared all 587,969,812 legal placements for the stored turns with the original streams and counted 631,223,646 legal placements for the omitted turns. It checked 8,050,457 color- and square-transformed probes against unrounded Syzygy, including 4,974,106 reconstructed results. The sample included every checkmate (2,270,359) and every other distance of at least 90 plies (12,696), with a deterministic 1-in-211 sample elsewhere. `compact.bin` has SHA-256 `6d3e27f5f686ea2adca3a5372a7a26f37a7cc1192f9afbb29833b609980886c5`.

`runs/next/bridge/bellman.cpp` also checked both turns of the original uncompressed tables against legal successors generated on an independent 0x88 board. All **1,219,193,458** positions and **19,619,745,482** moves passed in 321.65 CPU seconds. The pass included 884,119,748 zeroing moves, 121,406,036 promotions, 2,270,359 mates, 158 stalemates and 566,876,290 drawn entries. This exhaustive consistency check complements the compact-image and sampled external comparisons.

The November–January study takes the first eligible decision in each game, with a reset halfmove clock. After duplicate and overlap exclusions, `disjoint.tsv` contains 5,216 roots. `citadel` received 8 MiB of fresh hash per search. The table improved the theoretical outcome of **27 moves at 8,000 nodes** (12 draws lost and 15 wins drawn by search) and **15 at 50,000 nodes** (eight draws lost and seven wins drawn). The archived players chose 287 moves that worsened their outcome. These figures measure the first decision with optimal subsequent play. They cannot be extrapolated to a match score.

We revisited those 42 misses at the original budgets. They span 31 distinct positions: 11 appeared at both limits. The default `meridian` repeated the 42 original choices. The optional `FIVE=1` build preserved all 42 theoretical results, checked with unrounded Syzygy. This targeted regression test is a subset of the preceding study. For example, in `8/8/8/p4R2/7K/r7/4k3/8 b - - 0 50` the pawn push **50...a4** wins, while **50...Kd1** draws.

The integrated five-piece executable reproduced the earlier `rookery2` reader's decisions on **all 5,216** disjoint archive positions, including the scores and 10,216 plies of continuation. Independent MultiPV checks used 2,100 synthetic roots for `rookery2` and 600 different roots for the integrated release. The latter checked 9,656 moves and 21,054 plies, including 2,145 captures and 220 promotions. The release matched its default control on 240 seeded rating comparisons and all 342 full-strength searches with `NativeFive` disabled.

`tests/rook_play.py` plays both sides of twelve endings to checkmate. The starting positions reverse the unit tests' colors and files, with two examples per family plus rook and knight underpromotions. All 519 one-node requests returned a table result at zero search nodes. Syzygy checked each of the 423 five-piece and 96 smaller positions. The longest game took 100 plies; the last move was mate. The PGN replay also matched the web importer's FEN, moves, SAN and captures.

For KRPKR, the promotion audit grouped 121,406,036 legal promotion moves by starting position and destination on the four canonical pawn files. A queen missed a win in 14,575 noncapture groups and 6,224 capture groups. A queen also missed a draw in 7,297 noncapture groups. At each of these 28,096 destinations the four promotion choices were checked with the native MultiPV reader and Syzygy. The rook was the unique winning promotion on 9,030 pushes and 422 captures; the knight was the unique winner on 5,072 pushes. These are comparisons among promotions to the same square.

### Optional Syzygy and build validation

The combined Fathom build added another 300 synthetic positions to the 2,700 tested above. The three samples contained **3,000 different diagrams**, with 49,509 scored moves and 104,835 continuation plies. This included 273 restricted searches, 11,415 captures, 1,208 promotions and 43 immediate mates.

For distribution we linked Fathom's object file directly into the combined executable. The same object reproduced the shared library used for the original tests byte for byte. Across 260 further positions covering all 110 five-piece classes, the two builds agreed on 4,236 moves with external tables and on 855 native moves at 50 covered roots. `tests/table_modes.py` then loaded and unloaded Syzygy eight times. It checked 126 analysis requests and 136 rating transcripts, including 1,819 candidate explanations, while switching between the native and external tables. Browser checks passed for the default, lightweight, five-piece and bundled Fathom executables.

An independent native build reproduced all 17 engine objects, both three- and four-piece generators and the default executable byte for byte. Training tests covered filtering, checkpoint resume and publication. Self-play replayed all 700 exact labels from eight games and omitted 78 lower bounds. The standalone UCI tests compared legal moves, FEN, check and SAN with python-chess on 5,000 positions. The long board test counted 593,631,134 leaves.

The AArch64 five-piece build passed the evaluator and rook-ending tests under QEMU. At 2,400 nodes, 192 searches matched the x86-64 build on evaluations, PVs, scores, depths, node counts and best moves. The local source rebuild also reproduced the installed `./parallax` byte for byte.

AddressSanitizer and UndefinedBehaviorSanitizer passed the board, evaluator, search and three- through five-piece endgame tests. GCC 13 warned about a possible negative offset in `src/pawnmate.cpp` when inlining `std::fill` in the sanitizer build. The solver skips deadlines before the first push and checks the upper bound before filling the curve. A separate sanitized run of the three-piece generator reproduced all 561,152 bytes of the reference image, including the pawn mate curves.

The installation manifest `runs/next/package/installed.json` covers 65 files, including the default engine, lightweight build, five-piece build, combined executable and Fathom license. `tests/installed.py --lite --five --combo` launched all four from an empty directory with additional loader paths removed. Each executable passed the opening search, repetition, bishop promotion and rook-ending checks. The previous deployment is preserved under `runs/next/package/prior/`.

## Testing protocol

- The hard suite samples 400 puzzles in each 200-point band from 2000 through 2999. Five disjoint slices allow experimentation, confirmation and a final check. `tests/puzzles.tsv` is a separate 500-position suite. A puzzle score counts the annotated first move.
- Development screens also use 4,241 balanced positions with scores for every legal move. Loss is the difference from the best annotated move, clipped at 400 cp. Selection uses multiple budgets within each search. Each position is one statistical unit, even when sampled at 24 budgets.
- For full games, each pair starts from the same opening with colors swapped. Wins score 1, draws ½, losses 0. The uncertainty is the sample standard deviation of the pair scores divided by the square root of the number of pairs. Games ending at 300 plies count as draws. Reported uncertainties are one standard error unless stated otherwise.
- Speed comparisons use single-thread process CPU time on the same host. For changes intended to preserve the tree, compare moves, nodes and scores first. A different search tree makes raw nodes per second only one part of the comparison.
- Candidate network parameters stay separate until they have passed integer inference checks, quality screens and games. Mean prediction error on quiet validation positions alone cannot establish playing strength.
