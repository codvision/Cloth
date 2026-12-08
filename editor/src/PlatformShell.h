#pragma once

#include <filesystem>

namespace izi::editor {

// Abre o Explorer do Windows com o item selecionado. false onde não houver como (outros
// sistemas): quem chama abre a pasta pelo SDL.
bool revealInExplorer(const std::filesystem::path& path);

} // namespace izi::editor
