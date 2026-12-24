// Splines 도구가 고른 것(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineSelection.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>

namespace rocks {

namespace {

bool HasSameSplineObjects(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

// handles에서 live에 없는 것을 뺀다(순서 유지). 뺐으면 참이다. sorted는 작업 자리다.
Result<bool> KeepLiveSplineObjects(Array<ObjectHandle>& handles, Span<const ObjectHandle> live,
                                   Array<ObjectHandle>& sorted) noexcept {
    if (handles.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    sorted.Clear();
    if (auto copied = sorted.TryAppend(live); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    algo::Sort(Span<ObjectHandle>(sorted.Data(), sorted.Size()), &ObjectHandleLess);
    usize kept = 0;
    for (usize index = 0; index < handles.Size(); ++index) {
        const ObjectHandle handle = handles[index];
        if (algo::BinarySearch(sorted.View(), handle, &ObjectHandleLess) != algo::NotFound) {
            handles[kept++] = handle;
        }
    }

    const bool isChanged = kept != handles.Size();
    (void)handles.TryResize(kept); // 줄이기는 실패하지 않는다
    return Result<bool>::Success(isChanged);
}

} // namespace

bool TerrainSplineSelection::IsSame(const TerrainSplineSelection& other) const noexcept {
    return (terrain == other.terrain || (IsEmpty() && other.IsEmpty())) &&
           HasSameSplineObjects(points.View(), other.points.View()) &&
           HasSameSplineObjects(segments.View(), other.segments.View());
}

Result<bool> TerrainSplineSelection::ContainsAll(Span<const ObjectHandle> objects) const noexcept {
    Array<ObjectHandle> sorted(TerrainAllocator());
    if (auto collected = CollectObjects(sorted); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    algo::Sort(Span<ObjectHandle>(sorted.Data(), sorted.Size()), &ObjectHandleLess);
    for (const ObjectHandle object : objects) {
        if (algo::BinarySearch(sorted.View(), object, &ObjectHandleLess) == algo::NotFound) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

void TerrainSplineSelection::Clear() noexcept {
    terrain = Guid{};
    points.Clear();
    segments.Clear();
}

Result<void> TerrainSplineSelection::TryCopyFrom(const TerrainSplineSelection& other) noexcept {
    TerrainSplineSelection copy;
    copy.terrain = other.terrain;
    auto copied = copy.points.TryAppend(other.points.View());
    if (copied) {
        copied = copy.segments.TryAppend(other.segments.View());
    }

    if (copied) {
        *this = Move(copy);
    }

    return copied;
}

Result<void> TerrainSplineSelection::CollectObjects(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    auto added = out.TryAppend(points.View());
    return added ? out.TryAppend(segments.View()) : Move(added);
}

Result<bool> TerrainSplineSelection::DropGone(Span<const ObjectHandle> livePoints,
                                              Span<const ObjectHandle> liveSegments) noexcept {
    Array<ObjectHandle> sorted(TerrainAllocator());
    if (auto reserved = sorted.TryReserve(
            livePoints.Size() > liveSegments.Size() ? livePoints.Size() : liveSegments.Size());
        !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    const auto hasLostPoints = KeepLiveSplineObjects(points, livePoints, sorted);
    const auto hasLostSegments = KeepLiveSplineObjects(segments, liveSegments, sorted);
    // 자리를 먼저 확보했으므로 실패하지 않는다.
    return Result<bool>::Success((hasLostPoints && hasLostPoints.Value()) ||
                                 (hasLostSegments && hasLostSegments.Value()));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
