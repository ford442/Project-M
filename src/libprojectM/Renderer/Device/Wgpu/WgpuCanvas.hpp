/**
 * @file WgpuCanvas.hpp
 * @brief An HTML canvas as the surface a WebGPU context presents to (Emscripten builds only).
 */
#pragma once

#include "Renderer/Device/Wgpu/WgpuContext.hpp"

#include <memory>
#include <optional>
#include <string>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/**
 * @brief The canvas a CSS selector names, or the one registered for it in specialHTMLTargets (a
 *        render worker's OffscreenCanvas).
 *
 * Nothing in a browser can wait for an adapter or a device without ASYNCIFY or JSPI, so the page
 * requests them and stores the GPUDevice on the canvas object, as
 * canvas[Symbol.for('projectm.webgpuDevice')]. The device travels with the selector that way, and
 * creating a context stays synchronous.
 */
class WgpuCanvas
{
public:
    /**
     * @brief Creates the context of the device on the canvas, and the canvas's surface.
     * @return nullptr, with the reason logged, if the canvas has no device or no 'webgpu' context
     *         (a canvas that ever had a WebGL context cannot have one).
     */
    static auto Create(const std::string& selector) -> std::unique_ptr<WgpuCanvas>;

    auto Context() const -> const std::shared_ptr<WgpuContext>&
    {
        return m_context;
    }

    /**
     * @brief Sets the size of the canvas and whether the page shows through its alpha channel.
     * @param hdr Asks for a 16-bit float canvas in Display P3 whose values above 1 are shown brighter
     *            than the page's white, instead of the browser's preferred 8-bit one.
     * @return Whether the canvas is such an HDR canvas: a browser without them gets the 8-bit one.
     */
    auto Configure(uint32_t width, uint32_t height, bool premultipliedAlpha, bool hdr) -> bool;

    /**
     * @brief Draws @a source into the canvas, the right way up, and submits the frame.
     * @param peak HdrOutput::peak on an HDR canvas, ignored on others.
     */
    auto Present(TextureRecord& source, float peak) -> bool;

private:
    WgpuCanvas(std::shared_ptr<WgpuContext> context, wgpu::Surface surface, std::string selector);

    std::shared_ptr<WgpuContext> m_context;
    wgpu::Surface m_surface;
    std::string m_selector;
    std::optional<HdrOutput> m_hdr; //!< Set on an HDR canvas; Present() fills in the peak.
    bool m_hdrRefused{false};       //!< The browser has no HDR canvas, so later sizes do not ask again.
};

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
