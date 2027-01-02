#include "../../../../../../Source/Runtime/WorldIntegration/Tests/RenderTargetDrawTestSupport.h"

#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>

// render target의 쓰기를 묶은 안에서 canvas 그리기가 줄에 닿기 전에 실패하는 시험이다
// (Docs/Design/ScreenCanvas 7장, RenderTargetTexture 7.7절).
namespace screen_canvas_target_group_tests_file {

using namespace rocks;
using namespace rocks::test::render_target_draw_test_support;

// 바로 거절된 그리기도 묶음의 실패다. 그림이 빠진 대상을 읽은 뒤 성공했다고 알리지 않는다.
TEST(ScreenCanvasSubsystem_FailsTheOpenTargetGroup) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    ScreenCanvasSubsystem canvases(rig.rig.allocator);
    REQUIRE(canvases.Initialize(*rig.rig.world));
    RenderTargetScene& targets = rig.Targets();
    const auto backwards = [](ScreenCanvas& canvas) noexcept {
        canvas.FillRect({Vec2(4, 4), Vec2(0, 0)}, LinearColor(1, 0, 0, 1));
    };
    const auto nothing = [](ScreenCanvas&) noexcept {};

    DoneLog done;
    REQUIRE(targets.BeginGroup());
    CHECK(canvases.DrawToRenderTarget(rig.target, backwards).Error() == ErrorCode::InvalidArgument);
    CHECK(targets.GroupError() == ErrorCode::InvalidArgument);
    REQUIRE(targets.EndGroup(done.Watch(rig.rig.allocator)));
    REQUIRE((rig.Send() == 0 && rig.PassNotices()));
    CHECK(done.calls == 1 && done.error == ErrorCode::InvalidArgument);

    // 모르는 대상도 같다.
    DoneLog unknown;
    REQUIRE(targets.BeginGroup());
    CHECK(canvases.DrawToRenderTarget(RuntimeRenderTargetId{{90, 1}, 1}, nothing).Error() ==
          ErrorCode::NotFound);
    REQUIRE(targets.EndGroup(unknown.Watch(rig.rig.allocator)));
    REQUIRE((rig.Send() == 0 && rig.PassNotices()));
    CHECK(unknown.calls == 1 && unknown.error == ErrorCode::NotFound);

    // 묶음 밖에서는 다음 묶음에 남지 않는다.
    CHECK(!canvases.DrawToRenderTarget(rig.target, backwards));
    DoneLog empty;
    REQUIRE(targets.BeginGroup());
    REQUIRE(targets.EndGroup(empty.Watch(rig.rig.allocator)));
    REQUIRE((rig.Send() == 0 && rig.PassNotices()));
    CHECK(empty.calls == 1 && empty.error == ErrorCode::None);
    canvases.Deinitialize(*rig.rig.world);
}

} // namespace screen_canvas_target_group_tests_file
