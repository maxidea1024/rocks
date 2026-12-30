#include "ClothSolverInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

#include <Cloth/ClothMath.h>

#include "ClothLog.h"

namespace rocks::cloth_solver {

namespace {

// 없음(UE INDEX_NONE)이다.
constexpr int32 ClothIntersectionNone = -1;
// 삼각형 꼭짓점 수·가장자리 꼭짓점 수다.
constexpr usize ClothIntersectionTriangleValence = 3;
constexpr usize ClothIntersectionEdgeValence = 2;
// 삼각형 안 꼭짓점 자리(0 … 2)를 도는 int32 꼭짓점 수다.
constexpr int32 ClothIntersectionCornerCount = static_cast<int32>(ClothIntersectionTriangleValence);
// 가장자리 표에 아직 없는 가장자리 마커다.
constexpr uint32 ClothIntersectionNoEdge = NumericLimits<uint32>::Max();
// UE PreallocatedIntersectionsPerEdge다(교차 용량 = 3 × 가장자리 — 12.5.12절).
constexpr usize ClothIntersectionHitsPerEdge = 3;
// 쌍 하나의 구간 수 상한 = 쓴 교차 + 2, 전체 구간 상한 = 3 × 교차 용량이다(12.5.12절).
constexpr usize ClothIntersectionExtraSections = 2;
constexpr usize ClothIntersectionSectionsPerHit = 3;
// 구간 하나의 int32 칸(삼각형, 고리 꼭짓점 지역 번호, 가로지른 지역 가장자리 둘)이다.
constexpr usize ClothIntersectionSectionValence = 4;
constexpr usize ClothIntersectionSectionTriangle = 0;
constexpr usize ClothIntersectionSectionLoop = 1;
constexpr usize ClothIntersectionSectionCrossing = 2;
// 윤곽 쌍 하나의 int32 칸이다(ClothSelfIntersections::pairs).
constexpr usize ClothIntersectionPairValence = 10;
constexpr usize ClothIntersectionPairStatus = 0;
constexpr usize ClothIntersectionPairLoopCount = 1;
constexpr usize ClothIntersectionPairBoundary = 2;
constexpr usize ClothIntersectionPairSectionStart = 4;
constexpr usize ClothIntersectionPairHitStart = 8;
constexpr usize ClothIntersectionPairHitCount = 9;
// UE EClosedStatus다.
constexpr int32 ClothContourOpen = 0;
constexpr int32 ClothContourSimpleClosed = 1;
constexpr int32 ClothContourLoopClosed = 2;
constexpr int32 ClothContourBoundaryClosed = 3;
// 경계 닫힘 쌍에서 두 끝이 모두 경계에 닿은 색 윤곽의 경계 수다.
constexpr int32 ClothContourBoundaryEnds = 2;
// 윤곽 만들기의 처음 면 윤곽·가장자리 윤곽(UE InitialFaceContourIndex·InitialEdgeContourIndex)이다.
constexpr int32 ClothContourInitialFace = 0;
constexpr int32 ClothContourInitialEdge = 1;
// UE EFloodFillRegion이다.
constexpr uint8 ClothRegionUntouched = 0;
constexpr uint8 ClothRegionLoop = 1;
constexpr uint8 ClothRegionFirst = 2;
// 세기 칸(삼각형마다 가로지름 셋·고리 셋)이다.
constexpr usize ClothIntersectionCountValence = 6;
constexpr usize ClothIntersectionLoopCounts = 3;
// UE FGIAColor 번호 0(고리·경계)과 단순 닫힘 번호 순환(1 … 31)이다.
constexpr int32 ClothGiaLoopContourIndex = 0;
constexpr int32 ClothGiaContourCycle = 31;
// 윤곽 최소화 항목의 꼭짓점 수(가장자리 둘·면 셋)다.
constexpr usize ClothContourVertexValence = 5;
// UE FPBDTriangleMeshIntersections RegularizeEpsilonSq다.
constexpr float ClothIntersectionRegularizeEpsilonSquared = 1.0f;

// SSE minps·maxps 성분 규칙이다(UE FVectorAABB(x₁)·GrowToInclude(x₂) — 12.5.4절 2).
Vec3 ClothIntersectionVectorMin(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z);
}

Vec3 ClothIntersectionVectorMax(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z);
}

// UE FVec3::CrossProduct(double)를 float 벡터에 담은 값이다(12.5.4절 6 — float 곱은 double에서
// 정확하다).
Vec3 ClothIntersectionDoubleCross(const Vec3& a, const Vec3& b) noexcept {
    const double ax = static_cast<double>(a.x);
    const double ay = static_cast<double>(a.y);
    const double az = static_cast<double>(a.z);
    const double bx = static_cast<double>(b.x);
    const double by = static_cast<double>(b.y);
    const double bz = static_cast<double>(b.z);
    return Vec3(static_cast<float>(ay * bz - az * by), static_cast<float>(az * bx - ax * bz),
                static_cast<float>(ax * by - ay * bx));
}

// 교차 수 버퍼를 용량 capacity에 맞춘다(12.5.12절). 실패해도 이미 쓴 교차는 그대로다.
Result<void> ClothIntersectionReserve(ClothSelfIntersections& intersections,
                                      usize capacity) noexcept {
    const usize buildCapacity = capacity + ClothIntersectionExtraSections;
    if (auto resized = intersections.hitEdges.TryResize(capacity); !resized) {
        return resized;
    }

    if (auto resized = intersections.hitFaces.TryResize(capacity); !resized) {
        return resized;
    }

    if (auto resized = intersections.hitCoordinates.TryResize(capacity); !resized) {
        return resized;
    }

    if (auto resized = intersections.hitNormals.TryResize(capacity); !resized) {
        return resized;
    }

    if (auto resized = intersections.hitConsumed.TryResize(capacity); !resized) {
        return resized;
    }

    if (auto resized = intersections.pairs.TryResize(capacity * ClothIntersectionPairValence);
        !resized) {
        return resized;
    }

    if (auto resized = intersections.sections.TryResize(capacity * ClothIntersectionSectionsPerHit *
                                                        ClothIntersectionSectionValence);
        !resized) {
        return resized;
    }

    if (auto resized = intersections.pairHits.TryResize(capacity); !resized) {
        return resized;
    }

    if (auto resized = intersections.pairHitFlips.TryResize(capacity); !resized) {
        return resized;
    }

    for (Array<int32>& build : intersections.buildSections) {
        if (auto resized = build.TryResize(buildCapacity * ClothIntersectionSectionValence);
            !resized) {
            return resized;
        }
    }

    if (auto resized = intersections.bundle.TryResize(buildCapacity); !resized) {
        return resized;
    }

    if (auto resized =
            intersections.contourVertices.TryResize(capacity * ClothContourVertexValence);
        !resized) {
        return resized;
    }

    if (auto resized = intersections.contourGradients.TryResize(capacity); !resized) {
        return resized;
    }

    intersections.capacity = capacity;
    return Result<void>::Success();
}

// 12.5.3절: 동적 부분 메시의 가장자리(첫 등장 차례·(작은, 큰))·면 → 가장자리·가장자리 → 면 표다.
Result<void> ClothIntersectionBuildEdges(const ClothCollisionSprings& springs,
                                         ClothSelfIntersections& intersections, uint32 lodOffset,
                                         uint32 lodCount, Allocator& allocator) noexcept {
    const Array<uint32>& triangles = springs.triangles;
    const usize cornerCount = triangles.Size();
    // 작은 꼭짓점마다 그 꼭짓점이 작은 쪽인 모서리 자리 k(오름차순)다.
    Array<uint32> lowStarts(allocator);
    Array<uint32> lowCorners(allocator);
    Array<uint32> cursors(allocator);
    Array<uint32> cornerEdges(allocator);
    if (auto resized = lowStarts.TryResize(static_cast<usize>(lodCount) + 1); !resized) {
        return resized;
    }

    if (auto resized = lowCorners.TryResize(cornerCount); !resized) {
        return resized;
    }

    if (auto resized = cornerEdges.TryResize(cornerCount); !resized) {
        return resized;
    }

    const auto cornerLow = [&](usize k) noexcept {
        const usize base = k - k % ClothIntersectionTriangleValence;
        const uint32 a = triangles[k];
        const uint32 b = triangles[base + (k + 1) % ClothIntersectionTriangleValence];
        return a < b ? a : b;
    };

    const auto cornerHigh = [&](usize k) noexcept {
        const usize base = k - k % ClothIntersectionTriangleValence;
        const uint32 a = triangles[k];
        const uint32 b = triangles[base + (k + 1) % ClothIntersectionTriangleValence];
        return a < b ? b : a;
    };

    for (usize k = 0; k < cornerCount; ++k) {
        ++lowStarts[cornerLow(k) - lodOffset + 1];
    }

    for (usize v = 0; v < lodCount; ++v) {
        lowStarts[v + 1] += lowStarts[v];
    }

    if (auto copied = cursors.TryAppend(lowStarts.View()); !copied) {
        return copied;
    }

    for (usize k = 0; k < cornerCount; ++k) {
        lowCorners[cursors[cornerLow(k) - lodOffset]++] = static_cast<uint32>(k);
    }

    // UE GetSegmentMesh: 처음 나온 가장자리면 끝에 붙인다(앞 자리 k'의 같은 가장자리면 그 번호).
    uint32 edgeCount = 0;
    for (usize k = 0; k < cornerCount; ++k) {
        const uint32 low = cornerLow(k);
        const uint32 high = cornerHigh(k);
        uint32 edge = ClothIntersectionNoEdge;
        for (uint32 l = lowStarts[low - lodOffset]; lowCorners[l] != k; ++l) {
            if (cornerHigh(lowCorners[l]) == high) {
                edge = cornerEdges[lowCorners[l]];
                break;
            }
        }

        if (edge == ClothIntersectionNoEdge) {
            edge = edgeCount++;
            const uint32 vertices[ClothIntersectionEdgeValence] = {low, high};
            if (auto appended = intersections.edges.TryAppend(
                    Span<const uint32>(vertices, ClothIntersectionEdgeValence));
                !appended) {
                return appended;
            }
        }

        cornerEdges[k] = edge;
    }

    if (auto copied = intersections.faceEdges.TryAppend(cornerEdges.View()); !copied) {
        return copied;
    }

    if (auto resized = intersections.edgeFaces.TryResize(static_cast<usize>(edgeCount) *
                                                         ClothIntersectionEdgeValence);
        !resized) {
        return resized;
    }

    for (int32& face : intersections.edgeFaces) {
        face = ClothIntersectionNone;
    }

    bool nonManifold = false;
    for (usize k = 0; k < cornerCount; ++k) {
        const usize base = static_cast<usize>(cornerEdges[k]) * ClothIntersectionEdgeValence;
        const int32 face = static_cast<int32>(k / ClothIntersectionTriangleValence);
        if (intersections.edgeFaces[base] < 0) {
            intersections.edgeFaces[base] = face;
        } else if (intersections.edgeFaces[base + 1] < 0) {
            intersections.edgeFaces[base + 1] = face;
        } else {
            nonManifold = true;
        }
    }

    // CXD30: UE는 ensure 뒤 셋째 면부터 건너뛴다. 표는 같게 두고 LOD마다 한 번 알린다.
    if (nonManifold) {
        Log::Warning(LogCloth, "Cloth self intersections: non-manifold edges found, only the "
                               "first two faces of each edge are used.");
    }

    return Result<void>::Success();
}

// 12.5.3절: LOD 정점마다 그 정점을 쓰는 동적 삼각형(삼각형 차례·꼭짓점 차례)이다.
Result<void> ClothIntersectionBuildPointTriangles(const ClothCollisionSprings& springs,
                                                  ClothSelfIntersections& intersections,
                                                  uint32 lodOffset, uint32 lodCount,
                                                  Allocator& allocator) noexcept {
    const Array<uint32>& triangles = springs.triangles;
    if (auto resized =
            intersections.pointTriangleStarts.TryResize(static_cast<usize>(lodCount) + 1);
        !resized) {
        return resized;
    }

    for (const uint32 vertex : triangles) {
        ++intersections.pointTriangleStarts[vertex - lodOffset + 1];
    }

    for (usize v = 0; v < lodCount; ++v) {
        intersections.pointTriangleStarts[v + 1] += intersections.pointTriangleStarts[v];
    }

    Array<uint32> cursors(allocator);
    if (auto copied = cursors.TryAppend(intersections.pointTriangleStarts.View()); !copied) {
        return copied;
    }

    if (auto resized = intersections.pointTriangles.TryResize(triangles.Size()); !resized) {
        return resized;
    }

    for (usize k = 0; k < triangles.Size(); ++k) {
        intersections.pointTriangles[cursors[triangles[k] - lodOffset]++] =
            static_cast<uint32>(k / ClothIntersectionTriangleValence);
    }

    return Result<void>::Success();
}

// 12.5.4절: 가장자리 번호 차례로 가장자리–면 교차를 찾는다(단일 스레드 — CXD10). 교차 수 버퍼가
// 차면 늘린다. 늘리기가 실패하면 그 오류를 돌려준다(CXD29).
Result<void> ClothIntersectionFindHits(const ClothSolverState& state,
                                       ClothCollisionSprings& springs,
                                       ClothSelfIntersections& intersections) noexcept {
    const usize edgeCount = intersections.edges.Size() / ClothIntersectionEdgeValence;
    for (usize e = 0; e < edgeCount; ++e) {
        intersections.edgeHitStarts[e] = intersections.hitCount;
        const uint32 v0 = intersections.edges[e * ClothIntersectionEdgeValence];
        const uint32 v1 = intersections.edges[e * ClothIntersectionEdgeValence + 1];
        if (state.invM[v0] == 0.0f && state.invM[v1] == 0.0f) {
            continue;
        }

        const Vec3& start = state.x[v0];
        const Vec3& end = state.x[v1];
        const Vec3 queryMin = ClothIntersectionVectorMin(start, end);
        const Vec3 queryMax = ClothIntersectionVectorMax(start, end);
        const usize candidateCount =
            FindCollisionSpringEdgeCandidates(springs, v0, v1, queryMin, queryMax);
        for (usize c = 0; c < candidateCount; ++c) {
            const uint32 face = springs.candidates[c];
            const usize corner = static_cast<usize>(face) * ClothIntersectionTriangleValence;
            const Vec3& a = state.x[springs.triangles[corner]];
            const Vec3& b = state.x[springs.triangles[corner + 1]];
            const Vec3& d = state.x[springs.triangles[corner + 2]];
            Vec3 coordinates;
            if (!ClothLineIntersection(start, end, a, b, d, coordinates)) {
                continue;
            }

            if (intersections.hitCount == intersections.capacity) {
                const usize doubled = intersections.capacity * 2;
                const usize needed = static_cast<usize>(intersections.hitCount) + 1;
                if (auto grown = ClothIntersectionReserve(intersections,
                                                          doubled > needed ? doubled : needed);
                    !grown) {
                    return grown;
                }
            }

            const uint32 hit = intersections.hitCount++;
            intersections.hitEdges[hit] = static_cast<uint32>(e);
            intersections.hitFaces[hit] = face;
            intersections.hitCoordinates[hit] = coordinates;
            intersections.hitNormals[hit] = cloth_math::GetSafeNormal(Cross(b - a, d - a));
        }
    }

    intersections.edgeHitStarts[edgeCount] = intersections.hitCount;
    return Result<void>::Success();
}

// 아직 쓰지 않은 교차 (edge, face)를 찾아 쓴 것으로 표시한다(UE IntersectionMap
// RemoveAndCopyValue). 없으면 −1이다.
int32 ClothIntersectionTakeHit(ClothSelfIntersections& intersections, uint32 edge,
                               int32 face) noexcept {
    for (uint32 h = intersections.edgeHitStarts[edge]; h < intersections.edgeHitStarts[edge + 1];
         ++h) {
        if (intersections.hitConsumed[h] == 0 &&
            static_cast<int32>(intersections.hitFaces[h]) == face) {
            intersections.hitConsumed[h] = 1;
            return static_cast<int32>(h);
        }
    }

    return ClothIntersectionNone;
}

// 면 face 안에서 가장자리 edge의 지역 번호다(UE GetLocalEdgeIndex).
int32 ClothIntersectionLocalEdge(const ClothSelfIntersections& intersections, int32 face,
                                 uint32 edge) noexcept {
    const usize base = static_cast<usize>(face) * ClothIntersectionTriangleValence;
    for (usize k = 0; k < ClothIntersectionTriangleValence; ++k) {
        if (intersections.faceEdges[base + k] == edge) {
            return static_cast<int32>(k);
        }
    }

    ROCKS_ASSERT(false);
    return ClothIntersectionNone;
}

// 쌍 만들기 중 구간(색 윤곽 contour의 index번째)의 칸이다.
int32& ClothIntersectionBuildField(ClothSelfIntersections& intersections, int32 contour,
                                   uint32 index, usize field) noexcept {
    return intersections
        .buildSections[contour]
                      [static_cast<usize>(index) * ClothIntersectionSectionValence + field];
}

// 색 윤곽 contour 끝에 삼각형 triangle의 빈 구간을 붙이고 번호를 돌려준다.
uint32 ClothIntersectionAddSection(ClothSelfIntersections& intersections, uint32 (&counts)[2],
                                   int32 contour, int32 triangle) noexcept {
    const uint32 index = counts[contour]++;
    ROCKS_ASSERT(static_cast<usize>(counts[contour]) * ClothIntersectionSectionValence <=
                 intersections.buildSections[contour].Size());
    ClothIntersectionBuildField(intersections, contour, index, ClothIntersectionSectionTriangle) =
        triangle;
    ClothIntersectionBuildField(intersections, contour, index, ClothIntersectionSectionLoop) =
        ClothIntersectionNone;
    ClothIntersectionBuildField(intersections, contour, index, ClothIntersectionSectionCrossing) =
        ClothIntersectionNone;
    ClothIntersectionBuildField(intersections, contour, index,
                                ClothIntersectionSectionCrossing + 1) = ClothIntersectionNone;
    return index;
}

// 쌍이 쓴 교차 끝에 붙인다.
void ClothIntersectionAddPairHit(ClothSelfIntersections& intersections, uint32 hit,
                                 bool flip) noexcept {
    const uint32 index = intersections.pairHitCount++;
    intersections.pairHits[index] = hit;
    intersections.pairHitFlips[index] = flip ? 1 : 0;
}

// 12.5.5절: UE BuildIntersectionContours를 줄 단위로 옮긴다(단일 스레드).
void ClothIntersectionBuildContours(ClothSelfIntersections& intersections,
                                    const ClothCollisionSprings& springs) noexcept {
    const Array<uint32>& triangles = springs.triangles;
    const Array<int32>& edgeFaces = intersections.edgeFaces;
    const Array<uint32>& faceEdges = intersections.faceEdges;
    const auto corner = [&](int32 face, int32 local) noexcept {
        return triangles[static_cast<usize>(face) * ClothIntersectionTriangleValence +
                         static_cast<usize>(local)];
    };

    for (uint32 h = 0; h < intersections.hitCount; ++h) {
        intersections.hitConsumed[h] = 0;
    }

    intersections.pairCount = 0;
    intersections.sectionCount = 0;
    intersections.pairHitCount = 0;
    uint32 cursor = 0;
    while (true) {
        // map 첫 원소 = 아직 쓰지 않은 교차 가운데 넣은 차례로 첫 것이다.
        while (cursor < intersections.hitCount && intersections.hitConsumed[cursor] != 0) {
            ++cursor;
        }

        if (cursor == intersections.hitCount) {
            break;
        }

        const uint32 first = cursor;
        intersections.hitConsumed[first] = 1;
        const uint32 firstEdge = intersections.hitEdges[first];
        const int32 firstFace = static_cast<int32>(intersections.hitFaces[first]);
        int32* const pair =
            intersections.pairs.Data() +
            static_cast<usize>(intersections.pairCount++) * ClothIntersectionPairValence;
        for (usize f = 0; f < ClothIntersectionPairValence; ++f) {
            pair[f] = 0;
        }

        pair[ClothIntersectionPairStatus] = ClothContourOpen;
        pair[ClothIntersectionPairHitStart] = static_cast<int32>(intersections.pairHitCount);
        ClothIntersectionAddPairHit(intersections, first, false);
        int32& loopCount = pair[ClothIntersectionPairLoopCount];
        int32* const boundary = pair + ClothIntersectionPairBoundary;
        const auto endCount = [&]() noexcept { return loopCount + boundary[0] + boundary[1]; };

        uint32 counts[2] = {0, 0};
        int32 faceContour = ClothContourInitialFace;
        int32 edgeContour = ClothContourInitialEdge;
        const int32 firstEdgeFace =
            edgeFaces[static_cast<usize>(firstEdge) * ClothIntersectionEdgeValence];
        ROCKS_ASSERT(firstEdgeFace != ClothIntersectionNone);

        bool reverse = false;
        uint32 current = first;
        int32 edgeFace = firstEdgeFace;
        uint32 faceSection =
            ClothIntersectionAddSection(intersections, counts, faceContour, firstFace);
        uint32 edgeSection =
            ClothIntersectionAddSection(intersections, counts, edgeContour, firstEdgeFace);
        ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                    ClothIntersectionSectionCrossing) =
            ClothIntersectionLocalEdge(intersections, firstEdgeFace, firstEdge);

        // 첫 교차에서 반대 방향으로 다시 걷기 시작한다(UE 고리·경계 갈래의 공통 부분).
        const auto startReverse = [&]() noexcept {
            ROCKS_ASSERT(!reverse);
            reverse = true;
            current = first;
            faceContour = ClothContourInitialFace;
            edgeContour = ClothContourInitialEdge;
            faceSection = 0;
            edgeSection = ClothIntersectionAddSection(intersections, counts, edgeContour, edgeFace);
            ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                        ClothIntersectionSectionCrossing + 1) =
                ClothIntersectionLocalEdge(intersections, edgeFace,
                                           intersections.hitEdges[current]);
        };

        while (true) {
            const int32 currentFace = static_cast<int32>(intersections.hitFaces[current]);
            const usize crossingField = ClothIntersectionSectionCrossing + (reverse ? 1u : 0u);
            const int32 crossing =
                ClothIntersectionBuildField(intersections, edgeContour, edgeSection, crossingField);
            ROCKS_ASSERT(crossing != ClothIntersectionNone);

            // 1) 고리 꼭짓점: 가장자리 쪽 면에서 가로지른 가장자리 맞은편 꼭짓점이 현재 면에 있다.
            const int32 opposite =
                (crossing + ClothIntersectionCornerCount - 1) % ClothIntersectionCornerCount;
            const uint32 oppositeVertex = corner(edgeFace, opposite);
            int32 faceLoop = ClothIntersectionNone;
            for (int32 k = 0; k < ClothIntersectionCornerCount; ++k) {
                if (faceLoop == ClothIntersectionNone && corner(currentFace, k) == oppositeVertex) {
                    faceLoop = k;
                }
            }

            if (faceLoop != ClothIntersectionNone) {
                ClothIntersectionBuildField(intersections, faceContour, faceSection,
                                            ClothIntersectionSectionLoop) = faceLoop;
                ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                            ClothIntersectionSectionLoop) = opposite;
                ++loopCount;
                if (endCount() == 2) {
                    if (loopCount == 2) {
                        pair[ClothIntersectionPairStatus] = ClothContourLoopClosed;
                    }

                    break;
                }

                ROCKS_ASSERT(endCount() == 1);
                edgeFace =
                    edgeFaces[static_cast<usize>(firstEdge) * ClothIntersectionEdgeValence + 1];
                if (edgeFace == ClothIntersectionNone) {
                    ++boundary[ClothContourInitialEdge];
                    break;
                }

                startReverse();
                continue;
            }

            const usize edgeFaceBase =
                static_cast<usize>(edgeFace) * ClothIntersectionTriangleValence;
            const usize currentFaceBase =
                static_cast<usize>(currentFace) * ClothIntersectionTriangleValence;

            // 2a) 가장자리 쪽 면의 다른 가장자리가 첫 교차다(정방향만 — 닫힘).
            if (!reverse) {
                int32 closing = ClothIntersectionNone;
                for (int32 offset = 1;
                     offset < ClothIntersectionCornerCount && closing == ClothIntersectionNone;
                     ++offset) {
                    const int32 local = (offset + crossing) % ClothIntersectionCornerCount;
                    if (firstEdge == faceEdges[edgeFaceBase + static_cast<usize>(local)] &&
                        firstFace == currentFace) {
                        closing = local;
                    }
                }

                if (closing != ClothIntersectionNone) {
                    ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                                ClothIntersectionSectionCrossing + 1) = closing;
                    // UE ensure: 두 윤곽이 엇갈렸으면 이 윤곽을 멈춘다(열림 그대로).
                    if (faceContour != ClothContourInitialFace ||
                        ClothIntersectionBuildField(intersections, faceContour, faceSection,
                                                    ClothIntersectionSectionTriangle) !=
                            ClothIntersectionBuildField(intersections, ClothContourInitialFace, 0,
                                                        ClothIntersectionSectionTriangle)) {
                        break;
                    }

                    if (faceSection != 0) {
                        const int32 merged =
                            ClothIntersectionBuildField(intersections, faceContour, faceSection,
                                                        ClothIntersectionSectionCrossing);
                        ROCKS_ASSERT(merged != ClothIntersectionNone);
                        ClothIntersectionBuildField(intersections, ClothContourInitialFace, 0,
                                                    ClothIntersectionSectionCrossing) = merged;
                        ROCKS_ASSERT(faceSection + 1 == counts[faceContour]);
                        --counts[faceContour];
                    }

                    pair[ClothIntersectionPairStatus] = ClothContourSimpleClosed;
                    break;
                }

                // 3a) 현재 면의 가장자리와 가장자리 쪽 면의 교차가 첫 교차다(닫힘).
                for (int32 local = 0;
                     local < ClothIntersectionCornerCount && closing == ClothIntersectionNone;
                     ++local) {
                    if (firstEdge == faceEdges[currentFaceBase + static_cast<usize>(local)] &&
                        firstFace == edgeFace) {
                        closing = local;
                    }
                }

                if (closing != ClothIntersectionNone) {
                    ClothIntersectionBuildField(intersections, faceContour, faceSection,
                                                ClothIntersectionSectionCrossing + 1) = closing;
                    if (edgeContour != ClothContourInitialFace ||
                        ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                                    ClothIntersectionSectionTriangle) !=
                            ClothIntersectionBuildField(intersections, ClothContourInitialFace, 0,
                                                        ClothIntersectionSectionTriangle)) {
                        break;
                    }

                    const int32 merged = ClothIntersectionBuildField(
                        intersections, edgeContour, edgeSection, ClothIntersectionSectionCrossing);
                    ROCKS_ASSERT(merged != ClothIntersectionNone);
                    ClothIntersectionBuildField(intersections, ClothContourInitialFace, 0,
                                                ClothIntersectionSectionCrossing) = merged;
                    ROCKS_ASSERT(edgeSection + 1 == counts[edgeContour]);
                    --counts[edgeContour];
                    pair[ClothIntersectionPairStatus] = ClothContourSimpleClosed;
                    break;
                }
            }

            // 2b) 가장자리 쪽 면의 다른 가장자리와 현재 면의 교차다.
            int32 next = ClothIntersectionNone;
            int32 nextLocal = ClothIntersectionNone;
            for (int32 offset = 1;
                 offset < ClothIntersectionCornerCount && next == ClothIntersectionNone; ++offset) {
                const int32 local = (offset + crossing) % ClothIntersectionCornerCount;
                next = ClothIntersectionTakeHit(intersections,
                                                faceEdges[edgeFaceBase + static_cast<usize>(local)],
                                                currentFace);
                nextLocal = local;
            }

            if (next != ClothIntersectionNone) {
                int32& second = ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                                            ClothIntersectionSectionCrossing +
                                                                (reverse ? 0u : 1u));
                ROCKS_ASSERT(second == ClothIntersectionNone);
                second = nextLocal;
                ClothIntersectionAddPairHit(intersections, static_cast<uint32>(next),
                                            edgeContour == ClothContourInitialFace);
                const usize nextEdgeBase =
                    static_cast<usize>(intersections.hitEdges[static_cast<usize>(next)]) *
                    ClothIntersectionEdgeValence;
                const int32 nextEdgeFace = edgeFaces[nextEdgeBase] == edgeFace
                                               ? edgeFaces[nextEdgeBase + 1]
                                               : edgeFaces[nextEdgeBase];
                if (nextEdgeFace == ClothIntersectionNone) {
                    ++boundary[edgeContour];
                    if (endCount() == 2) {
                        if (boundary[edgeContour] == 2) {
                            pair[ClothIntersectionPairStatus] = ClothContourBoundaryClosed;
                        }

                        break;
                    }

                    ROCKS_ASSERT(endCount() == 1);
                    edgeFace =
                        edgeFaces[static_cast<usize>(firstEdge) * ClothIntersectionEdgeValence + 1];
                    if (edgeFace == ClothIntersectionNone) {
                        ++boundary[ClothContourInitialEdge];
                        if (boundary[edgeContour] == 2) {
                            pair[ClothIntersectionPairStatus] = ClothContourBoundaryClosed;
                        }

                        break;
                    }

                    startReverse();
                    continue;
                }

                current = static_cast<uint32>(next);
                edgeFace = nextEdgeFace;
                edgeSection =
                    ClothIntersectionAddSection(intersections, counts, edgeContour, edgeFace);
                ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                            ClothIntersectionSectionCrossing +
                                                (reverse ? 1u : 0u)) =
                    ClothIntersectionLocalEdge(intersections, edgeFace,
                                               intersections.hitEdges[current]);
                continue;
            }

            // 3b) 현재 면의 다른 가장자리와 가장자리 쪽 면의 교차다.
            for (int32 local = 0;
                 local < ClothIntersectionCornerCount && next == ClothIntersectionNone; ++local) {
                next = ClothIntersectionTakeHit(
                    intersections, faceEdges[currentFaceBase + static_cast<usize>(local)],
                    edgeFace);
                nextLocal = local;
            }

            if (next != ClothIntersectionNone) {
                int32& second = ClothIntersectionBuildField(intersections, faceContour, faceSection,
                                                            ClothIntersectionSectionCrossing +
                                                                (reverse ? 0u : 1u));
                ROCKS_ASSERT(second == ClothIntersectionNone);
                second = nextLocal;
                ClothIntersectionAddPairHit(intersections, static_cast<uint32>(next),
                                            edgeContour == ClothContourInitialEdge);
                const usize nextEdgeBase =
                    static_cast<usize>(intersections.hitEdges[static_cast<usize>(next)]) *
                    ClothIntersectionEdgeValence;
                const int32 nextEdgeFace = edgeFaces[nextEdgeBase] == currentFace
                                               ? edgeFaces[nextEdgeBase + 1]
                                               : edgeFaces[nextEdgeBase];
                if (nextEdgeFace == ClothIntersectionNone) {
                    ++boundary[faceContour];
                    if (endCount() == 2) {
                        if (boundary[faceContour] == 2) {
                            pair[ClothIntersectionPairStatus] = ClothContourBoundaryClosed;
                        }

                        break;
                    }

                    ROCKS_ASSERT(endCount() == 1);
                    edgeFace =
                        edgeFaces[static_cast<usize>(firstEdge) * ClothIntersectionEdgeValence + 1];
                    if (edgeFace == ClothIntersectionNone) {
                        ++boundary[ClothContourInitialEdge];
                        if (boundary[faceContour] == 2) {
                            pair[ClothIntersectionPairStatus] = ClothContourBoundaryClosed;
                        }

                        break;
                    }

                    startReverse();
                    continue;
                }

                current = static_cast<uint32>(next);
                // 면 윤곽과 가장자리 윤곽을 맞바꾼다.
                const int32 swapped = edgeContour;
                edgeContour = faceContour;
                faceContour = swapped;
                faceSection = edgeSection;
                edgeFace = nextEdgeFace;
                edgeSection =
                    ClothIntersectionAddSection(intersections, counts, edgeContour, edgeFace);
                ClothIntersectionBuildField(intersections, edgeContour, edgeSection,
                                            ClothIntersectionSectionCrossing +
                                                (reverse ? 1u : 0u)) =
                    ClothIntersectionLocalEdge(intersections, edgeFace,
                                               intersections.hitEdges[current]);
                continue;
            }

            // 다음 교차를 못 찾았다.
            break;
        }

        // 쌍의 색 윤곽 구간을 차례로 옮긴다.
        for (int32 contour = 0; contour < 2; ++contour) {
            const usize start = intersections.sectionCount;
            const usize count = counts[contour];
            ROCKS_ASSERT((start + count) * ClothIntersectionSectionValence <=
                         intersections.sections.Size());
            for (usize f = 0; f < count * ClothIntersectionSectionValence; ++f) {
                intersections.sections[start * ClothIntersectionSectionValence + f] =
                    intersections.buildSections[contour][f];
            }

            pair[ClothIntersectionPairSectionStart + static_cast<usize>(contour) * 2] =
                static_cast<int32>(start);
            pair[ClothIntersectionPairSectionStart + static_cast<usize>(contour) * 2 + 1] =
                static_cast<int32>(count);
            intersections.sectionCount += static_cast<uint32>(count);
        }

        pair[ClothIntersectionPairHitCount] =
            static_cast<int32>(intersections.pairHitCount) - pair[ClothIntersectionPairHitStart];
    }
}

// UE FGIAColor::SetContourColor다.
void ClothGiaSetColor(uint32& contours, uint32& colors, int32 contour, bool colorB) noexcept {
    const uint32 bit = 1u << static_cast<uint32>(contour);
    contours |= bit;
    if (colorB) {
        colors |= bit;
    } else {
        colors &= ~bit;
    }
}

// 채우기 버퍼의 줄인 구간 칸이다.
int32& ClothIntersectionSimplifiedField(ClothSelfIntersections& intersections, int32 slot,
                                        usize field) noexcept {
    return intersections
        .simplified[static_cast<usize>(slot) * ClothIntersectionSectionValence + field];
}

// 12.5.6절: UE OneFloodFillStep이다. 반대 영역을 만나면 거짓이다.
bool ClothIntersectionFillStep(ClothSelfIntersections& intersections,
                               const ClothCollisionSprings& springs, uint32 lodOffset,
                               Array<uint32>& queue, uint32& queueCount, int32& regionSize,
                               uint8 region, uint8 otherRegion) noexcept {
    const uint32 vertex = queue[--queueCount];
    const auto mark = [&](uint32 target) noexcept {
        uint8& value = intersections.regions[target - lodOffset];
        if (value == ClothRegionUntouched) {
            value = region;
            ++regionSize;
            queue[queueCount++] = target;
            return true;
        }

        return value != otherRegion;
    };

    const uint32 local = vertex - lodOffset;
    for (uint32 t = intersections.pointTriangleStarts[local];
         t < intersections.pointTriangleStarts[local + 1]; ++t) {
        const uint32 triangle = intersections.pointTriangles[t];
        const usize base = static_cast<usize>(triangle) * ClothIntersectionTriangleValence;
        const uint32 corners[3] = {springs.triangles[base], springs.triangles[base + 1],
                                   springs.triangles[base + 2]};
        const int32 slot = intersections.triangleSlots[triangle];
        const bool sectioned = slot != ClothIntersectionNone &&
                               ClothIntersectionSimplifiedField(intersections, slot,
                                                                ClothIntersectionSectionTriangle) !=
                                   ClothIntersectionNone;
        if (!sectioned) {
            // 윤곽이 지나지 않는 삼각형은 꼭짓점을 모두 이 영역에 넣는다.
            for (const uint32 corner : corners) {
                if (!mark(corner)) {
                    return false;
                }
            }

            continue;
        }

        const int32 vertexLocal = vertex == corners[0]   ? 0
                                  : vertex == corners[1] ? 1
                                  : vertex == corners[2] ? 2
                                                         : ClothIntersectionNone;
        ROCKS_ASSERT(vertexLocal != ClothIntersectionNone);
        if (ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionLoop) !=
            ClothIntersectionNone) {
            // 고리 꼭짓점 삼각형은 안의 다른 꼭짓점을 잇지 않는다.
            continue;
        }

        const int32 crossing0 =
            ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionCrossing);
        const int32 crossing1 = ClothIntersectionSimplifiedField(
            intersections, slot, ClothIntersectionSectionCrossing + 1);
        ROCKS_ASSERT(crossing0 != ClothIntersectionNone && crossing1 != ClothIntersectionNone);
        ROCKS_ASSERT(crossing0 != crossing1);
        const int32 firstCrossing =
            crossing1 != (crossing0 + 1) % ClothIntersectionCornerCount ? crossing1 : crossing0;
        if (firstCrossing == vertexLocal) {
            if (!mark(corners[(vertexLocal + ClothIntersectionCornerCount - 1) %
                              ClothIntersectionCornerCount])) {
                return false;
            }
        } else if (firstCrossing == (vertexLocal + 1) % ClothIntersectionCornerCount) {
            if (!mark(corners[(vertexLocal + 1) % ClothIntersectionCornerCount])) {
                return false;
            }
        }
    }

    return true;
}

// 12.5.6절: UE SimplifyContourSegments다. 묶음의 삼각형을 첫 등장 차례로 모아 줄인다.
// uniqueCount는 칸 표를 되돌리려고 늘 돌려준다.
bool ClothIntersectionSimplify(ClothSelfIntersections& intersections,
                               const ClothCollisionSprings& springs, uint32 bundleCount,
                               uint32& uniqueCount, uint32& simplifiedCount, uint32& thinCount,
                               uint32& seedCount, uint32 (&loopVertices)[2],
                               bool (&loopVertexSet)[2]) noexcept {
    uniqueCount = 0;
    for (uint32 b = 0; b < bundleCount; ++b) {
        const usize section =
            static_cast<usize>(intersections.bundle[b]) * ClothIntersectionSectionValence;
        const int32 triangle = intersections.sections[section + ClothIntersectionSectionTriangle];
        int32& slot = intersections.triangleSlots[static_cast<usize>(triangle)];
        if (slot == ClothIntersectionNone) {
            slot = static_cast<int32>(uniqueCount);
            intersections.uniqueTriangles[uniqueCount] = static_cast<uint32>(triangle);
            for (usize f = 0; f < ClothIntersectionCountValence; ++f) {
                intersections.uniqueCounts[uniqueCount * ClothIntersectionCountValence + f] = 0;
            }

            ++uniqueCount;
        }

        int32* const counts = intersections.uniqueCounts.Data() +
                              static_cast<usize>(slot) * ClothIntersectionCountValence;
        const int32 loop = intersections.sections[section + ClothIntersectionSectionLoop];
        if (loop != ClothIntersectionNone) {
            ++counts[ClothIntersectionLoopCounts + static_cast<usize>(loop)];
        }

        for (usize c = 0; c < 2; ++c) {
            const int32 crossing =
                intersections.sections[section + ClothIntersectionSectionCrossing + c];
            if (crossing != ClothIntersectionNone) {
                ++counts[static_cast<usize>(crossing)];
            }
        }
    }

    simplifiedCount = 0;
    thinCount = 0;
    seedCount = 0;
    uint32 loopVertexCount = 0;
    loopVertexSet[0] = false;
    loopVertexSet[1] = false;
    for (uint32 u = 0; u < uniqueCount; ++u) {
        const uint32 triangle = intersections.uniqueTriangles[u];
        const int32* const counts = intersections.uniqueCounts.Data() +
                                    static_cast<usize>(u) * ClothIntersectionCountValence;
        const int32* const loops = counts + ClothIntersectionLoopCounts;
        const int32 odd[3] = {counts[0] & 1, counts[1] & 1, counts[2] & 1};
        const int32 crossingCount = odd[0] + odd[1] + odd[2];
        if (loops[0] > 1 || loops[1] > 1 || loops[2] > 1) {
            return false;
        }

        const int32 loopCount = loops[0] + loops[1] + loops[2];
        if ((loopCount + crossingCount) % 2 != 0) {
            return false;
        }

        const int32 slot = static_cast<int32>(u);
        ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionTriangle) =
            ClothIntersectionNone;
        ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionLoop) =
            ClothIntersectionNone;
        ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionCrossing) =
            ClothIntersectionNone;
        ClothIntersectionSimplifiedField(
            intersections, slot, ClothIntersectionSectionCrossing + 1) = ClothIntersectionNone;
        if (crossingCount + loopCount == 0) {
            intersections.thinTriangles[thinCount++] = triangle;
            continue;
        }

        ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionTriangle) =
            static_cast<int32>(triangle);
        intersections.simplifiedOrder[simplifiedCount++] = u;
        if (loopCount > 0) {
            const usize base = static_cast<usize>(triangle) * ClothIntersectionTriangleValence;
            for (int32 local = 0; local < ClothIntersectionCornerCount; ++local) {
                if (loops[local] == 0) {
                    continue;
                }

                const uint32 global = springs.triangles[base + static_cast<usize>(local)];
                const bool known = (loopVertexSet[0] && loopVertices[0] == global) ||
                                   (loopVertexSet[1] && loopVertices[1] == global);
                if (!known) {
                    ROCKS_ASSERT(loopVertexCount < 2);
                    loopVertices[loopVertexCount] = global;
                    loopVertexSet[loopVertexCount] = true;
                    ++loopVertexCount;
                }

                ClothIntersectionSimplifiedField(intersections, slot,
                                                 ClothIntersectionSectionLoop) = local;
            }

            continue;
        }

        ROCKS_ASSERT(crossingCount <= 2);
        usize crossingIndex = 0;
        for (int32 local = 0; local < ClothIntersectionCornerCount; ++local) {
            if (odd[local] != 0) {
                ClothIntersectionSimplifiedField(
                    intersections, slot, ClothIntersectionSectionCrossing + crossingIndex++) =
                    local;
            }
        }

        if (counts[0] != 0 && counts[1] != 0 && counts[2] != 0) {
            // 세 변을 가로질렀다가 하나가 끊긴 삼각형은 씨앗 후보다.
            intersections.seedTriangles[seedCount++] = triangle;
        }
    }

    return true;
}

// 12.5.6절: UE FloodFillContourColor의 씨앗·채우기·칠하기다(줄이기 뒤).
bool ClothIntersectionFillRegions(ClothSelfIntersections& intersections,
                                  const ClothCollisionSprings& springs, uint32 lodOffset,
                                  uint32 lodCount, int32 contourIndex, bool colorB,
                                  uint32 simplifiedCount, uint32 seedCount,
                                  const uint32 (&loopVertices)[2],
                                  const bool (&loopVertexSet)[2]) noexcept {
    const auto isLoopVertex = [&](uint32 vertex) noexcept {
        return (loopVertexSet[0] && loopVertices[0] == vertex) ||
               (loopVertexSet[1] && loopVertices[1] == vertex);
    };

    const auto corner = [&](uint32 triangle, int32 local) noexcept {
        return springs.triangles[static_cast<usize>(triangle) * ClothIntersectionTriangleValence +
                                 static_cast<usize>(local)];
    };

    if (simplifiedCount == 0) {
        return true;
    }

    if (seedCount == 0) {
        // 씨앗 후보가 없으면 고리가 아니고 첫 가로지름 꼭짓점이 고리 꼭짓점이 아닌 첫 구간이다.
        for (uint32 o = 0; o < simplifiedCount; ++o) {
            const int32 slot = static_cast<int32>(intersections.simplifiedOrder[o]);
            if (ClothIntersectionSimplifiedField(
                    intersections, slot, ClothIntersectionSectionLoop) != ClothIntersectionNone) {
                continue;
            }

            const uint32 triangle = static_cast<uint32>(ClothIntersectionSimplifiedField(
                intersections, slot, ClothIntersectionSectionTriangle));
            const int32 crossing = ClothIntersectionSimplifiedField(
                intersections, slot, ClothIntersectionSectionCrossing);
            if (isLoopVertex(corner(triangle, crossing)) ||
                isLoopVertex(corner(triangle, (crossing + 1) % ClothIntersectionCornerCount))) {
                continue;
            }

            intersections.seedTriangles[seedCount++] = triangle;
            break;
        }
    }

    for (uint32 s = 0; s < seedCount; ++s) {
        const uint32 triangle = intersections.seedTriangles[s];
        const int32 slot = intersections.triangleSlots[triangle];
        const int32 crossing =
            ClothIntersectionSimplifiedField(intersections, slot, ClothIntersectionSectionCrossing);
        ROCKS_ASSERT(crossing != ClothIntersectionNone);
        const uint32 seeds[2] = {corner(triangle, crossing),
                                 corner(triangle, (crossing + 1) % ClothIntersectionCornerCount)};
        const uint32 contourBit = 1u << static_cast<uint32>(contourIndex);
        if ((intersections.vertexContours[seeds[0] - lodOffset] & contourBit) != 0 ||
            (intersections.vertexContours[seeds[1] - lodOffset] & contourBit) != 0) {
            continue;
        }

        for (uint32 p = 0; p < lodCount; ++p) {
            intersections.regions[p] = ClothRegionUntouched;
        }

        uint32 queueCounts[2] = {0, 0};
        int32 regionSizes[2] = {0, 0};
        for (usize r = 0; r < 2; ++r) {
            intersections.queues[r][queueCounts[r]++] = seeds[r];
            intersections.regions[seeds[r] - lodOffset] = static_cast<uint8>(ClothRegionFirst + r);
            ++regionSizes[r];
        }

        for (usize l = 0; l < 2; ++l) {
            if (loopVertexSet[l]) {
                intersections.regions[loopVertices[l] - lodOffset] = ClothRegionLoop;
            }
        }

        const auto step = [&](usize r) noexcept {
            return ClothIntersectionFillStep(
                intersections, springs, lodOffset, intersections.queues[r], queueCounts[r],
                regionSizes[r], static_cast<uint8>(ClothRegionFirst + r),
                static_cast<uint8>(ClothRegionFirst + (r ^ 1)));
        };

        while (queueCounts[0] > 0 && queueCounts[1] > 0) {
            for (usize r = 0; r < 2; ++r) {
                if (!step(r)) {
                    return false;
                }
            }
        }

        const usize completed = queueCounts[0] == 0 ? 0 : 1;
        const usize other = completed ^ 1;
        if (regionSizes[completed] >= regionSizes[other]) {
            while (queueCounts[other] > 0 && regionSizes[completed] >= regionSizes[other]) {
                if (!step(other)) {
                    return false;
                }
            }
        }

        if (regionSizes[0] == regionSizes[1]) {
            // 두 영역이 같은 크기면 안쪽을 정할 수 없다.
            return false;
        }

        const uint8 smaller =
            static_cast<uint8>(ClothRegionFirst + (regionSizes[0] < regionSizes[1] ? 0 : 1));
        for (uint32 p = 0; p < lodCount; ++p) {
            if (intersections.regions[p] == smaller) {
                ClothGiaSetColor(intersections.vertexContours[p], intersections.vertexColors[p],
                                 contourIndex, colorB);
            }
        }
    }

    return true;
}

// 12.5.6절: UE FloodFillContourColor다(묶음 = bundle 앞 bundleCount개). 칸 표는 늘 되돌린다.
bool ClothIntersectionFillContour(ClothSelfIntersections& intersections,
                                  const ClothCollisionSprings& springs, uint32 lodOffset,
                                  uint32 lodCount, uint32 bundleCount, int32 contourIndex,
                                  bool colorB) noexcept {
    uint32 uniqueCount = 0;
    uint32 simplifiedCount = 0;
    uint32 thinCount = 0;
    uint32 seedCount = 0;
    uint32 loopVertices[2] = {0, 0};
    bool loopVertexSet[2] = {false, false};
    bool filled =
        ClothIntersectionSimplify(intersections, springs, bundleCount, uniqueCount, simplifiedCount,
                                  thinCount, seedCount, loopVertices, loopVertexSet);
    if (filled) {
        filled = ClothIntersectionFillRegions(intersections, springs, lodOffset, lodCount,
                                              contourIndex, colorB, simplifiedCount, seedCount,
                                              loopVertices, loopVertexSet);
    }

    if (filled) {
        if (contourIndex == ClothGiaLoopContourIndex) {
            for (usize l = 0; l < 2; ++l) {
                if (loopVertexSet[l]) {
                    const uint32 local = loopVertices[l] - lodOffset;
                    ClothGiaSetColor(intersections.vertexContours[local],
                                     intersections.vertexColors[local], contourIndex, colorB);
                }
            }
        }

        for (uint32 t = 0; t < thinCount; ++t) {
            const uint32 triangle = intersections.thinTriangles[t];
            ClothGiaSetColor(intersections.triangleContours[triangle],
                             intersections.triangleColors[triangle], contourIndex, colorB);
        }
    }

    for (uint32 u = 0; u < uniqueCount; ++u) {
        intersections.triangleSlots[intersections.uniqueTriangles[u]] = ClothIntersectionNone;
    }

    return filled;
}

// 쌍 pair의 색 윤곽 contour 구간을 묶음 끝에 붙인다.
void ClothIntersectionBundleContour(ClothSelfIntersections& intersections, const int32* pair,
                                    usize contour, uint32& bundleCount) noexcept {
    const int32 start = pair[ClothIntersectionPairSectionStart + contour * 2];
    const int32 count = pair[ClothIntersectionPairSectionStart + contour * 2 + 1];
    for (int32 s = 0; s < count; ++s) {
        ROCKS_ASSERT(bundleCount < intersections.bundle.Size());
        intersections.bundle[bundleCount++] = static_cast<uint32>(start + s);
    }
}

// 12.5.6절: UE FloodFillContours다(쌍 차례로, 실패한 쌍은 열림이 된다).
void ClothIntersectionFillContours(ClothSelfIntersections& intersections,
                                   const ClothCollisionSprings& springs, uint32 lodOffset,
                                   uint32 lodCount) noexcept {
    int32 currentContour = 1;
    for (uint32 p = 0; p < intersections.pairCount; ++p) {
        int32* const pair =
            intersections.pairs.Data() + static_cast<usize>(p) * ClothIntersectionPairValence;
        const int32 status = pair[ClothIntersectionPairStatus];
        if (status == ClothContourOpen) {
            continue;
        }

        uint32 bundleCount = 0;
        int32 contourIndex = ClothGiaLoopContourIndex;
        bool colorB = false;
        if (status == ClothContourSimpleClosed) {
            contourIndex = ((currentContour++) - 1) % ClothGiaContourCycle + 1;
            ClothIntersectionBundleContour(intersections, pair, 0, bundleCount);
        } else if (status == ClothContourLoopClosed) {
            colorB = true;
            ClothIntersectionBundleContour(intersections, pair, 0, bundleCount);
            ClothIntersectionBundleContour(intersections, pair, 1, bundleCount);
        } else {
            ROCKS_ASSERT(status == ClothContourBoundaryClosed);
            if (pair[ClothIntersectionPairBoundary] == ClothContourBoundaryEnds) {
                ClothIntersectionBundleContour(intersections, pair, 0, bundleCount);
            } else {
                ROCKS_ASSERT(pair[ClothIntersectionPairBoundary + 1] == ClothContourBoundaryEnds);
                ClothIntersectionBundleContour(intersections, pair, 1, bundleCount);
            }
        }

        if (!ClothIntersectionFillContour(intersections, springs, lodOffset, lodCount, bundleCount,
                                          contourIndex, colorB)) {
            pair[ClothIntersectionPairStatus] = ClothContourOpen;
            continue;
        }

        if (status == ClothContourSimpleClosed) {
            bundleCount = 0;
            ClothIntersectionBundleContour(intersections, pair, 1, bundleCount);
            if (!ClothIntersectionFillContour(intersections, springs, lodOffset, lodCount,
                                              bundleCount, contourIndex, true)) {
                pair[ClothIntersectionPairStatus] = ClothContourOpen;
            }
        }
    }
}

// 12.5.7절 1: UE BuildLocalContourMinimizationIntersection의 지역 기울기다(x로).
Vec3 ClothIntersectionLocalGradient(const ClothSolverState& state,
                                    const ClothCollisionSprings& springs,
                                    const ClothSelfIntersections& intersections,
                                    uint32 hit) noexcept {
    const usize edgeBase =
        static_cast<usize>(intersections.hitEdges[hit]) * ClothIntersectionEdgeValence;
    const uint32 v0 = intersections.edges[edgeBase];
    const uint32 v1 = intersections.edges[edgeBase + 1];
    const Vec3& faceNormal = intersections.hitNormals[hit];
    Vec3 gradient(0.0f, 0.0f, 0.0f);
    const Vec3 edgeDirection = state.x[v1] - state.x[v0];
    const float edgeDotNormal = Dot(edgeDirection, faceNormal);
    if (!(math::Abs(edgeDotNormal) >= cloth_math::SmallNumber)) {
        return gradient;
    }

    const Vec3 scaledNormal = faceNormal * (1.0f / edgeDotNormal);
    for (usize f = 0; f < 2; ++f) {
        const int32 face = intersections.edgeFaces[edgeBase + f];
        if (face == ClothIntersectionNone) {
            continue;
        }

        const usize base = static_cast<usize>(face) * ClothIntersectionTriangleValence;
        const uint32 corners[3] = {springs.triangles[base], springs.triangles[base + 1],
                                   springs.triangles[base + 2]};
        const Vec3& p0 = state.x[corners[0]];
        const Vec3& p1 = state.x[corners[1]];
        const Vec3& p2 = state.x[corners[2]];
        const Vec3 faceNormalI = cloth_math::GetSafeNormal(Cross(p1 - p0, p2 - p0));
        Vec3 intersectionVector = Cross(faceNormal, faceNormalI);
        cloth_math::Normalize(intersectionVector);
        const int32 local0 = v0 == corners[0]   ? 0
                             : v0 == corners[1] ? 1
                             : v0 == corners[2] ? 2
                                                : ClothIntersectionNone;
        ROCKS_ASSERT(local0 != ClothIntersectionNone);
        const bool flipped =
            v1 != corners[static_cast<usize>((local0 + 1) % ClothIntersectionCornerCount)];
        const float test = (Dot(faceNormal, faceNormalI) * Dot(faceNormalI, edgeDirection) -
                            Dot(faceNormal, edgeDirection)) *
                           (flipped ? -1.0f : 1.0f);
        if (test < 0.0f) {
            intersectionVector = intersectionVector * -1.0f;
        }

        gradient +=
            intersectionVector - (2.0f * Dot(edgeDirection, intersectionVector)) * scaledNormal;
    }

    return gradient;
}

// 12.5.7절 2: 단순 닫힘이 아닌 쌍마다 전역 기울기 항목을 붙인다.
void ClothIntersectionBuildGradients(const ClothSolverState& state,
                                     const ClothCollisionSprings& springs,
                                     ClothSelfIntersections& intersections) noexcept {
    intersections.contourCount = 0;
    for (uint32 p = 0; p < intersections.pairCount; ++p) {
        const int32* const pair =
            intersections.pairs.Data() + static_cast<usize>(p) * ClothIntersectionPairValence;
        if (pair[ClothIntersectionPairStatus] == ClothContourSimpleClosed) {
            continue;
        }

        const uint32 hitStart = static_cast<uint32>(pair[ClothIntersectionPairHitStart]);
        const uint32 hitCount = static_cast<uint32>(pair[ClothIntersectionPairHitCount]);
        const uint32 entryStart = intersections.contourCount;
        Vec3 sum(0.0f, 0.0f, 0.0f);
        for (uint32 k = 0; k < hitCount; ++k) {
            const uint32 hit = intersections.pairHits[hitStart + k];
            const Vec3 local = ClothIntersectionLocalGradient(state, springs, intersections, hit);
            const uint32 entry = intersections.contourCount++;
            const usize edgeBase =
                static_cast<usize>(intersections.hitEdges[hit]) * ClothIntersectionEdgeValence;
            const usize faceBase =
                static_cast<usize>(intersections.hitFaces[hit]) * ClothIntersectionTriangleValence;
            uint32* const vertices = intersections.contourVertices.Data() +
                                     static_cast<usize>(entry) * ClothContourVertexValence;
            vertices[0] = intersections.edges[edgeBase];
            vertices[1] = intersections.edges[edgeBase + 1];
            vertices[2] = springs.triangles[faceBase];
            vertices[3] = springs.triangles[faceBase + 1];
            vertices[4] = springs.triangles[faceBase + 2];
            sum += local * (intersections.pairHitFlips[hitStart + k] != 0 ? -1.0f : 1.0f);
        }

        for (uint32 k = 0; k < hitCount; ++k) {
            intersections.contourGradients[entryStart + k] =
                sum * (intersections.pairHitFlips[hitStart + k] != 0 ? -1.0f : 1.0f);
        }
    }
}

} // namespace

bool ClothLineIntersection(const Vec3& start, const Vec3& end, const Vec3& a, const Vec3& b,
                           const Vec3& c, Vec3& coordinates) noexcept {
    const Vec3 startToEnd = end - start;
    const float lengthSquared = cloth_math::SizeSquared(startToEnd);
    if (lengthSquared < cloth_math::SmallNumber) {
        return false;
    }

    const float length = math::Sqrt(lengthSquared);
    const float inverseLength = 1.0f / length;
    const Vec3 ray = startToEnd * inverseLength;
    const Vec3 ab = b - a;
    const Vec3 ac = c - a;
    const Vec3 normal = Cross(ab, ac);
    const Vec3 negativeRay = -ray;
    const float denominator = Dot(negativeRay, normal);
    if (math::Abs(denominator) < cloth_math::SmallNumber) {
        return false;
    }

    const float inverseDenominator = 1.0f / denominator;
    const Vec3 rayToA = start - a;
    const float time = Dot(rayToA, normal) * inverseDenominator;
    if (time < 0.0f || time > length) {
        return false;
    }

    const Vec3 crossed = ClothIntersectionDoubleCross(negativeRay, rayToA);
    const float u = Dot(ac, crossed) * inverseDenominator;
    if (u < 0.0f || u > 1.0f) {
        return false;
    }

    const float v = -Dot(ab, crossed) * inverseDenominator;
    if (v < 0.0f || v + u > 1.0f) {
        return false;
    }

    coordinates = Vec3(time * inverseLength, u, v);
    return true;
}

Result<void> BuildLodSelfIntersections(ClothSolverLod& lod, const ClothConfig& config,
                                       Allocator& allocator) noexcept {
    const ClothCollisionSprings& springs = lod.collisionSprings;
    ClothSelfIntersections& intersections = lod.selfIntersections;
    if (!springs.enabled || !config.useSelfIntersections || springs.triangles.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto built =
            ClothIntersectionBuildEdges(springs, intersections, lod.offset, lod.count, allocator);
        !built) {
        return built;
    }

    if (auto built = ClothIntersectionBuildPointTriangles(springs, intersections, lod.offset,
                                                          lod.count, allocator);
        !built) {
        return built;
    }

    const usize triangleCount = springs.triangles.Size() / ClothIntersectionTriangleValence;
    const usize edgeCount = intersections.edges.Size() / ClothIntersectionEdgeValence;
    Array<uint32>* const vertexArrays[] = {&intersections.vertexContours,
                                           &intersections.vertexColors, &intersections.queues[0],
                                           &intersections.queues[1]};
    for (Array<uint32>* values : vertexArrays) {
        if (auto resized = values->TryResize(lod.count); !resized) {
            return resized;
        }
    }

    if (auto resized = intersections.regions.TryResize(lod.count); !resized) {
        return resized;
    }

    Array<uint32>* const triangleArrays[] = {
        &intersections.triangleContours, &intersections.triangleColors,
        &intersections.uniqueTriangles,  &intersections.simplifiedOrder,
        &intersections.thinTriangles,    &intersections.seedTriangles};
    for (Array<uint32>* values : triangleArrays) {
        if (auto resized = values->TryResize(triangleCount); !resized) {
            return resized;
        }
    }

    if (auto resized = intersections.triangleSlots.TryResize(triangleCount); !resized) {
        return resized;
    }

    for (int32& slot : intersections.triangleSlots) {
        slot = ClothIntersectionNone;
    }

    if (auto resized =
            intersections.uniqueCounts.TryResize(triangleCount * ClothIntersectionCountValence);
        !resized) {
        return resized;
    }

    if (auto resized =
            intersections.simplified.TryResize(triangleCount * ClothIntersectionSectionValence);
        !resized) {
        return resized;
    }

    if (auto resized = intersections.edgeHitStarts.TryResize(edgeCount + 1); !resized) {
        return resized;
    }

    if (auto reserved =
            ClothIntersectionReserve(intersections, edgeCount * ClothIntersectionHitsPerEdge);
        !reserved) {
        return reserved;
    }

    intersections.enabled = true;
    return Result<void>::Success();
}

Result<void> AnalyzeSelfIntersections(const ClothSolverState& state, ClothCollisionSprings& springs,
                                      ClothSelfIntersections& intersections, uint32 lodOffset,
                                      uint32 lodCount) noexcept {
    for (uint32& value : intersections.vertexContours) {
        value = 0;
    }

    for (uint32& value : intersections.vertexColors) {
        value = 0;
    }

    for (uint32& value : intersections.triangleContours) {
        value = 0;
    }

    for (uint32& value : intersections.triangleColors) {
        value = 0;
    }

    intersections.hitCount = 0;
    intersections.pairCount = 0;
    intersections.sectionCount = 0;
    intersections.pairHitCount = 0;
    intersections.contourCount = 0;
    if (auto found = ClothIntersectionFindHits(state, springs, intersections); !found) {
        // CXD29: 이 substep은 엉킴 풀기 없이 진행한다(색 0, 윤곽 최소화 없음).
        intersections.hitCount = 0;
        return found;
    }

    if (intersections.hitCount == 0) {
        return Result<void>::Success();
    }

    ClothIntersectionBuildContours(intersections, springs);
    ClothIntersectionFillContours(intersections, springs, lodOffset, lodCount);
    ClothIntersectionBuildGradients(state, springs, intersections);
    return Result<void>::Success();
}

void ApplySelfIntersections(ClothSolverState& state, const ClothSelfIntersections& intersections,
                            float maxDelta) noexcept {
    for (uint32 entry = 0; entry < intersections.contourCount; ++entry) {
        const Vec3& gradient = intersections.contourGradients[entry];
        const float length = math::Sqrt(cloth_math::SizeSquared(gradient));
        Vec3 direction(0.0f, 0.0f, 0.0f);
        if (length > cloth_math::SmallNumber) {
            const float inverseLength = 1.0f / length;
            direction = Vec3(gradient.x * inverseLength, gradient.y * inverseLength,
                             gradient.z * inverseLength);
        }

        const float scale =
            (maxDelta * length) *
            cloth_math::InvSqrt(length * length + ClothIntersectionRegularizeEpsilonSquared);
        const Vec3 delta = scale * direction;
        const uint32* const vertices = intersections.contourVertices.Data() +
                                       static_cast<usize>(entry) * ClothContourVertexValence;
        for (usize k = 0; k < ClothContourVertexValence; ++k) {
            const uint32 vertex = vertices[k];
            if (state.invM[vertex] > 0.0f) {
                if (k < ClothIntersectionEdgeValence) {
                    state.p[vertex] += delta;
                } else {
                    state.p[vertex] -= delta;
                }
            }
        }
    }
}

} // namespace rocks::cloth_solver
