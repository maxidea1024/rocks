#include "VirtualShadowGpuBench.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Thread.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineCompiler.h>
#include <Renderer/RendererLaneScenes.h>
#include <TestSupport/Test.h>

// 호스트가 프레임 첫머리에 부르는 RendererLaneScenes::FollowResources의 시험이다
// (Docs/Design/PipelinePrewarm 5b.3절).
using namespace rocks;
using namespace rocks::render;

namespace renderer_lane_scenes_resources_tests_file {

using rocks::render::renderer_gpu_virtual_shadow_tests::AllFeatures;
using rocks::render::renderer_gpu_virtual_shadow_tests::Bench;
using rocks::render::renderer_gpu_virtual_shadow_tests::HeapBench;
using rocks::render::testing::RegistryShaderSet;

// 요청받은 라이브러리를 그 자리에서 만들어 주는 공급자다.
class FrameShaderProvider final : public ShaderProvider {
public:
    Result<void> RequestLibrary(const ShaderProvisionRequest& request,
                                ShaderSet& set) noexcept override {
        Array<uint8> bytes(allocator_);
        const bool built = RegistryShaderSet::BuildLibrary(
            allocator_, *request.registry, bytes, request.library, 0, false,
            &frame_shader_layouts::FillFrameLayout, AllFeatures);
        set.CompleteProvision(built ? Result<void>::Success()
                                    : Result<void>::Failure(ErrorCode::OutOfMemory),
                              Move(bytes), StringView());
        return Result<void>::Success();
    }

private:
    SystemAllocator allocator_;
};

void Finish(PipelineCompiler& compiler) noexcept {
    while (compiler.UnfinishedCount() != 0) {
        platform::YieldThread();
    }
}

// 장면을 열기 전과 engine_compute를 끈 동안에는 청하지 않는다. 켜면 장면의 캐시와 밉을 만드는
// 캐시에 청하고, 그 뒤의 프레임에는 다시 청하지 않는다. 닫았다가 새 캐시로 열면 같은 집합이어도
// 다시 청한다.
TEST(RendererLaneScenes_FollowResourcesPrewarms) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    bench.gpu.Close(bench.graphs.device, bench.retired);
    EngineShaderHost host(bench.graphs.allocator);
    REQUIRE(Bench::Register(host.Registry()));
    FrameShaderProvider provider;
    REQUIRE(host.AttachProvider(provider));
    EngineRenderResources resources(bench.graphs.allocator);
    REQUIRE(resources.Open(bench.graphs.device, host));
    auto compiler = resources.Compiler();
    auto utilities = resources.UtilityPipelines();
    REQUIRE(compiler && utilities);

    RendererDesc desc;
    desc.scheduler = &bench.scheduler;
    desc.frameSlots = DefaultFrameSlots;
    RendererGpuDesc gpuDesc;
    gpuDesc.builtinResources = &resources.Builtins();
    // 스택에 두면 여는 동안 넘친다.
    auto owned = UniquePtr<RendererLaneScenes>::TryMake(bench.graphs.allocator,
                                                        bench.graphs.allocator, desc, gpuDesc);
    REQUIRE(owned);
    RendererLaneScenes& scenes = *owned.Value();
    PipelinePrewarmSettings settings;
    settings.threads = 1;
    usize made = 0;
    {
        PipelineCache cache(bench.graphs.allocator, bench.graphs.device, compiler.Value());
        scenes.FollowResources(cache, resources, settings);
        CHECK(compiler.Value()->ThreadCount() == 0 && cache.Size() == 0);

        REQUIRE(scenes.Open(bench.graphs.device, bench.graphs.handles, *resources.Shaders(),
                            resources.ProjectShaders(), bench.slots));
        settings.engineCompute = false;
        scenes.FollowResources(cache, resources, settings);
        CHECK(compiler.Value()->ThreadCount() == 0 && cache.Size() == 0);

        settings.engineCompute = true;
        scenes.FollowResources(cache, resources, settings);
        Finish(*compiler.Value());
        made = cache.Size();
        CHECK(made > 100 && utilities.Value()->Size() != 0);
        CHECK(compiler.Value()->ThreadCount() == 1);
        const uint64 calls = bench.graphs.device.PipelineCreateCalls();
        scenes.FollowResources(cache, resources, settings);
        Finish(*compiler.Value());
        CHECK(bench.graphs.device.PipelineCreateCalls() == calls && cache.Size() == made);
    }

    scenes.Close(bench.graphs.device, bench.retired);
    {
        PipelineCache cache(bench.graphs.allocator, bench.graphs.device, compiler.Value());
        REQUIRE(scenes.Open(bench.graphs.device, bench.graphs.handles, *resources.Shaders(),
                            resources.ProjectShaders(), bench.slots));
        scenes.FollowResources(cache, resources, settings);
        Finish(*compiler.Value());
        CHECK(cache.Size() == made);
    }

    scenes.Close(bench.graphs.device, bench.retired);
    resources.Retire(bench.graphs.device);
    host.DetachProvider(provider);
}

} // namespace renderer_lane_scenes_resources_tests_file
