#include <Base/Endian.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/MeshDistanceFieldSampling.h>
#include <Shared/DistanceFieldSceneLayout.h>

namespace rocks::render {

namespace {

// 거친 mip의 거리가 이 비율보다 표면에 가까우면 더 고운 mip을 읽는다(셰이더와 같은 값).
constexpr double FinerDistanceFieldMipBand = 0.25;

Vec3d DistanceFieldRowVector(const shader::ShaderFloat4& row) noexcept {
    return Vec3d(row.x, row.y, row.z);
}

// 축 하나의 칸 번호와 brick 안 위치(voxel)다.
struct DistanceFieldAxisPosition {
    uint32 cell = 0;
    uint32 voxel = 0;
    double fraction = 0.0;
};

DistanceFieldAxisPosition LocateDistanceFieldAxis(double cellPosition, uint32 cells) noexcept {
    DistanceFieldAxisPosition out;
    out.cell =
        static_cast<uint32>(math::Clamp(cellPosition, 0.0, static_cast<double>(cells) - 1.0));
    const double local = math::Clamp(cellPosition - static_cast<double>(out.cell), 0.0, 1.0) *
                         RenderMeshDistanceFieldUniqueBrickSize;
    out.voxel = math::Min(static_cast<uint32>(local), RenderMeshDistanceFieldUniqueBrickSize - 1);
    out.fraction = local - static_cast<double>(out.voxel);
    return out;
}

} // namespace

double SampleMeshDistanceField(const MeshDistanceFieldMipBytes& mip,
                               const Vec3d& volumePosition) noexcept {
    const RenderMeshDistanceFieldMip& layout = mip.mip;
    const Vec3d scale(layout.volumeToBrickScale.x, layout.volumeToBrickScale.y,
                      layout.volumeToBrickScale.z);
    const Vec3d add(layout.volumeToBrickAdd.x, layout.volumeToBrickAdd.y,
                    layout.volumeToBrickAdd.z);
    const Vec3d position = volumePosition * scale + add;
    const DistanceFieldAxisPosition x = LocateDistanceFieldAxis(position.x, layout.brickCountX);
    const DistanceFieldAxisPosition y = LocateDistanceFieldAxis(position.y, layout.brickCountY);
    const DistanceFieldAxisPosition z = LocateDistanceFieldAxis(position.z, layout.brickCountZ);
    const uint64 cell =
        (static_cast<uint64>(z.cell) * layout.brickCountY + y.cell) * layout.brickCountX + x.cell;
    const uint32 brick = LoadLittleEndian<uint32>(mip.bytes.Data() + cell * sizeof(uint32));
    const double width = layout.maxDistance;
    if (brick == RenderMeshDistanceFieldEmptyBrick) {
        return width;
    }

    const uint8* voxels = mip.bytes.Data() + layout.CellCount() * sizeof(uint32) +
                          static_cast<uint64>(brick) * RenderMeshDistanceFieldBrickBytes;
    double encoded = 0.0;
    for (uint32 corner = 0; corner < 8; ++corner) {
        const uint32 dx = corner & 1u;
        const uint32 dy = (corner >> 1u) & 1u;
        const uint32 dz = corner >> 2u;
        const uint32 index = ((z.voxel + dz) * RenderMeshDistanceFieldBrickSize + y.voxel + dy) *
                                 RenderMeshDistanceFieldBrickSize +
                             x.voxel + dx;
        const double weight = (dx != 0 ? x.fraction : 1.0 - x.fraction) *
                              (dy != 0 ? y.fraction : 1.0 - y.fraction) *
                              (dz != 0 ? z.fraction : 1.0 - z.fraction);
        encoded += weight * static_cast<double>(voxels[index]) / 255.0;
    }

    return (encoded * 2.0 - 1.0) * width;
}

double DistanceToMeshSurface(Span<const MeshDistanceFieldMipBytes> mips, uint32 residentMips,
                             const Vec3d& volumePosition) noexcept {
    const uint32 count = static_cast<uint32>(mips.Size());
    double value = SampleMeshDistanceField(mips[count - 1], volumePosition);
    for (uint32 index = 1; index < math::Min(residentMips, count); ++index) {
        const double width = mips[count - index].mip.maxDistance;
        if (math::Abs(value) > FinerDistanceFieldMipBand * width) {
            break;
        }

        value = SampleMeshDistanceField(mips[count - 1 - index], volumePosition);
    }

    return value;
}

Vec3d MeshDistanceFieldGradient(const MeshDistanceFieldMipBytes& mip,
                                const Vec3d& volumePosition) noexcept {
    constexpr double HalfVoxel = 0.5 / RenderMeshDistanceFieldUniqueBrickSize;
    const Vec3d x(HalfVoxel / mip.mip.volumeToBrickScale.x, 0.0, 0.0);
    const Vec3d y(0.0, HalfVoxel / mip.mip.volumeToBrickScale.y, 0.0);
    const Vec3d z(0.0, 0.0, HalfVoxel / mip.mip.volumeToBrickScale.z);
    return Vec3d(SampleMeshDistanceField(mip, volumePosition + x) -
                     SampleMeshDistanceField(mip, volumePosition - x),
                 SampleMeshDistanceField(mip, volumePosition + y) -
                     SampleMeshDistanceField(mip, volumePosition - y),
                 SampleMeshDistanceField(mip, volumePosition + z) -
                     SampleMeshDistanceField(mip, volumePosition - z));
}

Vec3d DistanceFieldVolumePosition(Span<const shader::ShaderFloat4> objectRow,
                                  const Vec3d& worldPosition) noexcept {
    const Vec3d position =
        worldPosition - DistanceFieldRowVector(objectRow[DistanceFieldObjectCenterHigh]);
    double out[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const shader::ShaderFloat4& column = objectRow[DistanceFieldObjectWorldToVolume + axis];
        out[axis] = Dot(DistanceFieldRowVector(column), position) + column.w;
    }

    return Vec3d(out[0], out[1], out[2]);
}

double DistanceToObjectSurface(Span<const shader::ShaderFloat4> objectRow,
                               Span<const MeshDistanceFieldMipBytes> mips, uint32 residentMips,
                               const Vec3d& worldPosition, double maxDistance) noexcept {
    const Vec3d position = DistanceFieldVolumePosition(objectRow, worldPosition);
    const Vec3d extent = DistanceFieldRowVector(objectRow[DistanceFieldObjectVolumeExtent]);
    const shader::ShaderFloat4& scale = objectRow[DistanceFieldObjectVolumeScale];
    const Vec3d clamped(math::Clamp(position.x, -extent.x, extent.x),
                        math::Clamp(position.y, -extent.y, extent.y),
                        math::Clamp(position.z, -extent.z, extent.z));
    const Vec3d toBox((math::Abs(position.x) - extent.x) * scale.x,
                      (math::Abs(position.y) - extent.y) * scale.y,
                      (math::Abs(position.z) - extent.z) * scale.z);
    const Vec3d outward(math::Max(toBox.x, 0.0), math::Max(toBox.y, 0.0), math::Max(toBox.z, 0.0));
    const double inside = math::Min(math::Max(toBox.x, math::Max(toBox.y, toBox.z)), 0.0);
    const double boxDistance = outward.Length() + inside;
    if (boxDistance >= maxDistance || residentMips == 0 || mips.IsEmpty()) {
        return maxDistance;
    }

    const double surface = DistanceToMeshSurface(mips, residentMips, clamped) * scale.w;
    return math::Max(surface + math::Max(boxDistance, 0.0), boxDistance);
}

} // namespace rocks::render
