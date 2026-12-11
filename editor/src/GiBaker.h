#pragma once

#include <izi/core/UUID.h>
#include <izi/render/LightProbes.h>

#include <glm/vec3.hpp>

#include <string>
#include <vector>

namespace izi {
class SceneRenderer;
}

namespace izi::editor {

class Editor;

// Assa a luz indireta de um volume de sondas aos poucos (algumas sondas por quadro), para
// o editor continuar respondendo. Cada rebatida captura todas as sondas usando a anterior;
// no fim grava o .izgi e aponta o componente para ele.
class GiBaker {
public:
    void update(Editor& editor, SceneRenderer& renderer);

private:
    void start(Editor& editor, SceneRenderer& renderer, UUID volume);
    void finish(Editor& editor);
    void stop(Editor& editor, const std::string& message, bool error);

    bool running_ = false;
    UUID volume_ = UUID::null();
    probes::ProbeGrid grid_;     // rebatida atual (sendo preenchida)
    probes::ProbeGrid previous_; // rebatida anterior (vazia na primeira)
    std::vector<glm::vec3> positions_;
    std::size_t next_ = 0;
    int bounce_ = 0;
    int bounces_ = 0;
    glm::vec3 sunCenter_{0.0f};
    float sunRadius_ = 1.0f;
    std::string data_; // arquivo de saída (relativo ao projeto)
};

} // namespace izi::editor
