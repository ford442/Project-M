#pragma once

#include "Renderer/Device/RenderDevice.hpp"

namespace libprojectM {
namespace Renderer {

/**
 * @brief Owns a device vertex input: the vertex buffers and index buffer a draw reads
 *        (Device::VertexInputDesc). The pipeline's vertex layout says how.
 */
class VertexInput
{
public:
    VertexInput() = default;

    VertexInput(const VertexInput&) = delete;
    auto operator=(const VertexInput&) -> VertexInput& = delete;
    VertexInput(VertexInput&&) = delete;
    auto operator=(VertexInput&&) -> VertexInput& = delete;

    ~VertexInput()
    {
        m_device->DestroyVertexInput(m_input);
    }

    /**
     * @brief Makes the input read @a desc's buffers, replacing the device input if they changed.
     */
    void Set(const Device::VertexInputDesc& desc)
    {
        if (m_input.Valid() && desc == m_desc)
        {
            return;
        }
        m_device->DestroyVertexInput(m_input);
        m_desc = desc;
        m_input = m_device->CreateVertexInput(desc);
    }

    [[nodiscard]] auto Desc() const -> const Device::VertexInputDesc&
    {
        return m_desc;
    }

    /**
     * @brief The device vertex input, for ICommandList::SetVertexInput().
     */
    [[nodiscard]] auto Handle() const -> Device::VertexInputHandle
    {
        return m_input;
    }

private:
    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the input.
    Device::VertexInputHandle m_input;
    Device::VertexInputDesc m_desc;
};

} // namespace Renderer
} // namespace libprojectM
