# helpers for building orders, and a random agent to compare against
import random

from . import client


def imbalance(obs, levels=20):
    # (bid size - ask size) / total over the top levels. on our data this has about +0.4 correlation
    # with where the mid goes in the next 1-5 seconds
    bids, asks = obs["levels"]
    b = sum(float(x["sz"]) for x in bids[:levels])
    a = sum(float(x["sz"]) for x in asks[:levels])
    return (b - a) / (b + a) if b + a else 0.0


def set_quotes(obs, wanted):
    # wanted = {"B": (price, size), "A": (price, size)}. returns the actions to get there.
    # quotes already at the right price are left alone so they keep their queue spot
    actions, kept = [], set()
    for o in obs["openOrders"]:
        side = o["side"]
        if side in kept or side not in wanted:
            actions.append(client.cancel(o["oid"]))
            continue
        kept.add(side)
        px, sz = wanted[side]
        if float(o["limitPx"]) != px or float(o["sz"]) != round(sz, 5):
            actions.append(client.modify(o["oid"], side == "B", px, sz, "Alo"))
    for side, (px, sz) in wanted.items():
        if side not in kept:
            actions.append(client.order(side == "B", px, sz, "Alo"))
    return actions


class RandomAgent:
    """Random orders/cancels/modifies near the mid on about 1 step in 10. Dumps inventory over 0.05 BTC."""

    def __init__(self, seed):
        self.rng = random.Random(seed)

    def decide(self, obs):
        rng, mid = self.rng, obs["mid"]
        if not mid or rng.random() > 0.1:
            return []
        pos = float(obs["account"]["position"])
        if abs(pos) > 0.05:
            return [client.order(pos < 0, mid + (20 if pos < 0 else -20), abs(pos), "Ioc")]

        actions = []
        if rng.random() < 0.4:
            px = round(mid + rng.randint(-8, 8))
            is_buy = rng.random() < 0.5
            size = rng.choice([0.001, 0.002, 0.005])
            tif = rng.choice(["Gtc", "Ioc", "Alo"])
            actions.append(client.order(is_buy, px, size, tif))
        mine = obs["openOrders"]
        if mine and rng.random() < 0.2:
            actions.append(client.cancel(rng.choice(mine)["oid"]))
        elif mine and rng.random() < 0.1:
            o = rng.choice(mine)
            price = float(o["limitPx"]) + rng.choice([-1, 1])
            size = float(o["sz"])
            actions.append(client.modify(o["oid"], o["side"] == "B", price, size))
        return actions
