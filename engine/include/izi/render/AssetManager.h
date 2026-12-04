#pragma once

#include "izi/render/ModelLibrary.h"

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
    const std::string* loadError(std::string_view name) const;

    // Verifica (no máximo a cada `intervalSeconds`) se arquivos carregados mudaram.
    // Devolve os nomes recarregados.
    std::vector<std::string> checkForChanges(double intervalSeconds = 1.0);

    // Modelos encontrados no projeto (caminhos relativos, em ordem). Atualizado em refresh().
    const std::vector<std::string>& modelFiles() const { return modelFiles_; }
    void refresh();

    ModelLibrary& library() { return library_; }

private:
    struct Entry {
        std::filesystem::file_time_type writeTime{};
        std::string error; // vazio = carregado
    };

    bool load(const std::string& name);
    std::filesystem::file_time_type writeTime(const std::string& name) const;

    ModelLibrary library_;
    std::filesystem::path root_;
    std::unordered_map<std::string, Entry> entries_;
    std::vector<std::string> modelFiles_;
    std::uint64_t lastCheckTicks_ = 0;
};

} // namespace izi
