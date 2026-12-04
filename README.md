# IziEngine

Engine do estúdio para jogos **3D realistas com câmera lateral (2.5D)** no PC/Linux.

![Editor da IziEngine](docs/img/editor.png)

O mundo é 3D de verdade: luz, profundidade, neblina e parallax real. A jogabilidade
acontece num **plano de jogo** (z = 0), visto de lado. Os cenários se organizam em
camadas de profundidade: primeiro plano, plano de jogo, fundo e horizonte.

## O que já existe

| Parte | Conteúdo |
|---|---|
| **Núcleo** (`izi::core`) | Log com sinks, UUID, cena com ECS (EnTT), componentes, sistemas de personagem e câmera, salvar e carregar cenas (`.izscene`, JSON). Não depende de janela nem de GPU e é testado sem tela. |
| **Engine** (`izi::engine`) | Aplicação com camadas, laço com passo fixo de 60 Hz e interpolação, janela (SDL3), entrada, renderizador Vulkan (SDL3 GPU) com sol, luz ambiente de céu/chão, neblina e tonemapping ACES. |
| **Editor** (`iziengine-editor`) | Interface em português com tema escuro. Viewport 3D com gizmos, hierarquia, inspetor, ambiente e console. Tem desfazer/refazer, testar a fase dentro do editor (F5) e salvar/abrir cenas. |
| **Player** (`iziengine-player`) | Roda uma cena `.izscene` como jogo. |
| **Testes** (`izi_tests`) | Testes do núcleo: UUID, cena, serialização, física do personagem, câmera. |

![Testando a fase dentro do editor](docs/img/editor-play.png)

## Compilar

Requisitos (Ubuntu 24.04 ou equivalente):

```bash
sudo apt install build-essential cmake ninja-build git glslang-tools \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev \
    libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols \
    libegl-dev libgl-dev libvulkan-dev libdbus-1-dev libudev-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev
```

Você precisa de um driver Vulkan (Mesa, NVIDIA ou AMD). As outras dependências
(SDL3, GLM, EnTT, nlohmann/json, Dear ImGui, ImGuizmo, doctest) são baixadas pelo CMake
em versões fixas.

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release            # testes do núcleo

./build/release/bin/iziengine-editor
./build/release/bin/iziengine-player minha_fase.izscene
```

Opções do CMake: `IZI_BUILD_EDITOR`, `IZI_BUILD_PLAYER`, `IZI_BUILD_TESTS` (todas ligadas)
e `IZI_WARNINGS_AS_ERRORS` (desligada; o CI liga).

## Usando o editor

| Ação | Como |
|---|---|
| Selecionar | Clique na cena ou na hierarquia |
| Girar a vista | Botão direito + arrastar |
| Mover a vista | Botão do meio, ou Shift + botão direito |
| Zoom | Roda do mouse |
| Focar no selecionado | **F** ou clique duplo na hierarquia |
| Ferramentas | **Q** selecionar, **W** mover, **E** girar, **R** escalar |
| Encaixe na grade | Segure **Ctrl** enquanto arrasta o gizmo |
| Criar entidade | **+ Criar** na barra, ou botão direito na hierarquia |
| Duplicar / excluir | **Ctrl+D** / **Del** |
| Desfazer / refazer | **Ctrl+Z** / **Ctrl+Y** |
| Nova / abrir / salvar | **Ctrl+N** / **Ctrl+O** / **Ctrl+S** (Ctrl+Shift+S: salvar como) |
| Jogar / pausar / avançar quadro | **F5** / **F6** / **F7** |

No modo de jogo: **A/D** ou setas para andar e **Espaço** (ou W, seta para cima) para pular. O que você
mudar enquanto joga é descartado ao parar, como em outras engines.

Com a trava de plano ligada (ícone laranja na barra da cena), objetos do plano de jogo
só se movem em X/Y e só giram em Z, para nunca saírem da linha de jogo.

O layout das janelas fica salvo em `~/.local/share/IziEngine/Editor/`. Para voltar ao
layout padrão, use **Janela → Restaurar layout padrão**.

## Estrutura

```
engine/   núcleo e runtime (include/izi/..., src/..., shaders/)
editor/   iziengine-editor (interface, painéis, desfazer)
player/   iziengine-player
tests/    testes do núcleo (doctest)
cmake/    dependências, avisos, compilação de shaders
docs/     arquitetura e convenções
```

A arquitetura, as convenções e o passo a passo para estender a engine estão em
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
