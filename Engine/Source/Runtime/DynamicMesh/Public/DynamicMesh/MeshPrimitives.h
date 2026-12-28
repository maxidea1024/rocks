#pragma once

#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

// BuildCubeMesh의 기본 크기다(cm — UE UDynamicMesh::ResetToCube).
inline constexpr double DefaultCubeMeshSize = 100.0;

// 편집 도구가 흔히 쓰는 층을 켠다: UV 층 하나, 법선, 머티리얼 번호, 묶음 층 하나(UE
// UDynamicMesh가 처음에 켜는 층). 이미 있는 층은 그대로다. 오류: allocator 오류. 그때까지 켠 층은
// 남는다.
ROCKS_DYNAMICMESH_API Result<void> EnableStandardLayers(DynamicMesh& mesh) noexcept;

// 메시를 원점이 가운데인 정육면체로 바꾼다(UE FMinimalBoxMeshGenerator — Docs/Design/DynamicMesh
// 6.6절). 정점 여덟과 삼각형 열둘이다. 면마다 UV가 0–1이고, 법선이 면에 수직이며, 묶음 번호가
// 1–6이다. 머티리얼 번호는 0이다. 위의 층만 남는다.
//
// 오류(메시는 그대로다): size가 유한한 양수가 아니면 InvalidArgument, 할당 실패.
//
// 사용 예(깎을 덩어리를 놓는다):
//   component.EditMesh([](DynamicMesh& mesh) noexcept { return BuildCubeMesh(mesh, 200.0); });
ROCKS_DYNAMICMESH_API Result<void> BuildCubeMesh(DynamicMesh& mesh,
                                                 double size = DefaultCubeMeshSize) noexcept;

} // namespace rocks
