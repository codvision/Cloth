# Gameplay framework: Actor, Pawn, Controller, Character e GameMode

Camada de gameplay da IziEngine sobre o ECS. Não é um segundo sistema de objetos: um
**Actor é uma entidade EnTT comum** com o componente `ActorComponent` (o tipo dela), e as
classes C++ (`Actor`, `Pawn`, `Character`...) são **handles** leves que apontam para essa
entidade. Tudo que a engine já fazia (física Jolt, entrada, câmera, animação, scripts Lua,
prefabs, editor) continua igual e é reaproveitado.

Código: `engine/include/izi/gameplay/` e `engine/src/gameplay/` (no `izi::core`: sem
janela nem GPU, testado em `tests/test_gameplay.cpp`).

## Visão geral

```
GameMode (configuração da cena)        GameWorld (um por partida, criado no beginPlay)
   │ cria o jogador no PlayerStart        │ ciclo de vida, spawn/destroy, posse, IA
   ▼                                      ▼
PlayerController ──possui──► PlayerCharacter ◄── Character ◄── Pawn ◄── Actor
AIController     ──possui──► Character (NPC)
       │                          │
  comando (PawnCommand)      CharacterControllerComponent → CharacterVirtual do Jolt
```

| Tipo | Componentes (na entidade) | Papel |
|---|---|---|
| `Actor` | `ActorComponent` | Qualquer objeto de gameplay com tipo e ciclo de vida |
| `Pawn` | + `PawnComponent` | Pode ser controlado; recebe um `PawnCommand` por quadro |
| `Character` | + `CapsuleColliderComponent`, `CharacterControllerComponent`, `LayerComponent` | Pawn com o personagem físico do Jolt (rampas, degraus, plataformas, pulo) |
| `PlayerCharacter` | igual ao Character, `autoPossess = Player` | O personagem do jogador |
| `PlayerController` | `ControllerComponent{kind = Player}` | Traduz as ações do mapa de controles em comandos |
| `AIController` | `ControllerComponent{kind = AI}` | Comandos por código: `setMove`, `moveTo`, `jump`, `setSprint` |
| `PlayerStart` | `PlayerStartComponent` | Onde o GameMode cria o jogador |

Durante o jogo, a engine acrescenta componentes de estado que **não vão para o arquivo**:
`ActorStateComponent`, `PawnStateComponent` (dono e comando), `ControllerStateComponent`
(Pawn possuído e estado da IA), `PendingDestroyComponent`.

## Actor: handle seguro

```cpp
#include <izi/gameplay/GameWorld.h>

Actor crate = createActor(scene, "Actor", {.name = "Caixa", .position = {0, 5, 2}});
crate.add<BoxColliderComponent>();          // componentes ECS de sempre
crate.setPosition({1, 0, 0});
Actor same = Actor::of(scene, crate.id());   // por UUID, handle ou Entity
```

O handle guarda um `weak_ptr` para a vida da cena, a "geração" da cena, o `entt::entity`
e o UUID. `valid()` só é verdadeiro se tudo bate. Assim, ele vira inválido (sem ponteiro
pendurado) quando:

- a entidade é destruída, mesmo que o EnTT reaproveite o índice;
- a cena é limpa (`clear`) ou outra cena é carregada por cima (`fromString`, `load`);
- o objeto `Scene` é destruído.

Com handle inválido, as leituras devolvem valores vazios e as escritas não fazem nada;
`id()` continua legível para mensagens de erro. `get<T>()` exige um handle válido (como
`Entity::get`); use `tryGet<T>()` quando não tiver certeza.

Os "subtipos" são wrappers com `from()` que verificam os componentes:

```cpp
if (Character hero = Character::from(actor)) {
    hero.velocity(); hero.grounded(); hero.mode(); hero.launch(8.0f);
}
```

## Ciclo de vida

Cada Actor com um **comportamento** C++ (`ActorBehavior`) recebe, nesta ordem e no
máximo uma vez por vida:

```
onSpawn → beginPlay → (tick, fixedTick, lateTick)* → endPlay(Destroyed | EndOfPlay)
```

- Actors que já estavam na cena: **todos** os `onSpawn` antes do primeiro `beginPlay`
  (um pode procurar o outro no `beginPlay`). Depois disso, a posse automática e o GameMode
  rodam, e só então os `beginPlay`.
- `tick` roda no `Scene::update` (depois da entrada, antes do personagem), `fixedTick` no
  passo fixo (depois dos scripts, antes da física), `lateTick` depois da física e antes da
  câmera. As flags `tick`, `fixedTick` e `lateTick` do `ActorComponent` desligam cada um.
- A ordem entre Actors é a ordem em que entraram no jogo: determinística.
- **Spawn durante um callback**: o novo Actor recebe `onSpawn` + `beginPlay` na hora; a
  etapa em curso itera uma cópia da lista, então ele só recebe `tick` a partir da próxima.
- **Destroy durante um callback** (ou dentro de qualquer etapa da cena): o Actor fica com
  destruição pendente, não recebe mais callbacks, e é destruído no fim da etapa (com
  `endPlay(Destroyed)`). Fora de etapas, `destroy` é imediato.
- `endPlay(EndOfPlay)` quando o jogo para (parar no editor, trocar de cena, fechar).

Registrando um tipo com comportamento:

```cpp
struct Porta : ActorBehavior {
    void beginPlay(const Actor& self) override { aberta = false; }
    void tick(const Actor& self, float dt) override { /* ... */ }
    bool aberta = false;
};

ActorType type;
type.name = "Porta";
type.parent = "Actor";
type.setup = [](const Actor& a, std::string& error) {   // componentes do tipo
    a.add<BoxColliderComponent>();
    return true;                                       // false + error = spawn falha
};
type.behavior = [] { return std::make_unique<Porta>(); };
scene.actorTypes().add(std::move(type));

Actor porta = scene.world()->spawn("Porta", {.position = {3, 0, 0}});
scene.world()->behaviorAs<Porta>(porta)->aberta = true;
```

Regras do registro: tipos embutidos não podem ser substituídos; o pai precisa existir;
ciclos são recusados. A montagem roda do tipo mais básico ao mais derivado. **O spawn é
atômico**: tipo desconhecido, pai inexistente, montagem que falha ou personagem físico com
pai → a entidade é apagada e o spawn devolve um Actor vazio com o motivo em `error`.

Entidades que já tinham `ActorComponent` com um tipo que não está registrado continuam
funcionando como Actors simples (um aviso é escrito no log).

`spawnPrefab("prefabs/x.izprefab", params)` cria um prefab do projeto como Actor (a raiz
vira o Actor; prefabs com mais de uma raiz são recusados).

## Pawn e Controllers

```cpp
GameWorld& world = *scene.world();
PlayerController pc = world.playerController();
Pawn pawn = pc.pawn();
std::string why;
if (!pc.possess(otherPawn, &why)) log::warn("{}", why);
pc.unpossess();
```

- Um Pawn tem **no máximo um dono**; possuir um Pawn que já tem dono é recusado (solte
  antes). Possuir outro Pawn solta o anterior.
- `PawnComponent::accept` limita quem pode possuir (qualquer um, só jogador, só IA).
- `PawnComponent::autoPossess`: `Player` (o controlador do jogador assume no início, se
  estiver livre) ou `AI` (ganha um `AIController` próprio).
- Pawn destruído enquanto possuído: o controlador fica livre. Controlador destruído: o
  Pawn fica sem dono e o comando zera (ele para). Ligações penduradas são reparadas a cada
  quadro.
- Eventos: `ActorBehavior::onPossessed/onUnpossessed` (no Pawn) e `onPossess/onUnpossess`
  (no controlador); nos scripts Lua, as funções de mesmo nome.
- Ao possuir, um PlayerController com `followCamera` faz a câmera principal seguir o novo
  Pawn (se ela seguia o Pawn anterior, um PlayerStart ou nada), com corte seco.

**PlayerController**: a cada quadro lê as ações do mapa de controles do projeto
(`ControllerComponent::actions`: direita, esquerda, frente, trás, pular, correr, interagir;
cada uma é o nome de uma ação do mapa) e monta o `PawnCommand`. O movimento é relativo à
câmera, como sempre foi. A ação `correr` não é embutida: crie-a no projeto (a demo tem
`correr` em Shift esquerdo / analógico esquerdo pressionado).

**AIController**: `setMove({x, y})` (direção no mundo), `setSprint(bool)`, `jump()` (um
pulo), `moveTo({x, y, z}, raio)` (anda em **linha reta** até o ponto; `moveStatus()` diz
`Moving` / `Arrived`) e `stop()`. Não há navegação nem desvio de obstáculos (fora do
escopo).

`PawnCommand` também carrega `interactPressed/interactHeld`; a engine não tem sistema de
interação, então eles só ficam disponíveis para os comportamentos e scripts (`e:command()`).

## Character

O `Character` não tem física própria: usa o mesmo `CharacterControllerComponent` (Jolt
`CharacterVirtual`) dos personagens que já existiam. Rampas (`maxSlope`), degraus
(`stepHeight`), plataformas móveis, empurrar objetos, coyote time, buffer e altura variável
de pulo valem para os dois.

Novidades do controlador, para todos os personagens:

- `sprintSpeed` (velocidade correndo) e `groundDeceleration` (frenagem sem comando). Cenas
  antigas sem esses campos carregam com `groundDeceleration = groundAcceleration` (o
  comportamento de antes) e `sprintSpeed = 1,6 × runSpeed`.
- Estado exposto em `CharacterStateComponent`: `mode` (`Idle`, `Walking`, `Sprinting`,
  `Jumping`, `Falling`), `sprinting`, `desiredDirection`, além do que já havia (velocidade,
  chão, pulos, pousos).

Com `PawnComponent`, o personagem obedece **só** ao comando do dono. Sem `PawnComponent`
(cenas antigas), a opção "Jogador" (`playerControlled`) continua lendo a entrada direto.

A animação continua com a máquina de estados de sempre (parâmetros `speed`, `grounded`...
alimentados pelo personagem). Gatilhos com "Dispara com: Jogador" aceitam o personagem
antigo com "Jogador" ligado **ou** qualquer Pawn possuído por um PlayerController.

## GameMode e PlayerStart

`scene.gameMode()` (salvo no arquivo da cena, campo `gameMode`; painel **Ambiente → Jogo
(GameMode)** no editor):

| Campo | Padrão | O que faz |
|---|---|---|
| `policy` | `Auto` | `Auto`: usa o Pawn do jogador que já estiver na cena; se não houver e existir um PlayerStart, cria o Pawn padrão lá. `AtPlayerStart`: sempre cria um novo (na origem, com aviso, se não houver início). `Disabled`: nunca cria |
| `defaultPawn` | `PlayerCharacter` | Tipo do Pawn criado |
| `defaultPawnPrefab` | vazio | Prefab do projeto no lugar do tipo (renomear/mover o arquivo atualiza a referência) |
| `playerController` | `PlayerController` | Tipo do controlador criado quando a cena não tem um |
| `startTag` | vazio | Usa só o PlayerStart com esta marca |

Cenas antigas (personagem com "Jogador" e sem Pawn, ou sem jogador nenhum) não ganham nada
novo no modo `Auto`. O GameMode roda uma vez por partida: chamar `beginPlay` de novo não
cria um segundo jogador, e jogar de novo sem restaurar a cena reaproveita o que ficou.

## Editor

- **Criar**: Actor, Personagem do jogador (com corpo provisório), Personagem com IA,
  Início do jogador, Controlador do jogador, Controlador de IA.
- **Inspetor**: componentes Actor (tipo e ticks), Pawn (possuir sozinho, aceita),
  Controlador (tipo, Pawn inicial, câmera, ações do mapa de controles) e Início do jogador
  (ativo, marca). Durante o jogo mostram quem controla quem e o modo de movimento.
- Os componentes novos entram no desfazer, copiar/colar, prefabs (inclusive o Pawn
  inicial do controlador, remapeado para a cópia) e duplicar.

## Lua

Veja [SCRIPTS.md](SCRIPTS.md#gameplay-actors-pawns-e-controladores):
`scene.spawn("Tipo", x, y, z)`, `scene.player()`, `scene.playerController()`,
`e:actorType()`, `e:isA(tipo)`, `e:controller()`, `e:pawn()`, `e:possess(pawn)`,
`e:unpossess()`, `e:moveTo(x, y [, raio])`, `e:setMove(x, y)`, `e:stopMove()`, `e:jump()`,
`e:setSprint(bool)`, `e:moveStatus()`, `e:movementMode()`, `e:command()`, e os eventos
`onPossessed`, `onUnpossessed`, `onPossess`, `onUnpossess`.

## Fora do escopo (não implementado)

Multiplayer/replicação, árvores de comportamento e navegação (o `moveTo` é em linha reta),
veículos, parkour, IK de interação, scripting visual, editor de blueprint de animação,
habilidades/inventário/combate. Agachar e olhar com o analógico também não existem: o
personagem não tem cápsula variável nem câmera controlada pelo jogador.
