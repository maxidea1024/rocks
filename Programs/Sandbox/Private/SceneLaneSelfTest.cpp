#include "SceneLaneSelfTest.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LaneSceneRenderer.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneLaneRenderer.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>
#include <string.h>

// 장면 lane 경로 시험이다(Docs/Design/Renderer 41.6c절 RS14c).
namespace sandbox {

namespace {

constexpr rocks::uint32 SceneLaneSize = 128;
constexpr rocks::uint32 SceneLaneViews = 2;
constexpr rocks::uint64 SceneLaneFrames = 2;
constexpr rocks::uint32 SceneLanePixelBytes = 4;
const rocks::render::RenderSceneId SceneLaneSceneId{16, 1, 0};

// 기하 없는 안개 장면이다(하늘 픽셀이 안개 색 — 머티리얼·메시 없이 장면 pass·후처리 사슬을 지난다).
rocks::render::RenderHeightFogDesc SceneLaneFog() noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = 2.0e-3f;
    fog.inscatteringColor = rocks::Vec3d(0.4, 0.5, 0.6);
    return fog;
}

// view 둘(같은 카메라, 각자 대상)이다.
void FillSceneLaneViews(rocks::render::ViewDesc (&views)[SceneLaneViews],
                        const rocks::render::RenderHandle (&targets)[SceneLaneViews]) noexcept {
    for (rocks::uint32 index = 0; index < SceneLaneViews; ++index) {
        rocks::render::ViewDesc& view = views[index];
        view = rocks::render::ViewDesc{};
        view.id = rocks::render::ViewId{rocks::SlotHandle{index, 1}};
        view.renderSize = rocks::IntVec2(SceneLaneSize, SceneLaneSize);
        view.bufferSize = view.renderSize;
        view.post.antiAliasing = rocks::render::AntiAliasingMethod::None;
        view.post.ambientOcclusionIntensity = 0.0f;
        view.outputTarget = rocks::render::RenderTextureRef{targets[index].slot};
        view.outputTargetSize = view.renderSize;
    }
}

// 시험 처리기다: lane 시작에 엔진 렌더 자원과 장면 lane 렌더러를 연다(Sandbox ScreenRenderer 순서).
class SceneLaneTestProcessor final : public rocks::render::RenderLaneProcessor {
public:
    SceneLaneTestProcessor(rocks::Allocator& allocator,
                           const rocks::render::EngineShaderHost& host) noexcept
        : host_(host), resources_(allocator), scheduler_(allocator),
          scenes_(allocator,
                  rocks::render::RendererDesc{&scheduler_, rocks::render::DefaultFrameSlots},
                  GpuDesc(resources_)) {
    }

    rocks::Result<void> OnLaneStart(rocks::render::RenderLaneContext& context) noexcept override {
        if (auto opened = resources_.Open(context.Device(), host_); !opened) {
            return opened;
        }

        return scenes_.Open(context, *resources_.Shaders(), resources_.ProjectShaders(),
                            host_.SharedConstantSlots());
    }

    void OnLaneStop(rocks::render::RenderLaneContext& context) noexcept override {
        scenes_.Close(context);
        resources_.Retire(context.Device());
    }

    rocks::render::EngineRenderResources* EngineResources() noexcept override {
        return &resources_;
    }

    rocks::render::SceneLaneRenderer& Scenes() noexcept {
        return scenes_;
    }

    rocks::render::EngineRenderResources& Resources() noexcept {
        return resources_;
    }

    static rocks::render::RendererGpuDesc
    GpuDesc(rocks::render::EngineRenderResources& resources) noexcept {
        rocks::render::RendererGpuDesc desc;
        desc.builtinResources = &resources.Builtins();
        return desc;
    }

private:
    const rocks::render::EngineShaderHost& host_;
    rocks::render::EngineRenderResources resources_;
    rocks::WorkerScheduler scheduler_;
    rocks::render::SceneLaneRenderer scenes_;
};

// lane에서 view 출력 대상(RGBA8 sRGB 렌더 타깃)을 만들어 handle에 잇는다.
struct SceneLaneTargetTask {
    rocks::render::RenderHandle handle;
};

void CreateSceneLaneTarget(rocks::render::RenderLaneContext& context,
                           SceneLaneTargetTask& task) noexcept {
    rocks::graphics::TextureDesc desc;
    desc.width = SceneLaneSize;
    desc.height = SceneLaneSize;
    desc.format = rocks::render::RendererDisplayFormat;
    desc.usage = rocks::graphics::TextureUsage::RenderTarget;
    auto created = context.Device().CreateTexture(desc, rocks::Span<const rocks::uint8>());
    if (!created) {
        (void)context.Handles().MarkFailed(task.handle, created.Error());
        return;
    }

    if (!context.Handles().BindTexture(task.handle, created.Value())) {
        context.Device().Retire(created.Value());
    }
}

bool ReadSceneLaneTarget(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                         rocks::render::RenderHandle handle,
                         rocks::Array<rocks::uint8>& out) noexcept {
    auto texture = handles.Texture(handle);
    const rocks::usize bytes =
        static_cast<rocks::usize>(SceneLaneSize) * SceneLaneSize * SceneLanePixelBytes;
    return texture && out.TryResize(bytes) &&
           device.ReadTexture(texture.Value(), 0, 0, out.View()).IsOk();
}

bool SameBytes(const rocks::Array<rocks::uint8>& left,
               const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() && !left.IsEmpty() &&
           memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

} // namespace

} // namespace sandbox

ROCKS_LANE_TRANSFERABLE(sandbox::SceneLaneTargetTask);

namespace sandbox {

void RunSceneLaneChecks(const char* name, rocks::graphics::Device& device,
                        rocks::Allocator& allocator, const rocks::render::EngineShaderHost& host,
                        SceneLaneCheck check) noexcept {
    namespace render = rocks::render;
    SceneLaneTestProcessor processor(allocator, host);
    render::RenderLane lane(allocator, device);
    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Inline;
    config.processor = &processor;
    const bool started = lane.Start(config).IsOk();
    check(started, "scene lane: the inline render lane starts with the scene lane renderer");
    if (!started) {
        return;
    }

    // 대상 넷: lane 경로 둘, 직접 경로 둘.
    render::RenderHandle laneTargets[SceneLaneViews] = {};
    render::RenderHandle directTargets[SceneLaneViews] = {};
    bool targetsPosted = true;
    for (rocks::uint32 index = 0; index < SceneLaneViews * 2; ++index) {
        auto reserved = lane.ReserveHandle(render::RenderResourceKind::Texture);
        targetsPosted =
            targetsPosted && reserved &&
            lane.PostResource(SceneLaneTargetTask{reserved.Value()}, &CreateSceneLaneTarget).IsOk();
        if (reserved) {
            (index < SceneLaneViews ? laneTargets[index] : directTargets[index - SceneLaneViews]) =
                reserved.Value();
        }
    }

    check(targetsPosted, "scene lane: the output targets are created on the lane");
    const render::RenderHeightFogDesc fog = SceneLaneFog();
    render::LaneSceneRenderer scenes(lane, processor.Scenes());
    bool submitted = targetsPosted;
    for (rocks::uint64 frame = 0; submitted && frame < SceneLaneFrames; ++frame) {
        auto begun = scenes.BeginFrame();
        if (!begun) {
            submitted = false;
            break;
        }

        rocks::FrameArena& arena = begun.Value().Arena();
        auto packets = arena.TryNewArray<render::RendererFramePacket>(1);
        auto views = arena.TryNewArray<render::ViewDesc>(SceneLaneViews);
        if (!packets || !views) {
            scenes.Abandon(rocks::Move(begun.Value()));
            submitted = false;
            break;
        }

        render::ViewDesc filled[SceneLaneViews];
        FillSceneLaneViews(filled, laneTargets);
        for (rocks::uint32 index = 0; index < SceneLaneViews; ++index) {
            views.Value()[index] = filled[index];
        }

        render::RendererFramePacket& packet = packets.Value()[0];
        packet.scene = SceneLaneSceneId;
        packet.views = rocks::Span<const render::ViewDesc>(views.Value().Data(), SceneLaneViews);
        if (frame == 0) {
            packet.changes.fogChanged = true;
            packet.changes.fog = fog;
        }

        submitted =
            scenes
                .Submit(rocks::Move(begun.Value()),
                        rocks::Span<const render::RendererFramePacket>(packets.Value().Data(), 1),
                        rocks::Span<const render::RenderSceneId>())
                .IsOk();
    }

    check(submitted && lane.Drain(render::RenderDrainReason::Test).IsOk(),
          "scene lane: two scene frames are submitted and processed");
    const render::SceneLaneRendererStats stats = processor.Scenes().Stats();
    check(stats.framesRendered == SceneLaneFrames && stats.framesFailed == 0 &&
              stats.lastOutputViews == SceneLaneViews,
          "scene lane: the lane renderer draws every frame with both views");

    // 직접 경로(Inline 모드라 장치·handle 표는 이 스레드가 쓴다 — lane이 비어 있다).
    rocks::Array<render::RenderHandle> directRetired(allocator);
    bool directOk = false;
    {
        rocks::WorkerScheduler scheduler(allocator);
        render::Renderer renderer(allocator,
                                  render::RendererDesc{&scheduler, render::DefaultFrameSlots});
        render::RendererGpu gpu(allocator, renderer,
                                SceneLaneTestProcessor::GpuDesc(processor.Resources()));
        render::PipelineCache cache(allocator, device);
        render::GraphResourcePool pool(allocator, device);
        rocks::FrameArena arena(allocator);
        directOk = gpu.Open(*processor.Resources().Shaders(),
                            processor.Resources().ProjectShaders(), host.SharedConstantSlots())
                       .IsOk();
        render::ViewDesc views[SceneLaneViews];
        FillSceneLaneViews(views, directTargets);
        for (rocks::uint64 frame = 1; directOk && frame <= SceneLaneFrames; ++frame) {
            render::RendererFramePacket packet;
            packet.scene = SceneLaneSceneId;
            packet.views = rocks::Span<const render::ViewDesc>(views, SceneLaneViews);
            if (frame == 1) {
                packet.changes.fogChanged = true;
                packet.changes.fog = fog;
            }

            render::RenderGraphDesc graphDesc;
            graphDesc.device = &device;
            graphDesc.handles = &lane.Handles();
            graphDesc.pool = &pool;
            graphDesc.arena = &arena;
            graphDesc.frame = frame;
            {
                // 그래프는 arena를 쓰므로 arena Reset 전에 소멸해야 한다.
                render::RenderGraph graph(graphDesc);
                rocks::Array<render::RendererSceneOutput> outputs(allocator);
                directOk = renderer.ApplyFrame(packet, frame).IsOk() &&
                           gpu.UploadScene(device, lane.Handles(), SceneLaneSceneId).IsOk() &&
                           gpu.AddScenePasses(device, lane.Handles(), graph, cache,
                                              SceneLaneSceneId, outputs, directRetired)
                               .IsOk() &&
                           graph.Execute().IsOk();
            }

            directOk = directOk && device.WaitIdle().IsOk();
            (void)arena.Reset();
        }

        gpu.Close(device, directRetired);
        cache.Clear();
    }

    check(directOk, "scene lane: the direct renderer path draws the same frames");
    rocks::Array<rocks::uint8> laneFirst(allocator);
    rocks::Array<rocks::uint8> laneSecond(allocator);
    rocks::Array<rocks::uint8> directFirst(allocator);
    const bool read = device.WaitIdle().IsOk() &&
                      ReadSceneLaneTarget(device, lane.Handles(), laneTargets[0], laneFirst) &&
                      ReadSceneLaneTarget(device, lane.Handles(), laneTargets[1], laneSecond) &&
                      ReadSceneLaneTarget(device, lane.Handles(), directTargets[0], directFirst);
    check(read, "scene lane: the output targets read back");
    if (read) {
        // 지우기 색(검정 불투명)이 아니고 안개 색이 칠해졌다.
        const rocks::uint8* center =
            laneFirst.Data() +
            ((SceneLaneSize / 2) * SceneLaneSize + SceneLaneSize / 2) * SceneLanePixelBytes;
        const bool drawn = center[0] != 0 || center[1] != 0 || center[2] != 0;
        printf("    %s scene lane: center (%u, %u, %u), views same %s, lane = direct %s\n", name,
               center[0], center[1], center[2], SameBytes(laneFirst, laneSecond) ? "yes" : "no",
               SameBytes(laneFirst, directFirst) ? "yes" : "no");
        check(drawn, "scene lane: the lane target shows the fog color, not the clear color");
        check(SameBytes(laneFirst, laneSecond), "scene lane: both lane views write the same image");
        check(SameBytes(laneFirst, directFirst),
              "scene lane: the lane path equals the direct renderer path byte for byte");
    }

    for (const render::RenderHandle handle : directRetired) {
        (void)lane.Retire(handle);
    }

    for (rocks::uint32 index = 0; index < SceneLaneViews; ++index) {
        (void)lane.Retire(laneTargets[index]);
        (void)lane.Retire(directTargets[index]);
    }

    const bool shut = lane.Shutdown().IsOk();
    check(shut && lane.Handles().Count() == 0,
          "scene lane: the lane shuts down with no remaining handles");
}

} // namespace sandbox
