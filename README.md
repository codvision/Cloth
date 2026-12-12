# IziEngine

Engine do estúdio para jogos **3D realistas com câmera lateral cinematográfica** no PC com **Windows 11**.

![Editor da IziEngine](docs/img/editor.png)

O mundo é 3D de verdade: luz, profundidade, neblina e parallax real, e o jogador anda
livre nos três eixos. **Z é a altura, X é lateral e Y é a profundidade** (para dentro
da cena). A câmera compõe a cena de lado, com profundidade: segue o personagem com zona
morta e movimentos lentos, e zonas de câmera trocam a tomada (seguir, fixa ou trilho)
com misturas suaves. Os cenários se organizam em camadas: primeiro plano, jogo, fundo e
horizonte.

## O que já existe

| Parte | Conteúdo |
|---|---|
| **Núcleo** (`izi::core`) | Log com sinks, UUID, cena com ECS (EnTT), hierarquia pai/filho, componentes, sistemas de personagem e câmera, animação esquelética (clipes glTF, máquina de estados, eventos, IK de pés), cenas (`.izscene`) e prefabs (`.izprefab`) em JSON, leitura de modelos glTF 2.0 com texturas e skins, sons WAV/Ogg com mixer e som posicional, física 3D (Jolt: caixas, esferas, cápsulas, rampas, degraus, pilhas, plataformas móveis, juntas), câmera cinematográfica com zonas de câmera, gameplay framework (Actor, Pawn, Character, PlayerController/AIController, GameMode e PlayerStart), scripts de jogo em Lua com recarga automática, projetos. Não depende de janela nem de GPU e é testado sem tela. |
| **Engine** (`izi::engine`) | Aplicação com camadas, laço com passo fixo de 60 Hz e interpolação, janela (SDL3), entrada e o renderizador Vulkan (SDL3 GPU). O renderizador tem PBR (metal/rugosidade, mapas de cor, normal, AO e emissão), luzes pontuais e spots (Forward+ em clusters: centenas de luzes por cena), skinning na GPU, sombras do sol ajustadas à câmera, sombras das luzes pontuais e spots, névoa volumétrica com feixes de luz, luz do céu (IBL: panorama HDR ou céu procedural iluminando a cena e refletido nos materiais), luz indireta assada em sondas de luz (a luz rebate nas paredes e no chão), névoa atmosférica, HDR, bloom, correção de cor (balanço de branco, contraste, saturação, tons e LUT `.cube`), profundidade de campo por camada, ACES, vinheta e antisserrilhado temporal (TAA) ou FXAA. Inclui um gerenciador de assets com recarga automática e a saída de áudio. |
| **Editor** (`iziengine-editor`) | Interface em português com tema escuro. Viewport 3D com gizmos, hierarquia em árvore (arrastar para mudar o pai), inspetor com materiais, ambiente, console, navegador de assets (com prévia de sons) e editor de código Lua com realce, erros na linha e autocompletar da API. Tem desfazer/refazer, copiar/colar, prefabs, importação de modelos, testar a fase dentro do editor (F5), profiler de CPU e GPU, salvar/abrir cenas e exportar o jogo pronto para distribuir. |
| **Player** (`iziengine-player`) | Roda uma cena `.izscene` como jogo, com os modelos do projeto dela. É também o executável dos jogos exportados. |
| **Testes** (`izi_tests`) | Testes do núcleo: UUID, cena, hierarquia, prefabs, serialização, física (personagem 3D, rampas, degraus, empurrar, pilhas, juntas), scripts, exportação, câmera, geometria, modelos glTF, animação, áudio. |

![Testando a fase dentro do editor](docs/img/editor-play.png)

![Sombras das luzes e névoa volumétrica na cena porao.izscene](docs/img/sombras.png)

![A janela Código: script da moeda com o autocompletar da API](docs/img/codigo.png)

*As capturas foram feitas num servidor sem GPU, com renderização por software (lavapipe).
Por isso o FPS da barra de status é baixo e não representa o desempenho numa placa de vídeo.*

## Baixar e abrir (sem compilar)

A cada envio, o CI gera pacotes prontos na aba **Actions** do GitHub. Abra a execução
mais recente e baixe em **Artifacts**:

- **IziEngine-windows-x64**: descompacte e dê dois cliques em `IziEngine.exe`.
- **IziEngine-linux-x64**: descompacte e rode `./iziengine-editor`.

Não é preciso instalar nada, nem o Visual C++ Redistributable: a pasta abre de qualquer
lugar. Na primeira vez, o editor abre a demo. É preciso uma placa de vídeo com Vulkan e o
driver atualizado.

**Aviso "O Windows protegeu o computador":** é o SmartScreen. Ele avisa ao abrir qualquer
`.exe` baixado da internet sem assinatura digital de um fornecedor conhecido; não é erro da
engine. Para não ver o aviso, **antes de descompactar** clique com o botão direito no
`.zip` → **Propriedades** → marque **Desbloquear** → **OK**, e então descompacte. Assim
nenhum arquivo da pasta fica marcado como "veio da internet", nem o player copiado para os
jogos exportados. Se já descompactou, rode `Get-ChildItem -Recurse | Unblock-File` no
PowerShell, dentro da pasta. Outra saída é clicar em **Mais informações → Executar assim
mesmo** no aviso. Um build compilado no seu próprio PC não mostra o aviso.

O aviso só some para todo mundo quando o `.exe` é assinado com um certificado de
assinatura de código (pago, emitido no nome de quem publica). A assinatura troca
"Fornecedor desconhecido" pelo nome de quem publica. Mesmo assinado, um programa novo
ainda pode mostrar o aviso por um tempo, até o Windows ver muitos downloads dele. Este é o
caminho para quem vai entregar jogos a jogadores.

Para gerar o mesmo pacote a partir de um build seu:

```bash
cmake --install build/release --component IziEngine --prefix dist/IziEngine
```

## Compilar

A plataforma da IziEngine é o **Windows 11** (o Windows 10 também funciona), em placas
**AMD**, NVIDIA e Intel. A renderização usa Vulkan (pelo SDL3 GPU). Mantenha o driver de
vídeo atualizado: AMD Software: Adrenalin Edition, NVIDIA App ou Intel Graphics.

As dependências (SDL3, GLM, EnTT, nlohmann/json, Jolt Physics, Lua, Dear ImGui, ImGuizmo,
cgltf, stb, doctest) são baixadas pelo CMake em versões fixas. O compilador de shaders
(glslang) também é baixado e compilado se não estiver instalado.

### Windows 11

Requisitos: [Visual Studio 2022](https://visualstudio.microsoft.com/) com a carga de
trabalho **Desenvolvimento para desktop com C++** (ela já traz CMake e Ninja) e o
[Git](https://git-scm.com/). O Vulkan SDK não é necessário.

Abra o **x64 Native Tools Command Prompt for VS 2022** na pasta da engine:

```bat
cmake --preset release
cmake --build --preset release
ctest --preset release

build\release\bin\IziEngine.exe exemplos\demo
```

No Windows, o editor se chama `IziEngine.exe`, com ícone e versão. O runtime do C++ vai
embutido (`/MT`), então ele abre num Windows recém-instalado.

Também dá para abrir a pasta direto no Visual Studio (Arquivo → Abrir → Pasta): ele lê
os presets do CMake. Para gerar uma solução `.sln`, use `cmake --preset vs2022`.

### Linux (só para testes automáticos)

O núcleo e os testes também compilam no Linux, onde o CI confere cada envio. O estúdio não
testa o editor nem o jogo no Linux. Requisitos e comandos em `.github/workflows/ci.yml`.

### Opções

O editor aceita uma pasta de projeto ou um arquivo `.izscene` como argumento.

Opções do CMake: `IZI_BUILD_EDITOR`, `IZI_BUILD_PLAYER`, `IZI_BUILD_TESTS` (todas ligadas),
`IZI_WARNINGS_AS_ERRORS` (desligada; o CI liga) e `IZI_BUILD_GLSLANG` (compila o glslang
mesmo havendo um instalado).

O CI compila e testa no Windows (MSVC) a cada envio e publica a pasta pronta para abrir
(`IziEngine-windows-x64`, com o `IziEngine.exe`). Os testes do núcleo também rodam no
Linux. O ícone é gerado por `tools/gerar_icone.py`.

## Usando o editor

| Ação | Como |
|---|---|
| Selecionar | Clique na cena ou na hierarquia |
| Andar pela cena | **W A S D** (ou setas) com o mouse sobre a cena; **Q/E** descem e sobem; **Shift** corre |
| Girar a vista | Botão direito + arrastar: gira em volta do objeto selecionado (ou do centro da vista, sem seleção). O objeto fica parado na tela enquanto a câmera dá a volta. Andando (WASD) com o botão direito apertado, gira no lugar, como num jogo, e a roda do mouse muda a velocidade |
| Mover a vista | Botão do meio, ou Shift + botão direito |
| Ferramentas | **1** selecionar, **2** mover, **3** girar, **4** escalar |
| Zoom | Roda do mouse |
| Focar no selecionado | **F** ou clique duplo na hierarquia |
| Encaixe na grade | Segure **Ctrl** enquanto arrasta o gizmo |
| Criar entidade | **+ Criar** na barra, ou botão direito na hierarquia |
| Duplicar / excluir | **Ctrl+D** / **Del** |
| Recortar / copiar / colar | **Ctrl+X** / **Ctrl+C** / **Ctrl+V** (funciona entre cenas) |
| Mudar o pai | Arraste uma entidade sobre outra na hierarquia. Solte na borda de cima ou de baixo para reordenar e no cabeçalho de uma camada para tirar do pai. |
| Prefab | Botão direito na entidade → **Salvar como prefab**. Ele vai para `prefabs/`. Arraste-o do painel Assets para a cena. |
| Prefabs ligados | As cópias de um prefab aparecem em roxo na hierarquia e acompanham o arquivo: mude o prefab e todas as cópias mudam. O que você mexer numa cópia (cor, luz, propriedade de script, componente novo) fica só nela. No Inspetor, **Aplicar** grava a cópia no prefab, **Reverter** desfaz o que ela mudou e **Desligar** a transforma em entidades comuns. Passe o mouse sobre "alterações só nesta cópia" para ver a lista. |
| Usar um modelo | Arraste um `.glb`/`.gltf` do painel Assets para a cena, ou use **Arquivo → Importar modelo ou som...** |
| Arquivos e pastas | O painel **Assets** tem a árvore de pastas à esquerda, voltar/avançar e busca no projeto inteiro. **+ Novo** cria pasta, cena ou script. Arraste arquivos (vários com Ctrl/Shift) para uma pasta para mover; parado sobre uma pasta, ela abre. **F2** renomeia, **Ctrl+D** duplica, **Del** manda para a Lixeira do Windows e avisa se alguma cena ainda usa o arquivo. Renomear ou mover atualiza sozinho as cenas, os prefabs e a cena aberta. **Lista** mostra tamanho e data, com ordenação. |
| Trazer do Explorer | Arraste arquivos ou pastas do Explorer para o painel Assets: são copiados para a pasta aberta. Soltos na cena, modelos e sons vão para `modelos/` e `sons/` e já aparecem onde caíram. |
| Sons | Clique duplo num `.wav`/`.ogg` no painel Assets para ouvir. Arraste-o para a cena para criar um som. O botão de alto-falante (canto da barra) liga e desliga o som do editor. |
| Eco e ambiente sonoro | **Criar → Zona de reverberação**: dentro da caixa lilás, os sons ganham o eco do lugar. Escolha um **Lugar** pronto (caverna, salão, esgoto, catedral...) e ajuste. Vale onde está quem a câmera segue, com transição suave na borda. Para uma fase toda fechada, use **Ambiente → Som → Eco fora das zonas**. Ali também fica o som de cada camada: no padrão o **Fundo** e o **Horizonte** soam mais baixos, abafados e com mais eco. |
| Músicas longas | No componente **Som**, **Tocar do disco** lê o arquivo aos poucos enquanto toca, em vez de carregar tudo na memória. Liga sozinho para arquivos com mais de 30 segundos. |
| Céu e reflexos | **Ambiente → Céu (luz e reflexos) → Imagem**: escolha um panorama equirretangular 2:1 do projeto (`.hdr` de preferência), ou clique com o botão direito numa imagem no painel Assets → **Usar como céu da cena**. Ele aparece no fundo, ilumina a cena e é refletido nos metais e superfícies lisas, borrado conforme a rugosidade. **Rotação** alinha o sol da foto com o Sol da cena. Fotos HDR reais são bem mais claras que o céu procedural: **Igualar à luz da cena** acerta o **Brilho** para iluminar como a luz ambiente de antes. Sem imagem, o céu procedural também aparece nos reflexos. A demo usa `texturas/wasteland_clouds_puresky_2k.hdr` (Poly Haven, CC0) e traz `texturas/ceu_entardecer.hdr` (gerado por `tools/gerar_ceu_exemplo.py`) para comparar. |
| Cor da cena | **Ambiente → Cor (color grading)**: **Temperatura** e **Matiz** (balanço de branco), **Contraste**, **Saturação** e cores para **Sombras**, **Meios-tons** e **Realces**. **Predefinição** dá pontos de partida (entardecer, noite, filme antigo, preto e branco...). Para um visual pronto, use uma **LUT** `.cube` exportada do DaVinci Resolve ou Photoshop: escolha no campo LUT, arraste do painel Assets ou clique com o botão direito no arquivo → **Usar como LUT da cena**. Salvar o `.cube` de novo atualiza a cena na hora. |
| Profundidade de campo | **Ambiente → Profundidade de campo → Ligada**: desfoca o que está longe do foco, como uma lente. O foco segue o jogador (ou escolha uma distância). **Desfoque à frente** e **ao fundo** dão o raio máximo; cada camada tem seu multiplicador: no padrão a **Área de jogo** nunca desfoca, e o **Primeiro plano**, o **Fundo** e o **Horizonte** desfocam conforme a distância. A demo vem com ela ligada. |
| Antisserrilhado | **Ambiente → Câmera e pós-processamento → Antisserrilhado**: **Temporal (TAA)** é o padrão; acumula quadros e suaviza bordas, brilhos finos e sombras serrilhadas, acompanhando o movimento da câmera, dos objetos e das animações. **FXAA** é mais leve e só suaviza bordas. |
| Luz indireta (GI) | **Criar → Luz indireta (GI)** e ajuste o **Tamanho** da caixa amarela para cobrir a área (interiores, cavernas, a fase inteira). No inspetor, **Assar luz indireta**: o editor calcula aos poucos sem travar, com uma barra de progresso. Dentro da caixa, a luz rebate: interiores e cantos escurecem, o sol no chão clareia o teto e paredes coloridas tingem o que está perto. **Espaçamento** menor dá mais detalhe (e demora mais); **Rebatidas** 2 já ilumina bem interiores. **Intensidade** ajusta sem assar de novo. Mudou paredes, luzes ou o sol? Clique em **Assar de novo**. O resultado fica em `luz/<cena>.izgi`. |
| Névoa volumétrica | **Ambiente → Névoa volumétrica**: a luz do sol e das lâmpadas aparece no ar, e as sombras cortam essa luz em feixes (luz entrando por uma janela gradeada, lanterna na neblina). A névoa é mais densa embaixo e rareia com a altura. Em lugares abertos use pouca densidade (0,01 a 0,03). Veja `cenas/porao.izscene`. |
| Sombras das luzes | Luzes pontuais e spots projetam sombra (**Projeta sombra** no inspetor da luz). Um spot custa uma vista extra da cena; uma pontual custa seis, então deixe a sombra só nas luzes importantes. Sombras de luzes e objetos parados ficam guardadas e não são redesenhadas a cada quadro. **Ambiente → Sombras → Das luzes** liga e desliga todas. Veja `cenas/porao.izscene` na demo. |
| Física | Crie **Caixa física**, **Bola física** ou **Rampa** em **+ Criar**. Um colisor sem **Corpo físico** é estático. O botão de colisores na barra da Cena mostra todos os contornos. |
| Controles do jogo | **Janela → Controles do jogo**: as ações (andar, pular, ação e as que você criar, como `atacar` ou `correr`) e as teclas e botões de cada uma. **+** espera a tecla ou o botão; clicar numa tecla a tira. A bolinha acende quando a ação está acionada, bom para testar o controle. Nos scripts: `input.pressed("atacar")`. Fica salvo no `projeto.izproject`. |
| Jogador e NPCs | **Criar → Gameplay → Personagem do jogador** (ou **Personagem com IA**) e **Início do jogador**. O personagem abre no **Editor de PlayerCharacter**. **Janela → Gameplay** tem seis janelas: **Actors**, **Editor de Actor**, **Editor de Character**, **Editor de PlayerCharacter**, **Controllers** e **Jogo (GameMode)**. Elas cobrem lista e busca, componentes e eventos, movimento com marcas de valor próprio, câmera, sons, posse, controles, inícios, verificação com correções e simulação do início. Ao jogar, o GameMode cria o jogador no início, se a cena ainda não tiver um. Guia: [docs/GAMEPLAY.md](docs/GAMEPLAY.md#editor). |
| Scripts | **Adicionar componente → Script** e **+** para criar um `.lua`, ou arraste um `.lua` sobre uma entidade. Salvar o arquivo com o jogo rodando recarrega na hora. Guia e API: [docs/SCRIPTS.md](docs/SCRIPTS.md). |
| Juntas | **Criar → Ponte de tábuas**, **Corda com peso** ou **Alavanca** montam exemplos prontos. O componente **Junta** prende um corpo a outro ou ao mundo: dobradiça (com limite, atrito e motor), bola, corda (elástica ou não) e solda. **Arrebenta com** quebra a junta acima de uma força e chama `onJointBreak` no script; `e:jointAngle()` lê alavancas. |
| Gatilhos e eventos | **Criar → Gatilho** põe uma caixa invisível (verde na cena) que chama `onEnter(outro)` e `onExit(outro)` no script quando o jogador entra e sai. Também dá para disparar com qualquer personagem ou com tudo que se move, e só uma vez. Corpos e personagens recebem `onTouch(outro)` ao encostar em algo. `spawn(function() ... wait(1.5) ... end)` espera sem travar o jogo. As moedas da demo usam tudo isso. |
| Programar | A janela **Código** (aba ao lado da Cena) edita os scripts dentro do editor. Clique duplo num `.lua` no Assets ou o botão de código no inspetor abre o arquivo. Tem realce de Lua, números de linha, várias abas e **Ctrl+S** para salvar: com o jogo rodando, o script recarrega na hora. Um erro aparece sublinhado na linha enquanto você digita, e os erros do jogo rodando também, com explicação em português. Clique num erro do Console para ir até a linha. **Ctrl+Espaço** (ou digitar `scene.`, `input.`, `self.entity:`) sugere os nomes da API com a descrição de cada um. Passe o mouse num nome para ver o que ele faz. **Ctrl+F** busca, **Ctrl+H** troca, **Ctrl+G** vai para a linha, **Ctrl+/** comenta, **Alt+↑/↓** move linhas, **Ctrl+roda** muda o tamanho da letra. Para usar outro programa (VS Code), desmarque em **Editar → Preferências → Scripts**. |
| Câmera | **+ Criar → Zona de câmera** cria um volume que troca a tomada quando o jogador entra: **Seguir** (enquadramento próprio), **Fixa** (parada num ponto, só gira) ou **Trilho** (corre numa curva que passa pelos pontos, arrastados direto no viewport). Prioridade e tempo de mistura ficam no inspetor; zonas **Só por script** viram planos de cutscene que um script chama com `camera.shot(...)`, junto com `camera.fixed`, `camera.target` e `camera.shake`. A câmera não entra em paredes visíveis (chega mais perto do jogador) e o que fica entre ela e o jogador, como uma coluna em primeiro plano, fica vazado enquanto ele passa por trás. As duas coisas podem ser desligadas na câmera, em **Cenário no caminho**. |
| Desfazer / refazer | **Ctrl+Z** / **Ctrl+Y** |
| Nova / abrir / salvar | **Ctrl+N** / **Ctrl+O** / **Ctrl+S** (Ctrl+Shift+S: salvar como) |
| Jogar / pausar / avançar quadro | **F5** / **F6** / **F7** |

No modo de jogo: **WASD** ou setas para andar (W/↑ entra na cena, S/↓ sai, A/D vão para
os lados da tela), **Espaço** para pular e **E** para a ação dos scripts.
Com controle (Xbox, PlayStation, Switch e outros que o SDL reconhece): analógico esquerdo
ou direcional para andar e o botão de baixo (A/Cruz) para pular. No player, **Start** ou
**R** reinicia a fase. O que você
mudar enquanto joga é descartado ao parar, como em outras engines.

Cenas do formato antigo (Y para cima, física 2D) são convertidas ao abrir. Salve para
gravar no formato novo.

## Projetos e assets

Um projeto é uma pasta com um arquivo `projeto.izproject`. Crie um em
**Arquivo → Novo projeto...**. A pasta já vem com esta estrutura:

```
meu_jogo/
  projeto.izproject
  cenas/      fases (.izscene)
  modelos/    glTF 2.0 (.glb ou .gltf com seus arquivos)
  prefabs/    grupos de entidades reutilizáveis (.izprefab)
  scripts/    lógica de jogo em Lua (.lua)
  sons/       efeitos, ambientes e músicas (.wav ou .ogg)
  texturas/
  exportar/   jogos exportados (fora do git: o projeto já vem com um .gitignore)
```

- **Caminhos.** Os assets são referenciados pelo caminho relativo à raiz do projeto, como
  `modelos/caixote.glb`. Assim o projeto pode ser movido ou versionado no git sem quebrar.
- **Recarga automática.** Se você salvar um modelo de novo no Blender, o editor e o
  player recarregam o arquivo sozinhos.
- **Projeto de exemplo.** Fica em `exemplos/demo`. A cena `demo.izscene` é a fase jogável e
  `porao.izscene` é uma cena escura que mostra as sombras das luzes e a névoa volumétrica. Os modelos e sons de exemplo são gerados
  por `tools/gerar_modelos_exemplo.py` e `tools/gerar_sons_exemplo.py`.
- **Personagens animados.** Coloque o modelo com esqueleto num filho do jogador e adicione
  **Animação** a ele. O componente toca `idle`, `run`, `jump` e `fall` sozinho conforme o
  personagem se move (os nomes podem ser trocados no inspetor). Veja o `Boneco` da demo.
  Em **Janela → Animação** a máquina de estados vira um grafo editável: estados,
  transições com condições, parâmetros (como `atacar`, disparado por
  `e:triggerAnim("atacar")`) e eventos que chamam `onAnimationEvent` no script. Ligue
  **IK de pés** para os pés acompanharem degraus e rampas.
- **Desempenho.** **Janela → Profiler** (ou um clique no FPS da barra de status) mostra
  o tempo de cada parte do quadro: scripts por arquivo, física, animação, sombras, cena.
  Clique numa barra do gráfico para examinar um quadro lento. **Medir GPU por etapa** diz
  quanto cada etapa do desenho custa na placa de vídeo. **Salvar captura** grava os últimos
  quadros em `perfil/`, para abrir em [ui.perfetto.dev](https://ui.perfetto.dev).
- **Shaders.** Com a engine compilada da fonte, salvar um arquivo em `engine/shaders`
  recompila e aplica o shader na hora, sem fechar o editor. Um erro aparece no Console e
  na barra de status, e o shader anterior continua em uso até a correção.
  **Executar → Recompilar shaders** (Ctrl+Shift+R) refaz todos.
- **Sons.** O componente **Som** toca um arquivo ao começar o jogo.
  - *Posicional* (o padrão): o volume cai com a distância e o som vai para o lado em que
    está. Na cena, o círculo cheio marca a distância de volume total e o tracejado, o
    alcance.
  - *Não posicional*: para música e ambiente.
  - Cada som pertence a um grupo (efeitos, música, ambiente), e o jogo pode ter um volume
    para cada grupo.
  - **Sons do personagem** tocam pulo, pouso e passos sozinhos.
- **Material.** No inspetor, cor, metálico e rugosidade multiplicam os valores do arquivo
  do modelo. Os predefinidos (pedra, madeira, ouro...) ajudam a começar.

## Exportar o jogo

**Arquivo → Exportar jogo...** (Ctrl+Shift+E) gera uma pasta pronta para entregar a
quem vai jogar. Ninguém precisa instalar a engine:

```
exportar/Meu Jogo-linux/
  Meu Jogo          executável (Meu Jogo.exe no Windows)
  jogo.json         nome, cena inicial, tela cheia ou janela, tamanho, vsync
  shaders/          shaders compilados
  resources/        fonte do menu de pausa
  jogo/             conteúdo do projeto: cenas, modelos, sons, scripts, prefabs
```

- Escolha o nome, a cena inicial, tela cheia ou janela e a pasta de destino. As escolhas
  ficam salvas no `projeto.izproject`.
- A cena aberta é salva antes, se tiver alterações.
- Não vão para o jogo: pastas ocultas (`.git`), `build/`, `exportar/`, `perfil/` e arquivos de
  trabalho como `.blend`, `.psd` e `.kra`.
- Assets que as cenas usam mas não existem aparecem como avisos no fim.
- Exportar de novo na mesma pasta substitui a exportação anterior. Uma pasta com outros
  arquivos é recusada, para nada ser apagado por engano.
- **Jogar** abre o jogo exportado como um jogador abriria. No jogo, F11 ou Alt+Enter
  alternam a tela cheia. **Esc** (ou **Start** no controle) abre o menu de pausa:
  continuar, **Controles**, tela cheia e sair. **F3** mostra o FPS e o tempo de cada parte
  do jogo, e **F4** mede também a GPU por etapa.
- Em **Controles**, quem joga escolhe uma ação e aperta a tecla ou o botão novo. A troca
  fica salva no computador do jogador (`%APPDATA%\IziEngine\<jogo>\preferencias.json`),
  não na pasta do jogo, e **Restaurar padrão** volta ao que o projeto definiu.
- O jogo exportado é um `.exe` do Windows.
- Exporte com a engine compilada em **release**: o jogo fica menor e mais rápido.

O layout das janelas e as preferências (**Editar → Preferências**) ficam salvos em
`~/.local/share/IziEngine/Editor/`. As preferências guardam os arquivos e projetos recentes
(**Arquivo → Abrir recente**), a grade e os passos de encaixe. Sem
argumentos, o editor reabre a última cena. Para voltar ao
layout padrão, use **Janela → Restaurar layout padrão**.

## Estrutura

```
engine/   núcleo e runtime (include/izi/..., src/..., shaders/)
exemplos/ projeto de exemplo (cenas, modelos, prefabs)
tools/    scripts de apoio (gerar modelos de exemplo)
editor/   iziengine-editor (interface, painéis, desfazer)
player/   iziengine-player
tests/    testes do núcleo (doctest)
cmake/    dependências, avisos, compilação de shaders
docs/     arquitetura e convenções
```

A arquitetura, as convenções e o passo a passo para estender a engine estão em
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
