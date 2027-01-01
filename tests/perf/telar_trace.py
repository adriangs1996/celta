"""Model a clean CELTA_BUILD_TRACE profile. All durations are in seconds."""
from collections import defaultdict
import argparse
import csv
import heapq
import json
from pathlib import Path


def analyze(trace, checkpoints=None, measured=None, eager_links=False):
    tasks = {row["id"]: row for row in trace["events"] if "start" in row}
    workers = {row["worker"] for row in tasks.values()}
    assert tasks and len(tasks) == len(trace["events"]), "a clean build is required"
    users = defaultdict(list)
    deps = {}
    for i, t in tasks.items():
        deps[i] = [d for d in t["inputs"] if d in tasks]
        for d in deps[i]:
            users[d].append(i)
    start = min(t["start"] for t in tasks.values())
    tail = trace["elapsed"] - max(t["end"] for t in tasks.values())

    def replay(saving):
        pending = {i: len(pred) for i, pred in deps.items()}
        links, ready, running = [], [], []

        def enqueue(i):
            t = tasks[i]
            priority = t["priority"]
            heapq.heappush(links if t["kind"] == 0 else ready,
                           (t["kind"] == 2, priority if priority >= 0 else len(tasks), i))

        for i, n in pending.items():
            if n == 0:
                enqueue(i)
        now, done = start, 0
        while links or ready or running:
            while (links or ready) and len(running) < len(workers):
                linking = any(tasks[j]["kind"] == 0 for _, j in running)
                choose_link = links and (eager_links or not ready or not linking)
                _, _, i = heapq.heappop(links if choose_link else ready)
                t = tasks[i]
                duration = t["end"] - t["start"] - saving(t)
                heapq.heappush(running, (now + max(0, duration), i))
            now, i = heapq.heappop(running)
            done += 1
            for j in users[i]:
                pending[j] -= 1
                if not pending[j]:
                    enqueue(j)
        assert done == len(tasks)
        return now + tail

    baseline = replay(lambda t: 0)
    error = abs(baseline / trace["elapsed"] - 1)
    print(f"observed {trace['elapsed']:.3f}, replay {baseline:.3f}, error {error:.2%}")
    total = sum(t["cpu"] + t["child_cpu"] for t in tasks.values())
    print(f"{len(tasks)} tasks, {len(workers)} workers, {total:.3f} CPU s")
    print("phase,CPU seconds,p,maximum CPU speedup,predicted CPU at 2x,replay at 2x,ideal replay")
    def display(phase, contribution):
        cpu = sum(contribution(t, "cpu") for t in tasks.values())
        p = cpu / total
        half = replay(lambda t: contribution(t, "wall") / 2)
        ideal = replay(lambda t: contribution(t, "wall"))
        print(f"{phase},{cpu:.3f},{p:.5f},{1/(1-p):.4f},{total*(1-p/2):.3f},{half:.3f},{ideal:.3f}")

    for name, kind in {"link": 0, "generate": 1, "compile": 2, "archive": 3}.items():
        def action(t, which):
            if t["kind"] != kind:
                return 0
            return t["cpu"] + t["child_cpu"] if which == "cpu" else t["end"] - t["start"]
        display(name, action)

    if "phase_cpu" in next(iter(tasks.values())):
        def part(t, which, index):
            return t["phase_" + which][index] if t["kind"] == 2 and not t["child_cpu"] else 0

        for index, name in enumerate(("driver", "cc1", "frontend", "parse", "backend", "optimize", "machine")):
            display("compile." + name, lambda t, which: part(t, which, index))

        if checkpoints:
            times = {}
            for i, t in tasks.items():
                if t["kind"] != 0:
                    continue
                rows = (checkpoints / f"ld-{i}.tsv").read_text().splitlines()
                points = {label: (float(wall), float(own) + float(children))
                          for label, wall, own, children, *_ in (row.split() for row in rows)}
                assert len(rows) == len(points), "overlapping runs in checkpoint directory"
                for phase, begin, end in (("ld", "ld-in", "ld-out"), ("instances", "instances", "archive")):
                    wall, cpu = [b - a for a, b in zip(points[begin], points[end])]
                    assert 0 <= wall <= t["end"] - t["start"] and 0 <= cpu <= t["child_cpu"]
                    times[i, phase, "wall"] = wall
                    times[i, phase, "cpu"] = cpu

            def linker(t, which):
                return times.get((t["id"], "ld", which), 0)

            display("link.ld", linker)
            display("link.instances", lambda t, which: times.get((t["id"], "instances", which), 0))
            display("parse+ld", lambda t, which: part(t, which, 3) + linker(t, which))
            display("parse+optimize+ld", lambda t, which: part(t, which, 3) + part(t, which, 5) + linker(t, which))
            if measured:
                # Apply the observed ratios to the old graph without changing any other phase.
                def fraction(name, contribution):
                    return 1 - measured[name] / sum(contribution(t, "cpu") for t in tasks.values())

                parse = fraction("compile.parse", lambda t, which: part(t, which, 3))
                ld = fraction("link.ld", linker)
                estimate = replay(lambda t: part(t, "wall", 3) * parse + linker(t, "wall") * ld)
                print(f"replay at measured parse and ld ratios: {estimate:.3f} s")
    return error


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("checkpoints", type=Path, nargs="?")
    parser.add_argument("measured", type=Path, nargs="?")
    parser.add_argument("--eager-links", action="store_true", help="replay the original link-first scheduler")
    args = parser.parse_args()
    measured = None
    if args.measured:
        rows = csv.reader(args.measured.read_text().splitlines()[3:])
        measured = {row[0]: float(row[1]) for row in rows if len(row) == 7}
    analyze(json.loads(args.trace.read_text()), args.checkpoints, measured, args.eager_links)
