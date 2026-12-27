"""Configure the local motor and its systemd user unit."""

import argparse
import fcntl
import json
import os
from pathlib import Path
import secrets
import socket
import tempfile


def write_private(path, text):
    with tempfile.NamedTemporaryFile(mode="w", dir=path.parent, delete=False) as pending:
        temporary = Path(pending.name)
        try:
            pending.write(text)
            pending.close()
            temporary.replace(path)
        finally:
            temporary.unlink(missing_ok=True)


def address(config):
    return f"http://127.0.0.1:{config['port']}/view/{config['key']}"


def unit_argument(path):
    value = str(path).replace("\\", "\\\\").replace('"', '\\"').replace("%", "%%")
    return '"' + value.replace("\n", "\\n").replace("\r", "\\r") + '"'


def configure(folder, config_path, unit):
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    with (folder / ".setup.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not config_path.exists():
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
            write_private(config_path, json.dumps({"port": port, "key": secrets.token_hex(24)}))
        config = json.loads(config_path.read_text())
        write_private(folder / "viewer.ini", f"[Visualizer]\nUrl={address(config)}\n")
        unit.parent.mkdir(parents=True, exist_ok=True)
        executable = unit_argument(Path(__file__).resolve().with_name("visualizer.py"))
        write_private(unit, f"""[Unit]
Description=Motor local projectM para Nuclear
After=pipewire-pulse.service

[Service]
ExecStart=:/usr/bin/python3 {executable} --config {unit_argument(config_path)}
Restart=on-failure
RestartSec=2

[Install]
WantedBy=default.target
""")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--folder", required=True, type=Path)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--unit-file", type=Path)
    action.add_argument("--address", action="store_true")
    args = parser.parse_args()
    folder = args.folder.resolve()
    config_path = folder / "config.json"
    if args.address:
        if not config_path.is_file():
            parser.exit(1, "Primero ejecuta ./setup para configurar el motor.\n")
        print(address(json.loads(config_path.read_text())))
    else:
        configure(folder, config_path, args.unit_file)


if __name__ == "__main__":
    main()
