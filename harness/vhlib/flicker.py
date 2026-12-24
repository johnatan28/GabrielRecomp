"""Flicker measure on the frames the game really presented (exe switch VH_PRESENT_DUMP, scale 1).

The exe writes `<prefix>_<NNNNN>_<va>.bmp` for every presented frame while the flag file `<prefix>` exists. Two things go wrong
there and neither shows in a single screenshot:

 1. the wrong target is presented for a frame: its size differs from the others (the 126x126 shadow map is the known suspect;
    `offscreen-last flips` in the fps line counts the same thing) -> `odd_size_frames`;
 2. pixels blink: in frames a, b, c (consecutive) pixel p differs between a and b and between b and c, but a and c agree. Smooth
    camera motion cannot do that (it changes a -> b -> c monotonically), a shadow that pops out for one frame can.
    -> per-frame `blink` = share of pixels doing it.

Needs Pillow + numpy (BLOCKED without them, like the screenshot checks). A measure, not a verdict: particles and fast animation
blink too, so compare against a still scene and against the same route on a build without the suspected change.
"""
from __future__ import annotations

import re
from collections import Counter
from math import isfinite
from pathlib import Path

NAME = re.compile(r"_(\d{5})_([0-9A-Fa-f]{8})\.bmp$")


def frames(prefix: str | Path) -> list[Path]:
    p = Path(prefix)
    out = []
    for f in p.parent.glob(p.name + "_*.bmp"):
        m = NAME.search(f.name)
        if m:
            out.append((int(m.group(1)), f))
    return [f for _, f in sorted(out)]


def roi_contrast(paths: list[Path], region: tuple[int, int, int, int],
                 control: tuple[int, int, int, int], threshold: float = 8.0) -> dict:
    """Track local-vs-control luma in consecutive presented frames, not a bug verdict.

    Use nearby non-overlapping boxes that stay on the same surfaces. Camera cuts,
    moving geometry and lighting can still trigger events; inspect the clip.
    """
    from PIL import Image, ImageStat

    if not isfinite(threshold) or threshold <= 0:
        raise ValueError("threshold must be finite and positive")
    if (max(region[0], control[0]) < min(region[2], control[2])
            and max(region[1], control[1]) < min(region[3], control[3])):
        raise ValueError("region and control must not overlap")
    if not paths:
        raise ValueError("no presented frame BMPs")
    sizes = Counter()
    entries = []
    for p in paths:
        match = NAME.search(p.name)
        if not match:
            raise ValueError(f"not a presented frame: {p.name}")
        with Image.open(p) as im:
            sizes[im.size] += 1
            entries.append((p, int(match[1]), im.size))
    # Prefer the larger target on a tie; never use screen-space boxes on a different target size.
    frame_size = max(sizes, key=lambda s: (sizes[s], s[0] * s[1], s))
    width, height = frame_size
    for x0, y0, x1, y1 in (region, control):
        if not (0 <= x0 < x1 <= width and 0 <= y0 < y1 <= height):
            raise ValueError(f"invalid box for predominant frame size {width}x{height}")

    rows, events, skipped = [], [], []
    prev = None
    pairs = 0
    for p, number, size in entries:
        if size != frame_size:
            skipped.append({"frame": number, "size": list(size)})
            prev = None
            continue
        with Image.open(p) as im:
            if im.size != size:
                raise ValueError(f"frame size changed while reading {p.name}")
            target, reference = (ImageStat.Stat(im.crop(box).convert("L")).mean[0]
                                 for box in (region, control))
        contrast = target - reference
        rows.append({"frame": number, "target": round(target, 3),
                     "control": round(reference, 3), "contrast": round(contrast, 3)})
        if prev and number == prev[0] + 1:
            pairs += 1
            delta = contrast - prev[1]
            if abs(delta) >= threshold:
                events.append({"frame": number, "delta": round(delta, 3)})
        prev = (number, contrast)
    return {"frames": rows, "pairs": pairs, "events": events, "threshold": threshold,
            "frame_size": list(frame_size), "skipped": skipped}


def analyze(paths: list[Path], thr: int = 24, band: tuple[float, float] = (0.45, 1.0)) -> dict:
    import numpy as np
    from PIL import Image

    sizes: dict[tuple[int, int], int] = {}
    vas: dict[str, int] = {}
    lum = []
    numbers = []
    for f in paths:
        m = NAME.search(f.name)
        vas[m.group(2).upper() if m else "?"] = vas.get(m.group(2).upper() if m else "?", 0) + 1
        numbers.append(int(m.group(1)) if m else None)
        with Image.open(f) as im:
            sizes[im.size] = sizes.get(im.size, 0) + 1
            lum.append(np.asarray(im.convert("L"), dtype=np.int16))
    main = max(sizes, key=sizes.get) if sizes else None
    same = [(i, numbers[i], a) for i, a in enumerate(lum)
            if a.shape == (main[1], main[0])] if main else []
    blink, motion = [], []
    h = main[1] if main else 0
    y0, y1 = int(h * band[0]), int(h * band[1])
    triples = [(a, b, c) for a, b, c in zip(same, same[1:], same[2:])
               if a[1] is not None and b[1] == a[1] + 1 and c[1] == b[1] + 1
               and b[0] == a[0] + 1 and c[0] == b[0] + 1]
    for (_, _, a), (_, _, b), (_, _, c) in triples:
        a, b, c = a[y0:y1], b[y0:y1], c[y0:y1]
        bl = (np.abs(b - a) > thr) & (np.abs(b - c) > thr) & (np.abs(a - c) < thr // 2)
        blink.append(float(bl.mean()) * 100.0)
        motion.append(float((np.abs(b - a) > thr).mean()) * 100.0)
    # Block level (20x20 px means): fine repeating texture under camera motion fakes pixel blinks (wooden planks did), but a
    # shadow that pops in/out for a frame changes whole blocks. This is the measure to trust.
    def blocks(g, B=20):
        hh, ww = g.shape
        return g[: hh // B * B, : ww // B * B].astype(np.float32).reshape(hh // B, B, ww // B, B).mean((1, 3))
    bm = [blocks(g) for _, _, g in same]
    bblink = []
    block_by_index = {item[0]: block for item, block in zip(same, bm)}
    for a, b, c in triples:
        a_, b_, c_ = (block_by_index[item[0]] for item in (a, b, c))
        bblink.append(int(((np.abs(b_ - a_) > 10) & (np.abs(b_ - c_) > 10) & (np.abs(a_ - c_) < 4)).sum()))
    blink_s = sorted(blink)
    return {
        "pacing": pacing(paths),
        "frames": len(paths),
        "sizes": {f"{w}x{h_}": n for (w, h_), n in sizes.items()},
        "odd_size_frames": len(paths) - len(same),
        "va_counts": vas,
        "blink_pct_median": round(blink_s[len(blink_s) // 2], 4) if blink_s else None,
        "blink_pct_p95": round(blink_s[int(len(blink_s) * 0.95)], 4) if blink_s else None,
        "blink_pct_max": round(blink_s[-1], 4) if blink_s else None,
        # Legacy index is the start of the triple in the input list, not the blinking frame number.
        "worst_frames": [triples[i][0][0] for i in sorted(range(len(blink)), key=lambda i: -blink[i])[:5]],
        "worst_center_frame_numbers": [triples[i][1][1] for i in sorted(range(len(blink)), key=lambda i: -blink[i])[:5]],
        "block_blink_per_frame_median": sorted(bblink)[len(bblink) // 2] if bblink else None,
        "block_blink_per_frame_max": max(bblink) if bblink else None,
        "blocks_total": int(bm[0].size) if bm else None,
        "motion_pct_median": round(sorted(motion)[len(motion) // 2], 3) if motion else None,
    }


def pacing(paths: list[Path]) -> dict:
    """Frame pacing from the files' write times (each BMP is written when its frame is presented). Writing 1.2 MB adds a few ms
    of noise, so only judge gaps of tens of ms: a hitch is a gap well above the median, judder is a bimodal gap pattern."""
    t = [p.stat().st_mtime_ns / 1e6 for p in paths]
    gaps = sorted(b - a for a, b in zip(t, t[1:]))
    if len(gaps) < 4 or gaps[0] <= 0:
        return {}
    med = gaps[len(gaps) // 2]
    return {"fps": round(1000.0 / (sum(gaps) / len(gaps)), 1), "gap_ms_median": round(med, 1),
            "gap_ms_p95": round(gaps[int(len(gaps) * 0.95)], 1), "gap_ms_max": round(gaps[-1], 1),
            "hitches_over_2x_median": sum(1 for g in gaps if g > 2 * med),
            "uneven_over_1_5x_median": sum(1 for g in gaps if g > 1.5 * med)}


def render(r: dict) -> str:
    L = [f"{r['frames']} presented frames, sizes {r['sizes']}, presented targets {r['va_counts']}"]
    if r["odd_size_frames"]:
        L.append(f"  !! {r['odd_size_frames']} frame(s) of a different size: a small target (shadow map?) was presented")
    if r["blink_pct_median"] is not None:
        L.append(f"  blink (pixels that change and come back within 2 frames, lower 55% of the frame): "
                 f"median {r['blink_pct_median']}%  p95 {r['blink_pct_p95']}%  max {r['blink_pct_max']}%  "
                 f"(center frame numbers {r.get('worst_center_frame_numbers', [])})")
        L.append(f"  block blink (20x20 blocks, the measure to trust): median {r['block_blink_per_frame_median']}, "
                 f"max {r['block_blink_per_frame_max']} blocks per frame of {r['blocks_total']}")
        L.append(f"  camera/animation motion: median {r['motion_pct_median']}% of pixels change per frame")
    return "\n".join(L)
