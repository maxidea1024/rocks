// 한 지형의 spline을 고치는 묶음이다(Docs/Design/Terrain 8.12.4절). World에 쓰는 일은
// TerrainSplineEditWriter다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineComponentPlacement.h"
#include "TerrainSplineEditWriter.h"
#include "TerrainSplineOrientation.h"
#include "TerrainSplineSockets.h"

#include <Core/Containers/HashSet.h>
#include <Core/Error.h>
#include <Core/Math/InterpCurve.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 두 이웃을 이을 때 point에 이어진 segment 수다.
constexpr uint32 SplineJoinedSegments = 2;

// values의 한 끝이다.
struct SplineEnd {
    uint32 point = TerrainSplineSegmentValues::NoPoint;
    float tangentLength = 0.0f;
    TerrainSplineSocket socket;
};

// point에서 본 segment의 먼 쪽 끝이다. point가 끝이 아니면 시작 쪽이 이쪽이라고 본다.
SplineEnd FarSplineEnd(const TerrainSplineSegmentValues& values, uint32 point) noexcept {
    return values.endPoint == point
               ? SplineEnd{values.startPoint, values.startTangentLength, values.startSocket}
               : SplineEnd{values.endPoint, values.endTangentLength, values.endSocket};
}

// 두 점을 t로 섞은 폭과 감쇠다. 자리와 회전은 부르는 쪽이 넣는다.
TerrainSplinePointValues MixSplinePoints(const TerrainSplinePointValues& start,
                                         const TerrainSplinePointValues& end, float t) noexcept {
    const auto mix = [&](float TerrainSplinePointValues::* field, float minimum) noexcept {
        return math::Max(start.*field + (end.*field - start.*field) * t, minimum);
    };
    const auto mixFactor = [&](float TerrainSplinePointValues::* field) noexcept {
        return math::Min(mix(field, 0.0f), 1.0f);
    };
    TerrainSplinePointValues mixed;
    mixed.width = mix(&TerrainSplinePointValues::width, TerrainSplinePointValues::MinWidth);
    mixed.layerWidthRatio = mix(&TerrainSplinePointValues::layerWidthRatio,
                                TerrainSplinePointValues::MinLayerWidthRatio);
    mixed.sideFalloff = mix(&TerrainSplinePointValues::sideFalloff, 0.0f);
    mixed.endFalloff = mix(&TerrainSplinePointValues::endFalloff, 0.0f);
    mixed.leftSideFalloffFactor = mixFactor(&TerrainSplinePointValues::leftSideFalloffFactor);
    mixed.rightSideFalloffFactor = mixFactor(&TerrainSplinePointValues::rightSideFalloffFactor);
    mixed.leftSideLayerFalloffFactor =
        mixFactor(&TerrainSplinePointValues::leftSideLayerFalloffFactor);
    mixed.rightSideLayerFalloffFactor =
        mixFactor(&TerrainSplinePointValues::rightSideLayerFalloffFactor);
    return mixed;
}

// 있는 component의 행렬이거나, 없으면 만들 자리의 행렬이다.
Result<Mat4d> SplineComponentToWorld(World& world, ObjectHandle terrain,
                                     ObjectHandle component) noexcept {
    if (!component.IsNull()) {
        return world.With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    }

    auto placement = TerrainSplineComponentPlacement::Find(world, terrain);
    return placement ? Result<Mat4d>::Success(placement.Value().componentToWorld)
                     : Result<Mat4d>::Failure(placement.Error());
}

} // namespace

TerrainSplineEdit::TerrainSplineEdit(World& world, ObjectHandle terrain,
                                     TerrainSplineMeshSource* meshes) noexcept
    : world_(&world), meshes_(meshes), terrain_(terrain), componentToWorld_(Mat4d::Identity()),
      points_(TerrainAllocator()), segments_(TerrainAllocator()),
      originalPoints_(TerrainAllocator()), originalSegments_(TerrainAllocator()),
      segmentOrigins_(TerrainAllocator()), removed_(TerrainAllocator()) {
}

Result<TerrainSplineEdit> TerrainSplineEdit::Open(World& world, ObjectHandle terrain,
                                                  TerrainSplineMeshSource* meshes) noexcept {
    using Out = Result<TerrainSplineEdit>;
    if (auto owner = world.With<Terrain>(terrain, [](Terrain&) noexcept {}); !owner) {
        return Out::Failure(owner.Error());
    }

    TerrainSplineEdit edit(world, terrain, meshes);
    edit.component_ = TerrainSplinesComponent::Find(world, terrain);
    auto matrix = SplineComponentToWorld(world, terrain, edit.component_);
    if (!matrix) {
        return Out::Failure(matrix.Error());
    }

    edit.componentToWorld_ = matrix.Value();
    if (edit.component_.IsNull()) {
        return Out::Success(Move(edit));
    }

    auto copied = world.With<TerrainSplinesComponent>(
        edit.component_, [&edit](TerrainSplinesComponent& component) noexcept -> Result<void> {
            if (auto points = edit.originalPoints_.TryAppend(component.points.View()); !points) {
                return points;
            }

            if (auto segments = edit.originalSegments_.TryAppend(component.segments.View());
                !segments) {
                return segments;
            }

            return component.CopyNetwork(edit.original_);
        });
    if (!copied) {
        return Out::Failure(copied.Error());
    }

    if (auto network = edit.network_.TryCopyFrom(edit.original_); !network) {
        return Out::Failure(network.Error());
    }

    const usize pointCount = edit.originalPoints_.Size();
    const usize segmentCount = edit.originalSegments_.Size();
    // 지우기가 할당하지 않게 자리를 미리 잡는다.
    if (auto reserved = edit.removed_.TryReserve(pointCount + segmentCount); !reserved) {
        return Out::Failure(reserved.Error());
    }

    // 같은 객체가 목록에 거듭 있으면(손상된 자료) 첫째만 쓰고 나머지는 빈 자리로 본다. 두 번호가 한
    // 객체를 쥐면 하나를 지울 때 다른 하나가 없는 객체를 가리킨다.
    HashSet<ObjectHandle> seen(TerrainAllocator());
    const auto isFirst = [&seen](ObjectHandle object) noexcept -> Result<bool> {
        if (object.IsNull() || seen.Contains(object)) {
            return Result<bool>::Success(false);
        }

        if (auto added = seen.Add(object); !added) {
            return Result<bool>::Failure(added.Error());
        }

        return Result<bool>::Success(true);
    };
    for (usize index = 0; index < pointCount; ++index) {
        const ObjectHandle point = edit.originalPoints_[index];
        auto first = isFirst(edit.original_.points[index].isMissing ? ObjectHandle{} : point);
        if (!first) {
            return Out::Failure(first.Error());
        }

        if (!first.Value()) {
            edit.network_.points[index].isMissing = true;
        }

        if (auto added = edit.points_.TryPushBack(first.Value() ? point : ObjectHandle{}); !added) {
            return Out::Failure(added.Error());
        }
    }

    for (usize index = 0; index < segmentCount; ++index) {
        // 두 점이 모두 없는 segment도 객체가 있으면 지울 수 있게 쥔다.
        const ObjectHandle segment = edit.originalSegments_[index];
        const bool isAlive =
            !segment.IsNull() &&
            world.With<TerrainSplineSegment>(segment, [](TerrainSplineSegment&) noexcept {}).IsOk();
        auto first = isFirst(isAlive ? segment : ObjectHandle{});
        if (!first) {
            return Out::Failure(first.Error());
        }

        if (!first.Value()) {
            edit.network_.segments[index] = TerrainSplineSegmentValues{};
        }

        if (auto added = edit.segments_.TryPushBack(first.Value() ? segment : ObjectHandle{});
            !added) {
            return Out::Failure(added.Error());
        }

        if (auto added = edit.segmentOrigins_.TryPushBack(static_cast<uint32>(index)); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Move(edit));
}

uint32 TerrainSplineEdit::FindPoint(ObjectHandle point) const noexcept {
    for (uint32 index = 0; !point.IsNull() && index < points_.Size(); ++index) {
        if (points_[index] == point) {
            return index;
        }
    }

    return NoIndex;
}

uint32 TerrainSplineEdit::FindSegment(ObjectHandle segment) const noexcept {
    for (uint32 index = 0; !segment.IsNull() && index < segments_.Size(); ++index) {
        if (segments_[index] == segment) {
            return index;
        }
    }

    return NoIndex;
}

ObjectHandle TerrainSplineEdit::PointAt(uint32 point) const noexcept {
    return point < points_.Size() ? points_[point] : ObjectHandle{};
}

ObjectHandle TerrainSplineEdit::SegmentAt(uint32 segment) const noexcept {
    return segment < segments_.Size() ? segments_[segment] : ObjectHandle{};
}

bool TerrainSplineEdit::HasPoint(uint32 point) const noexcept {
    return point < network_.points.Size() && !network_.points[point].isMissing;
}

bool TerrainSplineEdit::HasSegment(uint32 segment) const noexcept {
    return segment < network_.segments.Size() &&
           (!segments_[segment].IsNull() || network_.segments[segment].startPoint != NoIndex);
}

Result<uint32> TerrainSplineEdit::AddPoint(const TerrainSplinePointValues& values) noexcept {
    if (!TerrainSplinePoint::IsValid(values)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 두 배열을 함께 늘린다. 자리를 먼저 잡아 하나만 늘어난 채 끝나지 않는다.
    const usize count = network_.points.Size() + 1;
    if (auto reserved = points_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto added = network_.points.TryPushBack(values); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    (void)points_.TryPushBack(ObjectHandle{});
    return Result<uint32>::Success(static_cast<uint32>(count - 1));
}

Result<void> TerrainSplineEdit::SetPoint(uint32 point,
                                         const TerrainSplinePointValues& values) noexcept {
    if (!HasPoint(point)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!TerrainSplinePoint::IsValid(values)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    network_.points[point] = values;
    return Result<void>::Success();
}

Result<void> TerrainSplineEdit::SetSegment(uint32 segment,
                                           const TerrainSplineSegmentValues& values) noexcept {
    if (!HasSegment(segment)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!values.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainSplineSegmentValues changed = values;
    changed.startPoint = network_.segments[segment].startPoint;
    changed.endPoint = network_.segments[segment].endPoint;
    network_.segments[segment] = changed;
    return Result<void>::Success();
}

TerrainSplineJoinRefusal TerrainSplineEdit::CheckJoin(uint32 start, uint32 end) const noexcept {
    if (!HasPoint(start) || !HasPoint(end)) {
        return TerrainSplineJoinRefusal::MissingPoint;
    }

    if (start == end) {
        return TerrainSplineJoinRefusal::SamePoint;
    }

    for (const TerrainSplineSegmentValues& segment : network_.segments) {
        if ((segment.startPoint == start && segment.endPoint == end) ||
            (segment.startPoint == end && segment.endPoint == start)) {
            return TerrainSplineJoinRefusal::AlreadyJoined;
        }
    }

    return TerrainSplineJoinRefusal::None;
}

Result<uint32> TerrainSplineEdit::Join(uint32 start, uint32 end) noexcept {
    if (CheckJoin(start, end) != TerrainSplineJoinRefusal::None) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainSplineSegmentValues values;
    const uint32 fromStart = FirstSegment(start);
    const uint32 source = fromStart != NoIndex ? fromStart : FirstSegment(end);
    if (source != NoIndex) {
        values = network_.segments[source];
    }

    values.startPoint = start;
    values.endPoint = end;
    values.startSocket = TerrainSplineSocket{};
    values.endSocket = TerrainSplineSocket{};
    // 새 객체는 자기 이름에서 난수를 정한다.
    values.randomSeed = 0;
    const usize count = network_.segments.Size() + 1;
    if (auto reserved = segments_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = segmentOrigins_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto added = network_.segments.TryPushBack(values); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    const uint32 made = static_cast<uint32>(count - 1);
    if (meshes_ != nullptr) {
        if (auto connected = ConnectNewTerrainSplineSegment(network_, made, *meshes_); !connected) {
            (void)network_.segments.TryPopBack();
            return Result<uint32>::Failure(connected.Error());
        }
    }

    TerrainSplineSegmentValues& joined = network_.segments[made];
    const float distance = static_cast<float>(
        (TerrainSplineConnectionPlace(network_.points[end], joined.endSocket).location -
         TerrainSplineConnectionPlace(network_.points[start], joined.startSocket).location)
            .Length());
    if (!math::IsFinite(distance)) {
        (void)network_.segments.TryPopBack();
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    joined.startTangentLength = distance;
    joined.endTangentLength = distance;
    (void)segments_.TryPushBack(ObjectHandle{});
    (void)segmentOrigins_.TryPushBack(NoIndex);
    AutoFlipTangents(made);
    return Result<uint32>::Success(made);
}

bool TerrainSplineEdit::CanJoinNeighbors(uint32 point) const noexcept {
    if (!HasPoint(point)) {
        return false;
    }

    uint32 neighbors[SplineJoinedSegments] = {NoIndex, NoIndex};
    uint32 count = 0;
    for (const TerrainSplineSegmentValues& segment : network_.segments) {
        if (segment.startPoint != point && segment.endPoint != point) {
            continue;
        }

        if (count == SplineJoinedSegments) {
            return false;
        }

        neighbors[count++] = FarSplineEnd(segment, point).point;
    }

    // 자기에게 이어진 segment의 먼 쪽은 자신이고, 지울 점이다.
    return count == SplineJoinedSegments && neighbors[0] != point && neighbors[1] != point &&
           CheckJoin(neighbors[0], neighbors[1]) == TerrainSplineJoinRefusal::None;
}

Result<void> TerrainSplineEdit::DeletePoint(uint32 point, bool isJoining,
                                            bool deletesLooseEnds) noexcept {
    if (!HasPoint(point)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (isJoining && CanJoinNeighbors(point)) {
        const uint32 kept = FirstSegment(point);
        uint32 removed = kept + 1;
        while (network_.segments[removed].startPoint != point &&
               network_.segments[removed].endPoint != point) {
            ++removed;
        }

        const SplineEnd far = FarSplineEnd(network_.segments[removed], point);
        TerrainSplineSegmentValues& values = network_.segments[kept];
        if (values.startPoint == point) {
            values.startPoint = far.point;
            values.startTangentLength = far.tangentLength;
            values.startSocket = far.socket;
        } else {
            values.endPoint = far.point;
            values.endTangentLength = far.tangentLength;
            values.endSocket = far.socket;
        }

        if (auto deleted = RemoveSegment(removed, false, point); !deleted) {
            return deleted;
        }

        return RemovePoint(point);
    }

    for (uint32 segment = 0; segment < network_.segments.Size(); ++segment) {
        const TerrainSplineSegmentValues& values = network_.segments[segment];
        if (values.startPoint != point && values.endPoint != point) {
            continue;
        }

        if (auto deleted = RemoveSegment(segment, deletesLooseEnds, point); !deleted) {
            return deleted;
        }
    }

    return RemovePoint(point);
}

Result<void> TerrainSplineEdit::DeleteSegment(uint32 segment, bool deletesLooseEnds) noexcept {
    return HasSegment(segment) ? RemoveSegment(segment, deletesLooseEnds, NoIndex)
                               : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> TerrainSplineEdit::RemoveSegment(uint32 segment, bool deletesLooseEnds,
                                              uint32 keptPoint) noexcept {
    const uint32 ends[] = {network_.segments[segment].startPoint,
                           network_.segments[segment].endPoint};
    if (!segments_[segment].IsNull()) {
        if (auto added = removed_.TryPushBack(segments_[segment]); !added) {
            return added;
        }
    }

    segments_[segment] = ObjectHandle{};
    network_.segments[segment] = TerrainSplineSegmentValues{};
    for (const uint32 end : ends) {
        if (deletesLooseEnds && end != keptPoint && HasPoint(end) &&
            network_.ConnectionCount(end) == 0) {
            if (auto deleted = RemovePoint(end); !deleted) {
                return deleted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEdit::RemovePoint(uint32 point) noexcept {
    if (!points_[point].IsNull()) {
        if (auto added = removed_.TryPushBack(points_[point]); !added) {
            return added;
        }
    }

    points_[point] = ObjectHandle{};
    network_.points[point] = TerrainSplinePointValues{};
    network_.points[point].isMissing = true;
    return Result<void>::Success();
}

Result<uint32> TerrainSplineEdit::Split(uint32 segment, const Vec3d& location) noexcept {
    using Out = Result<uint32>;
    if (!HasSegment(segment)) {
        return Out::Failure(ErrorCode::NotFound);
    }

    const TerrainSplineSegmentValues whole = network_.segments[segment];
    if (!HasPoint(whole.startPoint) || !HasPoint(whole.endPoint) || !location.IsFinite()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainSplinePointValues& start = network_.points[whole.startPoint];
    const TerrainSplinePointValues& end = network_.points[whole.endPoint];
    InterpCurve<Vec3d> curve(TerrainAllocator());
    if (auto built =
            BuildTerrainSplineCurve(TerrainSplineConnectionPlace(start, whole.startSocket),
                                    TerrainSplineConnectionPlace(end, whole.endSocket),
                                    whole.startTangentLength, whole.endTangentLength, curve);
        !built) {
        return Out::Failure(built.Error());
    }

    auto nearest = curve.TryFindNearest(location);
    if (!nearest) {
        return Out::Failure(nearest.Error());
    }

    const float t = math::Clamp(nearest.Value().input, 0.0f, 1.0f);
    const Vec3d tangent = curve.EvalDerivative(t);
    const float tangentLength = static_cast<float>(tangent.Length());
    TerrainSplinePointValues middle = MixSplinePoints(start, end, t);
    middle.location = curve.Eval(t);
    middle.rotation = Rotator<double>::FromDirection(tangent);
    middle.rotation.roll =
        start.rotation.roll + (end.rotation.roll - start.rotation.roll) * static_cast<double>(t);

    TerrainSplineSegmentValues after = whole;
    after.startTangentLength = tangentLength * (1.0f - t);
    after.endTangentLength = whole.endTangentLength * (1.0f - t);
    after.startSocket = TerrainSplineSocket{};
    after.randomSeed = 0;
    TerrainSplineSegmentValues before = whole;
    before.startTangentLength = whole.startTangentLength * t;
    before.endTangentLength = -tangentLength * t;
    before.endSocket = TerrainSplineSocket{};
    if (!math::IsFinite(after.startTangentLength) || !math::IsFinite(before.endTangentLength)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 넣기가 중간에 실패하지 않게 자리를 먼저 잡는다.
    const usize count = network_.segments.Size() + 1;
    if (auto reserved = network_.segments.TryEnsureCapacity(count); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto reserved = segments_.TryEnsureCapacity(count); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto reserved = segmentOrigins_.TryEnsureCapacity(count); !reserved) {
        return Out::Failure(reserved.Error());
    }

    auto point = AddPoint(middle);
    if (!point) {
        return point;
    }

    before.endPoint = point.Value();
    after.startPoint = point.Value();
    network_.segments[segment] = before;
    const usize position = static_cast<usize>(segment) + 1;
    (void)network_.segments.TryInsert(after, position);
    (void)segments_.TryInsert(ObjectHandle{}, position);
    (void)segmentOrigins_.TryInsert(NoIndex, position);
    return point;
}

void TerrainSplineEdit::Flip(uint32 segment) noexcept {
    if (!HasSegment(segment)) {
        return;
    }

    TerrainSplineSegmentValues& values = network_.segments[segment];
    const TerrainSplineSegmentValues before = values;
    values.startPoint = before.endPoint;
    values.startTangentLength = before.endTangentLength;
    values.startSocket = before.endSocket;
    values.endPoint = before.startPoint;
    values.endTangentLength = before.startTangentLength;
    values.endSocket = before.startSocket;
}

Result<void> TerrainSplineEdit::SetConnections(uint32 point, bool isAll) noexcept {
    if (!HasPoint(point)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return meshes_ == nullptr ? Result<void>::Success()
                              : ReconnectTerrainSplinePoint(network_, point, isAll, *meshes_);
}

void TerrainSplineEdit::AutoRotate(uint32 point, bool isForward) noexcept {
    AutoRotateTerrainSplinePoint(network_, point, isForward);
}

void TerrainSplineEdit::AutoFlipTangents(uint32 segment) noexcept {
    AutoFlipTerrainSplineTangents(network_, segment);
}

uint32 TerrainSplineEdit::FirstSegment(uint32 point) const noexcept {
    for (uint32 index = 0; index < network_.segments.Size(); ++index) {
        const TerrainSplineSegmentValues& segment = network_.segments[index];
        if (segment.startPoint == point || segment.endPoint == point) {
            return index;
        }
    }

    return NoIndex;
}

Result<usize> TerrainSplineEdit::CopyPart(Span<const uint32> points, Span<const uint32> segments,
                                          TerrainSplineNetwork& out) const noexcept {
    using Out = Result<usize>;
    out.points.Clear();
    out.segments.Clear();
    usize skipped = 0;
    // 점과 segment가 out의 몇째인지다. 없으면 NoIndex다.
    Array<uint32> copiedPoints(TerrainAllocator());
    Array<bool> isCopied(TerrainAllocator());
    if (auto sized = copiedPoints.TryResize(network_.points.Size()); !sized) {
        return Out::Failure(sized.Error());
    }

    if (auto sized = isCopied.TryResize(network_.segments.Size()); !sized) {
        return Out::Failure(sized.Error());
    }

    for (uint32& copied : copiedPoints) {
        copied = NoIndex;
    }

    for (bool& copied : isCopied) {
        copied = false;
    }

    // 손상된 것은 더할 수 없다. 하나 때문에 모두 못 더하지 않게 여기서 뺀다.
    const auto isUsable = [&](uint32 point) noexcept {
        return HasPoint(point) && TerrainSplinePoint::IsValid(network_.points[point]);
    };
    const auto copyPoint = [&](uint32 point) noexcept -> Result<void> {
        if (!isUsable(point) || copiedPoints[point] != NoIndex) {
            return Result<void>::Success();
        }

        copiedPoints[point] = static_cast<uint32>(out.points.Size());
        return out.points.TryPushBack(network_.points[point]);
    };
    for (const uint32 point : points) {
        if (HasPoint(point) && !isUsable(point)) {
            ++skipped;
        } else if (auto copied = copyPoint(point); !copied) {
            return Out::Failure(copied.Error());
        }
    }

    for (const uint32 segment : segments) {
        if (!HasSegment(segment) || isCopied[segment]) {
            continue;
        }

        TerrainSplineSegmentValues values = network_.segments[segment];
        if (!isUsable(values.startPoint) || !isUsable(values.endPoint) ||
            values.startPoint == values.endPoint || !values.IsFinite()) {
            ++skipped;
            continue;
        }

        isCopied[segment] = true;
        auto copied = copyPoint(values.startPoint);
        if (copied) {
            copied = copyPoint(values.endPoint);
        }

        if (copied) {
            values.startPoint = copiedPoints[values.startPoint];
            values.endPoint = copiedPoints[values.endPoint];
            copied = out.segments.TryPushBack(values);
        }

        if (!copied) {
            return Out::Failure(copied.Error());
        }
    }

    return Out::Success(skipped);
}

Result<void> TerrainSplineEdit::AddNetwork(const TerrainSplineNetwork& network) noexcept {
    for (const TerrainSplinePointValues& point : network.points) {
        if (!TerrainSplinePoint::IsValid(point)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const TerrainSplineSegmentValues& segment : network.segments) {
        if (segment.startPoint >= network.points.Size() ||
            segment.endPoint >= network.points.Size() || segment.startPoint == segment.endPoint ||
            !segment.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 적힌 socket의 자리는 복사했을 때의 것이라 메시의 지금 것으로 맞춘다.
    TerrainSplineNetwork connected;
    if (auto copied = connected.TryCopyFrom(network); !copied) {
        return copied;
    }

    for (uint32 point = 0; meshes_ != nullptr && point < connected.points.Size(); ++point) {
        if (auto made = ReconnectTerrainSplinePoint(connected, point, false, *meshes_); !made) {
            return made;
        }
    }

    // 자리를 먼저 모두 잡아 일부만 더한 채 끝나지 않는다.
    const usize pointCount = network_.points.Size() + network.points.Size();
    const usize segmentCount = network_.segments.Size() + network.segments.Size();
    auto reserved = network_.points.TryEnsureCapacity(pointCount);
    if (reserved) {
        reserved = points_.TryEnsureCapacity(pointCount);
    }

    if (reserved) {
        reserved = network_.segments.TryEnsureCapacity(segmentCount);
    }

    if (reserved) {
        reserved = segments_.TryEnsureCapacity(segmentCount);
    }

    if (reserved) {
        reserved = segmentOrigins_.TryEnsureCapacity(segmentCount);
    }

    if (!reserved) {
        return reserved;
    }

    const uint32 firstPoint = static_cast<uint32>(network_.points.Size());
    for (const TerrainSplinePointValues& point : network.points) {
        (void)network_.points.TryPushBack(point);
        (void)points_.TryPushBack(ObjectHandle{});
    }

    for (const TerrainSplineSegmentValues& segment : connected.segments) {
        TerrainSplineSegmentValues values = segment;
        values.startPoint += firstPoint;
        values.endPoint += firstPoint;
        (void)network_.segments.TryPushBack(values);
        (void)segments_.TryPushBack(ObjectHandle{});
        (void)segmentOrigins_.TryPushBack(NoIndex);
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEdit::PlaceLike(const TerrainSplineEdit& from) noexcept {
    if (from.component_.IsNull()) {
        return Result<void>::Success();
    }

    if (!component_.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto placement = TerrainSplineComponentPlacement::FindLike(*world_, terrain_, from.component_);
    if (!placement) {
        return Result<void>::Failure(placement.Error());
    }

    placedLike_ = from.component_;
    componentToWorld_ = placement.Value().componentToWorld;
    return Result<void>::Success();
}

Result<bool> TerrainSplineEdit::Apply(TerrainChangeSink& sink) noexcept {
    TerrainSplineEditWriter writer(*this, sink);
    return writer.Run();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
