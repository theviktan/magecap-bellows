"""Writes the skinned test models the engine's animation tests read.

BellowsTests/Data/SkinnedColumn.glb (and the copy FeatureTest animates, in its Models folder) is a 2 m column standing on the origin, skinned to two joints
("Base" at the floor and its child "Top" 1 m up), with three clips:

* "Bend" (2 s, LINEAR): Top turns about Z from 0 to 90 degrees at 1 s and back.
* "Wave" (1 s): Base turns about Y a quarter turn and back (LINEAR), Base rises 0.5 m at 0.5 s and drops
  back at 1 s (STEP), and Top grows to 2x at 0.5 s (CUBICSPLINE, flat tangents).
* "Walk" (1 s, LINEAR): Base moves 2 m along +Z and turns a quarter turn about Y, for root motion.

BellowsTests/Data/SkinnedLeg.glb, for inverse kinematics, is a 2 m leg hanging from "Hip" (2 m up, a root
joint) through "Knee" (1 m down) to "Ankle" (on the floor), with one clip:

* "Step" (1 s, LINEAR): the thigh swings 30 degrees forward and the knee bends 60 degrees at 0.5 s, and back.

BellowsTests/Data/SkinnedLegShort.glb, for retargeting, is the same leg at half the size, rigged another
way: "rig:Hips" (1 m up) > "rig:Knee" (0.5 m down, its rest turned a quarter turn about Y, so its own
axes differ from the long leg's Knee) > "rig:Ankle" (on the floor), with one clip:

* "Kick" (1 s, LINEAR): at 0.5 s the thigh swings 45 degrees forward, the knee bends 90 degrees (about
  its own Z, which its rest turn points along the leg's X) and the hips rise 0.1 m; and back.

BellowsTests/Data/SkinnedImportCases.glb is the column again, with the rigging mistakes the importer
reports, for its notes: "Hat", an unskinned mesh under the Top bone with a shape key; a second set of
joints and weights on the column; "Blob", a mesh bound to a second skin; and animations that move the
column's mesh node and the hat's shape key. Its clips: "Bend" (2 s, Top turns 90 degrees about Z and back,
a clean loop) and "Lean" (1 s, Top turns 30 degrees and stays: a loop seam).

BellowsTests/Data/TwoMaterials.glb, for per-entity material colors, is two 1 m squares facing +Z side by
side on the floor, the left one (x -1 to 0) with the material "Skin" (white) and the right one (x 0 to 1)
with "Cloth" (blue); not skinned.

They are written by hand (no third-party modules) so the files are the same everywhere:
    python Tools/GenerateTestModels.py
"""

from __future__ import annotations

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COLUMN_OUTPUTS = [
    ROOT / "BellowsTests" / "Data" / "SkinnedColumn.glb",
    ROOT / "Projects" / "FeatureTest" / "Assets" / "Models" / "SkinnedColumn.glb",
]
LEG_OUTPUTS = [ROOT / "BellowsTests" / "Data" / "SkinnedLeg.glb"]
SHORT_LEG_OUTPUTS = [ROOT / "BellowsTests" / "Data" / "SkinnedLegShort.glb"]
CASES_OUTPUTS = [ROOT / "BellowsTests" / "Data" / "SkinnedImportCases.glb"]
TWO_MATERIALS_OUTPUTS = [ROOT / "BellowsTests" / "Data" / "TwoMaterials.glb"]

FLOAT, UNSIGNED_BYTE, UNSIGNED_SHORT = 5126, 5121, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963


class Builder:
    """Collects buffer views and accessors into one binary buffer."""

    def __init__(self) -> None:
        self.data = bytearray()
        self.views: list[dict] = []
        self.accessors: list[dict] = []

    def add(self, payload: bytes, component: int, count: int, kind: str, target: int | None = None,
            minimum: list[float] | None = None, maximum: list[float] | None = None) -> int:
        while len(self.data) % 4:
            self.data.append(0)
        view = {"buffer": 0, "byteOffset": len(self.data), "byteLength": len(payload)}
        if target is not None:
            view["target"] = target
        self.data += payload
        self.views.append(view)
        accessor = {"bufferView": len(self.views) - 1, "componentType": component, "count": count, "type": kind}
        if minimum is not None:
            accessor["min"] = minimum
            accessor["max"] = maximum
        self.accessors.append(accessor)
        return len(self.accessors) - 1

    def floats(self, values: list[float], kind: str, target: int | None = None, bounds: bool = False) -> int:
        width = {"SCALAR": 1, "VEC3": 3, "VEC4": 4, "MAT4": 16}[kind]
        count = len(values) // width
        minimum = maximum = None
        if bounds:
            minimum = [min(values[i::width]) for i in range(width)]
            maximum = [max(values[i::width]) for i in range(width)]
        return self.add(struct.pack(f"<{len(values)}f", *values), FLOAT, count, kind, target, minimum, maximum)


def quat_about(axis: tuple[float, float, float], degrees: float) -> list[float]:
    half = math.radians(degrees) / 2.0
    s = math.sin(half)
    return [axis[0] * s, axis[1] * s, axis[2] * s, math.cos(half)]


def column() -> tuple[list[float], list[float], list[int], list[float], list[int]]:
    """A square column 0.2 m wide and 2 m tall in 9 rings, with smooth weights around the knee at 1 m."""
    positions: list[float] = []
    normals: list[float] = []
    joints: list[int] = []
    weights: list[float] = []
    corners = [(-0.1, -0.1), (0.1, -0.1), (0.1, 0.1), (-0.1, 0.1)]
    rings = 9
    for ring in range(rings):
        y = 2.0 * ring / (rings - 1)
        top = min(max((y - 0.75) / 0.5, 0.0), 1.0)
        for x, z in corners:
            positions += [x, y, z]
            length = math.hypot(x, z)
            normals += [x / length, 0.0, z / length]
            joints += [0, 1, 0, 0]
            weights += [1.0 - top, top, 0.0, 0.0]
    indices: list[int] = []
    for ring in range(rings - 1):
        for side in range(4):
            a = ring * 4 + side
            b = ring * 4 + (side + 1) % 4
            c = a + 4
            d = b + 4
            indices += [a, b, d, a, d, c]
    return positions, normals, joints, weights, indices


def tube(heights: list[float], ring_joints: list[tuple[int, int, float]]) -> tuple[list[float], list[float], list[int], list[float], list[int]]:
    """A square tube 0.15 m wide with a ring at each height, each ring skinned to two joints (the second by its weight)."""
    positions: list[float] = []
    normals: list[float] = []
    joints: list[int] = []
    weights: list[float] = []
    corners = [(-0.075, -0.075), (0.075, -0.075), (0.075, 0.075), (-0.075, 0.075)]
    for y, (first, second, weight) in zip(heights, ring_joints):
        for x, z in corners:
            positions += [x, y, z]
            length = math.hypot(x, z)
            normals += [x / length, 0.0, z / length]
            joints += [first, second, 0, 0]
            weights += [1.0 - weight, weight, 0.0, 0.0]
    indices: list[int] = []
    for ring in range(len(heights) - 1):
        for side in range(4):
            a = ring * 4 + side
            b = ring * 4 + (side + 1) % 4
            indices += [a, b, b + 4, a, b + 4, a + 4]
    return positions, normals, joints, weights, indices


def glb(builder: Builder, document: dict) -> bytes:
    """Packs a glTF document and its buffer into one binary file."""
    document["accessors"] = builder.accessors
    document["bufferViews"] = builder.views
    document["buffers"] = [{"byteLength": len(builder.data)}]
    text = json.dumps(document, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    binary = bytes(builder.data) + b"\0" * (-len(builder.data) % 4)
    total = 12 + 8 + len(text) + 8 + len(binary)
    return (struct.pack("<4sII", b"glTF", 2, total)
            + struct.pack("<I4s", len(text), b"JSON") + text
            + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def skinned_mesh(builder: Builder, geometry: tuple[list[float], list[float], list[int], list[float], list[int]]) -> dict:
    """The mesh's attributes and indices, added to the buffer."""
    positions, normals, joints, weights, indices = geometry
    return {
        "attributes": {
            "POSITION": builder.floats(positions, "VEC3", ARRAY_BUFFER, bounds=True),
            "NORMAL": builder.floats(normals, "VEC3", ARRAY_BUFFER),
            "JOINTS_0": builder.add(bytes(joints), UNSIGNED_BYTE, len(joints) // 4, "VEC4", ARRAY_BUFFER),
            "WEIGHTS_0": builder.floats(weights, "VEC4", ARRAY_BUFFER),
        },
        "indices": builder.add(struct.pack(f"<{len(indices)}H", *indices), UNSIGNED_SHORT, len(indices), "SCALAR", ELEMENT_ARRAY_BUFFER),
    }


def build_leg() -> bytes:
    builder = Builder()
    # Rings from the hip down: the thigh follows Hip, the knee blends into Knee, the shin follows Knee,
    # and the bottom ring is the ankle's.
    heights = [2.0, 1.75, 1.5, 1.25, 1.1, 1.0, 0.9, 0.75, 0.5, 0.25, 0.05, 0.0]
    ring_joints = [(0, 1, 0.0), (0, 1, 0.0), (0, 1, 0.0), (0, 1, 0.0), (0, 1, 0.25), (0, 1, 0.5), (0, 1, 0.75),
                   (0, 1, 1.0), (0, 1, 1.0), (1, 2, 0.0), (1, 2, 0.5), (1, 2, 1.0)]
    primitive = skinned_mesh(builder, tube(heights, ring_joints))

    # Inverse bind matrices (column-major): Hip 2 m up, Knee 1 m up, Ankle at the floor.
    def lifted(y: float) -> list[float]:
        return [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0.0, -y, 0.0, 1.0]
    inverse_binds = builder.floats(lifted(2.0) + lifted(1.0) + lifted(0.0), "MAT4")

    step_times = builder.floats([0.0, 0.5, 1.0], "SCALAR", bounds=True)
    thigh = builder.floats(quat_about((1, 0, 0), 0) + quat_about((1, 0, 0), -30) + quat_about((1, 0, 0), 0), "VEC4")
    knee = builder.floats(quat_about((1, 0, 0), 0) + quat_about((1, 0, 0), 60) + quat_about((1, 0, 0), 0), "VEC4")

    document = {
        "asset": {"version": "2.0", "generator": "MageCap Bellows Tools/GenerateTestModels.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [
            {"name": "Leg", "mesh": 0, "skin": 0},
            {"name": "Hip", "translation": [0.0, 2.0, 0.0], "children": [2]},
            {"name": "Knee", "translation": [0.0, -1.0, 0.0], "children": [3]},
            {"name": "Ankle", "translation": [0.0, -1.0, 0.0]},
        ],
        "meshes": [{"name": "Leg", "primitives": [primitive]}],
        "skins": [{"name": "LegRig", "joints": [1, 2, 3], "inverseBindMatrices": inverse_binds, "skeleton": 1}],
        "animations": [
            {"name": "Step",
             "samplers": [
                 {"input": step_times, "output": thigh, "interpolation": "LINEAR"},
                 {"input": step_times, "output": knee, "interpolation": "LINEAR"}],
             "channels": [
                 {"sampler": 0, "target": {"node": 1, "path": "rotation"}},
                 {"sampler": 1, "target": {"node": 2, "path": "rotation"}}]},
        ],
    }
    return glb(builder, document)


def build_short_leg() -> bytes:
    builder = Builder()
    heights = [1.0, 0.75, 0.6, 0.5, 0.4, 0.25, 0.05, 0.0]
    ring_joints = [(0, 1, 0.0), (0, 1, 0.0), (0, 1, 0.0), (0, 1, 0.5), (0, 1, 1.0), (1, 2, 0.0), (1, 2, 0.5), (1, 2, 1.0)]
    primitive = skinned_mesh(builder, tube(heights, ring_joints))

    def lifted(y: float) -> list[float]:
        return [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0.0, -y, 0.0, 1.0]
    # The knee's bind matrix holds its rest turn: model to its space is the turn undone, then the lift.
    knee_turn = quat_about((0, 1, 0), 90)
    knee_inverse = [0.0, 0, 1.0, 0, 0, 1.0, 0, 0, -1.0, 0, 0.0, 0, 0.0, -0.5, 0.0, 1.0]
    inverse_binds = builder.floats(lifted(1.0) + knee_inverse + lifted(0.0), "MAT4")

    def product(a: list[float], b: list[float]) -> list[float]:
        """The quaternion product a * b (x, y, z, w): b's turn, then a's."""
        ax, ay, az, aw = a
        bx, by, bz, bw = b
        return [aw * bx + ax * bw + ay * bz - az * by,
                aw * by - ax * bz + ay * bw + az * bx,
                aw * bz + ax * by - ay * bx + az * bw,
                aw * bw - ax * bx - ay * by - az * bz]

    kick_times = builder.floats([0.0, 0.5, 1.0], "SCALAR", bounds=True)
    thigh = builder.floats(quat_about((1, 0, 0), 0) + quat_about((1, 0, 0), -45) + quat_about((1, 0, 0), 0), "VEC4")
    knee = builder.floats(knee_turn + product(knee_turn, quat_about((0, 0, 1), 90)) + knee_turn, "VEC4")
    hop = builder.floats([0.0, 1.0, 0.0, 0.0, 1.1, 0.0, 0.0, 1.0, 0.0], "VEC3")

    document = {
        "asset": {"version": "2.0", "generator": "MageCap Bellows Tools/GenerateTestModels.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [
            {"name": "ShortLeg", "mesh": 0, "skin": 0},
            {"name": "rig:Hips", "translation": [0.0, 1.0, 0.0], "children": [2]},
            {"name": "rig:Knee", "translation": [0.0, -0.5, 0.0], "rotation": knee_turn, "children": [3]},
            {"name": "rig:Ankle", "translation": [0.0, -0.5, 0.0]},
        ],
        "meshes": [{"name": "ShortLeg", "primitives": [primitive]}],
        "skins": [{"name": "ShortLegRig", "joints": [1, 2, 3], "inverseBindMatrices": inverse_binds, "skeleton": 1}],
        "animations": [
            {"name": "Kick",
             "samplers": [
                 {"input": kick_times, "output": thigh, "interpolation": "LINEAR"},
                 {"input": kick_times, "output": knee, "interpolation": "LINEAR"},
                 {"input": kick_times, "output": hop, "interpolation": "LINEAR"}],
             "channels": [
                 {"sampler": 0, "target": {"node": 1, "path": "rotation"}},
                 {"sampler": 1, "target": {"node": 2, "path": "rotation"}},
                 {"sampler": 2, "target": {"node": 1, "path": "translation"}}]},
        ],
    }
    return glb(builder, document)


def build_cases() -> bytes:
    builder = Builder()
    positions, normals, joints, weights, indices = column()
    vertex_count = len(positions) // 3
    column_primitive = {
        "attributes": {
            "POSITION": builder.floats(positions, "VEC3", ARRAY_BUFFER, bounds=True),
            "NORMAL": builder.floats(normals, "VEC3", ARRAY_BUFFER),
            "JOINTS_0": builder.add(bytes(joints), UNSIGNED_BYTE, vertex_count, "VEC4", ARRAY_BUFFER),
            "WEIGHTS_0": builder.floats(weights, "VEC4", ARRAY_BUFFER),
            "JOINTS_1": builder.add(bytes(4 * vertex_count), UNSIGNED_BYTE, vertex_count, "VEC4", ARRAY_BUFFER),
            "WEIGHTS_1": builder.floats([0.0] * (4 * vertex_count), "VEC4", ARRAY_BUFFER),
        },
        "indices": builder.add(struct.pack(f"<{len(indices)}H", *indices), UNSIGNED_SHORT, len(indices), "SCALAR", ELEMENT_ARRAY_BUFFER),
    }
    # The hat: a 0.2 m tube 0.2 m tall, in its node's space (its node sits 1 m above Top, at the column's top).
    hat_positions, hat_normals, _, _, hat_indices = tube([0.0, 0.2], [(0, 0, 0.0), (0, 0, 0.0)])
    hat_primitive = {
        "attributes": {
            "POSITION": builder.floats(hat_positions, "VEC3", ARRAY_BUFFER, bounds=True),
            "NORMAL": builder.floats(hat_normals, "VEC3", ARRAY_BUFFER),
        },
        "indices": builder.add(struct.pack(f"<{len(hat_indices)}H", *hat_indices), UNSIGNED_SHORT, len(hat_indices), "SCALAR", ELEMENT_ARRAY_BUFFER),
        "targets": [{"POSITION": builder.floats([0.0] * len(hat_positions), "VEC3", ARRAY_BUFFER, bounds=True)}],
    }
    blob_primitive = skinned_mesh(builder, tube([0.0, 0.1], [(0, 0, 0.0), (0, 0, 0.0)]))

    identity = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
    top_inverse = identity[:12] + [0.0, -1.0, 0.0, 1.0]
    inverse_binds = builder.floats(identity + top_inverse, "MAT4")
    blob_binds = builder.floats(top_inverse, "MAT4")

    bend_times = builder.floats([0.0, 1.0, 2.0], "SCALAR", bounds=True)
    bend_rotations = builder.floats(quat_about((0, 0, 1), 0) + quat_about((0, 0, 1), 90) + quat_about((0, 0, 1), 0), "VEC4")
    column_moves = builder.floats([0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0], "VEC3")
    hat_weights = builder.floats([0.0, 1.0, 0.0], "SCALAR")
    lean_times = builder.floats([0.0, 1.0], "SCALAR", bounds=True)
    lean_rotations = builder.floats(quat_about((0, 0, 1), 0) + quat_about((0, 0, 1), 30), "VEC4")

    document = {
        "asset": {"version": "2.0", "generator": "MageCap Bellows Tools/GenerateTestModels.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1, 4]}],
        "nodes": [
            {"name": "Column", "mesh": 0, "skin": 0},
            {"name": "Base", "children": [2]},
            {"name": "Top", "translation": [0.0, 1.0, 0.0], "children": [3]},
            {"name": "Hat", "mesh": 1, "translation": [0.0, 1.0, 0.0]},
            {"name": "Blob", "mesh": 2, "skin": 1},
        ],
        "meshes": [
            {"name": "Column", "primitives": [column_primitive]},
            {"name": "Hat", "primitives": [hat_primitive], "weights": [0.0]},
            {"name": "Blob", "primitives": [blob_primitive]},
        ],
        "skins": [
            {"name": "ColumnRig", "joints": [1, 2], "inverseBindMatrices": inverse_binds, "skeleton": 1},
            {"name": "BlobRig", "joints": [2], "inverseBindMatrices": blob_binds},
        ],
        "animations": [
            {"name": "Bend",
             "samplers": [
                 {"input": bend_times, "output": bend_rotations, "interpolation": "LINEAR"},
                 {"input": bend_times, "output": column_moves, "interpolation": "LINEAR"},
                 {"input": bend_times, "output": hat_weights, "interpolation": "LINEAR"}],
             "channels": [
                 {"sampler": 0, "target": {"node": 2, "path": "rotation"}},
                 {"sampler": 1, "target": {"node": 0, "path": "translation"}},
                 {"sampler": 2, "target": {"node": 3, "path": "weights"}}]},
            {"name": "Lean",
             "samplers": [{"input": lean_times, "output": lean_rotations, "interpolation": "LINEAR"}],
             "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}]},
        ],
    }
    return glb(builder, document)


def build_column() -> bytes:
    builder = Builder()
    positions, normals, joints, weights, indices = column()
    position = builder.floats(positions, "VEC3", ARRAY_BUFFER, bounds=True)
    normal = builder.floats(normals, "VEC3", ARRAY_BUFFER)
    joint = builder.add(bytes(joints), UNSIGNED_BYTE, len(joints) // 4, "VEC4", ARRAY_BUFFER)
    weight = builder.floats(weights, "VEC4", ARRAY_BUFFER)
    index = builder.add(struct.pack(f"<{len(indices)}H", *indices), UNSIGNED_SHORT, len(indices), "SCALAR", ELEMENT_ARRAY_BUFFER)

    # Inverse bind matrices (column-major): Base at the origin, Top 1 m up.
    identity = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
    top_inverse = identity[:12] + [0.0, -1.0, 0.0, 1.0]
    inverse_binds = builder.floats(identity + top_inverse, "MAT4")

    bend_times = builder.floats([0.0, 1.0, 2.0], "SCALAR", bounds=True)
    bend_rotations = builder.floats(quat_about((0, 0, 1), 0) + quat_about((0, 0, 1), 90) + quat_about((0, 0, 1), 0), "VEC4")
    wave_times = builder.floats([0.0, 0.5, 1.0], "SCALAR", bounds=True)
    wave_rotations = builder.floats(quat_about((0, 1, 0), 0) + quat_about((0, 1, 0), 90) + quat_about((0, 1, 0), 0), "VEC4")
    wave_lift = builder.floats([0.0, 0.0, 0.0, 0.0, 0.5, 0.0, 0.0, 0.0, 0.0], "VEC3")
    # CUBICSPLINE keys are (in-tangent, value, out-tangent); flat tangents ease in and out.
    walk_times = builder.floats([0.0, 1.0], "SCALAR", bounds=True)
    walk_moves = builder.floats([0.0, 0.0, 0.0, 0.0, 0.0, 2.0], "VEC3")
    walk_turns = builder.floats(quat_about((0, 1, 0), 0) + quat_about((0, 1, 0), 90), "VEC4")
    zero = [0.0, 0.0, 0.0]
    wave_scale = builder.floats(zero + [1.0, 1.0, 1.0] + zero + zero + [2.0, 2.0, 2.0] + zero + zero + [1.0, 1.0, 1.0] + zero, "VEC3")

    document = {
        "asset": {"version": "2.0", "generator": "MageCap Bellows Tools/GenerateTestModels.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [
            {"name": "Column", "mesh": 0, "skin": 0},
            {"name": "Base", "children": [2]},
            {"name": "Top", "translation": [0.0, 1.0, 0.0]},
        ],
        "meshes": [{"name": "Column", "primitives": [{
            "attributes": {"POSITION": position, "NORMAL": normal, "JOINTS_0": joint, "WEIGHTS_0": weight},
            "indices": index}]}],
        "skins": [{"name": "ColumnRig", "joints": [1, 2], "inverseBindMatrices": inverse_binds, "skeleton": 1}],
        "animations": [
            {"name": "Bend",
             "samplers": [{"input": bend_times, "output": bend_rotations, "interpolation": "LINEAR"}],
             "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}]},
            {"name": "Wave",
             "samplers": [
                 {"input": wave_times, "output": wave_rotations, "interpolation": "LINEAR"},
                 {"input": wave_times, "output": wave_lift, "interpolation": "STEP"},
                 {"input": wave_times, "output": wave_scale, "interpolation": "CUBICSPLINE"}],
             "channels": [
                 {"sampler": 0, "target": {"node": 1, "path": "rotation"}},
                 {"sampler": 1, "target": {"node": 1, "path": "translation"}},
                 {"sampler": 2, "target": {"node": 2, "path": "scale"}}]},
            {"name": "Walk",
             "samplers": [
                 {"input": walk_times, "output": walk_moves, "interpolation": "LINEAR"},
                 {"input": walk_times, "output": walk_turns, "interpolation": "LINEAR"}],
             "channels": [
                 {"sampler": 0, "target": {"node": 1, "path": "translation"}},
                 {"sampler": 1, "target": {"node": 1, "path": "rotation"}}]},
        ],
    }
    return glb(builder, document)


def build_two_materials() -> bytes:
    builder = Builder()

    def square(left: float) -> dict:
        positions = [left, 0.0, 0.0, left + 1.0, 0.0, 0.0, left + 1.0, 1.0, 0.0, left, 1.0, 0.0]
        return {
            "attributes": {
                "POSITION": builder.floats(positions, "VEC3", ARRAY_BUFFER, bounds=True),
                "NORMAL": builder.floats([0.0, 0.0, 1.0] * 4, "VEC3", ARRAY_BUFFER),
            },
            "indices": builder.add(struct.pack("<6H", 0, 1, 2, 0, 2, 3), UNSIGNED_SHORT, 6, "SCALAR", ELEMENT_ARRAY_BUFFER),
        }

    skin, cloth = square(-1.0), square(0.0)
    skin["material"], cloth["material"] = 0, 1
    document = {
        "asset": {"version": "2.0", "generator": "MageCap Bellows Tools/GenerateTestModels.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "Squares", "mesh": 0}],
        "meshes": [{"name": "Squares", "primitives": [skin, cloth]}],
        "materials": [
            {"name": "Skin", "pbrMetallicRoughness": {"baseColorFactor": [1.0, 1.0, 1.0, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.8}},
            {"name": "Cloth", "pbrMetallicRoughness": {"baseColorFactor": [0.1, 0.2, 0.9, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.8}},
        ],
    }
    return glb(builder, document)


def main() -> None:
    for build, outputs in ((build_column, COLUMN_OUTPUTS), (build_leg, LEG_OUTPUTS), (build_short_leg, SHORT_LEG_OUTPUTS),
                           (build_cases, CASES_OUTPUTS), (build_two_materials, TWO_MATERIALS_OUTPUTS)):
        model = build()
        for output in outputs:
            output.write_bytes(model)
            print(f"Wrote {output.relative_to(ROOT)} ({len(model)} bytes)")


if __name__ == "__main__":
    main()
