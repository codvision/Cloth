#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/asset/Project.h>
#include <izi/core/Text.h>
#include <izi/render/AssetManager.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/script/ScriptRuntime.h>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace izi::editor {

namespace fs = std::filesystem;
using code::CodeDocument;
using code::Position;
using code::TokenKind;

namespace {

constexpr const char* kClosePopup = "Salvar o script?";
constexpr const char* kGotoPopup = "Ir para a linha";
constexpr float kMinFont = 10.0f;
constexpr float kMaxFont = 32.0f;

// Cores do realce (fundo escuro, combinando com o tema do editor).
ImU32 tokenColor(TokenKind kind) {
    switch (kind) {
    case TokenKind::Keyword:     return IM_COL32(236, 135, 92, 255);   // laranja da engine, mais suave
    case TokenKind::Constant:    return IM_COL32(214, 128, 214, 255);
    case TokenKind::Number:      return IM_COL32(181, 206, 120, 255);
    case TokenKind::String:      return IM_COL32(152, 195, 121, 255);
    case TokenKind::Comment:     return IM_COL32(106, 118, 134, 255);
    case TokenKind::Function:    return IM_COL32(97, 175, 239, 255);
    case TokenKind::Api:         return IM_COL32(229, 192, 123, 255);
    case TokenKind::Operator:    return IM_COL32(190, 196, 206, 255);
    case TokenKind::Punctuation: return IM_COL32(150, 158, 170, 255);
    case TokenKind::Text:        break;
    }
    return IM_COL32(215, 220, 228, 255);
}

const char* completionIcon(code::CompletionKind kind) {
    switch (kind) {
    case code::CompletionKind::Keyword:  return "pal";
    case code::CompletionKind::Global:   return "glb";
    case code::CompletionKind::Function: return "fn";
    case code::CompletionKind::Method:   return ":fn";
    case code::CompletionKind::Field:    return "cmp";
    case code::CompletionKind::Word:     return "abc";
    case code::CompletionKind::Snippet:  return "evt";
    }
    return "";
}

ImU32 completionColor(code::CompletionKind kind) {
    switch (kind) {
    case code::CompletionKind::Keyword:  return tokenColor(TokenKind::Keyword);
    case code::CompletionKind::Global:   return tokenColor(TokenKind::Api);
    case code::CompletionKind::Function:
    case code::CompletionKind::Method:   return tokenColor(TokenKind::Function);
    case code::CompletionKind::Field:    return tokenColor(TokenKind::Constant);
    case code::CompletionKind::Snippet:  return ui::color(theme::kAccent);
    case code::CompletionKind::Word:     break;
    }
    return ui::color(theme::kTextMuted);
}

std::string utf8(ImWchar c) {
    char buffer[8] = {};
    const int size = ImTextCharToUtf8(buffer, static_cast<unsigned int>(c));
    return std::string(buffer, static_cast<std::size_t>(size));
}

// Linha ondulada embaixo de um erro.
void squiggle(ImDrawList* draw, float x0, float x1, float y, ImU32 color) {
    const float step = 3.0f;
    bool up = true;
    for (float x = x0; x < x1; x += step) {
        draw->AddLine({x, up ? y : y + 2.0f}, {std::min(x + step, x1), up ? y + 2.0f : y}, color, 1.0f);
        up = !up;
    }
}

// Par de ( ) { } [ ] perto do cursor, ignorando textos e comentários simples.
std::optional<std::pair<Position, Position>> matchingBracket(const CodeDocument& doc, Position cursor) {
    const std::string& line = doc.line(cursor.line);
    auto isBracket = [](char c) { return c == '(' || c == ')' || c == '{' || c == '}' || c == '[' || c == ']'; };
    int column = -1;
    if (cursor.column < static_cast<int>(line.size()) && isBracket(line[static_cast<std::size_t>(cursor.column)])) {
        column = cursor.column;
    } else if (cursor.column > 0 && isBracket(line[static_cast<std::size_t>(cursor.column - 1)])) {
        column = cursor.column - 1;
    }
    if (column < 0) {
        return std::nullopt;
    }
    const char c = line[static_cast<std::size_t>(column)];
    const bool forward = c == '(' || c == '{' || c == '[';
    const char open = forward ? c : (c == ')' ? '(' : c == '}' ? '{' : '[');
    const char close = forward ? (c == '(' ? ')' : c == '{' ? '}' : ']') : c;
    int depth = 0;
    int l = cursor.line;
    int col = column;
    for (int visited = 0; visited < 4000;) {
        const std::string& text = doc.line(l);
        if (col >= 0 && col < static_cast<int>(text.size())) {
            const char here = text[static_cast<std::size_t>(col)];
            if (here == open) {
                depth += forward ? 1 : -1;
            } else if (here == close) {
                depth += forward ? -1 : 1;
            }
            if (depth == 0) {
                return std::make_pair(Position{cursor.line, column}, Position{l, col});
            }
        }
        if (forward) {
            if (++col >= static_cast<int>(text.size())) {
                if (++l >= doc.lineCount()) {
                    break;
                }
                col = -1;
                ++visited;
            }
        } else {
            if (--col < 0) {
                if (--l < 0) {
                    break;
                }
                col = static_cast<int>(doc.line(l).size());
                ++visited;
            }
        }
    }
    return std::nullopt;
}

} // namespace

CodePanel::Tab* CodePanel::activeTab() {
    return active_;
}

// ---------------------------------------------------------------------------
// Abas e arquivos
// ---------------------------------------------------------------------------
void CodePanel::attach(Editor& editor) {
    attached_ = true;
    editor.setCodeHooks(
        [this] {
            std::vector<std::string> names;
            for (const auto& tab : tabs_) {
                if (tab->doc.modified()) {
                    names.push_back(tab->title);
                }
            }
            return names;
        },
        [this, &editor] { return saveAll(editor); });
    // Reabre as abas da última sessão (as que ainda existem).
    const std::vector<fs::path> previous = editor.settings().openScripts;
    for (const fs::path& path : previous) {
        std::error_code ec;
        if (fs::is_regular_file(path, ec)) {
            openTab(editor, path, 0, false);
        }
    }
    if (!tabs_.empty()) {
        selectRequest_ = tabs_.front().get();
    }
}

CodePanel::Tab* CodePanel::openTab(Editor& editor, const fs::path& path, int line, bool select) {
    std::error_code ec;
    const fs::path absolute = fs::weakly_canonical(path, ec);
    const fs::path& key = ec ? path : absolute;
    Tab* tab = nullptr;
    for (const auto& existing : tabs_) {
        if (existing->path == key) {
            tab = existing.get();
            break;
        }
    }
    if (!tab) {
        std::string error;
        const auto text = SceneSerializer::loadText(key, &error);
        if (!text) {
            editor.notify("Não foi possível abrir o script: " + error, true);
            return nullptr;
        }
        auto created = std::make_unique<Tab>();
        created->path = key;
        created->relative = project::relativeAssetPath(editor.projectRoot(), key);
        if (created->relative.empty()) {
            created->relative = text::fromPathGeneric(key.filename());
        }
        created->title = text::fromPath(key.filename());
        created->doc.setText(*text);
        created->diskTime = fs::last_write_time(key, ec);
        created->checkTime = ImGui::GetTime();
        tab = created.get();
        tabs_.push_back(std::move(created));
        checkSyntax(*tab, true);
        rememberTabs(editor);
    }
    if (line > 0) {
        tab->doc.setCursor({line - 1, 0});
        tab->doc.move(CodeDocument::Move::Home, false); // começo do texto da linha
        tab->centerCursor = true;
    }
    if (select) {
        selectRequest_ = tab;
        focusCode_ = true;
    }
    return tab;
}

void CodePanel::closeTab(Editor& editor, std::size_t index) {
    if (index >= tabs_.size()) {
        return;
    }
    if (active_ == tabs_[index].get()) {
        active_ = nullptr;
        completion_ = {};
    }
    if (selectRequest_ == tabs_[index].get()) {
        selectRequest_ = nullptr;
    }
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(index));
    rememberTabs(editor);
}

bool CodePanel::saveTab(Editor& editor, Tab& tab) {
    std::error_code existsError;
    const bool created = !fs::exists(tab.path, existsError);
    std::string error;
    if (!SceneSerializer::saveText(tab.doc.text(), tab.path, &error)) {
        editor.notify("Não foi possível salvar " + tab.title + ": " + error, true);
        return false;
    }
    std::error_code ec;
    tab.diskTime = fs::last_write_time(tab.path, ec);
    tab.doc.markSaved();
    tab.doc.breakTyping();
    tab.externalChange = false;
    tab.missing = false;
    tab.runtimeError.reset();
    checkSyntax(tab, true);
    if (tab.syntaxError) {
        editor.notify(std::format("{} salvo, mas tem um erro na linha {}", tab.title, tab.syntaxError->line), true);
    } else if (!editor.isEditing()) {
        editor.notify(tab.title + " salvo: o jogo recarrega o script");
    } else {
        editor.notify(tab.title + " salvo");
    }
    if (created) {
        editor.assets().refresh(); // arquivo novo: aparece na lista de scripts
    }
    return true;
}

bool CodePanel::saveAll(Editor& editor) {
    bool ok = true;
    for (const auto& tab : tabs_) {
        if (tab->doc.modified()) {
            ok = saveTab(editor, *tab) && ok;
        }
    }
    return ok;
}

void CodePanel::rememberTabs(Editor& editor) {
    std::vector<fs::path>& list = editor.settings().openScripts;
    list.clear();
    for (const auto& tab : tabs_) {
        list.push_back(tab->path);
    }
}

void CodePanel::followMoves(Editor& editor) {
    bool changed = false;
    for (const Editor::AssetMove& move : editor.takeAssetMoves()) {
        std::error_code ec;
        const fs::path from = fs::weakly_canonical(move.from, ec);
        const fs::path to = fs::weakly_canonical(move.to, ec);
        for (const auto& tab : tabs_) {
            // O próprio arquivo ou uma pasta acima dele.
            const auto mismatch = std::mismatch(from.begin(), from.end(), tab->path.begin(), tab->path.end());
            if (mismatch.first != from.end()) {
                continue;
            }
            fs::path moved = to;
            for (auto it = mismatch.second; it != tab->path.end(); ++it) {
                moved /= *it;
            }
            tab->path = moved;
            tab->relative = project::relativeAssetPath(editor.projectRoot(), moved);
            tab->title = text::fromPath(moved.filename());
            tab->diskTime = fs::last_write_time(moved, ec);
            tab->missing = false;
            tab->syntaxError.reset();
            tab->checkedRevision = 0;
            changed = true;
        }
    }
    if (changed) {
        rememberTabs(editor);
    }
}

// Confere a cada segundo se o arquivo mudou fora (outro programa, git...).
void CodePanel::watchFiles(Editor& editor) {
    const double now = ImGui::GetTime();
    for (const auto& tab : tabs_) {
        if (now - tab->checkTime < 1.0) {
            continue;
        }
        tab->checkTime = now;
        std::error_code ec;
        const auto time = fs::last_write_time(tab->path, ec);
        tab->missing = static_cast<bool>(ec);
        if (ec || time == tab->diskTime) {
            continue;
        }
        if (tab->doc.modified()) {
            tab->externalChange = true;
            continue;
        }
        if (const auto text = SceneSerializer::loadText(tab->path)) {
            tab->doc.replaceText(*text);
            tab->doc.markSaved();
            tab->diskTime = time;
            log::info("{} mudou fora do editor e foi recarregado", tab->relative);
        }
    }
    (void)editor;
}

// Erros do jogo rodando: "scripts/x.lua:12: ..." no Console marca a linha na aba.
void CodePanel::scanLog(Editor& editor) {
    double newest = lastLogTime_;
    editor.logSink().read([&](const std::deque<log::Record>& records) {
        for (auto it = records.rbegin(); it != records.rend() && it->time > lastLogTime_; ++it) {
            newest = std::max(newest, it->time);
            if (it->level != log::Level::Error) {
                continue;
            }
            for (const auto& tab : tabs_) {
                if (tab->runtimeError) {
                    continue; // o mais recente já foi marcado
                }
                if (auto location = code::findErrorLocation(it->message, tab->relative)) {
                    tab->runtimeError = std::move(location);
                }
            }
        }
    });
    lastLogTime_ = newest;
}

void CodePanel::checkSyntax(Tab& tab, bool now) {
    if (tab.checkedRevision == tab.doc.revision()) {
        return;
    }
    if (!now && ImGui::GetTime() - tab.editedAt < 0.8) {
        return; // espera parar de digitar
    }
    tab.checkedRevision = tab.doc.revision();
    // Enquanto digita, só compila: o texto pela metade nunca roda (um laço no topo do
    // arquivo não segura o editor). Ao abrir e salvar, confere também o "return" do fim.
    ScriptInfo info;
    info.error = now ? inspectScript(tab.doc.text(), tab.relative).error
                     : checkScriptSyntax(tab.doc.text(), tab.relative);
    tab.syntaxError.reset();
    if (info.error.empty()) {
        return;
    }
    if (auto location = code::findErrorLocation(info.error, tab.relative)) {
        tab.syntaxError = std::move(location);
    } else {
        // Sem linha (ex.: falta o "return" no fim): marca a última linha com texto.
        int last = tab.doc.lineCount() - 1;
        while (last > 0 && tab.doc.line(last).find_first_not_of(" \t") == std::string::npos) {
            --last;
        }
        const std::size_t colon = info.error.find(": ");
        tab.syntaxError = code::ErrorLocation{tab.relative, last + 1,
                                              colon == std::string::npos ? info.error : info.error.substr(colon + 2)};
    }
}

void CodePanel::updateLineStates(Tab& tab) {
    if (tab.statesRevision == tab.doc.revision()) {
        return;
    }
    tab.statesRevision = tab.doc.revision();
    const int count = tab.doc.lineCount();
    tab.lineStates.resize(static_cast<std::size_t>(count) + 1);
    tab.lineStates[0] = {};
    std::vector<code::Token> tokens;
    int widest = 0;
    for (int i = 0; i < count; ++i) {
        const std::string& line = tab.doc.line(i);
        tab.lineStates[static_cast<std::size_t>(i) + 1] = code::tokenizeLine(line, tab.lineStates[static_cast<std::size_t>(i)], tokens);
        widest = std::max(widest, CodeDocument::displayColumn(line, static_cast<int>(line.size())));
    }
    tab.widestColumn = widest;
}

// ---------------------------------------------------------------------------
// Desenho
// ---------------------------------------------------------------------------
void CodePanel::draw(Editor& editor, bool* open, ImFont* monospace) {
    if (!attached_) {
        attach(editor);
        *open = *open || !tabs_.empty(); // as abas da última sessão voltam abertas
    }
    followMoves(editor);
    while (auto request = editor.takeCodeRequest()) {
        if (openTab(editor, request->path, request->line, true)) {
            *open = true;
            focusWindow_ = true;
        }
    }
    if (!*open) {
        editing_ = false;
        return;
    }
    watchFiles(editor);
    scanLog(editor);

    if (std::exchange(focusWindow_, false)) {
        ImGui::SetNextWindowFocus();
    }
    ImGui::SetNextWindowSize({ui::em(48.0f), ui::em(32.0f)}, ImGuiCond_FirstUseEver);
    // Primeira vez (sem posição salva no layout): vira uma aba ao lado da cena.
    if (const ImGuiWindow* scene = ImGui::FindWindowByName(window::kViewport); scene && scene->DockId != 0) {
        ImGui::SetNextWindowDockID(scene->DockId, ImGuiCond_FirstUseEver);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ui::em(0.4f), ui::em(0.3f)});
    const bool visible = ImGui::Begin(window::kCode, open);
    ImGui::PopStyleVar();
    if (!visible) {
        editing_ = false;
        ImGui::End();
        return;
    }

    // Com a janela em foco (mesmo fora do texto), Ctrl+S e Ctrl+Z valem para o script.
    if (active_) {
        constexpr ImGuiInputFlags route = ImGuiInputFlags_RouteFocused;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, route)) {
            saveTab(editor, *active_);
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, route | ImGuiInputFlags_Repeat)) {
            active_->doc.undo();
            active_->scrollToCursor = true;
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, route | ImGuiInputFlags_Repeat)) {
            active_->doc.redo();
            active_->scrollToCursor = true;
        }
    }
    drawToolbar(editor);
    if (tabs_.empty()) {
        active_ = nullptr;
        drawEmpty(editor);
        drawModals(editor);
        ImGui::End();
        return;
    }

    Tab* shown = nullptr;
    const ImGuiTabBarFlags barFlags = ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll |
                                      ImGuiTabBarFlags_AutoSelectNewTabs;
    if (ImGui::BeginTabBar("##scripts", barFlags)) {
        std::optional<std::size_t> close;
        for (std::size_t i = 0; i < tabs_.size(); ++i) {
            Tab& tab = *tabs_[i];
            ImGuiTabItemFlags flags = tab.doc.modified() ? ImGuiTabItemFlags_UnsavedDocument : 0;
            if (selectRequest_ == &tab) {
                flags |= ImGuiTabItemFlags_SetSelected;
            }
            bool keep = true;
            const std::string label = tab.title + "##" + text::fromPathGeneric(tab.path);
            const bool hasError = tab.syntaxError || tab.runtimeError;
            if (hasError) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::kError);
            }
            const bool selected = ImGui::BeginTabItem(label.c_str(), &keep, flags);
            if (hasError) {
                ImGui::PopStyleColor();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                ImGui::SetTooltip("%s%s", tab.relative.c_str(), tab.doc.modified() ? " (alterado)" : "");
            }
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Salvar", "Ctrl+S", false, tab.doc.modified())) saveTab(editor, tab);
                if (ImGui::MenuItem("Fechar", "Ctrl+W")) keep = false;
                if (ImGui::MenuItem("Fechar as outras")) {
                    for (std::size_t j = tabs_.size(); j-- > 0;) {
                        if (j != i && !tabs_[j]->doc.modified()) {
                            closeTab(editor, j);
                            if (j < i) {
                                --i;
                            }
                        }
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Mostrar no Explorer")) editor.revealInSystem(tab.path);
                if (ImGui::MenuItem("Abrir no programa padrão")) editor.openInSystem(tab.path);
                ImGui::EndPopup();
            }
            if (selected) {
                shown = &tab;
                drawBanners(editor, tab);
                if (findOpen_) {
                    drawFindBar(tab);
                }
                drawCode(editor, tab, monospace);
                drawStatus(editor, tab);
                ImGui::EndTabItem();
            }
            if (!keep) {
                close = i;
            }
        }
        ImGui::EndTabBar();
        if (std::exchange(closeActive_, false) && shown && !close) {
            for (std::size_t i = 0; i < tabs_.size(); ++i) {
                if (tabs_[i].get() == shown) {
                    close = i;
                }
            }
        }
        if (close) {
            if (tabs_[*close]->doc.modified()) {
                closeRequest_ = *close;
            } else {
                if (tabs_[*close].get() == shown) {
                    shown = nullptr;
                }
                closeTab(editor, *close);
            }
        }
    }
    selectRequest_ = nullptr;
    if (shown != active_) {
        completion_ = {};
    }
    active_ = shown;
    if (!shown) {
        editing_ = false;
    }
    drawModals(editor);
    ImGui::End();
}

void CodePanel::drawToolbar(Editor& editor) {
    Tab* tab = active_;
    const bool hasTab = tab != nullptr;
    if (ImGui::Button("Abrir...")) {
        ImGui::OpenPopup("##lista");
        scriptList_.clear();
        scriptFilter_.clear();
        std::error_code ec;
        const fs::path& root = editor.projectRoot();
        std::size_t visited = 0;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             it != end && !ec && ++visited <= 20000; it.increment(ec)) { // projeto gigante: para no limite
            const std::string name = text::fromPath(it->path().filename());
            if (it->is_directory(ec) && (project::isIgnoredFolder(name) || name.starts_with('.') ||
                                         name == "build" || name == "exportado")) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->path().extension() == ".lua") {
                scriptList_.push_back(it->path());
            }
        }
        std::sort(scriptList_.begin(), scriptList_.end());
    }
    ImGui::SetItemTooltip("Abrir um script do projeto");
    drawScriptList(editor);
    ImGui::SameLine();
    if (ImGui::Button("Novo")) {
        if (auto created = editor.createScriptFile(editor.projectRoot() / "scripts")) {
            openTab(editor, *created, 0, true);
            editor.assets().refresh();
        }
    }
    ImGui::SetItemTooltip("Criar um script em scripts/ a partir do modelo");
    ImGui::SameLine();
    ImGui::BeginDisabled(!hasTab || !tab->doc.modified());
    if (ImGui::Button("Salvar") && hasTab) {
        saveTab(editor, *tab);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Salvar (Ctrl+S). Com o jogo rodando, o script recarrega sozinho");
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::BeginDisabled(!hasTab || !tab->doc.canUndo());
    if (ImGui::Button("Desfazer") && hasTab) {
        tab->doc.undo();
        tab->scrollToCursor = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!hasTab || !tab->doc.canRedo());
    if (ImGui::Button("Refazer") && hasTab) {
        tab->doc.redo();
        tab->scrollToCursor = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::BeginDisabled(!hasTab);
    if (ImGui::Button("Buscar")) {
        findOpen_ = !findOpen_;
        focusFind_ = findOpen_;
    }
    ImGui::SetItemTooltip("Buscar e substituir (Ctrl+F, Ctrl+H)");
    ImGui::SameLine();
    if (ImGui::Button("Linha...")) {
        openGoto_ = true;
    }
    ImGui::SetItemTooltip("Ir para a linha (Ctrl+G)");
    ImGui::EndDisabled();

    // À direita: tamanho da letra e ajuda.
    float& size = editor.settings().codeFontSize;
    const float right = ImGui::GetWindowContentRegionMax().x;
    const float buttons = ImGui::GetFrameHeight() * 2.0f + ImGui::CalcTextSize("API").x +
                          ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x * 3.0f +
                          ImGui::CalcTextSize("00").x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), right - buttons));
    if (ImGui::Button("-", {ImGui::GetFrameHeight(), 0})) size = std::max(kMinFont, size - 1.0f);
    ImGui::SetItemTooltip("Letra menor (Ctrl+roda do mouse)");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%.0f", static_cast<double>(size));
    ImGui::SameLine();
    if (ImGui::Button("+", {ImGui::GetFrameHeight(), 0})) size = std::min(kMaxFont, size + 1.0f);
    ImGui::SetItemTooltip("Letra maior (Ctrl+roda do mouse)");
    ImGui::SameLine();
    ImGui::Button("API");
    if (ImGui::BeginItemTooltip()) {
        ImGui::TextUnformatted("Guia completo em docs/SCRIPTS.md");
        ImGui::Separator();
        ImGui::TextUnformatted("Ctrl+Espaço sugere nomes; depois de \"scene.\", \"input.\",");
        ImGui::TextUnformatted("\"self.entity:\" a lista aparece sozinha.");
        ImGui::TextUnformatted("Passe o mouse num nome da API para ver o que ele faz.");
        ImGui::Spacing();
        ImGui::TextDisabled("Ctrl+S salvar   Ctrl+F buscar   Ctrl+H substituir   Ctrl+G linha");
        ImGui::TextDisabled("Ctrl+/ comentar   Ctrl+D duplicar   Ctrl+Shift+K apagar linha");
        ImGui::TextDisabled("Alt+↑/↓ mover linha   Tab/Shift+Tab recuo   Ctrl+W fechar aba");
        ImGui::EndTooltip();
    }
}

void CodePanel::drawScriptList(Editor& editor) {
    ImGui::SetNextWindowSizeConstraints({ui::em(16.0f), 0.0f}, {ui::em(30.0f), ui::em(24.0f)});
    if (!ImGui::BeginPopup("##lista")) {
        return;
    }
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool enter = ImGui::InputTextWithHint("##filtro", "Filtrar scripts...", &scriptFilter_,
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    const fs::path& root = editor.projectRoot();
    int shown = 0;
    for (const fs::path& path : scriptList_) {
        std::error_code ec;
        const std::string relative = text::fromPathGeneric(fs::relative(path, root, ec));
        if (!text::containsFolded(relative, scriptFilter_)) {
            continue;
        }
        ++shown;
        if (ImGui::Selectable(relative.c_str()) || (enter && shown == 1)) {
            openTab(editor, path, 0, true);
            ImGui::CloseCurrentPopup();
            break;
        }
    }
    if (shown == 0) {
        ImGui::TextDisabled(scriptList_.empty() ? "Nenhum script no projeto" : "Nada encontrado");
    }
    ImGui::EndPopup();
}

void CodePanel::drawEmpty(Editor& editor) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const char* title = "Nenhum script aberto";
    const char* hint = "Abra um .lua no painel Assets, pelo inspetor ou aqui em cima.";
    ImGui::SetCursorPos({ImGui::GetCursorPosX() + (avail.x - ImGui::CalcTextSize(hint).x) * 0.5f,
                         ImGui::GetCursorPosY() + avail.y * 0.35f});
    const float x = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(x + (ImGui::CalcTextSize(hint).x - ImGui::CalcTextSize(title).x) * 0.5f);
    ImGui::TextUnformatted(title);
    ImGui::SetCursorPosX(x);
    ImGui::TextDisabled("%s", hint);
    ImGui::Spacing();
    ImGui::SetCursorPosX(x + (ImGui::CalcTextSize(hint).x - ui::em(9.0f)) * 0.5f);
    if (ImGui::Button("Novo script", {ui::em(9.0f), 0})) {
        if (auto created = editor.createScriptFile(editor.projectRoot() / "scripts")) {
            openTab(editor, *created, 0, true);
            editor.assets().refresh();
        }
    }
}

void CodePanel::drawBanners(Editor& editor, Tab& tab) {
    if (tab.externalChange) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kWarning);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("O arquivo mudou fora do editor.");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::SmallButton("Recarregar")) {
            if (const auto text = SceneSerializer::loadText(tab.path)) {
                tab.doc.replaceText(*text);
                tab.doc.markSaved();
                std::error_code ec;
                tab.diskTime = fs::last_write_time(tab.path, ec);
            }
            tab.externalChange = false;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Manter o meu")) {
            std::error_code ec;
            tab.diskTime = fs::last_write_time(tab.path, ec);
            tab.externalChange = false;
        }
    }
    if (tab.missing) {
        ImGui::TextColored(theme::kWarning, "O arquivo não existe mais. Salvar (Ctrl+S) o cria de novo.");
    }
    (void)editor;
}

void CodePanel::drawFindBar(Tab& tab) {
    ImGui::PushID("busca");
    const float field = std::min(ui::em(18.0f), ImGui::GetContentRegionAvail().x * 0.45f);
    if (std::exchange(focusFind_, false)) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(field);
    if (ImGui::InputTextWithHint("##buscar", "Buscar", &findText_, ImGuiInputTextFlags_EnterReturnsTrue)) {
        findNext(tab, !ImGui::GetIO().KeyShift);
        ImGui::SetKeyboardFocusHere(-1);
    }
    if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        findOpen_ = false;
        focusCode_ = true;
    }
    ImGui::SameLine();
    const int count = tab.doc.countMatches(findText_, findOptions_);
    ImGui::AlignTextToFramePadding();
    if (findText_.empty()) {
        ImGui::TextDisabled("     ");
    } else if (count == 0) {
        ImGui::TextColored(theme::kError, "nada");
    } else {
        ImGui::TextDisabled("%d", count);
    }
    ImGui::SameLine();
    if (ImGui::ArrowButton("##anterior", ImGuiDir_Up)) findNext(tab, false);
    ImGui::SetItemTooltip("Anterior (Shift+Enter, Shift+F3)");
    ImGui::SameLine();
    if (ImGui::ArrowButton("##proxima", ImGuiDir_Down)) findNext(tab, true);
    ImGui::SetItemTooltip("Próxima (Enter, F3)");
    ImGui::SameLine();
    ImGui::Checkbox("Aa", &findOptions_.matchCase);
    ImGui::SetItemTooltip("Diferenciar maiúsculas");
    ImGui::SameLine();
    ImGui::Checkbox("Palavra", &findOptions_.wholeWord);
    ImGui::SetItemTooltip("Só a palavra inteira");
    ImGui::SameLine();
    if (ImGui::SmallButton(replaceOpen_ ? "Sem troca" : "Trocar...")) {
        replaceOpen_ = !replaceOpen_;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("x")) {
        findOpen_ = false;
        focusCode_ = true;
    }
    if (replaceOpen_) {
        ImGui::SetNextItemWidth(field);
        const bool enter = ImGui::InputTextWithHint("##trocar", "Trocar por", &replaceText_,
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Trocar") || enter) {
            // Troca a ocorrência selecionada e vai para a próxima.
            const std::string selected = tab.doc.selectedText();
            const bool same = findOptions_.matchCase ? selected == findText_
                                                     : text::foldForSearch(selected) == text::foldForSearch(findText_);
            if (!findText_.empty() && same) {
                tab.doc.insert(replaceText_);
            }
            findNext(tab, true);
            if (enter) {
                ImGui::SetKeyboardFocusHere(-1);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Trocar todas")) {
            const int replaced = tab.doc.replaceAll(findText_, replaceText_, findOptions_);
            log::info("{}: {} ocorrência(s) trocada(s)", tab.title, replaced);
        }
    }
    ImGui::PopID();
}

void CodePanel::findNext(Tab& tab, bool forward) {
    if (findText_.empty()) {
        return;
    }
    const code::Range current = tab.doc.selection();
    const Position from = forward ? current.end : current.begin;
    if (const auto hit = tab.doc.find(findText_, from, forward, findOptions_)) {
        tab.doc.setSelection(hit->begin, hit->end);
        tab.centerCursor = true;
    }
}

void CodePanel::drawStatus(Editor& editor, Tab& tab) {
    const Position cursor = tab.doc.cursor();
    const int column = CodeDocument::displayColumn(tab.doc.line(cursor.line), cursor.column) + 1;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Ln %d, Col %d", cursor.line + 1, column);
    if (tab.doc.hasSelection()) {
        ImGui::SameLine();
        const std::string selected = tab.doc.selectedText();
        ImGui::TextDisabled("(%d selecionados)", static_cast<int>(selected.size()));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("|  %d linhas  |  Lua", tab.doc.lineCount());

    const std::optional<code::ErrorLocation>& error = tab.syntaxError ? tab.syntaxError : tab.runtimeError;
    if (error) {
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        const std::string hint = code::explainLuaError(error->message);
        const std::string label = std::format("{} na linha {}: {}", tab.syntaxError ? "Erro" : "Erro no jogo",
                                              error->line, hint.empty() ? error->message : hint);
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kError);
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None,
                              {std::min(ImGui::CalcTextSize(label.c_str()).x, ImGui::GetContentRegionAvail().x), 0})) {
            tab.doc.setCursor({error->line - 1, 0});
            tab.doc.move(CodeDocument::Move::Home, false);
            tab.centerCursor = true;
            focusCode_ = true;
        }
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s\nClique para ir até a linha", error->message.c_str());
    } else if (!editor.isEditing()) {
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::TextColored(theme::kSuccess, "Jogo rodando: salvar recarrega o script");
    }
}

// ---------------------------------------------------------------------------
// Área do texto
// ---------------------------------------------------------------------------
void CodePanel::drawCode(Editor& editor, Tab& tab, ImFont* monospace) {
    CodeDocument& doc = tab.doc;
    if (!completion_.open) {
        checkSyntax(tab, false); // com a lista aberta a palavra ainda está pela metade
    }
    updateLineStates(tab);

    const float statusHeight = ImGui::GetFrameHeightWithSpacing();
    if (monospace) {
        ImGui::PushFont(monospace, editor.settings().codeFontSize);
    }
    const float charWidth = ImGui::CalcTextSize("M").x;
    const float lineHeight = std::floor(ImGui::GetTextLineHeight() * 1.25f);
    const float textOffsetY = std::floor((lineHeight - ImGui::GetTextLineHeight()) * 0.5f);
    const int digits = std::max(3, static_cast<int>(std::to_string(doc.lineCount()).size()));
    const float markerWidth = charWidth * 1.6f;
    const float gutterWidth = markerWidth + charWidth * static_cast<float>(digits) + charWidth * 1.2f;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.075f, 0.082f, 0.098f, 1.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    ImGui::BeginChild("##codigo", {0.0f, -statusHeight}, ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs |
                          ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiID id = window->GetID("##texto");
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiIO& io = ImGui::GetIO();

    const ImVec2 origin = ImGui::GetCursorScreenPos(); // já com a rolagem
    const ImRect inner = window->InnerRect;
    const float viewHeight = inner.GetHeight();
    const int pageLines = std::max(1, static_cast<int>(viewHeight / lineHeight) - 1);
    const float textX = origin.x + gutterWidth + charWidth * 0.5f;
    const float contentWidth = gutterWidth + charWidth * (static_cast<float>(tab.widestColumn) + 8.0f);
    ImGui::Dummy({contentWidth, static_cast<float>(doc.lineCount()) * lineHeight + viewHeight * 0.5f});

    auto positionAt = [&](ImVec2 mouse) {
        const int line = std::clamp(static_cast<int>(std::floor((mouse.y - origin.y) / lineHeight)), 0, doc.lineCount() - 1);
        const int columnOnScreen = std::max(0, static_cast<int>(std::floor((mouse.x - textX) / charWidth + 0.5f)));
        return Position{line, CodeDocument::byteColumnAt(doc.line(line), columnOnScreen)};
    };
    auto screenX = [&](int line, int column) {
        return textX + charWidth * static_cast<float>(CodeDocument::displayColumn(doc.line(line), column));
    };

    // ---- Foco e mouse --------------------------------------------------------
    const bool hovered = ImGui::IsWindowHovered() && inner.Contains(io.MousePos);
    // Como um campo de texto: um clique fora do texto, ou o foco indo para outra janela
    // (a cena ao apertar F5, por exemplo), devolve o teclado e o mouse ao resto do editor.
    // Sem isso o texto ficava com o teclado para sempre: W A S D iam para o script e a cena,
    // a câmera e o jogo não respondiam.
    if (g.ActiveId == id) {
        const bool clickedOutside = !hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                                                 ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                                                 ImGui::IsMouseClicked(ImGuiMouseButton_Middle));
        if (clickedOutside || g.NavWindow != window) {
            ImGui::ClearActiveID();
            dragging_ = gutterDrag_ = false;
            completion_.open = false;
        }
    }
    if (std::exchange(focusCode_, false)) {
        ImGui::FocusWindow(window);
        ImGui::SetActiveID(id, window);
        ImGui::SetFocusID(id, window);
        blinkStart_ = ImGui::GetTime();
    }
    const bool overScrollbar = io.MousePos.x > inner.Max.x - (window->ScrollbarY ? ImGui::GetStyle().ScrollbarSize : 0.0f) ||
                               io.MousePos.y > inner.Max.y - (window->ScrollbarX ? ImGui::GetStyle().ScrollbarSize : 0.0f);
    const bool inGutter = io.MousePos.x < inner.Min.x + gutterWidth;
    if (hovered && !overScrollbar) {
        ImGui::SetMouseCursor(inGutter ? ImGuiMouseCursor_Arrow : ImGuiMouseCursor_TextInput);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
            completion_.open = false;
            blinkStart_ = ImGui::GetTime();
            const Position at = positionAt(io.MousePos);
            if (inGutter) {
                gutterDrag_ = true;
                gutterAnchor_ = at.line;
                doc.selectLine(at.line);
            } else if (io.MouseClickedCount[ImGuiMouseButton_Left] >= 3) {
                doc.selectLine(at.line);
            } else if (io.MouseClickedCount[ImGuiMouseButton_Left] == 2) {
                doc.selectWord(at);
            } else {
                doc.setCursor(at, io.KeyShift);
                dragging_ = true;
            }
        }
        // Ctrl+roda: tamanho da letra.
        if (io.KeyCtrl && io.MouseWheel != 0.0f) {
            float& size = editor.settings().codeFontSize;
            size = std::clamp(size + (io.MouseWheel > 0.0f ? 1.0f : -1.0f), kMinFont, kMaxFont);
            ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, id);
        }
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (dragging_ || gutterDrag_) && g.ActiveId == id) {
        const Position at = positionAt(io.MousePos);
        if (gutterDrag_) {
            const int first = std::min(gutterAnchor_, at.line);
            const int last = std::max(gutterAnchor_, at.line);
            const Position end = last + 1 < doc.lineCount() ? Position{last + 1, 0}
                                                            : Position{last, static_cast<int>(doc.line(last).size())};
            if (at.line >= gutterAnchor_) {
                doc.setSelection({first, 0}, end);
            } else {
                doc.setSelection(end, {first, 0});
            }
        } else {
            doc.setCursor(at, true);
        }
        // Arrastar para fora da área rola o texto.
        if (io.MousePos.y < inner.Min.y) {
            ImGui::SetScrollY(window->Scroll.y - lineHeight);
        } else if (io.MousePos.y > inner.Max.y) {
            ImGui::SetScrollY(window->Scroll.y + lineHeight);
        }
        if (io.MousePos.x > inner.Max.x) {
            ImGui::SetScrollX(window->Scroll.x + charWidth * 2.0f);
        } else if (io.MousePos.x < inner.Min.x + gutterWidth && !gutterDrag_) {
            ImGui::SetScrollX(std::max(0.0f, window->Scroll.x - charWidth * 2.0f));
        }
    } else {
        dragging_ = false;
        gutterDrag_ = false;
    }

    editing_ = g.ActiveId == id;
    if (editing_) {
        ImGui::KeepAliveID(id);
        handleKeys(editor, tab, id, pageLines);
    }

    // ---- Rolagem até o cursor --------------------------------------------------
    const Position cursor = doc.cursor();
    const float cursorY = static_cast<float>(cursor.line) * lineHeight;
    const float cursorX = charWidth * static_cast<float>(CodeDocument::displayColumn(doc.line(cursor.line), cursor.column));
    if (std::exchange(tab.centerCursor, false)) {
        ImGui::SetScrollY(std::max(0.0f, cursorY - viewHeight * 0.4f));
        tab.scrollToCursor = true;
    }
    if (std::exchange(tab.scrollToCursor, false)) {
        if (cursorY < window->Scroll.y) {
            ImGui::SetScrollY(cursorY);
        } else if (cursorY + lineHeight * 2.0f > window->Scroll.y + viewHeight) {
            ImGui::SetScrollY(cursorY + lineHeight * 2.0f - viewHeight);
        }
        const float textWidth = inner.GetWidth() - gutterWidth - charWidth * 2.0f;
        if (cursorX < window->Scroll.x) {
            ImGui::SetScrollX(std::max(0.0f, cursorX - charWidth * 4.0f));
        } else if (cursorX > window->Scroll.x + textWidth) {
            ImGui::SetScrollX(cursorX - textWidth + charWidth * 4.0f);
        }
    }

    // ---- Desenho ----------------------------------------------------------------
    ImDrawList* draw = window->DrawList;
    const int firstLine = std::max(0, static_cast<int>(window->Scroll.y / lineHeight));
    const int lastLine = std::min(doc.lineCount() - 1, firstLine + static_cast<int>(viewHeight / lineHeight) + 1);
    const code::Range selection = doc.selection();
    const ImU32 selectionColor = IM_COL32(64, 98, 150, 150);
    const ImU32 currentLineColor = IM_COL32(255, 255, 255, 10);
    const ImU32 findColor = IM_COL32(230, 160, 60, 70);
    const ImU32 wordColor = IM_COL32(255, 255, 255, 22);
    const ImU32 guideColor = IM_COL32(255, 255, 255, 18);
    const std::optional<code::ErrorLocation>& error = tab.syntaxError ? tab.syntaxError : tab.runtimeError;
    const int errorLine = error ? error->line - 1 : -1;

    // Palavra selecionada: destaca as outras ocorrências.
    std::string selectedWord;
    if (doc.hasSelection() && selection.begin.line == selection.end.line) {
        selectedWord = doc.selectedText();
        const bool word = !selectedWord.empty() && std::all_of(selectedWord.begin(), selectedWord.end(), [](char c) {
            return code::isIdentifierChar(c) || static_cast<unsigned char>(c) >= 0x80;
        });
        if (!word) {
            selectedWord.clear();
        }
    }
    const auto bracket = editing_ ? matchingBracket(doc, cursor) : std::nullopt;

    const ImRect textClip(inner.Min.x + gutterWidth, inner.Min.y, inner.Max.x, inner.Max.y);
    draw->PushClipRect(textClip.Min, textClip.Max, true);
    std::vector<code::Token> tokens;
    for (int i = firstLine; i <= lastLine; ++i) {
        const std::string& line = doc.line(i);
        const float y = origin.y + static_cast<float>(i) * lineHeight;
        if (i == cursor.line && !doc.hasSelection()) {
            draw->AddRectFilled({inner.Min.x, y}, {inner.Max.x, y + lineHeight}, currentLineColor);
        }
        if (i == errorLine) {
            draw->AddRectFilled({inner.Min.x, y}, {inner.Max.x, y + lineHeight}, IM_COL32(220, 60, 60, 28));
        }
        // Guias de recuo
        const int indent = CodeDocument::indentation(line.find_first_not_of(" \t") == std::string::npos ? std::string_view() : line);
        for (int level = code::kTabSize; level < indent; level += code::kTabSize) {
            const float x = textX + charWidth * static_cast<float>(level);
            draw->AddLine({x, y}, {x, y + lineHeight}, guideColor);
        }
        // Seleção
        if (doc.hasSelection() && i >= selection.begin.line && i <= selection.end.line) {
            const int from = i == selection.begin.line ? selection.begin.column : 0;
            const int to = i == selection.end.line ? selection.end.column : static_cast<int>(line.size());
            float x0 = screenX(i, from);
            float x1 = screenX(i, to);
            if (i != selection.end.line) {
                x1 += charWidth * 0.5f; // a quebra de linha também está selecionada
            }
            draw->AddRectFilled({x0, y}, {x1, y + lineHeight}, selectionColor);
        }
        // Ocorrências da busca e da palavra selecionada
        if (findOpen_ && !findText_.empty()) {
            for (const auto& [b, e] : CodeDocument::findInLine(line, findText_, findOptions_)) {
                draw->AddRectFilled({screenX(i, b), y}, {screenX(i, e), y + lineHeight}, findColor, 2.0f);
            }
        } else if (!selectedWord.empty()) {
            for (const auto& [b, e] : CodeDocument::findInLine(line, selectedWord, {true, true})) {
                if (!(i == selection.begin.line && b == selection.begin.column)) {
                    draw->AddRectFilled({screenX(i, b), y}, {screenX(i, e), y + lineHeight}, wordColor, 2.0f);
                }
            }
        }
        if (bracket) {
            for (const Position p : {bracket->first, bracket->second}) {
                if (p.line == i) {
                    draw->AddRect({screenX(i, p.column), y + 1.0f}, {screenX(i, p.column + 1), y + lineHeight - 1.0f},
                                  IM_COL32(200, 200, 200, 110));
                }
            }
        }
        // Texto com cores
        code::tokenizeLine(line, tab.lineStates[static_cast<std::size_t>(i)], tokens);
        for (const code::Token& token : tokens) {
            const char* begin = line.data() + token.begin;
            const char* end = line.data() + token.end;
            draw->AddText({screenX(i, token.begin), y + textOffsetY}, tokenColor(token.kind), begin, end);
        }
        // Erro: sublinhado ondulado
        if (i == errorLine) {
            const std::size_t first = line.find_first_not_of(" \t");
            const float x0 = first == std::string::npos ? textX : screenX(i, static_cast<int>(first));
            const float x1 = std::max(screenX(i, static_cast<int>(line.size())), x0 + charWidth * 3.0f);
            squiggle(draw, x0, x1, y + lineHeight - 3.0f, ui::color(theme::kError));
        }
    }
    // Cursor piscando
    if (editing_) {
        const double t = ImGui::GetTime() - blinkStart_;
        if (std::fmod(t, 1.1) < 0.7) {
            const float x = screenX(cursor.line, cursor.column);
            const float y = origin.y + cursorY;
            draw->AddRectFilled({x - 1.0f, y + 1.0f}, {x + 1.0f, y + lineHeight - 1.0f}, ui::color(theme::kAccent));
        }
    }
    draw->PopClipRect();

    // ---- Margem com os números (fica parada na rolagem horizontal) -------------------
    draw->PushClipRect(inner.Min, {inner.Min.x + gutterWidth, inner.Max.y}, true);
    draw->AddRectFilled(inner.Min, {inner.Min.x + gutterWidth, inner.Max.y}, IM_COL32(17, 19, 23, 255));
    for (int i = firstLine; i <= lastLine; ++i) {
        const float y = origin.y + static_cast<float>(i) * lineHeight;
        const std::string number = std::to_string(i + 1);
        const bool current = i == cursor.line;
        const float x = inner.Min.x + gutterWidth - charWidth * (static_cast<float>(number.size()) + 0.8f);
        draw->AddText({x, y + textOffsetY}, current ? IM_COL32(220, 224, 230, 255) : IM_COL32(95, 102, 114, 255),
                      number.c_str());
        if (i == errorLine) {
            const float r = lineHeight * 0.22f;
            draw->AddCircleFilled({inner.Min.x + markerWidth * 0.5f + 1.0f, y + lineHeight * 0.5f}, r,
                                  ui::color(tab.syntaxError ? theme::kError : theme::kWarning));
        }
    }
    draw->AddLine({inner.Min.x + gutterWidth - 1.0f, inner.Min.y}, {inner.Min.x + gutterWidth - 1.0f, inner.Max.y},
                  IM_COL32(255, 255, 255, 14));
    draw->PopClipRect();

    // ---- Dicas: erro na linha ou nome da API sob o mouse -------------------------
    if (hovered && !overScrollbar && !dragging_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const Position at = positionAt(io.MousePos);
        const float lineTop = origin.y + static_cast<float>(at.line) * lineHeight;
        const bool onLine = io.MousePos.y >= lineTop && io.MousePos.y < lineTop + lineHeight;
        if (onLine && at.line == errorLine && error) {
            if (monospace) {
                ImGui::PopFont();
            }
            if (ImGui::BeginTooltip()) {
                ImGui::TextColored(tab.syntaxError ? theme::kError : theme::kWarning, "%s",
                                   tab.syntaxError ? "Erro de sintaxe" : "Erro com o jogo rodando");
                ImGui::TextUnformatted(error->message.c_str());
                const std::string hint = code::explainLuaError(error->message);
                if (!hint.empty()) {
                    ImGui::TextDisabled("%s", hint.c_str());
                }
                ImGui::EndTooltip();
            }
            if (monospace) {
                ImGui::PushFont(monospace, editor.settings().codeFontSize);
            }
        } else if (onLine && !inGutter) {
            const code::Range word = doc.wordAt(at);
            const std::string& text = doc.line(at.line);
            if (!word.empty() && at.column >= word.begin.column && at.column <= word.end.column) {
                const code::CompletionContext context =
                    code::completionContext(text, word.end.column, tab.lineStates[static_cast<std::size_t>(at.line)]);
                const std::string scope = context.separator == ':' ? ":" : context.scope;
                const code::ApiEntry* api = (context.insideComment || context.insideString)
                                                ? nullptr
                                                : code::findApi(scope, context.prefix);
                if (api) {
                    if (monospace) {
                        ImGui::PopFont();
                    }
                    if (ImGui::BeginTooltip()) {
                        const std::string title = std::format("{}{}{}", scope == ":" ? "entidade:" : scope.empty() ? "" : scope + ".",
                                                              api->name, api->signature);
                        ImGui::TextColored(theme::kAccent, "%s", title.c_str());
                        ImGui::TextUnformatted(std::string(api->description).c_str());
                        ImGui::EndTooltip();
                    }
                    if (monospace) {
                        ImGui::PushFont(monospace, editor.settings().codeFontSize);
                    }
                }
            }
        }
    }

    // IME e entrada de texto do sistema (o SDL só manda caracteres com isso ligado).
    if (editing_) {
        ImGuiPlatformImeData& ime = g.PlatformImeData;
        ime.WantVisible = true;
        ime.WantTextInput = true;
        ime.InputPos = {screenX(cursor.line, cursor.column), origin.y + cursorY};
        ime.InputLineHeight = lineHeight;
        ime.ViewportId = window->Viewport->ID;
    }

    const ImVec2 cursorScreen{screenX(cursor.line, cursor.column), origin.y + cursorY};
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (completion_.open && editing_) {
        drawCompletion(tab, cursorScreen, lineHeight);
    }
    if (monospace) {
        ImGui::PopFont();
    }
}

// ---------------------------------------------------------------------------
// Teclado
// ---------------------------------------------------------------------------
void CodePanel::handleKeys(Editor& editor, Tab& tab, unsigned int idValue, int pageLines) {
    CodeDocument& doc = tab.doc;
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiID id = idValue;
    const std::uint64_t revisionBefore = doc.revision();
    const Position cursorBefore = doc.cursor();

    // O texto fica com as setas, Tab, Enter e Esc (a navegação do ImGui não os usa).
    g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right) | (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);
    for (const ImGuiKey key : {ImGuiKey_Tab, ImGuiKey_Escape, ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Home,
                               ImGuiKey_End, ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_Backspace, ImGuiKey_Delete,
                               ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow}) {
        ImGui::SetKeyOwner(key, id);
    }
    auto pressed = [&](ImGuiKey key) { return ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, id); };
    auto shortcut = [&](ImGuiKeyChord chord) {
        return ImGui::Shortcut(chord, ImGuiInputFlags_Repeat | ImGuiInputFlags_RouteFocused, id);
    };
    const bool shift = io.KeyShift;
    const bool ctrl = io.KeyCtrl;
    const bool alt = io.KeyAlt;
    bool moved = false;
    bool typed = false;
    bool forceCompletion = false;

    // ---- Lista do autocompletar tem prioridade nas setas, Enter, Tab e Esc
    if (completion_.open) {
        const int count = static_cast<int>(completion_.items.size());
        if (pressed(ImGuiKey_DownArrow)) {
            completion_.selected = (completion_.selected + 1) % std::max(count, 1);
            return;
        }
        if (pressed(ImGuiKey_UpArrow)) {
            completion_.selected = (completion_.selected - 1 + count) % std::max(count, 1);
            return;
        }
        if (pressed(ImGuiKey_PageDown)) {
            completion_.selected = std::min(count - 1, completion_.selected + 8);
            return;
        }
        if (pressed(ImGuiKey_PageUp)) {
            completion_.selected = std::max(0, completion_.selected - 8);
            return;
        }
        if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || pressed(ImGuiKey_Tab)) {
            acceptCompletion(tab);
            return;
        }
        if (pressed(ImGuiKey_Escape)) {
            completion_.open = false;
            return;
        }
    }

    // ---- Comandos com Ctrl
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_S)) {
        saveTab(editor, tab);
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Z)) {
        doc.undo();
        moved = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Y) || shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) {
        doc.redo();
        moved = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_A)) {
        doc.selectAll();
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_C) || shortcut(ImGuiMod_Ctrl | ImGuiKey_Insert)) {
        ImGui::SetClipboardText(doc.copy().c_str());
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_X)) {
        ImGui::SetClipboardText(doc.cut().c_str());
        moved = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_V) || shortcut(ImGuiMod_Shift | ImGuiKey_Insert)) {
        if (const char* clip = ImGui::GetClipboardText()) {
            std::string text(clip);
            std::erase(text, '\r');
            doc.insert(text);
            moved = true;
        }
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_D)) {
        doc.duplicateLines();
        moved = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_K)) {
        doc.deleteLines();
        moved = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Slash) || shortcut(ImGuiMod_Ctrl | ImGuiKey_Semicolon) ||
        shortcut(ImGuiMod_Ctrl | ImGuiKey_KeypadDivide)) {
        doc.toggleComment();
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_F)) {
        findOpen_ = true;
        focusFind_ = true;
        if (doc.hasSelection() && doc.selection().begin.line == doc.selection().end.line) {
            findText_ = doc.selectedText();
        }
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_H)) {
        findOpen_ = replaceOpen_ = true;
        focusFind_ = true;
        if (doc.hasSelection() && doc.selection().begin.line == doc.selection().end.line) {
            findText_ = doc.selectedText();
        }
    }
    if (shortcut(ImGuiKey_F3)) {
        findNext(tab, true);
    }
    if (shortcut(ImGuiMod_Shift | ImGuiKey_F3)) {
        findNext(tab, false);
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_G)) {
        openGoto_ = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_W)) {
        closeActive_ = true; // fecha depois de desenhar (a aba ainda está em uso)
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Space)) {
        forceCompletion = true;
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Equal) || shortcut(ImGuiMod_Ctrl | ImGuiKey_KeypadAdd)) {
        editor.settings().codeFontSize = std::min(kMaxFont, editor.settings().codeFontSize + 1.0f);
    }
    if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Minus) || shortcut(ImGuiMod_Ctrl | ImGuiKey_KeypadSubtract)) {
        editor.settings().codeFontSize = std::max(kMinFont, editor.settings().codeFontSize - 1.0f);
    }
    if (shortcut(ImGuiMod_Alt | ImGuiKey_UpArrow)) {
        doc.moveLines(-1);
        moved = true;
    } else if (shortcut(ImGuiMod_Alt | ImGuiKey_DownArrow)) {
        doc.moveLines(1);
        moved = true;
    }

    // ---- Movimento e edição
    using Move = CodeDocument::Move;
    struct KeyMove {
        ImGuiKey key;
        Move plain;
        Move withCtrl;
    };
    static constexpr KeyMove kMoves[] = {
        {ImGuiKey_LeftArrow, Move::Left, Move::WordLeft},   {ImGuiKey_RightArrow, Move::Right, Move::WordRight},
        {ImGuiKey_UpArrow, Move::Up, Move::Up},             {ImGuiKey_DownArrow, Move::Down, Move::Down},
        {ImGuiKey_Home, Move::Home, Move::Start},           {ImGuiKey_End, Move::End, Move::End_},
        {ImGuiKey_PageUp, Move::PageUp, Move::PageUp},      {ImGuiKey_PageDown, Move::PageDown, Move::PageDown},
    };
    if (!alt) {
        for (const KeyMove& entry : kMoves) {
            if (pressed(entry.key)) {
                if (ctrl && (entry.key == ImGuiKey_UpArrow || entry.key == ImGuiKey_DownArrow)) {
                    // Ctrl+↑/↓ rola sem mover o cursor.
                    ImGuiWindow* window = ImGui::GetCurrentWindow();
                    ImGui::SetScrollY(window->Scroll.y + (entry.key == ImGuiKey_UpArrow ? -1.0f : 1.0f) *
                                                             ImGui::GetTextLineHeight() * 1.25f);
                    continue;
                }
                doc.move(ctrl ? entry.withCtrl : entry.plain, shift, pageLines);
                moved = true;
                completion_.open = false;
            }
        }
    }
    if (pressed(ImGuiKey_Backspace)) {
        if (ctrl) {
            doc.deleteWordLeft();
        } else {
            doc.backspace();
        }
        moved = true;
        typed = completion_.open;
    }
    if (pressed(ImGuiKey_Delete) && !shift) {
        if (ctrl) {
            doc.deleteWordRight();
        } else {
            doc.deleteForward();
        }
        moved = true;
    }
    if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter)) {
        doc.newLine();
        moved = true;
    }
    if (pressed(ImGuiKey_Tab) && !ctrl) {
        if (shift) {
            doc.unindent();
        } else {
            doc.indent();
        }
        moved = true;
    }
    if (pressed(ImGuiKey_Escape)) {
        if (findOpen_) {
            findOpen_ = false;
        } else if (doc.hasSelection()) {
            doc.setCursor(doc.cursor());
        }
    }

    // ---- Caracteres digitados (com AltGr = Ctrl+Alt no Windows, para "/", "?", "°"...)
    if (!io.InputQueueCharacters.empty() && (!ctrl || alt)) {
        for (const ImWchar c : io.InputQueueCharacters) {
            if (c < 32 || c == 127) {
                continue;
            }
            const std::string character = utf8(c);
            doc.type(character);
            typed = true;
            moved = true;
            const char first = character.front();
            if (!code::isIdentifierChar(first) && first != '.' && first != ':' &&
                static_cast<unsigned char>(first) < 0x80) {
                completion_.open = false;
                typed = false;
            }
        }
        io.InputQueueCharacters.resize(0);
    }

    if (doc.revision() != revisionBefore) {
        tab.editedAt = ImGui::GetTime();
        tab.runtimeError.reset(); // o texto mudou: a linha do erro pode não ser mais a mesma
    }
    if (moved || doc.cursor() != cursorBefore) {
        tab.scrollToCursor = true;
        blinkStart_ = ImGui::GetTime();
    }
    if (typed || forceCompletion) {
        updateCompletion(tab, forceCompletion);
    } else if (completion_.open && doc.cursor() != cursorBefore) {
        completion_.open = false;
    }
}

void CodePanel::updateCompletion(Tab& tab, bool force) {
    CodeDocument& doc = tab.doc;
    updateLineStates(tab);
    const Position cursor = doc.cursor();
    const code::LineState state = static_cast<std::size_t>(cursor.line) < tab.lineStates.size()
                                      ? tab.lineStates[static_cast<std::size_t>(cursor.line)]
                                      : code::LineState{};
    code::CompletionContext context = code::completionContext(doc.line(cursor.line), cursor.column, state);
    // Sem separador, só sugere depois de 2 letras (ou com Ctrl+Espaço).
    if (!force && context.separator == 0 && context.prefix.size() < 2) {
        completion_.open = false;
        return;
    }
    if (force && context.separator == 0 && context.prefix.empty()) {
        context.prefix = ""; // mostra tudo que é global
    }
    std::vector<code::Completion> items = code::complete(context, doc.text(), 60);
    if (force && items.empty() && context.separator == 0) {
        // Ctrl+Espaço sem nada digitado: os nomes globais da API.
        for (const code::ApiEntry& entry : code::luaApi()) {
            if (entry.scope.empty() && entry.kind != code::CompletionKind::Snippet) {
                items.push_back({std::string(entry.name), std::string(entry.name),
                                 std::string(entry.signature) + " — " + std::string(entry.description), entry.kind});
            }
        }
    }
    completion_.items = std::move(items);
    completion_.selected = 0;
    completion_.range = {{cursor.line, context.prefixBegin}, cursor};
    completion_.open = !completion_.items.empty();
}

void CodePanel::acceptCompletion(Tab& tab) {
    if (!completion_.open || completion_.items.empty()) {
        completion_.open = false;
        return;
    }
    const code::Completion& item = completion_.items[static_cast<std::size_t>(completion_.selected)];
    CodeDocument& doc = tab.doc;
    std::string insert = item.insertText;
    const std::string& line = doc.line(completion_.range.end.line);
    const bool callable = item.kind == code::CompletionKind::Function || item.kind == code::CompletionKind::Method;
    const bool parenthesisFollows = completion_.range.end.column < static_cast<int>(line.size()) &&
                                    line[static_cast<std::size_t>(completion_.range.end.column)] == '(';
    bool insideParentheses = false;
    if (callable && !parenthesisFollows) {
        insert += "()";
        insideParentheses = !item.detail.starts_with("()");
    }
    doc.replace(completion_.range, insert);
    if (insideParentheses) {
        doc.move(CodeDocument::Move::Left, false);
    }
    doc.breakTyping();
    completion_.open = false;
    tab.scrollToCursor = true;
    tab.editedAt = ImGui::GetTime();
}

void CodePanel::drawCompletion(Tab& tab, ImVec2 cursorScreen, float lineHeight) {
    (void)tab;
    const int count = static_cast<int>(completion_.items.size());
    if (count == 0) {
        return;
    }
    const int visible = std::min(count, 9);
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    ImGui::SetNextWindowPos({cursorScreen.x - ImGui::CalcTextSize("abc ").x, cursorScreen.y + lineHeight + 2.0f});
    ImGui::SetNextWindowSize({0.0f, 0.0f});
    const ImGuiWindowFlags flags = ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ui::em(0.3f), ui::em(0.3f)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {ui::em(0.4f), 0.0f});
    if (ImGui::Begin("##autocompletar", nullptr, flags)) {
        // Janela de 9 linhas que acompanha a escolha.
        int first = std::clamp(completion_.selected - visible / 2, 0, std::max(0, count - visible));
        float labelWidth = 0.0f;
        for (const auto& item : completion_.items) {
            labelWidth = std::max(labelWidth, ImGui::CalcTextSize(item.label.c_str()).x);
        }
        const float iconWidth = ImGui::CalcTextSize(":fn ").x;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        for (int i = first; i < first + visible; ++i) {
            const code::Completion& item = completion_.items[static_cast<std::size_t>(i)];
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            if (i == completion_.selected) {
                draw->AddRectFilled(pos, {pos.x + iconWidth + labelWidth + ui::em(0.6f), pos.y + rowHeight},
                                    IM_COL32(64, 98, 150, 200), 3.0f);
            }
            draw->AddText({pos.x + 2.0f, pos.y + 1.0f}, completionColor(item.kind), completionIcon(item.kind));
            draw->AddText({pos.x + iconWidth, pos.y + 1.0f}, IM_COL32(225, 228, 234, 255), item.label.c_str());
            ImGui::Dummy({iconWidth + labelWidth + ui::em(0.6f), rowHeight});
        }
        if (count > visible) {
            ImGui::TextDisabled("%d de %d", completion_.selected + 1, count);
        }
        const code::Completion& chosen = completion_.items[static_cast<std::size_t>(completion_.selected)];
        if (!chosen.detail.empty()) {
            ImGui::Dummy({0.0f, ui::em(0.2f)});
            ImGui::Separator();
            ImGui::Dummy({0.0f, ui::em(0.2f)});
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(labelWidth + iconWidth, ui::em(20.0f)));
            ImGui::TextColored(theme::kTextMuted, "%s", chosen.detail.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ---------------------------------------------------------------------------
// Janelas: fechar com alterações e ir para a linha
// ---------------------------------------------------------------------------
void CodePanel::drawModals(Editor& editor) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
    if (closeRequest_ && !ImGui::IsPopupOpen(kClosePopup)) {
        ImGui::OpenPopup(kClosePopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kClosePopup, nullptr, flags)) {
        const std::size_t index = closeRequest_.value_or(0);
        if (!closeRequest_ || index >= tabs_.size()) {
            closeRequest_.reset();
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        ImGui::Text("Salvar as alterações em \"%s\"?", tabs_[index]->title.c_str());
        ImGui::TextDisabled("Se não salvar, as alterações serão perdidas.");
        ImGui::Spacing();
        const float w = ui::em(7.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme::kAccentSoft);
        if (ImGui::Button("Salvar", {w, 0})) {
            if (saveTab(editor, *tabs_[index])) {
                closeTab(editor, index);
            }
            closeRequest_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::Button("Não salvar", {w, 0})) {
            closeTab(editor, index);
            closeRequest_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar", {w, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            closeRequest_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (std::exchange(openGoto_, false) && active_) {
        gotoLine_ = active_->doc.cursor().line + 1;
        ImGui::OpenPopup(kGotoPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kGotoPopup, nullptr, flags)) {
        if (!active_) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        ImGui::Text("Linha (1 a %d):", active_->doc.lineCount());
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(ui::em(8.0f));
        const bool enter = ImGui::InputInt("##linha", &gotoLine_, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Ir") || enter) {
            const int line = std::clamp(gotoLine_, 1, active_->doc.lineCount());
            active_->doc.setCursor({line - 1, 0});
            active_->doc.move(CodeDocument::Move::Home, false);
            active_->centerCursor = true;
            focusCode_ = true;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            focusCode_ = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace izi::editor
