#pragma once

#include "izi/audio/AudioClip.h"
#include "izi/render/ModelLibrary.h"
#include "izi/scene/AnimationGraph.h"

#include <memory>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct SDL_GPUDevice;

namespace izi {

// Carrega assets do projeto sob demanda e os mantém atualizados.
//  - Nomes embutidos ("cube", "sphere"...) são primitivas.
//  - Outros nomes são caminhos relativos à raiz do projeto ("modelos/caixote.glb").
//  - Arquivos alterados no disco são recarregados sozinhos (checkForChanges).
//  - Falhas não derrubam nada: model() devolve nullptr e o erro fica em loadError().
class AssetManager {
public:
    explicit AssetManager(SDL_GPUDevice* device);

    void setRoot(const std::filesystem::path& root);
    const std::filesystem::path& root() const { return root_; }

    static bool isBuiltin(std::string_view name);
    static const std::vector<std::string>& builtinNames();

    const GpuModel* model(std::string_view name);
    // Duração dos clipes dos modelos (para Scene::setClipDurations). Carrega o modelo se
    // preciso; -1 se o modelo ou o clipe não existir.
    ClipDurationLookup clipDurations();
    // Som do projeto ("sons/pulo.wav"); nullptr se não existir ou não puder ser lido.
    std::shared_ptr<const AudioClip> audioClip(std::string_view name);
    const std::string* loadError(std::string_view name) const;

    // Verifica (no máximo a cada `intervalSeconds`) se arquivos carregados mudaram.
    // Devolve os nomes recarregados.
    std::vector<std::string> checkForChanges(double intervalSeconds = 1.0);

    // Modelos encontrados no projeto (caminhos relativos, em ordem). Atualizado em refresh().
    const std::vector<std::string>& modelFiles() const { return modelFiles_; }
    const std::vector<std::string>& audioFiles() const { return audioFiles_; }
    const std::vector<std::string>& scriptFiles() const { return scriptFiles_; }
    // Imagens que servem de céu (.hdr, .png, .jpg...).
    const std::vector<std::string>& imageFiles() const { return imageFiles_; }
    // Tabelas de cor 3D (.cube) para a correção de cor.
    const std::vector<std::string>& lutFiles() const { return lutFiles_; }
    void refresh();

    ModelLibrary& library() { return library_; }

private:
    struct Entry {
        std::filesystem::file_time_type writeTime{};
        std::string error; // vazio = carregado
    };

    struct AudioEntry {
        std::filesystem::file_time_type writeTime{};
        std::shared_ptr<const AudioClip> clip;
        std::string error;
    };

    bool load(const std::string& name);
    bool loadAudio(const std::string& name);
    std::filesystem::file_time_type writeTime(const std::string& name) const;

    ModelLibrary library_;
    std::filesystem::path root_;
    std::unordered_map<std::string, Entry> entries_;
    std::unordered_map<std::string, AudioEntry> audio_;
    std::vector<std::string> modelFiles_;
    std::vector<std::string> audioFiles_;
    std::vector<std::string> scriptFiles_;
    std::vector<std::string> imageFiles_;
    std::vector<std::string> lutFiles_;
    std::uint64_t lastCheckTicks_ = 0;
};

} // namespace izi
