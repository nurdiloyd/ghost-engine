"""The pipeline's rules without Blender or drawings (modelling-pipeline.md):
python -I ghost-engine-source/tools/modelling/test_pipeline.py"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from core import Object, PipelineError, STEP_NAMES, StepName  # noqa: E402


def Write(root, relative, text="x"):
    path = os.path.join(root, *relative.split("/"))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as file:
        file.write(text)


class FakeTools:
    """Runners that write a step's outputs as the real ones would, with numbers chosen by the test."""

    def __init__(self, numbers=None):
        self.numbers = numbers or {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0}
        self.problems = []
        self.calls = []

    def Writer(self, step, keys):
        def Run(thing, **options):
            self.calls.append(step)
            for key in keys:
                if key not in ("check", "bake"):
                    Write(thing.root, thing.FileOf(key), "{0} run {1}".format(step, len(self.calls)))
            if step == "measure":
                return {"problems": list(self.problems), "views": {}}
            return dict(self.numbers) if step in ("build", "optimize", "bake", "match") else {}
        return Run

    def Ideas(self, thing, count=None, **options):
        # As runners.Ideas: numbered after those drawn before, then the gallery laid again.
        self.calls.append("ideas")
        start = len(thing.Ideas()) + 1
        for number in range(start, start + int(count or 2)):
            Write(thing.root, thing.FileOf("ideas_folder") + "/idea-{0:02d}.jpg".format(number), "idea {0}".format(number))
        Write(thing.root, thing.FileOf("ideas"), "gallery of " + ", ".join(thing.Ideas()))
        return {"ideas": len(thing.Ideas())}

    def Look(self, thing, **options):
        self.calls.append("look")
        chosen = thing.Chosen()
        with open(os.path.join(thing.PathOf("ideas_folder"), chosen + ".jpg"), encoding="utf-8") as file:
            Write(thing.root, thing.FileOf("look"), file.read())
        return {"chosen": chosen}

    def Runners(self):
        return {
            "ideas": self.Ideas,
            "look": self.Look,
            "sheet": self.Writer("sheet", ["sheet_full", "sheet"]),
            "closeups": self.Writer("closeups", ["closeups"]),
            "build": self.Writer("build", ["check_stats", "check_model"]),
            "match": self.Writer("match", ["match_stats", "match_model", "match_review"]),
            "optimize": self.Writer("optimize", ["optimize_stats", "optimize_model", "optimize_review"]),
            "measure": self.Writer("measure", ["measure_report", "measure_overlay"]),
            "review": self.Writer("review", ["review", "review_close"]),
            "bake": self.Writer("bake", ["bake_stats", "bake_model"]),
            "place": self.Writer("place", ["asset"]),
        }


class PipelineTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        self.thing = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.tools = FakeTools()
        self.runners = self.tools.Runners()
        for key in ("ideas_prompt", "sheet_prompt", "closeups_spec", "panels", "script", "kit", "kit_helpers"):
            Write(self.root, self.thing.FileOf(key))

    def tearDown(self):
        self.folder.cleanup()

    def Condition(self, step):
        return Object.Load("crate", self.root).Condition(step)[0]

    def ThroughLook(self):
        self.thing.Approve("brief", "onay")
        self.thing.Run("ideas", self.runners)
        self.thing.Approve("ideas", "ikincisi", choice="idea-02")
        self.thing.Run("look", self.runners)

    def ThroughBreakdown(self):
        self.ThroughLook()
        self.thing.Approve("split", "tek model", choice="one")
        self.thing.Run("sheet", self.runners)
        self.thing.Approve("sheet", "onaylÄ±yorum")
        self.thing.Run("closeups", self.runners)
        self.thing.Approve("closeups", "onaylÄ±yorum")
        Write(self.root, self.thing.FileOf("breakdown"), "parts")
        self.thing.Approve("breakdown", "geÃ§")

    def test_a_vehicles_wheel_through_its_body_fails_the_build(self):
        # clearance.py's answer for a vehicle (runners.Clearance), judged with the build's numbers.
        self.ThroughBreakdown()
        self.tools.numbers = {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0,
                              "clearance": {"problems": ["wheel_fl crosses body (at 21.5 degrees: 159 face pairs; "
                                                         "at 13 angles of 13)"]}}
        self.thing.Run("build", self.runners)
        condition, why = Object.Load("crate", self.root).Condition("build")
        self.assertEqual(condition, "failed")
        self.assertIn("wheel_fl crosses body", why)

    def test_a_new_object_has_every_step_pending(self):
        summary = Object.Load("crate", self.root).Summary()
        self.assertEqual([row["step"] for row in summary["steps"]], STEP_NAMES)
        # One model alone has nothing to match: its match passes as it is (modelling-pipeline.md D12).
        self.assertTrue(all(row["condition"] == "pending" for row in summary["steps"] if row["step"] != "match"))
        match = [row for row in summary["steps"] if row["step"] == "match"][0]
        self.assertEqual((match["condition"], match["passed"]["by"]), ("passed", "alone"))
        self.assertEqual(summary["next"], "brief")

    def test_a_new_object_starts_with_the_briefs_headings(self):
        with open(self.thing.PathOf("brief"), encoding="utf-8") as file:
            text = file.read()
        self.assertIn("# the crate: the brief", text)
        self.assertIn("## What to avoid", text)

    def test_an_approval_needs_the_users_words(self):
        with self.assertRaises(PipelineError):
            self.thing.Approve("brief", "  ")
        self.thing.Approve("brief", "onay", date="2026-12-03")
        state = Object.Load("crate", self.root).StateOf("brief")
        self.assertEqual(state["passed"], {"by": "user", "date": "2026-12-03", "words": "onay"})

    def test_the_ideas_pass_on_the_one_picked_and_the_look_is_it(self):
        self.thing.Approve("brief", "onay")
        self.thing.Run("ideas", self.runners)
        self.assertEqual(self.Condition("ideas"), "pending")
        with self.assertRaises(PipelineError):
            self.thing.Approve("ideas", "gÃ¼zel")                    # no pick
        with self.assertRaises(PipelineError):
            self.thing.Approve("ideas", "gÃ¼zel", choice="idea-07")   # not drawn
        self.thing.Approve("ideas", "ikincisi", choice="idea-02")
        self.thing.Run("look", self.runners)
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.Condition("look")[0], "passed")
        with open(thing.PathOf("look"), encoding="utf-8") as file:
            self.assertEqual(file.read(), "idea 2")
        self.assertEqual(thing.Summary()["steps"][1]["choice"], "idea-02")

    def test_more_ideas_after_a_pick_ask_for_a_pick_again(self):
        self.ThroughLook()
        Object.Load("crate", self.root).Run("ideas", self.runners, count=2)
        self.assertEqual(self.Condition("ideas"), "pending")
        self.assertEqual(Object.Load("crate", self.root).Ideas(), ["idea-01", "idea-02", "idea-03", "idea-04"])
        self.assertEqual(self.Condition("look"), "stale")

    def test_the_picked_idea_drawn_again_makes_the_look_stale(self):
        self.ThroughLook()
        Write(self.root, self.thing.FileOf("ideas_folder") + "/idea-02.jpg", "idea 2, drawn again")
        self.assertEqual(self.Condition("ideas"), "stale")
        self.assertEqual(self.Condition("look"), "stale")

    def test_an_object_made_before_the_design_steps_keeps_its_steps(self):
        # Its look passed with no brief or ideas: they are history, and nothing after them turns stale.
        self.thing.Approve("brief", "onay")
        path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        for name in ("brief", "ideas"):
            del data["steps"][name]
        data["steps"]["look"] = {"status": "passed", "runs": 0, "notes": [], "fingerprint": {},
                                 "passed": {"by": "user", "date": "2026-12-03", "words": "geÃ§"}}
        with open(path, "w", encoding="utf-8") as file:
            json.dump(data, file)
        thing = Object.Load("crate", self.root)
        self.assertEqual(list(thing.data["steps"])[:3], ["brief", "ideas", "look"])
        self.assertEqual(thing.StateOf("ideas")["passed"]["by"], "history")
        self.assertEqual(thing.Condition("look")[0], "passed")
        # Still at its look, it is asked one model or parts.
        self.assertEqual(thing.Summary()["next"], "split")

    def test_the_split_waits_on_the_look_and_passes_on_one(self):
        # G88 a: once the look is chosen the user says one model or parts, before any sheet.
        with self.assertRaises(PipelineError):
            self.thing.Approve("split", "tek", choice="one")         # the look is not through
        self.ThroughLook()
        self.assertEqual(Object.Load("crate", self.root).Summary()["next"], "split")
        with self.assertRaises(PipelineError):
            self.thing.Run("sheet", self.runners)                     # the split waits
        for choice in (None, "two"):
            with self.assertRaises(PipelineError):
                self.thing.Approve("split", "tek", choice=choice)
        with self.assertRaises(PipelineError):
            self.thing.Approve("split", "parÃ§alÄ±", choice="parts")  # no parts cut yet
        with self.assertRaises(PipelineError):
            self.thing.Approve("split", " ", choice="one")          # told in chat, it keeps the words
        self.thing.Approve("split", "tek model devam", choice="one", date="2026-12-08")
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.StateOf("split")["passed"],
                         {"by": "user", "date": "2026-12-08", "words": "tek model devam", "choice": "one"})
        self.assertEqual(thing.Summary()["steps"][STEP_NAMES.index("split")]["choice"], "one")
        self.assertEqual(thing.Summary()["next"], "sheet")
        with self.assertRaises(PipelineError):
            thing.Run("split", self.runners)                          # nothing to run: it is chosen

    def test_a_step_waits_for_every_step_before_it(self):
        with self.assertRaises(PipelineError):
            self.thing.Run("build", self.runners)
        with self.assertRaises(PipelineError):
            self.thing.Approve("sheet", "onay")
        self.assertEqual(self.tools.calls, [])

    def test_a_drawn_step_waits_for_the_user_after_its_run(self):
        self.ThroughLook()
        self.thing.Approve("split", "tek", choice="one")
        self.thing.Run("sheet", self.runners)
        self.assertEqual(self.Condition("sheet"), "pending")
        with self.assertRaises(PipelineError):
            self.thing.Run("closeups", self.runners)

    def test_drafts_missing_from_a_worktree_are_absent_not_stale(self):
        # Another worktree of the branch has the object's record but none of its drafts (git keeps none): its
        # steps are absent there, not stale; a file that is there and changed is still stale.
        self.ThroughBreakdown()
        os.remove(self.thing.PathOf("sheet_full"))
        condition, why = Object.Load("crate", self.root).Condition("sheet")
        self.assertEqual(condition, "absent")
        self.assertIn("drafts/crate", why)
        self.assertEqual(self.Condition("breakdown"), "absent")
        Write(self.root, self.thing.FileOf("sheet"), "drawn again")
        self.assertEqual(self.Condition("sheet"), "stale")
        self.assertEqual(self.Condition("breakdown"), "stale")

    def test_numbers_pass_a_build_within_its_limits(self):
        self.ThroughBreakdown()
        self.thing.Run("build", self.runners)
        self.assertEqual(self.Condition("build"), "passed")

    def test_an_object_written_when_the_breakdown_was_named_parts_reads_as_it_was(self):
        # The breakdown step was "parts" until 2026-12-12: an object.json written then names the step, the file
        # it places elsewhere, the build's fingerprint and its log by the old name, and loads with all of them
        # under the new one, its steps as passed as they were; the command line takes the old name too.
        self.ThroughBreakdown()
        self.thing.Run("build", self.runners)
        path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        with open(path, encoding="utf-8") as file:
            text = file.read()
        data = json.loads(text.replace('"breakdown"', '"parts"'))
        data["files"]["parts"] = self.thing.FileOf("breakdown")
        self.assertIn("parts", data["steps"]["build"]["fingerprint"])
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(data, indent=1))
        loaded = Object.Load("crate", self.root)
        self.assertNotIn("parts", loaded.data["steps"])
        self.assertEqual(loaded.data["files"], {"breakdown": self.thing.FileOf("breakdown")})
        self.assertIn("breakdown", loaded.data["steps"]["build"]["fingerprint"])
        self.assertIn("breakdown", [entry["step"] for entry in loaded.data["log"]])
        self.assertEqual((loaded.Condition("breakdown")[0], loaded.Condition("build")[0]), ("passed", "passed"))
        self.assertEqual((StepName("parts"), StepName("build")), ("breakdown", "build"))

    def test_numbers_fail_a_build_over_its_budget(self):
        self.ThroughBreakdown()
        self.tools.numbers = {"tris": 1001, "bbox_err_mm": 6.0, "ngons": 2}
        self.thing.Run("build", self.runners)
        condition, why = Object.Load("crate", self.root).Condition("build")
        self.assertEqual(condition, "failed")
        self.assertNotIn("triangles", why)
        self.assertIn("6.0 mm off", why)
        self.assertIn("2 n-gons", why)
        with self.assertRaises(PipelineError):
            self.thing.Run("optimize", self.runners)

    def test_nothing_has_a_budget_until_the_optimize_the_last_step(self):
        # The user, 2026-12-17: "bütçe başta her zaman sınırsız olmalı"; 2026-12-18: "point optimizasyonu her
        # şeyden sonra olacak", after the review and before the place, and shown to them: "Evet, optimize'ı
        # ayrıca onaylayayım".
        self.assertEqual(STEP_NAMES[-4:], ["review", "match", "optimize", "place"])
        self.ThroughBreakdown()
        self.tools.numbers = {"tris": 250000, "bbox_err_mm": 1.0, "ngons": 0}
        self.MeasureAndBake(self.thing)
        self.assertEqual([self.Condition(step) for step in ("build", "measure", "bake")], ["passed"] * 3)
        self.assertEqual(self.thing.MeasuredModel(), self.thing.PathOf("check_model"))
        self.assertIsNone(self.thing.BakeBudget())
        with self.assertRaises(PipelineError):
            self.thing.Run("optimize", self.runners)                  # the review is not through
        self.thing.Run("review", self.runners)
        self.thing.Approve("review", "güzel")
        self.thing.Run("optimize", self.runners)
        condition, why = Object.Load("crate", self.root).Condition("optimize")
        self.assertEqual(condition, "failed")
        self.assertIn("250000 triangles over its budget of 1000", why)
        with self.assertRaises(PipelineError):
            self.thing.Approve("optimize", "olur")                    # its numbers are off its limits
        with self.assertRaises(PipelineError):
            self.thing.Run("place", self.runners)
        self.tools.numbers = {"tris": 990, "bbox_err_mm": 1.0, "ngons": 0}
        self.thing.Run("optimize", self.runners)
        self.assertEqual(self.Condition("optimize"), "pending")       # inside its limits, it waits for the user
        with self.assertRaises(PipelineError):
            self.thing.Run("place", self.runners)
        self.thing.Approve("optimize", "kesilmiş hali de iyi")
        self.assertEqual(self.Condition("optimize"), "passed")
        self.assertEqual(self.thing.GameModelKey(), "optimize_model")
        self.thing.Run("place", self.runners)
        self.thing.Approve("place", "yerleştir")
        self.assertEqual(self.Condition("place"), "passed")
        # The review done again makes the optimize and the place stale.
        self.thing.Run("review", self.runners)
        self.assertEqual(self.Condition("optimize"), "stale")
        self.assertEqual(self.Condition("place"), "stale")

    def test_an_object_built_before_the_optimize_step_keeps_its_steps(self):
        self.ThroughBreakdown()
        self.MeasureAndBake(self.thing)
        self.thing.Run("review", self.runners)
        self.thing.Approve("review", "olur")
        path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        # As an object.json written before the step: no optimize, its bake the game's model.
        del data["steps"]["optimize"]
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(data, indent=1))
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.StateOf("optimize")["passed"]["by"], "history")
        self.assertTrue(thing.OptimizedBefore())
        self.assertEqual(thing.MeasuredModel(), thing.PathOf("check_model"))
        self.assertEqual(thing.GameModelKey(), "bake_model")
        self.assertEqual([thing.Condition(step)[0] for step in ("measure", "review", "optimize")], ["passed"] * 3)
        thing.Run("place", self.runners)
        thing.Approve("place", "yerleştir")
        self.assertEqual(thing.Condition("place")[0], "passed")
        # Built again, it is cut to its budget like any other, after its review.
        thing.Run("build", self.runners)
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.Condition("optimize")[0], "pending")
        self.assertEqual(thing.GameModelKey(), "optimize_model")
        self.assertEqual(thing.Condition("place")[0], "stale")

    def test_an_object_optimized_first_keeps_its_order_until_it_is_built_again(self):
        # From 2026-12-17 to 2026-12-18 the optimize ran straight after the build: the measure read the optimized
        # model and the bake was made at the budget.  Such an object turns stale nowhere, its bake is the game's
        # model, and it takes the new order at its next build.
        self.ThroughBreakdown()
        self.MeasureAndBake(self.thing)
        self.thing.Run("review", self.runners)
        self.thing.Approve("review", "güzel")
        Write(self.root, self.thing.FileOf("optimize_model"), "optimized first")
        Write(self.root, self.thing.FileOf("optimize_stats"), "{}")
        path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        Hash = self.thing.HashOf
        data["steps"]["optimize"] = {"status": "passed", "runs": 1, "notes": [], "why": "",
                                     "numbers": {"tris": 990, "bbox_err_mm": 1.0, "ngons": 0},
                                     "passed": {"by": "numbers", "date": "2026-12-18"},
                                     "fingerprint": {key: Hash(self.thing.PathOf(key)) for key in (
                                         "check_model", "script", "kit", "kit_helpers", "optimize_stats",
                                         "optimize_model")}}
        measure = data["steps"]["measure"]["fingerprint"]
        del measure["check_model"]
        measure["optimize_model"] = Hash(self.thing.PathOf("optimize_model"))
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(data, indent=1))
        thing = Object.Load("crate", self.root)
        self.assertTrue(thing.OptimizedFirst())
        self.assertFalse(thing.OptimizedBefore())
        self.assertEqual(thing.MeasuredModel(), thing.PathOf("optimize_model"))
        self.assertEqual(thing.BakeBudget(), 1000)
        self.assertEqual(thing.GameModelKey(), "bake_model")
        self.assertEqual([thing.Condition(step)[0] for step in ("build", "measure", "bake", "review", "optimize")],
                         ["passed"] * 5)
        with self.assertRaises(PipelineError):
            thing.Run("optimize", self.runners)                       # built again first
        thing.Run("place", self.runners)
        thing.Approve("place", "yerleştir")
        self.assertEqual(thing.Condition("place")[0], "passed")
        # Built again, it takes the new order: its measure reads the build's model, done again.
        thing.Run("build", self.runners)
        thing = Object.Load("crate", self.root)
        self.assertFalse(thing.OptimizedFirst())
        self.assertEqual(thing.Condition("optimize")[0], "pending")
        condition, why = thing.Condition("measure")
        self.assertEqual(condition, "stale")
        self.assertIn("reads no more", why)
        self.assertEqual(thing.MeasuredModel(), thing.PathOf("check_model"))
        self.assertIsNone(thing.BakeBudget())

    def test_an_outline_off_its_drawing_fails_the_measure_and_holds_the_bake(self):
        self.ThroughBreakdown()
        self.thing.Run("build", self.runners)
        self.tools.problems = ["left 1.15-1.30 m: 20.7 mm"]
        self.thing.Run("measure", self.runners)
        condition, why = Object.Load("crate", self.root).Condition("measure")
        self.assertEqual(condition, "failed")
        self.assertIn("left 1.15-1.30 m: 20.7 mm", why)
        with self.assertRaises(PipelineError):
            self.thing.Run("bake", self.runners)
        self.tools.problems = []
        self.thing.Run("measure", self.runners)
        self.assertEqual(self.Condition("measure"), "passed")

    def MeasureAndBake(self, thing):
        thing.Run("build", self.runners)
        thing.Run("measure", self.runners)
        thing.Run("bake", self.runners)

    def test_a_bake_without_its_maps_fails(self):
        self.ThroughBreakdown()
        self.thing.Run("build", self.runners)
        self.thing.Run("measure", self.runners)
        self.tools.numbers = {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0, "missing": ["orm"]}
        self.thing.Run("bake", self.runners)
        self.assertEqual(self.Condition("bake"), "failed")
        with self.assertRaises(PipelineError):
            self.thing.Run("review", self.runners)

    def test_an_edited_input_makes_its_step_and_those_after_it_stale(self):
        self.ThroughBreakdown()
        self.thing.Run("build", self.runners)
        Write(self.root, self.thing.FileOf("breakdown"), "parts, mended")
        self.assertEqual(self.Condition("breakdown"), "stale")
        self.assertEqual(self.Condition("build"), "stale")
        with self.assertRaises(PipelineError):
            self.thing.Run("measure", self.runners)

    def test_running_a_step_again_makes_the_next_stale(self):
        self.ThroughBreakdown()
        self.MeasureAndBake(self.thing)
        self.thing.Run("review", self.runners)
        self.thing.Approve("review", "olur")
        self.thing.Run("build", self.runners)
        self.assertEqual(self.Condition("build"), "passed")
        self.assertEqual(self.Condition("measure"), "stale")
        self.assertEqual(self.Condition("review"), "stale")
        with self.assertRaises(PipelineError):
            self.thing.Run("bake", self.runners)
        self.MeasureAndBake(self.thing)
        self.assertEqual(self.Condition("bake"), "passed")
        with self.assertRaises(PipelineError):
            self.thing.Run("place", self.runners)

    def test_a_rejections_note_stays_open_until_the_step_passes(self):
        self.ThroughBreakdown()
        self.MeasureAndBake(self.thing)
        self.thing.Run("review", self.runners)
        self.thing.Reject("review", "baÅŸlÄ±k da yeterince aynÄ± deÄŸil")
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.Condition("review")[0], "rejected")
        self.assertEqual([note["note"] for note in thing.OpenNotes("review")], ["baÅŸlÄ±k da yeterince aynÄ± deÄŸil"])
        self.MeasureAndBake(thing)
        thing.Run("review", self.runners)
        self.assertEqual(len(thing.OpenNotes("review")), 1)
        thing.Approve("review", "olur")
        self.assertEqual(thing.OpenNotes("review"), [])

    def test_a_step_added_later_starts_pending_in_an_older_object(self):
        path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        del data["steps"]["measure"]
        del data["accepted"]
        with open(path, "w", encoding="utf-8") as file:
            json.dump(data, file)
        thing = Object.Load("crate", self.root)
        self.assertEqual(thing.StateOf("measure")["status"], "pending")
        self.assertEqual(thing.data["accepted"], [])


    def test_a_step_made_by_hand_has_no_run(self):
        with self.assertRaises(PipelineError):
            self.thing.Run("brief", self.runners)

    def test_the_state_file_is_json_with_its_log(self):
        self.thing.Approve("brief", "onay")
        path = os.path.join(Object.FolderOf(self.root, "crate"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        self.assertEqual(data["format"], 1)
        self.assertEqual([entry["event"] for entry in data["log"]], ["made", "passed"])

    def test_files_follow_the_object(self):
        self.assertEqual(self.thing.FileOf("check_model"), "modelling/drafts/crate/check/prop-crate.glb")
        self.thing.data["files"]["sheet_full"] = "{drafts}/turn-01.jpg"
        self.assertEqual(self.thing.FileOf("sheet_full"), "modelling/drafts/crate/turn-01.jpg")


class MeasureJudgementTests(unittest.TestCase):
    """measure.py's judgement of its bands, without Blender."""

    SUMMARY = {"views": {
        "front": {"bands": [{"from": 0.0, "to": 0.144, "mean_mm": 4.0}, {"from": 0.865, "to": 1.009, "mean_mm": 20.4}]},
        "left": {"bands": [{"from": 0.144, "to": 0.288, "mean_mm": 50.2}, {"from": 1.153, "to": 1.298, "mean_mm": 20.7}]},
    }}

    def test_every_band_beyond_the_tolerance_is_a_problem(self):
        import measure
        problems = measure.Judge(self.SUMMARY, 12.0)
        self.assertEqual(problems, ["front 0.86-1.01 m: 20.4 mm", "left 0.14-0.29 m: 50.2 mm", "left 1.15-1.30 m: 20.7 mm"])

    def test_an_accepted_disagreement_covers_only_its_own_bands(self):
        import measure
        accepted = [{"view": "left", "from": 0.0, "to": 0.866, "why": "the end views draw the frame narrower"}]
        problems = measure.Judge(self.SUMMARY, 12.0, accepted)
        self.assertEqual(problems, ["front 0.86-1.01 m: 20.4 mm", "left 1.15-1.30 m: 20.7 mm"])


class SetTests(unittest.TestCase):
    """A set and its parts (G82 k): one look, several models, each part's look a cut of the set's."""

    def setUp(self):
        from PIL import Image
        import runners
        self.runners = runners.RUNNERS
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        whole = Object.Create("yard", "the yard", "yard", "prop-yard", (16.0, 7.5, 9.0), 40000, root=self.root)
        Write(self.root, whole.FileOf("brief"), "the yard's brief")
        whole.Approve("brief", "onay")
        # Two halves of another colour, so a cut shows which half it took.
        picture = Image.new("RGB", (200, 100), (200, 120, 60))
        picture.paste((40, 60, 200), (100, 0, 200, 100))
        path = os.path.join(whole.PathOf("ideas_folder"), "idea-01.jpg")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        picture.save(path)
        Write(self.root, whole.FileOf("ideas"), "gallery")
        whole.Approve("ideas", "", via="app", choice="idea-01")
        Object.Load("yard", self.root).Run("look", self.runners)

    def tearDown(self):
        self.folder.cleanup()

    def Part(self, cut=(100, 0, 200, 100)):
        return Object.CreatePart("yard", "yard_shed", "the yard's shed", cut, (3.0, 2.0, 2.5), 4000, root=self.root)

    def test_the_objects_map_keeps_its_boxes_places(self):
        # The Modelling node's map of its objects is drawn as a graph (combined-modelling.md D45): a box an object,
        # a set's parts folded into it, + New and Assets; its places in objects-map.json beside the objects, told
        # with the list.
        import contextlib
        import io
        import pipeline
        import spaces
        self.Part()
        where = spaces.Spaces(self.root)
        self.assertEqual(spaces.ObjectsMapNames(where), ["yard", "new", "assets"])
        moved = spaces.MoveOnObjectsMap(where, name="yard", at=[48, 16])
        self.assertEqual(moved, {"map": "modelling/objects/objects-map.json", "moved": ["yard"],
                                 "at": {"yard": [48.0, 16.0]}})
        with self.assertRaises(PipelineError):
            spaces.MoveOnObjectsMap(where, name="yard_shed", at=[0, 0])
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
        Answer("objects-map", "--auto", "--json")
        self.assertFalse(os.path.exists(spaces.ObjectsMapPath(self.root)))
        self.assertEqual(Answer("list", "--json")["map"], {})

    def test_a_part_is_cut_from_the_sets_look(self):
        from PIL import Image
        self.Part()
        part = Object.Load("yard_shed", self.root)
        summary = part.Summary()
        self.assertEqual((summary["parent"], summary["cut"], summary["next"]), ("yard", [100, 0, 200, 100], "look"))
        self.assertEqual([row["passed"]["by"] for row in summary["steps"][:2]], ["set", "set"])
        self.assertEqual(part.FileOf("brief"), Object.Load("yard", self.root).FileOf("brief"))
        self.assertEqual(Object.Load("yard", self.root).Summary()["parts"], ["yard_shed"])
        part.Run("look", self.runners)
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Condition("look")[0], "passed")
        cut = Image.open(part.PathOf("look"))
        self.assertEqual(cut.size, (100, 100))
        self.assertGreater(cut.getpixel((50, 50))[2], 150)       # the blue half
        self.assertEqual(part.Summary()["next"], "sheet")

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
        self.assertEqual(part.Condition("sheet")[0], "pending")

    def test_the_split_passes_on_parts_once_they_are_cut(self):
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.Summary()["next"], "split")
        self.Part()
        whole = Object.Load("yard", self.root)
        with self.assertRaises(PipelineError):
            whole.Approve("split", "tek", choice="one")              # it has a part: not one model
        whole.Approve("split", "", via="panel", choice="parts")
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.Condition("split")[0], "passed")
        self.assertEqual(whole.StateOf("split")["passed"]["choice"], "parts")
        # A part is one model, by its set: nothing to choose in it.
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.StateOf("split")["passed"]["choice"], "one")
        self.assertEqual(part.Condition("split")[0], "passed")
        with self.assertRaises(PipelineError):
            part.Approve("split", "onay", choice="one")
        # Another part cut after the choice asks it again, and the set's steps after it wait.
        Object.CreatePart("yard", "yard_gate", "the yard's gate", (0, 0, 100, 100), (2.0, 0.2, 2.0), 1000,
                          root=self.root)
        whole = Object.Load("yard", self.root)
        condition, why = whole.Condition("split")
        self.assertEqual(condition, "stale")
        self.assertIn("its parts", why)
        whole.Approve("split", "iki parÃ§a", choice="parts")
        self.assertEqual(Object.Load("yard", self.root).Condition("split")[0], "passed")

    def test_one_model_turns_stale_when_a_part_is_cut(self):
        Object.Load("yard", self.root).Approve("split", "tek", choice="one")
        self.Part()
        self.assertEqual(Object.Load("yard", self.root).Condition("split")[0], "stale")

    def test_an_object_past_its_look_before_the_split_keeps_its_choice(self):
        # Made before the pipeline asked: its choice is history, from whether it has parts.
        self.Part()
        for name in ("yard", "yard_shed"):
            path = os.path.join(Object.FolderOf(self.root, name), "object.json")
            with open(path, encoding="utf-8") as file:
                data = json.load(file)
            del data["steps"]["split"]
            data["steps"]["sheet"] = {"status": "passed", "runs": 1, "notes": [], "fingerprint": {},
                                      "passed": {"by": "user", "date": "2026-12-05", "words": "onay"}}
            with open(path, "w", encoding="utf-8") as file:
                json.dump(data, file)
        whole, part = Object.Load("yard", self.root), Object.Load("yard_shed", self.root)
        self.assertEqual((whole.StateOf("split")["passed"]["by"], whole.StateOf("split")["passed"]["choice"]),
                         ("history", "parts"))
        self.assertEqual(part.StateOf("split")["passed"]["choice"], "one")
        self.assertEqual(whole.Condition("sheet")[0], "passed")

    def test_a_parts_design_is_its_sets(self):
        self.Part()
        part = Object.Load("yard_shed", self.root)
        for step in ("brief", "ideas"):
            with self.assertRaises(PipelineError):
                part.Approve(step, "onay", choice="idea-01" if step == "ideas" else None)
            with self.assertRaises(PipelineError):
                part.Run(step, self.runners)

    def test_a_parts_pick_is_its_sets(self):
        # Its own record holds no pick; its ideas are the set's pictures, so the one shown is the set's.
        whole = Object.Load("yard", self.root)
        Write(self.root, whole.FileOf("ideas_folder") + "/idea-02.jpg", "idea 2")
        whole.Approve("ideas", "", via="app", choice="idea-02")
        self.Part()
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Chosen(), "idea-02")
        row = next(row for row in part.Summary()["steps"] if row["step"] == "ideas")
        self.assertEqual(row["choice"], "idea-02")
        self.assertEqual(row["ideas"], ["idea-01", "idea-02"])

    def Through(self, name, last, tools):
        """Walk an object's steps from its look's next one to last: the drawing steps run by the fake tools and
        approved, the parts breakdown written and approved, the numbers' steps run."""
        thing = Object.Load(name, self.root)
        if thing.Condition("split")[0] != "passed":
            thing.Approve("split", "onay", choice="parts" if thing.Parts() else "one")
        for step in STEP_NAMES[STEP_NAMES.index("sheet"):STEP_NAMES.index(last) + 1]:
            thing = Object.Load(name, self.root)
            for key in ("sheet_prompt", "closeups_spec", "script", "measures", "kit", "kit_helpers", "panels"):
                if not os.path.exists(thing.PathOf(key)):
                    Write(self.root, thing.FileOf(key), "{}")
            if step == "breakdown":
                Write(self.root, thing.FileOf("breakdown"), "the parts")
            elif not (thing.IsSet() and step == "closeups"):
                thing.Run(step, tools.Runners())
            thing = Object.Load(name, self.root)
            if thing.StateOf(step)["status"] != "passed":
                thing.Approve(step, "onay")

    def test_a_part_passes_its_closeups_with_none_on_the_users_word(self):
        # Sands' Sand Officer's eyes (2026-12-10): a part small and plain enough that the user passes its close-ups
        # with none drawn; its breakdown and its review read its sheet alone, as a set's do.
        tools = FakeTools()
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.Through("yard_shed", "sheet", tools)
        part = Object.Load("yard_shed", self.root)
        with self.assertRaises(PipelineError) as refused:
            part.Approve("closeups", "resimsiz geç")                 # no picture, and none chosen
        self.assertIn("missing", str(refused.exception))
        with self.assertRaises(PipelineError):
            part.Approve("closeups", "resimsiz geç", choice="some")
        part.Approve("closeups", "resimsiz geç", choice="none")
        part = Object.Load("yard_shed", self.root)
        self.assertEqual(part.Condition("closeups")[0], "passed")
        self.assertTrue(part.NoCloseups())
        self.assertEqual(part.StateOf("closeups")["passed"]["choice"], "none")
        steps = dict((step.name, step) for step in __import__("core").STEPS)
        self.assertEqual(part.InputsOf(steps["breakdown"]), ["sheet"])
        self.assertEqual(part.OutputsOf(steps["review"]), ["review"])
        Write(self.root, part.FileOf("breakdown"), "the parts")
        part.Approve("breakdown", "onay")
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("breakdown")[0], "passed")
        # The set itself is no part: its close-ups pass as a set's, never with a choice.
        with self.assertRaises(PipelineError):
            Object.Load("yard", self.root).Approve("closeups", "onay", choice="none")

    def test_a_set_is_built_of_its_parts_where_its_assembly_puts_them(self):
        tools = FakeTools()
        self.Part()
        Object.CreatePart("yard", "yard_gate", "the yard's gate", (0, 0, 100, 100), (2.0, 0.2, 2.0), 1000, root=self.root)
        for part in ("yard_shed", "yard_gate"):
            Object.Load(part, self.root).Run("look", self.runners)
        self.Through("yard", "breakdown", tools)
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.Condition("closeups")[0], "passed")       # a set draws none of its own
        with self.assertRaises(PipelineError) as refused:
            whole.Run("build", tools.Runners())
        self.assertIn("yard_shed's build is pending", str(refused.exception))
        self.Through("yard_shed", "build", tools)
        self.Through("yard_gate", "build", tools)
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard", self.root).Run("build", tools.Runners())
        self.assertIn("no place in the assembly", str(refused.exception))
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        whole.PlacePart("yard_gate", (-6.0, 3.5, 0.0))
        with self.assertRaises(PipelineError):
            whole.PlacePart("crate", (0, 0, 0))
        Object.Load("yard", self.root).Run("build", tools.Runners())
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.Condition("build")[0], "passed")
        self.assertEqual(sorted(key for key in whole.StateOf("build")["fingerprint"] if key.startswith("part:")),
                         ["part:yard_gate:check_model", "part:yard_shed:check_model"])
        # A part built again, a new place, or a new part: the set's build is stale.
        Object.Load("yard_gate", self.root).Run("build", tools.Runners())
        self.assertEqual(Object.Load("yard", self.root).Condition("build")[0], "stale")
        Object.Load("yard", self.root).Run("build", tools.Runners())
        Object.Load("yard", self.root).PlacePart("yard_gate", (-6.0, 3.0, 0.0))
        self.assertEqual(Object.Load("yard", self.root).Condition("build")[0], "stale")
        Object.Load("yard", self.root).Run("build", tools.Runners())
        self.assertEqual(Object.Load("yard", self.root).Condition("build")[0], "passed")
        Object.CreatePart("yard", "yard_lamp", "the yard's lamp", (0, 0, 20, 20), (0.3, 0.3, 3.0), 500, root=self.root)
        condition, why = Object.Load("yard", self.root).Condition("build")
        self.assertEqual(condition, "stale")
        self.assertIn("yard_lamp", why)

    def test_a_vehicle_set_is_placed_of_its_parts_gathered_into_the_rigs_pieces(self):
        # Sands' Dune Brush (D266): a vehicle made of parts is placed of each part's game model where the assembly
        # stands it, gathered into the rig's body, nozzle, steering, glass and wheel by the rig's "pieces".
        import core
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
        self.assertIn("part:yard_gate:game_model", whole.InputsOf(next(step for step in core.STEPS if step.name == "place")))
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

    def test_a_set_whose_parts_go_into_one_another_fails_its_build(self):
        # fit.py's answer for a set (runners.Fit), judged with the build's numbers: Sands' Sand Officer's vest went
        # 52 mm into a body modelled to its outline, and every outline passed (2026-12-10).
        tools = FakeTools()
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.Through("yard", "breakdown", tools)
        self.Through("yard_shed", "build", tools)
        Object.Load("yard", self.root).PlacePart("yard_shed", (0.0, 0.0, 0.0))
        tools.numbers = dict(tools.numbers, fit={"pairs": [], "problems": [
            "yard_shed goes 52.0 mm into yard_gate, over 2 mm (31.0% of it)"]})
        Object.Load("yard", self.root).Run("build", tools.Runners())
        condition, why = Object.Load("yard", self.root).Condition("build")
        self.assertEqual(condition, "failed")
        self.assertIn("goes 52.0 mm into yard_gate", why)

    def test_a_sets_pairs_are_judged_by_the_rules_its_fit_names(self):
        import fit
        pairs = [{"parts": ["body", "vest"], "inside_share": [0.3, 0.001], "deepest_mm": [0.0, 0.2],
                  "nearest_mm": -0.2},
                 {"parts": ["body", "head"], "inside_share": [0.0, 0.0], "deepest_mm": [0.0, 0.0], "nearest_mm": 39.6},
                 {"parts": ["post", "post#2"], "inside_share": [0.0, 0.0], "deepest_mm": [0.0, 0.0], "nearest_mm": 0.5}]
        # A pair no rule names is not judged; the rule's first part is the one that may not go in, whichever way
        # round the pair is listed; a gap is held both ways.
        self.assertEqual(fit.Judge(pairs, {}), [])
        self.assertEqual(fit.Judge(pairs, {"pairs": [{"parts": ["vest", "body"], "inside_mm": 2}]}), [])
        found = fit.Judge(pairs, {"pairs": [{"parts": ["vest", "body"], "inside_mm": 0.1},
                                            {"parts": ["head", "body"], "gap_mm": [20, 35]},
                                            {"parts": ["post", "post"], "gap_mm": [1, 10]},
                                            {"parts": ["eyes", "head"], "inside_mm": 1}]})
        self.assertEqual(len(found), 4)
        self.assertIn("vest goes 0.2 mm into body, over 0.1 mm", found[0])
        self.assertIn("body and head come 39.6 mm apart at the nearest, not 20 to 35 mm", found[1])
        self.assertIn("post and post#2 come 0.5 mm apart", found[2])
        self.assertIn("no parts eyes and head in the set", found[3])

    # ---- the set's build as a graph (combined-modelling.md D37 to D39)
    def Stood(self, graph, node, asked):
        """An assemble's and a measure's run stood in for: an assembled mesh is the words of each part's model at
        its place, and its report the numbers a set's build tells."""
        import assembling
        if node["type"] == "measure":
            Write(self.root, os.path.relpath(asked["out"]["out"], self.root), json.dumps({"views": {}, "problems": []}))
            Write(self.root, os.path.relpath(asked["out"]["overlay"], self.root), "an overlay")
            return 0.1
        if node["type"] != "assemble":
            return None
        names, placed = assembling.Assembled(asked["in"].get("names"), asked["wired"]["parts"], asked["in"]["places"],
                                             len(asked["in"]["parts"]))
        words = []
        for name, path in zip(names, asked["in"]["parts"]):
            with open(path, encoding="utf-8") as file:
                words.append("{0} at {1}: {2}".format(name, json.dumps(placed[name]["at"]), file.read()))
        Write(self.root, os.path.relpath(asked["out"]["out"], self.root), "; ".join(words))
        Write(self.root, os.path.relpath(asked["report"], self.root), json.dumps(
            {"unit": "m", "tris": 24 * len(names), "ngons": 0, "quads": 0, "tri_faces": 24 * len(names),
             "min": [-8.0, -3.0, 0.0], "max": [8.0, 4.5, 9.0], "size": [16.0, 7.5, 9.0],
             "parts": {name: 24 for name in names}}))
        return 0.1

    def Pictured(self, thing, request, runs):
        """The session stood in for: a set's graph of parts and assembles asks it for pictures alone."""
        self.sessions.append(request)
        for job in request.get("pictures", []):
            Write(self.root, os.path.relpath(job["picture"], self.root), "a picture of " + job["node"])
        return {"nodes": {}}

    def Graphed(self, tools):
        """The fake tools, but the build and the bake, which are the graph's own run."""
        import combine
        runners = tools.Runners()
        runners["build"] = lambda thing, **options: combine.Build(thing, session=self.Pictured, process=self.Stood)
        runners["bake"] = lambda thing, **options: combine.Bake(thing, session=self.Pictured, process=self.Stood)
        return runners

    def Yard(self, tools):
        """The yard, a set of a gate and a shed, each built and given its place."""
        self.sessions = []
        self.Part()
        Object.CreatePart("yard", "yard_gate", "the yard's gate", (0, 0, 100, 100), (2.0, 0.2, 2.0), 1000,
                          root=self.root)
        for part in ("yard_shed", "yard_gate"):
            Object.Load(part, self.root).Run("look", self.runners)
        self.Through("yard", "breakdown", tools)
        self.Through("yard_shed", "build", tools)
        self.Through("yard_gate", "build", tools)
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        whole.PlacePart("yard_gate", (-6.0, 3.5, 0.0))
        return Object.Load("yard", self.root)

    def Read(self, thing, key):
        with open(thing.PathOf(key), encoding="utf-8") as file:
            return file.read()

    def test_a_sets_build_is_its_recipe_reckoned_from_its_parts(self):
        import combine
        import recipe
        tools = FakeTools()
        whole = self.Yard(tools)
        # No recipe.json: the plain graph, a part a node, read each time from the set's parts.
        self.assertEqual((whole.HasRecipe(), whole.HasGraph(), recipe.IsWritten(whole)), (False, True, False))
        said = recipe.Read(whole)
        self.assertEqual([(node["id"], node["type"]) for node in said["nodes"]],
                         [("gate", "part"), ("shed", "part"), ("places", "file"), ("whole", "assemble"),
                          ("sheet", "file"), ("bands", "measure"), ("game", "assemble")])
        self.assertEqual((said["nodes"][1]["set"], said["nodes"][3]["in"], said["nodes"][6]["in"]["parts"]),
                         ({"object": "yard_shed"}, {"parts": ["gate", "shed"], "places": "places"},
                          ["gate.baked", "shed.baked"]))
        self.assertEqual((said["model"], said["game"]), ("whole", "game"))
        # The build is that graph run to its model: the parts' checked models where the assembly puts them, the
        # numbers its assemble told, and nothing measured in a session.
        whole.Run("build", self.Graphed(tools))
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.Condition("build")[0], "passed")
        gate, shed = (self.Read(Object.Load(part, self.root), "check_model") for part in ("yard_gate", "yard_shed"))
        self.assertEqual(self.Read(whole, "check_model"),
                         "yard_gate at [-6.0, 3.5, 0.0]: {0}; yard_shed at [4.0, 1.0, 0.0]: {1}".format(gate, shed))
        numbers = whole.StateOf("build")["numbers"]
        self.assertEqual((numbers["tris"], numbers["parts"], numbers["missing"], numbers["bbox_err_mm"],
                          numbers["budget"]), (48, {"yard_gate": 24, "yard_shed": 24}, [], 0.0, 40000))
        self.assertEqual([(row["node"], row["did"]) for row in numbers["recipe"]],
                         [("gate", "kept"), ("shed", "kept"), ("places", "kept"), ("whole", "ran")])
        self.assertTrue(all(request["model"] is None and not request["nodes"] for request in self.sessions))
        self.assertEqual(sorted(key for key in whole.StateOf("build")["fingerprint"] if key.startswith("part:")),
                         ["part:yard_gate:check_model", "part:yard_shed:check_model"])
        # Every node run: what waits on a part's bake is left waiting, the rest made.
        done = combine.Run(whole, session=self.Pictured, process=self.Stood)
        self.assertEqual({row["node"]: row["did"] for row in done["nodes"]},
                         {"gate": "kept", "shed": "kept", "places": "kept", "whole": "fresh", "sheet": "kept",
                          "bands": "ran", "game": "waits"})
        self.assertEqual((done["model"]["did"], combine.Conditions(whole)["game"]),
                         ("fresh", ("waits", "yard_gate has no baked model: its bake has not run")))
        with self.assertRaises(PipelineError) as refused:
            combine.Bake(whole, session=self.Pictured, process=self.Stood)
        self.assertIn("node gate: yard_gate has no baked model: its bake has not run", str(refused.exception))
        # What the editor is told (D38): the set's recipe as reckoned, the game mesh beside the model, and on a
        # part's node the part, its steps and where it stands.
        told = combine.Told(whole)
        self.assertEqual((told["written"], told["parts"], told["model"]["condition"], told["game"]["node"],
                          told["game"]["condition"], told["game"]["file"]),
                         (False, {"of": 2, "built": 2, "baked": 0}, "fresh", "game", "waits",
                          whole.FileOf("bake_model")))
        gate = next(row for row in told["nodes"] if row["id"] == "gate")
        self.assertEqual((gate["type"], gate["ports"], gate["condition"], gate["part"]["object"],
                          gate["part"]["title"], gate["part"]["next"], gate["part"]["recipe"],
                          gate["part"]["built"], gate["part"]["baked"], gate["part"]["placed"]),
                         ("part", {"in": ["object"], "out": ["out", "baked"]}, "kept", "yard_gate",
                          "the yard's gate", "measure", None, True, False, True))
        self.assertEqual([row["step"] for row in gate["part"]["steps"] if row["condition"] == "passed"],
                         ["brief", "ideas", "look", "split", "sheet", "closeups", "breakdown", "build"])
        self.assertEqual(gate["part"]["look"]["path"], Object.Load("yard_gate", self.root).FileOf("look"))
        self.assertTrue(all("part" not in row for row in told["nodes"] if row["type"] != "part"))
        self.assertNotIn("graph", combine.Told(whole, ("gate",))["nodes"][0]["part"])
        self.assertEqual([(wire["from"], wire["port"]) for wire in told["wires"] if wire["to"] == "game"],
                         [("gate", "baked"), ("shed", "baked"), ("places", "out")])
        # A part built again reaches the assemble and the model, and nothing else.
        Object.Load("yard_gate", self.root).Run("build", tools.Runners())
        self.assertEqual(Object.Load("yard", self.root).Condition("build")[0], "stale")
        self.assertEqual(combine.Conditions(whole)["whole"], ("stale", "what parts is wired from changed"))
        Object.Load("yard", self.root).Run("build", self.Graphed(tools))
        whole = Object.Load("yard", self.root)
        self.assertEqual([(row["node"], row["did"]) for row in whole.StateOf("build")["numbers"]["recipe"]],
                         [("gate", "kept"), ("shed", "kept"), ("places", "kept"), ("whole", "ran")])
        # The bake is the graph's game mesh: the baked models put together.  A part baked leaves the build as it
        # was, since a wire takes one of a part's two models.
        for part in ("yard_gate", "yard_shed"):
            Write(self.root, Object.Load(part, self.root).FileOf("bake_model"), "the baked " + part)
        numbers = combine.Bake(whole, session=self.Pictured, process=self.Stood)
        self.assertEqual((numbers["tris"], [(row["node"], row["did"]) for row in numbers["recipe"]]),
                         (48, [("gate", "kept"), ("shed", "kept"), ("places", "kept"), ("game", "ran")]))
        self.assertEqual(self.Read(whole, "bake_model"), "yard_gate at [-6.0, 3.5, 0.0]: the baked yard_gate; "
                                                         "yard_shed at [4.0, 1.0, 0.0]: the baked yard_shed")
        with open(whole.PathOf("bake_stats"), encoding="utf-8") as file:
            self.assertEqual(json.load(file)["parts"], {"yard_gate": 24, "yard_shed": 24})
        self.assertEqual((combine.ModelCondition(whole)[0], combine.ModelCondition(whole, which="game")[0],
                          Object.Load("yard", self.root).Condition("build")[0]), ("fresh", "fresh", "passed"))
        Write(self.root, Object.Load("yard_gate", self.root).FileOf("bake_model"), "the gate baked anew")
        self.assertEqual((combine.ModelCondition(whole)[0], combine.ModelCondition(whole, which="game")[0]),
                         ("fresh", "stale"))
        # A part cut later is a node of the reckoned recipe at once.
        Object.CreatePart("yard", "yard_lamp", "the yard's lamp", (0, 0, 20, 20), (0.3, 0.3, 3.0), 500, root=self.root)
        self.assertEqual([node["id"] for node in recipe.Read(Object.Load("yard", self.root))["nodes"]][:3],
                         ["gate", "lamp", "shed"])

    def test_a_sets_recipe_is_written_to_be_changed(self):
        import assembling
        import recipe
        tools = FakeTools()
        whole = self.Yard(tools)
        whole.Run("build", self.Graphed(tools))
        with self.assertRaises(PipelineError) as refused:
            recipe.Write(Object.Load("yard_shed", self.root))
        self.assertIn("yard_shed is one model", str(refused.exception))
        said = recipe.Write(Object.Load("yard", self.root))
        whole = Object.Load("yard", self.root)
        self.assertEqual((recipe.IsWritten(whole), recipe.Read(whole)), (True, said))
        with self.assertRaises(PipelineError) as refused:
            recipe.Write(whole)
        self.assertIn("recipe.json is written already", str(refused.exception))
        # Written, the recipe is one of the build's inputs: the build is stale until it has run by it.
        self.assertEqual(whole.Condition("build"), ("stale", "its recipe was written since it passed: "
                                                             "modelling/objects/yard/recipe.json"))
        whole.Run("build", self.Graphed(tools))
        self.assertEqual(Object.Load("yard", self.root).Condition("build")[0], "passed")
        # A node between a part and the assemble: its mesh comes from no part, and is placed by the name given.
        Write(self.root, "modelling/types/piece.json", json.dumps(TYPES["piece"]))
        Write(self.root, "modelling/types/piece.py", PIECE)
        nodes = said["nodes"]
        nodes.insert(2, {"id": "mended", "type": "piece", "in": {"base": "shed"}, "set": {"label": "mended"}})
        nodes[4]["in"]["parts"] = ["gate", "mended"]
        Write(self.root, whole.FileOf("recipe"), json.dumps(said))
        with self.assertRaises(ValueError) as refused:
            Object.Load("yard", self.root).Run("build", self.Graphed(tools))
        self.assertIn("mesh 2 of \"parts\" is wired from mended, which is no part", str(refused.exception))
        nodes[4]["set"] = {"names": ["yard_gate", "yard_shed"]}
        Write(self.root, whole.FileOf("recipe"), json.dumps(said))
        whole = Object.Load("yard", self.root)
        whole.Run("build", self.Graphed(tools))
        self.assertIn("yard_shed at [4.0, 1.0, 0.0]: mended on (", self.Read(whole, "check_model"))
        # The node between ran in the run the assemble refused, and is not run again.
        self.assertEqual([(row["node"], row["did"]) for row in whole.StateOf("build")["numbers"]["recipe"]],
                         [("gate", "kept"), ("shed", "kept"), ("mended", "fresh"), ("places", "kept"),
                          ("whole", "ran")])
        # A part is one of the set's, and each of the set's is read on the way to the model.
        for change, words in (
                (lambda: nodes[0]["set"].update(object="crate"),
                 "node 'gate': \"object\" is 'crate': yard's parts are yard_gate, yard_shed"),
                (lambda: (nodes[0]["set"].update(object="yard_gate"), nodes[4]["in"].update(parts=["mended"]),
                          nodes[4]["set"].update(names=["yard_shed"])),
                 "yard_gate is a part of yard that nothing leading to the model reads"),
                (lambda: said.update(game="places"),
                 "\"game\" is 'places', which is values: the set's bake is a mesh")):
            change()
            Write(self.root, whole.FileOf("recipe"), json.dumps(said))
            with self.assertRaises(PipelineError) as refused:
                recipe.Read(Object.Load("yard", self.root))
            self.assertIn(words, str(refused.exception))
        # The rules of an assemble's names and places, which its script follows.
        wired = [{"node": "gate", "output": "out", "part": "yard_gate"}, {"node": "mended", "output": "out"}]
        placed = {"parts": {"yard_gate": {"at": [0, 0, 0]}, "yard_shed": [{"at": [1, 0, 0]}, {"at": [2, 0, 0]}]}}
        self.assertEqual(assembling.Assembled(["yard_gate", "yard_shed"], wired, placed, 2),
                         (["yard_gate", "yard_shed"], placed["parts"]))
        self.assertEqual(assembling.Assembled(None, wired[:1], placed["parts"], 1)[0], ["yard_gate"])
        for names, words in ((["yard_gate"], "\"names\" is a list of 2 names"),
                             (["yard_gate", "yard_gate"], "two meshes are placed by one name (yard_gate)"),
                             (["yard_gate", "yard_lamp"], "yard_lamp has no place in the assembly")):
            with self.assertRaises(ValueError) as refused:
                assembling.Assembled(names, wired, placed, 2)
            self.assertIn(words, str(refused.exception))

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
        self.assertEqual(part.InputsOf([step for step in __import__("core").STEPS if step.name == "look"][0]),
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
        office.Approve("brief", "onay")
        Write(self.root, office.FileOf("ideas_prompt"), "the office alone")
        Object.Load("office", self.root).Run("ideas", tools.Runners(), count=1)
        Object.Load("office", self.root).Approve("ideas", "", via="app", choice="idea-01")
        Object.Load("office", self.root).Run("look", tools.Runners())
        Object.Adopt("yard", "office", root=self.root)
        office = Object.Load("office", self.root)
        self.assertEqual((office.data["parent"], office.SetsDesign()), ("yard", False))
        self.assertEqual(office.FileOf("brief"), "modelling/objects/office/brief.md")
        self.assertEqual(office.Condition("look")[0], "passed")
        office.Reject("brief", "a note of its own")                   # its design is its own: no refusal
        self.assertIn("office", Object.Load("yard", self.root).Parts())
        for set_name, name in (("office", "yard"), ("yard", "office"), ("yard", "yard")):
            with self.assertRaises(PipelineError):
                Object.Adopt(set_name, name, root=self.root)

    def test_a_sets_review_has_no_closeups_of_its_own(self):
        self.Part()
        whole = Object.Load("yard", self.root)
        review = [step for step in __import__("core").STEPS if step.name == "review"][0]
        self.assertEqual(whole.OutputsOf(review), ["review"])
        self.assertNotIn("panels", whole.InputsOf(review))
        crate = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.assertEqual(crate.OutputsOf(review), ["review", "review_close"])

    def test_a_sets_optimize_is_its_parts(self):
        # A set is placed as its parts, each cut to its budget, and shown to the user, by its own optimize: the
        # set's waits for theirs, reads the model each gives the game, and passes on them, not on words.
        import runners
        self.Part()
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        optimize = [step for step in __import__("core").STEPS if step.name == "optimize"][0]
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.OutputsOf(optimize), [])
        self.assertEqual(whole.InputsOf(optimize), ["part:yard_shed:game_model"])
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(whole.FileOf("part:yard_shed:game_model"), shed.FileOf("optimize_model"))
        self.assertEqual(whole.PartsNotReady("optimize"), ["yard_shed's optimize is pending"])
        self.assertEqual(whole.Judge("optimize", {}), [])
        with self.assertRaises(PipelineError) as refused:
            whole.Approve("optimize", "olur")
        self.assertIn("its parts'", str(refused.exception))
        self.assertEqual(runners.Optimize(whole), {"parts": ["yard_shed"]})

    JOINTS = "# the yard\n\n## Joints\n\n```json\n{\"kerb_height\": 0.06, \"bed_height\": 0.02}\n```\n\nThe rest.\n"

    def SetWithJoints(self, tools, joints=None):
        """The yard's breakdown written with its joints and approved, and its shed through its review."""
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.Through("yard", "closeups", tools)
        whole = Object.Load("yard", self.root)
        Write(self.root, whole.FileOf("breakdown"), self.JOINTS if joints is None else joints)
        whole.Approve("breakdown", "ölçüler bunlar")
        self.Through("yard_shed", "review", tools)
        return Object.Load("yard_shed", self.root)

    def test_one_model_alone_has_nothing_to_match(self):
        crate = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.assertTrue(crate.MatchesNothing())
        self.assertEqual(crate.Condition("match"), ("passed", ""))
        match = [step for step in __import__("core").STEPS if step.name == "match"][0]
        self.assertEqual((crate.InputsOf(match), crate.OutputsOf(match)), ([], []))
        with self.assertRaises(PipelineError):
            crate.Run("match", self.runners)
        with self.assertRaises(PipelineError):
            crate.Approve("match", "olur")
        self.assertTrue(Object.Load("yard", self.root).MatchesNothing())    # no parts cut yet: alone too
        self.Part()
        self.assertFalse(Object.Load("yard", self.root).MatchesNothing())
        self.assertFalse(Object.Load("yard_shed", self.root).MatchesNothing())

    def test_a_part_is_built_to_its_sets_joints(self):
        # Sands' user, 2026-12-21: "diğer modeller'le eşitleme, için pipeline'a yeni bir adım ekleyelim"; after the
        # review, to the set's joints written once in its breakdown, by the part's build script mended by Codex.
        import runners
        tools = FakeTools()
        self.Part()
        Object.Load("yard_shed", self.root).Run("look", self.runners)
        self.Through("yard", "closeups", tools)
        self.Through("yard_shed", "review", tools)
        shed = Object.Load("yard_shed", self.root)
        with self.assertRaises(PipelineError):
            shed.Run("optimize", tools.Runners())                      # its match is not through
        with self.assertRaises(PipelineError) as refused:
            shed.Run("match", tools.Runners())                         # the set has no joints yet
        self.assertIn("no joints", str(refused.exception))
        whole = Object.Load("yard", self.root)
        Write(self.root, whole.FileOf("breakdown"), self.JOINTS)
        self.assertEqual(whole.Joints(), {"kerb_height": 0.06, "bed_height": 0.02})
        with self.assertRaises(PipelineError) as refused:
            Object.Load("yard_shed", self.root).Run("match", tools.Runners())   # not approved with the breakdown
        self.assertIn("breakdown", str(refused.exception))
        whole.Approve("breakdown", "ölçüler bunlar")
        # A build script that takes no joints is a mend for Codex.
        Object.Load("yard_shed", self.root).Run("match", tools.Runners())
        condition, why = Object.Load("yard_shed", self.root).Condition("match")
        self.assertEqual(condition, "failed")
        self.assertIn("mend for Codex", why)
        # One that reports a joint off the set's.
        tools.numbers = {"tris": 900, "ngons": 0, "match": {"kerb_height": 0.05, "bed_height": 0.02}}
        Object.Load("yard_shed", self.root).Run("match", tools.Runners())
        condition, why = Object.Load("yard_shed", self.root).Condition("match")
        self.assertEqual(condition, "failed")
        self.assertIn("kerb_height: 0.05 where the set's joints say 0.06", why)
        with self.assertRaises(PipelineError):
            Object.Load("yard_shed", self.root).Approve("match", "olur")
        # Within the object's tolerance (5 mm): it waits for the user's word beside the model as drawn.
        tools.numbers = {"tris": 900, "ngons": 0, "match": {"kerb_height": 0.0585, "bed_height": 0.02}}
        Object.Load("yard_shed", self.root).Run("match", tools.Runners())
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("match")[0], "pending")
        Object.Load("yard_shed", self.root).Approve("match", "artık uç taşıyla buluşuyor")
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(shed.Condition("match")[0], "passed")
        self.assertTrue(shed.Matched())
        self.assertIn("joints", shed.StateOf("match")["fingerprint"])
        optimize = [step for step in __import__("core").STEPS if step.name == "optimize"][0]
        self.assertEqual(shed.InputsOf(optimize), ["match_model", "script", "kit", "kit_helpers"])
        self.assertEqual(shed.FileOf("matched_model"), shed.FileOf("match_model"))
        # The joints file its build script is handed.
        path = runners.WriteJoints(shed)
        with open(path, encoding="utf-8") as file:
            self.assertEqual(json.load(file), {"bed_height": 0.02, "kerb_height": 0.06})
        # The set's breakdown's other words changed leave the match as it was; its joints changed make it stale.
        Write(self.root, whole.FileOf("breakdown"), self.JOINTS.replace("The rest.", "The rest, said again."))
        self.assertEqual(Object.Load("yard_shed", self.root).Condition("match")[0], "passed")
        Write(self.root, whole.FileOf("breakdown"), self.JOINTS.replace("0.06", "0.025"))
        condition, why = Object.Load("yard_shed", self.root).Condition("match")
        self.assertEqual(condition, "stale")
        self.assertIn("its set's joints", why)

    def test_a_part_that_meets_its_sets_joints_passes_as_built(self):
        shed = self.SetWithJoints(FakeTools())
        with self.assertRaises(PipelineError):
            shed.Approve("match", "olduğu gibi", choice="some")
        shed.Approve("match", "zaten buluşuyor", choice="none")
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(shed.Condition("match")[0], "passed")
        self.assertFalse(shed.Matched())
        steps = dict((step.name, step) for step in __import__("core").STEPS)
        self.assertEqual((shed.InputsOf(steps["match"]), shed.OutputsOf(steps["match"])), (["bake_model"], []))
        self.assertEqual(shed.InputsOf(steps["optimize"]), ["bake_model", "script", "kit", "kit_helpers"])
        self.assertEqual(shed.FileOf("matched_model"), shed.FileOf("bake_model"))

    def test_a_set_stands_its_matched_parts_as_matched(self):
        # Sands' user, 2026-12-21: "Önce pipeline'ı düzelt", when the floor channel's set stood its basin as drawn,
        # 15 cm high, where its match had built it to the set's joints, 6 cm, and the game takes that.
        import combine
        steps = dict((step.name, step) for step in __import__("core").STEPS)
        tools = FakeTools()
        shed = self.SetWithJoints(tools)
        Object.Load("yard", self.root).PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        # Passed as built: the set stands the part's models as drawn.
        shed.Approve("match", "zaten buluşuyor", choice="none")
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.InputsOf(steps["build"])[2], "part:yard_shed:check_model")
        self.assertEqual(whole.InputsOf(steps["bake"])[2], "part:yard_shed:bake_model")
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(whole.FileOf("part:yard_shed:assembled_check_model"), shed.FileOf("check_model"))
        self.assertEqual(whole.FileOf("part:yard_shed:assembled_bake_model"), shed.FileOf("bake_model"))
        # Matched: the set's build and bake both stand its model built to the joints, and watch that file.
        path = os.path.join(Object.FolderOf(self.root, "yard_shed"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        data["steps"]["match"] = {"status": "passed", "runs": 1, "notes": [], "why": "", "fingerprint": {},
                                  "passed": {"by": "user", "date": "2026-12-21", "words": "eşitlendi"}}
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(data, indent=1))
        shed = Object.Load("yard_shed", self.root)
        self.assertTrue(shed.Matched())
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.InputsOf(steps["build"])[2], "part:yard_shed:match_model")
        self.assertEqual(whole.InputsOf(steps["bake"])[2], "part:yard_shed:match_model")
        self.assertEqual(whole.FileOf("part:yard_shed:assembled_check_model"), shed.FileOf("match_model"))
        self.assertEqual(whole.FileOf("part:yard_shed:assembled_bake_model"), shed.FileOf("match_model"))
        self.assertEqual([combine.PART_FILES[port] for port in ("out", "baked")],
                         ["assembled_check_model", "assembled_bake_model"])

    def test_a_sets_match_is_its_parts(self):
        import runners
        self.Part()
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        match = [step for step in __import__("core").STEPS if step.name == "match"][0]
        whole = Object.Load("yard", self.root)
        self.assertEqual(whole.OutputsOf(match), [])
        self.assertEqual(whole.InputsOf(match), ["part:yard_shed:matched_model"])
        self.assertEqual(whole.PartsNotReady("match"), ["yard_shed's match is pending"])
        self.assertEqual(whole.Judge("match", {}), [])
        with self.assertRaises(PipelineError) as refused:
            whole.Approve("match", "olur")
        self.assertIn("its parts'", str(refused.exception))
        self.assertEqual(runners.Match(whole), {"parts": ["yard_shed"]})

    def test_a_part_cut_before_the_match_step_keeps_its_steps(self):
        shed = self.SetWithJoints(FakeTools())
        path = os.path.join(Object.FolderOf(self.root, "yard_shed"), "object.json")
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        # As an object.json written before the step: no match, its optimize passed.
        del data["steps"]["match"]
        data["steps"]["optimize"] = {"status": "passed", "runs": 1, "notes": [], "why": "", "fingerprint": {},
                                     "passed": {"by": "user", "date": "2026-12-20", "words": "olur"}}
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(data, indent=1))
        shed = Object.Load("yard_shed", self.root)
        self.assertEqual(shed.StateOf("match")["passed"]["by"], "history")
        self.assertEqual([shed.Condition(step)[0] for step in ("match", "optimize")], ["passed"] * 2)
        self.assertFalse(shed.Matched())
        # Built again, it is matched like any other part.
        shed.Run("build", FakeTools().Runners())
        self.assertEqual(Object.Load("yard_shed", self.root).StateOf("match")["status"], "pending")

    def test_a_set_is_placed_as_its_parts(self):
        # The user, 2026-12-06: "tek parÃ§a olmasÄ± yerine, diÄŸer parÃ§alarÄ±n birleÅŸimi olsun".
        import runners
        self.Part()
        whole = Object.Load("yard", self.root)
        whole.PlacePart("yard_shed", (4.0, 1.0, 0.0), 90)
        whole.PlacePart("yard_shed", (-4.0, 1.0, 0.0), 270, again=True)
        place = [step for step in __import__("core").STEPS if step.name == "place"][0]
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


class MeasureViewTests(unittest.TestCase):
    """measure.py's reading of a sheet's views, on a sheet drawn here, without Blender (the plot stake's lit lens,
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
        import measure
        views = measure.Calibrate(self.Sheet(), (0.12, 0.12, 1.0))
        for view in ("front", "left", "back", "right"):
            x0, y0, x1, y1 = views[view]["box"]
            self.assertLessEqual(abs(y0 % 450 - 80), 1, view)
            self.assertAlmostEqual(views[view]["pixelsPerMetre"], 320.0, delta=2.0)

    def test_a_lamps_glow_and_a_pale_highlight_inside_an_elevation_are_no_holes(self):
        import measure
        front = measure.Calibrate(self.Sheet(), (0.12, 0.12, 1.0))["front"]
        origin_x, origin_y = front["origin"]
        self.assertTrue(front["mask"][256 - origin_y, 250 - origin_x])
        for row in (86, 150, 190):
            self.assertTrue(front["mask"][row - origin_y, 250 - origin_x], row)

    def test_an_opening_the_background_shows_through_stays_open(self):
        import numpy
        import measure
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
        filled = measure.FilledPale(mask, lighter, coloured)
        self.assertTrue(filled[14:20, 14:20].all())
        self.assertTrue(filled[14:20, 40:46].all())
        self.assertFalse(filled[40:46, 14:20].any())
        self.assertFalse(filled[40:46, 40:46].any())

    def test_where_the_model_was_laid_is_kept_in_the_sheets_pixels(self):
        import numpy
        import measure
        mask = numpy.zeros((100, 200), dtype=bool)
        mask[20:60, 30:130] = True
        view = {"mask": mask, "box": (530, 320, 630, 360), "origin": (500, 300), "ground": 60, "turned": False}
        _, _, scale, laid = measure.Place(view, numpy.pad(numpy.ones((40, 100), dtype=bool), 10))
        self.assertEqual(scale, 1.0)
        self.assertEqual(laid, {"x": 530, "y": 320, "width": 100, "height": 40, "turns": 0})

    def test_a_plan_drawn_turned_is_laid_turned(self):
        import numpy
        import measure
        mask = numpy.zeros((100, 200), dtype=bool)
        mask[30:70, 50:150] = True
        view = {"mask": mask, "box": (550, 330, 650, 370), "origin": (500, 300), "ground": None, "turned": True}
        _, _, _, laid = measure.Place(view, numpy.ones((100, 40), dtype=bool))
        self.assertIn(laid["turns"], (1, 3))
        # The plan is fitted in scale too (to within its steps of 1 %).
        self.assertLessEqual(abs(laid["width"] - 100) + abs(laid["height"] - 40), 3)
        self.assertLessEqual(abs(laid["x"] - 550) + abs(laid["y"] - 330), 3)


class SheetAgainstSetTests(unittest.TestCase):
    """measure.Against: a part's sheet held against its set's drawing of it before it is modelled (Sands' Sand
    Officer's body, its arms drawn short of the set's, 2026-12-10)."""

    BACKGROUND = (205, 201, 198)

    def Sheet(self, folder, name, arms):
        """Six cells, three by two: in each elevation and the three-quarter view a dark figure 300 pixels high
        standing on row 400 (850), and across the front and back a bar for its arms, arms pixels to each side of its
        middle; in the plan a disc."""
        import numpy
        from PIL import Image
        pixels = numpy.zeros((900, 1500, 3), dtype=numpy.uint8)
        pixels[:, :] = self.BACKGROUND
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

    def test_a_sheet_drawn_as_its_set_draws_it_is_within_tolerance(self):
        import measure
        with tempfile.TemporaryDirectory() as folder:
            found = measure.Against(self.Sheet(folder, "part.png", 90), self.Sheet(folder, "set.png", 90),
                                    (1.8, 0.6, 3.0), 12)
        self.assertEqual(found["problems"], [])
        self.assertEqual(found["views"]["front"]["across_m"], [1.8, 1.8])

    def test_arms_drawn_short_of_the_sets_are_told_by_how_far_across(self):
        import measure
        with tempfile.TemporaryDirectory() as folder:
            out = os.path.join(folder, "against.jpg")
            found = measure.Against(self.Sheet(folder, "part.png", 70), self.Sheet(folder, "set.png", 90),
                                    (1.8, 0.6, 3.0), 12, out=out)
            self.assertTrue(os.path.exists(out))
        self.assertIn("front 1.400 m across, its set 1.800 m", found["problems"])
        self.assertIn("back 1.400 m across, its set 1.800 m", found["problems"])
        self.assertFalse(any(problem.startswith("left") for problem in found["problems"]))


class VolumeTests(unittest.TestCase):
    """volume.py: the visual hull a sheet's views carve, and the envelope a section closes into (Sands' Sand
    Officer, 2026-12-10)."""

    def test_the_hull_is_what_every_view_draws(self):
        # Each elevation a column 60 pixels wide and 300 high (0.6 by 3 m), the plan a disc 120 across (0.6 m):
        # the hull is the disc stood 3 m high, its section 0.283 m2.
        import math
        import numpy
        import volume
        with tempfile.TemporaryDirectory() as folder:
            path = SheetAgainstSetTests().Sheet(folder, "sheet.png", 30)
            hull, grid = volume.Hull(path, (0.6, 0.6, 3.0), step=0.01)
        sections = hull.sum(axis=(0, 1)) * 0.01 * 0.01
        middle = sections[int(1.5 / 0.01)]
        self.assertAlmostEqual(middle, math.pi * 0.3 * 0.3, delta=0.02)
        self.assertAlmostEqual(int(numpy.where(sections > 0)[0].max()) + 1, 300, delta=1)
        self.assertEqual(grid["views"], ["front", "left", "back", "right", "top"])

    def test_an_envelope_closes_over_a_vest_open_in_front(self):
        # A body's section, a disc, and round it a ring 3 cm off it, open 10 cm at the front (+y): the ring and the
        # body one section, the air between them filled behind and at the sides; the opening itself stays open.
        import numpy
        import volume
        step = 0.005
        ys, xs = numpy.mgrid[-40:40, -40:40] * step
        radius = numpy.hypot(xs, ys)
        body = radius < 0.1
        ring = (radius > 0.13) & (radius < 0.145) & ~((ys > 0.08) & (numpy.abs(xs) < 0.05))
        filled = (body | ring).T[:, :, None]
        envelope = volume.Envelope(filled, step)
        self.assertTrue(envelope[40, 40 - int(0.115 / step), 0])          # the air behind the vest
        self.assertTrue(envelope[40 + int(0.115 / step), 40, 0])          # and at its side
        self.assertFalse(envelope[40, 40 + int(0.115 / step), 0])         # its opening open
        self.assertFalse(envelope[40 + int(0.17 / step), 40, 0])          # and nothing beyond it


class ReliefTests(unittest.TestCase):
    """relief.py: a depth map fitted to a model's depth piece by piece (Sands' Sand Officer, 2026-12-10)."""

    def test_a_depth_map_off_in_step_is_fitted_piece_by_piece(self):
        # A body, round across (10 cm from its middle to its sides), and an arm 12 cm before it: the map's greys
        # follow each one's depth at one scale but are not in step between the two, and the body is drawn 2 cm
        # fuller where the model is round.  Fitted piece by piece, the arm leaves nothing, and the 2 cm is told.
        import numpy
        import relief
        columns = numpy.arange(60)
        depth = numpy.full((60, 60), numpy.nan)
        depth[5:55, 5:35] = 1.0 + 0.1 * ((columns[5:35] - 19.5) / 15.0) ** 2
        depth[20:30, 40:55] = 0.88 + 0.0005 * (columns[40:55] - 47)
        inside = ~numpy.isnan(depth)
        nearness = -numpy.nan_to_num(depth)
        drawn = numpy.zeros_like(nearness)
        drawn[5:55, 5:35] = 0.8 * nearness[5:55, 5:35] + 1.2
        drawn[20:30, 40:55] = 0.8 * nearness[20:30, 40:55] + 1.5
        drawn[25:35, 15:25] += 0.8 * 0.02
        self.assertEqual(len(numpy.unique(relief.Pieces(depth, inside))) - 1, 2)
        a, offset, used = relief.FitDepth(drawn, nearness, inside)
        self.assertAlmostEqual(a, 0.8, delta=0.05)
        left = ((drawn - offset) / a - nearness) * 1000.0
        self.assertLess(abs(left[22:28, 42:53]).max(), 2.0)
        self.assertGreater(left[28:32, 18:22].mean() - left[8:12, 8:12].mean(), 15.0)


class ViewFindingTests(unittest.TestCase):
    """The sheet's views found by review-sheet.py and calibrated by measure.py, on a drawn stand-in: a mast with a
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
        import measure
        sheet = self.Sheet()
        boxes, _ = measure.SheetViews(sheet)
        front = boxes[0]
        self.assertEqual((front[1], front[3]), (40, 501))
        views = measure.Calibrate(sheet, [0.4, 0.4, 2.3])
        self.assertEqual((views["front"]["box"][1], views["front"]["box"][3]), (40, 501))
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 461 / 2.3, places=3)

    def test_a_thin_parts_pixels_are_in_the_outline(self):
        # An antenna 4 px wide is lost in the outline's opening; the light opening that found it keeps it there, or
        # the model's antenna would lie far off a sheet with none (the crew post's left and back views, Sands' G82).
        import measure
        views = measure.Calibrate(self.Sheet(antenna=4), [0.4, 0.4, 2.3])
        front = views["front"]
        left, top = front["origin"]
        self.assertEqual(front["box"][1], 40)
        self.assertTrue(front["mask"][90 - top, 297 - left])

    def test_a_floating_head_is_part_of_its_view(self):
        # Sands' Sand Officer (D251): a round head drawn over its body with a band of background between them, the
        # heads of a row of views level, on a plain background and on a shaded one. Each view is the whole figure,
        # and its scale its whole height.
        import measure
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
            boxes, _ = measure.SheetViews(sheet)
            self.assertEqual(len(boxes), 6)
            for box in boxes:
                self.assertLessEqual(box[1] % 850, 61, msg=str((shaded, box)))
                self.assertGreaterEqual(box[3] % 850, 760, msg=str((shaded, box)))
            views = measure.Calibrate(sheet, [0.3, 0.3, 1.75])
            self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 701 / 1.75, delta=2.0)
            self.assertAlmostEqual(views["right"]["pixelsPerMetre"], 701 / 1.75, delta=2.0)

    def test_a_view_its_set_hides_is_left_out(self):
        # Sands' Sand Officer's eyes, cut from their set's sheet: the head hides them from behind, so the back's cell
        # is empty. Read as it is, the sheet is refused; with the back hidden, every other view is read as before.
        import measure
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
            measure.Calibrate(sheet, [0.34, 0.09, 0.17])
        boxes, _ = measure.SheetViews(sheet, ["back"])
        self.assertEqual(len(boxes), 6)
        self.assertIsNone(boxes[2])
        self.assertTrue(all(box is not None for index, box in enumerate(boxes) if index != 2))
        views = measure.Calibrate(sheet, [0.34, 0.09, 0.17], hidden=["back"])
        self.assertEqual(sorted(views), ["front", "left", "right", "top"])
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 121 / 0.17, delta=2.0)
        self.assertAlmostEqual(views["left"]["pixelsPerMetre"], 121 / 0.17, delta=4.0)

    def test_the_review_renders_the_views_a_measure_left_out(self):
        # The Sand Officer's eyes: measured on the front and the sides alone, their back and plan hidden. The
        # review renders every view, the hidden ones from their own directions, and turns its three-quarter view
        # to the side the left view (or, with it left out, the right one) is seen from.
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "review-sheet.py")
        with open(path, encoding="utf-8") as file:
            source = file.read()
        namespace = {"__name__": "review_sheet_test"}
        exec(compile(source.replace("\nMain()\n", "\n"), path, "exec"), namespace)
        directions, measured = namespace["DIRECTIONS"], namespace["MeasuredDirections"]
        found = measured({"views": {"front": {"seen_from": "front"}, "left": {"seen_from": "left"},
                                    "right": {"seen_from": "right"}}})
        self.assertEqual(sorted(found), sorted(directions))
        self.assertEqual(found["back"], directions["back"])
        swapped = measured({"views": {"front": {"seen_from": "front"}, "right": {"seen_from": "left"}}})
        self.assertEqual(swapped["right"], directions["left"])
        self.assertEqual(swapped["threequarter"][0][0], -found["threequarter"][0][0])

    def test_a_flat_object_takes_its_scale_from_its_width(self):
        # The forecourt's water slab (Sands' G86): 9 m long, 0.3 m high, drawn a little thick on its long views.
        import measure
        from PIL import Image, ImageDraw
        sheet = Image.new("RGB", (2700, 900), (214, 213, 212))
        draw = ImageDraw.Draw(sheet)
        for row, column in ((0, 0), (0, 1), (0, 2), (1, 0), (1, 1), (1, 2)):
            left, top = column * 900, row * 450
            if row == 0 and column in (0, 2) or row == 1 and column == 1:
                draw.rectangle([left + 90, top + 200, left + 809, top + 225], fill=(60, 64, 66))      # 720 x 26 px
            else:
                draw.rectangle([left + 322, top + 200, left + 577, top + 225], fill=(60, 64, 66))     # an end
        views = measure.Calibrate(sheet, [9.0, 3.2, 0.3])
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 720 / 9.0, delta=1.0)
        self.assertAlmostEqual(views["right"]["pixelsPerMetre"], 256 / 3.2, delta=1.0)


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
        import measure
        from PIL import Image
        with tempfile.TemporaryDirectory() as folder:
            sheet = Image.open(self.Sheet(folder, "sheet.png")).convert("RGB")
        boxes, _ = measure.SheetViews(sheet)
        self.assertEqual(measure.ViewsOf(boxes), ["front", "left", "back", "right", "top", "bottom", "threequarter",
                                                  "rearquarter"])
        # The bottom plan's disc, round (600, 675), 60 across each way.
        self.assertEqual(boxes[5], (541, 616, 660, 735))
        views = measure.Calibrate(sheet, (1.8, 0.6, 3.0))
        self.assertEqual(sorted(views), ["back", "bottom", "front", "left", "right", "top"])
        # The bottom plan is read as the top plan is: no ground line, its scale its width over the object's length.
        for plan in ("top", "bottom"):
            self.assertIsNone(views[plan]["ground"])
            self.assertAlmostEqual(views[plan]["pixelsPerMetre"], 119 / 1.8, delta=1.5)
        self.assertAlmostEqual(views["right"]["pixelsPerMetre"], 100.0, delta=1.0)

    def test_an_eight_view_sheet_read_by_its_cells_needs_its_layout(self):
        # A view hidden (or a background too shaded to find the views apart) has the sheet read cell by cell: in
        # four columns when its layout says so, the bottom plan's cell left out when its set hides it.
        import measure
        from PIL import Image
        with tempfile.TemporaryDirectory() as folder:
            sheet = Image.open(self.Sheet(folder, "sheet.png", shaded=True)).convert("RGB")
        boxes, _ = measure.SheetViews(sheet, ["bottom"], "4x2")
        self.assertEqual(len(boxes), 8)
        self.assertIsNone(boxes[5])
        self.assertTrue(all(box is not None for index, box in enumerate(boxes) if index != 5))
        self.assertEqual((boxes[3][0], boxes[3][2]), (1370, 1430))
        views = measure.Calibrate(sheet, (1.8, 0.6, 3.0), hidden=["bottom"], layout="4x2")
        self.assertEqual(sorted(views), ["back", "front", "left", "right", "top"])
        self.assertAlmostEqual(views["front"]["pixelsPerMetre"], 100.0, delta=1.0)

    def test_a_six_view_sheet_is_read_as_it_always_was(self):
        # Every sheet drawn before 2026-12-20, with no layout recorded: six views, no bottom plan.
        import measure
        from PIL import Image
        with tempfile.TemporaryDirectory() as folder:
            sheet = Image.open(SheetAgainstSetTests().Sheet(folder, "set.png", 90)).convert("RGB")
        boxes, _ = measure.SheetViews(sheet)
        self.assertEqual(measure.ViewsOf(boxes), ["front", "left", "back", "right", "top", "threequarter"])
        self.assertEqual(sorted(measure.Calibrate(sheet, (1.8, 0.6, 3.0), layout="3x2")),
                         ["back", "front", "left", "right", "top"])

    def test_a_part_drawn_with_eight_views_is_held_against_a_set_drawn_with_six(self):
        # The Observer's parts are drawn after the change, its set's sheet before it: each sheet read in its own
        # layout, the bottom plan compared with nothing.
        import measure
        with tempfile.TemporaryDirectory() as folder:
            found = measure.Against(self.Sheet(folder, "part.png"), SheetAgainstSetTests().Sheet(folder, "set.png", 90),
                                    (1.8, 0.6, 3.0), 12, layout="4x2", reference_layout="3x2")
        self.assertEqual(found["problems"], [])
        self.assertEqual(sorted(found["views"]), ["back", "front", "left", "right", "top"])

    def test_the_sheet_step_records_the_layout_its_prompt_asked_for(self):
        import runners
        template = os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates", "sheet.txt")
        self.assertEqual(runners.SheetLayout(template), "4x2")
        with tempfile.TemporaryDirectory() as folder:
            old = os.path.join(folder, "sheet.txt")
            with open(old, "w", encoding="utf-8") as file:
                file.write("Layout: six separate views ... Bottom row: right side elevation, top plan view, "
                           "three-quarter view from the front and slightly above.")
            self.assertEqual(runners.SheetLayout(old), "3x2")

    def test_the_prompt_asks_for_true_plans_from_above_and_below(self):
        # The top plan came out in perspective, standing on the ground, its front face and lens seen at both ends.
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates", "sheet.txt"),
                  encoding="utf-8") as file:
            text = file.read()
        for words in ("four equal columns and two rows", "top plan view{top}, bottom plan view{bottom}",
                      "looks straight down on the object from directly above",
                      "looks straight up at its underside from directly below", "stand on no ground",
                      "front edge is at the bottom of the view", "its front edge is at the top"):
            self.assertIn(words, text)
        self.assertNotIn("five elevation and plan views", text)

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
        found = namespace["MeasuredDirections"]({"views": {"front": {"seen_from": "front"},
                                                           "left": {"seen_from": "right"}}})
        self.assertEqual(found["rearquarter"][0][0], -found["threequarter"][0][0])
        self.assertEqual(found["rearquarter"][0][1], -found["threequarter"][0][1])


class SheetViewsTests(unittest.TestCase):
    """What each of the sheet's views shows, said beside its own view, and the sizes the views must share, held
    against one another as soon as the sheet is drawn (modelling-pipeline.md D13; Sands' Observer, whose parts'
    plans and side elevations were drawn again with Nano Banana 3 on 2026-12-21)."""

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

    def Sheet(self, name, left=60, plan=(120, 60), bottom=None):
        """Eight cells, four by two, 400 by 450 pixels, of a box 1.2 m long, 0.6 deep and 0.9 high at 100 pixels a
        metre: the front and back elevations 120 by 90 pixels standing on row 400 (850), the sides 60 (the left
        `left`) by 90, the plans `plan` (the bottom plan `bottom`, or the same) wide and deep, centred, and the two
        three-quarter views a square 100 across."""
        import numpy
        from PIL import Image
        pixels = numpy.zeros((900, 1600, 3), dtype=numpy.uint8)
        pixels[:, :] = self.BACKGROUND
        widths = {0: 120, 1: left, 2: 120, 3: 60}
        for column in range(4):
            x = 400 * column + 200
            half = widths[column] // 2
            pixels[310:400, x - half:x + half] = (40, 90, 160)
        for column, (wide, deep) in ((0, plan), (1, bottom or plan)):
            x, y = 400 * column + 200, 675
            pixels[y - deep // 2:y + deep // 2, x - wide // 2:x + wide // 2] = (40, 90, 160)
        for column in (2, 3):
            x = 400 * column + 200
            pixels[750:850, x - 50:x + 50] = (40, 90, 160)
        path = os.path.join(self.root, name)
        Image.fromarray(pixels).save(path)
        return path

    def Told(self, **drawn):
        import measure
        from PIL import Image
        sheet = Image.open(self.Sheet("sheet.png", **drawn)).convert("RGB")
        found = measure.Calibrate(sheet, (1.2, 0.6, 0.9), layout="4x2")
        return measure.Agreement(found, (1.2, 0.6, 0.9))

    def test_each_view_has_its_own_words_beside_it(self):
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates", "sheet.txt"),
                  encoding="utf-8") as file:
            text = file.read()
        for words in ("front elevation ({front}), left side elevation{left}, back elevation{back}, right side "
                      "elevation{right}.", "top plan view{top}, bottom plan view{bottom}, three-quarter view",
                      "a part hidden behind the object from that side is not drawn in it",
                      "the left and right side elevations have the same outline, mirrored",
                      "never the top plan view turned over", "side by side and never stacked in one column"):
            self.assertIn(words, text)

    def test_a_view_the_look_says_nothing_of_is_left_out(self):
        import pipeline
        import runners
        thing = Object.Create("wing", "the wing", "wing", None, (0.22, 0.03, 0.13), 3000, root=self.root)

        def Said(**views):
            thing.data["look"] = dict(self.LOOK, **views)
            pipeline.Prompt(thing, "sheet", force=True)
            with open(thing.PathOf("sheet_prompt"), encoding="utf-8") as file:
                return file.read()

        said = Said()
        self.assertIn("front elevation (looking at its nozzle), left side elevation, back elevation, right side "
                      "elevation. Bottom row", said)
        self.assertIn("top plan view, bottom plan view, three-quarter view", said)
        self.assertNotIn("()", said)
        self.assertNotIn("{", said)
        self.assertEqual(runners.SheetLayout(thing.PathOf("sheet_prompt")), "4x2")
        # The wing's rules for its side and plan views, each beside its own view, the front's brackets its own.
        said = Said(left="the panel's thin edge; the arm and hub are hidden behind it.", right="  ",
                    bottom="its plain back as a thin bar, the hub at its right end")
        self.assertIn("front elevation (looking at its nozzle), left side elevation (the panel's thin edge; the arm "
                      "and hub are hidden behind it), back elevation, right side elevation. Bottom row", said)
        self.assertIn("top plan view, bottom plan view (its plain back as a thin bar, the hub at its right end), "
                      "three-quarter view", said)
        self.assertEqual(runners.SheetLayout(thing.PathOf("sheet_prompt")), "4x2")
        with self.assertRaises(PipelineError):
            Said(top=["the thin edge"])

    def test_views_drawn_alike_agree(self):
        told = self.Told()
        self.assertEqual(told["problems"], [])
        self.assertEqual(told["drawn_size"], [1.2, 0.6, 0.9])
        self.assertAlmostEqual(told["scale"]["elevations"], 100.0, delta=1.5)
        self.assertAlmostEqual(told["scale"]["plans_to_elevations"], 1.0, delta=0.02)
        self.assertEqual(sorted({check["what"] for check in told["checks"]}),
                         ["depth", "depth at the elevations' length", "height", "length"])

    def test_plans_drawn_smaller_but_alike_agree(self):
        # The Observer's plans were drawn at 0.7 to 0.9 of the elevations' scale, which the measure fits: the
        # scale is told, and judges nothing.
        told = self.Told(plan=(90, 45))
        self.assertEqual(told["problems"], [])
        self.assertAlmostEqual(told["scale"]["plans_to_elevations"], 0.75, delta=0.02)
        self.assertIn("sizes agree within 10 % (plans drawn at 0.7", __import__("measure").AgreementSaid(told))

    def test_a_side_drawn_with_what_it_hides_is_told(self):
        # The wing's left elevation drew its arm and hub, hidden behind the panel from that side: the left and the
        # right drawn apart, each told against the other.
        told = self.Told(left=96)
        self.assertEqual(len(told["problems"]), 2)
        self.assertIn("left elevation depth 0.960 m, 60 % more than right elevation's 0.600 m", told["problems"])
        self.assertTrue(told["problems"][1].startswith("right elevation depth 0.600 m, 38 % less"))

    def test_plans_stubbier_than_the_elevations_are_told(self):
        # The foot's plans: 2.05 to 1 where the elevations are 2.74 to 1; the dish's a full circle.
        told = self.Told(plan=(120, 84))
        self.assertEqual(told["problems"], [
            "top plan 0.840 m deep at the elevations' 1.200 m length, 40 % more than the left elevation, right "
            "elevation and bottom plan's 0.600 m",
            "bottom plan 0.840 m deep at the elevations' 1.200 m length, 40 % more than the left elevation, right "
            "elevation and top plan's 0.600 m"])
        told = self.Told(bottom=(80, 60))
        self.assertTrue(any(problem.startswith("top plan length") for problem in told["problems"]))
        self.assertTrue(any(problem.startswith("bottom plan length") for problem in told["problems"]))

    def test_a_plan_drawn_turned_is_read_by_its_length(self):
        import measure
        found = {"front": {"box": (0, 0, 120, 90), "pixelsPerMetre": 100.0},
                 "left": {"box": (0, 0, 60, 90), "pixelsPerMetre": 100.0},
                 "top": {"box": (0, 0, 60, 120), "pixelsPerMetre": 100.0, "turned": True}}
        told = measure.Agreement(found, (1.2, 0.6, 0.9))
        self.assertEqual(told["problems"], [])
        self.assertEqual(told["drawn"]["top"], {"length": 1.2, "depth": 0.6})

    def test_the_sheet_step_tells_the_views_with_the_sheet(self):
        import runners
        thing = Object.Create("crate", "the crate", "crate", None, (1.2, 0.6, 0.9), 1000, root=self.root)
        thing.data["sheet_layout"] = "4x2"
        os.makedirs(os.path.dirname(thing.PathOf("sheet_full")), exist_ok=True)
        os.replace(self.Sheet("drawn.png", left=96), thing.PathOf("sheet_full"))
        told = runners.ViewsAgree(thing)
        self.assertEqual(len(told["problems"]), 2)
        # A sheet with nothing drawn is told so, never a failed draw.
        from PIL import Image
        Image.new("RGB", (1600, 900), self.BACKGROUND).save(thing.PathOf("sheet_full"), format="PNG")
        told = runners.ViewsAgree(thing)
        self.assertTrue(told["error"])
        self.assertEqual(told["problems"], [])
        self.assertTrue(__import__("measure").AgreementSaid(told).startswith("views not read: "))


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
        import measure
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
        views = measure.Calibrate(Image.fromarray(pixels), (0.06, 0.06, 0.07), layout="4x2")
        for view in ("front", "left", "back", "right"):
            x0, _, x1, _ = views[view]["box"]
            self.assertEqual(x1 - x0, 60, view)

    def test_a_caller_still_giving_the_band_is_refused(self):
        import measure
        from PIL import Image
        with self.assertRaises(TypeError):
            measure.Calibrate(Image.new("RGB", (1600, 900), self.BACKGROUND), (1.0, 1.0, 1.0), 50.0)

    def test_an_object_has_no_band_and_an_old_one_is_read_by_nothing(self):
        thing = Object.Create("lamp", "the lamp", "lamp", None, (0.07, 0.06, 0.07), 1000, root=self.root)
        self.assertNotIn("ground_mm", thing.data)
        thing.data["ground_mm"] = 50.0
        thing.Save()
        self.assertEqual(Object.Load("lamp", self.root).data["ground_mm"], 50.0)

    def test_a_recipe_written_with_the_band_reads_without_it(self):
        import recipe
        said = {"nodes": [{"id": "bands", "type": "measure", "set": {"tolerance_mm": 12.0, "ground_mm": 50.0}},
                          {"id": "other", "type": "file", "set": {"file": "x", "ground_mm": 1}}]}
        recipe.Retire(said)
        self.assertEqual(said["nodes"][0]["set"], {"tolerance_mm": 12.0})
        self.assertEqual(said["nodes"][1]["set"], {"file": "x", "ground_mm": 1})


class RegisterTests(unittest.TestCase):
    """register.py: a close-up's drawing found on its cut, and the panel's camera moved to frame it."""

    def Pictures(self, scale, shift):
        """A cut of shapes and a drawing of it framed otherwise: scale times as large, shifted by shift pixels."""
        import numpy
        from PIL import Image, ImageDraw
        cut = Image.new("RGB", (400, 300), (210, 210, 210))
        pen = ImageDraw.Draw(cut)
        pen.rectangle((60, 50, 220, 200), fill=(40, 150, 60))
        pen.ellipse((250, 120, 360, 230), fill=(40, 40, 40))
        pen.rectangle((90, 80, 180, 120), fill=(240, 240, 235))
        pen.polygon([(280, 40), (380, 60), (300, 100)], fill=(200, 120, 30))
        drawn = Image.new("RGB", (400, 300), (215, 214, 212))
        big = cut.resize((round(400 * scale), round(300 * scale)), Image.LANCZOS)
        drawn.paste(big, (round(shift[0]), round(shift[1])))
        return cut, drawn

    def test_a_drawing_framed_as_its_cut_is_found_at_scale_one(self):
        import register
        cut, drawn = self.Pictures(1.0, (0, 0))
        fit = register.Fit(cut, drawn)
        self.assertAlmostEqual(fit["scale"], 1.0, delta=0.03)
        self.assertLessEqual(abs(fit["shift"][0]) + abs(fit["shift"][1]), 6)

    def test_a_drawing_framed_wider_is_found_and_the_camera_follows(self):
        import register
        cut, drawn = self.Pictures(0.8, (40, 30))
        fit = register.Fit(cut, drawn)
        self.assertAlmostEqual(fit["scale"], 0.8, delta=0.03)
        self.assertAlmostEqual(fit["shift"][0], 40, delta=6)
        self.assertAlmostEqual(fit["shift"][1], 30, delta=6)
        with tempfile.TemporaryDirectory() as folder:
            cut.save(os.path.join(folder, "cut-01-side.jpg"), quality=95)
            drawn.save(os.path.join(folder, "01-side.jpg"), quality=95)
            panels = os.path.join(folder, "panels.json")
            with open(panels, "w", encoding="utf-8") as file:
                json.dump({"cameras": "cut", "panels": [{"image": "01-side.jpg", "target": [0.0, 0.0, 1.0],
                                                         "toward": [-1, 0, 0], "width": 1.0}]}, file)
            register.Register(None, panels)
            with open(panels, encoding="utf-8") as file:
                panel = json.load(file)["panels"][0]
            # Seen from -X with Z up, the picture's right is -Y.  The drawing shows the cut's 1 m at 0.8 of its
            # width, so it frames 1.25 m; its middle lies on the cut at ((200 - 40) / 0.8, (150 - 30) / 0.8) =
            # (200, 150) pixels: the cut's own middle.
            self.assertEqual(panel["cut"], {"target": [0.0, 0.0, 1.0], "width": 1.0})
            self.assertAlmostEqual(panel["width"], 1.25, delta=0.05)
            for got, wanted in zip(panel["target"], [0.0, 0.0, 1.0]):
                self.assertAlmostEqual(got, wanted, delta=0.03)

    def test_cameras_set_by_hand_are_left_alone(self):
        import register
        with tempfile.TemporaryDirectory() as folder:
            panels = os.path.join(folder, "panels.json")
            with open(panels, "w", encoding="utf-8") as file:
                json.dump({"panels": [{"image": "01-side.jpg", "target": [0, 0, 1], "toward": [-1, 0, 0],
                                       "width": 1.0}]}, file)
            self.assertEqual(register.Register(None, panels), {})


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
        passed = self.Answer("approve", "crate", "brief", "--words", "tamam", "--via", "editor", "--json")
        self.assertEqual((passed["condition"], passed["passed"]["words"], passed["passed"]["via"], passed["next"]),
                         ("passed", "tamam", "editor", "ideas"))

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
        self.assertEqual(([note["note"] for note in brief["notes"]], brief["free"]), (["daha sade"], False))
        self.assertEqual(shown["log"][-1]["event"], "rejected")
        with self.assertRaises(PipelineError):
            self.Answer("detail", "barrel")
        # The sheet's grid (M4 b) is read once there is a sheet, as the app's was.
        with self.assertRaises(PipelineError) as raised:
            self.Answer("grid", "crate")
        self.assertIn("no overall sheet", str(raised.exception))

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
        # M6: the node shows the model as it is now, the bake's, else the one placed in the game, and none before.
        def Model():
            return self.Answer("list", "--json")["objects"][0].get("model")
        self.assertIsNone(Model())
        thing = Object.Load("crate", self.root)
        Write(self.root, thing.FileOf("asset"), "glb")
        self.assertEqual(Model()["path"], thing.FileOf("asset"))
        Write(self.root, thing.FileOf("bake_model"), "glb")
        model = Model()
        self.assertEqual(model["path"], thing.FileOf("bake_model"))
        self.assertEqual(model["version"], int(os.path.getmtime(thing.PathOf("bake_model"))))
        # The optimized model is the game's, once there.
        Write(self.root, thing.FileOf("optimize_model"), "glb")
        self.assertEqual(Model()["path"], thing.FileOf("optimize_model"))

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

    def test_the_editors_panel_presses(self):
        # The panel's presses (modelling-pipeline M4 c): a press is the user's yes, words theirs to add or not, an
        # approval told in chat still keeps them; a new object as the app's form made one, its name no object's.
        import contextlib
        import io
        import pipeline
        with self.assertRaises(PipelineError):
            self.Answer("approve", "crate", "brief", "--via", "editor", "--json")
        # --everywhere, retired (D9), is still taken from a caller written before, and changes nothing.
        passed = self.Answer("approve", "crate", "brief", "--via", "panel", "--everywhere", "--json")
        self.assertEqual((passed["condition"], passed["passed"]["via"], "words" in passed["passed"]),
                         ("passed", "panel", False))
        noted = self.Answer("reject", "crate", "brief", "--note", "kapak yok", "--json")
        self.assertEqual(noted["open_notes"], ["kapak yok"])
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "new", "tool_chest", "--title", "the tool chest", "--size", "0.6",
                           "0.4", "0.5", "--budget", "2500", "--panel", "--json"])
        made = json.loads(printed.getvalue())
        self.assertEqual((made["name"], made["asset"], made["next"], made["budget"]),
                         ("tool_chest", "prop-tool-chest", "brief", 2500))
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
        thing.Approve("brief", "onay")
        Write(self.root, thing.FileOf("ideas_prompt"))
        tools = FakeTools()
        Object.Load("crate", self.root).Run("ideas", tools.Runners(), count=1)
        Object.Load("crate", self.root).Approve("ideas", "", via="app", choice="idea-01")
        Object.Load("crate", self.root).Run("look", tools.Runners())
        Object.Load("crate", self.root).Approve("split", "", via="panel", choice="one")
        Write(self.root, thing.FileOf("sheet_prompt"))
        Object.Load("crate", self.root).Run("sheet", tools.Runners())
        Object.Load("crate", self.root).Approve("sheet", "onay")
        shutil.rmtree(os.path.join(self.root, "scratch"))
        self.assertEqual(Object.Load("crate", self.root).Condition("sheet")[0], "absent")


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

    def test_a_vehicle_is_made_to_be_placed_as_its_parts(self):
        kart = Object.Create("kart", "the kart", "kart", None, (2.0, 2.6, 1.7), 20000, root=self.root, kind="vehicle")
        self.assertEqual((kart.data["kind"], kart.data["asset"], kart.FileOf("asset"), kart.data["texture"]),
                         ("vehicle", "vehicle-kart", "assets/models/vehicle-kart-body.glb", 1024))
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
            pipeline.Prompt(thing, "sheet", force=True)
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
        self.assertIn("A-pose", said)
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
        self.assertIn(spoon.PathOf("optimize_model"), said)              # the optimized model, the game's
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
        # Sands' G88 e: the optimized figure is rigged and animated outside the pipeline (Tripo); the place step
        # makes the game's model of the rigged one by modelling.json's "character", refusing a rig older
        # than the optimized model.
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
                                   "options": ["--headwear-colour", "0F6B45"]}
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            self.assertEqual(runners.Place(clerk, dry_run=True), {})
        said = printed.getvalue()
        for word in ("character.py", "--name clerk", "--height 1.75", "--front -z", "--texture-size 1024",
                     "--headwear-colour 0F6B45", os.path.join(self.root, "art", "clerk", "animated.glb")):
            self.assertIn(word, said)
        Write(self.root, "art/character.py")
        with self.assertRaises(PipelineError) as raised:
            runners.PlaceCharacter(clerk, dry_run=False)
        self.assertIn("rig {0} first".format(clerk.FileOf("optimize_model")), str(raised.exception))
        Write(self.root, "art/clerk/animated.glb", "rigged")
        Write(self.root, clerk.FileOf("optimize_model"), "optimized later")
        later = time.time() + 60
        os.utime(clerk.PathOf("optimize_model"), (later, later))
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
            for key in ("ideas_prompt", "sheet_prompt", "closeups_spec", "panels", "script", "kit", "kit_helpers"):
                Write(self.root, thing.FileOf(key))
            thing.Approve("brief", "onay")
            thing.Run("ideas", steps)
            thing.Approve("ideas", "birincisi", choice="idea-01")
            thing.Run("look", steps)
            thing.Approve("split", "tek model", choice="one")
            thing.Run("sheet", steps)
            thing.Approve("sheet", "onaylÄ±yorum")
            thing.Run("closeups", steps)
            thing.Approve("closeups", "onaylÄ±yorum")
            Write(self.root, thing.FileOf("breakdown"), "parts")
            thing.Approve("breakdown", "geÃ§")
            for step in ("build", "measure", "bake", "review"):
                thing.Run(step, steps)
            thing.Approve("review", "olur")
            thing.Run("optimize", steps)
            thing.Approve("optimize", "olur")
            thing.data.update(more)
            thing.Save()
            thing = Object.Load("kart", self.root)
            self.assertEqual(thing.Condition("place")[0], "pending", kind)
            printed = io.StringIO()
            with contextlib.redirect_stdout(printed):
                self.assertEqual(thing.Run("place", runners.RUNNERS, dry_run=True), {"dry_run": True}, kind)
            self.assertIn(shown, printed.getvalue(), kind)
            self.assertEqual(Object.Load("kart", self.root).Summary()["kind"], kind)
            import shutil
            shutil.rmtree(thing.PathOf("ideas_folder").rsplit(os.sep, 1)[0], ignore_errors=True)
            shutil.rmtree(os.path.dirname(thing.PathOf("brief")))

    def test_a_kind_starts_with_the_projects_brief_style_light_and_texture(self):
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
        self.assertEqual((kart.data["texture"], crate.data["texture"]), (2048, 1024))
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
            pipeline.Main(["--project", self.root, "prompt", "kart", "ideas"])
            pipeline.Main(["--project", self.root, "prompt", "crate", "ideas"])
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
            pipeline.Main(["--project", self.root, "prompt", "kart", "ideas", "--force"])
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


# A node's script as a recipe's chain calls it, standing in for a method's program: its part is words, what it
# was called with told in them, so a test reads what it was handed.
PIECE = """import json
import os
import sys
sys.path.insert(0, os.environ["MODELLING_TOOLS"])
import nodekit
asked = nodekit.Asked()
text = asked.inputs["label"]
if "base" in asked.inputs:
    with open(asked.inputs["base"], encoding="utf-8") as file:
        text += " on (" + file.read() + ")"
for path in asked.Input("others", []):
    with open(path, encoding="utf-8") as file:
        text += " with (" + file.read() + ")"
if "line" in asked.inputs:
    text += " along " + json.dumps(asked.inputs["line"])
if "where" in asked.inputs:
    text += " at " + json.dumps(asked.inputs["where"])
text += " deep " + repr(asked.inputs["deep_mm"])
with open(asked.out["out"], "w", encoding="utf-8") as file:
    file.write(text)
nodekit.WriteValues(asked.out["told"], {"length": len(text), "deep": {"mm": asked.inputs["deep_mm"] * 2}})
nodekit.Report(asked, unit=asked.inputs["unit"], length=len(text))
"""

BUY = """import os
import sys
sys.path.insert(0, os.environ["MODELLING_TOOLS"])
import nodekit
asked = nodekit.Asked()
with open(asked.out["out"], "w", encoding="utf-8") as file:
    file.write("LABEL")
nodekit.Report(asked)
"""

TYPES = {
    "piece": {"format": 1, "does": "a piece of text, for a test", "runs": "field", "script": "piece.py",
              "in": {"base": {"kind": "mesh", "optional": True},
                     "others": {"kind": "mesh", "many": True, "optional": True},
                     "line": {"kind": "values", "optional": True},
                     "where": {"kind": "place", "optional": True},
                     "label": {"kind": "text", "default": "piece"},
                     "deep_mm": {"kind": "number", "over": 0, "default": 5.0},
                     "unit": {"kind": "text", "default": "m"}},
              "out": {"out": {"kind": "mesh"}, "told": {"kind": "values"}}},
    "shape": {"format": 1, "does": "two meshes made one in Blender, for a test", "runs": "blender",
              "script": "shape.py",
              "in": {"a": {"kind": "mesh"}, "b": {"kind": "mesh", "many": True, "optional": True},
                     "how": {"kind": "choice", "choices": ["cut", "add"], "default": "cut"},
                     "edge": {"kind": "choice", "choices": ["tool", "band"], "default": "tool"},
                     "band_mm": {"kind": "number", "over": 0, "when": {"edge": ["band"]}},
                     "passes": {"kind": "whole", "from": 1, "to": 8, "optional": True, "with": "voxel_mm"},
                     "voxel_mm": {"kind": "number", "over": 0, "optional": True, "with": "passes"},
                     "where": {"kind": "place", "optional": True}},
              "out": {"out": {"kind": "mesh"}, "found": {"kind": "values"}}},
    "soften": {"format": 1, "does": "a mesh cut by a piece made for it: a group, for a test", "runs": "group",
               "in": {"skin": {"kind": "mesh"}, "deep_mm": {"kind": "number", "over": 0, "default": 2.0},
                      "label": {"kind": "text", "default": "tool"}},
               "nodes": [{"id": "tool", "type": "piece", "in": {"base": "in.skin", "deep_mm": "in.deep_mm",
                                                                   "label": "in.label"}},
                         {"id": "cut", "type": "shape", "in": {"a": "in.skin", "b": "tool"}}],
               "out": {"out": {"kind": "mesh", "from": "cut"}, "tool": {"kind": "mesh", "from": "tool"}}},
    "twice": {"format": 1, "does": "softened twice: a group of groups, for a test", "runs": "group",
              "in": {"skin": {"kind": "mesh"}},
              "nodes": [{"id": "first", "type": "soften", "in": {"skin": "in.skin"}, "set": {"deep_mm": 1.0}},
                        {"id": "second", "type": "soften", "in": {"skin": "first"}}],
              "out": {"out": {"kind": "mesh", "from": "second"},
                      "first_tool": {"kind": "mesh", "from": "first.tool"}}},
}


class RecipeTests(unittest.TestCase):
    """A recipe's rules and its run without Blender (combined-modelling.md G1): the project has types of its own,
    one a process of the field method, which runs on the pipeline's own Python, one a Blender type, whose session
    is stood in for, and one a group of the two."""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        self.thing = Object.Create("crate", "the crate", "crate", "prop-crate", (1.0, 0.5, 0.6), 1000, root=self.root)
        self.tools = FakeTools()
        self.runners = self.tools.Runners()
        self.sessions = []
        self.pictured = []
        for key in ("ideas_prompt", "sheet_prompt", "closeups_spec", "panels"):
            Write(self.root, self.thing.FileOf(key))
        for name in ("piece", "shape", "soften"):
            self.Type(name)
        Write(self.root, "modelling/types/piece.py", PIECE)
        Write(self.root, "modelling/types/shape.py", "def Build(node, kit):\n    pass\n")

    def tearDown(self):
        import project
        project._ACTIVE[:] = []
        project._NODE[:] = []
        self.folder.cleanup()

    def Type(self, name, **changed):
        said = json.loads(json.dumps(TYPES[name]))
        said.update(changed)
        Write(self.root, "modelling/types/{0}.json".format(name), json.dumps(said, indent=1))

    def Condition(self, step):
        return Object.Load("crate", self.root).Condition(step)[0]

    def BuildInputs(self, thing):
        from core import STEPS
        return thing.InputsOf(next(step for step in STEPS if step.name == "build"))

    def Recipe(self, nodes, model=None):
        Write(self.root, self.thing.FileOf("recipe"),
              json.dumps({"format": 2, "nodes": nodes, "model": model or nodes[-1]["id"]}, indent=1))

    def Three(self):
        """A body, a tube shaped to it that reads a file and stands at a place, and the body cut by the tube in
        Blender: the model."""
        Write(self.root, "modelling/objects/crate/smile.json", json.dumps({"line": [1, 2]}))
        nodes = [{"id": "body", "type": "piece", "set": {"label": "body"}},
                 {"id": "smile", "type": "file", "set": {"file": "{object}/smile.json"}},
                 {"id": "tube_at", "type": "where", "set": {"at": [0.0, 0.1, 0.2]}},
                 {"id": "tube", "type": "piece", "in": {"base": "body", "line": "smile", "where": "tube_at"},
                  "set": {"label": "tube"}},
                 {"id": "cut", "type": "shape", "in": {"a": "body", "b": "tube"}}]
        self.Recipe(nodes)
        return nodes

    def Session(self, thing, request, runs):
        """The session stood in for: a mesh is the text of what it was made from, a where its place, and any other
        values a place found and an amount."""
        import placing
        # The pictures it is asked for, written as it would write them: of the nodes it builds, and of the meshes
        # that lie as files.  A session asked for pictures alone is told apart from one that builds.
        for asked in [(node["id"], node["picture"]) for node in request["nodes"] if node.get("picture")] + \
                [(job["node"], job["picture"]) for job in request.get("pictures", [])]:
            os.makedirs(os.path.dirname(asked[1]), exist_ok=True)
            with open(asked[1], "w", encoding="utf-8") as file:
                file.write("a picture of " + asked[0])
        if not request["nodes"] and not request["write"] and not request["model"]:
            self.pictured.append(request)
            return {"nodes": {}}
        self.sessions.append(request)
        made, answer = {}, {"nodes": {}}

        def Taken(source, kind):
            if "value" in source:
                return json.dumps(source["value"])
            if "file" in source:
                with open(source["file"], encoding="utf-8") as file:
                    return "(" + file.read() + ")"
            value = made[(source["node"], source["output"])]
            for key in source["key"]:
                value = value[key]
            return "(" + value + ")" if kind == "mesh" else json.dumps(value)

        for node in request["nodes"]:
            words = ["{0}={1}".format(port, " and ".join(Taken(source, given["spec"]["kind"])
                                                         for source in given["from"]))
                     for port, given in node["in"].items()]
            values = {}
            for port, kind in node["out"].items():
                if kind == "mesh":
                    made[(node["id"], port)] = "{0}[{1}]".format(node["type"], ", ".join(words))
                    continue
                if node["script"] is None:
                    values[port] = placing.Where({name: json.loads(Taken(given["from"][0], "values"))
                                                  for name, given in node["in"].items()})
                else:
                    values[port] = {"at": [0.0, 0.0, 0.5], "amount": 7}
                made[(node["id"], port)] = values[port]
            answer["nodes"][node["id"]] = {"seconds": 0.1, "told": {"inputs": len(words)}, "values": values}
        for entry in request["write"]:
            Write(self.root, os.path.relpath(entry["path"], self.root), made[(entry["node"], entry["output"])])
        if request["model"]:
            answer["stats"] = {"tris": 12, "bbox_err_mm": 0.0, "ngons": 0}
            if "node" in request["model"]:
                Write(self.root, thing.FileOf("check_model"),
                      made[(request["model"]["node"], request["model"]["output"])])
            Write(self.root, thing.FileOf("check_stats"), json.dumps(answer["stats"]))
        return answer

    def Chain(self, **options):
        """Run the graph: what each node did and what was done of the model; what it printed is kept in
        self.printed."""
        import combine
        import contextlib
        import io
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            done = combine.Run(Object.Load("crate", self.root), session=self.Session, **options)
        self.printed = printed.getvalue()
        return {row["node"]: row["did"] for row in done["nodes"]}, done.get("model", {}).get("did")

    def ThroughLook(self):
        PipelineTests.ThroughLook(self)

    def ThroughBreakdown(self):
        PipelineTests.ThroughBreakdown(self)

    def Output(self, name, port="out.glb"):
        with open(os.path.join(self.thing.PathOf("combine"), name, port), encoding="utf-8") as file:
            return file.read()

    def Model(self):
        with open(self.thing.PathOf("check_model"), encoding="utf-8") as file:
            return file.read()

    def RecipeText(self):
        with open(self.thing.PathOf("recipe"), encoding="utf-8") as file:
            return file.read()

    # ---- the types
    def test_a_type_is_refused_for_each_fault_with_its_key_named(self):
        import copy
        import nodetypes
        folder = os.path.join(self.root, "modelling", "types")
        good = TYPES["shape"]
        nodetypes.CheckType("shape", copy.deepcopy(good), "shape.json", folder)
        nodetypes.CheckType("soften", copy.deepcopy(TYPES["soften"]), "soften.json", folder)
        faults = [
            (lambda said: said.update(format=2), ["\"format\" is 2"]),
            (lambda said: said.update(colour="red"), ["keys a type does not know: colour"]),
            (lambda said: said.pop("does"), ["\"does\" says what a node of this type does"]),
            (lambda said: said.update(runs="nurbs"), ["\"runs\" is 'nurbs'"]),
            (lambda said: said.update(runs="builtin"), ["the pipeline's own types are file, where"]),
            (lambda said: said.pop("script"), ["\"script\" is missing: a type that runs in blender is its script"]),
            (lambda said: said.update(script="../shape.py"), ["\"script\" is '../shape.py': a file beside"]),
            (lambda said: said.update(script="other.py"), ["\"script\" names other.py, which is not beside it"]),
            (lambda said: said.update(nodes=[]), ["\"nodes\" is given: only a group holds nodes"]),
            (lambda said: said["in"].update(Skin={"kind": "mesh"}), ["an input is named in lower-case"]),
            (lambda said: said["in"]["a"].update(kind="cloud"), ["input \"a\" says its \"kind\""]),
            (lambda said: said["in"]["a"].update(colour=1), ["input \"a\" has keys an input does not know: colour"]),
            (lambda said: said["in"]["how"].pop("choices"), ["input \"how\" is a choice: its \"choices\" lists"]),
            (lambda said: said["in"]["a"].update(over=0), ["input \"a\" has \"over\", which is a number's"]),
            (lambda said: said["in"]["band_mm"].update(many=True), ["input \"band_mm\" has \"many\""]),
            (lambda said: said["in"]["a"].update(default="x"),
             ["input \"a\" has a default: a mesh comes over a wire"]),
            (lambda said: said["in"]["passes"].update(default=9), ["input \"passes\" has a default that is 9"]),
            (lambda said: said["in"]["passes"].update({"with": "voxel"}),
             ["input \"passes\" is given with \"voxel\", which is not an input"]),
            (lambda said: said["in"]["band_mm"].update(when={"corner": ["band"]}),
             ["input \"band_mm\" is asked for by \"corner\", which is not another input"]),
            (lambda said: said.update(out={}), ["\"out\" is an object"]),
            (lambda said: said["out"]["out"].update(kind="cloud"), ["output \"out\" says its \"kind\""]),
            (lambda said: said["out"]["out"].update({"from": "cut"}),
             ["output \"out\" has \"from\", which is a group's"]),
        ]
        for change, words in faults:
            said = copy.deepcopy(good)
            change(said)
            with self.assertRaises(PipelineError) as raised:
                nodetypes.CheckType("shape", said, "shape.json", folder)
            for word in words:
                self.assertIn(word, str(raised.exception))
            self.assertTrue(str(raised.exception).startswith("shape.json: "))
        with self.assertRaises(PipelineError) as raised:
            nodetypes.CheckType("Shape", copy.deepcopy(good), "Shape.json", folder)
        self.assertIn("a type's name is lower-case letters", str(raised.exception))

    def test_the_types_are_the_engines_and_the_projects_own(self):
        import nodetypes
        library = nodetypes.Library(self.thing)
        self.assertEqual({name: library[name]["of"] for name in ("file", "where", "piece", "shape", "soften")},
                         {"file": "engine", "where": "engine", "piece": "project", "shape": "project",
                          "soften": "project"})
        self.assertEqual(library["piece"]["where"], "modelling/types/piece.json")
        self.assertEqual(nodetypes.First(library["piece"]), "out")
        table = nodetypes.Table(library)
        self.assertIn("piece  (the project's, runs field): a piece of text, for a test", table)
        for port, words in (("deep_mm", "number over 0, 5.0 unless said"), ("band_mm", "number over 0, when edge is "
                                                                             "band"),
                            ("others", "mesh, several, if wanted"), ("how", "cut | add, \"cut\" unless said")):
            self.assertIn("    in   {0:<12} {1}".format(port, words), table)
        self.assertIn("    out  {0:<12} values".format("told"), table)
        # A project's type takes a name of its own, and one that does not read is said with its file.
        Write(self.root, "modelling/types/where.json", json.dumps(TYPES["soften"]))
        with self.assertRaises(PipelineError) as raised:
            nodetypes.Library(self.thing)
        self.assertIn("modelling/types/where.json: the engine has a type 'where'", str(raised.exception))
        Write(self.root, "modelling/types/where.json", "{not json")
        with self.assertRaises(PipelineError) as raised:
            nodetypes.Library(root=self.root)
        self.assertIn("modelling/types/where.json is not JSON", str(raised.exception))

    def test_the_engines_types_read_and_a_graph_of_them_checks(self):
        import nodetypes
        import recipe
        library = nodetypes.Library()
        self.assertEqual(sorted(library), ["assemble", "boolean", "file", "fit", "join", "lay", "measure", "part",
                                           "place", "remesh", "where"])
        self.assertEqual({name: found["runs"] for name, found in library.items()},
                         {"boolean": "blender", "fit": "blender", "join": "blender", "lay": "blender",
                          "place": "blender", "remesh": "blender", "measure": "python", "assemble": "python",
                          "file": "builtin", "where": "builtin", "part": "builtin"})
        # The head's mouth as M2 cut it, and a reference fitted, placed and laid on: every engine type in one graph.
        good = {"format": 2, "model": "whole", "nodes": [
            {"id": "ball", "type": "file", "set": {"file": "{drafts}/kept/ball.glb"}},
            {"id": "tube", "type": "file", "set": {"file": "{drafts}/tube.glb"}},
            {"id": "mouth", "type": "place", "in": {"mesh": "tube"}, "set": {"where": {"at": [0, 0.166, 0.0735]}}},
            {"id": "cut", "type": "boolean", "in": {"a": "ball", "b": "mouth"},
             "set": {"operation": "difference", "edge": "volume", "radius_mm": 2.0, "voxel_mm": 1.3}},
            {"id": "scan", "type": "file", "set": {"file": "{drafts}/kept/scan.glb"}},
            {"id": "scan_at", "type": "fit", "in": {"reference": "scan", "onto": "ball"}},
            {"id": "scan_placed", "type": "place", "in": {"mesh": "scan", "where": "scan_at"}},
            {"id": "laid", "type": "lay", "in": {"skin": "cut", "onto": "scan_placed", "within": "mouth"},
             "set": {"reach_mm": 12.0, "fade_mm": 8.0, "passes": 3, "voxel_mm": 1.3}},
            {"id": "even", "type": "remesh", "in": {"mesh": "laid"}, "set": {"voxel_mm": 1.3}},
            {"id": "whole", "type": "join", "in": {"meshes": ["even", "mouth"]}},
            {"id": "sheet", "type": "file", "set": {"file": "{images}/sheet.png"}},
            {"id": "measured", "type": "measure", "in": {"mesh": "whole", "sheet": "sheet"}}]}
        recipe.Check(good, "recipe.json", self.thing.Resolve, library)
        for node, change, words in (
                (3, {"set": {"operation": "difference", "edge": "band"}},
                 "node 'cut': \"band_mm\" is neither wired nor set, and edge is band"),
                (3, {"set": {"operation": "difference", "radius_mm": 2.0}},
                 "node 'cut': \"radius_mm\" is given, and edge is tool: it is asked for when edge is volume"),
                (3, {"set": {"operation": "carve"}}, "one of difference, union, intersect"),
                (7, {"set": {"reach_mm": 12.0, "fade_mm": 8.0, "passes": 3}},
                 "node 'laid': \"passes\" is given without \"voxel_mm\""),
                (6, {"in": {"mesh": "scan", "where": "scan"}}, "\"where\" takes a place, and 'scan' is a mesh"),
                (11, {"in": {"mesh": "whole", "sheet": "ball"}}, "\"sheet\" takes an image, and 'ball' is a mesh")):
            said = json.loads(json.dumps(good))
            said["nodes"][node].update(change)
            with self.assertRaises(PipelineError) as raised:
                recipe.Check(said, "recipe.json", self.thing.Resolve, library)
            self.assertIn(words, str(raised.exception))

    def test_places_moved_in_the_blend_are_adopted_into_the_recipe(self):
        import combine
        nodes = [{"id": "body", "type": "piece"},
                 {"id": "holes_at", "type": "where", "set": {"places": [{"at": [0.15, 0.0, 0.35], "turn": 30,
                                                                      "mirror": "x"}, {"at": [0, 0, 0.1]}]}},
                 {"id": "holes", "type": "place", "in": {"mesh": "body", "where": "holes_at"}},
                 {"id": "knob", "type": "place", "in": {"mesh": "body"}, "set": {"where": {"at": [0.1, 0, 0.2]}}},
                 {"id": "bar_at", "type": "where", "set": {"at": [0, 0, 0.3], "turn": [0, 90, 0]}},
                 {"id": "bar", "type": "place", "in": {"mesh": "body", "where": "bar_at"}},
                 {"id": "found_at", "type": "where", "in": {"at": "body.told.at"}},
                 {"id": "found", "type": "place", "in": {"mesh": "body", "where": "found_at"}},
                 {"id": "whole", "type": "join", "in": {"meshes": ["holes", "knob", "bar", "found"]}}]
        self.Recipe(nodes)

        def Stood(node, place, at, turn=(0.0, 0.0, 0.0), scale=1.0, mirror=False, moved=False):
            return {"node": node, "place": place, "mirror": mirror, "object": node, "at": list(at),
                    "turn": list(turn), "scale": [scale] * 3, "moved": moved}

        as_built = [Stood("holes", 0, [0.15, 0.0, 0.35], [0, 0, 30]), Stood("holes", 0, [-0.15, 0.0, 0.35], mirror=True),
                    Stood("holes", 1, [0, 0, 0.1]), Stood("knob", 0, [0.1, 0, 0.2]),
                    Stood("bar", 0, [0, 0, 0.3], [0, 90, 0]), Stood("found", 0, [0, 0, 0.5])]
        thing = Object.Load("crate", self.root)
        before = self.RecipeText()
        self.assertEqual(combine.Adopt(thing, read=lambda thing: as_built), ([], []))
        self.assertEqual(self.RecipeText(), before)
        # A hole turned, the knob moved and scaled, the bar moved, a mirrored twin moved (not read), and a place a
        # node found moved (told and left).
        moved = [Stood("holes", 0, [0.15, 0.0, 0.35], [0, 0, 45]), Stood("holes", 0, [-0.3, 0.0, 0.35], mirror=True),
                 Stood("holes", 1, [0, 0, 0.1]), Stood("knob", 0, [0.12, 0, 0.2], scale=1.5),
                 Stood("bar", 0, [0, 0.02, 0.3], [0, 90, 0]), Stood("found", 0, [0, 0, 0.6], moved=True)]
        changes, left = combine.Adopt(thing, dry_run=True, read=lambda thing: moved)
        self.assertEqual(changes, ["holes_at: holes stands at 0.15, 0, 0.35, turned 45",
                                   "knob: knob stands at 0.12, 0, 0.2, scaled 1.5",
                                   "bar_at: bar stands at 0, 0.02, 0.3, turned [0, 90, 0]"])
        self.assertEqual(left, ["found"])
        self.assertEqual(self.RecipeText(), before)
        combine.Adopt(thing, read=lambda thing: moved)
        with open(thing.PathOf("recipe"), encoding="utf-8") as file:
            written = {node["id"]: node for node in json.load(file)["nodes"]}
        self.assertEqual(written["holes_at"]["set"], {"places": [{"at": [0.15, 0.0, 0.35], "turn": 45, "mirror": "x"},
                                                                {"at": [0, 0, 0.1]}]})
        self.assertEqual(written["knob"]["set"], {"where": {"at": [0.12, 0, 0.2], "scale": 1.5}})
        self.assertEqual(written["bar_at"]["set"], {"at": [0, 0.02, 0.3], "turn": [0, 90, 0]})
        self.assertEqual(written["found_at"], nodes[6])
        with self.assertRaises(PipelineError) as raised:
            combine.Adopt(Object.Load("crate", self.root), read=lambda thing: [dict(
                Stood("knob", 0, [0.2, 0, 0.2]), scale=[1.0, 2.0, 1.0])])
        self.assertIn("knob is scaled unevenly in the .blend (1, 2, 1): a place has one scale", str(raised.exception))

    # ---- the recipe's rules
    def test_a_recipe_is_refused_for_each_fault_with_its_node_and_key_named(self):
        import copy
        import nodetypes
        import recipe
        library = nodetypes.Library(self.thing)
        good = {"format": 2, "model": "cut", "nodes": [
            {"id": "ball", "type": "file", "set": {"file": "{drafts}/kept/ball.glb", "made": "by hand"}},
            {"id": "smile", "type": "file", "set": {"file": "smile.json"}},
            {"id": "at", "type": "where", "set": {"places": [{"at": [0.2, 0, 0.1], "mirror": "x"}]}},
            {"id": "tube", "type": "piece", "in": {"base": "ball", "line": "smile", "where": "at"},
             "set": {"deep_mm": 14.5},
             "note": {"feature": "the smile", "needs": ["slot", "curved"], "why": "a slot narrower than the faces"}},
            {"id": "zone", "type": "piece", "in": {"base": "ball", "deep_mm": "tube.told.deep.mm"}},
            {"id": "cut", "type": "shape", "in": {"a": "ball", "b": ["tube", "zone"], "where": "tube.told"},
             "set": {"edge": "band", "band_mm": 6.0, "passes": 3, "voxel_mm": 1.3}},
            {"id": "soft", "type": "soften", "in": {"skin": "cut"}, "set": {"deep_mm": 3.0}}]}
        recipe.Check(copy.deepcopy(good), "recipe.json", self.thing.Resolve, library)

        def Faulty(change):
            said = copy.deepcopy(good)
            change(said, said["nodes"])
            return said

        faults = [
            (lambda said, nodes: said.update(records=[]), ["keys a recipe does not know: records"]),
            (lambda said, nodes: said.update(format=1), ["\"format\" is 1", "is written again as a graph"]),
            (lambda said, nodes: said.update(nodes=[]), ["\"nodes\" is a list"]),
            (lambda said, nodes: said.pop("model"), ["\"model\" names the mesh that is the object's build"]),
            (lambda said, nodes: said.update(model="knob"), ["\"model\" is wired from 'knob', which is not a node"]),
            (lambda said, nodes: said.update(model="tube.told"), ["\"model\" is 'tube.told', which is values"]),
            (lambda said, nodes: nodes[3].update(id="Tube"), ["node 4", "\"id\" is 'Tube'"]),
            (lambda said, nodes: nodes[3].update(id="in"), ["node 4", "and not \"in\""]),
            (lambda said, nodes: nodes[-1].update(id="breakdown"), ["a node is named 'breakdown'", "breakdown step"]),
            (lambda said, nodes: nodes[3].update(id="ball"), ["node 4", "'ball', which a node before it has"]),
            (lambda said, nodes: nodes[3].update(colour="red"), ["node 'tube'", "does not know: colour"]),
            (lambda said, nodes: nodes[3].update(type="nurbs"),
             ["node 'tube'", "\"type\" is 'nurbs': the types are assemble, boolean, file, fit, join, lay, measure, "
              "part, piece, place, remesh, shape, soften, where"]),
            (lambda said, nodes: nodes[3]["note"].update(colour="red"), ["node 'tube'", "\"note\" is words"]),
            (lambda said, nodes: nodes[3]["note"].update(needs="slot"), ["node 'tube'", "\"needs\""]),
            (lambda said, nodes: nodes[3]["in"].update(tool="ball"),
             ["node 'tube'", "\"in\" names tool, which piece has no input of"]),
            (lambda said, nodes: nodes[3]["set"].update(base="ball.glb"),
             ["node 'tube'", "\"base\" is wired and set"]),
            (lambda said, nodes: nodes[3]["in"].update(base="cut"),
             ["node 'tube'", "\"base\" is wired from 'cut', which is not a node before it (the nodes so far: ball"]),
            (lambda said, nodes: nodes[3]["in"].update(base="ball.placed"),
             ["node 'tube'", "\"base\" is wired from 'ball.placed': ball's outputs are out"]),
            (lambda said, nodes: nodes[3]["in"].update(base="smile"),
             ["node 'tube'", "\"base\" takes a mesh, and 'smile' is values"]),
            (lambda said, nodes: nodes[3]["in"].update(line="ball"),
             ["node 'tube'", "\"line\" takes values, and 'ball' is a mesh"]),
            (lambda said, nodes: nodes[3]["in"].update(base=["ball", "ball"]),
             ["node 'tube'", "\"base\" is wired from 2: it takes one"]),
            (lambda said, nodes: nodes[5]["in"].update(b=["tube", "tube"]),
             ["node 'cut'", "\"b\" is wired from one output twice"]),
            (lambda said, nodes: nodes[4]["in"].update(deep_mm="tube.out.mm"),
             ["node 'zone'", "a key is taken of an output that is values, and this is a mesh"]),
            (lambda said, nodes: nodes[4]["in"].update(deep_mm="ball"),
             ["node 'zone'", "\"deep_mm\" takes a number, and 'ball' is a mesh"]),
            (lambda said, nodes: nodes[1]["set"].update(file="smile.txt"),
             ["node 'smile'", "\"file\" is 'smile.txt': its ending says what it is"]),
            (lambda said, nodes: nodes[1]["set"].update(file="C:/smile.json"),
             ["node 'smile'", "\"file\"", "lies in the project"]),
            (lambda said, nodes: nodes[0]["set"].update(file="{home}/ball.glb"),
             ["node 'ball'", "\"file\"", "{drafts}"]),
            (lambda said, nodes: nodes[0]["set"].update(cost="45 credits"),
             ["node 'ball'", "\"cost\" is given without \"script\""]),
            (lambda said, nodes: nodes[0]["set"].pop("file"), ["node 'ball'", "\"file\" is neither wired nor set"]),
            (lambda said, nodes: nodes[3]["set"].update(deep_mm=0),
             ["node 'tube'", "\"deep_mm\" is 0: a number over 0"]),
            (lambda said, nodes: nodes[5]["set"].update(passes=1.5),
             ["node 'cut'", "\"passes\" is 1.5: a whole number"]),
            (lambda said, nodes: nodes[5]["set"].update(passes=9), ["node 'cut'", "\"passes\" is 9: from 1 to 8"]),
            (lambda said, nodes: nodes[5]["set"].update(edge="volume"),
             ["node 'cut'", "\"edge\" is 'volume': one of tool, band"]),
            (lambda said, nodes: nodes[5]["set"].pop("band_mm"),
             ["node 'cut'", "\"band_mm\" is neither wired nor set, and edge is band"]),
            (lambda said, nodes: nodes[5]["set"].update(edge="tool"),
             ["node 'cut'", "\"band_mm\" is given, and edge is tool: it is asked for when edge is band"]),
            (lambda said, nodes: nodes[5]["set"].pop("voxel_mm"),
             ["node 'cut'", "\"passes\" is given without \"voxel_mm\": the two are said together"]),
            (lambda said, nodes: nodes[2]["set"]["places"][0].update(at=[0, 0]),
             ["node 'at'", "its place has an \"at\" that is not three numbers"]),
            (lambda said, nodes: nodes[2]["set"].update(at=[0, 0, 0]),
             ["node 'at'", "\"at\" stands beside \"places\""]),
            (lambda said, nodes: nodes[2].update(set={"turn": 90}), ["node 'at'", "\"at\" is neither wired nor set"]),
            (lambda said, nodes: nodes[2].update(set={"at": [0, 0, 0], "mirror": "y"}),
             ["node 'at'", "\"mirror\" is 'y': one of x"]),
            (lambda said, nodes: nodes[6]["in"].update(skin="smile"),
             ["node 'soft'", "\"skin\" takes a mesh, and 'smile' is values"]),
        ]
        for change, words in faults:
            with self.assertRaises(PipelineError) as raised:
                recipe.Check(Faulty(change), "recipe.json", self.thing.Resolve, library)
            for word in words:
                self.assertIn(word, str(raised.exception))
            self.assertTrue(str(raised.exception).startswith("recipe.json: "))

    def test_a_recipe_that_does_not_read_is_told_and_leaves_the_object_listed(self):
        import recipe
        Write(self.root, self.thing.FileOf("recipe"), "{not json")
        thing = Object.Load("crate", self.root)
        with self.assertRaises(PipelineError) as raised:
            recipe.Read(thing)
        self.assertIn("modelling/objects/crate/recipe.json is not JSON", str(raised.exception))
        # Its steps are still read: the build's fault is said when it runs.
        self.assertEqual(thing.Summary()["next"], "brief")
        self.assertEqual(self.BuildInputs(thing), ["breakdown", "recipe"])

    def test_a_group_is_refused_for_what_its_own_nodes_say(self):
        import recipe
        self.Recipe([{"id": "body", "type": "piece"}, {"id": "soft", "type": "soften", "in": {"skin": "body"}}])
        recipe.Read(Object.Load("crate", self.root))
        inner = TYPES["soften"]["nodes"]
        for nodes, out, words in (
                ([dict(inner[0], **{"in": {"base": "in.hide"}}), inner[1]], None,
                 "modelling/types/soften.json: node 'tool': \"base\" is wired from 'in.hide': the group's inputs are "
                 "skin, deep_mm, label"),
                ([dict(inner[0], **{"in": {"base": "in.deep_mm"}}), inner[1]], None,
                 "node 'tool': \"base\" takes a mesh, and 'in.deep_mm' is a number"),
                ([inner[0], {"id": "cut", "type": "soften", "in": {"skin": "tool"}}], None,
                 "the group holds itself (soften holds soften)"),
                (inner, {"out": {"kind": "mesh", "from": "tool.told"}},
                 "output \"out\" is a mesh, and 'tool.told' is values"),
                (inner, {"out": {"kind": "mesh", "from": "knob"}}, "output \"out\" is wired from 'knob'")):
            self.Type("soften", nodes=nodes, **({"out": out} if out else {}))
            with self.assertRaises(PipelineError) as raised:
                recipe.Read(Object.Load("crate", self.root))
            self.assertIn(words, str(raised.exception))

    # ---- the run
    def test_a_node_is_handed_what_is_wired_and_what_is_set(self):
        self.Three()
        self.assertEqual(self.Chain(), ({"body": "ran", "smile": "kept", "tube_at": "set", "tube": "ran",
                                         "cut": "built"}, "written"))
        self.assertEqual(self.Output("body"), "body deep 5.0")
        self.assertEqual(self.Output("tube"), "tube on (body deep 5.0) along {\"line\": [1, 2]} at {\"at\": [0.0, 0.1, "
                                              "0.2]} deep 5.0")
        with open(os.path.join(self.thing.PathOf("combine"), "tube", "request.json"), encoding="utf-8") as file:
            asked = json.load(file)
        self.assertEqual((asked["node"], asked["type"], asked["size"]), ("tube", "piece", [1.0, 0.5, 0.6]))
        self.assertEqual(sorted(asked["in"]), ["base", "deep_mm", "label", "line", "unit", "where"])
        self.assertTrue(asked["in"]["base"].replace("\\", "/").endswith("drafts/crate/combine/body/out.glb"))
        self.assertEqual(sorted(asked["out"]), ["out", "told"])
        self.assertEqual(json.loads(self.Output("tube", "told.json"))["deep"], {"mm": 10.0})
        # The model is the Blender node's mesh, built from the files the processes wrote.
        self.assertEqual(self.Model(), "shape[a=(body deep 5.0), b=({0}), how=\"cut\", edge=\"tool\"]".format(
            self.Output("tube")))
        self.assertEqual(len(self.sessions), 1)
        asked = self.sessions[0]
        self.assertEqual([node["id"] for node in asked["nodes"]], ["cut"])
        self.assertEqual((asked["write"], asked["model"]["node"], asked["size"], asked["budget"]),
                         ([], "cut", [1.0, 0.5, 0.6], 1000))
        self.assertTrue(asked["blend"].replace("\\", "/").endswith("drafts/crate/combine/crate.blend"))
        self.assertTrue(asked["nodes"][0]["script"].replace("\\", "/").endswith("modelling/types/shape.py"))
        self.assertEqual(self.Chain(), ({"body": "fresh", "smile": "kept", "tube_at": "set", "tube": "fresh",
                                         "cut": "fresh"}, "fresh"))
        self.assertEqual(len(self.sessions), 1)

    def test_a_change_reaches_what_is_downstream_of_it_and_nothing_else(self):
        import combine
        nodes = self.Three()
        nodes.insert(4, {"id": "knob", "type": "piece", "set": {"label": "knob"}})
        nodes[5]["in"]["b"] = ["tube", "knob"]
        self.Recipe(nodes)
        self.Chain()
        fresh = {"body": "fresh", "smile": "kept", "tube_at": "set", "tube": "fresh", "knob": "fresh", "cut": "fresh"}
        self.assertEqual(self.Chain(), (fresh, "fresh"))

        def Conditions():
            return combine.Conditions(Object.Load("crate", self.root))

        # A setting of the knob: the knob and the cut, and no other.
        nodes[4]["set"]["deep_mm"] = 7.0
        self.Recipe(nodes)
        self.assertEqual((Conditions()["knob"], Conditions()["cut"], Conditions()["tube"]),
                         (("stale", "deep_mm is set anew"), ("stale", "what b is wired from changed"), ("fresh", "")))
        self.assertEqual(self.Chain(), (dict(fresh, knob="ran", cut="built"), "written"))
        self.assertIn("knob deep 7.0", self.Model())
        # The file the tube reads: the tube and the cut.
        Write(self.root, "modelling/objects/crate/smile.json", json.dumps({"line": [3]}))
        self.assertEqual(Conditions()["tube"], ("stale", "what line is wired from changed"))
        self.assertEqual(self.Chain(), (dict(fresh, tube="ran", cut="built"), "written"))
        # Where the tube stands: the same two.  A note: nothing.
        nodes[2]["set"]["at"] = [0.0, 0.1, 0.3]
        nodes[3]["note"] = {"why": "words change nothing"}
        self.Recipe(nodes)
        self.assertEqual(self.Chain(), (dict(fresh, tube="ran", cut="built"), "written"))
        nodes[4]["note"] = {"feature": "a knob"}
        self.Recipe(nodes)
        self.assertEqual(self.Chain(), (fresh, "fresh"))
        # The type's script: every node of the type, and what reads them.
        Write(self.root, "modelling/types/piece.py", PIECE.replace(" deep ", " as deep as "))
        self.assertEqual(Conditions()["body"], ("stale", "its type's definition or script changed"))
        self.assertEqual(self.Chain(), (dict(fresh, body="ran", tube="ran", knob="ran", cut="built"), "written"))
        # An output taken away is made again, and what reads it stays: it is made from the same.
        os.remove(os.path.join(self.thing.PathOf("combine"), "knob", "out.glb"))
        self.assertEqual(Conditions()["knob"], ("stale", "its output out is not here"))
        self.assertEqual(self.Chain(), (dict(fresh, knob="ran"), "fresh"))
        os.remove(self.thing.PathOf("check_model"))
        self.assertEqual(self.Chain(), (fresh, "written"))
        # Asked again with force, everything runs.
        self.assertEqual(self.Chain(force=True), (dict(fresh, body="ran", tube="ran", knob="ran", cut="built"),
                                                  "written"))

    def test_one_node_is_run_by_name_with_what_it_reads_and_no_model(self):
        self.Three()
        self.assertEqual(self.Chain(only="tube"), ({"body": "ran", "smile": "kept", "tube_at": "set", "tube": "ran"},
                                                   None))
        self.assertEqual(self.sessions, [])
        self.assertFalse(os.path.exists(self.thing.PathOf("check_model")))
        again = self.Chain(only="tube", force=True)[0]
        self.assertEqual((again["tube"], again["body"]), ("ran", "fresh"))
        # A Blender node asked for by name is built and its mesh written out, with no model and no .blend.
        self.assertEqual(self.Chain(only="cut")[0]["cut"], "built")
        self.assertEqual((self.sessions[0]["model"], self.sessions[0]["blend"]), (None, None))
        self.assertEqual([(entry["node"], entry["output"]) for entry in self.sessions[0]["write"]], [("cut", "out")])
        self.assertTrue(self.Output("cut").startswith("shape[a=(body deep 5.0)"))
        self.assertEqual(self.Chain(only="cut")[0]["cut"], "fresh")
        self.assertEqual(len(self.sessions), 1)
        with self.assertRaises(PipelineError) as raised:
            self.Chain(only="lid")
        self.assertIn("no node 'lid' in the recipe: its nodes are body, smile, tube_at, tube, cut",
                      str(raised.exception))
        self.Chain(only="tube", force=True, dry_run=True)
        self.assertIn("would run tube (asked again)", self.printed)

    def test_a_mesh_node_has_a_picture_and_an_image_is_its_own(self):
        import time
        import combine
        Write(self.root, "modelling/drafts/crate/kept/sheet.jpg", "the sheet")
        self.Recipe(self.Three() + [{"id": "sheet", "type": "file", "set": {"file": "{drafts}/kept/sheet.jpg"}}],
                    model="cut")
        self.Chain()
        # The session renders the node it builds anew, and is asked for the meshes that lie as files with it.
        asked = self.sessions[-1]
        self.assertEqual([node["id"] for node in asked["nodes"] if node["picture"]], ["cut"])
        self.assertEqual(sorted(job["node"] for job in asked["pictures"]), ["body", "tube"])
        self.assertEqual(self.pictured, [])
        told = {row["id"]: row["picture"] for row in combine.Told(Object.Load("crate", self.root))["nodes"]}
        folder = "modelling/drafts/crate/combine/"
        self.assertEqual({name: found and (found["path"], found["of"]) for name, found in told.items()},
                         {"body": (folder + "body/picture.png", "mesh"), "tube": (folder + "tube/picture.png", "mesh"),
                          "cut": (folder + "cut/picture.png", "mesh"), "smile": None, "tube_at": None,
                          "sheet": ("modelling/drafts/crate/kept/sheet.jpg", "image"), "breakdown": None})
        # Fresh, with its pictures there, nothing is asked of Blender; a picture gone is rendered alone, a file's
        # by a session of its own and a Blender node's the next time it is built.
        self.Chain()
        self.assertEqual((len(self.sessions), self.pictured), (1, []))
        os.remove(os.path.join(self.root, folder, "body", "picture.png"))
        os.remove(os.path.join(self.root, folder, "cut", "picture.png"))
        self.Chain()
        self.assertEqual(len(self.sessions), 1)
        self.assertEqual([[job["node"] for job in asked["pictures"]] for asked in self.pictured], [["body"]])
        self.assertIsNone(next(row for row in combine.Told(Object.Load("crate", self.root))["nodes"]
                               if row["id"] == "cut")["picture"])
        self.Chain(force=True)
        self.assertEqual([node["id"] for node in self.sessions[-1]["nodes"] if node["picture"]], ["cut"])
        # A mesh made again has its picture made again: the one there is older than it.
        old = time.time() - 60
        os.utime(os.path.join(self.root, folder, "tube", "picture.png"), (old, old))
        self.Chain()
        self.assertEqual([[job["node"] for job in asked["pictures"]] for asked in self.pictured], [["body"], ["tube"]])

    def test_the_step_map_is_told_as_a_graph_and_its_boxes_are_moved(self):
        # The step map is drawn as the build's graph is (combined-modelling.md D43): a box a step, the breakdown
        # inside the build, each wire what a step reads that another makes, its places in steps-map.json.
        import combine
        import contextlib
        import io
        import pipeline
        thing = Object.Load("crate", self.root)
        rows = {row["id"]: row for row in combine.StepsGraph(thing)}
        self.assertNotIn("breakdown", rows)
        self.assertEqual(list(rows)[:3], ["brief", "ideas", "look"])
        self.assertEqual(rows["sheet"]["makes"], [{"port": "sheet_full", "kind": "image"},
                                                  {"port": "sheet", "kind": "image"}])
        self.assertEqual([(read["port"], read["from"], read["kind"]) for read in rows["build"]["reads"]],
                         [("sheet", "sheet", "image"), ("closeups", "closeups", "image")])
        self.assertEqual([(read["port"], read["from"]) for read in rows["measure"]["reads"]],
                         [("check_model", "build"), ("sheet_full", "sheet")])
        self.assertEqual([(read["port"], read["from"]) for read in rows["place"]["reads"]],
                         [("optimize_model", "optimize"), ("optimize_review", "optimize")])
        self.assertIsNone(rows["build"]["at"])
        moved = combine.Move(thing, "measure", [64, 32], steps=True)
        self.assertEqual(moved, {"object": "crate", "map": "modelling/objects/crate/steps-map.json",
                                 "moved": ["measure"], "at": {"measure": [64.0, 32.0]}})
        self.assertEqual(combine.StepsGraph(thing)[[row["id"] for row in combine.StepsGraph(thing)].index("measure")]
                         ["at"], [64.0, 32.0])
        self.assertFalse(os.path.exists(thing.PathOf("recipe_map")))
        with self.assertRaises(PipelineError):
            combine.Move(thing, "breakdown", [0, 0], steps=True)
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            pipeline.Main(["--project", self.root, "recipe", "crate", "move", "--steps", "--places",
                           '{"brief": [0, 0], "look": [320, 16]}', "--json"])
        self.assertEqual(json.loads(printed.getvalue())["at"],
                         {"brief": [0.0, 0.0], "look": [320.0, 16.0], "measure": [64.0, 32.0]})
        combine.Move(thing, None, None, steps=True)
        self.assertFalse(os.path.exists(thing.PathOf("steps_map")))
        self.assertEqual(Object.Load("crate", self.root).Condition("brief"), thing.Condition("brief"))

    def test_a_node_is_put_on_the_map_and_given_back(self):
        # Where a node stands on the editor's map (combined-modelling.md G6) is kept beside the recipe, told with
        # the graph, and is no part of the build.
        import combine
        import contextlib
        import io
        import pipeline

        def Answer(*arguments):
            printed = io.StringIO()
            with contextlib.redirect_stdout(printed):
                pipeline.Main(["--project", self.root, "recipe", "crate", "move"] + list(arguments))
            return printed.getvalue()

        def Places():
            return {row["id"]: row["at"] for row in combine.Told(Object.Load("crate", self.root))["nodes"]}

        self.Type("twice")
        self.Recipe([{"id": "body", "type": "piece", "set": {"label": "body"}},
                     {"id": "soft", "type": "soften", "in": {"skin": "body"}, "set": {"label": "blade"}}])
        self.Chain()
        fresh = self.Chain()
        thing = Object.Load("crate", self.root)
        where = self.thing.PathOf("recipe_map")
        self.assertEqual((Places(), os.path.exists(where)), ({"body": None, "soft": None, "breakdown": None}, False))
        self.assertEqual(combine.Move(thing, "body", [120.04, -35.0]),
                         {"object": "crate", "map": "modelling/objects/crate/recipe-map.json", "moved": ["body"],
                          "at": {"body": [120.0, -35.0]}})
        # An inner node of a group has a place of its own, told on its plain row.
        self.assertEqual(json.loads(Answer("--id", "soft/cut", "--at", "300", "40.5", "--json"))["at"],
                         {"body": [120.0, -35.0], "soft/cut": [300.0, 40.5]})
        self.assertEqual(Places(), {"body": [120.0, -35.0], "soft": None, "breakdown": None})
        told = combine.Told(thing)
        self.assertEqual({plain["id"]: plain["at"] for plain in told["nodes"][1]["plain"]}["soft/cut"], [300.0, 40.5])
        with open(where, encoding="utf-8") as file:
            self.assertEqual(json.load(file), {"format": 1, "at": {"body": [120.0, -35.0], "soft/cut": [300.0, 40.5]}})
        # Nothing is made again for it.
        self.assertEqual(self.Chain(), fresh)
        # The breakdown's box (combined-modelling.md D41) stands where it is put too, and nothing is made for it.
        combine.Move(thing, "breakdown", [-160, 0])
        self.assertEqual(Places()["breakdown"], [-160.0, 0.0])
        self.assertEqual(self.Chain(), fresh)
        combine.Move(thing, "breakdown", None)
        # Several at once, as nodes dragged together are: all of them, or none when one cannot be.
        self.assertEqual(json.loads(Answer("--places", '{"soft": [16, 32], "body": [0, -48]}', "--json")),
                         {"object": "crate", "map": "modelling/objects/crate/recipe-map.json",
                          "moved": ["body", "soft"],
                          "at": {"body": [0.0, -48.0], "soft/cut": [300.0, 40.5], "soft": [16.0, 32.0]}})
        self.assertIn("body, soft stand where they were put", Answer("--places", '{"soft": [16, 32], "body": [0, -48]}'))
        for places, said in (('{"body": [1, 2], "lid": [3, 4]}', "no node 'lid' in the recipe"),
                             ('{"body": [1, 2], "soft": [3]}', "two numbers within 100000"),
                             ('{"body": "here"}', "two numbers within 100000"),
                             ("{}", "places are nodes and where each stands"),
                             ("[1, 2]", "places are nodes and where each stands"),
                             ('{"body": ', "--places is JSON")):
            with self.assertRaises(PipelineError) as raised:
                Answer("--places", places)
            self.assertIn(said, str(raised.exception))
        with self.assertRaises(PipelineError) as raised:
            Answer("--id", "body", "--places", '{"body": [1, 2]}')
        self.assertIn("move takes --id", str(raised.exception))
        self.assertEqual(combine.ReadMap(thing), {"body": [0.0, -48.0], "soft/cut": [300.0, 40.5], "soft": [16.0, 32.0]})
        combine.Move(thing, "soft", None)
        combine.Move(thing, "body", [120.04, -35.0])
        # What cannot be: a node the recipe has not, a place with no node, numbers that are none, neither or both.
        for arguments, said in ((("--id", "lid", "--at", "1", "2"), "no node 'lid' in the recipe: its nodes are body, soft"),
                                (("--at", "1", "2"), "a place is a node's"),
                                (("--id", "body", "--at", "1", "inf"), "two numbers within 100000"),
                                (("--id", "body"), "move takes --id <node> --at <across> <down>, or --auto"),
                                (("--id", "body", "--at", "1", "2", "--auto"), "move takes --id")):
            with self.assertRaises(PipelineError) as raised:
                Answer(*arguments)
            self.assertIn(said, str(raised.exception))
        # A place of a node the recipe no longer has is let go as the map is written; a file that does not read
        # is no places.
        self.Recipe([{"id": "body", "type": "piece", "set": {"label": "body"}}])
        self.assertIn("body stands where the layout puts it", Answer("--id", "body", "--auto"))
        self.assertFalse(os.path.exists(where))
        combine.Move(thing, "body", [1, 2])
        self.assertIn("body stands where the layout puts it", Answer("--auto"))
        self.assertIn("nothing was moved", Answer("--auto"))
        Write(self.root, "modelling/objects/crate/recipe-map.json", "{\"at\": {\"body\": [1, \"two\"]}, ")
        self.assertEqual(Places(), {"body": None, "breakdown": None})

    def test_a_kept_file_changed_is_seen(self):
        import combine
        Write(self.root, "modelling/drafts/crate/kept/ball.glb", "the sculpt")
        self.Recipe([{"id": "ball", "type": "file", "set": {"file": "{drafts}/kept/ball.glb", "made": "by hand"}},
                     {"id": "tube", "type": "piece", "in": {"base": "ball"}}])
        self.assertEqual(self.Chain(), ({"ball": "kept", "tube": "ran"}, "written"))
        # A mesh a process made is the model as it lies.
        self.assertEqual(self.Model(), "piece on (the sculpt) deep 5.0")
        self.assertEqual((self.sessions[0]["nodes"], "file" in self.sessions[0]["model"]), ([], True))
        self.assertEqual(self.Chain(), ({"ball": "kept", "tube": "fresh"}, "fresh"))
        Write(self.root, "modelling/drafts/crate/kept/ball.glb", "the sculpt, gone on with")
        thing = Object.Load("crate", self.root)
        self.assertEqual(combine.Conditions(thing)["tube"], ("stale", "what base is wired from changed"))
        self.assertEqual(combine.ModelCondition(thing)[0], "stale")
        self.assertEqual(self.Chain(), ({"ball": "kept", "tube": "ran"}, "written"))
        self.assertIn("on (the sculpt, gone on with)", self.Model())
        os.remove(os.path.join(self.root, "modelling", "drafts", "crate", "kept", "ball.glb"))
        thing = Object.Load("crate", self.root)
        self.assertEqual(combine.Conditions(thing),
                         {"ball": ("missing", "modelling/drafts/crate/kept/ball.glb is not there"),
                          "tube": ("waits", "ball's file is not there")})
        with self.assertRaises(PipelineError) as raised:
            self.Chain()
        self.assertIn("node ball's file is not there: modelling/drafts/crate/kept/ball.glb", str(raised.exception))

    def test_nothing_is_bought_without_the_spend_and_never_by_a_build(self):
        import combine
        Write(self.root, "modelling/objects/crate/nodes/buy.py", BUY.replace("LABEL", "bought"))
        self.Recipe([{"id": "body", "type": "piece", "set": {"label": "body"}},
                     {"id": "scan", "type": "file", "set": {"file": "{drafts}/scan.glb", "script": "nodes/buy.py",
                                                            "cost": "45 Tripo credits"}},
                     {"id": "cut", "type": "shape", "in": {"a": "body", "b": "scan"}}])
        scan = os.path.join(self.root, "modelling", "drafts", "crate", "scan.glb")
        for options in ({}, {"spend": True}, {"only": "cut"}, {"force": True, "spend": True}):
            with self.assertRaises(PipelineError) as raised:
                self.Chain(**options)
            self.assertIn("node scan is bought, and nothing is bought by a build: 45 Tripo credits",
                          str(raised.exception))
            self.assertIn("pipeline.py combine crate --node scan --spend", str(raised.exception))
            self.assertFalse(os.path.exists(scan))
        with self.assertRaises(PipelineError):
            combine.Build(Object.Load("crate", self.root), session=self.Session)
        self.assertEqual(combine.Conditions(Object.Load("crate", self.root))["scan"],
                         ("missing", "not bought yet: 45 Tripo credits"))
        # Asked by name with the spend, it is bought once; after that it is its file.
        self.assertEqual(self.Chain(only="scan", spend=True), ({"scan": "bought"}, None))
        self.assertIn("buying scan: 45 Tripo credits", self.printed)
        with open(scan, encoding="utf-8") as file:
            self.assertEqual(file.read(), "bought")
        self.assertEqual(self.Chain(only="scan", spend=True), ({"scan": "kept"}, None))
        self.assertEqual(self.Chain(force=True, spend=True), ({"body": "ran", "scan": "kept", "cut": "built"},
                                                              "written"))
        Write(self.root, "modelling/objects/crate/nodes/buy.py", BUY.replace("LABEL", "bought again"))
        self.assertEqual(self.Chain(), ({"body": "fresh", "scan": "kept", "cut": "fresh"}, "fresh"))
        self.assertEqual(self.Chain(only="scan", spend=True, force=True), ({"scan": "bought"}, None))
        self.assertEqual(self.Chain(), ({"body": "fresh", "scan": "kept", "cut": "built"}, "written"))
        self.assertIn("b=(bought again)", self.Model())

    def test_a_mesh_in_another_unit_is_refused(self):
        self.Recipe([{"id": "body", "type": "piece", "set": {"unit": "mm"}}])
        with self.assertRaises(PipelineError) as raised:
            self.Chain()
        self.assertIn("node body's report says its unit is 'mm': a mesh is made in metres", str(raised.exception))
        Write(self.root, "modelling/types/piece.py", PIECE.replace("nodekit.Report", "#"))
        with self.assertRaises(PipelineError) as raised:
            self.Chain()
        self.assertIn("node body's script wrote no report", str(raised.exception))
        Write(self.root, "modelling/types/piece.py", PIECE.replace("with open(asked.out", "raise SystemExit(3)\nwith "
                                                                                           "open(asked.out"))
        with self.assertRaises(PipelineError) as raised:
            self.Chain()
        self.assertIn("node body failed (exit 3); its log modelling/drafts/crate/combine/logs/body-01.log",
                      str(raised.exception))

    def test_one_type_is_used_twice_and_a_mesh_is_what_it_is_wired_to(self):
        import combine
        # D16: the same type with other settings and other wires; one mesh a tool in one place, a base in another.
        self.Recipe([{"id": "body", "type": "piece", "set": {"label": "body"}},
                     {"id": "tube", "type": "piece", "in": {"base": "body"}, "set": {"label": "tube", "deep_mm": 14.5}},
                     {"id": "zone", "type": "piece", "in": {"base": "body"}, "set": {"label": "zone", "deep_mm": 30.0}},
                     {"id": "cut", "type": "shape", "in": {"a": "body", "b": "tube"}},
                     {"id": "kept", "type": "shape", "in": {"a": "zone", "b": ["cut", "tube"]}, "set": {"how": "add"}}],
                    model="cut")
        self.assertEqual(self.Chain(), ({"body": "ran", "tube": "ran", "zone": "ran", "cut": "built", "kept": "built"},
                                        "written"))
        self.assertEqual([node["id"] for node in self.sessions[0]["nodes"]], ["cut", "kept"])
        kept = self.sessions[0]["nodes"][1]["in"]
        self.assertEqual(kept["b"]["from"][0], {"node": "cut", "output": "out", "key": []})
        self.assertIn("file", kept["b"]["from"][1])
        self.assertEqual(kept["how"]["from"], [{"value": "add"}])
        # The build takes what leads to the model, and leaves the rest.
        Write(self.root, "modelling/types/piece.py", PIECE.replace(" deep ", " as deep as "))
        combine.Build(Object.Load("crate", self.root), session=self.Session)
        self.assertEqual([node["id"] for node in self.sessions[1]["nodes"]], ["cut"])
        thing = Object.Load("crate", self.root)
        self.assertEqual({name: found[0] for name, found in combine.Conditions(thing).items()},
                         {"body": "fresh", "tube": "fresh", "zone": "stale", "cut": "fresh", "kept": "stale"})

    def test_a_group_is_one_node_laid_open_used_twice_and_nested(self):
        import combine
        import recipe
        self.Type("twice")
        self.Recipe([{"id": "body", "type": "piece", "set": {"label": "body"}},
                     {"id": "soft", "type": "soften", "in": {"skin": "body"}, "set": {"label": "blade"}},
                     {"id": "more", "type": "twice", "in": {"skin": "soft"}},
                     {"id": "seen", "type": "piece", "in": {"base": "more.first_tool", "others": ["soft.tool"]}}],
                    model="more")
        thing = Object.Load("crate", self.root)
        plain, model, tops, game = recipe.Laid(recipe.Read(thing), recipe.LibraryOf(thing))
        self.assertEqual([(node["id"], node["type"], node["of"]) for node in plain],
                         [("body", "piece", "body"), ("soft/tool", "piece", "soft"), ("soft/cut", "shape", "soft"),
                          ("more/first/tool", "piece", "more"), ("more/first/cut", "shape", "more"),
                          ("more/second/tool", "piece", "more"), ("more/second/cut", "shape", "more"),
                          ("seen", "piece", "seen")])
        self.assertEqual(model, {"node": "more/second/cut", "output": "out", "key": []})
        self.assertEqual(tops["more"]["first_tool"], {"node": "more/first/tool", "output": "out", "key": []})
        by_id = {node["id"]: node for node in plain}
        # A group's input goes where its nodes wire it: a wire stays a wire, a value written becomes a setting,
        # and one left out takes the group's default.
        self.assertEqual(by_id["soft/tool"]["in"], {"base": [{"node": "body", "output": "out", "key": []}]})
        self.assertEqual(by_id["soft/tool"]["set"], {"deep_mm": 2.0, "label": "blade"})
        self.assertEqual(by_id["more/first/tool"]["set"], {"deep_mm": 1.0, "label": "tool"})
        self.assertEqual(by_id["more/second/cut"]["in"]["a"], [{"node": "more/first/cut", "output": "out", "key": []}])
        self.assertEqual(by_id["seen"]["in"]["base"], [{"node": "more/first/tool", "output": "out", "key": []}])
        done, model = self.Chain()
        self.assertEqual((done["soft/tool"], done["soft/cut"], done["more/second/cut"], model),
                         ("ran", "built", "built", "written"))
        self.assertEqual(self.Output("soft.tool"), "blade on (body deep 5.0) deep 2.0")
        self.assertEqual(self.Output("more.first.tool"),
                         "tool on (shape[a=(body deep 5.0), b=(blade on (body deep 5.0) deep 2.0), how=\"cut\", "
                         "edge=\"tool\"]) deep 1.0")
        # A process inside a group reads a Blender node: a session before it, writing that mesh out, and the
        # last one the model's.
        self.assertEqual([[node["id"] for node in asked["nodes"]] for asked in self.sessions],
                         [["soft/cut"], ["soft/cut", "more/first/cut"],
                          ["soft/cut", "more/first/cut", "more/second/cut"]])
        self.assertEqual([[entry["node"] for entry in asked["write"]] for asked in self.sessions],
                         [["soft/cut"], ["more/first/cut"], []])
        # The recipe's own nodes are told: a group by the worst of what is inside it.
        self.assertEqual(combine.Conditions(thing), {name: ("fresh", "") for name in ("body", "soft", "more", "seen")})
        self.Type("soften", **{"in": dict(TYPES["soften"]["in"], deep_mm={"kind": "number", "over": 0,
                                                                         "default": 2.5})})
        thing = Object.Load("crate", self.root)
        self.assertEqual(combine.Conditions(thing)["soft"], ("stale", "soft/tool: deep_mm is set anew"))
        table = recipe.Table(thing, recipe.Read(thing), combine.Conditions(thing), combine.ModelCondition(thing))
        self.assertIn("  2. {0:<14} {1:<11} skin from body; label blade   [stale: soft/tool: deep_mm is set anew]"
                      .format("soft", "soften"), table)
        self.assertIn("       group    2 nodes: tool, cut", table)
        self.assertIn("  the model is more: stale", table)

    def test_the_graph_the_editor_draws_is_told_whole(self):
        # What the editor's graph reads (combined-modelling.md G3), from recipe --json alone: each plain node of a
        # group wired, set and typed, a group's outputs as the plain outputs they are, every plain wire, the
        # model's plain node, each node's last log, the last session's refusal, and whether an object has a recipe.
        import combine
        import spaces
        self.assertIsNone(spaces.Detail(Object.Load("crate", self.root))["recipe"])
        self.Type("twice")
        self.Recipe([{"id": "body", "type": "piece", "set": {"label": "body"}},
                     {"id": "soft", "type": "soften", "in": {"skin": "body"}, "set": {"label": "blade"}},
                     {"id": "more", "type": "twice", "in": {"skin": "soft"}}],
                    model="more")
        thing = Object.Load("crate", self.root)
        self.assertEqual(spaces.Detail(thing)["recipe"], "modelling/objects/crate/recipe.json")
        told = combine.Told(thing)
        soft = told["nodes"][1]
        self.assertEqual(soft["exposes"], {"out": {"node": "soft/cut", "output": "out"},
                                           "tool": {"node": "soft/tool", "output": "out"}})
        self.assertNotIn("exposes", told["nodes"][0])
        self.assertEqual(told["nodes"][2]["exposes"]["first_tool"], {"node": "more/first/tool", "output": "out"})
        # Ports in the order the type declares them; a wire's port named where it reads the first output.
        self.assertEqual(soft["ports"], {"in": ["skin", "deep_mm", "label"], "out": ["out", "tool"]})
        self.assertEqual(soft["plain"][0]["ports"]["in"], list(TYPES["piece"]["in"]))
        self.assertEqual([(wire["from"], wire["output"], wire["port"]) for wire in told["wires"]],
                         [("body", None, "out"), ("soft", None, "out")])
        inner = {plain["id"]: plain for plain in soft["plain"]}
        self.assertEqual(inner["soft/tool"]["in"], [{"input": "base", "from": "body", "output": "out", "key": []}])
        self.assertEqual(inner["soft/tool"]["set"], {"deep_mm": 2.0, "label": "blade"})
        self.assertEqual((inner["soft/cut"]["inputs"]["a"], inner["soft/cut"]["outputs"], inner["soft/cut"]["does"]),
                         ("mesh", {"out": "mesh", "found": "values"}, TYPES["shape"]["does"]))
        self.assertEqual([(plain["id"], plain["log"]) for plain in told["nodes"][0]["plain"]], [("body", None)])
        self.assertIn({"from": "soft/cut", "output": "out", "key": [], "to": "more/first/tool", "input": "base"},
                      told["plain_wires"])
        self.assertEqual(len(told["plain_wires"]), 9)
        self.assertEqual((told["model"]["wire"], told["model"]["node"], told["model"]["output"], told["refused"]),
                         ("more", "more/second/cut", "out", None))
        self.Chain()
        told = combine.Told(Object.Load("crate", self.root))
        logs = {plain["id"]: plain["log"] for node in told["nodes"] for plain in node["plain"]}
        self.assertEqual(logs["body"], "modelling/drafts/crate/combine/logs/body-01.log")
        self.assertEqual(logs["soft/tool"], "modelling/drafts/crate/combine/logs/soft.tool-01.log")
        # A session's node: the stand-in session writes no log, so it has none; a real one's is the session's last.
        self.assertIsNone(logs["soft/cut"])
        Write(self.root, "modelling/drafts/crate/combine/logs/session-01.log", "built")
        Write(self.root, "modelling/drafts/crate/combine/logs/session-02.log", "built")
        told = combine.Told(Object.Load("crate", self.root))
        self.assertEqual(told["nodes"][1]["plain"][1]["log"], "modelling/drafts/crate/combine/logs/session-02.log")
        # A refusal is told with the plain node it was building and the recipe's own node that holds it; one of an
        # older session.py, a sentence alone, is told with no node.
        Write(self.root, "modelling/drafts/crate/combine/refused.json",
              json.dumps([{"node": "more/first/cut", "said": "more/first/cut's b (x) is not one closed skin"}]))
        self.assertEqual(combine.Told(Object.Load("crate", self.root))["refused"],
                         {"said": "more/first/cut's b (x) is not one closed skin", "node": "more/first/cut",
                          "of": "more"})
        Write(self.root, "modelling/drafts/crate/combine/refused.json", json.dumps(["the model holds no triangles"]))
        self.assertEqual(combine.Told(Object.Load("crate", self.root))["refused"],
                         {"said": "the model holds no triangles", "node": None, "of": None})

    def test_a_value_one_node_finds_is_wired_into_anothers_setting(self):
        import combine
        # D18: a process's values to a process's number by a key; a Blender node's values to a where, which is
        # then the session's; that where's place to a process, which waits for the session to answer it.
        nodes = [{"id": "body", "type": "piece", "set": {"label": "body", "deep_mm": 4.0}},
                 {"id": "tube", "type": "piece", "in": {"deep_mm": "body.told.deep.mm"}, "set": {"label": "tube"}},
                 {"id": "cut", "type": "shape", "in": {"a": "body", "b": "tube"}},
                 {"id": "found_at", "type": "where", "in": {"at": "cut.found.at"}, "set": {"turn": 90}},
                 {"id": "knob", "type": "piece", "in": {"where": "found_at"}, "set": {"label": "knob"}},
                 {"id": "whole", "type": "shape", "in": {"a": "cut", "b": "knob", "where": "found_at"}}]
        self.Recipe(nodes)
        done, model = self.Chain()
        self.assertEqual(done, {"body": "ran", "tube": "ran", "cut": "built", "found_at": "built", "knob": "ran",
                                "whole": "built"})
        self.assertEqual(self.Output("tube"), "tube deep 8.0")
        self.assertEqual(self.Output("knob"), "knob at {\"at\": [0.0, 0.0, 0.5], \"turn\": 90} deep 5.0")
        self.assertEqual([[node["id"] for node in asked["nodes"]] for asked in self.sessions],
                         [["cut", "found_at"], ["cut", "found_at", "whole"]])
        self.assertEqual(self.sessions[0]["write"], [])
        whole = self.sessions[1]["nodes"][2]["in"]
        self.assertEqual(whole["where"]["from"], [{"node": "found_at", "output": "out", "key": []}])
        self.assertEqual(self.sessions[1]["nodes"][1]["in"]["at"]["from"],
                         [{"node": "cut", "output": "found", "key": ["at"]}])
        graph = combine.Graph(Object.Load("crate", self.root))
        self.assertEqual([graph.Runs(name) for name in ("body", "cut", "found_at", "knob")],
                         ["process", "session", "session", "process"])
        self.assertEqual(self.Chain(), ({name: "fresh" for name in done}, "fresh"))
        # A value that arrives and is not what the input asks is refused where it arrives.
        nodes[1]["in"]["deep_mm"] = "body.told.deep"
        self.Recipe(nodes)
        with self.assertRaises(PipelineError) as raised:
            self.Chain()
        self.assertIn("node 'tube': \"deep_mm\", wired from body.told.deep, is {'mm': 8.0}: a number",
                      str(raised.exception))
        nodes[1]["in"]["deep_mm"] = "body.told.wide"
        self.Recipe(nodes)
        with self.assertRaises(PipelineError) as raised:
            self.Chain()
        self.assertIn("node 'body': its output told has no key 'wide'", str(raised.exception))

    # ---- placing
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
        low, high = placing.PlacedBox([0.0, 0.0, 0.0], [0.1, 0.2, 0.3], placing.Matrix([1.0, 0.0, 0.0], 90))
        self.assertEqual(([round(value, 6) for value in low], [round(value, 6) for value in high]),
                         ([0.8, 0.0, 0.0], [1.0, 0.1, 0.3]))
        # A where answers the place it is set: its own four, or a list.
        self.assertEqual(placing.Where({"at": [0, 0, 1], "turn": 90, "scale": None}), {"at": [0, 0, 1], "turn": 90})
        self.assertEqual(placing.Where({"places": [{"at": [0, 0, 1]}]}), [{"at": [0, 0, 1]}])
        for values, words in (({"places": [], "turn": 3}, "\"turn\" stands beside \"places\""),
                              ({"turn": 3}, "\"at\" is neither wired nor set")):
            with self.assertRaises(ValueError) as raised:
                placing.Where(values)
            self.assertIn(words, str(raised.exception))

    def test_a_mesh_in_the_wrong_frame_is_told_in_a_sentence(self):
        import placing
        size = [1.0, 0.5, 0.6]

        def Facts(low, high, **more):
            facts = {"triangles": 12, "min": list(low), "max": list(high), "closed": True, "open_edges": 0,
                     "shared_edges": 0, "size": [top - bottom for bottom, top in zip(low, high)]}
            facts.update(more)
            return facts

        body = Facts((-0.5, -0.25, 0.0), (0.5, 0.25, 0.6))
        self.assertIsNone(placing.Unfit("body's mesh", body, size))
        self.assertEqual(placing.Unfit("bolt's mesh", Facts((0, 0, 0), (0, 0, 0), triangles=0), size),
                         "bolt's mesh holds no triangles")
        self.assertIn("bolt's mesh is 300 m across where the object is 1 m: made in millimetres",
                      placing.Unfit("bolt's mesh", Facts((0, 0, 0), (300.0, 10.0, 10.0)), size))
        self.assertIn("is 25 m across where the object is 1 m: it is not this object's size",
                      placing.Unfit("bolt's mesh", Facts((0, 0, 0), (25.0, 1.0, 1.0)), size))
        self.assertIn("is 0.03 mm across: made a thousand times too small",
                      placing.Unfit("bolt's mesh", Facts((0, 0, 0), (3e-5, 1e-5, 1e-5)), size))
        self.assertIsNone(placing.NotClosed("b", body, "a boolean needs a solid"))
        self.assertEqual(placing.NotClosed("cut's b", Facts((0, 0, 0), (1, 1, 1), closed=False, open_edges=1,
                                                              shared_edges=2), "a boolean needs a solid"),
                         "cut's b is not one closed skin (1 open edge, 2 that more than two faces share): a boolean "
                         "needs a solid")
        self.assertAlmostEqual(placing.Apart(body, Facts((0.7, 0.0, 0.0), (0.8, 0.1, 0.1))), 0.2)
        self.assertLess(placing.Apart(body, Facts((0.4, 0.0, 0.0), (0.8, 0.1, 0.1))), 0.0)
        self.assertIsNone(placing.Outside(Facts((-0.52, -0.25, 0.0), (0.5, 0.25, 0.6)), size))
        self.assertEqual(placing.Outside(Facts((-0.5, -0.25, 0.0), (0.5, 0.25, 0.9)), size),
                         "stands 300.0 mm outside the object's size (1 x 0.5 x 0.6), more than the 50.0 mm it may")

    def test_a_node_outside_blender_reads_and_writes_a_part_by_the_kit(self):
        try:
            import numpy
        except ImportError:
            self.skipTest("numpy is not installed on this Python")
        import nodekit
        # A box of twelve triangles, each corner written apart for every face it is in, as an exporter does.
        corners = numpy.array([[x, y, z] for x in (0.0, 0.3) for y in (0.0, 0.2) for z in (0.0, 0.1)])
        faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
        triangles = numpy.array([[face[0], face[1], face[2]] for face in faces] +
                                [[face[0], face[2], face[3]] for face in faces])
        apart = corners[triangles].reshape(-1, 3)
        path = os.path.join(self.root, "box.glb")
        nodekit.WriteMesh(path, apart, numpy.arange(len(apart)).reshape(-1, 3))
        points, read = nodekit.ReadMesh(path)
        self.assertEqual((len(points), len(read)), (36, 12))
        self.assertTrue(numpy.allclose(points, apart, atol=1e-6))      # up is up again, in metres
        points, read = nodekit.Welded(points, read)
        self.assertEqual((len(points), len(read)), (8, 12))
        # Cut until no edge is longer than 5 cm: the same skin, still closed, nothing moved off it.
        fine, cut = nodekit.Refined(points, read, 0.05)
        long = max(numpy.linalg.norm(fine[cut[:, one]] - fine[cut[:, other]], axis=1).max()
                   for one, other in ((0, 1), (1, 2), (2, 0)))
        self.assertLessEqual(long, 0.05 + 1e-9)
        ends = numpy.sort(numpy.concatenate([cut[:, [0, 1]], cut[:, [1, 2]], cut[:, [2, 0]]]), axis=1)
        _, uses = numpy.unique(ends, axis=0, return_counts=True)
        self.assertTrue((uses == 2).all())
        signed = numpy.einsum("ij,ij->i", fine[cut[:, 0]], numpy.cross(fine[cut[:, 1]], fine[cut[:, 2]])).sum() / 6.0
        self.assertAlmostEqual(abs(signed), 0.3 * 0.2 * 0.1, places=9)
        self.assertTrue(((fine >= -1e-6) & (fine <= corners.max(axis=0) + 1e-6)).all())

    # ---- the build step
    def test_the_build_step_of_an_object_with_a_recipe_is_its_graph(self):
        import combine
        import recipe
        import runners
        self.ThroughBreakdown()
        self.runners["build"] = lambda thing, **options: combine.Build(thing, session=self.Session)
        # No build.py, kit or measures are waited for: the recipe, the files it names and the project's types are.
        nodes = self.Three()
        os.remove(self.thing.PathOf("measures"))
        self.assertEqual(recipe.Watched(Object.Load("crate", self.root)),
                         ["{types}/piece.json", "{types}/piece.py", "{object}/smile.json", "{types}/shape.json",
                          "{types}/shape.py"])
        numbers = self.thing.Run("build", self.runners)
        self.assertEqual(self.Condition("build"), "passed")
        self.assertEqual((numbers["tris"], [(row["node"], row["did"]) for row in numbers["recipe"]]),
                         (12, [("body", "ran"), ("smile", "kept"), ("tube_at", "set"), ("tube", "ran"),
                               ("cut", "built")]))
        self.assertEqual(numbers["recorded"], ["body", "smile", "tube_at", "tube", "cut"])
        # A type's script, a file a node is set and the recipe itself each make the build stale, with what changed.
        Write(self.root, "modelling/types/piece.py", PIECE.replace(" deep ", " as deep as "))
        self.assertEqual(Object.Load("crate", self.root).Condition("build"),
                         ("stale", "changed since it passed: modelling/types/piece.py"))
        self.thing.Run("build", self.runners)
        Write(self.root, "modelling/objects/crate/smile.json", json.dumps({"line": [3]}))
        self.assertEqual(Object.Load("crate", self.root).Condition("build"),
                         ("stale", "changed since it passed: modelling/objects/crate/smile.json"))
        self.thing.Run("build", self.runners)
        self.assertEqual(self.Condition("build"), "passed")
        nodes[2]["set"]["at"] = [0.3, 0.0, 0.0]
        self.Recipe(nodes)
        self.assertEqual(Object.Load("crate", self.root).Condition("build"),
                         ("stale", "changed since it passed: modelling/objects/crate/recipe.json"))
        numbers = self.thing.Run("build", self.runners)
        self.assertEqual([(row["node"], row["did"]) for row in numbers["recipe"]],
                         [("body", "fresh"), ("smile", "kept"), ("tube_at", "set"), ("tube", "ran"), ("cut", "built")])
        self.assertEqual(numbers["recorded"], ["tube_at", "tube", "cut"])
        # Run outside the step with nothing changed, the graph leaves the step as it passed.
        self.assertEqual(self.Chain(), ({"body": "fresh", "smile": "kept", "tube_at": "set", "tube": "fresh",
                                         "cut": "fresh"}, "fresh"))
        self.assertEqual(self.Condition("build"), "passed")
        # Its bake is its game mesh node's, which M5 builds.
        with self.assertRaises(PipelineError) as raised:
            runners.Bake(Object.Load("crate", self.root))
        self.assertIn("its bake is its game mesh node's", str(raised.exception))
        # The recipe taken away, the build is build.py's again, and stale until it runs.
        os.remove(self.thing.PathOf("recipe"))
        thing = Object.Load("crate", self.root)
        self.assertFalse(thing.HasRecipe())
        self.assertEqual(thing.Condition("build")[0], "stale")
        self.assertEqual(self.BuildInputs(thing), ["breakdown", "measures", "script", "kit", "kit_helpers"])

    def test_each_node_made_anew_is_recorded_with_the_measure_and_the_users_word(self):
        import combine
        import recipe
        self.ThroughBreakdown()
        self.runners["build"] = lambda thing, **options: combine.Build(thing, session=self.Session)
        nodes = self.Three()
        note = {"feature": "the smile", "needs": ["slot", "curved"], "why": "it is words"}
        nodes[4].update(set={"edge": "band", "band_mm": 6.0}, note=note)
        self.Recipe(nodes)
        self.thing.Run("build", self.runners)
        records = recipe.Records(self.thing)
        self.assertEqual([(record["node"], record["type"], record["before"]) for record in records],
                         [("body", "piece", None), ("smile", "file", None), ("tube_at", "where", None),
                          ("tube", "piece", None), ("cut", "shape", None)])
        self.assertEqual((records[4]["in"], records[4]["set"], records[4]["note"]),
                         ({"a": "body", "b": "tube"}, {"edge": "band", "band_mm": 6.0}, note))
        self.assertTrue(all("after" not in record for record in records))
        # The measure's answer is kept on each record that waits for one.
        first = {"front": {"mean_mm": 0.4, "worst_band_mm": 2.6}}
        self.thing.Run("measure", self.runners)
        self.thing.StateOf("measure")["numbers"]["views"] = first
        self.thing.Save()
        self.assertEqual(recipe.Measured(self.thing, first, []), ["body", "smile", "tube_at", "tube", "cut"])
        self.assertEqual(recipe.Measured(self.thing, {"front": {"mean_mm": 9.0}}, ["front"]), [])
        # Built again with nothing changed, nothing is recorded; a node made anew is, with the measure before it,
        # and its older record, which was never reviewed, is closed.
        self.thing.Run("build", self.runners)
        self.assertEqual(len(recipe.Records(self.thing)), 5)
        nodes[4]["set"]["band_mm"] = 4.5
        self.Recipe(nodes)
        numbers = self.thing.Run("build", self.runners)
        self.assertEqual(numbers["recorded"], ["cut"])
        records = recipe.Records(self.thing)
        self.assertEqual((records[5]["node"], records[5]["set"]["band_mm"], records[5]["before"]), ("cut", 4.5, first))
        self.assertEqual((records[4]["after"], records[4]["measure"], records[4]["word"]), (first, "passed", None))
        # The user's word at the review goes to every measured record that waits for one.
        second = {"front": {"mean_mm": 0.5, "worst_band_mm": 2.1}}
        self.thing.Run("measure", self.runners)
        recipe.Measured(self.thing, second, ["front 0.1-0.2 m: 14 mm"])
        self.thing.Run("bake", self.runners)
        self.thing.Run("review", self.runners)
        self.thing.Approve("review", "ağız böyle iyi", date="2026-12-11", via="panel")
        records = recipe.Records(self.thing)
        word = {"words": "ağız böyle iyi", "date": "2026-12-11", "via": "panel"}
        self.assertEqual([record.get("word") for record in records], [word, word, word, word, None, word])
        self.assertEqual((records[5]["after"], records[5]["measure"]), (second, "failed"))
        with open(self.thing.PathOf("records"), encoding="utf-8") as file:
            self.assertEqual(json.load(file)["format"], 2)

    def test_a_part_is_a_node_of_a_sets_recipe_alone(self):
        import recipe
        # One model's recipe reads no part and names no game mesh (M5 builds one model's).
        part = {"id": "lid", "type": "part", "set": {"object": "crate_lid"}}
        self.Recipe([part])
        with self.assertRaises(PipelineError) as raised:
            recipe.Read(Object.Load("crate", self.root))
        self.assertIn("node 'lid' is a part, and crate is one model", str(raised.exception))
        Write(self.root, self.thing.FileOf("recipe"),
              json.dumps({"format": 2, "nodes": [{"id": "body", "type": "piece"}], "model": "body", "game": "body"}))
        with self.assertRaises(PipelineError) as raised:
            recipe.Read(Object.Load("crate", self.root))
        self.assertIn("\"game\" names a set's baked model", str(raised.exception))
        # A set's written recipe that leaves a part out is refused; with the part in it, it reads.
        self.ThroughLook()
        Object.CreatePart("crate", "crate_lid", "the lid", None, (1.0, 0.5, 0.1), 500, root=self.root,
                          look=self.thing.FileOf("look"))
        self.Recipe([{"id": "body", "type": "piece"}])
        whole = Object.Load("crate", self.root)
        self.assertEqual((whole.HasRecipe(), whole.HasGraph()), (False, True))
        with self.assertRaises(PipelineError) as raised:
            recipe.Read(whole)
        self.assertIn("crate_lid is a part of crate that nothing leading to the model reads", str(raised.exception))
        self.Recipe([part, {"id": "body", "type": "piece", "in": {"base": "lid"}}])
        self.assertEqual(recipe.Read(Object.Load("crate", self.root))["model"], "body")

    def test_a_methods_program_is_the_machines_to_name(self):
        import project
        self.assertEqual(project.Interpreter("field", self.root), sys.executable)
        self.assertEqual(project.Interpreter("blender", self.root), project.Blender(self.root))
        kept = os.environ.pop("MODELLING_PARAMETRIC", None)
        try:
            with self.assertRaises(project.ProjectError) as raised:
                project.Interpreter("parametric", self.root)
            self.assertIn("modelling.json's \"interpreters\" names it", str(raised.exception))
            self.assertIn("$MODELLING_PARAMETRIC", str(raised.exception))
            os.environ["MODELLING_PARAMETRIC"] = "from-the-environment"
            self.assertEqual(project.Interpreter("parametric", self.root), "from-the-environment")
            with open(os.path.join(self.root, "modelling.json"), "w", encoding="utf-8") as file:
                json.dump({"interpreters": {"parametric": "from-the-file"}}, file)
            self.assertEqual(project.Interpreter("parametric", self.root), "from-the-file")
            with open(os.path.join(self.root, "modelling.json"), "w", encoding="utf-8") as file:
                json.dump({"interpreters": {"nurbs": "x", "blender": "y"}}, file, indent=1)
            with self.assertRaises(project.ProjectError) as raised:
                project.Settings(self.root)
            self.assertIn("interpreters has methods the pipeline does not know: blender, nurbs",
                          str(raised.exception))
        finally:
            os.environ.pop("MODELLING_PARAMETRIC", None)
            if kept is not None:
                os.environ["MODELLING_PARAMETRIC"] = kept

    def test_the_command_line_tells_the_recipe_its_types_and_runs_its_graph(self):
        import contextlib
        import io
        import pipeline

        def Answer(*arguments):
            printed = io.StringIO()
            with contextlib.redirect_stdout(printed):
                pipeline.Main(["--project", self.root] + list(arguments))
            return printed.getvalue()

        told = json.loads(Answer("recipe", "crate", "--json"))
        self.assertEqual((told["recipe"], told["script"]), (None, "modelling/objects/crate/build.py"))
        self.assertIn("crate has no recipe", Answer("recipe", "crate"))
        self.Three()
        told = json.loads(Answer("recipe", "crate", "--json"))
        self.assertEqual([(node["id"], node["type"], node["runs"], node["of"], node["condition"])
                          for node in told["nodes"]],
                         [("body", "piece", "field", "project", "new"), ("smile", "file", "builtin", "engine", "kept"),
                          ("tube_at", "where", "builtin", "engine", "set"),
                          ("tube", "piece", "field", "project", "new"),
                          ("cut", "shape", "blender", "project", "new"), ("breakdown", "step", "step", "step", "pending")])
        # The breakdown's box (D41): the step's own condition and file, nothing wired, not the object's turn yet.
        self.assertEqual((told["nodes"][-1]["set"], told["nodes"][-1]["step"], told["nodes"][-1]["ports"]),
                         ({"file": "modelling/concepts/crate-parts.md"}, {"name": "breakdown", "gate": "user", "turn": False, "made": False},
                          {"in": [], "out": []}))
        self.assertEqual((told["nodes"][3]["inputs"]["base"], told["nodes"][3]["outputs"], told["nodes"][1]["outputs"]),
                         ("mesh", {"out": "mesh", "told": "values"}, {"out": "values"}))
        self.assertIn({"from": "body", "output": None, "port": "out", "key": [], "to": "tube", "input": "base"},
                      told["wires"])
        self.assertEqual(len(told["wires"]), 5)
        self.assertEqual((told["model"]["wire"], told["model"]["condition"], told["model"]["blend"], told["records"]),
                         ("cut", "new", None, []))
        table = Answer("recipe", "crate")
        self.assertIn("crate (prop-crate): a recipe of 5 nodes", table)
        self.assertIn("  4. {0:<14} {1:<11} base from body, line from smile, where from tube_at; label tube   "
                      "[new: never run]".format("tube", "piece"), table)
        self.assertIn("  the model is cut: new: never written", table)
        done = json.loads(Answer("combine", "crate", "--node", "tube", "--json").strip().splitlines()[-1])
        self.assertEqual([(row["node"], row["did"]) for row in done["nodes"]],
                         [("body", "ran"), ("smile", "kept"), ("tube_at", "set"), ("tube", "ran")])
        told = json.loads(Answer("recipe", "crate", "--json"))
        self.assertEqual([(node["id"], node["condition"], node["plain"][0]["ran"].get("runs", 0))
                          for node in told["nodes"] if node["type"] != "step"],
                         [("body", "fresh", 1), ("smile", "kept", 0), ("tube_at", "set", 0), ("tube", "fresh", 1),
                          ("cut", "new", 0)])
        self.assertEqual(told["nodes"][3]["plain"][0]["wrote"]["out"], "modelling/drafts/crate/combine/tube/out.glb")
        printed = Answer("combine", "crate", "--dry-run")
        self.assertIn("would build in Blender: cut, and write the model", printed)
        # The types a recipe may use: the engine's, then the project's own.
        listed = Answer("types")
        self.assertIn("file  (the engine's, runs builtin): ", listed)
        self.assertIn("soften  (the project's, runs group): ", listed)
        self.assertLess(listed.index("where  ("), listed.index("piece  ("))
        told = json.loads(Answer("types", "--json"))
        self.assertEqual([found["name"] for found in told["types"] if found["of"] == "project"],
                         ["piece", "shape", "soften"])
        self.assertEqual([found["name"] for found in told["types"] if found["of"] == "engine"],
                         ["assemble", "boolean", "file", "fit", "join", "lay", "measure", "part", "place", "remesh",
                          "where"])
        told = json.loads(Answer("types", "piece", "--json"))
        self.assertEqual([(found["name"], found["of"], found["where"]) for found in told["types"]],
                         [("piece", "project", "modelling/types/piece.json")])
        with self.assertRaises(PipelineError) as raised:
            Answer("types", "nurbs")
        self.assertIn("no type 'nurbs': the types are assemble, boolean, file, fit, ", str(raised.exception))

    def test_a_nodes_request_is_read_as_it_was_written(self):
        import nodekit
        path = os.path.join(self.root, "request.json")
        with open(path, "w", encoding="utf-8") as file:
            json.dump({"node": "tube", "type": "piece", "in": {"base": "b.glb", "deep_mm": 3.0},
                       "out": {"out": "a.glb"}, "size": [1.0, 0.5, 0.6],
                       "report": os.path.join(self.root, "told", "report.json")}, file)
        asked = nodekit.Asked(["python", "x.py", "--", "--request", path])
        self.assertEqual((asked.node, asked.type, asked.inputs, asked.out, asked.size),
                         ("tube", "piece", {"base": "b.glb", "deep_mm": 3.0}, {"out": "a.glb"}, [1.0, 0.5, 0.6]))
        self.assertEqual((asked.Input("deep_mm", 9), asked.Input("wide", 9)), (3.0, 9))
        self.assertEqual(nodekit.Report(asked, triangles=12), {"unit": "m", "triangles": 12})
        with open(asked.report, encoding="utf-8") as file:
            self.assertEqual(json.load(file), {"unit": "m", "triangles": 12})
        with self.assertRaises(SystemExit):
            nodekit.Asked(["x.py", "--", "--out", "a.glb"])


def TinyGlb(path, materials):
    """A binary glTF of one triangle a material, each material's maps one colour: what a bake writes, small.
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
    """A project's material library and a baked model held to it (materials.md M1, Sands' D270, G120 b)."""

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

    # Each in the library's numbers: what a bake by its kit writes.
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

    def test_a_bake_off_the_library_or_judged_by_another_is_refused_and_a_project_with_none_is_not_held(self):
        import runners
        thing = Object.Create("wheel", "the wheel", "wheel", "prop-wheel", (0.6, 0.3, 0.6), 1000, root=self.root)
        path = thing.PathOf("bake_model")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        TinyGlb(path, [self.Changed(self.STEEL, orm=(255, 110, 140))])
        self.assertIsNone(runners.Materials(thing, "bake_model"))
        Write(self.root, "modelling.json", json.dumps({"materials": "materials.json"}))
        held = runners.Materials(thing, "bake_model")
        numbers = {"tris": 900, "bbox_err_mm": 1.0, "ngons": 0, "missing": [], "materials": held}
        self.assertTrue(any("materials: hub (bare-steel): metallic" in problem
                            for problem in thing.Judge("bake", numbers)))
        TinyGlb(path, [self.STEEL])
        numbers["materials"] = runners.Materials(thing, "bake_model")
        self.assertEqual(thing.Judge("bake", numbers), [])
        # A library changed in what the model does not use, or still meets, leaves it as it was.
        changed = json.loads(json.dumps(self.LIBRARY))
        changed["materials"]["lamp"] = {"metallic": 0, "roughness": [0.1, 0.4], "albedo": [0.0, 1.0],
                                        "glow": "allowed", "glowStrength": 0.6}
        Write(self.root, "materials.json", json.dumps(changed))
        self.assertEqual(thing.Judge("bake", numbers), [])
        # One that refuses it now is told, the model checked again.
        changed["materials"]["bare-steel"]["roughness"] = [0.6, 0.9]
        Write(self.root, "materials.json", json.dumps(changed))
        self.assertTrue(any(problem.startswith("materials (the library as it is now): hub (bare-steel): roughness")
                            for problem in thing.Judge("bake", numbers)))
        # With no model to check again, the bake is asked again.
        os.remove(path)
        self.assertIn("materials: judged against another library; run it again", thing.Judge("bake", numbers))


if __name__ == "__main__":
    unittest.main(verbosity=1)
