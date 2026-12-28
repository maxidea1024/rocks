// 새 스크립트 brush의 처음 설정 시험이다(Docs/Design/Terrain 18.9절 — 에디터 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TestSupport/Test.h>

#include "TerrainScriptBrushTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::script_brush_placement_tests_file {

namespace {

template <usize Count>
usize ScriptBrushPlace(ScriptBrushScene& brushes, const ObjectHandle (&created)[Count],
                       const TerrainScriptBrushPlace& place = {}) noexcept {
    auto placed = TerrainScriptBrushPlacement::PlaceCreated(brushes.GetWorld(), created, place);
    CHECK(placed);
    return placed ? placed.Value() : 0;
}

} // namespace

// 처음 놓인 brush는 OnPlaced를 한 번 받고, 준 layer에 만든 순서로 붙는다. 다른 객체는 건너뛴다.
TEST(TerrainTools_ScriptBrushPlacesNew) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    const ObjectHandle owner = brushes.scene.owner;
    const Guid upper = OpsLayerGuid(OpsUpper);
    const ObjectHandle first = brushes.Add();
    const ObjectHandle second = brushes.Add();
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK((ScriptBrushPlace(brushes, {second, owner, first}, {.terrain = owner, .layer = upper}) ==
           2));
    CHECK((brushes.Lists(upper, {second, first})));
    brushes.Change(first, [](TestTerrainBrush& value) noexcept {
        CHECK(value.placed == 1);
        CHECK(value.IsPlaced());
    });

    // 다시 부르면 놓인 것이라 OnPlaced는 부르지 않는다.
    CHECK((ScriptBrushPlace(brushes, {second}) == 1));
    CHECK((brushes.Lists(upper, {first, second})));
    brushes.Change(second, [](TestTerrainBrush& value) noexcept { CHECK(value.placed == 1); });
    CHECK(brushes.scene.logs.ToolErrors() == 0 && brushes.scene.logs.ToolWarnings() == 0);
}

// 스크립트의 실패, 바꾸는 것이 없는 brush, 붙일 수 없는 곳은 알리고 나머지를 한다.
TEST(TerrainTools_ScriptBrushPlacementWarns) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    const ObjectHandle owner = brushes.scene.owner;
    const ObjectHandle failing = brushes.Add();
    brushes.Change(failing, [](TestTerrainBrush& value) noexcept {
        value.placedError = ErrorCode::DependencyFailed;
    });
    CHECK((ScriptBrushPlace(brushes, {failing}) == 1));
    CHECK(brushes.scene.logs.ToolWarnings() == 1);
    CHECK(brushes.Problem(failing) == TerrainScriptBrushProblem::None);

    const ObjectHandle idle = brushes.Add();
    brushes.Change(idle, [](TestTerrainBrush& value) noexcept { value.affectsHeight = false; });
    CHECK((ScriptBrushPlace(brushes, {idle}) == 1));
    CHECK(brushes.scene.logs.ToolWarnings() == 2);
    brushes.Change(idle, [](TestTerrainBrush& value) noexcept {
        CHECK(!value.AffectsAnything() && value.IsPlaced());
    });

    // 고른 layer가 받지 않으면 다른 layer로 가지 않는다.
    const ObjectHandle refused = brushes.Add();
    CHECK((ScriptBrushPlace(brushes, {refused},
                            {.terrain = owner, .layer = OpsLayerGuid(OpsSplines)}) == 1));
    CHECK(brushes.scene.logs.ToolWarnings() == 3);
    CHECK(brushes.LayerOf(refused) == Guid{});
    brushes.Change(refused, [](TestTerrainBrush& value) noexcept { CHECK(value.IsPlaced()); });

    auto level = brushes.GetWorld().CreateLevel("BrushLevel");
    REQUIRE(level);
    const ObjectHandle away = brushes.Add(Vec3d::Zero(), level.Value());
    CHECK((ScriptBrushPlace(brushes, {away}) == 1));
    CHECK(brushes.scene.logs.ToolWarnings() == 4);
    CHECK(brushes.scene.logs.ToolErrors() == 0);
}

// 복사본은 원본의 layer 맨 뒤에 원래 순서로 선다. 준 곳은 쓰지 않는다. 뗀 brush의 복사본은 떼인
// 채고, 지형이 없는 곳에 붙여 넣은 것은 처음 놓인 것처럼 고른다.
TEST(TerrainTools_ScriptBrushPlacesCopies) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    const ObjectHandle owner = brushes.scene.owner;
    const Guid upper = OpsLayerGuid(OpsUpper);
    const auto mark = [&](ObjectHandle brush) noexcept {
        brushes.Change(brush, [](TestTerrainBrush& value) noexcept { CHECK(value.MarkPlaced()); });
    };
    ObjectHandle made[4];
    for (usize index = 0; index < 4; ++index) {
        made[index] = brushes.Add();
        brushes.Assign(made[index], owner, upper, static_cast<int32>(index % 2));
        mark(made[index]);
    }

    // made[2]는 made[0]의, made[3]은 made[1]의 복사본이다.
    CHECK((ScriptBrushPlace(brushes, {made[3], made[2]},
                            {.terrain = owner, .layer = OpsLayerGuid(OpsBase)}) == 2));
    CHECK((brushes.Lists(upper, {made[0], made[1], made[2], made[3]})));
    brushes.Change(made[2], [](TestTerrainBrush& value) noexcept { CHECK(value.placed == 0); });

    const ObjectHandle loose = brushes.Add();
    mark(loose);
    const ObjectHandle pasted = brushes.Add();
    mark(pasted);
    brushes.Change(pasted, [](TestTerrainBrush& value) noexcept {
        EntityRef gone(TerrainAllocator());
        gone.entity = Guid{74, 1};
        CHECK(value.SetTerrain(gone));
        CHECK((value.SetEditLayer(Guid{73, 1})));
    });
    CHECK((ScriptBrushPlace(brushes, {loose, pasted}) == 2));
    CHECK(brushes.TerrainOf(loose).IsNull() && brushes.LayerOf(loose) == Guid{});
    CHECK(brushes.TerrainOf(pasted) == owner && brushes.LayerOf(pasted) == OpsLayerGuid(OpsBase));
    CHECK(brushes.scene.logs.ToolErrors() == 0 && brushes.scene.logs.ToolWarnings() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::script_brush_placement_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
