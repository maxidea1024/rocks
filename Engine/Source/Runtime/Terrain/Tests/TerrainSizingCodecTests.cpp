// 지형 크기·높이 부호 시험(Docs/Design/Terrain 12.1절 "크기"·"높이 부호", 10.1절 TN1a).
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSizing.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_sizing_codec_tests_file {

namespace {

constexpr int32 AllowedSubsectionQuads[] = {7, 15, 31, 63, 127, 255};
// UE LOD 수(CeilLogTwo(SubsectionSizeQuads + 1) − 1)를 손으로 적은 값이다.
constexpr int32 ExpectedMaxLods[] = {2, 3, 4, 5, 6, 7};

} // namespace

TEST(Terrain_SizingAllowedSubsectionQuads) {
    for (int32 quads = -1; quads <= 512; ++quads) {
        bool allowed = false;
        for (const int32 value : AllowedSubsectionQuads) {
            allowed = allowed || value == quads;
        }

        CHECK(TerrainSizing::IsValidSubsectionSizeQuads(quads) == allowed);
    }
}

TEST(Terrain_SizingComponentQuads) {
    for (const int32 quads : AllowedSubsectionQuads) {
        CHECK(TerrainSizing::IsValidComponentSizeQuads(quads));
        CHECK(TerrainSizing::IsValidComponentSizeQuads(quads * 2));
        // 짝수인데 절반이 허용 subsection 크기가 아니면 안 된다(7 × 2 + 1 = 15는 허용 크기라 쓰지
        // 않는다).
        CHECK(!TerrainSizing::IsValidComponentSizeQuads(quads * 2 + 2));
    }

    CHECK(!TerrainSizing::IsValidComponentSizeQuads(0));
    CHECK(!TerrainSizing::IsValidComponentSizeQuads(64));
    CHECK(!TerrainSizing::IsValidComponentSizeQuads(510 * 2));
    CHECK(TerrainSizing::IsValidComponentSizeQuads(510));
}

TEST(Terrain_SizingValidate) {
    TerrainSizing sizing;
    REQUIRE(sizing.Validate());

    for (const int32 count : {0, 3, -1}) {
        TerrainSizing bad;
        bad.numSubsections = count;
        CHECK(bad.Validate().Error() == ErrorCode::InvalidArgument);
    }

    for (const int32 count : {0, 257, -5}) {
        TerrainSizing badX;
        badX.componentCountX = count;
        CHECK(badX.Validate().Error() == ErrorCode::InvalidArgument);
        TerrainSizing badY;
        badY.componentCountY = count;
        CHECK(badY.Validate().Error() == ErrorCode::InvalidArgument);
    }

    TerrainSizing badQuads;
    badQuads.subsectionSizeQuads = 64;
    CHECK(badQuads.Validate().Error() == ErrorCode::InvalidArgument);

    TerrainSizing largest;
    largest.subsectionSizeQuads = TerrainSizing::MaxSubsectionSizeQuads;
    largest.numSubsections = TerrainSizing::MaxNumSubsections;
    largest.componentCountX = TerrainSizing::MaxComponentsPerSide;
    largest.componentCountY = 1;
    CHECK(largest.Validate());
    CHECK(largest.ComponentSizeQuads() == 510);
    CHECK(largest.VertexCountX() == 256 * 510 + 1);
}

// 2.8절 크기 계산 예: 63 quad × 1 subsection, 8×8 component → 정점 505×505, 한 변 504 quad.
TEST(Terrain_SizingDefaultExample) {
    const TerrainSizing sizing;
    CHECK(sizing.ComponentSizeQuads() == 63);
    CHECK(sizing.ComponentSizeVerts() == 64);
    CHECK(sizing.SubsectionSizeVerts() == 64);
    CHECK(sizing.QuadCountX() == 504);
    CHECK(sizing.QuadCountY() == 504);
    CHECK(sizing.VertexCountX() == 505);
    CHECK(sizing.VertexCountY() == 505);
    CHECK(sizing.MaxLod() == 5);

    TerrainSizing twoByTwo;
    twoByTwo.subsectionSizeQuads = 7;
    twoByTwo.numSubsections = 2;
    twoByTwo.componentCountX = 3;
    twoByTwo.componentCountY = 2;
    CHECK(twoByTwo.ComponentSizeQuads() == 14);
    CHECK(twoByTwo.SubsectionSizeVerts() == 8);
    CHECK(twoByTwo.VertexCountX() == 43);
    CHECK(twoByTwo.VertexCountY() == 29);
}

TEST(Terrain_SizingMaxLod) {
    for (usize index = 0; index < 6; ++index) {
        TerrainSizing sizing;
        sizing.subsectionSizeQuads = AllowedSubsectionQuads[index];
        CHECK(sizing.MaxLod() == ExpectedMaxLods[index]);
    }
}

// UE GetLocalHeight·GetTexHeight: (h − 32768) / 128, 반올림은 floor(x + 0.5), 끝 값에서 자른다.
TEST(Terrain_HeightCodecRoundTrip) {
    CHECK(TerrainHeightCodec::ToLocalHeight(32768) == 0.0f);
    CHECK(TerrainHeightCodec::ToLocalHeight(0) == -256.0f);
    CHECK(TerrainHeightCodec::ToLocalHeight(65535) == 32767.0f / 128.0f);
    CHECK(TerrainHeightCodec::FromLocalHeight(0.0f) == 32768);
    CHECK(TerrainHeightCodec::FromLocalHeight(12.5f) == 34368);
    CHECK(TerrainHeightCodec::FromLocalHeight(-256.0f) == 0);
    CHECK(TerrainHeightCodec::FromLocalHeight(-1000.0f) == 0);
    CHECK(TerrainHeightCodec::FromLocalHeight(1000.0f) == 65535);
    CHECK(TerrainHeightCodec::FromLocalHeight(platform::PlatformMath::Infinity<float>()) == 65535);
    CHECK(TerrainHeightCodec::FromLocalHeight(-platform::PlatformMath::Infinity<float>()) == 0);

    // 반 칸은 위로 올린다(floor(x + 0.5)): 0.5 / 128 cm는 32768.5 → 32769, 그보다 조금 작으면
    // 32768.
    CHECK(TerrainHeightCodec::FromLocalHeight(0.5f / 128.0f) == 32769);
    CHECK(TerrainHeightCodec::FromLocalHeight(0.49f / 128.0f) == 32768);
    // 음수 반 칸도 위(0쪽)로 간다: −0.5 / 128 cm는 32767.5 → 32768.
    CHECK(TerrainHeightCodec::FromLocalHeight(-0.5f / 128.0f) == 32768);

    for (uint32 value = 0; value <= 65535; ++value) {
        const uint16 height = static_cast<uint16>(value);
        if (TerrainHeightCodec::FromLocalHeight(TerrainHeightCodec::ToLocalHeight(height)) !=
            height) {
            CHECK(false);
            break;
        }
    }
}

// UE PackNormal·UnpackNormal·GetDefaultPackedHeightColor.
TEST(Terrain_HeightCodecNormals) {
    const TerrainPackedNormal up = TerrainHeightCodec::PackNormal(Vec3d(0.0, 0.0, 1.0));
    CHECK(up.x == TerrainHeightCodec::DefaultNormal);
    CHECK(up.y == TerrainHeightCodec::DefaultNormal);

    // 길이가 0에 가까우면 0 벡터 → 127.
    const TerrainPackedNormal zero = TerrainHeightCodec::PackNormal(Vec3d(1.0e-5, 0.0, 0.0));
    CHECK(zero.x == 127 && zero.y == 127);

    // 정규화 뒤 부호화한다: (2, 0, 0) → (1, 0, 0) → 255, 127.
    const TerrainPackedNormal plusX = TerrainHeightCodec::PackNormal(Vec3d(2.0, 0.0, 0.0));
    CHECK(plusX.x == 255 && plusX.y == 127);
    const TerrainPackedNormal minusY = TerrainHeightCodec::PackNormal(Vec3d(0.0, -3.0, 0.0));
    CHECK(minusY.x == 127 && minusY.y == 0);

    // 45도 기울기: x = 1/√2 → 0.7071 × 127.5 + 127.5 = 217.65 → 217(자름).
    const TerrainPackedNormal slope = TerrainHeightCodec::PackNormal(Vec3d(1.0, 0.0, 1.0));
    CHECK(slope.x == 217 && slope.y == 127);

    const Vec3 unpackedUp = TerrainHeightCodec::UnpackNormal(up);
    CHECK(math::IsNearlyEqual(unpackedUp.x, -1.0f / 255.0f, 1.0e-6f));
    CHECK(math::IsNearlyEqual(unpackedUp.z, 1.0f, 1.0e-4f));

    const Vec3 unpackedX = TerrainHeightCodec::UnpackNormal(TerrainPackedNormal{255, 127});
    CHECK(unpackedX.x == 1.0f);
    CHECK(unpackedX.z == 0.0f);
}

} // namespace rocks::test::terrain_sizing_codec_tests_file
