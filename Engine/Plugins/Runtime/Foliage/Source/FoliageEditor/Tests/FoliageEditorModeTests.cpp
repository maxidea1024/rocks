// 식생 모드의 시험이다(Docs/Design/Foliage 11.7절, 11.14절 FL3a4): 켜고 끄기, viewport에서 칠하기,
// 키와 휠, 붓 그리기, 편집 명령.
#include "FoliageModeTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Mode/FoliageBrushDrawing.h"
#include "../Private/Transactions/FoliageEditorSink.h"
#include "../Private/Transactions/FoliageUnrecordedSink.h"

#include <FoliageTools/Cells/FoliageCellLookup.h>

namespace rocks::test::foliage_editor_mode_tests_file {

namespace {

using namespace rocks::test::foliage_mode_support;
using render::RenderDepthGroup;

// 붓 하나에 놓이는 수다(π × 100² × 1000 ÷ 1,000,000).
constexpr usize BushCount = 31;

EditorViewportPointer Held(EditorViewportPointer pointer,
                           editor::EditorViewportModifiers modifiers) noexcept {
    pointer.modifiers = modifiers;
    return pointer;
}

} // namespace

// 켜면 고른 Actor를 비우고 밀도 배율을 멈춘다. 끄면 배율을 풀고 값을 저장한다. 도구는 남는다.
TEST(FoliageEditor_ModeEntersAndLeaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    const ObjectHandle actor = scene.level.Spawn();
    editor::SelectionSet& selection = scene.Document().Selection();
    REQUIRE(selection.Apply(
        {.mode = editor::SelectionMode::Replace, .handles = Span<const ObjectHandle>(&actor, 1)}));
    REQUIRE(scene.Enter());
    CHECK(selection.Count() == 0 && scene.Foliage().IsDensityScalingPaused());
    FoliageEditorMode& mode = *scene.Mode();
    CHECK(!mode.AllowsSelection(actor) && !mode.UsesTransformGizmo() && mode.HasPanel());
    CHECK(mode.Commands() && !mode.NeedsTick());
    CHECK(mode.Session().Values() == FoliageToolValues());

    // Select에서만 식생을 집는다.
    CHECK(!scene.Foliage().IsPickable());
    mode.SetTool(FoliageToolKind::Select);
    CHECK(scene.Foliage().IsPickable());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.Foliage().IsPickable());
    REQUIRE(scene.Enter() && scene.Foliage().IsPickable());

    mode.SetTool(FoliageToolKind::Erase);
    CHECK(!scene.Foliage().IsPickable());
    mode.StepBrushSize(1.0f);
    mode.StepEraseDensity(3);
    const FoliageToolValues changed = mode.Session().Values();
    CHECK(IsNear(changed.brushSize, 262.5) && IsNear(changed.eraseDensity, 0.06));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.Foliage().IsDensityScalingPaused());
    REQUIRE(scene.Enter());
    CHECK(mode.Session().Tool() == FoliageToolKind::Erase);
    CHECK(mode.Session().Values() == changed);

    // 모드가 켜진 채 등록을 떼도 푼다.
    scene.modeToken.Reset();
    CHECK(!scene.Foliage().IsDensityScalingPaused());
}

// 꺼 둔 타입은 사용자 설정에 남아 모드를 다시 켜도 꺼져 있다.
TEST(FoliageEditor_ModeRemembersTurnedOffTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush());
    const AssetId bush = FixedId(BushAsset);
    CHECK(scene.Mode()->Session().Types().SetEnabled(bush, false));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId) && scene.Enter());
    FoliageToolTypes& types = scene.Mode()->Session().Types();
    REQUIRE(types.Find(bush) != nullptr);
    CHECK(!types.Find(bush)->isEnabled && types.SetEnabled(bush, true));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId) && scene.Enter());
    CHECK(scene.Mode()->Session().Types().HasEnabled());
}

// 열어 둔 타입만 답하고 새로 열지 않는다.
TEST(FoliageEditor_TypeSourceReadsOpenPackages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    FoliageEditorTypeSource source(scene.worldServices);
    float density = 0.0f;
    const auto visit = FoliageTypeSource::Visitor::CreateLambda(
        [&density](ObjectRegistry& registry, const ObjectAccessContext& access,
                   ObjectHandle type) noexcept {
            auto found = registry.Resolve<FoliageTypeActor>(access, type);
            REQUIRE(found);
            density = found.Value().Get().Value()->density;
        });
    const auto open = source.Read(FixedId(BushAsset), visit);
    CHECK(open && open.Value() && density == 1000.0f);
    const auto unknown = source.Read(FixedId(BushAsset + 1), visit);
    CHECK(unknown && !unknown.Value());
}

// 열린 에셋 세션이 없으면 켜지지 않고 아무것도 남지 않는다.
TEST(FoliageEditor_ModeNeedsTheLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    scene.services.assets = nullptr;
    CHECK(scene.modes.Activate(FoliageEditorMode::Id).Error() == ErrorCode::NotReady);
    CHECK(scene.modes.Active() == nullptr && !scene.Foliage().IsDensityScalingPaused());
    scene.services.assets = &scene.level.base.session;
    CHECK(scene.Enter());
}

// 왼쪽을 누르고 있는 동안 칠하고, 떼면 되돌리기 하나가 남는다. 면이 없거나 Alt, 오른쪽이면 받지
// 않는다.
TEST(FoliageEditor_ModePaintsFromTheViewport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush());
    const EditorViewportPointer center = scene.At(0.0, 0.0);
    CHECK(!scene.Press(scene.At(500.0, 0.0)) && !scene.Press(Held(center, {.alt = true})));
    EditorViewportPointer right = center;
    right.button = EditorViewportButton::Right;
    CHECK(!scene.Press(right) && scene.CountBushes() == 0);

    REQUIRE(scene.Press(center) && scene.Mode()->NeedsTick());
    scene.Frame();
    scene.Release(center);
    scene.Frame();
    CHECK(scene.CountBushes() == BushCount && !scene.Document().History().IsOpen());
    CHECK(scene.Document().History().Undo());
    scene.Frame();
    CHECK(scene.CountBushes() == 0);

    // 누름을 빼앗기거나 모드를 끄면 그때까지 칠한 것을 남긴다.
    REQUIRE(scene.Press(center));
    {
        EditorModeCall call(scene.modes);
        call.Mode()->OnPressLost(*scene.view);
    }

    scene.Frame();
    CHECK(scene.CountBushes() == BushCount && !scene.Document().History().IsOpen());
    REQUIRE(scene.Document().History().Undo());
    scene.Frame();
    REQUIRE(scene.CountBushes() == 0 && scene.Press(center));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    scene.Frame();
    CHECK(scene.CountBushes() == BushCount && !scene.Document().History().IsOpen());
}

// 편집기가 연 레벨은 주 Level이다. 레벨을 정하지 않은 칸도 그곳에 생기고, 저장되지 않는 영구
// Level에는 놓지 못한다.
TEST(FoliageEditor_PlantsGoToTheOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Enter());
    World& world = *scene.level.levels->GetWorld();
    const ObjectHandle open = scene.level.levels->Level();
    REQUIRE(open != world.PersistentLevel() && FoliageDefaultLevel(world) == open);
    FoliageEditorSink sink(scene.Document().History(), world);
    sink.SetLevelEditable(true);
    CHECK(sink.CanEdit(world, open) && !sink.CanEdit(world, world.PersistentLevel()));
    FoliageUnrecordedSink unrecorded(scene.Document().History());
    CHECK(unrecorded.CanEdit(world, open));
    CHECK(!unrecorded.CanEdit(world, world.PersistentLevel()));
    auto cell = FindOrCreateFoliageCell(world, {});
    CHECK(cell && world.GetActorLevel(cell.Value()).Value() == open);
}

// 칠한 레벨을 저장하고 다시 열면 놓인 것과 팔레트가 그대로고, 이어서 칠하고 되돌릴 수 있다.
TEST(FoliageEditor_PaintedLevelReopens) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Press(scene.At(-60.0, 0.0)));
    scene.Release(scene.At(-60.0, 0.0));
    REQUIRE(scene.Settle() && scene.CountBushes() == BushCount);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    {
        auto write = scene.level.base.session.BeginWrite();
        REQUIRE(write && scene.level.base.session.Packages().Save(
                             FixedId(BushAsset), write.Value().Lock(), EditorSaveOptions{}));
    }

    REQUIRE(scene.level.SaveSettled() && scene.level.levels->Close());
    REQUIRE(scene.level.levels->Open(FixedId(editor_level_session_test::MainLevelId)));
    REQUIRE(scene.Enter() && scene.Settle());
    const FoliageToolType* entry = scene.Mode()->Session().Types().Find(FixedId(BushAsset));
    REQUIRE(entry != nullptr);
    CHECK(entry->isEnabled && entry->placed == BushCount && scene.CountBushes() == BushCount);
    CHECK(!scene.level.levels->IsDirty() && scene.Document().History().UndoCount() == 0);

    // 바닥 판도 함께 저장되어 이어서 칠할 수 있다.
    REQUIRE(scene.Settle() && scene.Press(scene.At(60.0, 0.0)));
    scene.Release(scene.At(60.0, 0.0));
    REQUIRE(scene.Settle());
    CHECK(scene.CountBushes() > BushCount);
    REQUIRE(scene.Document().History().Undo() && scene.Settle());
    CHECK(scene.CountBushes() == BushCount);
}

// Esc는 끌던 것을 되돌리고, 끄는 동안 붓이 포인터를 따라간다. Alt로 집은 것은 카메라의 것이라
// 아무것도 알리지 않고, I는 Ctrl과 함께 눌러도 듣는다.
TEST(FoliageEditor_ModePassesDragsAndKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Press(scene.At(-90.0, 0.0)));
    {
        EditorModeCall call(scene.modes);
        call.Mode()->OnDrag(*scene.view, scene.At(90.0, 0.0));
    }

    scene.Frame();
    CHECK(scene.Document().History().IsOpen() && scene.Key(input::Key::Escape));
    scene.Release(scene.At(90.0, 0.0));
    scene.Frame();
    CHECK(scene.CountBushes() == 0 && !scene.Document().History().CanUndo().allowed);

    {
        EditorModeCall call(scene.modes);
        CHECK(call.Mode()->OnKey(
            *scene.view, {.key = input::Key::I, .down = true, .modifiers = {.control = true}}));
        CHECK(!call.Mode()->OnKey(
            *scene.view, {.key = input::Key::I, .down = true, .modifiers = {.alt = true}}));
    }

    CHECK(scene.Mode()->Session().IsPlacingOne() && scene.Key(input::Key::I, false));
    scene.Mode()->SetTool(FoliageToolKind::Fill);
    EditorModeCall call(scene.modes);
    const editor::EditorPickedItem picked{.component = scene.ground};
    CHECK(call.Mode()->OnPicked(*scene.view, {.pointer = {.modifiers = {.alt = true}}}, picked));
    CHECK(!scene.Document().History().CanUndo().allowed);
}

// Tryout이 시작하면 다음 Tick에 획이 끝나고, 도는 동안 누름과 키와 그리기가 모두 멈춘다.
TEST(FoliageEditor_ModeStopsDuringTryout) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush());
    const EditorViewportPointer center = scene.At(0.0, 0.0);
    REQUIRE(scene.Press(center));
    scene.block = EditorModeBlock::Tryout;
    scene.Frame();
    CHECK(!scene.Document().History().IsOpen() && !scene.Mode()->Session().IsPressed());
    scene.Release(center);
    CHECK(!scene.Press(center) && scene.Draw().IsEmpty());
    CHECK(!scene.Wheel(Held(center, {.control = true}), 1.0f));
    scene.Mode()->SetTool(FoliageToolKind::Select);
    CHECK(scene.Mode()->GizmoTarget() == nullptr);
    CHECK(scene.Mode()->EditCommandState(editor::EditorModeEdit::Delete) ==
          editor::EditorModeEditState::Halt);
}

// 휠과 단축키는 붓이 있는 도구에서만 값을 바꾸고 범위를 넘지 않는다.
TEST(FoliageEditor_ModeStepsTheBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush());
    FoliageEditorMode& mode = *scene.Mode();
    const EditorViewportPointer center = scene.At(0.0, 0.0);
    const EditorViewportPointer control = Held(center, {.control = true});
    CHECK(!scene.Wheel(center, 1.0f) && mode.Session().Values().brushSize == ModeBrushSize);
    CHECK(scene.Wheel(control, 1.0f) && IsNear(mode.Session().Values().brushSize, 105.0));
    CHECK(scene.Wheel(control, -1.0f) && IsNear(mode.Session().Values().brushSize, 99.75));
    CHECK(scene.Wheel(control, 1000.0f) && scene.Wheel(control, 1.0f));
    CHECK(mode.Session().Values().brushSize == FoliageToolValues::MaxBrushSize);
    CHECK(scene.Wheel(control, -1000.0f));
    CHECK(mode.Session().Values().brushSize == FoliageToolValues::MinBrushSize);

    const SharedPtr<const ui::CommandList> keys = mode.Commands();
    REQUIRE(keys);
    CHECK(keys->Execute(FoliageDecreasePaintDensityCommand));
    CHECK(IsNear(mode.Session().Values().paintDensity, 0.98));
    CHECK(keys->Execute(FoliageIncreasePaintDensityCommand) &&
          keys->Execute(FoliageIncreasePaintDensityCommand));
    CHECK(mode.Session().Values().paintDensity == 1.0f);
    CHECK(keys->Execute(FoliageDecreaseEraseDensityCommand));
    CHECK(mode.Session().Values().eraseDensity == 0.0f);

    // I를 누른 동안과 붓이 없는 도구에서는 듣지 않는다.
    CHECK(scene.Key(input::Key::I) && !keys->IsEnabled(FoliageIncreaseBrushSizeCommand));
    CHECK(!scene.Wheel(control, 1.0f) && scene.Key(input::Key::I, false));
    CHECK(keys->IsEnabled(FoliageIncreaseBrushSizeCommand) && !scene.Key(input::Key::I, false));
    mode.SetTool(FoliageToolKind::Fill);
    CHECK(!keys->IsEnabled(FoliageIncreaseBrushSizeCommand) && !scene.Key(input::Key::I));
}

// Select에서는 Delete와 F와 End와 Esc가 고른 식생을 다룬다. 다른 편집 명령은 막는다.
TEST(FoliageEditor_ModeEditsTheSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    REQUIRE(scene.Settle() && scene.CountBushes() == BushCount);
    FoliageEditorMode& mode = *scene.Mode();
    using editor::EditorModeEdit;
    using editor::EditorModeEditState;
    CHECK(mode.EditCommandState(EditorModeEdit::Delete) == EditorModeEditState::Halt);
    CHECK(mode.GizmoTarget() == nullptr);

    mode.SetTool(FoliageToolKind::Select);
    CHECK(mode.EditCommandState(EditorModeEdit::Delete) == EditorModeEditState::Halt);
    CHECK(!scene.Key(input::Key::F) && !scene.Key(input::Key::End) &&
          !scene.Key(input::Key::Escape));
    mode.Session().Actions().SelectAll();
    CHECK(mode.EditCommandState(EditorModeEdit::Delete) == EditorModeEditState::Process);
    CHECK(mode.EditCommandState(EditorModeEdit::Copy) == EditorModeEditState::Halt);
    CHECK(mode.EditCommandState(EditorModeEdit::Duplicate) == EditorModeEditState::Halt);
    REQUIRE(mode.GizmoTarget() != nullptr);
    CHECK(mode.GizmoTarget()->Frame(editor::EditorViewportGizmoSpace::World).HasValue());

    editor::EditorViewportCamera far = scene.view->Navigation().Camera();
    far.ortho.location = Vec3d(5000.0, 5000.0, far.ortho.location.z);
    REQUIRE(scene.view->Navigation().SetCamera(far));
    CHECK(scene.Key(input::Key::F));
    const Vec3d framed = scene.view->Navigation().Camera().ViewLocation();
    CHECK(math::Abs(framed.x) < 100.0 && math::Abs(framed.y) < 100.0);
    CHECK(scene.Key(input::Key::End) && mode.NeedsTick() && scene.Settle());

    mode.RunEditCommand(EditorModeEdit::Delete, *scene.view);
    scene.Frame();
    CHECK(scene.CountBushes() == 0 && scene.Document().History().Undo());
    REQUIRE(scene.Settle());
    CHECK(scene.CountBushes() == BushCount && scene.Key(input::Key::Escape));
    CHECK(mode.Session().Selection().IsEmpty());

    // 끌어서 만든 상자는 받아 버린다. 레벨의 Actor가 골라지지 않게 한다.
    EditorModeCall call(scene.modes);
    CHECK(call.Mode()->OnMarquee(*scene.view, {}));
    CHECK(call.Mode()->OnPicked(*scene.view, {}, {}));
    CHECK(!call.Mode()->OnPicked(*scene.view, {.button = EditorViewportButton::Right}, {}));
}

// 붓은 면에 닿은 때만 그린다. 하나씩 놓을 때는 색이 다르고, 진하기가 0이면 원만 남는다.
TEST(FoliageEditor_ModeDrawsTheBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Draw().IsEmpty());
    scene.Hover(scene.At(50.0, 0.0));
    const usize lines = scene.Draw().Lines(RenderDepthGroup::World).Size();
    REQUIRE(lines > 0 && !scene.elements.Triangles(RenderDepthGroup::World).IsEmpty());
    for (const render::RenderSimpleLine& line : scene.elements.Lines(RenderDepthGroup::World)) {
        const Vec3d around = line.start - Vec3d(50.0, 0.0, 0.0);
        CHECK(math::Abs(Vec3d(around.x, around.y, 0.0).Length() - 100.0) < 0.1);
        CHECK(around.z > 0.0 && around.z < 2.0);
    }

    const uint32 normal = scene.elements.Lines(RenderDepthGroup::World)[0].color;
    CHECK(scene.Key(input::Key::I));
    CHECK(scene.Draw().Lines(RenderDepthGroup::World)[0].color != normal);
    CHECK(scene.Key(input::Key::I, false));
    CHECK(scene.Draw().Lines(RenderDepthGroup::World)[0].color == normal);

    // 카메라만 움직여도 포인터 밑을 따라간다.
    editor::EditorViewportCamera moved = scene.view->Navigation().Camera();
    moved.ortho.location.y += 60.0;
    REQUIRE(scene.view->Navigation().SetCamera(moved));
    Vec3d middle{};
    for (const render::RenderSimpleLine& line : scene.Draw().Lines(RenderDepthGroup::World)) {
        middle += line.start / static_cast<double>(lines);
    }

    CHECK(math::Abs(middle.x - 50.0) < 0.5 && math::Abs(middle.y - 60.0) < 0.5);
    scene.Hover(scene.At(900.0, 0.0));
    CHECK(scene.Draw().IsEmpty());
    scene.Hover(scene.At(0.0, 0.0));
    CHECK(!scene.Draw().IsEmpty());
    scene.Hover({});
    CHECK(scene.Draw().IsEmpty());
    scene.Hover(scene.At(0.0, 0.0));
    scene.Mode()->SetTool(FoliageToolKind::Select);
    CHECK(scene.Draw().IsEmpty());

    CHECK(AppendFoliageBrush({.radius = 50.0, .opacity = 0.0f}, scene.elements));
    CHECK(scene.elements.Triangles(RenderDepthGroup::World).IsEmpty());
    CHECK(scene.elements.Lines(RenderDepthGroup::World).Size() == lines);
    scene.elements.Clear();
    CHECK(AppendFoliageBrush({.radius = 0.0, .opacity = 1.0f}, scene.elements));
    CHECK(scene.elements.IsEmpty());
}

} // namespace rocks::test::foliage_editor_mode_tests_file
#endif
