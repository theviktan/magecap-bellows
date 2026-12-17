"""Writes the models the starter effects use (Resources/Effects/Models): three low-poly rocks for Rock Smash
and a crate made of separate boards for Crate Break, whose parts fly apart. Standard library only.

    python Tools/GenerateEffectModels.py
"""
import json
import math
import random
import struct
from pathlib import Path

OUTPUT = Path(__file__).resolve().parent.parent / "Resources" / "Effects" / "Models"


def write_glb(path, nodes, materials):
    """nodes: (name, positions, normals, material index, translation); positions and normals are lists of (x, y, z)."""
    binary = bytearray()
    views, accessors, meshes, gltf_nodes = [], [], [], []

    def add(data, target, component, kind, count, minmax=None):
        while len(binary) % 4:
            binary.append(0)
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
        binary.extend(data)
        accessor = {"bufferView": len(views) - 1, "componentType": component, "count": count, "type": kind}
        if minmax:
            accessor["min"], accessor["max"] = minmax
        accessors.append(accessor)
        return len(accessors) - 1

    for name, positions, normals, material, translation in nodes:
        lows = [min(p[i] for p in positions) for i in range(3)]
        highs = [max(p[i] for p in positions) for i in range(3)]
        p = add(b"".join(struct.pack("<3f", *v) for v in positions), 34962, 5126, "VEC3", len(positions), (lows, highs))
        n = add(b"".join(struct.pack("<3f", *v) for v in normals), 34962, 5126, "VEC3", len(normals))
        i = add(struct.pack(f"<{len(positions)}I", *range(len(positions))), 34963, 5125, "SCALAR", len(positions))
        meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": p, "NORMAL": n}, "indices": i, "material": material}]})
        gltf_nodes.append({"name": name, "mesh": len(meshes) - 1, "translation": [float(v) for v in translation]})
    gltf = {
        "asset": {"version": "2.0", "generator": "MageCap Bellows Tools/GenerateEffectModels.py"},
        "scene": 0,
        "scenes": [{"nodes": list(range(len(gltf_nodes)))}],
        "nodes": gltf_nodes,
        "meshes": meshes,
        "materials": materials,
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(binary)}],
    }
    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * ((4 - len(text) % 4) % 4)
    while len(binary) % 4:
        binary.append(0)
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(text) + 8 + len(binary))
    out += struct.pack("<II", len(text), 0x4E4F534A) + text
    out += struct.pack("<II", len(binary), 0x004E4942) + bytes(binary)
    path.write_bytes(out)


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def normalized(v):
    length = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) or 1.0
    return (v[0] / length, v[1] / length, v[2] / length)


def flat(points, faces):
    """Flat-shaded triangles, each with three vertices of its own, facing out from the middle."""
    center = tuple(sum(p[i] for p in points) / len(points) for i in range(3))
    positions, normals = [], []
    for a, b, c in faces:
        pa, pb, pc = points[a], points[b], points[c]
        normal = cross(sub(pb, pa), sub(pc, pa))
        if sum(normal[i] * (pa[i] - center[i]) for i in range(3)) < 0:
            pb, pc = pc, pb
            normal = (-normal[0], -normal[1], -normal[2])
        positions += [pa, pb, pc]
        normals += [normalized(normal)] * 3
    return positions, normals


def icosahedron():
    t = (1.0 + math.sqrt(5.0)) / 2.0
    points = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
              (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
             (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10),
             (8, 6, 7), (9, 8, 1)]
    return [normalized(p) for p in points], faces


def rock(seed, stretch):
    """A chipped stone: an icosahedron whose corners are pulled in by different amounts, stretched."""
    rng = random.Random(seed)
    points, faces = icosahedron()
    shaped = []
    for p in points:
        radius = rng.uniform(0.7, 1.0)
        shaped.append(tuple(p[i] * radius * stretch[i] * 0.5 for i in range(3)))
    return flat(shaped, faces)


def box(half):
    hx, hy, hz = half
    corners = [(x, y, z) for x in (-hx, hx) for y in (-hy, hy) for z in (-hz, hz)]
    # Two triangles for each side: corners differing only in the side's axis.
    faces = [(0, 1, 3), (0, 3, 2), (4, 6, 7), (4, 7, 5), (0, 4, 5), (0, 5, 1), (2, 3, 7), (2, 7, 6), (0, 2, 6), (0, 6, 4),
             (1, 5, 7), (1, 7, 3)]
    return flat(corners, faces)


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    stone = [{"name": "Stone", "pbrMetallicRoughness": {"baseColorFactor": [0.36, 0.33, 0.3, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.92}}]
    for index, stretch in enumerate(((1.0, 0.8, 0.9), (1.2, 0.6, 0.85), (0.8, 0.9, 1.1))):
        positions, normals = rock(index + 7, stretch)
        write_glb(OUTPUT / f"Rock{index + 1}.glb", [("Rock", positions, normals, 0, (0.0, 0.0, 0.0))], stone)

    wood = [{"name": "Wood", "pbrMetallicRoughness": {"baseColorFactor": [0.55, 0.36, 0.2, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.8}},
            {"name": "Dark Wood", "pbrMetallicRoughness": {"baseColorFactor": [0.4, 0.25, 0.14, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.85}}]
    boards = []
    # Four walls of three planks, and a lid of three: a crate a meter across, its bottom at y = 0.
    for wall, (axis, side) in enumerate(((0, 1), (0, -1), (2, 1), (2, -1))):
        for plank in range(3):
            half = (0.04, 0.155, 0.42) if axis == 0 else (0.5, 0.155, 0.04)
            offset = [0.0, 0.17 + plank * 0.33, 0.0]
            offset[axis] = side * 0.46
            positions, normals = box(half)
            boards.append((f"Wall {wall + 1} Plank {plank + 1}", positions, normals, plank % 2, offset))
    for plank in range(3):
        positions, normals = box((0.5, 0.04, 0.155))
        boards.append((f"Lid Plank {plank + 1}", positions, normals, 1, (0.0, 1.03, -0.33 + plank * 0.33)))
    write_glb(OUTPUT / "Crate.glb", boards, wood)
    print(f"Wrote the effect models to {OUTPUT}")


if __name__ == "__main__":
    main()
