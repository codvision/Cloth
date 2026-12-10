#!/usr/bin/env python3
"""Gera o céu de exemplo da demo (exemplos/demo/texturas/ceu_entardecer.hdr).

    python3 tools/gerar_ceu_exemplo.py [largura]

Panorama equirretangular HDR (2:1) de um entardecer: gradiente do zênite ao horizonte,
nuvens iluminadas pelo sol, o disco do sol bem forte e um campo escuro embaixo. Segue a
convenção da engine: centro da imagem para +Y (para dentro da cena), direita para +X,
topo para +Z. O sol fica no azimute 40° e a 22° de altura (combina com Direção 40° no
painel Ambiente).

Grava em Radiance .hdr com compressão por linha (RLE), que o stb_image lê. Precisa de
numpy. Semente fixa: rodar de novo gera o mesmo arquivo.
"""
import os
import sys

try:
    import numpy as np
except ImportError:
    sys.exit("Precisa de numpy: pip install numpy")

W = int(sys.argv[1]) if len(sys.argv) > 1 else 2048
H = W // 2
out = os.path.join(os.path.dirname(__file__), "..", "exemplos", "demo", "texturas", "ceu_entardecer.hdr")
u = (np.arange(W) + 0.5) / W
v = (np.arange(H) + 0.5) / H
U, V = np.meshgrid(u, v)
phi = (U - 0.5) * 2 * np.pi            # atan2(x, y)
theta = V * np.pi                       # 0 = zênite
x = np.sin(theta) * np.sin(phi); y = np.sin(theta) * np.cos(phi); z = np.cos(theta)
# sol: azimute 40°, elevação 22° (mesma convenção do Environment: towardSun)
az, el = np.radians(40), np.radians(22)
sun = np.array([np.cos(el) * np.sin(az), -np.cos(el) * np.cos(az), np.sin(el)])
cosSun = np.clip(x * sun[0] + y * sun[1] + z * sun[2], -1, 1)
up = np.clip(z, 0, 1)
zen = np.array([0.10, 0.22, 0.55]); hor = np.array([1.05, 0.72, 0.48])
t = up[..., None] ** 0.45
sky = hor * (1 - t) + zen * t
s = np.clip(cosSun, 0, 1)[..., None]
sky = sky + np.array([1.6, 0.9, 0.45]) * (0.25 * s ** 6 + 0.9 * s ** 64)
# nuvens: ruído de valor em várias oitavas, em faixa acima do horizonte
rng = np.random.default_rng(7)
def noise(freq):
    g = rng.random((freq + 1, 2 * freq + 1))
    fy = V * freq; fx = U * 2 * freq
    x0 = np.floor(fx).astype(int); y0 = np.floor(fy).astype(int)
    tx = fx - x0; ty = fy - y0
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty)
    x1 = (x0 + 1) % (2 * freq); x0 = x0 % (2 * freq)
    a = g[y0, x0] * (1 - tx) + g[y0, x1] * tx
    b = g[y0 + 1, x0] * (1 - tx) + g[y0 + 1, x1] * tx
    return a * (1 - ty) + b * ty
n = sum(noise(f) * w for f, w in [(4, 0.5), (8, 0.25), (16, 0.15), (32, 0.07), (64, 0.03)])
band = np.clip((z - 0.03) / 0.12, 0, 1) * np.clip((0.75 - z) / 0.4, 0, 1)
cover = np.clip((n - 0.48) * 4.0, 0, 1) * band
cloudLit = np.array([1.5, 1.05, 0.8]) * (0.6 + 1.6 * s ** 8) + np.array([0.15, 0.12, 0.14])
sky = sky * (1 - cover[..., None]) + cloudLit * cover[..., None]
# disco do sol (bem forte: a engine limita no cálculo da luz)
disk = (cosSun > np.cos(np.radians(0.6))).astype(float)
sky = sky + np.array([3000.0, 2300.0, 1600.0]) * disk[..., None]
# chão: campo escuro, um pouco mais claro perto do horizonte
down = np.clip(-z, 0, 1)[..., None]
ground = np.array([0.09, 0.08, 0.055]) * (1 - down * 0.5) + np.array([0.3, 0.2, 0.12]) * np.exp(-down * 25)
img = np.where((z < 0)[..., None], ground, sky).astype(np.float32)

def rgbe(img):
    m = img.max(axis=2)
    out = np.zeros(img.shape[:2] + (4,), np.uint8)
    ok = m > 1e-32
    e = np.zeros_like(m, dtype=np.int32); f = np.zeros_like(m)
    f[ok], e[ok] = np.frexp(m[ok])
    scale = np.zeros_like(m); scale[ok] = f[ok] * 256.0 / m[ok]
    for c in range(3):
        out[..., c] = np.clip(img[..., c] * scale, 0, 255).astype(np.uint8)
    out[..., 3] = np.where(ok, e + 128, 0).astype(np.uint8)
    return out

def rle(channel):
    res = bytearray(); i = 0; n = len(channel)
    while i < n:
        run = 1
        while i + run < n and run < 127 and channel[i + run] == channel[i]:
            run += 1
        if run > 2:
            res += bytes([128 + run, channel[i]]); i += run; continue
        j = i; lit = []
        while j < n and len(lit) < 128:
            if j + 2 < n and channel[j] == channel[j + 1] == channel[j + 2]:
                break
            lit.append(channel[j]); j += 1
        res += bytes([len(lit)]) + bytes(lit); i = j
    return res

data = rgbe(img)
with open(out, 'wb') as fh:
    fh.write(b"#?RADIANCE\n# IziEngine: ceu de exemplo gerado (dominio publico)\nFORMAT=32-bit_rle_rgbe\n\n")
    fh.write(f"-Y {H} +X {W}\n".encode())
    for row in data:
        fh.write(bytes([2, 2, W >> 8, W & 255]))
        for c in range(4):
            fh.write(rle(row[:, c].tolist()))
print(f"{os.path.normpath(out)}: {W}x{H}, {os.path.getsize(out) // 1024} KB")
