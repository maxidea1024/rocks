// 복사본과 높이 파일의 그림 사이의 변환 시험이다(Docs/Design/Terrain 8.9.8절 "상자의 파일" — 에디터
// 데이터 빌드): 모든 값의 왕복, 복사되지 않은 샘플, 상한과 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionHeights.h>
#include <TestSupport/Test.h>

namespace rocks::test::region_heights_tests_file {

namespace {

constexpr int32 RegionHeightsSide = 256;
constexpr Vec3d RegionHeightsBox(600.0, 400.0, 200.0);

} // namespace

TEST(TerrainRegionHeights_RoundTripsEveryValue) {
    TerrainHeightImage image;
    image.size = {.width = RegionHeightsSide, .height = RegionHeightsSide};
    REQUIRE(image.heights.TryResize(image.size.Count()));
    for (usize index = 0; index < image.heights.Size(); ++index) {
        image.heights[index] = static_cast<uint16>(index);
    }

    const auto clip = MakeTerrainRegionClip(image, RegionHeightsBox);
    REQUIRE(clip && clip.Value());
    CHECK(clip.Value()->IsValid() && !(clip.Value()->id == Guid{}));
    CHECK(clip.Value()->samples == IntVec2(RegionHeightsSide, RegionHeightsSide));
    CHECK(clip.Value()->size == RegionHeightsBox);
    CHECK(clip.Value()->ratios.IsEmpty() && clip.Value()->layers.IsEmpty());
    CHECK(clip.Value()->heights[0] == 0.0f);
    CHECK(clip.Value()->heights[image.heights.Size() - 1] == 1.0f);

    TerrainHeightImage written;
    REQUIRE(ReadTerrainRegionHeights(*clip.Value(), written));
    REQUIRE(written.size == image.size && written.heights.Size() == image.heights.Size());
    usize wrong = 0;
    for (usize index = 0; index < image.heights.Size(); ++index) {
        wrong += written.heights[index] == image.heights[index] ? 0u : 1u;
    }

    CHECK(wrong == 0);

    // 만들 때마다 다른 복사본이다.
    const auto again = MakeTerrainRegionClip(image, RegionHeightsBox);
    REQUIRE(again);
    CHECK(!(again.Value()->id == clip.Value()->id));
}

// 가로와 세로가 다르고, 복사되지 않은 샘플은 0이다.
TEST(TerrainRegionHeights_SkipsUncopied) {
    TerrainRegionClip clip;
    clip.id = Guid{1, 2};
    clip.samples = IntVec2(3, 1);
    clip.size = RegionHeightsBox;
    for (const float height : {1.0f, 0.5f, 0.25f}) {
        REQUIRE(clip.heights.TryPushBack(height));
    }

    for (const float ratio : {0.0f, 0.1f, 1.0f}) {
        REQUIRE(clip.ratios.TryPushBack(ratio));
    }

    TerrainHeightImage image;
    REQUIRE(ReadTerrainRegionHeights(clip, image));
    REQUIRE((image.size == TerrainFileSize{.width = 3, .height = 1}));
    CHECK(image.heights[0] == 0);
    CHECK(image.heights[1] == 32768);
    CHECK(image.heights[2] == 16384);
}

TEST(TerrainRegionHeights_Refuses) {
    TerrainHeightImage image;
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox).Error() == ErrorCode::InvalidArgument);
    image.size = {.width = 2, .height = 1};
    REQUIRE(image.heights.TryResize(1));
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox).Error() == ErrorCode::InvalidArgument);
    REQUIRE(image.heights.TryResize(2));
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox));
    for (const Vec3d& size : {Vec3d(0.0, 1.0, 1.0), Vec3d(1.0, -1.0, 1.0),
                              Vec3d(1.0, 1.0, platform::PlatformMath::Infinity<double>())}) {
        CHECK(MakeTerrainRegionClip(image, size).Error() == ErrorCode::InvalidArgument);
    }

    // 상한보다 한 줄 많다.
    constexpr int32 Side = TerrainFileSize::MaxSide;
    constexpr int32 Rows = static_cast<int32>(TerrainRegionClip::MaxSamples / Side) + 1;
    image.size = {.width = Side, .height = Rows};
    REQUIRE(image.heights.TryResize(image.size.Count()));
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox).Error() == ErrorCode::CapacityExceeded);

    TerrainHeightImage out;
    REQUIRE(out.heights.TryResize(1));
    CHECK(ReadTerrainRegionHeights(TerrainRegionClip{}, out).Error() == ErrorCode::InvalidArgument);
    CHECK(out.heights.IsEmpty());
}

} // namespace rocks::test::region_heights_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
