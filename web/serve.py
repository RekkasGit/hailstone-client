#!/usr/bin/env python3
"""Serve the Hailstone web client with cross-origin isolation headers."""
import argparse
import http.server
import mimetypes
import sys


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, verbose=False, **kwargs):
        self.verbose = verbose
        super().__init__(*args, **kwargs)

    def end_headers(self):
        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        self.send_header('Cross-Origin-Resource-Policy', 'same-origin')
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()

    def guess_type(self, path):
        for ext, mime in [
            ('.wasm', 'application/wasm'),
            ('.mjs', 'text/javascript'),
            ('.js', 'text/javascript'),
            ('.data', 'application/octet-stream'),
        ]:
            if path.endswith(ext):
                return mime
        return super().guess_type(path)

    def log_message(self, fmt, *args):
        if self.verbose:
            super().log_message(fmt, *args)


def main():
    parser = argparse.ArgumentParser(description='Serve Hailstone web client')
    parser.add_argument('dir', help='Directory to serve')
    parser.add_argument('--port', type=int, default=8767, help='Port (default 8767)')
    parser.add_argument('--verbose', action='store_true', help='Print request log')
    args = parser.parse_args()

    import os
    os.chdir(args.dir)

    server = http.server.ThreadingHTTPServer(
        ('127.0.0.1', args.port),
        lambda *a, **kw: Handler(*a, verbose=args.verbose, **kw),
    )
    print(f'Serving on http://127.0.0.1:{args.port}/')
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
