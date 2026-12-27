#!/usr/bin/env python3
"""Local video bridge between the Nuclear view and the projectM renderer."""

import argparse
import hmac
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import threading
import time
from urllib.parse import parse_qs, urlsplit
from preferences import Preferences


def pulse_list(kind):
    result = subprocess.run(
        ["pactl", "--format=json", "list", kind],
        capture_output=True, timeout=2, check=True,
    )
    return json.loads(result.stdout)


def nuclear_output():
    """Find a specific playback stream and its monitor, without using the mic."""
    try:
        streams = pulse_list("sink-inputs")
        stream = next((item for item in reversed(streams)
                       if not item.get("corked")
                       and item["properties"].get("application.name") == "Nuclear"
                       and item["properties"].get("application.process.binary")
                       in ("WebKitWebProcess", "nuclear-music-player")), None)
        if not stream:
            return None
        sink = next((item for item in pulse_list("sinks")
                     if item["index"] == stream["sink"]), None)
        if sink and sink.get("monitor_source"):
            return str(stream["index"]), sink["monitor_source"]
    except (OSError, ValueError, KeyError, subprocess.SubprocessError):
        return None
    return None


class Frames:
    def __init__(self, server):
        self.server = server
        self.changed = threading.Condition()
        self.viewers = {}
        self.sequence = 0
        self.image = None

    def attach(self, channel):
        with self.changed:
            ticket = object()
            self.viewers[channel] = ticket
            self.changed.notify_all()
            return ticket

    def detach(self, channel, ticket):
        with self.changed:
            if self.viewers.get(channel) is ticket:
                del self.viewers[channel]
                self.changed.notify_all()

    def frame_for(self, channel, ticket, sequence):
        with self.changed:
            self.changed.wait_for(
                lambda: self.viewers.get(channel) is not ticket
                or (self.image is not None and self.sequence != sequence),
                timeout=0.25,
            )
            if self.viewers.get(channel) is not ticket:
                return None
            return self.sequence, self.image if self.sequence != sequence else None

    def publish(self, image):
        with self.changed:
            self.image = image
            self.sequence += 1
            self.changed.notify_all()

    def has_viewers(self):
        with self.changed:
            return bool(self.viewers)

    def render(self, source):
        args = ["--test"] if self.server.test_pattern else list(source)
        settings = self.server.preferences
        revision, options = settings.render_environment()
        with subprocess.Popen(
            [str(self.server.renderer), *args], stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, stdin=subprocess.DEVNULL,
            env=self.server.render_environment | options, bufsize=0,
        ) as proc:
            try:
                self.read_frames(proc.stdout.fileno(), proc.stderr.fileno(), source, revision)
            finally:
                proc.terminate()
                try:
                    proc.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()

    def read_frames(self, fd, status_fd, source, revision):
        buffer = bytearray()
        diagnostics = b""
        last_frame = time.monotonic()
        recheck_at = last_frame + 1
        settings = self.server.preferences
        while self.has_viewers() and revision == settings.as_revision():
            now = time.monotonic()
            if now - last_frame > 4:
                return
            if not self.server.test_pattern and now >= recheck_at:
                if nuclear_output() != source:
                    return
                recheck_at = now + 1
            readable, _, _ = select.select([fd, status_fd], [], [], 0.2)
            if status_fd in readable:
                status = os.read(status_fd, 4096)
                if not status and fd not in readable:
                    return
                diagnostics += status
                lines = diagnostics.split(b"\n")
                diagnostics = lines.pop()[-16384:]
                for line in lines:
                    if line.startswith(b"PROJECTM_PRESET\t"):
                        settings.report(revision, line.partition(b"\t")[2].decode(errors="replace"))
                    elif line.strip():
                        print(line.decode(errors="replace")[:500], flush=True)
            if fd not in readable:
                continue
            data = os.read(fd, 65536)
            if not data:
                return
            buffer.extend(data)
            while len(buffer) >= 4:
                size, = struct.unpack_from("!I", buffer)
                if not 0 < size < 2_000_000:
                    return
                if len(buffer) < size + 4:
                    break
                self.publish(bytes(buffer[4:size + 4]))
                del buffer[:size + 4]
                last_frame = time.monotonic()

    def run(self):
        while True:
            with self.changed:
                self.changed.wait_for(lambda: bool(self.viewers))
            source = None if self.server.test_pattern else nuclear_output()
            if source or self.server.test_pattern:
                try:
                    self.render(source)
                except OSError as error:
                    print(f"projectM: {error}", flush=True)
                finally:
                    self.publish(None)
            time.sleep(0.35)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, _format, *_args):
        # The request path contains the local viewer key.
        return

    def client_alive(self):
        if not select.select([self.connection], [], [], 0)[0]:
            return True
        try:
            return bool(self.connection.recv(1, socket.MSG_PEEK | socket.MSG_DONTWAIT))
        except BlockingIOError:
            return True

    def do_GET(self):
        address = urlsplit(self.path)
        if hmac.compare_digest(address.path, self.server.settings_path):
            self.send_json(200, self.server.preferences.view())
            return
        if not hmac.compare_digest(address.path, self.server.viewer_path):
            self.send_error(404)
            return
        # The Nuclear view adds an attempt counter. WinTC uses the plain URL.
        channel = "nuclear" if "attempt" in parse_qs(address.query) else "wintc"
        frames = self.server.frames
        ticket = frames.attach(channel)
        try:
            self.serve_view(frames, channel, ticket)
        except (BrokenPipeError, ConnectionResetError, TimeoutError):
            pass
        finally:
            frames.detach(channel, ticket)

    def do_POST(self):
        if not hmac.compare_digest(urlsplit(self.path).path, self.server.settings_path):
            self.send_error(404)
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 4096:
                raise ValueError("Tamaño de solicitud inválido")
            self.connection.settimeout(3)
            self.server.preferences.apply(json.loads(self.rfile.read(length)))
        except (ValueError, TimeoutError) as error:
            self.send_json(400, {"error": str(error)})
            return
        self.send_json(200, self.server.preferences.view())

    def send_json(self, status, payload):
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def serve_view(self, frames, channel, ticket):
        self.connection.settimeout(3)
        self.close_connection = True
        self.send_response(200)
        self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=projectm-frame")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()

        sequence = -1
        while self.client_alive():
            update = frames.frame_for(channel, ticket, sequence)
            if update is None:
                return
            sequence, image = update
            if image is None:
                continue
            self.wfile.write(
                f"--projectm-frame\r\nContent-Type: image/jpeg\r\n"
                f"Content-Length: {len(image)}\r\n\r\n".encode("ascii")
            )
            self.wfile.write(image)
            self.wfile.write(b"\r\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--test-pattern", action="store_true")
    args = parser.parse_args()
    settings = json.loads(args.config.read_text())
    root = Path(__file__).resolve().parent
    with ThreadingHTTPServer(("127.0.0.1", settings["port"]), Handler) as server:
        server.viewer_path = f"/view/{settings['key']}"
        server.settings_path = f"/settings/{settings['key']}"
        server.preferences = Preferences(args.config.with_name("preferences.json"))
        server.renderer = root / "projectm-renderer"
        server.render_environment = os.environ.copy()
        local_library = str(root / "lib")
        if (root / "lib/libprojectM.so.3").is_file():
            server.render_environment["LD_LIBRARY_PATH"] = local_library
        server.test_pattern = args.test_pattern
        server.frames = Frames(server)
        threading.Thread(target=server.frames.run, daemon=True).start()
        server.serve_forever()


if __name__ == "__main__":
    main()
