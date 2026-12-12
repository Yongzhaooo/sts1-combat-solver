"""Standard-library checks for the decision latency gate (no model required)."""
import unittest

from benchmark import evaluate, timing


class Gate(unittest.TestCase):
    def test_boundary(self):
        self.assertTrue(evaluate([(100, 90)] * 20)["meets_latency_gate"])
        self.assertFalse(evaluate([(100, 91)] * 20)["meets_latency_gate"])

    def test_slow_tail(self):
        rows = [(100, 60)] * 18 + [(100, 101)] * 2
        self.assertGreater(evaluate(rows)["reduction"], 0.1)
        self.assertFalse(evaluate(rows)["meets_latency_gate"])

    def test_nearest_rank(self):
        self.assertEqual(timing([i*1_000_000 for i in range(20, 0, -1)])["p95_ms"], 19)

    def test_empty(self):
        with self.assertRaises(ValueError):
            evaluate([])


if __name__ == "__main__":
    unittest.main()
