#pragma once

#include "Renderer/Device/RenderDevice.hpp"
#include "Renderer/VertexBufferUsage.hpp"

#include <cstddef>
#include <vector>

namespace libprojectM {
namespace Renderer {

/**
 * @brief Wraps a vertex buffer object and manages its data.
 *
 * The templated storage class must meet a few requirements:
 * - It must only contain 1 to 4 float members, which make up one vertex attribute.
 * - It must be default-constructible.
 *
 * @tparam VT The data storage type for this buffer.
 */
template<class VT>
class VertexBuffer
{
public:
    /**
     * Constructor. Creates an empty buffer with the default usage hint.
     */
    VertexBuffer();

    /**
     * Constructor. Creates an empty buffer with a specific usage hint.
     * @param usage The usage hint for this buffer.
     */
    explicit VertexBuffer(VertexBufferUsage usage);

    /**
     * Destructor. Deletes the GPU buffer.
     */
    virtual ~VertexBuffer();

    VertexBuffer(const VertexBuffer&) = delete;
    auto operator=(const VertexBuffer&) -> VertexBuffer& = delete;

    /**
     * @brief The device buffer, for a vertex input (Device::VertexInputDesc::vertexBuffers).
     */
    [[nodiscard]] auto Handle() const -> Device::BufferHandle
    {
        return m_vboID;
    }

    /**
     * @brief The vertex layout entry for this buffer's attribute at @a location (its slot too).
     */
    static void AddToLayout(Device::VertexLayout& layout, uint8_t location)
    {
        static_assert(sizeof(VT) % sizeof(float) == 0 && sizeof(VT) / sizeof(float) <= 4,
                      "A vertex attribute type holds 1 to 4 floats.");
        layout.AddBuffer(location, static_cast<uint8_t>(sizeof(VT) / sizeof(float)), static_cast<uint32_t>(sizeof(VT)));
    }

    /**
     * Return a reference to the internal vector storing the buffer's elements.
     * @return A writeable reference to the internal buffer vector.
     */
    auto Get() -> std::vector<VT>&;

    /**
     * Return a constant reference to the internal vector storing the buffer's elements.
     * @return A constant reference to the internal buffer vector.
     */
    auto Get() const -> const std::vector<VT>&;

    /**
     * @brief Replaces the buffer with the given contents.
     * All elements are copied. To reduce overhead with large buffers, use the Get() method instead
     * and then move-assign the vector to the returned reference.
     * @param buffer The new buffer contents.
     */
    void Set(const std::vector<VT>& buffer);

    /**
     * Returns a reference to a single stored vertex attrobute data object at the given index.
     * @throws std::out_of_range Thrown if the given index is outside the vector's boundaries.
     * @param index The index for the vertex attribute data to return.
     * @return A writeable reference to a single attribute object for the given index.
     */
    auto Vertex(size_t index) -> VT&;

    /**
     * Returns a reference to a single stored vertex attrobute data object at the given index.
     * @throws std::out_of_range Thrown if the given index is outside the vector's boundaries.
     * @param index The index for the vertex attribute data to return.
     * @return A constant reference to a single attribute object for the given index.
     */
    auto Vertex(size_t index) const -> const VT&;

    /**
     * Assigns new data to the given index.
     * @throws std::out_of_range Thrown if the given index is outside the vector's boundaries.
     * @param index The index of the vertex attribute data to assign.
     * @param vertex The new data to assign to the given index.
     */
    void SetVertex(size_t index, const VT& vertex);

    /**
     * Queries if the buffer is empty.
     * @return true if the buffer is empty, false if the buffer contains at least one element.
     */
    auto Empty() const -> bool;

    /**
     * Returns the number of stored elements in this buffer.
     * @return The number of stored elements in this buffer.
     */
    auto Size() const -> size_t;

    /**
     * @brief Changes the buffer size to the given value.
     * If the buffer size is increased, new elements at the end are default-constructed.
     * @param size The new size of the buffer.
     */
    void Resize(size_t size);

    /**
     * @brief Changes the buffer size to the given value.
     * If the buffer size is increased, new elements at the end are copied from the given element in elem.
     * @param size The new size of the buffer.
     * @param elem An element to copy for newly added entries.
     */
    void Resize(size_t size, const VT& elem);

    /**
     * @brief Uploads the current buffer contents to the GPU.
     * This method won't change the GPU buffer if the buffer is empty.
     */
    void Update();

    /**
     * @brief A shorthand notation to access individual buffer elements.
     * @throws std::out_of_range Thrown if the given index is outside the buffer index bounds.
     * @param index The index of the vertex attribute to access.
     * @return A writeable reference to the vertex attribute data at the given index.
     */
    auto operator[](size_t index) -> VT&;

    /**
     * @brief A shorthand notation to access individual buffer elements.
     * @throws std::out_of_range Thrown if the given index is outside the buffer index bounds.
     * @param index The index of the vertex attribute to access.
     * @return A constant reference to the vertex attribute data at the given index.
     */
    auto operator[](size_t index) const -> const VT&;

private:
    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the buffer.
    Device::BufferHandle m_vboID; //!< The vertex buffer object.
    size_t m_vboSize{}; //!< Stores the last number if items uploaded to the GPU.

    VertexBufferUsage m_vboUsage{VertexBufferUsage::StaticDraw}; //!< The buffer usage hint.

    std::vector<VT> m_vertices; //!< The local copy of the vertex buffer data.
};

template<class VT>
VertexBuffer<VT>::VertexBuffer()
    : m_vboID(m_device->CreateBuffer({Device::BufferKind::Vertex, 0, VertexBufferUsage::StaticDraw}, nullptr))
{
}

template<class VT>
VertexBuffer<VT>::VertexBuffer(VertexBufferUsage usage)
    : m_vboID(m_device->CreateBuffer({Device::BufferKind::Vertex, 0, usage}, nullptr))
    , m_vboUsage(usage)
{
}

template<class VT>
VertexBuffer<VT>::~VertexBuffer()
{
    m_device->DestroyBuffer(m_vboID);
}

template<class VT>
auto VertexBuffer<VT>::Get() -> std::vector<VT>&
{
    return m_vertices;
}

template<class VT>
auto VertexBuffer<VT>::Get() const -> const std::vector<VT>&
{
    return m_vertices;
}

template<class VT>
void VertexBuffer<VT>::Set(const std::vector<VT>& buffer)
{
    m_vertices = buffer;
}

template<class VT>
auto VertexBuffer<VT>::Vertex(size_t index) -> VT&
{
    return m_vertices.at(index);
}

template<class VT>
auto VertexBuffer<VT>::Vertex(size_t index) const -> const VT&
{
    return m_vertices.at(index);
}

template<class VT>
void VertexBuffer<VT>::SetVertex(size_t index, const VT& vertex)
{
    m_vertices.at(index) = vertex;
}

template<class VT>
auto VertexBuffer<VT>::Empty() const -> bool
{
    return m_vertices.empty();
}

template<class VT>
auto VertexBuffer<VT>::Size() const -> size_t
{
    return m_vertices.size();
}

template<class VT>
void VertexBuffer<VT>::Resize(size_t size)
{
    m_vertices.resize(size);
}

template<class VT>
void VertexBuffer<VT>::Resize(size_t size, const VT& elem)
{
    m_vertices.resize(size, elem);
}

template<class VT>
void VertexBuffer<VT>::Update()
{
    if (m_vertices.empty())
    {
        return;
    }

    const size_t bytes = sizeof(VT) * m_vertices.size();
    if (m_vboSize != m_vertices.size())
    {
        m_device->UpdateBuffer(m_vboID, {Device::BufferKind::Vertex, bytes, m_vboUsage}, m_vertices.data());
    }
    else
    {
        m_device->WriteBuffer(m_vboID, 0, m_vertices.data(), bytes);
    }
    m_vboSize = m_vertices.size();
}

template<class VT>
auto VertexBuffer<VT>::operator[](size_t index) const -> const VT&
{
    return m_vertices.at(index);
}

template<class VT>
auto VertexBuffer<VT>::operator[](size_t index) -> VT&
{
    return m_vertices.at(index);
}

} // namespace Renderer
} // namespace libprojectM
