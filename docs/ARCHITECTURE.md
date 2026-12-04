# Arquitetura

## Ideia central

Jogos de câmera lateral têm restrições que uma engine genérica não aproveita.
A Cloth parte delas:

| Restrição do gênero | Como a engine aproveita |
|---|---|
| A câmera olha quase sempre na mesma direção (−Z) | Shadow maps ajustados à área visível, sem cascatas pesadas; oclusão simples |
| Profundidade da cena é limitada e conhecida | Mais orçamento de GPU por pixel: materiais, volumetria, GI |
| O nível é uma linha ao longo de X | Streaming por segmentos em um eixo só |
| A jogabilidade é 2D | Física e colisão restritas ao plano; cenário 3D é decorativo |
| Cena montada em camadas | Regras por camada: colisão, LOD, névoa, profundidade de campo |

## Convenção de coordenadas

Destra, Y para cima. `+X` = direita na tela, `+Y` = cima, `+Z` = em direção à câmera.

- **Plano de jogo** em `z = 0` (`GameplayPlane`).
- **Câmera lateral** em `+Z`, olhando para `−Z` (`SideCamera`).
- **Camadas** (`DepthLayer`): `Foreground` (z > 0), `Gameplay` (z ≈ 0),
  `Background` (z < 0), `Far` (horizonte).

Unidades: 1 unidade = 1 metro. Tempo em segundos.

## Loop do jogo

Timestep fixo para simulação (60 Hz por padrão), com renderização em taxa livre e
interpolação. Ordem de cada frame em `Application`:

1. Eventos e input
2. `onUpdate(dt)`: lê input e registra intenções (ex.: buffer de pulo)
3. `onFixedUpdate(fixedDt)`: simulação e física, 0..N vezes por frame
4. `onLateUpdate(dt, alpha)`: câmera e o que depende do resultado da simulação
5. `onRender(alpha)`: desenho; `alpha` interpola entre o passo anterior e o atual

Assim a física é determinística e independente do FPS, e a imagem continua suave
em monitores de 144 Hz ou mais.

## Renderização (estado atual)

- Forward shading sobre a API de GPU do SDL3 (Vulkan no Linux).
- Luz direcional (sol) + ambiente hemisférico (céu/chão).
- Névoa exponencial por distância (perspectiva atmosférica entre as camadas).
- Tonemapping ACES aproximado + correção de gama.
- Shaders GLSL compilados para SPIR-V no build. Convenção do SDL GPU:
  uniforms de vértice no `set = 1`, de fragmento no `set = 3`.

## Roadmap

### Fase 1: Fundação ✅
- [x] Build com CMake, dependências automáticas (SDL3, GLM)
- [x] Janela, input, log
- [x] Loop com timestep fixo e interpolação
- [x] Renderer básico com malhas, profundidade, iluminação e névoa
- [x] Câmera lateral com suavização e antecipação
- [x] Plano de jogo e camadas de profundidade
- [x] Sandbox jogável com movimento de plataforma (coyote time, buffer de pulo, pulo variável)

### Fase 2: Conteúdo real
- [ ] Carregamento de modelos glTF 2.0 (fastgltf)
- [ ] Texturas e materiais PBR (albedo, normal, metallic/roughness, AO)
- [ ] Gerenciador de assets com handles e hot-reload
- [ ] Hot-reload de shaders

### Fase 3: Física e mundo
- [ ] Jolt Physics com graus de liberdade travados no plano (`AllowedDOFs`)
- [ ] Controlador de personagem (rampas, degraus, empurrar/puxar objetos)
- [ ] ECS ou sistema de entidades/componentes
- [ ] Formato de cena/nível e streaming por segmentos em X

### Fase 4: Visual realista
- [ ] PBR completo + image-based lighting
- [ ] Sombras do sol ajustadas à câmera lateral + sombras de luzes locais
- [ ] Névoa volumétrica e feixes de luz (assinatura visual do gênero)
- [ ] Iluminação global: light probes baked → DDGI
- [ ] Pós-processamento: TAA, bloom, profundidade de campo por camada, color grading
- [ ] SSAO / SSR

### Fase 5: Animação e personagem
- [ ] Skinning e blending de animações
- [ ] IK de pés e mãos (agarrar bordas, pisar em degraus)
- [ ] Ragdoll / física de tecido

### Fase 6: Ferramentas
- [ ] Editor com Dear ImGui (cena, propriedades, gizmos)
- [ ] Profiler de CPU/GPU
- [ ] Pipeline de empacotamento de builds

### Paralelo
- [ ] Áudio (SDL3 ou miniaudio), com espacialização por camada
- [ ] Gamepad
- [ ] CI para Linux e Windows
