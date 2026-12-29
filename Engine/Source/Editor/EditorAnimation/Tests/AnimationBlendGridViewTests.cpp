#include "AnimationBlendGridTestBench.h"

#include <Base/InitializerList.h>

// 격자 화면의 고르기, 끌기, 가중이다(Docs/Design/AnimationBlend 10.5절).

namespace rocks::editor {

namespace animation_blend_grid_view_tests {

using namespace animation_blend_grid_test_support;

TEST(EditorAnimation_BlendGridSelects) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    int32 changed = 0;
    view.SetOnSelectionChanged(
        AnimationBlendGridView::ChangedHandler::CreateLambda([&changed]() noexcept { ++changed; }));
    const Vec2 center = bench.Place(300, 0);
    CHECK((view.SampleCenter(4) == center));
    // 12 px 안이면 잡는다.
    CHECK(view.FindSample(center + Vec2{11, 0}) == Optional<uint32>(4));
    CHECK(!view.FindSample(center + Vec2{13, 0}));
    REQUIRE(bench.Click(center + Vec2{11, 0}));
    CHECK(view.Selected() == Optional<uint32>(4) && changed == 1 && bench.blend.begun == 0);
    // 빈 곳이면 풀고, Esc도 푼다.
    REQUIRE(bench.Click(center + Vec2{40, 0}));
    CHECK(!view.Selected() && changed == 2);
    REQUIRE(bench.Click(center));
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(!view.Selected() && changed == 4);
    // 없는 번호는 고르지 못한다.
    view.Select(Optional<uint32>(99));
    CHECK(!view.Selected() && changed == 4);
    // 고른 표본이 밖에서 없어지면 푼다.
    view.Select(Optional<uint32>(4));
    (void)bench.blend.samples.TryRemoveAt(4);
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(!view.Selected() && changed == 6);
}

// 겹치는 이름은 빼고, 고른 표본의 이름은 늘 있다.
TEST(EditorAnimation_BlendGridNamesDoNotOverlap) {
    GridViewBench bench;
    REQUIRE(bench.blend.TwoAxes() && bench.blend.Add({300, 0}) && bench.blend.Add({312, 0}) &&
            bench.blend.Add({0, 180}) && bench.MakeView());
    AnimationBlendGridView& view = *bench.view;
    CHECK(!view.IsNameShown(0));
    view.SetOptions({.showsTriangles = true, .showsNames = true, .stretches = true});
    REQUIRE(bench.Refresh());
    CHECK(view.IsNameShown(0) && !view.IsNameShown(1) && view.IsNameShown(2));
    view.Select(Optional<uint32>(1));
    REQUIRE(bench.Refresh());
    CHECK(!view.IsNameShown(0) && view.IsNameShown(1) && view.IsNameShown(2));
    view.Select({});
    REQUIRE(bench.Refresh());
    CHECK(view.IsNameShown(0) && !view.IsNameShown(1));
    view.SetOptions({.showsTriangles = true, .showsNames = false, .stretches = true});
    REQUIRE(bench.Refresh());
    CHECK(!view.IsNameShown(0) && !view.IsNameShown(1) && !view.IsNameShown(2));
}

TEST(EditorAnimation_BlendGridPicksNearestSample) {
    GridViewBench bench;
    REQUIRE(bench.blend.TwoAxes() && bench.blend.Add({300, 0}) && bench.blend.Add({312, 0}) &&
            bench.blend.Add({0, 180}) && bench.MakeView());
    const Vec2 first = bench.view->SampleCenter(0);
    const Vec2 second = bench.view->SampleCenter(1);
    REQUIRE(second.x > first.x);
    CHECK(bench.view->FindSample(first - Vec2{2, 0}) == Optional<uint32>(0));
    CHECK(bench.view->FindSample(second + Vec2{2, 0}) == Optional<uint32>(1));
}

TEST(EditorAnimation_BlendGridDragsSample) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    const Vec2 center = bench.Place(300, 0);
    const Vec2 grab = center + Vec2{4, 3};
    // 문턱보다 짧으면 고르기만 한다.
    REQUIRE(bench.Down(grab) && bench.MoveTo(grab + Vec2{3, 0}) && bench.Up(grab + Vec2{3, 0}));
    CHECK(bench.blend.begun == 0 && view.Selected() == Optional<uint32>(4));

    // 누른 자리와 가운데의 차이를 지킨다.
    const Vec2 offset = bench.Place(420, 45) - center;
    REQUIRE(bench.Down(grab) && bench.MoveTo(grab + offset * 0.5f));
    CHECK(view.IsDragging() && view.Hint() == AnimationBlendGridHint::MoveSample);
    REQUIRE(bench.MoveTo(grab + offset));
    CHECK(Near(bench.blend.At(4).x, 420, 0.01) && Near(bench.blend.At(4).y, 45, 0.01));
    REQUIRE(bench.Up(grab + offset));
    CHECK(!view.IsDragging() && bench.blend.begun == 1 && bench.blend.kept == 1);
    // 범위 밖은 끝으로 자른다.
    REQUIRE(bench.Down(bench.Place(420, 45)) && bench.MoveTo({399, 150}) && bench.Up({399, 150}));
    CHECK(bench.blend.At(4).x == 600 && bench.blend.kept == 2);
}

TEST(EditorAnimation_BlendGridDragSnaps) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    const Vec2 center = bench.Place(300, 0);
    const Vec2 to = bench.Place(430, 70);
    REQUIRE(bench.Down(center) && bench.MoveTo(to));
    CHECK(Near(bench.blend.At(4).x, 430, 0.01));
    // 끄는 동안 Shift만 눌러도 다음 프레임에 붙고, 놓으면 돌아온다.
    REQUIRE(bench.Key(input::Key::LeftShift) && bench.Refresh());
    CHECK(Near(bench.blend.At(4).x, 400) && Near(bench.blend.At(4).y, 90));
    REQUIRE(bench.Key(input::Key::LeftShift, false) && bench.Refresh());
    CHECK(Near(bench.blend.At(4).x, 430, 0.01));
    REQUIRE(bench.Up(to));
    CHECK(bench.blend.kept == 1);

    // snapToGrid인 축은 늘 붙는다. 다른 축은 그대로다.
    bench.blend.axes[0].snapToGrid = true;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    const Vec2 from = bench.view->SampleCenter(4);
    const Vec2 next = bench.Place(240, 20);
    REQUIRE(bench.Down(from) && bench.MoveTo(next) && bench.Up(next));
    CHECK(Near(bench.blend.At(4).x, 200) && Near(bench.blend.At(4).y, 20, 0.01));
}

TEST(EditorAnimation_BlendGridDragStopsBeforeOtherSample) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    const Vec2 center = bench.Place(300, 0);
    const Vec2 close = bench.Place(580, 160);
    const Vec2 corner = bench.Place(600, 180);
    REQUIRE(bench.Down(center) && bench.MoveTo(close) && bench.MoveTo(corner));
    // 모서리에는 다른 표본이 있다. 마지막으로 옮길 수 있던 자리에 머문다.
    CHECK(Near(bench.blend.At(4).x, 580, 0.01) && Near(bench.blend.At(4).y, 160, 0.01));
    REQUIRE(bench.Up(corner));
    CHECK(Near(bench.blend.At(4).x, 580, 0.01) && bench.blend.kept == 1);
}

TEST(EditorAnimation_BlendGridCancelsDrag) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    const Vec2 center = bench.Place(300, 0);
    const Vec2 to = bench.Place(430, 70);
    REQUIRE(bench.Down(center) && bench.MoveTo(to));
    // 끄는 동안의 다른 키는 화면이 받는다.
    REQUIRE(bench.Key(input::Key::Delete) && view.IsDragging());
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(!view.IsDragging() && bench.blend.dropped == 1 && bench.blend.kept == 0);
    CHECK((bench.blend.At(4) == Vec2{300, 0}) && view.Selected() == Optional<uint32>(4));
    // 단추를 누른 채 움직여도 다시 시작하지 않는다.
    REQUIRE(bench.MoveTo(center));
    // 다른 단추를 눌렀다 놓아도 누른 것이 끝나거나 새로 시작하지 않는다.
    int32 clicks = 0;
    view.SetOnRightClick(AnimationBlendGridView::ClickHandler::CreateLambda(
        [&](const ui::PointerEvent&, const Optional<uint32>&) noexcept { ++clicks; }));
    REQUIRE(bench.Click(center, input::MouseButton::Right));
    CHECK(clicks == 0);
    REQUIRE(bench.MoveTo(to) && bench.Up(to));
    CHECK(bench.blend.begun == 1);
    REQUIRE(bench.Click(center, input::MouseButton::Right));
    CHECK(clicks == 1);
    view.SetOnRightClick({});

    // 제자리에 놓으면 실행 취소에 남지 않는다.
    REQUIRE(bench.Down(center) && bench.MoveTo(to) && bench.MoveTo(center) && bench.Up(center));
    CHECK(bench.blend.begun == 2 && bench.blend.dropped == 2 && bench.blend.kept == 0);

    // capture를 잃으면 그 자리에 놓는다.
    REQUIRE(bench.Down(center) && bench.MoveTo(to));
    view.OnPointerCaptureLost(ui::PointerSource::Mouse, 0, 0);
    CHECK(!view.IsDragging() && bench.blend.kept == 1 && Near(bench.blend.At(4).x, 430, 0.01));
}

TEST(EditorAnimation_BlendGridEndsDragOfRemovedSample) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Down(bench.Place(300, 0)) && bench.MoveTo(bench.Place(400, 50)));
    REQUIRE(bench.blend.open);
    (void)bench.blend.samples.TryRemoveAt(4);
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(!bench.view->IsDragging() && !bench.blend.open && bench.blend.dropped == 1);

    // 소스를 바꿔도 앞 소스의 묶음을 닫는다.
    REQUIRE(bench.Up(bench.Place(400, 50)) && bench.Refresh());
    REQUIRE(bench.Down(bench.view->SampleCenter(0)) && bench.MoveTo(bench.Place(100, 50)));
    REQUIRE(bench.blend.open);
    bench.view->SetSource(nullptr);
    CHECK(!bench.blend.open && bench.blend.dropped == 2 && !bench.view->Selected());
    REQUIRE(bench.Paint());
    CHECK(bench.view->TriangleCount() == 0);
}

TEST(EditorAnimation_BlendGridMovesPreview) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    int32 moved = 0;
    Vec2d last{};
    view.SetOnPreviewMoved(
        AnimationBlendGridView::PreviewHandler::CreateLambda([&](Vec2d value) noexcept {
            ++moved;
            last = value;
        }));
    // 점이 없으면 Ctrl은 아무 일도 하지 않는다.
    REQUIRE(bench.Key(input::Key::LeftControl) && bench.MoveTo(bench.Place(100, 50)));
    CHECK(moved == 0 && view.Hint() == AnimationBlendGridHint::Select);
    view.SetPreview(Vec2d{450, 90}, {});
    CHECK(view.Hint() == AnimationBlendGridHint::Preview && moved == 0);
    REQUIRE(bench.MoveTo(bench.Place(120, 50)));
    CHECK(moved == 1 && Near(last.x, 120, 0.01) && Near(last.y, 50, 0.01));
    REQUIRE(bench.Key(input::Key::LeftControl, false));

    // 점을 직접 끈다. 잡은 자리의 차이를 지킨다.
    const Vec2 grab = bench.Place(120, 50) + Vec2{5, 0};
    REQUIRE(bench.Down(grab));
    CHECK(view.IsDragging() && view.Hint() == AnimationBlendGridHint::MovePreview && moved == 1);
    const Vec2 offset = bench.Place(200, -60) - bench.Place(120, 50);
    REQUIRE(bench.MoveTo(grab + offset));
    CHECK(Near(last.x, 200, 0.01) && Near(last.y, -60, 0.01));
    // 끄는 동안 주인이 준 입력은 완화한 점에만 쓴다.
    view.SetPreview(Vec2d{0, 0}, Vec2d{0, 0});
    CHECK(Near(view.Preview()->x, 200, 0.01));
    // Esc면 처음 자리다.
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(!view.IsDragging() && Near(last.x, 120, 0.01) && Near(last.y, 50, 0.01));
    REQUIRE(bench.Up(grab));
    CHECK(bench.blend.begun == 0);

    // 비유한 값은 점이 없는 것으로 본다.
    view.SetPreview(Vec2d{platform::PlatformMath::QuietNaN<double>(), 0}, {});
    CHECK(!view.Preview());
}

TEST(EditorAnimation_BlendGridPreviewReachesPastRange) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    view.SetPreview(Vec2d{600, 90}, {});
    // 누르기만 하면 그대로다.
    const Vec2 center = bench.Place(600, 90);
    REQUIRE(bench.Click(center + Vec2{3, 2}));
    CHECK((*view.Preview() == Vec2d{600, 90}));
    // 격자 밖의 여백까지 간다. 요소의 끝에서 멈춘다.
    REQUIRE(bench.Down(center) && bench.MoveTo({GridBenchBase::Size.x + 50, center.y}));
    CHECK(view.Preview()->x > 600 && Near(view.Preview()->y, 90, 0.01));
    CHECK(Near(view.Transform().ToLocal(*view.Preview(), {{0, 0}, {900, 900}}).x,
               GridBenchBase::Size.x, 0.01));
    REQUIRE(bench.Up({GridBenchBase::Size.x + 50, center.y}));
    CHECK(view.Preview()->x > 600);
}

TEST(EditorAnimation_BlendGridIgnoresStillPointer) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    const Vec2 at = bench.Place(100, 50);
    view.SetPreview(Vec2d{450, 90}, {});
    REQUIRE(bench.MoveTo(at));
    // Ctrl을 누르는 것만으로는 옮기지 않는다. 창이 만든 제자리 이동도 마찬가지다.
    REQUIRE(bench.Key(input::Key::LeftControl) && bench.app.SynthesizePointerMoves() &&
            bench.MoveTo(at));
    CHECK((*view.Preview() == Vec2d{450, 90}));
    REQUIRE(bench.MoveTo(at + Vec2{1, 0}));
    CHECK(Near(view.Preview()->y, 50, 0.01));

    // 취소하면 단추를 놓을 때까지 움직여도 그대로다.
    const Vec2 press = bench.Place(200, 100);
    view.SetPreview(Vec2d{450, 90}, {});
    REQUIRE(bench.Down(press));
    CHECK(Near(view.Preview()->x, 200, 0.01) && view.IsDragging());
    REQUIRE(bench.Key(input::Key::Escape) && bench.MoveTo(press + Vec2{30, 0}));
    CHECK((*view.Preview() == Vec2d{450, 90}) && !view.IsDragging());
    REQUIRE(bench.Up(press + Vec2{30, 0}) && bench.MoveTo(press));
    CHECK(Near(view.Preview()->x, 200, 0.01));
}

TEST(EditorAnimation_BlendGridPlacesSamplesBeforeLayout) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    const Vec2 to = bench.Place(150, 90);
    bench.blend.samples[4].position = {150, 90};
    ++bench.blend.revision;
    // 배치 없이 다시 읽기만 했다.
    view.Refresh();
    CHECK((view.SampleCenter(4) == to) && view.FindSample(to) == Optional<uint32>(4));

    // 축이 줄어든 소스로 바꾼 직후에도 옛 축으로 셈하지 않는다.
    FakeBlend line(bench.allocator);
    REQUIRE(line.TwoAxes() && line.Add({0, 0}) && line.Add({600, 0}));
    (void)line.axes.TryRemoveAt(1);
    view.SetSource(&line);
    CHECK(!view.FindValue(to, true) && !view.FindSample(to));
    view.Refresh();
    CHECK(view.FindValue(to, true).HasValue());
    view.SetSource(nullptr);
}

TEST(EditorAnimation_BlendGridWaitsForOtherEdit) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    // 다른 손가락이 칸을 끌고 있다.
    REQUIRE(bench.blend.BeginEdit(Text::FromValue("Other")));
    const Vec2 center = bench.Place(300, 0);
    REQUIRE(bench.Down(center) && bench.MoveTo(center + Vec2{40, 0}));
    CHECK(!bench.view->IsDragging() && bench.blend.moves == 0 && bench.blend.begun == 1);
    REQUIRE(bench.Up(center + Vec2{40, 0}));
    CHECK(bench.blend.open && bench.blend.kept == 0 && bench.blend.dropped == 0);
    bench.blend.EndEdit(false);
}

TEST(EditorAnimation_BlendGridFollowsWindowScale) {
    GridViewBench bench;
    bench.scale = 1.25f;
    REQUIRE(bench.Make());
    const auto toWindow = [&](double x, double y) noexcept { return bench.Place(x, y) * 1.25f; };
    CHECK(bench.view->FindSample(toWindow(300, 0) + Vec2{14, 0}) == Optional<uint32>(4));
    CHECK(!bench.view->FindSample(toWindow(300, 0) + Vec2{16, 0}));
    REQUIRE(bench.Down(toWindow(300, 0)) && bench.MoveTo(toWindow(420, 45)) &&
            bench.Up(toWindow(420, 45)));
    CHECK(Near(bench.blend.At(4).x, 420, 0.01) && Near(bench.blend.At(4).y, 45, 0.01));
}

TEST(EditorAnimation_BlendGridPrefersSampleOverPreview) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    bench.view->SetPreview(Vec2d{300, 0}, {});
    const Vec2 center = bench.Place(300, 0);
    REQUIRE(bench.MoveTo(center));
    CHECK(bench.view->Hint() == AnimationBlendGridHint::Sample);
    REQUIRE(bench.Down(center) && bench.MoveTo(center + Vec2{20, 0}));
    CHECK(bench.view->Hint() == AnimationBlendGridHint::MoveSample);
    REQUIRE(bench.Up(center + Vec2{20, 0}));
    CHECK(bench.view->Preview()->x == 300);
}

TEST(EditorAnimation_BlendGridReportsClicks) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    int32 rights = 0;
    int32 doubles = 0;
    Optional<uint32> last;
    view.SetOnRightClick(AnimationBlendGridView::ClickHandler::CreateLambda(
        [&](const ui::PointerEvent&, const Optional<uint32>& sample) noexcept {
            ++rights;
            last = sample;
        }));
    view.SetOnDoubleClick(AnimationBlendGridView::ClickHandler::CreateLambda(
        [&](const ui::PointerEvent&, const Optional<uint32>& sample) noexcept {
            ++doubles;
            last = sample;
        }));
    const Vec2 center = bench.Place(300, 0);
    REQUIRE(bench.Click(center, input::MouseButton::Right));
    CHECK(rights == 1 && last == Optional<uint32>(4) && view.Selected() == Optional<uint32>(4));
    // 빈 곳의 오른쪽 클릭은 고른 것을 그대로 둔다.
    REQUIRE(bench.Click(center + Vec2{40, 0}, input::MouseButton::Right));
    CHECK(rights == 2 && !last && view.Selected() == Optional<uint32>(4));
    // 끌면 클릭이 아니다.
    REQUIRE(bench.Send(ui::PointerEventType::Down, center, input::MouseButton::Right) &&
            bench.Send(ui::PointerEventType::Up, center + Vec2{30, 0}, input::MouseButton::Right));
    CHECK(rights == 2);

    REQUIRE(bench.Send(ui::PointerEventType::Down, center, input::MouseButton::Left, 2));
    CHECK(doubles == 1 && last == Optional<uint32>(4));
    REQUIRE(bench.MoveTo(center + Vec2{30, 0}) && bench.Up(center + Vec2{30, 0}));
    CHECK(bench.blend.begun == 0);
}

TEST(EditorAnimation_BlendGridReadOnlyIgnoresInput) {
    GridViewBench bench;
    REQUIRE(bench.Make(true));
    AnimationBlendGridView& view = *bench.view;
    view.SetPreview(Vec2d{450, 90}, {});
    const Vec2 center = bench.Place(300, 0);
    REQUIRE(bench.Down(center) && bench.MoveTo(center + Vec2{40, 0}) &&
            bench.Up(center + Vec2{40, 0}));
    CHECK(!view.Selected() && bench.blend.begun == 0 && !view.SupportsKeyboardFocus());
    CHECK(view.Hint() == AnimationBlendGridHint::None && !view.HasToolTip());
    CHECK(bench.PaintedBoxes() > 0 && view.TriangleCount() == 4);
}

// 그리기만 하는 화면은 프레임마다 소스를 보지 않는다. 쓰는 쪽이 부를 때 다시 읽는다.
TEST(EditorAnimation_BlendGridReadOnlyWaits) {
    GridViewBench bench;
    REQUIRE(bench.Make(true) && bench.view->TriangleCount() == 4);
    REQUIRE(bench.blend.Add({150, 0}));
    for (int32 frame = 0; frame < 3; ++frame) {
        bench.app.BeginFrame();
        REQUIRE(bench.Paint());
    }

    CHECK(bench.view->TriangleCount() == 4);
    REQUIRE(bench.Refresh());
    CHECK(bench.view->TriangleCount() > 4);
}

TEST(EditorAnimation_BlendGridShowsPlaybackWeights) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    CHECK(view.TriangleCount() == 4 && view.SampleWeight(4) == 0);
    view.SetPreview(Vec2d{300, 0}, {});
    CHECK(Near(view.SampleWeight(4), 1) && Near(view.SampleWeight(0), 0));
    // 가중은 완화한 입력에서 구한다.
    view.SetPreview(Vec2d{300, 0}, Vec2d{0, -180});
    CHECK(Near(view.SampleWeight(0), 1) && Near(view.SampleWeight(4), 0));
    // 가운데와 왼쪽 두 모서리의 사이다.
    view.SetPreview(Vec2d{150, 0}, {});
    CHECK(Near(view.SampleWeight(0), 0.25) && Near(view.SampleWeight(2), 0.25) &&
          Near(view.SampleWeight(4), 0.5));
    CHECK(view.SelfWeight(4) == 1 && view.SampleWeight(99) == 0);

    // Alt를 누르는 동안 가중의 글자와 입력이 든 삼각형을 더 그린다.
    REQUIRE(bench.MoveTo({5, 5}) && bench.Paint());
    const usize plain = bench.PaintedBoxes();
    REQUIRE(bench.Key(input::Key::LeftAlt) && bench.Refresh());
    CHECK(bench.PaintedBoxes() > plain);
    REQUIRE(bench.Key(input::Key::LeftAlt, false) && bench.Refresh());
    CHECK(bench.PaintedBoxes() == plain);
}

TEST(EditorAnimation_BlendGridKeepsMergedSamplesApart) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    // 같은 클립의 같은 한 장이다. 재생은 하나로 합치지만 화면은 제자리에 보인다.
    for (const usize i : {usize{0}, usize{1}}) {
        bench.blend.samples[i].clip = 0;
        bench.blend.samples[i].useSingleFrame = true;
    }

    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    bench.view->SetPreview(Vec2d{600, -180}, {});
    CHECK(Near(bench.view->SampleWeight(1), 1) && bench.view->SampleWeight(0) == 0);
}

TEST(EditorAnimation_BlendGridFindsLowSelfWeight) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    // 격자로 섞으면 격자점 사이의 표본은 자기 자리에서도 가중이 1이 아니다.
    bench.blend.usesGrid = true;
    bench.blend.axes[0].gridDivisions = 2;
    bench.blend.axes[1].gridDivisions = 2;
    bench.blend.samples[4].position = {450, 90};
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(bench.view->TriangleCount() == 0);
    CHECK(Near(bench.view->SelfWeight(0), 1) && bench.view->SelfWeight(4) < 0.9f);
}

TEST(EditorAnimation_BlendGridMarksThinTriangles) {
    GridViewBench bench;
    REQUIRE(bench.blend.TwoAxes() && bench.blend.Add({0, -180}) && bench.blend.Add({600, -180}) &&
            bench.blend.Add({300, -179}) && bench.MakeView());
    REQUIRE(bench.view->TriangleCount() == 1);
    CHECK(bench.view->IsThinTriangle(0) && !bench.view->IsThinTriangle(1));
    bench.blend.samples[2].position = {300, 100};
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(bench.view->TriangleCount() == 1 && !bench.view->IsThinTriangle(0));
}

TEST(EditorAnimation_BlendGridDrawsSamplesWithIssues) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    view.SetPreview(Vec2d{300, 0}, {});
    bench.blend.hasIssue = true;
    bench.blend.samples[4].position = {900, 0};
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    CHECK(view.TriangleCount() == 0 && view.SampleWeight(4) == 0);
    // 범위 밖의 표본은 격자의 가장자리에 보이고 잡을 수 있다.
    CHECK((view.SampleCenter(4) == bench.Place(600, 0)));
    const Vec2 to = bench.Place(500, 30);
    REQUIRE(bench.Down(bench.Place(600, 0)) && bench.MoveTo(to) && bench.Up(to));
    CHECK(Near(bench.blend.At(4).x, 500, 0.01) && bench.blend.kept == 1);
}

TEST(EditorAnimation_BlendGridMovesOnlyUsableAxes) {
    GridViewBench bench;
    REQUIRE(bench.blend.TwoAxes() && bench.blend.Add({300, 40}));
    bench.blend.axes[1].min = bench.blend.axes[1].max;
    bench.blend.hasIssue = true;
    REQUIRE(bench.MakeView());
    const Vec2 center = bench.view->SampleCenter(0);
    REQUIRE(bench.Down(center) && bench.MoveTo(center + Vec2{30, 50}) &&
            bench.Up(center + Vec2{30, 50}));
    CHECK(bench.blend.At(0).x > 300 && bench.blend.At(0).y == 40 && bench.blend.kept == 1);

    // 쓸 수 있는 축이 없으면 옮기지 않는다.
    bench.blend.axes[0].min = bench.blend.axes[0].max;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    const Vec2 middle = bench.view->SampleCenter(0);
    REQUIRE(bench.Down(middle) && bench.MoveTo(middle + Vec2{30, 0}) &&
            bench.Up(middle + Vec2{30, 0}));
    CHECK(bench.blend.begun == 1 && !bench.view->FindValue(middle, false));
}

TEST(EditorAnimation_BlendGridOneAxis) {
    GridViewBench bench;
    REQUIRE(bench.blend.TwoAxes() && bench.blend.Add({0, 0}) && bench.blend.Add({600, 0}));
    (void)bench.blend.axes.TryRemoveAt(1);
    REQUIRE(bench.MakeView());
    AnimationBlendGridView& view = *bench.view;
    const Vec2 center = view.SampleCenter(1);
    CHECK(center.y == view.SampleCenter(0).y && view.TriangleCount() == 0);
    view.SetPreview(Vec2d{150, 0}, {});
    CHECK(Near(view.SampleWeight(0), 0.75) && Near(view.SampleWeight(1), 0.25));
    // 세로로 끌어도 높이는 그대로다.
    const Vec2 to{bench.Place(400, 0).x, 10};
    REQUIRE(bench.Down(center) && bench.MoveTo(to) && bench.Up(to));
    CHECK(Near(bench.blend.At(1).x, 400, 0.01) && bench.blend.At(1).y == 0);
}

TEST(EditorAnimation_BlendGridFindsDropValue) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    AnimationBlendGridView& view = *bench.view;
    const Optional<Vec2d> value = view.FindValue(bench.Place(130, 40), false);
    REQUIRE(value.HasValue());
    CHECK(Near(value->x, 130, 0.01) && Near(value->y, 40, 0.01));
    const Optional<Vec2d> snapped = view.FindValue(bench.Place(130, 50), true);
    REQUIRE(snapped.HasValue());
    CHECK(Near(snapped->x, 100) && Near(snapped->y, 90));
    CHECK(!view.FindValue({-1, 10}, false) && !view.FindValue({401, 10}, false));
    const usize plain = bench.PaintedBoxes();
    const AnimationBlendDropMark marks[] = {{{130, 40}, true}, {{300, 90}, true}};
    view.SetDropMarks(Span<const AnimationBlendDropMark>(marks, 1));
    const usize one = bench.PaintedBoxes();
    CHECK(one > plain);
    view.SetDropMarks(Span<const AnimationBlendDropMark>(marks, 2));
    CHECK(bench.PaintedBoxes() - one == one - plain && view.DropMarks().Size() == 2);
    view.SetDropMarks({});
    CHECK(bench.PaintedBoxes() == plain);
}

TEST(EditorAnimation_BlendGridShowsToolTips) {
    GridViewBench bench;
    REQUIRE(bench.Make());
    bench.blend.unnamed = 4;
    bench.blend.broken = 4;
    bench.blend.framed = 4;
    ++bench.blend.revision;
    REQUIRE(bench.Refresh());
    AnimationBlendGridView& view = *bench.view;
    CHECK(!view.MakeToolTip());
    REQUIRE(bench.MoveTo(bench.Place(300, 0)));
    CHECK(view.MakeToolTip());
    REQUIRE(bench.MoveTo(bench.Place(200, 100)));
    CHECK(!view.MakeToolTip());
    view.SetPreview(Vec2d{200, 100}, {});
    REQUIRE(bench.MoveTo(bench.Place(200, 100) + Vec2{1, 0}));
    CHECK(view.MakeToolTip());
}

TEST(EditorAnimation_BlendGridInitializeChecksArguments) {
    GridViewBench bench;
    AnimationBlendGridView missing(bench.allocator, {});
    CHECK(missing.Initialize({}).Error() == ErrorCode::InvalidArgument);
    AnimationBlendGridView view(bench.allocator, bench.MakeShaper());
    CHECK(view.Initialize({.fontSize = -1}).Error() == ErrorCode::InvalidArgument);
    CHECK(view.Initialize({}));
    CHECK(view.Initialize({}).Error() == ErrorCode::AlreadyExists);
    CHECK(view.Selected() == Optional<uint32>{} && !view.IsDragging());
}

} // namespace animation_blend_grid_view_tests

} // namespace rocks::editor
