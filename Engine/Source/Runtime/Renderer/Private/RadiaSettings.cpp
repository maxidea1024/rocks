#include <Renderer/RadiaSettings.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RadiaCardLevel.h>

namespace rocks::render {

namespace {

constexpr uint32 RadiaMaxAtlasPages = 64;

constexpr uint32 PagesFor(uint32 texels) noexcept {
    return (texels + RadiaPhysicalPageSize - 1) / RadiaPhysicalPageSize;
}

} // namespace

uint32 RadiaAtlasPagesOf(const RadiaSettings& settings, float resolution) noexcept {
    const float pages = static_cast<float>(PagesFor(settings.atlasSize)) * resolution;
    return static_cast<uint32>(math::Clamp(pages, 1.0f, static_cast<float>(RadiaMaxAtlasPages)));
}

uint32 RadiaCapturePagesOf(const RadiaSettings& settings, float resolution) noexcept {
    const uint32 atlasPages = RadiaAtlasPagesOf(settings, resolution);
    if (settings.recaptureEveryFrame) {
        return atlasPages;
    }

    const float factor = math::Clamp(settings.captureFactor, 1.0f, 1024.0f);
    const float side = static_cast<float>(atlasPages * RadiaPhysicalPageSize) / math::Sqrt(factor);
    const uint32 pages = PagesFor(static_cast<uint32>(side + 0.5f));
    const uint32 largestCard = PagesFor(RadiaMaxCardResolutionOf(settings, resolution));
    return math::Min(math::Max(pages, largestCard), atlasPages);
}

uint32 RadiaMaxCardResolutionOf(const RadiaSettings& settings, float resolution) noexcept {
    const uint32 limit = settings.fastCamera ? settings.maxResolution / 2 : settings.maxResolution;
    return static_cast<uint32>(math::Clamp(static_cast<float>(limit) * resolution, 1.0f,
                                           static_cast<float>(1u << RadiaMaxCardLevel)));
}

float RadiaCachedPreExposureOf(const RadiaSettings& settings) noexcept {
    return platform::PlatformMath::Pow(2.0f, -settings.cachedExposure);
}

} // namespace rocks::render
