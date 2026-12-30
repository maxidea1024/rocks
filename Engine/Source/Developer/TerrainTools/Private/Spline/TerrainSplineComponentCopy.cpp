// 지형 spline의 길을 SplineComponent로 복사하기(Docs/Design/Terrain 8.13.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/Spline/TerrainSplineComponentCopy.h>

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinePlace.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineLinks.h>
#include <World/Spline/SplineComponent.h>

namespace rocks {

namespace {

// 지나가는 점에 이어진 끝의 수다.
constexpr uint32 SplineCopyThrough = 2;

// 길에서 segment 하나를 지난 것이다. World의 값이다.
struct SplineCopySpan {
    Vec3d start;
    Vec3d end;
    Vec3d leave;
    Vec3d arrive;
};

// 만들 spline의 점들이다. ToLocal까지는 World의 값이다.
struct SplineCopyPoints {
    Array<Vec3d> locations{TerrainAllocator()};
    Array<Vec3d> arrives{TerrainAllocator()};
    Array<Vec3d> leaves{TerrainAllocator()};

    Result<void> Add(const Vec3d& location, const Vec3d& arrive, const Vec3d& leave) noexcept {
        auto added = locations.TryPushBack(location);
        if (added) {
            added = arrives.TryPushBack(arrive);
        }

        return added ? leaves.TryPushBack(leave) : Move(added);
    }

    // World의 값을 localToWorld의 좌표로 바꾼다. 오류: InvalidArgument(역변환이 없거나 유한하지
    // 않음).
    Result<void> ToLocal(const Mat4d& localToWorld) noexcept {
        const auto inverse = localToWorld.TryInverse();
        if (!inverse) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < locations.Size(); ++index) {
            locations[index] = inverse.Value().TransformPoint(locations[index]);
            arrives[index] = inverse.Value().TransformVector(arrives[index]);
            leaves[index] = inverse.Value().TransformVector(leaves[index]);
            if (!locations[index].IsFinite() || !arrives[index].IsFinite() ||
                !leaves[index].IsFinite()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }
};

// slot으로 떠나는 segment의 다음 것이 떠나는 끝이다. 갈림길이나 끝이거나 다음 것이 손상됐으면
// None이다.
uint32 NextSplineCopySlot(const TerrainSplineLinks& links, uint32 slot) noexcept {
    const uint32 reached = links.FarPoint(slot);
    if (links.Count(reached) != SplineCopyThrough) {
        return TerrainSplineLinks::None;
    }

    const uint32 first = links.First(reached);
    const uint32 next = first == TerrainSplineLinks::FarSlot(slot) ? links.Next(first) : first;
    return links.FarPoint(next) == TerrainSplineLinks::None ? TerrainSplineLinks::None : next;
}

void ReverseSplineCopy(Array<uint32>& slots) noexcept {
    const usize count = slots.Size();
    for (usize index = 0; index < (count + 1) / 2; ++index) {
        const uint32 kept = TerrainSplineLinks::FarSlot(slots[index]);
        slots[index] = TerrainSplineLinks::FarSlot(slots[count - 1 - index]);
        slots[count - 1 - index] = kept;
    }
}

// seed를 지나는 길에서 지나는 segment마다 떠나는 끝을 순서대로 slots에 담는다.
Result<void> CollectSplineCopy(const TerrainSplineLinks& links, uint32 seed, Array<uint32>& slots,
                               bool& isClosed) noexcept {
    const uint32 start = seed * 2;
    isClosed = false;
    // 뒤로 간 것을 먼저 담아 뒤집으면 seed의 시작까지다.
    for (uint32 slot = NextSplineCopySlot(links, TerrainSplineLinks::FarSlot(start));
         slot != TerrainSplineLinks::None; slot = NextSplineCopySlot(links, slot)) {
        if (TerrainSplineLinks::SegmentOf(slot) == seed) {
            isClosed = true;
            break;
        }

        if (auto added = slots.TryPushBack(slot); !added) {
            return added;
        }
    }

    ReverseSplineCopy(slots);
    if (auto added = slots.TryPushBack(start); !added) {
        return added;
    }

    for (uint32 slot = isClosed ? TerrainSplineLinks::None : NextSplineCopySlot(links, start);
         slot != TerrainSplineLinks::None; slot = NextSplineCopySlot(links, slot)) {
        if (auto added = slots.TryPushBack(slot); !added) {
            return added;
        }
    }

    // 갈림길을 거쳐 돌아왔어도 고리다.
    isClosed = isClosed || links.PointOf(slots[0]) == links.FarPoint(slots[slots.Size() - 1]);
    usize lowest = 0;
    for (usize index = 1; index < slots.Size(); ++index) {
        lowest = slots[index] / 2 < slots[lowest] / 2 ? index : lowest;
    }

    if (!TerrainSplineLinks::IsStart(slots[lowest])) {
        ReverseSplineCopy(slots);
        lowest = slots.Size() - 1 - lowest;
    }

    if (!isClosed || lowest == 0) {
        return Result<void>::Success();
    }

    Array<uint32> turned(TerrainAllocator());
    auto added = turned.TryAppend(slots.View().Slice(lowest, slots.Size() - lowest));
    if (added) {
        added = turned.TryAppend(slots.View().Slice(0, lowest));
    }

    if (added) {
        slots = Move(turned);
    }

    return added;
}

// slot으로 떠나는 segment의 두 끝과 접선이다. 곡선 식은 BuildTerrainSplineCurve의 것이다.
SplineCopySpan ReadSplineCopySpan(const TerrainSplineNetwork& network, uint32 slot,
                                  const Mat4d& componentToWorld) noexcept {
    const TerrainSplineSegmentValues& segment =
        network.segments[TerrainSplineLinks::SegmentOf(slot)];
    const TerrainSplinePlace start =
        TerrainSplineConnectionPlace(network.points[segment.startPoint], segment.startSocket);
    const TerrainSplinePlace end =
        TerrainSplineConnectionPlace(network.points[segment.endPoint], segment.endSocket);
    SplineCopySpan span;
    span.start = componentToWorld.TransformPoint(start.location);
    span.end = componentToWorld.TransformPoint(end.location);
    span.leave = componentToWorld.TransformVector(start.rotation.Vector() *
                                                  static_cast<double>(segment.startTangentLength));
    span.arrive = componentToWorld.TransformVector(end.rotation.Vector() *
                                                   -static_cast<double>(segment.endTangentLength));
    if (TerrainSplineLinks::IsStart(slot)) {
        return span;
    }

    return {.start = span.end, .end = span.start, .leave = -span.arrive, .arrive = -span.leave};
}

bool IsFiniteSplineCopy(const SplineCopySpan& span) noexcept {
    return span.start.IsFinite() && span.end.IsFinite() && span.leave.IsFinite() &&
           span.arrive.IsFinite();
}

// before가 끝나고 after가 시작하는 자리의 점이다. 두 자리가 다르면 둘을 곧게 잇는다.
Result<void> AddSplineCopyJoint(const SplineCopySpan& before, const SplineCopySpan& after,
                                SplineCopyPoints& points) noexcept {
    if (before.end == after.start) {
        return points.Add(after.start, before.arrive, after.leave);
    }

    const Vec3d across = after.start - before.end;
    auto added = points.Add(before.end, before.arrive, across);
    return added ? points.Add(after.start, across, after.leave) : Move(added);
}

} // namespace

Result<void> CopyTerrainSpline(const TerrainSplineNetwork& network, const Mat4d& componentToWorld,
                               uint32 segment, SplineComponent& spline) noexcept {
    TerrainSplineLinks links;
    if (auto built = links.Build(network); !built) {
        return built;
    }

    if (segment >= network.segments.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 두 끝이 같은 점인 segment는 손상된 것이다(편집이 만들지 않는다).
    const uint32 start = links.PointOf(segment * 2);
    const uint32 end = links.FarPoint(segment * 2);
    if (start == TerrainSplineLinks::None || end == TerrainSplineLinks::None || start == end) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint32> slots(TerrainAllocator());
    bool isClosed = false;
    if (auto collected = CollectSplineCopy(links, segment, slots, isClosed); !collected) {
        return collected;
    }

    Array<SplineCopySpan> spans(TerrainAllocator());
    for (const uint32 slot : slots) {
        const SplineCopySpan span = ReadSplineCopySpan(network, slot, componentToWorld);
        if (!IsFiniteSplineCopy(span)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = spans.TryPushBack(span); !added) {
            return added;
        }
    }

    SplineCopyPoints points;
    const SplineCopySpan& first = spans[0];
    const SplineCopySpan& last = spans[spans.Size() - 1];
    // 고리의 처음 자리가 벌어졌으면 들어온 자리가 마지막 점이고, 거기서 처음으로 곧게 돌아온다.
    const Vec3d closing = first.start - last.end;
    const bool isOpenJoint = isClosed && !(last.end == first.start);
    auto added = points.Add(
        first.start, isOpenJoint ? closing : (isClosed ? last.arrive : first.leave), first.leave);
    for (usize index = 1; added && index < spans.Size(); ++index) {
        added = AddSplineCopyJoint(spans[index - 1], spans[index], points);
    }

    if (added && (!isClosed || isOpenJoint)) {
        added = points.Add(last.end, last.arrive, isOpenJoint ? closing : last.arrive);
    }

    // 자기 좌표로 바꿔 두면 점을 바꾼 뒤의 접선은 실패하지 않는다.
    if (added) {
        added = points.ToLocal(spline.WorldMatrix());
    }

    if (added) {
        added =
            spline.SetSplinePoints(points.locations.View(), SplineCoordinateSpace::Local, false);
    }

    if (!added) {
        return added;
    }

    for (usize index = 0; index < points.locations.Size(); ++index) {
        (void)spline.SetTangentsAtSplinePoint(static_cast<int32>(index), points.arrives[index],
                                              points.leaves[index], SplineCoordinateSpace::Local,
                                              false);
    }

    spline.SetClosedLoop(isClosed, false);
    spline.UpdateSpline();
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
