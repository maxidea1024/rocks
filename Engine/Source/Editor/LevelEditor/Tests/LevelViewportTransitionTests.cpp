#include "../Private/Viewport/LevelViewportTransition.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 화면이 바뀐 것을 알리는 테두리 시험이다(Docs/Design/RocksStrata 53.5b절): 시작과 끝의 색, 1.5초에
// 걸쳐 사라짐, 도중에 바뀌면 처음부터, 트리 밖이면 아무 일도 없음.
namespace level_viewport_transition_tests_file {

using namespace rocks;
using editor::LevelViewportTransition;
using editor::LevelViewportTransitionKind;

namespace {

constexpr Vec2 TransitionArea{800.0f, 600.0f};
constexpr double TransitionFrameSeconds = 0.1;
constexpr uint32 TransitionFrames = 15;

} // namespace

TEST(LevelViewportTransition_ShowsWhatChangedThenFades) {
    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app(allocator);
    app.SetClock(clock.Function());
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto made = SharedPtr<LevelViewportTransition>::TryMake(allocator, allocator);
    REQUIRE(root && made);
    LevelViewportTransition& border = *made.Value();

    // 트리 밖에서는 보일 곳이 없다.
    border.Play(LevelViewportTransitionKind::StartingTryout);
    CHECK(!border.IsPlaying() && border.GetVisibility() == ui::Visibility::Collapsed);

    REQUIRE(root.Value()->TryAddChild(made.Value()));
    app.SetRoot(root.Value());
    const auto frame = [&app, &clock](double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(TransitionArea, {}), 1).IsOk();
    };
    REQUIRE(frame(0.0));
    border.Play(LevelViewportTransitionKind::StartingTryout);
    CHECK(border.IsPlaying() && border.GetVisibility() == ui::Visibility::HitTestInvisible);
    const LinearColor start = border.Color();
    CHECK(start.a == 1.0f && start.g > start.r && start.g > start.b);
    REQUIRE(frame(0.0));
    REQUIRE(frame(0.0));

    ui::PaintList list(allocator);
    REQUIRE(border.OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].outlineWidth > 0.0f);

    REQUIRE(frame(TransitionFrameSeconds));
    CHECK(border.Color().a < 1.0f && border.Color().a > 0.0f);

    // 조종을 놓으면 노란색이다.
    border.Play(LevelViewportTransitionKind::EjectingPlayer);
    const LinearColor ejected = border.Color();
    CHECK(ejected.a == 1.0f && ejected.r == 1.0f && ejected.g == 1.0f && ejected.b < 0.5f);

    // 바로 끝나면 돌아오는 색으로 처음부터다.
    border.Play(LevelViewportTransitionKind::ReturningToEditor);
    const LinearColor back = border.Color();
    CHECK(back.a == 1.0f && back.b > back.r && back.b > back.g);
    REQUIRE(frame(0.0));
    REQUIRE(frame(0.0));
    for (uint32 index = 0; index <= TransitionFrames; ++index) {
        REQUIRE(frame(TransitionFrameSeconds));
    }

    CHECK(!border.IsPlaying() && border.Color().a == 0.0f);
    CHECK(border.GetVisibility() == ui::Visibility::Collapsed);
}

} // namespace level_viewport_transition_tests_file
