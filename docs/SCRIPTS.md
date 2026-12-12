# Scripts de jogo (Lua)

A lógica de jogo da IziEngine é escrita em **Lua 5.4**. Um script dá comportamento a uma
entidade, como uma plataforma que se move, uma moeda, uma porta, um inimigo ou um
gatilho de diálogo. O personagem, a câmera, a física (Jolt, 3D) e o áudio continuam no núcleo C++.
O script cuida das regras da sua fase.

## Começo rápido

1. Selecione uma entidade e clique em **Adicionar componente → Script**.
2. Clique no **+** ao lado de "Arquivo". O editor cria `scripts/<NomeDaEntidade>.lua` a
   partir de um modelo e o abre na janela **Código**.
3. Escreva o comportamento, salve (**Ctrl+S**) e aperte **F5**.

Com o jogo rodando, **salvar o arquivo recarrega o script na hora**. As instâncias
mantêm o estado (`self.qualquerCoisa`) e passam a usar o código novo. Se o script tinha
parado por erro, ele volta a rodar.

Também dá para arrastar um `.lua` do painel Assets para uma entidade, na hierarquia ou
na cena.

## A janela Código

Os scripts abrem numa aba ao lado da Cena (clique duplo num `.lua` no Assets, ou o botão
de código no inspetor do componente Script). Ela tem:

- **Realce de Lua**, números de linha, guias de recuo e o par de parênteses destacado.
- **Recuo automático**: Enter depois de `function`, `then`, `do` ou `{` recua a linha nova;
  digitar `end`, `else` ou `}` volta um nível.
- **Erros na linha**: um erro de sintaxe aparece sublinhado em vermelho enquanto você
  digita. Com o jogo rodando, o erro que parou um script marca a linha também. A barra de
  baixo explica em português ("tentou usar um campo de algo que é nil...") e leva até ela.
  No Console, clicar numa mensagem com `scripts/x.lua:12` abre o arquivo na linha 12.
- **Autocompletar**: depois de `scene.`, `input.`, `log.`, `math.` ou `self.entity:` a lista
  aparece sozinha. **Ctrl+Espaço** pede a lista em qualquer lugar. ↑/↓ escolhem; Enter ou
  Tab aceitam. Uma função entra com os parênteses. A lista também traz as variáveis e os
  campos de `self` do próprio arquivo.
- **Ajuda**: passe o mouse num nome da API (`scene.raycast`, `e:setVelocity`...) para ver os
  parâmetros e o que ele faz.
- **Salvar com o jogo rodando** recarrega o script na hora.
- Se o arquivo mudar fora do editor, a aba recarrega. Se você também tinha alterações, ela
  pergunta qual versão manter.

| Atalho | Ação |
|---|---|
| Ctrl+S | Salvar |
| Ctrl+Z / Ctrl+Y | Desfazer / refazer (do texto) |
| Ctrl+F / Ctrl+H | Buscar / buscar e trocar (F3 e Shift+F3 andam entre as ocorrências) |
| Ctrl+G | Ir para a linha |
| Ctrl+/ (ou Ctrl+;) | Comentar ou descomentar as linhas |
| Ctrl+D | Duplicar a linha (ou o trecho selecionado) |
| Ctrl+Shift+K | Apagar a linha |
| Alt+↑ / Alt+↓ | Mover as linhas |
| Tab / Shift+Tab | Recuar / desfazer o recuo das linhas selecionadas |
| Ctrl+Espaço | Sugestões |
| Ctrl+W | Fechar a aba |
| Ctrl+roda, Ctrl+= / Ctrl+- | Tamanho da letra |

Prefere outro programa (VS Code, Notepad++)? Desmarque **Editar → Preferências → Scripts →
Editar scripts na janela Código**. Os scripts passam a abrir no programa padrão do
Windows, e salvar lá também recarrega o jogo.

## Formato de um script

```lua
local Porta = {
    -- Propriedades: aparecem no inspetor e podem mudar em cada entidade.
    properties = {
        altura = 3.0,        -- número decimal
        vezes = 2,           -- número inteiro
        trancada = false,    -- caixa de marcar
        chave = "Chave azul" -- texto
    },
}

function Porta:start()        -- uma vez, antes do primeiro update
    self.x, self.y, self.z = self.entity:position()
end

function Porta:update(dt)     -- a cada passo fixo (60 por segundo); dt em segundos
end

function Porta:onDestroy()    -- antes de a entidade sumir (ou ao parar o jogo)
end

function Porta:onReload()     -- depois de uma recarga do arquivo (opcional)
end

return Porta
```

- Cada entidade com o script ganha a própria instância, `self`.
- `self.entity` é a entidade. As propriedades viram campos: `self.altura`.
- Os valores ajustados no inspetor ficam **laranja**. O **x** ao lado volta ao valor do
  script.
- Variáveis `local` fora das funções são compartilhadas por todas as instâncias daquele
  script. A `moeda.lua` da demo conta as moedas assim.

## Eventos: toques e gatilhos

A engine chama estas funções quando algo acontece na física. Escreva só as que usar.

```lua
function Caixa:onTouch(outro)      -- encostou em algo: chão, parede, caixa, personagem
end
function Caixa:onTouchEnd(outro)   -- deixou de encostar
end

function Area:onEnter(outro)       -- no gatilho: alguém entrou na caixa dele
end
function Area:onExit(outro)        -- no gatilho: alguém saiu
end

function Jogador:onTriggerEnter(area)  -- esta entidade entrou num gatilho
end
function Jogador:onTriggerExit(area)   -- saiu de um gatilho
end

function Corda:onJointBreak(outro) -- a junta desta entidade arrebentou
end

function Heroi:onPossessed(controlador)   -- este Pawn ganhou um dono (jogador ou IA)
end
function Heroi:onUnpossessed(controlador) -- perdeu o dono
end
function Controle:onPossess(pawn)         -- este controlador assumiu um Pawn
end
function Controle:onUnpossess(pawn)       -- soltou o Pawn
end

function Heroi:onAnimationEvent(nome) -- o clipe passou por um evento (janela Animação)
end
```

Uma alavanca que abre uma porta quando o jogador a empurra até o fim:

```lua
local Alavanca = { properties = { porta = "Porta" } }

function Alavanca:update(dt)
    if not self.aberta and self.entity:jointAngle() > 35 then
        self.aberta = true
        scene.find(self.porta):script():abrir()
    end
end

return Alavanca
```

- `outro` e `area` são entidades: `outro:name()`, `outro == scene.find("Jogador")`.
- **onTouch** vale para corpos físicos (colisores, com ou sem Corpo físico) e
  personagens. Chega uma vez por contato, mesmo que a caixa fique parada no chão.
  Quando um personagem anda, ele também recebe `onTouch` do chão em que pisa.
- **Gatilho** é um componente (**Criar → Gatilho** ou **Adicionar componente →
  Gatilho**): uma caixa invisível que não bloqueia nada. No inspetor:
  - **Dispara com:** Jogador, Personagens ou Tudo que se move (inclui corpos dinâmicos
    e cinemáticos).
  - **Só uma vez:** dispara apenas na primeira entrada (pontos de controle, cenas,
    armadilhas de um uso).
- A caixa do gatilho aparece em verde na cena e acende durante o jogo enquanto há
  alguém dentro. Ela cresce com a escala da entidade, como os colisores.
- Ao criar um script numa entidade com Gatilho (**+** no componente Script), o texto
  inicial já vem com `onEnter` e `onExit`.
- Os eventos chegam no passo seguinte ao da física, antes do `update`. Um evento pode
  apagar entidades: o resto dos eventos continua.
- **onJointBreak(outro)** chega no script da entidade com Junta quando ela arrebenta
  (passou da força **Arrebenta com**) ou quando um script chama `e:breakJoint()`.
  `outro` é o corpo que estava preso, ou `nil` se era o mundo.
- **onAnimationEvent(nome)** chega quando um clipe passa por um evento marcado na janela
  **Animação** (um passo, o golpe de uma espada). Vai para o script da entidade do
  animador ou, se ela não tiver script, do ancestral mais próximo que tiver. Assim o
  script do jogador recebe os eventos do modelo filho.
- Para perguntar em vez de esperar o evento:
  - `e:touching()` devolve a lista do que está encostado agora.
  - `e:isTouching(outra)` diz se está encostada na outra.
  - `area:inside()` devolve quem está dentro do gatilho.

## Esperar sem travar o jogo: `spawn` e `wait`

`spawn(função)` roda a função em paralelo com o resto do jogo. Dentro dela,
`wait(segundos)` pausa só aquela função:

```lua
function Porta:onEnter(jogador)
    spawn(function()
        log.info("A porta vai abrir...")
        wait(1.5)
        for passo = 1, 30 do       -- sobe 3 m em meio segundo
            self.entity:move(0, 0, 0.1)
            wait()                 -- sem número: espera o próximo passo
        end
    end)
end
```

- `spawn` devolve um número. `cancel(numero)` para aquela espera.
- As corrotinas são da entidade que as criou: param sozinhas quando ela é excluída ou
  quando o script dela dá erro.
- O tempo de `wait` é o do jogo: com o jogo pausado, a espera também para.
- `wait()` fora de `spawn` dá erro. Nas funções `start`, `update` e nos eventos, use
  `spawn(function() ... end)` para esperar.

## Erros

Um erro aparece no **Console** com o arquivo, a linha e a pilha de chamadas:

```
Script 'scripts/porta.lua' em 'Porta 2' parou: scripts/porta.lua:14: attempt to index a nil value (local 'alvo')
```

Só a instância com erro para. O resto do jogo continua. Corrija o arquivo e salve: ele
volta sozinho. Um laço infinito também é interrompido, com a mensagem "passou do limite
de instruções".

## Referência

Convenções:

- Vetores entram e saem como números soltos: `local x, y, z = e:position()`.
- Ângulos em graus, distâncias em metros, tempo em segundos.
- Eixos: **Z é a altura** (para cima), **X é lateral** (direita na câmera padrão) e
  **Y é a profundidade** (para dentro da cena). O jogador anda livre em X e Y e pula em Z.

### Entidade (`self.entity`, `scene.find(...)`)

| Método | O que faz |
|---|---|
| `e:name()`, `e:setName(texto)` | Nome |
| `e:id()` | UUID em texto (estável entre execuções) |
| `e:valid()` | `false` se a entidade foi excluída |
| `e:position()`, `e:setPosition(x, y [, z])` | Posição local (igual à do mundo se não tiver pai). Sem `z`, mantém a altura |
| `e:worldPosition()` | Posição no mundo |
| `e:move(dx [, dy [, dz]])` | Soma à posição |
| `e:rotation()`, `e:setRotation(z)` ou `e:setRotation(x, y, z)` | Rotação em graus. Só `z`: gira em torno da vertical |
| `e:scale()`, `e:setScale(s)` ou `e:setScale(x, y, z)` | Escala |
| `e:velocity()`, `e:setVelocity(vx, vy [, vz])` | Velocidade (3 valores) de um corpo dinâmico ou do personagem. Sem `vz`, mantém a vertical. `vz` positivo no personagem funciona como um trampolim |
| `e:applyImpulse(ix, iy, iz)` | Impulso (N·s) num corpo dinâmico: empurrões, explosões |
| `e:grounded()` | Personagem apoiado no chão |
| `e:jointAngle()` | Ângulo da dobradiça em graus (0 no começo do jogo) |
| `e:jointForce()` | Força que a junta faz agora, em N |
| `e:jointBroken()` | A junta arrebentou (ou foi solta)? |
| `e:breakJoint()` | Solta a junta: corta a corda, derruba a ponte. Chama `onJointBreak` |
| `e:setMotor(velocidade [, força])` | Motor da dobradiça em graus/s e N·m. Sem força, usa a do inspetor (ou 1000). `setMotor(0)` trava; `setMotor(0, 0)` desliga |
| `e:parent()`, `e:children()`, `e:child(nome)` | Hierarquia (`child` procura em todos os descendentes) |
| `e:destroy()` | Exclui a entidade e os filhos no fim do passo |
| `e:script()` | Instância do script da entidade: `scene.find("Porta"):script():abrir()` |
| `e:has("pointLight")` | Tem o componente? Use os nomes do arquivo de cena |
| `e:color()`, `e:setColor(r, g, b [, a])` | Cor do material |
| `e:emissive()`, `e:setEmissive(intensidade)` | Brilho próprio |
| `e:light()`, `e:setLight(intensidade [, alcance])` | Luz pontual ou spot |
| `e:setSpot(abertura [, centroCheio])` | Ângulos do cone de um spot, em graus a partir do centro |
| `e:setVisible(bool)` | Mostra ou esconde a malha |
| `e:playSound()`, `e:stopSound()` | Toca de novo ou para o componente Som da entidade |
| `e:playAnimation(clipe [, laço])` | Com máquina de estados, vai para o estado com esse nome; se não houver, desliga a máquina e toca o clipe |
| `e:setAnimParam(nome, valor)` | Muda um parâmetro da máquina de estados (número ou `true`/`false`) |
| `e:triggerAnim(nome)` | Liga um gatilho (`atacar`); ele desliga quando uma transição o usa |
| `e:animParam(nome)` | Valor atual de um parâmetro |
| `e:animState()` | Estado atual (ou o clipe tocando, sem máquina de estados) |
| `e:setAnimState(nome)` | Vai direto para um estado, sem esperar condição |
| `e:touching()`, `e:isTouching(outra)` | O que está encostado agora (veja Eventos) |
| `e:inside()` | Num gatilho: lista de quem está dentro da caixa |

Duas referências à mesma entidade são o mesmo objeto. Dá para comparar com `==` e usar
como chave de tabela.

### `scene`

| Função | O que faz |
|---|---|
| `scene.find(nome)` | Primeira entidade com o nome, ou `nil` |
| `scene.findById(id)` | Pelo UUID |
| `scene.create(nome [, x, y, z])` | Entidade vazia |
| `scene.instantiate("prefabs/x.izprefab", x, y [, z])` | Cria um prefab e devolve a raiz |
| `scene.raycast(x1, y1, z1, x2, y2, z2)` | Primeiro colisor no segmento: `{entity, x, y, z, nx, ny, nz, fraction}` ou `nil`. Ignora personagens |
| `scene.time()` | Segundos desde o início do jogo |
| `scene.gravity()`, `scene.setGravity(x, y, z)` | Gravidade dos corpos físicos (padrão `0, 0, -20`) |
| `scene.playSound("sons/x.wav", x, y, z [, volume])` | Som avulso, posicional |

### Gameplay: Actors, Pawns e controladores

Veja [GAMEPLAY.md](GAMEPLAY.md) para os conceitos. Métodos de entidade:

| Método | O que faz |
|---|---|
| `e:actorType()` | Tipo do Actor (`"PlayerCharacter"`, `"Character"`...), ou `nil` se não for um Actor |
| `e:isA(tipo)` | É deste tipo ou de um derivado? (`npc:isA("Pawn")`) |
| `e:controller()` | Pawn: quem o controla agora, ou `nil` |
| `e:pawn()` | Controlador: o Pawn que ele possui, ou `nil` |
| `e:possess(pawn)` | Controlador: assume o Pawn. Devolve `true`, ou `false` e o motivo (já tem dono, não aceita este tipo de controlador...) |
| `e:unpossess()` | Controlador: solta o Pawn |
| `e:moveTo(x, y [, raio])` | Controlador de IA: anda **em linha reta** até o ponto (sem desviar de nada). Raio padrão 0,5 m |
| `e:setMove(x, y)` | Controlador de IA: anda nesta direção do mundo (-1..1) até mudar ou `stopMove()` |
| `e:stopMove()` | Controlador de IA: para |
| `e:jump()` | Controlador de IA: pula uma vez |
| `e:setSprint(bool)` | Controlador de IA: corre (velocidade "Correndo" do personagem) |
| `e:moveStatus()` | Controlador de IA: `"idle"`, `"moving"` ou `"arrived"` |
| `e:movementMode()` | Personagem: `"idle"`, `"walking"`, `"sprinting"`, `"jumping"` ou `"falling"` |
| `e:command()` | Pawn: o comando deste passo: `{moveX, moveY, jump, jumpHeld, sprint, interact, interactHeld}` |

Os métodos de IA dão erro se a entidade não for um controlador de IA.

| Função | O que faz |
|---|---|
| `scene.spawn(tipo [, x, y, z])` | Cria um Actor de um tipo registrado (`"Character"`, `"AIController"`, `"PlayerStart"`...). Só durante o jogo; tipo desconhecido dá erro |
| `scene.player()` | O Pawn do jogador, ou `nil` |
| `scene.playerController()` | O controlador do jogador, ou `nil` |

```lua
-- Um guarda que vai até a porta e avisa quando chega.
local Guarda = {}
function Guarda:start()
    self.npc = scene.spawn("Character", 0, 4, 0)
    self.ia = scene.spawn("AIController")
    assert(self.ia:possess(self.npc))
    self.ia:moveTo(8, 4)
end
function Guarda:update(dt)
    if self.ia:moveStatus() == "arrived" then
        log.info("o guarda chegou")
        self.ia:stopMove()
    end
end
return Guarda
```

### `camera`

Controla a câmera do jogo para cutscenes, portas, chefes e sustos. Enquanto um script
segura a tomada, as zonas de câmera do caminho não trocam nada; `camera.release()`
devolve o controle a elas.

| Função | O que faz |
|---|---|
| `camera.shot(zona [, mistura])` | Usa uma **Zona de câmera** (entidade ou nome) como tomada, até `release`. Marque **Só por script** na zona para ela não valer quando o jogador passar por ela |
| `camera.fixed(x, y, z [, mistura])` | Câmera parada nesse ponto do mundo, olhando para o alvo |
| `camera.target(e)` | Segue outra entidade (um chefe, uma porta); `camera.target(nil)` volta ao alvo da câmera |
| `camera.release([mistura])` | Devolve a câmera às zonas e ao enquadramento normal |
| `camera.shake(força [, duração])` | Treme a câmera; força de 0 a 1, duração em segundos (padrão 0,4) |
| `camera.zone()` | A zona que vale agora, ou `nil` |
| `camera.position()` | Posição da lente: `x, y, z` |
| `camera.scripted()` | `true` enquanto um script segura a tomada |

`mistura` é o tempo de transição em segundos (0 corta seco); sem ela vale o tempo da
zona (ou 0,8 s na câmera fixa).

```lua
local Gatilho = { properties = { porta = "Porta" } }

function Gatilho:onEnter(outro)
    if outro:name() ~= "Jogador" or self.visto then return end
    self.visto = true
    spawn(function()
        camera.shot("Plano da porta", 1.2)
        wait(2.5)
        camera.shake(0.6, 0.5)
        scene.find(self.porta):setPosition(0, 0, 4)
        wait(1)
        camera.release(1.0)
    end)
end

return Gatilho
```

### `input`

| Função | Teclado | Controle |
|---|---|---|
| `input.moveX()` | A/D, ←/→ | analógico esquerdo, direcional |
| `input.moveY()` | W/↑ (+1, para dentro da cena), S/↓ (−1) | analógico esquerdo, direcional |
| `input.jumpPressed()`, `input.jumpHeld()` | Espaço | botão de baixo (A/Cruz) |
| `input.actionPressed()`, `input.actionHeld()` | E | botão da esquerda (X/Quadrado) |

"Pressed" vale para o passo em que o botão foi apertado. Ele não se perde mesmo se o
quadro for mais rápido que o passo fixo.

#### Ações com nome (controles que o jogador pode trocar)

Para um comando novo (correr, atacar, abrir o mapa), crie uma **ação** em
**Janela → Controles do jogo** e pergunte por ela, não pela tecla:

| Função | Responde |
|---|---|
| `input.pressed("atacar")` | `true` no passo em que a ação começou |
| `input.down("atacar")` | `true` enquanto está acionada |
| `input.released("atacar")` | `true` no passo em que terminou |
| `input.value("acelerar")` | 0 a 1 (gatilho ou analógico pela metade dão valores intermediários) |

As ações que já vêm no projeto são `direita`, `esquerda`, `frente`, `tras`, `pular` e
`acao`. O jogador troca as teclas e botões de qualquer ação no menu de pausa do jogo
(**Esc** ou **Start** → **Controles**), e a troca fica salva no computador dele. Um nome
que não existe dá erro com a lista das ações do projeto, para pegar erros de digitação.

```lua
function Heroi:update(dt)
    if input.pressed("atacar") then
        self:golpe()
    end
    local velocidade = input.down("correr") and 12 or 6
end
```

### Outros

- `print(...)` e `log.info/warn/error(...)` aparecem no Console, com arquivo e linha.
- `require("scripts/util")` carrega um módulo do projeto, uma vez só.
- `spawn(função, ...)`, `wait([segundos])` e `cancel(numero)`: veja "Esperar sem travar
  o jogo".
- Extras de `math`: `math.clamp(v, min, max)`, `math.lerp(a, b, t)`, `math.sign(v)`,
  `math.approach(atual, alvo, passo)`.
- Bibliotecas padrão disponíveis: `string`, `table`, `math`, `utf8` e `coroutine`. Não há
  `io` nem `os`: um script não mexe em arquivos nem no sistema. `load` aceita apenas
  texto.

## Exemplos da demo

| Arquivo | Onde | O que mostra |
|---|---|---|
| `scripts/plataforma_movel.lua` | Plataforma 2 (corpo cinemático) | Movimento por seno (lateral ou em Z). A plataforma carrega o jogador |
| `scripts/moeda.lua` | Moedas (com Gatilho "Só uma vez") | Girar em Z, flutuar, `onEnter` do gatilho, som avulso, animação de saída com `spawn` e `wait`, `destroy` |
| `scripts/lampada_piscando.lua` | Lâmpada do segundo poste | Ler e mudar luz e brilho, aleatoriedade |
