#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshOperations/MeshPose.h>

// 편집 중인 스킨 메시를 자세로 옮기고, 자세 위에서 고친 위치를 기준 자세로
// 되돌린다(Docs/Design/MeshModeling 3.2절 — UE
// USkeletalMeshBackedDynamicMeshComponent). 어느 스레드에서나 부른다.
//
// 사용 예(자세가 바뀐 프레임의 미리보기와, 붓이 옮긴 정점):
//   if (auto posed = PoseMesh(edited, pose, shown); !posed) { return posed; }
//   ...
//   if (const auto rest = UnposePosition(edited, pose, vertex, brushed); rest.HasValue()) {
//       (void)edited.SetPosition(vertex, *rest);
//   }
namespace rocks {

class DynamicMesh;

// mesh의 위치, 법선, 접선을 pose로 옮겨 posed에 쓴다. posed는 mesh의 사본에서 시작한 메시다. 번호와
// 이음매가 같아야 하고 위치, 법선, 접선의 값만 바뀐다. morph를 더한 뒤 본을 입힌다. 가중치는 기본
// 층(이름이 빈 층)이고, 층이 없거나 비어 있는 정점은 루트 본을 따른다(스킨 메시 빌드와 같다).
// 법선과 접선은 본만 따르고 길이가 1이 된다. 접히는 자리라 길이가 0이 되면 원래 값을 둔다. 그래서
// morph로 많이 변한 곳의 밝기는 쿠킹한 메시와 조금 다르다.
//
// 오류: 두 메시의 번호가 다르거나, 가중치가 pose에 없는 본을 가리키거나, 옮긴 위치가 유한하지
// 않으면 InvalidArgument다. 그때 posed는 반쯤 바뀐 채일 수 있다.
ROCKS_MESHOPERATIONS_API Result<void> PoseMesh(const DynamicMesh& mesh, const MeshPose& pose,
                                               DynamicMesh& posed) noexcept;

// vertices의 위치와 거기 붙은 법선, 접선만 pose로 옮긴다. posed의 나머지는 그대로이므로, 같은
// pose로 PoseMesh를 거친 메시에서 가중치가 바뀐 정점을 따라잡을 때 쓴다. 오류: PoseMesh와 같고,
// 정점이 아닌 번호가 있어도 InvalidArgument다.
ROCKS_MESHOPERATIONS_API Result<void> PoseVertices(const DynamicMesh& mesh, const MeshPose& pose,
                                                   Span<const uint32> vertices,
                                                   DynamicMesh& posed) noexcept;

// 자세를 입힌 좌표의 position이 기준 자세의 어디인지다. vertex의 가중치와 morph로 되돌린다.
// PoseMesh를 거치면 다시 position이 된다. 값이 없으면 되돌릴 수 없는 정점이다: 정점이 아니거나,
// pose에 없는 본을 따르거나, 섞은 행렬이 납작해(크기를 0으로 한 본) 뒤집을 수 없다.
ROCKS_MESHOPERATIONS_API Optional<Vec3d> UnposePosition(const DynamicMesh& mesh,
                                                        const MeshPose& pose, uint32 vertex,
                                                        const Vec3d& position) noexcept;

} // namespace rocks
