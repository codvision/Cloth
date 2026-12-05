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
          │  app/  platform/  render/ audio/ │  SDL3       │
          └───────────────┬──────────────────┘             │
                          ▼                                ▼
          ┌──────────── izi::core ───────────────────────────┐
          │  core/ world/ geometry/ asset/ audio/ physics/   │  GLM, EnTT, JSON,
          │  script/ scene/ systems/                         │  cgltf, stb_image,
          │                                                  │  stb_vorbis, Box2D, Lua
          └──────────────────────────────────────────────────┘
```

A regra mais importante: **`izi::core` não conhece janela, GPU nem editor.** Lá ficam a
cena, os componentes, as regras do jogo e o formato de arquivo. Por isso tudo isso pode
ser testado sem tela (`izi_tests`) e roda igual no editor e no player.

| Pasta | Responsabilidade |
|---|---|
| `core/` | `Log` (níveis, sinks, `MemorySink` para o console do editor), `UUID`, `IZI_ASSERT`, `Text` (busca sem acentos) |
| `world/` | Convenções do mundo lateral: `DepthLayer`, `GameplayPlane` |
| `geometry/` | Dados de malha na CPU (`MeshData` com tangentes), primitivas, `Aabb`, `Frustum` |
| `asset/` | `ModelLoader` (glTF 2.0 → `ModelData` na CPU, imagens decodificadas, esqueleto e clipes), `Animation` (amostrar, misturar e calcular as matrizes das juntas), `Project` (raiz, caminhos relativos, pastas ignoradas), `GamePackage` (exportar o jogo) |
| `audio/` | `AudioClip` (WAV e Ogg Vorbis), `Mixer` (vozes, grupos de volume, pan), `SceneAudio` (cena → mixer). `AudioDevice` (saída SDL3) fica no `izi::engine` |
| `physics/` | `PhysicsWorld`: Box2D no plano de jogo (corpos, personagem, raycast) |
| `script/` | `ScriptRuntime`: scripts Lua das entidades (API em `ScriptBindings.cpp`, guia em [SCRIPTS.md](SCRIPTS.md)) |
| `scene/` | `Scene`, `Entity`, componentes, `SideCamera`, `Environment`, serialização, modelos de cena |
| `scene/systems/` | Lógica que roda a cada passo: personagem, câmera, animação |
| `app/` | `Application`, `Layer`, `Input` |
| `platform/` | `Window` (SDL3) |
| `render/` | `RenderDevice`, `RenderTarget`, `ModelLibrary` (modelos na GPU), `AssetManager`, `SceneRenderer` |

O editor também é dividido em partes com papéis separados:

| Arquivo | Papel |
|---|---|
| `Editor` | Estado e comandos (seleção, criar, excluir, salvar, jogar). Não desenha nada. |
| `UndoStack` | Histórico de desfazer/refazer |
| `EditorLayer` | Menus, barra de ferramentas, atalhos, docking, modais |
| `panels/*` | Um arquivo por painel: Cena, Hierarquia, Inspetor, Ambiente, Console, Assets |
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
| `ParentComponent` | sim (campo `parent` da entidade) | UUID do pai. Sem ele, a entidade é raiz |
| `MeshRendererComponent` | sim | Malha (primitiva `cube`/`sphere`/`plane`/`cylinder` ou caminho de modelo do projeto) e material: cor, metálico, rugosidade, emissão, projeta sombra |
| `PointLightComponent` | sim | Luz pontual: cor, intensidade, alcance. Segue o pai |
| `AudioSourceComponent` | sim | Som da cena: arquivo, grupo (efeitos, música, ambiente), volume, tom, laço, tocar ao iniciar, posicional com distância cheia e alcance |
| `CharacterAudioComponent` | sim | Sons de pulo, pouso e passos do personagem (desta entidade ou do pai) |
| `AnimatorComponent` | sim | Toca os clipes do modelo da entidade: um clipe fixo ou, seguindo o personagem (dela ou de um ancestral), parado/correndo/pulando/caindo. Velocidade e tempo de transição |
| `BoxCollider2DComponent` | sim | Caixa de colisão no plano XY, com atrito e quique |
| `CircleCollider2DComponent` | sim | Círculo de colisão no plano XY (bolas, rodas, pedras) |
| `RigidBody2DComponent` | sim | Corpo físico: estático, dinâmico ou cinemático; massa, gravidade, amortecimento, rotação travada, modo projétil. Sem ele, um colisor é estático |
| `CharacterControllerComponent` | sim | Parâmetros do movimento de plataforma, rampa máxima e massa (para empurrar objetos) |
| `ScriptComponent` | sim | Script Lua do projeto e os ajustes das propriedades declaradas nele |
| `SideCameraComponent` | sim | Câmera lateral que segue um alvo (por UUID) |
| `CharacterStateComponent`, `InterpolationComponent`, `SideCameraStateComponent`, `AnimatorStateComponent`, `AudioSourceStateComponent`, `CharacterAudioStateComponent` | não | Estado de execução, criado em `beginPlay()` |

Entidades referenciam outras **por UUID**, nunca por `entt::entity`. Assim as
referências sobrevivem a salvar, carregar, duplicar e desfazer.

### Hierarquia

- O `TransformComponent` de uma entidade com pai é **local ao pai**. `Scene::worldMatrix`
  sobe a cadeia de pais, com um limite de 256 níveis que serve de proteção contra ciclos.
- `Scene::setParent(filho, pai)` mantém a posição no mundo por padrão: recalcula o
  transform local. Ele recusa ciclos e personagens com pai, porque a física do personagem
  trabalha no espaço do mundo.
- Na ordem da cena, os filhos vêm logo depois do pai. Assim o arquivo e a hierarquia ficam
  estáveis.
- Excluir ou duplicar uma entidade leva junto a subárvore inteira. Na cópia, as
  referências internas (pai, alvo da câmera) apontam para as entidades novas.
- Colisores com pai usam a caixa no espaço do mundo.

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

## Prefabs (`.izprefab`) e área de transferência

Um prefab é um pedaço de cena: as entidades escolhidas e todos os filhos delas, no mesmo
JSON da cena, com `"format": "izi-prefab"`.

- `SceneSerializer::entitiesToString(cena, raízes)` gera o texto.
- `SceneSerializer::instantiate(cena, texto)` cria cópias com UUIDs novos e refaz as
  referências internas.
- Copiar e colar no editor usam o mesmo formato pela área de transferência do sistema.
  Por isso dá para colar entidades de uma cena em outra, ou até em outra janela do editor.
- Por enquanto as instâncias **não ficam ligadas** ao arquivo: o prefab funciona como
  modelo para criar. Ligar as instâncias com sobrescritas por campo é o próximo passo
  (veja o roadmap).

## Projetos e assets

- Um projeto é uma pasta com `projeto.izproject`. `project::findRoot` acha a raiz a partir
  de qualquer arquivo dentro dela.
- Os assets são referenciados por caminho relativo à raiz, com `/`. Por exemplo,
  `MeshRendererComponent::mesh = "modelos/caixote.glb"`.
- O `AssetManager` carrega na primeira vez que o asset é pedido e guarda o resultado na
  `ModelLibrary`.
  - Uma falha também fica guardada, para não tentar de novo a cada quadro. Ela só é
    refeita quando a data do arquivo muda.
  - `checkForChanges()` compara as datas e recarrega o que mudou. É a recarga automática.
- A importação de glTF fica em `izi::core` (`ModelLoader`). Ela achata a hierarquia de
  nós em partes com transform já aplicado e decodifica as imagens. Por isso dá para
  testá-la sem GPU.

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

## Animação esquelética

O `ModelLoader` lê a primeira *skin* do glTF (até 128 juntas) e as animações que mexem nas
juntas. Tudo fica em `izi::core`, sem GPU:

- `Skeleton`: juntas com pai, matriz inversa de ligação e pose de repouso.
- `AnimationClip`: canais de translação, rotação e escala (degrau, linear ou cúbica).
- `sampleClip`, `blendPoses` e `computeSkinMatrices` montam a pose e as matrizes finais.
- `findClip` acha um clipe pelo nome sem diferenciar maiúsculas e ignorando o prefixo que o
  Blender põe (`Armature|run` é achado como `run`).

O `AnimatorComponent` fica na entidade que tem o modelo. O padrão para um personagem é
assim: a entidade pai tem o `CharacterController` e a caixa de colisão, e um filho tem o
modelo e o animador, deslocado para os pés ficarem na base da caixa. O sistema
`updateAnimators` escolhe o clipe pela velocidade do personagem, faz a transição suave
entre clipes e vira o modelo para o lado em que ele anda.

Na GPU, as malhas com skin têm um segundo buffer de vértices (juntas `uvec4` e pesos
`vec4`, locations 4 e 5). A pose de cada entidade é calculada uma vez por quadro e enviada
como uniform (`set = 1, binding = 1`) para os pipelines com skin, inclusive o de sombra.
O modelo de exemplo `boneco.glb` (gerado por `tools/gerar_modelos_exemplo.py`) tem os
clipes `idle`, `run`, `jump` e `fall`.

## Áudio

O som segue a mesma divisão do resto da engine:

- **`izi::core`**:
  - `AudioClip` decodifica WAV (PCM 8/16/24/32 bits ou float) e Ogg Vorbis (stb_vorbis)
    para float na memória.
  - `Mixer` mistura as vozes em estéreo. Faz reamostragem linear, tom, laço, entrada e
    saída suaves, rampas de volume e pan para não estalar, e um limitador suave no fim.
    As vozes são agrupadas em efeitos, música e ambiente, cada grupo com seu volume.
  - `SceneAudio` liga a cena ao mixer, como o `SceneRenderer` liga a cena à GPU.
  - Nada disso usa SDL, então os testes rodam sem placa de som.
- **`izi::engine`**: `AudioDevice` abre a saída do sistema e chama `Mixer::mix` na thread de
  áudio do SDL. Sem dispositivo, a engine continua funcionando, só que em silêncio.

Som posicional para câmera lateral:

- O ouvinte é o ponto onde o olhar da câmera encontra o plano de jogo, não a câmera.
  Assim o volume é o mesmo para o jogador em qualquer zoom.
- O volume cai de `minDistance` até `maxDistance`. A profundidade (Z) pesa metade, para o
  fundo não sumir só por estar atrás.
- O pan vem da distância em X: cerca de 9 m leva até 80% para um lado.

O `CharacterSystem` conta pulos e pousos (`CharacterStateComponent::jumps/landings`).
Com esses contadores, o áudio, e no futuro partículas e vibração do controle, reagem sem
perder eventos entre passos fixos.

Os sons do projeto ficam em `sons/` e passam pelo `AssetManager`, como os modelos: são
carregados sob demanda e recarregados quando o arquivo muda.

## Física

A física usa o **Box2D 3** no plano XY do jogo. A profundidade (Z) é só visual, então um
motor 2D dá colisões exatas, pilhas estáveis e custo baixo. O `PhysicsWorld` fica no
`izi::core` e é criado em `Scene::beginPlay()`. Cada passo fixo faz, nesta ordem:

1. `sync`: lê os colisores da cena e cria ou recria os corpos que mudaram. Assim, criar,
   excluir ou mover entidades durante o jogo funciona sem passos extras.
   - Estáticos acompanham o transform.
   - Cinemáticos vão até o transform com a velocidade certa, para carregar quem está em cima.
   - Dinâmicos só são teleportados quando alguém edita o transform.
2. Personagens: `CharacterSystem` calcula a velocidade desejada e chama `moveCharacter`.
3. `step`: o Box2D simula e as poses dos corpos dinâmicos voltam para os transforms
   (posição XY e rotação Z), já interpolados para a imagem.

O personagem é um **controlador cinemático**: uma cápsula que desliza pelos planos de
contato (`b2World_CollideMover`, `b2SolvePlanes`, `b2World_CastMover`). Com isso:

- sobe rampas até `maxSlope`; acima disso, a rampa vira parede;
- desce rampas sem "quicar", porque gruda no chão até 0,3 m abaixo;
- empurra objetos dinâmicos com impulso proporcional à sua `mass` e pesa sobre eles quando
  está em cima;
- é empurrado por objetos que caem nele, através de um corpo cinemático espelhado.

A massa dos corpos é dada em kg, e a densidade sai da área do colisor. As categorias de
colisão separam mundo, objetos dinâmicos e personagens. A gravidade e os subpassos são da
cena (`"physics"` no arquivo, painel Ambiente → Física) e mudam ao vivo durante o jogo.

No editor, a seleção sempre mostra o contorno do colisor. O botão de colisores na barra da
Cena mostra todos: verde para estático, laranja para dinâmico, roxo para cinemático e
azul para personagem.

## Scripts

A lógica de cada fase fica em scripts **Lua 5.4** (guia para quem escreve scripts:
[SCRIPTS.md](SCRIPTS.md)). O `ScriptRuntime` fica no `izi::core` e a `Scene` o cria em
`beginPlay()`, se o host (editor ou player) tiver dito de onde ler os arquivos
(`Scene::setScriptLoader`). A cada passo fixo, **antes da física**, ele:

1. cria as instâncias novas (inclusive de entidades criadas durante o jogo), troca as
   que mudaram de script e solta as das entidades que sumiram;
2. chama `start` (uma vez) e `update(dt)` na ordem da cena;
3. aplica as exclusões pedidas com `e:destroy()`, chamando `onDestroy` antes.

O que um script move já vale no mesmo passo. Por exemplo, uma plataforma cinemática
movida pelo script vai para o `sync` da física com a velocidade certa e carrega o
personagem.

Para o jogo não depender de quem escreve o script:

- **Isolamento**: há só `string`, `table`, `math`, `utf8` e `coroutine`, sem `io` nem `os`,
  e `load` aceita apenas texto. Os caminhos ficam dentro da pasta do projeto.
- **Erros**: o Lua é compilado como C++, então um erro vira exceção e os destrutores
  rodam. O erro desliga só aquela instância e vai para o log com arquivo, linha e pilha.
- **Laços infinitos**: um gancho conta instruções e interrompe a chamada depois de 20
  milhões.
- **Recarga**: a cada 0,5 s, a data dos arquivos é conferida. O módulo novo entra pela
  mesma metatabela, então as instâncias trocam de código e mantêm o estado.

Entidades chegam ao Lua como userdata com o UUID, guardadas num cache fraco: a mesma
entidade é sempre o mesmo objeto. Toda chamada procura a entidade pelo UUID, então uma
referência a uma entidade excluída dá um erro claro em vez de travar o jogo.

No editor, `inspectScript` roda o script numa máquina Lua separada só para ler as
`properties` e mostrá-las no inspetor.

## Exportação do jogo

`packageGame` (`asset/GamePackage.h`, no `izi::core`) monta a pasta do jogo. Ela só usa
arquivos, então é testada sem tela (`test_package.cpp`). O que ela faz:

1. Confere tudo antes de mexer em qualquer arquivo: projeto, cena inicial, player e
   shaders. O destino não pode ser o projeto nem uma pasta que o contém. Uma pasta não
   vazia só é aceita se tiver um `jogo.json`, isto é, se for uma exportação anterior.
   Nesse caso, ela é limpa por inteiro.
2. Copia o player com o nome do jogo (com permissão de execução no Linux), os `.spv` e o
   conteúdo do projeto para `jogo/`. Ficam de fora as pastas de `project::isIgnoredFolder`
   e a arte-fonte de `isSourceOnlyFile`.
3. Grava o `jogo.json` (`GameManifest`) e abre cada cena para avisar dos modelos, sons e
   scripts que faltam.

O player, aberto sem argumentos, procura `jogo.json` ao lado do executável
(`SDL_GetBasePath`). Se achar, usa `jogo/` como raiz do projeto, o título e o modo de tela
do manifesto, e desliga os atalhos de desenvolvimento, como o R para recarregar.

No editor, `Editor::startExport` roda `packageGame` numa `std::async`. O editor continua
respondendo, e `finishExport` recolhe o resultado no começo de cada quadro. O player e os
shaders são procurados ao lado do executável do editor.

## Renderização

Forward shading sobre a API de GPU do SDL3 (Vulkan no Linux). Cada quadro:

1. **Sombras do sol.** Mapa D32F de 2048².
   - A projeção ortográfica envolve, numa esfera, o pedaço do frustum da câmera até
     `shadowDistance`, com o texel travado para a sombra não tremer ao mover a câmera.
   - Bias por inclinação e offset pela normal.
   - PCF 4×4 com comparação em hardware.
2. **Cena em HDR (RGBA16F).**
   - PBR metal/rugosidade: GGX, Smith, Schlick. Mapas de cor, metal/rugosidade, normal
     (tangentes do arquivo ou calculadas na importação), oclusão e emissão.
   - Até 16 luzes locais por quadro, pontuais e spots juntas: as que tocam a vista,
     priorizando as mais próximas da câmera. A queda é pelo inverso do quadrado,
     suavizada até zero no alcance. O spot multiplica isso pelo cone: luz cheia até o
     ângulo interno, caindo até zero no externo (`pointSpot.w` < −1 marca luz pontual).
     O cone aponta para o −Y local da entidade.
   - Luz ambiente hemisférica. O reflexo especular usa o gradiente do céu e do chão, com a
     aproximação de BRDF do ambiente de Karis.
   - Névoa atmosférica que ganha a cor do sol na direção dele.
   - Frustum culling por AABB.
   - Materiais de dupla face num pipeline separado.
3. **Céu** em tela cheia no plano distante, com disco do sol.
4. **Bloom.** Até 6 níveis. Desce com filtro de 13 amostras (com média de Karis no
   primeiro, contra vagalumes) e sobe com filtro tenda aditivo.
5. **Composição.** Exposição, bloom, ACES, vinheta e gama.
6. **FXAA.**

Os shaders GLSL são compilados para SPIR-V durante o build (`cmake/Shaders.cmake`) e
compartilham `common.glsl`. Seguindo a convenção do SDL GPU:

| Estágio | Texturas | Uniforms |
|---|---|---|
| Vértice | `set = 0` | `set = 1` |
| Fragmento | `set = 2` | `set = 3` |

## Qualidade

- `izi::core` compila com avisos estritos (`-Wconversion`, `-Wshadow`, ...). O CI liga
  `IZI_WARNINGS_AS_ERRORS`.
- Os testes rodam sem GPU nem janela: `ctest --preset debug`.
  - `izi_tests` testa o núcleo.
  - `izi_engine_tests` testa as partes da engine que usam o SDL sem abrir janela, como a
    entrada com um controle virtual.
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

### Fase 3: Conteúdo real ✅
- [x] Modelos glTF 2.0 (cgltf) e navegador de assets no editor
- [x] Texturas e materiais PBR (cor, normal, metal/rugosidade, AO, emissão)
- [x] Gerenciador de assets com recarga automática de modelos
- [x] Prefabs e copiar/colar entre cenas
- [x] Hierarquia pai/filho de entidades
- [ ] Prefabs ligados (instâncias com sobrescritas que acompanham o arquivo)
- [ ] Recarga automática de shaders

### Fase 4: Visual realista
- [x] Sombras do sol ajustadas à câmera lateral
- [ ] Sombras de luzes locais
- [x] Luzes pontuais (até 16 por quadro)
- [x] Luzes spot (cone com borda suave, gizmo no editor, controle por script)
- [ ] Sombras de luzes locais, forward+ por clusters para muitas luzes
- [ ] Image-based lighting
- [ ] Neblina volumétrica e feixes de luz
- [ ] Iluminação global: light probes pré-calculadas, depois DDGI
- [x] HDR, bloom, ACES, vinheta, FXAA
- [ ] TAA, profundidade de campo por camada, color grading

### Fase 5: Física, animação e jogo
- [x] Física 2D no plano com Box2D: rampas, objetos empurráveis, pilhas, bolas, raycast
- [ ] Juntas (cordas, pontes, alavancas), sensores e gatilhos com eventos
- [x] Skinning na GPU, clipes glTF e transição entre eles
- [ ] Máquina de estados de animação editável, eventos de animação, IK de pés e mãos
- [x] Scripts de jogo em Lua 5.4 com recarga automática, propriedades no inspetor e isolamento
- [ ] Eventos de colisão e gatilhos para scripts (onTouch, áreas), corrotinas de espera
- [x] Controles (gamepad) com zona morta e analógico proporcional
- [x] Áudio: WAV/Ogg, mixer com grupos, som posicional 2.5D, sons do personagem
- [ ] Áudio: streaming de músicas longas, reverb por zona, efeitos por camada
- [ ] Remapeamento de controles (ações nomeadas em vez de teclas fixas)
- [ ] Streaming de níveis por segmentos em X

### Fase 6: Produção
- [ ] Profiler de CPU e GPU no editor
- [x] Empacotamento de builds do jogo (Arquivo → Exportar jogo)
- [x] Build para Windows 10/11 (MSVC, no CI)
