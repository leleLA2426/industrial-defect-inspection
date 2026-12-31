import unittest
from evaluate_neu import match


class MatchingTest(unittest.TestCase):
    def test_missed_and_duplicate(self):
        box = (0, 0, 5, 5)
        gt = {"a": [box], "b": [box]}
        rows = [(0.91, "a", box), (0.9, "a", box), (0.1, "b", box)]
        tp, fp, fn, ap = match(gt, rows, .5)
        self.assertEqual((tp, fp, fn), (1, 1, 1))
        self.assertAlmostEqual(ap, (51 + 50 * 2 / 3) / 101)
        self.assertEqual(match(gt, [], .5), (0, 0, 2, 0))

    def test_inclusive_threshold(self):
        gt = {"a": [(0, 0, 10, 10)]}
        rows = [(0.25, "a", (0, 0, 5, 10))]
        self.assertEqual(match(gt, rows, .5), (1, 0, 0, 1))
        self.assertEqual(match(gt, rows, .55), (0, 1, 1, 0))


if __name__ == "__main__":
    unittest.main()
