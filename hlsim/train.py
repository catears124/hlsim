# SAC training for the BTC market maker.
#
# Everything for a run lives in build/sac_run/:
#   train.log         one line per log interval, plus validation results (tail it any time)
#   progress.csv      the same numbers as a table
#   validation.csv    one row per validation check
#   tensorboard/      for `tensorboard --logdir build/sac_run`
#   checkpoint.zip, replay_buffer.pkl, state.json   what `train` needs to resume
# The best model so far (by validation) is always in build/sac_mm.zip, so demo/eval work mid-run.
# Create build/sac_run/STOP to save and stop. Running `train` again continues where it left off.
import csv
import json
import os
import shutil
import time

import numpy as np

from . import engine
from .env import make_env

RUN = engine.ROOT / "build" / "sac_run"
CHECKPOINT = RUN / "checkpoint.zip"
BUFFER = RUN / "replay_buffer.pkl"
STATE = RUN / "state.json"
STOP = RUN / "STOP"
BEST = engine.ROOT / "build" / "sac_mm.zip"

# BTC hours by date. The three sets never overlap.
TRAIN_LAST = "2026-11-14"
VALID_FIRST = "2026-11-15"
VALID_LAST = "2026-11-16"
TEST_FIRST = "2026-11-17"

N_ENVS = 4              # hours played at the same time while training
REWARD_SCALE = 10       # 1 second steps: rewards are ~0.1 dollars, this brings them to ~1 for SAC
LOG_EVERY = 10_000
SAVE_EVERY = 50_000
VALID_EVERY = 100_000
MIN_STEPS = 1_000_000   # don't call it converged before this
PATIENCE = 5            # converged = this many validation checks in a row without a new best


def validation_hours():
    # every 4th hour of Nov 15-16: 12 hours spread over both days
    hours = engine.archive_hours(first=VALID_FIRST, last=VALID_LAST)
    return hours[::4]


def run_hours(hours, policy, lam, batch=6):
    """Plays each hour once, `batch` hours at a time. policy(observations) -> actions.
    Returns the dollar reward and final equity for every hour."""
    from stable_baselines3.common.vec_env import SubprocVecEnv

    rewards = []
    equities = []
    for start in range(0, len(hours), batch):
        group = hours[start:start + batch]
        envs = SubprocVecEnv([make_env([hour], lam) for hour in group])
        try:
            obs = envs.reset()
            total = [0.0] * len(group)
            equity = [None] * len(group)
            while None in equity:
                obs, _, dones, infos = envs.step(policy(obs))
                for i in range(len(group)):
                    if equity[i] is not None:
                        continue

                    total[i] += infos[i]["reward"]
                    if dones[i]:
                        equity[i] = infos[i]["equity"]

            rewards += total
            equities += equity
        finally:
            envs.close()

    return rewards, equities


def append_csv(path, row):
    new = not path.exists()
    with open(path, "a", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(row))
        if new:
            writer.writeheader()
        writer.writerow(row)


def log(text):
    line = time.strftime("%Y-%m-%d %H:%M:%S ") + text
    print(line, flush=True)
    with open(RUN / "train.log", "a") as f:
        f.write(line + "\n")


def save_checkpoint(model, state):
    # write to temporary names first so a crash mid-save never leaves a broken checkpoint
    model.save_replay_buffer(RUN / "replay_buffer.tmp.pkl")
    os.replace(RUN / "replay_buffer.tmp.pkl", BUFFER)
    model.save(RUN / "checkpoint.tmp.zip")
    os.replace(RUN / "checkpoint.tmp.zip", CHECKPOINT)
    STATE.write_text(json.dumps(state, indent=1))


def make_callback(lam, state):
    from stable_baselines3.common.callbacks import BaseCallback

    class Progress(BaseCallback):
        def _on_training_start(self):
            self.window_reward = 0.0
            self.window_steps = 0
            self.window_start = time.time()
            self.window_first_step = self.num_timesteps
            self.hour_equities = []
            self.next_log = self.num_timesteps + LOG_EVERY
            self.next_save = self.num_timesteps + SAVE_EVERY

        def _on_step(self):
            for info in self.locals["infos"]:
                self.window_reward += info["reward"]
                self.window_steps += 1

            for i, done in enumerate(self.locals["dones"]):
                if done:
                    self.hour_equities.append(self.locals["infos"][i]["equity"])

            if self.num_timesteps >= self.next_log:
                self.write_log()
                self.next_log += LOG_EVERY

            if self.num_timesteps >= state["next_valid"]:
                self.validate()
                state["next_valid"] += VALID_EVERY
                self.save()
                if state["checks_without_best"] >= PATIENCE and self.num_timesteps >= MIN_STEPS:
                    self.stop_reason = f"converged: no new best in {PATIENCE} validation checks"
                    return False

            if self.num_timesteps >= self.next_save:
                self.save()

            if STOP.exists():
                self.stop_reason = "STOP file"
                return False

            return True

        def save(self):
            save_checkpoint(self.model, state)
            self.next_save = self.num_timesteps + SAVE_EVERY

        def write_log(self):
            values = self.model.logger.name_to_value
            seconds = time.time() - self.window_start
            recent = ""
            if self.hour_equities:
                recent = round(float(np.mean(self.hour_equities[-10:])), 2)

            row = {
                "step": self.num_timesteps,
                "steps_per_s": round((self.num_timesteps - self.window_first_step) / seconds),
                "dollars_per_step": round(self.window_reward / self.window_steps, 6),
                "hours_finished": len(self.hour_equities),
                "recent_hour_equity": recent,
                "actor_loss": round(values.get("train/actor_loss", 0), 4),
                "critic_loss": round(values.get("train/critic_loss", 0), 4),
                "ent_coef": round(values.get("train/ent_coef", 0), 5),
            }
            append_csv(RUN / "progress.csv", row)
            self.logger.record("rollout/dollars_per_step", row["dollars_per_step"])
            self.logger.record("time/steps_per_s", row["steps_per_s"])
            self.logger.dump(self.num_timesteps)
            log(" ".join(f"{k}={v}" for k, v in row.items()))
            self.window_reward = 0.0
            self.window_steps = 0
            self.window_start = time.time()
            self.window_first_step = self.num_timesteps

        def validate(self):
            started = time.time()

            def policy(obs):
                return self.model.predict(obs, deterministic=True)[0]

            rewards, equities = run_hours(validation_hours(), policy, lam)
            # the score is real profit after fees (equity), not the reward with its inventory penalty
            score = float(np.mean(equities))
            if state["best"] is None or score > state["best"]:
                state["best"] = score
                state["best_step"] = self.num_timesteps
                state["checks_without_best"] = 0
                self.model.save(BEST)
                note = "new best, saved to build/sac_mm.zip"
            else:
                state["checks_without_best"] += 1
                note = f"{state['checks_without_best']}/{PATIENCE} checks without a new best"

            append_csv(RUN / "validation.csv", {
                "step": self.num_timesteps,
                "equity_per_hour": round(score, 3),
                "reward_per_hour": round(float(np.mean(rewards)), 3),
                "profitable_hours": sum(1 for e in equities if e > 0),
                "best": round(state["best"], 3),
            })
            self.logger.record("validation/equity_per_hour", score)
            self.logger.record("validation/reward_per_hour", float(np.mean(rewards)))
            log(f"validation at step {self.num_timesteps}: equity {score:.2f} $/hour after fees, "
                f"{sum(1 for e in equities if e > 0)}/{len(equities)} hours profitable, in {time.time() - started:.0f}s; {note}")

    callback = Progress()
    callback.stop_reason = "max steps reached"
    return callback


def train(max_steps, lam, fresh):
    import torch
    from stable_baselines3 import SAC
    from stable_baselines3.common.logger import configure
    from stable_baselines3.common.vec_env import SubprocVecEnv

    device = "cuda" if torch.cuda.is_available() else "cpu"
    if fresh and RUN.exists():
        shutil.rmtree(RUN)
    RUN.mkdir(parents=True, exist_ok=True)
    if STOP.exists():
        STOP.unlink()

    hours = engine.archive_hours(last=TRAIN_LAST)
    envs = SubprocVecEnv([make_env(hours, lam, REWARD_SCALE) for _ in range(N_ENVS)])
    try:
        if CHECKPOINT.exists():
            model = SAC.load(CHECKPOINT, env=envs, device=device)
            model.load_replay_buffer(BUFFER)
            log(f"resuming at step {model.num_timesteps} on {device}")
        else:
            model = SAC("MlpPolicy", envs, learning_starts=10_000, gradient_steps=-1, gamma=0.999, seed=0, device=device)
            STATE.write_text(json.dumps({"best": None, "best_step": None, "checks_without_best": 0,
                                         "next_valid": VALID_EVERY}, indent=1))
            log(f"new run on {device}: {len(hours)} training hours, {len(validation_hours())} validation hours, "
                f"up to {max_steps} steps")

        state = json.loads(STATE.read_text())
        model.set_logger(configure(str(RUN / "tensorboard"), ["tensorboard"]))
        callback = make_callback(lam, state)
        try:
            model.learn(max(max_steps - model.num_timesteps, 0), callback=callback,
                        reset_num_timesteps=False, log_interval=None)
            reason = callback.stop_reason
        except KeyboardInterrupt:
            reason = "Ctrl+C"

        save_checkpoint(model, state)
        log(f"stopped at step {model.num_timesteps} ({reason}); checkpoint saved. "
            f"best validation {state['best']} $/hour at step {state['best_step']}")
    finally:
        envs.close()
        if STOP.exists():
            STOP.unlink()
