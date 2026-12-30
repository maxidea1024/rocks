#pragma once

#include <Base/Types.h>

// 정적 메시 삼각형 묶음의 배치 상수다(Docs/Design/Renderer 36.7.2절 VC8b, MeshAnimationAssets
// 5.5.2절 1). 쿠킹은 섹션의 삼각형을 공간으로 모아 다시 놓고, 섹션마다 앞에서부터
// MeshClusterTriangles개씩 묶어 묶음의 local 상자를 LOD 덩어리에 쓴다.
//
// 사용 예:
//   const uint32 clusters = MeshClusterCount(section.triangleCount);
namespace rocks {

// 묶음 하나의 삼각형 수다(섹션의 마지막 묶음만 적을 수 있다).
inline constexpr uint32 MeshClusterTriangles = 128;

// 덩어리 안 묶음 상자 하나의 byte 수다(최소·최대 — float 여섯).
inline constexpr uint64 MeshClusterBytes = 24;

// 삼각형 triangles개인 섹션의 묶음 수다.
constexpr uint32 MeshClusterCount(uint32 triangles) noexcept {
    return triangles / MeshClusterTriangles + (triangles % MeshClusterTriangles != 0 ? 1u : 0u);
}

} // namespace rocks
