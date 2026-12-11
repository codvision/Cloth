#include "izi/script/CodeDocument.h"

#include "izi/script/LuaSyntax.h"

#include <algorithm>
#include <cctype>

namespace izi::code {

namespace {

constexpr std::size_t kMaxUndo = 400;

bool isContinuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

int nextChar(std::string_view line, int column) {
    const int size = static_cast<int>(line.size());
    if (column >= size) {
        return size;
    }
    ++column;
    while (column < size && isContinuation(line[static_cast<std::size_t>(column)])) {
        ++column;
    }
    return column;
}

int previousChar(std::string_view line, int column) {
    if (column <= 0) {
        return 0;
    }
    --column;
    while (column > 0 && isContinuation(line[static_cast<std::size_t>(column)])) {
        --column;
    }
    return column;
}

// Letras, dígitos, "_" e qualquer caractere fora do ASCII (acentos) formam palavras.
bool isWordByte(char c) {
    return isIdentifierChar(c) || static_cast<unsigned char>(c) >= 0x80;
}

enum class CharClass { Space, Word, Other };
CharClass classify(char c) {
    if (c == ' ' || c == '\t') {
        return CharClass::Space;
    }
    return isWordByte(c) ? CharClass::Word : CharClass::Other;
}

std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> lines;
    std::string current;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                continue; // "\r\n" -> "\n"
            }
            lines.push_back(std::move(current));
            current.clear();
        } else if (c == '\n') {
            lines.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    lines.push_back(std::move(current));
    return lines;
}

char lower(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

bool matchesAt(std::string_view line, std::size_t at, std::string_view query, const CodeDocument::FindOptions& options) {
    if (at + query.size() > line.size()) {
        return false;
    }
    for (std::size_t i = 0; i < query.size(); ++i) {
        const char a = line[at + i];
        const char b = query[i];
        if (options.matchCase ? a != b : lower(a) != lower(b)) {
            return false;
        }
    }
    if (options.wholeWord) {
        if (at > 0 && isWordByte(line[at - 1])) {
            return false;
        }
        const std::size_t after = at + query.size();
        if (after < line.size() && isWordByte(line[after])) {
            return false;
        }
    }
    return true;
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    return text;
}

// Palavras que, sozinhas no começo da linha, fecham o bloco de cima.
bool isClosingWord(std::string_view word) {
    return word == "end" || word == "else" || word == "elseif" || word == "until" || word == "}" || word == ")";
}

} // namespace

CodeDocument::CodeDocument() : lines_{std::string()} {}

CodeDocument::CodeDocument(std::string_view text) {
    setText(text);
}

void CodeDocument::setText(std::string_view text) {
    lines_ = splitLines(text);
    cursor_ = anchor_ = {};
    preferredColumn_ = -1;
    undo_.clear();
    redo_.clear();
    typing_ = false;
    dedentLine_ = -1;
    state_ = nextState_++;
    savedState_ = state_;
    ++revision_;
}

void CodeDocument::replaceText(std::string_view text) {
    beginEdit();
    const int line = cursor_.line;
    lines_ = splitLines(text);
    cursor_ = anchor_ = clamp({line, 0});
    changed();
}

std::string CodeDocument::text() const {
    std::string out;
    std::size_t size = 0;
    for (const std::string& line : lines_) {
        size += line.size() + 1;
    }
    out.reserve(size);
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        if (i > 0) {
            out.push_back('\n');
        }
        out += lines_[i];
    }
    return out;
}

// ---------------------------------------------------------------------------
// Cursor e seleção
// ---------------------------------------------------------------------------
Range CodeDocument::selection() const {
    return cursor_ < anchor_ ? Range{cursor_, anchor_} : Range{anchor_, cursor_};
}

std::string CodeDocument::textIn(Range range) const {
    if (range.end < range.begin) {
        std::swap(range.begin, range.end);
    }
    range.begin = clamp(range.begin);
    range.end = clamp(range.end);
    if (range.begin.line == range.end.line) {
        return line(range.begin.line).substr(static_cast<std::size_t>(range.begin.column),
                                             static_cast<std::size_t>(range.end.column - range.begin.column));
    }
    std::string out = line(range.begin.line).substr(static_cast<std::size_t>(range.begin.column));
    for (int i = range.begin.line + 1; i < range.end.line; ++i) {
        out.push_back('\n');
        out += line(i);
    }
    out.push_back('\n');
    out += line(range.end.line).substr(0, static_cast<std::size_t>(range.end.column));
    return out;
}

std::string CodeDocument::selectedText() const {
    return textIn(selection());
}

Position CodeDocument::clamp(Position position) const {
    position.line = std::clamp(position.line, 0, lineCount() - 1);
    const std::string& text = line(position.line);
    position.column = std::clamp(position.column, 0, static_cast<int>(text.size()));
    while (position.column > 0 && position.column < static_cast<int>(text.size()) &&
           isContinuation(text[static_cast<std::size_t>(position.column)])) {
        --position.column;
    }
    return position;
}

void CodeDocument::setCursor(Position position, bool extendSelection) {
    cursor_ = clamp(position);
    if (!extendSelection) {
        anchor_ = cursor_;
    }
    preferredColumn_ = -1;
    typing_ = false;
}

void CodeDocument::setSelection(Position anchor, Position cursor) {
    anchor_ = clamp(anchor);
    cursor_ = clamp(cursor);
    preferredColumn_ = -1;
    typing_ = false;
}

void CodeDocument::selectAll() {
    setSelection({0, 0}, {lineCount() - 1, static_cast<int>(lines_.back().size())});
}

void CodeDocument::selectWord(Position position) {
    const Range word = wordAt(clamp(position));
    setSelection(word.begin, word.end);
}

void CodeDocument::selectLine(int index) {
    index = std::clamp(index, 0, lineCount() - 1);
    if (index + 1 < lineCount()) {
        setSelection({index, 0}, {index + 1, 0});
    } else {
        setSelection({index, 0}, {index, static_cast<int>(line(index).size())});
    }
}

void CodeDocument::move(Move move, bool extendSelection, int pageLines) {
    typing_ = false;
    const bool collapse = hasSelection() && !extendSelection;
    Position target = cursor_;
    const std::string& text = line(cursor_.line);
    const bool vertical = move == Move::Up || move == Move::Down || move == Move::PageUp || move == Move::PageDown;
    if (!vertical) {
        preferredColumn_ = -1;
    } else if (preferredColumn_ < 0) {
        preferredColumn_ = displayColumn(text, cursor_.column);
    }

    switch (move) {
    case Move::Left:
        if (collapse) {
            target = selection().begin;
        } else if (target.column > 0) {
            target.column = previousChar(text, target.column);
        } else if (target.line > 0) {
            --target.line;
            target.column = static_cast<int>(line(target.line).size());
        }
        break;
    case Move::Right:
        if (collapse) {
            target = selection().end;
        } else if (target.column < static_cast<int>(text.size())) {
            target.column = nextChar(text, target.column);
        } else if (target.line + 1 < lineCount()) {
            ++target.line;
            target.column = 0;
        }
        break;
    case Move::WordLeft: {
        if (target.column == 0) {
            if (target.line > 0) {
                --target.line;
                target.column = static_cast<int>(line(target.line).size());
            }
            break;
        }
        int column = target.column;
        while (column > 0 && classify(text[static_cast<std::size_t>(column - 1)]) == CharClass::Space) {
            --column;
        }
        if (column > 0) {
            const CharClass kind = classify(text[static_cast<std::size_t>(column - 1)]);
            while (column > 0 && classify(text[static_cast<std::size_t>(column - 1)]) == kind) {
                --column;
            }
        }
        target.column = column;
        break;
    }
    case Move::WordRight: {
        const int size = static_cast<int>(text.size());
        if (target.column >= size) {
            if (target.line + 1 < lineCount()) {
                ++target.line;
                target.column = 0;
            }
            break;
        }
        int column = target.column;
        const CharClass kind = classify(text[static_cast<std::size_t>(column)]);
        while (column < size && classify(text[static_cast<std::size_t>(column)]) == kind) {
            ++column;
        }
        if (kind != CharClass::Space) {
            while (column < size && classify(text[static_cast<std::size_t>(column)]) == CharClass::Space) {
                ++column;
            }
        }
        target.column = column;
        break;
    }
    case Move::Up:
    case Move::Down:
    case Move::PageUp:
    case Move::PageDown: {
        const int step = move == Move::Up ? -1 : move == Move::Down ? 1 : move == Move::PageUp ? -pageLines : pageLines;
        const int newLine = std::clamp(target.line + step, 0, lineCount() - 1);
        if (newLine == target.line) {
            // Já na primeira/última linha: vai para o começo/fim dela.
            target.column = step < 0 ? 0 : static_cast<int>(text.size());
            preferredColumn_ = -1;
        } else {
            target.line = newLine;
            target.column = byteColumnAt(line(newLine), preferredColumn_);
        }
        break;
    }
    case Move::Home: {
        // Primeiro o início do texto da linha; apertando de novo, a coluna 0.
        const int first = static_cast<int>(text.find_first_not_of(" \t") == std::string::npos
                                                ? text.size()
                                                : text.find_first_not_of(" \t"));
        target.column = target.column == first ? 0 : first;
        break;
    }
    case Move::End:
        target.column = static_cast<int>(text.size());
        break;
    case Move::Start:
        target = {0, 0};
        break;
    case Move::End_:
        target = {lineCount() - 1, static_cast<int>(lines_.back().size())};
        break;
    }

    cursor_ = clamp(target);
    if (!extendSelection) {
        anchor_ = cursor_;
    }
}

// ---------------------------------------------------------------------------
// Edição
// ---------------------------------------------------------------------------
void CodeDocument::beginEdit(EditKind kind) {
    if (kind == EditKind::Typing && typing_) {
        redo_.clear();
        return; // continua o mesmo passo
    }
    undo_.push_back({lines_, cursor_, anchor_, state_});
    if (undo_.size() > kMaxUndo) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
    typing_ = kind == EditKind::Typing;
    if (kind != EditKind::Typing) {
        dedentLine_ = -1;
    }
}

void CodeDocument::changed() {
    state_ = nextState_++;
    ++revision_;
    preferredColumn_ = -1;
}

void CodeDocument::eraseRange(Range range) {
    if (range.end < range.begin) {
        std::swap(range.begin, range.end);
    }
    if (range.empty()) {
        return;
    }
    std::string& first = lines_[static_cast<std::size_t>(range.begin.line)];
    const std::string tail = line(range.end.line).substr(static_cast<std::size_t>(range.end.column));
    first.resize(static_cast<std::size_t>(range.begin.column));
    first += tail;
    lines_.erase(lines_.begin() + range.begin.line + 1, lines_.begin() + range.end.line + 1);
}

Position CodeDocument::insertAt(Position at, std::string_view text) {
    std::vector<std::string> pieces = splitLines(text);
    std::string& current = lines_[static_cast<std::size_t>(at.line)];
    const std::string tail = current.substr(static_cast<std::size_t>(at.column));
    current.resize(static_cast<std::size_t>(at.column));
    current += pieces.front();
    if (pieces.size() == 1) {
        const Position end{at.line, static_cast<int>(current.size())};
        current += tail;
        return end;
    }
    const Position end{at.line + static_cast<int>(pieces.size()) - 1, static_cast<int>(pieces.back().size())};
    pieces.back() += tail;
    lines_.insert(lines_.begin() + at.line + 1, std::make_move_iterator(pieces.begin() + 1),
                  std::make_move_iterator(pieces.end()));
    return end;
}

void CodeDocument::deleteSelection() {
    const Range range = selection();
    eraseRange(range);
    cursor_ = anchor_ = range.begin;
}

void CodeDocument::insert(std::string_view text) {
    beginEdit();
    deleteSelection();
    cursor_ = anchor_ = insertAt(cursor_, text);
    changed();
}

void CodeDocument::replace(Range range, std::string_view text) {
    beginEdit();
    range.begin = clamp(range.begin);
    range.end = clamp(range.end);
    eraseRange(range);
    cursor_ = anchor_ = insertAt(std::min(range.begin, range.end), text);
    changed();
}

void CodeDocument::type(std::string_view character) {
    if (character.empty()) {
        return;
    }
    // Um espaço ou pontuação depois de uma palavra fecha o passo: desfazer volta por palavras.
    const bool wordChar = isWordByte(character.front());
    if (typing_ && !wordChar && cursor_.column > 0 && isWordByte(line(cursor_.line)[static_cast<std::size_t>(cursor_.column - 1)])) {
        typing_ = false;
    }
    if (hasSelection()) {
        typing_ = false;
    }
    beginEdit(EditKind::Typing);
    deleteSelection();
    cursor_ = anchor_ = insertAt(cursor_, character);
    autoDedent();
    changed();
}

void CodeDocument::setLineIndent(int index, int spaces) {
    std::string& text = lines_[static_cast<std::size_t>(index)];
    const std::size_t first = std::min(text.find_first_not_of(" \t"), text.size());
    const int oldBytes = static_cast<int>(first);
    text = std::string(static_cast<std::size_t>(std::max(spaces, 0)), ' ') + text.substr(first);
    const int delta = std::max(spaces, 0) - oldBytes;
    if (cursor_.line == index) {
        cursor_.column = std::max(0, cursor_.column + delta);
    }
    if (anchor_.line == index) {
        anchor_.column = std::max(0, anchor_.column + delta);
    }
}

// Ao terminar de digitar "end", "else", "until"... sozinho na linha, volta um nível.
// Se a palavra continuar ("endereco"), o recuo volta.
void CodeDocument::autoDedent() {
    const int index = cursor_.line;
    const std::string& text = line(index);
    const std::string_view word = trimmed(text);
    const bool atEnd = cursor_.column == static_cast<int>(text.size());

    if (dedentLine_ == index && !(atEnd && isClosingWord(word))) {
        setLineIndent(index, indentation(text) + dedentAmount_);
        dedentLine_ = -1;
        return;
    }
    if (!atEnd || !isClosingWord(word) || dedentLine_ == index) {
        return;
    }
    int previous = index - 1;
    while (previous >= 0 && trimmed(line(previous)).empty()) {
        --previous;
    }
    if (previous < 0) {
        return;
    }
    const int previousIndent = indentation(line(previous));
    const int target = std::max(0, blockBalance(line(previous)) > 0 ? previousIndent : previousIndent - kTabSize);
    const int current = indentation(text);
    if (current > target) {
        setLineIndent(index, target);
        dedentLine_ = index;
        dedentAmount_ = current - target;
    }
}

void CodeDocument::newLine() {
    beginEdit();
    deleteSelection();
    const std::string& text = line(cursor_.line);
    const std::string before = text.substr(0, static_cast<std::size_t>(cursor_.column));
    int indent = indentation(text);
    if (trimmed(before).empty()) {
        indent = displayColumn(before, static_cast<int>(before.size())); // Enter no meio do recuo
    } else if (blockBalance(before) > 0) {
        indent += kTabSize;
    }
    // Remove os espaços que ficariam antes do cursor na linha nova.
    std::string& current = lines_[static_cast<std::size_t>(cursor_.line)];
    std::size_t rest = static_cast<std::size_t>(cursor_.column);
    while (rest < current.size() && (current[rest] == ' ' || current[rest] == '\t')) {
        ++rest;
    }
    std::string after = current.substr(rest);
    current.resize(static_cast<std::size_t>(cursor_.column));
    while (!trimmed(current).empty() && (current.back() == ' ' || current.back() == '\t')) {
        current.pop_back(); // sem espaços sobrando no fim da linha
    }
    const std::string_view afterWord = trimmed(after);
    // Entre "function()" e "end" na mesma linha: o "end" desce um nível abaixo.
    std::string newText = std::string(static_cast<std::size_t>(indent), ' ');
    lines_.insert(lines_.begin() + cursor_.line + 1, newText + after);
    cursor_ = anchor_ = {cursor_.line + 1, indent};
    if (!afterWord.empty() && isClosingWord(afterWord.substr(0, afterWord.find_first_of(" (\t"))) && indent >= kTabSize &&
        blockBalance(before) > 0) {
        // "function() | end" -> corpo recuado numa linha e "end" na seguinte, alinhado.
        std::string& moved = lines_[static_cast<std::size_t>(cursor_.line)];
        moved = std::string(static_cast<std::size_t>(indent - kTabSize), ' ') + after;
        lines_.insert(lines_.begin() + cursor_.line, std::string(static_cast<std::size_t>(indent), ' '));
    }
    changed();
}

void CodeDocument::backspace() {
    if (hasSelection()) {
        beginEdit();
        deleteSelection();
        changed();
        return;
    }
    if (cursor_ == Position{}) {
        return;
    }
    beginEdit();
    const std::string& text = line(cursor_.line);
    Position from = cursor_;
    if (cursor_.column == 0) {
        from = {cursor_.line - 1, static_cast<int>(line(cursor_.line - 1).size())};
    } else if (trimmed(text.substr(0, static_cast<std::size_t>(cursor_.column))).empty() &&
               text.find('\t') == std::string::npos) {
        // No recuo: apaga até a parada de tabulação anterior.
        const int column = cursor_.column;
        from.column = std::max(0, (column - 1) / kTabSize * kTabSize);
    } else {
        from.column = previousChar(text, cursor_.column);
    }
    eraseRange({from, cursor_});
    cursor_ = anchor_ = from;
    changed();
}

void CodeDocument::deleteForward() {
    if (hasSelection()) {
        beginEdit();
        deleteSelection();
        changed();
        return;
    }
    const std::string& text = line(cursor_.line);
    Position to = cursor_;
    if (cursor_.column < static_cast<int>(text.size())) {
        to.column = nextChar(text, cursor_.column);
    } else if (cursor_.line + 1 < lineCount()) {
        to = {cursor_.line + 1, 0};
    } else {
        return;
    }
    beginEdit();
    eraseRange({cursor_, to});
    changed();
}

void CodeDocument::deleteWordLeft() {
    if (hasSelection()) {
        backspace();
        return;
    }
    const Position end = cursor_;
    move(Move::WordLeft, false);
    const Position begin = cursor_;
    cursor_ = anchor_ = end;
    if (begin == end) {
        return;
    }
    beginEdit();
    eraseRange({begin, end});
    cursor_ = anchor_ = begin;
    changed();
}

void CodeDocument::deleteWordRight() {
    if (hasSelection()) {
        deleteForward();
        return;
    }
    const Position begin = cursor_;
    move(Move::WordRight, false);
    const Position end = cursor_;
    cursor_ = anchor_ = begin;
    if (begin == end) {
        return;
    }
    beginEdit();
    eraseRange({begin, end});
    changed();
}

std::pair<int, int> CodeDocument::selectedLines() const {
    const Range range = selection();
    int last = range.end.line;
    if (range.end.line > range.begin.line && range.end.column == 0) {
        --last; // seleção que termina no começo de uma linha não a inclui
    }
    return {range.begin.line, last};
}

void CodeDocument::indent() {
    const Range range = selection();
    if (!hasSelection() || range.begin.line == range.end.line) {
        // Insere espaços até a próxima parada.
        beginEdit();
        deleteSelection();
        const int column = displayColumn(line(cursor_.line), cursor_.column);
        const int spaces = kTabSize - column % kTabSize;
        cursor_ = anchor_ = insertAt(cursor_, std::string(static_cast<std::size_t>(spaces), ' '));
        changed();
        return;
    }
    beginEdit();
    const auto [first, last] = selectedLines();
    for (int i = first; i <= last; ++i) {
        if (!line(i).empty()) {
            const int current = indentation(line(i));
            setLineIndent(i, (current / kTabSize + 1) * kTabSize);
        }
    }
    changed();
}

void CodeDocument::unindent() {
    beginEdit();
    const auto [first, last] = selectedLines();
    bool any = false;
    for (int i = first; i <= last; ++i) {
        const int current = indentation(line(i));
        if (current > 0) {
            setLineIndent(i, (current - 1) / kTabSize * kTabSize);
            any = true;
        }
    }
    if (any) {
        changed();
    } else {
        undo_.pop_back();
    }
}

void CodeDocument::toggleComment() {
    beginEdit();
    const auto [first, last] = selectedLines();
    // Todas comentadas -> tira; senão, comenta todas no menor recuo (alinhado).
    bool allCommented = true;
    int minIndent = 1 << 30;
    for (int i = first; i <= last; ++i) {
        const std::string_view text = trimmed(line(i));
        if (text.empty()) {
            continue;
        }
        minIndent = std::min(minIndent, indentation(line(i)));
        if (!text.starts_with("--")) {
            allCommented = false;
        }
    }
    if (minIndent == (1 << 30)) {
        undo_.pop_back();
        return;
    }
    for (int i = first; i <= last; ++i) {
        std::string& text = lines_[static_cast<std::size_t>(i)];
        if (trimmed(text).empty()) {
            continue;
        }
        if (allCommented) {
            const std::size_t at = text.find("--");
            const std::size_t length = (at + 2 < text.size() && text[at + 2] == ' ') ? 3 : 2;
            text.erase(at, length);
            for (Position* p : {&cursor_, &anchor_}) {
                if (p->line == i && p->column > static_cast<int>(at)) {
                    p->column = std::max(static_cast<int>(at), p->column - static_cast<int>(length));
                }
            }
        } else {
            // minIndent é em colunas da tela (tab = kTabSize); a inserção é em bytes, e
            // nunca depois do recuo desta linha.
            const std::size_t leading = std::min(text.find_first_not_of(" \t"), text.size());
            const auto at = std::min(static_cast<std::size_t>(byteColumnAt(text, minIndent)), leading);
            text.insert(at, "-- ");
            for (Position* p : {&cursor_, &anchor_}) {
                if (p->line == i && p->column >= static_cast<int>(at)) {
                    p->column += 3;
                }
            }
        }
    }
    cursor_ = clamp(cursor_);
    anchor_ = clamp(anchor_);
    changed();
}

void CodeDocument::duplicateLines() {
    beginEdit();
    if (hasSelection() && selection().begin.line == selection().end.line) {
        // Duplica só o trecho selecionado, logo depois dele.
        const Range range = selection();
        const std::string piece = textIn(range);
        const Position end = insertAt(range.end, piece);
        anchor_ = range.end;
        cursor_ = end;
        changed();
        return;
    }
    const auto [first, last] = selectedLines();
    const int count = last - first + 1;
    std::vector<std::string> copy(lines_.begin() + first, lines_.begin() + last + 1);
    lines_.insert(lines_.begin() + last + 1, copy.begin(), copy.end());
    cursor_.line += count;
    anchor_.line += count;
    changed();
}

void CodeDocument::deleteLines() {
    beginEdit();
    const auto [first, last] = selectedLines();
    const int column = cursor_.column;
    lines_.erase(lines_.begin() + first, lines_.begin() + last + 1);
    if (lines_.empty()) {
        lines_.emplace_back();
    }
    cursor_ = anchor_ = clamp({std::min(first, lineCount() - 1), column});
    changed();
}

void CodeDocument::moveLines(int delta) {
    const auto [first, last] = selectedLines();
    if ((delta < 0 && first == 0) || (delta > 0 && last + 1 >= lineCount()) || delta == 0) {
        return;
    }
    beginEdit();
    if (delta < 0) {
        std::rotate(lines_.begin() + first - 1, lines_.begin() + first, lines_.begin() + last + 1);
    } else {
        std::rotate(lines_.begin() + first, lines_.begin() + last + 1, lines_.begin() + last + 2);
    }
    const int step = delta < 0 ? -1 : 1;
    // As pontas dentro do bloco andam com ele. A que termina no começo da linha seguinte
    // (fora do bloco) vai para logo depois do bloco já movido; se ele virou o fim do
    // texto, para no fim da última linha.
    for (Position* end : {&cursor_, &anchor_}) {
        if (end->line >= first && end->line <= last) {
            end->line += step;
        } else {
            end->line = last + step + 1;
            end->column = 0;
            if (end->line >= lineCount()) {
                *end = {lineCount() - 1, static_cast<int>(lines_.back().size())};
            }
        }
    }
    changed();
}

std::string CodeDocument::copy() const {
    if (hasSelection()) {
        return selectedText();
    }
    return line(cursor_.line) + "\n";
}

std::string CodeDocument::cut() {
    std::string text = copy();
    if (hasSelection()) {
        beginEdit();
        deleteSelection();
        changed();
    } else {
        deleteLines();
    }
    return text;
}

// ---------------------------------------------------------------------------
// Desfazer
// ---------------------------------------------------------------------------
void CodeDocument::undo() {
    if (undo_.empty()) {
        return;
    }
    redo_.push_back({lines_, cursor_, anchor_, state_});
    Snapshot& snapshot = undo_.back();
    lines_ = std::move(snapshot.lines);
    cursor_ = snapshot.cursor;
    anchor_ = snapshot.anchor;
    state_ = snapshot.state;
    undo_.pop_back();
    typing_ = false;
    dedentLine_ = -1;
    preferredColumn_ = -1;
    ++revision_;
}

void CodeDocument::redo() {
    if (redo_.empty()) {
        return;
    }
    undo_.push_back({lines_, cursor_, anchor_, state_});
    Snapshot& snapshot = redo_.back();
    lines_ = std::move(snapshot.lines);
    cursor_ = snapshot.cursor;
    anchor_ = snapshot.anchor;
    state_ = snapshot.state;
    redo_.pop_back();
    typing_ = false;
    dedentLine_ = -1;
    preferredColumn_ = -1;
    ++revision_;
}

// ---------------------------------------------------------------------------
// Busca
// ---------------------------------------------------------------------------
std::vector<std::pair<int, int>> CodeDocument::findInLine(std::string_view line, std::string_view query,
                                                          FindOptions options) {
    std::vector<std::pair<int, int>> out;
    if (query.empty() || query.find('\n') != std::string_view::npos) {
        return out;
    }
    std::size_t at = 0;
    while (at + query.size() <= line.size()) {
        if (matchesAt(line, at, query, options)) {
            out.emplace_back(static_cast<int>(at), static_cast<int>(at + query.size()));
            at += query.size();
        } else {
            ++at;
        }
    }
    return out;
}

std::optional<Range> CodeDocument::find(std::string_view query, Position from, bool forward, FindOptions options) const {
    if (query.empty() || query.find('\n') != std::string_view::npos) {
        return std::nullopt;
    }
    from = clamp(from);
    const int count = lineCount();
    for (int step = 0; step <= count; ++step) {
        const int index = forward ? (from.line + step) % count : ((from.line - step) % count + count) % count;
        const std::vector<std::pair<int, int>> hits = findInLine(line(index), query, options);
        if (forward) {
            for (const auto& [begin, end] : hits) {
                if (step == 0 && begin < from.column) {
                    continue;
                }
                if (step == count && begin >= from.column) {
                    break; // deu a volta inteira
                }
                return Range{{index, begin}, {index, end}};
            }
        } else {
            for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
                if (step == 0 && it->second > from.column) {
                    continue;
                }
                return Range{{index, it->first}, {index, it->second}};
            }
        }
    }
    return std::nullopt;
}

int CodeDocument::countMatches(std::string_view query, FindOptions options) const {
    int total = 0;
    for (const std::string& text : lines_) {
        total += static_cast<int>(findInLine(text, query, options).size());
    }
    return total;
}

int CodeDocument::replaceAll(std::string_view query, std::string_view replacement, FindOptions options) {
    if (countMatches(query, options) == 0 || replacement.find('\n') != std::string_view::npos) {
        return 0;
    }
    beginEdit();
    int total = 0;
    for (int i = 0; i < lineCount(); ++i) {
        std::string& text = lines_[static_cast<std::size_t>(i)];
        const auto hits = findInLine(text, query, options);
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
            text.replace(static_cast<std::size_t>(it->first), static_cast<std::size_t>(it->second - it->first), replacement);
        }
        total += static_cast<int>(hits.size());
    }
    cursor_ = clamp(cursor_);
    anchor_ = cursor_;
    changed();
    return total;
}

// ---------------------------------------------------------------------------
// Ajudas
// ---------------------------------------------------------------------------
int CodeDocument::displayColumn(std::string_view line, int byteColumn) {
    int column = 0;
    const int end = std::min(byteColumn, static_cast<int>(line.size()));
    for (int i = 0; i < end; ++i) {
        const char c = line[static_cast<std::size_t>(i)];
        if (c == '\t') {
            column += kTabSize - column % kTabSize;
        } else if (!isContinuation(c)) {
            ++column;
        }
    }
    return column;
}

int CodeDocument::byteColumnAt(std::string_view line, int displayColumn) {
    int column = 0;
    int i = 0;
    const int size = static_cast<int>(line.size());
    while (i < size) {
        const char c = line[static_cast<std::size_t>(i)];
        const int width = c == '\t' ? kTabSize - column % kTabSize : 1;
        if (displayColumn < column + (width + 1) / 2) {
            return i; // mais perto do começo deste caractere
        }
        column += width;
        i = nextChar(line, i);
        if (displayColumn < column) {
            return i;
        }
    }
    return size;
}

int CodeDocument::indentation(std::string_view line) {
    int column = 0;
    for (const char c : line) {
        if (c == ' ') {
            ++column;
        } else if (c == '\t') {
            column += kTabSize - column % kTabSize;
        } else {
            break;
        }
    }
    return column;
}

Range CodeDocument::wordBefore(Position position) const {
    position = clamp(position);
    const std::string& text = line(position.line);
    int begin = position.column;
    while (begin > 0 && isWordByte(text[static_cast<std::size_t>(begin - 1)])) {
        --begin;
    }
    return {{position.line, begin}, position};
}

Range CodeDocument::wordAt(Position position) const {
    position = clamp(position);
    const std::string& text = line(position.line);
    const int size = static_cast<int>(text.size());
    if (size == 0) {
        return {position, position};
    }
    int probe = std::min(position.column, size - 1);
    // Clique logo depois de uma palavra também a seleciona.
    if (!isWordByte(text[static_cast<std::size_t>(probe)]) && probe > 0 &&
        isWordByte(text[static_cast<std::size_t>(probe - 1)])) {
        --probe;
    }
    const CharClass kind = classify(text[static_cast<std::size_t>(probe)]);
    int begin = probe;
    int end = probe;
    while (begin > 0 && classify(text[static_cast<std::size_t>(begin - 1)]) == kind) {
        --begin;
    }
    while (end < size && classify(text[static_cast<std::size_t>(end)]) == kind) {
        ++end;
    }
    return {{position.line, begin}, {position.line, end}};
}

} // namespace izi::code
