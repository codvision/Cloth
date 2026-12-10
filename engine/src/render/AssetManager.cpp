#include "izi/render/AssetManager.h"
#include "izi/render/ColorGrading.h"
#include "izi/render/EnvironmentMap.h"

#include "izi/asset/ModelLoader.h"
#include "izi/asset/Project.h"
#include "izi/core/Log.h"
#include "izi/geometry/Primitives.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <exception>
#include <system_error>

namespace izi {

namespace fs = std::filesystem;

AssetManager::AssetManager(SDL_GPUDevice* device) : library_(device) {
    auto builtin = [&](const char* name, MeshData mesh) {
        ModelData data;
        ModelPart part;
        part.mesh = std::move(mesh);
        data.parts.push_back(std::move(part));
        library_.add(name, data);
    };
    builtin("cube", primitives::cube());
    builtin("sphere", primitives::sphere());
    builtin("plane", primitives::plane());
    builtin("cylinder", primitives::cylinder());
}

const std::vector<std::string>& AssetManager::builtinNames() {
    static const std::vector<std::string> names(std::begin(primitives::kBuiltinNames),
                                                std::end(primitives::kBuiltinNames));
    return names;
}

bool AssetManager::isBuiltin(std::string_view name) {
    const auto& names = builtinNames();
    return std::find(names.begin(), names.end(), name) != names.end();
}

void AssetManager::setRoot(const fs::path& root) {
    std::error_code ec;
    fs::path absolute = fs::weakly_canonical(fs::absolute(root, ec), ec);
    if (absolute == root_) {
        return;
    }
    // Mesmos nomes relativos agora apontam para outros arquivos: descarta o que veio do disco.
    for (const auto& [name, entry] : entries_) {
        library_.remove(name);
    }
    entries_.clear();
    audio_.clear();
    root_ = std::move(absolute);
    log::info("Pasta do projeto: {}", root_.string());
    refresh();
}

fs::file_time_type AssetManager::writeTime(const std::string& name) const {
    std::error_code ec;
    const fs::file_time_type time = fs::last_write_time(root_ / fs::path(name), ec);
    return ec ? fs::file_time_type{} : time;
}

bool AssetManager::load(const std::string& name) {
    Entry& entry = entries_[name];
    entry.writeTime = writeTime(name);
    const std::uint64_t start = SDL_GetTicksNS();
    std::string error;
    const auto data = loadModel(root_ / fs::path(name), &error);
    if (!data) {
        entry.error = error;
        log::error("Não foi possível carregar '{}': {}", name, error);
        return false;
    }
    try {
        const GpuModel& model = library_.add(name, *data);
        entry.error.clear();
        log::info("Modelo '{}' carregado: {} triângulos, {} texturas ({:.0f} ms)", name,
                  model.triangles, data->images.size(),
                  static_cast<double>(SDL_GetTicksNS() - start) / 1e6);
        return true;
    } catch (const std::exception& e) {
        entry.error = e.what();
        log::error("Não foi possível enviar '{}' para a GPU: {}", name, e.what());
        return false;
    }
}

const GpuModel* AssetManager::model(std::string_view name) {
    if (const GpuModel* model = library_.find(name)) {
        return model;
    }
    if (name.empty() || isBuiltin(name)) {
        return nullptr;
    }
    const std::string key(name);
    if (entries_.contains(key)) {
        return nullptr; // já falhou; tentará de novo quando o arquivo mudar
    }
    return load(key) ? library_.find(name) : nullptr;
}

const std::string* AssetManager::loadError(std::string_view name) const {
    const auto it = entries_.find(std::string(name));
    if (it != entries_.end()) {
        return it->second.error.empty() ? nullptr : &it->second.error;
    }
    const auto audio = audio_.find(std::string(name));
    return audio == audio_.end() || audio->second.error.empty() ? nullptr : &audio->second.error;
}

bool AssetManager::loadAudio(const std::string& name) {
    AudioEntry& entry = audio_[name];
    entry.writeTime = writeTime(name);
    std::string error;
    auto clip = izi::loadAudio(root_ / fs::path(name), &error);
    if (!clip) {
        entry.error = error;
        entry.clip.reset();
        log::error("Não foi possível carregar o som '{}': {}", name, error);
        return false;
    }
    log::info("Som '{}' carregado: {:.2f} s, {} canal(is), {} Hz", name, clip->duration(), clip->channels,
              clip->sampleRate);
    entry.error.clear();
    entry.clip = std::make_shared<const AudioClip>(std::move(*clip));
    return true;
}

std::shared_ptr<const AudioClip> AssetManager::audioClip(std::string_view name) {
    if (name.empty()) {
        return nullptr;
    }
    const std::string key(name);
    if (const auto it = audio_.find(key); it != audio_.end()) {
        return it->second.clip; // nullptr se falhou: tenta de novo quando o arquivo mudar
    }
    loadAudio(key);
    return audio_[key].clip;
}

std::vector<std::string> AssetManager::checkForChanges(double intervalSeconds) {
    std::vector<std::string> reloaded;
    const std::uint64_t now = SDL_GetTicks();
    if (now - lastCheckTicks_ < static_cast<std::uint64_t>(intervalSeconds * 1000.0)) {
        return reloaded;
    }
    lastCheckTicks_ = now;
    for (auto& [name, entry] : entries_) {
        const fs::file_time_type time = writeTime(name);
        if (time != fs::file_time_type{} && time != entry.writeTime) {
            log::info("'{}' mudou no disco; recarregando", name);
            if (load(name)) {
                reloaded.push_back(name);
            }
        }
    }
    for (auto& [name, entry] : audio_) {
        const fs::file_time_type time = writeTime(name);
        if (time != fs::file_time_type{} && time != entry.writeTime) {
            log::info("'{}' mudou no disco; recarregando", name);
            if (loadAudio(name)) {
                reloaded.push_back(name);
            }
        }
    }
    return reloaded;
}

void AssetManager::refresh() {
    modelFiles_.clear();
    audioFiles_.clear();
    scriptFiles_.clear();
    imageFiles_.clear();
    lutFiles_.clear();
    std::error_code ec;
    if (root_.empty() || !fs::is_directory(root_, ec)) {
        return;
    }
    constexpr std::size_t kMaxFiles = 20000; // evita varrer o disco inteiro por engano
    std::size_t visited = 0;
    for (auto it = fs::recursive_directory_iterator(
             root_, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (++visited > kMaxFiles) {
            log::warn("Pasta do projeto grande demais; a lista de modelos foi cortada");
            break;
        }
        const std::string filename = it->path().filename().string();
        if (it->is_directory(ec) && project::isIgnoredFolder(filename)) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && isModelFile(it->path())) {
            modelFiles_.push_back(fs::relative(it->path(), root_, ec).generic_string());
        } else if (it->is_regular_file(ec) && isAudioFile(it->path())) {
            audioFiles_.push_back(fs::relative(it->path(), root_, ec).generic_string());
        } else if (it->is_regular_file(ec) && it->path().extension() == ".lua") {
            scriptFiles_.push_back(fs::relative(it->path(), root_, ec).generic_string());
        } else if (it->is_regular_file(ec) && ibl::isPanoramaFile(it->path())) {
            imageFiles_.push_back(fs::relative(it->path(), root_, ec).generic_string());
        } else if (it->is_regular_file(ec) && grading::isLutFile(it->path())) {
            lutFiles_.push_back(fs::relative(it->path(), root_, ec).generic_string());
        }
    }
    std::sort(modelFiles_.begin(), modelFiles_.end());
    std::sort(audioFiles_.begin(), audioFiles_.end());
    std::sort(scriptFiles_.begin(), scriptFiles_.end());
    std::sort(imageFiles_.begin(), imageFiles_.end());
    std::sort(lutFiles_.begin(), lutFiles_.end());
}

ClipDurationLookup AssetManager::clipDurations() {
    return [this](const std::string& mesh, const std::string& clip) {
        const GpuModel* found = model(mesh);
        if (!found) {
            return -1.0f;
        }
        const int index = findClip(found->animations, clip);
        return index < 0 ? -1.0f : found->animations[static_cast<std::size_t>(index)].duration;
    };
}

} // namespace izi
