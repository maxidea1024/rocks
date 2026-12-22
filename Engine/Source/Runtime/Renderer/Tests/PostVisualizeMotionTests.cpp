#include "RendererTestMaterials.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/PostVisualizeMotion.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 움직임 가시화 시험이다(Docs/Design/Renderer 51.6.8절 PP3d·PP3e).
using namespace rocks;

namespace post_visualize_motion_tests_file {

namespace {

render::ViewDesc MovingView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(640, 360);
    desc.bufferSize = desc.renderSize;
    desc.visualizeMotionBlur = true;
    return desc;
}

StringView LineText(const render::PostCanvasText& canvas, usize index) noexcept {
    const render::PostCanvasLine& line = canvas.Lines()[index];
    return StringView(reinterpret_cast<const char*>(canvas.Chars().Data()) + line.first,
                      line.count);
}

} // namespace

// 가시화는 후처리 view만 하고, 흐림 품질·양과는 상관없다. 켠 view는 흐리지 않는다.
TEST(Renderer_VisualizeMotionBlurEnable) {
    render::ViewDesc desc = MovingView();
    desc.motionBlurSettings.quality = 0;
    auto view = render::MakeRenderView(desc);
    REQUIRE(view);
    CHECK(render::MotionBlurVisualized(view.Value()));
    CHECK(!render::MotionBlurEnabled(view.Value()));

    render::RenderView plain = view.Value();
    plain.postProcessing = false;
    CHECK(!render::MotionBlurVisualized(plain));
    plain = view.Value();
    plain.visualizeMotionBlur = false;
    CHECK(!render::MotionBlurVisualized(plain));
}

TEST(Renderer_VisualizeMotionBlurValues) {
    render::ViewDesc desc = MovingView();
    desc.cameraLocation = Vec3d(1.0e7 + 100.0, -5000.0, 4096.0);
    desc.frameIndex = 7;
    desc.motionBlurSettings.visualizeMode = 2;
    desc.motionBlurSettings.visualizeDebugInformation = false;
    auto view = render::MakeRenderView(desc);
    REQUIRE(view);
    const render::MotionBlurVisualization values =
        render::MakeMotionBlurVisualization(view.Value(), 0x12u);
    CHECK(values.mode == 2);
    CHECK(!values.debugInformation);
    CHECK(values.frameIndex == 7);
    CHECK(values.previousViewHash == 0x12u);
    CHECK(values.viewHash == render::VisualizedViewHash(view.Value()));
    // 큰 월드 좌표도 격자 주기 안의 작은 값이다(셰이더 float 정밀도).
    const double period = render::VisualizeMotionCheckerPeriod;
    CHECK(static_cast<double>(values.worldOrigin.x) == math::Fmod(1.0e7 + 100.0, period));
    CHECK(static_cast<double>(values.worldOrigin.y) == math::Fmod(-5000.0, period));
    CHECK(values.worldOrigin.z == 0.0f);

    render::PostCanvasText canvas;
    CHECK(render::AddVisualizeMotionBlurLabels(canvas, values) == 0);
    CHECK(canvas.Lines().Size() == 0);
}

// 행렬 hash는 16 bit이고, 같은 view면 같고, 옮기거나 돌리면 다르다.
TEST(Renderer_VisualizedViewHash) {
    render::ViewDesc desc = MovingView();
    auto base = render::MakeRenderView(desc);
    auto same = render::MakeRenderView(desc);
    desc.cameraLocation = Vec3d(1.0, 0.0, 0.0);
    auto moved = render::MakeRenderView(desc);
    REQUIRE(base && same && moved);
    const uint32 hash = render::VisualizedViewHash(base.Value());
    CHECK(hash <= 0xffffu);
    CHECK(render::VisualizedViewHash(same.Value()) == hash);
    CHECK(render::VisualizedViewHash(moved.Value()) != hash);
}

TEST(Renderer_VisualizeMotionBlurLabels) {
    render::MotionBlurVisualization values;
    values.frameIndex = 42;
    values.worldPaused = true;
    values.viewHash = 0x0abcu;
    values.previousViewHash = 0xf00du;
    render::PostCanvasText canvas;
    REQUIRE(render::AddVisualizeMotionBlurLabels(canvas, values) == 7);
    struct Expected {
        const char* text;
        int32 x;
        int32 y;
    };
    const Expected expected[] = {{"Visualize MotionBlur", 20, 52},
                                 {"FrameNo:", 20, 66},
                                 {"42", 220, 66},
                                 {"Paused:", 20, 80},
                                 {"1", 220, 80},
                                 {"ViewMatrix:", 20, 94},
                                 {"View=0abc PrevView=f00d", 220, 94}};
    REQUIRE(canvas.Lines().Size() == 7);
    for (usize index = 0; index < 7; ++index) {
        CHECK(LineText(canvas, index) == StringView(expected[index].text));
        CHECK(canvas.Lines()[index].x == expected[index].x);
        CHECK(canvas.Lines()[index].y == expected[index].y);
        CHECK(canvas.Lines()[index].color.g == 1.0f && canvas.Lines()[index].color.b == 0.0f);
    }
}

// motion blur 가시화는 DOF 가시화 앞, 재투영은 지역 노출 가시화 뒤·upscale 앞이다(UE
// PostProcessing.cpp 순서).
TEST(Renderer_VisualizeMotionStageOrder) {
    using Stage = render::PostChainStage;
    render::PostChainStages stages;
    stages.fxaa = true;
    stages.visualizeMotionBlur = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeMotionBlur);
    stages.visualizeDepthOfField = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeDepthOfField);
    stages.visualizeLocalExposure = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeLocalExposure);
    stages.visualizeReprojection = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeReprojection);
    stages.upscale = true;
    CHECK(render::PostChainLastStage(stages) == Stage::Upscale);
}

// 이전 프레임 hash는 이력이 이어질 때 그 프레임 view의 것, 끊기면 지금 것이다.
TEST(Renderer_VisualizeMotionBlurPreviousView) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, render::RendererDesc{&scheduler, 2});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    render::ViewDesc view = MovingView();
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{7, 1, 0};
    packet.views = Span<const render::ViewDesc>(&view, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    const uint32 first = render::VisualizedViewHash(renderer.Views()[0].view);
    CHECK(renderer.Views()[0].historyReset);
    CHECK(renderer.Views()[0].previousViewHash == first);

    view.cameraLocation = Vec3d(5.0, 0.0, 0.0);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(!renderer.Views()[0].historyReset);
    CHECK(renderer.Views()[0].previousViewHash == first);
    CHECK(render::VisualizedViewHash(renderer.Views()[0].view) != first);
}

} // namespace post_visualize_motion_tests_file
