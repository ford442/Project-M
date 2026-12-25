/**
 * @file GltfMeshTest.cpp
 * @brief Reading glTF files for [pm_ext] mesh layers (#417 phase 3): what comes out, and that a file
 *        that lies about its sizes is refused. tests/fuzz/fuzz_gltf_mesh.cpp looks for the rest.
 */

#include <MilkdropPreset/GltfMesh.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using libprojectM::MilkdropPreset::GltfMesh;

namespace {

void AppendBytes(std::vector<uint8_t>& bytes, const void* data, size_t size)
{
    const auto* first = static_cast<const uint8_t*>(data);
    bytes.insert(bytes.end(), first, first + size);
}

/** @brief A GLB file. The JSON is padded with blanks and the chunk with zeros, as the format asks. */
auto Glb(std::string json, std::vector<uint8_t> binary) -> std::vector<uint8_t>
{
    json.resize((json.size() + 3) / 4 * 4, ' ');
    binary.resize((binary.size() + 3) / 4 * 4);
    const std::array<uint32_t, 5> head{0x46546C67U, 2U, static_cast<uint32_t>(28 + json.size() + binary.size()), static_cast<uint32_t>(json.size()), 0x4E4F534AU};
    const std::array<uint32_t, 2> chunk{static_cast<uint32_t>(binary.size()), 0x004E4942U};
    std::vector<uint8_t> file;
    AppendBytes(file, head.data(), sizeof(head));
    AppendBytes(file, json.data(), json.size());
    AppendBytes(file, chunk.data(), sizeof(chunk));
    AppendBytes(file, binary.data(), binary.size());
    return file;
}

auto Replaced(std::string text, const std::string& from, const std::string& to) -> std::string
{
    const auto position = text.find(from);
    EXPECT_NE(position, std::string::npos) << from;
    return position == std::string::npos ? text : text.replace(position, from.size(), to);
}

/** @brief One triangle without normals: (0,0,0), (2,0,0), (0,2,0), indices 0 1 2 as 16-bit numbers. */
const std::string TriangleJson =
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
    R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[1,0,0.5,1]}}],)"
    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
    R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[2,2,0]},)"
    R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)"
    R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],)"
    R"("buffers":[{"byteLength":44}]})";

auto TriangleBinary(const std::array<uint16_t, 3>& indices = {0, 1, 2}, float x = 2.0F) -> std::vector<uint8_t>
{
    const std::array<float, 9> positions{0.0F, 0.0F, 0.0F, x, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F};
    std::vector<uint8_t> binary;
    AppendBytes(binary, positions.data(), sizeof(positions));
    AppendBytes(binary, indices.data(), sizeof(indices));
    return binary;
}

/** @brief Expects a file to be refused, for a reason that contains @p reason. */
void ExpectRefused(const std::vector<uint8_t>& file, const std::string& reason)
{
    std::string error;
    EXPECT_FALSE(GltfMesh::Parse(file, error).has_value());
    EXPECT_NE(error.find(reason), std::string::npos) << error;
}

void ExpectRefused(const std::string& from, const std::string& to, const std::string& reason)
{
    SCOPED_TRACE(to);
    ExpectRefused(Glb(Replaced(TriangleJson, from, to), TriangleBinary()), reason);
}

auto Length(const std::array<float, 3>& vector) -> float
{
    return std::sqrt(vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2]);
}

} // namespace

TEST(GltfMesh, TheTestCubeIsInTheUnitSphere)
{
    std::string error;
    const auto mesh = GltfMesh::Load(std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext/test-cube.glb", error);
    ASSERT_TRUE(mesh.has_value()) << error;
    ASSERT_EQ(mesh->vertices.size(), 24u);
    ASSERT_EQ(mesh->indices.size(), 36u);
    EXPECT_LT(*std::max_element(mesh->indices.begin(), mesh->indices.end()), 24u);
    for (const auto& vertex : mesh->vertices)
    {
        // Corners of a cube: all on the sphere, each normal along one axis and out of the cube.
        EXPECT_NEAR(Length(vertex.position), 1.0F, 1e-5F);
        EXPECT_NEAR(Length(vertex.normal), 1.0F, 1e-5F);
        const float outwards = vertex.position[0] * vertex.normal[0] + vertex.position[1] * vertex.normal[1] + vertex.position[2] * vertex.normal[2];
        EXPECT_NEAR(outwards, 1.0F / std::sqrt(3.0F), 1e-5F);
        EXPECT_NEAR(vertex.color[0], std::pow(0.8F, 1.0F / 2.2F), 1e-3F);
    }
}

TEST(GltfMesh, WithoutNormalsTrianglesAreFlat)
{
    std::string error;
    const auto mesh = GltfMesh::Parse(Glb(TriangleJson, TriangleBinary()), error);
    ASSERT_TRUE(mesh.has_value()) << error;
    ASSERT_EQ(mesh->vertices.size(), 3u);
    EXPECT_EQ(mesh->indices, (std::vector<uint32_t>{0, 1, 2}));
    // The box of the triangle is centred, its corners are on the sphere.
    const float corner = 1.0F / std::sqrt(2.0F);
    EXPECT_NEAR(mesh->vertices[0].position[0], -corner, 1e-5F);
    EXPECT_NEAR(mesh->vertices[1].position[0], corner, 1e-5F);
    EXPECT_NEAR(mesh->vertices[2].position[1], corner, 1e-5F);
    for (const auto& vertex : mesh->vertices)
    {
        EXPECT_NEAR(vertex.normal[2], 1.0F, 1e-6F);
        EXPECT_EQ(vertex.color, (std::array<float, 3>{1.0F, 0.0F, std::pow(0.5F, 1.0F / 2.2F)}));
    }
}

TEST(GltfMesh, NodesPlaceTheirMeshes)
{
    std::string error;
    // The parent moves its child, which mirrors x: the normal still points out of the front.
    const auto json = Replaced(Replaced(TriangleJson, R"("nodes":[{"mesh":0}])",
                                        R"("nodes":[{"children":[1,2],"translation":[10,0,0]},{"mesh":0,"scale":[-1,1,1]},{"mesh":0,"translation":[0,0,4.5e0]}])"),
                               R"("scene":0,)", "");
    const auto mesh = GltfMesh::Parse(Glb(json, TriangleBinary()), error);
    ASSERT_TRUE(mesh.has_value()) << error;
    ASSERT_EQ(mesh->vertices.size(), 6u);
    EXPECT_GT(mesh->vertices[0].position[0], mesh->vertices[1].position[0]);
    EXPECT_LT(mesh->vertices[3].position[0], mesh->vertices[4].position[0]);
    EXPECT_NEAR(mesh->vertices[0].normal[2], 1.0F, 1e-6F);
    EXPECT_NEAR(mesh->vertices[3].normal[2], 1.0F, 1e-6F);
    // x spans 8..12 and z 0..4.5, whatever unit that was: the ratio stays.
    const float width = mesh->vertices[4].position[0] - mesh->vertices[1].position[0];
    const float depth = mesh->vertices[3].position[2] - mesh->vertices[0].position[2];
    EXPECT_NEAR(depth / width, 4.5F / 4.0F, 1e-4F);
}

TEST(GltfMesh, EmbeddedDataIsRead)
{
    // The binary chunk as a data URI in a .gltf file: 44 bytes.
    const auto binary = [] {
        auto bytes = TriangleBinary();
        bytes.resize(44);
        return bytes;
    }();
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    for (size_t index = 0; index < binary.size(); index += 3)
    {
        uint32_t group{0};
        for (size_t byte = 0; byte < 3; byte++)
        {
            group = group << 8U | (index + byte < binary.size() ? binary[index + byte] : 0U);
        }
        for (size_t digit = 0; digit < 4; digit++)
        {
            encoded += index + digit > binary.size() ? '=' : alphabet[group >> (18U - 6U * digit) & 63U];
        }
    }
    const auto json = Replaced(TriangleJson, R"({"byteLength":44})", R"({"byteLength":44,"uri":"data:application/octet-stream;base64,)" + encoded + R"("})");
    std::string error;
    const auto mesh = GltfMesh::Parse({json.begin(), json.end()}, error);
    ASSERT_TRUE(mesh.has_value()) << error;
    EXPECT_EQ(mesh->vertices.size(), 3u);

    // A buffer that says it is larger than anything the parser may hold.
    const auto huge = Replaced(json, R"("byteLength":44,"uri")", R"("byteLength":999999999999,"uri")");
    ExpectRefused({huge.begin(), huge.end()}, "buffers");
}

TEST(GltfMesh, OtherFilesAreNeverOpened)
{
    // The test's own cube, so that the name exists: next to the file, absolute and as an URL.
    for (const std::string& name : {std::string("test-cube.glb"), std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext/test-cube.glb", std::string("https://example.com/a.bin")})
    {
        const auto json = Replaced(TriangleJson, R"({"byteLength":44})", R"({"byteLength":44,"uri":")" + name + R"("})");
        ExpectRefused({json.begin(), json.end()}, "in other files");
    }
}

TEST(GltfMesh, RangesAreChecked)
{
    // Buffer views and accessors past their end, with and without an overflow of the sum.
    ExpectRefused(R"("byteOffset":0,"byteLength":36)", R"("byteOffset":12,"byteLength":32)", "accessor reaches past");
    ExpectRefused(R"("byteOffset":0,"byteLength":36)", R"("byteOffset":0,"byteLength":48)", "buffer view reaches past");
    ExpectRefused(R"("byteOffset":0,"byteLength":36)", R"("byteOffset":9223372036854775804,"byteLength":36)", "buffer view reaches past");
    ExpectRefused(R"("byteOffset":0,"byteLength":36)", R"("byteOffset":36,"byteLength":9223372036854775804)", "buffer view reaches past");
    ExpectRefused(R"("componentType":5126,"count":3)", R"("componentType":5126,"count":4)", "accessor reaches past");
    ExpectRefused(R"("componentType":5126,"count":3)", R"("componentType":5126,"count":1537228672809129302)", "accessor reaches past");
    ExpectRefused(R"("componentType":5126,"count":3)", R"("componentType":5126,"count":0)", "no elements");
    ExpectRefused(R"("componentType":5126,"count":3)", R"("componentType":5126,"byteOffset":9223372036854775804,"count":3)", "accessor reaches past");
    // Misaligned.
    ExpectRefused(R"("byteOffset":36,"byteLength":6)", R"("byteOffset":35,"byteLength":6)", "not aligned");
    ExpectRefused(R"("byteOffset":0,"byteLength":36)", R"("byteOffset":0,"byteLength":36,"byteStride":13)", "not aligned");
    // A view into a buffer that is not in the file.
    ExpectRefused(R"([{"byteLength":44}])", R"([{"byteLength":4400}])", "buffers");
}

TEST(GltfMesh, IndicesAreChecked)
{
    ExpectRefused(Glb(TriangleJson, TriangleBinary({0, 1, 3})), "not valid"); // cgltf_validate()
    ExpectRefused(R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"})", R"({"bufferView":1,"componentType":5123,"count":1,"type":"VEC3"})", "indices");
    ExpectRefused(R"("componentType":5123)", R"("componentType":5122)", "indices");
}

TEST(GltfMesh, VerticesAreChecked)
{
    ExpectRefused(Glb(TriangleJson, TriangleBinary({0, 1, 2}, std::numeric_limits<float>::quiet_NaN())), "not a finite number");
    ExpectRefused(Glb(TriangleJson, TriangleBinary({0, 1, 2}, std::numeric_limits<float>::infinity())), "not a finite number");
    // One the transformation takes out of range.
    ExpectRefused(R"([{"mesh":0}])", R"([{"mesh":0,"scale":[3e38,3e38,3e38]}])", "not a finite number");
    ExpectRefused(R"([{"mesh":0}])", R"([{"mesh":0,"scale":[0,0,0]}])", "one point");
    ExpectRefused(R"("indices":1)", R"("indices":1,"mode":1)", "no triangles");
}

TEST(GltfMesh, NodesAreATree)
{
    ExpectRefused(R"("nodes":[{"mesh":0}])", R"("nodes":[{"mesh":0,"children":[1]},{"children":[0]}])", "");
    ExpectRefused(R"("nodes":[0])", R"("nodes":[0,0])", "");
}

TEST(GltfMesh, TheMeshIsNeverTooLarge)
{
    // One accessor that many nodes draw: a small file, a large mesh.
    std::string nodes = R"("nodes":[{"mesh":0})";
    std::string scene = R"("nodes":[0)";
    for (int node = 1; node < 1025; node++)
    {
        nodes += R"(,{"mesh":0})";
        scene += "," + std::to_string(node);
    }
    ExpectRefused(Glb(Replaced(Replaced(TriangleJson, R"("nodes":[{"mesh":0}])", nodes + "]"), R"("nodes":[0])", scene + "]"), TriangleBinary()), "1024 primitives");

    std::vector<uint8_t> binary(size_t{65537} * 12);
    const float two = 2.0F;
    std::memcpy(&binary[12], &two, sizeof(two));
    std::memcpy(&binary[28], &two, sizeof(two));
    auto json = Replaced(TriangleJson, R"("componentType":5126,"count":3)", R"("componentType":5126,"count":65537)");
    json = Replaced(json, R"("indices":1,)", "");
    json = Replaced(json, R"("byteLength":36)", R"("byteLength":)" + std::to_string(binary.size()));
    json = Replaced(json, R"([{"byteLength":44}])", R"([{"byteLength":)" + std::to_string(binary.size()) + "}]");
    ExpectRefused(Glb(json, binary), "65536 vertices");

    ExpectRefused(std::vector<uint8_t>(GltfMesh::MaxFileBytes + 1), "16 MiB");
}

TEST(GltfMesh, WhatIsNotReadIsRefusedOrLeftOut)
{
    ExpectRefused(R"("type":"VEC3","min")",
                  R"("type":"VEC3","sparse":{"count":1,"indices":{"bufferView":1,"componentType":5123},"values":{"bufferView":0}},"min")", "sparse");
    ExpectRefused(R"("byteLength":6})",
                  R"("byteLength":6,"extensions":{"EXT_meshopt_compression":{"buffer":0,"byteLength":6,"byteStride":2,"count":3,"mode":"TRIANGLES"}}})", "meshopt");
    ExpectRefused(R"("indices":1,)",
                  R"("indices":1,"extensions":{"KHR_draco_mesh_compression":{"bufferView":1,"attributes":{"POSITION":0}}},)", "Draco");
}

TEST(GltfMesh, GarbageIsRefused)
{
    ExpectRefused(std::vector<uint8_t>{}, "not a glTF");
    ExpectRefused(std::vector<uint8_t>(100, 'x'), "not a glTF");
    const auto file = Glb(TriangleJson, TriangleBinary());
    for (size_t size = 0; size < file.size(); size += 7)
    {
        std::string error;
        EXPECT_FALSE(GltfMesh::Parse({file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size)}, error).has_value()) << size;
        EXPECT_FALSE(error.empty());
    }
    std::string error;
    EXPECT_FALSE(GltfMesh::Load(std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext/no-such-file.glb", error).has_value());
    EXPECT_EQ(error, "it cannot be opened");
}
