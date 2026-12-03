# benchmarks: times the c++ replay (build/replay) on the pilot; the timing is done inside the c++ program
import statistics

from .engine import PILOT, replay

RUNS = 5


def table(header, rows):
    lines = ["| " + " | ".join(header) + " |", "|" + "---:|" * len(header)]
    for row in rows:
        lines.append("| " + " | ".join(row) + " |")
    return "\n".join(lines)


def run():
    results = [replay([PILOT / "l4_diffs.ndjson"]) for _ in range(RUNS)]
    seconds = statistics.median(r["seconds"] for r in results)
    first = results[0]
    return "\n\n".join([
        f"c++ replay of the pilot, median of {RUNS} runs",
        table(["diffs", "priority inserts", "seconds", "diffs/s (read + parse + apply)"],
              [[f"{first['diffs']:,}", f"{first['priority_insertions']:,}", f"{seconds:.3f}",
                f"{first['diffs'] / seconds:,.0f}"]]),
    ])
