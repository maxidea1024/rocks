// edit layer 객체 → TN1e 입력 상태 변환 시험(Docs/Design/Terrain 12.1절 "에셋·설정", 5.2절 TN2a
// 세부 MakeTerrainEditLayerState).
#include <Core/Memory/SystemAllocator.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/EditLayers/TerrainStandardLayer.h>
#include <TerrainTools/Edit/TerrainEditLayerState.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_edit_layer_state_tests_file {

namespace {

// 시험 layer guid다.
constexpr Guid StandardGuid{0x11, 0x22};
constexpr Guid SplineGuid{0x33, 0x44};
constexpr Guid RejectedGuid{0x55, 0x66};
constexpr Guid UntouchedGuid{0x77, 0x88};

} // namespace

// 표준 layer: guid·높이 alpha·보임·잠금·도구 편집·Additive를 그대로 옮긴다.
TEST(Terrain_EditLayerStateFromStandardLayer) {
    SystemAllocator allocator;
    TerrainStandardLayer layer(allocator);
    layer.guid = StandardGuid;
    layer.heightAlpha = -0.25f;
    layer.visible = false;
    layer.locked = true;
    TerrainEditLayerState state;
    REQUIRE(MakeTerrainEditLayerState(layer, state));
    CHECK(state.layerGuid == StandardGuid);
    CHECK(state.heightBlendMode == TerrainHeightBlendMode::Additive);
    CHECK(state.heightAlpha == -0.25f);
    CHECK(!state.visible && state.locked);
    CHECK(state.supportsEditingTools);
}

// spline layer: alpha 필드와 상관없이 높이 alpha 1, LegacyAlphaBlend, 도구 편집 거짓.
TEST(Terrain_EditLayerStateFromSplineLayer) {
    SystemAllocator allocator;
    TerrainSplineLayer layer(allocator);
    layer.guid = SplineGuid;
    layer.heightAlpha = 0.5f;
    TerrainEditLayerState state;
    REQUIRE(MakeTerrainEditLayerState(layer, state));
    CHECK(state.layerGuid == SplineGuid);
    CHECK(state.heightBlendMode == TerrainHeightBlendMode::LegacyAlphaBlend);
    CHECK(state.heightAlpha == 1.0f);
    CHECK(state.visible && !state.locked);
    CHECK(!state.supportsEditingTools);
}

// 범위 밖 값이면 InvalidArgument이고 out을 바꾸지 않는다.
TEST(Terrain_EditLayerStateRejectsInvalidLayer) {
    SystemAllocator allocator;
    TerrainStandardLayer layer(allocator);
    layer.guid = RejectedGuid;
    layer.weightAlpha = 2.0f;
    TerrainEditLayerState state;
    state.layerGuid = UntouchedGuid;
    auto made = MakeTerrainEditLayerState(layer, state);
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    CHECK(state.layerGuid == UntouchedGuid);
}

} // namespace rocks::test::terrain_edit_layer_state_tests_file
