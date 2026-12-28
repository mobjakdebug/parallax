"""Extract the highest-traffic positions with deep opening analysis."""

import argparse
import hashlib
from pathlib import Path

import duckdb


def extract(source, output):
    with source.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != "fb81cb3259db46a19b025657206f1fe2ff609bc1ddfed180d2c3a419a854f406":
            raise ValueError("expected MyChessLab release 1.0.19 positions.parquet")
    db = duckdb.connect(config={"threads": "1", "memory_limit": "384MB"})
    query = """
        SELECT fen4, lines[1].moves[1], cp, depth
        FROM read_parquet(?)
        WHERE cp IS NOT NULL AND abs(cp) < 600 AND depth >= 18 AND ply < 22
        ORDER BY twic_games * 100 + lichess_games DESC, fen4
        LIMIT 8192
    """
    with output.open("w") as f:
        for row in db.execute(query, [str(source)]).fetchall():
            print(*row, sep="\t", file=f)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("parquet", type=Path)
    p.add_argument("output", type=Path)
    a = p.parse_args()
    extract(a.parquet, a.output)
