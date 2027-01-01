#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <MeshTools/SkinnedMeshBuilder.h>

// 뺀 본의 pose를 정점에 굽는 단계다(Docs/Design/MeshAnimationAssets 6.8.7절 4, UE
// MeshBoneReduction.cpp RetrieveBoneMatrices).
namespace rocks::skin_pose_bake {

// pose가 비었거나, 본마다 유한한 값이 하나씩 있고 mesh에 본마다 inverse-bind가 있는지다.
bool ValidPose(const BoneHierarchy& bones, const SkinnedMeshBuildResult& mesh,
               Span<const Transform> pose) noexcept;

// 기준 pose의 정점을 본의 새 자리로 옮기는 행렬이다. 움직이지 않은 본은 moved가 거짓이다.
struct BoneMove {
    Mat4d matrix = Mat4d::Identity();
    bool moved = false;
};

// 본마다의 이동을 moves에 적는다. replacements[본]이 자기 번호가 아니면 뺀 본이다. 뺀 본이 아니거나
// pose가 기준 pose와 같으면 moved가 거짓이다. 계약: 배열은 모두 본마다 하나이고 부모가 자식보다
// 앞에 있다. 오류: 할당 실패.
Result<void> FindBoneMoves(const BoneHierarchy& bones, Span<const Transform> pose,
                           Span<const uint16> replacements, Span<const Mat4d> inverseBind,
                           Allocator& scratch, Array<BoneMove>& moves) noexcept;

// 뺀 본에 붙은 mesh의 정점을 pose의 자리로 옮기고 bounds를 다시 구한다. replacements[본]이 자기
// 번호가 아니면 뺀 본이다. 영향은 읽기만 한다. pose가 기준 pose와 같은 본은 정점을 옮기지 않는다.
//
// 계약: ValidPose가 참이고 replacements는 본마다 하나다.
// 오류: 옮긴 위치가 유한하지 않으면 InvalidArgument다. 할당 실패는 그 오류다. 실패하면 mesh는
// 그대로다.
Result<void> BakeRemovedBones(const BoneHierarchy& bones, Span<const Transform> pose,
                              Span<const uint16> replacements, Allocator& scratch,
                              SkinnedMeshBuildResult& mesh) noexcept;

} // namespace rocks::skin_pose_bake
