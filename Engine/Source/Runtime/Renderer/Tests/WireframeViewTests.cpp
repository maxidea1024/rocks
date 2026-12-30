#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 편집 보기 모드 Wireframe의 장치 능력 규칙이다(Docs/Design/Renderer 42.5c절 RN6c): 렌더러에
// wireframe 채우기가 없으면 Wireframe view를 Lit으로 만들고 Error를 한 번 낸다(조용한 대체가
// 아니다). 능력이 있으면 Wireframe view다.
using namespace rocks;

namespace wireframe_view_tests_file {

namespace {

constexpr char UnsupportedError[] =
    "Wireframe view mode needs DeviceFeatures::wireframeFill; the view {Index}:{Generation} is "
    "drawn as Lit";

class WireframeErrorCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.level == LogLevel::Error && event.messageTemplate == StringView(UnsupportedError)
                ? 1u
                : 0u;
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

} // namespace

TEST(WireframeView_LoweredToLitWithoutDeviceFeature) {
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope drained(reset);
    }

    WireframeErrorCapture capture;
    LogSystem logs(allocator, config);
    REQUIRE(logs.Start() && logs.AddSink(capture));
    LogInstallScope installed(logs);
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    CHECK(!renderer.GetWireframeFill());
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(32, 32);
    view.bufferSize = IntVec2(32, 32);
    view.viewMode = render::RenderViewMode::Wireframe;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = Span<const render::ViewDesc>(&view, 1);
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        REQUIRE(renderer.Views().Size() == 1);
        const render::RenderView& made = renderer.Views()[0].view;
        CHECK(made.viewMode == render::RenderViewMode::Lit);
        CHECK(!made.wireframe && made.lighting);
    }

    (void)logs.Pump();
    CHECK(capture.errors == 1);
    renderer.SetWireframeFill(true);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    const render::RenderView& wire = renderer.Views()[0].view;
    CHECK(wire.viewMode == render::RenderViewMode::Wireframe);
    CHECK(wire.wireframe && !wire.lighting);
    (void)logs.Pump();
    CHECK(capture.errors == 1);
}

} // namespace wireframe_view_tests_file
