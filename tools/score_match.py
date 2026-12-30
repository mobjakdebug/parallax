"""Replay a paired engine match and optionally measure mistakes in solved endings."""

import argparse
from collections import Counter
from contextlib import ExitStack
import math
from pathlib import Path
import random
import re
import statistics

import chess
import chess.pgn
import chess.syzygy


def exact(board, tables):
    """Score for the side to move, including draws available in this position."""
    if board.is_checkmate():
        return -1
    if board.halfmove_clock >= 100 or board.is_repetition(3):
        return 0
    # DTZ is needed even for an ordinary WDL win near a draw boundary.
    distance = tables.probe_dtz(board)
    if board.halfmove_clock + abs(distance) > 100:
        return 0
    return (distance > 0) - (distance < 0)


def adjudication(board, header, index, ply_limit=None):
    reason = header.get('Termination', '').lower().replace('_', ' ')
    aliases = {'fifty-move rule': 'fifty moves', 'repetition': 'threefold repetition'}
    reason = aliases.get(reason, reason)
    limit = int(header['PlyLimit']) if 'PlyLimit' in header else ply_limit
    if limit is not None and (board.ply() > limit or reason == 'ply limit' and board.ply() != limit):
        raise ValueError(f'game {index}: ply {board.ply()} inconsistent with limit {limit}')
    if reason == 'time forfeit':
        if board.is_game_over() or board.is_repetition(3) or board.halfmove_clock >= 100:
            raise ValueError(f'game {index}: clock running after game ended')
        expected = ('1/2-1/2' if board.has_insufficient_material(not board.turn) else
                    '0-1' if board.turn else '1-0')
    else:
        if board.is_checkmate():
            actual = 'checkmate'
            expected = '0-1' if board.turn else '1-0'
        else:
            # Match the runner's order when simultaneous draw rules apply.
            actual = ('stalemate' if board.is_stalemate() else
                      'insufficient material' if board.is_insufficient_material() else
                      'fifty moves' if board.halfmove_clock >= 100 else
                      'threefold repetition' if board.is_repetition(3) else 'ply limit')
            expected = '1/2-1/2'
        if reason != actual:
            raise ValueError(f'game {index}: recorded {reason}, expected {actual} at {board.fen()}')
    if header['Result'] != expected:
        raise ValueError(f'game {index}: recorded {header["Result"]}, expected {expected}')


def opening_book(path, seed):
    lines = [line.strip() for line in path.read_text().splitlines()
             if line.strip() and not line.startswith('#')]
    random.Random(seed).shuffle(lines)
    return lines


def read_segments(paths, offsets):
    next_offset = offsets[0] if offsets is not None else 0
    for i, path in enumerate(paths):
        if offsets is not None and offsets[i] != next_offset:
            raise ValueError(f'{path}: starting offset {offsets[i]}, expected {next_offset}')
        with path.open(encoding='utf8') as stream:
            count = 0
            while (game := chess.pgn.read_game(stream)) is not None:
                count += 1
                yield game, count, next_offset + (count-1)//2
        if count == 0 or count % 2:
            raise ValueError(f'{path}: expected complete two-game opening pairs, found {count} games')
        next_offset += count//2


METRICS = ('CpuUs', 'Nodes', 'DepthSum', 'Searches')


def search_totals(headers, controls, searched, index, required):
    keys = [side+metric for side in ('White', 'Black') for metric in METRICS]
    if not required and not any(key in headers for key in keys):
        return None
    if any(not re.fullmatch(r'[0-9]+', headers.get(key, '')) for key in keys):
        raise ValueError(f'game {index}: missing or invalid search metrics')
    quantities = [int(headers[key]) for key in keys]
    rows = quantities[:4], quantities[4:]
    for side, control, moves, (cpu, nodes, depths, searches) in zip(('White', 'Black'), controls, searched, rows):
        if searches != moves or not moves and (cpu or nodes or depths):
            raise ValueError(f'game {index}: {side} search metrics disagree with {moves} searched plies')
        cap = re.fullmatch(r'([1-9][0-9]*) nodes', control or '')
        if cap and nodes > int(cap[1])*searches:
            raise ValueError(f'game {index}: {side} node total {nodes} exceeds {control} over {searches} searches')
    return rows


def summarize(path, tables=None, pieces=4, examples=0, *, book=None, offsets=None, ply_limit=None,
              require_metrics=False):
    paths = [path] if isinstance(path, Path) else path
    ends = Counter()
    mistakes = Counter()
    moves = Counter()
    reached = Counter()
    pairs = []
    results = Counter()
    players = opening = None
    limits = None
    diagrams = set()
    first = None
    printed = 0
    total = 0
    metered = 0
    metrics = [Counter(), Counter()]
    for game, round_number, offset in read_segments(paths, offsets):
        index = total + 1
        if game.errors:
            raise ValueError(f'game {index}: {game.errors}')
        headers = game.headers
        names = headers['White'], headers['Black']
        if not players:
            players = names
        if players[0] == players[1] or names != (players if total % 2 == 0 else players[::-1]):
            raise ValueError(f'game {index}: expected alternating colors, got {names}')
        controls = tuple(headers.get(color+'Limit') for color in ('White', 'Black'))
        control = (headers.get('TimeControl'), headers.get('PlyLimit'),
                   controls[::-1] if total % 2 else controls)
        if limits is None:
            limits = control
        elif limits != control:
            raise ValueError(f'game {index}: player limits changed')
        board = game.board()
        opening_plies = int(headers['OpeningPly'])
        sequence = list(game.mainline_moves())
        if not 0 <= opening_plies <= len(sequence):
            raise ValueError(f'game {index}: invalid OpeningPly')
        start = board.fen(), sequence[:opening_plies]
        if total % 2 and start != opening:
            raise ValueError(f'game {index}: mismatched opening')
        opening = start
        if book is not None:
            if not 0 <= offset < len(book) or headers['Round'] != str(round_number):
                raise ValueError(f'game {index}: invalid opening offset or segment round')
            expected = chess.Board()
            prefix = [expected.push_san(san) for san in book[offset].split()]
            if start != (chess.STARTING_FEN, prefix):
                raise ValueError(f'game {index}: opening differs from shuffled book at offset {offset}')
        seen = set()
        before = None
        searched = [0, 0]
        for ply, move in enumerate(sequence):
            if ply == opening_plies and total % 2 == 0:
                diagrams.add(board.board_fen())
            if move not in board.legal_moves:
                raise ValueError(f'game {index}: {move} is illegal at {board.fen()}')
            if ply >= opening_plies and (board.is_insufficient_material() or
                                           board.halfmove_clock >= 100 or board.is_repetition(3)):
                raise ValueError(f'game {index}: play continued after a draw at {board.fen()}')
            if ply >= opening_plies:
                searched[not board.turn] += 1
            n = chess.popcount(board.occupied)
            if ply < opening_plies or tables is None or n > pieces or board.castling_rights:
                board.push(move)
                before = None
                continue
            if n not in seen:
                reached[n] += 1
                seen.add(n)
            if before is None:
                before = exact(board, tables)
            name = names[not board.turn]
            moves[name, n] += 1
            board.push(move)
            after = exact(board, tables)
            if before > -after:
                mistakes[name, n] += 1
                if printed < examples:
                    board.pop()
                    print(f'{index} {name}, {board.fen()} {move} {before:+d} → {-after:+d}')
                    board.push(move)
                    printed += 1
            before = after
        if opening_plies == len(sequence) and total % 2 == 0:
            diagrams.add(board.board_fen())
        adjudication(board, headers, index, ply_limit)
        rows = search_totals(headers, controls, searched, index, require_metrics)
        if rows is not None:
            metered += 1
            for row, counter in zip(rows if total % 2 == 0 else reversed(rows), metrics):
                counter.update(dict(zip(METRICS, row)))
        ends[headers.get('Termination', 'unknown').lower()] += 1
        white = {'1-0': 1., '1/2-1/2': .5, '0-1': 0.}[headers['Result']]
        value = 1 - white if total % 2 else white
        results[value] += 1
        if total % 2:
            pairs.append((first + value) / 2)
        else:
            first = value
        total += 1
    if total % 2 or not pairs:
        raise ValueError('expected complete two-game opening pairs')
    if book is not None and len(diagrams) != len(pairs):
        raise ValueError(f'{len(diagrams)} distinct diagrams for {len(pairs)} opening pairs')
    average = statistics.mean(pairs)
    se = statistics.stdev(pairs) / math.sqrt(len(pairs)) if len(pairs) > 1 else None
    print(f'{players[0]} vs {players[1]}: {len(pairs)} pairs, '
          f'{results[1]}W {results[.5]}D {results[0]}L, score {average:.3%}'
          + (f', paired SE {se:.3%}' if se is not None else ''))
    print('Pair points (0, ½, 1, 1½, 2):', *(pairs.count(i/4) for i in range(5)))
    print(f'Distinct opening diagrams: {len(diagrams)}/{len(pairs)}')
    if book is not None:
        print(f'Verified shuffled opening offsets {offsets[0]}–{offsets[0]+len(pairs)-1}')
    print('Endings:', dict(ends))
    if metered:
        print(f'Search totals checked in {metered}/{total} games:')
        for name, sums in zip(players, metrics):
            cpu, nodes, depths, searches = (sums[key] for key in METRICS)
            speed = f', {nodes/cpu:.4f} Mnodes/CPU s' if cpu else ''
            depth = f', mean depth {depths/searches:.3f}' if searches else ''
            print(f'  {name}: {searches:,} searches, {nodes:,} nodes, {cpu/1e6:.6f} CPU s{speed}{depth}')
    if tables:
        for n in sorted(reached, reverse=True):
            print(f'{n} pieces ({reached[n]} games):', ', '.join(
                f'{name} {mistakes[name,n]}/{moves[name,n]} moves worsened outcome' for name in players))
    return pairs, moves, mistakes


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pgn', nargs='+', type=Path)
    parser.add_argument('--syzygy', type=Path, help='unrounded reference tables')
    parser.add_argument('--pieces', choices=range(3, 8), default=4, type=int)
    parser.add_argument('--examples', default=0, type=int)
    parser.add_argument('--book', type=Path, help='check and combine segments against this shuffled SAN book')
    parser.add_argument('--seed', type=int, help='opening shuffle seed')
    parser.add_argument('--offsets', type=int, nargs='+', help='zero-based opening offset for each PGN')
    parser.add_argument('--ply-limit', type=int, help='ply limit for older PGNs without a PlyLimit header')
    parser.add_argument('--require-metrics', action='store_true', help='require complete search metrics in each game')
    args = parser.parse_args()
    if args.book is not None:
        if args.seed is None or len(args.offsets or []) != len(args.pgn):
            parser.error('--book requires a seed and one offset per PGN, in order')
    elif args.offsets is not None or args.seed is not None:
        parser.error('--offsets and --seed require --book')
    with ExitStack() as handles:
        db = handles.enter_context(chess.syzygy.open_tablebase(str(args.syzygy))) if args.syzygy else None
        if args.book is not None:
            summarize(args.pgn, db, args.pieces, args.examples,
                      book=opening_book(args.book, args.seed), offsets=args.offsets, ply_limit=args.ply_limit,
                      require_metrics=args.require_metrics)
        else:
            for pgn in args.pgn:
                summarize(pgn, db, args.pieces, args.examples, ply_limit=args.ply_limit,
                          require_metrics=args.require_metrics)
