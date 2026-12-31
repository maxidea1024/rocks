#include <Renderer/VolumeLightmapLayout.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace volume_lightmap_layout_cpp {

// x와 y의 첫 벽돌 수다.
constexpr uint32 InitialBricksPerAxis = 32;
// z를 늘리는 배율 1.5다.
constexpr uint32 DepthGrowthNumerator = 3;
constexpr uint32 DepthGrowthDenominator = 2;

constexpr uint64 DivideRoundingUp(uint64 value, uint64 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

} // namespace volume_lightmap_layout_cpp

uint32 VolumeLightmapLayout::IndirectionDepth() const noexcept {
    const IntVec3 layer = LayerSize();
    const uint64 slice = static_cast<uint64>(layer.x) * static_cast<uint64>(layer.y);
    return slice == 0 ? 0
                      : static_cast<uint32>(
                            volume_lightmap_layout_cpp::DivideRoundingUp(indirectionCells, slice));
}

Result<VolumeLightmapLayout> GrowVolumeLightmapLayout(const VolumeLightmapLayout& current,
                                                      uint32 brickSize, uint64 indirectionCells,
                                                      uint32 requiredBricks,
                                                      uint32 textureSize3D) noexcept {
    using namespace volume_lightmap_layout_cpp;
    if (brickSize == 0 || requiredBricks == 0 || indirectionCells == 0) {
        return Result<VolumeLightmapLayout>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 padded = brickSize + 1;
    const uint32 axisLimit = math::Min(VolumeLightmapMaxBricksPerAxis, textureSize3D / padded);
    if (axisLimit == 0) {
        return Result<VolumeLightmapLayout>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 firstX = current.IsEmpty() ? math::Min(InitialBricksPerAxis, axisLimit)
                                            : static_cast<uint32>(current.bricks.x);
    const uint32 firstY = current.IsEmpty() ? math::Min(InitialBricksPerAxis, axisLimit)
                                            : static_cast<uint32>(current.bricks.y);
    uint32 bricksX = firstX;
    uint32 bricksY = firstY;
    for (;;) {
        const uint64 slice = static_cast<uint64>(bricksX * padded) * (bricksY * padded);
        const uint64 indirectionDepth = DivideRoundingUp(indirectionCells, slice);
        const uint32 depthLimit =
            indirectionDepth >= textureSize3D
                ? 0
                : math::Min(VolumeLightmapMaxBricksPerAxis,
                            (textureSize3D - static_cast<uint32>(indirectionDepth)) /
                                VolumeLightmapStackLayers / padded);
        const uint32 needed = static_cast<uint32>(DivideRoundingUp(
            requiredBricks, static_cast<uint64>(bricksX) * static_cast<uint64>(bricksY)));
        if (needed <= depthLimit) {
            // 가로와 세로가 그대로면 조금 넉넉히 늘려 다음 조각 때 다시 만들지 않는다.
            uint32 depth = needed;
            if (!current.IsEmpty() && bricksX == firstX && bricksY == firstY) {
                const uint32 currentDepth = static_cast<uint32>(current.bricks.z);
                depth = needed <= currentDepth
                            ? currentDepth
                            : math::Max(needed, currentDepth * DepthGrowthNumerator /
                                                    DepthGrowthDenominator);
            }

            VolumeLightmapLayout layout;
            layout.brickSize = brickSize;
            layout.bricks = IntVec3(static_cast<int32>(bricksX), static_cast<int32>(bricksY),
                                    static_cast<int32>(math::Min(depth, depthLimit)));
            layout.indirectionCells = indirectionCells;
            return Result<VolumeLightmapLayout>::Success(layout);
        }

        if (bricksX >= axisLimit && bricksY >= axisLimit) {
            return Result<VolumeLightmapLayout>::Failure(ErrorCode::CapacityExceeded);
        }

        if (bricksX <= bricksY && bricksX < axisLimit) {
            bricksX = math::Min(bricksX * 2, axisLimit);
        } else {
            bricksY = math::Min(bricksY * 2, axisLimit);
        }
    }
}

} // namespace rocks::render
