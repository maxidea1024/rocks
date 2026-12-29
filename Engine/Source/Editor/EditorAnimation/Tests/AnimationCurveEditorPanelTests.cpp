#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionWindow.h"
#include "../Private/Curves/AnimationCurveEditorCurve.h"
#include "../Private/Curves/AnimationCurveEditorList.h"
#include "../Private/Curves/AnimationCurveEditorPanel.h"
#include "AnimationCompositionPreviewTestBench.h"
#include "AnimationCurveTestSupport.h"

#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TimeRuler.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Curve Editor 탭의 시험이다(Docs/Design/AnimationComposition 13.16.9·13.16.11절).
namespace animation_curve_editor_panel_tests {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_curve_test_support;

constexpr Vec2 PanelSize{900, 500};

// CurveBench의 커브를 보이는 패널이다. 커브 Blend(0.5초에 0, 1.5초에 0.5)를 더해 둔다.
struct PanelBench : CurveBench {
    PanelBench() noexcept {
        ready = ready && MakePanel();
    }

    ~PanelBench() noexcept {
        ReleasePanel();
    }

    bool MakePanel() noexcept {
        const bool added =
            curveEditing
                .Edit("Add",
                      AnimationCurveEdit::CreateLambda(
                          [this](AnimationCurveDraft& draft) noexcept { return AddBlend(draft); }))
                .IsOk();
        auto made =
            SharedPtr<AnimationCurveEditorPanel>::TryMake(screen.allocator, screen.allocator);
        auto madeRuler = view->MakeRuler();
        if (!added || !made || !madeRuler) {
            return false;
        }

        panel = made.Value();
        ruler = madeRuler.Value();
        steps = Steps();
        screen.size = PanelSize;
        return panel->Build({.shaper = screen.MakeShaper(),
                             .platform = BlendWindowBench::Clipboard(),
                             .editing = &curveEditing,
                             .scale = view->SharedScale(),
                             .ruler = ruler}) &&
               screen.SetRoot(panel->Element());
    }

    Result<void> AddBlend(AnimationCurveDraft& draft) noexcept {
        TangentCurve keys(screen.allocator);
        auto id = draft.AddCurve(assets.N("Blend"), false);
        auto done = id ? Result<void>::Success() : Result<void>::Failure(id.Error());
        done = done && keys.TryAddKey(0.5f, 0.0f).IsOk() && keys.TryAddKey(1.5f, 0.5f).IsOk()
                   ? draft.SetCurve(draft.CurveCount() - 1, keys)
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
        return done;
    }

    void ReleasePanel() noexcept {
        if (panel) {
            panel->Release();
        }
    }

    // 프레임 하나가 지난 것과 같다.
    bool Frame() noexcept {
        if (!Refresh()) {
            return false;
        }

        panel->Update();
        return screen.Paint();
    }

    bool Show(uint32 number) noexcept {
        panel->Show(number);
        return Frame();
    }

    ui::CurveView& Keys() const noexcept {
        return *panel->View();
    }

    // time초, value에 있는 점의 창 좌표다.
    Vec2 KeyAt(double time, double value) const noexcept {
        return Keys().GetGeometry().render.Apply(Keys().Space().ToPixel(time, value));
    }

    // number의 커브의 index번째 키를 고른다.
    bool SelectKey(uint32 number, usize index, ui::SelectMode mode) noexcept {
        AnimationCurveEditorCurve* const curve = panel->FindCurve(number);
        Array<ui::CurveKeyView> keys(screen.allocator);
        return curve != nullptr && curve->Source().ReadKeys(keys) && index < keys.Size() &&
               Keys().Select({curve->shown, keys[index].handle}, mode) && screen.Paint();
    }

    // 고른 키를 잡아 끈다. 놓지 않는다.
    bool StartDrag(Vec2 from, Vec2 to) noexcept {
        return screen.Down(from) && screen.MoveTo(from + (to - from) * 0.5f) && screen.MoveTo(to) &&
               Keys().IsDraggingKeys();
    }

    // 에셋에 있는 커브의 키다.
    const TangentCurveKey& Stored(uint32 curve, usize key) noexcept {
        (void)curveEditing.Revision();
        return curveEditing.Stored().Curve(curve)->curve.Keys()[key];
    }

    const TangentCurveKey& Drawn(uint32 curve, usize key) noexcept {
        (void)curveEditing.Revision();
        return curveEditing.Draft().Curve(curve)->curve.Keys()[key];
    }

    const TangentCurveKey& Copied(uint32 number, usize key) const noexcept {
        return panel->FindCurve(number)->Copy().Keys()[key];
    }

    bool EditCurves(StringView title, AnimationCurveEdit&& edit) noexcept {
        return curveEditing.Edit(title, edit).IsOk() && Frame();
    }

    SharedPtr<AnimationCurveEditorPanel> panel;
    SharedPtr<ui::TimeRuler> ruler;
};

constexpr uint32 Speed = 0;
constexpr uint32 Glow = 1;
constexpr uint32 Blend = 2;

// ---- 목록 ----

TEST(EditorAnimation_CurveEditorShowsCurves) {
    PanelBench bench;
    REQUIRE(bench.ready);
    AnimationCurveEditorPanel& panel = *bench.panel;
    CHECK(panel.IsHintShown() && panel.CurveCount() == 0 && bench.Keys().CurveCount() == 0);

    // 메타데이터와 없는 커브는 열지 않는다.
    REQUIRE(bench.Show(bench.Number(Glow)) && bench.Show(9999));
    CHECK(panel.CurveCount() == 0 && panel.IsHintShown());

    const uint32 speed = bench.Number(Speed);
    const uint32 blend = bench.Number(Blend);
    REQUIRE(bench.Show(speed));
    CHECK(panel.CurveCount() == 1 && bench.Keys().CurveCount() == 1 && !panel.IsHintShown());
    CHECK(panel.List()->IsSelected(speed));
    // 값 축은 커브에 맞는다.
    const ui::CurveSpace& space = bench.Keys().Space();
    CHECK(space.ToPixel(2.0, 1.0).y >= 0.0f &&
          space.ToPixel(0.0, 0.0).y <= bench.Keys().GetGeometry().size.y);

    // 앞서 고른 것과 겹쳐 본다. 다시 열어도 하나다.
    REQUIRE(bench.Show(blend) && bench.Show(speed));
    CHECK(panel.CurveCount() == 2 && bench.Keys().CurveCount() == 2);
    CHECK(panel.List()->IsSelected(speed) && panel.List()->IsSelected(blend));
    CHECK(bench.Steps() == bench.steps);
}

// 목록에서 고른 것만 보인다. Stop Editing은 목록에서만 뺀다.
TEST(EditorAnimation_CurveEditorList) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    const uint32 blend = bench.Number(Blend);
    REQUIRE(bench.Show(speed) && bench.Show(blend));
    AnimationCurveEditorPanel& panel = *bench.panel;
    ui::ListView& list = *panel.List()->List();
    REQUIRE(list.RowCount() == 2);
    const auto rowAt = [&list](usize row) noexcept {
        const ui::Geometry& geometry = list.ChildAt(row)->GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    };

    REQUIRE(bench.screen.Click(rowAt(0)));
    CHECK(panel.List()->IsSelected(speed) && !panel.List()->IsSelected(blend));
    CHECK(panel.CurveCount() == 2 && bench.Keys().CurveCount() == 1);
    // 값 축을 보이는 커브에 다시 맞춘다. Speed는 0에서 1까지다.
    const Interval<double>& values = bench.Keys().Space().Value();
    CHECK(values.min <= 0.0 && values.max >= 1.0);

    // 고르지 않은 줄의 오른쪽 클릭은 그 줄을 고른다.
    REQUIRE(bench.screen.Click(rowAt(1), input::MouseButton::Right));
    CHECK(panel.List()->IsSelected(blend) && !panel.List()->IsSelected(speed));
    REQUIRE(panel.List()->Menu()->IsOpen() && bench.screen.Paint());
    ui::MenuRow* const stop =
        BlendWindowBench::FindRow(panel.List()->Menu()->MenuContent(), "Stop Editing");
    REQUIRE(stop != nullptr && stop->IsEnabled());
    stop->Invoke();
    REQUIRE(bench.Frame());
    CHECK(panel.CurveCount() == 1 && panel.FindCurve(blend) == nullptr);
    // 남은 커브는 고르지 않은 채라 보이지 않는다.
    CHECK(bench.Keys().CurveCount() == 0 && panel.IsHintShown());
    CHECK(bench.Curves().CurveCount() == 3 && bench.Steps() == bench.steps);
}

// ---- 고치기 ----

// 두 커브의 키를 함께 옮기면 한 단계다. 끄는 동안에는 초안에만 보인다.
TEST(EditorAnimation_CurveEditorDragsKeysOfTwoCurves) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    const uint32 blend = bench.Number(Blend);
    REQUIRE(bench.Show(speed) && bench.Show(blend));
    REQUIRE(bench.SelectKey(speed, 1, ui::SelectMode::Replace) &&
            bench.SelectKey(blend, 1, ui::SelectMode::Add));
    const Vec2 to = bench.KeyAt(2.25, 0.75);
    REQUIRE(bench.StartDrag(bench.KeyAt(2.0, 1.0), to));
    CHECK(bench.curveEditing.IsEditing());
    CHECK(Near(bench.Stored(Speed, 1).time, 2.0) && Near(bench.Stored(Blend, 1).value, 0.5));
    CHECK(Near(bench.Drawn(Speed, 1).time, 2.25, 0.05) &&
          Near(bench.Drawn(Speed, 1).value, 0.75, 0.02));
    CHECK(Near(bench.Drawn(Blend, 1).time, 1.75, 0.05) &&
          Near(bench.Drawn(Blend, 1).value, 0.25, 0.02));

    // 끄는 동안의 프레임은 사본을 되돌리지 않는다.
    REQUIRE(bench.Frame() && bench.Keys().IsDraggingKeys());
    CHECK(Near(bench.Copied(speed, 1).value, 0.75, 0.02));
    REQUIRE(bench.screen.Up(to) && bench.Frame());
    CHECK(!bench.curveEditing.IsEditing() && bench.Steps() == bench.steps + 1);
    CHECK(Near(bench.Stored(Speed, 1).value, 0.75, 0.02) &&
          Near(bench.Stored(Blend, 1).value, 0.25, 0.02));
    CHECK(bench.Copied(speed, 1).value == bench.Stored(Speed, 1).value);
    // 손대지 않은 키와 커브는 그대로다.
    CHECK(bench.Stored(Speed, 0).value == 0.0f && bench.Curves().Curve(Glow)->metadata);

    REQUIRE(bench.Undo() && bench.Frame());
    CHECK(Near(bench.Copied(speed, 1).value, 1.0) && Near(bench.Copied(blend, 1).value, 0.5));
}

TEST(EditorAnimation_CurveEditorCancelsADrag) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    REQUIRE(bench.Show(speed));
    const Vec2 to = bench.KeyAt(1.5, 0.5);
    REQUIRE(bench.StartDrag(bench.KeyAt(2.0, 1.0), to));
    REQUIRE(bench.screen.Key(input::Key::Escape) && bench.screen.Key(input::Key::Escape, false));
    CHECK(!bench.curveEditing.IsEditing());
    REQUIRE(bench.screen.Up(to) && bench.Frame());
    CHECK(Near(bench.Copied(speed, 1).value, 1.0) && Near(bench.Drawn(Speed, 1).value, 1.0));
    CHECK(bench.Steps() == bench.steps);

    // 끄는 중에 놓아도 취소된다.
    REQUIRE(bench.StartDrag(bench.KeyAt(2.0, 1.0), to));
    bench.panel->Release();
    CHECK(!bench.curveEditing.IsEditing() && bench.Steps() == bench.steps);
    CHECK(Near(bench.Drawn(Speed, 1).value, 1.0) && bench.Keys().CurveCount() == 0);
    REQUIRE(bench.screen.Up(to));
}

// 키는 0초와 길이 사이에 머문다.
TEST(EditorAnimation_CurveEditorKeepsKeysInTheLength) {
    PanelBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show(bench.Number(Speed)));
    const Vec2 to = bench.KeyAt(9.0, 1.0);
    REQUIRE(bench.StartDrag(bench.KeyAt(2.0, 1.0), to) && bench.screen.Up(to));
    CHECK(bench.Stored(Speed, 1).time <= 2.5f && bench.Stored(Speed, 1).time > 2.4f);
}

TEST(EditorAnimation_CurveEditorReadOnly) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    REQUIRE(bench.Show(speed));
    bench.assets.document->SetReadOnly(true);
    REQUIRE(bench.Frame());
    CHECK(bench.panel->FindCurve(speed)->Source().IsReadOnly());
    CHECK(!bench.StartDrag(bench.KeyAt(2.0, 1.0), bench.KeyAt(1.5, 0.5)));
    REQUIRE(bench.screen.Up(bench.KeyAt(1.5, 0.5)));
    CHECK(Near(bench.Copied(speed, 1).value, 1.0) && bench.Steps() == bench.steps);
    bench.assets.document->SetReadOnly(false);
    REQUIRE(bench.Frame());
    CHECK(!bench.panel->FindCurve(speed)->Source().IsReadOnly());
}

// 다른 화면이 묶음을 열고 있으면 쓰지 않고, 놓으면 사본이 돌아온다.
TEST(EditorAnimation_CurveEditorWaitsForAnotherEdit) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    REQUIRE(bench.Show(speed));
    REQUIRE(bench.assets.edits.BeginEdit());
    const Vec2 to = bench.KeyAt(1.5, 0.5);
    if (bench.StartDrag(bench.KeyAt(2.0, 1.0), to)) {
        CHECK(Near(bench.Drawn(Speed, 1).value, 1.0));
    }

    REQUIRE(bench.screen.Up(to));
    // 남의 묶음은 그대로다.
    CHECK(bench.assets.edits.IsEditing());
    bench.assets.edits.EndEdit(false);
    REQUIRE(bench.Frame());
    CHECK(Near(bench.Copied(speed, 1).value, 1.0) && bench.Steps() == bench.steps);
}

// 끄는 동안 에셋이 바뀌면 쓰지 않고 새 값을 보인다.
TEST(EditorAnimation_CurveEditorDropsStaleDrags) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    REQUIRE(bench.Show(speed));
    const Vec2 to = bench.KeyAt(1.5, 0.5);
    REQUIRE(bench.StartDrag(bench.KeyAt(2.0, 1.0), to));
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.curves[Speed].curve.Reset();
        return composition.curves[Speed].curve.TryAddKey(1.0f, 0.25f).IsOk();
    }));
    REQUIRE(bench.screen.Up(to) && bench.Frame());
    CHECK(bench.Steps() == bench.steps && bench.panel->FindCurve(speed)->Copy().Keys().Size() == 1);
    CHECK(Near(bench.Copied(speed, 0).value, 0.25));
}

// ---- 밖에서 바뀐 것 ----

TEST(EditorAnimation_CurveEditorFollowsTheAsset) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    const uint32 blend = bench.Number(Blend);
    REQUIRE(bench.Show(speed) && bench.Show(blend));

    // 이름을 바꿔도 이어진다.
    REQUIRE(bench.EditCurves(
        "Rename", AnimationCurveEdit::CreateLambda([&bench](AnimationCurveDraft& draft) noexcept {
            return draft.RenameCurve(Speed, bench.assets.N("Pace"));
        })));
    AnimationCurveEditorCurve* const renamed = bench.panel->FindCurve(speed);
    REQUIRE(renamed != nullptr && renamed->shown != ui::CurveId::None);
    CHECK(ShowsAs(renamed->Name(), "Pace") && bench.panel->List()->IsSelected(speed));

    // 메타데이터가 되면 빠지고, 되돌려도 다시 열지 않는다.
    REQUIRE(bench.EditCurves(
        "Convert", AnimationCurveEdit::CreateLambda([](AnimationCurveDraft& draft) noexcept {
            return draft.SetMetadata(Speed, true);
        })));
    CHECK(bench.panel->FindCurve(speed) == nullptr && bench.Keys().CurveCount() == 1);
    REQUIRE(bench.Undo() && bench.Frame());
    CHECK(bench.panel->CurveCount() == 1);

    // 지우면 안내가 돌아온다.
    REQUIRE(bench.EditCurves(
        "Remove", AnimationCurveEdit::CreateLambda([](AnimationCurveDraft& draft) noexcept {
            return draft.RemoveCurves(Span<const uint32>(&Blend, 1));
        })));
    CHECK(bench.panel->CurveCount() == 0 && bench.panel->IsHintShown());
}

// 고른 키는 다른 커브가 바뀌어도 남는다.
TEST(EditorAnimation_CurveEditorKeepsTheSelectedKeys) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    REQUIRE(bench.Show(speed) && bench.SelectKey(speed, 1, ui::SelectMode::Replace));
    REQUIRE(bench.EditCurves(
        "Rename", AnimationCurveEdit::CreateLambda([&bench](AnimationCurveDraft& draft) noexcept {
            return draft.RenameCurve(Blend, bench.assets.N("Mix"));
        })));
    CHECK(bench.Keys().Selection().Size() == 1);
}

// ---- 놓기와 창 ----

TEST(EditorAnimation_CurveEditorAfterRelease) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 speed = bench.Number(Speed);
    REQUIRE(bench.Show(speed));
    bench.panel->Release();
    bench.panel->Release();
    bench.panel->Show(speed);
    bench.panel->Update();
    CHECK(bench.panel->CurveCount() == 0 && bench.Keys().CurveCount() == 0);
    REQUIRE(bench.screen.Paint());
    CHECK(bench.screen.Click(bench.KeyAt(1.0, 0.5)) && bench.Steps() == bench.steps);
}

TEST(EditorAnimation_CurveEditorBuildErrors) {
    PanelBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.panel->Build({}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.panel
              ->Build({.shaper = bench.screen.MakeShaper(),
                       .editing = &bench.curveEditing,
                       .scale = bench.view->SharedScale(),
                       .ruler = bench.ruler})
              .Error() == ErrorCode::AlreadyExists);
    // 짓지 못한 패널도 놓을 수 있다.
    auto empty = SharedPtr<AnimationCurveEditorPanel>::TryMake(bench.screen.allocator,
                                                               bench.screen.allocator);
    REQUIRE(empty && !empty.Value()->Build({}));
    empty.Value()->Show(bench.Number(Speed));
    empty.Value()->Update();
    empty.Value()->Release();
    CHECK(!empty.Value()->Element());
}

// 눈금 줄을 긁으면 타임라인의 시간이 간다.
TEST(EditorAnimation_CurveEditorRulerScrubsTheTimeline) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const ui::Geometry& geometry = bench.ruler->GetGeometry();
    const auto at = [&geometry](float x) noexcept {
        return geometry.render.Apply({geometry.size.x * x, geometry.size.y * 0.8f});
    };

    REQUIRE(bench.screen.Down(at(0.3f)) && bench.screen.MoveTo(at(0.5f)));
    CHECK(bench.ruler->IsScrubbing() && bench.view->IsScrubbing() &&
          bench.view->CurrentTime() > 0.5);
    REQUIRE(bench.screen.Up(at(0.5f)));
    CHECK(!bench.view->IsScrubbing());
    // 화면과 눈금 줄은 너비가 같아야 시간이 나란하다.
    CHECK(Near(geometry.size.x, bench.Keys().GetGeometry().size.x));

    // 타임라인을 놓은 뒤에는 긁어도 알리지 않는다. 함께 보는 시간 축의 눈금은 움직인다.
    int32 told = 0;
    bench.view->SetOnTimeChanged(AnimationTimelineView::TimeHandler::CreateLambda(
        [&told](double, bool) noexcept { ++told; }));
    REQUIRE(bench.screen.Down(at(0.2f)) && bench.screen.Up(at(0.2f)));
    const int32 before = told;
    CHECK(before > 0);
    bench.view->Release();
    REQUIRE(bench.screen.Down(at(0.1f)) && bench.screen.Up(at(0.1f)));
    CHECK(told == before);
}

// 탭은 처음에 닫혀 있다. Edit Curve가 열어 앞으로 가져온다.
TEST(EditorAnimation_CurveEditorTab) {
    animation_composition_preview_test_support::CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    REQUIRE(bench.assets.Modify([&bench](AnimationComposition& composition) noexcept {
        ClipCurve curve(composition.curves.GetAllocator());
        curve.name = bench.assets.N("Speed");
        return curve.curve.TryAddKey(0.0f, 0.0f).IsOk() &&
               composition.curves.TryPushBack(Move(curve)).IsOk();
    }));
    REQUIRE(bench.Frame());
    const SharedPtr<AnimationCurveEditorPanel> panel = bench.window->CurveEditor();
    ui::DockManager& docks = *bench.window->Docks();
    REQUIRE(panel && !docks.IsOpen(AnimationCompositionCurveEditorTab));

    bench.window->Commands()->Curves()->Edit(bench.Edits().CurveNumber(0));
    REQUIRE(bench.Frame());
    CHECK(docks.IsOpen(AnimationCompositionCurveEditorTab) &&
          docks.IsActiveInGroup(AnimationCompositionCurveEditorTab));
    CHECK(panel->CurveCount() == 1 && !panel->IsHintShown());

    // 닫아도 연 커브는 남는다.
    REQUIRE(docks.CloseTab(AnimationCompositionCurveEditorTab) && bench.Frame());
    CHECK(panel->CurveCount() == 1);
    bench.CloseContent();
    CHECK(panel->CurveCount() == 0);
    panel->Update();
}

} // namespace animation_curve_editor_panel_tests

#endif // ROCKS_WITH_EDITOR_DATA
