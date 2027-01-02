#include "VirtualShadowGpuBench.h"

#include <Shared/GpuSceneLayout.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <TestSupport/Test.h>

// GPU Scene 버퍼를 늘리는 프레임의 시험이다(Docs/Design/Renderer 55.4절 "용량"). 옛 행은 GPU 복사로
// 옮기고 바뀐 행만 올리는지 기록 장치로 본다.
using namespace rocks;
using namespace rocks::render;
namespace renderer_gpu_scene_growth_tests_file {

using renderer_gpu_virtual_shadow_tests::AllFeatures;
using renderer_gpu_virtual_shadow_tests::Bench;
using renderer_gpu_virtual_shadow_tests::HeapBench;
using renderer_gpu_virtual_shadow_tests::Mesh;
using renderer_gpu_virtual_shadow_tests::Surface;

namespace {

constexpr uint32 GrowthRows = 8;
// HeapBench의 Start가 더하는 물체 수다. 행 0부터 받는다.
constexpr uint32 FirstInstances = 3;
constexpr uint32 MoreInstances = 16;
constexpr uint64 RowBytes = uint64{GpuSceneInstanceFloat4Count} * sizeof(shader::ShaderFloat4);

// 처음 버퍼에 들어가지 않는 수의 물체를 더하는 프레임이다. 새 버퍼는 이 프레임에 만들고 다음
// 프레임에 바꾼다.
bool AddMore(Bench& bench) noexcept {
    RenderInstanceAdd adds[MoreInstances];
    for (uint32 index = 0; index < MoreInstances; ++index) {
        RenderInstanceDesc desc;
        desc.mesh = Mesh;
        desc.localToWorld =
            Mat4d::Translation(Vec3d(2000.0, static_cast<double>(index) * 200.0, 0.0));
        desc.sectionMaterials = Span<const RenderMaterialId>(&Surface, 1);
        adds[index] = {RenderInstanceId{SlotHandle{FirstInstances + index, 1}}, desc};
    }

    SceneChangeList changes;
    changes.adds = adds;
    return bench.Frame(changes);
}

// first번째 갱신부터 destination의 row행을 덮는 갱신이 있는가다.
bool Uploads(const testing::RecordingDevice& device, graphics::BufferHandle destination,
             usize first, uint32 row) noexcept {
    const auto updates = device.BufferUpdates();
    for (usize index = first; index < updates.Size(); ++index) {
        if (updates[index].buffer == destination && updates[index].offset <= row * RowBytes &&
            updates[index].offset + updates[index].bytes >= (row + 1) * RowBytes) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(RendererGpu_SceneGrowthCopiesOldRows) {
    HeapBench heap(AllFeatures, GrowthRows);
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    Bench& bench = *heap.bench;
    testing::RecordingDevice& device = bench.graphs.device;
    REQUIRE(bench.Frame() && AddMore(bench));
    CHECK(device.BufferUploadCopies().IsEmpty());

    const usize updates = device.BufferUpdates().Size();
    REQUIRE(bench.Frame());
    REQUIRE(device.BufferUploadCopies().Size() == 1);
    const testing::RecordingDevice::BufferUploadCopy copy = device.BufferUploadCopies()[0];
    CHECK(copy.size == GrowthRows * RowBytes);
    CHECK(copy.sourceOffset == 0 && copy.destinationOffset == 0);
    // 복사가 이 프레임의 어떤 갱신보다 먼저다. 새 값을 옛 값으로 덮지 않는다.
    CHECK(copy.updatesBefore == updates);
    for (uint32 row = 0; row < FirstInstances; ++row) {
        CHECK(!Uploads(device, copy.destination, updates, row));
    }

    // 기다리던 물체가 새 행을 받는다.
    CHECK(Uploads(device, copy.destination, updates, GrowthRows));
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(device.BufferUploadCopies().Size() == 1);
}

// 복사를 쌓지 못한 프레임은 실패하고 옛 버퍼를 그대로 둔다. 다음 프레임이 다시 복사하고 모든 행을
// 올린다.
TEST(RendererGpu_SceneGrowthRetriesAfterFailedCopy) {
    HeapBench heap(AllFeatures, GrowthRows);
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    Bench& bench = *heap.bench;
    testing::RecordingDevice& device = bench.graphs.device;
    REQUIRE(bench.Frame() && AddMore(bench));
    device.SetBufferUploadCopyError(ErrorCode::DependencyFailed);
    CHECK(!bench.Frame());
    CHECK(device.BufferUploadCopies().IsEmpty());

    device.SetBufferUploadCopyError(ErrorCode::None);
    const usize updates = device.BufferUpdates().Size();
    REQUIRE(bench.Frame());
    REQUIRE(device.BufferUploadCopies().Size() == 1);
    const testing::RecordingDevice::BufferUploadCopy copy = device.BufferUploadCopies()[0];
    for (uint32 row = 0; row < FirstInstances + MoreInstances; ++row) {
        CHECK(Uploads(device, copy.destination, updates, row));
    }
}

} // namespace renderer_gpu_scene_growth_tests_file
