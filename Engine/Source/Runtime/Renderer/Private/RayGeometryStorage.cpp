#include <Renderer/RayGeometryStorage.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/DeviceTypes.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SceneGpuFrame.h>

#include "OwnedBuffer.h"

namespace rocks::render {

namespace {

constexpr char RayStorageName[] = "RayGeometryStorage";
constexpr uint32 RayStorageBlockUnits =
    static_cast<uint32>(RayStorageBlockBytes / graphics::AccelerationStructureAlignment);

} // namespace

RayGeometryStorage::Block::Block(Allocator& allocator, uint32 units) noexcept
    : ranges(allocator, units) {
}

RayGeometryStorage::RayGeometryStorage(Allocator& allocator) noexcept
    : allocator_(&allocator), blocks_(allocator) {
}

Result<RayStorageRange> RayGeometryStorage::Allocate(const SceneGpuFrame& frame,
                                                     uint64 bytes) noexcept {
    using Out = Result<RayStorageRange>;
    ROCKS_ASSERT(bytes != 0 && bytes % graphics::AccelerationStructureAlignment == 0);
    const uint64 wanted = bytes / graphics::AccelerationStructureAlignment;
    if (wanted > NumericLimits<uint32>::Max()) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 units = static_cast<uint32>(wanted);
    for (uint32 block = 0; block < BlockCount(); ++block) {
        if (!IsLive(block)) {
            continue;
        }

        auto first = blocks_[block].ranges.Allocate(units);
        if (first) {
            return Out::Success(RayStorageRange{block, ElementRange{first.Value(), units}});
        }

        if (first.Error() != ErrorCode::CapacityExceeded) {
            return Out::Failure(first.Error());
        }
    }

    auto added = AddBlock(frame, math::Max(units, RayStorageBlockUnits));
    if (!added) {
        return Out::Failure(added.Error());
    }

    auto first = blocks_[added.Value()].ranges.Allocate(units);
    if (!first) {
        return Out::Failure(first.Error());
    }

    return Out::Success(RayStorageRange{added.Value(), ElementRange{first.Value(), units}});
}

Result<uint32> RayGeometryStorage::AddBlock(const SceneGpuFrame& frame, uint32 units) noexcept {
    uint32 index = 0;
    while (index < BlockCount() && IsLive(index)) {
        ++index;
    }

    if (index == BlockCount()) {
        if (auto pushed = blocks_.TryPushBack(Block(*allocator_, units)); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    graphics::BufferDesc desc;
    desc.size = uint64{units} * graphics::AccelerationStructureAlignment;
    desc.usage = graphics::BufferUsage::AccelerationStructure;
    auto handle = CreateOwnedBuffer(frame.device, frame.handles, desc, {}, RayStorageName);
    if (!handle) {
        return Result<uint32>::Failure(handle.Error());
    }

    blocks_[index] = Block(*allocator_, units);
    blocks_[index].handle = handle.Value();
    blocks_[index].bytes = desc.size;
    bytes_ += desc.size;
    return Result<uint32>::Success(index);
}

void RayGeometryStorage::Free(RayStorageRange& range) noexcept {
    if (!range.IsNull()) {
        blocks_[range.block].ranges.Free(range.units.first, range.units.count);
        range = RayStorageRange{};
    }
}

void RayGeometryStorage::ReleaseEmptyBlocks(Array<RenderHandle>& retired) noexcept {
    for (Block& block : blocks_) {
        if (!block.handle.IsNull() && block.ranges.AllocatedCount() == 0) {
            bytes_ -= block.bytes;
            HandBackResource(block.handle, retired, RayStorageName);
        }
    }
}

Result<GraphBuffer> RayGeometryStorage::Import(const SceneGpuFrame& frame, uint32 block) noexcept {
    Block& entry = blocks_[block];
    if (entry.importedFrame != frame.number || entry.imported.IsNull()) {
        auto imported = frame.graph.ImportBuffer(entry.handle, RayStorageName);
        if (!imported) {
            return imported;
        }

        entry.imported = imported.Value();
        entry.importedFrame = frame.number;
    }

    return Result<GraphBuffer>::Success(entry.imported);
}

uint64 RayGeometryStorage::OffsetOf(const RayStorageRange& range) noexcept {
    return uint64{range.units.first} * graphics::AccelerationStructureAlignment;
}

void RayGeometryStorage::Release(Array<RenderHandle>& retired) noexcept {
    for (Block& block : blocks_) {
        HandBackResource(block.handle, retired, RayStorageName);
    }

    blocks_.Clear();
    bytes_ = 0;
}

} // namespace rocks::render
