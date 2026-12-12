#include "izi/scene/AssetReferences.h"

#include "izi/asset/ProjectFiles.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"

namespace izi {

void forEachAssetReference(Scene& scene, const std::function<void(std::string&)>& fn) {
    fn(scene.environment().skyImage);
    fn(scene.environment().grading.lut);
    fn(scene.gameMode().defaultPawnPrefab); // renomear/mover o prefab atualiza o GameMode
    entt::registry& registry = scene.registry();
    for (auto [e, mesh] : registry.view<MeshRendererComponent>().each()) {
        fn(mesh.mesh);
    }
    for (auto [e, audio] : registry.view<AudioSourceComponent>().each()) {
        fn(audio.clip);
    }
    for (auto [e, sounds] : registry.view<CharacterAudioComponent>().each()) {
        fn(sounds.jumpClip);
        fn(sounds.landClip);
        fn(sounds.stepClip);
    }
    for (auto [e, link] : registry.view<PrefabLinkComponent>().each()) {
        if (link.isRoot()) {
            fn(link.path);
        }
    }
    for (auto [e, volume] : registry.view<LightProbeVolumeComponent>().each()) {
        fn(volume.data);
    }
    for (auto [e, script] : registry.view<ScriptComponent>().each()) {
        fn(script.path);
        for (auto& [name, value] : script.properties) {
            if (auto* text = std::get_if<std::string>(&value)) {
                fn(*text);
            }
        }
    }
}

int remapAssetReferences(Scene& scene, std::string_view from, std::string_view to) {
    int count = 0;
    forEachAssetReference(scene, [&](std::string& value) {
        if (auto changed = project::remapPath(value, from, to)) {
            value = std::move(*changed);
            ++count;
        }
    });
    return count;
}

} // namespace izi
