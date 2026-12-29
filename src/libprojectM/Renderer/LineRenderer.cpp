#include "Renderer/LineRenderer.hpp"

#include "Renderer/ShaderCache.hpp"
#include "Renderer/ShaderPrelude.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace libprojectM {
namespace Renderer {

namespace {

constexpr float Pi = 3.14159265f;

//! Points closer than this are one point: no direction can be told from them.
constexpr float SmallestStep = 1.0f / 64.0f;

//! How far outside the canvas segments keep their ends. Beyond, they are cut: the shader's
//! coordinates get coarse, and a preset may put a point anywhere.
constexpr float GuardBand = 512.0f;

// ---- Shaders. scripts/generate_builtin_wgsl.py writes the WGSL twins. ----

constexpr char LineUniformBlock[] = R"(
layout(std140) uniform _pm_line {
    vec4 line_canvas; // width and height in pixels, 2/width, 2/height
    vec4 line_shape;  // half a line's width, a dot's radius, its largest coverage, unused
    vec4 line_motion; // motion vectors: length multiplier, shortest length (0..1 of the canvas)
    vec4 line_color;  // motion vectors
};
)";

constexpr char LineVertexCommon[] = R"(
flat out vec4 line_ends;
flat out vec4 line_neighbors;
flat out vec4 line_color_from;
flat out vec4 line_color_to;

// A quad around the pixels a segment can touch. Points are in pixels from the bottom left corner;
// an end without a neighbor passes itself, and a dot the same point four times.
void PlaceSegment(vec2 from, vec2 to, vec2 previous, vec2 next, vec4 color_from, vec4 color_to)
{
    line_ends = vec4(from, to);
    line_neighbors = vec4(previous, next);
    line_color_from = color_from;
    line_color_to = color_to;

    vec2 direction = vec2(1.0, 0.0);
    float side = line_shape.y + 0.5;
    float before = side;
    float after = side;
    if (from != to)
    {
        direction = normalize(to - from);
        side = line_shape.x + 0.5;
        before = previous != from ? side : 0.5;
        after = next != to ? side : 0.5;
    }
    vec2 corner = (gl_VertexID & 1) == 0 ? from - direction * before : to + direction * after;
    corner += vec2(-direction.y, direction.x) * ((gl_VertexID & 2) == 0 ? -side : side);
    gl_Position = vec4(corner * line_canvas.zw - 1.0, 0.0, 1.0);
}
)";

constexpr char LineVertexMain[] = R"(
layout(location = 0) in vec4 segment_ends;
layout(location = 1) in vec4 segment_neighbors;
layout(location = 2) in vec4 segment_color_from;
layout(location = 3) in vec4 segment_color_to;

void main()
{
    PlaceSegment(segment_ends.xy, segment_ends.zw, segment_neighbors.xy, segment_neighbors.zw, segment_color_from, segment_color_to);
}
)";

constexpr char LineFragmentMain[] = R"(
flat in vec4 line_ends;
flat in vec4 line_neighbors;
flat in vec4 line_color_from;
flat in vec4 line_color_to;

out vec4 color;

// An 8-bit target stores 0..1 and no NaN; a float one holds whatever it is given.
vec4 Saturated(vec4 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(vec4(0.0), c, greaterThan(c, vec4(0.0)));
}

// Whether a pixel near the joint of before-joint and joint-after belongs to the later segment. Both
// segments ask with the same numbers, so exactly one of them draws it.
bool BelongsToLater(vec2 pixel, vec2 before, vec2 joint, vec2 after)
{
    vec2 to_pixel = pixel - joint;
    vec2 to_before = before - joint;
    vec2 to_after = after - joint;
    float length_before = length(to_before);
    float length_after = length(to_after);
    to_before /= length_before;
    to_after /= length_after;
    vec2 from_before = to_pixel - to_before * clamp(dot(to_pixel, to_before), 0.0, length_before);
    vec2 from_after = to_pixel - to_after * clamp(dot(to_pixel, to_after), 0.0, length_after);
    float distance_before = dot(from_before, from_before);
    float distance_after = dot(from_after, from_after);
    if (distance_before != distance_after)
    {
        return distance_after < distance_before;
    }
    // The joint is the closest point of both: the outside of the bend, halved by its bisector.
    return dot(to_pixel, to_after) > dot(to_pixel, to_before);
}

void main()
{
    vec2 pixel = gl_FragCoord.xy;
    vec2 from = line_ends.xy;
    vec2 to = line_ends.zw;
    float coverage;
    float along = 0.0;
    if (from == to)
    {
        coverage = clamp(line_shape.y + 0.5 - distance(pixel, from), 0.0, 1.0) * line_shape.z;
    }
    else
    {
        bool joined_before = line_neighbors.xy != from;
        bool joined_after = line_neighbors.zw != to;
        if ((joined_before && !BelongsToLater(pixel, line_neighbors.xy, from, to)) ||
            (joined_after && BelongsToLater(pixel, from, to, line_neighbors.zw)))
        {
            discard;
        }

        float size = distance(from, to);
        vec2 direction = (to - from) / size;
        vec2 offset = pixel - from;
        float x = dot(offset, direction);
        float y = dot(offset, vec2(-direction.y, direction.x));
        along = clamp(x / size, 0.0, 1.0);

        // Across the line, with a round end at a joint.
        float beyond = 0.0;
        if (joined_before)
        {
            beyond = min(x, 0.0);
        }
        if (joined_after)
        {
            beyond += max(x - size, 0.0);
        }
        coverage = clamp(min(line_shape.x + 0.5 - length(vec2(beyond, y)), 2.0 * line_shape.x), 0.0, 1.0);

        // Along it, a loose end is cut off straight.
        float start = joined_before ? x - 0.5 : max(x - 0.5, 0.0);
        float end = joined_after ? x + 0.5 : min(x + 0.5, size);
        coverage *= clamp(end - start, 0.0, 1.0);
    }

    vec4 value = mix(line_color_from, line_color_to, along);
    value.a *= coverage;
    color = Saturated(value);
}
)";

constexpr char LineShaderKey[] = "lines";

//! Works out LineStyle::EquivalentColor() once for a run of points with the same colour.
class EquivalentColors
{
public:
    EquivalentColors(const LineStyle& style, const Color* colors, bool constant)
        : m_style(style)
        , m_colors(colors)
        , m_constant(constant)
    {
    }

    auto At(size_t index) -> const std::array<float, 4>&
    {
        const Color* color = m_constant ? m_colors : m_colors + index;
        if (m_last == nullptr || (color != m_last && !Same(*color, *m_last)))
        {
            m_equivalent = m_style.EquivalentColor(*color);
        }
        m_last = color;
        return m_equivalent;
    }

private:
    static auto Same(const Color& a, const Color& b) -> bool
    {
        return a.R() == b.R() && a.G() == b.G() && a.B() == b.B() && a.A() == b.A();
    }

    const LineStyle& m_style;
    const Color* m_colors;
    bool m_constant;
    const Color* m_last{nullptr};
    std::array<float, 4> m_equivalent{};
};

auto Channel(float value) -> float
{
    return value > 0.0f ? std::min(value, 1.0f) : 0.0f; // NaN is 0 as well.
}

//! A point's neighbor, as the shader gets it: only its direction counts, and whether it is a few pixels away.
auto Toward(float x, float y, float neighborX, float neighborY) -> std::array<float, 2>
{
    const float stepX = neighborX - x;
    const float stepY = neighborY - y;
    const float length = std::max(std::abs(stepX), std::abs(stepY));
    if (length <= GuardBand)
    {
        return {neighborX, neighborY};
    }
    return {x + stepX * (GuardBand / length), y + stepY * (GuardBand / length)};
}

} // namespace

auto LineStyle::EquivalentColor(const Color& color) const -> std::array<float, 4>
{
    const float alpha = Channel(color.A());
    std::array<float, 4> result{Channel(color.R()), Channel(color.G()), Channel(color.B()), alpha};
    if (passes == Passes::Single)
    {
        return result;
    }

    // What each number of passes on top of each other leaves, weighted with how often it occurs.
    const auto overlaps = Overlaps(passes);
    if (additive)
    {
        // Each channel adds up on its own, until it is full.
        for (size_t channel = 0; channel < 3; channel++)
        {
            const float light = result.at(channel) * alpha;
            float sum = 0.0f;
            for (size_t index = 0; index < overlaps.size(); index++)
            {
                sum += overlaps.at(index) * std::min(1.0f, static_cast<float>(index + 1) * light);
            }
            result.at(channel) = sum / width;
        }
        result[3] = 1.0f;
        return result;
    }
    float behind = 1.0f; // How much of the picture shows through.
    float sum = 0.0f;
    for (const float overlap : overlaps)
    {
        behind *= 1.0f - alpha;
        sum += overlap * (1.0f - behind);
    }
    result[3] = sum / width;
    return result;
}

LineRenderer::~LineRenderer()
{
    m_device->DestroyBuffer(m_buffer);
}

auto LineRenderer::Scale(const RenderContext& context) -> float
{
    const float canvas = static_cast<float>(context.viewportSizeY) / static_cast<float>(RenderContext::LineReferenceHeight);
    return context.lineScale * std::max(1.0f, canvas);
}

auto LineRenderer::Uniforms(const RenderContext& context, float width) -> LineUniforms
{
    const auto canvasWidth = static_cast<float>(std::max(1, context.viewportSizeX));
    const auto canvasHeight = static_cast<float>(std::max(1, context.viewportSizeY));
    const float pixels = width * Scale(context);

    // A disc with the area of the square, whose edge is one pixel of falling coverage: that adds a
    // twelfth of a pixel to the squared radius. A smaller dot than a pixel is a fainter one.
    const float dotSize = std::max(1.0f, pixels);
    const float dotRadius = std::sqrt(dotSize * dotSize / Pi - 1.0f / 12.0f);
    const float dotCoverage = std::min(1.0f, pixels * pixels);

    LineUniforms uniforms;
    uniforms.canvas = {canvasWidth, canvasHeight, 2.0f / canvasWidth, 2.0f / canvasHeight};
    uniforms.shape = {0.5f * pixels, dotRadius, dotCoverage, 0.0f};
    return uniforms;
}

auto LineRenderer::CompileShader(const char* vertexMain, const Device::BindGroupLayoutDesc& layout) -> std::shared_ptr<Shader>
{
    const std::string prelude(kShaderPrelude);
    auto shader = std::make_shared<Shader>();
    shader->CompileProgram(prelude + LineUniformBlock + LineVertexCommon + vertexMain, prelude + LineUniformBlock + LineFragmentMain, layout);
    return shader;
}

void LineRenderer::Begin(const RenderContext& context, const LineStyle& style)
{
    m_context = &context;
    m_style = style;
    m_segments.clear();
}

auto LineRenderer::ToVertex(const Point& point, const std::array<float, 4>& color) const -> Vertex
{
    const auto width = static_cast<float>(m_context->viewportSizeX);
    const auto height = static_cast<float>(m_context->viewportSizeY);
    const float x = (point.X() + 1.0f) * 0.5f * width;
    const float y = ((m_style.flipped ? point.Y() : -point.Y()) + 1.0f) * 0.5f * height;
    return {x, y, x > -GuardBand && x < width + GuardBand && y > -GuardBand && y < height + GuardBand, color};
}

void LineRenderer::AddStrip(const Point* points, size_t count, const Color* colors, bool constantColor, bool closed)
{
    m_strip.clear();
    EquivalentColors equivalent(m_style, colors, constantColor);
    bool whole = true;
    for (size_t index = 0; index < count; index++)
    {
        const auto vertex = ToVertex(points[index], equivalent.At(index));
        if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y))
        {
            FlushStrip(false);
            whole = false;
            continue;
        }
        if (!m_strip.empty() && std::abs(vertex.x - m_strip.back().x) < SmallestStep && std::abs(vertex.y - m_strip.back().y) < SmallestStep)
        {
            continue;
        }
        m_strip.push_back(vertex);
    }
    FlushStrip(closed && whole);
}

void LineRenderer::FlushStrip(bool closed)
{
    if (closed)
    {
        while (m_strip.size() > 1 && std::abs(m_strip.front().x - m_strip.back().x) < SmallestStep &&
               std::abs(m_strip.front().y - m_strip.back().y) < SmallestStep)
        {
            m_strip.pop_back();
        }
    }
    const size_t count = m_strip.size();
    if (count >= 2)
    {
        // There and back between two points is one line.
        const bool loop = closed && count > 2;
        const size_t segments = loop ? count : count - 1;
        for (size_t index = 0; index < segments; index++)
        {
            const Vertex* previous = index > 0 ? &m_strip[index - 1] : loop ? &m_strip.back()
                                                                            : nullptr;
            const Vertex* next = loop || index + 2 < count ? &m_strip[(index + 2) % count] : nullptr;
            AddSegment(m_strip[index], m_strip[(index + 1) % count], previous, next);
        }
    }
    m_strip.clear();
}

void LineRenderer::AddSegment(const Vertex& from, const Vertex& to, const Vertex* previous, const Vertex* next)
{
    if (!from.inside || !to.inside)
    {
        AddClippedSegment(from, to, previous, next);
        return;
    }
    const auto before = previous != nullptr ? Toward(from.x, from.y, previous->x, previous->y) : std::array<float, 2>{from.x, from.y};
    const auto after = next != nullptr ? Toward(to.x, to.y, next->x, next->y) : std::array<float, 2>{to.x, to.y};
    m_segments.push_back({{from.x, from.y, to.x, to.y}, {before[0], before[1], after[0], after[1]}, from.color, to.color});
}

void LineRenderer::AddClippedSegment(const Vertex& from, const Vertex& to, const Vertex* previous, const Vertex* next)
{
    // Liang-Barsky against the canvas and its surroundings.
    const std::array<float, 2> start{from.x, from.y};
    const std::array<float, 2> step{to.x - from.x, to.y - from.y};
    const std::array<float, 2> size{static_cast<float>(m_context->viewportSizeX), static_cast<float>(m_context->viewportSizeY)};
    float first = 0.0f;
    float last = 1.0f;
    for (size_t axis = 0; axis < 2; axis++)
    {
        const float low = -GuardBand - start.at(axis);
        const float high = size.at(axis) + GuardBand - start.at(axis);
        if (step.at(axis) == 0.0f)
        {
            if (low > 0.0f || high < 0.0f)
            {
                return;
            }
            continue;
        }
        const float atLow = low / step.at(axis);
        const float atHigh = high / step.at(axis);
        first = std::max(first, std::min(atLow, atHigh));
        last = std::min(last, std::max(atLow, atHigh));
    }
    if (!(first < last))
    {
        return;
    }

    const auto at = [&](float position) -> std::array<float, 2> {
        return {start[0] + step[0] * position, start[1] + step[1] * position};
    };
    const auto colorAt = [&](float position) {
        std::array<float, 4> color{};
        for (size_t channel = 0; channel < color.size(); channel++)
        {
            color.at(channel) = from.color.at(channel) + (to.color.at(channel) - from.color.at(channel)) * position;
        }
        return color;
    };
    const auto begin = first > 0.0f ? at(first) : start;
    const auto end = last < 1.0f ? at(last) : std::array<float, 2>{to.x, to.y};
    if (begin == end)
    {
        return; // Would be a dot.
    }
    // An end that was cut is outside the canvas, so what it is joined to does not matter.
    const auto before = previous != nullptr && first <= 0.0f ? Toward(begin[0], begin[1], previous->x, previous->y) : begin;
    const auto after = next != nullptr && last >= 1.0f ? Toward(end[0], end[1], next->x, next->y) : end;
    m_segments.push_back({{begin[0], begin[1], end[0], end[1]},
                          {before[0], before[1], after[0], after[1]},
                          first > 0.0f ? colorAt(first) : from.color,
                          last < 1.0f ? colorAt(last) : to.color});
}

void LineRenderer::AddDots(const Point* points, size_t count, const Color* colors, bool constantColor)
{
    EquivalentColors equivalent(m_style, colors, constantColor);
    for (size_t index = 0; index < count; index++)
    {
        const auto vertex = ToVertex(points[index], equivalent.At(index));
        if (vertex.inside)
        {
            const std::array<float, 4> twice{vertex.x, vertex.y, vertex.x, vertex.y};
            m_segments.push_back({twice, twice, vertex.color, vertex.color});
        }
    }
}

void LineRenderer::Draw()
{
    if (m_segments.empty())
    {
        return;
    }

    auto shader = m_shader.lock();
    if (!shader)
    {
        shader = m_context->shaderCache->Get(LineShaderKey);
        if (!shader)
        {
            shader = CompileShader(LineVertexMain, {});
            m_context->shaderCache->Insert(LineShaderKey, shader);
        }
        m_shader = shader;
    }

    const Device::BufferDesc desc{Device::BufferKind::Vertex, m_segments.size() * sizeof(Segment), Device::BufferUsage::StreamDraw};
    if (m_buffer.Valid())
    {
        m_device->UpdateBuffer(m_buffer, desc, m_segments.data());
    }
    else
    {
        m_buffer = m_device->CreateBuffer(desc, m_segments.data());
    }

    Device::PipelineDesc pipeline;
    pipeline.shader = shader->Handle();
    pipeline.topology = Device::PrimitiveType::TriangleStrip;
    Device::VertexInputDesc input;
    constexpr std::array<size_t, 4> offsets{offsetof(Segment, ends), offsetof(Segment, neighbors), offsetof(Segment, colorFrom), offsetof(Segment, colorTo)};
    for (size_t location = 0; location < offsets.size(); location++)
    {
        pipeline.vertexLayout.AddInstanceBuffer(static_cast<uint8_t>(location), 4, static_cast<uint32_t>(sizeof(Segment)), static_cast<uint32_t>(offsets.at(location)));
        input.vertexBuffers.at(location) = m_buffer;
    }
    pipeline.WithBlend(m_style.additive ? Device::BlendState::AdditiveAlpha() : Device::BlendState::Alpha());
    Device::SetPipeline(*m_device, pipeline);
    m_input.Set(input);

    m_uniforms.Write(Uniforms(*m_context, m_style.width));
    auto& commands = m_device->Commands();
    commands.SetVertexInput(m_input.Handle());
    commands.DrawInstanced(0, 4, static_cast<int>(m_segments.size()));
    m_segments.clear();
}

} // namespace Renderer
} // namespace libprojectM
