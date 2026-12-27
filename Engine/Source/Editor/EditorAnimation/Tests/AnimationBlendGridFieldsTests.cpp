#include "AnimationBlendGridTestBench.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Text/TextLabel.h>

// 축 값 칸과 단추, 상태 줄이다(Docs/Design/AnimationBlend 10.5.1절).

namespace rocks::editor {

namespace animation_blend_grid_fields_tests {

using namespace animation_blend_grid_test_support;

struct GridBench : GridBenchBase {
    SharedPtr<AnimationBlendGrid> grid;
    int32 refused = 0;

    ~GridBench() noexcept {
        if (grid) {
            grid->SetSource(nullptr);
        }
    }

    bool Make(bool readOnly = false) noexcept {
        auto made = SharedPtr<AnimationBlendGrid>::TryMake(allocator, allocator, MakeShaper());
        if (!blend.TwoAxes() || !blend.FiveSamples() || !made ||
            !made.Value()->Initialize({.source = &blend, .readOnly = readOnly})) {
            return false;
        }

        grid = made.Value();
        grid->SetOnMoveRefused(AnimationBlendGridFields::RefusedHandler::CreateLambda(
            [this](ErrorCode error) noexcept {
                refused += error == ErrorCode::AlreadyExists ? 1 : 0;
            }));
        return SetRoot(grid) && Refresh();
    }

    bool Refresh() noexcept {
        grid->View().Refresh();
        return Paint();
    }

    bool Select(uint32 sample) noexcept {
        grid->View().Select(Optional<uint32>(sample));
        return Refresh();
    }

    // Enter로 확정한 것과 같다.
    bool Enter(uint32 axis, double value) noexcept {
        return grid->Fields()->Box(axis)->Spin()->PerformAccessibleAction(
                   ui::AccessibleAction::SetNumber, {.number = value}) &&
               Refresh();
    }

    ui::SpinBox& Spin(uint32 axis) const noexcept {
        return *grid->Fields()->Box(axis)->Spin();
    }

    // 스핀 상자 가운데의 창 좌표다.
    Vec2 SpinCenter(uint32 axis) const noexcept {
        const ui::Geometry& geometry = Spin(axis).GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    // 칸을 눌러 글자 모드로 들어가 친다. 확정하지 않는다.
    bool Type(uint32 axis, StringView text) noexcept {
        if (!Click(SpinCenter(axis)) || !Spin(axis).IsEditing()) {
            return false;
        }

        for (usize i = 0; i < text.ByteCount(); ++i) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])))) {
                return false;
            }
        }

        return Paint();
    }

    double Shown(uint32 axis) const noexcept {
        return grid->Fields()->Box(axis)->Value().ValueOr(-12345.0);
    }

    bool ShowsFields() const noexcept {
        return grid->Fields()->GetVisibility() == ui::Visibility::Visible;
    }

    Vec2 Place(double x, double y) const noexcept {
        const AnimationBlendGridView& view = grid->View();
        return view.GetGeometry().render.Apply(
            view.Transform().ToLocal({x, y}, view.Transform().Area()));
    }
};

TEST(EditorAnimation_BlendGridFieldsShowSelection) {
    GridBench bench;
    REQUIRE(bench.Make());
    CHECK(!bench.ShowsFields());
    REQUIRE(bench.Select(1));
    CHECK(bench.ShowsFields() && bench.Shown(0) == 600 && bench.Shown(1) == -180);
    // 화면에서 끄는 동안에는 접히고, 놓으면 새 값이 보인다.
    const Vec2 to = bench.Place(450, 40);
    REQUIRE(bench.Down(bench.Place(300, 0)) && bench.MoveTo(to) && bench.Refresh());
    CHECK(!bench.ShowsFields());
    REQUIRE(bench.Up(to) && bench.Refresh());
    CHECK(bench.ShowsFields() && Near(bench.Shown(0), 450, 0.5));
    // 밖에서 바꾼 값도 보인다.
    bench.blend.samples[4].position = {150, 20};
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(bench.Shown(0) == 150 && bench.Shown(1) == 20);
}

TEST(EditorAnimation_BlendGridFieldsCommit) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    // 고친 축만 옮기고 묶음 하나다.
    REQUIRE(bench.Enter(0, 120));
    CHECK((bench.blend.At(4) == Vec2{120, 0}) && bench.blend.begun == 1 && bench.blend.kept == 1);
    REQUIRE(bench.Enter(1, 30));
    CHECK((bench.blend.At(4) == Vec2{120, 30}) && bench.blend.kept == 2);
    // 같은 값이면 고치지 않는다.
    REQUIRE(bench.Enter(1, 30));
    CHECK(bench.blend.begun == 2);
    // 범위로 자르고 자른 값을 보인다.
    REQUIRE(bench.Enter(0, 900));
    CHECK(bench.blend.At(4).x == 600 && bench.Shown(0) == 600);
    // 눈금에 붙는 축이다.
    bench.blend.axes[0].snapToGrid = true;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.Enter(0, 130));
    CHECK(Near(bench.blend.At(4).x, 100) && Near(bench.Shown(0), 100));
    // 붙인 자리가 지금 자리면 고치지 않고 칸만 되돌린다.
    const int32 begun = bench.blend.begun;
    REQUIRE(bench.Enter(0, 110));
    CHECK(bench.blend.begun == begun && Near(bench.Shown(0), 100) && bench.refused == 0);
}

TEST(EditorAnimation_BlendGridFieldsReportRefusal) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(0));
    // 옆 모서리에는 다른 표본이 있다.
    REQUIRE(bench.Enter(0, 600));
    CHECK(bench.refused == 1 && bench.blend.kept == 0 && bench.blend.dropped == 1);
    CHECK(bench.Shown(0) == 0 && bench.blend.At(0).x == 0);
}

TEST(EditorAnimation_BlendGridFieldsKeepOutsideValue) {
    GridBench bench;
    REQUIRE(bench.Make());
    bench.blend.hasIssue = true;
    bench.blend.samples[4].position = {900, 0};
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.Select(4));
    // 범위 밖의 값도 그대로 보인다. 확정만으로는 옮기지 않는다.
    CHECK(bench.Shown(0) == 900);
    REQUIRE(bench.Enter(0, 900));
    CHECK(bench.blend.begun == 0 && bench.blend.At(4).x == 900);
    // 다른 축을 고쳐도 틀린 축은 그대로다.
    REQUIRE(bench.Enter(1, 30));
    CHECK((bench.blend.At(4) == Vec2{900, 30}));
    // 범위를 쓸 수 없는 축은 고칠 수 없다.
    bench.blend.axes[0].min = bench.blend.axes[0].max;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(!bench.grid->Fields()->Box(0)->IsEnabled() && bench.grid->Fields()->Box(1)->IsEnabled());
}

TEST(EditorAnimation_BlendGridFieldsDrag) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    const Vec2 at = bench.SpinCenter(0);
    // 끌기 하나가 묶음 하나다. 다른 축은 그대로다.
    REQUIRE(bench.Down(at) && bench.MoveTo(at + Vec2{10, 0}) && bench.MoveTo(at + Vec2{30, 0}) &&
            bench.Refresh());
    CHECK(bench.blend.open && bench.blend.begun == 1);
    CHECK(bench.blend.At(4).x > 300 && bench.blend.At(4).y == 0 && bench.ShowsFields());
    const float dragged = bench.blend.At(4).x;
    REQUIRE(bench.Up(at + Vec2{30, 0}) && bench.Refresh());
    CHECK(!bench.blend.open && bench.blend.begun == 1 && bench.blend.kept == 1);
    CHECK(bench.blend.At(4).x == dragged && Near(bench.Shown(0), dragged));

    // capture를 잃으면 취소다.
    REQUIRE(bench.Down(at) && bench.MoveTo(at + Vec2{10, 0}) && bench.MoveTo(at + Vec2{40, 0}));
    REQUIRE(bench.blend.open);
    bench.app.ReleasePointerCaptures(bench.Spin(0));
    REQUIRE(bench.Refresh());
    CHECK(bench.blend.dropped == 1 && bench.blend.kept == 1 && bench.blend.At(4).x == dragged);
    REQUIRE(bench.Up(at));
}

TEST(EditorAnimation_BlendGridFieldsDragEndsWithSelection) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    const Vec2 at = bench.SpinCenter(0);
    REQUIRE(bench.Down(at) && bench.MoveTo(at + Vec2{10, 0}) && bench.MoveTo(at + Vec2{30, 0}));
    REQUIRE(bench.blend.open);
    // 끄는 동안 다른 표본을 고르면 취소한다. 남은 움직임과 놓기는 새 표본에 닿지 않는다.
    REQUIRE(bench.Select(0));
    CHECK(!bench.blend.open && bench.blend.dropped == 1 && bench.blend.At(4).x == 300);
    CHECK(!bench.Spin(0).IsDragging());
    REQUIRE(bench.MoveTo(at + Vec2{60, 0}) && bench.Up(at + Vec2{60, 0}) && bench.Refresh());
    CHECK(bench.blend.begun == 1 && (bench.blend.At(0) == Vec2{0, -180}) && bench.Shown(0) == 0);
}

TEST(EditorAnimation_BlendGridFieldsDropStaleText) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    // 치는 동안 값이 밖에서 바뀌면 초점을 잃어도 옛 글을 쓰지 않는다.
    REQUIRE(bench.Type(0, "77"));
    bench.blend.samples[4].position = {150, 0};
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.app.SetFocus(0, SharedPtr<ui::Element>{}) && bench.Refresh());
    CHECK(bench.blend.begun == 0 && bench.blend.At(4).x == 150 && bench.Shown(0) == 150);
    // 다른 표본을 골라도 마찬가지다.
    REQUIRE(bench.Type(0, "77") && bench.Select(0) &&
            bench.app.SetFocus(0, SharedPtr<ui::Element>{}) && bench.Refresh());
    CHECK(bench.blend.begun == 0 && bench.blend.At(4).x == 150 && bench.blend.At(0).x == 0);
    // 다른 것만 바뀌었으면 치던 글을 지킨다.
    REQUIRE(bench.Type(0, "77"));
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.app.SetFocus(0, SharedPtr<ui::Element>{}) && bench.Refresh());
    CHECK(bench.blend.kept == 1 && bench.blend.At(0).x == 77);
    // 보일 수 없는 값으로 바뀌면 칸에 남은 앞의 수를 쓰지 않는다.
    REQUIRE(bench.Type(0, "88"));
    bench.blend.samples[0].position.x = platform::PlatformMath::QuietNaN<float>();
    bench.blend.hasIssue = true;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.app.SetFocus(0, SharedPtr<ui::Element>{}) && bench.Refresh());
    CHECK(bench.blend.kept == 1 && !math::IsFinite(bench.blend.At(0).x));
}

TEST(EditorAnimation_BlendGridFieldsCommitBeforePress) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    // 누르기가 칸을 먼저 확정한다. 그 한 사건 안에서 누른 표본도 골라야 한다.
    REQUIRE(bench.Type(0, "77") && bench.Down(bench.Place(0, 180)));
    CHECK(bench.blend.At(4).x == 77 && bench.blend.kept == 1);
    CHECK(bench.grid->View().Selected() == Optional<uint32>(2));
    REQUIRE(bench.Up(bench.Place(0, 180)) && bench.Refresh());
    CHECK(bench.Shown(0) == 0 && bench.Shown(1) == 180);
}

TEST(EditorAnimation_BlendGridFieldsArrowKeys) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    const auto press = [&](input::Key key) noexcept {
        return static_cast<bool>(bench.app.SetFocus(0, *bench.grid->Fields()->Box(0)->Spin(),
                                                    ui::FocusCause::Pointer)) &&
               bench.Key(key) && bench.Refresh();
    };
    REQUIRE(press(input::Key::Right));
    CHECK(Near(bench.blend.At(4).x, 301));
    // 붙는 축은 눈금 한 줄씩 간다.
    bench.blend.axes[0].snapToGrid = true;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && press(input::Key::Right));
    CHECK(Near(bench.blend.At(4).x, 400) && Near(bench.Shown(0), 400));
    REQUIRE(press(input::Key::Left) && press(input::Key::Left));
    CHECK(Near(bench.blend.At(4).x, 200) && bench.blend.kept == 4);
}

TEST(EditorAnimation_BlendGridFieldsReportOpenEdit) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    ErrorCode error = ErrorCode::None;
    bench.grid->SetOnMoveRefused(AnimationBlendGridFields::RefusedHandler::CreateLambda(
        [&error](ErrorCode code) noexcept { error = code; }));
    REQUIRE(bench.blend.BeginEdit(Text::FromValue("Other")) && bench.Enter(0, 120));
    CHECK(error == ErrorCode::Busy && bench.blend.At(4).x == 300 && bench.Shown(0) == 300);
    bench.blend.EndEdit(false);
    bench.grid->SetOnMoveRefused({});
}

TEST(EditorAnimation_BlendGridKeepsFieldsForSameSource) {
    GridBench bench;
    REQUIRE(bench.Make() && bench.Select(4));
    bench.grid->SetSource(&bench.blend);
    REQUIRE(bench.Refresh());
    CHECK(bench.ShowsFields() && bench.grid->View().Selected() == Optional<uint32>(4));
}

TEST(EditorAnimation_BlendGridOptionsFollowAxes) {
    GridBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGrid& grid = *bench.grid;
    CHECK(grid.HasTriangleOption() && grid.HasStretchOption() && grid.Options().showsTriangles);
    bench.blend.usesGrid = true;
    CHECK(!grid.HasTriangleOption() && grid.HasStretchOption());
    bench.blend.usesGrid = false;
    (void)bench.blend.axes.TryRemoveAt(1);
    ++bench.blend.revision;
    CHECK(!grid.HasTriangleOption() && !grid.HasStretchOption());
    REQUIRE(bench.Select(4));
    CHECK(grid.Fields()->Box(1)->GetVisibility() == ui::Visibility::Collapsed);
    grid.SetOptions({.showsTriangles = false, .showsNames = true, .stretches = false});
    CHECK(grid.View().Options().showsNames && !grid.Options().stretches);
    REQUIRE(bench.Paint());
}

TEST(EditorAnimation_BlendGridStatusFollowsHint) {
    GridBench bench;
    REQUIRE(bench.Make());
    const auto shows = [&](StringView text) noexcept {
        return bench.grid->StatusLabel()->GetText() == text;
    };
    CHECK(shows("Click a sample to select it"));
    bench.grid->View().SetPreview(Vec2d{150, 0}, {});
    REQUIRE(bench.Refresh());
    CHECK(shows("Hold Ctrl to move the preview point, and Alt to show weight details"));
    REQUIRE(bench.MoveTo(bench.Place(300, 0)) && bench.Refresh());
    CHECK(shows("Drag to move the sample, with Shift to snap to the grid"));
    REQUIRE(bench.Down(bench.Place(300, 0)) && bench.MoveTo(bench.Place(400, 40)) &&
            bench.Refresh());
    CHECK(shows("Hold Shift to snap to the grid. Press Esc to cancel"));
    REQUIRE(bench.Key(input::Key::Escape) && bench.Up(bench.Place(400, 40)));
}

TEST(EditorAnimation_BlendGridReadOnlyHasNoTools) {
    GridBench bench;
    REQUIRE(bench.Make(true));
    CHECK(bench.grid->Fields() == nullptr && bench.grid->StatusLabel() == nullptr);
    CHECK((bench.grid->View().GetGeometry().size == GridBenchBase::Size));
}

} // namespace animation_blend_grid_fields_tests

} // namespace rocks::editor
