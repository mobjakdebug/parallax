"""Print deterministic coefficients for the 256-channel network arithmetic test.

This is a test fixture only. Two output pairs approach the signed 32-bit limit
in opposite directions; their difference must be calculated in 64 bits.
"""
import random


def rows():
    rng = random.Random(812427)
    for _ in range(8 * 768):
        yield rng.choices(range(-24, 25), k=256)
    yield list(range(256))
    for sign in (1, -1):
        yield [sign * 512] * 256
        yield [-sign * 512] * 256
    for _ in range(12):
        yield rng.choices(range(-512, 513), k=256)


if __name__ == '__main__':
    for values in rows():
        print('{' + ','.join(map(str, values)) + '},')
