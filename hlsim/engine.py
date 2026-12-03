# Small Python helpers around the C++ programs in build/.
import json
import os
import socket
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PILOT = ROOT / "data" / "btc_20261202T1200_5m" / "raw"
ARCHIVE = ROOT.parent / "data" / "archive"


def program(name):
    """Return a built program, with a useful hint when it has not been built."""
    suffix = ".exe" if os.name == "nt" else ""
    path = ROOT / "build" / f"{name}{suffix}"
    if not path.exists():
        sys.exit(f"{path} not found. Build the C++ programs first with: make")
    return str(path)


def pilot_inputs():
    """Return the bundled five-minute replay inputs."""
    return (
        [PILOT / "l4_diffs.ndjson"],
        sorted(PILOT.glob("trades.p*.json")),
        PILOT / "l4_final_snapshot.json",
    )


def archive_hours(first="", last="9999"):
    """Find archive hours between the inclusive date bounds."""
    hours = []
    pattern = "l4_diffs/*/BTC_l4_diffs_*T??.ndjson.zst"
    for l4 in sorted(ARCHIVE.glob(pattern)):
        hour = l4.name.removeprefix("BTC_l4_diffs_").removesuffix(".ndjson.zst")
        trades = ARCHIVE / "trades" / hour[:10] / f"BTC_trades_{hour}.ndjson.zst"
        if first <= hour[:10] <= last and trades.exists():
            hours.append(([l4], [trades]))
    return hours


def replay(files, final=None):
    """Replay L4 files and return the C++ program's JSON summary."""
    cmd = [program("replay"), *files]
    if final:
        cmd.extend(["--final", str(final)])
    out = subprocess.run(cmd, capture_output=True, text=True)
    if not out.stdout:
        sys.exit(out.stderr)
    return json.loads(out.stdout)


def free_port():
    """Ask the operating system for a currently unused local TCP port."""
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def server_command(l4, trades, port, step_ms, agents=1):
    cmd = [
        program("server"),
        "--agents", str(agents),
        "--port", str(port),
        "--step-ms", str(step_ms),
    ]
    for path in l4:
        cmd.extend(["--l4", str(path)])
    for path in trades:
        cmd.extend(["--trades", str(path)])
    return cmd

def simulate(l4, trades, agents, step_ms=1000, on_step=None):
    """Run one server with a separate bot process for each kind:name:seed."""
    port = free_port()
    cmd = server_command(l4, trades, port, step_ms, len(agents))
    if on_step:
        cmd.append("--feed")
    server = subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True)
    bots = []
    try:
        for spec in agents:
            kind, name, seed = spec.split(":")
            command = [sys.executable, "-m", "hlsim", "agent", "--kind", kind,
                       "--name", name, "--seed", seed, "--port", str(port)]
            bots.append(subprocess.Popen(command, cwd=ROOT))
        for line in server.stdout:
            message = json.loads(line)
            if message["type"] == "summary":
                server.wait()
                return message
            if message["type"] == "step" and on_step:
                on_step(message)
        raise RuntimeError(f"Server exited without a summary (exit {server.wait()})")
    finally:
        server.stdout.close()
        server.terminate()
        server.wait()
        for bot in bots:
            bot.wait()
