#include "VirtualShadowGpuBench.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteVirtualShadowGpu.h>
#include <Renderer/PolyteVirtualShadowView.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowScreen.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <Shared/VirtualShadowLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/EngineComputeDispatch.h"
#include "../Private/PostPassHelpers.h"

// Polyte를 가상 그림자의 풀에 그리는 pass의 차례와 상수를 기록 장치로 확인한다
// (Docs/Design/VirtualShadows 11.4절): 막는 물체의 HZB가 있을 때와 없을 때, 광원이 많아 묶음을 나눌
// 때다. 그린 깊이는 실제 장치의 자기 시험(PolyteVirtualShadowSelfTest)이 본다.
namespace rocks::render::polyte_virtual_shadow_gpu_tests {

using renderer_gpu_virtual_shadow_tests::Bench;
using renderer_gpu_virtual_shadow_tests::HeapBench;

constexpr uint32 PoolPages = 512;
constexpr uint32 HierarchyDepth = 2;
constexpr uint32 WindowTexels = virtual_shadow_layout::VirtualShadowSmallWindowPages *
                                virtual_shadow_layout::VirtualShadowPageTexels;
constexpr StringView InstancePass = "Renderer.PolyteInstanceCull";
constexpr StringView ClusterPass = "Renderer.PolyteClusterCull";
constexpr StringView SoftwarePass = "Renderer.PolyteVirtualShadowSoftware";
constexpr StringView DrawPass = "Renderer.PolyteVirtualShadows";
constexpr StringView SelectPass = "Renderer.VirtualShadowSelectHzb";
constexpr StringView BuildPass = "Renderer.VirtualShadowBuildHzb";
constexpr StringView OverflowPass = "Renderer.VirtualShadowNoteOverflow";
constexpr StringView CountersPass = "Renderer.PolyteCullCounters";

// 해의 맵 다섯 개를 나눠 갖는 물체 셋이다.
constexpr VirtualShadowPolyteChunk Chunks[] = {{1, 0, 0b1, 1}, {2, 0, 0b101, 1}, {3, 0, 0b11, 1}};
constexpr uint32 CasterMaps = 5;

// compute로 채우는 간접 dispatch 하나다.
struct RasterDispatch {
    uint64 offset = 0;
    PolyteListDrawConstants constants{};
};

// 페이지 관리와 Polyte 그리기만 도는 프레임이다. 맵 목록은 렌더러의 해 하나다.
struct DrawBench {
    DrawBench(Bench& owner, Allocator& memory) noexcept
        : bench(owner), pages(owner.graphs.allocator), shadows(memory),
          view(owner.graphs.allocator, shader::ShaderParameterLayoutOf<ViewConstants>(),
               ConstantBlockLifetime::PerFrame),
          bindings(owner.slots), lights(owner.graphs.allocator), retired(owner.graphs.allocator),
          passes(owner.graphs.allocator), culls(owner.graphs.allocator),
          instanceGroups(owner.graphs.allocator), lasts(owner.graphs.allocator),
          rasters(owner.graphs.allocator) {
        opened = PrepareLightGridPipelines(bench.shaders.set, bench.cache, scans) &&
                 pages.Open(bench.shaders.set) && shadows.Open(bench.shaders.set, bench.slots) &&
                 view.Initialize() && bindings.Bind("View", &view);
    }

    ~DrawBench() {
        shadows.Release(bench.graphs.device, retired);
        pages.Release(bench.graphs.device, retired);
        view.Release(bench.graphs.device);
    }

    // 해를 count번 그리는 목록을 만든다. empties면 사이마다 그릴 것이 없는 광원을 끼운다. chunks는
    // 프레임이 끝날 때까지 살아 있어야 한다.
    bool SetLights(uint32 count, bool empties = false,
                   Span<const VirtualShadowPolyteChunk> chunks = Chunks) noexcept {
        lights.Clear();
        for (uint32 index = 0; index < count; ++index) {
            PolyteVirtualShadowLight light;
            light.light = bench.renderer.VirtualShadows().LightOf(0, 0);
            light.chunks = chunks;
            if (!lights.TryPushBack(light)) {
                return false;
            }

            light.chunks = {};
            if (empties && !lights.TryPushBack(light)) {
                return false;
            }
        }

        return true;
    }

    // 메시 자료를 흉내 낸다. 셰이더가 돌지 않으므로 값은 보지 않는다.
    bool MakeMeshes(RenderGraph& graph, PolyteBinding& out, GraphBufferView& table,
                    GraphBufferView& sections) noexcept {
        const uint8 words[64] = {};
        const shader::ShaderFloat4 zero{};
        const uint32 section = 0;
        const auto raw = engine_compute::UploadRawBuffer(graph, words, "TestWords");
        const auto rows =
            UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(&zero, 1), "TestRows");
        const auto states =
            UploadUintBuffer(graph, Span<const uint32>(&section, 1), "TestSections");
        const auto requests = post_pass::CreateTexture(
            graph, IntVec2(4, 4), 1, graphics::PixelFormat::R32Uint, "TestRequests");
        if (!raw || !rows || !states || !requests) {
            return false;
        }

        const auto target =
            post_pass::CreateMipView(graph, requests.Value(), 0, graphics::ViewAccess::ReadWrite);
        if (!target) {
            return false;
        }

        out.pages = raw.Value();
        out.hierarchy = raw.Value();
        out.meshes = raw.Value();
        out.leaves = raw.Value();
        out.attachments = rows.Value();
        out.patchTable = states.Value();
        out.requests.view = target.Value();
        out.maxHierarchyDepth = HierarchyDepth;
        table = rows.Value();
        sections = states.Value();
        return true;
    }

    // 프레임 하나를 돈다. 그리기의 결과는 drawn에 남는다.
    bool Frame(bool occlusion, bool givesManager = true) noexcept {
        passes.Clear();
        culls.Clear();
        instanceGroups.Clear();
        lasts.Clear();
        rasters.Clear();
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame{bench.graphs.device,
                                  bench.graphs.handles,
                                  graph,
                                  bench.cache,
                                  bench.shaders.set,
                                  retired,
                                  number++};
        view.Release(bench.graphs.device);
        shadows.BeginFrame(frame, settings);
        VirtualShadowPagesInputs inputs;
        inputs.maps = bench.renderer.VirtualShadows().Maps();
        inputs.viewCount = 1;
        inputs.poolPages = PoolPages;
        inputs.maxPageAge = 100;
        inputs.frame = static_cast<uint32>(frame.number);
        inputs.scans = &scans;
        inputs.occlusion = occlusion;
        PolyteBinding meshes;
        PolyteVirtualShadowDrawInputs draws;
        if (!view.SetStruct(ViewConstants{}) || !view.Commit(bench.graphs.device) ||
            !MakeMeshes(graph, meshes, draws.scene, draws.sections) ||
            !pages.BeginFrame(frame, inputs)) {
            return false;
        }

        const auto buffers = pages.BeginView(
            frame, 0,
            VirtualShadowScreenOf(bench.renderer.Views()[0].view, PlainVirtualShadowSettings()));
        if (!buffers || !pages.FinishView(frame, {}, {})) {
            return false;
        }

        draws.meshes = &meshes;
        draws.skin = draws.scene;
        draws.instanceGroups = draws.scene;
        draws.instanceCustomData = draws.scene;
        draws.maps = inputs.maps;
        draws.pages = &buffers.Value();
        draws.pageManager = givesManager ? &pages : nullptr;
        draws.poolPages = PoolPages;
        draws.lights = lights.View();
        draws.bindings = &bindings;
        draws.failures = &failures;
        drawn = shadows.AddDraws(frame, settings, draws);
        if (!drawn) {
            return true;
        }

        if (!pages.MergeView(frame) || !pages.EndFrame(frame)) {
            return false;
        }

        for (uint32 index = 0; index < graph.PassCount(); ++index) {
            (void)passes.TryPushBack(graph.PassName(GraphPass{index}));
        }

        const usize before = bench.graphs.device.DispatchInputs().Size();
        const usize beforeIndirect = bench.graphs.device.IndirectDispatchInputs().Size();
        bench.graphs.device.KeepDrawInputs(true);
        const bool done = graph.Execute().IsOk();
        bench.graphs.device.KeepDrawInputs(false);
        ReadConstants(before);
        ReadRasters(beforeIndirect);
        return done;
    }

    // 간접이 아닌 dispatch의 상수를 읽는다: 앞 단계의 인스턴스 pass, 간접 인자를 만드는 pass들, HZB
    // 고르기다.
    void ReadConstants(usize first) noexcept {
        const auto dispatches = bench.graphs.device.DispatchInputs();
        for (usize index = first; index < dispatches.Size(); ++index) {
            const auto& dispatch = dispatches[index];
            if (dispatch.constantBytes == sizeof(PolyteCullConstants)) {
                PolyteCullConstants constants{};
                platform::MemoryCopy(&constants, dispatch.constants, sizeof(constants));
                if (constants.polyteShadowPool.x == VirtualShadowPoolRowPages(PoolPages)) {
                    (void)culls.TryPushBack(constants);
                    // Post의 같은 값은 그 단계의 간접 인자를 만드는 pass다.
                    if (constants.polyteControl.z == 0 &&
                        constants.polyteControl.x != polyte_layout::PolyteCullPost) {
                        (void)instanceGroups.TryPushBack(dispatch.groups[0] * dispatch.groups[1]);
                    }
                }
            } else if (dispatch.constantBytes == sizeof(VirtualShadowHzbConstants)) {
                VirtualShadowHzbConstants constants{};
                platform::MemoryCopy(&constants, dispatch.constants, sizeof(constants));
                if (constants.virtualShadowHzbRun.x == PoolPages) {
                    (void)lasts.TryPushBack(constants.virtualShadowHzbRun.z);
                }
            }
        }
    }

    // compute로 채우는 dispatch들의 창과 인자 자리를 읽는다.
    void ReadRasters(usize first) noexcept {
        const auto dispatches = bench.graphs.device.IndirectDispatchInputs();
        for (usize index = first; index < dispatches.Size(); ++index) {
            const auto& dispatch = dispatches[index];
            if (dispatch.input.constantBytes == sizeof(PolyteListDrawConstants)) {
                PolyteListDrawConstants constants{};
                platform::MemoryCopy(&constants, dispatch.input.constants, sizeof(constants));
                // 같은 크기의 상수를 쓰는 다른 pass와는 창의 크기로 가른다.
                if (constants.polyteListDrawControl.y == WindowTexels) {
                    (void)rasters.TryPushBack(RasterDispatch{dispatch.offset, constants});
                }
            }
        }
    }

    usize Count(StringView name) const noexcept {
        usize count = 0;
        for (const StringView pass : passes) {
            count += pass == name ? 1u : 0u;
        }

        return count;
    }

    // at 뒤에서 처음 만나는 name으로 at을 옮긴다. 없으면 거짓이다.
    bool Advance(usize& at, StringView name) const noexcept {
        while (at < passes.Size() && passes[at] != name) {
            ++at;
        }

        return at < passes.Size();
    }

    // phase에서 계층을 내려가는 단계의 수다.
    usize CountLevels(uint32 phase) const noexcept {
        usize count = 0;
        for (const PolyteCullConstants& constants : culls) {
            count += constants.polyteControl.x == phase &&
                             constants.polyteControl.z == polyte_layout::PolyteArgsNodes
                         ? 1u
                         : 0u;
        }

        return count;
    }

    // 모든 pass가 보류할 자리를 places개로 아는가다.
    bool HasPlaces(uint32 places) const noexcept {
        for (const PolyteCullConstants& constants : culls) {
            if (constants.polyteShadowPool.z != places) {
                return false;
            }
        }

        return !culls.IsEmpty();
    }

    // 창 목록이 시작하는 word다. 보이는 cluster와 voxel 그리기의 뒤다.
    uint32 WindowStart() const noexcept {
        return culls.IsEmpty() ? 0u
                               : culls[0].polyteCapacity.z * (polyte_layout::PolyteItemWords +
                                                              polyte_layout::PolyteVoxelDrawWords);
    }

    Bench& bench;
    PolyteSettings settings;
    LightGridPipelines scans;
    VirtualShadowPagesGpu pages;
    PolyteVirtualShadowGpu shadows;
    ConstantBlock view;
    SharedConstantBindings bindings;
    Array<PolyteVirtualShadowLight> lights;
    Array<RenderHandle> retired;
    Array<StringView> passes;
    Array<PolyteCullConstants> culls;
    // 앞 단계의 인스턴스 pass마다의 group 수다.
    Array<uint32> instanceGroups;
    Array<uint32> lasts;
    Array<RasterDispatch> rasters;
    Result<void> drawn = Result<void>::Success();
    uint32 failures = 0;
    uint64 number = 1000;
    bool opened = false;
};

// HZB가 있으면 고르기와 그리기가 두 번이고, 그린 뒤마다 HZB를 만든다. 넘침은 끝에 한 번 적고
// 카운터는 두 단계를 모두 센 뒤에 옮긴다.
TEST(PolyteVirtualShadowGpu_DrawsInTwoPhasesWithAnHzb) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    DrawBench frames(*heap.bench, heap.allocator);
    REQUIRE(frames.opened && frames.SetLights(1, true));
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(frames.Frame(true) && frames.drawn);
        usize at = 0;
        const StringView order[] = {InstancePass, ClusterPass,  SoftwarePass, DrawPass,
                                    SelectPass,   BuildPass,    InstancePass, ClusterPass,
                                    CountersPass, SoftwarePass, DrawPass,     SelectPass,
                                    BuildPass,    OverflowPass};
        for (const StringView name : order) {
            CHECK(frames.Advance(at, name));
            ++at;
        }

        CHECK(frames.Count(InstancePass) == 2 && frames.Count(DrawPass) == 2);
        CHECK(frames.Count(SoftwarePass) == 2);
        CHECK(frames.Count(SelectPass) == 2 && frames.Count(BuildPass) == 2);
        CHECK(frames.Count(OverflowPass) == 1 && frames.Count(CountersPass) == 1);
        CHECK(frames.CountLevels(polyte_layout::PolyteCullMain) == HierarchyDepth);
        CHECK(frames.CountLevels(polyte_layout::PolyteCullPost) == HierarchyDepth);
        CHECK(frames.CountLevels(polyte_layout::PolyteCullAll) == 0);
        CHECK(frames.HasPlaces(CasterMaps));
        REQUIRE(frames.lasts.Size() == 2);
        CHECK(frames.lasts[0] == 0 && frames.lasts[1] == 1);
        // 두 단계가 저마다의 인자로 cluster 수만큼 돌고, 창 목록을 보이는 cluster의 목록 뒤에서
        // 읽는다.
        REQUIRE(frames.rasters.Size() == 2);
        for (const RasterDispatch& raster : frames.rasters) {
            CHECK(raster.offset == polyte_layout::PolyteRasterDispatchOffset);
            CHECK(raster.constants.polyteListDrawControl.w == frames.WindowStart());
        }
    }

    CHECK(frames.failures == 0);
    // 자리를 줄이면 줄인 수를 안다. 노드의 용량이 더 적으면 그것을 따른다.
    frames.shadows.SetDeferredLimit(2);
    REQUIRE(frames.Frame(true) && frames.drawn);
    CHECK(frames.HasPlaces(2));
}

// 인스턴스 64개마다 group 하나이고, 보류할 자리는 인스턴스와 맵의 짝마다 하나다.
TEST(PolyteVirtualShadowGpu_DispatchesOneGroupPerRunBatch) {
    constexpr uint32 ChunkCount = 130;
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    DrawBench frames(*heap.bench, heap.allocator);
    Array<VirtualShadowPolyteChunk> chunks(heap.allocator);
    // 낱개 하나 뒤에 꽉 찬 chunk가 이어져 구간이 묶음의 경계마다 잘린다.
    REQUIRE(chunks.TryPushBack(VirtualShadowPolyteChunk{5, 0, 0b1, 1}));
    for (uint32 index = 0; index < ChunkCount; ++index) {
        REQUIRE(
            chunks.TryPushBack(VirtualShadowPolyteChunk{1000 + index * 64, 0, 0b101, ~uint64{0}}));
    }

    REQUIRE(frames.opened && frames.SetLights(1, false, chunks.View()));
    REQUIRE(frames.Frame(true) && frames.drawn);
    CHECK(frames.HasPlaces(1 + ChunkCount * 64 * 2));
    REQUIRE(frames.instanceGroups.Size() == 1);
    CHECK(frames.instanceGroups[0] == ChunkCount + 1);
    CHECK(frames.culls[0].polyteControl.y == ChunkCount + 1);

    // 맵이 없거나 광원의 맵보다 많은 구간은 입력 오류다.
    const uint32 wrong[] = {0u, 1u << 31};
    for (const uint32 maps : wrong) {
        chunks.Last().maps = maps;
        REQUIRE(frames.SetLights(1, false, chunks.View()) && frames.Frame(true));
        CHECK(!frames.drawn && frames.drawn.Error() == ErrorCode::InvalidArgument);
    }
}

// HZB가 없으면 한 번에 모두 고르고 그린다.
TEST(PolyteVirtualShadowGpu_DrawsOnceWithoutAnHzb) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    DrawBench frames(*heap.bench, heap.allocator);
    REQUIRE(frames.opened && frames.SetLights(1));
    REQUIRE(frames.Frame(false, false) && frames.drawn);
    CHECK(frames.Count(InstancePass) == 1 && frames.Count(DrawPass) == 1);
    CHECK(frames.Count(SoftwarePass) == 1);
    CHECK(frames.Count(SelectPass) == 0 && frames.Count(BuildPass) == 0);
    CHECK(frames.Count(OverflowPass) == 1 && frames.Count(CountersPass) == 1);
    CHECK(frames.CountLevels(polyte_layout::PolyteCullAll) == HierarchyDepth);
    CHECK(frames.CountLevels(polyte_layout::PolyteCullMain) == 0);
    CHECK(frames.CountLevels(polyte_layout::PolyteCullPost) == 0);
    CHECK(frames.HasPlaces(1));

    // HZB를 만들 쪽을 주지 않으면 입력 오류다.
    REQUIRE(frames.Frame(true, false));
    CHECK(!frames.drawn && frames.drawn.Error() == ErrorCode::InvalidArgument);
}

// compute 래스터를 끄면 채우는 pass가 없고 나머지는 같다.
TEST(PolyteVirtualShadowGpu_ComputeRasterCanBeTurnedOff) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    DrawBench frames(*heap.bench, heap.allocator);
    REQUIRE(frames.opened && frames.SetLights(1));
    frames.settings.computeRaster = false;
    REQUIRE(frames.Frame(true) && frames.drawn);
    CHECK(frames.Count(SoftwarePass) == 0 && frames.Count(DrawPass) == 2);
    frames.settings.computeRaster = true;
    REQUIRE(frames.Frame(true) && frames.drawn);
    CHECK(frames.Count(SoftwarePass) == 2 && frames.Count(DrawPass) == 2);
    CHECK(frames.failures == 0);
}

// 자원을 묶지 못한 채우기도 센다. 다음 프레임이 페이지를 다시 그리게 하는 수다(9.6절).
TEST(PolyteVirtualShadowGpu_CountsRastersThatCannotBind) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    DrawBench frames(*heap.bench, heap.allocator);
    REQUIRE(frames.opened && frames.SetLights(1));
    REQUIRE(frames.Frame(true) && frames.drawn && frames.failures == 0);
    REQUIRE(frames.bindings.Bind("View", nullptr));
    frames.settings.computeRaster = false;
    REQUIRE(frames.Frame(true) && frames.drawn);
    const uint32 draws = frames.failures;
    CHECK(draws != 0);
    frames.failures = 0;
    frames.settings.computeRaster = true;
    REQUIRE(frames.Frame(true) && frames.drawn);
    CHECK(frames.failures == draws + 2);
    CHECK(frames.rasters.IsEmpty());
}

// view의 번호가 모자라면 묶음마다 두 단계를 끝낸다. 지난 HZB를 버리는 표시는 마지막에만 있다.
TEST(PolyteVirtualShadowGpu_SplitsManyLights) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    Bench& bench = *heap.bench;
    DrawBench frames(bench, heap.allocator);
    REQUIRE(frames.opened);
    const VirtualShadowMapList* const maps = bench.renderer.VirtualShadows().Maps();
    REQUIRE(maps != nullptr);
    const uint32 views =
        PolyteVirtualShadowViewCount(*maps, bench.renderer.VirtualShadows().LightOf(0, 0));
    REQUIRE(views >= 3);
    REQUIRE(frames.SetLights(polyte_layout::PolyteMaxCullViews / views + 1, true));
    REQUIRE(frames.Frame(true) && frames.drawn);
    CHECK(frames.Count(InstancePass) == 4 && frames.Count(DrawPass) == 4);
    CHECK(frames.Count(SelectPass) == 4 && frames.Count(BuildPass) == 4);
    CHECK(frames.Count(OverflowPass) == 2 && frames.Count(CountersPass) == 1);
    REQUIRE(frames.lasts.Size() == 4);
    CHECK(frames.lasts[0] == 0 && frames.lasts[1] == 0 && frames.lasts[2] == 0);
    CHECK(frames.lasts[3] == 1);
    // 앞 묶음의 두 단계가 끝난 뒤에 다음 묶음이 온다.
    usize at = 0;
    const StringView order[] = {InstancePass, DrawPass,     BuildPass,    InstancePass, DrawPass,
                                BuildPass,    OverflowPass, InstancePass, DrawPass,     BuildPass,
                                InstancePass, DrawPass,     BuildPass,    OverflowPass};
    for (const StringView name : order) {
        CHECK(frames.Advance(at, name));
        ++at;
    }
}

// 할당에 실패하면 오류를 돌려주고, 다음 프레임은 처음부터 다시 그린다.
TEST(PolyteVirtualShadowGpu_SurvivesFailedAllocations) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    test::NFailAllocator memory(heap.allocator);
    uint32 failed = 0;
    bool finished = false;
    for (uint32 attempt = 0; attempt < 256 && !finished; ++attempt) {
        // 배열은 프레임 사이에 남으므로 매번 새로 만든다. 그릴 것이 없는 프레임이 나머지를 먼저
        // 만든다.
        DrawBench frames(*heap.bench, memory);
        REQUIRE(frames.opened && frames.SetLights(0));
        REQUIRE(frames.Frame(true) && frames.drawn);
        REQUIRE(frames.SetLights(1));
        memory.FailOnAttempt(attempt + 1);
        REQUIRE(frames.Frame(true));
        memory.DisableFailure();
        finished = frames.drawn.IsOk();
        if (!finished) {
            ++failed;
            CHECK(frames.drawn.Error() == ErrorCode::OutOfMemory);
            REQUIRE(frames.Frame(true));
            CHECK(frames.drawn && frames.Count(DrawPass) == 2);
        }
    }

    CHECK(finished && failed > 0);
}

} // namespace rocks::render::polyte_virtual_shadow_gpu_tests
