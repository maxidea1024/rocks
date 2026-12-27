#include "AnimationBlendGridTestBench.h"

#include <UiCore/DragEvent.h>
#include <UiCore/KeyEvent.h>

// 격자 화면이 끌기, 키, 메뉴를 밖의 처리기로 넘기는 시험이다(Docs/Design/AnimationBlend 10.5.5절).
namespace rocks::editor::animation_blend_grid_view_input_tests {

using namespace animation_blend_grid_test_support;

ui::DragEvent DragAt(Vec2 at, bool shift = false) noexcept {
    return {.pointer = ui::PointerEvent{ui::PointerEventType::Move, at},
            .modifiers = {.shift = shift},
            .operation = {}};
}

// 받은 끌기를 적는 처리기다.
struct DropRecorder {
    AnimationBlendGridDropHandler Handler() noexcept {
        using Over = decltype(AnimationBlendGridDropHandler::over);
        using Drop = decltype(AnimationBlendGridDropHandler::drop);
        using Leave = decltype(AnimationBlendGridDropHandler::leave);
        return {.over = Over::CreateLambda(
                    [this](const AnimationBlendDropSpot& at, const ui::DragEvent&) noexcept {
                        spot = at;
                        ++overs;
                        return ui::DragOverReply::Accept;
                    }),
                .drop = Drop::CreateLambda(
                    [this](const AnimationBlendDropSpot& at, const ui::DragEvent&) noexcept {
                        spot = at;
                        ++drops;
                        return true;
                    }),
                .leave = Leave::CreateLambda([this](const ui::DragEvent&) noexcept { ++leaves; })};
    }

    AnimationBlendDropSpot spot{};
    int32 overs = 0;
    int32 drops = 0;
    int32 leaves = 0;
};

TEST(EditorAnimation_BlendGridForwardsDrags) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    // 처리기가 없으면 받지 않는다.
    CHECK(view.OnDragOver(DragAt(bench.Place(130, 50))) == ui::DragOverReply::Unhandled);
    CHECK(!view.OnDrop(DragAt(bench.Place(130, 50))));

    DropRecorder recorder;
    view.SetDropHandler(recorder.Handler());
    CHECK(view.OnDragOver(DragAt(bench.Place(130, 50))) == ui::DragOverReply::Accept);
    REQUIRE(recorder.spot.value.HasValue());
    CHECK(!recorder.spot.sample && Near(recorder.spot.value->x, 130, 0.01) &&
          Near(recorder.spot.value->y, 50, 0.01));
    CHECK(view.OnDrop(DragAt(bench.Place(130, 50), true)));
    REQUIRE(recorder.spot.value.HasValue());
    CHECK(recorder.spot.value->x == 100.0 && recorder.spot.value->y == 90.0);
    // 표본의 둘레다.
    CHECK(view.OnDragOver(DragAt(bench.Place(300, 0) + Vec2{8, 0})) == ui::DragOverReply::Accept);
    CHECK(recorder.spot.sample == Optional<uint32>(4));
    view.OnDragLeave(DragAt({0, 0}));
    CHECK(recorder.overs == 2 && recorder.drops == 1 && recorder.leaves == 1);

    // 소스가 없으면 놓을 곳이 없다.
    view.SetSource(nullptr);
    CHECK(view.OnDragOver(DragAt(bench.Place(130, 50))) == ui::DragOverReply::Unhandled);
    CHECK(!view.OnDrop(DragAt(bench.Place(130, 50))) && recorder.overs == 2);
}

TEST(EditorAnimation_BlendGridReadOnlyTakesNoDrops) {
    GridViewBench bench;
    REQUIRE(bench.Make(true));
    DropRecorder recorder;
    bench.view->SetDropHandler(recorder.Handler());
    CHECK(bench.view->OnDragOver(DragAt(bench.Place(130, 50))) == ui::DragOverReply::Unhandled);
    CHECK(!bench.view->OnDrop(DragAt(bench.Place(130, 50))));
    CHECK(recorder.overs == 0 && recorder.drops == 0);
    CHECK(bench.view->Menu() == nullptr);
    CHECK(bench.view->OpenMenu(bench.Place(130, 50), 0).Error() == ErrorCode::NotReady);
}

TEST(EditorAnimation_BlendGridForwardsKeys) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    int32 keys = 0;
    bench.view->SetOnKey(
        AnimationBlendGridView::KeyHandler::CreateLambda([&keys](const ui::KeyEvent& key) noexcept {
            keys += key.input.type == input::InputEventType::KeyDown ? 1 : 0;
            return true;
        }));
    // 포커스가 없으면 오지 않는다.
    REQUIRE(bench.Key(input::Key::Delete));
    CHECK(keys == 0);
    REQUIRE(bench.Click(bench.Place(300, 0)) && bench.Key(input::Key::Delete));
    CHECK(keys == 1);
    // Esc는 화면이 먼저 받는다.
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(keys == 1 && !bench.view->Selected());

    // 끄는 동안에는 넘기지 않는다.
    REQUIRE(bench.Down(bench.Place(300, 0)) && bench.MoveTo(bench.Place(400, 50)));
    REQUIRE(bench.view->IsDragging() && bench.Key(input::Key::Delete));
    CHECK(keys == 1);
    REQUIRE(bench.Up(bench.Place(400, 50)) && bench.Key(input::Key::Delete));
    CHECK(keys == 2);
}

TEST(EditorAnimation_BlendGridPointerValue) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    const auto isAt = [&](double x, double y) noexcept {
        const Optional<Vec2d> value = bench.view->PointerValue();
        return value && Near(value->x, x, 0.01) && Near(value->y, y, 0.01);
    };
    // 포인터가 온 적이 없으면 범위의 가운데다.
    CHECK(isAt(300, 0));
    REQUIRE(bench.MoveTo(bench.Place(130, 50)));
    CHECK(isAt(130, 50));
    REQUIRE(bench.MoveTo({GridBenchBase::Size.x + 50, 10}));
    CHECK(isAt(300, 0));
    bench.blend.axes[0].snapToGrid = true;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.MoveTo(bench.Place(130, 50)));
    CHECK(isAt(100, 50));
    // 쓸 수 있는 축만 가운데로 간다.
    bench.blend.axes[0].max = bench.blend.axes[0].min;
    bench.blend.hasIssue = true;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh() && bench.MoveTo({GridBenchBase::Size.x + 50, 10}));
    CHECK(isAt(0, 0));
    bench.blend.axes[1].max = bench.blend.axes[1].min;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(!bench.view->PointerValue());
}

TEST(EditorAnimation_BlendGridKeepsSelectionOfSameSample) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    const auto change = [&]() noexcept {
        ++bench.blend.revision;
        return bench.Refresh();
    };
    view.Select(Optional<uint32>(1));
    // 클립을 바꾸거나 자리를 옮긴 표본은 같은 표본이다.
    bench.blend.samples[1].clip = 9;
    REQUIRE(change());
    CHECK(view.Selected() == Optional<uint32>(1));
    bench.blend.samples[1].position = {500, -180};
    REQUIRE(change());
    CHECK(view.Selected() == Optional<uint32>(1));
    // 앞의 표본이 없어지면 번호가 밀린 표본을 따라간다.
    const AnimationBlendSample first = bench.blend.samples[0];
    (void)bench.blend.samples.TryRemoveAt(0);
    REQUIRE(change());
    CHECK(view.Selected() == Optional<uint32>(0));
    // 되돌린 앞의 표본이 같은 클립이어도 고른 것은 그대로다.
    bench.blend.samples[0].clip = first.clip;
    REQUIRE(change() && view.Selected() == Optional<uint32>(0));
    REQUIRE(bench.blend.samples.TryInsert(first, 0) && change());
    CHECK(view.Selected() == Optional<uint32>(1));
    // 고른 표본이 없어지면 푼다.
    (void)bench.blend.samples.TryRemoveAt(1);
    REQUIRE(change());
    CHECK(!view.Selected());
}

} // namespace rocks::editor::animation_blend_grid_view_input_tests
