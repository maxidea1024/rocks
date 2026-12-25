#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>

// 거리장 배치 식이다(Docs/Design/Renderer 37.5a절, UE BuildSignedDistanceField —
// MeshDistanceFieldUtilities.cpp).
namespace rocks {

MeshDistanceFieldMipLayout MeshDistanceFieldMipLayoutOf(const Box<double>& bounds,
                                                        uint32 brickCountX, uint32 brickCountY,
                                                        uint32 brickCountZ) noexcept {
    const Vec3d voxels(static_cast<double>(brickCountX) * MeshDistanceFieldUniqueBrickSize,
                       static_cast<double>(brickCountY) * MeshDistanceFieldUniqueBrickSize,
                       static_cast<double>(brickCountZ) * MeshDistanceFieldUniqueBrickSize);
    const Vec3d inner = voxels - Vec3d::Splat(2.0 * MeshDistanceFieldBorderVoxels);
    const Vec3d extent = bounds.HalfExtents();

    MeshDistanceFieldMipLayout out;
    out.volume = bounds.ExpandedBy(bounds.Size() / inner);
    out.voxelSize = out.volume.Size() / voxels;
    out.meshToVolumeScale = 1.0 / extent.MaxComponent();
    out.maxDistance = out.voxelSize.Length() * out.meshToVolumeScale * MeshDistanceFieldBandVoxels;

    // [−상자 반 크기, +상자 반 크기]가 여백을 뺀 UV 구간이 된다.
    const Vec3d volumeExtent = extent * out.meshToVolumeScale;
    const Vec3d uvMin = Vec3d::Splat(MeshDistanceFieldBorderVoxels) / voxels;
    out.volumeToUvScale = inner / voxels / (volumeExtent * 2.0);
    out.volumeToUvAdd = volumeExtent * out.volumeToUvScale + uvMin;
    return out;
}

} // namespace rocks
