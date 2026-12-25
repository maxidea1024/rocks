#include <Renderer/MeshDistanceFieldData.h>

#include <Base/Endian.h>
#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

bool IsFieldMipValid(const RenderMeshDistanceFieldMip& mip) noexcept {
    const auto inRange = [](uint32 count) noexcept {
        return count >= 1 && count <= RenderMeshDistanceFieldMaxBricks;
    };
    return inRange(mip.brickCountX) && inRange(mip.brickCountY) && inRange(mip.brickCountZ) &&
           mip.brickCount <= mip.CellCount() && mip.volumeToBrickScale.IsFinite() &&
           mip.volumeToBrickAdd.IsFinite() && math::IsFinite(mip.maxDistance) &&
           mip.maxDistance > 0.0f;
}

} // namespace

Result<void> ValidateMeshDistanceFieldBytes(const RenderMeshDistanceFieldMip& mip,
                                            Span<const uint8> data) noexcept {
    if (data.Size() != mip.ByteCount()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint64 cells = mip.CellCount();
    uint32 next = 0;
    for (uint64 cell = 0; cell < cells; ++cell) {
        const uint32 brick = LoadLittleEndian<uint32>(data.Data() + cell * sizeof(uint32));
        if (brick == RenderMeshDistanceFieldEmptyBrick) {
            continue;
        }

        if (brick != next || next >= mip.brickCount) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        ++next;
    }

    return next == mip.brickCount ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::CorruptData);
}

Result<void> ValidateRenderMeshDistanceField(const RenderMeshDistanceFieldDesc& desc) noexcept {
    const bool boxValid = desc.center.IsFinite() && desc.extent.IsFinite() && desc.extent.x > 0.0 &&
                          desc.extent.y > 0.0 && desc.extent.z > 0.0;
    if (!boxValid || desc.mips.IsEmpty() || desc.mips.Size() > RenderMeshDistanceFieldMips ||
        (desc.mips.Size() > 1 && desc.source == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RenderMeshDistanceFieldMip& mip : desc.mips) {
        if (!IsFieldMipValid(mip)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const RenderMeshDistanceFieldMip& coarsest = desc.mips[desc.mips.Size() - 1];
    if (desc.coarsestData.Size() != coarsest.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ValidateMeshDistanceFieldBytes(coarsest, desc.coarsestData);
}

} // namespace rocks::render
