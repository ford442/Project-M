/**
 * @file CApiFeedbackPrecision.cpp
 * @brief The C API of projectM-4/feedback_precision.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include "Preset.hpp"

#include <projectM-4/feedback_precision.h>

#include <algorithm>
#include <cstring>

using namespace libprojectM::CApi;

bool projectm_set_feedback_precision(projectm_handle instance, int32_t bits)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Instance(instance).SetFeedbackPrecision(bits);
    });
}

int32_t projectm_get_feedback_precision(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> int32_t {
        return Instance(instance).FeedbackPrecision();
    });
}

bool projectm_get_feedback_stats(projectm_handle instance, projectm_feedback_stats* stats)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        if (stats == nullptr || stats->struct_size == 0)
        {
            return false;
        }

        const auto used = projectMInstance.FeedbackStats();
        projectm_feedback_stats result{};
        result.struct_size = stats->struct_size;
        result.requested_bits = static_cast<uint32_t>(projectMInstance.FeedbackPrecision());
        result.active_bits = static_cast<uint32_t>(used.bits);
        result.float_supported = projectMInstance.FloatFeedbackSupported();
        result.image_bytes = used.bytes;

        // A caller compiled against an older header has a shorter struct.
        std::memcpy(stats, &result, std::min<size_t>(stats->struct_size, sizeof(result)));
        return true;
    });
}
