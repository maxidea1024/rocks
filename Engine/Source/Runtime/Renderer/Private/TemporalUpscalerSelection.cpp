#include <Renderer/TemporalUpscalerSelection.h>

#include <Core/Math/MathUtility.h>

// 외부 temporal 업스케일러 고르기다(Docs/Design/Renderer 50.5절 UP1).
namespace rocks::render {

namespace {

// FSR 품질 모드 비율이다(FFX ffxFsr3UpscalerGetUpscaleRatioFromQualityMode — 모드 1–5).
constexpr float FsrQualityRatios[UpscalerQualityModeCount] = {0.0f, 1.0f, 1.5f, 1.7f, 2.0f, 3.0f};

// DLSS 품질 모드 비율이다(DLSS Programming Guide 3.7.2 — DLAA 1, Quality 1.5, Balanced 1.724,
// Performance 2, UltraPerformance 3).
constexpr float DlssQualityRatios[UpscalerQualityModeCount] = {0.0f,   1.0f, 1.5f,
                                                               1.724f, 2.0f, 3.0f};

// XeSS 품질 모드 비율이다(XeSS SR 개발 안내 1.3+ 고정 표 — NativeAA 1, Quality 1.7, Balanced 2,
// Performance 2.3, UltraPerformance 3).
constexpr float XeSSQualityRatios[UpscalerQualityModeCount] = {0.0f, 1.0f, 1.7f, 2.0f, 2.3f, 3.0f};

// MetalFX 품질 모드 비율이다(Apple은 모드를 정하지 않는다 — FSR과 같은 표).
constexpr float MetalFxQualityRatios[UpscalerQualityModeCount] = {0.0f, 1.0f, 1.5f,
                                                                  1.7f, 2.0f, 3.0f};

// 방식 하나를 쓸 수 없는 이유다(쓸 수 있으면 None).
TemporalUpscalerUnavailableReason
UpscalerUnavailable(TemporalUpscalerMethod method, const PostSettings& post,
                    const TemporalUpscalerAvailability& availability, float fraction,
                    bool orthographic) noexcept {
    const uint32 index = static_cast<uint32>(method);
    if (index >= TemporalUpscalerMethodCount || !availability.methods[index].registered) {
        return TemporalUpscalerUnavailableReason::NotRegistered;
    }

    const TemporalUpscalerAvailabilityEntry& entry = availability.methods[index];
    if (!entry.supported) {
        return TemporalUpscalerUnavailableReason::Unsupported;
    }

    if (!(fraction >= entry.minFraction && fraction <= entry.maxFraction)) {
        return TemporalUpscalerUnavailableReason::FractionOutOfRange;
    }

    if (post.propagateAlpha && !entry.propagatesAlpha) {
        return TemporalUpscalerUnavailableReason::AlphaUnsupported;
    }

    if (orthographic && !entry.orthographic) {
        return TemporalUpscalerUnavailableReason::ProjectionUnsupported;
    }

    return TemporalUpscalerUnavailableReason::None;
}

} // namespace

TemporalUpscalerMethod WantedTemporalUpscaler(const PostSettings& post) noexcept {
    if (!IsTemporalAntiAliasing(post.antiAliasing)) {
        return TemporalUpscalerMethod::Builtin;
    }

    const bool superResolution = post.antiAliasing == AntiAliasingMethod::TemporalSuperResolution;
    return post.temporalUpscaler == TemporalUpscalerMethod::Builtin && superResolution
               ? TemporalUpscalerMethod::SuperResolution
               : post.temporalUpscaler;
}

bool DefersSeparateTranslucency(const TemporalUpscalerAvailability& availability,
                                TemporalUpscalerMethod method, uint32 sampleCount) noexcept {
    const uint32 index = static_cast<uint32>(method);
    return sampleCount == 1 && method != TemporalUpscalerMethod::Builtin &&
           index < TemporalUpscalerMethodCount &&
           availability.methods[index].composesSeparateTranslucency;
}

bool AllowsSeparateTranslucency(bool viewSetting, TemporalUpscalerMethod method,
                                const PostSuperResolutionSettings& settings) noexcept {
    return viewSetting || (method == TemporalUpscalerMethod::SuperResolution &&
                           settings.forceSeparateTranslucency);
}

TemporalUpscalerResolution ResolveTemporalUpscaler(const PostSettings& post,
                                                   const TemporalUpscalerAvailability& availability,
                                                   float fraction, bool orthographic) noexcept {
    TemporalUpscalerResolution resolution;
    const TemporalUpscalerMethod wanted = WantedTemporalUpscaler(post);
    if (wanted == TemporalUpscalerMethod::Builtin) {
        return resolution;
    }

    resolution.reason = UpscalerUnavailable(wanted, post, availability, fraction, orthographic);
    if (resolution.reason == TemporalUpscalerUnavailableReason::None) {
        resolution.method = wanted;
    } else if (post.antiAliasing == AntiAliasingMethod::TemporalSuperResolution &&
               wanted != TemporalUpscalerMethod::SuperResolution &&
               UpscalerUnavailable(TemporalUpscalerMethod::SuperResolution, post, availability,
                                   fraction,
                                   orthographic) == TemporalUpscalerUnavailableReason::None) {
        // 외부 방식 대신 엔진의 super resolution을 쓴다(54.0절 TSD3).
        resolution.method = TemporalUpscalerMethod::SuperResolution;
    }

    return resolution;
}

float FsrUpscaleRatio(UpscalerQualityMode mode) noexcept {
    const uint32 index = static_cast<uint32>(mode);
    return index < UpscalerQualityModeCount ? FsrQualityRatios[index] : 0.0f;
}

float DlssUpscaleRatio(UpscalerQualityMode mode) noexcept {
    const uint32 index = static_cast<uint32>(mode);
    return index < UpscalerQualityModeCount ? DlssQualityRatios[index] : 0.0f;
}

float XeSSUpscaleRatio(UpscalerQualityMode mode) noexcept {
    const uint32 index = static_cast<uint32>(mode);
    return index < UpscalerQualityModeCount ? XeSSQualityRatios[index] : 0.0f;
}

float MetalFxUpscaleRatio(UpscalerQualityMode mode) noexcept {
    const uint32 index = static_cast<uint32>(mode);
    return index < UpscalerQualityModeCount ? MetalFxQualityRatios[index] : 0.0f;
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
    case TemporalUpscalerMethod::SuperResolution:
        // 화면 비율은 render.screen_percentage가 정한다.
        return Result<float>::Failure(ErrorCode::Unsupported);
    case TemporalUpscalerMethod::Fsr:
        return Result<float>::Success(1.0f / FsrUpscaleRatio(mode));
    case TemporalUpscalerMethod::Dlss:
        return Result<float>::Success(1.0f / DlssUpscaleRatio(mode));
    case TemporalUpscalerMethod::XeSS:
        return Result<float>::Success(1.0f / XeSSUpscaleRatio(mode));
    case TemporalUpscalerMethod::MetalFx:
        return Result<float>::Success(1.0f / MetalFxUpscaleRatio(mode));
    }

    return Result<float>::Failure(ErrorCode::InvalidArgument);
}

Result<UpscalerQualityMode> NearestUpscalerQualityMode(TemporalUpscalerMethod method,
                                                       float fraction) noexcept {
    if (!(fraction > 0.0f) || !(fraction <= 1.0f)) {
        return Result<UpscalerQualityMode>::Failure(ErrorCode::InvalidArgument);
    }

    UpscalerQualityMode nearest = UpscalerQualityMode::Custom;
    float nearestDistance = 0.0f;
    for (uint32 index = 1; index < UpscalerQualityModeCount; ++index) {
        const auto mode = static_cast<UpscalerQualityMode>(index);
        auto modeFraction = TemporalUpscalerQualityFraction(method, mode);
        if (!modeFraction) {
            return Result<UpscalerQualityMode>::Failure(modeFraction.Error());
        }

        const float distance = math::Abs(modeFraction.Value() - fraction);
        if (nearest == UpscalerQualityMode::Custom || distance < nearestDistance) {
            nearest = mode;
            nearestDistance = distance;
        }
    }

    return Result<UpscalerQualityMode>::Success(nearest);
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
    case TemporalUpscalerMethod::MetalFx:
        return "MetalFx";
    case TemporalUpscalerMethod::SuperResolution:
        return "SuperResolution";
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
