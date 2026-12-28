#include "D3D12DeviceImpl.h"

// 광선 추적 가속 구조의 크기 질의와 빌드 명령이다(Docs/Design/RayScene 2.5절, UE
// D3D12RayTracing.cpp). 저장소는 만들 때의 RAYTRACING_ACCELERATION_STRUCTURE 상태로 살고, 빌드
// 사이의 순서는 UAV barrier로만 세운다.
namespace rocks::graphics::d3d12 {

namespace {

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS
BuildFlagsOf(AccelerationStructureBuildFlags flags) noexcept {
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS result =
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
    if (HasBuildFlag(flags, AccelerationStructureBuildFlags::PreferFastTrace)) {
        result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    }

    if (HasBuildFlag(flags, AccelerationStructureBuildFlags::PreferFastBuild)) {
        result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    }

    if (HasBuildFlag(flags, AccelerationStructureBuildFlags::AllowUpdate)) {
        result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
    }

    return result;
}

constexpr uint64 AlignStorage(uint64 bytes) noexcept {
    return (bytes + AccelerationStructureAlignment - 1) & ~(AccelerationStructureAlignment - 1);
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS
TopInputs(uint32 instanceCount, AccelerationStructureBuildFlags flags) noexcept {
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = BuildFlagsOf(flags);
    inputs.NumDescs = instanceCount;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    return inputs;
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS
BottomInputs(Span<const D3D12_RAYTRACING_GEOMETRY_DESC> geometry,
             AccelerationStructureBuildFlags flags) noexcept {
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = BuildFlagsOf(flags);
    inputs.NumDescs = static_cast<UINT>(geometry.Size());
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = geometry.Data();
    return inputs;
}

} // namespace

D3D12_RAYTRACING_GEOMETRY_DESC
D3D12Device::RayGeometryOf(const RayTriangleGeometry& geometry, D3D12_GPU_VIRTUAL_ADDRESS vertices,
                           D3D12_GPU_VIRTUAL_ADDRESS indices) noexcept {
    D3D12_RAYTRACING_GEOMETRY_DESC desc = {};
    desc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    desc.Flags = geometry.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE
                                 : D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;
    D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& triangles = desc.Triangles;
    triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    triangles.VertexCount = geometry.vertexCount;
    triangles.VertexBuffer.StartAddress = vertices;
    triangles.VertexBuffer.StrideInBytes = geometry.vertexStride;
    if (geometry.indices.IsNull()) {
        // index가 없으면 정점 수가 삼각형 수를 정한다.
        triangles.VertexCount = geometry.triangleCount * 3;
        triangles.IndexFormat = DXGI_FORMAT_UNKNOWN;
    } else {
        triangles.IndexFormat = geometry.indexFormat == IndexFormat::UInt16 ? DXGI_FORMAT_R16_UINT
                                                                            : DXGI_FORMAT_R32_UINT;
        triangles.IndexCount = geometry.triangleCount * 3;
        triangles.IndexBuffer = indices;
    }

    return desc;
}

Result<AccelerationStructureSizes> D3D12Device::QuerySizes(
    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs) noexcept {
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
    device5_->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    if (info.ResultDataMaxSizeInBytes == 0) {
        return FailWith<AccelerationStructureSizes>(
            "GetRaytracingAccelerationStructurePrebuildInfo rejected the build inputs");
    }

    AccelerationStructureSizes sizes;
    sizes.storageBytes = AlignStorage(info.ResultDataMaxSizeInBytes);
    sizes.buildScratchBytes = AlignStorage(info.ScratchDataSizeInBytes);
    const bool updates =
        (inputs.Flags & D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE) != 0;
    sizes.updateScratchBytes = updates ? AlignStorage(info.UpdateScratchDataSizeInBytes) : 0;
    return Result<AccelerationStructureSizes>::Success(sizes);
}

Result<AccelerationStructureSizes>
D3D12Device::QueryBottomLevelSizes(Span<const RayTriangleGeometry> geometry,
                                   AccelerationStructureBuildFlags flags) noexcept {
    using Sizes = Result<AccelerationStructureSizes>;
    platform::LockGuard lock(gate_);
    if (!caps_.features.rayQuery) {
        return Sizes::Failure(ErrorCode::Unsupported);
    }

    if (geometry.IsEmpty() || !ValidateAccelerationStructureFlags(flags)) {
        return Sizes::Failure(ErrorCode::InvalidArgument);
    }

    geometryDescs_.Clear();
    for (const RayTriangleGeometry& item : geometry) {
        if (auto valid = ValidateRayTriangleGeometry(item); !valid) {
            return Sizes::Failure(valid.Error());
        }

        if (auto pushed = geometryDescs_.TryPushBack(RayGeometryOf(item, 0, 0)); !pushed) {
            return Sizes::Failure(pushed.Error());
        }
    }

    return QuerySizes(BottomInputs(geometryDescs_.View(), flags));
}

Result<AccelerationStructureSizes>
D3D12Device::QueryTopLevelSizes(uint32 instanceCount,
                                AccelerationStructureBuildFlags flags) noexcept {
    using Sizes = Result<AccelerationStructureSizes>;
    platform::LockGuard lock(gate_);
    if (!caps_.features.rayQuery) {
        return Sizes::Failure(ErrorCode::Unsupported);
    }

    if (instanceCount > MaxRayInstanceValue || !ValidateAccelerationStructureFlags(flags)) {
        return Sizes::Failure(ErrorCode::InvalidArgument);
    }

    return QuerySizes(TopInputs(instanceCount, flags));
}

Result<uint64> D3D12Device::GetAccelerationStructureAddress(BufferViewHandle view) noexcept {
    platform::LockGuard lock(gate_);
    if (!caps_.features.rayQuery) {
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    auto found = FindBuildDestination(view, AccelerationStructureLevel::Bottom);
    return found ? Result<uint64>::Success(found.Value()->address)
                 : Result<uint64>::Failure(found.Error());
}

Result<BufferViewRecord*>
D3D12Device::FindBuildDestination(BufferViewHandle view,
                                  AccelerationStructureLevel level) noexcept {
    BufferViewRecord* record = bufferViews_.Find(view.slot);
    if (record == nullptr) {
        return Result<BufferViewRecord*>::Failure(ErrorCode::StaleHandle);
    }

    return record->kind == BufferViewKind::AccelerationStructure && record->level == level
               ? Result<BufferViewRecord*>::Success(record)
               : Result<BufferViewRecord*>::Failure(ErrorCode::InvalidArgument);
}

Result<ComRef<ID3D12GraphicsCommandList4>> D3D12Device::BuildList() noexcept {
    ComRef<ID3D12GraphicsCommandList4> list;
    const HRESULT queried = list_->QueryInterface(IID_PPV_ARGS(list.Out()));
    if (FAILED(queried)) {
        return FailWith<ComRef<ID3D12GraphicsCommandList4>>("ID3D12GraphicsCommandList4", queried);
    }

    return Result<ComRef<ID3D12GraphicsCommandList4>>::Success(Move(list));
}

void D3D12Device::SyncAccelerationStructuresForTrace() noexcept {
    if (buildsUnsynced_) {
        AwaitAccelerationStructures();
    }

    tracesUnsynced_ = true;
}

void D3D12Device::SyncAccelerationStructuresForBuild() noexcept {
    if (buildsUnsynced_ || tracesUnsynced_) {
        AwaitAccelerationStructures();
    }
}

void D3D12Device::AwaitAccelerationStructures() noexcept {
    // TLAS는 여러 저장소의 BLAS를 읽으므로 자원을 가리지 않고 기다린다.
    const D3D12_RESOURCE_BARRIER barrier = UavBarrier(nullptr);
    list_->ResourceBarrier(1, &barrier);
    buildsUnsynced_ = false;
    tracesUnsynced_ = false;
}

Result<D3D12Device::PreparedBottomLevel>
D3D12Device::PrepareBottomLevel(const BottomLevelBuild& build) noexcept {
    using Prepared = Result<PreparedBottomLevel>;
    if (auto valid = ValidateBottomLevelBuild(build); !valid) {
        return FailCode<PreparedBottomLevel>(valid.Error(),
                                             "bottom level build breaks the build rules");
    }

    PreparedBottomLevel prepared;
    prepared.firstGeometry = geometryDescs_.Size();
    for (const RayTriangleGeometry& item : build.geometry) {
        const BufferRecord* vertices = buffers_.Find(item.vertices.slot);
        const BufferRecord* indices = buffers_.Find(item.indices.slot);
        if (vertices == nullptr || (indices == nullptr && !item.indices.IsNull())) {
            return Prepared::Failure(ErrorCode::StaleHandle);
        }

        const BufferDesc indexDesc = indices != nullptr ? indices->desc : BufferDesc{};
        if (auto valid = ValidateRayTriangleBuffers(item, vertices->desc, indexDesc); !valid) {
            return FailCode<PreparedBottomLevel>(
                valid.Error(), "ray geometry reads outside its buffers or without ShaderRead");
        }

        const D3D12_RAYTRACING_GEOMETRY_DESC desc =
            RayGeometryOf(item, vertices->address + item.vertexOffset,
                          indices != nullptr ? indices->address + item.indexOffset : 0);
        if (auto pushed = geometryDescs_.TryPushBack(desc); !pushed) {
            return Prepared::Failure(pushed.Error());
        }
    }

    auto destination = FindBuildDestination(build.destination, AccelerationStructureLevel::Bottom);
    if (!destination) {
        return Prepared::Failure(destination.Error());
    }

    prepared.destination = destination.Value();
    prepared.scratch = buffers_.Find(build.scratch.slot);
    if (prepared.scratch == nullptr) {
        return Prepared::Failure(ErrorCode::StaleHandle);
    }

    const Span<const D3D12_RAYTRACING_GEOMETRY_DESC> geometry(
        geometryDescs_.Data() + prepared.firstGeometry, build.geometry.Size());
    auto sizes = QuerySizes(BottomInputs(geometry, build.flags));
    if (!sizes) {
        return Prepared::Failure(sizes.Error());
    }

    prepared.scratchBytes =
        build.update ? sizes.Value().updateScratchBytes : sizes.Value().buildScratchBytes;
    if (sizes.Value().storageBytes > prepared.destination->bytes ||
        !ValidateBuildScratch(prepared.scratch->desc, build.scratchOffset, prepared.scratchBytes)) {
        return FailCode<PreparedBottomLevel>(
            ErrorCode::InvalidArgument,
            "bottom level storage or scratch is smaller than the build needs");
    }

    if (build.update &&
        prepared.destination->buildSignature != BottomLevelSignature(build.geometry, build.flags)) {
        return FailCode<PreparedBottomLevel>(
            ErrorCode::InvalidArgument,
            "bottom level update differs from the build it refines, or nothing was built");
    }

    return Prepared::Success(prepared);
}

Result<void> D3D12Device::BuildBottomLevels(Span<const BottomLevelBuild> builds) noexcept {
    platform::LockGuard lock(gate_);
    if (!caps_.features.rayQuery) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    geometryDescs_.Clear();
    preparedBuilds_.Clear();
    buildRanges_.Clear();
    for (const BottomLevelBuild& build : builds) {
        auto prepared = PrepareBottomLevel(build);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        const PreparedBottomLevel& item = prepared.Value();
        const BuildMemoryRange storage{item.destination->storage, item.destination->offset,
                                       item.destination->bytes};
        const BuildMemoryRange scratch{build.scratch, build.scratchOffset, item.scratchBytes};
        if (!preparedBuilds_.TryPushBack(item) || !buildRanges_.TryPushBack(storage) ||
            !buildRanges_.TryPushBack(scratch)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto disjoint = CheckBuildRangesDisjoint(buildRanges_.View()); !disjoint) {
        return FailCode<void>(disjoint.Error(),
                              "bottom level builds of one command overlap in storage or scratch");
    }

    if (builds.IsEmpty()) {
        return Result<void>::Success();
    }

    auto list = BuildList();
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 갱신은 앞 빌드의 결과를 읽는다. 앞의 추적이 읽는 저장소를 덮을 수도 있다.
    SyncAccelerationStructuresForBuild();
    ID3D12Resource* scratch = nullptr;
    for (usize index = 0; index < builds.Size(); ++index) {
        for (const RayTriangleGeometry& item : builds[index].geometry) {
            RequireBufferState(buffers_.Find(item.vertices.slot)->resource.Get(),
                               D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            if (!item.indices.IsNull()) {
                RequireBufferState(buffers_.Find(item.indices.slot)->resource.Get(),
                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
        }

        // 같은 scratch 버퍼를 잇달아 쓰는 빌드는 구간이 겹치지 않으므로 barrier 하나면 된다.
        ID3D12Resource* used = preparedBuilds_[index].scratch->resource.Get();
        if (used != scratch) {
            RequireBufferState(used, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            scratch = used;
        }
    }

    for (usize index = 0; index < builds.Size(); ++index) {
        const BottomLevelBuild& build = builds[index];
        const PreparedBottomLevel& prepared = preparedBuilds_[index];
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
        desc.Inputs =
            BottomInputs(Span<const D3D12_RAYTRACING_GEOMETRY_DESC>(
                             geometryDescs_.Data() + prepared.firstGeometry, build.geometry.Size()),
                         build.flags);
        desc.DestAccelerationStructureData = prepared.destination->address;
        desc.ScratchAccelerationStructureData = prepared.scratch->address + build.scratchOffset;
        if (build.update) {
            desc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
            desc.SourceAccelerationStructureData = prepared.destination->address;
        }

        list.Value()->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
        prepared.destination->buildSignature = BottomLevelSignature(build.geometry, build.flags);
    }

    buildsUnsynced_ = true;
    return Result<void>::Success();
}

Result<void> D3D12Device::BuildTopLevel(const TopLevelBuild& build) noexcept {
    platform::LockGuard lock(gate_);
    if (!caps_.features.rayQuery) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateTopLevelBuild(build); !valid) {
        return FailCode<void>(valid.Error(), "top level build breaks the build rules");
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

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
    desc.Inputs = TopInputs(build.instanceCount, build.flags);
    desc.Inputs.InstanceDescs = instances->address + build.instanceOffset;
    auto sizes = QuerySizes(desc.Inputs);
    if (!sizes) {
        return Result<void>::Failure(sizes.Error());
    }

    if (!ValidateRayInstanceBuffer(build, instances->desc) ||
        sizes.Value().storageBytes > destination.Value()->bytes ||
        !ValidateBuildScratch(scratch->desc, build.scratchOffset,
                              sizes.Value().buildScratchBytes)) {
        return FailCode<void>(ErrorCode::InvalidArgument,
                              "top level instances, storage or scratch are out of range");
    }

    auto list = BuildList();
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 인스턴스가 가리키는 BLAS의 빌드를 기다린다.
    SyncAccelerationStructuresForBuild();
    RequireBufferState(instances->resource.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    RequireBufferState(scratch->resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    desc.DestAccelerationStructureData = destination.Value()->address;
    desc.ScratchAccelerationStructureData = scratch->address + build.scratchOffset;
    list.Value()->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
    buildsUnsynced_ = true;
    return Result<void>::Success();
}

} // namespace rocks::graphics::d3d12
