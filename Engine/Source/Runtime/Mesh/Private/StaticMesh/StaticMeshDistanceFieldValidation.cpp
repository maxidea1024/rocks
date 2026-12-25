#include <Base/Endian.h>
#include <Mesh/StaticMesh/StaticMeshDistanceFieldValidation.h>

#include "../Common/MeshRenderLodChecks.h"

// 쿠킹 거리장의 로드 검증이다(Docs/Design/Renderer 37.5a절).
namespace rocks {
namespace {

Result<void> CorruptDistanceField(MeshDiagnostic* failure, uint32 mip, uint64 count = 0) noexcept {
    return mesh_render_checks::Corrupt(failure, MeshIssue::RenderDistanceField, mip, count);
}

// mip 0의 칸 수에서 mip k의 칸 수다(2^k로 나눠 올린다).
constexpr uint32 DistanceFieldMipCells(uint32 cells, uint32 mip) noexcept {
    return (cells + (1u << mip) - 1) >> mip;
}

} // namespace

Result<void> ValidateStaticMeshDistanceField(const StaticMeshDistanceField& field,
                                             MeshDiagnostic* failure) noexcept {
    if (field.mips.IsEmpty()) {
        return Result<void>::Success();
    }

    const Vec3d size = field.bounds.Size();
    if (field.mips.Size() != MeshDistanceFieldMips || !field.bounds.IsValid() || !size.IsFinite() ||
        !(size.x > 0.0 && size.y > 0.0 && size.z > 0.0)) {
        return CorruptDistanceField(failure, MeshNoIndex);
    }

    const StaticMeshDistanceFieldMip& finest = field.mips[0];
    const uint32 cells[] = {finest.brickCountX, finest.brickCountY, finest.brickCountZ};
    for (const uint32 count : cells) {
        if (count == 0 || count > MeshDistanceFieldMaxBricks) {
            return CorruptDistanceField(failure, 0);
        }
    }

    for (uint32 index = 0; index < MeshDistanceFieldMips; ++index) {
        const StaticMeshDistanceFieldMip& mip = field.mips[index];
        if (mip.brickCountX != DistanceFieldMipCells(cells[0], index) ||
            mip.brickCountY != DistanceFieldMipCells(cells[1], index) ||
            mip.brickCountZ != DistanceFieldMipCells(cells[2], index) ||
            mip.brickCount > mip.CellCount() || mip.data.IsEmpty() ||
            mip.data.rawBytes != MeshDistanceFieldMipBytes(mip.CellCount(), mip.brickCount)) {
            return CorruptDistanceField(failure, index);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateMeshDistanceFieldMipData(const StaticMeshDistanceFieldMip& mip,
                                              uint32 mipIndex, Span<const uint8> data,
                                              MeshDiagnostic* failure) noexcept {
    const uint64 cells = mip.CellCount();
    if (data.Size() != MeshDistanceFieldMipBytes(cells, mip.brickCount)) {
        return CorruptDistanceField(failure, mipIndex);
    }

    uint32 next = 0;
    for (uint64 cell = 0; cell < cells; ++cell) {
        const uint32 brick = LoadLittleEndian<uint32>(data.Data() + cell * sizeof(uint32));
        if (brick == MeshDistanceFieldEmptyBrick) {
            continue;
        }

        if (brick != next || next >= mip.brickCount) {
            return CorruptDistanceField(failure, mipIndex, cell);
        }

        ++next;
    }

    return next == mip.brickCount ? Result<void>::Success()
                                  : CorruptDistanceField(failure, mipIndex, cells);
}

} // namespace rocks
