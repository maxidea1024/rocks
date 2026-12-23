// 경사로의 식(Docs/Design/Terrain 8.9.5절 — UE LandscapeEdModeRampTool.cpp:27–75·486–613).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Sculpt/TerrainRamp.h>

namespace rocks {

using namespace terrain_sculpt_math;

namespace {

// 가장자리 위의 정점이 반올림으로 빠지지 않게 하는 여유(정점)다.
constexpr double RampEdgeTolerance = 1.0e-6;

// 로컬 높이를 자르지 않고 16 bit 단위로 바꾼다. 두 끝이 범위 밖이어도 사이의 기울기는 맞다.
double RampHeight(double localHeight) noexcept {
    return localHeight * static_cast<double>(TerrainHeightCodec::InverseHeightScale) +
           static_cast<double>(TerrainHeightCodec::MidValue);
}

// [low, high]에 든 정점을 [min, max)로 잘라 out에 쓴다. 정수로 바꾸기 전에 자른다.
void RampClip(double low, double high, int32 min, int32 max, int32& outMin,
              int32& outMax) noexcept {
    const double first = math::Clamp(low, static_cast<double>(min), static_cast<double>(max));
    const double last =
        math::Clamp(high, static_cast<double>(min) - 1.0, static_cast<double>(max) - 1.0);
    outMin = static_cast<int32>(math::Ceil(first));
    outMax = static_cast<int32>(math::Floor(last)) + 1;
}

} // namespace

bool TerrainRamp::IsValid() const noexcept {
    return math::IsFinite(start.x) && math::IsFinite(start.y) && math::IsFinite(start.z) &&
           math::IsFinite(end.x) && math::IsFinite(end.y) && math::IsFinite(end.z) &&
           math::IsFinite(halfWidth) && halfWidth > 0.0 && sideFalloff >= 0.0 && sideFalloff <= 1.0;
}

bool TerrainRamp::HasDirection() const noexcept {
    const double x = end.x - start.x;
    const double y = end.y - start.y;
    const double lengthSquared = x * x + y * y;
    return lengthSquared > 0.0 && math::IsFinite(lengthSquared);
}

IntRect TerrainRamp::Bounds(const IntRect& extent) const noexcept {
    ROCKS_ASSERT(IsValid());
    if (!HasDirection() || extent.IsEmpty()) {
        return IntRect{};
    }

    const double x = end.x - start.x;
    const double y = end.y - start.y;
    const double scale = halfWidth / math::Sqrt(x * x + y * y);
    // 가운데 선의 양옆으로 나간 거리다.
    const double sideX = math::Abs(y * scale) + RampEdgeTolerance;
    const double sideY = math::Abs(x * scale) + RampEdgeTolerance;
    IntRect bounds;
    RampClip(math::Min(start.x, end.x) - sideX, math::Max(start.x, end.x) + sideX, extent.min.x,
             extent.max.x, bounds.min.x, bounds.max.x);
    RampClip(math::Min(start.y, end.y) - sideY, math::Max(start.y, end.y) + sideY, extent.min.y,
             extent.max.y, bounds.min.y, bounds.max.y);
    return bounds.IsEmpty() ? IntRect{} : bounds;
}

void TerrainRamp::Apply(TerrainHeightGrid& grid) const noexcept {
    ROCKS_ASSERT(IsValid());
    if (!HasDirection()) {
        return;
    }

    const double directionX = end.x - start.x;
    const double directionY = end.y - start.y;
    const double lengthSquared = directionX * directionX + directionY * directionY;
    const double inverseLength = 1.0 / math::Sqrt(lengthSquared);
    const double innerWidth = halfWidth * (1.0 - sideFalloff);
    const double startHeight = RampHeight(start.z);
    const double endHeight = RampHeight(end.z);
    for (int32 y = grid.bounds.min.y; y < grid.bounds.max.y; ++y) {
        for (int32 x = grid.bounds.min.x; x < grid.bounds.max.x; ++x) {
            const double offsetX = static_cast<double>(x) - start.x;
            const double offsetY = static_cast<double>(y) - start.y;
            // 제곱한 길이로 나누면 끝점 위의 정점이 정확히 1이다.
            const double along = (offsetX * directionX + offsetY * directionY) / lengthSquared;
            const double side =
                math::Abs(offsetX * directionY - offsetY * directionX) * inverseLength;
            if (along < 0.0 || along > 1.0 || side > halfWidth + RampEdgeTolerance) {
                continue;
            }

            // 감쇠가 0이면 여기를 지나는 정점은 모두 안쪽이다.
            const float amount =
                side <= innerWidth + RampEdgeTolerance
                    ? 1.0f
                    : static_cast<float>(0.5 -
                                         0.5 * math::Cos(math::Pi<double> * (halfWidth - side) /
                                                         (halfWidth - innerWidth)));
            const float target =
                static_cast<float>(startHeight + (endHeight - startHeight) * along);
            uint16& height = grid.At(x, y);
            height = static_cast<uint16>(
                SculptClampHeight(SculptLerp(static_cast<float>(height), target, amount)));
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
