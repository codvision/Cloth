#include "panels/Panels.h"

#include <izi/scene/SceneSerializer.h>

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/render/AssetManager.h>
#include <izi/render/RenderDevice.h>
#include <izi/render/SceneRenderer.h>

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace izi::editor {

namespace {

DepthLayer layerOf(Entity entity) {
    const auto* layer = entity.tryGet<LayerComponent>();
    return layer ? layer->layer : DepthLayer::Gameplay;
}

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
        ImGui::EndDragDropTarget();
    }
    const bool overImage = ImGui::IsMouseHoveringRect(origin, origin + size);
    const bool hovered = overImage && ImGui::IsWindowHovered();

    const bool gameView = editor.mode() != Mode::Edit && editor.tools().gameCameraInPlay &&
                          editor.scene().activeCamera().has_value();
    if (!gameView) {
        handleCameraInput(origin, size, hovered);
    }
    camera_.update(ImGui::GetIO().DeltaTime);

    // Cena nova ou aberta: enquadra onde a câmera do jogo começa.
    if (framedGeneration_ != editor.sceneGeneration()) {
        framedGeneration_ = editor.sceneGeneration();
        if (const auto start = editor.scene().activeCamera()) {
            camera_.resetToSideView({start->position.x, start->position.y - 1.0f,
                                     editor.scene().gameplayPlane().z},
                                    false);
        } else {
            camera_.resetToSideView({0.0f, 2.0f, 0.0f}, false);
        }
    }
    if (editor.consumeFocusRequest()) {
        focusOnSelection(editor);
    }

    bool gizmoBusy = false;
    if (editor.mode() == Mode::Edit && !gameView) {
        gizmoBusy = drawGizmo(editor, origin, size);
    } else {
        gizmoWasUsing_ = false;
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
        if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) tools.gizmo = GizmoTool::Select;
        if (ImGui::IsKeyPressed(ImGuiKey_W, false)) tools.gizmo = GizmoTool::Translate;
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) tools.gizmo = GizmoTool::Rotate;
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) tools.gizmo = GizmoTool::Scale;
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) focusOnSelection(editor);
    }

    // Moldura laranja deixa claro que o jogo está rodando.
    if (editor.mode() != Mode::Edit) {
        ImGui::GetWindowDrawList()->AddRect(origin, origin + size, ui::color(theme::kAccent), 0.0f, 0, 3.0f);
    }

    // Novas entidades nascem no centro da vista, sobre o plano de jogo.
    editor.setSpawnPoint(camera_.target());
    ImGui::End();
}

void ViewportPanel::handleCameraInput(const ImVec2& /*origin*/, const ImVec2& size, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    if (hovered && drag_ == Drag::None) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            drag_ = io.KeyShift ? Drag::Pan : Drag::Orbit;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            drag_ = Drag::Pan;
        }
        if (io.MouseWheel != 0.0f) {
            camera_.zoom(io.MouseWheel);
        }
    }
    const glm::vec2 delta{io.MouseDelta.x, io.MouseDelta.y};
    if (drag_ == Drag::Orbit) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            drag_ = Drag::None;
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

    // Objetos do plano de jogo só se movem em X/Y e giram em Z: a jogabilidade é 2D.
    const bool onPlane = tools.lockToGameplayPlane && layerOf(entity) == DepthLayer::Gameplay;
    ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
    float snap = 0.5f;
    const char* undoLabel = "Mover";
    switch (tools.gizmo) {
    case GizmoTool::Translate:
        operation = onPlane ? ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y : ImGuizmo::TRANSLATE;
        break;
    case GizmoTool::Rotate:
        operation = onPlane ? ImGuizmo::ROTATE_Z : ImGuizmo::ROTATE;
        snap = 15.0f;
        undoLabel = "Girar";
        break;
    case GizmoTool::Scale:
        operation = ImGuizmo::SCALE;
        snap = 0.25f;
        undoLabel = "Escalar";
        break;
    case GizmoTool::Select:
        break;
    }

    auto& transform = entity.get<TransformComponent>();
    glm::mat4 matrix = transform.matrix();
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
        float t[3], r[3], s[3];
        ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(matrix), t, r, s);
        // Só grava o que a ferramenta altera: evita acumular erro de arredondamento.
        if (tools.gizmo == GizmoTool::Translate) {
            transform.position = glm::make_vec3(t);
        } else if (tools.gizmo == GizmoTool::Rotate) {
            transform.rotation = glm::make_vec3(r);
        } else {
            transform.scale = glm::make_vec3(s);
        }
        editor.markDirty();
    }
    if (!using_ && gizmoWasUsing_) {
        editor.endContinuousEdit(undoLabel);
    }
    gizmoWasUsing_ = using_;
    return using_ || ImGuizmo::IsOver();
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
    const float planeZ = editor.scene().gameplayPlane().z;
    glm::vec3 point = editor.spawnPoint();
    if (std::abs(ray.direction.z) > 1e-4f) {
        const float t = (planeZ - ray.origin.z) / ray.direction.z;
        if (t > 0.0f) {
            point = ray.origin + ray.direction * t;
        }
    }
    if (path.ends_with(SceneSerializer::kPrefabExtension)) {
        // O prefab mantém a profundidade em que foi salvo; o ponto é onde o raio do mouse
        // cruza essa profundidade (assim um poste de fundo pousa sob o cursor).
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
    point.y -= localBounds(editor, path).min.y;
    editor.createModelEntity(path, point);
}

void ViewportPanel::pick(Editor& editor, const ImVec2& mouse, const ImVec2& origin, const ImVec2& size) {
    const Ray ray = mouseRay(mouse, origin, size);
    const glm::vec3 rayOrigin = ray.origin;
    const glm::vec3 rayDirection = ray.direction;

    Scene& scene = editor.scene();
    Entity best;
    float bestDistance = std::numeric_limits<float>::max();
    for (auto [handle, renderer] : scene.registry().view<MeshRendererComponent>().each()) {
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

void ViewportPanel::focusOnSelection(Editor& editor) {
    Entity entity = editor.selected();
    if (!entity) {
        camera_.resetToSideView();
        return;
    }
    Aabb box{glm::vec3(-0.5f), glm::vec3(0.5f)};
    if (const auto* renderer = entity.tryGet<MeshRendererComponent>()) {
        box = localBounds(editor, renderer->mesh);
    }
    const Aabb world = box.transformed(editor.scene().worldMatrix(entity.handle()));
    camera_.focus(world.center(), std::max(glm::length(world.extents()), 0.5f));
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
            {GizmoTool::Select, ui::Icon::Select, "Selecionar (Q)"},
            {GizmoTool::Translate, ui::Icon::Move, "Mover (W)"},
            {GizmoTool::Rotate, ui::Icon::Rotate, "Girar (E)"},
            {GizmoTool::Scale, ui::Icon::Scale, "Escalar (R)"},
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
        if (ui::iconButton("##snap", ui::Icon::Snap, tools.snap,
                           "Encaixe na grade (ou segure Ctrl)\nMover 0,5 m · Girar 15° · Escala 0,25")) {
            tools.snap = !tools.snap;
        }
        ImGui::SameLine();
        if (ui::iconButton("##plano", ui::Icon::Plane, tools.lockToGameplayPlane,
                           "Travar no plano de jogo\nObjetos da camada de jogo só se movem em X/Y")) {
            tools.lockToGameplayPlane = !tools.lockToGameplayPlane;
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
    const char* hint = editor.mode() == Mode::Edit
                           ? "Clique: selecionar   Botão direito: girar vista   Meio ou Shift+direito: mover vista   Roda: zoom"
                           : (focused_ ? "A/D: andar   Espaço: pular   F5: parar"
                                       : "Clique na cena para controlar o personagem");
    const ImVec2 hintSize = ImGui::CalcTextSize(hint);
    const ImVec2 hintPos{origin.x + pad, origin.y + size.y - hintSize.y - pad};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(hintPos - ImVec2(pad * 0.6f, pad * 0.3f), hintPos + hintSize + ImVec2(pad * 0.6f, pad * 0.3f),
                      ui::color({0.08f, 0.09f, 0.11f, 0.6f}), ui::em(0.3f));
    dl->AddText(hintPos, ui::color(theme::kTextMuted), hint);
}

} // namespace izi::editor
