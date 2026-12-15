#include "Display.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererSettings.h>

namespace breakwater {

using namespace rocks;

namespace {

constexpr auto OutputFormat = graphics::PixelFormat::RGBA8UnormSrgb;
constexpr LogCategory LogDisplay{"Breakwater.Display"};

// 설정 스냅샷은 게임 스레드에서만 읽는다. 렌더 lane에서 CVar를 다시 조회하지 않는다.
render::RendererDesc DescribeRenderer(WorkerScheduler& scheduler, Scene scene) noexcept {
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    if (scene == Scene::Showroom) {
        // 외피를 포함한 실내 전체를 고정 투영한다. 2048² 네 장과 같은 텍셀 수다.
        desc.shadows.fixedCenter = Vec3d(0, 0, 260);
        desc.shadows.fixedRadius = 880;
        desc.shadows.csmResolution = 4096;
        desc.reflectionCaptureResolution = 256;
    }

    // 마을은 정적인 지형과 건물로 구성된다. 전체 비행 경로와 성을 포함한다.
    if (scene == Scene::Citadel) {
        desc.shadows.fixedCenter = Vec3d(-800, 0, 2200);
        desc.shadows.fixedRadius = 10000;
        desc.shadows.fixedFarRadius = 48000;
        desc.shadows.csmResolution = 4096;
    }

    desc.frameSlots = render::DefaultFrameSlots;
    desc.volumetricFog = render::VolumetricFogSettingsFromCVars();
    return desc;
}

render::RendererGpuDesc DescribeGpu(render::EngineRenderResources& resources,
                                    Scene scene) noexcept {
    const bool room = scene == Scene::Showroom;
    render::RendererGpuDesc desc;
    desc.builtinResources = &resources.Builtins();
    desc.screenSpaceReflectionTemporal = scene != Scene::Station;
    desc.reuseUnchangedSkyCapture = room;
    if (scene == Scene::Citadel) {
        desc.volumetricClouds.baseHeightCm = 8800;
        desc.volumetricClouds.thicknessCm = 4000;
        desc.volumetricClouds.coverage = 0.48f;
        desc.volumetricClouds.extinctionPerMeter = 0.15f;
        desc.volumetricClouds.windXMetersPerSecond = 5.8f;
        desc.volumetricClouds.windYMetersPerSecond = 1.5f;
        desc.volumetricClouds.shadowStrength = 0.94f;
    }
    desc.voxelConeTracing = render::VoxelConeTracingSettingsFromCVars();
    desc.voxelConeTracing.relightBudget = 8;
    desc.voxelConeTracing.directional = true;
    desc.voxelConeTracing.fixedVolume = scene != Scene::Station;
    desc.voxelConeTracing.volumeCenter =
        scene == Scene::Citadel ? Vec3d(-1500, 0, 1600) : Vec3d(0, 0, 260);
    return desc;
}

} // namespace

Display::Display(Allocator& allocator, const render::EngineShaderHost& host, Scene scene) noexcept
    : capture_(allocator), allocator_(allocator), host_(host), resources_(allocator),
      ui_(allocator), scheduler_(allocator),
      scenes_(allocator, DescribeRenderer(scheduler_, scene), DescribeGpu(resources_, scene)),
      retired_(allocator), outputs_(allocator) {
}

Result<void> Display::OnLaneStart(render::RenderLaneContext& context) noexcept {
    auto& device = context.Device();
    if (auto opened = resources_.Open(device, host_); !opened) {
        return opened;
    }

    auto cache = UniquePtr<render::PipelineCache>::TryMake(allocator_, allocator_, device);
    // 작은 GPU에서도 프레임별 임시 힙의 빈 공간과 초기 로딩 전용 자원을 오래 잡지 않는다.
    render::GraphResourcePoolConfig poolConfig;
    poolConfig.transientHeapBytes = uint64{16} << 20;
    poolConfig.budgetBytes = uint64{96} << 20;
    poolConfig.transientHeapRetainFrames = 4;
    poolConfig.placedRetainFrames = 8;
    auto pool =
        UniquePtr<render::GraphResourcePool>::TryMake(allocator_, allocator_, device, poolConfig);
    if (!cache || !pool) {
        return Result<void>::Failure(!cache ? cache.Error() : pool.Error());
    }

    cache_ = Move(cache.Value());
    pool_ = Move(pool.Value());
    if (auto opened = scenes_.Open(context.Handles(), *resources_.Shaders(),
                                   resources_.ProjectShaders(), host_.SharedConstantSlots());
        !opened) {
        return opened;
    }

    return ui_.Open(device, *resources_.Shaders(), OutputFormat);
}

void Display::Retire(render::RenderLaneContext& context) noexcept {
    for (const auto handle : retired_) {
        (void)context.Lane().Retire(handle);
    }

    retired_.Clear();
}

void Display::Close(render::RenderLaneContext& context, CloseDisplay&) noexcept {
    auto& display = *static_cast<Display*>(context.Processor());
    display.capture_.Close(context.Device());
    if (display.scenes_.IsOpen()) {
        display.scenes_.Close(context.Device(), display.retired_);
        display.Retire(context);
    }
}

void Display::OnLaneStop(render::RenderLaneContext& context) noexcept {
    if (cache_) {
        cache_->Clear();
        cache_.Reset();
    }

    CloseDisplay close;
    Close(context, close);
    if (pool_) {
        pool_->Clear();
        pool_.Reset();
    }

    ui_.Close(context.Device());
    resources_.Retire(context.Device());
}

void Display::Draw(render::RenderFrameContext& context, Frame& frame) noexcept {
    auto& display = *static_cast<Display*>(context.Processor());
    auto& device = context.Device();
    if (auto resized =
            display.ui_.ResizeWindowSurface(frame.surface, frame.width, frame.height, device);
        !resized) {
        Log::Error(LogDisplay, "Window surface resize to {Width}x{Height} failed: {Error}",
                   frame.width, frame.height, ErrorCodeName(resized.Error()));
        context.ReportFailure(resized.Error());
        return;
    }

    render::RendererDisplayTarget target;
    target.swapChain = display.ui_.WindowSwapChain(frame.surface);
    target.format = OutputFormat;
    render::RenderGraph graph(render::MakeRenderGraphDesc(context, *display.pool_));
    display.outputs_.Clear();
    auto recorded = display.scenes_.Record(device, context.Handles(), graph, *display.cache_,
                                           context.FrameNumber(), frame.scenes, frame.removed,
                                           display.outputs_, display.retired_, &target);
    if (!recorded) {
        Log::Error(LogDisplay, "Scene recording failed: {Error}", ErrorCodeName(recorded.Error()));
        context.ReportFailure(recorded.Error());
    } else if (frame.capture && (!target.written || frame.width != Capture::Width ||
                                 frame.height != Capture::Height ||
                                 !display.capture_.Record(device, graph, target.swapChain))) {
        Log::Error(LogDisplay, "Missing or resized capture target");
        context.ReportFailure(ErrorCode::InvalidArgument);
    } else if (target.written) {
        Capture still(display.allocator_);
        const bool recordedStill = frame.snapshot && still.Record(device, graph, target.swapChain,
                                                                  frame.width, frame.height);
        if (auto executed = graph.Execute(); !executed) {
            Log::Error(LogDisplay, "Frame graph failed: {Detail}", graph.LastError());
            context.ReportFailure(executed.Error());
        } else if (frame.capture && !display.capture_.Write(device)) {
            Log::Error(LogDisplay, "Capture readback or file write failed");
            context.ReportFailure(ErrorCode::IoError);
        } else if (frame.snapshot &&
                   (!recordedStill || !still.WritePng(device, display.allocator_, frame.width,
                                                      frame.height, context.FrameNumber()))) {
            Log::Error(LogDisplay, "Could not save screenshot");
        }
        if (frame.snapshot) {
            still.Close(device);
        }
    }

    // 이전 프레임의 깊이 피라미드와 이력을 이번 그래프가 모두 읽은 뒤 회수한다.
    display.Retire(context);
}

} // namespace breakwater
