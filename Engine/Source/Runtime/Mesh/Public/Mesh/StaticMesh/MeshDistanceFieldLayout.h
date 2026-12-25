#pragma once

#include <Base/Types.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Mesh/StaticMesh/StaticMeshDistanceField.h>

// 거리장의 상수와 배치 식이다(Docs/Design/Renderer 37.5a절). 빌드와 렌더러가 함께 쓴다.
namespace rocks {

// brick 한 변의 voxel 수와, 그 가운데 이웃 brick과 겹치지 않는 수다(마지막 면은 이웃의 첫 면과 같은
// 값이라 brick 하나로 선형 보간한다 — UE BrickSize·UniqueDataBrickSize).
inline constexpr uint32 MeshDistanceFieldBrickSize = 8;
inline constexpr uint32 MeshDistanceFieldUniqueBrickSize = 7;
// brick 하나의 byte다(voxel마다 8 bit).
inline constexpr uint32 MeshDistanceFieldBrickBytes =
    MeshDistanceFieldBrickSize * MeshDistanceFieldBrickSize * MeshDistanceFieldBrickSize;
// 메시 상자 둘레의 여백 voxel 수다(기울기를 상자 끝에서도 잴 수 있다).
inline constexpr uint32 MeshDistanceFieldBorderVoxels = 1;
// 값이 담는 거리의 폭이다(한쪽 voxel 수).
inline constexpr uint32 MeshDistanceFieldBandVoxels = 4;
inline constexpr uint32 MeshDistanceFieldMips = 3;
// 표면에서 먼 칸의 brick 번호다.
inline constexpr uint32 MeshDistanceFieldEmptyBrick = NumericLimits<uint32>::Max();
// 축마다의 indirection 칸 수 상한이다(장면 표가 10 bit로 담는다).
inline constexpr uint32 MeshDistanceFieldMaxBricks = 1023;

// mip 하나의 배치다. 상자 공간은 메시 상자의 중심이 원점이고 가장 긴 반 크기가 1인 공간이다.
struct MeshDistanceFieldMipLayout {
    // 여백까지 넓힌 상자와 voxel 간격이다(메시 공간 cm). voxel (x, y, z)의 값은 volume.min +
    // (x, y, z) × voxelSize에서 잰다.
    Box<double> volume;
    Vec3d voxelSize;
    // 메시 공간 거리에 곱하면 상자 공간 거리가 된다.
    double meshToVolumeScale = 0.0;
    // 상자 공간의 부호화 폭이다: 거리 = byte / 255 × 2 × maxDistance − maxDistance.
    double maxDistance = 0.0;
    // 상자 공간 위치 → indirection 전체를 [0, 1]로 둔 UV다.
    Vec3d volumeToUvScale;
    Vec3d volumeToUvAdd;
};

// mip의 배치다. bounds는 StaticMeshDistanceField::bounds이고 칸 수는 모두 1 이상이어야 한다.
//
// 사용 예:
//   const MeshDistanceFieldMipLayout layout =
//       MeshDistanceFieldMipLayoutOf(field.bounds, field.mips[0]);
//   const double cm = DecodeMeshDistance(value, layout) / layout.meshToVolumeScale;
ROCKS_MESH_API MeshDistanceFieldMipLayout MeshDistanceFieldMipLayoutOf(const Box<double>& bounds,
                                                                       uint32 brickCountX,
                                                                       uint32 brickCountY,
                                                                       uint32 brickCountZ) noexcept;

inline MeshDistanceFieldMipLayout
MeshDistanceFieldMipLayoutOf(const Box<double>& bounds,
                             const StaticMeshDistanceFieldMip& mip) noexcept {
    return MeshDistanceFieldMipLayoutOf(bounds, mip.brickCountX, mip.brickCountY, mip.brickCountZ);
}

// 저장한 값의 상자 공간 거리다(안쪽이 음수).
constexpr double DecodeMeshDistance(uint8 value,
                                    const MeshDistanceFieldMipLayout& layout) noexcept {
    return static_cast<double>(value) / 255.0 * (2.0 * layout.maxDistance) - layout.maxDistance;
}

// mip 하나의 data byte 수다(indirection 표 + brick).
constexpr uint64 MeshDistanceFieldMipBytes(uint64 cells, uint64 bricks) noexcept {
    return cells * sizeof(uint32) + bricks * MeshDistanceFieldBrickBytes;
}

} // namespace rocks
