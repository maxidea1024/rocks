#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellScene.h"

#include <Base/InitializerList.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>

// 색 원천의 그라데이션 시험이다(Docs/Design/RocksStrata 29.8절 ST6d23 CC4 — 창 없이): 처음 보기,
// 메뉴로 켜고 끄기, 시간 맞춤, 정지점 편집과 되돌리기, 두 번 누르기.
namespace curve_gradient_tests_file {

using namespace rocks;
using namespace rocks::curve_cell_test;

namespace {

constexpr uint64 TintId = 8311;

bool FillColor(CurveCellScene& scene, Span<const float> times) noexcept {
    return scene.Edit<CurveSourceHolder>(scene.holder, [times](CurveSourceHolder& value) noexcept {
        for (TangentCurve* curve :
             {&value.colorSource.r, &value.colorSource.g, &value.colorSource.b}) {
            for (const float time : times) {
                if (!curve->TryAddKey(time, 0.5f)) {
                    return false;
                }
            }
        }

        return true;
    });
}

bool SameTimes(const Interval<double>& shown, double min, double max) noexcept {
    return Near(shown.min, min, 1e-5) && Near(shown.max, max, 1e-5);
}

void CollectRows(ui::Element& element, Array<ui::MenuRow*>& rows) noexcept {
    if (auto* row = ui::ElementCast<ui::MenuRow>(&element)) {
        CHECK(rows.TryPushBack(row));
        return;
    }

    for (usize child = 0; child < element.ChildCount(); ++child) {
        CollectRows(*element.ChildAt(child), rows);
    }
}

ui::MenuRow* FindRow(const Array<ui::MenuRow*>& rows, StringView label) noexcept {
    for (ui::MenuRow* row : rows) {
        if (row->LabelText() == label) {
            return row;
        }
    }

    return nullptr;
}

} // namespace

// 처음에는 그라데이션만 보인다. 켜고 끈 것은 칸을 다시 만들어도 남는다.
TEST(EditorCurves_ColorCellStartsWithTheGradient) {
    CurveCellScene scene("CurveGradientStart", "CurveGradientStartEngine");
    REQUIRE(scene.ready && scene.Open());
    CHECK(!scene.Cell(FloatCell)->Pane()->Gradient());
    CurveCell* cell = scene.Cell(ColorCell);
    REQUIRE(cell != nullptr);
    editor::CurvePane* pane = cell->Pane().Get();
    REQUIRE(pane->Gradient());
    CHECK(pane->ShowsGradient() && !pane->ShowsCurveView());
    CHECK(pane->GetGeometry().size.y == 75.0f);

    // 마지막 하나는 끌 수 없다.
    pane->ToggleGradient();
    CHECK(pane->ShowsGradient());
    pane->ToggleCurveView();
    REQUIRE(scene.Step() && scene.Step());
    CHECK(pane->ShowsGradient() && pane->ShowsCurveView());
    CHECK(pane->GetGeometry().size.y == 225.0f);
    CHECK(pane->View()->GetGeometry().size.y == 150.0f);
    // 곡선이 위다.
    CHECK(pane->View()->GetGeometry().render.Apply({}).y <
          pane->Gradient()->GetGeometry().render.Apply({}).y);
    pane->ToggleGradient();
    CHECK(!pane->ShowsGradient());
    pane->ToggleCurveView();
    CHECK(pane->ShowsCurveView());

    REQUIRE(scene.view->SetTargets(scene.shown));
    REQUIRE(scene.Step() && scene.Step());
    cell = scene.Cell(ColorCell);
    REQUIRE(cell != nullptr);
    CHECK(!cell->Pane()->ShowsGradient() && cell->Pane()->ShowsCurveView());
}

// 두 화면의 오른쪽 클릭 메뉴에서 켜고 끈다.
TEST(EditorCurves_CurveActionsMenuTogglesTheViews) {
    CurveCellScene scene("CurveGradientMenu", "CurveGradientMenuEngine");
    REQUIRE(scene.ready && scene.Open());
    auto host = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(host);
    // 메뉴가 붙을 층이 있어야 한다.
    scene.app.SetRoot({});
    REQUIRE(host.Value()->TryAddChild(scene.view));
    scene.app.SetRoot(host.Value());
    REQUIRE(scene.Step() && scene.Step());
    CurveCell* cell = scene.Cell(ColorCell);
    REQUIRE(cell != nullptr);
    editor::CurvePane* pane = cell->Pane().Get();
    const auto open = [&scene](const ui::Element& element, Array<ui::MenuRow*>& rows) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        rows.Clear();
        return scene.Send(ui::PointerEventType::Down, at, input::MouseButton::Right) &&
               scene.Send(ui::PointerEventType::Up, at, input::MouseButton::Right) && scene.Step();
    };
    Array<ui::MenuRow*> rows(scene.allocator);
    REQUIRE(open(*pane->Gradient(), rows));
    REQUIRE(pane->Gradient()->ContextMenuContent() != nullptr);
    CollectRows(*pane->Gradient()->ContextMenuContent(), rows);
    ui::MenuRow* curves = FindRow(rows, "Show Curves");
    ui::MenuRow* gradient = FindRow(rows, "Show Gradient");
    REQUIRE(curves != nullptr && gradient != nullptr);
    CHECK(curves->IsEnabled() && !gradient->IsEnabled());
    REQUIRE(scene.Click(*curves));
    CHECK(pane->ShowsCurveView());

    REQUIRE(open(*pane->View(), rows));
    REQUIRE(pane->View()->ContextMenuContent() != nullptr);
    CollectRows(*pane->View()->ContextMenuContent(), rows);
    gradient = FindRow(rows, "Show Gradient");
    REQUIRE(gradient != nullptr && FindRow(rows, "Show Curves") != nullptr);
    CHECK(gradient->IsEnabled());
    REQUIRE(scene.Click(*gradient));
    CHECK(!pane->ShowsGradient() && pane->ShowsCurveView());
    scene.app.SetRoot({});
}

// 곡선이 꺼져 있으면 키에 맞추고, 켜져 있으면 곡선 화면과 같은 시간이다.
TEST(EditorCurves_GradientTimeFollowsTheKeys) {
    struct Case {
        Span<const float> times;
        double min = 0;
        double max = 0;
    };

    const float two[] = {2.0f, 4.0f};
    const float one[] = {3.0f};
    const Case cases[] = {{{}, 0.0, 1.0}, {two, 1.8, 4.2}, {one, 3.0, 4.0}};
    for (const Case& test : cases) {
        CurveCellScene scene("CurveGradientTime", "CurveGradientTimeEngine");
        REQUIRE(scene.ready && FillColor(scene, test.times) && scene.Open());
        CurveCell* cell = scene.Cell(ColorCell);
        REQUIRE(cell != nullptr);
        editor::CurvePane* pane = cell->Pane().Get();
        CHECK(SameTimes(pane->Gradient()->TimeRange(), test.min, test.max));

        pane->ToggleCurveView();
        REQUIRE(scene.Step() && scene.Step());
        REQUIRE(pane->View()->SetView({-2.0, 6.0}, {0.0, 1.0}));
        CHECK(SameTimes(pane->Gradient()->TimeRange(), -2.0, 6.0));
        pane->ToggleCurveView();
        CHECK(SameTimes(pane->Gradient()->TimeRange(), test.min, test.max));
    }
}

// 밖에서 더한 키가 보이는 시간을 벗어나면 다시 맞춘다. 안에 있으면 그대로다.
TEST(EditorCurves_GradientTimeGrowsForNewKeys) {
    CurveCellScene scene("CurveGradientGrow", "CurveGradientGrowEngine");
    const float times[] = {0.0f, 1.0f};
    REQUIRE(scene.ready && FillColor(scene, times) && scene.Open());
    CurveCell* cell = scene.Cell(ColorCell);
    REQUIRE(cell != nullptr);
    editor::CurvePane* pane = cell->Pane().Get();
    ui::GradientEditor& gradient = *pane->Gradient();
    REQUIRE(gradient.AddStop(ui::GradientStopKind::Color, 0.5));
    REQUIRE(scene.Step());
    CHECK(SameTimes(gradient.TimeRange(), -0.1, 1.1));
    // 시간 칸에 넣은 값은 막대 밖일 수 있다.
    REQUIRE(gradient.SetSelectedTime(3.0));
    REQUIRE(scene.Step());
    CHECK(SameTimes(gradient.TimeRange(), -0.3, 3.3));
    REQUIRE(scene.Undo());
    CHECK(scene.Stored(scene.holder).colorSource.r.Keys()[1].time == 0.5f);
}

// 정지점 하나를 끌면 세 성분이 함께 옮겨지고 되돌리기는 하나다.
TEST(EditorCurves_GradientStopDragIsOneUndo) {
    CurveCellScene scene("CurveGradientDrag", "CurveGradientDragEngine");
    const float times[] = {0.0f, 0.5f, 1.0f};
    REQUIRE(scene.ready && FillColor(scene, times) && scene.Open());
    CurveCell* cell = scene.Cell(ColorCell);
    REQUIRE(cell != nullptr);
    ui::GradientEditor& gradient = *cell->Pane()->Gradient();
    REQUIRE(gradient.Stops(ui::GradientStopKind::Color).Size() == 3);
    const Vec2 from = gradient.StopPosition(gradient.Stops(ui::GradientStopKind::Color)[1]);
    const Vec2 to{from.x + 30, from.y};
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, from));
    REQUIRE(scene.Send(ui::PointerEventType::Move, {from.x + 15, from.y}));
    REQUIRE(scene.Send(ui::PointerEventType::Move, to));
    REQUIRE(scene.Send(ui::PointerEventType::Up, to));
    const auto middle = [](const TangentCurve& curve) noexcept {
        return curve.Keys()[Middle].time;
    };
    const ColorCurveSource& stored = scene.Stored(scene.holder).colorSource;
    REQUIRE(stored.r.KeyCount() == 3);
    CHECK(middle(stored.r) > 0.5f && middle(stored.g) == middle(stored.r) &&
          middle(stored.b) == middle(stored.r));
    CHECK(scene.Undos() == before + 1 && scene.document->History().Depth() == 0);
    REQUIRE(scene.Undo());
    const ColorCurveSource& restored = scene.Stored(scene.holder).colorSource;
    CHECK(middle(restored.r) == 0.5f && middle(restored.g) == 0.5f && middle(restored.b) == 0.5f);
}

// 정지점을 두 번 누르면 색 고르기이고, 막대를 두 번 누르면 창이다.
TEST(EditorCurves_GradientDoubleClick) {
    CurveCellScene scene("CurveGradientDouble", "CurveGradientDoubleEngine");
    const float times[] = {0.0f, 0.5f, 1.0f};
    REQUIRE(scene.ready && FillColor(scene, times) && scene.Open());
    auto host = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(host);
    scene.app.SetRoot({});
    REQUIRE(host.Value()->TryAddChild(scene.view));
    scene.app.SetRoot(host.Value());
    REQUIRE(scene.Step() && scene.Step());
    CurveCell* cell = scene.Cell(ColorCell);
    REQUIRE(cell != nullptr);
    ui::GradientEditor& gradient = *cell->Pane()->Gradient();
    const Vec2 stop = gradient.StopPosition(gradient.Stops(ui::GradientStopKind::Color)[1]);
    REQUIRE(scene.DoubleClick(stop));
    CHECK(gradient.Picker() != nullptr && scene.windows->opened == 0);
    REQUIRE(scene.Press(input::Key::Escape));

    const ui::Geometry& bar = gradient.GetGeometry();
    REQUIRE(scene.DoubleClick(bar.render.Apply(bar.size * 0.5f)));
    CHECK(scene.windows->opened == 1);
    CHECK(scene.Stored(scene.holder).colorSource.r.KeyCount() == 3);
    scene.app.SetRoot({});
}

// 고칠 수 없는 정지점에는 색 고르기가 없다. 두 번 누르면 막대와 같이 창이나 에셋 편집기를 연다.
TEST(EditorCurves_GradientDoubleClickOnALockedStop) {
    CurveCellScene scene("CurveGradientLocked", "CurveGradientLockedEngine");
    const float times[] = {0.0f, 0.5f, 1.0f};
    REQUIRE(scene.ready && FillColor(scene, times) &&
            scene.Create("/Game/Tint", GeneratedType<ColorCurveAsset>::Id(), TintId));
    const ObjectHandle tint = RepresentativeOf(scene.Packages(), TintId);
    REQUIRE(scene.Edit<ColorCurveAsset>(tint, [](ColorCurveAsset& asset) noexcept {
        return FillKeys(asset.MutableChannel(0), 0.5f) && FillKeys(asset.MutableChannel(1), 0.5f) &&
               FillKeys(asset.MutableChannel(2), 0.5f);
    }));
    const auto press = [&scene]() noexcept {
        CurveCell* cell = scene.Cell(ColorCell);
        if (cell == nullptr) {
            return false;
        }

        ui::GradientEditor& gradient = *cell->Pane()->Gradient();
        const auto stops = gradient.Stops(ui::GradientStopKind::Color);
        return stops.Size() == 3 && scene.DoubleClick(gradient.StopPosition(stops[Middle])) &&
               gradient.Picker() == nullptr;
    };
    REQUIRE(scene.Open({}, false));
    REQUIRE(press());
    CHECK(scene.windows->opened == 1);

    editor::AssetKindRegistry kinds(scene.allocator);
    AssetId opened{};
    auto token =
        kinds.Register({.type = GeneratedType<ColorCurveAsset>::Id(),
                        .displayName = Invariant("Curve Color"),
                        .open = editor::AssetOpener::CreateLambda([&opened](AssetId id) noexcept {
                            opened = id;
                            return Result<void>::Success();
                        })});
    REQUIRE(token && scene.Open());
    scene.view->SetAssetContext({.assets = &scene.assets.session, .kinds = &kinds});
    auto set = scene.view->FindField(ColorRow).Child("asset").SetReference(tint);
    REQUIRE(set && set.Value().IsSuccess() && scene.Step() && scene.Step());
    REQUIRE(press());
    CHECK(opened == FixedId(TintId) && scene.windows->opened == 1);
    scene.app.SetRoot({});
    scene.view.Reset();
}

} // namespace curve_gradient_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
