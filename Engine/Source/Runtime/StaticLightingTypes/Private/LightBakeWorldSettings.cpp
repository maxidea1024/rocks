#include <Base/Checked.h>
#include <Core/Math/MathUtility.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>

namespace rocks {

namespace {

template <typename Enum>
bool LightBakeEnumInRange(Enum value, Enum last) noexcept {
    return static_cast<uint32>(value) <= static_cast<uint32>(last);
}

bool LightBakeNonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool LightBakePositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

} // namespace

LightBakeWorldSettingsField
ValidateLightBakeWorldSettings(const LightBakeWorldSettings& settings) noexcept {
    using Field = LightBakeWorldSettingsField;
    if (!LightBakeEnumInRange(settings.backend, LightBakeBackend::Gpu)) {
        return Field::Backend;
    }

    if (!LightBakeEnumInRange(settings.quality, LightBakeQuality::Production)) {
        return Field::Quality;
    }

    if (settings.giSamples < 0) {
        return Field::GiSamples;
    }

    if (settings.stationaryLightShadowSamples < 0) {
        return Field::StationaryLightShadowSamples;
    }

    if (!LightBakeNonNegative(settings.volumeLightmapQualityMultiplier)) {
        return Field::VolumeLightmapQualityMultiplier;
    }

    if (settings.maxBounces < 1 || settings.maxBounces > LightBakeMaxBouncesLimit) {
        return Field::MaxBounces;
    }

    const LinearColor& color = settings.environmentColor;
    if (!LightBakeNonNegative(color.r) || !LightBakeNonNegative(color.g) ||
        !LightBakeNonNegative(color.b) || !LightBakeNonNegative(color.a)) {
        return Field::EnvironmentColor;
    }

    if (!LightBakeNonNegative(settings.environmentIntensity)) {
        return Field::EnvironmentIntensity;
    }

    if (!LightBakePositive(settings.volumeLightmapDetailCellSize)) {
        return Field::VolumeLightmapDetailCellSize;
    }

    if (!LightBakePositive(settings.volumeLightmapMaximumBrickMemoryMiB)) {
        return Field::VolumeLightmapMaximumBrickMemoryMiB;
    }

    const int32 packed = settings.packedLightAndShadowMapTextureSize;
    if (packed < LightBakeMinPackedTextureSize || packed > LightBakeMaxPackedTextureSize ||
        !IsPowerOfTwo(static_cast<usize>(packed))) {
        return Field::PackedLightAndShadowMapTextureSize;
    }

    if (!LightBakeEnumInRange(settings.denoise, LightBakeDenoiseMode::DuringInteractivePreview)) {
        return Field::Denoise;
    }

    if (!LightBakeEnumInRange(settings.denoiser, LightBakeDenoiser::FireflyRemover)) {
        return Field::Denoiser;
    }

    if (!LightBakeNonNegative(settings.maxRayDistance)) {
        return Field::MaxRayDistance;
    }

    if (settings.realtimeWorkloadFactor < 1) {
        return Field::RealtimeWorkloadFactor;
    }

    if (settings.nonRealtimeWorkloadFactor < 1) {
        return Field::NonRealtimeWorkloadFactor;
    }

    if (settings.cpuMemoryBudgetMiB < 0) {
        return Field::CpuMemoryBudgetMiB;
    }

    if (settings.gpuMemoryBudgetMiB < 0) {
        return Field::GpuMemoryBudgetMiB;
    }

    if (!LightBakePositive(settings.gpuDispatchBudgetMs)) {
        return Field::GpuDispatchBudgetMs;
    }

    return Field::None;
}

} // namespace rocks
