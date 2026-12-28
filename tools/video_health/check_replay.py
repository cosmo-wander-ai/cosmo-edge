r"""Replay deterministic picture faults against the native analyzer (no Python packages).

From the repository root:
    out=$(mktemp -d)
    c++ -std=c++17 -O2 -Isrc -I3rd/include src/flow/video/VideoHealthAnalyzer.cc \
        tools/video_health/Replay.cc -o "$out/replay"
    python3 tools/video_health/check_replay.py --replay "$out/replay" --out "$out/results"

The runner uses FFmpeg only for decoding, scaling and injecting Gaussian blur.
Use --period-ms 2000 to test 0.5 fps and --save-gray to retain the simulated clips.
The unmasked clock is a known miss control, not a successful freeze detection.
"""
import argparse
import hashlib
import json
import random
import subprocess
from pathlib import Path

CLIP = Path("data/test-video/Safety Helmet.mp4")
START_MS, END_MS, DURATION_MS = 4000, 10000, 15000


def decode(ffmpeg, width, height, period, count, blur=False):
    filters = f"fps=1000/{period}:round=up,format=gray,"
    if blur:
        filters += "gblur=sigma=6:steps=3,"
    filters += f"scale={width}:{height}:flags=area,format=gray"
    cmd = [ffmpeg, "-v", "error", "-nostdin", "-filter_threads", "1", "-i", str(CLIP),
           "-vf", filters, "-frames:v", str(count), "-f", "rawvideo", "-pix_fmt", "gray", "-"]
    data = subprocess.check_output(cmd)
    size = width * height
    if len(data) != size * count:
        raise ValueError(f"expected {count} samples from {CLIP}")
    return [data[i:i + size] for i in range(0, len(data), size)]


def scenarios(clean, blurred, width, height, period):
    start, end = START_MS // period, END_MS // period

    def sample(name, expected, alter):
        frames = clean.copy()
        for i in range(start, end):
            frames[i] = alter(i)
        return name, expected, frames

    def clock(i):
        frame = bytearray(clean[start])
        # Keep the real timestamp patch of the repository clip live over a frozen scene.
        for y in range(height * 35 // 360, height * 60 // 360):
            left = y * width + width * 43 // 640
            right = y * width + width * 165 // 640
            frame[left:right] = clean[i][left:right]
        return bytes(frame)

    def cover(i):
        frame = bytearray(clean[i])
        for y in range(height):
            frame[y * width:y * width + width // 2] = bytes([100]) * (width // 2)
        return bytes(frame)

    def noise(i):
        rng = random.Random(100 + i)
        # Approximate area-resized, independent full-resolution luma noise.
        stddev = 24 * width / 1920
        return bytes(max(0, min(255, round(x + rng.gauss(0, stddev)))) for x in blurred[i])

    dim = bytes(int(v * 0.18) for v in range(256))
    glare = bytes(255 - int((255 - v) * 0.07) for v in range(256))
    contrast = bytes(int(128 + 0.30 * (v - 128)) for v in range(256))
    white = bytes([255]) * (width * height)
    yield "clean", None, clean
    yield sample("black", "black", lambda i: bytes(width * height))
    yield sample("white", "white", lambda i: white)
    yield sample("freeze", "suspected_freeze", lambda i: clean[start])
    yield sample("clock_masked", "suspected_freeze", clock)
    yield sample("clock_unmasked", None, clock)
    yield sample("half_cover", "obstruction", cover)
    yield sample("blur", "blur", lambda i: blurred[i])
    yield sample("blur_noise", "blur", noise)
    yield sample("dim", "underexposed", lambda i: clean[i].translate(dim))
    yield sample("glare", "overexposed", lambda i: clean[i].translate(glare))
    yield sample("contrast", None, lambda i: clean[i].translate(contrast))
    yield sample("flash", None, lambda i: white if i == start else clean[i])


def check(rows, expected, times, period):
    if [r["time_ms"] for r in rows] != times:
        return ["incomplete timeline"]
    delay = 4000 if expected == "suspected_freeze" else 3000
    onset = START_MS + max(2 * period, delay)
    errors = []
    for row in rows:
        t = row["time_ms"]
        state = "unknown" if t == 0 else "clear"
        if expected and onset <= t <= END_MS:
            state = expected
        if row["confirmed"] != state:
            errors.append(f"{t} ms expected {state}, observed {row['confirmed']}")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replay", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--period-ms", type=int, choices=(500, 1000, 2000), default=1000)
    parser.add_argument("--save-gray", action="store_true")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)
    period = args.period_ms
    times = list(range(0, DURATION_MS, period))
    summary = {
        "clip_sha256": hashlib.sha256(CLIP.read_bytes()).hexdigest(),
        "binary_sha256": hashlib.sha256(args.replay.read_bytes()).hexdigest(),
        "ffmpeg": subprocess.check_output([args.ffmpeg, "-version"], text=True).splitlines()[0],
        "fault_interval_ms": [START_MS, END_MS],
        "period_ms": period,
        "cases": {},
    }
    failures = 0
    for width in (320, 640):
        height = width * 9 // 16
        clean = decode(args.ffmpeg, width, height, period, len(times))
        blurred = decode(args.ffmpeg, width, height, period, len(times), True)
        for name, expected, frames in scenarios(clean, blurred, width, height, period):
            case = f"{width}-{name}"
            argv = [str(width), str(height), str(period), "--reference-first"]
            if name == "clock_masked":
                argv.extend(["--exclude", "0", "0", str(width // 2), str(height // 6)])
            elif name != "clock_unmasked":
                for y in (0, height * 5 // 6):
                    argv.extend(["--exclude", "0", str(y), str(width), str(height // 6)])
            raw = b"".join(frames)
            if args.save_gray:
                (args.out / f"{case}.gray").write_bytes(raw)
            result = subprocess.check_output([str(args.replay.resolve()), *argv], input=raw)
            (args.out / f"{case}.jsonl").write_bytes(result)
            rows = [json.loads(line) for line in result.splitlines()]
            errors = check(rows, expected, times, period)
            failures += bool(errors)
            states = [r["confirmed"] for r in rows]
            transitions = [(r["time_ms"], states[i]) for i, r in enumerate(rows)
                           if i == 0 or states[i - 1] != states[i]]
            kind = "known_miss" if name == "clock_unmasked" else ("positive" if expected else "negative")
            summary["cases"][case] = {"args": argv, "kind": kind, "expected": expected, "errors": errors,
                                       "transitions": transitions, "sha256": hashlib.sha256(raw).hexdigest()}
            print(case, errors or kind, transitions)
    summary["failures"] = failures
    (args.out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(f"{len(summary['cases'])} cases, {failures} unexpected timelines")
    return int(failures != 0)


if __name__ == "__main__":
    raise SystemExit(main())
