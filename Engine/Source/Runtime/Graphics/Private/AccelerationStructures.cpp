#include <Core/Algorithms.h>
#include <Core/Hash/TypeHash.h>
#include <Graphics/AccelerationStructure.h>

// 가속 구조 빌드의 장치 무관 규칙이다(Docs/Design/RayScene 2.3절).
namespace rocks::graphics {

namespace {

constexpr uint32 RayPositionBytes = 12;
constexpr uint32 KnownBuildFlags =
    static_cast<uint32>(AccelerationStructureBuildFlags::PreferFastTrace |
                        AccelerationStructureBuildFlags::PreferFastBuild |
                        AccelerationStructureBuildFlags::AllowUpdate);

Result<void> InvalidBuild() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// [offset, offset + bytes)가 size 안인가다.
bool RangeFits(uint64 size, uint64 offset, uint64 bytes) noexcept {
    return offset <= size && bytes <= size - offset;
}

} // namespace

Result<void> ValidateAccelerationStructureFlags(AccelerationStructureBuildFlags flags) noexcept {
    const bool known = (static_cast<uint32>(flags) & ~KnownBuildFlags) == 0;
    const bool both = HasBuildFlag(flags, AccelerationStructureBuildFlags::PreferFastTrace) &&
                      HasBuildFlag(flags, AccelerationStructureBuildFlags::PreferFastBuild);
    return known && !both ? Result<void>::Success() : InvalidBuild();
}

Result<void> ValidateRayTriangleGeometry(const RayTriangleGeometry& geometry) noexcept {
    if (geometry.vertices.IsNull() || geometry.vertexOffset % 4 != 0 ||
        geometry.vertexStride % 4 != 0 || geometry.vertexStride < RayPositionBytes ||
        geometry.vertexCount == 0 || geometry.triangleCount == 0 ||
        geometry.triangleCount > MaxRayTriangleCount) {
        return InvalidBuild();
    }

    if (geometry.indices.IsNull()) {
        return uint64{geometry.triangleCount} * 3 <= geometry.vertexCount ? Result<void>::Success()
                                                                          : InvalidBuild();
    }

    return IsValidIndexFormat(geometry.indexFormat) &&
                   geometry.indexOffset % IndexFormatSize(geometry.indexFormat) == 0
               ? Result<void>::Success()
               : InvalidBuild();
}

Result<void> ValidateRayTriangleBuffers(const RayTriangleGeometry& geometry,
                                        const BufferDesc& vertices,
                                        const BufferDesc& indices) noexcept {
    // 마지막 정점은 위치만 있으면 된다(stride의 나머지는 읽지 않는다).
    const uint64 vertexBytes =
        uint64{geometry.vertexCount - 1} * geometry.vertexStride + RayPositionBytes;
    if (!HasAnyBufferUsage(vertices.usage, BufferUsage::ShaderRead) ||
        !RangeFits(vertices.size, geometry.vertexOffset, vertexBytes)) {
        return InvalidBuild();
    }

    if (geometry.indices.IsNull()) {
        return Result<void>::Success();
    }

    const uint64 indexBytes =
        uint64{geometry.triangleCount} * 3 * IndexFormatSize(geometry.indexFormat);
    return HasAnyBufferUsage(indices.usage, BufferUsage::ShaderRead) &&
                   RangeFits(indices.size, geometry.indexOffset, indexBytes)
               ? Result<void>::Success()
               : InvalidBuild();
}

Result<void> ValidateBottomLevelBuild(const BottomLevelBuild& build) noexcept {
    if (build.destination.IsNull() || build.scratch.IsNull() || build.geometry.IsEmpty() ||
        build.scratchOffset % AccelerationStructureAlignment != 0 ||
        (build.update &&
         !HasBuildFlag(build.flags, AccelerationStructureBuildFlags::AllowUpdate))) {
        return InvalidBuild();
    }

    uint64 triangles = 0;
    for (const RayTriangleGeometry& geometry : build.geometry) {
        if (auto valid = ValidateRayTriangleGeometry(geometry); !valid) {
            return valid;
        }

        triangles += geometry.triangleCount;
    }

    return triangles <= MaxRayTriangleCount ? ValidateAccelerationStructureFlags(build.flags)
                                            : InvalidBuild();
}

Result<void> ValidateTopLevelBuild(const TopLevelBuild& build) noexcept {
    if (build.destination.IsNull() || build.scratch.IsNull() || build.instances.IsNull() ||
        build.scratchOffset % AccelerationStructureAlignment != 0 ||
        build.instanceOffset % RayInstanceOffsetAlignment != 0 ||
        build.instanceCount > MaxRayInstanceValue ||
        HasBuildFlag(build.flags, AccelerationStructureBuildFlags::AllowUpdate)) {
        return InvalidBuild();
    }

    return ValidateAccelerationStructureFlags(build.flags);
}

Result<void> ValidateRayInstanceBuffer(const TopLevelBuild& build,
                                       const BufferDesc& instances) noexcept {
    return HasAnyBufferUsage(instances.usage, BufferUsage::ShaderRead) &&
                   RangeFits(instances.size, build.instanceOffset,
                             uint64{build.instanceCount} * sizeof(RayInstance))
               ? Result<void>::Success()
               : InvalidBuild();
}

Result<void> ValidateBuildScratch(const BufferDesc& scratch, uint64 offset,
                                  uint64 requiredBytes) noexcept {
    return HasAnyBufferUsage(scratch.usage, BufferUsage::ShaderWrite) &&
                   HasAnyBufferUsage(scratch.usage, BufferUsage::Raw | BufferUsage::Structured) &&
                   RangeFits(scratch.size, offset, requiredBytes)
               ? Result<void>::Success()
               : InvalidBuild();
}

Result<void> CheckBuildRangesDisjoint(Span<BuildMemoryRange> ranges) noexcept {
    algo::Sort(ranges, [](const BuildMemoryRange& left, const BuildMemoryRange& right) noexcept {
        const SlotHandle first = left.buffer.slot;
        const SlotHandle second = right.buffer.slot;
        return first.index != second.index             ? first.index < second.index
               : first.generation != second.generation ? first.generation < second.generation
                                                       : left.offset < right.offset;
    });
    for (usize index = 1; index < ranges.Size(); ++index) {
        const BuildMemoryRange& previous = ranges[index - 1];
        const BuildMemoryRange& next = ranges[index];
        if (previous.buffer == next.buffer && next.offset - previous.offset < previous.bytes) {
            return InvalidBuild();
        }
    }

    return Result<void>::Success();
}

uint64 BottomLevelSignature(Span<const RayTriangleGeometry> geometry,
                            AccelerationStructureBuildFlags flags) noexcept {
    uint64 signature = HashCombine(geometry.Size(), static_cast<uint64>(flags));
    for (const RayTriangleGeometry& item : geometry) {
        const bool indexed = !item.indices.IsNull();
        const uint64 shape = (indexed ? 1u : 0u) | (item.opaque ? 2u : 0u) |
                             (indexed && item.indexFormat == IndexFormat::UInt16 ? 4u : 0u);
        signature = HashCombine(signature, item.vertexCount);
        signature = HashCombine(signature, item.triangleCount);
        signature = HashCombine(signature, shape);
    }

    // 0은 빌드하지 않았다는 뜻이다.
    return signature != 0 ? signature : 1;
}

} // namespace rocks::graphics
