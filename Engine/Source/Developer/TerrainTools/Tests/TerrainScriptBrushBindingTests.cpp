// 스크립트 brush 붙이기의 시험이다(Docs/Design/Terrain 18.9절 — 에디터 데이터 빌드): 문제의 종류,
// 붙을 곳, 떼기, 차례, 지형을 바꿀 때 따라가는 layer, 지형 바꾸기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Object/EditObjects.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "TerrainScriptBrushTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::script_brush_binding_tests_file {

namespace {

// 사람이 Inspector에서 하듯 brush의 지형을 바꾼다. terrain이 null이면 비운다.
bool ScriptBrushChoose(World& world, ObjectHandle brush, ObjectHandle terrain) noexcept {
    struct Choice {
        World& world;
        EntityRef ref{TerrainAllocator()};
    } choice{world};
    if (!terrain.IsNull()) {
        auto made = world.MakeEntityRef(TerrainAllocator(), terrain);
        if (!made) {
            return false;
        }

        choice.ref = Move(made.Value());
    }

    PathStep step;
    for (const FieldSchema& field : GeneratedType<TerrainBrush>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(field);
        step.fieldId =
            StringView(name.Data(), name.Size()) == StringView("terrain") ? field.id : step.fieldId;
    }

    const EditItem item{PropertyPath{Span<const PathStep>(&step, 1)}, EditChangeKind::Committed};
    const EditRequest request{Span<const ObjectHandle>(&brush, 1), Span<const EditItem>(&item, 1),
                              EditOrigin::User};
    auto edited = EditObjects(
        world.Objects(), world.Access(), request,
        [](void* user, ObjectHandle object, uint32) noexcept {
            Choice& chosen = *static_cast<Choice*>(user);
            auto written = chosen.world.With<TerrainBrush>(
                object, [&](TerrainBrush& value) noexcept { return value.SetTerrain(chosen.ref); });
            return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                           : EditWrite{EditWriteState::NotWritten, false, written.Error()};
        },
        &choice);
    return edited && edited.Value().written == 1;
}

} // namespace

// 문제마다 알맞은 종류를 준다. World는 그대로다.
TEST(TerrainTools_ScriptBrushProblems) {
    const OpsTargetLayer targets[] = {{"Grass", AssetId{Guid{OpsPaintLow, 1}}}};
    ScriptBrushScene brushes(targets);
    REQUIRE(brushes.scene.ready);
    World& world = brushes.GetWorld();
    const ObjectHandle owner = brushes.scene.owner;
    const ObjectHandle brush = brushes.Add();
    REQUIRE(!brush.IsNull());
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::Unbound);
    brushes.Change(brush,
                   [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::None);
    brushes.Change(brush,
                   [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(true)); });

    brushes.Assign(brush, owner, OpsLayerGuid(OpsUpper));
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::None);
    brushes.Assign(brush, owner, OpsLayerGuid(OpsSplines));
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::LayerRefusesBrushes);
    brushes.Assign(brush, owner, Guid{73, 1});
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::LayerMissing);
    brushes.Change(brush, [](TestTerrainBrush& value) noexcept {
        EntityRef gone(TerrainAllocator());
        gone.entity = Guid{74, 1};
        CHECK(value.SetTerrain(gone));
    });
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::TerrainMissing);

    // 지형에 없는 칠 layer는 weight를 바꿀 때만 문제다.
    brushes.Assign(brush, owner, OpsLayerGuid(OpsBase));
    const auto paint = [&](StringView name, bool affects) noexcept {
        brushes.Change(brush, [&](TestTerrainBrush& value) noexcept {
            Array<String> layers(TerrainAllocator());
            String layer(TerrainAllocator());
            CHECK(layer.TryAssign(name));
            CHECK(layers.TryPushBack(Move(layer)));
            CHECK(value.SetAffectedLayers(layers));
            CHECK(value.SetAffectsWeights(affects));
        });
        return brushes.Problem(brush);
    };
    CHECK(paint("Grass", true) == TerrainScriptBrushProblem::None);
    CHECK(paint("Rock", false) == TerrainScriptBrushProblem::None);
    CHECK(paint("Rock", true) == TerrainScriptBrushProblem::PaintLayerMissing);

    // 다른 레벨에 놓은 brush다.
    auto level = world.CreateLevel("BrushLevel");
    REQUIRE(level);
    const ObjectHandle away = brushes.Add(Vec3d::Zero(), level.Value());
    REQUIRE(!away.IsNull());
    brushes.Assign(away, owner, OpsLayerGuid(OpsBase));
    CHECK(brushes.Problem(away) == TerrainScriptBrushProblem::OtherLevel);

    for (const TerrainScriptBrushProblem problem :
         {TerrainScriptBrushProblem::Unbound, TerrainScriptBrushProblem::TerrainMissing,
          TerrainScriptBrushProblem::OtherLevel, TerrainScriptBrushProblem::LayerMissing,
          TerrainScriptBrushProblem::LayerRefusesBrushes,
          TerrainScriptBrushProblem::PaintLayerMissing}) {
        CHECK(!TerrainScriptBrushProblemReason(problem).IsEmpty());
    }

    CHECK(TerrainScriptBrushProblemReason(TerrainScriptBrushProblem::None).IsEmpty());
    CHECK(!TerrainScriptBrushBinding::Check(world, owner));
    CHECK(brushes.scene.logs.ToolErrors() == 0 && brushes.scene.logs.ToolWarnings() == 0);
}

// 준 곳에 붙고 그 layer의 맨 뒤에 선다. 주지 않으면 원점 아래의 지형에서 brush를 받는 첫 layer다.
TEST(TerrainTools_ScriptBrushBinds) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    const ObjectHandle owner = brushes.scene.owner;
    const ObjectHandle other = brushes.SpawnOther();
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid base = OpsLayerGuid(OpsBase);

    const ObjectHandle first = brushes.Add();
    const ObjectHandle second = brushes.Add();
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK((brushes.Bind(first, {.terrain = owner, .layer = upper}) ==
           TerrainScriptBrushProblem::None));
    CHECK((brushes.Bind(second, {.terrain = owner, .layer = upper}) ==
           TerrainScriptBrushProblem::None));
    CHECK(brushes.TerrainOf(first) == owner && brushes.LayerOf(first) == upper);
    CHECK(brushes.OrderOf(first) == 0 && brushes.OrderOf(second) == 1);
    CHECK((brushes.Lists(upper, {first, second})));

    // 이미 맨 뒤면 그대로고, 앞의 것은 맨 뒤로 간다.
    const uint64 serial = brushes.scene.Subsystem().BrushSerial();
    CHECK((brushes.Bind(second, {.terrain = owner, .layer = upper}) ==
           TerrainScriptBrushProblem::None));
    CHECK(brushes.scene.Subsystem().BrushSerial() == serial);
    CHECK((brushes.Bind(first, {.terrain = owner, .layer = upper}) ==
           TerrainScriptBrushProblem::None));
    CHECK((brushes.Lists(upper, {second, first})));

    // layer를 주지 않으면 받는 첫 layer다. 그 layer에서는 처음부터 센다.
    CHECK(
        (brushes.Bind(first, {.terrain = owner, .layer = {}}) == TerrainScriptBrushProblem::None));
    CHECK(brushes.LayerOf(first) == base && brushes.OrderOf(first) == 0);

    // 붙일 수 없으면 까닭을 주고 그대로 둔다.
    CHECK((brushes.Bind(first, {.terrain = owner, .layer = OpsLayerGuid(OpsSplines)}) ==
           TerrainScriptBrushProblem::LayerRefusesBrushes));
    CHECK((brushes.Bind(first, {.terrain = owner, .layer = Guid{73, 1}}) ==
           TerrainScriptBrushProblem::LayerMissing));
    CHECK((brushes.Bind(first, {.terrain = second, .layer = {}}) ==
           TerrainScriptBrushProblem::TerrainMissing));
    CHECK(brushes.TerrainOf(first) == owner && brushes.LayerOf(first) == base);

    // 자리에서 고른다. layer만 준 것은 쓰지 않는다.
    const ObjectHandle above = brushes.Add(Vec3d(ScriptBrushOtherX + 30.0, 30.0, 5000.0));
    CHECK(
        (brushes.Bind(above, {.terrain = {}, .layer = upper}) == TerrainScriptBrushProblem::None));
    CHECK(brushes.TerrainOf(above) == other);
    const ObjectHandle outside = brushes.Add(Vec3d(-ScriptBrushOtherX, 0.0, 0.0));
    CHECK(brushes.Bind(outside) == TerrainScriptBrushProblem::None);
    CHECK(brushes.TerrainOf(outside) == brushes.scene.Subsystem().InfoAt(0).Owner());

    // 다른 레벨에서는 그 레벨의 지형만 고른다.
    auto level = brushes.GetWorld().CreateLevel("BrushLevel");
    REQUIRE(level);
    const ObjectHandle away = brushes.Add(Vec3d::Zero(), level.Value());
    CHECK(brushes.Bind(away) == TerrainScriptBrushProblem::TerrainMissing);
    CHECK((brushes.Bind(away, {.terrain = owner, .layer = base}) ==
           TerrainScriptBrushProblem::OtherLevel));
    CHECK(brushes.LayerOf(away) == Guid{});

    REQUIRE(TerrainScriptBrushBinding::Detach(brushes.GetWorld(), second));
    CHECK(brushes.TerrainOf(second).IsNull() && brushes.LayerOf(second) == Guid{});
    CHECK(brushes.Problem(second) == TerrainScriptBrushProblem::Unbound);
    CHECK(brushes.scene.logs.ToolErrors() == 0 && brushes.scene.logs.ToolWarnings() == 0);
}

// 차례를 바꾸면 번호를 0부터 다시 매긴다. 잠긴 layer와 붙지 않은 brush는 거절한다.
TEST(TerrainTools_ScriptBrushOrder) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    World& world = brushes.GetWorld();
    const Guid upper = OpsLayerGuid(OpsUpper);
    ObjectHandle three[3];
    for (usize index = 0; index < 3; ++index) {
        three[index] = brushes.Add();
        brushes.Assign(three[index], brushes.scene.owner, upper, static_cast<int32>(index) * 5);
    }

    const auto move = [&](ObjectHandle brush, usize index) noexcept {
        auto moved = TerrainScriptBrushOrder::Move(world, brush, index);
        CHECK(moved);
        return moved && moved.Value();
    };
    CHECK(move(three[0], 2));
    CHECK((brushes.Lists(upper, {three[1], three[2], three[0]})));
    CHECK(brushes.OrderOf(three[1]) == 0 && brushes.OrderOf(three[0]) == 2);
    CHECK(move(three[0], 1));
    CHECK((brushes.Lists(upper, {three[1], three[0], three[2]})));
    CHECK(!move(three[0], 1));

    // 순서가 같으면 키의 차례다. 몇 번을 읽어도 같다.
    for (const ObjectHandle brush : three) {
        brushes.Assign(brush, brushes.scene.owner, upper, 4);
    }

    Array<ObjectHandle> tied(TerrainAllocator());
    REQUIRE(TerrainScriptBrushOrder::List(world, brushes.scene.owner, upper, tied));
    REQUIRE(tied.Size() == 3);
    CHECK((brushes.Lists(upper, {tied[0], tied[1], tied[2]})));
    CHECK(move(tied[2], 0));
    CHECK((brushes.Lists(upper, {tied[2], tied[0], tied[1]})));

    CHECK(!TerrainScriptBrushOrder::Move(world, three[0], 3));
    CHECK(brushes.scene.logs.ToolErrors() == 1);
    const ObjectHandle loose = brushes.Add();
    const auto unbound = TerrainScriptBrushOrder::Move(world, loose, 0);
    CHECK(!unbound && unbound.Error() == ErrorCode::NotFound);

    auto free = TerrainScriptBrushOrder::CanMove(world, three[0]);
    CHECK(free && free.Value() == TerrainEditLayerRefusal::None);
    REQUIRE(SetTerrainEditLayerLocked(world, brushes.scene.owner, upper, true));
    auto locked = TerrainScriptBrushOrder::CanMove(world, three[0]);
    CHECK(locked && locked.Value() == TerrainEditLayerRefusal::Locked);
    const uint32 warnings = brushes.scene.logs.ToolWarnings();
    const auto refused = TerrainScriptBrushOrder::Move(world, tied[2], 2);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(brushes.scene.logs.ToolWarnings() == warnings + 1);
    CHECK((brushes.Lists(upper, {tied[2], tied[0], tied[1]})));
}

// 사람이 지형을 바꾸면 layer가 따라간다. 지금 layer가 새 지형에 있으면 그대로다.
TEST(TerrainTools_ScriptBrushFollowsTerrain) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    World& world = brushes.GetWorld();
    const ObjectHandle owner = brushes.scene.owner;
    const ObjectHandle brush = brushes.Add();
    REQUIRE(!brush.IsNull());
    REQUIRE(ScriptBrushChoose(world, brush, owner));
    CHECK(brushes.LayerOf(brush) == OpsLayerGuid(OpsBase));
    CHECK(brushes.Problem(brush) == TerrainScriptBrushProblem::None);

    REQUIRE((ScriptBrushChoose(world, brush, {})));
    CHECK(brushes.LayerOf(brush) == Guid{});
    brushes.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetEditLayer(OpsLayerGuid(OpsUpper)));
    });
    REQUIRE(ScriptBrushChoose(world, brush, owner));
    CHECK(brushes.LayerOf(brush) == OpsLayerGuid(OpsUpper));

    // brush를 받지 않는 layer는 이어받지 않는다.
    REQUIRE((ScriptBrushChoose(world, brush, {})));
    brushes.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetEditLayer(OpsLayerGuid(OpsSplines)));
    });
    REQUIRE(ScriptBrushChoose(world, brush, owner));
    CHECK(brushes.LayerOf(brush) == OpsLayerGuid(OpsBase));
}

// 지형을 새 지형으로 바꾸면 그 지형의 brush만 따라가고 순서는 그대로다.
TEST(TerrainTools_ScriptBrushRebinds) {
    ScriptBrushScene brushes;
    REQUIRE(brushes.scene.ready);
    World& world = brushes.GetWorld();
    const ObjectHandle owner = brushes.scene.owner;
    const ObjectHandle other = brushes.SpawnOther();
    const ObjectHandle moved = brushes.Add();
    const ObjectHandle stays = brushes.Add();
    const ObjectHandle loose = brushes.Add();
    brushes.Assign(moved, owner, OpsLayerGuid(OpsUpper), 6);
    brushes.Assign(stays, other, OpsLayerGuid(OpsUpper), 2);

    const Guid from[] = {OpsLayerGuid(OpsBase), OpsLayerGuid(OpsUpper)};
    const Guid to[] = {OpsLayerGuid(OpsSplines), OpsLayerGuid(OpsBase)};
    CHECK(!TerrainScriptBrushBinding::Rebind(world, owner, from, other, Span<const Guid>(to, 1)));
    REQUIRE(TerrainScriptBrushBinding::Rebind(world, owner, from, other, to));
    CHECK(brushes.TerrainOf(moved) == other && brushes.LayerOf(moved) == OpsLayerGuid(OpsBase));
    CHECK(brushes.OrderOf(moved) == 6);
    CHECK(brushes.LayerOf(stays) == OpsLayerGuid(OpsUpper) && brushes.OrderOf(stays) == 2);
    CHECK(brushes.TerrainOf(loose).IsNull());
    CHECK(brushes.scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::script_brush_binding_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
