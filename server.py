"""Single-session HTTPS signaling server for CamRelay's browser prototype."""
import argparse
import hmac
import json
import secrets
import ssl
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent / "web"
MAX_BODY = 256 * 1024


class Room:
    def __init__(self):
        self.tokens = {role: secrets.token_urlsafe(32) for role in ("phone", "pc")}
        self.messages = {}
        self.lock = threading.Lock()

    def role(self, header):
        for role, token in self.tokens.items():
            if hmac.compare_digest(header.encode("utf-8"), ("Bearer " + token).encode("utf-8")):
                return role
        return None

    def put(self, role, message):
        kind = "offer" if role == "phone" else "answer"
        if not isinstance(message, dict) or message.get("type") != kind:
            raise ValueError("Unexpected message type")
        sdp = message.get("sdp")
        if not isinstance(sdp, str) or not sdp or len(sdp) > MAX_BODY:
            raise ValueError("Invalid SDP")
        clean = {"type": kind, "sdp": sdp}
        if kind == "offer":
            mid = message.get("speakerMid")
            if mid is not None and (not isinstance(mid, str) or len(mid) > 64):
                raise ValueError("Invalid speaker mid")
            clean["speakerMid"] = mid
        with self.lock:
            if kind == "answer" and "offer" not in self.messages:
                raise ValueError("No offer available")
            if kind in self.messages:
                raise ValueError("Session already used; restart server")
            self.messages[kind] = clean

    def get(self, role):
        with self.lock:
            return self.messages.get("answer" if role == "phone" else "offer")


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        # Do not record URLs, headers, SDP or access tokens.
        pass

    def send_bytes(self, status, data, mime):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Content-Security-Policy", "default-src 'self'; script-src 'self'; style-src 'self'; connect-src 'self'; media-src 'self' blob:; frame-ancestors 'none'; base-uri 'none'")
        self.end_headers()
        self.wfile.write(data)

    def reply(self, status, data):
        self.send_bytes(status, json.dumps(data).encode(), "application/json")

    def authorized(self):
        role = self.server.room.role(self.headers.get("Authorization", ""))
        if role is None:
            self.reply(401, {"error": "Invalid pairing token"})
        return role

    def do_GET(self):
        if self.path == "/signal":
            role = self.authorized()
            if role:
                self.reply(200, {"message": self.server.room.get(role)})
            return
        assets = {
            "/": ("index.html", "text/html; charset=utf-8"),
            "/app.js": ("app.js", "text/javascript; charset=utf-8"),
            "/style.css": ("style.css", "text/css; charset=utf-8"),
        }
        if self.path not in assets:
            self.reply(404, {"error": "Not found"})
            return
        name, mime = assets[self.path]
        self.send_bytes(200, (ROOT / name).read_bytes(), mime)

    def do_POST(self):
        if self.path != "/signal":
            self.reply(404, {"error": "Not found"})
            return
        role = self.authorized()
        if role is None:
            return
        if self.headers.get_content_type() != "application/json":
            self.reply(415, {"error": "Expected JSON"})
            return
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 0 < size <= MAX_BODY:
                self.reply(413, {"error": "Invalid request size"})
                return
            message = json.loads(self.rfile.read(size))
            self.server.room.put(role, message)
        except (ValueError, UnicodeError):
            self.reply(400, {"error": "Invalid or duplicate signaling message"})
            return
        self.reply(200, {"ok": True})


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def get_request(self):
        connection, address = super().get_request()
        connection.settimeout(10)
        return connection, address


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8443)
    parser.add_argument("--advertise", required=True, help="Computer LAN IPv4 address or DNS name")
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    args = parser.parse_args()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(args.cert, args.key)
    with Server((args.host, args.port), Handler) as server:
        server.room = Room()
        server.socket = context.wrap_socket(server.socket, server_side=True)
        for role, token in server.room.tokens.items():
            print(f"{role.upper()}: https://{args.advertise}:{args.port}/#role={role}&token={token}", flush=True)
        print("Pairing URLs are secrets. Ctrl+C to stop.", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
