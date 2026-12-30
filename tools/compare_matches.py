"""Analyze a paired match, or compare two matches with the same opponent and openings."""

import argparse
from collections import Counter
import math
from pathlib import Path
import statistics

from score_match import read_segments, summarize


def paired_p(changes):
    """Exact two-sided sign-flip probability under exchangeability within openings."""
    # Count sign assignments by their total, in quarter points. A tied
    # opening has the same contribution for both assignments and cancels.
    totals = Counter({0: 1})
    margin = abs(round(4 * sum(changes)))
    if not margin:
        return 1.
    for change in changes:
        step = abs(round(4 * change))
        if step:
            updated = Counter()
            for score, ways in totals.items():
                updated[score - step] += ways
                updated[score + step] += ways
            totals = updated
    return sum(n for score, n in totals.items() if abs(score) >= margin) / sum(totals.values())


def describe(values):
    if len(values) < 2:
        raise ValueError('need at least two pairs')
    avg = statistics.mean(values)
    se = statistics.stdev(values) / math.sqrt(len(values))
    return (f'{100*avg:+.2f} pp, paired SE {100*se:.2f} pp, '
            f'approx. 95% interval {100*(avg-1.96*se):+.2f} to {100*(avg+1.96*se):+.2f} pp, '
            f'sign-flip p={paired_p(values):.4g}')


def schedule(path):
    seen = set()
    flagged = set()
    flags = Counter()
    games = []
    for game, i, pair in read_segments([path], None):
        board = game.board()
        initial = board.fen()
        moves = list(game.mainline_moves())
        for move in moves[:int(game.headers['OpeningPly'])]:
            board.push(move)
        if i % 2:
            diagram = board.board_fen()
            if diagram in seen:
                raise ValueError(f'game {i}: duplicate opening diagram')
            seen.add(diagram)
        if game.headers['Termination'].lower() == 'time forfeit':
            flags[game.headers['White' if game.end().board().turn else 'Black']] += 1
            flagged.add(pair)
        games.append((game.headers, initial, board.move_stack))
    if flags:
        print(f'{path}: flags by player: {dict(flags)}; {len(flagged)}/{len(seen)} pairs affected')
    return games, flagged


def compare(control, candidate=None):
    # Validate every ply, outcome, color assignment and pair in each file
    # before matching the two samples. Keep all time forfeits and cap draws.
    a = summarize(control, ply_limit=300)[0]
    first, old_flags = schedule(control)
    if candidate is None:
        changes = [score - .5 for score in a]
        print(f'First player relative to 50% on {len(a)} opening pairs: {describe(changes)}')
        return changes
    b = summarize(candidate, ply_limit=300)[0]
    if len(a) != len(b) or len(a) < 2:
        raise ValueError('need the same number of pairs (at least two)')
    second, new_flags = schedule(candidate)
    for i, ((x, *start), (y, *other)) in enumerate(zip(first, second, strict=True), 1):
        opponent = 'Black' if i % 2 else 'White'
        if not x.get('TimeControl') and not all(x.get(s+'Limit') for s in ('White', 'Black')):
            raise ValueError(f'game {i}: missing time control or search limits')
        for field in (opponent, 'TimeControl', 'WhiteLimit', 'BlackLimit', 'PlyLimit'):
            if x.get(field) != y.get(field):
                raise ValueError(f'game {i}: different {field}')
        if start != other:
            raise ValueError(f'game {i}: different opening history')
    if old_flags or new_flags:
        clean = len(a) - len(old_flags | new_flags)
        print(f'{clean}/{len(a)} opening pairs finished without flags in both matches. All games count.')
    changes = [new - old for old, new in zip(a, b)]
    print(f'Candidate minus control on {len(changes)} common opening pairs: {describe(changes)}')
    return changes


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('control', type=Path, help='baseline match PGN; first player is the control')
    parser.add_argument('candidate', type=Path, nargs='?', help='second PGN; first player is the candidate')
    args = parser.parse_args()
    compare(args.control, args.candidate)
