#!/usr/bin/env python3
"""Pictures of the projects a photoreal.md milestone must leave as they were.

    photoreal-baseline.py OUT [NAME ...]
        For every project named (by directory name under the checkout's
        ghost-engine-workspace/projects; by default every pt-* and
        pr-* fixture and the copied debug projects), against this checkout's
        running editor: open it, trust its code if asked, size the window so
        the Game view's target is 1600x900, and write OUT/<name>.png — a
        traced scene's still picture at 64 samples from seed 1, a raster
        one's frame as it is — then go Home.

    photoreal-baseline.py compare BEFORE AFTER
        How every picture in AFTER differs from the one of the same name in
        BEFORE (pixels-debug.py diff, threshold 0).

A milestone whose scene contract or renderer changes takes BEFORE on the build
before it and AFTER on its own; "unchanged" is 0 pixels in every one.
"""
import json
import os
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib.util

spec = importlib.util.spec_from_file_location("measure", os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                                    "photoreal-measure.py"))
measure = importlib.util.module_from_spec(spec)
spec.loader.exec_module(measure)
PROJECTS = os.path.join(ROOT, "ghost-engine-workspace", "projects")
DEFAULTS = ["pt-white", "pt-room", "pt-lamp", "pt-texture", "pt-glass", "pt-mover", "pt-far",
            "pr-interior", "pr-blocks", "pr-table", "pr-night", "rotation-physics", "Commands test_2026-10-13_00-52-13",
            "a small wooden ta____2026-10-11_01-43-30", "a straight race t____2026-10-11_01-44-26"]


def shoot(out, names):
    os.makedirs(out, exist_ok=True)
    measure.TARGET = (1600, 900)
    for name in names or DEFAULTS:
        directory = os.path.join(PROJECTS, name)
        if not os.path.isdir(directory):
            print("no project", name)
            continue
        measure.open_scene(PROJECTS, name)
        time.sleep(1.0)
        target = measure.state()["game"]["render"]["target"]
        # A scene the tracer does not take refuses render_frames in 3 s.
        lighting = measure.command("render_frames", {"count": 64, "seed": 1}, 600)["ok"]
        path = measure.capture(os.path.join(out, "capture"))
        os.replace(path, os.path.join(out, name + ".png"))
        print("%-45s %s %dx%d" % (name, "traced" if lighting else "raster", target["width"], target["height"]),
              flush=True)
        measure.command("go_home")
    return 0


def compare(before, after):
    worst = 0
    for name in sorted(os.listdir(after)):
        if not name.endswith(".png") or not os.path.exists(os.path.join(before, name)):
            continue
        result = measure.pixels.diff_images(measure.pixels.load_image(os.path.join(before, name)),
                                            measure.pixels.load_image(os.path.join(after, name)), 0)
        worst = max(worst, result["differing"])
        print("%-45s %8d px differ, largest %d" % (name, result["differing"], result["largest"]))
    return 0 if worst == 0 else 1


if __name__ == "__main__":
    if len(sys.argv) >= 4 and sys.argv[1] == "compare":
        sys.exit(compare(sys.argv[2], sys.argv[3]))
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(shoot(sys.argv[1], sys.argv[2:]))
