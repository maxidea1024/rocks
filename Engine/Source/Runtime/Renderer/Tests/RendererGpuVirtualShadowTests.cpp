#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../../RenderBase/Tests/CapturedLogs.h"
#include "FrameShaderLayouts.h"
#include "RendererTestMaterials.h"
#include "VirtualShadowGpuBench.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSharedSlots.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/RendererVirtualShadowsGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowHiddenStats.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowPoolPressure.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 렌더러의 프레임이 가상 그림자의 pass를 넣는 차례를 기록 장치로
// 확인한다(Docs/Design/VirtualShadows 8.2·8.5절): 화면마다 요청, 할당, 그리기, 합치기를 돌고,
// 셰이더가 없거나 실패하면 atlas로 돌아간다. 그림의 값은 실제 장치의 자기 시험이 본다.
namespace rocks::render::renderer_gpu_virtual_shadow_tests {

using render::testing::CapturedLogs;

// 화면 하나가 차례로 넣는 pass다(8.5절). 사이에 다른 pass가 있어도 된다.
constexpr StringView ViewPasses[] = {
    "Renderer.VirtualShadowCopyMaps",      "Renderer.VirtualShadowMarkPages",
    "Renderer.VirtualShadowUpdatePages",   "Renderer.VirtualShadowSortPages",
    "Renderer.VirtualShadowCountRequests", "Renderer.VirtualShadowAllocatePages",
    "Renderer.VirtualShadowLinkPages",     "Renderer.VirtualShadowPreparePages",
    "Renderer.VirtualShadowInitPages",     "Renderer.VirtualShadowStats",
    "Renderer.VirtualShadowCullMeshes",    "Renderer.VirtualShadowNoteOverflow",
    "Renderer.VirtualShadowMeshArguments", "Renderer.VirtualShadowSortMeshes",
    "Renderer.VirtualShadowMeshes",        "Renderer.VirtualShadowMergePages",
};

bool HasVirtualShadowPass(const Bench& bench) noexcept {
    for (const StringView pass : bench.passes) {
        if (frame_shader_layouts::StartsWith(pass, "Renderer.VirtualShadow")) {
            return true;
        }
    }

    return false;
}

constexpr char Unavailable[] =
    "Virtual shadow maps cannot be drawn ({Stage}: {Reason}); the shadow atlas is used until the "
    "engine shaders are opened again or the settings change";

constexpr char PoolIsFull[] =
    "The virtual shadow pool of {Pool} pages is full even with every shadow {Bias} levels coarser: "
    "{Failed} pages were not drawn, so their shadows are coarser still or missing. Raise "
    "render.virtual_shadows.max_pages or lower the shadow resolution";

TEST(RendererGpuVirtualShadow_DrawsEveryViewInOrder) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    REQUIRE(bench.gpu.HasVirtualShadowShaders());
    bench.viewCount = 2;
    // 둘째 프레임부터는 지난 프레임의 풀과 목록을 이어 쓴다.
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(frame == 0 ? bench.Start() : bench.Frame());
        REQUIRE(bench.renderer.VirtualShadows().ViewCount() == 2);
        usize last = 0;
        for (usize view = 0; view < 2; ++view) {
            for (const StringView pass : ViewPasses) {
                const usize place = bench.IndexOf(pass, view);
                CHECK(place < bench.passes.Size() && place >= last);
                last = place;
            }
        }

        for (const StringView pass : ViewPasses) {
            CHECK(bench.Count(pass) == 2);
        }

        // 프레임을 여는 pass는 장면의 앞쪽 pass보다 먼저다. 지난 표를 읽는 곳이 거기 있다.
        CHECK(bench.Count("Renderer.VirtualShadowClearStats") == 1);
        CHECK(bench.IndexOf("Renderer.VirtualShadowClearStats") <
              bench.IndexOf("Renderer.DepthPrepass"));
        // 다시 그릴 범위는 화면이 몇이든 한 번, 페이지를 처음 되쓰기 전에 정한다.
        CHECK(bench.Count("Renderer.VirtualShadowPlanRedraw") == 1);
        CHECK(bench.IndexOf("Renderer.VirtualShadowPlanRedraw") <
              bench.IndexOf("Renderer.VirtualShadowUpdatePages"));
        // GBuffer를 만들지 않은 화면은 화소로 요청하지 않는다.
        CHECK(bench.Count("Renderer.VirtualShadowRequest") == 0);
    }

    // 물체가 움직이면 첫 화면만 페이지를 버린다. 가만있으면 버리지 않는다.
    RenderInstanceTransform moved;
    moved.id = RenderInstanceId{SlotHandle{1, 1}};
    moved.localToWorld = Mat4d::Translation(Vec3d(1000.0, 60.0, 0.0));
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Frame(changes));
    constexpr StringView Invalidate = "Renderer.VirtualShadowInvalidate";
    CHECK(bench.Count(Invalidate) == 1);
    CHECK(bench.IndexOf(Invalidate) < bench.IndexOf("Renderer.VirtualShadowUpdatePages"));
    CHECK(bench.IndexOf(Invalidate) > bench.IndexOf("Renderer.VirtualShadowClearRun"));
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(bench.Count(Invalidate) == 0);
    CHECK(logs.CountAll(LogLevel::Error) == 0);
}

// 프레임 하나를 돌고, 보통 메시를 고르는 dispatch의 수와 그 가운데 HZB를 보는 것의 수를 준다.
struct MeshCulls {
    uint32 count = 0;
    uint32 occluded = 0;
};

bool RunMeshCulls(Bench& bench, MeshCulls& out) noexcept {
    const usize before = bench.graphs.device.DispatchInputs().Size();
    bench.graphs.device.KeepDrawInputs(true);
    const bool done = bench.Frame();
    bench.graphs.device.KeepDrawInputs(false);
    const auto dispatches = bench.graphs.device.DispatchInputs();
    out = {};
    for (usize index = before; index < dispatches.Size(); ++index) {
        VirtualShadowMeshConstants constants{};
        if (dispatches[index].constantBytes != sizeof(constants)) {
            continue;
        }

        platform::MemoryCopy(&constants, dispatches[index].constants, sizeof(constants));
        const shader::ShaderUint4& sizes = constants.virtualShadowMeshSizes;
        // 인스턴스 셋이 묶음 하나에 든다.
        if (sizes.x == 1 && sizes.z == VirtualShadowMeshInitialItems &&
            sizes.w == VirtualShadowPoolRowPages(bench.settings.virtualShadows.maxPages)) {
            ++out.count;
            out.occluded += constants.virtualShadowMeshCameraLow.w == 1.0f ? 1u : 0u;
        }
    }

    return done;
}

// 막는 물체의 HZB는 설정을 따라 만들고 놓는다. 보통 메시는 있을 때만 본다(11장).
TEST(RendererGpuVirtualShadow_OcclusionFollowsTheSetting) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    bench.viewCount = 2;
    constexpr StringView NewTexture = "Renderer.VirtualShadowNewHzb";
    REQUIRE(bench.Start());
    CHECK(bench.Count(NewTexture) == 1);
    MeshCulls culls;
    // 화면마다 고르기와 인자의 dispatch가 하나씩이다.
    REQUIRE(RunMeshCulls(bench, culls));
    CHECK(bench.Count(NewTexture) == 0);
    CHECK(culls.count == 4 && culls.occluded == 4);
    // Polyte가 없는 장면이라 만들 것은 없다.
    CHECK(bench.Count("Renderer.VirtualShadowBuildHzb") == 0);

    bench.settings.virtualShadows.occlusion = false;
    bench.renderer.SetSystemSettings(bench.settings);
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(RunMeshCulls(bench, culls));
        CHECK(culls.count == 4 && culls.occluded == 0);
        CHECK(bench.Count(NewTexture) == 0);
    }

    bench.settings.virtualShadows.occlusion = true;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(RunMeshCulls(bench, culls));
    CHECK(culls.count == 4 && culls.occluded == 4);
    CHECK(bench.Count(NewTexture) == 1);
    CHECK(logs.CountAll(LogLevel::Error) == 0 && logs.CountAll(LogLevel::Warning) == 0);
}

// 가려진 수는 화면들의 것을 더한다. 장치가 준 판은 칸마다 같은 값이다.
TEST(RendererGpuVirtualShadow_ReportsTheHiddenMeshes) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    bench.viewCount = 2;
    REQUIRE(bench.Start());
    CHECK(bench.gpu.VirtualShadowHiddenOf(Scene).meshes == 0);
    bench.graphs.device.SetReadbackFill(1);
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(bench.Frame());
    }

    const VirtualShadowHiddenStats hidden = bench.gpu.VirtualShadowHiddenOf(Scene);
    CHECK(hidden.meshes == 2 * 0x01010101u);
    // 그린 Polyte가 없다.
    CHECK(hidden.polyteInstances == 0 && hidden.polyteNodes == 0 && hidden.polyteClusters == 0);
    // 모르는 장면은 0이다.
    CHECK(bench.gpu.VirtualShadowHiddenOf(RenderSceneId{34, 1, 0}).meshes == 0);
}

// GPU가 센 수가 넘침을 알리면 치우침이 오르고, 상한에서도 넘칠 때만 한 번 알린다.
TEST(RendererGpuVirtualShadow_CoarsensWhileThePoolIsFull) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    REQUIRE(bench.Start());
    CHECK(bench.renderer.VirtualShadows().PoolBias() == 0.0);
    bench.graphs.device.SetReadbackFill(1);
    uint32 raisedAt = 0;
    for (uint32 frame = 1; frame <= 12; ++frame) {
        REQUIRE(bench.Frame());
        const bool raised = bench.renderer.VirtualShadows().PoolBias() == VirtualShadowMaxPoolBias;
        raisedAt = raised && raisedAt == 0 ? frame : raisedAt;
        // 올린 치우침으로 잰 수가 온 뒤에야 알린다.
        const float measured = bench.gpu.VirtualShadowStatsOf(Scene).poolBias;
        CHECK(measured == 0.0f || measured == static_cast<float>(VirtualShadowMaxPoolBias));
        CHECK(logs.Count(LogLevel::Warning, PoolIsFull) == (measured > 0.0f ? 1u : 0u));
    }

    CHECK(raisedAt > 1 && raisedAt < 8);
    CHECK(logs.Count(LogLevel::Warning, PoolIsFull) == 1);
    CHECK(logs.CountAll(LogLevel::Error) == 0);
}

TEST(RendererGpuVirtualShadow_WithoutShadersUsesTheAtlas) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    HeapBench heap(AllFeatures & ~shader::ShaderFeaturePixelStorage);
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    CHECK(!bench.gpu.HasVirtualShadowShaders());
    REQUIRE(bench.Start());
    CHECK(bench.renderer.VirtualShadows().Maps() == nullptr);
    CHECK(!bench.renderer.Shadows().views.IsEmpty());
    CHECK(!HasVirtualShadowPass(bench));
    CHECK(logs.CountAll(LogLevel::Error) == 0);
}

TEST(RendererGpuVirtualShadow_FailureUsesTheAtlasUntilReopened) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    bench.viewCount = 2;
    REQUIRE(bench.Start());

    // 메시 목록이 버퍼 하나에 들어가지 않는 장치다. 첫 화면에서 멈추고 둘째 화면은 열지 않는다.
    graphics::DeviceLimits& limits = bench.graphs.device.MutableCaps().limits;
    const uint64 bufferBytes = limits.bufferBytes;
    limits.bufferBytes = 0;
    REQUIRE(bench.Frame());
    CHECK(bench.Count("Renderer.VirtualShadowInitPages") == 1);
    CHECK(bench.Count("Renderer.VirtualShadowMeshes") == 0);
    CHECK(logs.Count(LogLevel::Error, Unavailable) == 1);

    limits.bufferBytes = bufferBytes;
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(bench.Frame());
        CHECK(bench.renderer.VirtualShadows().Maps() == nullptr);
        CHECK(!bench.renderer.Shadows().views.IsEmpty());
        CHECK(!HasVirtualShadowPass(bench));
    }

    CHECK(logs.Count(LogLevel::Error, Unavailable) == 1);
    // 셰이더를 다시 열면 그다음 프레임부터 다시 쓴다.
    REQUIRE(bench.gpu.Open(bench.shaders.set, nullptr, bench.slots));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(bench.renderer.VirtualShadows().ViewCount() == 2);
    CHECK(bench.Count("Renderer.VirtualShadowMeshes") == 2);
    CHECK(logs.Count(LogLevel::Error, Unavailable) == 1);
}

TEST(RendererVirtualShadowsGpu_ChecksTheOrderAndReleasesIdleScenes) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    REQUIRE(bench.Start());

    LightGridPipelines scans;
    REQUIRE(PrepareLightGridPipelines(bench.shaders.set, bench.cache, scans));
    RendererVirtualShadowsGpu shadows(bench.graphs.allocator);
    Array<RenderHandle> retired(bench.graphs.allocator);
    RenderGraph graph(bench.graphs.Next());
    SceneGpuFrame frame{bench.graphs.device,
                        bench.graphs.handles,
                        graph,
                        bench.cache,
                        bench.shaders.set,
                        retired,
                        1000};
    VirtualShadowFrameInputs inputs;
    inputs.scene = Scene;
    inputs.scans = &scans;
    const auto isOrderError = [](const auto& result) noexcept {
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    // 그릴 화면이 없으면 열지 않아도 된다.
    CHECK(shadows.BeginFrame(frame, inputs));
    CHECK(!shadows.IsDrawing());
    inputs.shadows = &bench.renderer.VirtualShadows();
    CHECK(isOrderError(shadows.BeginFrame(frame, inputs)));
    CHECK(!shadows.IsDrawing());

    REQUIRE(shadows.Open(bench.shaders.set, bench.slots));
    REQUIRE(shadows.BeginFrame(frame, inputs));
    CHECK(shadows.IsDrawing());
    ConstantBlock sceneConstants(bench.graphs.allocator,
                                 shader::ShaderParameterLayoutOf<SceneConstants>(),
                                 ConstantBlockLifetime::PerFrame);
    VirtualShadowViewInputs view;
    view.sceneConstants = &sceneConstants;
    CHECK(isOrderError(shadows.BeginView(frame, view)));
    CHECK(isOrderError(shadows.AddMeshes(frame, {}, {}, {})));
    CHECK(isOrderError(shadows.AddPolyte(frame, {})));
    CHECK(isOrderError(shadows.EndView(frame)));

    view.view = &bench.renderer.Views()[0];
    const auto target = shadows.BeginView(frame, view);
    REQUIRE(target);
    CHECK(target.Value().bindings != nullptr && target.Value().pool != nullptr);
    CHECK(isOrderError(shadows.BeginView(frame, view)));
    CHECK(shadows.EndView(frame));
    // 화면은 하나뿐이다.
    CHECK(isOrderError(shadows.BeginView(frame, view)));
    CHECK(isOrderError(shadows.EndView(frame)));
    CHECK(graph.Execute());
    CHECK(retired.IsEmpty());

    // 쓰지 않은 프레임이 넘으면 풀을 놓는다.
    inputs.shadows = nullptr;
    RenderGraph idleGraph(bench.graphs.Next());
    SceneGpuFrame kept{bench.graphs.device,
                       bench.graphs.handles,
                       idleGraph,
                       bench.cache,
                       bench.shaders.set,
                       retired,
                       1000 + VirtualShadowIdleFrames};
    CHECK(shadows.BeginFrame(kept, inputs));
    CHECK(retired.IsEmpty());
    SceneGpuFrame idle{bench.graphs.device,
                       bench.graphs.handles,
                       idleGraph,
                       bench.cache,
                       bench.shaders.set,
                       retired,
                       1001 + VirtualShadowIdleFrames};
    CHECK(shadows.BeginFrame(idle, inputs));
    CHECK(!retired.IsEmpty());
    const usize released = retired.Size();
    shadows.Release(bench.graphs.device, retired);
    CHECK(retired.Size() == released);
}

// 버퍼를 기다리느라 그리지 못한 물체는, 버퍼가 온 뒤 한 번 그릴 때까지 프레임마다 페이지를 버린다.
TEST(RendererGpuVirtualShadow_PendingMeshesAreDrawnWhenTheyArrive) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    auto waiting = bench.graphs.handles.Reserve(RenderResourceKind::Buffer);
    REQUIRE(waiting && bench.Start(waiting.Value()));
    constexpr StringView Invalidate = "Renderer.VirtualShadowInvalidate";
    constexpr StringView Meshes = "Renderer.VirtualShadowMeshes";
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(bench.Frame());
        CHECK(bench.Count(Invalidate) == 1 && bench.Count(Meshes) == 0);
    }

    bench.Bind(waiting.Value());
    REQUIRE(bench.Frame());
    CHECK(bench.Count(Invalidate) == 1 && bench.Count(Meshes) == 1);
    REQUIRE(bench.Frame());
    CHECK(bench.Count(Invalidate) == 0 && bench.Count(Meshes) == 1);
}

// 읽지 못한 버퍼는 기다려도 오지 않는다. 매 프레임 헛되이 다시 그리지 않는다.
TEST(RendererGpuVirtualShadow_FailedMeshesAreLeftOut) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    auto failed = bench.graphs.handles.Reserve(RenderResourceKind::Buffer);
    REQUIRE(failed && bench.graphs.handles.MarkFailed(failed.Value(), ErrorCode::IoError));
    REQUIRE(bench.Start(failed.Value()) && bench.Frame() && bench.Frame());
    CHECK(bench.Count("Renderer.VirtualShadowInvalidate") == 0);
    CHECK(bench.Count("Renderer.VirtualShadowMeshes") == 0);
}

// 실행할 때 묶지 못한 그리기가 있던 프레임의 다음과, Polyte를 그리는 설정이 바뀐 프레임, 캐시를
// 끈 프레임에는 모든 페이지를 버린다.
// 앞쪽 pass가 읽는 지난 표는 그대로다.
TEST(RendererVirtualShadowsGpu_FailedDrawsDiscardEveryPage) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened && bench.Start());
    LightGridPipelines scans;
    REQUIRE(PrepareLightGridPipelines(bench.shaders.set, bench.cache, scans));
    RendererVirtualShadowsGpu shadows(bench.graphs.allocator);
    REQUIRE(shadows.Open(bench.shaders.set, bench.slots));
    Array<RenderHandle> retired(bench.graphs.allocator);
    ConstantBlock sceneConstants(bench.graphs.allocator,
                                 shader::ShaderParameterLayoutOf<SceneConstants>(),
                                 ConstantBlockLifetime::PerFrame);
    uint32* failures = nullptr;
    // 바뀐 물체의 페이지만 버렸는가(무효화 pass가 있었는가)다.
    bool found = false;
    PolyteSettings polyte;
    // 물체 하나를 옮기며 프레임 하나를 돈다.
    const auto run = [&](uint64 number) noexcept {
        RenderInstanceTransform moved;
        moved.id = RenderInstanceId{SlotHandle{1, 1}};
        moved.localToWorld =
            Mat4d::Translation(Vec3d(1000.0, static_cast<double>(number % 100), 0.0));
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        REQUIRE(bench.Frame(changes) && !bench.renderer.VirtualShadows().Invalidations().IsEmpty());
        RenderGraph graph(bench.graphs.Next());
        SceneGpuFrame frame{bench.graphs.device,
                            bench.graphs.handles,
                            graph,
                            bench.cache,
                            bench.shaders.set,
                            retired,
                            number};
        VirtualShadowFrameInputs inputs;
        inputs.scene = Scene;
        inputs.scans = &scans;
        inputs.shadows = &bench.renderer.VirtualShadows();
        inputs.polyte = polyte;
        REQUIRE(shadows.BeginFrame(frame, inputs));
        CHECK(shadows.PreviousReads().pages.IsNull() == (number == 1000));
        VirtualShadowViewInputs view;
        view.sceneConstants = &sceneConstants;
        view.view = &bench.renderer.Views()[0];
        const auto target = shadows.BeginView(frame, view);
        REQUIRE(target && target.Value().failures != nullptr);
        failures = target.Value().failures;
        CHECK(*failures == 0);
        REQUIRE(shadows.EndView(frame));
        found = false;
        for (uint32 index = 0; index < graph.PassCount(); ++index) {
            found = found || graph.PassName(GraphPass{index}) ==
                                 StringView("Renderer.VirtualShadowInvalidate");
        }

        REQUIRE(graph.Execute());
    };
    run(1000);
    CHECK(!found);
    run(1001);
    CHECK(found);
    *failures = 3;
    run(1002);
    CHECK(!found);
    run(1003);
    CHECK(found);
    bench.settings.virtualShadows.cache = false;
    bench.renderer.SetSystemSettings(bench.settings);
    for (uint64 number = 1004; number < 1007; ++number) {
        run(number);
        CHECK(!found);
    }

    bench.settings.virtualShadows.cache = true;
    bench.renderer.SetSystemSettings(bench.settings);
    run(1007);
    CHECK(found);
    // 바뀐 프레임에만 버린다.
    uint64 next = 1008;
    const auto redrawsOnce = [&]() noexcept {
        run(next++);
        const bool discarded = !found;
        run(next++);
        return discarded && found;
    };
    polyte.computeRaster = false;
    CHECK(redrawsOnce());
    polyte.minPixelsPerEdgeHardware = 8.0f;
    CHECK(redrawsOnce());
    polyte.maxPixelsPerEdge = 2.0f;
    CHECK(redrawsOnce());
    polyte.dicingRate = 3.0f;
    CHECK(redrawsOnce());
    polyte.tessellation = false;
    CHECK(redrawsOnce());
    polyte.streamingQuality = 0.5f;
    run(next++);
    CHECK(found);
    // 그린 적이 없는 장면의 통계는 비어 있다.
    CHECK(shadows.StatsOf(RenderSceneId{34, 1, 0}).poolPages == 0);
    shadows.Release(bench.graphs.device, retired);
}

// 지난 프레임의 표는 바로 앞 프레임을 끝까지 그렸을 때만 있다(8.4절).
TEST(RendererVirtualShadowsGpu_PreviousReadsNeedTheFrameBefore) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    REQUIRE(bench.Start());
    LightGridPipelines scans;
    REQUIRE(PrepareLightGridPipelines(bench.shaders.set, bench.cache, scans));
    RendererVirtualShadowsGpu shadows(bench.graphs.allocator);
    REQUIRE(shadows.Open(bench.shaders.set, bench.slots));
    Array<RenderHandle> retired(bench.graphs.allocator);
    ConstantBlock sceneConstants(bench.graphs.allocator,
                                 shader::ShaderParameterLayoutOf<SceneConstants>(),
                                 ConstantBlockLifetime::PerFrame);
    enum class Work : uint8 {
        Draw,
        // 화면을 그리다 멈춘다.
        Fail,
    };
    // 프레임 하나를 돌고, 그 앞쪽 pass가 읽을 표가 있었는지 준다.
    bool hadPrevious = false;
    const auto run = [&](uint64 number, Work work) noexcept {
        // 맵 목록도 한 프레임 나아간다.
        if (!bench.Frame()) {
            return false;
        }

        RenderGraph graph(bench.graphs.Next());
        SceneGpuFrame frame{bench.graphs.device,
                            bench.graphs.handles,
                            graph,
                            bench.cache,
                            bench.shaders.set,
                            retired,
                            number};
        VirtualShadowFrameInputs inputs;
        inputs.scene = Scene;
        inputs.scans = &scans;
        inputs.shadows = &bench.renderer.VirtualShadows();
        CHECK(shadows.PreviousReads().pages.IsNull());
        if (!shadows.BeginFrame(frame, inputs)) {
            return false;
        }

        const VirtualShadowReads previous = shadows.PreviousReads();
        hadPrevious = !previous.pages.IsNull();
        CHECK(previous.pool.IsNull() == !hadPrevious);
        VirtualShadowViewInputs view;
        view.sceneConstants = &sceneConstants;
        view.view = &bench.renderer.Views()[0];
        const auto target = shadows.BeginView(frame, view);
        if (!target) {
            return false;
        }

        // 앞쪽 pass와 이번 화면은 풀을 함께 쓰고 표는 따로 쓴다.
        if (hadPrevious) {
            CHECK(target.Value().pages.depths == previous.pool);
        }

        bool done = true;
        if (work == Work::Draw) {
            done = shadows.EndView(frame).IsOk();
        }

        shadows.Fail();
        return done && graph.Execute();
    };
    REQUIRE(run(1000, Work::Draw));
    CHECK(!hadPrevious);
    REQUIRE(run(1001, Work::Draw));
    CHECK(hadPrevious);
    REQUIRE(run(1002, Work::Draw));
    CHECK(hadPrevious);
    // 한 프레임을 건너뛰었다. 페이지는 이어 쓰지만 표는 버린다.
    REQUIRE(run(1004, Work::Draw));
    CHECK(!hadPrevious);
    // 끝맺지 못한 프레임의 표는 읽지 않는다.
    REQUIRE(run(1005, Work::Fail));
    CHECK(hadPrevious);
    REQUIRE(run(1006, Work::Draw));
    CHECK(!hadPrevious);
    REQUIRE(run(1007, Work::Draw));
    CHECK(hadPrevious);
    // 풀의 크기를 바꾸면 새 풀에서 시작한다.
    bench.settings.virtualShadows.maxPages = 1024;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(run(1008, Work::Draw));
    CHECK(!hadPrevious);
    REQUIRE(run(1009, Work::Draw));
    CHECK(hadPrevious);
    shadows.Release(bench.graphs.device, retired);
}

// 화소의 요청은 장면의 깊이로 한 번, 물이 있으면 물의 깊이로 한 번 더 돈다(8.5절).
TEST(RendererVirtualShadowsGpu_WaterRequestsPagesOnceMore) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    REQUIRE(bench.Start());
    LightGridPipelines scans;
    REQUIRE(PrepareLightGridPipelines(bench.shaders.set, bench.cache, scans));
    Allocator& allocator = bench.graphs.allocator;
    RendererVirtualShadowsGpu shadows(allocator);
    REQUIRE(shadows.Open(bench.shaders.set, bench.slots));
    Array<RenderHandle> retired(allocator);
    ConstantBlock sceneConstants(allocator, shader::ShaderParameterLayoutOf<SceneConstants>(),
                                 ConstantBlockLifetime::PerFrame);
    ConstantBlock viewConstants(allocator, shader::ShaderParameterLayoutOf<ViewConstants>(),
                                ConstantBlockLifetime::PerFrame);
    REQUIRE(viewConstants.Initialize());
    REQUIRE(viewConstants.SetStruct(bench.renderer.Views()[0].constants));
    enum class Screen : uint8 {
        // GBuffer를 만들지 못한 화면이다.
        Nothing,
        Land,
        LandAndWater,
    };
    const auto check = [&](uint64 number, Screen screen) noexcept {
        REQUIRE(viewConstants.Commit(bench.graphs.device));
        SharedConstantBindings bindings(bench.slots);
        REQUIRE(bindings.Bind("View", &viewConstants));
        RenderGraph graph(bench.graphs.Next());
        SceneGpuFrame frame{bench.graphs.device,
                            bench.graphs.handles,
                            graph,
                            bench.cache,
                            bench.shaders.set,
                            retired,
                            number};
        VirtualShadowFrameInputs inputs;
        inputs.scene = Scene;
        inputs.scans = &scans;
        inputs.shadows = &bench.renderer.VirtualShadows();
        REQUIRE(shadows.BeginFrame(frame, inputs));

        const uint8 zeros[64] = {};
        const auto texture = [&](graphics::PixelFormat format, const char* name) noexcept {
            graphics::TextureDesc desc;
            desc.width = 4;
            desc.height = 4;
            desc.format = format;
            desc.usage = graphics::TextureUsage::Sampled;
            auto made = graph.CreateTexture(desc, name);
            return made && graph.UploadTexture(made.Value(), 0, zeros) ? made.Value()
                                                                       : GraphTexture{};
        };
        const auto buffer = [&](graphics::PixelFormat format, const char* name) noexcept {
            graphics::BufferDesc desc;
            desc.size = sizeof(zeros);
            desc.usage = graphics::BufferUsage::ShaderRead;
            auto made = graph.CreateBuffer(desc, name);
            if (!made || !graph.UploadBuffer(made.Value(), zeros)) {
                return GraphBufferView{};
            }

            graphics::BufferViewDesc viewDesc;
            viewDesc.format = format;
            auto readable = graph.CreateBufferView(made.Value(), viewDesc);
            return readable ? readable.Value() : GraphBufferView{};
        };
        VirtualShadowViewInputs view;
        view.view = &bench.renderer.Views()[0];
        view.bindings = &bindings;
        view.sceneConstants = &sceneConstants;
        view.lightData = buffer(graphics::PixelFormat::RGBA32Float, "Lights");
        view.lightGrid = buffer(graphics::PixelFormat::R32Uint, "Grid");
        if (screen != Screen::Nothing) {
            view.depth = texture(graphics::PixelFormat::R32Float, "Depth");
            view.gbufferA = texture(RendererGBufferAFormat, "GBufferA");
            view.gbufferB = texture(RendererGBufferBFormat, "GBufferB");
        }

        if (screen == Screen::LandAndWater) {
            view.waterDepth = texture(graphics::PixelFormat::R32Float, "Water");
        }

        REQUIRE(shadows.BeginView(frame, view));
        REQUIRE(shadows.EndView(frame));
        // 두 요청은 페이지를 모으기 전이고 물이 뒤다.
        const uint32 missing = graph.PassCount();
        const auto placeOf = [&](StringView name) noexcept {
            uint32 place = missing;
            for (uint32 index = 0; index < graph.PassCount(); ++index) {
                if (StringView(graph.PassName(GraphPass{index})) == name) {
                    CHECK(place == missing);
                    place = index;
                }
            }

            return place;
        };
        const uint32 land = placeOf("Renderer.VirtualShadowRequest");
        const uint32 water = placeOf("Renderer.VirtualShadowWaterRequest");
        const uint32 update = placeOf("Renderer.VirtualShadowUpdatePages");
        CHECK(update < missing);
        CHECK((land < update) == (screen != Screen::Nothing));
        CHECK((water < update) == (screen == Screen::LandAndWater));
        CHECK(land == missing || water == missing || land < water);
        CHECK(graph.Execute());
    };
    check(1000, Screen::Nothing);
    check(1001, Screen::Land);
    check(1002, Screen::LandAndWater);
    check(1003, Screen::Land);
    viewConstants.Release(bench.graphs.device);
    shadows.Release(bench.graphs.device, retired);
}

// 화면 마스크는 그 종류의 광원이 있고 광선 수가 0이 아닐 때만 만든다(10.6절).
TEST(RendererVirtualShadowsGpu_MasksFollowTheLightsAndTheRayCounts) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    bench.views[0].post.antiAliasing = AntiAliasingMethod::None;
    REQUIRE(bench.Start());
    REQUIRE(bench.Frame());
    Allocator& allocator = bench.graphs.allocator;
    RendererVirtualShadowsGpu shadows(allocator);
    Array<RenderHandle> retired(allocator);
    ConstantBlock viewConstants(allocator, shader::ShaderParameterLayoutOf<ViewConstants>(),
                                ConstantBlockLifetime::PerFrame);
    REQUIRE(viewConstants.Initialize());
    bench.graphs.device.KeepDrawInputs(true);
    TraceScopeName readName("ReadVirtualShadowMasks");
    float sunScale = 1.0f;
    bool temporal = false;
    // 마스크를 만들어 보고 pass의 수와 결과, 셰이더가 받는 상수를 견준다. broken이면 깊이를 주지
    // 않는다.
    const auto check = [&](const VirtualShadowSettings& settings, uint32 directionalPasses,
                           uint32 localPasses, bool broken = false) noexcept {
        const RenderScene* const scene = bench.renderer.FindScene(Scene);
        REQUIRE(scene != nullptr);
        const RenderViewResult& view = bench.renderer.Views()[0];
        REQUIRE(viewConstants.SetStruct(view.constants));
        REQUIRE(viewConstants.Commit(bench.graphs.device));
        SharedConstantBindings bindings(bench.slots);
        REQUIRE(bindings.Bind("View", &viewConstants));
        RenderGraph graph(bench.graphs.Next());
        SceneGpuFrame frame{bench.graphs.device,
                            bench.graphs.handles,
                            graph,
                            bench.cache,
                            bench.shaders.set,
                            retired,
                            1000};
        const uint8 zeros[64] = {};
        const auto texture = [&](graphics::PixelFormat format, const char* name) noexcept {
            graphics::TextureDesc desc;
            desc.width = 4;
            desc.height = 4;
            desc.format = format;
            desc.usage = graphics::TextureUsage::Sampled;
            auto made = graph.CreateTexture(desc, name);
            return made && graph.UploadTexture(made.Value(), 0, zeros) ? made.Value()
                                                                       : GraphTexture{};
        };
        const auto buffer = [&](graphics::BufferViewDesc viewDesc, graphics::BufferUsage usage,
                                const char* name) noexcept {
            graphics::BufferDesc desc;
            desc.size = sizeof(zeros);
            desc.usage = usage;
            auto made = graph.CreateBuffer(desc, name);
            if (!made || !graph.UploadBuffer(made.Value(), zeros)) {
                return GraphBufferView{};
            }

            auto readable = graph.CreateBufferView(made.Value(), viewDesc);
            return readable ? readable.Value() : GraphBufferView{};
        };
        graphics::BufferViewDesc raw;
        raw.kind = graphics::BufferViewKind::Raw;
        graphics::BufferViewDesc float4;
        float4.format = graphics::PixelFormat::RGBA32Float;
        graphics::BufferViewDesc uint1;
        uint1.format = graphics::PixelFormat::R32Uint;
        VirtualShadowMaskInputs inputs;
        inputs.bindings = &bindings;
        inputs.reads.pages =
            buffer(raw, graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw, "Pages");
        inputs.reads.pool = texture(graphics::PixelFormat::R32Uint, "Pool");
        inputs.lightData = buffer(float4, graphics::BufferUsage::ShaderRead, "Lights");
        inputs.lightGrid = buffer(uint1, graphics::BufferUsage::ShaderRead, "Grid");
        if (!broken) {
            inputs.depth = texture(graphics::PixelFormat::R32Float, "Depth");
        }

        inputs.gbufferA = texture(RendererGBufferAFormat, "GBufferA");
        inputs.gbufferB = texture(RendererGBufferBFormat, "GBufferB");
        inputs.blueNoise = texture(graphics::PixelFormat::RGBA8Unorm, "BlueNoise");
        const uint32 before = graph.PassCount();
        const auto masks = shadows.AddMasks(frame, view, scene->Lights(), settings, inputs);
        if (broken) {
            CHECK(!masks && masks.Error() == ErrorCode::InvalidArgument);
            return;
        }

        REQUIRE(masks);
        CHECK(masks.Value().directional.IsNull() == (directionalPasses == 0));
        CHECK(masks.Value().local.IsNull() == (localPasses == 0));
        uint32 directional = 0;
        uint32 local = 0;
        for (uint32 index = before; index < graph.PassCount(); ++index) {
            const StringView name(graph.PassName(GraphPass{index}));
            directional += name == StringView("Renderer.VirtualShadowDirectionalMask") ? 1u : 0u;
            local += name == StringView("Renderer.VirtualShadowLocalMask") ? 1u : 0u;
        }

        CHECK(directional == directionalPasses && local == localPasses);
        if (directionalPasses + localPasses == 0) {
            // 만들 것이 없으면 그래프에 아무것도 더하지 않는다.
            CHECK(graph.PassCount() == before);
        }

        // 직접광은 null인 마스크를 받지 않는다. 만들지 않은 쪽만 폭이 1인 텍스처로 채운다.
        VirtualShadowMaskTargets filled = masks.Value();
        REQUIRE(FillEmptyVirtualShadowMasks(graph, filled));
        REQUIRE(!filled.directional.IsNull() && !filled.local.IsNull());
        CHECK(directionalPasses == 0 || filled.directional == masks.Value().directional);
        CHECK(localPasses == 0 || filled.local == masks.Value().local);

        // 조명 대신 마스크를 읽는 pass다. 읽는 곳이 없으면 그래프가 마스크를 만들지 않는다.
        GraphPassAccesses reads(graph);
        reads.Texture(filled.directional, graphics::ResourceAccess::SrvCompute)
            .Texture(filled.local, graphics::ResourceAccess::SrvCompute);

        graphics::TextureDesc sunDesc;
        graphics::TextureDesc lampDesc;
        const auto& device = bench.graphs.device;
        REQUIRE(graph.AddPass(
            readName, GraphPassKind::Compute, GraphPassFlags::HasSideEffects, reads,
            [&device, &sunDesc, &lampDesc, filled](GraphPassContext& pass) noexcept {
                const auto* const sun = device.TextureDescOf(pass.Texture(filled.directional));
                const auto* const lamp = device.TextureDescOf(pass.Texture(filled.local));
                sunDesc = sun != nullptr ? *sun : graphics::TextureDesc{};
                lampDesc = lamp != nullptr ? *lamp : graphics::TextureDesc{};
            }));
        const usize first = bench.graphs.device.DispatchInputs().Size();
        CHECK(graph.Execute());
        // 셰이더는 폭이 1인 것을 마스크가 없는 것으로 본다.
        CHECK((sunDesc.width == 1) == (directionalPasses == 0));
        CHECK((lampDesc.width == 1) == (localPasses == 0));
        CHECK(sunDesc.dimension == graphics::TextureDimension::Texture2DArray &&
              sunDesc.format == VirtualShadowDirectionalMaskFormat);
        CHECK(lampDesc.dimension == graphics::TextureDimension::Texture2D &&
              lampDesc.format == VirtualShadowLocalMaskFormat);
        const auto dispatches = bench.graphs.device.DispatchInputs();
        REQUIRE(dispatches.Size() == first + directionalPasses + localPasses);
        // 시간 누적이 없는 화면은 잡음이 멈춰 있다.
        const uint32 noiseFrame = temporal ? view.constants.stateFrameIndex : 0u;
        CHECK(view.constants.stateFrameIndex != 0);
        for (uint32 index = 0; index < directionalPasses + localPasses; ++index) {
            const auto& input = dispatches[first + index];
            VirtualShadowMaskConstants constants;
            REQUIRE(input.constantBytes == sizeof(constants));
            platform::MemoryCopy(&constants, input.constants, sizeof(constants));
            const bool isSun = index < directionalPasses;
            const VirtualShadowRayCounts& rays =
                isSun ? settings.directionalRays : settings.localRays;
            CHECK(constants.virtualShadowMaskRun.z == noiseFrame);
            CHECK(constants.virtualShadowMaskRays.x == rays.rays &&
                  constants.virtualShadowMaskRays.y == rays.samples);
            CHECK(constants.virtualShadowMaskScale.y == settings.screenRayLength);
            CHECK(!isSun || constants.virtualShadowMaskScale.x == sunScale);
        }
    };

    VirtualShadowSettings settings = bench.settings.virtualShadows;
    settings.directionalRays = {5, 6};
    settings.localRays = {3, 9};
    settings.screenRayLength = 0.03f;
    // 열지 않았다.
    check(settings, 0, 0, true);
    REQUIRE(shadows.Open(bench.shaders.set, bench.slots));
    // 해 하나뿐이다. 지역 광원의 pass는 없다.
    check(settings, 1, 0);
    check(settings, 0, 0, true);

    RenderLightDesc sun;
    sun.kind = RenderLightKind::Directional;
    sun.direction = Vec3d(0.6, 0.0, 0.8);
    sun.tangent = Vec3d(0.0, 1.0, 0.0);
    sun.castShadows = true;
    RenderLightDesc lamp;
    lamp.kind = RenderLightKind::Point;
    lamp.position = Vec3d(900.0, 0.0, 300.0);
    lamp.attenuationRadius = 2000.0;
    lamp.castShadows = true;
    sunScale = 1.75f;
    sun.shadowSourceAngleFactor = sunScale;
    const RenderLightAdd adds[] = {{RenderLightId{SlotHandle{1, 1}}, sun},
                                   {RenderLightId{SlotHandle{2, 1}}, lamp}};
    const RenderLightId first{SlotHandle{0, 1}};
    SceneChangeList changes;
    changes.lightRemoves = Span<const RenderLightId>(&first, 1);
    changes.lightAdds = adds;
    temporal = true;
    bench.views[0].realtimeUpdate = true;
    bench.views[0].post.antiAliasing = AntiAliasingMethod::TemporalAA;
    REQUIRE(bench.Frame(changes));
    // 그림자가 있는 방향광은 화면마다 하나다. 층이 여럿인 것은 VirtualShadowMaskLightsTests가 본다.
    check(settings, 1, 1);
    settings.directionalRays.rays = 0;
    check(settings, 0, 1);
    settings.localRays.rays = 0;
    check(settings, 0, 0);
    settings.directionalRays.rays = 64;
    check(settings, 1, 0);
    // 그림자 atlas로 돌아간 프레임에는 마스크를 쓰는 광원이 없다.
    bench.settings.virtualShadows.enabled = false;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    settings.localRays.rays = 7;
    check(settings, 0, 0);
    viewConstants.Release(bench.graphs.device);
    shadows.Release(bench.graphs.device, retired);
}

} // namespace rocks::render::renderer_gpu_virtual_shadow_tests
