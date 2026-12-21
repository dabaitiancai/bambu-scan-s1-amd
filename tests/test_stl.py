"""Cross-platform synthetic checks. No scanner or application files needed."""
import struct
import tempfile
import unittest
from pathlib import Path

from tools.check_stl import check


POINTS = [(0., 0., 0.), (1., 0., 0.), (0., 1., 0.), (0., 0., 1.)]
FACES = [(0, 2, 1), (0, 1, 3), (0, 3, 2), (1, 2, 3)]


class EdgeTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "测试.stl"

    def fixture(self, faces, points=POINTS):
        with self.path.open("wb") as file:
            file.write(struct.pack("<80sI", b"fixture", len(faces)))
            for i, j, k in faces:
                file.write(struct.pack("<12fH", 0, 0, 0, *points[i], *points[j], *points[k], 0))
        return self.path

    def test_tetrahedron(self):
        path = self.fixture(FACES)
        original = path.read_bytes()
        self.assertTrue(check(path)["closed_edge_test"])
        self.assertEqual(path.read_bytes(), original)

    def test_missing_face(self):
        result = check(self.fixture(FACES[:-1]))
        self.assertEqual(result["boundary"], 3)
        self.assertFalse(result["closed_edge_test"])

    def test_flipped_face(self):
        result = check(self.fixture(FACES[:-1] + [FACES[-1][::-1]]))
        self.assertEqual(result["same_direction"], 3)
        self.assertFalse(result["closed_edge_test"])

    def test_duplicate_face(self):
        result = check(self.fixture(FACES + FACES[:1]))
        self.assertEqual(result["nonmanifold_edges"], 3)
        self.assertFalse(result["closed_edge_test"])

    def test_collinear(self):
        result = check(self.fixture(FACES, POINTS[:3] + [(2., 0., 0.)]))
        self.assertEqual(result["zero_area"], 1)
        self.assertFalse(result["closed_edge_test"])

    def test_bad_length(self):
        path = self.fixture(FACES)
        path.write_bytes(path.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            check(path)

    def test_nonfinite(self):
        with self.assertRaises(ValueError):
            check(self.fixture(FACES, POINTS[:3] + [(float("nan"), 0., 0.)]))

    def test_empty(self):
        with self.assertRaises(ValueError):
            check(self.fixture([]))
