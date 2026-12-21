"""Check binary STL edges in memory without rewriting the input."""
import argparse
import json
from pathlib import Path
import struct

import numpy as np


RECORD = np.dtype([("normal", "<f4", 3), ("xyz", "<f4", (3, 3)), ("attr", "<u2")])


def check(path):
    with path.open("rb") as stream:
        header = stream.read(84)
        if len(header) != 84:
            raise ValueError("truncated STL header")
        count = struct.unpack_from("<I", header, 80)[0]
        if not count or path.stat().st_size != 84 + RECORD.itemsize * count:
            raise ValueError("expected binary STL with a valid triangle count")
        data = np.fromfile(stream, dtype=RECORD, count=count)
        if len(data) != count or stream.read(1):
            raise ValueError("file size changed while reading")
    if not np.isfinite(data["xyz"]).all() or not np.isfinite(data["normal"]).all():
        raise ValueError("non-finite vertex or normal")

    # Merge only bit-identical points, treating negative zero as zero.
    points = data["xyz"].reshape(-1, 3).copy()
    points[points == 0] = 0
    _, first, indices = np.unique(points.view("V12"), return_index=True, return_inverse=True)
    faces = indices.reshape(-1, 3).astype(np.int64)
    vertices = points[first].astype(np.float64)
    a, b, c = vertices[faces].transpose(1, 0, 2)
    degenerate = np.all(np.cross(b - a, c - a) == 0, axis=1)
    # An edge used twice should be traversed in opposite directions.
    start, end = faces[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2).T
    keys = np.minimum(start, end) * len(vertices) + np.maximum(start, end)
    order = np.argsort(keys)
    boundaries = np.r_[0, np.flatnonzero(np.diff(keys[order])) + 1]
    uses = np.diff(np.r_[boundaries, len(keys)])
    net = np.add.reduceat(np.where(start < end, 1, -1)[order], boundaries)
    errors = {
        "boundary": int(np.count_nonzero(uses == 1)),
        "nonmanifold_edges": int(np.count_nonzero(uses > 2)),
        "same_direction": int(np.count_nonzero((uses == 2) & (net != 0))),
        "zero_area": int(degenerate.sum()),
    }
    return {"triangles": count, "vertices": len(vertices), **errors,
            "closed_edge_test": not any(errors.values())}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    args = parser.parse_args()
    try:
        result = check(args.file)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2))
    return 0 if result["closed_edge_test"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
