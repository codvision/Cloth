#include "izi/script/LuaSyntax.h"

#include "izi/core/Text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>

namespace izi::code {

namespace {

constexpr std::array kKeywords = {
    std::string_view("and"),    std::string_view("break"),  std::string_view("do"),     std::string_view("else"),
    std::string_view("elseif"), std::string_view("end"),    std::string_view("for"),    std::string_view("function"),
    std::string_view("goto"),   std::string_view("if"),     std::string_view("in"),     std::string_view("local"),
    std::string_view("not"),    std::string_view("or"),     std::string_view("repeat"), std::string_view("return"),
    std::string_view("then"),   std::string_view("until"),  std::string_view("while"),
};

bool isKeyword(std::string_view word) {
    return std::find(kKeywords.begin(), kKeywords.end(), word) != kKeywords.end();
}

bool isConstant(std::string_view word) {
    return word == "nil" || word == "true" || word == "false";
}

bool isApiGlobal(std::string_view word) {
    return word == "self" || word == "scene" || word == "input" || word == "log" || word == "math" ||
           word == "string" || word == "table" || word == "utf8" || word == "coroutine";
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

// "[", "[=", "[==" ... "[": devolve o nível (número de "=") ou -1 se não for um colchete longo.
int longBracketLevel(std::string_view line, std::size_t at) {
    if (at >= line.size() || line[at] != '[') {
        return -1;
    }
    std::size_t i = at + 1;
    int level = 0;
    while (i < line.size() && line[i] == '=') {
        ++level;
        ++i;
    }
    return (i < line.size() && line[i] == '[') ? level : -1;
}

// Procura o fechamento "]==]" do nível; devolve a posição logo depois ou npos.
std::size_t findLongClose(std::string_view line, std::size_t from, int level) {
    std::string close = "]";
    close.append(static_cast<std::size_t>(level), '=');
    close.push_back(']');
    const std::size_t at = line.find(close, from);
    return at == std::string_view::npos ? at : at + close.size();
}

// ---- API da engine (docs/SCRIPTS.md) --------------------------------------
constexpr CompletionKind F = CompletionKind::Function;
constexpr CompletionKind M = CompletionKind::Method;
constexpr CompletionKind G = CompletionKind::Global;
constexpr CompletionKind K = CompletionKind::Keyword;
constexpr CompletionKind V = CompletionKind::Field;

constexpr ApiEntry kApi[] = {
    // Globais
    {"", "self", "", "A instância do script desta entidade (self.entity, propriedades, seus campos)", G},
    {"", "scene", "", "A cena do jogo: procurar, criar e instanciar entidades, raios, sons", G},
    {"", "camera", "", "Câmera do jogo: tomadas por script, alvo, tremor", G},
    {"", "input", "", "Controles do jogador (teclado e controle)", G},
    {"", "log", "", "Mensagens no Console: log.info, log.warn, log.error", G},
    {"", "math", "", "Matemática (inclui clamp, lerp, sign, approach)", G},
    {"", "string", "", "Funções de texto", G},
    {"", "table", "", "Funções de tabela (listas)", G},
    {"", "utf8", "", "Texto UTF-8 (acentos)", G},
    {"", "coroutine", "", "Corrotinas", G},
    {"", "print", "(...)", "Escreve no Console, com arquivo e linha", F},
    {"", "require", "(\"scripts/modulo\")", "Carrega um módulo do projeto, uma vez só", F},
    {"", "spawn", "(função, ...)", "Roda a função em paralelo; dentro dela, wait() pausa sem travar o jogo. Devolve um número para cancel()", F},
    {"", "wait", "([segundos])", "Dentro de spawn: espera os segundos (sem número: o próximo passo)", F},
    {"", "cancel", "(número)", "Para uma corrotina criada com spawn", F},
    {"", "pairs", "(tabela)", "Percorre chave e valor de uma tabela: for k, v in pairs(t) do", F},
    {"", "ipairs", "(lista)", "Percorre uma lista em ordem: for i, v in ipairs(t) do", F},
    {"", "tostring", "(valor)", "Converte para texto", F},
    {"", "tonumber", "(texto)", "Converte para número (nil se não der)", F},
    {"", "type", "(valor)", "Tipo do valor: \"nil\", \"number\", \"string\", \"table\"...", F},
    {"", "select", "(n, ...)", "Argumentos a partir do n-ésimo; select(\"#\", ...) conta", F},
    {"", "error", "(mensagem [, nível])", "Para o script com um erro", F},
    {"", "assert", "(condição [, mensagem])", "Erro se a condição for falsa", F},
    {"", "pcall", "(função, ...)", "Chama protegido: devolve ok, resultado ou erro", F},
    {"", "setmetatable", "(tabela, meta)", "Define a metatabela", F},
    {"", "getmetatable", "(tabela)", "Lê a metatabela", F},
    {"", "rawget", "(tabela, chave)", "Lê sem metatabela", F},
    {"", "rawset", "(tabela, chave, valor)", "Escreve sem metatabela", F},
    {"", "next", "(tabela [, chave])", "Próximo par da tabela", F},
    {"", "unpack", "(lista)", "Use table.unpack", F},

    // Ciclo de vida (dentro da tabela do script)
    {"", "start", "()", "Uma vez, antes do primeiro update: function Nome:start()", CompletionKind::Snippet},
    {"", "update", "(dt)", "A cada passo fixo (60 por segundo): function Nome:update(dt)", CompletionKind::Snippet},
    {"", "onDestroy", "()", "Antes de a entidade sumir: function Nome:onDestroy()", CompletionKind::Snippet},
    {"", "onReload", "()", "Depois de o arquivo recarregar com o jogo rodando", CompletionKind::Snippet},
    {"", "onTouch", "(outro)", "Encostou em algo (chão, parede, caixa, personagem): function Nome:onTouch(outro)", CompletionKind::Snippet},
    {"", "onTouchEnd", "(outro)", "Deixou de encostar", CompletionKind::Snippet},
    {"", "onEnter", "(outro)", "No gatilho: alguém entrou na caixa", CompletionKind::Snippet},
    {"", "onExit", "(outro)", "No gatilho: alguém saiu da caixa", CompletionKind::Snippet},
    {"", "onTriggerEnter", "(gatilho)", "Esta entidade entrou num gatilho", CompletionKind::Snippet},
    {"", "onTriggerExit", "(gatilho)", "Esta entidade saiu de um gatilho", CompletionKind::Snippet},
    {"", "onAnimationEvent", "(nome)", "Passou por um evento marcado no clipe (passo, golpe): function Nome:onAnimationEvent(nome)", CompletionKind::Snippet},
    {"", "onJointBreak", "(outro)", "A junta desta entidade arrebentou (outro = o que estava preso, ou nil)", CompletionKind::Snippet},
    {"", "onPossessed", "(controlador)", "Este Pawn passou a ser controlado (jogador ou IA)", CompletionKind::Snippet},
    {"", "onUnpossessed", "(controlador)", "Este Pawn deixou de ser controlado", CompletionKind::Snippet},
    {"", "onPossess", "(pawn)", "Este controlador assumiu um Pawn", CompletionKind::Snippet},
    {"", "onUnpossess", "(pawn)", "Este controlador soltou o Pawn", CompletionKind::Snippet},
    {"", "properties", "", "Tabela de propriedades: aparecem no inspetor (número, texto, caixa)", V},

    // self
    {"self", "entity", "", "A entidade deste script", V},

    // Entidade
    {":", "name", "()", "Nome da entidade", M},
    {":", "setName", "(texto)", "Troca o nome", M},
    {":", "id", "()", "UUID em texto (estável entre execuções)", M},
    {":", "valid", "()", "false se a entidade foi excluída", M},
    {":", "position", "()", "Posição local x, y, z (igual à do mundo sem pai)", M},
    {":", "setPosition", "(x, y [, z])", "Muda a posição local. Sem z, mantém a altura", M},
    {":", "worldPosition", "()", "Posição no mundo x, y, z", M},
    {":", "move", "(dx [, dy [, dz]])", "Soma à posição", M},
    {":", "rotation", "()", "Rotação x, y, z em graus", M},
    {":", "setRotation", "(z) ou (x, y, z)", "Rotação em graus. Só z: gira em torno da vertical", M},
    {":", "scale", "()", "Escala x, y, z", M},
    {":", "setScale", "(s) ou (x, y, z)", "Muda a escala", M},
    {":", "velocity", "()", "Velocidade vx, vy, vz de um corpo dinâmico ou do personagem", M},
    {":", "setVelocity", "(vx, vy [, vz])", "Muda a velocidade. Sem vz, mantém a vertical; vz no personagem é um trampolim", M},
    {":", "applyImpulse", "(ix, iy, iz)", "Impulso (N·s) num corpo dinâmico: empurrões, explosões", M},
    {":", "grounded", "()", "O personagem está apoiado no chão?", M},
    {":", "jointAngle", "()", "Ângulo da dobradiça em graus (alavancas: passou de 30?)", M},
    {":", "jointForce", "()", "Força que a junta faz agora, em N", M},
    {":", "jointBroken", "()", "A junta arrebentou?", M},
    {":", "breakJoint", "()", "Solta a junta (corta a corda, derruba a ponte)", M},
    {":", "setMotor", "(velocidade [, força])", "Motor da dobradiça: graus/s e N·m. setMotor(0, 0) desliga", M},
    {":", "parent", "()", "Entidade pai (ou nil)", M},
    {":", "children", "()", "Lista dos filhos diretos", M},
    {":", "child", "(nome)", "Procura um descendente pelo nome", M},
    {":", "destroy", "()", "Exclui a entidade e os filhos no fim do passo", M},
    {":", "script", "()", "Instância do script da entidade: scene.find(\"Porta\"):script():abrir()", M},
    {":", "has", "(componente)", "Tem o componente? Ex.: e:has(\"pointLight\")", M},
    {":", "color", "()", "Cor do material r, g, b, a", M},
    {":", "setColor", "(r, g, b [, a])", "Muda a cor do material", M},
    {":", "emissive", "()", "Intensidade do brilho próprio", M},
    {":", "setEmissive", "(intensidade)", "Muda o brilho próprio", M},
    {":", "light", "()", "Intensidade e alcance da luz pontual ou spot", M},
    {":", "setLight", "(intensidade [, alcance])", "Muda a luz", M},
    {":", "setSpot", "(abertura [, centroCheio])", "Ângulos do cone de um spot, em graus a partir do centro", M},
    {":", "setVisible", "(visível)", "Mostra ou esconde a malha", M},
    {":", "playSound", "()", "Toca de novo o componente Som da entidade", M},
    {":", "stopSound", "()", "Para o som da entidade", M},
    {":", "playAnimation", "(clipe [, laço])", "Toca um clipe do modelo", M},
    {":", "setAnimParam", "(nome, valor)", "Muda um parâmetro da máquina de estados (número ou true/false)", M},
    {":", "triggerAnim", "(nome)", "Dispara um gatilho da máquina de estados (atacar, pular)", M},
    {":", "animParam", "(nome)", "Valor de um parâmetro da máquina de estados", M},
    {":", "animState", "()", "Estado atual da máquina de estados (ou o clipe tocando)", M},
    {":", "setAnimState", "(nome)", "Vai direto para um estado da máquina", M},
    {":", "touching", "()", "Lista das entidades encostadas nesta agora", M},
    {":", "isTouching", "(outra)", "Está encostada na outra entidade?", M},
    {":", "inside", "()", "Num gatilho: lista de quem está dentro da caixa", M},
    {":", "actorType", "()", "Tipo do Actor (\"PlayerCharacter\"...), ou nil", M},
    {":", "isA", "(\"Character\")", "É deste tipo de Actor (ou de um derivado)?", M},
    {":", "controller", "()", "Pawn: quem o controla (ou nil)", M},
    {":", "pawn", "()", "Controlador: o Pawn que ele possui (ou nil)", M},
    {":", "possess", "(pawn)", "Controlador: assume o Pawn; devolve ok, motivo", M},
    {":", "unpossess", "()", "Controlador: solta o Pawn", M},
    {":", "moveTo", "(x, y [, raio])", "IA: anda em linha reta até o ponto", M},
    {":", "setMove", "(x, y)", "IA: anda nesta direção do mundo (-1..1)", M},
    {":", "stopMove", "()", "IA: para de andar", M},
    {":", "jump", "()", "IA: pula uma vez", M},
    {":", "setSprint", "(true)", "IA: corre (velocidade de corrida)", M},
    {":", "moveStatus", "()", "IA: \"idle\", \"moving\" ou \"arrived\"", M},
    {":", "movementMode", "()", "Personagem: idle, walking, sprinting, jumping, falling", M},
    {":", "command", "()", "Pawn: o comando deste passo (moveX, moveY, jump, sprint...)", M},

    // scene
    {"scene", "find", "(nome)", "Primeira entidade com o nome, ou nil", F},
    {"scene", "findById", "(id)", "Entidade pelo UUID", F},
    {"scene", "create", "(nome [, x, y, z])", "Cria uma entidade vazia", F},
    {"scene", "instantiate", "(\"prefabs/x.izprefab\", x, y [, z])", "Cria um prefab e devolve a raiz", F},
    {"scene", "raycast", "(x1, y1, z1, x2, y2, z2)", "Primeiro colisor no segmento: {entity, x, y, z, nx, ny, nz, fraction} ou nil", F},
    {"scene", "time", "()", "Segundos desde o início do jogo", F},
    {"scene", "gravity", "()", "Gravidade x, y, z dos corpos físicos", F},
    {"scene", "setGravity", "(x, y, z)", "Muda a gravidade (padrão 0, 0, -20)", F},
    {"scene", "playSound", "(\"sons/x.wav\", x, y, z [, volume])", "Toca um som avulso, posicional", F},
    {"scene", "spawn", "(\"Tipo\" [, x, y, z])", "Cria um Actor de um tipo registrado (só no jogo)", F},
    {"scene", "player", "()", "O Pawn do jogador (ou nil)", F},
    {"scene", "playerController", "()", "O controlador do jogador (ou nil)", F},
    {"camera", "shot", "(zona [, mistura])", "Usa a tomada de uma Zona de câmera (entidade ou nome) até camera.release(). Mistura 0 = corte seco", F},
    {"camera", "fixed", "(x, y, z [, mistura])", "Câmera parada no ponto, olhando o alvo, até camera.release()", F},
    {"camera", "target", "(entidade)", "Olha e segue outra entidade; nil volta ao alvo da câmera", F},
    {"camera", "release", "([mistura])", "Volta às zonas e ao alvo normais", F},
    {"camera", "shake", "(força [, duração])", "Tremor de impacto: força de 0 a 1, duração em segundos (0.4)", F},
    {"camera", "zone", "()", "Zona de câmera em uso, ou nil", F},
    {"camera", "position", "()", "Posição da lente x, y, z", F},
    {"camera", "scripted", "()", "true enquanto uma tomada de script vale", F},

    // input
    {"input", "moveX", "()", "-1 a 1: A/D, ←/→, analógico esquerdo", F},
    {"input", "moveY", "()", "-1 a 1: W/↑ (para dentro da cena), S/↓", F},
    {"input", "jumpPressed", "()", "Espaço / botão A acabou de ser apertado", F},
    {"input", "jumpHeld", "()", "Espaço / botão A está apertado", F},
    {"input", "actionPressed", "()", "E / botão X acabou de ser apertado", F},
    {"input", "actionHeld", "()", "E / botão X está apertado", F},
    {"input", "pressed", "(\"acao\")", "A ação do mapa de controles começou neste passo", F},
    {"input", "down", "(\"acao\")", "A ação do mapa de controles está acionada", F},
    {"input", "released", "(\"acao\")", "A ação do mapa de controles terminou neste passo", F},
    {"input", "value", "(\"acao\")", "0 a 1: quanto a ação está acionada (gatilhos e analógicos)", F},

    // log
    {"log", "info", "(...)", "Mensagem no Console", F},
    {"log", "warn", "(...)", "Aviso (amarelo) no Console", F},
    {"log", "error", "(...)", "Erro (vermelho) no Console", F},

    // math
    {"math", "clamp", "(v, min, max)", "Limita v entre min e max", F},
    {"math", "lerp", "(a, b, t)", "Mistura de a para b (t de 0 a 1)", F},
    {"math", "sign", "(v)", "-1, 0 ou 1", F},
    {"math", "approach", "(atual, alvo, passo)", "Anda de atual para alvo, no máximo passo", F},
    {"math", "abs", "(x)", "Valor absoluto", F},
    {"math", "floor", "(x)", "Arredonda para baixo", F},
    {"math", "ceil", "(x)", "Arredonda para cima", F},
    {"math", "sqrt", "(x)", "Raiz quadrada", F},
    {"math", "sin", "(radianos)", "Seno", F},
    {"math", "cos", "(radianos)", "Cosseno", F},
    {"math", "tan", "(radianos)", "Tangente", F},
    {"math", "atan", "(y [, x])", "Arco tangente (ângulo de um vetor)", F},
    {"math", "asin", "(x)", "Arco seno", F},
    {"math", "acos", "(x)", "Arco cosseno", F},
    {"math", "rad", "(graus)", "Graus para radianos", F},
    {"math", "deg", "(radianos)", "Radianos para graus", F},
    {"math", "min", "(x, ...)", "Menor valor", F},
    {"math", "max", "(x, ...)", "Maior valor", F},
    {"math", "random", "([m [, n]])", "Aleatório: [0,1), [1,m] ou [m,n]", F},
    {"math", "exp", "(x)", "e elevado a x", F},
    {"math", "log", "(x [, base])", "Logaritmo", F},
    {"math", "fmod", "(x, y)", "Resto da divisão", F},
    {"math", "modf", "(x)", "Parte inteira e fracionária", F},
    {"math", "tointeger", "(x)", "Converte para inteiro (nil se não for exato)", F},
    {"math", "pi", "", "3.14159...", V},
    {"math", "huge", "", "Infinito", V},

    // string
    {"string", "format", "(formato, ...)", "Texto formatado: string.format(\"%.1f\", x)", F},
    {"string", "len", "(s)", "Tamanho em bytes", F},
    {"string", "sub", "(s, i [, j])", "Pedaço do texto", F},
    {"string", "upper", "(s)", "Maiúsculas", F},
    {"string", "lower", "(s)", "Minúsculas", F},
    {"string", "rep", "(s, n)", "Repete o texto", F},
    {"string", "find", "(s, padrão [, início])", "Procura um padrão", F},
    {"string", "match", "(s, padrão)", "Captura um padrão", F},
    {"string", "gmatch", "(s, padrão)", "Percorre as ocorrências", F},
    {"string", "gsub", "(s, padrão, troca)", "Troca ocorrências", F},
    {"string", "byte", "(s [, i])", "Código do byte", F},
    {"string", "char", "(...)", "Texto a partir de códigos", F},
    {"string", "reverse", "(s)", "Texto ao contrário", F},

    // table
    {"table", "insert", "(lista, [pos,] valor)", "Insere na lista", F},
    {"table", "remove", "(lista [, pos])", "Remove da lista (o último, sem pos)", F},
    {"table", "concat", "(lista [, separador])", "Junta em um texto", F},
    {"table", "sort", "(lista [, menor])", "Ordena a lista", F},
    {"table", "unpack", "(lista)", "Devolve os elementos como valores", F},
    {"table", "pack", "(...)", "Junta valores numa tabela (com n)", F},
};

std::string_view kindLabel(CompletionKind kind) {
    switch (kind) {
    case CompletionKind::Keyword: return "palavra";
    case CompletionKind::Global: return "global";
    case CompletionKind::Function: return "função";
    case CompletionKind::Method: return "método";
    case CompletionKind::Field: return "campo";
    case CompletionKind::Word: return "no arquivo";
    case CompletionKind::Snippet: return "evento";
    }
    return "";
}

// Pontuação da sugestão: começa com o prefixo (ignorando maiúsculas) vale mais; depois
// contém; depois as letras aparecem em ordem ("sp" -> "setPosition").
int score(std::string_view candidate, std::string_view prefix) {
    if (prefix.empty()) {
        return 1;
    }
    if (candidate.size() < prefix.size()) {
        return 0;
    }
    const std::string folded = text::foldForSearch(candidate);
    const std::string query = text::foldForSearch(prefix);
    if (candidate.starts_with(prefix)) {
        return 400;
    }
    if (folded.starts_with(query)) {
        return 300;
    }
    if (folded.find(query) != std::string::npos) {
        return 200;
    }
    std::size_t at = 0;
    for (const char c : query) {
        at = folded.find(c, at);
        if (at == std::string::npos) {
            return 0;
        }
        ++at;
    }
    return 100;
}

} // namespace

bool isIdentifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

// ---------------------------------------------------------------------------
// Tokens
// ---------------------------------------------------------------------------
LineState tokenizeLine(std::string_view line, LineState state, std::vector<Token>& out) {
    out.clear();
    std::size_t i = 0;
    const std::size_t size = line.size();
    auto push = [&](std::size_t begin, std::size_t end, TokenKind kind) {
        if (end > begin) {
            out.push_back({static_cast<int>(begin), static_cast<int>(end), kind});
        }
    };

    if (state.longLevel >= 0) {
        const std::size_t close = findLongClose(line, 0, state.longLevel);
        const TokenKind kind = state.comment ? TokenKind::Comment : TokenKind::String;
        if (close == std::string_view::npos) {
            push(0, size, kind);
            return state;
        }
        push(0, close, kind);
        i = close;
        state = {};
    }

    while (i < size) {
        const char c = line[i];
        if (c == ' ' || c == '\t') {
            ++i;
            continue;
        }
        // Comentário: "--" até o fim, ou "--[[ ... ]]" que pode continuar nas próximas linhas.
        if (c == '-' && i + 1 < size && line[i + 1] == '-') {
            const int level = longBracketLevel(line, i + 2);
            if (level >= 0) {
                const std::size_t close = findLongClose(line, i + 4 + static_cast<std::size_t>(level), level);
                if (close == std::string_view::npos) {
                    push(i, size, TokenKind::Comment);
                    return {level, true};
                }
                push(i, close, TokenKind::Comment);
                i = close;
                continue;
            }
            push(i, size, TokenKind::Comment);
            return {};
        }
        // Texto longo [[ ... ]]
        if (c == '[') {
            const int level = longBracketLevel(line, i);
            if (level >= 0) {
                const std::size_t close = findLongClose(line, i + 2 + static_cast<std::size_t>(level), level);
                if (close == std::string_view::npos) {
                    push(i, size, TokenKind::String);
                    return {level, false};
                }
                push(i, close, TokenKind::String);
                i = close;
                continue;
            }
        }
        // Texto entre aspas (com escapes); sem fechar, vai até o fim da linha.
        if (c == '"' || c == '\'') {
            std::size_t j = i + 1;
            while (j < size && line[j] != c) {
                j += line[j] == '\\' ? 2 : 1;
            }
            j = std::min(j + 1, size);
            push(i, j, TokenKind::String);
            i = j;
            continue;
        }
        // Número: 10, 3.5, .5, 1e-3, 0xFF
        if (isDigit(c) || (c == '.' && i + 1 < size && isDigit(line[i + 1]))) {
            std::size_t j = i;
            const bool hex = c == '0' && i + 1 < size && (line[i + 1] == 'x' || line[i + 1] == 'X');
            if (hex) {
                j += 2;
            }
            while (j < size) {
                const char d = line[j];
                const bool exponent = hex ? (d == 'p' || d == 'P') : (d == 'e' || d == 'E');
                if (exponent && j + 1 < size && (line[j + 1] == '+' || line[j + 1] == '-')) {
                    j += 2;
                } else if (std::isxdigit(static_cast<unsigned char>(d)) || d == '.' || exponent) {
                    if (!hex && std::isalpha(static_cast<unsigned char>(d)) && !exponent) {
                        break;
                    }
                    ++j;
                } else {
                    break;
                }
            }
            push(i, j, TokenKind::Number);
            i = j;
            continue;
        }
        // Identificador ou palavra reservada
        if (isIdentifierChar(c) || static_cast<unsigned char>(c) >= 0x80) {
            std::size_t j = i;
            while (j < size && (isIdentifierChar(line[j]) || static_cast<unsigned char>(line[j]) >= 0x80)) {
                ++j;
            }
            const std::string_view word = line.substr(i, j - i);
            TokenKind kind = TokenKind::Text;
            if (isKeyword(word)) {
                kind = TokenKind::Keyword;
            } else if (isConstant(word)) {
                kind = TokenKind::Constant;
            } else {
                std::size_t k = j;
                while (k < size && line[k] == ' ') {
                    ++k;
                }
                const bool call = k < size && (line[k] == '(' || line[k] == '"' || line[k] == '{');
                // "function nome(" e "function Tabela:nome(": só o último nome é a função.
                const bool qualified = j < size && (line[j] == '.' || line[j] == ':');
                const bool afterFunction = !qualified && !out.empty() &&
                                           ((out.back().kind == TokenKind::Keyword &&
                                             line.substr(static_cast<std::size_t>(out.back().begin), 8) == "function") ||
                                            (out.size() >= 3 && out.back().kind == TokenKind::Punctuation &&
                                             out[out.size() - 3].kind == TokenKind::Keyword &&
                                             line.substr(static_cast<std::size_t>(out[out.size() - 3].begin), 8) == "function"));
                const bool member = i > 0 && (line[i - 1] == '.' || line[i - 1] == ':');
                if (!member && isApiGlobal(word) && !afterFunction) {
                    kind = TokenKind::Api;
                } else if (call || afterFunction) {
                    kind = TokenKind::Function;
                }
            }
            push(i, j, kind);
            i = j;
            continue;
        }
        if (c == '(' || c == ')' || c == '{' || c == '}' || c == '[' || c == ']' || c == ',' || c == ';' ||
            c == '.' || c == ':') {
            // ".." e "..." são operadores
            if (c == '.' && i + 1 < size && line[i + 1] == '.') {
                std::size_t j = i;
                while (j < size && line[j] == '.') {
                    ++j;
                }
                push(i, j, TokenKind::Operator);
                i = j;
                continue;
            }
            push(i, i + 1, TokenKind::Punctuation);
            ++i;
            continue;
        }
        push(i, i + 1, TokenKind::Operator);
        ++i;
    }
    return state;
}

int blockBalance(std::string_view line) {
    std::vector<Token> tokens;
    tokenizeLine(line, {}, tokens);
    int balance = 0;
    for (std::size_t t = 0; t < tokens.size(); ++t) {
        const Token& token = tokens[t];
        const std::string_view word = line.substr(static_cast<std::size_t>(token.begin),
                                                  static_cast<std::size_t>(token.end - token.begin));
        if (token.kind == TokenKind::Keyword) {
            if (word == "function" || word == "do" || word == "then" || word == "repeat") {
                ++balance;
            } else if (word == "end" || word == "until") {
                --balance;
            } else if (word == "else" && t == 0) {
                ++balance; // "else" no começo da linha abre o ramo de baixo
            } else if (word == "elseif" && t != 0) {
                --balance; // "... elseif x then" no meio da linha fecha o ramo anterior
            }
        } else if (token.kind == TokenKind::Punctuation) {
            if (word == "(" || word == "{") {
                ++balance;
            } else if (word == ")" || word == "}") {
                --balance;
            }
        }
    }
    return balance;
}

// ---------------------------------------------------------------------------
// API e autocompletar
// ---------------------------------------------------------------------------
std::span<const ApiEntry> luaApi() {
    return kApi;
}

const ApiEntry* findApi(std::string_view scope, std::string_view name) {
    for (const ApiEntry& entry : kApi) {
        if (entry.scope == scope && entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

CompletionContext completionContext(std::string_view line, int column, LineState lineStart) {
    CompletionContext context;
    column = std::clamp(column, 0, static_cast<int>(line.size()));
    std::vector<Token> tokens;
    const LineState end = tokenizeLine(line.substr(0, static_cast<std::size_t>(column)), lineStart, tokens);
    if (!tokens.empty() && tokens.back().end == column) {
        const Token& last = tokens.back();
        const bool closedString = last.kind == TokenKind::String && last.end - last.begin >= 2 &&
                                  line[static_cast<std::size_t>(last.end - 1)] == line[static_cast<std::size_t>(last.begin)] &&
                                  (line[static_cast<std::size_t>(last.begin)] == '"' || line[static_cast<std::size_t>(last.begin)] == '\'');
        if (last.kind == TokenKind::String && !closedString) {
            context.insideString = true;
        }
        if (last.kind == TokenKind::Comment) {
            context.insideComment = true;
        }
    }
    if (end.longLevel >= 0) {
        (end.comment ? context.insideComment : context.insideString) = true;
    }

    int begin = column;
    while (begin > 0 && (isIdentifierChar(line[static_cast<std::size_t>(begin - 1)]) ||
                         static_cast<unsigned char>(line[static_cast<std::size_t>(begin - 1)]) >= 0x80)) {
        --begin;
    }
    context.prefixBegin = begin;
    context.prefix = std::string(line.substr(static_cast<std::size_t>(begin), static_cast<std::size_t>(column - begin)));
    if (begin > 0 && (line[static_cast<std::size_t>(begin - 1)] == '.' || line[static_cast<std::size_t>(begin - 1)] == ':')) {
        const char separator = line[static_cast<std::size_t>(begin - 1)];
        if (separator == '.' && begin > 1 && line[static_cast<std::size_t>(begin - 2)] == '.') {
            return context; // ".." concatena textos
        }
        context.separator = separator;
        int scopeEnd = begin - 1;
        int scopeBegin = scopeEnd;
        while (scopeBegin > 0 && isIdentifierChar(line[static_cast<std::size_t>(scopeBegin - 1)])) {
            --scopeBegin;
        }
        context.scope = std::string(line.substr(static_cast<std::size_t>(scopeBegin), static_cast<std::size_t>(scopeEnd - scopeBegin)));
        std::string_view before = line.substr(0, static_cast<std::size_t>(scopeBegin));
        while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) {
            before.remove_suffix(1);
        }
        context.declaringFunction = separator == ':' && before.ends_with("function") &&
                                    (before.size() == 8 || !isIdentifierChar(before[before.size() - 9]));
        // "self.entity.x" -> escopo "entity"; "a.b:c" -> só ":" importa.
    }
    return context;
}

std::vector<Completion> complete(const CompletionContext& context, std::string_view documentText, std::size_t maxResults) {
    std::vector<std::pair<int, Completion>> ranked;
    std::set<std::string> seen;
    auto offer = [&](std::string_view name, std::string detail, CompletionKind kind, int bonus) {
        if (name == context.prefix || !seen.insert(std::string(name)).second) {
            return;
        }
        const int value = score(name, context.prefix);
        if (value == 0) {
            return;
        }
        ranked.push_back({value + bonus, {std::string(name), std::string(name), std::move(detail), kind}});
    };
    auto offerApi = [&](const ApiEntry& entry, int bonus) {
        std::string detail(entry.signature);
        if (!detail.empty()) {
            detail += " — ";
        }
        detail += entry.description;
        offer(entry.name, detail, entry.kind, bonus);
    };

    if (context.insideComment || context.insideString) {
        return {};
    }

    // Palavras do próprio arquivo (variáveis, funções, campos de self).
    std::vector<std::string> words;
    std::vector<std::string> selfFields;
    {
        std::vector<Token> tokens;
        LineState state;
        std::size_t start = 0;
        while (start <= documentText.size()) {
            std::size_t stop = documentText.find('\n', start);
            if (stop == std::string_view::npos) {
                stop = documentText.size();
            }
            const std::string_view line = documentText.substr(start, stop - start);
            state = tokenizeLine(line, state, tokens);
            for (std::size_t t = 0; t < tokens.size(); ++t) {
                const Token& token = tokens[t];
                if (token.kind != TokenKind::Text && token.kind != TokenKind::Function) {
                    continue;
                }
                const std::string_view word = line.substr(static_cast<std::size_t>(token.begin),
                                                          static_cast<std::size_t>(token.end - token.begin));
                if (word.size() < 2) {
                    continue;
                }
                const bool afterSelf = token.begin >= 5 &&
                                       (line.substr(static_cast<std::size_t>(token.begin - 5), 5) == "self." ||
                                        line.substr(static_cast<std::size_t>(token.begin - 5), 5) == "self:");
                if (afterSelf) {
                    selfFields.emplace_back(word);
                } else {
                    words.emplace_back(word);
                }
            }
            start = stop + 1;
        }
    }

    if (context.declaringFunction) {
        // "function Nome:": os eventos que a engine chama.
        for (const ApiEntry& entry : kApi) {
            if (entry.scope.empty() && entry.kind == CompletionKind::Snippet) {
                const std::size_t before = ranked.size();
                offerApi(entry, 20);
                if (ranked.size() > before) {
                    ranked.back().second.insertText = std::string(entry.name) + std::string(entry.signature);
                }
            }
        }
    } else if (context.separator == ':') {
        // Métodos da entidade (e funções do próprio script, quando é self:).
        for (const ApiEntry& entry : kApi) {
            if (entry.scope == ":") {
                offerApi(entry, 10);
            }
        }
        if (context.scope == "self") {
            for (const std::string& field : selfFields) {
                offer(field, "função ou campo deste script", CompletionKind::Word, 0);
            }
        }
    } else if (context.separator == '.') {
        bool known = false;
        for (const ApiEntry& entry : kApi) {
            if (entry.scope == context.scope) {
                offerApi(entry, 10);
                known = true;
            }
        }
        if (context.scope == "self") {
            for (const std::string& field : selfFields) {
                offer(field, "campo deste script", CompletionKind::Field, 5);
            }
            known = true;
        }
        if (!known) {
            // Tabela desconhecida (do próprio script): sugere as palavras do arquivo.
            for (const std::string& word : words) {
                offer(word, std::string(kindLabel(CompletionKind::Word)), CompletionKind::Word, 0);
            }
        }
    } else {
        if (context.prefix.empty()) {
            return {}; // sem nada digitado, só depois de "." ou ":"
        }
        for (const std::string_view keyword : kKeywords) {
            offer(keyword, "palavra do Lua", CompletionKind::Keyword, 0);
        }
        offer("nil", "valor vazio", CompletionKind::Keyword, 0);
        offer("true", "verdadeiro", CompletionKind::Keyword, 0);
        offer("false", "falso", CompletionKind::Keyword, 0);
        for (const ApiEntry& entry : kApi) {
            if (entry.scope.empty()) {
                offerApi(entry, entry.kind == CompletionKind::Snippet ? -50 : 5);
            }
        }
        for (const std::string& word : words) {
            offer(word, std::string(kindLabel(CompletionKind::Word)), CompletionKind::Word, 8);
        }
    }

    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) {
            return a.first > b.first;
        }
        return a.second.label.size() < b.second.label.size();
    });
    std::vector<Completion> out;
    for (auto& [value, completion] : ranked) {
        if (out.size() >= maxResults) {
            break;
        }
        out.push_back(std::move(completion));
    }
    return out;
}

// ---------------------------------------------------------------------------
// Erros
// ---------------------------------------------------------------------------
std::optional<ErrorLocation> findErrorLocation(std::string_view text, std::string_view path) {
    std::size_t search = 0;
    while (true) {
        const std::size_t at = text.find(".lua:", search);
        if (at == std::string_view::npos) {
            return std::nullopt;
        }
        search = at + 5;
        std::size_t digits = at + 5;
        while (digits < text.size() && isDigit(text[digits])) {
            ++digits;
        }
        if (digits == at + 5 || digits - (at + 5) > 9 || digits >= text.size() || text[digits] != ':') {
            continue;
        }
        std::size_t begin = at;
        while (begin > 0) {
            const char c = text[begin - 1];
            if (c == ' ' || c == '\'' || c == '"' || c == '\n' || c == '\t' || c == '@' || c == '(' || c == '[') {
                break;
            }
            --begin;
        }
        ErrorLocation location;
        location.path = std::string(text.substr(begin, at + 4 - begin));
        if (!path.empty() && location.path != path) {
            continue;
        }
        location.line = std::stoi(std::string(text.substr(at + 5, digits - at - 5)));
        std::size_t messageBegin = digits + 1;
        while (messageBegin < text.size() && text[messageBegin] == ' ') {
            ++messageBegin;
        }
        const std::size_t messageEnd = std::min(text.find('\n', messageBegin), text.size());
        location.message = std::string(text.substr(messageBegin, messageEnd - messageBegin));
        return location;
    }
}

std::string explainLuaError(std::string_view message) {
    struct Hint {
        std::string_view pattern;
        std::string_view text;
    };
    static constexpr Hint kHints[] = {
        {"attempt to index a nil value", "tentou usar um campo de algo que é nil (variável vazia ou entidade não encontrada)"},
        {"attempt to call a nil value", "chamou uma função que não existe (nome errado? use \":\" nos métodos da entidade)"},
        {"attempt to perform arithmetic on a nil value", "fez conta com um valor nil (variável sem valor)"},
        {"attempt to perform arithmetic on a string value", "fez conta com um texto"},
        {"attempt to concatenate a nil value", "juntou texto com nil (use tostring)"},
        {"attempt to compare", "comparou valores de tipos diferentes"},
        {"'end' expected", "falta um \"end\" para fechar um bloco"},
        {"'=' expected", "falta \"=\" (ou uma palavra está escrita errado)"},
        {"')' expected", "falta fechar um parêntese"},
        {"'}' expected", "falta fechar uma chave"},
        {"'then' expected", "falta \"then\" depois da condição do if"},
        {"'do' expected", "falta \"do\" no for ou while"},
        {"unexpected symbol", "símbolo inesperado: confira a linha (vírgula, parêntese, palavra errada)"},
        {"function arguments expected", "faltam os parênteses da chamada: nome(...)"},
        {"syntax error near", "erro de sintaxe: a linha de cima pode estar incompleta"},
        {"unfinished string", "texto sem as aspas de fechamento"},
        {"<eof> expected", "sobrou um \"end\" ou outro fechamento"},
        {"precisa terminar com \"return\"", "o script precisa terminar com return e a tabela dele"},
        {"limite de instruções", "um laço que não termina"},
    };
    for (const Hint& hint : kHints) {
        if (message.find(hint.pattern) != std::string_view::npos) {
            return std::string(hint.text);
        }
    }
    return {};
}

} // namespace izi::code
