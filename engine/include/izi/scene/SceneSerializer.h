#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace izi {

class Scene;

// Lê e grava cenas no formato .izscene (JSON legível, amigável a controle de versão).
// Carregar é atômico: se o arquivo tiver erro, a cena atual não é alterada.
class SceneSerializer {
public:
    static constexpr int kFormatVersion = 1;
    static constexpr const char* kFileExtension = ".izscene";

    static std::string toString(const Scene& scene);
    static bool fromString(Scene& scene, std::string_view text, std::string* error = nullptr);

    static bool save(const Scene& scene, const std::filesystem::path& path,
                     std::string* error = nullptr);
    static bool load(Scene& scene, const std::filesystem::path& path, std::string* error = nullptr);
};

} // namespace izi
