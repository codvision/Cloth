# Cloth (codinome)

Engine 3D focada em jogos **realistas com câmera lateral** (2.5D): a jogabilidade acontece
num plano 2D, enquanto o mundo, a iluminação e a atmosfera são totalmente 3D.

> "Cloth" é só um codinome provisório até o nome oficial ser definido.

![Sandbox](docs/img/sandbox.png)

## Plataforma alvo

PC: **Linux** (primário) e Windows. Renderização via API de GPU do SDL3, que usa
**Vulkan** no Linux e Direct3D 12 / Vulkan no Windows.

## Stack

| Área | Escolha |
|---|---|
| Linguagem | C++20 |
| Build | CMake + Ninja (com presets) |
| Janela, input, GPU | SDL3 (baixado automaticamente) |
| Matemática | GLM (baixado automaticamente) |
| Shaders | GLSL → SPIR-V em tempo de build |

## Compilando no Linux

Dependências do sistema (Ubuntu/Debian):

```bash
sudo apt install build-essential cmake ninja-build git glslang-tools \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev \
    libxtst-dev libwayland-dev libxkbcommon-dev libegl-dev libvulkan1 \
    libpulse-dev libasound2-dev libudev-dev libdbus-1-dev
```

Build e execução:

```bash
cmake --preset debug
cmake --build --preset debug
./build/debug/bin/sandbox
```

Use `release` no lugar de `debug` para build otimizado. Em Debug, a camada de
validação do Vulkan é ativada se estiver instalada (`vulkan-validationlayers`).

### Controles do sandbox

| Tecla | Ação |
|---|---|
| A / D ou ← / → | andar |
| Espaço / W / ↑ | pular (segurar = pulo mais alto) |
| R | reiniciar |
| Esc | sair |

## Estrutura

```
engine/          biblioteca da engine (cloth::engine)
  include/cloth/   API pública
    core/            loop do jogo, input, log
    platform/        janela
    render/          renderer, malhas, câmera
    scene/           câmera lateral
    world/           plano de jogo e camadas de profundidade
  src/             implementação
  shaders/         GLSL (compilados para build/*/bin/shaders)
sandbox/         jogo de teste da engine
cmake/           dependências e compilação de shaders
docs/            arquitetura e roadmap
```

Veja [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) para as decisões de design e o roadmap.
