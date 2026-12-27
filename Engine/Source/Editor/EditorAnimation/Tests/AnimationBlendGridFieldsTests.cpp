#include "AnimationBlendGridTestBench.h"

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
