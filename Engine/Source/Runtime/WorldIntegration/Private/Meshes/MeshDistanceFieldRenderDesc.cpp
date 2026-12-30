#include <WorldIntegration/Meshes/MeshDistanceFieldRenderDesc.h>

#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Platform/Memory.h>

namespace rocks {

static_assert(MeshDistanceFieldMips == render::RenderMeshDistanceFieldMips &&
                  MeshDistanceFieldBrickSize == render::RenderMeshDistanceFieldBrickSize &&
                  MeshDistanceFieldUniqueBrickSize ==
                      render::RenderMeshDistanceFieldUniqueBrickSize &&
                  MeshDistanceFieldBrickBytes == render::RenderMeshDistanceFieldBrickBytes &&
                  MeshDistanceFieldEmptyBrick == render::RenderMeshDistanceFieldEmptyBrick &&
                  MeshDistanceFieldMaxBricks == render::RenderMeshDistanceFieldMaxBricks,
              "the renderer must read the cooked distance field layout");

Result<void>
MakeMeshDistanceFieldRenderDesc(const StaticMeshDistanceField& field, Span<const uint8> coarsest,
                                MeshDistanceFieldRenderStorage& out,
                                Array<StreamedBulkRenderStreamSource::Part>& parts) noexcept {
    if (!field.IsPresent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (field.mips.Size() > MeshDistanceFieldMips) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.mips.Clear();
    out.coarsest.Clear();
    parts.Clear();
    if (auto reserved = out.mips.TryReserve(field.mips.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = parts.TryReserve(field.mips.Size()); !reserved) {
        return reserved;
    }

    for (const StaticMeshDistanceFieldMip& source : field.mips) {
        render::RenderMeshDistanceFieldMip mip;
        mip.brickCountX = source.brickCountX;
        mip.brickCountY = source.brickCountY;
        mip.brickCountZ = source.brickCountZ;
        mip.brickCount = source.brickCount;
        if (source.CellCount() == 0 || mip.ByteCount() != source.data.rawBytes) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const MeshDistanceFieldMipLayout layout =
            MeshDistanceFieldMipLayoutOf(field.bounds, source);
        const Vec3d cells(static_cast<double>(source.brickCountX),
                          static_cast<double>(source.brickCountY),
                          static_cast<double>(source.brickCountZ));
        mip.volumeToBrickScale = Vec3(layout.volumeToUvScale * cells);
        mip.volumeToBrickAdd = Vec3(layout.volumeToUvAdd * cells);
        mip.maxDistance = static_cast<float>(layout.maxDistance);
        (void)out.mips.TryPushBack(mip);
        (void)parts.TryPushBack(
            StreamedBulkRenderStreamSource::Part{source.data, source.data.rawBytes});
    }

    // 마지막 mip은 스트리밍하지 않는다.
    (void)parts.TryPopBack();
    if (coarsest.Size() != out.mips.Last().ByteCount()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto sized = out.coarsest.TryResize(coarsest.Size()); !sized) {
        return sized;
    }

    platform::MemoryCopy(out.coarsest.Data(), coarsest.Data(), coarsest.Size());
    out.desc = render::RenderMeshDistanceFieldDesc{};
    out.desc.center = field.bounds.Center();
    out.desc.extent = field.bounds.HalfExtents();
    out.desc.mostlyTwoSided = field.mostlyTwoSided;
    out.desc.mips = out.mips.View();
    out.desc.coarsestData = out.coarsest.View();
    return Result<void>::Success();
}

void KeepCoarsestDistanceFieldMip(MeshDistanceFieldRenderStorage& storage) noexcept {
    const usize count = storage.mips.Size();
    storage.desc.mips =
        Span<const render::RenderMeshDistanceFieldMip>(storage.mips.Data() + (count - 1), 1);
    storage.desc.source = nullptr;
}

} // namespace rocks
