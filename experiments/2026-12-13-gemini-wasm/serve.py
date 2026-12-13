#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Serves the page on this machine only.
usage: serve.py BUILD_DIRECTORY BOOT_IMAGE [PORT]
BUILD_DIRECTORY holds qemu-system-aarch64.js and .wasm."""
import http.server
import pathlib
import sys

if len(sys.argv) < 3:
    sys.exit(__doc__)
build = pathlib.Path(sys.argv[1])
files = {"/": pathlib.Path(__file__).with_name("index.html"), "/boot.img": pathlib.Path(sys.argv[2]),
         "/qemu-system-aarch64.js": build / "qemu-system-aarch64.js",
         "/qemu-system-aarch64.wasm": build / "qemu-system-aarch64.wasm"}
types = {".html": "text/html; charset=utf-8", ".js": "text/javascript", ".wasm": "application/wasm"}


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path = files.get(self.path.split("?")[0])
        if not path:
            return self.send_error(404)
        data = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", types.get(path.suffix, "application/octet-stream"))
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        # Shared memory between threads needs an isolated page.
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


port = int(sys.argv[3]) if len(sys.argv) > 3 else 8797
print(f"http://localhost:{port}/", flush=True)
http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
