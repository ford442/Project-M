#!/usr/bin/env python3
"""Writes the .glb meshes that presets in this repository name with [pm_ext] mesh_N_file.

They are generated so that nobody has to ask where a model came from. The output is the same on
every run; --check fails if a committed file differs.

  python3 scripts/generate_preset_meshes.py [--check]
"""
import argparse
import json
import math
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def normalized(vector):
    length = math.sqrt(sum(value * value for value in vector))
    return tuple(value / length for value in vector)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def cube():
    """A cube of six faces with four vertices each: hard edges, texture coordinates 0..1 per face."""
    vertices, indices = [], []
    for axis in range(3):
        for sign in (1.0, -1.0):
            normal = [0.0, 0.0, 0.0]
            normal[axis] = sign
            up = (0.0, 0.0, -sign) if axis == 1 else (0.0, 1.0, 0.0)
            right = cross(up, normal)
            base = len(vertices)
            for u, v in ((0, 0), (1, 0), (0, 1), (1, 1)):
                position = tuple(normal[i] + right[i] * (u * 2 - 1) + up[i] * (1 - v * 2) for i in range(3))
                vertices.append((position, tuple(normal), (float(u), float(v))))
            indices += [base, base + 2, base + 1, base + 1, base + 2, base + 3]
    return vertices, indices


def glb(vertices, indices, name, color):
    """A one-mesh GLB: interleaving nothing, 16-bit indices, tightly packed views."""
    positions = b"".join(struct.pack("<3f", *vertex[0]) for vertex in vertices)
    normals = b"".join(struct.pack("<3f", *vertex[1]) for vertex in vertices)
    coordinates = b"".join(struct.pack("<2f", *vertex[2]) for vertex in vertices)
    index_bytes = struct.pack(f"<{len(indices)}H", *indices)
    blobs = [positions, normals, coordinates, index_bytes]
    views, offset = [], 0
    for index, blob in enumerate(blobs):
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(blob), "target": 34963 if index == 3 else 34962})
        offset += len(blob) + -len(blob) % 4
    binary = b"".join(blob + b"\0" * (-len(blob) % 4) for blob in blobs)
    packed = [struct.unpack("<3f", positions[i : i + 12]) for i in range(0, len(positions), 12)]
    document = {
        "asset": {"version": "2.0", "generator": "projectM scripts/generate_preset_meshes.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": name}],
        "materials": [{"pbrMetallicRoughness": {"baseColorFactor": color}}],
        "meshes": [{"name": name, "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}],
        "accessors": [
            {
                "bufferView": 0,
                "componentType": 5126,
                "count": len(vertices),
                "type": "VEC3",
                "min": [min(position[i] for position in packed) for i in range(3)],
                "max": [max(position[i] for position in packed) for i in range(3)],
            },
            {"bufferView": 1, "componentType": 5126, "count": len(vertices), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(vertices), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(indices), "type": "SCALAR"},
        ],
        "bufferViews": views,
        "buffers": [{"byteLength": len(binary)}],
    }
    text = json.dumps(document, separators=(",", ":")).encode("ascii")
    text += b" " * (-len(text) % 4)
    length = 12 + 8 + len(text) + 8 + len(binary)
    return (
        struct.pack("<4sII", b"glTF", 2, length)
        + struct.pack("<I4s", len(text), b"JSON")
        + text
        + struct.pack("<I4s", len(binary), b"BIN\0")
        + binary
    )


def meshes():
    """(path, contents) of every mesh."""
    yield ROOT / "presets/tests/ext/test-cube.glb", glb(*cube(), "test-cube", [0.8, 0.2, 0.1, 1.0])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="compare with the committed files instead of writing them")
    check = parser.parse_args().check
    stale = []
    for path, contents in meshes():
        if check:
            if not path.exists() or path.read_bytes() != contents:
                stale.append(path)
        else:
            path.write_bytes(contents)
            print(f"{path.relative_to(ROOT)}: {len(contents)} bytes")
    if stale:
        sys.exit("not what scripts/generate_preset_meshes.py writes: " + ", ".join(str(path.relative_to(ROOT)) for path in stale))


if __name__ == "__main__":
    main()
