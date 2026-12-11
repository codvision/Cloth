#include "izi/asset/ProjectFiles.h"

#include "izi/asset/ModelLoader.h"
#include "izi/asset/Project.h"
#include "izi/audio/AudioClip.h"
#include "izi/core/Text.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace izi::project {

namespace fs = std::filesystem;

namespace {

FileResult fail(std::string message) {
    FileResult result;
    result.error = std::move(message);
    return result;
}

FileResult success(fs::path path) {
    FileResult result;
    result.ok = true;
    result.path = std::move(path);
    return result;
}

std::string display(const fs::path& path) {
    return text::fromPath(path.filename());
}

// `a` e `b` são o mesmo arquivo (no Windows, "Caixote.glb" e "caixote.glb" são).
bool sameEntry(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

bool insideOf(const fs::path& path, const fs::path& folder) {
    std::error_code ec;
    const fs::path p = fs::weakly_canonical(path, ec);
    const fs::path f = fs::weakly_canonical(folder, ec);
    auto pi = p.begin();
    for (auto fi = f.begin(); fi != f.end(); ++fi, ++pi) {
        if (pi == p.end() || *pi != *fi) {
            return false;
        }
    }
    return true;
}

std::string toUpperAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return out;
}

std::optional<std::string> readText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool writeText(const fs::path& path, const std::string& content) {
    // Grava ao lado e troca: uma queda no meio não corrompe a cena.
    fs::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << content;
        if (!out) {
            return false;
        }
    }
    std::error_code ec;
    fs::rename(temporary, path, ec);
    if (ec) {
        fs::remove(temporary, ec);
        return false;
    }
    return true;
}

bool mentions(const nlohmann::json& node, std::string_view relative) {
    if (node.is_string()) {
        return remapPath(node.get_ref<const std::string&>(), relative, relative).has_value();
    }
    if (node.is_array() || node.is_object()) {
        for (const auto& child : node) {
            if (mentions(child, relative)) {
                return true;
            }
        }
    }
    return false;
}

// Cada arquivo do projeto, pulando as pastas ignoradas.
template <class F>
void forEachProjectFile(const fs::path& root, F&& fn) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) {
            break;
        }
        if (it->is_directory(ec)) {
            if (isIgnoredFolder(text::fromPath(it->path().filename()))) {
                it.disable_recursion_pending();
            }
            continue;
        }
        fn(it->path());
    }
}

int remapJson(nlohmann::json& node, std::string_view from, std::string_view to) {
    int count = 0;
    if (node.is_string()) {
        if (auto changed = remapPath(node.get_ref<const std::string&>(), from, to)) {
            node = *changed;
            ++count;
        }
    } else if (node.is_array() || node.is_object()) {
        for (auto& child : node) {
            count += remapJson(child, from, to);
        }
    }
    return count;
}

} // namespace

std::optional<std::string> validateName(std::string_view name) {
    if (name.empty()) {
        return "o nome não pode ficar vazio";
    }
    if (name == "." || name == "..") {
        return "nome reservado";
    }
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20) {
            return "o nome tem caracteres de controle";
        }
        if (std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) {
            return std::string("o nome não pode ter o caractere ") + c + " (proibido no Windows)";
        }
    }
    if (name.back() == '.' || name.back() == ' ') {
        return "o nome não pode terminar com ponto ou espaço (o Windows os remove)";
    }
    // CON, PRN, AUX, NUL, COM1-9, LPT1-9: reservados no Windows, com ou sem extensão.
    const std::string base = toUpperAscii(name.substr(0, name.find('.')));
    static constexpr std::array<std::string_view, 4> kReserved{"CON", "PRN", "AUX", "NUL"};
    const bool numbered = base.size() == 4 && (base.starts_with("COM") || base.starts_with("LPT")) &&
                          base[3] >= '1' && base[3] <= '9';
    if (numbered || std::find(kReserved.begin(), kReserved.end(), base) != kReserved.end()) {
        return "\"" + std::string(name) + "\" é um nome reservado do Windows";
    }
    if (name.size() > 200) {
        return "nome longo demais";
    }
    return std::nullopt;
}

fs::path uniquePath(const fs::path& folder, std::string_view stem, std::string_view extension) {
    std::error_code ec;
    fs::path candidate = folder / text::toPath(std::string(stem) + std::string(extension));
    for (int n = 2; fs::exists(candidate, ec); ++n) {
        candidate = folder / text::toPath(std::string(stem) + " " + std::to_string(n) + std::string(extension));
    }
    return candidate;
}

FileResult createFolder(const fs::path& parent, std::string_view name) {
    if (auto problem = validateName(name)) {
        return fail(*problem);
    }
    const fs::path path = parent / text::toPath(name);
    std::error_code ec;
    if (fs::exists(path, ec)) {
        return fail("já existe \"" + std::string(name) + "\" nesta pasta");
    }
    fs::create_directories(path, ec);
    if (ec) {
        return fail("não foi possível criar a pasta: " + ec.message());
    }
    return success(path);
}

FileResult rename(const fs::path& from, std::string_view newName) {
    if (auto problem = validateName(newName)) {
        return fail(*problem);
    }
    std::error_code ec;
    if (!fs::exists(from, ec)) {
        return fail("\"" + display(from) + "\" não existe mais");
    }
    const fs::path to = from.parent_path() / text::toPath(newName);
    if (to == from) {
        return success(to);
    }
    if (fs::exists(to, ec) && !sameEntry(from, to)) {
        return fail("já existe \"" + std::string(newName) + "\" nesta pasta");
    }
    fs::rename(from, to, ec);
    if (ec) {
        return fail("não foi possível renomear: " + ec.message());
    }
    return success(to);
}

FileResult move(const fs::path& from, const fs::path& folder) {
    std::error_code ec;
    if (!fs::exists(from, ec)) {
        return fail("\"" + display(from) + "\" não existe mais");
    }
    if (!fs::is_directory(folder, ec)) {
        return fail("o destino não é uma pasta");
    }
    if (fs::is_directory(from, ec) && insideOf(folder, from)) {
        return fail("não dá para mover uma pasta para dentro dela mesma");
    }
    const fs::path to = folder / from.filename();
    if (sameEntry(from.parent_path(), folder)) {
        return success(from); // já está lá
    }
    if (fs::exists(to, ec)) {
        return fail("já existe \"" + display(from) + "\" em " + display(folder));
    }
    fs::rename(from, to, ec);
    if (ec == std::errc::cross_device_link) {
        // Outro disco: copia e apaga. (Outros erros, como arquivo em uso no Windows, não
        // caem aqui: copiar e não conseguir apagar deixaria o arquivo nos dois lugares.)
        ec.clear();
        fs::copy(from, to, fs::copy_options::recursive, ec);
        if (ec) {
            std::error_code ignored;
            fs::remove_all(to, ignored); // nada pela metade no destino
            return fail("não foi possível mover: " + ec.message());
        }
        fs::remove_all(from, ec);
        if (ec) {
            return fail("copiado para " + display(folder) + ", mas o original não pôde ser apagado: " + ec.message());
        }
    } else if (ec) {
        return fail("não foi possível mover: " + ec.message());
    }
    return success(to);
}

FileResult duplicate(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        return fail("\"" + display(path) + "\" não existe mais");
    }
    const bool directory = fs::is_directory(path, ec);
    const std::string stem = text::fromPath(directory ? path.filename() : path.stem()) + " copia";
    const std::string extension = directory ? std::string() : text::fromPath(path.extension());
    const fs::path to = uniquePath(path.parent_path(), stem, extension);
    fs::copy(path, to, fs::copy_options::recursive, ec);
    if (ec) {
        return fail("não foi possível duplicar: " + ec.message());
    }
    return success(to);
}

FileResult copyInto(const fs::path& source, const fs::path& folder) {
    std::error_code ec;
    if (!fs::exists(source, ec)) {
        return fail("\"" + display(source) + "\" não existe");
    }
    fs::create_directories(folder, ec);
    const bool directory = fs::is_directory(source, ec);
    if (directory && insideOf(folder, source)) {
        return fail("não dá para copiar uma pasta para dentro dela mesma");
    }
    const fs::path to = directory ? uniquePath(folder, text::fromPath(source.filename()))
                                  : uniquePath(folder, text::fromPath(source.stem()), text::fromPath(source.extension()));
    fs::copy(source, to, fs::copy_options::recursive, ec);
    if (ec) {
        return fail("não foi possível copiar \"" + display(source) + "\": " + ec.message());
    }
    return success(to);
}

FileResult moveToTrash(const fs::path& path, const fs::path& projectRoot) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        return fail("\"" + display(path) + "\" não existe mais");
    }
#ifdef _WIN32
    (void)projectRoot;
    // Lixeira do Windows: dá para restaurar pelo Explorer.
    std::wstring from = fs::absolute(path, ec).make_preferred().wstring();
    from.push_back(L'\0'); // a lista termina com dois zeros
    SHFILEOPSTRUCTW operation{};
    operation.wFunc = FO_DELETE;
    operation.pFrom = from.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    if (SHFileOperationW(&operation) != 0 || operation.fAnyOperationsAborted) {
        return fail("não foi possível mandar \"" + display(path) + "\" para a Lixeira");
    }
    return success({});
#else
    const auto stamp = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    // Uma pasta por exclusão: dois arquivos de mesmo nome apagados no mesmo segundo não colidem.
    fs::path trash = projectRoot / ".lixeira" / std::to_string(stamp);
    for (int n = 2; fs::exists(trash / path.filename(), ec); ++n) {
        trash = projectRoot / ".lixeira" / (std::to_string(stamp) + "-" + std::to_string(n));
    }
    fs::create_directories(trash, ec);
    FileResult moved = move(path, trash);
    if (!moved.ok) {
        return fail("não foi possível excluir: " + moved.error);
    }
    return moved;
#endif
}

std::string defaultFolderFor(const fs::path& file) {
    std::string extension = text::fromPath(file.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    if (isModelFile(file)) {
        return "modelos";
    }
    if (isAudioFile(file)) {
        return "sons";
    }
    if (isImageFile(file)) {
        return "texturas";
    }
    if (extension == ".lua") {
        return "scripts";
    }
    if (extension == ".izscene") {
        return "cenas";
    }
    if (extension == ".izprefab") {
        return "prefabs";
    }
    return {};
}

std::optional<std::string> remapPath(std::string_view value, std::string_view from, std::string_view to) {
    if (from.empty() || value.size() < from.size() || value.substr(0, from.size()) != from) {
        return std::nullopt;
    }
    if (value.size() == from.size()) {
        return std::string(to);
    }
    if (value[from.size()] != '/') {
        return std::nullopt; // "modelos/caixa" não casa com "modelos/caixa2.glb"
    }
    return std::string(to) + std::string(value.substr(from.size()));
}

std::optional<std::string> remapJsonText(std::string_view text, std::string_view from, std::string_view to,
                                         int* count) {
    nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    if (root.is_discarded()) {
        return std::nullopt;
    }
    const int changed = remapJson(root, from, to);
    if (count) {
        *count = changed;
    }
    if (changed == 0) {
        return std::nullopt;
    }
    return root.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

ReferenceReport updateReferences(const fs::path& root, std::string_view from, std::string_view to) {
    ReferenceReport report;
    if (from.empty() || from == to) {
        return report;
    }
    std::error_code ec;
    auto visit = [&](const fs::path& file) {
        const std::string extension = text::fromPath(file.extension());
        const bool data = extension == ".izscene" || extension == ".izprefab" ||
                          file.filename() == kProjectFileName;
        if (data) {
            const auto content = readText(file);
            if (!content) {
                report.errors.push_back("não foi possível ler " + relativeAssetPath(root, file));
                return;
            }
            int count = 0;
            if (const auto updated = remapJsonText(*content, from, to, &count)) {
                if (writeText(file, *updated)) {
                    ++report.files;
                    report.references += count;
                } else {
                    report.errors.push_back("não foi possível gravar " + relativeAssetPath(root, file));
                }
            }
        } else if (extension == ".lua") {
            if (const auto content = readText(file); content && content->find(from) != std::string::npos) {
                report.scripts.push_back(relativeAssetPath(root, file));
            }
        }
    };
    visit(root / kProjectFileName);
    forEachProjectFile(root, [&](const fs::path& file) {
        if (file.filename() != kProjectFileName) {
            visit(file);
        }
    });
    std::sort(report.scripts.begin(), report.scripts.end());
    return report;
}

std::vector<std::string> findReferences(const fs::path& root, std::string_view relative) {
    std::vector<std::string> users;
    if (relative.empty()) {
        return users;
    }
    forEachProjectFile(root, [&](const fs::path& file) {
        const std::string extension = text::fromPath(file.extension());
        if (extension != ".izscene" && extension != ".izprefab") {
            return;
        }
        const auto content = readText(file);
        if (!content || content->find(relative) == std::string::npos) {
            return; // atalho: nem aparece no texto
        }
        const nlohmann::json json = nlohmann::json::parse(*content, nullptr, false);
        if (!json.is_discarded() && mentions(json, relative)) {
            users.push_back(relativeAssetPath(root, file));
        }
    });
    std::sort(users.begin(), users.end());
    return users;
}

std::vector<fs::path> search(const fs::path& root, std::string_view query, std::size_t limit) {
    std::vector<fs::path> found;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator() && found.size() < limit; it.increment(ec)) {
        if (ec) {
            break;
        }
        const std::string name = text::fromPath(it->path().filename());
        const bool directory = it->is_directory(ec);
        if (directory && isIgnoredFolder(name)) {
            it.disable_recursion_pending();
            continue;
        }
        if (name == kProjectFileName || name.ends_with(".tmp")) {
            continue;
        }
        if (text::containsFolded(name, query)) {
            found.push_back(fs::relative(it->path(), root, ec));
        }
    }
    return found;
}

} // namespace izi::project
