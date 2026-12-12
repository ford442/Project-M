#include "Sampler.hpp"

namespace libprojectM {
namespace Renderer {

Sampler::Sampler(const Device::WrapMode wrapMode, const Device::FilterMode filterMode)
    : m_wrapMode(wrapMode)
    , m_filterMode(filterMode)
{
    m_sampler = m_device->CreateSampler({filterMode, wrapMode});
}

Sampler::~Sampler()
{
    m_device->DestroySampler(m_sampler);
}

auto Sampler::WrapMode() const -> Device::WrapMode
{
    return m_wrapMode;
}

auto Sampler::FilterMode() const -> Device::FilterMode
{
    return m_filterMode;
}

} // namespace Renderer
} // namespace libprojectM
