// 지형 편집 모드의 Sculpt 탭 시험이다(Docs/Design/Terrain 8.9.3절 TN7b1 — 에디터 데이터 빌드): 탭과
// 기억한 도구, 누름 하나와 undo, 멈춘 채 적용, Shift, 누르는 동안 바꾼 설정, Esc와 Tryout, 고칠 수
// 없는 layer, 고칠 layer 고르기, 붓 표시, 붓 값을 바꾸는 키와 끌기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Input/InputEvent.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/StructRecord.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

#include "TerrainEditModeTestSupport.h"

namespace rocks::test::terrain_editor::sculpt_mode_tests_file {

using namespace edit_mode_support;

namespace {

// 시험 붓의 반경(cm)이다. 정점 사이가 100 cm라 3 정점이다.
constexpr float SculptTestRadius = 300.0f;
constexpr IntVec2 SculptTestVertex{3, 3};
// TerrainToolSettings::applyWithoutMovingSculpt의 id다(TerrainEditor.rocksids.json).
constexpr Guid SculptTestWithoutMovingField{0x860cbf15e7e444e8ull, 0xa417c67982a14777ull};
constexpr editor::EditorViewportKey SculptTestEscape{.key = input::Key::Escape, .down = true};

struct SculptModeScene : ModeScene {
    using ModeScene::ModeScene;

    // Sculpt 도구와 작은 붓으로 시작한다.
    bool StartSculpt(AssetEnv& env) noexcept {
        return Start(env) && Mode()->SetToolMode(TerrainToolMode::Sculpt) &&
               Set([](TerrainSculptValues& values) noexcept {
                   values.brushRadius = SculptTestRadius;
               }) &&
               Settle();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    TransactionHistory& Settings() noexcept {
        return Mode()->Settings().History();
    }

    TerrainSculptValues Values() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? settings.Value()->sculpt : TerrainSculptValues{};
    }

    int32 ComponentBrush() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings ? settings.Value()->brushComponentSize : 0;
    }

    template <class Change>
    bool Set(Change&& change) noexcept {
        TerrainSculptValues values = Values();
        change(values);
        return Mode()->Settings().SetSculpt(values, "Test").IsOk();
    }

    // 패널의 체크 상자와 같은 명령으로 바꾼다.
    bool SetWithoutMoving(bool applies) noexcept {
        TerrainToolDocument& settings = Mode()->Settings();
        const PathStep step{SculptTestWithoutMovingField};
        const ObjectHandle target = settings.Settings();
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Bool;
        value.boolean = applies;
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = settings.Document().Id();
        return settings.Commands()
            .SetProperty(header, Span<const ObjectHandle>(&target, 1),
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsSuccess();
    }

    // 정점의 병합 높이다. 0보다 크거나 같은 정점만 본다.
    int32 Height(IntVec2 vertex = SculptTestVertex) noexcept {
        Array<PartsValues> parts(TerrainAllocator());
        CHECK(PartsRead(tools.setup.GetWorld(), tools.guid, parts));
        const IntVec2 key(vertex.x / PartsQuads, vertex.y / PartsQuads);
        const usize at = static_cast<usize>(vertex.y % PartsQuads) * PartsVerts +
                         static_cast<usize>(vertex.x % PartsQuads);
        for (const PartsValues& part : parts) {
            if (part.key == key && at < part.heights.Size()) {
                return part.heights[at];
            }
        }

        CHECK(false);
        return 0;
    }

    void Tick(double seconds) noexcept {
        EditorModeCall call(modes);
        call.Mode()->Tick(*view, seconds);
    }

    EditorViewportPointer ShiftAt(IntVec2 key) noexcept {
        EditorViewportPointer pointer = At(key);
        pointer.modifiers.shift = true;
        return pointer;
    }

    // 붓 크기를 바꾸는 끌기의 포인터다. moved는 누른 자리에서 움직인 픽셀이다.
    EditorViewportPointer SizingAt(Vec2d moved = Vec2d()) noexcept {
        EditorViewportPointer pointer = At(IntVec2(1, 0));
        pointer.pixel = pointer.pixel + moved;
        pointer.button = EditorViewportButton::Right;
        pointer.modifiers.control = true;
        pointer.modifiers.alt = true;
        return pointer;
    }

    ObjectHandle Owner() noexcept {
        return PartsInfo(tools.setup.GetWorld(), tools.guid)->Owner();
    }

    // 맨 위에 layer를 더한다(레벨의 undo 하나). 실패하면 null이다.
    Guid AddLayer() noexcept {
        World& world = tools.setup.GetWorld();
        TerrainSettings settings(TerrainAllocator());
        editor::TransactionScope scope(Level(), "Create Layer");
        TerrainEditorChangeSink sink(Level(), world);
        if (!scope.IsOpen() || !sink.BeginOperation()) {
            return Guid{};
        }

        auto made = CreateTerrainEditLayer(world, Owner(), ObjectTypeIdOf<TerrainStandardLayer>(),
                                           Name{}, settings, sink);
        sink.EndOperation();
        return made ? made.Value() : Guid{};
    }

    const TerrainWorldDisplay::Inputs& Shown() noexcept {
        return tools.target->Display()->CurrentInputs();
    }

    bool HasNoLogs() noexcept {
        return tools.setup.EditorErrors() == 0 && tools.setup.EditorWarnings() == 0;
    }

    uint64 requests = 1000;
};

} // namespace

// 탭마다 마지막 도구를 기억하고, 키는 지금 탭 안에서만 옮긴다.
TEST(TerrainSculptMode_ModesRememberTools) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(mode.ToolMode() == TerrainToolMode::Manage);
    REQUIRE(mode.SetTool(TerrainToolKind::Add));
    REQUIRE(mode.SetToolMode(TerrainToolMode::Sculpt));
    CHECK(mode.Tool() == TerrainToolKind::Sculpt);
    mode.StepTool(-1);
    CHECK(mode.Tool() == TerrainToolKind::Sculpt);
    const TerrainToolKind order[] = {TerrainToolKind::Erase, TerrainToolKind::Smooth,
                                     TerrainToolKind::Flatten, TerrainToolKind::Noise,
                                     TerrainToolKind::Noise};
    for (const TerrainToolKind next : order) {
        mode.StepTool(1);
        CHECK(mode.Tool() == next);
    }

    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    REQUIRE(mode.SetToolMode(TerrainToolMode::Manage));
    CHECK(mode.Tool() == TerrainToolKind::Add);
    REQUIRE(mode.SetToolMode(TerrainToolMode::Sculpt));
    CHECK(mode.Tool() == TerrainToolKind::Smooth);
}

// 지형이 없으면 New이고, Sculpt 탭으로 갈 수 없다.
TEST(TerrainSculptMode_NeedsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene empty(env);
    REQUIRE(empty.Start(env, false));
    CHECK(empty.Mode()->Tool() == TerrainToolKind::New);
    CHECK(!empty.Mode()->SetToolMode(TerrainToolMode::Sculpt));
    CHECK(empty.Mode()->ToolMode() == TerrainToolMode::Manage);
}

// 누르자마자 올리고, 놓으면 undo 하나다. 움직이지 않고 놓은 자리에 또 적용하지 않는다.
TEST(TerrainSculptMode_PressIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    const int32 before = scene.Height();
    const int32 far = scene.Height(IntVec2(17, 3));
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    const int32 pressed = scene.Height();
    CHECK(pressed > before);
    CHECK(scene.Level().IsOpen());
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Height() == pressed);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Sculpt"));

    // 끌면 자리가 모였다가 Tick이 적용하고, 놓을 때 남은 자리까지 적용한다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Drag(scene.At(IntVec2(1, 0)));
    const int32 middle = scene.Height(IntVec2(10, 3));
    CHECK(scene.Mode()->NeedsTick());
    scene.Tick(0.01);
    CHECK(scene.Height(IntVec2(10, 3)) > middle);
    scene.Release(scene.At(IntVec2(2, 0)));
    CHECK(scene.Height(IntVec2(17, 3)) > far);
    CHECK(scene.Level().UndoCount() == undo + 2);
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Height() == pressed && scene.Height(IntVec2(17, 3)) == far);
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Height() == before);
    REQUIRE(scene.Settle());

    // 지형 밖의 누름은 먹고 기록을 남기지 않는다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 5))));
    scene.Release(scene.At(IntVec2(0, 5)));
    CHECK(scene.Level().UndoCount() == undo);
    CHECK(scene.HasNoLogs());
}

// 마지막으로 움직이고 0.25초 뒤부터 Tick마다 적용한다.
TEST(TerrainSculptMode_AppliesWithoutMoving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    int32 height = scene.Height();
    CHECK(scene.Mode()->NeedsTick());
    for (int32 frame = 0; frame < 3; ++frame) {
        scene.Tick(0.125);
        CHECK((scene.Height() > height) == (frame == 2));
    }

    height = scene.Height();
    scene.Tick(0.125);
    CHECK(scene.Height() > height);

    // 움직이면 다시 잰다. 같은 자리의 움직임도 한 번 적용한다.
    scene.Drag(scene.At(IntVec2(0, 0)));
    height = scene.Height();
    scene.Tick(0.125);
    CHECK(scene.Height() > height);
    height = scene.Height();
    scene.Tick(0.0);
    CHECK(scene.Height() == height);

    // 지형을 벗어난 움직임은 자리도 시간도 바꾸지 않는다.
    scene.Drag(scene.At(IntVec2(0, 5)));
    scene.Tick(0.125);
    CHECK(scene.Height() == height);
    scene.Tick(0.125);
    CHECK(scene.Height() > height);
    scene.Release(scene.At(IntVec2(0, 5)));

    // 끄면 자리가 있을 때만 프레임을 요구한다.
    REQUIRE(scene.SetWithoutMoving(false) && scene.Settle());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(!scene.Mode()->NeedsTick());
    height = scene.Height();
    for (int32 frame = 0; frame < 4; ++frame) {
        scene.Tick(0.25);
    }

    CHECK(scene.Height() == height);

    // 프레임을 요구하지 않는 동안에도 바꾼 크기가 붓에 바로 보인다.
    REQUIRE(scene.Shown().circle);
    const float radius = scene.Shown().circle->radius;
    scene.Mode()->StepBrushSize(1);
    CHECK(!scene.Mode()->NeedsTick());
    REQUIRE(scene.Shown().circle);
    CHECK(scene.Shown().circle->radius > radius);
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.HasNoLogs());
}

// Shift는 내린다. 멈춘 채 적용할 때는 그때 누르고 있는 Shift를 본다.
TEST(TerrainSculptMode_ShiftLowers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    int32 height = scene.Height();
    REQUIRE(scene.Press(scene.ShiftAt(IntVec2(0, 0))));
    CHECK(scene.Height() < height);
    scene.Release(scene.ShiftAt(IntVec2(0, 0)));

    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    height = scene.Height();
    REQUIRE(scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    CHECK(scene.view->HeldModifiers().shift);
    scene.Tick(0.25);
    CHECK(scene.Height() == height);
    scene.Tick(0.25);
    CHECK(scene.Height() < height);
    height = scene.Height();
    REQUIRE(scene.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    scene.Tick(0.25);
    CHECK(scene.Height() > height);
    scene.Release(scene.At(IntVec2(0, 0)));
}

// 누르는 동안 바꾼 세기는 다음 적용부터 듣는다. 설정의 undo와 레벨의 undo는 따로다.
TEST(TerrainSculptMode_SettingsChangeDuringPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.strength = 0.1f; }));
    REQUIRE(scene.Settle());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Tick(0.25);
    int32 height = scene.Height();
    scene.Tick(0.1);
    const int32 weak = scene.Height() - height;
    CHECK(weak > 0);
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.strength = 1.0f; }));
    CHECK(scene.Level().IsOpen());
    height = scene.Height();
    scene.Tick(0.1);
    CHECK(scene.Height() - height > 2 * weak);
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(!scene.Level().IsOpen());
}

TEST(TerrainSculptMode_EscapeAndTryoutEndPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    const int32 before = scene.Height();
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(scene.Mode()->OnKey(*scene.view, SculptTestEscape));
    CHECK(scene.Height() == before && !scene.Level().IsOpen());
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Tick(1.0);
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Height() == before && scene.Level().UndoCount() == undo);

    // 셸이 Tryout을 시작하며 취소한 누름은 다음 Tick이 조용히 끝낸다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.block = EditorModeBlock::Tryout;
    REQUIRE(scene.Level().Cancel(scene.Level().OpenId()));
    CHECK(scene.Mode()->NeedsTick());
    REQUIRE(scene.Settle());
    CHECK(scene.Height() == before && scene.Level().UndoCount() == undo);
    scene.Release(scene.At(IntVec2(0, 0)));
    scene.block = EditorModeBlock::None;

    // 누름을 잃으면 그때까지의 것이 남는다.
    REQUIRE(scene.Settle());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    {
        EditorModeCall call(scene.modes);
        call.Mode()->OnPressLost(*scene.view);
    }

    CHECK(scene.Height() > before && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.HasNoLogs());
}

// 잠기거나 숨긴 layer는 고치지 않고, 놓을 때 까닭을 알린다. 붓은 칠할 수 없는 색이다.
TEST(TerrainSculptMode_BlockedLayerPrompts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    World& world = scene.tools.setup.GetWorld();
    const Guid layer = scene.tools.target->EditLayer();
    REQUIRE(!(layer == Guid{}));
    scene.Hover(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.Shown().circle);
    CHECK(scene.Shown().circle->canPaint);

    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, true));
    CHECK(mode.Block() == TerrainEditBlock::LayerLocked);
    scene.Hover(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.Shown().circle);
    CHECK(!scene.Shown().circle->canPaint);
    const int32 before = scene.Height();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(scene.blocks.IsEmpty());
    scene.Release(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked);
    CHECK(scene.Height() == before);

    // 지형 밖의 누름은 알리지 않는다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 5))));
    scene.Release(scene.At(IntVec2(0, 5)));
    CHECK(scene.blocks.Size() == 1);

    // 숨김이 잠김보다 앞선다. component 도구는 layer를 보지 않는다.
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, false));
    REQUIRE(SetTerrainEditLayerVisible(world, scene.Owner(), layer, false));
    CHECK(mode.Block() == TerrainEditBlock::LayerHidden);
    REQUIRE(mode.SetTool(TerrainToolKind::Add));
    CHECK(mode.Block() == TerrainEditBlock::None);
}

// 누르는 동안 layer가 잠기면 그때까지 적용한 것이 남고, 아직 적용하지 않은 자리는 버린다.
TEST(TerrainSculptMode_BlockEndsPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    World& world = scene.tools.setup.GetWorld();
    const Guid layer = scene.tools.target->EditLayer();
    const int32 before = scene.Height();
    const int32 far = scene.Height(IntVec2(17, 3));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    const int32 pressed = scene.Height();
    CHECK(pressed > before);
    scene.Drag(scene.At(IntVec2(2, 0)));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, true));
    scene.Release(scene.At(IntVec2(2, 0)));
    CHECK(!scene.Level().IsOpen());
    CHECK(scene.Height() == pressed && scene.Height(IntVec2(17, 3)) == far);
    CHECK(scene.HasNoLogs());
}

// 고른 layer를 쓰고, 그 layer가 없는 동안은 맨 아래 layer를 쓴다.
TEST(TerrainSculptMode_TargetLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainToolTarget& target = *scene.tools.target;
    const Guid bottom = target.EditLayer();
    const Guid top = scene.AddLayer();
    REQUIRE(!(bottom == Guid{}) && !(top == Guid{}));
    CHECK(target.EditLayer() == bottom);
    target.SetEditLayer(top);
    CHECK(target.EditLayer() == top);
    CHECK(target.CheckEditLayer().Value() == TerrainEditLayerRefusal::None);
    REQUIRE(scene.Level().Undo());
    CHECK(target.EditLayer() == bottom);
    REQUIRE(scene.Level().Redo());
    CHECK(target.EditLayer() == top);

    // 다른 지형으로 갔다 오면 잊는다. 대상이 없으면 layer도 없다.
    const Guid terrain = target.TerrainGuid();
    target.SetTerrain(Guid{});
    CHECK(target.EditLayer() == Guid{} && target.VertexSpacing() == 0.0);
    CHECK(target.CheckEditLayer().Error() == ErrorCode::NotFound);
    target.SetTerrain(terrain);
    CHECK(target.EditLayer() == bottom);
    CHECK(math::Abs(target.VertexSpacing() - ToolSceneCell / PartsQuads) < 1.0e-9);
}

TEST(TerrainSculptMode_ShowsBrushAndRegion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    CHECK(scene.Shown().tool.showRegion && scene.Shown().tool.useMask);
    CHECK(!scene.Shown().circle);

    scene.Hover(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Shown().circle);
    const TerrainBrushDisplay shown = *scene.Shown().circle;
    CHECK(math::Abs(shown.center.x - 10.5f) < 0.01f && math::Abs(shown.center.y - 3.5f) < 0.01f);
    CHECK(math::Abs(shown.radius - 3.0f) < 1.0e-4f);
    CHECK(shown.falloff == 0.5f && shown.shape == TerrainBrushShape::Smooth);

    // 설정을 바꾸면 포인터를 움직이지 않아도 따른다.
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept {
        values.brushRadius = 200.0f;
        values.brushShape = TerrainBrushShape::Tip;
        values.usesRegion = false;
    }));
    REQUIRE(scene.Settle());
    REQUIRE(scene.Shown().circle);
    CHECK(math::Abs(scene.Shown().circle->radius - 2.0f) < 1.0e-4f);
    CHECK(scene.Shown().circle->shape == TerrainBrushShape::Tip);
    CHECK(!scene.Shown().tool.useMask);

    scene.Hover(scene.At(IntVec2(0, 5)));
    CHECK(!scene.Shown().circle);
    scene.Hover(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Manage));
    CHECK(!scene.Shown().circle && !scene.Shown().tool.showRegion);
}

TEST(TerrainSculptMode_BrushKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    const SharedPtr<const ui::CommandList> list = scene.Mode()->Commands();
    REQUIRE(list);
    const auto press = [&](input::Key key, bool control = false, bool shift = false) noexcept {
        return list->Process({.key = key, .shift = shift, .control = control}, false);
    };
    const auto near = [](float left, float right) noexcept {
        return math::Abs(left - right) <= 1.0e-4f * math::Max(math::Abs(right), 1.0f);
    };

    const usize undo = scene.Settings().UndoCount();
    CHECK(press(input::Key::RightBracket) && near(scene.Values().brushRadius, 315.0f));
    CHECK(press(input::Key::LeftBracket) && near(scene.Values().brushRadius, 299.25f));
    CHECK(press(input::Key::RightBracket, true) && near(scene.Values().strength, 0.35f));
    CHECK(press(input::Key::LeftBracket, true) && near(scene.Values().strength, 0.3f));
    CHECK(press(input::Key::RightBracket, true, true) && near(scene.Values().brushFalloff, 0.55f));
    CHECK(press(input::Key::LeftBracket, true, true) && near(scene.Values().brushFalloff, 0.5f));
    CHECK(scene.Settings().UndoCount() == undo + 6);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Change Brush Falloff"));
    REQUIRE(scene.Settings().Undo());
    CHECK(near(scene.Values().brushFalloff, 0.55f));

    // 끝에 닿은 뒤에는 기록이 없다.
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.brushFalloff = 1.0f; }));
    const usize full = scene.Settings().UndoCount();
    CHECK(press(input::Key::RightBracket, true, true));
    CHECK(scene.Settings().UndoCount() == full && scene.Values().brushFalloff == 1.0f);

    // component 도구에는 세기와 감쇠가 없다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select));
    CHECK(!press(input::Key::RightBracket, true) && !press(input::Key::RightBracket, true, true));
    CHECK(press(input::Key::RightBracket) && scene.ComponentBrush() == 2);
    CHECK(scene.Values().brushFalloff == 1.0f);
}

// Ctrl+Alt+오른쪽 끌기는 움직일 때마다 한 걸음이고 전체가 undo 하나다. 붓은 제자리에 있다.
TEST(TerrainSculptMode_DragSizesBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptModeScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    scene.Hover(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Shown().circle);
    const Vec2 center = scene.Shown().circle->center;
    const usize undo = scene.Settings().UndoCount();
    const usize level = scene.Level().UndoCount();

    REQUIRE(scene.Press(scene.SizingAt()));
    scene.Drag(scene.SizingAt(Vec2d(5.0, 1.0)));
    CHECK(math::Abs(scene.Values().brushRadius - 315.0f) < 0.01f);
    scene.Drag(scene.SizingAt(Vec2d(6.0, 1.0)));
    CHECK(math::Abs(scene.Values().brushRadius - 330.75f) < 0.01f);
    // 화면에서 위로 끌면 감쇠가 커진다.
    scene.Drag(scene.SizingAt(Vec2d(7.0, -20.0)));
    CHECK(math::Abs(scene.Values().brushFalloff - 0.55f) < 1.0e-5f);
    REQUIRE(scene.Shown().circle);
    CHECK(scene.Shown().circle->center == center);
    CHECK(math::Abs(scene.Shown().circle->radius - 3.3075f) < 1.0e-3f);
    CHECK(scene.Settings().IsOpen());
    scene.Release(scene.SizingAt(Vec2d(7.0, -20.0)));
    CHECK(!scene.Settings().IsOpen() && scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Level().UndoCount() == level);
    REQUIRE(scene.Settle());
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.Values().brushRadius == SculptTestRadius && scene.Values().brushFalloff == 0.5f);

    // Esc는 끌기 전으로 돌린다.
    REQUIRE(scene.Settle());
    REQUIRE(scene.Press(scene.SizingAt()));
    scene.Drag(scene.SizingAt(Vec2d(-5.0, 0.0)));
    CHECK(scene.Values().brushRadius < SculptTestRadius);
    CHECK(scene.Mode()->OnKey(*scene.view, SculptTestEscape));
    CHECK(scene.Values().brushRadius == SculptTestRadius && !scene.Settings().IsOpen());
    scene.Drag(scene.SizingAt(Vec2d(-9.0, 0.0)));
    scene.Release(scene.SizingAt(Vec2d(-9.0, 0.0)));
    CHECK(scene.Values().brushRadius == SculptTestRadius);

    // component 붓은 가로만 본다. 다른 수정키가 있으면 카메라의 것이다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select));
    REQUIRE(scene.Settle());
    REQUIRE(scene.Press(scene.SizingAt()));
    scene.Drag(scene.SizingAt(Vec2d(5.0, 0.0)));
    scene.Drag(scene.SizingAt(Vec2d(5.0, -9.0)));
    scene.Release(scene.SizingAt(Vec2d(5.0, -9.0)));
    CHECK(scene.ComponentBrush() == 2 && scene.Values().brushFalloff == 0.5f);
    EditorViewportPointer shifted = scene.SizingAt();
    shifted.modifiers.shift = true;
    CHECK(!scene.Press(shifted));
    CHECK(scene.HasNoLogs());
}

} // namespace rocks::test::terrain_editor::sculpt_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
