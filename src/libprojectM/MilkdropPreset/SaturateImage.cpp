#include "SaturateImage.hpp"

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Shader.hpp>

namespace libprojectM {
namespace MilkdropPreset {

void SaturateImage::Draw(const PresetState& presetState)
{
    if (presetState.renderContext.feedbackFormat == Renderer::FeedbackFormat::RGBA8)
    {
        return;
    }

    auto const shader = presetState.untexturedShader.lock();
    if (!shader)
    {
        return;
    }

    if (!m_mesh)
    {
        m_mesh.emplace(Renderer::VertexBufferUsage::StaticDraw);
        m_mesh->SetRenderPrimitiveType(Renderer::Mesh::PrimitiveType::TriangleStrip);
        m_mesh->SetVertexCount(4);
        m_mesh->Vertices().Set({{-1.0f, 1.0f},
                                {1.0f, 1.0f},
                                {-1.0f, -1.0f},
                                {1.0f, -1.0f}});
        m_mesh->SetConstantColor({1.0f, 1.0f, 1.0f, 1.0f}); // Before Pipeline(), whose layout depends on it.
        m_mesh->Update();
    }

    Renderer::Device::SetPipeline(m_mesh->Pipeline(*shader, Renderer::Device::BlendState::Minimum()));
    m_uniforms.Write(Renderer::TransformUniforms{PresetState::orthogonalProjection, 1.0f});
    m_mesh->Draw();
}

} // namespace MilkdropPreset
} // namespace libprojectM
