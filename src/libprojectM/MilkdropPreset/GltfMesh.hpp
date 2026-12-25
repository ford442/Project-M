/**
 * @file GltfMesh.hpp
 * @brief Reads the triangles of a glTF 2.0 file for a [pm_ext] mesh layer.
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

/**
 * @brief The triangles of a .glb or .gltf file: every mesh its default scene places, in one list.
 *
 * The file is untrusted. It is parsed from memory only: buffers are the GLB binary chunk or base64
 * data URIs, and a file that names another one is refused. Every size is capped, and every range is
 * checked before cgltf reads through it.
 *
 * The mesh is moved and scaled into the unit sphere around the origin, so a preset does not depend
 * on the units or the origin its author modelled in.
 *
 * Left out: textures, vertex colors, skins, morph targets, animations, points and lines. Refused: sparse
 * accessors, Draco and meshopt compression.
 */
class GltfMesh
{
public:
    static constexpr size_t MaxFileBytes{size_t{16} * 1024 * 1024};   //!< The largest file read.
    static constexpr size_t MaxParserBytes{size_t{64} * 1024 * 1024}; //!< The most memory the parser may hold for one file.
    static constexpr size_t MaxVertices{65536};                       //!< Vertices of the resulting mesh.
    static constexpr size_t MaxIndices{size_t{3} * 131072};           //!< Indices of the resulting mesh.
    static constexpr size_t MaxParts{1024};                           //!< Primitives drawn, counting each node that places one.

    /**
     * @brief One vertex, as it is in the vertex buffer.
     */
    struct Vertex {
        std::array<float, 3> position{}; //!< Inside the unit sphere, y up.
        std::array<float, 3> normal{};   //!< Unit length.
        std::array<float, 2> texCoord{}; //!< TEXCOORD_0, v=0 at the image's top. 0,0 without one.
        std::array<float, 3> color{};    //!< The material's base color, display-encoded.
    };

    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices; //!< Three per triangle, all below vertices.size().

    /**
     * @brief Reads a glTF file's contents.
     * @param file The whole file.
     * @param[out] error Why it was refused.
     * @return The mesh, never empty, or nullopt.
     */
    static auto Parse(const std::vector<uint8_t>& file, std::string& error) -> std::optional<GltfMesh>;

    /**
     * @brief Parse() for a file on disk, at most MaxFileBytes of it.
     */
    static auto Load(const std::string& path, std::string& error) -> std::optional<GltfMesh>;
};

} // namespace MilkdropPreset
} // namespace libprojectM
