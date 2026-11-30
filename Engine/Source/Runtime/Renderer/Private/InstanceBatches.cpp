#include <Renderer/InstanceBatches.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

namespace {

// 정렬 항목이다(키 = 메시 index·generation·컬 방향, 같은 키 안은 장면 행 순).
struct BatchEntry {
    uint32 meshIndex = 0;
    uint32 meshGeneration = 0;
    uint32 cull = 0;
    uint32 sceneRow = 0;
    uint32 gpuRow = 0;
};

bool SameKey(const BatchEntry& left, const BatchEntry& right) noexcept {
    return left.meshIndex == right.meshIndex && left.meshGeneration == right.meshGeneration &&
           left.cull == right.cull;
}

bool Before(const BatchEntry& left, const BatchEntry& right) noexcept {
    if (left.meshIndex != right.meshIndex) {
        return left.meshIndex < right.meshIndex;
    }

    if (left.meshGeneration != right.meshGeneration) {
        return left.meshGeneration < right.meshGeneration;
    }

    if (left.cull != right.cull) {
        return left.cull < right.cull;
    }

    return left.sceneRow < right.sceneRow;
}

} // namespace

bool IsInstanceMoving(const RenderScene& scene, uint32 row) noexcept {
    const Mat4d& current = scene.LocalToWorld(row);
    const Mat4d& previous = scene.PreviousLocalToWorld(row);
    for (int index = 0; index < 16; ++index) {
        if (math::Abs(current.m[index] - previous.m[index]) > VelocityMoveTolerance) {
            return true;
        }
    }

    return false;
}

Result<uint32> AppendInstanceBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                     Span<const uint32> visibleRows, MeshPass pass,
                                     usize maxIndices, Allocator& scratch, Array<uint32>& indices,
                                     Array<InstanceBatch>& batches, bool movingOnly) noexcept {
    Array<BatchEntry> entries(scratch);
    if (auto reserved = entries.TryReserve(visibleRows.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    for (const uint32 row : visibleRows) {
        const uint32 gpuRow = gpuScene.GpuRowOf(row);
        if (gpuRow == NoGpuSceneRow || (movingOnly && !IsInstanceMoving(scene, row))) {
            continue;
        }

        const DrawItemKey& key = scene.DrawItem(row, pass);
        (void)entries.TryPushBack(BatchEntry{key.mesh.slot.index, key.mesh.slot.generation,
                                             static_cast<uint32>(key.cull), row, gpuRow});
    }

    entries.Sort([](const BatchEntry& left, const BatchEntry& right) noexcept {
        return Before(left, right);
    });

    uint32 skipped = 0;
    usize begin = 0;
    while (begin < entries.Size()) {
        usize end = begin + 1;
        while (end < entries.Size() && SameKey(entries[begin], entries[end])) {
            ++end;
        }

        const usize count = end - begin;
        if (indices.Size() + count > maxIndices) {
            ++skipped;
            begin = end;
            continue;
        }

        if (auto reserved = indices.TryEnsureCapacity(indices.Size() + count); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        const DrawItemKey& key = scene.DrawItem(entries[begin].sceneRow, pass);
        if (auto pushed = batches.TryPushBack(InstanceBatch{pass, key.mesh, key.cull,
                                                            static_cast<uint32>(indices.Size()),
                                                            static_cast<uint32>(count)});
            !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        for (usize index = begin; index < end; ++index) {
            (void)indices.TryPushBack(entries[index].gpuRow);
        }

        begin = end;
    }

    return Result<uint32>::Success(skipped);
}

} // namespace rocks::render
