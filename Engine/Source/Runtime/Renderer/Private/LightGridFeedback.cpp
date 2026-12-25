#include <Renderer/LightGridFeedback.h>

namespace rocks::render {

LightGridFeedback DecodeLightGridFeedback(Span<const uint8> bytes) noexcept {
    const auto read = [&bytes](usize offset) noexcept {
        return static_cast<uint32>(bytes[offset]) | static_cast<uint32>(bytes[offset + 1]) << 8 |
               static_cast<uint32>(bytes[offset + 2]) << 16 |
               static_cast<uint32>(bytes[offset + 3]) << 24;
    };
    return LightGridFeedback{read(0), read(4)};
}

bool AcceptLightGridFeedback(LightGridFeedbackState& state,
                             const LightGridFeedback& feedback) noexcept {
    state.latest = feedback;
    if (feedback.demand <= feedback.capacity || feedback.capacity <= state.reportedCapacity) {
        return false;
    }

    state.reportedCapacity = feedback.capacity;
    return true;
}

} // namespace rocks::render
