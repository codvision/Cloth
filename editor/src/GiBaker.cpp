#include "GiBaker.h"

#include "Editor.h"

#include <izi/core/Log.h>
#include <izi/render/SceneRenderer.h>
#include <izi/scene/Components.h>
#include <izi/scene/Entity.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <span>

namespace izi::editor {

namespace {

constexpr std::size_t kBatch = 4;    // sondas por envio à GPU
constexpr double kBudgetMs = 45.0;   // tempo por quadro do editor

// Nome de arquivo a partir do nome da cena: "luz/<cena>.izgi".
std::string defaultDataPath(const Editor& editor) {
    std::string stem = editor.scenePath().empty() ? std::string("cena") : editor.scenePath().stem().string();
    for (char& c : stem) {
        if (c == ' ' || c == '/' || c == '\\' || c == ':') {
            c = '_';
        }
    }
    return "luz/" + stem + ".izgi";
}

} // namespace

void GiBaker::update(Editor& editor, SceneRenderer& renderer) {
    Editor::GiBakeStatus& status = editor.giBakeStatus();
    if (const UUID request = editor.consumeGiBakeRequest(); !request.isNull()) {
        start(editor, renderer, request);
    }
    if (!running_) {
        status = {};
        return;
    }
    if (editor.consumeGiBakeCancel()) {
        stop(editor, "Luz indireta: cálculo cancelado", false);
        return;
    }
    if (!editor.isEditing()) {
        stop(editor, "Luz indireta: cálculo cancelado (o jogo começou)", true);
        return;
    }
    Entity entity = editor.scene().findById(volume_);
    if (!entity.valid() || !entity.has<LightProbeVolumeComponent>()) {
        stop(editor, "Luz indireta: o volume foi apagado", true);
        return;
    }

    const auto begin = std::chrono::steady_clock::now();
    const probes::ProbeGrid* indirect = previous_.valid() ? &previous_ : nullptr;
    while (next_ < positions_.size()) {
        const std::size_t count = std::min(kBatch, positions_.size() - next_);
        std::string error;
        const bool ok = renderer.captureLightProbes(
            editor.scene(), std::span<const glm::vec3>(positions_.data() + next_, count),
            std::span<probes::ShL1>(grid_.probes.data() + next_, count), indirect, sunCenter_, sunRadius_, &error);
        if (!ok) {
            stop(editor, "Luz indireta: " + error, true);
            return;
        }
        next_ += count;
        const double elapsed =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        if (elapsed > kBudgetMs) {
            break;
        }
    }
    if (next_ >= positions_.size()) {
        if (bounce_ < bounces_) {
            previous_ = grid_; // a próxima rebatida enxerga esta
            ++bounce_;
            next_ = 0;
        } else {
            finish(editor);
            return;
        }
    }
    status.running = true;
    status.volume = volume_;
    status.bounce = bounce_;
    status.bounces = bounces_;
    const float total = static_cast<float>(positions_.size()) * static_cast<float>(bounces_);
    status.progress = (static_cast<float>(bounce_ - 1) * static_cast<float>(positions_.size()) +
                       static_cast<float>(next_)) / std::max(total, 1.0f);
}

void GiBaker::start(Editor& editor, SceneRenderer& renderer, UUID volume) {
    if (running_) {
        editor.notify("A luz indireta já está sendo calculada", true);
        return;
    }
    if (!renderer.lightProbesSupported()) {
        editor.notify("Esta GPU não consegue calcular a luz indireta (sem HDR RGBA16F)", true);
        return;
    }
    if (!editor.isEditing()) {
        editor.notify("Pare o jogo para calcular a luz indireta", true);
        return;
    }
    Entity entity = editor.scene().findById(volume);
    if (!entity.valid() || !entity.has<LightProbeVolumeComponent>()) {
        return;
    }
    const auto& c = entity.get<LightProbeVolumeComponent>();
    const glm::vec3 center = editor.scene().worldPosition(entity.handle());
    grid_ = probes::gridFor(center, c.size, c.spacing);
    grid_.probes.assign(grid_.count(), probes::ShL1{});
    previous_ = {};
    positions_.clear();
    positions_.reserve(grid_.count());
    for (std::size_t i = 0; i < grid_.count(); ++i) {
        positions_.push_back(grid_.position(i));
    }
    // O mapa de sombra do sol cobre o volume e uma margem (o que as sondas enxergam perto).
    const glm::vec3 extent = glm::vec3(grid_.counts - 1) * grid_.spacing;
    sunCenter_ = center;
    sunRadius_ = glm::length(extent) * 0.5f + 12.0f;
    next_ = 0;
    bounce_ = 1;
    bounces_ = std::clamp(c.bounces, 1, 4);
    volume_ = volume;
    data_ = c.data.empty() ? defaultDataPath(editor) : c.data;
    running_ = true;
    log::info("Luz indireta: {} sondas ({}x{}x{}), {} rebatida(s)", grid_.count(), grid_.counts.x, grid_.counts.y,
              grid_.counts.z, bounces_);
}

void GiBaker::finish(Editor& editor) {
    const std::filesystem::path path = editor.projectRoot() / std::filesystem::path(data_);
    std::string error;
    if (!probes::save(path, grid_, &error)) {
        stop(editor, "Luz indireta: " + error, true);
        return;
    }
    Entity entity = editor.scene().findById(volume_);
    if (entity.valid() && entity.has<LightProbeVolumeComponent>()) {
        auto& c = entity.get<LightProbeVolumeComponent>();
        if (c.data != data_) {
            editor.execute("Assar luz indireta", [&] { c.data = data_; });
        }
    }
    stop(editor, "Luz indireta pronta: " + data_, false);
}

void GiBaker::stop(Editor& editor, const std::string& message, bool error) {
    running_ = false;
    positions_.clear();
    previous_ = {};
    editor.giBakeStatus() = {};
    editor.notify(message, error);
}

} // namespace izi::editor
