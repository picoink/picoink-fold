"""Check threshold uncertainty and completeness using synthetic annotations."""
import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[2]/"Code/PocketMageOS/fold/tests/optical_latency.py"
spec = importlib.util.spec_from_file_location("optical", path)
optical = importlib.util.module_from_spec(spec)
spec.loader.exec_module(optical)


class OpticalScore(unittest.TestCase):
    def test_thresholds(self):
        rows = [dict(group=g, sample=i, outcome="readable", target="字", clip="fixture",
                     glass_c="22.5", fps="240", exposure_ms="1", key_frame="0", readable_frame="22")
                for g in optical.GROUPS for i in range(1,101)]
        for i in range(4):
            rows[i]["readable_frame"] = "24"
        rows[4]["outcome"] = "missing"
        result = optical.score(rows)
        self.assertEqual((result["insert"]["passed"], result["insert"]["uncertain"],
                          result["insert"]["unreadable"]), (95,4,1))
        self.assertEqual(result["commit"]["passed"], 100)
        with self.assertRaises(ValueError):
            optical.score(rows[:-1])
        with self.assertRaises(ValueError):
            optical.score(rows + [rows[-1]])


if __name__ == "__main__":
    unittest.main()
