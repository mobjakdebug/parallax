"""Fit smooth move-choice coefficients or measure a native policy on a later month.

Uses all move probabilities, avoiding extra sampling noise. The quality targets
are computed by the external judge; its scores are never available to the engine.
"""

import argparse
from collections import defaultdict
import json
from pathlib import Path

import numpy as np
from scipy.optimize import minimize


BANDS = range(600, 2701, 300)


def load(judged, predictions, fitting=False):
    groups = defaultdict(list)
    with judged.open() as jf, predictions.open() as pf:
        for raw, line in zip(jf, pf, strict=True):
            row = json.loads(raw)
            tag, *moves = line.strip().split('\t')
            rating, depth, nodes, *book = map(int, tag.split())
            if rating != int(row['target']):
                raise ValueError('rating mismatch')
            if fitting and (depth < 2 or book == [1]):
                continue  # book and emergency policies have their own probabilities
            choices = {m: list(map(float, fields)) for m, *fields in (a.split() for a in moves)}
            if set(choices) != set(row['cp']):
                raise ValueError('the two engines disagree on legal moves')
            cp = row['cp']
            best = max(cp.values())
            q = []
            target = None
            for i, (move, fields) in enumerate(choices.items()):
                if move == row['played']:
                    target = i
                loss = best - cp[move]
                q.append([min(400, loss), loss >= 200, loss == 0, *fields])
            if target is None or abs(sum(m[3] for m in q) - 1) > 1e-5:
                raise ValueError('missing move or probabilities do not sum to one')
            groups[rating].append((target, q, int(row['actual']), depth, nodes))
    return groups


def matrices(rows):
    n = len(rows)
    width = max(len(row[1]) for row in rows)
    data = np.zeros((n, width, len(rows[0][1][0])))
    played = np.zeros((n, width))
    for i, (k, moves, *_) in enumerate(rows):
        data[i, :len(moves)] = moves
        data[i, len(moves):, -1] = -1e9
        played[i, k] = 1
    return data, played


def fit(groups):
    # The policy is an exponential family. Gradients of the aggregate targets
    # are covariances with its four features, computed exactly in each position.
    blocks = []
    for elo in BANDS:
        data, played = matrices(groups[elo])
        if data.shape[2] != 10:
            raise ValueError('build/predict output with features required')
        blocks.append((played, data[:, :, :3].copy(), data[:, :, 5:9].copy(), data[:, :, -1].copy()))

    def objective(vec):
        coef = vec.reshape(-1, 4)
        grad = np.zeros_like(coef)
        loss = 0.
        scales = np.array([35., .13, .16])
        for i, (played, quality, x, bias) in enumerate(blocks):
            logits = np.einsum('ijk,k->ij', x, coef[i]) + bias
            logits -= logits.max(axis=1, keepdims=True)
            prob = np.exp(logits)
            norm = prob.sum(axis=1, keepdims=True)
            prob /= norm
            diff = prob - played
            means = np.einsum('ij,ijk->ik', prob, quality)
            error = np.einsum('ij,ijk->k', diff, quality)/len(played)
            loss += np.log(norm).mean() - np.sum(played*logits)/len(played) + np.sum((error/scales)**2)
            residual = quality - means[:, None, :]
            dq = np.einsum('ijk,k->ij', residual, 2*error/scales**2)
            grad[i] = np.einsum('ij,ijk->k', diff + prob*dq, x)/len(played)
        # A curvature penalty shares statistical power across nearby ratings.
        strength = np.array([.6, .6, .18, .45])
        curvature = np.diff(coef, 2, axis=0)
        loss += (strength*curvature**2).sum()
        grad[:-2] += 2*strength*curvature
        grad[1:-1] -= 4*strength*curvature
        grad[2:] += 2*strength*curvature
        return loss, grad.ravel()

    result = minimize(objective, np.tile([.85, 0, .3, .1], len(BANDS)), method='L-BFGS-B',
                      jac=True, bounds=[(.2, 1.35), (-.35, .75), (0, 4), (0, 2)]*len(BANDS),
                      options={'maxiter': 500, 'ftol': 1e-11})
    if not result.success:
        raise RuntimeError(result.message)
    return result.x.reshape(-1, 4)


def report(groups):
    print('level  actual    n    depth  mean loss cp   large loss %   best %      NLL    top1%')
    print('                              human model   human model   human model')
    total = hit = nll = 0
    for elo, rows in sorted(groups.items()):
        data, label = matrices(rows)
        prob = data[:, :, 3]
        human = np.einsum('ij,ijk->k', label, data[:, :, :3])/len(rows)
        expected = np.einsum('ij,ijk->k', prob, data[:, :, :3])/len(rows)
        ce = -np.log(np.maximum(1e-30, (prob*label).sum(axis=1))).mean()
        correct = np.sum(label.argmax(axis=1) == prob.argmax(axis=1))
        actual, depth, _ = np.mean([r[2:] for r in rows], axis=0)
        print(f'{elo:4d}  {actual:6.0f} {len(rows):5d}  {depth:5.2f}  {human[0]:5.1f} {expected[0]:5.1f}  '
              f'{100*human[1]:5.1f} {100*expected[1]:5.1f}   {100*human[2]:5.1f} {100*expected[2]:5.1f}   '
              f'{ce:5.3f} {100*correct/len(rows):5.1f}')
        total += len(rows)
        hit += correct
        nll += len(rows)*ce
    print(f'All {total}: NLL {nll/total:.4f}, exact move prediction {100*hit/total:.2f}%')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('judge', type=Path)
    p.add_argument('predictions', type=Path)
    p.add_argument('--fit', type=Path, help='write C++ coefficients, use the training split only')
    a = p.parse_args()
    if a.fit:
        coef = fit(load(a.judge, a.predictions, True))
        with a.fit.open('w') as out:
            print('// Generated by training/calibrate.py, knots 600, 900, ..., 2700.', file=out)
            for row in coef:
                print('{' + ', '.join(f'{x:.7f}f' for x in row) + '},', file=out)
        print(coef)
    else:
        report(load(a.judge, a.predictions))
