#include <Terrain/Splines/TerrainSplineNetwork.h>

#include <Core/Move.h>

// 지형 spline의 값 사본이다(Docs/Design/Terrain 8.12.2절).
namespace rocks {

namespace {

template <typename T>
bool SameSplineValues(Span<const T> left, Span<const T> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

uint32 TerrainSplineNetwork::ConnectionCount(uint32 point) const noexcept {
    uint32 count = 0;
    for (const TerrainSplineSegmentValues& segment : segments) {
        count += segment.startPoint == point ? 1u : 0u;
        count += segment.endPoint == point ? 1u : 0u;
    }

    return count;
}

bool TerrainSplineNetwork::IsSame(const TerrainSplineNetwork& other) const noexcept {
    return SameSplineValues(points.View(), other.points.View()) &&
           SameSplineValues(segments.View(), other.segments.View());
}

Result<void> TerrainSplineNetwork::TryCopyFrom(const TerrainSplineNetwork& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    TerrainSplineNetwork copy;
    if (auto appended = copy.points.TryAppend(other.points.View()); !appended) {
        return appended;
    }

    if (auto appended = copy.segments.TryAppend(other.segments.View()); !appended) {
        return appended;
    }

    points = Move(copy.points);
    segments = Move(copy.segments);
    return Result<void>::Success();
}

} // namespace rocks
