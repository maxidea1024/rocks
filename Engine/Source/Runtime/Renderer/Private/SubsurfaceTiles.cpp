#include <Renderer/SubsurfaceTiles.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/SubsurfaceProfileLayout.h>
#include <Shared/SubsurfaceTileLayout.h>

namespace rocks::render {

static_assert(SubsurfaceTileKinds == SubsurfaceTileTypeCount &&
                  SubsurfaceTileKindAfis == SubsurfaceTileTypeAfis &&
                  SubsurfaceTileKindSeparable == SubsurfaceTileTypeSeparable &&
                  SubsurfaceTileKindPassthrough == SubsurfaceTileTypePassthrough &&
                  SubsurfaceTileKindAllNonPassthrough == SubsurfaceTileTypeAllNonPassthrough &&
                  SubsurfaceTileKindAll == SubsurfaceTileTypeAll &&
                  SubsurfaceTileScatterBit == SubsurfaceTileFlagScatter &&
                  SubsurfaceTilePassthroughBit == SubsurfaceTileFlagPassthrough,
              "the public tile kinds and flag bits match the shader layout");

namespace {

int32 SubsurfaceDivideRoundUp(int32 value, int32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

// UE GetSearchLightDiffuseScalingFactor(LIGHT_PERPENDICULAR_DIFFUSE_SURFACE 1 —
// SubsurfaceProfileCommon.ush:39–42, BurleyNormalizedSSSCommon.ush:85–89)다.
double SearchLightDiffuseScalingFactor(double albedo) noexcept {
    const double value = albedo - 0.33;
    return 3.5 + 100.0 * value * value * value * value;
}

// UE GetCDF(D, X, 0)다(BurleyNormalizedSSSCommon.ush:159–162).
double BurleyCdf(double d, double x) noexcept {
    return 1.0 - 0.25 * platform::PlatformMath::Exp(-x / d) -
           0.75 * platform::PlatformMath::Exp(-x / (3.0 * d));
}

} // namespace

SubsurfaceViewport ComputeSubsurfaceViewport(IntVec2 viewRectMin, IntVec2 renderSize,
                                             IntVec2 sceneExtent, bool halfRes) noexcept {
    SubsurfaceViewport viewport;
    if (!halfRes) {
        viewport.rectMin = viewRectMin;
        viewport.rectSize = renderSize;
        viewport.extent = sceneExtent;
        return viewport;
    }

    // UE GetDownscaledViewport: 사각형 min·max와 extent를 각각 ⌈÷ 2⌉한다.
    const IntVec2 rectMax(viewRectMin.x + renderSize.x, viewRectMin.y + renderSize.y);
    viewport.rectMin = IntVec2(SubsurfaceDivideRoundUp(viewRectMin.x, 2),
                               SubsurfaceDivideRoundUp(viewRectMin.y, 2));
    viewport.rectSize = IntVec2(SubsurfaceDivideRoundUp(rectMax.x, 2) - viewport.rectMin.x,
                                SubsurfaceDivideRoundUp(rectMax.y, 2) - viewport.rectMin.y);
    viewport.extent = IntVec2(SubsurfaceDivideRoundUp(sceneExtent.x, 2),
                              SubsurfaceDivideRoundUp(sceneExtent.y, 2));
    return viewport;
}

IntVec2 SubsurfaceTileDimension(const SubsurfaceViewport& viewport) noexcept {
    const int32 size = static_cast<int32>(SubsurfaceTileSize);
    return IntVec2(SubsurfaceDivideRoundUp(viewport.rectSize.x, size),
                   SubsurfaceDivideRoundUp(viewport.rectSize.y, size));
}

IntVec2 SubsurfaceTileZOrder(uint32 index) noexcept {
    uint32 x = 0;
    uint32 y = 0;
    for (uint32 bit = 0; bit < SubsurfaceTileBlockSizeLog2; ++bit) {
        x |= ((index >> (2 * bit)) & 1u) << bit;
        y |= ((index >> (2 * bit + 1)) & 1u) << bit;
    }

    return IntVec2(static_cast<int32>(x), static_cast<int32>(y));
}

uint32 PackSubsurfaceTileCoord(uint32 x, uint32 y) noexcept {
    return (x & SubsurfaceTileCoordMask) |
           ((y & SubsurfaceTileCoordMask) << SubsurfaceTileCoordBits);
}

Result<void> BuildSubsurfaceTileLists(Span<const uint32> flags, IntVec2 tileDimension,
                                      SubsurfaceTileLists& out) noexcept {
    const usize tileCount =
        static_cast<usize>(math::Max(tileDimension.x, 0)) * math::Max(tileDimension.y, 0);
    if (flags.Size() != tileCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.lists.Clear();
    if (auto resized = out.lists.TryResize(tileCount * SubsurfaceTileTypeCount); !resized) {
        return resized;
    }

    for (uint32& count : out.counts) {
        count = 0;
    }

    for (uint32& value : out.lists) {
        value = 0;
    }

    const int32 block = static_cast<int32>(SubsurfaceTileBlockSize);
    const int32 blocksX = SubsurfaceDivideRoundUp(tileDimension.x, block);
    const int32 blocksY = SubsurfaceDivideRoundUp(tileDimension.y, block);
    const auto append = [&](uint32 type, uint32 packed) noexcept {
        out.lists[type * tileCount + out.counts[type]] = packed;
        ++out.counts[type];
    };
    for (int32 blockY = 0; blockY < blocksY; ++blockY) {
        for (int32 blockX = 0; blockX < blocksX; ++blockX) {
            for (uint32 local = 0; local < SubsurfaceTileBlockSize * SubsurfaceTileBlockSize;
                 ++local) {
                const IntVec2 offset = SubsurfaceTileZOrder(local);
                const int32 x = blockX * block + offset.x;
                const int32 y = blockY * block + offset.y;
                if (x >= tileDimension.x || y >= tileDimension.y) {
                    continue;
                }

                const uint32 flag = flags[static_cast<usize>(y) * tileDimension.x + x];
                if ((flag & SubsurfaceTileFlagScatter) == 0) {
                    continue;
                }

                const uint32 packed =
                    PackSubsurfaceTileCoord(static_cast<uint32>(x), static_cast<uint32>(y));
                append((flag & SubsurfaceTileFlagPassthrough) != 0
                           ? SubsurfaceTileTypePassthrough
                           : SubsurfaceTileTypeAllNonPassthrough,
                       packed);
                append(SubsurfaceTileTypeAll, packed);
            }
        }
    }

    return Result<void>::Success();
}

SubsurfaceBurleyParameters MakeSubsurfaceBurleyParameters(const Vec4d& tintScale,
                                                          const Vec4d& surfaceAlbedo,
                                                          const Vec4d& encodedDiffuseMeanFreePath,
                                                          double opacity) noexcept {
    SubsurfaceBurleyParameters parameters;
    parameters.surfaceAlbedo = surfaceAlbedo;
    // UE DecodeDiffuseMeanFreePath·DecodeWorldUnitScale(인코딩 배율의 역수) × opacity, × 10(cm →
    // mm).
    const double dmfpDecode = 1.0 / static_cast<double>(SubsurfaceDiffuseMeanFreePathEncode);
    parameters.surfaceOpacity = opacity;
    parameters.diffuseMeanFreePath = encodedDiffuseMeanFreePath * (dmfpDecode * opacity);
    parameters.worldUnitScale = tintScale.w / static_cast<double>(SubsurfaceWorldUnitScaleEncode) *
                                static_cast<double>(SubsurfaceBurleyCmToMm);
    return parameters;
}

double SubsurfaceCenterSampleCdf(const SubsurfaceBurleyParameters& parameters, double depth,
                                 double sssScaleX, Vec2d viewportSize, Vec2d extent) noexcept {
    // UE CalculateBurleyScale(PostProcessSubsurfaceCommon.ush:89–106).
    const double scale =
        parameters.worldUnitScale * sssScaleX / depth *
        (static_cast<double>(SubsurfaceKernelSize) / static_cast<double>(SubsurfaceBurleyCmToMm)) *
        (viewportSize.x / extent.x);
    const Vec2d burleyScale(scale, scale * (extent.x / extent.y));
    // UE CalculateCenterSampleRadiusInMM(108–124).
    const double radius =
        0.5 * ((1.0 / extent.x) / burleyScale.x + (1.0 / extent.y) / burleyScale.y);
    // UE CalculateCenterSampleCdf(126–135): D = DMFP.a ÷ S(albedo.a).
    const double d = parameters.diffuseMeanFreePath.w /
                     SearchLightDiffuseScalingFactor(parameters.surfaceAlbedo.w);
    return BurleyCdf(d, radius);
}

bool IsEffectiveSubsurface(const SubsurfaceBurleyParameters& parameters, double depth,
                           double sssScaleX, Vec2d viewportSize, Vec2d extent,
                           double subpixelThreshold) noexcept {
    if (!(depth > 0.0)) {
        return false;
    }

    return SubsurfaceCenterSampleCdf(parameters, depth, sssScaleX, viewportSize, extent) <
           subpixelThreshold;
}

double SubsurfaceScaleX(double projection00, double subsurfaceScale) noexcept {
    return projection00 * subsurfaceScale / static_cast<double>(SubsurfaceKernelSize) * 0.5;
}

} // namespace rocks::render
