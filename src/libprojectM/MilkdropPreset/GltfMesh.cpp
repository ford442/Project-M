#include "GltfMesh.hpp"

#include <cgltf.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <utility>

namespace libprojectM {
namespace MilkdropPreset {

namespace {

/// cgltf aligns what it reads from a buffer by the component's size, 4 bytes at most.
constexpr size_t BufferAlignment = 4;

/**
 * @brief The parser's memory: malloc() with a limit, since the file says how much it wants.
 */
class ParserMemory
{
public:
    [[nodiscard]] auto Options() -> cgltf_options
    {
        cgltf_options options{};
        options.memory.alloc_func = &Allocate;
        options.memory.free_func = &Free;
        options.memory.user_data = this;
        return options;
    }

private:
    /// In front of every block; as large as the strictest alignment, which the block keeps.
    struct alignas(std::max_align_t) Header {
        size_t size;
    };

    static auto Allocate(void* user, cgltf_size size) -> void*
    {
        auto& memory = *static_cast<ParserMemory*>(user);
        if (size > MaxBytes - memory.m_used)
        {
            return nullptr;
        }
        auto* header = static_cast<Header*>(std::malloc(sizeof(Header) + size)); // NOLINT(cppcoreguidelines-no-malloc)
        if (header == nullptr)
        {
            return nullptr;
        }
        header->size = size;
        memory.m_used += size;
        return header + 1;
    }

    static void Free(void* user, void* block)
    {
        if (block == nullptr)
        {
            return;
        }
        auto* header = static_cast<Header*>(block) - 1;
        static_cast<ParserMemory*>(user)->m_used -= header->size;
        std::free(header); // NOLINT(cppcoreguidelines-no-malloc)
    }

    static constexpr size_t MaxBytes = GltfMesh::MaxParserBytes;
    size_t m_used{};
};

using Document = std::unique_ptr<cgltf_data, decltype(&cgltf_free)>;

/// Whether [offset, offset + size) lies in [0, limit), without computing the sum.
constexpr auto InRange(size_t offset, size_t size, size_t limit) -> bool
{
    return offset <= limit && size <= limit - offset;
}

/**
 * @brief Checks one accessor's range and alignment, which cgltf reads through without looking.
 * @return What is wrong, or nullptr.
 */
auto CheckAccessor(const cgltf_accessor& accessor) -> const char*
{
    if (accessor.is_sparse != 0)
    {
        return "it has sparse accessors";
    }
    const size_t componentSize = cgltf_component_size(accessor.component_type);
    const size_t elementSize = cgltf_calc_size(accessor.type, accessor.component_type);
    if (componentSize == 0 || elementSize == 0 || accessor.count == 0)
    {
        return "an accessor has no type or no elements";
    }
    if (accessor.buffer_view == nullptr)
    {
        // All zeros, whatever the count says: no mesh needs one, and the count has no data behind it.
        return accessor.count > GltfMesh::MaxFileBytes ? "an accessor is too long" : nullptr;
    }

    const auto& view = *accessor.buffer_view;
    if (accessor.stride < elementSize || accessor.stride % componentSize != 0 || (view.offset + accessor.offset) % componentSize != 0)
    {
        return "an accessor is not aligned";
    }
    // count - 1 strides and one element: divide, so that nothing overflows.
    if (!InRange(accessor.offset, elementSize, view.size) || accessor.count - 1 > (view.size - accessor.offset - elementSize) / accessor.stride)
    {
        return "an accessor reaches past its buffer view";
    }
    return nullptr;
}

/**
 * @brief Checks everything cgltf_validate() and the readers take for granted.
 *
 * cgltf_validate() adds offsets, strides and sizes from the file without looking for overflow, and
 * reads indices through pointers it does not align.
 * @return What is wrong, or nullptr.
 */
auto CheckRanges(const cgltf_data& data) -> const char*
{
    for (const auto& buffer : std::span(data.buffers, data.buffers_count))
    {
        if (reinterpret_cast<uintptr_t>(buffer.data) % BufferAlignment != 0)
        {
            return "its binary chunk is not aligned";
        }
    }
    for (const auto& view : std::span(data.buffer_views, data.buffer_views_count))
    {
        if (view.has_meshopt_compression != 0)
        {
            return "it is compressed (meshopt)";
        }
        if (view.buffer == nullptr || view.buffer->data == nullptr)
        {
            return "a buffer has no data";
        }
        if (!InRange(view.offset, view.size, view.buffer->size))
        {
            return "a buffer view reaches past its buffer";
        }
    }
    for (const auto& accessor : std::span(data.accessors, data.accessors_count))
    {
        if (const auto* problem = CheckAccessor(accessor))
        {
            return problem;
        }
    }

    // cgltf_validate() reads the indices of every primitive, and any number of them can share one accessor.
    size_t indices{0};
    for (const auto& mesh : std::span(data.meshes, data.meshes_count))
    {
        for (const auto& primitive : std::span(mesh.primitives, mesh.primitives_count))
        {
            if (primitive.has_draco_mesh_compression != 0)
            {
                return "it is compressed (Draco)";
            }
            if (primitive.indices == nullptr)
            {
                continue;
            }
            const auto type = primitive.indices->component_type;
            if (primitive.indices->type != cgltf_type_scalar || primitive.indices->buffer_view == nullptr ||
                (type != cgltf_component_type_r_8u && type != cgltf_component_type_r_16u && type != cgltf_component_type_r_32u))
            {
                return "a primitive's indices are not unsigned integers";
            }
            indices += primitive.indices->count;
            if (indices > GltfMesh::MaxFileBytes)
            {
                return "it has too many indices";
            }
        }
    }
    return nullptr;
}

/// A float attribute of @a components per vertex, or empty if the primitive has none that fits.
auto ReadAttribute(const cgltf_primitive& primitive, cgltf_attribute_type type, cgltf_type expected, size_t count) -> std::vector<float>
{
    const auto* accessor = cgltf_find_accessor(&primitive, type, 0);
    if (accessor == nullptr || accessor->type != expected || accessor->count != count)
    {
        return {};
    }
    std::vector<float> values(count * cgltf_num_components(expected));
    if (cgltf_accessor_unpack_floats(accessor, values.data(), values.size()) != values.size())
    {
        return {};
    }
    return values;
}

/// A linear color factor as the feedback image stores colors.
auto DisplayColor(const cgltf_material* material) -> std::array<float, 3>
{
    std::array<float, 3> color{1.0F, 1.0F, 1.0F};
    if (material != nullptr && material->has_pbr_metallic_roughness != 0)
    {
        for (size_t channel = 0; channel < color.size(); channel++)
        {
            const float factor = material->pbr_metallic_roughness.base_color_factor[channel];
            color.at(channel) = factor > 0.0F ? std::pow(std::min(factor, 1.0F), 1.0F / 2.2F) : 0.0F;
        }
    }
    return color;
}

auto Normalized(const glm::vec3& vector) -> glm::vec3
{
    // Scaled by the largest component first: a tiny triangle's cross product squares to 0.
    const float largest = std::max({std::abs(vector.x), std::abs(vector.y), std::abs(vector.z)});
    // The sum too: whether std::max() returns a NaN depends on which component it is in.
    if (!(largest > 0.0F) || !std::isfinite(largest) || std::isnan(vector.x + vector.y + vector.z))
    {
        return {0.0F, 0.0F, 1.0F};
    }
    return glm::normalize(vector / largest);
}

/// Whether a transform mirrors: triangles then wind the other way.
auto Mirrors(const glm::mat4& transform) -> bool
{
    return glm::determinant(glm::mat3(transform)) < 0.0F;
}

/// The matrix normals transform with, up to scale: the cofactors, which a flattening matrix has too.
auto NormalMatrix(const glm::mat4& transform) -> glm::mat3
{
    const glm::vec3 x(transform[0]);
    const glm::vec3 y(transform[1]);
    const glm::vec3 z(transform[2]);
    const glm::mat3 cofactors(glm::cross(y, z), glm::cross(z, x), glm::cross(x, y));
    return Mirrors(transform) ? -cofactors : cofactors;
}

/**
 * @brief Appends one primitive, placed by @a transform.
 * @return What is wrong, or nullptr.
 */
auto AppendPrimitive(const cgltf_primitive& primitive, const glm::mat4& transform, GltfMesh& mesh) -> const char*
{
    const auto* positionAccessor = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    if (primitive.type != cgltf_primitive_type_triangles || positionAccessor == nullptr)
    {
        return nullptr;
    }

    const size_t vertexCount = positionAccessor->count;
    const size_t indexCount = primitive.indices != nullptr ? primitive.indices->count : vertexCount;
    if (vertexCount > GltfMesh::MaxVertices - mesh.vertices.size())
    {
        return "it has more than 65536 vertices";
    }
    if (indexCount > GltfMesh::MaxIndices - mesh.indices.size())
    {
        return "it has more than 131072 triangles";
    }

    const auto positions = ReadAttribute(primitive, cgltf_attribute_type_position, cgltf_type_vec3, vertexCount);
    if (positions.empty())
    {
        return "a primitive's positions are not three numbers each";
    }
    const auto normals = ReadAttribute(primitive, cgltf_attribute_type_normal, cgltf_type_vec3, vertexCount);
    const auto texCoords = ReadAttribute(primitive, cgltf_attribute_type_texcoord, cgltf_type_vec2, vertexCount);

    std::vector<uint32_t> indices(indexCount);
    if (primitive.indices == nullptr)
    {
        for (size_t index = 0; index < indexCount; index++)
        {
            indices[index] = static_cast<uint32_t>(index);
        }
    }
    else if (cgltf_accessor_unpack_indices(primitive.indices, indices.data(), sizeof(uint32_t), indexCount) != indexCount)
    {
        return "a primitive's indices cannot be read";
    }
    if (std::any_of(indices.begin(), indices.end(), [vertexCount](uint32_t index) { return index >= vertexCount; }))
    {
        return "an index is past the last vertex";
    }
    indices.resize(indexCount - indexCount % 3);

    const auto color = DisplayColor(primitive.material);
    const auto normalMatrix = NormalMatrix(transform);
    const auto vertexAt = [&](size_t index) {
        GltfMesh::Vertex vertex;
        const glm::vec4 position = transform * glm::vec4(positions[index * 3], positions[index * 3 + 1], positions[index * 3 + 2], 1.0F);
        vertex.position = {position.x, position.y, position.z};
        if (!normals.empty())
        {
            const auto normal = Normalized(normalMatrix * Normalized({normals[index * 3], normals[index * 3 + 1], normals[index * 3 + 2]}));
            vertex.normal = {normal.x, normal.y, normal.z};
        }
        if (!texCoords.empty() && std::isfinite(texCoords[index * 2]) && std::isfinite(texCoords[index * 2 + 1]))
        {
            vertex.texCoord = {texCoords[index * 2], texCoords[index * 2 + 1]};
        }
        vertex.color = color;
        return vertex;
    };

    const size_t base = mesh.vertices.size();
    if (!normals.empty())
    {
        for (size_t index = 0; index < vertexCount; index++)
        {
            mesh.vertices.push_back(vertexAt(index));
        }
        for (const auto index : indices)
        {
            mesh.indices.push_back(static_cast<uint32_t>(base + index));
        }
        return nullptr;
    }

    // Without normals glTF asks for flat shading: every triangle gets vertices of its own.
    if (indices.size() > GltfMesh::MaxVertices - base)
    {
        return "it has no normals and more than 65536 triangle corners";
    }
    for (size_t corner = 0; corner < indices.size(); corner += 3)
    {
        std::array<GltfMesh::Vertex, 3> triangle{vertexAt(indices[corner]), vertexAt(indices[corner + 1]), vertexAt(indices[corner + 2])};
        const auto a = glm::make_vec3(triangle[0].position.data());
        const auto b = glm::make_vec3(triangle[1].position.data());
        const auto c = glm::make_vec3(triangle[2].position.data());
        const auto normal = Normalized(Mirrors(transform) ? glm::cross(c - a, b - a) : glm::cross(b - a, c - a));
        for (auto& vertex : triangle)
        {
            vertex.normal = {normal.x, normal.y, normal.z};
            mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
            mesh.vertices.push_back(vertex);
        }
    }
    return nullptr;
}

/**
 * @brief Appends every mesh the default scene places; without scenes, every root node's; without
 *        nodes, every mesh.
 */
auto AppendScene(const cgltf_data& data, GltfMesh& mesh) -> const char*
{
    size_t parts{0};
    const auto appendMesh = [&](const cgltf_mesh& source, const glm::mat4& transform) -> const char* {
        for (const auto& primitive : std::span(source.primitives, source.primitives_count))
        {
            if (++parts > GltfMesh::MaxParts)
            {
                return "it draws more than 1024 primitives";
            }
            if (const auto* problem = AppendPrimitive(primitive, transform, mesh))
            {
                return problem;
            }
        }
        return nullptr;
    };

    if (data.nodes_count == 0)
    {
        for (const auto& source : std::span(data.meshes, data.meshes_count))
        {
            if (const auto* problem = appendMesh(source, glm::mat4(1.0F)))
            {
                return problem;
            }
        }
        return nullptr;
    }

    // From the last to the first, so that the parts come out in the file's order.
    std::vector<std::pair<const cgltf_node*, glm::mat4>> pending;
    const auto* scene = data.scene != nullptr ? data.scene : (data.scenes_count > 0 ? data.scenes : nullptr);
    if (scene != nullptr)
    {
        for (size_t index = scene->nodes_count; index > 0; index--)
        {
            pending.emplace_back(scene->nodes[index - 1], glm::mat4(1.0F));
        }
    }
    else
    {
        for (size_t index = data.nodes_count; index > 0; index--)
        {
            if (data.nodes[index - 1].parent == nullptr)
            {
                pending.emplace_back(&data.nodes[index - 1], glm::mat4(1.0F));
            }
        }
    }

    // A node is in one place only: visiting more than there are means the file has a loop or names one twice.
    size_t visited{0};
    while (!pending.empty())
    {
        const auto [node, parentTransform] = pending.back();
        pending.pop_back();
        if (++visited > data.nodes_count)
        {
            return "its nodes are not a tree";
        }
        glm::mat4 local(1.0F);
        cgltf_node_transform_local(node, glm::value_ptr(local));
        const auto transform = parentTransform * local;
        if (node->mesh != nullptr)
        {
            if (const auto* problem = appendMesh(*node->mesh, transform))
            {
                return problem;
            }
        }
        for (size_t index = node->children_count; index > 0; index--)
        {
            pending.emplace_back(node->children[index - 1], transform);
        }
    }
    return nullptr;
}

/**
 * @brief Moves the mesh's bounding box to the origin and scales the mesh into the unit sphere.
 */
auto FitUnitSphere(GltfMesh& mesh) -> const char*
{
    if (mesh.indices.empty())
    {
        return "it has no triangles";
    }

    // In double precision, where the square of the largest float is a number.
    glm::dvec3 low(std::numeric_limits<double>::max());
    glm::dvec3 high(std::numeric_limits<double>::lowest());
    for (const auto& vertex : mesh.vertices)
    {
        const glm::dvec3 position(vertex.position[0], vertex.position[1], vertex.position[2]);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
        {
            return "a vertex is not a finite number";
        }
        low = glm::min(low, position);
        high = glm::max(high, position);
    }
    const auto center = (low + high) * 0.5;
    double radius = 0.0;
    for (const auto& vertex : mesh.vertices)
    {
        radius = std::max(radius, glm::length(glm::dvec3(vertex.position[0], vertex.position[1], vertex.position[2]) - center));
    }
    if (!(radius > 0.0))
    {
        return "all its vertices are in one point";
    }
    for (auto& vertex : mesh.vertices)
    {
        const auto position = (glm::dvec3(vertex.position[0], vertex.position[1], vertex.position[2]) - center) / radius;
        vertex.position = {static_cast<float>(position.x), static_cast<float>(position.y), static_cast<float>(position.z)};
    }
    return nullptr;
}

} // namespace

auto GltfMesh::Parse(const std::vector<uint8_t>& file, std::string& error) -> std::optional<GltfMesh>
{
    const auto refuse = [&error](const char* reason) {
        error = reason;
        return std::nullopt;
    };
    if (file.size() > MaxFileBytes)
    {
        return refuse("it is larger than 16 MiB");
    }

    ParserMemory memory;
    const auto options = memory.Options();
    cgltf_data* parsed{nullptr};
    if (cgltf_parse(&options, file.data(), file.size(), &parsed) != cgltf_result_success)
    {
        return refuse("it is not a glTF 2.0 file");
    }
    const Document data(parsed, &cgltf_free);

    // No path: only the binary chunk and data URIs, never another file.
    if (cgltf_load_buffers(&options, data.get(), nullptr) != cgltf_result_success)
    {
        return refuse("its buffers are missing, too large or in other files (only .glb and embedded data are read)");
    }
    if (const auto* problem = CheckRanges(*data))
    {
        return refuse(problem);
    }
    if (cgltf_validate(data.get()) != cgltf_result_success)
    {
        return refuse("it is not valid glTF");
    }

    GltfMesh mesh;
    const auto* problem = AppendScene(*data, mesh);
    if (problem == nullptr)
    {
        problem = FitUnitSphere(mesh);
    }
    if (problem != nullptr)
    {
        return refuse(problem);
    }
    return mesh;
}

auto GltfMesh::Load(const std::string& path, std::string& error) -> std::optional<GltfMesh>
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        error = "it cannot be opened";
        return std::nullopt;
    }
    // One byte more than allowed, so that Parse() sees that a file is too large.
    std::vector<uint8_t> file;
    std::array<char, 65536> chunk{};
    while (file.size() <= MaxFileBytes && (stream.read(chunk.data(), chunk.size()) || stream.gcount() > 0))
    {
        file.insert(file.end(), chunk.begin(), chunk.begin() + stream.gcount());
    }
    return Parse(file, error);
}

} // namespace MilkdropPreset
} // namespace libprojectM
