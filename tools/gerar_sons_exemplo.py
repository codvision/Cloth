#!/usr/bin/env python3
"""Gera os sons de exemplo (exemplos/demo/sons) sem dependências externas.

    python3 tools/gerar_sons_exemplo.py

- vento.wav:   ambiente em laço (ruído filtrado com rajadas), sem emenda audível
- zumbido.wav: zumbido elétrico das lâmpadas, em laço
- pulo.wav, pouso.wav, passo.wav: sons do personagem
- moeda.wav: pegar uma moeda (dois tons agudos)

Tudo é sintetizado com uma semente fixa: rodar de novo gera os mesmos arquivos.
"""
import math
import random
import struct
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "exemplos" / "demo" / "sons"
RATE = 22050


def write_wav(name, samples):
    peak = max(1e-9, max(abs(s) for s in samples))
    scale = min(1.0, 0.89 / peak)  # normaliza sem estourar (cerca de -1 dB)
    data = b"".join(struct.pack("<h", int(round(max(-1.0, min(1.0, s * scale)) * 32767))) for s in samples)
    header = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
    header += b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16)
    header += b"data" + struct.pack("<I", len(data))
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / name).write_bytes(header + data)
    print(f"{name}: {len(samples) / RATE:.2f} s, {len(header) + len(data)} bytes")


def lowpass(samples, cutoff):
    """Filtro de um polo; cutoff em Hz (pode ser uma função do índice)."""
    out = []
    y = 0.0
    for i, x in enumerate(samples):
        c = cutoff(i) if callable(cutoff) else cutoff
        a = 1.0 - math.exp(-2.0 * math.pi * c / RATE)
        y += a * (x - y)
        out.append(y)
    return out


def loop_crossfade(samples, fade):
    """Funde o fim no começo: o laço não tem emenda."""
    body = samples[:-fade]
    tail = samples[-fade:]
    for i in range(fade):
        t = i / fade
        body[i] = body[i] * t + tail[i] * (1.0 - t)
    return body


def wind(rng):
    seconds = 8.0
    n = int(seconds * RATE)
    fade = int(1.5 * RATE)
    noise = [rng.uniform(-1, 1) for _ in range(n + fade)]
    # Rajadas: soma de senoides lentas com períodos que fecham no laço.
    def gust(i):
        t = (i % n) / RATE
        return 0.55 + 0.25 * math.sin(2 * math.pi * t / seconds) + 0.2 * math.sin(2 * math.pi * 3 * t / seconds + 1.3)
    low = lowpass(noise, lambda i: 250 + 650 * gust(i))
    low = lowpass(low, 900)
    body = [s * (0.4 + 0.6 * gust(i)) for i, s in enumerate(low)]
    return loop_crossfade(body, fade)


def hum(rng):
    seconds = 2.0  # 100 Hz * 2 s = 200 ciclos: o laço fecha certinho
    n = int(seconds * RATE)
    out = []
    for i in range(n):
        t = i / RATE
        s = (0.6 * math.sin(2 * math.pi * 100 * t) + 0.25 * math.sin(2 * math.pi * 200 * t + 0.4)
             + 0.12 * math.sin(2 * math.pi * 300 * t + 1.1) + 0.05 * math.sin(2 * math.pi * 500 * t))
        flicker = 1.0 + 0.08 * math.sin(2 * math.pi * 1.5 * t)  # 1,5 Hz * 2 s = 3 ciclos
        out.append(s * flicker + rng.uniform(-0.02, 0.02))
    return out


def envelope(n, attack, decay):
    a = max(1, int(attack * RATE))
    return [min(1.0, i / a) * math.exp(-max(0, i - a) / (decay * RATE)) for i in range(n)]


def jump(rng):
    n = int(0.28 * RATE)
    noise = [rng.uniform(-1, 1) for _ in range(n)]
    swoosh = lowpass(noise, lambda i: 600 + 3500 * i / n)
    env = envelope(n, 0.02, 0.09)
    phase = 0.0
    out = []
    for i in range(n):
        f = 180 + 260 * i / n  # sobe: impulso para cima
        phase += 2 * math.pi * f / RATE
        out.append((swoosh[i] * 0.8 + 0.25 * math.sin(phase)) * env[i])
    return out


def land(rng):
    n = int(0.35 * RATE)
    noise = lowpass([rng.uniform(-1, 1) for _ in range(n)], 1200)
    phase = 0.0
    out = []
    for i in range(n):
        t = i / RATE
        f = 40 + 45 * math.exp(-t / 0.05)  # baque grave que desce
        phase += 2 * math.pi * f / RATE
        body = math.sin(phase) * math.exp(-t / 0.09)
        grit = noise[i] * math.exp(-t / 0.03) * 0.9
        out.append(body + grit)
    return out


def step(rng):
    n = int(0.14 * RATE)
    noise = lowpass(lowpass([rng.uniform(-1, 1) for _ in range(n)], 1800), 2500)
    out = []
    for i in range(n):
        t = i / RATE
        thump = math.sin(2 * math.pi * 75 * t) * math.exp(-t / 0.025) * 0.6
        out.append(noise[i] * math.exp(-t / 0.035) * 1.4 + thump)
    return out


def coin(rng):
    n = int(0.32 * RATE)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / RATE
        f = 988 if t < 0.07 else 1319  # si -> mi: o "plim" clássico
        phase += 2 * math.pi * f / RATE
        env = math.exp(-max(0.0, t - 0.07) / 0.09) if t >= 0.07 else 1.0
        tone = math.sin(phase) + 0.3 * math.sin(2 * phase)
        out.append(tone * env * min(1.0, i / 40) + rng.uniform(-0.003, 0.003))
    return out


def main():
    rng = random.Random(20251204)
    write_wav("vento.wav", wind(rng))
    write_wav("zumbido.wav", hum(rng))
    write_wav("pulo.wav", jump(rng))
    write_wav("pouso.wav", land(rng))
    write_wav("passo.wav", step(rng))
    write_wav("moeda.wav", coin(rng))


if __name__ == "__main__":
    main()
