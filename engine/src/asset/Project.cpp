#include "izi/asset/Project.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <system_error>

namespace izi::project {

std::filesystem::path findRoot(const std::filesystem::path& file) {
    std::error_code ec;
    std::filesystem::path start = std::filesystem::absolute(file, ec).parent_path();
    for (std::filesystem::path dir = start; !dir.empty(); dir = dir.parent_path()) {
        if (std::filesystem::exists(dir / kProjectFileName, ec)) {
            return dir;
        }
        if (dir == dir.root_path()) {
            break;
        }
    }
    return start;
}

bool isIgnoredFolder(std::string_view folderName) {
    return folderName.starts_with('.') || folderName == "build" || folderName == "exportar" ||
           folderName == "perfil"; // capturas do profiler
}

std::optional<Info> open(const std::filesystem::path& root) {
    std::ifstream in(root / kProjectFileName);
    if (!in) {
        return std::nullopt;
    }
    Info info;
    info.root = root;
    const nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_object() && j.contains("name") && j["name"].is_string()) {
        info.name = j["name"].get<std::string>();
    } else {
        info.name = root.filename().string();
    }
    if (j.is_object() && j.contains("controles")) {
        info.input = InputMap::fromJson(j["controles"]);
    }
    return info;
}

bool saveInputMap(const std::filesystem::path& root, const InputMap& map, std::string* error) {
    const std::filesystem::path file = root / kProjectFileName;
    nlohmann::json j = nlohmann::json::object();
    if (std::ifstream in(file); in) {
        j = nlohmann::json::parse(in, nullptr, false);
        if (!j.is_object()) {
            if (error) {
                *error = "o arquivo de projeto está corrompido";
            }
            return false;
        }
    } else {
        j = {{"format", "izi-project"}, {"version", 1}, {"name", root.filename().string()}};
    }
    if (map == InputMap::defaults()) {
        j.erase("controles"); // padrão: o arquivo continua enxuto
    } else {
        j["controles"] = map.toJson();
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    if (!out) {
        if (error) {
            *error = "não foi possível gravar " + file.string();
        }
        return false;
    }
    return true;
}

bool create(const std::filesystem::path& root, std::string_view name, std::string* error) {
    std::error_code ec;
    for (const char* dir : {"", "cenas", "modelos", "prefabs", "scripts", "sons", "texturas"}) {
        std::filesystem::create_directories(root / dir, ec);
        if (ec) {
            if (error) {
                *error = "não foi possível criar " + (root / dir).string() + ": " + ec.message();
            }
            return false;
        }
    }
    // Jogos exportados não vão para o controle de versão.
    if (!std::filesystem::exists(root / ".gitignore", ec)) {
        std::ofstream(root / ".gitignore") << "exportar/\nperfil/\n";
    }
    std::ofstream out(root / kProjectFileName);
    out << nlohmann::json{{"format", "izi-project"}, {"version", 1}, {"name", std::string(name)}}
               .dump(2, ' ', false, nlohmann::json::error_handler_t::replace)
        << '\n';
    if (!out) {
        if (error) {
            *error = "não foi possível gravar o arquivo de projeto";
        }
        return false;
    }
    return true;
}

std::string relativeAssetPath(const std::filesystem::path& root, const std::filesystem::path& path) {
    std::error_code ec;
    const std::filesystem::path relative =
        std::filesystem::relative(std::filesystem::absolute(path, ec),
                                  std::filesystem::absolute(root, ec), ec);
    if (ec || relative.empty()) {
        return {};
    }
    const std::string text = relative.generic_string();
    if (text.starts_with("..")) {
        return {};
    }
    return text;
}

} // namespace izi::project
