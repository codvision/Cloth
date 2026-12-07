#include "izi/asset/ModelLoader.h"
#include "izi/world/Axes.h"

#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <stb_image.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <unordered_map>

namespace izi {

namespace {

std::string lowerExtension(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

void setError(std::string* error, std::string message) {
    if (error) {
        *error = std::move(message);
    }
}

std::optional<std::vector<std::uint8_t>> readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), {});
}

const char* resultText(cgltf_result result) {
    switch (result) {
    case cgltf_result_success:         return "ok";
    case cgltf_result_data_too_short:  return "arquivo incompleto";
    case cgltf_result_unknown_format:  return "formato desconhecido";
    case cgltf_result_invalid_json:    return "JSON inválido";
    case cgltf_result_invalid_gltf:    return "glTF inválido";
    case cgltf_result_invalid_options: return "opções inválidas";
    case cgltf_result_file_not_found:  return "arquivo não encontrado";
    case cgltf_result_io_error:        return "erro de leitura";
    case cgltf_result_out_of_memory:   return "memória insuficiente";
    case cgltf_result_legacy_gltf:     return "glTF 1.0 não é suportado (use glTF 2.0)";
    default:                           return "erro desconhecido";
    }
}

struct GltfDeleter {
    void operator()(cgltf_data* data) const { cgltf_free(data); }
};

class GltfImporter {
public:
    GltfImporter(cgltf_data* data, std::filesystem::path directory)
        : data_(data), directory_(std::move(directory)) {}

    bool run(ModelData& model, std::string* error) {
        model_ = &model;
        for (cgltf_size i = 0; i < data_->materials_count; ++i) {
            model.materials.push_back(readMaterial(data_->materials[i]));
        }
        readSkeleton();
        // glTF é Y para cima; a engine é Z para cima. Malhas estáticas recebem a rotação
        // nos vértices; as com skin, na raiz do esqueleto (as juntas continuam como no
        // arquivo, então as animações não mudam).
        if (!model.skeleton.empty()) {
            model.skeleton.root = axes::yUpToZUp() * model.skeleton.root;
        }

        // Cena padrão (ou a primeira); sem cenas, todos os nós raiz.
        const cgltf_scene* scene = data_->scene ? data_->scene
                                   : data_->scenes_count > 0 ? &data_->scenes[0]
                                                             : nullptr;
        if (scene) {
            for (cgltf_size i = 0; i < scene->nodes_count; ++i) {
                visit(scene->nodes[i]);
            }
        } else {
            for (cgltf_size i = 0; i < data_->nodes_count; ++i) {
                if (!data_->nodes[i].parent) {
                    visit(&data_->nodes[i]);
                }
            }
        }
        if (model.parts.empty()) {
            setError(error, "o arquivo não tem malhas de triângulos");
            return false;
        }
        if (!model.skeleton.empty()) {
            readAnimations();
            computeSkinnedBounds();
        }
        return true;
    }

private:
    // ---- Esqueleto e animações ---------------------------------------------
    // Só a primeira skin do arquivo vira esqueleto (o caso de um personagem por arquivo).
    void readSkeleton() {
        if (data_->skins_count == 0) {
            return;
        }
        skin_ = &data_->skins[0];
        if (skin_->joints_count == 0 || skin_->joints_count > Skeleton::kMaxJoints) {
            skin_ = nullptr; // sem juntas ou juntas demais: a malha fica estática
            return;
        }
        Skeleton& skeleton = model_->skeleton;
        skeleton.joints.resize(skin_->joints_count);
        for (cgltf_size j = 0; j < skin_->joints_count; ++j) {
            jointIndex_[skin_->joints[j]] = static_cast<int>(j);
        }
        for (cgltf_size j = 0; j < skin_->joints_count; ++j) {
            const cgltf_node* node = skin_->joints[j];
            Joint& joint = skeleton.joints[j];
            joint.name = node->name ? node->name : "junta " + std::to_string(j);
            if (skin_->inverse_bind_matrices) {
                float m[16];
                cgltf_accessor_read_float(skin_->inverse_bind_matrices, j, m, 16);
                joint.inverseBind = glm::make_mat4(m);
            }
            joint.rest = localPose(*node);
            for (const cgltf_node* p = node->parent; p; p = p->parent) {
                if (const auto it = jointIndex_.find(p); it != jointIndex_.end()) {
                    joint.parent = it->second;
                    break;
                }
            }
            if (joint.parent < 0 && node->parent && j == 0) {
                // Transformação acima do esqueleto (nó "Armature" do Blender, por exemplo).
                float world[16];
                cgltf_node_transform_world(node->parent, world);
                skeleton.root = glm::make_mat4(world);
            }
        }
        // Ordem de avaliação: pela profundidade na árvore (pais antes dos filhos).
        std::vector<int> depth(skeleton.joints.size(), 0);
        for (std::size_t j = 0; j < skeleton.joints.size(); ++j) {
            for (int p = skeleton.joints[j].parent; p >= 0 && depth[j] < 256;
                 p = skeleton.joints[static_cast<std::size_t>(p)].parent) {
                ++depth[j];
            }
            skeleton.order.push_back(static_cast<int>(j));
        }
        std::stable_sort(skeleton.order.begin(), skeleton.order.end(),
                         [&](int a, int b) { return depth[static_cast<std::size_t>(a)] < depth[static_cast<std::size_t>(b)]; });
    }

    static JointPose localPose(const cgltf_node& node) {
        JointPose pose;
        if (node.has_matrix) {
            glm::vec3 skew;
            glm::vec4 perspective;
            glm::decompose(glm::make_mat4(node.matrix), pose.scale, pose.rotation, pose.translation,
                           skew, perspective);
            return pose;
        }
        if (node.has_translation) {
            pose.translation = glm::make_vec3(node.translation);
        }
        if (node.has_rotation) {
            pose.rotation = glm::quat(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]);
        }
        if (node.has_scale) {
            pose.scale = glm::make_vec3(node.scale);
        }
        return pose;
    }

    void readAnimations() {
        for (cgltf_size a = 0; a < data_->animations_count; ++a) {
            const cgltf_animation& source = data_->animations[a];
            AnimationClip clip;
            clip.name = source.name && *source.name ? source.name : "Animação " + std::to_string(a + 1);
            for (cgltf_size c = 0; c < source.channels_count; ++c) {
                const cgltf_animation_channel& channel = source.channels[c];
                const auto joint = jointIndex_.find(channel.target_node);
                if (joint == jointIndex_.end() || !channel.sampler || !channel.sampler->input ||
                    !channel.sampler->output) {
                    continue;
                }
                AnimationChannel out;
                out.joint = joint->second;
                std::size_t components = 3;
                switch (channel.target_path) {
                case cgltf_animation_path_type_translation: out.path = AnimationChannel::Path::Translation; break;
                case cgltf_animation_path_type_scale:       out.path = AnimationChannel::Path::Scale; break;
                case cgltf_animation_path_type_rotation:
                    out.path = AnimationChannel::Path::Rotation;
                    components = 4;
                    break;
                default: continue; // pesos de morph targets: ainda não
                }
                const cgltf_animation_sampler& sampler = *channel.sampler;
                out.interpolation = sampler.interpolation == cgltf_interpolation_type_step ? Interpolation::Step
                                    : sampler.interpolation == cgltf_interpolation_type_cubic_spline
                                        ? Interpolation::CubicSpline
                                        : Interpolation::Linear;
                const cgltf_size keys = sampler.input->count;
                const bool cubic = out.interpolation == Interpolation::CubicSpline;
                if (keys == 0 || sampler.output->count < (cubic ? keys * 3 : keys)) {
                    continue;
                }
                out.times.resize(keys);
                out.values.resize(keys);
                for (cgltf_size k = 0; k < keys; ++k) {
                    cgltf_accessor_read_float(sampler.input, k, &out.times[k], 1);
                    float v[4] = {0, 0, 0, 1};
                    // CubicSpline guarda (tangente de entrada, valor, tangente de saída).
                    cgltf_accessor_read_float(sampler.output, cubic ? k * 3 + 1 : k, v, components);
                    out.values[k] = glm::make_vec4(v);
                }
                clip.duration = std::max(clip.duration, out.times.back());
                clip.channels.push_back(std::move(out));
            }
            if (!clip.channels.empty()) {
                model_->animations.push_back(std::move(clip));
            }
        }
    }

    // Caixa das malhas com skin na pose de descanso, com folga para braços e pernas
    // que se movem durante a animação (a caixa serve para culling e seleção).
    void computeSkinnedBounds() {
        std::vector<glm::mat4> skin;
        computeSkinMatrices(model_->skeleton, model_->skeleton.restPose(), skin);
        for (ModelPart& part : model_->parts) {
            if (!part.skinned()) {
                continue;
            }
            Aabb box;
            for (std::size_t v = 0; v < part.mesh.vertices.size(); ++v) {
                const glm::vec4 p(part.mesh.vertices[v].position, 1.0f);
                glm::vec4 skinned(0.0f);
                for (int i = 0; i < 4; ++i) {
                    const std::uint32_t j = part.joints[v][i];
                    if (j < skin.size()) {
                        skinned += part.weights[v][i] * (skin[j] * p);
                    }
                }
                box.expand(glm::vec3(skinned));
            }
            const glm::vec3 margin = glm::max(box.extents() * 0.35f, glm::vec3(0.1f));
            box.min -= margin;
            box.max += margin;
            part.skinnedBounds = box;
        }
    }

    int imageFor(const cgltf_texture_view& view, bool srgb) {
        if (!view.texture || !view.texture->image) {
            return -1;
        }
        const cgltf_image* image = view.texture->image;
        if (const auto it = images_.find(image); it != images_.end()) {
            return it->second;
        }
        std::optional<ImageData> decoded = loadImage(*image);
        int index = -1;
        if (decoded) {
            decoded->srgb = srgb;
            index = static_cast<int>(model_->images.size());
            model_->images.push_back(std::move(*decoded));
        }
        images_[image] = index;
        return index;
    }

    std::optional<ImageData> loadImage(const cgltf_image& image) {
        // Embutida num buffer (típico do .glb).
        if (image.buffer_view && image.buffer_view->buffer->data) {
            const auto* bytes = static_cast<const std::uint8_t*>(image.buffer_view->buffer->data) +
                                image.buffer_view->offset;
            return decodeImage({bytes, image.buffer_view->size});
        }
        if (!image.uri) {
            return std::nullopt;
        }
        // URI de dados: "data:image/png;base64,...."
        if (std::strncmp(image.uri, "data:", 5) == 0) {
            const char* comma = std::strstr(image.uri, ";base64,");
            if (!comma) {
                return std::nullopt;
            }
            const char* base64 = comma + 8;
            const cgltf_size length = std::strlen(base64);
            const cgltf_size size = length / 4 * 3 - (length > 0 && base64[length - 1] == '=') -
                                    (length > 1 && base64[length - 2] == '=');
            void* out = nullptr;
            cgltf_options options{};
            if (cgltf_load_buffer_base64(&options, size, base64, &out) != cgltf_result_success) {
                return std::nullopt;
            }
            std::unique_ptr<void, decltype(&std::free)> holder(out, &std::free);
            return decodeImage({static_cast<const std::uint8_t*>(out), size});
        }
        // Arquivo ao lado do .gltf (a URI pode ter %20 etc.).
        std::string uri = image.uri;
        cgltf_decode_uri(uri.data());
        uri.resize(std::strlen(uri.c_str()));
        const auto bytes = readFile(
            directory_ / std::filesystem::path(reinterpret_cast<const char8_t*>(uri.c_str())));
        if (!bytes) {
            return std::nullopt;
        }
        return decodeImage(*bytes);
    }

    MaterialData readMaterial(const cgltf_material& source) {
        MaterialData m;
        m.name = source.name ? source.name : "";
        if (source.has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness& pbr = source.pbr_metallic_roughness;
            m.baseColor = glm::make_vec4(pbr.base_color_factor);
            m.metallic = pbr.metallic_factor;
            m.roughness = pbr.roughness_factor;
            m.baseColorTexture = imageFor(pbr.base_color_texture, true);
            m.metallicRoughnessTexture = imageFor(pbr.metallic_roughness_texture, false);
        } else {
            m.metallic = 0.0f;
            m.roughness = 0.8f;
        }
        m.emissive = glm::make_vec3(source.emissive_factor);
        if (source.has_emissive_strength) {
            m.emissive *= source.emissive_strength.emissive_strength;
        }
        m.emissiveTexture = imageFor(source.emissive_texture, true);
        m.normalTexture = imageFor(source.normal_texture, false);
        m.normalScale = source.normal_texture.scale;
        m.occlusionTexture = imageFor(source.occlusion_texture, false);
        m.occlusionStrength = source.occlusion_texture.scale;
        m.doubleSided = source.double_sided;
        m.alphaCutoff = source.alpha_cutoff;
        m.alphaMode = source.alpha_mode == cgltf_alpha_mode_mask    ? AlphaMode::Mask
                      : source.alpha_mode == cgltf_alpha_mode_blend ? AlphaMode::Blend
                                                                    : AlphaMode::Opaque;
        return m;
    }

    void visit(const cgltf_node* node) {
        if (node->mesh) {
            // Malha com skin: os vértices ficam no espaço da ligação e o glTF manda ignorar
            // a transformação do nó (quem posiciona são as juntas).
            const bool skinned = skin_ && node->skin == skin_;
            float world[16];
            cgltf_node_transform_world(node, world);
            addMesh(*node->mesh, glm::make_mat4(world), skinned);
        }
        for (cgltf_size i = 0; i < node->children_count; ++i) {
            visit(node->children[i]);
        }
    }

    void addMesh(const cgltf_mesh& mesh, const glm::mat4& nodeWorld, bool skinNode) {
        for (cgltf_size p = 0; p < mesh.primitives_count; ++p) {
            const cgltf_primitive& primitive = mesh.primitives[p];
            if (primitive.type != cgltf_primitive_type_triangles) {
                continue;
            }
            const cgltf_accessor* positions = nullptr;
            const cgltf_accessor* normals = nullptr;
            const cgltf_accessor* uvs = nullptr;
            const cgltf_accessor* tangents = nullptr;
            const cgltf_accessor* joints = nullptr;
            const cgltf_accessor* weights = nullptr;
            for (cgltf_size a = 0; a < primitive.attributes_count; ++a) {
                const cgltf_attribute& attribute = primitive.attributes[a];
                switch (attribute.type) {
                case cgltf_attribute_type_position: positions = attribute.data; break;
                case cgltf_attribute_type_normal:   normals = attribute.data; break;
                case cgltf_attribute_type_tangent:  tangents = attribute.data; break;
                case cgltf_attribute_type_joints:
                    if (attribute.index == 0) {
                        joints = attribute.data;
                    }
                    break;
                case cgltf_attribute_type_weights:
                    if (attribute.index == 0) {
                        weights = attribute.data;
                    }
                    break;
                case cgltf_attribute_type_texcoord:
                    if (attribute.index == 0) {
                        uvs = attribute.data;
                    }
                    break;
                default: break;
                }
            }
            if (!positions || positions->count == 0) {
                continue;
            }
            // Com skin (e os atributos de juntas), os vértices ficam como no arquivo; sem
            // isso, a primitiva é estática e recebe a transformação do nó.
            const bool skinned = skinNode && joints && weights && joints->count == positions->count &&
                                 weights->count == positions->count;
            const glm::mat4 transform = skinned ? glm::mat4(1.0f) : axes::yUpToZUp() * nodeWorld;
            const glm::mat3 linear{transform};
            const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));
            const bool mirrored = glm::determinant(linear) < 0.0f;

            ModelPart part;
            part.material = primitive.material
                                ? static_cast<int>(cgltf_material_index(data_, primitive.material))
                                : -1;
            MeshData& out = part.mesh;
            out.vertices.resize(positions->count);
            for (cgltf_size v = 0; v < positions->count; ++v) {
                Vertex& vertex = out.vertices[v];
                float value[4] = {0, 0, 0, 1};
                cgltf_accessor_read_float(positions, v, value, 3);
                vertex.position = glm::vec3(transform * glm::vec4(glm::make_vec3(value), 1.0f));
                if (normals) {
                    cgltf_accessor_read_float(normals, v, value, 3);
                    vertex.normal = glm::normalize(normalMatrix * glm::make_vec3(value));
                }
                if (uvs) {
                    cgltf_accessor_read_float(uvs, v, value, 2);
                    vertex.uv = {value[0], value[1]};
                } else {
                    vertex.uv = glm::vec2(0.0f);
                }
                if (tangents) {
                    cgltf_accessor_read_float(tangents, v, value, 4);
                    const glm::vec3 t = glm::normalize(linear * glm::make_vec3(value));
                    vertex.tangent = glm::vec4(t, (mirrored ? -1.0f : 1.0f) * value[3]);
                }
            }

            if (skinned) {
                part.joints.resize(positions->count);
                part.weights.resize(positions->count);
                const auto jointCount = static_cast<std::uint32_t>(skin_->joints_count);
                for (cgltf_size v = 0; v < positions->count; ++v) {
                    cgltf_uint j[4] = {0, 0, 0, 0};
                    float w[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(joints, v, j, 4);
                    cgltf_accessor_read_float(weights, v, w, 4);
                    glm::vec4 weight = glm::make_vec4(w);
                    for (int i = 0; i < 4; ++i) {
                        if (j[i] >= jointCount) {
                            j[i] = 0;
                            weight[i] = 0.0f; // índice inválido: ignora a influência
                        }
                    }
                    const float sum = weight.x + weight.y + weight.z + weight.w;
                    part.weights[v] = sum > 1e-6f ? weight / sum : glm::vec4(1, 0, 0, 0);
                    part.joints[v] = glm::uvec4(j[0], j[1], j[2], j[3]);
                }
            }

            if (primitive.indices) {
                out.indices.resize(primitive.indices->count);
                for (cgltf_size i = 0; i < primitive.indices->count; ++i) {
                    out.indices[i] = static_cast<std::uint32_t>(
                        cgltf_accessor_read_index(primitive.indices, i));
                }
            } else {
                out.indices.resize(positions->count);
                for (cgltf_size i = 0; i < positions->count; ++i) {
                    out.indices[i] = static_cast<std::uint32_t>(i);
                }
            }
            out.indices.resize(out.indices.size() / 3 * 3);
            if (mirrored) {
                for (std::size_t i = 0; i < out.indices.size(); i += 3) {
                    std::swap(out.indices[i + 1], out.indices[i + 2]);
                }
            }
            if (out.indices.empty()) {
                continue;
            }
            if (!normals) {
                computeNormals(out);
            }
            if (!tangents) {
                computeTangents(out);
            }
            model_->parts.push_back(std::move(part));
        }
    }

    cgltf_data* data_;
    std::filesystem::path directory_;
    ModelData* model_ = nullptr;
    std::unordered_map<const cgltf_image*, int> images_;
    const cgltf_skin* skin_ = nullptr;
    std::unordered_map<const cgltf_node*, int> jointIndex_;
};

} // namespace

bool isModelFile(const std::filesystem::path& path) {
    const std::string ext = lowerExtension(path);
    return ext == ".gltf" || ext == ".glb";
}

bool isImageFile(const std::filesystem::path& path) {
    const std::string ext = lowerExtension(path);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp";
}

std::optional<ImageData> decodeImage(std::span<const std::uint8_t> bytes, std::string* error) {
    if (bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        setError(error, "imagem vazia ou grande demais");
        return std::nullopt;
    }
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width,
                                            &height, &channels, 4);
    if (!pixels) {
        setError(error, std::string("imagem inválida: ") + stbi_failure_reason());
        return std::nullopt;
    }
    ImageData image;
    image.width = static_cast<std::uint32_t>(width);
    image.height = static_cast<std::uint32_t>(height);
    image.pixels.assign(pixels, pixels + static_cast<std::size_t>(width) *
                                             static_cast<std::size_t>(height) * 4);
    stbi_image_free(pixels);
    return image;
}

std::optional<ModelData> loadModel(const std::filesystem::path& path, std::string* error) {
    if (!isModelFile(path)) {
        setError(error, "formato de modelo não suportado (use .gltf ou .glb)");
        return std::nullopt;
    }
    const std::string file = path.string();
    cgltf_options options{};
    cgltf_data* raw = nullptr;
    cgltf_result result = cgltf_parse_file(&options, file.c_str(), &raw);
    std::unique_ptr<cgltf_data, GltfDeleter> data(raw);
    if (result == cgltf_result_success) {
        result = cgltf_load_buffers(&options, data.get(), file.c_str());
    }
    if (result == cgltf_result_success) {
        result = cgltf_validate(data.get());
    }
    if (result != cgltf_result_success) {
        setError(error, resultText(result));
        return std::nullopt;
    }

    ModelData model;
    GltfImporter importer(data.get(), path.parent_path());
    if (!importer.run(model, error)) {
        return std::nullopt;
    }
    return model;
}

} // namespace izi
