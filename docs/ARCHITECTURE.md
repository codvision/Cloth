# Arquitetura da IziEngine

## Ideia central

Jogos de câmera lateral têm restrições que uma engine genérica não aproveita.
A IziEngine é construída em cima delas:

| Restrição do gênero | Como a engine aproveita |
|---|---|
| A câmera olha quase sempre na mesma direção (−Z) | Sombras ajustadas à área visível, oclusão simples |
| A profundidade da cena é limitada e conhecida | Mais orçamento de GPU por pixel: materiais, volumetria, GI |
| O nível é uma linha ao longo de X | Streaming por segmentos em um eixo só |
| A jogabilidade é 2D | Colisão restrita ao plano; o cenário 3D é decorativo |
| A cena é montada em camadas | Regras por camada: colisão, névoa, profundidade de campo |

## Módulos e dependências

```
          iziengine-editor      iziengine-player       izi_tests
             │      │                  │                   │
             │   izi_imgui             │                   │
             ▼                         ▼                   │
          ┌──────────── izi::engine ─────────┐             │
          │  app/  platform/  render/        │  SDL3       │
          └───────────────┬──────────────────┘             │
                          ▼                                ▼
          ┌──────────── izi::core ───────────────────────────┐
          │  core/  world/  geometry/  scene/  scene/systems │  GLM, EnTT, JSON
          └──────────────────────────────────────────────────┘
```

A regra mais importante: **`izi::core` não conhece janela, GPU nem editor.** Lá ficam a
cena, os componentes, as regras do jogo e o formato de arquivo. Por isso tudo isso pode
ser testado sem tela (`izi_tests`) e roda igual no editor e no player.

| Pasta | Responsabilidade |
|---|---|
| `core/` | `Log` (níveis, sinks, `MemorySink` para o console do editor), `UUID`, `IZI_ASSERT` |
| `world/` | Convenções do mundo lateral: `DepthLayer`, `GameplayPlane` |
| `geometry/` | Dados de malha na CPU (`MeshData`) e primitivas |
| `scene/` | `Scene`, `Entity`, componentes, `SideCamera`, `Environment`, serialização, modelos de cena |
| `scene/systems/` | Lógica que roda a cada passo: personagem, câmera |
| `app/` | `Application`, `Layer`, `Input` |
| `platform/` | `Window` (SDL3) |
| `render/` | `RenderDevice`, `RenderTarget`, `MeshLibrary`, `SceneRenderer` |

O editor também é dividido em partes com papéis separados:

| Arquivo | Papel |
|---|---|
| `Editor` | Estado e comandos (seleção, criar, excluir, salvar, jogar). Não desenha nada. |
| `UndoStack` | Histórico de desfazer/refazer |
| `EditorLayer` | Menus, barra de ferramentas, atalhos, docking, modais |
| `panels/*` | Um arquivo por painel: Cena, Hierarquia, Inspetor, Ambiente, Console |
| `Widgets` | Controles reutilizáveis (propriedades, vetores com cor por eixo, ícones) |
| `Theme` | Paleta e estilo. Para mudar o visual do editor inteiro, mexa só aqui. |

## Convenções

- **Coordenadas:** destra, Y para cima. `+X` é a direita na tela, `+Y` é para cima e
  `+Z` aponta para a câmera.
- **Plano de jogo** em `z = 0`. A câmera lateral fica em `+Z`, olhando para `−Z`.
- **Camadas** (`DepthLayer`):
  - `Foreground` fica na frente do plano.
  - `Gameplay` é o plano em si.
  - `Background` fica atrás.
  - `Far` é o horizonte.
  - Só `Gameplay` colide com o personagem.
- **Unidades:** 1 unidade é 1 metro e o tempo é em segundos. Rotações ficam em graus nos
  componentes e no arquivo.
- **Texto da interface** em português. Código, identificadores e chaves do arquivo em inglês.

## Laço do jogo

A simulação usa passo fixo (60 Hz por padrão). A renderização roda em taxa livre, com
interpolação. A ordem de cada quadro em `Application::run` é:

1. Eventos (`Layer::onEvent`)
2. `onUpdate(dt)`: lê a entrada e registra intenções (por exemplo, o buffer de pulo)
3. `onFixedUpdate(fixedDt)`: simulação, de 0 a N vezes por quadro (dt limitado a 0,25 s)
4. `onLateUpdate(dt, alpha)`: câmera e o que depende do resultado da simulação
5. `onRender(FrameContext)`: desenho

Com isso a física é determinística e não depende do FPS, e a imagem continua suave em
144 Hz. O `InterpolationComponent` guarda a posição anterior e a atual de cada corpo
simulado, e `Scene::worldMatrix` já devolve a matriz interpolada.

## Cena e componentes

A `Scene` envolve um `entt::registry`. Ela guarda a ordem das entidades (para a hierarquia
e para que o arquivo seja estável), o `Environment` (sol, céu, neblina, exposição) e o
`GameplayPlane`.

| Componente | Salvo no arquivo | Função |
|---|---|---|
| `IdComponent`, `NameComponent` | sim | Identidade estável (UUID de 64 bits) e nome |
| `TransformComponent` | sim | Posição, rotação (graus), escala |
| `LayerComponent` | sim | Camada de profundidade |
| `MeshRendererComponent` | sim | Malha (`cube`, `sphere`) e cor |
| `BoxCollider2DComponent` | sim | Caixa de colisão no plano XY |
| `CharacterControllerComponent` | sim | Parâmetros do movimento de plataforma |
| `SideCameraComponent` | sim | Câmera lateral que segue um alvo (por UUID) |
| `CharacterStateComponent`, `InterpolationComponent`, `SideCameraStateComponent` | não | Estado de execução, criado em `beginPlay()` |

Entidades referenciam outras **por UUID**, nunca por `entt::entity`. Assim as
referências sobrevivem a salvar, carregar, duplicar e desfazer.

### Adicionar um componente novo

1. Declare o `struct` em `engine/include/izi/scene/Components.h` com `kKey` (nome no
   arquivo) e `kLabel` (nome na interface).
2. Inclua o tipo na lista `SerializableComponents`, no fim do mesmo arquivo.
3. Escreva o par `write()`/`read()` em `engine/src/scene/SceneSerializer.cpp`.
4. Escreva `drawComponent()` em `editor/src/panels/InspectorPanel.cpp`.
5. Se ele tiver comportamento, crie um sistema em `engine/src/scene/systems/` e chame-o
   em `Scene::update`, `fixedUpdate` ou `lateUpdate`.
6. Adicione um teste em `tests/`.

Duplicar entidades, o menu "Adicionar componente", remover componente e
desfazer/refazer passam a funcionar sozinhos, porque todos percorrem `SerializableComponents`.
Se esquecer o passo 3 ou 4, o erro aparece na compilação, não em tempo de execução.

## Formato de cena (`.izscene`)

É um JSON legível, bom para diffs no git:

```json
{
  "format": "izi-scene",
  "version": 1,
  "name": "Demonstração",
  "gameplayPlane": { "z": 0.0 },
  "environment": { "sunAzimuthDegrees": 48.0, "...": "..." },
  "entities": [
    { "id": "f50f2b0af296c5d5", "name": "Jogador",
      "components": { "transform": { "position": [-14.0, 2.0, 0.0], "...": "..." } } }
  ]
}
```

- Campos desconhecidos são ignorados e campos ausentes usam o valor padrão. Por isso
  dá para adicionar campos sem quebrar cenas antigas.
- Quando o formato mudar de forma incompatível, suba `version` e escreva a migração em
  `SceneSerializer::fromString`.
- O carregamento é atômico: a cena é montada em separado e só troca de lugar
  (`Scene::swap`) se tudo deu certo. Um arquivo inválido nunca deixa a cena pela metade.
- O salvamento grava em `.tmp` e depois renomeia, então uma queda no meio não corrompe o
  arquivo.

## Editor

- **Desfazer por instantâneo.** Cada ação guarda a cena serializada inteira.
  - É simples e não falha, porque qualquer mudança nova já é coberta automaticamente.
  - Edições seguidas no mesmo campo, com menos de 1 s entre elas, viram uma só entrada.
  - Arrastar um gizmo ou um valor também vira uma só entrada.
  - Quando as cenas ficarem grandes, o caminho é trocar por comandos ou diffs sem mudar a
    interface do `UndoStack`.
- **Modo de jogo.**
  - F5 guarda um instantâneo da cena e chama `beginPlay()`.
  - Parar restaura o instantâneo.
  - A entrada do jogo só chega quando o painel Cena está em foco.
- **Viewport.**
  - A cena é desenhada num `RenderTarget` fora da tela e mostrada como imagem no ImGui.
  - O gizmo é o ImGuizmo.
  - A seleção é feita por raio contra a caixa orientada de cada entidade.
- **Diálogos de arquivo.**
  - Usa os diálogos nativos do SDL3 (portal do desktop).
  - Se não estiverem disponíveis, aparece um campo para digitar o caminho.

## Renderização (estado atual)

- Forward shading sobre a API de GPU do SDL3 (Vulkan no Linux).
- Sol direcional com ambiente hemisférico (céu e chão).
- Neblina exponencial por distância, que dá perspectiva atmosférica entre as camadas.
- Tonemapping ACES e correção de gama.
- Shaders GLSL compilados para SPIR-V durante o build (`cmake/Shaders.cmake`).
  Seguindo a convenção do SDL GPU, uniforms de vértice ficam no `set = 1` e de
  fragmento no `set = 3`.

## Qualidade

- `izi::core` compila com avisos estritos (`-Wconversion`, `-Wshadow`, ...). O CI liga
  `IZI_WARNINGS_AS_ERRORS`.
- Os testes do núcleo rodam sem GPU: `ctest --preset debug`.
- As dependências têm versões fixas em `cmake/Dependencies.cmake`. Para atualizar uma,
  basta mudar uma linha.

## Roadmap

### Fase 1: Fundação ✅
- [x] Build com CMake, dependências automáticas, CI
- [x] Laço com passo fixo e interpolação
- [x] Renderizador com profundidade, iluminação e neblina
- [x] Câmera lateral com suavização e antecipação
- [x] Plano de jogo e camadas de profundidade
- [x] Movimento de plataforma (coyote time, buffer de pulo, pulo variável)

### Fase 2: Editor e núcleo ✅
- [x] Cena com ECS, UUIDs e componentes registrados num só lugar
- [x] Formato `.izscene` versionado, com salvamento seguro
- [x] Editor: viewport com gizmos, hierarquia, inspetor, ambiente, console
- [x] Desfazer/refazer, jogar dentro do editor, salvar e abrir
- [x] Player independente e testes do núcleo

### Fase 3: Conteúdo real
- [ ] Modelos glTF 2.0 (fastgltf) e navegador de assets no editor
- [ ] Texturas e materiais PBR (albedo, normal, metallic/roughness, AO)
- [ ] Gerenciador de assets com handles e hot-reload (modelos, texturas, shaders)
- [ ] Prefabs (entidades reutilizáveis)
- [ ] Hierarquia pai/filho de entidades

### Fase 4: Visual realista
- [ ] Sombras do sol ajustadas à câmera lateral e sombras de luzes locais
- [ ] Luzes pontuais e spot, com image-based lighting
- [ ] Neblina volumétrica e feixes de luz
- [ ] Iluminação global: light probes pré-calculadas, depois DDGI
- [ ] Pós-processamento: TAA, bloom, profundidade de campo por camada, color grading

### Fase 5: Física, animação e jogo
- [ ] Jolt Physics travado no plano (rampas, objetos empurráveis)
- [ ] Skinning e blending de animação, IK de pés e mãos
- [ ] Scripting de gameplay (Lua ou C++ com hot-reload)
- [ ] Áudio espacial por camada; gamepad
- [ ] Streaming de níveis por segmentos em X

### Fase 6: Produção
- [ ] Profiler de CPU e GPU no editor
- [ ] Empacotamento de builds do jogo
- [ ] Build para Windows
