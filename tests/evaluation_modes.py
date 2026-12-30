"""Check the shipped models through UCI without clearing the engine between modes."""

import argparse
from pathlib import Path

from rating_equivalence import connect


def run(engine, compact):
    # No captures, checks or promotions after 1.e4. At one node the only
    # allowed root move must receive the negated static score of its child.
    full, rating, linear = (-17 if compact else 4), -17, -11
    with connect([str(engine.resolve())]) as (send, receive):
        for limited, neural in ((False, True), (True, True), (True, False),
                                (False, False), (True, True), (False, True)):
            model = rating if limited else full
            send(f'setoption name UCI_LimitStrength value {str(limited).lower()}',
                 f'setoption name Neural value {str(neural).lower()}',
                 'position startpos moves e2e4', 'eval')
            assert receive() == f'info string eval neural {model} linear {linear} cp side-to-move'
            for analysis in ('', 'mate 3', 'infinite', ''):
                expected = -(full if analysis else model) if neural else -linear
                send('position startpos', f'go {analysis} nodes 1 searchmoves e2e4')
                info = receive().split()
                assert info[info.index('score')+1:info.index('nodes')+2] == ['cp', str(expected), 'nodes', '1'], info
                assert info[-2:] == ['pv', 'e2e4'], info
                if analysis == 'infinite':
                    send('stop')
                if limited and not analysis:
                    choice = receive()
                    assert choice.startswith('info string choice e2e4 ') and f' score {expected} ' in choice, choice
                assert receive() == 'bestmove e2e4'
    print('Static scores, one-node searches, rating choices, mate and infinite analysis passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    parser.add_argument('--compact', action='store_true', help='expect PLAYNET=0 with the bundled rating weights')
    args = parser.parse_args()
    run(args.engine, args.compact)
