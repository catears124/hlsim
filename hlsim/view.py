# draws the order book and agent accounts in the terminal
import datetime
import os

RED, GREEN, GREY, RESET = "\x1b[31m", "\x1b[32m", "\x1b[90m", "\x1b[0m"

if os.name == "nt":
    os.system("")  # turns on colour codes in the windows console


def level(row, colour):
    return f"{colour}{float(row['px']):12.1f} {float(row['sz']):12.5f} {row['n']:7d}{RESET}"


def render(step):
    # the book shown is the first agent's copy of the market (the real one plus that agent's orders)
    market = step["market"]
    bids, asks = market["levels"][0][:10], market["levels"][1][:10]
    timestamp = datetime.datetime.fromtimestamp(market["time"] / 1000, datetime.timezone.utc)

    lines = [f"BTC-PERP  step {market['step']}  {timestamp:%H:%M:%S.%f}"[:-3], ""]
    lines.append(f"{'price':>12} {'size':>12} {'orders':>7}")
    for row in reversed(asks):
        lines.append(level(row, RED))
    lines.append(f"{GREY}{'mid':>12} {market['mid']:12.2f}{RESET}")
    for row in bids:
        lines.append(level(row, GREEN))
    lines.append("")
    lines.append(f"{'agent':<8} {'pos':>8} {'entry':>9} {'pnl':>8} {'fees':>8} {'equity':>8} {'maker':>6} {'taker':>6} {'orders':>6} {'rej':>5}")
    for agent in step["agents"]:
        lines.append(
            f"{agent['name']:<8} {agent['position']:8.5f} {agent['entry']:9.1f} "
            f"{agent['realized']:8.3f} {agent['fees']:8.3f} {agent['equity']:8.3f} "
            f"{agent['maker_fills']:6d} {agent['taker_fills']:6d} {agent['orders']:6d} {agent['rejects']:5d}"
        )
    return "\x1b[H\x1b[J" + "\n".join(lines) + "\n"
