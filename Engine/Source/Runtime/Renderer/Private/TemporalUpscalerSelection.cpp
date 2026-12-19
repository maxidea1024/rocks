#include <Renderer/TemporalUpscalerSelection.h>

// 외부 temporal 업스케일러 고르기다(Docs/Design/Renderer 50.5절 UP1).
namespace rocks::render {

namespace {

// FSR 품질 모드 비율이다(FFX ffxFsr3UpscalerGetUpscaleRatioFromQualityMode — 모드 1–5).
constexpr float FsrQualityRatios[UpscalerQualityModeCount] = {0.0f, 1.0f, 1.5f, 1.7f, 2.0f, 3.0f};

} // namespace

bool UsesTemporalUpsampling(const PostSettings& post) noexcept {
    return post.temporalUpsampling || post.temporalUpscaler != TemporalUpscalerMethod::Builtin;
}

TemporalUpscalerResolution ResolveTemporalUpscaler(const PostSettings& post,
                                                   const TemporalUpscalerAvailability& availability,
                                                   float fraction, bool orthographic) noexcept {
    TemporalUpscalerResolution resolution;
    if (post.antiAliasing != AntiAliasingMethod::TemporalAA ||
        post.temporalUpscaler == TemporalUpscalerMethod::Builtin) {
        return resolution;
    }

    const uint32 index = static_cast<uint32>(post.temporalUpscaler);
    if (index >= TemporalUpscalerMethodCount || !availability.methods[index].registered) {
        resolution.reason = TemporalUpscalerUnavailableReason::NotRegistered;
        return resolution;
    }

    const TemporalUpscalerAvailabilityEntry& entry = availability.methods[index];
    if (!entry.supported) {
        resolution.reason = TemporalUpscalerUnavailableReason::Unsupported;
        return resolution;
    }

    if (!(fraction >= entry.minFraction && fraction <= entry.maxFraction)) {
        resolution.reason = TemporalUpscalerUnavailableReason::FractionOutOfRange;
        return resolution;
    }

    if (post.propagateAlpha && !entry.propagatesAlpha) {
        resolution.reason = TemporalUpscalerUnavailableReason::AlphaUnsupported;
        return resolution;
    }

    if (orthographic && !entry.orthographic) {
        resolution.reason = TemporalUpscalerUnavailableReason::ProjectionUnsupported;
        return resolution;
    }

    resolution.method = post.temporalUpscaler;
    return resolution;
}

float FsrUpscaleRatio(UpscalerQualityMode mode) noexcept {
    const uint32 index = static_cast<uint32>(mode);
    return index < UpscalerQualityModeCount ? FsrQualityRatios[index] : 0.0f;
}

Result<float> TemporalUpscalerQualityFraction(TemporalUpscalerMethod method,
                                              UpscalerQualityMode mode) noexcept {
    if (static_cast<uint32>(method) >= TemporalUpscalerMethodCount ||
        static_cast<uint32>(mode) >= UpscalerQualityModeCount ||
        mode == UpscalerQualityMode::Custom) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    switch (method) {
    case TemporalUpscalerMethod::Builtin:
        return Result<float>::Failure(ErrorCode::Unsupported);
    case TemporalUpscalerMethod::Fsr:
        return Result<float>::Success(1.0f / FsrUpscaleRatio(mode));
    case TemporalUpscalerMethod::Dlss:
    case TemporalUpscalerMethod::XeSS:
        return Result<float>::Failure(ErrorCode::NotFound);
    }

    return Result<float>::Failure(ErrorCode::InvalidArgument);
}

const char* TemporalUpscalerMethodName(TemporalUpscalerMethod method) noexcept {
    switch (method) {
    case TemporalUpscalerMethod::Builtin:
        return "Builtin";
    case TemporalUpscalerMethod::Fsr:
        return "Fsr";
    case TemporalUpscalerMethod::Dlss:
        return "Dlss";
    case TemporalUpscalerMethod::XeSS:
        return "XeSS";
    }

    return "Unknown";
}

const char*
TemporalUpscalerUnavailableReasonName(TemporalUpscalerUnavailableReason reason) noexcept {
    switch (reason) {
    case TemporalUpscalerUnavailableReason::None:
        return "None";
    case TemporalUpscalerUnavailableReason::NotRegistered:
        return "NotRegistered";
    case TemporalUpscalerUnavailableReason::Unsupported:
        return "Unsupported";
    case TemporalUpscalerUnavailableReason::FractionOutOfRange:
        return "FractionOutOfRange";
    case TemporalUpscalerUnavailableReason::AlphaUnsupported:
        return "AlphaUnsupported";
    case TemporalUpscalerUnavailableReason::ProjectionUnsupported:
        return "ProjectionUnsupported";
    }

    return "Unknown";
}

} // namespace rocks::render
