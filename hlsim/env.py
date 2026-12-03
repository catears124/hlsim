# gymnasium wrapper around the c++ server. the server is the environment (it runs the market and computes the
# reward), this file just turns its JSON into numbers for the RL library and the numbers back into orders.
# one episode = one replay of an L4 file.
import collections
import json
import subprocess

import gymnasium as gym
import numpy as np

from . import agents, client, engine

SIZE = 0.01      # BTC per quote
MAX_POS = 0.05   # don't quote the side that would make the position bigger than this
MAX_TICKS = 60   # quotes go $0 to $60 behind the best price. past ~$50 they almost never fill, so the agent can stay out.
                 # a maker round trip costs ~$23 per BTC in fees, so profit needs fills that the price doesn't run through
N_FEATURES = 13


class Features:
    """Turns observations into numbers. Keeps 5 minutes of history, because whether a fill pays for its
    fees depends on where the price goes over the next minutes, not the next step."""

    def __init__(self):
        self.history = collections.deque()  # (time ms, mid, signed trade flow in that step)

    def vector(self, obs):
        bids, asks = obs["levels"]
        mid = obs["mid"]
        spread = 0
        if bids and asks:
            spread = float(asks[0]["px"]) - float(bids[0]["px"])

        flow = 0
        for trade in obs["trades"]:
            flow += float(trade["sz"]) * (1 if trade["side"] == "B" else -1)

        now = obs["time"]
        self.history.append((now, mid, flow))
        while self.history[0][0] < now - 300_000:
            self.history.popleft()

        def change(seconds, scale):
            # mid now minus mid `seconds` ago. scale is about the 95th percentile on a busy hour
            for t, m, _ in self.history:
                if t >= now - seconds * 1000:
                    return np.tanh((mid - m) / scale) if m and mid else 0
            return 0

        def total_flow(seconds, scale):
            return np.tanh(sum(f for t, _, f in self.history if t >= now - seconds * 1000) / scale)

        mids = [m for t, m, _ in self.history if t >= now - 60_000 and m]
        volatility = np.std(np.diff(mids)) if len(mids) > 2 else 0

        pos = float(obs["account"]["position"])
        unrealized = 0
        if pos and mid:
            unrealized = np.tanh((mid - obs["account"]["entryPx"]) * np.sign(pos) / 50)

        return np.array([
            agents.imbalance(obs, 1), agents.imbalance(obs, 5), agents.imbalance(obs, 20),
            min(spread, 10) / 10,
            pos / MAX_POS,
            unrealized,
            change(10, 50), change(60, 150), change(300, 350),
            np.tanh(volatility / 10),
            total_flow(10, 30), total_flow(60, 120),
            (now % 3_600_000) / 3_600_000,  # how far into the hour, the episode ends at the top of it
        ], dtype=np.float32)


def quotes(obs, action):
    # action is 2 numbers in [-1, 1]: how far behind the best bid / best ask to quote
    bids, asks = obs["levels"]
    if not bids or not asks:
        return []
    pos = float(obs["account"]["position"])
    best_bid, best_ask = float(bids[0]["px"]), float(asks[0]["px"])
    wanted = {}
    if pos + SIZE <= MAX_POS + 1e-9:
        ticks = round((float(action[0]) + 1) / 2 * MAX_TICKS)
        wanted["B"] = (best_bid - ticks, SIZE)
    if -pos + SIZE <= MAX_POS + 1e-9:
        ticks = round((float(action[1]) + 1) / 2 * MAX_TICKS)
        wanted["A"] = (best_ask + ticks, SIZE)
    return agents.set_quotes(obs, wanted)


class MarketMakingEnv(gym.Env):
    def __init__(self, hours, step_ms=1000, lam=0.2, reward_scale=1.0):
        # hours = list of (l4 files, trade files). each reset picks one at random.
        # reward_scale only changes what the learner sees; info["reward"] is always in dollars
        self.hours, self.step_ms, self.lam = hours, step_ms, lam
        self.reward_scale = reward_scale
        self.observation_space = gym.spaces.Box(-1, 1, (N_FEATURES,), np.float32)
        self.action_space = gym.spaces.Box(-1, 1, (2,), np.float32)
        self.server = self.sock = self.lines = None

    def reset(self, seed=None, options=None):
        super().reset(seed=seed)
        self.close()
        l4, trades = self.hours[self.np_random.integers(len(self.hours))]
        port = engine.free_port()
        cmd = engine.server_command(l4, trades, port, self.step_ms)
        cmd += ["--lambda", str(self.lam)]
        self.server = subprocess.Popen(cmd, stdout=subprocess.DEVNULL)
        self.sock = client.connect("sac", port)
        self.lines = self.sock.makefile("r")
        self.lines.readline()
        self.obs = json.loads(self.lines.readline())
        self.features = Features()
        return self.features.vector(self.obs), {}

    def step(self, action):
        reply = {"step": self.obs["step"], "actions": quotes(self.obs, action)}
        client.send(self.sock, reply)
        self.obs = json.loads(self.lines.readline())
        # the hour running out is a time limit, not a real end, so it's "truncated"
        out_of_time = self.obs["channel"] == "end"
        reward = self.obs["reward"]
        info = {"equity": self.obs["account"]["equity"], "reward": reward}
        return self.features.vector(self.obs), reward * self.reward_scale, False, out_of_time, info

    def close(self):
        if self.lines is not None:
            self.lines.close()
            self.lines = None
        if self.sock is not None:
            self.sock.close()
            self.sock = None
        if self.server is not None:
            self.server.kill()
            self.server.wait()
            self.server = None


def make_env(hours, lam=0.2, reward_scale=1.0):
    # SB3's parallel envs need a function that builds the env inside each worker process
    def make():
        return MarketMakingEnv(hours, lam=lam, reward_scale=reward_scale)
    return make


class SacAgent:
    """Runs a trained SAC model as a normal agent (for the demo)."""

    def __init__(self, path):
        from stable_baselines3 import SAC
        self.model = SAC.load(path, device="cpu")
        self.features = Features()

    def decide(self, obs):
        action, _ = self.model.predict(self.features.vector(obs), deterministic=True)
        return quotes(obs, action)
