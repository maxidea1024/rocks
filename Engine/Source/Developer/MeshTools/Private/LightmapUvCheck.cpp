#include <MeshTools/LightmapUvCheck.h>

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MeshTools/StaticMeshBuilder.h>

namespace rocks {
namespace {

// UE AreUVsOutOfRange의 여유다(float 0.001 — UE는 float 경계 0 − 0.001·1 + 0.001과 double UV를
// 비교한다).
constexpr float UvCheckBoundsEpsilon = 0.001f;

// UE IsPointInTriangle의 같은 쪽 여유다(UE는 Epsilon = −0.001f를 넘기고 두 외적의 곱 ≥ −Epsilon을
// 본다 — float 0.001을 double과 비교한다).
constexpr float UvCheckSameSideEpsilon = 0.001f;

// UE 무게중심 (A + B + C) / 3.0f의 역수 곱이다(TVector2::operator/는 1/Scale을 곱한다).
constexpr double UvCheckCentroidScale = 1.0 / 3.0;

// texel 판정의 격자 한 변이다. 메시의 라이트맵 해상도와 무관하다(겹친 비율은 해상도에 거의 매이지
// 않는다).
constexpr uint32 UvCheckGridSide = 512;

// 덮은 횟수 가운데 겹친 몫이 이보다 크면 겹침이다(UE Lightmass OverlapThreshold).
constexpr double UvCheckTexelOverlapLimit = 0.01;

// 삼각형 표시 bit다. 짝 판정과 texel 판정이 따로 적는다.
constexpr uint8 UvCheckPairMark = 1;
constexpr uint8 UvCheckTexelMark = 2;

// UE FVector2D(double)로 옮긴 UV 하나다.
struct UvCheckPoint {
    double x = 0.0;
    double y = 0.0;
};

// 삼각형 하나의 UV 셋이다.
struct UvCheckTriangle {
    UvCheckPoint uv[3];
};

UvCheckTriangle UvCheckTriangleUvs(const StaticMeshBuildResult& lod, uint32 channel,
                                   uint32 triangle) noexcept {
    UvCheckTriangle out;
    const usize base = static_cast<usize>(channel) * lod.VertexCount();
    for (uint32 k = 0; k < 3; ++k) {
        const Vec2& uv = lod.texCoords[base + lod.indices[3 * static_cast<usize>(triangle) + k]];
        out.uv[k] = UvCheckPoint{static_cast<double>(uv.x), static_cast<double>(uv.y)};
    }

    return out;
}

UvCheckPoint UvCheckCentroid(const UvCheckTriangle& tri) noexcept {
    const double x = tri.uv[0].x + tri.uv[1].x + tri.uv[2].x;
    const double y = tri.uv[0].y + tri.uv[1].y + tri.uv[2].y;
    return UvCheckPoint{x * UvCheckCentroidScale, y * UvCheckCentroidScale};
}

bool UvCheckOutOfRange(const UvCheckTriangle& tri) noexcept {
    const double low = static_cast<double>(0.0f - UvCheckBoundsEpsilon);
    const double high = static_cast<double>(1.0f + UvCheckBoundsEpsilon);
    for (const UvCheckPoint& uv : tri.uv) {
        if (uv.x < low || uv.x > high || uv.y < low || uv.y > high) {
            return true;
        }
    }

    return false;
}

// UE SameSide: 변 a→b에서 p1·p2의 외적(z 성분 — 평면이라 x·y는 0) 곱이 여유 이상인지다.
bool UvCheckSameSide(const UvCheckPoint& p1, const UvCheckPoint& p2, const UvCheckPoint& a,
                     const UvCheckPoint& b) noexcept {
    const double edgeX = b.x - a.x;
    const double edgeY = b.y - a.y;
    const double cross1 = edgeX * (p1.y - a.y) - edgeY * (p1.x - a.x);
    const double cross2 = edgeX * (p2.y - a.y) - edgeY * (p2.x - a.x);
    return cross1 * cross2 >= static_cast<double>(UvCheckSameSideEpsilon);
}

bool UvCheckPointInTriangle(const UvCheckPoint& p, const UvCheckTriangle& tri) noexcept {
    const UvCheckPoint& a = tri.uv[0];
    const UvCheckPoint& b = tri.uv[1];
    const UvCheckPoint& c = tri.uv[2];
    return UvCheckSameSide(p, a, b, c) && UvCheckSameSide(p, b, a, c) &&
           UvCheckSameSide(p, c, a, b);
}

// a→b에서 본 p의 외적이다.
double UvCheckEdge(const UvCheckPoint& a, const UvCheckPoint& b, const UvCheckPoint& p) noexcept {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

// 격자 축 하나에서 중심이 [low, high] 안일 수 있는 texel의 범위 [first, end)다.
struct UvCheckRange {
    uint32 first = 0;
    uint32 end = 0;
};

UvCheckRange UvCheckRangeOf(double a, double b, double c) noexcept {
    constexpr double Side = static_cast<double>(UvCheckGridSide);
    const double low = math::Clamp(math::Min(a, math::Min(b, c)) * Side, 0.0, Side);
    const double high = math::Clamp(math::Max(a, math::Max(b, c)) * Side, 0.0, Side);
    const uint32 last = static_cast<uint32>(high);
    return UvCheckRange{static_cast<uint32>(low), last < UvCheckGridSide ? last + 1 : last};
}

bool UvCheckIsFinite(const UvCheckTriangle& tri) noexcept {
    for (const UvCheckPoint& uv : tri.uv) {
        if (!math::IsFinite(uv.x) || !math::IsFinite(uv.y)) {
            return false;
        }
    }

    return true;
}

// 삼각형들을 격자에 놓고 중심이 안인 texel을 센다(UE Lightmass ColorInvalidLightmapUVs의 뜻).
class UvCheckTexels {
public:
    explicit UvCheckTexels(Allocator& allocator) noexcept : owners_(allocator) {
    }

    Result<void> Reset() noexcept {
        // 새 칸은 0(주인 없음)이다.
        return owners_.TryResize(static_cast<usize>(UvCheckGridSide) * UvCheckGridSide);
    }

    // 삼각형 하나를 덮는다. 앞 삼각형이 덮은 texel이면 둘 다 marked에 적는다. 변 위의 중심은 안이
    // 아니라서 맞닿은 이웃은 겹치지 않는다.
    void Cover(const UvCheckTriangle& tri, uint32 triangle, Span<uint8> marked) noexcept {
        if (!UvCheckIsFinite(tri)) {
            return;
        }

        const UvCheckPoint& a = tri.uv[0];
        const UvCheckPoint& b = tri.uv[1];
        const UvCheckPoint& c = tri.uv[2];
        const double sign = UvCheckEdge(a, b, c) < 0.0 ? -1.0 : 1.0;
        const UvCheckRange columns = UvCheckRangeOf(a.x, b.x, c.x);
        const UvCheckRange rows = UvCheckRangeOf(a.y, b.y, c.y);
        for (uint32 row = rows.first; row < rows.end; ++row) {
            for (uint32 column = columns.first; column < columns.end; ++column) {
                const UvCheckPoint center{(column + 0.5) / UvCheckGridSide,
                                          (row + 0.5) / UvCheckGridSide};
                if (UvCheckEdge(a, b, center) * sign <= 0.0 ||
                    UvCheckEdge(b, c, center) * sign <= 0.0 ||
                    UvCheckEdge(c, a, center) * sign <= 0.0) {
                    continue;
                }

                ++covered_;
                uint32& owner = owners_[static_cast<usize>(row) * UvCheckGridSide + column];
                if (owner == 0) {
                    owner = triangle + 1;
                    continue;
                }

                ++overlapped_;
                marked[triangle] |= UvCheckTexelMark;
                marked[owner - 1] |= UvCheckTexelMark;
            }
        }
    }

    bool IsOverlapping() const noexcept {
        return static_cast<double>(overlapped_) >
               static_cast<double>(covered_) * UvCheckTexelOverlapLimit;
    }

private:
    // 처음 덮은 삼각형의 번호 + 1이다(0이면 없음).
    Array<uint32> owners_;
    uint64 covered_ = 0;
    uint64 overlapped_ = 0;
};

} // namespace

Result<LightmapUvCheck> CheckLightmapUvs(const StaticMeshBuildResult& lod,
                                         uint32 channel) noexcept {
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

    // 겹침으로 표시된 삼각형이다(UE TriangleOverlapCounts — 0이 아니면 건너뛴다).
    Array<uint8> marked(lod.indices.GetAllocator());
    if (auto resized = marked.TryResize(out.triangleCount); !resized) {
        return Result<LightmapUvCheck>::Failure(resized.Error());
    }

    for (uint32 current = 0; current < out.triangleCount; ++current) {
        const UvCheckTriangle currentUvs = UvCheckTriangleUvs(lod, channel, current);
        const UvCheckPoint currentCentroid = UvCheckCentroid(currentUvs);
        if (UvCheckOutOfRange(currentUvs)) {
            ++out.outOfBoundsCount;
        }

        if (marked[current] != 0) {
            continue;
        }

        // UE와 같이 지금 삼각형은 한 번 표시돼도 남은 삼각형과 계속 견준다.
        for (uint32 other = current + 1; other < out.triangleCount; ++other) {
            if (marked[other] != 0) {
                continue;
            }

            const UvCheckTriangle otherUvs = UvCheckTriangleUvs(lod, channel, other);
            const UvCheckPoint otherCentroid = UvCheckCentroid(otherUvs);
            if (UvCheckPointInTriangle(currentCentroid, otherUvs) ||
                UvCheckPointInTriangle(otherCentroid, currentUvs)) {
                out.overlapCount += 2;
                marked[current] = UvCheckPairMark;
                marked[other] = UvCheckPairMark;
            }
        }
    }

    // 짝 판정의 여유는 UV⁴ 단위라 작은 삼각형끼리의 겹침을 놓친다. UE는 그것을 굽는 동안 texel로
    // 찾는다.
    UvCheckTexels texels(lod.indices.GetAllocator());
    if (auto reset = texels.Reset(); !reset) {
        return Result<LightmapUvCheck>::Failure(reset.Error());
    }

    for (uint32 triangle = 0; triangle < out.triangleCount; ++triangle) {
        texels.Cover(UvCheckTriangleUvs(lod, channel, triangle), triangle, marked.View());
    }

    if (texels.IsOverlapping()) {
        for (const uint8 mark : marked) {
            out.overlapCount += mark == UvCheckTexelMark ? 1 : 0;
        }
    }

    out.status = out.outOfBoundsCount != 0 || out.overlapCount != 0 ? LightmapUvCheckStatus::Bad
                                                                    : LightmapUvCheckStatus::Ok;
    return Result<LightmapUvCheck>::Success(out);
}

} // namespace rocks
