#include <MeshTools/LightmapUvCheck.h>

#include <Core/Containers/Array.h>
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
                marked[current] = 1;
                marked[other] = 1;
            }
        }
    }

    out.status = out.outOfBoundsCount != 0 || out.overlapCount != 0 ? LightmapUvCheckStatus::Bad
                                                                    : LightmapUvCheckStatus::Ok;
    return Result<LightmapUvCheck>::Success(out);
}

} // namespace rocks
