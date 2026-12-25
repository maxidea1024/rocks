#include <Renderer/RadiaRadiosityLayout.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/RadiaLightingLayout.h>

namespace rocks::render {

namespace {

constexpr uint32 RadiosityMaxResolution = 16;
constexpr uint32 RadiosityMaxFrames = 64;
constexpr uint32 RadiosityRaysPerGroup = 64;
// 모든 backend가 만들 수 있는 2D 텍스처 한 변의 상한이다.
constexpr uint32 RadiosityMaxAtlasSize = 16384;
// 품질이 이 값 이상이면 probe를 두 배로 촘촘히 놓는다. 광선 수에는 그 아래의 범위로 잘라 곱한다.
constexpr float RadiosityFineQuality = 6.0f;
constexpr float RadiosityMinQuality = 0.5f;
constexpr float RadiosityMaxQuality = 4.0f;

static_assert(RadiosityMaxFrames + 1 < (1u << (32 - RadiaPageHistoryShift)));

} // namespace

uint32 RadiaRadiosityLayout::ProbesPerTileSide() const noexcept {
    return RadiaLightingTileSize >> spacingShift;
}

uint32 RadiaRadiosityLayout::BlockSide() const noexcept {
    return ProbesPerTileSide() * resolution;
}

uint32 RadiaRadiosityLayout::GroupsPerTile() const noexcept {
    const uint32 side = BlockSide();
    return (side * side + RadiosityRaysPerGroup - 1) / RadiosityRaysPerGroup;
}

uint32 RadiaRadiosityLayout::ProbeAtlasSize(uint32 atlasSize) const noexcept {
    return atlasSize >> spacingShift;
}

uint32 RadiaRadiosityLayout::RayAtlasSize(uint32 atlasSize) const noexcept {
    return ProbeAtlasSize(atlasSize) * resolution;
}

RadiaRadiosityLayout MakeRadiaRadiosityLayout(const RadiaSettings& settings, float quality,
                                              uint32 atlasSize) noexcept {
    RadiaRadiosityLayout layout;
    if (!settings.radiosity.enabled) {
        return layout;
    }

    const uint32 spacing = quality >= RadiosityFineQuality ? settings.radiosity.probeSpacing / 2
                                                           : settings.radiosity.probeSpacing;
    while ((1u << layout.spacingShift) < spacing &&
           (1u << layout.spacingShift) < RadiaLightingTileSize) {
        ++layout.spacingShift;
    }

    const uint32 largest = RadiosityMaxAtlasSize / math::Max(layout.ProbeAtlasSize(atlasSize), 1u);
    const float scale = platform::PlatformMath::Sqrt(
        math::Clamp(quality, RadiosityMinQuality, RadiosityMaxQuality));
    const uint32 wanted =
        static_cast<uint32>(static_cast<float>(settings.radiosity.probeResolution) * scale);
    layout.resolution = math::Clamp(wanted, 1u, math::Clamp(largest, 1u, RadiosityMaxResolution));
    return layout;
}

uint32 RadiosityHistoryLimit(const RadiaRadiositySettings& settings) noexcept {
    return settings.temporal ? math::Clamp(settings.maxFrames, 1u, RadiosityMaxFrames) + 1 : 1;
}

} // namespace rocks::render
