// 병합 법선 시험(Docs/Design/Terrain 12.1절 "병합 법선"·12.3절 UE 식 대조, 5.3절 4, 10.1절 TN1b).
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_merge_normal_tests_file {

namespace {

constexpr uint16 Mid = 32768;

// ---- UE 식 참조 계산(LandscapeEditLayersHeightmaps.usf GenerateNormalsPS를 줄마다 옮김)
// ----------

// float4 표본: xyz 위치, w 있음(1)·없음(0).
struct ReferenceSample {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct ReferenceNormal {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// ExtractSampleInfo(:79–86): 격자 밖이나 component 없는 칸은 w = 0. 위치는
// float3((좌표 + 0.5) * LandscapeGridScale.xy, ScaleHeight(높이))이다.
ReferenceSample ReferenceExtractSampleInfo(const TerrainNormalGrid& grid, int32 x,
                                           int32 y) noexcept {
    const bool inside = x >= 0 && y >= 0 && x < grid.width && y < grid.height;
    const usize index = inside ? static_cast<usize>(y * grid.width + x) : 0;
    const bool hasComponent = inside && (grid.valid.IsEmpty() || grid.valid[index] != 0);
    // 격자 밖 표본의 높이는 w = 0이라 결과에 들어가지 않는다(UE는 clamp 표본을 읽는다).
    const float packedHeight = inside ? static_cast<float>(grid.heights[index]) : 32768.0f;
    ReferenceSample sample;
    sample.x = (static_cast<float>(x) + 0.5f) * static_cast<float>(grid.scale.x);
    sample.y = (static_cast<float>(y) + 0.5f) * static_cast<float>(grid.scale.y);
    // ScaleHeight(:69–72): (InHeight − LANDSCAPE_MID_VALUE) * InLandscapeGridScale.z *
    // TERRAIN_ZSCALE.
    sample.z = (packedHeight - 32768.0f) * static_cast<float>(grid.scale.z) * (1.0f / 128.0f);
    sample.w = hasComponent ? 1.0f : 0.0f;
    return sample;
}

ReferenceNormal ReferenceNormalize(ReferenceNormal value) noexcept {
    const float lengthSquared = value.x * value.x + value.y * value.y + value.z * value.z;
    const float inverse = 1.0f / math::Sqrt(lengthSquared);
    return ReferenceNormal{value.x * inverse, value.y * inverse, value.z * inverse};
}

// LandscapeCommon.ush:96–100 ComputeNullableTriangleNormal:
// normalize(cross(P0.xyz − P1.xyz, P1.xyz − P2.xyz)) * P0.w * P1.w * P2.w.
ReferenceNormal ReferenceTriangleNormal(const ReferenceSample& p0, const ReferenceSample& p1,
                                        const ReferenceSample& p2) noexcept {
    const float ax = p0.x - p1.x;
    const float ay = p0.y - p1.y;
    const float az = p0.z - p1.z;
    const float bx = p1.x - p2.x;
    const float by = p1.y - p2.y;
    const float bz = p1.z - p2.z;
    const ReferenceNormal normal = ReferenceNormalize(
        ReferenceNormal{ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx});
    const float weight = p0.w * p1.w * p2.w;
    return ReferenceNormal{normal.x * weight, normal.y * weight, normal.z * weight};
}

ReferenceNormal ReferenceAdd(ReferenceNormal left, ReferenceNormal right) noexcept {
    return ReferenceNormal{left.x + right.x, left.y + right.y, left.z + right.z};
}

// GenerateNormalsPS(:165–238) 한 정점. 합이 0이면 Rocks 규칙 (0, 0, 1)(5.3절 4 — UE는 NaN).
ReferenceNormal ReferenceGenerateNormal(const TerrainNormalGrid& grid, int32 x, int32 y) noexcept {
    const ReferenceSample tl = ReferenceExtractSampleInfo(grid, x - 1, y - 1);
    const ReferenceSample tt = ReferenceExtractSampleInfo(grid, x + 0, y - 1);
    const ReferenceSample cc = ReferenceExtractSampleInfo(grid, x + 0, y + 0);
    const ReferenceSample ll = ReferenceExtractSampleInfo(grid, x - 1, y + 0);
    const ReferenceSample rr = ReferenceExtractSampleInfo(grid, x + 1, y + 0);
    const ReferenceSample br = ReferenceExtractSampleInfo(grid, x + 1, y + 1);
    const ReferenceSample bb = ReferenceExtractSampleInfo(grid, x + 0, y + 1);
    const ReferenceNormal n0 = ReferenceTriangleNormal(cc, ll, tl);
    const ReferenceNormal n1 = ReferenceTriangleNormal(tl, tt, cc);
    const ReferenceNormal n2 = ReferenceTriangleNormal(ll, cc, bb);
    const ReferenceNormal n3 = ReferenceTriangleNormal(rr, cc, tt);
    const ReferenceNormal n4 = ReferenceTriangleNormal(br, bb, cc);
    const ReferenceNormal n5 = ReferenceTriangleNormal(cc, rr, br);
    // N0 + N1 + N2 + N3 + N4 + N5(왼쪽부터). 없는 삼각형은 0 벡터라 더해도 값이 같다.
    const ReferenceNormal sum = ReferenceAdd(
        ReferenceAdd(ReferenceAdd(ReferenceAdd(ReferenceAdd(n0, n1), n2), n3), n4), n5);
    if (sum.x == 0.0f && sum.y == 0.0f && sum.z == 0.0f) {
        return ReferenceNormal{0.0f, 0.0f, 1.0f};
    }

    return ReferenceNormalize(sum);
}

// FinalNormal = (FinalNormal + 1.0) * 0.5를 RGBA8 unorm으로 쓴다(D3D float → UNORM: clamp, × 255,
// + 0.5, 소수 버림).
uint8 ReferenceUnorm(float component) noexcept {
    float value = (component + 1.0f) * 0.5f;
    value = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    return static_cast<uint8>(math::Floor(value * 255.0f + 0.5f));
}

// ---- 도우미 -------------------------------------------------------------------------------------

struct NormalTestRandom {
    uint32 state = 0x2545F491u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

TerrainNormalGrid MakeGrid(int32 width, int32 height, const Array<uint16>& heights) noexcept {
    TerrainNormalGrid grid;
    grid.width = width;
    grid.height = height;
    grid.heights = Span<const uint16>(heights.Data(), heights.Size());
    return grid;
}

} // namespace

TEST(TerrainTools_EncodeNormalComponent) {
    CHECK(TerrainMerge::EncodeNormalComponent(-1.0f) == 0);
    CHECK(TerrainMerge::EncodeNormalComponent(1.0f) == 255);
    // 0 → 0.5 × 255 + 0.5 = 128(평평한 지형의 GPU 병합 법선 byte — CPU PackNormal의 127과 다르다).
    CHECK(TerrainMerge::EncodeNormalComponent(0.0f) == 128);
    CHECK(TerrainMerge::EncodeNormalComponent(-2.0f) == 0);
    CHECK(TerrainMerge::EncodeNormalComponent(3.0f) == 255);
    for (int32 step = -1000; step <= 1000; ++step) {
        const float value = static_cast<float>(step) / 1000.0f;
        if (TerrainMerge::EncodeNormalComponent(value) != ReferenceUnorm(value)) {
            CHECK(false);
            break;
        }
    }
}

// 평평한 격자는 (0, 0, 1), x로 정점마다 128(= 100 cm) 오르는 45도 비탈은 (−1/√2, 0, 1/√2)다.
TEST(TerrainTools_NormalFlatAndSlope) {
    constexpr int32 Size = 5;
    SystemAllocator allocator;
    Array<uint16> heights(allocator);
    REQUIRE(heights.TryResize(Size * Size));
    for (uint16& height : heights) {
        height = Mid;
    }

    const TerrainNormalGrid flat = MakeGrid(Size, Size, heights);
    for (int32 y = 0; y < Size; ++y) {
        for (int32 x = 0; x < Size; ++x) {
            const Vec3 normal = TerrainMerge::ComputeNormal(flat, x, y);
            CHECK(normal.x == 0.0f && normal.y == 0.0f && normal.z == 1.0f);
        }
    }

    constexpr int32 SlopeStep = 128;
    for (int32 y = 0; y < Size; ++y) {
        for (int32 x = 0; x < Size; ++x) {
            heights[static_cast<usize>(y * Size + x)] = static_cast<uint16>(Mid + SlopeStep * x);
        }
    }

    const TerrainNormalGrid slope = MakeGrid(Size, Size, heights);
    const float inverseRoot2 = 1.0f / math::Sqrt(2.0f);
    for (int32 y = 0; y < Size; ++y) {
        for (int32 x = 0; x < Size; ++x) {
            const Vec3 normal = TerrainMerge::ComputeNormal(slope, x, y);
            CHECK(math::IsNearlyEqual(normal.x, -inverseRoot2, 1.0e-6f));
            CHECK(math::IsNearlyEqual(normal.y, 0.0f, 1.0e-6f));
            CHECK(math::IsNearlyEqual(normal.z, inverseRoot2, 1.0e-6f));
        }
    }

    // byte: (1 − 0.7071) / 2 × 255 + 0.5 = 37.84 → 37, Y는 128.
    uint8 normalX[Size * Size] = {};
    uint8 normalY[Size * Size] = {};
    REQUIRE(TerrainMerge::ComputeNormals(slope, 0, 0, Size, Size, Span<uint8>(normalX),
                                         Span<uint8>(normalY)));
    CHECK(normalX[12] == 37 && normalY[12] == 128);

    // scale Z를 두 배로 하면 기울기도 두 배: (−2, 0, 1) / √5.
    TerrainNormalGrid steep = slope;
    steep.scale = Vec3d(100.0, 100.0, 200.0);
    const Vec3 steepNormal = TerrainMerge::ComputeNormal(steep, 2, 2);
    CHECK(math::IsNearlyEqual(steepNormal.x, -2.0f / math::Sqrt(5.0f), 1.0e-6f));
    CHECK(math::IsNearlyEqual(steepNormal.z, 1.0f / math::Sqrt(5.0f), 1.0e-6f));
}

// 표본 없는 정점은 127·127, 삼각형이 하나도 없는 퇴화 격자(정점 하나)는 (0, 0, 1) → 128·128.
TEST(TerrainTools_NormalMissingSamples) {
    const uint16 single[1] = {Mid};
    TerrainNormalGrid one;
    one.width = 1;
    one.height = 1;
    one.heights = Span<const uint16>(single);
    uint8 x1[1] = {};
    uint8 y1[1] = {};
    REQUIRE(TerrainMerge::ComputeNormals(one, 0, 0, 1, 1, Span<uint8>(x1), Span<uint8>(y1)));
    CHECK(x1[0] == 128 && y1[0] == 128);

    const uint16 heights[9] = {Mid, Mid, Mid, Mid, Mid, Mid, Mid, Mid, Mid};
    const uint8 valid[9] = {1, 1, 1, 1, 0, 1, 1, 1, 1};
    TerrainNormalGrid grid;
    grid.width = 3;
    grid.height = 3;
    grid.heights = Span<const uint16>(heights);
    grid.valid = Span<const uint8>(valid);
    uint8 normalX[9] = {};
    uint8 normalY[9] = {};
    REQUIRE(
        TerrainMerge::ComputeNormals(grid, 0, 0, 3, 3, Span<uint8>(normalX), Span<uint8>(normalY)));
    CHECK(normalX[4] == TerrainHeightCodec::DefaultNormal &&
          normalY[4] == TerrainHeightCodec::DefaultNormal);
    // 모서리 (0, 0)의 삼각형 N4·N5는 둘 다 가운데(1, 1)를 써 빠지고, 남는 것이 없어 (0, 0, 1)이다.
    CHECK(normalX[0] == 128 && normalY[0] == 128);
}

// 무작위 높이·표본 표지 격자에서 모든 정점의 byte가 UE 식 참조 계산과 같다(가장자리 포함).
TEST(TerrainTools_NormalsMatchReference) {
    constexpr int32 Width = 13;
    constexpr int32 Height = 11;
    constexpr int32 Trials = 40;
    constexpr usize Count = Width * Height;
    SystemAllocator allocator;
    NormalTestRandom random;
    Array<uint16> heights(allocator);
    Array<uint8> valid(allocator);
    Array<uint8> normalX(allocator);
    Array<uint8> normalY(allocator);
    REQUIRE(heights.TryResize(Count) && valid.TryResize(Count));
    REQUIRE(normalX.TryResize(Count) && normalY.TryResize(Count));
    const Vec3d scales[] = {Vec3d(100.0, 100.0, 100.0), Vec3d(50.0, 200.0, 37.5),
                            Vec3d(1.0, 1.0, 1000.0)};
    for (int32 trial = 0; trial < Trials; ++trial) {
        // 높이는 32768 둘레 ±4096(가파른 비탈과 완만한 곳이 섞인다), 표본은 열에 하나꼴로 없다.
        for (usize index = 0; index < Count; ++index) {
            heights[index] =
                static_cast<uint16>(Mid - 4096 + static_cast<int32>(random.Next() % 8193));
            valid[index] = (random.Next() % 10) == 0 ? uint8{0} : uint8{1};
        }

        TerrainNormalGrid grid = MakeGrid(Width, Height, heights);
        grid.valid = Span<const uint8>(valid.Data(), valid.Size());
        grid.scale = scales[trial % 3];
        REQUIRE(TerrainMerge::ComputeNormals(grid, 0, 0, Width, Height, normalX.View(),
                                             normalY.View()));
        for (int32 y = 0; y < Height; ++y) {
            for (int32 x = 0; x < Width; ++x) {
                const usize index = static_cast<usize>(y * Width + x);
                uint8 expectedX = TerrainHeightCodec::DefaultNormal;
                uint8 expectedY = TerrainHeightCodec::DefaultNormal;
                if (valid[index] != 0) {
                    const ReferenceNormal normal = ReferenceGenerateNormal(grid, x, y);
                    expectedX = ReferenceUnorm(normal.x);
                    expectedY = ReferenceUnorm(normal.y);
                }

                if (normalX[index] != expectedX || normalY[index] != expectedY) {
                    CHECK(normalX[index] == expectedX);
                    CHECK(normalY[index] == expectedY);
                    return;
                }
            }
        }
    }
}

// 둘레 한 줄을 넣은 격자의 안쪽 사각형만 구해도 전체를 구한 값과 같다(component 하나를 이웃 한 줄과
// 함께 계산하는 경로 — 5.3절 1).
TEST(TerrainTools_NormalsInnerRectangle) {
    constexpr int32 Size = 10;
    constexpr int32 Inner = Size - 2;
    SystemAllocator allocator;
    NormalTestRandom random;
    Array<uint16> heights(allocator);
    REQUIRE(heights.TryResize(Size * Size));
    for (uint16& height : heights) {
        height = static_cast<uint16>(Mid - 2048 + static_cast<int32>(random.Next() % 4097));
    }

    const TerrainNormalGrid grid = MakeGrid(Size, Size, heights);
    uint8 fullX[Size * Size] = {};
    uint8 fullY[Size * Size] = {};
    REQUIRE(TerrainMerge::ComputeNormals(grid, 0, 0, Size, Size, Span<uint8>(fullX),
                                         Span<uint8>(fullY)));
    uint8 innerX[Inner * Inner] = {};
    uint8 innerY[Inner * Inner] = {};
    REQUIRE(TerrainMerge::ComputeNormals(grid, 1, 1, Inner, Inner, Span<uint8>(innerX),
                                         Span<uint8>(innerY)));
    for (int32 y = 0; y < Inner; ++y) {
        for (int32 x = 0; x < Inner; ++x) {
            const usize inner = static_cast<usize>(y * Inner + x);
            const usize full = static_cast<usize>((y + 1) * Size + (x + 1));
            CHECK(innerX[inner] == fullX[full] && innerY[inner] == fullY[full]);
        }
    }
}

TEST(TerrainTools_NormalsRejectInvalidArguments) {
    const uint16 heights[9] = {Mid, Mid, Mid, Mid, Mid, Mid, Mid, Mid, Mid};
    TerrainNormalGrid grid;
    grid.width = 3;
    grid.height = 3;
    grid.heights = Span<const uint16>(heights);
    uint8 normalX[9] = {7, 7, 7, 7, 7, 7, 7, 7, 7};
    uint8 normalY[9] = {7, 7, 7, 7, 7, 7, 7, 7, 7};

    const auto expectRejected = [&](const TerrainNormalGrid& bad, int32 x0, int32 y0, int32 width,
                                    int32 height, usize outputCount) {
        auto result = TerrainMerge::ComputeNormals(bad, x0, y0, width, height,
                                                   Span<uint8>(normalX, outputCount),
                                                   Span<uint8>(normalY, outputCount));
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
        for (usize index = 0; index < 9; ++index) {
            CHECK(normalX[index] == 7 && normalY[index] == 7);
        }
    };

    expectRejected(grid, 0, 0, 3, 3, 8);  // 출력 길이 다름
    expectRejected(grid, 1, 0, 3, 3, 9);  // 사각형이 격자 밖
    expectRejected(grid, -1, 0, 2, 2, 4); // 음수 시작
    expectRejected(grid, 0, 0, 0, 3, 0);  // 빈 사각형

    TerrainNormalGrid shortHeights = grid;
    shortHeights.heights = Span<const uint16>(heights, 8);
    expectRejected(shortHeights, 0, 0, 3, 3, 9);

    const uint8 valid[4] = {1, 1, 1, 1};
    TerrainNormalGrid shortValid = grid;
    shortValid.valid = Span<const uint8>(valid);
    expectRejected(shortValid, 0, 0, 3, 3, 9);

    TerrainNormalGrid zeroScale = grid;
    zeroScale.scale = Vec3d(0.0, 100.0, 100.0);
    expectRejected(zeroScale, 0, 0, 3, 3, 9);

    TerrainNormalGrid infiniteScale = grid;
    infiniteScale.scale = Vec3d(100.0, 100.0, platform::PlatformMath::Infinity<double>());
    expectRejected(infiniteScale, 0, 0, 3, 3, 9);
}

} // namespace rocks::test::terrain_merge_normal_tests_file
