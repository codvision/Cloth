# Arquitetura da IziEngine

## Ideia central

A IziEngine é feita para jogos **3D realistas de perspectiva lateral cinematográfica**:
o mundo é 3D de verdade (o jogador anda em X, Y e Z, sem plano travado) e a câmera
compõe a cena de lado, com profundidade, como num filme. A engine aproveita o gênero
sem prender o jogo a ele:

| Característica do gênero | Como a engine aproveita |
|---|---|
| A câmera olha quase sempre para dentro da cena (+Y) | Sombras ajustadas à área visível, oclusão simples |
| A profundidade da cena é limitada e conhecida | Mais orçamento de GPU por pixel: materiais, volumetria, GI |
| O nível avança ao longo de X | Streaming por segmentos em um eixo só |
| O enquadramento conta a história | Câmera com tomadas por zona (seguir, fixa, trilho) e misturas suaves |
| A cena é montada em camadas | Camadas para organizar, filtrar e dosar a profundidade de campo |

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
          │  gameplay/ script/ scene/ systems/               │  cgltf, stb_image,
          │                                                  │  stb_vorbis, Jolt, Lua 
          └──────────────────────────────────────────────────┘
```

A regra mais importante: **`izi::core` não conhece janela, GPU nem editor.** Lá ficam a
cena, os componentes, as regras do jogo e o formato de arquivo. Por isso tudo isso pode
ser testado sem tela (`izi_tests`) e roda igual no editor e no player.

| Pasta | Responsabilidade |
|---|---|
| `core/` | `Log` (níveis, sinks, `MemorySink` para o console do editor), `UUID`, `IZI_ASSERT`, `Text` (busca sem acentos) |
| `world/` | Convenções do mundo: `Axes` (Z para cima, conversão do glTF), `DepthLayer` |
| `geometry/` | Dados de malha na CPU (`MeshData` com tangentes), primitivas, `Aabb`, `Frustum` |
| `asset/` | `ModelLoader` (glTF 2.0 → `ModelData` na CPU, imagens decodificadas, esqueleto e clipes), `Animation` (amostrar, misturar e calcular as matrizes das juntas), `Project` (raiz, caminhos relativos, pastas ignoradas), `ProjectFiles` (criar, renomear, mover, duplicar, Lixeira, busca e atualização das referências nas cenas e prefabs), `GamePackage` (exportar o jogo) |
| `audio/` | `AudioClip` (WAV e Ogg Vorbis), `Mixer` (vozes, grupos de volume, pan), `SceneAudio` (cena → mixer). `AudioDevice` (saída SDL3) fica no `izi::engine` |
| `physics/` | `PhysicsWorld`: Jolt Physics em 3D (corpos, colisores, personagem, raycast) |
| `gameplay/` | Gameplay framework: `Actor` (handle seguro sobre a entidade), `Pawn`, `Character`, `PlayerController`, `AIController`, tipos de Actor e comportamentos (`ActorTypes`), `GameWorld` (ciclo de vida, spawn, posse) e `GameMode`. Guia em [GAMEPLAY.md](GAMEPLAY.md) |
| `script/` | `ScriptRuntime`: scripts Lua das entidades (API em `ScriptBindings.cpp`, guia em [SCRIPTS.md](SCRIPTS.md)). `CodeDocument` (texto, cursor, recuo, busca, desfazer) e `LuaSyntax` (realce, autocompletar, erros com linha) servem à janela Código |
| `scene/` | `Scene`, `Entity`, componentes, `CameraRig` (câmera cinematográfica), `Environment`, serialização, modelos de cena |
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
| `panels/*` | Um arquivo por painel: Cena, Hierarquia, Inspetor, Ambiente, Console, Assets, Código |
| `Widgets` | Controles reutilizáveis (propriedades, vetores com cor por eixo, ícones) |
| `Theme` | Paleta e estilo. Para mudar o visual do editor inteiro, mexa só aqui. |

## Convenções

- **Coordenadas:** destra, **Z para cima** (como no Blender; veja `world/Axes.h`):
  - `+X` é lateral (a direita da tela na câmera padrão);
  - `+Y` é a profundidade (para dentro da cena, longe da câmera);
  - `+Z` é a altura.
  A câmera padrão fica em `−Y` olhando para `+Y`. Modelos olham para `−Y` (para a
  câmera) com rotação 0. glTF (Y para cima) é convertido ao carregar: `(x, y, z) →
  (x, −z, y)`. A gravidade padrão é `(0, 0, −20)`.
- **Movimento livre:** o personagem anda em X e Y (relativo à câmera: ↑ entra na cena,
  ↓ sai, ←/→ vão para os lados da tela) e pula e cai em Z. Nada trava a profundidade;
  para limitar o espaço, use geometria (muros, bordas) como num jogo 3D qualquer.
- **Camadas** (`DepthLayer`): `Foreground` (entre a câmera e a ação), `Gameplay`,
  `Background` e `Far` (horizonte). Servem para organizar e filtrar; **não mudam a
  colisão**: qualquer colisor colide, em qualquer camada.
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

Dentro da cena, durante o jogo:

- `Scene::update`: `GameWorld::update` (controladores montam o comando de cada Pawn, `tick`
  dos Actors), depois a entrada do personagem.
- `Scene::fixedUpdate`: scripts Lua → `fixedTick` dos Actors → personagens → física →
  gatilhos e eventos.
- `Scene::lateUpdate`: interpolação → `lateTick` dos Actors → câmeras.

Destruições pedidas no meio de uma etapa ficam pendentes até o fim dela (veja
[GAMEPLAY.md](GAMEPLAY.md#ciclo-de-vida)).

Com isso a física é determinística e não depende do FPS, e a imagem continua suave em
144 Hz. O `InterpolationComponent` guarda a posição anterior e a atual de cada corpo
simulado, e `Scene::worldMatrix` já devolve a matriz interpolada.

## Controles: ações nomeadas

O jogo pergunta por **ações** (`pular`, `atacar`), nunca por teclas. Assim o jogador pode
trocar os controles sem mexer no jogo.

- `InputMap` (`scene/InputMap.h`, no `izi::core`): lista de `InputAction {name, label,
  bindings}`. As ligações são texto: `"tecla:Space"`, `"botao:a"` (nomes do SDL) e
  `"eixo:leftx+"` (metade de um eixo). `direita`, `esquerda`, `frente`, `tras`, `pular` e
  `acao` sempre existem e movem o personagem; as outras são do jogo. O mapa fica em
  `"controles"` no `projeto.izproject` (`project::saveInputMap`), só se diferir do padrão.
- `Input::playerInput()` (`izi::engine`) avalia o mapa: cada ação tem `value` (0 a 1),
  `held` (a partir de 0,5), `pressed` e `released`. Teclas e botões usam os eventos do
  quadro (um toque rápido não se perde); analógicos usam a travessia de 0,5 entre um
  quadro e o seguinte. Para andar, teclas e direcional têm prioridade sobre o analógico.
  O resultado vai em `PlayerInput::actions`, e os campos antigos (`moveX`, `jumpPressed`...)
  vêm das ações embutidas.
- `Input::capturedBinding()` devolve a primeira tecla, botão ou eixo acionado no quadro, no
  formato das ligações: é o que as telas de "aperte a tecla" usam.
- Scripts: `input.pressed/down/released/value("nome")`. Como no pulo, `pressed` fica
  guardado até o próximo passo fixo. Um nome desconhecido é erro, com a lista de ações.
- Editor: **Janela → Controles do jogo** (`ControlsPanel`).
- Jogo: `GameMenu` (`player/src`) é o menu de pausa em Dear ImGui, navegável por teclado e
  controle. Na tela **Controles**, a tecla nova substitui as teclas da ação; um botão
  substitui os botões e um analógico substitui os analógicos. As trocas são gravadas como
  diferença do mapa do projeto (`InputMap::differencesFrom`) em
  `SDL_GetPrefPath("IziEngine", <jogo>)/preferencias.json`. Uma atualização do jogo que
  mude o mapa do projeto continua valendo para o que o jogador não trocou.

## Cena e componentes

A `Scene` envolve um `entt::registry`. Ela guarda a ordem das entidades (para a hierarquia
e para que o arquivo seja estável), o `Environment` (sol, céu, neblina, exposição) e as
`PhysicsSettings` (gravidade 3D, subpassos).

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
| `AnimatorComponent` | sim | Toca os clipes do modelo da entidade. Com máquina de estados (`graph`): estados, transições com condições, parâmetros e eventos. Sem ela: um clipe fixo ou parado/correndo/pulando/caindo seguindo o personagem. IK de pés opcional |
| `SpotLightComponent` | sim | Luz em cone, apontando para o `−Z` local (para baixo com rotação 0) |
| `BoxColliderComponent` | sim | Caixa de colisão 3D (tamanho e deslocamento locais, atrito, quique) |
| `SphereColliderComponent` | sim | Esfera de colisão (bolas, pedras) |
| `CapsuleColliderComponent` | sim | Cápsula vertical (personagens, postes). No personagem, define a cápsula do controlador |
| `RigidBodyComponent` | sim | Corpo físico: estático, dinâmico ou cinemático; massa, gravidade, amortecimento, rotação travada, travar profundidade (Y), modo projétil. Sem ele, os colisores são estáticos |
| `CharacterControllerComponent` | sim | Movimento livre em 3D: velocidade, corrida, acelerações e frenagem, pulo (coyote, buffer, altura variável), rampa máxima, altura de degrau, massa, virar para onde anda |
| `ActorComponent` | sim (`actor`) | Tipo do Actor (gameplay framework) e quais ticks ele recebe |
| `PawnComponent` | sim (`pawn`) | Pode ser controlado: posse automática (jogador/IA) e que controladores aceita |
| `ControllerComponent` | sim (`controller`) | Controlador do jogador ou de IA: Pawn inicial (UUID), câmera segue, ações do mapa de controles |
| `PlayerStartComponent` | sim (`playerStart`) | Início do jogador para o GameMode: ativo e marca |
| `CameraComponent` | sim | Câmera cinematográfica que segue um alvo (por UUID): enquadramento padrão e reação ao alvo |
| `CameraZoneComponent` | sim | Volume (caixa) que troca a tomada quando o alvo entra: seguir, fixa ou trilho, com prioridade e tempo de mistura |
| `TriggerComponent` | sim | Gatilho: caixa invisível (cresce com a escala) que avisa os scripts quando o jogador, um personagem ou qualquer coisa que se move entra e sai. Pode disparar só uma vez |
| `JointComponent` | sim | Junta: prende o corpo a outro (por UUID) ou ao mundo. Dobradiça, bola, corda ou solda, com limites, motor e força de quebra |
| `ScriptComponent` | sim | Script Lua do projeto e os ajustes das propriedades declaradas nele |
| `CharacterStateComponent`, `InterpolationComponent`, `CameraStateComponent`, `AnimatorStateComponent`, `AudioSourceStateComponent`, `CharacterAudioStateComponent`, `TriggerStateComponent`, `JointStateComponent`, `ActorStateComponent`, `PawnStateComponent`, `ControllerStateComponent`, `PendingDestroyComponent` | não | Estado de execução, criado em `beginPlay()` (o dos gatilhos e das juntas também ao aparecer durante o jogo) |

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
- Colisores com pai usam a pose no espaço do mundo.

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
  "version": 2,
  "name": "Demonstração",
  "environment": { "sunAzimuthDegrees": 48.0, "...": "..." },
  "physics": { "gravity": [0.0, 0.0, -20.0], "subSteps": 1 },
  "gameMode": { "policy": "auto", "defaultPawn": "PlayerCharacter", "defaultPawnPrefab": "",
                "playerController": "PlayerController", "startTag": "" },
  "entities": [
    { "id": "f50f2b0af296c5d5", "name": "Jogador",
      "components": { "transform": { "position": [-14.0, 0.0, 2.0], "...": "..." } } }
  ]
}
```

- Campos desconhecidos são ignorados e campos ausentes usam o valor padrão. Por isso
  dá para adicionar campos sem quebrar cenas antigas.
- Quando o formato mudar de forma incompatível, suba `version` e escreva a migração em
  `SceneSerializer::fromString`.
- **Versão 1 → 2** (Y para cima e física 2D → Z para cima e física 3D) é convertida ao
  abrir, em cenas e prefabs: transforms giram 90° em X, colisores 2D viram caixas,
  esferas ou cápsulas (personagem), `rigidBody2D` vira `rigidBody`, `killY` vira `killZ`
  e a câmera lateral vira `camera` com o mesmo enquadramento. Salvar grava a versão 2.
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

### Prefabs ligados

Uma instância criada a partir de um prefab (arrastar do Assets, `instantiatePrefab`,
**Salvar como prefab**) fica **ligada** ao arquivo pelo `PrefabLinkComponent`:

| Campo | O que guarda |
|---|---|
| `path` | Caminho do `.izprefab`. Só a raiz da instância tem. |
| `source` | Id da entidade correspondente dentro do arquivo do prefab. |
| `overrides` | O que esta cópia mudou: `"comp.campo"` (ex.: `luz.intensidade`, `script.properties.vidas`), `"name"`, `"+comp"` / `"-comp"` (componente posto ou tirado) e, na raiz, `"-#<id>"` (filho do prefab apagado). |

Na cena fica `"prefab": {"path", "source", "overrides"}` em cada entidade ligada. A
posição e a rotação da raiz são sempre da cópia (não entram na lista).

- **Anotar** (`recordPrefabOverrides`): compara cada entidade ligada com o prefab da
  última sincronização, campo a campo, e soma à lista o que mudou. O editor faz isso
  antes de salvar a cena e antes de trazer uma versão nova do prefab.
- **Sincronizar** (`syncPrefab`): para cada campo, fica o valor da cópia se ele está na
  lista; senão vem o do arquivo. Filhos novos no prefab são criados; filhos que saíram do
  prefab são apagados (os que a cópia criou por conta própria ficam). Referências entre
  entidades (alvo de câmera) são traduzidas entre ids da cena e do arquivo.
- **Aplicar** (`makePrefab`): grava a cópia como o novo conteúdo do arquivo; a lista dela
  zera e as outras cópias sincronizam.
- **Reverter** (`revertPrefab`) zera a lista e sincroniza. **Desligar** (`unlinkPrefab`)
  tira o componente de toda a instância.

No editor (`Editor::syncPrefabs`), cada prefab usado na cena tem o texto da última
sincronização em memória: é a base para saber o que cada cópia mudou. Ao abrir a cena, e
uma vez por segundo enquanto se edita, o editor olha a data dos arquivos. Se um prefab
mudou (salvo em outra cena, editado por fora, trocado pelo controle de versão), as cópias
são atualizadas numa ação que dá para desfazer. Renomear o prefab no Assets atualiza o
caminho nas cenas e na memória.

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

### Máquina de estados

`AnimationGraph` (em `scene/AnimationGraph.h`, sem GPU) fica dentro do animador:

- **Estados**: nome, clipe, velocidade, laço e um parâmetro opcional que multiplica a
  velocidade (o `Correndo` padrão usa `ritmo`, então as pernas acompanham o passo).
- **Transições**: de um estado (ou de *Qualquer estado*, `"*"`) para outro, com tempo de
  mistura, tempo de saída opcional (fração do clipe que precisa ter tocado) e condições
  sobre parâmetros (`>`, `<`, `=`, `≠`, verdadeiro, falso). Todas as condições precisam
  valer. Vale a primeira transição da lista que passar; no máximo uma por quadro.
- **Parâmetros**: número, liga/desliga ou gatilho. Um gatilho fica ligado até uma
  transição o usar. Os parâmetros `velocidade`, `velocidadeVertical`, `noChao` e `ritmo`
  são escritos pela engine a partir do personagem (da entidade ou de um ancestral).
- **Eventos**: nome num instante de um clipe. Quando o clipe passa por esse instante
  (também ao dar a volta no laço), o script da entidade, ou do ancestral mais próximo que
  tiver script, recebe `onAnimationEvent(nome)`.

`AnimationGraph::characterDefault` monta o grafo de personagem (Parado, Correndo,
Pulando, Caindo). A duração dos clipes, necessária para tempo de saída e eventos, vem do
`AssetManager` por `Scene::setClipDurations`, para o núcleo não depender de modelos
carregados. No editor, a janela **Animação** desenha o grafo: arrastar nós, ligar
estados com o botão direito, editar condições, parâmetros e eventos, e acompanhar o
estado ativo durante o jogo.

### IK de pés

Com **IK de pés** ligado, `findLegChain` acha coxa, canela e pé de cada lado pelos nomes
das juntas (`foot`, `ankle`, `pé`, `shin`, `canela`, `.L`/`.R`, `left`/`right`...). Se o
esqueleto não tem junta de pé, a ponta da canela é estimada seguindo a direção da coxa.
Durante o jogo, o `SceneRenderer` lança um raio abaixo de cada pé (só aceita chão com
normal para cima), `solveTwoBoneIK` dobra o joelho para o pé tocar o chão e o corpo
desce o necessário para o pé mais baixo alcançar o degrau, até o **Alcance** do inspetor. Os
ajustes são suavizados para não tremer. IK de mãos fica para depois.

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

Som posicional em 3D com câmera cinematográfica:

- O ouvinte fica no **foco da câmera** (o ponto que ela segue, perto do jogador), não na
  lente. Assim o volume não muda com o zoom nem com a troca de tomada.
- O volume cai de `minDistance` até `maxDistance`. A profundidade (ao longo do olhar)
  pesa metade, para o fundo não sumir só por estar atrás.
- O pan vem da distância **lateral à câmera** (o eixo direito da tomada atual): cerca de
  9 m leva até 80% para um lado. Girar a câmera gira o estéreo junto.

O `CharacterSystem` conta pulos e pousos (`CharacterStateComponent::jumps/landings`).
Com esses contadores, o áudio, e no futuro partículas e vibração do controle, reagem sem
perder eventos entre passos fixos.

Os sons do projeto ficam em `sons/` e passam pelo `AssetManager`, como os modelos: são
carregados sob demanda e recarregados quando o arquivo muda.

### Efeitos: filtro, reverberação e camadas

- Cada voz passa por um **passa-baixa** de um polo (`VoiceParams::lowpass`, em Hz) e manda
  uma parte (`reverbSend`) para a **reverberação** do mixer (`izi/audio/Reverb.h`, no
  estilo Freeverb: 8 pentes amortecidos e 4 passa-tudo por canal). Filtro e envio andam
  em rampa dentro do bloco, como volume e pan.
- Há uma reverberação só: a do lugar onde o **ouvinte** está. `SceneAudio::reverbAt`
  escolhe a `ReverbZoneComponent` mais forte no ponto (peso 0 na borda, 1 a `fade`
  metros para dentro; empatadas, a menor) e mistura com `Environment::audio.outdoor`.
  Fora do jogo, o nível vai a 0 e a cauda morre.
- **Camadas** (`Environment::audio.layers`, `AudioLayerEffect`): volume, abafamento e eco
  por `DepthLayer`, da camada da entidade ou do ancestral mais próximo com camada. No
  padrão, o fundo e o horizonte soam mais baixos e abafados e com mais eco. Música (grupo
  Música) não recebe camada nem eco.

### Streaming

`AudioStream` toca `.ogg` e `.wav` direto do arquivo: só um anel de ~1,4 s fica na
memória (o `.ogg` comprimido também). Uma thread do `Mixer` decodifica à frente a cada
20 ms; a thread de áudio lê do anel sem trava e, se o disco atrasar, toca silêncio sem
perder a posição. O laço é feito pelo próprio stream. O `AudioSourceComponent::stream`
liga isso; o inspetor liga sozinho para arquivos acima de 30 s (`audioDuration` lê a
duração sem decodificar).

## Física

A física usa a **Jolt Physics** em 3D. O `PhysicsWorld` fica no `izi::core` (a Jolt não
aparece no cabeçalho) e é criado em `Scene::beginPlay()`. Cada passo fixo faz, nesta ordem:

1. `sync`: lê os colisores da cena e cria ou recria os corpos que mudaram. Assim, criar,
   excluir ou mover entidades durante o jogo funciona sem passos extras.
   - Vários colisores (ou um com deslocamento) viram uma forma composta.
   - Estáticos acompanham o transform.
   - Cinemáticos vão até o transform com a velocidade certa (`MoveKinematic`), para
     carregar quem está em cima.
   - Dinâmicos só são teleportados quando alguém edita o transform.
2. Personagens: `CharacterSystem` calcula a velocidade desejada e chama `moveCharacter`.
3. `step`: a Jolt simula e as poses dos corpos dinâmicos (posição e rotação 3D) voltam
   para os transforms, já interpoladas para a imagem.

O personagem usa o **`CharacterVirtual`** da Jolt: uma cápsula em pé (eixo Z) que desliza
pelas superfícies. Com isso:

- anda livre em X e Y, relativo à câmera; ao trocar de tomada, a direção do direcional
  acompanha a câmera aos poucos, para quem está segurando não mudar de rumo de repente;
- sobe rampas até `maxSlope` e degraus até `stepHeight`; acima disso, vira parede;
- desce rampas e degraus sem "quicar", porque gruda no chão;
- empurra objetos dinâmicos com força proporcional à sua `mass`;
- é levado por plataformas (herda a velocidade do chão, também ao pular);
- a velocidade real vem do deslocamento: bater numa parede zera a componente contra ela.

Camadas de objeto separam estáticos, móveis e personagens; o `raycast` ignora
personagens. A gravidade (3D) e os subpassos são da cena (`"physics"` no arquivo, painel
Ambiente → Física) e mudam ao vivo durante o jogo.

No editor, a seleção sempre mostra o contorno 3D do colisor. O botão de colisores na barra
da Cena mostra todos: verde para estático, laranja para dinâmico, roxo para cinemático e
azul para personagem.

### Juntas

O `JointComponent` prende o corpo da entidade a outro corpo (`connectedTo`) ou ao mundo
(UUID nulo). O corpo preso é o da entidade ou, se ela não tiver colisor, o do pai mais
próximo que tiver: para pôr duas juntas no mesmo corpo, crie uma entidade filha só com a
junta (a ponta direita da ponte faz isso).

| Tipo | Jolt | Para quê |
|---|---|---|
| Dobradiça (`hinge`) | `HingeConstraint` | Portas, alavancas, tábuas de ponte. Eixo local, limite de ângulo, atrito e motor |
| Bola (`point`) | `PointConstraint` | Correntes e pêndulos: o ponto fica preso, o corpo gira para todo lado |
| Corda (`distance`) | `DistanceConstraint` | Distância entre mínimo e comprimento; elástica com `spring` (Hz) |
| Solda (`fixed`) | `FixedConstraint` | Dois corpos como um só, até arrebentar |

- As juntas são montadas no `sync()`, depois dos corpos, em espaço do mundo, com os corpos
  na pose em que estão. O outro lado (ou o mundo) é o corpo 1; assim o ângulo da dobradiça
  é o desta entidade.
- Mudar um campo que define a forma da junta (tipo, âncoras, eixo, limites, corda) a recria.
  Motor, atrito e força de quebra mudam ao vivo, sem recriar.
- Recriar um corpo (escala, colisor) remove antes as juntas que apontam para ele; elas
  voltam no mesmo `sync()`. Remover uma junta acorda os corpos, que podiam estar dormindo.
- Os dois corpos presos não colidem entre si (`OnContactValidate` rejeita o par), a menos
  que `collideConnected` esteja ligado. Tábuas vizinhas encostam na dobradiça sem tremer.
- Depois do `step()`, `JointStateComponent` recebe ângulo, distância, força (impulso do
  último subpasso ÷ tempo do subpasso) e as pontas no mundo. Passou de `breakForce`, a
  junta sai da física e fica `broken`; o `ScriptRuntime` chama `onJointBreak(outro)` uma vez.
- Junta sem corpo dinâmico em nenhum dos lados fica inativa (o inspetor avisa).
- `connectedTo` é uma referência entre entidades como o alvo da câmera: duplicar, colar e
  instanciar prefabs prendem a cópia na cópia.

No editor, as juntas aparecem como pontos laranja com uma linha até o outro lado; a corda é
uma linha cheia até a ponta presa. A dobradiça selecionada mostra o eixo e o círculo de
giro. **Criar → Ponte de tábuas / Corda com peso / Alavanca** montam exemplos prontos.

## Câmera cinematográfica

A câmera é a parte que mais dá o "clima" do gênero: perspectiva lateral com
profundidade, enquadramentos planejados e movimentos lentos. O `CameraRig`
(`scene/CameraRig.h`) não depende da cena e é testado sozinho; o `CameraSystem` o liga
às entidades.

- **`CameraComponent`**: alvo (UUID), enquadramento padrão (`CameraFraming`) e reação ao
  alvo (`CameraFollow`).
- **Enquadramento**: distância, yaw/pitch (yaw 0 olha para `+Y`; pitch positivo olha para
  baixo), FOV, altura da mira, deslocamento na tela (regra dos terços), quanto acompanha
  a profundidade (`depthFollow`), quanto gira para mirar o alvo (`aimInfluence`) e
  antecipação lateral (`lookAhead`).
- **Seguimento**: zona morta lateral e vertical; suavização exponencial separada para
  lateral, altura, profundidade, rotação e antecipação; no chão, a altura acompanha o
  piso; no ar, só sai da zona morta (pulos não sacodem a tela). Balanço de "câmera na
  mão" (senoides lentas) e ângulo holandês opcionais.
- **Profundidade parcial**: com `depthFollow < 1`, andar para dentro da cena afasta o
  personagem (ele fica menor, a escala do cenário cresce) em vez de arrastar a câmera
  junto. É o que dá a sensação de um mundo grande ao redor de alguém pequeno.
- **Zonas de câmera** (`CameraZoneComponent`): caixas orientadas no mundo. A zona de maior
  prioridade que contém o alvo define a tomada; empate fica com a atual e depois com a
  menor. Há uma folga de 0,3 m para a tomada não piscar na borda.
  - **Seguir**: o enquadramento da zona, com a profundidade ancorada no centro da zona.
  - **Fixa**: câmera parada num ponto (relativo à zona), só gira para olhar o alvo.
  - **Trilho**: corre numa curva (dolly/grua) que passa pelos pontos do trilho, olhando
    para o alvo. A curva é Catmull-Rom centrípeta (`geometry/Spline.h`: sem laços nem
    pontas, mesmo com pontos desiguais), amostrada em linha quebrada. A posição no trilho
    vem do ponto mais perto do alvo pesando quase só o lado da tela (profundidade e altura
    valem 15%, para desempatar trilhos que voltam) e anda suavizada, sem saltos quando o
    alvo corta caminho.
  - **Só por script** (`scriptOnly`): a zona nunca é escolhida pela posição do alvo, só
    por `camera.shot(...)`. Serve para planos de cutscene guardados na cena.
- **Tomadas por script** (`CameraStateComponent::scripted`): `camera.shot(zona)` usa a
  zona como tomada até `camera.release()`, `camera.fixed(x, y, z)` para a câmera num
  ponto e `camera.target(e)` troca quem ela segue. Cada pedido tem um id próprio, então
  pedir a mesma zona de novo mistura outra vez. `camera.shake(força, duração)` treme a
  lente (senoides rápidas, até 2,5° de giro e 6 cm, some ao quadrado) por cima de
  qualquer tomada.
- **Mistura**: ao trocar de tomada, a câmera parte da imagem atual (mesmo no meio de outra
  mistura) e chega à nova com *smootherstep* no `blendTime` da zona.
- **Cenário no caminho** (`CameraFollow::avoidWalls`): depois do rig, uma esfera
  (`wallRadius`) vai da altura da mira até a lente (`PhysicsWorld::sphereCastStatic`).
  Contam só colisores estáticos com malha visível: limites invisíveis da fase seguram o
  jogador, não a câmera. Bateu: a lente chega na hora para a frente da parede (nunca mostra
  o lado de dentro); abriu: volta à distância da tomada com suavização. No corte seco do
  renascer, a colisão recomeça junto.
- **Quem tapa o alvo** (`CameraFollow::fadeOccluders`): a `CameraData` da câmera de jogo
  leva os pés e a altura do alvo. O `SceneRenderer` testa a caixa de cada entidade contra
  três segmentos da lente até o corpo (canelas, meio, cabeça; `geometry/Occlusion.h`) e
  esmaece quem cruza: o `lit.frag` descarta pixels por um padrão de Bayer 4x4 (sem ordenar
  transparências). Some em ~0,1 s e volta em ~0,4 s. Caixas que envolvem o alvo ou a lente
  não contam (o próprio corpo, o chão, uma sala). A sombra continua.
- A direção horizontal da câmera (`Scene::cameraYaw`) é a base da entrada do jogador; o
  foco (`Scene::cameraFocus`) é o ouvinte do áudio.

No editor, as zonas aparecem como caixas no viewport, com o ícone da câmera fixa ou a
curva do trilho. Com a zona selecionada, os pontos do trilho e o ponto da câmera fixa
são arrastados direto no viewport, num plano de frente para a vista (Shift: só na
horizontal; Ctrl ou o snap da barra encaixam na grade); o inspetor adiciona e remove
pontos. Cenas antigas com `railStart`/`railEnd` viram um trilho de dois pontos ao abrir.
A prévia (sem jogar) mostra o enquadramento inicial.

## Scripts

A lógica de cada fase fica em scripts **Lua 5.4** (guia para quem escreve scripts:
[SCRIPTS.md](SCRIPTS.md)). O `ScriptRuntime` fica no `izi::core` e a `Scene` o cria em
`beginPlay()`, se o host (editor ou player) tiver dito de onde ler os arquivos
(`Scene::setScriptLoader`). A cada passo fixo, **antes da física**, ele:

1. cria as instâncias novas (inclusive de entidades criadas durante o jogo), troca as
   que mudaram de script e solta as das entidades que sumiram;
2. chama `start` (uma vez);
3. entrega os eventos do passo de física anterior: `onTouch`/`onTouchEnd`,
   `onEnter`/`onExit` no gatilho e `onTriggerEnter`/`onTriggerExit` em quem entrou;
4. chama `update(dt)` na ordem da cena e retoma as corrotinas cujo `wait` acabou;
5. aplica as exclusões pedidas com `e:destroy()`, chamando `onDestroy` antes.

### Eventos de física

- **Toques.** A `PhysicsWorld` junta, a cada `step()`, os pares de entidades
  encostadas (`touching()`):
  - os contatos entre corpos vêm do `ContactListener` da Jolt (novos e que continuam);
  - os do personagem vêm de `CharacterVirtual::GetActiveContacts()`, só os que colidiram
    de verdade;
  - quando um corpo dorme, a Jolt deixa de relatar o contato: um par em que todos os
    corpos estão parados (ou são cenário) continua encostado.

  O runtime compara os pares com os do passo anterior. Um par novo vira `onTouch` nas
  duas entidades. Um par só termina (`onTouchEnd`) depois de sumir por 3 passos, para o
  personagem que treme numa emenda do chão não gerar eventos repetidos.
- **Gatilhos.** Depois do `step()`, `systems::updateTriggers` consulta a caixa de cada
  gatilho com `PhysicsWorld::overlapBox` (`CollideShape` da Jolt). Ela vê corpos que se
  movem e os corpos internos dos personagens, nunca o cenário. O resultado é filtrado
  pelo alvo (jogador, personagens, tudo) e guardado em `TriggerStateComponent::inside`.
  O runtime transforma as diferenças entre `inside` e `previous` em eventos.
- **Corrotinas.** `spawn(f)` cria uma thread Lua presa à instância atual e a roda até o
  primeiro `wait`. `wait(s)` é um `lua_yield` com o tempo. O runtime retoma cada thread
  quando o tempo de jogo passa do pedido. A thread herda o gancho de instruções e a
  mesma proteção contra laços infinitos. Um erro dentro dela desliga a instância dona,
  com a pilha da corrotina no log. A thread é solta quando termina, quando é cancelada
  ou quando a instância some.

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

### Janela Código

O editor de código é dividido em duas partes, como o resto da engine:

- **`izi::core`, sem tela** (`script/CodeDocument.h`, `script/LuaSyntax.h`, testados em
  `test_code_editor.cpp`): o texto em linhas com cursor e seleção (colunas em bytes UTF-8),
  os comandos de edição (recuo automático pelo saldo de blocos da linha, `end` que volta
  um nível, comentar, mover e duplicar linhas), busca e troca, e o desfazer por fotos do
  texto (letras seguidas viram um passo só). O `LuaSyntax` separa as linhas em tokens com
  o estado de comentários e textos longos de uma linha para a outra, monta as sugestões
  pela tabela da API (`luaApi()`, a mesma lista do SCRIPTS.md) e pelas palavras do
  arquivo, e acha `arquivo.lua:linha:` nas mensagens de erro.
- **Painel** (`editor/src/panels/CodePanel.cpp`): desenha o texto com `ImDrawList` (só as
  linhas visíveis), lê o teclado como um campo de texto do ImGui (item ativo com os
  atalhos roteados para ele, para Ctrl+S e Ctrl+Z não irem para a cena) e liga a entrada
  de texto do sistema. Um erro de sintaxe vem de `inspectScript` sobre o texto da aba,
  0,8 s depois de parar de digitar. Os erros do jogo rodando vêm do log. O `Editor` só
  recebe pedidos de abrir (`openCode`), sabe dos scripts não salvos ao sair e avisa o
  painel quando o Assets renomeia ou move um arquivo.

## Arquivos do projeto

`ProjectFiles` (`asset/ProjectFiles.h`, no `izi::core`) faz as operações de arquivo do
painel Assets. Ele não depende de tela, então os testes (`test_project_files.cpp`) cobrem
tudo. Os pontos principais:

- `validateName` recusa nomes que o Windows não aceita (`<>:"/\|?*`, `CON`, `NUL`, `COM1`…, ponto
  ou espaço no fim).
- `rename`, `move`, `duplicate` e `copyInto` nunca sobrescrevem. Um nome repetido vira
  "nome 2", e uma cópia vira "nome copia".
- `moveToTrash` usa a Lixeira do Windows. Nos outros sistemas, usa `.lixeira/` do projeto.
- `updateReferences` troca o caminho antigo pelo novo em todas as strings das cenas,
  dos prefabs e do `projeto.izproject`. Uma pasta movida leva junto tudo o que está
  dentro dela. Os scripts `.lua` que citam o caminho só são listados, porque código não é
  reescrito automaticamente.

O `Editor` junta isso ao estado aberto. `remapAssetReferences` atualiza a cena na memória,
e o histórico de desfazer e o caminho da cena atual também mudam. Assim, um desfazer
depois de mover um modelo não traz de volta o caminho antigo.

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
do manifesto, e desliga os atalhos de desenvolvimento, como o R para recarregar. Ao abrir
uma cena, o player sincroniza as cópias de prefab com os arquivos
(`SceneSerializer::syncPrefabsFromDisk`): um prefab alterado depois que a cena foi salva
já aparece certo no jogo. A fonte do menu de pausa vai em `resources/`
(`PackageOptions::resourceDir`).

No editor, `Editor::startExport` roda `packageGame` numa `std::async`. O editor continua
respondendo, e `finishExport` recolhe o resultado no começo de cada quadro. O player e os
shaders são procurados ao lado do executável do editor.

## Renderização

Forward shading sobre a API de GPU do SDL3 (Vulkan no Windows e no Linux). Cada quadro:

1. **Sombras do sol.** Mapa D32F de 2048². Se a matriz da luz e os objetos que projetam
   sombra (posição, peça e pose) forem os mesmos do quadro anterior, o mapa é reaproveitado.
   - A projeção ortográfica envolve, numa esfera, o pedaço do frustum da câmera até
     `shadowDistance`, com o texel travado para a sombra não tremer ao mover a câmera.
   - Bias por inclinação e offset pela normal.
   - PCF 4×4 com comparação em hardware.
2. **Sombras das luzes locais.** Um atlas D32F de 4096², dividido em 64 ladrilhos de 512².
   - Um spot usa um ladrilho, com perspectiva no cone. Uma pontual usa seis, um por eixo, e
     cada ponto lê o ladrilho do eixo dominante da direção luz → ponto.
   - Cada frustum é um pouco mais aberto que o necessário (`geometry/LightShadows.h`). Assim
     o filtro de 3×3 amostras nunca lê o ladrilho vizinho.
   - Quem ganha sombra: as luzes com **Projeta sombra**, das mais próximas da câmera para
     as mais distantes, até o atlas encher. Uma luz que já tinha lugar no quadro anterior
     fica nos mesmos ladrilhos; as novas pegam o primeiro trecho livre.
   - **Cache**: cada ladrilho guarda uma chave (FNV) da matriz da luz e dos objetos que ele
     vê (entidade, peça, matriz do mundo, pose do esqueleto). Só os ladrilhos cuja chave
     mudou são apagados (triângulo em profundidade 1 recortado no ladrilho) e redesenhados;
     o resto do atlas vem do quadro anterior. Luzes e cenário parados não custam nada.
     O profiler mostra "Ladrilhos de sombra redesenhados".
   - Para cada ladrilho só se desenha o que está dentro do alcance e do frustum da luz.
     Uma peça pequena (menos de 1,5 m) com a luz dentro dela é a própria luminária e
     não faz sombra.
   - O deslocamento na normal cresce com a distância até a luz (tamanho de um texel ali).
3. **Cena em HDR (RGBA16F).**
   - PBR metal/rugosidade: GGX, Smith, Schlick. Mapas de cor, metal/rugosidade, normal
     (tangentes do arquivo ou calculadas na importação), oclusão e emissão.
   - **Forward+ em clusters** (`render/LightClusters.h`): até 1024 luzes locais por quadro
     (as que tocam a vista; acima disso, as mais próximas). A vista é dividida em 16×9
     blocos × 24 fatias de profundidade exponenciais. Na CPU, cada luz entra na lista dos
     clusters cuja caixa a esfera de alcance toca. Luzes, listas e índices vão para três
     buffers de armazenamento (até 65 536 índices). O `lit.frag` acha o cluster pelo pixel e
     pela profundidade e só percorre as luzes dele.
   - A queda é pelo inverso do quadrado, suavizada até zero no alcance. O spot multiplica
     isso pelo cone: luz cheia até o ângulo interno, caindo até zero no externo
     (`spot.w` < −1 marca luz pontual). O cone aponta para o −Y local da entidade.
   - A névoa volumétrica usa só as 16 luzes mais próximas.
   - Luz do céu (IBL, veja abaixo): difusa pelos harmônicos esféricos do panorama (ou
     hemisférica, com as cores da cena, no céu procedural) e reflexos num cubemap
     pré-filtrado, lido no mip da rugosidade, com a aproximação de BRDF do ambiente de
     Karis.
   - Névoa atmosférica que ganha a cor do sol na direção dele.
   - Frustum culling por AABB.
   - Materiais de dupla face num pipeline separado.
4. **Céu** em tela cheia no plano distante: o procedural com disco do sol, ou o panorama.
5. **Névoa volumétrica** (opcional, `volumetric.frag`), em meia resolução.
   - Cada pixel marcha 40 passos da câmera até o objeto (ou até a distância máxima). O
     início dos passos é deslocado por um ruído por pixel, que troca faixas por grão.
   - Em cada passo soma a luz que a névoa espalha em direção ao olho, com fase de
     Henyey-Greenstein: o sol (com uma amostra do mapa de sombra), as luzes locais (com uma
     amostra do atlas) e um pouco de ambiente. As sombras cortam a luz no ar e formam
     os feixes.
   - Densidade exponencial na altura. Cada passo é integrado com a fórmula exata para
     densidade constante.
   - `volumetric_apply.frag` amplia para a resolução cheia com um filtro 3×3 que pesa a
     diferença de profundidade (sem halo nas bordas). Mistura: `cena × transmitância + luz`.
   - Precisa ler a profundidade da cena e de RGBA16F. Numa GPU sem isso, ela fica
     desligada com um aviso no log.
6. **Antisserrilhado temporal** (opcional; ver *Antisserrilhado temporal*).
7. **Profundidade de campo** (opcional; ver *Profundidade de campo*), em meia resolução.
8. **Bloom.** Até 6 níveis. Desce com filtro de 13 amostras (com média de Karis no
   primeiro, contra vagalumes) e sobe com filtro tenda aditivo.
9. **Composição.** Exposição, bloom, correção de cor, ACES, vinheta e gama (ver
   *Correção de cor*).
10. **FXAA** (quando escolhido no lugar do TAA).

Os shaders GLSL são compilados para SPIR-V durante o build (`cmake/Shaders.cmake`) e
compartilham `common.glsl`. Seguindo a convenção do SDL GPU:

| Estágio | Texturas | Uniforms |
|---|---|---|
| Vértice | `set = 0` | `set = 1` |
| Fragmento | `set = 2` | `set = 3` |

No `lit.frag`, as texturas são: 0 sombra do sol, 1–5 mapas do material, 6 atlas de
sombras das luzes, 7 cubo do céu.

### Luz do céu (IBL)

O céu ilumina a cena, nos dois modos do painel Ambiente:

- **Procedural** (sem imagem): as cores de zênite e horizonte, o clarão do sol e, embaixo,
  um chão genérico iluminado (`ibl::proceduralSkyOf`). A luz difusa continua hemisférica
  (cores **Céu** e **Chão** da luz ambiente, ajustadas à mão); só os reflexos vêm do cubo.
- **Panorama** (`Environment::skyImage`): uma imagem equirretangular 2:1 do projeto
  (`.hdr` linear; `.png`/`.jpg` viram lineares com gama 2,2), com rotação e brilho. Ela
  aparece no fundo e dá a luz difusa e os reflexos. Centro da imagem para +Y (o fundo da
  cena), direita para +X, topo para +Z. Imagens com mais de 4096 px de largura são
  reduzidas.

O cálculo (`render/EnvironmentMap.h`, em CPU e testado) faz:

1. Um cubo de 128² com o brilho do céu (supersampling conforme a resolução do panorama).
   Brilhos acima de 50 são limitados: o sol de uma foto vale milhares e viraria pontos
   nos reflexos borrados; quem ilumina direto é o Sol da cena.
2. **Difusa**: projeção em harmônicos esféricos de ordem 2 (9 coeficientes, Ramamoorthi
   e Hanrahan), já convoluída com o cosseno e dividida por π, com as constantes da base
   embutidas. O shader só avalia o polinômio na normal.
3. **Especular**: 6 níveis (128 a 4), rugosidade `nível / 5`. Cada texel soma 64
   amostras GGX por importância (Hammersley, com V = N = R) lendo a cadeia de mips da
   fonte no nível que cobre o ângulo sólido da amostra (*filtered importance sampling*):
   sem ruído mesmo com sóis fortes. As seis faces rodam em paralelo.

O `SceneRenderer` guarda uma chave (hash dos valores que mudam o céu, e caminho + data
do arquivo, verificada a cada segundo) e recalcula numa thread separada quando ela muda:
cerca de 80 ms num processador de 4 núcleos. Um cálculo por vez; ao terminar, o resultado
vai num envio próprio (RGBA16F, offsets alinhados a 512 bytes) antes do quadro, e o
cálculo seguinte já usa o valor mais novo. Arrastar um controle de cor recalcula algumas
vezes por segundo, sem travar a janela. Só o primeiro quadro espera, para a cena não
aparecer sem luz do céu. Se a imagem não abre, o céu procedural ilumina e o erro aparece
no painel Ambiente.

Fotos HDR reais iluminam muito mais que o céu procedural (um céu nublado dá ~1 de luz
para cima; a demo usava 0,22). **Igualar à luz da cena**, no painel Ambiente, ajusta o
brilho do panorama para a luz de cima (`SceneRenderer::skyImageUpLuminance`, medida no
último cálculo) bater com a luminância de **Céu × Intens. do céu**.

A demo usa `wasteland_clouds_puresky_2k.hdr` (Poly Haven, CC0) com brilho 0,2.
`tools/gerar_ceu_exemplo.py` gera `exemplos/demo/texturas/ceu_entardecer.hdr`, um
entardecer com nuvens para comparar.

### Correção de cor

`Environment::grading` (`izi/render/ColorGrading.h`) é aplicada no `composite.frag`, nesta
ordem:

1. HDR × exposição (+ bloom).
2. **Balanço de branco** (`grading::whiteBalance`): matriz no espaço LMS, como no Unity.
   Temperatura e matiz vão de −100 a 100; (0, 0) dá exatamente a identidade.
3. **Contraste** em escala logarítmica em torno do cinza médio 0,18 (não escurece a cena
   toda), depois **saturação** pela luminância Rec.709.
4. ACES, vinheta.
5. **Sombras, meios-tons e realces**: multiplicadores de cor misturados pela luminância
   já na faixa 0–1.
6. Gama 2,2 e, por último, a **LUT 3D** (`.cube`), que trabalha na imagem de tela, como
   sai do DaVinci Resolve, Photoshop ou Affinity. **Força** mistura com a imagem sem LUT.

O leitor de `.cube` (`grading::parseCube`) aceita `TITLE`, `LUT_3D_SIZE` de 2 a 128 e
`DOMAIN_MIN`/`DOMAIN_MAX`, ignora palavras desconhecidas e recusa LUTs 1D. A LUT vira
uma textura 3D RGBA16F com filtro linear; o arquivo é verificado no máximo uma vez por
segundo e recarrega quando muda. Se não abrir, a composição usa uma LUT neutra 2³ e o
painel mostra o erro (`SceneRenderer::colorLutError`).

No editor: **Ambiente → Cor (color grading)**, com predefinições (Quente, Frio,
Desbotado, Contraste forte, Preto e branco, Tóxico) que trocam os números e mantêm a LUT.
Um `.cube` no painel Assets tem **Usar como LUT da cena** (ou Enter / clique duplo).

### Antisserrilhado temporal (TAA)

`Environment::antialiasing` escolhe entre **Temporal (TAA)** (padrão), **FXAA** e nenhum
(`izi/render/TemporalAA.h`). Cenas antigas guardavam um booleano: `true` vira FXAA.

- **Deslocamento**: com TAA, a projeção anda menos de um pixel a cada quadro
  (`taa::jitter`, Halton 2,3 com 8 posições; `taa::jitterProjection`).
- **Vetores de movimento**: o `lit.frag` grava num segundo alvo (RG16F) quanto cada pixel
  andou na tela desde o quadro anterior, com as matrizes sem deslocamento: a do modelo no
  quadro anterior (guardada por entidade) e, em malhas com skin, as juntas do quadro
  anterior. Assim o personagem andando e os objetos da física não deixam rastro. O céu
  é reprojetado só pela câmera.
- **Resolução** (`taa.frag`): o histórico é lido com Catmull-Rom (não borra a cada
  quadro) no ponto reprojetado. Usa o movimento do pixel mais próximo da câmera na
  vizinhança 3×3, para as bordas acompanharem o objeto. Depois o histórico é recortado à
  média ± 1,25 desvio da vizinhança em YCoCg, o que evita fantasmas quando algo aparece
  ou some. Mistura 10% do quadro atual (até 35% com movimento rápido), em cores
  comprimidas por `1/(1 + luminância)`, para brilhos fortes não piscarem.
- O resultado vai para um de dois históricos (alternados) e é copiado de volta para o HDR;
  profundidade de campo, bloom e composição seguem dele. O alfa (profundidade de campo)
  passa direto.
- **Histórico zerado** ao mudar o tamanho da imagem, ao ligar o TAA e em cortes de
  câmera (`taa::isCameraCut`: salto de mais de 2 m ou giro de mais de ~15° num quadro).
- O pontilhado que esmaece quem tapa o jogador muda a cada quadro com TAA, e a média vira
  uma transparência lisa.
- Precisa ler a profundidade e de RGBA16F, como a névoa volumétrica; sem isso, usa FXAA.

### Profundidade de campo

`Environment::depthOfField` (`izi/render/DepthOfField.h`). Pensada para 2.5D: o desfoque
cresce com a distância do foco, como numa lente, e cada camada multiplica o seu. No
padrão, a **Área de jogo** fica sempre nítida (multiplicador 0) e o primeiro plano, o
fundo e o horizonte desfocam conforme a distância.

- **Foco**: a distância escolhida, ou (automático) o centro do alvo da câmera. Sem alvo,
  como na câmera do editor, onde o centro da tela cruza o plano de jogo (Y = 0).
- **Círculo de confusão** (`dof::circleOfConfusion`): `(d − foco) / d` fora da faixa
  nítida, de −1 (à frente) a 1 (no infinito). O `lit.frag` grava esse valor, vezes o
  multiplicador da camada da entidade (ou do ancestral mais próximo que tem camada), no
  alfa do HDR; o céu grava o multiplicador do horizonte.
- **Etapas** (meia resolução): `dof_prepare` reduz a cena e converte o círculo em pixels
  (o pixel mais à frente do bloco 2×2 decide, para as bordas nítidas não herdarem o
  desfoque do fundo); `dof_tiles` guarda o maior raio à frente por bloco de 8×8;
  `dof_blur` coleta 64 amostras numa espiral de Vogel com raio igual ao do pixel ou ao do
  primeiro plano por perto; `dof_apply` mistura sobre a cena pelo alfa.
- **Coleta**: uma amostra entra se o desfoque dela alcança o pixel; quem não alcança é
  trocado pela cor do próprio pixel, então a proporção nas bordas fica certa. Atrás de um
  pixel em foco, o fundo não vaza por cima dele; no primeiro plano desfocado, o fundo
  aparece pelas bordas (o desfoque fica meio transparente, como numa lente).
- Os raios do painel são pixels numa tela de 1080 linhas (até 32) e escalam com a
  resolução. Precisa do HDR em RGBA16F; sem ele, fica desligada com um aviso no painel.

### Luz indireta (sondas de luz)

`LightProbeVolumeComponent` (chave `lightProbes`) e `izi/render/LightProbes.h`. Uma caixa
alinhada ao mundo, centrada na entidade, com uma grade de sondas (`probes::gridFor`: pelo
menos 2 e no máximo 64 por eixo). Cada sonda guarda a irradiância em harmônicos esféricos
de ordem 1 (`probes::ShL1`, 4 coeficientes por cor, já divididos por π como os do céu).

- **Assar** (`editor/src/GiBaker.cpp`): o inspetor pede, e a cada quadro do editor o
  `GiBaker` captura algumas sondas (lotes de 4, ~45 ms por quadro).
  `SceneRenderer::captureLightProbes` desenha a cena nas 6 direções (faces de 90° de
  32×32, `probes::faceBasis`) só com a etapa da cena em HDR: sem TAA, desfoque, névoa
  volumétrica nem pós. Ficam de fora objetos com esqueleto, personagens e corpos
  dinâmicos ou cinemáticos (eles recebem a luz, mas não a bloqueiam). O sol usa um mapa
  de sombra que cobre o volume e uma margem. As faces voltam por um transfer buffer
  (espera a GPU) e `probes::addFace` projeta cada pixel com o ângulo sólido dele; o
  brilho é limitado a 50 (o disco do sol já ilumina direto).
- **Rebatidas**: a primeira enxerga só a luz direta e o céu; cada uma a mais é capturada
  com as sondas da anterior ligadas (texturas próprias da captura). No fim, o `.izgi`
  vai para `luz/<cena>.izgi` (`probes::save`: cabeçalho, grade e floats) e o campo
  `data` do componente aponta para ele (com desfazer).
- **No jogo**: o renderer usa o primeiro volume da cena que tem `data`, recarrega quando o
  arquivo muda (checado a cada segundo, como a LUT) e envia três texturas 3D RGBA16F, uma
  por cor (rgba = c0..c3). O `lit.frag` lê com filtro trilinear do hardware num ponto
  afastado 0,35 célula ao longo da normal (sondas dentro da parede não escurecem a
  superfície) e troca a luz difusa do céu pela das sondas, esmaecendo até meia célula
  para fora da grade. Onde a luz indireta é mais fraca que a do céu, os reflexos do céu
  também perdem força (**Oclusão dos reflexos**).
- O inspetor avisa quando o volume mudou depois de assado (a grade do arquivo não bate) e
  quando o arquivo sumiu. A exportação copia o projeto inteiro, então o `.izgi` vai junto.

### Recarregar shaders

Os shaders ficam em `engine/shaders` (GLSL) e são compilados para SPIR-V em
`bin/shaders` na hora do build. O `ShaderReloader` (`render/ShaderReloader.h`) deixa
mudá-los com a engine aberta:

1. A cada 0,4 s, ele vê a data dos `.vert`, `.frag` e `.glsl`. Uma mudança espera 0,2 s
   sem novas gravações, porque muitos editores salvam em mais de um passo.
2. `shaders::stagesAffectedBy` acha os estágios afetados seguindo os `#include`. Mudar
   `common.glsl` recompila todos que o usam, direta ou indiretamente.
3. O compilador do build (glslangValidator ou glslc) roda num processo à parte
   (`SDL_CreateProcess`), fora da thread principal, e grava `x.frag.spv.novo`.
4. Os que compilaram trocam o `.spv`. `SceneRenderer::reloadPipelines` cria todos os
   pipelines de novo; se algum falhar, os antigos continuam.
5. Um erro não troca nada. A mensagem (`lit.frag:42: 'foo' : undeclared identifier`)
   vai para o Console, e a barra de status do editor fica vermelha até ser corrigido.

O editor recarrega sozinho. **Executar → Recompilar shaders** (Ctrl+Shift+R) refaz
todos. O player recarrega em modo de desenvolvimento (aberto com uma cena). A pasta dos
fontes e o compilador são gravados no build. Numa cópia sem eles, como o jogo exportado,
a recarga fica desligada e o menu diz o motivo.

## Profiler

`core/Profiler.h` mede o tempo de CPU por zonas. `IZI_PROFILE("Nome")` abre uma zona que
fecha no fim do bloco. As zonas podem ser aninhadas.

- `Application` chama `profiler::beginFrame()` no começo de cada volta do laço. Só a
  thread que chama `beginFrame` grava; nas outras (e nos testes sem `beginFrame`) a macro
  não faz nada.
- O histórico guarda os últimos 300 quadros, com até 4096 zonas cada. Os nomes ficam
  como ponteiros: use literais ou `profiler::intern()`. Cada script entra com o caminho
  do arquivo (`scripts/jogador.lua`).
- Zonas já marcadas:
  - laço: Eventos, Atualizar, Passo fixo, Atualizar (fim), Esperar GPU e vsync,
    Desenhar, Enviar à GPU;
  - cena: scripts (por arquivo), física, personagens, gatilhos, animação, câmeras;
  - render: cada etapa do `SceneRenderer`.
- `summarize` junta as chamadas repetidas de um quadro numa árvore (total, tempo próprio,
  vezes). `averageZones` faz a média de vários quadros, e `frameStats` calcula média,
  mínimo, máximo e o "1% mais lento".
- `toTraceJson` gera o formato Trace Event, que o [Perfetto](https://ui.perfetto.dev) e o
  `chrome://tracing` abrem.

O SDL3 GPU não tem consultas de tempo (*timestamp queries*). Com
`SceneRenderer::setGpuTiming(true)`, cada etapa (sombras, cena, névoa, bloom, composição)
grava num command buffer próprio. Ele é enviado com fence, e a CPU espera a GPU terminar.
O tempo dessa espera, com a GPU parada antes da primeira etapa, é o tempo da etapa. Isso
deixa o quadro mais lento, então só fica ligado quando pedido. Os números servem para
comparar etapas, não para medir o quadro inteiro. Quando o destino é a janela (o jogo
exportado), a composição fica no command buffer do quadro e não é medida.

No editor, a janela **Profiler** (Janela → Profiler, ou clique no FPS da barra de
status) tem:

- o gráfico dos últimos quadros, empilhado pelas zonas de primeiro nível;
- a linha do tempo do quadro escolhido;
- a árvore de zonas (média de 120 quadros ou só o quadro escolhido);
- as etapas da GPU e os contadores (objetos desenhados, cortados, nas sombras, luzes).

**Salvar captura** grava em `perfil/` dentro do projeto. A pasta fica fora da exportação
e do git. No jogo, **F3** mostra um painel de desempenho no canto e **F4** liga a medição
da GPU.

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
- [x] Câmera com suavização e antecipação
- [x] Camadas de profundidade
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
- [x] Prefabs ligados (instâncias com sobrescritas que acompanham o arquivo)
- [x] Recarga automática de shaders

### Fase 4: Visual realista
- [x] Sombras do sol ajustadas à câmera
- [x] Sombras de luzes locais (spots e pontuais, num atlas)
- [x] Luzes pontuais
- [x] Luzes spot (cone com borda suave, gizmo no editor, controle por script)
- [x] Forward+ por clusters para muitas luzes; guardar sombras de luzes paradas entre quadros
- [x] Luz do céu (IBL): panorama HDR ou céu procedural, difusa em harmônicos esféricos e reflexos pré-filtrados
- [ ] Sondas de reflexo locais (interiores não refletirem o céu)
- [x] Neblina volumétrica e feixes de luz (sol e luzes locais, com sombras)
- [x] Iluminação global: volume de sondas de luz assado no editor (rebatidas, sangramento de cor)
- [ ] Iluminação global dinâmica (DDGI) para luz que muda durante o jogo
- [x] HDR, bloom, ACES, vinheta, FXAA
- [x] Correção de cor: balanço de branco, contraste, saturação, tons e LUT `.cube`
- [x] Profundidade de campo por camada
- [x] Antisserrilhado temporal (TAA) com vetores de movimento por objeto

### Fase 5: Física, animação e jogo
- [x] Mundo 3D com Z para cima e movimento livre em X, Y e Z (migração das cenas antigas)
- [x] Física 3D com Jolt: caixas, esferas, cápsulas, formas compostas, pilhas, raycast
- [x] Personagem 3D: rampas, degraus, plataformas móveis, empurrar objetos
- [x] Câmera cinematográfica: zona morta, profundidade parcial, mira, balanço de mão
- [x] Zonas de câmera (seguir, fixa, trilho) com mistura suave entre tomadas
- [x] Colisão da câmera com o cenário e oclusão do jogador (recortar ou esmaecer)
- [x] Trilhos com curvas (spline) e tomadas acionadas por script (com tremor de câmera)
- [x] Juntas (cordas, pontes, alavancas), sensores e gatilhos com eventos
- [x] Skinning na GPU, clipes glTF e transição entre eles
- [x] Máquina de estados de animação editável, eventos de animação, IK de pés
- [ ] IK de mãos (alcançar e segurar objetos)
- [x] Scripts de jogo em Lua 5.4 com recarga automática, propriedades no inspetor e isolamento
- [x] Editor de código Lua no editor: realce, erros na linha, autocompletar da API, busca
- [x] Eventos de colisão e gatilhos para scripts (onTouch, áreas), corrotinas de espera
- [x] Controles (gamepad) com zona morta e analógico proporcional
- [x] Áudio: WAV/Ogg, mixer com grupos, som posicional 3D, sons do personagem
- [x] Áudio: streaming de músicas longas, reverb por zona, efeitos por camada
- [x] Remapeamento de controles (ações nomeadas em vez de teclas fixas)
- [x] Gameplay framework: Actor, Pawn, Character, PlayerController/AIController, GameMode e PlayerStart
- [ ] Streaming de níveis por segmentos em X

### Fase 6: Produção
- [x] Profiler de CPU e GPU no editor (e painel F3 no jogo)
- [x] Recarregar shaders com a engine aberta (erro mantém a versão anterior)
- [x] Empacotamento de builds do jogo (Arquivo → Exportar jogo)
- [x] Build para Windows 10/11 (MSVC, no CI)
