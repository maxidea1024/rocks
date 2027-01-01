#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <PolyteBuild/PolyteAttachment.h>

// LOD에서 뺀 본 대신 쓸 본을 정한다(Docs/Design/MeshAnimationAssets 6.8.2절). 정점과 조립 메시의
// 붙임이 같은 규칙을 쓴다.
namespace rocks::skin_bones {

// 본마다 대신 쓸 본을 replacements에 적는다. 남는 본은 자기 번호이고 뺀 본은 남은 조상이다. 루트와
// 없는 이름은 빼지 않는다. 뺄 본이 하나라도 있으면 참이다. 계약: 부모가 자식보다 앞에 있다. 오류:
// 할당 실패.
ROCKS_MESHTOOLS_API Result<bool> FindReplacements(const BoneHierarchy& bones,
                                                  Span<const Name> bonesToRemove,
                                                  Array<uint16>& replacements) noexcept;

// 조립 메시의 붙임이 뺀 본 대신 남은 조상을 따라가게 한다(Docs/Design/Polyte 11.6.1절). pose가
// 비지 않으면 뺀 본의 pose를 변환에도 굽는다. 정점을 굽는 식(SkinPoseBake.h)과 같다. attachments의
// bones는 메시 본 번호이고 가중치의 합은 BoneWeightTotal이다.
//
// 계약: pose와 inverseBind는 본마다 하나이거나, pose가 비었다. 오류: 구운 변환을 쓸 수
// 없으면(IsPolyteAttachmentValid) InvalidArgument, 할당 실패. 실패하면 attachments는 고치던 중일 수
// 있다.
ROCKS_MESHTOOLS_API Result<void>
RemoveAttachmentBones(const BoneHierarchy& bones, Span<const Name> bonesToRemove,
                      Span<const Transform> pose, Span<const Mat4d> inverseBind, Allocator& scratch,
                      Span<PolyteAttachment> attachments) noexcept;

} // namespace rocks::skin_bones
