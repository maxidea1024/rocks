// edit layer 객체 → TN1e 입력 상태 변환 시험(Docs/Design/Terrain 12.1절 "에셋·설정", 5.2절 TN2a
// 세부 MakeTerrainEditLayerState — 에디터 데이터 빌드만).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/SystemAllocator.h>
#include <Terrain/EditLayers/TerrainPatchLayer.h>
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
    CHECK(state.supportsEditingTools && state.storesData);
}

// 패치 layer: AlphaBlend, 높이 alpha는 필드의 값, 도구 편집 거짓, 데이터를 저장하지 않는다.
TEST(Terrain_EditLayerStateFromPatchLayer) {
    SystemAllocator allocator;
    TerrainPatchLayer layer(allocator);
    layer.guid = StandardGuid;
    layer.heightAlpha = 0.5f;
    TerrainEditLayerState state;
    REQUIRE(MakeTerrainEditLayerState(layer, state));
    CHECK(state.layerGuid == StandardGuid);
    CHECK(state.heightBlendMode == TerrainHeightBlendMode::AlphaBlend);
    CHECK(state.heightAlpha == 0.5f);
    CHECK(state.visible && !state.locked);
    CHECK(!state.supportsEditingTools && !state.storesData);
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
    CHECK(!state.supportsEditingTools && state.storesData);
}

// out이 시험 전 마커 값 그대로인지다(모든 칸).
bool StateUntouched(const TerrainEditLayerState& state) noexcept {
    return state.layerGuid == UntouchedGuid &&
           state.heightBlendMode == TerrainHeightBlendMode::AlphaBlend &&
           state.heightAlpha == 0.125f && !state.visible && state.locked &&
           !state.supportsEditingTools && !state.storesData;
}

// 실패 전후를 가릴 마커 값으로 채운 out이다.
TerrainEditLayerState MarkedState() noexcept {
    TerrainEditLayerState state;
    state.layerGuid = UntouchedGuid;
    state.heightBlendMode = TerrainHeightBlendMode::AlphaBlend;
    state.heightAlpha = 0.125f;
    state.visible = false;
    state.locked = true;
    state.supportsEditingTools = false;
    state.storesData = false;
    return state;
}

// 범위 밖 값이면 InvalidArgument이고 out의 어느 칸도 바꾸지 않는다.
TEST(Terrain_EditLayerStateRejectsInvalidLayer) {
    SystemAllocator allocator;
    TerrainStandardLayer layer(allocator);
    layer.guid = RejectedGuid;
    layer.weightAlpha = 2.0f;
    TerrainEditLayerState state = MarkedState();
    auto made = MakeTerrainEditLayerState(layer, state);
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    CHECK(StateUntouched(state));
}

// guid가 없는 layer(만드는 조작 전)는 InvalidArgument이고 out을 바꾸지 않는다.
TEST(Terrain_EditLayerStateRejectsLayerWithoutGuid) {
    SystemAllocator allocator;
    TerrainStandardLayer layer(allocator);
    TerrainEditLayerState state = MarkedState();
    auto made = MakeTerrainEditLayerState(layer, state);
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    CHECK(StateUntouched(state));
}

} // namespace rocks::test::terrain_edit_layer_state_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
