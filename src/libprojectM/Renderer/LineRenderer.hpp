/**
 * @file LineRenderer.hpp
 * @brief Draws lines and dots as anti-aliased quads whose size follows the canvas.
 */
#pragma once

#include "Renderer/Color.hpp"
#include "Renderer/Device/RenderDevice.hpp"
#include "Renderer/Point.hpp"
#include "Renderer/RenderContext.hpp"
#include "Renderer/Shader.hpp"
#include "Renderer/UniformBlocks.hpp"
#include "Renderer/VertexInput.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace libprojectM {
namespace Renderer {

/**
 * @brief How a line or a dot looks: its width on the reference canvas and how its colour is blended.
 *
 * Milkdrop draws a "thick" line four times, one pass offset from the next, so its colour lands on a pixel
 * more than once. Thick() works out the one line that covers as much.
 */
struct LineStyle {
    /** @brief How far apart Milkdrop's four passes of a thick line are. */
    enum class Passes : uint8_t
    {
        Single,           //!< Not thick.
        HalfPixelOffsets, //!< Custom waves and shape outlines.
        PixelOffsets      //!< The preset's own wave.
    };

    /**
     * @brief How many pixels across a line exactly one, two, three and four of its passes draw on.
     *
     * These are averages over all directions and positions. A line of the graphics API is one pixel wide along
     * its steeper axis, so it covers max(cos, sin) of its angle across: a whole pixel if it is level, 0.71 of one
     * at 45 degrees. The passes start at (0, 0), (d, 0), (0, d) and (d, d), which are 0, d, d * slope and
     * d * (1 + slope) apart along that axis. Mean is the average of that cosine, Slope the one of cosine times slope.
     */
    static constexpr auto Overlaps(Passes passes) -> std::array<float, 4>
    {
        constexpr float Mean = 0.90031632f;  // 2 * sqrt(2) / pi
        constexpr float Slope = 0.37292323f; // (4 - 2 * sqrt(2)) / pi
        switch (passes)
        {
            case Passes::HalfPixelOffsets:
                return {Slope, Mean - Slope, Slope, 0.5f * (Mean - Slope)};
            case Passes::PixelOffsets:
                return {2.0f * Slope, 2.0f * Mean - Slope, 0.0f, 0.0f};
            case Passes::Single:
                break;
        }
        return {Mean, 0.0f, 0.0f, 0.0f};
    }

    /** @brief How many pixels across a line any of its passes draws on, on average: 0.90, 1.54 or 2.17. */
    static constexpr auto Width(Passes passes) -> float
    {
        const auto overlaps = Overlaps(passes);
        return overlaps[0] + overlaps[1] + overlaps[2] + overlaps[3];
    }

    float width{Width(Passes::Single)}; //!< In pixels of a canvas up to RenderContext::LineReferenceHeight high.
    bool additive{false};               //!< Adds to the picture instead of covering it.
    bool flipped{false};                //!< y points up (PresetState::orthogonalProjectionFlipped).
    Passes passes{Passes::Single};

    static auto Thin(bool additive, bool flipped = false) -> LineStyle
    {
        return {Width(Passes::Single), additive, flipped, Passes::Single};
    }

    static auto Thick(Passes passes, bool additive, bool flipped = false) -> LineStyle
    {
        return {Width(passes), additive, flipped, passes};
    }

    /** @brief Square dots of this many pixels in Milkdrop, whichever way they were drawn. */
    static auto Dots(float size, bool additive, bool flipped = false) -> LineStyle
    {
        return {size, additive, flipped, Passes::Single};
    }

    /**
     * @brief The colour of one line that changes the picture as much as the passes do with @a color each.
     *
     * Averaged over the directions and positions a line can have, see Overlaps().
     * @return Channels from 0 to 1.
     */
    [[nodiscard]] auto EquivalentColor(const Color& color) const -> std::array<float, 4>;
};

/**
 * @brief Collects segments and dots and draws them with one upload and one instanced draw.
 *
 * Each segment is a quad around its two end points, widened in the vertex shader. The fragment shader
 * works out how much of a pixel the line covers, so edges are anti-aliased with any device and any
 * width, and rounds the joints. Where two segments of a strip meet, a pixel belongs to the closer one
 * only: a translucent line does not get a darker spot at every joint.
 *
 * Points are given like the vertices of the meshes these lines replaced, -1..1 across the canvas.
 */
class LineRenderer
{
public:
    LineRenderer() = default;
    ~LineRenderer();

    LineRenderer(const LineRenderer&) = delete;
    auto operator=(const LineRenderer&) -> LineRenderer& = delete;
    LineRenderer(LineRenderer&&) = delete;
    auto operator=(LineRenderer&&) -> LineRenderer& = delete;

    /**
     * @brief Starts a batch. Drops what an earlier one collected and did not draw.
     */
    void Begin(const RenderContext& context, const LineStyle& style);

    /**
     * @brief Adds a line through @a count points.
     *
     * A point that is not a finite number interrupts the line, and one next to its predecessor is
     * left out. @a colors holds one colour per point, or a single one if @a constantColor is set.
     * @param closed Whether the last point is joined to the first.
     */
    void AddStrip(const Point* points, size_t count, const Color* colors, bool constantColor, bool closed);

    /**
     * @brief Adds a round dot at each point, with the area of the square one Milkdrop drew.
     */
    void AddDots(const Point* points, size_t count, const Color* colors, bool constantColor);

    /**
     * @brief Draws the batch into the current render pass. Nothing if it is empty.
     */
    void Draw();

    /**
     * @brief How much larger than on the reference canvas lines are drawn (RenderContext::lineScale
     *        and the canvas height).
     */
    static auto Scale(const RenderContext& context) -> float;

    /**
     * @brief Everything of LineUniforms but the motion vector members, for a line @a width pixels wide
     *        on the reference canvas.
     */
    static auto Uniforms(const RenderContext& context, float width) -> LineUniforms;

    /**
     * @brief Compiles a vertex shader that ends in a call to PlaceSegment(), with the shared rest.
     */
    static auto CompileShader(const char* vertexMain, const Device::BindGroupLayoutDesc& layout) -> std::shared_ptr<Shader>;

private:
    /** @brief A quad's instance attributes. The points are in pixels from the bottom left corner. */
    struct Segment {
        std::array<float, 4> ends{};      //!< From and to; the same point twice for a dot.
        std::array<float, 4> neighbors{}; //!< The points before and after. An end without one repeats it.
        std::array<float, 4> colorFrom{};
        std::array<float, 4> colorTo{};
    };

    struct Vertex {
        float x{};
        float y{};
        bool inside{}; //!< On the canvas or near it: a segment between two such points needs no clipping.
        std::array<float, 4> color{};
    };

    auto ToVertex(const Point& point, const std::array<float, 4>& color) const -> Vertex;
    void FlushStrip(bool closed);
    void AddSegment(const Vertex& from, const Vertex& to, const Vertex* previous, const Vertex* next);
    void AddClippedSegment(const Vertex& from, const Vertex& to, const Vertex* previous, const Vertex* next);

    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the buffer.
    const RenderContext* m_context{nullptr};             //!< Of the current batch.
    LineStyle m_style;                                   //!< Of the current batch.
    std::vector<Segment> m_segments;                     //!< The current batch.
    std::vector<Vertex> m_strip;                         //!< Scratch: the run of points AddStrip() is at.

    Device::BufferHandle m_buffer;
    VertexInput m_input;
    UniformBlockWriter m_uniforms;
    std::weak_ptr<Shader> m_shader;
};

} // namespace Renderer
} // namespace libprojectM
