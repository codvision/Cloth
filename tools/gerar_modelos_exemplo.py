#!/usr/bin/env python3
"""Gera os modelos glTF de exemplo (exemplos/demo/modelos) sem dependências externas.

    python3 tools/gerar_modelos_exemplo.py

- caixote.glb: caixa de madeira com textura de cor e normal map (tábuas)
- pedra.glb:   pedra irregular (icosfera deformada por ruído)
- boneco.glb:  manequim com esqueleto (11 juntas) e animações idle, run, jump e fall
"""
import json
import math
import random
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "exemplos" / "demo" / "modelos"


# ---------------------------------------------------------------- PNG
def png(width, height, pixels):
    """pixels: bytearray RGB (width*height*3)."""
    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)
        raw += pixels[y * stride:(y + 1) * stride]

    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


# ---------------------------------------------------------------- ruído
def hash2(x, y, seed=0):
    h = (x * 374761393 + y * 668265263 + seed * 2147483647) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def value_noise(x, y, seed=0):
    xi, yi = math.floor(x), math.floor(y)
    fx, fy = x - xi, y - yi
    sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a, b = hash2(xi, yi, seed), hash2(xi + 1, yi, seed)
    c, d = hash2(xi, yi + 1, seed), hash2(xi + 1, yi + 1, seed)
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy


def noise3(p, seed=0):
    # Soma de ruídos 2D em planos diferentes: suficiente para deformar a pedra.
    x, y, z = p
    return (value_noise(x + 17.1, y, seed) + value_noise(y + 3.3, z, seed + 1) +
            value_noise(z + 9.7, x, seed + 2)) / 3.0


# ---------------------------------------------------------------- texturas do caixote
def crate_textures(size=256):
    color = bytearray(size * size * 3)
    height = [0.0] * (size * size)
    planks = 4
    border = size // 14
    for y in range(size):
        for x in range(size):
            i = y * size + x
            edge = min(x, y, size - 1 - x, size - 1 - y)
            if edge < border:  # moldura
                h = 1.0
                grain = value_noise(y * 0.05, x * 0.6, 7)
                base = (0.42, 0.27, 0.14)
            else:
                plank = (y * planks) // size
                v = (y * planks / size) - plank
                groove = min(v, 1 - v) * size / planks
                h = 0.55 if groove < 2.0 else 0.8
                grain = value_noise(x * 0.04 + plank * 13, y * 0.5, 3)
                tone = 0.85 + 0.25 * hash2(plank, 1, 5)
                base = (0.50 * tone, 0.33 * tone, 0.18 * tone)
            fine = value_noise(x * 0.3, y * 0.3, 11)
            k = 0.75 + 0.35 * grain + 0.1 * fine
            if h < 0.6:
                k *= 0.45
            height[i] = h + 0.04 * grain
            color[i * 3:i * 3 + 3] = bytes(min(255, int(255 * c * k)) for c in base)
    normal = bytearray(size * size * 3)
    for y in range(size):
        for x in range(size):
            hl = height[y * size + max(x - 1, 0)]
            hr = height[y * size + min(x + 1, size - 1)]
            hu = height[max(y - 1, 0) * size + x]
            hd = height[min(y + 1, size - 1) * size + x]
            nx, ny, nz = (hl - hr) * 3.0, (hd - hu) * 3.0, 1.0
            n = math.sqrt(nx * nx + ny * ny + nz * nz)
            i = (y * size + x) * 3
            normal[i:i + 3] = bytes(int((c / n * 0.5 + 0.5) * 255) for c in (nx, ny, nz))
    return png(size, size, color), png(size, size, normal)


# ---------------------------------------------------------------- geometria
def cube_mesh():
    faces = [((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
             ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
             ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0))]
    pos, nrm, uv, idx = [], [], [], []
    for n, u, v in faces:
        base = len(pos)
        for su, sv, tu, tv in ((-1, -1, 0, 1), (1, -1, 1, 1), (1, 1, 1, 0), (-1, 1, 0, 0)):
            pos.append(tuple(0.5 * (n[k] + su * u[k] + sv * v[k]) for k in range(3)))
            nrm.append(n)
            uv.append((tu, tv))
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, uv, idx


def rock_mesh(subdivisions=3, seed=4):
    t = (1 + 5 ** 0.5) / 2
    verts = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t),
             (0, -1, -t), (0, 1, -t), (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    verts = [tuple(c / math.sqrt(sum(a * a for a in v)) for c in v) for v in verts]
    tris = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4),
            (11, 10, 2), (10, 7, 6), (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8),
            (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(subdivisions):
        cache, new = {}, []

        def mid(a, b):
            key = (min(a, b), max(a, b))
            if key not in cache:
                m = [(verts[a][k] + verts[b][k]) / 2 for k in range(3)]
                length = math.sqrt(sum(c * c for c in m))
                verts.append(tuple(c / length for c in m))
                cache[key] = len(verts) - 1
            return cache[key]

        for a, b, c in tris:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            new += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        tris = new

    pos = []
    for v in verts:
        r = 0.5 * (0.75 + 0.5 * noise3((v[0] * 1.6, v[1] * 1.6, v[2] * 1.6), seed)
                   + 0.12 * noise3((v[0] * 5, v[1] * 5, v[2] * 5), seed + 9))
        pos.append((v[0] * r * 1.3, v[1] * r * 0.8, v[2] * r))
    # Normais suaves
    nrm = [[0.0, 0.0, 0.0] for _ in pos]
    for a, b, c in tris:
        e1 = [pos[b][k] - pos[a][k] for k in range(3)]
        e2 = [pos[c][k] - pos[a][k] for k in range(3)]
        n = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        for i in (a, b, c):
            for k in range(3):
                nrm[i][k] += n[k]
    nrm = [tuple(c / (math.sqrt(sum(x * x for x in n)) or 1) for c in n) for n in nrm]
    uv = [(0.5 + math.atan2(v[2], v[0]) / (2 * math.pi), 0.5 - math.asin(max(-1, min(1, v[1]))) / math.pi)
          for v in verts]
    idx = [i for t3 in tris for i in t3]
    return pos, nrm, uv, idx


# ---------------------------------------------------------------- GLB
def write_glb(path, pos, nrm, uv, idx, material, images=()):
    blob = bytearray()
    views, accessors = [], []

    def add_view(data, target=None):
        while len(blob) % 4:
            blob.append(0)
        view = {"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)}
        if target:
            view["target"] = target
        blob.extend(data)
        views.append(view)
        return len(views) - 1

    def add_accessor(values, kind, comp=5126, target=34962):
        flat = [c for v in values for c in (v if isinstance(v, tuple) else (v,))]
        fmt = "<%d%s" % (len(flat), "f" if comp == 5126 else "I")
        view = add_view(struct.pack(fmt, *flat), target)
        acc = {"bufferView": view, "componentType": comp, "count": len(values), "type": kind}
        if kind == "VEC3" and comp == 5126:
            acc["min"] = [min(v[k] for v in values) for k in range(3)]
            acc["max"] = [max(v[k] for v in values) for k in range(3)]
        accessors.append(acc)
        return len(accessors) - 1

    attributes = {"POSITION": add_accessor(pos, "VEC3"), "NORMAL": add_accessor(nrm, "VEC3"),
                  "TEXCOORD_0": add_accessor(uv, "VEC2")}
    indices = add_accessor(idx, "SCALAR", comp=5125, target=34963)

    gltf_images, textures = [], []
    for png_bytes in images:
        gltf_images.append({"bufferView": add_view(png_bytes), "mimeType": "image/png"})
        textures.append({"source": len(gltf_images) - 1})

    gltf = {
        "asset": {"version": "2.0", "generator": "IziEngine tools/gerar_modelos_exemplo.py"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": path.stem}],
        "meshes": [{"primitives": [{"attributes": attributes, "indices": indices, "material": 0}]}],
        "materials": [material],
        "accessors": accessors, "bufferViews": views,
        "buffers": [{"byteLength": len(blob)}],
    }
    if gltf_images:
        gltf["images"] = gltf_images
        gltf["textures"] = textures
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    while len(blob) % 4:
        blob.append(0)
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
        f.write(struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))
    print(f"{path}: {len(pos)} vértices, {len(idx) // 3} triângulos")


# ---------------------------------------------------------------- boneco animado
def capsule(cx, cz, y0, y1, r, scale=(1.0, 1.0, 1.0), seg=16, rings=5):
    """Cápsula vertical (de y0 a y1, raio r), com escala opcional. Devolve pos, nrm, uv, idx."""
    pos, nrm, uv, idx = [], [], [], []
    rows = []
    for half, cy in ((0, y1), (1, y0)):
        for i in range(rings + 1):
            theta = (half + i / rings) * math.pi / 2
            rows.append((theta, cy))
    for ri, (theta, cy) in enumerate(rows):
        for j in range(seg + 1):
            phi = j / seg * 2 * math.pi
            n = (math.sin(theta) * math.cos(phi), math.cos(theta), math.sin(theta) * math.sin(phi))
            p = (cx + r * n[0] * scale[0], cy + r * n[1] * scale[1], cz + r * n[2] * scale[2])
            sn = (n[0] / scale[0], n[1] / scale[1], n[2] / scale[2])
            length = math.sqrt(sum(c * c for c in sn)) or 1.0
            pos.append(p)
            nrm.append(tuple(c / length for c in sn))
            uv.append((j / seg, ri / (len(rows) - 1)))
    width = seg + 1
    for ri in range(len(rows) - 1):
        for j in range(seg):
            a, b = ri * width + j, ri * width + j + 1
            c, d = a + width, b + width
            for tri in ((a, b, c), (b, d, c)):
                # Garante a frente para fora (sentido anti-horário visto de fora).
                p0, p1, p2 = (pos[k] for k in tri)
                e1 = [p1[k] - p0[k] for k in range(3)]
                e2 = [p2[k] - p0[k] for k in range(3)]
                cr = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                      e1[0] * e2[1] - e1[1] * e2[0])
                avg = [sum(nrm[k][m] for k in tri) for m in range(3)]
                if sum(cr[m] * avg[m] for m in range(3)) < 0:
                    tri = (tri[0], tri[2], tri[1])
                idx += tri
    return pos, nrm, uv, idx


# Juntas: nome, pai, posição no mundo (pose de ligação, de pé, olhando para +Z).
JOINTS = [
    ("quadril", -1, (0.0, 0.95, 0.0)),
    ("coluna", 0, (0.0, 1.10, 0.0)),
    ("cabeca", 1, (0.0, 1.52, 0.0)),
    ("braco.L", 1, (0.24, 1.45, 0.0)),
    ("antebraco.L", 3, (0.24, 1.17, 0.0)),
    ("braco.R", 1, (-0.24, 1.45, 0.0)),
    ("antebraco.R", 5, (-0.24, 1.17, 0.0)),
    ("coxa.L", 0, (0.11, 0.92, 0.0)),
    ("canela.L", 7, (0.11, 0.50, 0.0)),
    ("coxa.R", 0, (-0.11, 0.92, 0.0)),
    ("canela.R", 9, (-0.11, 0.50, 0.0)),
]

# Partes rígidas: (junta, material, cápsula). Material 0 = roupa, 1 = pele.
PARTS = [
    (0, 0, dict(cx=0, cz=0, y0=0.92, y1=1.0, r=0.15, scale=(1.15, 1, 0.8))),
    (1, 0, dict(cx=0, cz=0, y0=1.12, y1=1.36, r=0.17, scale=(1.2, 1, 0.75))),
    (2, 1, dict(cx=0, cz=0.01, y0=1.62, y1=1.68, r=0.12)),
    (2, 1, dict(cx=0, cz=0, y0=1.48, y1=1.56, r=0.05)),  # pescoço
    (3, 0, dict(cx=0.24, cz=0, y0=1.20, y1=1.42, r=0.055)),
    (4, 1, dict(cx=0.24, cz=0, y0=0.92, y1=1.14, r=0.045)),
    (5, 0, dict(cx=-0.24, cz=0, y0=1.20, y1=1.42, r=0.055)),
    (6, 1, dict(cx=-0.24, cz=0, y0=0.92, y1=1.14, r=0.045)),
    (7, 0, dict(cx=0.11, cz=0, y0=0.55, y1=0.88, r=0.075)),
    (8, 0, dict(cx=0.11, cz=0, y0=0.10, y1=0.46, r=0.06)),
    (8, 1, dict(cx=0.11, cz=0.05, y0=0.05, y1=0.05, r=0.06, scale=(1.0, 0.7, 2.0))),  # pé
    (9, 0, dict(cx=-0.11, cz=0, y0=0.55, y1=0.88, r=0.075)),
    (10, 0, dict(cx=-0.11, cz=0, y0=0.10, y1=0.46, r=0.06)),
    (10, 1, dict(cx=-0.11, cz=0.05, y0=0.05, y1=0.05, r=0.06, scale=(1.0, 0.7, 2.0))),
]


def quat(axis, degrees):
    half = math.radians(degrees) / 2
    s = math.sin(half)
    return (axis[0] * s, axis[1] * s, axis[2] * s, math.cos(half))


def quat_mul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


X, Z = (1, 0, 0), (0, 0, 1)


def character_animations():
    """Clipes: {nome: (duração, {junta: {"rotation": [(t, q)], "translation": [(t, v)]}})}."""
    def sampled(duration, keys, fn):
        tracks = {}
        for k in range(keys + 1):
            t = duration * k / keys
            for joint, path, value in fn(t / duration * 2 * math.pi):
                tracks.setdefault(joint, {}).setdefault(path, []).append((t, value))
        return duration, tracks

    rest = {name: pos for name, _, pos in JOINTS}

    def local_rest(i):
        name, parent, p = JOINTS[i]
        if parent < 0:
            return p
        pp = JOINTS[parent][2]
        return tuple(p[k] - pp[k] for k in range(3))

    def idle(a):
        breathe = math.sin(a)
        hips = local_rest(0)
        yield 0, "translation", (hips[0], hips[1] - 0.008 + 0.008 * breathe, hips[2])
        yield 1, "rotation", quat(X, 1.5 + 1.5 * breathe)
        yield 2, "rotation", quat(X, -1.0 * breathe)
        yield 3, "rotation", quat(Z, 4 + 1.5 * breathe)
        yield 5, "rotation", quat(Z, -4 - 1.5 * breathe)
        yield 4, "rotation", quat(X, -8)
        yield 6, "rotation", quat(X, -8)

    def run(a):
        s = math.sin(a)
        hips = local_rest(0)
        yield 0, "translation", (hips[0], hips[1] - 0.04 + 0.04 * abs(math.cos(a)), hips[2])
        yield 1, "rotation", quat_mul(quat(X, 12), quat((0, 1, 0), 8 * s))
        yield 2, "rotation", quat(X, -6)
        yield 7, "rotation", quat(X, -40 * s)
        yield 9, "rotation", quat(X, 40 * s)
        yield 8, "rotation", quat(X, 25 + 45 * max(0.0, math.sin(a + 1.6)))
        yield 10, "rotation", quat(X, 25 + 45 * max(0.0, math.sin(a + 1.6 + math.pi)))
        yield 3, "rotation", quat(X, 45 * s)
        yield 5, "rotation", quat(X, -45 * s)
        yield 4, "rotation", quat(X, -70)
        yield 6, "rotation", quat(X, -70)

    def jump(a):
        tuck = min(1.0, a / (2 * math.pi) * 1.5)  # chega na pose e segura
        yield 7, "rotation", quat(X, -55 * tuck)
        yield 9, "rotation", quat(X, -35 * tuck)
        yield 8, "rotation", quat(X, 80 * tuck)
        yield 10, "rotation", quat(X, 60 * tuck)
        yield 3, "rotation", quat(X, -140 * tuck)
        yield 5, "rotation", quat(X, -120 * tuck)
        yield 4, "rotation", quat(X, -20 * tuck)
        yield 6, "rotation", quat(X, -20 * tuck)
        yield 1, "rotation", quat(X, 6 * tuck)

    def fall(a):
        s = math.sin(a)
        yield 3, "rotation", quat(Z, 110 + 10 * s)
        yield 5, "rotation", quat(Z, -110 - 10 * s)
        yield 4, "rotation", quat(Z, 15)
        yield 6, "rotation", quat(Z, -15)
        yield 7, "rotation", quat(X, -25 + 10 * s)
        yield 9, "rotation", quat(X, -10 - 10 * s)
        yield 8, "rotation", quat(X, 35)
        yield 10, "rotation", quat(X, 30)
        yield 1, "rotation", quat(X, -5)

    return {
        "idle": sampled(2.4, 12, idle),
        "run": sampled(0.7, 14, run),
        "jump": sampled(0.4, 8, jump),
        "fall": sampled(0.8, 10, fall),
    }


def write_character_glb(path):
    blob = bytearray()
    views, accessors = [], []

    def add_view(data, target=None):
        while len(blob) % 4:
            blob.append(0)
        view = {"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)}
        if target:
            view["target"] = target
        blob.extend(data)
        views.append(view)
        return len(views) - 1

    def add_accessor(values, kind, comp=5126, target=None, minmax=False):
        flat = [c for v in values for c in (v if isinstance(v, tuple) else (v,))]
        code = {5126: "f", 5125: "I", 5123: "H"}[comp]
        view = add_view(struct.pack("<%d%s" % (len(flat), code), *flat), target)
        acc = {"bufferView": view, "componentType": comp, "count": len(values), "type": kind}
        if minmax:
            n = len(values[0]) if isinstance(values[0], tuple) else 1
            acc["min"] = [min((v if n > 1 else (v,))[k] for v in values) for k in range(n)]
            acc["max"] = [max((v if n > 1 else (v,))[k] for v in values) for k in range(n)]
        accessors.append(acc)
        return len(accessors) - 1

    # Uma primitiva por material, juntando as cápsulas de cada um.
    primitives = []
    for material in (0, 1):
        pos, nrm, uv, idx, jnt, wgt = [], [], [], [], [], []
        for joint, mat, args in PARTS:
            if mat != material:
                continue
            p, n, u, i = capsule(**args)
            base = len(pos)
            pos += p
            nrm += n
            uv += u
            idx += [base + k for k in i]
            jnt += [(joint, 0, 0, 0)] * len(p)
            wgt += [(1.0, 0.0, 0.0, 0.0)] * len(p)
        primitives.append({
            "attributes": {
                "POSITION": add_accessor(pos, "VEC3", target=34962, minmax=True),
                "NORMAL": add_accessor(nrm, "VEC3", target=34962),
                "TEXCOORD_0": add_accessor(uv, "VEC2", target=34962),
                "JOINTS_0": add_accessor(jnt, "VEC4", comp=5123, target=34962),
                "WEIGHTS_0": add_accessor(wgt, "VEC4", target=34962),
            },
            "indices": add_accessor(idx, "SCALAR", comp=5125, target=34963),
            "material": material,
        })

    # Nós: 0 = raiz "boneco" (malha + skin), 1.. = juntas.
    nodes = [{"name": "boneco", "mesh": 0, "skin": 0, "children": [1]}]
    for i, (name, parent, p) in enumerate(JOINTS):
        if parent < 0:
            local = p
        else:
            pp = JOINTS[parent][2]
            local = tuple(p[k] - pp[k] for k in range(3))
        nodes.append({"name": name, "translation": list(local), "children": []})
    for i, (_, parent, _) in enumerate(JOINTS):
        if parent >= 0:
            nodes[parent + 1]["children"].append(i + 1)
    for node in nodes:
        if not node.get("children"):
            node.pop("children", None)

    inverse_bind = []
    for _, _, p in JOINTS:
        inverse_bind.append((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p[0], -p[1], -p[2], 1))
    skin = {"joints": list(range(1, len(JOINTS) + 1)), "skeleton": 1,
            "inverseBindMatrices": add_accessor(inverse_bind, "MAT4")}

    animations = []
    for name, (duration, tracks) in character_animations().items():
        samplers, channels = [], []
        for joint, paths in tracks.items():
            for target_path, keys in paths.items():
                times = [round(t, 5) for t, _ in keys]
                values = [tuple(v) for _, v in keys]
                samplers.append({
                    "input": add_accessor(times, "SCALAR", minmax=True),
                    "output": add_accessor(values, "VEC4" if target_path == "rotation" else "VEC3"),
                    "interpolation": "LINEAR",
                })
                channels.append({"sampler": len(samplers) - 1,
                                 "target": {"node": joint + 1, "path": target_path}})
        animations.append({"name": name, "samplers": samplers, "channels": channels})

    gltf = {
        "asset": {"version": "2.0", "generator": "IziEngine tools/gerar_modelos_exemplo.py"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": nodes,
        "meshes": [{"name": "boneco", "primitives": primitives}],
        "skins": [skin],
        "animations": animations,
        "materials": [
            {"name": "Roupa", "pbrMetallicRoughness": {"baseColorFactor": [0.12, 0.2, 0.32, 1.0],
                                                      "metallicFactor": 0.0, "roughnessFactor": 0.65}},
            {"name": "Pele", "pbrMetallicRoughness": {"baseColorFactor": [0.78, 0.56, 0.42, 1.0],
                                                     "metallicFactor": 0.0, "roughnessFactor": 0.5}},
        ],
        "accessors": accessors, "bufferViews": views,
        "buffers": [{"byteLength": len(blob)}],
    }
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    while len(blob) % 4:
        blob.append(0)
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
        f.write(struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))
    print(f"{path}: {len(JOINTS)} juntas, {len(animations)} animações")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    color, normal = crate_textures()
    write_glb(OUT / "caixote.glb", *cube_mesh(), {
        "name": "Madeira",
        "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0,
                                 "roughnessFactor": 0.75},
        "normalTexture": {"index": 1},
    }, images=(color, normal))
    write_glb(OUT / "pedra.glb", *rock_mesh(), {
        "name": "Pedra",
        "pbrMetallicRoughness": {"baseColorFactor": [0.36, 0.34, 0.31, 1.0], "metallicFactor": 0.0,
                                 "roughnessFactor": 0.9},
    })
    write_character_glb(OUT / "boneco.glb")


if __name__ == "__main__":
    random.seed(1)
    main()
