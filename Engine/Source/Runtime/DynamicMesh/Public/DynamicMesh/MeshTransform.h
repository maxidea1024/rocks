#pragma once

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

// 메시를 transform으로 옮긴다(UE MeshTransforms::ApplyTransform — Docs/Design/DynamicMesh 6.3절).
// 정점의 위치, 법선 층, 접선 층이 함께 바뀐다. 법선과 접선은 길이가 1이 된다. 길이가 0인 값은
// 그대로다. 배율이 메시를 뒤집으면(음수인 축이 홀수 개) 삼각형의 도는 방향도 뒤집어 겉이 겉으로
// 남는다. 배율 0은 메시를 납작하게 누른다.
//
// 오류(메시는 그대로다): transform이 온전하지 않거나 옮긴 위치가 유한하지 않으면 InvalidArgument.
//
// 사용 예(블록을 두 배로 키워 문 위에 놓는다):
//   if (auto moved = TransformMesh(block, Transform(Quatd::Identity(), doorTop, Vec3d(2, 2, 2)));
//       !moved) { return moved; }
ROCKS_DYNAMICMESH_API Result<void> TransformMesh(DynamicMesh& mesh,
                                                 const Transform& transform) noexcept;

// TransformMesh가 한 일을 되돌리는 쪽으로 옮긴다. 월드 좌표의 메시를 컴포넌트 좌표로 옮길 때 쓴다.
// 오류는 위와 같고, 배율에 0인 축이 있어도 InvalidArgument다.
ROCKS_DYNAMICMESH_API Result<void> InverseTransformMesh(DynamicMesh& mesh,
                                                        const Transform& transform) noexcept;

} // namespace rocks
