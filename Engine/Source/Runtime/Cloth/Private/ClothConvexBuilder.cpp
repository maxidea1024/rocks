#include "ClothConvexBuilder.h"
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Cloth/ClothMath.h>
#include <Cloth/ClothUeAlgo.h>
#include "ClothConvexHull.h"
#include "ClothLog.h"

// 원본: Chaos/Private/Chaos/CollisionConvexMesh.cpp(FConvexBuilder::Build :107–275),
// Chaos/Public/Chaos/CollisionConvexMesh.h(IsValidTriangle :93–100, IsPlanarShape :116–141,
// RemoveInvalidFaces :488–504, MergeFaces :506–582, MergeColinearEdges :584–677,
// RemoveInsideFaceVertices :679–750, SortFaceVerticesCCW :753–774, FinalizeFaces :776–790). float
// 식은 9장 머리 규칙(FMA 묶기 없음, 왼쪽부터)을 따른다.
namespace rocks::cloth_convex {

namespace {

// UE FConvexBuilder::TriQuadPrismInflation()이다.
constexpr float ClothBuilderPrismInflation = 0.1f;
// IsValidTriangle의 외적 길이 문턱(double 비교)이다.
constexpr double ClothBuilderValidTriangleLength = 1.0e-4;
// IsPlanarShape의 평면 거리 문턱(UE_KINDA_SMALL_NUMBER)이다.
constexpr float ClothBuilderPlanarTolerance = 1.0e-4f;
// MergeFaces의 법선 문턱이다.
constexpr float ClothBuilderNormalThreshold = 1.0e-4f;
// UE FConvex 생성자의 MergeFaces 거리 문턱과 MergeColinearEdges 각 문턱이다.
constexpr float ClothBuilderMergeDistance = 1.0f;
constexpr float ClothBuilderColinearCos = 1.0e-6f;
constexpr int32 ClothBuilderNone = -1;

float ClothBuilderAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

double ClothBuilderAbsDouble(double value) noexcept {
    return value < 0.0 ? -value : value;
}

// UE IsValidTriangle: n = GetUnsafeNormal((b − a) × (c − a)), 외적 길이 > 1e-4.
bool ClothBuilderValidTriangle(const Vec3& a, const Vec3& b, const Vec3& c, Vec3& normal) noexcept {
    const Vec3 cross = Cross(b - a, c - a);
    const float squareSum = cross.x * cross.x + cross.y * cross.y + cross.z * cross.z;
    const float scale = cloth_math::InvSqrt(squareSum);
    normal = Vec3(cross.x * scale, cross.y * scale, cross.z * scale);
    return static_cast<double>(math::Sqrt(squareSum)) > ClothBuilderValidTriangleLength;
}

// UE IsPlanarShape: 점 넷 이상이 TPlane<float>(점 0, 1, 2)에서 모두 1e-4 안이면 참.
bool ClothBuilderPlanar(Span<const Vec3> points, Vec3& normal) noexcept {
    if (points.Size() <= 3) {
        return false;
    }

    const cloth_math::Plane<float> plane =
        cloth_math::PlaneFromPoints(points[0], points[1], points[2]);
    normal = plane.normal;
    for (usize index = 3; index < points.Size(); ++index) {
        if (ClothBuilderAbs(cloth_math::PlaneDot(plane, points[index])) >
            ClothBuilderPlanarTolerance) {
            return false;
        }
    }

    return true;
}

// 점 뒤에 점 + n × 0.1을 붙인 프리즘 점이다(UE Build의 Inflate).
Result<void> ClothBuilderInflate(Span<const Vec3> points, const Vec3& normal,
                                 Array<Vec3>& out) noexcept {
    if (auto reserved = out.TryReserve(points.Size() * 2); !reserved) {
        return reserved;
    }

    for (const Vec3& point : points) {
        (void)out.TryPushBack(point);
    }

    for (const Vec3& point : points) {
        (void)out.TryPushBack(Vec3(point.x + normal.x * ClothBuilderPrismInflation,
                                   point.y + normal.y * ClothBuilderPrismInflation,
                                   point.z + normal.z * ClothBuilderPrismInflation));
    }

    return Result<void>::Success();
}

// UE Build의 AddFace: 감김을 뒤집어 쓰고 정점은 처음 본 차례로 새 번호를 준다.
Result<void> ClothBuilderAddFace(Span<const Vec3> points, const Array<int32>& hullFace,
                                 const Vec3& faceNormal, Array<int32>& vertexMap,
                                 ClothConvexFaces& out) noexcept {
    auto face = out.faces.TryEmplaceBack(out.faces.GetAllocator());
    if (!face) {
        return Result<void>::Failure(face.Error());
    }

    Array<int32>& outFace = *face.Value();
    const usize count = hullFace.Size();
    if (auto resized = outFace.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        const usize hullIndex = static_cast<usize>(hullFace[index]);
        if (vertexMap[hullIndex] == ClothBuilderNone) {
            const int32 newIndex = static_cast<int32>(out.vertices.Size());
            if (auto pushed = out.vertices.TryPushBack(points[hullIndex]); !pushed) {
                return pushed;
            }

            vertexMap[hullIndex] = newIndex;
        }

        outFace[count - index - 1] = vertexMap[hullIndex];
    }

    ClothConvexPlane plane;
    plane.point = out.vertices[static_cast<usize>(outFace[0])];
    plane.normal = faceNormal;
    return out.planes.TryPushBack(plane);
}

Result<void> ClothBuilderHullFaces(Span<const Vec3> points, ClothConvexFaces& out) noexcept {
    Allocator& allocator = out.faces.GetAllocator();
    ClothConvexHull hull(allocator);
    auto solved = SolveClothConvexHull(points, hull);
    if (!solved) {
        return Result<void>::Failure(solved.Error());
    }

    if (!solved.Value()) {
        return Result<void>::Success();
    }

    Array<Array<int32>> hullFaces(allocator);
    Array<Vec3> hullNormals(allocator);
    if (auto faces = GetClothConvexHullFaces(hull, points, hullFaces, hullNormals); !faces) {
        return faces;
    }

    Array<int32> vertexMap(allocator);
    if (auto resized = vertexMap.TryResize(points.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < points.Size(); ++index) {
        vertexMap[index] = ClothBuilderNone;
    }

    for (usize face = 0; face < hullFaces.Size(); ++face) {
        if (auto added =
                ClothBuilderAddFace(points, hullFaces[face], hullNormals[face], vertexMap, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// UE SortFaceVerticesCCW: 축 = float(MakeFromZ(double(n)))의 X·Y 행, 점수 오름차순 introsort.
void ClothBuilderSortFace(const ClothConvexPlane& plane, Array<int32>& face,
                          const Array<Vec3>& vertices, const Vec3& centroid) noexcept {
    const Vec3d z = cloth_math::GetSafeNormal(cloth_math::ToDouble(plane.normal));
    const double upLimit = static_cast<double>(1.0f - cloth_math::KindaSmallNumber);
    const Vec3d up =
        ClothBuilderAbsDouble(z.z) < upLimit ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d x = cloth_math::GetSafeNormal(Cross(up, z));
    const Vec3d y = Cross(z, x);
    const Vec3 axisX = cloth_math::ToFloat(x);
    const Vec3 axisY = cloth_math::ToFloat(y);

    const auto score = [&vertices, &centroid, &axisX, &axisY](int32 vertex) noexcept {
        const Vec3 direction =
            cloth_math::GetSafeNormal(vertices[static_cast<usize>(vertex)] - centroid);
        const float dotX = Dot(direction, axisX);
        const float dotY = Dot(direction, axisY);
        return dotX >= 0.0f ? 1.0f + dotY : -1.0f - dotY;
    };

    cloth_ue_algo::IntroSort(
        Span<int32>(face.Data(), face.Size()),
        [&score](int32 left, int32 right) noexcept { return score(left) < score(right); });
}

struct ClothBuilderPointSegment {
    int32 vertex = 0;
    Vec3 segment;
};

// UE RemoveInsideFaceVertices: 중심에서 가장 먼 정점부터 감싸며 안쪽(오목) 정점을 뺀다.
Result<void> ClothBuilderRemoveInside(const ClothConvexPlane& plane, Array<int32>& face,
                                      const Array<Vec3>& vertices, const Vec3& centroid) noexcept {
    const usize count = face.Size();
    if (count < 3) {
        return Result<void>::Success();
    }

    usize start = 0;
    float furthest = NumericLimits<float>::Lowest();
    for (usize index = 0; index < count; ++index) {
        const Vec3 offset = vertices[static_cast<usize>(face[index])] - centroid;
        const float squared = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
        if (squared > furthest) {
            start = index;
            furthest = squared;
        }
    }

    const int32 startVertex = face[start];
    const int32 secondVertex = face[(start + 1) % count];
    Array<ClothBuilderPointSegment> stack(face.GetAllocator());
    ClothBuilderPointSegment first;
    first.vertex = startVertex;
    first.segment = Vec3(0.0f, 0.0f, 0.0f);
    ClothBuilderPointSegment second;
    second.vertex = secondVertex;
    second.segment =
        vertices[static_cast<usize>(secondVertex)] - vertices[static_cast<usize>(startVertex)];
    if (auto pushed = stack.TryPushBack(first); !pushed) {
        return pushed;
    }

    if (auto pushed = stack.TryPushBack(second); !pushed) {
        return pushed;
    }

    usize step = 2;
    while (step <= count) {
        const usize next = (start + step) % count;
        ROCKS_ASSERT(!stack.IsEmpty());
        const ClothBuilderPointSegment top = stack[stack.Size() - 1];
        const int32 nextVertex = face[next];
        const Vec3 segment =
            vertices[static_cast<usize>(nextVertex)] - vertices[static_cast<usize>(top.vertex)];
        const Vec3 cross = Cross(top.segment, segment);
        if (Dot(cross, plane.normal) >= 0.0f) {
            if (nextVertex != startVertex) {
                ClothBuilderPointSegment pushedSegment;
                pushedSegment.vertex = nextVertex;
                pushedSegment.segment = segment;
                if (auto pushed = stack.TryPushBack(pushedSegment); !pushed) {
                    return pushed;
                }
            }

            ++step;
        } else {
            (void)stack.TryPopBack();
        }
    }

    face.Clear();
    if (stack.Size() >= 3) {
        if (auto reserved = face.TryReserve(stack.Size()); !reserved) {
            return reserved;
        }

        for (const ClothBuilderPointSegment& entry : stack) {
            (void)face.TryPushBack(entry.vertex);
        }
    }

    return Result<void>::Success();
}

// UE FinalizeFaces: 중심(합 × (1 / 개수)) → 반시계 정렬 → 안쪽 정점 빼기.
Result<void> ClothBuilderFinalizeFace(const ClothConvexPlane& plane, Array<int32>& face,
                                      const Array<Vec3>& vertices) noexcept {
    Vec3 centroid(0.0f, 0.0f, 0.0f);
    for (const int32 vertex : face) {
        const Vec3& point = vertices[static_cast<usize>(vertex)];
        centroid = Vec3(centroid.x + point.x, centroid.y + point.y, centroid.z + point.z);
    }

    const float inverse = 1.0f / static_cast<float>(face.Size());
    centroid = Vec3(centroid.x * inverse, centroid.y * inverse, centroid.z * inverse);
    ClothBuilderSortFace(plane, face, vertices, centroid);
    return ClothBuilderRemoveInside(plane, face, vertices, centroid);
}

// 두 면이 서로의 평면에서 문턱 안인가(MergeFaces 둘째 시험).
bool ClothBuilderWithin(const ClothConvexPlane& plane, const Array<int32>& face,
                        const Array<Vec3>& vertices, float threshold) noexcept {
    for (const int32 vertex : face) {
        const float distance =
            ClothBuilderAbs(Dot(plane.point - vertices[static_cast<usize>(vertex)], plane.normal));
        if (distance > threshold) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> BuildClothConvexRaw(Span<const Vec3> points, ClothConvexFaces& out) noexcept {
    out.planes.Clear();
    out.faces.Clear();
    out.vertices.Clear();
    if (points.Size() == 0) {
        return Result<void>::Success();
    }

    Array<Vec3> modified(out.vertices.GetAllocator());
    Span<const Vec3> use = points;
    Vec3 planarNormal(0.0f, 0.0f, 0.0f);
    if (points.Size() == 3) {
        if (!ClothBuilderValidTriangle(points[0], points[1], points[2], planarNormal)) {
            Log::Warning(cloth_solver::LogCloth,
                         "Convex build: the three input points do not form a valid triangle.");
            return Result<void>::Success();
        }

        if (auto inflated = ClothBuilderInflate(points, planarNormal, modified); !inflated) {
            return inflated;
        }

        use = Span<const Vec3>(modified.Data(), modified.Size());
    } else if (ClothBuilderPlanar(points, planarNormal)) {
        if (auto inflated = ClothBuilderInflate(points, planarNormal, modified); !inflated) {
            return inflated;
        }

        use = Span<const Vec3>(modified.Data(), modified.Size());
    }

    if (use.Size() >= 4) {
        if (auto built = ClothBuilderHullFaces(use, out); !built) {
            return built;
        }
    }

    if (out.vertices.IsEmpty()) {
        Log::Warning(cloth_solver::LogCloth,
                     "Convex hull generation produced zero convex particles, collision "
                     "will fail for this primitive.");
    }

    return Result<void>::Success();
}

Result<void> MergeClothConvexFaces(ClothConvexFaces& faces, float distanceThreshold) noexcept {
    for (usize first = 0; first < faces.planes.Size(); ++first) {
        usize second = first + 1;
        while (second < faces.planes.Size()) {
            const ClothConvexPlane& plane0 = faces.planes[first];
            const ClothConvexPlane& plane1 = faces.planes[second];
            const float normalDot = Dot(plane0.normal, plane1.normal);
            if (normalDot > 1.0f - ClothBuilderNormalThreshold &&
                ClothBuilderWithin(plane1, faces.faces[first], faces.vertices, distanceThreshold) &&
                ClothBuilderWithin(plane0, faces.faces[second], faces.vertices,
                                   distanceThreshold)) {
                Array<int32>& vertices0 = faces.faces[first];
                const Array<int32>& vertices1 = faces.faces[second];
                for (const int32 vertex : vertices1) {
                    if (!vertices0.Contains(vertex)) {
                        if (auto pushed = vertices0.TryPushBack(vertex); !pushed) {
                            return pushed;
                        }
                    }
                }

                if (auto removed = faces.planes.TryRemoveAtSwap(second); !removed) {
                    return removed;
                }

                if (auto removed = faces.faces.TryRemoveAtSwap(second); !removed) {
                    return removed;
                }

                continue;
            }

            ++second;
        }
    }

    for (usize index = 0; index < faces.planes.Size(); ++index) {
        if (auto finalized =
                ClothBuilderFinalizeFace(faces.planes[index], faces.faces[index], faces.vertices);
            !finalized) {
            return finalized;
        }
    }

    // UE RemoveInvalidFaces.
    usize index = 0;
    while (index < faces.planes.Size()) {
        if (faces.faces[index].Size() < 3) {
            if (auto removed = faces.faces.TryRemoveAtSwap(index); !removed) {
                return removed;
            }

            if (auto removed = faces.planes.TryRemoveAtSwap(index); !removed) {
                return removed;
            }

            continue;
        }

        ++index;
    }

    return Result<void>::Success();
}

Result<void> MergeClothConvexColinearEdges(ClothConvexFaces& faces,
                                           float angleToleranceCos) noexcept {
    ROCKS_ASSERT(faces.planes.Size() == faces.faces.Size());
    const usize vertexCount = faces.vertices.Size();
    Array<int32> vertexMap(faces.vertices.GetAllocator());
    if (auto resized = vertexMap.TryResize(vertexCount); !resized) {
        return resized;
    }

    for (usize index = 0; index < vertexCount; ++index) {
        vertexMap[index] = ClothBuilderNone;
    }

    // 어느 면에서든 꺾이는 정점은 남긴다(그 정점의 원래 번호를 둔다).
    const double cosLimit = 1.0 - static_cast<double>(angleToleranceCos);
    for (const Array<int32>& face : faces.faces) {
        const usize count = face.Size();
        if (count <= 2) {
            continue;
        }

        int32 vertex0 = face[count - 2];
        int32 vertex1 = face[count - 1];
        for (usize index = 0; index < count; ++index) {
            const int32 vertex2 = face[index];
            const Vec3& p0 = faces.vertices[static_cast<usize>(vertex0)];
            const Vec3& p1 = faces.vertices[static_cast<usize>(vertex1)];
            const Vec3& p2 = faces.vertices[static_cast<usize>(vertex2)];
            const Vec3d edge0 = cloth_math::ToDouble(cloth_math::GetSafeNormal(p1 - p0));
            const Vec3d edge1 = cloth_math::ToDouble(cloth_math::GetSafeNormal(p2 - p1));
            if (Dot(edge0, edge1) < cosLimit) {
                vertexMap[static_cast<usize>(vertex1)] = vertex1;
            }

            vertex0 = vertex1;
            vertex1 = vertex2;
        }
    }

    // 뺄 정점을 면에서 지우고(3개 미만 면은 평면과 함께 차례 유지로 지움) 새 번호를 매긴다.
    int32 removedCount = 0;
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        if (vertexMap[vertex] != ClothBuilderNone) {
            vertexMap[vertex] = static_cast<int32>(vertex) - removedCount;
            continue;
        }

        for (usize faceIndex = faces.faces.Size(); faceIndex != 0; --faceIndex) {
            Array<int32>& face = faces.faces[faceIndex - 1];
            usize kept = 0;
            for (usize index = 0; index < face.Size(); ++index) {
                if (face[index] != static_cast<int32>(vertex)) {
                    face[kept++] = face[index];
                }
            }

            if (auto resized = face.TryResize(kept); !resized) {
                return resized;
            }

            if (face.Size() < 3) {
                if (auto removed = faces.faces.TryRemoveAt(faceIndex - 1); !removed) {
                    return removed;
                }

                if (auto removed = faces.planes.TryRemoveAt(faceIndex - 1); !removed) {
                    return removed;
                }
            }
        }

        ++removedCount;
    }

    if (removedCount == 0) {
        return Result<void>::Success();
    }

    for (usize vertex = vertexCount; vertex != 0; --vertex) {
        if (vertexMap[vertex - 1] == ClothBuilderNone) {
            if (auto removed = faces.vertices.TryRemoveAt(vertex - 1); !removed) {
                return removed;
            }
        }
    }

    for (Array<int32>& face : faces.faces) {
        for (usize index = face.Size(); index != 0; --index) {
            face[index - 1] = vertexMap[static_cast<usize>(face[index - 1])];
        }
    }

    return Result<void>::Success();
}

Result<void> MakeClothConvexFaces(Span<const Vec3> points, ClothConvexFaces& out) noexcept {
    if (auto built = BuildClothConvexRaw(points, out); !built) {
        return built;
    }

    if (auto merged = MergeClothConvexFaces(out, ClothBuilderMergeDistance); !merged) {
        return merged;
    }

    return MergeClothConvexColinearEdges(out, ClothBuilderColinearCos);
}

} // namespace rocks::cloth_convex
