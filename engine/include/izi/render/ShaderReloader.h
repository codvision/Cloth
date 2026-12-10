#pragma once

#include "izi/render/ShaderSources.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace izi {

// Recarrega shaders sem fechar o programa: vigia a pasta dos fontes GLSL, recompila com o
// glslangValidator/glslc (num processo à parte, fora da thread principal) os estágios
// afetados e grava os .spv novos onde a engine os lê. Depois, quem chamou recria os
// pipelines (SceneRenderer::reloadPipelines). Um shader com erro não substitui o .spv
// antigo: o jogo continua com a versão que funcionava e o erro vai para o log.
//
// Usa os caminhos gravados quando a engine foi compilada. Numa cópia sem os fontes ou sem
// o compilador (como o jogo exportado), available() é falso e nada acontece.
class ShaderReloader {
public:
    ShaderReloader();
    ShaderReloader(std::filesystem::path sourceDir, shaders::Compiler compiler, std::filesystem::path outputDir);
    ~ShaderReloader();
    ShaderReloader(const ShaderReloader&) = delete;
    ShaderReloader& operator=(const ShaderReloader&) = delete;

    // O compilador e a pasta de fontes que a engine usou ao ser compilada.
    static shaders::Compiler builtInCompiler();
    static std::filesystem::path builtInSourceDir();

    bool available() const { return reason_.empty(); }
    const std::string& unavailableReason() const { return reason_; }
    const std::filesystem::path& sourceDir() const { return sourceDir_; }

    void setAutomatic(bool automatic) { automatic_ = automatic; }
    bool automatic() const { return automatic_; }

    void requestAll(); // recompila todos os estágios no próximo poll
    bool busy() const { return job_.valid(); }

    // Uma vez por quadro, na thread principal. true: há .spv novos, recrie os pipelines.
    bool poll();

    const std::vector<shaders::Diagnostic>& diagnostics() const { return diagnostics_; }

private:
    struct StageResult {
        std::filesystem::path stage;
        std::filesystem::path temporary;
        bool ok = false;
        std::string output;
    };
    struct JobResult {
        std::vector<StageResult> stages;
        double seconds = 0.0;
    };

    void scan();
    void start(std::vector<std::filesystem::path> stages);
    bool finish(JobResult result);

    std::filesystem::path sourceDir_;
    shaders::Compiler compiler_;
    std::filesystem::path outputDir_;
    std::string reason_;
    bool automatic_ = true;
    bool all_ = false;

    using Clock = std::chrono::steady_clock;
    Clock::time_point nextScan_{};
    Clock::time_point lastChange_{};
    std::map<std::filesystem::path, std::filesystem::file_time_type> times_;
    std::set<std::filesystem::path> changed_; // esperando os arquivos pararem de mudar
    std::future<JobResult> job_;
    std::vector<shaders::Diagnostic> diagnostics_;
};

} // namespace izi
