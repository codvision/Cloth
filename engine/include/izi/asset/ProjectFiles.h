#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Operações de arquivos e pastas do projeto (painel Assets): criar, renomear, mover,
// duplicar, mandar para a lixeira e importar. Nomes seguem as regras do Windows, para um
// projeto criado num sistema abrir no outro. Renomear ou mover atualiza as referências nas
// cenas e prefabs do projeto (updateReferences), para nada "perder" o modelo ou o som.
namespace izi::project {

struct FileResult {
    bool ok = false;
    std::filesystem::path path; // onde o arquivo ou pasta ficou
    std::string error;          // em português, pronto para mostrar
};

// Motivo pelo qual `name` não serve como nome de arquivo ou pasta, ou nullopt se servir.
// Recusa vazio, "." e "..", barras, caracteres proibidos no Windows (<>:"|?*), nomes
// reservados (CON, NUL, COM1...) e nomes terminados em ponto ou espaço.
std::optional<std::string> validateName(std::string_view name);

// Primeiro caminho livre na pasta: "Nova pasta", "Nova pasta 2", "Nova pasta 3"...
// `extension` vem com o ponto (".lua") ou vazia.
std::filesystem::path uniquePath(const std::filesystem::path& folder, std::string_view stem,
                                 std::string_view extension = {});

FileResult createFolder(const std::filesystem::path& parent, std::string_view name);
// Novo nome na mesma pasta. Só mudar maiúsculas e minúsculas também funciona.
FileResult rename(const std::filesystem::path& from, std::string_view newName);
// Move para dentro de `folder`. Recusa mover uma pasta para dentro dela mesma e nomes já
// usados no destino.
FileResult move(const std::filesystem::path& from, const std::filesystem::path& folder);
// Cópia ao lado: "caixote copia.glb" (pastas são copiadas com o conteúdo).
FileResult duplicate(const std::filesystem::path& path);
// Copia um arquivo de fora para `folder`. Se o nome já existir, ganha um número.
FileResult copyInto(const std::filesystem::path& source, const std::filesystem::path& folder);
// Exclui sem apagar de vez: no Windows vai para a Lixeira; nos outros sistemas, para a
// pasta oculta ".lixeira" do projeto (ignorada pelo editor e pela exportação).
FileResult moveToTrash(const std::filesystem::path& path, const std::filesystem::path& projectRoot);

// Pasta padrão de cada tipo de arquivo importado: modelos/, sons/, texturas/, scripts/,
// cenas/, prefabs/. Vazio para tipos sem pasta própria (vão para a raiz).
std::string defaultFolderFor(const std::filesystem::path& file);

// ---- Referências ------------------------------------------------------------
// Troca uma referência de asset: `value` igual a `from`, ou dentro dela se `from` for uma
// pasta ("modelos/velho/x.glb" com from "modelos/velho"). nullopt se não mudar.
std::optional<std::string> remapPath(std::string_view value, std::string_view from, std::string_view to);
// O mesmo em todos os textos de um JSON (cena, prefab, projeto). nullopt se nada mudou ou
// se o texto não for JSON; `count` recebe quantas referências mudaram.
std::optional<std::string> remapJsonText(std::string_view text, std::string_view from, std::string_view to,
                                         int* count = nullptr);

struct ReferenceReport {
    int files = 0;      // cenas, prefabs e o arquivo de projeto alterados
    int references = 0; // caminhos trocados
    std::vector<std::string> scripts; // .lua que citam o caminho antigo (não são alterados)
    std::vector<std::string> errors;
};
// Depois de renomear ou mover `from` para `to` (relativos à raiz, com "/"), atualiza as
// cenas, os prefabs e o projeto.izproject. Scripts Lua só são listados: o texto de um
// script é do programador.
ReferenceReport updateReferences(const std::filesystem::path& root, std::string_view from, std::string_view to);

// Cenas e prefabs (relativos) que usam `relative` (o arquivo, ou algo dentro da pasta).
// Para avisar antes de excluir.
std::vector<std::string> findReferences(const std::filesystem::path& root, std::string_view relative);

// Arquivos e pastas do projeto cujo nome contém `query` (sem diferenciar acentos nem
// maiúsculas), com caminho relativo. Pula as pastas ignoradas. No máximo `limit` itens.
std::vector<std::filesystem::path> search(const std::filesystem::path& root, std::string_view query,
                                          std::size_t limit = 500);

} // namespace izi::project
