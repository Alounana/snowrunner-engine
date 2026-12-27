"""Synthetic slice tests. Run python -W error -m unittest tools.tests.test_ice_life."""
import unittest

from tools.research.ice.ice_life import correlate


def event(line, name, record="a", gen=10):
    return (f"2026-12-17 22:10:07.207 [240hz.log:L{line}] [IceLife] step=123 event={name} "
            f"record={record} gen={gen} plant=1234 body=BC ci=00 y=FF")


class IceLifeTest(unittest.TestCase):
    def test_same_step_and_reused_ids(self):
        names = ["create", "over", "break", "pose", "idle", "unload", "pending", "retire"]
        lines = [event(i, name) for i, name in enumerate(names, 1)]
        lines.extend([event(9, "before", "0x0A", 11), event(10, "create", "A", 11),
                      event(11, "replay", "A", 11), event(12, "break", "A", 11),
                      event(13, "failed", "B", 11)])
        result = correlate(lines)
        self.assertFalse(result["errors"])
        self.assertEqual(len(result["records"]), 2)
        a = result["records"]["000000000000000A"]
        self.assertEqual(a["generations"]["10"]["events"], names)
        self.assertEqual(a["generations"]["11"]["lines"], [9, 10, 11, 12])
        self.assertEqual(a["timeline"][-1]["extra"], {"y": "FF"})

    def test_decode_and_detect_missing_events(self):
        xyz = "3F800000C00000003F000000"
        rows = [event(1, "create") + " seq=3 tm=" + "00000000" * 9 + xyz,
                event(2, "hold") + " seq=5 map=" + xyz, event(3, "before") + " saved=00"]
        result = correlate(rows)
        self.assertEqual(result["sequence_gaps"], [[4, 4]])
        self.assertEqual(len(result["errors"]), 1)
        timeline = result["records"]["000000000000000A"]["timeline"]
        self.assertEqual(timeline[0]["tm_xyz"], (1., -2., .5))
        self.assertEqual(timeline[0]["tm_xyz"], timeline[1]["map_xyz"])

    def test_unknown_identity_never_joins(self):
        rows = [event(1, "break", "0"), event(2, "over", "0x0"), event(3, "idle", gen=0),
                event(4, "before").replace("gen=10 ", "")]
        result = correlate(rows)
        self.assertEqual(len(result["unmatched"]), 4)
        self.assertFalse(result["records"])

    def test_partial_slice_and_malformed(self):
        result = correlate(["unrelated", event(1, "break"), event(1, "break"),
                            event(3, "pose", "bad-id"), event(4, "pose", gen="FF"),
                            event(5, "create") + " body=12", "[IceLife] step=99"])
        self.assertEqual(len(result["errors"]), 5)
        self.assertEqual(result["records"]["000000000000000A"]["generations"]["10"]["events"],
                         ["break"])


if __name__ == "__main__":
    unittest.main()
