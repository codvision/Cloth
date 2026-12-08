// Integração com o shell do sistema. Fica num arquivo separado para os macros do
// <windows.h> não vazarem para o resto do editor.
#include "PlatformShell.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstdint>
#include <string>
#endif

namespace izi::editor {

bool revealInExplorer(const std::filesystem::path& path) {
#ifdef _WIN32
    // explorer /select,"C:\...\arquivo": abre a pasta com o arquivo selecionado.
    std::error_code ec;
    const std::wstring target = std::filesystem::absolute(path, ec).make_preferred().wstring();
    const std::wstring arguments = L"/select,\"" + target + L"\"";
    const auto result = reinterpret_cast<std::intptr_t>(
        ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL));
    return result > 32;
#else
    (void)path;
    return false;
#endif
}

} // namespace izi::editor
