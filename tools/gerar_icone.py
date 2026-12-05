#!/usr/bin/env python3
"""Gera o ícone da IziEngine (cmake/windows/iziengine.ico e docs/img/icone.png).

O desenho fala da engine: camadas de profundidade vistas de lado (parallax), o plano de
jogo em laranja e o sol. Só formas geométricas, para ficar nítido em 16 px.

Uso: python3 tools/gerar_icone.py   (precisa do Pillow)
"""
from pathlib import Path

from PIL import Image, ImageDraw

RAIZ = Path(__file__).resolve().parent.parent
S = 1024  # desenha grande e reduz: bordas suaves em todos os tamanhos

LARANJA = (250, 143, 56)
FUNDO_CIMA = (38, 43, 54)
FUNDO_BAIXO = (17, 19, 24)


def mascara_arredondada(tamanho, raio):
    m = Image.new("L", (tamanho, tamanho), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, tamanho - 1, tamanho - 1), raio, fill=255)
    return m


def desenhar():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))

    # Fundo: gradiente vertical escuro, cantos arredondados.
    fundo = Image.new("RGBA", (S, S))
    d = ImageDraw.Draw(fundo)
    for y in range(S):
        t = y / (S - 1)
        cor = tuple(round(a + (b - a) * t) for a, b in zip(FUNDO_CIMA, FUNDO_BAIXO))
        d.line((0, y, S, y), fill=cor + (255,))
    img.paste(fundo, (0, 0), mascara_arredondada(S, 220))

    cena = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(cena)
    # Sol atrás de tudo.
    d.ellipse((560, 170, 840, 450), fill=LARANJA + (255,))
    # Camadas de profundidade: mais longe = mais clara e mais baixa no contraste.
    d.polygon([(0, 640), (150, 520), (300, 600), (470, 470), (640, 590), (820, 500), (1024, 610),
               (1024, 1024), (0, 1024)], fill=(92, 102, 122, 255))
    d.polygon([(0, 720), (210, 640), (420, 700), (600, 620), (810, 690), (1024, 650),
               (1024, 1024), (0, 1024)], fill=(58, 65, 80, 255))
    # Plano de jogo: faixa laranja, onde a ação acontece.
    d.rectangle((0, 760, S, 800), fill=LARANJA + (255,))
    d.rectangle((0, 800, S, S), fill=(24, 27, 33, 255))
    img.paste(cena, (0, 0), Image.composite(cena, Image.new("RGBA", (S, S)), mascara_arredondada(S, 220)).split()[3])
    return img


def main():
    grande = desenhar()
    tamanhos = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    ico = RAIZ / "cmake" / "windows" / "iziengine.ico"
    grande.resize((256, 256), Image.LANCZOS).save(ico, sizes=[(t, t) for t in tamanhos])
    png = RAIZ / "docs" / "img" / "icone.png"
    grande.resize((256, 256), Image.LANCZOS).save(png)
    print(f"Gravado: {ico.relative_to(RAIZ)} e {png.relative_to(RAIZ)}")


if __name__ == "__main__":
    main()
