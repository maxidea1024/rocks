#include "RendererTestMaterials.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostVisualizeDepthOfField.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// DOF 가시화 시험이다(Docs/Design/Renderer 51.5.11절 PP2f).
using namespace rocks;

namespace post_visualize_depth_of_field_tests_file {

namespace {

// 초점 2 m, f/2.8, 가로 화각 90도(세로는 960 × 480이라 tan 반각 0.5)다.
render::ViewDesc VisualizedView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(960, 480);
    desc.bufferSize = desc.renderSize;
    desc.post.cameraFstop = 2.8f;
    desc.post.depthOfField.focalDistance = 200.0f;
    desc.visualizeDepthOfField = true;
    return desc;
}

bool HasLine(const render::PostCanvasText& canvas, usize index, StringView text) noexcept {
    const Span<const render::PostCanvasLine> lines = canvas.Lines();
    if (index >= lines.Size() || lines[index].count != text.ByteCount()) {
        return false;
    }

    for (usize offset = 0; offset < text.ByteCount(); ++offset) {
        if (canvas.Chars()[lines[index].first + offset] !=
            static_cast<uint8>(text.Data()[offset])) {
            return false;
        }
    }

    return true;
}

} // namespace

// 표시를 켠 view는 DOF 대신 가시화를 그린다. DOF를 그리지 않을 view는 가시화도 하지 않는다.
TEST(Renderer_VisualizeDepthOfFieldEnableRules) {
    const auto made = [](const render::ViewDesc& desc) noexcept {
        return render::MakeRenderView(desc).Value();
    };
    CHECK(render::DepthOfFieldVisualized(made(VisualizedView())));
    CHECK(!render::DepthOfFieldEnabled(made(VisualizedView())));

    render::ViewDesc plain = VisualizedView();
    plain.visualizeDepthOfField = false;
    CHECK(!render::DepthOfFieldVisualized(made(plain)));
    CHECK(render::DepthOfFieldEnabled(made(plain)));

    void (*const mutations[])(render::ViewDesc&) = {
        [](render::ViewDesc& d) noexcept { d.depthOfField = false; },
        [](render::ViewDesc& d) noexcept { d.depthOfFieldSettings.quality = 0; },
        [](render::ViewDesc& d) noexcept { d.post.depthOfField.enabled = false; },
        [](render::ViewDesc& d) noexcept { d.viewMode = render::RenderViewMode::Unlit; }};
    for (const auto mutate : mutations) {
        render::ViewDesc desc = VisualizedView();
        mutate(desc);
        const render::RenderView view = made(desc);
        CHECK(!render::DepthOfFieldVisualized(view));
        CHECK(!render::DepthOfFieldEnabled(view));
    }
}

// 값은 View 상수와 같은 거리, 렌즈 모델의 길이(mm)와 투영의 화각이다.
TEST(Renderer_VisualizeDepthOfFieldValues) {
    render::ViewDesc desc = VisualizedView();
    desc.post.depthOfField.focalRegion = 30.0f;
    desc.post.depthOfField.nearTransitionRegion = 0.0f;
    desc.post.depthOfField.farTransitionRegion = 700.0f;
    const render::RenderView view = render::MakeRenderView(desc).Value();
    const render::DepthOfFieldVisualization values = render::MakeDepthOfFieldVisualization(view);
    CHECK(values.focalDistance == 200.0f && values.focalRegion == 30.0f);
    CHECK(values.nearTransition == render::MinDepthOfFieldTransition);
    CHECK(values.farTransition == 700.0f);
    // near 10의 무한 투영은 device Z = 10 ÷ 깊이다.
    const double depth = 1.0 / (10.0 / 640.0 * values.inverseDepth.x + values.inverseDepth.y);
    CHECK(math::Abs(depth - 640.0) < 0.01);
    CHECK(math::Abs(values.fieldOfView.x - 90.0f) < 0.001f);
    CHECK(math::Abs(values.fieldOfView.y - 53.1301f) < 0.001f);
    // 센서 24.576 × 12.288 mm, 초점 거리 = 폭 ÷ 2 ÷ tan 45도다.
    CHECK(math::Abs(values.sensorSize.x - 24.576f) < 0.001f);
    CHECK(math::Abs(values.sensorSize.y - 12.288f) < 0.001f);
    CHECK(math::Abs(values.focalLength - 12.288f) < 0.001f);
}

TEST(Renderer_VisualizeDepthOfFieldLabels) {
    render::ViewDesc desc = VisualizedView();
    desc.post.depthOfField.depthBlurAmount = 1.5f;
    desc.post.depthOfField.depthBlurRadius = 4.0f;
    const render::RenderView view = render::MakeRenderView(desc).Value();
    render::PostCanvasText canvas;
    REQUIRE(render::AddVisualizeDepthOfFieldLabels(
                canvas, render::MakeDepthOfFieldVisualization(view)) == 11);
    CHECK(!canvas.Dropped());
    struct Expected {
        const char* text;
        int32 x;
        int32 y;
    };
    const Expected expected[] = {
        {"Visualize Depth of Field", 20, 32},
        {"Cinematic DOF (blue is far, green is near, black is in focus)", 30, 60},
        {"Focal Distance: 200.00", 30, 88},
        {"Aperture: f/2.80", 30, 102},
        {"Depth Blur (not related to Depth of Field, due to light traveling long distances in "
         "atmosphere)",
         30, 130},
        {"  km for 50%: 1.50", 30, 144},
        {"  Radius (pixels in 1920x): 4.00", 30, 158},
        {"Field Of View in deg.: 90.0 x 53.1", 30, 186},
        {"Focal Length: 12.3 mm", 30, 200},
        {"Squeeze Factor: 1.0", 30, 214},
        {"Sensor: 24.6 x 12.3 mm", 30, 228}};
    REQUIRE(canvas.Lines().Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < canvas.Lines().Size(); ++index) {
        CHECK(HasLine(canvas, index, StringView(expected[index].text)));
        CHECK(canvas.Lines()[index].x == expected[index].x);
        CHECK(canvas.Lines()[index].y == expected[index].y);
    }

    CHECK(canvas.Lines()[0].color.b == 0.0f && canvas.Lines()[0].color.r == 1.0f);
}

TEST(Renderer_VisualizeDepthOfFieldStageOrder) {
    using Stage = render::PostChainStage;
    render::PostChainStages stages;
    stages.visualizeDepthOfField = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeDepthOfField);
    stages.visualizeHdr = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeHdr);
    stages.visualizeHdr = false;
    stages.visualizeLocalExposure = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeLocalExposure);
    stages.visualizeLocalExposure = false;
    stages.upscale = true;
    CHECK(render::PostChainLastStage(stages) == Stage::Upscale);
}

// 광선 축은 DOF·HDR·motion blur 가시화 표시를 켠 view에서 그리지 않는다(UE
// ShouldRenderLightShafts).
TEST(Renderer_VisualizationSkipsLightShafts) {
    render::ViewDesc views[4] = {VisualizedView(), VisualizedView(), VisualizedView(),
                                 VisualizedView()};
    for (uint32 index = 0; index < 4; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].visualizeDepthOfField = index == 1;
        views[index].visualizeHdr = index == 2;
        views[index].visualizeMotionBlur = index == 3;
    }

    // 표시만 보고 정한다: 이 view는 DOF 품질이 0이라 가시화도 하지 않는다.
    views[1].depthOfFieldSettings.quality = 0;
    render::RenderLightAdd light;
    light.id = render::RenderLightId{SlotHandle{0, 1}};
    light.desc.kind = render::RenderLightKind::Directional;
    // 카메라(+X)가 바라보는 쪽에 있는 광원이다.
    light.desc.direction = Vec3d(1.0, 0.0, 0.0);
    light.desc.tangent = Vec3d(0.0, 0.0, 1.0);
    light.desc.lightShaftOcclusion = true;
    light.desc.lightShaftBloom = true;
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, render::RendererDesc{&scheduler, 2});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{7, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 4);
    for (uint32 index = 0; index < 4; ++index) {
        const render::RenderViewResult& view = renderer.Views()[index];
        CHECK(view.lightShaftOcclusion.visible == (index == 0));
        CHECK(view.lightShaftBlooms.Size() == (index == 0 ? 1u : 0u));
    }
}

} // namespace post_visualize_depth_of_field_tests_file
