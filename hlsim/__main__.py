import argparse
import sys
import time

from . import agents, bench, client, engine, view

MODEL = engine.ROOT / "build" / "sac_mm.zip"


def replay(args):
    files, final = args.files, args.final
    if not files:
        files, _, final = engine.pilot_inputs()
    r = engine.replay(files, final)

    print(f"applied {r['diffs']:,} diffs ({r['priority_insertions']:,} priority inserts) in {r['seconds']:.2f}s")
    print(f"end: {r['orders']:,} orders, {r['bid_levels']:,} bid / {r['ask_levels']:,} ask levels, "
          f"AVL heights {r['bid_height']} / {r['ask_height']}")
    print("problems:", r["problems"])
    print("matches final snapshot:", r["final_checkpoint"])
    print("OK" if r["ok"] else "FAILED")
    return 0 if r["ok"] else 1


def train(args):
    from .train import train as run_training
    run_training(args.max_steps, args.lam, args.fresh)
    return 0


def evaluate(args):
    # the best SAC model vs. always quoting at the best bid and ask, on test hours it never saw
    from stable_baselines3 import SAC
    from .train import BEST, TEST_FIRST, run_hours
    model = SAC.load(BEST, device="cpu")
    hours = engine.archive_hours(first=TEST_FIRST)
    if args.hours:
        hours = hours[:args.hours]

    def sac(obs):
        return model.predict(obs, deterministic=True)[0]

    def at_best(obs):
        return [[-1, -1]] * len(obs)

    _, sac_equity = run_hours(hours, sac, args.lam)
    _, best_equity = run_hours(hours, at_best, args.lam)
    print(f"{'hour':<16} {'sac':>9} {'at best':>9}")
    for hour, a, b in zip(hours, sac_equity, best_equity):
        print(f"{hour[0][0].name[13:26]:<16} {a:9.2f} {b:9.2f}")
    print(f"{'total':<16} {sum(sac_equity):9.2f} {sum(best_equity):9.2f}")
    return 0


def demo(args):
    l4, trades, _ = engine.pilot_inputs()

    def show(step):
        print(view.render(step), end="", flush=True)
        time.sleep(1 / args.speed)

    s = engine.simulate(l4, trades, args.agents, args.step_ms, on_step=show)
    print(f"\n{s['steps']} steps in {s['seconds']:.1f}s")
    for a in s["agents"]:
        print(f"{a['name']:<8} pos {a['position']:8.5f}  equity {a['equity']:8.3f}  fees {a['fees']:7.3f}  "
              f"maker fills {a['maker_fills']}  taker fills {a['taker_fills']}")
    return 0 if s["ok"] else 1


def benchmark(args):
    print(bench.run())
    return 0


def agent(args):
    if args.kind == "sac":
        from .env import SacAgent
        player = SacAgent(MODEL)
    else:
        player = agents.RandomAgent(args.seed)
    client.run(player, args.name, args.port)
    return 0


def build_parser():
    parser = argparse.ArgumentParser(prog="python -m hlsim")
    sub = parser.add_subparsers(required=True)

    p = sub.add_parser("replay", help="rebuild the book from recorded changes")
    p.add_argument("files", nargs="*", help="L4 input files; omit for the bundled pilot")
    p.add_argument("--final", help="final snapshot JSON to compare with")
    p.set_defaults(run=replay)

    p = sub.add_parser("train", help="train SAC on BTC Nov 4-14 until it converges (resumes if stopped)")
    p.add_argument("--max-steps", type=int, default=5_000_000, help="hard cap on training steps (default: 5000000)")
    p.add_argument("--lam", type=float, default=0.2, help="inventory-risk penalty (default: 0.2)")
    p.add_argument("--fresh", action="store_true", help="delete build/sac_run and start over")
    p.set_defaults(run=train)

    p = sub.add_parser("eval", help="compare SAC with quoting at the best bid and ask on Nov 17-19")
    p.add_argument("--hours", type=int, help="only the first N test hours (default: all)")
    p.add_argument("--lam", type=float, default=0.2, help="inventory-risk penalty (default: 0.2)")
    p.set_defaults(run=evaluate)

    p = sub.add_parser("demo", help="watch agents trade on the bundled five-minute recording")
    p.add_argument("--agents", nargs="+", default=["sac:sac-1:0", "rand:rand-1:11"], help="agents as kind:name:seed")
    p.add_argument("--step-ms", type=int, default=1000, help="market step size in milliseconds (SAC was trained on 1000)")
    p.add_argument("--speed", type=float, default=20, help="display steps per second")
    p.set_defaults(run=demo)

    p = sub.add_parser("bench", help="time the C++ replay")
    p.set_defaults(run=benchmark)

    p = sub.add_parser("agent", help="run one bot (started automatically by demo)")
    p.add_argument("--kind", choices=["sac", "rand"], required=True)
    p.add_argument("--name", required=True)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--port", type=int, required=True)
    p.set_defaults(run=agent)
    return parser


def main(argv=None):
    args = build_parser().parse_args(argv)
    sys.exit(args.run(args))


if __name__ == "__main__":
    main()
