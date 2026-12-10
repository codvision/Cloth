#include "izi/render/ShaderReloader.h"

#include "izi/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <format>

#ifndef IZI_SHADER_SOURCE_DIR
#define IZI_SHADER_SOURCE_DIR ""
#endif
#ifndef IZI_SHADER_COMPILER
#define IZI_SHADER_COMPILER ""
#endif
#ifndef IZI_SHADER_GLSLC
#define IZI_SHADER_GLSLC 0
#endif

namespace izi {
namespace fs = std::filesystem;

namespace {

constexpr auto kScanInterval = std::chrono::milliseconds(400);
constexpr auto kSettle = std::chrono::milliseconds(200); // editores gravam em mais de um passo

fs::path defaultOutputDir() {
    const char* base = SDL_GetBasePath();
    return fs::path(base ? base : "") / "shaders";
}

// Roda o compilador e devolve a saída (stdout e stderr juntos).
bool runCompiler(const std::vector<std::string>& args, std::string& output) {
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const std::string& arg : args) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);

    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!process) {
        output = std::string("não foi possível iniciar o compilador: ") + SDL_GetError();
        return false;
    }
    std::size_t size = 0;
    int exitCode = -1;
    void* data = SDL_ReadProcess(process, &size, &exitCode);
    if (data) {
        output.assign(static_cast<const char*>(data), size);
        SDL_free(data);
    }
    SDL_DestroyProcess(process);
    return exitCode == 0;
}

} // namespace

shaders::Compiler ShaderReloader::builtInCompiler() {
    return shaders::Compiler{IZI_SHADER_COMPILER, IZI_SHADER_GLSLC != 0};
}

fs::path ShaderReloader::builtInSourceDir() {
    return IZI_SHADER_SOURCE_DIR;
}

ShaderReloader::ShaderReloader() : ShaderReloader(builtInSourceDir(), builtInCompiler(), defaultOutputDir()) {}

ShaderReloader::ShaderReloader(fs::path sourceDir, shaders::Compiler compiler, fs::path outputDir)
    : sourceDir_(std::move(sourceDir)), compiler_(std::move(compiler)), outputDir_(std::move(outputDir)) {
    std::error_code ec;
    if (sourceDir_.empty() || !fs::is_directory(sourceDir_, ec)) {
        reason_ = "os fontes dos shaders não estão nesta cópia da engine";
    } else if (compiler_.executable.empty() || !fs::exists(compiler_.executable, ec)) {
        reason_ = "o compilador de shaders (glslangValidator ou glslc) não foi encontrado";
    } else if (!fs::is_directory(outputDir_, ec)) {
        reason_ = "a pasta dos shaders compilados não existe";
    }
    if (available()) {
        scan(); // só registra os horários atuais
        changed_.clear();
    }
}

ShaderReloader::~ShaderReloader() {
    if (job_.valid()) {
        job_.wait();
    }
}

void ShaderReloader::requestAll() {
    all_ = true;
}

void ShaderReloader::scan() {
    std::error_code ec;
    std::set<fs::path> present;
    for (const auto& entry : fs::directory_iterator(sourceDir_, ec)) {
        if (!entry.is_regular_file(ec) || !shaders::isShaderSource(entry.path())) {
            continue;
        }
        present.insert(entry.path());
        const fs::file_time_type time = entry.last_write_time(ec);
        const auto it = times_.find(entry.path());
        if (it == times_.end() || it->second != time) {
            if (it != times_.end()) { // arquivo novo não conta: só depois de ser editado
                changed_.insert(entry.path());
                lastChange_ = Clock::now();
            }
            times_[entry.path()] = time;
        }
    }
    std::erase_if(times_, [&](const auto& item) { return !present.contains(item.first); });
}

bool ShaderReloader::poll() {
    if (!available()) {
        return false;
    }
    if (job_.valid()) {
        if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return false;
        }
        return finish(job_.get());
    }
    const Clock::time_point now = Clock::now();
    if (automatic_ && now >= nextScan_) {
        nextScan_ = now + kScanInterval;
        scan();
    }
    if (all_) {
        all_ = false;
        changed_.clear();
        std::vector<fs::path> stages;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(sourceDir_, ec)) {
            if (entry.is_regular_file(ec) && shaders::isStageFile(entry.path())) {
                stages.push_back(entry.path());
            }
        }
        std::sort(stages.begin(), stages.end());
        start(std::move(stages));
        return false;
    }
    if (!changed_.empty() && now - lastChange_ >= kSettle) {
        std::set<fs::path> stages;
        for (const fs::path& file : changed_) {
            for (fs::path& stage : shaders::stagesAffectedBy(sourceDir_, file)) {
                stages.insert(std::move(stage));
            }
        }
        changed_.clear();
        if (!stages.empty()) {
            start({stages.begin(), stages.end()});
        }
    }
    return false;
}

void ShaderReloader::start(std::vector<fs::path> stages) {
    if (stages.empty()) {
        return;
    }
    std::string names;
    for (const fs::path& stage : stages) {
        names += (names.empty() ? "" : ", ") + stage.filename().string();
    }
    log::info("Compilando shaders: {}", names);
    job_ = std::async(std::launch::async, [stages = std::move(stages), compiler = compiler_, out = outputDir_] {
        const auto begin = Clock::now();
        JobResult result;
        for (const fs::path& stage : stages) {
            StageResult r;
            r.stage = stage;
            r.temporary = out / (stage.filename().string() + ".spv.novo");
            r.ok = runCompiler(shaders::compilerArguments(compiler, stage, r.temporary), r.output);
            result.stages.push_back(std::move(r));
        }
        result.seconds = std::chrono::duration<double>(Clock::now() - begin).count();
        return result;
    });
}

bool ShaderReloader::finish(JobResult result) {
    diagnostics_.clear();
    std::string done;
    int failed = 0;
    for (const StageResult& stage : result.stages) {
        std::error_code ec;
        const std::string name = stage.stage.filename().string();
        if (stage.ok) {
            const fs::path target = outputDir_ / (name + ".spv");
            fs::rename(stage.temporary, target, ec);
            if (ec) { // alguns sistemas não trocam por cima de um arquivo existente
                ec.clear();
                fs::remove(target, ec);
                fs::rename(stage.temporary, target, ec);
            }
            if (ec) {
                log::error("Shader {}: não foi possível trocar o .spv ({})", name, ec.message());
                fs::remove(stage.temporary, ec);
                ++failed;
                continue;
            }
            done += (done.empty() ? "" : ", ") + name;
            for (shaders::Diagnostic& d : shaders::parseCompilerOutput(stage.output)) {
                if (!d.error) {
                    log::warn("{}:{}: {}", d.file.empty() ? name : d.file, d.line, d.message);
                    diagnostics_.push_back(std::move(d));
                }
            }
            continue;
        }
        ++failed;
        fs::remove(stage.temporary, ec);
        std::vector<shaders::Diagnostic> found = shaders::parseCompilerOutput(stage.output);
        if (found.empty()) {
            found.push_back({name, 0, true, stage.output.empty() ? "falhou sem mensagem" : stage.output});
        }
        for (shaders::Diagnostic& d : found) {
            if (d.file.empty()) {
                d.file = name;
            }
            if (d.error) {
                log::error("{}:{}: {}", d.file, d.line, d.message);
            } else {
                log::warn("{}:{}: {}", d.file, d.line, d.message);
            }
            diagnostics_.push_back(std::move(d));
        }
    }
    if (failed > 0) {
        log::warn("{} shader(s) com erro: a versão anterior continua em uso", failed);
    }
    if (done.empty()) {
        return false;
    }
    log::info("Shaders recompilados em {:.2f} s: {}", result.seconds, done);
    return true;
}

} // namespace izi
