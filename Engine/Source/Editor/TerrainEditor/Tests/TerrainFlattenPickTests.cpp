// Flatten 목표 높이의 시험이다(Docs/Design/Terrain 8.9.3절 TN7b3 — 에디터 데이터 빌드): 높이 범위와
// 높이 한 단계, viewport에서 고르기와 취소, 스포이드 단추, 미리보기 격자, 패널의 두 칸.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Input/InputEvent.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/SpinBox.h>

#include "../Private/Panel/TerrainHeightDropperButton.h"
#include "../Private/Tools/TerrainFlattenPreview.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::flatten_pick_tests_file {

using namespace panel_support;

namespace {

constexpr editor::EditorViewportKey FlattenTestEscape{.key = input::Key::Escape, .down = true};
constexpr IntVec2 FlattenTestOutside{0, 5};
// 높이 한 단계의 World 길이(cm)다. 시험 지형의 Z scale은 100이다.
constexpr double FlattenTestStep = 100.0 / 128.0;

struct FlattenScene : PanelScene {
    using PanelScene::PanelScene;

    // Flatten 도구에 목표 높이를 켜고 시작한다.
    bool StartFlatten(AssetEnv& env) noexcept {
        return Start(env) && Mode()->SetTool(TerrainToolKind::Flatten) &&
               Set([](TerrainSculptValues& values) noexcept {
                   values.usesFlattenHeight = true;
                   values.brushRadius = 300.0f;
               }) &&
               Settle();
    }

    template <class Change>
    bool Set(Change&& change) noexcept {
        TerrainSculptValues values = Values();
        change(values);
        return Mode()->Settings().SetSculpt(values, "Test").IsOk();
    }

    TerrainSculptValues Values() noexcept {
        TerrainSculptValues values;
        WithSettings(
            [&](const TerrainToolSettings& settings) noexcept { values = settings.sculpt; });
        return values;
    }

    // key 칸 가운데의 지형 높이(World Z)다.
    double SurfaceHeight(IntVec2 key) noexcept {
        const Ray<double> ray = ToolScene::CellRay(key);
        const Optional<TerrainToolHit> hit = tools.target->HitSurface(ray);
        CHECK(hit);
        return hit ? ray.origin.z + ray.direction.z * hit->distance : 0.0;
    }

    bool Key(const editor::EditorViewportKey& key) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, key);
    }

    usize LevelUndo() noexcept {
        return tools.setup.History().UndoCount();
    }

    bool HasEyeDropper() noexcept {
        return Mode()->Cursor(*view, At(IntVec2(0, 0))) ==
               Optional<input::MouseCursor>(input::MouseCursor::EyeDropper);
    }

    // 격자의 선 수다.
    usize GridLines() noexcept {
        editor::SceneViewElements elements(allocator);
        CHECK(Mode()->AppendElements(*view, elements));
        return elements.Lines(render::RenderDepthGroup::World).Size();
    }
};

} // namespace

// 범위는 높이맵 값의 끝과 가운데이고, 높이는 담을 수 있는 가장 가까운 값이 된다.
TEST(TerrainFlattenPick_TargetHeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env));
    const TerrainToolTarget& target = *scene.tools.target;
    const Optional<Transform> frame = target.Frame();
    const Optional<TerrainHeightRange> range = target.HeightRange();
    REQUIRE(frame && range);
    REQUIRE(math::Abs(frame->scale.z - 100.0) < 1e-9);
    const double base = frame->translation.z;
    CHECK(math::Abs(range->least - (base - 25600.0)) < 1e-6);
    CHECK(math::Abs(range->middle - base) < 1e-6);
    CHECK(math::Abs(range->most - (base + 32767.0 * FlattenTestStep)) < 1e-6);

    const Optional<double> up = target.StoredHeight(base + 10.4 * FlattenTestStep);
    const Optional<double> clamped = target.StoredHeight(base + 1e9);
    REQUIRE(up && clamped);
    CHECK(math::Abs(*up - (base + 10.0 * FlattenTestStep)) < 1e-6);
    CHECK(math::Abs(*clamped - range->most) < 1e-6);
}

// 포인터 아래의 높이를 보이다가 누르면 undo 하나로 정한다. 도구는 듣지 않는다.
TEST(TerrainFlattenPick_PressKeepsHeight) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.flattenHeight = 12.5f; }));
    const usize undo = scene.SettingsUndo();
    CHECK(!mode.PickedFlattenHeight() && !scene.HasEyeDropper());

    // 켜는 때의 값은 지금 목표다. 지형 밖에서는 바뀌지 않는다.
    mode.BeginFlattenPick();
    CHECK(mode.PickedFlattenHeight() == Optional<float>(12.5f));
    CHECK(scene.HasEyeDropper());
    scene.Hover(scene.At(FlattenTestOutside));
    CHECK(mode.PickedFlattenHeight() == Optional<float>(12.5f));

    const int32 updates = scene.updates.updates;
    scene.Hover(scene.At(IntVec2(2, 1)));
    CHECK(scene.updates.updates > updates);
    const float far = *mode.PickedFlattenHeight();
    CHECK(math::Abs(static_cast<double>(far) - scene.SurfaceHeight(IntVec2(2, 1))) <=
          FlattenTestStep);
    const Optional<double> stored = scene.tools.target->StoredHeight(static_cast<double>(far));
    REQUIRE(stored);
    CHECK(static_cast<float>(*stored) == far);

    // 다른 자리를 누르면 그 자리의 높이다.
    const usize level = scene.LevelUndo();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(!mode.PickedFlattenHeight() && !scene.HasEyeDropper());
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Release(scene.At(IntVec2(1, 0)));
    const float kept = scene.Values().flattenHeight;
    CHECK(math::Abs(static_cast<double>(kept) - scene.SurfaceHeight(IntVec2(0, 0))) <=
          FlattenTestStep);
    CHECK(kept != far);
    CHECK(scene.SettingsUndo() == undo + 1 && scene.LevelUndo() == level);
    CHECK(mode.Settings().History().NextUndoTitle() == StringView("Pick Flatten Target"));
    REQUIRE(mode.Settings().History().Undo());
    CHECK(scene.Values().flattenHeight == 12.5f);

    // 지형 밖을 누르면 마지막 값으로 정한다.
    mode.BeginFlattenPick();
    scene.Hover(scene.At(IntVec2(2, 1)));
    REQUIRE(scene.Press(scene.At(FlattenTestOutside)));
    scene.Release(scene.At(FlattenTestOutside));
    CHECK(scene.Values().flattenHeight == far);
}

// Esc, 도구 바꾸기, 편집할 수 없게 됨은 취소다.
TEST(TerrainFlattenPick_Cancels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.SettingsUndo();
    CHECK(!scene.Key(FlattenTestEscape));
    mode.BeginFlattenPick();
    scene.Hover(scene.At(IntVec2(2, 1)));
    CHECK(scene.Key(FlattenTestEscape));
    CHECK(!mode.PickedFlattenHeight());

    mode.BeginFlattenPick();
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    CHECK(!mode.PickedFlattenHeight());
    // 다른 도구에서는 시작하지 않는다.
    mode.BeginFlattenPick();
    CHECK(!mode.PickedFlattenHeight());

    REQUIRE(mode.SetTool(TerrainToolKind::Flatten));
    mode.BeginFlattenPick();
    scene.block = EditorModeBlock::Tryout;
    CHECK(mode.NeedsTick() && !scene.HasEyeDropper());
    REQUIRE(scene.Settle());
    CHECK(!mode.PickedFlattenHeight());
    mode.BeginFlattenPick();
    CHECK(!mode.PickedFlattenHeight());
    scene.block = EditorModeBlock::None;

    // 취소한 높이는 설정에 남지 않는다.
    CHECK(scene.Values().flattenHeight == 0.0f && scene.SettingsUndo() == undo);
    // 붓 크기 끌기와 카메라 누름은 고르기를 끝내지 않는다.
    mode.BeginFlattenPick();
    EditorViewportPointer camera = scene.At(IntVec2(0, 0));
    camera.button = editor::EditorViewportButton::Right;
    CHECK(!scene.Press(camera));
    CHECK(mode.PickedFlattenHeight());
    // 카메라를 끄는 동안에도 포인터는 viewport 위다. 창의 다른 곳을 누른 것이 아니다.
    CHECK(mode.IsPointerInside());
    scene.Release(camera);

    // 붓 크기를 끄는 동안의 Esc는 끌기를 먼저 취소한다.
    const float radius = scene.Values().brushRadius;
    EditorViewportPointer sizing = scene.At(IntVec2(0, 0));
    sizing.button = editor::EditorViewportButton::Right;
    sizing.modifiers.control = true;
    sizing.modifiers.alt = true;
    REQUIRE(scene.Press(sizing));
    sizing.pixel.x += 10.0;
    scene.Drag(sizing);
    CHECK(scene.Values().brushRadius > radius);
    CHECK(mode.CancelCurrent());
    CHECK(scene.Values().brushRadius == radius && mode.PickedFlattenHeight());
    scene.Release(sizing);
    CHECK(mode.CancelCurrent() && !mode.PickedFlattenHeight() && !mode.CancelCurrent());
    scene.Hover({});
    CHECK(!mode.IsPointerInside());
}

// 선택이 다른 지형으로 가면 고르기가 끝나고, 격자는 그 지형 위를 지날 때까지 없다.
TEST(TerrainFlattenPick_TerrainChange) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env));
    TerrainEditMode& mode = *scene.Mode();
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}));
    REQUIRE(scene.Settle());
    mode.BeginFlattenPick();
    scene.Hover(scene.At(IntVec2(2, 1)));
    CHECK(mode.PickedFlattenHeight());
    CHECK(scene.GridLines() == TerrainFlattenPreview::LineCount);
    scene.Hover({});

    const ObjectHandle other[] = {PartsInfo(scene.tools.setup.GetWorld(), second)->Owner()};
    REQUIRE(scene.Select(other));
    REQUIRE(mode.TerrainGuid() == second);
    CHECK(!mode.PickedFlattenHeight() && scene.GridLines() == 0);
    CHECK(scene.Values().flattenHeight == 0.0f);
}

TEST(TerrainFlattenPreview_Lines) {
    CHECK(TerrainFlattenPreview::CellSize(0.0) == 1.0);
    CHECK(TerrainFlattenPreview::CellSize(8.0) == 1.0);
    CHECK(TerrainFlattenPreview::CellSize(8.5) == 2.0);
    CHECK(TerrainFlattenPreview::CellSize(100.0) == 16.0);

    AssetEnv env;
    REQUIRE(env.Ready());
    editor::SceneViewElements elements(env.allocator);
    Transform frame;
    frame.translation = Vec3d(1000.0, 2000.0, 300.0);
    frame.scale = Vec3d(100.0, 100.0, 100.0);
    REQUIRE(TerrainFlattenPreview::Append({.frame = frame,
                                           .center = Vec2d(20.4, 9.6),
                                           .brushRadius = 10.0,
                                           .height = 300.0 + 5.4 * FlattenTestStep},
                                          elements));
    const Span<const render::RenderSimpleLine> lines =
        elements.Lines(render::RenderDepthGroup::World);
    REQUIRE(lines.Size() == TerrainFlattenPreview::LineCount);
    CHECK(elements.Lines(render::RenderDepthGroup::Foreground).IsEmpty());

    // 가장 가까운 정점 (20, 10)에서 2 quad짜리 칸 여덟 개씩이고, 높이는 한 단계에 맞춰 0.1단계
    // 아래다.
    Vec3d least = lines[0].start;
    Vec3d most = lines[0].start;
    for (const render::RenderSimpleLine& line : lines) {
        for (const Vec3d& point : {line.start, line.end}) {
            least = Vec3d(math::Min(least.x, point.x), math::Min(least.y, point.y),
                          math::Min(least.z, point.z));
            most = Vec3d(math::Max(most.x, point.x), math::Max(most.y, point.y),
                         math::Max(most.z, point.z));
        }
    }

    const double height = 300.0 + 4.9 * FlattenTestStep;
    CHECK(math::Abs(least.x - (1000.0 + 400.0)) < 1e-6);
    CHECK(math::Abs(most.x - (1000.0 + 3600.0)) < 1e-6);
    CHECK(math::Abs(least.y - (2000.0 - 600.0)) < 1e-6);
    CHECK(math::Abs(most.y - (2000.0 + 2600.0)) < 1e-6);
    CHECK(math::Abs(least.z - height) < 1e-6 && math::Abs(most.z - height) < 1e-6);
}

// 두 설정이 모두 켜졌을 때 Flatten 도구에서만 보이고, 포인터가 떠나도 남는다.
TEST(TerrainFlattenPreview_FollowsSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env));
    scene.Hover(scene.At(IntVec2(1, 1)));
    CHECK(scene.GridLines() == TerrainFlattenPreview::LineCount);
    scene.Hover({});
    CHECK(scene.GridLines() == TerrainFlattenPreview::LineCount);
    REQUIRE(scene.Set(
        [](TerrainSculptValues& values) noexcept { values.showsFlattenPreview = false; }));
    CHECK(scene.GridLines() == 0);
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept {
        values.showsFlattenPreview = true;
        values.usesFlattenHeight = false;
    }));
    CHECK(scene.GridLines() == 0);
    REQUIRE(
        scene.Set([](TerrainSculptValues& values) noexcept { values.usesFlattenHeight = true; }));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Smooth));
    CHECK(scene.GridLines() == 0);
}

// 단추는 고르는 동안에만 창의 Esc와 바깥 누름을 본다.
TEST(TerrainFlattenPick_ButtonWatchesWindow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env));
    auto shaper = SharedPtr<PanelTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<TerrainHeightDropperButton>::TryMake(env.allocator, env.allocator,
                                                               shaper.Value());
    REQUIRE(made);
    SharedPtr<TerrainHeightDropperButton> button = made.Value();
    REQUIRE(button->Initialize(9.0f));
    CHECK(button->Initialize(9.0f).Error() == ErrorCode::AlreadyExists);
    int32 escapes = 0;
    int32 presses = 0;
    button->SetOnEscape(Delegate<void()>::CreateLambda([&escapes]() noexcept { ++escapes; }));
    button->SetOnPressOutside(Delegate<void()>::CreateLambda([&presses]() noexcept { ++presses; }));

    // 붙기 전에 켠 단추는 붙을 때 창을 보기 시작한다.
    button->SetPicking(true);
    REQUIRE(scene.host->TryAddChild(button));
    scene.app.BeginFrame();
    REQUIRE(scene.app.UpdatePaintCache(ui::Geometry::Root(ModeTestViewport, {}), 1));
    const auto escape = [&]() noexcept {
        auto routed = scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
        return routed && routed.Value();
    };
    const auto press = [&](Vec2 at) noexcept {
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(scene.app.RoutePointer({.type = type, .position = at}));
        }
    };
    CHECK(escape());
    CHECK(escapes == 1);

    // Overlay가 창을 다 채우므로 단추 밖은 창 밖뿐이다.
    press(Vec2(10.0f, 10.0f));
    CHECK(presses == 0);
    press(Vec2(-10.0f, 10.0f));
    CHECK(presses == 1);

    button->SetPicking(false);
    (void)escape();
    press(Vec2(-10.0f, 10.0f));
    CHECK(escapes == 1 && presses == 1);

    // 고르는 중에 없어진 단추는 창에서 빠진다.
    button->SetPicking(true);
    CHECK(escape());
    CHECK(escapes == 2);
    CHECK(scene.host->RemoveChild(*button));
    button.Reset();
    made = Result<SharedPtr<TerrainHeightDropperButton>>::Failure(ErrorCode::NotFound);
    (void)escape();
    CHECK(escapes == 2);
}

TEST(TerrainFlattenPick_PanelCell) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    const SharedPtr<ui::Element> cell = scene.MakeCell("flattenHeight");
    auto* entry = Part<ui::NumericEntryBox>(cell);
    auto* button = Part<TerrainHeightDropperButton>(cell);
    REQUIRE(entry != nullptr && button != nullptr);
    CHECK(entry->Value() == Optional<double>(0.0));

    // 단추가 켜고, 칸은 고르는 중인 값을 보인다.
    PressElement(*button);
    CHECK(mode.PickedFlattenHeight());
    scene.Hover(scene.At(IntVec2(2, 1)));
    REQUIRE(scene.Update());
    CHECK(button->IsPicking());
    CHECK(entry->Value() == Optional<double>(static_cast<double>(*mode.PickedFlattenHeight())));
    CHECK(scene.Values().flattenHeight == 0.0f);

    // 다시 누르면 취소다. 칸은 다음 프레임을 기다리지 않고 앞 값이 된다.
    PressElement(*button);
    CHECK(!mode.PickedFlattenHeight() && !button->IsPicking());
    CHECK(entry->Value() == Optional<double>(0.0));

    // 정한 값은 칸에 남고, 손으로 넣는 값은 높이맵의 범위로 자르지 않는다.
    PressElement(*button);
    REQUIRE(scene.Press(scene.At(IntVec2(2, 1))));
    scene.Release(scene.At(IntVec2(2, 1)));
    REQUIRE(scene.Update());
    CHECK(entry->Value() == Optional<double>(static_cast<double>(scene.Values().flattenHeight)));
    const usize undo = scene.SettingsUndo();
    REQUIRE(TypeNumber(*entry, "50000 cm"));
    CHECK(scene.Values().flattenHeight == 50000.0f && scene.SettingsUndo() == undo + 1);
    CHECK(mode.Settings().History().NextUndoTitle() == StringView("Change Flatten Target"));
}

TEST(TerrainFlattenPick_IntervalCell) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FlattenScene scene(env);
    REQUIRE(scene.StartFlatten(env) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("terraceInterval");
    auto* entry = Part<ui::NumericEntryBox>(cell);
    REQUIRE(entry != nullptr);
    REQUIRE(TypeNumber(*entry, "250 cm"));
    CHECK(scene.Values().terraceInterval == 250.0f);
    CHECK(scene.Mode()->Settings().History().NextUndoTitle() ==
          StringView("Change Terrace Interval"));
    // 1 cm보다 작아지지 않는다.
    REQUIRE(TypeNumber(*entry, "0.25 cm"));
    CHECK(scene.Values().terraceInterval == 1.0f);

    // 되돌리기 화살표는 필드 줄의 것이다.
    REQUIRE(TypeNumber(*entry, "80000 cm"));
    CHECK(scene.Values().terraceInterval == 80000.0f);
    REQUIRE(scene.Update());
    scene.Rows().OnResetToDefault(scene.RowKey("terraceInterval"));
    REQUIRE(scene.Update());
    CHECK(scene.Values().terraceInterval == TerrainSculptValues{}.terraceInterval);
    CHECK(entry->Value() ==
          Optional<double>(static_cast<double>(TerrainSculptValues{}.terraceInterval)));
}

} // namespace rocks::test::terrain_editor::flatten_pick_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
