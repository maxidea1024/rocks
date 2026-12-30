#include <Renderer/RadiaWorldProbeLayout.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Shared/RadiaWorldProbeLayout.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

constexpr uint32 RadiaWorldProbeMinRays = 8;
constexpr uint32 RadiaWorldProbeMaxRays = 64;
constexpr uint32 RadiaWorldProbeMinGrid = 8;
constexpr uint32 RadiaWorldProbeMaxGrid = RadiaWorldProbeCellMask + 1;
constexpr uint32 RadiaWorldProbeMinAtlas = 16;
constexpr uint32 RadiaWorldProbeMaxAtlas = 256;
// 모든 backend가 만들 수 있는 2D 텍스처 한 변의 상한이다.
constexpr uint32 RadiaWorldProbeMaxAtlasSize = 16384;
// 갱신 속도의 범위다(UE LumenFinalGatherLightingUpdateSpeed).
constexpr float RadiaWorldProbeMinSpeed = 0.5f;
constexpr float RadiaWorldProbeMaxSpeed = 4.0f;

static_assert(RadiaWorldProbeClipmapLimit == RadiaWorldProbeMaxClipmaps,
              "the table has a row for every clipmap");
static_assert(RadiaWorldProbeMaxAtlas * RadiaWorldProbeMaxAtlas - 1 <= RadiaWorldProbeTileTraceMask,
              "a tile holds the index of its trace");
static_assert(RadiaWorldProbeMaxRays / RadiaWorldProbeTileRays - 1 <= RadiaWorldProbeTileMask,
              "a tile holds its place in the probe");

IntVec2 SquareOf(uint32 side) noexcept {
    return IntVec2{static_cast<int32>(side), static_cast<int32>(side)};
}

} // namespace

IntVec2 RadiaWorldProbeLayout::TracedAtlasSize() const noexcept {
    return SquareOf(atlasProbes * rays);
}

IntVec2 RadiaWorldProbeLayout::RadianceAtlasSize() const noexcept {
    return SquareOf(atlasProbes * (rays + 2));
}

double RadiaWorldProbeLayout::CellSize(uint32 clipmap) const noexcept {
    double size = 2.0 * static_cast<double>(extent) / static_cast<double>(math::Max(grid, 1u));
    for (uint32 step = 0; step < clipmap; ++step) {
        size *= static_cast<double>(scale);
    }

    return size;
}

double RadiaWorldProbeLayout::StartDistance(uint32 clipmap) const noexcept {
    return CellSize(clipmap) * math::Sqrt(3.0);
}

RadiaWorldProbeLayout MakeRadiaWorldProbeLayout(const RadiaSettings& settings,
                                                uint32 screenRays) noexcept {
    const RadiaWorldProbeSettings& probe = settings.worldProbe;
    RadiaWorldProbeLayout layout;
    layout.clipmaps = math::Clamp(probe.clipmaps, 1u, RadiaWorldProbeClipmapLimit);
    layout.grid = math::Clamp(probe.gridResolution, RadiaWorldProbeMinGrid, RadiaWorldProbeMaxGrid);
    layout.rays = RoundUpToPowerOfTwo(math::Clamp(math::Max(probe.probeResolution, screenRays),
                                                  RadiaWorldProbeMinRays, RadiaWorldProbeMaxRays));
    layout.atlasProbes = RoundUpToPowerOfTwo(
        math::Clamp(probe.atlasResolution, RadiaWorldProbeMinAtlas, RadiaWorldProbeMaxAtlas));
    while (layout.atlasProbes * (layout.rays + 2) > RadiaWorldProbeMaxAtlasSize) {
        layout.atlasProbes /= 2;
    }

    layout.extent = math::Max(probe.clipmapExtent, 1.0f);
    layout.scale = math::Max(probe.clipmapScale, 1.0f);
    layout.cachedPreExposure = RadiaCachedPreExposureOf(settings);
    return layout;
}

RadiaWorldProbeBudget RadiaWorldProbeBudgetOf(const RadiaWorldProbeSettings& settings,
                                              const RadiaWorldProbeLayout& layout,
                                              float updateSpeed) noexcept {
    const uint32 probes = layout.MaxProbes();
    uint32 wanted = probes;
    if (!settings.updateAll) {
        const float speed =
            math::Clamp(updateSpeed, RadiaWorldProbeMinSpeed, RadiaWorldProbeMaxSpeed);
        const float scaled = static_cast<float>(math::Min(settings.traceBudget, probes)) * speed;
        wanted = math::Clamp(static_cast<uint32>(scaled + 0.5f), 1u, probes);
    }

    RadiaWorldProbeBudget budget;
    budget.cost = wanted * RadiaWorldProbeFineCost;
    budget.traces = math::Min(budget.cost, probes);
    // 절반 해상도의 타일 수가 비용 1이고, 온전한 해상도는 그 넷이다. 타일이 하나뿐인 probe는 절반
    // 해상도가 없다.
    const uint32 coarseSide = math::Max(layout.rays / (2 * RadiaWorldProbeTileRays), 1u);
    budget.tiles = budget.cost * coarseSide * coarseSide;
    return budget;
}

void RadiaWorldProbePlacement::Update(const RadiaWorldProbeLayout& layout,
                                      const Vec3d& camera) noexcept {
    // 번호가 한 바퀴 돌면 처음부터 만든다. 0은 추적한 적이 없음을 뜻한다.
    const bool resets =
        number_ == 0 || number_ == NumericLimits<uint32>::Max() || !(layout == layout_);
    number_ = resets ? 1 : number_ + 1;
    layout_ = layout;
    const double grid = static_cast<double>(layout.grid);
    for (uint32 index = 0; index < layout.clipmaps; ++index) {
        const double size = layout.CellSize(index);
        const Vec3d cells(math::Floor(camera.x / size), math::Floor(camera.y / size),
                          math::Floor(camera.z / size));
        RadiaWorldProbeClipmap& placed = clipmaps_[index];
        const Vec3d apart = resets ? Vec3d(0.0, 0.0, 0.0) : cells - cameraCells_[index];
        for (uint32 axis = 0; axis < 3; ++axis) {
            placed.moved[axis] = static_cast<int32>(math::Clamp(apart[axis], -grid, grid));
        }

        placed.corner = (cells - Vec3d(0.5, 0.5, 0.5) - Vec3d(grid, grid, grid) * 0.5) * size;
        cameraCells_[index] = cells;
    }
}

} // namespace rocks::render
