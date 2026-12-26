"""The pipeline's rules without Blender or drawings (modelling-pipeline.md):
python -I ghost-engine-source/tools/modelling/test_pipeline.py"""
import json
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from core import MAKES, Object, PipelineError, STEP_NAMES, STEPS  # noqa: E402


def Write(root, relative, text="x"):
    path = os.path.join(root, *relative.split("/"))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as file:
        file.write(text)


class FakeTools:
    """Runners that write a step's outputs as the real ones would, with numbers chosen by the test."""

    def __init__(self, numbers=None):
        self.numbers = numbers or {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0}
        self.calls = []

    def Writer(self, step, keys):
        def Run(thing, **options):
            self.calls.append(step)
            for key in keys:
                Write(thing.root, thing.FileOf(key), "{0} run {1}".format(step, len(self.calls)))
            return dict(self.numbers) if step in ("build", "assemble", "prepare") else {}
        return Run

    def Brief(self, thing, **options):
        return {"unanswered": []}

    def Ideas(self, thing, count=None, **options):
        # As runners.Ideas: numbered after those drawn before, then the gallery laid again.
        self.calls.append("look")
        start = len(thing.Ideas()) + 1
        for number in range(start, start + int(count or 2)):
            Write(thing.root, thing.FileOf("ideas_folder") + "/idea-{0:02d}.jpg".format(number), "idea {0}".format(number))
        Write(thing.root, thing.FileOf("ideas"), "gallery of " + ", ".join(thing.Ideas()))
        return {"ideas": len(thing.Ideas())}

    def Views(self, thing, **options):
        # As runners.Views: the look kept beside them.
        with open(thing.PathOf("look"), "rb") as look:
            kept = look.read()
        answer = self.Writer("views", ["sheet_full", "sheet"])(thing, **options)
        Write(thing.root, thing.FileOf("views") + "/original.jpg", "")
        with open(os.path.join(thing.PathOf("views"), "original.jpg"), "wb") as original:
            original.write(kept)
        return answer

    def Runners(self):
        return {
            "brief": self.Brief,
            "look": self.Ideas,
            "views": self.Views,
            "build": self.Writer("build", ["build_stats", "build_model"]),
            "assemble": self.Writer("assemble", ["build_stats", "build_model"]),
            "prepare": self.Writer("prepare", ["game_stats", "game_model"]),
            "place": lambda thing, **options: {} if thing.IsSet() else self.Writer("place", ["asset"])(thing),
        }


def ReadJson(path):
    with open(path, encoding="utf-8") as file:
        return json.load(file)


def WriteJson(path, data):
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(data, indent=1))


def Said(by="user", date="2026-12-20", **more):
    return dict({"by": by, "date": date}, **more)


def Passed(root, thing, keys, runs=1, **said):
    """A step's state as an older object.json has it: passed on the files named, as they are now."""
    prints = {}
    for name, key in keys.items():
        prints[name] = thing.HashOf(os.path.join(root, *key.split("/")))
    return {"status": "passed", "runs": runs, "why": "", "fingerprint": prints,
            "passed": Said(**said)}


class PipelineTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        self.thing = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        self.tools = FakeTools()
        self.runners = self.tools.Runners()
        for key in ("ideas_prompt", "sheet_prompt", "script", "measures", "kit", "kit_helpers"):
            Write(self.root, self.thing.FileOf(key))

    def tearDown(self):
        self.folder.cleanup()

    def Condition(self, step):
        return Object.Load("crate", self.root).Condition(step)[0]

    def ThroughLook(self):
        self.thing.Run("design", self.runners)
        self.thing.Run("design", self.runners, spend=True)
        self.thing.Approve("design", "ikincisi", choice="idea-02")

    def ThroughViews(self):
        self.ThroughLook()
        self.thing.Run("model", self.runners, spend=True)

    def ThroughModel(self):
        self.ThroughViews()
        self.thing.Run("model", self.runners)
        self.thing.Approve("model", "olur")

    def test_the_users_word_is_asked_three_times(self):
        summary = Object.Load("crate", self.root).Summary()
        self.assertEqual([(row["step"], row["gate"]) for row in summary["steps"]],
                         [("design", "user"), ("model", "user"), ("place", "user")])
        self.assertTrue(all(row["condition"] == "pending" for row in summary["steps"]))
        self.assertEqual(summary["next"], "design")
        # No step before the one ahead of it has passed, whatever is allowed.
        for spend in (False, True):
            with self.assertRaises(PipelineError):
                self.thing.Run("model", self.runners, spend=spend)
        with self.assertRaises(PipelineError):
            self.thing.Approve("model", "onay")
        self.assertEqual(self.tools.calls, [])

    def test_a_design_is_its_brief_and_then_the_users_pick(self):
        import runners
        with open(self.thing.PathOf("brief"), encoding="utf-8") as file:
            text = file.read()
        self.thing.Run("design", runners.RUNNERS)
        condition, why = Object.Load("crate", self.root).Condition("design")
        self.assertEqual(condition, "failed")
        self.assertIn("What to avoid", why)
        with self.assertRaises(PipelineError):
            Object.Load("crate", self.root).Run("design", self.runners, spend=True)     # no idea of a brief not written
        lines = [line if line.startswith("#") or not line.strip() else "Answered." for line in text.split("\n")]
        Write(self.root, self.thing.FileOf("brief"), "\n".join(lines))
        self.thing = Object.Load("crate", self.root)
        self.thing.Run("design", runners.RUNNERS)                    # which costs nothing: its ideas are drawn when allowed
        self.assertEqual(self.tools.calls, [])
        self.thing.Run("design", self.runners, spend=True)
        for words, choice in (("güzel", None), ("güzel", "idea-07"), ("  ", "idea-02")):   # no pick, not drawn, no words
            with self.assertRaises(PipelineError):
                self.thing.Approve("design", words, choice=choice)
        self.thing.Approve("design", "ikincisi", date="2026-12-03", choice="idea-02")
        self.assertEqual(Object.Load("crate", self.root).StateOf("design")["passed"],
                         {"by": "user", "date": "2026-12-03", "words": "ikincisi", "choice": "idea-02"})
        with open(self.thing.PathOf("look"), encoding="utf-8") as file:
            self.assertEqual(file.read(), "idea 2")
        # The picked idea drawn again is another picture.
        Write(self.root, self.thing.FileOf("ideas_folder") + "/idea-02.jpg", "idea 2, drawn again")
        self.assertEqual(self.Condition("design"), "stale")

    def test_a_changed_file_makes_what_follows_it_stale(self):
        self.ThroughModel()
        Write(self.root, self.thing.FileOf("script"), "the script, mended")
        self.assertEqual((self.Condition("design"), self.Condition("model")), ("passed", "stale"))
        self.assertEqual({make: self.thing.MadeNow(make)[0] for make in self.thing.Makes("model")},
                         {"views": "passed", "build": "stale", "prepare": "stale"})
        self.thing.Run("model", self.runners)
        self.thing.Approve("model", "olur")
        # A draft that is not in this worktree (git keeps none) has not changed: it is told to be copied.
        os.remove(self.thing.PathOf("sheet_full"))
        condition, why = Object.Load("crate", self.root).Condition("model")
        self.assertEqual(condition, "absent")
        self.assertIn("drafts/crate", why)

    def test_a_character_is_placed_as_it_was_rigged_of_its_model(self):
        # Any object may be rigged once the model the game draws is there: prepare takes in what the rig wrote.
        self.assertEqual(self.thing.Makes("model"), ["views", "build", "prepare"])
        self.assertEqual(self.thing.MadeOf("prepare")[1], ["game_stats", "game_model"])
        self.assertEqual(self.thing.InputsOf(STEPS[STEP_NAMES.index("place")]), ["game_model"])
        self.ThroughModel()
        self.thing.data["files"]["rigged"] = "{drafts}/skeleton.glb"
        self.assertEqual((self.thing.IsRigged(), self.thing.FileOf("rigged")), (True, "modelling/drafts/crate/skeleton.glb"))
        self.assertIn("its rigged model, modelling/drafts/crate/skeleton.glb, is not taken in yet",
                      self.thing.MadeNow("prepare")[1])
        del self.thing.data["files"]["rigged"]
        self.assertEqual(self.thing.MadeNow("prepare")[0], "passed")
        self.thing.data["character"] = {"animated": "art/crate/animated.glb"}
        self.assertEqual(self.thing.InputsOf(STEPS[STEP_NAMES.index("place")]), ["game_model", "rigged"])
        with self.assertRaises(PipelineError) as refused:
            self.thing.Run("model", self.runners)
        self.assertIn("its rigged model, art/crate/animated.glb, is not there", str(refused.exception))
        Write(self.root, "art/crate/animated.glb", "rigged")
        # Taken in, and nothing is made again: the rig is of the model that stands.
        self.tools.calls.clear()
        self.thing.Run("model", self.runners)
        self.assertEqual(self.tools.calls, [])
        self.assertEqual(self.thing.StateOf("model")["numbers"]["game"]["tris"], 900)
        self.thing.Approve("model", "olur")
        self.thing.Run("place", self.runners)
        self.thing.Approve("place", "olur")
        self.assertEqual(self.Condition("place"), "passed")
        # Rigged anew, it is passed and placed again.
        Write(self.root, "art/crate/animated.glb", "rigged again")
        self.assertEqual((self.Condition("model"), self.Condition("place")), ("stale", "stale"))
        self.thing.Run("model", self.runners)
        self.assertEqual((self.Condition("model"), self.tools.calls[-1]), ("pending", "place"))
        self.thing.Approve("model", "olur")
        # Its model made anew, the rig is the earlier one's: said so, and taken in as it is only by a run of its own.
        Write(self.root, self.thing.FileOf("script"), "the script, mended")
        self.thing.Run("model", self.runners)
        self.assertEqual(self.tools.calls[-2:], ["build", "prepare"])
        with self.assertRaises(PipelineError) as refused:
            self.thing.Approve("model", "olur")
        self.assertIn("is not taken in yet", str(refused.exception))
        self.thing.Run("model", self.runners)
        self.thing.Approve("model", "olur")

    def test_a_run_makes_what_does_not_stand_in_order(self):
        self.ThroughLook()
        self.assertEqual(self.thing.Condition("model"), ("pending", "its views are pending: not made yet"))
        with self.assertRaises(PipelineError) as refused:
            self.thing.Run("model", self.runners)
        self.assertIn("run crate model --spend", str(refused.exception))
        self.thing.Run("model", self.runners, spend=True)                     # what is drawn, and it alone
        self.assertEqual(self.thing.Condition("model"), ("pending", "its build is pending: not made yet"))
        with self.assertRaises(PipelineError) as refused:
            self.thing.Approve("model", "olur")
        self.assertIn("its build is pending", str(refused.exception))
        self.assertFalse(self.thing.Summary()["steps"][1]["made"])
        # A build that writes no model fails the step.
        self.thing.Run("model", dict(self.runners, build=lambda thing, **options: Write(
            thing.root, thing.FileOf("build_stats"), "{}")))
        self.assertEqual(self.thing.Condition("model")[0], "failed")
        self.assertIn("its build wrote no", self.thing.Condition("model")[1])
        self.thing.Run("model", self.runners)
        self.assertEqual(self.tools.calls[-3:], ["views", "build", "prepare"])
        self.assertEqual(self.thing.Condition("model"), ("pending", "run 4 waits for the user's words"))
        self.assertTrue(self.thing.Summary()["steps"][1]["made"])
        # Another number of triangles asked for in the game: the full model stands, the game's is made again.
        self.thing.data["budget"] = 500
        self.assertIn("its prepare is stale: changed since it passed: its budget", self.thing.Unmade(["build", "prepare"]))
        self.tools.calls.clear()
        self.thing.Run("model", self.runners)
        self.assertEqual(self.tools.calls, ["prepare"])
        # All of it stands: asked again, all of it is made again.
        self.thing.Run("model", self.runners)
        self.assertEqual(self.tools.calls, ["prepare", "build", "prepare"])
        # Its views drawn again, both are of others.
        self.thing.Run("model", self.runners, spend=True)
        self.assertIn("its build is stale: changed since", self.thing.Condition("model")[1])
        self.thing.Run("model", self.runners)
        self.thing.Approve("model", "olur")
        self.assertEqual(self.Condition("model"), "passed")

    # ---- object.json as the steps before wrote it (format 1)
    def Older(self):
        """The crate's record as format 1 kept it, through its place."""
        self.ThroughModel()
        files = {key: self.thing.FileOf(key) for key in (
            "brief", "ideas_prompt", "ideas", "look", "sheet_prompt", "sheet_full", "sheet", "script", "kit",
            "kit_helpers", "measures", "build_stats", "build_model", "game_stats", "game_model",
            "asset")}
        Write(self.root, self.thing.FileOf("breakdown"), "the parts")
        for key in ("game_stats", "game_model", "asset"):
            Write(self.root, files[key], key)
        for name, key in (("check_model", "modelling/drafts/crate/check/prop-crate.glb"),
                          ("review", "modelling/crate/review.jpg"), ("optimize_review", "modelling/crate/optimize.jpg"),
                          ("breakdown", self.thing.FileOf("breakdown"))):
            Write(self.root, key, name)
            files[name] = key

        def Files(*names):
            return {name: files[{"build_model": "build_model", "bake_stats": "build_stats",
                                 "optimize_model": "game_model", "optimize_stats": "game_stats"}.get(name, name)] for name in names}

        def Step(*names, **said):
            return Passed(self.root, self.thing, Files(*names), **said)

        data = ReadJson(self.path)
        look = Step("look", by="numbers")
        look["fingerprint"]["choice:idea-02"] = self.thing.HashOf(self.thing.PathOfKey("choice:idea-02"))
        ideas = Step("brief", "ideas_prompt", "ideas", words="ikincisi", choice="idea-02")
        ideas["fingerprint"]["choice:idea-02"] = look["fingerprint"]["choice:idea-02"]
        build = Step("breakdown", "script", "kit", "kit_helpers", "check_model", by="numbers")
        bake = Step("check_model", "script", "kit", "kit_helpers", "bake_stats", "build_model", by="numbers")
        for step in (build, bake):
            step["numbers"] = {"tris": 250000, "ngons": 0}
        data["steps"] = {
            "brief": Step("brief", words="onay"), "ideas": ideas, "look": look,
            "split": Passed(self.root, self.thing, {}, words="tek", choice="one"),
            "sheet": Step("look", "sheet_prompt", "sheet_full", "sheet", words="onay"),
            "closeups": Step("sheet_full", words="onay"), "breakdown": Step("sheet", "breakdown", words="onay"),
            "build": build, "bake": bake, "review": Step("sheet", "build_model", "review", words="olur"),
            "match": Passed(self.root, self.thing, {}, by="alone"),
            "optimize": Step("build_model", "script", "kit", "kit_helpers", "optimize_stats", "optimize_model",
                             "optimize_review", words="iyi"),
            "place": Step("optimize_model", "asset", words="yerleştir")}
        data["steps"]["optimize"]["numbers"] = {"tris": 990, "ngons": 0}
        data["format"] = 1
        data["log"] = [{"time": "2026-12-20T10:00:00", "step": step, "event": "passed"} for step in data["steps"]]
        WriteJson(self.path, data)

    def test_an_older_objects_steps_are_carried_over_as_passed_as_they_were(self):
        self.Older()
        thing = Object.Load("crate", self.root)
        summary = thing.Summary()
        self.assertEqual({row["step"]: row["condition"] for row in summary["steps"]},
                         dict.fromkeys(thing.Steps(), "passed"))
        self.assertIsNone(summary["next"])
        self.assertEqual((thing.Chosen(), thing.StateOf("design")["passed"]["words"]), ("idea-02", "ikincisi"))
        self.assertEqual(thing.StateOf("model")["numbers"]["tris"], 250000)
        self.assertEqual({entry["step"] for entry in thing.data["log"]}, set(STEP_NAMES))
        thing.Save()
        data = ReadJson(self.path)
        self.assertEqual((data["format"], sorted(data["steps"])), (4, sorted(STEP_NAMES)))
        self.assertEqual(Object.Load("crate", self.root).Summary(), summary)
        # Its look drawn again turns it stale as any other's, and so what follows.
        Write(self.root, thing.FileOf("look"), "another")
        self.assertEqual((self.Condition("design"), self.Condition("place")), ("stale", "stale"))

    def test_a_record_of_steps_since_gathered_is_read_as_the_step_they_are_in(self):
        # Format 2 kept each make as a step of its own: passed as long as each was, else as the first that was not.
        self.ThroughModel()
        data = ReadJson(self.path)
        model = data["steps"].pop("model")
        # The model beside its look was a step of its own, passed by the user: its word is the model's.
        model["made"]["review"] = {"build_model": model["made"]["build"]["build_model"], "review": "nothing makes it now"}
        del model["made"]["prepare"]["budget"]                          # which no record kept then
        three = {make: {"status": "passed", "runs": 2, "why": "", "fingerprint": model["made"][make],
                        "passed": {"by": "user" if make == "review" else "numbers", "date": "2026-12-26"}}
                 for make in ("views", "build", "review", "prepare")}
        three["views"]["numbers"], three["build"]["numbers"] = {"layout": "x"}, {"tris": 900, "ngons": 0}
        three["review"]["numbers"] = {"angles": [[20.0, 10.0]]}
        three["review"]["passed"]["words"] = "olur"
        three["game"] = dict(three.pop("prepare"), numbers={"tris": 800, "ngons": 0})
        three["game"]["passed"] = {"by": "check", "date": "2026-12-26", "words": "as drawn"}
        design = data["steps"].pop("design")
        three["brief"] = dict(Passed(self.root, self.thing, {"brief": self.thing.FileOf("brief")}, by="numbers"))
        three["look"] = dict(design, runs=1, fingerprint=dict(design["made"]["look"], **{
            key: design["fingerprint"][key] for key in ("look", "choice:idea-02")}))
        three["look"].pop("made")
        data["steps"].update(three)
        data["format"] = 2
        WriteJson(self.path, data)
        state = Object.Load("crate", self.root).StateOf("model")
        self.assertEqual((self.Condition("model"), state["runs"], state["passed"]["words"]), ("passed", 8, "olur"))
        self.assertEqual(state["numbers"], {"tris": 900, "ngons": 0, "sheet": {"layout": "x"},
                                            "game": {"tris": 800, "ngons": 0}})
        self.assertNotIn("review", state["made"])
        chosen = Object.Load("crate", self.root)
        self.assertEqual((self.Condition("design"), chosen.Chosen(), chosen.StateOf("design")["runs"]), ("passed", "idea-02", 2))
        three["review"].update(status="rejected", why="daha sade", notes=[{"note": "daha sade", "open": True}])
        WriteJson(self.path, data)
        thing = Object.Load("crate", self.root)
        # Sent back with a note, a state of its own then: it is to be made again, and the note stays in the record.
        self.assertEqual((thing.Condition("model"), len(thing.StateOf("model")["notes"])), (("pending", "daha sade"), 1))
        self.assertIsNone(thing.Unmade(["views", "build"]))           # what stood of it stands: nothing is drawn again
        thing.Run("model", self.runners)
        thing.Approve("model", "olur")
        self.assertEqual(self.Condition("model"), "passed")

class SetTests(unittest.TestCase):
    """A set and its parts (G82 k): one look, several models, each part's look a cut of the set's."""

    def setUp(self):
        from PIL import Image
        import runners
        self.runners = dict(runners.RUNNERS, brief=FakeTools().Brief)
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        whole = Object.Create("yard", "the yard", "yard", "prop-yard", (16.0, 7.5, 9.0), 40000, root=self.root)
        Write(self.root, whole.FileOf("brief"), "the yard's brief")
        Write(self.root, whole.FileOf("ideas_prompt"), "the yard's ideas")
        whole.Run("design", self.runners)
        # Two halves of another colour, so a cut shows which half it took.
        picture = Image.new("RGB", (200, 100), (200, 120, 60))
        picture.paste((40, 60, 200), (100, 0, 200, 100))
        path = os.path.join(whole.PathOf("ideas_folder"), "idea-01.jpg")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        picture.save(path)
        Write(self.root, whole.FileOf("ideas"), "gallery")
        whole.Approve("design", "", via="panel", choice="idea-01")

    def tearDown(self):
        self.folder.cleanup()

    def Part(self, cut=(100, 0, 200, 100)):
        return Object.CreatePart("yard", "yard_shed", "the yard's shed", cut, (3.0, 2.0, 2.5), 4000, root=self.root)

    def test_the_objects_map_keeps_its_boxes_places(self):
        # The Modelling node's map of its objects: a box an object, a set's parts on the set's own map of them, + New
        # and Assets; its places in objects-map.json beside the objects, told with the list.
        import contextlib
        import io
        import pipeline
        import spaces
        self.Part()
        where = spaces.Spaces(self.root)
        self.assertEqual(sorted(spaces.ObjectsMapNames(where)), ["assets", "new", "yard", "yard_shed"])
        moved = spaces.MoveOnObjectsMap(where, name="yard", at=[48, 16])
        self.assertEqual(moved, {"map": "modelling/objects/objects-map.json", "moved": ["yard"],
                                 "at": {"yard": [48.0, 16.0]}})
        with self.assertRaises(PipelineError):
            spaces.MoveOnObjectsMap(where, name="yard_barn", at=[0, 0])
        with self.assertRaises(PipelineError):
            spaces.MoveOnObjectsMap(where, places={"assets": [0, 0], "nothing": [16, 16]})
        self.assertEqual(spaces.ReadObjectsMap(self.root), {"yard": [48.0, 16.0]})

        def Answer(*arguments):
            printed = io.StringIO()
            with contextlib.redirect_stdout(printed):
                pipeline.Main(["--project", self.root] + list(arguments))
            return json.loads(printed.getvalue())

        self.assertEqual(Answer("objects-map", "--places", '{"assets": [400, 32], "new": [0, 160]}', "--json")["at"],
                         {"yard": [48.0, 16.0], "new": [0.0, 160.0], "assets": [400.0, 32.0]})
        self.assertEqual(Answer("list", "--json")["map"], {"yard": [48.0, 16.0], "new": [0.0, 160.0],
                                                           "assets": [400.0, 32.0]})
        self.assertEqual(Answer("objects-map", "--id", "new", "--auto", "--json")["moved"], ["new"])
        # A set's parts stand on the set's own map of them, and each map is tidied alone.
        Answer("objects-map", "--id", "yard_shed", "--at", "22", "44", "--json")
        self.assertEqual(Answer("objects-map", "--auto", "--json"),
                         {"moved": ["assets", "yard"], "at": {"yard_shed": [22.0, 44.0]},
                          "map": "modelling/objects/objects-map.json"})
        self.assertEqual(Answer("objects-map", "--auto", "--of", "yard", "--json")["moved"], ["yard_shed"])
        self.assertFalse(os.path.exists(spaces.ObjectsMapPath(self.root)))
        self.assertEqual(Answer("list", "--json")["map"], {})

    def test_a_part_is_cut_from_the_sets_look(self):
        from PIL import Image
        self.Part()
        part = Object.Load("yard_shed", self.root)
        summary = part.Summary()
        self.assertEqual((summary["parent"], summary["cut"], summary["next"]), ("yard", [100, 0, 200, 100], "design"))
        self.assertEqual([(row["step"], row["gate"]) for row in summary["steps"]],
                         [("design", "numbers"), ("model", "numbers"), ("place", "numbers")])
        self.assertEqual(part.FileOf("brief"), Object.Load("yard", self.root).FileOf("brief"))
        self.assertEqual(Object.Load("yard", self.root).Summary()["parts"], ["yard_shed"])
        part.Run("design", self.runners)                         # a part's look is a cut, for nothing
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Condition("design")[0], "passed")
        with self.assertRaises(PipelineError):
            part.Run("design", self.runners, spend=True)
        part = Object.Load("yard_shed", self.root)
        cut = Image.open(part.PathOf("look"))
        self.assertEqual(cut.size, (100, 100))
        self.assertGreater(cut.getpixel((50, 50))[2], 150)       # the blue half
        self.assertEqual(part.Summary()["next"], "model")
        # Cut elsewhere, or of another picture, it is cut again.
        part.data["cut"] = [0, 0, 100, 100]
        part.Save()
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("design")[0], "stale")
        Object.Load("yard_shed", self.root).Run("design", self.runners)
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("design")[0], "passed")
        Image.new("RGB", (200, 100), (0, 0, 0)).save(Object.Load("yard", self.root).PathOf("look"))
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("design")[0], "stale")

    def test_views_are_drawn_of_what_is_built_once_its_parts_are_known(self):
        tools = FakeTools()
        # One part, itself: its own views are drawn, and it is built from them.
        whole = Object.Load("yard", self.root)
        self.assertEqual((whole.IsDrawn("views"), whole.Makes("model")[:2]), (True, ["views", "build"]))
        # Of several, each part's own are.
        self.Part()
        whole = Object.Load("yard", self.root)
        self.assertNotIn("views", whole.Makes("model"))
        with self.assertRaises(PipelineError) as refused:
            whole.Run("model", tools.Runners(), spend=True)
        self.assertIn("yard's model draws nothing", str(refused.exception))
        self.Drawn("yard_shed", tools)
        Object.Load("yard_shed", self.root).Run("model", tools.Runners())
        Object.Load("yard", self.root).Run("model", tools.Runners())
        self.assertEqual(tools.calls, ["views", "build", "assemble", "prepare"])
        # The look it is made to is shown beside the model the user passes.
        import spaces
        whole = Object.Load("yard", self.root)
        files = {file["key"]: file for file in spaces.Detail(whole)["steps"][1]["files"]}
        self.assertEqual((files["original"]["path"], files["original"]["exists"], files["original"]["role"]),
                         (whole.FileOf("look"), True, "input"))
        whole.Approve("model", "olur")
        # One passed on views drawn of it before it had parts stands on them, until it is made again.
        whole = Object.Load("yard", self.root)
        tools.Views(whole)
        state = whole.StateOf("model")
        state["made"]["views"] = {}
        whole.Pass("model", by="user", words="olur")
        whole = Object.Load("yard", self.root)
        self.assertEqual((whole.Condition("model")[0], whole.Makes("model")[0]), ("passed", "views"))
        Write(self.root, Object.Load("yard_shed", self.root).FileOf("script"), "mended")
        Object.Load("yard_shed", self.root).Run("model", tools.Runners())
        Object.Load("yard", self.root).Run("model", tools.Runners())
        whole = Object.Load("yard", self.root)
        self.assertEqual((whole.Condition("model")[0], whole.Makes("model")), ("pending", ["assemble", "prepare"]))
        whole.Approve("model", "yine olur")
        self.assertEqual(Object.Load("yard", self.root).Condition("model")[0], "passed")

    def Older(self, name):
        """A part of the yard as it is made, its set's look a picture no longer."""
        path = Object.Load("yard", self.root).PathOf("look")
        from PIL import Image
        Image.new("RGB", (200, 100), (9, 9, 9)).save(path)
        whole = Object.Load("yard", self.root)
        whole.data["steps"]["design"]["fingerprint"]["look"] = whole.HashOf(path)
        whole.Save()
        self.Part()
        return Object.Load(name, self.root)

    def Through(self, name, last, tools, first="views"):
        """Walk an object's steps from first to last, all by the fake tools: a run for what is drawn of a step, one for
        the rest and one more for a rig; approved at the step's end where it is the user's."""
        whole = Object.Load(name, self.root)
        steps = [make for step in whole.Steps() for make in whole.Makes(step) or [step]]
        for step in steps[steps.index(first):steps.index(last) + 1]:
            thing = Object.Load(name, self.root)
            for key in ("sheet_prompt", "script", "measures", "kit", "kit_helpers"):
                if not os.path.exists(thing.PathOf(key)):
                    Write(self.root, thing.FileOf(key), "{}")
            if step in MAKES:
                make, step = step, MAKES[step].step
                is_last = make == whole.Makes(step)[-1]
                if thing.IsDrawn(make) or make == last or is_last:
                    thing.Run(step, tools.Runners(), spend=thing.IsDrawn(make))
                if not is_last:
                    continue
                if thing.IsRigged():
                    thing.Run(step, tools.Runners())
            else:
                thing.Run(step, tools.Runners())
            thing = Object.Load(name, self.root)
            if thing.Condition(step)[0] != "passed":
                thing.Approve(step, "onay")

    def Drawn(self, name, tools):
        """A part's look cut, its views drawn and its build script written: what its modelling asks before it."""
        thing = Object.Load(name, self.root)
        for key in ("sheet_prompt", "script", "measures", "kit", "kit_helpers"):
            if not os.path.exists(thing.PathOf(key)):
                Write(self.root, thing.FileOf(key), "{}")
        if thing.Condition("design")[0] != "passed":
            thing.Run("design", self.runners)
        Object.Load(name, self.root).Run("model", tools.Runners(), spend=True)

    def test_a_models_modelling_is_the_same_shape_again_for_each_of_its_parts(self):
        tools = FakeTools()
        self.Part()
        self.Drawn("yard_shed", tools)
        # The shed is of two parts itself, cut from its own look: a door, and its walls, which stand twice.
        for name, cut in (("yard_shed_door", (0, 0, 40, 100)), ("yard_shed_wall", (40, 0, 100, 100))):
            Object.CreatePart("yard_shed", name, name, cut, (1.0, 0.1, 2.0), root=self.root)
            self.Drawn(name, tools)
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual((shed.IsSet(), shed.Makes("model"), shed.Gate("model"), shed.Top().name),
                         (True, ["assemble", "prepare"], "numbers", "yard"))
        shed.PlacePart("yard_shed_wall", (0.0, 1.0, 0.0))
        shed.PlacePart("yard_shed_wall", (0.0, -1.0, 0.0), 180, again=True)
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 0.0, 0.5), 90)
        # Each is modelled by its own run, from the innermost: the shed's parts, the shed of them, then the yard, whose
        # run prepares them all.
        tools.calls.clear()
        for name in ("yard_shed_door", "yard_shed_wall"):
            Object.Load(name, self.root).Run("model", tools.Runners())
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard", self.root).Run("model", tools.Runners())
        self.assertIn("once its parts are modelled: yard_shed is not", str(refused.exception))
        Object.Load("yard_shed", self.root).Run("model", tools.Runners())
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard_shed_door", self.root).Run("model", tools.Runners())
        self.assertIn("its set, yard, is put together first (run yard model)", str(refused.exception))
        whole = Object.Load("yard", self.root)
        whole.Run("model", tools.Runners())
        self.assertEqual(tools.calls, ["build", "build", "assemble", "assemble", "prepare", "prepare"])
        self.assertEqual([Object.Load(name, self.root).Condition("model")[0]
                          for name in ("yard_shed_door", "yard_shed_wall", "yard_shed", "yard")],
                         ["passed", "passed", "passed", "pending"])
        self.assertEqual(whole.StateOf("model")["numbers"]["game"]["tris"], 2700)
        # Its models stand in the yard as they stand in the shed, moved as that is.
        self.assertEqual(whole.Stood(), {
            "yard_shed_door": {"at": [4.0, 0.0, 0.5], "turn": 90.0},
            "yard_shed_wall": [{"at": [3.0, 0.0, 0.5], "turn": 90.0}, {"at": [5.0, 0.0, 0.5], "turn": -90.0}]})
        self.assertEqual(whole.Summary()["assembly"], whole.Stood())
        self.assertEqual(whole.InputsOf(STEPS[STEP_NAMES.index("place")]),
                         ["assembly", "part:yard_shed:assembly", "part:yard_shed_door:asset", "part:yard_shed_wall:asset"])
        whole.Approve("model", "olur")
        # A set goes into the game as those, each at its places, and has no model of its own there.
        import runners
        self.assertEqual({key: value for key, value in runners.Place(whole).items() if key != "parts"},
                         {"models": 2, "objects": 3})
        for name in ("yard_shed_door", "yard_shed_wall", "yard_shed", "yard"):
            self.Through(name, "place", tools, first="place")
        self.assertIsNone(Object.Load("yard", self.root).Summary()["next"])
        # A part's part mended: that alone is built again, and what stands on it put together.
        Write(self.root, Object.Load("yard_shed_door", self.root).FileOf("script"), "mended")
        self.assertEqual(Object.Load("yard", self.root).MadeNow("assemble"), ("stale", "modelled again first: yard_shed"))
        for name in ("yard_shed_door", "yard_shed", "yard"):
            Object.Load(name, self.root).Run("model", tools.Runners())
        self.assertEqual(tools.calls[-4:], ["build", "assemble", "assemble", "prepare"])

    def test_a_vehicle_set_is_placed_of_its_parts_gathered_into_the_rigs_pieces(self):
        # Sands' Dune Brush (D266): a vehicle made of parts is placed of each part's game model where the assembly
        # stands it, gathered into the rig's body, nozzle, steering, glass and wheel by the rig's "pieces".
        import runners
        self.Part()
        Object.CreatePart("yard", "yard_gate", "the yard's gate", (0, 0, 100, 100), (2.0, 0.2, 2.0), 1000, root=self.root)
        whole = Object.Load("yard", self.root)
        whole.data["kind"] = "vehicle"
        whole.PlacePart("yard_shed", (0.0, 1.0, 0.5))
        whole.PlacePart("yard_gate", (0.6, 0.0, 0.3), -90)
        whole.PlacePart("yard_gate", (-0.6, 0.0, 0.3), 90, again=True)
        whole = Object.Load("yard", self.root)
        whole.data["kind"] = "vehicle"
        self.assertIn("part:yard_gate:game_model", whole.InputsOf(STEPS[STEP_NAMES.index("place")]))
        whole.data["rig"] = {"model": "yard", "pieces": {
            "body": ["yard_shed"], "nozzle": "yard_shed/broom", "steering": "yard_shed/steering",
            "wheel": "yard_gate#2"}}
        pieces = runners.VehiclePieces(whole)
        self.assertEqual(sorted(pieces), ["body", "nozzle", "steering", "wheel"])
        self.assertEqual(pieces["nozzle"][0]["objects"], ["broom"])
        self.assertIsNone(pieces["body"][0]["objects"])
        self.assertEqual(pieces["body"][0]["model"], whole.PathOf("part:yard_shed:game_model"))
        # The wheel is the gate's second place: at x -0.6, turned 90 degrees about up.
        self.assertEqual(len(pieces["wheel"]), 1)
        self.assertAlmostEqual(pieces["wheel"][0]["matrix"][0][3], -0.6)
        self.assertAlmostEqual(pieces["wheel"][0]["matrix"][1][0], 1.0)
        for wrong, said in (({"body": ["yard_shed"], "nozzle": "yard_shed", "steering": "yard_shed"}, "no wheel"),
                            (dict(body="yard_shed", nozzle="yard_shed", steering="yard_shed", wheel="yard_gate#3"),
                             "#3 is none"),
                            (dict(body="crate", nozzle="yard_shed", steering="yard_shed", wheel="yard_gate"),
                             "no part of yard"),
                            (dict(body="yard_shed", nozzle="yard_shed", steering="yard_shed", wheel="yard_gate",
                                  roof="yard_shed"), "not roof")):
            whole.data["rig"]["pieces"] = wrong
            with self.assertRaises(PipelineError) as refused:
                runners.VehiclePieces(whole)
            self.assertIn(said, str(refused.exception))

    def Yard(self, tools):
        """The yard, a set of a gate and a shed, each built, checked and given its place."""
        self.Part()
        Object.CreatePart("yard", "yard_gate", "the yard's gate", (0, 0, 100, 100), (2.0, 0.2, 2.0), 1000,
                          root=self.root)
        for part in ("yard_shed", "yard_gate"):
            Object.Load(part, self.root).Run("design", self.runners)
        self.Through("yard_shed", "build", tools)
        self.Through("yard_gate", "build", tools)
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        whole.PlacePart("yard_gate", (-6.0, 3.5, 0.0))
        return Object.Load("yard", self.root)

    def test_a_set_is_its_parts_models_put_where_its_assembly_says(self):
        from unittest import mock
        import runners
        whole = self.Yard(FakeTools())
        asked = []

        def Call(thing, step, command, dry_run=False, check=True):
            asked.append(command)
            Write(self.root, thing.FileOf("build_model"), "assembled")
            Write(self.root, thing.FileOf("build_stats"), json.dumps({"tris": 48, "ngons": 0, "missing": []}))
            return 0

        ran = dict(FakeTools().Runners(), assemble=runners.Assemble)
        with mock.patch.object(runners, "Call", Call), \
                mock.patch.object(runners, "Blender", lambda root: "blender"):
            whole.Run("model", ran)
        self.assertEqual(Object.Load("yard", self.root).MadeNow("assemble")[0], "passed")
        words = asked[0]
        self.assertTrue(words[words.index("--python") + 1].endswith("assemble.py"))
        with open(words[words.index("--assembly") + 1], encoding="utf-8") as file:
            self.assertEqual(json.load(file)["parts"], whole.Assembly())
        self.assertEqual([(words[at + 1], words[at + 2]) for at, word in enumerate(words) if word == "--part"],
                         [(part, Object.Load(part, self.root).PathOf("build_model")) for part in whole.Parts()])
        # A part built again, or moved, makes it stale.
        Object.Load("yard_gate", self.root).Run("model", FakeTools().Runners())
        self.assertEqual(Object.Load("yard", self.root).MadeNow("assemble")[0], "stale")

    def test_an_object_designed_alone_is_taken_in_as_a_part(self):
        # The office's building was modelled alone before its campus became a set: its design stays its own.
        tools = FakeTools()
        office = Object.Create("office", "the office", "office", "prop-office", (16.0, 7.5, 9.0), 40000, root=self.root)
        Write(self.root, office.FileOf("brief"), "the office's own brief")
        office.Run("design", tools.Runners())
        Write(self.root, office.FileOf("ideas_prompt"), "the office alone")
        Object.Load("office", self.root).Run("design", tools.Runners(), count=1, spend=True)
        Object.Load("office", self.root).Approve("design", "", via="panel", choice="idea-01")
        Object.Adopt("yard", "office", root=self.root)
        office = Object.Load("office", self.root)
        self.assertEqual((office.data["parent"], office.SetsDesign()), ("yard", False))
        self.assertEqual(office.FileOf("brief"), "modelling/objects/office/brief.md")
        self.assertEqual(office.Condition("design")[0], "passed")
        self.assertEqual([(name, office.Gate(name)) for name in office.Steps()],
                         [("design", "user"), ("model", "numbers"), ("place", "numbers")])
        # So is one of several parts; none is taken into itself, or twice.
        Object.Create("site", "the site", "site", "prop-site", (30.0, 30.0, 9.0), root=self.root)
        Object.Adopt("site", "yard", root=self.root)
        self.assertEqual((Object.Load("office", self.root).Top().name, Object.Load("site", self.root).SetsWithin()),
                         ("site", ["yard"]))
        for set_name, name in (("office", "site"), ("site", "office"), ("site", "site")):
            with self.assertRaises(PipelineError):
                Object.Adopt(set_name, name, root=self.root)

    def SetWithJoints(self, tools, joints):
        """The yard with joints its parts meet, its views and its shed's checked."""
        self.Part()
        Object.Load("yard_shed", self.root).Run("design", self.runners)
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        self.Joined(joints)
        self.Through("yard_shed", "views", tools)
        return Object.Load("yard_shed", self.root)

    def Joined(self, joints):
        """The joints written in the yard's assembly.json."""
        path = Object.Load("yard", self.root).PathOf("assembly")
        WriteJson(path, dict(ReadJson(path), joints=joints))

    def test_a_part_is_built_to_its_sets_joints(self):
        import runners
        tools = FakeTools()
        shed = self.SetWithJoints(tools, {"kerb_height": 0.06, "bed_height": 0.02})
        for key in ("script", "measures", "kit", "kit_helpers"):
            Write(self.root, shed.FileOf(key), "{}")
        self.assertTrue(shed.HasJoints())
        with open(runners.JointsOf(shed), encoding="utf-8") as file:
            self.assertEqual(json.load(file), {"bed_height": 0.02, "kerb_height": 0.06})
        # A part placed again keeps the joints beside the places.
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (5.0, 1.0, 0.0), 90)
        self.assertEqual(whole.Joints(), {"kerb_height": 0.06, "bed_height": 0.02})
        # Its joints changed make it stale.
        Object.Load("yard_shed", self.root).Run("model", tools.Runners())
        Object.Load("yard", self.root).Run("model", tools.Runners())
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("model")[0], "passed")
        self.Joined({"kerb_height": 0.025, "bed_height": 0.02})
        condition, why = Object.Load("yard_shed", self.root).Condition("model")
        self.assertEqual(condition, "stale")
        self.assertIn("its set's joints", why)
        self.Joined([])
        with self.assertRaises(PipelineError):
            Object.Load("yard", self.root).Joints()

class ViewFindingTests(unittest.TestCase):
    """The sheet's views found and calibrated by sheetviews.py, on a drawn stand-in: a mast with a
    thin antenna over it and a label under it, as the crew post's sheet has (Sands' plan G82, 206a2f30)."""

    @staticmethod
    def Sheet(antenna=6):
        from PIL import Image, ImageDraw
        sheet = Image.new("RGB", (1800, 1200), (210, 208, 209))
        draw = ImageDraw.Draw(sheet)
        # A shaded falloff, so the views are read cell by cell as the sheets' are.
        for x in range(0, 1800, 2):
            draw.line([(x, 0), (x, 1199)], fill=(210 - x // 200, 208 - x // 200, 209 - x // 200))
        for row in range(2):
            for column in range(3):
                left, top = column * 600, row * 600
                middle = left + 300
                draw.rectangle([middle - antenna, top + 40, middle - 1, top + 140], fill=(110, 116, 120))  # antenna
                draw.rectangle([middle - 20, top + 140, middle + 15, top + 500], fill=(44, 48, 50))   # mast
                draw.rectangle([middle - 80, top + 480, middle + 80, top + 500], fill=(44, 48, 50))   # foot
                draw.rectangle([middle - 120, top + 540, middle + 120, top + 560], fill=(30, 30, 30))  # a label
        return sheet

    def test_a_view_is_read_whole_and_one_that_is_hidden_left_out(self):
        # An antenna is in it, the label under it is not.
        import sheetviews
        sheet = self.Sheet()
        boxes, _ = sheetviews.SheetViews(sheet)
        front = boxes[0]
        self.assertEqual((front[1], front[3]), (40, 501))
        views = sheetviews.Calibrate(sheet, [0.4, 0.4, 2.3])
        self.assertEqual((views["front"]["box"][1], views["front"]["box"][3]), (40, 501))
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 461 / 2.3, places=3)
        # Sands' Sand Officer's eyes, cut from their set's sheet: the head hides them from behind, so the back's cell
        # is empty. Read as it is, the sheet is refused; with the back hidden, every other view is read as before.
        from PIL import Image, ImageDraw
        sheet = Image.new("RGB", (3000, 1700), (214, 213, 212))
        draw = ImageDraw.Draw(sheet)
        for row in range(2):
            for column in range(3):
                if (row, column) == (0, 2):
                    continue
                middle, top = column * 1000 + 500, row * 850
                if (row, column) in ((0, 1), (1, 0)):
                    # From the side an eye is a pale sliver with a thin rim: nothing in it differs strongly.
                    draw.ellipse([middle - 30, top + 300, middle + 30, top + 420], fill=(250, 250, 250),
                                 outline=(150, 150, 160), width=2)
                    continue
                for left in (middle - 90, middle + 10):
                    # A white eye ringed dark, its pupil black, as drawn.
                    draw.ellipse([left, top + 300, left + 80, top + 420], fill=(250, 250, 250), outline=(30, 40, 90),
                                 width=8)
                    draw.ellipse([left + 25, top + 340, left + 55, top + 380], fill=(10, 10, 10))
        with self.assertRaises(SystemExit):
            sheetviews.Calibrate(sheet, [0.34, 0.09, 0.17])
        boxes, _ = sheetviews.SheetViews(sheet, ["back"])
        self.assertEqual(len(boxes), 6)
        self.assertIsNone(boxes[2])
        self.assertTrue(all(box is not None for index, box in enumerate(boxes) if index != 2))
        views = sheetviews.Calibrate(sheet, [0.34, 0.09, 0.17], hidden=["back"])
        self.assertEqual(sorted(views), ["front", "left", "right", "top"])
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 121 / 0.17, delta=2.0)
        self.assertAlmostEqual(views["left"]["pixelsPerMetre"], 121 / 0.17, delta=4.0)

class SheetViewsTests(unittest.TestCase):
    """What each of the sheet's views shows, said beside its own view (modelling-pipeline.md D13), and the sheet
    drawn cut into its views."""

    BACKGROUND = (205, 201, 198)
    LOOK = {"subject": "a small sweeper", "description": "It sweeps.", "front": "looking at its nozzle",
            "colours": "azure blue", "wear": "Nearly new.", "joints": "how its parts meet."}

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name

    def tearDown(self):
        import project
        project._ACTIVE[:] = []
        self.folder.cleanup()

    def Sheet(self, path):
        """A side, a back and a plan side by side in one row, 100 pixels a metre, of a box 1.2 m long, 0.6 deep and
        0.9 high: 60 by 90, 120 by 90 on one ground line, and 120 by 60."""
        import numpy
        from PIL import Image
        pixels = numpy.zeros((450, 1200, 3), dtype=numpy.uint8)
        pixels[:, :] = self.BACKGROUND
        pixels[200:290, 170:230] = pixels[200:290, 540:660] = pixels[195:255, 940:1060] = (40, 90, 160)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        Image.fromarray(pixels).save(path)

    def Said(self, thing, **said):
        import pipeline
        thing.data["look"] = dict(self.LOOK, **said)
        pipeline.Prompt(thing, "views", force=True)
        with open(thing.PathOf("sheet_prompt"), encoding="utf-8") as file:
            return file.read()

    def test_the_sheet_drawn_is_cut_into_its_views(self):
        from unittest import mock
        from PIL import Image
        import runners
        import sheetviews
        thing = Object.Create("crate", "the crate", "crate", None, (1.2, 0.6, 0.9), root=self.root)
        self.Said(thing, views=["left", "back", "top"])
        # A view of an earlier draw, which this one has not.
        Write(self.root, thing.FileOf("views") + "/front.jpg", "drawn before")
        Write(self.root, thing.FileOf("look"), "the look")
        with mock.patch.object(runners, "Draw", lambda thing, step, look, prompt, out, *rest: self.Sheet(out)):
            numbers = runners.Views(thing, spend=True)
        self.assertEqual((numbers["layout"], numbers["views"]), ("left,back,top", ["left", "back", "top"]))
        self.assertEqual(sorted(os.listdir(thing.PathOf("views"))), ["back.jpg", "left.jpg", "original.jpg", "top.jpg"])
        sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
        found = sheetviews.Calibrate(sheet, thing.data["size"], **sheetviews.ReadAs(thing.data))
        self.assertEqual(list(found), ["left", "back", "top"])
        for view in found:
            self.assertAlmostEqual(found[view]["pixelsPerMetre"], 100.0, delta=2.0)
        with self.assertRaises(PipelineError):
            runners.Views(thing)                                      # drawing costs: never without the go-ahead


class CommandLineTests(unittest.TestCase):
    """pipeline.py's JSON answers, which the editor's commands read (modelling-pipeline M2)."""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        thing = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        Write(self.root, thing.FileOf("brief"), "the crate's brief")

    def tearDown(self):
        import project
        project._ACTIVE[:] = []          # Main chose this project for the process: not for the tests after
        project._NODE[:] = []
        self.folder.cleanup()

    def Answer(self, *arguments):
        import contextlib
        import io
        import pipeline
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root] + list(arguments))
        return json.loads(printed.getvalue().strip().splitlines()[-1])

    def Ideas(self):
        """One idea drawn for the crate, as its look's run leaves it."""
        thing = Object.Load("crate", self.root)
        Write(self.root, thing.FileOf("ideas_prompt"))
        thing.Run("design", {"look": FakeTools().Ideas}, spend=True, count=1)

    def test_a_modelling_node_keeps_its_own_objects(self):
        # project-flow.md D18 (the user, 2026-12-09): another Modelling node of the project, its own folders under
        # modelling/<node>/, the project's models, kit and style, a style of its own when it says one.
        with open(os.path.join(self.root, "modelling.json"), "w", encoding="utf-8") as file:
            json.dump({"style": "the project's style", "palette": "the project's palette"}, file, indent=1)
        made = self.Answer("new-node", "vehicles", "--name", "Vehicles", "--json")
        self.assertEqual((made["node"], made["name"], made["folders"]["objects"]),
                         ("vehicles", "Vehicles", "modelling/vehicles/objects"))
        for folder in ("objects", "images", "drafts", "concepts"):
            self.assertTrue(os.path.isdir(os.path.join(self.root, "modelling", "vehicles", folder)))
        with open(os.path.join(self.root, "modelling.json"), encoding="utf-8") as file:
            self.assertEqual(list(json.load(file)), ["style", "palette", "nodes"])
        import contextlib
        import io
        import pipeline
        with contextlib.redirect_stdout(io.StringIO()):
            pipeline.Main(["--project", self.root, "--node", "vehicles", "new", "truck", "--title", "the truck",
                           "--size", "4", "2", "2", "--budget", "2000"])
        self.assertEqual([item["name"] for item in self.Answer("list", "--json")["objects"]], ["crate"])
        listed = self.Answer("--node", "vehicles", "list", "--json")
        self.assertEqual((listed["node"], [item["name"] for item in listed["objects"]]), ("vehicles", ["truck"]))
        self.assertTrue(os.path.isfile(os.path.join(self.root, "modelling", "vehicles", "objects", "truck",
                                                    "object.json")))
        nodes = self.Answer("nodes", "--objects", "--json")["nodes"]
        self.assertEqual([(row["node"], row["name"], [item["name"] for item in row["objects"]]) for row in nodes],
                         [("", "Modelling", ["crate"]), ("vehicles", "Vehicles", ["truck"])])
        import project
        project.UseNode("vehicles")
        self.assertEqual((project.Settings(self.root)["style"], project.Settings(self.root)["models"]),
                         ("the project's style", "assets/models"))
        with open(os.path.join(self.root, "modelling.json"), encoding="utf-8") as file:
            said = json.load(file)
        said["nodes"]["vehicles"]["style"] = "the vehicles' style"
        with open(os.path.join(self.root, "modelling.json"), "w", encoding="utf-8") as file:
            json.dump(said, file, indent=2)
        self.assertEqual(project.Settings(self.root)["style"], "the vehicles' style")
        project.UseNode("")
        with self.assertRaises(project.ProjectError):
            self.Answer("new-node", "vehicles", "--name", "Again")
        with self.assertRaises(project.ProjectError):
            self.Answer("new-node", "images", "--name", "Images")
        with self.assertRaises(project.ProjectError):
            self.Answer("--node", "boats", "list", "--json")

    def test_a_game_model_is_the_full_one_unless_its_agent_asks_for_fewer_triangles(self):
        from unittest import mock
        import runners
        ran = []

        def Call(thing, step, command, dry_run=False, check=True):
            ran.append(command)
            if "--budget" in command:
                Write(self.root, thing.FileOf("game_model"), "cut")
                Write(self.root, thing.FileOf("game_stats"), json.dumps({"tris": 700, "ngons": 0}))
            return 0

        thing = Object.Load("crate", self.root)
        Write(self.root, thing.FileOf("build_model"), "full")
        Write(self.root, thing.FileOf("build_stats"), json.dumps({"tris": 250000, "ngons": 0}))
        with mock.patch.object(runners, "Call", Call), mock.patch.object(runners, "Blender", lambda root: "blender"):
            thing.data.pop("budget", None)
            numbers = runners.Prepare(thing)
            with open(thing.PathOf("game_model"), encoding="utf-8") as file:
                self.assertEqual(file.read(), "full")
            self.assertEqual((numbers["tris"], numbers["full_tris"], len(ran)), (250000, 250000, 0))
            self.assertEqual(thing.Judge("prepare", numbers), [])
            thing.data["budget"] = 800
            numbers = runners.Prepare(thing)
            with open(thing.PathOf("game_model"), encoding="utf-8") as file:
                self.assertEqual(file.read(), "cut")
            self.assertEqual((numbers["tris"], numbers["full_tris"]), (700, 250000))
            self.assertIn("800", ran[0])
            # Its maps are as large as its script makes them, unless object.json says a size.
            self.assertFalse({"--size", "--nobake"} & set(ran[0]))
            thing.data["texture"] = 512
            runners.Prepare(thing)
            self.assertEqual(ran[1][ran[1].index("--size") + 1], "512")

    def test_the_editors_panel_presses(self):
        # The panel's presses (modelling-pipeline M4 c): a press is the user's yes, and an approval told in chat keeps
        # their words; a new object as the app's form made one, its name no object's.
        import contextlib
        import io
        import pipeline
        self.assertEqual([(item["name"], item["next"]) for item in self.Answer("list", "--json")["objects"]],
                         [("crate", "design")])
        self.Answer("run", "crate", "design", "--json")
        shown = self.Answer("detail", "crate")
        self.assertEqual((shown["name"], shown["next"], shown["log"][-1]["event"]), ("crate", "design", "run"))
        self.Ideas()
        with self.assertRaises(PipelineError):
            self.Answer("approve", "crate", "design", "--choice", "idea-01", "--via", "editor", "--json")
        # --everywhere, retired (D9), is still taken from a caller written before, and changes nothing.
        passed = self.Answer("approve", "crate", "design", "--choice", "idea-01", "--via", "panel", "--everywhere",
                             "--json")
        self.assertEqual((passed["condition"], passed["passed"]["via"], "words" in passed["passed"]),
                         ("passed", "panel", False))
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "new", "tool_chest", "--title", "the tool chest", "--size", "0.6",
                           "0.4", "0.5", "--panel", "--json"])
        made = json.loads(printed.getvalue())
        # No triangles are asked for: an object has a budget only when its agent wrote one.
        self.assertEqual((made["name"], made["asset"], made["next"], made["budget"]),
                         ("tool_chest", "prop-tool-chest", "design", None))
        self.assertNotIn("budget", Object.Load("tool_chest", self.root).data)
        for wrong in (["crate", "--title", "again"], ["Crate", "--title", "a crate"], ["chest", "--title", ""]):
            with self.assertRaises(PipelineError):
                pipeline.Main(["--project", self.root, "new"] + wrong + ["--size", "1", "1", "1", "--budget", "900",
                                                                        "--panel"])
        with self.assertRaises(PipelineError):
            pipeline.Main(["--project", self.root, "new", "chest", "--title", "the chest", "--size", "1", "1", "0",
                           "--budget", "900", "--everywhere"])


class KindTests(unittest.TestCase):
    """An object's kind (Sands' D249, G88 b): what pipeline.py new --kind starts it with."""

    LOOK = {"subject": "a small sweeper", "description": "It sweeps.", "front": "looking at its nozzle",
            "colours": "azure blue", "wear": "Nearly new."}

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name

    def tearDown(self):
        import project
        project._ACTIVE[:] = []
        self.folder.cleanup()

    def Say(self, settings):
        Write(self.root, "modelling.json", json.dumps(settings))

    def test_a_tool_is_placed_by_how_it_is_held(self):
        # Sands' G88 d: a hand tool's place step turns its model into the frame the game holds it by
        # (place_tool.py), reading object.json's "hold"; without one, or with one it cannot read, it is refused.
        import contextlib
        import io
        import runners
        spoon = Object.Create("spoon", "the spoon", "spoon", None, (0.06, 0.3, 0.04), 3000, root=self.root,
                              kind="tool")
        self.assertEqual((spoon.data["kind"], spoon.data["asset"], spoon.FileOf("asset")),
                         ("tool", "tool-spoon", "assets/models/tool-spoon.glb"))
        with self.assertRaises(PipelineError) as raised:
            runners.Place(spoon, dry_run=True)
        self.assertIn("it has none", str(raised.exception))
        wrong = ({"hold": "machine", "head": ["bowl"], "handle": ["stem"]},
                 {"hold": "small", "head": "bowl", "handle": ["stem"]},
                 {"hold": "small", "head": ["bowl"], "handle": []},
                 {"hold": "small", "head": ["bowl"], "handle": ["stem"], "grip": "grip"},
                 {"hold": "small", "head": ["bowl"], "handle": ["stem"], "down": "under"},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "down": "-z"},
                 {"hold": "small", "head": ["bowl"], "handle": ["stem"], "along": "forward"},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "along": "x"},
                 {"hold": "small", "head": ["bowl"], "handle": ["stem"], "rail": True},
                 {"hold": "small", "head": ["bowl"], "handle": ["stem"], "tips": [0, 0, 0]},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "apart": {"head": ["head"]}},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "apart": ["head", "pole"]},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "apart": {"Head": ["head"], "pole": ["pole"]}},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "apart": {"head": [], "pole": ["pole"]}},
                 {"hold": "small", "head": ["bowl"], "handle": ["stem"], "back": "y"},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "back": "z"},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "axle": "knuckle"},
                 {"hold": "broom", "head": ["head"], "handle": ["pole"], "axle": []})
        for hold in wrong:
            spoon.data["hold"] = hold
            with self.assertRaises(PipelineError, msg=json.dumps(hold)):
                runners.PlaceTool(spoon, dry_run=True)
        spoon.data["hold"] = {"hold": "small", "head": ["bowl"], "handle": ["stem", "bowl"], "grip": ["grip"],
                              "down": "y", "along": "x"}
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            self.assertEqual(runners.Place(spoon, dry_run=True), {})
        said = printed.getvalue()
        self.assertIn("place_tool.py", said)
        self.assertIn(spoon.PathOf("game_model"), said)
        self.assertIn(spoon.PathOf("asset"), said)
        self.assertIn('"down": "y"', said)
        self.assertIn('"along": "x"', said)
        auger = Object.Create("auger", "the auger", "auger", None, (1.5, 0.3, 1.0), 6000, root=self.root, kind="tool")
        auger.data["hold"] = {"hold": "broom", "head": ["screw"], "handle": ["rail"], "rail": True}
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runners.PlaceTool(auger, dry_run=True), {})
        # A tool whose pieces the game moves apart (Sands' shovel, about its swivel) names them.
        shovel = Object.Create("shovel", "the shovel", "shovel", None, (1.3, 0.6, 1.0), 4500, root=self.root,
                               kind="tool")
        shovel.data["hold"] = {"hold": "broom", "head": ["scoop"], "handle": ["handle"],
                               "apart": {"scoop": ["scoop"], "handle": ["handle"]}}
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            self.assertEqual(runners.PlaceTool(shovel, dry_run=True), {})
        self.assertIn('"apart": {"scoop": ["scoop"], "handle": ["handle"]}', printed.getvalue())

    def test_each_kind_goes_from_its_brief_to_its_place(self):
        # Sands' G88 f: an object of every kind walked through every step (the drawing and modelling tools
        # faked, as PipelineTests' are), then its own place step run dry with what its kind needs said.
        import contextlib
        import io
        import runners
        self.Say({"character": "art/character.py",
                  "kinds": {"building": {"place": {"loose": True, "layer": "Buildings"}}}})
        said = {
            "prop": ({}, "would copy"),
            "vehicle": ({"rig": {"model": "kart"}}, "place_vehicle.py"),
            "building": ({}, "would copy"),
            "tool": ({"hold": {"hold": "broom", "head": ["head"], "handle": ["pole"]}}, "place_tool.py"),
            "character": ({"character": {"animated": "art/kart/animated.glb", "height": 1.55}}, "character.py"),
        }
        for kind, (more, shown) in sorted(said.items()):
            tools = FakeTools()
            steps = tools.Runners()
            thing = Object.Create("kart", "the kart", "kart", None, (1.0, 1.0, 1.0), 20000, root=self.root,
                                  kind=kind)
            thing.data.update(more)
            thing.Save()
            for key in ("ideas_prompt", "sheet_prompt", "script", "measures", "kit", "kit_helpers"):
                Write(self.root, thing.FileOf(key))
            thing.Run("design", steps)
            thing.Run("design", steps, spend=True)
            thing.Approve("design", "birincisi", choice="idea-01")
            thing.Run("model", steps, spend=True)
            thing.Run("model", steps)
            if thing.IsRigged():
                Write(self.root, thing.FileOf("rigged"), "rigged")
                thing.Run("model", steps)
            thing.Approve("model", "olur")
            thing = Object.Load("kart", self.root)
            self.assertEqual((thing.Summary()["next"], thing.IsRigged()), ("place", kind == "character"), kind)
            printed = io.StringIO()
            with contextlib.redirect_stdout(printed):
                self.assertEqual(thing.Run("place", runners.RUNNERS, dry_run=True), {"dry_run": True}, kind)
            self.assertIn(shown, printed.getvalue(), kind)
            self.assertEqual(Object.Load("kart", self.root).Summary()["kind"], kind)
            import shutil
            shutil.rmtree(thing.PathOf("ideas_folder").rsplit(os.sep, 1)[0], ignore_errors=True)
            shutil.rmtree(os.path.dirname(thing.PathOf("brief")))


if __name__ == "__main__":
    unittest.main(verbosity=1)
