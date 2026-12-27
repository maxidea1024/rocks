#include "VulkanDeviceImpl.h"

// 광선 추적 가속 구조의 크기 질의와 빌드 명령이다(Docs/Design/RayScene 2.6절, UE
// VulkanRayTracing.cpp). 객체(VkAccelerationStructureKHR)는 버퍼 view와 함께 살고 죽는다. 빌드
// 명령은 버퍼 쓰기 명령처럼 앞뒤에 넓은 메모리 barrier를 스스로 낸다.
namespace rocks::graphics::vulkan {

namespace {

// 빌드 결과나 빌드가 읽은 버퍼를 뒤에서 만질 수 있는 단계와 접근이다.
constexpr VkPipelineStageFlags StagesAfterBuild =
    VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
    VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
    VK_PIPELINE_STAGE_TRANSFER_BIT;
constexpr VkAccessFlags AccessAfterBuild =
    VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR |
    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT |
    VK_ACCESS_TRANSFER_WRITE_BIT;

VkBuildAccelerationStructureFlagsKHR BuildFlagsOf(AccelerationStructureBuildFlags flags) noexcept {
    VkBuildAccelerationStructureFlagsKHR result = 0;
    if (HasBuildFlag(flags, AccelerationStructureBuildFlags::PreferFastTrace)) {
        result |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    }

    if (HasBuildFlag(flags, AccelerationStructureBuildFlags::PreferFastBuild)) {
        result |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    }

    if (HasBuildFlag(flags, AccelerationStructureBuildFlags::AllowUpdate)) {
        result |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
    }

    return result;
}

constexpr uint64 AlignStorage(uint64 bytes) noexcept {
    return (bytes + AccelerationStructureAlignment - 1) & ~(AccelerationStructureAlignment - 1);
}

VkAccelerationStructureBuildGeometryInfoKHR
BuildInfoOf(VkAccelerationStructureTypeKHR type, AccelerationStructureBuildFlags flags,
            const VkAccelerationStructureGeometryKHR* geometry, uint32 geometryCount) noexcept {
    VkAccelerationStructureBuildGeometryInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    info.type = type;
    info.flags = BuildFlagsOf(flags);
    info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    info.geometryCount = geometryCount;
    info.pGeometries = geometry;
    return info;
}

VkAccelerationStructureGeometryKHR InstanceGeometry(VkDeviceAddress instances) noexcept {
    VkAccelerationStructureGeometryKHR geometry = {};
    geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    geometry.geometry.instances.data.deviceAddress = instances;
    return geometry;
}

} // namespace

VkDeviceAddress VulkanDevice::BufferAddress(VkBuffer buffer) const noexcept {
    VkBufferDeviceAddressInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    info.buffer = buffer;
    return functions_.vkGetBufferDeviceAddressKHR(device_, &info);
}

Result<void> VulkanDevice::PushRayGeometry(const RayTriangleGeometry& geometry,
                                           VkDeviceAddress vertices,
                                           VkDeviceAddress indices) noexcept {
    VkAccelerationStructureGeometryKHR desc = {};
    desc.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    desc.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    desc.flags = geometry.opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR
                                 : VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
    VkAccelerationStructureGeometryTrianglesDataKHR& triangles = desc.geometry.triangles;
    triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triangles.vertexData.deviceAddress = vertices;
    triangles.vertexStride = geometry.vertexStride;
    triangles.maxVertex = geometry.vertexCount - 1;
    triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
    if (!geometry.indices.IsNull()) {
        triangles.indexType = geometry.indexFormat == IndexFormat::UInt16 ? VK_INDEX_TYPE_UINT16
                                                                          : VK_INDEX_TYPE_UINT32;
        triangles.indexData.deviceAddress = indices;
    }

    VkAccelerationStructureBuildRangeInfoKHR range = {};
    range.primitiveCount = geometry.triangleCount;
    if (!rayGeometry_.TryPushBack(desc) || !rayRanges_.TryPushBack(range) ||
        !rayPrimitives_.TryPushBack(geometry.triangleCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

AccelerationStructureSizes
VulkanDevice::QuerySizes(const VkAccelerationStructureBuildGeometryInfoKHR& info,
                         const uint32* primitiveCounts) const noexcept {
    VkAccelerationStructureBuildSizesInfoKHR found = {};
    found.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    functions_.vkGetAccelerationStructureBuildSizesKHR(
        device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, primitiveCounts, &found);
    AccelerationStructureSizes sizes;
    sizes.storageBytes = AlignStorage(found.accelerationStructureSize);
    sizes.buildScratchBytes = AlignStorage(found.buildScratchSize);
    const bool updates = (info.flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR) != 0;
    sizes.updateScratchBytes = updates ? AlignStorage(found.updateScratchSize) : 0;
    return sizes;
}

Result<AccelerationStructureSizes>
VulkanDevice::QueryBottomLevelSizes(Span<const RayTriangleGeometry> geometry,
                                    AccelerationStructureBuildFlags flags) noexcept {
    using Sizes = Result<AccelerationStructureSizes>;
    platform::LockGuard lock(gate_);
    if (!rayQuery_) {
        return Sizes::Failure(ErrorCode::Unsupported);
    }

    if (geometry.IsEmpty() || !ValidateAccelerationStructureFlags(flags)) {
        return Sizes::Failure(ErrorCode::InvalidArgument);
    }

    rayGeometry_.Clear();
    rayRanges_.Clear();
    rayPrimitives_.Clear();
    for (const RayTriangleGeometry& item : geometry) {
        if (auto valid = ValidateRayTriangleGeometry(item); !valid) {
            return Sizes::Failure(valid.Error());
        }

        if (auto pushed = PushRayGeometry(item, 0, 0); !pushed) {
            return Sizes::Failure(pushed.Error());
        }
    }

    return Sizes::Success(
        QuerySizes(BuildInfoOf(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags,
                               rayGeometry_.Data(), static_cast<uint32>(rayGeometry_.Size())),
                   rayPrimitives_.Data()));
}

Result<AccelerationStructureSizes>
VulkanDevice::QueryTopLevelSizes(uint32 instanceCount,
                                 AccelerationStructureBuildFlags flags) noexcept {
    using Sizes = Result<AccelerationStructureSizes>;
    platform::LockGuard lock(gate_);
    if (!rayQuery_) {
        return Sizes::Failure(ErrorCode::Unsupported);
    }

    if (instanceCount > MaxRayInstanceValue || !ValidateAccelerationStructureFlags(flags)) {
        return Sizes::Failure(ErrorCode::InvalidArgument);
    }

    const VkAccelerationStructureGeometryKHR geometry = InstanceGeometry(0);
    return Sizes::Success(
        QuerySizes(BuildInfoOf(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, flags, &geometry, 1),
                   &instanceCount));
}

Result<uint64> VulkanDevice::GetAccelerationStructureAddress(BufferViewHandle view) noexcept {
    platform::LockGuard lock(gate_);
    if (!rayQuery_) {
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    auto found = FindBuildDestination(view, AccelerationStructureLevel::Bottom);
    return found ? Result<uint64>::Success(found.Value()->address)
                 : Result<uint64>::Failure(found.Error());
}

Result<BufferViewRecord*>
VulkanDevice::FindBuildDestination(BufferViewHandle view,
                                   AccelerationStructureLevel level) noexcept {
    BufferViewRecord* record = bufferViews_.Find(view.slot);
    if (record == nullptr) {
        return Result<BufferViewRecord*>::Failure(ErrorCode::StaleHandle);
    }

    return record->kind == BufferViewKind::AccelerationStructure && record->level == level
               ? Result<BufferViewRecord*>::Success(record)
               : Result<BufferViewRecord*>::Failure(ErrorCode::InvalidArgument);
}

Result<VulkanDevice::PreparedBottomLevel>
VulkanDevice::PrepareBottomLevel(const BottomLevelBuild& build) noexcept {
    using Prepared = Result<PreparedBottomLevel>;
    const auto reject = [&](ErrorCode code, const char* detail) noexcept {
        auto failed = FailCode("BuildBottomLevels", code, detail);
        return Prepared::Failure(failed.Error());
    };
    if (auto valid = ValidateBottomLevelBuild(build); !valid) {
        return reject(valid.Error(), "bottom level build breaks the build rules");
    }

    PreparedBottomLevel prepared;
    prepared.firstGeometry = rayGeometry_.Size();
    for (const RayTriangleGeometry& item : build.geometry) {
        const BufferRecord* vertices = buffers_.Find(item.vertices.slot);
        const BufferRecord* indices = buffers_.Find(item.indices.slot);
        if (vertices == nullptr || (indices == nullptr && !item.indices.IsNull())) {
            return Prepared::Failure(ErrorCode::StaleHandle);
        }

        const BufferDesc indexDesc = indices != nullptr ? indices->desc : BufferDesc{};
        if (auto valid = ValidateRayTriangleBuffers(item, vertices->desc, indexDesc); !valid) {
            return reject(valid.Error(),
                          "ray geometry reads outside its buffers or without ShaderRead");
        }

        auto pushed = PushRayGeometry(
            item, BufferAddress(vertices->buffer) + item.vertexOffset,
            indices != nullptr ? BufferAddress(indices->buffer) + item.indexOffset : 0);
        if (!pushed) {
            return Prepared::Failure(pushed.Error());
        }
    }

    auto destination = FindBuildDestination(build.destination, AccelerationStructureLevel::Bottom);
    if (!destination) {
        return Prepared::Failure(destination.Error());
    }

    const BufferRecord* scratch = buffers_.Find(build.scratch.slot);
    if (scratch == nullptr) {
        return Prepared::Failure(ErrorCode::StaleHandle);
    }

    const AccelerationStructureSizes sizes =
        QuerySizes(BuildInfoOf(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, build.flags,
                               rayGeometry_.Data() + prepared.firstGeometry,
                               static_cast<uint32>(build.geometry.Size())),
                   rayPrimitives_.Data() + prepared.firstGeometry);
    prepared.destination = destination.Value();
    prepared.scratchBytes = build.update ? sizes.updateScratchBytes : sizes.buildScratchBytes;
    if (sizes.storageBytes > prepared.destination->range ||
        !ValidateBuildScratch(scratch->desc, build.scratchOffset, prepared.scratchBytes)) {
        return reject(ErrorCode::InvalidArgument,
                      "bottom level storage or scratch is smaller than the build needs");
    }

    if (build.update &&
        prepared.destination->buildSignature != BottomLevelSignature(build.geometry, build.flags)) {
        return reject(ErrorCode::InvalidArgument,
                      "bottom level update differs from the build it refines, or nothing was "
                      "built");
    }

    prepared.scratch = BufferAddress(scratch->buffer) + build.scratchOffset;
    return Prepared::Success(prepared);
}

void VulkanDevice::BeforeBuild() noexcept {
    VkMemoryBarrier barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                            VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                            VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    functions_.vkCmdPipelineBarrier(frame_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                    VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1,
                                    &barrier, 0, nullptr, 0, nullptr);
}

void VulkanDevice::AfterBuild() noexcept {
    VkMemoryBarrier barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    barrier.dstAccessMask = AccessAfterBuild;
    functions_.vkCmdPipelineBarrier(frame_, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                                    StagesAfterBuild, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

Result<void> VulkanDevice::BuildBottomLevels(Span<const BottomLevelBuild> builds) noexcept {
    platform::LockGuard lock(gate_);
    if (!rayQuery_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    rayGeometry_.Clear();
    rayRanges_.Clear();
    rayPrimitives_.Clear();
    preparedBuilds_.Clear();
    buildRanges_.Clear();
    for (const BottomLevelBuild& build : builds) {
        auto prepared = PrepareBottomLevel(build);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        const PreparedBottomLevel& item = prepared.Value();
        const BuildMemoryRange storage{BufferHandle{item.destination->source},
                                       item.destination->offset, item.destination->range};
        const BuildMemoryRange scratch{build.scratch, build.scratchOffset, item.scratchBytes};
        if (!preparedBuilds_.TryPushBack(item) || !buildRanges_.TryPushBack(storage) ||
            !buildRanges_.TryPushBack(scratch)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto disjoint = CheckBuildRangesDisjoint(buildRanges_.View()); !disjoint) {
        return FailCode("BuildBottomLevels", disjoint.Error(),
                        "bottom level builds of one command overlap in storage or scratch");
    }

    if (builds.IsEmpty()) {
        return Result<void>::Success();
    }

    // 구획 배열이 다 자란 뒤에 주소를 잡는다.
    rayBuildInfos_.Clear();
    rayRangeTable_.Clear();
    for (usize index = 0; index < builds.Size(); ++index) {
        const BottomLevelBuild& build = builds[index];
        const PreparedBottomLevel& prepared = preparedBuilds_[index];
        VkAccelerationStructureBuildGeometryInfoKHR info =
            BuildInfoOf(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, build.flags,
                        rayGeometry_.Data() + prepared.firstGeometry,
                        static_cast<uint32>(build.geometry.Size()));
        info.dstAccelerationStructure = prepared.destination->structure;
        info.scratchData.deviceAddress = prepared.scratch;
        if (build.update) {
            info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
            info.srcAccelerationStructure = prepared.destination->structure;
        }

        const VkAccelerationStructureBuildRangeInfoKHR* ranges =
            rayRanges_.Data() + prepared.firstGeometry;
        if (!rayBuildInfos_.TryPushBack(info) || !rayRangeTable_.TryPushBack(ranges)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    SuspendRenderPass();
    BeforeBuild();
    functions_.vkCmdBuildAccelerationStructuresKHR(frame_, static_cast<uint32>(builds.Size()),
                                                   rayBuildInfos_.Data(), rayRangeTable_.Data());
    AfterBuild();
    for (usize index = 0; index < builds.Size(); ++index) {
        preparedBuilds_[index].destination->buildSignature =
            BottomLevelSignature(builds[index].geometry, builds[index].flags);
    }

    return Result<void>::Success();
}

Result<void> VulkanDevice::BuildTopLevel(const TopLevelBuild& build) noexcept {
    platform::LockGuard lock(gate_);
    if (!rayQuery_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateTopLevelBuild(build); !valid) {
        return FailCode("BuildTopLevel", valid.Error(), "top level build breaks the build rules");
    }

    const BufferRecord* instances = buffers_.Find(build.instances.slot);
    const BufferRecord* scratch = buffers_.Find(build.scratch.slot);
    if (instances == nullptr || scratch == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    auto destination = FindBuildDestination(build.destination, AccelerationStructureLevel::Top);
    if (!destination) {
        return Result<void>::Failure(destination.Error());
    }

    if (!ValidateRayInstanceBuffer(build, instances->desc)) {
        return FailCode("BuildTopLevel", ErrorCode::InvalidArgument,
                        "top level instances are outside their buffer or without ShaderRead");
    }

    const VkAccelerationStructureGeometryKHR geometry =
        InstanceGeometry(BufferAddress(instances->buffer) + build.instanceOffset);
    VkAccelerationStructureBuildGeometryInfoKHR info =
        BuildInfoOf(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, build.flags, &geometry, 1);
    const AccelerationStructureSizes sizes = QuerySizes(info, &build.instanceCount);
    if (sizes.storageBytes > destination.Value()->range ||
        !ValidateBuildScratch(scratch->desc, build.scratchOffset, sizes.buildScratchBytes)) {
        return FailCode("BuildTopLevel", ErrorCode::InvalidArgument,
                        "top level storage or scratch is smaller than the build needs");
    }

    info.dstAccelerationStructure = destination.Value()->structure;
    info.scratchData.deviceAddress = BufferAddress(scratch->buffer) + build.scratchOffset;
    VkAccelerationStructureBuildRangeInfoKHR range = {};
    range.primitiveCount = build.instanceCount;
    const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
    SuspendRenderPass();
    BeforeBuild();
    functions_.vkCmdBuildAccelerationStructuresKHR(frame_, 1, &info, &ranges);
    AfterBuild();
    return Result<void>::Success();
}

} // namespace rocks::graphics::vulkan
