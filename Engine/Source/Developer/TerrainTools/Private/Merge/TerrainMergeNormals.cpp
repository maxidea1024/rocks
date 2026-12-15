// 병합 높이의 정점 법선(Docs/Design/Terrain 5.1절 5·5.3절 4 — UE GenerateNormalsPS,
// LandscapeEditLayersHeightmaps.usf:165–238, ComputeNullableTriangleNormal — LandscapeCommon.ush).
#include "TerrainShaderMath.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>

namespace rocks {

namespace {

constexpr usize NormalTriangleCount = 6;
constexpr float NormalByteMax = 255.0f;
constexpr float NormalHalf = 0.5f;
// UE ExtractSampleInfo는 texel 중심((좌표 + 0.5) · scale)을 위치로 쓴다.
constexpr float NormalTexelCenter = 0.5f;

// 표본 하나의 위치와 있음 여부다(UE ExtractSampleInfo의 xyz·w).
struct NormalSample {
    Vec3 position;
    bool valid = false;
};

// 쓸 삼각형이 없을 때의 법선이다(5.3절 4 — UE는 NaN).
constexpr float FallbackNormalZ = 1.0f;

// 이웃 표본 번호다(UE 주석 그림: TL·TT·LL·CC·RR·BB·BR).
constexpr usize NormalSampleTopLeft = 0;
constexpr usize NormalSampleTop = 1;
constexpr usize NormalSampleLeft = 2;
constexpr usize NormalSampleCenter = 3;
constexpr usize NormalSampleRight = 4;
constexpr usize NormalSampleBottom = 5;
constexpr usize NormalSampleBottomRight = 6;
constexpr usize NormalSampleCount = 7;

// 이웃 표본의 격자 offset이다(표본 번호 순서).
constexpr int32 NormalSampleOffsets[NormalSampleCount][2] = {{-1, -1}, {0, -1}, {-1, 0}, {0, 0},
                                                             {1, 0},   {0, 1},  {1, 1}};

// 여섯 삼각형의 표본이다(UE N0–N5: ComputeNullableTriangleNormal 인자 순서 그대로).
constexpr usize NormalTriangles[NormalTriangleCount][3] = {
    {NormalSampleCenter, NormalSampleLeft, NormalSampleTopLeft},       // N0 = (CC, LL, TL)
    {NormalSampleTopLeft, NormalSampleTop, NormalSampleCenter},        // N1 = (TL, TT, CC)
    {NormalSampleLeft, NormalSampleCenter, NormalSampleBottom},        // N2 = (LL, CC, BB)
    {NormalSampleRight, NormalSampleCenter, NormalSampleTop},          // N3 = (RR, CC, TT)
    {NormalSampleBottomRight, NormalSampleBottom, NormalSampleCenter}, // N4 = (BR, BB, CC)
    {NormalSampleCenter, NormalSampleRight, NormalSampleBottomRight}}; // N5 = (CC, RR, BR)

Vec3 ShaderCross(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

// HLSL normalize다. 길이 0이면 0 벡터를 돌려준다(호출자가 다룬다).
Vec3 ShaderNormalize(const Vec3& value) noexcept {
    const float lengthSquared = value.x * value.x + value.y * value.y + value.z * value.z;
    if (lengthSquared <= 0.0f) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    const float inverse = 1.0f / math::Sqrt(lengthSquared);
    return Vec3(value.x * inverse, value.y * inverse, value.z * inverse);
}

Vec3 SubtractNormalPoints(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

NormalSample ReadNormalSample(const TerrainNormalGrid& grid, int32 x, int32 y) noexcept {
    NormalSample sample;
    if (x < 0 || y < 0 || x >= grid.width || y >= grid.height) {
        return sample;
    }

    const usize index =
        static_cast<usize>(y) * static_cast<usize>(grid.width) + static_cast<usize>(x);
    sample.valid = grid.valid.IsEmpty() || grid.valid[index] != 0;
    const float scaleX = static_cast<float>(grid.scale.x);
    const float scaleY = static_cast<float>(grid.scale.y);
    const float scaleZ = static_cast<float>(grid.scale.z);
    // UE ScaleHeight: (h − MID) * LandscapeGridScale.z * TERRAIN_ZSCALE.
    const float height = (static_cast<float>(grid.heights[index]) - TerrainHeightCodec::MidValue) *
                         scaleZ * TerrainHeightCodec::HeightScale;
    // 위치는 지형 전체 정점 좌표로 구한다(같은 정점은 어느 조각에서 구해도 같다 — 5.3절 4).
    const float terrainX = static_cast<float>(grid.originX + x);
    const float terrainY = static_cast<float>(grid.originY + y);
    sample.position = Vec3((terrainX + NormalTexelCenter) * scaleX,
                           (terrainY + NormalTexelCenter) * scaleY, height);
    return sample;
}

// float로 바꾼 scale로 검사한다(double로 유한해도 float에서 무한일 수 있다).
bool IsUsableNormalScale(const Vec3d& scale) noexcept {
    const float scaleX = static_cast<float>(scale.x);
    const float scaleY = static_cast<float>(scale.y);
    const float scaleZ = static_cast<float>(scale.z);
    return math::IsFinite(scaleX) && math::IsFinite(scaleY) && math::IsFinite(scaleZ) &&
           scaleX > 0.0f && scaleY > 0.0f;
}

// 둘레 한 줄(−1과 width)까지 원점을 더해도 int32 안인지 본다.
bool IsUsableNormalOrigin(const TerrainNormalGrid& grid) noexcept {
    constexpr int64 Low = static_cast<int64>(NumericLimits<int32>::Min());
    constexpr int64 High = static_cast<int64>(NumericLimits<int32>::Max());
    const int64 minX = static_cast<int64>(grid.originX) - 1;
    const int64 minY = static_cast<int64>(grid.originY) - 1;
    const int64 maxX = static_cast<int64>(grid.originX) + grid.width;
    const int64 maxY = static_cast<int64>(grid.originY) + grid.height;
    return minX >= Low && minY >= Low && maxX <= High && maxY <= High;
}

} // namespace

Vec3 TerrainMerge::ComputeNormal(const TerrainNormalGrid& grid, int32 x, int32 y) noexcept {
    NormalSample samples[NormalSampleCount];
    for (usize index = 0; index < NormalSampleCount; ++index) {
        samples[index] = ReadNormalSample(grid, x + NormalSampleOffsets[index][0],
                                          y + NormalSampleOffsets[index][1]);
    }

    Vec3 sum(0.0f, 0.0f, 0.0f);
    for (const auto& triangle : NormalTriangles) {
        const NormalSample& p0 = samples[triangle[0]];
        const NormalSample& p1 = samples[triangle[1]];
        const NormalSample& p2 = samples[triangle[2]];
        // UE: normalize(cross(P0 − P1, P1 − P2)) × P0.w × P1.w × P2.w
        // — 표본이 하나라도 없으면 0이다.
        if (!p0.valid || !p1.valid || !p2.valid) {
            continue;
        }

        const Vec3 normal =
            ShaderNormalize(ShaderCross(SubtractNormalPoints(p0.position, p1.position),
                                        SubtractNormalPoints(p1.position, p2.position)));
        sum = Vec3(sum.x + normal.x, sum.y + normal.y, sum.z + normal.z);
    }

    const Vec3 result = ShaderNormalize(sum);
    if (result.x == 0.0f && result.y == 0.0f && result.z == 0.0f) {
        return Vec3(0.0f, 0.0f, FallbackNormalZ);
    }

    return result;
}

uint8 TerrainMerge::EncodeNormalComponent(float component) noexcept {
    if (math::IsNaN(component)) {
        return 0;
    }

    const float unit = (component + 1.0f) * NormalHalf;
    const float scaled = math::Clamp(unit, 0.0f, 1.0f) * NormalByteMax;
    return static_cast<uint8>(math::Floor(scaled + NormalHalf));
}

Result<void> TerrainMerge::ComputeNormals(const TerrainNormalGrid& grid, int32 x0, int32 y0,
                                          int32 width, int32 height, Span<uint8> normalX,
                                          Span<uint8> normalY) noexcept {
    if (grid.width <= 0 || grid.height <= 0 || !IsUsableNormalScale(grid.scale) ||
        !IsUsableNormalOrigin(grid)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize gridCount = static_cast<usize>(grid.width) * static_cast<usize>(grid.height);
    if (grid.heights.Size() != gridCount ||
        (!grid.valid.IsEmpty() && grid.valid.Size() != gridCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (x0 < 0 || y0 < 0 || width <= 0 || height <= 0 || x0 > grid.width - width ||
        y0 > grid.height - height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize outputCount = static_cast<usize>(width) * static_cast<usize>(height);
    if (normalX.Size() != outputCount || normalY.Size() != outputCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize output =
                static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x);
            const int32 gridX = x0 + x;
            const int32 gridY = y0 + y;
            const usize gridIndex = static_cast<usize>(gridY) * static_cast<usize>(grid.width) +
                                    static_cast<usize>(gridX);
            if (!grid.valid.IsEmpty() && grid.valid[gridIndex] == 0) {
                normalX[output] = TerrainHeightCodec::DefaultNormal;
                normalY[output] = TerrainHeightCodec::DefaultNormal;
                continue;
            }

            const Vec3 normal = ComputeNormal(grid, gridX, gridY);
            normalX[output] = EncodeNormalComponent(normal.x);
            normalY[output] = EncodeNormalComponent(normal.y);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
