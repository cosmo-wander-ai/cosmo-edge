r"""Check an isolated native AA_00010 run without connecting to the device.

Use the adjacent 980010_VideoHealth.json test template in an isolated app's
resource/algorithm directory. Create a task from a clip containing a moving
scene, black, motion, white, motion, a held frame, then motion through EOF.
With --rtsp, also run two tasks on one initially moving RTSP channel. Hold the
image with packets still flowing, resume motion, mute the sender, then restore
it. Stop the first task before the second one. Cancel all tasks at the end.

Poll QueryTaskStatus at about 2 Hz. Write one JSON object per line with elapsed
seconds and a "tasks" map from taskId to the AA_00010 actionStatus.videoHealth
object. An empty object is allowed while a task starts. Interleave records of
the form {"elapsed":34.2,"event":"mute"} for freeze, move, mute and unmute.
Do not save full requests, stream URLs or login data.

    python3 tools/video_health/check_native.py samples.jsonl --file clip \
        --rtsp first second
"""
import argparse
import json
import statistics
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def changes(rows, key):
    result = []
    for t, status in rows:
        if not result or status[key] != result[-1][1]:
            result.append((t, status[key]))
    return result


def summarize(rows, task):
    require(rows, f"{task}: no diagnostic samples")
    counters = ("packets", "decodeInputs", "decoded", "samples", "sampleErrors", "replaced")
    for index, (_, status) in enumerate(rows):
        require(status["sampleErrors"] == status["replaced"] == 0, f"{task}: sampling failure or backlog")
        require(status["stream"] == "progressing" or status["picture"] == "unknown",
                f"{task}: stale picture finding without progress")
        if index:
            previous = rows[index - 1][1]
            require(all(status[k] >= previous[k] for k in counters), f"{task}: counter reset")
    last = rows[-1][1]
    require(last["samples"] > 0, f"{task}: no samples")
    stamps = [v for _, v in changes(rows, "lastSampleMs") if v]
    require(len(stamps) >= 2, f"{task}: insufficient sample history")
    periods = [b - a for a, b in zip(stamps, stamps[1:])]
    return {
        "counts": {k: last[k] for k in counters},
        "stream": changes(rows, "stream"),
        "picture": changes(rows, "picture"),
        "median_sample_ms": statistics.median(periods),
        "max_gap_ms": max(periods),
    }


def check_clip(rows, task):
    result = summarize(rows, task)
    streams = [s for _, s in result["stream"] if s != "waiting"]
    require(streams == ["progressing", "idle"], f"{task}: unexpected stream states {streams}")
    pictures = [s for _, s in result["picture"] if s != "unknown"]
    expected = ["no_finding", "black", "no_finding", "white", "no_finding",
                "suspected_freeze", "no_finding"]
    require(pictures == expected, f"{task}: unexpected picture sequence {pictures}")
    require(result["max_gap_ms"] < 3000, f"{task}: missed a sampling interval")
    return result


def check_rtsp(samples, events, first, second):
    def timeline(task):
        return [(t, tasks[task]) for t, tasks in samples if tasks.get(task)]

    a, b = timeline(first), timeline(second)
    result = {first: summarize(a, first), second: summarize(b, second)}
    overlap = [(tasks[first], tasks[second]) for _, tasks in samples
               if tasks.get(first) and tasks.get(second)]
    require(overlap, "no concurrent RTSP observations")
    matches = sum(x == y for x, y in overlap)
    # A status request may straddle an update to the shared snapshot.
    require(matches > 0 and all(abs(x["samples"] - y["samples"]) <= 1 for x, y in overlap),
            "diverging channel snapshots")
    require(b[-1][1]["samples"] > a[-1][1]["samples"] and b[-1][0] > a[-1][0],
            "second task did not advance independently")
    freeze, move, mute, unmute = (events[k] for k in ("freeze", "move", "mute", "unmute"))
    require(freeze < move < mute < unmute, "incorrect RTSP event order")
    for task, rows in ((first, a), (second, b)):
        require(any(t < freeze and s["picture"] == "no_finding" for t, s in rows),
                f"{task}: no healthy baseline")
        outages = [t for t, s in result[task]["stream"] if s == "no_video_packets"]
        require(len(outages) == 1 and mute <= outages[0] < unmute, f"{task}: outages {outages}")
        require(all(s["stream"] == "no_video_packets" for t, s in rows if outages[0] <= t < unmute),
                f"{task}: premature recovery")
        require(all(s["stream"] in {"progressing", "waiting", "no_video_packets"} for _, s in rows),
                f"{task}: unexpected transport state")
        frozen = [(t, s) for t, s in rows if freeze <= t < move and s["picture"] == "suspected_freeze"]
        require(frozen and frozen[-1][1]["packets"] > frozen[0][1]["packets"],
                f"{task}: missing live freeze")
        require(any(move <= t < mute and s["picture"] == "no_finding" for t, s in rows),
                f"{task}: no recovery from freeze")
        require(rows[-1][0] > unmute and rows[-1][1]["picture"] == "no_finding"
                and rows[-1][1]["streamIndex"] != frozen[0][1]["streamIndex"],
                f"{task}: no recovery after reconnect")
    result["shared"] = {"equal": matches, "overlap": len(overlap)}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--file", action="append", default=[], metavar="TASK")
    parser.add_argument("--rtsp", nargs=2, metavar=("FIRST", "SECOND"))
    args = parser.parse_args()
    if not args.file and not args.rtsp:
        parser.error("select at least one --file or --rtsp pair")
    with args.log.open(encoding="utf-8") as source:
        records = [json.loads(line) for line in source]
    events = {r["event"]: r["elapsed"] for r in records if "event" in r}
    samples = [(r["elapsed"], r["tasks"]) for r in records if "tasks" in r]
    require(samples and not samples[-1][1], "missing empty task list after cleanup")
    require(all(a[0] < b[0] for a, b in zip(samples, samples[1:])), "non-monotonic timeline")
    result = {}
    for task in args.file:
        rows = [(t, tasks[task]) for t, tasks in samples if tasks.get(task)]
        result[task] = check_clip(rows, task)
    if args.rtsp:
        result.update(check_rtsp(samples, events, *args.rtsp))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
