#pragma once

#include <cstdint>
#include <string>

namespace izi {

// Como o GameMode põe o jogador em jogo quando a cena começa (veja docs/GAMEPLAY.md).
enum class PlayerSpawnPolicy : std::uint8_t {
    // Usa o que a cena já tem: um Pawn com "possuir: jogador" ou um personagem antigo com
    // "Jogador" marcado (este continua lendo a entrada direto). Sem nenhum dos dois, cria o
    // Pawn padrão num Início do jogador, se houver um. Sem início, a cena fica sem jogador.
    Auto,
    // Sempre cria o Pawn padrão no Início do jogador. Sem início: na origem do mundo (com aviso).
    AtPlayerStart,
    // Não cria nem possui nada (cenas de menu, cutscenes, testes).
    Disabled,
};
const char* playerSpawnPolicyKey(PlayerSpawnPolicy policy);   // "auto", "playerStart", "disabled"
const char* playerSpawnPolicyLabel(PlayerSpawnPolicy policy); // "Automático", "No início do jogador", "Desligado"

// Regras de jogo da cena (salvas no arquivo, no campo "gameMode").
struct GameModeSettings {
    PlayerSpawnPolicy policy = PlayerSpawnPolicy::Auto;
    std::string defaultPawn = "PlayerCharacter";        // tipo registrado do Pawn padrão
    std::string defaultPawnPrefab;                      // prefab do Pawn padrão (vale mais que o tipo)
    std::string playerController = "PlayerController"; // tipo do controlador do jogador
    std::string startTag;                               // só Inícios com esta marca (vazio = qualquer)

    bool operator==(const GameModeSettings&) const = default;
};

} // namespace izi
