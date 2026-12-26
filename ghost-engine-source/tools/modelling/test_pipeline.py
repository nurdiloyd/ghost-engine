"""The pipeline's rules without Blender or drawings (modelling-pipeline.md):
python -I ghost-engine-source/tools/modelling/test_pipeline.py"""
import json
import os
import shutil
import sys
import tempfile
import time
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
            return dict(self.numbers) if step in ("build", "prepare") else {}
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

    def Prepare(self, thing, **options):
        if thing.IsSet():
            return {"parts": thing.Parts()}
        return self.Writer("prepare", ["game_stats", "game_model", "game_review"])(thing, **options)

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
            "review": self.Writer("review", ["review", "review_look"]),
            "prepare": self.Prepare,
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
    return {"status": "passed", "runs": runs, "notes": [], "why": "", "fingerprint": prints,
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
        self.thing.Run("brief", self.runners)
        self.thing.Run("look", self.runners)
        self.thing.Approve("look", "ikincisi", choice="idea-02")

    def ThroughViews(self):
        self.ThroughLook()
        self.thing.Run("model", self.runners, only="views")

    def ThroughReview(self):
        self.ThroughViews()
        self.thing.Run("model", self.runners, only="build")
        self.thing.Run("model", self.runners, only="review")
        self.thing.Approve("model", "olur")

    def test_the_users_word_is_asked_three_times(self):
        summary = Object.Load("crate", self.root).Summary()
        self.assertEqual([row["step"] for row in summary["steps"]],
                         ["brief", "look", "model", "prepare", "place"])
        self.assertEqual([row["step"] for row in summary["steps"] if row["gate"] == "user"],
                         ["look", "model", "place"])
        self.assertEqual([row["step"] for row in summary["steps"] if row["gate"] == "check"], ["prepare"])
        self.assertTrue(all(row["condition"] == "pending" for row in summary["steps"]))
        self.assertEqual(summary["next"], "brief")

    def test_a_characters_game_is_checked_once_it_is_rigged(self):
        self.thing.data["kind"] = "character"
        self.thing.Save()
        game = STEPS[STEP_NAMES.index("prepare")]
        self.assertEqual(self.thing.Steps()[-2:], ["prepare", "place"])
        self.assertEqual(self.thing.FileOf("rigged"), "modelling/drafts/crate/rigged.glb")
        self.assertEqual(self.thing.OutputsOf(game)[-1], "rigged")
        self.assertEqual(self.thing.InputsOf(STEPS[STEP_NAMES.index("place")]), ["game_model", "rigged"])
        self.ThroughReview()
        self.thing.Run("prepare", self.runners)
        self.assertIn("waits for its rig and its check", self.thing.StateOf("prepare")["why"])
        for said, refusal in ((None, "say where it wrote the model"),
                              ({"animated": "art/crate/animated.glb"}, "no rigged model at art/crate/animated.glb")):
            self.thing.data["character"] = said
            with self.assertRaises(PipelineError) as refused:
                self.thing.Check("prepare", "as the full one")
            self.assertIn(refusal, str(refused.exception))
        Write(self.root, "art/crate/animated.glb", "rigged")
        self.thing.Check("prepare", "as the full one, and it walks")
        self.assertEqual(self.Condition("prepare"), "passed")
        # Rigged anew, it is looked at again; its model made anew, it is rigged again first.
        Write(self.root, "art/crate/animated.glb", "rigged again")
        self.assertEqual(self.Condition("prepare"), "stale")
        self.thing.Run("prepare", self.runners)
        later = time.time() + 60
        os.utime(self.thing.PathOf("game_model"), (later, later))
        with self.assertRaises(PipelineError) as refused:
            self.thing.Check("prepare", "as the full one")
        self.assertIn("older than the game's model", str(refused.exception))

    def test_a_step_that_is_none_is_refused(self):
        for name in ("closeups", "rig"):
            with self.assertRaises(PipelineError):
                self.thing.Run(name, self.runners)

    def test_a_new_object_starts_with_the_briefs_headings_and_passes_once_they_are_written(self):
        import runners
        with open(self.thing.PathOf("brief"), encoding="utf-8") as file:
            text = file.read()
        self.assertIn("# the crate: the brief", text)
        self.assertIn("## What to avoid", text)
        self.thing.Run("brief", runners.RUNNERS)
        condition, why = Object.Load("crate", self.root).Condition("brief")
        self.assertEqual(condition, "failed")
        self.assertIn("What to avoid", why)
        lines = [line if line.startswith("#") or not line.strip() else "Answered." for line in text.split("\n")]
        Write(self.root, self.thing.FileOf("brief"), "\n".join(lines))
        Object.Load("crate", self.root).Run("brief", runners.RUNNERS)
        self.assertEqual(self.Condition("brief"), "passed")
        with self.assertRaises(PipelineError):
            Object.Load("crate", self.root).Approve("brief", "onay")       # it is no word of the user's

    def test_the_look_is_the_idea_the_user_picks(self):
        self.thing.Run("brief", self.runners)
        self.thing.Run("look", self.runners)
        self.assertEqual(self.Condition("look"), "pending")
        self.assertFalse(os.path.exists(self.thing.PathOf("look")))
        with self.assertRaises(PipelineError):
            self.thing.Approve("look", "güzel")                    # no pick
        with self.assertRaises(PipelineError):
            self.thing.Approve("look", "güzel", choice="idea-07")   # not drawn
        with self.assertRaises(PipelineError):
            self.thing.Approve("look", "  ", choice="idea-02")      # told in chat, it keeps the user's words
        self.thing.Approve("look", "ikincisi", date="2026-12-03", choice="idea-02")
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.StateOf("look")["passed"],
                         {"by": "user", "date": "2026-12-03", "words": "ikincisi", "choice": "idea-02"})
        with open(thing.PathOf("look"), encoding="utf-8") as file:
            self.assertEqual(file.read(), "idea 2")
        row = thing.Summary()["steps"][1]
        self.assertEqual((row["choice"], row["ideas"]), ("idea-02", ["idea-01", "idea-02"]))
        self.assertEqual(thing.Summary()["next"], "model")

    def test_more_ideas_after_a_pick_ask_for_a_pick_again(self):
        self.ThroughReview()
        Object.Load("crate", self.root).Run("look", self.runners, count=2)
        self.assertEqual(self.Condition("look"), "pending")
        self.assertEqual(Object.Load("crate", self.root).Ideas(), ["idea-01", "idea-02", "idea-03", "idea-04"])
        self.assertEqual(self.Condition("model"), "stale")

    def test_the_picked_idea_drawn_again_makes_the_look_stale(self):
        self.ThroughReview()
        Write(self.root, self.thing.FileOf("ideas_folder") + "/idea-02.jpg", "idea 2, drawn again")
        self.assertEqual(self.Condition("look"), "stale")
        self.assertEqual(self.Condition("model"), "stale")

    def test_a_step_waits_for_every_step_before_it(self):
        for only in (None, "views", "build"):
            with self.assertRaises(PipelineError):
                self.thing.Run("model", self.runners, only=only)
        with self.assertRaises(PipelineError):
            self.thing.Approve("model", "onay")
        self.assertEqual(self.tools.calls, [])

    def test_the_model_step_makes_its_views_its_build_and_its_review_in_order(self):
        self.ThroughLook()
        self.assertEqual(self.thing.Condition("model"), ("pending", "its views are pending: not made yet"))
        with self.assertRaises(PipelineError) as refused:
            self.thing.Run("model", self.runners)
        self.assertIn("run crate model --only views --spend", str(refused.exception))
        self.thing.Run("model", self.runners, only="views")
        self.assertEqual(self.thing.Condition("model"), ("pending", "its build is pending: not made yet"))
        with self.assertRaises(PipelineError) as refused:
            self.thing.Run("model", self.runners, only="review")
        self.assertIn("its review cannot run: its build is pending", str(refused.exception))
        with self.assertRaises(PipelineError) as refused:
            self.thing.Approve("model", "olur")
        self.assertIn("its build is pending", str(refused.exception))
        self.assertFalse(self.thing.Summary()["steps"][2]["made"])
        # Its build and its review are made together unless one is asked.
        self.thing.Run("model", self.runners)
        self.assertEqual(self.tools.calls[-3:], ["views", "build", "review"])
        self.assertEqual(self.thing.Condition("model"), ("pending", "run 3 waits for the user's words"))
        self.assertTrue(self.thing.Summary()["steps"][2]["made"])
        # Built again, its review is of another model; its views drawn again, both are.
        self.thing.Run("model", self.runners, only="build")
        self.assertIn("its review is stale: changed since", self.thing.Condition("model")[1])
        with self.assertRaises(PipelineError):
            self.thing.Approve("model", "olur")
        self.thing.Run("model", self.runners, only="review")
        self.thing.Run("model", self.runners, only="views")
        self.assertIn("its build is stale: changed since", self.thing.Condition("model")[1])
        self.assertEqual(self.thing.StateOf("model")["numbers"]["tris"], 900)
        self.thing.Run("model", self.runners)
        self.thing.Approve("model", "olur")
        self.assertEqual(self.Condition("model"), "passed")

    def test_a_check_is_the_sessions_own_and_says_what_it_saw(self):
        self.ThroughReview()
        with self.assertRaises(PipelineError):
            self.thing.Check("prepare", "it looks right")               # nothing is made yet
        self.thing.Run("prepare", self.runners)
        self.assertEqual(Object.Load("crate", self.root).Condition("prepare"), ("pending", "run 1 waits for its check"))
        with self.assertRaises(PipelineError):
            self.thing.Run("place", self.runners)
        with self.assertRaises(PipelineError):
            self.thing.Check("prepare", " ")
        with self.assertRaises(PipelineError):
            self.thing.Approve("prepare", "onay")                       # never the user's to pass
        self.thing.Check("prepare", "the latch is on the front alone")
        passed = Object.Load("crate", self.root).StateOf("prepare")["passed"]
        self.assertEqual((passed["by"], passed["words"]), ("check", "the latch is on the front alone"))
        for step in ("look", "model"):
            with self.assertRaises(PipelineError):
                self.thing.Check(step, "it is fine")

    def test_drafts_missing_from_a_worktree_are_absent_not_stale(self):
        # Another worktree of the branch has the object's record but none of its drafts (git keeps none): its
        # steps are absent there, not stale; a file that is there and changed is still stale.
        self.ThroughReview()
        self.thing.Run("prepare", self.runners)
        self.thing.Check("prepare", "as the full one")
        os.remove(self.thing.PathOf("sheet_full"))
        condition, why = Object.Load("crate", self.root).Condition("model")
        self.assertEqual(condition, "absent")
        self.assertIn("drafts/crate", why)
        self.assertEqual(self.Condition("prepare"), "absent")
        Write(self.root, self.thing.FileOf("sheet"), "drawn again")
        self.assertEqual(self.Condition("model"), "stale")
        self.assertEqual(self.Condition("prepare"), "stale")

    def test_a_vehicles_wheel_through_its_body_fails_the_build(self):
        # clearance.py's answer for a vehicle (runners.Clearance), judged with the build's numbers.
        self.ThroughViews()
        self.tools.numbers = {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0,
                              "clearance": {"problems": ["wheel_fl crosses body (at 21.5 degrees: 159 face pairs; "
                                                         "at 13 angles of 13)"]}}
        self.thing.Run("model", self.runners, only="build")
        condition, why = Object.Load("crate", self.root).Condition("model")
        self.assertEqual(condition, "failed")
        self.assertIn("wheel_fl crosses body", why)

    def test_a_build_passes_on_its_numbers_however_many_its_triangles(self):
        self.ThroughViews()
        self.tools.numbers = {"tris": 250000, "bbox_err_mm": 1.0, "ngons": 0}
        self.thing.Run("model", self.runners, only="build")
        self.assertIsNone(self.thing.Unmade(["views", "build"]))
        for numbers, said in (({"tris": 900, "ngons": 2}, "2 n-gons"), ({"tris": 900, "missing": ["orm"]}, "no orm"),
                              ({"ngons": 0}, "no triangle count")):
            self.tools.numbers = numbers
            self.thing.Run("model", self.runners, only="build")
            condition, why = Object.Load("crate", self.root).Condition("model")
            self.assertEqual(condition, "failed")
            self.assertIn(said, why)
            with self.assertRaises(PipelineError):
                self.thing.Run("model", self.runners, only="review")

    def test_the_games_model_comes_after_the_review_and_is_checked_however_many_its_triangles(self):
        self.tools.numbers = {"tris": 250000, "bbox_err_mm": 1.0, "ngons": 0}
        self.ThroughViews()
        self.thing.Run("model", self.runners, only="build")
        with self.assertRaises(PipelineError):
            self.thing.Run("prepare", self.runners)                      # the review is not through
        self.thing.Run("model", self.runners, only="review")
        self.thing.Approve("model", "güzel")
        self.tools.numbers = {"tris": 990, "ngons": 2}
        self.thing.Run("prepare", self.runners)
        condition, why = Object.Load("crate", self.root).Condition("prepare")
        self.assertEqual((condition, why), ("failed", "2 n-gons"))
        with self.assertRaises(PipelineError):
            self.thing.Check("prepare", "it looks the same")             # its numbers are off its limits
        self.assertEqual(self.thing.data["budget"], 1000)
        self.tools.numbers = {"tris": 250000, "bbox_err_mm": 1.0, "ngons": 0}
        self.thing.Run("prepare", self.runners)
        self.assertEqual(self.Condition("prepare"), "pending")           # its triangles are its agent's: only a check
        with self.assertRaises(PipelineError):
            self.thing.Run("place", self.runners)
        self.thing.Check("prepare", "the outline is the full model's from every side")
        self.thing.Run("place", self.runners)
        self.assertEqual(self.Condition("place"), "pending")
        self.thing.Approve("place", "yerleştir")
        self.assertEqual(self.Condition("place"), "passed")
        self.assertIsNone(Object.Load("crate", self.root).Summary()["next"])
        # The review done again makes the game's model and the place stale.
        self.thing.Run("model", self.runners, only="review")
        self.assertEqual((self.Condition("prepare"), self.Condition("place")), ("stale", "stale"))

    def test_an_edited_input_makes_its_step_and_those_after_it_stale(self):
        self.ThroughReview()
        Write(self.root, self.thing.FileOf("script"), "the script, mended")
        self.assertEqual((self.Condition("look"), self.Condition("model")), ("passed", "stale"))
        self.assertEqual([self.thing.MadeNow(make)[0] for make in MAKES], ["passed", "stale", "passed"])
        with self.assertRaises(PipelineError):
            self.thing.Run("model", self.runners, only="review")

    def test_running_a_step_again_makes_the_next_stale(self):
        self.ThroughReview()
        self.thing.Run("prepare", self.runners)
        self.thing.Check("prepare", "as the full one")
        self.thing.Run("model", self.runners)
        self.assertEqual((self.Condition("model"), self.Condition("prepare")), ("pending", "stale"))
        with self.assertRaises(PipelineError):
            self.thing.Run("prepare", self.runners)

    def test_a_rejections_note_stays_open_until_the_step_passes(self):
        self.ThroughViews()
        self.thing.Run("model", self.runners, only="build")
        self.thing.Run("model", self.runners, only="review")
        self.thing.Reject("model", "başlık da yeterince aynı değil")
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.Condition("model")[0], "rejected")
        self.assertEqual([note["note"] for note in thing.OpenNotes("model")], ["başlık da yeterince aynı değil"])
        thing.Run("model", self.runners, only="build")
        thing.Run("model", self.runners, only="review")
        self.assertEqual(len(thing.OpenNotes("model")), 1)
        thing.Approve("model", "olur")
        self.assertEqual(thing.OpenNotes("model"), [])

    def test_the_review_turns_the_model_as_its_agent_says_and_keeps_the_angle(self):
        from unittest import mock
        import runners
        self.ThroughViews()
        self.thing.Run("model", self.runners, only="build")
        asked = []

        def Call(thing, step, command, dry_run=False, check=True):
            asked.append(command)
            for key in ("review", "review_look"):
                Write(self.root, thing.FileOf(key))
            return 0

        def Turned():
            words = next(command for command in asked if any(word.endswith("beside.py") for word in command))
            asked.clear()
            return [words[at + 1:at + 3] for at, word in enumerate(words) if word == "--angle"]

        with mock.patch.object(runners, "Call", Call), mock.patch.object(runners, "Lay", lambda thing, model: None), \
                mock.patch.object(runners, "Blender", lambda root: "blender"):
            self.thing.Run("model", {"review": runners.Review}, only="review")
            self.assertEqual(Turned(), [["-35.0", "15.0"]])
            self.thing.Run("model", {"review": runners.Review}, angle=[[20.0, 10.0], [90.0, 0.0]], only="review")
            self.assertEqual(Turned(), [["20.0", "10.0"], ["90.0", "0.0"]])
            Object.Load("crate", self.root).Run("model", {"review": runners.Review}, only="review")
            self.assertEqual(Turned(), [["20.0", "10.0"], ["90.0", "0.0"]])
        self.assertEqual(self.Condition("model"), "pending")                 # the user's words
        self.assertEqual([os.path.basename(runners.LogPath(self.thing, step)) for step in ("look", "review")],
                         ["look-01.log", "review-04.log"])

    def test_an_older_review_that_passed_on_its_close_ups_stays_passed(self):
        self.ThroughReview()
        self.thing.StateOf("model")["fingerprint"]["closeups"] = "drawn then, read by nothing now"
        self.thing.Save()
        self.assertEqual(self.Condition("model"), "passed")
        Write(self.root, self.thing.FileOf("sheet"), "drawn again")
        self.assertEqual(self.Condition("model"), "stale")

    def test_a_step_added_later_starts_pending_in_an_older_object(self):
        data = ReadJson(self.path)
        del data["steps"]["prepare"]
        WriteJson(self.path, data)
        self.assertEqual(Object.Load("crate", self.root).StateOf("prepare")["status"], "pending")

    # ---- object.json as the steps before wrote it (format 1)
    def Older(self, optimize=True):
        """The crate's record as format 1 kept it, through its place."""
        self.ThroughReview()
        files = {key: self.thing.FileOf(key) for key in (
            "brief", "ideas_prompt", "ideas", "look", "sheet_prompt", "sheet_full", "sheet", "script", "kit",
            "kit_helpers", "measures", "build_stats", "build_model", "game_stats", "game_model", "game_review",
            "review", "asset")}
        Write(self.root, self.thing.FileOf("breakdown"), "the parts")
        for key in ("game_stats", "game_model", "game_review", "asset"):
            Write(self.root, files[key], key)
        for name, key in (("check_model", "modelling/drafts/crate/check/prop-crate.glb"),
                          ("breakdown", self.thing.FileOf("breakdown"))):
            Write(self.root, key, name)
            files[name] = key

        def Files(*names):
            return {name: files[{"build_model": "build_model", "bake_stats": "build_stats",
                                 "optimize_model": "game_model", "optimize_stats": "game_stats",
                                 "optimize_review": "game_review"}.get(name, name)] for name in names}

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
        if not optimize:
            del data["steps"]["optimize"]
            data["steps"]["place"] = Step("build_model", "asset", words="yerleştir")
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
        self.assertEqual((thing.Chosen(), thing.StateOf("look")["passed"]["words"]), ("idea-02", "ikincisi"))
        self.assertEqual(thing.StateOf("model")["numbers"]["tris"], 250000)
        self.assertEqual({entry["step"] for entry in thing.data["log"]}, set(STEP_NAMES))
        thing.Save()
        data = ReadJson(self.path)
        self.assertEqual((data["format"], list(data["steps"])), (3, STEP_NAMES))
        self.assertEqual(Object.Load("crate", self.root).Summary(), summary)
        # Its look drawn again turns it stale as any other's, and so what follows.
        Write(self.root, thing.FileOf("look"), "another")
        self.assertEqual((self.Condition("look"), self.Condition("place")), ("stale", "stale"))

    def test_an_older_objects_build_that_is_the_games_model_is_carried_over_so(self):
        self.Older(optimize=False)
        thing = Object.Load("crate", self.root)
        self.assertEqual((thing.Condition("prepare")[0], thing.StateOf("prepare")["passed"]["by"]), ("passed", "history"))
        self.assertEqual(thing.FileOf("game_model"), thing.FileOf("build_model"))
        self.assertEqual(thing.Condition("place")[0], "passed")
        # Built again, its game's model is made after its review, like any other's.
        thing.Run("model", self.runners, only="build")
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.FileOf("game_model"), "modelling/drafts/crate/optimize/prop-crate.glb")
        self.assertEqual((thing.Condition("prepare")[0], thing.Condition("place")[0]), ("pending", "stale"))

    def test_an_object_older_than_its_brief_and_ideas_keeps_its_look(self):
        self.Older()
        data = ReadJson(self.path)
        for name in ("brief", "ideas"):
            del data["steps"][name]
        WriteJson(self.path, data)
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.StateOf("brief")["passed"]["by"], "history")
        self.assertEqual({thing.Condition(step)[0] for step in thing.Steps()}, {"passed"})

    def test_what_comes_after_the_views_reads_the_look_as_they_keep_it(self):
        from unittest import mock
        import runners
        self.ThroughLook()
        self.assertEqual(self.thing.FileOf("original"), self.thing.FileOf("look"))       # none is drawn yet
        drawn = []

        def Draw(thing, step, image, prompt, out, size, aspect, dry_run):
            drawn.append(image)
            Write(self.root, os.path.relpath(out, self.root).replace(os.sep, "/"), "a sheet")

        with mock.patch.object(runners, "Draw", Draw), mock.patch.object(runners, "CutViews", lambda thing: ["left"]), \
                mock.patch.object(runners, "SaveScaled", lambda source, target, half: shutil.copyfile(source, target) and (1, 1)):
            self.thing.Run("model", {"views": runners.Views}, only="views", spend=True)
        self.assertEqual(drawn, [self.thing.PathOf("look")])
        self.assertEqual(self.thing.FileOf("original"), self.thing.FileOf("views") + "/original.jpg")
        with open(self.thing.PathOf("original"), encoding="utf-8") as original, \
                open(self.thing.PathOf("look"), encoding="utf-8") as look:
            self.assertEqual(original.read(), look.read())
        for make in ("build", "review"):
            self.assertNotIn("look", self.thing.MadeOf(make)[0])
            self.assertIn("original", self.thing.MadeOf(make)[0])

    def test_a_record_of_views_build_and_review_is_read_as_one_model(self):
        # Format 2 kept the three as steps of their own: passed as long as each was, else as the first that was not.
        self.ThroughReview()
        data = ReadJson(self.path)
        model = data["steps"].pop("model")
        three = {make: {"status": "passed", "runs": 2, "notes": [], "why": "", "fingerprint": model["made"][make],
                        "passed": {"by": "user" if make == "review" else "numbers", "date": "2026-12-26"}} for make in MAKES}
        three["views"]["numbers"], three["build"]["numbers"] = {"layout": "x"}, {"tris": 900, "ngons": 0}
        three["review"]["numbers"] = {"angles": [[20.0, 10.0]]}
        three["review"]["passed"]["words"] = "olur"
        data["steps"].update(three)
        data["steps"]["game"] = data["steps"].pop("prepare")
        data["format"] = 2
        WriteJson(self.path, data)
        state = Object.Load("crate", self.root).StateOf("model")
        self.assertEqual((self.Condition("model"), state["runs"], state["passed"]["words"]), ("passed", 6, "olur"))
        self.assertEqual(state["numbers"], {"tris": 900, "ngons": 0, "sheet": {"layout": "x"}, "angles": [[20.0, 10.0]]})
        three["review"].update(status="rejected", why="daha sade", notes=[{"note": "daha sade", "open": True}])
        WriteJson(self.path, data)
        thing = Object.Load("crate", self.root)
        self.assertEqual((thing.Condition("model"), len(thing.OpenNotes("model"))), (("rejected", "daha sade"), 1))
        self.assertIsNone(thing.Unmade(["views", "build"]))           # what stood of it stands: nothing is drawn again
        thing.Run("model", self.runners, only="review")
        thing.Approve("model", "olur")
        self.assertEqual(self.Condition("model"), "passed")

    def test_a_format_the_pipeline_does_not_know_is_refused(self):
        data = ReadJson(self.path)
        data["format"] = 4
        WriteJson(self.path, data)
        with self.assertRaises(PipelineError):
            Object.Load("crate", self.root)

    def test_the_state_file_is_json_with_its_log(self):
        self.thing.Run("brief", self.runners)
        data = ReadJson(self.path)
        self.assertEqual(data["format"], 3)
        self.assertEqual([entry["event"] for entry in data["log"]], ["made", "run", "passed"])

    def test_files_follow_the_object(self):
        self.assertEqual(self.thing.FileOf("build_model"), "modelling/drafts/crate/build/prop-crate.glb")
        self.thing.data["files"]["sheet_full"] = "{drafts}/turn-01.jpg"
        self.assertEqual(self.thing.FileOf("sheet_full"), "modelling/drafts/crate/turn-01.jpg")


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
        whole.Run("brief", self.runners)
        # Two halves of another colour, so a cut shows which half it took.
        picture = Image.new("RGB", (200, 100), (200, 120, 60))
        picture.paste((40, 60, 200), (100, 0, 200, 100))
        path = os.path.join(whole.PathOf("ideas_folder"), "idea-01.jpg")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        picture.save(path)
        Write(self.root, whole.FileOf("ideas"), "gallery")
        whole.Approve("look", "", via="app", choice="idea-01")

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
        self.assertEqual((summary["parent"], summary["cut"], summary["next"]), ("yard", [100, 0, 200, 100], "look"))
        self.assertEqual([(row["step"], row["gate"]) for row in summary["steps"]],
                         [("look", "numbers"), ("model", "numbers"), ("prepare", "check"), ("place", "numbers")])
        self.assertEqual(part.FileOf("brief"), Object.Load("yard", self.root).FileOf("brief"))
        self.assertEqual(Object.Load("yard", self.root).Summary()["parts"], ["yard_shed"])
        part.Run("look", self.runners)
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Condition("look")[0], "passed")
        cut = Image.open(part.PathOf("look"))
        self.assertEqual(cut.size, (100, 100))
        self.assertGreater(cut.getpixel((50, 50))[2], 150)       # the blue half
        self.assertEqual(part.Summary()["next"], "model")

    def test_a_part_turns_stale_with_the_sets_look_or_its_cut(self):
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        part = Object.Load("yard_shed", self.root)
        part.data["cut"] = [0, 0, 100, 100]
        part.Save()
        condition, why = Object.Load("yard_shed", self.root).Condition("look")
        self.assertEqual(condition, "stale")
        self.assertIn("cut", why)
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("look")[0], "passed")
        from PIL import Image
        Image.new("RGB", (200, 100), (0, 0, 0)).save(Object.Load("yard", self.root).PathOf("look"))
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Condition("look")[0], "stale")
        self.assertEqual(part.Condition("model")[0], "pending")

    def test_a_sets_build_puts_its_parts_together(self):
        whole = Object.Load("yard", self.root)
        self.assertEqual((whole.Makes(), whole.MadeOf("build")), (list(MAKES), MAKES["build"]))    # one model until cut
        self.Part()
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.Steps(), ["brief", "look", "model", "prepare", "place"])
        self.assertEqual(whole.MadeOf("build")[0], ["assembly", "part:yard_shed:assembled_model"])
        self.assertEqual(Object.Load("yard_shed", self.root).Makes(), ["views", "build"])
        with self.assertRaises(PipelineError):
            whole.Run("model", self.runners, only="build")
        # A vehicle's parts go into the game with its set, by its rig; a character of parts is rigged whole.
        whole.data["kind"] = "vehicle"
        whole.Save()
        self.assertEqual(Object.Load("yard_shed", self.root).Steps(), ["look", "model", "prepare"])
        whole.data["kind"] = "character"
        whole.Save()
        whole = Object.Load("yard", self.root)
        game = STEPS[STEP_NAMES.index("prepare")]
        self.assertEqual((whole.Steps()[-2:], whole.OutputsOf(game)), (["prepare", "place"], ["rigged"]))
        self.assertEqual(Object.Load("yard_shed", self.root).OutputsOf(game), game.outputs)

    def test_a_parts_design_is_its_sets(self):
        self.Part()
        part = Object.Load("yard_shed", self.root)
        with self.assertRaises(PipelineError) as refused:
            part.Run("brief", self.runners)
        self.assertIn("it is its set's, yard", str(refused.exception))
        with self.assertRaises(PipelineError):
            part.Approve("look", "onay", choice="idea-01")

    def test_a_parts_pick_is_its_sets(self):
        # Its own record holds no pick; its ideas are the set's pictures, so the one shown is the set's.
        whole = Object.Load("yard", self.root)
        Write(self.root, whole.FileOf("ideas_folder") + "/idea-02.jpg", "idea 2")
        whole.Approve("look", "", via="app", choice="idea-02")
        self.Older("yard_shed")
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Chosen(), "idea-02")
        row = next(row for row in part.Summary()["steps"] if row["step"] == "look")
        self.assertEqual((row["choice"], row["ideas"]), ("idea-02", ["idea-01", "idea-02"]))

    def Older(self, name):
        """A part of the yard as it is made, its set's look a picture no longer."""
        path = Object.Load("yard", self.root).PathOf("look")
        from PIL import Image
        Image.new("RGB", (200, 100), (9, 9, 9)).save(path)
        whole = Object.Load("yard", self.root)
        whole.data["steps"]["look"]["fingerprint"]["look"] = whole.HashOf(path)
        whole.Save()
        self.Part()
        return Object.Load(name, self.root)

    def Through(self, name, last, tools, first="views"):
        """Walk an object's steps from first to last: each run by the fake tools, then checked or approved."""
        whole = Object.Load(name, self.root)
        steps = [make for step in whole.Steps() for make in (whole.Makes() if step == "model" else [step])]
        for step in steps[steps.index(first):steps.index(last) + 1]:
            thing = Object.Load(name, self.root)
            for key in ("sheet_prompt", "script", "measures", "kit", "kit_helpers"):
                if not os.path.exists(thing.PathOf(key)):
                    Write(self.root, thing.FileOf(key), "{}")
            if step in MAKES:
                thing.Run("model", tools.Runners(), only=step)
                if step != whole.Makes()[-1]:
                    continue
                step = "model"
            else:
                thing.Run(step, tools.Runners())
            thing = Object.Load(name, self.root)
            if thing.Condition(step)[0] != "passed":
                if thing.Gate(step) == "check":
                    thing.Check(step, "as drawn")
                else:
                    thing.Approve(step, "onay")

    def test_a_set_is_put_together_where_its_assembly_says(self):
        tools = FakeTools()
        self.Part()
        Object.CreatePart("yard", "yard_gate", "the yard's gate", (0, 0, 100, 100), (2.0, 0.2, 2.0), 1000, root=self.root)
        for part in ("yard_shed", "yard_gate"):
            Object.Load(part, self.root).Run("look", self.runners)
        self.Through("yard", "views", tools)
        whole = Object.Load("yard", self.root)
        with self.assertRaises(PipelineError) as refused:
            whole.Run("model", tools.Runners(), only="build")
        self.assertIn("yard_shed's model is pending", str(refused.exception))
        self.Through("yard_shed", "build", tools)
        self.Through("yard_gate", "build", tools)
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        whole.PlacePart("yard_gate", (-6.0, 3.5, 0.0))
        with self.assertRaises(PipelineError):
            whole.PlacePart("crate", (0, 0, 0))
        Object.Load("yard", self.root).Run("model", tools.Runners(), only="build")
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.MadeNow("build")[0], "passed")
        self.assertEqual(sorted(key for key in whole.StateOf("model")["made"]["build"] if key.startswith("part:")),
                         ["part:yard_gate:assembled_model", "part:yard_shed:assembled_model"])
        # A part built again, a new place, or a new part: the set is put together again.
        Object.Load("yard_gate", self.root).Run("model", tools.Runners(), only="build")
        self.assertEqual(Object.Load("yard", self.root).MadeNow("build")[0], "stale")
        Object.Load("yard", self.root).Run("model", tools.Runners(), only="build")
        Object.Load("yard", self.root).PlacePart("yard_gate", (-6.0, 3.0, 0.0))
        self.assertEqual(Object.Load("yard", self.root).MadeNow("build")[0], "stale")
        Object.Load("yard", self.root).Run("model", tools.Runners(), only="build")
        self.assertEqual(Object.Load("yard", self.root).MadeNow("build")[0], "passed")
        Object.CreatePart("yard", "yard_lamp", "the yard's lamp", (0, 0, 20, 20), (0.3, 0.3, 3.0), 500, root=self.root)
        condition, why = Object.Load("yard", self.root).MadeNow("build")
        self.assertEqual(condition, "stale")
        self.assertIn("yard_lamp", why)

    def test_a_part_is_cut_for_the_game_once_the_user_has_passed_its_set(self):
        tools = FakeTools()
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.Through("yard", "views", tools)
        self.Through("yard_shed", "build", tools)
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard_shed", self.root).Run("model", tools.Runners(), only="review")
        self.assertIn("its set is reviewed whole", str(refused.exception))
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard_shed", self.root).Run("prepare", tools.Runners())
        self.assertIn("yard's model is pending", str(refused.exception))
        Object.Load("yard", self.root).PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        self.Through("yard", "review", tools)
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard", self.root).Run("prepare", tools.Runners())
        self.assertIn("yard_shed's prepare is pending", str(refused.exception))
        with self.assertRaises(PipelineError):
            Object.Load("yard", self.root).Check("prepare", "as built")          # its parts' to check
        self.Through("yard_shed", "place", tools, first="prepare")
        self.Through("yard", "prepare", tools, first="prepare")
        whole = Object.Load("yard", self.root)
        self.assertEqual((whole.Condition("prepare")[0], whole.StateOf("prepare")["passed"]["by"]), ("passed", "parts"))
        self.assertEqual(whole.StateOf("prepare")["numbers"], {"parts": ["yard_shed"]})
        # A part made again after it was cut: the set is not placed with the model cut before.
        Object.Load("yard_shed", self.root).Run("model", tools.Runners(), only="build")
        Write(self.root, Object.Load("yard_shed", self.root).FileOf("build_model"), "made again")
        self.Through("yard_shed", "build", tools, first="build")
        self.Through("yard", "review", tools, first="build")
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard", self.root).Run("place", tools.Runners())
        self.assertIn("yard_shed's prepare is stale", str(refused.exception))
        self.Through("yard_shed", "place", tools, first="prepare")
        self.Through("yard", "place", tools, first="prepare")
        self.assertIsNone(Object.Load("yard", self.root).Summary()["next"])

    def test_a_character_of_parts_is_rigged_whole(self):
        tools = FakeTools()
        self.Part()
        whole = Object.Load("yard", self.root)
        whole.data["kind"] = "character"
        whole.Save()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.Through("yard", "views", tools)
        self.Through("yard_shed", "build", tools)
        self.Through("yard", "review", tools, first="build")
        self.Through("yard_shed", "prepare", tools, first="prepare")            # a part is checked with no rig of its own
        Object.Load("yard", self.root).Run("prepare", tools.Runners())
        condition, why = Object.Load("yard", self.root).Condition("prepare")
        self.assertEqual(condition, "failed")
        self.assertIn("rigged by the project's rig", why)
        whole = Object.Load("yard", self.root)
        whole.data["character"] = {"animated": "art/yard/animated.glb", "height": 1.7}
        whole.Save()
        Write(self.root, "art/yard/animated.glb", "rigged")
        Object.Load("yard", self.root).Run("prepare", tools.Runners())
        self.assertEqual(Object.Load("yard", self.root).Condition("prepare")[0], "passed")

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
            Object.Load(part, self.root).Run("look", self.runners)
        self.Through("yard", "views", tools)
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

        ran = {"build": runners.Build}
        with mock.patch.object(runners, "Call", Call), \
                mock.patch.object(runners, "Blender", lambda root: "blender"):
            whole.Run("model", ran, only="build")
        self.assertEqual(Object.Load("yard", self.root).MadeNow("build")[0], "passed")
        words = asked[0]
        self.assertTrue(words[words.index("--python") + 1].endswith("assemble.py"))
        with open(words[words.index("--assembly") + 1], encoding="utf-8") as file:
            self.assertEqual(json.load(file)["parts"], whole.Assembly())
        self.assertEqual([(words[at + 1], words[at + 2]) for at, word in enumerate(words) if word == "--part"],
                         [(part, Object.Load(part, self.root).PathOf("build_model")) for part in whole.Parts()])
        # A part built again, or moved, makes it stale.
        Object.Load("yard_gate", self.root).Run("model", FakeTools().Runners(), only="build")
        self.assertEqual(Object.Load("yard", self.root).MadeNow("build")[0], "stale")

    def test_a_part_stands_as_it_was_built_unless_it_is_put_elsewhere(self):
        whole = self.Yard(FakeTools())
        os.remove(whole.PathOf("assembly"))
        whole = Object.Load("yard", self.root)
        built = {"at": [0.0, 0.0, 0.0], "turn": 0.0}
        self.assertEqual((whole.Assembly(), whole.Placed()), ({"yard_gate": built, "yard_shed": built}, {}))
        whole.Run("model", FakeTools().Runners(), only="build")
        self.assertEqual(Object.Load("yard", self.root).MadeNow("build")[0], "passed")
        # Put somewhere after it was assembled, it is assembled again; the other stays as it was built.
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_gate", (1.0, 0.0, 0.0))
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.MadeNow("build")[0], "stale")
        self.assertEqual((whole.Assembly()["yard_gate"]["at"], whole.Assembly()["yard_shed"]), ([1.0, 0.0, 0.0], built))

    def test_a_part_stands_more_than_once(self):
        # The campus's forecourt side stands before each wing: one model, two places in the assembly.
        self.Part()
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (10.0, 8.83, 0.0))
        self.assertEqual(Object.Places(whole.Assembly()["yard_shed"]), [{"at": [10.0, 8.83, 0.0], "turn": 0.0}])
        whole.PlacePart("yard_shed", (-10.0, 8.83, 0.0), 180, again=True)
        places = Object.Places(Object.Load("yard", self.root).Assembly()["yard_shed"])
        self.assertEqual(places, [{"at": [10.0, 8.83, 0.0], "turn": 0.0}, {"at": [-10.0, 8.83, 0.0], "turn": 180.0}])
        # Without again its places are the one given; one place is written as before, a list only for more.
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (1.0, 2.0, 0.0))
        self.assertEqual(whole.Assembly()["yard_shed"], {"at": [1.0, 2.0, 0.0], "turn": 0.0})
        self.assertEqual(Object.Places(None), [])

    def test_a_part_with_a_picture_of_its_own(self):
        # The office campus's buildings were each drawn and approved alone: a part's look may be that picture.
        from PIL import Image
        picture = "tools/art/concepts/images/props/sheds/look-shed.jpg"
        os.makedirs(os.path.join(self.root, *picture.split("/")[:-1]), exist_ok=True)
        Image.new("RGB", (64, 48), (90, 140, 60)).save(os.path.join(self.root, *picture.split("/")))
        Object.CreatePart("yard", "yard_shed", "the yard's shed", None, (3.0, 2.0, 2.5), 4000, root=self.root,
                          look=picture)
        part = Object.Load("yard_shed", self.root)
        self.assertEqual((part.data["look_source"], part.data.get("cut")), (picture, None))
        self.assertEqual(part.InputsOf(STEPS[STEP_NAMES.index("look")]),
                         ["look_source"])
        self.assertEqual(part.FileOf("brief"), Object.Load("yard", self.root).FileOf("brief"))
        part.Run("look", self.runners)
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Condition("look")[0], "passed")
        with Image.open(part.PathOf("look")) as look:
            self.assertEqual(look.size, (64, 48))
        Image.new("RGB", (64, 48), (10, 10, 10)).save(os.path.join(self.root, *picture.split("/")))
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("look")[0], "stale")
        for wrong in ({"cut": (0, 0, 10, 10), "look": picture}, {"cut": None, "look": None},
                      {"cut": None, "look": "tools/art/no-such.jpg"}):
            with self.assertRaises(PipelineError):
                Object.CreatePart("yard", "yard_other", "x", wrong["cut"], (1, 1, 1), 500, root=self.root,
                                  look=wrong["look"])

    def test_an_object_designed_alone_is_taken_in_as_a_part(self):
        # The office's building was modelled alone before its campus became a set: its design stays its own.
        tools = FakeTools()
        office = Object.Create("office", "the office", "office", "prop-office", (16.0, 7.5, 9.0), 40000, root=self.root)
        Write(self.root, office.FileOf("brief"), "the office's own brief")
        office.Run("brief", tools.Runners())
        Write(self.root, office.FileOf("ideas_prompt"), "the office alone")
        Object.Load("office", self.root).Run("look", tools.Runners(), count=1)
        Object.Load("office", self.root).Approve("look", "", via="app", choice="idea-01")
        Object.Adopt("yard", "office", root=self.root)
        office = Object.Load("office", self.root)
        self.assertEqual((office.data["parent"], office.SetsDesign()), ("yard", False))
        self.assertEqual(office.FileOf("brief"), "modelling/objects/office/brief.md")
        self.assertEqual(office.Condition("look")[0], "passed")
        self.assertEqual([(name, office.Gate(name)) for name in office.Steps()],
                         [("brief", "numbers"), ("look", "user"), ("model", "numbers"), ("prepare", "check"),
                          ("place", "numbers")])
        office.Reject("brief", "a note of its own")                   # its design is its own: no refusal
        self.assertIn("office", Object.Load("yard", self.root).Parts())
        for set_name, name in (("office", "yard"), ("yard", "office"), ("yard", "yard")):
            with self.assertRaises(PipelineError):
                Object.Adopt(set_name, name, root=self.root)

    def test_a_sets_game_is_its_parts(self):
        # A set is placed as its parts, each by its own game: the set's waits for theirs, reads
        # the model each gives the game, and passes on them.
        import runners
        self.Part()
        Object.Load("yard", self.root).PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        game = STEPS[STEP_NAMES.index("prepare")]
        whole = Object.Load("yard", self.root)
        self.assertEqual((whole.OutputsOf(game), whole.InputsOf(game)), ([], ["part:yard_shed:game_model"]))
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(whole.FileOf("part:yard_shed:game_model"), shed.FileOf("game_model"))
        self.assertEqual(whole.PartsNotReady("prepare"), ["yard_shed's prepare is pending"])
        self.assertEqual(whole.Judge("prepare", {}), [])
        self.assertEqual(runners.Prepare(whole), {"parts": ["yard_shed"]})

    def SetWithJoints(self, tools, joints):
        """The yard with joints its parts meet, its views and its shed's checked."""
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        self.Joined(joints)
        self.Through("yard", "views", tools)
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
        # A build script that takes no joints is refused, and so is one that reports a joint off the set's.
        for numbers, said in (({"tris": 900, "ngons": 0}, "to read --match"),
                              ({"tris": 900, "ngons": 0, "match": {"kerb_height": 0.05, "bed_height": 0.02}},
                               "kerb_height: 0.05 where the set's joints say 0.06")):
            tools.numbers = numbers
            Object.Load("yard_shed", self.root).Run("model", tools.Runners(), only="build")
            condition, why = Object.Load("yard_shed", self.root).Condition("model")
            self.assertEqual(condition, "failed")
            self.assertIn(said, why)
        # Within the object's tolerance (5 mm) it passes, and its joints changed make it stale.
        tools.numbers = {"tris": 900, "ngons": 0, "match": {"kerb_height": 0.0585, "bed_height": 0.02}}
        Object.Load("yard_shed", self.root).Run("model", tools.Runners(), only="build")
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("model")[0], "passed")
        self.Joined({"kerb_height": 0.025, "bed_height": 0.02})
        condition, why = Object.Load("yard_shed", self.root).Condition("model")
        self.assertEqual(condition, "stale")
        self.assertIn("its set's joints", why)
        self.Joined([])
        with self.assertRaises(PipelineError):
            Object.Load("yard", self.root).Joints()

    def test_an_older_sets_joints_are_read_in_its_breakdown(self):
        self.Part()
        whole = Object.Load("yard", self.root)
        self.assertIsNone(whole.Joints())
        self.assertFalse(Object.Load("yard_shed", self.root).HasJoints())
        Write(self.root, whole.FileOf("breakdown"),
              "# the yard\n\n## Joints\n\n```json\n{\"kerb_height\": 0.06}\n```\n\nThe rest.\n")
        self.assertEqual(whole.Joints(), {"kerb_height": 0.06})

    def test_an_older_part_made_twice_stands_in_its_set_as_it_was_made_to_its_joints(self):
        # Before a part was built to its set's joints at once it was built as drawn, then again to the joints: the
        # second model is the one its set and its game took.
        tools = FakeTools()
        shed = self.SetWithJoints(tools, {"kerb_height": 0.06})
        data = ReadJson(os.path.join(Object.FolderOf(self.root, "yard_shed"), "object.json"))
        steps = data["steps"]
        old = {"look": steps["look"], "sheet": Passed(self.root, shed, {key: shed.FileOf(key) for key in (
            "look", "sheet_prompt", "sheet_full", "sheet")}, words="onay")}
        for name, keys in (("build", {}), ("bake", {"build_model": shed.FileOf("build_model")}),
                           ("review", {"build_model": shed.FileOf("build_model")}),
                           ("match", {"match_model": shed.FileOf("joined_model")}),
                           ("optimize", {"match_model": shed.FileOf("joined_model"),
                                         "optimize_model": "modelling/drafts/yard-shed/optimize/prop-yard-shed.glb"})):
            for path in keys.values():
                Write(self.root, path, path)
            old[name] = Passed(self.root, shed, keys, words="olur")
        old["build"]["numbers"] = {"tris": 900, "ngons": 0}
        path = os.path.join(Object.FolderOf(self.root, "yard_shed"), "object.json")
        WriteJson(path, dict(data, format=1, steps=old, log=[]))
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(shed.FileOf("assembled_model"), "modelling/drafts/yard-shed/match/prop-yard-shed.glb")
        self.assertEqual((shed.Condition("model")[0], shed.Condition("prepare")[0]), ("passed", "passed"))
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.FileOf("part:yard_shed:assembled_model"), shed.FileOf("joined_model"))
        # Built again, it is built to the joints at once.
        for key in ("script", "measures", "kit", "kit_helpers"):
            Write(self.root, shed.FileOf(key), "{}")
        tools.numbers = {"tris": 900, "ngons": 0, "match": {"kerb_height": 0.06}}
        shed.Run("model", tools.Runners(), only="build")
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual((shed.FileOf("assembled_model"), shed.Condition("model")[0], shed.Condition("prepare")[0]),
                         (shed.FileOf("build_model"), "passed", "pending"))

    def test_a_set_is_placed_as_its_parts(self):
        # The user, 2026-12-06: "tek parÃ§a olmasÄ± yerine, diÄŸer parÃ§alarÄ±n birleÅŸimi olsun".
        import runners
        self.Part()
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        whole.PlacePart("yard_shed", (-4.0, 1.0, 0.0), 270, again=True)
        place = STEPS[STEP_NAMES.index("place")]
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.OutputsOf(place), [])
        self.assertEqual(whole.InputsOf(place), ["review", "assembly", "part:yard_shed:asset"])
        shed = Object.Load("yard_shed", self.root)
        Write(self.root, shed.FileOf("asset"), "the shed's model")
        numbers = runners.Place(whole)
        self.assertEqual(numbers, {"parts": [{"name": "yard_shed", "asset": shed.FileOf("asset"), "places": 2}],
                                   "models": 1, "objects": 2})
        self.assertFalse(os.path.exists(whole.PathOf("asset")))
        crate = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.assertEqual(crate.OutputsOf(place), ["asset"])

    def test_wrong_parts_are_refused(self):
        for cut in ((0, 0, 300, 100), (50, 0, 40, 100), (0, 0, 1)):
            with self.assertRaises(PipelineError):
                self.Part(cut)
        self.Part()
        with self.assertRaises(PipelineError):
            Object.CreatePart("yard_shed", "yard_door", "a door", (0, 0, 10, 10), (1, 0.1, 2), 500, root=self.root)
        with self.assertRaises(PipelineError):
            self.Part()
        bare = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        with self.assertRaises(PipelineError):
            Object.CreatePart(bare.name, "crate_lid", "its lid", (0, 0, 10, 10), (1, 0.5, 0.1), 500, root=self.root)


class SheetViewTests(unittest.TestCase):
    """sheetviews.py's reading of a sheet's views, on a sheet drawn here, without Blender (the plot stake's lit lens,
    plan G84)."""

    BACKGROUND = (205, 201, 198)

    def Sheet(self):
        """Six cells, three by two: in each elevation a dark stake standing on its ground at row 400 (or 850) and,
        over it from row 80 (530), a lit lamp: a pale lavender rim round a paler, nearly colourless glowing middle,
        crossed near its top by a dark ring (where a box read by difference alone would begin); and a pale highlight
        on the stake.  In the plan a dark disc."""
        import numpy
        from PIL import Image
        pixels = numpy.zeros((900, 1500, 3), dtype=numpy.uint8)
        pixels[:, :] = self.BACKGROUND
        for row, column in ((0, 0), (0, 1), (0, 2), (1, 0), (1, 2)):
            x, y = 500 * column + 250, 450 * row
            pixels[y + 200:y + 400, x - 20:x + 20] = (60, 60, 60)
            pixels[y + 80:y + 200, x - 25:x + 25] = (220, 160, 230)
            pixels[y + 94:y + 200, x - 11:x + 11] = (240, 225, 228)
            pixels[y + 100:y + 116, x - 25:x + 25] = (150, 75, 140)
            pixels[y + 250:y + 262, x - 6:x + 6] = (225, 215, 215)
        yy, xx = numpy.mgrid[0:900, 0:1500]
        pixels[(yy - 675) ** 2 + (xx - 750) ** 2 < 60 ** 2] = (60, 60, 60)
        return Image.fromarray(pixels)

    def test_a_lit_lamp_at_the_top_is_inside_the_view_and_its_scale(self):
        import sheetviews
        views = sheetviews.Calibrate(self.Sheet(), (0.12, 0.12, 1.0))
        for view in ("front", "left", "back", "right"):
            x0, y0, x1, y1 = views[view]["box"]
            self.assertLessEqual(abs(y0 % 450 - 80), 1, view)
            self.assertAlmostEqual(views[view]["pixelsPerMetre"], 320.0, delta=2.0)

    def test_a_lamps_glow_and_a_pale_highlight_inside_an_elevation_are_no_holes(self):
        import sheetviews
        front = sheetviews.Calibrate(self.Sheet(), (0.12, 0.12, 1.0))["front"]
        origin_x, origin_y = front["origin"]
        self.assertTrue(front["mask"][256 - origin_y, 250 - origin_x])
        for row in (86, 150, 190):
            self.assertTrue(front["mask"][row - origin_y, 250 - origin_x], row)

    def test_an_opening_the_background_shows_through_stays_open(self):
        import numpy
        import sheetviews
        mask = numpy.zeros((60, 60), dtype=bool)
        mask[10:50, 10:50] = True
        for hole in ((slice(14, 20), slice(14, 20)), (slice(14, 20), slice(40, 46)),
                     (slice(40, 46), slice(14, 20)), (slice(40, 46), slice(40, 46))):
            mask[hole] = False
        lighter = numpy.full((60, 60), -300)
        coloured = numpy.zeros((60, 60))
        lighter[14:20, 14:20] = 40       # a highlight, lighter than the background
        coloured[14:20, 40:46] = 60      # a lamp's glow, coloured
        lighter[40:46, 14:20] = -40      # the background in a rack's shadow
        lighter[40:46, 40:46] = 3        # the background seen through a handle
        filled = sheetviews.FilledPale(mask, lighter, coloured)
        self.assertTrue(filled[14:20, 14:20].all())
        self.assertTrue(filled[14:20, 40:46].all())
        self.assertFalse(filled[40:46, 14:20].any())
        self.assertFalse(filled[40:46, 40:46].any())

    def test_where_the_model_was_laid_is_kept_in_the_sheets_pixels(self):
        import numpy
        import sheetviews
        mask = numpy.zeros((100, 200), dtype=bool)
        mask[20:60, 30:130] = True
        view = {"mask": mask, "box": (530, 320, 630, 360), "origin": (500, 300), "ground": 60, "turned": False}
        _, _, scale, laid = sheetviews.Place(view, numpy.pad(numpy.ones((40, 100), dtype=bool), 10))
        self.assertEqual(scale, 1.0)
        self.assertEqual(laid, {"x": 530, "y": 320, "width": 100, "height": 40, "turns": 0})

    def test_a_plan_drawn_turned_is_laid_turned(self):
        import numpy
        import sheetviews
        mask = numpy.zeros((100, 200), dtype=bool)
        mask[30:70, 50:150] = True
        view = {"mask": mask, "box": (550, 330, 650, 370), "origin": (500, 300), "ground": None, "turned": True}
        _, _, _, laid = sheetviews.Place(view, numpy.ones((100, 40), dtype=bool))
        self.assertIn(laid["turns"], (1, 3))
        # The plan is fitted in scale too (to within its steps of 1 %).
        self.assertLessEqual(abs(laid["width"] - 100) + abs(laid["height"] - 40), 3)
        self.assertLessEqual(abs(laid["x"] - 550) + abs(laid["y"] - 330), 3)


class ViewFindingTests(unittest.TestCase):
    """The sheet's views found by review-sheet.py and calibrated by sheetviews.py, on a drawn stand-in: a mast with a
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

    def test_a_thin_part_is_in_the_view_and_a_label_is_not(self):
        import sheetviews
        sheet = self.Sheet()
        boxes, _ = sheetviews.SheetViews(sheet)
        front = boxes[0]
        self.assertEqual((front[1], front[3]), (40, 501))
        views = sheetviews.Calibrate(sheet, [0.4, 0.4, 2.3])
        self.assertEqual((views["front"]["box"][1], views["front"]["box"][3]), (40, 501))
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 461 / 2.3, places=3)

    def test_a_thin_parts_pixels_are_in_the_outline(self):
        # An antenna 4 px wide is lost in the outline's opening; the light opening that found it keeps it there, or
        # the model's antenna would lie far off a sheet with none (the crew post's left and back views, Sands' G82).
        import sheetviews
        views = sheetviews.Calibrate(self.Sheet(antenna=4), [0.4, 0.4, 2.3])
        front = views["front"]
        left, top = front["origin"]
        self.assertEqual(front["box"][1], 40)
        self.assertTrue(front["mask"][90 - top, 297 - left])

    def test_a_floating_head_is_part_of_its_view(self):
        # Sands' Sand Officer (D251): a round head drawn over its body with a band of background between them, the
        # heads of a row of views level, on a plain background and on a shaded one. Each view is the whole figure,
        # and its scale its whole height.
        import sheetviews
        from PIL import Image, ImageDraw
        for shaded in (False, True):
            sheet = Image.new("RGB", (3000, 1700), (214, 213, 212))
            draw = ImageDraw.Draw(sheet)
            if shaded:
                for x in range(0, 3000, 2):
                    draw.line([(x, 0), (x, 1699)], fill=(214 - x // 300, 213 - x // 300, 212 - x // 300))
            for row in range(2):
                for column in range(3):
                    middle, top = column * 1000 + 500, row * 850
                    draw.ellipse([middle - 90, top + 60, middle + 90, top + 240], fill=(40, 90, 200))     # the head
                    draw.rectangle([middle - 60, top + 270, middle + 60, top + 760], fill=(40, 90, 200))  # the body, 30 rows under
            boxes, _ = sheetviews.SheetViews(sheet)
            self.assertEqual(len(boxes), 6)
            for box in boxes:
                self.assertLessEqual(box[1] % 850, 61, msg=str((shaded, box)))
                self.assertGreaterEqual(box[3] % 850, 760, msg=str((shaded, box)))
            views = sheetviews.Calibrate(sheet, [0.3, 0.3, 1.75])
            self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 701 / 1.75, delta=2.0)
            self.assertAlmostEqual(views["right"]["pixelsPerMetre"], 701 / 1.75, delta=2.0)

    def test_a_view_its_set_hides_is_left_out(self):
        # Sands' Sand Officer's eyes, cut from their set's sheet: the head hides them from behind, so the back's cell
        # is empty. Read as it is, the sheet is refused; with the back hidden, every other view is read as before.
        import sheetviews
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

    def test_the_review_renders_the_views_left_out_of_the_sheet(self):
        # The Sand Officer's eyes: read on the front and the sides alone, their back and plan hidden. The
        # review renders every view, the hidden ones from their own directions, and turns its three-quarter view
        # to the side the left view (or, with it left out, the right one) is seen from.
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "review-sheet.py")
        with open(path, encoding="utf-8") as file:
            source = file.read()
        namespace = {"__name__": "review_sheet_test"}
        exec(compile(source.replace("\nMain()\n", "\n"), path, "exec"), namespace)
        directions, laid = namespace["DIRECTIONS"], namespace["LaidDirections"]
        found = laid({"views": {"front": {"seen_from": "front"}, "left": {"seen_from": "left"},
                                    "right": {"seen_from": "right"}}})
        self.assertEqual(sorted(found), sorted(directions))
        self.assertEqual(found["back"], directions["back"])
        swapped = laid({"views": {"front": {"seen_from": "front"}, "right": {"seen_from": "left"}}})
        self.assertEqual(swapped["right"], directions["left"])
        self.assertEqual(swapped["threequarter"][0][0], -found["threequarter"][0][0])

    def test_a_flat_object_takes_its_scale_from_its_width(self):
        # The forecourt's water slab (Sands' G86): 9 m long, 0.3 m high, drawn a little thick on its long views.
        import sheetviews
        from PIL import Image, ImageDraw
        sheet = Image.new("RGB", (2700, 900), (214, 213, 212))
        draw = ImageDraw.Draw(sheet)
        for row, column in ((0, 0), (0, 1), (0, 2), (1, 0), (1, 1), (1, 2)):
            left, top = column * 900, row * 450
            if row == 0 and column in (0, 2) or row == 1 and column == 1:
                draw.rectangle([left + 90, top + 200, left + 809, top + 225], fill=(60, 64, 66))      # 720 x 26 px
            else:
                draw.rectangle([left + 322, top + 200, left + 577, top + 225], fill=(60, 64, 66))     # an end
        views = sheetviews.Calibrate(sheet, [9.0, 3.2, 0.3])
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 720 / 9.0, delta=1.0)
        self.assertAlmostEqual(views["right"]["pixelsPerMetre"], 256 / 3.2, delta=1.0)


def SixViewSheet(folder, name, arms):
    """Six cells, three by two: in each elevation and the three-quarter view a dark figure 300 pixels high standing on
    row 400 (850), and across the front and back a bar for its arms, arms pixels to each side of its middle; in the
    plan a disc."""
    import numpy
    from PIL import Image
    pixels = numpy.zeros((900, 1500, 3), dtype=numpy.uint8)
    pixels[:, :] = (205, 201, 198)
    for row, column in ((0, 0), (0, 1), (0, 2), (1, 0), (1, 2)):
        x, y = 500 * column + 250, 450 * row
        pixels[y + 100:y + 400, x - 30:x + 30] = (40, 90, 160)
        if column != 1 and row == 0:
            pixels[y + 180:y + 200, x - arms:x + arms] = (40, 90, 160)
    yy, xx = numpy.mgrid[0:900, 0:1500]
    pixels[(yy - 675) ** 2 + (xx - 750) ** 2 < 60 ** 2] = (40, 90, 160)
    path = os.path.join(folder, name)
    Image.fromarray(pixels).save(path)
    return path


class EightViewSheetTests(unittest.TestCase):
    """The sheet drawn since 2026-12-20 (modelling-pipeline.md D11, Sands' Observer body, whose top plan came out in
    perspective three times): eight views in four columns, the bottom plan among them, read beside the six-view
    sheets drawn before it."""

    BACKGROUND = (205, 201, 198)

    def Sheet(self, folder, name, shaded=False):
        """Eight cells, four by two, 400 by 450 pixels: in each elevation and the two three-quarter views a dark
        figure 60 pixels wide and 300 high standing on row 400 (850), across the front and back a bar for its arms
        90 pixels to each side of its middle; in the top plan and the bottom plan a disc 120 across, as
        SheetAgainstSetTests' six-view sheet draws the same figure."""
        import numpy
        from PIL import Image
        pixels = numpy.zeros((900, 1600, 3), dtype=numpy.uint8)
        pixels[:, :] = self.BACKGROUND
        if shaded:
            pixels[:, :] -= (numpy.arange(1600) // 160).astype(numpy.uint8)[None, :, None]
        yy, xx = numpy.mgrid[0:900, 0:1600]
        for row in range(2):
            for column in range(4):
                x, y = 400 * column + 200, 450 * row
                if row == 1 and column < 2:
                    pixels[(yy - (y + 225)) ** 2 + (xx - x) ** 2 < 60 ** 2] = (40, 90, 160)
                    continue
                pixels[y + 100:y + 400, x - 30:x + 30] = (40, 90, 160)
                if row == 0 and column in (0, 2):
                    pixels[y + 180:y + 200, x - 90:x + 90] = (40, 90, 160)
        path = os.path.join(folder, name)
        Image.fromarray(pixels).save(path)
        return path

    def test_eight_views_found_apart_are_the_eight_view_sheets(self):
        import sheetviews
        from PIL import Image
        with tempfile.TemporaryDirectory() as folder:
            sheet = Image.open(self.Sheet(folder, "sheet.png")).convert("RGB")
        boxes, _ = sheetviews.SheetViews(sheet)
        self.assertEqual(sheetviews.ViewsOf(boxes), ["front", "left", "back", "right", "top", "bottom", "threequarter",
                                                  "rearquarter"])
        # The bottom plan's disc, round (600, 675), 60 across each way.
        self.assertEqual(boxes[5], (541, 616, 660, 735))
        views = sheetviews.Calibrate(sheet, (1.8, 0.6, 3.0))
        self.assertEqual(sorted(views), ["back", "bottom", "front", "left", "right", "top"])
        # The bottom plan is read as the top plan is: no ground line, its scale its width over the object's length.
        for plan in ("top", "bottom"):
            self.assertIsNone(views[plan]["ground"])
            self.assertAlmostEqual(views[plan]["pixelsPerMetre"], 119 / 1.8, delta=1.5)
        self.assertAlmostEqual(views["right"]["pixelsPerMetre"], 100.0, delta=1.0)

    def test_an_eight_view_sheet_read_by_its_cells_needs_its_layout(self):
        # A view hidden (or a background too shaded to find the views apart) has the sheet read cell by cell: in
        # four columns when its layout says so, the bottom plan's cell left out when its set hides it.
        import sheetviews
        from PIL import Image
        with tempfile.TemporaryDirectory() as folder:
            sheet = Image.open(self.Sheet(folder, "sheet.png", shaded=True)).convert("RGB")
        boxes, _ = sheetviews.SheetViews(sheet, ["bottom"], "4x2")
        self.assertEqual(len(boxes), 8)
        self.assertIsNone(boxes[5])
        self.assertTrue(all(box is not None for index, box in enumerate(boxes) if index != 5))
        self.assertEqual((boxes[3][0], boxes[3][2]), (1370, 1430))
        views = sheetviews.Calibrate(sheet, (1.8, 0.6, 3.0), hidden=["bottom"], layout="4x2")
        self.assertEqual(sorted(views), ["back", "front", "left", "right", "top"])
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 100.0, delta=1.0)

    def test_a_six_view_sheet_is_read_as_it_always_was(self):
        # Every sheet drawn before 2026-12-20, with no layout recorded: six views, no bottom plan.
        import sheetviews
        from PIL import Image
        with tempfile.TemporaryDirectory() as folder:
            sheet = Image.open(SixViewSheet(folder, "set.png", 90)).convert("RGB")
        boxes, _ = sheetviews.SheetViews(sheet)
        self.assertEqual(sheetviews.ViewsOf(boxes), ["front", "left", "back", "right", "top", "threequarter"])
        self.assertEqual(sorted(sheetviews.Calibrate(sheet, (1.8, 0.6, 3.0), layout="3x2")),
                         ["back", "front", "left", "right", "top"])

    def test_an_older_prompt_keeps_the_layout_it_asked_for(self):
        import runners
        with tempfile.TemporaryDirectory() as folder:
            old = os.path.join(folder, "sheet.txt")
            for said, layout in (("Top row: front elevation, left side elevation ... top plan view, bottom plan view, "
                                  "three-quarter view", "4x2"),
                                 ("Layout: six separate views ... Bottom row: right side elevation, top plan view, "
                                  "three-quarter view from the front and slightly above.", "3x2")):
                with open(old, "w", encoding="utf-8") as file:
                    file.write(said)
                self.assertEqual(runners.SheetLayout(old), layout)

    def test_the_review_renders_the_bottom_plan_and_the_back_three_quarter_view(self):
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "review-sheet.py")
        with open(path, encoding="utf-8") as file:
            source = file.read()
        namespace = {"__name__": "review_sheet_test"}
        exec(compile(source.replace("\nMain()\n", "\n"), path, "exec"), namespace)
        for directions in (namespace["DIRECTIONS"], namespace["VEHICLE_DIRECTIONS"]):
            self.assertTrue(all(view in directions for _, views in namespace["LAYOUTS"].values() for view in views))
            self.assertEqual(directions["bottom"], ((0.0, 0.0, -1.0), (0.0, 1.0, 0.0)))
            (x, y, z), _ = directions["threequarter"]
            self.assertEqual(directions["rearquarter"][0], (-x, -y, z))
        found = namespace["LaidDirections"]({"views": {"front": {"seen_from": "front"},
                                                           "left": {"seen_from": "right"}}})
        self.assertEqual(found["rearquarter"][0][0], -found["threequarter"][0][0])
        self.assertEqual(found["rearquarter"][0][1], -found["threequarter"][0][1])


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

    def Wing(self):
        return Object.Create("wing", "the wing", "wing", None, (0.22, 0.03, 0.13), root=self.root)

    def Said(self, thing, **said):
        import pipeline
        thing.data["look"] = dict(self.LOOK, **said)
        pipeline.Prompt(thing, "views", force=True)
        with open(thing.PathOf("sheet_prompt"), encoding="utf-8") as file:
            return file.read()

    def test_the_views_are_the_ones_that_matter_for_the_object(self):
        import runners
        thing = self.Wing()
        said = self.Said(thing)
        self.assertIn("Three separate views of that one object", said)
        self.assertIn("\n- front elevation (looking at its nozzle)\n- left side elevation\n- back elevation\n", said)
        self.assertEqual(runners.SheetLayout(thing.PathOf("sheet_prompt")), "front,left,back")
        said = self.Said(thing, views=["left", "bottom"], left="the panel's thin edge; the arm is hidden behind it.",
                         bottom="  ")
        self.assertIn("Two separate views", said)
        self.assertIn("\n- left side elevation (the panel's thin edge; the arm is hidden behind it)\n- bottom plan view: "
                      "its underside", said)
        self.assertIn("a plan stands on no ground", said)
        self.assertNotIn("front elevation", said)
        self.assertNotIn("{", said)
        self.assertEqual(runners.SheetLayout(thing.PathOf("sheet_prompt")), "left,bottom")

    def test_more_than_three_views_are_refused(self):
        thing = self.Wing()
        for wrong in (["front", "left", "back", "top"], ["left", "left"], ["threequarter"], ["top"], "left", [1]):
            with self.assertRaises(PipelineError, msg=str(wrong)):
                self.Said(thing, views=wrong)
        with self.assertRaises(PipelineError):
            self.Said(thing, views=["left"], left=["the thin edge"])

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


class NoGroundBandTests(unittest.TestCase):
    """No band at the ground is left out of a view since 2026-12-21 (modelling-pipeline.md D14): 50 mm by default, it
    hid most of a small part's height, and the Observer lamp's left box stopped short of its glowing face."""

    BACKGROUND = (205, 201, 198)

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name

    def tearDown(self):
        import project
        project._ACTIVE[:] = []
        self.folder.cleanup()

    def test_a_part_wide_at_its_foot_is_read_whole(self):
        # A lamp 7 cm high drawn 70 pixels high (1000 pixels a metre): a narrow body 20 wide over a foot 60 wide and
        # 20 high, in every elevation of an eight-view sheet. The foot sets the box's width; the old band, 50 mm,
        # was 50 of its 70 rows, and read the box 20 wide.
        import sheetviews
        import numpy
        from PIL import Image
        pixels = numpy.zeros((900, 1600, 3), dtype=numpy.uint8)
        pixels[:, :] = self.BACKGROUND
        for column in range(4):
            x = 400 * column + 200
            pixels[330:380, x - 10:x + 10] = (40, 90, 160)
            pixels[380:400, x - 30:x + 30] = (40, 90, 160)
        for column in range(4):
            x = 400 * column + 200
            pixels[645:705, x - 30:x + 30] = (40, 90, 160)
        views = sheetviews.Calibrate(Image.fromarray(pixels), (0.06, 0.06, 0.07), layout="4x2")
        for view in ("front", "left", "back", "right"):
            x0, _, x1, _ = views[view]["box"]
            self.assertEqual(x1 - x0, 60, view)

    def test_a_caller_still_giving_the_band_is_refused(self):
        import sheetviews
        from PIL import Image
        with self.assertRaises(TypeError):
            sheetviews.Calibrate(Image.new("RGB", (1600, 900), self.BACKGROUND), (1.0, 1.0, 1.0), 50.0)

    def test_an_object_has_no_band_and_an_old_one_is_read_by_nothing(self):
        thing = Object.Create("lamp", "the lamp", "lamp", None, (0.07, 0.06, 0.07), 1000, root=self.root)
        self.assertNotIn("ground_mm", thing.data)
        thing.data["ground_mm"] = 50.0
        thing.Save()
        self.assertEqual(Object.Load("lamp", self.root).data["ground_mm"], 50.0)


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

    def test_list_reject_and_approve_answer_json(self):
        listed = self.Answer("list", "--json")
        self.assertEqual([item["name"] for item in listed["objects"]], ["crate"])
        self.assertEqual(listed["objects"][0]["next"], "brief")
        noted = self.Answer("reject", "crate", "brief", "--note", "daha sade", "--json")
        self.assertEqual((noted["condition"], noted["open_notes"]), ("rejected", ["daha sade"]))
        written = self.Answer("run", "crate", "brief", "--json")
        self.assertEqual((written["condition"], written["passed"]["by"], written["open_notes"], written["next"]),
                         ("passed", "numbers", [], "look"))
        self.Ideas()
        passed = self.Answer("approve", "crate", "look", "--choice", "idea-01", "--words", "tamam", "--via", "editor",
                             "--json")
        self.assertEqual((passed["condition"], passed["passed"]["words"], passed["passed"]["via"], passed["next"]),
                         ("passed", "tamam", "editor", "model"))
        thing = Object.Load("crate", self.root)
        for key in ("sheet_prompt", "sheet_full", "sheet"):
            Write(self.root, thing.FileOf(key))
        with self.assertRaises(PipelineError):
            self.Answer("approve", "crate", "model", "--words", "tamam", "--json")
        with self.assertRaises(PipelineError):
            self.Answer("check", "crate", "model", "--why", "every side is there", "--json")

    def Ideas(self):
        """One idea drawn for the crate, as its look's run leaves it."""
        thing = Object.Load("crate", self.root)
        for path in (thing.FileOf("ideas_prompt"), thing.FileOf("ideas"), thing.FileOf("ideas_folder") + "/idea-01.jpg"):
            Write(self.root, path)

    def test_the_editors_panel_reads_the_project_and_one_object(self):
        # The modelling panel's two readings (modelling-pipeline M4 a): the list with the folder each object is read
        # in, the project's own (D9), and everything shown of one, its log and its steps' notes with it.
        listed = self.Answer("list", "--json")
        self.assertEqual([(item["name"], item["next"], item["where"]["root"]) for item in listed["objects"]],
                         [("crate", "brief", os.path.abspath(self.root))])
        self.Answer("reject", "crate", "brief", "--note", "daha sade", "--json")
        shown = self.Answer("detail", "crate")
        self.assertEqual((shown["name"], shown["next"], shown["where"]["root"], shown["part_rows"]),
                         ("crate", "brief", os.path.abspath(self.root), []))
        brief = next(row for row in shown["steps"] if row["step"] == "brief")
        self.assertEqual(([note["note"] for note in brief["notes"]], brief["free"]), (["daha sade"], True))
        self.assertEqual(shown["log"][-1]["event"], "rejected")
        with self.assertRaises(PipelineError):
            self.Answer("detail", "barrel")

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

    def test_the_list_names_each_objects_newest_model(self):
        # M6: the node shows the model as it is now, the build's, else the one placed in the game, and none before.
        def Model():
            return self.Answer("list", "--json")["objects"][0].get("model")
        self.assertIsNone(Model())
        thing = Object.Load("crate", self.root)
        Write(self.root, thing.FileOf("asset"), "glb")
        self.assertEqual(Model()["path"], thing.FileOf("asset"))
        Write(self.root, thing.FileOf("build_model"), "glb")
        model = Model()
        self.assertEqual(model["path"], thing.FileOf("build_model"))
        self.assertEqual(model["version"], int(os.path.getmtime(thing.PathOf("build_model"))))
        # The game's own, once there.
        Write(self.root, thing.FileOf("game_model"), "glb")
        self.assertEqual(Model()["path"], thing.FileOf("game_model"))

    def test_another_worktree_of_the_repository_is_not_read(self):
        # D9 (the user, 2026-12-09): the panel shows the open project's own objects; one made in another worktree of
        # its repository is not listed, shown or a name taken until its branch is merged.
        import shutil
        import subprocess
        if shutil.which("git") is None:
            self.skipTest("no git")
        def Git(*arguments):
            subprocess.run(["git", "-C", self.root, "-c", "user.name=test", "-c", "user.email=test@example.com"]
                           + list(arguments), check=True, capture_output=True)
        Git("init", "-q")
        Git("add", "-A")
        Git("commit", "-q", "-m", "crate")
        other = tempfile.TemporaryDirectory()
        self.addCleanup(other.cleanup)
        elsewhere = os.path.join(other.name, "barrel-work")
        Git("worktree", "add", "-q", "-b", "barrel-work", elsewhere)
        Object.Create("barrel", "the barrel", "barrel", "prop-barrel", (0.6, 0.6, 0.9), 1200, root=elsewhere)
        self.assertEqual([item["name"] for item in self.Answer("list", "--json")["objects"]], ["crate"])
        with self.assertRaises(PipelineError):
            self.Answer("detail", "barrel")
        import contextlib
        import io
        import pipeline
        with contextlib.redirect_stdout(io.StringIO()):
            pipeline.Main(["--project", self.root, "new", "barrel", "--title", "a barrel of its own", "--size", "0.5",
                           "0.5", "0.8", "--budget", "900", "--panel"])
        self.assertTrue(os.path.isfile(os.path.join(Object.FolderOf(self.root, "barrel"), "object.json")))
        Git("worktree", "remove", "--force", elsewhere)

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
        with mock.patch.object(runners, "Call", Call), mock.patch.object(runners, "ReviewViews", lambda *a, **k: []), \
                mock.patch.object(runners, "Blender", lambda root: "blender"):
            thing.data.pop("budget", None)
            numbers = runners.Prepare(thing)
            with open(thing.PathOf("game_model"), encoding="utf-8") as file:
                self.assertEqual(file.read(), "full")
            self.assertEqual((numbers["tris"], numbers["full_tris"], len(ran)), (250000, 250000, 1))
            self.assertEqual(thing.Judge("prepare", numbers), [])
            thing.data["budget"] = 800
            numbers = runners.Prepare(thing)
            with open(thing.PathOf("game_model"), encoding="utf-8") as file:
                self.assertEqual(file.read(), "cut")
            self.assertEqual((numbers["tris"], numbers["full_tris"]), (700, 250000))
            self.assertIn("800", ran[1])
            # Its maps are as large as its script makes them, unless object.json says a size.
            self.assertFalse({"--size", "--nobake"} & set(ran[1]))
            thing.data["texture"] = 512
            runners.Prepare(thing)
            self.assertEqual(ran[3][ran[3].index("--size") + 1], "512")

    def test_the_step_map_is_told_as_boxes_and_they_are_moved(self):
        # Each step a box, its ports what it makes and what it reads that another makes, its places in steps-map.json.
        import maps
        thing = Object.Load("crate", self.root)
        rows = {row["id"]: row for row in maps.Steps(thing)}
        self.assertEqual(list(rows), list(thing.Steps()))
        self.assertEqual([port["port"] for port in rows["model"]["makes"]],
                         ["original", "sheet_full", "sheet", "build_stats", "build_model", "review"])
        self.assertIn({"port": "look", "from": "look", "kind": "image"}, rows["model"]["reads"])
        self.assertIn({"port": "review", "from": "model", "kind": "image"}, rows["prepare"]["reads"])
        self.assertEqual({row["at"] is None for row in rows.values()}, {True})
        path = thing.FileOf("steps_map")
        self.assertEqual(self.Answer("steps-map", "crate", "--id", "prepare", "--at", "40", "12.04", "--json"),
                         {"moved": ["prepare"], "at": {"prepare": [40.0, 12.0]}, "object": "crate", "map": path})
        self.assertEqual(next(row["at"] for row in maps.Steps(thing) if row["id"] == "prepare"), [40.0, 12.0])
        self.Answer("steps-map", "crate", "--places", '{"look": [0, 0], "model": [96, 0]}', "--json")
        self.assertEqual(sorted(maps.Read(thing.PathOf("steps_map"))), ["look", "model", "prepare"])
        for wrong in (["--id", "nothing", "--at", "0", "0"], ["--id", "look"], ["--places", "no"],
                      ["--places", '{"look": [0]}'], ["--at", "1", "2"]):
            with self.assertRaises(PipelineError, msg=str(wrong)):
                self.Answer("steps-map", "crate", *wrong, "--json")
        self.assertEqual(self.Answer("steps-map", "crate", "--auto", "--json")["at"], {})
        self.assertFalse(os.path.exists(thing.PathOf("steps_map")))

    def test_a_place_is_scaled_turned_moved_and_then_mirrored(self):
        import placing

        def Carried(matrix, point):
            return [round(sum(matrix[row][column] * point[column] for column in range(3)) + matrix[row][3], 6)
                    for row in range(3)]

        # A quarter turn about up carries across into deep; twice the size; then to its place.
        self.assertEqual(Carried(placing.Matrix([1.0, 2.0, 3.0], 90, 2.0), [0.1, 0.0, 0.0]), [1.0, 2.2, 3.0])
        # Three turns are about x, then y, then z: up goes to deep's other side, then stays.
        self.assertEqual(Carried(placing.Matrix([0.0, 0.0, 0.0], [90, 0, 0]), [0.0, 0.0, 1.0]), [0.0, -1.0, 0.0])
        self.assertEqual(Carried(placing.Matrix([0.0, 0.0, 0.0], [90, 0, 90]), [0.0, 0.0, 1.0]), [1.0, 0.0, 0.0])
        # The mirror is of the whole place, across the object's middle.
        self.assertEqual(Carried(placing.Matrix([1.0, 2.0, 3.0], 90, 2.0, mirror=True), [0.1, 0.0, 0.0]),
                         [-1.0, 2.2, 3.0])
        # A place value's places: one for each "at", one more for each mirrored; a scale is each place's own.
        places = placing.Places([{"at": [0.1, 0, 0], "mirror": "x", "scale": 0.5}, {"at": [0, 0, 0.2], "turn": 45}])
        self.assertEqual([(place["index"], place["mirror"]) for place in places], [(0, False), (0, True), (1, False)])
        self.assertEqual(Carried(places[1]["matrix"], [0.2, 0.0, 0.0]), [-0.2, 0.0, 0.0])
        self.assertEqual(placing.Places({"at": [0, 0, 0]})[0]["matrix"], placing.Matrix([0, 0, 0]))

    def test_the_editors_panel_presses(self):
        # The panel's presses (modelling-pipeline M4 c): a press is the user's yes, words theirs to add or not, an
        # approval told in chat still keeps them; a new object as the app's form made one, its name no object's.
        import contextlib
        import io
        import pipeline
        self.Answer("run", "crate", "brief", "--json")
        self.Ideas()
        with self.assertRaises(PipelineError):
            self.Answer("approve", "crate", "look", "--choice", "idea-01", "--via", "editor", "--json")
        # --everywhere, retired (D9), is still taken from a caller written before, and changes nothing.
        passed = self.Answer("approve", "crate", "look", "--choice", "idea-01", "--via", "panel", "--everywhere",
                             "--json")
        self.assertEqual((passed["condition"], passed["passed"]["via"], "words" in passed["passed"]),
                         ("passed", "panel", False))
        noted = self.Answer("reject", "crate", "look", "--note", "kapak yok", "--json")
        self.assertEqual(noted["open_notes"], ["kapak yok"])
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "new", "tool_chest", "--title", "the tool chest", "--size", "0.6",
                           "0.4", "0.5", "--panel", "--json"])
        made = json.loads(printed.getvalue())
        # No triangles are asked for: an object has a budget only when its agent wrote one.
        self.assertEqual((made["name"], made["asset"], made["next"], made["budget"]),
                         ("tool_chest", "prop-tool-chest", "brief", None))
        self.assertNotIn("budget", Object.Load("tool_chest", self.root).data)
        for wrong in (["crate", "--title", "again"], ["Crate", "--title", "a crate"], ["chest", "--title", ""]):
            with self.assertRaises(PipelineError):
                pipeline.Main(["--project", self.root, "new"] + wrong + ["--size", "1", "1", "1", "--budget", "900",
                                                                        "--panel"])
        with self.assertRaises(PipelineError):
            pipeline.Main(["--project", self.root, "new", "chest", "--title", "the chest", "--size", "1", "1", "0",
                           "--budget", "900", "--everywhere"])


class ProjectTests(unittest.TestCase):
    """A project's modelling.json (modelling-pipeline.md D3): where its objects, pictures and models lie."""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name

    def tearDown(self):
        self.folder.cleanup()

    def Say(self, settings):
        Write(self.root, "modelling.json", json.dumps(settings))

    def test_a_projects_folders_and_style_are_its_files(self):
        import project
        self.Say({"objects": "art/objects", "images": "art/pictures", "drafts": "art/pictures/drafts",
                  "concepts": "art/notes", "models": "game/models", "kit": "art/kit/hs.py",
                  "palette": "the game's palette", "style": "In the style of the test."})
        thing = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.assertTrue(os.path.isfile(os.path.join(self.root, "art", "objects", "crate", "object.json")))
        self.assertEqual([thing.FileOf(key) for key in ("look", "sheet_full", "breakdown", "asset", "kit", "logs")],
                         ["art/pictures/crate/look-crop.jpg", "art/pictures/drafts/crate/turn.jpg",
                          "art/notes/crate-parts.md", "game/models/prop-crate.glb", "art/kit/hs.py",
                          "art/pictures/drafts/crate/logs"])
        with open(thing.PathOf("brief"), encoding="utf-8") as file:
            self.assertIn("the game's palette", file.read())
        self.assertEqual(Object.All(self.root), ["crate"])
        self.assertEqual(project.Settings(self.root)["style"], "In the style of the test.")
        # The browser app's "served" (gone with it, M4 e) still reads in a checkout cut before.
        with open(os.path.join(self.root, "modelling.json"), encoding="utf-8") as file:
            said = json.load(file)
        said["served"] = ["art/"]
        self.Say(said)
        self.assertNotIn("served", project.Settings(self.root))

    def test_a_key_the_pipeline_does_not_know_is_refused(self):
        import project
        self.Say({"objets": "art/objects"})
        with self.assertRaises(project.ProjectError):
            project.Settings(self.root)

    def test_the_project_is_found_up_from_the_working_folder(self):
        import project
        self.Say({})
        inner = os.path.join(self.root, "a", "b")
        os.makedirs(inner)
        here = os.getcwd()
        os.chdir(inner)
        try:
            self.assertEqual(os.path.normcase(project.Root()), os.path.normcase(os.path.abspath(self.root)))
        finally:
            os.chdir(here)

    def test_drafts_missing_in_another_folder_read_absent(self):
        # The drafts' folder is the project's, whatever it is called.
        import shutil
        self.Say({"drafts": "scratch/heavy"})
        thing = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        Write(self.root, thing.FileOf("brief"))
        tools = FakeTools()
        thing.Run("brief", tools.Runners())
        Write(self.root, thing.FileOf("ideas_prompt"))
        Object.Load("crate", self.root).Run("look", tools.Runners(), count=1)
        Object.Load("crate", self.root).Approve("look", "", via="app", choice="idea-01")
        Write(self.root, thing.FileOf("sheet_prompt"))
        Object.Load("crate", self.root).Run("model", tools.Runners(), only="views")
        shutil.rmtree(os.path.join(self.root, "scratch"))
        condition, why = Object.Load("crate", self.root).Condition("model")
        self.assertEqual((condition, why.split(":")[0]), ("pending", "its views are absent"))


class KindTests(unittest.TestCase):
    """An object's kind (Sands' D249, G88 b): what pipeline.py new --kind starts it with."""

    LOOK = {"subject": "a small sweeper", "description": "It sweeps.", "front": "looking at its nozzle",
            "colours": "azure blue", "wear": "Nearly new."}

    def test_a_look_no_wear_was_asked_for_says_nothing_of_it(self):
        import pipeline
        self.Say({})
        crate = Object.Create("crate", "the crate", "crate", None, (1.0, 0.5, 0.6), 1000, root=self.root)
        crate.data["look"] = {key: value for key, value in self.LOOK.items() if key != "wear"}
        crate.data["look"]["joints"] = "how its parts meet."
        for which, prompt in (("look", "ideas_prompt"), ("views", "sheet_prompt")):
            pipeline.Prompt(crate, which, True)
            with open(crate.PathOf(prompt), encoding="utf-8") as file:
                text = file.read()
            self.assertIn("azure blue.", text)
            self.assertNotIn("earl", text.split("azure blue.")[1].split("\n")[0])
            self.assertNotIn("{wear}", text)

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name

    def tearDown(self):
        import project
        project._ACTIVE[:] = []
        self.folder.cleanup()

    def Say(self, settings):
        Write(self.root, "modelling.json", json.dumps(settings))

    def test_a_vehicle_is_made_to_be_placed_as_its_parts(self):
        kart = Object.Create("kart", "the kart", "kart", None, (2.0, 2.6, 1.7), 20000, root=self.root, kind="vehicle")
        self.assertEqual((kart.data["kind"], kart.data["asset"], kart.FileOf("asset"), "texture" in kart.data),
                         ("vehicle", "vehicle-kart", "assets/models/vehicle-kart-body.glb", False))
        self.assertEqual(Object.Load("kart", self.root).Summary()["kind"], "vehicle")
        crate = Object.Create("crate", "the crate", "crate", None, (1.0, 0.5, 0.6), 1000, root=self.root)
        self.assertEqual((crate.data["kind"], crate.data["asset"], crate.FileOf("asset")),
                         ("prop", "prop-crate", "assets/models/prop-crate.glb"))
        with self.assertRaises(PipelineError):
            Object.Create("van", "the van", "van", "prop-van", (2.0, 4.0, 2.0), 9000, root=self.root, kind="vehicle")
        with self.assertRaises(PipelineError):
            Object.Create("boat", "the boat", "boat", None, (2.0, 4.0, 2.0), 9000, root=self.root, kind="boat")
        self.assertEqual(Object.All(self.root), ["crate", "kart"])

    def test_the_sheet_asks_a_character_for_a_figure_and_a_prop_for_equipment(self):
        # Sands' D251: the sheet's prompt said "a real, working piece of equipment" and "no people" of a
        # character too. Its kind says it now, a part's its set's, and an object's own "look" still wins.
        import pipeline
        look = dict(self.LOOK, joints="how its parts meet.")

        def Sheet(thing):
            thing.data["look"] = dict(look)
            pipeline.Prompt(thing, "views", force=True)
            with open(thing.PathOf("sheet_prompt"), encoding="utf-8") as file:
                return file.read()

        crate = Object.Create("crate", "the crate", "crate", None, (1.0, 0.5, 0.6), 1000, root=self.root)
        said = Sheet(crate)
        self.assertIn("made as a real, working piece of equipment.", said)
        self.assertIn("Nothing else in frame: no people,", said)
        clerk = Object.Create("clerk", "the clerk", "clerk", None, (1.0, 0.3, 1.6), 20000, root=self.root,
                              kind="character")
        said = Sheet(clerk)
        self.assertIn("a finished figure of a game character, to be rigged and animated", said)
        self.assertIn("Nothing else in frame: no other figures,", said)
        self.assertNotIn("piece of equipment", said)
        self.assertNotIn("no people", said)
        head = Object.Create("clerk_head", "the clerk's head", "clerk-head", None, (0.4, 0.4, 0.4), 4000,
                             root=self.root)
        head.data["parent"] = "clerk"
        said = Sheet(head)
        self.assertIn("a finished figure of a game character", said)
        self.assertNotIn("piece of equipment", said)
        look["made"] = "made as a cast bronze statue."
        self.assertIn("this exact design, made as a cast bronze statue.", Sheet(clerk))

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

    def test_a_character_is_placed_from_its_rig_by_the_projects_tool(self):
        # Sands' G88 e: the figure is rigged and animated outside the pipeline (Tripo); the place step
        # makes the game's model of the rigged one by modelling.json's "character", refusing a rig older
        # than the game's model.
        import contextlib
        import io
        import time
        import runners
        clerk = Object.Create("clerk", "the clerk", "clerk", None, (0.6, 0.3, 1.7), 30000, root=self.root,
                              kind="character")
        self.assertEqual((clerk.data["kind"], clerk.data["asset"], clerk.FileOf("asset")),
                         ("character", "character-clerk", "assets/models/character-clerk.glb"))
        clerk.data["character"] = {"animated": "art/clerk/animated.glb", "height": 1.75}
        with self.assertRaises(PipelineError) as raised:
            runners.Place(clerk, dry_run=True)
        self.assertIn("modelling.json has no \"character\"", str(raised.exception))
        self.Say({"character": "art/character.py"})
        wrong = (None, {"height": 1.75}, {"animated": "art/clerk/animated.glb"},
                 {"animated": "art/clerk/animated.glb", "height": True},
                 {"animated": "art/clerk/animated.glb", "height": 40},
                 {"animated": "art/clerk/animated.glb", "height": 1.75, "front": "up"},
                 {"animated": "art/clerk/animated.glb", "height": 1.75, "options": "--drop-clips walk"})
        for said in wrong:
            clerk.data["character"] = said
            with self.assertRaises(PipelineError, msg=json.dumps(said)):
                runners.PlaceCharacter(clerk, dry_run=True)
        clerk.data["character"] = {"animated": "art/clerk/animated.glb", "height": 1.75, "front": "-z",
                                   "options": ["--drop-clips", "walk"]}
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            self.assertEqual(runners.Place(clerk, dry_run=True), {})
        said = printed.getvalue()
        for word in ("character.py", "--name clerk", "--height 1.75", "--front -z",
                     "--drop-clips walk", os.path.join(self.root, "art", "clerk", "animated.glb")):
            self.assertIn(word, said)
        Write(self.root, "art/character.py")
        with self.assertRaises(PipelineError) as raised:
            runners.PlaceCharacter(clerk, dry_run=False)
        self.assertIn("rig {0} first".format(clerk.FileOf("game_model")), str(raised.exception))
        Write(self.root, "art/clerk/animated.glb", "rigged")
        self.assertIsNone(clerk.RigProblem())
        Write(self.root, clerk.FileOf("game_model"), "cut again later")
        later = time.time() + 60
        os.utime(clerk.PathOf("game_model"), (later, later))
        with self.assertRaises(PipelineError) as raised:
            runners.PlaceCharacter(clerk, dry_run=False)
        self.assertIn("older than the game's model", str(raised.exception))
        clerk.data["asset"] = "prop-clerk"
        with self.assertRaises(PipelineError):
            runners.PlaceCharacter(clerk, dry_run=True)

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
            thing.Run("brief", steps)
            thing.Run("look", steps)
            thing.Approve("look", "birincisi", choice="idea-01")
            thing.Run("model", steps, only="views")
            for step in thing.Steps()[2:-1]:
                thing.Run(step, steps)
                if thing.Gate(step) == "user":
                    thing.Approve(step, "olur")
                elif thing.Gate(step) == "check":
                    if step == "prepare" and thing.IsRigged():
                        Write(self.root, thing.FileOf("rigged"), "rigged")
                    thing.Check(step, "as drawn")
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

    def test_a_kind_starts_with_the_projects_brief_style_and_light(self):
        import contextlib
        import io
        import pipeline
        Write(self.root, "art/briefs/vehicle.md", "# {title}: a vehicle's brief\n\n## Its rung on the ladder\n\n"
                                                  "## Colours\n\nFrom {palette}.\n")
        self.Say({"style": "In the style of the props.", "palette": "the fleet's palette",
                  "kinds": {"vehicle": {"brief": "art/briefs/vehicle.md", "texture": 2048, "asset": "car-{slug}",
                                        "look": {"style": "A caricature of a machine.", "light": "Warm key light."}}}})
        with self.assertRaises(PipelineError):
            Object.Create("kart", "the kart", "kart", None, (2.0, 2.6, 1.7), 20000, root=self.root, kind="vehicle")
        self.Say({"style": "In the style of the props.", "palette": "the fleet's palette",
                  "kinds": {"vehicle": {"brief": "art/briefs/vehicle.md", "texture": 2048,
                                        "look": {"style": "A caricature of a machine.", "light": "Warm key light.",
                                                 "take": "A take of its own."}}}})
        kart = Object.Create("kart", "the kart", "kart", None, (2.0, 2.6, 1.7), 20000, root=self.root, kind="vehicle")
        crate = Object.Create("crate", "the crate", "crate", None, (1.0, 0.5, 0.6), 1000, root=self.root)
        # A kind's maps' size, in a modelling.json written before, is read by nothing.
        self.assertEqual(("texture" in kart.data, "texture" in crate.data), (False, False))
        with open(kart.PathOf("brief"), encoding="utf-8") as file:
            self.assertEqual(file.read().splitlines()[0:3], ["# the kart: a vehicle's brief", "",
                                                             "## Its rung on the ladder"])
        with open(crate.PathOf("brief"), encoding="utf-8") as file:
            self.assertIn("## Its job in play", file.read())
        for thing in (kart, crate):
            thing.data["look"] = dict(self.LOOK)
            thing.Save()
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "prompt", "kart", "look"])
            pipeline.Main(["--project", self.root, "prompt", "crate", "look"])
        with open(kart.PathOf("ideas_prompt"), encoding="utf-8") as file:
            said = file.read()
        self.assertIn("A caricature of a machine.", said)
        self.assertIn("Warm key light.", said)
        self.assertNotIn("In the style of the props.", said)
        self.assertIn("A take of its own.", said)
        self.assertNotIn("believable as a real thing", said)
        with open(crate.PathOf("ideas_prompt"), encoding="utf-8") as file:
            said = file.read()
        self.assertIn("In the style of the props.", said)
        self.assertNotIn("Warm key light.", said)
        self.assertIn("believable as a real thing in daily use.", said)
        # The object's own look says otherwise where it says anything.
        kart = Object.Load("kart", self.root)
        kart.data["look"]["style"] = "Its own style."
        kart.Save()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "prompt", "kart", "look", "--force"])
        with open(kart.PathOf("ideas_prompt"), encoding="utf-8") as file:
            said = file.read()
        self.assertIn("Its own style.", said)
        self.assertNotIn("A caricature of a machine.", said)
        self.assertIn("Warm key light.", said)

    def test_a_kind_the_pipeline_does_not_know_is_refused_in_modelling_json(self):
        import project
        for wrong in ({"kinds": {"boat": {}}}, {"kinds": {"vehicle": {"wheels": 4}}},
                      {"kinds": {"vehicle": {"look": {"style": 3}}}}, {"kinds": ["vehicle"]}):
            self.Say(wrong)
            with self.assertRaises(project.ProjectError):
                project.Settings(self.root)

    def test_new_takes_a_kind_as_the_editors_command_does(self):
        import contextlib
        import io
        import pipeline
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "new", "dune_brush", "--title", "the Dune Brush", "--kind",
                           "vehicle", "--size", "3.4", "6.2", "3.1", "--budget", "20000", "--panel", "--json"])
        made = json.loads(printed.getvalue())
        self.assertEqual((made["kind"], made["asset"], made["next"]), ("vehicle", "vehicle-dune-brush", "brief"))
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "new", "bin", "--title", "the bin", "--size", "1", "1", "1",
                           "--budget", "900", "--json"])
        self.assertEqual(json.loads(printed.getvalue())["kind"], "prop")
        with self.assertRaises(SystemExit):
            with contextlib.redirect_stderr(io.StringIO()):
                pipeline.Main(["--project", self.root, "new", "boat", "--title", "the boat", "--kind", "boat",
                               "--size", "1", "1", "1", "--budget", "900"])

    def test_a_vehicles_rig_names_its_model(self):
        # place_vehicle.py writes vehicle-<rig's model>-body.glb: anything but the object's asset is refused.
        import runners
        kart = Object.Create("kart", "the kart", "kart", None, (2.0, 2.6, 1.7), 20000, root=self.root, kind="vehicle")
        kart.data["rig"] = {"model": "other"}
        with self.assertRaises(PipelineError) as raised:
            runners.PlaceVehicle(kart, dry_run=True)
        self.assertIn("vehicle-other-body.glb", str(raised.exception))

    def test_a_kind_and_a_wall_are_said_again_and_read_where_the_editor_places(self):
        # Sands' G88 c: the office campus, made as props, said a building; its archive a wall; the building kind
        # placed loose, its walls on the Buildings layer.  Nothing it made turns stale.
        import contextlib
        import io
        import pipeline
        self.Say({"kinds": {"building": {"place": {"loose": True, "layer": "Buildings"}}}})
        campus = Object.Create("campus", "the campus", "campus", None, (40.0, 30.0, 8.0), 90000, root=self.root)
        archive = Object.Create("archive", "the archive", "archive", None, (17.75, 6.0, 5.0), 9000, root=self.root)
        self.assertEqual((campus.Summary()["kind"], campus.Summary()["place"], archive.Summary()["wall"]),
                         ("prop", {}, False))
        before = [row["condition"] for row in campus.Summary()["steps"]]
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "kind", "campus", "building"])
            pipeline.Main(["--project", self.root, "wall", "archive", "on"])
            pipeline.Main(["--project", self.root, "list", "--json"])
        campus = Object.Load("campus", self.root)
        self.assertEqual((campus.Summary()["kind"], campus.Summary()["place"]),
                         ("building", {"loose": True, "layer": "Buildings"}))
        self.assertEqual([row["condition"] for row in campus.Summary()["steps"]], before)
        listed = {entry["name"]: entry for entry in json.loads(printed.getvalue().splitlines()[-1])["objects"]}
        self.assertEqual((listed["archive"]["wall"], listed["archive"]["size"], listed["campus"]["kind"]),
                         (True, [17.75, 6.0, 5.0], "building"))
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "wall", "archive", "off"])
        self.assertFalse(Object.Load("archive", self.root).Summary()["wall"])
        # A vehicle's model is vehicle-<name>: a prop's is not said a vehicle.
        with self.assertRaises(PipelineError):
            campus.SetKind("vehicle")
        with self.assertRaises(PipelineError):
            campus.SetKind("boat")

    def test_a_kinds_place_is_refused_unless_it_says_loose_and_layer(self):
        import project
        for wrong in ({"kinds": {"building": {"place": {"walls": True}}}},
                      {"kinds": {"building": {"place": {"loose": "yes"}}}},
                      {"kinds": {"building": {"place": {"layer": 3}}}},
                      {"kinds": {"building": {"place": {"wallLayer": 3}}}},
                      {"kinds": {"building": {"place": {"body": "box"}}}},
                      {"kinds": {"building": {"place": {"body": True}}}},
                      {"kinds": {"building": {"place": ["loose"]}}}):
            self.Say(wrong)
            with self.assertRaises(project.ProjectError):
                project.Settings(self.root)
        self.Say({"kinds": {"building": {"place": {"loose": False, "layer": "Buildings"}}}})
        project.Settings(self.root)
        # A model met as it is drawn, its wall's box on a layer of its own (Sands' G87 m5).
        said = {"loose": True, "layer": "Buildings", "body": "mesh", "wallLayer": "Footprints"}
        self.Say({"kinds": {"building": {"place": said}}})
        self.assertEqual(project.Kind("building", self.root)["place"], said)
        self.Say({"kinds": {"building": {"place": {"body": "convexHull"}}}})
        project.Settings(self.root)


def TinyGlb(path, materials):
    """A binary glTF of one triangle a material, each material's maps one colour: what a build writes, small.
    materials: [{"name", "extras", "orm": (occlusion, roughness, metal) 0-255 or None, "colour": (r, g, b) 0-255,
    "metal": factor, "rough": factor, "extensions": {...}, "emissive": [r, g, b]}]."""
    import io
    import struct
    from PIL import Image
    binary = bytearray()
    views, accessors, images, textures, gltf_materials, primitives = [], [], [], [], [], []

    def View(data):
        while len(binary) % 4:
            binary.append(0)
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)})
        binary.extend(data)
        return len(views) - 1

    def Texture(colour, size=(4, 4)):
        picture = io.BytesIO()
        Image.new("RGB", size, colour).save(picture, "PNG")
        images.append({"bufferView": View(picture.getvalue()), "mimeType": "image/png"})
        textures.append({"source": len(images) - 1})
        return {"index": len(textures) - 1}

    for index, own in enumerate(materials):
        positions = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
        uvs = struct.pack("<6f", 0.1, 0.1, 0.9, 0.1, 0.1, 0.9)
        corners = struct.pack("<3H", 0, 1, 2)
        accessors.append({"bufferView": View(positions), "componentType": 5126, "count": 3, "type": "VEC3",
                          "min": [0, 0, 0], "max": [1, 1, 0]})
        accessors.append({"bufferView": View(uvs), "componentType": 5126, "count": 3, "type": "VEC2"})
        accessors.append({"bufferView": View(corners), "componentType": 5123, "count": 3, "type": "SCALAR"})
        pbr = {"metallicFactor": own.get("metal", 1.0), "roughnessFactor": own.get("rough", 1.0)}
        if own.get("orm") is not None:
            pbr["metallicRoughnessTexture"] = Texture(own["orm"])
        if own.get("colour") is not None:
            pbr["baseColorTexture"] = Texture(own["colour"])
        made = {"name": own["name"], "pbrMetallicRoughness": pbr}
        if own.get("extras") is not None:
            made["extras"] = own["extras"]
        if own.get("extensions"):
            made["extensions"] = own["extensions"]
        if own.get("emissive"):
            made["emissiveFactor"] = own["emissive"]
        gltf_materials.append(made)
        primitives.append({"attributes": {"POSITION": len(accessors) - 3, "TEXCOORD_0": len(accessors) - 2},
                           "indices": len(accessors) - 1, "material": index})
    while len(binary) % 4:
        binary.append(0)
    document = {"asset": {"version": "2.0"}, "buffers": [{"byteLength": len(binary)}], "bufferViews": views,
                "accessors": accessors, "images": images, "textures": textures, "materials": gltf_materials,
                "meshes": [{"primitives": primitives}], "nodes": [{"mesh": 0}], "scenes": [{"nodes": [0]}],
                "scene": 0}
    text = json.dumps(document).encode("utf-8")
    while len(text) % 4:
        text += b" "
    whole = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(text) + 8 + len(binary))
    whole += struct.pack("<II", len(text), 0x4E4F534A) + text + struct.pack("<II", len(binary), 0x004E4942) + bytes(binary)
    with open(path, "wb") as file:
        file.write(whole)


class MaterialTests(unittest.TestCase):
    """A project's material library and a model held to it (materials.md M1, Sands' D270, G120 b)."""

    LIBRARY = {"materials": {
        "rubber": {"metallic": 0, "roughness": [0.78, 0.95], "albedo": [0.008, 0.1], "coat": None,
                   "sheen": {"weight": 0.35, "roughness": 0.5}},
        "painted-metal": {"metallic": 0, "roughness": [0.3, 0.5], "albedo": [0.02, 0.8],
                          "coat": {"weight": 0.5, "roughness": 0.15}, "chips": "bare-steel"},
        "bare-steel": {"metallic": 1, "roughness": [0.3, 0.55], "albedo": [0.25, 0.65]},
        "glass": {"metallic": 0, "roughness": [0.0, 0.1], "albedo": [0.3, 1.0],
                  "transmission": {"weight": 0.9, "ior": 1.5}},
        "screen": {"metallic": 0, "roughness": [0.1, 0.35], "albedo": [0.0, 0.6], "glow": "required"}}}

    def setUp(self):
        import materials
        self.materials = materials
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        Write(self.root, "materials.json", json.dumps(self.LIBRARY))
        self.library = materials.Library(os.path.join(self.root, "materials.json"))

    def tearDown(self):
        self.folder.cleanup()

    def Check(self, *materials):
        path = os.path.join(self.root, "model.glb")
        TinyGlb(path, list(materials))
        return self.materials.Check(path, self.library)

    # Each in the library's numbers: what a build by its kit writes.
    RUBBER = {"name": "tyre", "extras": {"material": "rubber"}, "orm": (255, 222, 0), "colour": (42, 42, 42),
              "extensions": {"KHR_materials_sheen": {"sheenColorFactor": [0.35, 0.35, 0.35],
                                                     "sheenRoughnessFactor": 0.5}}}
    PAINT = {"name": "body", "extras": {"material": "painted-metal"}, "orm": (255, 102, 0), "colour": (200, 150, 60),
             "extensions": {"KHR_materials_clearcoat": {"clearcoatFactor": 0.5, "clearcoatRoughnessFactor": 0.15}}}
    STEEL = {"name": "hub", "extras": {"material": "bare-steel"}, "orm": (255, 110, 255), "colour": (150, 150, 155)}
    GLASS = {"name": "pane", "extras": {"material": "glass"}, "metal": 0.0, "rough": 0.05, "colour": None,
             "extensions": {"KHR_materials_transmission": {"transmissionFactor": 0.9}}}
    SCREEN = {"name": "screen", "extras": {"material": "screen"}, "metal": 0.0, "rough": 0.3, "colour": (20, 30, 40),
              "emissive": [1.0, 1.0, 1.0]}

    def Changed(self, own, **said):
        changed = dict(own)
        changed.update(said)
        return changed

    def test_a_library_is_refused_for_a_half_metal_a_range_reversed_or_chips_of_nothing(self):
        for name, broken, told in (
                ("half", {"metallic": 0.55, "roughness": [0.3, 0.5], "albedo": [0, 1]}, "metallic is 0 or 1"),
                ("reversed", {"metallic": 0, "roughness": [0.6, 0.4], "albedo": [0, 1]}, "roughness is [least, most]"),
                ("chipped", {"metallic": 0, "roughness": [0.3, 0.5], "albedo": [0, 1], "chips": "gold"},
                 "its chips name no material"),
                ("glowing", {"metallic": 0, "roughness": [0.3, 0.5], "albedo": [0, 1], "glow": "bright"},
                 "glow is one of"),
                ("dazzling", {"metallic": 0, "roughness": [0.3, 0.5], "albedo": [0, 1], "glow": "allowed",
                              "glowStrength": -1}, "glowStrength is a number")):
            Write(self.root, "broken.json", json.dumps({"materials": {name: broken}}))
            with self.assertRaises(self.materials.LibraryError) as raised:
                self.materials.Library(os.path.join(self.root, "broken.json"))
            self.assertIn(told, str(raised.exception))

    def test_a_model_of_the_librarys_materials_passes_and_tells_what_it_read(self):
        found = self.Check(self.RUBBER, self.PAINT, self.STEEL, self.GLASS, self.SCREEN)
        self.assertEqual(found["problems"], [])
        self.assertEqual(found["library"], self.library["hash"])
        self.assertEqual(found["read"]["tyre"]["material"], "rubber")
        self.assertEqual(found["read"]["tyre"]["roughness"][2], 0.87)
        self.assertEqual(found["read"]["hub"]["metallic"][2], 1.0)
        self.assertEqual(found["read"]["tyre"]["samples"], 4)

    def test_a_material_named_nowhere_or_off_its_numbers_is_refused(self):
        for broken, told in (
                (self.Changed(self.RUBBER, extras=None), "tyre names no library material"),
                (self.Changed(self.RUBBER, extras={"material": "leather"}), "'leather', which is not in the library"),
                (self.Changed(self.STEEL, orm=(255, 110, 140)), "hub (bare-steel): metallic"),
                (self.Changed(self.RUBBER, orm=(255, 117, 0)), "tyre (rubber): roughness"),
                (self.Changed(self.RUBBER, colour=(200, 200, 200)), "tyre (rubber): base colour's luminance"),
                (self.Changed(self.PAINT, extensions={}), "no coat (KHR_materials_clearcoat)"),
                (self.Changed(self.PAINT, extensions={"KHR_materials_clearcoat": {"clearcoatFactor": 0.2,
                                                                                   "clearcoatRoughnessFactor": 0.15}}),
                 "its coat's weight is 0.2"),
                (self.Changed(self.STEEL, extensions={"KHR_materials_clearcoat": {"clearcoatFactor": 0.5}}),
                 "hub (bare-steel) has a coat"),
                (self.Changed(self.GLASS, extensions={}), "no transmission"),
                (self.Changed(self.RUBBER, extensions={"KHR_materials_sheen": {"sheenColorFactor": [1.0, 1.0, 1.0],
                                                                               "sheenRoughnessFactor": 0.5}}),
                 "its sheen's weight is 1.0"),
                (self.Changed(self.RUBBER, emissive=[0.5, 0.2, 0.0]), "tyre (rubber) glows"),
                (self.Changed(self.SCREEN, emissive=None), "screen (screen) does not glow")):
            found = self.Check(broken)
            self.assertTrue(any(told in problem for problem in found["problems"]),
                            "{0} not in {1}".format(told, found["problems"]))

    def test_a_paint_may_show_its_chips_numbers_where_the_wear_bares_them(self):
        found = self.Check(self.Changed(self.PAINT, orm=(255, 110, 255), colour=(150, 150, 155)))
        self.assertEqual(found["problems"], [])

    def test_a_build_off_the_library_or_judged_by_another_is_refused_and_a_project_with_none_is_not_held(self):
        import runners
        thing = Object.Create("wheel", "the wheel", "wheel", "prop-wheel", (0.6, 0.3, 0.6), 1000, root=self.root)
        path = thing.PathOf("build_model")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        TinyGlb(path, [self.Changed(self.STEEL, orm=(255, 110, 140))])
        self.assertIsNone(runners.Materials(thing, "build_model"))
        Write(self.root, "modelling.json", json.dumps({"materials": "materials.json"}))
        held = runners.Materials(thing, "build_model")
        numbers = {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0, "missing": [], "materials": held}
        self.assertTrue(any("materials: hub (bare-steel): metallic" in problem
                            for problem in thing.Judge("build", numbers)))
        TinyGlb(path, [self.STEEL])
        numbers["materials"] = runners.Materials(thing, "build_model")
        self.assertEqual(thing.Judge("build", numbers), [])
        # A library changed in what the model does not use, or still meets, leaves it as it was.
        changed = json.loads(json.dumps(self.LIBRARY))
        changed["materials"]["lamp"] = {"metallic": 0, "roughness": [0.1, 0.4], "albedo": [0.0, 1.0],
                                        "glow": "allowed", "glowStrength": 0.6}
        Write(self.root, "materials.json", json.dumps(changed))
        self.assertEqual(thing.Judge("build", numbers), [])
        # One that refuses it now is told, the model checked again.
        changed["materials"]["bare-steel"]["roughness"] = [0.6, 0.9]
        Write(self.root, "materials.json", json.dumps(changed))
        self.assertTrue(any(problem.startswith("materials (the library as it is now): hub (bare-steel): roughness")
                            for problem in thing.Judge("build", numbers)))
        # With no model to check again, the build is asked again.
        os.remove(path)
        self.assertIn("materials: judged against another library; run it again", thing.Judge("build", numbers))


if __name__ == "__main__":
    unittest.main(verbosity=1)
