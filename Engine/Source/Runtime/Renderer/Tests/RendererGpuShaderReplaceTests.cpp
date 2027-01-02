#include "../../RenderBase/Tests/CapturedLogs.h"
#include "VirtualShadowGpuBench.h"

#include <Platform/Thread.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <Renderer/RendererLaneScenes.h>
#include <TestSupport/Test.h>

// 렌더러가 셰이더 집합을 바꿀 때 파이프라인 캐시를 함께 옮기는지 보는 시험이다
// (Docs/Design/PipelinePrewarm 5.2절): 코드가 같은 파이프라인은 그대로 쓰고, 새 집합을 열지 못하면
// 아무것도 회수하지 않는다.
using namespace rocks;
using namespace rocks::render;

namespace renderer_gpu_shader_replace_tests_file {

using rocks::render::renderer_gpu_virtual_shadow_tests::AllFeatures;
using rocks::render::renderer_gpu_virtual_shadow_tests::Bench;
using rocks::render::renderer_gpu_virtual_shadow_tests::HeapBench;
using rocks::render::testing::RegistryShaderSet;

// 시험 Project 라이브러리의 머티리얼 묶음이다.
constexpr uint64 Bundle = 0x51;

ShaderSetDesc Desc(Bench& bench, shader::ShaderLibraryKind library) noexcept {
    ShaderSetDesc desc =
        RegistryShaderSet::Desc(bench.graphs.allocator, bench.graphs.device, bench.registry);
    desc.library = library;
    return desc;
}

// changedType의 코드만 다른 집합으로 연다(0이면 모두 같다). bundle이 0이 아니면 Project 집합이다.
bool Open(Bench& bench, ShaderSet& set, uint64 bundle, uint64 changedType) noexcept {
    Array<uint8> bytes(bench.graphs.allocator);
    return RegistryShaderSet::BuildLibrary(
               bench.graphs.allocator, bench.registry, bytes,
               bundle != 0 ? shader::ShaderLibraryKind::Project : shader::ShaderLibraryKind::Engine,
               bundle, false, &frame_shader_layouts::FillFrameLayout, AllFeatures,
               shader::ShaderRenderPathForwardPlus, changedType) &&
           set.OpenCooked(Move(bytes));
}

// pixelType으로 그리는 전체 화면 요청이다. 셰이더가 없으면 집합이 빈 요청이다.
GraphicsPipelineRequest Request(ShaderSet& set, uint64 bundle, uint64 pixelType) noexcept {
    const auto vertex =
        set.FindMaterialEntry(bundle, FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    const auto pixel = set.FindMaterialEntry(bundle, pixelType, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return {};
    }

    GraphicsPipelineRequest request;
    request.set = &set;
    request.vertexEntry = vertex.Value();
    request.pixelEntry = pixel.Value();
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = graphics::PixelFormat::RGBA8Unorm;
    request.state.raster = NoCull();
    request.state.depthStencil = DepthDisabled();
    return request;
}

// 그 요청의 파이프라인이다. 만들지 못하면 null이다.
graphics::PipelineHandle Pipeline(Bench& bench, ShaderSet& set, uint64 bundle,
                                  uint64 pixelType) noexcept {
    const auto made = bench.cache.FindOrCreate(Request(set, bundle, pixelType));
    return made ? made.Value() : graphics::PipelineHandle{};
}

TEST(RendererGpu_ReplaceEngineShadersKeepsUnchangedPipelines) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    ShaderSet next(Desc(bench, shader::ShaderLibraryKind::Engine));
    REQUIRE(Open(bench, next, 0, CopyTexturePixelType.hash));
    const auto changed = Pipeline(bench, bench.shaders.set, 0, CopyTexturePixelType.hash);
    const auto kept = Pipeline(bench, bench.shaders.set, 0, TonemapPixelType.hash);
    REQUIRE(!changed.IsNull() && !kept.IsNull());
    CHECK(bench.cache.Size() == 2);

    REQUIRE(bench.gpu.ReplaceEngineShaders(bench.cache, next));
    CHECK(bench.cache.Size() == 1);
    CHECK(Pipeline(bench, next, 0, TonemapPixelType.hash) == kept);
    CHECK(bench.cache.Misses() == 2);
    CHECK(!(Pipeline(bench, next, 0, CopyTexturePixelType.hash) == changed));
    CHECK(bench.cache.Misses() == 3);
    bench.gpu.Close(bench.graphs.device, bench.retired);
}

// 새 집합을 열지 못하면 지금 집합으로 계속 그리므로 그 파이프라인도 모두 남는다.
TEST(RendererGpu_FailedEngineReplaceKeepsThePipelines) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    const auto made = Pipeline(bench, bench.shaders.set, 0, CopyTexturePixelType.hash);
    REQUIRE(!made.IsNull());
    const uint32 leases = bench.shaders.set.LeaseCount();
    ShaderSet closed(Desc(bench, shader::ShaderLibraryKind::Engine));
    CHECK(!bench.gpu.ReplaceEngineShaders(bench.cache, closed));
    CHECK(bench.cache.Size() == 1 && bench.shaders.set.LeaseCount() == leases);
    CHECK(Pipeline(bench, bench.shaders.set, 0, CopyTexturePixelType.hash) == made);
    CHECK(bench.cache.Misses() == 1);
}

TEST(RendererGpu_ReplaceProjectShadersKeepsUnchangedPipelines) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    ShaderSet first(Desc(bench, shader::ShaderLibraryKind::Project));
    ShaderSet second(Desc(bench, shader::ShaderLibraryKind::Project));
    REQUIRE(Open(bench, first, Bundle, 0));
    REQUIRE(Open(bench, second, Bundle, CopyTexturePixelType.hash));
    REQUIRE(bench.gpu.ReplaceProjectShaders(bench.cache, &first));
    const auto changed = Pipeline(bench, first, Bundle, CopyTexturePixelType.hash);
    const auto kept = Pipeline(bench, first, Bundle, TonemapPixelType.hash);
    REQUIRE(!changed.IsNull() && !kept.IsNull());

    REQUIRE(bench.gpu.ReplaceProjectShaders(bench.cache, &second));
    CHECK(bench.cache.Size() == 1 && first.LeaseCount() == 0 && second.LeaseCount() == 1);
    CHECK(Pipeline(bench, second, Bundle, TonemapPixelType.hash) == kept);
    CHECK(bench.cache.Misses() == 2);

    // 프로젝트를 닫으면 그 집합의 파이프라인이 모두 회수된다.
    REQUIRE(bench.gpu.ReplaceProjectShaders(bench.cache, nullptr));
    CHECK(bench.cache.Size() == 0 && second.LeaseCount() == 0);
}

// lane의 장면 렌더러는 자원 주인이 집합을 바꾸면 따라가고, 열지 못한 집합은 한 번만 시도한다.
// 그동안은 옛 집합이 Retire되었어도 이미 만든 파이프라인으로 계속 그린다.
TEST(RendererLaneScenes_FollowsTheShadersOfTheOwner) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    bench.gpu.Close(bench.graphs.device, bench.retired);
    RendererDesc desc;
    desc.scheduler = &bench.scheduler;
    desc.frameSlots = DefaultFrameSlots;
    // 스택에 두면 여는 동안 넘친다(HeapBench와 같은 까닭이다).
    auto owned = UniquePtr<RendererLaneScenes>::TryMake(
        bench.graphs.allocator, bench.graphs.allocator, desc, RendererGpuDesc{});
    REQUIRE(owned);
    RendererLaneScenes& scenes = *owned.Value();
    ShaderSet& first = bench.shaders.set;
    // 열기 전에는 아무 일도 하지 않는다.
    scenes.FollowShaders(bench.cache, &first, nullptr);
    REQUIRE(scenes.Open(bench.graphs.device, bench.graphs.handles, first, nullptr, bench.slots));
    const uint32 leases = first.LeaseCount();
    // 그리는 쪽은 집합을 열 때 찾은 항목 번호를 들고 있다.
    const GraphicsPipelineRequest held = Request(first, 0, CopyTexturePixelType.hash);
    const auto changed = Pipeline(bench, first, 0, CopyTexturePixelType.hash);
    const auto kept = Pipeline(bench, first, 0, TonemapPixelType.hash);
    REQUIRE(leases != 0 && !changed.IsNull() && !kept.IsNull());
    scenes.FollowShaders(bench.cache, &first, nullptr);
    CHECK(bench.cache.Size() == 2 && first.LeaseCount() == leases);

    first.Retire();
    {
        render::testing::CapturedLogs captured;
        LogInstallScope installed(captured.logs);
        ShaderSet closed(Desc(bench, shader::ShaderLibraryKind::Engine));
        scenes.FollowShaders(bench.cache, &closed, nullptr);
        const uint32 errors = captured.CountAll(LogLevel::Error);
        CHECK(errors != 0);
        scenes.FollowShaders(bench.cache, &closed, nullptr);
        CHECK(captured.CountAll(LogLevel::Error) == errors);
    }

    CHECK(bench.cache.Size() == 2 && first.LeaseCount() == leases);
    const auto still = bench.cache.FindOrCreate(held);
    CHECK(still.IsOk() && still.Value() == changed);

    ShaderSet next(Desc(bench, shader::ShaderLibraryKind::Engine));
    REQUIRE(Open(bench, next, 0, CopyTexturePixelType.hash));
    scenes.FollowShaders(bench.cache, &next, nullptr);
    CHECK(bench.cache.Size() == 1 && first.LeaseCount() == 0 && next.LeaseCount() == leases);
    CHECK(Pipeline(bench, next, 0, TonemapPixelType.hash) == kept);

    // Project 집합도 같은 호출로 따라가고, 없어지면 놓는다.
    ShaderSet project(Desc(bench, shader::ShaderLibraryKind::Project));
    REQUIRE(Open(bench, project, Bundle, 0));
    scenes.FollowShaders(bench.cache, &next, &project);
    CHECK(project.LeaseCount() == 1);
    scenes.FollowShaders(bench.cache, &next, nullptr);
    CHECK(project.LeaseCount() == 0 && next.LeaseCount() == leases);
    scenes.Close(bench.graphs.device, bench.retired);
    CHECK(next.LeaseCount() == 0);
}

// 미리 만들기를 청하는 집합은 렌더러가 받아들인 것이다. 열지 못한 집합으로는 청하지 않아, 그 집합을
// 잡아 두지 않는다. 코드가 같은 것은 집합이 바뀌어도 다시 만들지 않는다.
TEST(RendererLaneScenes_PrewarmsTheShadersInUse) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    bench.gpu.Close(bench.graphs.device, bench.retired);
    RendererDesc desc;
    desc.scheduler = &bench.scheduler;
    desc.frameSlots = DefaultFrameSlots;
    auto owned = UniquePtr<RendererLaneScenes>::TryMake(
        bench.graphs.allocator, bench.graphs.allocator, desc, RendererGpuDesc{});
    REQUIRE(owned);
    RendererLaneScenes& scenes = *owned.Value();
    ShaderSet& first = bench.shaders.set;
    ShaderSet closed(Desc(bench, shader::ShaderLibraryKind::Engine));
    ShaderSet next(Desc(bench, shader::ShaderLibraryKind::Engine));
    REQUIRE(Open(bench, next, 0, GenerateMipsComputeType.hash));
    PipelineCompiler compiler(bench.graphs.allocator, bench.graphs.device);
    PipelineCache cache(bench.graphs.allocator, bench.graphs.device, &compiler);
    const auto finish = [&compiler]() noexcept {
        while (compiler.UnfinishedCount() != 0) {
            platform::YieldThread();
        }
    };
    scenes.PrewarmEngineCompute(cache);
    CHECK(compiler.UnfinishedCount() == 0 && cache.Size() == 0);

    REQUIRE(scenes.Open(bench.graphs.device, bench.graphs.handles, first, nullptr, bench.slots));
    const uint32 leases = first.LeaseCount();
    scenes.PrewarmEngineCompute(cache);
    finish();
    const usize made = cache.Size();
    CHECK(made > 100 && first.LeaseCount() == leases);
    const uint64 calls = bench.graphs.device.PipelineCreateCalls();
    {
        render::testing::CapturedLogs captured;
        LogInstallScope installed(captured.logs);
        scenes.FollowShaders(cache, &closed, nullptr);
        scenes.PrewarmEngineCompute(cache);
    }

    finish();
    CHECK(closed.LeaseCount() == 0 && cache.Size() == made);
    CHECK(bench.graphs.device.PipelineCreateCalls() == calls);

    scenes.FollowShaders(cache, &next, nullptr);
    scenes.PrewarmEngineCompute(cache);
    finish();
    const uint64 changed = bench.graphs.device.PipelineCreateCalls() - calls;
    CHECK(cache.Size() == made && changed != 0 && changed < 32);
    CHECK(first.LeaseCount() == 0 && next.LeaseCount() == leases);
    scenes.Close(bench.graphs.device, bench.retired);
}

} // namespace renderer_gpu_shader_replace_tests_file
