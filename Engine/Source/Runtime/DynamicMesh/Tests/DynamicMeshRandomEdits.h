#pragma once

#include <Core/Math/RandomStream.h>
#include <DynamicMesh/DynamicMesh.h>

// 변경 기록과 저장 시험이 함께 쓰는 무작위 편집과 비트까지의 비교다(Docs/Design/DynamicMesh 5.8절).
namespace rocks::dynamic_mesh_test {

// 두 메시가 고리의 차례와 값의 비트까지 같은지다.
bool IsExactlySame(const DynamicMesh& left, const DynamicMesh& right) noexcept;

// 모든 층을 켜고 정점마다 다른 값을 채운다.
void FillLayers(DynamicMesh& mesh) noexcept;

// 아무 편집이나 하나 한다. 거부되면 메시는 그대로다.
void EditRandomly(DynamicMesh& mesh, RandomStream& random) noexcept;

} // namespace rocks::dynamic_mesh_test
