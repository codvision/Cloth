#pragma once

#include "izi/scene/Entity.h"

#include <entt/entity/entity.hpp>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace izi {

class Scene;

// Lê e grava cenas no formato .izscene (JSON legível, amigável a controle de versão).
// Carregar é atômico: se o arquivo tiver erro, a cena atual não é alterada.
class SceneSerializer {
public:
    static constexpr int kFormatVersion = 2; // 2: Z para cima e física 3D (a 1 é convertida ao ler)
    static constexpr const char* kFileExtension = ".izscene";
    static constexpr const char* kPrefabExtension = ".izprefab";
    static constexpr const char* kFormatName = "izi-scene";
    static constexpr const char* kPrefabFormatName = "izi-prefab";

    static std::string toString(const Scene& scene);
    static bool fromString(Scene& scene, std::string_view text, std::string* error = nullptr);

    static bool save(const Scene& scene, const std::filesystem::path& path,
                     std::string* error = nullptr);
    static bool load(Scene& scene, const std::filesystem::path& path, std::string* error = nullptr);

    // ---- Prefabs e copiar/colar ------------------------------------------
    // Entidades (com os filhos) como texto. Usado por prefabs (.izprefab) e pela área de
    // transferência.
    static std::string entitiesToString(const Scene& scene, std::span<const entt::entity> roots);
    // Cria cópias (com UUIDs novos) das entidades do texto. Referências internas (pai,
    // alvo de câmera) são refeitas. Devolve as raízes criadas (vazio em caso de erro).
    static std::vector<Entity> instantiate(Scene& scene, std::string_view text,
                                           std::string* error = nullptr);

    // Gravação segura (arquivo temporário + renomear) e leitura de texto.
    static bool saveText(const std::string& text, const std::filesystem::path& path,
                         std::string* error = nullptr);
    static std::optional<std::string> loadText(const std::filesystem::path& path,
                                               std::string* error = nullptr);
};

} // namespace izi
