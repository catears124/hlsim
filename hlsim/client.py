# agent side of the protocol. actions look like hyperliquid's exchange API
import json
import socket
import time


def wire(is_buy, px, sz, tif):
    return {"a": 0, "b": is_buy, "p": f"{px:.1f}", "s": f"{sz:.5f}", "r": False, "t": {"limit": {"tif": tif}}}


def order(is_buy, px, sz, tif="Gtc"):
    return {"type": "order", "orders": [wire(is_buy, px, sz, tif)]}


def cancel(oid):
    return {"type": "cancel", "cancels": [{"a": 0, "o": oid}]}


def modify(oid, is_buy, px, sz, tif="Gtc"):
    return {"type": "modify", "oid": oid, "order": wire(is_buy, px, sz, tif)}


def connect(name, port):
    # the server might still be loading, so retry for a bit
    for _ in range(200):
        try:
            sock = socket.create_connection(("127.0.0.1", port))
            break
        except OSError:
            time.sleep(0.05)
    else:
        raise SystemExit(f"{name}: couldn't connect to port {port}")
    send(sock, {"type": "hello", "name": name})
    return sock


def send(sock, message):
    line = json.dumps(message) + "\n"
    sock.sendall(line.encode())


def run(agent, name, port):
    sock = connect(name, port)
    lines = sock.makefile("r")
    try:
        for line in lines:
            obs = json.loads(line)
            if obs["channel"] == "end":
                break
            if obs["channel"] == "step":
                reply = {"step": obs["step"], "actions": agent.decide(obs)}
                send(sock, reply)
    finally:
        lines.close()
        sock.close()
