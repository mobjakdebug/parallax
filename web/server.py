"""Local, standard-library HTTP adapter. All chess rules live in Parallax."""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import selectors
import socket
import subprocess
import threading
import time
from urllib.parse import urlsplit


HERE = Path(__file__).resolve().parent
ENGINE = HERE.parent / "parallax"
ASSETS = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/style.css": ("style.css", "text/css; charset=utf-8"),
    "/app.js": ("app.js", "text/javascript; charset=utf-8"),
    "/pieces.js": ("pieces.js", "text/javascript; charset=utf-8"),
    "/logo.svg": ("logo.svg", "image/svg+xml"),
    "/dm-sans.woff2": ("dm-sans.woff2", "font/woff2"),
    "/OFL.txt": ("OFL.txt", "text/plain; charset=utf-8"),
}
SLOTS = threading.BoundedSemaphore(2)
QUERIES = threading.BoundedSemaphore(4)


def integer(value, low, high):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"Expected an integer from {low} to {high}")
    return value


def fen_command(fen):
    if not isinstance(fen, str) or not re.fullmatch(r"[prnbqkPRNBQKwba-h0-9 /-]{0,128}", fen):
        raise ValueError("Invalid FEN")
    return "position " + ("fen " + fen if fen else "startpos")


def mainline(text):
    """Read a single standard-chess mainline, leaving move legality to Parallax."""
    if not isinstance(text, str) or len(text) > 65536:
        raise ValueError('Expected one PGN game (up to 64 KiB)')
    tags = {}
    moves = []
    depth = 0
    done = False
    tokens = re.compile(r'\s+|;[^\n]*|\{[^}]*\}|\[\s*(\w+)\s+"((?:[^"\\]|\\.)*)"\s*\]|'
                        r'\(|\)|\$\d+|\d+\.+|\.{2,}|[^\s\[\]{}();$]+')
    i = 0
    text = text.lstrip('\ufeff')
    while i < len(text):
        match = tokens.match(text, i)
        if not match:
            raise ValueError('Malformed PGN comment or tag')
        i = match.end()
        token = match.group(0)
        if token[0].isspace() or token[0] in ';{$':
            continue
        if token == '(':
            depth += 1
        elif token == ')':
            depth -= 1
            if depth < 0:
                raise ValueError('Extra closing parenthesis in PGN')
        elif depth:
            continue
        elif done:
            raise ValueError('Load one game at a time')
        elif token[0] == '[':
            if moves:
                raise ValueError('Unexpected tag after moves')
            tags[match.group(1)] = match.group(2)
        elif token in ('1-0', '0-1', '1/2-1/2', '*'):
            done = True
        elif token.endswith('.') or token in ('!?', '?!', '!', '?', '!!', '??', 'e.p.'):
            continue
        elif re.fullmatch(r'[O0KQRBNa-hx=1-8+#!?\-]{2,14}', token):
            moves.append(token)
        else:
            raise ValueError(f'Unrecognized move at ply {len(moves)+1}')
    if depth:
        raise ValueError('Unclosed PGN variation')
    if not moves or len(moves) > 2048:
        raise ValueError('Expected between 1 and 2048 moves')
    if tags.get('Variant', 'Standard').lower() not in ('standard', 'chess', 'normal'):
        raise ValueError('Only standard chess is supported')
    if tags.get('SetUp') == '1' and not tags.get('FEN'):
        raise ValueError('Missing starting FEN in PGN')
    return [fen_command(tags.get('FEN', '')), 'replay ' + ' '.join(moves)]


def commands_for(data, stream=False):
    if not isinstance(data, dict):
        raise ValueError("Expected a position")
    if 'pgn' in data:
        if stream:
            raise ValueError('Expected an analysis position')
        return mainline(data['pgn']), 0
    root = fen_command(data.get('fen', ''))
    moves = data.get("moves", [])
    if not isinstance(moves, list) or len(moves) > 2048 or not all(
        isinstance(m, str) and re.fullmatch("[a-h][1-8][a-h][1-8][qrbn]?", m) for m in moves
    ):
        raise ValueError("Invalid moves")
    ms = integer(data.get("ms", 0), 0, 5000)
    elo = data.get("elo")
    commands = [root + " moves " + " ".join(moves)]
    if elo is not None:
        commands += ["setoption name UCI_LimitStrength value true",
                     f"setoption name UCI_Elo value {integer(elo, 400, 2800)}",
                     f"setoption name Seed value {integer(data.get('seed', 1), 0, 2147483647)}"]
    if data.get("analyse") is True:
        commands.append("setoption name MultiPV value 4")
    if stream and (not ms or elo is not None):
        raise ValueError('Expected a full-strength analysis time')
    commands.append(f"stream {ms}" if stream else f"inspect {ms}" if ms else "state")
    return commands, ms


def engine_input(commands):
    return '\n'.join([*commands, 'quit', ''])


def run_engine(commands, ms):
    result = subprocess.run([ENGINE], text=True, input=engine_input(commands), capture_output=True,
                            timeout=ms/1000 + 6, check=True)
    if result.stdout.startswith("info string error: "):
        raise ValueError(result.stdout.splitlines()[0][19:])
    return json.loads(result.stdout)


def updates(commands, ms, client):
    # Listen for client disconnects as well as complete JSON lines. Aborting
    # a long analysis releases its worker immediately, including between PVs.
    deadline = time.monotonic() + ms/1000 + 6
    with subprocess.Popen([ENGINE], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            process.stdin.write(engine_input(commands).encode())
            process.stdin.close()
            pending = b''
            with selectors.DefaultSelector() as ready:
                ready.register(process.stdout, selectors.EVENT_READ)
                ready.register(client, selectors.EVENT_READ)
                while True:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise TimeoutError
                    for key, _ in ready.select(remaining):
                        if key.fileobj is client:
                            if not client.recv(1, socket.MSG_PEEK):
                                raise ConnectionResetError
                            ready.unregister(client)
                            continue
                        part = os.read(key.fd, 65536)
                        if not part:
                            if pending or process.wait(timeout=remaining):
                                raise OSError('Incomplete engine response')
                            return
                        pending += part
                        while b'\n' in pending:
                            line, pending = pending.split(b'\n', 1)
                            if line.startswith(b'info string error: '):
                                raise ValueError(line[19:].decode())
                            yield line + b'\n'
        finally:
            if process.poll() is None:
                process.kill()


class Handler(BaseHTTPRequestHandler):
    def stream(self, commands, ms):
        sent = False
        try:
            for line in updates(commands, ms, self.connection):
                if not sent:
                    self.send_response(200)
                    self.send_header('Content-Type', 'application/x-ndjson')
                    self.send_header('Cache-Control', 'no-store')
                    self.send_header('X-Content-Type-Options', 'nosniff')
                    self.send_header('Connection', 'close')
                    self.end_headers()
                    sent = True
                self.wfile.write(line)
            if not sent:
                raise OSError('Empty engine response')
        except (BrokenPipeError, ConnectionResetError):
            return
        except (OSError, subprocess.SubprocessError, ValueError):
            if not sent:
                raise
            self.wfile.write(b'{"error":"Analysis interrupted"}\n')

    def send_body(self, status, body, kind):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "default-src 'self'; object-src 'none'; "
                         "frame-ancestors 'none'; base-uri 'none'; style-src 'self' 'unsafe-inline'")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def respond(self, value, code=200):
        self.send_body(code, json.dumps(value).encode(), "application/json")

    def do_GET(self):
        asset = ASSETS.get(urlsplit(self.path).path)
        if not asset:
            self.send_error(404)
            return
        path, kind = asset
        self.send_body(200, (HERE / path).read_bytes(), kind)

    def do_POST(self):
        if self.path not in ("/api/position", "/api/analysis"):
            return self.send_error(404)
        if self.headers.get_content_type() != "application/json" or self.headers.get("Sec-Fetch-Site") == "cross-site":
            return self.send_error(403)
        try:
            self.connection.settimeout(10)
            length = integer(int(self.headers.get("Content-Length", "0")), 1, 131072)
            data = json.loads(self.rfile.read(length))
            stream = self.path == '/api/analysis'
            commands, ms = commands_for(data, stream)
            slots = SLOTS if ms else QUERIES
            if not slots.acquire(timeout=6):
                return self.respond({"error": "Engine busy. Try again shortly."}, 429)
            try:
                if stream:
                    self.stream(commands, ms)
                else:
                    self.respond(run_engine(commands, ms))
            finally:
                slots.release()
        except (ValueError, RecursionError) as e:
            self.respond({"error": str(e)}, 400)
        except (OSError, subprocess.SubprocessError):
            self.respond({"error": "The local engine could not finish the request."}, 503)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, default=ENGINE)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8765)
    opts = parser.parse_args()
    ENGINE = opts.engine.resolve()
    if not ENGINE.is_file():
        parser.error("Build Parallax with make first.")
    with ThreadingHTTPServer((opts.host, opts.port), Handler) as server:
        print(f"Parallax: http://{opts.host}:{server.server_port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
