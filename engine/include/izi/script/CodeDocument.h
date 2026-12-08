#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace izi::code {

inline constexpr int kTabSize = 4; // espaços por nível de recuo

// Posição no texto: linha (0 = primeira) e coluna em bytes UTF-8 dentro da linha.
struct Position {
    int line = 0;
    int column = 0;
    auto operator<=>(const Position&) const = default;
};

struct Range {
    Position begin;
    Position end;
    bool empty() const { return begin == end; }
};

struct FindOptions {
    bool matchCase = false;
    bool wholeWord = false;
};

// Texto de um arquivo de código sendo editado: linhas, cursor com seleção, comandos de
// edição de um editor de código (recuo automático, comentar linhas, mover linhas...),
// busca e desfazer. Não desenha nada: o painel "Código" do editor lê e chama.
//
// Colunas são em bytes, sempre num limite de caractere UTF-8 (acentos ocupam 2 bytes).
// Para desenhar, displayColumn() converte para colunas de tela (tabulação = 4).
class CodeDocument {
public:
    CodeDocument();
    explicit CodeDocument(std::string_view text);

    // Troca o texto inteiro (abrir arquivo): zera o desfazer e marca como salvo.
    // "\r\n" vira "\n".
    void setText(std::string_view text);
    // Troca o texto mantendo o desfazer (recarregar de fora): o cursor fica na mesma linha.
    void replaceText(std::string_view text);
    std::string text() const;

    const std::vector<std::string>& lines() const { return lines_; }
    int lineCount() const { return static_cast<int>(lines_.size()); }
    const std::string& line(int index) const { return lines_[static_cast<std::size_t>(index)]; }

    // ---- Cursor e seleção --------------------------------------------------
    Position cursor() const { return cursor_; }
    Position anchor() const { return anchor_; }
    bool hasSelection() const { return cursor_ != anchor_; }
    Range selection() const; // em ordem (begin <= end)
    std::string selectedText() const;
    std::string textIn(Range range) const;

    // Ajusta para dentro do texto e para um limite de caractere.
    Position clamp(Position position) const;
    void setCursor(Position position, bool extendSelection = false);
    void setSelection(Position anchor, Position cursor);
    void selectAll();
    void selectWord(Position position);   // duplo clique
    void selectLine(int line);            // clique no número da linha (inclui a quebra)

    enum class Move { Left, Right, WordLeft, WordRight, Up, Down, Home, End, PageUp, PageDown, Start, End_ };
    void move(Move move, bool extendSelection, int pageLines = 20);

    // ---- Edição (cada comando é um passo do desfazer) -----------------------
    void insert(std::string_view text);   // colar: troca a seleção pelo texto
    void type(std::string_view character); // digitar: junta letras seguidas num passo só
    void newLine();                        // Enter, com recuo automático
    void backspace();
    void deleteForward();
    void deleteWordLeft();
    void deleteWordRight();
    void indent();                         // Tab: recua as linhas selecionadas ou insere espaços
    void unindent();                       // Shift+Tab
    void toggleComment();                  // Ctrl+/: "-- " nas linhas
    void duplicateLines();                 // Ctrl+D
    void deleteLines();                    // Ctrl+Shift+K
    void moveLines(int delta);             // Alt+↑/↓
    std::string cut();                     // sem seleção, corta a linha inteira
    std::string copy() const;              // sem seleção, copia a linha inteira
    // Troca o texto de `range` (autocompletar). O cursor vai para o fim do texto novo.
    void replace(Range range, std::string_view text);

    // ---- Desfazer ------------------------------------------------------------
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void undo();
    void redo();
    // Fecha o passo de digitação atual (o próximo caractere começa outro passo).
    void breakTyping() { typing_ = false; }

    // Muda sempre que o texto muda (inclusive ao desfazer): para refazer realce e checagem.
    std::uint64_t revision() const { return revision_; }
    bool modified() const { return state_ != savedState_; }
    void markSaved() { savedState_ = state_; }

    // ---- Busca ----------------------------------------------------------------
    using FindOptions = code::FindOptions;
    // Próxima ocorrência a partir de `from` (ou anterior), dando a volta no texto.
    std::optional<Range> find(std::string_view query, Position from, bool forward, FindOptions options = {}) const;
    // Ocorrências numa linha (colunas em bytes), para destacar.
    static std::vector<std::pair<int, int>> findInLine(std::string_view line, std::string_view query, FindOptions options);
    int countMatches(std::string_view query, FindOptions options) const;
    // Troca todas (um passo do desfazer). Devolve quantas.
    int replaceAll(std::string_view query, std::string_view replacement, FindOptions options);

    // ---- Ajudas ---------------------------------------------------------------
    // Coluna na tela (tabulação até o próximo múltiplo de kTabSize, um caractere = 1).
    static int displayColumn(std::string_view line, int byteColumn);
    // Byte mais próximo de uma coluna da tela (clique do mouse).
    static int byteColumnAt(std::string_view line, int displayColumn);
    static int indentation(std::string_view line); // espaços no começo (tabulação = kTabSize)
    // Palavra (identificador) que termina em `position`: o que o autocompletar completa.
    Range wordBefore(Position position) const;
    Range wordAt(Position position) const;

private:
    struct Snapshot {
        std::vector<std::string> lines;
        Position cursor;
        Position anchor;
        std::uint64_t state = 0;
    };
    enum class EditKind { Other, Typing };

    void beginEdit(EditKind kind = EditKind::Other);
    void changed();
    void eraseRange(Range range);                 // sem desfazer
    Position insertAt(Position at, std::string_view text); // sem desfazer; devolve o fim
    void deleteSelection();
    std::pair<int, int> selectedLines() const;    // primeira e última linha tocadas
    void setLineIndent(int line, int spaces);
    void autoDedent();

    std::vector<std::string> lines_;
    Position cursor_;
    Position anchor_;
    int preferredColumn_ = -1; // coluna de tela mantida ao subir e descer

    std::vector<Snapshot> undo_;
    std::vector<Snapshot> redo_;
    bool typing_ = false;
    std::uint64_t revision_ = 1;
    std::uint64_t state_ = 1;     // identifica o conteúdo (volta ao desfazer)
    std::uint64_t nextState_ = 2;
    std::uint64_t savedState_ = 1;
    int dedentLine_ = -1;         // linha que perdeu recuo ao digitar "end" (pode voltar)
    int dedentAmount_ = 0;
};

} // namespace izi::code
