#pragma once

#include "Renderer/Color.hpp"
#include "Renderer/Point.hpp"
#include "Renderer/TextureUV.hpp"
#include "Renderer/VertexBuffer.hpp"
#include "Renderer/VertexBufferUsage.hpp"
#include "Renderer/VertexIndexArray.hpp"
#include "Renderer/VertexInput.hpp"

#include <cstdint>

namespace libprojectM {
namespace Renderer {

/**
 * @brief A 2D mesh class for drawing lines and polygons.
 *
 * It keeps separate buffers/streams for optional attributes like color and UV coordinates.
 *
 * Vertex attributes are always stored in the following location indices for use in vertex shaders:
 * - 0: Vertex position (2 elements, X/Y)
 * - 1: Color (4 elements, R/G/B/A)
 * - 2: U/V coordinate (2 elements, U/V)
 *
 * Attribute data is stored in individual buffers. When setting the buffers via their Set() methods,
 * the user has to make sure that all buffers have at least the same length as the main vertex buffer.
 *
 * Keep in mind that only 8 attribute arrays are guaranteed to be supported by the OpenGL / WebGL spec.
 *
 * The Mesh class always uses vertex indices to render, using indexed draws. If the index buffer is
 * empty on the first draw call, it will be populated with a 1:1 mapping of the vertex buffer. If
 * the vertex count changes, the caller has to make sure that the index array is updated accordingly.
 *
 * @note Pipeline() lists attributes 1 and 2 according to the attribute enable flags (attribute 1
 * per instance with SetConstantColor()). Additional
 * vertex buffers (SetVertexBuffer()) start at location 3, and the caller adds them to the pipeline.
 */
class Mesh
{
public:
    /**
     * Primitive assembly mode: points, lines, line strip or loop, triangles, triangle strip or fan.
     */
    using PrimitiveType = Device::PrimitiveType;

    /**
     * Constructor. Creates the mesh with a default rendering mode of PrimitiveType::Lines.
     */
    Mesh();

    /**
     * Constructor. Creates the mesh with a default rendering mode of PrimitiveType::Lines.
     * Allows setting the buffer usage hint for the internal buffers.
     * @param usage The buffer usage hint.
     */
    explicit Mesh(VertexBufferUsage usage);

    /**
     * Constructor. Creates the mesh with a default rendering mode of PrimitiveType::Lines.
     * Allows setting the buffer usage hint for the internal buffers and to specify the use
     * or color and texture coordinate attribute arrays.
     * @param usage The buffer usage hint.
     * @param useColor If true, the color attribute array will be enabled by default.
     * @param useTextureUVs If true, the texture coordinate attribute array will be enabled by default.
     */
    Mesh(VertexBufferUsage usage, bool useColor, bool useTextureUVs);

    /**
     * Default destructor.
     */
    virtual ~Mesh() = default;

    /**
     * Returns the currently set primitive type which is rendered when calling Draw().
     * @return The currently set primitive type.
     */
    auto RenderPrimitiveType() const -> PrimitiveType
    {
        return m_primitiveType;
    }

    /**
     * Sets the primitive type to render when calling Draw().
     * @param primitiveType The new primitive type to render.
     */
    void SetRenderPrimitiveType(PrimitiveType primitiveType)
    {
        m_primitiveType = primitiveType;
    }

    /**
     * @brief A pipeline that draws this mesh with @a shader: the vertex layout of the attributes
     *        in use, the primitive type, and @a blend on every target.
     *
     * Draw() uses the topology of the current pipeline, so set this (or one built from it) first.
     * @param shader The program to draw with.
     * @param blend Blending of every colour target.
     * @return The description, for IRenderDevice::CreatePipeline() or Device::SetPipeline().
     */
    auto Pipeline(const class Shader& shader, const Device::BlendState& blend = {}) const -> Device::PipelineDesc;

    /**
     * Returns the current number of vertices in the vertex buffer.
     * @return The number of vertices in the vertex buffer.
     */
    auto VertexCount() const -> uint32_t
    {
        return m_vertices.Size();
    }

    /**
     * @brief Sets the size of all attribute buffers to the given count.
     * Only buffers enabled at the time of the call are resized to save memory. If a buffer is
     * enabled after calling this function, either resize it manually or call this function again.
     * @param vertexCount The new vertex count.
     */
    void SetVertexCount(uint32_t vertexCount);

    /**
     * Returns a constant reference to the vertex position buffer.
     * @return A constant reference to the internal vertex (position) buffer.
     */
    auto Vertices() const -> const VertexBuffer<Point>&
    {
        return m_vertices;
    }

    /**
     * Returns a reference to the vertex position buffer.
     * @return A writeable reference to the internal vertex (position) buffer.
     */
    auto Vertices() -> VertexBuffer<Point>&
    {
        return m_vertices;
    }

    /**
     * Returns a Point instance with the position of a vertex at the given index.
     * @throws std::out_of_range thrown if the index is out of range.
     * @param index The index of the vertex position to retrieve.
     * @return A constant reference to the vertex position at the given index.
     */
    auto Vertex(uint32_t index) const -> const Point&
    {
        return m_vertices[index];
    }

    /**
     * Returns a Point instance with the position of a vertex at the given index.
     * @throws std::out_of_range thrown if the index is out of range.
     * @param index The index of the vertex position to retrieve.
     * @return A writeable reference to the vertex position at the given index.
     */
    auto Vertex(uint32_t index) -> Point&
    {
        return m_vertices[index];
    }

    /**
     * Set a given vertex index to a new value.
     * @param index The index of the vertex to set.
     * @param vertex The new data to set at the given index.
     */
    void SetVertex(uint32_t index, const Point& vertex)
    {
        m_vertices[index] = vertex;
    }

    /**
     * Returns a constant reference to the internal color buffer.
     * @return A constant reference to the internal color buffer.
     */
    auto Colors() const -> const VertexBuffer<Color>&
    {
        return m_colors;
    }

    /**
     * Returns a reference to the internal color buffer.
     * @return A writeable reference to the internal color buffer.
     */
    auto Colors() -> VertexBuffer<Color>&
    {
        return m_colors;
    }

    /**
     * Returns a Color instance with the RGBA color of a vertex at the given index.
     * @throws std::out_of_range thrown if the index is out of range.
     * @param index The index of the vertex color to retrieve.
     * @return A constant reference to the vertex color at the given index.
     */
    auto Color(uint32_t index) const -> const Color&
    {
        return m_colors[index];
    }

    /**
     * Returns a Color instance with the RGBA color of a vertex at the given index.
     * @throws std::out_of_range thrown if the index is out of range.
     * @param index The index of the vertex color to retrieve.
     * @return A writeable reference to the vertex color at the given index.
     */
    auto Color(uint32_t index) -> class Color&
    {
        return m_colors[index];
    }

    /**
     * Returns whether the color attribute array (index 1) is enabled.
     * @return true if the color attribute array is enabled, false if not.
     */
    auto UseColor() const -> bool
    {
        return m_useColorAttributes;
    }

    /**
     * @brief Enables or disables the use of the color attribute array (index 1).
     * When enabling the array, the color buffer is resized to the size of the position buffer.
     * When disabling the array, the color buffer is cleared.
     * @note Disabling the color attribute array does NOT free any previously allocated GPU buffer memory.
     * @param useColor true to enable the color attribute array, false to disable it.
     */
    void SetUseColor(bool useColor);

    /**
     * @brief The color every vertex reads (attribute 1) in draws of a mesh without a color
     *        attribute array: the color buffer holds this one element and Pipeline() reads it
     *        per instance (Device::VertexLayout::AddInstanceBuffer()). Uploaded now.
     *
     * Ignored while the color attribute array is enabled; SetUseColor() forgets it. Call it before
     * Pipeline(): without it, a mesh without colors does not feed attribute 1 at all.
     * @param color The color of the whole draw.
     */
    void SetConstantColor(const class Color& color);

    /**
     * Set a given index to a new color value.
     * @param index The index of the vertex color to set.
     * @param color The new color data to set at the given index.
     */
    void SetColor(uint32_t index, const class Color& color)
    {
        m_colors[index] = color;
    }

    /**
     * Returns a constant reference to the internal texture coordinates buffer.
     * @return A constant reference to the internal texture coordinates buffer.
     */
    auto UVs() const -> const VertexBuffer<TextureUV>&
    {
        return m_textureUVs;
    }

    /**
     * Returns a reference to the internal texture coordinates buffer.
     * @return A writeable reference to the internal texture coordinates buffer.
     */
    auto UVs() -> VertexBuffer<TextureUV>&
    {
        return m_textureUVs;
    }

    /**
     * Returns a TextureUV instance with the texture coordinates of a vertex at the given index.
     * @throws std::out_of_range thrown if the index is out of range.
     * @param index The index of the vertex texture coordinates to retrieve.
     * @return A constant reference to the vertex texture coordinates at the given index.
     */
    auto UV(uint32_t index) const -> const TextureUV&
    {
        return m_textureUVs[index];
    }

    /**
     * Returns a TextureUV instance with the texture coordinates of a vertex at the given index.
     * @throws std::out_of_range thrown if the index is out of range.
     * @param index The index of the vertex texture coordinates to retrieve.
     * @return A writeable reference to the vertex texture coordinates at the given index.
     */
    auto UV(uint32_t index) -> TextureUV&
    {
        return m_textureUVs[index];
    }

    /**
     * Set a given index to new texture coordinates.
     * @param index The index of the vertex texture coordinates to set.
     * @param uvs The new texture coordinates data to set at the given index.
     */
    void SetUV(uint32_t index, const TextureUV& uvs)
    {
        m_textureUVs[index] = uvs;
    }

    /**
     * Returns whether the texture coordinates attribute array (index 2) is enabled.
     * @return true if the texture coordinates attribute array is enabled, false if not.
     */
    auto UseUV() const -> bool
    {
        return m_useUVAttributes;
    }

    /**
     * @brief Enables or disables the use of the texture coordinates attribute array (index 2).
     * When enabling the array, the texture coordinates buffer is resized to the size of the position buffer.
     * When disabling the array, the texture coordinates buffer is cleared.
     * @note Disabling the texture coordinates attribute array does NOT free any previously allocated GPU buffer memory.
     * @param useUV true to enable the texture coordinates attribute array, false to disable it.
     */
    void SetUseUV(bool useUV);

    /**
     * Returns a reference to the vertex index buffer.
     * @return A writeable reference to the vertex index buffer.
     */
    auto Indices() -> VertexIndexArray&;

    /**
     * Returns a constant reference to the vertex index buffer.
     * @return A constant reference to the vertex index buffer.
     */
    auto Indices() const -> const VertexIndexArray&;

    /**
     * @brief Makes an additional vertex buffer the mesh's input for attribute @a location
     *        (3 or higher). Its layout goes into the pipeline (Device::VertexLayout::AddBuffer()).
     */
    void SetVertexBuffer(uint8_t location, Device::BufferHandle buffer);

    /**
     * @brief Updates the data all enabled buffers, sending it to the GPU.
     * Calling this method is required to render any changed vertex data. As long
     * as Update() is not called, Draw() will always draw the same geometry.
     */
    void Update();

    /**
     * @brief Draws the current geometry stored in the GPU.
     * If this method is called with an empty vertex index buffer, the index buffer is filled with
     * a continuous 1:1 mapping to the vertex position buffer.
     * @note Before calling this method, the caller has to ensure that all buffers have the correct
     * length and were properly uploaded to the GPU by calling Update().
     */
    void Draw();

private:
    /**
     * Creates the vertex input of the internal buffers.
     */
    void Initialize();

    PrimitiveType m_primitiveType{PrimitiveType::Lines}; //!< Mesh render primitive type.

    bool m_useColorAttributes{false}; //!< If true, the color attribute array is enabled and populated.
    bool m_constantColor{false};      //!< Without the color array: m_colors holds SetConstantColor()'s one element.
    bool m_useUVAttributes{false};    //!< If true, the UV attribute array is enabled and populated.

    VertexBuffer<Point> m_vertices;       //!< The vertex coordinates.
    VertexBuffer<class Color> m_colors;   //!< Vertex color values.
    VertexBuffer<TextureUV> m_textureUVs; //!< Vertex texture coordinates.

    VertexIndexArray m_indices; //!< The vertex indices used for rendering.

    VertexInput m_vertexInput; //!< The buffers above (slots 0 to 2) and any SetVertexBuffer() ones.
};

} // namespace Renderer
} // namespace libprojectM
