"""The type `assemble` (combined-modelling.md D37, "A set's build"): parts' models stood where an assembly says,
as one model.  It is a set's build and its bake as a node: the meshes are a set's parts' checked or baked models,
the places assembly.json's, and the work is Blender's in the background (assemble.py beside the pipeline), each
part's paint and maps as they were.

A mesh is placed by a name: the part its wire comes from (the run tells what each input is wired from), or the
one "names" gives it, in the order wired, when it comes through another node.  A name with no place is refused.
"""
import json
import os
import subprocess
import sys

sys.path.insert(0, os.environ["MODELLING_TOOLS"])
import assembling  # noqa: E402
import nodekit  # noqa: E402
import project  # noqa: E402


def Main():
    asked = nodekit.Asked()
    meshes = asked.inputs["parts"]
    try:
        names, placed = assembling.Assembled(asked.Input("names"), asked.wired.get("parts", []), asked.inputs["places"],
                                          len(meshes))
    except ValueError as error:
        raise SystemExit(str(error))
    folder = os.path.dirname(os.path.abspath(asked.report))
    assembly, stats = os.path.join(folder, "places.json"), os.path.join(folder, "stats.json")
    with open(assembly, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps({"parts": placed}, indent=1) + "\n")
    if os.path.exists(stats):
        os.remove(stats)
    command = [project.Blender(os.getcwd()), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
               os.path.join(os.environ["MODELLING_TOOLS"], "assemble.py"), "--",
               "--assembly", assembly, "--out", asked.out["out"], "--stats", stats,
               "--size"] + [str(value) for value in asked.size]
    for name, mesh in zip(names, meshes):
        command += ["--part", name, mesh]
    sys.stdout.flush()
    done = subprocess.run(command)
    if done.returncode != 0 or not os.path.isfile(stats):
        raise SystemExit("Blender did not put the parts together (exit {0})".format(done.returncode))
    with open(stats, encoding="utf-8") as file:
        numbers = json.load(file)
    # The numbers a set's build tells: the run writes them as the build's, or the bake's (combine.Reported).
    nodekit.Report(asked, **{key: numbers[key] for key in ("tris", "ngons", "quads", "tri_faces", "min", "max",
                                                           "size", "parts")})


Main()
