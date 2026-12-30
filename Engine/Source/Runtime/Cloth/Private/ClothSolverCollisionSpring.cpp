#include "ClothSolverInternal.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

#include <Cloth/ClothMath.h>
#include <Cloth/ClothUeAlgo.h>

#include "ClothLog.h"

namespace rocks::cloth_solver {

namespace {

// UE FHashIndex::GetTypeHash 곱수다(x·y·z·LOD 자리 — 12.4.4절 4).
constexpr uint32 ClothSpringHashX = 73856093u;
constexpr uint32 ClothSpringHashY = 19349663u;
constexpr uint32 ClothSpringHashZ = 83492791u;
constexpr uint32 ClothSpringHashLod = 67867979u;
// 해시 사슬·버킷의 끝(INDEX_NONE)이다.
constexpr int32 ClothSpringNone = -1;
// 해시 원소 열쇠 성분 수(x·y·z·LOD)다.
constexpr usize ClothSpringKeyValence = 4;
// 제약 하나의 입자 번호 수(입자·삼각형 꼭짓점 셋)다.
constexpr usize ClothSpringConstraintValence = 4;
// 삼각형 꼭짓점 수다.
constexpr usize ClothSpringTriangleValence = 3;
// UE PreallocateElementsForConcurrentAdd(N × 8, N × 2)의 배율과 삼각형 하나의 원소 상한이다.
constexpr usize ClothSpringElementsPerTriangle = 8;
constexpr usize ClothSpringBucketsPerTriangle = 2;
// UE MaxConnectionsPerPoint다(정점마다 제약 셋 이하).
constexpr usize ClothSpringMaxConnectionsPerPoint = 3;
// UE DefaultSelfCollisionDisableNeighborDistance다.
constexpr uint32 ClothSpringDisableNeighborDistance = 5;
// UE BackCompatStiffness다(legacy 변환에 SelfCollisionStiffness 속성이 없다).
constexpr float ClothSpringStiffness = 0.5f;
// UE ExtraThicknessMult다(질의 두께 = t × 1.5 + t × 1.5).
constexpr float ClothSpringExtraThicknessMult = 1.5f;
// UE 적용의 결합 역질량 문턱 (FSolverReal)1e-7이다.
constexpr float ClothSpringMinCombinedMass = 1.0e-7f;
// UE UsedLodsArray 범위 [−10, 10]이다.
constexpr int32 ClothSpringMinPreallocatedLod = -10;
constexpr int32 ClothSpringMaxPreallocatedLod = 10;
constexpr usize ClothSpringPreallocatedLodCount =
    static_cast<usize>(ClothSpringMaxPreallocatedLod - ClothSpringMinPreallocatedLod + 1);
// LodForCellSize가 1 / s 쪽으로 가는 문턱이다.
constexpr float ClothSpringHalf = 0.5f;
// UE FindClosestPointAndBaryOnTriangle의 영역 판정 허용치 (T)1e-4다.
constexpr float ClothSpringRegionEpsilon = 1.0e-4f;
// 제약 표지 bit다(12.5.8절): 면 방향 뒤집음, GIA 뒤집음(마찰 0).
constexpr uint8 ClothSpringFlipNormal = 1;
constexpr uint8 ClothSpringGiaFlipped = 2;
// 방문 표지의 빈 값이다.
constexpr uint32 ClothSpringUnvisited = NumericLimits<uint32>::Max();

// UE FMath::RoundUpToPowerOfTwo(N)다(N ≥ 1).
usize ClothSpringRoundUpToPowerOfTwo(usize value) noexcept {
    usize result = 1;
    while (result < value) {
        result <<= 1;
    }

    return result;
}

// UE FMath::FloorLog2(uint32)다(0은 0 — Windows BSR 판).
uint32 ClothSpringFloorLog2(uint32 value) noexcept {
    return value == 0 ? 0u : 31u - platform::PlatformMath::CountLeadingZeros32(value);
}

// UE FMath::CeilLogTwo(uint32)다(0·1은 0).
uint32 ClothSpringCeilLogTwo(uint32 value) noexcept {
    const uint32 clamped = value > 1u ? value : 1u;
    return 32u - platform::PlatformMath::CountLeadingZeros32(clamped - 1u);
}

// SSE minps·maxps 성분 규칙이다(a < b ? a : b, a > b ? a : b).
Vec3 ClothSpringVectorMin(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z);
}

Vec3 ClothSpringVectorMax(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z);
}

// UE TVector<FRealSingle, 3>::Max()다.
float ClothSpringLongestSide(const Vec3& extents) noexcept {
    if (extents.x > extents.y && extents.x > extents.z) {
        return extents.x;
    }

    return extents.y > extents.z ? extents.y : extents.z;
}

// UE FVectorAABB::Intersects다: 어느 성분이든 상대 max < 내 min이거나 상대 min > 내 max면 아니다.
bool ClothSpringBoundsIntersect(const Vec3& min, const Vec3& max, const Vec3& otherMin,
                                const Vec3& otherMax) noexcept {
    if (otherMax.x < min.x || otherMax.y < min.y || otherMax.z < min.z) {
        return false;
    }

    return !(otherMin.x > max.x || otherMin.y > max.y || otherMin.z > max.z);
}

// lod 정점 vertex의 이웃 끔 목록(오름차순)에 other가 있는지다.
bool ClothSpringNeighborDisabled(const ClothCollisionSprings& springs, uint32 vertex,
                                 uint32 other) noexcept {
    usize low = springs.neighborStarts[vertex];
    usize high = springs.neighborStarts[vertex + 1];
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const uint32 value = springs.neighbors[middle];
        if (value == other) {
            return true;
        }

        if (value < other) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return false;
}

// 12.4.3절: LOD 정점마다 전체 삼각형 그래프의 거리 1…5 정점(오름차순)을 neighbors에 붙인다.
Result<void> ClothSpringBuildNeighbors(const ClothSolverLod& lod, Allocator& allocator,
                                       ClothCollisionSprings& springs) noexcept {
    const usize count = lod.count;
    const Array<uint32>& triangles = lod.triangles;
    Array<uint32> adjacencyStarts(allocator);
    if (auto resized = adjacencyStarts.TryResize(count + 1); !resized) {
        return resized;
    }

    for (uint32& start : adjacencyStarts) {
        start = 0;
    }

    for (const uint32 vertex : triangles) {
        adjacencyStarts[vertex + 1] += 2;
    }

    for (usize v = 0; v < count; ++v) {
        adjacencyStarts[v + 1] += adjacencyStarts[v];
    }

    Array<uint32> adjacency(allocator);
    Array<uint32> cursors(allocator);
    if (auto resized = adjacency.TryResize(adjacencyStarts[count]); !resized) {
        return resized;
    }

    if (auto copied = cursors.TryAppend(adjacencyStarts.View()); !copied) {
        return copied;
    }

    for (usize t = 0; t + 2 < triangles.Size(); t += ClothSpringTriangleValence) {
        const uint32 corners[ClothSpringTriangleValence] = {triangles[t], triangles[t + 1],
                                                            triangles[t + 2]};
        for (usize k = 0; k < ClothSpringTriangleValence; ++k) {
            const uint32 vertex = corners[k];
            adjacency[cursors[vertex]++] = corners[(k + 1) % ClothSpringTriangleValence];
            adjacency[cursors[vertex]++] = corners[(k + 2) % ClothSpringTriangleValence];
        }
    }

    Array<uint32> stamps(allocator);
    Array<uint32> queue(allocator);
    if (auto resized = stamps.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = queue.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = springs.neighborStarts.TryResize(count + 1); !resized) {
        return resized;
    }

    for (uint32& stamp : stamps) {
        stamp = ClothSpringUnvisited;
    }

    springs.neighborStarts[0] = 0;
    for (usize v = 0; v < count; ++v) {
        // 너비 우선으로 거리 1…n 정점을 모은다(UE GetNRing과 같은 집합).
        const uint32 source = static_cast<uint32>(v);
        stamps[v] = source;
        queue[0] = source;
        usize head = 0;
        usize tail = 1;
        for (uint32 depth = 0; depth < ClothSpringDisableNeighborDistance; ++depth) {
            const usize levelEnd = tail;
            for (; head < levelEnd; ++head) {
                const uint32 vertex = queue[head];
                for (uint32 a = adjacencyStarts[vertex]; a < adjacencyStarts[vertex + 1]; ++a) {
                    const uint32 neighbor = adjacency[a];
                    if (stamps[neighbor] != source) {
                        stamps[neighbor] = source;
                        queue[tail++] = neighbor;
                    }
                }
            }
        }

        cloth_ue_algo::IntroSort(Span<uint32>(queue.Data() + 1, tail - 1),
                                 [](uint32 a, uint32 b) { return a < b; });
        if (auto appended =
                springs.neighbors.TryAppend(Span<const uint32>(queue.Data() + 1, tail - 1));
            !appended) {
            return appended;
        }

        springs.neighborStarts[v + 1] = static_cast<uint32>(springs.neighbors.Size());
    }

    return Result<void>::Success();
}

// 12.4.4절 4: 삼각형 j의 원소를 칸 x → y → z 차례로 버킷 앞에 넣는다. 원소가
// ClothSpringElementsPerTriangle을 넘으면(아주 큰 좌표의 칸 번호 포화) 넣지 않고 거짓이다(UE
// ensureAlways 뒤 뺌).
bool ClothSpringInsertTriangle(ClothCollisionSprings& springs, uint32 triangle, int32 lod,
                               const int32 (&minCell)[3], const int32 (&maxCell)[3]) noexcept {
    const int64 elementCount = (static_cast<int64>(maxCell[0]) - minCell[0] + 1) *
                               (static_cast<int64>(maxCell[1]) - minCell[1] + 1) *
                               (static_cast<int64>(maxCell[2]) - minCell[2] + 1);
    // max ≥ min이라 1 이상이다(칸 번호는 단조).
    ROCKS_ASSERT(elementCount >= 1);
    if (elementCount > static_cast<int64>(ClothSpringElementsPerTriangle)) {
        return false;
    }

    const usize mask = springs.heads.Size() - 1;
    for (int64 x = minCell[0]; x <= maxCell[0]; ++x) {
        for (int64 y = minCell[1]; y <= maxCell[1]; ++y) {
            for (int64 z = minCell[2]; z <= maxCell[2]; ++z) {
                const uint32 element = springs.elementCount++;
                const usize base = static_cast<usize>(element) * ClothSpringKeyValence;
                springs.elementKeys[base] = static_cast<int32>(x);
                springs.elementKeys[base + 1] = static_cast<int32>(y);
                springs.elementKeys[base + 2] = static_cast<int32>(z);
                springs.elementKeys[base + 3] = lod;
                springs.elementTriangles[element] = triangle;
                const usize bucket =
                    static_cast<usize>(ClothCollisionSpringHash(
                        static_cast<int32>(x), static_cast<int32>(y), static_cast<int32>(z), lod)) &
                    mask;
                springs.elementNext[element] = springs.heads[bucket];
                springs.heads[bucket] = static_cast<int32>(element);
            }
        }
    }

    return true;
}

// 12.4.4절: x로 동적 삼각형 계층 공간 해시를 만든다(단일 스레드 차례 — CXD10).
void ClothSpringBuildHash(const ClothSolverState& state, ClothCollisionSprings& springs) noexcept {
    for (int32& head : springs.heads) {
        head = ClothSpringNone;
    }

    springs.elementCount = 0;
    springs.usedLodCount = 0;
    const float minLodSize = 2.0f * (springs.thickness * 2.0f);
    const int32 minAllowableLod =
        minLodSize > 0.0f ? ClothCollisionSpringLod(minLodSize) : NumericLimits<int32>::Min();
    bool preallocatedUsed[ClothSpringPreallocatedLodCount] = {};
    bool skippedTriangle = false;
    const usize triangleCount = springs.triangles.Size() / ClothSpringTriangleValence;
    for (usize j = 0; j < triangleCount; ++j) {
        const usize base = j * ClothSpringTriangleValence;
        const Vec3& a = state.x[springs.triangles[base]];
        const Vec3& b = state.x[springs.triangles[base + 1]];
        const Vec3& c = state.x[springs.triangles[base + 2]];
        const Vec3 boundsMin = ClothSpringVectorMin(ClothSpringVectorMin(a, b), c);
        const Vec3 boundsMax = ClothSpringVectorMax(ClothSpringVectorMax(a, b), c);
        const int32 sideLod =
            ClothCollisionSpringLod(ClothSpringLongestSide(boundsMax - boundsMin));
        // UE FMath::Max(int32)다((B < A) ? A : B).
        const int32 lod = sideLod < minAllowableLod ? minAllowableLod : sideLod;
        const float cellSize = ClothCollisionSpringCellSize(lod);
        const int32 minCell[3] = {ClothSelfCollisionCell(boundsMin.x, cellSize),
                                  ClothSelfCollisionCell(boundsMin.y, cellSize),
                                  ClothSelfCollisionCell(boundsMin.z, cellSize)};
        const int32 maxCell[3] = {ClothSelfCollisionCell(boundsMax.x, cellSize),
                                  ClothSelfCollisionCell(boundsMax.y, cellSize),
                                  ClothSelfCollisionCell(boundsMax.z, cellSize)};
        if (!ClothSpringInsertTriangle(springs, static_cast<uint32>(j), lod, minCell, maxCell) &&
            !skippedTriangle) {
            skippedTriangle = true;
            Log::Warning(
                LogCloth,
                "Cloth collision spring hash skipped a triangle spanning more than 8 cells.");
        }

        springs.boundsMin[j] = boundsMin;
        springs.boundsMax[j] = boundsMax;
        if (lod >= ClothSpringMinPreallocatedLod && lod <= ClothSpringMaxPreallocatedLod) {
            preallocatedUsed[lod - ClothSpringMinPreallocatedLod] = true;
            continue;
        }

        // [−10, 10] 밖 LOD는 처음 쓴 차례다(UE TMap::Add — 있는 열쇠는 자리 유지).
        bool known = false;
        for (uint32 u = 0; u < springs.usedLodCount; ++u) {
            known = known || springs.usedLods[u] == lod;
        }

        if (!known) {
            springs.usedLods[springs.usedLodCount] = lod;
            springs.usedLodSizes[springs.usedLodCount] = cellSize;
            ++springs.usedLodCount;
        }
    }

    for (int32 lod = ClothSpringMinPreallocatedLod; lod <= ClothSpringMaxPreallocatedLod; ++lod) {
        if (preallocatedUsed[lod - ClothSpringMinPreallocatedLod]) {
            springs.usedLods[springs.usedLodCount] = lod;
            springs.usedLodSizes[springs.usedLodCount] = ClothCollisionSpringCellSize(lod);
            ++springs.usedLodCount;
        }
    }
}

// 12.4.5절 2: 질의 상자와 겹치고 넓은 시험(test)을 지난 동적 삼각형을 candidates에 붙인다(첫
// 자리 유지 — UE FindAllIntersections). 붙인 수를 돌려준다.
template <typename BroadphaseTest>
usize ClothSpringFindCandidatesIf(ClothCollisionSprings& springs, const Vec3& queryMin,
                                  const Vec3& queryMax, const BroadphaseTest& test) noexcept {
    usize candidateCount = 0;
    const usize mask = springs.heads.Size() - 1;
    for (uint32 u = 0; u < springs.usedLodCount; ++u) {
        const int32 lod = springs.usedLods[u];
        const float cellSize = springs.usedLodSizes[u];
        const int32 minCell[3] = {ClothSelfCollisionCell(queryMin.x, cellSize),
                                  ClothSelfCollisionCell(queryMin.y, cellSize),
                                  ClothSelfCollisionCell(queryMin.z, cellSize)};
        const int32 maxCell[3] = {ClothSelfCollisionCell(queryMax.x, cellSize),
                                  ClothSelfCollisionCell(queryMax.y, cellSize),
                                  ClothSelfCollisionCell(queryMax.z, cellSize)};
        for (int64 x = minCell[0]; x <= maxCell[0]; ++x) {
            for (int64 y = minCell[1]; y <= maxCell[1]; ++y) {
                for (int64 z = minCell[2]; z <= maxCell[2]; ++z) {
                    const int32 key[ClothSpringKeyValence] = {
                        static_cast<int32>(x), static_cast<int32>(y), static_cast<int32>(z), lod};
                    const usize bucket =
                        static_cast<usize>(ClothCollisionSpringHash(key[0], key[1], key[2], lod)) &
                        mask;
                    for (int32 element = springs.heads[bucket]; element != ClothSpringNone;
                         element = springs.elementNext[static_cast<usize>(element)]) {
                        const usize base = static_cast<usize>(element) * ClothSpringKeyValence;
                        if (springs.elementKeys[base] != key[0] ||
                            springs.elementKeys[base + 1] != key[1] ||
                            springs.elementKeys[base + 2] != key[2] ||
                            springs.elementKeys[base + 3] != key[3]) {
                            continue;
                        }

                        const uint32 triangle =
                            springs.elementTriangles[static_cast<usize>(element)];
                        if (!test(triangle) ||
                            !ClothSpringBoundsIntersect(springs.boundsMin[triangle],
                                                        springs.boundsMax[triangle], queryMin,
                                                        queryMax)) {
                            continue;
                        }

                        bool known = false;
                        for (usize c = 0; c < candidateCount; ++c) {
                            known = known || springs.candidates[c] == triangle;
                        }

                        if (!known) {
                            springs.candidates[candidateCount++] = triangle;
                        }
                    }
                }
            }
        }
    }

    return candidateCount;
}

// 12.4.5절 2·12.5.8절: 입자 particle의 넓은 시험이다. GIA가 켜졌으면 경계 색·고리 색 쌍을 빼고,
// 꼭짓점 하나라도 이웃 끔이면 뺀다.
usize ClothSpringFindCandidates(ClothCollisionSprings& springs,
                                const ClothSelfIntersections& intersections, uint32 lodOffset,
                                uint32 particle, const Vec3& queryMin,
                                const Vec3& queryMax) noexcept {
    const uint32 localParticle = particle - lodOffset;
    const bool gia = intersections.enabled;
    return ClothSpringFindCandidatesIf(springs, queryMin, queryMax, [&](uint32 triangle) noexcept {
        const usize corner = static_cast<usize>(triangle) * ClothSpringTriangleValence;
        if (gia) {
            const Array<uint32>& contours = intersections.vertexContours;
            const Array<uint32>& colors = intersections.vertexColors;
            bool boundary = ClothGiaIsBoundary(contours[localParticle], colors[localParticle]);
            bool loop = false;
            for (usize k = 0; k < ClothSpringTriangleValence; ++k) {
                const uint32 local = springs.triangles[corner + k] - lodOffset;
                boundary = boundary || ClothGiaIsBoundary(contours[local], colors[local]);
                loop = loop || ClothGiaIsLoop(contours[local], colors[local]);
            }

            if (boundary) {
                return false;
            }

            loop = loop || ClothGiaIsLoop(intersections.triangleContours[triangle],
                                          intersections.triangleColors[triangle]);
            if (ClothGiaIsLoop(contours[localParticle], colors[localParticle]) && loop) {
                return false;
            }
        }

        for (usize k = 0; k < ClothSpringTriangleValence; ++k) {
            if (ClothSpringNeighborDisabled(springs, localParticle,
                                            springs.triangles[corner + k] - lodOffset)) {
                return false;
            }
        }

        return true;
    });
}

// 12.5.8절: 입자 i와 꼭짓점·삼각형 색이 갈리는가다(UE ShouldFlipNormal의 ANY).
bool ClothSpringGiaShouldFlip(const ClothSelfIntersections& intersections, uint32 lodOffset,
                              uint32 particle, const uint32 (&corners)[3],
                              uint32 triangle) noexcept {
    const uint32 local = particle - lodOffset;
    const uint32 contours = intersections.vertexContours[local];
    const uint32 colors = intersections.vertexColors[local];
    for (const uint32 corner : corners) {
        const uint32 other = corner - lodOffset;
        if (ClothGiaShouldFlip(contours, colors, intersections.vertexContours[other],
                               intersections.vertexColors[other])) {
            return true;
        }
    }

    return ClothGiaShouldFlip(contours, colors, intersections.triangleContours[triangle],
                              intersections.triangleColors[triangle]);
}

} // namespace

usize FindCollisionSpringEdgeCandidates(ClothCollisionSprings& springs, uint32 v0, uint32 v1,
                                        const Vec3& queryMin, const Vec3& queryMax) noexcept {
    return ClothSpringFindCandidatesIf(springs, queryMin, queryMax, [&](uint32 triangle) noexcept {
        const usize corner = static_cast<usize>(triangle) * ClothSpringTriangleValence;
        for (usize k = 0; k < ClothSpringTriangleValence; ++k) {
            const uint32 vertex = springs.triangles[corner + k];
            if (vertex == v0 || vertex == v1) {
                return false;
            }
        }

        return true;
    });
}

int32 ClothSseFloorToInt32(float value) noexcept {
    return ClothSseRoundToInt32(value + value - ClothSpringHalf) >> 1;
}

int32 ClothSseCeilToInt32(float value) noexcept {
    return -(ClothSseRoundToInt32(-ClothSpringHalf - (value + value)) >> 1);
}

int32 ClothCollisionSpringLod(float cellSize) noexcept {
    if (cellSize <= ClothSpringHalf) {
        const uint32 inverse = static_cast<uint32>(ClothSseFloorToInt32(1.0f / cellSize));
        return -static_cast<int32>(ClothSpringFloorLog2(inverse));
    }

    return static_cast<int32>(
        ClothSpringCeilLogTwo(static_cast<uint32>(ClothSseCeilToInt32(cellSize))));
}

float ClothCollisionSpringCellSize(int32 lod) noexcept {
    if (lod >= 0) {
        return static_cast<float>(1ull << static_cast<uint32>(lod));
    }

    return 1.0f / static_cast<float>(1ull << static_cast<uint32>(-lod));
}

uint32 ClothCollisionSpringHash(int32 x, int32 y, int32 z, int32 lod) noexcept {
    return (static_cast<uint32>(x) * ClothSpringHashX) ^
           (static_cast<uint32>(y) * ClothSpringHashY) ^
           (static_cast<uint32>(z) * ClothSpringHashZ) ^
           (static_cast<uint32>(lod) * ClothSpringHashLod);
}

Vec3 ClothClosestPointOnTriangle(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& point,
                                 Vec3& bary) noexcept {
    const Vec3 p10 = p1 - p0;
    const Vec3 p20 = p2 - p0;
    const Vec3 p21 = p2 - p1;
    const Vec3 pp0 = point - p0;
    const float size10 = cloth_math::SizeSquared(p10);
    const float size20 = cloth_math::SizeSquared(p20);
    const float size21 = cloth_math::SizeSquared(p21);
    const float projP1 = Dot(pp0, p10);
    const float projP2 = Dot(pp0, p20);

    const auto projectToP01 = [&]() noexcept {
        bary.z = 0.0f;
        bary.y = ClothClamp(projP1 / size10, 0.0f, 1.0f);
        bary.x = 1.0f - bary.y;
        return bary.x * p0 + bary.y * p1;
    };

    const auto projectToP02 = [&]() noexcept {
        bary.y = 0.0f;
        bary.z = ClothClamp(projP2 / size20, 0.0f, 1.0f);
        bary.x = 1.0f - bary.z;
        return bary.x * p0 + bary.z * p2;
    };

    const auto projectToP12 = [&]() noexcept {
        const Vec3 p2p1 = p2 - p1;
        bary.x = 0.0f;
        bary.z = ClothClamp(Dot(p2p1, point - p1) / cloth_math::SizeSquared(p2p1), 0.0f, 1.0f);
        bary.y = 1.0f - bary.z;
        return bary.y * p1 + bary.z * p2;
    };

    // 퇴화 삼각형이다(UE (T)UE_DOUBLE_SMALL_NUMBER = 1e-8f).
    if (size10 < cloth_math::SmallNumber) {
        if (size20 < cloth_math::SmallNumber) {
            bary = Vec3(1.0f, 0.0f, 0.0f);
            return p0;
        }

        return projectToP02();
    }

    if (size20 < cloth_math::SmallNumber) {
        return projectToP01();
    }

    const float projSides = Dot(p10, p20);
    const float denom = size10 * size20 - projSides * projSides;
    if (denom < cloth_math::SmallNumber) {
        // 거의 일직선이면 가장 긴 변으로 투영한다.
        if (size21 > size20) {
            return projectToP12();
        }

        if (size20 > size10) {
            return projectToP02();
        }

        return projectToP01();
    }

    const float baryYNum = size20 * projP1 - projSides * projP2;
    const float baryZNum = size10 * projP2 - projSides * projP1;
    const float epsilonScaledByDenom = ClothSpringRegionEpsilon * denom;
    if (baryYNum + baryZNum > denom * (1.0f + ClothSpringRegionEpsilon)) {
        if (baryYNum < -epsilonScaledByDenom) {
            if (projP2 < size20) {
                return projectToP02();
            }
        } else if (baryZNum < -epsilonScaledByDenom) {
            if (projP1 < size10) {
                return projectToP01();
            }
        }

        return projectToP12();
    }

    if (baryYNum < -epsilonScaledByDenom) {
        if (baryZNum < -epsilonScaledByDenom) {
            if (projP1 > 0.0f) {
                return projectToP01();
            }
        }

        return projectToP02();
    }

    if (baryZNum < -epsilonScaledByDenom) {
        return projectToP01();
    }

    bary.y = baryYNum / denom;
    bary.z = baryZNum / denom;
    bary.x = 1.0f - bary.y - bary.z;
    return bary.x * p0 + bary.y * p1 + bary.z * p2;
}

Result<void> BuildLodCollisionSprings(const ClothSolverState& state, ClothSolverLod& lod,
                                      const ClothConfig& config, Allocator& allocator) noexcept {
    ClothCollisionSprings& springs = lod.collisionSprings;
    if (!config.useSelfCollisions) {
        return Result<void>::Success();
    }

    // 12.4.3절: 세 꼭짓점이 모두 고정인 삼각형을 뺀 동적 부분 메시다.
    const Array<uint32>& triangles = lod.triangles;
    for (usize t = 0; t + 2 < triangles.Size(); t += ClothSpringTriangleValence) {
        const uint32 corners[ClothSpringTriangleValence] = {lod.offset + triangles[t],
                                                            lod.offset + triangles[t + 1],
                                                            lod.offset + triangles[t + 2]};
        if (state.invM[corners[0]] == 0.0f && state.invM[corners[1]] == 0.0f &&
            state.invM[corners[2]] == 0.0f) {
            continue;
        }

        if (auto appended = springs.triangles.TryAppend(
                Span<const uint32>(corners, ClothSpringTriangleValence));
            !appended) {
            return appended;
        }
    }

    // 동적 정점은 동적 삼각형 꼭짓점의 첫 등장 차례 가운데 invM > 0이다.
    Array<uint8> seen(allocator);
    if (auto resized = seen.TryResize(lod.count); !resized) {
        return resized;
    }

    for (uint8& mark : seen) {
        mark = 0;
    }

    for (const uint32 particle : springs.triangles) {
        const uint32 local = particle - lod.offset;
        if (seen[local] != 0) {
            continue;
        }

        seen[local] = 1;
        if (state.invM[particle] > 0.0f) {
            if (auto pushed = springs.vertices.TryPushBack(particle); !pushed) {
                return pushed;
            }
        }
    }

    if (auto built = ClothSpringBuildNeighbors(lod, allocator, springs); !built) {
        return built;
    }

    const usize triangleCount = springs.triangles.Size() / ClothSpringTriangleValence;
    const usize elementCapacity = triangleCount * ClothSpringElementsPerTriangle;
    const usize constraintCapacity = springs.vertices.Size() * ClothSpringMaxConnectionsPerPoint;
    const usize bucketCount =
        triangleCount != 0
            ? ClothSpringRoundUpToPowerOfTwo(triangleCount * ClothSpringBucketsPerTriangle)
            : 0;
    if (auto resized = springs.elementKeys.TryResize(elementCapacity * ClothSpringKeyValence);
        !resized) {
        return resized;
    }

    if (auto resized = springs.elementTriangles.TryResize(elementCapacity); !resized) {
        return resized;
    }

    if (auto resized = springs.elementNext.TryResize(elementCapacity); !resized) {
        return resized;
    }

    if (auto resized = springs.heads.TryResize(bucketCount); !resized) {
        return resized;
    }

    Array<Vec3>* const triangleVectors[] = {&springs.boundsMin, &springs.boundsMax,
                                            &springs.resultBarys, &springs.resultPoints};
    for (Array<Vec3>* values : triangleVectors) {
        if (auto resized = values->TryResize(triangleCount); !resized) {
            return resized;
        }
    }

    Array<uint32>* const triangleIndices[] = {&springs.candidates, &springs.resultTriangles,
                                              &springs.resultOrder};
    for (Array<uint32>* values : triangleIndices) {
        if (auto resized = values->TryResize(triangleCount); !resized) {
            return resized;
        }
    }

    if (auto resized = springs.usedLods.TryResize(triangleCount); !resized) {
        return resized;
    }

    if (auto resized = springs.usedLodSizes.TryResize(triangleCount); !resized) {
        return resized;
    }

    if (auto resized = springs.resultPhis.TryResize(triangleCount); !resized) {
        return resized;
    }

    if (auto resized =
            springs.constraints.TryResize(constraintCapacity * ClothSpringConstraintValence);
        !resized) {
        return resized;
    }

    if (auto resized = springs.barys.TryResize(constraintCapacity); !resized) {
        return resized;
    }

    if (auto resized = springs.flips.TryResize(constraintCapacity); !resized) {
        return resized;
    }

    // 12.4.1절: t = FMath::Max(t, 0)((0 < t) ? t : 0 — NaN·−0은 +0), μ = Clamp(μ, 0, 1)다.
    springs.thickness = 0.0f < config.selfCollisionThickness ? config.selfCollisionThickness : 0.0f;
    springs.friction = ClothClamp(config.selfCollisionFriction, 0.0f, 1.0f);
    springs.enabled = true;
    return Result<void>::Success();
}

Result<void> InitCollisionSprings(const ClothSolverState& state, ClothCollisionSprings& springs,
                                  ClothSelfIntersections& intersections, uint32 lodOffset,
                                  uint32 lodCount) noexcept {
    springs.constraintCount = 0;
    springs.elementCount = 0;
    springs.usedLodCount = 0;
    if (springs.triangles.IsEmpty()) {
        return Result<void>::Success();
    }

    ClothSpringBuildHash(state, springs);
    // 12.5.2절 1: 해시 뒤·제약 찾기 앞에 교차를 분석한다(색은 아래 넓은 시험·뒤집음이 쓴다).
    Result<void> analyzed = Result<void>::Success();
    if (intersections.enabled) {
        analyzed = AnalyzeSelfIntersections(state, springs, intersections, lodOffset, lodCount);
    }

    const float thickness = springs.thickness;
    const float queryThickness =
        (thickness * ClothSpringExtraThicknessMult) + (thickness * ClothSpringExtraThicknessMult);
    const float queryThicknessSquared = queryThickness * queryThickness;
    const float referenceThickness = thickness + thickness;
    const float referenceThicknessSquared = referenceThickness * referenceThickness;
    for (const uint32 particle : springs.vertices) {
        const Vec3& position = state.x[particle];
        const Vec3 queryMin(position.x - queryThickness, position.y - queryThickness,
                            position.z - queryThickness);
        const Vec3 queryMax(position.x + queryThickness, position.y + queryThickness,
                            position.z + queryThickness);
        const usize candidateCount = ClothSpringFindCandidates(springs, intersections, lodOffset,
                                                               particle, queryMin, queryMax);

        // 12.4.5절 3: 좁은 시험이다.
        usize resultCount = 0;
        for (usize c = 0; c < candidateCount; ++c) {
            const uint32 triangle = springs.candidates[c];
            const usize corner = static_cast<usize>(triangle) * ClothSpringTriangleValence;
            Vec3 bary;
            const Vec3 closest = ClothClosestPointOnTriangle(
                state.x[springs.triangles[corner]], state.x[springs.triangles[corner + 1]],
                state.x[springs.triangles[corner + 2]], position, bary);
            const float distanceSquared = cloth_math::SizeSquared(position - closest);
            if (distanceSquared > queryThicknessSquared) {
                continue;
            }

            springs.resultTriangles[resultCount] = triangle;
            springs.resultBarys[resultCount] = bary;
            springs.resultPoints[resultCount] = closest;
            springs.resultPhis[resultCount] = math::Sqrt(distanceSquared);
            springs.resultOrder[resultCount] = static_cast<uint32>(resultCount);
            ++resultCount;
        }

        // 12.4.5절 4: 셋보다 많으면 φ 오름차순 UE IntroSort(불안정) 뒤 앞 셋이다.
        if (resultCount > ClothSpringMaxConnectionsPerPoint) {
            const Array<float>& phis = springs.resultPhis;
            cloth_ue_algo::IntroSort(Span<uint32>(springs.resultOrder.Data(), resultCount),
                                     [&phis](uint32 a, uint32 b) { return phis[a] < phis[b]; });
            resultCount = ClothSpringMaxConnectionsPerPoint;
        }

        for (usize r = 0; r < resultCount; ++r) {
            const uint32 result = springs.resultOrder[r];
            const uint32 triangle = springs.resultTriangles[result];
            const usize corner = static_cast<usize>(triangle) * ClothSpringTriangleValence;
            const uint32 a = springs.triangles[corner];
            const uint32 b = springs.triangles[corner + 1];
            const uint32 c = springs.triangles[corner + 2];
            const Vec3& bary = springs.resultBarys[result];
            // 12.4.5절 5: 기준(보간 애니메이션) 위치에서 이미 붙어 있으면 버린다.
            const Array<Vec3>& reference = state.interpolatedAnimPositions;
            const Vec3 referenceDifference = reference[particle] - bary.x * reference[a] -
                                             bary.y * reference[b] - bary.z * reference[c];
            if (cloth_math::SizeSquared(referenceDifference) < referenceThicknessSquared) {
                continue;
            }

            // 12.4.5절 6: 입자가 지금 삼각형 뒤에 있으면 뒤집는다.
            const Vec3 normal =
                cloth_math::GetSafeNormal(Cross(state.x[b] - state.x[a], state.x[c] - state.x[a]));
            bool flip = Dot(position - springs.resultPoints[result], normal) < 0.0f;
            uint8 flags = 0;
            // 12.5.8절: 색이 갈리면 반대쪽으로 끌고(뒤집음 반대) 마찰을 끈다.
            const uint32 corners[ClothSpringTriangleValence] = {a, b, c};
            if (intersections.enabled &&
                ClothSpringGiaShouldFlip(intersections, lodOffset, particle, corners, triangle)) {
                flip = !flip;
                flags = ClothSpringGiaFlipped;
            }

            const usize index = springs.constraintCount;
            const usize base = index * ClothSpringConstraintValence;
            springs.constraints[base] = particle;
            springs.constraints[base + 1] = a;
            springs.constraints[base + 2] = b;
            springs.constraints[base + 3] = c;
            springs.barys[index] = bary;
            springs.flips[index] = static_cast<uint8>(flags | (flip ? ClothSpringFlipNormal : 0));
            ++springs.constraintCount;
        }
    }

    return analyzed;
}

void ApplyCollisionSprings(ClothSolverState& state, const ClothCollisionSprings& springs) noexcept {
    const float height = 2.0f * springs.thickness;
    for (usize index = 0; index < springs.constraintCount; ++index) {
        const usize base = index * ClothSpringConstraintValence;
        const uint32 i = springs.constraints[base];
        const uint32 a = springs.constraints[base + 1];
        const uint32 b = springs.constraints[base + 2];
        const uint32 c = springs.constraints[base + 3];
        const Vec3& bary = springs.barys[index];
        const float triangleInverseMass =
            state.invM[a] * bary.x + state.invM[b] * bary.y + state.invM[c] * bary.z;
        const float combinedMass = state.invM[i] + triangleInverseMass;
        if (combinedMass <= ClothSpringMinCombinedMass) {
            continue;
        }

        const Vec3 pa = state.p[a];
        const Vec3 pb = state.p[b];
        const Vec3 pc = state.p[c];
        const Vec3 triangleNormal = cloth_math::GetSafeNormal(Cross(pb - pa, pc - pa));
        const uint8 flags = springs.flips[index];
        const Vec3 normal = (flags & ClothSpringFlipNormal) != 0 ? -triangleNormal : triangleNormal;
        // UE GetConstraintFrictionCoefficient: GIA 뒤집음 제약은 마찰 0이다(12.5.8절).
        const float friction = (flags & ClothSpringGiaFlipped) != 0 ? 0.0f : springs.friction;
        const Vec3 point = bary.x * pa + bary.y * pb + bary.z * pc;
        const float normalDifference = Dot(state.p[i] - point, normal);
        if (normalDifference > height) {
            continue;
        }

        const float normalDelta = height - normalDifference;
        const Vec3 repulsion = ClothSpringStiffness * normalDelta * normal / combinedMass;
        Vec3 frictionDelta(0.0f, 0.0f, 0.0f);
        if (friction > 0.0f) {
            const Vec3 previous = bary.x * state.x[a] + bary.y * state.x[b] + bary.z * state.x[c];
            const Vec3 relative = (state.p[i] - state.x[i]) - (point - previous) +
                                  (state.invM[i] - triangleInverseMass) * repulsion;
            const Vec3 tangent = relative - Dot(relative, normal) * normal;
            const float tangentLength = math::Sqrt(cloth_math::SizeSquared(tangent));
            const float limit = normalDelta * friction;
            // UE FMath::Min(a, b) = (a < b) ? a : b다.
            const float correction = limit < tangentLength ? limit : tangentLength;
            const float ratio =
                tangentLength < cloth_math::SmallNumber ? 0.0f : correction / tangentLength;
            frictionDelta = -ratio * tangent / combinedMass;
        }

        const Vec3 delta = repulsion + frictionDelta;
        state.p[i] += state.invM[i] * delta;
        state.p[a] -= state.invM[a] * bary.x * delta;
        state.p[b] -= state.invM[b] * bary.y * delta;
        state.p[c] -= state.invM[c] * bary.z * delta;
    }
}

} // namespace rocks::cloth_solver
