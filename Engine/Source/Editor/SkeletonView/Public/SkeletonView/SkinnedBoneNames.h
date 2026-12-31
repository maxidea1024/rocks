#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

// 로드한 메시의 본 bone의 이름을 편집기의 이름으로 바꾼다. 로드한 메시는 다른 pool의 이름을 쓸 수
// 있어 글로 찾는다. 편집기가 모르는 이름이거나 본이 없으면 None이다.
//
// 사용 예:
//   auto name = FindSkinnedBoneName(mesh, 3, *registry.Names());
//   if (name && !name.Value().IsNone()) { ... }
//
// 오류: 메시에 pool이 없음 InvalidArgument, 이름 읽기의 오류.
ROCKS_SKELETONVIEW_API Result<Name> FindSkinnedBoneName(const SkinnedMeshShared& mesh, uint32 bone,
                                                        NamePool& names) noexcept;

// 로드한 메시의 LOD lod이 자세를 구하는 본(required)과 가중치가 있는 본(weighted)의 이름을 편집기의
// 이름으로 더한다. 편집기가 모르는 이름은 뺀다. SkeletonModel::SetLodBones에 준다.
//
// 오류: 없는 LOD InvalidArgument, 메시에 pool이 없음 InvalidArgument, 이름 읽기의 오류, 할당 실패.
// 실패하면 일부만 더했을 수 있다.
ROCKS_SKELETONVIEW_API Result<void> ReadSkeletonLodBones(const SkinnedMeshShared& mesh, uint32 lod,
                                                         NamePool& names, Array<Name>& required,
                                                         Array<Name>& weighted) noexcept;

} // namespace rocks::editor
