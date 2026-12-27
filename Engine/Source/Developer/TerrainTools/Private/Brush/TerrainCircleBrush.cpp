// 원형 붓(Docs/Design/Terrain 8.9.2절 — UE LandscapeEdModeBrushes.cpp:172–445·1005–1137).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>

namespace rocks {

namespace {

// smoothstep(x) = x²(3 − 2x)의 계수다.
constexpr float CircleSmoothFirst = 3.0f;
constexpr float CircleSmoothSecond = 2.0f;

// 좌표 하나를 extent의 [low, high]로 자른 정수다. 큰 값을 정수로 바꾸다 넘치지 않게 먼저 자른다.
int32 CircleClampedCoordinate(double value, int32 low, int32 high) noexcept {
    return static_cast<int32>(
        math::Clamp(value, static_cast<double>(low), static_cast<double>(high)));
}

// 자리 하나가 덮는 정점 사각형이다(extent로 자른다).
IntRect CircleSpot(const Vec2d& position, double radius, const IntRect& extent) noexcept {
    const Vec2d low(math::Floor(position.x - radius), math::Floor(position.y - radius));
    const Vec2d high(math::Ceil(position.x + radius) + 1.0, math::Ceil(position.y + radius) + 1.0);
    IntRect spot;
    spot.min.x = CircleClampedCoordinate(low.x, extent.min.x, extent.max.x);
    spot.min.y = CircleClampedCoordinate(low.y, extent.min.y, extent.max.y);
    spot.max.x = CircleClampedCoordinate(high.x, extent.min.x, extent.max.x);
    spot.max.y = CircleClampedCoordinate(high.y, extent.min.y, extent.max.y);
    return spot;
}

// 쓸 자리의 번호다(양 끝을 넣어 고르게 줄인다).
usize CirclePositionIndex(usize slot, usize used, usize count) noexcept {
    return used == count ? slot : slot * (count - 1) / (used - 1);
}

} // namespace

float TerrainCircleBrush::ValueAt(float distance) const noexcept {
    const float inner = (1.0f - falloff) * radius;
    const float width = falloff * radius;
    switch (shape) {
    case TerrainBrushShape::Linear:
    case TerrainBrushShape::Smooth: {
        float value = 0.0f;
        if (distance < inner) {
            value = 1.0f;
        } else if (width > 0.0f) {
            value = math::Max(0.0f, 1.0f - (distance - inner) / width);
        }

        return shape == TerrainBrushShape::Linear
                   ? value
                   : value * value * (CircleSmoothFirst - CircleSmoothSecond * value);
    }
    case TerrainBrushShape::Spherical:
    case TerrainBrushShape::Tip: {
        if (distance <= inner) {
            return 1.0f;
        }

        if (distance > inner + width) {
            return 0.0f;
        }

        const bool isTip = shape == TerrainBrushShape::Tip;
        const float along = (isTip ? width + inner - distance : distance - inner) / width;
        const float arc = math::Sqrt(math::Max(0.0f, 1.0f - along * along));
        return isTip ? 1.0f - arc : arc;
    }
    }

    return 0.0f;
}

Result<void> TerrainCircleBrush::Evaluate(Span<const TerrainBrushPosition> positions,
                                          const IntRect& extent,
                                          TerrainBrushValues& out) const noexcept {
    const bool isValid =
        math::IsFinite(radius) && radius > 0.0f && falloff >= 0.0f && falloff <= 1.0f;
    if (!isValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const TerrainBrushPosition& entry : positions) {
        if (!math::IsFinite(entry.position.x) || !math::IsFinite(entry.position.y)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize used = math::Min(positions.Size(), MaxPositions);
    IntRect covered;
    for (usize slot = 0; slot < used; ++slot) {
        const usize index = CirclePositionIndex(slot, used, positions.Size());
        const IntRect spot = CircleSpot(positions[index].position, radius, extent);
        if (spot.IsEmpty()) {
            continue;
        }

        if (covered.IsEmpty()) {
            covered = spot;
            continue;
        }

        covered.min.x = math::Min(covered.min.x, spot.min.x);
        covered.min.y = math::Min(covered.min.y, spot.min.y);
        covered.max.x = math::Max(covered.max.x, spot.max.x);
        covered.max.y = math::Max(covered.max.y, spot.max.y);
    }

    if (auto reset = out.Reset(covered); !reset || covered.IsEmpty()) {
        return reset;
    }

    for (usize slot = 0; slot < used; ++slot) {
        const Vec2d& center = positions[CirclePositionIndex(slot, used, positions.Size())].position;
        const IntRect spot = CircleSpot(center, radius, extent);
        for (int32 y = spot.min.y; y < spot.max.y; ++y) {
            float* row = out.values.Data() + out.IndexOf(spot.min.x, y);
            const double offsetY = center.y - static_cast<double>(y);
            for (int32 x = spot.min.x; x < spot.max.x; ++x, ++row) {
                const double offsetX = center.x - static_cast<double>(x);
                const float distance =
                    static_cast<float>(math::Sqrt(offsetX * offsetX + offsetY * offsetY));
                *row = math::Max(*row, ValueAt(distance));
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
