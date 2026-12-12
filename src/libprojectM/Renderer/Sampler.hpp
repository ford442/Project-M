/**
* @file Sampler.hpp
* @brief Defines a class to hold a texture sampling descriptor.
*/
#pragma once

#include <Renderer/Device/RenderDevice.hpp>

#include <memory>

namespace libprojectM {
namespace Renderer {

/**
 * @brief Stores a single texture sampler.
 *
 * A sampler is used to provide information about how to wrap and filter texels
 * when sampling them from shaders. One texture can have several samplers with
 * different modes.
 *
 * Currently, each texture has its own sampler instances. It also uses the same filter mode
 * for min and max. As projectM doesn't use mipmaps yet it makes no real difference.
 *
 * Immutable, like a WebGPU sampler: a draw that needs other modes uses another sampler.
 */
class Sampler
{
public:
    using Ptr = std::shared_ptr<Sampler>;

    Sampler() = delete;
    Sampler(const Sampler&) = delete;
    auto operator=(const Sampler&) -> Sampler& = delete;

    /**
     * @brief Constructor. Creates a new sampler with the given modes.
     * @param wrapMode
     * @param filterMode
     */
    Sampler(Device::WrapMode wrapMode, Device::FilterMode filterMode);

    Sampler(Sampler&& other) = default;
    auto operator=(Sampler&& other) -> Sampler& = default;

    ~Sampler();

    /**
     * @brief Returns the sampler wrap mode.
     * @return The sampler texture wrap mode.
     */
    auto WrapMode() const -> Device::WrapMode;

    /**
     * @brief The device sampler object, for bind groups.
     */
    [[nodiscard]] auto Handle() const -> Device::SamplerHandle
    {
        return m_sampler;
    }

    /**
     * @brief Returns the sampler filter mode.
     * @return The sampler filter mode.
     */
    auto FilterMode() const -> Device::FilterMode;

private:
    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the sampler.
    Device::SamplerHandle m_sampler;                      //!< The sampler object.
    Device::WrapMode m_wrapMode{};                        //!< The texture wrap mode.
    Device::FilterMode m_filterMode{};                    //!< The texture filtering mode.
};

} // namespace Renderer
} // namespace libprojectM
