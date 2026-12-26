"""ROM-free checks for the route plan, replay comparisons and failure paths."""
import os
from pathlib import Path
import re
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import playthrough as runner
import whole_game


class PlanTests(unittest.TestCase):
    def setUp(self):
        self.entries = runner.chapters()

    def test_plan_matches_game_menu(self):
        source = (ROOT / "src/enhancements/debug_menu/debug_menu.cpp").read_text()
        menu = source.split("constexpr SubChapter kSubChapters[] = {")[1].split("};")[0]
        expected = [(name, sub, int(page), int(scene, 16)) for name, sub, page, scene in
                    re.findall(r'\{"([^"]+)", "([^"]+)", (\d+), (0x[0-9A-F]+)\}', menu)]
        ordered = sorted(self.entries, key=lambda e: (e.column, e.row))
        self.assertEqual([(e.chapter.upper(), e.name, e.page, e.scene) for e in ordered], expected)
        self.assertEqual(len(runner.choose(self.entries, ["quick"])), 32)
        self.assertEqual(len(runner.choose(self.entries, ["all"])), 152)
        self.assertEqual([name for name, _, _ in runner.choose(self.entries, ["whole-game"])],
                         ["whole-game-quick", "whole-game-long"])
        self.assertEqual(len(runner.choose(self.entries, ["windy", "windy-mrs-bee"])), 8)
        with self.assertRaises(ValueError):
            runner.choose(self.entries, ["unknown"])

    def test_online_needs_a_test_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            player, test = Path(tmp, "player"), Path(tmp, "test")
            player.write_bytes(b"CONKER_FRAME_INPUT_REPLAY")
            test.write_bytes(b"CONKER_FRAME_INPUT_REPLAY CONKER_NET_TEST_INPUT")
            result = dict(name="", group="online", passed=True)
            for binary, case, runs in ((player, "online-heist", False), (test, "online-heist", True),
                                       (player, "local-heist", True)):
                argv = ["playthrough.py", case, "--rom", str(player), "--binary", str(binary)]
                with patch.object(sys, "argv", argv), patch.object(runner, "OUT", Path(tmp)), \
                        patch.object(runner, "run_case", return_value=result) as run_case, \
                        patch("sys.stderr"), patch("sys.stdout"):
                    if runs:
                        self.assertEqual(runner.main(), 0)
                    else:
                        self.assertRaises(SystemExit, runner.main)
                self.assertEqual(run_case.called, runs)

    def test_tower_segment_clips_both_ends(self):
        held = runner.press(10, "B", 20)
        self.assertEqual(runner.tower_segment([held], 15, 18, 5), [runner.press(5, "B", 4)])
        self.assertEqual(held, runner.press(10, "B", 20))

    def test_tower_travel_and_cog_swings(self):
        source = runner.tower_inputs()
        inputs, end, points, walk = runner.tower_quick(source)
        self.assertLess(end, source[-1]["at"] + source[-1]["hold"] - 1)
        self.assertEqual([p["buttons"] for p in inputs if 1737 <= p["at"] < 2867], ["A", "B", "B", "B"])
        self.assertEqual(points, sorted(points))
        self.assertTrue(all(a <= b < end for a, b, *_ in walk))
        self.assertTrue(all(prev[1] < curr[0] for prev, curr in zip(walk, walk[1:])))
        self.assertFalse(any(a <= t <= b for a, b, *_ in walk for t, *_ in points))

    def test_pisstastic_routes(self):
        cases = runner.choose(self.entries, ["pisstastic"])
        self.assertEqual([name for name, _, _ in cases], ["pisstastic-quick-skip", "pisstastic-long-skip"])
        source = runner.tower_inputs("pisstastic", 10208)
        inputs, end, points, walk = runner.pisstastic_quick(source)
        self.assertLess(end, 10208)
        self.assertEqual(runner.script(inputs, 2193), runner.script(source, 2193))
        self.assertEqual(len(points), 9)
        self.assertTrue(all(scene == 10 for _, scene, *_ in points))
        self.assertFalse(any(a <= t <= b for a, b, *_ in walk for t, *_ in points))
        self.assertEqual(runner.script(runner.tower_segment(inputs, 5999, end, 1), end - 5998),
                         runner.script(runner.tower_segment(source, 8085, 10208, 1), end - 5998))

    def test_raptor_food_quick_keeps_the_fight(self):
        cases = runner.choose(self.entries, ["raptor-food"])
        self.assertEqual([name for name, _, _ in cases], ["raptor-food-quick-skip", "raptor-food-long-skip"])
        source = runner.tower_inputs("raptor-food", 17313)
        inputs, end, points, walk = runner.raptor_food_quick(source)
        self.assertLess(end, 17313)
        self.assertEqual(runner.script(inputs, 14754), runner.script(source, 14754))
        self.assertTrue(all(at > 14754 for at, *_ in points))
        self.assertTrue(all(prev[1] < curr[0] for prev, curr in zip(walk, walk[1:])))
        self.assertFalse(any(a <= t <= b for a, b, *_ in walk for t, *_ in points))

    def test_drunken_gits_leaves_out_only_the_pause(self):
        (at, frames, seed), = runner.TAKES["drunken-gits"].pauses
        paused = [p for p in runner.tower_inputs("drunken-gits", 45174) if p["at"] <= at < p["at"] + p["hold"]]
        self.assertEqual([(p["buttons"], p["stick"], p["right"]) for p in paused], [("", [0, 0], [0, 0])])
        args = SimpleNamespace(binary="game", rom="rom")
        with tempfile.TemporaryDirectory() as tmp, patch.object(runner.subprocess, "Popen") as start:
            runner.launch(args, Path(tmp), "", 100, cutscenes="trace", pauses=[(at, frames, seed)])
            path = Path(start.call_args.kwargs["env"]["CONKER_TEST_CUTS"])
            self.assertEqual(path.read_text(), "20784 71116 2286220301\n")

    def test_takes_load_whole(self):
        for name, take in runner.TAKES.items():
            names = {case for case, _, _ in runner.cases(self.entries)}
            self.assertIn(name + "-long-skip", names)
            self.assertEqual(name + "-quick-skip" in names, name not in runner.LONG_ONLY)
            self.assertIn(take.entry, {e.key for e in self.entries})
            self.assertEqual(sum(p["hold"] for p in runner.tower_inputs(name, take.end)), take.end)

    def test_quick_takes_only_leave_out_time(self):
        for name in set(runner.TAKES) - set(runner.LONG_ONLY):
            with self.subTest(name=name):
                inputs, end, points, cuts = runner.quick_take(name)
                self.assertEqual(sum(p["hold"] for p in inputs), end)
                # Each teleport leaves out the walk it replaces. Nothing else may be shortened but the
                # pauses of the long route.
                left_out = sum(int(frames) for _, frames, _ in cuts)
                pauses = sum(frames for _, frames, _ in runner.TAKES[name].pauses)
                self.assertLessEqual(left_out + end, runner.TAKES[name].end + pauses)
                self.assertGreaterEqual(len(cuts), len(points))
                self.assertTrue(all(int(a[0]) + 10 <= int(b[0]) for a, b in zip(points, points[1:])))

    def test_game_plays_every_section_once_in_order(self):
        names = [name for name, _, _ in runner.choose(self.entries, ["game"])]
        self.assertEqual(names[0], "opening")
        self.assertEqual([re.sub("-(quick|long)-skip$", "", name) for name in names[1:]], list(runner.GAME))
        self.assertEqual(set(runner.STORY_ROUTES) - set(runner.GAME), {"mrs-bee"})  # dung-beetles plays on from it

    def test_take_keeps_the_mouse_and_control_settings(self):
        pad = "# header\n2 2000 0 0 0 0 5 -3 37\n1 0000 80 0 1 -2 - - 31\n"
        with tempfile.TemporaryDirectory() as tmp, patch.object(runner, "DATA", Path(tmp)):
            (Path(tmp) / "take.pad").write_text(pad)
            lines = runner.script(runner.tower_inputs("take", 3), 3).splitlines()
        fields = [line.split() for line in lines if not line.startswith("#")]
        self.assertEqual([(f[2], f[6]) for f in fields], [
            ("37:2000,0,0,0,0", "m1:5,-3,0"), ("37:2000,0,0,0,0", "m1:5,-3,0"), ("31:0000,80,0,1,-2", "m0:0,0,0")])

    def test_take_requires_its_cutscenes_events_and_finish(self):
        route = runner.TAKES["zombies"]
        log = [f"[conker] event {event} status 1 -> 3 (scene {scene}, frame {i})"
               for i, (scene, event) in enumerate(route.events, 1300)]
        cuts = [runner.Cutscene(i, i + 1, *cut, True) for i, cut in enumerate(route.cutscenes, 1300)]
        rows = [["0", "2", "13", "1", *map(str, route.finish)]]
        runner.check_take(route, "\n".join(log), rows, cuts, 1078)
        with self.assertRaisesRegex(ValueError, "event 173"):
            runner.check_take(route, "\n".join(log[:2] + log[3:]), rows, cuts, 1078)
        with self.assertRaisesRegex(ValueError, "cutscene sequence"):
            runner.check_take(route, "\n".join(log), rows, cuts[1:], 1078)
        with self.assertRaisesRegex(ValueError, "wrong finish"):
            runner.check_take(route, "\n".join(log), [["0", "2", "13", "1", "0", "0", "0"]], cuts, 1078)

    def test_picture_routes_replace_only_the_headless_binary(self):
        args = runner.visible(SimpleNamespace(binary=Path("custom"), rom="rom"))
        self.assertEqual(args.binary, Path("custom"))
        with tempfile.TemporaryDirectory() as tmp, patch.object(runner.subprocess, "Popen") as start:
            runner.launch(args, Path(tmp), "", 100)
        env = start.call_args.kwargs["env"]
        self.assertEqual((env["CONKER_DISPLAY"], env["CONKER_TEST_ASPECT"], env["CONKER_AUDIO"]),
                         ("windowed", "292:216", "0"))
        with patch.object(Path, "exists", return_value=False), self.assertRaisesRegex(ValueError, "RT64"):
            runner.visible(SimpleNamespace(binary=runner.regress.DEFAULT_BINARY))

    def test_uga_buga_events_must_finish_in_order(self):
        events = [(20, 113), (20, 114), (20, 115), (55, 116), (6, 14)]
        log = [f"[conker] event {event} status 1 -> 3 (scene {scene}, frame {i})"
               for i, (scene, event) in enumerate(events, 300)]
        scripts = [(20, s) for s in (1, 17, 16, 10, 7, 19, 15, 12, 5, 6, 5, 6, 5, 5, 5, 5, 5, 6, 21, 25)]
        cuts = [runner.Cutscene(i, i + 1, scene, script, True)
                for i, (scene, script) in enumerate(scripts + [(55, 4), (6, 34)], 250)]
        rows = [["0", "2", "6", "1", "-3762", "-1892", "-2805"]]
        runner.check_buga("\n".join(log), rows, cuts, 238)
        with self.assertRaisesRegex(ValueError, "event 114"):
            runner.check_buga("\n".join(log[:1] + log[2:]), rows, cuts, 238)
        with self.assertRaisesRegex(ValueError, "sequence"):
            runner.check_buga("\n".join(log), rows, cuts[1:], 238)
        with self.assertRaisesRegex(ValueError, "Windy entrance"):
            runner.check_buga("\n".join(log), [["0", "2", "6", "1", "0", "0", "0"]], cuts, 238)

    def test_bullfish_requires_the_reward_and_first_windy_frame(self):
        events = [(10, 134), (10, 135), (10, 136), (18, 79), (7, 72), (7, 73), (7, 74)]
        log = [f"[conker] event {event} status 1 -> 3 (scene {scene}, frame {i})"
               for i, (scene, event) in enumerate(events, 300)]
        scripts = [(10, s) for s in (2, 3, 4, 8, 11, 8, 8, 10, 5, 12)]
        scripts += [(18, 3)] + [(7, s) for s in (18, 10, 15, 3, 3, 11, 16)]
        cuts = [runner.Cutscene(i, i + 1, scene, script, script not in (8, 12, 18))
                for i, (scene, script) in enumerate(scripts, 250)]
        rows = [["0", "2", "7"]] * 310 + [["0", "2", "6", "1", "-4506", "-2037", "5332"]]
        runner.check_bullfish("\n".join(log), rows, cuts)
        with self.assertRaisesRegex(ValueError, "event 74"):
            runner.check_bullfish("\n".join(log[:-1]), rows, cuts)
        with self.assertRaisesRegex(ValueError, "first Windy"):
            runner.check_bullfish("\n".join(log), rows + rows[-1:], cuts)
        with self.assertRaisesRegex(ValueError, "sequence"):
            runner.check_bullfish("\n".join(log), rows, cuts[:-1])

    def test_pan_handled_interactions(self):
        table = 0x80100000
        states = {n: {"scene": 41, "u32:0x800DBEF0": 11, "u32:0x800DBEF4": table,
                      "player.item": 42 if n in (1, 5) else 0} for n in range(1, 7)}
        lever = f"u8:{table + 10 * 160 + 115:#x}"
        for frame, value in [(2, 0), (3, 2), (4, 4)]:
            states[frame][lever] = value
        for door, angle in [(8, 85), (9, -85)]:
            field = f"u8:{table + door * 160 + 115:#x}"
            rotation = f"f32:{table + door * 160 + 4:#x}"
            states[2][field], states[4][field], states[4][rotation] = 4, 3, angle

        def sample(path):
            return SimpleNamespace(read=states[int(path.stem[5:])].__getitem__)

        with patch.object(runner.regress, "Dump", side_effect=sample):
            runner.check_pan_interactions(Path("test"), states)
            for frame, name, value, error in [
                (1, "player.item", 0, "jump"), (2, "player.item", 42, "jump"),
                (5, "player.item", 0, "pan"), (6, "player.item", 42, "pan"),
                (3, lever, 0, "lever"), (4, field, 4, "door"), (4, rotation, 0, "door"),
            ]:
                with self.subTest(frame=frame, field=name), patch.dict(states[frame], {name: value}):
                    with self.assertRaisesRegex(ValueError, error):
                        runner.check_pan_interactions(Path("test"), states)

    def test_key_requires_hit_and_pickup(self):
        lines = [f"[conker] test key {name} at frame {t}" for t, name in
                 enumerate(("swing", "hit", "picked up", "returned"), 100)]
        lines[-1] += " after 90 inputs"
        self.assertEqual(runner.key_inputs("\n".join(lines)), 90)
        for index in range(len(lines)):
            with self.assertRaises(ValueError):
                runner.key_inputs("\n".join(lines[:index] + lines[index + 1:]))

    def test_hungover_travel_and_cutscenes(self):
        for route in ("quick", "long"):
            for mode in ("skip", "keep"):
                args = SimpleNamespace(watch=False)
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        runner.hungover(args, Path("test"), self.entries[0], mode, route)
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), 9 if route == "quick" else 0)
                self.assertEqual(bool(play.call_args.kwargs["walk"]), route == "long")

    def test_replay_matrix_isolated(self):
        args = SimpleNamespace(cutscenes="all")
        cases = runner.replay_cases(args)
        self.assertEqual([name for name, _, _ in cases],
                         ["recording-recorded", "recording-skip", "recording-keep"])
        with patch.object(runner, "replay_recording") as replay:
            for _, _, test in cases:
                test(args, Path("test"))
            self.assertEqual([c.args[0].cutscenes for c in replay.call_args_list], [None, "skip", "keep"])
            self.assertEqual(args.cutscenes, "all")

    def test_continuation_summary(self):
        rows = [["0", "1", "06", "1", "100", "10.4", "-12.9"]] * 130
        cuts = [runner.Cutscene(2, 9, 6, 7, True), runner.Cutscene(72, 88, 6, 4, True)]
        pad = runner.script([runner.press(10, "B"), runner.press(78, "A", 5)], 131)
        summary = runner.route_summary(runner.trace("", rows), rows, cuts, 70, pad)
        self.assertEqual(summary["actions"], [[78, 5, ["A"]]])
        self.assertEqual(summary["scripts"], [[72, 6, 4]])
        self.assertEqual(summary["path"], [[70, 100, 10, -13], [130, 100, 10, -13]])

    def test_barn_final_routes(self):
        for name, count in (("haybot-wars", 1), ("frying-tonight", 2), ("slam-dunk", 3)):
            self.assertIn(name, runner.STORY_ROUTES)
            for route in ("quick", "long"):
                for mode in ("skip", "keep"):
                    case, = runner.choose(self.entries, [f"{name}-{route}-{mode}"])
                    with self.subTest(case=case[0]), patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                        with self.assertRaises(RuntimeError):
                            case[2](SimpleNamespace(watch=False), Path("test"))
                        self.assertEqual(play.call_args.args[5], mode)
                        self.assertEqual(len(play.call_args.args[7]), count if route == "quick" else 0)
                        walk = play.call_args.kwargs.get("walk", [])
                        self.assertTrue(all(a[1] < b[0] for a, b in zip(walk, walk[1:])))

    def test_haybot_requires_all_three_hits_and_flood(self):
        scripts = (1, 3, 8, 3, 9, 3, 7, 10)
        cuts = [runner.Cutscene(i * 50, (i + 1) * 50, 16, script, script != 3)
                for i, script in enumerate(scripts, 1)]
        runner.check_haybot(cuts, "skip", [[410, 16, 67]])
        with self.assertRaises(ValueError):
            runner.check_haybot(cuts[:3] + cuts[5:], "skip", [[410, 16, 67]])
        with self.assertRaises(ValueError):
            runner.check_haybot(cuts, "skip", [[300, 16, 67]])
        self.assertEqual(runner.haybot_inputs("[conker] test Haybot finished after 3376 inputs"), 3376)
        for log in ("", "[conker] test Haybot finished after 4801 inputs"):
            with self.assertRaises(ValueError):
                runner.haybot_inputs(log)

    def test_shooting_each_wire_is_insufficient_if_one_remains(self):
        log = "".join(f"test wire shot at slot {n} at input 500\n" for n in range(1, 7))
        before = SimpleNamespace(read=lambda key: 148)
        after = SimpleNamespace(read=lambda key: 255)
        runner.check_wires(log, before, after)
        with self.assertRaises(ValueError):
            runner.check_wires(log.splitlines()[0], before, after)
        wire = f"u8:{runner.regress.ACTORS + 4 * runner.regress.ACTOR_SIZE + 4:#x}"
        with self.assertRaises(ValueError):
            runner.check_wires(log, before, SimpleNamespace(read=lambda key: 148 if key == wire else 255))

    def test_slam_dunk_requires_cash_and_windy_followup(self):
        events = [[507, 12, 59], [1614, 12, 58], [1893, 6, 25], [2201, 6, 23]]
        end = (-3592, -1950, -2434)
        runner.check_dunk(events, [300, 400], end)
        for args in ((events[:-1], [300, 400], end), (events, [300, 300], end),
                     (events, [300, 400], (-1203, -1939, -1703))):
            with self.assertRaises(ValueError):
                runner.check_dunk(*args)

    def test_buff_routes(self):
        for route in ("quick", "long"):
            for mode in ("skip", "keep"):
                case, = runner.choose(self.entries, [f"buff-you-{route}-{mode}"])
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        case[2](SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                points = play.call_args.args[7]
                start = play.call_args.kwargs["buff_at"]
                self.assertEqual([(t, scene) for t, scene, *_ in points], [(start, 1)] if route == "quick" else [])

    def test_buff_requires_mounted_attacks_and_one_transition(self):
        log = "[conker] test Buff You reached Haybot at frame 1210 after 810 inputs and 21 mounted attacks"
        self.assertEqual(runner.buff_inputs(log), 810)
        for bad in ("", log + log, log.replace("21 mounted", "0 mounted"), log.replace("810", "1211")):
            with self.assertRaises(ValueError):
                runner.buff_inputs(bad)

    def test_buff_full_transition(self):
        cut = runner.Cutscene
        cuts = [cut(10, 20, 1, 10, False), cut(20, 30, 1, 11, False),
                cut(30, 40, 16, 1, False), cut(40, 50, 16, 2, False)]
        self.assertEqual(runner.story_sequences(cuts, "keep"),
                         [cut(10, 30, 1, 10, False), cut(30, 50, 16, 1, False)])
        for missing in (1, 3):
            with self.assertRaises(ValueError):
                runner.story_sequences(cuts[:missing] + cuts[missing + 1:], "keep")

    def test_barry_routes(self):
        for route in ("quick", "long"):
            for mode in ("skip", "keep"):
                case, = runner.choose(self.entries, [f"barry-co-{route}-{mode}"])
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        case[2](SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), 4 if route == "quick" else 0)
                walk = play.call_args.kwargs["walk"]
                self.assertTrue(all(a[1] < b[0] for a, b in zip(walk, walk[1:])))

    def test_barry_requires_bats_slingshot_and_release(self):
        def field(slot, offset=4, kind="u8"):
            return f"{kind}:{runner.regress.ACTORS + slot * runner.regress.ACTOR_SIZE + offset:#x}"

        height = field(3, 24, "f32")
        before = {field(slot): 80 for slot in (8, 9, 10)}
        aiming = {field(slot): 255 for slot in (8, 9, 10)}
        aiming.update({"player.item": 10, field(3): 55, height: 1749})
        after = {field(3): 12, height: 44}

        def check():
            runner.check_barry(*(SimpleNamespace(read=data.__getitem__) for data in (before, aiming, after)))

        check()
        for data, key, value in [(aiming, field(9), 80), (aiming, "player.item", 0),
                                 (after, field(3), 55), (after, height, 1749)]:
            with patch.dict(data, {key: value}), self.assertRaises(ValueError):
                check()

    def test_sunny_routes(self):
        for route in ("quick", "long"):
            for mode in ("skip", "keep"):
                case, = runner.choose(self.entries, [f"sunny-days-{route}-{mode}"])
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        case[2](SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), 11 if route == "quick" else 0)
                walk = play.call_args.kwargs["walk"]
                self.assertTrue(all(a[1] < b[0] for a, b in zip(walk, walk[1:])))

    def test_sunny_requires_five_followers_and_both_payments(self):
        cash = "u32:0x800D2148"
        first = 0x80100000
        memory = {cash: 300, "u32:0x800DCF38": first}
        for j in range(5):
            addr = first + j * 64
            memory.update({f"u32:{addr + 8:#x}": addr + 64 if j < 4 else 0,
                           f"u32:{addr + 16:#x}": runner.regress.ACTORS + 20,
                           f"u16:{addr + 20:#x}": 0x8000, f"u8:{addr + 52:#x}": j + 1})

        def check(changes, total=400):
            before = SimpleNamespace(read={cash: 200}.__getitem__)
            following = SimpleNamespace(read={**memory, **changes}.__getitem__)
            after = SimpleNamespace(read={cash: total}.__getitem__)
            runner.check_sunny_cash(before, following, after)

        check({})
        for bad in ({cash: 200}, {"u32:0x80100008": first}, {"u8:0x80100034": 2},
                    {"u32:0x80100010": 0}, {"u16:0x80100014": 0}):
            with self.assertRaises(ValueError):
                check(bad)
        with self.assertRaises(ValueError):
            check({}, 300)

    def test_pitchfork_routes(self):
        for route in ("quick", "long"):
            for mode in ("skip", "keep"):
                case, = runner.choose(self.entries, [f"mad-pitchfork-{route}-{mode}"])
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        case[2](SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), int(route == "quick"))
                self.assertEqual(play.call_args.args[3] - play.call_args.kwargs["pitchfork_at"], 310)

    def test_pitchfork_requires_all_hay_and_jumps(self):
        hits = [f"[conker] test pitchfork {7-i} hay at frame {100+i}" for i in range(8)]
        end = "[conker] test pitchfork cleared at frame 120 after 80 inputs and 9 jumps"
        self.assertEqual(runner.pitchfork_inputs("\n".join(hits + [end])), 80)
        double_hit = hits[:5] + hits[6:]
        self.assertEqual(runner.pitchfork_inputs("\n".join(double_hit + [end])), 80)
        for bad in (hits, hits[:-1] + [end], hits[::-1] + [end], hits + [end, end],
                    hits + [end.replace("9 jumps", "0 jumps")], hits + [end.replace("120", "107")]):
            with self.assertRaises(ValueError):
                runner.pitchfork_inputs("\n".join(bad))

    def test_pitchfork_full_sequences(self):
        cut = runner.Cutscene
        full = [cut(1, 2, 1, 2, False), cut(2, 3, 1, 3, False), cut(5, 6, 1, 4, False), cut(6, 7, 1, 5, False)]
        self.assertEqual(runner.story_sequences(full, "keep"), [cut(1, 3, 1, 2, False), cut(5, 7, 1, 4, False)])
        with self.assertRaises(ValueError):
            runner.story_sequences(full[:-1], "keep")

    def test_marvin_routes(self):
        for route in ("quick", "long"):
            for mode in ("keep", "skip"):
                case, = runner.choose(self.entries, [f"marvin-{route}-{mode}"])
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        case[2](SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), 4 if route == "quick" else 0)
                self.assertEqual(play.call_args.args[3] - play.call_args.kwargs["marvin_at"], 720)

    def test_marvin_requires_three_ordered_carries_and_handoffs(self):
        lines = [f"[conker] test Marvin {action} trip {i // 2 + 1} at frame {100 + 30*i} after 20 inputs"
                 for i, action in enumerate(["carried", "delivered"] * 3)]
        self.assertEqual(runner.marvin_inputs("\n".join(lines)), 120)
        for bad in (lines[:-1], lines[1:], lines[::-1], lines + lines, [lines[0]] * 2 + lines[2:],
                    [lines[0].replace("20 inputs", "0 inputs")] + lines[1:]):
            with self.assertRaises(ValueError):
                runner.marvin_inputs("\n".join(bad))

    def test_gate_followups_are_contiguous(self):
        cut = runner.Cutscene
        gate = [cut(10, 20, 12, 4, False), cut(20, 30, 12, 7, False), cut(30, 40, 12, 5, False)]
        self.assertEqual(runner.story_sequences(gate, "keep"), [cut(10, 40, 12, 4, False)])
        with self.assertRaises(ValueError):
            runner.story_sequences(gate[::2], "keep")

    def test_beetles_continue_from_mrs_bee(self):
        for route in ("quick", "long"):
            for mode in ("keep", "skip"):
                case, = runner.choose(self.entries, [f"dung-beetles-{route}-{mode}"])
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        case[2](SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), int(route == "quick"))
                self.assertTrue(play.call_args.kwargs["beetles_at"])

    def test_beetles_require_shots_unlock_and_farmyard(self):
        shots = [f"test beetle shot {n} at input 80" for n in (1, 2, 3, 4)]
        lines = shots + ["[conker] event 22 status 1 -> 3 (scene 6, frame 90)",
                         "[conker] event 45 status 0 -> 1 (scene 12, frame 100)"]
        rows = [["0", "0", "0C", "1", "717", "-480", "-5909"]]
        events = [[6, n] for n in (10, 20, 19, 21, 22)]
        state = {"scene": 12, "u8:0x800D2F31": 3}
        arrival = SimpleNamespace(read=state.__getitem__)
        runner.check_beetles("\n".join(lines), rows, events, arrival)
        for i in range(len(lines)):
            with self.assertRaises(ValueError):
                runner.check_beetles("\n".join(lines[:i] + lines[i+1:]), rows, events, arrival)
        with patch.dict(state, {"u8:0x800D2F31": 1}), self.assertRaises(ValueError):
            runner.check_beetles("\n".join(lines), rows, events, arrival)
        with self.assertRaises(ValueError):
            runner.check_beetles("\n".join(lines), rows, events[:-1], arrival)

    def test_barn_boys_setup_must_finish(self):
        cut = runner.Cutscene
        short = [cut(10, 74, 24, 21, False), cut(74, 90, 24, 12, True)]
        self.assertEqual(runner.story_sequences(short, "skip"), [cut(10, 90, 24, 21, True)])
        with self.assertRaises(ValueError):
            runner.story_sequences([cut(10, 26, 24, 21, True)], "skip")

    def test_bee_routes(self):
        for route in ("quick", "long"):
            for mode in ("skip", "keep"):
                name = f"mrs-bee-{route}-{mode}"
                [(selected, group, test)] = runner.choose(self.entries, [name])
                self.assertEqual((selected, group), (name, "story"))
                with patch.object(runner, "play_inputs", side_effect=RuntimeError) as play:
                    with self.assertRaises(RuntimeError):
                        test(SimpleNamespace(watch=False), Path("test"))
                self.assertEqual(play.call_args.args[5], mode)
                self.assertEqual(len(play.call_args.args[7]), int(route == "quick"))
                self.assertTrue(play.call_args.kwargs["walk"])

    def test_bee_reward_requires_hive_and_cash(self):
        hive = runner.regress.ACTORS + 8 * runner.regress.ACTOR_SIZE
        model = f"u8:{hive + 4:#x}"
        pos = f"f32:{hive + 20:#x}"
        cash = "u32:0x800D2148"
        states = [{cash: 50}, {model: 19, pos: 90}, {model: 19, pos: 110}, {cash: 150}]

        def sample(path):
            fields = states[int(path.stem[5:])]
            return SimpleNamespace(read=lambda key: fields.get(key, 0))

        with patch.object(runner.regress, "Dump", side_effect=sample):
            runner.check_hive(Path("test"), range(4))
            for frame, field, value in [(1, model, 0), (2, pos, 500), (3, cash, 50)]:
                with patch.dict(states[frame], {field: value}), self.assertRaises(ValueError):
                    runner.check_hive(Path("test"), range(4))

    def test_watch_uses_normal_speed_from_boot(self):
        args = SimpleNamespace(watch=True, binary="game", rom="rom")
        with tempfile.TemporaryDirectory() as tmp, patch.object(runner.subprocess, "Popen") as start:
            runner.launch(args, Path(tmp), "", 100, cutscenes="skip", key_at=90)
            env = start.call_args.kwargs["env"]
            self.assertEqual(env["CONKER_TEST_SPEED"], "1")
            self.assertEqual(env["CONKER_AUDIO"], "1")
            self.assertEqual(env["CONKER_DISPLAY"], "windowed")
            self.assertEqual(env["CONKER_TEST_KEY_AT"], "90")
            self.assertNotIn("CONKER_TEST_TELEPORTS", env)
            with self.assertRaisesRegex(ValueError, "cannot teleport"):
                runner.launch(args, Path(tmp), "", 100, walk=[(20, 30, 0, 0)],
                              teleports=[(25, 41, 0, 0, 0)])

    def test_gargoyle_must_fall(self):
        actor = runner.regress.ACTORS + 3 * runner.regress.ACTOR_SIZE
        model, height = f"u8:{actor + 4:#x}", f"f32:{actor + 0x18:#x}"
        states = {1: {"scene": 41, model: 142, height: 1711}, 2: {"scene": 41, model: 142, height: -3036}}

        def sample(path):
            return SimpleNamespace(read=states[int(path.stem[5:])].__getitem__)

        with patch.object(runner.regress, "Dump", side_effect=sample):
            runner.check_gargoyle_hit(Path("test"), 1, 2)
            for frame, field, value in [(1, height, -3036), (2, height, 1711), (2, model, 0), (2, "scene", 6)]:
                with self.subTest(frame=frame, field=field), patch.dict(states[frame], {field: value}):
                    with self.assertRaisesRegex(ValueError, "gargoyle"):
                        runner.check_gargoyle_hit(Path("test"), 1, 2)

    def test_unlock_record(self):
        image = runner.unlock(self.entries)
        self.assertEqual(len(image), 2048)
        record = image[32:160]
        self.assertEqual(record[2:7], bytes([0, 0, 0, 0, 1]))
        pages = {i for i in range(216) if record[7 + i // 8] & (1 << (i % 8))}
        self.assertEqual(pages, {e.page for e in self.entries})
        total = 0xCC + sum(value << (i % 4) for i, value in enumerate(record) if i >= 2)
        self.assertEqual(int.from_bytes(record[:2], "big"), total & 0xFFFF)

    def test_menu_unlock_and_earlier_event_are_not_progress(self):
        log = ("[conker] event 1 set (scene 29, frame 16)\n"
               "[conker] event 1 status 0 -> 3 (scene 29, frame 807)\n"
               "[conker] event 1 status 1 -> 3 (scene 41, frame 1000)\n")
        with self.assertRaises(ValueError):
            runner.event_after(log, 41, 1, 3, 1000)
        self.assertEqual(runner.event_after(log, 41, 1, 3, 900), 1000)

    def test_isolation(self):
        inherited = {"CONKER_SAVE_CHECK": "/unused", "CONKER_NET_TOKEN": "unused",
                     "RECOMPLAUNCHER_DATA": "/unused", "CONKER_TEST_OFF": "unused"}
        with patch.dict(os.environ, inherited):
            env = runner.environment(Path("test"))
        self.assertFalse(inherited.keys() & env.keys())
        self.assertEqual(env["CONKER_AUDIO"], "0")

    def test_trace(self):
        rows = [["0", "2", "1d", "1", "0", "0", "0"]] * 300
        with self.assertRaises(ValueError):
            runner.trace("", rows)
        rows[-1] = ["0", "2", "29", "1", "0", "0", "0"]
        ref = runner.trace("", rows)
        runner.check_trace(ref, ref)
        for field, value in [("positions", [[300, 100, 0, 0]]), ("scenes", []), ("completed", [[1, 2, 3]])]:
            with self.assertRaisesRegex(ValueError, field):
                runner.check_trace(ref, dict(ref, **{field: value}))


class CutsceneTests(unittest.TestCase):
    def setUp(self):
        self.first = runner.Cutscene(3, 5, 41, 1, True)
        self.second = runner.Cutscene(5, 6, 41, 2, False)
        self.log = ("[conker] test cutscenes trace\n"
                    "[conker] test cutscene begin at frame 3 scene 41 script 1\n"
                    "[conker] test cutscene end at frame 5 skipped 1\n"
                    "[conker] test cutscene begin at frame 5 scene 41 script 2\n"
                    "[conker] test cutscene end at frame 6 skipped 0\n")

    def test_back_to_back_scripts(self):
        cuts = runner.read_cutscenes(self.log, "trace", 8)
        self.assertEqual(cuts, [self.first, self.second])
        self.assertEqual(runner.gameplay(list(range(1, 8)), cuts), [1, 2, 6, 7])
        self.assertEqual(runner.gameplay([1, 2], []), [1, 2])

    def test_reject_missing_support_or_incomplete_script(self):
        for log in ("", self.log.rsplit("[conker]", 1)[0], self.log.replace("frame 5 skipped", "frame 7 skipped"),
                    self.log.replace("frame 3", "frame 5"), self.log.replace("frame 6", "frame 9")):
            with self.subTest(log=log), self.assertRaises(ValueError):
                runner.read_cutscenes(log, "trace", 8)
        with self.assertRaisesRegex(ValueError, "skipped"):
            runner.read_cutscenes(self.log.replace("trace", "keep"), "keep", 8)

    def test_preserve_non_scene_inputs(self):
        # Keep L on either side. Drop even a completely neutral script frame.
        text = runner.regress.replay_text({"input": [runner.press(2, "L", 1), runner.press(4, "B", 1),
                                                   runner.press(6, "L", 1), runner.press(7, [31, -26], 1)]},
                                          0, 9, {"SKIP CUTSCENES": False})
        for mode in ("skip", "keep"):
            pad, count = runner.gameplay_pad(text, [self.first, self.second], 8, mode)
            self.assertEqual(count, 5)
            header, switch, *lines = pad.splitlines()
            self.assertEqual(header, text.splitlines()[0])
            self.assertEqual(switch, f"# switch SKIP CUTSCENES={int(mode == 'skip')}")
            original = text.splitlines()[2:]
            for i, frame in enumerate((1, 2, 6, 7, 8), 1):
                self.assertEqual(lines[i - 1], f"{i} " + original[frame - 1].split(" ", 1)[1])
        with self.assertRaisesRegex(ValueError, "range"):
            runner.gameplay_pad(text, [self.second, self.first], 8, "skip")

    def test_retimed_compares_every_script_and_gameplay_waypoint(self):
        # The same two scripts take longer, with an event during the first one.
        longer = [runner.Cutscene(3, 9, 41, 1, False), runner.Cutscene(9, 12, 41, 2, False)]
        rows = [["0", "2", "29", "1", "0", "0", "0"]] * 310
        expected = {"scenes": [[1, 41]], "completed": [[4, 41, 0]], "end": 305}
        runner.index_recording(expected, rows[:304], [self.first, self.second])
        actual = {"scenes": [[1, 41]], "completed": [[8, 41, 0]]}
        original = [self.first, self.second]
        runner.check_retimed(expected, original, actual, longer, rows)
        for wrong in (longer[:1], [runner.Cutscene(3, 9, 41, 5, False), longer[1]],
                      [runner.Cutscene(4, 9, 41, 1, False), longer[1]]):
            with self.assertRaisesRegex(ValueError, "cutscene"):
                runner.check_retimed(expected, original, actual, wrong, rows)
        for field in ("scenes", "completed"):
            with self.assertRaisesRegex(ValueError, field):
                runner.check_retimed(expected, original, dict(actual, **{field: []}), longer, rows)
        for index in (308, 309):
            changed = rows[:]
            changed[index] = ["0", "2", "29", "1", "50", "0", "0"]
            with self.assertRaisesRegex(ValueError, "positions"):
                runner.check_retimed(expected, original, actual, longer, changed)

    def test_new_game_opening_paths(self):
        scenes = [[1, 37], [11, 33], [13, 29], [250, 24]]
        scripts = [(24, 1), (29, 3), (29, 4), (29, 2), (6, 20), (24, 2), (24, 4), (41, 1)]
        short = [runner.Cutscene(250, 267, 24, 1, True), runner.Cutscene(267, 283, 41, 1, True)]
        long = [runner.Cutscene(250 + i * 100, 350 + i * 100, scene, script, False)
                for i, (scene, script) in enumerate(scripts)]
        skipped = {"scenes": scenes + [[267, 41]], "completed": [[300, 41, 0]]}
        kept = {"scenes": scenes + [[350, 29], [650, 6], [750, 24], [950, 41]],
                "completed": [[956, 41, 191], [1067, 41, 0]]}
        start = '[conker] event 191 status 0 -> 1 "Introduction" (scene 24, frame 254)\n'
        skip = start + '[conker] event 191 set "Introduction" (scene 24, frame 270)\n' + \
            '[conker] event 0 status 0 -> 1 (scene 41, frame 272)\n'
        keep = start + '[conker] event 0 status 0 -> 1 (scene 41, frame 958)\n'
        a, ac = runner.opening_branch(skipped, short, "skip", skip)
        b, bc = runner.opening_branch(kept, long, "keep", keep)
        self.assertEqual([pair[1] for pair in a["scenes"]], [pair[1] for pair in b["scenes"]])
        self.assertEqual([e[1:] for e in a["completed"]], [[41, 0]])
        self.assertEqual([e[1:] for e in b["completed"]], [[41, 0]])
        self.assertEqual([(c.scene, c.script) for c in ac], [(c.scene, c.script) for c in bc])
        for route, cuts, mode, log in [(skipped, short, "keep", skip), (kept, long, "skip", keep),
                                      (kept, long[:4] + long[5:], "keep", keep),
                                      (skipped, short, "skip", skip.replace("191 set", "192 set"))]:
            with self.assertRaises(ValueError):
                runner.opening_branch(route, cuts, mode, log)

    def test_hive_delivery_sequence(self):
        cut = runner.Cutscene
        full = [cut(10, 30, 6, 8, False), cut(30, 40, 6, 3, False), cut(40, 60, 6, 1, False)]
        self.assertEqual(runner.story_sequences(full, "keep"), [cut(10, 60, 6, 8, False)])
        for missing in (full[:1], full[:2], full[::2]):
            with self.assertRaises(ValueError):
                runner.story_sequences(missing, "keep")

    def test_gargoyle_cutscene_sequences(self):
        cut = runner.Cutscene
        skipped = [cut(3, 4, 41, 11, True), cut(6, 7, 24, 22, True), cut(8, 9, 6, 27, True)]
        full = [cut(3, 5, 41, 11, False), cut(5, 7, 41, 9, False),
                cut(9, 10, 24, 22, False), cut(10, 11, 24, 8, False),
                cut(11, 12, 24, 9, False), cut(12, 13, 24, 10, False), cut(14, 16, 6, 27, False)]
        route = {"scenes": [[1, 41], [6, 24], [8, 6]], "completed": [], "gameplay_positions": [[7, 0, 0, 0]]}
        rows = [["0", "2", "29", "1", "0", "0", "0"]] * 17
        runner.check_retimed(route, skipped, route, full, rows, "keep")
        runner.check_retimed(route, full, route, skipped, rows[:10], "skip")
        # A manually recorded L press can also come partway through the throne sequence.
        manual = full[:3] + [cut(10, 11, 24, 8, True), cut(12, 14, 6, 27, False)]
        runner.check_retimed(route, manual, route, full, rows, "keep")
        for wrong in (full[:1] + full[2:], full[:5], full[:3] + [cut(10, 11, 24, 9, False)] + full[4:],
                      [full[0], cut(6, 7, 41, 9, False)] + full[2:],
                      full[:-1] + [cut(15, 16, 6, 27, False)], skipped):
            with self.subTest(wrong=wrong), self.assertRaisesRegex(ValueError, "cutscene"):
                runner.check_retimed(route, skipped, route, wrong, rows, "keep")
        with self.assertRaisesRegex(ValueError, "skip"):
            runner.check_retimed(route, full, route, full, rows, "skip")

    def test_skip_regression(self):
        ref = {"scenes": [[1, 41]], "completed": [], "gameplay_positions": []}
        missed = runner.Cutscene(3, 8, 41, 1, False)
        with self.assertRaisesRegex(ValueError, "lost a working skip"):
            runner.check_retimed(ref, [self.first], ref, [missed], [], "skip")

    def test_teleport_shortcut_selection(self):
        entries = runner.chapters()
        def names(selector):
            return [name for name, _, _ in runner.choose(entries, [selector])]
        for route in ("teleport", "teleport-pan-handled", "teleport-gargoyle"):
            self.assertEqual(names(route), [route + "-skip"])
            self.assertIn(route + "-skip", names("quick"))
            self.assertNotIn(route + "-keep", names("quick"))
            self.assertIn(route + "-keep", names("all"))
        self.assertIn("opening", names("all"))
        self.assertIn("hungover-scaredy-birdy", names("quick"))


class WholeGameTests(unittest.TestCase):
    # Six frames, of which 2, 3 and 5 carry state. The seeds are 0, 2 and 1 draws apart, then unrelated.
    SEED = 6353789578
    ROWS = ["37:0000,0,0,0,0", "37:8000,0,0,0,0", "37:8000,0,0,0,0", "37:0000,0,80,0,0", "37:0000,0,80,0,0",
            "37:0000,0,0,0,0"]
    WORDS = " ".join(["4294967295", *map(str, range(30)), "c0b27f3d", "0", "e0088df"])
    SHORT = " ".join(map(str, range(31)))

    def table(self):
        later = whole_game.draw(whole_game.draw(self.SEED))
        cuts = [(2, 7, str(self.SEED), self.SHORT), (3, 0xFFFFFFFE, str(later), self.WORDS),
                (5, 0, "816101307/816101307", self.WORDS)]
        return whole_game.Route(list(self.ROWS), cuts)

    def pack(self, routes):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        path = Path(folder.name) / "game.xz"
        whole_game.save(path, self.table(), routes)
        return path

    def test_route_unpacks_as_it_was(self):
        teleport = [4, 6, "10", "511", "-2856", "0", "355.7", "0.2"]
        path = self.pack({"quick": ([[1, 6]], [teleport], {"scenes": [[1, 37]]})})
        route = whole_game.load("quick", path)
        self.assertEqual((route.rows, route.cuts), (self.ROWS, self.table().cuts))
        self.assertEqual((route.teleports, route.checks), ([tuple(teleport)], {"scenes": [[1, 37]]}))

    def test_words_the_game_has_right_are_left_out(self):
        table = self.table()
        table.cuts[1] = (3, 1, self.SEED, " ".join(["5", *["-"] * 31, "c0b27f3d", "-", "7"]))
        table.cuts = [(frame, step, str(seed), words) for frame, step, seed, words in table.cuts]
        with tempfile.TemporaryDirectory() as tmp:
            whole_game.save(Path(tmp) / "game.xz", table, {"quick": ([[1, 6]], [], {})})
            self.assertEqual(whole_game.load("quick", Path(tmp) / "game.xz").cuts, table.cuts)

    def test_ranges_keep_the_recordings_clock(self):
        # Frame 5 was played with the clock 5 ahead. As frame 3 of another route it needs 7 to match.
        route = whole_game.load("long", self.pack({"long": ([[1, 2], [5, 6]], [], {})}))
        self.assertEqual(route.rows, self.ROWS[:2] + self.ROWS[4:])
        self.assertEqual([(cut[0], cut[1]) for cut in route.cuts], [(2, 7), (3, 0)])
        self.assertEqual(3 + 7, 5 + 5)

    def test_rejects_state_it_cannot_store(self):
        table = self.table()
        table.cuts[0] = (2, 7, "1", "007")
        with self.assertRaisesRegex(ValueError, "cannot store the state at frame 2"):
            whole_game.save(Path("unused"), table, {})

    def test_check_finds_lost_progress(self):
        good = {"scenes": [[1, 37], [90, 41]], "completed": [[50, 41, 0], [80, 41, 1]],
                "positions": [[300, 0, 0, 0], [600, 100, 0, 0]]}
        whole_game.check(good, dict(good, scenes=[[1, 37], [91, 41]], positions=[[300, 0, 0, 5], [600, 60, 0, 0]]))
        for name, got, error in [
            ("scenes", good["scenes"][:1], "scenes changed"),
            ("completed", good["completed"][::-1], "completed changed"),
            ("completed", good["completed"] + [[95, 41, 2]], "completed changed"),
            ("positions", [[300, 0, 0, 0], [600, 200, 0, 0]], "left the path"),
            ("positions", good["positions"][:1], "left the path"),
        ]:
            with self.subTest(name=name, got=got), self.assertRaisesRegex(ValueError, error):
                whole_game.check(good, dict(good, **{name: got}))

    def test_routes_run_from_new_game_to_the_credits(self):
        routes = whole_game.contents()
        self.assertEqual(set(routes), {"quick", "long"})
        self.assertEqual(routes["long"]["teleports"], [])
        for name, route in routes.items():
            scenes = [scene for _, scene in route["checks"]["scenes"]]
            with self.subTest(route=name):
                # The title once at the start and once after the credits (33), never for CHAPTERS.
                self.assertEqual(scenes[:3], [37, 33, 29])
                self.assertEqual(scenes[-3:], [24, 29, 33])
                done = {event for _, _, event in route["checks"]["completed"]}
                # Mr Barrel paid, the ride out of the mansion, the vault, and the final boss.
                self.assertLessEqual({39, 173, 178, 180, 181, 182}, done)
                # The cash at the top of The Bluff and on the Windy ledge.
                self.assertLessEqual({127, 18}, done)
        # The quick route must stay worth having.
        inputs = {name: sum(last - first + 1 for first, last in route["ranges"]) for name, route in routes.items()}
        self.assertLess(inputs["quick"], inputs["long"] * 0.8)

    def test_sub_chapters_start_in_their_scene(self):
        entries = runner.chapters()
        for name, route in whole_game.contents().items():
            with self.subTest(route=name):
                checks = route["checks"]
                stops = whole_game.stops(entries, checks)
                self.assertEqual([title for _, title in stops], [f"{e.chapter}: {e.name}" for e in entries])
                frames = [frame for frame, _ in stops]
                self.assertEqual(frames, sorted(set(frames)))
                self.assertLess(frames[-1], sum(last - first + 1 for first, last in route["ranges"]))
                for entry, frame in zip(entries, frames):
                    self.assertEqual([s for at, s in checks["scenes"] if at <= frame][-1], entry.scene, entry.name)

    def test_a_scene_never_entered_has_no_start(self):
        with self.assertRaisesRegex(ValueError, "never enters"):
            whole_game.stops(runner.chapters(), {"scenes": [[1, 37]], "completed": []})

    def test_watching_checks_only_an_undisturbed_run(self):
        moved = "[conker] replay controls: moved from input 5 to 9 (here)\n"
        ended = "[conker] test exit at frame 6\n"
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / "marks.txt").write_text("old\ninput 5, here\n")
            for log, expected in ((ended, True), (moved + ended, False), ("", False)):
                (folder / "run.log").write_text(log)
                process = SimpleNamespace(wait=lambda: 0)
                with self.subTest(log=log), patch("builtins.print") as shown:
                    self.assertEqual(runner.finish_watching(process, folder, folder, 1), expected)
                    self.assertIn("input 5, here", shown.call_args.args[0])
                    self.assertNotIn("  old", shown.call_args.args[0].splitlines())
            with self.assertRaisesRegex(ValueError, "early exit"):
                runner.finish_watching(SimpleNamespace(wait=lambda: 1), folder, folder, 2)

    def test_launch_starts_without_a_save(self):
        route = whole_game.load("quick", self.pack({"quick": ([[1, 6]], [], {})}))
        args = SimpleNamespace(binary="game", rom="rom")
        with tempfile.TemporaryDirectory() as tmp, patch.object(whole_game, "load", return_value=route), \
                patch.object(runner.subprocess, "Popen") as start, \
                patch.object(runner, "whole_game_controls", return_value=Path("controls")), \
                patch.object(runner, "finish", side_effect=ValueError("stop")):
            start.return_value.poll.return_value = 0
            with self.assertRaisesRegex(ValueError, "stop"):
                runner.play_whole_game(args, Path(tmp), "quick")
            env = start.call_args.kwargs["env"]
            self.assertEqual((env["CONKER_TEST_DEPTH"], env["CONKER_TEST_EXIT_AT"]), ("clear", "6"))
            self.assertEqual(env["CONKER_REPLAY_CONTROLS"], "controls")
            self.assertEqual(list((Path(tmp) / "conker-recomp-data/saves").iterdir()), [])
            self.assertFalse((Path(tmp) / "cuts.log").exists())
            self.assertEqual((Path(tmp) / "pad.log").read_text().splitlines()[-1], f"6 12 {self.ROWS[-1]}")
            # The game reads nothing from a line without the clock's column.
            other = runner.script([], 1).splitlines()[-1]
            self.assertEqual(len(f"6 12 {self.ROWS[-1]}".split()), len(other.split()) - 7)

    def test_a_game_over_is_not_the_ending(self):
        route = whole_game.load("quick", self.pack({"quick": ([[1, 6]], [], {})}))
        args = SimpleNamespace(binary="game", rom="rom")
        log = "replaying 6 frames of input\n[conker] test cutscene begin at frame 5 scene 24 script {}\n"
        for script, reason in ((16, "final film"), (19, "checked")):
            with self.subTest(script=script), tempfile.TemporaryDirectory() as tmp, \
                    patch.object(whole_game, "load", return_value=route), patch.object(runner, "running"), \
                    patch.object(runner, "whole_game_controls", return_value=Path("controls")), \
                    patch.object(runner, "finish", return_value=(log.format(script), [], [])), \
                    patch.object(runner, "trace"), \
                    patch.object(whole_game, "check", side_effect=ValueError("checked")), \
                    self.assertRaisesRegex(ValueError, reason):
                runner.play_whole_game(args, Path(tmp), "quick")


class PeerTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.host, self.guest = (Path(tmp.name) / role for role in ("host", "guest"))
        for folder in (self.host, self.guest):
            folder.mkdir()
            one, two = runner.multi_inputs("deathmatch")
            (folder / "input.log").write_text(runner.together(one, two))
            (folder / "hash.log").write_text("".join(
                str(frame) + " 00000000" * 256 + "\n" for frame in range(30, runner.MATCH_FRAMES + 1, 30)))

    def test_identical(self):
        runner.compare_peers(self.host, self.guest)

    def test_missing_last_hash_on_both(self):
        for folder in (self.host, self.guest):
            path = folder / "hash.log"
            path.write_text("".join(path.read_text().splitlines(keepends=True)[:-1]))
        with self.assertRaisesRegex(ValueError, "hash.log gap"):
            runner.compare_peers(self.host, self.guest)

    def test_game_block_difference(self):
        path = self.guest / "hash.log"
        rows = path.read_text().splitlines()
        fields = rows[0].split()
        fields[1 + 0x21] = "00000001"
        rows[0] = " ".join(fields)
        path.write_text("\n".join(rows))
        with self.assertRaisesRegex(ValueError, "hash.log divergence at 30"):
            runner.compare_peers(self.host, self.guest)

    def test_input_difference(self):
        path = self.guest / "input.log"
        path.write_text(path.read_text().replace(":1000,", ":0000,", 1))
        with self.assertRaisesRegex(ValueError, "input.log divergence"):
            runner.compare_peers(self.host, self.guest)

    def test_guest_never_joins(self):
        for folder in (self.host, self.guest):
            path = folder / "input.log"
            path.write_text(path.read_text().replace(":1000,", ":0000,"))
        with self.assertRaisesRegex(ValueError, "no guest Start"):
            runner.compare_peers(self.host, self.guest)


if __name__ == "__main__":
    unittest.main()
