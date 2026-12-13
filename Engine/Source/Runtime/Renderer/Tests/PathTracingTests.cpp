#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/PathTracing.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS11b PathTracing 골격 시험이다(Docs/Design/Renderer 35.2절 — UE PathTracingInvalidate·대화형
// 리셋· FPathTracingConfig::IsDifferent): 리셋 규칙(처음·장면 무효화·카메라 각 0.18°·위치 0.001 cm
// 경계·투영· 사각형·설정·cut·강제), 표본 진행과 상한, 렌더러 장면 무효화 카운터(변경 있는
// packet만), PathTracing view는 그리지 않고(Unsupported) Error 한 번, 같은 packet의 Raster view는
// 그대로.
using namespace rocks;

namespace path_tracing_tests_file {

namespace {

constexpr char UnsupportedError[] =
    "Path traced view {Index}:{Generation} is not rendered: no path tracer is available "
    "(hardware ray tracing or compute fallback)";

class PathTracingErrorCapture final : public RuntimeLogSink {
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

// view Z 축으로 degrees만큼 돈 회전(translated world → view)이다.
Mat4d RotationAboutViewAxis(double degrees) noexcept {
    const double radians = math::DegreesToRadians(degrees);
    Mat4d out = Mat4d::Identity();
    out.At(0, 0) = math::Cos(radians);
    out.At(0, 1) = -math::Sin(radians);
    out.At(1, 0) = math::Sin(radians);
    out.At(1, 1) = math::Cos(radians);
    return out;
}

render::PathTracingFrame BaseFrame() noexcept {
    render::PathTracingFrame frame;
    frame.sceneInvalidation = 7;
    frame.cameraLocation = Vec3d(100.0, 0.0, 0.0);
    frame.viewRectMin = IntVec2(0, 0);
    frame.renderSize = IntVec2(64, 64);
    frame.settings.samplesPerPixel = 16;
    return frame;
}

bool ResetsAfter(const render::PathTracingFrame& next) noexcept {
    render::PathTracingAccumulation accumulation;
    (void)render::AdvancePathTracingAccumulation(accumulation, BaseFrame());
    return render::PathTracingShouldReset(accumulation, next);
}

} // namespace

// 같은 입력이면 리셋하지 않고, 각 입력이 문턱을 넘으면 리셋한다(카메라 각 0.18°·위치 0.001 cm는 UE
// IsLargeCameraMovement 문턱 — 경계 안쪽은 그대로).
TEST(PathTracing_ResetRules) {
    render::PathTracingAccumulation fresh;
    CHECK(render::PathTracingShouldReset(fresh, BaseFrame()));
    CHECK(!ResetsAfter(BaseFrame()));

    render::PathTracingFrame frame = BaseFrame();
    frame.sceneInvalidation = 8;
    CHECK(ResetsAfter(frame));

    frame = BaseFrame();
    frame.translatedWorldToView = RotationAboutViewAxis(0.17);
    CHECK(!ResetsAfter(frame));
    frame.translatedWorldToView = RotationAboutViewAxis(0.19);
    CHECK(ResetsAfter(frame));

    frame = BaseFrame();
    frame.cameraLocation = Vec3d(100.0009, 0.0, 0.0);
    CHECK(!ResetsAfter(frame));
    frame.cameraLocation = Vec3d(100.0011, 0.0, 0.0);
    CHECK(ResetsAfter(frame));

    frame = BaseFrame();
    frame.viewToClipNoJitter.At(0, 0) = 1.5;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.viewRectMin = IntVec2(1, 0);
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.renderSize = IntVec2(64, 32);
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.samplesPerPixel = 32;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.maxBounces = 4;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.cut = true;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.forceReset = true;
    CHECK(ResetsAfter(frame));

    // 후처리 설정이 누적 설정이 된다.
    render::PostSettings post;
    post.pathTracingSamplesPerPixel = 5;
    post.pathTracingMaxBounces = 3;
    const render::PathTracingSettings settings = render::PathTracingSettingsOf(post);
    CHECK(settings.samplesPerPixel == 5 && settings.maxBounces == 3);
}

// 표본 번호는 0부터 오르고 목표 표본 수에서 멈추며, 리셋이면 0으로 돌아간다.
TEST(PathTracing_AccumulationAdvancesAndStops) {
    render::PathTracingFrame frame = BaseFrame();
    frame.settings.samplesPerPixel = 3;
    render::PathTracingAccumulation accumulation;
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 0);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 1);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 2);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 3);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 3);
    CHECK(accumulation.sampleIndex == 3);
    frame.sceneInvalidation = 99;
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 0);
    CHECK(accumulation.sampleIndex == 1);
}

// 장면 무효화 값은 장면을 바꾸는 packet마다 하나 오르고 빈 packet·로드 대기 수만 있는 packet은
// 그대로다. PathTracing view는 그리지 않고(Views에 없음) Error를 한 번 남기며 Raster view는 그린다.
TEST(PathTracing_RendererInvalidationAndUnsupportedViews) {
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope drained(reset);
    }

    PathTracingErrorCapture capture;
    LogSystem logs(allocator, config);
    REQUIRE(logs.Start() && logs.AddSink(capture));
    LogInstallScope installed(logs);
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::ViewDesc views[2];
    for (uint32 index = 0; index < 2; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(32, 32);
        views[index].bufferSize = IntVec2(32, 32);
    }

    views[1].renderMode = render::RenderMode::PathTracing;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = Span<const render::ViewDesc>(views, 2);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 0);
    CHECK(renderer.Views().Size() == 1 && renderer.Views()[0].view.id == views[0].id);
    CHECK(renderer.UnsupportedViewCount() == 1);

    packet.changes.pendingLoads = 3;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 0);
    packet.changes.pendingLoads = 0;
    packet.changes.fogChanged = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 1);
    packet.changes.fogChanged = false;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 1);
    CHECK(renderer.UnsupportedViewCount() == 4);
    (void)logs.Pump();
    CHECK(capture.errors == 1);
    // skinned pose 목록도 장면을 바꾼다(38.5b절 RS12b — 없는 인스턴스면 장면이 거부하고 Error).
    const render::RenderSkinBone bone;
    const render::RenderSkinPose poses[] = {{render::RenderInstanceId{SlotHandle{0, 1}},
                                             Span<const render::RenderSkinBone>(&bone, 1),
                                             false,
                                             {}}};
    packet.changes.skinPoses = Span<const render::RenderSkinPose>(poses, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 2);
}

} // namespace path_tracing_tests_file
