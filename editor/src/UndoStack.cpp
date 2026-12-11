#include "UndoStack.h"

#include <utility>

namespace izi::editor {

namespace {
const std::string kEmpty;
}

void UndoStack::push(Entry entry, bool mergeable) {
    const auto now = Clock::now();
    const bool merge = mergeable && lastMergeable_ && !undo_.empty() && undo_.back().label == entry.label &&
                       now - lastPush_ < std::chrono::seconds(1);
    lastPush_ = now;
    lastMergeable_ = mergeable;
    redo_.clear();
    if (merge) {
        return; // mantém o estado mais antigo: desfazer volta ao início da sequência
    }
    undo_.push_back(std::move(entry));
    if (undo_.size() > limit_) {
        undo_.erase(undo_.begin());
    }
}

const std::string& UndoStack::undoLabel() const {
    return undo_.empty() ? kEmpty : undo_.back().label;
}

const std::string& UndoStack::redoLabel() const {
    return redo_.empty() ? kEmpty : redo_.back().label;
}

UndoStack::Entry UndoStack::undo(Entry current) {
    Entry entry = std::move(undo_.back());
    undo_.pop_back();
    current.label = entry.label;
    redo_.push_back(std::move(current));
    lastPush_ = {};
    return entry;
}

UndoStack::Entry UndoStack::redo(Entry current) {
    Entry entry = std::move(redo_.back());
    redo_.pop_back();
    current.label = entry.label;
    undo_.push_back(std::move(current));
    lastPush_ = {};
    return entry;
}

void UndoStack::clear() {
    undo_.clear();
    redo_.clear();
    lastPush_ = {};
}

} // namespace izi::editor
