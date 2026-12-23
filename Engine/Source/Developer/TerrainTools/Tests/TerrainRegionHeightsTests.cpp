// 복사본과 높이, weight 파일의 그림 사이의 변환 시험이다(Docs/Design/Terrain 8.9.8절 "상자의 파일",
// 8.10.6절 — 에디터 데이터 빌드): 모든 값의 왕복, 복사되지 않은 샘플, 상한과 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionHeights.h>
#include <TerrainTools/Region/TerrainRegionLayerImage.h>
#include <TestSupport/Test.h>

namespace rocks::test::region_heights_tests_file {

namespace {

constexpr int32 RegionHeightsSide = 256;
constexpr Vec3d RegionHeightsBox(600.0, 400.0, 200.0);
constexpr AssetId RegionHeightsGrass{Guid{0x7265676c61796572ull, 1}};
constexpr AssetId RegionHeightsRock{Guid{0x7265676c61796572ull, 2}};
constexpr AssetId RegionHeightsOther{Guid{0x7265676c61796572ull, 3}};

// 값이 first부터 하나씩 커지는 그림이다.
template <class TSample>
TerrainSampleImage<TSample> RegionHeightsImage(int32 width, int32 height, uint32 first) noexcept {
    TerrainSampleImage<TSample> image;
    image.size = {.width = width, .height = height};
    CHECK(image.values.TryResize(image.size.Count()));
    for (usize index = 0; index < image.values.Size(); ++index) {
        image.values[index] = static_cast<TSample>(first + index);
    }

    return image;
}

} // namespace

TEST(TerrainRegionHeights_RoundTripsEveryValue) {
    TerrainHeightImage image;
    image.size = {.width = RegionHeightsSide, .height = RegionHeightsSide};
    REQUIRE(image.values.TryResize(image.size.Count()));
    for (usize index = 0; index < image.values.Size(); ++index) {
        image.values[index] = static_cast<uint16>(index);
    }

    const auto clip = MakeTerrainRegionClip(image, RegionHeightsBox);
    REQUIRE(clip && clip.Value());
    CHECK(clip.Value()->IsValid() && !(clip.Value()->id == Guid{}));
    CHECK(clip.Value()->samples == IntVec2(RegionHeightsSide, RegionHeightsSide));
    CHECK(clip.Value()->size == RegionHeightsBox);
    CHECK(clip.Value()->ratios.IsEmpty() && clip.Value()->layers.IsEmpty());
    CHECK(clip.Value()->heights[0] == 0.0f);
    CHECK(clip.Value()->heights[image.values.Size() - 1] == 1.0f);

    TerrainHeightImage written;
    REQUIRE(ReadTerrainRegionHeights(*clip.Value(), written));
    REQUIRE(written.size == image.size && written.values.Size() == image.values.Size());
    usize wrong = 0;
    for (usize index = 0; index < image.values.Size(); ++index) {
        wrong += written.values[index] == image.values[index] ? 0u : 1u;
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
    CHECK(image.values[0] == 0);
    CHECK(image.values[1] == 32768);
    CHECK(image.values[2] == 16384);
}

TEST(TerrainRegionHeights_Refuses) {
    TerrainHeightImage image;
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox).Error() == ErrorCode::InvalidArgument);
    image.size = {.width = 2, .height = 1};
    REQUIRE(image.values.TryResize(1));
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox).Error() == ErrorCode::InvalidArgument);
    REQUIRE(image.values.TryResize(2));
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox));
    for (const Vec3d& size : {Vec3d(0.0, 1.0, 1.0), Vec3d(1.0, -1.0, 1.0),
                              Vec3d(1.0, 1.0, platform::PlatformMath::Infinity<double>())}) {
        CHECK(MakeTerrainRegionClip(image, size).Error() == ErrorCode::InvalidArgument);
    }

    // 상한보다 한 줄 많다.
    constexpr int32 Side = TerrainFileSize::MaxSide;
    constexpr int32 Rows = static_cast<int32>(TerrainRegionClip::MaxSamples / Side) + 1;
    image.size = {.width = Side, .height = Rows};
    REQUIRE(image.values.TryResize(image.size.Count()));
    CHECK(MakeTerrainRegionClip(image, RegionHeightsBox).Error() == ErrorCode::CapacityExceeded);

    TerrainHeightImage out;
    REQUIRE(out.values.TryResize(1));
    CHECK(ReadTerrainRegionHeights(TerrainRegionClip{}, out).Error() == ErrorCode::InvalidArgument);
    CHECK(out.values.IsEmpty());
}

// layer마다 값이 그대로 들고 다시 나온다. 모두 0이면 값 배열이 비지만 복사본의 layer다.
TEST(TerrainRegionHeights_KeepsLayers) {
    const TerrainHeightImage heights =
        RegionHeightsImage<uint16>(RegionHeightsSide, RegionHeightsSide, 0);
    const TerrainWeightImage grass =
        RegionHeightsImage<uint8>(RegionHeightsSide, RegionHeightsSide, 1);
    TerrainWeightImage none;
    none.size = heights.size;
    REQUIRE(none.values.TryResize(none.size.Count()));
    const TerrainRegionLayerImage layers[] = {{.layerInfo = RegionHeightsGrass, .image = &grass},
                                              {.layerInfo = RegionHeightsRock, .image = &none}};
    const auto clip = MakeTerrainRegionClip(heights, RegionHeightsBox,
                                            Span<const TerrainRegionLayerImage>(layers));
    REQUIRE(clip && clip.Value()->IsValid() && clip.Value()->layers.Size() == 2);
    CHECK(clip.Value()->layers[0].layerInfo == RegionHeightsGrass);
    CHECK(clip.Value()->layers[1].layerInfo == RegionHeightsRock);
    CHECK(clip.Value()->layers[1].weights.IsEmpty());

    TerrainWeightImage written;
    REQUIRE(ReadTerrainRegionWeights(*clip.Value(), RegionHeightsGrass, written));
    REQUIRE(written.size == grass.size && written.values.Size() == grass.values.Size());
    usize wrong = 0;
    for (usize index = 0; index < grass.values.Size(); ++index) {
        wrong += written.values[index] == grass.values[index] ? 0u : 1u;
    }

    REQUIRE(ReadTerrainRegionWeights(*clip.Value(), RegionHeightsRock, written));
    REQUIRE(written.IsValid());
    for (const uint8 value : written.values) {
        wrong += value == 0 ? 0u : 1u;
    }

    CHECK(wrong == 0);
    CHECK(ReadTerrainRegionWeights(*clip.Value(), RegionHeightsOther, written).Error() ==
          ErrorCode::NotFound);
    CHECK(written.values.IsEmpty());
    CHECK(ReadTerrainRegionWeights(TerrainRegionClip{}, RegionHeightsGrass, written).Error() ==
          ErrorCode::InvalidArgument);
}

// 복사되지 않은 샘플의 weight는 0이고, 일부만 복사된 샘플은 값 그대로다.
TEST(TerrainRegionHeights_SkipsUncopiedWeights) {
    TerrainRegionClip clip;
    clip.id = Guid{1, 2};
    clip.samples = IntVec2(3, 1);
    clip.size = RegionHeightsBox;
    TerrainRegionClipLayer layer;
    layer.layerInfo = RegionHeightsGrass;
    for (const float ratio : {0.0f, 0.1f, 1.0f}) {
        REQUIRE(clip.heights.TryPushBack(0.5f) && clip.ratios.TryPushBack(ratio));
        REQUIRE(layer.weights.TryPushBack(uint8{90}));
    }

    REQUIRE(clip.layers.TryPushBack(Move(layer)));
    TerrainWeightImage image;
    REQUIRE(ReadTerrainRegionWeights(clip, RegionHeightsGrass, image));
    REQUIRE((image.size == TerrainFileSize{.width = 3, .height = 1}));
    CHECK(image.values[0] == 0 && image.values[1] == 90 && image.values[2] == 90);
}

TEST(TerrainRegionHeights_RefusesLayers) {
    const TerrainHeightImage heights = RegionHeightsImage<uint16>(2, 2, 0);
    const TerrainWeightImage grass = RegionHeightsImage<uint8>(2, 2, 1);
    const TerrainWeightImage other = RegionHeightsImage<uint8>(4, 1, 1);
    const auto make = [&heights](Span<const TerrainRegionLayerImage> layers) noexcept {
        const auto made = MakeTerrainRegionClip(heights, RegionHeightsBox, layers);
        return made ? ErrorCode::None : made.Error();
    };
    const TerrainRegionLayerImage twice[] = {{.layerInfo = RegionHeightsGrass, .image = &grass},
                                             {.layerInfo = RegionHeightsGrass, .image = &grass}};
    const TerrainRegionLayerImage nameless[] = {{.layerInfo = {}, .image = &grass}};
    const TerrainRegionLayerImage missing[] = {{.layerInfo = RegionHeightsGrass}};
    const TerrainRegionLayerImage sized[] = {{.layerInfo = RegionHeightsGrass, .image = &other}};
    CHECK(make(Span<const TerrainRegionLayerImage>(twice, 1)) == ErrorCode::None);
    CHECK(make(Span<const TerrainRegionLayerImage>(twice)) == ErrorCode::InvalidArgument);
    CHECK(make(Span<const TerrainRegionLayerImage>(nameless)) == ErrorCode::InvalidArgument);
    CHECK(make(Span<const TerrainRegionLayerImage>(missing)) == ErrorCode::InvalidArgument);
    CHECK(make(Span<const TerrainRegionLayerImage>(sized)) == ErrorCode::InvalidArgument);

    Array<TerrainRegionLayerImage> many(TerrainAllocator());
    for (usize index = 0; index <= TerrainRegionClip::MaxLayers; ++index) {
        REQUIRE(many.TryPushBack(
            {.layerInfo = AssetId{Guid{0x7265676c61796573ull, index + 1}}, .image = &grass}));
    }

    CHECK(make(many.View()) == ErrorCode::CapacityExceeded);
}

} // namespace rocks::test::region_heights_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
