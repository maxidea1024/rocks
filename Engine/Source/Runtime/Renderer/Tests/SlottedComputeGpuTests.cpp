#include "../../RenderBase/Tests/CapturedLogs.h"
#include "../Private/EngineComputeDispatch.h"
#include "../Private/SlottedComputeGpu.h"
#include "VirtualShadowGpuBench.h"

#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/SlottedCompute.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <TestSupport/Test.h>

// 번호로 묶는 compute가 번호를 셰이더의 이름에서 찾는지 보는 시험이다
// (Docs/Design/PipelinePrewarm 5b.2a절).
using namespace rocks;
using namespace rocks::render;

namespace slotted_compute_gpu_tests_file {

using rocks::render::renderer_gpu_virtual_shadow_tests::Bench;
using rocks::render::renderer_gpu_virtual_shadow_tests::HeapBench;

// 결과의 번호는 묶는 쪽이 준 이름의 차례를 따르고, 번호 자체는 셰이더의 차례를 따른다.
TEST(SlottedCompute_SlotsFollowTheNames) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    const char* const reads[] = {InstanceListIndicesName, InstanceListPrefixName};
    const char* const swapped[] = {InstanceListPrefixName, InstanceListIndicesName};
    const char* const writes[] = {InstanceListOutputName};
    SlottedComputeDesc desc{InstanceListWriteComputeType, 0, sizeof(InstanceListConstants), reads,
                            writes};
    const auto straight = OpenSlottedCompute(bench.shaders.set, bench.cache, desc, "test");
    desc.reads = swapped;
    const auto crossed = OpenSlottedCompute(bench.shaders.set, bench.cache, desc, "test");
    REQUIRE(straight && crossed);
    CHECK(straight.Value().reads[0] == 0 && straight.Value().reads[1] == 3);
    CHECK(crossed.Value().reads[0] == 3 && crossed.Value().reads[1] == 0);
    CHECK(straight.Value().writes[0] == 0);
    CHECK(straight.Value().pipeline == crossed.Value().pipeline && bench.cache.Size() == 1);
}

// 셰이더에 없는 자원을 묶으려 하거나 상수의 크기가 다르면 열 때 오류다.
TEST(SlottedCompute_RefusesWhatTheShaderLacks) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    render::testing::CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    const char* const reads[] = {InstanceListIndicesName, LightGridCountsName};
    const char* const writes[] = {InstanceListOutputName};
    SlottedComputeDesc desc{InstanceListWriteComputeType, 0, sizeof(InstanceListConstants), reads,
                            writes};
    CHECK(OpenSlottedCompute(bench.shaders.set, bench.cache, desc, "test").Error() ==
          ErrorCode::NotFound);
    desc.reads = Span<const char* const>(reads, 1);
    desc.writes = Span<const char* const>(reads, 1);
    CHECK(OpenSlottedCompute(bench.shaders.set, bench.cache, desc, "test").Error() ==
          ErrorCode::NotFound);
    desc.writes = writes;
    desc.constantBytes = sizeof(InstanceListConstants) + 16;
    CHECK(OpenSlottedCompute(bench.shaders.set, bench.cache, desc, "test").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(captured.CountAll(LogLevel::Error) == 3 && bench.cache.Size() == 0);
}

// 파이프라인을 셰이더만 보고 만들므로 장치는 보내지 않은 상수를 알아채지 못한다. pass를 넣을 때
// 막는다.
TEST(EngineComputeDispatch_ChecksTheRootConstants) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened);
    Bench& bench = *heap.bench;
    ShaderSet& set = bench.shaders.set;
    const auto entry = set.FindEntry(VirtualShadowDirectionalMaskComputeType.hash);
    REQUIRE(entry);
    const auto map = ShaderResourceMap::BuildCompute(
        bench.graphs.allocator,
        shader::ShaderParameterLayoutOf<VirtualShadowDirectionalMaskParameters>(),
        set.BindingLayout(entry.Value()));
    REQUIRE(map);
    render::testing::CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    CHECK(engine_compute::CheckRootConstants(set, entry.Value(), map.Value(),
                                             sizeof(VirtualShadowMaskConstants)));
    CHECK(captured.CountAll(LogLevel::Error) == 0);
    CHECK(engine_compute::CheckRootConstants(set, entry.Value(), map.Value(), 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(engine_compute::CheckRootConstants(set, entry.Value(), map.Value(),
                                             sizeof(VirtualShadowMaskConstants) + 16)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(captured.CountAll(LogLevel::Error) == 2);
}

} // namespace slotted_compute_gpu_tests_file
