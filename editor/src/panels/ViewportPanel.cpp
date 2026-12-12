#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/asset/ModelLoader.h>
#include <izi/asset/Project.h>
#include <izi/asset/ProjectFiles.h>
#include <izi/audio/AudioClip.h>
#include <izi/core/Text.h>
#include <izi/geometry/Spline.h>
#include <izi/render/AssetManager.h>
#include <izi/render/RenderDevice.h>
#include <izi/render/LightProbes.h>
#include <izi/render/SceneRenderer.h>
#include <izi/scene/SceneSerializer.h>

#include <ImGuizmo.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <cstdio>
#include <limits>
#include <optional>

namespace izi::editor {

namespace {

// Interseção raio x caixa unitária [-0.5, 0.5]³ no espaço local (método das placas).
std::optional<float> intersectBox(const glm::vec3& origin, const glm::vec3& direction,
                                  const Aabb& box) {
    float tMin = 0.0f;
    float tMax = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-8f) {
            if (origin[axis] < box.min[axis] || origin[axis] > box.max[axis]) {
                return std::nullopt;
            }
            continue;
        }
        float t1 = (box.min[axis] - origin[axis]) / direction[axis];
        float t2 = (box.max[axis] - origin[axis]) / direction[axis];
        if (t1 > t2) {
            std::swap(t1, t2);
        }
        tMin = std::max(tMin, t1);
        tMax = std::min(tMax, t2);
        if (tMin > tMax) {
            return std::nullopt;
        }
    }
    return tMin;
}

} // namespace

ViewportPanel::ViewportPanel(RenderDevice& device, SceneRenderer& renderer)
    : renderer_(renderer), target_(device, RenderTarget::Kind::Offscreen) {
    target_.resize(desiredSize_);
}

void ViewportPanel::prepare() {
    target_.resize(desiredSize_);
}

void ViewportPanel::render(SDL_GPUCommandBuffer* commandBuffer, Editor& editor) {
    std::optional<CameraData> camera;
    if (editor.mode() != Mode::Edit && editor.tools().gameCameraInPlay) {
        camera = editor.scene().activeCamera();
    }
    renderer_.render(commandBuffer, target_, editor.scene(), camera.value_or(camera_.data()));
}

void ViewportPanel::draw(Editor& editor) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    const bool visible = ImGui::Begin(window::kViewport, nullptr,
                                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (focusWindow_) {
        ImGui::SetWindowFocus();
        focusWindow_ = false;
    }
    if (!visible) {
        focused_ = false;
        ImGui::End();
        return;
    }
    focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 size{std::max(avail.x, 1.0f), std::max(avail.y, 1.0f)};
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    desiredSize_ = {static_cast<unsigned>(size.x * scale.x), static_cast<unsigned>(size.y * scale.y)};

    // A imagem da cena. Não usamos um botão invisível: o ImGuizmo só ativa quando
    // nenhum item do ImGui está sob o mouse.
    ImGui::Image(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(target_.color()))), size);

    const ImVec2 mouse = ImGui::GetMousePos();
    if (editor.isEditing() && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
            dropAsset(editor, static_cast<const char*>(payload->Data), mouse, origin, size);
        }
        // Cena arrastada do painel Assets: abre (pergunta antes se houver alterações).
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kFilePayload)) {
            const std::string path(static_cast<const char*>(payload->Data));
            if (path.ends_with(SceneSerializer::kFileExtension)) {
                editor.openScenePath(editor.projectRoot() / text::toPath(path));
            } else {
                editor.notify("Esse tipo de arquivo não vai para a cena; solte numa pasta para mover");
            }
        }
        ImGui::EndDragDropTarget();
    }
    // Modelos e sons arrastados do Explorer: copiados para o projeto e criados onde caíram.
    if (editor.isEditing()) {
        for (const Editor::Drop& drop : editor.takeDropsInside(origin.x, origin.y, origin.x + size.x, origin.y + size.y)) {
            const std::filesystem::path folder =
                editor.projectRoot() / text::toPath(project::defaultFolderFor(drop.path));
            for (const std::filesystem::path& imported : editor.importFiles({drop.path}, folder)) {
                const std::string relative = project::relativeAssetPath(editor.projectRoot(), imported);
                if (isModelFile(imported) || isAudioFile(imported) ||
                    relative.ends_with(SceneSerializer::kPrefabExtension)) {
                    dropAsset(editor, relative, {drop.x, drop.y}, origin, size);
                }
            }
        }
    }
    const bool overImage = ImGui::IsMouseHoveringRect(origin, origin + size);
    const bool hovered = overImage && ImGui::IsWindowHovered();

    const bool gameView = editor.mode() != Mode::Edit && editor.tools().gameCameraInPlay &&
                          editor.scene().activeCamera().has_value();
    if (!gameView) {
        // Teclado só editando: jogando, WASD é do personagem.
        std::optional<glm::vec3> pivot;
        if (const Aabb box = selectionBounds(editor); !box.empty()) {
            pivot = box.center();
        }
        handleCameraInput(origin, size, hovered, editor.mode() == Mode::Edit, pivot);
    }
    camera_.update(ImGui::GetIO().DeltaTime);

    // Cena nova ou aberta: enquadra onde a câmera do jogo começa.
    if (framedGeneration_ != editor.sceneGeneration()) {
        framedGeneration_ = editor.sceneGeneration();
        if (const auto start = editor.scene().activeCamera()) {
            // Alvo à frente da câmera do jogo, onde a ação começa.
            const glm::vec3 forward = -glm::vec3(glm::inverse(start->view)[2]);
            camera_.resetToSideView(start->position + forward * 8.0f, false);
        } else {
            camera_.resetToSideView({0.0f, 0.0f, 2.0f}, false);
        }
    }
    if (editor.consumeFocusRequest()) {
        focusOnSelection(editor);
    }

    bool gizmoBusy = false;
    if (editor.mode() == Mode::Edit && !gameView) {
        const bool pointBusy = hovered && editCameraPoints(editor, origin, size);
        ImGuizmo::Enable(!pointBusy); // sobre um ponto do trilho, o clique é dele
        gizmoBusy = drawGizmo(editor, origin, size) || pointBusy;
        ImGuizmo::Enable(true);
    } else {
        gizmoWasUsing_ = false;
        draggingPoint_ = -1;
    }

    if (!gameView) {
        if (editor.tools().showGrid) {
            drawGrid(editor, origin, size);
        }
        drawSceneIcons(editor, origin, size);
    } else {
        iconHits_.clear();
    }
    drawOverlay(editor, origin, size);

    // Clique esquerdo seleciona (se não estiver no gizmo nem nos botões sobrepostos).
    if (hovered && editor.mode() == Mode::Edit && !gameView && !gizmoBusy &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) {
        pick(editor, mouse, origin, size);
    }

    // Atalhos do viewport (só editando e com o mouse sobre ele).
    if (hovered && editor.mode() == Mode::Edit && !ImGui::GetIO().WantTextInput) {
        ToolSettings& tools = editor.tools();
        // Ferramentas em 1-4: WASD, Q e E andam com a vista.
        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) tools.gizmo = GizmoTool::Select;
        if (ImGui::IsKeyPressed(ImGuiKey_2, false)) tools.gizmo = GizmoTool::Translate;
        if (ImGui::IsKeyPressed(ImGuiKey_3, false)) tools.gizmo = GizmoTool::Rotate;
        if (ImGui::IsKeyPressed(ImGuiKey_4, false)) tools.gizmo = GizmoTool::Scale;
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) focusOnSelection(editor);
    }

    // Moldura laranja deixa claro que o jogo está rodando.
    if (editor.mode() != Mode::Edit) {
        ImGui::GetWindowDrawList()->AddRect(origin, origin + size, ui::color(theme::kAccent), 0.0f, 0, 3.0f);
    }

    // Novas entidades nascem no centro da vista, no chão (z = 0).
    editor.setSpawnPoint(camera_.target());
    ImGui::End();
}

void ViewportPanel::handleCameraInput(const ImVec2& /*origin*/, const ImVec2& size, bool hovered,
                                     bool keyboard, const std::optional<glm::vec3>& pivot) {
    const ImGuiIO& io = ImGui::GetIO();

    // ---- Voo pelo teclado: WASD anda, Q/E descem e sobem, Shift corre. Vale com o mouse
    // sobre a cena (ou girando a vista), fora de campos de texto e sem Ctrl (Ctrl+S, Ctrl+D).
    glm::vec3 move{0.0f};
    const bool keys = keyboard && (hovered || drag_ != Drag::None) && !io.WantTextInput && !io.KeyCtrl &&
                      !io.KeyAlt && !ImGui::IsAnyItemActive();
    if (keys) {
        auto axis = [](ImGuiKey positive, ImGuiKey negative) {
            return (ImGui::IsKeyDown(positive) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(negative) ? 1.0f : 0.0f);
        };
        move.x = axis(ImGuiKey_D, ImGuiKey_A) + axis(ImGuiKey_RightArrow, ImGuiKey_LeftArrow);
        move.y = axis(ImGuiKey_W, ImGuiKey_S) + axis(ImGuiKey_UpArrow, ImGuiKey_DownArrow);
        move.z = axis(ImGuiKey_E, ImGuiKey_Q);
    }
    const bool moving = move != glm::vec3(0.0f);
    camera_.fly(move, io.KeyShift, io.DeltaTime);

    if (hovered && drag_ == Drag::None) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            drag_ = io.KeyShift ? Drag::Pan : (moving ? Drag::Look : Drag::Orbit);
            orbitPivot_ = pivot; // com algo selecionado, gira em volta dele
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            drag_ = Drag::Pan;
        }
        if (io.MouseWheel != 0.0f) {
            camera_.zoom(io.MouseWheel);
        }
    } else if (drag_ == Drag::Orbit || drag_ == Drag::Look) {
        // Com o botão direito apertado, a roda muda a velocidade do voo (como no Unity).
        if (io.MouseWheel != 0.0f) {
            camera_.scaleFlySpeed(io.MouseWheel);
            speedHintTime_ = 1.5f;
        }
    }
    speedHintTime_ = std::max(speedHintTime_ - io.DeltaTime, 0.0f);

    const glm::vec2 delta{io.MouseDelta.x, io.MouseDelta.y};
    if (drag_ == Drag::Orbit && moving) {
        drag_ = Drag::Look; // começou a andar segurando o botão direito: olha em volta, como num jogo
    }
    if (drag_ == Drag::Orbit || drag_ == Drag::Look) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            drag_ = Drag::None;
        } else if (drag_ == Drag::Look) {
            camera_.look(delta);
        } else if (orbitPivot_) {
            camera_.orbitAround(delta, *orbitPivot_);
        } else {
            camera_.orbit(delta);
        }
    } else if (drag_ == Drag::Pan) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            drag_ = Drag::None;
        } else {
            camera_.pan(delta, size.y);
        }
    }
}

bool ViewportPanel::drawGizmo(Editor& editor, const ImVec2& origin, const ImVec2& size) {
    Entity entity = editor.selected();
    const ToolSettings& tools = editor.tools();
    if (!entity || tools.gizmo == GizmoTool::Select) {
        gizmoWasUsing_ = false;
        return false;
    }

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);

    ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
    float snap = tools.snapMove;
    const char* undoLabel = "Mover";
    switch (tools.gizmo) {
    case GizmoTool::Translate:
        break;
    case GizmoTool::Rotate:
        operation = ImGuizmo::ROTATE;
        snap = tools.snapRotate;
        undoLabel = "Girar";
        break;
    case GizmoTool::Scale:
        operation = ImGuizmo::SCALE;
        snap = tools.snapScale;
        undoLabel = "Escalar";
        break;
    case GizmoTool::Select:
        break;
    }

    // O gizmo trabalha no espaço do mundo; com pai, o resultado volta para o espaço local.
    Scene& scene = editor.scene();
    auto& transform = entity.get<TransformComponent>();
    const entt::entity parent = scene.parentOf(entity.handle());
    const glm::mat4 parentWorld = parent == entt::null ? glm::mat4(1.0f) : scene.worldMatrix(parent);
    glm::mat4 matrix = parentWorld * transform.matrix();
    const glm::mat4 view = camera_.view();
    const glm::mat4 projection = camera_.gizmoProjection(size.x / size.y);
    const bool snapping = tools.snap || ImGui::GetIO().KeyCtrl;
    const float snapValues[3] = {snap, snap, snap};

    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation,
                         tools.gizmo == GizmoTool::Scale ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                         glm::value_ptr(matrix), nullptr, snapping ? snapValues : nullptr);

    const bool using_ = ImGuizmo::IsUsing();
    if (using_ && !gizmoWasUsing_) {
        editor.beginContinuousEdit();
    }
    if (using_) {
        TransformComponent local;
        local.setFromMatrix(glm::inverse(parentWorld) * matrix);
        // Só grava o que a ferramenta altera: evita acumular erro de arredondamento.
        if (tools.gizmo == GizmoTool::Translate) {
            transform.position = local.position;
        } else if (tools.gizmo == GizmoTool::Rotate) {
            transform.rotation = local.rotation;
        } else {
            transform.scale = local.scale;
        }
        editor.markDirty();
    }
    if (!using_ && gizmoWasUsing_) {
        editor.endContinuousEdit(undoLabel);
    }
    gizmoWasUsing_ = using_;
    return using_ || ImGuizmo::IsOver();
}

bool ViewportPanel::editCameraPoints(Editor& editor, const ImVec2& origin, const ImVec2& size) {
    Entity entity = editor.selected();
    auto* zone = entity ? entity.tryGet<CameraZoneComponent>() : nullptr;
    if (!zone || zone->mode == CameraMode::Follow) {
        if (draggingPoint_ != -1) {
            draggingPoint_ = -1;
            editor.endContinuousEdit("Mover ponto da câmera");
        }
        return false;
    }
    // Mesma matriz sem escala que o jogo usa para a zona.
    glm::mat4 world = editor.scene().worldMatrix(entity.handle());
    for (int i = 0; i < 3; ++i) {
        const float length = glm::length(glm::vec3(world[i]));
        world[i] = length > 1e-6f ? world[i] / length : world[i];
    }
    const glm::mat4 viewProjection = camera_.gizmoProjection(size.x / size.y) * camera_.view();
    const auto toScreen = [&](const glm::vec3& p) -> std::optional<ImVec2> {
        const glm::vec4 clip = viewProjection * glm::vec4(p, 1.0f);
        if (clip.w <= 0.05f) {
            return std::nullopt;
        }
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        return ImVec2{origin.x + (ndc.x * 0.5f + 0.5f) * size.x, origin.y + (0.5f - ndc.y * 0.5f) * size.y};
    };
    const auto pointRef = [&](int index) -> glm::vec3& {
        return index == -2 ? zone->fixedPosition : zone->railPoints[static_cast<std::size_t>(index)];
    };
    std::vector<int> indices;
    if (zone->mode == CameraMode::Fixed) {
        indices.push_back(-2);
    } else {
        for (std::size_t i = 0; i < zone->railPoints.size(); ++i) {
            indices.push_back(static_cast<int>(i));
        }
    }
    const ImVec2 mouse = ImGui::GetMousePos();
    const float radius = ImGui::GetFontSize() * 0.55f;
    int hoveredPoint = -1;
    float best = radius * radius;
    for (const int index : indices) {
        if (const auto p = toScreen(glm::vec3(world * glm::vec4(pointRef(index), 1.0f)))) {
            const float d = (p->x - mouse.x) * (p->x - mouse.x) + (p->y - mouse.y) * (p->y - mouse.y);
            if (d <= best) {
                best = d;
                hoveredPoint = index;
            }
        }
    }

    if (draggingPoint_ == -1 && hoveredPoint != -1 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        draggingPoint_ = hoveredPoint;
        dragPlanePoint_ = glm::vec3(world * glm::vec4(pointRef(hoveredPoint), 1.0f));
        // Plano de frente para a vista; com Shift, só na horizontal (altura travada).
        dragPlaneNormal_ = ImGui::GetIO().KeyShift ? glm::vec3(0.0f, 0.0f, 1.0f)
                                                   : -glm::vec3(glm::inverse(camera_.view())[2]);
        editor.beginContinuousEdit();
    }
    if (draggingPoint_ != -1) {
        const bool valid = draggingPoint_ == -2 || draggingPoint_ < static_cast<int>(zone->railPoints.size());
        if (!valid || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            draggingPoint_ = -1;
            editor.endContinuousEdit("Mover ponto da câmera");
            return hoveredPoint != -1;
        }
        const Ray ray = mouseRay(mouse, origin, size);
        const float facing = glm::dot(ray.direction, dragPlaneNormal_);
        if (std::abs(facing) > 1e-4f) {
            const float t = glm::dot(dragPlanePoint_ - ray.origin, dragPlaneNormal_) / facing;
            if (t > 0.0f) {
                glm::vec3 local = glm::vec3(glm::inverse(world) * glm::vec4(ray.origin + ray.direction * t, 1.0f));
                if (editor.tools().snap || ImGui::GetIO().KeyCtrl) {
                    const float step = std::max(editor.tools().snapMove, 0.01f);
                    local = glm::round(local / step) * step;
                }
                pointRef(draggingPoint_) = local;
                editor.markDirty();
            }
        }
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        return true;
    }
    if (hoveredPoint != -1) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip(zone->mode == CameraMode::Fixed ? "Arraste para mover a câmera (Shift: só na horizontal)"
                                                          : "Arraste o ponto %d do trilho (Shift: só na horizontal)",
                          hoveredPoint + 1);
    }
    return hoveredPoint != -1;
}

ViewportPanel::Ray ViewportPanel::mouseRay(const ImVec2& mouse, const ImVec2& origin,
                                           const ImVec2& size) const {
    const glm::vec2 ndc{(mouse.x - origin.x) / size.x * 2.0f - 1.0f,
                        1.0f - (mouse.y - origin.y) / size.y * 2.0f};
    const glm::mat4 inverse = glm::inverse(camera_.gizmoProjection(size.x / size.y) * camera_.view());
    glm::vec4 nearPoint = inverse * glm::vec4(ndc, -1.0f, 1.0f);
    glm::vec4 farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;
    return {glm::vec3(nearPoint), glm::normalize(glm::vec3(farPoint - nearPoint))};
}

Aabb ViewportPanel::localBounds(Editor& editor, const std::string& mesh) const {
    if (const GpuModel* model = editor.assets().model(mesh)) {
        return model->bounds;
    }
    return {glm::vec3(-0.5f), glm::vec3(0.5f)};
}

void ViewportPanel::dropAsset(Editor& editor, const std::string& path, const ImVec2& mouse,
                              const ImVec2& origin, const ImVec2& size) {
    const Ray ray = mouseRay(mouse, origin, size);
    glm::vec3 point = editor.spawnPoint();
    if (std::abs(ray.direction.z) > 1e-4f) {
        const float t = -ray.origin.z / ray.direction.z; // chão (z = 0)
        if (t > 0.0f) {
            point = ray.origin + ray.direction * t;
        }
    }
    if (isAudioFile(path)) {
        editor.createSoundEntity(path, point);
        return;
    }
    if (path.ends_with(".lua")) {
        // Script: vai para o objeto sob o mouse.
        editor.clearSelection();
        pick(editor, mouse, origin, size);
        if (Entity target = editor.selected()) {
            editor.attachScript(target, path);
        } else {
            editor.notify("Solte o script sobre um objeto");
        }
        return;
    }
    if (path.ends_with(SceneSerializer::kPrefabExtension)) {
        // O prefab mantém a altura em que foi salvo; o ponto é onde o raio do mouse cruza
        // essa altura (assim uma lâmpada no alto pousa sob o cursor).
        const glm::vec3 fallback = point;
        editor.instantiatePrefab(path, [ray, fallback](const glm::vec3& saved) {
            if (std::abs(ray.direction.z) > 1e-4f) {
                const float t = (saved.z - ray.origin.z) / ray.direction.z;
                if (t > 0.0f) {
                    const glm::vec3 hit = ray.origin + ray.direction * t;
                    return glm::vec3(hit.x, hit.y, saved.z);
                }
            }
            return glm::vec3(fallback.x, fallback.y, saved.z);
        });
        return;
    }
    // Apoia a base do modelo no ponto solto.
    point.z -= localBounds(editor, path).min.z;
    editor.createModelEntity(path, point);
}

void ViewportPanel::pick(Editor& editor, const ImVec2& mouse, const ImVec2& origin, const ImVec2& size) {
    // Ícones (luzes, câmeras, grupos) têm prioridade: são pequenos e ficam por cima.
    const float iconRadius = ImGui::GetFontSize() * 0.75f;
    for (auto it = iconHits_.rbegin(); it != iconHits_.rend(); ++it) {
        const ImVec2 d = mouse - it->center;
        if (d.x * d.x + d.y * d.y <= iconRadius * iconRadius) {
            editor.select(editor.scene().wrap(it->handle));
            return;
        }
    }
    const Ray ray = mouseRay(mouse, origin, size);
    const glm::vec3 rayOrigin = ray.origin;
    const glm::vec3 rayDirection = ray.direction;

    Scene& scene = editor.scene();
    Entity best;
    float bestDistance = std::numeric_limits<float>::max();
    for (auto [handle, renderer] : scene.registry().view<MeshRendererComponent>().each()) {
        if (!renderer.visible) {
            continue; // invisível: selecione pela hierarquia
        }
        const glm::mat4 model = scene.worldMatrix(handle);
        const glm::mat4 toLocal = glm::inverse(model);
        const glm::vec3 localOrigin{toLocal * glm::vec4(rayOrigin, 1.0f)};
        const glm::vec3 localDirection{toLocal * glm::vec4(rayDirection, 0.0f)};
        const auto t = intersectBox(localOrigin, localDirection, localBounds(editor, renderer.mesh));
        if (!t) {
            continue;
        }
        const glm::vec3 hit{model * glm::vec4(localOrigin + localDirection * *t, 1.0f)};
        const float distance = glm::length(hit - rayOrigin);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = scene.wrap(handle);
        }
    }
    editor.select(best); // clicar no vazio desmarca
}

Aabb ViewportPanel::selectionBounds(Editor& editor) const {
    Entity entity = editor.selected();
    if (!entity) {
        return {};
    }
    Aabb box{glm::vec3(-0.5f), glm::vec3(0.5f)};
    if (const auto* renderer = entity.tryGet<MeshRendererComponent>()) {
        box = localBounds(editor, renderer->mesh);
    }
    return box.transformed(editor.scene().worldMatrix(entity.handle()));
}

void ViewportPanel::focusOnSelection(Editor& editor) {
    const Aabb world = selectionBounds(editor);
    if (world.empty()) {
        camera_.resetToSideView();
        return;
    }
    camera_.focus(world.center(), std::max(glm::length(world.extents()), 0.5f));
}

void ViewportPanel::drawGrid(Editor& editor, const ImVec2& origin, const ImVec2& size) {
    (void)editor;
    constexpr float planeZ = 0.0f; // a grade é o chão (XY, Z para cima)
    const glm::mat4 viewProjection = camera_.gizmoProjection(size.x / size.y) * camera_.view();

    // Área do chão vista pela câmera: onde os raios dos cantos (e do centro) o cruzam.
    glm::vec2 lo{std::numeric_limits<float>::max()};
    glm::vec2 hi{std::numeric_limits<float>::lowest()};
    int hits = 0;
    for (const ImVec2 corner : {ImVec2{0, 0}, ImVec2{1, 0}, ImVec2{0, 1}, ImVec2{1, 1}, ImVec2{0.5f, 0.5f}}) {
        const Ray ray = mouseRay(origin + ImVec2(corner.x * size.x, corner.y * size.y), origin, size);
        if (std::abs(ray.direction.z) < 1e-4f) {
            continue;
        }
        const float t = (planeZ - ray.origin.z) / ray.direction.z;
        if (t <= 0.0f) {
            continue;
        }
        const glm::vec2 p = glm::vec2(ray.origin + ray.direction * std::min(t, 300.0f));
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
        ++hits;
    }
    if (hits < 2) {
        return; // olhando para longe do chão
    }
    lo = glm::floor(glm::max(lo, glm::vec2(-500.0f))) - 1.0f;
    hi = glm::ceil(glm::min(hi, glm::vec2(500.0f))) + 1.0f;

    const auto project = [&](float x, float y) -> std::optional<ImVec2> {
        const glm::vec4 clip = viewProjection * glm::vec4(x, y, planeZ, 1.0f);
        if (clip.w <= 0.05f) {
            return std::nullopt;
        }
        return ImVec2{origin.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x,
                      origin.y + (0.5f - clip.y / clip.w * 0.5f) * size.y};
    };
    // Linhas finas só quando cabem (pelo menos ~8 px entre elas no centro da vista).
    const glm::vec2 mid = (lo + hi) * 0.5f;
    const auto a = project(mid.x, mid.y);
    const auto b = project(mid.x + 1.0f, mid.y);
    const float pixelsPerMeter = (a && b) ? std::abs(b->x - a->x) : 0.0f;
    const int step = pixelsPerMeter >= 8.0f ? 1 : (pixelsPerMeter * 5.0f >= 8.0f ? 5 : 25);
    if ((hi.x - lo.x) / static_cast<float>(step) > 400.0f || (hi.y - lo.y) / static_cast<float>(step) > 400.0f) {
        return;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(origin, origin + size, true);
    // Linhas escuras: a cena costuma ser clara (céu, névoa); os eixos ficam coloridos.
    const ImU32 minor = ui::color({0.06f, 0.08f, 0.12f, 0.13f});
    const ImU32 major = ui::color({0.06f, 0.08f, 0.12f, 0.28f});
    const ImU32 axisX = ui::color({0.95f, 0.30f, 0.26f, 0.7f}); // linha y = 0
    const ImU32 axisY = ui::color({0.35f, 0.80f, 0.30f, 0.7f}); // linha x = 0
    const auto line = [&](float x0, float y0, float x1, float y1, ImU32 color, float width) {
        const auto p0 = project(x0, y0);
        const auto p1 = project(x1, y1);
        if (p0 && p1) {
            dl->AddLine(*p0, *p1, color, width);
        }
    };
    const int x0 = static_cast<int>(lo.x) / step * step;
    const int y0 = static_cast<int>(lo.y) / step * step;
    for (int x = x0; static_cast<float>(x) <= hi.x; x += step) {
        const bool isMajor = x % (step * 5) == 0;
        line(static_cast<float>(x), lo.y, static_cast<float>(x), hi.y,
             x == 0 ? axisY : (isMajor ? major : minor), x == 0 ? 1.5f : 1.0f);
    }
    for (int y = y0; static_cast<float>(y) <= hi.y; y += step) {
        const bool isMajor = y % (step * 5) == 0;
        line(lo.x, static_cast<float>(y), hi.x, static_cast<float>(y),
             y == 0 ? axisX : (isMajor ? major : minor), y == 0 ? 1.5f : 1.0f);
    }
    dl->PopClipRect();
}

void ViewportPanel::drawSceneIcons(Editor& editor, const ImVec2& origin, const ImVec2& size) {
    iconHits_.clear();
    Scene& scene = editor.scene();
    const glm::mat4 viewProjection = camera_.gizmoProjection(size.x / size.y) * camera_.view();
    // `onlyVisible`: descarta pontos fora da vista (ícones); linhas podem sair da tela.
    const auto toScreen = [&](const glm::vec3& world, bool onlyVisible = true) -> std::optional<ImVec2> {
        const glm::vec4 clip = viewProjection * glm::vec4(world, 1.0f);
        if (clip.w <= 0.05f) {
            return std::nullopt; // atrás da câmera
        }
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        if (onlyVisible && (std::abs(ndc.x) > 1.2f || std::abs(ndc.y) > 1.2f)) {
            return std::nullopt;
        }
        return ImVec2{origin.x + (ndc.x * 0.5f + 0.5f) * size.x,
                      origin.y + (0.5f - ndc.y * 0.5f) * size.y};
    };

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(origin, origin + size, true);
    const float s = ImGui::GetFontSize();
    const Entity selected = editor.selected();

    // Alcances da seleção: círculos no chão (XY) em volta da entidade.
    const auto drawRange = [&](const glm::vec3& center, float radius, ImU32 color, bool dashed) {
        constexpr int kSegments = 64;
        ImVec2 points[kSegments];
        for (int i = 0; i < kSegments; ++i) {
            const float a = static_cast<float>(i) / kSegments * glm::two_pi<float>();
            const auto p = toScreen(center + glm::vec3(std::cos(a), std::sin(a), 0.0f) * radius, false);
            if (!p) {
                return;
            }
            points[i] = *p;
        }
        if (!dashed) {
            dl->AddPolyline(points, kSegments, color, ImDrawFlags_Closed, 1.5f);
            return;
        }
        for (int i = 0; i < kSegments; i += 2) {
            dl->AddLine(points[i], points[(i + 1) % kSegments], color, 1.5f);
        }
    };
    // Linhas 3D (arames de colisores, zonas e cones).
    const auto line3 = [&](const glm::vec3& a, const glm::vec3& b, ImU32 color, float width) {
        const auto p0 = toScreen(a, false);
        const auto p1 = toScreen(b, false);
        if (p0 && p1) {
            dl->AddLine(*p0, *p1, color, width);
        }
    };
    const auto circle3 = [&](const glm::vec3& center, const glm::vec3& u, const glm::vec3& v, float radius,
                             ImU32 color, float width, float from = 0.0f, float to = glm::two_pi<float>()) {
        constexpr int kSegments = 32;
        glm::vec3 previous = center + (u * std::cos(from) + v * std::sin(from)) * radius;
        for (int i = 1; i <= kSegments; ++i) {
            const float a = from + (to - from) * static_cast<float>(i) / kSegments;
            const glm::vec3 next = center + (u * std::cos(a) + v * std::sin(a)) * radius;
            line3(previous, next, color, width);
            previous = next;
        }
    };
    // Caixa orientada: `axes` já com o tamanho (meias-arestas).
    const auto box3 = [&](const glm::vec3& center, const glm::vec3 axes[3], ImU32 color, float width) {
        for (int i = 0; i < 3; ++i) {
            const glm::vec3& a = axes[i];
            const glm::vec3& b = axes[(i + 1) % 3];
            const glm::vec3& c = axes[(i + 2) % 3];
            for (const float sb : {-1.0f, 1.0f}) {
                for (const float sc : {-1.0f, 1.0f}) {
                    line3(center - a + b * sb + c * sc, center + a + b * sb + c * sc, color, width);
                }
            }
        }
    };
    // Colisores 3D: arame com a pose e a escala da entidade.
    const auto drawCollider = [&](Entity entity, bool isSelected) {
        const auto* box = entity.tryGet<BoxColliderComponent>();
        const auto* sphere = entity.tryGet<SphereColliderComponent>();
        const auto* capsule = entity.tryGet<CapsuleColliderComponent>();
        const bool character = entity.has<CharacterControllerComponent>();
        if (!box && !sphere && !capsule && !character) {
            return;
        }
        const glm::mat4 world = scene.worldMatrix(entity.handle());
        const glm::vec3 scale{glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                              glm::length(glm::vec3(world[2]))};
        glm::vec3 axis[3];
        for (int i = 0; i < 3; ++i) {
            axis[i] = scale[i] > 1e-6f ? glm::vec3(world[i]) / scale[i] : glm::vec3(0.0f);
        }
        const auto at = [&](const glm::vec3& local) {
            return glm::vec3(world[3]) + axis[0] * local.x + axis[1] * local.y + axis[2] * local.z;
        };
        ImVec4 tint{0.35f, 0.85f, 0.40f, 1.0f}; // estático
        if (character) {
            tint = {0.40f, 0.70f, 1.0f, 1.0f};
        } else if (const auto* body = entity.tryGet<RigidBodyComponent>()) {
            tint = body->type == BodyType::Kinematic ? ImVec4{0.80f, 0.55f, 1.0f, 1.0f}
                   : body->type == BodyType::Dynamic ? ImVec4{1.0f, 0.62f, 0.22f, 1.0f}
                                                     : tint;
        }
        const ImU32 color = ui::color(tint, isSelected ? 0.95f : 0.55f);
        const float width = isSelected ? 2.0f : 1.2f;
        if (box) {
            const glm::vec3 half = glm::abs(box->size * scale) * 0.5f;
            const glm::vec3 axes[3] = {axis[0] * half.x, axis[1] * half.y, axis[2] * half.z};
            box3(at(box->offset * scale), axes, color, width);
        }
        if (sphere) {
            const float radius = std::abs(sphere->radius) * std::max({scale.x, scale.y, scale.z});
            const glm::vec3 c = at(sphere->offset * scale);
            circle3(c, axis[0], axis[1], radius, color, width);
            circle3(c, axis[0], axis[2], radius, color, width);
            circle3(c, axis[1], axis[2], radius, color, width);
        }
        if (capsule || character) {
            // Personagem sem cápsula usa a padrão (0,3 x 1,7 m, origem nos pés).
            CapsuleColliderComponent shape;
            shape.offset = {0.0f, 0.0f, 0.85f};
            if (capsule) {
                shape = *capsule;
            }
            const float radius = std::abs(shape.radius) * std::max(scale.x, scale.y);
            const float half = std::max(std::abs(shape.height) * scale.z * 0.5f - radius, 0.0f);
            const glm::vec3 c = at(shape.offset * scale);
            const glm::vec3 top = c + axis[2] * half;
            const glm::vec3 bottom = c - axis[2] * half;
            circle3(top, axis[0], axis[1], radius, color, width);
            circle3(bottom, axis[0], axis[1], radius, color, width);
            for (const glm::vec3& side : {axis[0], -axis[0], axis[1], -axis[1]}) {
                line3(top + side * radius, bottom + side * radius, color, width);
            }
            const float pi = glm::pi<float>();
            circle3(top, axis[0], axis[2], radius, color, width, 0.0f, pi);
            circle3(top, axis[1], axis[2], radius, color, width, 0.0f, pi);
            circle3(bottom, axis[0], axis[2], radius, color, width, pi, 2.0f * pi);
            circle3(bottom, axis[1], axis[2], radius, color, width, pi, 2.0f * pi);
        }
    };
    // Zonas de câmera: caixa (sem escala), e a posição da câmera fixa ou o trilho.
    const auto drawCameraZone = [&](Entity entity, bool isSelected) {
        const auto* zone = entity.tryGet<CameraZoneComponent>();
        if (!zone) {
            return;
        }
        glm::mat4 world = scene.worldMatrix(entity.handle());
        for (int i = 0; i < 3; ++i) {
            const float length = glm::length(glm::vec3(world[i]));
            world[i] = length > 1e-6f ? world[i] / length : world[i];
        }
        const auto at = [&](const glm::vec3& local) { return glm::vec3(world * glm::vec4(local, 1.0f)); };
        const ImU32 color = ui::color({0.95f, 0.80f, 0.30f, 1.0f}, isSelected ? 0.9f : 0.3f);
        const glm::vec3 half = glm::abs(zone->size) * 0.5f;
        const glm::vec3 axes[3] = {glm::vec3(world[0]) * half.x, glm::vec3(world[1]) * half.y,
                                   glm::vec3(world[2]) * half.z};
        box3(glm::vec3(world[3]), axes, color, isSelected ? 1.8f : 1.0f);
        if (!isSelected) {
            return;
        }
        const ImU32 rail = ui::color({0.55f, 0.75f, 1.0f, 0.95f});
        if (zone->mode == CameraMode::Fixed) {
            const glm::vec3 eye = at(zone->fixedPosition);
            line3(eye, glm::vec3(world[3]), ui::color({0.55f, 0.75f, 1.0f, 0.5f}), 1.0f);
            if (const auto p = toScreen(eye)) {
                dl->AddCircleFilled(*p, s * 0.55f, ui::color({0.08f, 0.09f, 0.11f, 0.85f}));
                ui::drawIcon(dl, ui::Icon::Camera, *p, s * 0.8f, rail);
            }
        } else if (zone->mode == CameraMode::Rail) {
            std::vector<glm::vec3> points;
            for (const glm::vec3& p : zone->railPoints) {
                points.push_back(at(p));
            }
            const std::vector<glm::vec3> curve = spline::sample(points, 12);
            for (std::size_t i = 1; i < curve.size(); ++i) {
                line3(curve[i - 1], curve[i], rail, 2.5f);
            }
            for (std::size_t i = 0; i < points.size(); ++i) {
                if (const auto p = toScreen(points[i])) {
                    dl->AddCircleFilled(*p, s * (i == 0 ? 0.3f : 0.22f), rail);
                    dl->AddCircle(*p, s * 0.42f, ui::color({0.55f, 0.75f, 1.0f, 0.45f}), 0, 1.2f);
                }
            }
        }
    };
    // Gatilhos: caixa verde (cresce com a escala). No jogo, acende com alguém dentro.
    const auto drawTrigger = [&](Entity entity, bool isSelected) {
        const auto* trigger = entity.tryGet<TriggerComponent>();
        if (!trigger) {
            return;
        }
        const glm::mat4 world = scene.worldMatrix(entity.handle());
        const glm::vec3 half = trigger->size * 0.5f;
        const glm::vec3 axes[3] = {glm::vec3(world[0]) * half.x, glm::vec3(world[1]) * half.y,
                                   glm::vec3(world[2]) * half.z};
        const glm::vec3 center = glm::vec3(world * glm::vec4(trigger->offset, 1.0f));
        const auto* state = entity.tryGet<TriggerStateComponent>();
        const bool occupied = state && !state->inside.empty();
        const float alpha = occupied ? 1.0f : isSelected ? 0.9f : 0.35f;
        const ImVec4 green = occupied ? ImVec4(0.55f, 1.0f, 0.55f, 1.0f) : ImVec4(0.40f, 0.85f, 0.45f, 1.0f);
        const ImU32 color = ui::color(green, alpha);
        box3(center, axes, color, isSelected || occupied ? 1.8f : 1.0f);
    };
    // Zona de reverberação: caixa lilás alinhada ao mundo, com a borda interna da transição.
    const auto drawReverbZone = [&](Entity entity, bool isSelected) {
        const auto* zone = entity.tryGet<ReverbZoneComponent>();
        if (!zone) {
            return;
        }
        const glm::vec3 center = scene.worldPosition(entity.handle());
        const glm::vec3 half = glm::max(zone->size * 0.5f, glm::vec3(0.0f));
        const glm::vec3 axes[3] = {glm::vec3(half.x, 0, 0), glm::vec3(0, half.y, 0), glm::vec3(0, 0, half.z)};
        box3(center, axes, ui::color({0.72f, 0.55f, 1.0f, 1.0f}, isSelected ? 0.9f : 0.3f), isSelected ? 1.6f : 1.0f);
        if (isSelected && zone->fade > 0.0f) {
            const glm::vec3 inner = glm::max(half - glm::vec3(zone->fade), glm::vec3(0.0f));
            const glm::vec3 innerAxes[3] = {glm::vec3(inner.x, 0, 0), glm::vec3(0, inner.y, 0),
                                            glm::vec3(0, 0, inner.z)};
            box3(center, innerAxes, ui::color({0.72f, 0.55f, 1.0f, 1.0f}, 0.35f), 1.0f);
        }
    };
    // Volume de luz indireta: caixa amarela alinhada ao mundo; selecionado, as sondas.
    const auto drawProbeVolume = [&](Entity entity, bool isSelected) {
        const auto* volume = entity.tryGet<LightProbeVolumeComponent>();
        if (!volume) {
            return;
        }
        const probes::ProbeGrid grid =
            probes::gridFor(scene.worldPosition(entity.handle()), volume->size, volume->spacing);
        const glm::vec3 extent = glm::vec3(grid.counts - 1) * grid.spacing;
        const glm::vec3 axes[3] = {glm::vec3(extent.x * 0.5f, 0, 0), glm::vec3(0, extent.y * 0.5f, 0),
                                   glm::vec3(0, 0, extent.z * 0.5f)};
        const ImU32 color = ui::color({0.98f, 0.82f, 0.35f, 1.0f}, isSelected ? 0.9f : 0.3f);
        box3(grid.origin + extent * 0.5f, axes, color, isSelected ? 1.6f : 1.0f);
        if (!isSelected || grid.count() > 4096) {
            return;
        }
        const ImU32 dot = ui::color({0.98f, 0.82f, 0.35f, 0.75f});
        for (std::size_t i = 0; i < grid.count(); ++i) {
            if (const auto p = toScreen(grid.position(i))) {
                dl->AddCircleFilled(*p, 2.0f, dot);
            }
        }
    };
    // Juntas: ponto laranja na âncora, linha até o outro lado (ou o ponto do mundo) e, na
    // dobradiça selecionada, o eixo com um círculo de giro. No jogo, usa as pontas reais.
    const auto drawJoint = [&](Entity entity, bool isSelected) {
        const auto* joint = entity.tryGet<JointComponent>();
        if (!joint) {
            return;
        }
        const auto* state = entity.tryGet<JointStateComponent>();
        if (state && state->broken) {
            return; // arrebentou: não há mais junta
        }
        const glm::mat4 world = scene.worldMatrix(entity.handle());
        const bool live = state && state->active;
        const glm::vec3 point = live ? state->point : glm::vec3(world * glm::vec4(joint->anchor, 1.0f));
        Entity other = scene.findById(joint->connectedTo);
        std::optional<glm::vec3> otherPoint;
        if (live) {
            otherPoint = state->otherPoint;
        } else if (joint->type == JointType::Distance) {
            otherPoint = other ? glm::vec3(scene.worldMatrix(other.handle()) * glm::vec4(joint->connectedAnchor, 1.0f))
                               : point + joint->connectedAnchor;
        } else if (other) {
            otherPoint = scene.worldPosition(other.handle());
        }
        const float alpha = isSelected ? 0.95f : 0.45f;
        const ImU32 orange = ui::color({1.0f, 0.62f, 0.22f, 1.0f}, alpha);
        if (otherPoint && glm::distance(point, *otherPoint) > 1e-4f) {
            const bool rope = joint->type == JointType::Distance;
            line3(point, *otherPoint, rope ? orange : ui::color({1.0f, 0.62f, 0.22f, 1.0f}, alpha * 0.5f),
                  rope ? 2.0f : 1.0f);
            if (rope || !other) {
                if (const auto p = toScreen(*otherPoint)) {
                    dl->AddRectFilled(*p - ImVec2(s * 0.12f, s * 0.12f), *p + ImVec2(s * 0.12f, s * 0.12f), orange);
                }
            }
        }
        if (isSelected && joint->type == JointType::Hinge) {
            const glm::vec3 local = glm::length(joint->axis) > 1e-6f ? glm::normalize(joint->axis) : glm::vec3(0, 1, 0);
            glm::vec3 axis = glm::vec3(world * glm::vec4(local, 0.0f));
            axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0, 1, 0);
            const glm::vec3 u = glm::normalize(
                glm::cross(axis, std::abs(axis.z) > 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1)));
            const glm::vec3 v = glm::cross(axis, u);
            line3(point - axis * 0.5f, point + axis * 0.5f, orange, 2.0f);
            circle3(point, u, v, 0.3f, orange, 1.5f);
        }
        if (const auto p = toScreen(point)) {
            dl->AddCircleFilled(*p, s * (isSelected ? 0.2f : 0.14f), ui::color({0.08f, 0.09f, 0.11f, 0.85f}));
            dl->AddCircleFilled(*p, s * (isSelected ? 0.14f : 0.09f), orange);
        }
    };
    for (entt::entity handle : scene.entities()) {
        Entity entity = scene.wrap(handle);
        if (entity != selected) {
            drawCameraZone(entity, false);
            drawTrigger(entity, false);
            drawProbeVolume(entity, false);
            drawReverbZone(entity, false);
            drawJoint(entity, false);
        }
    }
    if (selected) {
        drawCameraZone(selected, true);
        drawTrigger(selected, true);
        drawProbeVolume(selected, true);
        drawReverbZone(selected, true);
        drawJoint(selected, true);
    }
    if (editor.tools().showColliders) {
        for (entt::entity handle : scene.entities()) {
            Entity entity = scene.wrap(handle);
            if (entity != selected) {
                drawCollider(entity, false);
            }
        }
    }
    if (selected) {
        drawCollider(selected, true);
    }

    if (selected) {
        const glm::vec3 center = scene.worldPosition(selected.handle());
        if (const auto* light = selected.tryGet<PointLightComponent>()) {
            drawRange(center, light->range, ui::color({light->color.r, light->color.g, light->color.b, 0.7f}), false);
        }
        if (const auto* spot = selected.tryGet<SpotLightComponent>()) {
            // Cone 3D: aponta para -Z local; borda externa, interna e quatro linhas.
            const glm::mat4 world = scene.worldMatrix(selected.handle());
            glm::vec3 axis = glm::vec3(world * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
            axis = glm::length(axis) > 1e-5f ? glm::normalize(axis) : glm::vec3(0.0f, 0.0f, -1.0f);
            const glm::vec3 u = glm::normalize(glm::cross(axis, std::abs(axis.z) > 0.9f ? glm::vec3(1, 0, 0)
                                                                                     : glm::vec3(0, 0, 1)));
            const glm::vec3 v = glm::cross(axis, u);
            const ImU32 lineColor = ui::color({spot->color.r, spot->color.g, spot->color.b, 0.75f});
            const ImU32 innerColor = ui::color({spot->color.r, spot->color.g, spot->color.b, 0.4f});
            const float outer = glm::radians(spot->outerAngle);
            const float inner = glm::radians(spot->innerAngle);
            const glm::vec3 end = center + axis * (spot->range * std::cos(outer));
            const float radius = spot->range * std::sin(outer);
            circle3(end, u, v, radius, lineColor, 1.5f);
            const float innerLength = spot->range * 0.6f;
            circle3(center + axis * (innerLength * std::cos(inner)), u, v, innerLength * std::sin(inner), innerColor,
                    1.0f);
            for (const glm::vec3& side : {u, -u, v, -v}) {
                line3(center, end + side * radius, lineColor, 1.5f);
            }
        }
        if (const auto* sound = selected.tryGet<AudioSourceComponent>(); sound && sound->spatial) {
            const ImVec4 teal{0.36f, 0.82f, 0.80f, 0.75f};
            drawRange(center, sound->minDistance, ui::color(teal), false);
            drawRange(center, sound->maxDistance, ui::color(teal, 0.6f), true);
        }
    }

    for (entt::entity handle : scene.entities()) {
        Entity entity = scene.wrap(handle);
        const auto* light = entity.tryGet<PointLightComponent>();
        const auto* spot = entity.tryGet<SpotLightComponent>();
        const bool camera = entity.has<CameraComponent>();
        const bool sound = entity.has<AudioSourceComponent>() && !entity.has<MeshRendererComponent>();
        const bool empty = !light && !spot && !camera && !sound && !entity.has<MeshRendererComponent>() &&
                           !entity.has<CharacterControllerComponent>() && !entity.has<CameraZoneComponent>() &&
                           !entity.has<TriggerComponent>() && !entity.has<JointComponent>();
        if (!light && !spot && !camera && !sound && !empty) {
            continue;
        }
        const auto center = toScreen(scene.worldPosition(handle));
        if (!center) {
            continue;
        }
        const bool isSelected = entity == selected;
        const ImU32 outline = isSelected ? ui::color(theme::kAccent) : ui::color({0.05f, 0.05f, 0.06f, 0.75f});
        if (light) {
            // Lâmpada: disco na cor da luz com raios.
            const ImU32 fill = ui::color({light->color.r, light->color.g, light->color.b, 1.0f});
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * glm::quarter_pi<float>();
                const ImVec2 dir{std::cos(a), std::sin(a)};
                dl->AddLine(*center + dir * (s * 0.42f), *center + dir * (s * 0.62f), fill, 1.5f);
            }
            dl->AddCircleFilled(*center, s * 0.32f, outline);
            dl->AddCircleFilled(*center, s * 0.25f, fill);
        } else if (spot) {
            // Holofote: cúpula (meio disco) com um leque de luz para onde aponta.
            const glm::mat4 world = scene.worldMatrix(handle);
            // Direção na tela: projeta um ponto um pouco à frente do cone.
            const glm::vec3 axis3 = glm::vec3(world * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
            float angle = glm::half_pi<float>();
            const glm::vec3 base = glm::vec3(world[3]);
            if (const auto ahead = toScreen(base + glm::normalize(axis3) * 0.5f, false);
                ahead && glm::length(axis3) > 1e-5f) {
                angle = std::atan2(ahead->y - center->y, ahead->x - center->x);
            }
            const ImU32 fill = ui::color({spot->color.r, spot->color.g, spot->color.b, 1.0f});
            const ImVec2 dir{std::cos(angle), std::sin(angle)}; // y da tela cresce para baixo
            const ImVec2 side{-dir.y, dir.x};
            const ImVec2 tip = *center + dir * (s * 0.15f);
            dl->AddTriangleFilled(tip, tip + dir * (s * 0.55f) + side * (s * 0.32f),
                                  tip + dir * (s * 0.55f) - side * (s * 0.32f),
                                  ui::color({spot->color.r, spot->color.g, spot->color.b, 0.55f}));
            dl->AddCircleFilled(*center, s * 0.30f, outline);
            dl->AddCircleFilled(*center, s * 0.23f, fill);
        } else if (sound) {
            dl->AddCircleFilled(*center, s * 0.55f, ui::color({0.08f, 0.09f, 0.11f, 0.8f}));
            ui::drawIcon(dl, ui::Icon::Sound, *center + ImVec2(s * 0.05f, 0.0f), s * 0.7f,
                         isSelected ? ui::color(theme::kAccent) : ui::color({0.36f, 0.82f, 0.80f, 1.0f}));
        } else if (camera) {
            dl->AddCircleFilled(*center, s * 0.55f, ui::color({0.08f, 0.09f, 0.11f, 0.8f}));
            ui::drawIcon(dl, ui::Icon::Camera, *center, s * 0.8f,
                         isSelected ? ui::color(theme::kAccent) : ui::color({0.55f, 0.75f, 1.0f, 1.0f}));
        } else if (const auto* start = entity.tryGet<PlayerStartComponent>()) {
            // Início do jogador: silhueta (pés → cabeça) e seta para onde ele vai olhar.
            const ImU32 color = isSelected                ? ui::color(theme::kAccent)
                                : start->enabled          ? ui::color({0.45f, 0.90f, 0.55f, 1.0f})
                                                          : ui::color({0.6f, 0.6f, 0.6f, 0.6f});
            const glm::vec3 feet = scene.worldPosition(handle);
            const float yaw = glm::radians(entity.get<TransformComponent>().rotation.z);
            const glm::vec3 facing{std::sin(yaw), -std::cos(yaw), 0.0f}; // rotação 0 olha para −Y
            if (const auto head = toScreen(feet + glm::vec3(0.0f, 0.0f, 1.7f), false)) {
                dl->AddLine(*center, *head, color, 2.0f);
                dl->AddCircle(*head, s * 0.22f, color, 0, 2.0f);
            }
            if (const auto ahead = toScreen(feet + facing * 0.9f, false)) {
                dl->AddLine(*center, *ahead, color, 2.0f);
                dl->AddCircleFilled(*ahead, s * 0.12f, color);
            }
            dl->AddCircleFilled(*center, s * 0.18f, color);
        } else {
            // Grupo / entidade vazia: losango vazado.
            const float r = s * 0.35f;
            const ImVec2 c = *center;
            dl->AddQuad({c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y},
                        isSelected ? ui::color(theme::kAccent) : ui::color({0.85f, 0.87f, 0.9f, 0.7f}),
                        2.0f);
        }
        iconHits_.push_back({handle, *center});
    }
    dl->PopClipRect();
}

void ViewportPanel::drawOverlay(Editor& editor, const ImVec2& origin, const ImVec2& size) {
    ToolSettings& tools = editor.tools();
    const float pad = ui::em(0.6f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ui::em(0.35f), ui::em(0.35f)});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui::em(0.45f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {ui::em(0.25f), ui::em(0.25f)});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.08f, 0.09f, 0.11f, 0.82f});
    const ImGuiChildFlags childFlags = ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY |
                                       ImGuiChildFlags_AlwaysUseWindowPadding;
    const ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;

    // ---- Ferramentas (canto superior esquerdo)
    if (editor.mode() == Mode::Edit) {
        ImGui::SetCursorScreenPos(origin + ImVec2(pad, pad));
        ImGui::BeginChild("##ferramentas", {0, 0}, childFlags, windowFlags);
        struct Tool {
            GizmoTool tool;
            ui::Icon icon;
            const char* tip;
        };
        static constexpr Tool kTools[] = {
            {GizmoTool::Select, ui::Icon::Select, "Selecionar (1)"},
            {GizmoTool::Translate, ui::Icon::Move, "Mover (2)"},
            {GizmoTool::Rotate, ui::Icon::Rotate, "Girar (3)"},
            {GizmoTool::Scale, ui::Icon::Scale, "Escalar (4)"},
        };
        for (const Tool& tool : kTools) {
            ImGui::PushID(static_cast<int>(tool.tool));
            if (ui::iconButton("##t", tool.icon, tools.gizmo == tool.tool, tool.tip)) {
                tools.gizmo = tool.tool;
            }
            ImGui::PopID();
            ImGui::SameLine();
        }
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        const std::string snapTip =
            std::format("Encaixe (ou segure Ctrl)\nMover {:.2g} m · Girar {:.0f}° · Escala {:.2g}\n"
                        "Mude os passos em Editar → Preferências",
                        tools.snapMove, tools.snapRotate, tools.snapScale);
        if (ui::iconButton("##snap", ui::Icon::Snap, tools.snap, snapTip.c_str())) {
            tools.snap = !tools.snap;
        }
        ImGui::SameLine();
        if (ui::iconButton("##grade", ui::Icon::Grid, tools.showGrid, "Mostrar a grade do chão")) {
            tools.showGrid = !tools.showGrid;
        }
        ImGui::SameLine();
        if (ui::iconButton("##colisores", ui::Icon::Collider, tools.showColliders,
                           "Mostrar todos os colisores\nVerde: estático · Laranja: dinâmico · Roxo: cinemático · Azul: personagem")) {
            tools.showColliders = !tools.showColliders;
        }
        ImGui::EndChild();
    }

    // ---- Câmera (canto superior direito)
    {
        const char* label = editor.mode() == Mode::Edit ? "Vista lateral" : "Câmera do jogo";
        const float width = ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() * 2.6f;
        ImGui::SetCursorScreenPos({origin.x + size.x - width - pad, origin.y + pad});
        ImGui::BeginChild("##camera", {0, 0}, childFlags, windowFlags);
        if (editor.mode() == Mode::Edit) {
            if (ui::iconButton("##lateral", ui::Icon::Camera, false,
                               "Voltar para a vista lateral (F foca na seleção)")) {
                camera_.resetToSideView(camera_.target());
            }
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
        } else {
            if (ui::iconButton("##jogo", ui::Icon::Camera, tools.gameCameraInPlay,
                               "Alternar entre a câmera do jogo e a câmera livre")) {
                tools.gameCameraInPlay = !tools.gameCameraInPlay;
            }
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(tools.gameCameraInPlay ? "Câmera do jogo" : "Câmera livre");
        }
        ImGui::EndChild();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    // ---- Dicas (rodapé)
    char speedHint[96];
    std::snprintf(speedHint, sizeof(speedHint), "Velocidade do voo: %.1f m/s (Shift: %.1f m/s)", camera_.flySpeed(),
                  camera_.flySpeed() * 3.0f);
    const char* hint = editor.mode() == Mode::Edit
                           ? (speedHintTime_ > 0.0f
                                  ? speedHint
                                  : "WASD: andar   Q/E: descer/subir   Shift: rápido   Botão direito: girar vista   "
                                    "Meio: mover vista   Roda: zoom")
                           : (focused_ ? "WASD ou analógico: andar (W entra na cena)   Espaço ou A/Cruz: pular   F5: parar"
                                       : "Clique na cena para controlar o personagem");
    const ImVec2 hintSize = ImGui::CalcTextSize(hint);
    const ImVec2 hintPos{origin.x + pad, origin.y + size.y - hintSize.y - pad};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(hintPos - ImVec2(pad * 0.6f, pad * 0.3f), hintPos + hintSize + ImVec2(pad * 0.6f, pad * 0.3f),
                      ui::color({0.08f, 0.09f, 0.11f, 0.6f}), ui::em(0.3f));
    dl->AddText(hintPos, ui::color(theme::kTextMuted), hint);
}

} // namespace izi::editor
