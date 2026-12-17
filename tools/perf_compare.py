"""Compares perf.log runs (DebugOverlayView.logPerf, Full overlay): median / p90 per metric, warm-up dropped.
    python -I tools/perf_compare.py A.log B.log [...]"""
import re, statistics, sys

PATTERNS = {
    "VPS": r"VPS: ([\d.]+)", "FPS": r"FPS: ([\d.]+)",
    "frame avg ms": r"Avg: ([\d.]+)ms", "frame max ms": r"Max: ([\d.]+)ms",
    "EE ms": r"EE: [\d.]+% \(([\d.]+)ms", "EE wait ms": r"\| W ([\d.]+)ms",
    "GS ms": r"GS: [\d.]+% \(([\d.]+)ms", "VU ms": r"VU: [\d.]+% \(([\d.]+)ms", "GPU ms": r"GPU: [\d.]+% \(([\d.]+)ms",
}
WARMUP = 10.0

def load(path):
    rows, head = [], ""
    for line in open(path, encoding="utf-8", errors="replace"):
        if line.startswith("#"):
            head = line[1:].strip(); continue
        t = float(line.split("|", 1)[0])
        if t < WARMUP: continue
        rows.append({k: float(m.group(1)) for k, p in PATTERNS.items() if (m := re.search(p, line))})
    return head, rows

def pct(v, q):
    v = sorted(v); return v[min(len(v) - 1, int(q * len(v)))]

runs = [(p, *load(p)) for p in sys.argv[1:]]
print(f"{'metric':14}" + "".join(f"{(h or p)[:30]:>34}" for p, h, _ in runs))
print(f"{'samples':14}" + "".join(f"{len(r):>34}" for _, _, r in runs))
for k in PATTERNS:
    cells = []
    for _, _, rows in runs:
        v = [r[k] for r in rows if k in r]
        cells.append(f"med {statistics.median(v):7.2f}  p90 {pct(v, .9):7.2f}" if v else "-")
    print(f"{k:14}" + "".join(f"{c:>34}" for c in cells))
