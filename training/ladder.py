"""Apply every rating to the same set of externally scored decisions."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
import random
import subprocess
import tempfile

import numpy as np

from calibrate import load, matrices


def run(a):
    groups = defaultdict(list)
    with a.judge.open() as f:
        for line in f:
            row = json.loads(line)
            groups[row['target']].append(row)
    rng = random.Random(71204)
    decisions = [r for group in groups.values() for r in rng.sample(group, a.each)]
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        tsv, truth, pred = root/'positions.tsv', root/'judge.jsonl', root/'prediction.tsv'
        with tsv.open('w') as pos, truth.open('w') as labels:
            print('target\tactual\tplayed\thistory', file=pos)
            for rating in range(400, 2801, a.step):
                for row in decisions:
                    print(rating, row['actual'], row['played'], row['history'], sep='\t', file=pos)
                    print(json.dumps(dict(row, target=rating)), file=labels)
        subprocess.run([a.predict, tsv, str(a.nodes), pred], check=True)
        rows = load(truth, pred)
    print(f'{len(decisions)} common positions per setting; {a.nodes} node cap')
    print('Target   Loss   ≥200cp   Best    Change ± paired SE')
    prior = None
    for elo in sorted(rows):
        data, _ = matrices(rows[elo])
        expected = np.einsum('ij,ijk->ik', data[:,:,3], data[:,:,:3])
        loss, large, best = expected.mean(axis=0)
        delta = ''
        if prior is not None:
            diff = expected[:,0]-prior
            delta = f'{diff.mean():6.2f} ± {diff.std(ddof=1)/np.sqrt(len(diff)):.2f}'
        print(f'{elo:4d}   {loss:6.2f}   {100*large:5.2f}%  {100*best:5.2f}%  {delta}')
        prior = expected[:,0]


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('judge', type=Path)
    p.add_argument('--predict', type=Path, default=Path('build/predict'))
    p.add_argument('--each', type=int, default=50, help='positions from each source rating band')
    p.add_argument('--step', type=int, default=100)
    p.add_argument('--nodes', type=int, default=120000)
    run(p.parse_args())
