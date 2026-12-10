#include "izi/render/ShaderSources.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace izi::shaders {
namespace fs = std::filesystem;

namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string readText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

// "caminho/x.frag:12" -> ("x.frag", 12). O caminho pode ter ":" do drive no Windows (C:/...).
bool splitLocation(std::string_view text, std::string& file, int& line) {
    const std::size_t colon = text.rfind(':');
    if (colon == std::string_view::npos || colon + 1 >= text.size()) {
        return false;
    }
    int value = 0;
    const std::string_view digits = text.substr(colon + 1);
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (ec != std::errc() || end != digits.data() + digits.size()) {
        return false;
    }
    file = fs::path(std::string(text.substr(0, colon))).filename().string();
    line = value;
    return true;
}

} // namespace

bool isStageFile(const fs::path& path) {
    static const std::set<std::string> kStages{".vert", ".frag", ".comp", ".geom", ".tesc", ".tese"};
    return kStages.contains(lower(path.extension().string()));
}

bool isShaderSource(const fs::path& path) {
    return isStageFile(path) || lower(path.extension().string()) == ".glsl";
}

std::vector<std::string> includesOf(std::string_view source) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= source.size()) {
        std::size_t end = source.find('\n', start);
        if (end == std::string_view::npos) {
            end = source.size();
        }
        std::string_view line = trim(source.substr(start, end - start));
        start = end + 1;
        if (!line.starts_with('#')) {
            continue;
        }
        line = trim(line.substr(1));
        if (!line.starts_with("include")) {
            continue;
        }
        const std::size_t open = line.find('"');
        const std::size_t close = open == std::string_view::npos ? open : line.find('"', open + 1);
        if (close != std::string_view::npos) {
            out.emplace_back(line.substr(open + 1, close - open - 1));
        }
    }
    return out;
}

std::vector<fs::path> stagesAffectedBy(const fs::path& dir, const fs::path& changed) {
    std::error_code ec;
    std::map<std::string, std::vector<std::string>> includes; // arquivo -> includes
    std::vector<fs::path> stages;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec) || !isShaderSource(entry.path())) {
            continue;
        }
        includes[entry.path().filename().string()] = includesOf(readText(entry.path()));
        if (isStageFile(entry.path())) {
            stages.push_back(entry.path());
        }
    }
    std::sort(stages.begin(), stages.end());
    const std::string target = changed.filename().string();
    std::vector<fs::path> out;
    for (const fs::path& stage : stages) {
        // Busca nos includes a partir do estágio (com proteção contra ciclos).
        std::vector<std::string> pending{stage.filename().string()};
        std::set<std::string> seen;
        bool uses = false;
        while (!pending.empty() && !uses) {
            const std::string file = pending.back();
            pending.pop_back();
            if (!seen.insert(file).second) {
                continue;
            }
            if (file == target) {
                uses = true;
                break;
            }
            const auto it = includes.find(file);
            if (it != includes.end()) {
                for (const std::string& name : it->second) {
                    pending.push_back(fs::path(name).filename().string());
                }
            }
        }
        if (uses) {
            out.push_back(stage);
        }
    }
    return out;
}

std::vector<std::string> compilerArguments(const Compiler& compiler, const fs::path& source, const fs::path& output) {
    std::vector<std::string> args{compiler.executable.string()};
    if (!compiler.glslc) {
        args.emplace_back("-V");
    }
    args.push_back(source.string());
    args.emplace_back("-o");
    args.push_back(output.string());
    return args;
}

std::vector<Diagnostic> parseCompilerOutput(std::string_view output) {
    std::vector<Diagnostic> out;
    std::size_t start = 0;
    while (start < output.size()) {
        std::size_t end = output.find('\n', start);
        if (end == std::string_view::npos) {
            end = output.size();
        }
        const std::string_view line = trim(output.substr(start, end - start));
        start = end + 1;
        if (line.empty()) {
            continue;
        }
        Diagnostic diagnostic;
        // glslangValidator: "ERROR: caminho:12: 'x' : undeclared identifier"
        for (const auto& [prefix, error] : {std::pair<std::string_view, bool>{"ERROR: ", true}, {"WARNING: ", false}}) {
            if (!line.starts_with(prefix)) {
                continue;
            }
            std::string_view rest = line.substr(prefix.size());
            // Procura "arquivo:linha: " (o primeiro ": " depois de um número).
            for (std::size_t sep = rest.find(": "); sep != std::string_view::npos; sep = rest.find(": ", sep + 1)) {
                if (splitLocation(rest.substr(0, sep), diagnostic.file, diagnostic.line)) {
                    diagnostic.message = std::string(trim(rest.substr(sep + 2)));
                    break;
                }
            }
            if (diagnostic.message.empty()) {
                diagnostic.message = std::string(rest);
            }
            if (diagnostic.message.find("compilation terminated") != std::string::npos) {
                break; // consequência do erro anterior
            }
            diagnostic.error = error;
            out.push_back(diagnostic);
            break;
        }
        if (line.starts_with("ERROR: ") || line.starts_with("WARNING: ")) {
            continue;
        }
        // glslc: "caminho:12: error: 'x' : undeclared identifier"
        for (const auto& [tag, error] :
             {std::pair<std::string_view, bool>{": error: ", true}, {": warning: ", false}}) {
            const std::size_t at = line.find(tag);
            if (at == std::string_view::npos) {
                continue;
            }
            Diagnostic d;
            if (!splitLocation(line.substr(0, at), d.file, d.line)) {
                d.file = fs::path(std::string(line.substr(0, at))).filename().string();
            }
            d.error = error;
            d.message = std::string(trim(line.substr(at + tag.size())));
            out.push_back(d);
            break;
        }
    }
    // Com erros localizados, os resumos sem linha ("3 compilation errors", "Linking...")
    // só repetem o que já foi dito.
    const bool located = std::any_of(out.begin(), out.end(), [](const Diagnostic& d) { return d.line > 0; });
    if (located) {
        std::erase_if(out, [](const Diagnostic& d) { return d.line == 0; });
    }
    return out;
}

} // namespace izi::shaders
