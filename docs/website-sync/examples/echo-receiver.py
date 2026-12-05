#!/usr/bin/env python3
"""Test receiver for CrossRhythm Website Sync.

Run it on a computer on the same Wi-Fi as the reader:

    python3 echo-receiver.py            # listens on port 8787
    python3 echo-receiver.py --token secret --want-covers

Then add a site on the reader with URL http://<this computer's IP>:8787/
(plain http:// is allowed for home network addresses) and the same token.

It prints every request, replies like a real site, and saves uploaded covers
to ./covers/ so you can check them.
"""

import argparse
import json
import os
from http.server import BaseHTTPRequestHandler, HTTPServer

ARGS = None
SCHEMA_MAJOR = "crossrhythm.books/1"


class Handler(BaseHTTPRequestHandler):
    def _reply(self, status, body):
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        print(f"\n--- {self.command} {self.path}")
        for name in ("Content-Type", "User-Agent", "X-Book-Key"):
            if self.headers.get(name):
                print(f"{name}: {self.headers[name]}")

        if ARGS.token and self.headers.get("Authorization") != f"Bearer {ARGS.token}":
            print("Token mismatch")
            return self._reply(401, {"error": "bad token"})

        content_type = self.headers.get("Content-Type", "")
        if content_type.startswith("image/"):
            key = self.headers.get("X-Book-Key", "unknown")
            ext = content_type.split("/", 1)[1]
            os.makedirs("covers", exist_ok=True)
            path = os.path.join("covers", f"{key}.{ext}")
            with open(path, "wb") as f:
                f.write(body)
            print(f"Saved cover {path} ({len(body)} bytes)")
            return self._reply(200, {"ok": True})

        try:
            message = json.loads(body)
        except ValueError:
            return self._reply(400, {"error": "not JSON"})
        if message.get("schema") != SCHEMA_MAJOR:
            return self._reply(400, {"error": "unknown schema"})

        print(json.dumps(message, indent=2, ensure_ascii=False))
        books = message.get("books", [])
        need = [b["key"] for b in books] if ARGS.want_covers else []
        return self._reply(200, {"accepted": len(books), "needCovers": need})


def main():
    global ARGS
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=8787)
    parser.add_argument("--token", default="", help="reject requests without this Bearer token")
    parser.add_argument("--want-covers", action="store_true", help="ask for every book's cover")
    ARGS = parser.parse_args()
    print(f"Listening on port {ARGS.port}")
    HTTPServer(("0.0.0.0", ARGS.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
