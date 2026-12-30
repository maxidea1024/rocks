#include <Renderer/PostExposureReadback.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::render {

PreExposureDecision DecidePreExposure(const PreExposureInputs& inputs) noexcept {
    PreExposureDecision out;
    if (inputs.mode == PreExposureMode::Fixed) {
        out.preExposure = inputs.fixedPreExposure;
        return out;
    }

    if (!inputs.relevant) {
        return out;
    }

    if (inputs.overrideValue > 0.0f) {
        out.preExposure = inputs.overrideValue;
        return out;
    }

    const float tint = math::Max(inputs.tintLuminance, PreExposureMinTintLuminance);
    float global = 1.0f;
    if (inputs.manualExposure) {
        global = inputs.fixedExposure;
    } else if (inputs.feedback.lastExposure > 0.0f) {
        global = inputs.feedback.lastExposure;
    }

    // UE PostProcessTonemap.usf FinalLinearColor와 같은 곱이다(vignette 가운데 1).
    out.preExposure = tint * global * inputs.feedback.lastAverageLocalExposure;
    out.readback = true;
    return out;
}

void EncodeExposureReadback(const ExposureReadbackValues& values, Span<uint8> bytes) noexcept {
    const float floats[ExposureReadbackFloatCount] = {values.exposure[0], values.exposure[1],
                                                      values.exposure[2], values.exposure[3],
                                                      values.averageLocalExposure};
    for (usize at = 0; at < ExposureReadbackBytes; ++at) {
        bytes[at] = 0;
    }

    for (uint32 index = 0; index < ExposureReadbackFloatCount; ++index) {
        const uint32 bits = platform::BitCast<uint32>(floats[index]);
        for (uint32 shift = 0; shift < 4; ++shift) {
            bytes[index * 4 + shift] = static_cast<uint8>((bits >> (shift * 8)) & 0xFFu);
        }
    }
}

ExposureReadbackValues DecodeExposureReadback(Span<const uint8> bytes) noexcept {
    float floats[ExposureReadbackFloatCount] = {};
    for (uint32 index = 0; index < ExposureReadbackFloatCount; ++index) {
        const usize at = index * 4;
        const uint32 bits =
            static_cast<uint32>(bytes[at]) | (static_cast<uint32>(bytes[at + 1]) << 8) |
            (static_cast<uint32>(bytes[at + 2]) << 16) | (static_cast<uint32>(bytes[at + 3]) << 24);
        floats[index] = platform::BitCast<float>(bits);
    }

    ExposureReadbackValues out;
    for (uint32 index = 0; index < 4; ++index) {
        out.exposure[index] = floats[index];
    }

    out.averageLocalExposure = floats[4];
    return out;
}

bool ExposureReadbackUsable(const ExposureReadbackValues& values) noexcept {
    for (const float value : values.exposure) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return math::IsFinite(values.averageLocalExposure) && values.exposure[0] > 0.0f &&
           values.averageLocalExposure > 0.0f;
}

ViewExposureFeedback ExposureFeedbackFrom(const ExposureReadbackValues& values) noexcept {
    ViewExposureFeedback out;
    out.lastExposure = values.exposure[0];
    out.lastAverageSceneLuminance = values.exposure[2];
    out.lastAverageLocalExposure = values.averageLocalExposure;
    return out;
}

} // namespace rocks::render
