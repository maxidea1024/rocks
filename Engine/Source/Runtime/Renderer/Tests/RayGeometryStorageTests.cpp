#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Graphics/AccelerationStructure.h>
#include <Platform/Fatal.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RayGeometryStorage.h>
#include <Renderer/SceneGpuFrame.h>
#include <TestSupport/Test.h>

// BLAS 저장소의 시험이다(Docs/Design/RayScene 4.1절): 덩어리 나누기, 큰 구조의 자기 버퍼, 놓은
// 자리와 버퍼 번호의 다시 쓰기, 프레임마다 한 번 들이기, 생성 실패.
using namespace rocks;
using namespace rocks::render;

namespace ray_geometry_storage_tests_file {

constexpr uint64 Unit = graphics::AccelerationStructureAlignment;

ShaderSetDesc EmptySetDesc(Allocator& allocator, graphics::Device& device) noexcept {
    ShaderSetDesc desc;
    desc.allocator = &allocator;
    desc.device = &device;
    return desc;
}

struct Bench {
    testing::GraphBench graphs;
    PipelineCache cache{graphs.allocator, graphs.device};
    ShaderSet shaders{EmptySetDesc(graphs.allocator, graphs.device)};
    Array<RenderHandle> retired{graphs.allocator};
    RayGeometryStorage storage{graphs.allocator};

    SceneGpuFrame FrameOf(RenderGraph& graph) noexcept {
        return SceneGpuFrame{graphs.device, graphs.handles, graph,       cache,
                             shaders,       retired,        graphs.frame};
    }

    RayStorageRange Allocate(const SceneGpuFrame& frame, uint64 bytes) noexcept {
        auto range = storage.Allocate(frame, bytes);
        if (!range) {
            platform::Fatal("ray geometry storage test allocation failed");
        }

        return range.Value();
    }
};

// 작은 구조들은 한 덩어리를 겹치지 않게 나누고, 덩어리보다 큰 구조는 크기에 맞는 버퍼를 갖는다.
TEST(RayGeometryStorage_SmallRangesShareABlock) {
    Bench bench;
    RenderGraph graph(bench.graphs.Next());
    const SceneGpuFrame frame = bench.FrameOf(graph);
    const RayStorageRange first = bench.Allocate(frame, 3 * Unit);
    const RayStorageRange second = bench.Allocate(frame, Unit);
    CHECK(first.block == second.block && !first.IsNull());
    CHECK(RayGeometryStorage::OffsetOf(first) % Unit == 0);
    CHECK(second.units.first >= first.units.first + 3 ||
          first.units.first >= second.units.first + 1);
    CHECK(bench.storage.Bytes() == RayStorageBlockBytes);

    const uint64 largeBytes = RayStorageBlockBytes + 5 * Unit;
    const RayStorageRange large = bench.Allocate(frame, largeBytes);
    CHECK(large.block != first.block && RayGeometryStorage::OffsetOf(large) == 0);
    CHECK(bench.storage.Bytes() == RayStorageBlockBytes + largeBytes);
    CHECK(bench.graphs.Count(testing::RecordingDevice::Op::CreateBuffer) == 2);
    bench.storage.Release(bench.retired);
}

// 놓은 자리는 다시 쓰고, 빈 버퍼만 놓으며, 놓은 버퍼의 번호는 다음 버퍼가 쓴다.
TEST(RayGeometryStorage_FreedRangesAndBlocksAreReused) {
    Bench bench;
    RenderGraph graph(bench.graphs.Next());
    const SceneGpuFrame frame = bench.FrameOf(graph);
    RayStorageRange small = bench.Allocate(frame, Unit);
    RayStorageRange full = bench.Allocate(frame, RayStorageBlockBytes);
    const uint32 smallBlock = small.block;
    CHECK(full.block != smallBlock);
    bench.storage.Free(small);
    CHECK(small.IsNull());
    // 빈 범위를 놓아도 된다.
    bench.storage.Free(small);
    small = bench.Allocate(frame, 2 * Unit);
    CHECK(small.block == smallBlock);

    bench.storage.Free(small);
    bench.storage.ReleaseEmptyBlocks(bench.retired);
    CHECK(bench.retired.Size() == 1);
    CHECK(!bench.storage.IsLive(smallBlock) && bench.storage.IsLive(full.block));
    CHECK(bench.storage.Bytes() == RayStorageBlockBytes);
    bench.storage.ReleaseEmptyBlocks(bench.retired);
    CHECK(bench.retired.Size() == 1);

    small = bench.Allocate(frame, Unit);
    CHECK(small.block == smallBlock && bench.storage.IsLive(smallBlock));
    CHECK(bench.storage.BlockCount() == 2);
    bench.storage.Release(bench.retired);
    CHECK(bench.retired.Size() == 3);
    CHECK(bench.storage.Bytes() == 0 && bench.storage.BlockCount() == 0);
}

// 한 프레임에는 같은 그래프 버퍼를 준다.
TEST(RayGeometryStorage_ImportsOncePerFrame) {
    Bench bench;
    uint32 block = NoRayStorageBlock;
    GraphBuffer imported;
    {
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame = bench.FrameOf(graph);
        block = bench.Allocate(frame, Unit).block;
        const auto first = bench.storage.Import(frame, block);
        const auto again = bench.storage.Import(frame, block);
        REQUIRE(first && again);
        CHECK(first.Value() == again.Value());
        imported = first.Value();
    }

    RenderGraph graph(bench.graphs.Next());
    const auto next = bench.storage.Import(bench.FrameOf(graph), block);
    REQUIRE(next.IsOk());
    CHECK(next.Value() != imported);
    bench.storage.Release(bench.retired);
}

// 버퍼를 만들지 못하면 오류를 그대로 돌려주고, 다음에 다시 만든다.
TEST(RayGeometryStorage_FailedBuffersAreTriedAgain) {
    Bench bench;
    RenderGraph graph(bench.graphs.Next());
    const SceneGpuFrame frame = bench.FrameOf(graph);
    bench.graphs.device.SetCreateBufferError(ErrorCode::OutOfMemory);
    const auto failed = bench.storage.Allocate(frame, Unit);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(bench.storage.Bytes() == 0 && bench.graphs.handles.Count() == 0);
    bench.graphs.device.SetCreateBufferError(ErrorCode::None);
    CHECK(bench.storage.Allocate(frame, Unit).IsOk());
    CHECK(bench.storage.BlockCount() == 1);
    bench.storage.Release(bench.retired);
}

} // namespace ray_geometry_storage_tests_file
