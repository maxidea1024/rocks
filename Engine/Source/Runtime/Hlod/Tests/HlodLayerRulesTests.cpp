#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodLayerRules.h>
#include <TestSupport/Test.h>

// HLOD 층 에셋의 기본값과 규칙 시험이다(Docs/Design/Hlod 8.2절 "데이터"). 규칙마다 바른 경계 값과
// 잘못된 값을 본다.
using namespace rocks;
namespace hlod_layer_rules_tests_file {

namespace {

using Problem = HlodLayerProblem;
using Materials = HlodLayerMaterials;

AssetId Id(uint64 number) noexcept {
    return AssetId{Guid{0x0a10, number}};
}

// 새 층에 change를 준 뒤의 잘못이다.
template <class Change>
Problem After(Change change) noexcept {
    SystemAllocator allocator;
    HlodLayerAsset layer(allocator);
    change(layer);
    return CheckHlodLayer(layer);
}

template <usize Count>
Problem Chain(const HlodLayerLink (&links)[Count]) noexcept {
    return CheckHlodLayerChain(Span<const HlodLayerLink>(links, Count));
}

} // namespace

TEST(HlodLayer_DefaultsAreValid) {
    SystemAllocator allocator;
    HlodLayerAsset layer(allocator);
    CHECK(layer.kind == HlodLayerKind::Instances);
    CHECK(layer.parentLayer.IsNull());
    CHECK(layer.castShadow);
    CHECK(layer.customBuilder.IsNone());
    CHECK(layer.instances.lod == HlodInstanceLod::Lowest);
    CHECK(layer.instances.allowPolyte);
    CHECK(!layer.merge.bakeMaterials);
    CHECK(layer.merge.polyte == HlodPolyteMode::Auto);
    CHECK(layer.simplify.removeHidden);
    CHECK(!layer.simplify.lockBorders);
    CHECK(layer.wrap.maxVoxels == 1024);
    CHECK(layer.material.bakeNormal && layer.material.bakeSurface && layer.material.bakeEmissive);
    CHECK(CheckHlodLayer(layer) == Problem::None);
}

TEST(HlodLayer_ValuesOutsideTheirRangeAreRejected) {
    const float infinity = NumericLimits<float>::Max() * 2.0f;
    const float notANumber = infinity - infinity;

    CHECK(After([](HlodLayerAsset& layer) { layer.instances.filterValue = -1.0f; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([&](HlodLayerAsset& layer) { layer.instances.filterValue = infinity; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.merge.specificLod = -1; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.merge.pixelError = 0.0f; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([&](HlodLayerAsset& layer) { layer.simplify.pixelError = notANumber; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.simplify.maxTriangles = -1; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.wrap.maxVoxels = 16; }) == Problem::None);
    CHECK(After([](HlodLayerAsset& layer) { layer.wrap.maxVoxels = 15; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.wrap.maxVoxels = 2049; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.wrap.windingThreshold = 1.0f; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([&](HlodLayerAsset& layer) { layer.wrap.tinyPartRatio = notANumber; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.material.fixedSize = 8193; }) ==
          Problem::ValueOutOfRange);
    CHECK(After([](HlodLayerAsset& layer) { layer.material.samples = 0; }) ==
          Problem::ValueOutOfRange);
}

TEST(HlodLayer_TextureSizeRangeMustNotBeReversed) {
    CHECK(After([](HlodLayerAsset& layer) {
              layer.material.minSize = 512;
              layer.material.maxSize = 512;
          }) == Problem::None);
    CHECK(After([](HlodLayerAsset& layer) {
              layer.material.minSize = 512;
              layer.material.maxSize = 256;
          }) == Problem::ValueOutOfRange);
}

TEST(HlodLayer_LockedBordersCannotHaveATriangleLimit) {
    CHECK(After([](HlodLayerAsset& layer) { layer.simplify.lockBorders = true; }) == Problem::None);
    CHECK(After([](HlodLayerAsset& layer) {
              layer.simplify.lockBorders = true;
              layer.simplify.maxTriangles = 1000;
          }) == Problem::LockedBordersWithTriangleLimit);
}

TEST(HlodLayer_CustomKindNeedsABuilderName) {
    CHECK(After([](HlodLayerAsset& layer) { layer.kind = HlodLayerKind::Custom; }) ==
          Problem::MissingCustomBuilder);
}

TEST(HlodLayer_MaterialReplacementsMustBeFilledAndUnique) {
    SystemAllocator allocator;
    HlodLayerAsset layer(allocator);
    Array<HlodMaterialReplacement>& list = layer.material.replacements;
    REQUIRE(list.TryEmplaceBack(allocator).IsOk());
    CHECK(CheckHlodLayer(layer) == Problem::EmptyReplacement);
    REQUIRE(list[0].source.TryAssign(Id(1), "").IsOk());
    CHECK(CheckHlodLayer(layer) == Problem::EmptyReplacement);
    REQUIRE(list[0].replacement.TryAssign(Id(2), "").IsOk());
    CHECK(CheckHlodLayer(layer) == Problem::None);

    REQUIRE(list.TryEmplaceBack(allocator).IsOk());
    REQUIRE(list[1].source.TryAssign(Id(1), "").IsOk());
    REQUIRE(list[1].replacement.TryAssign(Id(3), "").IsOk());
    CHECK(CheckHlodLayer(layer) == Problem::RepeatedReplacement);
    REQUIRE(list[1].source.TryAssign(Id(4), "").IsOk());
    CHECK(CheckHlodLayer(layer) == Problem::None);
}

TEST(HlodLayer_MaterialsFollowTheKind) {
    SystemAllocator allocator;
    HlodLayerAsset layer(allocator);
    CHECK(HlodLayerMaterialsOf(layer) == Materials::Source);
    layer.kind = HlodLayerKind::Merge;
    CHECK(HlodLayerMaterialsOf(layer) == Materials::Source);
    layer.merge.bakeMaterials = true;
    CHECK(HlodLayerMaterialsOf(layer) == Materials::Baked);
    layer.kind = HlodLayerKind::Simplify;
    CHECK(HlodLayerMaterialsOf(layer) == Materials::Baked);
    layer.kind = HlodLayerKind::Wrap;
    CHECK(HlodLayerMaterialsOf(layer) == Materials::Baked);
    layer.kind = HlodLayerKind::Custom;
    CHECK(HlodLayerMaterialsOf(layer) == Materials::Unknown);
}

TEST(HlodLayer_ParentCyclesAreFound) {
    CHECK(Chain({{Id(1), Materials::Source}}) == Problem::None);
    CHECK(Chain({{Id(1), Materials::Source}, {Id(1), Materials::Source}}) == Problem::ParentCycle);
    // 층 자신이 아니라 부모끼리 도는 사슬이다.
    CHECK(Chain({{Id(1), Materials::Source},
                 {Id(2), Materials::Source},
                 {Id(3), Materials::Source},
                 {Id(2), Materials::Source}}) == Problem::ParentCycle);
}

TEST(HlodLayer_StagesAreLimited) {
    HlodLayerLink links[MaxHlodStages + 1];
    for (usize index = 0; index < MaxHlodStages + 1; ++index) {
        links[index].layer = Id(index + 1);
    }

    CHECK(CheckHlodLayerChain(Span<const HlodLayerLink>(links, MaxHlodStages)) == Problem::None);
    CHECK(CheckHlodLayerChain(Span<const HlodLayerLink>(links, MaxHlodStages + 1)) ==
          Problem::TooManyStages);
}

TEST(HlodLayer_BakedMaterialsNeedABakingParent) {
    CHECK(Chain({{Id(1), Materials::Source}, {Id(2), Materials::Baked}}) == Problem::None);
    CHECK(Chain({{Id(1), Materials::Baked}, {Id(2), Materials::Baked}}) == Problem::None);
    CHECK(Chain({{Id(1), Materials::Baked}, {Id(2), Materials::Unknown}}) == Problem::None);
    CHECK(Chain({{Id(1), Materials::Baked}, {Id(2), Materials::Source}}) ==
          Problem::ParentKeepsSourceMaterials);
}

TEST(HlodLayer_EveryProblemHasAText) {
    CHECK(HlodLayerProblemText(Problem::None).IsEmpty());
    for (uint8 value = 1; value <= static_cast<uint8>(Problem::ParentKeepsSourceMaterials);
         ++value) {
        CHECK(!HlodLayerProblemText(static_cast<Problem>(value)).IsEmpty());
    }
}

} // namespace hlod_layer_rules_tests_file
