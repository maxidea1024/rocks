#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderMeshDistanceField.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 메시 거리장 표본의 CPU 짝이다(Docs/Design/Renderer 37.5b절 3.4 —
// DistanceField/DistanceFieldSceneCommon.rsh와 같은 식을 double로 계산한다). 시험과 추적 참조가
// 쓴다. GPU 샘플러는 보간 계수를 8비트로 줄이므로 칸 하나 안에서 (부호화 폭 × 2) / 256 안팎까지
// 다를 수 있다.
//
// 사용 예:
//   const MeshDistanceFieldMipBytes mips[] = {{fineMip, fineBytes}, {coarseMip, coarseBytes}};
//   const double cm = DistanceToObjectSurface(row, mips, 2, worldPosition, 1000.0);
namespace rocks::render {

// mip 기술과 그 byte(칸 값 표와 brick)다. byte는 ValidateMeshDistanceFieldBytes를 통과한 것이다.
struct MeshDistanceFieldMipBytes {
    RenderMeshDistanceFieldMip mip;
    Span<const uint8> bytes;
};

// mip 하나의 상자 공간 거리다. 안쪽이 음수이고 부호화 폭으로 잘린다. 위치는 상자 안이어야 한다.
ROCKS_RENDERER_API double SampleMeshDistanceField(const MeshDistanceFieldMipBytes& mip,
                                                  const Vec3d& volumePosition) noexcept;

// 올라온 mip 가운데 알맞은 것의 상자 공간 거리다. mips는 0이 가장 곱고, residentMips(1 이상)는 거친
// 것부터 센 수다.
ROCKS_RENDERER_API double DistanceToMeshSurface(Span<const MeshDistanceFieldMipBytes> mips,
                                                uint32 residentMips,
                                                const Vec3d& volumePosition) noexcept;

// 반 voxel 차분의 기울기다(상자 공간, 정규화하지 않는다).
ROCKS_RENDERER_API Vec3d MeshDistanceFieldGradient(const MeshDistanceFieldMipBytes& mip,
                                                   const Vec3d& volumePosition) noexcept;

// world 위치에서 객체 표면까지의 거리(cm)다. objectRow는 DistanceFieldScene::Rows의 객체 하나
// (DistanceFieldObjectFloat4Count칸)다. 상자까지가 maxDistance 이상이거나 residentMips가 0이면
// maxDistance다.
ROCKS_RENDERER_API double DistanceToObjectSurface(Span<const shader::ShaderFloat4> objectRow,
                                                  Span<const MeshDistanceFieldMipBytes> mips,
                                                  uint32 residentMips, const Vec3d& worldPosition,
                                                  double maxDistance) noexcept;

// 객체 행의 변환으로 world 위치를 상자 공간으로 옮긴다.
ROCKS_RENDERER_API Vec3d DistanceFieldVolumePosition(Span<const shader::ShaderFloat4> objectRow,
                                                     const Vec3d& worldPosition) noexcept;

} // namespace rocks::render
