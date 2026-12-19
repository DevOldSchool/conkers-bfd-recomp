"""Test the sample patch format without a ROM or extracted audio."""
import unittest

from build_samples import changed_runs


class ChangedRunsTest(unittest.TestCase):
    def test_separated_edits(self):
        # Leave the original frames between edits on the ROM.
        frame = bytes(9)
        first = b'\x01' + bytes(8)
        last = bytes(8) + b'\x02'
        edited = frame + first + last + frame * 2 + last
        self.assertEqual(
            list(changed_runs(100, bytes(len(edited)), bytearray(edited))),
            [(109, first + last), (145, last)],
        )

    def test_no_edits(self):
        self.assertEqual(list(changed_runs(0, bytes(18), bytes(18))), [])

    def test_invalid_frame_lengths(self):
        for size in (8, 18):
            with self.assertRaises(ValueError):
                list(changed_runs(0, bytes(size), bytes(8 if size == 8 else 9)))


if __name__ == "__main__":
    unittest.main()
