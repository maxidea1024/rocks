// Paint 탭의 시험이다(Docs/Design/Terrain 8.10.3절 — 에디터 데이터 빌드): 탭과 도구, 칠할 layer
// 고르기, 칠하고 지우기와 undo, 배타 칠과 Ctrl, 칠할 수 없는 까닭, 탭마다 다른 붓 값, 허용 목록
// 칠하기, 제한이 막은 자리의 표시, 새 layer가 누르는 동안 보이기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

#include "TerrainSculptModeTestSupport.h"

namespace rocks::test::terrain_editor::paint_mode_tests_file {

using namespace sculpt_mode_support;

namespace {

// (1, 0) 칸 가운데의 정점이다.
constexpr IntVec2 PaintNextVertex{10, 3};

struct PaintModeScene : SculptModeScene {
    explicit PaintModeScene(AssetEnv& env) noexcept : SculptModeScene(env) {
        tools.withPaintLayers = true;
    }

    // 풀과 바위의 layer info를 만들고 Paint 도구와 작은 붓으로 시작한다. 세기가 1이라 한 번에
    // 끝까지 칠한다.
    bool StartPaint(AssetEnv& env) noexcept {
        return Start(env) &&
               tools.setup.MakeLayerInfo(ServiceGrassPath, OpsGrass,
                                         TerrainLayerBlendMethod::FinalWeightBlending) &&
               tools.setup.MakeLayerInfo(ServiceRockPath, OpsRock,
                                         TerrainLayerBlendMethod::FinalWeightBlending) &&
               Mode()->SetToolMode(TerrainToolMode::Paint) &&
               SetPaint([](TerrainPaintValues& values) noexcept {
                   values.brushRadius = SculptTestRadius;
                   values.strength = 1.0f;
               }) &&
               Settle();
    }

    Name Layer(StringView name) noexcept {
        auto found = tools.setup.GetWorld().Objects().Names()->TryFind(name);
        CHECK(found);
        return found ? found.Value() : Name{};
    }

    // 고치는 edit layer의 weight다.
    int32 Weight(const AssetId& layerInfo, IntVec2 vertex = SculptTestVertex) noexcept {
        uint8 weight = 0;
        TerrainDiscardChangeSink discard;
        auto edit =
            TerrainWorldEdit::Open(tools.setup.GetWorld(), tools.guid, {vertex, vertex}, discard);
        CHECK(edit);
        if (edit) {
            CHECK(edit.Value().Data().ReadWeights(tools.target->EditLayer(), layerInfo,
                                                  {vertex, vertex}, Span<uint8>(&weight, 1)));
        }

        return weight;
    }

    // key 칸 가운데를 한 번 누른다.
    void Click(EditorViewportPointer pointer) noexcept {
        CHECK(Press(pointer));
        Release(pointer);
    }

    EditorViewportPointer ControlAt(IntVec2 key) noexcept {
        EditorViewportPointer pointer = At(key);
        pointer.modifiers.control = true;
        return pointer;
    }

    bool Key(input::Key key, bool isDown) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, {.key = key, .down = isDown});
    }

    bool Restrict(TerrainPaintingRestriction restriction) noexcept {
        return SetPaint([restriction](TerrainPaintValues& values) noexcept {
            values.restriction = restriction;
        });
    }

    bool CanPaint() noexcept {
        CHECK(Shown().circle);
        return Shown().circle && Shown().circle->canPaint;
    }

    // component에 적힌 배치와 허용 목록의 수다.
    IntVec2 Counts(IntVec2 key) noexcept {
        auto counts = tools.setup.GetWorld().With<TerrainComponent>(
            tools.Component(key), [](TerrainComponent& component) noexcept {
                return IntVec2(static_cast<int32>(component.weightmapLayerAllocations.Size()),
                               static_cast<int32>(component.layerAllowList.Size()));
            });
        CHECK(counts);
        return counts ? counts.Value() : IntVec2(-1, -1);
    }
};

} // namespace

TEST(TerrainPaintMode_TabsAndTools) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetToolMode(TerrainToolMode::Paint));
    CHECK(mode.Tool() == TerrainToolKind::Paint);
    for (const TerrainToolKind next :
         {TerrainToolKind::PaintSmooth, TerrainToolKind::PaintFlatten, TerrainToolKind::PaintNoise,
          TerrainToolKind::PaintMask, TerrainToolKind::PaintMask}) {
        mode.StepTool(1);
        CHECK(mode.Tool() == next);
    }

    REQUIRE(mode.SetTool(TerrainToolKind::PaintFlatten));
    REQUIRE(mode.SetToolMode(TerrainToolMode::Sculpt));
    CHECK(mode.Tool() == TerrainToolKind::Sculpt);
    REQUIRE(mode.SetToolMode(TerrainToolMode::Paint));
    CHECK(mode.Tool() == TerrainToolKind::PaintFlatten);
    // 같은 이름의 도구라도 붓은 따로 기억한다.
    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Pattern));
    REQUIRE(mode.SetTool(TerrainToolKind::Flatten));
    CHECK(mode.BrushKind() == TerrainBrushKind::Circle);
    CHECK(mode.SetTool(TerrainToolKind::Paint) && mode.SetBrushKind(TerrainBrushKind::Component));
    CHECK(mode.SetTool(TerrainToolKind::PaintNoise) &&
          !mode.SetBrushKind(TerrainBrushKind::Component));
}

// 지형이 없으면 탭을 누를 수 없다.
TEST(TerrainPaintMode_NeedsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene empty(env);
    REQUIRE(empty.Start(env, false));
    CHECK(!empty.Mode()->SetToolMode(TerrainToolMode::Paint));
}

// 고르지 않으면 목록의 첫 layer를 칠한다. 누름 하나가 undo 하나다.
TEST(TerrainPaintMode_PaintsChosenLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(mode.PaintLayer() == scene.Layer("Grass"));
    const usize undo = scene.Level().UndoCount();
    const int32 height = scene.Height();
    scene.Click(scene.At(IntVec2(0, 0)));
    CHECK(scene.Weight(OpsGrass) == 255 && scene.Weight(OpsRock) == 0);
    CHECK(scene.Height() == height);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Paint"));

    mode.SetPaintLayer(scene.Layer("Rock"));
    CHECK(mode.PaintLayer() == scene.Layer("Rock"));
    scene.Click(scene.At(IntVec2(1, 0)));
    CHECK(scene.Weight(OpsRock, PaintNextVertex) == 255);
    CHECK(scene.Weight(OpsGrass) == 255 && scene.Weight(OpsRock) == 0);
    // Shift는 고른 layer만 지운다.
    scene.Click(scene.ShiftAt(IntVec2(1, 0)));
    scene.Click(scene.ShiftAt(IntVec2(0, 0)));
    CHECK(scene.Weight(OpsRock, PaintNextVertex) == 0 && scene.Weight(OpsGrass) == 255);

    // 지운 것이 없는 누름은 기록이 없다.
    CHECK(scene.Level().UndoCount() == undo + 3);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Weight(OpsRock, PaintNextVertex) == 255);
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Settle());
    CHECK(scene.Weight(OpsGrass) == 0);

    // 지형에 없는 이름이면 첫 layer다.
    mode.SetPaintLayer(Name{});
    CHECK(mode.PaintLayer() == scene.Layer("Grass"));
    CHECK(scene.blocks.IsEmpty() && scene.HasNoLogs());
}

// 배타로 칠하는 때는 Ctrl로 정하고, 끄는 동안에도 그때의 Ctrl을 본다.
TEST(TerrainPaintMode_ExclusiveFollowsControl) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    scene.Click(scene.At(IntVec2(0, 0)));
    scene.Click(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Weight(OpsGrass) == 255 && scene.Weight(OpsGrass, PaintNextVertex) == 255);
    scene.Mode()->SetPaintLayer(scene.Layer("Rock"));
    REQUIRE(scene.Press(scene.ControlAt(IntVec2(0, 0))));
    CHECK(scene.Weight(OpsRock) == 255 && scene.Weight(OpsGrass) == 255);
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Tick(0.01);
    CHECK(scene.Weight(OpsRock, PaintNextVertex) == 255);
    CHECK(scene.Weight(OpsGrass, PaintNextVertex) == 0);
    scene.Release(scene.At(IntVec2(1, 0)));

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Weight(OpsGrass, PaintNextVertex) == 255 && scene.Weight(OpsRock) == 0);
    REQUIRE(scene.SetPaint([](TerrainPaintValues& values) noexcept {
        values.exclusiveMode = TerrainExclusivePaintMode::RequiresCtrl;
    }));
    scene.Click(scene.At(IntVec2(0, 0)));
    CHECK(scene.Weight(OpsRock) == 255 && scene.Weight(OpsGrass) == 255);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainPaintMode_Blocks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    scene.tools.withBareLayer = true;
    REQUIRE(scene.StartPaint(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(mode.Block() == TerrainEditBlock::None);
    mode.SetPaintLayer(scene.Layer("Bare"));
    for (const TerrainToolKind kind :
         {TerrainToolKind::Paint, TerrainToolKind::PaintSmooth, TerrainToolKind::PaintFlatten,
          TerrainToolKind::PaintNoise}) {
        REQUIRE(mode.SetTool(kind));
        CHECK(mode.Block() == TerrainEditBlock::NoLayerInfo);
    }

    const usize undo = scene.Level().UndoCount();
    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(!scene.CanPaint());
    scene.Click(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::NoLayerInfo);
    CHECK(scene.Level().UndoCount() == undo);

    // 잠긴 edit layer의 까닭이 먼저다. 영역은 그래도 칠한다.
    REQUIRE(SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(),
                                      scene.tools.target->EditLayer(), true));
    CHECK(mode.Block() == TerrainEditBlock::LayerLocked);
    REQUIRE(mode.SetTool(TerrainToolKind::PaintMask));
    CHECK(mode.Block() == TerrainEditBlock::None);
    // 영역 붓도 이 탭의 세기와 크기를 쓴다.
    scene.Click(scene.At(IntVec2(0, 0)));
    float region = 0.0f;
    REQUIRE(scene.tools.Selection().ReadRegion(SculptTestVertex, SculptTestVertex,
                                               Span<float>(&region, 1)));
    CHECK(region == 1.0f);
}

TEST(TerrainPaintMode_NeedsTargetLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.Start(env) && scene.Mode()->SetToolMode(TerrainToolMode::Paint));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::NoPaintLayer);
    CHECK(!scene.Mode()->PaintLayer().IsValid());
}

// 키는 지금 탭의 값만 바꾼다.
TEST(TerrainPaintMode_KeysChangeOwnValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    const TerrainSculptValues sculpt = scene.Values();
    const TerrainPaintValues paint = scene.PaintValues();
    const usize undo = scene.Settings().UndoCount();
    TerrainEditMode& mode = *scene.Mode();
    mode.StepBrushSize(1);
    mode.StepBrushFalloff(-1);
    mode.StepBrushStrength(-1);
    const TerrainPaintValues stepped = scene.PaintValues();
    CHECK(stepped.brushRadius > paint.brushRadius && stepped.brushFalloff < paint.brushFalloff);
    CHECK(stepped.strength < paint.strength);
    CHECK(scene.Values() == sculpt && scene.Settings().UndoCount() == undo + 3);
    scene.Hover(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.Shown().circle);
    CHECK(scene.Shown().circle->falloff == stepped.brushFalloff);
    REQUIRE(scene.Settings().Undo() && scene.Settings().Undo() && scene.Settings().Undo());
    CHECK(scene.PaintValues() == paint);

    REQUIRE(mode.SetToolMode(TerrainToolMode::Sculpt));
    mode.StepBrushSize(1);
    CHECK(scene.PaintValues() == paint && scene.Values().brushRadius > sculpt.brushRadius);
}

// 멈춘 채 적용하기는 탭마다 따로다.
TEST(TerrainPaintMode_WithoutMoving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env) && scene.SetWithoutMoving(false));
    REQUIRE(scene.SetPaint([](TerrainPaintValues& values) noexcept { values.strength = 0.3f; }));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    const int32 once = scene.Weight(OpsGrass);
    CHECK(once > 0 && once < 255 && scene.Mode()->NeedsTick());
    // 0.25초를 멈춰 있어야 하고, 그 시간을 채운 다음 Tick에 다시 칠한다.
    scene.Tick(0.25);
    CHECK(scene.Weight(OpsGrass) == once);
    scene.Tick(0.01);
    CHECK(scene.Weight(OpsGrass) == 2 * once);
    scene.Release(scene.At(IntVec2(0, 0)));
}

// `=`과 `-`를 누른 채 누르면 값 대신 component의 허용 목록을 고친다.
TEST(TerrainPaintMode_PaintsAllowList) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    // 제한이 Component Allow List가 아니면 key를 먹지 않는다.
    CHECK(!scene.Key(input::Key::Equals, true) && !scene.Key(input::Key::Equals, false));
    REQUIRE(scene.Restrict(TerrainPaintingRestriction::AllowList));
    const usize undo = scene.Level().UndoCount();
    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(!scene.CanPaint());
    scene.Click(scene.At(IntVec2(0, 0)));
    CHECK(scene.Weight(OpsGrass) == 0 && scene.Level().UndoCount() == undo);

    CHECK(scene.Key(input::Key::Equals, true));
    CHECK(scene.CanPaint());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(!scene.Mode()->NeedsTick());
    // 누르는 동안 key를 놓아도 이 누름은 목록을 고친다.
    CHECK(scene.Key(input::Key::Equals, false));
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Tick(0.01);
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.Weight(OpsGrass) == 0 && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Counts(IntVec2(0, 0)).y == 1 && scene.Counts(IntVec2(1, 0)).y == 1);
    CHECK(scene.Counts(IntVec2(2, 0)).y == 0);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Paint"));

    scene.Click(scene.At(IntVec2(0, 0)));
    CHECK(scene.Weight(OpsGrass) == 255);
    CHECK(scene.Key(input::Key::Minus, true));
    scene.Click(scene.At(IntVec2(0, 0)));
    CHECK(scene.Key(input::Key::Minus, false));
    CHECK(scene.Counts(IntVec2(0, 0)).y == 0 && scene.Weight(OpsGrass) == 0);
    CHECK(!scene.CanPaint());
    CHECK(scene.Level().UndoCount() == undo + 3);

    // 목록과 지운 칠이 함께 돌아온다.
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Counts(IntVec2(0, 0)).y == 1 && scene.Weight(OpsGrass) == 255);
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Settle());
    CHECK(scene.Counts(IntVec2(0, 0)).y == 0 && scene.Counts(IntVec2(1, 0)).y == 0);
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(scene.Counts(IntVec2(0, 0)).y == 1);
    CHECK(scene.HasNoLogs());
}

// Component 붓은 칠할 수 있는 component만 보인다. 모두 막혔으면 빨갛게 보인다.
TEST(TerrainPaintMode_ComponentBrushShowsPaintable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Component));
    REQUIRE(scene.Mode()->Settings().SetBrushComponentSize(ToolSceneCountX));
    REQUIRE(scene.Restrict(TerrainPaintingRestriction::ExistingOnly) && scene.Settle());
    scene.Hover(scene.At(IntVec2(1, 0)));
    const usize all = scene.Shown().brushComponents.Count();
    CHECK(all > 1 && !scene.Shown().canPaintComponents);

    REQUIRE(scene.Restrict(TerrainPaintingRestriction::None) && scene.Settle());
    CHECK(scene.Shown().brushComponents.Count() == all && scene.Shown().canPaintComponents);
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Circle));
    scene.Click(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Component));
    REQUIRE(scene.Restrict(TerrainPaintingRestriction::ExistingOnly) && scene.Settle());
    scene.Hover(scene.At(IntVec2(1, 0)));
    CHECK(scene.Shown().brushComponents.Count() == 1 && scene.Shown().canPaintComponents);
    CHECK(scene.Shown().brushComponents.Contains(scene.tools.Component(IntVec2(0, 0))));
    scene.Click(scene.At(IntVec2(1, 0)));
    CHECK(scene.Weight(OpsGrass, IntVec2(1, 6)) == 255);
    CHECK(scene.Weight(OpsGrass, PaintNextVertex) == 0);
}

// 이 탭의 다른 도구도 고른 layer의 weight를 고친다.
TEST(TerrainPaintMode_OtherTools) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    scene.Click(scene.At(IntVec2(0, 0)));
    const int32 height = scene.Height();
    struct Case {
        TerrainToolKind kind;
        StringView title;
    };

    for (const Case& test : {Case{TerrainToolKind::PaintSmooth, "Terrain Editing: Smooth"},
                             Case{TerrainToolKind::PaintNoise, "Terrain Editing: Noise"}}) {
        REQUIRE(scene.Mode()->SetTool(test.kind));
        const usize undo = scene.Level().UndoCount();
        // 칠한 자리의 가장자리다. 붓이 칠한 정점과 겹친다.
        scene.Click(scene.At(IntVec2(0, 0), Vec2d(0.9, 0.5)));
        CHECK(scene.Level().UndoCount() == undo + 1);
        CHECK(scene.Level().NextUndoTitle() == test.title);
    }

    // 칠이 없는 자리에서 시작한 Flatten은 칠한 곳을 0으로 내린다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::PaintFlatten));
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Settle());
    REQUIRE(scene.Press(scene.At(IntVec2(2, 1))));
    scene.Drag(scene.At(IntVec2(0, 0)));
    scene.Tick(0.01);
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Weight(OpsGrass) == 0);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Flatten"));
    CHECK(scene.Height() == height && scene.HasNoLogs());
}

// 처음 칠한 layer의 배치가 누르는 동안 생긴다. 놓을 때까지 기다리면 새 칠이 보이지 않는다.
TEST(TerrainPaintMode_NewLayerAppearsWhilePressed) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintModeScene scene(env);
    REQUIRE(scene.StartPaint(env));
    REQUIRE(scene.Counts(IntVec2(0, 0)).x == 0);
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(scene.Counts(IntVec2(0, 0)).x == 1 && scene.Counts(IntVec2(1, 0)).x == 0);
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Tick(0.01);
    CHECK(scene.Counts(IntVec2(1, 0)).x == 1);
    scene.Release(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Counts(IntVec2(0, 0)).x == 0 && scene.Counts(IntVec2(1, 0)).x == 0);
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(scene.Counts(IntVec2(0, 0)).x == 1 && scene.Counts(IntVec2(1, 0)).x == 1);
}

} // namespace rocks::test::terrain_editor::paint_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
