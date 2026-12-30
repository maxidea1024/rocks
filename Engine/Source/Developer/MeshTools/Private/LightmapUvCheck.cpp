#include "LightmapUvScan.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/StaticMeshBuilder.h>

namespace rocks {

namespace lightmap_uv {

namespace {

// UE AreUVsOutOfRange의 여유다(float 0.001 — UE는 float 경계 0 − 0.001·1 + 0.001과 double UV를
// 비교한다).
constexpr float BoundsEpsilon = 0.001f;

// UE IsPointInTriangle의 같은 쪽 여유다(UE는 Epsilon = −0.001f를 넘기고 두 외적의 곱 ≥ −Epsilon을
// 본다 — float 0.001을 double과 비교한다).
constexpr float SameSideEpsilon = 0.001f;

// (두 배 넓이)²이 이보다 작은 삼각형은 어떤 점도 담지 못한다. 세 변의 외적이 두 배 넓이를 나누므로
// 가장 작은 것은 그 1/3 이하이고, 그것과 두 배 넓이의 곱이 0.001 이상이어야 하기 때문이다(한계
// 0.003에서 반올림만큼 내렸다).
constexpr double HoldingAreaSquared = 0.0029;

// texel 판정의 격자 한 변이다. 메시의 라이트맵 해상도와 무관하다(겹친 비율은 해상도에 거의 매이지
// 않는다).
constexpr uint32 GridSide = 512;

// 덮은 횟수 가운데 겹친 몫이 이보다 크면 겹침이다(UE Lightmass OverlapThreshold).
constexpr double TexelOverlapLimit = 0.01;

// UE SameSide: 변 a→b에서 p1·p2의 외적(z 성분 — 평면이라 x·y는 0) 곱이 여유 이상인지다.
bool IsSameSide(const UvPoint& p1, const UvPoint& p2, const UvPoint& a, const UvPoint& b) noexcept {
    return EdgeCross(a, b, p1) * EdgeCross(a, b, p2) >= static_cast<double>(SameSideEpsilon);
}

bool IsPointInTriangle(const UvPoint& p, const UvTriangle& tri) noexcept {
    const UvPoint& a = tri.uv[0];
    const UvPoint& b = tri.uv[1];
    const UvPoint& c = tri.uv[2];
    return IsSameSide(p, a, b, c) && IsSameSide(p, b, a, c) && IsSameSide(p, c, a, b);
}

// 다른 삼각형의 무게중심을 담을 수 있는지다. 좌표가 NaN이면 담지 못한다(외적의 곱도 NaN이다).
// 무한대 때문에 넓이가 NaN이면 참이다(판정에 맡긴다).
bool CanHoldPoint(const UvTriangle& tri) noexcept {
    for (const UvPoint& uv : tri.uv) {
        if (math::IsNaN(uv.x) || math::IsNaN(uv.y)) {
            return false;
        }
    }

    const double area = TwiceArea(tri);
    return !(area * area < HoldingAreaSquared);
}

// 담을 수 있는 삼각형들의 번호다(작은 번호부터).
Result<void> CollectHolders(const UvMesh& mesh, Array<uint32>& out) noexcept {
    for (uint32 triangle = 0; triangle < mesh.TriangleCount(); ++triangle) {
        if (CanHoldPoint(mesh.Triangle(triangle))) {
            if (auto added = out.TryPushBack(triangle); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// UE CheckLODLightMapUVs의 짝 판정이다. 겹침 수를 돌려주고 marked에 표시한다. 둘 다 점을 담을 수
// 없는 짝만 건너뛰므로 수가 달라지지 않는다.
uint32 MarkPairs(const UvMesh& mesh, Span<const uint32> holders, Span<uint8> marked) noexcept {
    const uint32 count = mesh.TriangleCount();
    uint32 overlaps = 0;
    usize nextHolder = 0;
    for (uint32 current = 0; current < count; ++current) {
        const bool holds = nextHolder < holders.Size() && holders[nextHolder] == current;
        nextHolder += holds ? 1 : 0;
        if (marked[current] != 0) {
            continue;
        }

        // UE와 같이 지금 삼각형은 한 번 표시돼도 남은 삼각형과 계속 견준다.
        const UvTriangle currentUvs = mesh.Triangle(current);
        const UvPoint currentCentroid = Centroid(currentUvs);
        const auto compare = [&](uint32 other) noexcept {
            if (marked[other] != 0) {
                return;
            }

            const UvTriangle otherUvs = mesh.Triangle(other);
            if (IsPointInTriangle(currentCentroid, otherUvs) ||
                IsPointInTriangle(Centroid(otherUvs), currentUvs)) {
                overlaps += 2;
                marked[current] = PairMark;
                marked[other] = PairMark;
            }
        };

        if (holds) {
            for (uint32 other = current + 1; other < count; ++other) {
                compare(other);
            }
        } else {
            for (usize index = nextHolder; index < holders.Size(); ++index) {
                compare(holders[index]);
            }
        }
    }

    return overlaps;
}

// 삼각형들을 격자에 놓고 중심이 안인 texel을 센다(UE Lightmass ColorInvalidLightmapUVs의 뜻).
class TexelGrid {
public:
    explicit TexelGrid(Allocator& allocator) noexcept : owners_(allocator) {
    }

    Result<void> Reset() noexcept {
        // 새 칸은 0(주인 없음)이다.
        return owners_.TryResize(static_cast<usize>(GridSide) * GridSide);
    }

    // 삼각형 하나를 덮는다. 앞 삼각형이 덮은 texel이면 둘 다 marked에 적는다.
    void Cover(const UvTriangle& tri, uint32 triangle, Span<uint8> marked) noexcept {
        uint64 visited = 0;
        VisitCoveredTexels<EdgeCenters::Outside>(
            ToTexels(tri, GridSide, 0.0), GridSide, visited,
            [&](uint32 row, uint32 column) noexcept {
                ++covered_;
                uint32& owner = owners_[static_cast<usize>(row) * GridSide + column];
                if (owner == 0) {
                    owner = triangle + 1;
                    return;
                }

                ++overlapped_;
                marked[triangle] |= TexelMark;
                marked[owner - 1] |= TexelMark;
            });
    }

    bool IsOverlapping() const noexcept {
        return static_cast<double>(overlapped_) > static_cast<double>(covered_) * TexelOverlapLimit;
    }

    // 겹친 몫이 1/2 이상이고, 더 덮어도 줄지 않는지다(처음 덮는 칸은 칸 수를 넘지 못한다).
    bool IsCertain() const noexcept {
        return covered_ > uint64{2} * GridSide * GridSide;
    }

private:
    // 처음 덮은 삼각형의 번호 + 1이다(0이면 없음).
    Array<uint32> owners_;
    uint64 covered_ = 0;
    uint64 overlapped_ = 0;
};

} // namespace

bool IsOutOfRange(const UvTriangle& tri) noexcept {
    const double low = static_cast<double>(0.0f - BoundsEpsilon);
    const double high = static_cast<double>(1.0f + BoundsEpsilon);
    for (const UvPoint& uv : tri.uv) {
        if (uv.x < low || uv.x > high || uv.y < low || uv.y > high) {
            return true;
        }
    }

    return false;
}

Result<bool> FindUvOverlap(const UvMesh& mesh, Allocator& scratch, Span<uint8> marked) noexcept {
    TexelGrid grid(scratch);
    if (auto reset = grid.Reset(); !reset) {
        return Result<bool>::Failure(reset.Error());
    }

    const uint32 count = mesh.TriangleCount();
    for (uint32 triangle = 0; triangle < count && !grid.IsCertain(); ++triangle) {
        grid.Cover(mesh.Triangle(triangle), triangle, marked);
    }

    if (grid.IsOverlapping()) {
        return Result<bool>::Success(true);
    }

    // 문턱 아래의 표시는 겹침이 아니다.
    for (uint8& mark : marked) {
        mark = 0;
    }

    Array<uint32> holders(scratch);
    if (auto collected = CollectHolders(mesh, holders); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    for (uint32 triangle = 0; triangle < count; ++triangle) {
        const UvPoint centroid = Centroid(mesh.Triangle(triangle));
        for (const uint32 holder : holders) {
            if (holder != triangle && IsPointInTriangle(centroid, mesh.Triangle(holder))) {
                marked[triangle] = PairMark;
                marked[holder] = PairMark;
                return Result<bool>::Success(true);
            }
        }
    }

    return Result<bool>::Success(false);
}

} // namespace lightmap_uv

Result<LightmapUvCheck> CheckLightmapUvs(const StaticMeshBuildResult& lod,
                                         uint32 channel) noexcept {
    using namespace lightmap_uv;
    LightmapUvCheck out;
    out.triangleCount = static_cast<uint32>(lod.indices.Size() / 3);
    if (out.triangleCount == 0) {
        out.status = LightmapUvCheckStatus::NoTriangles;
        return Result<LightmapUvCheck>::Success(out);
    }

    if (channel >= lod.texCoordChannels) {
        out.status = LightmapUvCheckStatus::Missing;
        return Result<LightmapUvCheck>::Success(out);
    }

    Allocator& scratch = lod.indices.GetAllocator();
    const usize vertices = lod.VertexCount();
    const UvMesh mesh{lod.texCoords.View().Slice(channel * vertices, vertices), lod.indices.View()};
    bool hasArea = false;
    for (uint32 triangle = 0; triangle < out.triangleCount; ++triangle) {
        const UvTriangle uvs = mesh.Triangle(triangle);
        out.outOfBoundsCount += IsOutOfRange(uvs) ? 1 : 0;
        hasArea |= IsFinite(uvs) && TwiceArea(uvs) != 0.0;
    }

    // 겹침으로 표시된 삼각형이다(UE TriangleOverlapCounts — 0이 아니면 건너뛴다).
    Array<uint8> marked(scratch);
    Array<uint32> holders(scratch);
    Result<void> ready = marked.TryResize(out.triangleCount);
    if (ready) {
        ready = CollectHolders(mesh, holders);
    }

    // 짝 판정의 여유는 UV⁴ 단위라 작은 삼각형끼리의 겹침을 놓친다. UE는 그것을 굽는 동안 texel로
    // 찾는다.
    TexelGrid grid(scratch);
    if (ready) {
        ready = grid.Reset();
    }

    if (!ready) {
        return Result<LightmapUvCheck>::Failure(ready.Error());
    }

    out.overlapCount = MarkPairs(mesh, holders.View(), marked.View());
    for (uint32 triangle = 0; triangle < out.triangleCount; ++triangle) {
        grid.Cover(mesh.Triangle(triangle), triangle, marked.View());
    }

    if (grid.IsOverlapping()) {
        for (const uint8 mark : marked) {
            out.overlapCount += mark == TexelMark ? 1 : 0;
        }
    }

    if (out.outOfBoundsCount != 0 || out.overlapCount != 0) {
        out.status = LightmapUvCheckStatus::Bad;
    } else if (!hasArea) {
        out.status = LightmapUvCheckStatus::NoArea;
    }

    return Result<LightmapUvCheck>::Success(out);
}

} // namespace rocks
