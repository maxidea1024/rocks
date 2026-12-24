#include <Renderer/RadiaRadiosityLayout.h>

#include <Core/Math/MathUtility.h>
#include <Shared/RadiaLightingLayout.h>

namespace rocks::render {

namespace {

constexpr uint32 RadiosityMaxResolution = 16;
constexpr uint32 RadiosityMaxFrames = 64;
constexpr uint32 RadiosityRaysPerGroup = 64;
// 모든 backend가 만들 수 있는 2D 텍스처 한 변의 상한이다.
constexpr uint32 RadiosityMaxAtlasSize = 16384;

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

RadiaRadiosityLayout MakeRadiaRadiosityLayout(const RadiaSettings& settings,
                                              uint32 atlasSize) noexcept {
    RadiaRadiosityLayout layout;
    if (!settings.radiosity.enabled) {
        return layout;
    }

    while ((1u << layout.spacingShift) < settings.radiosity.probeSpacing &&
           (1u << layout.spacingShift) < RadiaLightingTileSize) {
        ++layout.spacingShift;
    }

    const uint32 largest = RadiosityMaxAtlasSize / math::Max(layout.ProbeAtlasSize(atlasSize), 1u);
    layout.resolution = math::Clamp(settings.radiosity.probeResolution, 1u,
                                    math::Clamp(largest, 1u, RadiosityMaxResolution));
    return layout;
}

uint32 RadiosityHistoryLimit(const RadiaRadiositySettings& settings) noexcept {
    return settings.temporal ? math::Clamp(settings.maxFrames, 1u, RadiosityMaxFrames) + 1 : 1;
}

} // namespace rocks::render
