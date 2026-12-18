#include "Renderer/Mesh.hpp"

#include "Renderer/Shader.hpp"

namespace libprojectM {
namespace Renderer {

Mesh::Mesh()
{
    Initialize();
}

Mesh::Mesh(VertexBufferUsage usage)
    : m_vertices(usage)
    , m_colors(usage)
    , m_textureUVs(usage)
    , m_indices(usage)
{
    Initialize();
}

Mesh::Mesh(VertexBufferUsage usage, bool useColor, bool useTextureUVs)
    : m_useColorAttributes(useColor)
    , m_useUVAttributes(useTextureUVs)
    , m_vertices(usage)
    , m_colors(usage)
    , m_textureUVs(usage)
    , m_indices(usage)
{
    Initialize();
}

void Mesh::SetVertexCount(uint32_t vertexCount)
{
    m_vertices.Resize(vertexCount);

    if (m_useColorAttributes)
    {
        m_colors.Resize(vertexCount);
    }

    if (m_useUVAttributes)
    {
        m_textureUVs.Resize(vertexCount);
    }
}

void Mesh::SetUseColor(bool useColor)
{
    m_useColorAttributes = useColor;
    m_constantColor = false;
    if (m_useColorAttributes)
    {
        m_colors.Resize(m_vertices.Size());
    }
    else
    {
        m_colors.Resize(0);
    }
}

void Mesh::SetConstantColor(const class Color& color)
{
    if (m_useColorAttributes)
    {
        return;
    }
    m_colors.Resize(1);
    m_colors[0] = color;
    m_colors.Update();
    m_constantColor = true;
}

void Mesh::SetUseUV(bool useUV)
{
    m_useUVAttributes = useUV;
    if (m_useUVAttributes)
    {
        m_textureUVs.Resize(m_vertices.Size());
    }
    else
    {
        m_textureUVs.Resize(0);
    }
}

auto Mesh::Indices() -> VertexIndexArray&
{
    return m_indices;
}

auto Mesh::Indices() const -> const VertexIndexArray&
{
    return m_indices;
}

auto Mesh::Pipeline(const Shader& shader, const Device::BlendState& blend) const -> Device::PipelineDesc
{
    Device::PipelineDesc desc;
    desc.shader = shader.Handle();
    desc.topology = m_primitiveType;
    VertexBuffer<Point>::AddToLayout(desc.vertexLayout, 0);
    if (m_useColorAttributes)
    {
        VertexBuffer<class Color>::AddToLayout(desc.vertexLayout, 1);
    }
    else if (m_constantColor)
    {
        desc.vertexLayout.AddInstanceBuffer(1, 4, static_cast<uint32_t>(sizeof(class Color)));
    }
    if (m_useUVAttributes)
    {
        VertexBuffer<TextureUV>::AddToLayout(desc.vertexLayout, 2);
    }
    desc.WithBlend(blend);
    return desc;
}

void Mesh::SetVertexBuffer(uint8_t location, Device::BufferHandle buffer)
{
    if (location >= Device::VertexLayout::MaxBuffers)
    {
        return;
    }
    auto desc = m_vertexInput.Desc();
    desc.vertexBuffers.at(location) = buffer;
    m_vertexInput.Set(desc);
}

void Mesh::Update()
{
    m_vertices.Update();
    m_colors.Update();
    m_textureUVs.Update();
    m_indices.Update();
}

void Mesh::Draw()
{
    // Assume each vertex is drawn once, in order.
    if (m_indices.Empty())
    {
        m_indices.Resize(m_vertices.Size());
        for (size_t index = 0; index < m_vertices.Size(); index++)
        {
            m_indices[index] = index;
        }
        m_indices.Update();
    }

    auto& commands = Device::Commands();
    commands.SetVertexInput(m_vertexInput.Handle());
    commands.DrawIndexed(static_cast<int>(m_indices.Size()));
}

void Mesh::Initialize()
{
    Device::VertexInputDesc desc;
    desc.vertexBuffers.at(0) = m_vertices.Handle();
    desc.vertexBuffers.at(1) = m_colors.Handle();
    desc.vertexBuffers.at(2) = m_textureUVs.Handle();
    desc.indexBuffer = m_indices.Handle();
    m_vertexInput.Set(desc);
}

} // namespace Renderer
} // namespace libprojectM
