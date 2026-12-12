"""The type `measure` (combined-modelling.md D5, D14): a mesh's outlines against the object's overall sheet, in
millimetres, as the measure step measures the build (measure.py), usable anywhere in a graph: any mesh on the
way to the model can be measured, and what it answers wired on.

Its values: each view's mean and worst band in millimetres, and the problems, each a sentence; its picture, each
view with the mesh's outline on it.
"""
import os
import sys

sys.path.insert(0, os.environ["MODELLING_TOOLS"])
import measure  # noqa: E402
import nodekit  # noqa: E402

asked = nodekit.Asked()
summary = measure.Measure(asked.inputs["mesh"], asked.inputs["sheet"], asked.size, asked.inputs["tolerance_mm"],
                          asked.inputs["ground_mm"], out=asked.out["overlay"], solid=asked.inputs["solid"],
                          hole_differs=asked.Input("hole_differs"))
views = {view: {"mean_mm": numbers["mean_mm"],
                "worst_band_mm": max([band["mean_mm"] for band in numbers["bands"]] or [0.0])}
         for view, numbers in summary["views"].items()}
nodekit.WriteValues(asked.out["out"], {"views": views, "problems": summary["problems"]})
nodekit.Report(asked, problems=len(summary["problems"]),
               worst_mm=max([found["worst_band_mm"] for found in views.values()] or [0.0]))
