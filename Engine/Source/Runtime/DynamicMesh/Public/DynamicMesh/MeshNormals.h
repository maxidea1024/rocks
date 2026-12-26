#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/MeshNormalWeights.h>

// 법선 층(MeshAttributes::Normals)을 채우는 함수다(UE FMeshNormals —
// Docs/Design/DynamicMesh 5.6절).
//
// 값은 길이가 1이고, 그 원소를 쓰는 삼각형의 법선을 섞은 것이다. 섞은 값이 서로 지워지면 무게가
// 가장 큰 삼각형의 법선이고(비기면 번호가 작은 삼각형이다), 넓이가 있는 삼각형이 하나도 없으면
// +Z다. 높이가 가장 긴 변의 1e-6배보다 낮은 삼각형은 넓이가 없는 것으로 본다. 편집 연산은 법선을
// 다시 세지 않으므로 편집을 마친 뒤 부른다.
//
// 없던 층을 켜다가 할당에 실패하면 층은 다시 꺼지지만 DynamicMesh::AttributeVersion은 는다.
//
// 사용 예(칼로 자른 단면은 날카롭게, 둥근 겉은 부드럽게):
//   if (auto computed = ComputeNormalsByAngle(mesh, 40.0); !computed) {
//       return computed;
//   }
//   ...정점을 옮긴다...
//   if (auto computed = RecomputeNormals(mesh); !computed) { // 날카로운 자리는 그대로다
//       return computed;
//   }
namespace rocks {

class DynamicMesh;

// 정점마다 원소 하나를 다시 만든다. 이음매가 없는 부드러운 면이 된다. 법선 층이 없으면 켠다. 오류:
// allocator 오류(층의 내용은 그대로다).
ROCKS_DYNAMICMESH_API Result<void>
ComputeVertexNormals(DynamicMesh& mesh, const MeshNormalWeights& weights = {}) noexcept;

// 이웃한 두 삼각형의 법선이 이루는 각이 degrees보다 작을 때만 원소를 나눠 쓴다(UE
// InitializeOverlayTopologyFromOpeningAngle). 0이면 삼각형마다 따로이고 180이면 완전히 접힌
// 모서리만 날카롭다. 넓이가 없는 삼각형은 90보다 작으면 이웃과 나눠 쓰지 않는다. 법선 층이 없으면
// 켠다. 오류: degrees가 0–180이 아니면 InvalidArgument, 그 밖은 allocator 오류다(층의 내용은
// 그대로다).
ROCKS_DYNAMICMESH_API Result<void>
ComputeNormalsByAngle(DynamicMesh& mesh, double degrees,
                      const MeshNormalWeights& weights = {}) noexcept;

// 묶음 층의 값이 같은 삼각형끼리만 원소를 나눠 쓴다(UE InitializeOverlayTopologyFromFaceGroups).
// 법선 층이 없으면 켠다. 오류: groupLayer가 없으면 InvalidArgument, 그 밖은 allocator 오류다(층의
// 내용은 그대로다).
ROCKS_DYNAMICMESH_API Result<void>
ComputeNormalsByGroup(DynamicMesh& mesh, uint32 groupLayer,
                      const MeshNormalWeights& weights = {}) noexcept;

// 지금의 이음매를 두고 값만 다시 센다. 값이 없는 삼각형은 그대로 없다. 오류: 법선 층이 없으면
// InvalidArgument, 그 밖은 allocator 오류다(값은 그대로다).
ROCKS_DYNAMICMESH_API Result<void> RecomputeNormals(DynamicMesh& mesh,
                                                    const MeshNormalWeights& weights = {}) noexcept;

// 준 삼각형이 쓰는 원소의 값만 다시 센다. 붓으로 일부만 옮겼을 때 쓴다. 정점을 옮겼으면 그 정점을
// 쓰는 삼각형을 모두 준다. 없는 번호와 값이 없는 삼각형은 건너뛴다. 할당하지 않는다. 비용은 준
// 삼각형이 쓰는 원소마다 정점의 둘레에 비례한다. 오류: 법선 층이 없으면 InvalidArgument.
ROCKS_DYNAMICMESH_API Result<void>
RecomputeNormalsOf(DynamicMesh& mesh, Span<const uint32> triangles,
                   const MeshNormalWeights& weights = {}) noexcept;

} // namespace rocks
