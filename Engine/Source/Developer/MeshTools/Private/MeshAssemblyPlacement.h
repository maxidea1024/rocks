#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshAssemblyBone.h>
#include <PolyteData/PolyteAttachmentTransform.h>

// 조립 메시의 부품을 놓은 자리의 계산이다(Docs/Design/Polyte 11.2절·11.6.1절). 쿠킹, 쿠킹 전
// bounds, MeshAssemblyBuilder가 함께 쓴다.
namespace rocks::mesh_cook {

// 부품을 놓은 자리다. 배율이 고르지 않은 변환을 곱하면 기울임이 생기므로 축 셋으로 둔다.
struct MeshPlacement {
    Vec3d axes[3] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    Vec3d origin{};
};

ROCKS_MESHTOOLS_API MeshPlacement PlacementOf(const Transform& transform) noexcept;

ROCKS_MESHTOOLS_API Vec3d PlacePoint(const MeshPlacement& placement, const Vec3d& point) noexcept;

// inner를 놓은 것을 outer로 다시 놓는다.
ROCKS_MESHTOOLS_API MeshPlacement CombinePlacements(const MeshPlacement& inner,
                                                    const MeshPlacement& outer) noexcept;

PolyteAttachmentTransform AttachmentTransformOf(const MeshPlacement& placement) noexcept;

// 붙임의 변환으로 쓸 수 있는지다: 유한하고, 부피가 0이 아니고, 너무 크지 않다.
bool IsMeshAssemblyTransformValid(const Transform& transform) noexcept;

// 스킨 메시의 붙임이 따라갈 본으로 쓸 수 없는 까닭이다(영어). 쓸 수 있으면 null이다: 하나 이상이고,
// 모두 bones에 있고, 가중치가 유한한 0 이상이고 합이 0보다 커야 한다.
const char* FindMeshAssemblyBonesProblem(const BoneHierarchy& bones,
                                         Span<const MeshAssemblyBone> influences) noexcept;

// 본마다 메시 공간의 bind pose를 out에 쓴다. 오류: 부모가 자식보다 뒤에 있거나 기준 pose의 수가
// 다르면 InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> ReadBindPoses(const BoneHierarchy& bones,
                                               Array<Mat4d>& out) noexcept;

// 본에 상대적인 자리(MeshAssemblySpace::BoneRelative)를 메시 공간으로 옮긴다. 영향이 여럿이면 bind
// pose를 가중치로 섞는다. 계약: FindMeshAssemblyBonesProblem이 null이고 bindPoses는
// ReadBindPoses(bones)의 결과다.
ROCKS_MESHTOOLS_API MeshPlacement PlaceOnBones(const MeshPlacement& placement,
                                               const BoneHierarchy& bones,
                                               Span<const Mat4d> bindPoses,
                                               Span<const MeshAssemblyBone> influences) noexcept;

} // namespace rocks::mesh_cook
