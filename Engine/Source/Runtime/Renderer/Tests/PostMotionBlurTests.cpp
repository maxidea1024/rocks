#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// motion blur의 켜는 조건·시간 배율·계획 시험이다(Docs/Design/Renderer 51.6절 PP3 — UE
// PostProcessMotionBlur.cpp·SceneVisibility.cpp·SceneView.cpp).
using namespace rocks;

namespace post_motion_blur_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance = 1.0e-5) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

render::ViewDesc BlurView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(960, 540);
    desc.bufferSize = IntVec2(960, 540);
    desc.outputSize = IntVec2(1920, 1080);
    desc.realtimeUpdate = true;
    return desc;
}

bool Enabled(const render::ViewDesc& desc) noexcept {
    return render::MotionBlurEnabled(render::MakeRenderView(desc).Value());
}

render::MotionBlurPlan PlanOf(const render::ViewDesc& desc, float timeScale) noexcept {
    return render::PlanMotionBlur(render::MakeRenderView(desc).Value(), desc.renderSize,
                                  desc.outputSize, timeScale);
}

} // namespace

// 이어서 갱신되는 Lit view에서 세기·최대 길이·품질이 있을 때만 켜진다. 가시화 view는 끈다.
TEST(Renderer_PostMotionBlurEnableRules) {
    CHECK(Enabled(BlurView()));
    render::ViewDesc desc = BlurView();
    desc.realtimeUpdate = false;
    CHECK(!Enabled(desc));
    CHECK(!render::ViewDesc{}.realtimeUpdate);

    desc = BlurView();
    desc.motionBlur = false;
    CHECK(!Enabled(desc));

    desc = BlurView();
    desc.visualizeMotionBlur = true;
    CHECK(!Enabled(desc));

    desc = BlurView();
    desc.post.motionBlur.amount = 0.001f;
    CHECK(!Enabled(desc));

    desc = BlurView();
    desc.post.motionBlur.max = 0.0f;
    CHECK(!Enabled(desc));

    desc = BlurView();
    desc.motionBlurSettings.quality = 0;
    CHECK(!Enabled(desc));

    desc = BlurView();
    desc.viewMode = render::RenderViewMode::Unlit;
    CHECK(!Enabled(desc));
}

// view 설정이 배율을 곱하고 0 이상이면 값을 바꾼다. 결과는 RenderView::post.motionBlur다.
TEST(Renderer_PostMotionBlurResolvesOverrides) {
    render::ViewDesc desc = BlurView();
    desc.motionBlurSettings.scale = 0.5f;
    render::RenderView view = render::MakeRenderView(desc).Value();
    CHECK(view.post.motionBlur.amount == 0.25f);
    CHECK(view.post.motionBlur.max == 5.0f && view.post.motionBlur.targetFps == 30);

    desc.motionBlurSettings.amount = 1.0f;
    desc.motionBlurSettings.max = 0.0f;
    desc.motionBlurSettings.targetFps = 0;
    view = render::MakeRenderView(desc).Value();
    CHECK(view.post.motionBlur.amount == 1.0f);
    CHECK(view.post.motionBlur.max == 0.0f && view.post.motionBlur.targetFps == 0);
}

TEST(Renderer_PostMotionBlurRejectsBadSettings) {
    CHECK(render::ValidateViewDesc(BlurView()) == nullptr);
    const auto rejected = [](auto&& change) noexcept {
        render::ViewDesc desc = BlurView();
        change(desc);
        return render::ValidateViewDesc(desc) != nullptr;
    };
    CHECK(rejected([](render::ViewDesc& desc) { desc.motionBlurSettings.quality = 5; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.motionBlurSettings.directions = 0; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.motionBlurSettings.scale = -1.0f; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.motionBlurSettings.visualizeMode = 3; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.post.motionBlur.amount = -0.5f; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.post.motionBlur.max = 101.0f; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.post.motionBlur.targetFps = -1; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.post.motionBlur.perObjectSize = -1.0f; }));
    CHECK(rejected([](render::ViewDesc& desc) { desc.realDeltaTime = -0.1f; }));
    CHECK(rejected([](render::ViewDesc& desc) {
        desc.realDeltaTime = platform::PlatformMath::QuietNaN<float>();
    }));
}

// 고정 목표는 프레임 시간과 무관하게 흐림 길이를 맞춘다: 배율 × 프레임 시간 = 1 ÷ 목표 속도.
TEST(Renderer_PostMotionBlurTimeScale) {
    const render::MotionBlurTimeState start;
    CHECK(start.timeScale == 1.0f && Near(start.targetDeltaTime, 1.0 / 60.0));
    constexpr float Deltas[] = {1.0f / 15.0f, 1.0f / 60.0f, 1.0f / 240.0f};
    for (const float delta : Deltas) {
        const render::MotionBlurTimeState next =
            render::NextMotionBlurTime(start, 30, delta, false, false);
        CHECK(Near(next.targetDeltaTime, 1.0 / 30.0));
        CHECK(Near(double{next.timeScale} * delta, 1.0 / 30.0));
    }

    // 목표 0은 이동 평균이다: 한 프레임에 차이의 10%를 따라가고, 오래 같으면 배율 1이다.
    render::MotionBlurTimeState average = render::NextMotionBlurTime(start, 0, 0.1f, false, false);
    CHECK(Near(average.targetDeltaTime, 0.9 / 60.0 + 0.01));
    CHECK(Near(average.timeScale, (0.9 / 60.0 + 0.01) / 0.1));
    for (int32 frame = 0; frame < 200; ++frame) {
        average = render::NextMotionBlurTime(average, 0, 0.1f, false, false);
    }

    CHECK(Near(average.timeScale, 1.0));

    // 멈춘 월드와 시간이 없는 프레임은 앞 상태 그대로다. 오프라인 렌더는 멈춰도 바꾼다.
    CHECK(render::NextMotionBlurTime(average, 30, 0.1f, true, false) == average);
    CHECK(render::NextMotionBlurTime(average, 30, 0.0f, false, false) == average);
    CHECK(!(render::NextMotionBlurTime(average, 30, 0.1f, true, true) == average));
}

// 배율과 길이 상한은 색(출력) 크기, 타일은 velocity(render) 크기로 정한다.
TEST(Renderer_PostMotionBlurPlan) {
    render::ViewDesc desc = BlurView();
    const render::MotionBlurPlan plan = PlanOf(desc, 2.0f);
    // 배율 2 × 세기 0.5 × 절반 = 0.5다. 부호화 velocity는 이전 − 현재라 부호가 바뀐다.
    CHECK(Near(plan.velocityScale.x, -960.0) && Near(plan.velocityScale.y, -540.0));
    CHECK(Near(plan.velocityMax, 48.0));
    CHECK(plan.tileCount == IntVec2(60, 34));
    CHECK(Near(plan.tileVelocityScale, 0.5 / 16.0));
    CHECK(Near(plan.colorTileToVelocityTile, 0.5));
    CHECK(plan.maxSampleCount == 16 && plan.directions == 1);
    CHECK(!plan.separable && plan.halfResGather && plan.cameraMotionBlur);
    // 상한이 정확히 3 타일(48 픽셀)이면 gather, 넘으면 그리기로 넓힌다.
    CHECK(!plan.scatter);
    desc.post.motionBlur.max = 5.5f;
    CHECK(PlanOf(desc, 1.0f).scatter);
    desc = BlurView();
    desc.motionBlurSettings.scatter = true;
    desc.motionBlurSettings.quality = 2;
    desc.motionBlurSettings.directions = 2;
    desc.motionBlurSettings.separable = true;
    desc.motionBlurSettings.halfResGather = false;
    desc.cameraMotionBlur = false;
    const render::MotionBlurPlan other = PlanOf(desc, 1.0f);
    CHECK(other.scatter && other.separable && !other.halfResGather && !other.cameraMotionBlur);
    CHECK(other.maxSampleCount == 8 && other.directions == 2);
}

// 시간 상태는 view 이력과 함께 이어지고(cut에도) 새 view는 처음 값에서 시작한다.
TEST(Renderer_PostMotionBlurTimeFollowsViewHistory) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::ViewDesc desc = BlurView();
    desc.post.motionBlur.targetFps = 0;
    desc.realDeltaTime = 0.1f;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{3, 1, 0};
    packet.views = Span<const render::ViewDesc>(&desc, 1);
    render::MotionBlurTimeState expected;
    for (uint32 frame = 0; frame < 3; ++frame) {
        desc.cut = frame == 2;
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        REQUIRE(renderer.Views().Size() == 1);
        expected = render::NextMotionBlurTime(expected, 0, 0.1f, false, false);
        CHECK(renderer.Views()[0].motionBlurTime == expected);
    }

    desc.worldPaused = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].motionBlurTime == expected);

    render::ViewDesc second = desc;
    second.id = render::ViewId{SlotHandle{1, 1}};
    packet.views = Span<const render::ViewDesc>(&second, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].motionBlurTime == render::MotionBlurTimeState{});
}

} // namespace post_motion_blur_tests_file
