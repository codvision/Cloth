#include "izi/asset/GamePackage.h"

#include "izi/asset/Project.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <array>
#include <cctype>
#include <format>
#include <set>
#include <system_error>

namespace izi {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::string toString(const GameManifest& manifest) {
    const json j = {
        {"format", "izi-game"},
        {"version", 1},
        {"name", manifest.name},
        {"startScene", manifest.startScene},
        {"width", manifest.width},
        {"height", manifest.height},
        {"fullscreen", manifest.fullscreen},
        {"vsync", manifest.vsync},
    };
    return j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

std::optional<GameManifest> parseGameManifest(const std::string& text, std::string* error) {
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        if (error) {
            *error = "jogo.json não é um JSON válido";
        }
        return std::nullopt;
    }
    // Campo com tipo errado (arquivo editado à mão) fica com o padrão, sem exceção.
    const auto string = [&](const char* key, std::string fallback) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
    };
    const auto flag = [&](const char* key, bool fallback) {
        const auto it = j.find(key);
        return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
    };
    const auto integer = [&](const char* key, int fallback, int low, int high) {
        const auto it = j.find(key);
        if (it == j.end() || !it->is_number() || !std::isfinite(it->get<double>())) {
            return std::clamp(fallback, low, high);
        }
        return static_cast<int>(std::clamp(it->get<double>(), static_cast<double>(low), static_cast<double>(high)));
    };
    GameManifest manifest;
    manifest.name = string("name", manifest.name);
    manifest.startScene = string("startScene", {});
    manifest.width = integer("width", manifest.width, 320, 16384);
    manifest.height = integer("height", manifest.height, 240, 16384);
    manifest.fullscreen = flag("fullscreen", manifest.fullscreen);
    manifest.vsync = flag("vsync", manifest.vsync);
    if (manifest.startScene.empty()) {
        if (error) {
            *error = "jogo.json não diz qual cena abrir (startScene)";
        }
        return std::nullopt;
    }
    return manifest;
}

std::string executableName(const std::string& gameName) {
    // Sem caracteres proibidos no Windows (\ / : * ? " < > |) nem de controle; acentos ficam.
    std::string out;
    for (const char c : gameName) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos) {
            continue;
        }
        out += c;
    }
    // Sem espaços e pontos nas pontas (o Windows não aceita nomes terminados em ponto).
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.')) {
        out.erase(out.begin());
    }
    return out.empty() ? "Jogo" : out;
}

bool isSourceOnlyFile(const fs::path& path) {
    static const std::set<std::string> kSourceExtensions = {
        ".blend", ".blend1", ".blend2", ".psd", ".kra", ".xcf", ".spp", ".max", ".ma", ".mb",
        ".ztl", ".aup3", ".flp", ".als", ".tmp", ".bak", ".swp",
    };
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::string name = path.filename().string();
    return kSourceExtensions.contains(ext) || name.ends_with('~') || name == "Thumbs.db" || name == ".DS_Store";
}

namespace {

fs::path u8path(const std::string& text) {
    return fs::path(reinterpret_cast<const char8_t*>(text.c_str()));
}

// `inner` é `outer` ou está dentro dela?
bool isInside(const fs::path& inner, const fs::path& outer) {
    auto i = inner.begin();
    for (auto o = outer.begin(); o != outer.end(); ++o, ++i) {
        if (i == inner.end() || *i != *o) {
            return false;
        }
    }
    return true;
}

// Caminhos de arquivos usados pelas cenas, para avisar o que falta antes de alguém jogar.
void checkSceneAssets(const fs::path& root, const fs::path& scenePath, std::vector<std::string>& warnings) {
    Scene scene;
    std::string error;
    const std::string sceneName = project::relativeAssetPath(root, scenePath);
    if (!SceneSerializer::load(scene, scenePath, &error)) {
        warnings.push_back(std::format("{}: não abriu ({})", sceneName, error));
        return;
    }
    std::set<std::string> missing;
    const auto check = [&](const std::string& path) {
        if (path.empty() || path.find('.') == std::string::npos) {
            return; // primitivas ("cube", "sphere"...) não são arquivos
        }
        std::error_code ec;
        if (!fs::is_regular_file(root / u8path(path), ec)) {
            missing.insert(path);
        }
    };
    entt::registry& registry = scene.registry();
    for (auto [e, c] : registry.view<MeshRendererComponent>().each()) {
        check(c.mesh);
    }
    for (auto [e, c] : registry.view<AudioSourceComponent>().each()) {
        check(c.clip);
    }
    for (auto [e, c] : registry.view<CharacterAudioComponent>().each()) {
        check(c.jumpClip);
        check(c.landClip);
        check(c.stepClip);
    }
    for (auto [e, c] : registry.view<ScriptComponent>().each()) {
        check(c.path);
    }
    for (const std::string& path : missing) {
        warnings.push_back(std::format("{} usa '{}', que não existe no projeto", sceneName, path));
    }
}

} // namespace

PackageReport packageGame(const PackageOptions& options) {
    PackageReport report;
    const auto fail = [&](std::string message) {
        report.ok = false;
        report.error = std::move(message);
        return report;
    };
    std::error_code ec;

    // ---- Conferências antes de mexer em qualquer arquivo
    const fs::path root = fs::weakly_canonical(options.projectRoot, ec);
    if (ec || !fs::is_directory(root, ec)) {
        return fail("Pasta do projeto não encontrada");
    }
    const GameManifest& manifest = options.manifest;
    if (manifest.startScene.empty()) {
        return fail("Escolha a cena inicial do jogo");
    }
    if (!fs::is_regular_file(root / u8path(manifest.startScene), ec)) {
        return fail("A cena inicial não existe: " + manifest.startScene);
    }
    if (!fs::is_regular_file(options.playerExecutable, ec)) {
        return fail("Player não encontrado (" + options.playerExecutable.string() +
                    "). Compile a engine com IZI_BUILD_PLAYER ligado.");
    }
    if (!fs::is_directory(options.shaderDir, ec)) {
        return fail("Shaders não encontrados em " + options.shaderDir.string());
    }
    if (options.output.empty()) {
        return fail("Escolha a pasta de destino");
    }
    const fs::path output = fs::weakly_canonical(fs::absolute(options.output, ec), ec);
    if (isInside(root, output)) {
        return fail("A pasta de destino não pode ser o projeto nem uma pasta que o contém");
    }
    if (fs::exists(output, ec)) {
        if (!fs::is_directory(output, ec)) {
            return fail("O destino existe e não é uma pasta: " + output.string());
        }
        const bool empty = fs::directory_iterator(output, ec) == fs::directory_iterator();
        if (!empty) {
            if (!fs::exists(output / GameManifest::kFileName, ec)) {
                return fail("A pasta de destino já tem outros arquivos. Escolha uma pasta vazia.");
            }
            // Exportação anterior: substitui por inteiro (nada de arquivos velhos sobrando).
            for (const auto& entry : fs::directory_iterator(output, ec)) {
                fs::remove_all(entry.path(), ec);
                if (ec) {
                    return fail("Não foi possível limpar a exportação anterior: " + ec.message());
                }
            }
        }
    }
    fs::create_directories(output, ec);
    if (ec) {
        return fail("Não foi possível criar a pasta de destino: " + ec.message());
    }

    const auto copyFile = [&](const fs::path& from, const fs::path& to) -> bool {
        std::error_code copyError;
        fs::create_directories(to.parent_path(), copyError);
        if (!copyError) {
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, copyError);
        }
        if (copyError) {
            report.error = "Falha ao copiar " + from.string() + ": " + copyError.message();
            return false;
        }
        ++report.files;
        report.bytes += fs::file_size(to, copyError);
        return true;
    };

    // ---- Executável (o player com o nome do jogo)
    report.executable = output / u8path(executableName(manifest.name) + options.playerExecutable.extension().string());
    if (!copyFile(options.playerExecutable, report.executable)) {
        return report;
    }
    fs::permissions(report.executable,
                    fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add, ec);

    // ---- Shaders
    for (const auto& entry : fs::directory_iterator(options.shaderDir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".spv" &&
            !copyFile(entry.path(), output / "shaders" / entry.path().filename())) {
            return report;
        }
    }

    // ---- Recursos do player (fonte do menu de pausa)
    if (!options.resourceDir.empty() && fs::is_directory(options.resourceDir, ec)) {
        for (auto it = fs::recursive_directory_iterator(options.resourceDir, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (it->is_regular_file(ec) && it->path().extension() == ".ttf" &&
                !copyFile(it->path(), output / "resources" / it->path().lexically_relative(options.resourceDir))) {
                return report;
            }
        }
        ec.clear();
    }

    // ---- Conteúdo do projeto
    const fs::path content = output / GameManifest::kContentFolder;
    std::vector<fs::path> scenes;
    std::error_code walk; // só para a varredura: outros erros não interrompem o laço
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, walk);
         !walk && it != fs::recursive_directory_iterator(); it.increment(walk)) {
        const fs::path& path = it->path();
        std::error_code local;
        if (it->is_directory(local)) {
            if (project::isIgnoredFolder(path.filename().string()) || isInside(fs::weakly_canonical(path, local), output)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(local) || isSourceOnlyFile(path) || path.filename().string().starts_with('.')) {
            continue;
        }
        if (path.extension() == SceneSerializer::kFileExtension) {
            scenes.push_back(path);
        }
        if (!copyFile(path, content / path.lexically_relative(root))) {
            return report;
        }
    }
    if (walk) {
        return fail("Falha ao ler o projeto: " + walk.message());
    }

    // ---- Manifesto
    std::string error;
    if (!SceneSerializer::saveText(toString(manifest), output / GameManifest::kFileName, &error)) {
        return fail(error);
    }
    ++report.files;

    std::sort(scenes.begin(), scenes.end());
    for (const fs::path& scene : scenes) {
        checkSceneAssets(root, scene, report.warnings);
    }
    report.ok = true;
    return report;
}

} // namespace izi
