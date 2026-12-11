#pragma once

#include <izi/core/UUID.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

namespace izi::editor {

// Desfazer/refazer por instantâneos da cena (a cena inteira serializada).
// Simples e à prova de erro: qualquer alteração, de qualquer componente, é desfeita
// sem precisar escrever um comando específico para ela.
class UndoStack {
public:
    struct Entry {
        std::string label;
        std::string state; // cena serializada ANTES da alteração
        UUID selection = UUID::null();
    };

    explicit UndoStack(std::size_t limit = 200) : limit_(limit) {}

    // Com `mergeable`, edições seguidas com o mesmo nome em menos de 1 s viram uma só
    // (arrastar um valor, mexer num seletor de cor...). Ações avulsas (duplicar, colar)
    // nunca se fundem: cada Ctrl+Z desfaz uma.
    void push(Entry entry, bool mergeable = false);

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    const std::string& undoLabel() const;
    const std::string& redoLabel() const;

    Entry undo(Entry current); // devolve o estado a restaurar; guarda `current` para refazer
    Entry redo(Entry current);
    void clear();
    // Altera todos os estados guardados (ex.: um arquivo do projeto foi renomeado e as
    // cenas antigas precisam apontar para o nome novo).
    template <class F>
    void forEachState(F&& fn) {
        for (Entry& entry : undo_) {
            fn(entry.state);
        }
        for (Entry& entry : redo_) {
            fn(entry.state);
        }
    }

private:
    using Clock = std::chrono::steady_clock;

    std::vector<Entry> undo_;
    std::vector<Entry> redo_;
    std::size_t limit_;
    Clock::time_point lastPush_{};
    bool lastMergeable_ = false;
};

} // namespace izi::editor
