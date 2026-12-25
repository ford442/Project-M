// fuzz_gltf_mesh: the glTF files a preset's [pm_ext] mesh layers name (#417, docs/FUZZING.md).
//
// Input: a whole .glb or .gltf file. GltfMesh::Parse() reads it the way MeshLayers does. What it
// returns goes into a vertex and an index buffer unchecked, so the harness aborts if a mesh breaks
// a bound of docs/FUZZING.md "glTF meshes". cgltf reads through pointers it computes from the file's
// numbers, which is what ASan and UBSan are here for.
//
// Seeds: presets/tests/ext/*.glb and tests/fuzz/seeds/fuzz_gltf_mesh/. Dictionary: dictionaries/gltf.dict.

#include <MilkdropPreset/GltfMesh.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using libprojectM::MilkdropPreset::GltfMesh;

namespace {

void Require(bool condition, const char* what)
{
    if (!condition)
    {
        std::fprintf(stderr, "fuzz_gltf_mesh: bound violated: %s\n", what);
        std::abort();
    }
}

auto Length(const std::array<float, 3>& vector) -> double
{
    return std::sqrt(static_cast<double>(vector[0]) * vector[0] + static_cast<double>(vector[1]) * vector[1] + static_cast<double>(vector[2]) * vector[2]);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    std::string error;
    const auto mesh = GltfMesh::Parse({data, data + size}, error);
    if (!mesh)
    {
        Require(!error.empty(), "a refused file has a reason");
        return 0;
    }

    // Comparisons are written so that NaN fails them.
    Require(!mesh->vertices.empty() && mesh->vertices.size() <= GltfMesh::MaxVertices, "vertex count");
    Require(!mesh->indices.empty() && mesh->indices.size() <= GltfMesh::MaxIndices && mesh->indices.size() % 3 == 0, "index count");
    for (const auto& vertex : mesh->vertices)
    {
        Require(Length(vertex.position) <= 1.0001, "a position outside the unit sphere");
        Require(std::abs(Length(vertex.normal) - 1.0) <= 0.001, "a normal that is not of unit length");
        Require(std::isfinite(vertex.texCoord[0]) && std::isfinite(vertex.texCoord[1]), "a texture coordinate that is not finite");
        Require(std::all_of(vertex.color.begin(), vertex.color.end(), [](float channel) { return channel >= 0.0F && channel <= 1.0F; }), "a color outside 0..1");
    }
    Require(*std::max_element(mesh->indices.begin(), mesh->indices.end()) < mesh->vertices.size(), "an index past the last vertex");
    return 0;
}
