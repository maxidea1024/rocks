#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellScene.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiFramework/Application/Commands.h>

// 떨어진 곡선 창 시험이다(Docs/Design/RocksStrata 29.8절 ST6d23 CC4 — 창 없이 FakeChildWindows로):
// 두 번 누르기, 제목과 크기, 함께 고치기와 되돌리기, 단축키, 창이 남고 닫히는 때, 외부 곡선.
namespace curve_window_tests_file {

using namespace rocks;
using namespace rocks::curve_cell_test;

namespace {

constexpr StringView CurvesCategory = "CurveSourceHolder/Curves";

bool HasTitle(const CurveCellScene& scene, StringView expected) noexcept {
    auto shown = ResolveText(scene.windows->request.title, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

// 곡선이 있는 자리를 두 번 눌러 float 원천의 창을 연다.
bool OpenFloatWindow(CurveCellScene& scene) noexcept {
    CurveCell* cell = scene.Cell(FloatCell);
    return cell != nullptr && scene.DoubleClick(scene.At(*cell, 0.25, 0.8)) &&
           scene.windows->IsOpen() && scene.StepBoth();
}

} // namespace

TEST(EditorCurves_DoubleClickOpensOneWindow) {
    CurveCellScene scene("CurveWindowOpen", "CurveWindowOpenEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const Vec2 at = scene.At(*cell, 0.25, 0.8);
    REQUIRE(scene.Send(ui::PointerEventType::Down, at) && scene.Send(ui::PointerEventType::Up, at));
    CHECK(!scene.windows->IsOpen());

    const usize before = scene.Undos();
    REQUIRE(scene.DoubleClick(at));
    REQUIRE(scene.windows->IsOpen());
    const ui::ChildWindowRequest& request = scene.windows->request;
    CHECK(HasTitle(scene, "Float Source - Internal Curve Editor"));
    CHECK(request.size == Vec2(800, 500));
    CHECK(!request.resizable && !request.maximizable);
    CHECK(request.beside && *request.beside == at);
    CHECK(scene.Undos() == before && scene.Keys().Size() == 3);

    // 이미 열려 있으면 앞으로 가져온다.
    REQUIRE(scene.DoubleClick(at));
    CHECK(scene.windows->opened == 1 && scene.windows->revealed == 1);

    // 사용자가 닫으면 다시 열 수 있다.
    scene.windows->CloseByUser();
    REQUIRE(scene.Step());
    REQUIRE(scene.DoubleClick(at));
    CHECK(scene.windows->opened == 2 && scene.windows->IsOpen());
}

// 제목은 원천마다 다르고 색 원천의 창만 크기를 바꾼다.
TEST(EditorCurves_WindowTitleAndSizeFollowTheSource) {
    CurveCellScene scene("CurveWindowTitle", "CurveWindowTitleEngine");
    REQUIRE(scene.ready && scene.Open());
    CurveCell* vector = scene.Cell(VectorCell);
    REQUIRE(vector != nullptr);
    REQUIRE(scene.DoubleClick(scene.At(*vector, 2.0, 0.5)));
    REQUIRE(scene.windows->IsOpen() && scene.StepBoth());
    CHECK(HasTitle(scene, "Vector Source - Internal Vector Curve Editor"));
    CHECK(!scene.windows->request.resizable);
    editor::CurvePane* pane = scene.WindowPane();
    REQUIRE(pane != nullptr);
    CHECK(pane->View()->CurveCount() == 3 && !pane->Gradient());

    CurveCell* color = scene.Cell(ColorCell);
    REQUIRE(color != nullptr);
    const ui::Geometry& bar = color->Pane()->Gradient()->GetGeometry();
    scene.windows->CloseByUser();
    REQUIRE(scene.DoubleClick(bar.render.Apply(bar.size * 0.5f)));
    REQUIRE(scene.windows->IsOpen() && scene.StepBoth());
    CHECK(HasTitle(scene, "Color Source - Internal Color Curve Editor"));
    CHECK(scene.windows->request.resizable && scene.windows->request.maximizable);
    pane = scene.WindowPane();
    REQUIRE(pane != nullptr && pane->Gradient());
    CHECK(pane->ShowsCurveView() && pane->ShowsGradient());
    // 곡선이 남은 높이를 채우고 그라데이션은 아래에 있다.
    CHECK(pane->Gradient()->GetGeometry().size == Vec2(800, 75));
    CHECK(pane->View()->GetGeometry().size.x == 800.0f);
    CHECK(pane->View()->GetGeometry().size.y > 350.0f);
    // 곡선은 끌 수 없다.
    pane->ToggleCurveView();
    CHECK(pane->ShowsCurveView());
}

// 칸과 창은 같은 곡선을 본다. 어느 쪽에서 끌어도 되돌리기는 하나다.
TEST(EditorCurves_WindowSharesTheCurve) {
    CurveCellScene scene("CurveWindowShare", "CurveWindowShareEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    REQUIRE(OpenFloatWindow(scene));
    CurveCell* cell = scene.Cell(FloatCell);
    editor::CurvePane* pane = scene.WindowPane();
    REQUIRE(cell != nullptr && pane != nullptr);
    ui::CurveView& curves = *pane->View();
    const usize before = scene.Undos();
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Down, scene.At(curves, 0.5, 0.5)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Move, scene.At(curves, 0.6, 0.8)));
    CHECK(Near(scene.Keys()[Middle].time, 0.6, 0.01) &&
          Near(scene.Keys()[Middle].value, 0.8, 0.01));
    CHECK(cell->View()->HitTest(scene.At(*cell, 0.6, 0.8)).IsKey());
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Up, scene.At(curves, 0.6, 0.8)));
    CHECK(scene.Undos() == before + 1 && scene.document->History().Depth() == 0);
    CHECK(scene.document->History().NextUndoTitle() == "Move Keys");

    REQUIRE(scene.Undo() && scene.StepBoth());
    CHECK(scene.Keys()[Middle].time == 0.5f);
    CHECK(curves.HitTest(scene.At(curves, 0.5, 0.5)).IsKey());

    // 칸에서 끌어도 창이 따라온다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(*cell, 0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.4, 0.3)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(*cell, 0.4, 0.3)));
    REQUIRE(scene.StepBoth());
    CHECK(scene.Undos() == before + 1);
    CHECK(curves.HitTest(scene.At(curves, 0.4, 0.3)).IsKey());

    // 위의 칸은 이 창에서 고른 키의 시간을 보인다.
    usize left = 0;
    auto* fields = scene.Find<ui::CurveKeyFields>(scene.windows->content.Get(), left);
    REQUIRE(fields != nullptr && fields->TimeBox() != nullptr);
    CHECK(fields->GetGeometry().size.y > 0.0f);
}

// 창에서 끄는 중에 행을 다시 지으면 그 끌기는 끝난다. 이어서 움직여도 기록이 남지 않는다.
TEST(EditorCurves_RebuildEndsTheWindowDrag) {
    CurveCellScene scene("CurveWindowRebuild", "CurveWindowRebuildEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    REQUIRE(OpenFloatWindow(scene));
    editor::CurvePane* pane = scene.WindowPane();
    REQUIRE(pane != nullptr);
    const ui::CurveView& curves = *pane->View();
    const usize before = scene.Undos();
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Down, scene.At(curves, 0.5, 0.5)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Move, scene.At(curves, 0.6, 0.8)));
    REQUIRE(scene.view->SetTargets(scene.shown));
    REQUIRE(scene.StepBoth());
    CHECK(scene.windows->IsOpen() && scene.WindowPane() == pane);
    CHECK(scene.Keys()[Middle].time == 0.5f);
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Move, scene.At(curves, 0.7, 0.2)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Up, scene.At(curves, 0.7, 0.2)));
    REQUIRE(scene.StepBoth());
    CHECK(scene.Undos() == before && scene.document->History().Depth() == 0);
    CHECK(scene.Keys()[Middle].time == 0.5f && scene.Keys()[Middle].value == 0.5f);
    CHECK(curves.HitTest(scene.At(curves, 0.5, 0.5)).IsKey());
    // 다음 끌기는 여느 때와 같다.
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Down, scene.At(curves, 0.5, 0.5)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Move, scene.At(curves, 0.6, 0.8)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Up, scene.At(curves, 0.6, 0.8)));
    CHECK(scene.Undos() == before + 1);
}

// 창에서는 되돌리기와 다시 하기만 연 창으로 간다.
TEST(EditorCurves_WindowForwardsOnlyUndo) {
    CurveCellScene scene("CurveWindowKeys", "CurveWindowKeysEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    int undos = 0;
    int redos = 0;
    int deletes = 0;
    ui::CommandSet set(scene.allocator);
    ui::BindingManager bindings(scene.allocator);
    REQUIRE(set.Add(editor::GenericUndoCommand, Invariant("Undo"), Invariant("Undo"),
                    {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}}));
    REQUIRE(set.Add(editor::GenericRedoCommand, Invariant("Redo"), Invariant("Redo"),
                    {.primary = {.key = input::Key::Y, .control = true}, .secondary = {}}));
    REQUIRE(set.Add(editor::GenericDeleteCommand, Invariant("Delete"), Invariant("Delete"),
                    {.primary = {.key = input::Key::Delete}, .secondary = {}}));
    auto list =
        SharedPtr<ui::CommandList>::TryMake(scene.allocator, scene.allocator, set, bindings);
    REQUIRE(list);
    const auto count = [](int& value) noexcept {
        return ui::CommandAction{
            .execute = Delegate<void()>::CreateLambda([&value]() noexcept { ++value; })};
    };
    REQUIRE(list.Value()->Map(editor::GenericUndoCommand, count(undos)));
    REQUIRE(list.Value()->Map(editor::GenericRedoCommand, count(redos)));
    REQUIRE(list.Value()->Map(editor::GenericDeleteCommand, count(deletes)));
    REQUIRE(scene.app.AddWindowCommands(list.Value()));
    REQUIRE(OpenFloatWindow(scene));
    editor::CurvePane* pane = scene.WindowPane();
    REQUIRE(pane != nullptr);

    ui::Application& window = scene.windows->app;
    const auto press = [&window](input::Key key, bool control) noexcept {
        const auto route = [&window](const input::InputEvent& event) noexcept {
            return window.RouteKey(0, event).IsOk();
        };
        return (!control || route(input::InputEvent::KeyDown(input::Key::LeftControl))) &&
               route(input::InputEvent::KeyDown(key)) && route(input::InputEvent::KeyUp(key)) &&
               (!control || route(input::InputEvent::KeyUp(input::Key::LeftControl)));
    };
    REQUIRE(press(input::Key::Z, true) && press(input::Key::Y, true));
    CHECK(undos == 1 && redos == 1);
    // 고른 키가 없는 Delete는 연 창의 Actor를 지우지 않는다. 고른 키는 지운다.
    REQUIRE(press(input::Key::Delete, false));
    CHECK(deletes == 0 && scene.Keys().Size() == 3);
    const Vec2 key = scene.At(*pane->View(), 0.5, 0.5);
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Down, key));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Up, key));
    REQUIRE(press(input::Key::Delete, false));
    CHECK(deletes == 0 && scene.Keys().Size() == 2);
    scene.app.RemoveWindowCommands(*list.Value());
}

// 격자가 칸을 버려도 창은 남는다. 다시 보인 칸은 같은 곡선과 보던 범위를 본다.
TEST(EditorCurves_WindowOutlivesTheCell) {
    CurveCellScene scene("CurveWindowOutlive", "CurveWindowOutliveEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    REQUIRE(OpenFloatWindow(scene));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const editor::CurveCellSource* const source = &cell->SourceAt(0);
    REQUIRE(cell->View()->SetView({-1.0, 3.0}, {-1.0, 2.0}));

    const uint64 category = scene.view->FindField(CurvesCategory).Key();
    REQUIRE(scene.view->Grid()->SetExpanded(category, false));
    REQUIRE(scene.StepBoth() && scene.StepBoth());
    CHECK(scene.Cell(FloatCell) == nullptr);
    REQUIRE(scene.windows->IsOpen());
    editor::CurvePane* pane = scene.WindowPane();
    REQUIRE(pane != nullptr);
    const usize before = scene.Undos();
    REQUIRE(pane->View()->AddKey(pane->CurveAt(0), 0.25));
    REQUIRE(scene.StepBoth());
    CHECK(scene.Undos() == before + 1 && scene.Keys().Size() == 4);

    REQUIRE(scene.view->Grid()->SetExpanded(category, true));
    REQUIRE(scene.StepBoth() && scene.StepBoth());
    cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    CHECK(&cell->SourceAt(0) == source && source->curve.KeyCount() == 4);
    CHECK(cell->View()->Space().Time().min == -1.0 && cell->View()->Space().Time().max == 3.0);
    CHECK(scene.windows->opened == 1 && scene.windows->IsOpen());
}

// 같은 대상으로 다시 지으면 남고, 고칠 인라인 곡선이 없어지면 닫힌다.
TEST(EditorCurves_WindowClosesWithTheInlineCurve) {
    CurveCellScene scene("CurveWindowClose", "CurveWindowCloseEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.SetRamp(0.2f) && scene.Open());
    REQUIRE(OpenFloatWindow(scene));
    REQUIRE(scene.view->SetTargets(scene.shown));
    REQUIRE(scene.StepBoth());
    CHECK(scene.windows->IsOpen());

    REQUIRE(scene.SetExternal(scene.ramp));
    CHECK(!scene.windows->IsOpen());
    REQUIRE(scene.SetExternal({}));

    REQUIRE(OpenFloatWindow(scene));
    const editor::InspectorTargets shown = scene.shown;
    REQUIRE(scene.view->SetTargets({}));
    REQUIRE(scene.Step());
    CHECK(!scene.windows->IsOpen());

    REQUIRE(scene.view->SetTargets(shown));
    REQUIRE(scene.Step() && scene.Step());
    REQUIRE(OpenFloatWindow(scene));
    scene.view->ForgetDocument();
    CHECK(!scene.windows->IsOpen());
}

// 읽기 전용이 되면 창은 남고 고치지 못한다.
TEST(EditorCurves_WindowTurnsReadOnly) {
    CurveCellScene scene("CurveWindowLock", "CurveWindowLockEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    REQUIRE(OpenFloatWindow(scene));
    editor::InspectorTargets locked = scene.shown;
    locked.commands = nullptr;
    REQUIRE(scene.view->SetTargets(locked));
    REQUIRE(scene.StepBoth() && scene.StepBoth());
    REQUIRE(scene.windows->IsOpen());
    editor::CurvePane* pane = scene.WindowPane();
    REQUIRE(pane != nullptr);
    const ui::CurveView& curves = *pane->View();
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Down, scene.At(curves, 0.5, 0.5)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Move, scene.At(curves, 0.6, 0.8)));
    REQUIRE(scene.SendToWindow(ui::PointerEventType::Up, scene.At(curves, 0.6, 0.8)));
    CHECK(scene.Keys()[Middle].time == 0.5f && scene.Keys()[Middle].value == 0.5f);
    CHECK(curves.HitTest(scene.At(curves, 0.5, 0.5)).IsKey());
}

// 외부 곡선을 두 번 누르면 그 에셋의 편집기를 연다.
TEST(EditorCurves_DoubleClickOpensTheExternalAsset) {
    CurveCellScene scene("CurveWindowExternal", "CurveWindowExternalEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.SetRamp(0.2f) && scene.Save(RampId) &&
            scene.Open());
    editor::AssetKindRegistry kinds(scene.allocator);
    AssetId opened{};
    auto token =
        kinds.Register({.type = GeneratedType<FloatCurveAsset>::Id(),
                        .displayName = Invariant("Curve Float"),
                        .open = editor::AssetOpener::CreateLambda([&opened](AssetId id) noexcept {
                            opened = id;
                            return Result<void>::Success();
                        })});
    REQUIRE(token);
    scene.view->SetAssetContext({.assets = &scene.assets.session, .kinds = &kinds});
    REQUIRE(scene.SetExternal(scene.ramp));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    REQUIRE(scene.DoubleClick(scene.At(*cell, 0.25, 0.8)));
    CHECK(opened == FixedId(RampId));
    CHECK(scene.windows->opened == 0);
    scene.Close();
}

} // namespace curve_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
