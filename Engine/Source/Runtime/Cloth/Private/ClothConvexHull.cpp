#include "ClothConvexHull.h"
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Cloth/ClothMath.h>
#include "ClothExactOrient.h"
#include "ClothHullSparseSet.h"

// 원본: GeometryCore/Private/CompGeom/ConvexHull3.cpp(TExtremePoints3::Init :22–174,
// FHullConnectivity :177–761, Solve :790–870, GetFaces :872–977, WalkBorder :1465–1510). float 식은
// 9장 머리 규칙(FMA 묶기 없음, 왼쪽부터)을 따른다.
namespace rocks::cloth_convex {

namespace {

// TMathUtil<float>::Epsilon(FLT_EPSILON)이다.
constexpr float ClothHullEpsilon = 1.1920928955078125e-7f;
constexpr int32 ClothHullNone = -1;

// UE TExtremePoints3 결과다.
struct ClothHullExtremes {
    int32 dimension = 0;
    int32 extreme[4] = {0, 0, 0, 0};
};

// UE FHullConnectivity::FVisiblePoints다. 평면은 double(FPlane3d)이다.
struct ClothHullVisible {
    explicit ClothHullVisible(Allocator& allocator) noexcept : indices(allocator) {
    }

    Array<int32> indices;
    int32 maxIndex = ClothHullNone;
    double maxValue = -NumericLimits<double>::Max();
    Vec3d normal;
    double constant = 0.0;
};

// UE FNewTriangle이다(지평선 변과 그 건너편 삼각형).
struct ClothHullNewTriangle {
    int32 edgeFirst = 0;
    int32 edgeSecond = 0;
    int32 connected = 0;
};

// hull 한 번 풀이의 작업 상태다.
struct ClothHullWork {
    explicit ClothHullWork(Allocator& allocator) noexcept
        : visible(allocator), withPoints(allocator), toDelete(allocator), toAdd(allocator),
          unclaimed(allocator), moved(allocator) {
    }

    Span<const Vec3> points;
    Array<int32>* triangles = nullptr;
    Array<int32>* neighbors = nullptr;
    Array<ClothHullVisible> visible;
    ClothHullSparseSet withPoints;
    // UE TSet<int32>(넣기·찾기만 — 순회는 삽입 차례)다.
    Array<int32> toDelete;
    Array<ClothHullNewTriangle> toAdd;
    Array<int32> unclaimed;
    Array<int32> moved;
};

float ClothHullLength(const Vec3& value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

// GeometryCore Normalize(v, 0): 길이 > 0이면 × (1 / 길이), 아니면 0.
void ClothHullNormalizeZero(Vec3& value) noexcept {
    const float length = ClothHullLength(value);
    if (length > 0.0f) {
        const float inverse = 1.0f / length;
        value.x *= inverse;
        value.y *= inverse;
        value.z *= inverse;
        return;
    }

    value = Vec3(0.0f, 0.0f, 0.0f);
}

// UE TVector::Normalize(tolerance): 제곱합 > tolerance면 × InvSqrt(제곱합)하고 참.
bool ClothHullNormalizeTolerance(Vec3& value, float tolerance) noexcept {
    const float squareSum = value.x * value.x + value.y * value.y + value.z * value.z;
    if (squareSum > tolerance) {
        const float scale = cloth_math::InvSqrt(squareSum);
        value.x *= scale;
        value.y *= scale;
        value.z *= scale;
        return true;
    }

    return false;
}

// GeometryCore VectorUtil::Normal(a, b, c) = Normalized((c − a) × (b − a))(float).
Vec3 ClothHullNormalFloat(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    Vec3 normal = Cross(c - a, b - a);
    ClothHullNormalizeZero(normal);
    return normal;
}

float ClothHullComponent(const Vec3& value, int32 axis) noexcept {
    return value[static_cast<usize>(axis)];
}

// UE TExtremePoints3<float>::Init(ε = FLT_EPSILON, 모든 점 통과 — 11.5.3절).
ClothHullExtremes ClothHullFindExtremes(Span<const Vec3> points) noexcept {
    ClothHullExtremes result;
    const usize count = points.Size();
    if (count == 0) {
        return result;
    }

    float minimum[3] = {points[0].x, points[0].y, points[0].z};
    float maximum[3] = {points[0].x, points[0].y, points[0].z};
    int32 minimumIndex[3] = {0, 0, 0};
    int32 maximumIndex[3] = {0, 0, 0};
    for (usize index = 1; index < count; ++index) {
        for (int32 axis = 0; axis < 3; ++axis) {
            const float value = ClothHullComponent(points[index], axis);
            if (value < minimum[axis]) {
                minimum[axis] = value;
                minimumIndex[axis] = static_cast<int32>(index);
            } else if (value > maximum[axis]) {
                maximum[axis] = value;
                maximumIndex[axis] = static_cast<int32>(index);
            }
        }
    }

    float maxRange = maximum[0] - minimum[0];
    int32 maxRangeAxis = 0;
    for (int32 axis = 1; axis < 3; ++axis) {
        const float range = maximum[axis] - minimum[axis];
        if (range > maxRange) {
            maxRange = range;
            maxRangeAxis = axis;
        }
    }

    result.extreme[0] = minimumIndex[maxRangeAxis];
    result.extreme[1] = maximumIndex[maxRangeAxis];
    if (maxRange <= ClothHullEpsilon) {
        result.dimension = 0;
        return result;
    }

    const Vec3 origin = points[static_cast<usize>(result.extreme[0])];
    Vec3 basis0 = points[static_cast<usize>(result.extreme[1])] - origin;
    ClothHullNormalizeZero(basis0);

    // 선 (origin, basis0)에서 가장 먼 점(UE TLine3::DistanceSquared).
    float maxDistanceSquared = 0.0f;
    for (usize index = 0; index < count; ++index) {
        const Vec3& point = points[index];
        const float t = Dot(point - origin, basis0);
        const Vec3 projected(origin.x + t * basis0.x, origin.y + t * basis0.y,
                             origin.z + t * basis0.z);
        const Vec3 difference = projected - point;
        const float distanceSquared =
            difference.x * difference.x + difference.y * difference.y + difference.z * difference.z;
        if (distanceSquared > maxDistanceSquared) {
            maxDistanceSquared = distanceSquared;
            result.extreme[2] = static_cast<int32>(index);
        }
    }

    if (math::Sqrt(maxDistanceSquared) <= ClothHullEpsilon * maxRange) {
        result.dimension = 1;
        return result;
    }

    Vec3 basis1 = points[static_cast<usize>(result.extreme[2])] - origin;
    const float along = Dot(basis0, basis1);
    basis1 =
        Vec3(basis1.x - along * basis0.x, basis1.y - along * basis0.y, basis1.z - along * basis0.z);
    if (!ClothHullNormalizeTolerance(basis1, ClothHullEpsilon)) {
        result.dimension = 1;
        return result;
    }

    Vec3 basis2 = Cross(basis0, basis1);
    if (!ClothHullNormalizeTolerance(basis2, ClothHullEpsilon)) {
        result.dimension = 1;
        return result;
    }

    // 평면 (basis2, origin)에서 |거리|가 가장 큰 점(UE TPlane3::DistanceTo — float 식).
    const float constant = Dot(basis2, origin);
    float maxDistance = 0.0f;
    float maxSign = 0.0f;
    for (usize index = 0; index < count; ++index) {
        const float signedDistance = Dot(basis2, points[index]) - constant;
        const float distance = signedDistance < 0.0f ? -signedDistance : signedDistance;
        if (distance > maxDistance) {
            maxDistance = distance;
            maxSign = signedDistance > 0.0f ? 1.0f : (signedDistance < 0.0f ? -1.0f : 0.0f);
            result.extreme[3] = static_cast<int32>(index);
        }
    }

    if (maxDistance <= ClothHullEpsilon * maxRange) {
        result.dimension = 2;
        return result;
    }

    if (maxSign > 0.0f) {
        const int32 swapped = result.extreme[2];
        result.extreme[2] = result.extreme[3];
        result.extreme[3] = swapped;
    }

    result.dimension = 3;
    return result;
}

const Vec3& ClothHullPoint(const ClothHullWork& work, int32 index) noexcept {
    return work.points[static_cast<usize>(index)];
}

int32 ClothHullVertex(const Array<int32>& triangles, int32 triangle, int32 corner) noexcept {
    return triangles[static_cast<usize>(triangle) * 3 + static_cast<usize>(corner)];
}

int32& ClothHullNeighbor(Array<int32>& neighbors, int32 triangle, int32 edge) noexcept {
    return neighbors[static_cast<usize>(triangle) * 3 + static_cast<usize>(edge)];
}

int32 ClothHullTriangleCount(const ClothHullWork& work) noexcept {
    return static_cast<int32>(work.triangles->Size() / 3);
}

// 삼각형에서 정점의 자리(FIndex3i::IndexOf)이고, 없으면 −1이다.
int32 ClothHullIndexOf(const Array<int32>& triangles, int32 triangle, int32 vertex) noexcept {
    for (int32 corner = 0; corner < 3; ++corner) {
        if (ClothHullVertex(triangles, triangle, corner) == vertex) {
            return corner;
        }
    }

    return ClothHullNone;
}

bool ClothHullIsVisible(const ClothHullWork& work, int32 triangle, const Vec3& point) noexcept {
    const Array<int32>& triangles = *work.triangles;
    return ClothOrient3Sign(ClothHullPoint(work, ClothHullVertex(triangles, triangle, 0)),
                            ClothHullPoint(work, ClothHullVertex(triangles, triangle, 1)),
                            ClothHullPoint(work, ClothHullVertex(triangles, triangle, 2)),
                            point) > 0;
}

// FVisiblePoints::SetPlane: FPlane3d(double 세 점) — 법선 = Normalized((c − a) × (b − a)), 상수 =
// n·a.
void ClothHullSetPlane(const ClothHullWork& work, int32 triangle,
                       ClothHullVisible& visible) noexcept {
    const Array<int32>& triangles = *work.triangles;
    const Vec3d a =
        cloth_math::ToDouble(ClothHullPoint(work, ClothHullVertex(triangles, triangle, 0)));
    const Vec3d b =
        cloth_math::ToDouble(ClothHullPoint(work, ClothHullVertex(triangles, triangle, 1)));
    const Vec3d c =
        cloth_math::ToDouble(ClothHullPoint(work, ClothHullVertex(triangles, triangle, 2)));
    Vec3d normal = Cross(c - a, b - a);
    const double length =
        math::Sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    if (length > 0.0) {
        const double inverse = 1.0 / length;
        normal = Vec3d(normal.x * inverse, normal.y * inverse, normal.z * inverse);
    } else {
        normal = Vec3d(0.0, 0.0, 0.0);
    }

    visible.normal = normal;
    visible.constant = Dot(normal, a);
}

double ClothHullPlaneDistance(const ClothHullVisible& visible, const Vec3& point) noexcept {
    return Dot(visible.normal, cloth_math::ToDouble(point)) - visible.constant;
}

Result<void> ClothHullAddPoint(ClothHullVisible& visible, int32 index, double value) noexcept {
    if (value > visible.maxValue) {
        visible.maxValue = value;
        visible.maxIndex = index;
    }

    return visible.indices.TryPushBack(index);
}

void ClothHullResetVisible(ClothHullVisible& visible) noexcept {
    visible.indices.Clear();
    visible.maxIndex = ClothHullNone;
    visible.maxValue = -NumericLimits<double>::Max();
}

// UE BuildNeighbors(첫 사면체만): neighbors[t][j] = 변 (v[j + 1], v[j])를 가진 삼각형.
void ClothHullBuildNeighbors(ClothHullWork& work) noexcept {
    const Array<int32>& triangles = *work.triangles;
    const int32 count = ClothHullTriangleCount(work);
    for (int32 triangle = 0; triangle < count; ++triangle) {
        for (int32 edge = 0; edge < 3; ++edge) {
            const int32 first = ClothHullVertex(triangles, triangle, edge);
            const int32 second = ClothHullVertex(triangles, triangle, (edge + 1) % 3);
            int32 found = ClothHullNone;
            for (int32 other = 0; other < count; ++other) {
                for (int32 corner = 0; corner < 3; ++corner) {
                    if (ClothHullVertex(triangles, other, corner) == second &&
                        ClothHullVertex(triangles, other, (corner + 1) % 3) == first) {
                        found = other;
                    }
                }
            }

            ClothHullNeighbor(*work.neighbors, triangle, edge) = found;
        }
    }
}

// UE InitVisibility: 삼각형 차례로, 배정되지 않은 점 차례로 보이는 첫 삼각형에 넣는다.
Result<void> ClothHullInitVisibility(ClothHullWork& work,
                                     const ClothHullExtremes& extremes) noexcept {
    const usize pointCount = work.points.Size();
    Array<bool> assigned(work.visible.GetAllocator());
    if (auto resized = assigned.TryResize(pointCount); !resized) {
        return resized;
    }

    for (usize index = 0; index < pointCount; ++index) {
        assigned[index] = false;
    }

    for (int32 corner = 0; corner < 4; ++corner) {
        assigned[static_cast<usize>(extremes.extreme[corner])] = true;
    }

    const int32 count = ClothHullTriangleCount(work);
    for (int32 triangle = 0; triangle < count; ++triangle) {
        auto emplaced = work.visible.TryEmplaceBack(work.visible.GetAllocator());
        if (!emplaced) {
            return Result<void>::Failure(emplaced.Error());
        }

        ClothHullVisible& visible = *emplaced.Value();
        ClothHullSetPlane(work, triangle, visible);
        for (usize index = 0; index < pointCount; ++index) {
            if (assigned[index]) {
                continue;
            }

            const Vec3& point = work.points[index];
            const double distance = ClothHullPlaneDistance(visible, point);
            if (ClothHullIsVisible(work, triangle, point)) {
                if (visible.indices.IsEmpty()) {
                    if (auto added = work.withPoints.Add(triangle); !added) {
                        return added;
                    }
                }

                if (auto added = ClothHullAddPoint(visible, static_cast<int32>(index), distance);
                    !added) {
                    return added;
                }

                assigned[index] = true;
            }
        }
    }

    return Result<void>::Success();
}

// UE ClearVisiblePointsData: 보이는 점을 "다시 배정할 점" 끝에 붙이고 비운다.
Result<void> ClothHullClearVisible(ClothHullWork& work, int32 triangle) noexcept {
    ClothHullVisible& visible = work.visible[static_cast<usize>(triangle)];
    if (visible.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    work.withPoints.Remove(triangle);
    if (auto appended = work.unclaimed.TryAppend(
            Span<const int32>(visible.indices.Data(), visible.indices.Size()));
        !appended) {
        return appended;
    }

    ClothHullResetVisible(visible);
    return Result<void>::Success();
}

// UE HorizonHelper(11.5.4절 6.1): 보이는 삼각형을 지우기 목록에 넣고 지평선 변을 추가 목록에
// 붙인다. 지평선 너머(보이지 않음)면 거짓이다.
Result<bool> ClothHullHorizon(ClothHullWork& work, const Vec3& point, int32 triangle,
                              int32 crossedEdgeFirst) noexcept {
    if (crossedEdgeFirst != ClothHullNone && !ClothHullIsVisible(work, triangle, point)) {
        return Result<bool>::Success(false);
    }

    if (auto pushed = work.toDelete.TryPushBack(triangle); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    if (auto cleared = ClothHullClearVisible(work, triangle); !cleared) {
        return Result<bool>::Failure(cleared.Error());
    }

    const int32 vertices[3] = {ClothHullVertex(*work.triangles, triangle, 0),
                               ClothHullVertex(*work.triangles, triangle, 1),
                               ClothHullVertex(*work.triangles, triangle, 2)};
    int32 firstOffset = 0;
    int32 endOffset = 3;
    if (crossedEdgeFirst > ClothHullNone) {
        firstOffset = ClothHullIndexOf(*work.triangles, triangle, crossedEdgeFirst) + 1;
        endOffset = firstOffset + 3;
    }

    for (int32 offset = firstOffset; offset < endOffset; ++offset) {
        const int32 across = ClothHullNeighbor(*work.neighbors, triangle, offset % 3);
        if (work.toDelete.Contains(across)) {
            continue;
        }

        const int32 edgeSecond = vertices[(offset + 1) % 3];
        auto beyond = ClothHullHorizon(work, point, across, edgeSecond);
        if (!beyond) {
            return beyond;
        }

        if (!beyond.Value()) {
            ClothHullNewTriangle added;
            added.edgeFirst = vertices[offset % 3];
            added.edgeSecond = edgeSecond;
            added.connected = across;
            if (auto pushed = work.toAdd.TryPushBack(added); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }
    }

    return Result<bool>::Success(true);
}

// UE UpdateNeighbors: 삼각형의 이웃이 이 삼각형을 가리키는 역참조를 newIndex로 바꾼다.
void ClothHullRelinkNeighbors(ClothHullWork& work, int32 triangle, int32 newIndex) noexcept {
    const int32 count = ClothHullTriangleCount(work);
    for (int32 edge = 0; edge < 3; ++edge) {
        const int32 neighbor = ClothHullNeighbor(*work.neighbors, triangle, edge);
        if (neighbor > ClothHullNone && neighbor < count) {
            for (int32 back = 0; back < 3; ++back) {
                int32& link = ClothHullNeighbor(*work.neighbors, neighbor, back);
                if (link == triangle) {
                    link = newIndex;
                    break;
                }
            }
        }
    }
}

// UE DeleteTriangles(11.5.4절 6.3): 지우기 목록 차례로, 끝 삼각형을 그 자리로 옮겨 지운다.
Result<void> ClothHullDeleteTriangles(ClothHullWork& work) noexcept {
    work.moved.Clear();
    for (usize deleteIndex = 0; deleteIndex < work.toDelete.Size(); ++deleteIndex) {
        const int32 triangle = work.toDelete[deleteIndex];
        if (triangle >= ClothHullTriangleCount(work)) {
            continue;
        }

        ClothHullRelinkNeighbors(work, triangle, ClothHullNone);
        int32 last = ClothHullTriangleCount(work) - 1;
        while (triangle < last && work.toDelete.Contains(last) && !work.moved.Contains(last)) {
            work.withPoints.Remove(last);
            ClothHullRelinkNeighbors(work, last, ClothHullNone);
            --last;
        }

        if (triangle < last) {
            if (auto pushed = work.moved.TryPushBack(triangle); !pushed) {
                return pushed;
            }

            ClothHullRelinkNeighbors(work, last, triangle);
            for (int32 corner = 0; corner < 3; ++corner) {
                ClothHullNeighbor(*work.neighbors, triangle, corner) =
                    ClothHullNeighbor(*work.neighbors, last, corner);
                (*work.triangles)[static_cast<usize>(triangle) * 3 + static_cast<usize>(corner)] =
                    ClothHullVertex(*work.triangles, last, corner);
            }

            work.visible[static_cast<usize>(triangle)] =
                static_cast<ClothHullVisible&&>(work.visible[static_cast<usize>(last)]);
            if (work.withPoints.Remove(last)) {
                if (auto added = work.withPoints.Add(triangle); !added) {
                    return added;
                }
            }
        } else {
            work.withPoints.Remove(triangle);
        }

        const usize kept = static_cast<usize>(last);
        const usize current = static_cast<usize>(ClothHullTriangleCount(work));
        if (auto removed = work.triangles->TryRemoveAt(kept * 3, (current - kept) * 3); !removed) {
            return removed;
        }

        if (auto removed = work.neighbors->TryRemoveAt(kept * 3, (current - kept) * 3); !removed) {
            return removed;
        }

        if (auto removed = work.visible.TryRemoveAt(kept, current - kept); !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

// UE UpdateHullWithNewPoint(11.5.4절 6 — 퇴화 변 문턱 0).
Result<void> ClothHullAddHullPoint(ClothHullWork& work, int32 startTriangle,
                                   int32 pointIndex) noexcept {
    const Vec3 point = ClothHullPoint(work, pointIndex);
    work.unclaimed.Clear();
    work.toDelete.Clear();
    work.toAdd.Clear();
    if (auto horizon = ClothHullHorizon(work, point, startTriangle, ClothHullNone); !horizon) {
        return Result<void>::Failure(horizon.Error());
    }

    const int32 newStart = ClothHullTriangleCount(work);
    const int32 addCount = static_cast<int32>(work.toAdd.Size());
    for (int32 addIndex = 0; addIndex < addCount; ++addIndex) {
        const ClothHullNewTriangle added = work.toAdd[static_cast<usize>(addIndex)];
        const int32 newTriangle = ClothHullTriangleCount(work);
        const int32 vertices[3] = {pointIndex, added.edgeFirst, added.edgeSecond};
        if (auto pushed = work.triangles->TryAppend(Span<const int32>(vertices)); !pushed) {
            return pushed;
        }

        const int32 previous = newStart + ((addIndex - 1 + addCount) % addCount);
        const int32 next = newStart + ((addIndex + 1) % addCount);
        const int32 links[3] = {previous, added.connected, next};
        if (auto pushed = work.neighbors->TryAppend(Span<const int32>(links)); !pushed) {
            return pushed;
        }

        // UE UpdateNeighbor: 건너편 삼각형의 변 첫 정점 B 자리 이웃을 새 삼각형으로.
        const int32 corner = ClothHullIndexOf(*work.triangles, added.connected, added.edgeSecond);
        ROCKS_ASSERT(corner != ClothHullNone);
        ClothHullNeighbor(*work.neighbors, added.connected, corner) = newTriangle;

        auto emplaced = work.visible.TryEmplaceBack(work.visible.GetAllocator());
        if (!emplaced) {
            return Result<void>::Failure(emplaced.Error());
        }

        ClothHullVisible& visible = *emplaced.Value();
        ClothHullSetPlane(work, newTriangle, visible);
        usize unclaimedIndex = 0;
        while (unclaimedIndex < work.unclaimed.Size()) {
            const int32 unclaimedPoint = work.unclaimed[unclaimedIndex];
            const Vec3& candidate = ClothHullPoint(work, unclaimedPoint);
            if (ClothHullIsVisible(work, newTriangle, candidate)) {
                if (auto addedPoint = ClothHullAddPoint(visible, unclaimedPoint,
                                                        ClothHullPlaneDistance(visible, candidate));
                    !addedPoint) {
                    return addedPoint;
                }

                if (auto removed = work.unclaimed.TryRemoveAtSwap(unclaimedIndex); !removed) {
                    return removed;
                }

                continue;
            }

            ++unclaimedIndex;
        }

        if (!visible.indices.IsEmpty()) {
            if (auto addedSet = work.withPoints.Add(newTriangle); !addedSet) {
                return addedSet;
            }
        }
    }

    return ClothHullDeleteTriangles(work);
}

// UE WalkBorder: 묶음 테두리 정점을 차례로 모은다.
struct ClothHullVisit {
    int32 triangle = 0;
    int32 edge = 0;
};

ClothHullVisit ClothHullCrossEdge(const ClothConvexHull& hull, int32 triangle,
                                  int32 edge) noexcept {
    ClothHullVisit visit;
    visit.triangle = hull.neighbors[static_cast<usize>(triangle) * 3 + static_cast<usize>(edge)];
    const int32 second = ClothHullVertex(hull.triangles, triangle, edge + 1 < 3 ? edge + 1 : 0);
    visit.edge = ClothHullIndexOf(hull.triangles, visit.triangle, second);
    return visit;
}

Result<void> ClothHullWalkBorder(const ClothConvexHull& hull, const Array<int32>& groups,
                                 int32 group, int32 start, Array<int32>& border) noexcept {
    const usize count = hull.triangles.Size() / 3;
    Array<bool> visited(border.GetAllocator());
    if (auto resized = visited.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        visited[index] = false;
    }

    Array<ClothHullVisit> stack(border.GetAllocator());
    visited[static_cast<usize>(start)] = true;
    for (int32 edge = 2; edge >= 0; --edge) {
        if (auto pushed = stack.TryPushBack(ClothHullCrossEdge(hull, start, edge)); !pushed) {
            return pushed;
        }
    }

    while (!stack.IsEmpty()) {
        const ClothHullVisit visit = stack.TryPopBack().Value();
        if (groups[static_cast<usize>(visit.triangle)] != group) {
            if (auto pushed =
                    border.TryPushBack(ClothHullVertex(hull.triangles, visit.triangle, visit.edge));
                !pushed) {
                return pushed;
            }

            continue;
        }

        if (visited[static_cast<usize>(visit.triangle)]) {
            continue;
        }

        visited[static_cast<usize>(visit.triangle)] = true;
        if (auto pushed =
                stack.TryPushBack(ClothHullCrossEdge(hull, visit.triangle, (visit.edge + 2) % 3));
            !pushed) {
            return pushed;
        }

        if (auto pushed =
                stack.TryPushBack(ClothHullCrossEdge(hull, visit.triangle, (visit.edge + 1) % 3));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<bool> SolveClothConvexHull(Span<const Vec3> points, ClothConvexHull& hull) noexcept {
    hull.triangles.Clear();
    hull.neighbors.Clear();
    hull.dimension = 0;

    const ClothHullExtremes extremes = ClothHullFindExtremes(points);
    hull.dimension = extremes.dimension;
    if (extremes.dimension < 3) {
        return Result<bool>::Success(false);
    }

    // 부정확한 식으로 고른 사면체가 실제로는 같은 평면일 수 있다(UE 안전 확인).
    if (ClothOrient3Sign(points[static_cast<usize>(extremes.extreme[0])],
                         points[static_cast<usize>(extremes.extreme[1])],
                         points[static_cast<usize>(extremes.extreme[2])],
                         points[static_cast<usize>(extremes.extreme[3])]) == 0) {
        hull.dimension = 2;
        return Result<bool>::Success(false);
    }

    const int32 e0 = extremes.extreme[0];
    const int32 e1 = extremes.extreme[1];
    const int32 e2 = extremes.extreme[2];
    const int32 e3 = extremes.extreme[3];
    const int32 initial[12] = {e1, e2, e3, e0, e3, e2, e0, e1, e3, e0, e2, e1};
    if (auto appended = hull.triangles.TryAppend(Span<const int32>(initial)); !appended) {
        return Result<bool>::Failure(appended.Error());
    }

    if (auto resized = hull.neighbors.TryResize(hull.triangles.Size()); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    ClothHullWork work(hull.triangles.GetAllocator());
    work.points = points;
    work.triangles = &hull.triangles;
    work.neighbors = &hull.neighbors;
    ClothHullBuildNeighbors(work);
    if (auto visible = ClothHullInitVisibility(work, extremes); !visible) {
        return Result<bool>::Failure(visible.Error());
    }

    usize hullPoints = 4;
    while (hullPoints < points.Size()) {
        const int32 triangle = work.withPoints.First();
        if (triangle == ClothHullNone) {
            break;
        }

        const int32 point = work.visible[static_cast<usize>(triangle)].maxIndex;
        ++hullPoints;
        if (auto added = ClothHullAddHullPoint(work, triangle, point); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<void> GetClothConvexHullFaces(const ClothConvexHull& hull, Span<const Vec3> points,
                                     Array<Array<int32>>& faceVertices,
                                     Array<Vec3>& faceNormals) noexcept {
    const int32 count = static_cast<int32>(hull.triangles.Size() / 3);
    ROCKS_ASSERT(hull.neighbors.Size() == hull.triangles.Size());
    Allocator& allocator = hull.triangles.GetAllocator();
    Array<int32> groups(allocator);
    if (auto resized = groups.TryResize(static_cast<usize>(count)); !resized) {
        return resized;
    }

    for (int32 triangle = 0; triangle < count; ++triangle) {
        groups[static_cast<usize>(triangle)] = ClothHullNone;
    }

    Array<int32> toProcess(allocator);
    int32 nextGroup = 0;
    for (int32 triangle = 0; triangle < count; ++triangle) {
        if (groups[static_cast<usize>(triangle)] >= 0) {
            continue;
        }

        const int32 group = nextGroup++;
        groups[static_cast<usize>(triangle)] = group;
        toProcess.Clear();

        const int32 a = ClothHullVertex(hull.triangles, triangle, 0);
        const int32 b = ClothHullVertex(hull.triangles, triangle, 1);
        const int32 c = ClothHullVertex(hull.triangles, triangle, 2);
        const Vec3& pa = points[static_cast<usize>(a)];
        const Vec3& pb = points[static_cast<usize>(b)];
        const Vec3& pc = points[static_cast<usize>(c)];
        Vec3 normal = ClothHullNormalFloat(pa, pb, pc);
        bool validNormal = normal.x * normal.x + normal.y * normal.y + normal.z * normal.z > 0.0f;
        for (int32 edge = 0; edge < 3; ++edge) {
            if (auto pushed = toProcess.TryPushBack(
                    hull.neighbors[static_cast<usize>(triangle) * 3 + static_cast<usize>(edge)]);
                !pushed) {
                return pushed;
            }
        }

        while (!toProcess.IsEmpty()) {
            const int32 neighbor = toProcess.TryPopBack().Value();
            const int32 neighborGroup = groups[static_cast<usize>(neighbor)];
            if (neighborGroup >= 0 || neighborGroup < -group - 1) {
                continue;
            }

            // 새 정점이 모두 원래 삼각형 평면 위면 묶음을 넓힌다.
            bool onlyNewCoplanar = false;
            for (int32 corner = 0; corner < 3; ++corner) {
                const int32 vertex = ClothHullVertex(hull.triangles, neighbor, corner);
                if (vertex != a && vertex != b && vertex != c) {
                    if (ClothOrient3Sign(pa, pb, pc, points[static_cast<usize>(vertex)]) == 0) {
                        onlyNewCoplanar = true;
                    } else {
                        onlyNewCoplanar = false;
                        break;
                    }
                }
            }

            if (onlyNewCoplanar) {
                groups[static_cast<usize>(neighbor)] = group;
                if (!validNormal) {
                    normal = ClothHullNormalFloat(
                        points[static_cast<usize>(ClothHullVertex(hull.triangles, neighbor, 0))],
                        points[static_cast<usize>(ClothHullVertex(hull.triangles, neighbor, 1))],
                        points[static_cast<usize>(ClothHullVertex(hull.triangles, neighbor, 2))]);
                    validNormal =
                        normal.x * normal.x + normal.y * normal.y + normal.z * normal.z > 0.0f;
                }

                for (int32 edge = 0; edge < 3; ++edge) {
                    const int32 next =
                        hull.neighbors[static_cast<usize>(neighbor) * 3 + static_cast<usize>(edge)];
                    const int32 nextMark = groups[static_cast<usize>(next)];
                    if (nextMark < 0 && nextMark >= -group - 1) {
                        if (auto pushed = toProcess.TryPushBack(next); !pushed) {
                            return pushed;
                        }
                    }
                }
            } else {
                groups[static_cast<usize>(neighbor)] = -group - 2;
            }
        }

        auto face = faceVertices.TryEmplaceBack(allocator);
        if (!face) {
            return Result<void>::Failure(face.Error());
        }

        if (auto walked = ClothHullWalkBorder(hull, groups, group, triangle, *face.Value());
            !walked) {
            return walked;
        }

        if (auto pushed = faceNormals.TryPushBack(normal); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::cloth_convex
