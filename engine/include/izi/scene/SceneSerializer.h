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

    // ---- Prefabs ligados ---------------------------------------------------
    // Como instantiate(), mas as entidades criadas ficam ligadas ao prefab `path`.
    static std::vector<Entity> instantiatePrefab(Scene& scene, std::string_view text, const std::string& path,
                                                 std::string* error = nullptr);
    // Texto do prefab a partir de `root` e dos filhos. A entidade vira (ou continua) uma
    // instância ligada a `path`, sem nenhuma alteração própria.
    static std::string makePrefab(Scene& scene, Entity root, const std::string& path);
    // Anota nas instâncias o que mudou em relação a `base` (o prefab da última
    // sincronização): essas mudanças sobrevivem às próximas.
    static void recordPrefabOverrides(Scene& scene, Entity root, std::string_view base);
    // Traz o conteúdo do prefab para a instância, menos o que ela mudou. Cria e apaga
    // filhos conforme o prefab. Devolve true se algo mudou.
    static bool syncPrefab(Scene& scene, Entity root, std::string_view text, std::string* error = nullptr);
    // Esquece as alterações da instância (menos posição e rotação da raiz) e sincroniza.
    static bool revertPrefab(Scene& scene, Entity root, std::string_view text, std::string* error = nullptr);
    // A instância vira entidades comuns.
    static void unlinkPrefab(Scene& scene, Entity root);
    // Sincroniza todas as instâncias com os arquivos de prefab do projeto `root` (o jogo faz
    // isso ao abrir uma cena, para nunca mostrar uma cópia velha). Devolve quantas mudaram.
    static int syncPrefabsFromDisk(Scene& scene, const std::filesystem::path& root);
    // Raízes das instâncias de `path` (vazio: de todos os prefabs).
    static std::vector<Entity> prefabInstances(Scene& scene, std::string_view path = {});
    // Raiz da instância a que a entidade pertence (ou nula).
    static Entity prefabRoot(Scene& scene, Entity entity);

    // Gravação segura (arquivo temporário + renomear) e leitura de texto.
    static bool saveText(const std::string& text, const std::filesystem::path& path,
                         std::string* error = nullptr);
    static std::optional<std::string> loadText(const std::filesystem::path& path,
                                               std::string* error = nullptr);
};

} // namespace izi
