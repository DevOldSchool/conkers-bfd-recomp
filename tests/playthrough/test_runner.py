"""ROM-free checks for the route plan, replay comparisons and failure paths."""
import os
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import playthrough as runner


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
        self.assertEqual(len(runner.choose(self.entries, ["quick"])), 10)
        self.assertEqual(len(runner.choose(self.entries, ["all"])), 78)
        self.assertEqual(len(runner.choose(self.entries, ["windy", "windy-mrs-bee"])), 8)
        with self.assertRaises(ValueError):
            runner.choose(self.entries, ["unknown"])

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
